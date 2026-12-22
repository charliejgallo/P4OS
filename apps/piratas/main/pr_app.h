/*
 * CORSARIO - the app's state, shared by its core (piratas.c: life cycle, the
 * worker, frames, hands, sound) and its screens (pr_menu.c).
 *
 * Files:
 *   pr_world  the worlds: islands, ports, the sea's depth, the weather
 *   pr_sea    the waves (and the wind's gusts)
 *   pr_render the 3D: the world and the sea in columns, the sky
 *   pr_ship   the ships of triangles, their rig made each frame
 *   pr_boat   a ship under sail: wind, rudder, floating; the camera
 *   pr_game   the voyage: the ships, their helmsmen, the guns, the missions
 *   pr_fx     wakes, foam, smoke, spray, splinters, the rain
 *   pr_hud    the instruments in the frame; pr_text its words
 *   pr_snd    the sea, the wind, the timbers and the cues
 *   pr_menu   the menus, the shipyard, the port, the pause, the results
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

#include "pr_boat.h"
#include "pr_fx.h"
#include "pr_game.h"
#include "pr_hud.h"
#include "pr_mem.h"
#include "pr_render.h"
#include "pr_sea.h"
#include "pr_ship.h"
#include "pr_snd.h"
#include "pr_text.h"
#include "pr_world.h"

#define PA_NF       3
#define PA_MAXW     640
#define PA_MAXH     360
#define PA_QUALITIES 3

enum { PA_MENU = 0, PA_SAIL, PA_PAUSE, PA_RESULT, PA_PORT };
enum { F_FREE = 0, F_BUSY, F_READY, F_SHOWN };
enum { R_NONE = 0, R_WHEEL, R_SAIL, R_BTN, R_FIRE };
enum { PN_MAIN = 0, PN_MISSIONS, PN_FREE, PN_YARD, PN_SETTINGS, PN_PAUSE, PN_RESULT, PN_PORT, PN_NONE };

typedef struct {
    uint8_t id, role, btn;
    float   x0, y0;
} pra_finger_t;

typedef struct {
    bool sound;
    int  quality;               /* 0 fast, 1 normal, 2 fine */
    int  view;                  /* the camera a voyage starts with */
    bool fps;
} pra_cfg_t;

typedef struct app_s {
    aos_app_t  *self;
    lv_obj_t   *root, *canvas, *tap, *ui, *load_box, *load_lbl, *load_bar;
    lv_timer_t *timer;
    int         SW, SH;
    bool        closing, worker_ok;
    int         state;              /* PA_* */
    int         screen;             /* PN_* */
    /* frames */
    uint16_t   *fr_mem[PA_NF], *fr[PA_NF];
    int         fst[PA_NF], fw[PA_NF], fh[PA_NF];
    bool        fstill[PA_NF];
    uint32_t    fseq[PA_NF], seq;
    int         shown;
    uint16_t   *cv_buf;
    int         ppa;
    int         W, H;
    /* the world */
    pw_world_t  world;
    ps_sea_t    sea;
    volatile int gen_req;           /* the world asked for, -1 none */
    volatile int progress;
    volatile bool world_ok;
    int         wkind;              /* of the world made */
    /* what the worker is asked */
    volatile int start_req;
    volatile int still_req;
    volatile bool sailing, paused, hold;
    int         mission;            /* -1 free */
    /* the voyage: the worker's */
    pg_game_t   game;
    float       t;
    pb_draw_t   draw[PG_SHIPS];
    int         order[PG_SHIPS], nord;
    pf_list_t   fx;
    prh_layout_t lay;
    prh_state_t  hs;
    bool        hud_on;
    prt_set_t   text;
    volatile uint32_t events;
    /* the hands: LVGL's thread writes, the worker reads */
    volatile float in_rud, in_sail;
    volatile bool  rud_on;
    volatile float rud_bx;
    volatile int   fire_n[2];
    int            fire_seen[2];
    volatile int   in_view_n;
    int            view_seen;
    volatile uint8_t btn_held;
    volatile bool  repair_req;
    pra_finger_t    fing[AOS_TOUCH_MAX];
    uint32_t       raw_btn_ms, lv_btn_ms;
    aos_pad_t      pad;
    aos_pad_menu_t pad_menu;
    uint8_t        keys_prev[8];
    int            nkeys_prev;
    bool           boot_press;
    /* keeping */
    pg_save_t   save;
    pra_cfg_t    cfg;
    float       done_t;
    bool        result_up;
    int         result_stars, result_gold;
    bool        result_record, result_won;
    float       result_time;
    int         port_seen;          /* the port whose panel was shown */
    bool        dev_auto;
    volatile bool dev_bench;        /* the same drives measured, then the menu (bench()) */
    volatile bool bench_done;
    bool        dev_640;            /* frames of 640 x 360 whatever the settings say */
    pr_prof_t   prof;               /* the last frame's */
    /* the menus' state */
    int         menu_world;
    int         free_world;
    /* the measurement */
    uint32_t perf_t0, perf_frames, perf_presents;
    uint64_t perf_ships_us, perf_fx_us, perf_pre_us, perf_step_us, perf_wait_us;
    uint64_t perf_frame_us, perf_ground_us, perf_over_us, perf_hud_us, perf_present_us, perf_samples, perf_lines;
    volatile int fps10;
} app_t;

/* piratas.c, for the screens */
void pra_start_mission(app_t *a, int mission);
void pra_start_free(app_t *a, int world);
void pra_pause(app_t *a);
void pra_resume(app_t *a);
void pra_restart(app_t *a);
void pra_to_menu(app_t *a);
void pra_cfg_store(app_t *a);
void pra_quality(app_t *a, int q);
bool pra_world_open(app_t *a, int world);
void pra_buy(app_t *a, int up);
void pra_repair(app_t *a);
int  pra_repair_cost(app_t *a);
void pra_leave_port(app_t *a);

/* pr_menu.c */
void prn_show(app_t *a, int screen);
void prn_close(app_t *a);
void prn_pad(app_t *a);
extern const char *const PN_WORLD_NAME[PW_WORLDS];
extern const char *const PN_KIND_NAME[PG_KINDS];
