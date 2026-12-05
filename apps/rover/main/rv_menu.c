/*
 * EXPLORADOR - the screens: the title, the missions of each planet with
 * their stars and records, the free drive, the garage (performance,
 * weapons, looks), the settings, the pause and its help, the results and
 * the free drive's base. LVGL panels over a still frame of the planet (the
 * canvas, rover.c). The gamepad walks the buttons (aos_pad_menu.h): A
 * presses, B goes back. Corsario's, dressed for space.
 */
#include "rv_app.h"
#include "aos_sys_glyphs.h"

#include <stdio.h>
#include <string.h>

const char *const RN_WORLD_NAME[RW_WORLDS] = { N_("Óxido"), N_("Escarcha"), N_("Espora"), N_("Brasa"), N_("Prisma") };
static const char *const WORLD_ABOUT[RW_WORLDS] = {
    N_("Un desierto rojo de mesas y cañones. Lo invaden marcianitos."),
    N_("Hielo y lagos de metano bajo un gigante con anillos. Robots."),
    N_("Noche de hongos gigantes y charcos de ácido. Arañas."),
    N_("Roca negra y ríos de lava. Robots de fundición."),
    N_("Cristales bajo dos soles. Poca gravedad: el vehículo vuela."),
};
const char *const RN_KIND_NAME[RG_KINDS] = { N_("Cacería"), N_("Patrulla"), N_("Escolta"), N_("Supervivencia"),
                                             N_("Defensa"), N_("Rescate"), N_("Recolección"), N_("Jefe") };
static const char *const KIND_ABOUT[RG_KINDS] = {
    N_("Destruí a los invasores lo más rápido que puedas."),
    N_("Pasá por las balizas en orden antes de que se acabe el tiempo."),
    N_("Acompañá al camión hasta la base. Lo van a atacar."),
    N_("Aguantá las oleadas hasta que llegue la nave."),
    N_("Que no destruyan la antena hasta que termine la transmisión."),
    N_("Buscá a los astronautas varados y volvé con ellos a la nave."),
    N_("Juntá los cristales antes de que se acabe el tiempo."),
    NULL,
};
static const char *const BOSS_ABOUT[RW_WORLDS] = {
    N_("Un gusano gigante viaja bajo la arena. Sólo se lo hiere cuando sale."),
    N_("Un robot titán de ocho metros que tira misiles."),
    N_("La reina de las arañas, con sus crías."),
    N_("Un gusano que nada en la lava. Sólo se lo hiere cuando sale."),
    N_("La nave nodriza de los invasores, con sus drones."),
};
static const char *const UP_NAME[RU_UPS] = {
    N_("Motor"), N_("Suspensión"), N_("Cubiertas"), N_("Blindaje"),
    N_("Cadencia"), N_("Refrigeración"), N_("Potencia"), N_("Cohetes"), N_("Escudo"),
};
static const char *const UP_ABOUT[RU_UPS] = {
    N_("Más velocidad y más aceleración."),
    N_("Trepa pendientes más empinadas."),
    N_("Dobla mejor."),
    N_("Cada golpe hace menos daño."),
    N_("Dispara más rápido."),
    N_("El cañón tarda más en recalentarse."),
    N_("Más daño. Al máximo, plasma que salpica."),
    N_("Cohetes que buscan solos al enemigo más cercano."),
    N_("Un escudo que absorbe golpes y se recarga."),
};
static const char *const LOOK_NAME[RC_KINDS] = { N_("Pintura"), N_("Franja"), N_("Llantas"), N_("Disparos"),
                                                 N_("Banderín") };
static const char *const QUALITY_NAME[RA_QUALITIES] = { N_("Rápida"), N_("Normal"), N_("Fina") };

#define ACCENT  0xE8902A
#define PANEL   0x161226
#define BTN     0x2E2846
#define DIM     0xA8A0C0
#define GOLD    0xFFC83C
#define CRYSTAL 0x60D8F8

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

static lv_obj_t *wrap_label(lv_obj_t *parent, const char *txt, const lv_font_t *font, uint32_t rgb, int w)
{
    lv_obj_t *l = label(parent, txt, font, rgb);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    return l;
}

static void click_cue(lv_event_t *e)
{
    (void)e;
    rvx_cue(RX_CLICK);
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
    lv_obj_set_style_bg_color(b, lv_color_hex(0x3A3650), LV_STATE_DISABLED);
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

static lv_obj_t *star_count(lv_obj_t *parent, const char *txt)
{
    lv_obj_t *row = row_box(parent);
    label(row, AOS_SYM_STAR, &aos_sym_28, GOLD);
    label(row, txt, aos_font_body, 0xFFFFFF);
    return row;
}

/* the credits: a crystal and the number */
static lv_obj_t *purse(lv_obj_t *parent, int credits)
{
    lv_obj_t *row = row_box(parent);
    lv_obj_t *c = lv_obj_create(row);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, 22, 22);
    lv_obj_set_style_radius(c, 4, 0);
    lv_obj_set_style_transform_rotation(c, 450, 0);
    lv_obj_set_style_transform_pivot_x(c, 11, 0);
    lv_obj_set_style_transform_pivot_y(c, 11, 0);
    lv_obj_set_style_bg_color(c, lv_color_hex(CRYSTAL), 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(c, lv_color_hex(0xC8F4FF), 0);
    lv_obj_set_style_border_width(c, 3, 0);
    char b[24];
    snprintf(b, sizeof b, "%d", credits);
    label(row, b, aos_font_body, 0xFFFFFF);
    return row;
}

static void go_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    rvn_show(a, tag_of(e));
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
    lv_obj_t *p = panel(a->ui, 50, 50, 500, 620);
    lv_obj_t *t = label(p, "Explorador", &aos_inter_64, 0xFFFFFF);
    lv_obj_align(t, LV_ALIGN_TOP_LEFT, 40, 30);
    lv_obj_t *s = wrap_label(p, _("Un todoterreno armado en planetas desconocidos, dibujados en vivo"), aos_font_small,
                             DIM, 420);
    lv_obj_align(s, LV_ALIGN_TOP_LEFT, 40, 114);
    char b[32];
    snprintf(b, sizeof b, "%d / %d", rvg_total_stars(&a->save), RG_MISSIONS * 3);
    lv_obj_t *sc = star_count(p, b);
    lv_obj_align(sc, LV_ALIGN_TOP_LEFT, 40, 186);
    lv_obj_t *gp = purse(p, (int)a->save.credits);
    lv_obj_align(gp, LV_ALIGN_TOP_LEFT, 250, 186);
    lv_obj_t *b1 = button(p, _("Misiones"), 420, 80, ACCENT, go_cb, a, RN_MISSIONS);
    lv_obj_align(b1, LV_ALIGN_TOP_LEFT, 40, 242);
    lv_obj_t *b2 = button(p, _("Modo libre"), 420, 76, BTN, go_cb, a, RN_FREE);
    lv_obj_align(b2, LV_ALIGN_TOP_LEFT, 40, 336);
    lv_obj_t *b3 = button(p, _("Taller"), 204, 72, BTN, go_cb, a, RN_GARAGE);
    lv_obj_align(b3, LV_ALIGN_TOP_LEFT, 40, 426);
    lv_obj_t *b4 = button(p, _("Ajustes"), 204, 72, BTN, go_cb, a, RN_SETTINGS);
    lv_obj_align(b4, LV_ALIGN_TOP_LEFT, 256, 426);
    lv_obj_t *h = wrap_label(p, _("Palanca a la izquierda para manejar; cruceta a la derecha para apuntar y disparar."),
                             aos_font_small, DIM, 420);
    lv_obj_align(h, LV_ALIGN_TOP_LEFT, 40, 520);
}

/* missions */

static void world_tab_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    a->menu_world = tag_of(e);
    rva_show_world(a, a->menu_world);
    rvn_show(a, RN_MISSIONS);
}

static void mission_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    rva_start_mission(a, tag_of(e));
}

static void world_tabs(app_t *a, lv_obj_t *p, int sel, lv_event_cb_t cb, bool locks)
{
    for (int w = 0; w < RW_WORLDS; w++) {
        bool open = !locks || rva_world_open(a, w);
        lv_obj_t *tb = button(p, NULL, 218, 66, w == sel ? ACCENT : BTN, cb, a, w);
        lv_obj_align(tb, LV_ALIGN_TOP_LEFT, 32 + w * 232, 116);
        lv_obj_t *row = row_box(tb);
        lv_obj_set_style_pad_column(row, 6, 0);
        lv_obj_add_flag(row, LV_OBJ_FLAG_EVENT_BUBBLE);
        if (!open) label(row, AOS_SYM_LOCK, &aos_sym_28, DIM);
        label(row, _(RN_WORLD_NAME[w]), aos_font_body, open ? 0xFFFFFF : DIM);
        lv_obj_center(row);
    }
}

static void build_missions(app_t *a)
{
    lv_obj_t *p = panel(a->ui, 20, 20, 1240, 680);
    back_button(a, p, RN_MAIN);
    lv_obj_t *t = label(p, _("Misiones"), aos_font_title, 0xFFFFFF);
    lv_obj_align(t, LV_ALIGN_TOP_LEFT, 124, 40);
    char b[96];
    int total = rvg_total_stars(&a->save);
    snprintf(b, sizeof b, "%d / %d", total, RG_MISSIONS * 3);
    lv_obj_t *sc = star_count(p, b);
    lv_obj_align(sc, LV_ALIGN_TOP_RIGHT, -40, 44);
    world_tabs(a, p, a->menu_world, world_tab_cb, true);
    int w = a->menu_world;
    lv_obj_t *ab = label(p, _(WORLD_ABOUT[w]), aos_font_small, DIM);
    lv_obj_align(ab, LV_ALIGN_TOP_LEFT, 40, 192);
    if (!rva_world_open(a, w)) {
        snprintf(b, sizeof b, _("Se abre con %d estrellas (tenés %d)."), rvg_world_needs(w), total);
        lv_obj_t *l = label(p, b, aos_font_body, DIM);
        lv_obj_align(l, LV_ALIGN_CENTER, 0, 70);
        return;
    }
    for (int k = 0; k < RG_PER_WORLD; k++) {
        int m = w * RG_PER_WORLD + k, kind = rvg_mission_kind(m);
        lv_obj_t *c = button(p, NULL, 226, 432, BTN, mission_cb, a, m);
        lv_obj_align(c, LV_ALIGN_TOP_LEFT, 32 + k * 238, 232);
        lv_obj_set_style_radius(c, 24, 0);
        lv_obj_t *n = wrap_label(c, _(RN_KIND_NAME[kind]), aos_font_body, 0xFFFFFF, 200);
        lv_obj_align(n, LV_ALIGN_TOP_LEFT, 8, 14);
        const char *about = kind == RG_BOSS ? _(BOSS_ABOUT[w]) : _(KIND_ABOUT[kind]);
        lv_obj_t *d = wrap_label(c, about, aos_font_small, DIM, 200);
        lv_obj_align(d, LV_ALIGN_TOP_LEFT, 8, 66);
        lv_obj_t *st = stars(c, a->save.stars[m], &aos_sym_44);
        lv_obj_align(st, LV_ALIGN_BOTTOM_LEFT, 4, -58);
        char tb[40];
        bool timed = kind != RG_SURVIVE && kind != RG_DEFEND && kind != RG_ESCORT;
        if (a->save.best_ms[m] && timed) {
            char tt[24];
            rvg_fmt_time(tt, sizeof tt, (float)a->save.best_ms[m] / 1000.0f);
            snprintf(tb, sizeof tb, _("Récord: %s"), tt);
        } else {
            snprintf(tb, sizeof tb, "%s", a->save.stars[m] ? _("Cumplida") : _("Sin cumplir"));
        }
        lv_obj_t *r = label(c, tb, aos_font_small, 0xFFFFFF);
        lv_obj_align(r, LV_ALIGN_BOTTOM_LEFT, 8, -18);
    }
}

/* the free drive */

static void free_world_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    a->free_world = tag_of(e);
    rva_show_world(a, a->free_world);
    rvn_show(a, RN_FREE);
}

static void free_go_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    rva_start_free(a, a->free_world);
}

static void build_free(app_t *a)
{
    lv_obj_t *p = panel(a->ui, 20, 20, 1240, 680);
    back_button(a, p, RN_MAIN);
    lv_obj_t *t = label(p, _("Modo libre"), aos_font_title, 0xFFFFFF);
    lv_obj_align(t, LV_ALIGN_TOP_LEFT, 124, 40);
    lv_obj_t *gp = purse(p, (int)a->save.credits);
    lv_obj_align(gp, LV_ALIGN_TOP_RIGHT, -40, 44);
    if (a->free_world < 0 || a->free_world >= RW_WORLDS) a->free_world = 0;
    world_tabs(a, p, a->free_world, free_world_cb, false);
    lv_obj_t *ab = wrap_label(p, _(WORLD_ABOUT[a->free_world]), aos_font_body, 0xFFFFFF, 1140);
    lv_obj_align(ab, LV_ALIGN_TOP_LEFT, 40, 220);
    lv_obj_t *s = wrap_label(p, _("Sin reloj: andá a donde quieras. Los cristales dan créditos; los invasores no dejan "
                                  "de llegar. En la base se repara el vehículo y se compran mejoras."),
                             aos_font_small, DIM, 1140);
    lv_obj_align(s, LV_ALIGN_TOP_LEFT, 40, 290);
    lv_obj_t *go = button(p, _("Salir a explorar"), 460, 90, ACCENT, free_go_cb, a, 0);
    lv_obj_align(go, LV_ALIGN_BOTTOM_MID, 0, -44);
}

/* the garage: a panel on the right, the rover on the left */

static void tab_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    a->garage_tab = tag_of(e);
    rvn_show(a, a->screen);
}

static void buy_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    rva_buy(a, tag_of(e));
    rvn_show(a, a->screen);
}

static void look_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    int tag = tag_of(e);
    rva_look(a, tag / 10, tag % 10);
    rvn_show(a, a->screen);
}

static void up_rows(app_t *a, lv_obj_t *p, int u0, int u1, int y0)
{
    int rh = u1 - u0 > 4 ? 88 : 104;
    for (int u = u0; u < u1; u++) {
        int y = y0 + (u - u0) * rh;
        int lv = a->save.up[u];
        lv_obj_t *n = label(p, _(UP_NAME[u]), aos_font_body, 0xFFFFFF);
        lv_obj_align(n, LV_ALIGN_TOP_LEFT, 30, y);
        lv_obj_t *d = wrap_label(p, _(UP_ABOUT[u]), aos_font_small, DIM, 400);
        lv_obj_align(d, LV_ALIGN_TOP_LEFT, 30, y + 34);
        for (int k = 0; k < 3; k++) {
            lv_obj_t *pip = lv_obj_create(p);
            lv_obj_remove_style_all(pip);
            lv_obj_set_size(pip, 30, 12);
            lv_obj_set_style_radius(pip, 6, 0);
            lv_obj_set_style_bg_color(pip, lv_color_hex(k < lv ? ACCENT : 0x5A5478), 0);
            lv_obj_set_style_bg_opa(pip, LV_OPA_COVER, 0);
            lv_obj_align(pip, LV_ALIGN_TOP_LEFT, 250 + k * 38, y + 10);
        }
        int cost = rvg_up_cost(u, lv);
        char b[32];
        if (cost) snprintf(b, sizeof b, "%d", cost);
        else snprintf(b, sizeof b, "%s", _("Al máximo"));
        lv_obj_t *bt = button(p, b, 170, 62, cost && a->save.credits >= cost ? ACCENT : BTN, buy_cb, a, u);
        lv_obj_align(bt, LV_ALIGN_TOP_RIGHT, -26, y + 2);
        if (!cost || a->save.credits < cost) lv_obj_add_state(bt, LV_STATE_DISABLED);
    }
}

static void look_rows(app_t *a, lv_obj_t *p, int y0)
{
    for (int k = 0; k < RC_KINDS; k++) {
        int y = y0 + k * 92;
        lv_obj_t *n = label(p, _(LOOK_NAME[k]), aos_font_body, 0xFFFFFF);
        lv_obj_align(n, LV_ALIGN_TOP_LEFT, 30, y + 20);
        for (int o = 0; o < RC_OPTS; o++) {
            bool own = (a->save.own[k] >> o) & 1, sel = a->save.sel[k] == o;
            int cost = rvg_look_cost(k, o);
            lv_obj_t *b = button(p, NULL, 62, 62, rvg_look(k, o), look_cb, a, k * 10 + o);
            lv_obj_set_style_radius(b, 31, 0);
            lv_obj_set_style_border_width(b, sel ? 5 : 2, 0);
            lv_obj_set_style_border_color(b, lv_color_hex(sel ? 0xFFFFFF : 0x5A5478), 0);
            lv_obj_align(b, LV_ALIGN_TOP_LEFT, 178 + o * 70, y);
            if (!own) {
                char c[12];
                snprintf(c, sizeof c, "%d", cost);
                lv_obj_t *l = label(b, c, aos_font_small, 0xFFFFFF);
                lv_obj_set_style_bg_color(l, lv_color_hex(0x000000), 0);
                lv_obj_set_style_bg_opa(l, LV_OPA_60, 0);
                lv_obj_center(l);
                if (a->save.credits < cost) lv_obj_add_state(b, LV_STATE_DISABLED);
            }
        }
    }
}

static void repair_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    rva_repair(a);
    rvn_show(a, RN_BASE);
}

static void leave_cb(lv_event_t *e)
{
    rva_leave_base((app_t *)lv_event_get_user_data(e));
}

static void build_garage(app_t *a, bool base)
{
    lv_obj_t *p = panel(a->ui, 600, 20, 660, 680);
    if (!base) back_button(a, p, RN_MAIN);
    lv_obj_t *t = label(p, base ? _("Base") : _("Taller"), aos_font_title, 0xFFFFFF);
    lv_obj_align(t, LV_ALIGN_TOP_LEFT, base ? 30 : 124, 40);
    lv_obj_t *gp = purse(p, (int)a->save.credits);
    lv_obj_align(gp, LV_ALIGN_TOP_RIGHT, -30, 46);
    static const char *const TAB[3] = { N_("Rendimiento"), N_("Armamento"), N_("Estética") };
    for (int k = 0; k < 3; k++) {
        lv_obj_t *b = button(p, _(TAB[k]), 196, 58, k == a->garage_tab ? ACCENT : BTN, tab_cb, a, k);
        lv_obj_align(b, LV_ALIGN_TOP_LEFT, 22 + k * 208, 112);
    }
    int y0 = 190;
    if (base) {
        /* the base mends for free; the drive goes on from here */
        char bf[64];
        int pc = (int)(a->game.r.armor * 100.0f + 0.5f);
        snprintf(bf, sizeof bf, _("Blindaje: %d %%"), pc);
        lv_obj_t *h = label(p, bf, aos_font_body, 0xFFFFFF);
        lv_obj_align(h, LV_ALIGN_BOTTOM_LEFT, 30, -40);
        lv_obj_t *rb = button(p, _("Reparar"), 170, 64, pc < 100 ? ACCENT : BTN, repair_cb, a, 0);
        lv_obj_align(rb, LV_ALIGN_BOTTOM_LEFT, 250, -26);
        if (pc >= 100) lv_obj_add_state(rb, LV_STATE_DISABLED);
        lv_obj_t *go = button(p, _("Salir"), 170, 64, BTN, leave_cb, a, 0);
        lv_obj_align(go, LV_ALIGN_BOTTOM_RIGHT, -26, -26);
    }
    if (a->garage_tab == 0) up_rows(a, p, 0, RU_PERF, y0);
    else if (a->garage_tab == 1) up_rows(a, p, RU_PERF, RU_UPS, y0 - 6);
    else look_rows(a, p, y0);
    if (!base && a->garage_tab < 2) {
        lv_obj_t *s = wrap_label(p, _("Los créditos se ganan en las misiones y juntando cristales."), aos_font_small, DIM, 600);
        lv_obj_align(s, LV_ALIGN_BOTTOM_LEFT, 30, -18);
    }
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
        if (v != a->cfg.quality) rva_quality(a, v);
        break;
    case 2: a->view = v; break;
    default: a->cfg.fps = v; break;
    }
    rva_cfg_store(a);
    rvn_show(a, RN_SETTINGS);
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
    back_button(a, p, RN_MAIN);
    lv_obj_t *t = label(p, _("Ajustes"), aos_font_title, 0xFFFFFF);
    lv_obj_align(t, LV_ALIGN_TOP_LEFT, 124, 40);
    static const char *const ONOFF[2] = { N_("Apagado"), N_("Prendido") };
    static const char *const VIEW[2] = { N_("Cerca"), N_("Alta") };
    setting_row(a, p, 140, _("Sonido"), 0, a->cfg.sound, ONOFF, 2, 220);
    setting_row(a, p, 240, _("Calidad"), 1, a->cfg.quality, QUALITY_NAME, RA_QUALITIES, 240);
    setting_row(a, p, 340, _("Cámara"), 2, a->view, VIEW, 2, 220);
    setting_row(a, p, 440, _("Cuadros por segundo"), 3, a->cfg.fps, ONOFF, 2, 220);
    lv_obj_t *n = wrap_label(p, _("La calidad fina dibuja más puntos y va más lenta. La cámara también se cambia "
                                  "manejando, con el botón de arriba a la derecha."),
                             aos_font_small, DIM, 1100);
    lv_obj_align(n, LV_ALIGN_BOTTOM_LEFT, 40, -28);
}

/* the pause, and its help */

static void resume_cb(lv_event_t *e)
{
    rva_resume((app_t *)lv_event_get_user_data(e));
}

static void restart_cb(lv_event_t *e)
{
    rva_restart((app_t *)lv_event_get_user_data(e));
}

static void menu_cb(lv_event_t *e)
{
    rva_to_menu((app_t *)lv_event_get_user_data(e));
}

static void build_pause(app_t *a)
{
    lv_obj_t *p = panel(a->ui, (a->SW - 520) / 2, (a->SH - 540) / 2, 520, 540);
    lv_obj_t *t = label(p, _("Pausa"), aos_font_title, 0xFFFFFF);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 34);
    lv_obj_t *b1 = button(p, _("Seguir"), 420, 84, ACCENT, resume_cb, a, 0);
    lv_obj_align(b1, LV_ALIGN_TOP_MID, 0, 106);
    bool m = a->mission >= 0;
    lv_obj_t *b2 = button(p, _("Empezar de nuevo"), 420, 72, BTN, restart_cb, a, 0);
    lv_obj_align(b2, LV_ALIGN_TOP_MID, 0, 206);
    if (!m) lv_obj_add_flag(b2, LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *b3 = button(p, _("Ayuda"), 420, 72, BTN, go_cb, a, RN_HELP);
    lv_obj_align(b3, LV_ALIGN_TOP_MID, 0, m ? 294 : 206);
    lv_obj_t *b4 = button(p, _("Salir al menú"), 420, 72, BTN, menu_cb, a, 0);
    lv_obj_align(b4, LV_ALIGN_TOP_MID, 0, m ? 382 : 294);
}

static void build_help(app_t *a)
{
    lv_obj_t *p = panel(a->ui, 120, 40, 1040, 640);
    back_button(a, p, RN_PAUSE);
    lv_obj_t *t = label(p, _("Ayuda"), aos_font_title, 0xFFFFFF);
    lv_obj_align(t, LV_ALIGN_TOP_LEFT, 124, 40);
    static const char *const HELP[] = {
        N_("Palanca izquierda: manejar. Apoyá el pulgar donde quieras y movelo: arriba acelera, abajo frena y va "
           "marcha atrás, a los costados dobla."),
        N_("Cruceta derecha: apuntar la torreta hacia ese lado. Mientras la tocás, dispara. Si dispara mucho seguido "
           "se recalienta."),
        N_("Cámara (arriba a la derecha): detrás del vehículo, cerca o alta."),
        N_("La flecha amarilla marca adónde ir. El radar muestra a los invasores."),
        N_("Con joystick: una palanca maneja, la otra apunta y dispara; A dispara, L y R giran la torreta, B la "
           "cámara, START la pausa."),
    };
    int y = 130;
    for (size_t i = 0; i < sizeof HELP / sizeof HELP[0]; i++) {
        lv_obj_t *l = wrap_label(p, _(HELP[i]), aos_font_body, 0xE0DCEC, 960);
        lv_obj_align(l, LV_ALIGN_TOP_LEFT, 40, y);
        y += 98;
    }
}

/* the results */

static void next_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    rva_start_mission(a, tag_of(e));
}

static void build_result(app_t *a)
{
    const rg_game_t *g = &a->game;
    lv_obj_t *p = panel(a->ui, (a->SW - 680) / 2, (a->SH - 600) / 2, 680, 600);
    const char *title = _("¡Misión cumplida!");
    if (!a->result_won) {
        switch (g->fail) {
        case RG_FAIL_TIME: title = _("Se acabó el tiempo"); break;
        case RG_FAIL_TRUCK: title = _("Perdiste el camión"); break;
        case RG_FAIL_ANTENNA: title = _("Perdiste la antena"); break;
        default: title = _("Te destruyeron"); break;
        }
    }
    lv_obj_t *t = label(p, title, aos_font_title, 0xFFFFFF);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 30);
    int m = a->mission;
    char b[96];
    snprintf(b, sizeof b, "%s · %s", _(RN_WORLD_NAME[rvg_mission_world(m)]), _(RN_KIND_NAME[rvg_mission_kind(m)]));
    lv_obj_t *s = label(p, b, aos_font_small, DIM);
    lv_obj_align(s, LV_ALIGN_TOP_MID, 0, 86);
    int kind = g->kind;
    bool timed = kind != RG_SURVIVE && kind != RG_DEFEND && kind != RG_ESCORT;
    if (a->result_won) {
        if (timed) {
            char tt[24];
            rvg_fmt_time(tt, sizeof tt, a->result_time);
            lv_obj_t *tl = label(p, tt, &aos_inter_64, 0xFFFFFF);
            lv_obj_align(tl, LV_ALIGN_TOP_MID, 0, 120);
        }
        lv_obj_t *st = stars(p, a->result_stars, &aos_sym_72);
        lv_obj_align(st, LV_ALIGN_TOP_MID, 0, timed ? 206 : 140);
    }
    lv_obj_t *gp = purse(p, a->result_credits);
    lv_obj_align(gp, LV_ALIGN_TOP_MID, 0, a->result_won ? 300 : 170);
    if (a->result_won && a->result_record) {
        lv_obj_t *r = label(p, _("¡Récord nuevo!"), aos_font_body, GOLD);
        lv_obj_align(r, LV_ALIGN_TOP_MID, 0, 350);
    } else if (a->result_won && a->result_stars < 3) {
        if (timed) {
            char want[24];
            rvg_fmt_time(want, sizeof want, g->par[a->result_stars >= 2 ? 2 : 1]);
            snprintf(b, sizeof b, _("Próxima estrella: %s"), want);
        } else if (kind == RG_SURVIVE) {
            snprintf(b, sizeof b, "%s", _("Más estrellas recibiendo menos daño."));
        } else {
            snprintf(b, sizeof b, "%s", kind == RG_ESCORT ? _("Más estrellas con el camión más sano.")
                                                          : _("Más estrellas con la antena más sana."));
        }
        lv_obj_t *r = wrap_label(p, b, aos_font_small, DIM, 600);
        lv_obj_set_style_text_align(r, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(r, LV_ALIGN_TOP_MID, 0, 350);
    }
    lv_obj_t *b1 = button(p, _("Otra vez"), 190, 78, BTN, restart_cb, a, 0);
    lv_obj_align(b1, LV_ALIGN_BOTTOM_LEFT, 28, -30);
    int next = m + 1;
    lv_obj_t *b2 = button(p, _("Siguiente"), 200, 78, ACCENT, next_cb, a, next);
    lv_obj_align(b2, LV_ALIGN_BOTTOM_MID, 0, -30);
    if (!a->result_won || m < 0 || next >= RG_MISSIONS || !rva_world_open(a, rvg_mission_world(next)))
        lv_obj_add_state(b2, LV_STATE_DISABLED);
    lv_obj_t *b3 = button(p, _("Menú"), 190, 78, BTN, menu_cb, a, 0);
    lv_obj_align(b3, LV_ALIGN_BOTTOM_RIGHT, -28, -30);
}

/* --------------------------------------------------------------------------
 * Showing them
 * -------------------------------------------------------------------------- */

void rvn_close(app_t *a)
{
    if (a->ui) lv_obj_delete(a->ui);
    a->ui = NULL;
    a->screen = RN_NONE;
    aos_pad_menu_clear(&a->pad_menu);
}

void rvn_show(app_t *a, int screen)
{
    if (a->ui) lv_obj_delete(a->ui);
    a->ui = lv_obj_create(a->root);
    lv_obj_remove_style_all(a->ui);
    lv_obj_set_size(a->ui, a->SW, a->SH);
    lv_obj_remove_flag(a->ui, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    int prev = a->screen;
    a->screen = screen;
    aos_pad_menu_clear(&a->pad_menu);
    switch (screen) {
    case RN_MISSIONS: build_missions(a); break;
    case RN_FREE: build_free(a); break;
    case RN_GARAGE: build_garage(a, false); break;
    case RN_BASE: build_garage(a, true); break;
    case RN_SETTINGS: build_settings(a); break;
    case RN_PAUSE: build_pause(a); break;
    case RN_HELP: build_help(a); break;
    case RN_RESULT: build_result(a); break;
    default: build_main(a); break;
    }
    /* the garage shows the rover close, on the left; the others the lineup */
    bool garage = screen == RN_GARAGE;
    bool was = prev == RN_GARAGE;
    if (garage != was && a->state == RA_MENU) rva_menu_view(a, garage);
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

void rvn_pad(app_t *a)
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
        if (a->screen == RN_HELP) rvn_show(a, RN_PAUSE);
        else if (a->state == RA_PAUSE) rva_resume(a);
        else if (a->state == RA_BASE) rva_leave_base(a);
        else if (a->state == RA_RESULT) rva_to_menu(a);
        else if (a->screen != RN_MAIN) rvn_show(a, RN_MAIN);
    } else if (aos_pad_pressed(&a->pad, AOS_PAD_START) && a->state == RA_PAUSE) {
        rva_resume(a);
    }
}
