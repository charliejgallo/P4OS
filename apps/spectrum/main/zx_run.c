/*
 * P4OS - ZX Spectrum: the machine, running in the worker.
 *
 * The worker (core 0, beside Wi-Fi; LVGL is on core 1) loads the program
 * and runs the machine a frame at a time (a fiftieth of a second, its
 * interrupt). Nothing here touches LVGL: the game screen (zx_game.c)
 * talks to this file through a few volatile fields and the frame slots.
 *
 * Pacing, as the Emulador's and Arduboy's: the microsecond clock sets
 * each frame's deadline and the speaker's queue nudges it, so the machine
 * runs exactly as fast as the speaker plays.
 *
 * The tape: while one plays and the fast load is on, the machine runs as
 * fast as the core allows (silent, the picture a few times a second), so
 * a turbo loader's minutes go by in seconds. The tape starts by itself
 * when a program polls the EAR as a loader does (hundreds of reads a
 * frame) and stops when it has gone quiet for two seconds: the games
 * that load levels as they go find the tape where they left it.
 *
 * Frames: after each frame whose picture changed, the picture goes into
 * one of three slots, FREE -> WRITING -> READY -> READING -> FREE, and the
 * screen takes the newest. The worker never waits for it.
 */
#include "zx.h"
#include "zx_tape.h"
#include "zx_snap.h"
#include "zx_fdc.h"
#include "zx_type.h"

#include "aos_hal.h"
#include "aos_i18n.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SLOTS        3
#define FB_BYTES     (ZX_FB_W * ZX_FB_H)
#define PACE_FRAMES  3              /* frames of sound kept queued ahead   */
#define STACK_BYTES  (16 * 1024)    /* PSRAM                               */
#define STATS_MS     5000
#define TURBO_MS     40             /* a turbo burst, then the picture     */
#define LOADER_READS 400            /* EAR reads in a frame: a loader      */
#define QUIET_FRAMES 100            /* two seconds without: nobody listens */

enum { SLOT_FREE = 0, SLOT_WRITING, SLOT_READY, SLOT_READING };

static struct {
    zx_game_t            game;
    bool                 resume;
    volatile zx_run_state_t state;
    char                 err[160];
    zx_model_t           model;

    /* the screen's side */
    volatile bool        paused;
    volatile uint8_t     keys[8];
    volatile uint8_t     joy;
    volatile uint8_t     joy_type, fast, tape_snd, volume;
    volatile bool        reset_req;
    volatile int         tape_req;          /* 1 play, 2 stop, 3 rewind */

    /* the machine */
    zx_mach_t           *m;
    zx_fdc_t            *fdc;
    zx_typer_t           ty;
    int                  loud, quiet;
    volatile bool        tape_on, has_tape, turbo;
    volatile int         tape_pm;

    /* frames */
    uint8_t             *slot[SLOTS];
    volatile int         st[SLOTS];
    volatile uint32_t    seq[SLOTS];
    uint32_t             frame_seq;

    /* sound */
    bool                 spk, spk_seen;
    int32_t              dc_x, dc_y;

    float                fps, load;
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
    if (i < 0) return;                      /* the screen holds them all: next time */
    memcpy(R.slot[i], R.m->fb, FB_BYTES);
    R.m->screen_dirty = false;
    R.seq[i] = ++R.frame_seq;
    __atomic_store_n(&R.st[i], SLOT_READY, __ATOMIC_RELEASE);
}

bool zx_run_frame(uint8_t *out, uint32_t *seq)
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
    memcpy(out, R.slot[best], FB_BYTES);
    *seq = R.seq[best];
    __atomic_store_n(&R.st[best], SLOT_FREE, __ATOMIC_RELEASE);
    return true;
}

/* ---------------------------------------------------------------------------
 * Sound: the machine's samples without their constant part, at the volume
 * ------------------------------------------------------------------------ */

static void sound_out(void)
{
    zx_mach_t *m = R.m;
    int n = m->pcm_n;
    if (!R.spk || n <= 0) return;
    static const int32_t GAIN[5] = { 0, 48, 96, 160, 240 };
    int v = R.volume;
    int32_t g = GAIN[v < 0 ? 0 : v > 4 ? 4 : v];
    for (int i = 0; i < n; i++) {
        int32_t x = m->pcm[i];
        int32_t y = x - R.dc_x + ((R.dc_y * 254) >> 8);
        R.dc_x = x;
        R.dc_y = y;
        y = (y * g) >> 7;
        if (y > 32767) y = 32767;
        if (y < -32767) y = -32767;
        m->pcm[i] = (int16_t)y;
    }
    if (g) aos_hal_spk_write(m->pcm, n);
}

/* ---------------------------------------------------------------------------
 * Loading and saving
 * ------------------------------------------------------------------------ */

static uint8_t *read_all(const char *p, size_t *len)
{
    FILE *f = fopen(p, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = n > 0 ? zx_psram((size_t)n) : NULL;
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) {
        free(b);
        b = NULL;
    }
    fclose(f);
    if (b) *len = (size_t)n;
    return b;
}

static void state_save(void)
{
    size_t n = zx_state_size();
    uint8_t *b = zx_psram(n);
    if (!b) return;
    zx_state_save(R.m, R.m->tape ? zx_tape_block(R.m->tape) : -1, b);
    char p[ZX_PATH_MAX];
    zx_save_path(&R.game, "st", p, sizeof p);
    FILE *f = fopen(p, "wb");
    if (f) {
        fwrite(b, 1, n, f);
        fclose(f);
    }
    free(b);
}

static void disk_save(void)
{
    if (!R.fdc || !zx_fdc_dirty(R.fdc)) return;
    size_t n = 0;
    const uint8_t *img = zx_fdc_image(R.fdc, &n);
    char p[ZX_PATH_MAX];
    zx_save_path(&R.game, "dsk", p, sizeof p);
    FILE *f = fopen(p, "wb");
    if (!f) return;
    bool ok = fwrite(img, 1, n, f) == n;
    fclose(f);
    if (ok) zx_fdc_clean(R.fdc);
    aos_hal_log(ZX_TAG, "disk kept: %s", p);
}

static void free_all(void)
{
    if (R.m) {
        zx_tape_free(R.m->tape);
        R.m->tape = NULL;
        zx_mach_free(R.m);
        free(R.m);
        R.m = NULL;
    }
    zx_fdc_free(R.fdc);
    R.fdc = NULL;
}

static bool fail(const char *msg)
{
    snprintf(R.err, sizeof R.err, "%s", msg);
    return false;
}

static bool load(void)
{
    const zx_game_t *g = &R.game;
    uint8_t *data = NULL;
    size_t len = 0;
    if (g->basic < 0) {
        data = zx_game_read(g, &len);
        if (!data) return fail(_("No se pudo leer el programa"));
    }

    /* the model: the snapshot's own, the +3 for a disk, else the setting */
    int model = g->basic >= 0 ? g->basic : R.model;
    bool snap = g->kind == ZX_K_Z80 || g->kind == ZX_K_SNA;
    if (snap) {
        model = zx_snap_model(data, len, g->kind == ZX_K_SNA);
        if (model < 0) {
            free(data);
            return fail(_("Este snapshot es de una máquina que la app no tiene"));
        }
    } else if (g->kind == ZX_K_DSK) {
        model = ZX_PLUS3;
    }
    R.model = (zx_model_t)model;

    R.m = zx_psram(sizeof(zx_mach_t));
    if (!R.m || !zx_mach_alloc(R.m)) {
        free(data);
        return fail(_("Falta memoria"));
    }
    zx_mach_t *m = R.m;
    if (model == ZX_PLUS3) {
        R.fdc = zx_fdc_new();
        m->fdc = R.fdc;
    }
    const uint8_t *rom[4];
    zx_roms((zx_model_t)model, rom);
    zx_mach_setup(m, (zx_model_t)model, rom);
    m->joy_type = R.joy_type;
    m->fast_load = R.fast;
    m->tape_sound = R.tape_snd;

    /* a disk: the copy the program wrote to, if there is one */
    if (g->kind == ZX_K_DSK) {
        char p[ZX_PATH_MAX];
        zx_save_path(g, "dsk", p, sizeof p);
        size_t kl = 0;
        uint8_t *kept = read_all(p, &kl);
        if (kept) {
            free(data);
            data = kept;
            len = kl;
        }
        if (!zx_fdc_insert(R.fdc, data, len)) {
            data = NULL;
            return fail(_("El disco está dañado o no es de +3"));
        }
        data = NULL;
    } else if (g->kind == ZX_K_TAP || g->kind == ZX_K_TZX) {
        m->tape = zx_tape_load(data, len, g->kind == ZX_K_TZX);
        if (!m->tape) {
            free(data);
            return fail(_("La cinta está dañada"));
        }
        data = NULL;
    }

    /* where it was left, if it was */
    bool resumed = false;
    if (R.resume) {
        char p[ZX_PATH_MAX];
        zx_save_path(g, "st", p, sizeof p);
        size_t sl = 0;
        uint8_t *st = read_all(p, &sl);
        int block = -1;
        if (st && zx_state_model(st, sl) == model && zx_state_load(m, st, sl, &block)) {
            resumed = true;
            if (m->tape && block >= 0) zx_tape_seek(m->tape, block);
        }
        free(st);
        aos_hal_log(ZX_TAG, "state %s", resumed ? "resumed" : "none: from the start");
    }
    if (!resumed) {
        if (snap) {
            bool ok = zx_snap_load(m, data, len, g->kind == ZX_K_SNA);
            if (!ok) {
                free(data);
                return fail(_("El snapshot está dañado"));
            }
        } else if (m->tape || g->kind == ZX_K_DSK) {
            zx_type_load(&R.ty, (zx_model_t)model);       /* LOAD "", or the menu's loader */
        }
    }
    free(data);
    aos_hal_log(ZX_TAG, "%s on the %s%s", g->title, zx_model_name((zx_model_t)model),
                m->tape ? ", tape in" : R.fdc && zx_fdc_has_disk(R.fdc) ? ", disk in" : "");
    return true;
}

/* ---------------------------------------------------------------------------
 * The worker
 * ------------------------------------------------------------------------ */

static void requests(void)
{
    zx_mach_t *m = R.m;
    m->joy_type = R.joy_type;
    m->fast_load = R.fast;
    m->tape_sound = R.tape_snd;
    if (R.reset_req) {
        R.reset_req = false;
        disk_save();
        zx_mach_reset(m);
        if (R.fdc) zx_fdc_reset(R.fdc);
        if (m->tape) {
            zx_tape_rewind(m->tape);
            zx_type_load(&R.ty, m->model);
        } else if (R.fdc && zx_fdc_has_disk(R.fdc)) {
            zx_type_load(&R.ty, m->model);
        }
    }
    int tr = R.tape_req;
    if (tr && m->tape) {
        if (tr == 1) {
            if (zx_tape_ended(m->tape)) zx_tape_rewind(m->tape);
            zx_tape_play(m, true);
        } else if (tr == 2) {
            zx_tape_play(m, false);
        } else {
            zx_tape_rewind(m->tape);
        }
        R.loud = R.quiet = 0;
    }
    R.tape_req = 0;
}

/* the tape by itself: on when a loader listens, off when nobody does */
static void tape_auto(void)
{
    zx_mach_t *m = R.m;
    if (!m->tape) return;
    if (zx_tape_playing(m->tape)) {
        R.quiet = m->tape_reads < LOADER_READS / 8 ? R.quiet + 1 : 0;
        if (R.quiet >= QUIET_FRAMES) {
            zx_tape_play(m, false);
            R.quiet = 0;
            aos_hal_log(ZX_TAG, "tape stopped: nobody listens (block %d of %d)", zx_tape_block(m->tape),
                        zx_tape_blocks(m->tape));
        }
    } else if (!zx_tape_ended(m->tape)) {
        R.loud = m->tape_reads >= LOADER_READS ? R.loud + 1 : 0;
        if (R.loud >= 3) {
            zx_tape_play(m, true);
            R.loud = 0;
            aos_hal_log(ZX_TAG, "tape started: a loader listens (block %d)", zx_tape_block(m->tape));
        }
    }
    R.tape_on = zx_tape_playing(m->tape);
    R.tape_pm = zx_tape_permille(m->tape);
}

static void one_frame(void)
{
    zx_mach_t *m = R.m;
    for (int i = 0; i < 8; i++) m->keys[i] = R.keys[i];
    m->joy = R.joy;
    zx_type_frame(&R.ty, m);
    zx_mach_frame(m);
    tape_auto();
}

static void worker(void *arg)
{
    (void)arg;
    uint64_t t0 = aos_hal_uptime_us();
    if (!load()) {
        R.state = ZX_RUN_ERROR;
        aos_hal_log(ZX_TAG, "load failed: %s", R.err);
        return;
    }
    aos_hal_log(ZX_TAG, "ready in %u ms", (unsigned)((aos_hal_uptime_us() - t0) / 1000));
    zx_mach_t *m = R.m;
    R.has_tape = m->tape != NULL;
    R.spk_seen = false;
    R.dc_x = R.dc_y = 0;
    R.spk = aos_hal_spk_open(ZX_AUDIO_RATE);
    if (!R.spk) aos_hal_log(ZX_TAG, "no speaker: playing silent");
    R.state = ZX_RUN_RUNNING;

    const uint32_t period_us = m->frame_t * 1000u / (m->clock / 1000u);
    const int pace = ZX_AUDIO_RATE * PACE_FRAMES / 50;
    uint64_t next = aos_hal_uptime_us();
    uint32_t last_yield = (uint32_t)aos_hal_uptime_ms(), stats_ms = last_yield;
    uint32_t n_frames = 0;
    uint64_t busy_us = 0;

    while (!aos_hal_worker_should_stop()) {
        uint32_t now_ms = (uint32_t)aos_hal_uptime_ms();
        requests();
        if (R.paused) {
            aos_hal_worker_sleep(10);
            next = aos_hal_uptime_us();
            continue;
        }

        /* the tape playing with the fast load: as fast as it goes */
        if (m->tape && zx_tape_playing(m->tape) && R.fast) {
            R.turbo = true;
            uint64_t t = aos_hal_uptime_us(), until = t + TURBO_MS * 1000u;
            int k = 0;
            while (aos_hal_uptime_us() < until && zx_tape_playing(m->tape) && !R.paused && !R.reset_req &&
                   !R.tape_req) {
                one_frame();
                k++;
            }
            n_frames += (uint32_t)k;
            busy_us += aos_hal_uptime_us() - t;
            publish();
            aos_hal_worker_sleep(2);
            last_yield = now_ms;
            next = aos_hal_uptime_us();
            R.spk_seen = false;
            continue;
        }
        R.turbo = false;

        uint64_t t = aos_hal_uptime_us();
        one_frame();
        if (m->screen_dirty) publish();
        sound_out();
        busy_us += aos_hal_uptime_us() - t;
        n_frames++;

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
            R.fps = n_frames * 1000.0f / dt;
            R.load = (float)(uint32_t)busy_us / (dt * 10.0f);
            aos_hal_log(ZX_TAG, "%s (%s): %.1f frames/s, cpu %.0f%% of real time%s", R.game.key,
                        zx_model_name(m->model), (double)R.fps, (double)R.load, R.turbo ? ", tape turbo" : "");
            stats_ms = now_ms;
            n_frames = 0;
            busy_us = 0;
        }
    }

    disk_save();
    if (R.save_state) state_save();
    if (R.spk) aos_hal_spk_close();
    R.spk = false;
    R.state = ZX_RUN_IDLE;
}

/* ---------------------------------------------------------------------------
 * From the screen
 * ------------------------------------------------------------------------ */

void zx_run_config(const zx_cfg_t *c)
{
    R.joy_type = c->joy;
    R.fast = c->fast;
    R.tape_snd = c->tape_snd;
    R.volume = c->volume;
}

bool zx_run_start(const zx_game_t *g, const zx_cfg_t *c, bool resume)
{
    if (R.state == ZX_RUN_LOADING || R.state == ZX_RUN_RUNNING) return false;
    aos_hal_worker_stop();
    free_all();
    R.game = *g;
    R.resume = resume;
    R.model = c->model == ZX_MODEL_AUTO || c->model >= ZX_MODEL_N ? ZX_128K : (zx_model_t)c->model;
    zx_run_config(c);
    R.err[0] = 0;
    R.paused = false;
    R.reset_req = false;
    R.tape_req = 0;
    R.joy = 0;
    for (int i = 0; i < 8; i++) R.keys[i] = 0x1F;
    memset(&R.ty, 0, sizeof R.ty);
    R.loud = R.quiet = 0;
    R.tape_on = R.has_tape = R.turbo = false;
    R.tape_pm = 0;
    R.save_state = false;
    R.fps = R.load = 0;
    for (int i = 0; i < SLOTS; i++) {
        if (!R.slot[i]) R.slot[i] = zx_psram(FB_BYTES);
        if (!R.slot[i]) {
            snprintf(R.err, sizeof R.err, "%s", _("Falta memoria"));
            R.state = ZX_RUN_ERROR;
            return false;
        }
        R.st[i] = SLOT_FREE;
        R.seq[i] = 0;
    }
    R.frame_seq = 0;
    R.state = ZX_RUN_LOADING;
    if (!aos_hal_worker_start_on("spectrum", worker, NULL, STACK_BYTES, 0, 3)) {
        snprintf(R.err, sizeof R.err, "%s", _("Otra app está usando el procesador"));
        R.state = ZX_RUN_ERROR;
        return false;
    }
    return true;
}

void zx_run_stop(bool save_state)
{
    R.save_state = save_state && R.state == ZX_RUN_RUNNING;
    R.paused = false;
    aos_hal_worker_stop();
    R.state = ZX_RUN_IDLE;
    free_all();
    for (int i = 0; i < SLOTS; i++) {
        free(R.slot[i]);
        R.slot[i] = NULL;
    }
}

zx_run_state_t zx_run_state(void) { return R.state; }
const char *zx_run_error(void) { return R.err; }
void zx_run_pause(bool paused) { R.paused = paused; }
void zx_run_reset(void) { R.reset_req = true; }
zx_model_t zx_run_model(void) { return R.model; }

void zx_run_input(const uint8_t keys[8], uint8_t joy)
{
    for (int i = 0; i < 8; i++) R.keys[i] = keys[i];
    R.joy = joy;
}

bool zx_run_tape(bool *playing, int *permille, bool *turbo)
{
    if (playing) *playing = R.tape_on;
    if (permille) *permille = R.tape_pm;
    if (turbo) *turbo = R.turbo;
    return R.has_tape;
}

void zx_run_tape_play(bool on) { R.tape_req = on ? 1 : 2; }
void zx_run_tape_rewind(void) { R.tape_req = 3; }

void zx_run_stats(float *fps, float *load)
{
    if (fps) *fps = R.fps;
    if (load) *load = R.load;
}
