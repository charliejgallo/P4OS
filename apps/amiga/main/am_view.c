/*
 * P4OS - Amiga: the picture.
 *
 * The core keeps the frame as line records and turns a line into RGB565
 * when asked (amiga_render_line_rgb565): 720 pixels across PAL's whole
 * overscan in hires (a lores pixel twice), 1440 with ECS's super-hires,
 * or 360 when every line of the frame is lores (each pixel once: the PPA
 * then does the widening). This file asks for the lines the overscan
 * setting shows, at the frame's own resolution, and lays them into the
 * picture the screen scales:
 *
 *   - interlace: both fields, woven line by line (twice the lines);
 *   - scanlines: each beam line drawn twice, the second darker (soft or
 *     strong), so the PPA's scaling keeps the gaps;
 *   - the CRT's mask: an aperture grille, every third column's red, green
 *     or blue kept and the others dimmed (at hires width at least);
 *   - a PAL monitor's colours: the core's own gamma (amiga_set_crt_colours).
 *
 * A frame whose signature is the last one's is not drawn again (a still
 * Workbench). The lines' own keys are not used to skip lines: they leave
 * the palette out, and a fade (Kickstart's, a game's) changes only that.
 * Runs on LVGL's core while the machine runs the next frame on the other
 * (the core pins the frame being drawn).
 */
#include "am.h"
#include "../core/amiga/include/amiga.h"

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

#include <stdlib.h>
#include <string.h>

#define PIC_LORES   360             /* lores pixels across the core's picture */

struct am_view {
    am_cfg_t  cfg;
    bool      mono_set;
    /* what dst holds */
    bool      valid;
    int       xk, yk, cx, cy, cw, ch;
    bool      ntsc;
    uint32_t  sig;
    uint8_t   s5[3][32], s6[3][64]; /* a level at 100 %, soft scanline, strong one */
};

am_view_t *am_view_new(void)
{
    am_view_t *v = am_psram(sizeof *v);
    if (!v) return NULL;
    memset(v, 0, sizeof *v);
    static const int PCT[3] = { 100, 70, 42 };
    for (int s = 0; s < 3; s++) {
        for (int i = 0; i < 32; i++) v->s5[s][i] = (uint8_t)(i * PCT[s] / 100);
        for (int i = 0; i < 64; i++) v->s6[s][i] = (uint8_t)(i * PCT[s] / 100);
    }
    return v;
}

void am_view_free(am_view_t *v)
{
    free(v);
}

void am_view_config(am_view_t *v, const am_cfg_t *c)
{
    if (!v) return;
    bool mono_changed = !v->mono_set || v->cfg.mono != c->mono;
    v->cfg = *c;
    if (mono_changed) {
        amiga_set_crt_colours(c->mono != 0);
        v->mono_set = true;
    }
    v->valid = false;
}

void am_view_crop(const am_cfg_t *c, bool ntsc, int *x, int *y, int *w, int *h)
{
    /* the core's picture: lores pixels from beam position 108, lines from
     * 29 (PAL) or 21 (NTSC); the standard window ($2C81-$2CC1) is 320 x 256
     * (PAL) or 320 x 200 (NTSC) from lores pixel 21 and line 15 or 23 */
    int lines = ntsc ? AMIGA_SCREEN_LINES_NTSC : AMIGA_SCREEN_LINES;
    int top = ntsc ? 23 : 15, tall = ntsc ? 200 : 256;
    switch (c->over) {
    case AM_OVER_FULL:
        *x = 0;
        *y = 0;
        *w = PIC_LORES;
        *h = lines;
        break;
    case AM_OVER_TIGHT:
        *x = 21;
        *y = top;
        *w = 320;
        *h = tall;
        break;
    default:                        /* a little of the overscan around it */
        *x = 9;
        *y = top - 9 < 0 ? 0 : top - 9;
        *w = 344;
        *h = tall + 18;
        if (*y + *h > lines) *h = lines - *y;
        break;
    }
}

static inline uint16_t shade565(const am_view_t *v, uint16_t p, int s)
{
    return (uint16_t)(v->s5[s][p >> 11] << 11 | v->s6[s][(p >> 5) & 63] << 5 | v->s5[s][p & 31]);
}

/* the grille: of each three columns one keeps its red, one its green, one
 * its blue, and the other two of each are dimmed to two thirds */
static void grille(uint16_t *row, int w)
{
    for (int x = 0; x < w; x++) {
        uint16_t p = row[x];
        uint16_t r = p >> 11, g = (p >> 5) & 63, b = p & 31;
        switch (x % 3) {
        case 0: g = (uint16_t)(g * 2 / 3); b = (uint16_t)(b * 2 / 3); break;
        case 1: r = (uint16_t)(r * 2 / 3); b = (uint16_t)(b * 2 / 3); break;
        default: r = (uint16_t)(r * 2 / 3); g = (uint16_t)(g * 2 / 3); break;
        }
        row[x] = (uint16_t)(r << 11 | g << 5 | b);
    }
}

bool am_view_draw(am_view_t *v, bool ntsc, uint16_t *dst, am_pic_t *pic)
{
    if (!v || !dst) return false;
    uint32_t sig = amiga_screen_signature();
    bool lores = amiga_screen_lores();
    bool wide = amiga_screen_width() > AMIGA_SCREEN_WIDTH;
    bool laced = amiga_screen_laced();
    int cx, cy, cw, ch;
    am_view_crop(&v->cfg, ntsc, &cx, &cy, &cw, &ch);
    int k = wide ? 4 : lores ? 1 : 2;
    if (v->cfg.crt && k < 2) {
        k = 2;
        lores = false;              /* the grille wants columns to work on */
    }
    int scan = laced ? 0 : v->cfg.scan;
    int ky = laced || scan ? 2 : 1;
    int ow = cw * k, oh = ch * ky, stride = PIC_LORES * k, x0 = cx * k;
    pic->w = ow;
    pic->h = oh;
    pic->stride = stride;
    pic->off = x0;
    pic->xk = k;
    pic->yk = ky;
    if (!v->valid || k != v->xk || ky != v->yk || cx != v->cx || cy != v->cy || cw != v->cw || ch != v->ch ||
        ntsc != v->ntsc) {
        v->valid = false;
    }
    if (v->valid && sig == v->sig) return false;   /* nothing new */
    /* Each line drawn by the core straight into its row, as wide as the
     * core makes it (the PPA takes the shown part by its stride): no copy
     * of it through PSRAM again. A row has room for the next one's start
     * (a line with nothing recorded is cleared 720 wide), and the picture
     * a row more at its end (am_game.c). */
    for (int r = 0; r < oh; r++) {
        int beam = cy + r / ky;
        int y = laced ? 2 * beam + (r & 1) : 2 * beam;         /* the core's line (its lines are doubled) */
        uint16_t *row = dst + (size_t)r * stride;
        if (scan && (r & 1)) {
            /* the second of a pair: the first, darker */
            const uint16_t *up = row - stride + x0;
            uint16_t *out = row + x0;
            for (int x = 0; x < ow; x++) out[x] = shade565(v, up[x], scan);
            continue;
        }
        amiga_render_line_rgb565_direct(y, row, lores);
        if (v->cfg.crt) grille(row + x0, ow);
    }
    v->valid = true;
    v->sig = sig;
    v->xk = k;
    v->yk = ky;
    v->cx = cx;
    v->cy = cy;
    v->cw = cw;
    v->ch = ch;
    v->ntsc = ntsc;
    return true;
}
