/*
 * P4OS - Atari ST: the machine, running in the worker.
 *
 * The worker (core 0, beside Wi-Fi; LVGL is on core 1) loads the TOS,
 * puts the disk in and runs the machine a frame at a time (VBL to VBL: 50
 * a second, 60, or 71 on the monochrome monitor). The picture is not
 * copied here: the screen (ats_view.c, on core 1) turns the core's lines
 * into pixels while the next frame runs, as esp32emu's presenter does on
 * the Tab5.
 *
 * The input (keys, the mouse, the joystick) comes from any task into a
 * queue of this file's and goes to the core between frames, from this
 * task alone: the core's IKBD then needs no lock (esp32ste's takes a
 * spinlock of FreeRTOS's, which a card app has not).
 *
 * Pacing, as the Amiga's: the microsecond clock sets each frame's deadline
 * and the speaker's queue nudges it, so the machine runs exactly as fast
 * as the speaker plays and the two never drift.
 *
 * Disks: the core reads and writes a copy of the card's disk in .save/
 * (ats_media_image). An .st is written through as the ST writes it; an
 * .msa's tracks are kept unpacked beside it and packed again when the
 * drive has been quiet a few seconds, when the disk comes out and when
 * the app leaves.
 */
#include "ats.h"
#include "../core/st/include/st.h"

#include "aos_hal.h"
#include "aos_i18n.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define PACE_FRAMES 3               /* frames of sound kept queued ahead  */
#define STACK_BYTES (24 * 1024)     /* PSRAM                              */
#define STATS_MS    5000
#define FLUSH_MS    3000            /* an .msa packed again, once quiet   */
/* The longest the worker runs without a sleep: it shares core 0 at
 * priority 3 with the tasks below it, the hang watchdog's beat among them
 * (the Amiga, 2026-12-09: the board restarted when a game kept the machine
 * behind). A millisecond every 100 costs 1 % while it is behind. */
#define YIELD_MS    100
/* How long leaving waits for the worker (a disk's tracks to the card on
 * the way out) before it gives up on it */
#define QUIT_WAIT_MS 15000
/* "Frames drawn: automatic", as the Amiga's: under BEHIND_SPEED of real
 * time for BEHIND_SECONDS, every other picture; back once its frames take
 * under CAUGHT_UP_LOAD of the time, BEHIND_HOLD_MS at least in between */
#define BEHIND_SPEED     0.96f
#define CAUGHT_UP_LOAD   0.85f
#define BEHIND_HOLD_MS   5000
#define BEHIND_SETTLE_MS 3000
#define BEHIND_SECONDS   2
#define AUDIO_MAX   2048
#define KEYQ        64

enum {
    REQ_RESET = 1 << 0, REQ_CONFIG = 1 << 1, REQ_INSERT0 = 1 << 2, REQ_INSERT1 = 1 << 3,
    REQ_EJECT0 = 1 << 4, REQ_EJECT1 = 1 << 5,
};

static struct {
    ats_media_t          md;
    ats_cfg_t            cfg;
    volatile ats_run_state_t state;
    char                 err[240];

    volatile bool        paused;
    volatile bool        quit;      /* ats_run_stop(): the worker's loop ends (QUIT_WAIT_MS) */
    volatile bool        behind;    /* ats_run_behind() */
    volatile uint32_t    req;
    ats_media_t          req_md[2];
    ats_cfg_t            req_cfg;

    /* the machine's memory: ours, given to the core */
    uint8_t             *ram, *rom, *tables, *tos;
    ats_tos_t            toses[ATS_TOS_MAX];
    int                  ntos;
    bool                 inited;
    char                 hd[ATS_PATH_MAX];

    /* the input, from any task (the worker hands it to the core) */
    struct { uint8_t code, down; } keyq[KEYQ];
    volatile uint32_t    key_head, key_tail;
    volatile int32_t     mdx, mdy;
    volatile uint8_t     mbtn, joy;
    uint8_t              mbtn_sent, joy_sent;

    int16_t              st_buf[AUDIO_MAX * 2];
    int16_t              pcm[AUDIO_MAX];
    bool                 spk, spk_seen;
#if defined(AOS_SIM) || defined(AOS_SIM_BUILTIN)
    FILE                *tap;       /* ATS_SIM_WAV: what goes to the speaker, for the simulator */
    uint32_t             tap_n;
#endif

    ats_status_t         status;
    volatile uint32_t    frames;
} R;

/* ---------------------------------------------------------------------------
 * Sound: the YM2149's (and the STE's DMA sound) stereo to the speaker's
 * one channel
 * ------------------------------------------------------------------------ */

#if defined(AOS_SIM) || defined(AOS_SIM_BUILTIN)
static void tap_header(FILE *f, uint32_t n)
{
    uint32_t rate = ST_AUDIO_HZ, br = rate * 2, data = n * 2, riff = 36 + data, fmt = 16;
    uint16_t h[4] = { 1, 1, 2, 16 };
    fseek(f, 0, SEEK_SET);
    fwrite("RIFF", 1, 4, f);
    fwrite(&riff, 4, 1, f);
    fwrite("WAVEfmt ", 1, 8, f);
    fwrite(&fmt, 4, 1, f);
    fwrite(h, 2, 2, f);
    fwrite(&rate, 4, 1, f);
    fwrite(&br, 4, 1, f);
    fwrite(h + 2, 2, 2, f);
    fwrite("data", 1, 4, f);
    fwrite(&data, 4, 1, f);
    fseek(f, 0, SEEK_END);
}
#endif

static void sound_out(void)
{
    int n = st_audio_pending();
    if (n > AUDIO_MAX) n = AUDIO_MAX;
    if (n <= 0) return;
    n = st_audio_render(R.st_buf, n);
    if (n <= 0) return;
    /* the YM's three channels at full volume are a quarter of the range:
     * the third step plays them as they come, both sides summed */
    static const int32_t GAIN[5] = { 0, 160, 320, 512, 768 };
    int v = R.cfg.volume;
    int32_t g = GAIN[v < 0 ? 0 : v > 4 ? 4 : v];
    for (int i = 0; i < n; i++) {
        int32_t s = ((int32_t)R.st_buf[2 * i] + R.st_buf[2 * i + 1]) * g >> 9;
        R.pcm[i] = (int16_t)(s < -32768 ? -32768 : s > 32767 ? 32767 : s);
    }
#if defined(AOS_SIM) || defined(AOS_SIM_BUILTIN)
    if (R.tap) {
        fwrite(R.pcm, 2, (size_t)n, R.tap);
        R.tap_n += (uint32_t)n;
        if ((R.tap_n / (size_t)n) % 50 == 0) tap_header(R.tap, R.tap_n);    /* (whole even if the simulator quits) */
    }
#endif
    if (R.spk && g) aos_hal_spk_write(R.pcm, n);
}

/* ---------------------------------------------------------------------------
 * Disks
 * ------------------------------------------------------------------------ */

static void title_of(int drive, const ats_media_t *md)
{
    snprintf(R.status.dfname[drive], sizeof R.status.dfname[drive], "%s", md ? md->title : "");
}

/* A disk into a drive; false (and the error said) when it could not. */
static bool insert(int drive, const ats_media_t *md)
{
    if (md->kind == ATS_M_SYSTEM || md->kind == ATS_M_NONE) return true;
    char img[ATS_PATH_MAX], err[120] = "";
    if (!ats_media_image(md, img, sizeof img, err, sizeof err)) {
        snprintf(R.err, sizeof R.err, "%s", err);
        aos_hal_log(ATS_TAG, "%c: %s: %s", 'A' + drive, md->title, err);
        return false;
    }
    if (!st_floppy_insert(drive, img)) {
        snprintf(R.err, sizeof R.err, "%s", _("La disquetera no pudo leer el disco"));
        aos_hal_log(ATS_TAG, "%c: %s: not taken", 'A' + drive, img);
        return false;
    }
    title_of(drive, md);
    aos_hal_log(ATS_TAG, "%c: %s", 'A' + drive, md->title);
    return true;
}

/* ---------------------------------------------------------------------------
 * The machine
 * ------------------------------------------------------------------------ */

static void free_all(void)
{
    if (R.inited) {
        st_release();               /* the disks out (an .msa packed again), the core's buffers back */
        R.inited = false;
    }
    free(R.ram);
    free(R.rom);
    free(R.tables);
    free(R.tos);
    R.ram = R.rom = R.tables = R.tos = NULL;
}

static bool load(void)
{
    R.ntos = ats_tos_find(R.toses, ATS_TOS_MAX);
    const ats_tos_t *t = ats_tos_pick(R.toses, R.ntos, R.cfg.tos);
    if (!t) {
        snprintf(R.err, sizeof R.err, "%s",
                 _("Falta el TOS. Bajá EmuTOS (libre) desde la Tienda, o copiá el TOS de tu Atari a la carpeta "
                   "atarist/tos de la tarjeta."));
        return false;
    }
    uint32_t tos_len = 0;
    R.tos = ats_tos_read(t, &tos_len);
    uint32_t ram = ats_mem_bytes(R.cfg.mem);
    const char *failed = NULL;
    if (!R.tos) failed = "TOS";
    /* the biggest first, while the PSRAM is least cut up */
    if (!failed && !(R.ram = ats_psram(ram))) failed = "RAM";
    if (!failed && !(R.tables = ats_psram(ST_OPCODE_TABLES_SIZE))) failed = "68000 tables";
    if (!failed && !(R.rom = ats_psram(tos_len))) failed = "ROM";
    if (failed) {
        uint32_t hi = 0, hp = 0;
        aos_hal_heap_info(&hi, &hp);
        aos_hal_log(ATS_TAG, "no memory for the %s: %u B of PSRAM free; RAM %u, tables %u, TOS %u", failed,
                    (unsigned)hp, (unsigned)ram, (unsigned)ST_OPCODE_TABLES_SIZE, (unsigned)tos_len);
        snprintf(R.err, sizeof R.err, "%s", R.tos ? _("Falta memoria") : _("No se pudo leer el TOS"));
        return false;
    }
    st_config_t c = { 0 };
    c.ram = R.ram;
    c.ram_size = ram;
    c.tos = R.tos;
    c.tos_size = tos_len;
    c.rom = R.rom;
    c.monitor = R.cfg.mono ? ST_MONITOR_MONO : ST_MONITOR_COLOR;
    c.any_resolution = true;            /* the monitor follows the mode TOS sets, as a multisync one */
    c.start_resolution = -1;
    c.start_hz = R.cfg.hz60 ? ST_START_60HZ : ST_START_50HZ;
    c.model = (R.cfg.model == ATS_MODEL_STE || t->ste) ? ST_MODEL_STE : ST_MODEL_ST;
    c.max_cpu_speed = ST_CPU_SPEED_8MHZ;
    c.opcode_tables = R.tables;
    if (R.cfg.hd) {
        ats_hd_path(R.hd, sizeof R.hd);
        c.hd_path = R.hd;
        c.hd_boot = false;              /* the floppy in A: boots, as games expect; C: is there for files */
    }
    st_audio_enable(true);
    if (!st_init(&c)) {
        snprintf(R.err, sizeof R.err, _("%s no arranca en este Atari."), t->name);
        return false;
    }
    free(R.tos);                        /* st_init() made its own copy (R.rom) */
    R.tos = NULL;
    R.inited = true;
    static const st_floppy_timing_t FT[3] = { ST_FLOPPY_FAST, ST_FLOPPY_AUTO, ST_FLOPPY_REAL };
    st_set_floppy_timing(FT[R.cfg.floppy <= 2 ? R.cfg.floppy : 1]);
    snprintf(R.status.tos, sizeof R.status.tos, "%s", t->name);
    title_of(0, NULL);
    title_of(1, NULL);
    if (!insert(0, &R.md)) return false;
    /* the disk goes in before the power: a disk in A: at power-on boots */
    st_reset();
    {
        uint32_t hi = 0, hp = 0;
        aos_hal_heap_info(&hi, &hp);
        aos_hal_log(ATS_TAG, "%s: %s, %s, %u KB, %s monitor, %d Hz%s; %u KB of PSRAM left", R.md.title, t->name,
                    c.model == ST_MODEL_STE ? "STE" : "ST", (unsigned)(ram / 1024), R.cfg.mono ? "mono" : "colour",
                    R.cfg.hz60 ? 60 : 50, R.cfg.hd ? ", drive C:" : "", (unsigned)(hp / 1024));
    }
    return true;
}

/* the input queued since the last frame, to the core */
static void input_in(void)
{
    while (R.key_tail != __atomic_load_n(&R.key_head, __ATOMIC_ACQUIRE)) {
        uint32_t i = R.key_tail % KEYQ;
        st_ikbd_key(R.keyq[i].code, R.keyq[i].down != 0);
        __atomic_store_n(&R.key_tail, R.key_tail + 1, __ATOMIC_RELEASE);
    }
    int dx = __atomic_exchange_n(&R.mdx, 0, __ATOMIC_ACQ_REL);
    int dy = __atomic_exchange_n(&R.mdy, 0, __ATOMIC_ACQ_REL);
    uint8_t b = R.mbtn;
    if (dx || dy || b != R.mbtn_sent) {
        st_ikbd_mouse(dx, dy, (b & 1) != 0, (b & 2) != 0);
        R.mbtn_sent = b;
    }
    uint8_t j = R.joy;
    if (j != R.joy_sent) {
        st_ikbd_joystick(1, j);
        R.joy_sent = j;
    }
}

static void requests(void)
{
    uint32_t q = __atomic_exchange_n(&R.req, 0, __ATOMIC_ACQ_REL);
    if (!q) return;
    if (q & REQ_CONFIG) {
        ats_cfg_t c = R.req_cfg;
        static const st_floppy_timing_t FT[3] = { ST_FLOPPY_FAST, ST_FLOPPY_AUTO, ST_FLOPPY_REAL };
        st_set_floppy_timing(FT[c.floppy <= 2 ? c.floppy : 1]);
        R.cfg = c;
    }
    if (q & REQ_RESET) st_reset();
    for (int d = 0; d < 2; d++) {
        if (q & (d ? REQ_EJECT1 : REQ_EJECT0)) {
            st_floppy_eject(d);
            title_of(d, NULL);
        }
        if (q & (d ? REQ_INSERT1 : REQ_INSERT0)) {
            ats_media_t md = R.req_md[d];
            st_floppy_eject(d);
            if (!insert(d, &md)) aos_hal_log(ATS_TAG, "%s", R.err);
        }
    }
}

static void status_update(void)
{
    st_floppy_status_t fs;
    st_floppy_status(&fs);
    R.status.light = (int8_t)fs.light;
    for (int d = 0; d < 2; d++) R.status.df[d] = st_floppy_path(d) != NULL;
    st_screen_mode_t m;
    st_get_screen_mode(&m);
    R.status.hz = (uint8_t)m.hz;
    R.status.mode = m.planes == 4 ? 0 : m.planes == 2 ? 1 : 2;
}

static void worker(void *arg)
{
    (void)arg;
    uint64_t t0 = aos_hal_uptime_us();
    if (!load()) {
        R.state = ATS_RUN_ERROR;
        return;
    }
    aos_hal_log(ATS_TAG, "ready in %u ms", (unsigned)((aos_hal_uptime_us() - t0) / 1000));
    R.spk_seen = false;
    R.spk = aos_hal_spk_open(ST_AUDIO_HZ);
    if (!R.spk) aos_hal_log(ATS_TAG, "no speaker: playing silent");
#if defined(AOS_SIM) || defined(AOS_SIM_BUILTIN)
    {
        const char *tap = getenv("ATS_SIM_WAV");
        R.tap = tap ? fopen(tap, "wb") : NULL;
        R.tap_n = 0;
        if (R.tap) tap_header(R.tap, 0);
    }
#endif
    status_update();
    R.state = ATS_RUN_RUNNING;

    uint64_t next = aos_hal_uptime_us();
    uint32_t last_yield = (uint32_t)aos_hal_uptime_ms(), stats_ms = last_yield, flush_ms = last_yield;
    uint32_t n_frames = 0, writes_seen = 0;
    uint64_t busy_us = 0, worst_us = 0;
    uint32_t win_ms = last_yield, win_frames = 0, behind_ms = 0, settle_ms = last_yield + BEHIND_SETTLE_MS;
    int slow_seconds = 0;
    uint64_t win_busy = 0;
    bool msa_dirty = false;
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
        input_in();
        uint64_t t = aos_hal_uptime_us();
        st_run_frame();
        __atomic_add_fetch(&R.frames, 1, __ATOMIC_RELEASE);
        sound_out();
        uint64_t took = aos_hal_uptime_us() - t;
        status_update();
        uint32_t period_us = 1000000u / (R.status.hz ? R.status.hz : 50);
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
                    aos_hal_log(ATS_TAG, "%s: behind (%.0f%% of real time): every other picture drawn", R.md.key,
                                (double)(speed * 100.0f));
            } else if (R.behind && load < CAUGHT_UP_LOAD && now_ms - behind_ms >= BEHIND_HOLD_MS) {
                R.behind = false;
                if (R.cfg.skip == 1)
                    aos_hal_log(ATS_TAG, "%s: caught up (%.0f%% busy): every picture drawn", R.md.key,
                                (double)(load * 100.0f));
            }
            win_ms = now_ms;
            win_frames = 0;
            win_busy = 0;
        }

        /* an .msa packed again once the drive has been quiet a while (an
         * .st is written through as the ST writes) */
        st_floppy_status_t fs;
        st_floppy_status(&fs);
        uint32_t w = fs.writes[0] + fs.writes[1];
        if (w != writes_seen) {
            writes_seen = w;
            flush_ms = now_ms;
            msa_dirty = true;
        } else if (msa_dirty && fs.light < 0 && now_ms - flush_ms > FLUSH_MS) {
            st_floppy_flush(0);
            st_floppy_flush(1);
            msa_dirty = false;
            flush_ms = now_ms;
        }

        next += period_us;
        if (R.spk && R.cfg.volume > 0) {
            int q = aos_hal_spk_queued();
            int pace = ST_AUDIO_HZ * PACE_FRAMES / 50;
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
            st_status_t ss;
            st_get_status(&ss);
            aos_hal_log(ATS_TAG, "%s: %.1f frames/s (%d Hz), %.2f ms a frame (worst %.2f), cpu %.0f%% of real time; "
                        "pc $%06x", R.md.key, (double)R.status.fps, R.status.hz,
                        n_frames ? (double)busy_us / n_frames / 1000.0 : 0.0, (double)worst_us / 1000.0,
                        (double)R.status.load, (unsigned)ss.pc);
            stats_ms = now_ms;
            n_frames = 0;
            busy_us = worst_us = 0;
        }
    }

    st_floppy_flush(0);
    st_floppy_flush(1);
#if defined(AOS_SIM) || defined(AOS_SIM_BUILTIN)
    if (R.tap) {
        tap_header(R.tap, R.tap_n);
        fclose(R.tap);
        R.tap = NULL;
    }
#endif
    if (R.spk) aos_hal_spk_close();
    R.spk = false;
    R.state = ATS_RUN_IDLE;
}

/* ---------------------------------------------------------------------------
 * From the screen
 * ------------------------------------------------------------------------ */

bool ats_run_start(const ats_media_t *md, const ats_cfg_t *cfg)
{
    if (R.state == ATS_RUN_LOADING || R.state == ATS_RUN_RUNNING) return false;
    aos_hal_worker_stop();
    free_all();
    R.md = *md;
    R.cfg = *cfg;
    R.err[0] = 0;
    R.paused = false;
    R.req = 0;
    R.frames = 0;
    R.key_head = R.key_tail = 0;
    R.mdx = R.mdy = 0;
    R.mbtn = R.mbtn_sent = 0;
    R.joy = R.joy_sent = 0;
    memset(&R.status, 0, sizeof R.status);
    R.status.light = -1;
    R.state = ATS_RUN_LOADING;
    if (!aos_hal_worker_start_on("atarist", worker, NULL, STACK_BYTES, 0, 3)) {
        snprintf(R.err, sizeof R.err, "%s", _("Otra app está usando el procesador"));
        R.state = ATS_RUN_ERROR;
        return false;
    }
    return true;
}

void ats_run_stop(void)
{
    R.paused = false;
    if (aos_hal_worker_running()) {
        R.quit = true;
        for (int ms = 0; aos_hal_worker_running() && ms < QUIT_WAIT_MS; ms += 10) aos_hal_sleep_ms(10);
    }
    aos_hal_worker_stop();
    R.quit = false;
    if (aos_hal_worker_running()) {
        /* still at the card: its memory stays, rather than freed under it */
        aos_hal_log(ATS_TAG, "the machine did not stop in %d ms: its memory is left allocated", QUIT_WAIT_MS);
        return;
    }
    R.state = ATS_RUN_IDLE;
    free_all();
}

static void request(uint32_t bit) { __atomic_or_fetch(&R.req, bit, __ATOMIC_ACQ_REL); }

ats_run_state_t ats_run_state(void) { return R.state; }
bool ats_run_behind(void) { return R.behind && R.state == ATS_RUN_RUNNING; }
const char *ats_run_error(void) { return R.err; }
void ats_run_pause(bool paused) { R.paused = paused; }

void ats_run_config(const ats_cfg_t *cfg)
{
    R.req_cfg = *cfg;
    R.cfg.volume = cfg->volume;
    request(REQ_CONFIG);
}

void ats_run_reset(void) { request(REQ_RESET); }

void ats_run_insert(int drive, const ats_media_t *md)
{
    drive = drive ? 1 : 0;
    R.req_md[drive] = *md;
    request(drive ? REQ_INSERT1 : REQ_INSERT0);
}

void ats_run_eject(int drive) { request(drive ? REQ_EJECT1 : REQ_EJECT0); }

void ats_run_status(ats_status_t *st) { *st = R.status; }

void ats_run_key(uint8_t code, bool down)
{
    if (R.state != ATS_RUN_RUNNING || !code || code > 0x72) return;
    uint32_t h = R.key_head;
    if (h - __atomic_load_n(&R.key_tail, __ATOMIC_ACQUIRE) >= KEYQ) return;      /* full: dropped */
    R.keyq[h % KEYQ].code = code;
    R.keyq[h % KEYQ].down = down;
    __atomic_store_n(&R.key_head, h + 1, __ATOMIC_RELEASE);
}

void ats_run_mouse(int dx, int dy, uint8_t buttons)
{
    if (R.state != ATS_RUN_RUNNING) return;
    if (dx) __atomic_add_fetch(&R.mdx, dx, __ATOMIC_ACQ_REL);
    if (dy) __atomic_add_fetch(&R.mdy, dy, __ATOMIC_ACQ_REL);
    R.mbtn = buttons;
}

void ats_run_joy(uint8_t bits)
{
    if (R.state == ATS_RUN_RUNNING) R.joy = bits;
}

bool ats_run_frame_ready(uint32_t *seq)
{
    uint32_t f = __atomic_load_n(&R.frames, __ATOMIC_ACQUIRE);
    if (R.state != ATS_RUN_RUNNING || f == *seq) return false;
    *seq = f;
    return true;
}
