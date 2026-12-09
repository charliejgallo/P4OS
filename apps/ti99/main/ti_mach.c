/*
 * P4OS - TI-99/4A: memory, GROMs, the CRU and the TMS9901, a frame.
 *
 * The CPU's 64K, in 8K pages:
 *
 *   >0000  the console ROM                 16-bit, no wait states
 *   >2000  the 32K expansion's low 8K
 *   >4000  the DSR of the card switched on by the CRU (the disk
 *          controller's ROM, its FD1771 at >5FF0->5FFF)
 *   >6000  the cartridge: ROM (a write into it chooses the bank), or a
 *          MiniMemory's ROM and RAM
 *   >8000  >8000->83FF the scratchpad (256 bytes four times over), then
 *          the ports: >8400 sound, >8800/>8802 VDP data and status
 *          reads, >8C00/>8C02 VDP data and address writes, >9000 and
 *          >9400 speech, >9800/>9802 GROM data and address reads,
 *          >9C00/>9C02 GROM data and address writes
 *   >A000  the 32K expansion's high 24K
 *
 * Reads and writes have ports of their own because the TMS9900 reads a
 * word before it writes it: a port that reacted to a read would be
 * disturbed by every write. A port sees one access a word; the byte it
 * takes and gives is the word's top half.
 *
 * The GROMs (6K chips in 8K slots, GPL's code and the character set in
 * the console, a cartridge's at >6000 and up) have an address counter of
 * their own: written a byte at a time, high first, after which the GROM
 * fetches the byte at it; each data read gives the fetched byte and
 * fetches the next, the counter going round within its 8K.
 *
 * The CRU, the TMS9900's serial I/O: the TMS9901 at bits 0-31 (and its
 * mirrors up to >7FF) and the cards' bits from >800, the disk
 * controller's at >880. The 9901's bits:
 *
 *   0      clock mode
 *   1-15   interrupt mode: the inputs (2 the VDP's interrupt, 3-10 the
 *          keyboard's rows of the column chosen) and, written, their
 *          masks; clock mode: the clock register, read back latched
 *   16-31  P0-P15: P2-P4 choose the keyboard's column (6 and 7 the
 *          joysticks), P5 low reads ALPHA LOCK on row 4, P6-P9 the
 *          cassette's motors and output, P11 its input
 *
 * Its decrementer counts down at the CPU's clock / 64 from the clock
 * register and raises INT3 at zero; INT2 is the VDP. Both reach the CPU
 * as level 1.
 */
#pragma GCC optimize("O2", "jump-tables", "tree-switch-conversion")

#include "ti_bus.h"

#include <stdlib.h>
#include <string.h>

#define GROM_DATA_WAIT  19
#define GROM_ADDR_WAIT  13

/* ---------------------------------------------------------------------------
 * The pages
 * ------------------------------------------------------------------------ */

void ti_map(ti_mach_t *m)
{
    for (int i = 0; i < 8; i++) {
        m->rdp[i] = m->open_bus;
        m->wrp[i] = NULL;
        m->wait[i] = 4;
    }
    m->rdp[0] = m->rom;
    m->wait[0] = 0;
    if (m->has_32k && m->ram32) {
        m->rdp[1] = m->wrp[1] = m->ram32;
        for (int i = 0; i < 3; i++) m->rdp[5 + i] = m->wrp[5 + i] = m->ram32 + 8192 * (i + 1);
    }
    if (m->dsr_on && m->dsr_disk) m->rdp[2] = NULL;             /* the FD1771's registers in its last bytes */
    ti_cart_t *c = &m->cart;
    if (c->type == TI_CART_MINIMEM) m->rdp[3] = NULL;
    else if (c->rom && c->banks) m->rdp[3] = c->rom + (size_t)8192 * c->bank;
    m->rdp[4] = NULL;
}

/* ---------------------------------------------------------------------------
 * The GROMs
 * ------------------------------------------------------------------------ */

static inline uint8_t grom_byte(const ti_mach_t *m, uint16_t a)
{
    if (a < 0x6000) return m->grom ? m->grom[a] : 0;
    uint32_t o = (uint32_t)a - 0x6000;
    return o < m->cart.grom_len ? m->cart.grom[o] : 0;
}

static inline uint16_t grom_next(uint16_t a)
{
    return (uint16_t)((a & 0xE000) | ((a + 1) & 0x1FFF));
}

static uint8_t grom_read(ti_mach_t *m, bool addr)
{
    ti_grom_t *g = &m->gr;
    if (addr) {
        /* the counter shifts out a byte at a time, high first (the low
         * byte goes up, so a second read gives it), and the next address
         * written starts over with its high byte: the GPL interpreter
         * reads just the high byte to know which GROM it is in */
        m->clk += GROM_ADDR_WAIT;
        uint8_t v = (uint8_t)(g->addr >> 8);
        g->addr = (uint16_t)((g->addr & 0xFF) << 8 | (g->addr & 0xFF));
        g->ff = 0;
        return v;
    }
    m->clk += GROM_DATA_WAIT;
    uint8_t v = g->buf;
    g->buf = grom_byte(m, g->addr);
    g->addr = grom_next(g->addr);
    g->ff = 0;
    return v;
}

static void grom_write(ti_mach_t *m, bool addr, uint8_t v)
{
    ti_grom_t *g = &m->gr;
    if (addr) {
        m->clk += GROM_ADDR_WAIT;
        g->addr = (uint16_t)(g->addr << 8 | v);
        g->ff ^= 1;
        if (!g->ff) {                                           /* both bytes in: the prefetch */
            g->buf = grom_byte(m, g->addr);
            g->addr = grom_next(g->addr);
        }
        return;
    }
    /* a GROM cannot be written; the counter moves on all the same */
    m->clk += GROM_DATA_WAIT;
    g->buf = grom_byte(m, g->addr);
    g->addr = grom_next(g->addr);
    g->ff = 0;
}

/* ---------------------------------------------------------------------------
 * The slow pages
 * ------------------------------------------------------------------------ */

uint16_t ti_rd16_slow(ti_mach_t *m, uint16_t a)
{
    m->clk += 4;
    switch (a >> 13) {
    case 2:
        if (m->dsr_on && m->dsr_disk) {
            if (a >= 0x5FF0 && a < 0x5FF8 && m->fdc)               /* the bus to the FD1771 is inverted */
                return (uint16_t)((uint8_t)~ti_fdc_read(m->fdc, (a >> 1) & 3) << 8);
            const uint8_t *p = m->dsr_disk + (a & 0x1FFF);
            return (uint16_t)(p[0] << 8 | p[1]);
        }
        return 0;
    case 3: {
        ti_cart_t *c = &m->cart;
        if (c->type == TI_CART_MINIMEM) {
            const uint8_t *p = a >= 0x7000 ? c->ram + (a & 0x0FFF) : c->rom ? c->rom + (a & 0x0FFF) : m->open_bus;
            return (uint16_t)(p[0] << 8 | p[1]);
        }
        return 0;
    }
    case 4:
        if (a < 0x8800) return 0;                                   /* sound: nothing to read */
        if (a < 0x8C00) return (uint16_t)(ti_vdp_read(m, (a & 2) != 0) << 8);
        if (a < 0x9800) return 0;                                   /* VDP writes, speech     */
        if (a < 0x9C00) return (uint16_t)(grom_read(m, (a & 2) != 0) << 8);
        return 0;
    default:
        return 0;
    }
}

void ti_wr16_slow(ti_mach_t *m, uint16_t a, uint16_t v)
{
    m->clk += 4;
    switch (a >> 13) {
    case 2:
        if (m->dsr_on && m->dsr_disk && a >= 0x5FF8 && m->fdc) ti_fdc_write(m->fdc, (a >> 1) & 3, (uint8_t)~(v >> 8));
        return;
    case 3: {
        ti_cart_t *c = &m->cart;
        if (c->type == TI_CART_MINIMEM) {
            if (a >= 0x7000 && c->ram) {
                uint8_t *p = c->ram + (a & 0x0FFF);
                p[0] = (uint8_t)(v >> 8);
                p[1] = (uint8_t)v;
                c->ram_dirty = true;
            }
            return;
        }
        if (c->rom && c->banks > 1) {                              /* the bank is in the address */
            uint32_t b = (a >> 1) & (c->banks - 1);
            if (c->type == TI_CART_ROM_INV) b = c->banks - 1 - b;
            if (b != c->bank) {
                c->bank = b;
                m->rdp[3] = c->rom + (size_t)8192 * b;
            }
        }
        return;
    }
    case 4:
        if (a < 0x8400) return;
        if (a < 0x8800) {
            ti_snd_write(m, (uint8_t)(v >> 8));
            return;
        }
        if (a < 0x8C00) return;
        if (a < 0x9000) {
            ti_vdp_write(m, (a & 2) != 0, (uint8_t)(v >> 8));
            return;
        }
        if (a >= 0x9C00) grom_write(m, (a & 2) != 0, (uint8_t)(v >> 8));
        return;
    default:
        return;
    }
}

/* ---------------------------------------------------------------------------
 * The TMS9901
 * ------------------------------------------------------------------------ */

void ti_int_update(ti_mach_t *m)
{
    const ti_9901_t *t = &m->t9901;
    m->intreq = ((t->mask & 0x04) && m->vdp_int) || ((t->mask & 0x08) && t->timer_int);
}

/* the decrementer, brought up to the CPU's clock */
static void t9901_run(ti_mach_t *m, int32_t cycles)
{
    ti_9901_t *t = &m->t9901;
    if (!t->clock) return;
    t->acc += cycles;
    while (t->acc >= 64) {
        t->acc -= 64;
        if (t->decr) t->decr--;
        if (!t->decr) {
            t->decr = t->clock;
            if (!t->timer_int) {
                t->timer_int = 1;
                ti_int_update(m);
            }
        }
    }
}

static void t9901_sync(ti_mach_t *m)
{
    if (m->clk > m->t9901.at) {
        t9901_run(m, m->clk - m->t9901.at);
        m->t9901.at = m->clk;
    }
}

static uint8_t column_rows(const ti_mach_t *m, int col)
{
    uint8_t held = m->keys[col & 7];
    if (col == 6) held |= m->joy[0];
    else if (col == 7) held |= m->joy[1];
    return held;
}

static int t9901_read(ti_mach_t *m, int n)
{
    ti_9901_t *t = &m->t9901;
    if (n == 0) return t->clock_mode;
    if (n < 16) {
        if (t->clock_mode) {
            if (n <= 14) return (t->read_latch >> (n - 1)) & 1;
            return m->intreq;
        }
        if (n == 1) return 1;
        if (n == 2) return !m->vdp_int;
        if (n <= 10) {
            int col = (t->pout >> 2) & 7, row = n - 3;
            m->cols_read |= (uint8_t)(1u << col);
            int v = !((column_rows(m, col) >> row) & 1);
            if (n == 7 && !(t->pout & 0x20) && m->alpha_lock) v = 0;
            return v;
        }
        return 1;
    }
    t->clock_mode = 0;
    int p = n - 16;
    if (p == 11) return 1;                                      /* the cassette's input */
    return (t->pout >> p) & 1;
}

static void t9901_write(ti_mach_t *m, int n, int v)
{
    ti_9901_t *t = &m->t9901;
    if (n == 0) {
        if (v && !t->clock_mode) {
            t9901_sync(m);
            t->read_latch = t->decr;
        }
        t->clock_mode = (uint8_t)(v != 0);
        return;
    }
    if (n < 16) {
        if (t->clock_mode) {
            if (n <= 14) {
                t9901_sync(m);
                uint16_t b = (uint16_t)(1u << (n - 1));
                t->clock = v ? (uint16_t)(t->clock | b) : (uint16_t)(t->clock & ~b);
                t->decr = t->clock;
                t->acc = 0;
            }
            return;
        }
        uint16_t b = (uint16_t)(1u << n);
        t->mask = v ? (uint16_t)(t->mask | b) : (uint16_t)(t->mask & ~b);
        if (n == 3) t->timer_int = 0;                           /* writing its mask acknowledges the timer */
        ti_int_update(m);
        return;
    }
    t->clock_mode = 0;
    int p = n - 16;
    uint16_t b = (uint16_t)(1u << p);
    t->pout = v ? (uint16_t)(t->pout | b) : (uint16_t)(t->pout & ~b);
}

/* ---------------------------------------------------------------------------
 * The CRU
 * ------------------------------------------------------------------------ */

int ti_cru_read(ti_mach_t *m, uint16_t bit)
{
    if (bit < 0x800) return t9901_read(m, bit & 31);
    if ((bit & 0xF80) == 0x880 && m->dsr_disk && m->fdc) {
        int b = bit & 0x7F;
        if (b < 8) return ti_fdc_cru_read(m->fdc, b);
    }
    return 0;
}

void ti_cru_write(ti_mach_t *m, uint16_t bit, int v)
{
    if (bit < 0x800) {
        t9901_write(m, bit & 31, v);
        return;
    }
    if ((bit & 0xF80) == 0x880 && m->dsr_disk) {
        int b = bit & 0x7F;
        if (b == 0) {
            if (m->dsr_on != (v != 0)) {
                m->dsr_on = v != 0;
                ti_map(m);
            }
        } else if (b < 8 && m->fdc) {
            ti_fdc_cru_write(m->fdc, b, v);
        }
    }
}

/* ---------------------------------------------------------------------------
 * Cartridges
 * ------------------------------------------------------------------------ */

void ti_cart_remove(ti_mach_t *m)
{
    ti_cart_t *c = &m->cart;
    free(c->rom);
    free(c->grom);
    free(c->ram);
    memset(c, 0, sizeof *c);
    ti_map(m);
}

bool ti_cart_insert(ti_mach_t *m, uint8_t *rom, uint32_t rom_len, bool inverted, uint8_t *grom, uint32_t grom_len,
                    bool minimem)
{
    ti_cart_remove(m);
    ti_cart_t *c = &m->cart;
    if (rom && rom_len) {
        uint32_t banks = 1;
        while (banks * 8192 < rom_len) banks <<= 1;
        if (banks * 8192 != rom_len && !minimem) {          /* the caller pads it */
            free(rom);
            free(grom);
            return false;
        }
        c->rom = rom;
        c->banks = minimem ? 1 : banks;
        c->type = minimem ? TI_CART_MINIMEM : inverted ? TI_CART_ROM_INV : TI_CART_ROM;
        c->bank = c->type == TI_CART_ROM_INV ? c->banks - 1 : 0;
    } else {
        free(rom);
    }
    if (minimem) {
        c->type = TI_CART_MINIMEM;
        c->ram = calloc(1, 4096);
        if (!c->ram) return false;
    }
    if (grom && grom_len) {
        c->grom = grom;
        c->grom_len = grom_len;
    } else {
        free(grom);
    }
    ti_map(m);
    return true;
}

/* ---------------------------------------------------------------------------
 * The machine
 * ------------------------------------------------------------------------ */

bool ti_mach_alloc(ti_mach_t *m, uint8_t *fb)
{
    memset(m, 0, sizeof *m);
    m->fb = fb;
    m->ram32 = calloc(1, 32768);
    return m->ram32 != NULL;
}

void ti_mach_free(ti_mach_t *m)
{
    ti_cart_remove(m);
    free(m->ram32);
    m->ram32 = NULL;
}

void ti_mach_setup(ti_mach_t *m, const uint8_t *rom, const uint8_t *grom, const uint8_t *dsr_disk, bool has_32k)
{
    m->rom = rom;
    m->grom = grom;
    m->dsr_disk = dsr_disk;
    m->has_32k = has_32k;
    ti_mach_reset(m);
}

void ti_mach_reset(ti_mach_t *m)
{
    memset(m->scratch, 0, sizeof m->scratch);
    if (m->ram32) memset(m->ram32, 0, 32768);
    ti_vdp_reset(&m->vdp);
    ti_snd_reset(&m->snd);
    memset(&m->gr, 0, sizeof m->gr);
    memset(&m->t9901, 0, sizeof m->t9901);
    m->vdp_int = false;
    m->intreq = false;
    m->dsr_on = false;
    if (m->fdc) ti_fdc_reset(m->fdc);
    ti_cart_t *c = &m->cart;
    if (c->type == TI_CART_ROM_INV) c->bank = c->banks - 1;
    else c->bank = 0;
    m->clk = 0;
    m->snd_half = 0;
    m->t9901.at = 0;
    m->line = 0;
    ti_map(m);
    ti_cpu_reset(m);
}

void ti_key_set(ti_mach_t *m, uint8_t key, bool down)
{
    if (key == TIK_ALPHA) {
        m->alpha_lock = down;
        return;
    }
    if (key == TIK_NONE) return;
    uint8_t b = (uint8_t)(1u << (key & 7));
    if (down) m->keys[key >> 3] |= b;
    else m->keys[key >> 3] &= (uint8_t)~b;
}

void ti_mach_frame(ti_mach_t *m)
{
    m->pcm_n = 0;
    for (int line = 0; line < TI_LINES; line++) {
        m->line = line;
        ti_cpu_run(m, (line + 1) * TI_LINE_CYC);
        ti_vdp_line(m, line);
        t9901_sync(m);
    }
    ti_snd_frame_end(m);
    m->clk -= TI_FRAME_CYC;
    m->t9901.at -= TI_FRAME_CYC;
    if (m->fdc) ti_fdc_frame(m->fdc);
    m->frames++;
}
