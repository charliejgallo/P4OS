/*
 * P4OS - USB analyser: for whoever builds or debugs USB devices, with the
 * board's USB host.
 *
 * Two screens:
 *
 *   the list    every device on the host, grouped by the port it hangs
 *               from (21/23, 25/27, behind a hub), with its VID:PID, maker,
 *               product, serial number, speed, class, what it says it draws
 *               against what the port gives, and what the board does with
 *               it;
 *   a device    five tabs: its descriptors as a tree with every field
 *               explained, its strings in each language it has, HID (the
 *               report descriptor taken apart and the reports live),
 *               control requests by hand with their history, and a bulk
 *               speed test for loopback test devices. A report of it goes to
 *               the card as text or JSON, for the portal's page.
 *
 * A device the system holds (keyboard, pendrive, webcam, sound, serial,
 * MIDI) is shown all the same, read-only: see usa.h.
 *
 * All USB goes through one thread (usa_io.c); the screens copy from it.
 */
#include "usa.h"

#include "aos_app.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_mono.h"
#include "aos_sys_glyphs.h"
#include "aos_text_safe.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

usa_ui_t usa_ui;

/* The USB trident, its round and square ends, over a dark lens. */
static const uint8_t USA_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER,   0,   2,   6, 56,  2,         AIC_C_TEXT, 255),    /* stem */
    AIC_RECT(AIC_CENTER,   0,  30,  18, 18,  AIC_CIRCLE, AIC_C_TEXT, 255),   /* plug end */
    AIC_RECT(AIC_CENTER,   0, -27,  13, 13,  2,         AIC_C_TEXT, 255),    /* arrow head */
    AIC_ROT(450),
    AIC_RECT(AIC_CENTER,  -9,  10,  18,  5,  2,         AIC_C_TEXT, 255),    /* left arm */
    AIC_RECT(AIC_CENTER, -16,   3,   5, 14,  2,         AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, -16,  -6,  12, 12,  AIC_CIRCLE, AIC_C_YELLOW, 255),
    AIC_RECT(AIC_CENTER,   9,   0,  18,  5,  2,         AIC_C_TEXT, 255),    /* right arm */
    AIC_RECT(AIC_CENTER,  16,  -7,   5, 14,  2,         AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER,  16, -16,  11, 11,  1,         AIC_C_YELLOW, 255),
    AIC_END
};

/* ---- widgets ---- */

lv_obj_t *usa_btn(lv_obj_t *parent, const char *glyph, const char *text, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_height(b, 72);
    lv_obj_set_style_radius(b, 20, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_bg_color(b, AOS_C_CARD2, 0);
    lv_obj_set_style_bg_color(b, AOS_C_ACCENT, LV_STATE_CHECKED);
    lv_obj_set_style_pad_hor(b, 18, 0);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(b, 8, 0);
    if (glyph) {
        lv_obj_t *g = lv_label_create(b);
        lv_obj_set_style_text_font(g, &aos_sym_28, 0);
        lv_label_set_text(g, glyph);
    }
    if (text) {
        lv_obj_t *l = lv_label_create(b);
        lv_obj_set_style_text_font(l, aos_font_small, 0);
        lv_label_set_text(l, text);
    }
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    return b;
}

lv_obj_t *usa_pill(lv_obj_t *parent, const char *text, bool on, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, LV_SIZE_CONTENT, 60);
    lv_obj_set_style_pad_hor(b, 20, 0);
    lv_obj_set_style_radius(b, 30, 0);
    lv_obj_set_style_bg_color(b, on ? AOS_C_ACCENT : AOS_C_CARD2, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    lv_obj_t *l = aos_label(b, text, aos_font_small, AOS_C_TEXT);
    lv_obj_center(l);
    aos_make_decorative(l);
    return b;
}

lv_obj_t *usa_card(lv_obj_t *parent)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_set_width(c, LV_PCT(100));
    lv_obj_set_height(c, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(c, AOS_C_CARD, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(c, 22, 0);
    lv_obj_set_style_pad_all(c, 20, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(c, 6, 0);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    return c;
}

lv_obj_t *usa_text(lv_obj_t *parent, const char *text, const lv_font_t *font, lv_color_t color)
{
    lv_obj_t *l = aos_label(parent, text, font, color);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    return l;
}

/* a column that scrolls (clickable, or the finger cannot drag it) */
lv_obj_t *usa_column(lv_obj_t *parent, int32_t w, int32_t h)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, w, h);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(c, 12, 0);
    lv_obj_set_style_pad_bottom(c, 24, 0);
    lv_obj_set_scroll_dir(c, LV_DIR_VER);
    lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return c;
}

void usa_safe(char *out, size_t cap, const char *in)
{
    aos_text_safe(out, cap, in ? in : "");
}

bool usa_finger_down(void)
{
    for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i))
        if (lv_indev_get_type(i) == LV_INDEV_TYPE_POINTER && lv_indev_get_state(i) == LV_INDEV_STATE_PRESSED) return true;
    return false;
}

/* ---- sheets ---- */

static void sheet_close_cb(lv_event_t *e) { (void)e; usa_sheet_close(); }

void usa_sheet_close(void)
{
    if (usa_ui.sheet) lv_obj_delete(usa_ui.sheet);
    usa_ui.sheet = NULL;
}

lv_obj_t *usa_sheet_open(const char *title)
{
    usa_sheet_close();
    usa_ui.sheet = lv_obj_create(usa_ui.root);
    lv_obj_remove_style_all(usa_ui.sheet);
    lv_obj_set_size(usa_ui.sheet, usa_ui.W, usa_ui.H);
    lv_obj_set_style_bg_color(usa_ui.sheet, lv_color_hex(0x101318), 0);
    lv_obj_set_style_bg_opa(usa_ui.sheet, LV_OPA_COVER, 0);
    lv_obj_add_flag(usa_ui.sheet, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(usa_ui.sheet, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *t = aos_label(usa_ui.sheet, title, aos_font_title, AOS_C_TEXT);
    lv_obj_set_width(t, usa_ui.W - 2 * AOS_UI_PAD - 100);
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(t, LV_ALIGN_TOP_LEFT, AOS_UI_PAD, 22);
    lv_obj_t *x = usa_btn(usa_ui.sheet, AOS_SYM_CLOSE, NULL, sheet_close_cb, NULL);
    lv_obj_set_width(x, 80);
    lv_obj_align(x, LV_ALIGN_TOP_RIGHT, -AOS_UI_PAD, 10);

    lv_obj_t *body = usa_column(usa_ui.sheet, usa_ui.W, usa_ui.H - 96);
    lv_obj_set_pos(body, 0, 96);
    lv_obj_set_style_pad_hor(body, AOS_UI_PAD, 0);
    lv_obj_set_style_pad_row(body, 14, 0);
    return body;
}

/* a hex value on a pad of its own: 0-F, delete, done */
static struct {
    uint32_t v;
    int digits;
    lv_obj_t *show;
    void (*done)(uint32_t, void *);
    void *ud;
} s_hex;

static void hex_show(void)
{
    char b[16];
    snprintf(b, sizeof b, s_hex.digits <= 2 ? "0x%02X" : "0x%04X", (unsigned)(s_hex.v & 0xFFFF));
    lv_label_set_text(s_hex.show, b);
}

static void hex_done_async(void *arg)
{
    (void)arg;
    void (*done)(uint32_t, void *) = s_hex.done;
    uint32_t v = s_hex.v;
    void *ud = s_hex.ud;
    usa_sheet_close();
    if (done) done(v, ud);
}

static void hex_cb(lv_event_t *e)
{
    lv_obj_t *m = lv_event_get_target(e);
    uint32_t id = lv_buttonmatrix_get_selected_button(m);
    if (id == LV_BUTTONMATRIX_BUTTON_NONE) return;
    const char *t = lv_buttonmatrix_get_button_text(m, id);
    if (!t) return;
    uint32_t mask = s_hex.digits >= 8 ? 0xFFFFFFFFu : (1u << (4 * s_hex.digits)) - 1;
    if (t[0] && !t[1] && ((t[0] >= '0' && t[0] <= '9') || (t[0] >= 'A' && t[0] <= 'F'))) {
        uint32_t d = (uint32_t)(t[0] <= '9' ? t[0] - '0' : t[0] - 'A' + 10);
        s_hex.v = ((s_hex.v << 4) | d) & mask;
    } else if (id == 16) s_hex.v >>= 4;
    else if (id == 17) s_hex.v = 0;
    else if (id == 18) {
        /* the pad goes with the sheet: after this event */
        lv_async_call(hex_done_async, NULL);
        return;
    }
    hex_show();
}

void usa_hexpad(const char *title, uint32_t value, int digits, void (*done)(uint32_t v, void *ud), void *ud)
{
    static const char *map[25];
    static const char *const K[] = { "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "A", "B", "C", "D", "E", "F" };
    int k = 0;
    for (int i = 0; i < 16; i++) {
        map[k++] = K[i];
        if (i % 4 == 3) map[k++] = "\n";
    }
    map[k++] = _("Borrar");
    map[k++] = "0x0";
    map[k++] = _("Listo");
    map[k] = "";
    lv_obj_t *body = usa_sheet_open(title);
    s_hex.v = value;
    s_hex.digits = digits;
    s_hex.done = done;
    s_hex.ud = ud;
    s_hex.show = aos_label(body, "", &aos_mono_22, AOS_C_TEXT);
    lv_obj_set_style_text_font(s_hex.show, aos_font_large, 0);
    hex_show();
    lv_obj_t *m = lv_buttonmatrix_create(body);
    lv_buttonmatrix_set_map(m, map);
    lv_obj_set_width(m, LV_PCT(100));
    lv_obj_set_height(m, usa_ui.land ? usa_ui.H - 96 - 120 : 620);
    lv_obj_set_style_text_font(m, aos_font_title, 0);
    lv_obj_set_style_bg_opa(m, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(m, 0, 0);
    lv_obj_set_style_pad_all(m, 0, 0);
    lv_obj_set_style_pad_gap(m, 10, 0);
    lv_obj_set_style_bg_color(m, AOS_C_CARD2, LV_PART_ITEMS);
    lv_obj_set_style_text_color(m, AOS_C_TEXT, LV_PART_ITEMS);
    lv_obj_set_style_radius(m, 18, LV_PART_ITEMS);
    lv_obj_set_style_shadow_width(m, 0, LV_PART_ITEMS);
    lv_obj_set_style_text_font(m, aos_font_body, LV_PART_ITEMS);
    lv_buttonmatrix_set_button_ctrl(m, 18, LV_BUTTONMATRIX_CTRL_CHECKED);
    lv_obj_set_style_bg_color(m, AOS_C_ACCENT, LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_add_event_cb(m, hex_cb, LV_EVENT_VALUE_CHANGED, NULL);
}

static void (*s_text_done)(const char *);
static lv_obj_t *s_text_ta;

static void text_done_async(void *arg)
{
    (void)arg;
    char v[200];
    snprintf(v, sizeof v, "%s", lv_textarea_get_text(s_text_ta));
    void (*done)(const char *) = s_text_done;
    usa_sheet_close();
    if (done) done(v);
}

static void text_cb(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_READY) lv_async_call(text_done_async, NULL);
    else if (c == LV_EVENT_CANCEL) {
        s_text_done = NULL;
        lv_async_call(text_done_async, NULL);
    }
}

void usa_text_entry(const char *title, const char *value, void (*done)(const char *))
{
    lv_obj_t *body = usa_sheet_open(title);
    s_text_done = done;
    s_text_ta = lv_textarea_create(body);
    lv_textarea_set_one_line(s_text_ta, true);
    lv_textarea_set_max_length(s_text_ta, 190);
    lv_textarea_set_text(s_text_ta, value);
    lv_obj_set_size(s_text_ta, LV_PCT(100), 88);
    lv_obj_set_style_text_font(s_text_ta, &aos_mono_22, 0);
    lv_obj_set_style_bg_color(s_text_ta, AOS_C_CARD, 0);
    lv_obj_set_style_text_color(s_text_ta, AOS_C_TEXT, 0);
    lv_obj_set_style_border_width(s_text_ta, 0, 0);
    lv_obj_set_style_radius(s_text_ta, 20, 0);
    lv_obj_set_style_pad_all(s_text_ta, 24, 0);
    usa_text(body, _("Los bytes en hexa, separados por espacios: 01 02 FF"), aos_font_caption, AOS_C_DIM);
    lv_obj_t *kb = lv_keyboard_create(usa_ui.sheet);
    lv_obj_set_size(kb, usa_ui.W, usa_ui.land ? usa_ui.H / 2 : usa_ui.H * 2 / 5);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    aos_keyboard_style(kb, aos_font_body);
    lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_TEXT_UPPER);
    lv_keyboard_set_textarea(kb, s_text_ta);
    lv_obj_add_event_cb(kb, text_cb, LV_EVENT_ALL, NULL);
}

/* ---- screens ---- */

static void rebuild(void)
{
    usa_sheet_close();
    lv_obj_clean(usa_ui.root);
    usa_ui.W = lv_obj_get_width(usa_ui.root);
    usa_ui.H = lv_obj_get_height(usa_ui.root);
    usa_ui.land = usa_ui.W > usa_ui.H;
    lv_obj_set_style_bg_color(usa_ui.root, lv_color_hex(0x0B0E12), 0);
    lv_obj_set_style_bg_opa(usa_ui.root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(usa_ui.root, LV_OBJ_FLAG_SCROLLABLE);
    if (usa_ui.in_dev) usa_dev_build(usa_ui.root);
    else usa_list_build(usa_ui.root);
}

static struct {
    bool dev;
    uint8_t addr;
    uint32_t key;
} s_go;

static void show_list_now(void)
{
    if (usa_ui.in_dev) {
        usa_io_select(0, 0);
        usa_dev_free();
    }
    usa_ui.in_dev = false;
    usa_ui.sel_addr = 0;
    usa_ui.sel_key = 0;
    rebuild();
}

static void show_device_now(uint8_t addr, uint32_t key)
{
    usa_dev_free();
    usa_ui.in_dev = true;
    usa_ui.sel_addr = addr;
    usa_ui.sel_key = key;
    usa_ui.tab = USA_TAB_DESC;
    usa_io_select(addr, key);
    rebuild();
}

/* Screens change after the event that asked for it: the card or the button
 * tapped is among what goes. */
static void go_async(void *arg)
{
    (void)arg;
    if (!usa_ui.root) return;
    if (s_go.dev) show_device_now(s_go.addr, s_go.key);
    else show_list_now();
}

void usa_show_list(void)
{
    s_go.dev = false;
    lv_async_call_cancel(go_async, NULL);
    lv_async_call(go_async, NULL);
}

void usa_show_device(uint8_t addr, uint32_t key)
{
    s_go.dev = true;
    s_go.addr = addr;
    s_go.key = key;
    lv_async_call_cancel(go_async, NULL);
    lv_async_call(go_async, NULL);
}

static void timer_cb(lv_timer_t *t)
{
    (void)t;
    if (usa_ui.in_dev) usa_dev_refresh(false);
    else usa_list_refresh(false);
}

/* ---- the app ---- */

static void *create(aos_app_t *self, lv_obj_t *root)
{
    (void)self;
    memset(&usa_ui, 0, sizeof usa_ui);
    usa_ui.root = root;
    usa_ui.txt = usa_alloc(48 * 1024);
    if (!usa_ui.txt || !usa_io_start()) {
        usa_free(usa_ui.txt);
        usa_ui.txt = NULL;
        lv_obj_center(aos_label(root, _("No hay memoria para el analizador"), aos_font_body, AOS_C_RED));
        return NULL;
    }
    rebuild();
    usa_ui.timer = lv_timer_create(timer_cb, 150, NULL);
    return &usa_ui;
}

static void destroy(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    if (usa_ui.timer) lv_timer_delete(usa_ui.timer);
    usa_ui.timer = NULL;
    /* nothing of ours may run after the .so is gone */
    lv_async_call_cancel(go_async, NULL);
    lv_async_call_cancel(text_done_async, NULL);
    lv_async_call_cancel(hex_done_async, NULL);
    lv_async_call_cancel(usa_tree_async, NULL);
    lv_async_call_cancel(usa_tab_async, NULL);
    usa_io_stop();
    usa_dev_free();
    usa_free(usa_ui.txt);
    usa_ui.txt = NULL;
    usa_ui.sheet = NULL;
    usa_ui.root = NULL;
}

static bool resize(aos_app_t *self, void *inst, lv_obj_t *root)
{
    (void)self;
    (void)inst;
    usa_ui.root = root;
    rebuild();
    return true;
}

static void show(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    if (usa_ui.timer) lv_timer_resume(usa_ui.timer);
}

static void hide(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    /* nothing reads a device in the background: the live HID and the bulk
     * test stop, and the device is let go */
    usa_io_hid(NULL);
    usa_io_bulk(false, 0, 0, 0, 0, 0, 0, 0);
    if (usa_ui.timer) lv_timer_pause(usa_ui.timer);
    if (usa_ui.in_dev) usa_dev_refresh(true);
}

static bool back(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    if (usa_ui.sheet) {
        usa_sheet_close();
        return true;
    }
    if (usa_ui.in_dev) {
        usa_show_list();
        return true;
    }
    return false;
}


static bool init(aos_app_t *app)
{
    app->desc.id       = "aos.analizador_usb";
    app->desc.name     = "Analizador USB";
    app->desc.icon     = AOS_SYM_USB;
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0x3A6FD8;
    app->desc.color_b  = 0x162E66;
    app->desc.flags    = AOS_APP_FLAG_KEEP | AOS_APP_FLAG_KEEP_AWAKE;
    app->desc.order    = 121;
    aos_icon_set_ops(app, USA_ICON, sizeof USA_ICON);

    app->create  = create;
    app->destroy = destroy;
    app->resize  = resize;
    app->show    = show;
    app->hide    = hide;
    app->back    = back;
    return true;
}

AOS_APP_ENTRY(init);
