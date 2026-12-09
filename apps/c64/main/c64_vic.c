/*
 * P4OS - Commodore 64: the VIC-II.
 *
 * A raster line at a time, but drawn lazily: the line is made of cycles,
 * and the cycles are worked through (the c-accesses of a badline, a
 * column of graphics, eight pixels out) only when something needs them to
 * be done: a register written, the bank switched, the end of the line.
 * So a colour changed in the middle of a line changes it from that cycle
 * on, as on the real chip, and a split, a raster bar or an opened border
 * land where they should, without paying for a full cycle-exact chip.
 *
 * The CPU loses its cycles to the VIC as events (c64_main.c's scheduler):
 * on a badline it stops from cycle 12 to 55, and the sprites' DMA takes two
 * cycles each at the start of the line. Christian Bauer's "The MOS 6567/6569
 * video controller (VIC-II) and its application in the Commodore 64" is the
 * map for the counters (VC, VCBASE, RC, the sprites' MC and MCBASE) and the
 * border flip-flops; what is simplified here is said where it is.
 *
 * Pixels are palette indices (0..15); the app turns them into colours.
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2", "jump-tables", "tree-switch-conversion")
#endif

#include "c64.h"

#include <string.h>

#define X0          13                  /* the cycle whose pixels start at x 0 */
#define LBUF_OFF    8                   /* lbuf[x + 8]                         */

static inline uint8_t vread(const c64_t *m, uint16_t a)
{
    a &= 0x3FFF;
    return m->vmap[a >> 8][a & 0xFF];
}

static inline uint16_t vm_base(const c64_vic_t *v) { return (uint16_t)((v->reg[0x18] & 0xF0) << 6); }

static bool badline_cond(const c64_vic_t *v)
{
    return v->den_latch && v->line >= 0x30 && v->line <= 0xF7 && (v->line & 7) == (v->reg[0x11] & 7);
}

static void irq_update(c64_t *m)
{
    c64_vic_t *v = &m->vic;
    c64_irq_set(m, C64_IRQ_VIC, (v->irq_flags & v->irq_mask & 0x0F) != 0);
}

static void raster_check(c64_t *m)
{
    c64_vic_t *v = &m->vic;
    if (v->line == v->irq_line) {
        v->irq_flags |= 1;
        irq_update(m);
    }
}

static void c_access(c64_t *m)
{
    c64_vic_t *v = &m->vic;
    uint16_t vm = vm_base(v);
    for (int i = 0; i < 40; i++) {
        uint16_t p = (uint16_t)((v->vc + i) & 0x3FF);
        v->vbuf[i] = vread(m, (uint16_t)(vm + p));
        v->cbuf[i] = m->cram[p];
    }
}

/* ---------------------------------------------------------------------------
 * A column of graphics: eight pixels into the line buffer, with the
 * foreground mask the sprites' priority and collisions use. The eight
 * pixels are made as two 32-bit words (a byte a pixel, the first pixel in
 * the low byte) from a table of the data byte's bits.
 * ------------------------------------------------------------------------ */
static uint32_t BITS[256][2];           /* 0xFF where the bit is set           */

static void bits_init(void)
{
    if (BITS[255][0]) return;
    for (int d = 0; d < 256; d++)
        for (int i = 0; i < 8; i++)
            if (d & (0x80 >> i)) BITS[d][i >> 2] |= 0xFFu << ((i & 3) * 8);
}

/* Eight bytes at any alignment (the fine scroll moves the columns): as
 * whole words, the ones at the ends merged with what is there. */
static inline void put8(uint8_t *out, uint32_t w0, uint32_t w1)
{
    unsigned s = (unsigned)((uintptr_t)out & 3);
    if (!s) {
        ((uint32_t *)out)[0] = w0;
        ((uint32_t *)out)[1] = w1;
        return;
    }
    uint32_t *p = (uint32_t *)(out - s);
    unsigned sh = s * 8;
    uint32_t keep = (1u << sh) - 1;                     /* the bytes before 'out' */
    p[0] = (p[0] & keep) | (w0 << sh);
    p[1] = (w0 >> (32 - sh)) | (w1 << sh);
    p[2] = (p[2] & ~keep) | (w1 >> (32 - sh));
}

/* fg NULL: the foreground mask is not wanted (no sprites on the line) */
static inline void hires(uint8_t *out, uint8_t *fg, uint8_t data, uint8_t f, uint8_t b)
{
    uint32_t m0 = BITS[data][0], m1 = BITS[data][1];
    uint32_t F = f * 0x01010101u, B = b * 0x01010101u;
    put8(out, (F & m0) | (B & ~m0), (F & m1) | (B & ~m1));
    if (fg) put8(fg, m0 & 0x01010101u, m1 & 0x01010101u);
}

static inline void multi(uint8_t *out, uint8_t *fg, uint8_t data, const uint8_t *c4)
{
    uint8_t p0 = data >> 6, p1 = (data >> 4) & 3, p2 = (data >> 2) & 3, p3 = data & 3;
    put8(out, (uint32_t)c4[p0] * 0x0101u | (uint32_t)c4[p1] * 0x01010000u,
              (uint32_t)c4[p2] * 0x0101u | (uint32_t)c4[p3] * 0x01010000u);
    if (fg)
        put8(fg, (uint32_t)(p0 >> 1) * 0x0101u | (uint32_t)(p1 >> 1) * 0x01010000u,
                 (uint32_t)(p2 >> 1) * 0x0101u | (uint32_t)(p3 >> 1) * 0x01010000u);
}

/* One column's eight pixels, in the mode. */
static inline void draw_col(const c64_vic_t *v, int mode, uint8_t *out, uint8_t *fg, uint8_t data,
                            uint8_t cc, uint8_t cl, uint8_t b0)
{
    switch (mode) {
    case 0:                                             /* standard text */
        hires(out, fg, data, cl & 15, b0);
        break;
    case 1:                                             /* multicolour text */
        if (cl & 8) {
            uint8_t c4[4] = { b0, (uint8_t)(v->reg[0x22] & 15), (uint8_t)(v->reg[0x23] & 15), (uint8_t)(cl & 7) };
            multi(out, fg, data, c4);
        } else {
            hires(out, fg, data, cl & 7, b0);
        }
        break;
    case 2:                                             /* standard bitmap */
        hires(out, fg, data, cc >> 4, cc & 15);
        break;
    case 3: {                                           /* multicolour bitmap */
        uint8_t c4[4] = { b0, (uint8_t)(cc >> 4), (uint8_t)(cc & 15), (uint8_t)(cl & 15) };
        multi(out, fg, data, c4);
        break;
    }
    case 4:                                             /* extended background */
        hires(out, fg, data, cl & 15, v->reg[0x21 + (cc >> 6)] & 15);
        break;
    default: {                                          /* the invalid modes: black */
        static const uint8_t black[4] = { 0, 0, 0, 0 };
        if (mode == 6 || (mode == 5 && !(cl & 8))) hires(out, fg, data, 0, 0);
        else multi(out, fg, data, black);
        break;
    }
    }
}

/* Columns [col0, col1) of the graphics into the line buffer (the registers
 * do not change in between: a write first brings the line up to it). */
static void columns(c64_t *m, int col0, int col1, bool draw)
{
    c64_vic_t *v = &m->vic;
    uint8_t c1 = v->reg[0x11], c2 = v->reg[0x16];
    int mode = ((c1 & 0x60) | (c2 & 0x10)) >> 4;
    uint8_t b0 = v->reg[0x21] & 15;
    int n = col1 - col0;
    /* the foreground mask is only for the sprites, which are known for the
     * whole line at its start */
    bool fgw = v->spr_on != 0;
    int x = 24 + col0 * 8 + (c2 & 7) + LBUF_OFF;
    uint8_t *out = m->lbuf + x, *fg = fgw ? m->lfg + x : NULL;

    if (!v->display) {
        if (!draw) return;
        uint8_t data = vread(m, (mode & 4) ? 0x39FF : 0x3FFF);
        for (int i = 0; i < n; i++, out += 8) {
            draw_col(v, mode, out, fg, data, 0, 0, b0);
            if (fg) fg += 8;
        }
        return;
    }
    if (!draw) {
        v->vc = (uint16_t)((v->vc + n) & 0x3FF);
        v->vmli = (uint8_t)(v->vmli + n);
        return;
    }
    uint16_t vc = v->vc;
    uint8_t vmli = v->vmli, rc = v->rc;
    uint16_t cbase = (mode & 2) ? (uint16_t)((v->reg[0x18] & 0x08) << 10) : (uint16_t)((v->reg[0x18] & 0x0E) << 10);
    uint16_t amask = (mode & 4) ? 0x39FF : 0xFFFF;
    for (int i = 0; i < n; i++, out += 8) {
        uint8_t cc = v->vbuf[vmli], cl = v->cbuf[vmli];
        uint16_t addr = (mode & 2) ? (uint16_t)(cbase | ((vc & 0x3FF) << 3) | rc) : (uint16_t)(cbase | (cc << 3) | rc);
        uint8_t data = vread(m, addr & amask);
        vc = (uint16_t)((vc + 1) & 0x3FF);
        vmli++;
        draw_col(v, mode, out, fg, data, cc, cl, b0);
        if (fg) fg += 8;
    }
    v->vc = vc;
    v->vmli = vmli;
}

/* ---------------------------------------------------------------------------
 * Eight pixels out: the border, the graphics, the sprites.
 * ------------------------------------------------------------------------ */

/* The sprites over [xa, xb) of the line (a stretch with the border open):
 * the lower number in front, behind the graphics where MDP says, and the
 * collisions. */
static void sprites_range(c64_t *m, int xa, int xb, int gend, uint8_t *row)
{
    c64_vic_t *v = &m->vic;
    if (xa < v->spr_lo) xa = v->spr_lo;
    if (xb > v->spr_hi) xb = v->spr_hi;
    if (xa >= xb) return;
    int n = xb - xa;
    uint8_t smask[C64_FB_W + 16], scol[C64_FB_W + 16];
    memset(smask, 0, (size_t)n);
    bool any = false;
    for (int i = 7; i >= 0; i--) {
        if (!(v->spr_on & (1 << i))) continue;
        int sx = v->reg[i * 2] | ((v->reg[0x10] >> i) & 1) << 8;
        if (sx >= 0x1F8) sx -= 504;
        int xe = (v->reg[0x1D] >> i) & 1;
        int w = 24 << xe;
        int a = sx > xa ? sx : xa, e = sx + w < xb ? sx + w : xb;
        if (a >= e) continue;
        uint32_t d = v->spr[i].data;
        if (!d) continue;
        bool mc = (v->reg[0x1C] >> i) & 1;
        uint8_t c[4] = { 0, (uint8_t)(v->reg[0x25] & 15), (uint8_t)(v->reg[0x27 + i] & 15), (uint8_t)(v->reg[0x26] & 15) };
        uint8_t bit_i = (uint8_t)(1 << i);
        for (int x = a; x < e; x++) {
            int bit = (x - sx) >> xe;
            uint8_t p;
            if (mc) p = (uint8_t)((d >> (22 - (bit & ~1))) & 3);
            else p = (d >> (23 - bit)) & 1 ? 2 : 0;
            if (!p) continue;
            scol[x - xa] = c[p];
            smask[x - xa] |= bit_i;
            any = true;
        }
    }
    if (!any) return;
    uint8_t prio = v->reg[0x1B];
    uint8_t *dst = row + xa + 8;
    for (int k = 0; k < n; k++) {
        uint8_t sm = smask[k];
        if (!sm) continue;
        uint8_t front = (uint8_t)(sm & -sm);            /* the lowest number */
        if (sm != front) {
            if (!v->ss_coll) {
                v->irq_flags |= 4;
                irq_update(m);
            }
            v->ss_coll |= sm;
        }
        int gx = xa + k;
        bool fgp = gx >= 24 && gx < gend && m->lfg[gx + LBUF_OFF];
        if (fgp) {
            if (!v->sb_coll) {
                v->irq_flags |= 2;
                irq_update(m);
            }
            v->sb_coll |= sm;
        }
        if (fgp && (prio & front)) continue;            /* behind the graphics */
        dst[k] = scol[k];
    }
}

/* The x span of the sprites on this line, so stretches without any skip them. */
static void spr_span(c64_vic_t *v)
{
    int lo = 1000, hi = -1000;
    for (int i = 0; i < 8; i++) {
        if (!(v->spr_on & (1 << i))) continue;
        int sx = v->reg[i * 2] | ((v->reg[0x10] >> i) & 1) << 8;
        if (sx >= 0x1F8) sx -= 504;
        int w = 24 << ((v->reg[0x1D] >> i) & 1);
        if (sx < lo) lo = sx;
        if (sx + w > hi) hi = sx + w;
    }
    v->spr_lo = (int16_t)lo;
    v->spr_hi = (int16_t)hi;
}

/* The pixels of cycles [ca, cb) out, eight a cycle: cut where the border's
 * flip-flops can change (the left and right compare positions), each
 * stretch either border or graphics with the sprites over it. */
static void out_range(c64_t *m, int ca, int cb, uint8_t *row)
{
    c64_vic_t *v = &m->vic;
    int xa = (ca - X0) * 8, xb = (cb - X0) * 8;
    uint8_t c1 = v->reg[0x11], c2 = v->reg[0x16];
    int left = (c2 & 8) ? 24 : 31, right = (c2 & 8) ? 344 : 335;
    uint8_t bc = v->reg[0x20] & 15, b0 = v->reg[0x21] & 15;
    int gend = 344 + (c2 & 7);
    int x = xa;
    while (x < xb) {
        if (x == right) v->mborder = 1;
        if (x == left) {
            uint16_t top = (c1 & 8) ? 51 : 55, bot = (c1 & 8) ? 251 : 247;
            if (v->line == bot) v->vborder = 1;
            if (v->line == top && (c1 & 0x10)) v->vborder = 0;
            if (!v->vborder) v->mborder = 0;
        }
        int nx = xb;
        if (left > x && left < nx) nx = left;
        if (right > x && right < nx) nx = right;
        uint8_t *dst = row + x + 8;
        if (v->mborder) {
            memset(dst, bc, (size_t)(nx - x));
        } else {
            /* the graphics where the columns are, the background around */
            int g0 = x > 24 ? x : 24, g1 = nx < gend ? nx : gend;
            if (g0 >= g1) {
                memset(dst, b0, (size_t)(nx - x));
            } else {
                if (g0 > x) memset(dst, b0, (size_t)(g0 - x));
                memcpy(row + g0 + 8, m->lbuf + g0 + LBUF_OFF, (size_t)(g1 - g0));
                if (nx > g1) memset(row + g1 + 8, b0, (size_t)(nx - g1));
            }
            if (v->spr_on) sprites_range(m, x, nx, gend, row);
        }
        x = nx;
    }
}

/* ---------------------------------------------------------------------------
 * The cycles of a line, a stretch at a time: what happens at cycles 14 and
 * 15, the columns of graphics (16 to 55), the pixels out (12 to 59) and
 * cycle 58, each for the part of [rendered, to) it falls in.
 * ------------------------------------------------------------------------ */

static void run_cycles(c64_t *m, int to)
{
    c64_vic_t *v = &m->vic;
    if (to > v->line_cycles) to = v->line_cycles;
    int c0 = v->rendered, c1 = to;
    if (c0 >= c1) return;
    bool vis = v->line >= m->first_line && v->line <= m->last_line && !m->vic_hidden;
    /* a line the vertical border covers shows no graphics (only the top
     * compare line can open it, at the left edge) */
    bool draw = vis && !(v->vborder && v->line != 51 && v->line != 55);
    if (c0 <= 14 && c1 > 14) {
        v->vc = v->vcbase;
        v->vmli = 0;
        if (v->badline) v->rc = 0;
    }
    if (c0 <= 15 && c1 > 15 && v->badline) {
        c_access(m);
        v->display = 1;
    }
    int ca = c0 > 16 ? c0 : 16, cb = c1 < 56 ? c1 : 56;
    if (ca < cb) {
        if (ca == 16) {
            uint8_t b0 = v->reg[0x21] & 15;
            memset(m->lbuf + 24 + LBUF_OFF, b0, 8);
            if (v->spr_on) memset(m->lfg + 24 + LBUF_OFF, 0, 8);
        }
        columns(m, ca - 16, cb - 16, draw);
        if (cb == 56) {
            int e = 24 + 320 + (v->reg[0x16] & 7) + LBUF_OFF;
            memset(m->lbuf + e, v->reg[0x21] & 15, 8);
            if (v->spr_on) memset(m->lfg + e, 0, 8);
        }
    }
    if (vis) {
        int oa = c0 > 12 ? c0 : 12, ob = c1 < 60 ? c1 : 60;
        if (oa < ob) out_range(m, oa, ob, m->fb + (v->line - m->first_line) * C64_FB_W);
    }
    if (c0 <= 58 && c1 > 58) {
        if (v->rc == 7) {
            v->vcbase = v->vc;
            if (!v->badline) v->display = 0;
        }
        if (v->display) v->rc = (v->rc + 1) & 7;
    }
    v->rendered = (uint8_t)c1;
}

void c64_vic_catch_up(c64_t *m)
{
    c64_vic_t *v = &m->vic;
    int32_t cyc = (int32_t)(m->clk - v->line_clk);
    if (cyc <= v->rendered) return;
    run_cycles(m, cyc > v->line_cycles ? v->line_cycles : cyc);
}

/* ---------------------------------------------------------------------------
 * The sprites between two lines (cycles 55 to 58 and 15/16 of the next),
 * done at the end of the line: see Bauer's rules 1-9.
 * ------------------------------------------------------------------------ */
static int sprites_line_end(c64_t *m)
{
    c64_vic_t *v = &m->vic;
    uint8_t en = v->reg[0x15], ye = v->reg[0x17];
    uint8_t ras = (uint8_t)v->line;
    int dma_n = 0;
    for (int i = 0; i < 8; i++) {
        c64_spr_t *s = &v->spr[i];
        bool yx = (ye >> i) & 1;
        /* cycle 15/16 of this line, late: MCBASE follows MC, and the end */
        if (s->exp_ff) s->mcbase = s->mc;
        if (s->mcbase >= 63) {
            s->dma = 0;
            s->disp = 0;
        }
        /* cycle 55/56 */
        if (yx) s->exp_ff ^= 1;
        else s->exp_ff = 1;
        if ((en >> i & 1) && v->reg[1 + i * 2] == ras && !s->dma) {
            s->dma = 1;
            s->mcbase = 0;
            if (yx) s->exp_ff = 0;
        }
        /* cycle 58 */
        s->mc = s->mcbase;
        if (s->dma && v->reg[1 + i * 2] == ras) s->disp = 1;
        /* the p- and s-accesses for the next line */
        if (s->dma) {
            uint16_t ptr = (uint16_t)(vread(m, (uint16_t)(vm_base(v) + 0x3F8 + i)) << 6);
            uint32_t d = 0;
            for (int k = 0; k < 3; k++) {
                d = (d << 8) | vread(m, (uint16_t)(ptr + s->mc));
                s->mc = (s->mc + 1) & 63;
            }
            s->data = d;
            dma_n++;
        }
    }
    return dma_n;
}

/* ---------------------------------------------------------------------------
 * The scheduler's event: the CPU stopped by a badline, or the line's end
 * ------------------------------------------------------------------------ */

static void schedule(c64_t *m)
{
    c64_vic_t *v = &m->vic;
    if (v->badline && !v->stalled) m->vic_ev = v->line_clk + 12;
    else m->vic_ev = v->line_clk + v->line_cycles;
}

void c64_vic_event(c64_t *m)
{
    c64_vic_t *v = &m->vic;
    uint32_t end = v->line_clk + v->line_cycles;
    if (v->badline && !v->stalled && !c64_after(m->clk, end)) {
        v->stalled = 1;
        uint32_t to = v->line_clk + 55;
        if (!c64_after(m->clk, to)) m->clk = to;
        schedule(m);
        return;
    }

    /* the end of the line */
    run_cycles(m, v->line_cycles);
    int dma = sprites_line_end(m);

    v->line_clk = end;
    v->rendered = 0;
    v->line++;
    if (v->line >= v->lines) {
        v->line = 0;
        v->vcbase = 0;
        v->den_latch = 0;
        v->frame_done = 1;
        v->frame++;
    }
    if (v->line == 0x30 && (v->reg[0x11] & 0x10)) v->den_latch = 1;

    /* the vertical border, at cycle 63 */
    {
        uint8_t c1 = v->reg[0x11];
        uint16_t top = (c1 & 8) ? 51 : 55, bot = (c1 & 8) ? 251 : 247;
        if (v->line == bot) v->vborder = 1;
        if (v->line == top && (c1 & 0x10)) v->vborder = 0;
    }

    v->badline = badline_cond(v);
    v->stalled = 0;
    if (v->badline) v->display = 1;

    /* which sprites draw on this line */
    v->spr_on = 0;
    for (int i = 0; i < 8; i++)
        if (v->spr[i].disp) v->spr_on |= (uint8_t)(1 << i);
    if (v->spr_on) spr_span(v);

    raster_check(m);
    /* the sprites' DMA: two cycles each and the three of the bus handover */
    if (dma) m->clk += (uint32_t)(dma * 2 + 3);

    c64_drive_sync(m);
    schedule(m);
}

/* ---------------------------------------------------------------------------
 * Registers
 * ------------------------------------------------------------------------ */

uint8_t c64_vic_read(c64_t *m, uint8_t r)
{
    c64_vic_t *v = &m->vic;
    switch (r) {
    case 0x11:
        return (uint8_t)((v->reg[0x11] & 0x7F) | ((v->line & 0x100) >> 1));
    case 0x12:
        return (uint8_t)v->line;
    case 0x13: case 0x14:
        return 0;
    case 0x16:
        return v->reg[0x16] | 0xC0;
    case 0x18:
        return v->reg[0x18] | 0x01;
    case 0x19:
        return (uint8_t)(v->irq_flags | 0x70 | ((v->irq_flags & v->irq_mask & 0x0F) ? 0x80 : 0));
    case 0x1A:
        return v->irq_mask | 0xF0;
    case 0x1E: {
        c64_vic_catch_up(m);
        uint8_t c = v->ss_coll;
        v->ss_coll = 0;
        return c;
    }
    case 0x1F: {
        c64_vic_catch_up(m);
        uint8_t c = v->sb_coll;
        v->sb_coll = 0;
        return c;
    }
    default:
        if (r >= 0x20 && r <= 0x2E) return v->reg[r] | 0xF0;
        if (r >= 0x2F) return 0xFF;
        return v->reg[r];
    }
}

void c64_vic_write(c64_t *m, uint8_t r, uint8_t v8)
{
    c64_vic_t *v = &m->vic;
    if (r >= 0x2F) return;
    c64_vic_catch_up(m);
    switch (r) {
    case 0x11: {
        v->reg[0x11] = v8;
        v->irq_line = (uint16_t)((v->irq_line & 0xFF) | ((v8 & 0x80) << 1));
        if (v->line == 0x30 && (v8 & 0x10)) v->den_latch = 1;
        int cyc = (int)(m->clk - v->line_clk);
        bool bl = badline_cond(v);
        if (bl != v->badline && cyc < 55) {
            v->badline = bl;
            if (bl) {
                v->display = 1;
                if (cyc >= 15) c_access(m);
            }
            v->stalled = 0;
            schedule(m);
            c64_sched(m);
        }
        raster_check(m);
        break;
    }
    case 0x12:
        v->reg[0x12] = v8;
        v->irq_line = (uint16_t)((v->irq_line & 0x100) | v8);
        raster_check(m);
        break;
    case 0x19:
        v->irq_flags &= (uint8_t)~(v8 & 0x0F);
        irq_update(m);
        break;
    case 0x1A:
        v->irq_mask = v8 & 0x0F;
        irq_update(m);
        break;
    case 0x1E: case 0x1F:
        break;
    case 0x17: {
        /* clearing Y expansion sets the flip-flop (rule 1) */
        v->reg[0x17] = v8;
        for (int i = 0; i < 8; i++)
            if (!((v8 >> i) & 1)) v->spr[i].exp_ff = 1;
        break;
    }
    default:
        v->reg[r] = v8;
        if ((r <= 0x10 || r == 0x1D) && v->spr_on) spr_span(v);
        break;
    }
}

void c64_vic_sched(c64_t *m) { schedule(m); }

void c64_vic_reset(c64_t *m)
{
    c64_vic_t *v = &m->vic;
    uint8_t cyc = v->line_cycles;
    uint16_t lines = v->lines;
    memset(v, 0, sizeof *v);
    v->line_cycles = cyc ? cyc : 63;
    v->lines = lines ? lines : 312;
    v->line_clk = m->clk;
    v->vborder = v->mborder = 1;
    for (int i = 0; i < 8; i++) v->spr[i].exp_ff = 1;
    v->bank = 0;
    bits_init();
    c64_vic_remap(m);
    schedule(m);
}
