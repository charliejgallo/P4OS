/*
 * P4OS - DOS: the picture, and its "shaders".
 *
 * The PC leaves one byte a pixel, an index into the 256 colours of its
 * card (the CGA's 16, the EGA's 64, the VGA's DAC), at the size of the
 * mode (320x200 to 720x400). Here that becomes the picture as the user
 * wants to see it:
 *
 *   colours     as the card makes them, or a monochrome monitor's
 *               phosphor: green (the IBM 5151's P39), amber, paper white;
 *               the brightness of each colour sets how much it glows
 *   brightness  60 to 140 percent
 *   scanlines   the lower row of each pixel darker, as on a CRT
 *   mask        a CRT's aperture grille: the columns of each pixel lean to
 *               red, green and blue in turn
 *
 * It is drawn at whole factors (kx, ky), so a 320x200 mode keeps its
 * scanlines, and the PPA (or the simulator's canvas) takes it to the 4:3
 * of the screen. All of it is a table for each of the 256 colours, made
 * again when the palette changes.
 */
#ifndef __clang__
#pragma GCC optimize("O2")
#endif

#include "ds.h"

#include "aos_i18n.h"

#include <stdlib.h>
#include <string.h>

struct ds_view {
    uint16_t lut[2][3][256];        /* [scanline][grille column][colour] */
    uint32_t pal_sum;
    bool     mono_was;
    uint8_t  palette, scan, mask, bright;
    bool     valid;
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

static const uint32_t TINT[DS_PAL_N] = { 0, 0x33FF66, 0xFFB000, 0xF0F0E8 };

const char *ds_palette_name(int p)
{
    static const char *const N[DS_PAL_N] = { N_("Color"), N_("Fósforo verde"), N_("Fósforo ámbar"), N_("Blanco y negro") };
    return p >= 0 && p < DS_PAL_N ? N[p] : "";
}

uint32_t ds_palette_swatch(int p, int i)
{
    static const uint32_t CGA[4] = { 0x0000AA, 0x00AAAA, 0xAA0000, 0xFFFF55 };
    if (p == DS_PAL_COLOR) return CGA[i & 3];
    uint32_t t = TINT[p];
    int k = 60 + (i & 3) * 65;
    return (uint32_t)((((t >> 16) * k / 255) << 16) | ((((t >> 8) & 255) * k / 255) << 8) | ((t & 255) * k / 255));
}

ds_view_t *ds_view_new(void)
{
    ds_view_t *v = ds_psram(sizeof *v);
    if (!v) return NULL;
    memset(v, 0, sizeof *v);
    v->bright = 100;
    return v;
}

void ds_view_free(ds_view_t *v)
{
    free(v);
}

void ds_view_config(ds_view_t *v, const ds_cfg_t *c)
{
    v->palette = c->palette;
    v->scan = c->scan;
    v->mask = c->mask;
    v->bright = c->bright ? c->bright : 100;
    v->valid = false;
}

static void make_lut(ds_view_t *v, const uint32_t *pal, bool mono)
{
    int br = v->bright;
    int scan = v->scan == 2 ? 130 : 70;             /* /256 darker               */
    int keep = v->mask == 2 ? 150 : 200;            /* /256 of the other channels */
    int palette = v->palette;
    /* a Hercules in "colour" is its own monitor's: a cool white */
    uint32_t tint = palette == DS_PAL_COLOR ? (mono ? 0xE8ECF0 : 0) : TINT[palette];
    for (int i = 0; i < 256; i++) {
        int r = (int)(pal[i] >> 16), g = (int)(pal[i] >> 8 & 255), b = (int)(pal[i] & 255);
        if (tint) {
            int y = (r * 77 + g * 151 + b * 28) >> 8;
            /* a phosphor's response: dark stays dark, the rest glows */
            y = y < 16 ? y / 2 : y;
            r = (int)(tint >> 16) * y / 255;
            g = (int)(tint >> 8 & 255) * y / 255;
            b = (int)(tint & 255) * y / 255;
        }
        for (int s = 0; s < 2; s++) {
            for (int ph = 0; ph < 3; ph++) {
                int ch[3] = { r, g, b };
                for (int k = 0; k < 3; k++) {
                    int x = ch[k] * br / 100;
                    if (v->mask && k != ph) x = x * keep / 256;
                    if (v->mask && k == ph) x = x * 280 / 256;
                    if (s) x = x * (256 - scan) / 256;
                    ch[k] = x;
                }
                v->lut[s][ph][i] = rgb565(ch[0], ch[1], ch[2]);
            }
        }
    }
}

void ds_view_factor(const ds_view_t *v, int w, int h, int box_w, int box_h, int *kx, int *ky)
{
    int x = w > 0 ? box_w / w : 1, y = h > 0 ? box_h / h : 1;
    if (x < 1) x = 1;
    if (y < 1) y = 1;
    int top_x = v->mask ? 3 : 2, top_y = v->scan ? 3 : 2;
    if (x > top_x) x = top_x;
    if (y > top_y) y = top_y;
    /* scanlines need two rows a line; a 400-line mode in a small box gets none */
    *kx = x;
    *ky = y;
}

void ds_view_draw(ds_view_t *v, const ds_frame_t *f, uint16_t *dst, int kx, int ky)
{
    uint32_t sum = (uint32_t)f->mono;
    for (int i = 0; i < 256; i++) sum = sum * 31 + f->pal[i];
    if (!v->valid || sum != v->pal_sum) {
        make_lut(v, f->pal, f->mono);
        v->pal_sum = sum;
        v->valid = true;
    }
    int w = f->w, h = f->h;
    bool scan = v->scan && ky >= 2, mask = v->mask && kx >= 2;
    int scan_from = ky - (ky / 3 > 0 ? ky / 3 : 1);
    int W = w * kx;
    for (int y = 0; y < h; y++) {
        const uint8_t *src = f->px + (size_t)y * w;
        uint16_t *row0 = dst + (size_t)y * ky * W;
        for (int sy = 0; sy < ky; sy++) {
            uint16_t *row = row0 + (size_t)sy * W;
            int kind = scan && sy >= scan_from ? 1 : 0;
            if (sy > 0 && kind == (scan && sy - 1 >= scan_from ? 1 : 0)) {
                memcpy(row, row - W, (size_t)W * 2);
                continue;
            }
            uint16_t *d = row;
            if (mask) {
                const uint16_t(*l)[256] = v->lut[kind];
                int ph = 0;
                for (int x = 0; x < w; x++) {
                    uint8_t c = src[x];
                    for (int s = 0; s < kx; s++) {
                        *d++ = l[ph][c];
                        if (++ph == 3) ph = 0;
                    }
                }
                continue;
            }
            const uint16_t *l = v->lut[kind][0];
            switch (kx) {
            case 1:
                for (int x = 0; x < w; x++) *d++ = l[src[x]];
                break;
            case 2:
                for (int x = 0; x < w; x++) {
                    uint16_t c = l[src[x]];
                    d[0] = c;
                    d[1] = c;
                    d += 2;
                }
                break;
            default:
                for (int x = 0; x < w; x++) {
                    uint16_t c = l[src[x]];
                    for (int s = 0; s < kx; s++) *d++ = c;
                }
                break;
            }
        }
    }
}
