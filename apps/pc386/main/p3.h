/*
 * P4OS - PC 386: what the app's files share.
 *
 *   pc386.c      the app: lifecycle, icon, the timer
 *   p3_files.c   the card: the disks in pc386/, the BIOS, the settings
 *   p3_run.c     the PC in the worker, paced by the clock and the speaker;
 *                keys and the mouse in, the picture and the sound out
 *   p3_kbd.c     the PC's keyboard on the screen, and a real one mapped
 *   p3_game.c    the screen: the picture, the toolbar, the keyboard or the
 *                touchpad under it, fingers, mice, gamepads
 *   p3_menu.c    the menu: the machine, the disks, the controls
 *
 * The PC itself is Tiny386 (core/), on port/ (p3c.h).
 */
#pragma once

#include "lvgl.h"
#include "aos_app.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* the app's own functions hidden: inside the .so a call goes straight */
#if defined(__GNUC__) && !defined(__APPLE__)
#pragma GCC visibility push(hidden)
#endif

#define P3_TAG          "pc386"
#define P3_PATH_MAX     320
#define P3_NAME_MAX     64
#define P3_MEDIA_MAX    200

/* the app's colours: a grey case of the nineties and its teal desktop */
#define P3_C_BG         0x101418
#define P3_C_CARD       0x1C2328
#define P3_C_CARD2      0x2A343A
#define P3_C_TEXT       0xF2F5F7
#define P3_C_DIM        0x8A979E
#define P3_C_ACCENT     0x3FC1B0
#define P3_C_ACCENT_INK 0x04211D
#define P3_C_RED        0x5A2026

/* ---------------------------------------------------------------------------
 * Settings
 * ------------------------------------------------------------------------ */
enum { P3_OSK_ALWAYS, P3_OSK_NEVER, P3_OSK_NO_HW };
enum { P3_PAD_KEYS, P3_PAD_MOUSE };
enum { P3_PADKEY_A, P3_PADKEY_B, P3_PADKEY_L, P3_PADKEY_R, P3_PADKEY_N };
/* the drives: a floppy, two hard disks, a CD */
enum { P3_D_FLOPPY, P3_D_HD1, P3_D_HD2, P3_D_CD, P3_D_N };

typedef struct {
    /* the machine (changes wait for the next switching on) */
    uint8_t  gen;               /* 3 a 386, 4 a 486                          */
    uint8_t  fpu;               /* the maths coprocessor                     */
    uint8_t  adlib;
    uint8_t  boot;              /* P3C_BOOT_*                                */
    uint8_t  mem_mb;
    char     drive[P3_D_N][P3_NAME_MAX * 2];    /* in pc386/, "" none        */
    /* the picture */
    uint8_t  fill;              /* the picture as big as it fits, past 4:3   */
    /* the controls */
    uint8_t  osk;               /* P3_OSK_*                                  */
    uint8_t  pad;               /* P3_PAD_*: the gamepad as keys or a mouse  */
    uint16_t padkey[P3_PADKEY_N];   /* a scancode each (0xE0xx the gray ones) */
    uint8_t  touch_speed;       /* the touchpad: 1..4                        */
    uint8_t  volume;            /* 0..4                                      */
    /* not saved */
    uint8_t  test;              /* the 32-bit test instead of the disks: once */
} p3_cfg_t;

void p3_cfg_default(p3_cfg_t *c);
void p3_cfg_load(p3_cfg_t *c);
void p3_cfg_save(const p3_cfg_t *c);

/* ---------------------------------------------------------------------------
 * The card
 * ------------------------------------------------------------------------ */
enum { P3_M_FLOPPY, P3_M_HD, P3_M_CD };

typedef struct {
    char     name[P3_NAME_MAX * 2];     /* relative to pc386/                */
    uint8_t  kind;                      /* P3_M_*                             */
    uint32_t kb;
} p3_media_t;

const char *p3_root(void);              /* /sdcard/pc386                      */
void p3_folders_make(void);
void p3_pack_install(void);           /* the free disks, from the Store's pack; in the worker */
void *p3_psram(size_t n);
void  p3_ram_reserve(int mb);           /* the PC's RAM, before anything else; 0: given back */
int  p3_media_scan(p3_media_t *out, int max);
void p3_media_path(const char *name, char *out, size_t n);
/* a name nobody has for a new disk of kb: disquete1.img, disco1.img */
void p3_media_new_name(uint32_t kb, char *out, size_t n);
/* the BIOS and the VGA's */
void p3_bios(const uint8_t **bios, size_t *bios_n, const uint8_t **vga, size_t *vga_n);

/* ---------------------------------------------------------------------------
 * The PC in the worker
 * ------------------------------------------------------------------------ */
typedef enum { P3_RUN_IDLE, P3_RUN_STARTING, P3_RUN_RUNNING, P3_RUN_OFF, P3_RUN_ERROR } p3_run_state_t;

typedef struct {
    float    mips, load;        /* M instructions a second; % of the core    */
    uint32_t cycles10;          /* the board's, an instruction, tenths       */
    uint32_t ram_kb;            /* what it got                               */
    bool     disk;              /* reading or writing just now               */
    bool     unsaved;           /* writes that wait for the card             */
} p3_status_t;

bool p3_run_start(const p3_cfg_t *c);
void p3_run_stop(void);
p3_run_state_t p3_run_state(void);
const char *p3_run_error(void);
void p3_run_pause(bool paused);                     /* and its writes go to the card */
void p3_run_config(const p3_cfg_t *c);              /* the volume, while it runs */
void p3_run_reset(void);
void p3_run_key(uint16_t sc, bool down);            /* a set-1 scancode */
void p3_run_mouse(int dx, int dy, int dz, uint8_t buttons);     /* 0xFF: motion only */
void p3_run_insert(int drive, const char *name);    /* the floppy or the CD, "" ejects */
void p3_run_status(p3_status_t *st);
/* an empty disk, made by the worker when there is one */
void p3_run_make(const char *name, uint32_t kb);
int  p3_run_made(const char **err);                 /* 0 nothing, 1 busy, 2 done, 3 failed; once */
/* the picture, from LVGL's thread and only while the PC is on */
void p3_run_picture_size(int *w, int *h);
bool p3_run_picture(uint16_t *fb, int w, int h, bool whole);
/* ---------------------------------------------------------------------------
 * The keyboard on the screen (p3_kbd.c)
 * ------------------------------------------------------------------------ */
typedef struct p3_kbd p3_kbd_t;
p3_kbd_t *p3_kbd_new(lv_obj_t *parent, int x, int y, int w, int h);
void p3_kbd_free(p3_kbd_t *k);
bool p3_kbd_owns(p3_kbd_t *k, int x, int y);        /* screen coordinates */
void p3_kbd_finger(p3_kbd_t *k, int slot, int x, int y, bool down);
void p3_kbd_release(p3_kbd_t *k);
/* the keys that went down and up since the last call, as scancodes */
int  p3_kbd_events(p3_kbd_t *k, uint16_t *sc, bool *down, int max);
bool p3_kbd_take_dirty(p3_kbd_t *k, lv_area_t *a);
/* a real keyboard: HID usages to scancodes (0: none) */
uint16_t p3_hid_to_sc(uint8_t usage);
const char *p3_sc_name(uint16_t sc);
/* the keys a gamepad's buttons can be */
int  p3_pad_keys(const uint16_t **list);

/* ---------------------------------------------------------------------------
 * The app
 * ------------------------------------------------------------------------ */
typedef struct p3_play p3_play_t;
typedef struct p3_menu p3_menu_t;

typedef struct {
    aos_app_t  *self;
    lv_obj_t   *root;
    lv_timer_t *timer;
    p3_play_t  *G;
    p3_menu_t  *M;
    p3_cfg_t    cfg;
    volatile bool button_req;       /* BOOT was pressed */
    uint32_t    psram_open;         /* PSRAM free at opening, for the log at closing */
} p3_app_t;

void p3_play_open(p3_app_t *a);
void p3_play_tick(p3_app_t *a);
void p3_play_resize(p3_app_t *a);
bool p3_play_back(p3_app_t *a);
void p3_play_destroy(p3_app_t *a);
void p3_play_resume(p3_app_t *a);
void p3_play_apply(p3_app_t *a);                    /* the picture's and the controls' settings */
void p3_play_restart(p3_app_t *a, bool test);       /* the PC is switched off and on again */
void p3_play_sheet_area(p3_app_t *a, int *x, int *y, int *w, int *h);
void p3_play_quit(p3_app_t *a);
bool p3_play_button(p3_app_t *a);                   /* the BOOT button */

void p3_menu_open(p3_app_t *a, int tab);
void p3_menu_close(p3_app_t *a);
void p3_menu_free(p3_app_t *a);         /* closed, and what it keeps (the card's list) freed */
bool p3_menu_is_open(p3_app_t *a);
void p3_menu_step(p3_app_t *a);
void p3_menu_resize(p3_app_t *a);
enum { P3_TAB_PC, P3_TAB_DISKS, P3_TAB_CONTROLS, P3_TAB_N };

#if defined(__GNUC__) && !defined(__APPLE__)
#pragma GCC visibility pop
#endif
