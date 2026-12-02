/*
 * P4OS - Central MQTT: the frame of the screens (a page per tab and the tab
 * bar under it), a sheet that covers them, the keyboard of the text fields,
 * and the pieces they are made of.
 */
#include "mqx.h"

#define BAR_H_PORT 104
#define BAR_H_LAND 84

static struct {
    lv_obj_t *page, *bar;
    lv_obj_t *tabs[MQX_TABS];
    /* the sheet */
    lv_obj_t *sheet, *sheet_col;
    void (*sheet_close)(void);
    /* the keyboard */
    lv_obj_t *kb, *kb_scroller, *page_scroller;
    int32_t   kb_scroller_h;
} U;

/* ---- pieces -------------------------------------------------------------------------------- */

lv_obj_t *mqx_box(lv_obj_t *parent, int32_t w, int32_t h)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, w, h);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

lv_obj_t *mqx_card(lv_obj_t *parent, int32_t w)
{
    lv_obj_t *c = mqx_box(parent, w, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(c, AOS_C_CARD, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(c, AOS_UI_RADIUS, 0);
    lv_obj_set_style_pad_all(c, 22, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(c, 12, 0);
    return c;
}

lv_obj_t *mqx_text(lv_obj_t *parent, const char *t, const lv_font_t *f, lv_color_t c, int32_t w)
{
    lv_obj_t *l = aos_label(parent, t, f, c);
    if (w > 0) {
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_size(l, w, lv_font_get_line_height(f));
    }
    aos_make_decorative(l);
    return l;
}

lv_obj_t *mqx_wrap(lv_obj_t *parent, const char *t, const lv_font_t *f, lv_color_t c, int32_t w)
{
    lv_obj_t *l = aos_label(parent, t, f, c);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(l, w);
    aos_make_decorative(l);
    return l;
}

lv_obj_t *mqx_pill(lv_obj_t *parent, const char *glyph, const char *text, lv_color_t bg, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = mqx_box(parent, LV_SIZE_CONTENT, 80);
    lv_obj_set_style_radius(b, 40, 0);
    lv_obj_set_style_pad_hor(b, 28, 0);
    lv_obj_set_style_bg_color(b, bg, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_70, LV_STATE_PRESSED);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(b, 10, 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    if (glyph) aos_make_decorative(aos_label(b, glyph, &aos_sym_28, AOS_C_TEXT));
    if (text) aos_make_decorative(aos_label(b, text, aos_font_body, AOS_C_TEXT));
    return b;
}

void mqx_chip_paint(lv_obj_t *b, bool on)
{
    lv_obj_set_style_bg_color(b, on ? AOS_C_TEXT : AOS_C_CARD2, 0);
    lv_obj_t *l = lv_obj_get_child(b, 0);
    if (l) lv_obj_set_style_text_color(l, on ? lv_color_hex(0x1C1C1E) : AOS_C_TEXT, 0);
}

lv_obj_t *mqx_chip(lv_obj_t *parent, const char *text, bool on, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = mqx_box(parent, LV_SIZE_CONTENT, 64);
    lv_obj_set_style_radius(b, 32, 0);
    lv_obj_set_style_pad_hor(b, 22, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    lv_obj_t *l = aos_label(b, text, aos_font_small, AOS_C_TEXT);
    lv_obj_center(l);
    aos_make_decorative(l);
    mqx_chip_paint(b, on);
    return b;
}

lv_obj_t *mqx_round(lv_obj_t *parent, const char *glyph, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = mqx_box(parent, 72, 72);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, AOS_C_CARD2, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x48484A), LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(b, 8);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    lv_obj_t *l = aos_label(b, glyph, &aos_sym_28, AOS_C_TEXT);
    lv_obj_center(l);
    aos_make_decorative(l);
    return b;
}

lv_obj_t *mqx_col(lv_obj_t *parent, int32_t w, int32_t h)
{
    lv_obj_t *c = mqx_box(parent, w, h);
    lv_obj_add_flag(c, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(c, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(c, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(c, 16, 0);
    lv_obj_set_style_pad_hor(c, AOS_UI_PAD, 0);
    lv_obj_set_style_pad_bottom(c, 32, 0);
    return c;
}

lv_obj_t *mqx_row(lv_obj_t *parent, int32_t w, int32_t h)
{
    lv_obj_t *r = mqx_box(parent, w, h);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(r, 14, 0);
    return r;
}

lv_obj_t *mqx_switch(lv_obj_t *parent, bool on, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *sw = lv_switch_create(parent);
    lv_obj_set_size(sw, 96, 54);
    lv_obj_set_ext_click_area(sw, 16);
    if (on) lv_obj_add_state(sw, LV_STATE_CHECKED);
    if (cb) lv_obj_add_event_cb(sw, cb, LV_EVENT_VALUE_CHANGED, ud);
    return sw;
}

lv_obj_t *mqx_dot(lv_obj_t *parent, int32_t d, lv_color_t c)
{
    lv_obj_t *o = mqx_box(parent, d, d);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(o, c, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    aos_make_decorative(o);
    return o;
}

lv_color_t mqx_state_color(int st)
{
    switch (st) {
    case MQX_L_UP:         return AOS_C_GREEN;
    case MQX_L_CONNECTING:
    case MQX_L_NONET:      return AOS_C_YELLOW;
    case MQX_L_OFF:        return AOS_C_DIM;
    default:               return AOS_C_RED;
    }
}

void mqx_set_text(lv_obj_t *l, const char *t)
{
    if (!l) return;
    const char *cur = lv_label_get_text(l);
    if (!cur || strcmp(cur, t)) lv_label_set_text(l, t);
}

bool mqx_finger_down(void)
{
    for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i))
        if (lv_indev_get_type(i) == LV_INDEV_TYPE_POINTER && lv_indev_get_state(i) == LV_INDEV_STATE_PRESSED)
            return true;
    return false;
}

/* ---- the keyboard ---------------------------------------------------------------------------- */

static void kb_close_async(void *p)
{
    (void)p;
    mqx_kb_hide();
}

static void kb_cb(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    /* never in the keyboard's own event: it goes on using itself after sending it */
    if (c == LV_EVENT_READY || c == LV_EVENT_CANCEL) lv_async_call(kb_close_async, NULL);
}

void mqx_kb_hide(void)
{
    if (!U.kb || lv_obj_has_flag(U.kb, LV_OBJ_FLAG_HIDDEN)) return;
    lv_obj_add_flag(U.kb, LV_OBJ_FLAG_HIDDEN);
    lv_keyboard_set_textarea(U.kb, NULL);
    if (U.kb_scroller) lv_obj_set_height(U.kb_scroller, U.kb_scroller_h);
}

bool mqx_kb_shown(void)
{
    return U.kb && !lv_obj_has_flag(U.kb, LV_OBJ_FLAG_HIDDEN);
}

void mqx_kb_forget(void)
{
    lv_async_call_cancel(kb_close_async, NULL);
    U.kb = NULL;
    U.kb_scroller = NULL;
}

void mqx_kb_attach(lv_obj_t *page, lv_obj_t *scroller)
{
    if (page != U.sheet) U.page_scroller = scroller;
    if (U.kb) lv_obj_delete(U.kb);
    U.kb = lv_keyboard_create(mqx.root);
    aos_keyboard_style(U.kb, aos_font_body);
    lv_obj_set_size(U.kb, mqx.W, mqx.land ? mqx.H * 52 / 100 : mqx.H * 34 / 100);
    lv_obj_align(U.kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_add_flag(U.kb, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(U.kb, kb_cb, LV_EVENT_ALL, NULL);
    U.kb_scroller = scroller;
    lv_obj_update_layout(scroller);
    U.kb_scroller_h = lv_obj_get_height(scroller);
}

static void ta_focus_cb(lv_event_t *e)
{
    lv_obj_t *ta = lv_event_get_target(e);
    if (!U.kb) return;
    bool num = (bool)(intptr_t)lv_event_get_user_data(e);
    lv_keyboard_set_mode(U.kb, num ? LV_KEYBOARD_MODE_NUMBER : LV_KEYBOARD_MODE_TEXT_LOWER);
    lv_keyboard_set_textarea(U.kb, ta);
    if (lv_obj_has_flag(U.kb, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_remove_flag(U.kb, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(U.kb);
        if (U.kb_scroller) {
            /* the scroller ends where the keyboard begins */
            lv_area_t a;
            lv_obj_get_coords(U.kb_scroller, &a);
            lv_area_t k;
            lv_obj_update_layout(U.kb);
            lv_obj_get_coords(U.kb, &k);
            int32_t h = k.y1 - a.y1;
            if (h < U.kb_scroller_h && h > 80) lv_obj_set_height(U.kb_scroller, h);
        }
    }
    if (U.kb_scroller) {
        lv_obj_update_layout(U.kb_scroller);
        lv_obj_scroll_to_view_recursive(ta, LV_ANIM_ON);
    }
}

lv_obj_t *mqx_field(lv_obj_t *parent, const char *label, const char *val, const char *hint, int32_t w,
                    bool one_line, bool number, bool secret)
{
    lv_obj_t *col = mqx_box(parent, w, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 6, 0);
    if (label) mqx_text(col, label, aos_font_caption, AOS_C_DIM, w);
    lv_obj_t *ta = lv_textarea_create(col);
    lv_textarea_set_one_line(ta, one_line);
    lv_obj_set_width(ta, w);
    if (!one_line) lv_obj_set_height(ta, 200);
    lv_obj_set_style_text_font(ta, one_line ? aos_font_body : &aos_mono_22, 0);
    lv_obj_set_style_bg_color(ta, AOS_C_CARD2, 0);
    lv_obj_set_style_bg_opa(ta, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(ta, 0, 0);
    lv_obj_set_style_radius(ta, 16, 0);
    lv_obj_set_style_pad_all(ta, 16, 0);
    lv_obj_set_style_text_color(ta, AOS_C_TEXT, 0);
    if (secret) lv_textarea_set_password_mode(ta, true);
    lv_textarea_set_text(ta, val ? val : "");
    if (hint) lv_textarea_set_placeholder_text(ta, hint);
    if (number) lv_textarea_set_accepted_chars(ta, "0123456789");
    lv_obj_add_event_cb(ta, ta_focus_cb, LV_EVENT_FOCUSED, (void *)(intptr_t)number);
    lv_obj_add_event_cb(ta, ta_focus_cb, LV_EVENT_CLICKED, (void *)(intptr_t)number);
    return col;
}

lv_obj_t *mqx_field_ta(lv_obj_t *field)
{
    uint32_t n = lv_obj_get_child_count(field);
    return n ? lv_obj_get_child(field, (int32_t)n - 1) : NULL;
}

/* ---- the sheet ------------------------------------------------------------------------------ */

static void sheet_back_cb(lv_event_t *e)
{
    (void)e;
    mqx_sheet_close();
}

lv_obj_t *mqx_sheet_open(const char *title, void (*on_close)(void))
{
    mqx_sheet_close();
    mqx_kb_hide();
    U.sheet = mqx_box(mqx.root, mqx.W, mqx.H);
    lv_obj_set_style_bg_color(U.sheet, AOS_C_BG, 0);
    lv_obj_set_style_bg_opa(U.sheet, LV_OPA_COVER, 0);
    lv_obj_add_flag(U.sheet, LV_OBJ_FLAG_CLICKABLE);
    U.sheet_close = on_close;
    lv_obj_t *head = mqx_row(U.sheet, mqx.W, 96);
    lv_obj_set_style_pad_hor(head, AOS_UI_PAD, 0);
    mqx_round(head, AOS_SYM_CHEVRON_LEFT, sheet_back_cb, NULL);
    lv_obj_t *t = mqx_text(head, title, aos_font_title, AOS_C_TEXT, mqx.W - 2 * AOS_UI_PAD - 90);
    (void)t;
    U.sheet_col = mqx_col(U.sheet, mqx.W, mqx.H - 96);
    lv_obj_set_y(U.sheet_col, 96);
    lv_obj_update_layout(U.sheet);
    mqx_kb_attach(U.sheet, U.sheet_col);
    return U.sheet_col;
}

lv_obj_t *mqx_sheet_page(void)
{
    return U.sheet;
}

bool mqx_sheet_open_now(void)
{
    return U.sheet != NULL;
}

bool mqx_sheet_close(void)
{
    if (!U.sheet) return false;
    void (*cb)(void) = U.sheet_close;
    U.sheet_close = NULL;
    if (U.kb) lv_obj_delete(U.kb);      /* the sheet's: a child of the root, not of the sheet */
    mqx_kb_forget();
    lv_obj_delete(U.sheet);
    U.sheet = NULL;
    U.sheet_col = NULL;
    if (cb) cb();
    /* the page's keyboard back, when it has text fields */
    if (U.page_scroller) mqx_kb_attach(U.page, U.page_scroller);
    return true;
}

/* ---- the frame ------------------------------------------------------------------------------- */

static const char *tab_glyph(int t)
{
    switch (t) {
    case MQX_TAB_TREE:   return AOS_SYM_FOLDER;
    case MQX_TAB_PUB:    return AOS_SYM_SEND;
    case MQX_TAB_BROKER: return AOS_SYM_SERVER_NETWORK;
    default:             return AOS_SYM_LAN_CONNECT;
    }
}

static const char *tab_name(int t)
{
    switch (t) {
    case MQX_TAB_TREE:   return _("Explorar");
    case MQX_TAB_PUB:    return _("Publicar");
    case MQX_TAB_BROKER: return _("Broker");
    default:             return _("Conexión");
    }
}

static void tab_cb(lv_event_t *e)
{
    int t = (int)(intptr_t)lv_event_get_user_data(e);
    if (t == mqx.tab) {
        if (t == MQX_TAB_TREE) mqx_tree_reset();
        else return;
    }
    mqx_ui_tab(t);
}

static void bar_build(void)
{
    int32_t bh = mqx.land ? BAR_H_LAND : BAR_H_PORT;
    U.bar = mqx_box(mqx.root, mqx.W, bh);
    lv_obj_align(U.bar, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_bg_color(U.bar, lv_color_hex(0x121214), 0);
    lv_obj_set_style_bg_opa(U.bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_side(U.bar, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(U.bar, 1, 0);
    lv_obj_set_style_border_color(U.bar, AOS_C_CARD2, 0);
    lv_obj_set_flex_flow(U.bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(U.bar, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    for (int t = 0; t < MQX_TABS; t++) {
        lv_obj_t *b = mqx_box(U.bar, mqx.W / MQX_TABS, bh);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, tab_cb, LV_EVENT_CLICKED, (void *)(intptr_t)t);
        lv_obj_set_flex_flow(b, mqx.land ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(b, 2, 0);
        lv_obj_set_style_pad_column(b, 10, 0);
        lv_color_t c = t == mqx.tab ? lv_color_hex(0xA78BFA) : AOS_C_DIM;
        aos_make_decorative(aos_label(b, tab_glyph(t), &aos_sym_28, c));
        aos_make_decorative(aos_label(b, tab_name(t), aos_font_caption, c));
        U.tabs[t] = b;
    }
}

void mqx_ui_build(void)
{
    if (!mqx.root) return;
    mqx_kb_forget();
    U.sheet = NULL;
    U.sheet_col = NULL;
    U.sheet_close = NULL;
    U.page_scroller = NULL;
    lv_obj_clean(mqx.root);
    mqx.W = lv_obj_get_width(mqx.root);
    mqx.H = lv_obj_get_height(mqx.root);
    mqx.land = mqx.W > mqx.H;
    lv_obj_set_style_bg_color(mqx.root, AOS_C_BG, 0);
    lv_obj_set_style_bg_opa(mqx.root, LV_OPA_COVER, 0);
    int32_t bh = mqx.land ? BAR_H_LAND : BAR_H_PORT;
    U.page = mqx_box(mqx.root, mqx.W, mqx.H - bh);
    bar_build();
    lv_obj_update_layout(mqx.root);     /* the pages read their size */
    switch (mqx.tab) {
    case MQX_TAB_TREE:   mqx_tree_build(U.page); break;
    case MQX_TAB_PUB:    mqx_pub_build(U.page); break;
    case MQX_TAB_BROKER: mqx_broker_build(U.page); break;
    default:             mqx_conn_build(U.page); break;
    }
}

void mqx_ui_tab(int tab)
{
    mqx.tab = tab;
    mqx_ui_build();
}

void mqx_ui_tick(void)
{
    if (mqx_sheet_open_now() && mqx.tab != MQX_TAB_TREE) return;
    switch (mqx.tab) {
    case MQX_TAB_TREE:   mqx_tree_tick(); break;
    case MQX_TAB_BROKER: mqx_broker_tick(); break;
    case MQX_TAB_CONN:   mqx_conn_tick(); break;
    default:             mqx_pub_tick(); break;
    }
}

bool mqx_ui_back(void)
{
    if (mqx_kb_shown()) {
        mqx_kb_hide();
        return true;
    }
    if (mqx_sheet_close()) return true;
    if (mqx.tab == MQX_TAB_TREE && mqx_tree_back()) return true;
    return false;
}
