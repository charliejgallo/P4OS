/*
 * P4OS - DOS: the sound. The speaker, the AdLib and a Sound Blaster 2.0.
 *
 * Samples are made "up to now" whenever something that sounds changes
 * (port 61h, the timer's channel 2, an OPL register, the DSP), at the end
 * of each slice and of the frame, so a change is heard at the sample it
 * happened in, not at the frame's end.
 *
 *   the speaker   its cone is port 61h's bit 1 AND the timer's channel 2
 *                 (high when its gate, bit 0, is off): square waves from
 *                 the timer, or the bit toggled by hand (the digitised
 *                 sound of some games); four points a sample, averaged
 *   the AdLib     at 388h/389h (and 228h/229h), xt_opl.c; its two timers
 *                 here, for the programs that look for it by them
 *   Sound Blaster at 220h, IRQ 7, DMA 1: DSP 2.01, 8-bit mono, direct,
 *                 single-cycle and auto-init DMA, the silence command,
 *                 the speaker on and off
 */
#ifndef __clang__
#pragma GCC optimize("O2")
#endif

#include "xt.h"

#include <stdlib.h>
#include <string.h>

#define PCM_MAX   4096
#define SB_IRQ    7
#define SB_DMA    1
#define SPK_AMP   6000
#define OLOG_MAX  4096              /* AdLib writes a frame               */
#define ORING     8192              /* the AdLib's samples, a power of two */

typedef struct xt_oplw {
    uint32_t at;                    /* the sample in the frame            */
    uint8_t  reg, val;
} xt_oplw_t;

int xt_dma_read(xt_t *m, int ch);

void xt_sound_init(xt_t *m)
{
    xt_sound_t *s = &m->snd;
    s->pcm_max = PCM_MAX;
    s->pcm = xt_alloc(PCM_MAX * sizeof(int16_t));
    s->mix = xt_alloc(PCM_MAX * sizeof(int32_t));
    if (m->cfg.adlib || m->cfg.sb) s->opl = xt_opl_new(XT_AUDIO_RATE);
}

void xt_sound_free(xt_t *m)
{
    xt_sound_t *s = &m->snd;
    free(s->olog[0]);
    free(s->olog[1]);
    free(s->oring);
    s->olog[0] = s->olog[1] = NULL;
    s->oring = NULL;
    s->opl_defer = false;
    free(s->pcm);
    free(s->mix);
    s->pcm = NULL;
    s->mix = NULL;
    xt_opl_free(s->opl);
    s->opl = NULL;
}

void xt_sound_reset(xt_t *m)
{
    xt_sound_t *s = &m->snd;
    s->port61 = 0;
    s->pcm_n = 0;
    s->samples = m->ticks * XT_AUDIO_RATE / XT_PIT_HZ;
    s->hp_x = s->hp_y = 0;
    s->opl_idx = 0;
    s->opl_status = 0;
    s->opl_t1 = s->opl_t2 = UINT64_MAX;
    s->sb_reset = 0;
    s->sb_need = s->sb_nargs = 0;
    s->sb_on_n = s->sb_oh = 0;
    s->sb_dma = s->sb_auto = s->sb_spk = s->sb_irq = false;
    s->sb_left = 0;
    s->sb_dac = 0x80;
    s->sb_tc = 0xA5;
    s->sb_rate = 11000;
    s->sb_block = 0x7FF;
    s->sb_silence = 0;
    if (s->opl) xt_opl_reset(s->opl);
    s->olog_n[0] = s->olog_n[1] = 0;
    s->pend_n = 0;
    s->pend_len = 0;
    s->frame_s0 = s->samples;
    s->or_head = s->or_tail = 0;
}

/* ---------------------------------------------------------------------------
 * The AdLib on another core
 * ------------------------------------------------------------------------ */

bool xt_sound_defer(xt_t *m)
{
    xt_sound_t *s = &m->snd;
    if (!s->opl) return false;
    s->olog[0] = xt_alloc(OLOG_MAX * sizeof(xt_oplw_t));
    s->olog[1] = xt_alloc(OLOG_MAX * sizeof(xt_oplw_t));
    s->oring = xt_alloc(ORING * sizeof(int16_t));
    if (!s->olog[0] || !s->olog[1] || !s->oring) return false;
    s->opl_defer = true;
    s->frame_s0 = s->samples;
    return true;
}

bool xt_sound_opl_busy(const xt_t *m)
{
    const xt_sound_t *s = &m->snd;
    return s->opl_defer && (s->pend_n || !xt_opl_quiet(s->opl));
}

/* the last frame's AdLib, its writes at their samples, into the ring */
void xt_sound_opl_play(xt_t *m)
{
    xt_sound_t *s = &m->snd;
    if (!s->opl_defer || !s->pend_len) return;
    const xt_oplw_t *w = s->olog[s->olog_cur ^ 1];
    int32_t buf[256];
    uint32_t at = 0;
    int k = 0;
    while (at < s->pend_len) {
        while (k < s->pend_n && w[k].at <= at) {
            xt_opl_write(s->opl, w[k].reg, w[k].val);
            k++;
        }
        uint32_t upto = k < s->pend_n && w[k].at < s->pend_len ? w[k].at : s->pend_len;
        uint32_t n = upto - at;
        if (n > 256) n = 256;
        if (!n) n = 1;
        memset(buf, 0, n * sizeof buf[0]);
        xt_opl_mix(s->opl, buf, (int)n);
        for (uint32_t i = 0; i < n; i++) {
            int32_t v = buf[i];
            if (v > 32767) v = 32767;
            if (v < -32767) v = -32767;
            if (s->or_head - s->or_tail < ORING) s->oring[s->or_head++ & (ORING - 1)] = (int16_t)v;
        }
        at += n;
    }
    for (; k < s->pend_n; k++) xt_opl_write(s->opl, w[k].reg, w[k].val);
}

/* the frame's log becomes the one to play; the AdLib's samples of the
 * frame before go into this frame's output */
void xt_sound_frame_end(xt_t *m)
{
    xt_sound_t *s = &m->snd;
    if (!s->opl_defer) return;
    xt_sound_run(m);
    s->pend_n = s->olog_n[s->olog_cur];
    s->pend_len = (uint32_t)(s->samples - s->frame_s0);
    s->olog_cur ^= 1;
    s->olog_n[s->olog_cur] = 0;
    s->frame_s0 = s->samples;
    for (int i = 0; i < s->pcm_n && s->or_tail != s->or_head; i++) {
        int32_t v = s->pcm[i] + s->oring[s->or_tail++ & (ORING - 1)];
        if (v > 32767) v = 32767;
        if (v < -32767) v = -32767;
        s->pcm[i] = (int16_t)v;
    }
    /* a ring that runs ahead (frames of different lengths) is let go */
    if (s->or_head - s->or_tail > 2048) s->or_tail = s->or_head - 1024;
}

/* ---------------------------------------------------------------------------
 * Making samples
 * ------------------------------------------------------------------------ */

static void sb_block_end(xt_t *m)
{
    xt_sound_t *s = &m->snd;
    s->sb_irq = true;
    xt_irq(m, SB_IRQ);
    if (s->sb_auto && !s->sb_exit_auto) {
        s->sb_left = s->sb_block + 1;
    } else {
        s->sb_dma = false;
        s->sb_auto = false;
        s->sb_exit_auto = false;
    }
}

/* the Sound Blaster's next sample, 8 bits unsigned */
static uint8_t sb_sample(xt_t *m)
{
    xt_sound_t *s = &m->snd;
    if (s->sb_silence) {
        if (--s->sb_silence == 0) {
            s->sb_irq = true;
            xt_irq(m, SB_IRQ);
        }
        return 0x80;
    }
    if (!s->sb_dma || s->sb_halt) return s->sb_dac;
    int v = xt_dma_read(m, SB_DMA);
    if (v < 0) return s->sb_dac;
    s->sb_dac = (uint8_t)v;
    if (--s->sb_left <= 0) sb_block_end(m);
    return s->sb_dac;
}

void xt_sound_run(xt_t *m)
{
    xt_sound_t *s = &m->snd;
    uint64_t now = xt_now(m);
    uint64_t target = now * XT_AUDIO_RATE / XT_PIT_HZ;
    if (target <= s->samples) return;
    int64_t n64 = (int64_t)(target - s->samples);
    if (n64 > s->pcm_max - s->pcm_n) {
        /* more than the buffer holds (the app did not take them): drop the oldest */
        if (n64 > s->pcm_max) {
            s->samples = target - (uint64_t)s->pcm_max;
            n64 = s->pcm_max;
        }
        int drop = (int)(n64 - (s->pcm_max - s->pcm_n));
        if (drop > s->pcm_n) drop = s->pcm_n;
        memmove(s->pcm, s->pcm + drop, (size_t)(s->pcm_n - drop) * 2);
        s->pcm_n -= drop;
    }
    int n = (int)n64;
    int32_t *mix = s->mix;
    memset(mix, 0, (size_t)n * sizeof(int32_t));

    /* the speaker */
    bool on = s->port61 & 2;
    bool gate = s->port61 & 1;
    if (on || s->hp_y || s->hp_x) {
        /* the samples' times in ticks: one division, then 16.16 steps */
        uint64_t t_base = s->samples * XT_PIT_HZ / XT_AUDIO_RATE;
        uint32_t t_frac = (uint32_t)(((s->samples * XT_PIT_HZ) % XT_AUDIO_RATE) * 65536u / XT_AUDIO_RATE);
        const uint32_t step = (uint32_t)(((uint64_t)XT_PIT_HZ << 16) / XT_AUDIO_RATE), quarter = step / 4;
        for (int i = 0; i < n; i++) {
            int lv = 0;
            if (on) {
                if (!gate) lv = 4;
                else {
                    uint32_t f = t_frac + (uint32_t)i * step;
                    for (int q = 0; q < 4; q++, f += quarter) lv += xt_pit2_out(m, t_base + (f >> 16));
                }
            }
            int32_t x = lv * SPK_AMP / 4;
            int32_t y = x - s->hp_x + ((s->hp_y * 252) >> 8);
            if (y > -4 && y < 4 && !x) y = 0;   /* the shift would hold it at -1 forever */
            s->hp_x = x;
            s->hp_y = y;
            mix[i] += y;
        }
    }
    /* the AdLib (here, unless it is made on another core) */
    if (s->opl && !s->opl_defer) xt_opl_mix(s->opl, mix, n);
    /* the Sound Blaster */
    if (m->cfg.sb && (s->sb_dma || s->sb_silence || s->sb_dac != 0x80)) {
        uint32_t step = (uint32_t)(((uint64_t)s->sb_rate << 16) / XT_AUDIO_RATE);
        for (int i = 0; i < n; i++) {
            s->sb_pos += step;
            while (s->sb_pos >= 65536) {
                s->sb_pos -= 65536;
                s->sb_prev = s->sb_cur;
                s->sb_cur = (int16_t)((sb_sample(m) - 128) << 7);
            }
            int32_t frac = (int32_t)(s->sb_pos >> 8);
            int32_t v = s->sb_prev + (((s->sb_cur - s->sb_prev) * frac) >> 8);
            if (s->sb_spk) mix[i] += v;
        }
    }
    for (int i = 0; i < n; i++) {
        int32_t v = mix[i];
        if (v > 32767) v = 32767;
        if (v < -32767) v = -32767;
        s->pcm[s->pcm_n++] = (int16_t)v;
    }
    s->samples = target;
}

void xt_sound_spk(xt_t *m)
{
    xt_sound_run(m);
}

uint64_t xt_sound_next(xt_t *m)
{
    xt_sound_t *s = &m->snd;
    if (!m->cfg.sb || (!s->sb_dma && !s->sb_silence)) return UINT64_MAX;
    /* the block's end, so its IRQ comes on time */
    int32_t left = s->sb_silence ? (int32_t)s->sb_silence : s->sb_left;
    if (left < 1) left = 1;
    uint64_t t = m->ticks + (uint64_t)left * XT_PIT_HZ / (s->sb_rate ? s->sb_rate : 11000) + 1;
    return t;
}

void xt_sound_tick(xt_t *m)
{
    xt_sound_run(m);
}

/* ---------------------------------------------------------------------------
 * The ports
 * ------------------------------------------------------------------------ */

static void sb_put(xt_sound_t *s, uint8_t v)
{
    if (s->sb_on_n >= (int)sizeof s->sb_out) return;
    s->sb_out[(s->sb_oh + s->sb_on_n) % (int)sizeof s->sb_out] = v;
    s->sb_on_n++;
}

static void sb_rate_from_tc(xt_sound_t *s)
{
    s->sb_rate = 1000000u / (uint32_t)(256 - s->sb_tc);
    if (s->sb_rate > 46000) s->sb_rate = 46000;
}

static void sb_start(xt_t *m, uint32_t len, bool autoinit)
{
    xt_sound_t *s = &m->snd;
    xt_sound_run(m);
    s->sb_left = (int32_t)len;
    s->sb_auto = autoinit;
    s->sb_exit_auto = false;
    s->sb_dma = true;
    s->sb_halt = false;
}

static void sb_command(xt_t *m)
{
    xt_sound_t *s = &m->snd;
    uint8_t *a = s->sb_args;
    switch (s->sb_cmd) {
    case 0x10:
        xt_sound_run(m);
        s->sb_dac = a[0];
        s->sb_prev = s->sb_cur = (int16_t)((a[0] - 128) << 7);
        break;
    case 0x14: case 0x91: case 0x24:
        sb_start(m, (uint32_t)(a[0] | a[1] << 8) + 1, false);
        break;
    case 0x1C: case 0x90: case 0x2C:
        sb_start(m, (uint32_t)s->sb_block + 1, true);
        break;
    case 0x40:
        s->sb_tc = a[0];
        sb_rate_from_tc(s);
        break;
    case 0x48:
        s->sb_block = (uint16_t)(a[0] | a[1] << 8);
        break;
    case 0x80:
        xt_sound_run(m);
        s->sb_silence = (uint32_t)(a[0] | a[1] << 8) + 1;
        break;
    case 0xD0: s->sb_halt = true; break;
    case 0xD4: s->sb_halt = false; break;
    case 0xD1: xt_sound_run(m); s->sb_spk = true; break;
    case 0xD3: xt_sound_run(m); s->sb_spk = false; break;
    case 0xD8: sb_put(s, s->sb_spk ? 0xFF : 0x00); break;
    case 0xDA: s->sb_exit_auto = true; break;
    case 0xE0: sb_put(s, (uint8_t)~a[0]); break;
    case 0xE1: sb_put(s, 2); sb_put(s, 1); break;
    case 0xE4: s->sb_test = a[0]; break;
    case 0xE8: sb_put(s, s->sb_test); break;
    case 0xF2:
        s->sb_irq = true;
        xt_irq(m, SB_IRQ);
        break;
    case 0x20: sb_put(s, 0x80); break;
    case 0xF8: sb_put(s, 0x00); break;
    default: break;
    }
}

static int sb_nargs(uint8_t c)
{
    switch (c) {
    case 0x10: case 0x40: case 0xE0: case 0xE4: case 0x38: return 1;
    case 0x14: case 0x16: case 0x17: case 0x24: case 0x48: case 0x80: case 0x74: case 0x75: case 0x76:
    case 0x77: case 0x41: case 0x42: case 0x91: return 2;
    default: return 0;
    }
}

static uint8_t opl_status(xt_t *m)
{
    xt_sound_t *s = &m->snd;
    uint64_t now = xt_now(m);
    if (s->opl_t1 != UINT64_MAX && now >= s->opl_t1 && !(s->opl_mask & 0x40)) s->opl_status |= 0xC0;
    if (s->opl_t2 != UINT64_MAX && now >= s->opl_t2 && !(s->opl_mask & 0x20)) s->opl_status |= 0xA0;
    return (uint8_t)(s->opl_status | 0x06);
}

static void opl_write(xt_t *m, uint8_t v)
{
    xt_sound_t *s = &m->snd;
    uint8_t r = s->opl_idx;
    if (r == 0x02) s->opl_r2 = v;
    else if (r == 0x03) s->opl_r3 = v;
    else if (r == 0x04) {
        if (v & 0x80) {
            s->opl_status = 0;
            return;
        }
        uint64_t now = xt_now(m);
        s->opl_mask = v & 0x60;
        /* 80 us and 320 us steps */
        s->opl_t1 = (v & 1) ? now + (uint64_t)(256 - s->opl_r2) * 95 : UINT64_MAX;
        s->opl_t2 = (v & 2) ? now + (uint64_t)(256 - s->opl_r3) * 382 : UINT64_MAX;
        return;
    }
    if (!s->opl) return;
    xt_sound_run(m);
    if (s->opl_defer) {
        int c = s->olog_cur;
        if (s->olog_n[c] < OLOG_MAX) {
            xt_oplw_t *w = &s->olog[c][s->olog_n[c]++];
            w->at = (uint32_t)(s->samples - s->frame_s0);
            w->reg = r;
            w->val = v;
        }
        return;
    }
    xt_opl_write(s->opl, r, v);
}

uint8_t xt_sound_in(xt_t *m, uint16_t port)
{
    xt_sound_t *s = &m->snd;
    if (port == 0x388 || port == 0x228) return (m->cfg.adlib || m->cfg.sb) ? opl_status(m) : 0xFF;
    if (port == 0x389 || port == 0x229) return 0xFF;
    if (!m->cfg.sb) return 0xFF;
    switch (port & 0x0F) {
    case 0x0A: {
        if (!s->sb_on_n) return s->sb_last;
        uint8_t v = s->sb_out[s->sb_oh];
        s->sb_oh = (s->sb_oh + 1) % (int)sizeof s->sb_out;
        s->sb_on_n--;
        s->sb_last = v;
        return v;
    }
    case 0x0C: return 0x7F;
    case 0x0E:
        if (s->sb_irq) {
            s->sb_irq = false;
            xt_irq_lower(m, SB_IRQ);
        }
        return s->sb_on_n ? 0xFF : 0x7F;
    case 0x08: return (m->cfg.adlib || m->cfg.sb) ? opl_status(m) : 0xFF;
    default: return 0xFF;
    }
}

void xt_sound_out(xt_t *m, uint16_t port, uint8_t v)
{
    xt_sound_t *s = &m->snd;
    if (port == 0x388 || port == 0x228 || (port == 0x220 && m->cfg.sb)) {
        s->opl_idx = v;
        return;
    }
    if (port == 0x389 || port == 0x229 || (port == 0x221 && m->cfg.sb)) {
        if (m->cfg.adlib || m->cfg.sb) opl_write(m, v);
        return;
    }
    if (!m->cfg.sb) return;
    switch (port & 0x0F) {
    case 0x06:
        if (v & 1) s->sb_reset = 1;
        else if (s->sb_reset) {
            s->sb_reset = 0;
            xt_sound_run(m);
            s->sb_dma = s->sb_auto = s->sb_halt = false;
            s->sb_silence = 0;
            s->sb_need = 0;
            s->sb_on_n = s->sb_oh = 0;
            s->sb_dac = 0x80;
            s->sb_spk = false;
            sb_put(s, 0xAA);
        }
        break;
    case 0x0C:
        if (s->sb_need) {
            s->sb_args[s->sb_nargs++] = v;
            if (--s->sb_need == 0) sb_command(m);
        } else {
            s->sb_cmd = v;
            s->sb_nargs = 0;
            s->sb_need = (uint8_t)sb_nargs(v);
            if (!s->sb_need) sb_command(m);
        }
        break;
    default: break;
    }
}
