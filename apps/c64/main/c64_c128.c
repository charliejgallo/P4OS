/*
 * P4OS - Commodore 64: the C128's half of the machine.
 *
 * A C128 is a C64 with more around it, so it is the same machine
 * (c64.h) with these parts on: the MMU (its configuration register at
 * $D500 and $FF00, the four preconfigurations, the mode register, the
 * common RAM and the second 64 KB bank), BASIC 7 and its KERNAL, the
 * VIC-IIe's two registers (three more keyboard columns, and 2 MHz), and
 * the 8563 VDC, which draws 80 columns from 16 KB of its own on a second
 * screen. In C64 mode (GO64, or a C64 cartridge) it is the C64 of the rest
 * of the files, with the C64's ROMs.
 *
 * Simplified: the Z80 is not there, so the machine starts straight in the
 * 8502 (the real one boots the Z80 first, which hands over at once unless
 * a CP/M disk is in) and CP/M does not run; pages 0 and 1 are not
 * relocated (P0/P1 are kept but not applied: the KERNAL and BASIC never
 * move them); the function ROM sockets are empty; the VDC draws its whole
 * picture at once when something changed, without its raster timing.
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2", "jump-tables", "tree-switch-conversion")
#endif

#include "c64.h"

#include <string.h>

enum { CR = 0, PCRA, PCRB, PCRC, PCRD, MCR, RCR, P0L, P0H, P1L, P1H, VR };

/* ---------------------------------------------------------------------------
 * The memory map in 128 mode
 * ------------------------------------------------------------------------ */

static void ff_page(c64_t *m, const uint8_t *src, uint8_t *ram)
{
    memcpy(m->page_ff, src, 256);
    for (int i = 0; i < 5; i++) m->page_ff[i] = m->mmu[i];
    m->ff_ram = ram;
}

static void pages(uint8_t **map, int first, int n, const uint8_t *base)
{
    for (int p = 0; p < n; p++) map[first + p] = (uint8_t *)base + p * 256;
}

/* The map of one configuration, built in 'e'. */
static void build(c64_t *m, const uint8_t **rmap, uint8_t **wmap, const uint8_t **ff_src, uint8_t **ff_ram)
{
    uint8_t cr = m->mmu[CR], rcr = m->mmu[RCR];
    int b = (cr >> 6) & 1;
    memcpy(rmap, m->pg_ram[b], 256 * sizeof(void *));
    memcpy(wmap, m->pg_ram[b], 256 * sizeof(void *));
    static const int CSIZE[4] = { 4, 16, 32, 64 };          /* common RAM, in pages */
    int cpages = CSIZE[rcr & 3];
    if (b && (rcr & 4)) {
        memcpy(rmap, m->pg_ram[0], (size_t)cpages * sizeof(void *));
        memcpy(wmap, m->pg_ram[0], (size_t)cpages * sizeof(void *));
    }
    if (b && (rcr & 8)) {
        memcpy(rmap + 256 - cpages, m->pg_ram[0] + 256 - cpages, (size_t)cpages * sizeof(void *));
        memcpy(wmap + 256 - cpages, m->pg_ram[0] + 256 - cpages, (size_t)cpages * sizeof(void *));
    }
    /* pages 0 and 1 where P0 and P1 put them (bank and page) */
    uint8_t *zp = m->pg_ram[m->mmu[P0H] & 1][m->mmu[P0L]];
    uint8_t *stkp = m->pg_ram[m->mmu[P1H] & 1][m->mmu[P1L]];
    rmap[0] = zp;
    wmap[0] = NULL;
    rmap[1] = wmap[1] = stkp;

    uint8_t **r = (uint8_t **)rmap;
    if (!(cr & 0x02)) pages(r, 0x40, 64, m->basiclo);
    switch ((cr >> 2) & 3) {
    case 0: pages(r, 0x80, 64, m->basichi); break;
    case 2:                                         /* the external function ROM: a cartridge */
        if (m->roml) pages(r, 0x80, 32, m->roml);
        if (m->romh) pages(r, 0xA0, 32, m->romh);
        break;
    case 1:                                         /* the internal one: an empty socket */
        for (int p = 0; p < 64; p++) r[0x80 + p] = m->dummy;
        break;
    default: break;
    }
    int hi = (cr >> 4) & 3;
    if (hi == 0) {
        pages(r, 0xC0, 64, m->kernal128);
        if (cr & 1) pages(r, 0xD0, 16, m->chargen128);
    } else if (hi != 3) {
        for (int p = 0; p < 64; p++) r[0xC0 + p] = m->dummy;
    }
    if (!(cr & 1)) {
        memset(rmap + 0xD0, 0, 16 * sizeof(void *));
        memset(wmap + 0xD0, 0, 16 * sizeof(void *));
    }
    /* page $FF: the MMU's five registers over whatever is there */
    *ff_src = rmap[0xFF];
    *ff_ram = ((b && !(rcr & 8)) ? m->ram1 : m->ram) + 0xFF00;
    rmap[0xFF] = m->page_ff;
    wmap[0xFF] = NULL;
}

/* Whenever the configuration changes, which BASIC 7 does twice for each
 * byte it takes from bank 1: the map is built once for each configuration
 * and kept (eight of them), and then only chosen. */
void c128_remap(c64_t *m)
{
    if (!m->pg_ram[0][1]) {
        for (int p = 0; p < 256; p++) {
            m->pg_ram[0][p] = m->ram + p * 256;
            m->pg_ram[1][p] = m->ram1 + p * 256;
        }
    }
    uint32_t key = 0x80000000u | (uint32_t)m->mmu[CR] | (uint32_t)(m->mmu[RCR] & 15) << 8 |
                   (uint32_t)m->mmu[P0L] << 12 | (uint32_t)(m->mmu[P0H] & 1) << 20 |
                   (uint32_t)m->mmu[P1L] << 21 | (uint32_t)(m->mmu[P1H] & 1) << 29;
    int e = -1;
    for (int i = 0; i < 8; i++) {
        if (m->maps[i].key == key && m->maps[i].roml == m->roml && m->maps[i].romh == m->romh) {
            e = i;
            break;
        }
    }
    if (e < 0) {
        e = m->maps_next;
        m->maps_next = (e + 1) & 7;
        m->maps[e].key = key;
        m->maps[e].roml = m->roml;
        m->maps[e].romh = m->romh;
        build(m, m->maps[e].r, m->maps[e].w, &m->maps[e].ff_src, &m->maps[e].ff_ram);
    }
    m->rmap = m->maps[e].r;
    m->wmap = m->maps[e].w;
    m->zp = (uint8_t *)m->rmap[0];
    m->stkp = m->wmap[1];
    ff_page(m, m->maps[e].ff_src, m->maps[e].ff_ram);
}

void c128_reset(c64_t *m)
{
    memset(m->mmu, 0, sizeof m->mmu);
    /* the Z80 has the bus first: its BIOS at $0000 sets the machine up and
     * hands over to the 8502 (unless a CP/M disk says otherwise) */
    m->mmu[MCR] = 0x00;
    m->z80_on = 1;
    m->cpm = 0;
    m->z80_half = 0;
    cz80_reset(&m->z80);
    m->mmu[P1L] = 1;
    m->mmu[VR] = 0x20;
    m->p0h_latch = m->p1h_latch = 0;
    m->fast = m->half = 0;
    m->kext = 0xFF;
    memcpy(m->kernal128, m->kernal128_orig, sizeof m->kernal128);
    c128_vdc_reset(m);
}

static void go64(c64_t *m)
{
    m->c128 = 0;
    m->fast = 0;
    c64_mem_remap(m);
    c64_vic_remap(m);
    /* the 128's KERNAL jumps through the reset vector next, the C64's now */
}

/* ---------------------------------------------------------------------------
 * The registers
 * ------------------------------------------------------------------------ */

static uint8_t mcr_read(const c64_t *m)
{
    uint8_t game = !m->cart_on || m->cart_game, exrom = !m->cart_on || m->cart_exrom;
    return (uint8_t)((m->mmu[MCR] & 0x49) | 0x06 | (game ? 0x10 : 0) | (exrom ? 0x20 : 0) |
                     (m->key4080 ? 0 : 0x80));
}

static void mmu_write(c64_t *m, int r, uint8_t v)
{
    switch (r) {
    case CR:
        if (v == m->mmu[CR]) return;
        m->mmu[CR] = v;
        c128_remap(m);
        return;
    case PCRA: case PCRB: case PCRC: case PCRD:
        m->mmu[r] = v;
        m->page_ff[r] = v;
        return;
    case RCR:
        m->mmu[r] = v;
        break;
    case MCR:
        m->mmu[MCR] = v;
        if (v & 0x40) {
            m->z80_on = 0;
            go64(m);
            return;
        }
        /* bit 0: which CPU has the bus; the other waits where it was. The
         * Z80 taking it back from the 8502 is CP/M starting. */
        if (!(v & 1) && !m->z80_on) m->cpm = 1;
        m->z80_on = !(v & 1);
        break;
    case P0L:
        m->mmu[P0L] = v;
        m->mmu[P0H] = m->p0h_latch;
        break;
    case P0H: m->p0h_latch = v; break;
    case P1L:
        m->mmu[P1L] = v;
        m->mmu[P1H] = m->p1h_latch;
        break;
    case P1H: m->p1h_latch = v; break;
    default: break;
    }
    c128_remap(m);
    c64_vic_remap(m);
}

uint8_t c128_io_read(c64_t *m, uint16_t a)
{
    if ((a & 0xFF00) == 0xD500) {
        int r = a & 0xFF;
        if (r == MCR) return mcr_read(m);
        if (r == P0H || r == P1H) return m->mmu[r];
        if (r < 12) return m->mmu[r];
        return 0xFF;
    }
    if ((a & 0xFF00) == 0xD600) return c128_vdc_read(m, (uint8_t)(a & 1));
    if ((a & 0xFF00) == 0xD000 || (a & 0xFC00) == 0xD000) {
        uint8_t r = a & 0x3F;
        if (r == 0x2F) return m->kext | 0xF8;
        if (r == 0x30) return m->fast | 0xFC;
    }
    return 0xFF;
}

/* true when the write was the C128's (the rest is the C64's I/O) */
bool c128_io_write(c64_t *m, uint16_t a, uint8_t v)
{
    if (a >= 0xFF00) {
        if (a <= 0xFF04) {
            if (a == 0xFF00) mmu_write(m, CR, v);
            else mmu_write(m, CR, m->mmu[a - 0xFF00]);     /* load a preconfiguration */
        } else {
            m->ff_ram[a & 0xFF] = v;
            if (m->rmap[0xFF] == m->page_ff && ((m->mmu[CR] >> 4) & 3) == 3) m->page_ff[a & 0xFF] = v;
        }
        return true;
    }
    if ((a & 0xFF00) == 0xD500) {
        if ((a & 0xFF) < 11) mmu_write(m, a & 0xFF, v);
        return true;
    }
    if ((a & 0xFF00) == 0xD600) {
        c128_vdc_write(m, (uint8_t)(a & 1), v);
        return true;
    }
    if ((a & 0xFC00) == 0xD000) {
        uint8_t r = a & 0x3F;
        if (r == 0x2F) {
            m->kext = v | 0xF8;
            return true;
        }
        if (r == 0x30) {
            m->fast = v & 1;
            return true;
        }
    }
    return false;
}

/* ---------------------------------------------------------------------------
 * The VDC
 * ------------------------------------------------------------------------ */

static inline uint16_t vmask(const c64_t *m) { return (m->vdc.reg[28] & 0x10) ? 0xFFFF : 0x3FFF; }

void c128_vdc_reset(c64_t *m)
{
    memset(&m->vdc, 0, sizeof m->vdc);
    m->vdc.dirty = 1;
}

uint8_t c128_vdc_read(c64_t *m, uint8_t r)
{
    c64_vdc_t *v = &m->vdc;
    if (r == 0) {
        /* ready, and the vertical blank while the VIC is below its picture */
        bool vb = m->vic.line >= 251 || m->vic.line < 40;
        return (uint8_t)(0x80 | (vb ? 0x20 : 0) | 0x02);
    }
    switch (v->sel) {
    case 31: {
        uint8_t d = m->vram[v->update & vmask(m)];
        v->update++;
        return d;
    }
    case 18: return (uint8_t)(v->update >> 8);
    case 19: return (uint8_t)v->update;
    default: return v->sel < 38 ? v->reg[v->sel] : 0xFF;
    }
}

void c128_vdc_write(c64_t *m, uint8_t r, uint8_t val)
{
    c64_vdc_t *v = &m->vdc;
    if (r == 0) {
        v->sel = val & 0x3F;
        return;
    }
    uint8_t s = v->sel;
    if (s >= 38) return;
    v->dirty = 1;
    uint16_t mask = vmask(m);
    switch (s) {
    case 18: v->update = (uint16_t)((v->update & 0xFF) | (val << 8)); break;
    case 19: v->update = (uint16_t)((v->update & 0xFF00) | val); break;
    case 31:
        v->reg[31] = val;
        m->vram[v->update & mask] = val;
        v->update++;
        break;
    case 30: {
        /* a block: filled with R31's byte, or copied from R32/R33 */
        int n = val ? val : 256;
        v->reg[30] = val;
        if (v->reg[24] & 0x80) {
            uint16_t src = (uint16_t)(v->reg[32] << 8 | v->reg[33]);
            for (int i = 0; i < n; i++) m->vram[(v->update++) & mask] = m->vram[(src++) & mask];
            v->reg[32] = (uint8_t)(src >> 8);
            v->reg[33] = (uint8_t)src;
        } else {
            for (int i = 0; i < n; i++) m->vram[(v->update++) & mask] = v->reg[31];
        }
        break;
    }
    default:
        v->reg[s] = val;
        break;
    }
}

bool c128_vdc_render(c64_t *m)
{
    c64_vdc_t *v = &m->vdc;
    const uint8_t *R = v->reg;
    /* the cursor blinks at 1/16 or 1/32 of the field rate */
    v->blink++;
    int cmode = (R[10] >> 5) & 3;
    bool cur = cmode == 0 || (cmode >= 2 && (v->blink & (cmode == 2 ? 16 : 32)));
    bool blink_phase = (v->blink & ((R[24] & 0x20) ? 32 : 16)) != 0;
    bool blink_changed = ((v->blink - 1) ^ v->blink) & ((R[24] & 0x20) ? 32 : 16);
    if (!v->dirty && cur == (bool)v->cursor_on && !blink_changed) return false;
    v->dirty = 0;
    v->cursor_on = cur;

    uint16_t mask = vmask(m);
    int cols = R[1] ? R[1] : 80, rows = R[6] ? R[6] : 25;
    int ch = (R[9] & 0x1F) + 1;
    if (ch > 16) ch = 16;
    int stride = cols + R[27];
    uint16_t disp = (uint16_t)(R[12] << 8 | R[13]);
    uint16_t attr = (uint16_t)(R[20] << 8 | R[21]);
    uint16_t cset = (uint16_t)((R[28] & 0xE0) << 8);
    uint16_t cpos = (uint16_t)(R[14] << 8 | R[15]);
    int cstart = R[10] & 0x1F, cend = R[11] & 0x1F;
    bool bitmap = R[25] & 0x80, aen = R[25] & 0x40, rev = R[24] & 0x40;
    int under = R[29] & 0x1F;
    uint8_t fgd = R[26] >> 4, bgd = R[26] & 15;
    if (cols > C128_VDC_W / 8) cols = C128_VDC_W / 8;

    /* eight pixels at a time: each bit as a byte of 0xFF or 0 */
    static uint32_t X8[256][2];
    if (!X8[255][0])
        for (int d = 0; d < 256; d++)
            for (int i = 0; i < 8; i++)
                if (d & (0x80 >> i)) X8[d][i >> 2] |= 0xFFu << ((i & 3) * 8);
    uint32_t B = bgd * 0x01010101u;
    int y = 0;
    for (; y < C128_VDC_H; y++) {
        int row = y / ch, line = y % ch;
        if (row >= rows) break;
        uint32_t *out = (uint32_t *)(m->vdc_fb + y * C128_VDC_W);
        uint16_t rbase = (uint16_t)(row * stride);
        bool under_l = line == under, cur_l = cur && line >= cstart && line <= cend;
        for (int c = 0; c < cols; c++) {
            uint16_t cell = (uint16_t)(rbase + c);
            uint8_t a = aen ? m->vram[(attr + cell) & mask] : fgd;
            uint8_t fg = aen ? (a & 15) : fgd;
            uint8_t bits;
            if (bitmap) {
                bits = m->vram[(disp + y * stride + c) & mask];
            } else {
                uint8_t code = m->vram[(disp + cell) & mask];
                uint16_t ca = (uint16_t)(cset + ((aen && (a & 0x80)) ? 0x1000 : 0) + code * 16 + line);
                bits = m->vram[ca & mask];
                if (aen) {
                    if ((a & 0x20) && under_l) bits = 0xFF;
                    if ((a & 0x10) && blink_phase) bits = 0;
                    if (a & 0x40) bits ^= 0xFF;
                }
                if (cur_l && ((disp + cell) & mask) == (cpos & mask)) bits ^= 0xFF;
            }
            if (rev) bits ^= 0xFF;
            uint32_t F = fg * 0x01010101u, m0 = X8[bits][0], m1 = X8[bits][1];
            out[c * 2] = (F & m0) | (B & ~m0);
            out[c * 2 + 1] = (F & m1) | (B & ~m1);
        }
        if (cols < C128_VDC_W / 8) memset(out + cols * 2, bgd, (size_t)(C128_VDC_W - cols * 8));
    }
    if (y < C128_VDC_H) memset(m->vdc_fb + y * C128_VDC_W, bgd, (size_t)(C128_VDC_H - y) * C128_VDC_W);
    m->vdc_seq++;
    return true;
}

/* ---------------------------------------------------------------------------
 * The Z80's side (as VICE's z80mem.c lays it out)
 *
 * The Z80 sees the 8502's memory map but for three things: in bank 0 its
 * BIOS at $0000-$0FFF (what it writes there goes to the RAM at $D000);
 * with the I/O on, the colour RAM at $1000-$13FF; and never the I/O chips
 * in memory: $D000-$DFFF is RAM (or the character ROM with the system
 * ROM selected). The chips are its I/O space instead (IN/OUT at
 * $D000-$DFFF, the MMU there only with the I/O on), and IN/OUT at
 * $0000-$0FFF reach the RAM at $D000-$DFFF of bank 0.
 * ------------------------------------------------------------------------ */

static inline bool bank0(const c64_t *m) { return !(m->mmu[CR] & 0x40); }

static uint8_t *ram_page(c64_t *m, int p)
{
    static const int CSIZE[4] = { 4, 16, 32, 64 };
    uint8_t rcr = m->mmu[RCR];
    int cp = CSIZE[rcr & 3];
    if (((rcr & 4) && p < cp) || ((rcr & 8) && p >= 256 - cp)) return m->pg_ram[0][p];
    return m->pg_ram[bank0(m) ? 0 : 1][p];
}

static uint8_t zrd(void *ctx, uint16_t a)
{
    c64_t *m = ctx;
    int p = a >> 8;
    if (p < 0x10 && bank0(m)) return m->kernal128_orig[0x1000 + a];
    if (p >= 0x10 && p < 0x14 && !(m->mmu[CR] & 1)) return (uint8_t)(m->cram[a & 0x3FF] | 0xF0);
    if (p >= 0xD0 && p < 0xE0) {
        if (((m->mmu[CR] >> 4) & 3) == 0) return m->chargen128[a & 0xFFF];
        return ram_page(m, p)[a & 0xFF];
    }
    return m->rmap[p][a & 0xFF];
}

static void zwr(void *ctx, uint16_t a, uint8_t v)
{
    c64_t *m = ctx;
    int p = a >> 8;
    if (p < 0x10 && bank0(m)) {
        m->ram[0xD000 | (a & 0xFFF)] = v;
        return;
    }
    if (p >= 0x10 && p < 0x14 && !(m->mmu[CR] & 1)) {
        m->cram[a & 0x3FF] = v & 0x0F;
        return;
    }
    if (p == 0xFF) {
        c128_io_write(m, a, v);
        return;
    }
    if (p >= 0xD0 && p < 0xE0) {
        ram_page(m, p)[a & 0xFF] = v;
        return;
    }
    uint8_t *w = m->wmap[p];
    if (w) w[a & 0xFF] = v;
    else if (p == 0) m->zp[a & 0xFF] = v;
}

static uint8_t zin(void *ctx, uint16_t port)
{
    c64_t *m = ctx;
    int p = port >> 8;
    if (p < 0x10) return bank0(m) ? m->ram[0xD000 | (port & 0xFFF)] : zrd(ctx, port);
    if (p >= 0xD0 && p < 0xE0) {
        if (p == 0xD5 && (m->mmu[CR] & 1)) return 0;
        return c64_io_read(m, port);
    }
    return 0xFF;
}

static void zout(void *ctx, uint16_t port, uint8_t v)
{
    c64_t *m = ctx;
    int p = port >> 8;
    if (p < 0x10) {
        if (bank0(m)) m->ram[0xD000 | (port & 0xFFF)] = v;
        else zwr(ctx, port, v);
        return;
    }
    if (p >= 0xD0 && p < 0xE0) {
        if (p == 0xD5 && (m->mmu[CR] & 1)) return;
        c64_io_write(m, port, v);
    }
}

/* The Z80 until the next event or until it gives the bus back. Its 4 MHz
 * share the bus with the VIC: two T-states to one of the VIC's cycles. */
void c128_z80_run(c64_t *m)
{
    const cz80_bus_t bus = { m, zrd, zwr, zin, zout };
    while (m->z80_on && !c64_after(m->clk, m->next_ev)) {
        int t = cz80_step(&m->z80, &bus, m->irq != 0, m->nmi != 0);
        m->z80_half = (uint8_t)(m->z80_half + t);
        m->clk += m->z80_half >> 1;
        m->z80_half &= 1;
    }
}

