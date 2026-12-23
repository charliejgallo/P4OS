/*
 * P4OS - Agenda: one event, one task, one birthday: seen, written, changed
 * and taken away (agd_ui.h).
 *
 * What is being written is in F, not in the screen: the page is built again
 * when the board is turned or the repetition's page closes, and shows F.
 * The times of the form are the board's; an event that came in another
 * zone keeps it, and only its hour is worked out.
 */
#include "agd_ui.h"

#include "aos_hal.h"

#include <stdio.h>
#include <stdlib.h>

static agd_form_t *F;

/* The repetition being chosen */
static struct {
    int     freq, every, mode;          /* mode: AGR_PLAIN, AGR_NTH, AGR_LAST */
    unsigned wd;
    int     end;                        /* 0 never, 1 a day, 2 times */
    int32_t until;
    int     count;
} RP;

/* ---- names of things ------------------------------------------------------------------------------------ */

void agd_ref_of(agd_ref_t *r, const agd_cal_t *c, const agd_ev_t *e, int64_t wall)
{
    memset(r, 0, sizeof *r);
    agd_copy(r->file, sizeof r->file, c->file);
    agd_copy(r->uid, sizeof r->uid, e->uid);
    r->exc = e->rid.kind != AGD_T_NONE;
    r->wall = r->exc ? e->rid.wall : wall;
}

bool agd_ref_find(const agd_ref_t *r, agd_cal_t **c, agd_ev_t **e)
{
    *c = agd_cal_by_file(r->file);
    if (!*c) return false;
    size_t n = strlen(r->uid);
    for (int i = 0; i < (*c)->n; i++) {
        agd_ev_t *x = (*c)->ev[i];
        /* a uid longer than the name kept: its start is enough */
        if (strncmp(x->uid, r->uid, n) || (x->uid[n] && n < sizeof r->uid - 2)) continue;
        if ((x->rid.kind != AGD_T_NONE) != r->exc || (r->exc && x->rid.wall != r->wall)) continue;
        *e = x;
        return true;
    }
    return false;
}

static bool form(void)
{
    if (!F) F = agd_alloc(sizeof *F);
    if (F) memset(F, 0, sizeof *F);
    return F != NULL;
}

void agd_edit_free(void)
{
    agd_free(F);
    F = NULL;
}

/* ---- seeing one -------------------------------------------------------------------------------------------- */

void agd_detail_open(const agd_cal_t *c, const agd_ev_t *e, int64_t wall)
{
    agd_ref_t r;                        /* c and e may be in what the screen is about to free */
    agd_ref_of(&r, c, e, wall);
    if (e->type == AGD_TODO) {
        agd_task_edit(c, e);
        return;
    }
    if (e->flags & AGD_FL_BDAY && !c->sub) {
        agd_bday_edit(c, e);
        return;
    }
    AU.ref = r;
    AU.from_ring = false;
    agu_go(AGS_DETAIL);
}

static void ring_of(agd_ring_t *r, const agd_cal_t *c, const agd_ev_t *e, int64_t wall)
{
    memset(r, 0, sizeof *r);
    r->t0 = agd_dt_utc_at(&e->start, wall);
    r->t1 = e->type == AGD_TODO ? agd_todo_due(e, NULL) : agd_ev_end(e, wall, r->t0);
    r->wall = wall;
    r->uh = e->uh;
    r->fh = agd_hash(c->file);
    r->allday = agd_ev_allday(e);
    r->todo = e->type == AGD_TODO;
    agd_copy(r->title, sizeof r->title, e->title);
    agd_copy(r->place, sizeof r->place, e->place);
}

static int64_t start_of(const agd_ev_t *e, const agd_ref_t *r) { return r->exc || !e->rule ? (e->nrd && !r->exc ? r->wall : e->start.wall) : r->wall; }

static void snooze_cb(lv_event_t *ev)
{
    int min = (int)(intptr_t)lv_event_get_user_data(ev);
    agd_cal_t *c;
    agd_ev_t *e;
    const agd_ref_t *ref = agu_top() == AGS_DETAIL ? &AU.ref : &F->ref;
    if (!agd_ref_find(ref, &c, &e)) return;
    agd_ring_t r;
    ring_of(&r, c, e, start_of(e, ref));
    if (min == -2) agd_remind_unsnooze(r.uh, r.wall);
    else {
        agd_remind_snooze(&r, min);
        aos_ui_toast(_("Pospuesto"), 1500);
    }
    AU.from_ring = false;
    agu_rebuild();
}

/* What a notice opens: put it off again, or see until when it is */
static void snooze_card(lv_obj_t *b, const agd_ev_t *e, int64_t wall)
{
    int64_t until = agd_remind_snoozed(e->uh, wall);
    if (!until && !AU.from_ring) return;
    lv_obj_t *k = agu_card(b);
    if (until) {
        char t[120], d[60], h[16];
        agd_ui_day(d, sizeof d, agd_day_of(agd_local(until)), agd_today());
        agd_ui_hour(h, sizeof h, agd_local(until));
        snprintf(t, sizeof t, _("Vuelve a avisar %s, %s"), d, h);
        agu_wrap(k, t, aos_font_body, AOS_C_ORANGE);
        agu_btn(k, NULL, _("No avisar más"), AOS_C_CARD2, snooze_cb, (void *)(intptr_t)-2);
        return;
    }
    agu_label(k, _("Avisar de nuevo en"), aos_font_small, AOS_C_DIM);
    lv_obj_t *r = agu_chips(k);
    static const int16_t MIN[5] = { 5, 15, 30, 60, -1 };
    const char *const T[5] = { _("5 min"), _("15 min"), _("30 min"), _("1 hora"), _("Mañana") };
    for (int i = 0; i < 5; i++) agu_chip(r, T[i], false, snooze_cb, (void *)(intptr_t)MIN[i]);
}

static void edit_cb(lv_event_t *ev);
static void del_cb(lv_event_t *ev)
{
    (void)ev;
    agd_ref_t r = agu_top() == AGS_DETAIL ? AU.ref : F->ref;
    agd_del(&r);
}

static void line(lv_obj_t *k, const char *glyph, const char *text, bool outside)
{
    lv_obj_t *r = agu_box(k, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(r, 16, 0);
    lv_obj_set_style_pad_ver(r, 6, 0);
    agu_label(r, glyph, &aos_sym_28, AOS_C_DIM);
    char *s = agd_alloc(2400);
    if (s && outside) aos_text_safe(s, 2400, text);
    lv_obj_t *l = agu_label(r, s && outside ? s : text, aos_font_body, AOS_C_TEXT);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_flex_grow(l, 1);
    agd_free(s);
}

void agd_detail_build(lv_obj_t *page)
{
    agd_cal_t *c;
    agd_ev_t *e;
    lv_obj_t *bar = agu_bar(page, _("Atrás"), _("Evento")), *b = agu_body(page);
    if (!agd_ref_find(&AU.ref, &c, &e)) {
        agu_wrap(b, _("Este evento ya no está."), aos_font_body, AOS_C_DIM);
        return;
    }
    if (!c->sub) {
        agu_icon(agu_bar_right(bar), AOS_SYM_DELETE, del_cb, NULL);
        agu_icon(agu_bar_right(bar), AOS_SYM_PENCIL, edit_cb, NULL);
    }
    int64_t wall = start_of(e, &AU.ref), t0 = agd_dt_utc_at(&e->start, wall), t1 = agd_ev_end(e, wall, t0);
    char t[320], d0[80], d1[80], h0[16], h1[16];
    lv_obj_t *k = agu_card(b);
    lv_obj_t *r = agu_box(k, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(r, 16, 0);
    lv_obj_t *dot = agu_box(r, 12, 40);
    lv_obj_set_style_radius(dot, 6, 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(dot, lv_color_hex(e->color ? e->color : c->color), 0);
    aos_text_safe(t, sizeof t, e->title[0] ? e->title : _("Sin título"));
    lv_obj_t *l = agu_label(r, t, aos_font_title, AOS_C_TEXT);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_flex_grow(l, 1);
    int32_t today = agd_today();
    if (agd_ev_allday(e)) {
        int32_t a = agd_day_of(wall), z = a + (e->ddays > 1 ? e->ddays - 1 : 0);
        agd_ui_day(d0, sizeof d0, a, today);
        agd_ui_day(d1, sizeof d1, z, today);
        if (a == z) snprintf(t, sizeof t, _("%s, todo el día"), d0);
        else snprintf(t, sizeof t, _("del %s al %s"), d0, d1);
    } else {
        int64_t a = agd_local(t0), z = agd_local(t1);
        agd_ui_day(d0, sizeof d0, agd_day_of(a), today);
        agd_ui_day(d1, sizeof d1, agd_day_of(z), today);
        agd_ui_hour(h0, sizeof h0, a);
        agd_ui_hour(h1, sizeof h1, z);
        if (t1 <= t0) snprintf(t, sizeof t, "%s, %s", d0, h0);
        else if (agd_day_of(a) == agd_day_of(z)) snprintf(t, sizeof t, "%s, %s - %s", d0, h0, h1);
        else snprintf(t, sizeof t, _("%s, %s hasta %s, %s"), d0, h0, d1, h1);
    }
    agd_ui_capital(t);
    line(k, AOS_SYM_CLOCK_OUTLINE, t, false);
    if (e->start.kind == AGD_T_ZONE && agd_tz_offset(e->start.zone, t0) != agd_tz_offset(agd_tz_local(), t0)) {
        /* its own hour, for who has to be there with others */
        agd_ui_hour(h0, sizeof h0, wall);
        snprintf(t, sizeof t, "%s %.80s", h0, agd_tz_id(e->start.zone));
        line(k, AOS_SYM_EARTH, t, true);
    }
    if (e->rule) {
        agd_ui_rule(t, sizeof t, e->rule, &e->start);
        agd_ui_capital(t);
        line(k, AOS_SYM_UPDATE, t, false);
    } else if (AU.ref.exc)
        line(k, AOS_SYM_UPDATE, _("Cambiado sólo este día de una serie"), false);
    if (e->place[0]) line(k, AOS_SYM_PIN, e->place, true);
    if (e->url[0]) line(k, AOS_SYM_WEB, e->url, true);
    snprintf(t, sizeof t, "%.70s%s%s", c->name, c->sub ? " · " : "", c->sub ? _("sólo lectura") : "");
    line(k, AOS_SYM_CALENDAR, t, true);
    if (e->notes[0]) {
        k = agu_card(b);
        char *s = agd_alloc(4096);
        if (s) aos_text_safe(s, 4096, e->notes);
        agu_wrap(k, s ? s : "", aos_font_body, AOS_C_TEXT);
        agd_free(s);
    }
    k = agu_card(b);
    bool any = false;
    if (c->quiet) line(k, AOS_SYM_BELL_OFF, _("Los avisos de este calendario están apagados"), false);
    else {
        bool allday = agd_ev_allday(e);
        for (int i = 0; i < e->nal; i++) {
            agd_ui_alarm(t, sizeof t, &e->al[i], allday);
            line(k, AOS_SYM_BELL_OUTLINE, t, false);
            any = true;
        }
        if (!any && c->def_alarm >= 0) {
            agd_alarm_t a = { .off = allday ? AG.day_at * 60 : -c->def_alarm * 60 };
            char x[100];
            agd_ui_alarm(x, sizeof x, &a, allday);
            snprintf(t, sizeof t, _("%s (el de su calendario)"), x);
            line(k, AOS_SYM_BELL_OUTLINE, t, false);
            any = true;
        }
        if (!any) line(k, AOS_SYM_BELL_OFF, _("Sin recordatorio"), false);
    }
    snooze_card(b, e, wall);
    if (any && !c->quiet) agd_mute_card(b, true);
}

/* ---- taking it away ------------------------------------------------------------------------------------------- */

static agd_ref_t s_del;

static void after_del(void)
{
    if (F) F->on = false;
    while (AU.depth > 1 && (agu_top() == AGS_DETAIL || agu_top() == AGS_EVENT || agu_top() == AGS_TASK || agu_top() == AGS_BDAY)) AU.depth--;
    agu_rebuild();
}

static void del_yes(int i, void *ud)
{
    (void)ud;
    agd_cal_t *c;
    agd_ev_t *e;
    if (!agd_ref_find(&s_del, &c, &e)) return;
    agd_remind_unsnooze(e->uh, s_del.wall);
    agd_edit_del(c, e, s_del.wall, i);
    agd_touch(c);
    after_del();
}

static void del_one(int i, void *ud)
{
    (void)i;
    del_yes(AGD_ALL, ud);
}

static void del_exc(int i, void *ud)
{
    /* an exception: that one, or its whole series */
    del_yes(i == 0 ? AGD_ONLY : i == 1 ? AGD_FOLLOWING : AGD_ALL, ud);
}

void agd_del(const agd_ref_t *r)
{
    agd_cal_t *c;
    agd_ev_t *e;
    s_del = *r;
    if (!agd_ref_find(r, &c, &e)) return;
    bool series = e->type == AGD_EVENT && !(e->flags & AGD_FL_BDAY) && (e->rule || e->nrd || r->exc);
    if (series) {
        const char *const T[3] = { _("!Sólo este"), _("!Este y los siguientes"), _("!Todos") };
        agu_sheet(_("Se repite. ¿Cuáles borrar?"), T, 3, -1, del_exc, NULL);
        return;
    }
    char t[200];
    snprintf(t, sizeof t, _("¿Borrar \"%.80s\"?"), e->title[0] ? e->title : _("Sin título"));
    agu_confirm(t, _("Borrar"), true, del_one, NULL);
}

/* ---- the form: opening it ---------------------------------------------------------------------------------------- */

static void default_alarm(void)
{
    F->nal = 0;
    if (F->task || AG.def_alarm < 0) return;
    F->al[0] = (agd_alarm_t){ .off = F->allday ? AG.day_at * 60 : -AG.def_alarm * 60 };
    F->nal = 1;
}

static void next_hour(void)
{
    int64_t w = agd_local(agd_now());
    int m = agd_sec_of(w) / 3600 * 60 + 60;
    if (F->d0 != agd_day_of(w)) m = 9 * 60;
    if (m >= 1440) m = 0, F->d0++;
    F->m0 = m;
}

void agd_event_new(int32_t day, int minutes)
{
    if (!form()) return;
    F->on = F->isnew = true;
    F->d0 = day;
    agd_cal_t *c = agd_cal_of_kind(AGD_CAL_EVENTS, true);
    if (c) agd_copy(F->file, sizeof F->file, c->file);
    if (minutes == -1) {
        F->allday = true;
        F->m0 = 9 * 60;
    } else if (minutes == -2) next_hour();
    else F->m0 = minutes;
    F->d1 = F->d0;
    F->m1 = F->m0 + 60;
    if (F->m1 >= 1440) F->m1 -= 1440, F->d1++;
    if (F->allday) F->d1 = F->d0;
    default_alarm();
    agu_go(AGS_EVENT);
}

static void times(agd_form_t *f, int64_t a, int64_t z)
{
    f->d0 = agd_day_of(a);
    f->m0 = agd_sec_of(a) / 60;
    f->d1 = agd_day_of(z);
    f->m1 = agd_sec_of(z) / 60;
}

void agd_form_load(agd_form_t *f, const agd_cal_t *c, const agd_ev_t *e, int64_t wall)
{
    memset(f, 0, sizeof *f);
    f->on = true;
    agd_ref_of(&f->ref, c, e, wall);
    f->task = e->type == AGD_TODO;
    f->bday = (e->flags & AGD_FL_BDAY) != 0;
    f->series = e->rule || e->nrd || f->ref.exc;
    agd_copy(f->file, sizeof f->file, c->file);
    agd_copy(f->title, sizeof f->title, e->title);
    agd_copy(f->place, sizeof f->place, e->place);
    agd_copy(f->notes, sizeof f->notes, e->notes);
    f->color = e->color;
    f->prio = e->prio;
    f->nal = e->nal;
    if (e->nal) memcpy(f->al, e->al, sizeof *e->al * e->nal);
    if (e->rule) {
        f->ruled = true;
        f->rule = *e->rule;
    }
    f->was = e->start;
    f->allday = agd_ev_allday(e);
    if (f->bday) {
        int y, m, d;
        agd_bday_date(e, &y, &m, &d);
        f->year = y != 0;
        f->d0 = f->d1 = agd_days(y ? y : 2000, m, d);
    } else if (f->task) {
        f->dated = e->start.kind != AGD_T_NONE;
        f->allday = true;
        times(f, agd_wall(agd_today(), AG.day_at * 60), agd_wall(agd_today(), AG.day_at * 60));
        if (f->dated) {
            /* its date is when it is due; one with a start too becomes due
             * on the day it is saved with */
            const agd_dt_t *t = e->end.kind != AGD_T_NONE ? &e->end : &e->start;
            int64_t w = t->kind == AGD_T_DATE ? t->wall : agd_local(agd_dt_utc(t));
            times(f, w, w);
            f->allday = t->kind == AGD_T_DATE;
            f->was = *t;
        }
    } else {
        int64_t w = start_of(e, &f->ref), t0 = agd_dt_utc_at(&e->start, w);
        if (f->allday) {
            times(f, w + 9 * 3600, w + 10 * 3600);
            f->d1 = f->d0 + (e->ddays > 1 ? e->ddays - 1 : 0);
        } else
            times(f, agd_local(t0), agd_local(agd_ev_end(e, w, t0)));
    }
}

static void edit_cb(lv_event_t *ev)
{
    (void)ev;
    agd_cal_t *c;
    agd_ev_t *e;
    if (!agd_ref_find(&AU.ref, &c, &e) || c->sub || !form()) return;
    agd_form_load(F, c, e, AU.ref.wall);
    agu_go(AGS_EVENT);
}

/* ---- the form: saving it ------------------------------------------------------------------------------------------ */

/* An hour of the form, told in the zone the event had */
static agd_dt_t stamp(const agd_form_t *f, int32_t day, int min)
{
    agd_dt_t t = { .wall = agd_wall(day, 0), .kind = AGD_T_DATE };
    if (f->allday) return t;
    t.wall = agd_wall(day, min * 60);
    if (f->was.kind == AGD_T_FLOAT) t.kind = AGD_T_FLOAT;
    else if (f->was.kind == AGD_T_UTC) {
        t.wall = agd_local_utc(t.wall);
        t.kind = AGD_T_UTC;
    } else if (f->was.kind == AGD_T_ZONE) {
        t.wall = agd_tz_to_wall(f->was.zone, agd_local_utc(t.wall));
        t.kind = AGD_T_ZONE;
        t.zone = f->was.zone;
    } else {
        t.kind = AGD_T_ZONE;            /* a new one says where it is: any other calendar reads it right */
        t.zone = (int16_t)agd_tz_local();
    }
    return t;
}

/* The end of a rule is a day in the form; in the file, an instant if it has hours */
static void until_of(const agd_form_t *f, agd_rule_t *r)
{
    if (r->until.kind == AGD_T_NONE) return;
    int32_t d = agd_day_of(r->until.kind == AGD_T_UTC ? agd_local(r->until.wall) : r->until.wall);
    if (f->allday) r->until = (agd_dt_t){ .wall = agd_wall(d, 0), .kind = AGD_T_DATE };
    else if (f->was.kind == AGD_T_FLOAT) r->until = (agd_dt_t){ .wall = agd_wall(d, 86399), .kind = AGD_T_FLOAT };
    else r->until = (agd_dt_t){ .wall = agd_local_utc(agd_wall(d, 86399)), .kind = AGD_T_UTC };
}

/* To another calendar: every event of the series */
static void move_to(agd_cal_t *from, agd_cal_t *to, const char *uid)
{
    uint32_t h = agd_hash(uid);
    for (int i = from->n - 1; i >= 0; i--) {
        agd_ev_t *e = from->ev[i];
        if (e->uh != h || strcmp(e->uid, uid) || !agd_cal_add(to, e)) continue;
        memmove(&from->ev[i], &from->ev[i + 1], sizeof *from->ev * (size_t)(from->n - i - 1));
        from->n--;
    }
    agd_touch(from);
    agd_touch(to);
}

static bool put(agd_form_t *f, int scope)
{
    agd_cal_t *c = NULL, *to = agd_cal_by_file(f->file);
    agd_ev_t *old = NULL, *n = agd_ev_new(f->task ? AGD_TODO : AGD_EVENT);
    if (!n || !to) {
        agd_free(n);
        return false;
    }
    if (!f->isnew && !agd_ref_find(&f->ref, &c, &old)) f->isnew = true;     /* it went away meanwhile: a new one, then */
    char uid[48];
    if (old) {
        *n = *old;                      /* what the form does not show stays */
        n->ovr = NULL;
    } else {
        agd_ev_uid(uid, sizeof uid);
        n->uid = uid;
        n->created = agd_now();
    }
    n->modified = agd_now();
    n->title = agd_trim(f->title);
    n->place = agd_trim(f->place);
    n->notes = f->notes;
    n->color = f->color;
    n->prio = (uint8_t)f->prio;
    n->al = f->al;
    n->nal = (uint8_t)f->nal;
    agd_dt_t end = { 0 };
    if (f->task) {
        n->start = (agd_dt_t){ 0 };
        n->end = (agd_dt_t){ 0 };
        if (f->dated) n->start = stamp(f, f->d0, f->m0);
        else f->ruled = false, n->nal = 0;
        n->dur = n->ddays = 0;
    } else {
        n->start = stamp(f, f->d0, f->m0);
        n->dur = 0;
        n->ddays = 0;
        if (f->allday) n->ddays = f->d1 >= f->d0 ? f->d1 - f->d0 + 1 : 1;
        else {
            end = stamp(f, f->d1, f->m1);
            n->dur = agd_dt_utc(&end) - agd_dt_utc(&n->start);
            if (n->dur < 0) n->dur = 0;
        }
    }
    n->rule = f->ruled ? &f->rule : NULL;
    if (n->rule) until_of(f, n->rule);
    if (!old) {
        if (n->rule) n->start.wall = agd_rule_align(n->rule, &n->start);
        agd_ev_t *p = agd_ev_dup(n);
        if (p && agd_cal_add(to, p)) agd_touch(to);
        else agd_free(p);
    } else {
        agd_ref_t r = f->ref;
        agd_remind_unsnooze(old->uh, r.wall);
        if (f->task) {
            /* a task has one time at once, and no exceptions */
            agd_ev_t *p = agd_ev_dup(n);
            if (p && agd_cal_add(c, p)) agd_cal_del(c, old);
        } else {
            agd_ev_t *m = old;
            if (r.exc && scope != AGD_ONLY && !(m = agd_cal_find(c, r.uid))) m = old;
            agd_edit_put(c, m, r.wall, scope, n);
        }
        agd_touch(c);
        if (to != c) move_to(c, to, r.uid);
    }
    agd_free(n);
    return true;
}

static bool put_bday(agd_form_t *f)
{
    agd_cal_t *c = NULL;
    agd_ev_t *old = NULL, *n = agd_ev_new(AGD_EVENT), *p = NULL;
    agd_rule_t *r = agd_alloc(sizeof *r);
    if (!f->isnew) agd_ref_find(&f->ref, &c, &old);
    if (!c) c = agd_cal_of_kind(AGD_CAL_BDAYS, true);
    char uid[48];
    if (n && r && c) {
        if (old) {
            *n = *old;
            n->ovr = NULL;
        } else {
            agd_ev_uid(uid, sizeof uid);
            n->uid = uid;
            n->created = agd_now();
        }
        int y, m, d;
        agd_civil(f->d0, &y, &m, &d);
        n->title = agd_trim(f->title);
        n->notes = f->notes;
        n->modified = agd_now();
        n->al = f->al;
        n->nal = (uint8_t)f->nal;
        if (agd_bday_make(n, r, f->year ? y : 0, m, d, AG.feb29)) p = agd_ev_dup(n);
        if (p && agd_cal_add(c, p)) {
            if (old) agd_cal_del(c, old);
            agd_touch(c);
        } else {
            agd_free(p);
            p = NULL;
        }
    }
    agd_free(r);
    agd_free(n);
    return p != NULL;
}

bool agd_form_save(agd_form_t *f, int scope) { return f->bday ? put_bday(f) : put(f, scope); }

static void save(int scope)
{
    if (!agd_form_save(F, scope)) aos_ui_toast(_("No hay memoria para guardarlo"), 2500);
    F->on = false;
    if (!F->task && !F->bday) AU.day = F->d0;
    /* back to the list: the detail may not be of this one any more */
    while (AU.depth > 1 && (agu_top() == AGS_EVENT || agu_top() == AGS_DETAIL || agu_top() == AGS_TASK || agu_top() == AGS_BDAY)) AU.depth--;
    agu_rebuild();
}

static void scope_cb(int i, void *ud)
{
    int first = (int)(intptr_t)ud;
    save(i + first);
}

static void save_cb(lv_event_t *ev)
{
    (void)ev;
    agu_kb_hide();
    if (!F->task && !F->allday && agd_wall(F->d1, F->m1 * 60) < agd_wall(F->d0, F->m0 * 60)) {
        aos_ui_toast(_("Termina antes de empezar"), 2000);
        return;
    }
    if (!F->task && F->allday && F->d1 < F->d0) {
        aos_ui_toast(_("Termina antes de empezar"), 2000);
        return;
    }
    if (F->isnew || F->task || !F->series) {
        save(AGD_ALL);
        return;
    }
    if (strcmp(F->file, F->ref.file)) {         /* a series lives in one calendar, whole */
        save(AGD_ALL);
        return;
    }
    if (F->ref.exc) {
        save(AGD_ONLY);
        return;
    }
    const char *const T[3] = { _("Sólo este"), _("Este y los siguientes"), _("Todos") };
    /* another repetition for one of them alone means nothing */
    int first = F->rule_dirty ? 1 : 0;
    agu_sheet(_("Se repite. ¿Cuáles cambiar?"), T + first, 3 - first, -1, scope_cb, (void *)(intptr_t)first);
}

static void lose_cb(int i, void *ud)
{
    (void)i;
    (void)ud;
    F->on = false;
    agu_pop();
}

bool agd_edit_back(void)
{
    int t = agu_top();
    if (t != AGS_EVENT && t != AGS_TASK && t != AGS_BDAY) return false;
    if (!F || !F->on || !F->dirty) return false;
    agu_confirm(_("¿Salir sin guardar los cambios?"), _("Salir sin guardar"), true, lose_cb, NULL);
    return true;
}

/* ---- the form: its pieces ------------------------------------------------------------------------------------------- */

static void text_cb(lv_event_t *e)
{
    char *to = lv_event_get_user_data(e);
    size_t n = to == F->notes ? sizeof F->notes : sizeof F->title;
    agd_copy(to, n, lv_textarea_get_text(lv_event_get_target(e)));
    F->dirty = true;
}

static lv_obj_t *field(lv_obj_t *b, const char *label, char *text, const char *hint, bool one)
{
    lv_obj_t *ta = agu_field(b, label, text, hint, one, one ? 180 : 1800);
    lv_obj_add_event_cb(ta, text_cb, LV_EVENT_VALUE_CHANGED, text);
    return ta;
}

static void allday_cb(lv_event_t *e)
{
    F->allday = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    F->dirty = true;
    if (F->task) F->nal = 0;
    else {
        if (F->d1 < F->d0) F->d1 = F->d0;
        default_alarm();                /* "15 minutes before" says nothing of a whole day */
    }
    agu_rebuild();
}

static void when_cb(int32_t v, void *ud)
{
    int what = (int)(intptr_t)ud;
    int64_t a = agd_wall(F->d0, F->m0 * 60), len = agd_wall(F->d1, F->m1 * 60) - a;
    F->dirty = true;
    switch (what) {
    case 0: F->d0 = v; break;
    case 1: F->m0 = v; break;
    case 2: F->d1 = v; break;
    default: F->m1 = v; break;
    }
    if (what < 2 && len >= 0) {         /* moving the start takes the end along */
        a = agd_wall(F->d0, F->m0 * 60) + len;
        F->d1 = agd_day_of(a);
        F->m1 = agd_sec_of(a) / 60;
    } else if (what == 3 && F->d1 == F->d0 && F->m1 < F->m0)
        F->d1++;                        /* from 22:00 to 2:00 is the next day */
    agu_rebuild();
}

static void ask_cb(lv_event_t *e)
{
    int what = (int)(intptr_t)lv_event_get_user_data(e);
    const char *t = F->task ? _("Vence") : what < 2 ? _("Empieza") : _("Termina");
    if (what & 1) agu_pick_time(t, what == 1 ? F->m0 : F->m1, when_cb, (void *)(intptr_t)what);
    else agu_pick_day(t, what == 0 ? F->d0 : F->d1, when_cb, (void *)(intptr_t)what);
}

/* "Empieza   [mar 23 dic] [10:00]" */
static void when_row(lv_obj_t *k, const char *name, int32_t day, int min, int what)
{
    char t[60];
    lv_obj_t *r = agu_box(k, lv_pct(100), 76);
    lv_obj_align(agu_label(r, name, aos_font_body, AOS_C_TEXT), LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t *h = agu_box(r, LV_SIZE_CONTENT, 76);
    lv_obj_set_flex_flow(h, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(h, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(h, 12, 0);
    lv_obj_align(h, LV_ALIGN_RIGHT_MID, 0, 0);
    int y, y0;
    agd_civil(day, &y, NULL, NULL);
    agd_civil(agd_today(), &y0, NULL, NULL);
    agd_ui_fmt(t, sizeof t, y == y0 ? _("{S} {d} de {s}") : _("{S} {d} de {s} {y}"), day);
    agd_ui_capital(t);
    agu_chip(h, t, false, ask_cb, (void *)(intptr_t)what);
    if (min >= 0) {
        agd_ui_hour(t, sizeof t, min * 60);
        agu_chip(h, t, false, ask_cb, (void *)(intptr_t)(what + 1));
    }
}

static void cal_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= AG.n) return;
    agd_copy(F->file, sizeof F->file, AG.c[i]->file);
    F->dirty = true;
    agu_rebuild();
}

static void cal_chips(lv_obj_t *b, int kind, const char *title)
{
    int n = 0;
    for (int i = 0; i < AG.n; i++) n += !AG.c[i]->sub && AG.c[i]->kind == kind;
    if (n < 2) return;
    agu_head(b, title);
    lv_obj_t *r = agu_chips(b);
    for (int i = 0; i < AG.n; i++) {
        if (AG.c[i]->sub || AG.c[i]->kind != kind) continue;
        char t[80];
        aos_text_safe(t, sizeof t, AG.c[i]->name);
        bool on = !strcmp(AG.c[i]->file, F->file);
        lv_obj_t *k = agu_chip(r, t, on, cal_cb, (void *)(intptr_t)i);
        if (on) lv_obj_set_style_bg_color(k, lv_color_mix(lv_color_hex(AG.c[i]->color), lv_color_black(), LV_OPA_70), 0);
    }
}

static void color_cb(lv_event_t *e)
{
    F->color = (uint32_t)(uintptr_t)lv_event_get_user_data(e);
    F->dirty = true;
    agu_rebuild();
}

static void repeat_cb(lv_event_t *e);

static void alarm_del_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i >= F->nal) return;
    memmove(&F->al[i], &F->al[i + 1], sizeof *F->al * (size_t)(F->nal - i - 1));
    F->nal--;
    F->dirty = true;
    agu_rebuild();
}

static const int16_t BEFORE[10] = { 0, 5, 10, 15, 30, 60, 120, 1440, 2880, 10080 };
static const int8_t  DAYS_BEFORE[5] = { 0, 1, 2, 3, 7 };

static agd_alarm_t choice(int i)
{
    if (F->allday) return (agd_alarm_t){ .off = AG.day_at * 60 - DAYS_BEFORE[i] * AGD_DAY };
    return (agd_alarm_t){ .off = -BEFORE[i] * 60 };
}

static void alarm_pick(int i, void *ud)
{
    (void)ud;
    if (F->nal >= AGD_ALARMS_MAX) return;
    agd_alarm_t a = choice(i);
    for (int k = 0; k < F->nal; k++) if (!F->al[k].is_abs && F->al[k].off == a.off) return;
    F->al[F->nal++] = a;
    F->dirty = true;
    agu_rebuild();
}

static void alarm_add_cb(lv_event_t *e)
{
    (void)e;
    static char t[10][60];
    const char *l[10];
    int n = F->allday ? 5 : 10;
    for (int i = 0; i < n; i++) {
        agd_alarm_t a = choice(i);
        agd_ui_alarm(t[i], sizeof t[i], &a, F->allday);
        l[i] = t[i];
    }
    agu_sheet(_("Recordatorio"), l, n, -1, alarm_pick, NULL);
}

static void alarms(lv_obj_t *b)
{
    char t[100];
    agu_head(b, _("Recordatorios"));
    lv_obj_t *k = agu_card(b);
    for (int i = 0; i < F->nal; i++) {
        lv_obj_t *r = agu_box(k, lv_pct(100), 76);
        agd_ui_alarm(t, sizeof t, &F->al[i], F->allday);
        lv_obj_align(agu_label(r, t, aos_font_body, AOS_C_TEXT), LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_align(agu_icon(r, AOS_SYM_CLOSE, alarm_del_cb, (void *)(intptr_t)i), LV_ALIGN_RIGHT_MID, 0, 0);
    }
    const agd_cal_t *c = agd_cal_by_file(F->file);
    if (!F->nal && !F->task && c && c->def_alarm >= 0) {
        agd_alarm_t a = { .off = F->allday ? AG.day_at * 60 : -c->def_alarm * 60 };
        char x[80];
        agd_ui_alarm(x, sizeof x, &a, F->allday);
        snprintf(t, sizeof t, _("%s (el de su calendario)"), x);
        agu_wrap(k, t, aos_font_small, AOS_C_DIM);
    }
    if (F->nal < AGD_ALARMS_MAX) agu_btn(k, AOS_SYM_PLUS, _("Agregar"), AOS_C_CARD2, alarm_add_cb, NULL);
    if (F->nal) agd_mute_card(b, true);
}

static void repeat_row(lv_obj_t *k)
{
    char t[200];
    if (F->ref.exc) {
        agu_row(k, _("Se repite"), _("Cambiado sólo este día"), NULL, NULL);
        return;
    }
    if (F->ruled) {
        agd_dt_t s = stamp(F, F->d0, F->m0);
        agd_ui_rule(t, sizeof t, &F->rule, &s);
        agd_ui_capital(t);
    } else
        agd_copy(t, sizeof t, _("No"));
    agu_row(k, _("Se repite"), t, repeat_cb, NULL);
}

void agd_event_build(lv_obj_t *page)
{
    if (!F || !F->on) return;
    lv_obj_t *bar = agu_bar(page, _("Cancelar"), F->isnew ? _("Nuevo evento") : _("Editar"));
    agu_btn(agu_bar_right(bar), NULL, _("Guardar"), AOS_C_ACCENT, save_cb, NULL);
    lv_obj_t *b = agu_body(page);
    field(b, NULL, F->title, _("Título"), true);
    field(b, NULL, F->place, _("Lugar"), true);
    lv_obj_t *k = agu_card(b);
    agu_switch(k, _("Todo el día"), F->allday, allday_cb, NULL);
    when_row(k, _("Empieza"), F->d0, F->allday ? -1 : F->m0, 0);
    when_row(k, _("Termina"), F->d1, F->allday ? -1 : F->m1, 2);
    repeat_row(k);
    cal_chips(b, AGD_CAL_EVENTS, _("Calendario"));
    alarms(b);
    agu_head(b, _("Notas"));
    field(b, NULL, F->notes, NULL, false);
    agu_head(b, _("Color"));
    agu_colors(b, F->color, true, color_cb);
    if (!F->isnew) {
        lv_obj_t *d = agu_btn(b, AOS_SYM_DELETE, _("Borrar"), AOS_C_CARD, del_cb, NULL);
        lv_obj_set_width(d, lv_pct(100));
    }
    agu_kb(page, b);
}

/* ---- the repetition --------------------------------------------------------------------------------------------------- */

static void rp_from(void)
{
    agd_dt_t s = stamp(F, F->d0, F->m0);
    memset(&RP, 0, sizeof RP);
    RP.every = 1;
    RP.mode = AGR_PLAIN;
    RP.count = 10;
    RP.until = F->d0 + 90;
    RP.wd = 1u << agd_wday(F->d0);
    if (!F->ruled) return;
    const agd_rule_t *r = &F->rule;
    int shape = agd_rule_shape(r, &s);
    if (shape == AGR_SPECIAL) {
        RP.freq = -1;
        return;
    }
    RP.freq = r->freq;
    RP.every = r->interval ? r->interval : 1;
    RP.mode = shape;
    if (r->freq == AGD_F_WEEK && r->nbyday) {
        RP.wd = 0;
        for (int i = 0; i < r->nbyday; i++) RP.wd |= 1u << r->byday[i].wd;
    }
    if (r->count) {
        RP.end = 2;
        RP.count = r->count;
    } else if (r->until.kind != AGD_T_NONE) {
        RP.end = 1;
        RP.until = agd_day_of(r->until.kind == AGD_T_UTC ? agd_local(r->until.wall) : r->until.wall);
    }
}

static void rp_to(void)
{
    if (RP.freq < 0) return;            /* the special one, as it was */
    agd_rule_t r;
    memset(&r, 0, sizeof r);
    F->ruled = RP.freq != 0;
    if (!RP.freq) {
        F->rule = r;
        return;
    }
    r.freq = (uint8_t)RP.freq;
    r.interval = (uint16_t)RP.every;
    if (AG.wkst != 0 && r.freq == AGD_F_WEEK && RP.every > 1) r.wkst = (uint8_t)AG.wkst;
    if (r.freq == AGD_F_WEEK) {
        unsigned wd = RP.wd ? RP.wd : 1u << agd_wday(F->d0);
        for (int i = 0; i < 7; i++) if (wd >> i & 1) r.byday[r.nbyday++] = (agd_byday_t){ 0, (uint8_t)i };
        if (r.nbyday == 1 && r.byday[0].wd == agd_wday(F->d0)) r.nbyday = 0;    /* that day's: it needs no saying */
    } else if (r.freq == AGD_F_MONTH && RP.mode == AGR_NTH) {
        int y, m, d;
        agd_civil(F->d0, &y, &m, &d);
        int nth = (d - 1) / 7 + 1;
        if (nth == 5) nth = -1;         /* a fifth one is not there every month */
        r.nbyday = 1;
        r.byday[0] = (agd_byday_t){ (int8_t)nth, (uint8_t)agd_wday(F->d0) };
    } else if (r.freq == AGD_F_MONTH && RP.mode == AGR_LAST)
        r.bymday_neg = 1u << 1;
    if (RP.end == 2) r.count = RP.count;
    else if (RP.end == 1) r.until = (agd_dt_t){ .wall = agd_wall(RP.until, 0), .kind = AGD_T_DATE };
    F->rule = r;
}

static void repeat_cb(lv_event_t *e)
{
    (void)e;
    agu_kb_hide();
    rp_from();
    agu_go(AGS_REPEAT);
}

/* what << 8 | value */
static void rp_cb(lv_event_t *e)
{
    int v = (int)(intptr_t)lv_event_get_user_data(e), x = (v & 0xFF);
    switch (v >> 8) {
    case 0:
        RP.freq = x;
        break;
    case 1: RP.every += x ? 1 : -1; break;
    case 2: RP.wd ^= 1u << x; break;
    case 3: RP.mode = x; break;
    case 4: RP.end = x; break;
    default: RP.count += x ? 1 : -1; break;
    }
    if (RP.every < 1) RP.every = 1;
    if (RP.every > 99) RP.every = 99;
    if (RP.count < 1) RP.count = 1;
    if (RP.count > 999) RP.count = 999;
    F->rule_dirty = F->dirty = true;
    rp_to();
    agu_rebuild();
}

#define V(what, x) ((void *)(intptr_t)((what) << 8 | (x)))

static void until_cb(int32_t v, void *ud)
{
    (void)ud;
    RP.until = v < F->d0 ? F->d0 : v;
    F->rule_dirty = F->dirty = true;
    rp_to();
    agu_rebuild();
}

static void until_ask_cb(lv_event_t *e) { (void)e; agu_pick_day(_("Hasta"), RP.until, until_cb, NULL); }

static void stepper(lv_obj_t *k, const char *text, int what)
{
    lv_obj_t *r = agu_box(k, lv_pct(100), 80);
    lv_obj_align(agu_label(r, text, aos_font_body, AOS_C_TEXT), LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_align(agu_icon(r, AOS_SYM_PLUS, rp_cb, V(what, 1)), LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_align(agu_icon(r, AOS_SYM_MINUS, rp_cb, V(what, 0)), LV_ALIGN_RIGHT_MID, -90, 0);
}

void agd_repeat_build(lv_obj_t *page)
{
    if (!F || !F->on) return;
    char t[200];
    agu_bar(page, _("Listo"), _("Repetición"));
    lv_obj_t *b = agu_body(page);
    if (F->ruled) {
        agd_dt_t s = stamp(F, F->d0, F->m0);
        agd_ui_rule(t, sizeof t, &F->rule, &s);
        agd_ui_capital(t);
        agu_wrap(b, t, aos_font_body, AOS_C_ACCENT);
        if (RP.freq < 0) agu_wrap(b, _("Vino de otro calendario y acá no se puede editar: se conserva, salvo que elijas otra."), aos_font_small, AOS_C_DIM);
    }
    lv_obj_t *r = agu_chips(b);
    const char *const FR[5] = { _("No"), _("Día"), _("Semana"), _("Mes"), _("Año") };
    static const uint8_t FV[5] = { 0, AGD_F_DAY, AGD_F_WEEK, AGD_F_MONTH, AGD_F_YEAR };
    for (int i = 0; i < 5; i++) agu_chip(r, FR[i], RP.freq == FV[i], rp_cb, V(0, FV[i]));
    if (RP.freq <= 0) return;
    lv_obj_t *k = agu_card(b);
    const char *one = RP.freq == AGD_F_DAY ? _("Cada día") : RP.freq == AGD_F_WEEK ? _("Cada semana") : RP.freq == AGD_F_MONTH ? _("Cada mes") : _("Cada año");
    const char *many = RP.freq == AGD_F_DAY ? _("Cada %d días") : RP.freq == AGD_F_WEEK ? _("Cada %d semanas") : RP.freq == AGD_F_MONTH ? _("Cada %d meses") : _("Cada %d años");
    if (RP.every == 1) agd_copy(t, sizeof t, one);
    else snprintf(t, sizeof t, many, RP.every);
    stepper(k, t, 1);
    if (RP.freq == AGD_F_WEEK) {
        r = agu_chips(k);
        for (int i = 0; i < 7; i++) {
            int d = (AG.wkst + i) % 7;
            agu_chip(r, agd_wd_short(d), RP.wd >> d & 1, rp_cb, V(2, d));
        }
    } else if (RP.freq == AGD_F_MONTH) {
        int y, m, d;
        agd_civil(F->d0, &y, &m, &d);
        r = agu_chips(k);
        snprintf(t, sizeof t, _("El día %d"), d);
        agu_chip(r, t, RP.mode == AGR_PLAIN, rp_cb, V(3, AGR_PLAIN));
        agd_rule_t x;
        memset(&x, 0, sizeof x);
        static const char *const NTH[6] = { N_("El último %s"), N_("El primer %s"), N_("El segundo %s"), N_("El tercer %s"), N_("El cuarto %s"), N_("El último %s") };
        snprintf(t, sizeof t, _(NTH[(d - 1) / 7 + 1]), agd_wd_name(agd_wday(F->d0)));
        agu_chip(r, t, RP.mode == AGR_NTH, rp_cb, V(3, AGR_NTH));
        if (d == agd_dim(y, m)) agu_chip(r, _("El último día"), RP.mode == AGR_LAST, rp_cb, V(3, AGR_LAST));
        if (d > 28 && RP.mode == AGR_PLAIN) agu_wrap(k, _("Los meses que no tienen ese día se saltean."), aos_font_small, AOS_C_DIM);
    }
    agu_head(b, _("Termina"));
    k = agu_card(b);
    r = agu_chips(k);
    agu_chip(r, _("Nunca"), RP.end == 0, rp_cb, V(4, 0));
    agu_chip(r, _("Un día"), RP.end == 1, rp_cb, V(4, 1));
    agu_chip(r, _("Después de unas veces"), RP.end == 2, rp_cb, V(4, 2));
    if (RP.end == 1) {
        agd_ui_fmt(t, sizeof t, _("{d} de {m} de {y}"), RP.until);
        agu_row(k, _("Hasta"), t, until_ask_cb, NULL);
    } else if (RP.end == 2) {
        snprintf(t, sizeof t, _("%d veces"), RP.count);
        stepper(k, t, 5);
    }
}

/* ---- a task ------------------------------------------------------------------------------------------------------------- */

void agd_task_new(int32_t day)
{
    if (!form()) return;
    F->on = F->isnew = F->task = true;
    F->allday = true;
    F->dated = day != 0;
    F->d0 = F->d1 = day ? day : agd_today();
    F->m0 = F->m1 = AG.day_at;
    agd_cal_t *c = AU.list[0] ? agd_cal_by_file(AU.list) : NULL;
    if (!c || c->sub) c = agd_cal_of_kind(AGD_CAL_TASKS, true);
    if (c) agd_copy(F->file, sizeof F->file, c->file);
    agu_go(AGS_TASK);
}

void agd_task_edit(const agd_cal_t *c, const agd_ev_t *e)
{
    if (!form()) return;
    agd_form_load(F, c, e, e->start.wall);
    agu_go(AGS_TASK);
}

static void dated_cb(lv_event_t *e)
{
    F->dated = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    F->dirty = true;
    if (!F->dated) F->ruled = false, F->nal = 0;
    agu_rebuild();
}

static void timed_cb(lv_event_t *e)
{
    F->allday = !lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    F->dirty = true;
    F->nal = 0;
    if (!F->allday) {
        F->al[0] = (agd_alarm_t){ 0 };  /* who gives an hour wants to be told */
        F->nal = 1;
        if (F->isnew) next_hour();      /* nine in the morning may have passed */
    }
    agu_rebuild();
}

static void prio_cb(lv_event_t *e)
{
    F->prio = (int)(intptr_t)lv_event_get_user_data(e);
    F->dirty = true;
    agu_rebuild();
}

static void toggle_cb(lv_event_t *ev)
{
    (void)ev;
    agd_cal_t *c;
    agd_ev_t *e;
    if (!agd_ref_find(&F->ref, &c, &e)) return;
    agd_remind_unsnooze(e->uh, e->start.wall);
    agd_todo_done(c, e, !(e->flags & AGD_FL_DONE), agd_now());
    agd_touch(c);
    F->on = false;
    agu_pop();
}

void agd_task_build(lv_obj_t *page)
{
    if (!F || !F->on) return;
    agd_cal_t *c = NULL;
    agd_ev_t *e = NULL;
    if (!F->isnew) agd_ref_find(&F->ref, &c, &e);
    bool ro = c && c->sub;
    lv_obj_t *bar = agu_bar(page, _("Atrás"), F->isnew ? _("Nueva tarea") : _("Tarea"));
    if (!ro) agu_btn(agu_bar_right(bar), NULL, _("Guardar"), AOS_C_ACCENT, save_cb, NULL);
    lv_obj_t *b = agu_body(page);
    if (ro) agu_wrap(b, _("Es de un calendario suscripto: sólo se puede ver."), aos_font_small, AOS_C_DIM);
    if (e) snooze_card(b, e, e->start.wall);
    field(b, NULL, F->title, _("Qué hay que hacer"), true);
    if (e && !ro) {
        lv_obj_t *d = agu_btn(b, AOS_SYM_CHECK, e->flags & AGD_FL_DONE ? _("Marcar como pendiente") : _("Marcar como hecha"), AOS_C_CARD, toggle_cb, NULL);
        lv_obj_set_width(d, lv_pct(100));
    }
    lv_obj_t *k = agu_card(b);
    agu_switch(k, _("Con fecha"), F->dated, dated_cb, NULL);
    if (F->dated) {
        agu_switch(k, _("Con hora"), !F->allday, timed_cb, NULL);
        when_row(k, _("Vence"), F->d0, F->allday ? -1 : F->m0, 0);
        repeat_row(k);
    }
    agu_head(b, _("Prioridad"));
    lv_obj_t *r = agu_chips(b);
    const char *const P[4] = { _("Ninguna"), _("Baja"), _("Media"), _("Alta") };
    static const uint8_t PV[4] = { 0, 9, 5, 1 };
    int now = F->prio == 0 ? 0 : F->prio < 5 ? 3 : F->prio == 5 ? 2 : 1;
    for (int i = 0; i < 4; i++) agu_chip(r, P[i], i == now, prio_cb, (void *)(intptr_t)PV[i]);
    cal_chips(b, AGD_CAL_TASKS, _("Lista"));
    if (F->dated) alarms(b);
    agu_head(b, _("Notas"));
    field(b, NULL, F->notes, NULL, false);
    if (e && !ro) {
        lv_obj_t *d = agu_btn(b, AOS_SYM_DELETE, _("Borrar"), AOS_C_CARD, del_cb, NULL);
        lv_obj_set_width(d, lv_pct(100));
    }
    agu_kb(page, b);
}

/* ---- a birthday ------------------------------------------------------------------------------------------------------------ */

static struct {
    lv_obj_t *d, *m, *y;
} BD;

#define YEAR0 1900

void agd_bday_new(void)
{
    if (!form()) return;
    F->on = F->isnew = true;
    F->d0 = agd_today();
    F->allday = F->bday = true;
    agu_go(AGS_BDAY);
}

void agd_bday_edit(const agd_cal_t *c, const agd_ev_t *e)
{
    if (!form()) return;
    agd_form_load(F, c, e, e->start.wall);
    agu_go(AGS_BDAY);
}

static void bday_wheel_cb(lv_event_t *e)
{
    (void)e;
    int y = (int)lv_roller_get_selected(BD.y), m = (int)lv_roller_get_selected(BD.m) + 1, d = (int)lv_roller_get_selected(BD.d) + 1;
    F->year = y != 0;
    int yy = y ? YEAR0 + y - 1 : 2000;
    if (d > agd_dim(yy, m)) {
        d = agd_dim(yy, m);
        lv_roller_set_selected(BD.d, (uint32_t)d - 1, LV_ANIM_ON);
    }
    F->d0 = agd_days(yy, m, d);
    F->dirty = true;
}

static void bday_save_cb(lv_event_t *ev)
{
    (void)ev;
    agu_kb_hide();
    if (!*agd_trim(F->title)) {
        aos_ui_toast(_("Falta el nombre"), 1800);
        return;
    }
    save(AGD_ALL);
}

static lv_obj_t *wheel(lv_obj_t *parent, const char *opts, int at, int32_t w)
{
    lv_obj_t *r = lv_roller_create(parent);
    lv_roller_set_options(r, opts, LV_ROLLER_MODE_NORMAL);
    lv_obj_set_style_text_font(r, aos_font_body, 0);
    lv_obj_set_style_text_color(r, AOS_C_DIM, 0);
    lv_obj_set_style_text_color(r, AOS_C_TEXT, LV_PART_SELECTED);
    lv_obj_set_style_bg_color(r, AOS_C_CARD, 0);
    lv_obj_set_style_bg_color(r, AOS_C_CARD2, LV_PART_SELECTED);
    lv_obj_set_style_border_width(r, 0, 0);
    lv_obj_set_style_text_line_space(r, 26, 0);
    lv_obj_set_width(r, w);
    lv_roller_set_visible_row_count(r, 3);
    lv_roller_set_selected(r, (uint32_t)at, LV_ANIM_OFF);
    lv_obj_add_event_cb(r, bday_wheel_cb, LV_EVENT_VALUE_CHANGED, NULL);
    return r;
}

void agd_bday_build(lv_obj_t *page)
{
    if (!F || !F->on) return;
    lv_obj_t *bar = agu_bar(page, _("Atrás"), F->isnew ? _("Nuevo cumpleaños") : _("Cumpleaños"));
    agu_btn(agu_bar_right(bar), NULL, _("Guardar"), AOS_C_ACCENT, bday_save_cb, NULL);
    lv_obj_t *b = agu_body(page);
    field(b, NULL, F->title, _("Nombre"), true);
    int y, m, d, now;
    agd_civil(F->d0, &y, &m, &d);
    agd_civil(agd_today(), &now, NULL, NULL);
    agd_buf_t o = { 0 };
    lv_obj_t *k = agu_card(b), *r = agu_box(k, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    for (int i = 1; i <= 31; i++) agd_buf_printf(&o, "%s%d", i > 1 ? "\n" : "", i);
    BD.d = wheel(r, o.p ? o.p : "", d - 1, 120);
    o.n = 0;
    for (int i = 1; i <= 12; i++) {
        char t[32];
        agd_copy(t, sizeof t, agd_month(i));
        agd_ui_capital(t);
        agd_buf_printf(&o, "%s%s", i > 1 ? "\n" : "", t);
    }
    BD.m = wheel(r, o.p ? o.p : "", m - 1, 250);
    o.n = 0;
    agd_buf_str(&o, _("Sin año"));
    for (int i = YEAR0; i <= now; i++) agd_buf_printf(&o, "\n%d", i);
    BD.y = wheel(r, o.p ? o.p : "", F->year && y >= YEAR0 ? y - YEAR0 + 1 : 0, 170);
    agd_buf_free(&o);
    if (m == 2 && d == 29) agu_wrap(k, AG.feb29 == AGD_MAR1 ? _("Los años sin 29 de febrero se festeja el 1 de marzo.") : _("Los años sin 29 de febrero se festeja el 28."), aos_font_small, AOS_C_DIM);
    alarms(b);
    agu_head(b, _("Notas"));
    field(b, NULL, F->notes, _("Ideas de regalo, el teléfono..."), false);
    if (!F->isnew) {
        lv_obj_t *x = agu_btn(b, AOS_SYM_DELETE, _("Borrar"), AOS_C_CARD, del_cb, NULL);
        lv_obj_set_width(x, lv_pct(100));
    }
    agu_kb(page, b);
}
