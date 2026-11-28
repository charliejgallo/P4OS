/*
 * BILLAR - the menus (LVGL), over a still of the table:
 *   the title (against the board, two players, practice, the table, settings),
 *   the game (bola 8, bola 9 or tres bandas; the board's level; the carom's race),
 *   practice (free, or one of the set-up shots),
 *   the table (wood and cloth: the still behind shows it) and the settings.
 * Every control is a button, so the gamepad's frame (aos_pad_menu) reaches
 * all of them.
 */
#include "bi_app.h"

#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_theme.h"

#include <stdio.h>
#include <string.h>

#define ACCENT 0x2FA866

static int s_setup_who;

static lv_color_t C(uint32_t rgb)
{
    return lv_color_hex(rgb);
}

static uint32_t mixc(uint32_t a, uint32_t b, int k)
{
    int r = (int)((a >> 16) & 255) + (((int)((b >> 16) & 255) - (int)((a >> 16) & 255)) * k >> 8);
    int g = (int)((a >> 8) & 255) + (((int)((b >> 8) & 255) - (int)((a >> 8) & 255)) * k >> 8);
    int bb = (int)(a & 255) + (((int)(b & 255) - (int)(a & 255)) * k >> 8);
    return (uint32_t)((r << 16) | (g << 8) | bb);
}

lv_obj_t *bi_label(lv_obj_t *parent, const char *text, const lv_font_t *f, uint32_t col)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, C(col), 0);
    return l;
}

static void btn_style(lv_obj_t *b, bool primary)
{
    uint32_t base = primary ? ACCENT : 0x1E2622;
    lv_obj_set_style_bg_color(b, C(base), 0);
    lv_obj_set_style_bg_grad_color(b, C(mixc(base, 0x000000, 90)), 0);
    lv_obj_set_style_bg_grad_dir(b, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_border_color(b, C(primary ? 0xA8F0C4 : 0x3E4A44), 0);
    lv_obj_set_style_text_color(b, C(primary ? 0x04140A : 0xFFFFFF), 0);
    lv_obj_set_style_bg_color(b, C(mixc(base, 0xFFFFFF, 60)), LV_STATE_PRESSED);
    lv_obj_set_style_shadow_width(b, 0, 0);
}

lv_obj_t *bi_button(lv_obj_t *parent, const char *text, bool primary, int w, int h, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, 18, 0);
    btn_style(b, primary);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, aos_font_body, 0);
    lv_obj_center(l);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    return b;
}

/* a toggle in a row: lit when it is the chosen one */
static lv_obj_t *choice(lv_obj_t *row, const char *text, bool on, int w, lv_event_cb_t cb, void *ud, int value)
{
    lv_obj_t *b = bi_button(row, text, false, w, 72, cb, ud);
    lv_obj_set_user_data(b, (void *)(intptr_t)value);
    if (on) {
        lv_obj_set_style_bg_color(b, C(ACCENT), 0);
        lv_obj_set_style_bg_grad_color(b, C(mixc(ACCENT, 0x000000, 90)), 0);
        lv_obj_set_style_text_color(b, C(0x04140A), 0);
        lv_obj_set_style_border_color(b, C(0xA8F0C4), 0);
    }
    lv_obj_set_style_text_font(lv_obj_get_child(b, 0), aos_font_small, 0);
    return b;
}

static lv_obj_t *row(lv_obj_t *parent)
{
    lv_obj_t *r = lv_obj_create(parent);
    lv_obj_remove_style_all(r);
    lv_obj_set_size(r, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(r, 10, 0);
    lv_obj_set_style_pad_ver(r, 6, 0);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    return r;
}

static void heading(lv_obj_t *col, const char *t)
{
    lv_obj_t *l = bi_label(col, t, aos_font_small, 0x9FB8AA);
    lv_obj_set_style_pad_top(l, 8, 0);
}

static void collect(lv_obj_t *o, lv_obj_t **items, int *n, int max)
{
    uint32_t cnt = lv_obj_get_child_count(o);
    for (uint32_t i = 0; i < cnt && *n < max; i++) {
        lv_obj_t *c = lv_obj_get_child(o, (int32_t)i);
        if (lv_obj_check_type(c, &lv_button_class)) items[(*n)++] = c;
        else collect(c, items, n, max);
    }
}

static void pad_items(bi_app_t *a, lv_obj_t *col, int first)
{
    lv_obj_t *items[40];
    int n = 0;
    collect(col, items, &n, 40);
    aos_pad_menu_set(&a->menu, items, n, first < n ? first : 0);
}

/* the screen: the still above, a dark column of controls below */
static lv_obj_t *frame(bi_app_t *a, const char *title, int top)
{
    bi_menu_free(a);
    lv_obj_t *s = lv_obj_create(a->root);
    lv_obj_remove_style_all(s);
    lv_obj_set_size(s, lv_pct(100), lv_pct(100));
    lv_obj_remove_flag(s, LV_OBJ_FLAG_SCROLLABLE);
    a->scr = s;
    lv_obj_t *shade = lv_obj_create(s);
    lv_obj_remove_style_all(shade);
    lv_obj_set_size(shade, lv_pct(100), BI_SH - top + 80);
    lv_obj_set_pos(shade, 0, top - 80);
    lv_obj_set_style_bg_color(shade, C(0x050806), 0);
    lv_obj_set_style_bg_opa(shade, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_grad_color(shade, C(0x050806), 0);
    lv_obj_set_style_bg_main_opa(shade, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_grad_opa(shade, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_grad_dir(shade, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_main_stop(shade, 0, 0);
    lv_obj_set_style_bg_grad_stop(shade, 70, 0);
    lv_obj_remove_flag(shade, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *col = lv_obj_create(s);
    lv_obj_remove_style_all(col);
    lv_obj_set_size(col, BI_SW, BI_SH - top);
    lv_obj_set_pos(col, 0, top);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(col, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(col, 12, 0);
    lv_obj_set_style_pad_hor(col, 30, 0);
    lv_obj_set_style_pad_bottom(col, 30, 0);
    lv_obj_add_flag(col, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(col, LV_DIR_VER);
    if (title) {
        lv_obj_t *t = bi_label(col, title, aos_font_title, 0xFFFFFF);
        lv_obj_set_style_pad_bottom(t, 6, 0);
    }
    aos_pad_reset(&a->pad, lv_tick_get());
    return col;
}

void bi_menu_free(bi_app_t *a)
{
    aos_pad_menu_clear(&a->menu);
    if (a->scr) lv_obj_delete(a->scr);
    a->scr = NULL;
}

/* ---- the title ------------------------------------------------------------------------------------------ */

static void go_setup(lv_event_t *e, int who)
{
    bi_app_t *a = (bi_app_t *)lv_event_get_user_data(e);
    s_setup_who = who;
    bi_menu_show(a, SC_SETUP);
}

static void ev_cpu(lv_event_t *e) { go_setup(e, WHO_CPU); }
static void ev_two(lv_event_t *e) { go_setup(e, WHO_TWO); }
static void ev_practice(lv_event_t *e) { bi_menu_show((bi_app_t *)lv_event_get_user_data(e), SC_PRACTICE); }
static void ev_table(lv_event_t *e) { bi_menu_show((bi_app_t *)lv_event_get_user_data(e), SC_TABLE); }
static void ev_settings(lv_event_t *e) { bi_menu_show((bi_app_t *)lv_event_get_user_data(e), SC_SETTINGS); }
static void ev_title(lv_event_t *e) { bi_menu_show((bi_app_t *)lv_event_get_user_data(e), SC_TITLE); }

static void show_title(bi_app_t *a)
{
    lv_obj_t *col = frame(a, NULL, 640);
    lv_obj_t *t = bi_label(col, "Billar", aos_font_huge, 0xFFFFFF);
    lv_obj_set_style_pad_bottom(t, 0, 0);
    lv_obj_t *s = bi_label(col, _("Bola 8, bola 9 y tres bandas"), aos_font_small, 0x9FB8AA);
    lv_obj_set_style_pad_bottom(s, 14, 0);
    bi_button(col, _("Contra la placa"), true, 560, 86, ev_cpu, a);
    bi_button(col, _("De a dos"), false, 560, 78, ev_two, a);
    bi_button(col, _("Práctica"), false, 560, 78, ev_practice, a);
    lv_obj_t *r = row(col);
    bi_button(r, _("Mesa"), false, 275, 72, ev_table, a);
    bi_button(r, _("Ajustes"), false, 275, 72, ev_settings, a);
    pad_items(a, col, 0);
}

/* ---- the game --------------------------------------------------------------------------------------------- */

static void ev_game(lv_event_t *e)
{
    bi_app_t *a = (bi_app_t *)lv_event_get_user_data(e);
    int g = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_target(e));
    bool kind = (g == GM_CAROM) != (a->cfg.game == GM_CAROM);
    a->cfg.game = g;
    bi_cfg_save(&a->cfg);
    bi_menu_show(a, SC_SETUP);
    if (kind) bi_still(a);
}

static void ev_level(lv_event_t *e)
{
    bi_app_t *a = (bi_app_t *)lv_event_get_user_data(e);
    a->cfg.level = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_target(e));
    bi_cfg_save(&a->cfg);
    bi_menu_show(a, SC_SETUP);
}

static void ev_race(lv_event_t *e)
{
    bi_app_t *a = (bi_app_t *)lv_event_get_user_data(e);
    a->cfg.race = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_target(e));
    bi_cfg_save(&a->cfg);
    bi_menu_show(a, SC_SETUP);
}

static void ev_play(lv_event_t *e)
{
    bi_app_t *a = (bi_app_t *)lv_event_get_user_data(e);
    bi_cfg_save(&a->cfg);
    bi_play_start(a, s_setup_who, a->cfg.game, 0);
}

static void show_setup(bi_app_t *a)
{
    lv_obj_t *col = frame(a, s_setup_who == WHO_CPU ? _("Contra la placa") : _("De a dos"), 560);
    heading(col, _("Juego"));
    lv_obj_t *r = row(col);
    choice(r, _("Bola 8"), a->cfg.game == GM_8BALL, 200, ev_game, a, GM_8BALL);
    choice(r, _("Bola 9"), a->cfg.game == GM_9BALL, 200, ev_game, a, GM_9BALL);
    choice(r, _("Tres bandas"), a->cfg.game == GM_CAROM, 220, ev_game, a, GM_CAROM);
    if (s_setup_who == WHO_CPU) {
        heading(col, _("La placa juega"));
        r = row(col);
        static const char *const LV[4] = { N_("Principiante"), N_("Aficionado"), N_("Bueno"), N_("Experto") };
        choice(r, _(LV[0]), a->cfg.level == 0, 300, ev_level, a, 0);
        choice(r, _(LV[1]), a->cfg.level == 1, 300, ev_level, a, 1);
        r = row(col);
        choice(r, _(LV[2]), a->cfg.level == 2, 300, ev_level, a, 2);
        choice(r, _(LV[3]), a->cfg.level == 3, 300, ev_level, a, 3);
    }
    if (a->cfg.game == GM_CAROM) {
        heading(col, _("Carambolas para ganar"));
        r = row(col);
        choice(r, "10", a->cfg.race == 10, 150, ev_race, a, 10);
        choice(r, "15", a->cfg.race == 15, 150, ev_race, a, 15);
        choice(r, "25", a->cfg.race == 25, 150, ev_race, a, 25);
    }
    lv_obj_t *gap = lv_obj_create(col);
    lv_obj_remove_style_all(gap);
    lv_obj_set_size(gap, 10, 6);
    r = row(col);
    bi_button(r, _("Volver"), false, 200, 86, ev_title, a);
    bi_button(r, _("Jugar"), true, 340, 86, ev_play, a);
    /* the pad starts on Jugar */
    lv_obj_t *items[40];
    int n = 0;
    collect(col, items, &n, 40);
    aos_pad_menu_set(&a->menu, items, n, n - 1);
}

/* ---- practice --------------------------------------------------------------------------------------------- */

static void ev_free(lv_event_t *e)
{
    bi_app_t *a = (bi_app_t *)lv_event_get_user_data(e);
    bi_play_start(a, WHO_PRACTICE, GM_FREE, 0);
}

static void ev_drill(lv_event_t *e)
{
    bi_app_t *a = (bi_app_t *)lv_event_get_user_data(e);
    int d = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_target(e));
    a->cfg.drill = d;
    bi_cfg_save(&a->cfg);
    bi_play_start(a, WHO_PRACTICE, GM_DRILL, d);
}

static void show_practice(bi_app_t *a)
{
    lv_obj_t *col = frame(a, _("Práctica"), 300);
    bi_button(col, _("Libre, con las quince"), true, 600, 80, ev_free, a);
    heading(col, _("Tiros armados"));
    char b[96];
    for (int i = 0; i < BI_DRILLS; i++) {
        snprintf(b, sizeof b, "%d. %s", i + 1, _(bi_drills[i].title));
        lv_obj_t *bt = bi_button(col, b, i == a->cfg.drill, 600, 68, ev_drill, a);
        lv_obj_set_user_data(bt, (void *)(intptr_t)i);
        lv_obj_set_style_text_font(lv_obj_get_child(bt, 0), aos_font_small, 0);
    }
    bi_button(col, _("Volver"), false, 600, 72, ev_title, a);
    pad_items(a, col, a->cfg.drill + 1);
}

/* ---- the table ------------------------------------------------------------------------------------------ */

static void ev_wood(lv_event_t *e)
{
    bi_app_t *a = (bi_app_t *)lv_event_get_user_data(e);
    a->cfg.wood = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_target(e));
    bi_cfg_save(&a->cfg);
    bi_menu_show(a, SC_TABLE);
    bi_still(a);
}

static void ev_cloth(lv_event_t *e)
{
    bi_app_t *a = (bi_app_t *)lv_event_get_user_data(e);
    a->cfg.cloth = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_target(e));
    bi_cfg_save(&a->cfg);
    bi_menu_show(a, SC_TABLE);
    bi_still(a);
}

static void show_table(bi_app_t *a)
{
    lv_obj_t *col = frame(a, _("Mesa"), 690);
    heading(col, _("Madera"));
    lv_obj_t *r = row(col);
    for (int i = 0; i < BI_WOODS; i++) choice(r, _(bi_wood_names[i]), a->cfg.wood == i, 146, ev_wood, a, i);
    heading(col, _("Paño"));
    r = row(col);
    for (int i = 0; i < 3; i++) choice(r, _(bi_cloth_names[i]), a->cfg.cloth == i, 196, ev_cloth, a, i);
    r = row(col);
    for (int i = 3; i < BI_CLOTHS; i++) choice(r, _(bi_cloth_names[i]), a->cfg.cloth == i, 196, ev_cloth, a, i);
    bi_button(col, _("Listo"), true, 400, 80, ev_title, a);
    lv_obj_t *items[40];
    int n = 0;
    collect(col, items, &n, 40);
    aos_pad_menu_set(&a->menu, items, n, n - 1);
}

/* ---- settings --------------------------------------------------------------------------------------------- */

static void ev_sfx(lv_event_t *e)
{
    bi_app_t *a = (bi_app_t *)lv_event_get_user_data(e);
    a->cfg.sfx = !a->cfg.sfx;
    bi_audio_set(a->cfg.sfx);
    bi_cfg_save(&a->cfg);
    bi_menu_show(a, SC_SETTINGS);
}

static void ev_guide(lv_event_t *e)
{
    bi_app_t *a = (bi_app_t *)lv_event_get_user_data(e);
    a->cfg.guide = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_target(e));
    bi_cfg_save(&a->cfg);
    bi_menu_show(a, SC_SETTINGS);
}

static void show_settings(bi_app_t *a)
{
    lv_obj_t *col = frame(a, _("Ajustes"), 640);
    heading(col, _("Línea guía"));
    lv_obj_t *r = row(col);
    choice(r, _("No"), a->cfg.guide == 0, 180, ev_guide, a, 0);
    choice(r, _("Corta"), a->cfg.guide == 1, 180, ev_guide, a, 1);
    choice(r, _("Larga"), a->cfg.guide == 2, 180, ev_guide, a, 2);
    heading(col, _("Sonido"));
    bi_button(col, a->cfg.sfx ? _("Sonido: sí") : _("Sonido: no"), false, 560, 76, ev_sfx, a);
    bi_button(col, _("Volver"), true, 400, 80, ev_title, a);
    pad_items(a, col, 1);
}

void bi_menu_show(bi_app_t *a, int screen)
{
    a->screen = screen;
    switch (screen) {
    case SC_SETUP: show_setup(a); break;
    case SC_PRACTICE: show_practice(a); break;
    case SC_TABLE: show_table(a); break;
    case SC_SETTINGS: show_settings(a); break;
    default: show_title(a); break;
    }
}

void bi_menu_pad(bi_app_t *a)
{
    if (!a->scr) return;
    if (aos_pad_pressed(&a->pad, AOS_PAD_B)) {
        bi_menu_back(a);
        return;
    }
    if (a->screen == SC_SETUP && aos_pad_pressed(&a->pad, AOS_PAD_START)) {
        bi_play_start(a, s_setup_who, a->cfg.game, 0);
        return;
    }
    aos_pad_menu_step(&a->menu, &a->pad);
}

bool bi_menu_back(bi_app_t *a)
{
    if (!a->scr || a->screen == SC_TITLE) return false;
    bi_menu_show(a, SC_TITLE);
    return true;
}
