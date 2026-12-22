/*
 * P4OS - the firmware's fonts: opened when first used, one compressed
 * glyph at a time.
 *
 * Opened when first used. The glyphs' bitmaps are zlib in the flash
 * (tools/font_z.py): 1.55 MB in half of that. The first glyph measured
 * of a font inflates the whole font into PSRAM, where it stays: the firmware's
 * constants were copied there at boot in any case, so what is drawn from is
 * no slower than it was, and a size nobody uses takes nothing. Measured
 * and not drawn, because text is laid out in the interface's thread and
 * drawn in LVGL's two draw threads, whose 4 KB stacks were left with 920
 * bytes by the decompressor (seen on the board, 2026-12-21). On the
 * board the decompressor is the P4's ROM's (tinfl, no flash spent), as for
 * the built-in language (aos_i18n.c); the simulator has zlib. If there is
 * no memory for it the glyph is not drawn, and the next one tries again.
 *
 * They are closed when a game or a big app opens (aos_font_z_let_go, called
 * by aos_ui_open): it opens again the few it writes with. What was already
 * laid out, the status bar for one, is then drawn with no measuring first,
 * and its font opens from a draw thread: so on the board the decompressor
 * always runs in a task of its own, with its stack in PSRAM.
 *
 * One compressed glyph at a time. The fonts from 24 px up are also
 * RLE-compressed by LVGL's own format (tools/gen_fonts.py). LVGL 9.5's
 * decoder keeps its state in one global (LV_GLOBAL_DEFAULT()->
 * font_fmt_rle), and the board draws with two software draw units, one on
 * each core: two glyphs decompressed at once trampled each other, and big
 * text came out as noise on the board while the simulator, with one unit,
 * drew it right (2026-10-21). So those take a lock; plain ones only take it
 * to be opened.
 */
#include "aos_font_z.h"

#include <pthread.h>
#include <stdlib.h>

#ifdef AOS_SIM
#include <zlib.h>
#else
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "miniz.h"
#endif

static pthread_mutex_t s_mx = PTHREAD_MUTEX_INITIALIZER;
static uint32_t s_mem;
static aos_font_live_t *s_open;

uint32_t aos_font_z_mem(void) { return s_mem; }

uint32_t aos_font_z_let_go(void)
{
    pthread_mutex_lock(&s_mx);
    uint32_t had = s_mem;
    while (s_open) {
        aos_font_live_t *l = s_open;
        s_open = l->next;
        free((void *)l->bitmap);
        l->next = NULL;
        __atomic_store_n(&l->bitmap, NULL, __ATOMIC_RELEASE);
    }
    s_mem = 0;
    pthread_mutex_unlock(&s_mx);
    return had;
}

static bool inflate_here(const aos_font_z_t *z, uint8_t *out)
{
#ifdef AOS_SIM
    uLongf n = z->len;
    return uncompress(out, &n, z->z, z->zlen) == Z_OK && n == z->len;
#else
    tinfl_decompressor *d = malloc(sizeof *d);      /* 11 KB: too much for a draw thread's stack */
    if (!d) return false;
    tinfl_init(d);
    size_t in = z->zlen, n = z->len;
    tinfl_status st = tinfl_decompress(d, z->z, &in, out, out, &n,
                                       TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
    free(d);
    return st == TINFL_STATUS_DONE && n == z->len;
#endif
}

#ifdef AOS_SIM
#define inflate_all(f, z, out) inflate_here(z, out)
#else
typedef struct {
    const lv_font_t *f;
    const aos_font_z_t *z;
    uint8_t *out;
    bool ok;
    SemaphoreHandle_t done;
} job_t;

static void inflate_task(void *arg)
{
    job_t *j = arg;
    int64_t t0 = esp_timer_get_time();
    j->ok = inflate_here(j->z, j->out);
    /* said from here: writing a line of the log took 1.7 KB of the draw
     * thread's 4 (1116 bytes left, on the board, 2026-12-21) */
    if (j->ok)
        ESP_LOGI("font", "%d px high: %u KB opened in %d ms", (int)j->f->line_height, (unsigned)(j->z->len / 1024),
                 (int)((esp_timer_get_time() - t0) / 1000));
    xSemaphoreGive(j->done);
    vTaskSuspend(NULL);                 /* inflate_all deletes it: its stack is on the heap */
}

static bool inflate_all(const lv_font_t *f, const aos_font_z_t *z, uint8_t *out)
{
    StaticSemaphore_t mem;
    job_t j = { .f = f, .z = z, .out = out, .done = xSemaphoreCreateBinaryStatic(&mem) };
    TaskHandle_t t;
    if (xTaskCreatePinnedToCoreWithCaps(inflate_task, "font", 4096, &j, uxTaskPriorityGet(NULL), &t, tskNO_AFFINITY,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS)
        return false;
    xSemaphoreTake(j.done, portMAX_DELAY);
    vTaskDeleteWithCaps(t);
    return j.ok;
}
#endif

/* The font's bitmaps, opened if they were not. Both draw threads can ask at
 * once: the pointer is published after the bitmaps are there. */
static const uint8_t *open_font(const lv_font_t *f, const aos_font_z_t *z)
{
    const uint8_t *b = __atomic_load_n(&z->live->bitmap, __ATOMIC_ACQUIRE);
    if (b) return b;
    pthread_mutex_lock(&s_mx);
    b = z->live->bitmap;
    if (!b) {
        uint8_t *out = malloc(z->len);
        if (out && inflate_all(f, z, out)) {
            b = out;
            s_mem += z->len;
            z->live->next = s_open;
            s_open = z->live;
            __atomic_store_n(&z->live->bitmap, b, __ATOMIC_RELEASE);
        } else {
            free(out);
            if (!z->live->warned) {
                z->live->warned = true;
                LV_LOG_WARN("a font %d px high (%u bytes) could not be opened", (int)f->line_height, (unsigned)z->len);
            }
        }
    }
    pthread_mutex_unlock(&s_mx);
    return b;
}

bool aos_font_z_dsc(const lv_font_t *f, lv_font_glyph_dsc_t *out, uint32_t letter, uint32_t next)
{
    /* only a font that has the letter: a fallback asked in vain stays closed */
    if (!lv_font_get_glyph_dsc_fmt_txt(f, out, letter, next)) return false;
    open_font(f, f->user_data);
    return true;
}

const void *aos_font_z_bitmap(lv_font_glyph_dsc_t *g, lv_draw_buf_t *buf)
{
    const lv_font_t *f = g->resolved_font;
    const uint8_t *b = open_font(f, f->user_data);
    if (!b) return NULL;
    /* LVGL's function reads the bitmaps through the font: a copy of it on
     * the stack, with them in place; the font itself stays constant */
    lv_font_fmt_txt_dsc_t d = *(const lv_font_fmt_txt_dsc_t *)f->dsc;
    d.glyph_bitmap = b;
    lv_font_t tmp = *f;
    tmp.dsc = &d;
    g->resolved_font = &tmp;
    bool rle = d.bitmap_format != LV_FONT_FMT_TXT_PLAIN;
    if (rle) pthread_mutex_lock(&s_mx);
    const void *r = lv_font_get_bitmap_fmt_txt(g, buf);
    if (rle) pthread_mutex_unlock(&s_mx);
    g->resolved_font = f;
    return r;
}
