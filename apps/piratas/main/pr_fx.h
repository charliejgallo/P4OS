/*
 * CORSARIO - what is drawn besides the world and the ships: the wakes and
 * the foam round the hulls (on the water, under the ships), the smoke of
 * the guns, the spray of the shots, the splinters and the fires, the
 * cannonballs, the lanterns' glow (over them), and the rain.
 *
 * The worker fills a list each frame (prf_begin .. the adds), the two
 * cores draw it a band of rows each: first the water's layer, then the
 * ships, then the air's.
 */
#pragma once

#include "pr_render.h"
#include "pr_sea.h"

#include <stdbool.h>
#include <stdint.h>

#define PF_TRAIL 40
#define PF_PARTS 260

typedef struct {
    float x[PF_TRAIL], y[PF_TRAIL];
    float age[PF_TRAIL];
    float w[PF_TRAIL];          /* the ship's half beam when it passed */
    float v[PF_TRAIL];          /* its speed */
    int   head, n;
    float lx, ly;               /* where the last point was dropped */
} pf_trail_t;

enum { PF_SMOKE = 0, PF_SPRAY, PF_SPLINTER, PF_FIRE, PF_FLASH };

typedef struct {
    float p[3], v[3];
    float life, max;
    float size;
    uint8_t kind;
} pf_part_t;

typedef struct {
    float   x[3], y[3];
    float   depth;
    uint16_t col;
    uint8_t alpha;
    int8_t  occ;
} pf_tri_t;

typedef struct {
    float   x, y, r;
    float   depth;
    uint16_t col;
    uint8_t alpha;
    uint8_t soft;               /* a glow: fades out from the middle */
    int8_t  occ;
} pf_disc_t;

#define PF_MAXT 700
#define PF_MAXD 420

typedef struct {
    pf_tri_t  t[PF_MAXT];
    uint16_t  ord_t[PF_MAXT];   /* the water's layer far first */
    int       nt;
    pf_disc_t d[PF_MAXD];
    uint16_t  ord_d[PF_MAXD];   /* far first */
    int       nd;
    int       water_t;          /* the first nt are the water's layer */
    /* the rain */
    bool      rain;
    float     rain_t;
    uint16_t  rain_col;
} pf_list_t;

typedef struct {
    pf_part_t p[PF_PARTS];
    int       n;
    uint32_t  rng;
} pf_parts_t;

/* The trails */
void prf_trail_reset(pf_trail_t *tr);
void prf_trail_step(pf_trail_t *tr, float x, float y, float halfbeam, float v, float dt);

/* The particles */
void prf_parts_reset(pf_parts_t *ps);
void prf_parts_step(pf_parts_t *ps, float wl, float dt);
void prf_add(pf_parts_t *ps, int kind, const float p[3], const float v[3], float life, float size);
/* a burst: n of a kind round p, spread metres, speed m/s */
void prf_burst(pf_parts_t *ps, int kind, const float p[3], int n, float spread, float speed, float life, float size);
float prf_rand(pf_parts_t *ps);     /* 0..1 */

/* The frame's list */
void prf_begin(pf_list_t *l);
void prf_wake(pf_list_t *l, const pr_proj_t *p, const ps_sea_t *sea, float wl, const pf_trail_t *tr, float t,
              uint16_t foam);
/* the foam round a hull at the waterline (x, y, heading, length, beam, speed) */
void prf_hull_foam(pf_list_t *l, const pr_proj_t *p, const ps_sea_t *sea, float wl, float x, float y, float yaw,
                   float len, float beam, float v, float t, uint16_t foam);
void prf_end_water(pf_list_t *l);
void prf_parts(pf_list_t *l, const pr_proj_t *p, const pf_parts_t *ps, bool night);
/* one disc in the world (a cannonball, a lantern's glow, a buoy's light) */
void prf_disc(pf_list_t *l, const pr_proj_t *p, const float q[3], float radius, uint16_t col, int alpha, bool soft,
              float min_px);
/* a flat quad on the water, its corners in the world (a buoy's ring, a target's circle) */
void prf_ring(pf_list_t *l, const pr_proj_t *p, float x, float y, float z, float r, float w, uint16_t col, int alpha);
/* a column of light standing on the water, facing the eye (a buoy, a cove, a port) */
void prf_beam(pf_list_t *l, const pr_proj_t *p, float x, float y, float z0, float z1, float half, uint16_t col, int alpha);
void prf_rain(pf_list_t *l, float t, uint16_t col);

/* sorts the discs far first; after the last add */
void prf_finish(pf_list_t *l);

void prf_draw_water(const pf_list_t *l, uint16_t *out, int W, int H, int y0, int y1);
void prf_draw_air(const pf_list_t *l, uint16_t *out, int W, int H, int y0, int y1);
