/*
 * P4OS - ADB: phones and tablets over ADB and fastboot, by the USB
 * host or by Wi-Fi.
 *
 * Three layers:
 *   adb_conn.c   the connection: one I/O thread owns the transport (TCP or
 *               the raw USB interface), speaks ADB's messages, signs in with
 *               the board's key (adb_rsa.c) and multiplexes the streams;
 *               any thread opens, reads and writes streams through rings
 *   adb_job.c   the service thread: finds phones on the USB host, makes the
 *               key once, and runs the jobs the screens ask for (a shell
 *               command, a file down or up, an install, a screenshot,
 *               fastboot's commands) one at a time
 *   adb_ui*.c   the screens, in LVGL's thread: they read what the jobs
 *               left and the live streams (logcat, the console)
 */
#pragma once

#include "aos_hal.h"
#include "adb_rsa.h"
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

#define ADB_ID      "aos.adb"
#define ADB_DIR     "adb"            /* on the card: captures, logs, apks, images */
#define ADB_PORT 5555
#define ADB_FB_PORT  5554

/* ---- the transport ---- */

enum { ADB_TR_NONE, ADB_TR_TCP, ADB_TR_USB };

typedef struct {
    int kind;
    int tcp;
    aos_usb_raw_t *usb;
    uint8_t ep_in, ep_out;
    int mps;
    bool streaming;
} adb_tr_t;

/* what the USB scan found */
enum { ADB_USB_ADB = 1, ADB_USB_FASTBOOT = 2 };
typedef struct {
    uint8_t addr, kind, intf, ep_in, ep_out;
    uint16_t vid, pid, mps;
    char name[64];
} adb_usbdev_t;

bool adb_tr_tcp(adb_tr_t *t, const char *host, int port, char *why, int wlen);
bool adb_tr_usb(adb_tr_t *t, const adb_usbdev_t *d, char *why, int wlen);
int  adb_tr_send(adb_tr_t *t, const void *data, int len, int timeout_ms);   /* len, or < 0 */
int  adb_tr_recv(adb_tr_t *t, void *buf, int max, int timeout_ms);          /* > 0, 0 timeout, < 0 gone */
void adb_tr_close(adb_tr_t *t);

/* ---- ADB ---- */

enum {
    ADB_OFF,            /* nothing */
    ADB_CONNECTING,     /* transport up, CNXN sent */
    ADB_AUTH,           /* the phone is asking its user about our key */
    ADB_ONLINE,
    ADB_FAILED,         /* see why */
};

#define ADB_STREAMS 8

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
} adb_conn_info_t;

/* connect in the background; false if one is up already or no key */
bool adb_conn_connect_tcp(const char *host, int port);
bool adb_conn_connect_usb(const adb_usbdev_t *d);
void adb_conn_disconnect(void);                     /* returns once the I/O thread is gone */
void adb_conn_info(adb_conn_info_t *out);
int  adb_conn_state(void);
bool adb_conn_has_feature(const char *f);

/* streams: an id > 0 or -1. open queues the OPEN and returns at once;
 * rx/tx 0 for the defaults (64 KB each) */
int  adb_open(const char *service, int rx_bytes, int tx_bytes);
/* 1 open, 0 still opening, -1 refused or closed */
int  adb_open_state(int id);
int  adb_wait_open(int id, int timeout_ms);       /* 1 open, else -1 (refused, closed or late) */
bool adb_is_closed(int id);                        /* closed by the phone, or the link went */
/* bytes read, 0 none in time, -1 closed and drained */
int  adb_read(int id, void *buf, int max, int timeout_ms);
/* fills buf exactly or fails (-1) */
bool adb_read_full(int id, void *buf, int len, int timeout_ms);
/* queues for sending: all of it (len) once it fits, -1 if closed or late */
int  adb_write(int id, const void *buf, int len, int timeout_ms);
/* the bytes waiting to be read */
int  adb_rx_avail(int id);
/* true while there are bytes not yet acknowledged by the phone */
bool adb_tx_busy(int id);
void adb_close(int id);                            /* id is invalid after this */

/* run a shell command and keep what it printed (\r\n made \n), up to cap
 * - 1 bytes, NUL-terminated; the bytes or -1. exec: for binary output. */
int  adb_shell(const char *cmd, char *out, int cap, int timeout_ms);
/* the same, any service ("exec:screencap -p", "reboot:bootloader") */
int  adb_service(const char *service, char *out, int cap, int timeout_ms);

/* ---- the key ---- */

/* loads it from the preferences or makes one (seconds): from the service thread */
bool adb_key_ready(void);
bool adb_key_load_or_make(volatile bool *cancel);
bool adb_key_new(volatile bool *cancel);
const adb_rsa_t *adb_key(void);
void adb_key_fingerprint(char *out, int cap);

/* ---- sync: files (adb_sync.c), from the service thread ---- */

typedef struct {
    char name[128];
    uint32_t mode, size, mtime;
} adb_dent_t;

#define ADB_S_ISDIR(m) (((m) & 0170000) == 0040000)
#define ADB_S_ISLNK(m) (((m) & 0170000) == 0120000)
#define ADB_S_ISREG(m) (((m) & 0170000) == 0100000)

typedef void (*adb_progress_t)(uint32_t done, uint32_t total);

int  adb_sync_open(void);                                       /* a stream, -1 */
void adb_sync_close(int s);
bool adb_sync_stat(int s, const char *path, uint32_t *mode, uint32_t *size, uint32_t *mtime);
/* the entries, without . and ..; how many, or -1 */
int  adb_sync_list(int s, const char *path, adb_dent_t *out, int max);
bool adb_sync_recv(int s, const char *remote, const char *local, uint32_t size, adb_progress_t prog,
                   volatile bool *cancel, char *why, int wlen);
bool adb_sync_send(int s, const char *local, const char *remote, uint32_t mode, adb_progress_t prog,
                   volatile bool *cancel, char *why, int wlen);

/* ---- fastboot (adb_fb.c) ---- */

typedef struct {
    volatile int state;             /* ADB_OFF, ADB_CONNECTING, ADB_ONLINE, ADB_FAILED */
    char why[120];
    char where[64];
    bool usb;
    uint8_t usb_addr;
} adb_fb_info_t;

bool adb_fb_connect_tcp(const char *host, int port, char *why, int wlen);
bool adb_fb_connect_usb(const adb_usbdev_t *d, char *why, int wlen);
void adb_fb_disconnect(void);
void adb_fb_info(adb_fb_info_t *out);
int  adb_fb_state(void);
/* one command: true on OKAY, its text in resp; INFO lines to info_cb */
bool adb_fb_cmd(const char *cmd, char *resp, int rlen, void (*info_cb)(const char *line, void *ud), void *ud,
                int timeout_ms);
/* download an image file and flash it to a partition */
bool adb_fb_flash(const char *part, const char *path, adb_progress_t prog, volatile bool *cancel, char *why,
                  int wlen);

/* ---- the service thread and its jobs (adb_job.c) ---- */

enum {
    ADB_JOB_NONE,
    ADB_JOB_INFO,
    ADB_JOB_PKGS,
    ADB_JOB_UNINSTALL,
    ADB_JOB_INSTALL,
    ADB_JOB_LS,
    ADB_JOB_PULL,
    ADB_JOB_PUSH,
    ADB_JOB_RM,
    ADB_JOB_MKDIR,
    ADB_JOB_SHOT,
    ADB_JOB_REBOOT,
    ADB_JOB_TCPIP,
    ADB_JOB_FB_VARS,
    ADB_JOB_FB_FLASH,
    ADB_JOB_FB_CMD,
    ADB_JOB_NEWKEY,
    ADB_JOB_FB_CONNECT,
    ADB_JOB_SHELL,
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
} adb_info_t;

typedef struct {
    char name[96];
    bool system;
} adb_pkg_t;

#define ADB_LS_MAX   400
#define ADB_PKG_MAX  600
#define ADB_VARS_MAX 8192

/* what the screens see; under adb_lock() */
typedef struct {
    int job;                    /* running, ADB_JOB_NONE when idle */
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

    adb_usbdev_t usb[4];        /* phones on the host now */
    int nusb;

    adb_info_t info;
    uint32_t info_seq;
    adb_pkg_t *pkgs;            /* PSRAM */
    int npkgs;
    uint32_t pkgs_seq;
    char ls_path[256];
    adb_dent_t *ls;             /* PSRAM */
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
} adb_jobs_t;

extern adb_jobs_t ADB_JOBS;
void adb_lock(void);
void adb_unlock(void);

bool adb_svc_start(void);
void adb_svc_stop(void);
/* false when one is running already */
bool adb_job(int job, const char *a, const char *b, int w, int h);
void adb_job_cancel(void);
uint32_t adb_now_ms(void);
/* the card's folder of the app, made if missing: "/sdcard/adb" */
const char *adb_card_dir(void);
/* the last connection the user chose, for the scan not to reconnect what
 * the user disconnected */
void adb_usb_forget(uint8_t addr);
void adb_set_auto(bool on);

/* ---- the screens (adb_ui*.c) ---- */

enum { ADB_TAB_INFO, ADB_TAB_LOG, ADB_TAB_SHELL, ADB_TAB_FILES, ADB_TAB_APPS, ADB_TAB_SCREEN, ADB_TAB_COUNT };

typedef struct {
    lv_obj_t *root, *content, *sheet;
    lv_obj_t *conn_dot, *conn_lbl, *conn_btn, *conn_btn_lbl, *status;
    lv_obj_t *tabs[ADB_TAB_COUNT];
    lv_obj_t *tabbar;
    lv_timer_t *timer;
    int32_t W, H, cw, ch;
    bool land;
    int tab;
    int mode;                   /* what the content shows: 0 adb tabs, 1 fastboot, 2 nothing */
    uint32_t seen_seq;
    bool boot_click;
} adb_ui_t;

extern adb_ui_t ADB_UI;

lv_obj_t *adb_btn(lv_obj_t *parent, const char *glyph, const char *text, lv_event_cb_t cb, void *ud);
lv_obj_t *adb_card(lv_obj_t *parent);
lv_obj_t *adb_sheet_open(const char *title);
void      adb_sheet_close(void);
void      adb_text_entry(const char *title, const char *value, const char *hint, lv_keyboard_mode_t mode,
                         void (*done)(const char *));
/* a question with a red button; done runs only on yes */
void      adb_confirm(const char *title, const char *text, const char *yes, void (*done)(void *), void *ud);
/* a file of the card's adb folder ending in ext (".apk", ".img"),
 * chosen from a list */
void      adb_pick_file(const char *title, const char *ext, void (*done)(const char *path));
/* *ref = NULL when o is deleted (a tab's widgets go with lv_obj_clean) */
void      adb_forget_on_delete(lv_obj_t *o, lv_obj_t **ref);
void      adb_ui_rebuild(void);
void      adb_ui_set_tab(int tab);
void      adb_ui_status(void);
void      adb_fmt_size(uint32_t kb_or_bytes, bool kb, char *out, int cap);

/* each tab: build into the content, and refresh from the timer */
void adb_info_build(lv_obj_t *p);
void adb_info_refresh(bool force);
void adb_log_build(lv_obj_t *p);
void adb_log_refresh(void);
void adb_log_pump(void);        /* reads logcat even with another tab in front */
void adb_log_stop(void);
void adb_log_free(void);
void adb_shell_build(lv_obj_t *p);
void adb_shell_refresh(void);
void adb_shell_pump(void);
void adb_shell_stop(void);
void adb_shell_free(void);
void adb_files_build(lv_obj_t *p);
void adb_files_refresh(bool force);
void adb_apps_build(lv_obj_t *p);
void adb_apps_refresh(bool force);
void adb_screen_build(lv_obj_t *p);
void adb_screen_refresh(bool force);
void adb_screen_free(void);
void adb_fb_build(lv_obj_t *p);
void adb_fb_refresh(bool force);
void adb_conn_sheet(void);
const char *adb_why_text(const char *why);
/* the portal's page: lines in, logcat and the console out */
void adb_web_pump(void);
void adb_log_web_text(char **out, int *len);
void adb_shell_web_text(char **out, int *len);
bool adb_shell_send(const char *text);
bool adb_log_running(void);
void adb_log_start(void);
