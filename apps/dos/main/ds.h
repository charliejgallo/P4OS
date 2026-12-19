/*
 * P4OS - DOS: what the app's files share.
 *
 *   dos.c        the app: lifecycle, icon, the timer
 *   ds_files.c   the card: FreeDOS on dos/c the first time, the disks in
 *                dos/, the settings
 *   ds_run.c     the PC in the worker, paced by the clock and the speaker;
 *                keys, the mouse and the joystick in, frames and sound out
 *   ds_view.c    the picture: colour or a monitor's phosphor, scanlines,
 *                a CRT's mask, brightness
 *   ds_kbd.c     the PC's keyboard on the screen, and a real one mapped
 *   ds_game.c    the screen: the picture, the toolbar, the keyboard or the
 *                touchpad under it, fingers, mice, gamepads
 *   ds_menu.c    the menu: disks, the machine, the picture, the controls
 *
 * and the PC itself, which knows nothing of these (xt.h).
 */
#pragma once

#include "lvgl.h"
#include "aos_app.h"
#include "xt.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* the app's own functions hidden too (see xt.h) */
#if defined(__GNUC__) && !defined(__APPLE__)
#pragma GCC visibility push(hidden)
#endif

#define DS_TAG          "dos"
#define DS_PATH_MAX     320
#define DS_NAME_MAX     64
#define DS_MEDIA_MAX    300

/* the app's colours: a PC's beige and a DOS prompt's grey */
#define DS_C_BG         0x101014
#define DS_C_CARD       0x1E1E26
#define DS_C_CARD2      0x2C2C38
#define DS_C_TEXT       0xF2F2F7
#define DS_C_DIM        0x8E8E99
#define DS_C_ACCENT     0x4FA3E0
#define DS_C_ACCENT_INK 0x05182A
#define DS_C_RED        0xD8303A

/* ---------------------------------------------------------------------------
 * Settings
 * ------------------------------------------------------------------------ */
enum { DS_PAL_COLOR, DS_PAL_GREEN, DS_PAL_AMBER, DS_PAL_WHITE, DS_PAL_N };
enum { DS_OSK_ALWAYS, DS_OSK_NEVER, DS_OSK_NO_HW };
enum { DS_PAD_KEYS, DS_PAD_GAMEPORT };
enum { DS_SPEED_XT, DS_SPEED_TURBO, DS_SPEED_AT8, DS_SPEED_AT12, DS_SPEED_AT20, DS_SPEED_MAX, DS_SPEED_N };
enum { DS_PADKEY_A, DS_PADKEY_B, DS_PADKEY_L, DS_PADKEY_R, DS_PADKEY_N };

typedef struct {
    /* the machine (changes restart it) */
    uint8_t  cpu;               /* XT_CPU_*                                 */
    uint8_t  speed;             /* DS_SPEED_*: the clock                    */
    uint8_t  video;             /* XT_VID_*                                 */
    uint8_t  adlib, sb;
    uint8_t  mouse;             /* the serial mouse on COM1                 */
    uint8_t  boot_a;            /* boot A: first                            */
    uint16_t mem_kb;
    uint16_t ext_kb;            /* the 286's above 1 MB: 0, 1024, 2048, 4096 */
    /* the drives: a file or folder in dos/, "" none */
    char     drive[XT_DRIVES][DS_NAME_MAX * 2];
    /* the picture */
    uint8_t  palette;           /* DS_PAL_*                                 */
    uint8_t  scan;              /* scanlines: 0 off, 1 soft, 2 strong       */
    uint8_t  mask;              /* a CRT's grille: 0 off, 1, 2              */
    uint8_t  bright;            /* 60..140 percent                          */
    uint8_t  fill;              /* the picture as big as it fits, past 4:3  */
    /* the controls */
    uint8_t  osk;               /* DS_OSK_*                                 */
    uint8_t  pad;               /* DS_PAD_*: the gamepad as keys or a joystick */
    uint16_t padkey[DS_PADKEY_N];   /* a scancode each (0xE0xx the gray ones) */
    uint8_t  touch_speed;       /* the touchpad: 1..4                        */
    uint8_t  volume;            /* 0..4                                      */
} ds_cfg_t;

void ds_cfg_default(ds_cfg_t *c);
void ds_cfg_load(ds_cfg_t *c);
void ds_cfg_save(const ds_cfg_t *c);
uint32_t ds_speed_khz(int speed, int cpu);
const char *ds_speed_name(int speed);

/* ---------------------------------------------------------------------------
 * The card
 * ------------------------------------------------------------------------ */
enum { DS_M_FLOPPY, DS_M_HD, DS_M_FOLDER };

typedef struct {
    char     name[DS_NAME_MAX * 2];     /* relative to dos/                  */
    uint8_t  kind;                      /* DS_M_*                             */
    uint32_t kb;
} ds_media_t;

const char *ds_root(void);              /* /sdcard/dos                        */
void ds_folders_make(void);
void *ds_psram(size_t n);
/* FreeDOS into dos/c, when it is not there; again (its own files) with force */
bool ds_freedos_install(bool force);
/* the disks and folders in dos/ */
int  ds_media_scan(ds_media_t *out, int max);
void ds_media_path(const char *name, char *out, size_t n);

/* ---------------------------------------------------------------------------
 * The PC in the worker
 * ------------------------------------------------------------------------ */
typedef enum { DS_RUN_IDLE, DS_RUN_STARTING, DS_RUN_RUNNING, DS_RUN_ERROR } ds_run_state_t;

typedef struct {
    float    fps, load, mhz;
    uint8_t  disk_busy;         /* the folder is being written to the card  */
    uint8_t  floppy_led;
    bool     boot_failed;
    int      mode;              /* the video mode the BIOS set                */
} ds_status_t;

bool ds_run_start(const ds_cfg_t *c);
void ds_run_stop(void);
ds_run_state_t ds_run_state(void);
const char *ds_run_error(void);
void ds_run_pause(bool paused);
void ds_run_config(const ds_cfg_t *c);              /* volume and such, while it runs */
void ds_run_reset(void);                            /* Ctrl+Alt+Del's: the PC starts again */
void ds_run_key(uint16_t sc, bool down);            /* a set-1 scancode */
void ds_run_mouse(int dx, int dy, uint8_t buttons);
void ds_run_joy(int x, int y, uint8_t buttons);
/* a disk into a drive (0 A:, 1 B:), "" ejects; the hard disks need a restart */
void ds_run_insert(int drive, const char *name);
/* the newest picture: w x h palette indices and their colours */
typedef struct {
    uint8_t  *px;
    uint32_t  pal[256];
    int       w, h;
    bool      mono;
} ds_frame_t;
bool ds_run_frame(ds_frame_t *out, uint32_t *seq);
void ds_run_status(ds_status_t *st);
void ds_run_sync(void);                             /* the folder to the card, now */

/* ---------------------------------------------------------------------------
 * The picture
 * ------------------------------------------------------------------------ */
typedef struct ds_view ds_view_t;
ds_view_t *ds_view_new(void);
void ds_view_free(ds_view_t *v);
void ds_view_config(ds_view_t *v, const ds_cfg_t *c);
/* the factors (kx, ky) a frame of w x h is drawn at for a box */
void ds_view_factor(const ds_view_t *v, int w, int h, int box_w, int box_h, int *kx, int *ky);
/* draws the frame into dst (w*kx by h*ky, RGB565) */
void ds_view_draw(ds_view_t *v, const ds_frame_t *f, uint16_t *dst, int kx, int ky);
const char *ds_palette_name(int p);
uint32_t ds_palette_swatch(int p, int i);           /* for the menu: four colours */

/* ---------------------------------------------------------------------------
 * The keyboard on the screen (ds_kbd.c)
 * ------------------------------------------------------------------------ */
typedef struct ds_kbd ds_kbd_t;
ds_kbd_t *ds_kbd_new(lv_obj_t *parent, int x, int y, int w, int h);
void ds_kbd_free(ds_kbd_t *k);
bool ds_kbd_owns(ds_kbd_t *k, int x, int y);        /* screen coordinates */
void ds_kbd_finger(ds_kbd_t *k, int slot, int x, int y, bool down);
void ds_kbd_release(ds_kbd_t *k);
/* the keys that went down and up since the last call, as scancodes */
int  ds_kbd_events(ds_kbd_t *k, uint16_t *sc, bool *down, int max);
bool ds_kbd_take_dirty(ds_kbd_t *k, lv_area_t *a);
/* a real keyboard: HID usages to scancodes (0: none) */
uint16_t ds_hid_to_sc(uint8_t usage);
const char *ds_sc_name(uint16_t sc);
/* the keys a gamepad's buttons can be */
int  ds_pad_keys(const uint16_t **list);

/* ---------------------------------------------------------------------------
 * The app
 * ------------------------------------------------------------------------ */
typedef struct ds_play ds_play_t;
typedef struct ds_menu ds_menu_t;

typedef struct {
    aos_app_t  *self;
    lv_obj_t   *root;
    lv_timer_t *timer;
    ds_play_t  *G;
    ds_menu_t  *M;
    ds_cfg_t    cfg;
    volatile bool button_req;       /* BOOT was pressed */
    uint32_t    psram_open;         /* PSRAM free at opening, for the log at closing */
} ds_app_t;

void ds_play_open(ds_app_t *a);
void ds_play_tick(ds_app_t *a);
void ds_play_resize(ds_app_t *a);
bool ds_play_back(ds_app_t *a);
void ds_play_destroy(ds_app_t *a);
void ds_play_resume(ds_app_t *a);
void ds_play_apply(ds_app_t *a);                    /* the picture's and the controls' settings */
void ds_play_restart(ds_app_t *a);                  /* the machine's: the PC is switched on again */
void ds_play_sheet_area(ds_app_t *a, int *x, int *y, int *w, int *h);
void ds_play_quit(ds_app_t *a);
bool ds_play_button(ds_app_t *a);                   /* the BOOT button */

void ds_menu_open(ds_app_t *a, int tab);
void ds_menu_close(ds_app_t *a);
void ds_menu_free(ds_app_t *a);         /* closed, and what it keeps (the card's list) freed */
bool ds_menu_is_open(ds_app_t *a);
void ds_menu_step(ds_app_t *a);
void ds_menu_resize(ds_app_t *a);
enum { DS_TAB_PC, DS_TAB_DISKS, DS_TAB_PICTURE, DS_TAB_CONTROLS, DS_TAB_N };

#if defined(__GNUC__) && !defined(__APPLE__)
#pragma GCC visibility pop
#endif
