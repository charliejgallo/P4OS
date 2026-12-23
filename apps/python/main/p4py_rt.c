/*
 * P4OS - Python: MicroPython on a thread of its own.
 *
 * The thread boots the interpreter on its own stack (in PSRAM, like the
 * heap) and waits for work. One job at a time: the source, its name (for
 * the tracebacks) and the mode; what it prints goes into a buffer the
 * interface empties every frame. The interpreter's state lives only on
 * this thread: nothing else touches the heap or the objects.
 *
 * What MicroPython's embed port asks of the program is here too: the
 * console (mp_hal_stdout_*), the clock (time's ticks_ms...), the random
 * numbers, and where import looks: the card, mounted at "/" when the
 * interpreter starts (mod_card.c).
 */
#include "p4py_rt.h"

#include "port/micropython_embed.h"
#include "py/builtin.h"
#include "py/compile.h"
#include "py/gc.h"
#include "py/lexer.h"
#include "py/mperrno.h"
#include "py/mphal.h"
#include "py/repl.h"
#include "py/runtime.h"
#include "py/stackctrl.h"
#include "extmod/vfs.h"

#include "aos_hal.h"
#ifdef AOS_SIM
#include <stdlib.h>
#define big_alloc(n)    malloc(n)
#define big_free(p)     free(p)
#else
#include "esp_heap_caps.h"
#define big_alloc(n)    heap_caps_malloc((n), MALLOC_CAP_SPIRAM)
#define big_free(p)     heap_caps_free(p)
#endif

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define STACK_BYTES   (128u * 1024)
#define OUT_MAX       (32u * 1024)          /* printed and not yet shown */

typedef enum { ST_OFF, ST_BOOTING, ST_IDLE, ST_BUSY, ST_QUIT, ST_DONE } state_t;

static volatile state_t s_state = ST_OFF;
static void    *s_lock;
static void    *s_heap;
static size_t   s_heap_bytes;
static uint32_t s_boot_ms, s_last_ms;
static volatile bool s_last_err, s_exited;
static volatile bool s_cancel;               /* stop it, and keep stopping it */
static volatile bool s_job;
static char    *s_src, s_name[64];
static p4py_mode_t s_mode;
static char    *s_out;                       /* OUT_MAX, PSRAM */
static volatile bool s_want_input, s_input_ready;
static char    *s_input;                     /* the console's answer (malloc'd) */
static size_t   s_out_n;
static bool     s_out_dropped;

/* --- the console ---------------------------------------------------------------- */

static void out_add(const char *s, size_t n)
{
    if (!s_out) return;
    aos_hal_mutex_lock(s_lock);
    if (s_out_n + n > OUT_MAX - 1) {
        /* nobody is reading fast enough: keep the newest */
        if (n >= OUT_MAX - 1) {
            s += n - (OUT_MAX - 1);
            n = OUT_MAX - 1;
            s_out_n = 0;
        } else {
            size_t drop = s_out_n + n - (OUT_MAX - 1);
            memmove(s_out, s_out + drop, s_out_n - drop);
            s_out_n -= drop;
        }
        s_out_dropped = true;
    }
    memcpy(s_out + s_out_n, s, n);
    s_out_n += n;
    aos_hal_mutex_unlock(s_lock);
}

void mp_hal_stdout_tx_strn_cooked(const char *str, size_t len)
{
    out_add(str, len);
}

mp_uint_t mp_hal_stdout_tx_strn(const char *str, size_t len)
{
    out_add(str, len);
    return len;
}

void mp_hal_stdout_tx_str(const char *str)
{
    out_add(str, strlen(str));
}

size_t p4py_take_output(char *out, size_t n)
{
    if (!s_out || !n) return 0;
    aos_hal_mutex_lock(s_lock);
    size_t k = s_out_n < n - 1 ? s_out_n : n - 1;
    memcpy(out, s_out, k);
    memmove(s_out, s_out + k, s_out_n - k);
    s_out_n -= k;
    aos_hal_mutex_unlock(s_lock);
    out[k] = 0;
    return k;
}

/* --- the clock and the seed ------------------------------------------------------- */

mp_uint_t mp_hal_ticks_ms(void)  { return aos_hal_uptime_ms(); }
mp_uint_t mp_hal_ticks_us(void)  { return (mp_uint_t)aos_hal_uptime_us(); }
mp_uint_t mp_hal_ticks_cpu(void) { return (mp_uint_t)aos_hal_uptime_us(); }

void mp_hal_delay_ms(mp_uint_t ms)
{
    /* in slices, so Stop is heard during a long sleep */
    uint32_t end = aos_hal_uptime_ms() + ms;
    for (;;) {
        mp_handle_pending(true);
        uint32_t now = aos_hal_uptime_ms();
        if ((int32_t)(end - now) <= 0) break;
        uint32_t step = end - now;
        aos_hal_sleep_ms(step > 20 ? 20 : step);
    }
}

void mp_hal_delay_us(mp_uint_t us)
{
    if (us >= 1000) {
        mp_hal_delay_ms(us / 1000);
        return;
    }
    uint64_t end = aos_hal_uptime_us() + us;
    while (aos_hal_uptime_us() < end) {}
}

/* every 64 jumps or returns of the bytecode (mpconfigport.h): a millisecond
 * off the core every 50, 2 % of the speed, so the tasks below the
 * interpreter's priority get their turn */
#define YIELD_EVERY_MS  50

void p4py_vm_hook(void)
{
    static uint32_t last;
    /* raised again and again while the app is leaving: a script that
     * catches KeyboardInterrupt in its loop does not get to go round */
    if (s_cancel && MP_STATE_THREAD(mp_pending_exception) == MP_OBJ_NULL) mp_sched_keyboard_interrupt();
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (now - last >= YIELD_EVERY_MS) {
        aos_hal_sleep_ms(1);
        last = (uint32_t)aos_hal_uptime_ms();
    }
}

/* The same for machine code: every jump backwards of a @native or @viper
 * function counts p4py_native_left down and comes here at zero
 * (tools/patch_native.py). What it is given goes back: the jump's
 * condition is in that register. */
#define NATIVE_JUMPS    1024
uint32_t p4py_native_left = NATIVE_JUMPS;

uint32_t p4py_native_poll(uint32_t keep)
{
    p4py_native_left = NATIVE_JUMPS;
    p4py_vm_hook();
    if (MP_STATE_THREAD(mp_pending_exception) != MP_OBJ_NULL) mp_handle_pending(true);
    return keep;
}

void mp_hal_get_random(size_t n, void *buf)
{
    aos_hal_random(buf, n);
}

uint64_t mp_hal_time_ns(void)
{
    return (uint64_t)time(NULL) * 1000000000ull;
}

unsigned int p4py_random_seed(void)
{
    unsigned int s;
    aos_hal_random(&s, sizeof s);
    return s;
}

/* math.log2: MicroPython's modmath expects the C library to have it */
#undef log2
double log2(double x)
{
    return log(x) * 1.442695040888963407354163704;
}

/* --- files -------------------------------------------------------------------------- */

/* open() and import's file checks are MicroPython's own over the mounted
 * filesystem (py/builtin.h, with MICROPY_VFS) */
bool p4py_card_mount(void);                 /* mod_card.c */
bool p4py_card_take_written(void);

#ifndef AOS_SIM
/* a file's flush() (extmod/vfs_posix_file.c): the firmware lends no
 * fsync(), and the card's FAT writes what is pending when the file closes */
int fsync(int fd)
{
    (void)fd;
    return 0;
}
#endif

/* --- input() --------------------------------------------------------------------- */

bool p4py_wants_input(void)
{
    return s_want_input && !s_input_ready;
}

void p4py_give_input(const char *line)
{
    if (!s_want_input || s_input_ready) return;
    size_t n = strlen(line);
    char *c = malloc(n + 1);
    if (!c) return;
    memcpy(c, line, n + 1);
    s_input = c;
    s_input_ready = true;
}

/* mod_p4.c's input(): on the interpreter's thread */
char *p4py_input_wait(void)
{
    s_input_ready = false;
    s_want_input = true;
    while (!s_input_ready) {
        nlr_buf_t nlr;
        if (nlr_push(&nlr) == 0) {
            mp_handle_pending(true);           /* Stop raises here */
            nlr_pop();
        } else {
            s_want_input = false;
            nlr_jump(nlr.ret_val);
        }
        aos_hal_sleep_ms(20);
    }
    char *line = s_input;
    s_input = NULL;
    s_want_input = s_input_ready = false;
    return line;
}

/* --- the heap ---------------------------------------------------------------------- */

/* MicroPython's heap starts at what p4py_start() is given and grows in more
 * areas when a program needs them (MICROPY_GC_SPLIT_HEAP_AUTO), up to
 * HEAP_MAX in all and never leaving the system less than PSRAM_KEEP of
 * PSRAM; an area that empties is given back. Each app made from python.so
 * is a copy with an interpreter of its own -the console kept in the
 * background and a Python app in front are two- so a fixed 12 MB each did
 * not fit. */
#define HEAP_MAX      (12u * 1024 * 1024)
#define PSRAM_KEEP    (3u * 1024 * 1024)
#define GROWN_MAX     32

static struct { void *p; size_t n; } s_grown[GROWN_MAX];
static size_t s_heap_total;

size_t gc_get_max_new_split(void)
{
    uint32_t free_int = 0, free_psram = 0;
    aos_hal_heap_info(&free_int, &free_psram);
    if (free_psram <= PSRAM_KEEP || s_heap_total >= HEAP_MAX) return 0;
    size_t can = free_psram - PSRAM_KEEP;
    if (can > HEAP_MAX - s_heap_total) can = HEAP_MAX - s_heap_total;
    /* what is free is not one block: the largest that can be had, tried */
    while (can >= 64 * 1024) {
        void *t = big_alloc(can);
        if (t) {
            big_free(t);
            return can;
        }
        can = can / 4 * 3;
    }
    return 0;
}

void *p4py_heap_alloc(size_t n)
{
    for (int i = 0; i < GROWN_MAX; i++) {
        if (s_grown[i].p) continue;
        void *p = big_alloc(n);
        if (!p) return NULL;
        s_grown[i].p = p;
        s_grown[i].n = n;
        s_heap_total += n;
        return p;
    }
    return NULL;
}

void p4py_heap_free(void *p)
{
    for (int i = 0; i < GROWN_MAX; i++) {
        if (s_grown[i].p != p) continue;
        s_heap_total -= s_grown[i].n;
        s_grown[i].p = NULL;
        break;
    }
    big_free(p);
}

static void heap_free_grown(void)
{
    for (int i = 0; i < GROWN_MAX; i++) {
        if (s_grown[i].p) big_free(s_grown[i].p);
        s_grown[i].p = NULL;
    }
    s_heap_total = 0;
}

/* --- machine code ---------------------------------------------------------------------- */

#ifndef AOS_SIM
/* What @native and @viper functions and native .mpy files run from. The
 * collector does not see it (a function points into the middle of its
 * code), so nothing of it is freed before the interpreter stops: a
 * function defined again and again at the console adds up, to EXEC_MAX. */
#define EXEC_MAX    (1024u * 1024)
typedef struct exec { struct exec *next; void *p; size_t n; } exec_t;
static exec_t *s_exec;
static size_t s_exec_total;

void p4py_exec_alloc(size_t n, void **p, size_t *got)
{
    exec_t *e = s_exec_total + n <= EXEC_MAX ? malloc(sizeof *e) : NULL;
    void *m = e ? aos_hal_exec_alloc(n) : NULL;
    if (!m) {
        free(e);
        m_malloc_fail(n);
    }
    e->next = s_exec;
    e->p = m;
    e->n = n;
    s_exec = e;
    s_exec_total += n;
    *p = m;
    *got = n;
}

void p4py_exec_free(void *p)
{
    for (exec_t **at = &s_exec; *at; at = &(*at)->next) {
        exec_t *e = *at;
        if (e->p != p) continue;
        *at = e->next;
        s_exec_total -= e->n;
        aos_hal_exec_free(e->p);
        free(e);
        return;
    }
}

static void exec_free_all(void) { while (s_exec) p4py_exec_free(s_exec->p); }
#else
static void exec_free_all(void) {}
#endif

/* --- the thread ---------------------------------------------------------------------- */

static void run_one(void)
{
    nlr_buf_t nlr;
    s_exited = false;
    uint32_t t0 = aos_hal_uptime_ms();
    bool err = false;
    if (nlr_push(&nlr) == 0) {
        qstr name = qstr_from_str(s_name[0] ? s_name : "<stdin>");
        mp_lexer_t *lex = mp_lexer_new_from_str_len(name, s_src, strlen(s_src), 0);
        mp_parse_tree_t tree = mp_parse(lex, s_mode == P4PY_SINGLE ? MP_PARSE_SINGLE_INPUT : MP_PARSE_FILE_INPUT);
        mp_obj_t fun = mp_compile(&tree, name, s_mode == P4PY_SINGLE);
        mp_call_function_0(fun);
        nlr_pop();
    } else if (mp_obj_is_subclass_fast(MP_OBJ_FROM_PTR(((mp_obj_base_t *)nlr.ret_val)->type),
                                       MP_OBJ_FROM_PTR(&mp_type_SystemExit))) {
        /* sys.exit(): an ending, not an error; an app closes on it */
        s_exited = true;
    } else {
        /* the console paints between these bytes red (p4py_term.c) */
        out_add("\x01", 1);
        mp_obj_print_exception(&mp_plat_print, (mp_obj_t)nlr.ret_val);
        out_add("\x02", 1);
        err = true;
    }
    /* open('f', 'w').write(...) leaves the file to the collector, and the
     * card's FAT commits what was written only when the file closes: a file
     * opened to write and no longer referenced is closed now, not at some
     * later collection (12 ms with the heap empty) */
    if (p4py_card_take_written()) {
        if (nlr_push(&nlr) == 0) {
            gc_collect();
            nlr_pop();
        }
    }
    /* a Stop that came after the code ended is not for the next run */
    MP_STATE_THREAD(mp_pending_exception) = MP_OBJ_NULL;
    s_last_ms = aos_hal_uptime_ms() - t0;
    s_last_err = err;
}

static void py_main(void *arg)
{
    (void)arg;
    uint32_t t0 = aos_hal_uptime_ms();
    int top;
    mp_embed_init(s_heap, s_heap_bytes, &top);
    /* the stack's limit, with room for what runs after the check */
    mp_stack_set_limit(STACK_BYTES - 16 * 1024);
    nlr_buf_t nlr;
    if (nlr_push(&nlr) == 0) {
        if (!p4py_card_mount()) aos_hal_log("python", "no card: no files, no imports");
        nlr_pop();
    } else {
        mp_obj_print_exception(&mp_plat_print, (mp_obj_t)nlr.ret_val);
    }
    s_boot_ms = aos_hal_uptime_ms() - t0;
    aos_hal_log("python", "MicroPython up in %u ms, %u KB heap", (unsigned)s_boot_ms, (unsigned)(s_heap_bytes / 1024));
    s_state = ST_IDLE;
    while (s_state != ST_QUIT) {
        if (!s_job) {
            aos_hal_sleep_ms(10);
            continue;
        }
        s_state = ST_BUSY;
        run_one();
        free(s_src);
        s_src = NULL;
        s_job = false;
        if (s_state == ST_BUSY) s_state = ST_IDLE;
    }
    mp_embed_deinit();
    s_state = ST_DONE;
}

bool p4py_start(size_t heap_bytes)
{
    /* One interpreter for every app of python.so: the firmware's loader
     * gives all of them the same copy of the module, statics and all. The
     * app that starts one takes it from whichever had it. */
    if (s_state != ST_OFF && !p4py_stop()) return false;
    if (!s_lock) s_lock = aos_hal_mutex_create();
    s_out = big_alloc(OUT_MAX);
    s_heap = big_alloc(heap_bytes);
    if (!s_out || !s_heap) {
        big_free(s_out);
        big_free(s_heap);
        s_out = s_heap = NULL;
        return false;
    }
    s_heap_bytes = heap_bytes;
    s_heap_total = heap_bytes;
    s_cancel = false;
    s_out_n = 0;
    s_state = ST_BOOTING;
    if (!aos_hal_thread_start("python", py_main, NULL, STACK_BYTES, 3)) {
        s_state = ST_OFF;
        return false;
    }
    return true;
}

bool p4py_ready(void)    { return s_state == ST_IDLE && !s_job; }
bool p4py_busy(void)     { return s_job || s_state == ST_BUSY || s_state == ST_BOOTING; }
uint32_t p4py_boot_ms(void) { return s_boot_ms; }
uint32_t p4py_last_ms(void) { return s_last_ms; }
bool p4py_last_error(void)  { return s_last_err; }
bool p4py_exited(void)      { return s_exited; }

bool p4py_run(const char *src, const char *name, p4py_mode_t mode)
{
    if (!p4py_ready()) return false;
    size_t n = strlen(src);
    s_src = malloc(n + 1);
    if (!s_src) return false;
    memcpy(s_src, src, n + 1);
    snprintf(s_name, sizeof s_name, "%s", name ? name : "");
    s_mode = mode;
    s_job = true;
    return true;
}

void p4py_interrupt(void)
{
    if (s_state == ST_BUSY) {
        /* raised at the next bytecode the script runs (the scheduler) */
        mp_sched_keyboard_interrupt();
    }
}

void p4py_mem(size_t *used, size_t *free_)
{
    *used = *free_ = 0;
    if (s_state != ST_IDLE && s_state != ST_BUSY) return;
    gc_info_t info;
    gc_info(&info);
    *used = info.used;
    *free_ = info.free;
}

bool p4py_stop(void)
{
    if (s_state == ST_OFF) return true;
    for (int i = 0; i < 300 && s_state == ST_BOOTING; i++) aos_hal_sleep_ms(10);
    s_cancel = true;
    for (int i = 0; i < 150 && s_state == ST_BUSY; i++) {
        p4py_interrupt();
        aos_hal_sleep_ms(20);
    }
    s_state = ST_QUIT;
    for (int i = 0; i < 300 && s_state != ST_DONE; i++) aos_hal_sleep_ms(10);
    if (s_state == ST_DONE) {
        big_free(s_heap);
        big_free(s_out);
        heap_free_grown();
        exec_free_all();
    } else {
        aos_hal_log("python", "the interpreter did not stop: its memory is left");
    }
    bool ok = s_state == ST_DONE;
    s_heap = s_out = NULL;
    s_cancel = false;
    s_state = ST_OFF;
    return ok;
}
