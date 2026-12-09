/*
 * P4OS - Commodore 64: what the app's files share.
 *
 *   c64app.c     the app: lifecycle, icon, the timer
 *   c64_*.c      the machine (c64.h)
 *   cx_files.c   the card: the ROMs, the programs, saves and settings
 *   cx_zip.c     reading zips (and cx_tinfl.c, miniz's inflater)
 *   cx_run.c     the machine in the worker, paced by the clock and the speaker
 *   cx_view.c    the picture: palettes, the border, scanlines, the CRT
 *   cx_kbd.c     the C64's keyboard on the screen, and a real one mapped to it
 *   cx_game.c    the screen while it runs: the picture, the keyboard or the
 *                joystick, fingers, gamepads
 *   cx_menu.c    the pause menu
 *   cx_lib.c     the list of programs on the card
 */
#pragma once

#include "lvgl.h"
#include "aos_app.h"
#include "c64.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CX_TAG          "c64"
#define CX_PATH_MAX     320
#define CX_NAME_MAX     64
#define CX_MEDIA_MAX    600

/* the app's own colours: the C64's, more or less */
#define CX_SIZE_HIDDEN  3               /* cfg.size: no joystick on the screen */
#define CX_C_BG         0x14121C
#define CX_C_CARD       0x221F2E
#define CX_C_CARD2      0x2F2B40
#define CX_C_TEXT       0xF2F0F7
#define CX_C_DIM        0x9590A8
#define CX_C_ACCENT     0x7C70DA        /* the light blue of the screen */
#define CX_C_ACCENT_INK 0x12102A

/* ---------------------------------------------------------------------------
 * Settings: global or per program
 * ------------------------------------------------------------------------ */
enum { CX_PAL_PEPTO, CX_PAL_COLODORE, CX_PAL_COMMUNITY, CX_PAL_NTSC, CX_PAL_GREEN, CX_PAL_AMBER, CX_PAL_GREY,
       CX_PAL_N };
enum { CX_BORDER_FULL, CX_BORDER_SMALL, CX_BORDER_NONE };
enum { CX_SCALE_FIT, CX_SCALE_INT };
enum { CX_KBD_AUTO, CX_KBD_ALWAYS, CX_KBD_NEVER };
enum { CX_DRIVE_FAST, CX_DRIVE_EXACT };

/* what a gamepad's extra buttons (and the on-screen extra keys) type */
enum { CX_BTN_B, CX_BTN_L, CX_BTN_R, CX_BTN_N };

typedef struct {
    /* the picture */
    uint8_t  palette;           /* CX_PAL_*                                     */
    uint8_t  border;            /* CX_BORDER_*                                  */
    uint8_t  scan;              /* scanlines: 0 off, 1 soft, 2 strong           */
    uint8_t  crt;               /* the CRT's shadow mask: 0 off, 1 on           */
    uint8_t  blur;              /* the TV's soft colours: 0 off, 1 on           */
    uint8_t  bright;            /* 60..140 percent                              */
    uint8_t  sat;               /* 0..150 percent                               */
    uint8_t  scale;             /* CX_SCALE_*                                   */
    /* the machine */
    uint8_t  ntsc;              /* 0 PAL, 1 NTSC                                */
    uint8_t  sid8580;           /* 0 6581, 1 8580                               */
    uint8_t  drive;             /* CX_DRIVE_*                                   */
    uint8_t  warp;              /* hurry while the drive or the tape loads      */
    uint8_t  volume;            /* 0..4                                         */
    /* the controls */
    uint8_t  port;              /* the joystick's port: 1 or 2                  */
    uint8_t  kbd;               /* the keyboard on the screen: CX_KBD_*         */
    uint8_t  btn[CX_BTN_N];     /* keys for B, L, R (C64K_*, 0xFF none)         */
    uint8_t  size;              /* the joystick's size: 0 small .. 2 big, 3 none */
    /* the C128 */
    uint8_t  c128;              /* the machine: 0 a C64, 1 a C128              */
    uint8_t  eighty;            /* the C128 shows (and boots into) 80 columns  */
} cx_cfg_t;

void cx_cfg_default(cx_cfg_t *c);
bool cx_cfg_load(const char *key, cx_cfg_t *c);
void cx_cfg_save(const char *key, const cx_cfg_t *c, bool own);
const char *cx_palette_name(int p);
/* the 16 colours of a palette, 0xRRGGBB, before brightness and saturation */
const uint32_t *cx_palette(int p);

/* ---------------------------------------------------------------------------
 * The card
 * ------------------------------------------------------------------------ */
typedef enum { CX_M_NONE, CX_M_DISK, CX_M_TAPE, CX_M_T64, CX_M_PRG, CX_M_CART, CX_M_BASIC,
               CX_M_BASIC128 } cx_kind_t;

typedef struct {
    char      path[CX_PATH_MAX];    /* the file (a zip, or what is in it)        */
    char      entry[CX_NAME_MAX * 2]; /* in a zip: the entry's name; else ""     */
    char      key[CX_NAME_MAX];     /* its saves' and settings' name             */
    char      title[CX_NAME_MAX];
    char      image[CX_PATH_MAX];   /* a picture beside it, or ""                */
    uint8_t   kind;                 /* cx_kind_t                                 */
    uint8_t   disks;                /* a zip with several disks: how many        */
    uint32_t  size;
} cx_media_t;

const char *cx_root(void);              /* /sdcard/c64                         */
void cx_folders_make(void);
void *cx_psram(size_t n);
/* Fills 'out' with the media on the card, the last played first. */
int  cx_scan(cx_media_t *out, int max);
/* The media's bytes (out of its zip if it is in one), in PSRAM. */
uint8_t *cx_media_read(const cx_media_t *md, uint32_t *len);
/* The other disks of a zip, or of a folder (side B, disk 2...). */
int  cx_media_siblings(const cx_media_t *md, cx_media_t *out, int max);
void cx_save_path(const char *key, const char *ext, char *out, size_t n);
void cx_recent_touch(const cx_media_t *md);
cx_kind_t cx_kind_of(const char *name);

/* The ROMs: which are on the card, and the machine's start. */
typedef struct {
    uint8_t *kernal, *basic, *chargen, *d1541;
    uint8_t *basiclo, *basichi, *kernal128, *chargen128;
    bool     open;                  /* the KERNAL/BASIC are MEGA65's Open ROMs */
    char     missing[96];           /* "KERNAL, BASIC" or ""                     */
    char     missing128[96];        /* the C128's                                */
} cx_roms_t;
/* true when the machine can start (with c128, the C128's four too) */
bool cx_roms_load(cx_roms_t *r, bool c128);
void cx_roms_free(cx_roms_t *r);
/* Only what is missing, without loading: for the list's screen. */
void cx_roms_check(char *missing, size_t n, bool *have_1541, bool *open_roms);
void cx_roms_check128(char *missing, size_t n);

/* zip */
typedef struct {
    char     name[128];
    uint32_t method, csize, usize, local;
} cx_zent_t;
int   cx_zip_list(const char *path, cx_zent_t *out, int max);
uint8_t *cx_zip_read(const char *path, const cx_zent_t *e);

/* ---------------------------------------------------------------------------
 * The machine in the worker
 * ------------------------------------------------------------------------ */
typedef enum { CX_RUN_IDLE, CX_RUN_LOADING, CX_RUN_RUNNING, CX_RUN_ERROR } cx_run_state_t;

typedef struct {
    uint8_t  led;                   /* the drive's LED                          */
    uint8_t  loading;               /* the drive or the tape is turning         */
    uint8_t  warp;                  /* running ahead of time now                */
    uint8_t  tape;                  /* a tape is in                             */
    uint8_t  tape_play;
    uint8_t  disk;                  /* a disk is in                             */
    uint8_t  exact;                 /* the real 1541 runs                       */
    uint8_t  fb_h;
    uint8_t  c128;                  /* a C128 in its 128 mode                   */
    uint8_t  vdc;                   /* the frames are the VDC's (80 columns)     */
    uint8_t  cpm;                   /* CP/M runs on the Z80                      */
    float    fps, load;
} cx_status_t;

bool cx_run_start(const cx_media_t *md, const cx_cfg_t *cfg, bool resume);
void cx_run_stop(bool save_state);
cx_run_state_t cx_run_state(void);
const char *cx_run_error(void);
void cx_run_pause(bool paused);
/* the keyboard matrix as it should be (C64K_* bits by column), RESTORE */
/* the C128's: its three more columns (C128K_HELP on) and CAPS LOCK */
void cx_run_keys(const uint8_t kbd[8], const uint8_t ext[3], bool restore, bool caps);
void cx_run_eighty(bool on);
void cx_run_joy(uint8_t port1, uint8_t port2);
void cx_run_config(const cx_cfg_t *cfg);
void cx_run_reset(void);
void cx_run_insert(const cx_media_t *md, bool autostart);
void cx_run_eject(int kind);
void cx_run_tape(int what);         /* 0 stop, 1 play, 2 rewind */
void cx_run_type(const char *text);
void cx_run_state_slot(bool save);  /* the menu's "save" / "load" where it was */
#define CX_FRAME_BYTES (C128_VDC_W * C128_VDC_H > C64_FB_W * C64_FB_H ? C128_VDC_W * C128_VDC_H : C64_FB_W * C64_FB_H)
/* The newest picture: the VIC's (C64_FB_W wide) or, with *vdc, the VDC's. */
bool cx_run_frame(uint8_t *out, uint32_t *seq, bool *vdc);
void cx_run_status(cx_status_t *st);

/* ---------------------------------------------------------------------------
 * The picture
 * ------------------------------------------------------------------------ */
typedef struct cx_view cx_view_t;
cx_view_t *cx_view_new(void);
void cx_view_free(cx_view_t *v);
void cx_view_config(cx_view_t *v, const cx_cfg_t *c);
/* The part of the frame shown (the border's setting), in the frame's pixels. */
void cx_view_crop(const cx_cfg_t *c, int fb_h, int *x, int *y, int *w, int *h);
/* The factor the picture is drawn at for a box of w x h (the PPA does the rest). */
int  cx_view_factor(const cx_cfg_t *c, int fb_h, int w, int h);
/* Draws the frame (palette indices) at factor k into dst (w*k x h*k). */
void cx_view_draw(cx_view_t *v, const uint8_t *frame, int fb_h, uint16_t *dst, int k);
/* The VDC's 640x200 at 640x400 (each line twice; scanlines on the second). */
void cx_view_draw_vdc(cx_view_t *v, const uint8_t *frame, uint16_t *dst);
uint32_t cx_view_rgb(const cx_view_t *v, int index);

/* ---------------------------------------------------------------------------
 * The keyboard on the screen
 * ------------------------------------------------------------------------ */
typedef struct cx_kbd cx_kbd_t;
/* with c128, a row of the C128's keys above (ESC, TAB, ALT, HELP...) */
cx_kbd_t *cx_kbd_new(lv_obj_t *parent, int x, int y, int w, int h, bool c128);
void cx_kbd_free(cx_kbd_t *k);
/* A finger: its id, where (screen coordinates), down or up. */
void cx_kbd_finger(cx_kbd_t *k, int slot, int x, int y, bool down);
bool cx_kbd_owns(cx_kbd_t *k, int x, int y);
/* The keys it holds now, ORed into kbd[8]; RESTORE. */
void cx_kbd_matrix(cx_kbd_t *k, uint8_t kbd[8], uint8_t ext[3], bool *restore, bool *caps);
void cx_kbd_release(cx_kbd_t *k);
/* The part of the screen its keys changed since the last call. */
bool cx_kbd_take_dirty(cx_kbd_t *k, lv_area_t *a);
/* A real keyboard: the HID usages held and the modifiers, to the matrix. */
void cx_hwkbd_matrix(const uint8_t *usages, int n, uint8_t mods, bool c128, uint8_t kbd[8], uint8_t ext[3],
                     bool *restore, bool *caps, bool *menu);
/* A key's name, for the menu's key choices. */
const char *cx_key_name(int key);

/* ---------------------------------------------------------------------------
 * The app
 * ------------------------------------------------------------------------ */
typedef struct cx_lib cx_lib_t;
typedef struct cx_play cx_play_t;
typedef struct cx_menu cx_menu_t;

typedef struct {
    aos_app_t  *self;
    lv_obj_t   *root;
    lv_timer_t *timer;
    cx_lib_t   *L;
    cx_play_t  *G;
    cx_menu_t  *M;
} cx_app_t;

void cx_lib_show(cx_app_t *a);
void cx_lib_tick(cx_app_t *a);
void cx_lib_resize(cx_app_t *a);
void cx_lib_destroy(cx_app_t *a);
/* the media list, for the menu's disk change */
int  cx_lib_media(cx_app_t *a, const cx_media_t **out);

bool cx_play_open(cx_app_t *a, const cx_media_t *md, bool resume);
void cx_play_close(cx_app_t *a);
bool cx_play_is_open(cx_app_t *a);
void cx_play_tick(cx_app_t *a);
void cx_play_resize(cx_app_t *a);
bool cx_play_back(cx_app_t *a);
void cx_play_destroy(cx_app_t *a);
void cx_play_resume(cx_app_t *a);
void cx_play_apply(cx_app_t *a);
const cx_media_t *cx_play_media(cx_app_t *a);
void cx_play_sheet_area(cx_app_t *a, int *x, int *y, int *w, int *h);
cx_cfg_t *cx_play_cfg(cx_app_t *a, bool **own);
void cx_play_kbd_toggle(cx_app_t *a);

void cx_menu_open(cx_app_t *a);
void cx_menu_close(cx_app_t *a);
bool cx_menu_is_open(cx_app_t *a);
void cx_menu_step(cx_app_t *a);
void cx_menu_resize(cx_app_t *a);
