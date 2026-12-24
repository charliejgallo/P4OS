/*
 * P4OS - Atari ST: the picture.
 *
 * The core turns a line of the frame into RGB565 when asked
 * (st_render_line_rgb565): 320 pixels in low resolution, 640 in medium
 * and high, 416 or 832 when a program opened the borders (or always, with
 * the borders setting: st_show_borders). This file lays the lines into the
 * picture the screen scales, keeping the ST's shape (a medium resolution
 * line is twice as wide as it is tall: drawn twice down):
 *
 *   - scanlines: in low and medium resolution each line drawn twice, the
 *     second darker (soft or strong), so the PPA's scaling keeps the gaps
 *     (high resolution has its 400 lines already);
 *   - the CRT's mask: an aperture grille, every third column's red, green
 *     or blue kept and the others dimmed (low resolution drawn twice as
 *     wide for it).
 *
 * Only the lines whose key changed are drawn again (st_line_key: the line's
 * screen memory, its colours, the frame's geometry), and nothing when the
 * frame's signature is the last one's (a still desktop). Runs on LVGL's
 * core while the machine runs the next frame on the other, as esp32emu's
 * presenter does on the Tab5: a line drawn as the 68000 writes it shows
 * the change at the next frame.
 *
 * The screen draws into two pictures by turns (ats_game.c, the flipper), so
 * each has the keys of the lines it holds: with one set for both, a line
 * drawn in one was taken as drawn in the other, and pieces of old pointers
 * and menus stayed on the desktop (2026-12-23).
 */
#include "ats.h"
#include "../core/st/include/st.h"

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

#include <stdlib.h>
#include <string.h>

#define MAX_LINES   400

/* a picture's lines, as they were last drawn in it */
typedef struct {
    const uint16_t *dst;
    bool            valid;
    uint32_t        keys[MAX_LINES];
} held_t;

struct ats_view {
    ats_cfg_t  cfg;
    bool       borders_set;
    held_t     held[2];
    int        last;                    /* the one shown last */
    bool       valid;                   /* ... and it is good, with this shape: */
    int        sw, sh, xk, yk;
    uint32_t   sig;
    uint16_t   line[ATS_PIC_W];
    uint8_t    s5[3][32], s6[3][64];    /* a level at 100 %, soft scanline, strong one */
};

ats_view_t *ats_view_new(void)
{
    ats_view_t *v = ats_psram(sizeof *v);
    if (!v) return NULL;
    memset(v, 0, sizeof *v);
    static const int PCT[3] = { 100, 70, 42 };
    for (int s = 0; s < 3; s++) {
        for (int i = 0; i < 32; i++) v->s5[s][i] = (uint8_t)(i * PCT[s] / 100);
        for (int i = 0; i < 64; i++) v->s6[s][i] = (uint8_t)(i * PCT[s] / 100);
    }
    return v;
}

void ats_view_free(ats_view_t *v)
{
    free(v);
}

void ats_view_config(ats_view_t *v, const ats_cfg_t *c)
{
    if (!v) return;
    bool borders = c->over == ATS_OVER_FULL;
    if (!v->borders_set || borders != (v->cfg.over == ATS_OVER_FULL)) {
        st_show_borders(borders);
        v->borders_set = true;
    }
    v->cfg = *c;
    v->valid = false;
}

void ats_view_crop(const ats_cfg_t *c, int *w, int *h)
{
    /* the monochrome monitor's picture has no borders to open */
    if (c->over == ATS_OVER_FULL && !c->mono) {
        *w = 416;
        *h = 276;
    } else {
        *w = 320;
        *h = 200;
    }
}

static inline uint16_t shade565(const ats_view_t *v, uint16_t p, int s)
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

/* what dst holds; one not seen yet takes the place of the one not on screen */
static int held_find(ats_view_t *v, const uint16_t *dst)
{
    for (int i = 0; i < 2; i++)
        if (v->held[i].dst == dst) return i;
    int i = v->held[v->last].dst ? !v->last : v->last;
    v->held[i].dst = dst;
    v->held[i].valid = false;
    return i;
}

/* true if the picture is not the one shown last */
bool ats_view_draw(ats_view_t *v, uint16_t *dst, ats_pic_t *pic)
{
    if (!v || !dst) return false;
    uint32_t sig = st_screen_signature();
    st_screen_mode_t m;
    st_get_screen_mode(&m);
    int sw = m.width, sh = m.height;
    if (sw <= 0 || sh <= 0 || sh > MAX_LINES || sw > ATS_PIC_W) return false;
    /* the shape: a line of 200 (or 276) drawn twice down, low resolution
     * twice across with the grille */
    bool tall = sh > 300;
    int xk = v->cfg.crt && sw <= 416 ? 2 : 1;
    int scan = tall ? 0 : v->cfg.scan;
    int yk = tall ? 1 : (m.width > 416 || scan) ? 2 : 1;
    int ow = sw * xk, oh = sh * yk;
    pic->w = ow;
    pic->h = oh;
    pic->stride = ATS_PIC_W;
    pic->off = 0;
    if (!v->valid || sw != v->sw || sh != v->sh || xk != v->xk || yk != v->yk) {
        v->valid = false;
        v->held[0].valid = v->held[1].valid = false;
    }
    if (v->valid && sig == v->sig) return false;   /* nothing new */
    int hi = held_find(v, dst);
    held_t *h = &v->held[hi];
    const held_t *shown = &v->held[v->last];
    bool any = !v->valid;
    for (int y = 0; y < sh; y++) {
        uint32_t k = st_line_key(y);
        if (v->valid && k != shown->keys[y]) any = true;    /* (before h's, which may be the same) */
        if (h->valid && k == h->keys[y]) continue;
        h->keys[y] = k;
        uint16_t *row = dst + (size_t)y * yk * ATS_PIC_W;
        if (xk == 1) {
            st_render_line_rgb565(y, row);
        } else {
            st_render_line_rgb565(y, v->line);
            for (int x = 0; x < sw; x++) row[2 * x] = row[2 * x + 1] = v->line[x];
        }
        if (v->cfg.crt) grille(row, ow);
        if (yk == 2) {
            uint16_t *next = row + ATS_PIC_W;
            if (scan) {
                for (int x = 0; x < ow; x++) next[x] = shade565(v, row[x], scan);
            } else {
                memcpy(next, row, (size_t)ow * sizeof *row);
            }
        }
    }
    h->valid = true;
    if (any) v->last = hi;              /* (else it is not shown, and the other stays) */
    v->valid = true;
    v->sig = sig;
    v->sw = sw;
    v->sh = sh;
    v->xk = xk;
    v->yk = yk;
    return any;
}
