/*
 * GOLFITO - what is drawn every frame over the hole's picture.
 *
 * The life of each course (gulls and crabs, bubbles, fireflies and torch
 * flames, twinkling stars and beacons, the fair's bulbs, its big wheel and
 * fireworks, fish and kelp), the sparkle on the water, the moving things
 * (turnstiles, windmill blades, pendulums, sliders) and the ones that glow
 * (bumpers when struck, magnets, portals, boost pads), the flag, the
 * balls with their shadows and trail, the aim, and the particles (splash,
 * sand, confetti). All of it is a function of the clocks and of the hole's
 * seed, so nothing has to be remembered from one frame to the next but the
 * particles.
 */
#pragma once

#include "gt_bake.h"
#include "gt_course.h"
#include "gt_draw.h"
#include "gt_theme.h"

#define GT_MAX_PART  160
#define GT_TRAIL     14

enum { GT_P_DOT = 0, GT_P_DROP, GT_P_CONF, GT_P_STAR, GT_P_RING, GT_P_FW };

typedef struct {
    float x, y, z, vx, vy, vz;  /* picture pixels, z up */
    float life, age;
    uint32_t col;
    uint8_t kind, size;
} gt_part_t;

typedef struct {
    float x, y;                 /* course units */
    float z;                    /* floor height under it */
    float vx, vy, roll;
    float cup_t;
    uint32_t col;
    uint8_t state, show;
    uint8_t dim;                /* not the one playing: smaller, softer */
} gt_ballview_t;

typedef struct {
    gt_part_t p[GT_MAX_PART];
    int n;
    uint32_t rng;
    float trail[GT_TRAIL][2];   /* picture pixels, the newest first */
    int ntrail;
    float bump_flash[GT_MAX_OBJS];
    float portal_flash;
    int fw_slot;
} gt_fx_t;

typedef struct {
    const gt_world_t *w;
    const gt_baked_t *bk;
    const gt_theme_t *th;
    float t;                    /* the movers' clock */
    float anim;                 /* the scenery's clock */
    int camx, camy;             /* the picture's pixel at the screen's top left */
    gt_surf_t *dst;             /* the screen */
    int clip_top;               /* nothing is drawn above this row (the bar) */
    int nball;
    gt_ballview_t ball[4];
    int active;
    bool aiming;
    float aim_ang, aim_pow;
    float guide[6];
    int nguide;
    bool finger;
    float fx_, fy_;             /* the finger on the screen while aiming */
    gt_fx_t *fx;
    float cup_glow;             /* 0..1 after holing out */
} gt_frame_t;

/* course point to picture point (at height z units above the floor 0) */
void gt_scene_proj(const gt_baked_t *bk, float cx, float cy, float z, float *px, float *py);

void gt_scene_draw(gt_frame_t *f);

/* the static part of the moving things, into the picture (after the props) */
void gt_scene_bake_objects(const gt_world_t *w, gt_baked_t *bk);

/* particles, in picture pixels */
void gt_fx_reset(gt_fx_t *fx);
void gt_fx_step(gt_fx_t *fx, float dt);
void gt_fx_splash(gt_fx_t *fx, float x, float y, uint32_t col, int n);
void gt_fx_puff(gt_fx_t *fx, float x, float y, uint32_t col, int n);
void gt_fx_confetti(gt_fx_t *fx, float x, float y, int n);
void gt_fx_stars(gt_fx_t *fx, float x, float y, uint32_t col, int n);
void gt_fx_ring(gt_fx_t *fx, float x, float y, uint32_t col);
void gt_fx_trail(gt_fx_t *fx, float x, float y, bool moving);
/* the fair's fireworks: spawned here, never while drawing (a frame is drawn twice) */
void gt_fx_fireworks(gt_fx_t *fx, uint32_t seed, float t, int camx, int camy, int sw, int sh);
