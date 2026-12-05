/*
 * CORSARIO - the ships: made of triangles by code and drawn over the world,
 * far first.
 *
 * Three hulls: a sloop (one mast), a brig (two; the player's) and a galleon
 * (three). The hull is rings of stations from the transom to the stem, with
 * a painted wale and its gun ports, bulwarks, a deck, the quarterdeck at the
 * stern with its lanterns. The rig is made each frame: the yards braced to
 * the wind, the square sails bellied by it (or flapping, head to wind) and
 * reefed as they are set, a jib, the flag streaming downwind.
 *
 * Triangles are cut at the near plane (the deck's camera stands inside the
 * ship) and each is hidden where the world was nearer (prr_occ).
 */
#pragma once

#include "pr_render.h"

#include <stdbool.h>
#include <stdint.h>

enum { PB_SLOOP = 0, PB_BRIG, PB_GALLEON, PB_CLASSES };

typedef struct {
    float    p[3];              /* the waterline's middle, metres */
    float    f[3], r[3], u[3];  /* forward, right, up */
    int      cls;
    uint32_t hull, paint, sail; /* 0xRRGGBB */
    float    sail_set;          /* 0 furled .. 1 all set */
    float    trim;              /* the yards' angle from square, radians (+: their right end forward) */
    float    fill;              /* how the wind bellies them, 0..1 */
    float    flutter;           /* 0..1: head to wind, they flap */
    float    flag_a;            /* where the flag streams, radians in the ship's frame from forward, left + */
    float    t;                 /* seconds */
    float    damage;            /* 0..1 */
    int      guns;              /* ports a side */
    bool     lanterns;          /* lit (at night) */
    bool     ghost;             /* pale see-through sails */
} pb_pose_t;

#define PB_MAXT 600

typedef struct {
    float    x[3], y[3];
    float    depth;
    uint16_t col;
    uint8_t  alpha;             /* 32 solid */
    int8_t   occ;               /* the occlusion slice, -1 none */
} pb_tri_t;

typedef struct {
    pb_tri_t t[PB_MAXT];
    uint16_t ord[PB_MAXT];      /* far first */
    int      n;
    float    depth;             /* the ship's, for the order between ships */
    bool     on;
} pb_draw_t;

void  prb_build(void);
/* The pose into screen triangles, far first */
void  prb_prepare(pb_draw_t *d, const pb_pose_t *pose, const pr_proj_t *p, const float sun[3], uint32_t amb_rgb,
                  bool night);
/* the fog the ships fade into, as the world's (call when the world changes) */
void  prb_fog(uint32_t fog_rgb, float near, float far);
/* Rows y0..y1-1 */
void  prb_draw(const pb_draw_t *d, uint16_t *out, int W, int H, int y0, int y1);

/* A flat triangle on rows y0..y1-1, alpha 32 solid; occ (may be NULL): a
 * pixel at or below occ[x] is covered */
void  prb_fill(uint16_t *out, int W, int y0, int y1, const float *xs, const float *ys, uint16_t col, int alpha,
               const int16_t *occ);

/* What the rest of the game needs of a hull: its length and beam, metres,
 * where its gun ports are (starboard; port mirrors y) and its masts' tops */
float prb_length(int cls);
float prb_beam(int cls);
int   prb_ports(int cls, int guns, float out[][3]);
int   prb_masts(int cls, float out[][3]);
/* the stern's lanterns, ship-local */
void  prb_lanterns(int cls, float out[2][3]);
