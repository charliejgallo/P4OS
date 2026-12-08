/*
 * P4OS - Charla: a chat with language models on the network.
 *
 * Two protocols cover nearly every service: OpenAI's chat completions
 * (OpenAI itself, OpenRouter, Groq, Mistral, DeepSeek, Gemini's compatible
 * endpoint, and on a computer of the LAN Ollama, LM Studio or llama.cpp's
 * server) and Anthropic's messages. The answer is read while it arrives,
 * as server-sent events, through aos_hal_http_request_stream() (firmware
 * of 2026-12-08 or later).
 *
 * What lives where:
 *   /data/charla/servicios.txt   the services, one a line: id|kind|name|url|model
 *   /data/charla/ajustes.txt     the active service and the instructions
 *   /data/charla/chats/<n>.txt   each conversation
 *   preference chl_key_<id>      each service's key: in the board's
 *                                preferences and not on the card, and named
 *                                with "key" so a backup without a passphrase
 *                                leaves it out (docs/BACKUP.md)
 *   /data/charla/clave.txt       a key the portal's page leaves for the app:
 *                                "<id>\n<key>", read into the preference and
 *                                deleted at once (the page never reads a key)
 *
 * Files: ch_data.c (those files, JSON), ch_net.c (the requests and the
 * stream), ch_view.c (the conversation drawn), charla.c (the rest of the UI).
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aos_app.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_theme.h"
#include "aos_ui.h"
#include "lvgl.h"

#define CH_MAX_SVC   16
#define CH_KIND_OPENAI    0
#define CH_KIND_ANTHROPIC 1

typedef struct {
    int  id;
    int  kind;
    char name[40];
    char url[200];
    char model[120];
} ch_svc_t;

typedef struct {
    char  role;                 /* 'u' the person, 'a' the model */
    char *text;
} ch_msg_t;

typedef struct ch ch_t;

/* the request under way */
typedef struct {
    int    id;                  /* aos_hal_http id, 0 none */
    int    kind;
    int    pos;                 /* body bytes read so far */
    char  *line;                /* the SSE line being put together */
    int    llen, lcap;
    char  *out;                 /* the answer so far */
    int    olen, ocap;
    bool   done;                /* the stream said it ended */
    bool   saw_data;
    char   note[120];           /* stopped short, refused... */
    char   err[240];
    uint32_t t0;
} ch_req_t;

struct ch {
    aos_app_t *self;
    lv_obj_t  *root;

    ch_svc_t svc[CH_MAX_SVC];
    int      nsvc;
    int      active;            /* a service's id, 0 none */
    char     system[1200];
    bool     voice;             /* read every answer out loud */
    int      speaking;          /* the message being read, -1 none */
    int      stt;               /* the speech-to-text service's id, 0 none */
    char     stt_model[64];
    bool     voice_once;        /* the next answer is read out loud: it was asked by voice */

    /* the microphone (ch_voice.c) */
    int      vphase;            /* 0 idle, 1 listening, 2 transcribing */
    int16_t *vbuf;
    int      vn, vframes, vvoice, vquiet, vreq;
    int64_t  vfloor;
    uint32_t vt0;

    /* the conversation */
    int       chat_id;          /* 0: not saved yet */
    char      title[64];
    ch_msg_t *msgs;
    int       nmsg, capmsg;

    ch_req_t  rq;
    lv_timer_t *timer;
    uint32_t  files_mtime;      /* servicios.txt and ajustes.txt as last read or written */

    /* the UI (charla.c, ch_view.c) */
    lv_obj_t *col, *bar, *title_lbl, *sub_lbl, *list, *inbar, *ta, *send_btn, *send_lbl, *kb, *mic_btn, *mic_lbl;
    lv_obj_t *live_lbl;         /* the answer being written */
    lv_obj_t *panel;            /* a sheet on top: chats, settings, a service */
    lv_obj_t *panel_scroll;
    int       edit_idx;         /* the service being edited, -1 none */
    lv_obj_t *ed_name, *ed_kind, *ed_url, *ed_key, *ed_model, *ed_models, *sys_ta, *stt_dd, *stt_ta;
    int       models_req;
    int       del_armed;        /* a delete waiting for its second tap */
    uint32_t  del_t;
};

/* ch_data.c */
void        ch_data_dirs(void);
void        ch_svc_load(ch_t *c);
void        ch_svc_save(const ch_t *c);
uint32_t    ch_files_mtime(void);
ch_svc_t   *ch_svc_by_id(ch_t *c, int id);
bool        ch_key_get(int id, char *out, size_t n);
void        ch_key_set(int id, const char *key);
bool        ch_key_import(ch_t *c);
void        ch_settings_load(ch_t *c);
void        ch_settings_save(const ch_t *c);
void        ch_chat_clear(ch_t *c);
void        ch_chat_add(ch_t *c, char role, const char *text, int len);
void        ch_chat_save(ch_t *c);
bool        ch_chat_load(ch_t *c, int id);
void        ch_chat_delete(int id);
int         ch_chat_list(int *ids, char (*titles)[64], uint32_t *times, int max);
size_t      ch_json_esc_len(const char *s, int len);
size_t      ch_json_esc(char *out, const char *s, int len);
const char *ch_json_key(const char *json, const char *end, const char *key);
int         ch_json_str(const char *p, const char *end, char *out, int n);

/* ch_net.c */
bool        ch_net_send(ch_t *c);
void        ch_net_stop(ch_t *c, bool keep);
bool        ch_net_poll(ch_t *c);       /* true while it goes on */
int         ch_models_start(ch_t *c, const ch_svc_t *s);
int         ch_models_parse(const char *body, char (*ids)[120], int max);
const char *ch_net_err_text(int status);

/* charla.c */
void        ch_say(ch_t *c, int msg);
void        ch_send_text(ch_t *c, const char *text);
void        ch_voice_ui(ch_t *c);

/* ch_voice.c */
bool        ch_voice_toggle(ch_t *c);
void        ch_voice_tick(ch_t *c);
void        ch_voice_end(ch_t *c);
const char *ch_voice_default_model(const ch_svc_t *s);

/* ch_view.c */
void        ch_view_rebuild(ch_t *c);
lv_obj_t   *ch_view_add(ch_t *c, char role, const char *text);
void        ch_view_live(ch_t *c, const char *text);
void        ch_view_error(ch_t *c, const char *text);
void        ch_view_bottom(ch_t *c);
void        ch_set_label(lv_obj_t *l, const char *text);
