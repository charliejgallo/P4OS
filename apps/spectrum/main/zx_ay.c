/*
 * P4OS - ZX Spectrum: the AY-3-8912 of the 128K, +2, +2A and +3.
 *
 * Three square-wave tones, a noise generator (a 17-bit shift register)
 * and an envelope of 16 steps in the 16 shapes of register 13, each
 * channel at one of 16 logarithmic levels or following the envelope.
 *
 * It ticks at an eighth of its clock (the CPU's sixteenth: 1.7734 MHz /
 * 8 = 221.7 kHz on these machines). In those ticks a tone flips every
 * period, the noise moves every two periods and the envelope steps every
 * two periods, which is how the chip's counters divide. The machine asks
 * for a few ticks at a time (those in one sample) and takes their mean.
 */
#pragma GCC optimize("O2")

#include "zx_mach.h"

#include <string.h>

/* the 16 levels, measured on a real AY, out of 4095 */
static const uint16_t VOL[16] = {
    0, 56, 84, 119, 173, 253, 347, 561, 692, 1084, 1444, 1842, 2336, 2815, 3473, 4095,
};

static const uint8_t MASK[16] = {
    0xFF, 0x0F, 0xFF, 0x0F, 0xFF, 0x0F, 0x1F, 0xFF, 0x1F, 0x1F, 0x1F, 0xFF, 0xFF, 0x0F, 0xFF, 0xFF,
};

void zx_ay_reset(zx_ay_t *ay)
{
    memset(ay, 0, sizeof *ay);
    ay->reg[7] = 0xFF;
    ay->lfsr = 1;
}

void zx_ay_write(zx_ay_t *ay, uint8_t reg, uint8_t v)
{
    reg &= 15;
    ay->reg[reg] = v & MASK[reg];
    if (reg == 13) {
        uint8_t att = (v & 4) ? 0x0F : 0;
        ay->env_att = att;
        if (!(v & 8)) {
            ay->env_hold = 1;
            ay->env_alt = att;
        } else {
            ay->env_hold = v & 1;
            ay->env_alt = (v & 2) ? 1 : 0;
        }
        ay->env_step = 0x0F;
        ay->env_vol = 0x0F ^ att;
        ay->env_cnt = 0;                    /* env_hold's bit 7: holding now */
    }
}

uint8_t zx_ay_read(const zx_ay_t *ay)
{
    if (ay->sel == 14 && !(ay->reg[7] & 0x40)) return 0xFF;      /* port A as an input: nothing on it */
    return ay->reg[ay->sel & 15];
}

static void env_step(zx_ay_t *ay)
{
    if (ay->env_hold & 0x80) return;
    if (ay->env_step == 0) {
        if (ay->env_alt) ay->env_att ^= 0x0F;
        if (ay->env_hold) ay->env_hold |= 0x80;
        else ay->env_step = 0x0F;
    } else {
        ay->env_step--;
    }
    ay->env_vol = ay->env_step ^ ay->env_att;
}

int32_t zx_ay_ticks(zx_ay_t *ay, int n)
{
    const uint8_t *r = ay->reg;
    uint16_t per[3];
    for (int ch = 0; ch < 3; ch++) {
        per[ch] = (uint16_t)(r[ch * 2] | (r[ch * 2 + 1] & 0x0F) << 8);
        if (!per[ch]) per[ch] = 1;
    }
    uint16_t nper = (uint16_t)((r[6] & 0x1F) * 2);
    if (!nper) nper = 2;
    uint32_t eper = (uint32_t)(r[11] | r[12] << 8) * 2;
    if (!eper) eper = 2;
    uint8_t mix = r[7];
    int32_t sum = 0;
    for (int i = 0; i < n; i++) {
        for (int ch = 0; ch < 3; ch++) {
            if (++ay->tone_cnt[ch] >= per[ch]) {
                ay->tone_cnt[ch] = 0;
                ay->tone_out[ch] ^= 1;
            }
        }
        if (++ay->noise_cnt >= nper) {
            ay->noise_cnt = 0;
            /* the 17-bit register: bit 0 out, bits 0 and 3 fed back */
            ay->lfsr = (ay->lfsr >> 1) | (((ay->lfsr ^ (ay->lfsr >> 3)) & 1) << 16);
        }
        if (++ay->env_cnt >= eper) {
            ay->env_cnt = 0;
            env_step(ay);
        }
        uint8_t noise = ay->lfsr & 1;
        for (int ch = 0; ch < 3; ch++) {
            bool on = ((ay->tone_out[ch] | (mix >> ch)) & 1) && ((noise | (mix >> (ch + 3))) & 1);
            if (!on) continue;
            uint8_t v = r[8 + ch];
            sum += VOL[(v & 0x10) ? ay->env_vol : (v & 0x0F)];
        }
    }
    return sum;
}
