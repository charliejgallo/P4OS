/*
 * P4OS - Linux: what the app's files share.
 *
 *   linux.c     the app: lifecycle, icon, the timer
 *   lnx_files.c  the card: the systems in linux/, the settings, the
 *               snapshots
 *   lnx_run.c    the machine (core/) in the worker: the kernel and the disk
 *               from the card, the console's bytes in and out, sleeping
 *               when Linux waits, the snapshot when the app closes
 *   lnx_ui.c     the screens: the list of systems, the console with its
 *               bar and keyboard, the menu
 *   lnx_term.c   the terminal: an xterm-like screen fed by the console
 *   lnx_view.c   the terminal drawn with LVGL, and its scrolling
 *   lnx_kbd.c    the keyboard on the screen (Esc, Tab, Ctrl, Alt, arrows,
 *               F1-F12) and the USB keyboard's keys, both as the bytes a
 *               terminal sends
 *
 * lnx_term.c, lnx_view.c and lnx_kbd.c are the SSH client's (apps/ssh), the
 * same code under this app's prefix.
 */
#pragma once

#include "lvgl.h"
#include "aos_app.h"
#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_mono.h"
#include "aos_sys_glyphs.h"
#include "aos_text_safe.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* The app's own functions hidden (no GOT, no PLT between its files); every
 * header of the firmware's or the C library's goes above, or what it
 * declares would be taken for the app's own. */
#if defined(__GNUC__) && !defined(__APPLE__)
#pragma GCC visibility push(hidden)
#endif

#define LX_TAG      "linux"
#define LX_PATH_MAX 320
#define LX_NAME_MAX 64

void *lnx_psram(size_t n);           /* zeroed; PSRAM first */
void *lnx_psram_raw(size_t n);       /* not zeroed, PSRAM only (NULL if none) */

static inline void lnx_copy(char *dst, size_t cap, const char *src)
{
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1;
    memmove(dst, src, n);
    dst[n] = '\0';
}

/* ---- settings and the card (lnx_files.c) ---- */

enum { LX_OSK_AUTO = 0, LX_OSK_ALWAYS, LX_OSK_NEVER };

typedef struct {
    uint8_t  ram_mb;            /* 0: as much as there is room for */
    uint8_t  osk;               /* LX_OSK_* */
    uint8_t  big;               /* the larger letters */
    uint8_t  save;              /* keep where it was on closing */
    char     last[LX_NAME_MAX]; /* the system opened last */
} lnx_cfg_t;

void lnx_cfg_load(lnx_cfg_t *c);
void lnx_cfg_save(const lnx_cfg_t *c);

/* A system: a folder of linux/ with a kernel (Image) and, usually, a disk
 * (rootfs.ext2 or disk.img). */
typedef struct {
    char     dir[LX_NAME_MAX];
    char     title[LX_NAME_MAX];        /* its "name" file, or the folder's */
    uint32_t kernel_kb, disk_mb;
    bool     has_disk, has_state;
} lnx_sys_t;

#define LX_SYS_MAX 12
const char *lnx_root(void);              /* /sdcard/linux */
int  lnx_sys_scan(lnx_sys_t *out, int max);
void lnx_sys_path(const lnx_sys_t *s, const char *file, char *out, size_t n);
/* the disk's file in a system's folder, "" if none */
void lnx_sys_disk(const lnx_sys_t *s, char *out, size_t n);
void lnx_folders_make(void);

/* ---- the Store's pack (lnx_pack.c) ---- */

bool lnx_pack_pending(void);            /* a pack not yet on the card */
bool lnx_pack_start(void);              /* puts it there, in the worker */
int  lnx_pack_poll(uint8_t *pct);       /* 0 none, 1 working, 2 done, -1 failed */
bool lnx_pack_disk_offer(const char *folder);   /* the pack has another disk than the folder's */
void lnx_pack_disk_keep(const char *folder);    /* the user's stays; not asked again */
bool lnx_pack_disk_start(const char *folder);   /* the pack's in its place (the user's as .old) */

/* ---- the machine in the worker (lnx_run.c) ---- */

typedef enum {
    LX_RUN_IDLE = 0,
    LX_RUN_LOADING,             /* the kernel, or a snapshot, from the card */
    LX_RUN_RUNNING,
    LX_RUN_SAVING,              /* the snapshot to the card */
    LX_RUN_OFF,                 /* Linux powered off (or the app stopped it) */
    LX_RUN_ERROR,
} lnx_run_state_t;

typedef struct {
    float    mips;              /* millions of instructions a second, busy or not */
    float    load;              /* percent of the core */
    uint32_t boot_ms;           /* since power on; frozen once at the prompt */
    uint32_t user_ms, prompt_ms;    /* when user mode, the prompt came (0 not yet) */
    uint32_t ram_mb;
    bool     resumed;           /* it came back from a snapshot */
    uint8_t  progress;          /* loading or saving, percent */
} lnx_status_t;

bool lnx_run_start(const lnx_sys_t *s, const lnx_cfg_t *c, bool resume);
/* Stops the machine; with save, its snapshot goes to the card first (the
 * call waits for it). */
void lnx_run_stop(bool save);
/* The same without waiting: the screen watches lnx_run_state() go from
 * SAVING to IDLE, then calls lnx_run_stop(false). */
void lnx_run_finish(bool save);
lnx_run_state_t lnx_run_state(void);
const char *lnx_run_error(void);
void lnx_run_pause(bool paused);
/* the terminal's size: Linux's console takes it (SIGWINCH to what runs) */
void lnx_run_size(int cols, int rows);
void lnx_run_reset(void);
void lnx_run_status(lnx_status_t *st);
/* the console: bytes typed in, and what came out since the last call */
void   lnx_run_send(const void *d, size_t n);
size_t lnx_run_take(uint8_t *out, size_t cap);
const char *lnx_run_system(void);        /* the folder of the one running */

/* ---- the terminal (lnx_term.c) ---- */

#define LX_COLS_MAX   160
#define LX_ROWS_MAX   80
#define LX_SCROLLBACK 1000

/* colours: 0-255 xterm's, LX_DEF the default of fg or bg */
#define LX_DEF 0xFFFF
enum { LX_A_BOLD = 1, LX_A_UNDER = 2, LX_A_REV = 4, LX_A_DIM = 8, LX_A_INVIS = 16 };

typedef struct {
    uint32_t ch;                /* a code point; 0 is a blank */
    uint16_t fg, bg;
    uint8_t  attr;
} lnx_cell_t;

typedef struct lnx_term lnx_term_t;

lnx_term_t *lnx_term_new(int cols, int rows);
void       lnx_term_free(lnx_term_t *t);
void       lnx_term_lock(lnx_term_t *t);
void       lnx_term_unlock(lnx_term_t *t);
/* everything below but new/free under the lock */
void       lnx_term_feed(lnx_term_t *t, const uint8_t *d, size_t n);
void       lnx_term_resize(lnx_term_t *t, int cols, int rows);
void       lnx_term_size(lnx_term_t *t, int *cols, int *rows);
const lnx_cell_t *lnx_term_row(lnx_term_t *t, int y, int back);
int        lnx_term_scrollback(lnx_term_t *t);
bool       lnx_term_cursor(lnx_term_t *t, int *x, int *y);
bool       lnx_term_take_dirty(lnx_term_t *t, uint32_t dirty[(LX_ROWS_MAX + 31) / 32]);
size_t     lnx_term_take_reply(lnx_term_t *t, uint8_t *out, size_t cap);
bool       lnx_term_app_cursor(lnx_term_t *t);
bool       lnx_term_bracketed_paste(lnx_term_t *t);
uint32_t   lnx_term_bells(lnx_term_t *t);
void       lnx_term_title(lnx_term_t *t, char *out, size_t n);

/* ---- the terminal on the screen (lnx_view.c) ---- */

typedef struct lnx_view lnx_view_t;
lnx_view_t *lnx_view_create(lv_obj_t *parent, lnx_term_t *term, bool big);
void       lnx_view_delete(lnx_view_t *v);
lv_obj_t  *lnx_view_obj(lnx_view_t *v);
void       lnx_view_set_size(lnx_view_t *v, int32_t w, int32_t h, int *cols, int *rows);
void       lnx_view_refresh(lnx_view_t *v);
void       lnx_view_to_bottom(lnx_view_t *v);
void       lnx_view_on_tap(lnx_view_t *v, void (*cb)(void *), void *user);

/* ---- keys (lnx_kbd.c) ---- */

enum {
    LX_K_UP = 0x110001, LX_K_DOWN, LX_K_RIGHT, LX_K_LEFT, LX_K_HOME, LX_K_END, LX_K_PGUP, LX_K_PGDN,
    LX_K_INS, LX_K_DEL, LX_K_ESC, LX_K_TAB, LX_K_BTAB, LX_K_ENTER, LX_K_BS, LX_K_F1,   /* F1..F12 follow */
};
enum { LX_M_SHIFT = 1, LX_M_CTRL = 2, LX_M_ALT = 4 };
size_t lnx_key_bytes(uint32_t key, uint8_t mods, bool app_cursor, char out[16]);

typedef struct lnx_kbd lnx_kbd_t;
lnx_kbd_t *lnx_kbd_create(lv_obj_t *parent, int32_t w, bool land,
                        void (*send)(void *user, uint32_t key, uint8_t mods),
                        void (*on_hide)(void *user), void *user);
int32_t   lnx_kbd_height(const lnx_kbd_t *k);
void      lnx_kbd_delete(lnx_kbd_t *k);
bool      lnx_hwkey(uint32_t key, uint8_t hid_mods, uint32_t *out_key, uint8_t *out_mods);

/* ---- the screens (lnx_ui.c) ---- */

void lnx_ui_create(aos_app_t *self, lv_obj_t *root);
void lnx_ui_destroy(void);
bool lnx_ui_back(void);
void lnx_ui_resize(lv_obj_t *root);
void lnx_ui_tick(void);
void lnx_ui_button(void);
void lnx_ui_show(bool shown);
