/*
 * P4OS - TI-99/4A: what the app's files share.
 *
 *   ti99.c       the app: lifecycle, icon, the timer
 *   ti_files.c   the card: the cartridges and disks, their saves, the settings
 *   ti_media.c   the system ROMs from bios/, a cartridge's files (.rpk, the
 *                .bin of each kind), a disk's bytes
 *   ti_zip.c     files inside zip files (an .rpk is one)
 *   ti_run.c     the machine in the worker, paced by the clock and the speaker
 *   ti_view.c    the picture: palettes, scanlines, a CRT's mask, the border
 *   ti_game.c    the game screen: the picture, the toolbar, fingers,
 *                joysticks, a real keyboard
 *   ti_kbd.c     the TI's keyboard on the screen
 *   ti_menu.c    the pause menu
 *   ti_lib.c     the list
 *
 * and the machine itself, which knows nothing of these (ti_mach.h).
 */
#pragma once

#include "lvgl.h"
#include "aos_app.h"
#include "ti_mach.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TI_TAG          "ti99"
#define TI_PATH_MAX     320
#define TI_NAME_MAX     64
#define TI_GAMES_MAX    400

/* the app's own colours: the console's silver and black, its red */
#define TI_C_BG         0x0F0F12
#define TI_C_CARD       0x1C1C22
#define TI_C_CARD2      0x2B2B33
#define TI_C_TEXT       0xF2F2F5
#define TI_C_DIM        0x8E8E99
#define TI_C_ACCENT     0xE0B040
#define TI_C_ON_ACCENT  0x2A1E00
#define TI_C_RED        0xD03A30

/* ---------------------------------------------------------------------------
 * Settings: global, or a program's own
 * ------------------------------------------------------------------------ */
enum { TI_PAL_NORMAL, TI_PAL_VIVID, TI_PAL_SOFT, TI_PAL_GREY, TI_PAL_GREEN, TI_PAL_AMBER, TI_PAL_N };
enum { TI_BRD_FULL, TI_BRD_NORMAL, TI_BRD_THIN, TI_BRD_NONE, TI_BRD_N };
enum { TI_SCALE_INT, TI_SCALE_FILL };
enum { TI_OSK_ALWAYS, TI_OSK_NEVER, TI_OSK_NO_HW };
enum { TI_ARROWS_CURSOR, TI_ARROWS_JOY };

typedef struct {
    /* the picture */
    uint8_t palette;        /* TI_PAL_*                                    */
    uint8_t scan;           /* scanlines: 0 off, 1 soft, 2 strong          */
    uint8_t mask;           /* a CRT's aperture grille: 0 off, 1, 2        */
    uint8_t bright;         /* 60..140 percent                             */
    uint8_t border;         /* TI_BRD_*                                    */
    uint8_t scale;          /* TI_SCALE_*                                  */
    /* the machine */
    uint8_t mem32k;         /* the 32K expansion                           */
    uint8_t disk;           /* the disk controller (needs its DSR in bios/) */
    uint8_t autostart;      /* the cartridge chosen in the console's menu by itself */
    uint8_t alpha;          /* ALPHA LOCK down when the machine starts      */
    uint8_t volume;         /* 0..4                                        */
    /* the controls */
    uint8_t osk;            /* TI_OSK_*: when the keyboard shows itself    */
    uint8_t touch_joy;      /* a stick and fire on the screen when the keyboard is away */
    uint8_t arrows;         /* TI_ARROWS_*: a real keyboard's arrows        */
    uint8_t pad_joy;        /* the first gamepad is joystick 1 (0) or 2 (1) */
    uint8_t key_b, key_l, key_r;   /* the gamepad's B, L, R: a TIK_*, or TIK_NONE: fire */
} ti_cfg_t;

void ti_cfg_default(ti_cfg_t *c);
bool ti_cfg_load(const char *game_key, ti_cfg_t *c);
void ti_cfg_save(const char *game_key, const ti_cfg_t *c, bool own);
const char *ti_palette_name(int p);
/* the 16 colours of a palette, 0xRRGGBB, before the brightness */
void ti_palette(int p, uint32_t out[16]);

/* ---------------------------------------------------------------------------
 * The card
 * ------------------------------------------------------------------------ */
enum { TI_K_CONSOLE = 0, TI_K_CART, TI_K_DSK };
/* how a cartridge is kept */
enum { TI_F_NONE = 0, TI_F_RPK, TI_F_BINS, TI_F_ZIPBINS };

typedef struct {
    char     path[TI_PATH_MAX];     /* the file: .rpk, .zip, .dsk, or the .bin set's
                                     * common start (folder/name without the letter) */
    char     inner[128];            /* a disk inside a zip, or ""               */
    char     key[TI_NAME_MAX];      /* the name its saves and settings use      */
    char     title[TI_NAME_MAX];
    uint8_t  kind;                  /* TI_K_*                                   */
    uint8_t  form;                  /* TI_F_* (cartridges)                      */
    bool     shot;                  /* a picture of it in the cache             */
    uint32_t played;
} ti_game_t;

/* what goes in the machine with a program: the cartridge and the disks,
 * by their keys ("" none) */
typedef struct {
    char cart[TI_NAME_MAX];
    char dsk[3][TI_NAME_MAX];
} ti_slots_t;

const char *ti_root(void);           /* /sdcard/ti99                             */
void ti_folders_make(void);
void *ti_psram(size_t n);
/* The cartridges and disks on the card, the last played first; from a thread. */
int  ti_scan(ti_game_t *out, int max);
/* the cartridge's or disk's entry by its key, in a list */
const ti_game_t *ti_find(const ti_game_t *list, int n, const char *key);
void ti_save_path(const char *key, const char *ext, char *out, size_t n);
void ti_recent_touch(const ti_game_t *g);
const char *ti_kind_name(int kind);
/* the bare console at the top of the list */
void ti_console_game(ti_game_t *g);
/* the program's slots: its own choice, or what it is (a cartridge in the
 * slot, a disk in DSK1 and the cartridge disks go with) */
void ti_slots_load(const ti_game_t *g, ti_slots_t *s);
void ti_slots_save(const ti_game_t *g, const ti_slots_t *s);
/* the cartridge the disks go with when they have none of their own */
void ti_disk_cart_get(char *key, size_t n);
void ti_disk_cart_set(const char *key);
/* a new blank disk on the card, and its entry as the list will have it */
bool ti_disk_new(ti_game_t *g);
/* the list's picture: the last screen, 128x96 colour indices */
#define TI_SHOT_W 128
#define TI_SHOT_H 96
bool ti_shot_read(const ti_game_t *g, uint8_t *px);
void ti_shot_write(const char *key, const uint8_t *fb);

/* zip */
typedef struct {
    char     name[128];
    uint32_t method, csize, usize, local;
} ti_zent_t;
int      ti_zip_list(const char *path, ti_zent_t *out, int max);
uint8_t *ti_zip_read(const char *path, const ti_zent_t *e);
/* an entry by its name, case aside (NULL: not there) */
uint8_t *ti_zip_get(const char *path, const char *name, size_t *len);

/* the system ROMs (ti_media.c) */
typedef struct {
    uint8_t *rom, *grom, *dsr;      /* dsr: NULL without the disk card's ROM */
} ti_bios_t;
/* reads them from bios/; returns what is missing, as text, or NULL */
const char *ti_bios_load(ti_bios_t *b);
void ti_bios_free(ti_bios_t *b);
/* whether the console's ROMs are there (cheap: names only) */
bool ti_bios_present(bool *disk);
/* a cartridge into the machine */
bool ti_media_cart(ti_mach_t *m, const ti_game_t *g, char *err, size_t errn);
/* a disk's bytes (the copy the machine wrote, if there is one) */
uint8_t *ti_media_disk(const ti_game_t *g, size_t *len);

/* ---------------------------------------------------------------------------
 * The machine in the worker
 * ------------------------------------------------------------------------ */
typedef enum { TI_RUN_IDLE, TI_RUN_LOADING, TI_RUN_RUNNING, TI_RUN_ERROR } ti_run_state_t;

/* the games the slots may name (the list's), for the worker to find them */
bool ti_run_start(const ti_game_t *g, const ti_slots_t *s, const ti_game_t *list, int n, const ti_cfg_t *c,
                  bool resume);
void ti_run_stop(bool save_state);
ti_run_state_t ti_run_state(void);
const char *ti_run_error(void);
void ti_run_pause(bool paused);
/* the keys held (a column's rows, as ti_mach_t's), ALPHA LOCK, the two joysticks */
void ti_run_input(const uint8_t keys[8], bool alpha, const uint8_t joy[2]);
void ti_run_config(const ti_cfg_t *c);
void ti_run_reset(void);
/* a disk into a drive while the machine runs (NULL: empty it) */
void ti_run_disk(int drive, const ti_game_t *d);
/* the newest picture (TI_FB_W x TI_FB_H colour indices) newer than *seq */
bool ti_run_frame(uint8_t *out, uint32_t *seq);
/* the drive in use (its light), -1 none */
int  ti_run_drive(void);
bool ti_run_has_disk_card(void);
void ti_run_stats(float *fps, float *load);

/* ---------------------------------------------------------------------------
 * The picture
 * ------------------------------------------------------------------------ */
typedef struct ti_view ti_view_t;
ti_view_t *ti_view_new(void);
void ti_view_free(ti_view_t *v);
void ti_view_config(ti_view_t *v, const ti_cfg_t *c);
/* the part of the machine's picture shown, for a border setting */
void ti_view_area(int border, int *x, int *y, int *w, int *h);
/* the factor the picture is drawn at for a box (the PPA does the rest) */
int  ti_view_factor(const ti_cfg_t *c, int box_w, int box_h);
/* draws the shown part of 'fb' into dst (w*k by h*k, RGB565) */
void ti_view_draw(ti_view_t *v, const uint8_t *fb, uint16_t *dst, int k);
/* a TI_SHOT_W x TI_SHOT_H picture into RGB565 (the list's thumbnails) */
void ti_view_thumb(const uint8_t *px, uint16_t *dst);

/* ---------------------------------------------------------------------------
 * The keyboard on the screen (ti_kbd.c)
 * ------------------------------------------------------------------------ */
#define TI_OSK_KEYS 48
typedef struct ti_osk ti_osk_t;
ti_osk_t *ti_osk_new(void);
void ti_osk_free(ti_osk_t *k);
/* builds it in 'parent' over the box (x, y, w, h), in the parent's coordinates */
void ti_osk_build(ti_osk_t *k, lv_obj_t *parent, int x, int y, int w, int h);
void ti_osk_forget(ti_osk_t *k);
/* the key under (x, y) (parent coordinates), -1 none */
int  ti_osk_hit(const ti_osk_t *k, int x, int y);
/* the key's code (TIK_*) */
uint8_t ti_osk_code(int i);
/* lights the keys held (a bit per key index), the latched modifiers (a
 * bit per SHIFT, CTRL, FCTN) and ALPHA LOCK; whether anything changed
 * (and its box, to redraw) */
bool ti_osk_light(ti_osk_t *k, uint64_t held, uint8_t latched, bool alpha, int *x, int *y, int *w, int *h);
/* the name of a key for the menus ("SPACE", "Q"...) */
const char *ti_key_name(uint8_t code);

/* ---------------------------------------------------------------------------
 * The app
 * ------------------------------------------------------------------------ */
typedef struct ti_lib ti_lib_t;
typedef struct ti_play ti_play_t;
typedef struct ti_menu ti_menu_t;

typedef struct {
    aos_app_t  *self;
    lv_obj_t   *root;
    lv_timer_t *timer;
    ti_lib_t   *L;
    ti_play_t  *G;
    ti_menu_t  *M;
} ti_app_t;

/* the list */
void ti_lib_show(ti_app_t *a);
void ti_lib_tick(ti_app_t *a);
void ti_lib_resize(ti_app_t *a);
void ti_lib_destroy(ti_app_t *a);
/* the cartridges and disks found (for the menu's choosers) */
const ti_game_t *ti_lib_games(ti_app_t *a, int *n);
void ti_lib_rescan(ti_app_t *a);

/* the game */
bool ti_play_open(ti_app_t *a, const ti_game_t *g);
void ti_play_close(ti_app_t *a);
bool ti_play_is_open(ti_app_t *a);
void ti_play_tick(ti_app_t *a);
void ti_play_resize(ti_app_t *a);
bool ti_play_back(ti_app_t *a);
void ti_play_destroy(ti_app_t *a);
void ti_play_resume(ti_app_t *a);
void ti_play_apply(ti_app_t *a);
const ti_game_t *ti_play_game(ti_app_t *a);
ti_slots_t *ti_play_slots(ti_app_t *a);
/* Reset: the same machine from power on; with reload, built again (the
 * cartridge, the expansions) from the settings and slots */
void ti_play_reset(ti_app_t *a, bool reload);
void ti_play_sheet_area(ti_app_t *a, int *x, int *y, int *w, int *h);
ti_cfg_t *ti_play_cfg(ti_app_t *a, bool **own);

/* the menu */
void ti_menu_open(ti_app_t *a);
void ti_menu_close(ti_app_t *a);
bool ti_menu_is_open(ti_app_t *a);
void ti_menu_step(ti_app_t *a);
void ti_menu_resize(ti_app_t *a);
/* the menu open on its disks (the toolbar's disk key) */
void ti_menu_show_disks(ti_app_t *a);
