/*
 * KARTS - the app: its state, and who does what.
 *
 *   karts.c      the life cycle, the worker, the frames to the panel, the
 *                hands, the bench
 *   kt_menu.c    the screens (LVGL)
 *   kt_game.c    the race
 *   kt_hud.c     the instruments; kt_text.c their words
 *   kt_world.c   the island and what is seen from each stretch
 *   kt_track.c   the circuit
 *   kt_models.c  the characters, the karts, the props; kt_mesh.c their shapes
 *   kt_render.c  the 3D
 *   kt_tex.c     the textures and the colours
 *   kt_mem.c     PSRAM, counted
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
#include "kt_game.h"
#include "kt_hud.h"
#include "kt_mem.h"
#include "kt_render.h"
#include "kt_text.h"
#include "lvgl.h"

#define KA_NF   3               /* frames: one drawn, one waiting, one shown */
#define KA_MAXW 640
#define KA_MAXH 360

enum { F_FREE = 0, F_BUSY, F_READY, F_SHOWN };
enum { R_NONE = 0, R_STEER, R_BTN };
enum { KA_LOAD = 0, KA_MENU, KA_RACE, KA_PAUSE, KA_RESULT };
enum { KN_NONE = 0, KN_MAIN, KN_PAUSE, KN_RESULT, KN_SETTINGS };

typedef struct {
    uint8_t id, role, btn;
} ka_finger_t;

typedef struct app_s {
    aos_app_t  *self;
    lv_obj_t   *root, *canvas, *tap, *ui, *load_box, *load_bar;
    lv_timer_t *timer;
    int         SW, SH;
    bool        closing, worker_ok;
    int         state, screen;
    /* frames */
    uint16_t   *fr_mem[KA_NF], *fr[KA_NF];
    int         fst[KA_NF], fw[KA_NF], fh[KA_NF];
    bool        fstill[KA_NF];
    uint32_t    fseq[KA_NF], seq;
    int         shown;
    uint16_t   *cv_buf;
    int         ppa;                /* -1 not known, 1 frames go by the PPA, 0 by the canvas */
    volatile int quality;           /* 0: 426 x 240, 1: 640 x 360 */
    int         W, H;               /* the worker's: the size it draws at */
    /* the making of the world */
    volatile int  progress;
    volatile bool ready, failed;
    /* what the worker is asked */
    volatile int  start_req;        /* players; 0 none */
    volatile int  still_req;
    volatile bool racing, paused, hold;
    int         players;
    bool        demo;               /* the board drives everyone */
    /* the race: the worker's */
    kg_t        game;
    kt_scene_t  scene[2];
    kth_layout_t lay;
    kth_state_t  hs;
    bool        hud_on;
    ktt_set_t   text[2];            /* a set for each size of frame */
    float       left;               /* time not stepped yet */
    volatile bool over;             /* the race ended and was seen */
    /* the hands: LVGL's thread writes, the worker reads */
    volatile float in_steer[2], in_brake[2];
    volatile bool  in_slide[2], in_back[2], in_has[2];
    volatile uint32_t in_item[2];   /* how many times it was pressed */
    uint32_t    item_seen[2];
    volatile bool  touch_ui, st_on;
    volatile float st_bx, st_by, st_x;
    volatile uint8_t btn_held;
    volatile float hint;
    ka_finger_t fing[AOS_TOUCH_MAX];
    aos_pad_t   pad;                /* all of them, for the menus */
    aos_pad_t   one[2];             /* each player's */
    aos_pad_menu_t pad_menu;
    uint8_t     keys_prev[8];
    int         nkeys_prev;
    bool        boot_press;
    bool        fps_on;
    /* development */
    bool          dev_auto, dev_split;
    int           dev_size;
    volatile bool dev_bench, bench_done;
    /* the measurement */
    uint32_t perf_t0, perf_frames, perf_presents;
    uint64_t perf_frame_us, perf_step_us, perf_scene_us, perf_geo_us, perf_bands_us, perf_over_us, perf_sky_us, perf_wait_us, perf_present_us;
    uint64_t perf_tris, perf_verts, perf_px, perf_items;
    uint32_t perf_worst, perf_lost;
    volatile int fps10;
} app_t;

/* karts.c, for the screens */
void kta_start(app_t *a, int players, bool demo);
void kta_pause(app_t *a);
void kta_resume(app_t *a);
void kta_to_menu(app_t *a);
void kta_quality(app_t *a, int q);
void kta_fps(app_t *a, bool on);

/* kt_menu.c */
void ktn_show(app_t *a, int screen);
void ktn_close(app_t *a);
void ktn_pad(app_t *a);
