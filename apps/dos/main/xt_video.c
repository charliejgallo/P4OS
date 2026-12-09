/*
 * P4OS - DOS: the video cards, and the video BIOS (INT 10h).
 *
 *   CGA        text 40 and 80 columns (8x8), 320x200 in 4 colours, 640x200
 *              in 2; its registers drawn as they are, so the 160x100 in 16
 *              colours of some games (text with two-line characters) works
 *   Hercules   the MDA's text (9x14) and the 720x348 graphics of its own
 *   EGA        the above but Hercules, and 320x200, 640x200 and 640x350 in
 *              16 colours out of 64, with its four planes, latches, write
 *              modes, set/reset, the start address, the offset and the
 *              pixel panning games scroll with, the split screen
 *   VGA        the EGA and 640x480 in 16, 320x200 in 256 (13h) and its
 *              unchained "mode X", the 256 colours of the DAC; text in 9x16
 *
 * Memory: text and the CGA's graphics are in the PC's own memory at
 * B0000/B8000 (writes mark the picture as changed, xt_mach.c); the planes
 * are m->vram, 4 x 64 KB, the four bytes of an address side by side
 * (vram[addr * 4 + plane]), so chain-4's 320x200 is a straight line of
 * bytes, the same memory mode X sees in planes.
 *
 * The picture is drawn once a frame, when something changed, into m->fb
 * as palette indices with their colours in m->pal: a frame's changes in
 * the middle of it (palette tricks) are not seen.
 */
#ifndef __clang__
#pragma GCC optimize("O2")
#endif

#include "xt.h"

#include <string.h>

#define BDA(o) (0x400u + (o))

#define AX (m->r.w[XR_AX])
#define BX (m->r.w[XR_BX])
#define CX (m->r.w[XR_CX])
#define DX (m->r.w[XR_DX])
#define BP (m->r.w[XR_BP])
#define DI (m->r.w[XR_DI])
#define AL (m->r.b[0])
#define AH (m->r.b[1])
#define BL (m->r.b[6])
#define BH (m->r.b[7])
#define CL (m->r.b[2])
#define CH (m->r.b[3])
#define DL (m->r.b[4])
#define DH (m->r.b[5])

static inline uint8_t rd8(xt_t *m, uint32_t a) { return xt_rb(m, a); }
static inline uint16_t rd16(xt_t *m, uint32_t a) { return xt_rw(m, a); }
static inline void wr8(xt_t *m, uint32_t a, uint8_t v) { m->mem[a & 0xFFFFF] = v; }
static inline void wr16(xt_t *m, uint32_t a, uint16_t v) { wr8(m, a, (uint8_t)v); wr8(m, a + 1, (uint8_t)(v >> 8)); }

/* the CGA's 16 colours, brown as the IBM monitor made it */
static const uint32_t CGA16[16] = {
    0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA,
    0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF,
};

static uint32_t ega64(int i)
{
    int r = ((i >> 2) & 1) * 0xAA + ((i >> 5) & 1) * 0x55;
    int g = ((i >> 1) & 1) * 0xAA + ((i >> 4) & 1) * 0x55;
    int b = (i & 1) * 0xAA + ((i >> 3) & 1) * 0x55;
    return (uint32_t)(r << 16 | g << 8 | b);
}

static const uint8_t EGA_PAL[16] = { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x14, 0x07,
                                     0x38, 0x39, 0x3A, 0x3B, 0x3C, 0x3D, 0x3E, 0x3F };
static const uint8_t EGA_PAL200[16] = { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
                                        0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17 };

static bool ega_or_vga(const xt_t *m) { return m->v.card == XT_VID_EGA || m->v.card == XT_VID_VGA; }

/* the VGA's 256 default colours: the 16, 16 greys, then hues */
static void dac_default(xt_t *m, bool all256)
{
    xt_video_t *v = &m->v;
    for (int i = 0; i < 64; i++) {
        uint32_t c = ega64(i);
        v->dac[i][0] = (uint8_t)((c >> 16) >> 2);
        v->dac[i][1] = (uint8_t)((c >> 8 & 255) >> 2);
        v->dac[i][2] = (uint8_t)((c & 255) >> 2);
    }
    if (!all256) return;
    for (int i = 0; i < 16; i++) {
        v->dac[i][0] = (uint8_t)((CGA16[i] >> 16) >> 2);
        v->dac[i][1] = (uint8_t)((CGA16[i] >> 8 & 255) >> 2);
        v->dac[i][2] = (uint8_t)((CGA16[i] & 255) >> 2);
    }
    static const uint8_t GREY[16] = { 0, 5, 8, 11, 14, 17, 20, 24, 28, 32, 36, 40, 45, 50, 56, 63 };
    for (int i = 0; i < 16; i++) v->dac[16 + i][0] = v->dac[16 + i][1] = v->dac[16 + i][2] = GREY[i];
    /* 9 blocks of 24: three intensities, three saturations, 24 hues */
    static const uint8_t HI[3][3] = { { 63, 31, 0 }, { 63, 45, 31 }, { 63, 54, 45 } };
    static const uint8_t MID[3][3] = { { 28, 14, 0 }, { 28, 20, 14 }, { 28, 24, 20 } };
    static const uint8_t LO[3][3] = { { 16, 8, 0 }, { 16, 11, 8 }, { 16, 13, 11 } };
    const uint8_t(*lev[3])[3] = { HI, MID, LO };
    int idx = 32;
    for (int l = 0; l < 3; l++) {
        for (int s = 0; s < 3; s++) {
            uint8_t hi = lev[l][s][0], mi = lev[l][s][1], lo = lev[l][s][2];
            uint8_t seq[24][3];
            for (int h = 0; h < 24; h++) {
                int seg = h / 4, k = h % 4;
                uint8_t step[5] = { lo, (uint8_t)(lo + (mi - lo) / 2), mi, (uint8_t)(mi + (hi - mi) / 2), hi };
                (void)step;
                uint8_t up = (uint8_t)(lo + (hi - lo) * k / 4), dn = (uint8_t)(hi - (hi - lo) * k / 4);
                uint8_t r = 0, g = 0, b = 0;
                switch (seg) {
                case 0: b = hi; r = up; g = lo; break;
                case 1: r = hi; b = dn; g = lo; break;
                case 2: r = hi; g = up; b = lo; break;
                case 3: g = hi; r = dn; b = lo; break;
                case 4: g = hi; b = up; r = lo; break;
                default: b = hi; g = dn; r = lo; break;
                }
                seq[h][0] = r;
                seq[h][1] = g;
                seq[h][2] = b;
            }
            for (int h = 0; h < 24 && idx < 248; h++) {
                memcpy(v->dac[idx], seq[h], 3);
                idx++;
            }
        }
    }
    while (idx < 256) {
        v->dac[idx][0] = v->dac[idx][1] = v->dac[idx][2] = 0;
        idx++;
    }
}

/* ---------------------------------------------------------------------------
 * Life
 * ------------------------------------------------------------------------ */

void xt_video_init(xt_t *m)
{
    m->v.card = m->cfg.video;
}

void xt_video_reset(xt_t *m)
{
    xt_video_t *v = &m->v;
    int card = v->card;
    memset(v, 0, sizeof *v);
    v->card = card;
    v->dac_mask = 0xFF;
    v->seq[2] = 0x0F;
    v->gc[8] = 0xFF;
    v->gc[7] = 0x0F;
    v->attr[0x12] = 0x0F;
    memcpy(v->attr, EGA_PAL, 16);
    dac_default(m, true);
    v->mode = -1;
    v->dirty = true;
}

/* ---------------------------------------------------------------------------
 * The planes
 * ------------------------------------------------------------------------ */

static inline uint32_t vram32(const xt_t *m, uint32_t off)
{
    const uint8_t *p = m->vram + (off & 0xFFFF) * 4;
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static inline void vram32_set(xt_t *m, uint32_t off, uint32_t val, uint8_t mask)
{
    uint8_t *p = m->vram + (off & 0xFFFF) * 4;
    if (mask & 1) p[0] = (uint8_t)val;
    if (mask & 2) p[1] = (uint8_t)(val >> 8);
    if (mask & 4) p[2] = (uint8_t)(val >> 16);
    if (mask & 8) p[3] = (uint8_t)(val >> 24);
}

static inline uint32_t expand(uint8_t bits)
{
    /* bit n -> byte n all ones */
    return ((bits & 1) ? 0xFFu : 0) | ((bits & 2) ? 0xFF00u : 0) | ((bits & 4) ? 0xFF0000u : 0) |
           ((bits & 8) ? 0xFF000000u : 0);
}

uint8_t xt_vga_rd(xt_t *m, uint32_t a)
{
    xt_video_t *v = &m->v;
    if (!ega_or_vga(m)) return 0xFF;
    uint32_t off = a & 0xFFFF;
    if (v->seq[4] & 8) {                        /* chain-4 */
        v->latch = vram32(m, off >> 2);
        return m->vram[off];
    }
    v->latch = vram32(m, off);
    if (v->gc[5] & 8) {                         /* read mode 1: compare the colours */
        uint8_t cc = v->gc[2] & 0x0F, dc = v->gc[7] & 0x0F;
        uint8_t r = 0xFF;
        for (int p = 0; p < 4; p++) {
            if (!(dc & (1 << p))) continue;
            uint8_t b = (uint8_t)(v->latch >> (8 * p));
            r &= (cc & (1 << p)) ? b : (uint8_t)~b;
        }
        return r;
    }
    return (uint8_t)(v->latch >> (8 * (v->gc[4] & 3)));
}

void xt_vga_wr(xt_t *m, uint32_t a, uint8_t val)
{
    xt_video_t *v = &m->v;
    if (!ega_or_vga(m)) return;
    uint32_t off = a & 0xFFFF;
    v->dirty = true;
    if (v->seq[4] & 8) {
        m->vram[off] = val;
        return;
    }
    uint8_t mask = v->seq[2] & 0x0F;
    uint8_t wm = v->gc[5] & 3;
    uint8_t rot = v->gc[3] & 7, fn = (v->gc[3] >> 3) & 3;
    uint8_t bm = v->gc[8];
    uint32_t data;
    if (wm == 1) {
        vram32_set(m, off, v->latch, mask);
        return;
    }
    if (rot) val = (uint8_t)((val >> rot) | (val << (8 - rot)));
    if (wm == 0) {
        uint32_t d = val * 0x01010101u;
        uint32_t sr = expand(v->gc[0] & 0x0F), en = expand(v->gc[1] & 0x0F);
        data = (d & ~en) | (sr & en);
    } else if (wm == 2) {
        data = expand(val & 0x0F);
    } else {
        bm &= val;
        data = expand(v->gc[0] & 0x0F);
    }
    switch (fn) {
    case 1: data &= v->latch; break;
    case 2: data |= v->latch; break;
    case 3: data ^= v->latch; break;
    default: break;
    }
    uint32_t b = bm * 0x01010101u;
    data = (data & b) | (v->latch & ~b);
    vram32_set(m, off, data, mask);
}

/* ---------------------------------------------------------------------------
 * Ports
 * ------------------------------------------------------------------------ */

static bool in_retrace(xt_t *m, bool *hblank)
{
    xt_video_t *v = &m->v;
    uint64_t now = xt_now(m);
    uint64_t pos = now >= v->frame_start ? (now - v->frame_start) % v->frame_ticks : 0;
    uint32_t line = (uint32_t)(pos / v->line_ticks);
    uint32_t in_line = (uint32_t)(pos % v->line_ticks);
    bool vr = line >= v->vis_lines;
    *hblank = vr || in_line > v->line_ticks * 4 / 5;
    return vr;
}

bool xt_video_vretrace(xt_t *m)
{
    bool hb;
    return in_retrace(m, &hb);
}

uint8_t xt_video_in(xt_t *m, uint16_t port)
{
    xt_video_t *v = &m->v;
    bool hb;
    switch (port) {
    case 0x3B4: case 0x3D4: return v->crtc_idx;
    case 0x3B5: case 0x3D5: return v->crtc[v->crtc_idx & 31];
    case 0x3BA:
        if (v->card != XT_VID_HGC) return 0xFF;
        {
            bool vr = in_retrace(m, &hb);
            /* bit 7 low during the vertical retrace: how a Hercules is found */
            return (uint8_t)((vr ? 0x00 : 0x80) | (hb ? 0x01 : 0x00) | 0x70);
        }
    case 0x3DA: {
        if (v->card == XT_VID_HGC) return 0xFF;
        bool vr = in_retrace(m, &hb);
        v->attr_flip = false;
        return (uint8_t)((vr ? 0x08 : 0) | (hb ? 0x01 : 0));
    }
    case 0x3D8: return v->cga_mode;
    case 0x3D9: return v->cga_color;
    default: break;
    }
    if (!ega_or_vga(m)) return 0xFF;
    bool vga = v->card == XT_VID_VGA;
    switch (port) {
    case 0x3C0: return v->attr_idx;
    case 0x3C1: return vga ? v->attr[v->attr_idx & 31] : 0xFF;
    case 0x3C2: return 0x10;
    case 0x3C4: return v->seq_idx;
    case 0x3C5: return v->seq[v->seq_idx & 7];
    case 0x3C6: return vga ? v->dac_mask : 0xFF;
    case 0x3C7: return vga ? (v->dac_state ? 0x00 : 0x03) : 0xFF;
    case 0x3C8: return vga ? v->dac_wr : 0xFF;
    case 0x3C9: {
        if (!vga) return 0xFF;
        uint8_t r = v->dac[v->dac_rd][v->dac_sub];
        if (++v->dac_sub == 3) {
            v->dac_sub = 0;
            v->dac_rd++;
        }
        return r;
    }
    case 0x3CA: return v->feature;
    case 0x3CC: return v->misc;
    case 0x3CE: return v->gc_idx;
    case 0x3CF: return v->gc[v->gc_idx & 15];
    default: return 0xFF;
    }
}

void xt_video_out(xt_t *m, uint16_t port, uint8_t val)
{
    xt_video_t *v = &m->v;
    switch (port) {
    case 0x3B4: case 0x3D4:
        v->crtc_idx = val;
        return;
    case 0x3B5: case 0x3D5:
        v->crtc[v->crtc_idx & 31] = val;
        v->dirty = true;
        return;
    case 0x3B8:
        if (v->card == XT_VID_HGC) {
            if (!(v->hgc_cfg & 1)) val &= (uint8_t)~0x02;
            if (!(v->hgc_cfg & 2)) val &= (uint8_t)~0x80;
            v->hgc_mode = val;
            v->dirty = true;
        }
        return;
    case 0x3BF:
        if (v->card == XT_VID_HGC) v->hgc_cfg = val;
        return;
    case 0x3D8:
        v->cga_mode = val;
        v->dirty = true;
        return;
    case 0x3D9:
        v->cga_color = val;
        v->dirty = true;
        return;
    default: break;
    }
    if (!ega_or_vga(m)) return;
    bool vga = v->card == XT_VID_VGA;
    v->dirty = true;
    switch (port) {
    case 0x3C0:
        if (!v->attr_flip) v->attr_idx = val;
        else v->attr[v->attr_idx & 31] = val;
        v->attr_flip = !v->attr_flip;
        return;
    case 0x3C2: v->misc = val; return;
    case 0x3C4: v->seq_idx = val; return;
    case 0x3C5:
        v->seq[v->seq_idx & 7] = val;
        if ((v->seq_idx & 7) == 4) xt_map(m);
        return;
    case 0x3C6: if (vga) v->dac_mask = val; return;
    case 0x3C7: if (vga) { v->dac_rd = val; v->dac_sub = 0; v->dac_state = 0; } return;
    case 0x3C8: if (vga) { v->dac_wr = val; v->dac_sub = 0; v->dac_state = 1; } return;
    case 0x3C9:
        if (!vga) return;
        v->dac[v->dac_wr][v->dac_sub] = val & 0x3F;
        if (++v->dac_sub == 3) {
            v->dac_sub = 0;
            v->dac_wr++;
        }
        return;
    case 0x3CA: case 0x3DA: v->feature = val; return;
    case 0x3CE: v->gc_idx = val; return;
    case 0x3CF:
        v->gc[v->gc_idx & 15] = val;
        if ((v->gc_idx & 15) == 5) xt_map(m);
        return;
    default: return;
    }
}

/* ---------------------------------------------------------------------------
 * Timing: the frame and its lines, for the card and the mode
 * ------------------------------------------------------------------------ */

void xt_video_frame_timing(xt_t *m)
{
    xt_video_t *v = &m->v;
    uint32_t lines, vis, hz100;
    if (v->card == XT_VID_HGC) {
        lines = 370; vis = 350; hz100 = 5000;
    } else if (v->card == XT_VID_CGA) {
        lines = 262; vis = 200; hz100 = 5992;
    } else if (v->card == XT_VID_EGA) {
        bool hi = v->kind == XT_VK_PLANAR ? v->gh > 200 : (v->kind == XT_VK_TEXT && v->mode != 0 && v->mode != 1);
        if (hi) { lines = 364; vis = 350; hz100 = 6000; }
        else { lines = 262; vis = 200; hz100 = 5992; }
    } else {
        if (v->kind == XT_VK_PLANAR && v->gh == 480) { lines = 525; vis = 480; hz100 = 5994; }
        else { lines = 449; vis = 400; hz100 = 7009; }
    }
    v->frame_ticks = (uint32_t)((uint64_t)XT_PIT_HZ * 100 / hz100);
    v->lines = lines;
    v->vis_lines = vis;
    v->line_ticks = v->frame_ticks / lines;
    if (!v->line_ticks) v->line_ticks = 1;
}

/* ---------------------------------------------------------------------------
 * Drawing
 * ------------------------------------------------------------------------ */

static void pal_cga(xt_t *m)
{
    for (int i = 0; i < 16; i++) m->pal[i] = CGA16[i];
}

static void pal_dac(xt_t *m)
{
    xt_video_t *v = &m->v;
    for (int i = 0; i < 256; i++) {
        int k = i & v->dac_mask;
        uint32_t r = v->dac[k][0], g = v->dac[k][1], b = v->dac[k][2];
        m->pal[i] = (r << 2 | r >> 4) << 16 | (g << 2 | g >> 4) << 8 | (b << 2 | b >> 4);
    }
}

static void pal_ega(xt_t *m)
{
    for (int i = 0; i < 64; i++) m->pal[i] = ega64(i);
}

/* a colour index of the 16, through the EGA/VGA attribute controller */
static inline uint8_t attr_map(const xt_video_t *v, int c, bool vga)
{
    uint8_t p = v->attr[c & 15];
    if (!vga) return p & 0x3F;
    uint8_t hi = (uint8_t)((v->attr[0x14] & 0x0C) << 4);
    if (v->attr[0x10] & 0x80) return (uint8_t)((p & 0x0F) | ((v->attr[0x14] & 0x03) << 4) | hi);
    return (uint8_t)((p & 0x3F) | hi);
}

static void draw_text(xt_t *m)
{
    xt_video_t *v = &m->v;
    bool mono = v->card == XT_VID_HGC;
    bool vga = v->card == XT_VID_VGA;
    int cols, rows, ch, cw;
    uint32_t base;
    uint16_t start = (uint16_t)(v->crtc[0x0C] << 8 | v->crtc[0x0D]);
    bool blink_on;
    if (v->card == XT_VID_CGA || mono) {
        cols = v->crtc[1];
        rows = v->crtc[6];
        ch = (v->crtc[9] & 0x1F) + 1;
        if (cols < 1 || cols > 90) cols = mono ? 80 : ((v->cga_mode & 1) ? 80 : 40);
        if (rows < 1 || rows > 100) rows = 25;
        base = mono ? 0xB0000 : 0xB8000;
        cw = mono ? 9 : 8;
        blink_on = mono ? (v->hgc_mode & 0x20) : (v->cga_mode & 0x20);
        if (!mono && !(v->cga_mode & 8)) {
            /* the video is off */
            m->fb_w = cols * 8;
            m->fb_h = rows * ch;
            memset(m->fb, 0, (size_t)m->fb_w * m->fb_h);
            pal_cga(m);
            return;
        }
    } else {
        cols = rd16(m, BDA(0x4A));
        rows = rd8(m, BDA(0x84)) + 1;
        ch = v->font_h;
        if (cols < 1 || cols > 132) cols = 80;
        if (rows < 1 || rows > 60) rows = 25;
        base = 0xB8000;
        cw = vga && cols == 80 && ch == 16 ? 9 : 8;
        blink_on = (v->attr[0x10] & 0x08) != 0;
    }
    if (ch < 1) ch = 8;
    if (ch > 16) ch = 16;
    if (cols * cw > XT_FB_W) cw = 8;
    if (rows * ch > XT_FB_H) rows = XT_FB_H / ch;
    int W = cols * cw, H = rows * ch;
    m->fb_w = W;
    m->fb_h = H;

    const uint8_t *font;
    int fstride;
    if (v->card == XT_VID_CGA) {
        font = xt_font8;
        fstride = 8;
    } else if (mono) {
        font = xt_font14;
        fstride = 14;
    } else {
        font = v->font;
        fstride = 16;
    }
    if (v->card == XT_VID_CGA || mono) pal_cga(m);
    else if (vga) pal_dac(m);
    else pal_ega(m);

    bool phase = (v->blink & 16) != 0;          /* the characters' blink */
    bool cur_phase = (v->blink & 8) != 0;       /* the cursor's */
    uint16_t cur = (uint16_t)(v->crtc[0x0E] << 8 | v->crtc[0x0F]);
    int cs = v->crtc[0x0A] & 0x1F, ce = v->crtc[0x0B] & 0x1F;
    bool cur_off = (v->crtc[0x0A] & 0x60) == 0x20;
    if (!mono && v->card == XT_VID_CGA ? false : false) cur_off = false;

    uint8_t map[16];
    for (int i = 0; i < 16; i++) map[i] = (v->card == XT_VID_CGA || mono) ? (uint8_t)i : attr_map(v, i, vga);

    for (int r = 0; r < rows; r++) {
        for (int c = 0; c < cols; c++) {
            uint16_t cell = (uint16_t)(start + r * cols + c);
            uint32_t a = base + ((uint32_t)cell * 2 & (mono ? 0xFFF : 0x3FFF));
            if (v->card == XT_VID_EGA || vga) a = base + ((uint32_t)cell * 2 & 0x7FFF);
            uint8_t chr = m->mem[a], at = m->mem[a + 1];
            uint8_t fg, bg;
            bool under = false;
            if (mono) {
                if ((at & 0x77) == 0) fg = bg = 0;
                else if ((at & 0x77) == 0x70) {
                    fg = 0;
                    bg = 7;
                } else {
                    fg = (at & 0x08) ? 15 : 7;
                    bg = 0;
                    under = (at & 0x07) == 1;
                }
                if (blink_on && (at & 0x80) && phase) fg = bg;
                if (!blink_on && (at & 0x80) && bg) bg = 15;
            } else {
                fg = map[at & 15];
                int bgi = (at >> 4) & (blink_on ? 7 : 15);
                bg = map[bgi];
                if (blink_on && (at & 0x80) && phase) fg = bg;
            }
            const uint8_t *g = font + chr * fstride;
            bool is_cur = !cur_off && cell == cur && cur_phase;
            for (int y = 0; y < ch; y++) {
                uint8_t bits = y < fstride ? g[y] : 0;
                if (under && y == ch - 1) bits = 0xFF;
                if (is_cur) {
                    int s = cs, e = ce;
                    if (!mono && v->card != XT_VID_CGA && e < 8 && ch > 8) {
                        /* the cursor in the CGA's lines, scaled as the BIOS does */
                        s = s * ch / 8;
                        e = (e + 1) * ch / 8 - 1;
                    }
                    if (y >= s && y <= e) bits = 0xFF;
                }
                uint8_t *d = m->fb + (size_t)(r * ch + y) * W + c * cw;
                for (int x = 0; x < 8; x++) d[x] = (bits & (0x80 >> x)) ? fg : bg;
                if (cw == 9) d[8] = (chr >= 0xC0 && chr <= 0xDF && (bits & 1)) ? fg : bg;
            }
        }
    }
}

static void cga_palette(xt_t *m, uint8_t out[4])
{
    xt_video_t *v = &m->v;
    uint8_t cs = v->cga_color;
    out[0] = cs & 15;
    bool hi = cs & 0x10;
    bool pal1 = cs & 0x20;
    if (v->cga_mode & 4) {
        /* black and white: the third palette, cyan red white */
        out[1] = 3; out[2] = 4; out[3] = 7;
    } else if (pal1) {
        out[1] = 3; out[2] = 5; out[3] = 7;
    } else {
        out[1] = 2; out[2] = 4; out[3] = 6;
    }
    if (hi)
        for (int i = 1; i < 4; i++) out[i] |= 8;
}

static void draw_cga(xt_t *m, bool hires)
{
    xt_video_t *v = &m->v;
    pal_cga(m);
    int W = hires ? 640 : 320, H = 200;
    m->fb_w = W;
    m->fb_h = H;
    uint16_t start = (uint16_t)((v->crtc[0x0C] << 8 | v->crtc[0x0D]) * 2);
    if (v->card != XT_VID_CGA) start = 0;
    uint8_t p4[4];
    cga_palette(m, p4);
    uint8_t fg = v->cga_color & 15;
    if (v->card != XT_VID_CGA && hires) fg = 15;
    for (int y = 0; y < H; y++) {
        const uint8_t *s = m->mem + 0xB8000 + (y & 1) * 0x2000;
        uint16_t o = (uint16_t)(start + (y >> 1) * 80);
        uint8_t *d = m->fb + (size_t)y * W;
        for (int x = 0; x < 80; x++) {
            uint8_t b = s[(o + x) & 0x1FFF];
            if (hires) {
                for (int k = 0; k < 8; k++) d[x * 8 + k] = (b & (0x80 >> k)) ? fg : 0;
            } else {
                d[x * 4 + 0] = p4[b >> 6];
                d[x * 4 + 1] = p4[(b >> 4) & 3];
                d[x * 4 + 2] = p4[(b >> 2) & 3];
                d[x * 4 + 3] = p4[b & 3];
            }
        }
    }
}

static void draw_hgc(xt_t *m)
{
    xt_video_t *v = &m->v;
    pal_cga(m);
    int W = 720, H = 348;
    m->fb_w = W;
    m->fb_h = H;
    uint32_t base = (v->hgc_mode & 0x80) ? 0xB8000 : 0xB0000;
    for (int y = 0; y < H; y++) {
        const uint8_t *s = m->mem + base + 0x2000 * (y & 3) + 90 * (y >> 2);
        uint8_t *d = m->fb + (size_t)y * W;
        for (int x = 0; x < 90; x++) {
            uint8_t b = s[x];
            for (int k = 0; k < 8; k++) d[x * 8 + k] = (b & (0x80 >> k)) ? 7 : 0;
        }
    }
}

static void draw_planar(xt_t *m)
{
    xt_video_t *v = &m->v;
    bool vga = v->card == XT_VID_VGA;
    int W = v->gw, H = v->gh;
    if (W <= 0 || W > XT_FB_W) W = 640;
    if (H <= 0 || H > XT_FB_H) H = 350;
    m->fb_w = W;
    m->fb_h = H;
    bool ega200 = !vga && H == 200;
    if (vga) pal_dac(m);
    else if (ega200) pal_cga(m);
    else pal_ega(m);
    uint8_t map[16];
    for (int i = 0; i < 16; i++) {
        uint8_t a = attr_map(v, i, vga);
        if (ega200) a = (uint8_t)((a & 7) | ((a & 0x10) ? 8 : 0));
        map[i] = a;
    }
    uint8_t pen = v->attr[0x12] & 0x0F;
    uint32_t start = (uint32_t)(v->crtc[0x0C] << 8 | v->crtc[0x0D]);
    uint32_t pitch = (uint32_t)v->crtc[0x13] * 2;
    if (!pitch) pitch = (uint32_t)W / 8;
    int pan = v->attr[0x13] & 7;
    int lc = v->crtc[0x18] | ((v->crtc[7] & 0x10) << 4) | ((v->crtc[9] & 0x40) << 3);
    if (vga && H <= 240) lc /= 2;
    uint32_t addr = start;
    for (int y = 0; y < H; y++) {
        if (y == lc + 1 && lc + 1 < H) {
            addr = 0;
            if (v->attr[0x10] & 0x20) pan = 0;
        }
        uint8_t *d = m->fb + (size_t)y * W;
        uint32_t o = addr;
        int sh = pan;
        int x = 0;
        while (x < W) {
            uint32_t q = vram32(m, o);
            uint8_t p0 = (uint8_t)q, p1 = (uint8_t)(q >> 8), p2 = (uint8_t)(q >> 16), p3 = (uint8_t)(q >> 24);
            for (int b = 7 - sh; b >= 0 && x < W; b--, x++) {
                int c = ((p0 >> b) & 1) | (((p1 >> b) & 1) << 1) | (((p2 >> b) & 1) << 2) | (((p3 >> b) & 1) << 3);
                d[x] = map[c & pen];
            }
            sh = 0;
            o++;
        }
        addr += pitch;
    }
}

static void draw_256(xt_t *m)
{
    xt_video_t *v = &m->v;
    pal_dac(m);
    int W = 320, H = 200;
    m->fb_w = W;
    m->fb_h = H;
    uint32_t start = (uint32_t)(v->crtc[0x0C] << 8 | v->crtc[0x0D]);
    uint32_t pitch = (uint32_t)v->crtc[0x13] * 8;
    if (!pitch) pitch = 320;
    bool chain4 = (v->seq[4] & 8) != 0;
    uint32_t base = start * 4;
    if (chain4) base = start * 4;
    int pan = (v->attr[0x13] & 7) >> 1;
    for (int y = 0; y < H; y++) {
        uint32_t a = (base + (uint32_t)y * pitch + (uint32_t)pan) & 0x3FFFF;
        uint8_t *d = m->fb + (size_t)y * W;
        if (a + (uint32_t)W <= 0x40000) memcpy(d, m->vram + a, (size_t)W);
        else
            for (int x = 0; x < W; x++) d[x] = m->vram[(a + (uint32_t)x) & 0x3FFFF];
    }
}

bool xt_video_render(xt_t *m)
{
    xt_video_t *v = &m->v;
    bool text = v->card == XT_VID_HGC ? !(v->hgc_mode & 2)
                : v->card == XT_VID_CGA ? !(v->cga_mode & 2)
                                         : v->kind == XT_VK_TEXT;
    uint8_t blink = (uint8_t)(text ? (v->blink & 24) : 0);
    if (!v->dirty && blink == v->last_blink) return false;
    v->dirty = false;
    v->last_blink = blink;
    m->mono = v->card == XT_VID_HGC;
    if (v->card == XT_VID_HGC) {
        if (v->hgc_mode & 2) draw_hgc(m);
        else draw_text(m);
    } else if (v->card == XT_VID_CGA) {
        if (v->cga_mode & 2) draw_cga(m, (v->cga_mode & 0x10) != 0);
        else draw_text(m);
    } else {
        switch (v->kind) {
        case XT_VK_CGA4: draw_cga(m, false); break;
        case XT_VK_CGA2: draw_cga(m, true); break;
        case XT_VK_PLANAR: draw_planar(m); break;
        case XT_VK_VGA256:
            if (v->seq[4] & 8) draw_256(m);
            else draw_256(m);
            break;
        default: draw_text(m); break;
        }
    }
    m->frame_seq++;
    return true;
}

/* ---------------------------------------------------------------------------
 * The video BIOS
 * ------------------------------------------------------------------------ */

typedef struct {
    uint8_t  mode, kind, cols, rows;
    uint16_t gw, gh, page;
    uint8_t  cga;                   /* 3D8's value */
} vmode_t;

static const vmode_t MODES[] = {
    { 0x00, XT_VK_TEXT, 40, 25, 0, 0, 0x0800, 0x2C },
    { 0x01, XT_VK_TEXT, 40, 25, 0, 0, 0x0800, 0x28 },
    { 0x02, XT_VK_TEXT, 80, 25, 0, 0, 0x1000, 0x2D },
    { 0x03, XT_VK_TEXT, 80, 25, 0, 0, 0x1000, 0x29 },
    { 0x04, XT_VK_CGA4, 40, 25, 320, 200, 0x4000, 0x2A },
    { 0x05, XT_VK_CGA4, 40, 25, 320, 200, 0x4000, 0x2E },
    { 0x06, XT_VK_CGA2, 80, 25, 640, 200, 0x4000, 0x1E },
    { 0x07, XT_VK_TEXT, 80, 25, 0, 0, 0x1000, 0x29 },
    { 0x0D, XT_VK_PLANAR, 40, 25, 320, 200, 0x2000, 0 },
    { 0x0E, XT_VK_PLANAR, 80, 25, 640, 200, 0x4000, 0 },
    { 0x0F, XT_VK_PLANAR, 80, 25, 640, 350, 0x8000, 0 },
    { 0x10, XT_VK_PLANAR, 80, 25, 640, 350, 0x8000, 0 },
    { 0x11, XT_VK_PLANAR, 80, 30, 640, 480, 0xA000, 0 },
    { 0x12, XT_VK_PLANAR, 80, 30, 640, 480, 0xA000, 0 },
    { 0x13, XT_VK_VGA256, 40, 25, 320, 200, 0x0000, 0 },
};

static const vmode_t *find_mode(xt_t *m, int mode)
{
    int card = m->v.card;
    for (unsigned i = 0; i < sizeof MODES / sizeof MODES[0]; i++) {
        const vmode_t *d = &MODES[i];
        if (d->mode != mode) continue;
        if (card == XT_VID_HGC) return mode == 7 ? d : NULL;
        if (mode == 7) return NULL;
        if (card == XT_VID_CGA && mode > 6) return NULL;
        if (card == XT_VID_EGA && mode > 0x10) return NULL;
        return d;
    }
    return NULL;
}

static int char_h(xt_t *m, const vmode_t *d)
{
    switch (m->v.card) {
    case XT_VID_CGA: return 8;
    case XT_VID_HGC: return 14;
    case XT_VID_EGA: return d->kind == XT_VK_TEXT ? 14 : (d->gh == 350 ? 14 : 8);
    default: return d->kind == XT_VK_TEXT ? 16 : (d->gh == 480 ? 16 : d->gh == 350 ? 14 : 8);
    }
}

static void load_font(xt_t *m, int h)
{
    xt_video_t *v = &m->v;
    memset(v->font, 0, sizeof v->font);
    const uint8_t *src = h >= 16 ? xt_font16 : h >= 14 ? xt_font14 : xt_font8;
    int sh = h >= 16 ? 16 : h >= 14 ? 14 : 8;
    for (int c = 0; c < 256; c++) memcpy(v->font + c * 16, src + c * sh, (size_t)sh);
    v->font_h = sh;
    v->font_user = false;
}

void xt_video_set_mode(xt_t *m, int mode, bool clear)
{
    xt_video_t *v = &m->v;
    const vmode_t *d = find_mode(m, mode);
    if (!d) return;
    v->mode = mode;
    v->kind = d->kind;
    v->gw = d->gw;
    v->gh = d->gh;
    int ch = char_h(m, d);
    int rows = d->rows;
    if (d->kind != XT_VK_TEXT && d->gh) rows = d->gh / ch;

    /* the BIOS's data */
    wr8(m, BDA(0x49), (uint8_t)mode);
    wr16(m, BDA(0x4A), d->cols);
    wr16(m, BDA(0x4C), d->page ? d->page : 0xFA00);
    wr16(m, BDA(0x4E), 0);
    for (int i = 0; i < 8; i++) wr16(m, BDA(0x50) + (uint32_t)i * 2, 0);
    wr16(m, BDA(0x60), 0x0607);
    wr8(m, BDA(0x62), 0);
    wr16(m, BDA(0x63), mode == 7 ? 0x3B4 : 0x3D4);
    wr8(m, BDA(0x65), d->cga);
    wr8(m, BDA(0x66), mode == 6 ? 0x3F : 0x30);
    wr8(m, BDA(0x84), (uint8_t)(rows - 1));
    wr16(m, BDA(0x85), (uint16_t)ch);
    if (ega_or_vga(m)) {
        wr8(m, BDA(0x87), 0x60);
        wr8(m, BDA(0x88), 0x09);
        wr8(m, BDA(0x89), v->card == XT_VID_VGA ? 0x51 : 0x00);
        wr8(m, BDA(0x8A), 0x0B);
    }
    uint16_t eq = rd16(m, BDA(0x10)) & (uint16_t)~0x30;
    if (v->card == XT_VID_HGC) eq |= 0x30;
    else if (v->card == XT_VID_CGA) eq |= 0x20;
    wr16(m, BDA(0x10), eq);

    /* the CRTC as the 6845 tables have it, the parts drawing reads */
    memset(v->crtc, 0, sizeof v->crtc);
    v->crtc[1] = d->cols;
    if (d->kind == XT_VK_TEXT) {
        v->crtc[6] = 25;
        v->crtc[9] = (uint8_t)(mode == 7 ? 13 : 7);
    } else {
        v->crtc[6] = 100;
        v->crtc[9] = 1;
    }
    v->crtc[0x0A] = mode == 7 ? 0x0B : 0x06;
    v->crtc[0x0B] = mode == 7 ? 0x0C : 0x07;
    v->cga_mode = d->cga;
    v->cga_color = mode == 6 ? 0x3F : 0x30;
    if (v->card == XT_VID_HGC) {
        v->hgc_mode = 0x28;
        v->hgc_cfg = 0;
    }
    if (ega_or_vga(m)) {
        v->crtc[0x13] = (uint8_t)(d->kind == XT_VK_PLANAR ? d->gw / 16 : d->kind == XT_VK_VGA256 ? 40 : d->cols / 2);
        v->crtc[0x14] = d->kind == XT_VK_VGA256 ? 0x40 : 0x00;
        v->crtc[0x17] = d->kind == XT_VK_VGA256 ? 0xA3 : 0xE3;
        v->crtc[0x18] = 0xFF;
        v->crtc[0x07] = 0x10;
        v->crtc[0x09] = (uint8_t)(0x40 | (ch - 1));
        memset(v->seq, 0, sizeof v->seq);
        v->seq[1] = 0x01;
        v->seq[2] = 0x0F;
        v->seq[4] = d->kind == XT_VK_VGA256 ? 0x0E : d->kind == XT_VK_PLANAR ? 0x06 : 0x02;
        memset(v->gc, 0, sizeof v->gc);
        v->gc[5] = d->kind == XT_VK_VGA256 ? 0x40 : d->kind == XT_VK_CGA4 ? 0x30 : 0x00;
        v->gc[6] = d->kind == XT_VK_TEXT ? 0x0E : (d->kind == XT_VK_CGA4 || d->kind == XT_VK_CGA2) ? 0x0D : 0x05;
        v->gc[7] = 0x0F;
        v->gc[8] = 0xFF;
        memset(v->attr, 0, sizeof v->attr);
        bool ega200 = v->card == XT_VID_EGA && d->kind == XT_VK_PLANAR && d->gh == 200;
        memcpy(v->attr, ega200 ? EGA_PAL200 : EGA_PAL, 16);
        v->attr[0x10] = d->kind == XT_VK_TEXT ? 0x08 : d->kind == XT_VK_VGA256 ? 0x41 : 0x01;
        v->attr[0x12] = 0x0F;
        v->attr[0x13] = (d->kind == XT_VK_TEXT && v->card == XT_VID_VGA) ? 0x08 : 0;
        v->attr_flip = false;
        if (v->card == XT_VID_VGA) {
            dac_default(m, d->kind == XT_VK_VGA256);
            v->dac_mask = 0xFF;
        }
    }
    load_font(m, ch);

    if (clear) {
        if (d->kind == XT_VK_TEXT) {
            uint32_t base = mode == 7 ? 0xB0000 : 0xB8000;
            for (uint32_t i = 0; i < 0x8000; i += 2) {
                m->mem[base + i] = 0x20;
                m->mem[base + i + 1] = 0x07;
            }
        } else if (d->kind == XT_VK_CGA4 || d->kind == XT_VK_CGA2) {
            memset(m->mem + 0xB8000, 0, 0x8000);
        } else {
            memset(m->vram, 0, 256 * 1024);
        }
    }
    xt_map(m);
    v->dirty = true;
}

/* ---- the pixels of the graphics modes ---- */

static void put_px(xt_t *m, int x, int y, uint8_t c)
{
    xt_video_t *v = &m->v;
    bool x_or = c & 0x80;
    switch (v->kind) {
    case XT_VK_CGA4: case XT_VK_CGA2: {
        if (x < 0 || y < 0 || y >= 200) return;
        bool hi = v->kind == XT_VK_CGA2;
        if (x >= (hi ? 640 : 320)) return;
        uint32_t a = 0xB8000 + (uint32_t)(y & 1) * 0x2000 + (uint32_t)(y >> 1) * 80 + (uint32_t)(hi ? x >> 3 : x >> 2);
        int sh = hi ? 7 - (x & 7) : (3 - (x & 3)) * 2;
        uint8_t mk = (uint8_t)((hi ? 1 : 3) << sh);
        uint8_t val = (uint8_t)(((c & (hi ? 1 : 3))) << sh);
        uint8_t b = m->mem[a];
        m->mem[a] = x_or ? (uint8_t)(b ^ val) : (uint8_t)((b & ~mk) | val);
        break;
    }
    case XT_VK_PLANAR: {
        if (x < 0 || y < 0 || x >= v->gw || y >= v->gh) return;
        uint32_t off = (uint32_t)y * (v->gw / 8) + (uint32_t)(x >> 3);
        uint8_t bit = (uint8_t)(0x80 >> (x & 7));
        uint8_t *p = m->vram + off * 4;
        for (int k = 0; k < 4; k++) {
            bool on = (c >> k) & 1;
            if (x_or) {
                if (on) p[k] ^= bit;
            } else {
                p[k] = on ? (uint8_t)(p[k] | bit) : (uint8_t)(p[k] & ~bit);
            }
        }
        break;
    }
    case XT_VK_VGA256:
        if (x < 0 || y < 0 || x >= 320 || y >= 200) return;
        m->vram[y * 320 + x] = c;
        break;
    default: return;
    }
    v->dirty = true;
}

static uint8_t get_px(xt_t *m, int x, int y)
{
    xt_video_t *v = &m->v;
    switch (v->kind) {
    case XT_VK_CGA4: case XT_VK_CGA2: {
        if (x < 0 || y < 0 || y >= 200) return 0;
        bool hi = v->kind == XT_VK_CGA2;
        uint32_t a = 0xB8000 + (uint32_t)(y & 1) * 0x2000 + (uint32_t)(y >> 1) * 80 + (uint32_t)(hi ? x >> 3 : x >> 2);
        int sh = hi ? 7 - (x & 7) : (3 - (x & 3)) * 2;
        return (uint8_t)((m->mem[a] >> sh) & (hi ? 1 : 3));
    }
    case XT_VK_PLANAR: {
        if (x < 0 || y < 0 || x >= v->gw || y >= v->gh) return 0;
        uint32_t off = (uint32_t)y * (v->gw / 8) + (uint32_t)(x >> 3);
        uint8_t bit = (uint8_t)(0x80 >> (x & 7));
        uint8_t c = 0;
        for (int k = 0; k < 4; k++)
            if (m->vram[off * 4 + k] & bit) c |= (uint8_t)(1 << k);
        return c;
    }
    case XT_VK_VGA256:
        if (x < 0 || y < 0 || x >= 320 || y >= 200) return 0;
        return m->vram[y * 320 + x];
    default: return 0;
    }
}

static bool is_text(xt_t *m)
{
    xt_video_t *v = &m->v;
    if (v->card == XT_VID_HGC) return !(v->hgc_mode & 2);
    return v->kind == XT_VK_TEXT;
}

static int cols_now(xt_t *m)
{
    int c = rd16(m, BDA(0x4A));
    return c ? c : 80;
}

static int rows_now(xt_t *m)
{
    if (m->v.card == XT_VID_CGA || m->v.card == XT_VID_HGC) return 25;
    return rd8(m, BDA(0x84)) + 1;
}

static uint32_t text_addr(xt_t *m, int page, int r, int c)
{
    uint32_t base = m->v.mode == 7 ? 0xB0000 : 0xB8000;
    return base + (uint32_t)page * rd16(m, BDA(0x4C)) + (uint32_t)(r * cols_now(m) + c) * 2;
}

static int gfx_char_h(xt_t *m)
{
    int h = rd8(m, BDA(0x85));
    return h == 14 || h == 16 ? h : 8;
}

static void gfx_char(xt_t *m, int r, int c, uint8_t chr, uint8_t color, bool opaque)
{
    int h = gfx_char_h(m);
    const uint8_t *g = h == 16 ? xt_font16 + chr * 16 : h == 14 ? xt_font14 + chr * 14 : NULL;
    uint8_t g8[8];
    if (!g) {
        /* the 8x8 font: the user's upper half through INT 1Fh */
        if (chr >= 128) {
            uint32_t p = XT_SEGOFF(rd16(m, 0x1F * 4 + 2), rd16(m, 0x1F * 4)) + (uint32_t)(chr - 128) * 8;
            for (int i = 0; i < 8; i++) g8[i] = rd8(m, p + (uint32_t)i);
        } else {
            memcpy(g8, xt_font8 + chr * 8, 8);
        }
        g = g8;
    }
    bool x_or = color & 0x80;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < 8; x++) {
            bool on = g[y] & (0x80 >> x);
            int px = c * 8 + x, py = r * h + y;
            if (on) put_px(m, px, py, color);
            else if (opaque && !x_or) put_px(m, px, py, 0);
        }
    }
}

static void scroll(xt_t *m, bool up, int n, uint8_t attr, int r0, int c0, int r1, int c1, int page)
{
    int rows = rows_now(m), cols = cols_now(m);
    if (r1 >= rows) r1 = rows - 1;
    if (c1 >= cols) c1 = cols - 1;
    if (r0 > r1 || c0 > c1) return;
    int h = r1 - r0 + 1;
    if (n == 0 || n > h) n = h;
    if (is_text(m)) {
        for (int i = 0; i < h; i++) {
            int dst = up ? r0 + i : r1 - i;
            int src = up ? dst + n : dst - n;
            bool blank = up ? src > r1 : src < r0;
            for (int c = c0; c <= c1; c++) {
                uint32_t d = text_addr(m, page, dst, c);
                if (blank) {
                    m->mem[d] = 0x20;
                    m->mem[d + 1] = attr;
                } else {
                    uint32_t s = text_addr(m, page, src, c);
                    m->mem[d] = m->mem[s];
                    m->mem[d + 1] = m->mem[s + 1];
                }
            }
        }
    } else {
        int ch = gfx_char_h(m);
        for (int i = 0; i < h * ch; i++) {
            int dst = up ? r0 * ch + i : (r1 + 1) * ch - 1 - i;
            int src = up ? dst + n * ch : dst - n * ch;
            bool blank = up ? src >= (r1 + 1) * ch : src < r0 * ch;
            for (int x = c0 * 8; x < (c1 + 1) * 8; x++) put_px(m, x, dst, blank ? attr : get_px(m, x, src));
        }
    }
    m->v.dirty = true;
}

static void set_cursor_crtc(xt_t *m)
{
    int page = rd8(m, BDA(0x62));
    uint16_t pos = rd16(m, BDA(0x50) + (uint32_t)page * 2);
    uint16_t off = (uint16_t)((rd16(m, BDA(0x4E)) / 2) + (pos >> 8) * cols_now(m) + (pos & 0xFF));
    m->v.crtc[0x0E] = (uint8_t)(off >> 8);
    m->v.crtc[0x0F] = (uint8_t)off;
    m->v.dirty = true;
}

static void teletype(xt_t *m, uint8_t chr, uint8_t color, int page)
{
    uint16_t pos = rd16(m, BDA(0x50) + (uint32_t)page * 2);
    int r = pos >> 8, c = pos & 0xFF;
    int cols = cols_now(m), rows = rows_now(m);
    switch (chr) {
    case 7: return;
    case 8: if (c > 0) c--; break;
    case 10: r++; break;
    case 13: c = 0; break;
    default:
        if (is_text(m)) {
            uint32_t a = text_addr(m, page, r, c);
            m->mem[a] = chr;
        } else {
            gfx_char(m, r, c, chr, color, true);
        }
        m->v.dirty = true;
        if (++c >= cols) {
            c = 0;
            r++;
        }
        break;
    }
    if (r >= rows) {
        uint8_t attr = 0;
        if (is_text(m)) attr = m->mem[text_addr(m, page, rows - 1, 0) + 1];
        scroll(m, true, 1, attr, 0, 0, rows - 1, cols - 1, page);
        r = rows - 1;
    }
    wr16(m, BDA(0x50) + (uint32_t)page * 2, (uint16_t)(r << 8 | c));
    if (page == rd8(m, BDA(0x62))) set_cursor_crtc(m);
}

static void palette_fn(xt_t *m)
{
    xt_video_t *v = &m->v;
    bool vga = v->card == XT_VID_VGA;
    if (!ega_or_vga(m)) return;
    v->dirty = true;
    switch (AL) {
    case 0x00: if (BL < 16) v->attr[BL] = BH; break;
    case 0x01: v->attr[0x11] = BH; break;
    case 0x02: {
        uint32_t p = XT_SEGOFF(m->s[XS_ES], DX);
        for (int i = 0; i < 16; i++) v->attr[i] = rd8(m, p + (uint32_t)i);
        v->attr[0x11] = rd8(m, p + 16);
        break;
    }
    case 0x03:
        if (BL) v->attr[0x10] |= 0x08;
        else v->attr[0x10] &= (uint8_t)~0x08;
        break;
    case 0x07: if (vga && BL < 32) BH = v->attr[BL]; break;
    case 0x08: if (vga) BH = v->attr[0x11]; break;
    case 0x09: {
        if (!vga) break;
        uint32_t p = XT_SEGOFF(m->s[XS_ES], DX);
        for (int i = 0; i < 16; i++) wr8(m, p + (uint32_t)i, v->attr[i]);
        wr8(m, p + 16, v->attr[0x11]);
        break;
    }
    case 0x10:
        if (!vga) break;
        v->dac[BX & 255][0] = DH & 0x3F;
        v->dac[BX & 255][1] = CH & 0x3F;
        v->dac[BX & 255][2] = CL & 0x3F;
        break;
    case 0x12: {
        if (!vga) break;
        uint32_t p = XT_SEGOFF(m->s[XS_ES], DX);
        for (int i = 0; i < CX && BX + i < 256; i++)
            for (int k = 0; k < 3; k++) v->dac[BX + i][k] = rd8(m, p + (uint32_t)(i * 3 + k)) & 0x3F;
        break;
    }
    case 0x13:
        if (!vga) break;
        if (BL == 0) v->attr[0x10] = (uint8_t)((v->attr[0x10] & 0x7F) | (BH ? 0x80 : 0));
        else v->attr[0x14] = BH;
        break;
    case 0x15:
        if (!vga) break;
        DH = v->dac[BL][0];
        CH = v->dac[BL][1];
        CL = v->dac[BL][2];
        break;
    case 0x17: {
        if (!vga) break;
        uint32_t p = XT_SEGOFF(m->s[XS_ES], DX);
        for (int i = 0; i < CX && BX + i < 256; i++)
            for (int k = 0; k < 3; k++) wr8(m, p + (uint32_t)(i * 3 + k), v->dac[BX + i][k]);
        break;
    }
    case 0x18: if (vga) v->dac_mask = BL; break;
    case 0x19: if (vga) BL = v->dac_mask; break;
    case 0x1A:
        if (!vga) break;
        BL = (v->attr[0x10] >> 7) & 1;
        BH = v->attr[0x14] & 0x0F;
        break;
    case 0x1B:
        if (!vga) break;
        for (int i = 0; i < CX && BX + i < 256; i++) {
            uint8_t *c = v->dac[BX + i];
            uint8_t g = (uint8_t)((c[0] * 77 + c[1] * 151 + c[2] * 28) >> 8);
            c[0] = c[1] = c[2] = g;
        }
        break;
    default: break;
    }
}

static void font_fn(xt_t *m)
{
    xt_video_t *v = &m->v;
    uint8_t fn = AL;
    if (fn == 0x30) {
        uint32_t seg = 0xF000, off = XT_ROM_FONT8;
        switch (BH) {
        case 0: seg = rd16(m, 0x1F * 4 + 2); off = rd16(m, 0x1F * 4); break;
        case 1: seg = rd16(m, 0x43 * 4 + 2); off = rd16(m, 0x43 * 4); break;
        case 2: case 5: off = XT_ROM_FONT14; break;
        case 3: off = XT_ROM_FONT8; break;
        case 4: off = XT_ROM_FONT8HI; break;
        case 6: case 7: off = XT_ROM_FONT16; break;
        default: break;
        }
        xt_cpu_setseg(m, XS_ES, (uint16_t)seg);
        BP = (uint16_t)off;
        CX = rd16(m, BDA(0x85));
        DL = rd8(m, BDA(0x84));
        return;
    }
    if (!ega_or_vga(m) || !is_text(m)) {
        if (fn >= 0x20 && fn <= 0x24) {
            int h = fn == 0x22 ? 14 : fn == 0x24 ? 16 : 8;
            wr16(m, 0x43 * 4, (uint16_t)(h == 14 ? XT_ROM_FONT14 : h == 16 ? XT_ROM_FONT16 : XT_ROM_FONT8));
            wr16(m, 0x43 * 4 + 2, 0xF000);
            if (fn == 0x21) {
                wr16(m, 0x43 * 4, BP);
                wr16(m, 0x43 * 4 + 2, m->s[XS_ES]);
            }
        }
        return;
    }
    int lines = v->card == XT_VID_VGA ? 400 : 350;
    switch (fn & 0x0F) {
    case 0x00: {
        int h = BH ? BH : 16;
        if (h > 16) h = 16;
        uint32_t p = XT_SEGOFF(m->s[XS_ES], BP);
        for (int i = 0; i < CX && DX + i < 256; i++)
            for (int y = 0; y < h; y++) v->font[(DX + i) * 16 + y] = rd8(m, p + (uint32_t)(i * h + y));
        v->font_user = true;
        if (fn & 0x10) {
            v->font_h = h;
            wr16(m, BDA(0x85), (uint16_t)h);
            wr8(m, BDA(0x84), (uint8_t)(lines / h - 1));
        }
        break;
    }
    case 0x01: case 0x02: case 0x04: {
        int h = (fn & 0x0F) == 1 ? 14 : (fn & 0x0F) == 2 ? 8 : 16;
        load_font(m, h);
        wr16(m, BDA(0x85), (uint16_t)h);
        wr8(m, BDA(0x84), (uint8_t)(lines / h - 1));
        break;
    }
    default: break;
    }
    v->dirty = true;
}

void xt_video_int10(xt_t *m)
{
    xt_video_t *v = &m->v;
    int page = BH & 7;
    switch (AH) {
    case 0x00:
        xt_video_set_mode(m, AL & 0x7F, !(AL & 0x80));
        if (v->card == XT_VID_VGA && v->mode >= 0) AL = v->mode > 7 && v->mode != 0x13 ? 0x20 : 0x30;
        break;
    case 0x01:
        wr16(m, BDA(0x60), CX);
        v->crtc[0x0A] = CH;
        v->crtc[0x0B] = CL;
        v->dirty = true;
        break;
    case 0x02:
        wr16(m, BDA(0x50) + (uint32_t)page * 2, DX);
        if (page == rd8(m, BDA(0x62))) set_cursor_crtc(m);
        break;
    case 0x03:
        DX = rd16(m, BDA(0x50) + (uint32_t)page * 2);
        CX = rd16(m, BDA(0x60));
        break;
    case 0x04:
        AH = 0;
        break;
    case 0x05: {
        wr8(m, BDA(0x62), AL & 7);
        uint16_t start = (uint16_t)((AL & 7) * rd16(m, BDA(0x4C)));
        wr16(m, BDA(0x4E), start);
        uint16_t s = is_text(m) ? (uint16_t)(start / 2) : start;
        v->crtc[0x0C] = (uint8_t)(s >> 8);
        v->crtc[0x0D] = (uint8_t)s;
        set_cursor_crtc(m);
        break;
    }
    case 0x06: case 0x07:
        scroll(m, AH == 0x06, AL, BH, CH, CL, DH, DL, rd8(m, BDA(0x62)));
        break;
    case 0x08:
        if (is_text(m)) {
            uint16_t pos = rd16(m, BDA(0x50) + (uint32_t)page * 2);
            uint32_t a = text_addr(m, page, pos >> 8, pos & 0xFF);
            AL = m->mem[a];
            AH = m->mem[a + 1];
        } else {
            AX = 0;
        }
        break;
    case 0x09: case 0x0A: {
        uint16_t pos = rd16(m, BDA(0x50) + (uint32_t)page * 2);
        int r = pos >> 8, c = pos & 0xFF, cols = cols_now(m);
        for (int i = 0; i < CX; i++) {
            if (is_text(m)) {
                uint32_t a = text_addr(m, page, r, c);
                m->mem[a] = AL;
                if (AH == 0x09) m->mem[a + 1] = BL;
            } else {
                gfx_char(m, r, c, AL, BL, true);
            }
            if (++c >= cols) {
                c = 0;
                if (++r >= rows_now(m)) break;
            }
        }
        v->dirty = true;
        break;
    }
    case 0x0B:
        if (BH == 0) {
            v->cga_color = (uint8_t)((v->cga_color & 0xE0) | (BL & 0x1F));
            if (ega_or_vga(m) && !is_text(m)) {
                v->attr[0x11] = BL & 0x0F;
                if (v->kind != XT_VK_CGA4) v->attr[0] = BL & 0x0F;
            }
        } else {
            v->cga_color = (uint8_t)((v->cga_color & ~0x20) | ((BL & 1) ? 0x20 : 0));
        }
        wr8(m, BDA(0x66), v->cga_color);
        v->dirty = true;
        break;
    case 0x0C: put_px(m, CX, DX, AL); break;
    case 0x0D: AL = get_px(m, CX, DX); break;
    case 0x0E: teletype(m, AL, BL, rd8(m, BDA(0x62))); break;
    case 0x0F:
        AL = rd8(m, BDA(0x49));
        AH = (uint8_t)cols_now(m);
        BH = rd8(m, BDA(0x62));
        break;
    case 0x10: palette_fn(m); break;
    case 0x11: font_fn(m); break;
    case 0x12:
        if (!ega_or_vga(m)) break;
        if (BL == 0x10) {
            BH = 0;
            BL = 3;
            CH = 0;
            CL = 9;
        } else if (BL == 0x30 || BL == 0x31 || BL == 0x32 || BL == 0x33 || BL == 0x34 || BL == 0x36) {
            if (v->card == XT_VID_VGA) AL = 0x12;
        }
        break;
    case 0x13: {
        uint32_t p = XT_SEGOFF(m->s[XS_ES], BP);
        uint16_t save = rd16(m, BDA(0x50) + (uint32_t)page * 2);
        wr16(m, BDA(0x50) + (uint32_t)page * 2, DX);
        bool attrs = AL & 2;
        for (int i = 0; i < CX; i++) {
            uint8_t chr = rd8(m, p++);
            uint8_t at = BL;
            if (attrs) at = rd8(m, p++);
            if (chr == 7 || chr == 8 || chr == 10 || chr == 13) {
                teletype(m, chr, at, page);
                continue;
            }
            uint16_t pos = rd16(m, BDA(0x50) + (uint32_t)page * 2);
            if (is_text(m)) {
                uint32_t a = text_addr(m, page, pos >> 8, pos & 0xFF);
                m->mem[a] = chr;
                m->mem[a + 1] = at;
                m->v.dirty = true;
                teletype(m, 0xFF, 0, page);     /* only to advance: rewritten below */
                m->mem[a] = chr;
            } else {
                teletype(m, chr, at, page);
            }
        }
        if (!(AL & 1)) {
            wr16(m, BDA(0x50) + (uint32_t)page * 2, save);
            set_cursor_crtc(m);
        }
        break;
    }
    case 0x1A:
        if (v->card != XT_VID_VGA) break;
        if (AL == 0) {
            AL = 0x1A;
            BL = 0x08;
            BH = 0x00;
        } else if (AL == 1) {
            AL = 0x1A;
        }
        break;
    case 0x1B: {
        if (v->card != XT_VID_VGA) break;
        uint32_t p = XT_SEGOFF(m->s[XS_ES], DI);
        for (int i = 0; i < 64; i++) wr8(m, p + (uint32_t)i, 0);
        wr16(m, p, 0);
        wr16(m, p + 2, 0xF000);
        wr8(m, p + 4, rd8(m, BDA(0x49)));
        wr16(m, p + 5, (uint16_t)cols_now(m));
        wr16(m, p + 7, rd16(m, BDA(0x4C)));
        wr16(m, p + 9, rd16(m, BDA(0x4E)));
        for (int i = 0; i < 16; i++) wr8(m, p + 0x0B + (uint32_t)i, rd8(m, BDA(0x50) + (uint32_t)i));
        wr8(m, p + 0x1B, rd8(m, BDA(0x61)));
        wr8(m, p + 0x1C, rd8(m, BDA(0x60)));
        wr8(m, p + 0x1D, rd8(m, BDA(0x62)));
        wr16(m, p + 0x1E, rd16(m, BDA(0x63)));
        wr8(m, p + 0x22, (uint8_t)rows_now(m));
        wr16(m, p + 0x23, rd16(m, BDA(0x85)));
        wr8(m, p + 0x25, 0x08);
        wr16(m, p + 0x27, v->mode == 0x13 ? 256 : 16);
        wr8(m, p + 0x29, 8);
        wr8(m, p + 0x2A, 2);
        wr8(m, p + 0x31, 3);
        AL = 0x1B;
        break;
    }
    default: break;
    }
}
