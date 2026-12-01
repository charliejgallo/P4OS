/*
 * GOLFITO - a hole as data, and the world the ball rolls in.
 *
 * A hole is a list of shapes (circles, capsules, rounded boxes, convex
 * polygons), each with an operation: floor adds to the green, a solid takes
 * from it and stands up as a block, a cut takes from it and leaves the
 * ground outside, and the zones (water, sand, ice, boost pads, bridges,
 * roofs, painted patches) mark what is already floor. On top go the height
 * operations (hills, bowls, terraces with their ramps, tilts, waves) and
 * the things that move or act (turnstiles, windmills, pendulums, sliders,
 * bumpers, magnets, portals).
 *
 * gt_world_build() turns that into grids: the signed distance to the wall
 * (2 units a cell, positive on the green), the material of each cell and
 * the height (4 units a cell). The physics (gt_phys.c) and the painter
 * (gt_bake.c) read the same grids, so what is drawn is what the ball feels.
 *
 * Units: one unit is one pixel upright. The ball's radius is 9.
 * Coordinates: x across the hole, y along it, growing down the screen
 * upright; the tee is usually low and the cup high.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define GT_BALL_R   9.0f
#define GT_CUP_R    14.0f
#define GT_CELL     2.0f        /* the distance and material grids */
#define GT_HCELL    4.0f        /* the height grid */
#define GT_MARGIN   48.0f       /* grid beyond the hole's box */
#define GT_SDF_CLAMP 48.0f

#define GT_MAX_SHAPES 96
#define GT_MAX_PTS    96
#define GT_MAX_HOPS   24
#define GT_MAX_OBJS   16

enum { GT_SH_CIRCLE = 0, GT_SH_CAPSULE, GT_SH_BOX, GT_SH_POLY };

enum {
    GT_OP_FLOOR = 0,  /* adds green */
    GT_OP_SOLID,      /* a raised block: wall all round */
    GT_OP_CUT,        /* not green, the ground around shows */
    GT_OP_WATER,      /* the hazard of the course (water, chocolate, void...) */
    GT_OP_SAND,
    GT_OP_ICE,        /* slick: little friction */
    GT_OP_BOOST,      /* pushes along its direction */
    GT_OP_BRIDGE,     /* green again over a hazard, in planks */
    GT_OP_ROOF,       /* drawn over the ball (a tunnel); the ball does not feel it */
    GT_OP_PAINT,      /* a patch of the green in another colour, only drawn */
    GT_OP_COUNT
};

/* the material grid: what the ball rolls on */
enum {
    GT_M_OUT = 0,     /* not green: wall, solid or ground */
    GT_M_FLOOR,
    GT_M_WATER,
    GT_M_SAND,
    GT_M_ICE,
    GT_M_BOOST,
    GT_M_BRIDGE,
    GT_M_SOLID,       /* inside a solid (for the painter); the ball never gets here */
};

typedef struct {
    uint8_t kind, op;
    uint8_t aux;      /* boost: which entry of boost_dir; paint: style */
    uint8_t _pad;
    float a[7];       /* circle x y r | capsule x0 y0 x1 y1 r | box cx cy hw hh ang rad |
                         poly first count */
    float bb[4];      /* bounding box x0 y0 x1 y1 */
} gt_shape_t;

enum { GT_H_HILL = 0, GT_H_TIER, GT_H_SLOPE, GT_H_WAVE };

typedef struct {
    uint8_t kind;
    int16_t shape;    /* tier, slope, wave: the region */
    float a[5];       /* hill: x y r amp | tier: height ramp | slope: nx ny grade ramp |
                         wave: nx ny amp wavelength ramp */
} gt_hop_t;

enum {
    GT_O_TURNSTILE = 0, /* x y len n speed thick phase */
    GT_O_WINDMILL,      /* x y halfwidth speed phase: four blades, a door they shut */
    GT_O_PENDULUM,      /* x y amp period bob phase axis(0 across, 1 along) */
    GT_O_SLIDER,        /* x0 y0 x1 y1 hw hh period phase */
    GT_O_BUMPER,        /* x y r */
    GT_O_MAGNET,        /* x y radius strength */
    GT_O_PORTAL,        /* x0 y0 x1 y1 turn(deg) */
};

typedef struct {
    uint8_t kind;
    float a[8];
} gt_obj_t;

typedef struct {
    float x, y;
} gt_pt_t;

typedef struct {
    const char *name;
    uint8_t par, theme, index;
    float w, l;                 /* the box the hole lives in, 0..w by 0..l */
    float tee_x, tee_y, cup_x, cup_y;
    int nsh, npts, nhop, nobj;
    gt_shape_t sh[GT_MAX_SHAPES];
    gt_pt_t pts[GT_MAX_PTS];
    gt_hop_t hop[GT_MAX_HOPS];
    gt_obj_t obj[GT_MAX_OBJS];
    float boost_dir[4][2];
    int nboost;
    uint32_t seed;              /* the decoration */
} gt_hole_t;

/* ---- building a hole (gt_holes.c uses these) ---- */
void gt_h_begin(gt_hole_t *h, const char *name, int par, float w, float l);
int  gt_circle(gt_hole_t *h, int op, float x, float y, float r);
int  gt_capsule(gt_hole_t *h, int op, float x0, float y0, float x1, float y1, float r);
int  gt_box(gt_hole_t *h, int op, float cx, float cy, float hw, float hh, float ang_deg, float rad);
int  gt_rect(gt_hole_t *h, int op, float x0, float y0, float x1, float y1);
int  gt_poly(gt_hole_t *h, int op, int n, const float *xy);
/* a corridor: capsules of radius r along the points */
void gt_path(gt_hole_t *h, int op, float r, int n, const float *xy);
/* a corridor along an arc, from a0 to a1 degrees (0 = +x, 90 = +y) */
void gt_arc(gt_hole_t *h, int op, float cx, float cy, float R, float a0, float a1, float r, int segs);
void gt_tee(gt_hole_t *h, float x, float y);
void gt_cup(gt_hole_t *h, float x, float y);
void gt_hill(gt_hole_t *h, float x, float y, float r, float amp);
void gt_tier(gt_hole_t *h, int shape, float height, float ramp);
void gt_slope(gt_hole_t *h, int shape, float nx, float ny, float grade, float ramp);
void gt_wave(gt_hole_t *h, int shape, float nx, float ny, float amp, float wl, float ramp);
void gt_boost(gt_hole_t *h, int shape, float dir_deg);
void gt_turnstile(gt_hole_t *h, float x, float y, float len, int n, float speed, float phase);
void gt_windmill(gt_hole_t *h, float x, float y, float halfw, float speed, float phase);
void gt_pendulum(gt_hole_t *h, float x, float y, float amp, float period, float bob, float phase, int along);
void gt_slider(gt_hole_t *h, float x0, float y0, float x1, float y1, float hw, float hh, float period, float phase);
void gt_bumper(gt_hole_t *h, float x, float y, float r);
void gt_magnet(gt_hole_t *h, float x, float y, float radius, float strength);
void gt_portal(gt_hole_t *h, float x0, float y0, float x1, float y1, float turn_deg);

/* the inside distance of a shape (positive inside) */
float gt_shape_sd(const gt_hole_t *h, const gt_shape_t *s, float x, float y);

/* ---- the courses (gt_holes.c) ---- */
#define GT_COURSES   6
#define GT_HOLES_MAX 9

int  gt_course_holes(int course);
bool gt_hole_make(int course, int hole, gt_hole_t *out);
int  gt_course_par(int course);

/* ---- the world ---- */
typedef struct {
    const gt_hole_t *h;
    int gw, gh;                 /* distance and material grid */
    float ox, oy;               /* course coordinate of cell (0,0)'s centre */
    int16_t *sdf;               /* x16 */
    uint8_t *mat;
    int hw, hh;
    float *hgt;
    float hmin, hmax;
    float t;                    /* the movers' clock, seconds */
    uint8_t bump_hit[GT_MAX_OBJS]; /* for the painter: a bumper was struck */
} gt_world_t;

bool  gt_world_build(gt_world_t *w, const gt_hole_t *h);
void  gt_world_free(gt_world_t *w);
float gt_world_sdf(const gt_world_t *w, float x, float y);
float gt_world_height(const gt_world_t *w, float x, float y);
void  gt_world_grad(const gt_world_t *w, float x, float y, float *gx, float *gy);
int   gt_world_mat(const gt_world_t *w, float x, float y);

/* where a mover is at the world's clock (for the painter and the physics) */
typedef struct {
    float x, y;                 /* centre (bob, slider, hub) */
    float ang;                  /* turnstile and windmill: blade angle */
    float vx, vy;               /* slider and bob velocity */
    float z;                    /* the pendulum bob's height above the floor */
    bool  shut;                 /* windmill: a blade is in the door */
} gt_mover_t;
void gt_mover_at(const gt_obj_t *o, float t, gt_mover_t *m);
