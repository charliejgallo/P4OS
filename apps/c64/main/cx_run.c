/*
 * P4OS - Commodore 64: the machine, running in the worker.
 *
 * The worker (core 0, beside Wi-Fi; LVGL is on core 1) loads the ROMs and
 * the program and runs the machine a frame at a time (50.12 a second PAL,
 * 59.83 NTSC). Nothing here touches LVGL: the screen (cx_game.c) talks to
 * this file through a few volatile fields, a word of requests and the
 * frame slots.
 *
 * Pacing, as the Emulador's: the microsecond clock sets each frame's
 * deadline and the speaker's queue nudges it, so the machine runs exactly
 * as fast as the speaker plays and the two never drift. While the drive or
 * the tape loads it may run ahead ("warp", a setting): as fast as it can,
 * without sound, showing a frame now and then.
 *
 * The sound: the SID of each frame is made on the other core while this
 * one runs the next (aos_hal_worker_split, c64_sid_defer): a frame later,
 * the same samples. If that core is too busy to keep up (the wait shows in
 * the log), it goes back to being made here.
 *
 * Frames: the VIC's picture (palette indices) goes into one of three
 * slots, FREE -> WRITING -> READY -> READING -> FREE, and the screen takes
 * the newest. The worker never waits for it. The VIC draws straight into
 * the slot (m->fb); the VDC's picture, drawn when it changes, is copied.
 *
 * Saves: when the program is left, where it was (the whole machine,
 * c64_state_save) and its disk if it was written to, in .save/ beside the
 * settings; the original files on the card are never written.
 */
#include "cx.h"

#include "aos_hal.h"
#include "aos_i18n.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SLOTS       3
#define PACE_FRAMES 3               /* frames of sound kept queued ahead  */
#define STACK_BYTES (24 * 1024)     /* PSRAM                              */
#define STATS_MS    5000
#define AUDIO_RATE  44100
#define FB_BYTES    CX_FRAME_BYTES
#define STATE_MAGIC 0x53343643u     /* "C64S"                            */

enum { SLOT_FREE = 0, SLOT_WRITING, SLOT_READY, SLOT_READING };

enum {
    REQ_RESET = 1 << 0, REQ_CONFIG = 1 << 1, REQ_INSERT = 1 << 2, REQ_EJECT_DISK = 1 << 3,
    REQ_EJECT_TAPE = 1 << 4, REQ_EJECT_CART = 1 << 5, REQ_TAPE_PLAY = 1 << 6, REQ_TAPE_STOP = 1 << 7,
    REQ_TAPE_REWIND = 1 << 8, REQ_TYPE = 1 << 9, REQ_STATE_SAVE = 1 << 10, REQ_STATE_LOAD = 1 << 11,
    REQ_EIGHTY = 1 << 12,
};

static struct {
    cx_media_t           md;
    cx_cfg_t             cfg;
    bool                 resume;
    volatile cx_run_state_t state;
    char                 err[200];

    volatile bool        paused;
    volatile uint8_t     kbd[8];
    volatile uint8_t     ext[3];
    volatile bool        restore, caps;
    volatile bool        eighty;
    uint32_t             vdc_seen;
    volatile uint8_t     joy[2];

    volatile uint32_t    req;
    cx_media_t           req_md;
    bool                 req_auto;
    cx_cfg_t             req_cfg;
    char                 req_text[96];

    c64_t               *m;
    cx_roms_t            roms;
    char                 disk_key[CX_NAME_MAX];

    uint8_t             *slot[SLOTS];
    volatile int         st[SLOTS];
    volatile uint32_t    seq[SLOTS];
    volatile bool        vdc[SLOTS];
    uint32_t             frame_seq;

    bool                 spk, spk_seen;
    int16_t              pcm[C64_AUDIO_MAX];

    cx_status_t          status;
    bool                 save_state;
    bool                 force_exact;   /* a C128 boot disk: the real 1541 */
    c64_sidw_t          *slog;          /* the SID's two logs (c64_sid_defer) */
    uint64_t             half0_us;      /* the machine's half of the frame     */
    int                  vslot;         /* the slot the VIC draws in, or -1    */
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

static bool showing_vdc(void) { return R.m->c128_hw && R.m->vic_hidden; }

/* Before a frame: the VIC draws straight into a slot if it is to be shown. */
static void frame_target(bool show)
{
    R.vslot = show && !showing_vdc() ? grab_slot() : -1;
    R.m->fb = R.vslot >= 0 ? R.slot[R.vslot] : R.m->fb_own;
}

static void ready(int i, bool vdc)
{
    R.vdc[i] = vdc;
    R.seq[i] = ++R.frame_seq;
    __atomic_store_n(&R.st[i], SLOT_READY, __ATOMIC_RELEASE);
}

static void publish(void)
{
    bool vdc = showing_vdc();
    int i = R.vslot;
    R.vslot = -1;
    if (vdc) {
        /* the VDC's picture only when it changed: it is 125 KB */
        if (i >= 0) __atomic_store_n(&R.st[i], SLOT_FREE, __ATOMIC_RELEASE);
        if (R.m->vdc_seq == R.vdc_seen) return;
        i = grab_slot();
        if (i < 0) return;
        memcpy(R.slot[i], R.m->vdc_fb, (size_t)C128_VDC_W * C128_VDC_H);
        R.vdc_seen = R.m->vdc_seq;
        ready(i, true);
        return;
    }
    if (i < 0) {
        /* not drawn in a slot (the VDC was shown when the frame began) */
        i = grab_slot();
        if (i < 0) return;
        memcpy(R.slot[i], R.m->fb, (size_t)C64_FB_W * R.m->fb_h);
    }
    ready(i, false);
}

bool cx_run_frame(uint8_t *out, uint32_t *seq, bool *vdc)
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
    if (vdc) *vdc = R.vdc[best];
    __atomic_store_n(&R.st[best], SLOT_FREE, __ATOMIC_RELEASE);
    return true;
}

/* ---------------------------------------------------------------------------
 * Sound
 * ------------------------------------------------------------------------ */

static void sound_out(void)
{
    c64_t *m = R.m;
    int n = m->audio_n;
    if (!R.spk || n <= 0) return;
    static const int32_t GAIN[5] = { 0, 64, 128, 192, 256 };
    int v = R.cfg.volume;
    int32_t g = GAIN[v < 0 ? 0 : v > 4 ? 4 : v];
    if (!g) return;
    for (int i = 0; i < n; i++) R.pcm[i] = (int16_t)((m->audio[i] * g) >> 8);
    aos_hal_spk_write(R.pcm, n);
}

/* ---------------------------------------------------------------------------
 * Files
 * ------------------------------------------------------------------------ */

static bool write_file(const char *path, const void *data, size_t n)
{
    char tmp[CX_PATH_MAX + 8];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return false;
    bool ok = fwrite(data, 1, n, f) == n;
    ok &= fclose(f) == 0;
    if (!ok) {
        remove(tmp);
        return false;
    }
    remove(path);
    return rename(tmp, path) == 0;
}

static uint8_t *read_all(const char *path, uint32_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *p = n > 0 ? cx_psram((size_t)n) : NULL;
    if (p && fread(p, 1, (size_t)n, f) != (size_t)n) {
        free(p);
        p = NULL;
    }
    fclose(f);
    if (p) *len = (uint32_t)n;
    return p;
}

/* The disk in the drive, if the C64 wrote to it, to .save/<its key>.d64. */
static void disk_flush(void)
{
    c64_t *m = R.m;
    if (!m || !m->disk || !R.disk_key[0]) return;
    uint32_t len = 0;
    const uint8_t *d = c64_disk_image(m, &len);
    if (!m->disk_dirty || !d) return;
    char p[CX_PATH_MAX];
    cx_save_path(R.disk_key, "d64", p, sizeof p);
    if (write_file(p, d, len)) {
        m->disk_dirty = false;
        aos_hal_log(CX_TAG, "disk written: %s", p);
    } else {
        aos_hal_log(CX_TAG, "cannot write %s", p);
    }
}

static void state_save(const char *key)
{
    size_t n = c64_state_size();
    uint8_t *b = cx_psram(n + 8);
    if (!b) return;
    uint32_t hdr[2] = { STATE_MAGIC, (uint32_t)n };
    memcpy(b, hdr, 8);
    c64_sid_flush(R.m);
    c64_state_save(R.m, b + 8);
    char p[CX_PATH_MAX];
    cx_save_path(key, "st", p, sizeof p);
    if (!write_file(p, b, n + 8)) aos_hal_log(CX_TAG, "cannot write %s", p);
    free(b);
}

static bool state_load(const char *key)
{
    char p[CX_PATH_MAX];
    cx_save_path(key, "st", p, sizeof p);
    uint32_t len = 0;
    uint8_t *b = read_all(p, &len);
    if (!b) return false;
    uint32_t hdr[2] = { 0, 0 };
    if (len >= 8) memcpy(hdr, b, 8);
    bool ok = hdr[0] == STATE_MAGIC && hdr[1] == len - 8 && c64_state_load(R.m, b + 8, len - 8);
    free(b);
    aos_hal_log(CX_TAG, "state %s", ok ? "resumed" : "not usable: from the start");
    return ok;
}

/* Puts a medium in; false (and the error said) when it could not. */
static bool insert(const cx_media_t *md, bool autostart)
{
    c64_t *m = R.m;
    if (md->kind == CX_M_BASIC || md->kind == CX_M_BASIC128 || md->kind == CX_M_NONE) return true;
    uint32_t len = 0;
    uint8_t *data = NULL;
    if (md->kind == CX_M_DISK) {
        /* the disk as it was left, if it was written to */
        char p[CX_PATH_MAX];
        cx_save_path(md->key, "d64", p, sizeof p);
        data = read_all(p, &len);
    }
    if (!data) data = cx_media_read(md, &len);
    if (!data) {
        snprintf(R.err, sizeof R.err, "%s", _("No se pudo leer el archivo"));
        return false;
    }
    bool ok = true;
    char err[64] = "";
    switch (md->kind) {
    case CX_M_DISK:
        disk_flush();
        ok = c64_attach_d64(m, data, len);
        if (ok && m->c128_hw && c64_d64_bootable(m->disk, m->disk_len) && m->have_1541 && !m->drv_on &&
            m->disk_len < C64_D71_LEN) {
            /* the boot sector, and CP/M after it, talk to the real drive (a
             * .d71's boots on the fast one: the exact 1541 has one side) */
            c64_true_drive(m, true);
            R.force_exact = true;
            aos_hal_log(CX_TAG, "a C128 boot disk: the exact 1541");
        }
        if (ok) {
            snprintf(R.disk_key, sizeof R.disk_key, "%s", md->key);
            if (autostart) c64_autostart_disk(m);
        }
        break;
    case CX_M_T64:
        ok = c64_attach_t64(m, data, len);
        if (ok && autostart) c64_autostart_tape(m);
        break;
    case CX_M_TAPE:
        ok = c64_attach_tap(m, data, len);
        if (ok && autostart) c64_autostart_tape(m);
        break;
    case CX_M_PRG: {
        uint32_t off = (len > 26 && !memcmp(data, "C64File", 7)) ? 26 : 0;  /* .p00 */
        ok = c64_load_prg(m, data + off, len - off, autostart);
        break;
    }
    case CX_M_CART:
        ok = c64_attach_crt(m, data, len, err, sizeof err);
        if (ok) c64_reset(m);
        break;
    default:
        break;
    }
    free(data);
    if (!ok) {
        if (md->kind == CX_M_CART) {
            snprintf(R.err, sizeof R.err, "%s (%s)", _("Este cartucho no se puede usar"), err);
        } else {
            snprintf(R.err, sizeof R.err, "%s", _("El archivo está dañado o no es de C64"));
        }
        aos_hal_log(CX_TAG, "insert %s: failed %s", md->title, err);
    }
    return ok;
}

/* The C128's ROMs into the machine (and the C64's character set from
 * the C128's, if the C64's is not there: it is its first half). */
static bool roms_128(void)
{
    c64_t *m = R.m;
    if (!R.roms.kernal128) {
        cx_roms_t r;
        if (!cx_roms_load(&r, true)) {
            snprintf(R.err, sizeof R.err, _("Faltan las ROM del C128: %s.\nPonelas en la carpeta c64/bios de la tarjeta."),
                     r.missing128);
            cx_roms_free(&r);
            return false;
        }
        cx_roms_free(&R.roms);
        R.roms = r;
    }
    c64_set_128_roms(m, R.roms.basiclo, R.roms.basichi, R.roms.kernal128, R.roms.chargen128);
    if (!m->have_chargen) {
        memcpy(m->chargen, R.roms.chargen128, 4096);
        m->have_chargen = true;
    }
    return true;
}

static void apply_cfg(const cx_cfg_t *c, bool first)
{
    c64_t *m = R.m;
    bool video = first || c->ntsc != R.cfg.ntsc;
    if (!first && c->c128 != R.cfg.c128) {
        if (c->c128 && !roms_128()) {
            aos_hal_log(CX_TAG, "%s", R.err);
        } else {
            c64_set_machine(m, c->c128);
            video = true;
        }
    }
    if (m->c128_hw) {
        c64_key(m, C128K_4080, c->eighty);
        m->vic_hidden = c->eighty;
        R.eighty = c->eighty;
    }
    c64_set_model(m, c->ntsc ? C64_NTSC : C64_PAL, c->sid8580 ? C64_SID_8580 : C64_SID_6581);
    bool exact = (c->drive == CX_DRIVE_EXACT || R.force_exact) && m->have_1541;
    if ((bool)m->drv_on != exact) c64_true_drive(m, exact);
    if (video && !first) c64_reset(m);
}

/* ---------------------------------------------------------------------------
 * The worker
 * ------------------------------------------------------------------------ */

static void free_all(void)
{
    if (R.m) {
        free(R.m->disk);
        free(R.m->gcr);
        free(R.m->tape);
        free(R.m->t64);
        free(R.m->cart);
        free(R.m->prg_inject);
        for (int i = 0; i < 16; i++) free(R.m->vch[i].buf);
    }
    free(R.m);
    R.m = NULL;
    free(R.slog);
    R.slog = NULL;
    cx_roms_free(&R.roms);
}

static bool load(void)
{
    bool c128 = R.cfg.c128 || R.md.kind == CX_M_BASIC128;
    if (!cx_roms_load(&R.roms, c128)) {
        if (c128)
            snprintf(R.err, sizeof R.err, _("Faltan las ROM del C128: %s.\nPonelas en la carpeta c64/bios de la tarjeta."),
                     R.roms.missing128);
        else
            snprintf(R.err, sizeof R.err, _("Faltan las ROM del C64: %s.\nPonelas en la carpeta c64/bios de la tarjeta."),
                     R.roms.missing);
        return false;
    }
    c64_alloc = cx_psram;
    R.m = cx_psram(sizeof(c64_t));
    if (!R.m) {
        snprintf(R.err, sizeof R.err, "%s", _("Falta memoria"));
        return false;
    }
    c64_init(R.m, R.roms.basic, R.roms.kernal, R.roms.chargen, R.roms.d1541, AUDIO_RATE);
    R.slog = cx_psram(2 * C64_SIDLOG_MAX * sizeof(c64_sidw_t));
    if (R.slog) c64_sid_defer(R.m, R.slog, R.slog + C64_SIDLOG_MAX);
    if (c128) {
        R.cfg.c128 = 1;
        roms_128();
        c64_set_machine(R.m, true);
    }
    apply_cfg(&R.cfg, true);
    c64_reset(R.m);
    R.disk_key[0] = 0;
    bool resumed = false;
    if (!insert(&R.md, !R.resume)) return false;
    if (R.resume) {
        resumed = state_load(R.md.key);
        if (!resumed) {
            /* no state: start it as if new */
            c64_reset(R.m);
            if (R.md.kind == CX_M_CART) c64_reset(R.m);
            else if (R.md.kind == CX_M_DISK) c64_autostart_disk(R.m);
            else if (R.md.kind == CX_M_TAPE || R.md.kind == CX_M_T64) c64_autostart_tape(R.m);
            else if (R.md.kind == CX_M_PRG) insert(&R.md, true);
        }
    }
    aos_hal_log(CX_TAG, "%s: %s %s%s, KERNAL %s, 1541 %s, %s drive, traps %s", R.md.title,
                R.m->c128_hw ? "C128" : "C64", R.cfg.ntsc ? "NTSC" : "PAL", resumed ? " (resumed)" : "", R.roms.open ? "Open ROMs" : "original",
                R.roms.d1541 ? "yes" : "no", R.m->drv_on ? "exact" : "fast", R.m->traps ? "on" : "off");
    return true;
}

static void requests(void)
{
    uint32_t q = __atomic_exchange_n(&R.req, 0, __ATOMIC_ACQ_REL);
    if (!q) return;
    c64_t *m = R.m;
    if (q & REQ_CONFIG) {
        cx_cfg_t c = R.req_cfg;
        apply_cfg(&c, false);
        R.cfg = c;
    }
    if (q & REQ_RESET) {
        c64_reset(m);
        if (R.md.kind == CX_M_DISK && m->disk) c64_autostart_disk(m);
        else if ((R.md.kind == CX_M_TAPE || R.md.kind == CX_M_T64) && (m->tape || m->t64)) {
            m->tape_pos = 0;
            c64_autostart_tape(m);
        } else if (R.md.kind == CX_M_PRG) {
            insert(&R.md, true);
        }
    }
    if (q & REQ_EJECT_DISK) {
        disk_flush();
        c64_detach_disk(m);
        R.disk_key[0] = 0;
    }
    if (q & REQ_EJECT_TAPE) {
        free(m->tape);
        m->tape = NULL;
        m->tape_len = 0;
        free(m->t64);
        m->t64 = NULL;
        m->t64_len = 0;
        c64_tape_play(m, false);
    }
    if (q & REQ_EJECT_CART) {
        c64_detach_crt(m);
        c64_reset(m);
    }
    if (q & REQ_INSERT) {
        cx_media_t md = R.req_md;
        if (!insert(&md, R.req_auto)) aos_hal_log(CX_TAG, "%s", R.err);
    }
    if (q & REQ_TAPE_REWIND) m->tape_pos = 0;
    if (q & REQ_TAPE_PLAY) c64_tape_play(m, true);
    if (q & REQ_TAPE_STOP) c64_tape_play(m, false);
    if (q & REQ_TYPE) c64_type(m, R.req_text, 0);
    if (q & REQ_EIGHTY) {
        R.cfg.eighty = R.eighty;
        if (m->c128_hw) {
            c64_key(m, C128K_4080, R.eighty);
            m->vic_hidden = R.eighty;
            m->vdc.dirty = 1;
            R.vdc_seen = m->vdc_seq - 1;
            /* the editor writes to the other screen after ESC X, as typed
             * (BASIC's: CP/M reads the keyboard itself) */
            if (m->c128 && !m->cpm) c64_type(m, "\x1b" "X", 0);
        }
    }
    if (q & REQ_STATE_SAVE) {
        char k[CX_NAME_MAX + 4];
        snprintf(k, sizeof k, "%.58s_1", R.md.key);
        disk_flush();
        state_save(k);
    }
    if (q & REQ_STATE_LOAD) {
        char k[CX_NAME_MAX + 4];
        snprintf(k, sizeof k, "%.58s_1", R.md.key);
        state_load(k);
    }
    /* the menu reads these while the machine is paused */
    R.status.tape = m->tape || m->t64;
    R.status.tape_play = m->tape_play;
    R.status.disk = m->disk != NULL;
    R.status.exact = m->drv_on;
    R.status.c128 = m->c128_hw;
    R.status.vdc = showing_vdc();
    R.status.cpm = m->cpm;
}

static void inputs(void)
{
    c64_t *m = R.m;
    for (int i = 0; i < 8; i++) m->kbd[i] = R.kbd[i];
    for (int i = 0; i < 3; i++) m->kbd_ext[i] = R.ext[i];
    if (R.caps != (bool)m->caps) c64_key(m, C128K_CAPSLOCK, R.caps);
    bool rs = R.restore;
    if (rs != (bool)m->restore) c64_key(m, C64K_RESTORE, rs);
    c64_joy(m, 0, R.joy[0]);
    c64_joy(m, 1, R.joy[1]);
}

/* A frame in two halves: the machine here, the previous frame's sound on
 * the other core (or both here, one after the other, where there is no
 * other: the simulator). */
static void halves(void *arg, int part)
{
    (void)arg;
    if (part == 0) {
        uint64_t t = aos_hal_uptime_us();
        c64_run_frame(R.m);
        R.half0_us = aos_hal_uptime_us() - t;
    } else {
        c64_sid_play(R.m);
    }
}

static void worker(void *arg)
{
    (void)arg;
    uint64_t t0 = aos_hal_uptime_us();
    if (!load()) {
        R.state = CX_RUN_ERROR;
        return;
    }
    aos_hal_log(CX_TAG, "ready in %u ms", (unsigned)((aos_hal_uptime_us() - t0) / 1000));
    R.spk_seen = false;
    R.spk = aos_hal_spk_open(AUDIO_RATE);
    if (!R.spk) aos_hal_log(CX_TAG, "no speaker: playing silent");
    R.state = CX_RUN_RUNNING;

    uint64_t next = aos_hal_uptime_us();
    uint32_t last_yield = (uint32_t)aos_hal_uptime_ms(), stats_ms = last_yield, last_pub = last_yield;
    uint32_t n_frames = 0, n_shown = 0;
    uint64_t busy_us = 0, wait_us = 0;
    bool split = false;                         /* the other core made the sound */

    while (!aos_hal_worker_should_stop()) {
        uint32_t now_ms = (uint32_t)aos_hal_uptime_ms();
        requests();
        if (R.paused) {
            aos_hal_worker_sleep(10);
            next = aos_hal_uptime_us();
            continue;
        }
        c64_t *m = R.m;
        uint32_t period_us = (uint32_t)(1000000.0f / c64_frame_hz(m));
        bool warp = R.cfg.warp && m->loading;

        uint64_t t = aos_hal_uptime_us();
        bool show = !warp || now_ms - last_pub >= 40;
        frame_target(show);
        inputs();
        if (m->slog[0]) {
            uint64_t ts = aos_hal_uptime_us();
            split = aos_hal_worker_split(halves, NULL);
            if (split) {
                wait_us += aos_hal_uptime_us() - ts - R.half0_us;
            } else {
                halves(NULL, 0);
                halves(NULL, 1);
            }
            c64_sid_frame_end(m);
        } else {
            c64_run_frame(m);
        }
        if (show) {
            publish();
            last_pub = now_ms;
            n_shown++;
        }
        if (!warp) sound_out();
        busy_us += aos_hal_uptime_us() - t;
        n_frames++;

        R.status.led = m->led;
        R.status.loading = m->loading;
        R.status.warp = warp;
        R.status.tape = m->tape || m->t64;
        R.status.tape_play = m->tape_play;
        R.status.disk = m->disk != NULL;
        R.status.exact = m->drv_on;
        R.status.fb_h = (uint8_t)(m->fb_h > 255 ? 255 : m->fb_h);
        R.status.c128 = m->c128_hw;
        R.status.vdc = showing_vdc();
        R.status.cpm = m->cpm;

        if (warp) {
            next = aos_hal_uptime_us();
            if (now_ms - last_yield > 200) {
                last_yield = now_ms;
                aos_hal_worker_sleep(1);
            }
        } else {
            next += period_us;
            if (R.spk && R.cfg.volume > 0) {
                int q = aos_hal_spk_queued();
                int pace = AUDIO_RATE * PACE_FRAMES / 50;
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
                next = n;                               /* hopelessly behind: start over */
            }
            if (now_ms - last_yield > 1000) {
                last_yield = now_ms;
                aos_hal_worker_sleep(1);                /* core 0's idle task is watched */
            }
        }
        if (now_ms - stats_ms >= STATS_MS) {
            uint32_t dt = now_ms - stats_ms;
            R.status.fps = n_frames * 1000.0f / dt;
            R.status.load = (float)busy_us / (dt * 10.0f);
            double wait_ms = n_frames ? (double)wait_us / n_frames / 1000.0 : 0.0;
            aos_hal_log(CX_TAG, "%s: %.1f frames/s (%u shown), %.2f ms a frame, cpu %.0f%% of real time%s%s, sound %s (wait %.2f ms)",
                        R.md.key, (double)R.status.fps, (unsigned)n_shown,
                        n_frames ? (double)busy_us / n_frames / 1000.0 : 0.0, (double)R.status.load,
                        warp ? ", warp" : "", m->drv_on ? ", 1541" : "",
                        !m->slog[0] ? "here" : split ? "on the other core" : "after the frame", wait_ms);
            if (m->slog[0] && wait_ms > 3.0) {
                /* the other core cannot keep up: the sound back here */
                c64_sid_defer(m, NULL, NULL);
                aos_hal_log(CX_TAG, "the other core is busy: the sound made here from now on");
            }
            wait_us = 0;
            stats_ms = now_ms;
            n_frames = n_shown = 0;
            busy_us = 0;
        }
    }

    disk_flush();
    if (R.save_state) state_save(R.md.key);
    if (R.spk) aos_hal_spk_close();
    R.spk = false;
    R.state = CX_RUN_IDLE;
}

/* ---------------------------------------------------------------------------
 * From the screen
 * ------------------------------------------------------------------------ */

bool cx_run_start(const cx_media_t *md, const cx_cfg_t *cfg, bool resume)
{
    if (R.state == CX_RUN_LOADING || R.state == CX_RUN_RUNNING) return false;
    aos_hal_worker_stop();
    free_all();
    R.md = *md;
    R.cfg = *cfg;
    R.resume = resume;
    R.err[0] = 0;
    R.paused = false;
    R.req = 0;
    R.save_state = false;
    R.force_exact = false;
    memset((void *)R.kbd, 0, sizeof R.kbd);
    memset((void *)R.ext, 0, sizeof R.ext);
    R.restore = R.caps = false;
    R.eighty = cfg->eighty;
    R.vdc_seen = 0;
    R.joy[0] = R.joy[1] = 0;
    memset(&R.status, 0, sizeof R.status);
    for (int i = 0; i < SLOTS; i++) {
        if (!R.slot[i]) R.slot[i] = cx_psram(FB_BYTES);
        if (!R.slot[i]) {
            snprintf(R.err, sizeof R.err, "%s", _("Falta memoria"));
            R.state = CX_RUN_ERROR;
            return false;
        }
        memset(R.slot[i], 0, FB_BYTES);
        R.st[i] = SLOT_FREE;
        R.seq[i] = 0;
    }
    R.frame_seq = 0;
    R.state = CX_RUN_LOADING;
    if (!aos_hal_worker_start_on("c64", worker, NULL, STACK_BYTES, 0, 3)) {
        snprintf(R.err, sizeof R.err, "%s", _("Otra app está usando el procesador"));
        R.state = CX_RUN_ERROR;
        return false;
    }
    return true;
}

void cx_run_stop(bool save_state)
{
    R.save_state = save_state && R.state == CX_RUN_RUNNING;
    R.paused = false;
    aos_hal_worker_stop();
    R.state = CX_RUN_IDLE;
    free_all();
    for (int i = 0; i < SLOTS; i++) {
        free(R.slot[i]);
        R.slot[i] = NULL;
    }
}

static void request(uint32_t bit) { __atomic_or_fetch(&R.req, bit, __ATOMIC_ACQ_REL); }

cx_run_state_t cx_run_state(void) { return R.state; }
const char *cx_run_error(void) { return R.err; }
void cx_run_pause(bool paused) { R.paused = paused; }

void cx_run_keys(const uint8_t kbd[8], const uint8_t ext[3], bool restore, bool caps)
{
    for (int i = 0; i < 8; i++) R.kbd[i] = kbd[i];
    for (int i = 0; i < 3; i++) R.ext[i] = ext ? ext[i] : 0;
    R.restore = restore;
    R.caps = caps;
}

void cx_run_eighty(bool on)
{
    R.eighty = on;
    request(REQ_EIGHTY);
}

void cx_run_joy(uint8_t port1, uint8_t port2)
{
    R.joy[0] = port1;
    R.joy[1] = port2;
}

void cx_run_config(const cx_cfg_t *cfg)
{
    R.req_cfg = *cfg;
    R.cfg.volume = cfg->volume;
    R.cfg.warp = cfg->warp;
    request(REQ_CONFIG);
}

void cx_run_reset(void) { request(REQ_RESET); }

void cx_run_insert(const cx_media_t *md, bool autostart)
{
    R.req_md = *md;
    R.req_auto = autostart;
    request(REQ_INSERT);
}

void cx_run_eject(int kind)
{
    if (kind == CX_M_DISK) request(REQ_EJECT_DISK);
    else if (kind == CX_M_TAPE || kind == CX_M_T64) request(REQ_EJECT_TAPE);
    else if (kind == CX_M_CART) request(REQ_EJECT_CART);
}

void cx_run_tape(int what)
{
    request(what == 0 ? REQ_TAPE_STOP : what == 1 ? REQ_TAPE_PLAY : REQ_TAPE_REWIND);
}

void cx_run_type(const char *text)
{
    snprintf(R.req_text, sizeof R.req_text, "%s", text);
    request(REQ_TYPE);
}

void cx_run_state_slot(bool save) { request(save ? REQ_STATE_SAVE : REQ_STATE_LOAD); }

void cx_run_status(cx_status_t *st) { *st = R.status; }
