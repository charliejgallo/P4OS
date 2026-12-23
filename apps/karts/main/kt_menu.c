/*
 * KARTS - the screens of the sample: the title, the settings, the pause and
 * the results. LVGL panels over a still frame (the canvas, karts.c). The
 * gamepad walks the buttons (aos_pad_menu.h).
 */
#include "kt_app.h"

#include <stdio.h>
#include <string.h>

#define ACCENT 0xF0703C
#define PANEL  0x0E3048
#define BTN    0x1E5474
#define DIM    0xA6CBDC
#define GOLD   0xFFD23A

static lv_obj_t *panel(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *p = lv_obj_create(parent);
    lv_obj_remove_style_all(p);
    lv_obj_set_pos(p, x, y);
    lv_obj_set_size(p, w, h);
    lv_obj_set_style_bg_color(p, lv_color_hex(PANEL), 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_80, 0);
    lv_obj_set_style_radius(p, 28, 0);
    lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return p;
}

static lv_obj_t *label(lv_obj_t *parent, const char *txt, const lv_font_t *font, uint32_t rgb)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(rgb), 0);
    return l;
}

static lv_obj_t *wrap_label(lv_obj_t *parent, const char *txt, const lv_font_t *font, uint32_t rgb, int w)
{
    lv_obj_t *l = label(parent, txt, font, rgb);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    return l;
}

static lv_obj_t *button(lv_obj_t *parent, const char *txt, int w, int h, uint32_t rgb, lv_event_cb_t cb, app_t *a)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_bg_color(b, lv_color_hex(rgb), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(b, h / 2 < 24 ? h / 2 : 24, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x35505F), LV_STATE_DISABLED);
    lv_obj_t *l = label(b, txt, aos_font_body, 0xFFFFFF);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(l);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, a);
    return b;
}

#define APP(e) ((app_t *)lv_event_get_user_data(e))
static void one_cb(lv_event_t *e)      { kta_start(APP(e), 1, false); }
static void two_cb(lv_event_t *e)      { kta_start(APP(e), 2, false); }
static void demo_cb(lv_event_t *e)     { kta_start(APP(e), 1, true); }
static void again_cb(lv_event_t *e)    { app_t *a = APP(e); kta_start(a, a->players, a->demo); }
static void resume_cb(lv_event_t *e)   { kta_resume(APP(e)); }
static void menu_cb(lv_event_t *e)     { kta_to_menu(APP(e)); }
static void settings_cb(lv_event_t *e) { ktn_show(APP(e), KN_SETTINGS); }
static void main_cb(lv_event_t *e)     { ktn_show(APP(e), KN_MAIN); }
static void size_cb(lv_event_t *e)
{
    app_t *a = APP(e);
    kta_quality(a, !a->quality);
    ktn_show(a, KN_SETTINGS);
}
static void fps_cb(lv_event_t *e)
{
    app_t *a = APP(e);
    kta_fps(a, !a->fps_on);
    ktn_show(a, KN_SETTINGS);
}

static void build_main(app_t *a)
{
    lv_obj_t *p = panel(a->ui, 50, 60, 460, 600);
    lv_obj_t *t = label(p, "Karts", &aos_inter_64, 0xFFFFFF);
    lv_obj_align(t, LV_ALIGN_TOP_LEFT, 40, 24);
    lv_obj_t *s = wrap_label(p, a->failed ? _("No alcanza la memoria para armar la isla. Cerrá otras apps y probá de nuevo.")
                                          : _("Carreras en una isla de piratas, dibujadas en vivo"),
                             aos_font_small, DIM, 380);
    lv_obj_align(s, LV_ALIGN_TOP_LEFT, 40, 106);
    lv_obj_t *b[4];
    b[0] = button(p, _("Correr"), 380, 84, ACCENT, one_cb, a);
    b[1] = button(p, _("Dos jugadores"), 380, 76, BTN, two_cb, a);
    b[2] = button(p, _("Mirar una carrera"), 380, 76, BTN, demo_cb, a);
    b[3] = button(p, _("Ajustes"), 380, 76, BTN, settings_cb, a);
    static const int Y[4] = { 190, 290, 382, 474 };
    for (int i = 0; i < 4; i++) {
        lv_obj_align(b[i], LV_ALIGN_TOP_LEFT, 40, Y[i]);
        if (a->failed && i < 3) lv_obj_add_state(b[i], LV_STATE_DISABLED);
    }
}

static void build_settings(app_t *a)
{
    lv_obj_t *p = panel(a->ui, 50, 60, 560, 600);
    lv_obj_t *t = label(p, _("Ajustes"), aos_font_title, 0xFFFFFF);
    lv_obj_align(t, LV_ALIGN_TOP_LEFT, 40, 34);
    char b[80];
    snprintf(b, sizeof b, _("Imagen: %s"), a->quality ? _("fina") : _("rápida"));
    lv_obj_align(button(p, b, 480, 80, BTN, size_cb, a), LV_ALIGN_TOP_LEFT, 40, 120);
    snprintf(b, sizeof b, _("Cuadros por segundo: %s"), a->fps_on ? _("sí") : _("no"));
    lv_obj_align(button(p, b, 480, 80, BTN, fps_cb, a), LV_ALIGN_TOP_LEFT, 40, 216);
    lv_obj_t *h = wrap_label(p, _("El kart acelera solo. Con joystick: A o R derrapa, B tira el ovillo, L frena. Frenando, el ovillo sale para atrás."),
                             aos_font_small, DIM, 480);
    lv_obj_align(h, LV_ALIGN_TOP_LEFT, 40, 324);
    lv_obj_align(button(p, _("Volver"), 480, 80, ACCENT, main_cb, a), LV_ALIGN_BOTTOM_LEFT, 40, -36);
}

static void build_pause(app_t *a)
{
    lv_obj_t *p = panel(a->ui, (a->SW - 500) / 2, (a->SH - 430) / 2, 500, 430);
    lv_obj_align(label(p, _("Pausa"), aos_font_title, 0xFFFFFF), LV_ALIGN_TOP_MID, 0, 32);
    lv_obj_align(button(p, _("Seguir"), 400, 84, ACCENT, resume_cb, a), LV_ALIGN_TOP_MID, 0, 104);
    lv_obj_align(button(p, _("Empezar de nuevo"), 400, 76, BTN, again_cb, a), LV_ALIGN_TOP_MID, 0, 208);
    lv_obj_align(button(p, _("Salir al menú"), 400, 76, BTN, menu_cb, a), LV_ALIGN_TOP_MID, 0, 304);
}

static void build_result(app_t *a)
{
    const kg_t *g = &a->game;
    lv_obj_t *p = panel(a->ui, (a->SW - 700) / 2, (a->SH - 560) / 2, 700, 560);
    lv_obj_align(label(p, _("Llegada"), aos_font_title, 0xFFFFFF), LV_ALIGN_TOP_MID, 0, 28);
    for (int pl = 1; pl <= KG_KARTS; pl++)
        for (int i = 0; i < KG_KARTS; i++) {
            const kg_kart_t *k = &g->k[i];
            if (k->place != pl) continue;
            bool me = i < g->players && !a->demo;
            int y = 100 + (pl - 1) * 78;
            char b[40];
            snprintf(b, sizeof b, "%d", pl);
            lv_obj_align(label(p, b, &aos_inter_48, pl == 1 ? GOLD : 0xFFFFFF), LV_ALIGN_TOP_LEFT, 50, y - 8);
            lv_obj_t *dot = lv_obj_create(p);
            lv_obj_remove_style_all(dot);
            lv_obj_set_size(dot, 28, 28);
            lv_obj_set_style_radius(dot, 14, 0);
            lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_color(dot, lv_color_hex(kc_color[k->who]), 0);
            lv_obj_align(dot, LV_ALIGN_TOP_LEFT, 120, y + 8);
            lv_obj_align(label(p, kc_name[k->who], aos_font_body, me ? GOLD : 0xFFFFFF), LV_ALIGN_TOP_LEFT, 170, y + 4);
            if (k->done) {
                unsigned c = (unsigned)(k->t_end * 100), l = (unsigned)(k->t_best * 100);
                snprintf(b, sizeof b, "%u:%02u.%02u", (c / 6000) % 100, (c / 100) % 60, c % 100);
                lv_obj_align(label(p, b, aos_font_body, 0xFFFFFF), LV_ALIGN_TOP_RIGHT, -190, y + 4);
                snprintf(b, sizeof b, "%u:%02u.%02u", (l / 6000) % 100, (l / 100) % 60, l % 100);
                lv_obj_align(label(p, b, aos_font_small, DIM), LV_ALIGN_TOP_RIGHT, -50, y + 9);
            } else {
                lv_obj_align(label(p, _("en carrera"), aos_font_small, DIM), LV_ALIGN_TOP_RIGHT, -50, y + 9);
            }
        }
    lv_obj_align(button(p, _("Otra vez"), 290, 80, ACCENT, again_cb, a), LV_ALIGN_BOTTOM_LEFT, 40, -32);
    lv_obj_align(button(p, _("Menú"), 290, 80, BTN, menu_cb, a), LV_ALIGN_BOTTOM_RIGHT, -40, -32);
}

void ktn_close(app_t *a)
{
    if (a->ui) lv_obj_delete_async(a->ui);          /* it is one of its buttons that calls */
    a->ui = NULL;
    a->screen = KN_NONE;
    aos_pad_menu_clear(&a->pad_menu);
}

void ktn_show(app_t *a, int screen)
{
    ktn_close(a);
    a->ui = lv_obj_create(a->root);
    lv_obj_remove_style_all(a->ui);
    lv_obj_set_size(a->ui, a->SW, a->SH);
    lv_obj_remove_flag(a->ui, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    a->screen = screen;
    switch (screen) {
    case KN_PAUSE: build_pause(a); break;
    case KN_RESULT: build_result(a); break;
    case KN_SETTINGS: build_settings(a); break;
    default: build_main(a); break;
    }
}

static void gather(lv_obj_t *o, lv_obj_t **it, int *n)
{
    uint32_t c = lv_obj_get_child_count(o);
    for (uint32_t i = 0; i < c && *n < AOS_PAD_MENU_MAX; i++) {
        lv_obj_t *ch = lv_obj_get_child(o, (int32_t)i);
        if (lv_obj_check_type(ch, &lv_button_class)) it[(*n)++] = ch;
        else gather(ch, it, n);
    }
}

void ktn_pad(app_t *a)
{
    if (!a->pad.connected || !a->ui) return;
    lv_obj_t *it[AOS_PAD_MENU_MAX];
    int n = 0;
    gather(a->ui, it, &n);
    bool same = n == a->pad_menu.n;
    for (int i = 0; i < n && same; i++) same = it[i] == a->pad_menu.item[i];
    if (!same) aos_pad_menu_set(&a->pad_menu, it, n, a->pad_menu.sel < n ? a->pad_menu.sel : 0);
    if (aos_pad_menu_step(&a->pad_menu, &a->pad)) return;
    if (aos_pad_pressed(&a->pad, AOS_PAD_B)) {
        if (a->state == KA_PAUSE) kta_resume(a);
        else if (a->state == KA_RESULT) kta_to_menu(a);
        else if (a->screen == KN_SETTINGS) ktn_show(a, KN_MAIN);
    } else if (aos_pad_pressed(&a->pad, AOS_PAD_START) && a->state == KA_PAUSE) {
        kta_resume(a);
    }
}
