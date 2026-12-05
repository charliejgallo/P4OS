/*
 * EXPLORADOR - everything made of triangles: the rover, the creatures, the
 * props the height map cannot hold. Each is built by code every frame in
 * its own space (x forward, y right, z up, metres, its foot at z = 0) with
 * its animation in it (the wheels turning and steering, the turret, the
 * legs walking), placed in the world, lit by the sun, fogged, cut at the
 * near plane and added to one list for the frame. The list is put in order
 * far first once (rvr_order_far) and both cores draw it, a band of rows
 * each, hidden where the ground was nearer (rvr_occ).
 */
#pragma once

#include "rv_render.h"

#include <stdbool.h>
#include <stdint.h>

enum {
    RM_ROVER = 0,
    RM_MARTIAN,     /* green, a silver suit, a bubble helmet, a ray gun */
    RM_ROBOT,       /* a walker of three metres, a cannon for an arm */
    RM_SPIDER,      /* six metres across */
    RM_SAUCER,      /* a flying saucer, hovering */
    RM_MUSHROOM,    /* the props: rw_prop_t's kinds after these */
    RM_CRYSTAL,
    RM_SPIRE,
    RM_BOULDER,
    RM_TRUCK,       /* the missions' things: the escort's six wheeled truck */
    RM_ANTENNA,     /* the antenna to defend */
    RM_ASTRONAUT,   /* stranded, waving */
    RM_PICKUP,      /* var 0 a crystal, 1 a repair box */
    RM_LANDER,      /* the ship the rescued go to, the free drive's base */
    RM_WORM,        /* the worm under the sand (var 1: under the lava) */
    RM_KINDS
};

/* the creatures' variants (rm_pose_t.var) */
enum { RM_V_PLAIN = 0, RM_V_BOSS = 1, RM_V_SMALL = 2 };     /* robot 2 is the forge's, not small */

typedef struct {
    int      kind;
    float    p[3];              /* its foot, metres */
    float    f[3], r[3], u[3];  /* forward, right, up */
    float    t;                 /* seconds, for what moves by itself */
    float    gait;              /* the walk's phase, radians */
    float    stride;            /* how far the steps go, 0 standing */
    float    size;              /* a prop's height */
    int      var;               /* a prop's or a creature's variant */
    float    scale;             /* 0 or 1: as built; a boss is bigger, a spiderling smaller */
    float    emerge;            /* the worm: 0 under the ground .. 1 risen */
    uint32_t paint, trim;       /* the rover's colours, 0xRRGGBB */
    uint32_t rim, flag, glow;   /* its rims, its pennant, its guns' light */
    bool     lightbar;
    float    aim_yaw;           /* the turret, from forward, left + */
    float    aim_pitch;         /* the barrels, up + */
    float    steer;             /* the front wheels, left + */
    float    roll;              /* the wheels' turn, radians */
    float    wheel_z[4];        /* each wheel's lift on its spring: fl, fr, rl, rr */
    float    hurt;              /* 0..1: a hit makes it flash */
    float    muzzle;            /* 0..1: the gun has just fired */
    bool     lights;            /* the lamps on */
} rm_pose_t;

typedef struct {
    float    x[3], y[3];
    float    depth;
    uint16_t col;
    uint8_t  alpha;             /* 32 solid */
    int8_t   occ;               /* the occlusion slice, -1 none */
    int16_t  ya, yb;            /* the rows it covers: a band that misses them skips it at once */
} rm_tri_t;

#define RM_LIST_MAX RV_ORDER_MAX

typedef struct {
    rm_tri_t *t;                /* RM_LIST_MAX, in PSRAM */
    uint16_t *ord;
    int       n;
    int       objects;
} rm_list_t;

bool  rvm_list_alloc(rm_list_t *l);
void  rvm_list_free(rm_list_t *l);
void  rvm_begin(rm_list_t *l);
/* the fog things fade into, as the world's (call when the world changes) */
void  rvm_fog(uint32_t fog_rgb, float near, float far);
/* One thing into the list; false if it is out of sight */
bool  rvm_add(rm_list_t *l, const rm_pose_t *pose, const rv_proj_t *p, const float sun[3], uint32_t amb_rgb, bool night);
/* the order, after the last add */
void  rvm_finish(rm_list_t *l);
/* Rows y0..y1-1 */
void  rvm_draw(const rm_list_t *l, uint16_t *out, int W, int H, int y0, int y1);
/* the props' meshes are built once, at height 1, and kept (PSRAM); let go */
void  rvm_cache_free(void);
/* the pixels the triangles covered since the last reset (both cores) */
extern volatile uint32_t rvm_tri_px;

/* A flat triangle on rows y0..y1-1, alpha 32 solid; occ (may be NULL): a
 * pixel at or below occ[x] is covered */
void  rvm_fill(uint16_t *out, int W, int y0, int y1, const float *xs, const float *ys, uint16_t col, int alpha,
               const int16_t *occ);

/* Where the rover's barrels end, in its own space, for the shots */
void  rvm_muzzle(const rm_pose_t *pose, float out[2][3]);
/* how tall a creature stands (where shots hit it), metres */
float rvm_height(int kind);
