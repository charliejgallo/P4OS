/*
 * P4OS - GitHub client: what the screens share.
 *
 * The screens are a stack. Each one keeps what it got (gh_scr_t) and
 * builds itself from it into the page it is given, as many times as it is
 * needed: after turning the board, when an answer comes, on going back.
 * With the board on its side the two on top show, one beside the other:
 * the list on the left, what was chosen on the right; choosing another
 * thing on the left takes the place of what was on the right.
 */
#pragma once

#include "gh_net.h"
#include "gh_view.h"
#include "md_view.h"

#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_sys_glyphs.h"
#include "aos_text_safe.h"
#include "aos_theme.h"
#include "aos_ui.h"
#include "lvgl.h"

LV_FONT_DECLARE(aos_mono_18);
LV_FONT_DECLARE(aos_mono_22);

#define GH_NAME "Ramas"         /* what a person sees; the app is not GitHub's */

typedef struct gh_scr gh_scr_t;

typedef struct {
    void (*load)(gh_scr_t *s, int flags);               /* asks for what it shows; GH_F_FRESH: again */
    void (*build)(gh_scr_t *s);
    void (*job)(gh_scr_t *s, gh_job_t *j);
    void (*close)(gh_scr_t *s);
    bool (*back)(gh_scr_t *s);                          /* true: it was for something inside */
    bool (*key)(gh_scr_t *s, uint32_t k, uint8_t mods);
    void (*tick)(gh_scr_t *s);                          /* twice a second while it shows */
    bool wide;                                          /* on its side too, the whole screen */
} gh_ops_t;

struct gh_scr {
    uint32_t        id;
    const gh_ops_t *op;
    lv_obj_t       *page, *body, *code;                 /* NULL while it does not show */
    int32_t         w, h;
    bool            left;                               /* shown beside the one above it */
    bool            dirty;                              /* build it again when no finger is down */
    int32_t         scroll, sx;
    int             sel;                                /* the keyboard's row, -1 none */
    int             chosen;                             /* the row whose thing is open on the right */

    int             kind, tab, filter;
    char            repo[GH_REPO_MAX], ref[128], arg[400], title[160];
    gj_doc_t       *doc[4];
    gj_doc_t      **pg;                                 /* a list's pages */
    int             npg, next, last;
    gh_lines_t     *lines;
    mdr_doc_t      *md[2];
    gh_err_t        err;                                /* of the main thing it asked for */
    int             status;
    char            why[160];
    bool            stale;
    uint32_t        at;                                 /* when what shows was got */
    int             retry;
    uint64_t        asked;                              /* uptime of the last load */
    void           *x;                                  /* its own, gh_free on closing */
};

typedef struct {
    lv_obj_t *root;
    int32_t   W, H;
    bool      land, hidden, building;
    gh_scr_t *st[20];
    int       n;
} gh_ui_t;
extern gh_ui_t GU;

/* ---- the stack ---- */
gh_scr_t *ghu_new(const gh_ops_t *op, const char *repo);
void ghu_go(gh_scr_t *from, gh_scr_t *s);               /* what was above 'from' closes; NULL: on top of all */
void ghu_pop(void);
void ghu_home(void);
void ghu_dirty(gh_scr_t *s);
void ghu_rebuild(void);
gh_scr_t *ghu_top(void);
void ghu_reload(gh_scr_t *s);

/* gh_ui.c, for github.c */
void ghu_create(lv_obj_t *root);
void ghu_destroy(void);
void ghu_tick(void);
bool ghu_back(void);
void ghu_shown(bool on);
void ghu_open_arg(const char *arg);
bool ghu_key(uint32_t k, uint8_t mods);

/* ---- pieces ---- */
#define GHU_BAR 92
lv_obj_t *ghu_box(lv_obj_t *p, int32_t w, int32_t h);
lv_obj_t *ghu_row(lv_obj_t *p, int32_t w, int32_t gap);                    /* its children in a line, centred */
lv_obj_t *ghu_label(lv_obj_t *p, const char *t, const lv_font_t *f, lv_color_t c);       /* the app's own words */
lv_obj_t *ghu_text(lv_obj_t *p, const char *t, const lv_font_t *f, lv_color_t c);        /* foreign ones: filtered, wrapped */
lv_obj_t *ghu_wrap(lv_obj_t *p, const char *t, const lv_font_t *f, lv_color_t c);
lv_obj_t *ghu_dots(lv_obj_t *p, const char *t, const lv_font_t *f, lv_color_t c, int32_t w);       /* foreign, one line */
lv_obj_t *ghu_btn(lv_obj_t *p, const char *glyph, const char *text, lv_color_t bg, lv_event_cb_t cb, void *ud);
lv_obj_t *ghu_icon(lv_obj_t *p, const char *glyph, lv_color_t c, lv_event_cb_t cb, void *ud);
lv_obj_t *ghu_chip(lv_obj_t *p, const char *text, bool on, lv_event_cb_t cb, void *ud);
lv_obj_t *ghu_chips(lv_obj_t *p, int32_t w);                               /* a line of them that scrolls */
lv_obj_t *ghu_card(lv_obj_t *p);
lv_obj_t *ghu_tag(lv_obj_t *p, const char *name, const char *rgb);         /* a label of GitHub's, in its colour */
lv_obj_t *ghu_switch(lv_obj_t *p, const char *text, bool on, lv_event_cb_t cb, void *ud);
lv_obj_t *ghu_field(lv_obj_t *p, const char *hint, const char *text, bool one_line);
lv_obj_t *ghu_item(gh_scr_t *s, lv_obj_t *p, int i, lv_event_cb_t cb);     /* a row to touch; the keyboard walks them */
int       ghu_item_i(lv_event_t *e);
gh_scr_t *ghu_ev(lv_event_t *e);                                           /* the event's screen (user data) */
/* the bar: back where it is due, the title and what is under it; returns where its buttons go */
lv_obj_t *ghu_bar(gh_scr_t *s, const char *title, const char *sub);
lv_obj_t *ghu_body(gh_scr_t *s, int32_t y);                                /* the column that scrolls, down to the bottom */
void ghu_scroll_back(gh_scr_t *s);                                         /* to where it was, once built */
void ghu_wait(gh_scr_t *s, lv_obj_t *p);                                   /* "getting it" */
void ghu_error(gh_scr_t *s, lv_obj_t *p);                                  /* s->err, explained, and a way out */
void ghu_stale(gh_scr_t *s, lv_obj_t *p);                                  /* a line: what shows is old, and why */
void ghu_took(gh_scr_t *s, const gh_job_t *j);                             /* err, why, stale, at from the job */
void ghu_md(gh_scr_t *s, lv_obj_t *p, const mdr_doc_t *d, int32_t w, const char *dir, bool scroll);
mdr_doc_t *ghu_md_read(const char *t);
void ghu_state(lv_obj_t *p, const char *status, const char *conclusion);   /* a run's or a step's, as a glyph */

/* ---- on top of the screen ---- */
typedef void (*ghu_pick_t)(int i, void *ud);
void ghu_sheet(const char *title, const char *const *items, int n, ghu_pick_t cb, void *ud);        /* '!' first: in red */
void ghu_ask(const char *title, const char *text, const char *yes, bool danger, ghu_pick_t cb, void *ud);
/* A write, before it goes: what it does, to where, and what is sent */
void ghu_ask_write(const char *what, const char *method, const char *path, const char *body, bool danger, ghu_pick_t cb, void *ud);
void ghu_qr(const char *url);
bool ghu_sheet_open(void);
void ghu_sheet_close(void);
void ghu_kb_attach(lv_obj_t *page, lv_obj_t *body);
void ghu_kb_hide(void);
bool ghu_kb_on(void);

/* ---- words ---- */
const char *ghu_err_text(gh_err_t e);
void ghu_ago(char *o, size_t n, uint32_t t);
void ghu_count(char *o, size_t n, int v);
void ghu_size(char *o, size_t n, uint32_t b);
void ghu_clock(char *o, size_t n, uint32_t t);          /* "14:30" */
void ghu_link(gh_scr_t *from, const char *url);         /* opens what it can, a QR for the rest */
void ghu_link_md(gh_scr_t *from, const char *url, const char *dir);

/* ---- the screens ---- */
void gh_open_home(void);
void gh_open_repo(gh_scr_t *from, const char *repo);
enum { GH_LS_SEARCH, GH_LS_MINE, GH_LS_FILES, GH_LS_COMMITS, GH_LS_ISSUES, GH_LS_PULLS, GH_LS_RUNS, GH_LS_RELEASES, GH_LS_BRANCHES, GH_LS_NOTIFS };
void gh_open_list(gh_scr_t *from, int kind, const char *repo, const char *ref, const char *arg);
void gh_open_file(gh_scr_t *from, const char *repo, const char *ref, const char *path, uint32_t size);
void gh_open_issue(gh_scr_t *from, const char *repo, int number);
void gh_open_commit(gh_scr_t *from, const char *repo, const char *sha);
void gh_open_diff(gh_scr_t *from, const char *repo, const gj_t *file);
void gh_open_run(gh_scr_t *from, const char *repo, const char *id);
void gh_open_release(gh_scr_t *from, const char *repo, const char *tag);
void gh_open_settings(gh_scr_t *from);
void gh_open_compose(gh_scr_t *from, const char *repo, int number);        /* 0: a new issue */
void gh_files_of(gh_scr_t *s, lv_obj_t *p, const gj_t *files, int32_t w, lv_event_cb_t cb);
bool gh_has_right(const char *what);            /* a token, or explains that it takes one */
#define GH_DL_OWNER 0xFFFFFFF0u               /* the download's jobs are of no screen */
void gh_dl_job(gh_job_t *j);
void gh_dl_tick(void);
bool gh_dl_busy(void);
void gh_dl_stop(void);
void gh_logs_forget(void);

