/*
 * P4OS - GitHub client: the network's side (gh_http.c, gh_cache.c, gh_api.c).
 */
#pragma once

#include "gh.h"

/* ---- one request (gh_http.c) -------------------------------------------------------------------- */

typedef struct {
    void    *c;
    char     host[128];
    int      port;
    bool     tls;
    uint64_t at;                /* when it was last used */
} gh_conn_t;

typedef struct {
    const char *method;         /* "GET" */
    const char *url;            /* whole */
    const char *token;          /* NULL or "": none. Where it goes is gh_token_goes()'s to say */
    const char *accept;         /* NULL: the API's JSON */
    const char *etag;           /* for If-None-Match, NULL none */
    const char *since;          /* for If-Modified-Since, NULL none */
    const char *body;           /* JSON, NULL none */
    size_t      max_body;       /* past it: GH_E_BIG, or with 'tail' the start goes */
    bool        tail;
    bool        no_follow;      /* a redirect is the answer: its address in 'location' */
    int         timeout_s;
    volatile bool     *stop;
    volatile uint32_t *got;     /* bytes so far, for the screen */
} gh_req_t;

typedef struct {
    int       status;
    gh_err_t  err;
    char      why[120];         /* one line, in English, for the log and the small print */
    char     *body;             /* NUL after its end; the caller's (gh_free) */
    size_t    len;
    bool      cut;              /* 'tail' dropped the start */
    bool      auth;             /* the request carried the token */
    char      etag[100], modified[40];
    char     *location;         /* 'no_follow' */
    int       next, last;       /* the Link header's pages */
    gh_rate_t rate;
    int       retry_after, poll;
    int       hops;
} gh_res_t;

const char *gh_api_base(void);          /* "https://api.github.com" */
const char *gh_raw_base(void);          /* "https://raw.githubusercontent.com" */

bool gh_http(gh_conn_t *cc, const gh_req_t *rq, gh_res_t *rs);      /* true: 2xx or 304 */
void gh_http_close(gh_conn_t *cc);
void gh_res_free(gh_res_t *rs);

/* ---- what was asked before (gh_cache.c) --------------------------------------------------------------
 *
 * An answer is kept with its ETag, to be shown at once and asked for again
 * only if it is not recent, and then conditionally. Without a token a 304
 * costs one of the 60 requests an hour like any other, so what matters is
 * not asking: those answers, public by definition, are kept on the card.
 * With a token everything stays in memory and goes with it: it may be a
 * private repository's. */

typedef struct {
    char    *body;              /* a copy, the caller's */
    size_t   len;
    char     etag[100];
    int      next, last;
    uint32_t at;                /* Unix time */
} gh_ent_t;

const char *gh_dir(void);                                   /* "<data>/github" */
bool  gh_cache_get(const char *url, bool card, gh_ent_t *e);
void  gh_cache_put(const char *url, bool card, const char *body, size_t n, const gh_res_t *rs);
void  gh_cache_touch(const char *url, bool card, const gh_ent_t *e);       /* a 304: it is as good as new */
void  gh_cache_forget(void);                                /* what is in memory */
void  gh_cache_trim(uint32_t max_bytes);                    /* the card's, oldest first; 0: all of it */
uint32_t gh_now(void);                                      /* Unix time, 0 while the board has none */
char *gh_file_read(const char *path, size_t max, size_t *n);
bool  gh_file_write(const char *path, const char *a, size_t an, const char *b, size_t bn);
void  gh_mkdirs(const char *path);

/* ---- the jobs (gh_api.c) ----------------------------------------------------------------------------- */

typedef enum { GH_J_GET, GH_J_TEXT, GH_J_IMAGE, GH_J_WRITE, GH_J_WHERE } gh_kind_t;

enum {
    GH_F_FRESH = 1,             /* the person asked for it again: do not answer from what is kept */
    GH_F_LIVE  = 2,             /* something that is changing: the same, and it is not kept */
    GH_F_RAW   = 4,             /* the file itself, not its JSON */
    GH_F_TAIL  = 8,             /* the end when it does not fit */
    GH_F_SMALL = 16,            /* half of what is taken at most: there is a shorter way to ask */
};

typedef struct gh_job {
    struct gh_job *nx;
    uint8_t   kind, flags, state;
    volatile bool stop;
    uint32_t  owner;            /* the screen that asked */
    int       slot, idx;        /* what for: the screen's own */
    uint32_t  tag;
    char      method[8];
    char     *url;              /* whole */
    char     *body;
    size_t    max;
    int       w, h;             /* a picture: the most it may measure */
    bool      last_try;
    volatile uint32_t got;

    /* the answer */
    gh_err_t  err;
    int       status;
    char      why[160];         /* GitHub's own message when it gave one: foreign text */
    gj_doc_t *doc;              /* GET: the screen takes it by leaving NULL here */
    char     *text;             /* TEXT: the same */
    size_t    len;
    bool      cut;
    int       next, last;
    uint32_t  at;               /* when it was got */
    bool      stale;            /* an old one: asking again failed with 'err' */
    int       retry_after;
    char     *location;         /* WHERE */
    uint16_t *px;               /* IMAGE: aos_hal_image_free */
    int       pw, ph;
} gh_job_t;

/* Everything here is called from the LVGL thread. The jobs run in two
 * threads of the app's: one for the API, one for the pictures and the
 * background watch. */
void gh_api_start(void);
void gh_api_stop(void);
gh_job_t *gh_ask(uint32_t owner, int slot, gh_kind_t kind, const char *url_or_path, int flags);     /* queued already; may be NULL */
/* 'last': even when the fast way of decoding it does not fit, if the slow one does.
 * GH_E_MEM: there was no room now, and it is left on the card for the next time */
gh_job_t *gh_ask_image(uint32_t owner, int slot, int idx, uint32_t tag, const char *url, int w, int h, bool last);
uint32_t gh_room(void);                                     /* PSRAM free */
void gh_api_quiet(bool on);                                 /* a finger is down: no picture is decoded meanwhile */
gh_job_t *gh_send(uint32_t owner, int slot, const char *method, const char *path, const char *json);
void gh_jobs_drop(uint32_t owner);                          /* the screen goes: its jobs with it */
int  gh_jobs_busy(uint32_t owner);                          /* how many it waits for */
/* Hands the finished ones over; of the pictures one at a time, and none without 'pics' */
void gh_jobs_tick(void (*done)(gh_job_t *j), bool pics);
void gh_job_free(gh_job_t *j);

/* ---- what the app remembers (gh_store.c) ------------------------------------------------------------- */

typedef struct {
    char repo[GH_REPO_MAX];
    bool watch;                 /* the background watch looks at it */
} gh_fav_t;

enum { GH_W_FAIL = 1, GH_W_DONE = 2, GH_W_RELEASE = 4, GH_W_NOTIF = 8, GH_O_NOIMG = 16 };

typedef struct {
    char      token[256];       /* written by gh_store.c, read by gh_api.c. Nowhere else */
    char      login[48];        /* whose it is, once GitHub said so */
    bool      bad_token;        /* the last answer to it was 401 */
    gh_rate_t rate;
    int       opts;             /* GH_W_*, GH_O_* */
    int       every;            /* minutes between rounds of the watch */
    gh_fav_t  fav[GH_FAV_MAX];
    int       nfav;
    char      recent[10][GH_REPO_MAX];
    int       nrecent;
    uint32_t  ver;              /* moves with each change: the page and the home look at it */
} gh_app_t;
extern gh_app_t GH;

void gh_lock(void);
void gh_unlock(void);
void gh_store_load(void);
bool gh_has_token(void);
gh_tok_kind_t gh_tok_kind(void);
bool gh_token_set(const char *t);       /* "" removes it. false: it is not one */
void gh_login_set(const char *login);   /* whose the token is, as GitHub said */
void gh_opts_set(int opts, int every);
int  gh_fav_find(const char *repo);     /* -1 no */
bool gh_fav_set(const char *repo, bool on);
void gh_fav_watch(const char *repo, bool on);
void gh_fav_move(int i, int to);
void gh_recent_add(const char *repo);

/* ---- the background watch (gh_watch.c) ----------------------------------------------------------------- */

typedef struct {
    int  kind;                  /* GH_W_FAIL, GH_W_DONE, GH_W_RELEASE, GH_W_NOTIF */
    char key[48], repo[GH_REPO_MAX], text[160], arg[GH_REPO_MAX + 160];
} gh_ev_t;

bool gh_watch_on(void);                 /* there is something to watch */
int  gh_watch_period(void);             /* seconds between rounds, as things are */
void gh_watch_step(gh_conn_t *c, volatile bool *stop);      /* the thread's: a round if it is time */
bool gh_watch_take(gh_ev_t *e);         /* the LVGL thread's */
void gh_watch_load(void);
void gh_watch_kick(void);                /* what it looks at changed: a round now */
uint32_t gh_watch_last(void);           /* when the last round was, Unix time */
gh_err_t gh_watch_err(void);
