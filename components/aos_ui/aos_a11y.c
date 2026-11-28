/*
 * P4OS - accessibility. See aos_a11y.h.
 */
#include "aos_a11y.h"
#include "aos_ui.h"
#include "aos_internal.h"
#include "aos_lock.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_hal.h"
#include "aos_sys_glyphs.h"
#include "aos_fonts.h"

#include <stdio.h>
#include <stdlib.h>

static aos_a11y_t s_a;
static bool s_read;

static void read_prefs(void)
{
    if (s_read) return;
    s_read = true;
    int32_t v;
    if (aos_hal_pref_get_i32("a11y_text", &v) && v >= 0 && v <= 2) s_a.text = (uint8_t)v;
    if (aos_hal_pref_get_i32("a11y_contrast", &v)) s_a.contrast = v != 0;
    if (aos_hal_pref_get_i32("a11y_motion", &v)) s_a.motion = v != 0;
    if (aos_hal_pref_get_i32("a11y_flash", &v)) s_a.flash = v != 0;
    if (aos_hal_pref_get_i32("a11y_button", &v)) s_a.button = v != 0;
}

void aos_a11y_get(aos_a11y_t *out) { read_prefs(); *out = s_a; }
int  aos_a11y_text(void) { read_prefs(); return s_a.text; }
bool aos_a11y_contrast(void) { read_prefs(); return s_a.contrast; }
bool aos_a11y_reduce_motion(void) { read_prefs(); return s_a.motion; }
uint32_t aos_a11y_ms(uint32_t ms) { return aos_a11y_reduce_motion() ? 0 : ms; }

lv_opa_t aos_a11y_glass(lv_opa_t normal)
{
    if (!aos_a11y_contrast()) return normal;
    int o = normal * 2 + 60;
    return (lv_opa_t)(o > 235 ? 235 : o);
}

/* the secondary grey (AOS_C_DIM in the firmware's own code): lighter with
 * more contrast */
lv_color_t aos_theme_dim(void)
{
    return lv_color_hex(aos_a11y_contrast() ? 0xD1D1D6 : 0x8E8E93);
}

/* ---- flash alerts ---- */

static lv_obj_t *s_flash;

static void flash_opa(void *o, int32_t v) { lv_obj_set_style_bg_opa(o, (lv_opa_t)v, 0); }
static void flash_done(lv_anim_t *a)
{
    (void)a;
    if (s_flash) lv_obj_delete(s_flash);
    s_flash = NULL;
}

void aos_a11y_alert(void)
{
    if (!s_a.flash || s_flash) return;
    const aos_geo_t *g = aos_ui_geo();
    s_flash = lv_obj_create(lv_layer_sys());
    lv_obj_remove_style_all(s_flash);
    lv_obj_set_size(s_flash, g->w, g->h);
    lv_obj_set_style_bg_color(s_flash, lv_color_white(), 0);
    lv_obj_remove_flag(s_flash, LV_OBJ_FLAG_CLICKABLE);
    /* two flashes, as a phone's LED alert does; not too bright for the night */
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_flash);
    lv_anim_set_exec_cb(&a, flash_opa);
    lv_anim_set_values(&a, LV_OPA_TRANSP, 200);
    lv_anim_set_duration(&a, 120);
    lv_anim_set_playback_duration(&a, 220);
    lv_anim_set_repeat_count(&a, 2);
    lv_anim_set_completed_cb(&a, flash_done);
    lv_anim_start(&a);
}

/* ---- the floating button ---- */

#define BTN       100
#define BTN_EDGE  8

static lv_obj_t *s_btn, *s_menu;
static lv_point_t s_press, s_from;
static bool s_moved;

static void menu_close(void)
{
    if (s_menu) lv_obj_delete(s_menu);
    s_menu = NULL;
}

void aos_ui_screenshot_later(void);     /* aos_ui.c */

static void act_cb(lv_event_t *e)
{
    int what = (int)(intptr_t)lv_event_get_user_data(e);
    aos_hal_activity();
    menu_close();
    switch (what) {
    case 0: aos_ui_home(); break;
    case 1: aos_ui_back(); break;
    case 2: aos_panel_open(AOS_PANEL_CONTROL); break;
    case 3: aos_panel_open(AOS_PANEL_NOTIF); break;
    case 4: aos_ui_screenshot_later(); break;
    case 5: aos_lock_now(); break;
    }
}

static void menu_bg_cb(lv_event_t *e)
{
    if (lv_event_get_target(e) == lv_event_get_current_target(e)) menu_close();
}

static void menu_open(void)
{
    menu_close();
    const aos_geo_t *g = aos_ui_geo();
    s_menu = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_menu);
    lv_obj_set_size(s_menu, g->w, g->h);
    lv_obj_set_style_bg_color(s_menu, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_menu, LV_OPA_40, 0);
    lv_obj_add_flag(s_menu, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s_menu, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_menu, menu_bg_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *p = lv_obj_create(s_menu);
    lv_obj_remove_style_all(p);
    lv_obj_set_size(p, LV_MIN(640, aos_ui_geo()->w - 40), LV_SIZE_CONTENT);
    lv_obj_center(p);
    lv_obj_set_style_bg_color(p, lv_color_hex(0x1C1C1E), 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(p, 40, 0);
    lv_obj_set_style_pad_all(p, 24, 0);
    lv_obj_set_flex_flow(p, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(p, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(p, 18, 0);
    lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    static const struct { const char *glyph, *name; } A[6] = {
        { AOS_SYM_HOME, N_("Inicio") }, { AOS_SYM_ARROW_U_LEFT_TOP, N_("Atrás") },
        { AOS_SYM_TUNE_VERTICAL, N_("Centro de control") }, { AOS_SYM_BELL, N_("Notificaciones") },
        { AOS_SYM_CELLPHONE_SCREENSHOT, N_("Captura") }, { AOS_SYM_LOCK, N_("Bloquear") },
    };
    for (int i = 0; i < 6; i++) {
        lv_obj_t *t = lv_obj_create(p);
        lv_obj_remove_style_all(t);
        lv_obj_set_size(t, 186, 160);
        lv_obj_set_style_radius(t, 28, 0);
        lv_obj_set_style_bg_color(t, lv_color_white(), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(t, LV_OPA_20, LV_STATE_PRESSED);
        lv_obj_set_flex_flow(t, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(t, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(t, 8, 0);
        lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(t, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(t, act_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *gl = aos_label(t, A[i].glyph, &aos_sym_44, lv_color_white());
        lv_obj_remove_flag(gl, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_t *l = aos_label(t, _(A[i].name), aos_font_caption, lv_color_white());
        lv_obj_set_width(l, 182);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    }
    if (s_btn) lv_obj_move_foreground(s_btn);
}

/* dragged anywhere; let go, it goes to the nearer side; a tap opens the menu */
static void btn_cb(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    lv_indev_t *in = lv_indev_active();
    if (!in) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    if (c == LV_EVENT_PRESSED) {
        s_press = p;
        s_from = (lv_point_t){ lv_obj_get_x(s_btn), lv_obj_get_y(s_btn) };
        s_moved = false;
        lv_obj_set_style_bg_opa(s_btn, LV_OPA_80, 0);
    } else if (c == LV_EVENT_PRESSING) {
        int32_t dx = p.x - s_press.x, dy = p.y - s_press.y;
        if (LV_ABS(dx) > 12 || LV_ABS(dy) > 12) s_moved = true;
        if (s_moved) lv_obj_set_pos(s_btn, s_from.x + dx, s_from.y + dy);
    } else if (c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) {
        lv_obj_set_style_bg_opa(s_btn, LV_OPA_50, 0);
        const aos_geo_t *g = aos_ui_geo();
        if (s_moved) {
            int32_t x = lv_obj_get_x(s_btn) + BTN / 2 < g->w / 2 ? BTN_EDGE : g->w - BTN - BTN_EDGE;
            int32_t y = LV_CLAMP(g->bar_h + BTN_EDGE, lv_obj_get_y(s_btn), g->h - BTN - 60);
            lv_obj_set_pos(s_btn, x, y);
            aos_hal_pref_set_i32("a11y_bx", x < g->w / 2 ? 0 : 1);
            aos_hal_pref_set_i32("a11y_by", y * 1000 / g->h);
        } else if (c == LV_EVENT_RELEASED) {
            aos_hal_activity();
            if (s_menu) menu_close();
            else menu_open();
        }
    }
}

static void btn_show(bool on)
{
    if (!on) {
        menu_close();
        if (s_btn) lv_obj_delete(s_btn);
        s_btn = NULL;
        return;
    }
    if (s_btn) return;
    const aos_geo_t *g = aos_ui_geo();
    int32_t side = 1, yk = 600;
    aos_hal_pref_get_i32("a11y_bx", &side);
    aos_hal_pref_get_i32("a11y_by", &yk);
    s_btn = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_btn);
    lv_obj_set_size(s_btn, BTN, BTN);
    lv_obj_set_style_radius(s_btn, 30, 0);
    lv_obj_set_style_bg_color(s_btn, lv_color_hex(0x1C1C1E), 0);
    lv_obj_set_style_bg_opa(s_btn, LV_OPA_50, 0);
    lv_obj_add_flag(s_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s_btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(s_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(s_btn, LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_t *gl = aos_label(s_btn, AOS_SYM_CIRCLE_DOUBLE, &aos_sym_72, lv_color_white());
    lv_obj_set_style_text_opa(gl, LV_OPA_80, 0);
    lv_obj_center(gl);
    lv_obj_remove_flag(gl, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_btn, btn_cb, LV_EVENT_ALL, NULL);
    lv_obj_set_pos(s_btn, side ? g->w - BTN - BTN_EDGE : BTN_EDGE, LV_CLAMP(g->bar_h + BTN_EDGE, yk * g->h / 1000, g->h - BTN - 60));
}

/* things drawn on the top layer after it (the lock screen, a sheet) must
 * not hide it: brought to the front a few times a second */
static void keep_front(lv_timer_t *t)
{
    (void)t;
    if (s_btn && !s_menu && lv_obj_get_index(s_btn) != (int32_t)lv_obj_get_child_count(lv_layer_top()) - 1)
        lv_obj_move_foreground(s_btn);
}

void aos_a11y_start(void)
{
    read_prefs();
    btn_show(s_a.button);
    static lv_timer_t *t;
    if (!t) t = lv_timer_create(keep_front, 300, NULL);
}

void aos_a11y_set(const aos_a11y_t *a)
{
    read_prefs();
    s_a = *a;
    aos_hal_pref_set_i32("a11y_text", a->text);
    aos_hal_pref_set_i32("a11y_contrast", a->contrast);
    aos_hal_pref_set_i32("a11y_motion", a->motion);
    aos_hal_pref_set_i32("a11y_flash", a->flash);
    aos_hal_pref_set_i32("a11y_button", a->button);
    btn_show(a->button);
}
