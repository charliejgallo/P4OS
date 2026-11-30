/*
 * RUEDAS - the sound (see rd_snd.h)
 *
 * The small machine of Parejas and Caños: voices of filtered noise or a
 * sine that glides between two pitches, each with a quick attack and a
 * squared decay, summed in 32 bits and clipped. Every sound is made here.
 *
 * The voices are mixed on a thread of their own, not on the game's frame
 * timer: a frame that takes long (the results coming in, on the board) left
 * the speaker without samples and the win's fanfare came out in pieces.
 * The thread tops the stream up to 60 ms every 8 ms. The game only asks for
 * sounds, through a small queue that one side writes and the other reads,
 * so the voices belong to the thread alone and need no lock.
 */
#include "rd_snd.h"

#include "aos_hal.h"

#include "rd_mem.h"

#include <math.h>
#include <string.h>

#define RATE        16000
#define TARGET      960             /* samples to keep queued: 60 ms */
#define QUEUE       32              /* sounds asked for, not started yet */
#define PERIOD_MS   8
#define VOICES      24

enum { V_OFF = 0, V_NOISE, V_TONE };

typedef struct {
    uint8_t  kind;
    int32_t  t, dur;                /* samples; t < 0 waits */
    int32_t  amp, attack;
    uint32_t phase, step, step_end; /* 16.16 over a 256-entry sine */
    int32_t  lp, lp_k, hp;
    uint8_t  hp_on;
    uint32_t seed;
} voice_t;

/* The voices and the block written each frame live in PSRAM, with the
 * stream: only while it is open. */
static voice_t *s_v;
static bool     s_open, s_on = true, s_tables;
static uint32_t s_rng = 0x9E3779B9u;
static int16_t  s_sin[256];
static int16_t *s_buf;

/* The requests: rd_snd_play() writes at s_qw, the mixer reads at s_qr. */
static struct { uint8_t id; int8_t n; } s_q[QUEUE];
static volatile uint32_t s_qw, s_qr;
static volatile bool     s_clear;       /* drop every voice (sound turned off) */

/* The mixer's thread */
static volatile bool s_thread, s_quit, s_done;
static uint32_t      s_last_ms;
static void          mixer_main(void *arg);

static uint32_t rnd(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return s_rng;
}

static uint32_t hz_step(int hz)
{
    return (uint32_t)hz * 1049u;        /* 2^24 / 16000 */
}

static voice_t *voice_get(void)
{
    for (int i = 0; i < VOICES; i++) {
        if (s_v[i].kind == V_OFF) return &s_v[i];
    }
    int best = 0, left = 0x7FFFFFFF;
    for (int i = 0; i < VOICES; i++) {
        int l = s_v[i].dur - s_v[i].t;
        if (l < left) {
            left = l;
            best = i;
        }
    }
    return &s_v[best];
}

static void noise(int ms, int amp, int attack_ms, int lp_k, bool hp, int delay_ms)
{
    voice_t *v = voice_get();
    memset(v, 0, sizeof(*v));
    v->kind = V_NOISE;
    v->dur = ms * RATE / 1000;
    v->amp = amp;
    v->attack = attack_ms * RATE / 1000;
    v->lp_k = lp_k;
    v->hp_on = hp;
    v->seed = rnd() | 1;
    v->t = -(delay_ms * RATE / 1000);
}

static void tone(int hz, int hz_end, int ms, int amp, int attack_ms, int delay_ms)
{
    voice_t *v = voice_get();
    memset(v, 0, sizeof(*v));
    v->kind = V_TONE;
    v->dur = ms * RATE / 1000;
    v->amp = amp;
    v->attack = attack_ms * RATE / 1000;
    v->step = hz_step(hz);
    v->step_end = hz_step(hz_end);
    v->t = -(delay_ms * RATE / 1000);
}

static inline int32_t env(const voice_t *v)
{
    if (v->t < v->attack) return v->amp * v->t / (v->attack ? v->attack : 1);
    int32_t left = v->dur - v->t, span = v->dur - v->attack;
    if (span <= 0) return 0;
    int32_t f = (left << 10) / span;
    return ((v->amp * f) >> 10) * f >> 10;
}

static int32_t voice_sample(voice_t *v)
{
    int32_t e = env(v), s = 0;
    if (v->kind == V_NOISE) {
        v->seed ^= v->seed << 13;
        v->seed ^= v->seed >> 17;
        v->seed ^= v->seed << 5;
        int32_t n = (int32_t)(v->seed & 0xFFFF) - 32768;
        v->lp += ((n - v->lp) * v->lp_k) >> 8;
        s = v->lp;
        if (v->hp_on) {
            int32_t hp = s - v->hp;
            v->hp += (s - v->hp) >> 4;
            s = hp;
        }
    } else {
        int32_t k = v->dur ? (v->t << 8) / v->dur : 0;
        uint32_t st = v->step + (uint32_t)((((int32_t)v->step_end - (int32_t)v->step) >> 8) * k);
        v->phase += st;
        s = s_sin[(v->phase >> 16) & 255];
    }
    v->t++;
    if (v->t >= v->dur) v->kind = V_OFF;
    return (s * e) >> 15;
}

void rd_snd_open(void)
{
    if (s_open) return;
    if (s_thread) {
        /* a mixer that did not stop last time still has the buffers */
        aos_hal_log("ruedas", "the old mixer is still running: beeps");
        return;
    }
    if (!s_tables) {
        for (int i = 0; i < 256; i++) {
            s_sin[i] = (int16_t)(sinf((float)i * (6.2831853f / 256.0f)) * 32767.0f);
        }
        s_tables = true;
    }
    if (!s_v) s_v = PS_MALLOC(sizeof(voice_t) * VOICES);
    if (!s_buf) s_buf = PS_MALLOC(sizeof(int16_t) * TARGET);
    if (!s_v || !s_buf) {
        aos_hal_log("ruedas", "no memory for the sound: beeps");
        return;
    }
    memset(s_v, 0, sizeof(voice_t) * VOICES);
    s_qr = s_qw = 0;
    s_clear = false;
    s_open = aos_hal_spk_open(RATE);
    if (!s_open) {
        aos_hal_log("ruedas", "no speaker stream: beeps");
        return;
    }
    s_last_ms = (uint32_t)aos_hal_uptime_ms();
    s_quit = false;
    s_done = false;
    /* above LVGL (4), level with the player: it sleeps between blocks */
    s_thread = aos_hal_thread_start("rd_snd", mixer_main, NULL, 4096, 5);
    if (!s_thread) aos_hal_log("ruedas", "no mixer thread: mixing in the frame timer");
}

void rd_snd_close(void)
{
    if (s_thread) {
        s_quit = true;
        for (int i = 0; i < 200 && !s_done; i++) aos_hal_sleep_ms(5);
        if (!s_done) {
            /* it still has the buffers and the stream: leave them */
            aos_hal_log("ruedas", "the mixer did not stop");
            s_open = false;
            return;
        }
        s_thread = false;
    }
    if (s_open) aos_hal_spk_close();
    s_open = false;
    PS_FREE(s_v);
    PS_FREE(s_buf);
    s_v = NULL;
    s_buf = NULL;
}

void rd_snd_enable(bool on)
{
    s_on = on;
    if (!on) s_clear = true;
}

bool rd_snd_enabled(void)
{
    return s_on;
}

/* C major pentatonic, two octaves */
static const int PENTA[10] = { 523, 587, 659, 784, 880, 1047, 1175, 1319, 1568, 1760 };

/* A struck wooden bar: the fundamental and its fourth harmonic, short. */
static void marimba(int hz, int ms, int amp, int delay)
{
    tone(hz, hz, ms, amp, 2, delay);
    tone(hz * 4, hz * 4, ms / 4, amp / 4, 1, delay);
    noise(8, amp / 3, 0, 160, true, delay);
}

static void start_sound(int id, int n);

void rd_snd_play(rd_snd_t id, int n)
{
    if (!s_on) return;
    if (s_open) {
        uint32_t w = s_qw;
        if (w - s_qr >= QUEUE) return;          /* full: this one is dropped */
        s_q[w % QUEUE].id = (uint8_t)id;
        s_q[w % QUEUE].n  = (int8_t)n;
        __sync_synchronize();
        s_qw = w + 1;
        return;
    }
    switch (id) {
    case RD_SND_TICK:   aos_hal_beep(1600, 5); break;
    case RD_SND_SEAT:   aos_hal_beep(700, 14); break;
    case RD_SND_PEARL:  aos_hal_beep(2637, 60); break;
    case RD_SND_WIN:    aos_hal_beep(1047, 300); break;
    case RD_SND_STAR:   aos_hal_beep(PENTA[5 + (n % 5)], 60); break;
    case RD_SND_LOCKED: aos_hal_beep(300, 40); break;
    default: break;
    }
}

/* On the mixer's side: the voices of one sound. */
static void start_sound(int id, int n)
{
    switch (id) {
    case RD_SND_TICK:
        /* a bead passing a socket: a dry little knock */
        noise(9, 3600, 0, 150, true, 0);
        tone(2300 + (int)(rnd() % 300), 1800, 12, 1300, 1, 0);
        break;
    case RD_SND_SEAT:
        /* the wheel settles: a wooden clack and the beads dropping in */
        noise(22, 7200, 0, 120, true, 0);
        tone(620, 430, 55, 4200, 1, 0);
        noise(10, 3000, 0, 200, true, 30);
        break;
    case RD_SND_LIFT:
        noise(45, 2600, 18, 60, true, 0);
        tone(500, 700, 40, 900, 8, 0);
        break;
    case RD_SND_UNDO:
        noise(70, 3000, 25, 70, true, 0);
        tone(900, 560, 90, 1800, 6, 0);
        break;
    case RD_SND_PEARL: {
        /* glass on brass: two high partials, the second a hair late */
        int k = n % 4;
        tone(2637 + 120 * k, 2637 + 120 * k, 180, 3600, 1, 0);
        tone(3951 + 160 * k, 3951 + 160 * k, 140, 2000, 1, 12);
        tone(5274, 5274, 70, 900, 1, 12);
        break;
    }
    case RD_SND_TAP:
        noise(10, 3500, 0, 200, true, 0);
        tone(1400, 1400, 20, 1800, 1, 0);
        break;
    case RD_SND_LOCKED:
        tone(220, 196, 140, 4200, 4, 0);
        noise(30, 2000, 0, 80, false, 0);
        break;
    case RD_SND_ROLL:
        /* the beads rolling into place: a run of knocks speeding up */
        for (int i = 0; i < 9; i++) {
            int at = (int)(i * 55 - i * i * 2);
            noise(8, 2400 + i * 200, 0, 150, true, at);
            tone(1900 + i * 60, 1700, 10, 900, 1, at);
        }
        break;
    case RD_SND_SPIN:
        /* a wheel turning a whole round in the celebration */
        for (int i = 0; i < 8; i++) {
            noise(7, 2600, 0, 160, true, i * 48);
        }
        tone(PENTA[(n * 2) % 10], PENTA[(n * 2) % 10], 160, 3600, 3, 300);
        break;
    case RD_SND_STAR:
        marimba(PENTA[5 + (n % 5)], 380, 6200, 0);
        tone(PENTA[5 + (n % 5)] * 2, PENTA[5 + (n % 5)] * 2, 300, 1600, 2, 20);
        noise(40, 1600, 0, 230, true, 0);
        break;
    case RD_SND_WIN: {
        static const int NOTES[] = { 523, 659, 784, 1047, 1319, 1047, 1568 };
        static const int AT[] = { 0, 90, 180, 270, 380, 470, 560 };
        for (int i = 0; i < 7; i++) {
            marimba(NOTES[i], i == 6 ? 700 : 260, 5600, AT[i]);
        }
        tone(262, 262, 800, 2600, 10, 560);
        tone(392, 392, 800, 1800, 10, 560);
        break;
    }
    default:
        break;
    }
}

/* Starts what was asked for and tops the stream up. On the mixer's thread,
 * or from rd_snd_pump() when there is none. */
static void fill(void)
{
    if (s_clear) {
        s_clear = false;
        memset(s_v, 0, sizeof(voice_t) * VOICES);
        s_qr = s_qw;
    }
    while (s_qr != s_qw) {
        __sync_synchronize();
        uint32_t r = s_qr;
        start_sound(s_q[r % QUEUE].id, s_q[r % QUEUE].n);
        s_qr = r + 1;
    }
    /* what the stream lacks, and never more than the time gone by allows
     * (with some lead): the simulator's stream always says it is empty */
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    int cap = (int)(now - s_last_ms) * (RATE / 1000) + RATE / 50;
    s_last_ms = now;
    int need = TARGET - aos_hal_spk_queued();
    if (need > cap) need = cap;
    if (need <= 0) return;
    if (need > TARGET) need = TARGET;
    for (int i = 0; i < need; i++) {
        int32_t mix = 0;
        for (int k = 0; k < VOICES; k++) {
            voice_t *v = &s_v[k];
            if (v->kind == V_OFF) continue;
            if (v->t < 0) {
                v->t++;
                continue;
            }
            mix += voice_sample(v);
        }
        if (mix > 32767) mix = 32767;
        if (mix < -32767) mix = -32767;
        s_buf[i] = (int16_t)mix;
    }
    aos_hal_spk_write(s_buf, need);
}

static void mixer_main(void *arg)
{
    (void)arg;
    while (!s_quit) {
        fill();
        aos_hal_sleep_ms(PERIOD_MS);
    }
    s_done = true;
}

void rd_snd_pump(void)
{
    if (s_open && !s_thread) fill();
}
