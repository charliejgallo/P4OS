/*
 * PUENTES - the sound (see pu_snd.h)
 *
 * A handful of voices summed at 16 kHz: noise through a state-variable
 * filter (a crack, a crunch, a splash), tones with a glide and a few
 * partials (a ring of steel, a twang, the jingles), and crackles (short
 * impulses through a resonance: wood under strain). The engine and the
 * strain are voices of their own that the game steers every frame.
 *
 * The system pulls the samples (aos_hal_snd_open, firmware 0.37): its own
 * thread, on the other core, keeps 50 ms queued and calls fill() whatever
 * the frames do, so a slow frame (the camera moving) does not break the
 * sound. fill() and everything that touches the voices take s_lock.
 */
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN) && !defined(PU_HOST)
#pragma GCC optimize("O2")
#endif
#include "pu_snd.h"

#include "aos_hal.h"

#include <math.h>
#include <string.h>

#define RATE    16000
#define QUEUE_MS 50
#define VOICES  14
#define TWO_PI  6.2831853f

enum { V_OFF = 0, V_NOISE, V_TONE, V_CRACKLE };

typedef struct {
    uint8_t kind;
    int32_t t, dur;             /* samples; t < 0 waits */
    float   amp, attack;        /* attack in samples */
    float   f0, f1;             /* Hz: the tone's glide, the filter's for noise */
    float   q;                  /* the filter's damping (smaller rings more) */
    int     hp;                 /* noise: band 0, low 1, high 2 */
    float   ph[4], part[4], pamp[4];
    int     nparts;
    float   lo, bd;             /* the filter's state */
    float   rate;               /* crackles a second */
    float   decay;              /* 1: squared fall; 2: exponential, faster */
} voice_t;

static voice_t s_v[VOICES];
static bool    s_open, s_on = true;
static void   *s_lock;
static uint32_t s_rng = 0x9E3779B9u;
/* the engine and the strain */
static int     s_eng_kind;
static float   s_eng_load, s_eng_speed, s_eng_ph, s_eng_lvl, s_eng_lo, s_eng_chug;
static float   s_wood, s_steel, s_wood_lvl, s_steel_lvl, s_cr_lo, s_cr_bd, s_gr_ph, s_gr_ph2;

static float frnd(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return (float)(s_rng & 0xFFFF) / 32768.0f - 1.0f;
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

static voice_t *add(int kind, int ms, float amp, int attack_ms, int delay_ms)
{
    voice_t *v = voice_get();
    memset(v, 0, sizeof *v);
    v->kind = (uint8_t)kind;
    v->dur = ms * RATE / 1000;
    v->amp = amp;
    v->attack = (float)(attack_ms * RATE / 1000);
    v->t = -(delay_ms * RATE / 1000);
    v->q = 0.5f;
    v->decay = 1;
    return v;
}

static void noise(int ms, float amp, int attack_ms, float f0, float f1, float q, int mode, int delay_ms)
{
    voice_t *v = add(V_NOISE, ms, amp, attack_ms, delay_ms);
    v->f0 = f0;
    v->f1 = f1;
    v->q = q;
    v->hp = mode;
}

static voice_t *tone(float f0, float f1, int ms, float amp, int attack_ms, int delay_ms)
{
    voice_t *v = add(V_TONE, ms, amp, attack_ms, delay_ms);
    v->f0 = f0;
    v->f1 = f1;
    v->nparts = 1;
    v->part[0] = 1;
    v->pamp[0] = 1;
    return v;
}

static void crackle(int ms, float amp, float rate, float f, float q, int delay_ms)
{
    voice_t *v = add(V_CRACKLE, ms, amp, 2, delay_ms);
    v->rate = rate;
    v->f0 = v->f1 = f;
    v->q = q;
}

static float env(const voice_t *v)
{
    float t = (float)v->t;
    if (t < v->attack) return v->attack > 0 ? t / v->attack : 1.0f;
    float span = v->dur - v->attack;
    if (span <= 0) return 0;
    float f = 1.0f - (t - v->attack) / span;
    if (v->decay > 1.5f) return f * f * f * f;
    return f * f;
}

/* a state-variable filter: out band (0), low (1) or high (2) */
static float svf(float in, float f, float q, float *lo, float *bd, int mode)
{
    float k = 2.0f * sinf(3.14159265f * f / RATE);
    if (k > 1.4f) k = 1.4f;
    float hi = in - *lo - q * *bd;
    *bd += k * hi;
    *lo += k * *bd;
    return mode == 1 ? *lo : mode == 2 ? hi : *bd;
}

static float voice_sample(voice_t *v)
{
    float e = env(v), s = 0, u = v->dur ? (float)v->t / v->dur : 0;
    switch (v->kind) {
    case V_NOISE: {
        float f = v->f0 + (v->f1 - v->f0) * u;
        s = svf(frnd(), f, v->q, &v->lo, &v->bd, v->hp);
        break;
    }
    case V_TONE: {
        float f = v->f0 + (v->f1 - v->f0) * u;
        for (int k = 0; k < v->nparts; k++) {
            v->ph[k] += TWO_PI * f * v->part[k] / RATE;
            if (v->ph[k] > TWO_PI) v->ph[k] -= TWO_PI;
            /* the higher partials die sooner, as a bar's do */
            float pe = v->nparts > 1 ? expf(-u * (1 + k * 2.5f)) : 1.0f;
            s += sinf(v->ph[k]) * v->pamp[k] * pe;
        }
        break;
    }
    case V_CRACKLE: {
        float imp = 0;
        if (frnd() * 0.5f + 0.5f < v->rate / RATE) imp = frnd() > 0 ? 1.0f : -1.0f;
        s = svf(imp * 6.0f + frnd() * 0.05f, v->f0 * (0.8f + 0.4f * (frnd() * 0.5f + 0.5f)), v->q, &v->lo, &v->bd, 0);
        break;
    }
    }
    v->t++;
    if (v->t >= v->dur) v->kind = V_OFF;
    return s * e * v->amp;
}

static void lock(void)
{
    if (s_lock) aos_hal_mutex_lock(s_lock);
}

static void unlock(void)
{
    if (s_lock) aos_hal_mutex_unlock(s_lock);
}

static void fill(int16_t *out, int n, void *arg);

void pu_snd_open(void)
{
    if (s_open) return;
    if (!s_lock) s_lock = aos_hal_mutex_create();
    lock();
    memset(s_v, 0, sizeof s_v);
    unlock();
    s_open = aos_hal_snd_open(RATE, QUEUE_MS, fill, NULL);
    if (!s_open) aos_hal_log("puentes", "no sound stream: beeps");
}

void pu_snd_close(void)
{
    /* not with the lock held: close() waits for a fill() in progress */
    if (s_open) aos_hal_snd_close();
    s_open = false;
    lock();
    memset(s_v, 0, sizeof s_v);
    s_eng_kind = 0;
    s_wood = s_steel = 0;
    unlock();
}

void pu_snd_enable(bool on)
{
    lock();
    s_on = on;
    if (!on) {
        memset(s_v, 0, sizeof s_v);
        s_eng_kind = 0;
    }
    unlock();
}

static void play(pu_snd_t id, int n);

void pu_snd_play(pu_snd_t id, int n)
{
    if (!s_on) return;
    lock();
    play(id, n);
    unlock();
}

static void play(pu_snd_t id, int n)
{
    if (!s_open) {
        switch (id) {
        case PU_SND_PLACE: aos_hal_beep(900, 20); break;
        case PU_SND_BAD: aos_hal_beep(220, 80); break;
        case PU_SND_WIN: aos_hal_beep(1047, 250); break;
        case PU_SND_LOSE: aos_hal_beep(196, 300); break;
        case PU_SND_BREAK_WOOD:
        case PU_SND_BREAK_STEEL: aos_hal_beep(330, 40); break;
        default: break;
        }
        return;
    }
    switch (id) {
    case PU_SND_CLICK:
        noise(12, 0.25f, 0, 3200, 3200, 0.6f, 0, 0);
        break;
    case PU_SND_PLACE:
        /* a beam bolted on: a knock and the ring of the bolt */
        tone(420, 300, 70, 0.30f, 1, 0);
        noise(25, 0.35f, 0, 1800, 900, 0.5f, 0, 0);
        tone(2400, 2350, 90, 0.07f, 1, 10);
        break;
    case PU_SND_DELETE:
        noise(160, 0.22f, 40, 400, 2400, 0.7f, 0, 0);
        break;
    case PU_SND_BAD:
        tone(180, 160, 140, 0.18f, 3, 0)->nparts = 1;
        tone(186, 166, 140, 0.18f, 3, 0);
        break;
    case PU_SND_UNDO:
        noise(110, 0.2f, 20, 2400, 500, 0.7f, 0, 0);
        break;
    case PU_SND_BREAK_WOOD:
        /* the snap, the splinters, the thump */
        noise(70, 0.9f, 0, 2600, 900, 0.35f, 2, 0);
        noise(140, 0.6f, 0, 180, 80, 0.5f, 1, 0);
        crackle(360, 0.35f, 220, 1400, 0.25f, 30);
        break;
    case PU_SND_BREAK_STEEL: {
        /* a bang and a ring of inharmonic partials */
        noise(40, 0.8f, 0, 3000, 1200, 0.4f, 2, 0);
        voice_t *v = tone(300.0f + (n % 3) * 37, 290.0f + (n % 3) * 37, 900, 0.32f, 1, 0);
        v->nparts = 4;
        v->part[1] = 2.76f;
        v->part[2] = 5.40f;
        v->part[3] = 8.93f;
        v->pamp[1] = 0.6f;
        v->pamp[2] = 0.4f;
        v->pamp[3] = 0.25f;
        v->decay = 2;
        noise(200, 0.4f, 0, 160, 90, 0.5f, 1, 0);
        break;
    }
    case PU_SND_BREAK_CABLE: {
        voice_t *v = tone(1100, 180, 380, 0.35f, 1, 0);
        v->nparts = 3;
        v->part[1] = 2.0f;
        v->part[2] = 3.0f;
        v->pamp[1] = 0.5f;
        v->pamp[2] = 0.3f;
        noise(30, 0.6f, 0, 4000, 2500, 0.4f, 2, 0);
        break;
    }
    case PU_SND_BREAK_ROAD:
        noise(260, 0.8f, 2, 900, 200, 0.6f, 1, 0);
        crackle(300, 0.3f, 400, 700, 0.4f, 10);
        noise(160, 0.5f, 0, 90, 60, 0.6f, 1, 0);
        break;
    case PU_SND_SPLASH:
        noise(650, 0.7f, 15, 1400, 400, 0.6f, 1, 0);
        for (int k = 0; k < 5; k++) tone(500.0f + k * 140, 1100.0f + k * 90, 50, 0.08f, 2, 80 + k * 70);
        break;
    case PU_SND_WIN: {
        static const int NOTES[] = { 523, 659, 784, 1047, 784, 1047, 1319 };
        static const int AT[] = { 0, 110, 220, 330, 480, 560, 660 };
        for (int i = 0; i < 7; i++) {
            voice_t *v = tone(NOTES[i], NOTES[i], i == 6 ? 560 : 160, 0.22f, 4, AT[i]);
            v->nparts = 2;
            v->part[1] = 2;
            v->pamp[1] = 0.25f;
        }
        tone(262, 262, 700, 0.15f, 10, 660);
        break;
    }
    case PU_SND_LOSE:
        tone(392, 370, 220, 0.2f, 6, 0);
        tone(330, 311, 220, 0.2f, 6, 240);
        tone(262, 196, 600, 0.22f, 6, 480);
        noise(900, 0.35f, 60, 120, 60, 0.6f, 1, 300);
        break;
    case PU_SND_STAR: {
        int f = 1047 + (n % 3) * 262;
        voice_t *v = tone((float)f, (float)f, 260, 0.25f, 2, 0);
        v->nparts = 2;
        v->part[1] = 2;
        v->pamp[1] = 0.3f;
        noise(50, 0.12f, 0, 6000, 6000, 0.5f, 2, 0);
        break;
    }
    case PU_SND_HORN: {
        voice_t *v = tone(311, 311, 700, 0.18f, 30, 0);
        v->nparts = 3;
        v->part[1] = 1.26f;
        v->part[2] = 1.5f;
        v->pamp[1] = 0.8f;
        v->pamp[2] = 0.6f;
        break;
    }
    case PU_SND_BOAT: {
        voice_t *v = tone(147, 147, 1100, 0.22f, 60, 0);
        v->nparts = 2;
        v->part[1] = 2;
        v->pamp[1] = 0.4f;
        break;
    }
    }
}

void pu_snd_engine(int kind, float load, float speed)
{
    lock();
    s_eng_kind = s_on ? kind : 0;
    s_eng_load = load < 0 ? 0 : load > 1 ? 1 : load;
    s_eng_speed = speed < 0 ? 0 : speed > 1 ? 1 : speed;
    unlock();
}

void pu_snd_strain(float wood, float steel)
{
    lock();
    s_wood = s_on ? wood : 0;
    s_steel = s_on ? steel : 0;
    unlock();
}

static float engine_sample(void)
{
    float target = s_eng_kind ? 0.10f + 0.10f * s_eng_load : 0.0f;
    s_eng_lvl += (target - s_eng_lvl) * 0.0008f;
    if (s_eng_lvl < 1e-4f) return 0;
    float f;
    switch (s_eng_kind) {
    case 2: f = 34 + 40 * s_eng_speed + 10 * s_eng_load; break;
    case 3: f = 28 + 22 * s_eng_speed; break;
    default: f = 48 + 70 * s_eng_speed + 12 * s_eng_load; break;
    }
    s_eng_ph += f / RATE;
    if (s_eng_ph > 1) s_eng_ph -= 1;
    /* a pulse rich in harmonics, its edges softened, and some roar */
    float p = s_eng_ph < 0.28f ? 1.0f : -0.39f;
    s_eng_lo += (p - s_eng_lo) * 0.18f;
    float s = s_eng_lo + frnd() * 0.12f;
    if (s_eng_kind == 3) {
        /* the train: the chuff of its wheels on the joints */
        s_eng_chug += (0.6f + 2.4f * s_eng_speed) / RATE;
        if (s_eng_chug > 1) s_eng_chug -= 1;
        float c = s_eng_chug < 0.08f ? 1.0f - s_eng_chug / 0.08f : 0;
        s += c * frnd() * 1.4f;
    }
    return s * s_eng_lvl;
}

static float strain_sample(void)
{
    s_wood_lvl += (s_wood - s_wood_lvl) * 0.002f;
    s_steel_lvl += (s_steel - s_steel_lvl) * 0.002f;
    float s = 0;
    if (s_wood_lvl > 0.02f) {
        /* wood: stick and slip, a crackle in a hollow resonance */
        float imp = 0;
        float rate = 30 + 400 * s_wood_lvl * s_wood_lvl;
        if (frnd() * 0.5f + 0.5f < rate / RATE) imp = frnd() > 0 ? 1.0f : -1.0f;
        s += svf(imp * 5.0f, 380 + 260 * s_wood_lvl, 0.12f, &s_cr_lo, &s_cr_bd, 0) * 0.35f * s_wood_lvl;
    }
    if (s_steel_lvl > 0.05f) {
        /* steel: a low groan that wavers */
        float f = 70 + 50 * s_steel_lvl + 6 * sinf(s_gr_ph2);
        s_gr_ph += TWO_PI * f / RATE;
        s_gr_ph2 += TWO_PI * 3.1f / RATE;
        if (s_gr_ph > TWO_PI) s_gr_ph -= TWO_PI;
        if (s_gr_ph2 > TWO_PI) s_gr_ph2 -= TWO_PI;
        float g = sinf(s_gr_ph) + 0.5f * sinf(2 * s_gr_ph + 0.3f) + 0.3f * sinf(3.01f * s_gr_ph);
        s += g * 0.12f * (s_steel_lvl - 0.05f);
    }
    return s;
}

/* The system's sound thread asks for n samples */
static void fill(int16_t *out, int n, void *arg)
{
    (void)arg;
    lock();
    for (int i = 0; i < n; i++) {
        float mix = engine_sample() + strain_sample();
        for (int k = 0; k < VOICES; k++) {
            voice_t *v = &s_v[k];
            if (v->kind == V_OFF) continue;
            if (v->t < 0) {
                v->t++;
                continue;
            }
            mix += voice_sample(v);
        }
        /* a soft knee, then 16 bits */
        mix = mix / (1.0f + 0.35f * fabsf(mix));
        int q = (int)(mix * 30000.0f);
        if (q > 32767) q = 32767;
        if (q < -32767) q = -32767;
        out[i] = (int16_t)q;
    }
    unlock();
}
