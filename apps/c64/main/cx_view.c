/*
 * P4OS - Commodore 64: the picture, and its "shaders".
 *
 * The machine hands over its picture as palette indices, the border
 * included (384 pixels across, 272 lines PAL). Here it becomes what the
 * user wants to see:
 *
 *   border       all of it, a thin frame, or none (the 320x200 screen);
 *   palette      Pepto's measured PAL colours, Colodore, the community's,
 *                Pepto's NTSC, or a monochrome monitor (green, amber, grey),
 *                with brightness and saturation;
 *   soft colour  each pixel blended with the one before it, as a TV's
 *                narrow colour signal smears it;
 *   scanlines    the lower part of each line darker, as a CRT's;
 *   shadow mask  the columns tinted red, green and blue in turn.
 *
 * All of it is a table: for each kind of spot (a line's body or its dark
 * part, and the mask's three columns) and each of the 16 colours, the
 * RGB565. Drawing is a lookup per screen pixel at a whole factor k; the
 * PPA (or the simulator's canvas) takes it to the size on screen. With no
 * scanlines nor mask, k is 1 and the PPA does all the enlarging.
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

#include "cx.h"

#include <stdlib.h>
#include <string.h>

struct cx_view {
    uint16_t lut[2][3][16];         /* [scanline][mask column][colour]         */
    uint32_t rgb[16];
    uint8_t  scan, crt, blur, border;
};

static uint16_t rgb565(int r, int g, int b)
{
    r = r < 0 ? 0 : r > 255 ? 255 : r;
    g = g < 0 ? 0 : g > 255 ? 255 : g;
    b = b < 0 ? 0 : b > 255 ? 255 : b;
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

cx_view_t *cx_view_new(void)
{
    cx_view_t *v = cx_psram(sizeof *v);
    if (!v) return NULL;
    memset(v, 0, sizeof *v);
    cx_cfg_t c;
    cx_cfg_default(&c);
    cx_view_config(v, &c);
    return v;
}

void cx_view_free(cx_view_t *v) { free(v); }

void cx_view_config(cx_view_t *v, const cx_cfg_t *c)
{
    const uint32_t *pal = cx_palette(c->palette);
    v->scan = c->scan;
    v->crt = c->crt;
    v->blur = c->blur;
    v->border = c->border;
    int br = c->bright ? c->bright : 100, sat = c->sat;
    int scan = c->scan == 2 ? 120 : 64;             /* /256 darker */
    for (int i = 0; i < 16; i++) {
        int r = (int)(pal[i] >> 16), g = (int)(pal[i] >> 8 & 255), b = (int)(pal[i] & 255);
        int y = (r * 30 + g * 59 + b * 11) / 100;
        r = y + (r - y) * sat / 100;
        g = y + (g - y) * sat / 100;
        b = y + (b - y) * sat / 100;
        r = r * br / 100;
        g = g * br / 100;
        b = b * br / 100;
        v->rgb[i] = (uint32_t)((r < 0 ? 0 : r > 255 ? 255 : r) << 16 | (g < 0 ? 0 : g > 255 ? 255 : g) << 8 |
                               (b < 0 ? 0 : b > 255 ? 255 : b));
        for (int s = 0; s < 2; s++) {
            int k = s ? 256 - scan : 256;
            for (int mk = 0; mk < 3; mk++) {
                /* the mask: the column's own primary full, the others lower */
                int mr = 256, mg = 256, mb = 256;
                if (c->crt) {
                    mr = mk == 0 ? 290 : 200;
                    mg = mk == 1 ? 290 : 200;
                    mb = mk == 2 ? 290 : 200;
                }
                v->lut[s][mk][i] = rgb565(r * k / 256 * mr / 256, g * k / 256 * mg / 256, b * k / 256 * mb / 256);
            }
        }
    }
}

void cx_view_crop(const cx_cfg_t *c, int fb_h, int *x, int *y, int *w, int *h)
{
    int first = fb_h == C64_FB_H ? 16 : 28;
    int top = 51 - first;                           /* the first line of the screen */
    switch (c->border) {
    case CX_BORDER_NONE:
        *x = 32;
        *w = 320;
        *y = top;
        *h = 200;
        break;
    case CX_BORDER_SMALL: {
        *x = 16;
        *w = 352;
        int y0 = top - 20 < 0 ? 0 : top - 20, y1 = top + 220 > fb_h ? fb_h : top + 220;
        *y = y0;
        *h = y1 - y0;
        break;
    }
    default:
        *x = 0;
        *w = C64_FB_W;
        *y = 0;
        *h = fb_h;
        break;
    }
}

int cx_view_factor(const cx_cfg_t *c, int fb_h, int w, int h)
{
    int cx, cy, cw, ch;
    cx_view_crop(c, fb_h, &cx, &cy, &cw, &ch);
    int k = w / cw < h / ch ? w / cw : h / ch;
    if (k < 1) k = 1;
    if (k > 3) k = 3;
    bool fx = c->scan || c->crt;
    if (c->scale == CX_SCALE_FIT && !fx) return 1;
    if (fx && k < 2) k = 2;
    return k;
}

static inline uint16_t avg565(uint16_t a, uint16_t b)
{
    return (uint16_t)(((a & 0xF7DE) >> 1) + ((b & 0xF7DE) >> 1));
}

void cx_view_draw(cx_view_t *v, const uint8_t *frame, int fb_h, uint16_t *dst, int k)
{
    cx_cfg_t c;
    memset(&c, 0, sizeof c);
    c.border = v->border;
    int cx, cy, cw, ch;
    cx_view_crop(&c, fb_h, &cx, &cy, &cw, &ch);
    int W = cw * k;
    bool scan = v->scan && k >= 2, mask = v->crt && k >= 2;
    for (int y = 0; y < ch; y++) {
        const uint8_t *src = frame + (size_t)(cy + y) * C64_FB_W + cx;
        uint16_t *row0 = dst + (size_t)y * k * W;
        int prev_s = -1;
        for (int sy = 0; sy < k; sy++) {
            uint16_t *row = row0 + (size_t)sy * W;
            int s = scan && sy == k - 1 ? 1 : 0;
            if (s == prev_s) {
                memcpy(row, row - W, (size_t)W * 2);
                continue;
            }
            prev_s = s;
            if (!mask) {
                const uint16_t *lut = v->lut[s][0];
                uint16_t *d = row;
                if (k == 1) {
                    if (v->blur) {
                        uint16_t prev = lut[src[0] & 15];
                        for (int x = 0; x < cw; x++) {
                            uint16_t cur = lut[src[x] & 15];
                            d[x] = avg565(prev, cur);
                            prev = cur;
                        }
                    } else {
                        for (int x = 0; x < cw; x++) d[x] = lut[src[x] & 15];
                    }
                } else {
                    uint16_t prev = lut[src[0] & 15];
                    for (int x = 0; x < cw; x++) {
                        uint16_t cur = lut[src[x] & 15];
                        uint16_t first = v->blur ? avg565(prev, cur) : cur;
                        prev = cur;
                        d[0] = first;
                        for (int i = 1; i < k; i++) d[i] = cur;
                        d += k;
                    }
                }
            } else {
                /* the mask runs along the screen's columns, not the C64's */
                uint16_t *d = row;
                int col = 0;
                for (int x = 0; x < cw; x++) {
                    int ci = src[x] & 15;
                    int prev = x ? src[x - 1] & 15 : ci;
                    for (int i = 0; i < k; i++) {
                        uint16_t cur = v->lut[s][col][ci];
                        if (v->blur && i == 0) cur = avg565(v->lut[s][col][prev], cur);
                        *d++ = cur;
                        if (++col == 3) col = 0;
                    }
                }
            }
        }
    }
}

/* The VDC's 16 colours: red, green, blue and intensity, as a CGA monitor
 * shows them (dark yellow is brown). */
static const uint32_t RGBI[16] = {
    0x000000, 0x555555, 0x0000AA, 0x5555FF, 0x00AA00, 0x55FF55, 0x00AAAA, 0x55FFFF,
    0xAA0000, 0xFF5555, 0xAA00AA, 0xFF55FF, 0xAA5500, 0xFFFF55, 0xAAAAAA, 0xFFFFFF,
};

void cx_view_draw_vdc(cx_view_t *v, const uint8_t *frame, uint16_t *dst)
{
    uint16_t lut[2][16];
    int scan = v->scan == 2 ? 120 : v->scan ? 64 : 0;
    for (int i = 0; i < 16; i++) {
        int r = (int)(RGBI[i] >> 16), g = (int)(RGBI[i] >> 8 & 255), b = (int)(RGBI[i] & 255);
        lut[0][i] = rgb565(r, g, b);
        lut[1][i] = rgb565(r * (256 - scan) / 256, g * (256 - scan) / 256, b * (256 - scan) / 256);
    }
    for (int y = 0; y < C128_VDC_H; y++) {
        const uint8_t *src = frame + y * C128_VDC_W;
        uint16_t *d0 = dst + (size_t)y * 2 * C128_VDC_W, *d1 = d0 + C128_VDC_W;
        for (int x = 0; x < C128_VDC_W; x++) {
            int c = src[x] & 15;
            d0[x] = lut[0][c];
            d1[x] = lut[1][c];
        }
    }
}

uint32_t cx_view_rgb(const cx_view_t *v, int index)
{
    return v->rgb[index & 15];
}
