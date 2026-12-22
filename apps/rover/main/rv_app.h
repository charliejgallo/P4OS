/*
 * EXPLORADOR - the app's state, shared by its core (rover.c: life cycle,
 * the worker, frames, hands, sound) and its screens (rv_menu.c). The folder
 * and the id stay "rover", as Corsario's stay "piratas".
 *
 * A rover with a turret on five planets nobody has seen, drawn live in 3D
 * by the board the way Corsario draws its sea. Files:
 *   rv_world  the planets: the ground, the pools, the sky, the props
 *   rv_render the 3D: the ground in columns, the sky and its moons
 *   rv_mesh   the rover, the creatures, the props, of triangles
 *   rv_game   the drive: the rover, the turret, the shots, the creatures,
 *             the missions, the upgrades, what is kept
 *   rv_fx     shots, dust, sparks, blasts, glows, beacons
 *   rv_hud    the stick, the cross and the instruments; rv_text its words
 *   rv_snd    the engine, the wind and the cues
 *   rv_menu   the menus, the garage, the pause, the results, the base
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

#include "rv_fx.h"
#include "rv_game.h"
#include "rv_hud.h"
#include "rv_mem.h"
#include "rv_mesh.h"
#include "rv_render.h"
#include "rv_snd.h"
#include "rv_text.h"
#include "rv_world.h"

#define RA_NF        3
#define RA_MAXW      640
#define RA_MAXH      360
#define RA_QUALITIES 3

enum { RA_MENU = 0, RA_DRIVE, RA_PAUSE, RA_RESULT, RA_BASE };
enum { F_FREE = 0, F_BUSY, F_READY, F_SHOWN };
enum { R_NONE = 0, R_MOVE, R_AIM, R_BTN };
enum { RN_MAIN = 0, RN_MISSIONS, RN_FREE, RN_GARAGE, RN_SETTINGS, RN_PAUSE, RN_HELP, RN_RESULT, RN_BASE, RN_NONE };

typedef struct {
    uint8_t id, role, btn;
} ra_finger_t;

typedef struct {
    bool sound;
    int  quality;               /* 0 fast, 1 normal, 2 fine */
    bool fps;
} ra_cfg_t;

typedef struct app_s {
    aos_app_t  *self;
    lv_obj_t   *root, *canvas, *tap, *ui, *load_box, *load_lbl, *load_bar;
    lv_timer_t *timer;
    int         SW, SH;
    bool        closing, worker_ok;
    int         state;              /* RA_* */
    int         screen;             /* RN_* */
    /* frames */
    uint16_t   *fr_mem[RA_NF], *fr[RA_NF];
    int         fst[RA_NF], fw[RA_NF], fh[RA_NF];
    bool        fstill[RA_NF];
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
    /* what the worker is asked */
    volatile int start_req;
    volatile int still_req;
    volatile bool driving, paused, hold;
    volatile bool garage_view;      /* the menus' still frame: the rover close, for the garage */
    volatile bool repair_req;
    int         mission;            /* -1 free */
    /* the drive: the worker's */
    rg_game_t   game;
    rm_list_t   tris;
    uint16_t    near[RW_PROPS];     /* the props about the camera (near_props) */
    int         nnear;
    float       near_x, near_y;
    bool        near_ok;
    rf_list_t   fx;
    rvh_layout_t lay;
    rvh_state_t  hs;
    bool        hud_on;
    rvt_set_t    text;
    float       cam_yaw;
    bool        cam_ok;
    float       intro_t;
    float       drive_t;            /* seconds driven since the app opened */
    volatile bool hints_seen;       /* the words under the controls were shown once (ex_hints): never again, the pause says it */
    bool        showcase;
    int         cam_mode;           /* development: 0 behind, 1 low beside */
    volatile int view;              /* behind: 0 near and low, 1 far and high (Corsario's two) */
    float       cam_back, cam_up;   /* where the camera is now, going to the view's */
    volatile uint32_t events;
    volatile bool at_base;
    /* the hands: LVGL's thread writes, the worker reads */
    volatile float in_thr, in_steer, in_ax, in_ay, in_turn;
    volatile bool  in_aim, in_fire, mv_on;
    volatile float mv_bx, mv_by;    /* the stick's base, frame px */
    volatile uint8_t btn_held;
    ra_finger_t    fing[AOS_TOUCH_MAX];
    uint32_t       raw_btn_ms, lv_btn_ms;
    aos_pad_t      pad;
    aos_pad_menu_t pad_menu;
    uint8_t        keys_prev[8];
    int            nkeys_prev;
    bool           boot_press;
    bool           dev_auto;
    volatile bool  dev_bench;       /* development: the same drives measured, then the menu (bench()) */
    bool dev_640;               /* rover_dev.txt: frames of 640 x 360 whatever the settings say */
    volatile bool  bench_done;
    int            dev_stage;
    /* keeping */
    rg_save_t   save;
    ra_cfg_t    cfg;
    float       done_t;
    bool        result_up;
    int         result_stars, result_credits;
    bool        result_record, result_won;
    float       result_time;
    /* the menus' state */
    int         menu_world;
    int         free_world;
    int         garage_tab;
    /* the measurement */
    uint32_t perf_t0, perf_frames, perf_presents;
    uint64_t perf_obj_us, perf_fx_us, perf_pre_us, perf_step_us, perf_wait_us;
    uint64_t perf_frame_us, perf_ground_us, perf_over_us, perf_hud_us, perf_present_us, perf_samples, perf_lines;
    uint64_t perf_tris, perf_objs, perf_gnd_cpu, perf_sky_cpu;
    uint32_t ovt[2][3];             /* this frame's over pass, each core: triangles, effects, instruments (us) */
    uint64_t perf_ov[3];
    uint32_t perf_over_max, perf_tpx, perf_dpx, perf_tpx_max, perf_dpx_max;
    uint32_t psram_least;           /* KB, since the app opened */
    volatile int fps10;
} app_t;

/* rover.c, for the screens */
void rva_start_mission(app_t *a, int mission);
void rva_start_free(app_t *a, int world);
void rva_pause(app_t *a);
void rva_resume(app_t *a);
void rva_restart(app_t *a);
void rva_to_menu(app_t *a);
void rva_cfg_store(app_t *a);
void rva_quality(app_t *a, int q);
bool rva_world_open(app_t *a, int world);
void rva_buy(app_t *a, int up);
void rva_look(app_t *a, int kind, int opt);
void rva_repair(app_t *a);
void rva_leave_base(app_t *a);
void rva_show_world(app_t *a, int world);
void rva_menu_view(app_t *a, bool garage);

/* rv_menu.c */
void rvn_show(app_t *a, int screen);
void rvn_close(app_t *a);
void rvn_pad(app_t *a);
extern const char *const RN_WORLD_NAME[RW_WORLDS];
extern const char *const RN_KIND_NAME[RG_KINDS];
