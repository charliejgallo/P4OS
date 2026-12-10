/*
 * P4OS - Amiga: what the app's files share.
 *
 *   amigaapp.c   the app: lifecycle, icon, the timer
 *   ../core/     the machine: esp32ami (Agnus, Denise, Paula, the CIAs,
 *                the floppies) and Musashi's 68000, MIT (core/README.md)
 *   am_port.c    what the core asks of the app: PSRAM, the log
 *   am_files.c   the card: the Kickstarts, the disks, saves and settings
 *   am_zip.c     zips and gzip (.adz), unpacked into the card's cache
 *   am_run.c     the machine in the worker, paced by the clock and the speaker
 *   am_view.c    the picture: the overscan, scanlines, the CRT's mask
 *   am_kbd.c     the Amiga's keyboard on the screen, and a real one mapped to it
 *   am_game.c    the screen while it runs: the picture, the keyboard, the
 *                joystick or the touchpad, fingers, mice, gamepads
 *   am_menu.c    the pause menu
 *   am_lib.c     the list of disks on the card
 */
#pragma once

#include "lvgl.h"
#include "aos_app.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AM_TAG          "amiga"
#define AM_PATH_MAX     320
#define AM_NAME_MAX     64
#define AM_MEDIA_MAX    600
#define AM_KICKS_MAX    12

/* the app's own colours: Workbench 1.3's blue and orange, darkened */
#define AM_C_BG         0x0E1424
#define AM_C_CARD       0x1A2338
#define AM_C_CARD2      0x26324E
#define AM_C_TEXT       0xF1F4FA
#define AM_C_DIM        0x93A0BA
#define AM_C_ACCENT     0xFF8A00        /* Workbench 1.3's orange */
#define AM_C_ACCENT_INK 0x1A1000
#define AM_C_BLUE       0x0055AA        /* Workbench 1.3's blue */

/* ---------------------------------------------------------------------------
 * Settings: global or per disk
 * ------------------------------------------------------------------------ */
enum { AM_OVER_FULL, AM_OVER_NORMAL, AM_OVER_TIGHT };
enum { AM_SCALE_FIT, AM_SCALE_INT };
enum { AM_KBD_AUTO, AM_KBD_ALWAYS, AM_KBD_NEVER };
enum { AM_MEM_512_512, AM_MEM_1M, AM_MEM_1M_512, AM_MEM_FAST2, AM_MEM_N };
/* what's under the picture */
enum { AM_PANEL_NONE, AM_PANEL_MOUSE, AM_PANEL_JOY, AM_PANEL_KBD };

/* what a gamepad's B, L and R (and the keys beside FIRE) do: an Amiga key
 * (its raw code, 0x00-0x67) or one of these */
enum { AM_ACT_FIRE2 = 0x80, AM_ACT_LCLICK, AM_ACT_RCLICK, AM_ACT_NONE = 0xFF };
enum { AM_BTN_B, AM_BTN_L, AM_BTN_R, AM_BTN_N };

typedef struct {
    /* the picture */
    uint8_t  over;              /* AM_OVER_*                                    */
    uint8_t  scan;              /* scanlines: 0 off, 1 soft, 2 strong           */
    uint8_t  crt;               /* the CRT's aperture grille: 0 off, 1 on       */
    uint8_t  mono;              /* PAL monitor colours (gamma): 0 off, 1 on     */
    uint8_t  scale;             /* AM_SCALE_*                                   */
    /* the machine */
    uint8_t  kick;              /* the Kickstart: 0 automatic, n the nth found  */
    uint8_t  mem;               /* AM_MEM_*                                     */
    uint8_t  ntsc;              /* 0 PAL, 1 NTSC                                */
    uint8_t  turbo;             /* the floppy hurries (AmigaDOS disks)          */
    uint8_t  volume;            /* 0..4                                         */
    uint8_t  skip;              /* frames: 0 every one, 1 auto, 2 every 2nd     */
    /* the controls */
    uint8_t  kbd;               /* the keyboard on the screen: AM_KBD_*         */
    uint8_t  panel;             /* what's under the picture: AM_PANEL_*         */
    uint8_t  speed;             /* the touchpad's speed: 1..4                   */
    uint8_t  btn[AM_BTN_N];     /* B, L, R: AM_ACT_* or an Amiga key            */
    uint8_t  size;              /* the joystick's size: 0 small .. 2 big        */
} am_cfg_t;

void am_cfg_default(am_cfg_t *c);
bool am_cfg_load(const char *key, am_cfg_t *c);
void am_cfg_save(const char *key, const am_cfg_t *c, bool own);
const char *am_mem_name(int m);
void am_mem_sizes(int m, uint32_t *chip, uint32_t *slow, uint32_t *fast);

/* ---------------------------------------------------------------------------
 * The card
 * ------------------------------------------------------------------------ */
typedef enum { AM_M_NONE, AM_M_ADF, AM_M_ADZ, AM_M_SYSTEM } am_kind_t;

typedef struct {
    char      path[AM_PATH_MAX];    /* the file (a zip, an .adz or an .adf)      */
    char      entry[AM_NAME_MAX * 2]; /* in a zip: the entry's name; else ""     */
    char      key[AM_NAME_MAX];     /* its saves' and settings' name             */
    char      title[AM_NAME_MAX];
    char      image[AM_PATH_MAX];   /* a picture beside it, or ""                */
    uint8_t   kind;                 /* am_kind_t (AM_M_SYSTEM: no disk at all)   */
    uint8_t   disks;                /* a zip or folder with several: how many    */
    uint32_t  size;
} am_media_t;

const char *am_root(void);              /* /sdcard/amiga                       */
void am_folders_make(void);
void *am_psram(size_t n);
/* Fills 'out' with the disks on the card, the last played first. */
int  am_scan(am_media_t *out, int max);
/* An .adf the core can read and write: a copy of the disk in .save/ (made
 * the first time, out of its zip or .adz if it is in one), so the card's
 * own files are never written. False (err filled) when it cannot be had. */
bool am_media_adf(const am_media_t *md, char *out, size_t n, char *err, size_t errn);
/* An AmigaDOS disk of AROS's (its volume's name says AROS: the emergency
 * floppy is "AROS Kickstart"), which boots only with AROS's ROM */
bool am_adf_is_aros(const char *adf);
/* The copy dropped: the disk as it came, the next time it goes in. */
void am_media_forget(const am_media_t *md);
/* The other disks of a zip, or of a folder (disk 2, 3...). */
int  am_media_siblings(const am_media_t *md, am_media_t *out, int max);
void am_save_path(const char *key, const char *ext, char *out, size_t n);
void am_recent_touch(const am_media_t *md);
am_kind_t am_kind_of(const char *name);

/* The Kickstarts in amiga/bios (and AROS's two halves, the free one) */
typedef struct {
    char     path[AM_PATH_MAX];
    char     ext[AM_PATH_MAX];      /* AROS: its extension ROM, else ""          */
    char     name[40];              /* "Kickstart 1.3 (34.5)", "AROS"            */
    uint16_t major, minor;
    uint32_t size;
    bool     aros;
    bool     needs_020;             /* an A1200's or A4000's: not for this 68000 */
} am_kick_t;
int  am_kicks_find(am_kick_t *out, int max);
/* The one a setting means (0: the best for an A500: 1.3, then 2.x/3.1,
 * then AROS); NULL with none */
const am_kick_t *am_kick_pick(const am_kick_t *k, int n, int setting);

/* zip and gzip */
typedef struct {
    char     name[128];
    uint32_t method, csize, usize, local;
} am_zent_t;
int  am_zip_list(const char *path, am_zent_t *out, int max);
/* An entry (or, entry NULL, a gzip file's contents) into a file. */
bool am_unpack_to(const char *path, const am_zent_t *entry, const char *out);
uint8_t *am_read_file(const char *path, uint32_t *len);
bool am_write_file(const char *path, const void *data, size_t n);

/* ---------------------------------------------------------------------------
 * The machine in the worker
 * ------------------------------------------------------------------------ */
typedef enum { AM_RUN_IDLE, AM_RUN_LOADING, AM_RUN_RUNNING, AM_RUN_ERROR } am_run_state_t;

typedef struct {
    int8_t   light;                 /* the drive whose motor is on, or -1        */
    uint8_t  power;                 /* the power LED bright (the filter on)      */
    uint8_t  df[2];                 /* a disk in DF0:, DF1:                      */
    uint8_t  ntsc;
    char     kick[40];              /* the Kickstart running                     */
    char     dfname[2][AM_NAME_MAX];
    float    fps, load;
    uint16_t protect;               /* a sync word the disk image cannot hold, looked for (0: none) */
} am_status_t;

bool am_run_start(const am_media_t *md, const am_cfg_t *cfg, bool resume);
void am_run_stop(bool save_state);
am_run_state_t am_run_state(void);
const char *am_run_error(void);
void am_run_pause(bool paused);
void am_run_config(const am_cfg_t *cfg);
void am_run_reset(void);
void am_run_insert(int drive, const am_media_t *md);
void am_run_eject(int drive);
void am_run_state_slot(bool save);  /* the menu's "save" / "load" where it was */
void am_run_status(am_status_t *st);
/* the input, from any task (the core takes it so) */
void am_run_key(uint8_t code, bool down);
void am_run_mouse(int dx, int dy, uint8_t buttons);
void am_run_joy(uint8_t bits);
/* a frame finished since *seq: the core's own triple buffer holds it */
bool am_run_frame_ready(uint32_t *seq);
/* The machine cannot keep real time now (measured each second, see
 * am_run.c): "frames drawn: automatic" then draws every other one */
bool am_run_behind(void);

/* ---------------------------------------------------------------------------
 * The picture
 * ------------------------------------------------------------------------ */
typedef struct am_view am_view_t;
am_view_t *am_view_new(void);
void am_view_free(am_view_t *v);
void am_view_config(am_view_t *v, const am_cfg_t *c);
/* The part of the frame shown (the overscan setting), in lores pixels and
 * beam lines */
void am_view_crop(const am_cfg_t *c, bool ntsc, int *x, int *y, int *w, int *h);
/* The picture am_view_draw() leaves: w x h pixels from dst + off, rows
 * stride apart; xk source pixels make a lores pixel across, yk rows a beam
 * line down (1-4, 1-2) */
typedef struct { int w, h, stride, off, xk, yk; } am_pic_t;
#define AM_PIC_W        1440
#define AM_PIC_H        568
#define AM_PIC_PX       ((size_t)AM_PIC_W * (AM_PIC_H + 1))    /* a row more: the last line's slack */
/* Draws the machine's latest frame into dst (AM_PIC_PX pixels). False:
 * the same frame as last time (pic still filled in). */
bool am_view_draw(am_view_t *v, bool ntsc, uint16_t *dst, am_pic_t *pic);

/* ---------------------------------------------------------------------------
 * The keyboard on the screen
 * ------------------------------------------------------------------------ */
typedef struct am_kbd am_kbd_t;
am_kbd_t *am_kbd_new(lv_obj_t *parent, int x, int y, int w, int h);
void am_kbd_free(am_kbd_t *k);
/* A finger: its id, where (screen coordinates), down or up. */
void am_kbd_finger(am_kbd_t *k, int slot, int x, int y, bool down);
bool am_kbd_owns(am_kbd_t *k, int x, int y);
/* The keys it holds now, as bits by raw code (128 bits). */
void am_kbd_held(am_kbd_t *k, uint32_t held[4]);
void am_kbd_release(am_kbd_t *k);
/* The part of the screen its keys changed since the last call. */
bool am_kbd_take_dirty(am_kbd_t *k, lv_area_t *a);
/* A real keyboard: the HID usages held and the modifiers, as raw codes. */
void am_hwkbd_held(const uint8_t *usages, int n, uint8_t mods, uint32_t held[4], bool *menu);
/* A key's or an action's name, for the menu's choices. */
const char *am_key_name(int key);

/* the Amiga's raw key codes the app names */
#define AMK_SPACE   0x40
#define AMK_BS      0x41
#define AMK_TAB     0x42
#define AMK_ENTER   0x43
#define AMK_RETURN  0x44
#define AMK_ESC     0x45
#define AMK_DEL     0x46
#define AMK_UP      0x4C
#define AMK_DOWN    0x4D
#define AMK_RIGHT   0x4E
#define AMK_LEFT    0x4F
#define AMK_F1      0x50
#define AMK_HELP    0x5F
#define AMK_LSHIFT  0x60
#define AMK_RSHIFT  0x61
#define AMK_CAPS    0x62
#define AMK_CTRL    0x63
#define AMK_LALT    0x64
#define AMK_RALT    0x65
#define AMK_LAMIGA  0x66
#define AMK_RAMIGA  0x67

/* ---------------------------------------------------------------------------
 * The app
 * ------------------------------------------------------------------------ */
typedef struct am_lib am_lib_t;
typedef struct am_play am_play_t;
typedef struct am_menu am_menu_t;

typedef struct {
    aos_app_t  *self;
    lv_obj_t   *root;
    lv_timer_t *timer;
    am_lib_t   *L;
    am_play_t  *G;
    am_menu_t  *M;
} am_app_t;

void am_lib_show(am_app_t *a);
void am_lib_tick(am_app_t *a);
void am_lib_resize(am_app_t *a);
void am_lib_destroy(am_app_t *a);
/* the media list, for the menu's disk change */
int  am_lib_media(am_app_t *a, const am_media_t **out);

bool am_play_open(am_app_t *a, const am_media_t *md, bool resume);
void am_play_close(am_app_t *a);
/* the machine started again with the settings as they are now (fresh_disk:
 * the disk as it came, nothing saved of it) */
void am_play_restart(am_app_t *a, bool fresh_disk);
bool am_play_is_open(am_app_t *a);
void am_play_tick(am_app_t *a);
void am_play_resize(am_app_t *a);
bool am_play_back(am_app_t *a);
void am_play_destroy(am_app_t *a);
void am_play_resume(am_app_t *a);
void am_play_apply(am_app_t *a);
const am_media_t *am_play_media(am_app_t *a);
void am_play_sheet_area(am_app_t *a, int *x, int *y, int *w, int *h);
am_cfg_t *am_play_cfg(am_app_t *a, bool **own);

void am_menu_open(am_app_t *a, int tab);
void am_menu_close(am_app_t *a);
bool am_menu_is_open(am_app_t *a);
void am_menu_step(am_app_t *a);
void am_menu_resize(am_app_t *a);
enum { AM_TAB_MACHINE, AM_TAB_DISKS, AM_TAB_CONTROLS, AM_TAB_PICTURE, AM_TAB_N };
