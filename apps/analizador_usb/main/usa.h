/*
 * P4OS - USB analyser: what the app's files share.
 *
 * One thread does all the talking to the devices (usa_io.c): it follows the
 * host's list, reads a little of each new device for the list (its serial
 * number, what it says it draws), and for the device on screen opens it,
 * reads every descriptor, string and HID report descriptor, and then runs
 * whatever the screen asks: a control request by hand, a HID interface's
 * reports live, a bulk speed test. The UI (LVGL's thread) only posts
 * requests and copies results, under usa_lock().
 *
 * A device a system driver holds (keyboard, pendrive, webcam...) is shown
 * all the same, read-only and without opening it: what the host read when
 * it came (aos_hal_usb_descriptors, aos_hal_usb_device_detail) and the
 * reports the HID driver receives (aos_hal_usb_hid_watch), with no request
 * reaching the device. Only when the user asks for more (reread, a control
 * request by hand) is it opened, and then only requests that read go out
 * (device to host, standard or class), nothing claimed, nothing written.
 */
#pragma once

#include "lvgl.h"
#include "aos_hal.h"

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#define USA_APP_ID   "aos.analizador_usb"
#define USA_OWNER    "analyzer"          /* what the board's list and Settings show it is used for */

#define USA_DEV_MAX  16
#define USA_CFG_MAX  4
#define USA_LANG_MAX 8
#define USA_STR_MAX  64
#define USA_HID_MAX  6
#define USA_HIST_MAX 24
#define USA_HLOG     10              /* live HID reports kept */
#define USA_RPT_MAX  64              /* a live report's bytes kept */

/* ---- a device in the list ---- */

typedef struct {
    aos_usb_dev_t d;                /* as the host lists it */
    uint32_t key;                   /* address, VID and PID: a new device at the same address is another one */
    bool     probed, probe_failed;
    bool     system;                /* a system driver holds it: read-only */
    char     uses[40];              /* the system's uses, without ours */
    char     other[24];             /* another app's mark, "" none */
    uint16_t bcd_usb;
    uint8_t  dclass, dsub, dproto;  /* the device descriptor's */
    uint16_t max_ma;                /* what its active configuration says it draws */
    bool     self_powered, has_power;
    /* the hub it hangs from (aos_hal_usb_device_detail) */
    uint8_t  hub_addr, hub_ports;
    int8_t   hub_power;              /* 1 own supply, 0 bus-powered, -1 not known */
    uint16_t hub_vid, hub_pid;
    char     hub_product[48];
    uint8_t  nconf;
    char     vendor[48], product[64], serial[64];
    /* when it is a hub itself (the host lists them, class 0x09) */
    bool     is_hub;
    uint8_t  own_ports;              /* its downstream ports, 0 not known yet */
    int8_t   own_power;              /* 1 own supply, 0 bus-powered, -1 not known */
} usa_dev_t;

/* ---- one device, read whole ---- */

typedef struct {
    uint8_t  index;
    uint16_t lang;
    char     text[128];             /* UTF-8, as the device sent it */
} usa_str_t;

typedef struct {
    uint8_t  intf;
    uint8_t  ep_in, ep_out;         /* 0: none */
    uint16_t in_mps;
    uint8_t  in_interval;
    uint8_t  sub, proto;
    uint8_t *rd;                    /* the report descriptor (PSRAM), NULL if it could not be read */
    int      rd_len, rd_want;
    int      rd_err;                /* the AOS_USB_RAW_ code when it failed */
} usa_hidif_t;

typedef struct {
    uint8_t  addr;
    usa_dev_t info;
    uint8_t  dev[18];
    int      dev_len;
    uint8_t  qual[10];
    int      qual_len;              /* 0: the device stalled it (it only runs at one speed) */
    uint8_t *bos;
    int      bos_len;
    uint8_t *cfg[USA_CFG_MAX];      /* PSRAM */
    int      cfg_len[USA_CFG_MAX];
    int      ncfg;
    int      active;                /* bConfigurationValue in use, -1 unknown */
    uint16_t langs[USA_LANG_MAX];
    int      nlangs;
    usa_str_t *str;                 /* USA_STR_MAX (PSRAM) */
    int      nstr;
    usa_hidif_t hid[USA_HID_MAX];
    int      nhid;
    bool     light;                 /* what the host read when it came, nothing asked of the device */
    char     error[96];             /* "" all read */
} usa_detail_t;

/* ---- the descriptor tree (usa_desc.c) ---- */

enum {
    USA_N_DEVICE, USA_N_QUALIFIER, USA_N_BOS, USA_N_BOSCAP, USA_N_CONFIG, USA_N_IAD, USA_N_INTERFACE,
    USA_N_ENDPOINT, USA_N_HID, USA_N_CS_INTF, USA_N_CS_EP, USA_N_OTHER,
};

typedef struct {
    uint8_t  kind;
    uint8_t  depth;
    int8_t   cfg;                   /* the configuration's index, -1 device level */
    uint16_t off, len;              /* where in its bytes */
    uint8_t  icls, isub, iproto;    /* the interface it is in */
    uint8_t  intf, alt;
    uint16_t cls_ver;               /* bcdADC, bcdUVC... from the class header before it */
} usa_node_t;

typedef struct {
    const char *name;
    char value[64];
    char meaning[200];
    uint8_t str_index;              /* > 0: the field is a string's index */
} usa_field_t;

typedef void (*usa_field_cb)(void *ud, const usa_field_t *f);

int  usa_desc_nodes(const usa_detail_t *d, usa_node_t *out, int max);
const uint8_t *usa_node_bytes(const usa_detail_t *d, const usa_node_t *n);
void usa_node_title(const usa_detail_t *d, const usa_node_t *n, char *out, size_t cap);
void usa_node_fields(const usa_detail_t *d, const usa_node_t *n, usa_field_cb cb, void *ud);
/* every string index the descriptors name */
int  usa_desc_string_refs(const usa_detail_t *d, uint8_t *out, int max);

const char *usa_class_name(uint8_t cls);
void usa_class_text(uint8_t cls, uint8_t sub, uint8_t proto, char *out, size_t cap);
const char *usa_lang_name(uint16_t lang);
const char *usa_speed_name(uint8_t speed);
const char *usa_port_name(uint8_t port);
const char *usa_string(const usa_detail_t *d, uint8_t index);       /* the first language's, NULL none */
void usa_uses_text(const char *uses, char *out, size_t cap);        /* the board's tokens, translated */
void usa_power_text(const usa_dev_t *v, char *out, size_t cap, lv_color_t *color);

/* ---- HID (usa_hid.c) ---- */

#define USA_HF_MAX 96
#define USA_HF_USAGES 16

typedef struct {
    uint8_t  kind;                  /* 0 input, 1 output, 2 feature */
    uint8_t  report_id;
    uint16_t bit_off;               /* in the report, after the ID byte */
    uint8_t  size;
    uint16_t count;
    uint16_t flags;
    uint16_t page;
    uint32_t umin, umax;            /* a range (umax >= umin), or 0, 0 */
    uint32_t usages[USA_HF_USAGES]; /* page << 16 | usage */
    uint8_t  nusages;
    int32_t  lmin, lmax;
    uint32_t unit;
    int8_t   unit_exp;
    uint32_t app;                   /* the application collection's usage */
} usa_hfield_t;

typedef struct {
    usa_hfield_t f[USA_HF_MAX];
    int  nf;
    bool ids;                       /* reports carry an ID byte */
    int  bytes[3][256];             /* each report's length in bytes, by kind and ID; 0 none */
    char error[64];
} usa_hparse_t;

/* the items, one line each ("05 01   Usage Page (Generic Desktop)"), into out */
int  usa_hid_listing(const uint8_t *rd, int len, char *out, int cap);
void usa_hid_parse(const uint8_t *rd, int len, usa_hparse_t *p);
/* the fields of one kind, a line each */
int  usa_hid_fields_text(const usa_hparse_t *p, char *out, int cap);
/* a report as it came (ID byte first when there are IDs), decoded */
int  usa_hid_decode(const usa_hparse_t *p, const uint8_t *r, int len, char *out, int cap);
void usa_hid_usage_name(uint32_t usage, char *out, size_t cap);     /* page << 16 | id */
const char *usa_hid_page_name(uint16_t page);
uint32_t usa_hid_app_usage(const uint8_t *rd, int len);             /* the first application collection's */

/* ---- the thread and what it shares (usa_io.c) ---- */

enum { USA_BULK_LOOP = 0, USA_BULK_WRITE, USA_BULK_READ };

typedef struct {
    uint8_t  type, req;
    uint16_t value, index, length;
    uint8_t  out[64];               /* data for a host-to-device request */
    int      out_len;
} usa_setup_t;

typedef struct {
    usa_setup_t s;
    int      result;                /* bytes, or AOS_USB_RAW_ */
    uint8_t *data;                  /* what came back (PSRAM), result bytes */
    uint32_t t_ms;
    uint32_t took_us;
} usa_ctlrec_t;

/* what the thread is doing with the device on screen */
enum { USA_DET_NONE = 0, USA_DET_OPENING, USA_DET_READING, USA_DET_READY, USA_DET_OPEN_FAILED, USA_DET_GONE,
       USA_DET_NOMEM };
enum { USA_HID_OFF = 0, USA_HID_INTR, USA_HID_CTRL, USA_HID_CTRL_CLAIM_FAILED, USA_HID_GONE, USA_HID_NOHANDLE,
       USA_HID_WATCH };
enum { USA_BULK_IDLE = 0, USA_BULK_RUNNING, USA_BULK_DONE, USA_BULK_CLAIM_FAILED, USA_BULK_GONE, USA_BULK_NOMEM,
       USA_BULK_NOHANDLE, USA_BULK_STOPPED };

typedef struct {
    uint8_t  addr, intf, ep_in;
    uint16_t in_mps;
    bool     by_control;            /* the system holds it: the driver's copy, else GET_REPORT */
    uint8_t  ids[16], lens[16];     /* the input reports to ask for, and their lengths */
    int      nids;
} usa_hidreq_t;

typedef struct {
    /* the list */
    bool     host_on;
    usa_dev_t devs[USA_DEV_MAX];
    int      ndevs;
    /* what a hub has and the host could not take (a slow device behind a
     * fast hub: no transaction translator), from aos_hal_usb_refused */
    aos_usb_refused_t refused[8];
    int      nrefused;
    uint32_t list_gen;

    /* the device on screen: the UI sets want; the thread opens it, reads it
     * and puts the result in det_new, which the UI takes (and frees) */
    uint8_t  want_addr;
    uint32_t want_key;
    bool     want_reload;
    bool     want_full;             /* reread asking the device itself, also one the system holds */
    usa_detail_t *det_new;
    int      det_state;
    uint32_t det_gen;

    /* control requests by hand */
    bool     ctl_pending, ctl_busy;
    usa_setup_t ctl;
    usa_ctlrec_t hist[USA_HIST_MAX];    /* newest first */
    int      nhist;
    uint32_t hist_gen;

    /* live HID */
    bool     hid_on, hid_restart;
    usa_hidreq_t hreq;
    int      hid_state;
    uint8_t  hlog[USA_HLOG][USA_RPT_MAX];
    uint8_t  hlog_len[USA_HLOG];
    uint32_t hlog_ms[USA_HLOG];
    int      nhlog;
    uint32_t hid_reports, hid_errors, hid_dropped, hid_t0;
    uint32_t hid_gen;

    /* bulk speed test */
    bool     bulk_on;
    int      bulk_mode, bulk_size, bulk_secs;
    uint8_t  bulk_intf, bulk_alt, bulk_out, bulk_in;
    int      bulk_state;
    uint64_t bulk_tx, bulk_rx;
    uint32_t bulk_t0, bulk_ms, bulk_errors, bulk_mismatch, bulk_timeouts;
    uint32_t bulk_gen;

    bool     quit;
} usa_shared_t;

extern usa_shared_t usa_sh;

void usa_lock(void);
void usa_unlock(void);
bool usa_io_start(void);
void usa_io_stop(void);                 /* waits for the thread */
void usa_io_select(uint8_t addr, uint32_t key);     /* 0: none */
void usa_io_reread(void);                           /* the device on screen, asking it everything */
void usa_io_control(const usa_setup_t *s);
void usa_io_hid(const usa_hidreq_t *r);     /* NULL: stop */
void usa_io_bulk(bool on, int mode, int size, int secs, uint8_t intf, uint8_t alt, uint8_t out, uint8_t in);
void usa_io_clear_history(void);
void *usa_alloc(size_t n);              /* zeroed, PSRAM on the board */
void  usa_free(void *p);
uint32_t usa_ms(void);
const char *usa_result_text(int r);     /* "STALL", "tiempo agotado"... */
/* UTF-16LE (a string descriptor's body) to UTF-8 */
void usa_utf16_to_utf8(const uint8_t *s, int n, char *out, size_t cap);
/* a known loopback test device (Gadget Zero, FX2's bulkloop...) */
bool usa_known_loopback(uint16_t vid, uint16_t pid);

/* ---- the report on the card (usa_report.c) ---- */

const char *usa_report_dir(void);
/* writes <dir>/<name>.txt and/or .json; the path of the last one in path */
bool usa_report_save(const usa_detail_t *d, bool txt, bool json, char *path, size_t cap);

/* ---- the UI ---- */

typedef struct {
    lv_obj_t *root;
    int32_t   W, H;
    bool      land;
    lv_obj_t *sheet;
    lv_timer_t *timer;

    /* which screen */
    bool      in_dev;
    uint8_t   sel_addr;
    uint32_t  sel_key;
    int       tab;

    /* the list */
    lv_obj_t *list, *list_status;
    uint32_t  list_gen_shown;
    uint32_t  list_sig;

    /* the device */
    usa_detail_t *det;              /* taken from usa_sh.det_new; NULL while it is read */
    int       det_state_shown;
    lv_obj_t *dev_title, *dev_sub, *dev_status, *content, *tabs_row;
    lv_obj_t *tab_btn[5];
    uint32_t  det_gen_shown;
    usa_node_t *nodes;
    int       nnodes;
    uint8_t  *expanded;             /* by node */
    usa_hparse_t *hp;               /* the chosen HID interface's, parsed */
    int       hid_sel;
    char     *txt;                  /* a big scratch for listings (PSRAM) */

    /* the tabs' live bits */
    lv_obj_t *hid_live, *hid_btn_lbl, *hid_stat;
    uint32_t  hid_gen_shown;
    lv_obj_t *ctl_rows[6], *ctl_resp, *ctl_hist, *ctl_send;
    uint32_t  hist_gen_shown;
    int       hist_sel;
    usa_setup_t form;
    lv_obj_t *bulk_res, *bulk_btn_lbl;
    uint32_t  bulk_gen_shown;
    int       bulk_mode, bulk_size, bulk_pair;
    bool      bulk_ok_unknown;      /* the user said it is a loopback device */
} usa_ui_t;

extern usa_ui_t usa_ui;

enum { USA_TAB_DESC = 0, USA_TAB_STR, USA_TAB_HID, USA_TAB_CTL, USA_TAB_BULK, USA_TAB_COUNT };

/* usa_app.c: shared widgets */
lv_obj_t *usa_btn(lv_obj_t *parent, const char *glyph, const char *text, lv_event_cb_t cb, void *ud);
lv_obj_t *usa_pill(lv_obj_t *parent, const char *text, bool on, lv_event_cb_t cb, void *ud);
lv_obj_t *usa_card(lv_obj_t *parent);
lv_obj_t *usa_text(lv_obj_t *parent, const char *text, const lv_font_t *font, lv_color_t color);
lv_obj_t *usa_column(lv_obj_t *parent, int32_t w, int32_t h);
lv_obj_t *usa_sheet_open(const char *title);
void      usa_sheet_close(void);
void      usa_hexpad(const char *title, uint32_t value, int digits, void (*done)(uint32_t v, void *ud), void *ud);
void      usa_text_entry(const char *title, const char *value, void (*done)(const char *));
void      usa_show_list(void);
void      usa_show_device(uint8_t addr, uint32_t key);
bool      usa_finger_down(void);
void      usa_safe(char *out, size_t cap, const char *in);      /* a device's text, ready for a label */

/* usa_list.c */
void usa_list_build(lv_obj_t *root);
void usa_list_refresh(bool force);

/* usa_dev.c */
void usa_dev_build(lv_obj_t *root);
void usa_dev_refresh(bool force);
void usa_dev_set_tab(int tab);
void usa_dev_free(void);
void usa_dev_set_tab_later(int tab);     /* from an event inside the tab */
void usa_tab_async(void *arg);
void usa_tree_async(void *arg);
void usa_detail_free(usa_detail_t *d);
bool usa_dev_tab_ok(int tab);

/* usa_tools.c: the HID, control and bulk tabs */
void usa_hid_build(lv_obj_t *c);
void usa_hid_refresh(bool force);
void usa_ctl_build(lv_obj_t *c);
void usa_ctl_refresh(bool force);
void usa_bulk_build(lv_obj_t *c);
void usa_bulk_refresh(bool force);
/* the bulk pairs a device has: interface, alt and endpoints */
typedef struct { uint8_t intf, alt, out, in; uint16_t mps; } usa_bulkpair_t;
int  usa_bulk_pairs(const usa_detail_t *d, usa_bulkpair_t *out, int max);
