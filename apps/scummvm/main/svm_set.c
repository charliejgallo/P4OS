/*
 * P4OS - ScummVM: the settings.
 *
 * What the keyboard on the screen does, how the finger points, how the
 * picture fills the screen, and the sound, for every game. Saved in the
 * board's preferences as soon as a choice is touched (svm_files.c).
 */
#include "svm.h"

#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_pad.h"
#include "aos_pad_menu.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    int *val;               /* an int setting, or a bool when bval is set */
    bool *bval;
    int n;
    lv_obj_t *btn[4];
} choice_t;

#define CHOICES 10
static choice_t s_ch[CHOICES];
static int s_nch;
static aos_pad_t s_pad;
static aos_pad_menu_t s_pm;
static lv_obj_t *s_items[AOS_PAD_MENU_MAX];
static int s_nitems;

static void paint(choice_t *c)
{
    int v = c->bval ? (*c->bval ? 1 : 0) : *c->val;
    for (int i = 0; i < c->n; i++) {
        bool on = i == v;
        lv_obj_set_style_bg_color(c->btn[i], lv_color_hex(on ? SVM_C_ACCENT : 0x2C2C3A), 0);
        lv_obj_set_style_text_color(lv_obj_get_child(c->btn[i], 0), lv_color_hex(on ? 0x000000 : 0xFFFFFF), 0);
    }
}

static void choice_cb(lv_event_t *e)
{
    lv_obj_t *b = lv_event_get_current_target(e);
    choice_t *c = lv_event_get_user_data(e);
    int i = (int)(intptr_t)lv_obj_get_user_data(b);
    if (c->bval) *c->bval = i != 0;
    else *c->val = i;
    paint(c);
    svm_settings_save();
}

static lv_obj_t *box(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static lv_obj_t *section(lv_obj_t *parent, const char *title, const char *hint)
{
    lv_obj_t *card = box(parent);
    lv_obj_set_size(card, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(card, lv_color_hex(SVM_C_CARD), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 20, 0);
    lv_obj_set_style_pad_all(card, 18, 0);
    lv_obj_set_style_pad_row(card, 12, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_t *t = lv_label_create(card);
    lv_label_set_text(t, title);
    lv_obj_set_style_text_font(t, aos_font_body, 0);
    lv_obj_set_style_text_color(t, lv_color_hex(0xFFFFFF), 0);
    if (hint) {
        lv_obj_t *h = lv_label_create(card);
        lv_obj_set_width(h, LV_PCT(100));
        lv_label_set_long_mode(h, LV_LABEL_LONG_WRAP);
        lv_label_set_text(h, hint);
        lv_obj_set_style_text_font(h, aos_font_caption, 0);
        lv_obj_set_style_text_color(h, lv_color_hex(0x8E8E93), 0);
    }
    return card;
}

static void choices(lv_obj_t *card, int *val, bool *bval, const char *const *labels, int n)
{
    if (s_nch >= CHOICES) return;
    choice_t *c = &s_ch[s_nch++];
    memset(c, 0, sizeof *c);
    c->val = val;
    c->bval = bval;
    c->n = n;
    lv_obj_t *row = box(card);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(row, 10, 0);
    lv_obj_set_style_pad_row(row, 10, 0);
    for (int i = 0; i < n; i++) {
        lv_obj_t *b = lv_button_create(row);
        lv_obj_set_height(b, 60);
        lv_obj_set_width(b, LV_SIZE_CONTENT);
        lv_obj_set_style_radius(b, 30, 0);
        lv_obj_set_style_shadow_width(b, 0, 0);
        lv_obj_set_style_pad_hor(b, 20, 0);
        lv_obj_t *t = lv_label_create(b);
        lv_label_set_text(t, labels[i]);
        lv_obj_set_style_text_font(t, aos_font_small, 0);
        lv_obj_center(t);
        lv_obj_set_user_data(b, (void *)(intptr_t)i);
        lv_obj_add_event_cb(b, choice_cb, LV_EVENT_CLICKED, c);
        c->btn[i] = b;
        if (s_nitems < AOS_PAD_MENU_MAX) s_items[s_nitems++] = b;
    }
    paint(c);
}

static void slider_cb(lv_event_t *e)
{
    lv_obj_t *s = lv_event_get_current_target(e);
    int *v = lv_event_get_user_data(e);
    *v = (int)lv_slider_get_value(s);
    if (lv_event_get_code(e) == LV_EVENT_RELEASED) svm_settings_save();
}

static void slider(lv_obj_t *card, int *val, int lo, int hi)
{
    lv_obj_t *s = lv_slider_create(card);
    lv_obj_set_width(s, LV_PCT(94));
    lv_obj_set_height(s, 18);
    lv_obj_set_style_margin_ver(s, 14, 0);
    lv_obj_set_align(s, LV_ALIGN_CENTER);
    lv_slider_set_range(s, lo, hi);
    lv_slider_set_value(s, *val, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(s, lv_color_hex(SVM_C_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s, lv_color_hex(0xFFFFFF), LV_PART_KNOB);
    lv_obj_add_event_cb(s, slider_cb, LV_EVENT_VALUE_CHANGED, val);
    lv_obj_add_event_cb(s, slider_cb, LV_EVENT_RELEASED, val);
}

static void back_cb(lv_event_t *e)
{
    svm_app_t *a = lv_event_get_user_data(e);
    svm_set_destroy(a);
    svm_lib_show(a);
}

void svm_set_show(svm_app_t *a)
{
    a->scr = SVM_SCR_SET;
    s_nch = 0;
    s_nitems = 0;
    lv_obj_clean(a->root);
    int w = lv_obj_get_width(a->root), h = lv_obj_get_height(a->root);
    bool land = w > h;

    lv_obj_t *page = lv_obj_create(a->root);
    lv_obj_remove_style_all(page);
    lv_obj_set_size(page, w, h);
    lv_obj_add_flag(page, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(page, lv_color_hex(SVM_C_BG), 0);
    lv_obj_set_style_bg_opa(page, LV_OPA_COVER, 0);
    lv_obj_set_flex_flow(page, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_hor(page, land ? 160 : 28, 0);
    lv_obj_set_style_pad_ver(page, 20, 0);
    lv_obj_set_style_pad_row(page, 14, 0);
    lv_obj_set_scroll_dir(page, LV_DIR_VER);
    a->set_page = page;

    lv_obj_t *back = lv_button_create(page);
    lv_obj_set_size(back, LV_SIZE_CONTENT, 64);
    lv_obj_set_style_bg_opa(back, LV_OPA_TRANSP, 0);
    lv_obj_set_style_shadow_width(back, 0, 0);
    lv_obj_t *bt = lv_label_create(back);
    char btxt[64];
    snprintf(btxt, sizeof btxt, LV_SYMBOL_LEFT "  %s", _("Ajustes"));
    lv_label_set_text(bt, btxt);
    lv_obj_set_style_text_font(bt, aos_font_title, 0);
    lv_obj_set_style_text_color(bt, lv_color_hex(0xFFFFFF), 0);
    lv_obj_add_event_cb(back, back_cb, LV_EVENT_CLICKED, a);
    s_items[s_nitems++] = back;

    static const char *kb[4];
    kb[0] = _("Cuando el juego pide texto");
    kb[1] = _("Siempre");
    kb[2] = _("Sin teclado conectado");
    kb[3] = _("Nunca");
    lv_obj_t *c = section(page, _("Teclado en pantalla"),
                          _("Con un teclado USB o Bluetooth conectado se escribe con él. El botón del teclado "
                            "en la barra del juego lo muestra y lo oculta en cualquier momento."));
    choices(c, &svm_set.kb, NULL, kb, 4);

    static const char *ptr[2];
    ptr[0] = _("Tocar es hacer clic");
    ptr[1] = _("Como un trackpad");
    c = section(page, _("El dedo"),
                _("Tocar hace clic donde tocás; arrastrar mueve el puntero sin hacer clic; mantener "
                  "apretado o tocar con dos dedos es el botón derecho. Como trackpad, el dedo mueve el "
                  "puntero y un toque hace clic donde está. Un mouse USB o Bluetooth anda siempre."));
    choices(c, &svm_set.ptr, NULL, ptr, 2);

    static const char *sc[2];
    sc[0] = _("Llenar");
    sc[1] = _("Entera");
    c = section(page, _("Imagen"), _("Llenar usa toda la pantalla; entera escala por un número entero, "
                                     "con los píxeles parejos."));
    choices(c, &svm_set.scale, NULL, sc, 2);
    static const char *yn[2];
    yn[0] = _("Apagado");
    yn[1] = _("Encendido");
    lv_obj_t *t = lv_label_create(c);
    lv_label_set_text(t, _("Proporción 4:3, como en un monitor de la época"));
    lv_obj_set_style_text_font(t, aos_font_small, 0);
    lv_obj_set_style_text_color(t, lv_color_hex(0xC7C7CC), 0);
    choices(c, NULL, &svm_set.aspect, yn, 2);
    t = lv_label_create(c);
    lv_label_set_text(t, _("Suavizado"));
    lv_obj_set_style_text_font(t, aos_font_small, 0);
    lv_obj_set_style_text_color(t, lv_color_hex(0xC7C7CC), 0);
    choices(c, NULL, &svm_set.smooth, yn, 2);

    c = section(page, _("Sonido"), NULL);
    static const char *mu[3];
    mu[0] = "AdLib";
    mu[1] = _("Parlante de PC");
    mu[2] = _("Sin música");
    choices(c, &svm_set.music, NULL, mu, 3);
    t = lv_label_create(c);
    lv_label_set_text(t, _("Volumen"));
    lv_obj_set_style_text_font(t, aos_font_small, 0);
    lv_obj_set_style_text_color(t, lv_color_hex(0xC7C7CC), 0);
    slider(c, &svm_set.volume, 0, 10);
    t = lv_label_create(c);
    lv_label_set_text(t, _("Subtítulos"));
    lv_obj_set_style_text_font(t, aos_font_small, 0);
    lv_obj_set_style_text_color(t, lv_color_hex(0xC7C7CC), 0);
    choices(c, NULL, &svm_set.subs, yn, 2);
    t = lv_label_create(c);
    lv_label_set_text(t, _("Voces"));
    lv_obj_set_style_text_font(t, aos_font_small, 0);
    lv_obj_set_style_text_color(t, lv_color_hex(0xC7C7CC), 0);
    choices(c, NULL, &svm_set.speech, yn, 2);

    c = section(page, _("Velocidad del puntero"), _("Con el panel táctil y el joystick."));
    slider(c, &svm_set.speed, 1, 10);

    section(page, _("Joystick"),
            _("La cruz o la palanca mueven el puntero; A es el clic y B el botón derecho; "
              "START abre el menú de ScummVM (guardar, cargar, opciones, salir); "
              "L saltea una escena (Esc) y R muestra el teclado."));

    aos_pad_reset(&s_pad, lv_tick_get());
    aos_pad_menu_set(&s_pm, s_items, s_nitems, 0);
}

void svm_set_destroy(svm_app_t *a)
{
    aos_pad_menu_clear(&s_pm);
    s_nch = 0;
    s_nitems = 0;
    a->set_page = NULL;
    lv_obj_clean(a->root);
}

void svm_set_tick(svm_app_t *a)
{
    (void)a;
    aos_pad_update(&s_pad, lv_tick_get());
    if (aos_pad_pressed(&s_pad, AOS_PAD_B)) {
        svm_set_destroy(a);
        svm_lib_show(a);
        return;
    }
    if (aos_pad_menu_step(&s_pm, &s_pad)) {
        lv_obj_t *sel = aos_pad_menu_selected(&s_pm);
        if (sel) lv_obj_scroll_to_view_recursive(sel, LV_ANIM_ON);
    }
}
