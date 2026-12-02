/*
 * P4OS - Central MQTT (aos.mqttx): an MQTT explorer with a broker of its own
 * on the board, bridged to another broker. What the pieces share.
 *
 *   mqttx.c        the app: life cycle, the timer, the portal's live channel,
 *                  running hidden while the broker is on
 *   mqx_util.c     PSRAM, topic filters, JSON pretty printing, numbers, text
 *   mqx_cfg.c      mqttx.txt on the card (the settings, the bridge's rules, the
 *                  saved publications) and the secrets in the preferences
 *   mqx_link.c     an MQTT client (3.1.1 or 5, plain or TLS over aos_tls) in a
 *                  thread of its own: the explorer's own connection and the
 *                  bridge's connection to the other broker
 *   mqx_broker.c   the broker (3.1.1, QoS 0 and 1, retained, wills,
 *                  keepalive) in a thread of its own, and the bridge's rules
 *   mqx_store.c    the explorer's table of topics: last payload, counts,
 *                  history, the numbers to chart
 *   mqx_ui*.c      the screens: Explorar, Publicar, Broker, Conexión
 *
 * Threads. The broker's thread owns its clients; the bridge's link thread
 * hands what comes from the other broker to the broker through its queue,
 * and the broker hands the link what goes out through the link's queue. The
 * explorer's table is written by whoever feeds it (the broker's thread or the
 * explorer's link) under its own lock, and read by LVGL's task under the same
 * lock. Nothing in a thread touches LVGL or calls _().
 */
#pragma once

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
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MQX_APP_ID   "aos.mqttx"
#define MQX_TAG      "mqttx"

#define MQX_TOPIC    256        /* the longest topic kept (longer ones are cut) */
#define MQX_HOST     64
#define MQX_USER     64
#define MQX_PASS     96
#define MQX_CID      64
#define MQX_PATH     128
#define MQX_SUBS     8          /* the explorer's filters */
#define MQX_RULES    16         /* the bridge's rules */
#define MQX_PREFIX   64
#define MQX_SAVED    24         /* saved publications */
#define MQX_SAVED_PAY 512
#define MQX_PKT_MAX  (256 * 1024)   /* the biggest packet taken, in or out */

/* where the explorer's topics come from */
enum { MQX_SRC_BOARD = 0, MQX_SRC_SYSTEM, MQX_SRC_CUSTOM };
/* who put a message into the broker */
enum { MQX_FROM_CLIENT = 0, MQX_FROM_APP, MQX_FROM_BRIDGE };
/* a rule's direction */
enum { MQX_DIR_OUT = 0, MQX_DIR_IN, MQX_DIR_BOTH };

/* ---- util ---------------------------------------------------------------------------------- */

void *mqx_alloc(size_t n);                  /* PSRAM first, zeroed */
void  mqx_free(void *p);
char *mqx_strdup(const char *s);
void  mqx_copy(char *dst, size_t n, const char *src);
void  mqx_cat(char *dst, size_t n, const char *a, const char *b, const char *c);
uint32_t mqx_now(void);                     /* ms, uptime */
uint32_t mqx_hash(const void *p, size_t n);
bool  mqx_match(const char *filter, const char *topic);
bool  mqx_filter_ok(const char *f);
bool  mqx_topic_ok(const char *t);          /* a topic one can publish to */
int   mqx_split_filters(const char *csv, char out[][MQX_TOPIC], int max);
bool  mqx_is_number(const char *p, size_t n, float *out);
bool  mqx_is_text(const uint8_t *p, size_t n);
/* JSON re-indented with two spaces; anything else copied. Always ended. */
void  mqx_pretty(const char *in, size_t n, char *out, size_t out_n);
/* the numbers in a JSON object, as "a.b" paths down to two levels */
int   mqx_json_numbers(const char *p, size_t n, char names[][32], float *vals, int max);
/* for the screen: one line of a payload, emoji made drawable */
void  mqx_preview(char *out, size_t n, const uint8_t *p, uint32_t len, int max_chars);
void  mqx_fmt_ago(char *out, size_t n, uint32_t ms);       /* "hace 3 s" */
void  mqx_fmt_bytes(char *out, size_t n, uint32_t b);
void  mqx_fmt_dur(char *out, size_t n, uint32_t s);
void  mqx_fmt_num(char *out, size_t n, float v);
void  mqx_fmt_rate(char *out, size_t n, float v);          /* one decimal */

/* a JSON string, escaped, appended at out+*o (never past n) */
void  mqx_js_str(char *out, size_t n, size_t *o, const char *s, size_t len);
void  mqx_js_raw(char *out, size_t n, size_t *o, const char *fmt, ...);

/* the MQTT wire: a length, a string */
int   mqx_put_len(uint8_t *b, uint32_t n);                 /* bytes written, 1..4 */
int   mqx_get_len(const uint8_t *b, uint32_t avail, uint32_t *n);   /* bytes used; 0 more needed; -1 bad */
uint8_t *mqx_put_str(uint8_t *b, const char *s, uint16_t n);

/* ---- a queue of messages between threads ------------------------------------------------- */

typedef struct mqx_msg_s {
    struct mqx_msg_s *next;
    char     *topic;            /* both inside the same block */
    uint8_t  *pay;
    uint32_t  plen;
    uint8_t   qos, retain, from;
} mqx_msg_t;

typedef struct {
    void      *mx;
    mqx_msg_t *head, *tail;
    int        n, max;
    uint32_t   dropped;
} mqx_queue_t;

mqx_msg_t *mqx_msg_new(const char *topic, const void *p, uint32_t n, int qos, bool retain, int from);
void       mqx_queue_init(mqx_queue_t *q, int max);
bool       mqx_queue_put(mqx_queue_t *q, mqx_msg_t *m);     /* takes it; false (and frees it) when full */
mqx_msg_t *mqx_queue_get(mqx_queue_t *q);
void       mqx_queue_clear(mqx_queue_t *q);

/* ---- settings (mqx_cfg.c) ---------------------------------------------------------------- */

typedef struct {
    char host[MQX_HOST];
    int  port;
    bool tls;
    int  ver;                   /* 4 (3.1.1) or 5 */
    char user[MQX_USER];
    char pass[MQX_PASS];        /* from the preferences, never in the file */
    char cid[MQX_CID];          /* "" = made up */
    int  keepalive;
    char ca[MQX_PATH];          /* a PEM on the card to trust instead of the bundle, "" none */
} mqx_server_t;

typedef struct {
    char    pat[MQX_TOPIC];
    uint8_t dir, qos;
    char    lpre[MQX_PREFIX], rpre[MQX_PREFIX];
} mqx_rule_t;

typedef struct {
    char    topic[MQX_TOPIC];
    char    pay[MQX_SAVED_PAY];
    uint8_t qos;
    bool    retain;
} mqx_saved_t;

typedef struct {
    int          src;                   /* MQX_SRC_* */
    mqx_server_t ex;                    /* the explorer's own broker (MQX_SRC_CUSTOM) */
    char         ex_sub[MQX_SUBS * 40]; /* its filters, comma-separated */
    bool         bk_on;
    int          bk_port, bk_max;
    char         bk_user[MQX_USER], bk_pass[MQX_PASS];
    bool         br_on, br_system;      /* the bridge; to the board's MQTT broker or br */
    mqx_server_t br;
    mqx_rule_t   rules[MQX_RULES];
    int          nrules;
    mqx_saved_t  saved[MQX_SAVED];
    int          nsaved;
    char         idtag[8];              /* four hex digits, made once: the client ids */
} mqx_cfg_t;

void     mqx_cfg_defaults(mqx_cfg_t *c);
void     mqx_cfg_load(mqx_cfg_t *c);
bool     mqx_cfg_save(const mqx_cfg_t *c);
uint32_t mqx_cfg_stamp(void);           /* the file's date and size, to notice the portal's edits */
void     mqx_cfg_path(char *out, size_t n);
/* the board's own MQTT settings (the system's client): host "" when none */
void     mqx_system_server(mqx_server_t *s);
/* the server the explorer / the bridge use now, with its password */
bool     mqx_ex_server(const mqx_cfg_t *c, mqx_server_t *s);
bool     mqx_br_server(const mqx_cfg_t *c, mqx_server_t *s);
void     mqx_secret_set(const char *key, const char *v);
int      mqx_rule_parse(const char *line, mqx_rule_t *r);  /* 1 ok */
void     mqx_rule_text(const mqx_rule_t *r, char *out, size_t n);

/* ---- the client (mqx_link.c) -------------------------------------------------------------- */

enum {
    MQX_L_OFF = 0, MQX_L_NONET, MQX_L_CONNECTING, MQX_L_UP, MQX_L_REFUSED, MQX_L_ERROR,
};

typedef struct mqx_link_s mqx_link_t;
typedef void (*mqx_link_rx_t)(mqx_link_t *l, const char *topic, const uint8_t *p, uint32_t n, int qos,
                              bool retain);
typedef void (*mqx_link_up_t)(mqx_link_t *l);

/* why a link is not up: the thread keeps a code and the screen says it (no _() in threads) */
enum {
    MQX_E_NONE = 0, MQX_E_DNS, MQX_E_CONNECT, MQX_E_TLS, MQX_E_NOTIME, MQX_E_CA, MQX_E_PROTO,
    MQX_E_TIMEOUT, MQX_E_CLOSED, MQX_E_AUTH, MQX_E_ID, MQX_E_VERSION, MQX_E_REFUSED, MQX_E_SERVER,
    MQX_E_NOHOST, MQX_E_PING,
};

typedef struct {
    int      state;
    int      ecode, earg;       /* MQX_E_*, and its number (a CONNACK's code) */
    char     detail[112];       /* the TLS's reason, a broker's own words */
    uint32_t rx, tx, connects, drops, since_ms;
    uint32_t pending, subs_refused;
    int32_t  ping_ms;
    bool     v5;
} mqx_link_info_t;

mqx_link_t *mqx_link_new(const char *name);
/* (re)starts it with these settings and filters (each with its QoS) */
bool  mqx_link_start(mqx_link_t *l, const mqx_server_t *s, const char filters[][MQX_TOPIC], const uint8_t *qos,
                     int nf, mqx_link_rx_t rx, mqx_link_up_t up, void *user);
void  mqx_link_stop(mqx_link_t *l);                     /* waits for the thread */
void  mqx_link_free(mqx_link_t *l);
bool  mqx_link_running(mqx_link_t *l);
bool  mqx_link_publish(mqx_link_t *l, const char *topic, const void *p, uint32_t n, int qos, bool retain);
void  mqx_link_info(mqx_link_t *l, mqx_link_info_t *out);
void *mqx_link_user(mqx_link_t *l);
const char *mqx_link_state_text(int st);                /* _() of it, from LVGL's task */
void  mqx_link_err_text(const mqx_link_info_t *i, char *out, size_t n);

/* ---- the broker (mqx_broker.c) ------------------------------------------------------------ */

#define MQX_RATE_N 60

typedef struct {
    char     id[MQX_CID];
    char     peer[24];
    char     user[24];
    uint32_t since_ms;
    uint16_t keepalive;
    uint16_t nsubs;
    char     subs[200];         /* the first ones, comma-separated */
    uint32_t rx, tx;
    bool     will, persistent;
} mqx_bk_client_t;

typedef struct {
    bool     on;                /* the thread is running */
    bool     listening;
    int      ecode;             /* 0, or why it does not listen: 1 the port is taken, 2 no sockets */
    int      port;
    int      nclients, max;
    int      sessions;          /* persistent sessions kept for clients gone */
    int      retained;
    uint32_t retained_bytes;
    uint32_t rx, tx, refused;   /* messages in / out since it started; connections turned away */
    float    rx_s, tx_s;        /* the last second */
    float    rate[MQX_RATE_N];  /* messages in per second, oldest first */
    uint32_t up_ms;
    /* the bridge */
    bool     br_on;
    mqx_link_info_t br;
    uint32_t br_out, br_in, br_echo;
    char     br_host[MQX_HOST + 8];
} mqx_bk_info_t;

bool  mqx_broker_start(const mqx_cfg_t *c);             /* also restarts it with new settings */
void  mqx_broker_stop(void);
void  mqx_broker_free(void);                             /* stops it and lets go of everything */
bool  mqx_broker_running(void);
/* from any thread: into the broker as if a client had published it */
bool  mqx_broker_publish(const char *topic, const void *p, uint32_t n, int qos, bool retain, int from);
void  mqx_broker_info(mqx_bk_info_t *out);
int   mqx_broker_clients(mqx_bk_client_t *out, int max);
/* the explorer on the board's broker: every message routed is handed to it */
void  mqx_broker_tap(bool on);

/* ---- the explorer's table (mqx_store.c) --------------------------------------------------- */

#define MQX_TOPICS   1200
#define MQX_KEEP     2048       /* bytes of each payload kept */
#define MQX_HIST     12         /* the last values, as text */
#define MQX_HIST_TXT 64
#define MQX_SER      4          /* numeric series per topic */
#define MQX_SER_N    48         /* points in each */

enum { MQX_K_EMPTY = 0, MQX_K_TEXT, MQX_K_NUMBER, MQX_K_JSON, MQX_K_BINARY };

typedef struct {
    uint32_t ms[MQX_HIST];
    uint32_t len[MQX_HIST];
    char     txt[MQX_HIST][MQX_HIST_TXT];
    uint8_t  n, head;
    /* the numbers: the payload itself, or up to MQX_SER fields of a JSON object */
    char     sname[MQX_SER][32];
    float    sv[MQX_SER][MQX_SER_N];
    uint32_t sms[MQX_SER_N];
    uint8_t  ns, sn, shead;
} mqx_hist_t;

typedef struct {
    char       *topic;
    uint8_t    *pay;
    uint32_t    plen, real_len, cap;
    uint32_t    count, first_ms, last_ms, seq;
    uint8_t     qos, kind;
    bool        retained;
    mqx_hist_t *h;
} mqx_topic_t;

void mqx_store_init(void);
void mqx_store_free(void);
void mqx_store_clear(void);
void mqx_store_lock(void);
void mqx_store_unlock(void);
void mqx_store_ingest(const char *topic, const uint8_t *p, uint32_t n, int qos, bool retain);
uint32_t mqx_store_version(void);
int  mqx_store_count(void);
mqx_topic_t *mqx_store_at(int i);         /* under the lock; NULL when free */
int  mqx_store_find(const char *topic);
uint32_t mqx_store_msgs(void);
void mqx_store_filters(const char *csv);   /* the explorer's subscription, also applied to the board's broker */
bool mqx_store_wanted(const char *topic);

/* what the list shows */
typedef struct {
    uint32_t kinds;             /* bits 1 << MQX_K_*; 0 all */
    bool     retained, hide_sys;
    char     find[48];          /* a search: a flat list of every topic with it in its name */
} mqx_view_t;

typedef struct {
    char     name[96];
    bool     folder;
    int      idx;               /* the topic, when not a folder */
    uint8_t  kind;
    uint32_t topics, msgs, last_ms, seq;
} mqx_node_t;

bool mqx_view_pass(const mqx_topic_t *t, const mqx_view_t *v);
/* the children of a path ("" the root), folders and topics, by name; under the lock */
int  mqx_store_level(const char *path, const mqx_view_t *v, mqx_node_t *out, int max, int *total);
float mqx_store_rate(void);               /* messages a second, the last few seconds */

/* ---- the explorer's feed (mqttx.c) -------------------------------------------------------- */

void mqx_feed_restart(void);            /* the source or its settings changed */
bool mqx_feed_publish(const char *topic, const void *p, uint32_t n, int qos, bool retain);
void mqx_feed_info(int *state, char *err, size_t en, char *where, size_t wn);
void mqx_bg_sync(void);                 /* the broker went on or off: start with the board or not */
void mqx_cfg_commit(void);              /* save, and apply what changed */

/* ---- the app ------------------------------------------------------------------------------ */

enum { MQX_TAB_TREE = 0, MQX_TAB_PUB, MQX_TAB_BROKER, MQX_TAB_CONN, MQX_TABS };

typedef struct {
    aos_app_t *self;
    lv_obj_t  *root;
    int32_t    W, H;
    bool       land, hidden;
    int        tab;
    mqx_cfg_t  cfg;
    uint32_t   cfg_stamp;
    mqx_link_t *ex;                     /* the explorer's own connection */
    /* the publish form, kept across tabs */
    char       pub_topic[MQX_TOPIC];
    char       pub_pay[MQX_SAVED_PAY];
    uint8_t    pub_qos;
    bool       pub_retain;
} mqx_app_t;

extern mqx_app_t mqx;

/* ---- the screens -------------------------------------------------------------------------- */

void mqx_ui_build(void);                /* the whole app, the current tab */
void mqx_ui_tab(int tab);
void mqx_ui_tick(void);                 /* from the timer, ~4 times a second */
bool mqx_ui_back(void);

/* pieces (mqx_ui.c) */
lv_obj_t *mqx_box(lv_obj_t *parent, int32_t w, int32_t h);
lv_obj_t *mqx_card(lv_obj_t *parent, int32_t w);
lv_obj_t *mqx_text(lv_obj_t *parent, const char *t, const lv_font_t *f, lv_color_t c, int32_t w);
lv_obj_t *mqx_wrap(lv_obj_t *parent, const char *t, const lv_font_t *f, lv_color_t c, int32_t w);
lv_obj_t *mqx_pill(lv_obj_t *parent, const char *glyph, const char *text, lv_color_t bg, lv_event_cb_t cb,
                   void *ud);
lv_obj_t *mqx_chip(lv_obj_t *parent, const char *text, bool on, lv_event_cb_t cb, void *ud);
void      mqx_chip_paint(lv_obj_t *chip, bool on);
lv_obj_t *mqx_round(lv_obj_t *parent, const char *glyph, lv_event_cb_t cb, void *ud);
lv_obj_t *mqx_col(lv_obj_t *parent, int32_t w, int32_t h);   /* a scrolling column */
lv_obj_t *mqx_row(lv_obj_t *parent, int32_t w, int32_t h);
lv_obj_t *mqx_switch(lv_obj_t *parent, bool on, lv_event_cb_t cb, void *ud);
lv_obj_t *mqx_dot(lv_obj_t *parent, int32_t d, lv_color_t c);
lv_color_t mqx_state_color(int st);
void      mqx_set_text(lv_obj_t *l, const char *t);
bool      mqx_finger_down(void);

/* a text field with the page's keyboard */
lv_obj_t *mqx_field(lv_obj_t *parent, const char *label, const char *val, const char *hint, int32_t w,
                    bool one_line, bool number, bool secret);
lv_obj_t *mqx_field_ta(lv_obj_t *field);
void      mqx_kb_attach(lv_obj_t *page, lv_obj_t *scroller);    /* the keyboard of this page */
void      mqx_kb_hide(void);
bool      mqx_kb_shown(void);
void      mqx_kb_forget(void);
/* a sheet over the whole app: returns its column; back closes it */
lv_obj_t *mqx_sheet_open(const char *title, void (*on_close)(void));
bool      mqx_sheet_close(void);
bool      mqx_sheet_open_now(void);
lv_obj_t *mqx_sheet_page(void);

/* tabs */
void mqx_tree_build(lv_obj_t *page);
void mqx_tree_tick(void);
bool mqx_tree_back(void);
void mqx_tree_reset(void);
void mqx_pub_build(lv_obj_t *page);
void mqx_pub_tick(void);
void mqx_pub_fill(const char *topic, const char *pay, int qos, bool retain);
void mqx_broker_build(lv_obj_t *page);
void mqx_broker_tick(void);
void mqx_conn_build(lv_obj_t *page);
void mqx_conn_tick(void);
/* the form for a server (Conexión's custom broker, the bridge's other broker) */
void mqx_server_form(lv_obj_t *col, mqx_server_t *s, const char *pass_key, int32_t w);
void mqx_server_form_read(mqx_server_t *s);
