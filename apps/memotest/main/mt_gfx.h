/*
 * PAREJAS - drawing: a small anti-aliased painter and the card flip.
 *
 * Everything the game shows on a card is painted here, in code: there is not
 * a single image file. The painter works on a premultiplied RGBA canvas and
 * measures, for every pixel of a shape's box, its signed distance to the
 * shape's edge; one pixel of transition is the anti-aliasing, a wider one is
 * a soft shadow. The finished canvas becomes an RGB565A8 image (three bytes a
 * pixel, colour and alpha in separate planes), which is what LVGL blends
 * fastest onto the 16-bit screen.
 *
 * The flip (mt_warp) is a perspective warp done by hand, column by column,
 * from two of those images into a third one, with the card's own shadow
 * underneath. A card is 100 to 240 px wide, so a frame of it costs a few
 * hundred thousand simple operations: cheap enough for several at once.
 */
#pragma once

#include "lvgl.h"

#include <stdbool.h>
#include <stdint.h>

/* ---- canvas ------------------------------------------------------------- */

typedef struct {
    uint8_t *px;            /* premultiplied RGBA, 4 bytes a pixel */
    int      w, h;

    /* the brush: a colour, or a vertical gradient between two */
    uint32_t c1, c2;
    float    gy0, gy1;
    bool     grad;
    float    opa;           /* 0..1 */
    bool     under;         /* paint behind what is already there */
    int      cx0, cy0, cx1, cy1;    /* clip rectangle, pixels */
} mt_cv_t;

bool mt_cv_init(mt_cv_t *c, int w, int h);
void mt_cv_free(mt_cv_t *c);

void mt_col(mt_cv_t *c, uint32_t rgb);
void mt_grad(mt_cv_t *c, uint32_t top, uint32_t bottom, float y0, float y1);
void mt_opa(mt_cv_t *c, float opa);
/* Nothing is painted outside this rectangle until mt_clip_off(). */
void mt_clip(mt_cv_t *c, int x0, int y0, int x1, int y1);
void mt_clip_off(mt_cv_t *c);

/* Shapes. Coordinates in pixels (floats), angles in degrees, clockwise from
 * three o'clock as the screen's y grows downwards. */
void mt_circle(mt_cv_t *c, float cx, float cy, float r);
void mt_ring(mt_cv_t *c, float cx, float cy, float r, float width);
void mt_ellipse(mt_cv_t *c, float cx, float cy, float rx, float ry, float rot);
void mt_rrect(mt_cv_t *c, float cx, float cy, float w, float h, float r, float rot);
void mt_rrect_line(mt_cv_t *c, float cx, float cy, float w, float h, float r, float width);
void mt_line(mt_cv_t *c, float x1, float y1, float x2, float y2, float width);
void mt_arc(mt_cv_t *c, float cx, float cy, float r, float width, float a0, float a1);
void mt_poly(mt_cv_t *c, const float *xy, int n);
void mt_tri(mt_cv_t *c, float x1, float y1, float x2, float y2, float x3, float y3);
void mt_star(mt_cv_t *c, float cx, float cy, float r_out, float r_in, int points, float rot);
void mt_heart(mt_cv_t *c, float cx, float cy, float size);
/* a disc of radius r with a disc of radius r2, offset by (ox, oy), taken out */
void mt_crescent(mt_cv_t *c, float cx, float cy, float r, float ox, float oy, float r2);
/* a rounded rectangle with a soft edge 'blur' px wide: shadows and glows */
void mt_soft_rrect(mt_cv_t *c, float cx, float cy, float w, float h, float r, float blur);

/* Keeps only what is inside the rounded rectangle (the card's outline). */
void mt_clip_rrect(mt_cv_t *c, float cx, float cy, float w, float h, float r);

/* ---- images ------------------------------------------------------------- */

typedef struct {
    lv_image_dsc_t dsc;
    uint8_t       *data;    /* w*h*2 of colour, then w*h of alpha */
    int            w, h;
} mt_img_t;

bool mt_img_alloc(mt_img_t *im, int w, int h);
void mt_img_free(mt_img_t *im);
/* The whole canvas into the image (same size). */
void mt_img_from_cv(mt_img_t *im, const mt_cv_t *c);
/* Tell LVGL the pixels changed. */
void mt_img_touch(mt_img_t *im);

/* ---- the flip ----------------------------------------------------------- */

/* Draws into 'dst' the card of 'cw' x 'ch' px, turned 'theta' radians
 * around its vertical axis (0 = 'a' facing, pi = 'b' facing), lifted by
 * 'lift' (0..1: a bigger, softer shadow further down) and scaled by
 * 'scale'. 'a' and 'b' are card images with a margin of 'ma' px around the
 * card; the card goes in the centre of 'dst'. 'shade' darkens the card's
 * colour (1 = as is). */
void mt_warp(mt_img_t *dst, const mt_img_t *a, const mt_img_t *b, int ma,
             int cw, int ch, float theta, float lift, float scale, float shade);
