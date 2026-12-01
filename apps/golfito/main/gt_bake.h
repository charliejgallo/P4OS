/*
 * GOLFITO - painting a hole once, before it is played.
 *
 * The hole is seen from above and a little from the front: a point of the
 * course at (x, y) and height z shows at (x, y - z * GT_KPROJ) on the
 * screen. The painter builds a height and a colour for every pixel (the
 * green with its stripes and grain, the walls in the course's style, the
 * hazards, the ground around), lights it from the upper left with shadows,
 * and draws it column by column from the front to the back, so a higher
 * thing hides what stands behind it and shows its front face. Then the
 * props (palms, lollipops, pillars, antennas, tents, corals...) are drawn
 * over it, back to front, each with its shadow.
 *
 * The result is the hole's picture and a depth byte per pixel, plus lists
 * of points for what moves on it every frame (sparkles on the water, the
 * lights along the walls, torches, lamps).
 *
 * Upright the course runs up the screen; lying down it runs from left to
 * right (rot 1). The work goes in vertical stripes, half on each core.
 */
#pragma once

#include "gt_course.h"
#include "gt_draw.h"
#include "gt_theme.h"

#define GT_KPROJ 0.75f

typedef struct {
    int rot;                    /* 0 upright, 1 the course runs left to right */
    float s;                    /* pixels per unit */
    float ox, oy;
    float L;                    /* the hole's length */
    int vw, vh;                 /* the picture */
} gt_view_t;

static inline void gt_view_fwd(const gt_view_t *v, float cx, float cy, float *vx, float *vy)
{
    if (v->rot) {
        *vx = v->ox + (v->L - cy) * v->s;
        *vy = v->oy + cx * v->s;
    } else {
        *vx = v->ox + cx * v->s;
        *vy = v->oy + cy * v->s;
    }
}

static inline void gt_view_inv(const gt_view_t *v, float vx, float vy, float *cx, float *cy)
{
    float is = 1.0f / v->s;
    if (v->rot) {
        *cy = v->L - (vx - v->ox) * is;
        *cx = (vy - v->oy) * is;
    } else {
        *cx = (vx - v->ox) * is;
        *cy = (vy - v->oy) * is;
    }
}

/* the picture's size and where the hole sits in it, for a screen (sw, sh) */
void gt_view_make(gt_view_t *v, const gt_hole_t *h, int rot, float s, int sw, int sh);
/* a small picture of a whole course's hole, w x h, the course lying down */
void gt_view_thumb(gt_view_t *v, const gt_hole_t *h, int w, int hh);

#define GT_MAX_SPARK  420
#define GT_MAX_EDGE   220
#define GT_MAX_LIGHTS 48

enum { GT_L_TORCH = 0, GT_L_LAMP, GT_L_BEACON, GT_L_KELP, GT_L_VENT, GT_L_WHEEL, GT_L_PLANET };

typedef struct {
    int16_t x, y;               /* in the picture */
    uint8_t kind, size;
    uint16_t seed;
} gt_light_t;

typedef struct {
    gt_view_t v;
    gt_surf_t img;              /* the picture, with depth */
    /* for every frame */
    int nspark;
    int16_t spark[GT_MAX_SPARK][2];     /* picture points on the hazards' water */
    int nedge;
    int16_t edge[GT_MAX_EDGE][2];       /* picture points along the tops of the walls */
    int nlight;
    gt_light_t light[GT_MAX_LIGHTS];
    int nstar;
    int16_t star[GT_MAX_SPARK][2];      /* bright stars or bubbles on the ground */
    uint32_t ms_terrain, ms_props;
} gt_baked_t;

/* split: a way to run fn(arg, 0) and fn(arg, 1) on the two cores (false: ran nothing) */
typedef bool (*gt_split_fn)(void (*fn)(void *arg, int part), void *arg);

/* paints the hole into out->img (already allocated: px and dep for v.vw x v.vh,
 * mapped as the caller likes). Returns false without memory for the stripes. */
bool gt_bake(const gt_world_t *w, const gt_view_t *v, gt_baked_t *out, gt_split_fn split, bool props);

/* the noise table (shared with the frame painter) */
void  gt_noise_init(void);
float gt_noise(float x, float y);     /* 0..1, smooth, period 256 */
uint32_t gt_hash(uint32_t a);
