/*
 * BILLAR - the app's own state, shared by billar.c (life cycle, the
 * worker, the panels), bi_hud.c (the HUD's sprites), bi_input.c (fingers
 * and gamepads), bi_menu.c (the menus) and bi_audio.c (the sound).
 */
#pragma once

#include "bi_ai.h"
#include "bi_game.h"
#include "bi_render.h"

#include "aos_app.h"
#include "aos_pad.h"
#include "aos_pad_menu.h"

#include "lvgl.h"

enum { ST_MENU, ST_PLAY };
enum { PN_NONE, PN_PAUSE, PN_OVER };
enum { SC_TITLE, SC_SETUP, SC_PRACTICE, SC_TABLE, SC_SETTINGS };
enum { WHO_CPU, WHO_TWO, WHO_PRACTICE };
enum { VIEW_3D, VIEW_TOP, VIEW_BEHIND, VIEW_FREE };
enum { SPR_TOP, SPR_MSG, SPR_HINT, SPR_SPIN, SPR_POWER, SPR_FINE, SPR_VIEW, SPR_BEHIND, SPR_N };
enum { SND_CLICK, SND_CLICK_SOFT, SND_CUSH, SND_POCKET, SND_CUE, SND_TICK, SND_N };

/* the HUD's places on the screen (full size, upright) */
#define HUD_PAUSE_X  52
#define HUD_PAUSE_Y  54
#define HUD_PAUSE_R  44
#define HUD_SPIN_X   98
#define HUD_SPIN_Y   1182
#define HUD_SPIN_R   70
#define HUD_POW_X    648
#define HUD_POW_Y    300
#define HUD_POW_W    64
#define HUD_POW_H    620
#define HUD_FINE_X   6
#define HUD_FINE_Y   360
#define HUD_FINE_W   50
#define HUD_FINE_H   500
#define HUD_VIEW_X   206
#define HUD_BEH_X    346
#define HUD_BTN_Y    1146
#define HUD_BTN_W    128
#define HUD_BTN_H    76
#define HUD_MSG_Y    112
#define HUD_HINT_Y   1118     /* the hint's bottom edge */

typedef struct {
    int wood, cloth;        /* the table's look */
    int sfx;
    int guide;              /* 0 off, 1 short, 2 long */
    int level;              /* the board's: 0..3 */
    int game;               /* GM_8BALL, GM_9BALL, GM_CAROM */
    int race;               /* carom: points */
    int drill;              /* the last drill */
} bi_cfg_t;

/* what the hands want, from LVGL's thread to the worker (under in_mx) */
typedef struct {
    bool  aim_pt;           /* aim at the screen point (aim_sx, aim_sy) */
    float aim_sx, aim_sy;
    float aim_delta;        /* radians to add */
    bool  aim_set;          /* back to aim_abs (a finger that turned out to be the camera's) */
    float aim_abs;
    float turn;             /* radians a second while held (a stick) */
    bool  spin_set;
    float spin_a, spin_b;
    bool  power_on;         /* the cue is being pulled back */
    float power;
    bool  shoot;
    float shoot_power;
    bool  place;            /* the cue ball to the screen point */
    float place_sx, place_sy;
    float place_dx, place_dy; /* or moved by this, metres (a gamepad) */
    float cam_dyaw, cam_dpitch, cam_zoom;
    int   view_cmd;         /* 1: 3D / from above; 2: behind the cue ball */
    bool  fast;             /* hurry the balls up */
} bi_in_t;

typedef struct {
    uint32_t   *buf[2];
    int         w, h, cur;
    bi_sprite_t s;          /* what the worker draws: the published one */
    bool        ok;
} bi_spr_t;

typedef struct {
    uint16_t *buf;
    uint32_t  flip;
    uint32_t *hash;
} bi_pbuf_t;

typedef struct {
    uint8_t  id;
    int      role;          /* what the finger does: R_* in bi_input.c */
    float    x, y, x0, y0;
    uint32_t t0;
} bi_finger_t;

typedef struct {
    aos_app_t  *self;
    lv_obj_t   *root;
    int         state, screen, panel_kind;
    int         who;                /* WHO_* of the game being played */
    bi_cfg_t    cfg;
    lv_timer_t *timer;
    aos_pad_t   pad;
    aos_pad_menu_t menu;
    lv_obj_t   *scr, *panel, *canvas, *spr_canvas;

    /* the game and the picture: the worker's */
    bi_game_t  *game, *work;
    bi_ai_t    *ai;
    bi_render_t *rd;
    bi_cam_t    cam, goal;
    int         view;
    bool        cam_moving, cam_full;
    int         lo_level;           /* the moving camera's size: 1 half, 2 a quarter */
    float       lo_ms;
    bool        lo_forced;
    float       still_t;
    uint16_t   *fb;                 /* LVGL's canvas: the menus' still, a held game, the simulator */
    uint32_t   *fb_hash;
    bool        fb_full;
    bi_pbuf_t   pb[3];
    uint32_t    flips;
    bool        flip_ok;
    void       *mx, *in_mx;
    volatile bool run;
    volatile int  job, job_done;
    bool        worker_on;
    bool        clock_reset;
    uint32_t    last_us;
    float       acc;
    bi_in_t     in;
    float       power_show;         /* the cue pulled back, as drawn */
    float       follow_t;           /* the cue going through after the strike */
    bool        fast;
    int         ai_phase;
    float       ai_t, ai_aim0, ai_power;
    uint32_t    ai_t0;
    float       msg_t;
    float       drill_t;
    uint32_t    msg_seen;

    /* for LVGL's thread, from the worker */
    volatile float cue_sx, cue_sy, cue_sr;
    volatile bool  over_flag;
    volatile uint32_t frame_gen;
    uint32_t    frame_seen;
    volatile uint32_t hud_gen;      /* the game changed something the top bar shows */

    /* the HUD (LVGL renders, the worker draws) */
    bi_spr_t    spr[SPR_N];
    uint32_t    top_seen, msg_seen_hud;
    char        hint[96];
    int         view_shown, behind_shown;
    bool        hud_ready;

    /* fingers */
    bi_finger_t fing[5];
    uint32_t    spin_tap_t;
    bool        button_pause;

    /* sounds, from the worker to LVGL's thread */
    volatile uint32_t snd_w, snd_r;
    uint8_t     snd[64], snd_vol[64];

    /* measuring */
    uint32_t    perf_t0, perf_frames, perf_tiles, perf_lo;
    uint32_t    perf_sim_us, perf_bg_us, perf_draw_us, perf_ai_us, perf_bg_n;
} bi_app_t;

/* billar.c */
void  bi_cfg_save(const bi_cfg_t *c);
void  bi_play_start(bi_app_t *a, int who, int mode, int drill);
void  bi_play_quit(bi_app_t *a);
void  bi_still(bi_app_t *a);
void *bi_alloc(size_t n);
void  bi_free(void *p);
size_t bi_mem_used(void);
void  bi_sound(bi_app_t *a, int snd, float level);
const char *bi_player_name(const bi_app_t *a, int p, char *buf, size_t n);

/* bi_menu.c */
void bi_menu_show(bi_app_t *a, int screen);
void bi_menu_free(bi_app_t *a);
void bi_menu_pad(bi_app_t *a);
bool bi_menu_back(bi_app_t *a);
lv_obj_t *bi_button(lv_obj_t *parent, const char *text, bool primary, int w, int h, lv_event_cb_t cb, void *ud);
lv_obj_t *bi_label(lv_obj_t *parent, const char *text, const lv_font_t *f, uint32_t col);

/* bi_hud.c */
bool bi_hud_init(bi_app_t *a);
void bi_hud_free(bi_app_t *a);
void bi_hud_update(bi_app_t *a, bool force);
void bi_hud_digits(bi_app_t *a);
void bi_hud_draw(bi_app_t *a, bi_render_t *r);  /* the worker: the HUD into a frame */

/* bi_input.c */
void bi_input_touch(bi_app_t *a);
void bi_input_pad(bi_app_t *a);
void bi_input_reset(bi_app_t *a);

/* bi_audio.c */
bool bi_audio_open(void);
void bi_audio_close(void);
void bi_audio_set(bool on);
void bi_audio_pause(bool paused);
void bi_audio_play(int snd, int vol);
void bi_audio_pump(void);
