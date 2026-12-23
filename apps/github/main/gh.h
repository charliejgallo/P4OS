/*
 * P4OS - GitHub client: the core, shared by the network and the screens.
 *
 * What comes from the API stays as it came: one buffer with the JSON, read
 * in place (gh_json.c), that a screen keeps while it is open. There are no
 * structures of our own to fill and forget to free, and a field that is
 * missing or of another type reads as "", 0 or nothing.
 *
 * Everything here is somebody else's text. The readers (gh_json.c,
 * md_read.c, gh_lines.c, gh_rules.c) have no LVGL and no HAL in them: they
 * are tested on the computer with broken and huge input
 * (tests/github_host).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define GH_TAG     "github"
#define GH_APP_ID  "aos.github"

/* The API's version, pinned: another one may name its fields otherwise.
 * GitHub answers 410 to a version it no longer serves. */
#define GH_API_VERSION "2022-11-28"

#define GH_REPO_MAX 142         /* "owner/name": 39 + 1 + 100 and room */
#define GH_FAV_MAX  40

/* ---- memory and text (gh_util.c) ------------------------------------------------------------- */

void *gh_alloc(size_t n);                       /* zeroed, in PSRAM on the board */
void *gh_try(size_t n);                         /* the same without writing in it: is there a block that large? */
void *gh_realloc(void *p, size_t n);
void  gh_free(void *p);
char *gh_strndup(const char *s, size_t n);
char *gh_strdup(const char *s);
void  gh_copy(char *dst, size_t n, const char *src);                 /* never half a letter */
void  gh_ncopy(char *dst, size_t n, const char *src, size_t len);
bool  gh_istarts(const char *s, const char *prefix);
const char *gh_imem(const char *h, size_t n, const char *needle);    /* a search that ignores case */

typedef struct {
    char  *p;
    size_t n, cap;
    bool   oom;
} gh_buf_t;

void  gh_buf_add(gh_buf_t *b, const void *d, size_t n);
void  gh_buf_str(gh_buf_t *b, const char *s);
void  gh_buf_printf(gh_buf_t *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void  gh_buf_json(gh_buf_t *b, const char *s);                       /* a quoted JSON string */
void  gh_buf_url(gh_buf_t *b, const char *s, bool keep_slash);       /* percent-encoded */
void  gh_buf_free(gh_buf_t *b);
char *gh_buf_take(gh_buf_t *b);

uint32_t gh_hash(const char *s);
uint32_t gh_time_parse(const char *iso);        /* "2026-12-22T14:03:00Z" as Unix time, 0 if it is not one */

/* ---- JSON (gh_json.c) -------------------------------------------------------------------------- */

typedef enum { GJ_NONE = 0, GJ_NULL, GJ_FALSE, GJ_TRUE, GJ_NUM, GJ_STR, GJ_ARR, GJ_OBJ } gj_type_t;

/* The nodes lie in the order of the text: a container's first child is the
 * next node, and 'skip' jumps over a node with all it holds. */
typedef struct gj_node {
    uint8_t     type;
    uint32_t    skip;
    uint32_t    n;              /* children of a container, bytes of a string */
    const char *key;            /* its name in an object, NULL in an array */
    const char *s;              /* a string's or a number's text, NUL-terminated */
} gj_t;

typedef struct {
    char    *buf;               /* the text, cut up in place: owned */
    gj_t    *v;
    uint32_t n, cap;
} gj_doc_t;

#define GJ_DEPTH_MAX 64
#define GJ_NODES_MAX 400000u

/* Takes 'text' (from gh_alloc, text[n] writable) whatever happens. NULL
 * when it is not JSON, is cut short, is nested too deep or does not fit. */
gj_doc_t   *gj_parse(char *text, size_t n);
void        gj_free(gj_doc_t *d);
const gj_t *gj_root(const gj_doc_t *d);
const gj_t *gj_get(const gj_t *o, const char *path);     /* "user.login"; NULL when absent */
const gj_t *gj_first(const gj_t *c);
const gj_t *gj_next(const gj_t *c, const gj_t *it);      /* after 'it' in c, NULL at the end */
uint32_t    gj_len(const gj_t *a);                       /* items of an array, 0 otherwise */
const char *gj_s(const gj_t *o, const char *path);       /* "" when it is not a string */
int32_t     gj_i(const gj_t *o, const char *path);       /* held at the ends of 32 bits */
const char *gj_num(const gj_t *o, const char *path);     /* a number as written: the ids pass 32 bits */
bool        gj_b(const gj_t *o, const char *path);

/* ---- the rules (gh_rules.c) -------------------------------------------------------------------- */

typedef struct {
    bool tls;
    int  port;
    char host[128];
    const char *path;           /* into the address, "" for "/" */
} gh_url_t;

bool gh_url_parse(const char *url, gh_url_t *u);        /* false: not http(s), or with user:pass@ */

/* Whether the token may be put in a request to this address: over TLS, to
 * the API's host and port, and nowhere else. gh_http.c asks it for every
 * hop, so a redirect to another host goes without it. 'api' is the base
 * the app was built for (gh_api_base). */
bool gh_token_goes(const char *api, const char *url);
/* Whether a redirect may be followed at all: never from https down to
 * http, and a request that writes stays on the API's own host. */
bool gh_redirect_ok(const char *api, const char *from, const char *to, bool writes);
/* 'loc' against the address it came from. false: too long, or nonsense. */
bool gh_url_join(char *out, size_t n, const char *from, const char *loc);

/* What a token may be made of. Anything else (a space, a line break) would
 * be a second header. */
bool gh_token_valid(const char *t);
typedef enum { GH_TOK_NONE = 0, GH_TOK_FINE, GH_TOK_CLASSIC, GH_TOK_OTHER } gh_tok_kind_t;
gh_tok_kind_t gh_token_kind(const char *t);

/* "owner/name" out of what a person types: that, or an address of the web
 * site with more behind it. false when it is neither (then it is a search). */
bool gh_repo_parse(const char *in, char out[GH_REPO_MAX]);

/* An address of the web site as something the app can show. */
typedef enum { GH_L_NONE = 0, GH_L_REPO, GH_L_ISSUE, GH_L_COMMIT, GH_L_FILE, GH_L_RUN, GH_L_RELEASE } gh_link_kind_t;
typedef struct {
    gh_link_kind_t kind;
    char repo[GH_REPO_MAX];
    char ref[128];              /* a FILE's branch, a RELEASE's tag */
    char arg[400];              /* the number, the sha, the path, the run */
} gh_link_t;
bool gh_link_parse(const char *url, gh_link_t *out);

/* A path of the repository: 'rel' as written in a file of folder 'dir'
 * ("docs"), with its ./ and ../ solved and never above the root. */
bool gh_path_join(char *out, size_t n, const char *dir, const char *rel);

/* The Link header: the page after this one (0 none) and the last (0 not said) */
void gh_link_header(const char *h, int *next, int *last);

typedef struct {
    int      limit, left;       /* -1: not known yet */
    uint32_t reset;             /* Unix time */
} gh_rate_t;

/* Why a request was refused, from its status and headers */
typedef enum {
    GH_E_NONE = 0,
    GH_E_NET, GH_E_TLS, GH_E_CLOCK, GH_E_PROTO, GH_E_MEM,
    GH_E_LIMIT,                 /* no requests left until 'reset' */
    GH_E_SLOW,                  /* too many at once: wait 'retry' seconds */
    GH_E_AUTH,                  /* the token is not good (401) */
    GH_E_FORBIDDEN,             /* it lacks a permission (403) */
    GH_E_NOTFOUND,              /* or it is private and there is no token for it */
    GH_E_GONE,                  /* 410: a log that expired, issues turned off, the API's version */
    GH_E_INVALID,               /* 422 and the other 4xx */
    GH_E_SERVER,                /* 5xx */
    GH_E_BIG,                   /* the answer is larger than the app takes */
    GH_E_REDIRECT,
    GH_E_STOPPED,
} gh_err_t;
gh_err_t gh_classify(int status, int left, int retry_after, const char *body, size_t n);

/* Seconds between two rounds of the background watch: 'n' requests a round
 * must leave most of the hour's allowance to the person (without a token
 * there are 60 an hour, and an unchanged answer costs one as well). */
int gh_watch_every(int n, bool token, int asked_min, int server_hint);

/* ---- a text by lines (gh_lines.c) ---------------------------------------------------------------- */

enum { GH_LN_TEXT = 0, GH_LN_ADD, GH_LN_DEL, GH_LN_HUNK, GH_LN_NOTE, GH_LN_ERR, GH_LN_WARN, GH_LN_GROUP };

typedef struct {
    uint32_t off, len;
    uint8_t  type;              /* GH_LN_* */
    uint8_t  st;                /* the highlighter's state where the line starts */
    int32_t  a, b;              /* its number before and after, 0 none */
} gh_line_t;

typedef struct {
    char      *text;            /* owned */
    size_t     len;
    gh_line_t *ln;
    int        n, cap;
    int        cols;            /* the longest, in columns */
    int        lang;
    bool       cut;             /* there was more than GH_LINES_MAX */
} gh_lines_t;

#define GH_LINES_MAX 60000
#define GH_COLS_MAX  2000

/* All three take 'text' (from gh_alloc) whatever happens; NULL without memory. */
gh_lines_t *gh_lines_code(char *text, size_t n, const char *filename);
gh_lines_t *gh_lines_diff(char *patch, size_t n, const char *filename);
/* A job's log: the times at the start of each line taken off, its marks
 * (##[group], ##[error]...) turned into kinds of line. from and to (Unix
 * time, 0 none) keep only the lines of one step. */
gh_lines_t *gh_lines_log(char *text, size_t n, uint32_t from, uint32_t to);
void        gh_lines_free(gh_lines_t *l);
int         gh_lines_find(const gh_lines_t *l, int from, int type);   /* -1 none */

/* ---- colours for code (gh_hl.c) ------------------------------------------------------------------- */

enum { GH_C_PLAIN = 0, GH_C_KEY, GH_C_STR, GH_C_NUM, GH_C_COMMENT, GH_C_NAME, GH_C_TAG, GH_C_KINDS };
typedef struct {
    uint16_t start, len;
    uint8_t  c;
} gh_tok_t;
int gh_hl_lang(const char *filename);                   /* 0: plain text */
/* One line's pieces that are not plain. 'st' is the state it starts in (0
 * at the top of a file); returns the state of the next line. */
uint8_t gh_hl_line(int lang, uint8_t st, const char *s, size_t n, gh_tok_t *out, int max, int *nout);
