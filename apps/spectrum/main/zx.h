/*
 * P4OS - ZX Spectrum: what the app's files share.
 *
 *   spectrum.c   the app: lifecycle, icon, the timer
 *   zx_files.c   the card: the programs, their saves, the settings
 *   zx_zip.c     programs inside zip files
 *   zx_run.c     the machine in the worker, paced by the clock and the
 *                speaker; the tape's automatic start and stop
 *   zx_view.c    the picture: palettes, scanlines, a CRT's mask, the border
 *   zx_game.c    the game screen: the picture, the toolbar, fingers,
 *                gamepads, a real keyboard
 *   zx_kbd.c     the Spectrum's keyboard on the screen
 *   zx_menu.c    the pause menu
 *   zx_lib.c     the list of programs
 *
 * and the machine itself, which knows nothing of these (zx_mach.h).
 */
#pragma once

#include "lvgl.h"
#include "aos_app.h"
#include "zx_mach.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ZX_TAG          "spectrum"
#define ZX_PATH_MAX     320
#define ZX_NAME_MAX     64
#define ZX_GAMES_MAX    500

/* the app's own colours */
#define ZX_C_BG         0x0E0E12
#define ZX_C_CARD       0x1C1C24
#define ZX_C_CARD2      0x2A2A36
#define ZX_C_TEXT       0xF2F2F7
#define ZX_C_DIM        0x8E8E99
#define ZX_C_ACCENT     0x2FB8E8
#define ZX_C_RED        0xD8303A

/* ---------------------------------------------------------------------------
 * Settings: global, or a program's own
 * ------------------------------------------------------------------------ */
enum { ZX_PAL_NORMAL, ZX_PAL_VIVID, ZX_PAL_SOFT, ZX_PAL_GREY, ZX_PAL_GREEN, ZX_PAL_AMBER, ZX_PAL_N };
enum { ZX_BRD_FULL, ZX_BRD_NORMAL, ZX_BRD_THIN, ZX_BRD_NONE, ZX_BRD_N };
enum { ZX_SCALE_INT, ZX_SCALE_FILL };
enum { ZX_OSK_ALWAYS, ZX_OSK_NEVER, ZX_OSK_NO_HW };
#define ZX_MODEL_AUTO 0xFF

typedef struct {
    /* the picture */
    uint8_t palette;        /* ZX_PAL_*                                   */
    uint8_t scan;           /* scanlines: 0 off, 1 soft, 2 strong         */
    uint8_t mask;           /* a CRT's aperture grille: 0 off, 1, 2       */
    uint8_t bright;         /* 60..140 percent                            */
    uint8_t border;         /* ZX_BRD_*                                   */
    uint8_t scale;          /* ZX_SCALE_*                                 */
    /* the machine */
    uint8_t model;          /* zx_model_t, or ZX_MODEL_AUTO               */
    uint8_t joy;            /* ZX_JOY_*                                   */
    uint8_t key_b, key_l, key_r;   /* the gamepad's B, L, R: a ZXK_*, or ZXK_NONE: fire */
    uint8_t fast;           /* the fast tape load                         */
    uint8_t tape_snd;       /* the tape heard while it plays              */
    uint8_t volume;         /* 0..4                                       */
    /* the controls on the screen */
    uint8_t osk;            /* ZX_OSK_*: when the keyboard shows itself   */
    uint8_t touch_joy;      /* a stick and fire on the screen when the keyboard is away */
} zx_cfg_t;

void zx_cfg_default(zx_cfg_t *c);
bool zx_cfg_load(const char *game_key, zx_cfg_t *c);
void zx_cfg_save(const char *game_key, const zx_cfg_t *c, bool own);
const char *zx_palette_name(int p);
/* the 16 colours of a palette, 0xRRGGBB, before the brightness */
void zx_palette(int p, uint32_t out[16]);

/* ---------------------------------------------------------------------------
 * The card
 * ------------------------------------------------------------------------ */
enum { ZX_K_NONE = 0, ZX_K_TAP, ZX_K_TZX, ZX_K_Z80, ZX_K_SNA, ZX_K_DSK };

typedef struct {
    char     path[ZX_PATH_MAX];     /* the file (a .zip when 'inner' is set)   */
    char     inner[128];            /* the entry inside the zip, or ""         */
    char     key[ZX_NAME_MAX];      /* the name its saves and settings use     */
    char     title[ZX_NAME_MAX];
    uint8_t  kind;                  /* ZX_K_*                                   */
    int8_t   basic;                 /* a bare machine (no program): its model, else -1 */
    bool     shot;                  /* a picture of it in the cache            */
    uint32_t played;
} zx_game_t;

const char *zx_root(void);           /* /sdcard/spectrum                         */
void zx_folders_make(void);
void *zx_psram(size_t n);
/* The programs on the card, the last played first; from a thread. Each one
 * looked at for the first time leaves its SCREEN$ in the cache. */
int  zx_scan(zx_game_t *out, int max);
/* The program's bytes (out of its zip if need be), in PSRAM. */
uint8_t *zx_game_read(const zx_game_t *g, size_t *len);
/* The cached picture of a program: 6912 bytes of Spectrum screen. */
bool zx_shot_read(const zx_game_t *g, uint8_t *scr6912);
void zx_save_path(const zx_game_t *g, const char *ext, char *out, size_t n);
void zx_recent_touch(const zx_game_t *g);
const char *zx_kind_name(int kind);
/* the bare machines at the top of the list */
void zx_basic_game(zx_game_t *g, zx_model_t m);
/* The ROM banks of a model (compiled in from roms/). */
void zx_roms(zx_model_t m, const uint8_t *rom[4]);

/* zip */
typedef struct {
    char     name[128];
    uint32_t method, csize, usize, local;
} zx_zent_t;
int   zx_zip_list(const char *path, zx_zent_t *out, int max);
uint8_t *zx_zip_read(const char *path, const zx_zent_t *e);
bool  zx_zip_extract(const char *path, const zx_zent_t *e, const char *to);

/* ---------------------------------------------------------------------------
 * The machine in the worker
 * ------------------------------------------------------------------------ */
typedef enum { ZX_RUN_IDLE, ZX_RUN_LOADING, ZX_RUN_RUNNING, ZX_RUN_ERROR } zx_run_state_t;

bool zx_run_start(const zx_game_t *g, const zx_cfg_t *c, bool resume);
void zx_run_stop(bool save_state);
zx_run_state_t zx_run_state(void);
const char *zx_run_error(void);
void zx_run_pause(bool paused);
/* the keys held (8 half-rows, a 0 bit pressed) and the stick (ZX_J_*) */
void zx_run_input(const uint8_t keys[8], uint8_t joy);
void zx_run_config(const zx_cfg_t *c);
void zx_run_reset(void);
/* the newest picture (ZX_FB_W x ZX_FB_H colour indices) newer than *seq */
bool zx_run_frame(uint8_t *out, uint32_t *seq);
/* the tape: whether there is one, it plays, how far (0..1000) */
bool zx_run_tape(bool *playing, int *permille, bool *turbo);
void zx_run_tape_play(bool on);
void zx_run_tape_rewind(void);
zx_model_t zx_run_model(void);
void zx_run_stats(float *fps, float *load);

/* ---------------------------------------------------------------------------
 * The picture
 * ------------------------------------------------------------------------ */
typedef struct zx_view zx_view_t;
zx_view_t *zx_view_new(void);
void zx_view_free(zx_view_t *v);
void zx_view_config(zx_view_t *v, const zx_cfg_t *c);
/* the part of the machine's picture shown, for a border setting */
void zx_view_area(int border, int *x, int *y, int *w, int *h);
/* the factor the picture is drawn at for a box (the PPA does the rest) */
int  zx_view_factor(const zx_cfg_t *c, int box_w, int box_h);
/* draws the shown part of 'fb' into dst (w*k by h*k, RGB565) */
void zx_view_draw(zx_view_t *v, const uint8_t *fb, uint16_t *dst, int k);
/* a 6912-byte screen into 128x96 RGB565 (the list's thumbnails) */
void zx_view_thumb(const uint8_t *scr, uint16_t *dst);

/* ---------------------------------------------------------------------------
 * The keyboard on the screen (zx_kbd.c)
 * ------------------------------------------------------------------------ */
#define ZX_OSK_KEYS 40
typedef struct zx_osk zx_osk_t;
zx_osk_t *zx_osk_new(void);
void zx_osk_free(zx_osk_t *k);
/* builds it in 'parent' over the box (x, y, w, h), in the parent's coordinates */
void zx_osk_build(zx_osk_t *k, lv_obj_t *parent, int x, int y, int w, int h);
/* the keyboard is not on the screen any more */
void zx_osk_forget(zx_osk_t *k);
/* the key under (x, y) (parent coordinates), -1 none */
int  zx_osk_hit(const zx_osk_t *k, int x, int y);
/* the key's code (ZXK_*) */
uint8_t zx_osk_code(int i);
/* lights the keys held (a bit per key index) and the latched shifts;
 * returns whether anything changed (and its box, to redraw) */
bool zx_osk_light(zx_osk_t *k, uint64_t held, bool caps, bool sym, int *x, int *y, int *w, int *h);
/* the name of a key for the menus ("SPACE", "Q"...) */
const char *zx_key_name(uint8_t code);

/* ---------------------------------------------------------------------------
 * The app
 * ------------------------------------------------------------------------ */
typedef struct zx_lib zx_lib_t;
typedef struct zx_play zx_play_t;
typedef struct zx_menu zx_menu_t;

typedef struct {
    aos_app_t  *self;
    lv_obj_t   *root;
    lv_timer_t *timer;
    zx_lib_t   *L;
    zx_play_t  *G;
    zx_menu_t  *M;
} zx_app_t;

/* the list */
void zx_lib_show(zx_app_t *a);
void zx_lib_tick(zx_app_t *a);
void zx_lib_resize(zx_app_t *a);
void zx_lib_destroy(zx_app_t *a);

/* the game */
bool zx_play_open(zx_app_t *a, const zx_game_t *g);
void zx_play_close(zx_app_t *a);
bool zx_play_is_open(zx_app_t *a);
void zx_play_tick(zx_app_t *a);
void zx_play_resize(zx_app_t *a);
bool zx_play_back(zx_app_t *a);
void zx_play_destroy(zx_app_t *a);
void zx_play_resume(zx_app_t *a);
void zx_play_apply(zx_app_t *a);
const zx_game_t *zx_play_game(zx_app_t *a);
void zx_play_reset(zx_app_t *a, bool new_model);
void zx_play_sheet_area(zx_app_t *a, int *x, int *y, int *w, int *h);
zx_cfg_t *zx_play_cfg(zx_app_t *a, bool **own);

/* the menu */
void zx_menu_open(zx_app_t *a);
void zx_menu_close(zx_app_t *a);
bool zx_menu_is_open(zx_app_t *a);
void zx_menu_step(zx_app_t *a);
void zx_menu_resize(zx_app_t *a);
