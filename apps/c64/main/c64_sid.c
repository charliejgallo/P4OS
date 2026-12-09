/*
 * P4OS - Commodore 64: the SID, a sample at a time.
 *
 * The chip is clocked in steps of a whole output sample (about 22 cycles
 * at 44.1 kHz), not cycle by cycle: each voice's 24-bit phase moves by
 * frequency x cycles, the noise register shifts as many times as its clock
 * bit rose, and the envelope's rate counter runs the cycles through, with
 * the real chip's periods for each rate and the exponential steps of the
 * decay and release. Hard sync and ring modulation happen at the step's
 * end; the waveforms played together are the AND of each (the real chip's
 * are a little different, quieter in places). The filter is a state-
 * variable filter in float, with the cutoff curve of each model; the
 * 6581's master volume has its DC offset, so the digitized sound some
 * programs play through the volume register is heard.
 *
 * The sound is made up to the clock whenever a register is written or the
 * frame ends (c64_sid_catch_up), so changes land within a sample.
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2", "jump-tables", "tree-switch-conversion")
#endif

#include "c64.h"

#include <math.h>
#include <string.h>

enum { ATTACK, DECAY_SUSTAIN, RELEASE };

static const uint16_t RATE[16] = { 9, 32, 63, 95, 149, 220, 267, 313, 392, 977, 1954, 3126, 3907,
                                   11720, 19532, 31251 };

static uint8_t exp_period_for(uint8_t env)
{
    if (env >= 0x5D) return 1;
    if (env >= 0x36) return 2;
    if (env >= 0x1A) return 4;
    if (env >= 0x0E) return 8;
    if (env >= 0x06) return 16;
    if (env > 0) return 30;
    return 1;
}

static void env_tick(c64_voice_t *v)
{
    if (v->state != ATTACK) {
        if (++v->exp_cnt < v->exp_period) return;
    }
    v->exp_cnt = 0;
    if (v->hold_zero) return;
    switch (v->state) {
    case ATTACK:
        v->env++;
        if (v->env == 0xFF) v->state = DECAY_SUSTAIN;
        break;
    case DECAY_SUSTAIN:
        if (v->env != (uint8_t)((v->sr >> 4) * 0x11)) v->env--;
        break;
    default:
        v->env--;
        break;
    }
    v->exp_period = exp_period_for(v->env);
    if (v->env == 0) v->hold_zero = 1;
}

static void env_clock(c64_voice_t *v, uint32_t n)
{
    unsigned r = v->state == ATTACK ? v->ad >> 4 : v->state == DECAY_SUSTAIN ? v->ad & 15 : v->sr & 15;
    uint32_t period = RATE[r];
    uint32_t cnt = v->rate_cnt + n;
    if (cnt >= period * 4u + n) cnt = period;      /* the period fell under the count */
    while (cnt >= period) {
        cnt -= period;
        env_tick(v);
    }
    v->rate_cnt = (uint16_t)cnt;
}

static uint8_t noise_bits(uint32_t r)
{
    return (uint8_t)(((r >> 15) & 0x80) | ((r >> 14) & 0x40) | ((r >> 11) & 0x20) | ((r >> 9) & 0x10) |
                     ((r >> 8) & 0x08) | ((r >> 5) & 0x04) | ((r >> 3) & 0x02) | ((r >> 2) & 0x01));
}

/* The 12-bit output of a voice; 'src' is the voice that modulates it. */
static uint32_t wave(const c64_voice_t *v, const c64_voice_t *src)
{
    uint8_t w = v->ctrl >> 4;
    if (!w) return 0x800;
    uint32_t out = 0xFFF;
    if (w & 1) {
        uint32_t acc = v->acc;
        uint32_t msb = (v->ctrl & 4) ? (acc ^ src->acc) & 0x800000 : acc & 0x800000;
        out &= ((msb ? ~acc : acc) >> 11) & 0xFFF;
    }
    if (w & 2) out &= v->acc >> 12;
    if (w & 4) out &= ((v->ctrl & 8) || (v->acc >> 12) >= v->pw) ? 0xFFF : 0;
    if (w & 8) out &= (uint32_t)v->noise_out << 4;
    return out;
}

static void filter_coefs(c64_t *m)
{
    c64_sid_t *s = &m->sid;
    float fc;
    float x = s->fc / 2048.0f;
    if (s->model == C64_SID_8580) {
        fc = 30.0f + 12000.0f * x;
    } else {
        fc = 200.0f + 17800.0f * x * x * sqrtf(x);
    }
    float w = 2.0f * 3.14159265f * fc / (float)m->audio_rate;
    if (w > 1.2f) w = 1.2f;
    s->w0 = w;
    float res = (float)(s->res_filt >> 4) / 15.0f;
    float q = 0.707f + (s->model == C64_SID_8580 ? 2.2f : 1.6f) * res;
    s->q = 1.0f / q;
}

void c64_sid_rate(c64_t *m)
{
    uint32_t clock = m->model == C64_NTSC ? C64_NTSC_CLOCK : C64_PAL_CLOCK;
    m->sample_cycles = (uint32_t)(((uint64_t)clock << 16) / m->audio_rate);
    filter_coefs(m);
}

void c64_sid_reset(c64_sid_t *s, int model)
{
    uint32_t clk = s->clk;
    memset(s, 0, sizeof *s);
    s->clk = clk;
    s->model = (uint8_t)model;
    for (int i = 0; i < 3; i++) {
        s->v[i].lfsr = 0x7FFFF8;
        s->v[i].state = RELEASE;
        s->v[i].hold_zero = 1;
        s->v[i].exp_period = 1;
        s->v[i].noise_out = noise_bits(0x7FFFF8);
    }
}

static void step(c64_t *m, uint32_t n)
{
    c64_sid_t *s = &m->sid;
    for (int i = 0; i < 3; i++) {
        c64_voice_t *v = &s->v[i];
        v->msb_rose = 0;
        if (v->ctrl & 8) continue;                  /* test: the phase held at 0 */
        uint32_t old = v->acc;
        uint32_t d = (uint32_t)v->freq * n;
        uint32_t nw = old + d;
        uint32_t shifts = ((old + d + 0x80000) >> 20) - ((old + 0x80000) >> 20);
        if (shifts > 8) shifts = 8;
        while (shifts--) {
            uint32_t b = ((v->lfsr >> 22) ^ (v->lfsr >> 17)) & 1;
            v->lfsr = ((v->lfsr << 1) | b) & 0x7FFFFF;
        }
        v->noise_out = noise_bits(v->lfsr);
        v->msb_rose = !(old & 0x800000) && (nw & 0x800000);
        v->acc = nw & 0xFFFFFF;
    }
    for (int i = 0; i < 3; i++) {
        c64_voice_t *v = &s->v[i];
        const c64_voice_t *src = &s->v[(i + 2) % 3];
        if ((v->ctrl & 2) && src->msb_rose) v->acc = 0;
        env_clock(v, n);
    }
}

static int16_t sample(c64_t *m)
{
    c64_sid_t *s = &m->sid;
    float direct = 0, filt = 0;
    for (int i = 0; i < 3; i++) {
        c64_voice_t *v = &s->v[i];
        int32_t o = ((int32_t)wave(v, &s->v[(i + 2) % 3]) - 0x800) * v->env;
        if (s->res_filt & (1 << i)) filt += (float)o;
        else if (i != 2 || !(s->mode_vol & 0x80)) direct += (float)o;
    }
    float hp = filt - s->lp - s->q * s->bp;
    s->bp += s->w0 * hp;
    s->lp += s->w0 * s->bp;
    float out = direct;
    uint8_t mode = s->mode_vol;
    if (mode & 0x10) out += s->lp;
    if (mode & 0x20) out += s->bp;
    if (mode & 0x40) out += hp;
    float bias = s->model == C64_SID_8580 ? 20000.0f : 260000.0f;
    out = (out + bias) * (float)(mode & 15) * (1.0f / 15.0f);
    /* without the constant part */
    float y = out - s->dc_x + 0.9985f * s->dc_y;
    s->dc_x = out;
    s->dc_y = y;
    y *= 1.0f / 40.0f;
    if (y > 32767.0f) y = 32767.0f;
    if (y < -32767.0f) y = -32767.0f;
    return (int16_t)y;
}

void c64_sid_catch_up(c64_t *m)
{
    c64_sid_t *s = &m->sid;
    uint32_t avail = m->clk - s->clk;
    if ((int32_t)avail <= 0) return;
    for (;;) {
        uint32_t acc = s->frac + m->sample_cycles;
        uint32_t n = acc >> 16;
        if (n > avail) break;
        s->frac = acc & 0xFFFF;
        avail -= n;
        s->clk += n;
        step(m, n);
        if (m->audio_n < C64_AUDIO_MAX) m->audio[m->audio_n++] = sample(m);
    }
}

uint8_t c64_sid_read(c64_t *m, uint8_t r)
{
    c64_sid_t *s = &m->sid;
    switch (r) {
    case 0x19: case 0x1A:
        return 0xFF;
    case 0x1B:
        c64_sid_catch_up(m);
        return (uint8_t)(wave(&s->v[2], &s->v[1]) >> 4);
    case 0x1C:
        c64_sid_catch_up(m);
        return s->v[2].env;
    default:
        return s->bus;
    }
}

void c64_sid_write(c64_t *m, uint8_t r, uint8_t val)
{
    c64_sid_t *s = &m->sid;
    c64_sid_catch_up(m);
    s->bus = val;
    if (r < 21) {
        c64_voice_t *v = &s->v[r / 7];
        switch (r % 7) {
        case 0: v->freq = (uint16_t)((v->freq & 0xFF00) | val); break;
        case 1: v->freq = (uint16_t)((v->freq & 0xFF) | (val << 8)); break;
        case 2: v->pw = (uint16_t)((v->pw & 0xF00) | val); break;
        case 3: v->pw = (uint16_t)((v->pw & 0xFF) | ((val & 15) << 8)); break;
        case 4: {
            uint8_t old = v->ctrl;
            v->ctrl = val;
            if ((val & 1) && !(old & 1)) {
                v->state = ATTACK;
                v->hold_zero = 0;
            } else if (!(val & 1) && (old & 1)) {
                v->state = RELEASE;
            }
            if (val & 8) {
                v->acc = 0;
                v->lfsr = 0x7FFFF8;
            }
            break;
        }
        case 5: v->ad = val; break;
        default: v->sr = val; break;
        }
        return;
    }
    switch (r) {
    case 0x15:
        s->fc = (uint16_t)((s->fc & 0x7F8) | (val & 7));
        filter_coefs(m);
        break;
    case 0x16:
        s->fc = (uint16_t)((s->fc & 7) | (val << 3));
        filter_coefs(m);
        break;
    case 0x17:
        s->res_filt = val;
        filter_coefs(m);
        break;
    case 0x18:
        s->mode_vol = val;
        break;
    default:
        break;
    }
}
