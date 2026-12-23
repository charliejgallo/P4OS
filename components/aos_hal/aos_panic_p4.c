/*
 * P4OS - a panic's own words, kept for the next boot.
 *
 * The panic handler prints its reason and the registers straight to the
 * UART, which nobody is reading (opening the CH340 restarts the board), and
 * none of it goes through esp_log, so the log ring never had it. The core
 * dump has the registers too, but not always: when the crashed task's stack
 * pointer does not look like one of its stack (2026-12-02, the "stats" task),
 * espcoredump swaps in a fake stack with fake registers (pc 0x20000000) and
 * what happened is lost.
 *
 * So esp_panic_handler() is wrapped (-Wl,--wrap, CMakeLists.txt): before the
 * real one runs, two or three lines go to the log ring, which a restart keeps
 * (aos_logring.c): the reason, the core and the task, the frame's mepc, ra,
 * sp, mcause and mtval, and the words above sp that are addresses of the
 * firmware's code, which tools/coredump.sh turns into function names. At the
 * next boot, a new core dump takes that tail of the log to the card with it
 * (aos_coredump_p4.c), so a second restart does not lose it.
 *
 * All of it in IRAM and with nothing but stores: the panic may come from the
 * cache, the heap or the C library.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_attr.h"
#include "esp_private/panic_internal.h"
#include "riscv/rvruntime-frames.h"
#include "soc/soc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

void aos_p4_logring_panic_add(const char *text, size_t len);
void aos_p4_console_flush(void);
void __real_esp_panic_handler(panic_info_t *info);

extern int _text_start, _text_end, _iram_text_start, _iram_text_end;

#define LINE_MAX_BYTES  640
#define SCAN_WORDS      256         /* 1 KB above sp */
#define CODE_MAX        16

typedef struct {
    char  *p, *end;
} out_t;

static void IRAM_ATTR put_s(out_t *o, const char *s)
{
    while (s && *s && o->p < o->end) *o->p++ = *s++;
}

static void IRAM_ATTR put_x(out_t *o, uint32_t v)
{
    static const DRAM_ATTR char hex[] = "0123456789abcdef";
    put_s(o, "0x");
    for (int i = 28; i >= 0; i -= 4) {
        if (o->p < o->end) *o->p++ = hex[(v >> i) & 15];
    }
}

static void IRAM_ATTR put_d(out_t *o, int v)
{
    char b[12];
    int n = 0;
    unsigned u = v < 0 ? 0u - (unsigned)v : (unsigned)v;
    do { b[n++] = (char)('0' + u % 10); u /= 10; } while (u && n < (int)sizeof b);
    if (v < 0 && o->p < o->end) *o->p++ = '-';
    while (n && o->p < o->end) *o->p++ = b[--n];
}

static bool IRAM_ATTR is_ram_word(uint32_t a)
{
    if (a & 3) return false;
    return (a >= SOC_DRAM_LOW && a + 4 <= SOC_DRAM_HIGH) || (a >= SOC_EXTRAM_LOW && a + 4 <= SOC_EXTRAM_HIGH);
}

static bool IRAM_ATTR is_code(uint32_t v)
{
    return (v >= (uint32_t)&_text_start && v < (uint32_t)&_text_end) ||
           (v >= (uint32_t)&_iram_text_start && v < (uint32_t)&_iram_text_end);
}

void IRAM_ATTR __wrap_esp_panic_handler(panic_info_t *info)
{
    static DRAM_ATTR bool once;
    if (info && !once) {
        once = true;
        char line[LINE_MAX_BYTES];
        out_t o = { line, line + sizeof line - 1 };
        put_s(&o, "E (panic) panic: ");
        put_s(&o, info->reason ? info->reason : "?");
        put_s(&o, ", core ");
        put_d(&o, info->core);
        TaskHandle_t t = xTaskGetCurrentTaskHandleForCore(info->core);
        put_s(&o, ", task ");
        put_s(&o, t ? pcTaskGetName(t) : "-");
        /* abort() and assert() say where and what (file, line, expression) */
        if (g_panic_abort && g_panic_abort_details && *g_panic_abort_details) {
            put_s(&o, "\nE (panic)   ");
            put_s(&o, g_panic_abort_details);
        }
        const RvExcFrame *f = info->frame;
        if (f) {
            put_s(&o, "\nE (panic)   mepc ");   put_x(&o, (uint32_t)f->mepc);
            put_s(&o, " ra ");                  put_x(&o, (uint32_t)f->ra);
            put_s(&o, " sp ");                  put_x(&o, (uint32_t)f->sp);
            put_s(&o, " mcause ");              put_x(&o, (uint32_t)f->mcause);
            put_s(&o, " mtval ");               put_x(&o, (uint32_t)f->mtval);
            /* the stack's words that point into the firmware's code: the
             * calls under way, give or take a stale one */
            uint32_t sp = (uint32_t)f->sp;
            int found = 0;
            if (is_ram_word(sp)) {
                put_s(&o, "\nE (panic)   code above sp:");
                for (int i = 0; i < SCAN_WORDS && found < CODE_MAX; i++) {
                    uint32_t a = sp + 4u * (uint32_t)i;
                    if (!is_ram_word(a)) break;
                    uint32_t v = *(volatile const uint32_t *)a;
                    if (is_code(v)) {
                        put_s(&o, " ");
                        put_x(&o, v);
                        found++;
                    }
                }
                if (!found) put_s(&o, " none");
            } else {
                put_s(&o, "\nE (panic)   sp is not in RAM: the stack was not read");
            }
        }
        put_s(&o, "\n");
        aos_p4_logring_panic_add(line, (size_t)(o.p - line));
    }
    aos_p4_console_flush();         /* the lines the serial port had not got to yet */
    __real_esp_panic_handler(info);
}
