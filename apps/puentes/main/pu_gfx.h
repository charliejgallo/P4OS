/*
 * PUENTES - pixels: gradients, polygons and beams with soft edges.
 *
 * Everything writes RGB565 in LVGL's byte order and clips to the target's
 * box, so a frame can be drawn in two halves of its rows, one per core.
 * Colours are 0xRRGGBB; gradients are dithered (4x4 Bayer) so a sky does
 * not band in 16 bits.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint16_t *px;
    int w, h, stride;
    int cx0, cy0, cx1, cy1;     /* the clip box, x0..x1-1 by y0..y1-1 */
} pu_tgt_t;

/* (fminf and fmaxf are not in the firmware's table) */
static inline float pu_minf(float a, float b) { return a < b ? a : b; }
static inline float pu_maxf(float a, float b) { return a > b ? a : b; }

static inline uint16_t pu_565(uint32_t rgb)
{
    return (uint16_t)(((rgb >> 8) & 0xF800) | ((rgb >> 5) & 0x07E0) | ((rgb >> 3) & 0x001F));
}

static inline uint16_t pu_blend(uint16_t d, uint16_t s, int a32)
{
    uint32_t dd = (d | ((uint32_t)d << 16)) & 0x07E0F81Fu;
    uint32_t ss = (s | ((uint32_t)s << 16)) & 0x07E0F81Fu;
    uint32_t r = (dd + (((ss - dd) * (uint32_t)a32) >> 5)) & 0x07E0F81Fu;
    return (uint16_t)(r | (r >> 16));
}

uint32_t pu_mix(uint32_t a, uint32_t b, float t);     /* 0xRRGGBB, t 0..1 */
uint32_t pu_shade(uint32_t c, float k);               /* times k, clipped */

/* A vertical gradient over rows y0..y1 (screen), three stops at 0, mid, 1 */
void pu_vgrad(const pu_tgt_t *t, int y0, int y1, uint32_t c0, uint32_t c1, uint32_t c2, float mid);
void pu_rect(const pu_tgt_t *t, int x, int y, int w, int h, uint32_t rgb, int alpha);

/* Polygons (any shape, even-odd) with antialiased edges. The paint is a
 * vertical gradient between two screen rows, plus a grain. */
typedef struct {
    uint32_t c0, c1;    /* at y0 and y1 */
    float    y0, y1;
    int      grain;     /* 0..32: how much the noise moves the light */
    float    gscale;    /* the grain's size, pixels */
    float    ox, oy;    /* the grain's origin (moves with the world) */
    int      alpha;     /* 0..256 */
    int      strata;    /* >0: dark bands this many pixels apart (rock) */
} pu_paint_t;

void pu_poly(const pu_tgt_t *t, const float *xy, int n, const pu_paint_t *p);

/* A filled disc / a ring, antialiased */
void pu_disc(const pu_tgt_t *t, float x, float y, float r, uint32_t rgb, int alpha);
void pu_ring(const pu_tgt_t *t, float x, float y, float r, float w, uint32_t rgb, int alpha);
/* A soft glow: alpha falls from a at the centre to 0 at r */
void pu_glow(const pu_tgt_t *t, float x, float y, float r, uint32_t rgb, int a);

/* A beam from (x0,y0) to (x1,y1), hw half its width (px). The style draws
 * its look across (v: -1..1) and along (u: metres from its start). */
enum {
    PU_ST_FLAT = 0,     /* one colour, shaded across */
    PU_ST_WOOD,
    PU_ST_STEEL,
    PU_ST_ROAD,
    PU_ST_RAIL,         /* a road with rails and sleepers */
    PU_ST_CABLE,
    PU_ST_HYD,          /* a cylinder and its rod (ext: where the rod starts, 0..1) */
    PU_ST_CONCRETE,
};

typedef struct {
    int      style;
    uint32_t base;      /* its own colour */
    uint32_t tint;      /* the stress colour over it */
    float    tint_k;    /* 0..1 */
    float    upm;       /* pixels a metre, for the texture */
    float    ext;       /* hydraulic */
    float    bow;       /* px the middle is pushed sideways (a beam buckling) */
    bool     round;     /* round ends */
    int      alpha;
    bool     ghost;     /* the preview while dragging: lighter */
} pu_beam_style_t;

void pu_beam(const pu_tgt_t *t, float x0, float y0, float x1, float y1, float hw, const pu_beam_style_t *s);
/* A slack cable: a curve hanging sag px under the straight line */
void pu_cable(const pu_tgt_t *t, float x0, float y0, float x1, float y1, float sag, float hw, uint32_t rgb, int alpha);
/* A plain antialiased line (no texture) */
void pu_line(const pu_tgt_t *t, float x0, float y0, float x1, float y1, float hw, uint32_t rgb, int alpha);

/* A five-pointed star */
void pu_star(const pu_tgt_t *t, float x, float y, float r, uint32_t rgb, int alpha);

/* Fill from another buffer (the background) the box x0..x1-1, y0..y1-1 */
void pu_copy(const pu_tgt_t *t, const uint16_t *src, int x0, int y0, int x1, int y1);

float pu_noise(float x, float y);       /* smooth value noise, 0..1 */
