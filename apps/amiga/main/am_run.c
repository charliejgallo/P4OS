/*
 * P4OS - Amiga: the machine, running in the worker.
 *
 * The worker (core 0, beside Wi-Fi; LVGL is on core 1) loads the
 * Kickstart, puts the disk in and runs the machine a frame at a time (50
 * a second PAL, 60 NTSC). The picture is not copied here: the core keeps
 * three frames of its lines' records and the screen (am_view.c, on core
 * 1) pins the newest and turns it into pixels while the next frame runs,
 * which is how esp32ami splits the Amiga across the P4's two cores. The
 * mouse, the keys and the joystick go straight to the core, which takes
 * them from any task.
 *
 * Pacing, as the Emulador's: the microsecond clock sets each frame's
 * deadline and the speaker's queue nudges it, so the machine runs exactly
 * as fast as the speaker plays and the two never drift.
 *
 * Disks: the core reads and writes a copy of the card's disk in .save/
 * (am_media_adf); its written tracks reach the file when the disk comes
 * out, when the app leaves, and every few seconds once they stop changing.
 *
 * Saves: when the disk is left, where it was (the whole machine,
 * amiga_state_save: the disks go by their files' names) in .save/<key>.st.
 */
#include "am.h"
#include "../core/amiga/include/amiga.h"

#include "aos_hal.h"
#include "aos_i18n.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define PACE_FRAMES 3               /* frames of sound kept queued ahead  */
#define STACK_BYTES (24 * 1024)     /* PSRAM                              */
#define STATS_MS    5000
#define FLUSH_MS    3000            /* written tracks to the card, once quiet */
/* The longest the worker runs without a sleep. It shares core 0 at
 * priority 3 with the tasks below it, the hang watchdog's beat among them
 * (main.c's tick, priority 1): a game that keeps the machine behind (James
 * Pond's intro, 99 % of real time) never reached the frame's sleep, and a
 * millisecond a second was not enough for them; the board restarted 40 s
 * in (2026-12-09). A millisecond every 100 costs the machine 1 % while it
 * is behind, nothing while it keeps up (every 40, James Pond lost 2 to 4
 * frames a second). */
#define YIELD_MS    100
/* How long leaving waits for the worker: its loop ends within a frame, but
 * the state saved on the way out is 1.2 MB to the card, and on the board it
 * took 2 to 3 s (2026-12-09), against the 3 s aos_hal_worker_stop() waits
 * before it gives up on a worker, whose memory free_all() would then free
 * under it. */
#define QUIT_WAIT_MS 15000
/* "Frames drawn: automatic". Drawing a picture on core 1 slows the machine
 * on core 0 (they share the caches and the PSRAM): James Pond's intro ran
 * 21.0-21.6 ms a frame with every picture drawn, 46 frames a second, and
 * 19.4 ms with every other one, 50 (2026-12-09). Each second the worker
 * looks at the last one: under BEHIND_SPEED of real time, it is behind,
 * and the pictures go to every other frame; it is caught up once its
 * frames take under CAUGHT_UP_LOAD of the time, with BEHIND_HOLD_MS at
 * least in between (drawing them all again costs some 10 %: no going back
 * and forth). */
#define BEHIND_SPEED     0.96f       /* (Pinball Magic's 48.7 frames a second now and then: not behind) */
#define CAUGHT_UP_LOAD   0.85f
#define BEHIND_HOLD_MS   5000
/* Not judged in the first seconds after the start or a pause (the state
 * read back, the speaker opening, the menu), and only after two slow
 * seconds in a row: 00c4c93d left Pinball Magic, which keeps up with every
 * picture drawn, at every other one from then on. */
#define BEHIND_SETTLE_MS 3000
#define BEHIND_SECONDS   2
#define AUDIO_MAX   2048

enum {
    REQ_RESET = 1 << 0, REQ_CONFIG = 1 << 1, REQ_INSERT0 = 1 << 2, REQ_INSERT1 = 1 << 3,
    REQ_EJECT0 = 1 << 4, REQ_EJECT1 = 1 << 5, REQ_STATE_SAVE = 1 << 6, REQ_STATE_LOAD = 1 << 7,
};

static struct {
    am_media_t           md;
    am_cfg_t             cfg;
    bool                 resume;
    volatile am_run_state_t state;
    char                 err[240];

    volatile bool        paused;
    volatile bool        quit;      /* am_run_stop(): the worker's loop ends (QUIT_WAIT_MS) */
    volatile bool        behind;    /* am_run_behind() */
    volatile uint32_t    req;
    am_media_t           req_md[2];
    am_cfg_t             req_cfg;

    /* the machine's memory: ours, given to the core */
    uint8_t             *chip, *slow, *fast, *kick, *ext, *tables, *picture;
    am_kick_t            kicks[AM_KICKS_MAX];
    int                  nkicks;
    am_kick_t            kick_used;
    bool                 inited;

    int16_t              st_buf[AUDIO_MAX * 2];
    int16_t              pcm[AUDIO_MAX];
    bool                 spk, spk_seen;

    am_status_t          status;
    bool                 save_state;
    volatile uint32_t    frames;
} R;

/* ---------------------------------------------------------------------------
 * Sound: Paula's stereo to the speaker's one channel
 * ------------------------------------------------------------------------ */

static void sound_out(void)
{
    int n = amiga_audio_pending();
    if (n > AUDIO_MAX) n = AUDIO_MAX;
    if (n <= 0) return;
    amiga_audio_render(R.st_buf, n);
    if (!R.spk) return;
    static const int32_t GAIN[5] = { 0, 64, 128, 192, 256 };
    int v = R.cfg.volume;
    int32_t g = GAIN[v < 0 ? 0 : v > 4 ? 4 : v];
    if (!g) return;
    for (int i = 0; i < n; i++) {
        int32_t s = ((int32_t)R.st_buf[2 * i] + R.st_buf[2 * i + 1]) * g >> 9;
        R.pcm[i] = (int16_t)(s < -32768 ? -32768 : s > 32767 ? 32767 : s);
    }
    aos_hal_spk_write(R.pcm, n);
}

/* ---------------------------------------------------------------------------
 * Disks and states
 * ------------------------------------------------------------------------ */

static void title_of(int drive, const am_media_t *md)
{
    snprintf(R.status.dfname[drive], sizeof R.status.dfname[drive], "%s", md ? md->title : "");
}

/* A disk into a drive; false (and the error said) when it could not. */
static bool insert(int drive, const am_media_t *md)
{
    if (md->kind == AM_M_SYSTEM || md->kind == AM_M_NONE) return true;
    char adf[AM_PATH_MAX], err[120] = "";
    if (!am_media_adf(md, adf, sizeof adf, err, sizeof err)) {
        snprintf(R.err, sizeof R.err, "%s", err);
        aos_hal_log(AM_TAG, "DF%d: %s: %s", drive, md->title, err);
        return false;
    }
    if (!amiga_floppy_insert(drive, adf)) {
        snprintf(R.err, sizeof R.err, "%s", _("La disquetera no pudo leer el disco"));
        aos_hal_log(AM_TAG, "DF%d: %s: not taken", drive, adf);
        return false;
    }
    title_of(drive, md);
    aos_hal_log(AM_TAG, "DF%d: %s", drive, md->title);
    return true;
}

static void state_path(char *p, size_t n, bool slot)
{
    char k[AM_NAME_MAX + 4];
    snprintf(k, sizeof k, "%.58s%s", R.md.key, slot ? "_1" : "");
    am_save_path(k, "st", p, n);
}

static void state_save(bool slot)
{
    size_t cap = amiga_state_size();
    if (!cap) return;
    uint8_t *b = am_psram(cap);
    if (!b) return;
    amiga_floppy_flush();
    size_t n = amiga_state_save(b, cap);
    char p[AM_PATH_MAX];
    state_path(p, sizeof p, slot);
    if (!n || !am_write_file(p, b, n)) aos_hal_log(AM_TAG, "cannot write %s", p);
    else aos_hal_log(AM_TAG, "state saved: %u KB", (unsigned)(n / 1024));
    free(b);
}

static bool state_load(bool slot)
{
    char p[AM_PATH_MAX];
    state_path(p, sizeof p, slot);
    uint32_t len = 0;
    uint8_t *b = am_read_file(p, &len);
    if (!b) return false;
    char why[120] = "";
    amiga_state_machine_t sm;
    bool ok = amiga_state_machine(b, len, &sm) && amiga_state_load(b, len, why, sizeof why);
    free(b);
    aos_hal_log(AM_TAG, "state %s%s%s", ok ? "resumed" : "not usable", why[0] ? ": " : "", why);
    return ok;
}

/* A loader looking for a sync word other than AmigaDOS's ($4489) on a
 * plain .adf: the image holds AmigaDOS tracks only, so a protected or
 * custom track (Rob Northen's Copylock looks for $8914) is not there and
 * the program fails (a Guru, a black screen). Disk images taken out of
 * WHDLoad installs and cracked copies without their protection do this;
 * the screen says so once. (From the worker, during a frame.) */
static void disk_hook(uint16_t dsklen, uint16_t sync, uint16_t adkcon, int cylinder, int side, uint32_t pt)
{
    (void)dsklen;
    (void)cylinder;
    (void)side;
    (void)pt;
    if (!(adkcon & 0x0400) || sync == 0x4489 || R.status.protect) return;
    for (int d = 0; d < 2; d++) {
        const char *p = amiga_floppy_path(d);
        if (!p || !p[0]) continue;
        FILE *f = fopen(p, "rb");
        char head[8] = { 0 };
        bool extended = f && fread(head, 1, 8, f) == 8 && !memcmp(head, "UAE-", 4);
        if (f) fclose(f);
        if (extended) return;               /* raw tracks: the sync may well be there */
    }
    R.status.protect = sync;
    aos_hal_log(AM_TAG, "the program looks for sync $%04X, which a plain .adf cannot hold", sync);
}

/* ---------------------------------------------------------------------------
 * The machine
 * ------------------------------------------------------------------------ */

static void free_all(void)
{
    amiga_disk_hook = NULL;
    if (R.inited) {
        amiga_release();            /* the disks out (their tracks written), the core's buffers back */
        R.inited = false;
    }
    free(R.chip);
    free(R.slow);
    free(R.fast);
    free(R.kick);
    free(R.ext);
    free(R.tables);
    free(R.picture);
    R.chip = R.slow = R.fast = R.kick = R.ext = R.tables = R.picture = NULL;
}

static bool load(void)
{
    R.nkicks = am_kicks_find(R.kicks, AM_KICKS_MAX);
    /* A disk of AROS's boots only with AROS's ROM (with a Kickstart its
     * startup fails: "Unable to load boot/amiga/AROSBootstrap"): with the
     * setting on automatic, AROS is chosen for it, or the list says so */
    const am_kick_t *k = NULL;
    char adf[AM_PATH_MAX], aerr[120];
    bool aros_disk = R.md.kind != AM_M_SYSTEM && am_media_adf(&R.md, adf, sizeof adf, aerr, sizeof aerr) &&
                     am_adf_is_aros(adf);
    if (aros_disk && R.cfg.kick == 0) {
        for (int i = 0; i < R.nkicks && !k; i++)
            if (R.kicks[i].aros && R.kicks[i].ext[0]) k = &R.kicks[i];
        if (!k) {
            snprintf(R.err, sizeof R.err, "%s",
                     _("Este disco es de AROS y arranca sólo con AROS: poné sus dos mitades, aros-rom.bin y "
                       "aros-ext.bin, en la carpeta amiga/bios de la tarjeta."));
            return false;
        }
        aos_hal_log(AM_TAG, "%s: an AROS disk, AROS chosen", R.md.title);
    }
    if (!k) k = am_kick_pick(R.kicks, R.nkicks, R.cfg.kick);
    if (!k) {
        bool aros_half = false, only_020 = false;
        for (int i = 0; i < R.nkicks; i++) {
            if (R.kicks[i].aros && !R.kicks[i].ext[0]) aros_half = true;
            if (R.kicks[i].needs_020) only_020 = true;
        }
        if (aros_half) {
            snprintf(R.err, sizeof R.err, "%s",
                     _("Falta la otra mitad de AROS: aros-ext.bin, al lado de aros-rom.bin en amiga/bios."));
        } else if (only_020) {
            snprintf(R.err, sizeof R.err, "%s",
                     _("Los Kickstart de amiga/bios son de un A1200 o un A4000, que tienen un 68020: hace "
                       "falta el de un A500 (1.3, 2.04 o 3.1 del A500/A600) o AROS."));
        } else {
            snprintf(R.err, sizeof R.err, "%s",
                     _("Falta el Kickstart. Copiá el de tu Amiga (kick13.rom, por ejemplo) o las dos mitades "
                       "libres de AROS a la carpeta amiga/bios de la tarjeta."));
        }
        return false;
    }
    R.kick_used = *k;
    uint32_t chip, slow, fast;
    am_mem_sizes(R.cfg.mem, &chip, &slow, &fast);
    /* The biggest first (the picture's line records, 3.2 MB), while the
     * PSRAM is least cut up; the ROMs read straight into their working
     * copies (the core swaps each word in place: kickstart == rom and
     * extension == ext_rom), no dump beside them. */
    uint32_t ks = 0, es = 0;
    const char *failed = NULL;
    size_t failed_n = 0;
#define TAKE(dst, n, name)                                      \
    do {                                                        \
        if (!failed && (n)) {                                   \
            (dst) = am_psram(n);                                \
            if (!(dst)) { failed = (name); failed_n = (n); }    \
        }                                                       \
    } while (0)
    TAKE(R.picture, amiga_picture_size(), "picture");
    TAKE(R.chip, chip, "chip RAM");
    TAKE(R.slow, slow, "slow RAM");
    TAKE(R.fast, fast, "fast RAM");
    TAKE(R.tables, AMIGA_OPCODE_TABLES_SIZE, "68000 tables");
#undef TAKE
    if (!failed) {
        R.kick = am_read_file(k->path, &ks);
        if (!R.kick) {
            failed = "Kickstart";
            failed_n = k->size;
        }
    }
    if (!failed && k->aros) {
        R.ext = am_read_file(k->ext, &es);
        if (!R.ext || es != 512 * 1024) {
            failed = "AROS's extension ROM";
            failed_n = 512 * 1024;
        }
    }
    if (failed) {
        uint32_t hi = 0, hp = 0;
        aos_hal_heap_info(&hi, &hp);
        aos_hal_log(AM_TAG, "no memory for the %s (%u B): %u B of PSRAM free; picture %u B, chip %u, slow %u, "
                    "fast %u, tables %u, Kickstart %u, extension %u", failed, (unsigned)failed_n, (unsigned)hp,
                    (unsigned)amiga_picture_size(), (unsigned)chip, (unsigned)slow, (unsigned)fast,
                    (unsigned)AMIGA_OPCODE_TABLES_SIZE, (unsigned)k->size, k->aros ? 512u * 1024 : 0u);
        snprintf(R.err, sizeof R.err, "%s", _("Falta memoria"));
        return false;
    }
    memset(R.picture, 0, amiga_picture_size());
    {
        uint32_t hi = 0, hp = 0;
        aos_hal_heap_info(&hi, &hp);
        aos_hal_log(AM_TAG, "memory: picture %u KB, chip %u, slow %u, fast %u, ROMs %u KB; %u KB of PSRAM left",
                    (unsigned)(amiga_picture_size() / 1024), (unsigned)(chip / 1024), (unsigned)(slow / 1024),
                    (unsigned)(fast / 1024), (unsigned)((ks + es) / 1024), (unsigned)(hp / 1024));
    }
    amiga_config_t c = { 0 };
    c.model = AMIGA_A500;
    c.ecs = chip > 512 * 1024 || (!k->aros && k->major >= 37) || k->aros;
    c.ntsc = R.cfg.ntsc;
    c.chip = R.chip;
    c.chip_size = chip;
    c.slow = R.slow;
    c.slow_size = slow;
    c.fast = R.fast;
    c.fast_size = fast;
    c.kickstart = R.kick;
    c.kickstart_size = ks;
    c.rom = R.kick;
    c.extension = R.ext;
    c.ext_rom = R.ext;
    c.opcode_tables = R.tables;
    c.picture = R.picture;
    if (!amiga_init(&c)) {
        snprintf(R.err, sizeof R.err, _("%s no arranca en este Amiga."), k->name);
        return false;
    }
    R.inited = true;
    amiga_floppy_turbo(R.cfg.turbo != 0);
    amiga_audio_enable(true);
    amiga_disk_hook = disk_hook;
    snprintf(R.status.kick, sizeof R.status.kick, "%s", k->name);
    R.status.ntsc = R.cfg.ntsc;
    title_of(0, NULL);
    title_of(1, NULL);

    bool resumed = R.resume && state_load(false);
    if (!resumed) {
        if (!insert(0, &R.md)) return false;
    } else {
        /* the state put its disks back by their files' names */
        amiga_floppy_status_t fs;
        amiga_floppy_status(&fs);
        for (int d = 0; d < 2; d++) {
            const char *p = amiga_floppy_path(d);
            if (!p || !p[0]) continue;
            const char *b = strrchr(p, '/');
            snprintf(R.status.dfname[d], sizeof R.status.dfname[d], "%s", b ? b + 1 : p);
            char *dot = strrchr(R.status.dfname[d], '.');
            if (dot) *dot = 0;
        }
        if (amiga_floppy_path(0) && amiga_floppy_path(0)[0]) title_of(0, &R.md);
    }
    aos_hal_log(AM_TAG, "%s: %s, %s%s, %u KB chip, %u KB slow, %u KB fast%s", R.md.title, k->name,
                c.ecs ? "ECS" : "OCS", R.cfg.ntsc ? " NTSC" : " PAL", (unsigned)(chip / 1024),
                (unsigned)(slow / 1024), (unsigned)(fast / 1024), resumed ? " (resumed)" : "");
    return true;
}

static void requests(void)
{
    uint32_t q = __atomic_exchange_n(&R.req, 0, __ATOMIC_ACQ_REL);
    if (!q) return;
    if (q & REQ_CONFIG) {
        am_cfg_t c = R.req_cfg;
        amiga_floppy_turbo(c.turbo != 0);
        R.cfg = c;
    }
    if (q & REQ_RESET) amiga_reset();
    for (int d = 0; d < 2; d++) {
        if (q & (d ? REQ_EJECT1 : REQ_EJECT0)) {
            amiga_floppy_eject(d);
            title_of(d, NULL);
        }
        if (q & (d ? REQ_INSERT1 : REQ_INSERT0)) {
            am_media_t md = R.req_md[d];
            if (!insert(d, &md)) aos_hal_log(AM_TAG, "%s", R.err);
        }
    }
    if (q & REQ_STATE_SAVE) state_save(true);
    if (q & REQ_STATE_LOAD) state_load(true);
}

static void status_update(void)
{
    amiga_floppy_status_t fs;
    amiga_floppy_status(&fs);
    amiga_chips_t ch;
    amiga_get_chips(&ch);
    R.status.light = (int8_t)fs.light;
    R.status.power = ch.led;
    for (int d = 0; d < 2; d++) {
        const char *p = amiga_floppy_path(d);
        R.status.df[d] = p && p[0];
    }
}

static void worker(void *arg)
{
    (void)arg;
    uint64_t t0 = aos_hal_uptime_us();
    if (!load()) {
        R.state = AM_RUN_ERROR;
        return;
    }
    aos_hal_log(AM_TAG, "ready in %u ms", (unsigned)((aos_hal_uptime_us() - t0) / 1000));
    R.spk_seen = false;
    R.spk = aos_hal_spk_open(AMIGA_AUDIO_HZ);
    if (!R.spk) aos_hal_log(AM_TAG, "no speaker: playing silent");
    status_update();
    R.state = AM_RUN_RUNNING;

    uint64_t next = aos_hal_uptime_us();
    uint32_t last_yield = (uint32_t)aos_hal_uptime_ms(), stats_ms = last_yield, flush_ms = last_yield;
    uint32_t n_frames = 0, writes_seen = 0;
    uint64_t busy_us = 0, worst_us = 0;
    uint32_t win_ms = last_yield, win_frames = 0, behind_ms = 0, settle_ms = last_yield + BEHIND_SETTLE_MS;
    int slow_seconds = 0;
    uint64_t win_busy = 0;
    R.behind = false;

    while (!aos_hal_worker_should_stop() && !R.quit) {
        uint32_t now_ms = (uint32_t)aos_hal_uptime_ms();
        requests();
        if (R.paused) {
            aos_hal_worker_sleep(10);
            next = aos_hal_uptime_us();
            win_ms = (uint32_t)aos_hal_uptime_ms();     /* (a second of its own after) */
            win_frames = 0;
            win_busy = 0;
            settle_ms = win_ms + BEHIND_SETTLE_MS;
            slow_seconds = 0;
            continue;
        }
        uint32_t period_us = 1000000u / (uint32_t)amiga_screen_hz();

        uint64_t t = aos_hal_uptime_us();
        amiga_run_frame();
        __atomic_add_fetch(&R.frames, 1, __ATOMIC_RELEASE);
        sound_out();
        uint64_t took = aos_hal_uptime_us() - t;
        busy_us += took;
        if (took > worst_us) worst_us = took;
        n_frames++;
        win_busy += took;
        win_frames++;
        if (now_ms - win_ms >= 1000) {
            float span = (float)(now_ms - win_ms) * 1000.0f;
            float speed = (float)win_frames * (float)period_us / span, load = (float)win_busy / span;
            bool judged = (int32_t)(now_ms - settle_ms) >= 0;
            slow_seconds = judged && speed < BEHIND_SPEED ? slow_seconds + 1 : 0;
            if (!R.behind && slow_seconds >= BEHIND_SECONDS) {
                R.behind = true;
                behind_ms = now_ms;
                if (R.cfg.skip == 1)
                    aos_hal_log(AM_TAG, "%s: behind (%.0f%% of real time): every other picture drawn", R.md.key,
                                (double)(speed * 100.0f));
            } else if (R.behind && load < CAUGHT_UP_LOAD && now_ms - behind_ms >= BEHIND_HOLD_MS) {
                R.behind = false;
                if (R.cfg.skip == 1)
                    aos_hal_log(AM_TAG, "%s: caught up (%.0f%% busy): every picture drawn", R.md.key,
                                (double)(load * 100.0f));
            }
            win_ms = now_ms;
            win_frames = 0;
            win_busy = 0;
        }
        status_update();

        /* written tracks to the card once the drive has been quiet a while */
        amiga_floppy_status_t fs;
        amiga_floppy_status(&fs);
        uint32_t w = fs.writes[0] + fs.writes[1];
        if (w != writes_seen) {
            writes_seen = w;
            flush_ms = now_ms;
        } else if (fs.light < 0 && amiga_floppy_dirty() && now_ms - flush_ms > FLUSH_MS) {
            amiga_floppy_flush();
            flush_ms = now_ms;
        }

        next += period_us;
        if (R.spk && R.cfg.volume > 0) {
            int q = aos_hal_spk_queued();
            int pace = AMIGA_AUDIO_HZ * PACE_FRAMES / 50;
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
                last_yield = (uint32_t)aos_hal_uptime_ms();
            }
        } else if (n - next > 8ull * period_us) {
            next = n;                                   /* hopelessly behind: start over */
        }
        if ((uint32_t)aos_hal_uptime_ms() - last_yield >= YIELD_MS) {
            aos_hal_worker_sleep(1);                    /* the tasks below it on core 0 (YIELD_MS) */
            last_yield = (uint32_t)aos_hal_uptime_ms();
        }
        if (now_ms - stats_ms >= STATS_MS) {
            uint32_t dt = now_ms - stats_ms;
            R.status.fps = n_frames * 1000.0f / dt;
            R.status.load = (float)busy_us / (dt * 10.0f);
            aos_hal_log(AM_TAG, "%s: %.1f frames/s, %.2f ms a frame (worst %.2f), cpu %.0f%% of real time",
                        R.md.key, (double)R.status.fps, n_frames ? (double)busy_us / n_frames / 1000.0 : 0.0,
                        (double)worst_us / 1000.0, (double)R.status.load);
            /* where the frames' time went (the core's own count): line
             * start, the 68000 (with its bus waits), Agnus's fetch, the
             * copper, the blits, the line's end (Denise), the rest (CIAs,
             * floppy, input, interrupts), Paula, the frame's end */
            uint64_t pr[AMIGA_PROF_N], tot = 0;
            amiga_profile(pr);
            for (int i = 0; i < AMIGA_PROF_N; i++) tot += pr[i];
            if (tot) {
                unsigned p[AMIGA_PROF_N];
                for (int i = 0; i < AMIGA_PROF_N; i++) p[i] = (unsigned)((pr[i] * 1000 + tot / 2) / tot);
                aos_hal_log(AM_TAG, "%s: 68000 %u.%u%%, fetch %u.%u%%, copper %u.%u%%, blitter %u.%u%%, line end %u.%u%%, "
                            "line start %u.%u%%, Paula %u.%u%%, rest %u.%u%%", R.md.key,
                            p[AMIGA_PROF_CPU] / 10, p[AMIGA_PROF_CPU] % 10, p[AMIGA_PROF_FETCH] / 10,
                            p[AMIGA_PROF_FETCH] % 10, p[AMIGA_PROF_COPPER] / 10, p[AMIGA_PROF_COPPER] % 10,
                            p[AMIGA_PROF_BLITTER] / 10, p[AMIGA_PROF_BLITTER] % 10, p[AMIGA_PROF_DENISE] / 10,
                            p[AMIGA_PROF_DENISE] % 10, p[AMIGA_PROF_LINE_START] / 10, p[AMIGA_PROF_LINE_START] % 10,
                            p[AMIGA_PROF_PAULA] / 10, p[AMIGA_PROF_PAULA] % 10,
                            (p[AMIGA_PROF_OTHER] + p[AMIGA_PROF_FRAME_END]) / 10,
                            (p[AMIGA_PROF_OTHER] + p[AMIGA_PROF_FRAME_END]) % 10);
            }
            stats_ms = now_ms;
            n_frames = 0;
            busy_us = worst_us = 0;
        }
    }

    amiga_floppy_flush();
    if (R.save_state) state_save(false);
    if (R.spk) aos_hal_spk_close();
    R.spk = false;
    R.state = AM_RUN_IDLE;
}

/* ---------------------------------------------------------------------------
 * From the screen
 * ------------------------------------------------------------------------ */

bool am_run_start(const am_media_t *md, const am_cfg_t *cfg, bool resume)
{
    if (R.state == AM_RUN_LOADING || R.state == AM_RUN_RUNNING) return false;
    aos_hal_worker_stop();
    free_all();
    R.md = *md;
    R.cfg = *cfg;
    R.resume = resume;
    R.err[0] = 0;
    R.paused = false;
    R.req = 0;
    R.save_state = false;
    R.frames = 0;
    memset(&R.status, 0, sizeof R.status);
    R.status.light = -1;
    R.state = AM_RUN_LOADING;
    if (!aos_hal_worker_start_on("amiga", worker, NULL, STACK_BYTES, 0, 3)) {
        snprintf(R.err, sizeof R.err, "%s", _("Otra app está usando el procesador"));
        R.state = AM_RUN_ERROR;
        return false;
    }
    return true;
}

void am_run_stop(bool save_state)
{
    R.save_state = save_state && R.state == AM_RUN_RUNNING;
    R.paused = false;
    if (aos_hal_worker_running()) {
        R.quit = true;
        for (int ms = 0; aos_hal_worker_running() && ms < QUIT_WAIT_MS; ms += 10) aos_hal_sleep_ms(10);
    }
    aos_hal_worker_stop();
    R.quit = false;
    if (aos_hal_worker_running()) {
        /* still at the card: its memory stays, rather than freed under it */
        aos_hal_log(AM_TAG, "the machine did not stop in %d ms: its memory is left allocated", QUIT_WAIT_MS);
        return;
    }
    R.state = AM_RUN_IDLE;
    free_all();
}

static void request(uint32_t bit) { __atomic_or_fetch(&R.req, bit, __ATOMIC_ACQ_REL); }

am_run_state_t am_run_state(void) { return R.state; }
bool am_run_behind(void) { return R.behind && R.state == AM_RUN_RUNNING; }
const char *am_run_error(void) { return R.err; }
void am_run_pause(bool paused) { R.paused = paused; }

void am_run_config(const am_cfg_t *cfg)
{
    R.req_cfg = *cfg;
    R.cfg.volume = cfg->volume;
    request(REQ_CONFIG);
}

void am_run_reset(void) { request(REQ_RESET); }

void am_run_insert(int drive, const am_media_t *md)
{
    drive = drive ? 1 : 0;
    R.req_md[drive] = *md;
    request(drive ? REQ_INSERT1 : REQ_INSERT0);
}

void am_run_eject(int drive) { request(drive ? REQ_EJECT1 : REQ_EJECT0); }

void am_run_state_slot(bool save) { request(save ? REQ_STATE_SAVE : REQ_STATE_LOAD); }

void am_run_status(am_status_t *st) { *st = R.status; }

void am_run_key(uint8_t code, bool down)
{
    if (R.state == AM_RUN_RUNNING) amiga_key(code, down);
}

void am_run_mouse(int dx, int dy, uint8_t buttons)
{
    if (R.state == AM_RUN_RUNNING) amiga_mouse(dx, dy, buttons);
}

void am_run_joy(uint8_t bits)
{
    if (R.state == AM_RUN_RUNNING) amiga_joystick(bits);
}

bool am_run_frame_ready(uint32_t *seq)
{
    uint32_t f = __atomic_load_n(&R.frames, __ATOMIC_ACQUIRE);
    if (R.state != AM_RUN_RUNNING || f == *seq) return false;
    *seq = f;
    return true;
}
