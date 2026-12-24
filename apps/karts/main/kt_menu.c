/*
 * KARTS - the screens: the title, who drives, which circuit, the cup, the
 * settings, the pause, the results and the podium. LVGL panels over a still frame (the canvas, karts.c). The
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
#define CYAN   0x9CF4FF

/* the number a button stands for */
static int num(lv_event_t *e)
{
    return (int)(intptr_t)lv_obj_get_user_data(lv_event_get_target_obj(e));
}

static lv_obj_t *numbered(lv_obj_t *b, int n)
{
    lv_obj_set_user_data(b, (void *)(intptr_t)n);
    return b;
}

static void chosen(lv_obj_t *b, bool on)
{
    lv_obj_set_style_border_width(b, on ? 5 : 0, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(GOLD), 0);
}

static lv_obj_t *dot(lv_obj_t *parent, uint32_t rgb, int size)
{
    lv_obj_t *d = lv_obj_create(parent);
    lv_obj_remove_style_all(d);
    lv_obj_set_size(d, size, size);
    lv_obj_set_style_radius(d, size / 2, 0);
    lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(d, lv_color_hex(rgb), 0);
    lv_obj_remove_flag(d, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return d;
}

static void clock_txt(char *b, size_t n, float t)
{
    unsigned c = (unsigned)(t * 100);
    if (t > 0) snprintf(b, n, "%u:%02u.%02u", (c / 6000) % 100, (c / 100) % 60, c % 100);
    else snprintf(b, n, "-:--.--");
}

static const char *diff_name(int d)
{
    return d == KD_EASY ? _("Fácil") : d == KD_HARD ? _("Difícil") : _("Normal");
}

static const char *medal_name(int m)
{
    return m == KS_GOLD ? _("Copa de oro") : m == KS_SILVER ? _("Copa de plata") : m == KS_BRONZE ? _("Copa de bronce") : _("Sin copa todavía");
}

static uint32_t medal_rgb(int m)
{
    return m == KS_GOLD ? GOLD : m == KS_SILVER ? 0xDCE6F0 : m == KS_BRONZE ? 0xE8955A : 0x4A6A7C;
}

/* a circuit's outline */
static void map_of(app_t *a, lv_obj_t *parent, int world, int x, int y, int size, int thick)
{
    enum { N = sizeof a->map[0] / sizeof a->map[0][0] - 1 };
    float p[N][2];
    kt_track_shape(world, p, N);
    for (int i = 0; i <= N; i++) {
        a->map[world][i].x = (lv_value_precise_t)(p[i % N][0] * (float)size);
        a->map[world][i].y = (lv_value_precise_t)(p[i % N][1] * (float)size);
    }
    lv_obj_t *l = lv_line_create(parent);
    lv_line_set_points(l, a->map[world], N + 1);
    lv_obj_set_size(l, size + thick, size + thick);
    lv_obj_set_style_line_width(l, thick, 0);
    lv_obj_set_style_line_color(l, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_line_rounded(l, true, 0);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(l, LV_ALIGN_TOP_LEFT, x, y);
}

/* --------------------------------------------------------------------------
 * What the buttons do
 * -------------------------------------------------------------------------- */
static void click(void)
{
    kz_cue(KZ_CLICK);
}

static void open_who(app_t *a, int slot)
{
    a->slot = slot;
    a->pose_n = 1;
    a->pose_who[0] = a->save.who[slot];
    kta_pose(a);
    ktn_show(a, KN_WHO);
}

static void open_main(app_t *a)
{
    kta_to_menu(a);
}

static void mode_cb(lv_event_t *e)
{
    app_t *a = APP(e);
    click();
    kta_mode(a, num(e));
    if (a->mode == KM_WATCH) kta_play(a);
    else open_who(a, 0);
}

static void who_next(app_t *a)
{
    if (a->mode == KM_TWO && a->slot == 0) {
        if (a->save.who[1] == a->save.who[0]) a->save.who[1] = (uint8_t)((a->save.who[0] + 1) % KC_COUNT);
        open_who(a, 1);
        return;
    }
    ktn_show(a, a->mode == KM_CUP ? KN_CUP : KN_WORLD);
}

static void who_cb(lv_event_t *e)
{
    app_t *a = APP(e);
    int w = num(e);
    click();
    if (a->slot && w == a->save.who[0]) return;         /* it is taken */
    if (w == a->save.who[a->slot]) {
        who_next(a);
        return;
    }
    a->save.who[a->slot] = (uint8_t)w;
    open_who(a, a->slot);
}

static void who_ok_cb(lv_event_t *e)
{
    click();
    who_next(APP(e));
}

static void begin(app_t *a)
{
    a->save.world = (uint8_t)a->world;
    kts_store(&a->save);
    kta_play(a);
}

static void world_cb(lv_event_t *e)
{
    app_t *a = APP(e);
    click();
    if (a->world == num(e)) {
        begin(a);
        return;
    }
    a->world = num(e);
    ktn_show(a, KN_WORLD);
}

static void diff_cb(lv_event_t *e)
{
    app_t *a = APP(e);
    click();
    a->save.diff = (uint8_t)num(e);
    ktn_show(a, a->screen);
}

static void begin_cb(lv_event_t *e)    { click(); begin(APP(e)); }
static void again_cb(lv_event_t *e)    { click(); kta_play(APP(e)); }
static void next_cb(lv_event_t *e)     { click(); kta_next(APP(e)); }
static void resume_cb(lv_event_t *e)   { click(); kta_resume(APP(e)); }
static void menu_cb(lv_event_t *e)     { click(); open_main(APP(e)); }
static void back_cb(lv_event_t *e)     { click(); ktn_back(APP(e)); }
static void settings_cb(lv_event_t *e) { click(); ktn_show(APP(e), KN_SETTINGS); }
static void circuit_cb(lv_event_t *e)
{
    app_t *a = APP(e);
    click();
    kta_to_menu(a);
    ktn_show(a, KN_WORLD);
}
static void size_cb(lv_event_t *e)
{
    app_t *a = APP(e);
    click();
    kta_quality(a, !a->quality);
    ktn_show(a, KN_SETTINGS);
}
static void fps_cb(lv_event_t *e)
{
    app_t *a = APP(e);
    click();
    kta_fps(a, !a->fps_on);
    ktn_show(a, KN_SETTINGS);
}
static void snd_cb(lv_event_t *e)
{
    app_t *a = APP(e);
    kta_sound(a, !a->snd_on);
    click();
    ktn_show(a, KN_SETTINGS);
}

/* --------------------------------------------------------------------------
 * The screens
 * -------------------------------------------------------------------------- */
static void build_main(app_t *a)
{
    lv_obj_t *p = panel(a->ui, 50, 36, 460, 648);
    lv_obj_align(label(p, "Mila Kart", &aos_inter_64, 0xFFFFFF), LV_ALIGN_TOP_LEFT, 38, 16);
    lv_obj_t *s = wrap_label(p, a->failed ? _("No alcanza la memoria para armar la pista. Cerrá otras apps y probá de nuevo.")
                                          : _("Carreras de karts con los personajes de P4OS"),
                             aos_font_small, DIM, 380);
    lv_obj_align(s, LV_ALIGN_TOP_LEFT, 40, 96);
    const char *T[4] = { _("Copa"), _("Carrera"), _("Contrarreloj"), _("Dos jugadores") };
    for (int i = 0; i < 4; i++) {
        lv_obj_t *b = numbered(button(p, T[i], 380, 80, i ? BTN : ACCENT, mode_cb, a), KM_CUP + i);
        lv_obj_align(b, LV_ALIGN_TOP_LEFT, 40, 174 + i * 90);
        if (a->failed) lv_obj_add_state(b, LV_STATE_DISABLED);
    }
    lv_obj_t *b = numbered(button(p, _("Mirar"), 184, 72, 0x17405A, mode_cb, a), KM_WATCH);
    lv_obj_align(b, LV_ALIGN_TOP_LEFT, 40, 544);
    if (a->failed) lv_obj_add_state(b, LV_STATE_DISABLED);
    lv_obj_align(button(p, _("Ajustes"), 184, 72, 0x17405A, settings_cb, a), LV_ALIGN_TOP_LEFT, 236, 544);
}

/* Who drives: the five, and what each one's kart is good at */
static void build_who(app_t *a)
{
    lv_obj_t *p = panel(a->ui, 50, 36, 560, 648);
    int me = a->save.who[a->slot];
    const char *t = a->mode != KM_TWO ? _("¿Quién maneja?") : a->slot ? _("Jugador 2: abajo") : _("Jugador 1: arriba");
    lv_obj_align(label(p, t, aos_font_title, 0xFFFFFF), LV_ALIGN_TOP_LEFT, 36, 24);
    for (int i = 0; i < KC_COUNT; i++) {
        lv_obj_t *b = numbered(button(p, _(kc_name[i]), 236, 76, i == me ? 0x2A6E94 : BTN, who_cb, a), i);
        lv_obj_align(b, LV_ALIGN_TOP_LEFT, 36, 92 + i * 88);
        lv_obj_align(dot(b, kc_color[i], 22), LV_ALIGN_LEFT_MID, 4, 0);
        chosen(b, i == me);
        if (a->slot && i == a->save.who[0]) lv_obj_add_state(b, LV_STATE_DISABLED);
    }
    /* what it is good at, from the figures it drives with */
    const kc_ride_t *q = &kc_ride[me];
    const char *N[5] = { _("Velocidad"), _("Arranque"), _("Doblar"), _("Fuera de pista"), _("Peso") };
    const float V[5] = { (q->top - 0.97f) / 0.06f, (q->acc - 0.80f) / 0.42f, (q->turn - 0.90f) / 0.19f, (q->grass - 0.90f) / 0.32f, (q->mass - 0.60f) / 0.95f };
    for (int i = 0; i < 5; i++) {
        lv_obj_align(label(p, N[i], aos_font_small, DIM), LV_ALIGN_TOP_LEFT, 304, 96 + i * 66);
        lv_obj_t *b = lv_bar_create(p);
        lv_obj_set_size(b, 216, 12);
        lv_obj_align(b, LV_ALIGN_TOP_LEFT, 304, 130 + i * 66);
        lv_obj_set_style_bg_color(b, lv_color_hex(0x1E4E6C), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(0xFFB03A), LV_PART_INDICATOR);
        lv_bar_set_range(b, 0, 100);
        lv_bar_set_value(b, kt_iclamp((int)(V[i] * 100), 8, 100), LV_ANIM_OFF);
    }
    lv_obj_align(button(p, _("Elegir"), 220, 84, ACCENT, who_ok_cb, a), LV_ALIGN_TOP_LEFT, 302, 436);
    lv_obj_align(button(p, _("Volver"), 488, 72, 0x17405A, back_cb, a), LV_ALIGN_BOTTOM_LEFT, 36, -26);
}

static void diff_row(app_t *a, lv_obj_t *p, int x, int y, int w)
{
    for (int i = 0; i < KD_COUNT; i++) {
        lv_obj_t *b = numbered(button(p, diff_name(i), w, 72, i == a->save.diff ? 0x2A6E94 : BTN, diff_cb, a), i);
        lv_obj_align(b, LV_ALIGN_TOP_LEFT, x + i * (w + 14), y);
        chosen(b, i == a->save.diff);
    }
}

static void build_world(app_t *a)
{
    lv_obj_t *p = panel(a->ui, 40, 30, a->SW - 80, a->SH - 60);
    bool trial = a->mode == KM_TRIAL;
    lv_obj_align(label(p, trial ? _("Contra el reloj: ¿en qué pista?") : _("¿En qué pista?"), aos_font_title, 0xFFFFFF), LV_ALIGN_TOP_LEFT, 34, 24);
    char b[80], t[16];
    int w = (a->SW - 80 - 68 - 3 * 20) / 4;
    for (int i = 0; i < KW_WORLDS; i++) {
        lv_obj_t *c = numbered(button(p, "", w, 420, kt_themes[i].card, world_cb, a), i);
        lv_obj_set_style_radius(c, 26, 0);
        lv_obj_set_style_pad_all(c, 0, 0);
        lv_obj_align(c, LV_ALIGN_TOP_LEFT, 34 + i * (w + 20), 88);
        chosen(c, i == a->world);
        int in = i == a->world ? 5 : 0;         /* the border takes room */
        map_of(a, c, i, (w - 150) / 2 - in, 22 - in, 150, 8);
        lv_obj_align(label(c, _(kt_themes[i].name), aos_font_title, 0xFFFFFF), LV_ALIGN_TOP_LEFT, 20 - in, 188 - in);
        lv_obj_t *l = wrap_label(c, _(kt_themes[i].about), aos_font_small, 0xFFFFFF, w - 36);
        lv_obj_align(l, LV_ALIGN_TOP_LEFT, 20 - in, 234 - in);
        clock_txt(t, sizeof t, trial ? a->save.total[i] : a->save.lap[i]);
        snprintf(b, sizeof b, trial ? _("Récord %s") : _("Mejor vuelta %s"), t);
        l = label(c, b, aos_font_small, 0xFFFFFF);
        lv_obj_align(l, LV_ALIGN_BOTTOM_LEFT, 20 - in, -18 + in);
    }
    int y = 88 + 420 + 22;
    lv_obj_align(button(p, _("Volver"), 180, 72, 0x17405A, back_cb, a), LV_ALIGN_TOP_LEFT, 34, y);
    if (!trial) diff_row(a, p, 34 + 180 + 40, y, 180);
    else {
        snprintf(b, sizeof b, _("%d vueltas, sin rivales ni cápsulas. Tu mejor carrera corre al lado."), kt_themes[a->world].laps);
        lv_obj_align(wrap_label(p, b, aos_font_small, DIM, 560), LV_ALIGN_TOP_LEFT, 34 + 180 + 40, y + 10);
    }
    lv_obj_align(button(p, _("Correr"), 260, 72, ACCENT, begin_cb, a), LV_ALIGN_TOP_RIGHT, -34, y);
}

static void build_cup(app_t *a)
{
    lv_obj_t *p = panel(a->ui, 50, 36, 620, 648);
    lv_obj_align(label(p, _("La copa"), aos_font_title, 0xFFFFFF), LV_ALIGN_TOP_LEFT, 36, 24);
    lv_obj_align(wrap_label(p, _("Cuatro carreras, una en cada mundo"), aos_font_small, DIM, 548), LV_ALIGN_TOP_LEFT, 36, 76);
    for (int i = 0; i < KW_WORLDS; i++) {
        lv_obj_t *c = panel(p, 36 + i * 139, 132, 131, 160);
        lv_obj_set_style_bg_color(c, lv_color_hex(kt_themes[i].card), 0);
        lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(c, 20, 0);
        map_of(a, c, i, 22, 14, 84, 6);
        lv_obj_align(label(c, _(kt_themes[i].name), aos_font_small, 0xFFFFFF), LV_ALIGN_BOTTOM_MID, 0, -12);
    }
    diff_row(a, p, 36, 322, 173);
    int m = a->save.cup[a->save.diff];
    lv_obj_align(dot(p, medal_rgb(m), 30), LV_ALIGN_TOP_LEFT, 40, 420);
    lv_obj_align(label(p, medal_name(m), aos_font_body, m ? medal_rgb(m) : DIM), LV_ALIGN_TOP_LEFT, 86, 418);
    lv_obj_align(button(p, _("Largar"), 548, 80, ACCENT, begin_cb, a), LV_ALIGN_TOP_LEFT, 36, 468);
    lv_obj_align(button(p, _("Volver"), 548, 60, 0x17405A, back_cb, a), LV_ALIGN_TOP_LEFT, 36, 564);
}

static void build_settings(app_t *a)
{
    lv_obj_t *p = panel(a->ui, 50, 36, 620, 648);
    lv_obj_align(label(p, _("Ajustes"), aos_font_title, 0xFFFFFF), LV_ALIGN_TOP_LEFT, 40, 24);
    char b[80];
    snprintf(b, sizeof b, _("Sonido: %s"), a->snd_on ? _("sí") : _("no"));
    lv_obj_align(button(p, b, 540, 72, BTN, snd_cb, a), LV_ALIGN_TOP_LEFT, 40, 88);
    snprintf(b, sizeof b, _("Imagen: %s"), a->quality ? _("fina") : _("rápida"));
    lv_obj_align(button(p, b, 540, 72, BTN, size_cb, a), LV_ALIGN_TOP_LEFT, 40, 172);
    snprintf(b, sizeof b, _("Cuadros por segundo: %s"), a->fps_on ? _("sí") : _("no"));
    lv_obj_align(button(p, b, 540, 72, BTN, fps_cb, a), LV_ALIGN_TOP_LEFT, 40, 256);
    lv_obj_t *h = wrap_label(p, _("El kart acelera solo. Con joystick: A o R derrapa, B usa lo que tenés, L frena. Frenando, el ovillo sale para atrás. "
                                  "Un derrape largo calienta las gomas: al soltar, empuja."),
                             aos_font_small, DIM, 540);
    lv_obj_align(h, LV_ALIGN_TOP_LEFT, 40, 348);
    lv_obj_align(button(p, _("Volver"), 540, 76, ACCENT, back_cb, a), LV_ALIGN_BOTTOM_LEFT, 40, -30);
}

static void build_pause(app_t *a)
{
    lv_obj_t *p = panel(a->ui, (a->SW - 500) / 2, (a->SH - 430) / 2, 500, 430);
    lv_obj_align(label(p, _("Pausa"), aos_font_title, 0xFFFFFF), LV_ALIGN_TOP_MID, 0, 32);
    lv_obj_align(button(p, _("Seguir"), 400, 84, ACCENT, resume_cb, a), LV_ALIGN_TOP_MID, 0, 104);
    lv_obj_align(button(p, _("Empezar de nuevo"), 400, 76, BTN, again_cb, a), LV_ALIGN_TOP_MID, 0, 208);
    lv_obj_align(button(p, _("Salir al menú"), 400, 76, BTN, menu_cb, a), LV_ALIGN_TOP_MID, 0, 304);
}

static void build_trial(app_t *a)
{
    int w = a->made;
    lv_obj_t *p = panel(a->ui, (a->SW - 700) / 2, (a->SH - 500) / 2, 700, 500);
    lv_obj_align(label(p, _(kt_themes[w].name), aos_font_body, DIM), LV_ALIGN_TOP_MID, 0, 26);
    char b[80], t[16];
    clock_txt(t, sizeof t, a->res[0].t_end);
    lv_obj_align(label(p, t, &aos_inter_64, a->new_total ? CYAN : 0xFFFFFF), LV_ALIGN_TOP_MID, 0, 66);
    if (a->new_total) {
        snprintf(b, sizeof b, "%s", _("¡Récord! La próxima corrés contra esta carrera."));
    } else {
        clock_txt(t, sizeof t, a->save.total[w]);
        snprintf(b, sizeof b, _("El récord sigue en %s"), t);
    }
    lv_obj_align(label(p, b, aos_font_body, a->new_total ? GOLD : 0xFFFFFF), LV_ALIGN_TOP_MID, 0, 164);
    clock_txt(t, sizeof t, a->res[0].t_best);
    snprintf(b, sizeof b, a->new_lap ? _("Tu mejor vuelta: %s, también récord") : _("Tu mejor vuelta: %s"), t);
    lv_obj_align(label(p, b, aos_font_small, DIM), LV_ALIGN_TOP_MID, 0, 218);
    lv_obj_align(button(p, _("Otra vez"), 620, 84, ACCENT, again_cb, a), LV_ALIGN_TOP_MID, 0, 276);
    lv_obj_align(button(p, _("Otra pista"), 300, 76, BTN, circuit_cb, a), LV_ALIGN_BOTTOM_LEFT, 40, -32);
    lv_obj_align(button(p, _("Menú"), 300, 76, BTN, menu_cb, a), LV_ALIGN_BOTTOM_RIGHT, -40, -32);
}

static void build_result(app_t *a)
{
    if (a->mode == KM_TRIAL) {
        build_trial(a);
        return;
    }
    bool cup = a->mode == KM_CUP;
    lv_obj_t *p = panel(a->ui, (a->SW - 780) / 2, (a->SH - 590) / 2, 780, 590);
    char b[80], t[16];
    if (cup) snprintf(b, sizeof b, _("%s: carrera %d de %d"), _(kt_themes[a->made].name), a->cup_race + 1, KW_WORLDS);
    else snprintf(b, sizeof b, "%s", _(kt_themes[a->made].name));
    lv_obj_align(label(p, b, aos_font_title, 0xFFFFFF), LV_ALIGN_TOP_MID, 0, 24);
    for (int i = 0; i < KG_KARTS; i++) {
        const ka_res_t *k = &a->res[i];
        int y = 92 + (k->place - 1) * 78, right = cup ? -200 : -50;
        uint32_t rgb = k->person ? GOLD : 0xFFFFFF;
        snprintf(b, sizeof b, "%d", k->place);
        lv_obj_align(label(p, b, &aos_inter_48, k->place == 1 ? GOLD : 0xFFFFFF), LV_ALIGN_TOP_LEFT, 46, y - 8);
        lv_obj_align(dot(p, kc_color[k->who], 28), LV_ALIGN_TOP_LEFT, 112, y + 8);
        lv_obj_align(label(p, _(kc_name[k->who]), aos_font_body, rgb), LV_ALIGN_TOP_LEFT, 160, y + 4);
        if (k->done) {
            clock_txt(t, sizeof t, k->t_end);
            lv_obj_align(label(p, t, aos_font_body, 0xFFFFFF), LV_ALIGN_TOP_RIGHT, right - 140, y + 4);
            clock_txt(t, sizeof t, k->t_best);
            lv_obj_align(label(p, t, aos_font_small, DIM), LV_ALIGN_TOP_RIGHT, right, y + 9);
        } else {
            lv_obj_align(label(p, _("en carrera"), aos_font_small, DIM), LV_ALIGN_TOP_RIGHT, right, y + 9);
        }
        if (cup) {
            snprintf(b, sizeof b, _("%d pts"), a->cup_pts[i]);
            lv_obj_align(label(p, b, aos_font_body, rgb), LV_ALIGN_TOP_RIGHT, -46, y + 4);
        }
    }
    if (a->new_lap) lv_obj_align(label(p, _("¡Mejor vuelta de esta pista!"), aos_font_small, CYAN), LV_ALIGN_TOP_MID, 0, 408);
    if (cup) {
        if (a->cup_race + 1 < KW_WORLDS) snprintf(b, sizeof b, _("Siguiente: %s"), _(kt_themes[a->cup_race + 1].name));
        else snprintf(b, sizeof b, "%s", _("Al podio"));
        lv_obj_align(button(p, b, 440, 84, ACCENT, next_cb, a), LV_ALIGN_BOTTOM_LEFT, 40, -34);
        lv_obj_align(button(p, _("Dejar"), 230, 84, BTN, menu_cb, a), LV_ALIGN_BOTTOM_RIGHT, -40, -34);
    } else {
        lv_obj_align(button(p, _("Otra vez"), 220, 84, ACCENT, again_cb, a), LV_ALIGN_BOTTOM_LEFT, 40, -34);
        lv_obj_align(button(p, _("Otra pista"), 220, 84, BTN, a->demo ? menu_cb : circuit_cb, a), LV_ALIGN_BOTTOM_MID, 0, -34);
        lv_obj_align(button(p, _("Menú"), 220, 84, BTN, menu_cb, a), LV_ALIGN_BOTTOM_RIGHT, -40, -34);
    }
}

static void build_podium(app_t *a)
{
    lv_obj_t *p = panel(a->ui, 50, 60, 500, 600);
    int pl = a->res[0].place, m = pl <= 3 ? KS_GOLD + 1 - pl : KS_NONE;
    lv_obj_align(label(p, m == KS_GOLD ? _("¡Ganaste la copa!") : m ? _("¡Al podio!") : _("Casi…"), aos_font_title, 0xFFFFFF), LV_ALIGN_TOP_LEFT, 40, 30);
    lv_obj_align(dot(p, medal_rgb(m), 30), LV_ALIGN_TOP_LEFT, 42, 92);
    char b[80];
    snprintf(b, sizeof b, "%s (%s)", m ? medal_name(m) : _("Cuarto puesto"), diff_name(a->save.diff));
    lv_obj_align(label(p, b, aos_font_body, m ? medal_rgb(m) : DIM), LV_ALIGN_TOP_LEFT, 88, 90);
    for (int i = 0; i < KG_KARTS; i++) {
        const ka_res_t *k = &a->res[i];
        int y = 164 + (k->place - 1) * 74;
        uint32_t rgb = i == 0 ? GOLD : 0xFFFFFF;
        snprintf(b, sizeof b, "%d", k->place);
        lv_obj_align(label(p, b, &aos_inter_48, k->place <= 3 ? medal_rgb(KS_GOLD + 1 - k->place) : 0xFFFFFF), LV_ALIGN_TOP_LEFT, 44, y - 8);
        lv_obj_align(dot(p, kc_color[k->who], 28), LV_ALIGN_TOP_LEFT, 104, y + 8);
        lv_obj_align(label(p, _(kc_name[k->who]), aos_font_body, rgb), LV_ALIGN_TOP_LEFT, 150, y + 4);
        snprintf(b, sizeof b, _("%d pts"), a->cup_pts[i]);
        lv_obj_align(label(p, b, aos_font_body, rgb), LV_ALIGN_TOP_RIGHT, -44, y + 4);
    }
    lv_obj_align(button(p, _("Menú"), 420, 84, ACCENT, menu_cb, a), LV_ALIGN_BOTTOM_LEFT, 40, -36);
}

/* --------------------------------------------------------------------------
 * From one to another
 * -------------------------------------------------------------------------- */
bool ktn_back(app_t *a)
{
    switch (a->screen) {
    case KN_WHO:
        if (a->slot) open_who(a, 0);
        else open_main(a);
        return true;
    case KN_WORLD:
    case KN_CUP: open_who(a, a->mode == KM_TWO ? 1 : 0); return true;
    case KN_SETTINGS:
    case KN_PODIUM: open_main(a); return true;
    default: return false;
    }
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
    case KN_WHO: build_who(a); break;
    case KN_WORLD: build_world(a); break;
    case KN_CUP: build_cup(a); break;
    case KN_PODIUM: build_podium(a); break;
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
        else ktn_back(a);
    } else if (aos_pad_pressed(&a->pad, AOS_PAD_START) && a->state == KA_PAUSE) {
        kta_resume(a);
    }
}
