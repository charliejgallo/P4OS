/*
 * P4OS - Agenda: what the screens share (agd_ui*.c).
 *
 * A stack of screens built from scratch into the page each time: turning
 * the board, a change of the model or coming back show the same because
 * what they show is in AU and in the forms' own statics, never in LVGL.
 * An event is never held by its pointer between two moments: by its uid
 * and time (agd_ref_t), and looked for again.
 */
#pragma once

#include "agd_app.h"

#include "aos_fonts.h"
#include "aos_i18n.h"
#include "aos_sys_glyphs.h"
#include "aos_text_safe.h"
#include "aos_theme.h"
#include "aos_ui.h"
#include "lvgl.h"

enum { AGS_MAIN = 0, AGS_DETAIL, AGS_EVENT, AGS_REPEAT, AGS_TASK, AGS_BDAY, AGS_SETTINGS, AGS_CALS, AGS_CAL, AGS_SUB, AGS_REMIND, AGS_FILES, AGS_SEARCH };
enum { AGT_TODAY = 0, AGT_WEEK, AGT_MONTH, AGT_TASKS, AGT_BDAYS, AGT_N };

/* One time of an event */
typedef struct {
    char    file[40];
    char    uid[128];
    int64_t wall;
    bool    exc;                /* it is an exception: its RECURRENCE-ID is wall */
} agd_ref_t;

typedef struct {
    lv_obj_t *root;
    int32_t   W, H;
    bool      land, hidden;
    int       stack[10], depth;
    lv_obj_t *page;
    lv_obj_t *body;             /* the page's column, whose place is kept when it is drawn again */
    int       body_of;          /* which screen's: its number and its depth */
    uint32_t  ver, sver;
    int32_t   day_seen;
    int       tab;
    int32_t   day;              /* the one looked at: the week's, the month's and the list's */
    int32_t   scroll[AGT_N + 1];
    int32_t   week_y;           /* the week's hours, -1 not yet */
    bool      done_open;        /* the finished tasks are shown */
    char      list[40];         /* the list of tasks looked at, "" all */
    agd_ref_t ref;              /* the detail's */
    bool      from_ring;
    char      query[64];
    agd_cal_t *cal;             /* AGS_CAL's: checked against AG before use */
    int       badge;
    uint32_t  badge_ver;
    int32_t   badge_day;
    char      arg[200];         /* what it was opened with, while the files load */
} agd_ui_t;

#define AU agd_ui_state
extern agd_ui_t AU;

/* ---- the frame (agd_ui.c) ------------------------------------------------------------------------- */

void agd_ui_create(lv_obj_t *root);
void agd_ui_destroy(void);
void agd_ui_resize(lv_obj_t *root);
void agd_ui_shown(bool shown);
void agd_ui_tick(void);
bool agd_ui_back(void);
void agd_ui_open_arg(const char *arg);

void agu_go(int screen);
void agu_pop(void);
void agu_home(int tab);
void agu_rebuild(void);
int  agu_top(void);

lv_obj_t *agu_box(lv_obj_t *parent, int32_t w, int32_t h);
lv_obj_t *agu_label(lv_obj_t *parent, const char *t, const lv_font_t *f, lv_color_t c);
lv_obj_t *agu_text(lv_obj_t *parent, const char *outside, const lv_font_t *f, lv_color_t c, int32_t w);     /* cleaned, one line, dots */
lv_obj_t *agu_wrap(lv_obj_t *parent, const char *t, const lv_font_t *f, lv_color_t c);
lv_obj_t *agu_btn(lv_obj_t *parent, const char *glyph, const char *text, lv_color_t bg, lv_event_cb_t cb, void *ud);
lv_obj_t *agu_icon(lv_obj_t *parent, const char *glyph, lv_event_cb_t cb, void *ud);
lv_obj_t *agu_chip(lv_obj_t *parent, const char *text, bool on, lv_event_cb_t cb, void *ud);
lv_obj_t *agu_chips(lv_obj_t *parent);                          /* a row that wraps */
lv_obj_t *agu_card(lv_obj_t *parent);
lv_obj_t *agu_col(lv_obj_t *parent, int32_t w, int32_t h);
lv_obj_t *agu_head(lv_obj_t *parent, const char *text);         /* a section's name */
lv_obj_t *agu_bar(lv_obj_t *page, const char *back, const char *title);
lv_obj_t *agu_bar_right(lv_obj_t *bar);
lv_obj_t *agu_body(lv_obj_t *page);                             /* a scrolling column under the bar */
lv_obj_t *agu_field(lv_obj_t *parent, const char *label, const char *text, const char *hint, bool one_line, int max);
lv_obj_t *agu_switch(lv_obj_t *parent, const char *text, bool on, lv_event_cb_t cb, void *ud);
/* "name ........ value >": a row that opens something */
lv_obj_t *agu_row(lv_obj_t *parent, const char *name, const char *value, lv_event_cb_t cb, void *ud);
void      agu_colors(lv_obj_t *parent, uint32_t now, bool none, lv_event_cb_t cb);   /* user data: the colour */
#define AGU_BAR_H 96

typedef void (*agu_pick_t)(int i, void *ud);
void agu_sheet(const char *title, const char *const *items, int n, int on, agu_pick_t cb, void *ud);     /* '!' first: red; on: ticked, -1 */
void agu_confirm(const char *text, const char *yes, bool danger, agu_pick_t cb, void *ud);
void agu_sheet_close(void);
bool agu_sheet_is(void);
typedef void (*agu_when_t)(int32_t v, void *ud);
void agu_pick_day(const char *title, int32_t day, agu_when_t cb, void *ud);
void agu_pick_time(const char *title, int minutes, agu_when_t cb, void *ud);

void agu_kb(lv_obj_t *page, lv_obj_t *body);
void agu_kb_hide(void);
bool agu_kb_is(void);

/* ---- words (agd_ui.c) ------------------------------------------------------------------------------- */

const char *agd_wd_name(int wd);                /* 0 Monday: "lunes" */
const char *agd_wd_short(int wd);               /* "lun" */
const char *agd_wd_letter(int wd);
const char *agd_month(int m);                   /* 1: "enero" */
/* {D} {S} weekday long and short, {d} day, {m} {s} month long and short,
 * {n} month's number, {y} year */
void agd_ui_fmt(char *out, size_t n, const char *tpl, int32_t day);
void agd_ui_day(char *out, size_t n, int32_t day, int32_t today);       /* "hoy", "mañana", "jueves 24 de diciembre" */
void agd_ui_hour(char *out, size_t n, int64_t wall);                    /* "09:30" */
void agd_ui_rule(char *out, size_t n, const agd_rule_t *r, const agd_dt_t *start);  /* "cada 2 semanas: lun, mié" */
void agd_ui_alarm(char *out, size_t n, const agd_alarm_t *a, bool allday);
void agd_ui_sub(char *out, size_t n, const agd_cal_t *c);               /* how a subscription is doing */
void agd_ui_capital(char *s);

/* ---- the views (agd_ui_views.c, agd_ui_tasks.c) -------------------------------------------------------- */

void agd_view_today(lv_obj_t *body);
void agd_view_week(lv_obj_t *body);
void agd_view_month(lv_obj_t *body);
void agd_view_tasks(lv_obj_t *body);
void agd_view_bdays(lv_obj_t *body);
void agd_search_build(lv_obj_t *page);
const char *agd_view_title(int tab, char *out, size_t n);
void agd_view_step(int dir);                    /* the week or month after, before */
void agd_occs_between(agd_occs_t *o, int32_t day0, int32_t day1);       /* whole days, of what is visible, sorted */
void agu_occ_row(lv_obj_t *parent, const agd_occ_t *o, int32_t day, int32_t w);
void agu_task_row(lv_obj_t *parent, agd_cal_t *c, agd_ev_t *e, int32_t w);

/* What is written of an event, a task or a birthday before it is one: the
 * editors' and the portal's. Its times are the board's. */
typedef struct {
    bool        on, isnew, dirty, task;
    agd_ref_t   ref;
    bool        series;                 /* it repeated before being touched */
    bool        rule_dirty;
    char        title[200], place[200], notes[2000];
    char        file[40];               /* its calendar */
    bool        allday;                 /* a task: a date without an hour */
    bool        dated;                  /* a task: it has a date */
    int32_t     d0, d1;
    int         m0, m1;
    agd_dt_t    was;                    /* the start as it came: its kind and zone */
    bool        ruled;
    agd_rule_t  rule;
    agd_alarm_t al[AGD_ALARMS_MAX];
    int         nal;
    uint32_t    color;
    int         prio;
    bool        bday, year;             /* a birthday: whole day; the year is known */
} agd_form_t;

void agd_form_load(agd_form_t *f, const agd_cal_t *c, const agd_ev_t *e, int64_t wall);
bool agd_form_save(agd_form_t *f, int scope);           /* AGD_ONLY... of a repeated one */

/* ---- one thing (agd_ui_edit.c) -------------------------------------------------------------------------- */

void agd_ref_of(agd_ref_t *r, const agd_cal_t *c, const agd_ev_t *e, int64_t wall);
bool agd_ref_find(const agd_ref_t *r, agd_cal_t **c, agd_ev_t **e);
void agd_detail_open(const agd_cal_t *c, const agd_ev_t *e, int64_t wall);
void agd_detail_build(lv_obj_t *page);
void agd_event_new(int32_t day, int minutes);   /* minutes -1: whole day; -2: the next hour */
void agd_event_build(lv_obj_t *page);
void agd_repeat_build(lv_obj_t *page);
void agd_task_new(int32_t day);                 /* 0: no date */
void agd_task_edit(const agd_cal_t *c, const agd_ev_t *e);
void agd_task_build(lv_obj_t *page);
void agd_bday_new(void);
void agd_bday_edit(const agd_cal_t *c, const agd_ev_t *e);
void agd_bday_build(lv_obj_t *page);
bool agd_edit_back(void);                       /* true: it asked before losing something */
void agd_edit_free(void);
void agd_del(const agd_ref_t *r);               /* asks, and how much of it */

/* ---- settings (agd_ui_set.c) ------------------------------------------------------------------------------ */

void agd_settings_build(lv_obj_t *page);
void agd_cals_build(lv_obj_t *page);
void agd_cal_build(lv_obj_t *page);
void agd_cal_new(int kind);
void agd_sub_build(lv_obj_t *page);
void agd_remind_build(lv_obj_t *page);
void agd_files_build(lv_obj_t *page);
void agd_files_open(void);
bool agd_files_back(void);
void agd_mute_card(lv_obj_t *parent, bool all);         /* why a reminder may not ring */
const char *agd_mute_text(unsigned mute, int i);
void agd_import_tick(void);

/* What the repeat editor can show of a rule: 0 it cannot */
enum { AGR_SPECIAL = 0, AGR_PLAIN, AGR_NTH, AGR_LAST };
int  agd_rule_shape(const agd_rule_t *r, const agd_dt_t *start);
