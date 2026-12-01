/*
 * GOLFITO - the sounds (see gt_snd.h)
 *
 * Voices of filtered noise or of a sine (with its octave or a vibrato if
 * asked) that glides between two pitches, each with a quick attack and a
 * squared decay, summed in 32 bits and clipped; and three continuous
 * channels: the roll (noise through a low pass, as loud as the ball is
 * fast), the hum (two low sines) and the surf (noise swelling and ebbing).
 * The ambience is a little score the mixer plays to itself on its own
 * clock. Every sound is made here; nothing is recorded.
 */
#include "gt_snd.h"

#include "aos_hal.h"
#include "gt_mem.h"
#include "gt_theme.h"

#include <math.h>
#include <string.h>

#define RATE      16000
#define TARGET    960               /* samples kept queued: 60 ms */
#define PERIOD_MS 8
#define VOICES    32

enum { V_OFF = 0, V_NOISE, V_TONE };

typedef struct {
    uint8_t kind, octave;
    int32_t t, dur;                 /* samples; t < 0 waits */
    int32_t amp, attack;
    uint32_t phase, step, step_end; /* 16.16 over a 256-entry sine */
    uint32_t vib_ph, vib_step;
    int32_t vib_depth;              /* in step units >> 8 */
    int32_t lp, lp_k, hp;
    uint8_t hp_on;
    uint32_t seed;
} voice_t;

static voice_t *s_v;
static int16_t *s_buf;
static int16_t  s_sin[256];
static bool     s_tables, s_open, s_on = true, s_paused;
static void    *s_mx;
static uint32_t s_rng = 0x2545F491u;
static int      s_theme = -1;
static int      s_roll_goal, s_hum_goal;
static int32_t  s_roll, s_hum;          /* x256 */
static int32_t  s_roll_lp, s_surf_lp, s_crowd_lp;
static uint32_t s_hum_ph1, s_hum_ph2;
static uint32_t s_clock;                /* samples since open */
static uint32_t s_next_amb;
static int      s_tune;                 /* the fair's organ: where it is */
static uint32_t s_last_ms;

static volatile bool s_thread, s_quit, s_done;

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
    for (int i = 0; i < VOICES; i++)
        if (s_v[i].kind == V_OFF) return &s_v[i];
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

static voice_t *tone(int hz, int hz_end, int ms, int amp, int attack_ms, int delay_ms)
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
    return v;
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
    int32_t e = env(v), s;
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
        if (v->vib_step) {
            v->vib_ph += v->vib_step;
            st += (uint32_t)((s_sin[(v->vib_ph >> 16) & 255] * v->vib_depth) >> 15);
        }
        v->phase += st;
        s = s_sin[(v->phase >> 16) & 255];
        if (v->octave) s = (s * 3 + s_sin[(v->phase >> 15) & 255] * 2) / 5;
    }
    v->t++;
    if (v->t >= v->dur) v->kind = V_OFF;
    return (s * e) >> 15;
}

/* ---- the sounds ------------------------------------------------------------------------------------- */

static const int PENTA[10] = { 523, 587, 659, 784, 880, 1047, 1175, 1319, 1568, 1760 };

static void bell(int hz, int ms, int amp, int delay)
{
    voice_t *v = tone(hz, hz, ms, amp, 2, delay);
    v->octave = 1;
    tone(hz * 3, hz * 3, ms / 3, amp / 5, 1, delay);
}

static void clap_burst(int n, int span_ms, int amp)
{
    for (int i = 0; i < n; i++) {
        int at = (int)(rnd() % (uint32_t)span_ms);
        int a = amp * (60 + (int)(rnd() % 40)) / 100;
        noise(14 + (int)(rnd() % 10), a, 0, 150 + (int)(rnd() % 80), true, at);
    }
}

static void start_sound(int id, int v)
{
    if (v < 5) v = 5;
    if (v > 100) v = 100;
    switch (id) {
    case GT_S_PUTT:
        /* the putter on the ball: a hollow knock and a click */
        noise(10, 3000 + v * 70, 0, 200, true, 0);
        tone(900 + v * 4, 500, 40, 2400 + v * 40, 1, 0);
        tone(240, 180, 70, 1800 + v * 30, 2, 0);
        break;
    case GT_S_WALL: {
        int hz = 300 + (int)(rnd() % 80);
        switch (s_theme) {
        case GT_TH_SPACE: hz = 700; break;
        case GT_TH_CANDY: hz = 520; break;
        case GT_TH_JUNGLE: hz = 220; break;
        default: break;
        }
        noise(12, 1200 + v * 55, 0, 160, true, 0);
        tone(hz, hz * 3 / 4, 50 + v / 2, 800 + v * 45, 1, 0);
        if (s_theme == GT_TH_SPACE) tone(1800, 1700, 60, 300 + v * 10, 1, 0);
        break;
    }
    case GT_S_MOVER:
        noise(16, 2200 + v * 40, 0, 120, true, 0);
        tone(160, 120, 90, 2200 + v * 30, 2, 0);
        break;
    case GT_S_BUMPER:
        /* a spring: up and back with a bell */
        tone(420, 980, 70, 4200, 2, 0);
        tone(980, 600, 140, 2600, 2, 60);
        bell(1568, 260, 2200, 0);
        break;
    case GT_S_CUP:
        /* the ball rattles round the cup and drops in */
        for (int i = 0; i < 4; i++) noise(8, 3800 - i * 600, 0, 210, true, i * 34 - i * i * 3);
        tone(190, 120, 160, 5200, 2, 120);
        noise(40, 2400, 2, 60, false, 120);
        break;
    case GT_S_LIP:
        noise(8, 2600, 0, 220, true, 0);
        noise(8, 1800, 0, 220, true, 40);
        tone(700, 400, 50, 1200, 1, 0);
        break;
    case GT_S_SPLASH:
        noise(260, 7200, 4, 90, false, 0);
        noise(120, 4200, 0, 200, true, 0);
        for (int i = 0; i < 5; i++) tone(300 + (int)(rnd() % 400), 1200 + (int)(rnd() % 600), 40, 1500, 2, 120 + i * 60);
        break;
    case GT_S_VOID:
        tone(900, 80, 900, 4200, 10, 0);
        noise(500, 1800, 50, 40, false, 0);
        break;
    case GT_S_SAND:
        noise(160, 3200, 10, 140, true, 0);
        noise(90, 1800, 0, 60, false, 20);
        break;
    case GT_S_PORTAL:
        tone(300, 1800, 260, 3600, 8, 0);
        tone(450, 2700, 260, 1800, 8, 30);
        bell(2093, 300, 1600, 220);
        break;
    case GT_S_BOOST:
        noise(220, 3800, 30, 70, false, 0);
        tone(200, 900, 220, 2200, 20, 0);
        break;
    case GT_S_CLAP:
        clap_burst(40 + v / 2, 1300 + v * 10, 3600);
        noise(1400, 900, 300, 25, false, 0);
        break;
    case GT_S_FANFARE: {
        static const int N[] = { 523, 659, 784, 1047 };
        for (int i = 0; i < 4; i++) bell(N[i], i == 3 ? 700 : 220, 4400, i * 110);
        tone(262, 262, 700, 1800, 10, 330);
        break;
    }
    case GT_S_ACE: {
        static const int N[] = { 523, 659, 784, 1047, 1319, 1047, 1568, 2093 };
        static const int AT[] = { 0, 90, 180, 270, 380, 470, 560, 700 };
        for (int i = 0; i < 8; i++) bell(N[i], i == 7 ? 1000 : 240, 4600, AT[i]);
        tone(262, 262, 1100, 2200, 10, 560);
        tone(392, 392, 1100, 1600, 10, 560);
        clap_burst(90, 2600, 3800);
        break;
    }
    case GT_S_BOGEY:
        tone(392, 370, 220, 2600, 6, 0);
        tone(330, 300, 380, 2600, 6, 200);
        break;
    case GT_S_TAP:
        noise(8, 2600, 0, 200, true, 0);
        tone(1400, 1400, 18, 1600, 1, 0);
        break;
    case GT_S_STAR:
        bell(PENTA[5 + (v % 5)], 420, 5200, 0);
        noise(40, 1200, 0, 230, true, 0);
        break;
    case GT_S_TURN:
        bell(784, 160, 2600, 0);
        bell(1047, 260, 2600, 110);
        break;
    case GT_S_WHOOSH:
        noise(380, 3000, 140, 50, false, 0);
        break;
    default:
        break;
    }
}

/* the course's little score, on the mixer's clock */
static void ambience_tick(void)
{
    if (s_theme < 0 || (int32_t)(s_clock - s_next_amb) < 0) return;
    uint32_t ms = RATE / 1000;
    switch (s_theme) {
    case GT_TH_BEACH: {
        /* a gull now and then */
        int hz = 1400 + (int)(rnd() % 300);
        voice_t *v = tone(hz, hz - 400, 380, 1300, 30, 0);
        v->vib_step = hz_step(9);
        v->vib_depth = 2000;
        if (rnd() & 1) {
            v = tone(hz + 100, hz - 300, 300, 1000, 30, 430);
            v->vib_step = hz_step(10);
            v->vib_depth = 2000;
        }
        s_next_amb = s_clock + (5000 + rnd() % 7000) * ms;
        break;
    }
    case GT_TH_CANDY: {
        /* a music box */
        int n = (int)(rnd() % 10);
        bell(PENTA[n] * 2, 700, 900 + (int)(rnd() % 400), 0);
        if ((rnd() & 3) == 0) bell(PENTA[(n + 2) % 10] * 2, 700, 700, 230);
        s_next_amb = s_clock + (380 + rnd() % 600) * ms;
        break;
    }
    case GT_TH_JUNGLE: {
        int base = 2400 + (int)(rnd() % 1400);
        int k = 2 + (int)(rnd() % 3);
        for (int i = 0; i < k; i++) tone(base, base + 900, 60, 900, 4, i * 110);
        if ((rnd() % 5) == 0) {
            tone(90, 70, 220, 2400, 4, 300);
            tone(90, 70, 220, 1600, 4, 560);
        }
        s_next_amb = s_clock + (1600 + rnd() % 2600) * ms;
        break;
    }
    case GT_TH_SPACE: {
        int hz = 900 + (int)(rnd() % 4) * 300;
        tone(hz, hz, 70, 900, 2, 0);
        tone(hz * 3 / 2, hz * 3 / 2, 70, 700, 2, 110);
        if (rnd() & 1) noise(300, 500, 50, 230, true, 300);
        s_next_amb = s_clock + (2800 + rnd() % 3000) * ms;
        break;
    }
    case GT_TH_FAIR: {
        /* a waltz on the organ: one beat at a time */
        static const int8_t MEL[24] = { 0, 4, 7, 4, 2, 5, 9, 5, 4, 7, 11, 7, 0, 4, 7, 12, 11, 9, 7, 5, 4, 2, -1, -1 };
        static const int SEMI[13] = { 523, 554, 587, 622, 659, 698, 740, 784, 831, 880, 932, 988, 1047 };
        int b = s_tune % 24;
        if (MEL[b] >= 0) {
            voice_t *v = tone(SEMI[MEL[b]], SEMI[MEL[b]], 300, 900, 8, 0);
            v->octave = 1;
            v->vib_step = hz_step(6);
            v->vib_depth = 400;
        }
        if (b % 3 == 0) tone(131 + (b / 6 % 2) * 65, 131 + (b / 6 % 2) * 65, 200, 900, 4, 0);
        else tone(262, 262, 110, 400, 2, 0);
        s_tune++;
        s_next_amb = s_clock + 330 * ms;
        break;
    }
    case GT_TH_REEF: {
        int k = 1 + (int)(rnd() % 3);
        for (int i = 0; i < k; i++) tone(500 + (int)(rnd() % 400), 1400 + (int)(rnd() % 700), 35, 900, 2, i * 70);
        if ((rnd() % 9) == 0) {
            voice_t *v = tone(320, 190, 2200, 1100, 400, 200);
            v->vib_step = hz_step(3);
            v->vib_depth = 900;
        }
        s_next_amb = s_clock + (500 + rnd() % 1300) * ms;
        break;
    }
    }
}

/* ---- the mixer ---------------------------------------------------------------------------------------- */

static uint32_t s_noise_seed = 0x1234567u;

static inline int32_t white(void)
{
    s_noise_seed ^= s_noise_seed << 13;
    s_noise_seed ^= s_noise_seed >> 17;
    s_noise_seed ^= s_noise_seed << 5;
    return (int32_t)(s_noise_seed & 0xFFFF) - 32768;
}

static void fill(void)
{
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    int cap = (int)(now - s_last_ms) * (RATE / 1000) + RATE / 50;
    s_last_ms = now;
    int need = TARGET - aos_hal_spk_queued();
    if (need > cap) need = cap;
    if (need <= 0) return;
    if (need > TARGET) need = TARGET;
    aos_hal_mutex_lock(s_mx);
    if (s_paused) {
        memset(s_buf, 0, sizeof(int16_t) * (size_t)need);
        s_clock += (uint32_t)need;
        aos_hal_mutex_unlock(s_mx);
        aos_hal_spk_write(s_buf, need);
        return;
    }
    for (int i = 0; i < need; i++) {
        if ((i & 63) == 0) {
            ambience_tick();
            s_roll += ((s_roll_goal << 8) - s_roll) >> 4;
            s_hum += ((s_hum_goal << 8) - s_hum) >> 5;
        }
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
        int32_t n = white();
        /* the ball rolling: a low rumble */
        if (s_roll > 256) {
            s_roll_lp += ((n - s_roll_lp) * 18) >> 8;
            mix += (s_roll_lp * (s_roll >> 8)) / 900;
        }
        /* a magnet's hum, or the station's */
        int32_t hum = s_hum >> 8;
        if (s_theme == GT_TH_SPACE && hum < 14) hum = 14;
        if (hum > 0) {
            s_hum_ph1 += hz_step(55);
            s_hum_ph2 += hz_step(83);
            mix += ((s_sin[(s_hum_ph1 >> 16) & 255] + s_sin[(s_hum_ph2 >> 16) & 255]) * hum) / 900;
        }
        /* the surf, the crowd, the insects */
        if (s_theme == GT_TH_BEACH) {
            s_surf_lp += ((n - s_surf_lp) * 10) >> 8;
            uint32_t p = (s_clock * 2u) / 7u;      /* a swell every ~7 s */
            int32_t sw = s_sin[(p >> 8) & 255];
            int32_t a = 900 + ((sw * sw) >> 18);
            mix += (s_surf_lp * a) >> 13;
        } else if (s_theme == GT_TH_FAIR) {
            s_crowd_lp += ((n - s_crowd_lp) * 14) >> 8;
            mix += s_crowd_lp >> 5;
        } else if (s_theme == GT_TH_JUNGLE) {
            int32_t tr = s_sin[(s_clock >> 5) & 255];
            int32_t hp = n - s_crowd_lp;
            s_crowd_lp += (n - s_crowd_lp) >> 1;
            mix += (hp * (600 + (tr >> 6))) >> 17;
        } else if (s_theme == GT_TH_REEF) {
            s_surf_lp += ((n - s_surf_lp) * 4) >> 8;
            mix += s_surf_lp >> 4;
        }
        if (mix > 32767) mix = 32767;
        if (mix < -32767) mix = -32767;
        s_buf[i] = (int16_t)mix;
        s_clock++;
    }
    aos_hal_mutex_unlock(s_mx);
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

void gt_snd_open(void)
{
    if (s_open) return;
    if (s_thread) {
        aos_hal_log("golfito", "the old mixer is still running: no sound");
        return;
    }
    if (!s_tables) {
        for (int i = 0; i < 256; i++) s_sin[i] = (int16_t)(sinf((float)i * (6.2831853f / 256.0f)) * 32767.0f);
        s_tables = true;
    }
    if (!s_mx) s_mx = aos_hal_mutex_create();
    if (!s_v) s_v = (voice_t *)GT_MALLOC(sizeof(voice_t) * VOICES);
    if (!s_buf) s_buf = (int16_t *)GT_MALLOC(sizeof(int16_t) * TARGET);
    if (!s_v || !s_buf || !s_mx) {
        aos_hal_log("golfito", "no memory for the sound");
        return;
    }
    memset(s_v, 0, sizeof(voice_t) * VOICES);
    s_open = aos_hal_spk_open(RATE);
    if (!s_open) {
        aos_hal_log("golfito", "no speaker stream");
        return;
    }
    s_last_ms = (uint32_t)aos_hal_uptime_ms();
    s_quit = false;
    s_done = false;
    s_paused = false;
    /* above LVGL (4), level with the player: it sleeps between blocks */
    s_thread = aos_hal_thread_start("gt_snd", mixer_main, NULL, 4096, 5);
    if (!s_thread) {
        aos_hal_log("golfito", "no mixer thread: no sound");
        aos_hal_spk_close();
        s_open = false;
    }
}

void gt_snd_close(void)
{
    if (s_thread) {
        s_quit = true;
        for (int i = 0; i < 200 && !s_done; i++) aos_hal_sleep_ms(5);
        if (!s_done) {
            aos_hal_log("golfito", "the mixer did not stop");
            s_open = false;
            return;
        }
        s_thread = false;
    }
    if (s_open) aos_hal_spk_close();
    s_open = false;
    GT_FREE(s_v);
    GT_FREE(s_buf);
    s_v = NULL;
    s_buf = NULL;
}

void gt_snd_enable(bool on)
{
    s_on = on;
    if (!on && s_open) {
        aos_hal_mutex_lock(s_mx);
        memset(s_v, 0, sizeof(voice_t) * VOICES);
        aos_hal_mutex_unlock(s_mx);
    }
}

bool gt_snd_enabled(void)
{
    return s_on;
}

void gt_snd_play(int id, int v)
{
    if (!s_on || !s_open) return;
    aos_hal_mutex_lock(s_mx);
    start_sound(id, v);
    aos_hal_mutex_unlock(s_mx);
}

void gt_snd_ambience(int theme)
{
    if (!s_mx) return;
    aos_hal_mutex_lock(s_mx);
    s_theme = s_on ? theme : -1;
    s_next_amb = s_clock + RATE;
    s_tune = 0;
    aos_hal_mutex_unlock(s_mx);
}

void gt_snd_roll(int level)
{
    s_roll_goal = s_on ? level : 0;
}

void gt_snd_hum(int level)
{
    s_hum_goal = s_on ? level : 0;
}

void gt_snd_pause(bool on)
{
    s_paused = on;
}
