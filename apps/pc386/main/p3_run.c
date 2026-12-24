/*
 * P4OS - PC 386: the PC, running in the worker.
 *
 * The worker (core 0, beside Wi-Fi; LVGL is on core 1) switches the PC on
 * and runs it, a slice of some two thousand instructions after another, as
 * fast as they go: the PC's clocks (the timer, the VGA's retrace, the RTC)
 * are the board's, so what a slower CPU changes is how much gets done, not
 * the time. Nothing here touches LVGL.
 *
 * Doing nothing: the CPU halted (HLT, which Windows and DOS's idle do) gives
 * the core away until the next thing due (p3c_rest_us(): the PC's timer, its
 * clock) or the sound's turn, ten milliseconds at most, which is what a key
 * may wait.
 *
 * The picture isn't copied: LVGL's thread draws it straight from the video
 * memory (p3_run_picture), as a monitor reads it while the PC writes. The
 * PC is only switched off from that same thread, after the worker is gone.
 *
 * The sound: ten milliseconds at a time, by the clock, which the speaker's
 * queue nudges.
 *
 * Writes to the disks are gathered (port/p3c_plat.c) and go to the card
 * half a second after the last one, when the PC is paused (the menu,
 * another app in front) and when it is switched off.
 */
#include "p3.h"
#include "../port/p3c.h"

#include "aos_hal.h"
#include "aos_i18n.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STACK_BYTES  (32 * 1024)        /* PSRAM: the interpreter is slower on it only where it spills */
#define STATS_MS     5000
#define YIELD_MS     50                 /* a guest that never halts still leaves core 0 a tick this often:
                                         * mDNS, MQTT and the like run there at a lower priority */
#define KEYQ         256
#define SND_N        (P3C_RATE / 100)
#define PACE         (P3C_RATE * 60 / 1000)
#define REST_US      10000              /* the longest sleep of a halted PC */
#define CPU_MHZ      360                /* the board's */

static struct {
    p3_cfg_t             cfg;
    volatile p3_run_state_t state;
    char                 err[200];
    bool                 on;            /* the PC has memory: p3c_off() is due */

    volatile bool        paused, reset_req;
    uint16_t             keyq[KEYQ];
    volatile uint32_t    kq_head, kq_tail;
    volatile int32_t     mdx, mdy, mdz;
    volatile uint8_t     mbtn;
    volatile int         insert_req;    /* drive + 1 */
    char                 insert_name[P3_NAME_MAX * 2];
    volatile uint8_t     volume;
    volatile int         make;          /* 0, 1 asked, 2 done, 3 failed */
    char                 make_name[P3_NAME_MAX * 2];
    uint32_t             make_kb;
    char                 make_err[80];

    volatile float       mips, load;
    volatile uint32_t    cycles10, ram_kb, disk_ms;
    volatile bool        unsaved;
    volatile uint32_t    shown;

} R;

/* ---------------------------------------------------------------------------
 * What the PC asks for (p3c.h)
 * ------------------------------------------------------------------------ */

uint64_t p3c_hook_us(void) { return aos_hal_uptime_us(); }
void p3c_hook_log(const char *l) { aos_hal_log(P3_TAG, "[pc] %s", l); }
void p3c_hook_debug(int c)
{
    char l[160];
    if (!R.cfg.test || !p3c_test_line(c, l, sizeof l)) return;
    aos_hal_log(P3_TAG, "test: %s", l);          /* and on the PC's screen */
}

/* ---------------------------------------------------------------------------
 * The worker
 * ------------------------------------------------------------------------ */

static bool fail(const char *msg)
{
    snprintf(R.err, sizeof R.err, "%s", msg);
    return false;
}

static bool power_on(void)
{
    const p3_cfg_t *c = &R.cfg;
    static char path[P3_D_N][P3_PATH_MAX];
    p3c_config_t p = { .ram_kb = (uint32_t)c->mem_mb * 1024, .vram_kb = 1024, .gen = c->gen, .fpu = c->fpu,
                       .adlib = c->adlib, .boot = c->boot, .test = c->test };
    const char *file[P3_D_N] = { NULL };
    int any = 0;
    if (!c->test) {
        for (int i = 0; i < P3_D_N; i++) {
            if (!c->drive[i][0]) continue;
            p3_media_path(c->drive[i], path[i], sizeof path[i]);
            FILE *f = fopen(path[i], "rb");
            if (!f) {
                aos_hal_log(P3_TAG, "cannot open %s", path[i]);
                continue;
            }
            fclose(f);
            file[i] = path[i];
            any++;
        }
        p3_bios(&p.bios, &p.bios_n, &p.vgabios, &p.vgabios_n);
        if (!any) return fail(_("No hay ningún disco puesto: elegí uno en el menú. Los tuyos (.img o .iso) van en la "
                             "carpeta pc386 de la tarjeta."));
        p.floppy[0] = file[P3_D_FLOPPY];
        p.hd[0] = file[P3_D_HD1];
        p.hd[1] = file[P3_D_HD2];
        p.cd = file[P3_D_CD];
    }
    /* the decoded blocks' memory comes last and is what gives way: 2 MB,
     * or 1, or half (the interpreter runs without any, slower) */
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    uint32_t left = hp / 1024 > p.ram_kb + p.vram_kb + 1536 ? hp / 1024 - p.ram_kb - p.vram_kb - 1536 : 0;
#if defined(AOS_SIM) || defined(AOS_SIM_BUILTIN)
    left = 4096;
#endif
    p.blocks_kb = left >= 2048 ? 2048 : left >= 1024 ? 1024 : 512;
    if (!p3c_on(&p)) {
        const char *e = p3c_error();
        if (!strcmp(e, "no memory")) return fail(_("Falta memoria: cerrá otras apps y probá de nuevo."));
        snprintf(R.err, sizeof R.err, "%s\n%s", _("La PC no arrancó."), e);
        return false;
    }
    p3c_stats_t s;
    p3c_get_stats(&s);
    R.ram_kb = s.ram_kb;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log(P3_TAG, "on: a %d86%s, %u KB (%u asked), %u KB of video, %u KB of blocks, %u KB in all; psram free %u B; "
                "A:%s HD:%s,%s CD:%s", c->gen, c->fpu ? " with x87" : "", (unsigned)s.ram_kb, (unsigned)p.ram_kb,
                (unsigned)s.vram_kb, (unsigned)s.blocks_kb, (unsigned)(s.mem / 1024), (unsigned)hp,
                c->drive[0], c->drive[1], c->drive[2], c->drive[3]);
    return true;
}

static void make_disk(void)
{
    char p[P3_PATH_MAX];
    p3_media_path(R.make_name, p, sizeof p);
    const char *e = p3c_make_disk(p, R.make_kb);
    snprintf(R.make_err, sizeof R.make_err, "%s", e ? e : "");
    aos_hal_log(P3_TAG, "an empty disk, %s, %u KB: %s", R.make_name, (unsigned)R.make_kb, e ? e : "made");
    __atomic_store_n(&R.make, e ? 3 : 2, __ATOMIC_RELEASE);
}

static void requests(void)
{
    while (R.kq_tail != R.kq_head) {
        uint16_t e = R.keyq[R.kq_tail % KEYQ];
        __atomic_store_n(&R.kq_tail, R.kq_tail + 1, __ATOMIC_RELEASE);
        uint16_t sc = e & 0xFF;
        if (e & 0x4000) sc |= 0xE000;
        p3c_key(sc, !(e & 0x8000));
    }
    static uint32_t mouse_ms;
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (now - mouse_ms >= 10) {             /* a PS/2 mouse says a hundred things a second at most */
        int32_t dx = __atomic_exchange_n(&R.mdx, 0, __ATOMIC_ACQ_REL);
        int32_t dy = __atomic_exchange_n(&R.mdy, 0, __ATOMIC_ACQ_REL);
        int32_t dz = __atomic_exchange_n(&R.mdz, 0, __ATOMIC_ACQ_REL);
        uint8_t b = R.mbtn;
        /* with nothing new too: a report takes 127 places at most, and one
         * the PC hasn't read holds the next; what is left goes with this */
        mouse_ms = now;
        p3c_mouse(dx, dy, dz, b);
    }
    if (R.reset_req) {
        R.reset_req = false;
        p3c_flush();
        p3c_reset();
    }
    int ins = R.insert_req;
    if (ins) {
        char p[P3_PATH_MAX];
        int d = ins - 1;
        p3_media_path(R.insert_name, p, sizeof p);
        int r = 0;
        if (d == P3_D_FLOPPY) r = p3c_floppy(0, R.insert_name[0] ? p : NULL);
        else p3c_cd(R.insert_name[0] ? p : NULL);
        aos_hal_log(P3_TAG, "%s: %s%s", d == P3_D_FLOPPY ? "A" : "CD", R.insert_name, r ? " (it can't be used)" : "");
        __atomic_store_n(&R.insert_req, 0, __ATOMIC_RELEASE);
    }
    if (R.make == 1) make_disk();
}

/* is anything playing? */
static bool sound(bool spk, int16_t *pcm)
{
    static const int32_t GAIN[5] = { 0, 40, 80, 128, 192 };
    static uint32_t quiet;
    int loud = p3c_sound(pcm, SND_N);
    quiet = loud > 0 ? 0 : quiet + 1;
    int32_t g = GAIN[R.volume > 4 ? 4 : R.volume];
    if (!spk || !g || quiet > 200) return loud >= 0;    /* two seconds of silence: the speaker rests */
    if (loud < 0) memset(pcm, 0, SND_N * sizeof *pcm);
    for (int i = 0; i < SND_N; i++) {
        int32_t y = (pcm[i] * g) >> 7;
        pcm[i] = (int16_t)(y > 32767 ? 32767 : y < -32767 ? -32767 : y);
    }
    aos_hal_spk_write(pcm, SND_N);
    return loud >= 0;
}

static void worker(void *arg)
{
    (void)arg;
    p3_pack_install();
    uint64_t t0 = aos_hal_uptime_us();
    R.on = true;
    if (!power_on()) {
        aos_hal_log(P3_TAG, "power on failed: %s", R.err);
        p3c_off();
        R.on = false;
        R.state = P3_RUN_ERROR;
        return;
    }
    aos_hal_log(P3_TAG, "ready in %u ms", (unsigned)((aos_hal_uptime_us() - t0) / 1000));
    static int16_t pcm[SND_N];
    bool spk = aos_hal_spk_open(P3C_RATE);
    R.state = P3_RUN_RUNNING;

    uint64_t snd = aos_hal_uptime_us(), slept = 0;
    uint32_t stats_ms = (uint32_t)aos_hal_uptime_ms(), yield_ms = stats_ms, idle_ms = stats_ms;
    p3c_stats_t s0, s;
    p3c_get_stats(&s0);
    uint64_t s_disk = 0, snd_us = 0, n_slept = 0;
    bool was_paused = false;

    while (!aos_hal_worker_should_stop()) {
        requests();
        uint32_t now = (uint32_t)aos_hal_uptime_ms();
        if (R.paused) {
            if (!was_paused) {
                was_paused = true;
                p3c_pause(true);
                p3c_flush();
                R.unsaved = false;
            }
            aos_hal_worker_sleep(10);
            slept += 10000;
            yield_ms = now;
            continue;
        }
        if (was_paused) {
            was_paused = false;
            p3c_pause(false);
            snd = aos_hal_uptime_us();
            stats_ms = now;                 /* the pause isn't in the numbers */
            slept = snd_us = n_slept = 0;
            p3c_get_stats(&s0);
        }
        if (!p3c_step()) break;
        uint64_t t = aos_hal_uptime_us();
        bool fed = false;
        if (t >= snd) {
            fed = sound(spk, pcm);              /* the card asks for more with the next step */
            snd_us += aos_hal_uptime_us() - t;
            int q = spk ? aos_hal_spk_queued() : 0;
            int us = 10000;
            if (q > PACE * 2) us += 1000;
            else if (q > 0 && q < PACE) us -= 1000;
            snd = t - snd > 200000 ? t + 10000 : snd + us;
        }
        uint32_t rest = fed ? 0 : p3c_rest_us(REST_US);
        if (rest && snd < t + rest) rest = snd > t ? (uint32_t)(snd - t) : 0;
        if (rest || now - yield_ms >= YIELD_MS) {
            uint64_t z = aos_hal_uptime_us();
            aos_hal_worker_sleep(rest > 1000 ? (rest + 999) / 1000 : 1);    /* halted; or the others' turn */
            slept += aos_hal_uptime_us() - z;
            n_slept++;
            yield_ms = now;
        }
        if (now - idle_ms >= 100) {
            idle_ms = now;
            R.unsaved = p3c_flush_idle(500);
            p3c_get_stats(&s);
            if (s.disk_rd + s.disk_wr != s_disk) R.disk_ms = now | 1;
            s_disk = s.disk_rd + s.disk_wr;
        }
        if (now - stats_ms >= STATS_MS) {
            uint32_t dt = now - stats_ms;
            p3c_get_stats(&s);
            uint64_t ins = s.instr - s0.instr, busy = (uint64_t)dt * 1000 - (slept < (uint64_t)dt * 1000 ? slept : 0);
            uint64_t cpu = busy > s.disk_us - s0.disk_us ? busy - (s.disk_us - s0.disk_us) : 0;
            R.mips = (float)(uint32_t)(ins / 1000) / dt;
            R.load = (float)(uint32_t)busy / (dt * 10.0f);
            R.cycles10 = ins ? (uint32_t)(cpu * CPU_MHZ * 10 / ins) : 0;
            aos_hal_log(P3_TAG, "%.2f M instructions/s, %u.%u cycles each, core %.0f%% busy, %.1f pictures/s, disk %u+%u KB "
                        "in %u ms", (double)R.mips, (unsigned)(R.cycles10 / 10), (unsigned)(R.cycles10 % 10),
                        (double)R.load, (double)R.shown * 1000.0 / dt, (unsigned)((s.disk_rd - s0.disk_rd) >> 10),
                        (unsigned)((s.disk_wr - s0.disk_wr) >> 10), (unsigned)((s.disk_us - s0.disk_us) / 1000));
            /* where the time goes, a second's worth of it, in ms */
            aos_hal_log(P3_TAG, "each second: %u turns, %u sleeps, woken %u times | CPU %.1f ms, devices %.1f, sound %.2f, "
                        "the rest %.1f | timer: %u due, %u given, %u lost | %u looks at the picture, %u with nothing new",
                        (unsigned)((s.steps - s0.steps) * 1000 / dt), (unsigned)(n_slept * 1000 / dt),
                        (unsigned)((s.wakes - s0.wakes) * 1000 / dt), (double)(uint32_t)(s.cpu_us - s0.cpu_us) / dt,
                        (double)(uint32_t)(s.dev_us - s0.dev_us) / dt, (double)(uint32_t)snd_us / dt,
                        ((double)(uint32_t)busy - (double)(uint32_t)(s.cpu_us - s0.cpu_us) -
                         (double)(uint32_t)(s.dev_us - s0.dev_us) - (double)(uint32_t)snd_us) / dt,
                        (unsigned)((s.irq0_due - s0.irq0_due) * 1000 / dt), (unsigned)((s.irq0_given - s0.irq0_given) * 1000 / dt),
                        (unsigned)((s.irq0_lost - s0.irq0_lost) * 1000 / dt),
                        (unsigned)((s.looks - s0.looks) * 1000 / dt), (unsigned)((s.looks_kept - s0.looks_kept) * 1000 / dt));
            R.shown = 0;
            s0 = s;
            stats_ms = now;
            slept = snd_us = n_slept = 0;
        }
    }
    p3c_flush();
    if (spk) aos_hal_spk_close();
    if (p3c_was_shut()) {
        aos_hal_log(P3_TAG, "it switched itself off");
        R.state = P3_RUN_OFF;
    } else if (p3c_error()[0]) {
        snprintf(R.err, sizeof R.err, "%s\n%s", _("La PC se colgó:"), p3c_error());
        R.state = P3_RUN_ERROR;
    }
    /* the PC keeps its memory: LVGL's thread may be drawing it. p3_run_stop()
     * switches it off */
}

/* ---------------------------------------------------------------------------
 * From the screen
 * ------------------------------------------------------------------------ */

bool p3_run_start(const p3_cfg_t *c)
{
    p3_run_stop();
    p3_ram_reserve(c->mem_mb);          /* another size than the one there was */
    R.cfg = *c;
    R.err[0] = 0;
    R.paused = R.reset_req = false;
    R.kq_head = R.kq_tail = 0;
    R.mdx = R.mdy = R.mdz = 0;
    R.mbtn = 0;
    R.insert_req = 0;
    R.volume = c->volume;
    R.mips = R.load = 0;
    R.cycles10 = 0;
    R.unsaved = false;
    R.shown = 0;
    R.state = P3_RUN_STARTING;
    if (!aos_hal_worker_start_on("pc386", worker, NULL, STACK_BYTES, 0, 3)) {
        R.state = P3_RUN_ERROR;
        return fail(_("Otra app está usando el procesador"));
    }
    return true;
}

void p3_run_stop(void)
{
    R.paused = false;
    aos_hal_worker_stop();
    if (R.on) p3c_off();
    R.on = false;
    if (R.make == 1) make_disk();
    R.state = P3_RUN_IDLE;
}

p3_run_state_t p3_run_state(void) { return R.state; }
const char *p3_run_error(void) { return R.err; }
void p3_run_pause(bool paused) { R.paused = paused; }
void p3_run_reset(void) { R.reset_req = true; }
void p3_run_config(const p3_cfg_t *c) { R.volume = c->volume; }

void p3_run_key(uint16_t sc, bool down)
{
    uint32_t h = R.kq_head;
    if (h - R.kq_tail >= KEYQ || sc >= 0xE100) return;
    uint16_t e = (uint16_t)((sc & 0xFF) | (sc >= 0xE000 ? 0x4000 : 0) | (down ? 0 : 0x8000));
    R.keyq[h % KEYQ] = e;
    __atomic_store_n(&R.kq_head, h + 1, __ATOMIC_RELEASE);
}

void p3_run_mouse(int dx, int dy, int dz, uint8_t buttons)
{
    __atomic_add_fetch(&R.mdx, dx, __ATOMIC_ACQ_REL);
    __atomic_add_fetch(&R.mdy, dy, __ATOMIC_ACQ_REL);
    __atomic_add_fetch(&R.mdz, dz, __ATOMIC_ACQ_REL);
    if (buttons != 0xFF) R.mbtn = buttons;
}

void p3_run_insert(int drive, const char *name)
{
    if (R.state != P3_RUN_RUNNING || R.insert_req) return;
    snprintf(R.insert_name, sizeof R.insert_name, "%s", name ? name : "");
    __atomic_store_n(&R.insert_req, drive + 1, __ATOMIC_RELEASE);
}

void p3_run_make(const char *name, uint32_t kb)
{
    if (R.make == 1) return;
    snprintf(R.make_name, sizeof R.make_name, "%s", name);
    R.make_kb = kb;
    __atomic_store_n(&R.make, 1, __ATOMIC_RELEASE);
    if (R.state != P3_RUN_RUNNING) make_disk();
}

int p3_run_made(const char **err)
{
    int r = __atomic_load_n(&R.make, __ATOMIC_ACQUIRE);
    if (r >= 2) R.make = 0;
    *err = R.make_err;
    return r;
}

void p3_run_status(p3_status_t *st)
{
    st->mips = R.mips;
    st->load = R.load;
    st->cycles10 = R.cycles10;
    st->ram_kb = R.ram_kb;
    st->disk = R.disk_ms && (uint32_t)aos_hal_uptime_ms() - R.disk_ms < 300;
    st->unsaved = R.unsaved;
}

static bool drawable(void) { return R.on && (R.state == P3_RUN_RUNNING || R.state == P3_RUN_OFF || R.state == P3_RUN_ERROR); }

void p3_run_picture_size(int *w, int *h)
{
    if (drawable()) p3c_draw_size(w, h);
}

bool p3_run_picture(uint16_t *fb, int w, int h, bool whole)
{
    if (!drawable()) return false;
    bool d = p3c_draw(fb, w, h, whole);
    if (d) R.shown++;
    return d || whole;
}
