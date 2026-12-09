/*
 * P4OS - Arduboy: the picture, and its "shaders".
 *
 * The machine hands over one byte a pixel: how lit each of the 128x64
 * pixels was over the last sixtieth (in between for the games that draw
 * grey by flickering). Here that becomes the picture as the user wants to
 * see it:
 *
 *   persistence  each pixel follows the machine's slowly, as an LCD's
 *                crystals do (ghosting); off, it follows at once;
 *   palette      the two colours (dark and lit) of a palette: the OLED's
 *                white, amber, a monitor's green, the Game Boy's greens,
 *                a blue LCD, paper, or two of the user's;
 *   brightness   both colours, 50 to 150 percent;
 *   grid         each pixel a cell with a gap around it, as an LCD's;
 *   scanlines    the lower part of each pixel row darker, as a CRT's.
 *
 * All of it is a table: for each kind of spot in a cell (its body, the
 * grid's gap, a scanline, both) and each of the 256 levels, the colour.
 * Drawing is then a lookup per screen pixel, one row of the cell built and
 * the identical rows copied. The picture is drawn at a whole factor of the
 * Arduboy's pixels (k x k each); the PPA, or the simulator's canvas, takes
 * it to the size on screen.
 */
#pragma GCC optimize("O2")

#include "ab.h"

#include <stdlib.h>
#include <string.h>

enum { K_BODY, K_GAP, K_SCAN, K_GAP_SCAN, K_N };

struct ab_view {
    uint8_t  persist[AB_W * AB_H];
    uint16_t lut[K_N][256];
    uint8_t  ghost, grid, scan;
    bool     fresh;
};

static uint16_t rgb565(uint32_t r, uint32_t g, uint32_t b)
{
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

ab_view_t *ab_view_new(void)
{
    ab_view_t *v = ab_psram(sizeof *v);
    if (!v) return NULL;
    memset(v, 0, sizeof *v);
    v->fresh = true;
    ab_cfg_t c;
    ab_cfg_default(&c);
    ab_view_config(v, &c);
    return v;
}

void ab_view_free(ab_view_t *v)
{
    free(v);
}

void ab_view_clear(ab_view_t *v)
{
    if (v) v->fresh = true;
}

void ab_view_config(ab_view_t *v, const ab_cfg_t *c)
{
    uint32_t paper, ink;
    ab_cfg_colors(c, &paper, &ink);
    v->ghost = c->ghost;
    v->grid = c->grid;
    v->scan = c->scan;
    int pr = (int)(paper >> 16), pg = (int)(paper >> 8 & 255), pb = (int)(paper & 255);
    int ir = (int)(ink >> 16), ig = (int)(ink >> 8 & 255), ib = (int)(ink & 255);
    int br = c->bright ? c->bright : 100;
    /* the grid's gap leans to a darker paper; a scanline darkens */
    int gap = c->grid == 2 ? 216 : 120;             /* /256 of the way to the gap's colour */
    int scan = c->scan == 2 ? 128 : 64;             /* /256 darker                         */
    int gr = pr * 200 / 256, gg = pg * 200 / 256, gb = pb * 200 / 256;
    for (int i = 0; i < 256; i++) {
        int r = pr + (ir - pr) * i / 255, g = pg + (ig - pg) * i / 255, b = pb + (ib - pb) * i / 255;
        r = r * br / 100;
        g = g * br / 100;
        b = b * br / 100;
        int xr = r + (gr * br / 100 - r) * gap / 256;
        int xg = g + (gg * br / 100 - g) * gap / 256;
        int xb = b + (gb * br / 100 - b) * gap / 256;
        v->lut[K_BODY][i] = rgb565((uint32_t)r, (uint32_t)g, (uint32_t)b);
        v->lut[K_GAP][i] = rgb565((uint32_t)xr, (uint32_t)xg, (uint32_t)xb);
        v->lut[K_SCAN][i] = rgb565((uint32_t)(r * (256 - scan) / 256), (uint32_t)(g * (256 - scan) / 256),
                                   (uint32_t)(b * (256 - scan) / 256));
        v->lut[K_GAP_SCAN][i] = rgb565((uint32_t)(xr * (256 - scan) / 256), (uint32_t)(xg * (256 - scan) / 256),
                                       (uint32_t)(xb * (256 - scan) / 256));
    }
}

int ab_view_factor(int w, int h, int scale_mode)
{
    int k = w / AB_W < h / AB_H ? w / AB_W : h / AB_H;
    if (k < 1) k = 1;
    (void)scale_mode;
    /* drawing costs per screen pixel: past 6 the PPA enlarges, by a whole
     * factor where one divides (10 = 5 x 2, 9 = 3 x 3) */
    if (k <= 6) return k;
    for (int d = 6; d >= 3; d--)
        if (k % d == 0) return d;
    return k > 8 ? 8 : k;
}

void ab_view_draw(ab_view_t *v, const uint8_t *frame, uint16_t *dst, int k)
{
    /* persistence */
    static const uint16_t KEEP[4] = { 0, 96, 160, 208 };        /* /256 of the old value kept */
    uint32_t keep = KEEP[v->ghost & 3];
    if (v->fresh || !keep) {
        memcpy(v->persist, frame, sizeof v->persist);
        v->fresh = false;
    } else {
        for (int i = 0; i < AB_W * AB_H; i++) {
            int32_t p = v->persist[i], f = frame[i];
            p = f + (int32_t)(((p - f) * (int32_t)keep) >> 8);
            v->persist[i] = (uint8_t)p;
        }
    }

    /* the kinds of row and column in a cell */
    bool grid = v->grid && k >= 3, scan = v->scan && k >= 2;
    uint8_t rk[16];
    int scan_from = k - (k / 3 > 0 ? k / 3 : 1);
    for (int s = 0; s < k && s < 16; s++) {
        bool gap = grid && s == k - 1;
        bool sc = scan && s >= scan_from;
        rk[s] = (uint8_t)(sc ? 2 : 0) | (gap ? 1 : 0);
    }
    int W = AB_W * k;
    for (int y = 0; y < AB_H; y++) {
        const uint8_t *src = v->persist + y * AB_W;
        uint16_t *row0 = dst + (size_t)y * k * W;
        for (int sy = 0; sy < k; sy++) {
            uint16_t *row = row0 + (size_t)sy * W;
            if (sy > 0 && rk[sy] == rk[sy - 1]) {
                memcpy(row, row - W, (size_t)W * 2);
                continue;
            }
            /* this row's two kinds: the cell's body and the grid's column */
            int kb = (rk[sy] & 1) ? ((rk[sy] & 2) ? K_GAP_SCAN : K_GAP) : ((rk[sy] & 2) ? K_SCAN : K_BODY);
            int kg = (rk[sy] & 2) ? K_GAP_SCAN : K_GAP;
            const uint16_t *lb = v->lut[kb], *lg = v->lut[kg];
            uint16_t *d = row;
            if (!grid) {
                switch (k) {
                case 1: for (int x = 0; x < AB_W; x++) *d++ = lb[src[x]]; break;
                case 2: for (int x = 0; x < AB_W; x++) { uint16_t c = lb[src[x]]; d[0] = c; d[1] = c; d += 2; } break;
                default:
                    for (int x = 0; x < AB_W; x++) {
                        uint16_t c = lb[src[x]];
                        for (int s = 0; s < k; s++) *d++ = c;
                    }
                    break;
                }
            } else {
                for (int x = 0; x < AB_W; x++) {
                    uint16_t c = lb[src[x]], g = lg[src[x]];
                    for (int s = 0; s < k - 1; s++) *d++ = c;
                    *d++ = g;
                }
            }
        }
    }
}

uint32_t ab_view_paper(const ab_view_t *v)
{
    uint16_t c = v->lut[K_BODY][0];
    return ((uint32_t)(c >> 11) << 19) | ((uint32_t)((c >> 5) & 63) << 10) | ((uint32_t)(c & 31) << 3);
}
