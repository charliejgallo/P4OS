/*
 * CORSARIO - the screens: the title, the missions of each world with their
 * stars and records, the free voyage, the shipyard, the settings, the
 * pause, the results and a port's panel. LVGL panels over a still frame of
 * the sea (the canvas, piratas.c). The gamepad walks the buttons
 * (aos_pad_menu.h): A presses, B goes back. Planeo's, dressed for the sea.
 */
#include "pr_app.h"
#include "aos_sys_glyphs.h"

#include <stdio.h>
#include <string.h>

const char *const PN_WORLD_NAME[PW_WORLDS] = { N_("Caribe"), N_("Volcán"), N_("Niebla"), N_("Tormenta"),
                                               N_("Hielos") };
static const char *const WORLD_ABOUT[PW_WORLDS] = {
    N_("Mediodía, agua turquesa y un viento parejo."),
    N_("Arrecifes al atardecer, a la sombra de un volcán."),
    N_("Noche de luna y niebla espesa. Algo navega ahí."),
    N_("Lluvia, rayos y olas grandes. El viento sopla fuerte."),
    N_("Una mañana fría entre témpanos y pinos con nieve."),
};
const char *const PN_KIND_NAME[PG_KINDS] = { N_("Boyas"), N_("Contrabando"), N_("Regata"), N_("Ataque") };
static const char *const KIND_ABOUT[PG_KINDS] = {
    N_("Pasá por las boyas en orden, lo más rápido que puedas."),
    N_("Buscá la carga en la caleta y llevala al puerto antes de que se acabe el tiempo. Que no te vea la armada."),
    N_("Una regata por las boyas contra otros barcos."),
    N_("Hundí el convoy. Su escolta no se va a quedar mirando."),
};
static const char *const UP_NAME[PG_UPS] = { N_("Velas"), N_("Casco"), N_("Cañones"), N_("Recarga") };
static const char *const UP_ABOUT[PG_UPS] = {
    N_("Más velocidad y mejor giro."),
    N_("Aguanta más cañonazos."),
    N_("Un cañón más por banda."),
    N_("Cada banda recarga más rápido."),
};
static const char *const QUALITY_NAME[PA_QUALITIES] = { N_("Rápida"), N_("Normal"), N_("Fina") };

#define ACCENT  0xE8902A
#define PANEL   0x0E1A24
#define BTN     0x24384A
#define DIM     0x9AA8B8
#define GOLD    0xFFC83C

/* --------------------------------------------------------------------------
 * Pieces
 * -------------------------------------------------------------------------- */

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

static void click_cue(lv_event_t *e)
{
    (void)e;
    prx_cue(PX_CLICK);
}

static lv_obj_t *button(lv_obj_t *parent, const char *txt, int w, int h, uint32_t rgb, lv_event_cb_t cb, app_t *a,
                        int tag)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_bg_color(b, lv_color_hex(rgb), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(b, h / 2 < 24 ? h / 2 : 24, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x3A4652), LV_STATE_DISABLED);
    lv_obj_set_user_data(b, (void *)(intptr_t)tag);
    if (txt) {
        lv_obj_t *l = label(b, txt, aos_font_body, 0xFFFFFF);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(l);
    }
    lv_obj_add_event_cb(b, click_cue, LV_EVENT_CLICKED, NULL);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, a);
    return b;
}

static int tag_of(lv_event_t *e)
{
    return (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
}

static lv_obj_t *row_box(lv_obj_t *parent)
{
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 8, 0);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return row;
}

static lv_obj_t *stars(lv_obj_t *parent, int n, const lv_font_t *font)
{
    lv_obj_t *row = row_box(parent);
    lv_obj_set_style_pad_column(row, 4, 0);
    for (int i = 0; i < 3; i++) label(row, i < n ? AOS_SYM_STAR : AOS_SYM_STAR_OUTLINE, font, i < n ? GOLD : DIM);
    return row;
}

/* a star and a number beside it: the glyph font has no digits */
static lv_obj_t *star_count(lv_obj_t *parent, const char *txt)
{
    lv_obj_t *row = row_box(parent);
    label(row, AOS_SYM_STAR, &aos_sym_28, GOLD);
    label(row, txt, aos_font_body, 0xFFFFFF);
    return row;
}

/* the purse: a gold coin and the number */
static lv_obj_t *purse(lv_obj_t *parent, int gold)
{
    lv_obj_t *row = row_box(parent);
    lv_obj_t *coin = lv_obj_create(row);
    lv_obj_remove_style_all(coin);
    lv_obj_set_size(coin, 26, 26);
    lv_obj_set_style_radius(coin, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(coin, lv_color_hex(GOLD), 0);
    lv_obj_set_style_bg_opa(coin, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(coin, lv_color_hex(0xB8862A), 0);
    lv_obj_set_style_border_width(coin, 3, 0);
    char b[24];
    snprintf(b, sizeof b, "%d", gold);
    label(row, b, aos_font_body, 0xFFFFFF);
    return row;
}

static void go_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    prn_show(a, tag_of(e));
}

static lv_obj_t *back_button(app_t *a, lv_obj_t *p, int screen)
{
    lv_obj_t *b = button(p, NULL, 72, 72, BTN, go_cb, a, screen);
    lv_obj_t *l = label(b, AOS_SYM_CHEVRON_LEFT, &aos_sym_44, 0xFFFFFF);
    lv_obj_center(l);
    lv_obj_align(b, LV_ALIGN_TOP_LEFT, 28, 24);
    return b;
}

/* --------------------------------------------------------------------------
 * The screens
 * -------------------------------------------------------------------------- */

static void build_main(app_t *a)
{
    lv_obj_t *p = panel(a->ui, 60, 60, 500, 600);
    lv_obj_t *t = label(p, "Corsario", &aos_inter_64, 0xFFFFFF);
    lv_obj_align(t, LV_ALIGN_TOP_LEFT, 44, 32);
    lv_obj_t *s = label(p, _("Navegá entre islas que el P4 dibuja en vivo"), aos_font_small, DIM);
    lv_obj_set_width(s, 420);
    lv_label_set_long_mode(s, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_align(s, LV_ALIGN_TOP_LEFT, 44, 116);
    char b[32];
    snprintf(b, sizeof b, "%d / %d", prm_total_stars(&a->save), PG_MISSIONS * 3);
    lv_obj_t *sc = star_count(p, b);
    lv_obj_align(sc, LV_ALIGN_TOP_LEFT, 44, 184);
    lv_obj_t *gp = purse(p, (int)a->save.gold);
    lv_obj_align(gp, LV_ALIGN_TOP_LEFT, 250, 184);
    lv_obj_t *b1 = button(p, _("Misiones"), 412, 80, ACCENT, go_cb, a, PN_MISSIONS);
    lv_obj_align(b1, LV_ALIGN_TOP_LEFT, 44, 240);
    lv_obj_t *b2 = button(p, _("Navegar libre"), 412, 76, BTN, go_cb, a, PN_FREE);
    lv_obj_align(b2, LV_ALIGN_TOP_LEFT, 44, 334);
    lv_obj_t *b3 = button(p, _("Astillero"), 200, 72, BTN, go_cb, a, PN_YARD);
    lv_obj_align(b3, LV_ALIGN_TOP_LEFT, 44, 424);
    lv_obj_t *b4 = button(p, _("Ajustes"), 200, 72, BTN, go_cb, a, PN_SETTINGS);
    lv_obj_align(b4, LV_ALIGN_TOP_LEFT, 256, 424);
    lv_obj_t *h = label(p, _("Timón con el pulgar izquierdo; velas y cañones con el derecho."), aos_font_small, DIM);
    lv_obj_set_width(h, 420);
    lv_label_set_long_mode(h, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_align(h, LV_ALIGN_TOP_LEFT, 44, 516);
}

/* missions */

static void world_tab_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    a->menu_world = tag_of(e);
    prn_show(a, PN_MISSIONS);
}

static void mission_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    pra_start_mission(a, tag_of(e));
}

static void build_missions(app_t *a)
{
    lv_obj_t *p = panel(a->ui, 30, 24, 1220, 672);
    back_button(a, p, PN_MAIN);
    lv_obj_t *t = label(p, _("Misiones"), aos_font_title, 0xFFFFFF);
    lv_obj_align(t, LV_ALIGN_TOP_LEFT, 124, 40);
    char b[96];
    snprintf(b, sizeof b, "%d / %d", prm_total_stars(&a->save), PG_MISSIONS * 3);
    lv_obj_t *sc = star_count(p, b);
    lv_obj_align(sc, LV_ALIGN_TOP_RIGHT, -40, 44);
    int total = prm_total_stars(&a->save);
    for (int w = 0; w < PW_WORLDS; w++) {
        bool open = pra_world_open(a, w);
        lv_obj_t *tb = button(p, NULL, 218, 70, w == a->menu_world ? ACCENT : BTN, world_tab_cb, a, w);
        lv_obj_align(tb, LV_ALIGN_TOP_LEFT, 32 + w * 232, 120);
        lv_obj_t *row = row_box(tb);
        lv_obj_set_style_pad_column(row, 6, 0);
        lv_obj_add_flag(row, LV_OBJ_FLAG_EVENT_BUBBLE);
        if (!open) label(row, AOS_SYM_LOCK, &aos_sym_28, DIM);
        label(row, _(PN_WORLD_NAME[w]), aos_font_body, open ? 0xFFFFFF : DIM);
        lv_obj_center(row);
    }
    int w = a->menu_world;
    lv_obj_t *ab = label(p, _(WORLD_ABOUT[w]), aos_font_small, DIM);
    lv_obj_align(ab, LV_ALIGN_TOP_LEFT, 40, 200);
    if (!pra_world_open(a, w)) {
        snprintf(b, sizeof b, _("Se abre con %d estrellas (tenés %d)."), prm_world_needs(w), total);
        lv_obj_t *l = label(p, b, aos_font_body, DIM);
        lv_obj_align(l, LV_ALIGN_CENTER, 0, 70);
        return;
    }
    for (int k = 0; k < PG_KINDS; k++) {
        int m = w * PG_KINDS + k;
        lv_obj_t *c = button(p, NULL, 278, 400, BTN, mission_cb, a, m);
        lv_obj_align(c, LV_ALIGN_TOP_LEFT, 32 + k * 292, 246);
        lv_obj_set_style_radius(c, 24, 0);
        lv_obj_t *n = label(c, _(PN_KIND_NAME[k]), aos_font_title, 0xFFFFFF);
        lv_obj_align(n, LV_ALIGN_TOP_LEFT, 12, 14);
        const char *about = _(KIND_ABOUT[k]);
        if (k == PG_RACE && w >= 2) about = _("Una regata a cañonazos: los rivales también tiran.");
        lv_obj_t *d = label(c, about, aos_font_small, DIM);
        lv_obj_set_width(d, 248);
        lv_label_set_long_mode(d, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_align(d, LV_ALIGN_TOP_LEFT, 12, 76);
        lv_obj_t *st = stars(c, a->save.stars[m], &aos_sym_44);
        lv_obj_align(st, LV_ALIGN_BOTTOM_LEFT, 8, -58);
        char tb[40];
        if (a->save.best_ms[m]) {
            char tt[24];
            prm_fmt_time(tt, sizeof tt, (float)a->save.best_ms[m] / 1000.0f);
            snprintf(tb, sizeof tb, _("Récord: %s"), tt);
        } else {
            snprintf(tb, sizeof tb, "%s", _("Sin récord"));
        }
        lv_obj_t *r = label(c, tb, aos_font_body, 0xFFFFFF);
        lv_obj_align(r, LV_ALIGN_BOTTOM_LEFT, 12, -16);
    }
}

/* the free voyage */

static void free_world_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    a->free_world = tag_of(e);
    prn_show(a, PN_FREE);
}

static void free_go_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    pra_start_free(a, a->free_world);
}

static void build_free(app_t *a)
{
    lv_obj_t *p = panel(a->ui, 40, 30, 1200, 660);
    back_button(a, p, PN_MAIN);
    lv_obj_t *t = label(p, _("Navegar libre"), aos_font_title, 0xFFFFFF);
    lv_obj_align(t, LV_ALIGN_TOP_LEFT, 124, 40);
    lv_obj_t *s = label(p, _("Sin reloj: andá a donde quieras. En los puertos se repara el barco y se compran mejoras."),
                        aos_font_small, DIM);
    lv_obj_set_width(s, 1000);
    lv_label_set_long_mode(s, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_align(s, LV_ALIGN_TOP_LEFT, 124, 92);
    if (a->free_world < 0 || a->free_world >= PW_WORLDS) a->free_world = 0;
    for (int w = 0; w < PW_WORLDS; w++) {
        lv_obj_t *b = button(p, _(PN_WORLD_NAME[w]), 212, 80, w == a->free_world ? ACCENT : BTN, free_world_cb, a, w);
        lv_obj_align(b, LV_ALIGN_TOP_LEFT, 40 + w * 226, 200);
    }
    lv_obj_t *ab = label(p, _(WORLD_ABOUT[a->free_world]), aos_font_body, 0xFFFFFF);
    lv_obj_set_width(ab, 1100);
    lv_label_set_long_mode(ab, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_align(ab, LV_ALIGN_TOP_LEFT, 40, 320);
    lv_obj_t *go = button(p, _("Zarpar"), 420, 90, ACCENT, free_go_cb, a, 0);
    lv_obj_align(go, LV_ALIGN_BOTTOM_MID, 0, -44);
}

/* the shipyard, also a port's panel */

static void buy_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    pra_buy(a, tag_of(e));
    prn_show(a, a->screen);
}

static void yard_rows(app_t *a, lv_obj_t *p, int y0)
{
    for (int u = 0; u < PG_UPS; u++) {
        int y = y0 + u * 104;
        int lv = a->save.up[u];
        lv_obj_t *n = label(p, _(UP_NAME[u]), aos_font_title, 0xFFFFFF);
        lv_obj_align(n, LV_ALIGN_TOP_LEFT, 40, y);
        lv_obj_t *d = label(p, _(UP_ABOUT[u]), aos_font_small, DIM);
        lv_obj_align(d, LV_ALIGN_TOP_LEFT, 40, y + 50);
        /* the levels: three pips */
        for (int k = 0; k < 3; k++) {
            lv_obj_t *pip = lv_obj_create(p);
            lv_obj_remove_style_all(pip);
            lv_obj_set_size(pip, 40, 16);
            lv_obj_set_style_radius(pip, 8, 0);
            lv_obj_set_style_bg_color(pip, lv_color_hex(k < lv ? ACCENT : 0x34485C), 0);
            lv_obj_set_style_bg_opa(pip, LV_OPA_COVER, 0);
            lv_obj_align(pip, LV_ALIGN_TOP_LEFT, 560 + k * 50, y + 26);
        }
        int cost = prm_up_cost(u, lv);
        char b[32];
        if (cost) snprintf(b, sizeof b, _("Comprar · %d"), cost);
        else snprintf(b, sizeof b, "%s", _("Al máximo"));
        lv_obj_t *bt = button(p, b, 300, 70, cost && a->save.gold >= cost ? ACCENT : BTN, buy_cb, a, u);
        lv_obj_align(bt, LV_ALIGN_TOP_LEFT, 790, y + 2);
        if (!cost || a->save.gold < cost) lv_obj_add_state(bt, LV_STATE_DISABLED);
    }
}

static void build_yard(app_t *a)
{
    lv_obj_t *p = panel(a->ui, 40, 30, 1200, 660);
    back_button(a, p, PN_MAIN);
    lv_obj_t *t = label(p, _("Astillero"), aos_font_title, 0xFFFFFF);
    lv_obj_align(t, LV_ALIGN_TOP_LEFT, 124, 40);
    lv_obj_t *gp = purse(p, (int)a->save.gold);
    lv_obj_align(gp, LV_ALIGN_TOP_RIGHT, -40, 44);
    lv_obj_t *s = label(p, _("El oro se gana con las misiones y hundiendo barcos."), aos_font_small, DIM);
    lv_obj_align(s, LV_ALIGN_TOP_LEFT, 124, 92);
    yard_rows(a, p, 160);
}

static void repair_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    pra_repair(a);
    prn_show(a, PN_PORT);
}

static void leave_cb(lv_event_t *e)
{
    pra_leave_port((app_t *)lv_event_get_user_data(e));
}

static void build_port(app_t *a)
{
    lv_obj_t *p = panel(a->ui, 40, 30, 1200, 660);
    lv_obj_t *t = label(p, _("Puerto"), aos_font_title, 0xFFFFFF);
    lv_obj_align(t, LV_ALIGN_TOP_LEFT, 40, 36);
    lv_obj_t *gp = purse(p, (int)a->save.gold);
    lv_obj_align(gp, LV_ALIGN_TOP_RIGHT, -40, 44);
    const pv_boat_t *b = &a->game.s[0].b;
    char bf[64];
    snprintf(bf, sizeof bf, _("Casco: %d %%"), (int)(b->hp / b->hp_max * 100.0f + 0.5f));
    lv_obj_t *h = label(p, bf, aos_font_body, 0xFFFFFF);
    lv_obj_align(h, LV_ALIGN_TOP_LEFT, 40, 100);
    int cost = pra_repair_cost(a);
    if (cost > 0) snprintf(bf, sizeof bf, _("Reparar · %d"), cost);
    else snprintf(bf, sizeof bf, "%s", _("Casco sano"));
    lv_obj_t *rb = button(p, bf, 300, 64, cost > 0 && a->save.gold >= cost ? ACCENT : BTN, repair_cb, a, 0);
    lv_obj_align(rb, LV_ALIGN_TOP_LEFT, 790, 86);
    if (cost <= 0 || a->save.gold < cost) lv_obj_add_state(rb, LV_STATE_DISABLED);
    yard_rows(a, p, 170);
    lv_obj_t *go = button(p, _("Zarpar"), 300, 70, BTN, leave_cb, a, 0);
    lv_obj_align(go, LV_ALIGN_BOTTOM_RIGHT, -40, -26);
}

/* the settings */

static void set_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    int tag = tag_of(e);
    int what = tag / 10, v = tag % 10;
    switch (what) {
    case 0: a->cfg.sound = v; break;
    case 1:
        if (v != a->cfg.quality) {
            pra_quality(a, v);
            __atomic_store_n(&a->still_req, 1, __ATOMIC_RELEASE);
        }
        break;
    case 2: a->cfg.view = v; break;
    default: a->cfg.fps = v; break;
    }
    pra_cfg_store(a);
    prn_show(a, PN_SETTINGS);
}

static void setting_row(app_t *a, lv_obj_t *p, int y, const char *name, int what, int cur, const char *const *opts,
                        int nopt, int w)
{
    lv_obj_t *l = label(p, name, aos_font_body, 0xFFFFFF);
    lv_obj_align(l, LV_ALIGN_TOP_LEFT, 40, y + 22);
    for (int i = 0; i < nopt; i++) {
        lv_obj_t *b = button(p, _(opts[i]), w, 70, i == cur ? ACCENT : BTN, set_cb, a, what * 10 + i);
        lv_obj_align(b, LV_ALIGN_TOP_LEFT, 330 + i * (w + 14), y);
    }
}

static void build_settings(app_t *a)
{
    lv_obj_t *p = panel(a->ui, 40, 30, 1200, 660);
    back_button(a, p, PN_MAIN);
    lv_obj_t *t = label(p, _("Ajustes"), aos_font_title, 0xFFFFFF);
    lv_obj_align(t, LV_ALIGN_TOP_LEFT, 124, 40);
    static const char *const ONOFF[2] = { N_("Apagado"), N_("Prendido") };
    static const char *const VIEW[PV_VIEWS] = { N_("Detrás"), N_("Lejos"), N_("Cubierta") };
    setting_row(a, p, 140, _("Sonido"), 0, a->cfg.sound, ONOFF, 2, 220);
    setting_row(a, p, 240, _("Calidad"), 1, a->cfg.quality, QUALITY_NAME, PA_QUALITIES, 240);
    setting_row(a, p, 340, _("Cámara"), 2, a->cfg.view, VIEW, PV_VIEWS, 240);
    setting_row(a, p, 440, _("Cuadros por segundo"), 3, a->cfg.fps, ONOFF, 2, 220);
    lv_obj_t *n = label(p, _("La calidad fina dibuja más puntos y va más lenta. La cámara también se cambia "
                             "navegando, con el botón de arriba a la derecha."),
                        aos_font_small, DIM);
    lv_obj_set_width(n, 1100);
    lv_label_set_long_mode(n, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_align(n, LV_ALIGN_BOTTOM_LEFT, 40, -28);
}

/* the pause */

static void resume_cb(lv_event_t *e)
{
    pra_resume((app_t *)lv_event_get_user_data(e));
}

static void restart_cb(lv_event_t *e)
{
    pra_restart((app_t *)lv_event_get_user_data(e));
}

static void menu_cb(lv_event_t *e)
{
    pra_to_menu((app_t *)lv_event_get_user_data(e));
}

static void build_pause(app_t *a)
{
    lv_obj_t *p = panel(a->ui, (a->SW - 520) / 2, (a->SH - 470) / 2, 520, 470);
    lv_obj_t *t = label(p, _("Pausa"), aos_font_title, 0xFFFFFF);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 34);
    lv_obj_t *b1 = button(p, _("Seguir"), 420, 84, ACCENT, resume_cb, a, 0);
    lv_obj_align(b1, LV_ALIGN_TOP_MID, 0, 110);
    lv_obj_t *b2 = button(p, _("Empezar de nuevo"), 420, 76, BTN, restart_cb, a, 0);
    lv_obj_align(b2, LV_ALIGN_TOP_MID, 0, 212);
    if (a->mission < 0) lv_obj_add_flag(b2, LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *b3 = button(p, _("Salir al menú"), 420, 76, BTN, menu_cb, a, 0);
    lv_obj_align(b3, LV_ALIGN_TOP_MID, 0, a->mission < 0 ? 212 : 306);
}

/* the results */

static void next_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    pra_start_mission(a, tag_of(e));
}

static void build_result(app_t *a)
{
    const pg_game_t *g = &a->game;
    lv_obj_t *p = panel(a->ui, (a->SW - 660) / 2, (a->SH - 580) / 2, 660, 580);
    const char *title;
    if (!a->result_won) title = g->fail == PT_W_TIMEUP ? _("Se acabó el tiempo") : _("Te hundieron");
    else if (g->kind == PG_RACE) title = g->place == 1 ? _("¡Ganaste la regata!") : _("Llegaste, pero no primero");
    else title = _("¡Misión cumplida!");
    lv_obj_t *t = label(p, title, aos_font_title, 0xFFFFFF);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 30);
    int m = a->mission;
    char b[96];
    if (m >= 0) {
        snprintf(b, sizeof b, "%s · %s", _(PN_WORLD_NAME[prm_mission_world(m)]), _(PN_KIND_NAME[prm_mission_kind(m)]));
        lv_obj_t *s = label(p, b, aos_font_small, DIM);
        lv_obj_align(s, LV_ALIGN_TOP_MID, 0, 86);
    }
    if (a->result_won) {
        char tt[24];
        prm_fmt_time(tt, sizeof tt, a->result_time);
        lv_obj_t *tl = label(p, tt, &aos_inter_64, 0xFFFFFF);
        lv_obj_align(tl, LV_ALIGN_TOP_MID, 0, 120);
        lv_obj_t *st = stars(p, a->result_stars, &aos_sym_72);
        lv_obj_align(st, LV_ALIGN_TOP_MID, 0, 206);
    }
    lv_obj_t *gp = purse(p, a->result_gold);
    lv_obj_align(gp, LV_ALIGN_TOP_MID, 0, a->result_won ? 296 : 170);
    if (a->result_won && a->result_record) {
        lv_obj_t *r = label(p, _("¡Récord nuevo!"), aos_font_body, GOLD);
        lv_obj_align(r, LV_ALIGN_TOP_MID, 0, 344);
    } else if (a->result_won && a->result_stars < 3) {
        char want[24];
        if (g->kind == PG_RACE && g->place != 1) snprintf(b, sizeof b, "%s", _("Ganá la regata para la segunda estrella."));
        else {
            prm_fmt_time(want, sizeof want, g->par[a->result_stars >= 2 ? 2 : 1]);
            snprintf(b, sizeof b, _("Próxima estrella: %s"), want);
        }
        lv_obj_t *r = label(p, b, aos_font_small, DIM);
        lv_obj_set_width(r, 580);
        lv_obj_set_style_text_align(r, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(r, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_align(r, LV_ALIGN_TOP_MID, 0, 344);
    }
    lv_obj_t *b1 = button(p, _("Otra vez"), 180, 78, BTN, restart_cb, a, 0);
    lv_obj_align(b1, LV_ALIGN_BOTTOM_LEFT, 28, -30);
    int next = m + 1;
    lv_obj_t *b2 = button(p, _("Siguiente"), 200, 78, ACCENT, next_cb, a, next);
    lv_obj_align(b2, LV_ALIGN_BOTTOM_MID, 0, -30);
    if (!a->result_won || m < 0 || next >= PG_MISSIONS || !pra_world_open(a, prm_mission_world(next)))
        lv_obj_add_state(b2, LV_STATE_DISABLED);
    lv_obj_t *b3 = button(p, _("Menú"), 180, 78, BTN, menu_cb, a, 0);
    lv_obj_align(b3, LV_ALIGN_BOTTOM_RIGHT, -28, -30);
}

/* --------------------------------------------------------------------------
 * Showing them
 * -------------------------------------------------------------------------- */

void prn_close(app_t *a)
{
    if (a->ui) lv_obj_delete(a->ui);
    a->ui = NULL;
    a->screen = PN_NONE;
    aos_pad_menu_clear(&a->pad_menu);
}

void prn_show(app_t *a, int screen)
{
    if (a->ui) lv_obj_delete(a->ui);
    a->ui = lv_obj_create(a->root);
    lv_obj_remove_style_all(a->ui);
    lv_obj_set_size(a->ui, a->SW, a->SH);
    lv_obj_remove_flag(a->ui, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    a->screen = screen;
    aos_pad_menu_clear(&a->pad_menu);
    switch (screen) {
    case PN_MISSIONS: build_missions(a); break;
    case PN_FREE: build_free(a); break;
    case PN_YARD: build_yard(a); break;
    case PN_SETTINGS: build_settings(a); break;
    case PN_PAUSE: build_pause(a); break;
    case PN_RESULT: build_result(a); break;
    case PN_PORT: build_port(a); break;
    default: build_main(a); break;
    }
    if (a->load_box) lv_obj_move_foreground(a->load_box);
}

static void gather(lv_obj_t *o, lv_obj_t **it, int *n)
{
    uint32_t c = lv_obj_get_child_count(o);
    for (uint32_t i = 0; i < c && *n < AOS_PAD_MENU_MAX; i++) {
        lv_obj_t *ch = lv_obj_get_child(o, (int32_t)i);
        if (lv_obj_has_flag(ch, LV_OBJ_FLAG_HIDDEN)) continue;
        if (lv_obj_check_type(ch, &lv_button_class)) it[(*n)++] = ch;
        else gather(ch, it, n);
    }
}

void prn_pad(app_t *a)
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
        if (a->state == PA_PAUSE) pra_resume(a);
        else if (a->state == PA_PORT) pra_leave_port(a);
        else if (a->state == PA_RESULT) pra_to_menu(a);
        else if (a->screen != PN_MAIN) prn_show(a, PN_MAIN);
    } else if (aos_pad_pressed(&a->pad, AOS_PAD_START) && a->state == PA_PAUSE) {
        pra_resume(a);
    }
}
