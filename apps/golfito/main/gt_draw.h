/*
 * GOLFITO - drawing into a picture of RGB565 pixels.
 *
 * A surface says where pixel (x, y) of the screen is in its memory
 * (base + x*sx + y*sy), so the same code draws into the hole's picture,
 * into the panel's free buffer upright or turned, or into a canvas.
 * Some surfaces carry a depth byte per pixel: how far below the pixel the
 * ground point it shows stands, so (y + dep) is how near the camera it is.
 * A thing drawn "at depth z" only covers pixels whose depth is not nearer
 * than z; the ball behind a wall shows as a faint ghost.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint16_t *px;
    uint8_t  *dep;              /* NULL: no depth; row by row as the screen is (y * w + x) */
    int w, h;                   /* in screen pixels */
    int base, sx, sy;
    /* recording: nothing is drawn; each tile a drawing would touch gets
     * the drawing's signature mixed into its hash here (GT_TILE pixels a
     * side, tw tiles a row), so a tile drawn exactly as before hashes the
     * same. upd: when drawing, only the tiles marked here are written. */
    uint32_t *rec;
    const uint8_t *upd;
    int tw, th;
} gt_surf_t;

#define GT_TILE 32
#define GT_TILE_SH 5

static inline int gt_idx(const gt_surf_t *s, int x, int y)
{
    return s->base + x * s->sx + y * s->sy;
}

typedef struct {
    gt_surf_t *dst;
    const gt_surf_t *z;         /* where the depth is read (NULL: none) */
    int zox, zoy;               /* dst (x, y) is z's (x + zox, y + zoy) */
    int zval;                   /* the drawn thing's depth, in z's rows */
    bool zwrite;                /* write the depth into dst (dst == z) */
    uint8_t ghost;              /* alpha for hidden pixels (0: skip them) */
    int cx0, cy0, cx1, cy1;     /* clip, dst pixels, exclusive end */
    uint32_t sig;               /* the drawing being made, for the tiles' hashes */
} gt_dc_t;

void gt_dc_init(gt_dc_t *dc, gt_surf_t *dst);
/* marks the tiles of a rectangle (exclusive end) in dst->rec */
void gt_rec_rect(gt_surf_t *s, int x0, int y0, int x1, int y1, uint32_t sig);

static inline uint16_t gt_rgb(uint32_t c)
{
    return (uint16_t)(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F));
}
static inline uint32_t gt_unpack(uint16_t c)
{
    uint32_t r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
    return ((r << 3 | r >> 2) << 16) | ((g << 2 | g >> 4) << 8) | (b << 3 | b >> 2);
}
uint16_t gt_mix(uint16_t dst, uint32_t rgb, int a);       /* a 0..255 */
uint32_t gt_lerp_rgb(uint32_t a, uint32_t b, int t);       /* t 0..255 */
uint32_t gt_scale_rgb(uint32_t c, int k);                  /* k 256 = 1.0, saturates */
uint16_t gt_add(uint16_t dst, uint32_t rgb, int a);        /* additive */
uint16_t gt_mul(uint16_t dst, int k);                      /* k 256 = 1.0 */

void gt_circle_fill(gt_dc_t *dc, float cx, float cy, float r, uint32_t rgb, int a);
void gt_ellipse_fill(gt_dc_t *dc, float cx, float cy, float rx, float ry, uint32_t rgb, int a);
void gt_ellipse_shade(gt_dc_t *dc, float cx, float cy, float rx, float ry, int k, float soft);
void gt_ring(gt_dc_t *dc, float cx, float cy, float r, float thick, uint32_t rgb, int a);
void gt_line(gt_dc_t *dc, float x0, float y0, float x1, float y1, float w, uint32_t rgb, int a);
void gt_glow(gt_dc_t *dc, float cx, float cy, float r, uint32_t rgb, int a);
void gt_rect_fill(gt_dc_t *dc, int x0, int y0, int x1, int y1, uint32_t rgb, int a);
void gt_poly_fill(gt_dc_t *dc, const float *xy, int n, uint32_t rgb, int a);
/* a shaded ball: light from the upper left, a highlight, a dark rim */
void gt_sphere(gt_dc_t *dc, float cx, float cy, float r, uint32_t rgb, int a);
/* a quad with a vertical gradient (top colour to bottom colour) */
void gt_poly_grad(gt_dc_t *dc, const float *xy, int n, uint32_t top, uint32_t bot, float y_top, float y_bot, int a);
/* a picture of RGB565 and a plane of alpha; span: for each row the first and
 * last+1 columns with something (NULL: all) */
void gt_blit_565a(gt_dc_t *dc, int x, int y, int w, int h, const uint16_t *px, const uint8_t *al, const int16_t *span, int opa);
/* an ARGB8888 picture (LVGL's sprite), straight (not premultiplied) */
void gt_blit_argb(gt_dc_t *dc, int x, int y, int w, int h, const uint32_t *argb, int opa);
