/*
 * CAUCE - the sound (see cc_snd.h)
 *
 * The small machine of Parejas and Caños, with two lasting voices added.
 * One-shot voices are filtered noise or a sine that glides between two
 * pitches (a wooden one carries a fourth harmonic that dies away first, as
 * a marimba bar does), each with a quick attack and a squared decay. The
 * lasting ones are noise through filters whose cut-off and level follow a
 * speed: the rub of wood on wood is a band of noise with a grainy flutter;
 * the ball is a low rumble, a hiss that grows with the square of its speed,
 * and a slow beat at the rate it turns. All summed in 32 bits and clipped.
 *
 * The mixing runs on a thread of its own, which tops the speaker's queue up
 * to 80 ms every 10 ms: a slow frame of the interface (the results coming
 * in over the whole screen) must not leave the speaker dry. The game's side
 * only posts: a one-shot sound goes through a small ring of commands that
 * the thread reads (one writer, one reader, no lock: the HAL has no way to
 * free a mutex, and one per opening would be lost), and the lasting voices'
 * targets are single floats the thread reads as they are.
 */
#include "cc_snd.h"

#include "aos_hal.h"

#include <math.h>
#include <string.h>

#define RATE        16000
#define TARGET      1280            /* samples to keep queued: 80 ms */
#define VOICES      14

enum { V_OFF = 0, V_NOISE, V_TONE };

typedef struct {
    uint8_t  kind;
    uint8_t  wood;                  /* a tone with a dying 4th harmonic */
    int32_t  t, dur;                /* samples; t < 0 waits */
    int32_t  amp, attack;
    uint32_t phase, phase4, step, step_end; /* 16.16 over a 256-entry sine */
    int32_t  lp, lp_k, hp;
    uint8_t  hp_on;
    uint32_t seed;
} voice_t;

/* A lasting voice: its level glides to the target. */
typedef struct {
    float    target, level;
    int32_t  lp1, lp2, hp;
    uint32_t seed;
    uint32_t lfo;                   /* 16.16 over the sine */
    int32_t  flutter, flutter_to;
    int      flutter_n;
} hum_t;

#define RING        32              /* one-shot sounds waiting for the thread */
#define CMD_CLEAR   0xFF            /* silence everything (sound turned off)  */

static voice_t  s_v[VOICES];
static hum_t    s_scrape, s_roll;
static bool     s_open, s_on = true, s_tables;
static uint16_t s_ring[RING];       /* id << 8 | n */
static uint32_t s_head, s_tail;     /* written by the game, by the thread */
static volatile bool s_running, s_done;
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
    return (uint32_t)hz * 1049u;            /* 2^24 / 16000 */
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

static void tone_(int hz, int hz_end, int ms, int amp, int attack_ms, int delay_ms, bool wood)
{
    voice_t *v = voice_get();
    memset(v, 0, sizeof(*v));
    v->kind = V_TONE;
    v->wood = wood;
    v->dur = ms * RATE / 1000;
    v->amp = amp;
    v->attack = attack_ms * RATE / 1000;
    v->step = hz_step(hz);
    v->step_end = hz_step(hz_end);
    v->t = -(delay_ms * RATE / 1000);
}

static void tone(int hz, int hz_end, int ms, int amp, int attack_ms, int delay_ms)
{
    tone_(hz, hz_end, ms, amp, attack_ms, delay_ms, false);
}

static void bar(int hz, int ms, int amp, int delay_ms)
{
    tone_(hz, hz, ms, amp, 1, delay_ms, true);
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
        if (v->wood) {
            /* The fourth harmonic, gone in the first fifth of the note. */
            v->phase4 += st * 4u;
            int32_t f4 = 256 - k * 5;
            if (f4 > 0) s = (s * 3 + ((s_sin[(v->phase4 >> 16) & 255] * f4) >> 8) * 2) / 5;
        }
    }
    v->t++;
    if (v->t >= v->dur) v->kind = V_OFF;
    return (s * e) >> 15;
}

static inline int32_t white(uint32_t *seed)
{
    *seed ^= *seed << 13;
    *seed ^= *seed >> 17;
    *seed ^= *seed << 5;
    return (int32_t)(*seed & 0xFFFF) - 32768;
}

/* Wood on wood: a band of noise, its level fluttering with the grain. */
static int32_t scrape_sample(hum_t *h)
{
    h->level += (h->target - h->level) * 0.004f;
    if (h->level < 0.002f) return 0;
    if (--h->flutter_n <= 0) {
        h->flutter_n = 40 + (int)(rnd() % 90);
        h->flutter_to = 600 + (int32_t)(rnd() % 424);
    }
    h->flutter += (h->flutter_to - h->flutter) >> 5;
    int32_t n = white(&h->seed);
    int32_t k = 40 + (int32_t)(h->level * 60.0f);
    h->lp1 += ((n - h->lp1) * k) >> 8;
    h->lp2 += ((h->lp1 - h->lp2) * k) >> 8;
    int32_t s = h->lp2 - h->hp;
    h->hp += (h->lp2 - h->hp) >> 3;
    int32_t amp = (int32_t)(h->level * 4000.0f);
    return ((s * amp) >> 13) * h->flutter >> 10;
}

/* The ball: rumble, hiss and the beat of its turning. */
static int32_t roll_sample(hum_t *h)
{
    h->level += (h->target - h->level) * 0.003f;
    if (h->level < 0.002f) return 0;
    float v = h->level;
    int32_t n = white(&h->seed);
    int32_t k1 = 10 + (int32_t)(v * 26.0f);
    h->lp1 += ((n - h->lp1) * k1) >> 8;
    h->lp2 += ((h->lp1 - h->lp2) * k1) >> 8;
    int32_t rumble = h->lp2 * 3;
    int32_t hiss = n - h->hp;
    h->hp += (n - h->hp) >> 2;
    hiss = (hiss * (int32_t)(v * v * 256.0f)) >> 8;
    /* It turns some six to thirty times a second. */
    h->lfo += hz_step(6 + (int)(v * 24.0f));
    int32_t beat = 1024 - ((s_sin[(h->lfo >> 16) & 255] + 32768) >> 7) / 3;
    int32_t s = rumble + (hiss >> 3);
    int32_t amp = (int32_t)(v * 11000.0f);
    return (((s * amp) >> 15) * beat) >> 10;
}

static void start_sound(int id, int n);

/* Posts a command for the thread; dropped if the ring is full. */
static void post(int id, int n)
{
    uint32_t h = __atomic_load_n(&s_head, __ATOMIC_RELAXED);
    uint32_t t = __atomic_load_n(&s_tail, __ATOMIC_ACQUIRE);
    if (h - t >= RING) return;
    s_ring[h % RING] = (uint16_t)((id << 8) | (n & 0xFF));
    __atomic_store_n(&s_head, h + 1, __ATOMIC_RELEASE);
}

static void take_commands(void)
{
    uint32_t t = __atomic_load_n(&s_tail, __ATOMIC_RELAXED);
    uint32_t h = __atomic_load_n(&s_head, __ATOMIC_ACQUIRE);
    while (t != h) {
        uint16_t c = s_ring[t % RING];
        t++;
        int id = c >> 8;
        if (id == CMD_CLEAR) {
            memset(s_v, 0, sizeof(s_v));
        } else {
            start_sound(id, c & 0xFF);
        }
    }
    __atomic_store_n(&s_tail, t, __ATOMIC_RELEASE);
}

static void fill(void)
{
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
        mix += scrape_sample(&s_scrape);
        mix += roll_sample(&s_roll);
        if (mix > 32767) mix = 32767;
        if (mix < -32767) mix = -32767;
        s_buf[i] = (int16_t)mix;
    }
    aos_hal_spk_write(s_buf, need);
}

static void audio_main(void *arg)
{
    (void)arg;
    while (s_running) {
        take_commands();
        fill();
        aos_hal_sleep_ms(10);
    }
    s_done = true;
}

void cc_snd_open(void)
{
    if (s_open) return;
    if (!s_tables) {
        for (int i = 0; i < 256; i++) {
            s_sin[i] = (int16_t)(sinf((float)i * (6.2831853f / 256.0f)) * 32767.0f);
        }
        s_tables = true;
    }
    memset(s_v, 0, sizeof(s_v));
    memset(&s_scrape, 0, sizeof(s_scrape));
    memset(&s_roll, 0, sizeof(s_roll));
    s_scrape.seed = 0x1234567u;
    s_roll.seed = 0x7654321u;
    s_scrape.flutter = 800;
    s_head = s_tail = 0;
    if (!aos_hal_spk_open(RATE)) {
        aos_hal_log("cauce", "no speaker stream: beeps");
        return;
    }
    s_running = true;
    s_done = false;
    if (!aos_hal_thread_start("cc_snd", audio_main, NULL, 4096, 5)) {
        aos_hal_log("cauce", "no sound thread: beeps");
        s_running = false;
        aos_hal_spk_close();
        return;
    }
    s_open = true;
}

void cc_snd_close(void)
{
    if (s_open) {
        /* The thread has to be gone before the .so can be: wait for it. */
        s_running = false;
        for (int i = 0; i < 200 && !s_done; i++) aos_hal_sleep_ms(5);
        if (!s_done) aos_hal_log("cauce", "the sound thread did not stop");
        aos_hal_spk_close();
    }
    s_open = false;
    memset(s_v, 0, sizeof(s_v));
    s_scrape.target = s_scrape.level = 0;
    s_roll.target = s_roll.level = 0;
}

void cc_snd_enable(bool on)
{
    s_on = on;
    if (!on) {
        s_scrape.target = s_roll.target = 0;
        if (s_open) post(CMD_CLEAR, 0);
    }
}

bool cc_snd_enabled(void)
{
    return s_on;
}

void cc_snd_scrape(float speed)
{
    s_scrape.target = s_on ? (speed < 0 ? 0 : (speed > 1 ? 1 : speed)) : 0;
}

void cc_snd_roll(float speed)
{
    s_roll.target = s_on ? (speed < 0 ? 0 : (speed > 1 ? 1 : speed)) : 0;
}

/* A major pentatonic from C, two octaves and a bit */
static const int PENTA[12] = { 523, 587, 659, 784, 880, 1047, 1175, 1319, 1568, 1760, 2093, 2349 };

void cc_snd_play(cc_snd_t id, int n)
{
    if (!s_on) return;
    if (!s_open) {
        switch (id) {
        case CC_SND_KNOCK:   aos_hal_beep(420, 10); break;
        case CC_SND_BLOCKED: aos_hal_beep(140, 25); break;
        case CC_SND_DROP:    aos_hal_beep(330, 40); break;
        case CC_SND_STAR:    aos_hal_beep(PENTA[5 + (n % 5)], 60); break;
        case CC_SND_WIN:     aos_hal_beep(1319, 60); aos_hal_beep(1760, 90); break;
        default: break;
        }
        return;
    }
    post(id, n);
}

/* On the thread: the voices a sound is made of. */
static void start_sound(int id, int n)
{
    switch (id) {
    case CC_SND_KNOCK: {
        /* A hollow wooden tock, each a little different. */
        int f = 260 + (int)(rnd() % 70);
        tone(f, f - 40, 55, 6500, 1, 0);
        tone(f * 3 + 40, f * 3, 25, 2200, 0, 0);
        noise(9, 5200, 0, 150, true, 0);
        break;
    }
    case CC_SND_BLOCKED:
        tone(150, 120, 50, 6000, 1, 0);
        noise(14, 3800, 0, 60, false, 0);
        break;
    case CC_SND_SEAM:
        noise(5, 1800 + n * 30, 0, 170, true, 0);
        tone(1400 + (int)(rnd() % 300), 1300, 8, 500 + n * 10, 0, 0);
        break;
    case CC_SND_LEAVE:
        tone(700, 520, 40, 3000, 1, 0);
        noise(10, 2500, 0, 120, true, 0);
        break;
    case CC_SND_DROP:
        /* The clunk on the brass, the ball rattling down the hole, and the
         * thud at the bottom. */
        tone(1900, 1760, 70, 3600, 0, 0);
        tone(2870, 2800, 50, 1600, 0, 0);
        noise(18, 6500, 0, 180, true, 0);
        tone(2300, 2250, 22, 2400, 0, 95);
        noise(8, 3000, 0, 190, true, 95);
        tone(2550, 2500, 18, 1700, 0, 170);
        noise(6, 2000, 0, 200, true, 170);
        tone(2750, 2700, 14, 1100, 0, 225);
        tone(95, 70, 160, 9000, 3, 300);
        noise(40, 5000, 2, 30, false, 300);
        break;
    case CC_SND_STAR: {
        int i = 5 + (n % 3) * 2;
        bar(PENTA[i], 420, 7000, 0);
        bar(PENTA[i] * 2, 300, 2000, 10);
        noise(40, 1600, 0, 230, true, 0);
        break;
    }
    case CC_SND_WIN: {
        /* A marimba run up the scale and a chord to land on. */
        static const int NOTES[] = { 523, 659, 784, 1047, 1319, 1568 };
        for (int i = 0; i < 6; i++) bar(NOTES[i], 260, 6200, i * 85);
        bar(1047, 900, 5200, 560);
        bar(1319, 900, 4200, 560);
        bar(1568, 900, 4200, 560);
        bar(262, 900, 5200, 560);
        break;
    }
    case CC_SND_TAP:
        tone(900, 840, 28, 2600, 0, 0);
        noise(8, 2400, 0, 160, true, 0);
        break;
    case CC_SND_UNDO:
        noise(90, 3200, 70, 70, true, 0);
        tone(310, 290, 45, 4200, 1, 85);
        break;
    default:
        break;
    }
}
