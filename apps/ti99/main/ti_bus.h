/*
 * P4OS - TI-99/4A: the memory bus, as the CPU sees it (ti_cpu.c and
 * ti_mach.c only).
 *
 * The TMS9900 reads and writes whole words at even addresses, big-endian;
 * a byte instruction reads the word and, to write, writes it back with
 * one of its halves changed. The scratchpad (>8000->83FF, its 256 bytes
 * four times over) and the console ROM are on the 16-bit bus and cost
 * nothing more; everything else goes through the 8-bit multiplexer, four
 * wait states an access. The pages that are plain memory are read and
 * written through pointers; the rest (the ports at >8400->9FFF, the
 * cartridge's bank switching, the disk controller's registers) through
 * ti_mach.c.
 */
#pragma once

#include "ti_mach.h"

static inline uint16_t ti_rd16(ti_mach_t *m, uint16_t a)
{
    a &= 0xFFFE;
    if ((a & 0xFC00) == 0x8000) {
        const uint8_t *s = m->scratch + (a & 0xFF);
        return (uint16_t)(s[0] << 8 | s[1]);
    }
    unsigned pg = a >> 13;
    const uint8_t *p = m->rdp[pg];
    if (p) {
        m->clk += m->wait[pg];
        p += a & 0x1FFF;
        return (uint16_t)(p[0] << 8 | p[1]);
    }
    return ti_rd16_slow(m, a);
}

static inline void ti_wr16(ti_mach_t *m, uint16_t a, uint16_t v)
{
    a &= 0xFFFE;
    if ((a & 0xFC00) == 0x8000) {
        uint8_t *s = m->scratch + (a & 0xFF);
        s[0] = (uint8_t)(v >> 8);
        s[1] = (uint8_t)v;
        return;
    }
    unsigned pg = a >> 13;
    uint8_t *p = m->wrp[pg];
    if (p) {
        m->clk += m->wait[pg];
        p += a & 0x1FFF;
        p[0] = (uint8_t)(v >> 8);
        p[1] = (uint8_t)v;
        return;
    }
    ti_wr16_slow(m, a, v);
}
