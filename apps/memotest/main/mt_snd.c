/*
 * PAREJAS - the sound (see mt_snd.h)
 *
 * The same small machine as Caños: voices of filtered noise or a sine
 * that glides between two pitches, each with a quick attack and a squared
 * decay, summed in 32 bits and clipped. The queue is kept at 100 ms, topped
 * up from the game's 30 ms timer.
 */
#include "mt_snd.h"

#include "aos_hal.h"

#include <math.h>
#include <string.h>

#define RATE        16000
#define TARGET      1600            /* samples to keep queued: 100 ms */
#define VOICES      10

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

static voice_t  s_v[VOICES];
static bool     s_open, s_on = true, s_tables;
static uint32_t s_rng = 0x9E3779B9u;
static int16_t  s_sin[256];
static int16_t  s_buf[TARGET];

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

void mt_snd_open(void)
{
    if (s_open) return;
    if (!s_tables) {
        for (int i = 0; i < 256; i++) {
            s_sin[i] = (int16_t)(sinf((float)i * (6.2831853f / 256.0f)) * 32767.0f);
        }
        s_tables = true;
    }
    memset(s_v, 0, sizeof(s_v));
    s_open = aos_hal_spk_open(RATE);
    if (!s_open) aos_hal_log("memotest", "no speaker stream: beeps");
}

void mt_snd_close(void)
{
    if (s_open) aos_hal_spk_close();
    s_open = false;
    memset(s_v, 0, sizeof(s_v));
}

void mt_snd_enable(bool on)
{
    s_on = on;
    if (!on) memset(s_v, 0, sizeof(s_v));
}

bool mt_snd_enabled(void)
{
    return s_on;
}

/* C major pentatonic, two octaves: any of them sound well together */
static const int PENTA[10] = { 523, 587, 659, 784, 880, 1047, 1175, 1319, 1568, 1760 };

void mt_snd_play(mt_snd_t id, int n)
{
    if (!s_on) return;
    if (!s_open) {
        switch (id) {
        case MT_SND_FLIP:  aos_hal_beep(1200, 18); break;
        case MT_SND_MATCH: aos_hal_beep(1319, 120); break;
        case MT_SND_MISS:  aos_hal_beep(330, 120); break;
        case MT_SND_WIN:   aos_hal_beep(1047, 300); break;
        case MT_SND_STAR:  aos_hal_beep(PENTA[5 + (n % 5)], 60); break;
        default: break;
        }
        return;
    }
    switch (id) {
    case MT_SND_FLIP:
        /* a breath of air as it turns, and the snap of landing */
        noise(70, 5200, 25, 90, true, 0);
        noise(12, 7000, 0, 200, true, 120);
        tone(1900, 1500, 30, 1500, 1, 120);
        break;
    case MT_SND_BACK:
        noise(60, 3800, 20, 70, true, 0);
        noise(10, 5000, 0, 170, true, 110);
        break;
    case MT_SND_MATCH: {
        int b = (n % 4) * 2;
        tone(PENTA[b + 1], PENTA[b + 1], 140, 7000, 3, 0);
        tone(PENTA[b + 2], PENTA[b + 2], 170, 6500, 3, 90);
        tone(PENTA[b + 2] * 2, PENTA[b + 2] * 2, 220, 2200, 3, 90);
        break;
    }
    case MT_SND_MISS:
        tone(392, 349, 130, 5200, 4, 0);
        tone(330, 294, 200, 5200, 4, 120);
        break;
    case MT_SND_TAP:
        noise(10, 3500, 0, 200, true, 0);
        tone(1400, 1400, 20, 1800, 1, 0);
        break;
    case MT_SND_DEAL:
        noise(16, 4200 + (int)(rnd() % 1200), 0, 140 + (int)(rnd() % 60), true, 0);
        break;
    case MT_SND_STAR:
        tone(PENTA[5 + (n % 5)], PENTA[5 + (n % 5)], 200, 6500, 2, 0);
        tone(PENTA[5 + (n % 5)] * 2, PENTA[5 + (n % 5)] * 2, 260, 1800, 2, 20);
        noise(40, 1800, 0, 230, true, 0);
        break;
    case MT_SND_WIN: {
        static const int NOTES[] = { 523, 659, 784, 1047, 784, 1047, 1319 };
        static const int AT[] = { 0, 110, 220, 330, 480, 560, 660 };
        for (int i = 0; i < 7; i++) {
            tone(NOTES[i], NOTES[i], i == 6 ? 520 : 150, 5600, 4, AT[i]);
        }
        tone(262, 262, 700, 3000, 10, 660);
        break;
    }
    case MT_SND_LOSE:
        tone(523, 494, 220, 4800, 6, 0);
        tone(440, 415, 220, 4600, 6, 240);
        tone(349, 262, 520, 4800, 6, 480);
        break;
    case MT_SND_TURN:
        tone(880, 1175, 90, 3400, 3, 0);
        break;
    default:
        break;
    }
}

void mt_snd_pump(void)
{
    if (!s_open) return;
    int need = TARGET - aos_hal_spk_queued();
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
