/*
 * P4OS - Commodore 64: the two 6526 CIAs.
 *
 * The timers are not ticked a cycle at a time: each CIA remembers its
 * counters as of a clock ('tclk') and brings them up to date when it is
 * read, written, or when the scheduler reaches the next underflow, which
 * it always knows (c64_cia_next). Interrupts come out at that underflow's
 * instruction boundary. CIA1 interrupts the CPU, CIA2 makes an NMI.
 *
 * CIA1's ports are the keyboard matrix and the two joysticks (a joystick
 * in port 2 drives the matrix's columns, as on the real machine: some
 * keys type themselves while it is pushed). CIA2's port A chooses the
 * VIC's bank and drives the serial bus to the drive.
 *
 * Simplified: no start delay of the timers, no CNT pin (a timer counting
 * CNT stands still), and the serial register sends its byte at once.
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2", "jump-tables", "tree-switch-conversion")
#endif

#include "c64.h"

#include <string.h>

#define FAR 0x40000000u                 /* "never", ahead of the clock         */

static inline c64_cia_t *cia_of(c64_t *m, int n) { return n ? &m->cia2 : &m->cia1; }

static void irq_out(c64_t *m, int n)
{
    c64_cia_t *c = cia_of(m, n);
    if (!c->irq && (c->icr & c->mask & 0x1F)) c->irq = 1;
    if (n) c64_nmi_set(m, C64_NMI_CIA2, c->irq);
    else c64_irq_set(m, C64_IRQ_CIA1, c->irq);
}

static void next_times(c64_cia_t *c)
{
    bool a_run = (c->cra & 0x21) == 0x01;
    c->next_a = a_run ? c->tclk + c->ta + 1 : c->tclk + FAR;
    int bm = (c->crb >> 5) & 3;
    if (!(c->crb & 1) || bm == 1) c->next_b = c->tclk + FAR;
    else if (bm == 0) c->next_b = c->tclk + c->tb + 1;
    else c->next_b = c->next_a;                     /* counting A's underflows */
}

/* Brings the counters up to 'now'. */
static void update(c64_cia_t *c, uint32_t now)
{
    uint32_t dt = now - c->tclk;
    if ((int32_t)dt <= 0) return;
    c->tclk = now;
    uint32_t ua = 0;
    if ((c->cra & 0x21) == 0x01) {
        if (dt <= c->ta) {
            c->ta = (uint16_t)(c->ta - dt);
        } else {
            uint32_t rest = dt - c->ta - 1;
            ua = 1;
            if (c->cra & 0x08) {
                c->cra &= (uint8_t)~1;
                c->ta = c->la;
            } else {
                uint32_t period = (uint32_t)c->la + 1;
                ua += rest / period;
                c->ta = (uint16_t)(c->la - rest % period);
            }
            c->icr |= 0x01;
            if ((c->cra & 0x40) && c->sdr_bits) {
                /* the serial register shifts on A's underflows: a bit every two */
                uint32_t bits = ua / 2 + 1;
                if (bits >= c->sdr_bits) {
                    c->sdr_bits = 0;
                    c->icr |= 0x08;
                } else {
                    c->sdr_bits = (uint8_t)(c->sdr_bits - bits);
                }
            }
        }
    }
    if (c->crb & 1) {
        int bm = (c->crb >> 5) & 3;
        uint32_t steps = bm == 0 ? dt : bm >= 2 ? ua : 0;
        if (steps) {
            if (steps <= c->tb) {
                c->tb = (uint16_t)(c->tb - steps);
            } else {
                uint32_t rest = steps - c->tb - 1;
                if (c->crb & 0x08) {
                    c->crb &= (uint8_t)~1;
                    c->tb = c->lb;
                } else {
                    uint32_t period = (uint32_t)c->lb + 1;
                    c->tb = (uint16_t)(c->lb - rest % period);
                }
                c->icr |= 0x02;
            }
        }
    }
}

uint32_t c64_cia_next(c64_t *m, int n)
{
    c64_cia_t *c = cia_of(m, n);
    return c64_after(c->next_b, c->next_a) ? c->next_a : c->next_b;
}

void c64_cia_event(c64_t *m, int n)
{
    c64_cia_t *c = cia_of(m, n);
    update(c, m->clk);
    next_times(c);
    irq_out(m, n);
}

void c64_cia_flag(c64_t *m, int n)
{
    c64_cia_t *c = cia_of(m, n);
    c->icr |= 0x10;
    irq_out(m, n);
}

/* ---------------------------------------------------------------------------
 * TOD: tenths, seconds, minutes, hours (12 h, PM in bit 7), BCD
 * ------------------------------------------------------------------------ */

static uint8_t bcd_inc(uint8_t v) { return (uint8_t)((v & 0x0F) == 9 ? (v & 0xF0) + 0x10 : v + 1); }

void c64_cia_tod_tick(c64_t *m, int n)
{
    c64_cia_t *c = cia_of(m, n);
    if (c->tod_stopped) return;
    c->tod_div++;
    if (c->tod_div < ((c->cra & 0x80) ? 5 : 6)) return;
    c->tod_div = 0;
    c->tod[0] = (uint8_t)((c->tod[0] + 1) & 0x0F);
    if (c->tod[0] >= 10) {
        c->tod[0] = 0;
        c->tod[1] = bcd_inc(c->tod[1]);
        if (c->tod[1] >= 0x60) {
            c->tod[1] = 0;
            c->tod[2] = bcd_inc(c->tod[2]);
            if (c->tod[2] >= 0x60) {
                c->tod[2] = 0;
                uint8_t h = c->tod[3] & 0x1F, pm = c->tod[3] & 0x80;
                if (h == 0x11) {
                    h = 0x12;
                    pm ^= 0x80;
                } else if (h == 0x12) {
                    h = 0x01;
                } else {
                    h = bcd_inc(h);
                }
                c->tod[3] = (uint8_t)(h | pm);
            }
        }
    }
    if (!memcmp(c->tod, c->alarm, 4)) {
        c->icr |= 0x04;
        irq_out(m, n);
    }
}

/* ---------------------------------------------------------------------------
 * The ports
 * ------------------------------------------------------------------------ */

static uint8_t kbd_cols(const c64_t *m, uint8_t pa)
{
    /* rows (port B) pulled low by the keys of the columns port A selects */
    uint8_t pb = 0xFF;
    for (int col = 0; col < 8; col++)
        if (!(pa & (1 << col))) pb &= (uint8_t)~m->kbd[col];
    /* the C128's three more columns, driven by the VIC-IIe's $D02F */
    if (m->c128_hw)
        for (int k = 0; k < 3; k++)
            if (!(m->kext & (1 << k))) pb &= (uint8_t)~m->kbd_ext[k];
    return pb;
}

static uint8_t kbd_rows(const c64_t *m, uint8_t pb)
{
    uint8_t pa = 0xFF;
    for (int col = 0; col < 8; col++)
        if (m->kbd[col] & ~pb) pa &= (uint8_t)~(1 << col);
    return pa;
}

static uint8_t cia1_pa(const c64_t *m)
{
    const c64_cia_t *c = &m->cia1;
    uint8_t pa = (uint8_t)((c->pra | ~c->ddra) & ~(m->joy[1] & 0x1F));
    uint8_t pb = (uint8_t)((c->prb | ~c->ddrb) & ~(m->joy[0] & 0x1F));
    return (uint8_t)(pa & kbd_rows(m, pb));
}

static uint8_t cia1_pb(const c64_t *m)
{
    const c64_cia_t *c = &m->cia1;
    uint8_t pa = (uint8_t)((c->pra | ~c->ddra) & ~(m->joy[1] & 0x1F));
    uint8_t pb = (uint8_t)((c->prb | ~c->ddrb) & ~(m->joy[0] & 0x1F));
    return (uint8_t)(pb & kbd_cols(m, pa));
}

static void cia2_pa_out(c64_t *m)
{
    c64_cia_t *c = &m->cia2;
    uint8_t out = (uint8_t)(c->pra | ~c->ddra);
    uint16_t bank = (uint16_t)((3 - (out & 3)) << 14);
    if (bank != m->vic.bank) {
        c64_vic_catch_up(m);
        m->vic.bank = bank;
        c64_vic_remap(m);
    }
    uint8_t atn = (out >> 3) & 1, clk = (out >> 4) & 1, data = (out >> 5) & 1;
    if (atn != m->iec_atn || clk != m->iec_clk || data != m->iec_data) {
        c64_drive_sync(m);
        m->iec_atn = atn;
        m->iec_clk = clk;
        m->iec_data = data;
        c64_iec_changed(m);
    }
}

/* ---------------------------------------------------------------------------
 * Registers
 * ------------------------------------------------------------------------ */

uint8_t c64_cia_read(c64_t *m, int n, uint8_t r)
{
    c64_cia_t *c = cia_of(m, n);
    switch (r) {
    case 0x0:
        if (!n) return cia1_pa(m);
        c64_drive_sync(m);
        return (uint8_t)(((c->pra | ~c->ddra) & 0x3F) | c64_iec_read(m));
    case 0x1:
        if (!n) return cia1_pb(m);
        return (uint8_t)(c->prb | ~c->ddrb);
    case 0x2: return c->ddra;
    case 0x3: return c->ddrb;
    case 0x4: update(c, m->clk); return (uint8_t)c->ta;
    case 0x5: update(c, m->clk); return (uint8_t)(c->ta >> 8);
    case 0x6: update(c, m->clk); return (uint8_t)c->tb;
    case 0x7: update(c, m->clk); return (uint8_t)(c->tb >> 8);
    case 0x8: {
        uint8_t v = c->tod_latched ? c->latch[0] : c->tod[0];
        c->tod_latched = 0;
        return v;
    }
    case 0x9: return c->tod_latched ? c->latch[1] : c->tod[1];
    case 0xA: return c->tod_latched ? c->latch[2] : c->tod[2];
    case 0xB:
        if (!c->tod_latched) {
            memcpy(c->latch, c->tod, 4);
            c->tod_latched = 1;
        }
        return c->latch[3];
    case 0xC: return c->sdr;
    case 0xD: {
        update(c, m->clk);
        uint8_t v = (uint8_t)(c->icr | (c->irq ? 0x80 : 0));
        c->icr = 0;
        c->irq = 0;
        next_times(c);
        irq_out(m, n);
        return v;
    }
    case 0xE: return c->cra & (uint8_t)~0x10;
    default:  return c->crb & (uint8_t)~0x10;
    }
}

void c64_cia_write(c64_t *m, int n, uint8_t r, uint8_t v)
{
    c64_cia_t *c = cia_of(m, n);
    switch (r) {
    case 0x0:
        c->pra = v;
        if (n) cia2_pa_out(m);
        return;
    case 0x1: c->prb = v; return;
    case 0x2:
        c->ddra = v;
        if (n) cia2_pa_out(m);
        return;
    case 0x3: c->ddrb = v; return;
    case 0x4: update(c, m->clk); c->la = (uint16_t)((c->la & 0xFF00) | v); break;
    case 0x5:
        update(c, m->clk);
        c->la = (uint16_t)((c->la & 0xFF) | (v << 8));
        if (!(c->cra & 1)) c->ta = c->la;
        break;
    case 0x6: update(c, m->clk); c->lb = (uint16_t)((c->lb & 0xFF00) | v); break;
    case 0x7:
        update(c, m->clk);
        c->lb = (uint16_t)((c->lb & 0xFF) | (v << 8));
        if (!(c->crb & 1)) c->tb = c->lb;
        break;
    case 0x8: case 0x9: case 0xA: case 0xB: {
        int i = r - 8;
        if (i == 3) {
            uint8_t h = v & 0x9F;
            if ((h & 0x1F) == 0x12 && !(c->crb & 0x80)) h ^= 0x80;  /* the 6526's quirk */
            v = h;
        }
        if (c->crb & 0x80) {
            c->alarm[i] = v;
        } else {
            c->tod[i] = v;
            if (i == 3) c->tod_stopped = 1;
            if (i == 0) c->tod_stopped = 0;
        }
        return;
    }
    case 0xC:
        c->sdr = v;
        if (c->cra & 0x40) c->sdr_bits = 8;
        if ((c->cra & 0x41) == 0x40) {
            c->sdr_bits = 0;
            c->icr |= 0x08;
            irq_out(m, n);
        }
        break;
    case 0xD:
        update(c, m->clk);
        if (v & 0x80) c->mask |= v & 0x1F;
        else c->mask &= (uint8_t)~(v & 0x1F);
        irq_out(m, n);
        break;
    case 0xE:
        update(c, m->clk);
        if (v & 0x10) c->ta = c->la;
        c->cra = v & (uint8_t)~0x10;
        break;
    case 0xF:
        update(c, m->clk);
        if (v & 0x10) c->tb = c->lb;
        c->crb = v & (uint8_t)~0x10;
        break;
    }
    next_times(c);
    c64_sched(m);
}

void c64_cia_reset(c64_cia_t *c)
{
    uint32_t t = c->tclk;
    memset(c, 0, sizeof *c);
    c->tclk = t;
    c->ta = c->tb = c->la = c->lb = 0xFFFF;
    c->tod[3] = 0x01;
    c->tod_stopped = 1;
    next_times(c);
}
