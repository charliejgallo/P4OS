/*
 * P4OS - Arduboy: what the app's files share.
 *
 *   arduboy.c    the app: lifecycle, icon, the timer
 *   ab_avr.c     the machine (CPU, peripherals, display, speaker)
 *   ab_files.c   the card: the games, their packages, saves and settings
 *   ab_zip.c     reading .arduboy packages (zip)
 *   ab_run.c     the machine in the worker, paced by the clock and the speaker
 *   ab_view.c    the picture: palettes and effects ("shaders")
 *   ab_game.c    the game screen: the console on the screen, fingers, gamepads
 *   ab_menu.c    the pause menu: the picture's and the console's settings
 *   ab_lib.c     the list of games
 */
#pragma once

#include "lvgl.h"
#include "aos_app.h"
#include "ab_avr.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AB_TAG          "arduboy"
#define AB_PATH_MAX     320
#define AB_NAME_MAX     64
#define AB_GAMES_MAX    400

/* the app's own colours (its screens; the console's are the user's) */
#define AB_C_BG         0x101014
#define AB_C_CARD       0x1E1E26
#define AB_C_CARD2      0x2A2A36
#define AB_C_TEXT       0xF2F2F7
#define AB_C_DIM        0x8E8E99
#define AB_C_ACCENT     0x30C8A0

/* ---------------------------------------------------------------------------
 * Settings: the picture and the console, global or per game
 * ------------------------------------------------------------------------ */
enum { AB_PAL_OLED, AB_PAL_BW, AB_PAL_AMBER, AB_PAL_GREEN, AB_PAL_GB, AB_PAL_BLUE, AB_PAL_PAPER,
       AB_PAL_CUSTOM, AB_PAL_N };
enum { AB_SCALE_INT, AB_SCALE_FILL };
enum { AB_SIZE_S, AB_SIZE_M, AB_SIZE_L };

typedef struct {
    /* the picture */
    uint8_t  palette;           /* AB_PAL_*                                     */
    uint32_t ink, paper;        /* the custom palette: lit and dark, 0xRRGGBB   */
    uint8_t  grid;              /* the LCD's grid: 0 off, 1 soft, 2 strong      */
    uint8_t  scan;              /* scanlines: 0 off, 1 soft, 2 strong           */
    uint8_t  ghost;             /* persistence: 0 off .. 3 a lot                */
    uint8_t  bright;            /* 50..150 percent                              */
    uint8_t  scale;             /* AB_SCALE_*                                   */
    /* the console */
    uint32_t body;              /* its body                                     */
    uint32_t keys;              /* the A and B buttons                          */
    uint32_t dpad;              /* the cross                                    */
    uint8_t  size;              /* AB_SIZE_*                                    */
    int8_t   pos_v;             /* upright: the controls up (-) or down (+), -2..2 */
    int8_t   pos_h;             /* lying down: the controls up (-) or down (+)  */
    bool     swap;              /* lying down: A and B on the left, the cross right */
    /* the sound */
    uint8_t  volume;            /* 0..4                                         */
} ab_cfg_t;

void ab_cfg_default(ab_cfg_t *c);
/* The settings in force for a game (NULL: the global ones), and whether
 * they are the game's own. */
bool ab_cfg_load(const char *game_key, ab_cfg_t *c);
/* Saves to the game's own file when 'own' (and game_key), else the global
 * one; 'own' false also deletes the game's file. */
void ab_cfg_save(const char *game_key, const ab_cfg_t *c, bool own);
/* The two colours of a palette: dark (paper) and lit (ink). */
void ab_cfg_colors(const ab_cfg_t *c, uint32_t *paper, uint32_t *ink);
const char *ab_palette_name(int p);

/* ---------------------------------------------------------------------------
 * The card
 * ------------------------------------------------------------------------ */
typedef struct {
    char     path[AB_PATH_MAX];     /* the .hex or .arduboy                   */
    char     key[AB_NAME_MAX];      /* the name its saves and settings use    */
    char     title[AB_NAME_MAX];
    char     author[AB_NAME_MAX];
    char     image[AB_PATH_MAX];    /* a picture of it, or ""                 */
    bool     pkg;                   /* an .arduboy package                    */
    bool     fx;                    /* it needs the FX flash                  */
    uint32_t played;                /* when it was last played (a counter)    */
} ab_game_t;

const char *ab_root(void);           /* /sdcard/arduboy                        */
void ab_folders_make(void);
void *ab_psram(size_t n);
/* Fills 'out' with the games on the card, the last played first; returns
 * how many. Reads the packages' info.json (and extracts their pictures to
 * the cache once), so from a thread, not LVGL's. */
int  ab_scan(ab_game_t *out, int max);
/* What a game needs to run: its program as HEX text and its FX data (with
 * the save area, padded), both allocated in PSRAM. */
bool ab_game_load(const ab_game_t *g, char **hex, size_t *hex_len, uint8_t **fx, uint32_t *fx_len,
                  uint32_t *fx_save_off, char *err, size_t errlen);
void ab_save_path(const ab_game_t *g, const char *ext, char *out, size_t n);
void ab_recent_touch(const ab_game_t *g);

/* zip */
typedef struct {
    char     name[128];
    uint32_t method, csize, usize, local;
} ab_zent_t;
int   ab_zip_list(const char *path, ab_zent_t *out, int max);
/* An entry inflated into PSRAM (+1 byte, a NUL after it); NULL on error. */
uint8_t *ab_zip_read(const char *path, const ab_zent_t *e);
bool  ab_zip_extract(const char *path, const ab_zent_t *e, const char *to);

/* ---------------------------------------------------------------------------
 * The machine in the worker
 * ------------------------------------------------------------------------ */
typedef enum { AB_RUN_IDLE, AB_RUN_LOADING, AB_RUN_RUNNING, AB_RUN_ERROR } ab_run_state_t;

bool ab_run_start(const ab_game_t *g, bool resume);
void ab_run_stop(bool save_state);
ab_run_state_t ab_run_state(void);
const char *ab_run_error(void);
void ab_run_pause(bool paused);
void ab_run_buttons(uint8_t b);
void ab_run_volume(int v);
void ab_run_reset(void);
/* The newest picture (AB_W x AB_H intensities) newer than *seq, and the
 * LEDs; false when there is none. */
bool ab_run_frame(uint8_t *out, uint32_t *seq, uint8_t *led);
void ab_run_stats(float *fps, float *load, uint32_t *irqs);

/* ---------------------------------------------------------------------------
 * The picture
 * ------------------------------------------------------------------------ */
typedef struct ab_view ab_view_t;
ab_view_t *ab_view_new(void);
void ab_view_free(ab_view_t *v);
void ab_view_config(ab_view_t *v, const ab_cfg_t *c);
/* The factor the picture is drawn at (whole pixels per Arduboy pixel) for
 * a w x h box; the PPA (or the canvas) takes it from there. */
int  ab_view_factor(int w, int h, int scale_mode);
/* Draws the intensities into 'dst' (AB_W * k by AB_H * k, RGB565), after
 * the persistence. */
void ab_view_draw(ab_view_t *v, const uint8_t *frame, uint16_t *dst, int k);
/* Forgets the persistence (a new game, a reset). */
void ab_view_clear(ab_view_t *v);
/* The colour of a palette entry as the swatches show it. */
uint32_t ab_view_paper(const ab_view_t *v);

/* ---------------------------------------------------------------------------
 * The app
 * ------------------------------------------------------------------------ */
typedef struct ab_lib ab_lib_t;
typedef struct ab_play ab_play_t;
typedef struct ab_menu ab_menu_t;

typedef struct {
    aos_app_t  *self;
    lv_obj_t   *root;
    lv_timer_t *timer;
    ab_lib_t   *L;
    ab_play_t  *G;
    ab_menu_t  *M;
} ab_app_t;

/* the list */
void ab_lib_show(ab_app_t *a);
void ab_lib_tick(ab_app_t *a);
void ab_lib_resize(ab_app_t *a);
void ab_lib_destroy(ab_app_t *a);

/* the game */
bool ab_play_open(ab_app_t *a, const ab_game_t *g);
void ab_play_close(ab_app_t *a);
bool ab_play_is_open(ab_app_t *a);
void ab_play_tick(ab_app_t *a);
void ab_play_resize(ab_app_t *a);
bool ab_play_back(ab_app_t *a);
void ab_play_destroy(ab_app_t *a);
void ab_play_resume(ab_app_t *a);
/* the settings changed in the menu: the picture and the console follow */
void ab_play_apply(ab_app_t *a);
const ab_game_t *ab_play_game(ab_app_t *a);
/* starts the game over (the menu's Reset) */
void ab_play_reset(ab_app_t *a);
/* where the menu's sheet goes: off the picture, so it stays in sight */
void ab_play_sheet_area(ab_app_t *a, int *x, int *y, int *w, int *h);
ab_cfg_t *ab_play_cfg(ab_app_t *a, bool **own);

/* the menu */
void ab_menu_open(ab_app_t *a);
void ab_menu_close(ab_app_t *a);
bool ab_menu_is_open(ab_app_t *a);
void ab_menu_step(ab_app_t *a);
void ab_menu_resize(ab_app_t *a);
