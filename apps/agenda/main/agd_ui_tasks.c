/*
 * P4OS - Agenda: the tasks and the birthdays (agd_ui.h).
 */
#include "agd_ui.h"

#include "aos_hal.h"

#include <stdio.h>
#include <stdlib.h>

#define DONE_SHOWN 60

static void scrolled_cb(lv_event_t *e) { AU.scroll[AU.tab] = lv_obj_get_scroll_y(lv_event_get_target(e)); }

/* ---- a task ------------------------------------------------------------------------------------------- */

static void free_cb(lv_event_t *e) { agd_free(lv_event_get_user_data(e)); }

static void check_cb(lv_event_t *e)
{
    const agd_ref_t *r = lv_event_get_user_data(e);
    agd_cal_t *c;
    agd_ev_t *t;
    if (!agd_ref_find(r, &c, &t)) return;
    bool was = t->flags & AGD_FL_DONE, rep = t->rule != NULL;
    agd_remind_unsnooze(t->uh, t->start.wall);
    bool now = agd_todo_done(c, t, !was, agd_now());
    agd_touch(c);
    if (!was && rep && !now) aos_ui_toast(_("Hecha. La próxima ya está anotada."), 1800);
    agu_rebuild();
}

static void task_cb(lv_event_t *e)
{
    const agd_ref_t *r = lv_event_get_user_data(e);
    agd_cal_t *c;
    agd_ev_t *t;
    if (agd_ref_find(r, &c, &t)) agd_task_edit(c, t);
}

void agu_task_row(lv_obj_t *parent, agd_cal_t *c, agd_ev_t *e, int32_t w)
{
    bool done = e->flags & AGD_FL_DONE, ht;
    int64_t due = agd_todo_due(e, &ht);
    char sub[160] = "", x[80], h[16];
    bool late = false;
    if (due != AGD_FOREVER) {
        int32_t d = agd_day_of(agd_local(due)), today = agd_today();
        agd_ui_day(x, sizeof x, d, today);
        agd_ui_capital(x);
        if (ht) {
            agd_ui_hour(h, sizeof h, agd_local(due));
            snprintf(sub, sizeof sub, "%s, %s", x, h);
        } else
            agd_copy(sub, sizeof sub, x);
        late = !done && (ht ? due < agd_now() : d < today);
    }
    if (e->rule) {
        size_t l = strlen(sub);
        agd_ui_rule(x, sizeof x, e->rule, &e->start);
        snprintf(sub + l, sizeof sub - l, "%s%s", l ? " · " : "", x);
    }
    agd_ref_t *r = agd_alloc(sizeof *r);
    if (!r) return;
    agd_ref_of(r, c, e, e->start.wall);
    int32_t hh = sub[0] ? 92 : 80;
    lv_obj_t *row = agu_box(parent, w, hh);
    lv_obj_set_style_radius(row, 18, 0);
    lv_obj_set_style_bg_color(row, AOS_C_CARD, 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(row, AOS_C_CARD2, LV_STATE_PRESSED);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(row, task_cb, LV_EVENT_CLICKED, r);
    lv_obj_add_event_cb(row, free_cb, LV_EVENT_DELETE, r);
    lv_obj_t *box = agu_box(row, 84, hh);
    lv_color_t col = lv_color_hex(e->color ? e->color : c->color);
    lv_obj_align(agu_label(box, done ? AOS_SYM_CHECK : AOS_SYM_CIRCLE_OUTLINE, &aos_sym_28, done ? AOS_C_DIM : col), LV_ALIGN_CENTER, 0, 0);
    if (!c->sub) {
        lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(box, check_cb, LV_EVENT_CLICKED, r);
    }
    int32_t tw = w - 84 - 24;
    const char *pr = e->prio && e->prio < 5 ? "!!!" : e->prio == 5 ? "!!" : e->prio ? "!" : NULL;
    if (pr && !done) {
        lv_obj_align(agu_label(row, pr, aos_font_body, AOS_C_ORANGE), LV_ALIGN_RIGHT_MID, -20, 0);
        tw -= 50;
    }
    lv_obj_align(agu_text(row, e->title[0] ? e->title : _("Sin título"), aos_font_body, done ? AOS_C_DIM : AOS_C_TEXT, tw), LV_ALIGN_LEFT_MID, 84, sub[0] ? -16 : 0);
    if (sub[0]) lv_obj_align(agu_text(row, sub, aos_font_caption, late ? AOS_C_RED : AOS_C_DIM, tw), LV_ALIGN_LEFT_MID, 84, 20);
}

/* ---- the list ------------------------------------------------------------------------------------------- */

typedef struct {
    agd_cal_t *c;
    agd_ev_t  *e;
    int64_t    due;
} item_t;

/* What is due first, then what matters more, then the oldest */
static int cmp_item(const void *x, const void *y)
{
    const item_t *a = x, *b = y;
    if (a->due != b->due) return a->due < b->due ? -1 : 1;
    int p = a->e->prio ? a->e->prio : 10, q = b->e->prio ? b->e->prio : 10;
    if (p != q) return p - q;
    if (a->e->created != b->e->created) return a->e->created < b->e->created ? -1 : 1;
    return strcmp(a->e->title, b->e->title);
}

static int cmp_done(const void *x, const void *y)
{
    const item_t *a = x, *b = y;
    return a->e->done_at > b->e->done_at ? -1 : a->e->done_at < b->e->done_at;
}

static void list_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    agd_copy(AU.list, sizeof AU.list, i >= 0 && i < AG.n ? AG.c[i]->file : "");
    AU.scroll[AGT_TASKS] = 0;
    agu_rebuild();
}

static void quick_cb(lv_event_t *e)
{
    lv_obj_t *ta = lv_event_get_target(e);
    char t[200];
    agd_copy(t, sizeof t, lv_textarea_get_text(ta));
    char *s = agd_trim(t);
    agd_cal_t *c = AU.list[0] ? agd_cal_by_file(AU.list) : NULL;
    if (!c || c->sub) c = agd_cal_of_kind(AGD_CAL_TASKS, true);
    agu_kb_hide();
    if (!*s || !c) return;
    agd_ev_t *n = agd_ev_new(AGD_TODO), *p;
    char uid[48];
    if (!n) return;
    agd_ev_uid(uid, sizeof uid);
    n->uid = uid;
    n->title = s;
    n->created = n->modified = agd_now();
    p = agd_ev_dup(n);
    agd_free(n);
    if (p && agd_cal_add(c, p)) agd_touch(c);
    agu_rebuild();
}

static void done_open_cb(lv_event_t *e)
{
    (void)e;
    AU.done_open = !AU.done_open;
    agu_rebuild();
}

static void clear_yes(int i, void *ud)
{
    (void)i;
    (void)ud;
    for (int k = 0; k < AG.n; k++) {
        agd_cal_t *c = AG.c[k];
        if (c->sub || (AU.list[0] && strcmp(AU.list, c->file))) continue;
        int n = c->n;
        for (int j = c->n - 1; j >= 0; j--) if (c->ev[j]->type == AGD_TODO && c->ev[j]->flags & AGD_FL_DONE) agd_cal_del(c, c->ev[j]);
        if (c->n != n) agd_touch(c);
    }
    agu_rebuild();
}

static void clear_cb(lv_event_t *e)
{
    (void)e;
    agu_confirm(_("¿Borrar las tareas hechas? No se pueden recuperar."), _("Borrar"), true, clear_yes, NULL);
}

void agd_view_tasks(lv_obj_t *body)
{
    int32_t w = lv_obj_get_style_width(body, 0), h = lv_obj_get_style_height(body, 0);
    lv_obj_t *col = agu_col(body, w, h);
    int32_t pad = AU.land ? w / 10 : AOS_UI_PAD, rw = w - 2 * pad;
    lv_obj_set_style_pad_hor(col, pad, 0);
    int lists = 0, total = 0;
    for (int i = 0; i < AG.n; i++) {
        lists += AG.c[i]->kind == AGD_CAL_TASKS;
        total += AG.c[i]->n;
    }
    if (AU.list[0] && !agd_cal_by_file(AU.list)) AU.list[0] = 0;
    if (lists > 1) {
        lv_obj_t *r = agu_chips(col);
        agu_chip(r, _("Todas"), !AU.list[0], list_cb, (void *)(intptr_t)-1);
        for (int i = 0; i < AG.n; i++) {
            if (AG.c[i]->kind != AGD_CAL_TASKS) continue;
            char s[80];
            aos_text_safe(s, sizeof s, AG.c[i]->name);
            agu_chip(r, s, !strcmp(AU.list, AG.c[i]->file), list_cb, (void *)(intptr_t)i);
        }
    }
    lv_obj_t *ta = agu_field(col, NULL, "", _("Agregar una tarea"), true, 190);
    lv_obj_add_event_cb(ta, quick_cb, LV_EVENT_READY, NULL);

    item_t *l = agd_alloc(sizeof *l * (size_t)(total + 1));
    int n = 0, nd = 0;
    for (int i = 0; l && i < AG.n; i++) {
        agd_cal_t *c = AG.c[i];
        if ((AU.list[0] && strcmp(AU.list, c->file)) || (!AU.list[0] && !c->visible)) continue;
        for (int k = 0; k < c->n; k++) {
            agd_ev_t *e = c->ev[k];
            if (e->type != AGD_TODO || e->flags & AGD_FL_CANCELLED) continue;
            /* the finished ones at the end of the same array */
            if (e->flags & AGD_FL_DONE) l[total - nd++] = (item_t){ c, e, 0 };
            else l[n++] = (item_t){ c, e, agd_todo_due(e, NULL) };
        }
    }
    if (l) {
        qsort(l, (size_t)n, sizeof *l, cmp_item);
        qsort(l + total - nd + 1, (size_t)nd, sizeof *l, cmp_done);
        int32_t today = agd_today();
        int sec = -1;
        for (int i = 0; i < n && i < 200; i++) {
            int32_t d = l[i].due == AGD_FOREVER ? INT32_MAX : agd_day_of(agd_local(l[i].due));
            int s = d < today ? 0 : d == today ? 1 : d <= today + 7 ? 2 : d < INT32_MAX ? 3 : 4;
            if (s != sec) {
                const char *const N[5] = { _("Atrasadas"), _("Hoy"), _("Esta semana"), _("Más adelante"), _("Sin fecha") };
                agu_head(col, N[sec = s]);
            }
            agu_task_row(col, l[i].c, l[i].e, rw);
        }
        if (!n) agu_wrap(col, nd ? _("Está todo hecho.") : _("No hay tareas."), aos_font_body, AOS_C_DIM);
        if (nd) {
            char t[64];
            lv_obj_t *r = agu_chips(col);
            snprintf(t, sizeof t, _("Hechas (%d)"), nd);
            agu_btn(r, AU.done_open ? AOS_SYM_CHEVRON_UP : AOS_SYM_CHEVRON_DOWN, t, AOS_C_CARD, done_open_cb, NULL);
            if (AU.done_open) agu_btn(r, AOS_SYM_DELETE, _("Borrar hechas"), AOS_C_CARD, clear_cb, NULL);
            for (int i = 0; AU.done_open && i < nd && i < DONE_SHOWN; i++) agu_task_row(col, l[total - nd + 1 + i].c, l[total - nd + 1 + i].e, rw);
        }
    }
    agd_free(l);
    agu_kb(AU.page, NULL);
    lv_obj_update_layout(col);
    lv_obj_scroll_to_y(col, AU.scroll[AGT_TASKS], LV_ANIM_OFF);
    lv_obj_add_event_cb(col, scrolled_cb, LV_EVENT_SCROLL, NULL);
}

/* ---- birthdays --------------------------------------------------------------------------------------------- */

typedef struct {
    agd_cal_t *c;
    agd_ev_t  *e;
    int32_t    day;
    int        age;
} bday_t;

static int cmp_bday(const void *x, const void *y)
{
    const bday_t *a = x, *b = y;
    return a->day != b->day ? (a->day < b->day ? -1 : 1) : strcmp(a->e->title, b->e->title);
}

static void bday_cb(lv_event_t *e)
{
    const agd_ref_t *r = lv_event_get_user_data(e);
    agd_cal_t *c;
    agd_ev_t *v;
    if (agd_ref_find(r, &c, &v)) agd_bday_edit(c, v);
}

static void files_cb(lv_event_t *e) { (void)e; agd_files_open(); }

void agd_view_bdays(lv_obj_t *body)
{
    int32_t w = lv_obj_get_style_width(body, 0), h = lv_obj_get_style_height(body, 0), today = agd_today();
    lv_obj_t *col = agu_col(body, w, h);
    int32_t pad = AU.land ? w / 10 : AOS_UI_PAD, rw = w - 2 * pad;
    lv_obj_set_style_pad_hor(col, pad, 0);
    int total = 0, n = 0;
    for (int i = 0; i < AG.n; i++) total += AG.c[i]->n;
    bday_t *l = agd_alloc(sizeof *l * (size_t)(total + 1));
    for (int i = 0; l && i < AG.n; i++)
        for (int k = 0; k < AG.c[i]->n; k++) {
            agd_ev_t *e = AG.c[i]->ev[k];
            bday_t b = { AG.c[i], e, 0, 0 };
            if (e->flags & AGD_FL_BDAY && agd_bday_next(e, today, &b.day, &b.age)) l[n++] = b;
        }
    if (l) qsort(l, (size_t)n, sizeof *l, cmp_bday);
    int month = -1;
    for (int i = 0; l && i < n && i < 300; i++) {
        int m;
        char t[160], d[80], s[200];
        agd_civil(l[i].day, NULL, &m, NULL);
        if (m != month) {
            agd_copy(t, sizeof t, agd_month(month = m));
            agd_ui_capital(t);
            agu_head(col, t);
        }
        agd_ref_t *r = agd_alloc(sizeof *r);
        if (!r) break;
        agd_ref_of(r, l[i].c, l[i].e, l[i].e->start.wall);
        lv_obj_t *row = agu_box(col, rw, 96);
        lv_obj_set_style_radius(row, 18, 0);
        lv_obj_set_style_bg_color(row, l[i].day == today ? lv_color_mix(lv_color_hex(l[i].c->color), lv_color_black(), LV_OPA_50) : AOS_C_CARD, 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(row, AOS_C_CARD2, LV_STATE_PRESSED);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(row, bday_cb, LV_EVENT_CLICKED, r);
        lv_obj_add_event_cb(row, free_cb, LV_EVENT_DELETE, r);
        agd_ui_day(d, sizeof d, l[i].day, today);
        agd_ui_capital(d);
        if (l[i].age > 0) snprintf(s, sizeof s, _("%s: cumple %d"), d, l[i].age);
        else agd_copy(s, sizeof s, d);
        lv_obj_align(agu_text(row, l[i].e->title, aos_font_body, AOS_C_TEXT, rw - 210), LV_ALIGN_LEFT_MID, 24, -17);
        lv_obj_align(agu_text(row, s, aos_font_caption, l[i].day == today ? AOS_C_TEXT : AOS_C_DIM, rw - 210), LV_ALIGN_LEFT_MID, 24, 21);
        int32_t in = l[i].day - today;
        if (in == 0) agd_copy(t, sizeof t, _("¡Hoy!"));
        else if (in == 1) agd_copy(t, sizeof t, _("Mañana"));
        else snprintf(t, sizeof t, _("en %d días"), (int)in);
        lv_obj_align(agu_label(row, t, aos_font_small, in < 8 ? AOS_C_ORANGE : AOS_C_DIM), LV_ALIGN_RIGHT_MID, -24, 0);
    }
    agd_free(l);
    if (!n) agu_wrap(col, _("Agregá los cumpleaños de a uno, o traelos de un archivo de contactos (.vcf) exportado del teléfono."), aos_font_body, AOS_C_DIM);
    agu_btn(agu_chips(col), AOS_SYM_DOWNLOAD, _("Traer de un archivo"), AOS_C_CARD, files_cb, NULL);
    lv_obj_update_layout(col);
    lv_obj_scroll_to_y(col, AU.scroll[AGT_BDAYS], LV_ANIM_OFF);
    lv_obj_add_event_cb(col, scrolled_cb, LV_EVENT_SCROLL, NULL);
}
