/*
 * P4OS - Agenda: the screens' frame, their building blocks and the words
 * for dates (agd_ui.h).
 */
#include "agd_ui.h"

#include "aos_hal.h"

#include <stdio.h>
#include <stdlib.h>

agd_ui_t AU;

/* ---- building blocks ------------------------------------------------------------------------------- */

lv_obj_t *agu_box(lv_obj_t *parent, int32_t w, int32_t h)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, w, h);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}

lv_obj_t *agu_label(lv_obj_t *parent, const char *t, const lv_font_t *f, lv_color_t c)
{
    lv_obj_t *l = aos_label(parent, t, f, c);
    aos_make_decorative(l);
    return l;
}

lv_obj_t *agu_text(lv_obj_t *parent, const char *t, const lv_font_t *f, lv_color_t c, int32_t w)
{
    char *safe = agd_alloc(400);
    lv_obj_t *l = agu_label(parent, "", f, c);
    if (safe) {
        aos_text_safe(safe, 400, t);
        for (char *p = safe; *p; p++) if (*p == '\n') *p = ' ';
        lv_label_set_text(l, safe);
        agd_free(safe);
    }
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_size(l, w, lv_font_get_line_height(f));
    return l;
}

lv_obj_t *agu_wrap(lv_obj_t *parent, const char *t, const lv_font_t *f, lv_color_t c)
{
    lv_obj_t *l = agu_label(parent, t, f, c);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(l, lv_pct(100));
    return l;
}

lv_obj_t *agu_btn(lv_obj_t *parent, const char *glyph, const char *text, lv_color_t bg, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = agu_box(parent, LV_SIZE_CONTENT, 76);
    lv_obj_set_style_radius(b, 38, 0);
    lv_obj_set_style_pad_hor(b, 26, 0);
    lv_obj_set_style_bg_color(b, bg, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_70, LV_STATE_PRESSED);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(b, 10, 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    if (glyph) agu_label(b, glyph, &aos_sym_28, AOS_C_TEXT);
    if (text) agu_label(b, text, aos_font_body, AOS_C_TEXT);
    return b;
}

lv_obj_t *agu_icon(lv_obj_t *parent, const char *glyph, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = agu_box(parent, 76, 76);
    lv_obj_set_style_radius(b, 38, 0);
    lv_obj_set_style_bg_color(b, AOS_C_CARD2, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    lv_obj_t *l = agu_label(b, glyph, &aos_sym_28, AOS_C_ACCENT);
    lv_obj_center(l);
    return b;
}

lv_obj_t *agu_chip(lv_obj_t *parent, const char *text, bool on, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *c = agu_box(parent, LV_SIZE_CONTENT, 64);
    lv_obj_set_style_radius(c, 32, 0);
    lv_obj_set_style_pad_hor(c, 22, 0);
    lv_obj_set_style_bg_color(c, on ? AOS_C_ACCENT : AOS_C_CARD2, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_60, LV_STATE_PRESSED);
    lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
    if (cb) lv_obj_add_event_cb(c, cb, LV_EVENT_CLICKED, ud);
    lv_obj_t *l = agu_label(c, text, aos_font_small, AOS_C_TEXT);
    lv_obj_center(l);
    return c;
}

lv_obj_t *agu_card(lv_obj_t *parent)
{
    lv_obj_t *c = agu_box(parent, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(c, AOS_C_CARD, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(c, AOS_UI_RADIUS, 0);
    lv_obj_set_style_pad_all(c, 20, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(c, 10, 0);
    return c;
}

lv_obj_t *agu_col(lv_obj_t *parent, int32_t w, int32_t h)
{
    lv_obj_t *c = agu_box(parent, w, h);
    lv_obj_add_flag(c, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(c, LV_DIR_VER);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_hor(c, AOS_UI_PAD, 0);
    lv_obj_set_style_pad_top(c, 8, 0);
    lv_obj_set_style_pad_bottom(c, 60, 0);
    lv_obj_set_style_pad_row(c, 12, 0);
    return c;
}

static struct {
    lv_obj_t *page, *content, *kb, *ta;
} KB;

/* The tick closes the keyboard and says so to the field, as the return key does */
static void kb_done_cb(lv_event_t *e)
{
    lv_obj_t *ta = lv_event_get_code(e) == LV_EVENT_READY ? KB.ta : NULL;
    agu_kb_hide();
    if (ta && lv_textarea_get_one_line(ta)) lv_obj_send_event(ta, LV_EVENT_READY, NULL);
}

static void ta_ready_cb(lv_event_t *e)
{
    (void)e;
    agu_kb_hide();
}

void agu_kb(lv_obj_t *page, lv_obj_t *content)
{
    KB.page = page;
    KB.content = content;
    KB.kb = lv_keyboard_create(page);
    aos_keyboard_style(KB.kb, aos_font_body);
    int32_t pw = lv_obj_get_style_width(page, 0);
    lv_obj_set_size(KB.kb, pw, AU.land ? AU.H * 46 / 100 : AU.H * 32 / 100);
    lv_obj_align(KB.kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_add_event_cb(KB.kb, kb_done_cb, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(KB.kb, kb_done_cb, LV_EVENT_CANCEL, NULL);
    lv_obj_add_flag(KB.kb, LV_OBJ_FLAG_HIDDEN);
    KB.ta = NULL;
}

static void kb_show(lv_obj_t *ta)
{
    if (!KB.kb || !ta) return;
    KB.ta = ta;
    lv_keyboard_set_textarea(KB.kb, ta);
    lv_keyboard_set_mode(KB.kb, LV_KEYBOARD_MODE_TEXT_LOWER);
    lv_obj_remove_flag(KB.kb, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(KB.kb);
    if (KB.content) {
        int32_t y = lv_obj_get_y(KB.content);
        lv_obj_set_height(KB.content, lv_obj_get_style_height(KB.page, 0) - y - lv_obj_get_height(KB.kb));
        lv_obj_update_layout(KB.content);
        lv_obj_scroll_to_view_recursive(ta, LV_ANIM_ON);
    }
}

static void ta_focus_cb(lv_event_t *e)
{
    kb_show(lv_event_get_target(e));
}

static void kb_watch(lv_obj_t *ta)
{
    lv_obj_add_event_cb(ta, ta_focus_cb, LV_EVENT_FOCUSED, NULL);
    lv_obj_add_event_cb(ta, ta_focus_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(ta, ta_ready_cb, LV_EVENT_READY, NULL);
}

void agu_kb_hide(void)
{
    if (!KB.kb) return;
    lv_obj_add_flag(KB.kb, LV_OBJ_FLAG_HIDDEN);
    lv_keyboard_set_textarea(KB.kb, NULL);
    if (KB.ta) lv_obj_remove_state(KB.ta, LV_STATE_FOCUSED);
    KB.ta = NULL;
    if (KB.content) lv_obj_set_height(KB.content, lv_obj_get_style_height(KB.page, 0) - lv_obj_get_y(KB.content));
}

bool agu_kb_is(void)
{
    return KB.kb && !lv_obj_has_flag(KB.kb, LV_OBJ_FLAG_HIDDEN);
}

lv_obj_t *agu_chips(lv_obj_t *parent)
{
    lv_obj_t *r = agu_box(parent, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(r, 12, 0);
    lv_obj_set_style_pad_row(r, 12, 0);
    return r;
}

lv_obj_t *agu_head(lv_obj_t *parent, const char *text)
{
    lv_obj_t *l = agu_label(parent, text, aos_font_small, AOS_C_DIM);
    lv_obj_set_style_pad_top(l, 12, 0);
    lv_obj_set_style_pad_left(l, 8, 0);
    return l;
}

static void back_cb(lv_event_t *e)
{
    (void)e;
    if (!agd_ui_back()) agu_pop();
}

lv_obj_t *agu_bar(lv_obj_t *page, const char *back, const char *title)
{
    int32_t w = lv_obj_get_style_width(page, 0);
    lv_obj_t *bar = agu_box(page, w, AGU_BAR_H);
    lv_obj_set_style_pad_hor(bar, 12, 0);
    int32_t used = 0;
    if (back) {
        lv_obj_t *b = agu_box(bar, LV_SIZE_CONTENT, 80);
        lv_obj_set_style_pad_hor(b, 8, 0);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_opa(b, LV_OPA_50, LV_STATE_PRESSED);
        lv_obj_add_event_cb(b, back_cb, LV_EVENT_CLICKED, NULL);
        agu_label(b, AOS_SYM_CHEVRON_LEFT, &aos_sym_28, AOS_C_ACCENT);
        lv_obj_t *bl = agu_label(b, back, aos_font_body, AOS_C_ACCENT);
        lv_obj_update_layout(bl);
        used = lv_obj_get_width(bl) + 70;
        lv_obj_align(b, LV_ALIGN_LEFT_MID, 0, 0);
    }
    if (title) {
        int32_t side = used > 170 ? used : 170, tw = w - 2 * side - 24;
        lv_obj_t *t = agu_text(bar, title, aos_font_body, AOS_C_TEXT, tw > 160 ? tw : 160);
        lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(t, LV_ALIGN_CENTER, 0, 0);
    }
    lv_obj_t *r = agu_box(bar, LV_SIZE_CONTENT, 80);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(r, 4, 0);
    lv_obj_align(r, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_set_user_data(bar, r);
    return bar;
}

lv_obj_t *agu_bar_right(lv_obj_t *bar) { return lv_obj_get_user_data(bar); }

lv_obj_t *agu_body(lv_obj_t *page)
{
    int32_t w = lv_obj_get_style_width(page, 0);
    lv_obj_t *b = agu_col(page, w, AU.H - AGU_BAR_H);
    lv_obj_set_pos(b, 0, AGU_BAR_H);
    if (AU.land) lv_obj_set_style_pad_hor(b, w / 8, 0);         /* lines a metre long are not read */
    AU.body = b;
    return b;
}

lv_obj_t *agu_field(lv_obj_t *parent, const char *label, const char *text, const char *hint, bool one_line, int max)
{
    if (label) agu_head(parent, label);
    lv_obj_t *ta = lv_textarea_create(parent);
    lv_obj_set_width(ta, lv_pct(100));
    lv_obj_set_style_text_font(ta, aos_font_body, 0);
    lv_obj_set_style_text_color(ta, AOS_C_TEXT, 0);
    lv_obj_set_style_bg_color(ta, AOS_C_CARD, 0);
    lv_obj_set_style_bg_opa(ta, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(ta, 0, 0);
    lv_obj_set_style_radius(ta, 18, 0);
    lv_obj_set_style_pad_all(ta, 18, 0);
    lv_textarea_set_one_line(ta, one_line);
    if (!one_line) lv_obj_set_height(ta, 170);
    if (max) lv_textarea_set_max_length(ta, (uint32_t)max);
    if (hint) lv_textarea_set_placeholder_text(ta, hint);
    if (text && *text) lv_textarea_set_text(ta, text);
    kb_watch(ta);
    return ta;
}

lv_obj_t *agu_switch(lv_obj_t *parent, const char *text, bool on, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *row = agu_box(parent, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_min_height(row, 76, 0);
    lv_obj_t *l = agu_label(row, text, aos_font_body, AOS_C_TEXT);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(l, lv_pct(78));
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t *sw = lv_switch_create(row);
    lv_obj_set_size(sw, 96, 52);
    if (on) lv_obj_add_state(sw, LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(sw, AOS_C_ACCENT, LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_align(sw, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_event_cb(sw, cb, LV_EVENT_VALUE_CHANGED, ud);
    return sw;
}

lv_obj_t *agu_row(lv_obj_t *parent, const char *name, const char *value, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *r = agu_box(parent, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_min_height(r, 76, 0);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(r, 14, 0);
    lv_obj_set_style_pad_ver(r, 8, 0);
    agu_label(r, name, aos_font_body, AOS_C_TEXT);
    lv_obj_t *v = agu_label(r, value ? value : "", aos_font_body, cb ? AOS_C_ACCENT : AOS_C_DIM);
    lv_label_set_long_mode(v, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_flex_grow(v, 1);
    lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, 0);
    if (cb) {
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_opa(r, LV_OPA_50, LV_STATE_PRESSED);
        lv_obj_add_event_cb(r, cb, LV_EVENT_CLICKED, ud);
        agu_label(r, AOS_SYM_CHEVRON_RIGHT, &aos_sym_28, AOS_C_DIM);
    }
    return r;
}

void agu_colors(lv_obj_t *parent, uint32_t now, bool none, lv_event_cb_t cb)
{
    lv_obj_t *row = agu_chips(parent);
    lv_obj_set_style_pad_column(row, none ? 3 : 9, 0);          /* they fit in one line */
    for (int i = none ? -1 : 0; i < 10; i++) {
        uint32_t c = i < 0 ? 0 : agd_colors[i];
        lv_obj_t *b = agu_box(row, 58, 58);
        lv_obj_set_style_radius(b, 29, 0);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(b, i < 0 ? AOS_C_CARD2 : lv_color_hex(c), 0);
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)(uintptr_t)c);
        const char *g = c == now ? AOS_SYM_CHECK : i < 0 ? AOS_SYM_CLOSE : NULL;
        if (g) lv_obj_center(agu_label(b, g, &aos_sym_28, c == now ? AOS_C_TEXT : AOS_C_DIM));
    }
}

/* ---- sheets ------------------------------------------------------------------------------------------ */

static struct {
    lv_obj_t  *ov;
    agu_pick_t cb;
    agu_when_t when;
    void      *ud;
    int        choice;
    int32_t    v;
    bool       pending;
    /* the pickers */
    lv_obj_t  *panel, *rh, *rm;
    int32_t    day, month;              /* of the day picked; year * 12 + month shown */
    uint8_t    mins[14];
    int        nmins;
    char       title[80];
} SH;

/* Closing takes a turn of LVGL's loop: the event that closes it is the
 * sheet's own. */
static void sheet_fire(void *unused)
{
    (void)unused;
    SH.pending = false;
    lv_obj_t *ov = SH.ov;
    SH.ov = NULL;
    if (ov) lv_obj_delete(ov);
    agu_pick_t cb = SH.cb;
    agu_when_t when = SH.when;
    SH.cb = NULL;
    SH.when = NULL;
    if (when && SH.choice >= 0) when(SH.v, SH.ud);
    else if (cb && SH.choice >= 0) cb(SH.choice, SH.ud);
}

static void sheet_finish(int choice)
{
    if (SH.pending || !SH.ov) return;
    SH.choice = choice;
    lv_obj_add_flag(SH.ov, LV_OBJ_FLAG_HIDDEN);
    SH.pending = true;
    lv_async_call(sheet_fire, NULL);
}

void agu_sheet_close(void) { sheet_finish(-1); }
bool agu_sheet_is(void) { return SH.ov && !SH.pending; }

static void sheet_forget(void)
{
    if (SH.pending) lv_async_call_cancel(sheet_fire, NULL);
    memset(&SH, 0, sizeof SH);
}

static void outside_cb(lv_event_t *e)
{
    if (lv_event_get_target(e) == lv_event_get_current_target(e)) sheet_finish(-1);
}

static lv_obj_t *sheet_panel(void)
{
    if (SH.ov) lv_obj_delete(SH.ov);
    SH.when = NULL;
    SH.cb = NULL;
    SH.ov = agu_box(AU.root, AU.W, AU.H);
    lv_obj_set_style_bg_color(SH.ov, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(SH.ov, LV_OPA_60, 0);
    lv_obj_add_flag(SH.ov, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(SH.ov, outside_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *p = agu_box(SH.ov, AU.land ? AU.W * 55 / 100 : AU.W, LV_SIZE_CONTENT);
    lv_obj_set_style_max_height(p, AU.H * 92 / 100, 0);
    lv_obj_set_style_bg_color(p, AOS_C_CARD, 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(p, AOS_UI_RADIUS, 0);
    lv_obj_set_style_pad_all(p, 24, 0);
    lv_obj_set_style_pad_bottom(p, 48, 0);
    lv_obj_set_flex_flow(p, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(p, 10, 0);
    lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(p, LV_DIR_VER);
    lv_obj_align(p, LV_ALIGN_BOTTOM_MID, 0, AOS_UI_RADIUS);
    SH.panel = p;
    return p;
}

static void item_cb(lv_event_t *e) { sheet_finish((int)(intptr_t)lv_event_get_user_data(e)); }

static void sheet_row(lv_obj_t *p, const char *text, int i, lv_color_t c, bool on)
{
    int32_t pw = AU.land ? AU.W * 55 / 100 : AU.W;
    lv_obj_t *row = agu_box(p, lv_pct(100), 80);
    lv_obj_set_style_radius(row, 20, 0);
    lv_obj_set_style_bg_color(row, AOS_C_CARD2, 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(row, lv_color_hex(0x3A3A3C), LV_STATE_PRESSED);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(row, item_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    lv_obj_align(agu_text(row, text, aos_font_body, c, pw - 140), LV_ALIGN_LEFT_MID, 22, 0);
    if (on) lv_obj_align(agu_label(row, AOS_SYM_CHECK, &aos_sym_28, AOS_C_ACCENT), LV_ALIGN_RIGHT_MID, -20, 0);
}

void agu_sheet(const char *title, const char *const *items, int n, int on, agu_pick_t cb, void *ud)
{
    if (SH.pending) return;
    agu_kb_hide();
    lv_obj_t *p = sheet_panel();
    SH.cb = cb;
    SH.ud = ud;
    if (title) agu_text(p, title, aos_font_small, AOS_C_DIM, lv_pct(100));
    for (int i = 0; i < n; i++) {
        bool red = items[i][0] == '!';
        sheet_row(p, red ? items[i] + 1 : items[i], i, red ? AOS_C_RED : AOS_C_TEXT, i == on);
    }
}

void agu_confirm(const char *text, const char *yes, bool danger, agu_pick_t cb, void *ud)
{
    if (SH.pending) return;
    agu_kb_hide();
    lv_obj_t *p = sheet_panel();
    SH.cb = cb;
    SH.ud = ud;
    agu_wrap(p, text, aos_font_body, AOS_C_TEXT);
    sheet_row(p, yes, 0, danger ? AOS_C_RED : AOS_C_ACCENT, false);
    sheet_row(p, _("Cancelar"), -1, AOS_C_TEXT, false);
}

/* ---- a day, on a month ---- */

static void day_panel(void);

static void day_cb(lv_event_t *e)
{
    SH.v = (int32_t)(intptr_t)lv_event_get_user_data(e);
    sheet_finish(0);
}

static void day_redo(void *unused)
{
    (void)unused;
    if (SH.panel && !SH.pending && SH.when) day_panel();
}

static void day_step_cb(lv_event_t *e)
{
    SH.month += (int32_t)(intptr_t)lv_event_get_user_data(e);
    lv_async_call(day_redo, NULL);
}

static void day_panel(void)
{
    lv_obj_t *p = SH.panel;
    lv_obj_clean(p);
    int32_t w = (AU.land ? AU.W * 55 / 100 : AU.W) - 48, cw = w / 7, ch = AU.land ? 66 : 84;
    char t[64];
    int y = SH.month / 12, m = SH.month % 12 + 1;
    int32_t first = agd_days(y, m, 1), today = agd_today();
    agu_text(p, SH.title, aos_font_small, AOS_C_DIM, lv_pct(100));
    lv_obj_t *h = agu_box(p, lv_pct(100), 76);
    lv_obj_set_flex_flow(h, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(h, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    static const struct { const char *g; int by; } B[4] = { { "-12", -12 }, { AOS_SYM_CHEVRON_LEFT, -1 }, { AOS_SYM_CHEVRON_RIGHT, 1 }, { "+12", 12 } };
    for (int i = 0; i < 5; i++) {
        if (i == 2) {
            agd_ui_fmt(t, sizeof t, _("{m} de {y}"), first);
            agd_ui_capital(t);
            agu_label(h, t, aos_font_body, AOS_C_TEXT);
            continue;
        }
        int k = i > 2 ? i - 1 : i;
        if (B[k].by == 12 || B[k].by == -12) {          /* a birthday is decades away */
            char yr[12];
            snprintf(yr, sizeof yr, "%d", y + B[k].by / 12);
            agu_chip(h, yr, false, day_step_cb, (void *)(intptr_t)B[k].by);
        } else
            agu_icon(h, B[k].g, day_step_cb, (void *)(intptr_t)B[k].by);
    }
    lv_obj_t *g = agu_box(p, cw * 7, 36 + ch * 6);
    for (int i = 0; i < 7; i++) {
        lv_obj_t *l = agu_label(g, agd_wd_letter((AG.wkst + i) % 7), aos_font_caption, AOS_C_DIM);
        lv_obj_set_width(l, cw);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(l, i * cw, 4);
    }
    int32_t at = first - (agd_wday(first) - AG.wkst + 7) % 7;
    for (int i = 0; i < 42; i++) {
        int32_t d = at + i;
        int mm, dd;
        agd_civil(d, NULL, &mm, &dd);
        if (mm != m) continue;
        lv_obj_t *b = agu_box(g, cw, ch);
        lv_obj_set_pos(b, i % 7 * cw, 36 + i / 7 * ch);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, day_cb, LV_EVENT_CLICKED, (void *)(intptr_t)d);
        int32_t s = (ch < cw ? ch : cw) - 8;
        lv_obj_t *c = agu_box(b, s, s);
        lv_obj_center(c);
        lv_obj_set_style_radius(c, s / 2, 0);
        lv_obj_set_style_bg_color(c, AOS_C_ACCENT, 0);
        lv_obj_set_style_bg_opa(c, d == SH.day ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        snprintf(t, sizeof t, "%d", dd);
        lv_obj_center(agu_label(c, t, aos_font_body, d == today && d != SH.day ? AOS_C_RED : AOS_C_TEXT));
    }
}

void agu_pick_day(const char *title, int32_t day, agu_when_t cb, void *ud)
{
    if (SH.pending) return;
    agu_kb_hide();
    int y, m;
    sheet_panel();
    SH.when = cb;
    SH.ud = ud;
    SH.day = day;
    agd_civil(day, &y, &m, NULL);
    SH.month = y * 12 + m - 1;
    agd_copy(SH.title, sizeof SH.title, title);
    day_panel();
}

/* ---- an hour, on two wheels ---- */

static void time_ok_cb(lv_event_t *e)
{
    (void)e;
    int m = SH.mins[lv_roller_get_selected(SH.rm) % (uint32_t)SH.nmins];
    SH.v = (int32_t)lv_roller_get_selected(SH.rh) * 60 + m;
    sheet_finish(0);
}

static lv_obj_t *wheel(lv_obj_t *parent, const char *opts, int at)
{
    lv_obj_t *r = lv_roller_create(parent);
    lv_roller_set_options(r, opts, LV_ROLLER_MODE_INFINITE);
    lv_obj_set_style_text_font(r, aos_font_large, 0);
    lv_obj_set_style_text_color(r, AOS_C_DIM, 0);
    lv_obj_set_style_text_color(r, AOS_C_TEXT, LV_PART_SELECTED);
    lv_obj_set_style_bg_color(r, AOS_C_CARD, 0);
    lv_obj_set_style_bg_color(r, AOS_C_CARD2, LV_PART_SELECTED);
    lv_obj_set_style_border_width(r, 0, 0);
    lv_obj_set_style_text_line_space(r, 26, 0);
    lv_obj_set_width(r, 170);
    lv_roller_set_visible_row_count(r, 3);
    lv_roller_set_selected(r, (uint32_t)at, LV_ANIM_OFF);
    return r;
}

void agu_pick_time(const char *title, int minutes, agu_when_t cb, void *ud)
{
    if (SH.pending) return;
    agu_kb_hide();
    lv_obj_t *p = sheet_panel();
    SH.when = cb;
    SH.ud = ud;
    agu_text(p, title, aos_font_small, AOS_C_DIM, lv_pct(100));
    char o[128];
    int n = 0, at = 0;
    for (int i = 0; i < 24; i++) n += snprintf(o + n, sizeof o - (size_t)n, "%s%02d", i ? "\n" : "", i);
    lv_obj_t *row = agu_box(p, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 20, 0);
    SH.rh = wheel(row, o, minutes / 60 % 24);
    agu_label(row, ":", aos_font_large, AOS_C_TEXT);
    /* every five minutes, and the one it has when it is another */
    SH.nmins = 0;
    n = 0;
    for (int m = 0; m < 60; m++) {
        if (m % 5 && m != minutes % 60) continue;
        if (m == minutes % 60) at = SH.nmins;
        n += snprintf(o + n, sizeof o - (size_t)n, "%s%02d", SH.nmins ? "\n" : "", m);
        SH.mins[SH.nmins++] = (uint8_t)m;
    }
    SH.rm = wheel(row, o, at);
    lv_obj_t *b = agu_btn(p, NULL, _("Listo"), AOS_C_ACCENT, time_ok_cb, NULL);
    lv_obj_set_width(b, lv_pct(100));
}

/* ---- words ------------------------------------------------------------------------------------------- */

const char *agd_wd_name(int wd)
{
    static const char *const N[7] = { N_("lunes"), N_("martes"), N_("miércoles"), N_("jueves"), N_("viernes"), N_("sábado"), N_("domingo") };
    return _(N[wd % 7]);
}

const char *agd_wd_short(int wd)
{
    static const char *const N[7] = { N_("lun"), N_("mar"), N_("mié"), N_("jue"), N_("vie"), N_("sáb"), N_("dom") };
    return _(N[wd % 7]);
}

const char *agd_wd_letter(int wd)
{
    static const char *const N[7] = { NC_("letra", "L"), NC_("letra", "Ma"), NC_("letra", "Mi"), NC_("letra", "J"), NC_("letra", "V"), NC_("letra", "S"), NC_("letra", "D") };
    return C_("letra", N[wd % 7]);
}

const char *agd_month(int m)
{
    static const char *const N[12] = { N_("enero"), N_("febrero"), N_("marzo"), N_("abril"), N_("mayo"), N_("junio"), N_("julio"), N_("agosto"),
                                       N_("septiembre"), N_("octubre"), N_("noviembre"), N_("diciembre") };
    return _(N[(m + 11) % 12]);
}

static const char *month_short(int m)
{
    static const char *const N[12] = { NC_("mes", "ene"), NC_("mes", "feb"), NC_("mes", "mar"), NC_("mes", "abr"), NC_("mes", "may"), NC_("mes", "jun"),
                                       NC_("mes", "jul"), NC_("mes", "ago"), NC_("mes", "sep"), NC_("mes", "oct"), NC_("mes", "nov"), NC_("mes", "dic") };
    return C_("mes", N[(m + 11) % 12]);
}

void agd_ui_capital(char *s)
{
    unsigned char *p = (unsigned char *)s;
    if (*p >= 'a' && *p <= 'z') *p -= 32;
    else if (*p == 0xC3 && p[1] >= 0xA0 && p[1] != 0xB7) p[1] -= 0x20;
}

void agd_ui_fmt(char *out, size_t n, const char *t, int32_t day)
{
    int y, m, d;
    agd_civil(day, &y, &m, &d);
    size_t k = 0;
    while (*t && k + 1 < n) {
        if (t[0] == '{' && t[1] && t[2] == '}') {
            char v[40];
            switch (t[1]) {
            case 'D': agd_copy(v, sizeof v, agd_wd_name(agd_wday(day))); break;
            case 'S': agd_copy(v, sizeof v, agd_wd_short(agd_wday(day))); break;
            case 'm': agd_copy(v, sizeof v, agd_month(m)); break;
            case 's': agd_copy(v, sizeof v, month_short(m)); break;
            case 'd': snprintf(v, sizeof v, "%d", d); break;
            case 'n': snprintf(v, sizeof v, "%d", m); break;
            case 'y': snprintf(v, sizeof v, "%d", y); break;
            default: v[0] = 0;
            }
            agd_copy(out + k, n - k, v);
            k += strlen(out + k);
            t += 3;
        } else
            out[k++] = *t++;
    }
    out[k] = 0;
}

void agd_ui_day(char *out, size_t n, int32_t day, int32_t today)
{
    int y, y0;
    if (day == today) agd_copy(out, n, _("hoy"));
    else if (day == today + 1) agd_copy(out, n, _("mañana"));
    else if (day == today - 1) agd_copy(out, n, _("ayer"));
    else {
        agd_civil(day, &y, NULL, NULL);
        agd_civil(today, &y0, NULL, NULL);
        agd_ui_fmt(out, n, y == y0 ? _("{D} {d} de {m}") : _("{D} {d} de {m} de {y}"), day);
    }
}

void agd_ui_hour(char *out, size_t n, int64_t wall)
{
    int s = agd_sec_of(wall);
    snprintf(out, n, "%02d:%02d", s / 3600, s / 60 % 60);
}

int agd_rule_shape(const agd_rule_t *r, const agd_dt_t *start)
{
    static const uint8_t none[8];
    int m, d;
    agd_civil(agd_day_of(start->wall), NULL, &m, &d);
    if (r->freq < AGD_F_DAY || r->nbyyday || r->nbyweek || r->nbypos || r->byhour || memcmp(r->bymin, none, 8) || memcmp(r->bysec, none, 8)) return AGR_SPECIAL;
    if (r->bymonth && !(r->freq == AGD_F_YEAR && r->bymonth == 1u << m)) return AGR_SPECIAL;
    if (r->freq == AGD_F_MONTH && r->nbyday == 1 && r->byday[0].ord && r->byday[0].ord >= -1 && r->byday[0].ord <= 5 && !r->bymday && !r->bymday_neg) return AGR_NTH;
    if (r->freq == AGD_F_MONTH && !r->nbyday && !r->bymday && r->bymday_neg == 1u << 1) return AGR_LAST;
    if (r->bymday_neg || (r->bymday && (r->freq < AGD_F_MONTH || r->bymday != 1u << d))) return AGR_SPECIAL;
    if (r->nbyday) {
        if (r->freq != AGD_F_WEEK) return AGR_SPECIAL;
        for (int i = 0; i < r->nbyday; i++) if (r->byday[i].ord) return AGR_SPECIAL;
    }
    return AGR_PLAIN;
}

void agd_ui_rule(char *out, size_t n, const agd_rule_t *r, const agd_dt_t *start)
{
    static const char *const NTH[7] = { N_("el último %s"), "", N_("el primer %s"), N_("el segundo %s"), N_("el tercer %s"), N_("el cuarto %s"), N_("el quinto %s") };
    int shape = agd_rule_shape(r, start), k = r->interval;
    char t[96], x[64];
    if (shape == AGR_SPECIAL) agd_copy(out, n, _("repetición especial"));
    else {
        switch (r->freq) {
        case AGD_F_DAY: k > 1 ? snprintf(out, n, _("cada %d días"), k) : snprintf(out, n, "%s", _("todos los días")); break;
        case AGD_F_WEEK: k > 1 ? snprintf(out, n, _("cada %d semanas"), k) : snprintf(out, n, "%s", _("todas las semanas")); break;
        case AGD_F_MONTH: k > 1 ? snprintf(out, n, _("cada %d meses"), k) : snprintf(out, n, "%s", _("todos los meses")); break;
        default: k > 1 ? snprintf(out, n, _("cada %d años"), k) : snprintf(out, n, "%s", _("todos los años")); break;
        }
        t[0] = 0;
        if (r->freq == AGD_F_WEEK && r->nbyday) {
            unsigned set = 0;
            for (int i = 0; i < r->nbyday; i++) set |= 1u << r->byday[i].wd;
            if (set == 0x1F) agd_copy(t, sizeof t, _("de lunes a viernes"));
            else
                for (int i = 0; i < 7; i++)
                    if (set >> i & 1) {
                        size_t l = strlen(t);
                        snprintf(t + l, sizeof t - l, "%s%s", l ? ", " : "", agd_wd_short(i));
                    }
        } else if (shape == AGR_NTH) {
            snprintf(x, sizeof x, "%s", agd_wd_name(r->byday[0].wd));
            snprintf(t, sizeof t, _(NTH[r->byday[0].ord + 1]), x);
        } else if (shape == AGR_LAST)
            agd_copy(t, sizeof t, _("el último día"));
        else if (r->freq == AGD_F_MONTH) {
            int d;
            agd_civil(agd_day_of(start->wall), NULL, NULL, &d);
            snprintf(t, sizeof t, _("el día %d"), d);
        }
        size_t l = strlen(out);
        if (t[0] && l < n) snprintf(out + l, n - l, ": %s", t);
    }
    size_t l = strlen(out);
    if (l + 1 >= n) return;
    if (r->until.kind != AGD_T_NONE) {
        agd_ui_fmt(x, sizeof x, _("hasta el {d}/{n}/{y}"), agd_day_of(r->until.kind == AGD_T_UTC ? agd_local(r->until.wall) : r->until.wall));
        snprintf(out + l, n - l, ", %s", x);
    } else if (r->count) {
        snprintf(x, sizeof x, _("%d veces"), (int)r->count);
        snprintf(out + l, n - l, ", %s", x);
    }
}

void agd_ui_alarm(char *out, size_t n, const agd_alarm_t *a, bool allday)
{
    char h[16], d[64];
    if (a->is_abs) {
        int64_t w = agd_local(a->at);
        agd_ui_hour(h, sizeof h, w);
        agd_ui_fmt(d, sizeof d, _("{S} {d} de {s}"), agd_day_of(w));
        snprintf(out, n, "%s, %s", d, h);
        return;
    }
    if (allday) {
        int days = -agd_day_of(a->off);
        agd_ui_hour(h, sizeof h, a->off);
        if (days <= 0) snprintf(out, n, _("El mismo día, %s"), h);
        else if (days == 1) snprintf(out, n, _("El día anterior, %s"), h);
        else if (days == 7) snprintf(out, n, _("Una semana antes, %s"), h);
        else snprintf(out, n, _("%d días antes, %s"), days, h);
        return;
    }
    int m = -a->off / 60;
    if (a->from_end) agd_copy(out, n, m == 0 ? _("Al terminar") : _("Según el final"));
    else if (m == 0) agd_copy(out, n, _("A la hora"));
    else if (m < 0) snprintf(out, n, _("%d minutos después"), -m);
    else if (m % 1440 == 0) m == 1440 ? snprintf(out, n, "%s", _("1 día antes")) : snprintf(out, n, _("%d días antes"), m / 1440);
    else if (m % 60 == 0) m == 60 ? snprintf(out, n, "%s", _("1 hora antes")) : snprintf(out, n, _("%d horas antes"), m / 60);
    else snprintf(out, n, _("%d minutos antes"), m);
}

void agd_ui_sub(char *out, size_t n, const agd_cal_t *c)
{
    char h[16], d[80];
    if (agd_sub_updating(c)) {
        agd_copy(out, n, aos_hal_net_state() == AOS_NET_CONNECTED ? _("Actualizando...") : _("Esperando la red"));
        return;
    }
    switch (c->err) {
    case AGD_SUB_OK: break;
    case AGD_SUB_NET: agd_copy(out, n, _("No se pudo llegar al servidor")); return;
    case AGD_SUB_HTTP:
        if (c->err_code == 401 || c->err_code == 403 || c->err_code == 404 || c->err_code == 410)
            snprintf(out, n, _("El servidor ya no da esa dirección (%d). Puede que la hayan cambiado."), c->err_code);
        else snprintf(out, n, _("El servidor contestó con un error (%d)"), c->err_code);
        return;
    case AGD_SUB_NOTCAL: agd_copy(out, n, _("Lo que hay en esa dirección no es un calendario")); return;
    case AGD_SUB_CUT: agd_copy(out, n, _("El calendario llegó cortado: quedó el anterior")); return;
    case AGD_SUB_BIG: agd_copy(out, n, _("Es demasiado grande (más de 8 MB)")); return;
    case AGD_SUB_NOURL: agd_copy(out, n, _("Falta la dirección: volvé a agregarlo")); return;
    default: agd_copy(out, n, _("No se pudo guardar en la tarjeta")); return;
    }
    if (!c->last_ok) {
        agd_copy(out, n, _("Todavía no se actualizó"));
        return;
    }
    int64_t w = agd_local(c->last_ok);
    agd_ui_day(d, sizeof d, agd_day_of(w), agd_today());
    agd_ui_hour(h, sizeof h, w);
    snprintf(out, n, _("Actualizado %s, %s"), d, h);
}

/* ---- the main screen ------------------------------------------------------------------------------------- */

static const char *const TAB_ICON[AGT_N] = { AOS_SYM_CALENDAR_TODAY, AOS_SYM_VIEW_GRID_OUTLINE, AOS_SYM_CALENDAR, AOS_SYM_CHECK, AOS_SYM_STAR };

static void tab_cb(lv_event_t *e)
{
    int t = (int)(intptr_t)lv_event_get_user_data(e);
    if (t == AU.tab) {                  /* again: back to today */
        AU.day = agd_today();
        AU.scroll[t] = 0;
        AU.week_y = -1;
    }
    agu_home(t);
}

static void today_cb(lv_event_t *e)
{
    (void)e;
    AU.day = agd_today();
    AU.week_y = -1;
    agu_rebuild();
}

static void step_cb(lv_event_t *e)
{
    agd_view_step((int)(intptr_t)lv_event_get_user_data(e));
    agu_rebuild();
}

static void add_cb(lv_event_t *e)
{
    (void)e;
    if (AU.tab == AGT_TASKS) agd_task_new(0);
    else if (AU.tab == AGT_BDAYS) agd_bday_new();
    else agd_event_new(AU.tab == AGT_TODAY ? agd_today() : AU.day, -2);
}

static void gear_cb(lv_event_t *e) { (void)e; agu_go(AGS_SETTINGS); }
static void search_cb(lv_event_t *e) { (void)e; AU.query[0] = 0; agu_go(AGS_SEARCH); }

static void swipe_cb(lv_event_t *e)
{
    (void)e;
    if (AU.tab != AGT_WEEK && AU.tab != AGT_MONTH) return;
    lv_indev_t *in = lv_indev_active();
    lv_dir_t d = lv_indev_get_gesture_dir(in);
    if (d != LV_DIR_LEFT && d != LV_DIR_RIGHT) return;
    lv_indev_wait_release(in);          /* the release is not a tap on a day */
    agd_view_step(d == LV_DIR_LEFT ? 1 : -1);
    agu_rebuild();
}

static void main_build(lv_obj_t *page)
{
    const char *const NAME[AGT_N] = { _("Hoy"), _("Semana"), _("Mes"), _("Tareas"), _("Cumples") };
    int32_t rail = AU.land ? 124 : 0, tabs = AU.land ? 0 : 112;
    int32_t w = AU.W - rail, h = AU.H - tabs;
    char t[96];
    lv_obj_add_event_cb(page, swipe_cb, LV_EVENT_GESTURE, NULL);
    lv_obj_add_flag(page, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(page, LV_OBJ_FLAG_GESTURE_BUBBLE);       /* or the screen gets it, not the page */

    lv_obj_t *head = agu_box(page, w, AGU_BAR_H);
    lv_obj_set_pos(head, rail, 0);
    lv_obj_t *r = agu_box(head, LV_SIZE_CONTENT, 80);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    bool dated = AU.tab == AGT_WEEK || AU.tab == AGT_MONTH;
    if (dated) {
        agu_icon(r, AOS_SYM_CHEVRON_LEFT, step_cb, (void *)(intptr_t)-1);
        agu_icon(r, AOS_SYM_CALENDAR_TODAY, today_cb, NULL);
        agu_icon(r, AOS_SYM_CHEVRON_RIGHT, step_cb, (void *)(intptr_t)1);
    } else {
        agu_icon(r, AOS_SYM_MAGNIFY, search_cb, NULL);
        agu_icon(r, AOS_SYM_COG, gear_cb, NULL);
    }
    agu_icon(r, AOS_SYM_PLUS, add_cb, NULL);
    lv_obj_align(r, LV_ALIGN_RIGHT_MID, -12, 0);
    lv_obj_t *tl = agu_text(head, agd_view_title(AU.tab, t, sizeof t), aos_font_title, AOS_C_TEXT, w - AOS_UI_PAD - 76 * (dated ? 4 : 3) - 24);
    lv_obj_align(tl, LV_ALIGN_LEFT_MID, AOS_UI_PAD, 0);

    lv_obj_t *body = agu_box(page, w, h - AGU_BAR_H);
    lv_obj_set_pos(body, rail, AGU_BAR_H);
    if (AG.loading) lv_obj_center(agu_label(body, _("Abriendo..."), aos_font_body, AOS_C_DIM));
    else {
        switch (AU.tab) {
        case AGT_TODAY: agd_view_today(body); break;
        case AGT_WEEK: agd_view_week(body); break;
        case AGT_MONTH: agd_view_month(body); break;
        case AGT_TASKS: agd_view_tasks(body); break;
        default: agd_view_bdays(body); break;
        }
    }

    lv_obj_t *bar = agu_box(page, AU.land ? rail : AU.W, AU.land ? AU.H : tabs);
    lv_obj_set_pos(bar, 0, AU.land ? 0 : AU.H - tabs);
    lv_obj_set_style_bg_color(bar, lv_color_hex(0x101012), 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_flex_flow(bar, AU.land ? LV_FLEX_FLOW_COLUMN : LV_FLEX_FLOW_ROW);
    for (int i = 0; i < AGT_N; i++) {
        lv_obj_t *b = agu_box(bar, AU.land ? rail : AU.W / AGT_N, AU.land ? AU.H / AGT_N : tabs);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_opa(b, LV_OPA_50, LV_STATE_PRESSED);
        lv_obj_add_event_cb(b, tab_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_color_t c = i == AU.tab ? AOS_C_ACCENT : AOS_C_DIM;
        lv_obj_align(agu_label(b, TAB_ICON[i], &aos_sym_28, c), LV_ALIGN_CENTER, 0, -16);
        lv_obj_align(agu_label(b, NAME[i], aos_font_caption, c), LV_ALIGN_CENTER, 0, 20);
    }
}

/* ---- navigation --------------------------------------------------------------------------------------------- */

int agu_top(void) { return AU.depth ? AU.stack[AU.depth - 1] : AGS_MAIN; }

static bool editing(void)
{
    int t = agu_top();
    return t == AGS_EVENT || t == AGS_REPEAT || t == AGS_TASK || t == AGS_BDAY || t == AGS_SUB || (t == AGS_CAL && !AU.cal);
}

void agu_rebuild(void)
{
    if (!AU.root || AU.hidden) return;
    memset(&KB, 0, sizeof KB);
    if (SH.ov) lv_obj_delete_async(SH.ov);
    sheet_forget();
    lv_async_call_cancel(day_redo, NULL);
    lv_obj_update_layout(AU.root);
    AU.W = lv_obj_get_width(AU.root);
    AU.H = lv_obj_get_height(AU.root);
    AU.land = AU.W > AU.H;
    AU.ver = AG.ver;
    AU.sver = AG.sver;
    AU.day_seen = agd_today();
    /* the same page again keeps its place */
    int of = agu_top() * 16 + AU.depth;
    int32_t y = AU.page && AU.body && AU.body_of == of ? lv_obj_get_scroll_y(AU.body) : 0;
    AU.body = NULL;
    AU.body_of = of;
    /* the old page is deleted later: what called this is often in it */
    if (AU.page) {
        lv_obj_add_flag(AU.page, LV_OBJ_FLAG_HIDDEN);
        lv_obj_delete_async(AU.page);
    }
    lv_obj_t *p = AU.page = agu_box(AU.root, AU.W, AU.H);
    lv_obj_set_style_bg_color(p, AOS_C_BG, 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    switch (agu_top()) {
    case AGS_MAIN: main_build(p); break;
    case AGS_DETAIL: agd_detail_build(p); break;
    case AGS_EVENT: agd_event_build(p); break;
    case AGS_REPEAT: agd_repeat_build(p); break;
    case AGS_TASK: agd_task_build(p); break;
    case AGS_BDAY: agd_bday_build(p); break;
    case AGS_SETTINGS: agd_settings_build(p); break;
    case AGS_CALS: agd_cals_build(p); break;
    case AGS_CAL: agd_cal_build(p); break;
    case AGS_SUB: agd_sub_build(p); break;
    case AGS_REMIND: agd_remind_build(p); break;
    case AGS_FILES: agd_files_build(p); break;
    case AGS_SEARCH: agd_search_build(p); break;
    }
    if (y > 0 && AU.body) {
        lv_obj_update_layout(AU.body);
        lv_obj_scroll_to_y(AU.body, y, LV_ANIM_OFF);
    }
}

void agu_go(int screen)
{
    if (AU.depth < (int)(sizeof AU.stack / sizeof *AU.stack)) AU.stack[AU.depth++] = screen;
    agu_rebuild();
}

void agu_pop(void)
{
    if (AU.depth > 1) AU.depth--;
    agu_rebuild();
}

void agu_home(int tab)
{
    AU.depth = 1;
    AU.stack[0] = AGS_MAIN;
    AU.tab = tab;
    if (AG.view != tab) {
        AG.view = tab;
        agd_cfg_touch();
    }
    agu_rebuild();
}

/* ---- life ------------------------------------------------------------------------------------------------------- */

void agd_ui_create(lv_obj_t *root)
{
    memset(&AU, 0, sizeof AU);
    AU.root = root;
    AU.hidden = true;                   /* nothing is built until show(): the board may have started us */
    AU.depth = 1;
    AU.tab = -1;
    AU.week_y = -1;
    AU.badge = -1;
    lv_obj_set_style_bg_color(root, AOS_C_BG, 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
}

void agd_ui_destroy(void)
{
    sheet_forget();
    lv_async_call_cancel(day_redo, NULL);
    memset(&KB, 0, sizeof KB);
    if (AU.root) lv_obj_clean(AU.root);         /* with what delete_async left for later */
    agd_edit_free();
    AU.root = AU.page = NULL;
}

void agd_ui_resize(lv_obj_t *root)
{
    sheet_forget();
    lv_obj_clean(root);
    AU.root = root;
    AU.page = AU.body = NULL;
    AU.week_y = -1;
    agu_rebuild();
}

void agd_ui_shown(bool shown)
{
    AU.hidden = !shown;
    if (!shown) {
        agu_kb_hide();
        return;
    }
    int32_t today = agd_today();
    if (AU.tab < 0) {
        AU.tab = AG.view >= 0 && AG.view < AGT_N ? AG.view : AGT_TODAY;
        AU.day = today;
    } else if (today != AU.day_seen && AU.depth == 1)
        AU.day = today;                 /* opened on another day: today, not where it was left */
    agu_rebuild();
}

static void ring_pick(int i, void *ud)
{
    (void)ud;
    static const int16_t MIN[4] = { 5, 15, 60, -1 };
    const agd_ring_t *r = agd_remind_ringing();
    if (!r) return;
    if (i < 4) {
        agd_ring_t c = *r;
        agd_remind_snooze(&c, MIN[i]);
        aos_ui_toast(_("Pospuesto"), 1500);
        return;
    }
    if (i == 4) {
        agd_cal_t *c;
        agd_ev_t *e;
        if (agd_find(r->uh, r->fh, r->wall, &c, &e)) {
            int64_t w = r->wall;
            agd_remind_ack();
            if (!editing()) agd_detail_open(c, e, w);
            return;
        }
    }
    agd_remind_ack();
}

/* It rang with the app in front: here, with what can be done */
static void ring_sheet(void)
{
    const agd_ring_t *r = agd_remind_ringing();
    if (!r) return;
    static uint32_t seen;
    uint32_t id = r->uh ^ (uint32_t)r->at;
    if (id == seen || agu_sheet_is() || SH.pending || agu_kb_is()) return;
    seen = id;
    char t[160], h[16];
    agd_ui_hour(h, sizeof h, agd_local(r->t0));
    snprintf(t, sizeof t, "%s%s%s", r->allday ? "" : h, r->allday ? "" : "  ", r->title[0] ? r->title : _("Sin título"));
    const char *const items[6] = { _("Posponer 5 minutos"), _("Posponer 15 minutos"), _("Posponer 1 hora"), _("Posponer hasta mañana"), _("Ver"), _("Listo") };
    agu_sheet(t, items, 6, -1, ring_pick, NULL);
}

void agd_ui_tick(void)
{
    /* the icon's number: what is due by today and not done */
    if (!AG.loading && (AU.badge_ver != AG.ver || AU.badge_day != agd_today() || AU.badge < 0)) {
        AU.badge_ver = AG.ver;
        AU.badge_day = agd_today();
        int n = 0;
        for (int i = 0; i < AG.n; i++)
            for (int k = 0; k < AG.c[i]->n; k++) {
                const agd_ev_t *e = AG.c[i]->ev[k];
                if (e->type != AGD_TODO || e->flags & (AGD_FL_DONE | AGD_FL_CANCELLED) || AG.c[i]->sub) continue;
                int64_t due = agd_todo_due(e, NULL);
                if (due != AGD_FOREVER && agd_day_of(agd_local(due)) <= AU.badge_day) n++;
            }
        if (n != AU.badge) aos_ui_set_badge(AGD_APP_ID, n);
        AU.badge = n;
    }
    if (AU.hidden || !AU.root) return;
    if (AU.arg[0] && !AG.loading) {
        char a[200];
        agd_copy(a, sizeof a, AU.arg);
        AU.arg[0] = 0;
        agd_ui_open_arg(a);
    }
    agd_import_tick();
    /* what changed by itself: a subscription, the day. Not under a finger,
     * a sheet or the keyboard. */
    int top = agu_top();
    bool same = AU.ver == AG.ver && AU.day_seen == agd_today() && (AU.sver == AG.sver || (top != AGS_CALS && top != AGS_CAL));
    if (same && !AG.loading) ring_sheet();
    if (same || editing() || agu_sheet_is() || SH.pending || agu_kb_is()) {
        if (!same && editing()) ring_sheet();       /* a form stays as it is, and it rings over it */
        return;
    }
    for (lv_indev_t *in = lv_indev_get_next(NULL); in; in = lv_indev_get_next(in))
        if (lv_indev_get_state(in) == LV_INDEV_STATE_PRESSED) return;
    if (AU.day == AU.day_seen && AU.day_seen != agd_today()) AU.day = agd_today();
    agu_rebuild();
}

bool agd_ui_back(void)
{
    if (agu_sheet_is()) {
        agu_sheet_close();
        return true;
    }
    if (agu_kb_is()) {
        agu_kb_hide();
        return true;
    }
    int t = agu_top();
    if (editing() && agd_edit_back()) return true;
    if (t == AGS_FILES && agd_files_back()) return true;
    if (AU.depth > 1) {
        agu_pop();
        return true;
    }
    if (AU.tab != AGT_TODAY && AU.tab >= 0) {
        agu_home(AGT_TODAY);
        return true;
    }
    return false;
}

/* A notice touched ("e|..."), the missed ones, or a file from Archivos */
void agd_ui_open_arg(const char *arg)
{
    uint32_t uh, fh;
    int64_t wall;
    agd_cal_t *c;
    agd_ev_t *e;
    if (AG.loading) {                   /* opened by it: when the files are in */
        agd_copy(AU.arg, sizeof AU.arg, arg);
        return;
    }
    if (editing()) return;              /* something half written stays */
    if (strchr(arg, '/')) {
        agd_import_start(arg);
        AU.depth = 1;
        agu_go(AGS_FILES);
    } else if (!strcmp(arg, "missed")) {
        AU.depth = 1;
        agu_go(AGS_REMIND);
    } else if (agd_arg_parse(arg, &uh, &fh, &wall) && agd_find(uh, fh, wall, &c, &e)) {
        AU.depth = 1;
        const agd_ring_t *r = agd_remind_ringing();
        if (r && r->uh == uh && r->wall == wall) agd_remind_ack();      /* its page has what the sheet offers */
        agd_detail_open(c, e, wall);
        AU.from_ring = true;
        agu_rebuild();
    }
}
