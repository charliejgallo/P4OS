/*
 * P4OS - DOS: the PC, running in the worker.
 *
 * The worker (core 0, beside Wi-Fi; LVGL is on core 1) switches the PC on
 * and runs it a video frame at a time (a 60th or a 70th of a second, as
 * the card sets it). Nothing here touches LVGL: the screen (ds_game.c)
 * talks to this file through a ring of keys, a few volatile fields and
 * the frame slots.
 *
 * Pacing, as the Emulador's and the other computers': the microsecond
 * clock sets each frame's deadline and the speaker's queue nudges it, so
 * the PC runs exactly as fast as the speaker plays. At "as fast as it
 * goes" the clock of the CPU follows the board instead: the frame keeps
 * its time, and the MHz are raised or lowered every half second to fill
 * about 85% of it.
 *
 * Two cores: the PC has this one to itself. The picture leaves it as a
 * snapshot of the card (the registers and the memory shown, xt_video_snap)
 * in one of three slots, FREE -> WRITING -> READY -> READING -> FREE; the
 * screen takes the newest and draws it on LVGL's core. The AdLib's writes
 * are noted with their sample and played on the other core while the next
 * frame runs (aos_hal_worker_split): a frame later, the same samples.
 *
 * Doing nothing: when DOS (or a program) only asks the keyboard again and
 * again, the BIOS lets the CPU sleep until the next interrupt (xt_bios.c),
 * and the frame costs next to nothing.
 *
 * The folder that is C: goes back to the card after a pause in DOS's
 * writing (xt_disk_idle), when the menu opens and when the app closes.
 */
#include "ds.h"

#include "aos_hal.h"
#include "aos_i18n.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define SLOTS        3
#define PACE_MS      60             /* sound kept queued ahead            */
#define STACK_BYTES  (24 * 1024)    /* PSRAM                               */
#define STATS_MS     5000
#define YIELD_MS     50             /* a guest that never halts still leaves core 0 a tick this often:
                                 * mDNS, MQTT and other apps' notices run there at a lower priority */
#define PROF_EVERY   64             /* the CPU's profile: a frame in so many, */
                                    /* by turns its parts and its opcodes */
#define KEYQ         256
#define MAX_KHZ      400000
#define MIN_KHZ      4772

enum { SLOT_FREE = 0, SLOT_WRITING, SLOT_READY, SLOT_READING };

/* a slot holds the card's snapshot; the screen draws it on its own core */
typedef struct {
    xt_vsnap_t snap;
} slot_t;

static struct {
    ds_cfg_t             cfg;
    volatile ds_run_state_t state;
    char                 err[160];
    xt_t                *m;

    /* from the screen */
    volatile bool        paused;
    volatile bool        reset_req, sync_req, speed_req;
    uint16_t             keyq[KEYQ];
    volatile uint32_t    kq_head, kq_tail;
    volatile int32_t     mdx, mdy;
    volatile uint8_t     mbtn;
    volatile int32_t     jx, jy;
    volatile uint8_t     jbtn;
    volatile int         insert_req;            /* drive + 1 */
    char                 insert_name[DS_NAME_MAX * 2];
    volatile uint8_t     volume;

    /* frames */
    slot_t               slot[SLOTS];
    volatile int         st[SLOTS];
    volatile uint32_t    seq[SLOTS];
    uint32_t             frame_seq;

    /* sound */
    bool                 spk, spk_seen;

    /* stats */
    volatile float       fps, load, mhz;
    volatile bool        busy_disk;
    volatile bool        boot_failed;
    volatile int         mode;
    uint32_t             khz;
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
    xt_t *m = R.m;
    if (!xt_video_pending(m)) return;
    int i = grab_slot();
    if (i < 0) return;                      /* the screen holds them all: next time */
    if (!xt_video_snap(m, &R.slot[i].snap)) {
        __atomic_store_n(&R.st[i], SLOT_FREE, __ATOMIC_RELEASE);
        return;
    }
    R.seq[i] = ++R.frame_seq;
    __atomic_store_n(&R.st[i], SLOT_READY, __ATOMIC_RELEASE);
}

/* the newest picture, drawn here (LVGL's core) from its snapshot */
bool ds_run_frame(ds_frame_t *out, uint32_t *seq)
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
    xt_vout_t o = { out->px, out->pal, 0, 0, false };
    xt_video_draw(&R.slot[best].snap, &o);
    out->w = o.w;
    out->h = o.h;
    out->mono = o.mono;
    *seq = R.seq[best];
    __atomic_store_n(&R.st[best], SLOT_FREE, __ATOMIC_RELEASE);
    return true;
}

/* ---------------------------------------------------------------------------
 * Sound
 * ------------------------------------------------------------------------ */

static void sound_out(void)
{
    xt_t *m = R.m;
    int n = m->snd.pcm_n;
    m->snd.pcm_n = 0;
    if (!R.spk || n <= 0) return;
    static const int32_t GAIN[5] = { 0, 40, 80, 128, 192 };
    int v = R.volume;
    int32_t g = GAIN[v > 4 ? 4 : v];
    if (!g) return;
    int16_t *pcm = m->snd.pcm;
    for (int i = 0; i < n; i++) {
        int32_t y = (pcm[i] * g) >> 7;
        if (y > 32767) y = 32767;
        if (y < -32767) y = -32767;
        pcm[i] = (int16_t)y;
    }
    aos_hal_spk_write(pcm, n);
}

/* ---------------------------------------------------------------------------
 * The machine
 * ------------------------------------------------------------------------ */

static xt_disk_t *open_drive(int i, const char *name)
{
    if (!name[0]) return NULL;
    char p[DS_PATH_MAX];
    ds_media_path(name, p, sizeof p);
    if (i < 2) return xt_disk_open(p, true);
    struct stat st;
    if (stat(p, &st) != 0) return NULL;
    if (S_ISDIR(st.st_mode)) return xt_disk_folder(p, 512);
    return xt_disk_open(p, false);
}

static bool fail(const char *msg)
{
    snprintf(R.err, sizeof R.err, "%s", msg);
    return false;
}

static bool power_on(void)
{
    const ds_cfg_t *c = &R.cfg;
    xt_config_t xc = { 0 };
    xc.cpu = c->cpu;
    xc.khz = ds_speed_khz(c->speed, c->cpu);
    if (!xc.khz) xc.khz = 20000;
    xc.video = c->video;
    xc.mem_kb = c->mem_kb;
    xc.ext_kb = c->cpu == XT_CPU_286 ? c->ext_kb : 0;
    xc.adlib = c->adlib;
    xc.sb = c->sb;
    xc.mouse = c->mouse;
    xc.joy = c->pad == DS_PAD_GAMEPORT;
    xc.boot = c->boot_a ? 0 : 2;
    R.khz = xc.khz;
    R.m = ds_psram(sizeof(xt_t));
    if (!R.m) return fail(_("Falta memoria"));
    if (!xt_init(R.m, &xc)) {
        free(R.m);
        R.m = NULL;
        return fail(_("Falta memoria"));
    }
    xt_t *m = R.m;
    if (!xt_sound_defer(m) && (c->adlib || c->sb)) aos_hal_log(DS_TAG, "the AdLib stays on this core");
    for (int i = 0; i < XT_DRIVES; i++) {
        m->disk[i] = open_drive(i, c->drive[i]);
        if (c->drive[i][0] && !m->disk[i]) aos_hal_log(DS_TAG, "drive %c: cannot open %s", 'A' + i, c->drive[i]);
    }
    if (!m->disk[2] && !m->disk[0]) return fail(_("No hay un disco para arrancar: falta la carpeta dos/c"));
    xt_reset(m);
    aos_hal_log(DS_TAG, "on: %s at %u kHz, %s, %d KB + %d KB extended, A:%s B:%s C:%s D:%s",
                c->cpu == XT_CPU_286 ? "286" : "8088", (unsigned)xc.khz,
                c->video == XT_VID_CGA ? "CGA" : c->video == XT_VID_EGA ? "EGA"
                : c->video == XT_VID_HGC ? "Hercules" : "VGA",
                c->mem_kb, xc.ext_kb, c->drive[0], c->drive[1], c->drive[2], c->drive[3]);
    return true;
}

static void power_off(void)
{
    if (!R.m) return;
    xt_free(R.m);                       /* the disks: written back and closed */
    free(R.m);
    R.m = NULL;
}

static void requests(uint32_t now_ms)
{
    xt_t *m = R.m;
    /* keys */
    while (R.kq_tail != R.kq_head) {
        uint16_t e = R.keyq[R.kq_tail % KEYQ];
        __atomic_store_n(&R.kq_tail, R.kq_tail + 1, __ATOMIC_RELEASE);
        uint16_t sc = e & 0x7FFF;
        if (sc & 0x4000) sc = (uint16_t)(0xE000 | (sc & 0xFF));
        xt_key(m, sc, !(e & 0x8000));
    }
    /* the mouse */
    int32_t dx = __atomic_exchange_n(&R.mdx, 0, __ATOMIC_ACQ_REL);
    int32_t dy = __atomic_exchange_n(&R.mdy, 0, __ATOMIC_ACQ_REL);
    xt_mouse(m, dx, dy, R.mbtn);
    xt_joystick(m, R.jx, R.jy, 0, 0, R.jbtn);
    if (R.speed_req) {
        R.speed_req = false;
        uint32_t k = ds_speed_khz(R.cfg.speed, R.cfg.cpu);
        if (k) {
            R.khz = k;
            xt_set_speed(m, R.cfg.cpu, k);
        }
    }
    if (R.reset_req) {
        R.reset_req = false;
        for (int i = 0; i < XT_DRIVES; i++) xt_disk_flush(m->disk[i]);
        xt_reset(m);
    }
    int ins = R.insert_req;
    if (ins) {
        R.insert_req = 0;
        int d = ins - 1;
        xt_disk_close(m->disk[d]);
        m->disk[d] = open_drive(d, R.insert_name);
        m->changed[d] = true;
        aos_hal_log(DS_TAG, "drive %c: %s", 'A' + d, m->disk[d] ? R.insert_name : "(empty)");
    }
    if (R.sync_req) {
        R.sync_req = false;
        for (int i = 0; i < XT_DRIVES; i++) xt_disk_sync(m->disk[i]);
    }
    static uint32_t idle_ms;
    if (now_ms - idle_ms >= 500) {
        idle_ms = now_ms;
        bool busy = false;
        for (int i = 0; i < XT_DRIVES; i++) {
            xt_disk_idle(m->disk[i], now_ms);
            busy |= xt_disk_busy(m->disk[i]);
        }
        R.busy_disk = busy;
    }
}

/* A frame in two halves: the PC here, the AdLib of the frame before on
 * the other core (or both here, one after the other, where there is no
 * other: the simulator). */
static void halves(void *arg, int part)
{
    (void)arg;
    if (part == 0) xt_frame_cpu(R.m);
    else xt_sound_opl_play(R.m);
}

/* The CPU's profile, the frames it was taken in: the share of each part,
 * the marks' cost made up from the plain loop's time (loop_t over loop_n
 * instructions, the frames not profiled). */
static void log_profile(uint64_t loop_t, uint64_t loop_n)
{
    xt_prof_t p;
    xt_cpu_profile(&p, loop_t, loop_n);
    uint64_t tot = 0;
    for (int i = 0; i < XT_PROF_N; i++) tot += p.t[i];
    if (!tot || !p.instr) return;
    unsigned q[XT_PROF_N];
    for (int i = 0; i < XT_PROF_N; i++) q[i] = (unsigned)((p.t[i] * 1000 + tot / 2) / tot);
    uint32_t hz = xt_prof_hz();
    /* tenths of the board's cycles; the simulator counts a clock: ns */
#define PER(x, n) (unsigned)(hz ? (x) * 10000000000ull / hz / (n) : ((x) * 10 + (n) / 2) / (n))
    unsigned raw = PER(p.raw, p.instr), mark = PER(p.mark16, 65536);
    aos_hal_log(DS_TAG, "profile (a frame in %d, %u k instructions; with its marks %u.%u %s an instruction, "
                "a mark %u.%u): fetch/decode %u.%u%%, execute %u.%u%%, memory %u.%u%%, flags %u.%u%%, I/O %u.%u%%, "
                "loop %u.%u%%",
                PROF_EVERY, (unsigned)(p.instr / 1000), raw / 10, raw % 10, hz ? "ns" : "cycles", mark / 10, mark % 10,
                q[XT_PROF_DECODE] / 10, q[XT_PROF_DECODE] % 10, q[XT_PROF_EXEC] / 10, q[XT_PROF_EXEC] % 10,
                q[XT_PROF_MEM] / 10, q[XT_PROF_MEM] % 10, q[XT_PROF_FLAGS] / 10, q[XT_PROF_FLAGS] % 10,
                q[XT_PROF_IO] / 10, q[XT_PROF_IO] % 10, q[XT_PROF_LOOP] / 10, q[XT_PROF_LOOP] % 10);
#undef PER
}

/* The opcodes' profile: the ten that took the most, each one's share of
 * the time and its cycles (the board's) an instruction. The mark each
 * instruction carries is made up, as the parts', from the plain loop. */
static void log_ops(uint64_t loop_t, uint64_t loop_n)
{
    static uint64_t t[256];
    static uint32_t n[256];
    uint64_t instr, raw = 0, cnt = 0;
    xt_cpu_profile_ops(t, n, &instr);
    for (int i = 0; i < 256; i++) {
        raw += t[i];
        cnt += n[i];
    }
    if (!cnt || !loop_n) return;
    /* a mark, 16.16: what the timed instructions took beyond the plain loop's */
    uint64_t want = loop_t * cnt / loop_n;
    uint64_t mark16 = raw > want ? ((raw - want) << 16) / cnt : 0;
    uint64_t tot = 0;
    for (int i = 0; i < 256; i++) {
        uint64_t c = (mark16 * n[i]) >> 16;
        t[i] = t[i] > c ? t[i] - c : 0;
        tot += t[i];
    }
    if (!tot) return;
    uint32_t hz = xt_prof_hz();
    char line[400];
    int len = snprintf(line, sizeof line, "opcodes (a frame in %d, %u k instructions; %s an instruction):",
                       PROF_EVERY * 2, (unsigned)(cnt / 1000), hz ? "ns" : "cycles");
    for (int k = 0; k < 10 && len < (int)sizeof line - 40; k++) {
        int best = -1;
        for (int i = 0; i < 256; i++)
            if (n[i] && (best < 0 || t[i] > t[best])) best = i;
        if (best < 0 || !t[best]) break;
        unsigned share = (unsigned)((t[best] * 1000 + tot / 2) / tot);
        uint64_t per10 = hz ? t[best] * 10000000000ull / hz / n[best] : (t[best] * 10 + n[best] / 2) / n[best];
        len += snprintf(line + len, sizeof line - (size_t)len, " %02X %u.%u%% %u.%u%s", best, share / 10, share % 10,
                        (unsigned)(per10 / 10), (unsigned)(per10 % 10), k < 9 ? "," : "");
        n[best] = 0;
    }
    aos_hal_log(DS_TAG, "%s", line);
}

/* The frames not profiled, whole: the counter's time of each step of a
 * frame and the plain loop's own, an instruction; and the clock's. */
enum { FT_CPU, FT_END, FT_PICTURE, FT_SOUND, FT_N };
static uint64_t s_ft[FT_N], s_ft_us;

static void log_time(uint64_t loop_t, uint64_t n)
{
    if (!n) {
        memset(s_ft, 0, sizeof s_ft);
        s_ft_us = 0;
        return;
    }
    uint32_t hz = xt_prof_hz();
    /* the counter's units an instruction, tenths; ns where it is a clock */
#define PER(x) (unsigned)(hz ? (x) * 10000000000ull / hz / n : ((x) * 10 + n / 2) / n)
    uint64_t tot = 0;
    for (int i = 0; i < FT_N; i++) tot += s_ft[i];
    uint64_t events = s_ft[FT_CPU] > loop_t ? s_ft[FT_CPU] - loop_t : 0;
    unsigned v[6] = { PER(tot), PER(loop_t), PER(events), PER(s_ft[FT_END]), PER(s_ft[FT_PICTURE]),
                      PER(s_ft[FT_SOUND]) };
#undef PER
    unsigned clock_ns = (unsigned)(s_ft_us * 1000 / n);
    aos_hal_log(DS_TAG, "time (%u k instructions, not profiled): %u.%u %s an instruction: the CPU's loop %u.%u, "
                "the frame's events %u.%u, its end %u.%u, the picture %u.%u, the sound out %u.%u; by the clock %u ns",
                (unsigned)(n / 1000), v[0] / 10, v[0] % 10, hz ? "ns" : "cycles", v[1] / 10, v[1] % 10, v[2] / 10,
                v[2] % 10, v[3] / 10, v[3] % 10, v[4] / 10, v[4] % 10, v[5] / 10, v[5] % 10, clock_ns);
    memset(s_ft, 0, sizeof s_ft);
    s_ft_us = 0;
}

static void worker(void *arg)
{
    (void)arg;
    uint64_t t0 = aos_hal_uptime_us();
    if (!power_on()) {
        R.state = DS_RUN_ERROR;
        aos_hal_log(DS_TAG, "power on failed: %s", R.err);
        power_off();
        return;
    }
    aos_hal_log(DS_TAG, "ready in %u ms", (unsigned)((aos_hal_uptime_us() - t0) / 1000));
    xt_t *m = R.m;
    R.spk_seen = false;
    R.spk = aos_hal_spk_open(XT_AUDIO_RATE);
    if (!R.spk) aos_hal_log(DS_TAG, "no speaker: silent");
    R.state = DS_RUN_RUNNING;

    if (R.cfg.speed == DS_SPEED_MAX) xt_set_speed(m, R.cfg.cpu, R.khz = 20000);
    const int pace = XT_AUDIO_RATE * PACE_MS / 1000;
    uint64_t next = aos_hal_uptime_us();
    uint32_t last_yield = (uint32_t)aos_hal_uptime_ms(), stats_ms = last_yield, adapt_ms = last_yield;
    uint32_t n_frames = 0, ins0 = m->icount, prof_n = 0;
    uint64_t busy_us = 0, adapt_busy = 0, adapt_total = 0;
    bool adapt_slept = false;
    {
        xt_prof_t junk;                         /* from now on */
        uint64_t jt, jn;
        xt_cpu_profile(&junk, 0, 0);
        xt_cpu_loop_time(&jt, &jn);
    }

    while (!aos_hal_worker_should_stop()) {
        uint32_t now_ms = (uint32_t)aos_hal_uptime_ms();
        requests(now_ms);
        if (R.paused) {
            m->snd.pcm_n = 0;
            aos_hal_worker_sleep(10);
            next = aos_hal_uptime_us();
            continue;
        }
        uint64_t t = aos_hal_uptime_us();
        /* now and then a frame with the CPU's parts timed (slower) */
        bool prof = ++prof_n % PROF_EVERY == 0;
        xt_prof_on = prof;
        xt_prof_ops = (prof_n / PROF_EVERY) & 1;
        m->slept = false;
        uint32_t c0 = xt_prof_now();
        if (xt_sound_opl_busy(m)) {
            if (!aos_hal_worker_split(halves, NULL)) {
                halves(NULL, 0);
                halves(NULL, 1);
            }
        } else {
            xt_frame_cpu(m);
        }
        xt_prof_on = false;
        uint32_t c1 = xt_prof_now();
        xt_sound_frame_end(m);
        if (m->reboot) {
            m->reboot = false;
            for (int i = 0; i < XT_DRIVES; i++) xt_disk_flush(m->disk[i]);
            xt_reset(m);
        }
        uint32_t c2 = xt_prof_now();
        publish();
        uint32_t c3 = xt_prof_now();
        sound_out();
        uint32_t c4 = xt_prof_now();
        uint64_t spent = aos_hal_uptime_us() - t;
        if (!prof) {
            s_ft[FT_CPU] += c1 - c0;
            s_ft[FT_END] += c2 - c1;
            s_ft[FT_PICTURE] += c3 - c2;
            s_ft[FT_SOUND] += c4 - c3;
            s_ft_us += spent;
        }
        busy_us += spent;
        n_frames++;
        R.boot_failed = m->boot_failed;
        R.mode = m->v.mode;

        uint32_t period_us = (uint32_t)((uint64_t)m->v.frame_ticks * 1000000u / XT_PIT_HZ);
        if (R.cfg.speed == DS_SPEED_MAX && !prof) {    /* the profile's frame: slower */
            adapt_busy += spent;
            adapt_total += period_us;
            /* a frame the CPU slept in (HLT, DOS or Windows idle) says
             * nothing of what the board could do: the clock may come down
             * on it but not go up (it ran to 400 MHz on an idle prompt,
             * then the first busy frames ran long) */
            if (m->slept) adapt_slept = true;
            if (now_ms - adapt_ms >= 500 && adapt_total) {
                /* 85% of the time, a step at a time */
                uint64_t want = adapt_total * 85 / 100;
                uint64_t k = (uint64_t)R.khz * want / (adapt_busy ? adapt_busy : 1);
                if (k > (uint64_t)R.khz * 3 / 2) k = (uint64_t)R.khz * 3 / 2;
                if (k < (uint64_t)R.khz / 2) k = R.khz / 2;
                if (adapt_slept && k > R.khz) k = R.khz;
                if (k > MAX_KHZ) k = MAX_KHZ;
                if (k < MIN_KHZ) k = MIN_KHZ;
                R.khz = (uint32_t)k;
                xt_set_speed(m, R.cfg.cpu, R.khz);
                adapt_ms = now_ms;
                adapt_busy = adapt_total = 0;
                adapt_slept = false;
            }
        }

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
            next = n;
        }
        if (now_ms - last_yield >= YIELD_MS) {
            last_yield = now_ms;
            aos_hal_worker_sleep(1);            /* the others' turn */
        }
        if (now_ms - stats_ms >= STATS_MS) {
            uint32_t dt = now_ms - stats_ms;
            R.fps = n_frames * 1000.0f / dt;
            R.load = (float)(uint32_t)busy_us / (dt * 10.0f);
            R.mhz = R.khz / 1000.0f;
            aos_hal_log(DS_TAG, "%.1f frames/s, cpu %.0f%% of real time, %.2f MHz %s, %u k instructions/s, mode %02X",
                        (double)R.fps, (double)R.load, (double)R.mhz, R.cfg.cpu == XT_CPU_286 ? "286" : "8088",
                        (unsigned)((m->icount - ins0) / dt), m->v.mode & 0xFF);
            uint64_t loop_t, loop_n;
            xt_cpu_loop_time(&loop_t, &loop_n);
            log_time(loop_t, loop_n);
            log_profile(loop_t, loop_n);
            log_ops(loop_t, loop_n);
            stats_ms = now_ms;
            n_frames = 0;
            busy_us = 0;
            ins0 = m->icount;
        }
    }
    if (R.spk) aos_hal_spk_close();
    R.spk = false;
    power_off();
    R.state = DS_RUN_IDLE;
}

/* ---------------------------------------------------------------------------
 * From the screen
 * ------------------------------------------------------------------------ */

bool ds_run_start(const ds_cfg_t *c)
{
    if (R.state == DS_RUN_STARTING || R.state == DS_RUN_RUNNING) return false;
    aos_hal_worker_stop();
    R.cfg = *c;
    R.err[0] = 0;
    R.paused = false;
    R.reset_req = R.sync_req = false;
    R.kq_head = R.kq_tail = 0;
    R.mdx = R.mdy = 0;
    R.mbtn = 0;
    R.jx = R.jy = 0;
    R.jbtn = 0;
    R.insert_req = 0;
    R.volume = c->volume;
    R.fps = R.load = R.mhz = 0;
    R.boot_failed = false;
    R.mode = 3;
    for (int i = 0; i < SLOTS; i++) {
        xt_vsnap_t *sn = &R.slot[i].snap;
        if (!sn->bmem) sn->bmem = ds_psram(0x10000);
        if (!sn->vram) sn->vram = ds_psram(0x40000);
        if (!sn->bmem || !sn->vram) {
            snprintf(R.err, sizeof R.err, "%s", _("Falta memoria"));
            R.state = DS_RUN_ERROR;
            return false;
        }
        R.st[i] = SLOT_FREE;
        R.seq[i] = 0;
    }
    R.frame_seq = 0;
    R.state = DS_RUN_STARTING;
    if (!aos_hal_worker_start_on("dos", worker, NULL, STACK_BYTES, 0, 3)) {
        snprintf(R.err, sizeof R.err, "%s", _("Otra app está usando el procesador"));
        R.state = DS_RUN_ERROR;
        return false;
    }
    return true;
}

void ds_run_stop(void)
{
    R.paused = false;
    aos_hal_worker_stop();
    if (R.m) power_off();
    R.state = DS_RUN_IDLE;
    for (int i = 0; i < SLOTS; i++) {
        free(R.slot[i].snap.bmem);
        free(R.slot[i].snap.vram);
        R.slot[i].snap.bmem = R.slot[i].snap.vram = NULL;
    }
}

ds_run_state_t ds_run_state(void) { return R.state; }
const char *ds_run_error(void) { return R.err; }
void ds_run_pause(bool paused) { R.paused = paused; }
void ds_run_reset(void) { R.reset_req = true; }
void ds_run_sync(void) { R.sync_req = true; }

void ds_run_config(const ds_cfg_t *c)
{
    R.volume = c->volume;
    if (c->speed != R.cfg.speed) {
        R.cfg.speed = c->speed;
        R.speed_req = true;
    }
}

void ds_run_key(uint16_t sc, bool down)
{
    uint32_t h = R.kq_head;
    if (h - R.kq_tail >= KEYQ) return;
    uint16_t e = sc >= 0xE000 ? (uint16_t)(0x4000 | (sc & 0xFF)) : (uint16_t)(sc & 0xFF);
    if (!down) e |= 0x8000;
    R.keyq[h % KEYQ] = e;
    __atomic_store_n(&R.kq_head, h + 1, __ATOMIC_RELEASE);
}

void ds_run_mouse(int dx, int dy, uint8_t buttons)
{
    __atomic_add_fetch(&R.mdx, dx, __ATOMIC_ACQ_REL);
    __atomic_add_fetch(&R.mdy, dy, __ATOMIC_ACQ_REL);
    if (buttons != 0xFF) R.mbtn = buttons;              /* 0xFF: motion only */
}

void ds_run_joy(int x, int y, uint8_t buttons)
{
    R.jx = x;
    R.jy = y;
    R.jbtn = buttons;
}

void ds_run_insert(int drive, const char *name)
{
    if (drive < 0 || drive > 1) return;
    snprintf(R.insert_name, sizeof R.insert_name, "%s", name ? name : "");
    R.insert_req = drive + 1;
}

void ds_run_status(ds_status_t *st)
{
    st->fps = R.fps;
    st->load = R.load;
    st->mhz = R.mhz;
    st->disk_busy = R.busy_disk;
    st->floppy_led = 0;
    st->boot_failed = R.boot_failed;
    st->mode = R.mode;
}
