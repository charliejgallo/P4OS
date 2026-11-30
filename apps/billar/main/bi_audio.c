/*
 * BILLAR - the sound, made when the app opens (no files):
 *
 *   two balls: a hard, bright click, three partials of the phenolic
 *   ball ringing a few milliseconds over a short burst of noise; a softer
 *   one for a kiss;
 *   a cushion: a dull knock, the rubber and the wood under the cloth;
 *   a pocket: the drop, a couple of rattles against the leather and a
 *   roll down the rail under the table;
 *   the cue: a short woody tock of the leather tip.
 *
 * Mono at 16 kHz, eight voices. The system pulls the mix (aos_hal_snd_open,
 * firmware 0.37): its own thread, above LVGL and on the other core, keeps
 * 50 ms queued and calls fill(), so a slow frame no longer leaves the
 * speaker dry. The voices are shared by fill() and play() (LVGL's thread),
 * under a lock of the app's. The volume of each follows the impact's speed.
 */
#include "bi_app.h"

#include "aos_hal.h"

#include <math.h>
#include <string.h>

#define RATE   16000
#define QUEUE_MS 50
#define VOICES 8

typedef struct {
    const int16_t *data;
    uint32_t len, pos;
    int      vol;
    int      snd;
} voice_t;

static struct {
    void    *mx;
    bool     open, on, paused;
    int16_t *snd[SND_N];
    uint32_t len[SND_N];
    voice_t  v[VOICES];
    uint32_t seed;
} A = { .on = true };

static float noise(void)
{
    uint32_t x = A.seed ? A.seed : 0xACE1u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    A.seed = x;
    return (float)(int32_t)x / 2147483648.0f;
}

static int16_t *make(float secs, uint32_t *len)
{
    *len = (uint32_t)(secs * RATE);
    return (int16_t *)bi_alloc(*len * sizeof(int16_t));
}

static void put(int16_t *d, uint32_t i, float v)
{
    v *= 30000.0f;
    if (v > 32000) v = 32000;
    if (v < -32000) v = -32000;
    d[i] = (int16_t)v;
}

/* partials (Hz, decay s, level) over a noise burst */
static int16_t *ring(float secs, const float (*p)[3], int np, float nlev, float ntau, float lp, uint32_t *len)
{
    int16_t *d = make(secs, len);
    if (!d) return NULL;
    float y = 0;
    for (uint32_t i = 0; i < *len; i++) {
        float t = (float)i / RATE;
        float s = 0;
        for (int k = 0; k < np; k++) s += p[k][2] * expf(-t / p[k][1]) * sinf(2 * BI_PI * p[k][0] * t);
        float n = noise() * nlev * expf(-t / ntau);
        y += (n - y) * lp;
        /* a click begins at once, but not with a step */
        float att = t < 0.0006f ? t / 0.0006f : 1.0f;
        put(d, i, (s + y) * att);
    }
    return d;
}

static void synth(void)
{
    static const float CLICK[3][3] = { { 2650, 0.007f, 0.55f }, { 4180, 0.0045f, 0.35f }, { 6020, 0.003f, 0.2f } };
    static const float SOFT[3][3] = { { 2400, 0.005f, 0.4f }, { 3700, 0.003f, 0.2f }, { 5200, 0.002f, 0.1f } };
    static const float CUSH[3][3] = { { 140, 0.030f, 0.55f }, { 310, 0.016f, 0.35f }, { 820, 0.006f, 0.15f } };
    static const float CUE[3][3] = { { 1750, 0.006f, 0.45f }, { 900, 0.010f, 0.35f }, { 3100, 0.003f, 0.15f } };
    static const float TICK[1][3] = { { 2100, 0.004f, 0.3f } };
    A.snd[SND_CLICK] = ring(0.05f, CLICK, 3, 0.55f, 0.0012f, 0.7f, &A.len[SND_CLICK]);
    A.snd[SND_CLICK_SOFT] = ring(0.035f, SOFT, 3, 0.25f, 0.001f, 0.5f, &A.len[SND_CLICK_SOFT]);
    A.snd[SND_CUSH] = ring(0.11f, CUSH, 3, 0.45f, 0.008f, 0.12f, &A.len[SND_CUSH]);
    A.snd[SND_CUE] = ring(0.05f, CUE, 3, 0.35f, 0.0018f, 0.35f, &A.len[SND_CUE]);
    A.snd[SND_TICK] = ring(0.02f, TICK, 1, 0.0f, 0.001f, 0.5f, &A.len[SND_TICK]);
    /* the pocket: a drop, two rattles, the roll away */
    uint32_t len;
    int16_t *d = make(0.55f, &len);
    if (d) {
        float y = 0, y2 = 0;
        static const float HITS[4][2] = { { 0.0f, 1.0f }, { 0.055f, 0.55f }, { 0.105f, 0.35f }, { 0.14f, 0.22f } };
        for (uint32_t i = 0; i < len; i++) {
            float t = (float)i / RATE, s = 0;
            for (int k = 0; k < 4; k++) {
                float u = t - HITS[k][0];
                if (u < 0) continue;
                float g = HITS[k][1];
                s += g * (0.55f * expf(-u / 0.035f) * sinf(2 * BI_PI * 95 * u) + 0.35f * expf(-u / 0.018f) * sinf(2 * BI_PI * 230 * u) +
                          0.25f * expf(-u / 0.004f) * sinf(2 * BI_PI * 1400 * u));
            }
            /* the roll: low noise swelling and going */
            float n = noise();
            y += (n - y) * 0.03f;
            y2 += (y - y2) * 0.05f;
            float roll = t > 0.12f ? sinf(BI_PI * bi_clampf((t - 0.12f) / 0.43f, 0, 1)) * 2.2f : 0;
            float att = t < 0.0006f ? t / 0.0006f : 1.0f;
            put(d, i, (s * 0.85f + y2 * roll) * att);
        }
    }
    A.snd[SND_POCKET] = d;
    A.len[SND_POCKET] = d ? len : 0;
}

/* the system's thread asks for n samples */
static void fill(int16_t *out, int n, void *arg)
{
    (void)arg;
    aos_hal_mutex_lock(A.mx);
    bool quiet = !A.on || A.paused;
    for (int k = 0; k < n; k++) {
        int32_t s = 0;
        if (!quiet) {
            for (int i = 0; i < VOICES; i++) {
                voice_t *v = &A.v[i];
                if (!v->data) continue;
                s += ((int32_t)v->data[v->pos] * v->vol) >> 8;
                if (++v->pos >= v->len) v->data = NULL;
            }
        }
        if (s > 24000) s = 24000 + (s - 24000) / 4;
        if (s < -24000) s = -24000 + (s + 24000) / 4;
        if (s > 32767) s = 32767;
        if (s < -32768) s = -32768;
        out[k] = (int16_t)s;
    }
    aos_hal_mutex_unlock(A.mx);
}

bool bi_audio_open(void)
{
    bi_audio_close();
    if (!A.mx) A.mx = aos_hal_mutex_create();
    synth();
    A.open = A.mx && aos_hal_snd_open(RATE, QUEUE_MS, fill, NULL);
    if (!A.open) aos_hal_log("billar", "no speaker");
    return A.open;
}

void bi_audio_close(void)
{
    /* never with the lock held: close waits for fill() to be done */
    if (A.open) aos_hal_snd_close();
    A.open = false;
    if (A.mx) aos_hal_mutex_lock(A.mx);
    for (int i = 0; i < SND_N; i++) bi_free(A.snd[i]);
    for (int i = 0; i < SND_N; i++) A.snd[i] = NULL;
    memset(A.v, 0, sizeof A.v);
    if (A.mx) aos_hal_mutex_unlock(A.mx);
}

void bi_audio_set(bool on)
{
    A.on = on;
}

void bi_audio_pause(bool paused)
{
    A.paused = paused;
    if (paused && A.mx) {
        /* a pause silences what was ringing; it does not resume later */
        aos_hal_mutex_lock(A.mx);
        memset(A.v, 0, sizeof A.v);
        aos_hal_mutex_unlock(A.mx);
    }
}

void bi_audio_play(int snd, int vol)
{
    if (!A.open || !A.on || A.paused || snd < 0 || snd >= SND_N || !A.snd[snd]) return;
    aos_hal_mutex_lock(A.mx);
    int pick = -1;
    for (int i = 0; i < VOICES; i++) {
        if (A.v[i].data && A.v[i].snd == snd && A.v[i].pos < 200) {
            if (vol > A.v[i].vol) A.v[i].vol = vol;
            aos_hal_mutex_unlock(A.mx);
            return;
        }
    }
    for (int i = 0; i < VOICES && pick < 0; i++) {
        if (!A.v[i].data) pick = i;
    }
    if (pick < 0) {
        uint32_t best = 0;
        for (int i = 0; i < VOICES; i++) {
            uint32_t done = A.v[i].len ? A.v[i].pos * 256 / A.v[i].len : 256;
            if (pick < 0 || done > best) {
                best = done;
                pick = i;
            }
        }
    }
    voice_t *v = &A.v[pick];
    v->data = A.snd[snd];
    v->len = A.len[snd];
    v->pos = 0;
    v->vol = vol;
    v->snd = snd;
    aos_hal_mutex_unlock(A.mx);
}
