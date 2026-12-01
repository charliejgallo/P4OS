/*
 * CORSARIO - the sound (see pr_snd.h)
 */
#include "pr_snd.h"

#include "aos_hal.h"

#include <math.h>
#include <string.h>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

#define RATE    16000
#define QUEUE_MS 50             /* what the system's thread keeps queued */
#define VOICES  12
#define CUES    16              /* the cues asked for, waiting for fill() */

enum { K_TONE = 0, K_NOISE, K_BOOM };

typedef struct {
    bool  on;
    int   kind;
    float f0, f1;
    float amp, ph, lp, lp2;
    int   t, dur, delay;
} voice_t;

/* Two threads. LVGL's (prx_cue, prx_set, prx_enable) only writes the
 * continuous values (single words, read whole by the other) and pushes cues
 * into a ring it alone advances the head of; the system's sound thread
 * (fill, aos_hal_snd_open) owns the voices and everything else, advances
 * the ring's tail and starts the cues there. No lock is shared. */
static bool    s_open;
static volatile bool  s_on = true;
static volatile float s_in_speed, s_in_wind, s_in_flap, s_in_heel, s_in_sail;
static uint8_t s_cue[CUES];
static uint32_t s_cue_head, s_cue_tail;
static voice_t s_v[VOICES];
static float   s_speed, s_wind, s_flap, s_heel, s_sail;
static float   s_sea_lp, s_sea_lp2, s_sea_a, s_sea_k, s_swell;
static float   s_wind_lp, s_wind_lp2, s_wind_a;
static float   s_flap_ph, s_flap_lp, s_flap_a;
static float   s_creak_t, s_creak_ph, s_creak_f, s_creak_a, s_creak_lp;
static uint32_t s_rng = 0x2545F491u;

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

void prx_enable(bool on)
{
    s_on = on;
}

static void fill(int16_t *out, int n, void *arg);

void prx_open(void)
{
    if (s_open) return;
    /* the thread does not run yet: the voices and the ring are ours */
    memset(s_v, 0, sizeof s_v);
    s_cue_tail = __atomic_load_n(&s_cue_head, __ATOMIC_ACQUIRE);
    s_open = aos_hal_snd_open(RATE, QUEUE_MS, fill, NULL);
}

void prx_close(void)
{
    if (!s_open) return;
    aos_hal_snd_close();
    s_open = false;
}

void prx_set(float speed, float wind, float flap, float heel, bool sailing)
{
    s_in_speed = speed;
    s_in_wind = wind;
    s_in_flap = flap;
    s_in_heel = heel;
    s_in_sail = sailing ? 1.0f : 0.0f;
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

void prx_cue(int id)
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
    case PX_FIRE:
        /* a rolling broadside: four booms */
        for (int i = 0; i < 4; i++) {
            voice(K_BOOM, 2600, 180, 0.55f, 700, i * 70);
            voice(K_TONE, 70, 32, 0.32f, 420, i * 70);
        }
        break;
    case PX_FAR_FIRE:
        for (int i = 0; i < 3; i++) voice(K_BOOM, 900, 120, 0.3f, 800, i * 90 + 60);
        break;
    case PX_SPLASH: voice(K_NOISE, 3000, 600, 0.22f, 380, 0); break;
    case PX_HIT:
        voice(K_NOISE, 4200, 900, 0.35f, 220, 0);
        voice(K_TONE, 180, 90, 0.2f, 160, 0);
        break;
    case PX_HURT:
        voice(K_BOOM, 3000, 300, 0.5f, 400, 0);
        voice(K_TONE, 120, 60, 0.3f, 300, 0);
        break;
    case PX_SUNK:
        voice(K_BOOM, 1200, 80, 0.5f, 1400, 0);
        voice(K_TONE, 220, 110, 0.15f, 900, 200);
        break;
    case PX_BUOY:
        voice(K_TONE, 988, 988, 0.2f, 140, 0);
        voice(K_TONE, 1480, 1480, 0.18f, 260, 80);
        break;
    case PX_LOAD:
        voice(K_TONE, 660, 660, 0.2f, 110, 0);
        voice(K_TONE, 880, 880, 0.2f, 110, 90);
        voice(K_TONE, 1320, 1320, 0.2f, 220, 180);
        break;
    case PX_DELIVER:
    case PX_FINISH:
        voice(K_TONE, 784, 784, 0.2f, 160, 0);
        voice(K_TONE, 988, 988, 0.2f, 160, 150);
        voice(K_TONE, 1175, 1175, 0.2f, 160, 300);
        voice(K_TONE, 1568, 1568, 0.22f, 520, 450);
        break;
    case PX_COUNT: voice(K_TONE, 880, 880, 0.22f, 140, 0); break;
    case PX_GO: voice(K_TONE, 1320, 1320, 0.26f, 380, 0); break;
    case PX_LOST:
        voice(K_TONE, 660, 600, 0.2f, 250, 0);
        voice(K_TONE, 520, 440, 0.2f, 450, 220);
        break;
    case PX_CLICK: voice(K_TONE, 1800, 1800, 0.12f, 25, 0); break;
    case PX_THUNDER:
        voice(K_BOOM, 500, 60, 0.6f, 2600, 700);
        voice(K_BOOM, 1400, 200, 0.3f, 600, 650);
        break;
    case PX_BELL:
        voice(K_TONE, 1046, 1040, 0.22f, 1400, 0);
        voice(K_TONE, 2093, 2090, 0.08f, 900, 0);
        voice(K_TONE, 1046, 1040, 0.2f, 1400, 450);
        break;
    case PX_AGROUND:
        voice(K_BOOM, 700, 90, 0.5f, 900, 0);
        voice(K_NOISE, 1500, 300, 0.25f, 700, 0);
        break;
    case PX_SPOTTED:
        voice(K_TONE, 740, 740, 0.18f, 120, 0);
        voice(K_TONE, 740, 740, 0.18f, 120, 180);
        voice(K_TONE, 554, 554, 0.2f, 300, 360);
        break;
    default: break;
    }
}

static void render(int16_t *out, int n)
{
    float sp = s_speed < 0 ? -s_speed : s_speed;
    float want_sea = s_sail * (0.05f + minf(1.0f, sp / 10.0f) * 0.26f);
    float want_k = 0.03f + minf(0.22f, sp * 0.018f);
    float want_wind = s_sail * minf(1.0f, s_wind / 14.0f) * 0.22f;
    float wind_k = 0.015f + minf(0.12f, s_wind * 0.006f);
    float want_flap = s_sail * s_flap * 0.35f;
    for (int i = 0; i < n; i++) {
        s_sea_a += (want_sea - s_sea_a) * 0.0005f;
        s_sea_k += (want_k - s_sea_k) * 0.0005f;
        s_wind_a += (want_wind - s_wind_a) * 0.0004f;
        s_flap_a += (want_flap - s_flap_a) * 0.001f;
        /* the sea: noise, filtered, swelling slowly */
        s_swell += 0.75f / RATE;
        if (s_swell > 6.2831853f) s_swell -= 6.2831853f;
        float sw = 0.65f + 0.35f * sinf(s_swell) * sinf(s_swell * 0.37f + 1.0f);
        float nz = noise();
        s_sea_lp += (nz - s_sea_lp) * s_sea_k;
        s_sea_lp2 += (s_sea_lp - s_sea_lp2) * s_sea_k;
        float x = (s_sea_lp - s_sea_lp2 * 0.5f) * s_sea_a * sw * 3.0f;
        /* the wind in the rigging: a softer, higher hiss with gusts */
        float nw = noise();
        s_wind_lp += (nw - s_wind_lp) * wind_k;
        s_wind_lp2 += (s_wind_lp - s_wind_lp2) * wind_k * 0.5f;
        x += (s_wind_lp - s_wind_lp2) * s_wind_a * 2.6f * (0.7f + 0.3f * sinf(s_swell * 3.1f));
        /* the sails flapping: bursts of low noise at ~7 Hz */
        if (s_flap_a > 0.002f) {
            s_flap_ph += 7.0f / RATE;
            if (s_flap_ph >= 1) s_flap_ph -= 1;
            float env = s_flap_ph < 0.25f ? 1.0f - s_flap_ph * 4.0f : 0;
            s_flap_lp += (noise() - s_flap_lp) * 0.06f;
            x += s_flap_lp * env * s_flap_a * 3.0f;
        }
        /* the timbers: now and then a creak, more when she heels */
        s_creak_t -= 1.0f / RATE;
        if (s_creak_t <= 0) {
            float h = s_heel < 0 ? -s_heel : s_heel;
            s_creak_t = 2.5f + (noise() + 1.0f) * 3.0f - h * 8.0f;
            if (s_creak_t < 1.0f) s_creak_t = 1.0f;
            s_creak_f = 90.0f + (noise() + 1.0f) * 60.0f;
            s_creak_a = s_sail * (0.05f + h * 0.4f);
        }
        if (s_creak_a > 0.0005f) {
            s_creak_ph += s_creak_f / RATE;
            if (s_creak_ph >= 1) s_creak_ph -= 1;
            float saw = s_creak_ph * 2.0f - 1.0f;
            s_creak_lp += (saw * (0.6f + 0.4f * noise()) - s_creak_lp) * 0.2f;
            x += s_creak_lp * s_creak_a;
            s_creak_a *= 0.99975f;
            s_creak_f *= 1.00003f;
        }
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
            if (v->kind == K_TONE) {
                v->ph += f / RATE;
                if (v->ph >= 1) v->ph -= 1;
                s = sinf(v->ph * 6.2831853f);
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
    s_wind = s_in_wind;
    s_flap = s_in_flap;
    s_heel = s_in_heel;
    s_sail = s_in_sail;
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
