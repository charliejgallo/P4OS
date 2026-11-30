/*
 * PUENTES - the picture: the landscape of each place, the bridge, what
 * crosses it. No HAL: it draws into a buffer it is given.
 *
 * The landscape (sky, mountains, water, the banks, the anchors and, while
 * building, the grid) only changes with the camera, so it is drawn into a
 * background of its own; a frame copies the background into the part of
 * the screen that changed and draws the bridge, the vehicles and the rest
 * over it.
 */
#pragma once

#include "pu_gfx.h"
#include "pu_phys.h"

typedef struct {
    float cx, cy;       /* the world point at the screen's centre */
    float s;            /* pixels a metre */
    int   W, H;
} pu_cam_t;

static inline float pu_sx(const pu_cam_t *c, float x) { return c->W * 0.5f + (x - c->cx) * c->s; }
static inline float pu_sy(const pu_cam_t *c, float y) { return c->H * 0.5f - (y - c->cy) * c->s; }
static inline float pu_wx(const pu_cam_t *c, float sx) { return c->cx + (sx - c->W * 0.5f) / c->s; }
static inline float pu_wy(const pu_cam_t *c, float sy) { return c->cy - (sy - c->H * 0.5f) / c->s; }

enum { PU_VIEW_EDIT = 0, PU_VIEW_TEST, PU_VIEW_TITLE };

typedef struct {
    int      mode;
    pu_cam_t cam;
    const pu_level_t *L;
    const pu_terrain_t *ter;
    bool     grid, fine;        /* edit: the grid's dots, every half metre */
    bool     stress;            /* test: the beams in the colours of their force */
    /* edit: the bridge, the beam being drawn, the joystick's cursor */
    const pu_design_t *des;
    bool     drag;
    int      dmat;
    int      dgx0, dgy0, dgx1, dgy1;
    bool     dbad;
    int      hl_beam, hl_node;  /* highlighted (delete mode), -1 none */
    bool     del_mode;
    bool     cursor;
    float    curx, cury;        /* half metres */
    /* test: the physics as it was */
    const pu_sim_t *sim;
    float    t;                 /* seconds, for the water and the weather */
} pu_view_t;

void pu_draw_init(void);
/* The landscape for this camera into bg (W x H) */
void pu_draw_bg(const pu_view_t *v, const pu_tgt_t *t);
/* What moves over it, clipped to t's box */
void pu_draw_fg(const pu_view_t *v, const pu_tgt_t *t);
/* The box (screen) that what moves covers now; false if nothing */
bool pu_draw_fg_box(const pu_view_t *v, int *x0, int *y0, int *x1, int *y1);
/* The colour a world is known by (the menus) */
uint32_t pu_world_rgb(int world);
