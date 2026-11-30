/*
 * RUEDAS - the art, drawn in code into plain buffers (no LVGL, so the bench
 * can draw it too).
 *
 *   the wood    the table around the board and the board itself: planks
 *               of one of three woods in a walnut frame. RGB565, the whole
 *               screen, painted once per orientation and kept.
 *   the tracks  painted over a copy of the wood when a level opens: each
 *               groove carved with a brass or steel lip on both sides, a
 *               stripe of its wheel's colour along the inside, a socket at
 *               every slot, a raised brass ring round every crossing, and
 *               where a wheel's middle is free, a turned plate of wood or
 *               brushed steel.
 *   sprites     RGB565A8, the format LVGL blends without converting: the
 *               beads (glass, lit from the upper left, with their shadow,
 *               and a second set lifted off the board for a wheel in the
 *               hand), the spokes that turn with a wheel, the knob over
 *               them, the stars and a small picture of every layout.
 *
 * Everything takes the geometry already scaled to screen pixels
 * (rd_geom_t's coordinates are the design's; the app scales a copy).
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "rd_model.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The bead colours, by track: red, blue, yellow, green, violet, and the
 * pearl. 0xRRGGBB, for the stripes, the knobs and the thumbnails. */
uint32_t rd_art_color(int c);

/* What a layout is made of. */
typedef struct {
    int  wood;      /* the board's planks: 0 oak, 1 cherry, 2 walnut      */
    bool steel;     /* steel lips and plates (else brass and turned wood) */
} rd_material_t;

rd_material_t rd_art_material(int layout);

/* Where things go on the canvas, in screen pixels. */
typedef struct {
    int   W, H;                 /* the canvas                               */
    int   fx0, fy0, fx1, fy1;   /* the board's field, inside its frame      */
    int   frame;                /* the frame's width                        */
    float s;                    /* design units to pixels (bead widths)     */
    rd_material_t mat;
} rd_view_t;

/* The board's place on a W*H screen (the app's layout: the header and the
 * moves above and below it upright, a column on the right lying down). */
void rd_art_view(rd_view_t *v, int W, int H);

/* The table and the board, rows [y0, y1) of a W*H RGB565 buffer. The wood
 * depends on the view's rectangles and its mat.wood only. */
void rd_art_wood(uint16_t *fb, const rd_view_t *v, int y0, int y1);

/* The tracks over the wood already in fb, rows [y0, y1). sg is the
 * geometry scaled to the screen. */
void rd_art_tracks(uint16_t *fb, const rd_view_t *v, const rd_geom_t *sg, int y0, int y1);

/* The plate radius of track t (0 if it has none): the free middle of a
 * wheel, inside its stripe. */
float rd_art_plate_radius(const rd_view_t *v, const rd_geom_t *sg, int t);
/* The knob's radius for a plate. */
int   rd_art_knob_radius(float plate_r);

/* A bead sprite: size*size RGB565A8, the bead's centre at (c, c) where
 * c = rd_art_bead_center(d). 'lifted' moves the shadow away and softens it:
 * the bead is off the board. 'shape' engraves a mark that tells the colour
 * without seeing it (a ring, a square, a triangle, a diamond, a cross). */
int   rd_art_bead_size(int d);
float rd_art_bead_center(int d);
void  rd_art_bead(uint8_t *out, int d, int color, bool lifted, bool shape);

/* The spokes of a turning plate: size*size RGB565A8, size = 2 * ceil(r) + 2,
 * centred: n engraved lines with a pin at the end of each, the first one
 * at the angle of slot 0 (phase slots from angle 0, clockwise). */
int  rd_art_spokes_size(float r);
void rd_art_spokes(uint8_t *out, float r, int n, float phase, int knob_r, bool steel);

/* The knob over the spokes, with its colour inlaid: size = 2*r + 8. */
int  rd_art_knob_size(int r);
void rd_art_knob(uint8_t *out, int r, int color, bool steel);

/* A five-pointed star, bevelled, side 'size', RGB565A8. */
void rd_art_star(uint8_t *out, int size, bool lit);

/* A layout in small (its tracks and its solved beads), size*size RGB565A8
 * over a transparent background. g in design units. */
void rd_art_thumb(uint8_t *out, int size, const rd_geom_t *g);

/* The box of a layout in design units, beads and stripes included. */
void rd_art_bounds(const rd_geom_t *g, float *x0, float *y0, float *x1, float *y1);

/* Scales g into sg so that it fits the view's field, centred, at most smax
 * pixels a design unit, and writes the scale to v->s. sg keeps g's slots,
 * cycles and goal; only the coordinates and the bead change. */
void rd_art_fit(const rd_geom_t *g, rd_view_t *v, rd_geom_t *sg, float smax);

#ifdef __cplusplus
}
#endif
