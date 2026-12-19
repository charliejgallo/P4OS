/*
 * P4OS - DOS: the machine around the CPU.
 *
 * Memory is 16 pages of 64 KB, each with a pointer for reading and one for
 * writing; a page without one goes through xt_mem_rd/wr: the EGA/VGA
 * planes, the video memory that marks the picture as changed, the ROM that
 * ignores writes, the holes that read FF.
 *
 * The chips, as much of them as DOS and its games use:
 *   8259   the two interrupt controllers (the slave answers on IRQ 2)
 *   8253   the timer: channel 0 the clock's IRQ 0, channel 2 the speaker
 *   8255   port 61h (the speaker's gate and data, the refresh bit games
 *          time themselves with)
 *   8042   port 60h/64h: the keyboard's scancodes, a byte at a time with
 *          an IRQ 1 each, the commands that answer FA; and the CPU's reset
 *   MC146818 the CMOS clock, the board's time
 *   8237   the first DMA controller, for the Sound Blaster's channel 1
 *   8250   COM1, with a Microsoft serial mouse on it (CuteMouse finds it)
 *   the game port at 201h
 *
 * Time: xt_frame() runs a frame of the video card (a 60th or a 70th of a
 * second) in slices that end at the next event: the timer's IRQ 0, a
 * keyboard or mouse byte arriving, the sound's next sample batch, a
 * millisecond at most. A slice gives the CPU the cycles that fit in it.
 */
#ifndef __clang__
#pragma GCC optimize("O2")
#endif

#include "xt.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef XT_TRACE
#include <stdio.h>
#endif

#define SLICE_MAX   1193            /* a millisecond                     */
#define KBD_GAP     480             /* between two scancodes: 0.4 ms     */
#define KBD_STALE   (XT_PIT_HZ / 20)/* a byte nobody read for 50 ms goes */

static void *psram(size_t n)
{
    return xt_alloc(n);
}

/* ---------------------------------------------------------------------------
 * Time
 * ------------------------------------------------------------------------ */

uint64_t xt_now(xt_t *m)
{
    if (m->cpt == 0) return m->ticks;
    int32_t used = m->slice_cyc - m->cyc;
    if (used <= 0) return m->ticks;
    /* cycles to ticks by the reciprocal: a 64-bit division is a libgcc call on RV32 */
    uint64_t t = m->ticks + (((uint64_t)(uint32_t)used * m->tpc) >> 32);
    return t > m->slice_end ? m->slice_end : t;
}

void xt_set_speed(xt_t *m, int cpu, uint32_t khz)
{
    m->cfg.cpu = cpu;
    m->is286 = cpu == XT_CPU_286;
    /* a 286 runs the 8088's cycle counts in about 30% of the time */
    m->cscale = m->is286 ? 80 : 256;
    if (khz < 1000) khz = 1000;
    m->cfg.khz = khz;
    m->cpt = (uint32_t)(((uint64_t)khz * 1000u << 16) / XT_PIT_HZ);
    m->tpc = ((uint64_t)1 << 48) / m->cpt;
}

/* ---------------------------------------------------------------------------
 * The interrupt controllers
 * ------------------------------------------------------------------------ */

/* the highest-priority request that may interrupt now, -1 none */
static int pic_pending(const xt_pic_t *p)
{
    uint8_t req = p->irr & ~p->imr;
    if (!req) return -1;
    for (int i = 0; i < 8; i++) {
        if (p->isr & (1 << i)) return -1;       /* one of higher priority is in service */
        if (req & (1 << i)) return i;
    }
    return -1;
}

static void pic_update(xt_t *m)
{
    /* the slave's output is the master's IRQ 2 */
    if (pic_pending(&m->pic[1]) >= 0) m->pic[0].irr |= 4;
    else m->pic[0].irr &= (uint8_t)~4;
    m->irq_ready = pic_pending(&m->pic[0]) >= 0;
}

void xt_irq(xt_t *m, int n)
{
    if (n < 8) m->pic[0].irr |= (uint8_t)(1 << n);
    else m->pic[1].irr |= (uint8_t)(1 << (n - 8));
    pic_update(m);
}

void xt_irq_lower(xt_t *m, int n)
{
    if (n < 8) m->pic[0].irr &= (uint8_t)~(1 << n);
    else m->pic[1].irr &= (uint8_t)~(1 << (n - 8));
    pic_update(m);
}

int xt_pic_ack(xt_t *m)
{
    xt_pic_t *p = &m->pic[0];
    int i = pic_pending(p);
    if (i < 0) {
        m->irq_ready = false;
        return -1;
    }
    int vec;
    if (i == 2 && m->cfg.cpu == XT_CPU_286) {
        xt_pic_t *s = &m->pic[1];
        int j = pic_pending(s);
        if (j < 0) j = 7;
        s->irr &= (uint8_t)~(1 << j);
        if (!s->auto_eoi) s->isr |= (uint8_t)(1 << j);
        vec = s->vec + j;
    } else {
        vec = p->vec + i;
    }
    p->irr &= (uint8_t)~(1 << i);
    if (!p->auto_eoi) p->isr |= (uint8_t)(1 << i);
    pic_update(m);
    return vec;
}

static uint8_t pic_in(xt_t *m, int k, int a0)
{
    xt_pic_t *p = &m->pic[k];
    if (a0) return p->imr;
    return p->read_isr ? p->isr : p->irr;
}

static void pic_out(xt_t *m, int k, int a0, uint8_t v)
{
    xt_pic_t *p = &m->pic[k];
    if (!a0) {
        if (v & 0x10) {                         /* ICW1 */
            p->icw_step = 1;
            p->icw4 = v & 1;
            p->imr = 0;
            p->isr = 0;
            p->read_isr = false;
            p->auto_eoi = false;
            if (v & 2) p->icw_step = 0x81;       /* single: no ICW3 */
        } else if (v & 0x08) {                  /* OCW3 */
            if (v & 2) p->read_isr = v & 1;
        } else {                                /* OCW2 */
            int cmd = v >> 5;
            if (cmd == 1 || cmd == 5) {          /* non-specific EOI */
                for (int i = 0; i < 8; i++) {
                    if (p->isr & (1 << i)) {
                        p->isr &= (uint8_t)~(1 << i);
                        break;
                    }
                }
            } else if (cmd == 3 || cmd == 7) {   /* specific */
                p->isr &= (uint8_t)~(1 << (v & 7));
            }
        }
    } else {
        uint8_t step = p->icw_step & 0x7F;
        if (step == 1) {
            p->vec = v & 0xF8;
            p->icw_step = (p->icw_step & 0x80) ? (p->icw4 ? 3 : 0) : 2;
        } else if (step == 2) {
            p->icw_step = p->icw4 ? 3 : 0;
        } else if (step == 3) {
            p->auto_eoi = (v & 2) != 0;
            p->icw_step = 0;
        } else {
            p->imr = v;
        }
    }
    pic_update(m);
}

/* ---------------------------------------------------------------------------
 * The timer
 * ------------------------------------------------------------------------ */

static uint32_t period(const xt_pit_ch_t *c)
{
    return c->reload ? c->reload : 65536;
}

static void pit0_schedule(xt_t *m, uint64_t now)
{
    xt_pit_ch_t *c = &m->pit[0];
    if (!c->armed) {
        m->pit0_next = UINT64_MAX;
        return;
    }
    uint32_t p = period(c);
    if (c->mode == 0 || c->mode == 1 || c->mode == 4 || c->mode == 5) {
        uint64_t t = c->start + p;
        m->pit0_next = t > now ? t : UINT64_MAX;
        return;
    }
    uint64_t k = (now - c->start) / p + 1;
    m->pit0_next = c->start + k * p;
}

/* the ticks since the count began, in 32 bits: a periodic count's start
 * is moved forward by whole periods when it is far behind */
static inline uint32_t pit_el(xt_pit_ch_t *c, uint64_t t, uint32_t p)
{
    if (t < c->start) return 0;
    uint64_t el = t - c->start;
    if (el >= 0x40000000u) {
        if (c->mode == 2 || c->mode == 3) {
            c->start += (el / p) * p;
            el = t - c->start;
        } else {
            el = 0x40000000u;
        }
    }
    return (uint32_t)el;
}

static uint16_t pit_count(xt_t *m, int ch)
{
    xt_pit_ch_t *c = &m->pit[ch];
    if (!c->armed) return c->reload;
    uint32_t p = period(c);
    uint32_t el = pit_el(c, xt_now(m), p);
    switch (c->mode) {
    case 2:
        return (uint16_t)(p - (el % p));
    case 3: {
        uint32_t ph = (el % p) * 2 % p;
        return (uint16_t)((p - ph) & ~1u);
    }
    default:
        return (uint16_t)(p - el);
    }
}

bool xt_pit2_out(xt_t *m, uint64_t t)
{
    xt_pit_ch_t *c = &m->pit[2];
    if (!c->gate || !c->armed) return c->mode == 0 ? false : true;
    uint32_t p = period(c);
    uint32_t el = pit_el(c, t, p);
    switch (c->mode) {
    case 0: return el >= p;
    case 1: return el >= p;
    case 2: return (el % p) != p - 1;
    case 3: return (el % p) < (p + 1) / 2;
    case 4: case 5: return el != p;
    default: return true;
    }
}

static uint8_t pit_in(xt_t *m, int ch)
{
    xt_pit_ch_t *c = &m->pit[ch];
    if (c->status_latched) {
        c->status_latched = false;
        return c->status;
    }
    uint16_t v = c->latched ? c->latch : pit_count(m, ch);
    uint8_t r;
    switch (c->rw) {
    case 1: r = (uint8_t)v; c->latched = false; break;
    case 2: r = (uint8_t)(v >> 8); c->latched = false; break;
    default:
        if (!c->rd_msb) {
            r = (uint8_t)v;
            c->rd_msb = true;
        } else {
            r = (uint8_t)(v >> 8);
            c->rd_msb = false;
            c->latched = false;
        }
        break;
    }
    return r;
}

static void pit_load(xt_t *m, int ch, uint16_t v)
{
    xt_pit_ch_t *c = &m->pit[ch];
    if (ch == 2) xt_sound_run(m);           /* what sounded until now, as it was */
    uint64_t now = xt_now(m);
    c->reload = v;
    c->start = now;
    c->armed = true;
    if (ch == 0) pit0_schedule(m, now);
    if (ch == 2) xt_sound_spk(m);
}

static void pit_out(xt_t *m, int port, uint8_t v)
{
    if (port == 3) {
        int ch = v >> 6;
        if (ch == 3) {                          /* 8254 read-back */
            for (int i = 0; i < 3; i++) {
                if (!(v & (2 << i))) continue;
                xt_pit_ch_t *c = &m->pit[i];
                if (!(v & 0x20)) {
                    c->latch = pit_count(m, i);
                    c->latched = true;
                    c->rd_msb = false;
                }
                if (!(v & 0x10)) {
                    c->status = (uint8_t)((c->rw << 4) | (c->mode << 1));
                    if (i == 2 ? xt_pit2_out(m, xt_now(m)) : true) c->status |= 0x80;
                    c->status_latched = true;
                }
            }
            return;
        }
        xt_pit_ch_t *c = &m->pit[ch];
        int rw = (v >> 4) & 3;
        if (!rw) {
            c->latch = pit_count(m, ch);
            c->latched = true;
            c->rd_msb = false;
            return;
        }
        if (ch == 2) xt_sound_run(m);
        c->rw = (uint8_t)rw;
        c->mode = (v >> 1) & 7;
        if (c->mode > 5) c->mode -= 4;
        c->wr_msb = false;
        c->rd_msb = false;
        c->latched = false;
        c->armed = false;
        if (ch == 0) m->pit0_next = UINT64_MAX;
        if (ch == 2) xt_sound_spk(m);
        return;
    }
    xt_pit_ch_t *c = &m->pit[port];
    switch (c->rw) {
    case 1: pit_load(m, port, v); break;
    case 2: pit_load(m, port, (uint16_t)(v << 8)); break;
    default:
        if (!c->wr_msb) {
            c->lsb = v;
            c->wr_msb = true;
            if (c->mode == 0) {
                c->armed = false;               /* mode 0 stops on the first byte */
                if (port == 0) m->pit0_next = UINT64_MAX;
            }
        } else {
            c->wr_msb = false;
            pit_load(m, port, (uint16_t)(c->lsb | v << 8));
        }
        break;
    }
}

static void pit0_fire(xt_t *m)
{
    xt_irq(m, 0);
    xt_pit_ch_t *c = &m->pit[0];
    if (c->mode == 0 || c->mode == 1 || c->mode == 4 || c->mode == 5) m->pit0_next = UINT64_MAX;
    else pit0_schedule(m, m->pit0_next);
}

/* ---------------------------------------------------------------------------
 * The keyboard
 * ------------------------------------------------------------------------ */

static void kbd_push(xt_t *m, uint8_t b)
{
    xt_kbd_t *k = &m->kbd;
    if (k->qn >= (int)sizeof k->q) return;
    k->q[(k->qh + k->qn) % sizeof k->q] = b;
    k->qn++;
}

void xt_key(xt_t *m, uint16_t sc, bool down)
{
    if (sc >= 0xE000) kbd_push(m, 0xE0);
    if (sc == 0xE11D) {                          /* Pause: make only */
        static const uint8_t P[6] = { 0xE1, 0x1D, 0x45, 0xE1, 0x9D, 0xC5 };
        if (down)
            for (int i = 0; i < 6; i++) kbd_push(m, P[i]);
        return;
    }
    kbd_push(m, (uint8_t)((sc & 0x7F) | (down ? 0 : 0x80)));
}

static void kbd_tick(xt_t *m, uint64_t now)
{
    xt_kbd_t *k = &m->kbd;
    if (k->full && now - k->next > KBD_STALE) k->full = false;
    if (k->full || !k->qn || now < k->next) return;
    k->latch = k->q[k->qh];
    k->qh = (k->qh + 1) % (int)sizeof k->q;
    k->qn--;
    k->full = true;
    k->next = now;
    xt_irq(m, 1);
}

static uint8_t kbd_read(xt_t *m)
{
    xt_kbd_t *k = &m->kbd;
    if (k->full) {
        k->full = false;
        k->next = xt_now(m) + KBD_GAP;
    }
    return k->latch;
}

/* a byte the CPU sent to the keyboard (port 60h) */
/* An AT's way back from protected mode: the CPU reset (by the 8042, port
 * 92h, a triple fault), the memory kept; the BIOS's POST looks at the
 * CMOS's shutdown byte (0Fh) and may go straight to 40:67. The CPU stops
 * here; the budget it had left goes on after the reset (xt_frame_cpu). */
void xt_cpu_reset_request(xt_t *m)
{
    m->cpu_reset = true;
    m->reset_cyc = m->cyc;
    m->cyc = -1000000;
}

static void kbd_data(xt_t *m, uint8_t v)
{
    xt_kbd_t *k = &m->kbd;
    if (k->cmd == 0x60) {                       /* the 8042's command byte */
        k->cmd = 0;
        k->cmdbyte = v;
        return;
    }
    if (k->cmd == 0xD1) {                       /* the output port: A20, reset */
        k->cmd = 0;
        if (m->cfg.cpu == XT_CPU_286) xt_set_a20(m, (v & 2) != 0);
        if (!(v & 1)) xt_cpu_reset_request(m);
        return;
    }
    if (k->cmd == 0xED || k->cmd == 0xF3) {     /* the LEDs', the rate's byte */
        k->cmd = 0;
        kbd_push(m, 0xFA);
        return;
    }
    switch (v) {
    case 0xED: case 0xF3: k->cmd = v; kbd_push(m, 0xFA); break;
    case 0xEE: kbd_push(m, 0xEE); break;
    case 0xF2: kbd_push(m, 0xFA); kbd_push(m, 0xAB); kbd_push(m, 0x41); break;
    case 0xFF: kbd_push(m, 0xFA); kbd_push(m, 0xAA); break;
    default: kbd_push(m, 0xFA); break;
    }
}

static void kbd_cmd(xt_t *m, uint8_t v)
{
    xt_kbd_t *k = &m->kbd;
    switch (v) {
    case 0x20: k->latch = k->cmdbyte; k->full = true; break;
    case 0x60: case 0xD1: k->cmd = v; break;
    case 0xAA: k->latch = 0x55; k->full = true; break;
    case 0xAB: k->latch = 0x00; k->full = true; break;
    case 0xD0:                                  /* the output port: A20 (bit 1), not in reset (0) */
        k->latch = (uint8_t)(0xDD | (m->a20 ? 2 : 0));
        k->full = true;
        break;
    case 0xDD: if (m->cfg.cpu == XT_CPU_286) xt_set_a20(m, false); break;
    case 0xDF: if (m->cfg.cpu == XT_CPU_286) xt_set_a20(m, true); break;
    default:
        /* F0-FF: a pulse on the output port's low bits; bit 0, the reset */
        if (v >= 0xF0 && !(v & 1)) xt_cpu_reset_request(m);
        break;
    }
}

/* ---------------------------------------------------------------------------
 * The CMOS clock
 * ------------------------------------------------------------------------ */

static uint8_t bcd(int v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }

/* the clock's registers as the chip gives them: BCD or binary (B's bit
 * 2), 24 or 12 hours (B's bit 1, the afternoon in bit 7 of the hour) */
static uint8_t rtc_val(xt_t *m, int v)
{
    return (m->cmos[0x0B] & 4) ? (uint8_t)v : bcd(v);
}

static uint8_t rtc_hour(xt_t *m, int h)
{
    if (m->cmos[0x0B] & 2) return rtc_val(m, h);
    int h12 = h % 12 ? h % 12 : 12;
    return (uint8_t)(rtc_val(m, h12) | (h >= 12 ? 0x80 : 0));
}

static uint8_t cmos_in(xt_t *m)
{
    int i = m->cmos_idx & 0x7F;
    if (i <= 9 && i != 1 && i != 3 && i != 5) {     /* 1, 3, 5: the alarm, as written */
        time_t t = time(NULL);
        struct tm tm;
        localtime_r(&t, &tm);
        switch (i) {
        case 0: return rtc_val(m, tm.tm_sec);
        case 2: return rtc_val(m, tm.tm_min);
        case 4: return rtc_hour(m, tm.tm_hour);
        case 6: return rtc_val(m, tm.tm_wday + 1);
        case 7: return rtc_val(m, tm.tm_mday);
        case 8: return rtc_val(m, tm.tm_mon + 1);
        default: return rtc_val(m, tm.tm_year % 100);
        }
    }
    if (i == 0x0A) {
        /* update in progress: a short window each second */
        return (uint8_t)((m->cmos[0x0A] & 0x7F) | ((xt_now(m) % XT_PIT_HZ) < 2400 ? 0x80 : 0));
    }
    if (i == 0x0C) {                                /* the flags: read, they clear and IRQ 8 drops */
        uint8_t f = m->cmos[0x0C];
        m->cmos[0x0C] = 0;
        xt_irq_lower(m, 8);
        return f;
    }
    if (i == 0x32) {
        time_t t = time(NULL);
        struct tm tm;
        localtime_r(&t, &tm);
        return rtc_val(m, (tm.tm_year + 1900) / 100);
    }
    return m->cmos[i];
}

/* ---------------------------------------------------------------------------
 * The RTC's interrupts (IRQ 8): periodic at register A's rate, the update
 * ended once a second, the alarm; register B says which, register C what
 * came (read: cleared). An AT's; DOS extenders and Windows's timers may
 * ask for the periodic one.
 * ------------------------------------------------------------------------ */

static uint64_t rtc_period(xt_t *m)
{
    int rs = m->cmos[0x0A] & 15;
    if (!rs) return 0;
    uint32_t hz = rs == 1 ? 256 : rs == 2 ? 128 : 32768u >> (rs - 1);
    return XT_PIT_HZ / hz;
}

/* after register A or B changed, or a reset: when the next ones come */
static void rtc_schedule(xt_t *m)
{
    uint64_t p = rtc_period(m);
    m->rtc_next = (m->cmos[0x0B] & 0x40) && p ? m->ticks + p : UINT64_MAX;
    if (m->rtc_sec_next == UINT64_MAX || m->rtc_sec_next <= m->ticks)
        m->rtc_sec_next = m->ticks + XT_PIT_HZ - m->ticks % XT_PIT_HZ;
}

static void rtc_flag(xt_t *m, uint8_t f, uint8_t enable)
{
    m->cmos[0x0C] |= f;
    if (m->cmos[0x0B] & enable) {
        m->cmos[0x0C] |= 0x80;
        xt_irq(m, 8);
    }
}

static void rtc_tick(xt_t *m)
{
    if (m->ticks >= m->rtc_next) {
        rtc_flag(m, 0x40, 0x40);                    /* PF, PIE */
        uint64_t p = rtc_period(m);
        m->rtc_next = p && (m->cmos[0x0B] & 0x40) ? m->rtc_next + p : UINT64_MAX;
        if (m->rtc_next <= m->ticks) m->rtc_next = m->ticks + p;
    }
    if (m->ticks >= m->rtc_sec_next) {
        m->rtc_sec_next += XT_PIT_HZ;
        if (m->cmos[0x0B] & 0x80) return;           /* SET: the clock stopped */
        rtc_flag(m, 0x10, 0x10);                    /* UF, UIE */
        time_t t = time(NULL);
        struct tm tm;
        localtime_r(&t, &tm);
        /* the alarm: C0h-FFh, any value */
        bool hit = (m->cmos[1] >= 0xC0 || m->cmos[1] == rtc_val(m, tm.tm_sec)) &&
                   (m->cmos[3] >= 0xC0 || m->cmos[3] == rtc_val(m, tm.tm_min)) &&
                   (m->cmos[5] >= 0xC0 || m->cmos[5] == rtc_hour(m, tm.tm_hour));
        if (hit) rtc_flag(m, 0x20, 0x20);           /* AF, AIE */
    }
}

/* ---------------------------------------------------------------------------
 * DMA (the first controller, 8-bit channels)
 * ------------------------------------------------------------------------ */

static const uint8_t PAGE_CH[8] = { 0xFF, 2, 3, 1, 0xFF, 0xFF, 0xFF, 0 };   /* 81 82 83 87 */

static uint8_t dma_in(xt_t *m, uint16_t port)
{
    xt_dma_t *d = &m->dma;
    if (port < 8) {
        int ch = port >> 1;
        uint16_t v = (port & 1) ? d->count[ch] : d->addr[ch];
        uint8_t r = d->flip ? (uint8_t)(v >> 8) : (uint8_t)v;
        d->flip = !d->flip;
        return r;
    }
    if (port == 8) {
        uint8_t s = d->status;
        d->status &= 0xF0;
        return s;
    }
    return 0xFF;
}

static void dma_out(xt_t *m, uint16_t port, uint8_t v)
{
    xt_dma_t *d = &m->dma;
    if (port < 8) {
        int ch = port >> 1;
        uint16_t *r = (port & 1) ? &d->count[ch] : &d->addr[ch];
        uint16_t *b = (port & 1) ? &d->base_count[ch] : &d->base_addr[ch];
        if (!d->flip) *r = (uint16_t)((*r & 0xFF00) | v);
        else *r = (uint16_t)((*r & 0x00FF) | v << 8);
        *b = *r;
        d->flip = !d->flip;
        return;
    }
    switch (port) {
    case 0x0A:
        if (v & 4) d->mask |= (uint8_t)(1 << (v & 3));
        else d->mask &= (uint8_t)~(1 << (v & 3));
        break;
    case 0x0B: d->mode[v & 3] = v; break;
    case 0x0C: d->flip = false; break;
    case 0x0D: d->flip = false; d->mask = 0x0F; d->status = 0; break;
    case 0x0E: d->mask = 0; break;
    case 0x0F: d->mask = v & 0x0F; break;
    default: break;
    }
}

/* a byte from memory on a channel; -1 when it is masked */
int xt_dma_read(xt_t *m, int ch)
{
    xt_dma_t *d = &m->dma;
    if (d->mask & (1 << ch)) return -1;
    uint32_t a = (uint32_t)d->page[ch] << 16 | d->addr[ch];
    uint8_t v = xt_rb(m, a);
    if (d->mode[ch] & 0x20) d->addr[ch]--;
    else d->addr[ch]++;
    if (d->count[ch]-- == 0) {
        d->status |= (uint8_t)(1 << ch);
        if (d->mode[ch] & 0x10) {
            d->addr[ch] = d->base_addr[ch];
            d->count[ch] = d->base_count[ch];
        } else {
            d->mask |= (uint8_t)(1 << ch);
        }
    }
    return v;
}

/* ---------------------------------------------------------------------------
 * COM1 and the mouse on it
 * ------------------------------------------------------------------------ */

#define UART_BYTE_TICKS 8948        /* 9 bits at 1200 baud */

static void uart_irq(xt_t *m)
{
    xt_uart_t *u = &m->uart;
    bool want = ((u->ier & 1) && (u->lsr & 1)) || ((u->ier & 2) && u->thre_irq);
    if (want && (u->mcr & 8)) xt_irq(m, 4);
    else xt_irq_lower(m, 4);
}

static void uart_push(xt_t *m, uint8_t b)
{
    xt_uart_t *u = &m->uart;
    if (u->qn >= (int)sizeof u->q) return;
    u->q[(u->qh + u->qn) % sizeof u->q] = b;
    u->qn++;
}

static void mouse_packet(xt_t *m)
{
    xt_uart_t *u = &m->uart;
    int dx = u->dx, dy = u->dy;
    if (dx > 127) dx = 127;
    if (dx < -128) dx = -128;
    if (dy > 127) dy = 127;
    if (dy < -128) dy = -128;
    u->dx -= dx;
    u->dy -= dy;
    uint8_t b = u->btn;
    uart_push(m, (uint8_t)(0x40 | ((b & 1) << 5) | ((b & 2) << 3) | ((dy >> 4) & 0x0C) | ((dx >> 6) & 3)));
    uart_push(m, (uint8_t)(dx & 0x3F));
    uart_push(m, (uint8_t)(dy & 0x3F));
    u->btn_sent = b;
}

static void uart_tick(xt_t *m, uint64_t now)
{
    xt_uart_t *u = &m->uart;
    if (!m->cfg.mouse) return;
    if (now < u->next) return;
    if (!u->qn && (u->dx || u->dy || u->btn != u->btn_sent) && (u->mcr & 3) == 3) mouse_packet(m);
    if (!u->qn) return;
    if (u->lsr & 1) u->lsr |= 2;               /* overrun: the last was not read */
    u->rbr = u->q[u->qh];
    u->qh = (u->qh + 1) % (int)sizeof u->q;
    u->qn--;
    u->lsr |= 1;
    u->next = now + UART_BYTE_TICKS;
    uart_irq(m);
}

void xt_mouse(xt_t *m, int dx, int dy, uint8_t buttons)
{
    xt_uart_t *u = &m->uart;
    u->dx += dx;
    u->dy += dy;
    if (u->dx > 2000) u->dx = 2000;
    if (u->dx < -2000) u->dx = -2000;
    if (u->dy > 2000) u->dy = 2000;
    if (u->dy < -2000) u->dy = -2000;
    u->btn = buttons & 3;
}

static uint8_t uart_in(xt_t *m, int r)
{
    xt_uart_t *u = &m->uart;
    if (!m->cfg.mouse) return 0xFF;
    switch (r) {
    case 0:
        if (u->lcr & 0x80) return u->dll;
        u->lsr &= (uint8_t)~1;
        uart_irq(m);
        return u->rbr;
    case 1: return (u->lcr & 0x80) ? u->dlm : u->ier;
    case 2: {
        uint8_t id = 1;
        if ((u->ier & 1) && (u->lsr & 1)) id = 4;
        else if ((u->ier & 2) && u->thre_irq) {
            id = 2;
            u->thre_irq = false;
            uart_irq(m);
        }
        return id;
    }
    case 3: return u->lcr;
    case 4: return u->mcr;
    case 5: {
        uint8_t v = (uint8_t)(u->lsr | 0x60);
        u->lsr &= (uint8_t)~0x1E;
        return v;
    }
    case 6:
        /* the mouse draws its power from DTR/RTS: CTS, DSR as they are */
        return (uint8_t)(((u->mcr & 2) ? 0x10 : 0) | ((u->mcr & 1) ? 0x20 : 0));
    default: return u->scr;
    }
}

static void uart_out(xt_t *m, int r, uint8_t v)
{
    xt_uart_t *u = &m->uart;
#ifdef XT_TRACE
    if (getenv("XT_UART")) fprintf(stderr, "uart out %d = %02X at %04X:%04X\n", r, v, m->s[XS_CS], m->ip);
#endif
    if (!m->cfg.mouse) return;
    switch (r) {
    case 0:
        if (u->lcr & 0x80) u->dll = v;
        else {
            u->thre_irq = true;                 /* sent at once */
            uart_irq(m);
        }
        break;
    case 1:
        if (u->lcr & 0x80) u->dlm = v;
        else {
            u->ier = v & 0x0F;
            if (u->ier & 2) u->thre_irq = true;
            uart_irq(m);
        }
        break;
    case 3: u->lcr = v; break;
    case 4: {
        bool was = (u->mcr & 3) == 3;
        u->mcr = v & 0x1F;
        if (!was && (u->mcr & 3) == 3) {
            /* the mouse powers up: it says who it is */
            u->qn = 0;
            u->dx = u->dy = 0;
            u->btn_sent = u->btn;
            uart_push(m, 'M');
            u->next = xt_now(m) + 4 * UART_BYTE_TICKS;
        }
        uart_irq(m);
        break;
    }
    case 7: u->scr = v; break;
    default: break;
    }
}

/* ---------------------------------------------------------------------------
 * The game port
 * ------------------------------------------------------------------------ */

void xt_joystick(xt_t *m, int x, int y, int x2, int y2, uint8_t buttons)
{
    int v[4] = { x, y, x2, y2 };
    for (int i = 0; i < 4; i++) m->joy.pos[i] = (uint8_t)((v[i] + 32768) >> 8);
    m->joy.btn = buttons;
}

static uint8_t joy_in(xt_t *m)
{
    if (!m->cfg.joy) return 0xFF;
    uint64_t el = xt_now(m) - m->joy.fired;
    uint8_t r = (uint8_t)(~(m->joy.btn << 4) & 0xF0);
    for (int i = 0; i < 4; i++) {
        uint32_t len = 30u + m->joy.pos[i] * 1300u / 255u;
        if (i >= 2) continue;                   /* one stick: B's axes never answer */
        if (el < len) r |= (uint8_t)(1 << i);
    }
    return (uint8_t)(r | 0x0C);
}

/* ---------------------------------------------------------------------------
 * Ports
 * ------------------------------------------------------------------------ */

static uint8_t xt_in_(xt_t *m, uint16_t port);
uint8_t xt_in(xt_t *m, uint16_t port)
{
    m->activity++;                              /* a program that looks at a port is busy */
    uint8_t v = xt_in_(m, port);
#ifdef XT_TRACE
    if (getenv("XT_PORTS")) fprintf(stderr, "in  %03X = %02X at %04X:%04X\n", port, v, m->s[XS_CS], m->ip);
#endif
    return v;
}

static uint8_t xt_in_(xt_t *m, uint16_t port)
{
    if (port < 0x10) return dma_in(m, port);
    switch (port) {
    case 0x20: case 0x21: return pic_in(m, 0, port & 1);
    case 0xA0: case 0xA1: return m->cfg.cpu == XT_CPU_286 ? pic_in(m, 1, port & 1) : 0xFF;
    case 0x40: case 0x41: case 0x42: return pit_in(m, port & 3);
    case 0x60: return kbd_read(m);
    case 0x61: {
        uint64_t now = xt_now(m);
        uint8_t v = (uint8_t)(m->snd.port61 & 0x0F);
        if ((now / 18) & 1) v |= 0x10;          /* the refresh: every 15 us */
        if (xt_pit2_out(m, now)) v |= 0x20;
        return v;
    }
    case 0x62: return xt_pit2_out(m, xt_now(m)) ? 0x20 : 0x00;
    case 0x64: {
        uint8_t s = 0x14;
        if (m->kbd.full) s |= 1;
        return s;
    }
    case 0x70: return m->cmos_idx;
    case 0x71: return cmos_in(m);
    case 0x81: return m->dma.page[2];
    case 0x82: return m->dma.page[3];
    case 0x83: return m->dma.page[1];
    case 0x87: return m->dma.page[0];
    case 0x92: return (uint8_t)((m->sysctl & ~3) | (m->a20 ? 2 : 0));
    case 0x201: return joy_in(m);
    default: break;
    }
    if (port >= 0x3F8 && port <= 0x3FF) return uart_in(m, port & 7);
    if ((port >= 0x3B0 && port <= 0x3DF)) return xt_video_in(m, port);
    if ((port >= 0x220 && port <= 0x22F) || port == 0x388 || port == 0x389) return xt_sound_in(m, port);
    return 0xFF;
}

void xt_out(xt_t *m, uint16_t port, uint8_t v)
{
#ifdef XT_TRACE
    if (getenv("XT_PORTS")) fprintf(stderr, "out %03X = %02X at %04X:%04X\n", port, v, m->s[XS_CS], m->ip);
#endif
    if (port != 0x20 && port != 0xA0) m->activity++;     /* an EOI is no sign of life */
    if (port < 0x10) {
        dma_out(m, port, v);
        return;
    }
    switch (port) {
    case 0x20: case 0x21: pic_out(m, 0, port & 1, v); return;
    case 0xA0: case 0xA1: if (m->cfg.cpu == XT_CPU_286) pic_out(m, 1, port & 1, v); return;
    case 0x40: case 0x41: case 0x42: case 0x43: pit_out(m, port & 3, v); return;
    case 0x60: kbd_data(m, v); return;
    case 0x61: {
        uint8_t old = m->snd.port61;
        if ((old ^ v) & 3) xt_sound_run(m);
        m->snd.port61 = v;
        m->pit[2].gate = v & 1;
        if ((v & 1) && !(old & 1) && (m->pit[2].mode == 1 || m->pit[2].mode == 5)) m->pit[2].start = xt_now(m);
        if ((v & 0x80) && m->kbd.full) {         /* the XT's acknowledge */
            m->kbd.full = false;
            m->kbd.next = xt_now(m) + KBD_GAP;
        }
        if ((old ^ v) & 3) xt_sound_spk(m);
        return;
    }
    case 0x64: kbd_cmd(m, v); return;
    case 0x70: m->cmos_idx = v; return;
    case 0x71: {
        int i = m->cmos_idx & 0x7F;
        if (i == 0x0C || i == 0x0D) return;         /* read only */
        m->cmos[i] = i == 0x0A ? (uint8_t)(v & 0x7F) : v;
        if (i == 0x0A || i == 0x0B) rtc_schedule(m);
        return;
    }
    case 0x81: m->dma.page[2] = v; return;
    case 0x82: m->dma.page[3] = v; return;
    case 0x83: m->dma.page[1] = v; return;
    case 0x87: m->dma.page[0] = v; return;
    case 0x92:                                  /* the "fast" A20 and reset */
        if (m->cfg.cpu == XT_CPU_286) {
            xt_set_a20(m, (v & 2) != 0);
            if ((v & 1) && !(m->sysctl & 1)) xt_cpu_reset_request(m);
        }
        m->sysctl = v;
        return;
    case 0x201: m->joy.fired = xt_now(m); return;
    default: break;
    }
    (void)PAGE_CH;
    if (port >= 0x3F8 && port <= 0x3FF) {
        uart_out(m, port & 7, v);
        return;
    }
    if (port >= 0x3B0 && port <= 0x3DF) {
        xt_video_out(m, port, v);
        return;
    }
    if ((port >= 0x220 && port <= 0x22F) || port == 0x388 || port == 0x389) xt_sound_out(m, port, v);
}

/* ---------------------------------------------------------------------------
 * Memory
 * ------------------------------------------------------------------------ */

void xt_set_a20(xt_t *m, bool on)
{
    if (m->a20 == on && m->amask) return;
    m->a20 = on;
    m->amask = on ? 0xFFFFFF : 0xFFFFF;
    xt_cpu_remap(m);                            /* the windows across 1 MB */
}

uint8_t xt_mem_rd(xt_t *m, uint32_t a)
{
    uint32_t pg = a >> 16;
    if (pg == 0xA) return xt_vga_rd(m, a);
    if (pg == 0xB) return m->mem[a];
    return 0xFF;
}

void xt_mem_wr(xt_t *m, uint32_t a, uint8_t v)
{
    uint32_t pg = a >> 16;
    m->activity++;
    if (pg == 0xA) {
        xt_vga_wr(m, a, v);
        return;
    }
    if (pg == 0xB) {
        m->mem[a] = v;
        m->v.dirty = true;
    }
}

void xt_map(xt_t *m)
{
    int ram_pages = m->cfg.mem_kb / 64;
    int top = (int)(m->mem_size >> 16);         /* 16 + the extended's pages */
    for (int i = 0; i < 256; i++) {
        m->rd[i] = m->wr[i] = NULL;
        if (i < ram_pages || (i >= 16 && i < top)) m->rd[i] = m->wr[i] = m->mem + (uint32_t)i * 0x10000;
    }
    m->rd[0xFF] = m->rom;                       /* the ROM again under 16 MB, as an AT */
    /* a last part page (640 KB is 10 whole ones) */
    m->rd[0xB] = m->mem + 0xB0000;              /* reads straight, writes mark the picture */
    m->rd[0xF] = m->rom;
    if (m->v.card == XT_VID_EGA || m->v.card == XT_VID_VGA) {
        /* the planes go through xt_vga_rd/wr; chain-4 reads straight */
        bool chain4 = (m->v.seq[4] & 8) != 0;
        bool simple = chain4 && (m->v.gc[5] & 0x08) == 0;
        if (simple) m->rd[0xA] = m->vram;
    }
    xt_cpu_remap(m);
}

/* ---------------------------------------------------------------------------
 * Life
 * ------------------------------------------------------------------------ */

bool xt_init(xt_t *m, const xt_config_t *cfg)
{
    memset(m, 0, sizeof *m);
    m->cfg = *cfg;
    if (m->cfg.mem_kb < 128 || m->cfg.mem_kb > 640) m->cfg.mem_kb = 640;
    m->cfg.mem_kb &= ~63;
    if (m->cfg.cpu != XT_CPU_286 || m->cfg.ext_kb < 0) m->cfg.ext_kb = 0;
    if (m->cfg.ext_kb > XT_EXT_MAX_KB) m->cfg.ext_kb = XT_EXT_MAX_KB;
    m->cfg.ext_kb &= ~63;
    m->mem_size = XT_MEM_SIZE + (uint32_t)m->cfg.ext_kb * 1024;
    m->mem = psram(m->mem_size);
    m->vram = psram(256 * 1024);
    m->fb = psram(XT_FB_W * XT_FB_H);
    if (!m->mem || !m->vram || !m->fb) {
        xt_free(m);
        return false;
    }
    m->rom = m->mem + 0xF0000;
    xt_set_speed(m, m->cfg.cpu, m->cfg.khz ? m->cfg.khz : 4772);
    xt_video_init(m);
    xt_sound_init(m);
    if (!m->snd.pcm || (m->cfg.adlib && !m->snd.opl)) {
        xt_free(m);
        return false;
    }
    return true;
}

void xt_free(xt_t *m)
{
    xt_sound_free(m);
    for (int i = 0; i < XT_DRIVES; i++) {
        xt_disk_close(m->disk[i]);
        m->disk[i] = NULL;
    }
    free(m->mem);
    free(m->vram);
    free(m->fb);
    m->mem = m->vram = m->fb = NULL;
}

void xt_reset(xt_t *m)
{
    memset(m->mem, 0, m->mem_size);
    m->a20 = false;
    m->amask = 0xFFFFF;
    m->cpu_reset = false;
    memset(m->vram, 0, 256 * 1024);
    memset(m->pic, 0, sizeof m->pic);
    m->pic[0].imr = m->pic[1].imr = 0xFF;
    m->pic[0].vec = 8;
    m->pic[1].vec = 0x70;
    memset(m->pit, 0, sizeof m->pit);
    for (int i = 0; i < 3; i++) {
        m->pit[i].gate = i != 2;
        m->pit[i].rw = 3;
    }
    m->pit0_next = UINT64_MAX;
    memset(&m->kbd, 0, sizeof m->kbd);
    memset(&m->uart, 0, sizeof m->uart);
    m->uart.lsr = 0x60;
    memset(&m->dma, 0, sizeof m->dma);
    m->dma.mask = 0x0F;
    memset(m->cmos, 0, sizeof m->cmos);
    m->cmos[0x0A] = 0x26;                       /* 32 kHz, 1024 Hz periodic (when asked) */
    m->cmos[0x0B] = 0x02;                       /* 24 hours, BCD, no interrupts */
    m->rtc_next = UINT64_MAX;
    m->rtc_sec_next = UINT64_MAX;
    m->cmos[0x0D] = 0x80;                       /* the battery is good */
    m->cmos[0x10] = 0x40;                       /* a 1.44 MB drive A: */
    m->cmos[0x14] = 0x01;                       /* equipment */
    m->cmos[0x15] = (uint8_t)m->cfg.mem_kb;
    m->cmos[0x16] = (uint8_t)(m->cfg.mem_kb >> 8);
    m->cmos[0x17] = m->cmos[0x30] = (uint8_t)m->cfg.ext_kb;    /* the extended, KB */
    m->cmos[0x18] = m->cmos[0x31] = (uint8_t)(m->cfg.ext_kb >> 8);
    m->cmos[0x12] = 0x00;                       /* no hard disk types: the BIOS's own */
    {
        unsigned sum = 0;                       /* the checksum of 10h-2Dh */
        for (int i = 0x10; i <= 0x2D; i++) sum += m->cmos[i];
        m->cmos[0x2E] = (uint8_t)(sum >> 8);
        m->cmos[0x2F] = (uint8_t)sum;
    }
    m->kbd.cmdbyte = 0x45;
    m->reboot = false;
    m->halted = false;
    m->joy.fired = 0;
    m->changed[0] = m->changed[1] = true;
    xt_cpu_reset(m);
    xt_video_reset(m);
    xt_sound_reset(m);
    xt_bios_init(m);
    xt_map(m);
    m->v.frame_start = m->ticks;
}

/* ---------------------------------------------------------------------------
 * A frame
 * ------------------------------------------------------------------------ */

static uint64_t next_event(xt_t *m, uint64_t end)
{
    uint64_t n = end;
    if (m->pit0_next < n) n = m->pit0_next;
    if (m->kbd.qn && !m->kbd.full) {
        uint64_t k = m->kbd.next > m->ticks ? m->kbd.next : m->ticks + 1;
        if (k < n) n = k;
    }
    if (m->cfg.mouse && (m->uart.qn || m->uart.dx || m->uart.dy || m->uart.btn != m->uart.btn_sent)) {
        uint64_t k = m->uart.next > m->ticks ? m->uart.next : m->ticks + 1;
        if (k < n) n = k;
    }
    if (m->cfg.cpu == XT_CPU_286) {
        if (m->rtc_next < n) n = m->rtc_next;
        if ((m->cmos[0x0B] & 0x30) && m->rtc_sec_next < n) n = m->rtc_sec_next;
    }
    uint64_t s = xt_sound_next(m);
    if (s < n) n = s;
    if (n > m->ticks + SLICE_MAX) n = m->ticks + SLICE_MAX;
    if (n <= m->ticks) n = m->ticks + 1;
    return n;
}

bool xt_frame(xt_t *m)
{
    xt_frame_cpu(m);
    return xt_video_render(m);
}

/* the frame's time without the picture (the app takes a snapshot instead) */
#define RESET_CYC 400

void xt_frame_cpu(xt_t *m)
{
    xt_video_frame_timing(m);
    uint64_t end = m->v.frame_start + m->v.frame_ticks;
    while (m->ticks < end) {
        uint64_t next = next_event(m, end);
        uint64_t cy = (next - m->ticks) * m->cpt + m->cfrac;
        m->cfrac = (uint32_t)(cy & 0xFFFF);
        int32_t budget = (int32_t)(cy >> 16);
        m->cyc += budget;
        m->slice_cyc = m->cyc;
        m->slice_end = next;
        if (m->cyc > 0) xt_cpu_run(m);
        /* the 286 back to real mode, and on in the same slice: Windows's
         * DOSX comes back for every call to DOS or the BIOS, and the rest
         * of the slice (to the next event, up to a frame) was lost each
         * time. The reset and the POST to the shutdown byte: ~50 us of an
         * 8 MHz AT, RESET_CYC */
        while (m->cpu_reset) {
            int32_t rest = m->reset_cyc - RESET_CYC;
            xt_bios_warm_reset(m);
            m->cyc = rest;
            if (m->cyc > 0 && !m->halted) xt_cpu_run(m);
        }
        if (m->halted) {
            m->slept = true;
            if (m->cyc > 0) m->cyc = 0;
        }
        m->slice_cyc = m->cyc;
        m->ticks = next;
        if (m->ticks >= m->pit0_next) pit0_fire(m);
        if (m->ticks >= m->rtc_next || m->ticks >= m->rtc_sec_next) rtc_tick(m);
        kbd_tick(m, m->ticks);
        uart_tick(m, m->ticks);
        xt_sound_tick(m);
        if (m->reboot) break;
    }
    m->v.frame_start = end;
    if (m->ticks < end) m->ticks = end;
    xt_sound_run(m);
    m->v.blink++;
}
