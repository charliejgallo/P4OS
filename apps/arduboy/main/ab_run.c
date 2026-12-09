/*
 * P4OS - Arduboy: the machine, running in the worker.
 *
 * The worker (core 0, beside Wi-Fi; LVGL is on core 1) loads the game and
 * runs the machine a sixtieth of a second at a time. Nothing here touches
 * LVGL: the game screen (ab_game.c) talks to this file through a few
 * volatile fields and the frame slots.
 *
 * Pacing, as the Emulador's: the microsecond clock sets each step's
 * deadline and the speaker's ring nudges it, so the machine runs exactly
 * as fast as the speaker plays and the two never drift. A machine that
 * falls behind (it cannot here: an Arduboy is small) simply starts over
 * from now.
 *
 * Frames: after each step the display's picture (one byte a pixel, already
 * averaged over the frames the game drew in the step) goes into one of
 * three slots, FREE -> WRITING -> READY -> READING -> FREE, and the screen
 * takes the newest. The worker never waits for it.
 *
 * Sound: 31250 samples a second out of the machine, softened (the piezo
 * plays square waves; a one-pole low-pass takes the edge off) and without
 * their constant part, to the system's streaming speaker.
 */
#include "ab.h"

#include "aos_hal.h"
#include "aos_i18n.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
#include "esp_heap_caps.h"
#endif

#define SLOTS       3
#define STEP_HZ     60
#define PACE_STEPS  3               /* steps of sound kept queued ahead   */
#define STACK_BYTES (16 * 1024)     /* PSRAM                              */
#define STATS_MS    5000
#define FLUSH_MS    30000           /* the EEPROM, if the game wrote it   */

enum { SLOT_FREE = 0, SLOT_WRITING, SLOT_READY, SLOT_READING };

static struct {
    ab_game_t            game;
    bool                 resume;
    volatile ab_run_state_t state;
    char                 err[160];

    /* the screen's side */
    volatile bool        paused;
    volatile uint8_t     buttons;
    volatile int         volume;
    volatile bool        reset_req;

    /* the machine */
    ab_mach_t           *m;
    uint8_t             *flash;
    ab_op_t             *dec;
    uint8_t             *fx;
    uint32_t             fx_len, fx_save_off;

    /* frames */
    ab_screen_t         *slot[SLOTS];
    volatile int         st[SLOTS];
    volatile uint32_t    seq[SLOTS];
    uint32_t             frame_seq;

    /* sound */
    bool                 spk, spk_seen;
    int16_t             *pcm;
    int32_t              lp, dc_x, dc_y;

    /* measuring */
    float                fps, load;
    uint32_t             irqs;
    bool                 save_state;
} R;

static bool cas(volatile int *p, int from, int to)
{
    int expected = from;
    return __atomic_compare_exchange_n(p, &expected, to, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}

/* ---------------------------------------------------------------------------
 * Frames
 * ------------------------------------------------------------------------ */

static int grab_slot(void)
{
    for (int i = 0; i < SLOTS; i++)
        if (cas(&R.st[i], SLOT_FREE, SLOT_WRITING)) return i;
    int best = -1;
    uint32_t bs = 0;
    for (int i = 0; i < SLOTS; i++) {
        if (R.st[i] == SLOT_READY && (best < 0 || R.seq[i] < bs)) {
            best = i;
            bs = R.seq[i];
        }
    }
    if (best >= 0 && cas(&R.st[best], SLOT_READY, SLOT_WRITING)) return best;
    return -1;
}

static void publish(void)
{
    int i = grab_slot();
    if (i < 0) {
        static ab_screen_t scratch;                 /* the screen holds them all: drop it */
        ab_display_grab(R.m, &scratch);
        return;
    }
    /* only a copy here: turning it into pixels is the screen's work, on
     * LVGL's core, so the machine has this one to itself */
    ab_display_grab(R.m, R.slot[i]);
    R.seq[i] = ++R.frame_seq;
    __atomic_store_n(&R.st[i], SLOT_READY, __ATOMIC_RELEASE);
}

bool ab_run_frame(uint8_t *out, uint32_t *seq, uint8_t *led)
{
    int best = -1;
    uint32_t bs = 0;
    for (int i = 0; i < SLOTS; i++) {
        if (R.st[i] == SLOT_READY && R.seq[i] > *seq && (best < 0 || R.seq[i] > bs)) {
            best = i;
            bs = R.seq[i];
        }
    }
    if (best < 0 || !cas(&R.st[best], SLOT_READY, SLOT_READING)) return false;
    ab_screen_render(R.slot[best], out);
    *seq = R.seq[best];
    if (led) *led = R.slot[best]->led;
    __atomic_store_n(&R.st[best], SLOT_FREE, __ATOMIC_RELEASE);
    return true;
}

/* ---------------------------------------------------------------------------
 * Sound
 * ------------------------------------------------------------------------ */

static void sound_out(void)
{
    int n = ab_audio_take(R.m, R.pcm, AB_AUDIO_MAX);
    if (!R.spk || n <= 0) return;
    int vol = R.volume;
    static const int32_t GAIN[5] = { 0, 64, 128, 192, 256 };
    int32_t g = GAIN[vol < 0 ? 0 : vol > 4 ? 4 : vol];
    for (int i = 0; i < n; i++) {
        int32_t x = R.pcm[i];
        /* low-pass, about 7 kHz at this rate: the square waves less shrill */
        R.lp += ((x - R.lp) * 3) >> 2;
        /* without the constant part: a pin left high is silence */
        int32_t y = R.lp - R.dc_x + ((R.dc_y * 253) >> 8);
        R.dc_x = R.lp;
        R.dc_y = y;
        y = (y * g) >> 8;
        if (y > 32767) y = 32767;
        if (y < -32767) y = -32767;
        R.pcm[i] = (int16_t)y;
    }
    if (g) aos_hal_spk_write(R.pcm, n);
}

/* ---------------------------------------------------------------------------
 * Files
 * ------------------------------------------------------------------------ */

static void eeprom_load(void)
{
    char p[AB_PATH_MAX];
    ab_save_path(&R.game, "eep", p, sizeof p);
    FILE *f = fopen(p, "rb");
    if (!f) return;
    size_t n = fread(R.m->eeprom, 1, AB_EEPROM_BYTES, f);
    fclose(f);
    aos_hal_log(AB_TAG, "EEPROM: %u bytes from %s", (unsigned)n, p);
}

static void flush(void)
{
    char p[AB_PATH_MAX];
    if (R.m->eeprom_dirty) {
        ab_save_path(&R.game, "eep", p, sizeof p);
        FILE *f = fopen(p, "wb");
        if (f) {
            bool ok = fwrite(R.m->eeprom, 1, AB_EEPROM_BYTES, f) == AB_EEPROM_BYTES;
            fclose(f);
            if (ok) R.m->eeprom_dirty = false;
        }
    }
    if (R.m->fx_dirty && R.fx && R.fx_len > R.fx_save_off) {
        ab_save_path(&R.game, "fxs", p, sizeof p);
        FILE *f = fopen(p, "wb");
        if (f) {
            size_t n = R.fx_len - R.fx_save_off;
            bool ok = fwrite(R.fx + R.fx_save_off, 1, n, f) == n;
            fclose(f);
            if (ok) R.m->fx_dirty = false;
        }
    }
}

static void state_save(void)
{
    size_t n = ab_state_size();
    uint8_t *b = ab_psram(n);
    if (!b) return;
    ab_state_save(R.m, b);
    char p[AB_PATH_MAX];
    ab_save_path(&R.game, "st", p, sizeof p);
    FILE *f = fopen(p, "wb");
    if (f) {
        fwrite(b, 1, n, f);
        fclose(f);
    }
    free(b);
}

static bool state_load(void)
{
    char p[AB_PATH_MAX];
    ab_save_path(&R.game, "st", p, sizeof p);
    FILE *f = fopen(p, "rb");
    if (!f) return false;
    size_t n = ab_state_size();
    uint8_t *b = ab_psram(n);
    bool ok = b && fread(b, 1, n, f) == n && ab_state_load(R.m, b, n);
    fclose(f);
    free(b);
    aos_hal_log(AB_TAG, "state %s", ok ? "resumed" : "not usable: from the start");
    return ok;
}

/* ---------------------------------------------------------------------------
 * The worker
 * ------------------------------------------------------------------------ */

static void free_all(void)
{
    free(R.m);
    free(R.flash);
    free(R.dec);
    free(R.fx);
    free(R.pcm);
    R.m = NULL;
    R.flash = NULL;
    R.dec = NULL;
    R.fx = NULL;
    R.pcm = NULL;
    R.fx_len = R.fx_save_off = 0;
}

/* The machine's own state (its registers, I/O and 2.5 KB of SRAM, ~12 KB
 * in all) in internal RAM when there is some to spare: every emulated
 * instruction reads and writes it, and on the board the interpreter
 * shares the caches with LVGL drawing on the other core (docs/MEMORY.md:
 * real time is a reason for internal RAM). The program and its decoded
 * table (32 and 128 KB) stay in PSRAM, read through the cache. */
static ab_mach_t *mach_alloc(bool *internal)
{
    *internal = false;
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    if (hi > sizeof(ab_mach_t) + 96 * 1024) {           /* and leave the system its room */
        ab_mach_t *m = heap_caps_malloc(sizeof(ab_mach_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT | MALLOC_CAP_DMA);
        if (m) {
            *internal = true;
            return m;
        }
    }
#endif
    return ab_psram(sizeof(ab_mach_t));
}

static bool load(void)
{
    bool internal;
    R.m = mach_alloc(&internal);
    aos_hal_log(AB_TAG, "machine: %u bytes in %s RAM", (unsigned)sizeof(ab_mach_t), internal ? "internal" : "PSRAM");
    R.flash = ab_psram(AB_FLASH_BYTES);
    R.dec = ab_psram((AB_FLASH_WORDS + 2) * sizeof(ab_op_t));
    R.pcm = ab_psram(AB_AUDIO_MAX * sizeof(int16_t));
    if (!R.m || !R.flash || !R.dec || !R.pcm) {
        snprintf(R.err, sizeof R.err, "%s", _("Falta memoria"));
        return false;
    }
    ab_init(R.m, R.flash, R.dec);

    char *hex = NULL;
    size_t hex_len = 0;
    char err[96] = "";
    if (!ab_game_load(&R.game, &hex, &hex_len, &R.fx, &R.fx_len, &R.fx_save_off, err, sizeof err)) {
        snprintf(R.err, sizeof R.err, "%s", _("No se pudo leer el juego"));
        aos_hal_log(AB_TAG, "load %s: %s", R.game.path, err);
        return false;
    }
    bool ok = ab_load_hex(R.m, hex, hex_len, err, sizeof err);
    free(hex);
    if (!ok) {
        snprintf(R.err, sizeof R.err, "%s", _("El archivo .hex está dañado"));
        aos_hal_log(AB_TAG, "hex %s: %s", R.game.path, err);
        return false;
    }
    if (R.fx) ab_set_fx(R.m, R.fx, R.fx_len);
    eeprom_load();
    ab_reset(R.m);
    if (R.resume) state_load();
    aos_hal_log(AB_TAG, "%s loaded%s%s", R.game.title, R.fx ? ", FX data " : "", R.fx ? "yes" : "");
    return true;
}

static void worker(void *arg)
{
    (void)arg;
    uint64_t t0 = aos_hal_uptime_us();
    if (!load()) {
        R.state = AB_RUN_ERROR;
        return;
    }
    aos_hal_log(AB_TAG, "ready in %u ms", (unsigned)((aos_hal_uptime_us() - t0) / 1000));
    R.spk_seen = false;
    R.lp = R.dc_x = R.dc_y = 0;
    R.spk = aos_hal_spk_open(AB_AUDIO_RATE);
    if (!R.spk) aos_hal_log(AB_TAG, "no speaker: playing silent");
    R.state = AB_RUN_RUNNING;

    const uint32_t cycles = AB_CLOCK / STEP_HZ;
    const uint32_t period_us = 1000000 / STEP_HZ;
    const int pace = AB_AUDIO_RATE * PACE_STEPS / STEP_HZ;
    uint64_t next = aos_hal_uptime_us();
    uint32_t last_yield = (uint32_t)aos_hal_uptime_ms(), last_flush = last_yield, stats_ms = last_yield;
    uint32_t n_steps = 0, n_irq0 = R.m->n_irq;
    uint64_t busy_us = 0, sleep0 = R.m->sleep_cycles, cyc0 = R.m->cycle;

    while (!aos_hal_worker_should_stop()) {
        uint32_t now_ms = (uint32_t)aos_hal_uptime_ms();
        if (now_ms - last_flush > FLUSH_MS) {
            last_flush = now_ms;
            flush();
        }
        if (R.reset_req) {
            R.reset_req = false;
            flush();
            ab_reset(R.m);
        }
        if (R.paused) {
            aos_hal_worker_sleep(10);
            next = aos_hal_uptime_us();
            continue;
        }

        uint64_t t = aos_hal_uptime_us();
        ab_set_buttons(R.m, R.buttons);
        ab_run(R.m, cycles);
        publish();
        sound_out();
        busy_us += aos_hal_uptime_us() - t;
        n_steps++;

        next += period_us;
        if (R.spk && R.volume > 0) {
            int q = aos_hal_spk_queued();
            if (q > 0) R.spk_seen = true;
            if (R.spk_seen) {
                if (q > pace * 2) next += period_us / 8;
                else if (q < pace / 2) next -= period_us / 8;
            }
        }
        uint64_t n = aos_hal_uptime_us();
        if (n < next) {
            uint32_t wait = (uint32_t)(next - n) / 1000;
            if (wait) {
                aos_hal_worker_sleep(wait);
                last_yield = now_ms;
            }
        } else if (n - next > 8ull * period_us) {
            next = n;                                   /* hopelessly behind: start over */
        }
        if (now_ms - last_yield > 1000) {
            last_yield = now_ms;
            aos_hal_worker_sleep(1);                    /* core 0's idle task is watched */
        }
        if (now_ms - stats_ms >= STATS_MS) {
            uint32_t dt = now_ms - stats_ms;
            uint64_t cyc = R.m->cycle - cyc0;
            R.fps = n_steps * 1000.0f / dt;
            R.load = (float)busy_us / (dt * 10.0f);
            R.irqs = R.m->n_irq - n_irq0;
            uint32_t asleep = cyc ? (uint32_t)((R.m->sleep_cycles - sleep0) * 100 / cyc) : 0;
            aos_hal_log(AB_TAG, "%s: %.1f steps/s, cpu %.0f%% of real time, game asleep %u%%, %u irq/s",
                        R.game.key, (double)R.fps, (double)R.load, (unsigned)asleep,
                        (unsigned)(R.irqs * 1000 / dt));
            stats_ms = now_ms;
            n_steps = 0;
            busy_us = 0;
            n_irq0 = R.m->n_irq;
            sleep0 = R.m->sleep_cycles;
            cyc0 = R.m->cycle;
        }
    }

    flush();
    if (R.save_state) state_save();
    if (R.spk) aos_hal_spk_close();
    R.spk = false;
    R.state = AB_RUN_IDLE;
}

/* ---------------------------------------------------------------------------
 * From the screen
 * ------------------------------------------------------------------------ */

bool ab_run_start(const ab_game_t *g, bool resume)
{
    if (R.state == AB_RUN_LOADING || R.state == AB_RUN_RUNNING) return false;
    aos_hal_worker_stop();
    free_all();
    R.game = *g;
    R.resume = resume;
    R.err[0] = 0;
    R.paused = false;
    R.reset_req = false;
    R.buttons = 0;
    R.save_state = false;
    R.fps = R.load = 0;
    for (int i = 0; i < SLOTS; i++) {
        if (!R.slot[i]) R.slot[i] = ab_psram(sizeof(ab_screen_t));
        if (!R.slot[i]) {
            snprintf(R.err, sizeof R.err, "%s", _("Falta memoria"));
            R.state = AB_RUN_ERROR;
            return false;
        }
        memset(R.slot[i], 0, sizeof(ab_screen_t));
        R.st[i] = SLOT_FREE;
        R.seq[i] = 0;
    }
    R.frame_seq = 0;
    R.state = AB_RUN_LOADING;
    if (!aos_hal_worker_start_on("arduboy", worker, NULL, STACK_BYTES, 0, 3)) {
        snprintf(R.err, sizeof R.err, "%s", _("Otra app está usando el procesador"));
        R.state = AB_RUN_ERROR;
        return false;
    }
    return true;
}

void ab_run_stop(bool save_state)
{
    R.save_state = save_state && R.state == AB_RUN_RUNNING;
    R.paused = false;
    aos_hal_worker_stop();
    R.state = AB_RUN_IDLE;
    free_all();
    for (int i = 0; i < SLOTS; i++) {
        free(R.slot[i]);
        R.slot[i] = NULL;
    }
}

ab_run_state_t ab_run_state(void) { return R.state; }
const char *ab_run_error(void) { return R.err; }
void ab_run_pause(bool paused) { R.paused = paused; }
void ab_run_buttons(uint8_t b) { R.buttons = b; }
void ab_run_volume(int v) { R.volume = v; }
void ab_run_reset(void) { R.reset_req = true; }

void ab_run_stats(float *fps, float *load, uint32_t *irqs)
{
    if (fps) *fps = R.fps;
    if (load) *load = R.load;
    if (irqs) *irqs = R.irqs;
}
