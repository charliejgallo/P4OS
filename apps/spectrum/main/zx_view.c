/*
 * P4OS - ZX Spectrum: the picture, and its "shaders".
 *
 * The machine leaves one byte a pixel, the Spectrum's colour index (0-7,
 * and 8-15 the BRIGHT ones), for 352x288 pixels: the 256x192 paper and 48
 * pixels of border around it. Here that becomes the picture as the user
 * wants to see it:
 *
 *   border      all of it, the usual 32 (a 4:3 picture), a thin one, or
 *               none;
 *   palette     the colours: as the emulators show them, livelier, as an
 *               old television showed them, greys, a green or an amber
 *               monitor's phosphor;
 *   brightness  60 to 140 percent;
 *   scanlines   the lower part of each pixel row darker, as a CRT's;
 *   mask        a CRT's aperture grille: the columns of each pixel lean to
 *               red, green and blue in turn.
 *
 * All of it is a table: for each kind of row (lit or a scanline), each
 * column of the grille's three and each of the 16 colours, the RGB565
 * value. The picture is drawn at a whole factor (k x k screen pixels a
 * Spectrum pixel, 1 to 3) and the PPA, or the simulator's canvas, takes
 * it to its size on the screen.
 */
#pragma GCC optimize("O2")

#include "zx.h"

#include <stdlib.h>
#include <string.h>

struct zx_view {
    uint16_t lut[2][3][16];         /* [scanline][grille column][colour] */
    uint8_t  scan, mask, border;
};

static uint16_t rgb565(int r, int g, int b)
{
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    if (r < 0) r = 0;
    if (g < 0) g = 0;
    if (b < 0) b = 0;
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

zx_view_t *zx_view_new(void)
{
    zx_view_t *v = zx_psram(sizeof *v);
    if (!v) return NULL;
    memset(v, 0, sizeof *v);
    zx_cfg_t c;
    zx_cfg_default(&c);
    zx_view_config(v, &c);
    return v;
}

void zx_view_free(zx_view_t *v)
{
    free(v);
}

void zx_view_config(zx_view_t *v, const zx_cfg_t *c)
{
    uint32_t pal[16];
    zx_palette(c->palette, pal);
    v->scan = c->scan;
    v->mask = c->mask;
    v->border = c->border;
    int br = c->bright ? c->bright : 100;
    int scan = c->scan == 2 ? 120 : 60;             /* /256 darker                  */
    int keep = c->mask == 2 ? 150 : 200;            /* /256 of the other channels   */
    for (int s = 0; s < 2; s++) {
        for (int ph = 0; ph < 3; ph++) {
            for (int i = 0; i < 16; i++) {
                int ch[3] = { (int)(pal[i] >> 16), (int)(pal[i] >> 8 & 255), (int)(pal[i] & 255) };
                for (int k = 0; k < 3; k++) {
                    int x = ch[k] * br / 100;
                    if (c->mask && k != ph) x = x * keep / 256;
                    if (c->mask && k == ph) x = x * 280 / 256;
                    if (s) x = x * (256 - scan) / 256;
                    ch[k] = x;
                }
                v->lut[s][ph][i] = rgb565(ch[0], ch[1], ch[2]);
            }
        }
    }
}

void zx_view_area(int border, int *x, int *y, int *w, int *h)
{
    static const struct { int x, y; } B[ZX_BRD_N] = { { 0, 0 }, { 16, 24 }, { 32, 36 }, { 48, 48 } };
    int b = border >= 0 && border < ZX_BRD_N ? border : ZX_BRD_NORMAL;
    *x = B[b].x;
    *y = B[b].y;
    *w = ZX_FB_W - 2 * B[b].x;
    *h = ZX_FB_H - 2 * B[b].y;
}

int zx_view_factor(const zx_cfg_t *c, int box_w, int box_h)
{
    int x, y, w, h;
    zx_view_area(c->border, &x, &y, &w, &h);
    int k = box_w / w < box_h / h ? box_w / w : box_h / h;
    if (k < 1) k = 1;
    /* the grille needs three columns a pixel; otherwise two rows are
     * enough for the scanlines and the PPA does the rest */
    int top = c->mask ? 3 : 2;
    return k > top ? top : k;
}

void zx_view_draw(zx_view_t *v, const uint8_t *fb, uint16_t *dst, int k)
{
    int ax, ay, w, h;
    zx_view_area(v->border, &ax, &ay, &w, &h);
    bool scan = v->scan && k >= 2, mask = v->mask && k >= 2;
    int scan_from = k - (k / 3 > 0 ? k / 3 : 1);
    int W = w * k;
    for (int y = 0; y < h; y++) {
        const uint8_t *src = fb + (size_t)(ay + y) * ZX_FB_W + ax;
        uint16_t *row0 = dst + (size_t)y * k * W;
        for (int sy = 0; sy < k; sy++) {
            uint16_t *row = row0 + (size_t)sy * W;
            int kind = scan && sy >= scan_from ? 1 : 0;
            if (sy > 0 && kind == (scan && sy - 1 >= scan_from ? 1 : 0)) {
                memcpy(row, row - W, (size_t)W * 2);
                continue;
            }
            uint16_t *d = row;
            if (mask) {
                const uint16_t(*l)[16] = v->lut[kind];
                int ph = 0;
                for (int x = 0; x < w; x++) {
                    uint8_t c = src[x] & 15;
                    for (int s = 0; s < k; s++) {
                        *d++ = l[ph][c];
                        if (++ph == 3) ph = 0;
                    }
                }
                continue;
            }
            const uint16_t *l = v->lut[kind][0];
            switch (k) {
            case 1:
                for (int x = 0; x < w; x++) *d++ = l[src[x] & 15];
                break;
            case 2:
                for (int x = 0; x < w; x++) {
                    uint16_t c = l[src[x] & 15];
                    d[0] = c;
                    d[1] = c;
                    d += 2;
                }
                break;
            default:
                for (int x = 0; x < w; x++) {
                    uint16_t c = l[src[x] & 15];
                    for (int s = 0; s < k; s++) *d++ = c;
                }
                break;
            }
        }
    }
}

/* a screen's pixel (x, y) as its colour index */
static uint8_t scr_px(const uint8_t *scr, int x, int y)
{
    uint8_t bm = scr[((y & 0xC0) << 5) | ((y & 7) << 8) | ((y & 0x38) << 2) | (x >> 3)];
    uint8_t at = scr[0x1800 + (y >> 3) * 32 + (x >> 3)];
    uint8_t br = (uint8_t)((at & 0x40) >> 3);
    return (bm & (0x80 >> (x & 7))) ? (uint8_t)((at & 7) | br) : (uint8_t)(((at >> 3) & 7) | br);
}

void zx_view_thumb(const uint8_t *scr, uint16_t *dst)
{
    uint32_t pal[16];
    zx_palette(ZX_PAL_NORMAL, pal);
    for (int y = 0; y < 96; y++) {
        for (int x = 0; x < 128; x++) {
            int r = 0, g = 0, b = 0;
            for (int i = 0; i < 4; i++) {
                uint32_t c = pal[scr_px(scr, x * 2 + (i & 1), y * 2 + (i >> 1))];
                r += (int)(c >> 16);
                g += (int)(c >> 8 & 255);
                b += (int)(c & 255);
            }
            dst[y * 128 + x] = rgb565(r / 4, g / 4, b / 4);
        }
    }
}
