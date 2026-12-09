/*
 * P4OS - Commodore 64: tapes and starting things.
 *
 * A .tap is the datasette's pulses as they were recorded: each one, when
 * its time comes, pulls CIA1's FLAG line, which is all the KERNAL's tape
 * routines (and the turbo loaders') listen to. The tape moves while PLAY
 * is down and the processor port's motor bit says so.
 *
 * A .t64 is not a tape at all but a container of programs: LOAD from
 * device 1 takes them straight out of it (c64_drive.c's fast_load).
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2", "jump-tables", "tree-switch-conversion")
#endif

#include "c64.h"

#include <stdlib.h>
#include <string.h>

static uint32_t next_pulse(c64_t *m)
{
    if (m->tape_pos >= m->tape_len) return 0;
    uint8_t b = m->tape[m->tape_pos++];
    if (b) return (uint32_t)b * 8;
    if (m->tape_ver == 0) return 256 * 8;
    if (m->tape_pos + 3 > m->tape_len) {
        m->tape_pos = m->tape_len;
        return 0;
    }
    uint32_t v = m->tape[m->tape_pos] | m->tape[m->tape_pos + 1] << 8 | (uint32_t)m->tape[m->tape_pos + 2] << 16;
    m->tape_pos += 3;
    return v ? v : 1;
}

void c64_tape_event(c64_t *m)
{
    c64_cia_flag(m, 0);
    uint32_t p = next_pulse(m);
    if (!p) {
        m->tape_play = 0;                           /* the end of the tape */
        m->ram[1] = (uint8_t)((m->port_out & m->port_ddr) | (0x17 & ~m->port_ddr));
        return;
    }
    m->tape_next += p;
    if (c64_after(m->clk, m->tape_next)) m->tape_next = m->clk + 1;
}

void c64_tape_motor(c64_t *m)
{
    uint8_t on = (m->port_ddr & 0x20) && !(m->port_out & 0x20);
    if (on && !m->tape_motor && m->tape) {
        uint32_t p = next_pulse(m);
        m->tape_next = m->clk + (p ? p : 1000);
    }
    m->tape_motor = on;
}

void c64_tape_play(c64_t *m, bool play)
{
    m->tape_play = play && m->tape;
    m->ram[1] = (uint8_t)((m->port_out & m->port_ddr) |
                          ((0x07 | (m->tape_play ? 0 : 0x10)) & ~m->port_ddr));
    if (m->tape_play && m->tape_motor) m->tape_next = m->clk + 1000;
    c64_sched(m);
}

bool c64_attach_tap(c64_t *m, const uint8_t *data, uint32_t len)
{
    if (len < 0x14 || memcmp(data, "C64-TAPE-RAW", 12)) return false;
    uint32_t dlen = data[0x10] | data[0x11] << 8 | data[0x12] << 16 | (uint32_t)data[0x13] << 24;
    if (dlen > len - 0x14) dlen = len - 0x14;
    uint8_t *t = c64_alloc(dlen ? dlen : 1);
    if (!t) return false;
    memcpy(t, data + 0x14, dlen);
    free(m->tape);
    m->tape = t;
    m->tape_len = dlen;
    m->tape_ver = data[0x0C];
    m->tape_pos = 0;
    m->tape_play = 0;
    return true;
}

bool c64_attach_t64(c64_t *m, const uint8_t *data, uint32_t len)
{
    if (len < 0x60 || memcmp(data, "C64", 3)) return false;
    uint8_t *t = c64_alloc(len);
    if (!t) return false;
    memcpy(t, data, len);
    free(m->t64);
    m->t64 = t;
    m->t64_len = len;
    return true;
}

void c64_autostart_disk(c64_t *m)
{
    /* a C128 boots a disk with a boot sector by itself (CP/M too); for the
     * others BASIC 7 loads and runs in one */
    if (m->c128 && m->disk && c64_d64_bootable(m->disk, m->disk_len)) return;
    if (m->c128) c64_type(m, "RUN\"*\"\r", 0);
    else c64_type(m, "LOAD\"*\",8,1\rRUN\r", 0);
}

void c64_autostart_tape(c64_t *m)
{
    if (m->tape) c64_tape_play(m, true);
    c64_type(m, "LOAD\rRUN\r", 0);
}
