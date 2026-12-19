/*
 * P4OS - Atari ST: what the app's files share.
 *
 *   atarist.c     the app: lifecycle, icon, the timer
 *   ../core/      the machine: esp32ste (the GLUE and MMU, the Shifter, the
 *                 MFP, the ACIAs and the IKBD, the YM2149, the WD1772 and
 *                 its DMA) and Musashi's 68000, MIT (core/README.md)
 *   ats_port.c    what the core asks of the app: PSRAM, the log
 *   ats_files.c   the card: the TOS images, the disks, settings
 *   ats_pack.c    the Store's pack: EmuTOS, the free TOS
 *   ats_zip.c     zips, unpacked into the card's cache
 *   ats_run.c     the machine in the worker, paced by the clock and the speaker
 *   ats_view.c    the picture: the borders, scanlines, the CRT's mask
 *   ats_kbd.c     the ST's keyboard on the screen, and a real one mapped to it
 *   ats_game.c    the screen while it runs: the picture, the keyboard, the
 *                 joystick or the touchpad, fingers, mice, gamepads
 *   ats_menu.c    the pause menu
 *   ats_lib.c     the list of disks on the card
 */
#pragma once

#include "lvgl.h"
#include "aos_app.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ATS_TAG         "atarist"
#define ATS_PATH_MAX    320
#define ATS_NAME_MAX    64
#define ATS_MEDIA_MAX   600
#define ATS_TOS_MAX     16

/* the app's own colours: GEM's desktop green and the Fuji's red, darkened */
#define ATS_C_BG         0x0E1A14
#define ATS_C_CARD       0x18281F
#define ATS_C_CARD2      0x23382C
#define ATS_C_TEXT       0xF1F6F2
#define ATS_C_DIM        0x93A89A
#define ATS_C_ACCENT     0xE8312A        /* Atari's red */
#define ATS_C_ACCENT_INK 0xFFFFFF
#define ATS_C_GREEN      0x00A800        /* GEM's desktop */

/* ---------------------------------------------------------------------------
 * Settings: global or per disk
 * ------------------------------------------------------------------------ */
enum { ATS_OVER_FULL, ATS_OVER_NORMAL };
enum { ATS_SCALE_FIT, ATS_SCALE_INT };
enum { ATS_KBD_AUTO, ATS_KBD_ALWAYS, ATS_KBD_NEVER };
enum { ATS_MEM_512, ATS_MEM_1M, ATS_MEM_2M, ATS_MEM_4M, ATS_MEM_N };
enum { ATS_MODEL_ST, ATS_MODEL_STE, ATS_MODEL_N };
enum { ATS_FLOPPY_FAST, ATS_FLOPPY_AUTO, ATS_FLOPPY_REAL };
/* what's under the picture */
enum { ATS_PANEL_NONE, ATS_PANEL_MOUSE, ATS_PANEL_JOY, ATS_PANEL_KBD };

/* what a gamepad's B, L and R (and the keys beside FIRE) do: an ST key
 * (its scancode, 0x01-0x72) or one of these */
enum { ATS_ACT_LCLICK = 0x80, ATS_ACT_RCLICK, ATS_ACT_NONE = 0xFF };
enum { ATS_BTN_B, ATS_BTN_L, ATS_BTN_R, ATS_BTN_N };

typedef struct {
    /* the picture */
    uint8_t  over;              /* ATS_OVER_*: the borders always, or as a program opens them */
    uint8_t  scan;              /* scanlines: 0 off, 1 soft, 2 strong           */
    uint8_t  crt;               /* the CRT's aperture grille: 0 off, 1 on       */
    uint8_t  scale;             /* ATS_SCALE_*                                  */
    uint8_t  skip;              /* frames: 0 every one, 1 auto, 2 every 2nd     */
    /* the machine */
    uint8_t  tos;               /* the TOS: 0 automatic, n the nth found        */
    uint8_t  mem;               /* ATS_MEM_*                                    */
    uint8_t  model;             /* ATS_MODEL_*                                  */
    uint8_t  mono;              /* the monitor: 0 colour (SC1224), 1 mono (SM124) */
    uint8_t  hz60;              /* 0 50 Hz, 1 60 Hz from power-on               */
    uint8_t  floppy;            /* ATS_FLOPPY_*                                 */
    uint8_t  hd;                /* the card's atarist/c as drive C:             */
    uint8_t  volume;            /* 0..4                                         */
    /* the controls */
    uint8_t  kbd;               /* the keyboard on the screen: ATS_KBD_*        */
    uint8_t  panel;             /* what's under the picture: ATS_PANEL_*        */
    uint8_t  speed;             /* the touchpad's speed: 1..4                   */
    uint8_t  btn[ATS_BTN_N];    /* B, L, R: ATS_ACT_* or an ST key              */
    uint8_t  size;              /* the joystick's size: 0 small .. 2 big        */
} ats_cfg_t;

void ats_cfg_default(ats_cfg_t *c);
bool ats_cfg_load(const char *key, ats_cfg_t *c);
void ats_cfg_save(const char *key, const ats_cfg_t *c, bool own);
const char *ats_mem_name(int m);
uint32_t ats_mem_bytes(int m);

/* ---------------------------------------------------------------------------
 * The card
 * ------------------------------------------------------------------------ */
typedef enum { ATS_M_NONE, ATS_M_ST, ATS_M_MSA, ATS_M_STX, ATS_M_SYSTEM } ats_kind_t;

typedef struct {
    char      path[ATS_PATH_MAX];   /* the file (a zip or a disk image)          */
    char      entry[ATS_NAME_MAX * 2]; /* in a zip: the entry's name; else ""    */
    char      key[ATS_NAME_MAX];    /* its copy's and settings' name             */
    char      title[ATS_NAME_MAX];
    char      image[ATS_PATH_MAX];  /* a picture beside it, or ""                */
    uint8_t   kind;                 /* ats_kind_t (ATS_M_SYSTEM: no disk at all) */
    uint8_t   disks;                /* a zip or folder with several: how many    */
    uint32_t  size;
} ats_media_t;

const char *ats_root(void);             /* /sdcard/atarist                     */
void ats_folders_make(void);
void *ats_psram(size_t n);
/* Fills 'out' with the disks on the card, the last played first. */
int  ats_scan(ats_media_t *out, int max);
/* An image the core can read and write: a copy of the disk in .save/ (made
 * the first time, out of its zip if it is in one), so the card's own files
 * are never written. False (err filled) when it cannot be had. */
bool ats_media_image(const ats_media_t *md, char *out, size_t n, char *err, size_t errn);
/* The copy dropped: the disk as it came, the next time it goes in. */
void ats_media_forget(const ats_media_t *md);
/* The other disks of a zip, or of a folder (disk 2, 3...). */
int  ats_media_siblings(const ats_media_t *md, ats_media_t *out, int max);
void ats_save_path(const char *key, const char *ext, char *out, size_t n);
void ats_recent_touch(const ats_media_t *md);
ats_kind_t ats_kind_of(const char *name);
/* The card's folder for drive C: (atarist/c) */
void ats_hd_path(char *out, size_t n);

/* The TOS images: the user's in atarist/tos (any names: told apart by
 * their headers), and EmuTOS's from the Store's pack */
typedef struct {
    char     path[ATS_PATH_MAX];    /* a file; "" for the pack's (entry)         */
    char     entry[32];             /* in the pack: "etos192us.img"              */
    char     name[40];              /* "TOS 1.04 (UK)", "EmuTOS 1.4 (Español)"   */
    uint16_t version;               /* the header's: 0x0104, 0x0206              */
    uint8_t  country;               /* the header's os_conf >> 1                 */
    uint32_t size;
    bool     emutos;
    bool     ste;                   /* TOS 1.06 and 1.62: an STE's only          */
} ats_tos_t;
int  ats_tos_find(ats_tos_t *out, int max);
/* The one a setting means (0: the user's own, the newest an ST runs, else
 * EmuTOS in the system's language); NULL with none */
const ats_tos_t *ats_tos_pick(const ats_tos_t *t, int n, int setting);
/* The image's bytes (PSRAM, the caller frees) */
uint8_t *ats_tos_read(const ats_tos_t *t, uint32_t *len);

/* The pack (ats_pack.c): its entries, and one read */
int  ats_pack_list(char names[][32], uint32_t *sizes, int max);
uint8_t *ats_pack_read(const char *name, uint32_t *len);
bool ats_pack_present(void);

/* zip */
typedef struct {
    char     name[128];
    uint32_t method, csize, usize, local;
} ats_zent_t;
int  ats_zip_list(const char *path, ats_zent_t *out, int max);
/* An entry (or, entry NULL, a gzip file's contents) into a file. */
bool ats_unpack_to(const char *path, const ats_zent_t *entry, const char *out);
uint8_t *ats_read_file(const char *path, uint32_t *len);
bool ats_write_file(const char *path, const void *data, size_t n);

/* ---------------------------------------------------------------------------
 * The machine in the worker
 * ------------------------------------------------------------------------ */
typedef enum { ATS_RUN_IDLE, ATS_RUN_LOADING, ATS_RUN_RUNNING, ATS_RUN_ERROR } ats_run_state_t;

typedef struct {
    int8_t   light;                 /* the drive whose light is on, or -1        */
    uint8_t  df[2];                 /* a disk in A:, B:                          */
    uint8_t  hz;                    /* 50, 60, 71                                */
    uint8_t  mode;                  /* 0 low, 1 medium, 2 high                   */
    char     tos[40];               /* the TOS running                           */
    char     dfname[2][ATS_NAME_MAX];
    float    fps, load;
} ats_status_t;

bool ats_run_start(const ats_media_t *md, const ats_cfg_t *cfg);
void ats_run_stop(void);
ats_run_state_t ats_run_state(void);
const char *ats_run_error(void);
void ats_run_pause(bool paused);
void ats_run_config(const ats_cfg_t *cfg);
void ats_run_reset(void);
void ats_run_insert(int drive, const ats_media_t *md);
void ats_run_eject(int drive);
void ats_run_status(ats_status_t *st);
/* the input, from any task (the worker hands it to the core between frames) */
void ats_run_key(uint8_t code, bool down);
void ats_run_mouse(int dx, int dy, uint8_t buttons);
void ats_run_joy(uint8_t bits);
/* a frame finished since *seq */
bool ats_run_frame_ready(uint32_t *seq);
/* The machine cannot keep real time now (measured each second, see
 * ats_run.c): "frames drawn: automatic" then draws every other one */
bool ats_run_behind(void);

/* the joystick's bits as the IKBD reports them */
#define ATS_JOY_UP      0x01
#define ATS_JOY_DOWN    0x02
#define ATS_JOY_LEFT    0x04
#define ATS_JOY_RIGHT   0x08
#define ATS_JOY_FIRE    0x80

/* ---------------------------------------------------------------------------
 * The picture
 * ------------------------------------------------------------------------ */
typedef struct ats_view ats_view_t;
ats_view_t *ats_view_new(void);
void ats_view_free(ats_view_t *v);
void ats_view_config(ats_view_t *v, const ats_cfg_t *c);
/* The shape of the picture shown, in low resolution pixels and lines: 320
 * x 200, or 416 x 276 with the borders */
void ats_view_crop(const ats_cfg_t *c, int *w, int *h);
/* The picture ats_view_draw() leaves: w x h pixels from dst + off, rows
 * stride apart */
typedef struct { int w, h, stride, off; } ats_pic_t;
#define ATS_PIC_W       832             /* medium with borders, or low with them x 2 (the grille) */
#define ATS_PIC_H       552             /* 276 lines x 2 (scanlines)                  */
#define ATS_PIC_PX      ((size_t)ATS_PIC_W * (ATS_PIC_H + 1))
/* Draws the machine's latest frame into dst (ATS_PIC_PX pixels). False:
 * the same frame as last time (pic still filled in). */
bool ats_view_draw(ats_view_t *v, uint16_t *dst, ats_pic_t *pic);

/* ---------------------------------------------------------------------------
 * The keyboard on the screen
 * ------------------------------------------------------------------------ */
typedef struct ats_kbd ats_kbd_t;
ats_kbd_t *ats_kbd_new(lv_obj_t *parent, int x, int y, int w, int h);
void ats_kbd_free(ats_kbd_t *k);
/* A finger: its id, where (screen coordinates), down or up. */
void ats_kbd_finger(ats_kbd_t *k, int slot, int x, int y, bool down);
bool ats_kbd_owns(ats_kbd_t *k, int x, int y);
/* The keys it holds now, as bits by scancode (128 bits). */
void ats_kbd_held(ats_kbd_t *k, uint32_t held[4]);
void ats_kbd_release(ats_kbd_t *k);
/* The part of the screen its keys changed since the last call. */
bool ats_kbd_take_dirty(ats_kbd_t *k, lv_area_t *a);
/* A real keyboard: the HID usages held and the modifiers, as scancodes. */
void ats_hwkbd_held(const uint8_t *usages, int n, uint8_t mods, uint32_t held[4], bool *menu);
/* A key's or an action's name, for the menu's choices. */
const char *ats_key_name(int key);

/* the ST's scancodes the app names */
#define STK_ESC     0x01
#define STK_BS      0x0E
#define STK_TAB     0x0F
#define STK_RETURN  0x1C
#define STK_CTRL    0x1D
#define STK_LSHIFT  0x2A
#define STK_RSHIFT  0x36
#define STK_ALT     0x38
#define STK_SPACE   0x39
#define STK_CAPS    0x3A
#define STK_F1      0x3B
#define STK_HOME    0x47
#define STK_UP      0x48
#define STK_LEFT    0x4B
#define STK_RIGHT   0x4D
#define STK_DOWN    0x50
#define STK_INSERT  0x52
#define STK_DELETE  0x53
#define STK_UNDO    0x61
#define STK_HELP    0x62
#define STK_ENTER   0x72

/* ---------------------------------------------------------------------------
 * The app
 * ------------------------------------------------------------------------ */
typedef struct ats_lib ats_lib_t;
typedef struct ats_play ats_play_t;
typedef struct ats_menu ats_menu_t;

typedef struct {
    aos_app_t  *self;
    lv_obj_t   *root;
    lv_timer_t *timer;
    ats_lib_t  *L;
    ats_play_t *G;
    ats_menu_t *M;
} ats_app_t;

void ats_lib_show(ats_app_t *a);
void ats_lib_tick(ats_app_t *a);
void ats_lib_resize(ats_app_t *a);
void ats_lib_destroy(ats_app_t *a);
/* the media list, for the menu's disk change */
int  ats_lib_media(ats_app_t *a, const ats_media_t **out);

bool ats_play_open(ats_app_t *a, const ats_media_t *md);
void ats_play_close(ats_app_t *a);
/* the machine started again with the settings as they are now (fresh_disk:
 * the disk as it came, nothing written to it kept) */
void ats_play_restart(ats_app_t *a, bool fresh_disk);
bool ats_play_is_open(ats_app_t *a);
void ats_play_tick(ats_app_t *a);
void ats_play_resize(ats_app_t *a);
bool ats_play_back(ats_app_t *a);
void ats_play_destroy(ats_app_t *a);
void ats_play_resume(ats_app_t *a);
void ats_play_apply(ats_app_t *a);
const ats_media_t *ats_play_media(ats_app_t *a);
void ats_play_sheet_area(ats_app_t *a, int *x, int *y, int *w, int *h);
ats_cfg_t *ats_play_cfg(ats_app_t *a, bool **own);

void ats_menu_open(ats_app_t *a, int tab);
void ats_menu_close(ats_app_t *a);
bool ats_menu_is_open(ats_app_t *a);
void ats_menu_step(ats_app_t *a);
void ats_menu_resize(ats_app_t *a);
enum { ATS_TAB_MACHINE, ATS_TAB_DISKS, ATS_TAB_CONTROLS, ATS_TAB_PICTURE, ATS_TAB_N };
