/*
 * P4OS - the heap watch, for a diagnosis build only (CONFIG_HEAP_USE_HOOKS,
 * sdkconfig.defaults.heapwatch): who stepped on the internal RAM's heap.
 *
 * An assert inside malloc ("block must be free") names the task that found
 * the damage, not the one that made it. Here a thread walks the internal
 * heaps every 2 ms during the boot, and each block that is free is asked
 * whether its neighbours in the free list agree. The first time one does not,
 * the log gets that block and the ones before it, the bytes around it, and
 * the last allocations and frees of those addresses with their task and
 * callers; then the board restarts by a panic, whose log goes to the card.
 *
 * In a build without the hooks this file is empty.
 */
#include "sdkconfig.h"
#ifdef CONFIG_HEAP_USE_HOOKS
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "esp_ota_ops.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define WATCH_US   (20 * 1000000LL)     /* since the start */
#define RAM_LO 0x4FF00000u
#define RAM_HI 0x4FFC0000u
#define OPS    8192u
#define CALLERS 5

typedef struct {
    uint32_t ptr, size, us;             /* size 0: a free */
    uint32_t pc[CALLERS];
    char     task[10];
    uint8_t  core;
} op_t;

static EXT_RAM_BSS_ATTR op_t s_op[OPS];
static atomic_uint s_n;
static volatile bool s_stop;

void aos_p4_logring_panic_add(const char *text, size_t len);

static void note(void *ptr, size_t size)
{
    uint32_t p = (uint32_t)ptr;
    if (s_stop || p < RAM_LO || p >= RAM_HI) return;
    op_t *o = &s_op[atomic_fetch_add(&s_n, 1) % OPS];
    o->ptr = p;
    o->size = size;
    o->us = (uint32_t)esp_timer_get_time();
    o->core = (uint8_t)xPortGetCoreID();
    memset(o->pc, 0, sizeof o->pc);
    TaskHandle_t t = xTaskGetCurrentTaskHandle();
    /* no snprintf: the idle task frees the tasks that ended, on a stack of 1.5 KB */
    const char *nm = t ? pcTaskGetName(t) : "-";
    size_t c = 0;
    for (; c < sizeof o->task - 1 && nm[c]; c++) o->task[c] = nm[c];
    o->task[c] = 0;
    /* the stack above, for what looks like a return into the flash's code */
    uint32_t *sp = (uint32_t *)__builtin_frame_address(0);
    int n = 0;
    for (int i = 0; i < 64 && n < CALLERS; i++) {
        uint32_t v = sp[i];
        if ((v >= 0x48000000u && v < 0x48A00000u && !(v & 1u))) o->pc[n++] = v;
    }
}

void esp_heap_trace_alloc_hook(void *ptr, size_t size, uint32_t caps) { (void)caps; note(ptr, size ? size : 1); }
void esp_heap_trace_free_hook(void *ptr) { note(ptr, 0); }

typedef struct {
    intptr_t heap, first;
    uint32_t last[4], last_size[4];     /* the blocks before the bad one, newest first */
    bool     last_used[4];
    uint32_t bad, bad_size, words[2];
    const char *why;
    uint32_t blocks;
} walk_t;

static bool in_heap(uint32_t h, walker_heap_into_t i) { return h >= (uint32_t)i.start && h + 16 <= (uint32_t)i.end && !(h & 3u); }

/* tlsf: before a block's data its size, whose low bits say "free" and
 * "the previous one is free"; in the data of a free one, the next and the
 * previous of its list, as headers (8 bytes before the data) */
static bool IRAM_ATTR one(walker_heap_into_t i, walker_block_info_t b, void *user)
{
    walk_t *w = user;
    if (w->why) return false;
    uint32_t p = (uint32_t)b.ptr;
    if (w->heap != i.start) { w->heap = i.start; w->first = (intptr_t)p - 8; memset(w->last, 0, sizeof w->last); }
    w->blocks++;
    const char *why = NULL;
    if (p + b.size > (uint32_t)i.end) why = "its size leaves the heap";
    else if (!b.used && b.size) {
        uint32_t next = ((uint32_t *)p)[0], prev = ((uint32_t *)p)[1];
        w->words[0] = next;
        w->words[1] = prev;
        if (!in_heap(next, i)) why = "free, its next is no address of the heap";
        else if (!in_heap(prev, i)) why = "free, its previous is no address of the heap";
        else if ((intptr_t)next >= w->first) {      /* below: the list's end, in the heap's control */
            uint32_t *n = (uint32_t *)next;
            if (!(n[1] & 1u)) why = "free, but its next is marked as used";
            else if (n[3] != p - 8) why = "free, and its next does not point back";
        }
        if (!why && (intptr_t)prev >= w->first) {
            uint32_t *n = (uint32_t *)prev;
            if (!(n[1] & 1u)) why = "free, but its previous is marked as used";
            else if (n[2] != p - 8) why = "free, and its previous does not point to it";
        }
    }
    if (why) {
        w->why = why;
        w->bad = p;
        w->bad_size = b.size;
        return false;
    }
    memmove(w->last + 1, w->last, sizeof w->last - sizeof w->last[0]);
    memmove(w->last_size + 1, w->last_size, sizeof w->last_size - sizeof w->last_size[0]);
    memmove(w->last_used + 1, w->last_used, sizeof w->last_used - sizeof w->last_used[0]);
    w->last[0] = p;
    w->last_size[0] = b.size;
    w->last_used[0] = b.used;
    return true;
}

static void say(const char *fmt, ...)
{
    static char l[240];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(l, sizeof l, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof l - 1) n = sizeof l - 1;
    aos_p4_logring_panic_add(l, (size_t)n);     /* no malloc and no mutex */
}

static void dump(const char *what, uint32_t a, int before, int after)
{
    a &= ~15u;
    for (uint32_t x = a - (uint32_t)before; x < a + (uint32_t)after; x += 16) {
        if (x < RAM_LO || x + 16 > RAM_HI) continue;
        const uint32_t *v = (const uint32_t *)x;
        char t[17];
        for (int i = 0; i < 16; i++) { uint8_t c = ((const uint8_t *)x)[i]; t[i] = c >= 32 && c < 127 ? (char)c : '.'; }
        t[16] = 0;
        say("E (heapwatch) %s %08x: %08x %08x %08x %08x  %s\n", what, (unsigned)x, (unsigned)v[0], (unsigned)v[1],
            (unsigned)v[2], (unsigned)v[3], t);
    }
}

static void history(const char *what, uint32_t a, uint32_t size, int most)
{
    unsigned n = atomic_load(&s_n);
    for (unsigned k = 1; k <= n && k <= OPS && most; k++) {
        op_t *o = &s_op[(n - k) % OPS];
        uint32_t end = o->ptr + (o->size ? o->size : 1);
        if (end <= a || o->ptr >= a + (size ? size : 1)) continue;
        say("E (heapwatch) %s: %s %08x %u B at %u us by %s/%u from %08x %08x %08x %08x %08x\n", what,
            o->size ? "alloc" : "free ", (unsigned)o->ptr, (unsigned)o->size, (unsigned)o->us, o->task, o->core,
            (unsigned)o->pc[0], (unsigned)o->pc[1], (unsigned)o->pc[2], (unsigned)o->pc[3], (unsigned)o->pc[4]);
        most--;
    }
}

static void watch(void *arg)
{
    (void)arg;
    static walk_t w;
    uint32_t rounds = 0, worst = 0;
    int64_t good = esp_timer_get_time();
    while (esp_timer_get_time() < WATCH_US) {
        memset(&w, 0, sizeof w);
        int64_t t = esp_timer_get_time();
        heap_caps_walk(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT, one, &w);
        uint32_t d = (uint32_t)(esp_timer_get_time() - t);
        if (d > worst) worst = d;
        rounds++;
        if (w.why) {
            s_stop = true;
            say("E (heapwatch) DAMAGED between %u and %u us: block %08x (%u B): %s (next %08x prev %08x), heap %08x\n",
                (unsigned)good, (unsigned)t, (unsigned)w.bad, (unsigned)w.bad_size, w.why, (unsigned)w.words[0],
                (unsigned)w.words[1], (unsigned)w.heap);
            for (int i = 0; i < 4; i++)
                say("E (heapwatch)   before it %08x %u B %s\n", (unsigned)w.last[i], (unsigned)w.last_size[i], w.last_used[i] ? "used" : "free");
            dump("at", w.bad, 96, 96);
            if (w.words[0] >= RAM_LO && w.words[0] < RAM_HI) dump("next", w.words[0], 96, 64);
            if (w.words[1] >= RAM_LO && w.words[1] < RAM_HI) dump("prev", w.words[1], 96, 64);
            history("here", w.bad, w.bad_size, 8);
            history("before", w.last[0], w.last_size[0], 6);
            history("next", w.words[0] - 32, 72, 10);
            history("prev", w.words[1] - 32, 72, 10);
            unsigned n = atomic_load(&s_n);
            for (unsigned k = 24; k >= 1; k--) {
                if (k > n) continue;
                op_t *o = &s_op[(n - k) % OPS];
                say("E (heapwatch) last: %s %08x %u B at %u us by %s/%u from %08x %08x %08x\n", o->size ? "alloc" : "free ",
                    (unsigned)o->ptr, (unsigned)o->size, (unsigned)o->us, o->task, o->core, (unsigned)o->pc[0],
                    (unsigned)o->pc[1], (unsigned)o->pc[2]);
            }
            esp_system_abort("heapwatch: the internal heap is damaged");
        }
        good = t;
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    ESP_LOGI("heapwatch", "the internal heap was whole for %u rounds, %u blocks, the longest walk %u us, %u operations",
             (unsigned)rounds, (unsigned)w.blocks, (unsigned)worst, (unsigned)atomic_load(&s_n));
    s_stop = true;
    vTaskDelete(NULL);
}

void aos_p4_heapwatch_start(void)
{
    /* The image is taken as good at once: a crash on trial goes back to the
     * other slot, whose log ring is at another address, and the report is
     * lost. In exchange the boot after a crash is not watched, so that the
     * board always comes up to take another firmware. */
    esp_ota_mark_app_valid_cancel_rollback();
    esp_reset_reason_t r = esp_reset_reason();
    if (r == ESP_RST_PANIC || r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT || r == ESP_RST_WDT) {
        ESP_LOGW("heapwatch", "not watching: the last boot crashed");
        s_stop = true;
        return;
    }
    xTaskCreatePinnedToCore(watch, "heapwatch", 4096, NULL, 24, NULL, 1);
}
#endif
