/*
 * P4OS - DOS: an OPL2 (the AdLib's YM3812), of its own.
 *
 * Nine channels of two operators: the phase generator with its multiplier
 * and vibrato, the envelope as the chip steps it (the 8-step patterns of
 * each rate, 0.1875 dB units, key scaling of rate and level), the four
 * waveforms through the log-sine and exponent tables the chip uses,
 * feedback, FM and additive connection, tremolo, and the rhythm mode's
 * five drums from the noise generator and the hi-hat's phase bits. The
 * timers are xt_sound.c's.
 *
 * The chip runs at 49716 samples a second; this one makes samples at the
 * output's rate directly (the phase steps scaled to it) and steps the
 * envelopes at the chip's own rate. An operator that is silent costs
 * nothing.
 */
#ifndef __clang__
#pragma GCC optimize("O2")
#endif

#include "xt.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define OPL_RATE 49716

enum { EG_OFF, EG_ATTACK, EG_DECAY, EG_SUSTAIN, EG_RELEASE };

typedef struct {
    uint32_t phase, inc;
    uint16_t env;                   /* 0..511, 0.1875 dB a step */
    uint8_t  state;
    uint8_t  am, vib, egt, ksr, mult;
    uint8_t  ksl, tl, ar, dr, sl, rr, wave;
    uint16_t ksl_att;
    uint8_t  rof;
    bool     key;                   /* held by a note or a drum */
    int32_t  out, prev;
} op_t;

typedef struct {
    uint16_t fnum;
    uint8_t  block, fb, cnt;
    bool     key;
} ch_t;

struct xt_opl {
    int      rate;
    op_t     op[18];
    ch_t     ch[9];
    uint8_t  reg01, reg08, regbd;
    uint32_t eg_cnt, eg_acc;
    uint32_t lfo_am, lfo_vib;       /* counters */
    uint8_t  trem;                  /* the tremolo now, env units */
    int      vib_step;
    uint32_t noise;
    uint16_t logsin[256];
    uint16_t exprom[256];
    uint32_t scale;                 /* 49716 / rate, 16.16 */
};

/* the two operators of each channel, as slot numbers */
static const uint8_t CH_OP[9] = { 0, 1, 2, 6, 7, 8, 12, 13, 14 };
/* register offset -> slot */
static const int8_t SLOT[32] = { 0,  1,  2,  3,  4,  5,  -1, -1, 6,  7,  8,  9,  10, 11, -1, -1,
                                 12, 13, 14, 15, 16, 17, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
static const uint8_t MULT2[16] = { 1, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 20, 24, 24, 30, 30 };
static const uint8_t KSLROM[16] = { 0, 32, 40, 45, 48, 51, 53, 55, 56, 58, 59, 60, 61, 62, 63, 64 };
static const uint8_t KSLSHIFT[4] = { 8, 1, 2, 0 };
/* the envelope's increments: 8 steps for each pattern */
static const uint8_t EG_INC[15][8] = {
    { 0, 1, 0, 1, 0, 1, 0, 1 }, { 0, 1, 0, 1, 1, 1, 0, 1 }, { 0, 1, 1, 1, 0, 1, 1, 1 }, { 0, 1, 1, 1, 1, 1, 1, 1 },
    { 1, 1, 1, 1, 1, 1, 1, 1 }, { 1, 1, 1, 2, 1, 1, 1, 2 }, { 1, 2, 1, 2, 1, 2, 1, 2 }, { 1, 2, 2, 2, 1, 2, 2, 2 },
    { 2, 2, 2, 2, 2, 2, 2, 2 }, { 2, 2, 2, 4, 2, 2, 2, 4 }, { 2, 4, 2, 4, 2, 4, 2, 4 }, { 2, 4, 4, 4, 2, 4, 4, 4 },
    { 4, 4, 4, 4, 4, 4, 4, 4 }, { 8, 8, 8, 8, 8, 8, 8, 8 }, { 0, 0, 0, 0, 0, 0, 0, 0 },
};
/* the tremolo's triangle, 210 steps of 64 samples */
static uint8_t trem_at(uint32_t pos)
{
    pos %= 210;
    return (uint8_t)(pos < 105 ? pos : 210 - pos);
}

xt_opl_t *xt_opl_new(int rate)
{
    xt_opl_t *o = xt_alloc(sizeof *o);
    if (!o) return NULL;
    memset(o, 0, sizeof *o);
    o->rate = rate;
    o->scale = (uint32_t)(((uint64_t)OPL_RATE << 16) / (uint32_t)rate);
    for (int i = 0; i < 256; i++) {
        float s = sinf((i + 0.5f) * 3.14159265f / 512.0f);
        o->logsin[i] = (uint16_t)(-log2f(s) * 256.0f + 0.5f);
        o->exprom[i] = (uint16_t)(exp2f((255 - i) / 256.0f) * 1024.0f + 0.5f);
    }
    xt_opl_reset(o);
    return o;
}

void xt_opl_free(xt_opl_t *o)
{
    free(o);
}

void xt_opl_reset(xt_opl_t *o)
{
    memset(o->op, 0, sizeof o->op);
    memset(o->ch, 0, sizeof o->ch);
    for (int i = 0; i < 18; i++) {
        o->op[i].env = 511;
        o->op[i].state = EG_OFF;
    }
    o->reg01 = o->reg08 = o->regbd = 0;
    o->noise = 1;
}

static inline int32_t calc_exp(const xt_opl_t *o, uint32_t level)
{
    if (level > 0x1FFF) level = 0x1FFF;
    return (int32_t)((o->exprom[level & 0xFF] << 1) >> (level >> 8));
}

/* the waveform at a 10-bit phase, attenuated by env (0.1875 dB units) */
static inline int32_t wave(const xt_opl_t *o, int w, uint32_t phase, uint32_t env)
{
    phase &= 0x3FF;
    uint32_t lv;
    bool neg = false;
    switch (w) {
    case 1:
        if (phase & 0x200) return 0;
        lv = o->logsin[(phase & 0x100) ? (~phase & 0xFF) : (phase & 0xFF)];
        break;
    case 2:
        lv = o->logsin[(phase & 0x100) ? (~phase & 0xFF) : (phase & 0xFF)];
        break;
    case 3:
        if (phase & 0x100) return 0;
        lv = o->logsin[phase & 0xFF];
        break;
    default:
        neg = phase & 0x200;
        lv = o->logsin[(phase & 0x100) ? (~phase & 0xFF) : (phase & 0xFF)];
        break;
    }
    int32_t v = calc_exp(o, lv + (env << 3));
    return neg ? -v : v;
}

/* ---------------------------------------------------------------------------
 * Parameters
 * ------------------------------------------------------------------------ */

static void op_freq(xt_opl_t *o, int s, const ch_t *c)
{
    op_t *p = &o->op[s];
    uint32_t base = ((uint32_t)c->fnum << c->block) * MULT2[p->mult] / 2;     /* 19-bit phase units */
    p->inc = (uint32_t)(((uint64_t)base * o->scale) >> 3);                   /* << 13, then / 65536 */
    int ksl = (KSLROM[c->fnum >> 6] << 2) - ((8 - c->block) << 5);
    p->ksl_att = (uint16_t)(ksl < 0 ? 0 : ksl);
    uint8_t rof = (uint8_t)((c->block << 1) | ((c->fnum >> ((o->reg08 & 0x40) ? 8 : 9)) & 1));
    p->rof = p->ksr ? rof : (uint8_t)(rof >> 2);
}

static void ch_update(xt_opl_t *o, int c)
{
    op_freq(o, CH_OP[c], &o->ch[c]);
    op_freq(o, CH_OP[c] + 3, &o->ch[c]);
}

static void key_on(xt_opl_t *o, int s)
{
    op_t *p = &o->op[s];
    if (p->key) return;
    p->key = true;
    p->phase = 0;
    p->state = EG_ATTACK;
}

static void key_off(xt_opl_t *o, int s)
{
    op_t *p = &o->op[s];
    if (!p->key) return;
    p->key = false;
    if (p->state != EG_OFF) p->state = EG_RELEASE;
}

static void rhythm(xt_opl_t *o, uint8_t v)
{
    bool on = v & 0x20;
    if (!on) {
        for (int c = 6; c < 9; c++)
            if (!o->ch[c].key) {
                key_off(o, CH_OP[c]);
                key_off(o, CH_OP[c] + 3);
            }
        return;
    }
    if (v & 0x10) { key_on(o, 12); key_on(o, 15); } else if (!o->ch[6].key) { key_off(o, 12); key_off(o, 15); }
    if (v & 0x01) key_on(o, 13); else if (!o->ch[7].key) key_off(o, 13);
    if (v & 0x08) key_on(o, 16); else if (!o->ch[7].key) key_off(o, 16);
    if (v & 0x04) key_on(o, 14); else if (!o->ch[8].key) key_off(o, 14);
    if (v & 0x02) key_on(o, 17); else if (!o->ch[8].key) key_off(o, 17);
}

void xt_opl_write(xt_opl_t *o, uint8_t reg, uint8_t v)
{
    if (reg >= 0x20 && reg <= 0x95) {
        int s = SLOT[reg & 0x1F];
        if (s < 0) return;
        op_t *p = &o->op[s];
        int c = s % 3 + (s / 6) * 3;
        switch (reg & 0xE0) {
        case 0x20:
            p->am = v >> 7;
            p->vib = (v >> 6) & 1;
            p->egt = (v >> 5) & 1;
            p->ksr = (v >> 4) & 1;
            p->mult = v & 15;
            op_freq(o, s, &o->ch[c]);
            break;
        case 0x40:
            p->ksl = v >> 6;
            p->tl = v & 0x3F;
            break;
        case 0x60:
            p->ar = v >> 4;
            p->dr = v & 15;
            break;
        case 0x80:
            p->sl = v >> 4;
            p->rr = v & 15;
            break;
        default: break;
        }
        return;
    }
    if (reg >= 0xE0 && reg <= 0xF5) {
        int s = SLOT[reg & 0x1F];
        if (s >= 0) o->op[s].wave = (o->reg01 & 0x20) ? (v & 3) : 0;
        return;
    }
    if (reg >= 0xA0 && reg <= 0xA8) {
        ch_t *c = &o->ch[reg - 0xA0];
        c->fnum = (uint16_t)((c->fnum & 0x300) | v);
        ch_update(o, reg - 0xA0);
        return;
    }
    if (reg >= 0xB0 && reg <= 0xB8) {
        int n = reg - 0xB0;
        ch_t *c = &o->ch[n];
        c->fnum = (uint16_t)((c->fnum & 0xFF) | (v & 3) << 8);
        c->block = (v >> 2) & 7;
        ch_update(o, n);
        bool key = v & 0x20;
        if (key != c->key) {
            c->key = key;
            if (key) {
                key_on(o, CH_OP[n]);
                key_on(o, CH_OP[n] + 3);
            } else {
                key_off(o, CH_OP[n]);
                key_off(o, CH_OP[n] + 3);
            }
        }
        return;
    }
    if (reg >= 0xC0 && reg <= 0xC8) {
        ch_t *c = &o->ch[reg - 0xC0];
        c->fb = (v >> 1) & 7;
        c->cnt = v & 1;
        return;
    }
    switch (reg) {
    case 0x01: o->reg01 = v; break;
    case 0x08: o->reg08 = v; break;
    case 0xBD:
        o->regbd = v;
        rhythm(o, v);
        break;
    default: break;
    }
}

/* ---------------------------------------------------------------------------
 * The envelope, a step of the chip's clock
 * ------------------------------------------------------------------------ */

static void eg_step(xt_opl_t *o, op_t *p)
{
    if (p->state == EG_OFF) return;
    uint8_t r;
    switch (p->state) {
    case EG_ATTACK: r = p->ar; break;
    case EG_DECAY: r = p->dr; break;
    case EG_SUSTAIN: r = p->egt ? 0 : p->rr; break;
    default: r = p->rr; break;
    }
    if (!r) return;
    int R = r * 4 + p->rof;
    if (R > 63) R = 63;
    int inc;
    if (R < 48) {
        int shift = 12 - (R >> 2);
        if (o->eg_cnt & ((1u << shift) - 1)) return;
        inc = EG_INC[R & 3][(o->eg_cnt >> shift) & 7];
    } else if (R < 60) {
        static const uint8_t HI[12] = { 4, 5, 6, 7, 8, 9, 10, 11, 12, 12, 12, 12 };
        inc = EG_INC[HI[R - 48]][o->eg_cnt & 7];
    } else {
        inc = 8;
    }
    if (p->state == EG_ATTACK) {
        if (R >= 60) p->env = 0;
        else if (inc) p->env = (uint16_t)(p->env + (((int)~p->env * inc) >> 3));
        if ((int16_t)p->env <= 0 || p->env > 511) {
            p->env = 0;
            p->state = EG_DECAY;
        }
        return;
    }
    p->env = (uint16_t)(p->env + inc);
    if (p->state == EG_DECAY) {
        uint16_t sl = p->sl == 15 ? 496 : (uint16_t)(p->sl * 16);
        if (p->env >= sl) {
            p->env = sl;
            p->state = EG_SUSTAIN;
        }
    }
    if (p->env >= 511) {
        p->env = 511;
        if (p->state != EG_ATTACK) p->state = EG_OFF;
    }
}

/* ---------------------------------------------------------------------------
 * Samples
 * ------------------------------------------------------------------------ */

static inline uint32_t att(const xt_opl_t *o, const op_t *p)
{
    uint32_t a = p->env + ((uint32_t)p->tl << 2) + (p->ksl_att >> KSLSHIFT[p->ksl]);
    if (p->am) a += o->trem;
    return a > 511 ? 511 : a;
}

static inline uint32_t vib_inc(const xt_opl_t *o, const op_t *p)
{
    if (!p->vib || !o->vib_step) return p->inc;
    /* +-7 cents, or 14 with DVB: a part in 247 (494) at the peak */
    int32_t d = (int32_t)(p->inc >> ((o->regbd & 0x40) ? 8 : 9)) * o->vib_step / 4;
    return (uint32_t)((int32_t)p->inc + d);
}

static inline int32_t op_out(xt_opl_t *o, op_t *p, int32_t mod)
{
    uint32_t a = att(o, p);
    p->phase += vib_inc(o, p);
    if (p->state == EG_OFF || a >= 511) {
        p->prev = p->out;
        p->out = 0;
        return 0;
    }
    int32_t v = wave(o, p->wave, (p->phase >> 22) + (uint32_t)mod, a);
    p->prev = p->out;
    p->out = v;
    return v;
}

bool xt_opl_quiet(const xt_opl_t *o)
{
    for (int i = 0; i < 18; i++)
        if (o->op[i].state != EG_OFF) return false;
    return true;
}

void xt_opl_mix(xt_opl_t *o, int32_t *out, int n)
{
    if (xt_opl_quiet(o)) {
        /* keep the clocks going all the same */
        uint32_t steps = (uint32_t)(((uint64_t)n * o->scale + o->eg_acc) >> 16);
        o->eg_acc = (uint32_t)(((uint64_t)n * o->scale + o->eg_acc) & 0xFFFF);
        o->eg_cnt += steps;
        o->lfo_am += steps;
        o->lfo_vib += steps;
        return;
    }
    bool rhy = o->regbd & 0x20;
    for (int i = 0; i < n; i++) {
        /* the chip's clock: envelopes, LFOs, noise */
        o->eg_acc += o->scale;
        while (o->eg_acc >= 65536) {
            o->eg_acc -= 65536;
            o->eg_cnt++;
            for (int s = 0; s < 18; s++) eg_step(o, &o->op[s]);
            o->lfo_am++;
            o->lfo_vib++;
            uint32_t bit = ((o->noise >> 0) ^ (o->noise >> 14)) & 1;
            o->noise = (o->noise >> 1) | (bit << 22);
        }
        uint8_t t = trem_at(o->lfo_am >> 6);
        o->trem = (o->regbd & 0x80) ? (uint8_t)(t >> 2) : (uint8_t)(t >> 4);
        static const int8_t VIB[8] = { 0, 1, 2, 1, 0, -1, -2, -1 };
        o->vib_step = VIB[(o->lfo_vib >> 10) & 7];

        int32_t sum = 0;
        int last = rhy ? 6 : 9;
        for (int c = 0; c < last; c++) {
            ch_t *ch = &o->ch[c];
            op_t *a = &o->op[CH_OP[c]], *b = &o->op[CH_OP[c] + 3];
            if (a->state == EG_OFF && b->state == EG_OFF) {
                a->phase += a->inc;
                b->phase += b->inc;
                continue;
            }
            int32_t fbm = ch->fb ? (a->out + a->prev) >> (9 - ch->fb) : 0;
            int32_t m1 = op_out(o, a, fbm);
            if (ch->cnt) sum += m1 + op_out(o, b, 0);
            else sum += op_out(o, b, m1);
        }
        if (rhy) {
            /* the bass drum: channel 6, twice as loud */
            ch_t *ch = &o->ch[6];
            op_t *a = &o->op[12], *b = &o->op[15];
            int32_t fbm = ch->fb ? (a->out + a->prev) >> (9 - ch->fb) : 0;
            int32_t m1 = op_out(o, a, fbm);
            sum += 2 * (ch->cnt ? op_out(o, b, 0) : op_out(o, b, m1));
            /* the others from the hi-hat's (13) and the cymbal's (17) phases */
            op_t *hh = &o->op[13], *sd = &o->op[16], *tom = &o->op[14], *tc = &o->op[17];
            hh->phase += vib_inc(o, hh);
            tc->phase += vib_inc(o, tc);
            uint32_t ph = hh->phase >> 22, pt = tc->phase >> 22;
            uint32_t b2 = (ph >> 2) & 1, b3 = (ph >> 3) & 1, b7 = (ph >> 7) & 1, b8 = (ph >> 8) & 1;
            uint32_t t3 = (pt >> 3) & 1, t5 = (pt >> 5) & 1;
            uint32_t rx = (b2 ^ b7) | (b3 ^ t5) | (t3 ^ t5);
            uint32_t nb = o->noise & 1;
            if (hh->state != EG_OFF) {
                uint32_t p = (rx << 9) | ((rx ^ nb) ? 0xD0 : 0x34);
                sum += 2 * wave(o, hh->wave, p, att(o, hh));
            }
            sd->phase += vib_inc(o, sd);
            if (sd->state != EG_OFF) {
                uint32_t p = (b8 << 9) | ((b8 ^ nb) << 8);
                sum += 2 * wave(o, sd->wave, p, att(o, sd));
            }
            if (tom->state != EG_OFF) sum += 2 * op_out(o, tom, 0);
            else tom->phase += tom->inc;
            if (tc->state != EG_OFF) {
                uint32_t p = (rx << 9) | 0x80;
                sum += 2 * wave(o, tc->wave, p, att(o, tc));
            }
        }
        out[i] += sum;
    }
}
