/*
 * EXPLORADOR - the app's state (rover.c: life cycle, the worker, frames,
 * hands).
 *
 * The style sample of Explorador (the folder and the id stay "rover"): a
 * rover with a turret on planets nobody has seen, drawn live in 3D by the
 * board the way Corsario draws its sea. Files:
 *   rv_world  the planets: the ground, the pools, the sky, the props
 *   rv_render the 3D: the ground in columns, the sky and its moons
 *   rv_mesh   the rover, the creatures and the props, of triangles
 *   rv_game   the drive: the rover, the turret, the shots, the creatures
 *   rv_fx     shots, dust, sparks, blasts, glows
 *   rv_hud    the stick, the cross and the instruments; rv_text its words
 */
#pragma once

#include "aos_app.h"
#include "aos_fonts.h"
#include "aos_gesture.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_pad.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include "rv_fx.h"
#include "rv_game.h"
#include "rv_hud.h"
#include "rv_mem.h"
#include "rv_mesh.h"
#include "rv_render.h"
#include "rv_text.h"
#include "rv_world.h"

#define RA_NF       3
#define RA_MAXW     512
#define RA_MAXH     288

enum { F_FREE = 0, F_BUSY, F_READY, F_SHOWN };
enum { R_NONE = 0, R_MOVE, R_AIM, R_BTN };

typedef struct {
    uint8_t id, role, btn;
} ra_finger_t;

typedef struct app_s {
    aos_app_t  *self;
    lv_obj_t   *root, *canvas, *tap, *load_box, *load_lbl, *load_bar, *pause_lbl;
    lv_timer_t *timer;
    int         SW, SH;
    bool        closing, worker_ok;
    /* frames */
    uint16_t   *fr_mem[RA_NF], *fr[RA_NF];
    int         fst[RA_NF], fw[RA_NF], fh[RA_NF];
    uint32_t    fseq[RA_NF], seq;
    int         shown;
    uint16_t   *cv_buf;
    int         ppa;
    int         W, H;
    /* the planet */
    rw_world_t  world;
    volatile int gen_req;           /* the planet asked for, -1 none */
    volatile int progress;
    volatile bool world_ok;
    int         wkind;
    volatile bool paused, hold;
    /* the drive: the worker's */
    rg_game_t   game;
    rm_list_t   tris;
    rf_list_t   fx;
    rvh_layout_t lay;
    rvh_state_t  hs;
    rvt_set_t    text;
    float       cam_yaw;
    bool        cam_ok;
    float       banner_t;
    float       drive_t;            /* seconds driven since the app opened */
    volatile bool hints_seen;       /* the words under the controls were shown once (ex_hints): never again, the pause says it */
    bool        showcase;
    int         cam_mode;           /* development: 0 behind, 1 low beside */
    volatile int view;              /* behind: 0 near and low, 1 far and high (Corsario's two) */
    float       cam_back, cam_up;   /* where the camera is now, going to the view's */
    /* the hands: LVGL's thread writes, the worker reads */
    volatile float in_thr, in_steer, in_ax, in_ay, in_turn;
    volatile bool  in_aim, in_fire, mv_on;
    volatile float mv_bx, mv_by;    /* the stick's base, frame px */
    volatile uint8_t btn_held;
    ra_finger_t    fing[AOS_TOUCH_MAX];
    uint32_t       raw_btn_ms, lv_btn_ms;
    uint32_t       pause_ms;        /* when the pause came: the touch that brought it does not close it */
    aos_pad_t      pad;
    uint8_t        keys_prev[8];
    int            nkeys_prev;
    bool           boot_press;
    bool           dev_auto;
    /* the measurement */
    uint32_t perf_t0, perf_frames, perf_presents;
    uint64_t perf_obj_us, perf_fx_us, perf_pre_us, perf_step_us, perf_wait_us;
    uint64_t perf_frame_us, perf_ground_us, perf_over_us, perf_hud_us, perf_present_us, perf_samples, perf_lines;
    uint64_t perf_tris, perf_objs;
    volatile int fps10;
} app_t;
