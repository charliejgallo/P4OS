/*
 * EXPLORADOR - the sound (see rv_snd.h)
 */
#include "rv_snd.h"

#include "aos_hal.h"

#include <math.h>
#include <string.h>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

#define RATE     16000
#define QUEUE_MS 50             /* what the system's thread keeps queued */
#define VOICES   14
#define CUES     24             /* the cues asked for, waiting for fill() */

enum { K_TONE = 0, K_NOISE, K_BOOM, K_SQUARE };

typedef struct {
    bool  on;
    int   kind;
    float f0, f1;
    float amp, ph, lp, lp2;
    int   t, dur, delay;
} voice_t;

/* Two threads, as Corsario's. LVGL's (rvx_cue, rvx_set, rvx_enable) only
 * writes the continuous values (single words, read whole by the other)
 * and pushes cues into a ring it alone advances the head of; the system's
 * sound thread (fill) owns the voices and everything else, advances the
 * ring's tail and starts the cues there. No lock is shared. */
static bool    s_open;
static volatile bool  s_on = true;
static volatile float s_in_speed, s_in_thr, s_in_air, s_in_wind, s_in_drive;
static uint8_t s_cue[CUES];
static uint32_t s_cue_head, s_cue_tail;
static voice_t s_v[VOICES];
static float   s_speed, s_thr, s_air, s_wind, s_drive;
static float   s_eng_ph, s_eng_ph2, s_eng_a, s_eng_f, s_eng_lp;
static float   s_tyre_lp, s_tyre_lp2, s_tyre_a;
static float   s_wind_lp, s_wind_lp2, s_wind_a, s_wind_ph;
static uint32_t s_rng = 0x2545F491u;
static float   s_sin[256];
static bool    s_sin_ok;

static inline float minf(float a, float b)
{
    return a < b ? a : b;
}

static inline float noise(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return (float)(int32_t)s_rng * (1.0f / 2147483648.0f);
}

/* a sine from a table, the phase in turns */
static inline float tsin(float ph)
{
    int i = (int)(ph * 256.0f) & 255;
    return s_sin[i];
}

void rvx_enable(bool on)
{
    s_on = on;
}

static void fill(int16_t *out, int n, void *arg);

void rvx_open(void)
{
    if (s_open) return;
    if (!s_sin_ok) {
        for (int i = 0; i < 256; i++) s_sin[i] = sinf((float)i * (6.2831853f / 256.0f));
        s_sin_ok = true;
    }
    /* the thread does not run yet: the voices and the ring are ours */
    memset(s_v, 0, sizeof s_v);
    s_cue_tail = __atomic_load_n(&s_cue_head, __ATOMIC_ACQUIRE);
    s_open = aos_hal_snd_open(RATE, QUEUE_MS, fill, NULL);
}

void rvx_close(void)
{
    if (!s_open) return;
    aos_hal_snd_close();
    s_open = false;
}

void rvx_set(float speed, float throttle, bool air, float wind, bool driving)
{
    s_in_speed = speed;
    s_in_thr = throttle;
    s_in_air = air ? 1.0f : 0.0f;
    s_in_wind = wind;
    s_in_drive = driving ? 1.0f : 0.0f;
}

static void voice(int kind, float f0, float f1, float amp, int ms, int delay_ms)
{
    int k = 0;
    for (int i = 0; i < VOICES; i++)
        if (!s_v[i].on) {
            k = i;
            break;
        }
    voice_t *v = &s_v[k];
    memset(v, 0, sizeof *v);
    v->on = true;
    v->kind = kind;
    v->f0 = f0;
    v->f1 = f1;
    v->amp = amp;
    v->dur = ms * RATE / 1000;
    v->delay = delay_ms * RATE / 1000;
}

void rvx_cue(int id)
{
    if (!s_on || !s_open) return;
    uint32_t h = __atomic_load_n(&s_cue_head, __ATOMIC_RELAXED);
    if (h - __atomic_load_n(&s_cue_tail, __ATOMIC_ACQUIRE) >= CUES) return;   /* full: dropped */
    s_cue[h % CUES] = (uint8_t)id;
    __atomic_store_n(&s_cue_head, h + 1, __ATOMIC_RELEASE);
}

/* the sound thread's: a cue's voices */
static void start_cue(int id)
{
    switch (id) {
    case RX_FIRE: voice(K_SQUARE, 1900, 500, 0.09f, 90, 0); break;
    case RX_ZAP: voice(K_TONE, 1400, 300, 0.07f, 180, 0); break;
    case RX_HIT:
        voice(K_NOISE, 4200, 1200, 0.18f, 90, 0);
        voice(K_TONE, 700, 400, 0.08f, 80, 0);
        break;
    case RX_HURT:
        voice(K_BOOM, 3000, 400, 0.4f, 260, 0);
        voice(K_SQUARE, 220, 110, 0.08f, 200, 0);
        break;
    case RX_BLAST:
        voice(K_BOOM, 2600, 120, 0.5f, 650, 0);
        voice(K_TONE, 90, 40, 0.25f, 400, 0);
        break;
    case RX_BIG_BLAST:
        voice(K_BOOM, 1800, 60, 0.7f, 1600, 0);
        voice(K_BOOM, 3200, 300, 0.4f, 600, 120);
        voice(K_TONE, 70, 30, 0.35f, 1200, 0);
        break;
    case RX_ROCKET: voice(K_NOISE, 1200, 3500, 0.18f, 500, 0); break;
    case RX_SHIELD:
        voice(K_TONE, 1600, 2200, 0.1f, 150, 0);
        voice(K_TONE, 2400, 3000, 0.06f, 150, 30);
        break;
    case RX_PICK:
        voice(K_TONE, 1318, 1318, 0.16f, 90, 0);
        voice(K_TONE, 1976, 1976, 0.16f, 200, 80);
        break;
    case RX_POINT:
        voice(K_TONE, 988, 988, 0.2f, 140, 0);
        voice(K_TONE, 1480, 1480, 0.18f, 260, 80);
        break;
    case RX_RESCUE:
        voice(K_TONE, 660, 660, 0.2f, 110, 0);
        voice(K_TONE, 880, 880, 0.2f, 110, 90);
        voice(K_TONE, 1320, 1320, 0.2f, 220, 180);
        break;
    case RX_REPAIR:
        voice(K_TONE, 520, 1040, 0.16f, 300, 0);
        voice(K_TONE, 780, 1560, 0.1f, 300, 60);
        break;
    case RX_BUY:
        voice(K_TONE, 1046, 1046, 0.18f, 90, 0);
        voice(K_TONE, 1568, 1568, 0.18f, 160, 70);
        break;
    case RX_COUNT: voice(K_TONE, 880, 880, 0.22f, 140, 0); break;
    case RX_GO: voice(K_TONE, 1320, 1320, 0.26f, 380, 0); break;
    case RX_WIN:
        voice(K_TONE, 784, 784, 0.2f, 160, 0);
        voice(K_TONE, 988, 988, 0.2f, 160, 150);
        voice(K_TONE, 1175, 1175, 0.2f, 160, 300);
        voice(K_TONE, 1568, 1568, 0.22f, 520, 450);
        break;
    case RX_LOST:
        voice(K_TONE, 660, 600, 0.2f, 250, 0);
        voice(K_TONE, 520, 440, 0.2f, 450, 220);
        break;
    case RX_WAVE:
        for (int i = 0; i < 3; i++) voice(K_SQUARE, 700, 900, 0.07f, 180, i * 260);
        break;
    case RX_BOSS:
        voice(K_BOOM, 400, 60, 0.6f, 1800, 0);
        voice(K_SQUARE, 90, 55, 0.12f, 1400, 0);
        break;
    case RX_LAND:
        voice(K_BOOM, 900, 90, 0.35f, 300, 0);
        break;
    case RX_CLICK: voice(K_TONE, 1800, 1800, 0.12f, 25, 0); break;
    case RX_BASE:
        voice(K_TONE, 1046, 1040, 0.2f, 900, 0);
        voice(K_TONE, 1568, 1560, 0.12f, 900, 250);
        break;
    case RX_HOT:
        voice(K_NOISE, 6000, 2000, 0.12f, 700, 0);
        break;
    default: break;
    }
}

static void render(int16_t *out, int n)
{
    float sp = s_speed < 0 ? -s_speed : s_speed;
    /* the engine: idles at 34 Hz, climbs with the speed and the throttle,
     * a little more in the air (the wheels spin free) */
    float want_f = 34.0f + sp * 3.2f + s_thr * 14.0f + s_air * 22.0f;
    float want_a = s_drive * (0.10f + s_thr * 0.06f + minf(1.0f, sp / 20.0f) * 0.05f);
    float want_tyre = s_drive * (1.0f - s_air) * minf(1.0f, sp / 18.0f) * 0.12f;
    float want_wind = s_drive * (0.03f + s_wind * 0.08f + minf(1.0f, sp / 25.0f) * 0.05f);
    for (int i = 0; i < n; i++) {
        s_eng_f += (want_f - s_eng_f) * 0.0008f;
        s_eng_a += (want_a - s_eng_a) * 0.001f;
        s_tyre_a += (want_tyre - s_tyre_a) * 0.001f;
        s_wind_a += (want_wind - s_wind_a) * 0.0004f;
        /* two detuned pulses through a low-pass: a growl */
        s_eng_ph += s_eng_f / RATE;
        if (s_eng_ph >= 1) s_eng_ph -= 1;
        s_eng_ph2 += s_eng_f * 1.505f / RATE;
        if (s_eng_ph2 >= 1) s_eng_ph2 -= 1;
        float pulse = (s_eng_ph < 0.3f ? 1.0f : -0.42f) + (s_eng_ph2 < 0.25f ? 0.6f : -0.2f);
        s_eng_lp += (pulse - s_eng_lp) * 0.08f;
        float x = s_eng_lp * s_eng_a;
        /* the tyres on the ground: a rumble of filtered noise */
        float nz = noise();
        s_tyre_lp += (nz - s_tyre_lp) * 0.05f;
        s_tyre_lp2 += (s_tyre_lp - s_tyre_lp2) * 0.05f;
        x += s_tyre_lp2 * s_tyre_a * 4.0f;
        /* the wind of the planet, breathing slowly */
        s_wind_ph += 0.23f / RATE;
        if (s_wind_ph >= 1) s_wind_ph -= 1;
        float nw = noise();
        s_wind_lp += (nw - s_wind_lp) * 0.04f;
        s_wind_lp2 += (s_wind_lp - s_wind_lp2) * 0.02f;
        x += (s_wind_lp - s_wind_lp2) * s_wind_a * 2.4f * (0.7f + 0.3f * tsin(s_wind_ph));
        for (int k = 0; k < VOICES; k++) {
            voice_t *v = &s_v[k];
            if (!v->on) continue;
            if (v->delay > 0) {
                v->delay--;
                continue;
            }
            float t = (float)v->t / (float)v->dur;
            float f = v->f0 + (v->f1 - v->f0) * t;
            float env = 1.0f - t;
            env *= env;
            if (v->t < 60) env *= (float)v->t / 60.0f;
            float s;
            if (v->kind == K_TONE || v->kind == K_SQUARE) {
                v->ph += f / RATE;
                if (v->ph >= 1) v->ph -= 1;
                s = v->kind == K_TONE ? tsin(v->ph) : (v->ph < 0.5f ? 1.0f : -1.0f);
            } else {
                /* noise through a falling low-pass; a boom twice */
                float k1 = f / 6000.0f;
                if (k1 > 0.9f) k1 = 0.9f;
                v->lp += (noise() - v->lp) * k1;
                v->lp2 += (v->lp - v->lp2) * k1;
                s = v->kind == K_BOOM ? v->lp2 * 4.0f : v->lp * 2.5f;
            }
            x += s * v->amp * env;
            if (++v->t >= v->dur) v->on = false;
        }
        if (x > 1) x = 1;
        if (x < -1) x = -1;
        out[i] = (int16_t)(x * 26000.0f);
    }
}

/* The system's sound thread asks for n samples */
static void fill(int16_t *out, int n, void *arg)
{
    (void)arg;
    s_speed = s_in_speed;
    s_thr = s_in_thr;
    s_air = s_in_air;
    s_wind = s_in_wind;
    s_drive = s_in_drive;
    uint32_t h = __atomic_load_n(&s_cue_head, __ATOMIC_ACQUIRE);
    while (s_cue_tail != h) {
        start_cue(s_cue[s_cue_tail % CUES]);
        __atomic_store_n(&s_cue_tail, s_cue_tail + 1, __ATOMIC_RELEASE);
    }
    if (!s_on) {
        memset(out, 0, (size_t)n * sizeof *out);
        return;
    }
    render(out, n);
}
