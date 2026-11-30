/*
 * PUENTES - what the app's files share: its state and the calls between them
 *
 *   puentes.c   life cycle, the worker that draws, the physics' thread, frames
 *   pu_ui.c     the screens: title, levels, the builder's and the test's bars, the verdict
 *   pu_input.c  fingers and the gamepad, the camera
 *   pu_save.c   progress and the bridges on the card
 *   pu_snd.c    the sounds, made here
 */
#pragma once

#include "aos_app.h"
#include "aos_fonts.h"
#include "aos_gesture.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_pad.h"
#include "aos_pad_menu.h"
#include "aos_theme.h"
#include "aos_ui.h"
#include "lvgl.h"

#include "pu_draw.h"
#include "pu_phys.h"
#include "pu_snd.h"

#include <stdbool.h>
#include <stdint.h>

#define PU_TAG    "puentes"
#define PU_UNDO   40

enum { SC_TITLE = 0, SC_LEVELS, SC_EDIT, SC_TEST };
enum { JOB_IDLE = 0, JOB_RENDER, JOB_DONE };

typedef struct {
    uint32_t magic;
    int32_t  best[PU_LEVELS];       /* the cheapest bridge that passed, 0: never */
    uint8_t  stars[PU_LEVELS];
    uint8_t  sound;
    uint8_t  world;                 /* the place last looked at */
    uint8_t  fine;                  /* the half-metre grid */
    uint8_t  stress;                /* forces shown while testing */
    uint8_t  hint;                  /* the builder's first hint was shown */
} pu_save_t;

typedef struct {
    int x0, y0, x1, y1;             /* empty when x0 >= x1 */
} pu_box_t;

typedef struct app_s {
    aos_app_t *self;
    lv_obj_t  *root;
    int        W, H;
    bool       closing;

    /* the picture: two buffers the canvas shows by turns, the landscape */
    lv_obj_t  *canvas;
    uint16_t  *fb[2], *bg;
    int        shown;
    pu_box_t   stale[2];            /* what each buffer has that the next frame must cover */
    pu_box_t   last;                /* what changed in the frame on screen */
    volatile int job;
    bool       worker_ok;
    pu_view_t  req;                 /* the frame being drawn */
    pu_design_t req_des;
    pu_sim_t  *vsim;                /* the physics as the frame shows it */
    bool       req_bg;              /* the landscape is drawn again first */
    pu_box_t   req_box;             /* what changes on screen */
    int        target;
    bool       dirty, bg_dirty;
    uint32_t   draw_us, bg_us;

    /* the physics, in a thread of its own */
    pu_sim_t  *sim;
    void      *mtx;
    volatile bool ph_run, ph_stop, ph_alive;
    volatile float speed;           /* 1, 2 or 0.25 */
    uint32_t   ph_us, ph_steps;     /* what the steps cost, for the log */

    /* the game */
    int        screen;
    int        level;
    const pu_level_t *L;
    pu_terrain_t ter;
    pu_design_t des;
    pu_design_t *undo;              /* PU_UNDO of them */
    int        nundo;
    int        mat;
    bool       del_mode;
    bool       follow;
    int        result;              /* the test's verdict shown: PU_RUN while not */
    bool       result_up;
    float      test_t0;             /* when the verdict came */
    uint32_t   seen_breaks, seen_splash;
    bool       demo;                /* the title's bridge */
    pu_save_t  save;

    /* the camera */
    pu_cam_t   cam;
    float      cam_tx, cam_ty, cam_ts;     /* where it eases to (follow) */
    int        top_h, bot_h;               /* the bars' heights */

    /* the finger and the pad */
    bool       dragging, panning;
    int        dgx0, dgy0, dgx1, dgy1;
    bool       dbad;
    float      fx, fy;                     /* the finger, screen */
    int        hl_beam, hl_node;
    aos_pad_t  pad;
    aos_pad_menu_t pmenu;
    bool       cursor_on;
    float      curx, cury;                 /* half metres */
    bool       pad_drag;                   /* A started a beam at the cursor */
    uint32_t   last_ms;

    /* the widgets */
    lv_obj_t  *touch;
    lv_obj_t  *ui;
    lv_obj_t  *l_cost, *l_title, *l_status, *l_len, *l_speed, *l_legend;
    lv_obj_t  *b_mat[PU_MATS], *b_del, *b_grid, *b_test, *b_undo;
    lv_obj_t  *b_speed, *b_stress, *b_follow, *b_edit;
    lv_obj_t  *panel;
    lv_obj_t  *menu_items[AOS_PAD_MENU_MAX];
    int        n_menu;
    lv_timer_t *timer;
    uint32_t   perf_t0, perf_frames, perf_draw, perf_bg;
} app_t;

/* puentes.c */
void pua_redraw(app_t *a, bool landscape_too);
void pua_test_start(app_t *a);
void pua_test_stop(app_t *a);
void pua_sim_lock(app_t *a);
void pua_sim_unlock(app_t *a);
void pua_level_open(app_t *a, int level);
void pua_cam_fit(app_t *a);
void pua_demo(app_t *a);

/* pu_ui.c */
void pui_screen(app_t *a, int screen);
void pui_edit_refresh(app_t *a);
void pui_test_tick(app_t *a);
void pui_result(app_t *a, int state, int why);
void pui_pad(app_t *a);
lv_obj_t *pui_button(lv_obj_t *parent, const char *txt, uint32_t rgb, int w, int h, lv_event_cb_t cb, void *ud);
void pui_stars_init(void);
void pui_free(void);

/* pu_input.c */
void pin_attach(app_t *a);
void pin_pad_game(app_t *a);
void pin_undo_push(app_t *a);
void pin_undo(app_t *a);

/* pu_save.c */
void pus_load(pu_save_t *s);
void pus_store(const pu_save_t *s);
bool pus_design_load(int level, pu_design_t *d, const pu_terrain_t *t);
void pus_design_store(int level, const pu_design_t *d);
bool pus_unlocked(const pu_save_t *s, int level);

/* PSRAM first */
void *pu_alloc(size_t n);
void  pu_free(void *p);
