/*
 * P4OS - Celulares: phones and tablets over ADB and fastboot, by the USB
 * host or by Wi-Fi.
 *
 * Three layers:
 *   cel_adb.c   the connection: one I/O thread owns the transport (TCP or
 *               the raw USB interface), speaks ADB's messages, signs in with
 *               the board's key (cel_rsa.c) and multiplexes the streams;
 *               any thread opens, reads and writes streams through rings
 *   cel_job.c   the service thread: finds phones on the USB host, makes the
 *               key once, and runs the jobs the screens ask for (a shell
 *               command, a file down or up, an install, a screenshot,
 *               fastboot's commands) one at a time
 *   cel_ui*.c   the screens, in LVGL's thread: they read what the jobs
 *               left and the live streams (logcat, the console)
 */
#pragma once

#include "aos_hal.h"
#include "cel_rsa.h"
/* big buffers to PSRAM on the board; plain malloc in the simulator. Both
 * are freed with free(). */
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
#include "esp_heap_caps.h"
#else
#include <stdlib.h>
#define heap_caps_malloc(n, caps) malloc(n)
#define MALLOC_CAP_SPIRAM 0
#endif
#include "lvgl.h"

#include <stdbool.h>
#include <stdint.h>

#define CEL_ID      "aos.celulares"
#define CEL_DIR     "celulares"            /* on the card: captures, logs, apks, images */
#define CEL_ADB_PORT 5555
#define CEL_FB_PORT  5554

/* ---- the transport ---- */

enum { CEL_TR_NONE, CEL_TR_TCP, CEL_TR_USB };

typedef struct {
    int kind;
    int tcp;
    aos_usb_raw_t *usb;
    uint8_t ep_in, ep_out;
    int mps;
    bool streaming;
} cel_tr_t;

/* what the USB scan found */
enum { CEL_USB_ADB = 1, CEL_USB_FASTBOOT = 2 };
typedef struct {
    uint8_t addr, kind, intf, ep_in, ep_out;
    uint16_t vid, pid, mps;
    char name[64];
} cel_usbdev_t;

bool cel_tr_tcp(cel_tr_t *t, const char *host, int port, char *why, int wlen);
bool cel_tr_usb(cel_tr_t *t, const cel_usbdev_t *d, char *why, int wlen);
int  cel_tr_send(cel_tr_t *t, const void *data, int len, int timeout_ms);   /* len, or < 0 */
int  cel_tr_recv(cel_tr_t *t, void *buf, int max, int timeout_ms);          /* > 0, 0 timeout, < 0 gone */
void cel_tr_close(cel_tr_t *t);

/* ---- ADB ---- */

enum {
    CEL_OFF,            /* nothing */
    CEL_CONNECTING,     /* transport up, CNXN sent */
    CEL_AUTH,           /* the phone is asking its user about our key */
    CEL_ONLINE,
    CEL_FAILED,         /* see why */
};

#define CEL_STREAMS 8

typedef struct {
    volatile int state;
    char why[120];
    char where[64];                 /* "USB" or "10.0.0.5:5555" */
    char model[48], device[48], product[48];
    char features[200];
    uint32_t maxdata, version;
    bool usb;
    uint8_t usb_addr;
    uint32_t t_conn;                /* uptime when it came online */
} cel_adb_info_t;

/* connect in the background; false if one is up already or no key */
bool cel_adb_connect_tcp(const char *host, int port);
bool cel_adb_connect_usb(const cel_usbdev_t *d);
void cel_adb_disconnect(void);                     /* returns once the I/O thread is gone */
void cel_adb_info(cel_adb_info_t *out);
int  cel_adb_state(void);
bool cel_adb_has_feature(const char *f);

/* streams: an id > 0 or -1. open queues the OPEN and returns at once;
 * rx/tx 0 for the defaults (64 KB each) */
int  cel_open(const char *service, int rx_bytes, int tx_bytes);
/* 1 open, 0 still opening, -1 refused or closed */
int  cel_open_state(int id);
int  cel_wait_open(int id, int timeout_ms);       /* 1 open, else -1 (refused, closed or late) */
bool cel_is_closed(int id);                        /* closed by the phone, or the link went */
/* bytes read, 0 none in time, -1 closed and drained */
int  cel_read(int id, void *buf, int max, int timeout_ms);
/* fills buf exactly or fails (-1) */
bool cel_read_full(int id, void *buf, int len, int timeout_ms);
/* queues for sending: all of it (len) once it fits, -1 if closed or late */
int  cel_write(int id, const void *buf, int len, int timeout_ms);
/* the bytes waiting to be read */
int  cel_rx_avail(int id);
/* true while there are bytes not yet acknowledged by the phone */
bool cel_tx_busy(int id);
void cel_close(int id);                            /* id is invalid after this */

/* run a shell command and keep what it printed (\r\n made \n), up to cap
 * - 1 bytes, NUL-terminated; the bytes or -1. exec: for binary output. */
int  cel_shell(const char *cmd, char *out, int cap, int timeout_ms);
/* the same, any service ("exec:screencap -p", "reboot:bootloader") */
int  cel_service(const char *service, char *out, int cap, int timeout_ms);

/* ---- the key ---- */

/* loads it from the preferences or makes one (seconds): from the service thread */
bool cel_key_ready(void);
bool cel_key_load_or_make(volatile bool *cancel);
bool cel_key_new(volatile bool *cancel);
const cel_rsa_t *cel_key(void);
void cel_key_fingerprint(char *out, int cap);

/* ---- sync: files (cel_sync.c), from the service thread ---- */

typedef struct {
    char name[128];
    uint32_t mode, size, mtime;
} cel_dent_t;

#define CEL_S_ISDIR(m) (((m) & 0170000) == 0040000)
#define CEL_S_ISLNK(m) (((m) & 0170000) == 0120000)
#define CEL_S_ISREG(m) (((m) & 0170000) == 0100000)

typedef void (*cel_progress_t)(uint32_t done, uint32_t total);

int  cel_sync_open(void);                                       /* a stream, -1 */
void cel_sync_close(int s);
bool cel_sync_stat(int s, const char *path, uint32_t *mode, uint32_t *size, uint32_t *mtime);
/* the entries, without . and ..; how many, or -1 */
int  cel_sync_list(int s, const char *path, cel_dent_t *out, int max);
bool cel_sync_recv(int s, const char *remote, const char *local, uint32_t size, cel_progress_t prog,
                   volatile bool *cancel, char *why, int wlen);
bool cel_sync_send(int s, const char *local, const char *remote, uint32_t mode, cel_progress_t prog,
                   volatile bool *cancel, char *why, int wlen);

/* ---- fastboot (cel_fb.c) ---- */

typedef struct {
    volatile int state;             /* CEL_OFF, CEL_CONNECTING, CEL_ONLINE, CEL_FAILED */
    char why[120];
    char where[64];
    bool usb;
    uint8_t usb_addr;
} cel_fb_info_t;

bool cel_fb_connect_tcp(const char *host, int port, char *why, int wlen);
bool cel_fb_connect_usb(const cel_usbdev_t *d, char *why, int wlen);
void cel_fb_disconnect(void);
void cel_fb_info(cel_fb_info_t *out);
int  cel_fb_state(void);
/* one command: true on OKAY, its text in resp; INFO lines to info_cb */
bool cel_fb_cmd(const char *cmd, char *resp, int rlen, void (*info_cb)(const char *line, void *ud), void *ud,
                int timeout_ms);
/* download an image file and flash it to a partition */
bool cel_fb_flash(const char *part, const char *path, cel_progress_t prog, volatile bool *cancel, char *why,
                  int wlen);

/* ---- the service thread and its jobs (cel_job.c) ---- */

enum {
    CEL_JOB_NONE,
    CEL_JOB_INFO,
    CEL_JOB_PKGS,
    CEL_JOB_UNINSTALL,
    CEL_JOB_INSTALL,
    CEL_JOB_LS,
    CEL_JOB_PULL,
    CEL_JOB_PUSH,
    CEL_JOB_RM,
    CEL_JOB_MKDIR,
    CEL_JOB_SHOT,
    CEL_JOB_REBOOT,
    CEL_JOB_TCPIP,
    CEL_JOB_FB_VARS,
    CEL_JOB_FB_FLASH,
    CEL_JOB_FB_CMD,
    CEL_JOB_NEWKEY,
    CEL_JOB_FB_CONNECT,
    CEL_JOB_SHELL,
};

/* the phone's sheet */
typedef struct {
    bool valid;
    char maker[40], model[48], brand[40], device[40];
    char release[16], sdk[8], patch[16], build[64], serial[40], abi[32];
    char screen[24], density[8];
    int battery, bat_temp, bat_mv;      /* -1 unknown; tenths of a degree; mV */
    char bat_status[24], bat_power[24];
    uint32_t data_total_k, data_used_k;
    char ip[48];
    char uptime[48];
} cel_info_t;

typedef struct {
    char name[96];
    bool system;
} cel_pkg_t;

#define CEL_LS_MAX   400
#define CEL_PKG_MAX  600
#define CEL_VARS_MAX 8192

/* what the screens see; under cel_lock() */
typedef struct {
    int job;                    /* running, CEL_JOB_NONE when idle */
    const char *job_key;        /* N_("Bajando %s"), translated by the screen */
    char job_arg[96];
    uint32_t done, total;       /* progress, bytes */
    uint32_t seq;               /* moves when any result below changes */
    int last_job;               /* the last one finished */
    bool last_ok;
    const char *last_key;       /* N_(), may take last_detail as its %s; NULL: nothing to say */
    char last_detail[160];

    bool key_ready, key_making;
    char key_fp[52];

    cel_usbdev_t usb[4];        /* phones on the host now */
    int nusb;

    cel_info_t info;
    uint32_t info_seq;
    cel_pkg_t *pkgs;            /* PSRAM */
    int npkgs;
    uint32_t pkgs_seq;
    char ls_path[256];
    cel_dent_t *ls;             /* PSRAM */
    int nls;
    bool ls_ok;
    uint32_t ls_seq;
    char shot_path[160];        /* the capture on the card, decoded below */
    uint16_t *shot_px;          /* RGB565 from aos_hal_image_decode */
    int shot_w, shot_h, shot_src_w, shot_src_h;
    uint32_t shot_seq;
    char *vars;                 /* fastboot's getvar all, "k: v\n"... */
    int nvars;
    uint32_t vars_seq;
} cel_jobs_t;

extern cel_jobs_t CEL_JOBS;
void cel_lock(void);
void cel_unlock(void);

bool cel_svc_start(void);
void cel_svc_stop(void);
/* false when one is running already */
bool cel_job(int job, const char *a, const char *b, int w, int h);
void cel_job_cancel(void);
uint32_t cel_now_ms(void);
/* the card's folder of the app, made if missing: "/sdcard/celulares" */
const char *cel_card_dir(void);
/* the last connection the user chose, for the scan not to reconnect what
 * the user disconnected */
void cel_usb_forget(uint8_t addr);
void cel_set_auto(bool on);

/* ---- the screens (cel_ui*.c) ---- */

enum { CEL_TAB_INFO, CEL_TAB_LOG, CEL_TAB_SHELL, CEL_TAB_FILES, CEL_TAB_APPS, CEL_TAB_SCREEN, CEL_TAB_COUNT };

typedef struct {
    lv_obj_t *root, *content, *sheet;
    lv_obj_t *conn_dot, *conn_lbl, *conn_btn, *conn_btn_lbl, *status;
    lv_obj_t *tabs[CEL_TAB_COUNT];
    lv_obj_t *tabbar;
    lv_timer_t *timer;
    int32_t W, H, cw, ch;
    bool land;
    int tab;
    int mode;                   /* what the content shows: 0 adb tabs, 1 fastboot, 2 nothing */
    uint32_t seen_seq;
    bool boot_click;
} cel_ui_t;

extern cel_ui_t CEL_UI;

lv_obj_t *cel_btn(lv_obj_t *parent, const char *glyph, const char *text, lv_event_cb_t cb, void *ud);
lv_obj_t *cel_card(lv_obj_t *parent);
lv_obj_t *cel_sheet_open(const char *title);
void      cel_sheet_close(void);
void      cel_text_entry(const char *title, const char *value, const char *hint, lv_keyboard_mode_t mode,
                         void (*done)(const char *));
/* a question with a red button; done runs only on yes */
void      cel_confirm(const char *title, const char *text, const char *yes, void (*done)(void *), void *ud);
/* a file of the card's celulares folder ending in ext (".apk", ".img"),
 * chosen from a list */
void      cel_pick_file(const char *title, const char *ext, void (*done)(const char *path));
/* *ref = NULL when o is deleted (a tab's widgets go with lv_obj_clean) */
void      cel_forget_on_delete(lv_obj_t *o, lv_obj_t **ref);
void      cel_ui_rebuild(void);
void      cel_ui_set_tab(int tab);
void      cel_ui_status(void);
void      cel_fmt_size(uint32_t kb_or_bytes, bool kb, char *out, int cap);

/* each tab: build into the content, and refresh from the timer */
void cel_info_build(lv_obj_t *p);
void cel_info_refresh(bool force);
void cel_log_build(lv_obj_t *p);
void cel_log_refresh(void);
void cel_log_pump(void);        /* reads logcat even with another tab in front */
void cel_log_stop(void);
void cel_log_free(void);
void cel_shell_build(lv_obj_t *p);
void cel_shell_refresh(void);
void cel_shell_pump(void);
void cel_shell_stop(void);
void cel_shell_free(void);
void cel_files_build(lv_obj_t *p);
void cel_files_refresh(bool force);
void cel_apps_build(lv_obj_t *p);
void cel_apps_refresh(bool force);
void cel_screen_build(lv_obj_t *p);
void cel_screen_refresh(bool force);
void cel_screen_free(void);
void cel_fb_build(lv_obj_t *p);
void cel_fb_refresh(bool force);
void cel_conn_sheet(void);
const char *cel_why_text(const char *why);
/* the portal's page: lines in, logcat and the console out */
void cel_web_pump(void);
void cel_log_web_text(char **out, int *len);
void cel_shell_web_text(char **out, int *len);
bool cel_shell_send(const char *text);
bool cel_log_running(void);
void cel_log_start(void);
