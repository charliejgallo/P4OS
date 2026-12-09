/*
 * P4OS - Commodore 64: a Z80, for the C128's CP/M.
 *
 * Every instruction, the CB, ED, DD and FD prefixes and DDCB/FDCB, with
 * the undocumented flag bits (3 and 5) and MEMPTR, interrupt modes 0, 1
 * and 2 and the NMI. One instruction at a time through four callbacks; the
 * T-states it took come back. Written for the app; checked with Frank
 * Cringle's ZEXDOC on the Mac.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint8_t  a, f, b, c, d, e, h, l;
    uint8_t  a2, f2, b2, c2, d2, e2, h2, l2;
    uint16_t ix, iy, sp, pc, wz;
    uint8_t  i, r, iff1, iff2, im;
    uint8_t  halted, ei_delay;
    uint8_t  nmi_prev, nmi_pend;
} cz80_t;

typedef struct {
    void    *ctx;
    uint8_t (*rd)(void *ctx, uint16_t a);
    void    (*wr)(void *ctx, uint16_t a, uint8_t v);
    uint8_t (*in)(void *ctx, uint16_t port);
    void    (*out)(void *ctx, uint16_t port, uint8_t v);
} cz80_bus_t;

void cz80_reset(cz80_t *z);
/* One instruction, or the interrupt waiting (int_line: the INT pin is
 * low; nmi: the NMI pin is low, taken on its edge). Returns T-states. */
int  cz80_step(cz80_t *z, const cz80_bus_t *bus, bool int_line, bool nmi);
