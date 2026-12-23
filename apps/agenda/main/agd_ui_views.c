/*
 * P4OS - Agenda: today, the week, the month and searching (agd_ui.h).
 *
 * The month and the week's hours are drawn, not built of objects: forty-two
 * cells with their titles would be two hundred of them each time a finger
 * passes the page.
 */
#include "agd_ui.h"

#include "aos_hal.h"

#include <stdio.h>
#include <stdlib.h>

#define AHEAD_DAYS 45                   /* what "today" shows of what comes */
#define ROWS_MAX   120
#define DAY_ROWS   40

/* ---- what happens between two days ------------------------------------------------------------------- */

static bool all_shown;                  /* a search looks in the hidden ones too */

void agd_occs_between(agd_occs_t *o, int32_t a, int32_t b)
{
    int64_t t0 = agd_local_utc(agd_wall(a, 0)), t1 = agd_local_utc(agd_wall(b + 1, 0));
    for (int i = 0; i < AG.n; i++) if (AG.c[i]->visible || all_shown) agd_occ_cal(o, AG.c[i], i, t0, t1);
    agd_occ_sort(o);
}

static uint32_t color_of(const agd_occ_t *o) { return o->ev->color ? o->ev->color : AG.c[o->cal]->color; }

/* A colour dark enough to write in white on, and to tell from the others */
static lv_color_t shade(uint32_t rgb) { return lv_color_mix(lv_color_hex(rgb), lv_color_black(), LV_OPA_60); }

static const char *title_of(const agd_ev_t *e) { return e->title[0] ? e->title : _("Sin título"); }

const char *agd_view_title(int tab, char *out, size_t n)
{
    switch (tab) {
    case AGT_WEEK: {
        int32_t a = AU.day - (agd_wday(AU.day) - AG.wkst + 7) % 7;
        int m0, m1;
        char x[40], y[48];
        agd_civil(a, NULL, &m0, NULL);
        agd_civil(a + 6, NULL, &m1, NULL);
        agd_ui_fmt(x, sizeof x, m0 == m1 ? "{d}" : _("{d} de {s}"), a);
        agd_ui_fmt(y, sizeof y, _("{d} de {s}"), a + 6);
        snprintf(out, n, "%s - %s", x, y);
        break;
    }
    case AGT_MONTH:
        agd_ui_fmt(out, n, _("{m} de {y}"), AU.day);
        agd_ui_capital(out);
        break;
    case AGT_TASKS: agd_copy(out, n, _("Tareas")); break;
    case AGT_BDAYS: agd_copy(out, n, _("Cumpleaños")); break;
    default:
        agd_ui_fmt(out, n, AU.land ? _("{D} {d} de {m}") : _("{S} {d} de {m}"), agd_today());
        agd_ui_capital(out);
    }
    return out;
}

void agd_view_step(int dir)
{
    if (AU.tab == AGT_WEEK) {
        AU.day += dir * 7;
        return;
    }
    int y, m, d;
    agd_civil(AU.day, &y, &m, &d);
    m += dir;
    if (m < 1) m = 12, y--;
    if (m > 12) m = 1, y++;
    /* this month opens on today, the others on the first */
    int ty, tm;
    agd_civil(agd_today(), &ty, &tm, NULL);
    AU.day = ty == y && tm == m ? agd_today() : agd_days(y, m, 1);
}

/* ---- a row of a list ------------------------------------------------------------------------------------- */

typedef struct { agd_ref_t r; } row_t;

static void row_free_cb(lv_event_t *e) { agd_free(lv_event_get_user_data(e)); }

static void row_cb(lv_event_t *e)
{
    row_t *r = lv_event_get_user_data(e);
    agd_cal_t *c;
    agd_ev_t *v;
    if (agd_ref_find(&r->r, &c, &v)) agd_detail_open(c, v, r->r.wall);
}

/* What a touch opens is kept as a name, not as a pointer: a subscription
 * may bring new events while the list is on the screen. */
static void row_ref(lv_obj_t *row, const agd_occ_t *o)
{
    row_t *r = agd_alloc(sizeof *r);
    if (!r) return;
    agd_ref_of(&r->r, AG.c[o->cal], o->ev, o->wall);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(row, row_cb, LV_EVENT_CLICKED, r);
    lv_obj_add_event_cb(row, row_free_cb, LV_EVENT_DELETE, r);
}

void agu_occ_row(lv_obj_t *parent, const agd_occ_t *o, int32_t day, int32_t w)
{
    const agd_ev_t *e = o->ev;
    bool past = o->t1 <= agd_now();
    char a[24] = "", b[24] = "", t[200], sub[200] = "";
    lv_obj_t *row = agu_box(parent, w, e->place[0] ? 96 : 80);
    lv_obj_set_style_radius(row, 18, 0);
    lv_obj_set_style_bg_color(row, AOS_C_CARD, 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(row, AOS_C_CARD2, LV_STATE_PRESSED);
    if (past) lv_obj_set_style_opa(row, LV_OPA_60, 0);
    row_ref(row, o);
    lv_obj_t *bar = agu_box(row, 8, (e->place[0] ? 96 : 80) - 24);
    lv_obj_set_style_radius(bar, 4, 0);
    lv_obj_set_style_bg_color(bar, lv_color_hex(color_of(o)), 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_align(bar, LV_ALIGN_LEFT_MID, 14, 0);
    if (o->allday) agd_copy(a, sizeof a, _("todo el"));
    else if (o->day0 < day) agd_copy(a, sizeof a, _("sigue"));
    else agd_ui_hour(a, sizeof a, agd_local(o->t0));
    if (o->allday) agd_copy(b, sizeof b, _("día"));
    else if (o->day1 > day) agd_copy(b, sizeof b, o->day0 < day ? "" : _("sigue"));
    else if (o->t1 > o->t0) agd_ui_hour(b, sizeof b, agd_local(o->t1));
    lv_obj_align(agu_text(row, a, aos_font_small, AOS_C_TEXT, 92), LV_ALIGN_LEFT_MID, 36, b[0] ? -15 : 0);
    if (b[0]) lv_obj_align(agu_text(row, b, aos_font_caption, AOS_C_DIM, 92), LV_ALIGN_LEFT_MID, 36, 16);
    if (o->age > 0) snprintf(t, sizeof t, _("%.120s (%d años)"), title_of(e), o->age);
    else agd_copy(t, sizeof t, title_of(e));
    int32_t tw = w - 140 - 20 - (e->rule && !(e->flags & AGD_FL_BDAY) ? 34 : 0);
    if (e->place[0]) agd_copy(sub, sizeof sub, e->place);
    lv_obj_align(agu_text(row, t, aos_font_body, AOS_C_TEXT, tw), LV_ALIGN_LEFT_MID, 136, sub[0] ? -16 : 0);
    if (sub[0]) lv_obj_align(agu_text(row, sub, aos_font_caption, AOS_C_DIM, w - 160), LV_ALIGN_LEFT_MID, 136, 22);
    if (e->flags & AGD_FL_BDAY) lv_obj_align(agu_label(row, AOS_SYM_STAR, &aos_sym_28, lv_color_hex(color_of(o))), LV_ALIGN_RIGHT_MID, -14, 0);
    else if (e->rule || e->rid.kind != AGD_T_NONE) lv_obj_align(agu_label(row, AOS_SYM_UPDATE, &aos_sym_28, AOS_C_DIM), LV_ALIGN_RIGHT_MID, -14, 0);
}

static void scrolled_cb(lv_event_t *e)
{
    AU.scroll[AU.tab] = lv_obj_get_scroll_y(lv_event_get_target(e));
}

/* A column that comes back where it was */
static void keep_scroll(lv_obj_t *col)
{
    lv_obj_update_layout(col);
    lv_obj_scroll_to_y(col, AU.scroll[AU.tab], LV_ANIM_OFF);
    lv_obj_add_event_cb(col, scrolled_cb, LV_EVENT_SCROLL, NULL);
}

/* ---- today -------------------------------------------------------------------------------------------------- */

static void new_today_cb(lv_event_t *e) { (void)e; agd_event_new(agd_today(), -2); }

static void day_head(lv_obj_t *col, int32_t day, int32_t today)
{
    char t[80], x[100];
    agd_ui_day(t, sizeof t, day, today);
    if (day == today + 1) {
        agd_ui_fmt(x, sizeof x, _("{D} {d}"), day);
        size_t l = strlen(t);
        snprintf(t + l, sizeof t - l, ", %.60s", x);
    }
    agd_ui_capital(t);
    agu_head(col, t);
}

static int tasks_due(lv_obj_t *col, int32_t today, int32_t w)
{
    int n = 0;
    for (int i = 0; i < AG.n; i++) {
        agd_cal_t *c = AG.c[i];
        if (!c->visible) continue;
        for (int k = 0; k < c->n && n < 40; k++) {
            agd_ev_t *e = c->ev[k];
            if (e->type != AGD_TODO || e->flags & (AGD_FL_DONE | AGD_FL_CANCELLED)) continue;
            int64_t due = agd_todo_due(e, NULL);
            if (due == AGD_FOREVER || agd_day_of(agd_local(due)) > today) continue;
            if (!n++) agu_head(col, _("Tareas para hoy"));
            agu_task_row(col, c, e, w);
        }
    }
    return n;
}

static void missed_cb(lv_event_t *e)
{
    (void)e;
    agu_go(AGS_REMIND);
}

void agd_view_today(lv_obj_t *body)
{
    int32_t w = lv_obj_get_style_width(body, 0), h = lv_obj_get_style_height(body, 0), today = agd_today();
    /* lying down there is room for both: today, and what comes */
    int32_t lw = AU.land ? w / 2 : w;
    lv_obj_t *left = agu_col(body, lw, h), *right = left;
    if (AU.land) {
        right = agu_col(body, w - lw, h);
        lv_obj_set_pos(right, lw, 0);
        lv_obj_set_style_pad_left(right, 0, 0);
    }
    int32_t rw = lw - 2 * AOS_UI_PAD, rw2 = AU.land ? w - lw - AOS_UI_PAD : rw;
    if (AG.nocard) agu_wrap(left, _("No hay tarjeta: lo que agregues se pierde al cerrar."), aos_font_small, AOS_C_ORANGE);
    if (AG.save_err) agu_wrap(left, _("No se pudo escribir en la tarjeta. Se vuelve a probar en unos segundos."), aos_font_small, AOS_C_ORANGE);
    agd_mute_card(left, false);
    /* here too: a notice touched with the app already in front says nothing to it */
    if (agd_remind_missed_new()) {
        char t[12];
        snprintf(t, sizeof t, "%d", agd_remind_missed_new());
        agu_row(agu_card(left), _("Recordatorios perdidos"), t, missed_cb, NULL);
    }

    agd_occs_t o = { .max = 600 };
    agd_occs_between(&o, today, today + AHEAD_DAYS);
    int rows = 0;
    for (int i = 0; i < o.n; i++)
        if (o.o[i].day0 <= today) {
            agu_occ_row(left, &o.o[i], today, rw);
            rows++;
        }
    int tasks = tasks_due(left, today, rw);
    if (!rows) {
        lv_obj_t *c = agu_card(left);
        agu_wrap(c, tasks ? _("No hay eventos para hoy.") : _("No hay nada para hoy."), aos_font_body, AOS_C_DIM);
        agu_btn(c, AOS_SYM_PLUS, _("Nuevo evento"), AOS_C_CARD2, new_today_cb, NULL);
        lv_obj_move_to_index(c, (int32_t)lv_obj_get_child_count(left) - 1 - (tasks ? tasks + 1 : 0));
    }
    int32_t last = today;
    int later = 0;
    for (int i = 0; i < o.n && rows < ROWS_MAX; i++) {
        const agd_occ_t *x = &o.o[i];
        if (x->day0 <= today) continue;
        if (x->day0 != last) day_head(right, last = x->day0, today);
        agu_occ_row(right, x, x->day0, rw2);
        rows++;
        later++;
    }
    if (!later) agu_wrap(right, _("Nada más en los próximos días."), aos_font_small, AOS_C_DIM);
    agd_occ_free(&o);
    keep_scroll(left);
}

/* ---- the week ------------------------------------------------------------------------------------------------- */

#define GUT 64                          /* the hours' column */

static struct {
    int32_t a;                          /* its first day */
    int32_t w, cw, hh;                  /* the grid's width, a day's, an hour's height */
    int32_t today;
} WK;

static void label_at(lv_layer_t *ly, const char *t, const lv_font_t *f, lv_color_t c, int32_t x, int32_t y, int32_t w, int32_t h, lv_text_align_t al)
{
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.font = f;
    d.color = c;
    d.text = t;
    d.text_local = 1;
    d.align = al;
    lv_area_t a = { x, y, x + w - 1, y + h - 1 };
    lv_draw_label(ly, &d, &a);
}

static void fill(lv_layer_t *ly, lv_color_t c, lv_opa_t opa, int32_t rad, int32_t x, int32_t y, int32_t w, int32_t h)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = c;
    d.bg_opa = opa;
    d.radius = rad;
    lv_area_t a = { x, y, x + w - 1, y + h - 1 };
    lv_draw_rect(ly, &d, &a);
}

static void grid_draw_cb(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    lv_layer_t *ly = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    if (WK.today >= WK.a && WK.today < WK.a + 7)
        fill(ly, lv_color_hex(0x16161A), LV_OPA_COVER, 0, a.x1 + GUT + (WK.today - WK.a) * WK.cw, a.y1, WK.cw, 24 * WK.hh);
    char t[8];
    for (int h = 0; h < 24; h++) {
        fill(ly, lv_color_hex(0x2C2C2E), LV_OPA_COVER, 0, a.x1 + GUT, a.y1 + h * WK.hh, WK.w - GUT, 1);
        if (!h) continue;
        snprintf(t, sizeof t, "%02d", h);
        label_at(ly, t, aos_font_caption, AOS_C_DIM, a.x1, a.y1 + h * WK.hh - 13, GUT - 12, 26, LV_TEXT_ALIGN_RIGHT);
    }
    for (int d = 0; d <= 7; d++) fill(ly, lv_color_hex(0x232326), LV_OPA_COVER, 0, a.x1 + GUT + d * WK.cw, a.y1, 1, 24 * WK.hh);
}

/* The red line of now, over the events */
static void now_draw_cb(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    if (WK.today < WK.a || WK.today >= WK.a + 7) return;
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    int32_t y = a.y1 + agd_sec_of(agd_local(agd_now())) / 60 * WK.hh / 60, x = a.x1 + GUT + (WK.today - WK.a) * WK.cw;
    fill(lv_event_get_layer(e), AOS_C_RED, LV_OPA_COVER, 0, x, y - 1, WK.cw, 3);
    fill(lv_event_get_layer(e), AOS_C_RED, LV_OPA_COVER, 6, x - 5, y - 5, 11, 11);
}

static lv_point_t s_down;

static void down_cb(lv_event_t *e)
{
    (void)e;
    lv_indev_get_point(lv_indev_active(), &s_down);
}

/* Where a day or an hour was touched. A finger that went for a walk before
 * leaving (a swipe too slow to be one) did not touch any. */
static bool touched(lv_event_t *e, lv_area_t *a, lv_point_t *p)
{
    lv_obj_get_coords(lv_event_get_target(e), a);
    lv_indev_get_point(lv_indev_active(), p);
    return LV_ABS(p->x - s_down.x) < 36 && LV_ABS(p->y - s_down.y) < 36;
}

static void grid_cb(lv_event_t *e)
{
    lv_area_t a;
    lv_point_t p;
    if (!touched(e, &a, &p)) return;
    int32_t x = p.x - a.x1 - GUT, y = p.y - a.y1;
    if (x < 0 || y < 0 || x >= WK.cw * 7 || y >= 24 * WK.hh) return;
    AU.day = WK.a + x / WK.cw;
    agd_event_new(AU.day, y * 2 / WK.hh * 30);              /* the half hour touched */
}

static void allday_cb(lv_event_t *e)
{
    lv_area_t a;
    lv_point_t p;
    if (!touched(e, &a, &p)) return;
    int32_t x = p.x - a.x1 - GUT;
    if (x < 0 || x >= WK.cw * 7) return;
    AU.day = WK.a + x / WK.cw;
    agd_event_new(AU.day, -1);
}

static void week_scroll_cb(lv_event_t *e) { AU.week_y = lv_obj_get_scroll_y(lv_event_get_target(e)); }

static void daylist_cb(lv_event_t *e)
{
    AU.day = (int32_t)(intptr_t)lv_event_get_user_data(e);
    agu_home(AGT_MONTH);
}

static lv_obj_t *block(lv_obj_t *parent, const agd_occ_t *o, int32_t x, int32_t y, int32_t w, int32_t h)
{
    lv_obj_t *b = agu_box(parent, w, h);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_style_radius(b, 8, 0);
    lv_obj_set_style_bg_color(b, shade(color_of(o)), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(color_of(o)), LV_STATE_PRESSED);
    if (o->t1 <= agd_now()) lv_obj_set_style_opa(b, LV_OPA_70, 0);
    lv_obj_set_style_border_color(b, AOS_C_BG, 0);
    lv_obj_set_style_border_width(b, 1, 0);
    char s[120];
    aos_text_safe(s, sizeof s, title_of(o->ev));
    const lv_font_t *f = AU.land ? aos_font_caption : aos_font_tiny;
    lv_obj_t *l = agu_label(b, s, f, AOS_C_TEXT);
    lv_label_set_long_mode(l, h > 2 * lv_font_get_line_height(f) ? LV_LABEL_LONG_MODE_WRAP : LV_LABEL_LONG_MODE_CLIP);
    int32_t lh = lv_font_get_line_height(f), lines = (h - 6) / lh;
    lv_obj_set_size(l, w - 10, (lines < 1 ? 1 : lines) * lh);
    lv_obj_set_pos(l, 5, h < lh + 6 ? (h - lh) / 2 : 3);
    row_ref(b, o);
    return b;
}

void agd_view_week(lv_obj_t *body)
{
    int32_t w = lv_obj_get_style_width(body, 0), h = lv_obj_get_style_height(body, 0);
    WK.today = agd_today();
    WK.a = AU.day - (agd_wday(AU.day) - AG.wkst + 7) % 7;
    WK.w = w;
    WK.cw = (w - GUT) / 7;
    WK.hh = AU.land ? 72 : 80;
    char t[24];
    /* the days, each opens its month's list */
    for (int d = 0; d < 7; d++) {
        lv_obj_t *c = agu_box(body, WK.cw, 76);
        lv_obj_set_pos(c, GUT + d * WK.cw, 0);
        lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(c, daylist_cb, LV_EVENT_CLICKED, (void *)(intptr_t)(WK.a + d));
        bool is = WK.a + d == WK.today;
        int dd;
        agd_civil(WK.a + d, NULL, NULL, &dd);
        lv_obj_align(agu_label(c, agd_wd_short((AG.wkst + d) % 7), aos_font_caption, is ? AOS_C_RED : AOS_C_DIM), LV_ALIGN_TOP_MID, 0, 2);
        snprintf(t, sizeof t, "%d", dd);
        lv_obj_align(agu_label(c, t, aos_font_body, is ? AOS_C_RED : AOS_C_TEXT), LV_ALIGN_TOP_MID, 0, 32);
    }
    agd_occs_t o = { .max = 600 };
    agd_occs_between(&o, WK.a, WK.a + 6);

    /* whole days, and what lasts a day or more: bars on top */
    int32_t busy[6][7] = { { 0 } }, bh = 32;
    int lanes = 1, more = 0;
    lv_obj_t *top = agu_box(body, w, bh + 8);
    lv_obj_set_pos(top, 0, 76);
    lv_obj_add_flag(top, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(top, allday_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(top, down_cb, LV_EVENT_PRESSED, NULL);
    for (int i = 0; i < o.n; i++) {
        const agd_occ_t *x = &o.o[i];
        if (!x->allday && x->t1 - x->t0 < AGD_DAY) continue;
        int a = x->day0 < WK.a ? 0 : x->day0 - WK.a, b = x->day1 > WK.a + 6 ? 6 : x->day1 - WK.a, l = 0;
        for (; l < 6; l++) {
            bool hit = false;
            for (int d = a; d <= b; d++) hit |= busy[l][d];
            if (!hit) break;
        }
        if (l == 6) {
            more++;
            continue;
        }
        for (int d = a; d <= b; d++) busy[l][d] = 1;
        if (l + 1 > lanes) lanes = l + 1;
        block(top, x, GUT + a * WK.cw + 2, l * (bh + 4) + 4, (b - a + 1) * WK.cw - 4, bh);
    }
    int32_t th = lanes * (bh + 4) + 8;
    lv_obj_set_height(top, th);
    if (more) {
        snprintf(t, sizeof t, "+%d", more);
        lv_obj_align(agu_label(top, t, aos_font_caption, AOS_C_DIM), LV_ALIGN_BOTTOM_LEFT, 12, -6);
    }

    lv_obj_t *sc = agu_box(body, w, h - 76 - th);
    lv_obj_set_pos(sc, 0, 76 + th);
    lv_obj_add_flag(sc, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(sc, LV_DIR_VER);
    lv_obj_t *g = agu_box(sc, w, 24 * WK.hh + 20);
    lv_obj_add_flag(g, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(g, grid_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(g, now_draw_cb, LV_EVENT_DRAW_POST, NULL);
    lv_obj_add_event_cb(g, grid_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(g, down_cb, LV_EVENT_PRESSED, NULL);
    agd_span_t *s = agd_alloc(sizeof *s * (size_t)(o.n + 1));
    int *ix = agd_alloc(sizeof *ix * (size_t)(o.n + 1));
    int first = 24 * 60;
    for (int d = 0; s && ix && d < 7; d++) {
        int n = 0;
        for (int i = 0; i < o.n; i++) {
            const agd_occ_t *x = &o.o[i];
            if (x->allday || x->t1 - x->t0 >= AGD_DAY || x->day0 > WK.a + d || x->day1 < WK.a + d) continue;
            int64_t w0 = agd_local(x->t0), w1 = agd_local(x->t1), m = agd_wall(WK.a + d, 0);
            int a = w0 < m ? 0 : (int)((w0 - m) / 60), b = w1 > m + AGD_DAY ? 1440 : (int)((w1 - m) / 60);
            if (b < a + 24) b = a + 24;                 /* what has no length still has to be seen */
            if (b > 1440) b = 1440, a = a > 1416 ? 1416 : a;
            if (a < first) first = a;
            s[n] = (agd_span_t){ .a = a, .b = b };
            ix[n++] = i;
        }
        agd_spans(s, n);
        for (int k = 0; k < n; k++) {
            int32_t cw = (WK.cw - 3) / s[k].cols, y = s[k].a * WK.hh / 60;
            block(g, &o.o[ix[k]], GUT + d * WK.cw + 2 + s[k].col * cw, y + 1, cw, s[k].b * WK.hh / 60 - y - 1);
        }
    }
    agd_free(s);
    agd_free(ix);
    agd_occ_free(&o);
    lv_obj_update_layout(sc);
    if (AU.week_y < 0) {
        /* the morning, or an hour before the first thing of the week */
        int m = first < 7 * 60 ? first - 30 : 7 * 60;
        if (WK.today >= WK.a && WK.today < WK.a + 7) {
            int now = agd_sec_of(agd_local(agd_now())) / 60;
            if (now > 15 * 60) m = now - 5 * 60;
        }
        AU.week_y = m > 0 ? m * WK.hh / 60 : 0;
    }
    lv_obj_scroll_to_y(sc, AU.week_y, LV_ANIM_OFF);
    lv_obj_add_event_cb(sc, week_scroll_cb, LV_EVENT_SCROLL, NULL);
}

/* ---- the month -------------------------------------------------------------------------------------------------- */

#define LINES 4

static struct {
    int32_t a, w, cw, ch, today;
    int     rows, month, lines;
    char    t[42][LINES][28];
    uint32_t c[42][LINES];
    uint8_t n[42];
    uint8_t more[42];
} MO;

static void month_draw_cb(lv_event_t *e)
{
    lv_layer_t *ly = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e), &a);
    int32_t lh = lv_font_get_line_height(aos_font_tiny) + 4;
    char t[16];
    for (int i = 0; i < 7; i++)
        label_at(ly, agd_wd_short((AG.wkst + i) % 7), aos_font_caption, AOS_C_DIM, a.x1 + i * MO.cw, a.y1 + 2, MO.cw, 28, LV_TEXT_ALIGN_CENTER);
    for (int i = 0; i < MO.rows * 7; i++) {
        int32_t d = MO.a + i, x = a.x1 + i % 7 * MO.cw, y = a.y1 + 32 + i / 7 * MO.ch;
        int m, dd;
        agd_civil(d, NULL, &m, &dd);
        bool in = m == MO.month;
        if (d == AU.day) fill(ly, AOS_C_CARD2, LV_OPA_COVER, 14, x + 1, y + 1, MO.cw - 2, MO.ch - 2);
        fill(ly, lv_color_hex(0x232326), LV_OPA_COVER, 0, x, y, MO.cw, 1);
        if (d == MO.today) fill(ly, AOS_C_RED, LV_OPA_COVER, 18, x + MO.cw / 2 - 20, y + 4, 40, 36);
        snprintf(t, sizeof t, "%d", dd);
        label_at(ly, t, aos_font_small, d == MO.today ? AOS_C_TEXT : in ? AOS_C_TEXT : lv_color_hex(0x55555A), x, y + 6, MO.cw, 32, LV_TEXT_ALIGN_CENTER);
        for (int k = 0; k < MO.n[i]; k++) {
            int32_t yy = y + 42 + k * (lh + 2);
            fill(ly, shade(MO.c[i][k]), in ? LV_OPA_COVER : LV_OPA_50, 5, x + 3, yy, MO.cw - 6, lh);
            label_at(ly, MO.t[i][k], aos_font_tiny, AOS_C_TEXT, x + 7, yy + 2, MO.cw - 12, lh - 2, LV_TEXT_ALIGN_LEFT);
        }
        if (MO.more[i]) {
            snprintf(t, sizeof t, "+%d", MO.more[i]);
            label_at(ly, t, aos_font_tiny, AOS_C_DIM, x + MO.cw - 40, y + 10, 34, 22, LV_TEXT_ALIGN_RIGHT);
        }
    }
}

/* A day touched is shown; touched again, something new on it */
static void month_cb(lv_event_t *e)
{
    lv_area_t a;
    lv_point_t p;
    if (!touched(e, &a, &p)) return;
    int32_t x = (p.x - a.x1) / MO.cw, y = (p.y - a.y1 - 32) / MO.ch;
    if (p.y < a.y1 + 32 || x < 0 || x > 6 || y < 0 || y >= MO.rows) return;
    int32_t d = MO.a + y * 7 + x;
    if (d == AU.day) {
        agd_event_new(d, -2);
        return;
    }
    AU.day = d;
    AU.scroll[AGT_MONTH] = 0;
    agu_rebuild();
}

static void new_day_cb(lv_event_t *e) { (void)e; agd_event_new(AU.day, -2); }

/* Cut by width, at a letter: the drawing has no dots of its own */
static void fit(char *s, int32_t w)
{
    lv_point_t sz;
    size_t n = strlen(s);
    while (n) {
        lv_text_get_size(&sz, s, aos_font_tiny, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (sz.x <= w) return;
        do n--;
        while (n && ((unsigned char)s[n] & 0xC0) == 0x80);
        s[n] = 0;
    }
}

void agd_view_month(lv_obj_t *body)
{
    int32_t w = lv_obj_get_style_width(body, 0), h = lv_obj_get_style_height(body, 0);
    int y, m;
    agd_civil(AU.day, &y, &m, NULL);
    int32_t first = agd_days(y, m, 1);
    memset(&MO, 0, sizeof MO);
    MO.month = m;
    MO.today = agd_today();
    MO.a = first - (agd_wday(first) - AG.wkst + 7) % 7;
    MO.rows = (first - MO.a + agd_dim(y, m) + 6) / 7;
    MO.w = AU.land ? w * 62 / 100 : w - 12;
    MO.cw = MO.w / 7;
    int32_t gh = AU.land ? h - 8 : h * 64 / 100;
    MO.ch = (gh - 32) / MO.rows;
    int32_t lh = lv_font_get_line_height(aos_font_tiny) + 6;
    MO.lines = (MO.ch - 42) / lh;
    if (MO.lines > LINES) MO.lines = LINES;
    if (MO.lines < 0) MO.lines = 0;

    agd_occs_t o = { .max = 1500 };
    agd_occs_between(&o, MO.a, MO.a + MO.rows * 7 - 1);
    for (int i = 0; i < o.n; i++) {
        const agd_occ_t *x = &o.o[i];
        for (int32_t d = x->day0 < MO.a ? MO.a : x->day0; d <= x->day1 && d < MO.a + MO.rows * 7; d++) {
            int k = d - MO.a;
            if (MO.n[k] >= MO.lines) {
                if (MO.more[k] < 99) MO.more[k]++;
                continue;
            }
            char s[64];
            aos_text_safe(s, sizeof s, title_of(x->ev));
            agd_copy(MO.t[k][MO.n[k]], sizeof MO.t[0][0], s);
            for (char *q = MO.t[k][MO.n[k]]; *q; q++) if (*q == '\n') *q = ' ';
            fit(MO.t[k][MO.n[k]], MO.cw - 12);
            MO.c[k][MO.n[k]++] = color_of(x);
        }
    }
    lv_obj_t *g = agu_box(body, MO.cw * 7, 32 + MO.ch * MO.rows);
    lv_obj_set_pos(g, 6, 0);
    lv_obj_add_flag(g, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(g, month_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(g, month_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(g, down_cb, LV_EVENT_PRESSED, NULL);

    /* the day chosen */
    int32_t lx = AU.land ? MO.w + 12 : 0, ly = AU.land ? 0 : 32 + MO.ch * MO.rows + 4;
    lv_obj_t *col = agu_col(body, w - lx, h - ly);
    lv_obj_set_pos(col, lx, ly);
    if (AU.land) lv_obj_set_style_pad_hor(col, 12, 0);
    int32_t rw = w - lx - (AU.land ? 24 : 2 * AOS_UI_PAD);
    char t[96];
    lv_obj_t *hd = agu_box(col, rw, 64);
    agd_ui_day(t, sizeof t, AU.day, MO.today);
    agd_ui_capital(t);
    lv_obj_align(agu_text(hd, t, aos_font_small, AOS_C_DIM, rw - 90), LV_ALIGN_LEFT_MID, 8, 0);
    lv_obj_align(agu_icon(hd, AOS_SYM_PLUS, new_day_cb, NULL), LV_ALIGN_RIGHT_MID, 0, 0);
    int n = 0;
    for (int i = 0; i < o.n; i++)
        if (o.o[i].day0 <= AU.day && o.o[i].day1 >= AU.day && n++ < DAY_ROWS) agu_occ_row(col, &o.o[i], AU.day, rw);
    if (n > DAY_ROWS) {
        snprintf(t, sizeof t, _("y %d más"), n - DAY_ROWS);
        agu_wrap(col, t, aos_font_small, AOS_C_DIM);
    }
    if (!n) agu_wrap(col, _("Nada. Tocá el día otra vez para agregar algo."), aos_font_small, AOS_C_DIM);
    agd_occ_free(&o);
    keep_scroll(col);
}

/* ---- searching ---------------------------------------------------------------------------------------------------- */

static lv_obj_t *s_found;
static int32_t   s_found_w;

static bool has(const agd_ev_t *e, const char *q)
{
    return agd_ihas(e->title, q) || agd_ihas(e->place, q) || agd_ihas(e->notes, q);
}

static void find(void)
{
    lv_obj_clean(s_found);
    if (strlen(AU.query) < 2) return;
    int32_t today = agd_today(), last = INT32_MIN;
    int rows = 0;
    /* what comes in two years, then what was in one */
    agd_occs_t o = { .max = 3000 };
    all_shown = true;
    for (int i = 0; i < AG.n; i++)
        for (int k = 0; k < AG.c[i]->n; k++) {
            agd_ev_t *e = AG.c[i]->ev[k];
            if (e->type == AGD_EVENT && has(e, AU.query)) agd_occ_ev(&o, e, i, agd_local_utc(agd_wall(today - 366, 0)), agd_local_utc(agd_wall(today + 731, 0)));
            else if (e->type == AGD_TODO && has(e, AU.query) && rows < 30) {
                agu_task_row(s_found, AG.c[i], e, s_found_w);
                rows++;
            }
        }
    all_shown = false;
    agd_occ_sort(&o);
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < o.n && rows < 60; i++) {
            const agd_occ_t *x = &o.o[pass ? o.n - 1 - i : i];
            if ((x->day1 >= today) == (pass == 1)) continue;
            if (x->day0 != last) day_head(s_found, last = x->day0, today);
            agu_occ_row(s_found, x, x->day0, s_found_w);
            rows++;
        }
    if (!rows) agu_wrap(s_found, _("Nada con ese texto."), aos_font_body, AOS_C_DIM);
    agd_occ_free(&o);
}

static void query_cb(lv_event_t *e)
{
    agd_copy(AU.query, sizeof AU.query, lv_textarea_get_text(lv_event_get_target(e)));
    find();
}

void agd_search_build(lv_obj_t *page)
{
    agu_bar(page, _("Atrás"), _("Buscar"));
    lv_obj_t *b = agu_body(page);
    s_found_w = AU.land ? AU.W - 2 * (AU.W / 8) : AU.W - 2 * AOS_UI_PAD;
    lv_obj_t *ta = agu_field(b, NULL, AU.query, _("Título, lugar o notas"), true, 60);
    lv_obj_add_event_cb(ta, query_cb, LV_EVENT_VALUE_CHANGED, NULL);
    s_found = agu_box(b, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(s_found, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_found, 12, 0);
    find();
    agu_kb(page, b);
}
