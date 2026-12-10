/*
 * P4OS - TI-99/4A: the TMS9919 (TI's SN76489).
 *
 * Three square waves and a noise, each with an attenuation in 2 dB steps
 * (15 is silence). A byte with its top bit set chooses a register (the
 * channel in bits 6-5, volume in bit 4) and gives it four bits; a byte
 * without it gives a tone the six high bits of its ten. The chip counts
 * at 3.579545 MHz / 16 (the TI feeds it the VDP's clock divided by 8, and
 * this one divides by 2 more): a tone flips each time its counter runs
 * out, at 111861 / N Hz; the noise shifts a 15-bit register at /512,
 * /1024, /2048 or the third tone's rate, periodic or white.
 *
 * The samples are made as the CPU's clock goes (48 kHz, 62.5 CPU cycles
 * a sample): before each write the sound is brought up to the moment, so
 * the programs that play samples by changing a volume quickly sound as
 * they should. Each sample is the average of the chip's counts inside it.
 */
#pragma GCC optimize("O2")

#include "ti_mach.h"

#include <string.h>

#define CHIP_HZ     (3579545 / 16)          /* counts a second            */
#define STEP_FRAC   16                      /* fixed point of the steps   */

/* the attenuation as an amplitude, 2 dB a step, a channel at most 8000 */
static const int16_t VOL[16] = { 8000, 6355, 5048, 4009, 3185, 2530, 2009, 1596,
                                 1268, 1007, 800, 635, 505, 401, 318, 0 };

void ti_snd_reset(ti_snd_t *s)
{
    memset(s, 0, sizeof *s);
    for (int i = 0; i < 4; i++) {
        s->vol[i] = 15;
        s->period[i] = 0x400;
        s->cnt[i] = 1;
    }
    s->period[3] = 0x20;
    s->lfsr = 0x4000;
}

static inline uint16_t noise_period(const ti_snd_t *s)
{
    int r = s->noise & 3;
    return r == 3 ? (uint16_t)(s->period[2] ? s->period[2] : 0x400) : (uint16_t)(0x20 << r);
}

/* one count of the chip; returns the sum of the channels' outputs */
static inline int step(ti_snd_t *s)
{
    for (int i = 0; i < 3; i++) {
        if (--s->cnt[i] == 0) {
            s->cnt[i] = s->period[i] ? s->period[i] : 0x400;
            s->out[i] ^= 1;
        }
    }
    if (--s->cnt[3] == 0) {
        s->cnt[3] = noise_period(s);
        uint16_t fb = (s->noise & 4) ? (uint16_t)((s->lfsr ^ (s->lfsr >> 1)) & 1) : (uint16_t)(s->lfsr & 1);
        s->lfsr = (uint16_t)((s->lfsr >> 1) | (fb << 14));
        s->out[3] = (uint8_t)(s->lfsr & 1);
    }
    return (s->out[0] ? VOL[s->vol[0]] : 0) + (s->out[1] ? VOL[s->vol[1]] : 0) + (s->out[2] ? VOL[s->vol[2]] : 0) +
           (s->out[3] ? VOL[s->vol[3]] : 0);
}

/* samples up to the half-cycle 'to' of the frame */
static void run_to(ti_mach_t *m, int64_t to)
{
    ti_snd_t *s = &m->snd;
    /* a sample is 125 half-cycles; a chip count is 3e6*2/CHIP_HZ of them */
    while (m->snd_half + 125 <= to) {
        m->snd_half += 125;
        s->frac += (uint32_t)(((uint64_t)CHIP_HZ << STEP_FRAC) / TI_AUDIO_RATE);
        int n = (int)(s->frac >> STEP_FRAC);
        s->frac &= (1u << STEP_FRAC) - 1;
        int sum = 0;
        for (int i = 0; i < n; i++) sum += step(s);
        int v = n ? sum / n : 0;
        if (m->pcm_n < TI_AUDIO_MAX) m->pcm[m->pcm_n++] = (int16_t)v;
    }
}

void ti_snd_sync(ti_mach_t *m)
{
    run_to(m, (int64_t)m->clk * 2);
}

void ti_snd_frame_end(ti_mach_t *m)
{
    run_to(m, (int64_t)TI_FRAME_CYC * 2);
    m->snd_half -= (int64_t)TI_FRAME_CYC * 2;
}

void ti_snd_write(ti_mach_t *m, uint8_t v)
{
    ti_snd_sync(m);
    ti_snd_t *s = &m->snd;
    if (v & 0x80) {
        s->latch = (v >> 4) & 7;
        int ch = s->latch >> 1;
        if (s->latch & 1) {
            s->vol[ch] = v & 15;
        } else if (ch < 3) {
            s->period[ch] = (uint16_t)((s->period[ch] & 0x3F0) | (v & 15));
        } else {
            s->noise = v & 7;
            s->lfsr = 0x4000;
            s->cnt[3] = noise_period(s);
        }
        return;
    }
    int ch = s->latch >> 1;
    if (s->latch & 1) s->vol[ch] = v & 15;
    else if (ch < 3) s->period[ch] = (uint16_t)((s->period[ch] & 0x0F) | ((v & 0x3F) << 4));
}
