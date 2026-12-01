/*
 * GOLFITO - the app's state, shared by golfito.c (the life cycle, the
 * worker that plays and draws, the input) and gt_ui.c (the menus, the
 * panels over a game and the HUD's sprites).
 */
#pragma once

#include "lvgl.h"

#include "aos_app.h"
#include "aos_pad.h"
#include "aos_pad_menu.h"

#include "gt_bake.h"
#include "gt_course.h"
#include "gt_phys.h"
#include "gt_scene.h"

#define GT_PLAYERS   4
#define GT_BAR       100        /* the opaque bar on top */
#define GT_ID        "demo.golfito"

enum { ST_MENU = 0, ST_LOAD, ST_PLAY };
enum { SC_TITLE = 0, SC_COURSES, SC_HOW };
enum { PH_INTRO = 0, PH_AIM, PH_ROLL, PH_HOLED, PH_WAIT, PH_END };
enum { PN_NONE = 0, PN_PAUSE, PN_CARD, PN_END };
enum { JOB_NONE = 0, JOB_HOLE, JOB_THUMBS, JOB_TITLE };

/* an ARGB sprite LVGL draws and the worker lays over the frame */
typedef struct {
    uint32_t *px;               /* what LVGL draws */
    uint16_t *c16;              /* the same as RGB565 */
    uint8_t *a8;                /* and its alpha */
    int16_t *span;              /* each row's first and last+1 columns with something */
    int w, h;
    int x, y;                   /* where on the screen */
    bool ok;
    uint32_t gen;
    uint32_t ver;               /* drawn again this many times */
} gt_spr_t;

/* one of the panel's buffers, and the frame it holds */
typedef struct {
    uint16_t *buf;
    uint32_t flip;              /* our flip count when it was flipped */
    int camx, camy;
    uint32_t top;               /* the bar's version in it */
    uint32_t *mask;             /* the hash of what its frame drew in each tile over the picture (0: nothing) */
    bool ok;
} gt_pbuf_t;

enum { SPR_TOP = 0, SPR_BANNER, SPR_HINT, SPR_N };

typedef struct {
    char name[24];
    uint32_t col;
    int strokes[GT_HOLES_MAX];
    int total;
    bool holed;                 /* done with this hole */
    gt_ball_t ball;
} gt_player_t;

typedef struct {
    aos_app_t *self;
    lv_obj_t *root;
    int sw, sh;
    bool land;
    int rot;                    /* the screen's rotation, degrees */

    /* the picture on the screen when the worker cannot flip, and under panels */
    uint16_t *fb;
    uint16_t *own[3];           /* buffers of our own when the panel's cannot be had (the simulator) */
    gt_pbuf_t pb[3];
    uint32_t *rec;              /* the hash of what this frame draws in each tile */
    uint8_t *upd;               /* the tiles this frame writes */
    int tw, th;
    uint32_t flips;
    bool full_next;
    bool img_panel;             /* the picture is laid out as the panel */
    lv_obj_t *bar;              /* the progress while a hole is painted */
    volatile bool bake_busy;
    uint32_t perf_full, perf_tiles;
    lv_obj_t *canvas, *touch, *menu, *panel, *loading;
    lv_obj_t *spr_canvas;
    gt_spr_t spr[SPR_N];
    void *spr_mx;

    /* the hole */
    gt_hole_t hole;
    gt_world_t world;
    gt_baked_t bk;
    bool baked;
    uint8_t *img_mem;
    size_t img_cap;

    /* the menus' small pictures and the title's */
    uint16_t *thumb[GT_COURSES];
    int thumb_w, thumb_h;
    volatile uint8_t thumbs_ready;
    bool thumbs_asked;
    lv_image_dsc_t thumb_dsc[GT_COURSES];
    lv_obj_t *thumb_img[GT_COURSES];
    int title_course;

    /* the game */
    int state, screen, panel_kind;
    int course, hole_i, nholes;
    int nplayers, cur;
    gt_player_t pl[GT_PLAYERS];
    int phase;
    float phase_t;
    int last_result;            /* strokes - par of the hole just holed */
    bool hint_done;
    bool water_msg;

    /* the camera, in picture pixels */
    float camx, camy;
    float peek;                 /* looking at the cup instead of the ball */
    bool view_cup;

    /* aiming */
    bool drag;
    float dx0, dy0, dx1, dy1;   /* screen */
    float aim_ang, aim_pow;
    bool pad_aim;
    bool shoot;                 /* asked for by the finger or the pad */
    float shoot_ang, shoot_pow;
    float guide[6];
    int nguide;

    gt_fx_t fx;
    float anim;

    /* threads */
    void *mx;
    bool worker_on;
    volatile bool run;
    volatile int job;
    volatile bool job_done;
    bool flip_ok;
    uint32_t last_us;
    uint32_t frame_gen, frame_seen;

    /* messages the worker leaves for LVGL's thread */
    volatile int ask_panel;
    char banner[64], banner2[64];
    uint32_t banner_col;
    float banner_t;             /* seconds it has been up; < 0 none */
    volatile uint32_t banner_gen, banner_drawn;
    volatile uint32_t top_gen, top_drawn;

    /* the pad */
    aos_pad_t pad;
    aos_pad_menu_t pmenu;
    bool button_pause;

    /* the settings and the records */
    bool sound;
    bool guide_on;
    int players_pref;
    int best[GT_COURSES];
    int stars[GT_COURSES];
    int aces;

    /* what it costs */
    uint32_t perf_t0, perf_frames, perf_copy_us, perf_scene_us, perf_hud_us, perf_phys_us;

    lv_timer_t *timer, *sim_timer;
    bool closing;
} gt_app_t;

extern gt_app_t *gt_A;

/* gt_ui.c */
void gt_ui_build(gt_app_t *a);
void gt_ui_menu(gt_app_t *a, int screen);
void gt_ui_menu_free(gt_app_t *a);
void gt_ui_tick(gt_app_t *a);
void gt_ui_thumbs_ready(gt_app_t *a);
bool gt_ui_hud_init(gt_app_t *a);
void gt_ui_hud_free(gt_app_t *a);
void gt_ui_hud_update(gt_app_t *a);
void gt_ui_panel(gt_app_t *a, int kind);
void gt_ui_panel_close(gt_app_t *a);
int  gt_ui_stars(const gt_app_t *a, int total);

/* golfito.c */
void gt_play_start(gt_app_t *a, int course);
void gt_play_quit(gt_app_t *a);
void gt_play_hold(gt_app_t *a);
void gt_prefs_save(gt_app_t *a);
void gt_set_banner(gt_app_t *a, const char *l1, const char *l2, uint32_t col);
void gt_present_reset(gt_app_t *a);
