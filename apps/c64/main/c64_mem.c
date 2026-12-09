/*
 * P4OS - Commodore 64: the memory map, the I/O pages and the cartridges.
 *
 * The CPU reads and writes through two tables of 256 pages (c64.h): a
 * page that points somewhere is plain memory (RAM, a ROM, a cartridge's
 * bank) and a NULL one goes to c64_io_read()/c64_io_write(). The tables are
 * rebuilt from the PLA's rules whenever the processor port or a
 * cartridge's lines change, which is seldom; every other access is one
 * load from the table.
 *
 * Page 0 is read straight from RAM: RAM[0] and RAM[1] hold what reading
 * the processor port gives, and writes to page 0 go through
 * c64_io_write(), which keeps them so.
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2", "jump-tables", "tree-switch-conversion")
#endif

#include "c64.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------------------
 * The processor port
 * ------------------------------------------------------------------------ */

static uint8_t port_read(const c64_t *m)
{
    uint8_t in = 0x07 | (m->tape_play ? 0 : 0x10);
    if (m->c128_hw && !m->caps) in |= 0x40;          /* the C128's CAPS LOCK, up */
    return (uint8_t)((m->port_out & m->port_ddr) | (in & ~m->port_ddr));
}

static void port_write(c64_t *m, uint16_t a, uint8_t v)
{
    if (a == 0) m->port_ddr = v;
    else m->port_out = v;
    m->ram[0] = m->port_ddr;
    m->ram[1] = port_read(m);
    if (m->c128) c64_vic_remap(m);                  /* bit 2: the VIC's character ROM */
    else c64_mem_remap(m);                          /* (the MMU maps the 128's memory) */
    c64_tape_motor(m);
}

/* ---------------------------------------------------------------------------
 * The map
 * ------------------------------------------------------------------------ */

static void map_range(c64_t *m, int first, int count, const uint8_t *rd, uint8_t *wr)
{
    for (int p = 0; p < count; p++) {
        m->rmap[first + p] = rd ? rd + p * 256 : NULL;
        m->wmap[first + p] = wr ? wr + p * 256 : NULL;
    }
}

void c64_mem_remap(c64_t *m)
{
    if (m->c128) {
        c128_remap(m);
        return;
    }
    m->rmap = m->map_r;
    m->wmap = m->map_w;
    uint8_t cfg = (uint8_t)((m->port_out | ~m->port_ddr) & 7);
    bool lo = cfg & 1, hi = (cfg & 2) != 0, ch = (cfg & 4) != 0;
    bool game = !m->cart_on || m->cart_game;        /* true: the line is high (off) */
    bool exrom = !m->cart_on || m->cart_exrom;
    bool ultimax = !game && exrom;

    map_range(m, 0, 256, m->ram, m->ram);
    m->wmap[0] = NULL;
    m->zp = m->ram;
    m->stkp = m->ram + 0x100;

    if (ultimax) {
        /* only the first 4 KB of RAM, the cartridge and the I/O */
        for (int p = 0x10; p < 0x80; p++) {
            m->rmap[p] = NULL;
            m->wmap[p] = m->dummy;
        }
        for (int p = 0xA0; p < 0xD0; p++) {
            m->rmap[p] = NULL;
            m->wmap[p] = m->dummy;
        }
        if (m->roml) {
            for (int p = 0; p < 32; p++) {
                m->rmap[0x80 + p] = m->roml + p * 256;
                m->wmap[0x80 + p] = m->dummy;
            }
        } else {
            for (int p = 0x80; p < 0xA0; p++) { m->rmap[p] = NULL; m->wmap[p] = m->dummy; }
        }
        map_range(m, 0xD0, 16, NULL, NULL);
        if (m->romh) {
            for (int p = 0; p < 32; p++) {
                m->rmap[0xE0 + p] = m->romh + p * 256;
                m->wmap[0xE0 + p] = m->dummy;
            }
        }
        return;
    }

    if (lo && hi && !exrom && m->roml)
        for (int p = 0; p < 32; p++) m->rmap[0x80 + p] = m->roml + p * 256;
    if (lo && hi && game && m->have_basic)
        for (int p = 0; p < 32; p++) m->rmap[0xA0 + p] = m->basic + p * 256;
    else if (hi && !game && !exrom && m->romh)
        for (int p = 0; p < 32; p++) m->rmap[0xA0 + p] = m->romh + p * 256;
    if ((hi || lo) && ch) {
        map_range(m, 0xD0, 16, NULL, NULL);
    } else if (!ch && (game ? (hi || lo) : hi)) {
        for (int p = 0; p < 16; p++) m->rmap[0xD0 + p] = m->chargen + p * 256;
    }
    if (hi)
        for (int p = 0; p < 32; p++) m->rmap[0xE0 + p] = m->kernal + p * 256;
}

/* The VIC's 16 KB: the bank CIA2 chose, with the character ROM in banks 0
 * and 2, and in the Ultimax mode the cartridge's high bank in the top 4 KB. */
void c64_vic_remap(c64_t *m)
{
    uint16_t bank = m->vic.bank;
    if (m->c128) {
        /* the MMU's RCR chooses the 64 KB bank; the port's bit 2 low shows the ROM */
        const uint8_t *ram = (m->mmu[6] & 0x40) ? m->ram1 : m->ram;
        for (int p = 0; p < 64; p++) m->vmap[p] = ram + bank + p * 256;
        bool rom = ((m->port_out | ~m->port_ddr) & 4) == 0;
        if (rom && !(bank & 0x4000))
            for (int p = 0; p < 16; p++) m->vmap[0x10 + p] = m->chargen128 + p * 256;
        return;
    }
    for (int p = 0; p < 64; p++) m->vmap[p] = m->ram + bank + p * 256;
    if (!(bank & 0x4000))
        for (int p = 0; p < 16; p++) m->vmap[0x10 + p] = m->chargen + p * 256;
    bool game = !m->cart_on || m->cart_game;
    bool exrom = !m->cart_on || m->cart_exrom;
    if (!game && exrom && m->romh)
        for (int p = 0; p < 16; p++) m->vmap[0x30 + p] = m->romh + 0x1000 + p * 256;
}

/* ---------------------------------------------------------------------------
 * The I/O pages
 * ------------------------------------------------------------------------ */

uint8_t c64_io_read(c64_t *m, uint16_t a)
{
    if (a < 0xD000 || a >= 0xE000) return 0xFF;     /* open bus (Ultimax's holes) */
    switch ((a >> 8) & 0x0F) {
    case 0x0: case 0x1: case 0x2: case 0x3:
        if (m->c128_hw && ((a & 0x3F) == 0x2F || (a & 0x3F) == 0x30)) return c128_io_read(m, a);
        return c64_vic_read(m, a & 0x3F);
    case 0x5:
        if (m->c128) return c128_io_read(m, a);
        return c64_sid_read(m, a & 0x1F);
    case 0x6:
        if (m->c128_hw) return c128_io_read(m, a);
        return c64_sid_read(m, a & 0x1F);
    case 0x4: case 0x7:
        return c64_sid_read(m, a & 0x1F);
    case 0x8: case 0x9: case 0xA: case 0xB:
        return (uint8_t)(m->cram[a & 0x3FF] | (m->vic.reg[0x21] << 4));
    case 0xC:
        return c64_cia_read(m, 0, a & 0x0F);
    case 0xD:
        return c64_cia_read(m, 1, a & 0x0F);
    default:
        return c64_cart_io_read(m, a);
    }
}

void c64_io_write(c64_t *m, uint16_t a, uint8_t v)
{
    if (a < 0x100) {
        if (a < 2) port_write(m, a, v);
        else m->ram[a] = v;
        return;
    }
    if (a >= 0xFF00 && m->c128) {
        c128_io_write(m, a, v);
        return;
    }
    if (a < 0xD000 || a >= 0xE000) return;
    switch ((a >> 8) & 0x0F) {
    case 0x0: case 0x1: case 0x2: case 0x3:
        if (m->c128_hw && c128_io_write(m, a, v)) break;
        c64_vic_write(m, a & 0x3F, v);
        break;
    case 0x5:
        if (m->c128) c128_io_write(m, a, v);
        else c64_sid_write(m, a & 0x1F, v);
        break;
    case 0x6:
        if (m->c128_hw) c128_io_write(m, a, v);
        else c64_sid_write(m, a & 0x1F, v);
        break;
    case 0x4: case 0x7:
        c64_sid_write(m, a & 0x1F, v);
        break;
    case 0x8: case 0x9: case 0xA: case 0xB:
        m->cram[a & 0x3FF] = v & 0x0F;
        break;
    case 0xC:
        c64_cia_write(m, 0, a & 0x0F, v);
        break;
    case 0xD:
        c64_cia_write(m, 1, a & 0x0F, v);
        break;
    default:
        c64_cart_io_write(m, a, v);
        break;
    }
}

/* ---------------------------------------------------------------------------
 * Cartridges
 *
 * The banks are 16 KB slots in m->cart: ROML (8 KB) then ROMH (8 KB). The
 * hardware types are the .crt format's numbers.
 * ------------------------------------------------------------------------ */

enum {
    CRT_NORMAL = 0, CRT_SIMONS = 4, CRT_OCEAN = 5, CRT_FUNPLAY = 7, CRT_SUPERGAMES = 8,
    CRT_EPYX = 10, CRT_WESTERMANN = 11, CRT_C64GS = 15, CRT_DINAMIC = 17, CRT_ZAXXON = 18,
    CRT_MAGICDESK = 19, CRT_EASYFLASH = 32,
};

static void cart_bank(c64_t *m, unsigned bank)
{
    if (!m->cart || !m->cart_banks) {
        m->roml = m->romh = NULL;
        return;
    }
    bank %= m->cart_banks;
    m->cart_bank = (uint8_t)bank;
    m->roml = m->cart + bank * 16384;
    m->romh = m->roml + 8192;
}

static void cart_lines(c64_t *m, uint8_t game, uint8_t exrom)
{
    m->cart_game = game;
    m->cart_exrom = exrom;
    c64_mem_remap(m);
    c64_vic_remap(m);
}

void c64_cart_reset(c64_t *m)
{
    m->cart_reg = 0;
    memset(m->cart_ram, 0, sizeof m->cart_ram);
    if (!m->cart_on) {
        m->roml = m->romh = NULL;
        c64_mem_remap(m);
        c64_vic_remap(m);
        return;
    }
    cart_bank(m, 0);
    switch (m->cart_type) {
    case CRT_EASYFLASH:
        cart_lines(m, 0, 1);                        /* boots in Ultimax, from ROMH  */
        break;
    case CRT_SIMONS:
        cart_lines(m, 1, 0);
        break;
    default:
        cart_lines(m, m->cart_game, m->cart_exrom); /* the .crt's header           */
        break;
    }
}

uint8_t c64_cart_io_read(c64_t *m, uint16_t a)
{
    if (!m->cart_on) return 0xFF;
    bool io2 = a >= 0xDF00;
    switch (m->cart_type) {
    case CRT_EASYFLASH:
        return io2 ? m->cart_ram[a & 0xFF] : 0xFF;
    case CRT_SIMONS:
        if (!io2) cart_lines(m, 1, 0);              /* back to 8 KB                */
        return 0xFF;
    case CRT_DINAMIC:
        if (!io2) {
            cart_bank(m, a & 0x0F);
            c64_mem_remap(m);
        }
        return 0xFF;
    case CRT_EPYX:
        if (io2 && m->roml) return m->roml[0x1F00 + (a & 0xFF)];
        return 0xFF;
    case CRT_WESTERMANN:
        if (io2) cart_lines(m, 1, 0);
        return 0xFF;
    default:
        return 0xFF;
    }
}

void c64_cart_io_write(c64_t *m, uint16_t a, uint8_t v)
{
    if (!m->cart_on) return;
    bool io2 = a >= 0xDF00;
    switch (m->cart_type) {
    case CRT_OCEAN:
        if (!io2) {
            cart_bank(m, v & 0x3F);
            c64_mem_remap(m);
        }
        break;
    case CRT_FUNPLAY:
        if (!io2) {
            cart_bank(m, ((v >> 3) & 7) | ((v & 1) << 3));
            if (v == 0x86) cart_lines(m, 1, 1);
            else c64_mem_remap(m);
        }
        break;
    case CRT_SUPERGAMES:
        if (io2) {
            cart_bank(m, v & 3);
            if (v & 4) cart_lines(m, 1, 1);
            else cart_lines(m, 0, 0);
        }
        break;
    case CRT_C64GS:
        if (!io2) {
            cart_bank(m, a & 0x3F);
            c64_mem_remap(m);
        }
        break;
    case CRT_MAGICDESK:
        if (!io2) {
            cart_bank(m, v & 0x7F);
            cart_lines(m, 1, (v & 0x80) ? 1 : 0);
        }
        break;
    case CRT_SIMONS:
        if (!io2) cart_lines(m, 0, 0);              /* 16 KB                      */
        break;
    case CRT_EASYFLASH:
        if (io2) {
            m->cart_ram[a & 0xFF] = v;
        } else if ((a & 0x0F) == 0) {
            cart_bank(m, v & 0x3F);
            c64_mem_remap(m);
            c64_vic_remap(m);
        } else if ((a & 0x0F) == 2) {
            m->cart_reg = v;
            uint8_t game = (v & 4) ? !(v & 1) : 0;
            uint8_t exrom = (v & 2) ? 0 : 1;
            cart_lines(m, game, exrom);
        }
        break;
    default:
        break;
    }
}

void c64_detach_crt(c64_t *m)
{
    free(m->cart);
    m->cart = NULL;
    m->cart_len = 0;
    m->cart_banks = 0;
    m->cart_on = false;
    m->cart_game = m->cart_exrom = 1;
    m->roml = m->romh = NULL;
    c64_mem_remap(m);
    c64_vic_remap(m);
}

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }

bool c64_attach_crt(c64_t *m, const uint8_t *d, uint32_t len, char *err, size_t errlen)
{
    if (len < 0x40 || memcmp(d, "C64 CARTRIDGE   ", 16)) {
        snprintf(err, errlen, "not a .crt");
        return false;
    }
    uint32_t hlen = be32(d + 0x10);
    uint16_t type = be16(d + 0x16);
    static const uint16_t known[] = { CRT_NORMAL, CRT_SIMONS, CRT_OCEAN, CRT_FUNPLAY, CRT_SUPERGAMES,
                                      CRT_EPYX, CRT_WESTERMANN, CRT_C64GS, CRT_DINAMIC,
                                      CRT_MAGICDESK, CRT_EASYFLASH };
    bool ok = false;
    for (unsigned i = 0; i < sizeof known / sizeof known[0]; i++) ok |= known[i] == type;
    if (!ok) {
        snprintf(err, errlen, "cartridge type %u", (unsigned)type);
        return false;
    }
    /* count the banks first */
    unsigned banks = 1;
    for (uint32_t p = hlen; p + 16 <= len;) {
        if (memcmp(d + p, "CHIP", 4)) break;
        uint32_t plen = be32(d + p + 4);
        unsigned bank = be16(d + p + 10);
        if (bank + 1 > banks) banks = bank + 1;
        if (plen < 16) break;
        p += plen;
    }
    if (banks > 128) banks = 128;
    uint8_t *mem = c64_alloc(banks * 16384u);
    if (!mem) {
        snprintf(err, errlen, "no memory");
        return false;
    }
    memset(mem, 0xFF, banks * 16384u);
    unsigned chips = 0;
    for (uint32_t p = hlen; p + 16 <= len;) {
        if (memcmp(d + p, "CHIP", 4)) break;
        uint32_t plen = be32(d + p + 4);
        unsigned bank = be16(d + p + 10);
        uint16_t load = be16(d + p + 12);
        uint16_t size = be16(d + p + 14);
        if (plen < 16 || p + 16 + size > len) break;
        if (bank < banks) {
            uint8_t *slot = mem + bank * 16384u;
            const uint8_t *src = d + p + 16;
            if (load == 0x8000) memcpy(slot, src, size > 16384 ? 16384 : size);
            else if (load == 0xA000 || load == 0xE000) memcpy(slot + 8192, src, size > 8192 ? 8192 : size);
            chips++;
        }
        p += plen;
    }
    if (!chips) {
        free(mem);
        snprintf(err, errlen, "no ROM in it");
        return false;
    }
    free(m->cart);
    m->cart = mem;
    m->cart_len = banks * 16384u;
    m->cart_banks = (uint8_t)banks;
    m->cart_type = type;
    m->cart_on = true;
    m->cart_exrom = d[0x18] ? 1 : 0;
    m->cart_game = d[0x19] ? 1 : 0;
    c64_cart_reset(m);
    return true;
}
