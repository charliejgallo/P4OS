/*
 * P4OS - GitHub client: the stack of screens and the pieces they are made
 * of (gh_ui.h).
 */
#include "gh_ui.h"
#include "gh_web.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

gh_ui_t GU;
static uint32_t s_seq;

/* ---- pieces ------------------------------------------------------------------------------------- */

lv_obj_t *ghu_box(lv_obj_t *p, int32_t w, int32_t h)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, w, h);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}

lv_obj_t *ghu_row(lv_obj_t *p, int32_t w, int32_t gap)
{
    lv_obj_t *o = ghu_box(p, w, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(o, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(o, gap, 0);
    return o;
}

lv_obj_t *ghu_label(lv_obj_t *p, const char *t, const lv_font_t *f, lv_color_t c)
{
    lv_obj_t *l = aos_label(p, t, f, c);
    aos_make_decorative(l);
    return l;
}

/* What came from outside goes through aos_text_safe(): the letters the
 * font has not got, and what is not text at all */
static lv_obj_t *foreign(lv_obj_t *p, const char *t, const lv_font_t *f, lv_color_t c)
{
    size_t n = strlen(t);
    if (n > 60000) n = 60000;
    char small[400], *b = n < sizeof small / 2 ? small : gh_alloc(n * 2 + 8);
    if (!b) return ghu_label(p, "", f, c);
    aos_text_safe(b, b == small ? sizeof small : n * 2 + 8, t);
    lv_obj_t *l = ghu_label(p, b, f, c);
    if (b != small) gh_free(b);
    return l;
}

lv_obj_t *ghu_wrap(lv_obj_t *p, const char *t, const lv_font_t *f, lv_color_t c)
{
    lv_obj_t *l = ghu_label(p, t, f, c);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(l, lv_pct(100));
    return l;
}

lv_obj_t *ghu_text(lv_obj_t *p, const char *t, const lv_font_t *f, lv_color_t c)
{
    lv_obj_t *l = foreign(p, t, f, c);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(l, lv_pct(100));
    return l;
}

lv_obj_t *ghu_dots(lv_obj_t *p, const char *t, const lv_font_t *f, lv_color_t c, int32_t w)
{
    lv_obj_t *l = foreign(p, t, f, c);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_size(l, w, lv_font_get_line_height(f));
    return l;
}

lv_obj_t *ghu_btn(lv_obj_t *p, const char *glyph, const char *text, lv_color_t bg, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = ghu_box(p, LV_SIZE_CONTENT, 72);
    lv_obj_set_style_radius(b, 36, 0);
    lv_obj_set_style_pad_hor(b, 26, 0);
    lv_obj_set_style_bg_color(b, bg, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_60, LV_STATE_PRESSED);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(b, 12, 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    if (glyph) ghu_label(b, glyph, &aos_sym_28, AOS_C_TEXT);
    if (text) ghu_label(b, text, aos_font_small, AOS_C_TEXT);
    return b;
}

lv_obj_t *ghu_icon(lv_obj_t *p, const char *glyph, lv_color_t c, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = ghu_box(p, 72, 76);
    lv_obj_set_style_radius(b, 36, 0);
    lv_obj_set_style_bg_color(b, AOS_C_CARD2, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    lv_obj_center(ghu_label(b, glyph, &aos_sym_28, c));
    return b;
}

lv_obj_t *ghu_chip(lv_obj_t *p, const char *text, bool on, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *c = ghu_box(p, LV_SIZE_CONTENT, 60);
    lv_obj_set_style_radius(c, 30, 0);
    lv_obj_set_style_pad_hor(c, 22, 0);
    lv_obj_set_style_bg_color(c, on ? AOS_C_ACCENT : AOS_C_CARD2, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_60, LV_STATE_PRESSED);
    lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
    if (cb) lv_obj_add_event_cb(c, cb, LV_EVENT_CLICKED, ud);
    lv_obj_center(foreign(c, text, aos_font_small, AOS_C_TEXT));
    return c;
}

lv_obj_t *ghu_chips(lv_obj_t *p, int32_t w)
{
    lv_obj_t *o = ghu_row(p, w, 10);
    lv_obj_add_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLL_CHAIN_HOR);
    lv_obj_set_scroll_dir(o, LV_DIR_HOR);
    lv_obj_set_scrollbar_mode(o, LV_SCROLLBAR_MODE_OFF);
    return o;
}

lv_obj_t *ghu_card(lv_obj_t *p)
{
    lv_obj_t *c = ghu_box(p, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(c, AOS_C_CARD, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(c, 22, 0);
    lv_obj_set_style_pad_all(c, 18, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(c, 10, 0);
    return c;
}

lv_obj_t *ghu_tag(lv_obj_t *p, const char *name, const char *rgb)
{
    uint32_t c = strlen(rgb) == 6 ? (uint32_t)strtoul(rgb, NULL, 16) : 0x48484C;
    lv_obj_t *o = ghu_box(p, LV_SIZE_CONTENT, 34);
    lv_obj_set_style_radius(o, 17, 0);
    lv_obj_set_style_pad_hor(o, 14, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(c), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    /* dark letters on a light one */
    int lum = (int)((c >> 16) & 255) * 30 + (int)((c >> 8) & 255) * 59 + (int)(c & 255) * 11;
    lv_obj_center(foreign(o, name, aos_font_caption, lum > 14500 ? lv_color_hex(0x101012) : AOS_C_TEXT));
    return o;
}

lv_obj_t *ghu_switch(lv_obj_t *p, const char *text, bool on, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *row = ghu_row(p, lv_pct(100), 16);
    lv_obj_set_style_min_height(row, 72, 0);
    lv_obj_t *l = ghu_label(row, text, aos_font_small, AOS_C_TEXT);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_flex_grow(l, 1);
    lv_obj_t *sw = lv_switch_create(row);
    lv_obj_set_size(sw, 88, 48);
    if (on) lv_obj_add_state(sw, LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(sw, lv_color_hex(0x48484C), 0);
    lv_obj_set_style_bg_color(sw, AOS_C_ACCENT, LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_add_event_cb(sw, cb, LV_EVENT_VALUE_CHANGED, ud);
    return sw;
}

/* ---- the rows the keyboard walks ---- */

#define ROW_FLAG LV_OBJ_FLAG_USER_1

lv_obj_t *ghu_item(gh_scr_t *s, lv_obj_t *p, int i, lv_event_cb_t cb)
{
    lv_obj_t *o = ghu_box(p, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(o, s->chosen == i ? AOS_C_CARD2 : AOS_C_CARD, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(0x3A3A3C), LV_STATE_PRESSED);
    lv_obj_set_style_radius(o, 18, 0);
    lv_obj_set_style_pad_all(o, 16, 0);
    lv_obj_set_style_border_color(o, AOS_C_ACCENT, LV_STATE_USER_1);
    lv_obj_set_style_border_width(o, 3, LV_STATE_USER_1);
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE | ROW_FLAG);
    lv_obj_set_user_data(o, (void *)(intptr_t)i);
    lv_obj_add_event_cb(o, cb, LV_EVENT_CLICKED, s);
    return o;
}

int ghu_item_i(lv_event_t *e)
{
    return (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
}

gh_scr_t *ghu_ev(lv_event_t *e)
{
    return lv_event_get_user_data(e);
}

static lv_obj_t *nth(lv_obj_t *o, int *n)
{
    uint32_t c = lv_obj_get_child_count(o);
    for (uint32_t i = 0; i < c; i++) {
        lv_obj_t *k = lv_obj_get_child(o, (int32_t)i);
        if (lv_obj_has_flag(k, LV_OBJ_FLAG_HIDDEN)) continue;
        if (lv_obj_has_flag(k, ROW_FLAG)) {
            if ((*n)-- == 0) return k;
            continue;
        }
        lv_obj_t *r = nth(k, n);
        if (r) return r;
    }
    return NULL;
}

static lv_obj_t *row_at(gh_scr_t *s, int i)
{
    return s->body && i >= 0 ? nth(s->body, &i) : NULL;
}

static void select_row(gh_scr_t *s, int i)
{
    lv_obj_t *n = row_at(s, i);
    if (!n) return;
    lv_obj_t *old = row_at(s, s->sel);
    if (old) lv_obj_remove_state(old, LV_STATE_USER_1);
    s->sel = i;
    lv_obj_add_state(n, LV_STATE_USER_1);
    lv_obj_scroll_to_view_recursive(n, LV_ANIM_OFF);
}

/* ---- the frame of a screen ---- */

static void back_cb(lv_event_t *e)
{
    (void)e;
    ghu_pop();
}

lv_obj_t *ghu_bar(gh_scr_t *s, const char *title, const char *sub)
{
    lv_obj_t *bar = ghu_row(s->page, s->w, 4);
    lv_obj_set_height(bar, GHU_BAR);
    lv_obj_set_style_pad_hor(bar, 12, 0);
    /* on its side, the way back is on the left one: it moves both */
    if (GU.n > 1 && (s->left || !GU.land || s->op->wide || GU.st[GU.n - 1]->op->wide)) ghu_icon(bar, AOS_SYM_CHEVRON_LEFT, AOS_C_ACCENT, back_cb, NULL);
    else ghu_box(bar, 10, 10);
    lv_obj_t *m = ghu_box(bar, 10, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(m, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_grow(m, 1);
    lv_obj_t *t = ghu_dots(m, title, aos_font_body, AOS_C_TEXT, lv_pct(100));
    (void)t;
    if (sub && *sub) ghu_dots(m, sub, aos_font_caption, AOS_C_DIM, lv_pct(100));
    return ghu_row(bar, LV_SIZE_CONTENT, 0);
}

lv_obj_t *ghu_body(gh_scr_t *s, int32_t y)
{
    lv_obj_t *c = ghu_box(s->page, s->w, s->h - y);
    lv_obj_set_pos(c, 0, y);
    lv_obj_add_flag(c, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(c, LV_DIR_VER);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_hor(c, 18, 0);
    lv_obj_set_style_pad_top(c, 6, 0);
    lv_obj_set_style_pad_bottom(c, 60, 0);
    lv_obj_set_style_pad_row(c, 12, 0);
    lv_obj_set_style_width(c, 5, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_color(c, lv_color_hex(0x5C5C60), LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(c, LV_OPA_70, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(c, 2, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_right(c, 4, LV_PART_SCROLLBAR);
    s->body = c;
    return c;
}

void ghu_scroll_back(gh_scr_t *s)
{
    if (!s->body) return;
    lv_obj_update_layout(s->body);
    if (s->scroll > 0) lv_obj_scroll_to_y(s->body, s->scroll, LV_ANIM_OFF);
    lv_obj_t *o = row_at(s, s->sel);
    if (o) lv_obj_add_state(o, LV_STATE_USER_1);
}

void ghu_wait(gh_scr_t *s, lv_obj_t *p)
{
    (void)s;
    lv_obj_t *r = ghu_row(p, lv_pct(100), 16);
    lv_obj_set_style_pad_ver(r, 40, 0);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *sp = lv_spinner_create(r);
    lv_obj_set_size(sp, 40, 40);
    lv_obj_set_style_arc_width(sp, 5, 0);
    lv_obj_set_style_arc_width(sp, 5, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(sp, AOS_C_CARD2, 0);
    lv_obj_set_style_arc_color(sp, AOS_C_ACCENT, LV_PART_INDICATOR);
    aos_make_decorative(sp);
    ghu_label(r, _("Pidiendo..."), aos_font_small, AOS_C_DIM);
}

static void retry_cb(lv_event_t *e)
{
    ghu_reload(ghu_ev(e));
}

static void conf_cb(lv_event_t *e)
{
    gh_open_settings(ghu_ev(e));
}

void ghu_error(gh_scr_t *s, lv_obj_t *p)
{
    lv_obj_t *c = ghu_card(p);
    lv_obj_t *r = ghu_row(c, lv_pct(100), 14);
    ghu_label(r, s->err == GH_E_LIMIT || s->err == GH_E_SLOW ? AOS_SYM_TIMER_SAND : AOS_SYM_ALERT_OUTLINE, &aos_sym_28, AOS_C_ORANGE);
    lv_obj_t *l = ghu_label(r, ghu_err_text(s->err), aos_font_small, AOS_C_TEXT);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_flex_grow(l, 1);
    char t[400];
    if (s->err == GH_E_LIMIT) {
        char h[16] = "";
        if (GH.rate.reset) ghu_clock(h, sizeof h, GH.rate.reset);
        if (*h) {
            snprintf(t, sizeof t, _("Se renuevan a las %s."), h);
            ghu_wrap(c, t, aos_font_small, AOS_C_TEXT);
        }
        ghu_wrap(c, gh_has_token() ? _("GitHub deja hacer 5000 consultas por hora con un token.")
                                   : _("Sin cuenta, GitHub deja hacer 60 consultas por hora desde cada conexión a internet, compartidas entre "
                                       "todos los que la usan. Lo que ya abriste se puede seguir leyendo. Con un token son 5000."),
                 aos_font_caption, AOS_C_DIM);
    } else if (s->err == GH_E_SLOW && s->retry > 0) {
        snprintf(t, sizeof t, _("GitHub pide esperar %d s."), s->retry);
        ghu_wrap(c, t, aos_font_small, AOS_C_TEXT);
    } else if (s->err == GH_E_NOTFOUND && !gh_has_token()) {
        ghu_wrap(c, _("Si es privado, GitHub contesta lo mismo: para verlo hace falta un token con permiso."), aos_font_caption, AOS_C_DIM);
    }
    if (s->why[0]) {
        snprintf(t, sizeof t, "GitHub: %.200s", s->why);
        if (s->status) ghu_text(c, t, aos_font_caption, AOS_C_DIM);
        else ghu_text(c, s->why, aos_font_caption, AOS_C_DIM);
    }
    lv_obj_t *b = ghu_box(c, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_gap(b, 12, 0);
    ghu_btn(b, AOS_SYM_RESTART, _("Reintentar"), AOS_C_CARD2, retry_cb, s);
    if (s->err == GH_E_AUTH || s->err == GH_E_FORBIDDEN || (!gh_has_token() && (s->err == GH_E_LIMIT || s->err == GH_E_NOTFOUND)))
        ghu_btn(b, AOS_SYM_COG, _("Token"), AOS_C_CARD2, conf_cb, s);
}

void ghu_stale(gh_scr_t *s, lv_obj_t *p)
{
    if (!s->stale) return;
    char a[40], t[260];
    ghu_ago(a, sizeof a, s->at);
    snprintf(t, sizeof t, _("Esto es de %s. %s"), a, ghu_err_text(s->err));
    lv_obj_t *r = ghu_row(p, lv_pct(100), 12);
    ghu_label(r, AOS_SYM_CLOCK_OUTLINE, &aos_sym_28, AOS_C_ORANGE);
    lv_obj_t *l = ghu_label(r, t, aos_font_caption, AOS_C_ORANGE);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_flex_grow(l, 1);
}

void ghu_took(gh_scr_t *s, const gh_job_t *j)
{
    s->err = j->err;
    s->status = j->status;
    s->stale = j->stale;
    s->retry = j->retry_after;
    gh_copy(s->why, sizeof s->why, j->why);
    if (j->at) s->at = j->at;
}

void ghu_state(lv_obj_t *p, const char *st, const char *c)
{
    const char *g = AOS_SYM_CIRCLE_OUTLINE;
    lv_color_t k = AOS_C_DIM;
    if (!strcmp(st, "in_progress")) g = AOS_SYM_CIRCLE_DOUBLE, k = AOS_C_YELLOW;
    else if (strcmp(st, "completed")) g = AOS_SYM_TIMER_SAND, k = AOS_C_YELLOW;
    else if (!strcmp(c, "success")) g = AOS_SYM_CHECK, k = AOS_C_GREEN;
    else if (!strcmp(c, "failure") || !strcmp(c, "timed_out") || !strcmp(c, "startup_failure")) g = AOS_SYM_CLOSE, k = AOS_C_RED;
    else if (!strcmp(c, "action_required")) g = AOS_SYM_ALERT_OUTLINE, k = AOS_C_ORANGE;
    else g = AOS_SYM_MINUS_CIRCLE;
    ghu_label(p, g, &aos_sym_28, k);
}

/* ---- Markdown ---- */

typedef struct {
    uint32_t scr;
    char     repo[GH_REPO_MAX], ref[128], dir[300];
} mdc_t;

static gh_scr_t *by_id(uint32_t id)
{
    for (int i = 0; i < GU.n; i++) if (GU.st[i]->id == id) return GU.st[i];
    return NULL;
}

static void md_link(void *ctx, const char *url)
{
    mdc_t *c = ctx;
    gh_scr_t *s = by_id(c->scr);
    if (s) ghu_link_md(s, url, c->dir);
}

/* Where a picture is. One of the repository's comes from the raw files' host
 * without a token, which costs no request of the hour's; with one, from the
 * API, since the token goes nowhere else. */
static bool md_image(void *ctx, uint32_t view, int i, const char *url, int w, int h, int tries)
{
    mdc_t *c = ctx;
    gh_scr_t *s = by_id(c->scr);
    if (!s || (GH.opts & GH_O_NOIMG) || gh_istarts(url, "data:") || gh_istarts(url, "http://")) return false;
    gh_buf_t u = { 0 };
    char path[400], esc[400];
    gh_link_t l;
    const char *repo = c->repo, *ref = c->ref[0] ? c->ref : "HEAD";
    bool own = false;
    if (gh_istarts(url, "https://")) {
        if (gh_link_parse(url, &l) && l.kind == GH_L_FILE) {
            own = true;
            repo = l.repo;
            ref = l.ref;
            gh_copy(path, sizeof path, l.arg);
        } else {
            gh_buf_str(&u, url);
        }
    } else {
        gh_copy(esc, sizeof esc, url);
        esc[strcspn(esc, "?#")] = '\0';
        if (!repo[0] || !gh_path_join(path, sizeof path, c->dir, esc)) return false;
        own = true;
    }
    if (own) {
        /* already escaped as it was written: not twice */
        bool raw = !strchr(path, '%');
        if (gh_has_token()) gh_buf_printf(&u, "%s/repos/%s/contents/", gh_api_base(), repo);
        else gh_buf_printf(&u, "%s/%s/%s/", gh_raw_base(), repo, ref);
        if (raw) gh_buf_url(&u, path, true);
        else gh_buf_str(&u, path);
        if (gh_has_token() && strcmp(ref, "HEAD")) {
            gh_buf_str(&u, "?ref=");
            gh_buf_url(&u, ref, false);
        }
    }
    size_t n = u.p ? strlen(u.p) : 0;
    bool svg = n > 4 && gh_istarts(u.p + n - 4, ".svg");
    bool ok = u.p && !u.oom && !svg && gh_ask_image(s->id, 900, i, view, u.p, w, h, tries >= 2);
    gh_buf_free(&u);
    return ok;
}

static lv_obj_t *md_code(void *ctx, lv_obj_t *p, const char *t, uint32_t n, const char *lang, int32_t w)
{
    (void)ctx;
    static const struct { const char *l, *f; } M[] = {
        { "c", "a.c" }, { "cpp", "a.cpp" }, { "c++", "a.cpp" }, { "python", "a.py" }, { "py", "a.py" }, { "sh", "a.sh" }, { "bash", "a.sh" },
        { "shell", "a.sh" }, { "console", "a.sh" }, { "zsh", "a.sh" }, { "js", "a.js" }, { "javascript", "a.js" }, { "ts", "a.ts" },
        { "typescript", "a.ts" }, { "json", "a.json" }, { "yaml", "a.yml" }, { "yml", "a.yml" }, { "html", "a.html" }, { "xml", "a.xml" },
        { "rust", "a.rs" }, { "rs", "a.rs" }, { "go", "a.go" }, { "java", "a.java" }, { "css", "a.css" }, { "toml", "a.toml" }, { "ini", "a.ini" },
        { "make", "Makefile" }, { "makefile", "Makefile" }, { "cmake", "CMakeLists.txt" }, { "kotlin", "a.kt" }, { "swift", "a.swift" }, { "sql", "a.sql" },
    };
    if (!strcmp(lang, "diff") || !strcmp(lang, "patch")) {
        gh_lines_t *d = gh_lines_diff(gh_strndup(t, n), n, "");
        return d ? ghv_new(p, d, true, &(ghv_opt_t){ .small = true, .inline_ = true, .w = w }) : NULL;
    }
    const char *f = "a.txt";
    for (size_t i = 0; i < sizeof M / sizeof M[0]; i++) if (gh_istarts(lang, M[i].l) && strlen(lang) == strlen(M[i].l)) f = M[i].f;
    if (n > 200000) n = 200000;
    gh_lines_t *l = gh_lines_code(gh_strndup(t, n), n, f);
    return l ? ghv_new(p, l, true, &(ghv_opt_t){ .small = true, .inline_ = true, .w = w }) : NULL;
}

static void mdc_gone(lv_event_t *e)
{
    gh_free(lv_event_get_user_data(e));
}

void ghu_md(gh_scr_t *s, lv_obj_t *p, const mdr_doc_t *d, int32_t w, const char *dir, bool scroll)
{
    mdc_t *c = gh_alloc(sizeof *c);
    if (!c || !d) {
        gh_free(c);
        return;
    }
    c->scr = s->id;
    gh_copy(c->repo, sizeof c->repo, s->repo);
    gh_copy(c->ref, sizeof c->ref, s->ref);
    gh_copy(c->dir, sizeof c->dir, dir ? dir : "");
    mdv_opt_t o = { .ctx = c, .link = md_link, .image = md_image, .free_px = aos_hal_image_free, .room = gh_room, .code = md_code, .w = w,
                    .scroller = s->body, .scroll = scroll ? s->scroll : 0 };
    lv_obj_t *v = mdv_new(p, d, &o);
    if (v) lv_obj_add_event_cb(v, mdc_gone, LV_EVENT_DELETE, c);
    else gh_free(c);
}

mdr_doc_t *ghu_md_read(const char *t)
{
    return mdr_read(t, strlen(t), true);
}

/* ---- the keyboard on the screen -------------------------------------------------------------------- */

static struct {
    lv_obj_t *page, *body, *kb, *ta;
} KB;

static void kb_down(void)
{
    lv_obj_add_flag(KB.kb, LV_OBJ_FLAG_HIDDEN);
    if (KB.ta) lv_obj_remove_state(KB.ta, LV_STATE_FOCUSED);
    KB.ta = NULL;
    if (KB.body) lv_obj_set_height(KB.body, lv_obj_get_style_height(KB.page, 0) - lv_obj_get_y(KB.body));
}

void ghu_kb_hide(void)
{
    if (!KB.kb) return;
    kb_down();
    lv_keyboard_set_textarea(KB.kb, NULL);
}

bool ghu_kb_on(void)
{
    return KB.kb && !lv_obj_has_flag(KB.kb, LV_OBJ_FLAG_HIDDEN);
}

/* It keeps its text area: LVGL sends READY there next, and that is what
 * the screens listen to */
static void kb_done(lv_event_t *e)
{
    (void)e;
    kb_down();
}

void ghu_kb_attach(lv_obj_t *page, lv_obj_t *body)
{
    KB.page = page;
    KB.body = body;
    KB.kb = lv_keyboard_create(page);
    aos_keyboard_style(KB.kb, aos_font_body);
    lv_obj_add_flag(KB.kb, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_set_size(KB.kb, lv_obj_get_style_width(page, 0), GU.land ? GU.H * 46 / 100 : GU.H * 32 / 100);
    lv_obj_align(KB.kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_add_event_cb(KB.kb, kb_done, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(KB.kb, kb_done, LV_EVENT_CANCEL, NULL);
    lv_obj_add_flag(KB.kb, LV_OBJ_FLAG_HIDDEN);
    KB.ta = NULL;
}

static void ta_cb(lv_event_t *e)
{
    lv_obj_t *ta = lv_event_get_target(e);
    if (!KB.kb || KB.ta == ta) return;
    KB.ta = ta;
    lv_keyboard_set_textarea(KB.kb, ta);
    lv_keyboard_set_mode(KB.kb, LV_KEYBOARD_MODE_TEXT_LOWER);
    lv_obj_remove_flag(KB.kb, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(KB.kb);
    if (KB.body) {
        lv_obj_set_height(KB.body, lv_obj_get_style_height(KB.page, 0) - lv_obj_get_y(KB.body) - lv_obj_get_height(KB.kb));
        lv_obj_update_layout(KB.body);
        lv_obj_scroll_to_view_recursive(ta, LV_ANIM_ON);
    }
}

lv_obj_t *ghu_field(lv_obj_t *p, const char *hint, const char *text, bool one)
{
    lv_obj_t *ta = lv_textarea_create(p);
    lv_obj_set_width(ta, lv_pct(100));
    lv_obj_set_style_text_font(ta, aos_font_small, 0);
    lv_obj_set_style_text_color(ta, AOS_C_TEXT, 0);
    lv_obj_set_style_bg_color(ta, AOS_C_CARD, 0);
    lv_obj_set_style_bg_opa(ta, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(ta, 0, 0);
    lv_obj_set_style_radius(ta, 18, 0);
    lv_obj_set_style_pad_all(ta, 18, 0);
    lv_textarea_set_one_line(ta, one);
    if (hint) lv_textarea_set_placeholder_text(ta, hint);
    if (text) lv_textarea_set_text(ta, text);
    lv_obj_add_event_cb(ta, ta_cb, LV_EVENT_FOCUSED, NULL);
    lv_obj_add_event_cb(ta, ta_cb, LV_EVENT_CLICKED, NULL);
    return ta;
}

/* ---- sheets ------------------------------------------------------------------------------------------ */

static struct {
    lv_obj_t  *ov;
    ghu_pick_t cb;
    void      *ud;
    int        choice;
    bool       pending;
} SH;

static void sheet_fire(void *unused)
{
    (void)unused;
    SH.pending = false;
    lv_obj_t *ov = SH.ov;
    SH.ov = NULL;
    if (ov) lv_obj_delete(ov);
    ghu_pick_t cb = SH.cb;
    SH.cb = NULL;
    if (cb && SH.choice >= 0) cb(SH.choice, SH.ud);
}

static void sheet_finish(int choice)
{
    if (SH.pending) return;
    SH.choice = choice;
    if (SH.ov) lv_obj_add_flag(SH.ov, LV_OBJ_FLAG_HIDDEN);
    SH.pending = true;
    lv_async_call(sheet_fire, NULL);
}

bool ghu_sheet_open(void)
{
    return SH.ov && !SH.pending;
}

void ghu_sheet_close(void)
{
    if (!SH.ov || SH.pending) return;
    SH.cb = NULL;
    sheet_finish(-1);
}

static void sheet_forget(void)
{
    if (SH.pending) lv_async_call_cancel(sheet_fire, NULL);
    memset(&SH, 0, sizeof SH);
}

static void outside_cb(lv_event_t *e)
{
    if (lv_event_get_target(e) == lv_event_get_current_target(e)) ghu_sheet_close();
}

static int32_t sheet_w(void)
{
    return GU.land ? GU.W * 60 / 100 : GU.W;
}

static lv_obj_t *sheet_panel(const char *title)
{
    ghu_kb_hide();
    if (SH.ov) lv_obj_delete(SH.ov);
    SH.ov = ghu_box(GU.root, GU.W, GU.H);
    lv_obj_set_style_bg_color(SH.ov, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(SH.ov, LV_OPA_60, 0);
    lv_obj_add_flag(SH.ov, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(SH.ov, outside_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *p = ghu_box(SH.ov, sheet_w(), LV_SIZE_CONTENT);
    lv_obj_set_style_max_height(p, GU.H * 88 / 100, 0);
    lv_obj_set_style_bg_color(p, AOS_C_CARD, 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(p, AOS_UI_RADIUS, 0);
    lv_obj_set_style_pad_all(p, 24, 0);
    lv_obj_set_style_pad_bottom(p, 24 + AOS_UI_RADIUS, 0);
    lv_obj_set_flex_flow(p, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(p, 10, 0);
    lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(p, LV_DIR_VER);
    lv_obj_align(p, LV_ALIGN_BOTTOM_MID, 0, AOS_UI_RADIUS);
    if (title) ghu_text(p, title, aos_font_body, AOS_C_TEXT);
    return p;
}

static void pick_cb(lv_event_t *e)
{
    sheet_finish((int)(intptr_t)lv_event_get_user_data(e));
}

static void sheet_row(lv_obj_t *p, const char *text, int i, lv_color_t c)
{
    lv_obj_t *r = ghu_box(p, lv_pct(100), 80);
    lv_obj_set_style_radius(r, 20, 0);
    lv_obj_set_style_bg_color(r, AOS_C_CARD2, 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(r, lv_color_hex(0x48484C), LV_STATE_PRESSED);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r, pick_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    lv_obj_align(ghu_dots(r, text, aos_font_small, c, sheet_w() - 100), LV_ALIGN_LEFT_MID, 22, 0);
}

void ghu_sheet(const char *title, const char *const *it, int n, ghu_pick_t cb, void *ud)
{
    if (SH.pending) return;
    lv_obj_t *p = sheet_panel(title);
    SH.cb = cb;
    SH.ud = ud;
    for (int i = 0; i < n; i++) sheet_row(p, it[i][0] == '!' ? it[i] + 1 : it[i], i, it[i][0] == '!' ? AOS_C_RED : AOS_C_TEXT);
}

void ghu_ask(const char *title, const char *text, const char *yes, bool danger, ghu_pick_t cb, void *ud)
{
    if (SH.pending) return;
    lv_obj_t *p = sheet_panel(title);
    SH.cb = cb;
    SH.ud = ud;
    ghu_text(p, text, aos_font_small, lv_color_hex(0xC8C8CE));
    sheet_row(p, yes, 0, danger ? AOS_C_RED : AOS_C_ACCENT);
    sheet_row(p, _("Cancelar"), -1, AOS_C_TEXT);
}

void ghu_ask_write(const char *what, const char *method, const char *path, const char *body, bool danger, ghu_pick_t cb, void *ud)
{
    if (SH.pending) return;
    lv_obj_t *p = sheet_panel(what);
    SH.cb = cb;
    SH.ud = ud;
    char t[700];
    ghu_label(p, _("Se manda a"), aos_font_caption, AOS_C_DIM);
    snprintf(t, sizeof t, "%s %.80s%.500s", method, gh_api_base(), path);
    ghu_text(p, t, &aos_mono_18, AOS_C_TEXT);
    ghu_label(p, body ? _("con esto") : _("sin nada más que eso."), aos_font_caption, AOS_C_DIM);
    if (body) {
        lv_obj_t *c = ghu_box(p, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_style_max_height(c, GU.H * 34 / 100, 0);
        lv_obj_set_style_bg_color(c, AOS_C_BG, 0);
        lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(c, 16, 0);
        lv_obj_set_style_pad_all(c, 16, 0);
        lv_obj_add_flag(c, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_scroll_dir(c, LV_DIR_VER);
        ghu_text(c, body, &aos_mono_18, lv_color_hex(0xC8C8CE));
    }
    snprintf(t, sizeof t, GH.login[0] ? _("Va a tu nombre: %s.") : _("Va a nombre del dueño del token."), GH.login);
    ghu_text(p, t, aos_font_caption, AOS_C_DIM);
    sheet_row(p, _("Mandar"), 0, danger ? AOS_C_RED : AOS_C_ACCENT);
    sheet_row(p, _("Cancelar"), -1, AOS_C_TEXT);
}

void ghu_qr(const char *url)
{
    if (SH.pending || strlen(url) > 1000) return;
    lv_obj_t *p = sheet_panel(NULL);
    SH.cb = NULL;
    lv_obj_set_flex_align(p, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *q = lv_qrcode_create(p);
    lv_qrcode_set_size(q, GU.land ? 300 : 380);
    lv_qrcode_set_dark_color(q, lv_color_hex(0x000000));
    lv_qrcode_set_light_color(q, lv_color_hex(0xFFFFFF));
    lv_obj_set_style_border_color(q, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_border_width(q, 12, 0);
    lv_qrcode_update(q, url, (uint32_t)strlen(url));
    lv_obj_t *l = ghu_text(p, url, aos_font_caption, AOS_C_ACCENT);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    l = ghu_wrap(p, _("Esta dirección no se abre en la placa: escaneala con el teléfono."), aos_font_caption, AOS_C_DIM);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    sheet_row(p, _("Cerrar"), -1, AOS_C_TEXT);
}

/* ---- words -------------------------------------------------------------------------------------------- */

const char *ghu_err_text(gh_err_t e)
{
    switch (e) {
    case GH_E_NONE: return "";
    case GH_E_NET: return aos_hal_net_state() == AOS_NET_CONNECTED ? _("No se pudo llegar a GitHub.") : _("No hay red.");
    case GH_E_TLS: return _("El certificado del servidor no se pudo verificar: no se mandó nada.");
    case GH_E_CLOCK: return _("La placa todavía no tiene la hora, y sin ella no se puede verificar el certificado.");
    case GH_E_PROTO: return _("GitHub contestó algo que no se entiende.");
    case GH_E_MEM: return _("No alcanzó la memoria.");
    case GH_E_LIMIT: return _("No quedan consultas en esta hora.");
    case GH_E_SLOW: return _("Demasiadas consultas seguidas.");
    case GH_E_AUTH: return gh_has_token() ? _("GitHub no aceptó el token: puede estar vencido o mal copiado.") : _("Esto pide un token.");
    case GH_E_FORBIDDEN: return gh_has_token() ? _("El token no tiene permiso para esto.") : _("Esto pide un token, aunque el repositorio sea público.");
    case GH_E_NOTFOUND: return _("No existe, o no se puede ver.");
    case GH_E_GONE: return _("Ya no está disponible.");
    case GH_E_INVALID: return _("GitHub no aceptó el pedido.");
    case GH_E_SERVER: return _("GitHub tiene un problema en este momento.");
    case GH_E_BIG: return _("Es demasiado grande para mostrarlo acá.");
    case GH_E_REDIRECT: return _("La respuesta manda a otra dirección que no se sigue.");
    case GH_E_STOPPED: return _("Cancelado.");
    }
    return "";
}

void ghu_ago(char *o, size_t n, uint32_t t)
{
    uint32_t now = gh_now();
    if (!t || !now) {
        gh_copy(o, n, t ? "" : "-");
        return;
    }
    uint32_t s = now > t ? now - t : 0;
    if (s < 60) gh_copy(o, n, _("recién"));
    else if (s < 3600) snprintf(o, n, _("hace %d min"), (int)(s / 60));
    else if (s < 86400) snprintf(o, n, _("hace %d h"), (int)(s / 3600));
    else if (s < 86400 * 60) snprintf(o, n, _("hace %d d"), (int)(s / 86400));
    else {
        time_t k = (time_t)t;
        struct tm m;
        localtime_r(&k, &m);
        snprintf(o, n, "%d/%d/%d", m.tm_mday, m.tm_mon + 1, m.tm_year + 1900);
    }
}

void ghu_clock(char *o, size_t n, uint32_t t)
{
    time_t k = (time_t)t;
    struct tm m;
    localtime_r(&k, &m);
    snprintf(o, n, "%02d:%02d", m.tm_hour, m.tm_min);
}

void ghu_count(char *o, size_t n, int v)
{
    if (v < 10000) snprintf(o, n, "%d", v);
    else if (v < 1000000) snprintf(o, n, "%d.%d k", v / 1000, v % 1000 / 100);
    else snprintf(o, n, "%d.%d M", v / 1000000, v % 1000000 / 100000);
}

void ghu_size(char *o, size_t n, uint32_t b)
{
    if (b < 1024) snprintf(o, n, "%lu B", (unsigned long)b);
    else if (b < 1024 * 1024) snprintf(o, n, "%lu KB", (unsigned long)((b + 512) / 1024));
    else snprintf(o, n, "%lu.%lu MB", (unsigned long)(b >> 20), (unsigned long)((b & 0xFFFFF) * 10 >> 20));
}

static void open_link(gh_scr_t *from, const gh_link_t *l)
{
    switch (l->kind) {
    case GH_L_REPO: gh_open_repo(from, l->repo); break;
    case GH_L_ISSUE: gh_open_issue(from, l->repo, atoi(l->arg)); break;
    case GH_L_COMMIT: gh_open_commit(from, l->repo, l->arg); break;
    case GH_L_FILE: gh_open_file(from, l->repo, l->ref, l->arg, 0); break;
    case GH_L_RUN: gh_open_run(from, l->repo, l->arg); break;
    case GH_L_RELEASE: gh_open_release(from, l->repo, l->ref); break;
    case GH_L_NONE: break;
    }
}

void ghu_link(gh_scr_t *from, const char *url)
{
    gh_link_t l;
    if (gh_link_parse(url, &l)) open_link(from, &l);
    else if (gh_istarts(url, "http://") || gh_istarts(url, "https://") || gh_istarts(url, "mailto:")) ghu_qr(url);
}

/* A link as it is written in a file of the repository, or in a comment */
void ghu_link_md(gh_scr_t *from, const char *url, const char *dir)
{
    if (!strncmp(url, "gh:", 3)) {
        const char *h = strchr(url, '#');
        char repo[GH_REPO_MAX];
        if (url[3] == '@') {
            char u[80];
            snprintf(u, sizeof u, "https://github.com/%.60s", url + 4);
            ghu_qr(u);
        } else if (h) {
            gh_ncopy(repo, sizeof repo, url + 3, (size_t)(h - url - 3));
            gh_open_issue(from, repo[0] ? repo : from->repo, atoi(h + 1));
        }
        return;
    }
    if (strstr(url, "://") || gh_istarts(url, "mailto:")) {
        ghu_link(from, url);
        return;
    }
    if (*url == '#' || !from->repo[0]) return;              /* a place in the same page */
    char rel[400], path[400];
    gh_copy(rel, sizeof rel, url);
    rel[strcspn(rel, "?#")] = '\0';
    /* %20 and its like: the file's name is what they stand for */
    char *o = rel;
    for (char *p = rel; *p; p++) {
        char h[3] = { p[0] == '%' ? p[1] : 0, p[0] == '%' && p[1] ? p[2] : 0, 0 };
        char *z;
        long v = h[0] && h[1] ? strtol(h, &z, 16) : 0;
        if (v > 31 && !*z) {
            *o++ = (char)v;
            p += 2;
        } else {
            *o++ = *p;
        }
    }
    *o = '\0';
    if (!gh_path_join(path, sizeof path, dir, rel) || !path[0]) return;
    size_t n = strlen(rel);
    const char *base = strrchr(path, '/');
    if ((n && rel[n - 1] == '/') || !strchr(base ? base : path, '.')) {
        /* no dot in its name: more often a folder, and a LICENSE is asked for as a file */
        static const char *const F[] = { "LICENSE", "COPYING", "Makefile", "Dockerfile", "AUTHORS", "NOTICE", "CHANGELOG", "README", "CONTRIBUTING" };
        const char *b = base ? base + 1 : path;
        for (size_t i = 0; i < sizeof F / sizeof F[0]; i++) {
            if (!strcmp(b, F[i])) {
                gh_open_file(from, from->repo, from->ref, path, 0);
                return;
            }
        }
        gh_open_list(from, GH_LS_FILES, from->repo, from->ref, path);
        return;
    }
    gh_open_file(from, from->repo, from->ref, path, 0);
}

bool gh_has_right(const char *what)
{
    if (gh_has_token()) return true;
    char t[400];
    snprintf(t, sizeof t, _("Para %s hace falta un token de tu cuenta. Se carga en Ajustes, acá o en la página del portal."), what);
    aos_ui_toast(t, 3500);
    return false;
}

/* ---- the stack ------------------------------------------------------------------------------------------ */

gh_scr_t *ghu_top(void)
{
    return GU.n ? GU.st[GU.n - 1] : NULL;
}

gh_scr_t *ghu_new(const gh_ops_t *op, const char *repo)
{
    gh_scr_t *s = gh_alloc(sizeof *s);
    if (!s) return NULL;
    s->id = ++s_seq;
    s->op = op;
    s->sel = s->chosen = -1;
    if (repo) gh_copy(s->repo, sizeof s->repo, repo);
    return s;
}

static void scr_free(gh_scr_t *s)
{
    gh_jobs_drop(s->id);
    if (s->op->close) s->op->close(s);
    for (int i = 0; i < 4; i++) gj_free(s->doc[i]);
    for (int i = 0; i < s->npg; i++) gj_free(s->pg[i]);
    gh_free(s->pg);
    gh_lines_free(s->lines);
    mdr_free(s->md[0]);
    mdr_free(s->md[1]);
    gh_free(s->x);
    gh_free(s);
}

static void remember(gh_scr_t *s)
{
    if (s->code) {
        s->sx = lv_obj_get_scroll_x(s->code);
        s->scroll = lv_obj_get_scroll_y(s->code);
    } else if (s->body) {
        s->scroll = lv_obj_get_scroll_y(s->body);
    }
}

static void build(gh_scr_t *s, int32_t x, int32_t w, bool left)
{
    s->page = ghu_box(GU.root, w, GU.H);
    lv_obj_set_pos(s->page, x, 0);
    lv_obj_set_style_bg_color(s->page, AOS_C_BG, 0);
    lv_obj_set_style_bg_opa(s->page, LV_OPA_COVER, 0);
    s->w = w;
    s->h = GU.H;
    s->left = left;
    s->body = s->code = NULL;
    s->dirty = false;
    s->op->build(s);
}

/* The objects of a screen that shows, made again where they are */
static void again(gh_scr_t *s)
{
    if (KB.page == s->page) memset(&KB, 0, sizeof KB);
    remember(s);
    lv_obj_t *old = s->page;
    int32_t x = lv_obj_get_style_x(old, 0), i = lv_obj_get_index(old);
    build(s, x, s->w, s->left);
    lv_obj_move_to_index(s->page, i);
    lv_obj_delete(old);
}

void ghu_rebuild(void)
{
    if (!GU.root || GU.building || !GU.n) return;
    GU.building = true;
    sheet_forget();
    memset(&KB, 0, sizeof KB);
    for (int i = 0; i < GU.n; i++) {
        remember(GU.st[i]);
        GU.st[i]->page = GU.st[i]->body = GU.st[i]->code = NULL;
    }
    lv_obj_clean(GU.root);
    lv_obj_update_layout(GU.root);
    GU.W = lv_obj_get_width(GU.root);
    GU.H = lv_obj_get_height(GU.root);
    GU.land = GU.W > GU.H;
    gh_scr_t *t = ghu_top();
    if (GU.land && GU.n > 1 && !t->op->wide) {
        int32_t lw = GU.W * 37 / 100;
        build(GU.st[GU.n - 2], 0, lw, true);
        build(t, lw + 2, GU.W - lw - 2, false);
        lv_obj_t *sep = ghu_box(GU.root, 2, GU.H);
        lv_obj_set_pos(sep, lw, 0);
        lv_obj_set_style_bg_color(sep, AOS_C_CARD2, 0);
        lv_obj_set_style_bg_opa(sep, LV_OPA_COVER, 0);
    } else {
        build(t, 0, GU.W, false);
    }
    GU.building = false;
}

void ghu_dirty(gh_scr_t *s)
{
    s->dirty = true;
}

void ghu_reload(gh_scr_t *s)
{
    if (!s->op->load) return;
    s->err = GH_E_NONE;
    s->asked = aos_hal_uptime_ms();
    s->op->load(s, GH_F_FRESH);
    ghu_dirty(s);
}

void ghu_go(gh_scr_t *from, gh_scr_t *s)
{
    if (!s) return;
    int at = GU.n;
    for (int i = 0; from && i < GU.n; i++) if (GU.st[i] == from) at = i + 1;
    while (GU.n > at) scr_free(GU.st[--GU.n]);
    if (GU.n == (int)(sizeof GU.st / sizeof GU.st[0])) {        /* very deep: the oldest but the first goes */
        scr_free(GU.st[1]);
        memmove(&GU.st[1], &GU.st[2], (size_t)(GU.n - 2) * sizeof GU.st[0]);
        GU.n--;
    }
    GU.st[GU.n++] = s;
    s->asked = aos_hal_uptime_ms();
    if (s->op->load) s->op->load(s, 0);
    ghu_rebuild();
}

void ghu_pop(void)
{
    if (GU.n < 2) return;
    scr_free(GU.st[--GU.n]);
    ghu_top()->chosen = -1;
    ghu_rebuild();
}

void ghu_home(void)
{
    while (GU.n > 1) scr_free(GU.st[--GU.n]);
    ghu_rebuild();
}

static void job_done(gh_job_t *j)
{
    if (j->kind == GH_J_IMAGE) {
        if (j->err == GH_E_MEM) {
            mdv_image_later(j->tag, j->idx);
        } else {
            mdv_image(j->tag, j->idx, j->px, j->pw, j->ph, aos_hal_image_free);
            j->px = NULL;
        }
        return;
    }
    if (j->owner == GH_DL_OWNER) {
        gh_dl_job(j);
        return;
    }
    if (gh_web_job(j)) return;
    gh_scr_t *s = by_id(j->owner);
    if (s && s->op->job) s->op->job(s, j);
}

static bool finger(void)
{
    for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i))
        if (lv_indev_get_state(i) == LV_INDEV_STATE_PRESSED || lv_indev_get_scroll_obj(i)) return true;
    return false;
}

void ghu_tick(void)
{
    static uint32_t n;
    bool f = finger();
    gh_api_quiet(f && !GU.hidden);
    gh_jobs_tick(job_done, !f);
    gh_dl_tick();
    if (GU.hidden) return;
    bool slow = ++n % 5 == 0;
    for (int i = 0; i < GU.n; i++) {
        gh_scr_t *s = GU.st[i];
        if (!s->page) continue;
        if (slow && s->op->tick) s->op->tick(s);
        if (s->dirty && !SH.ov && !ghu_kb_on() && !finger()) again(s);
    }
}

bool ghu_back(void)
{
    if (SH.pending) return true;
    if (ghu_sheet_open()) {
        ghu_sheet_close();
        return true;
    }
    if (ghu_kb_on()) {
        ghu_kb_hide();
        return true;
    }
    gh_scr_t *s = ghu_top();
    if (s && s->op->back && s->op->back(s)) return true;
    if (GU.n > 1) {
        ghu_pop();
        return true;
    }
    return false;
}

/* The keys: arrows walk the rows or the text, Enter opens, Escape goes back,
 * r asks again. While something is being written they are the text's. */
bool ghu_key(uint32_t k, uint8_t mods)
{
    if (ghu_kb_on()) {
        if (k != AOS_KEY_ESC) return false;
        ghu_kb_hide();
        return true;
    }
    if (k == AOS_KEY_ESC || k == AOS_KEY_BACKSPACE) return ghu_back();
    if (SH.ov) return false;
    gh_scr_t *s = ghu_top();
    if (!s) return false;
    if (s->op->key && s->op->key(s, k, mods)) return true;
    if (k == 'r') {
        ghu_reload(s);
        return true;
    }
    if (k == 'h') {
        ghu_home();
        return true;
    }
    if (s->code) {
        switch (k) {
        case AOS_KEY_UP: ghv_scroll(s->code, -3, 0); return true;
        case AOS_KEY_DOWN: ghv_scroll(s->code, 3, 0); return true;
        case AOS_KEY_LEFT: ghv_scroll(s->code, 0, -8); return true;
        case AOS_KEY_RIGHT: ghv_scroll(s->code, 0, 8); return true;
        case ' ': ghv_pages(s->code, 1); return true;
        case 'b': ghv_pages(s->code, -1); return true;
        case AOS_KEY_HOME: lv_obj_scroll_to(s->code, 0, 0, LV_ANIM_OFF); return true;
        case AOS_KEY_END: ghv_scroll(s->code, GH_LINES_MAX, 0); return true;
        }
        return false;
    }
    if (!s->body) return false;
    int32_t page = lv_obj_get_height(s->body) - 80;
    switch (k) {
    case AOS_KEY_DOWN:
    case 'j':
        if (row_at(s, s->sel + 1)) select_row(s, s->sel + 1);
        else lv_obj_scroll_by_bounded(s->body, 0, -90, LV_ANIM_OFF);
        return true;
    case AOS_KEY_UP:
    case 'k':
        if (s->sel > 0) select_row(s, s->sel - 1);
        else lv_obj_scroll_by_bounded(s->body, 0, 90, LV_ANIM_OFF);
        return true;
    case ' ': lv_obj_scroll_by_bounded(s->body, 0, -page, LV_ANIM_OFF); return true;
    case 'b': lv_obj_scroll_by_bounded(s->body, 0, page, LV_ANIM_OFF); return true;
    case AOS_KEY_HOME: lv_obj_scroll_to_y(s->body, 0, LV_ANIM_OFF); return true;
    case AOS_KEY_END: lv_obj_scroll_by_bounded(s->body, 0, -1000000, LV_ANIM_OFF); return true;
    case AOS_KEY_ENTER:
    case AOS_KEY_RIGHT: {
        lv_obj_t *o = row_at(s, s->sel);
        if (o) lv_obj_send_event(o, LV_EVENT_CLICKED, NULL);
        return true;
    }
    case AOS_KEY_LEFT: return ghu_back();
    }
    return false;
}

void ghu_create(lv_obj_t *root)
{
    memset(&GU, 0, sizeof GU);
    memset(&KB, 0, sizeof KB);
    memset(&SH, 0, sizeof SH);
    GU.root = root;
    lv_obj_update_layout(root);
    GU.W = lv_obj_get_width(root);
    GU.H = lv_obj_get_height(root);
    GU.land = GU.W > GU.H;
    gh_open_home();
}

void ghu_destroy(void)
{
    sheet_forget();
    memset(&KB, 0, sizeof KB);
    while (GU.n) scr_free(GU.st[--GU.n]);
    if (GU.root) lv_obj_clean(GU.root);         /* the views let go of their pixels while the app is still here */
    memset(&GU, 0, sizeof GU);
}

void ghu_shown(bool on)
{
    GU.hidden = !on;
    if (!on) ghu_kb_hide();
}

/* What a notification of ours carries: "run owner/name id", "release
 * owner/name tag", "notifs", or a repository's name or address */
void ghu_open_arg(const char *arg)
{
    char a[8] = "", repo[GH_REPO_MAX] = "", c[200] = "";
    const char *p = strchr(arg, ' ');
    if (p) {
        const char *q = strchr(p + 1, ' ');
        gh_ncopy(a, sizeof a, arg, (size_t)(p - arg));
        gh_ncopy(repo, sizeof repo, p + 1, q ? (size_t)(q - p - 1) : strlen(p + 1));
        if (q) gh_copy(c, sizeof c, q + 1);
    }
    ghu_home();
    gh_link_t l;
    if (!strcmp(arg, "notifs")) gh_open_list(NULL, GH_LS_NOTIFS, "", "", "");
    else if (!strcmp(a, "run") && c[0]) gh_open_run(NULL, repo, c);
    else if (!strcmp(a, "release") && c[0]) gh_open_release(NULL, repo, c);
    else if (gh_link_parse(arg, &l)) open_link(NULL, &l);
    else if (gh_repo_parse(arg, repo)) gh_open_repo(NULL, repo);
}
