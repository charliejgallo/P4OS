/*
 * GECKO - the sound (see gk_snd.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "gk_snd.h"
#include "gk_world.h"

#include "aos_hal.h"

#include <math.h>
#include <string.h>

#define RATE    16000
#define QUEUE_MS 50             /* what the system keeps queued             */
#define VOICES  20
#define STEPS   64              /* four bars of sixteenths                  */
#define TAU     6.2831853f

/* instruments */
enum { I_TONE = 0, I_SWEEP, I_NOISE, I_MARIMBA, I_PLUCK, I_BELL, I_BASS, I_KICK, I_SNARE, I_HAT, I_TOM };

typedef struct {
    bool  on;
    uint8_t kind, music;
    float f0, f1;               /* a sweep from f0 to f1 over the voice      */
    float amp, env, k;          /* the level, its decay per sample          */
    float ph[3], lp, lp2;
    int   t, dur, delay;
} voice_t;

typedef struct {
    int8_t  mel[STEPS];         /* scale degree, or -1                      */
    int8_t  bass[STEPS];        /* semitones over the root, or -99          */
    uint8_t drum[STEPS];        /* 1 kick, 2 snare or tom, 4 hat            */
} song_t;

static bool     s_open, s_sfx = true, s_music = true;
static void    *s_lock;         /* the voices and the state fill() reads    */
static voice_t  s_v[VOICES];
static uint32_t s_rng = 0x2545F491u;
static bool     s_run, s_music_on;
static float    s_speed;
static int      s_world = -1, s_song_world = -1;
static song_t   s_song;
static int      s_step, s_step_t;
static float    s_wind, s_wind_lp, s_wind_lp2, s_foot_t;
static int      s_coin_chain;
static uint32_t s_coin_ms;

static inline float noise(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return (float)(int32_t)s_rng * (1.0f / 2147483648.0f);
}

static inline uint32_t rnd(uint32_t *s)
{
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return *s = x ? x : 1u;
}

/* each world's scale, root and chords */
typedef struct {
    int8_t  scale[8];
    uint8_t n;
    float   root;               /* the melody's root, Hz                     */
    int8_t  chord[4];           /* the bass, semitones over the root, by bar */
    uint8_t inst;
    uint32_t seed;
} style_t;

static const style_t STYLE[TH_N] = {
    [TH_JUNGLE]  = { { 0, 2, 4, 7, 9 }, 5, 440.0f, { 0, 9, 5, 7 }, I_MARIMBA, 0x51A1u },
    [TH_TEMPLE]  = { { 0, 3, 5, 7, 10 }, 5, 293.7f, { 0, -2, -4, -5 }, I_PLUCK, 0x7E3Bu },
    [TH_DESERT]  = { { 0, 1, 4, 5, 7, 8, 10 }, 7, 329.6f, { 0, 1, 0, -2 }, I_PLUCK, 0xD35Eu },
    [TH_GLACIER] = { { 0, 2, 4, 6, 7, 9, 11 }, 7, 349.2f, { 0, 2, 0, 7 }, I_BELL, 0x61ACu },
};

static float semis(float f, int s)
{
    return f * powf(2.0f, (float)s / 12.0f);
}

static void make_song(int world)
{
    const style_t *st = &STYLE[world];
    uint32_t r = st->seed;
    song_t *sg = &s_song;
    memset(sg, 0, sizeof *sg);
    int deg = st->n;                    /* start an octave up the scale's middle */
    int8_t bar1[16];
    for (int i = 0; i < 16; i++) {
        bool strong = (i & 3) == 0, eighth = (i & 1) == 0;
        uint32_t p = rnd(&r) % 100;
        bool play = strong ? p < 85 : eighth ? p < 55 : p < 18;
        if (!play) {
            bar1[i] = -1;
            continue;
        }
        int stepd = (int)(rnd(&r) % 5) - 2;
        deg += stepd;
        if (deg < 0) deg = 1;
        if (deg > st->n * 2) deg = st->n * 2 - 1;
        bar1[i] = (int8_t)deg;
    }
    for (int b = 0; b < 4; b++) {
        for (int i = 0; i < 16; i++) {
            int k = b * 16 + i;
            int8_t m = bar1[i];
            if (b == 1 && m >= 0) m = (int8_t)(m + (st->chord[1] > 0 ? 1 : -1) + (rnd(&r) % 2));
            if (b == 2 && i >= 8 && m >= 0) m = (int8_t)(m + 2);
            if (b == 3 && i >= 12) m = i == 12 ? (int8_t)st->n : -1;
            if (m > st->n * 2) m = (int8_t)(st->n * 2);
            if (m < -1) m = 0;
            sg->mel[k] = m;
            sg->bass[k] = -99;
            if (i == 0 || i == 8 || (i == 14 && b == 3)) sg->bass[k] = (int8_t)(st->chord[b] + (i == 8 ? 7 : 0));
            uint8_t d = 0;
            if (i == 0 || i == 8 || (world == TH_JUNGLE && i == 10)) d |= 1;
            if (i == 4 || i == 12) d |= 2;
            if ((i & 1) == 0 || (world == TH_DESERT && i == 7)) d |= 4;
            sg->drum[k] = d;
        }
    }
    s_song_world = world;
}

static voice_t *voice(int kind, float f0, float f1, float amp, int ms, int delay_ms, float tau_ms, bool music)
{
    int k = -1;
    for (int i = 0; i < VOICES; i++)
        if (!s_v[i].on) {
            k = i;
            break;
        }
    if (k < 0) {
        /* steal the quietest music voice, or the first */
        float lo = 9;
        for (int i = 0; i < VOICES; i++)
            if (s_v[i].music && s_v[i].env * s_v[i].amp < lo) {
                lo = s_v[i].env * s_v[i].amp;
                k = i;
            }
        if (k < 0) k = 0;
    }
    voice_t *v = &s_v[k];
    memset(v, 0, sizeof *v);
    v->on = true;
    v->kind = (uint8_t)kind;
    v->music = music;
    v->f0 = f0;
    v->f1 = f1;
    v->amp = amp;
    v->env = 1.0f;
    v->k = tau_ms > 0 ? expf(-1000.0f / (tau_ms * RATE)) : 1.0f;
    v->dur = ms * RATE / 1000;
    v->delay = delay_ms * RATE / 1000;
    return v;
}

static inline void lock(void)
{
    if (s_lock) aos_hal_mutex_lock(s_lock);
}

static inline void unlock(void)
{
    if (s_lock) aos_hal_mutex_unlock(s_lock);
}

void gks_enable(bool sfx, bool music)
{
    lock();
    s_sfx = sfx;
    s_music = music;
    unlock();
}

static void render(int16_t *out, int n);

/* the system's sound thread asks for n samples (firmware 0.37): it keeps
 * QUEUE_MS queued whatever the frames do, so a slow frame no longer leaves
 * the speaker dry */
#ifdef AOS_SIM_BUILTIN
#include <stdio.h>
#include <stdlib.h>
/* development: GK_SNDTAP=<file> keeps what the system pulled, raw 16 kHz
 * mono 16-bit, to look at without listening */
static FILE *s_tap;
#endif

static void fill(int16_t *out, int n, void *arg)
{
    (void)arg;
    lock();
    render(out, n);
    unlock();
#ifdef AOS_SIM_BUILTIN
    if (!s_tap && getenv("GK_SNDTAP")) s_tap = fopen(getenv("GK_SNDTAP"), "wb");
    if (s_tap) fwrite(out, 2, (size_t)n, s_tap);
#endif
}

void gks_open(void)
{
    if (s_open) return;
    if (!s_lock) s_lock = aos_hal_mutex_create();
    lock();
    memset(s_v, 0, sizeof s_v);
    unlock();
    s_open = aos_hal_snd_open(RATE, QUEUE_MS, fill, NULL);
    if (!s_open) aos_hal_log("gecko", "no sound stream");
}

void gks_close(void)
{
    if (!s_open) return;
    aos_hal_snd_close();            /* never with the lock taken */
    s_open = false;
    lock();
    memset(s_v, 0, sizeof s_v);
    unlock();
}

void gks_set(bool running, float speed, int world, bool music_on)
{
    lock();
    s_run = running;
    s_speed = speed;
    s_music_on = music_on;
    if (world >= 0 && world < TH_N) s_world = world;
    unlock();
}

static void cue(int id);

void gks_cue(int id)
{
    lock();
    cue(id);
    unlock();
}

static void cue(int id)
{
    if (!s_sfx) return;
    uint32_t now = aos_hal_uptime_ms();
    switch (id) {
    case GX_COIN: {
        /* coins in a row climb a scale */
        s_coin_chain = (now - s_coin_ms < 700) ? (s_coin_chain + 1) % 8 : 0;
        s_coin_ms = now;
        static const int8_t up[8] = { 0, 2, 4, 5, 7, 9, 11, 12 };
        float f = semis(1318.5f, up[s_coin_chain]);
        voice(I_TONE, f, f, 0.16f, 90, 0, 0, false);
        voice(I_TONE, f * 1.5f, f * 1.5f, 0.14f, 200, 55, 90, false);
        break;
    }
    case GX_JUMP: voice(I_SWEEP, 260, 760, 0.20f, 170, 0, 0, false); break;
    case GX_SLIDE: voice(I_NOISE, 2600, 500, 0.18f, 330, 0, 0, false); break;
    case GX_LANE: voice(I_NOISE, 3200, 1600, 0.08f, 90, 0, 0, false); break;
    case GX_TURN:
        voice(I_NOISE, 1800, 4200, 0.12f, 200, 0, 0, false);
        voice(I_TONE, 660, 880, 0.10f, 120, 0, 0, false);
        break;
    case GX_CRASH:
        voice(I_KICK, 160, 40, 0.6f, 420, 0, 0, false);
        voice(I_NOISE, 3500, 300, 0.32f, 500, 0, 0, false);
        voice(I_TONE, 330, 165, 0.12f, 500, 120, 0, false);
        break;
    case GX_FALL:
        voice(I_SWEEP, 1400, 180, 0.18f, 1100, 0, 0, false);
        voice(I_NOISE, 900, 200, 0.10f, 1100, 0, 0, false);
        break;
    case GX_RECORD:
    case GX_WORLD: {
        static const int8_t arp[4] = { 0, 4, 7, 12 };
        float root = id == GX_RECORD ? 784.0f : 523.3f;
        for (int i = 0; i < 4; i++) voice(I_BELL, semis(root, arp[i]), 0, 0.14f, 700, i * 90, 260, false);
        break;
    }
    case GX_CLICK: voice(I_TONE, 1800, 1800, 0.10f, 25, 0, 0, false); break;
    case GX_GO:
        voice(I_TONE, 880, 880, 0.16f, 120, 0, 0, false);
        voice(I_TONE, 1320, 1320, 0.18f, 260, 120, 0, false);
        break;
    case GX_OVER:
        voice(I_TONE, 523, 494, 0.14f, 260, 250, 0, false);
        voice(I_TONE, 440, 392, 0.14f, 520, 520, 0, false);
        break;
    default: break;
    }
}

/* the sequencer: one step of the song */
static void song_step(void)
{
    if (s_world < 0) return;
    if (s_song_world != s_world) make_song(s_world);
    const style_t *st = &STYLE[s_world];
    int k = s_step;
    float lvl = s_run ? 1.0f : 0.75f;
    int m = s_song.mel[k];
    if (m >= 0) {
        int oct = m / st->n, d = m % st->n;
        float f = semis(st->root, st->scale[d] + 12 * (oct - 1));
        switch (st->inst) {
        case I_MARIMBA: voice(I_MARIMBA, f, f, 0.13f * lvl, 450, 0, 140, true); break;
        case I_PLUCK:   voice(I_PLUCK, f, f, 0.12f * lvl, 600, 0, 220, true); break;
        default:        voice(I_BELL, f, f, 0.08f * lvl, 1100, 0, 420, true); break;
        }
    }
    if (s_song.bass[k] > -99) voice(I_BASS, semis(st->root * 0.25f, s_song.bass[k]), 0, 0.20f * lvl, 380, 0, 160, true);
    uint8_t d = s_song.drum[k];
    if (s_run || (k & 15) == 0) {
        if (d & 1) voice(I_KICK, 130, 45, 0.30f * lvl, 140, 0, 0, true);
        if (d & 2) voice(s_world == TH_JUNGLE || s_world == TH_DESERT ? I_TOM : I_SNARE, 320, 190, 0.14f * lvl, 120, 0, 0, true);
        if (d & 4) voice(I_HAT, 0, 0, s_world == TH_GLACIER ? 0.025f : 0.04f, 40, 0, 0, true);
    }
    s_step = (s_step + 1) % STEPS;
}

static void render(int16_t *out, int n)
{
    float bpm = s_run ? 104.0f + (s_speed - 8.5f) * 4.0f : 92.0f;
    if (bpm > 150) bpm = 150;
    int step_len = (int)((float)RATE * 60.0f / (bpm * 4.0f));
    bool music = s_music && s_music_on && s_world >= 0;
    float want_wind = s_run && s_sfx ? 0.02f + s_speed * 0.003f : 0.0f;
    for (int i = 0; i < n; i++) {
        if (music && ++s_step_t >= step_len) {
            s_step_t = 0;
            song_step();
        }
        float x = 0;
        /* the wind of the run, and the feet */
        s_wind += (want_wind - s_wind) * 0.0004f;
        if (s_wind > 0.001f) {
            float nz = noise();
            s_wind_lp += (nz - s_wind_lp) * 0.08f;
            s_wind_lp2 += (s_wind_lp - s_wind_lp2) * 0.03f;
            x += (s_wind_lp - s_wind_lp2) * s_wind * 2.5f;
        }
        if (s_run && s_sfx && s_speed > 1) {
            s_foot_t -= s_speed / (1.8f * RATE);
            if (s_foot_t <= 0) {
                s_foot_t += 1.0f;
                voice(I_NOISE, 1400, 500, 0.05f, 35, 0, 0, false);
            }
        }
        for (int k = 0; k < VOICES; k++) {
            voice_t *v = &s_v[k];
            if (!v->on) continue;
            if (v->delay > 0) {
                v->delay--;
                continue;
            }
            if (v->music && !music) {
                v->on = false;
                continue;
            }
            float t = (float)v->t / (float)v->dur;
            float f = v->f1 > 0 ? v->f0 + (v->f1 - v->f0) * t : v->f0;
            float env;
            if (v->k < 1.0f) {
                v->env *= v->k;
                env = v->env;
            } else {
                env = 1.0f - t;
                env *= env;
            }
            if (v->t < 40) env *= (float)v->t / 40.0f;
            float s = 0;
            switch (v->kind) {
            case I_TONE:
            case I_SWEEP:
                v->ph[0] += f / RATE;
                if (v->ph[0] >= 1) v->ph[0] -= 1;
                s = sinf(v->ph[0] * TAU);
                if (v->kind == I_SWEEP) s = s * 0.7f + (v->ph[0] < 0.5f ? 0.3f : -0.3f);
                break;
            case I_MARIMBA:
                v->ph[0] += f / RATE;
                v->ph[1] += f * 3.93f / RATE;
                if (v->ph[0] >= 1) v->ph[0] -= 1;
                if (v->ph[1] >= 1) v->ph[1] -= 1;
                s = sinf(v->ph[0] * TAU) + 0.35f * sinf(v->ph[1] * TAU) * (1.0f - t * 4 > 0 ? 1.0f - t * 4 : 0);
                break;
            case I_PLUCK: {
                v->ph[0] += f / RATE;
                if (v->ph[0] >= 1) v->ph[0] -= 1;
                float saw = v->ph[0] * 2.0f - 1.0f;
                float c = 0.05f + 0.6f * env;
                v->lp += (saw - v->lp) * c;
                v->lp2 += (v->lp - v->lp2) * c;
                s = v->lp2 * 1.6f;
                break;
            }
            case I_BELL:
                v->ph[0] += f / RATE;
                v->ph[1] += f * 2.76f / RATE;
                v->ph[2] += f * 5.40f / RATE;
                for (int j = 0; j < 3; j++)
                    if (v->ph[j] >= 1) v->ph[j] -= 1;
                s = sinf(v->ph[0] * TAU) + 0.45f * sinf(v->ph[1] * TAU) * env + 0.2f * sinf(v->ph[2] * TAU) * env * env;
                break;
            case I_BASS: {
                v->ph[0] += f / RATE;
                if (v->ph[0] >= 1) v->ph[0] -= 1;
                float p = v->ph[0];
                s = p < 0.5f ? p * 4.0f - 1.0f : 3.0f - p * 4.0f;
                break;
            }
            case I_KICK:
                v->ph[0] += f / RATE;
                if (v->ph[0] >= 1) v->ph[0] -= 1;
                s = sinf(v->ph[0] * TAU) * 1.4f;
                break;
            case I_TOM:
                v->ph[0] += f / RATE;
                if (v->ph[0] >= 1) v->ph[0] -= 1;
                s = sinf(v->ph[0] * TAU) + (v->t < 200 ? noise() * 0.5f : 0);
                break;
            case I_SNARE:
                v->lp += (noise() - v->lp) * 0.5f;
                s = (noise() - v->lp) * 0.9f + sinf((float)v->t * (190.0f * TAU / RATE)) * 0.4f;
                break;
            case I_HAT: {
                float nz = noise();
                v->lp += (nz - v->lp) * 0.6f;
                s = nz - v->lp;
                break;
            }
            default: {
                /* noise through a falling low-pass */
                float k1 = f / 6000.0f;
                if (k1 > 0.9f) k1 = 0.9f;
                v->lp += (noise() - v->lp) * k1;
                v->lp2 += (v->lp - v->lp2) * k1;
                s = v->lp * 2.2f;
                break;
            }
            }
            x += s * v->amp * env;
            if (++v->t >= v->dur) v->on = false;
        }
        if (x > 1) x = 1;
        if (x < -1) x = -1;
        out[i] = (int16_t)(x * 26000.0f);
    }
}
