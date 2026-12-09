/*
 * P4OS - TI-99/4A: the TMS9918A.
 *
 * 16K of its own RAM, reached through two ports: data (each access moves
 * the address on; a read gives the byte fetched ahead and fetches the
 * next) and control (two bytes: the address's low byte, then its high
 * six bits with 01 to write or 00 to read, or a value and 10000rrr to
 * set register r). Reading the status clears its flags and the
 * interrupt.
 *
 *   R0  bit 1 M3 (bitmap)              R4  the pattern table, x >800
 *   R1  bit 6 the screen on, 5 the     R5  the sprite attributes, x >80
 *       interrupt, 4 M1 (text), 3 M2   R6  the sprite patterns, x >800
 *       (multicolour), 1 16x16         R7  text colour, backdrop
 *       sprites, 0 magnified
 *   R2  the names, x >400              status: 7 the frame's interrupt,
 *   R3  the colours, x >40                     6 a fifth sprite, 5 two
 *                                              sprites met, 4-0 which
 *
 * A line at a time, as the beam passes it (ti_mach.c calls each of the
 * 262): the screen's 192 lines in their mode, up to four sprites on each
 * (the fifth is what the status reports), the backdrop's colour in the
 * border, the flag and the interrupt as line 192 begins.
 */
#pragma GCC optimize("O2")

#include "ti_mach.h"

#include <string.h>

void ti_vdp_reset(ti_vdp_t *v)
{
    memset(v->reg, 0, sizeof v->reg);
    v->status = 0;
    v->latch = 0;
    v->ff = 0;
    v->buf = 0;
    v->addr = 0;
}

static void int_check(ti_mach_t *m)
{
    bool on = (m->vdp.status & 0x80) && (m->vdp.reg[1] & 0x20);
    if (on != m->vdp_int) {
        m->vdp_int = on;
        ti_int_update(m);
    }
}

uint8_t ti_vdp_read(ti_mach_t *m, bool status)
{
    ti_vdp_t *v = &m->vdp;
    v->ff = 0;
    if (status) {
        uint8_t s = v->status;
        v->status &= 0x1F;
        int_check(m);
        return s;
    }
    uint8_t d = v->buf;
    v->buf = v->vram[v->addr & 0x3FFF];
    v->addr = (uint16_t)((v->addr + 1) & 0x3FFF);
    return d;
}

void ti_vdp_write(ti_mach_t *m, bool ctrl, uint8_t val)
{
    ti_vdp_t *v = &m->vdp;
    if (!ctrl) {
        v->ff = 0;
        v->vram[v->addr & 0x3FFF] = val;
        v->buf = val;
        v->addr = (uint16_t)((v->addr + 1) & 0x3FFF);
        return;
    }
    if (!v->ff) {
        v->latch = val;
        v->addr = (uint16_t)((v->addr & 0x3F00) | val);
        v->ff = 1;
        return;
    }
    v->ff = 0;
    if (val & 0x80) {
#ifdef TI_VDP_DEBUG                                 /* tools/tihost.c's traces, when asked */
        TI_VDP_DEBUG(m, val & 7, v->latch);
#endif
        v->reg[val & 7] = v->latch;
        if ((val & 7) == 1) int_check(m);
        return;
    }
    v->addr = (uint16_t)(((val & 0x3F) << 8) | v->latch);
    if (!(val & 0x40)) {                                    /* set up to read: fetch ahead */
        v->buf = v->vram[v->addr];
        v->addr = (uint16_t)((v->addr + 1) & 0x3FFF);
    }
}

int ti_vdp_mode(const ti_vdp_t *v)
{
    if (v->reg[1] & 0x10) return 1;
    if (v->reg[1] & 0x08) return 2;
    if (v->reg[0] & 0x02) return 3;
    return 0;
}

/* ---------------------------------------------------------------------------
 * A line
 * ------------------------------------------------------------------------ */

static void bg_graphics1(const ti_vdp_t *v, int y, uint8_t *out)
{
    const uint8_t *vr = v->vram;
    uint16_t names = (uint16_t)((v->reg[2] & 0x0F) << 10) + (uint16_t)((y >> 3) * 32);
    uint16_t pats = (uint16_t)((v->reg[4] & 0x07) << 11);
    uint16_t cols = (uint16_t)(v->reg[3] << 6);
    for (int cx = 0; cx < 32; cx++) {
        uint8_t n = vr[names + cx];
        uint8_t p = vr[(pats + n * 8 + (y & 7)) & 0x3FFF];
        uint8_t c = vr[(cols + (n >> 3)) & 0x3FFF];
        uint8_t fg = c >> 4, bg = c & 15;
        for (int b = 0; b < 8; b++) *out++ = (p & (0x80 >> b)) ? fg : bg;
    }
}

static void bg_bitmap(const ti_vdp_t *v, int y, uint8_t *out)
{
    const uint8_t *vr = v->vram;
    uint16_t names = (uint16_t)((v->reg[2] & 0x0F) << 10) + (uint16_t)((y >> 3) * 32);
    uint16_t pbase = (uint16_t)((v->reg[4] & 0x04) << 11);
    uint16_t cbase = (uint16_t)((v->reg[3] & 0x80) << 6);
    uint16_t pmask = (uint16_t)(((v->reg[4] & 3) << 8) | 0xFF);
    uint16_t cmask = (uint16_t)(((v->reg[3] & 0x7F) << 3) | 7);
    uint16_t third = (uint16_t)((y >> 6) << 8);
    for (int cx = 0; cx < 32; cx++) {
        uint16_t code = (uint16_t)(vr[names + cx] | third);
        uint8_t p = vr[pbase + ((code & pmask) << 3) + (y & 7)];
        uint8_t c = vr[cbase + ((code & cmask) << 3) + (y & 7)];
        uint8_t fg = c >> 4, bg = c & 15;
        for (int b = 0; b < 8; b++) *out++ = (p & (0x80 >> b)) ? fg : bg;
    }
}

static void bg_multicolour(const ti_vdp_t *v, int y, uint8_t *out)
{
    const uint8_t *vr = v->vram;
    uint16_t names = (uint16_t)((v->reg[2] & 0x0F) << 10) + (uint16_t)((y >> 3) * 32);
    uint16_t pats = (uint16_t)((v->reg[4] & 0x07) << 11);
    int sub = ((y >> 3) & 3) * 2 + ((y >> 2) & 1);
    for (int cx = 0; cx < 32; cx++) {
        uint8_t c = vr[(pats + vr[names + cx] * 8 + sub) & 0x3FFF];
        uint8_t l = c >> 4, r = c & 15;
        out[0] = out[1] = out[2] = out[3] = l;
        out[4] = out[5] = out[6] = out[7] = r;
        out += 8;
    }
}

/* text: 40 columns of six pixels, eight of backdrop at each side */
static void bg_text(const ti_vdp_t *v, int y, uint8_t *out)
{
    const uint8_t *vr = v->vram;
    uint16_t names = (uint16_t)((v->reg[2] & 0x0F) << 10) + (uint16_t)((y >> 3) * 40);
    uint16_t pats = (uint16_t)((v->reg[4] & 0x07) << 11);
    uint8_t fg = v->reg[7] >> 4, bg = v->reg[7] & 15;
    memset(out, bg, 8);
    out += 8;
    for (int cx = 0; cx < 40; cx++) {
        uint8_t p = vr[(pats + vr[(names + cx) & 0x3FFF] * 8 + (y & 7)) & 0x3FFF];
        for (int b = 0; b < 6; b++) *out++ = (p & (0x80 >> b)) ? fg : bg;
    }
    memset(out, bg, 8);
}

/* the sprites on line y over the line's pixels */
static void sprites(ti_vdp_t *v, int y, uint8_t *px)
{
    const uint8_t *vr = v->vram;
    uint16_t sat = (uint16_t)((v->reg[5] & 0x7F) << 7);
    uint16_t spg = (uint16_t)((v->reg[6] & 0x07) << 11);
    int size = (v->reg[1] & 0x02) ? 16 : 8;
    int mag = v->reg[1] & 0x01;
    int h = size << mag;
    int vis[4], nv = 0, s;
    for (s = 0; s < 32; s++) {
        const uint8_t *a = vr + sat + s * 4;
        if (a[0] == 0xD0) break;
        int sy = (a[0] + 1) & 0xFF;
        if (sy > 0xE0) sy -= 256;
        if (y < sy || y >= sy + h) continue;
        if (nv == 4) {
            if (!(v->status & 0x40)) v->status = (uint8_t)((v->status & 0xA0) | 0x40 | s);
            break;
        }
        vis[nv++] = s;
    }
    if (!(v->status & 0x40)) v->status = (uint8_t)((v->status & 0xE0) | (s > 31 ? 31 : s));
    if (!nv) return;

    uint8_t cover[256 + 64];                                /* sprite pixels set, for collisions and priority */
    memset(cover, 0, sizeof cover);
    for (int i = 0; i < nv; i++) {
        const uint8_t *a = vr + sat + vis[i] * 4;
        int sy = (a[0] + 1) & 0xFF;
        if (sy > 0xE0) sy -= 256;
        int row = (y - sy) >> mag;
        int x = a[1] - ((a[3] & 0x80) ? 32 : 0);
        uint8_t col = a[3] & 15;
        uint8_t pat = size == 16 ? (a[2] & 0xFC) : a[2];
        const uint8_t *pp = vr + ((spg + pat * 8 + row) & 0x3FFF);
        uint16_t bits = (uint16_t)(pp[0] << 8);
        if (size == 16) bits |= pp[16];
        int w = size << mag;
        for (int k = 0; k < w; k++) {
            if (!(bits & (0x8000 >> (k >> mag)))) continue;
            int xx = x + k;
            if (xx < 0 || xx >= 256) continue;
            if (cover[xx]) {
                v->status |= 0x20;                          /* two sprites met */
                continue;
            }
            cover[xx] = 1;
            if (col) px[xx] = col;
        }
    }
}

void ti_vdp_line(ti_mach_t *m, int line)
{
    ti_vdp_t *v = &m->vdp;
    uint8_t backdrop = v->reg[7] & 15;
    if (!backdrop) backdrop = 1;
    int fy;
    if (line < 192) fy = TI_BORDER_Y + line;
    else if (line < 192 + TI_BORDER_Y) fy = TI_BORDER_Y + line;
    else if (line >= TI_LINES - TI_BORDER_Y) fy = line - (TI_LINES - TI_BORDER_Y);
    else fy = -1;

    if (line < 192 && m->fb) {
        uint8_t *px = m->lbuf;
        uint8_t *row = m->fb + (size_t)fy * TI_FB_W;
        if (!(v->reg[1] & 0x40)) {
            memset(row, backdrop, TI_FB_W);
        } else {
            int mode = ti_vdp_mode(v);
            if (mode == 1) bg_text(v, line, px);
            else if (mode == 2) bg_multicolour(v, line, px);
            else if (mode == 3) bg_bitmap(v, line, px);
            else bg_graphics1(v, line, px);
            if (mode != 1) sprites(v, line, px);
            memset(row, backdrop, TI_BORDER_X);
            for (int x = 0; x < 256; x++) row[TI_BORDER_X + x] = px[x] ? px[x] : backdrop;
            memset(row + TI_BORDER_X + 256, backdrop, TI_BORDER_X);
        }
    } else if (fy >= 0 && m->fb) {
        memset(m->fb + (size_t)fy * TI_FB_W, backdrop, TI_FB_W);
    }

    if (line == 191) {
        v->status |= 0x80;
        int_check(m);
    }
}
