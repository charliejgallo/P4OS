/*
 * P4OS - TI-99/4A: the machine, running in the worker.
 *
 * The worker (core 0, beside Wi-Fi; LVGL is on core 1) builds the machine
 * (the system ROMs from bios/, the 32K, the disk card, the cartridge, the
 * disks) and runs it a frame at a time, sixty a second. Nothing here
 * touches LVGL: the game screen (ti_game.c) talks to this file through a
 * few volatile fields and the frame slots.
 *
 * Pacing, as the Emulador's and the Spectrum's: the microsecond clock sets
 * each frame's deadline and the speaker's queue nudges it, so the machine
 * runs exactly as fast as the speaker plays.
 *
 * A cartridge is chosen in the console's menu by itself (a key at the
 * title screen, then 2), as a person would; a disk goes in its drive and
 * the cartridge chosen for it (Extended BASIC runs DSK1.LOAD by itself).
 * Disks change while the machine runs: the one taken out is kept, if the
 * machine wrote to it, in .save/ beside the original.
 *
 * Frames: after each frame, the picture goes into one of three slots,
 * FREE -> WRITING -> READY -> READING -> FREE, and the screen takes the
 * newest. The worker never waits for it.
 */
#include "ti.h"
#include "ti_type.h"

#include "aos_hal.h"
#include "aos_i18n.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SLOTS        3
#define FB_BYTES     (TI_FB_W * TI_FB_H)
#define PACE_FRAMES  3              /* frames of sound kept queued ahead   */
#define STACK_BYTES  (16 * 1024)    /* PSRAM                               */
#define STATS_MS     5000

enum { SLOT_FREE = 0, SLOT_WRITING, SLOT_READY, SLOT_READING };

static struct {
    ti_game_t            game;
    ti_slots_t           slots;
    ti_game_t           *list;              /* the cartridges and disks the slots name */
    int                  nlist;
    bool                 resume;
    volatile ti_run_state_t state;
    char                 err[160];
    ti_cfg_t             cfg;

    /* the screen's side */
    volatile bool        paused;
    volatile uint8_t     keys[8];
    volatile bool        alpha;
    volatile uint8_t     joy[2];
    volatile uint8_t     volume;
    volatile bool        reset_req;
    volatile int         disk_req;          /* 1 + the drive whose disk changes */
    ti_game_t            disk_new;
    volatile bool        disk_empty;
    char                 dsk_key[3][TI_NAME_MAX];

    /* the machine */
    ti_mach_t           *m;
    ti_bios_t            bios;
    ti_typer_t           ty;
    volatile int         drive;
    volatile bool        has_card;

    /* frames */
    uint8_t             *slot[SLOTS];
    volatile int         st[SLOTS];
    volatile uint32_t    seq[SLOTS];
    uint32_t             frame_seq;
    uint8_t             *fb;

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
    memcpy(R.slot[i], R.fb, FB_BYTES);
    R.seq[i] = ++R.frame_seq;
    __atomic_store_n(&R.st[i], SLOT_READY, __ATOMIC_RELEASE);
}

bool ti_run_frame(uint8_t *out, uint32_t *seq)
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
    ti_mach_t *m = R.m;
    int n = m->pcm_n;
    if (!R.spk || n <= 0) return;
    static const int32_t GAIN[5] = { 0, 40, 80, 130, 190 };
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
    uint8_t *b = n > 0 ? ti_psram((size_t)n) : NULL;
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) {
        free(b);
        b = NULL;
    }
    fclose(f);
    if (b) *len = (size_t)n;
    return b;
}

static bool write_all(const char *p, const void *b, size_t n)
{
    FILE *f = fopen(p, "wb");
    if (!f) return false;
    bool ok = fwrite(b, 1, n, f) == n;
    fclose(f);
    return ok;
}

static void state_save(void)
{
    size_t n = ti_state_size();
    uint8_t *b = ti_psram(n);
    if (!b) return;
    ti_state_save(R.m, b);
    char p[TI_PATH_MAX];
    ti_save_path(R.game.key, "st", p, sizeof p);
    write_all(p, b, n);
    free(b);
    ti_shot_write(R.game.key, R.fb);
}

/* the disk in a drive, kept if the machine wrote to it */
static void disk_keep(int d)
{
    ti_fdc_t *f = R.m ? R.m->fdc : NULL;
    if (!f || !R.dsk_key[d][0] || !ti_fdc_dirty(f, d)) return;
    size_t n = 0;
    const uint8_t *img = ti_fdc_image(f, d, &n);
    char p[TI_PATH_MAX];
    ti_save_path(R.dsk_key[d], "dsk", p, sizeof p);
    if (write_all(p, img, n)) {
        ti_fdc_clean(f, d);
        aos_hal_log(TI_TAG, "DSK%d kept: %s", d + 1, p);
    }
}

static void minimem_keep(void)
{
    ti_cart_t *c = R.m ? &R.m->cart : NULL;
    if (!c || !c->ram || !c->ram_dirty || !R.slots.cart[0]) return;
    char p[TI_PATH_MAX];
    ti_save_path(R.slots.cart, "ram", p, sizeof p);
    if (write_all(p, c->ram, 4096)) c->ram_dirty = false;
}

static void free_all(void)
{
    if (R.m) {
        ti_fdc_free(R.m->fdc);
        R.m->fdc = NULL;
        ti_mach_free(R.m);
        free(R.m);
        R.m = NULL;
    }
    ti_bios_free(&R.bios);
    free(R.fb);
    R.fb = NULL;
}

static bool fail(const char *msg)
{
    snprintf(R.err, sizeof R.err, "%s", msg);
    return false;
}

static void disk_insert(int d, const ti_game_t *g)
{
    ti_fdc_t *f = R.m->fdc;
    if (!f) return;
    disk_keep(d);
    R.dsk_key[d][0] = 0;
    ti_fdc_insert(f, d, NULL, 0);
    if (!g) return;
    size_t len = 0;
    uint8_t *img = ti_media_disk(g, &len);
    if (img && ti_fdc_insert(f, d, img, len)) {
        snprintf(R.dsk_key[d], sizeof R.dsk_key[d], "%s", g->key);
        aos_hal_log(TI_TAG, "DSK%d: %s", d + 1, g->title);
    } else {
        aos_hal_log(TI_TAG, "DSK%d: %s is not a disk the controller reads", d + 1, g->title);
    }
}

static bool load(void)
{
    const char *missing = ti_bios_load(&R.bios);
    if (missing) {
        char t[160];
        snprintf(t, sizeof t, "%s (%s)", missing, "ti99/bios/");
        return fail(t);
    }
    R.fb = ti_psram(FB_BYTES);
    R.m = ti_psram(sizeof(ti_mach_t));
    if (!R.fb || !R.m || !ti_mach_alloc(R.m, R.fb)) return fail(_("Falta memoria"));
    ti_mach_t *m = R.m;
    memset(R.fb, 1, FB_BYTES);
    bool card = R.cfg.disk && R.bios.dsr;
    if (card) m->fdc = ti_fdc_new();
    R.has_card = card && m->fdc;
    ti_mach_setup(m, R.bios.rom, R.bios.grom, R.has_card ? R.bios.dsr : NULL, R.cfg.mem32k);

    const ti_game_t *cart = ti_find(R.list, R.nlist, R.slots.cart);
    if (R.game.kind == TI_K_CART) cart = &R.game;
    if (cart) {
        char err[120] = "";
        if (!ti_media_cart(m, cart, err, sizeof err)) return fail(err);
        if (m->cart.ram) {
            char p[TI_PATH_MAX];
            size_t n = 0;
            ti_save_path(cart->key, "ram", p, sizeof p);
            uint8_t *r = read_all(p, &n);
            if (r && n == 4096) memcpy(m->cart.ram, r, 4096);
            free(r);
        }
        ti_mach_reset(m);
    }
    if (R.has_card) {
        for (int d = 0; d < 3; d++) {
            const ti_game_t *g = ti_find(R.list, R.nlist, R.slots.dsk[d]);
            if (!g && d == 0 && R.game.kind == TI_K_DSK) g = &R.game;
            if (g) disk_insert(d, g);
        }
    }

    bool resumed = false;
    if (R.resume) {
        char p[TI_PATH_MAX];
        ti_save_path(R.game.key, "st", p, sizeof p);
        size_t sl = 0;
        uint8_t *st = read_all(p, &sl);
        if (st && ti_state_load(m, st, sl)) resumed = true;
        free(st);
        aos_hal_log(TI_TAG, "state %s", resumed ? "resumed" : "none: from the start");
    }
    if (!resumed && cart && R.cfg.autostart) ti_type_start(&R.ty, " 2", 30);
    aos_hal_log(TI_TAG, "%s: 32K %s, disk card %s%s", R.game.title, R.cfg.mem32k ? "yes" : "no",
                R.has_card ? "yes" : R.bios.dsr ? "off" : "no (no DSR in bios/)", cart ? ", cartridge in" : "");
    return true;
}

/* ---------------------------------------------------------------------------
 * The worker
 * ------------------------------------------------------------------------ */

static void requests(void)
{
    ti_mach_t *m = R.m;
    if (R.reset_req) {
        R.reset_req = false;
        for (int d = 0; d < 3; d++) disk_keep(d);
        ti_mach_reset(m);
        memset(&R.ty, 0, sizeof R.ty);
        if (m->cart.type != TI_CART_NONE || m->cart.grom) {
            if (R.cfg.autostart) ti_type_start(&R.ty, " 2", 30);
        }
    }
    int dr = R.disk_req;
    if (dr) {
        R.disk_req = 0;
        disk_insert(dr - 1, R.disk_empty ? NULL : &R.disk_new);
    }
}

static void one_frame(void)
{
    ti_mach_t *m = R.m;
    for (int i = 0; i < 8; i++) m->keys[i] = R.keys[i];
    m->alpha_lock = R.alpha;
    m->joy[0] = R.joy[0];
    m->joy[1] = R.joy[1];
    ti_type_frame(&R.ty, m);
    ti_mach_frame(m);
    R.drive = m->fdc ? ti_fdc_busy_drive(m->fdc) : -1;
}

static void worker(void *arg)
{
    (void)arg;
    uint64_t t0 = aos_hal_uptime_us();
    if (!load()) {
        R.state = TI_RUN_ERROR;
        aos_hal_log(TI_TAG, "load failed: %s", R.err);
        return;
    }
    aos_hal_log(TI_TAG, "ready in %u ms", (unsigned)((aos_hal_uptime_us() - t0) / 1000));
    R.spk_seen = false;
    R.dc_x = R.dc_y = 0;
    R.spk = aos_hal_spk_open(TI_AUDIO_RATE);
    if (!R.spk) aos_hal_log(TI_TAG, "no speaker: playing silent");
    R.state = TI_RUN_RUNNING;

    const uint32_t period_us = (uint32_t)((uint64_t)TI_FRAME_CYC * 1000000u / TI_CLOCK);
    const int pace = TI_AUDIO_RATE * PACE_FRAMES / 60;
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

        uint64_t t = aos_hal_uptime_us();
        one_frame();
        publish();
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
            aos_hal_log(TI_TAG, "%s: %.1f frames/s, cpu %.0f%% of real time (%.2f ms a frame)", R.game.key,
                        (double)R.fps, (double)R.load, n_frames ? (double)busy_us / n_frames / 1000.0 : 0.0);
            stats_ms = now_ms;
            n_frames = 0;
            busy_us = 0;
        }
    }

    for (int d = 0; d < 3; d++) disk_keep(d);
    minimem_keep();
    if (R.save_state) state_save();
    if (R.spk) aos_hal_spk_close();
    R.spk = false;
    R.state = TI_RUN_IDLE;
}

/* ---------------------------------------------------------------------------
 * From the screen
 * ------------------------------------------------------------------------ */

void ti_run_config(const ti_cfg_t *c)
{
    R.volume = c->volume;
    R.cfg.autostart = c->autostart;
}

bool ti_run_start(const ti_game_t *g, const ti_slots_t *s, const ti_game_t *list, int n, const ti_cfg_t *c,
                  bool resume)
{
    if (R.state == TI_RUN_LOADING || R.state == TI_RUN_RUNNING) return false;
    aos_hal_worker_stop();
    free_all();
    free(R.list);
    R.list = NULL;
    R.nlist = 0;
    if (n > 0 && (R.list = ti_psram(sizeof(ti_game_t) * (size_t)n))) {
        memcpy(R.list, list, sizeof(ti_game_t) * (size_t)n);
        R.nlist = n;
    }
    R.game = *g;
    R.slots = *s;
    R.cfg = *c;
    R.resume = resume;
    ti_run_config(c);
    R.err[0] = 0;
    R.paused = false;
    R.reset_req = false;
    R.disk_req = 0;
    memset(R.dsk_key, 0, sizeof R.dsk_key);
    R.joy[0] = R.joy[1] = 0;
    R.alpha = c->alpha;
    for (int i = 0; i < 8; i++) R.keys[i] = 0;
    memset(&R.ty, 0, sizeof R.ty);
    R.drive = -1;
    R.has_card = false;
    R.save_state = false;
    R.fps = R.load = 0;
    for (int i = 0; i < SLOTS; i++) {
        if (!R.slot[i]) R.slot[i] = ti_psram(FB_BYTES);
        if (!R.slot[i]) {
            snprintf(R.err, sizeof R.err, "%s", _("Falta memoria"));
            R.state = TI_RUN_ERROR;
            return false;
        }
        R.st[i] = SLOT_FREE;
        R.seq[i] = 0;
    }
    R.frame_seq = 0;
    R.state = TI_RUN_LOADING;
    if (!aos_hal_worker_start_on("ti99", worker, NULL, STACK_BYTES, 0, 3)) {
        snprintf(R.err, sizeof R.err, "%s", _("Otra app está usando el procesador"));
        R.state = TI_RUN_ERROR;
        return false;
    }
    return true;
}

void ti_run_stop(bool save_state)
{
    R.save_state = save_state && R.state == TI_RUN_RUNNING;
    R.paused = false;
    aos_hal_worker_stop();
    R.state = TI_RUN_IDLE;
    free_all();
    free(R.list);
    R.list = NULL;
    R.nlist = 0;
    for (int i = 0; i < SLOTS; i++) {
        free(R.slot[i]);
        R.slot[i] = NULL;
    }
}

ti_run_state_t ti_run_state(void) { return R.state; }
const char *ti_run_error(void) { return R.err; }
void ti_run_pause(bool paused) { R.paused = paused; }
void ti_run_reset(void) { R.reset_req = true; }
int ti_run_drive(void) { return R.drive; }
bool ti_run_has_disk_card(void) { return R.has_card; }

void ti_run_input(const uint8_t keys[8], bool alpha, const uint8_t joy[2])
{
    for (int i = 0; i < 8; i++) R.keys[i] = keys[i];
    R.alpha = alpha;
    R.joy[0] = joy[0];
    R.joy[1] = joy[1];
}

void ti_run_disk(int drive, const ti_game_t *d)
{
    if (drive < 0 || drive > 2 || R.state != TI_RUN_RUNNING) return;
    while (R.disk_req) aos_hal_sleep_ms(5);
    if (d) R.disk_new = *d;
    R.disk_empty = d == NULL;
    R.disk_req = drive + 1;
}

void ti_run_stats(float *fps, float *load)
{
    if (fps) *fps = R.fps;
    if (load) *load = R.load;
}
