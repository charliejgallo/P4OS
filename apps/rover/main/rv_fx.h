/*
 * EXPLORADOR - what is drawn besides the planet and the things of triangles:
 * the shots (streaks of light), the dust the wheels throw, the sparks, the
 * smoke and the fire of a blast, the glows of lamps and muzzles.
 *
 * Corsario's list: the worker fills it each frame (rvf_begin .. the adds),
 * the two cores draw it a band of rows each, over the triangles.
 */
#pragma once

#include "rv_render.h"
#include "rv_world.h"

#include <stdbool.h>
#include <stdint.h>

#define RF_PARTS 320

enum { RF_DUST = 0, RF_SMOKE, RF_SPARK, RF_FIRE, RF_FLASH, RF_GOO, RF_DEBRIS };

typedef struct {
    float p[3], v[3];
    float life, max;
    float size;
    uint16_t col;
    uint8_t kind;
} rf_part_t;

typedef struct {
    rf_part_t p[RF_PARTS];
    int       n;
    uint32_t  rng;
} rf_parts_t;

typedef struct {
    float    x[3], y[3];
    float    depth;
    uint16_t col;
    uint8_t  alpha;
    int8_t   occ;
} rf_tri_t;

typedef struct {
    float    x, y, r;
    float    depth;
    uint16_t col;
    uint8_t  alpha;
    uint8_t  soft;              /* a glow: fades out from the middle */
    int8_t   occ;
} rf_disc_t;

#define RF_MAXT 400
#define RF_MAXD 520

typedef struct {
    rf_tri_t  t[RF_MAXT];
    int       nt;
    rf_disc_t d[RF_MAXD];
    uint16_t  ord_d[RF_MAXD];   /* far first */
    int       nd;
} rf_list_t;

/* The particles */
void  rvf_parts_reset(rf_parts_t *ps);
void  rvf_parts_step(rf_parts_t *ps, const rw_world_t *w, float dt);
void  rvf_add(rf_parts_t *ps, int kind, const float p[3], const float v[3], float life, float size, uint16_t col);
/* a burst: n of a kind round p, spread metres, speed m/s */
void  rvf_burst(rf_parts_t *ps, int kind, const float p[3], int n, float spread, float speed, float life, float size,
                uint16_t col);
float rvf_rand(rf_parts_t *ps);     /* 0..1 */

/* The frame's list */
void rvf_begin(rf_list_t *l);
void rvf_parts(rf_list_t *l, const rv_proj_t *p, const rf_parts_t *ps);
/* one disc in the world (a lamp's glow, a bolt's head) */
void rvf_disc(rf_list_t *l, const rv_proj_t *p, const float q[3], float radius, uint16_t col, int alpha, bool soft,
              float min_px);
/* a streak from a to b, half as wide as half metres (a shot) */
void rvf_streak(rf_list_t *l, const rv_proj_t *p, const float a[3], const float b[3], float half, uint16_t col, int alpha);
/* a flat ring on the ground (a target, a waypoint) */
void rvf_ring(rf_list_t *l, const rv_proj_t *p, float x, float y, float z, float r, float w, uint16_t col, int alpha);
/* a column of light standing on the ground, facing the eye (a beacon, the base) */
void rvf_beam(rf_list_t *l, const rv_proj_t *p, float x, float y, float z0, float z1, float half, uint16_t col, int alpha);
/* sorts the discs far first; after the last add */
void rvf_finish(rf_list_t *l);

void rvf_draw(const rf_list_t *l, uint16_t *out, int W, int H, int y0, int y1);
/* the pixels the discs covered since the last reset (both cores) */
extern volatile uint32_t rvf_disc_px;
