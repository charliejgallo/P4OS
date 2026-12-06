/*
 * P4OS - the setup assistant (2026-12-06; in aos_apps because it uses the
 * Store, which itself needs aos_ui): what a new board asks on its
 * first start, a page at a time, over everything else on the top layer.
 *
 *   1. the language: the six the system speaks, each in its own words; one
 *      that is not on the card yet is fetched from the Store at step 6 (the
 *      system speaks English until then)
 *   2. the screen: five targets to touch, from which a correction of the
 *      touch is worked out when it lands off (aos_hal_touch_cal_*), and two
 *      fingers at once
 *   3. Wi-Fi: the networks around, a password, and the wait
 *   4. the time zone and the board's name on the network
 *   5. a short guide: the gestures, edit mode, the portal, standby
 *   6. the Store: the icons, the language, and the apps by theme (games,
 *      the workshop, the house and the network, everyday things, making
 *      things); queued and installed in the background, after the assistant
 *      too
 *   7. done
 *
 * It comes by itself only on a new board: no preference "setup" and no
 * Wi-Fi saved (aos_setup_check(), from the boot). A board that is updated
 * has its network: it is marked as set up and never sees it. Settings,
 * General, "Asistente de inicio" opens it again.
 *
 * Its objects are LVGL's (PSRAM); the scan of the networks runs on a thread
 * of its own (it blocks for seconds) and the page looks at it with a timer.
 */
#include "aos_internal.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_sys_glyphs.h"
#include "aos_store.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STEPS       7
#define MAX_APS     24
#define TARGETS     5
#define INSET       96          /* the corner targets' distance from the edges */

enum { ST_LANG, ST_SCREEN, ST_WIFI, ST_TIME, ST_GUIDE, ST_STORE, ST_DONE };

static struct {
    lv_obj_t   *root, *body, *dots, *back, *next, *title, *sub;
    lv_timer_t *timer;
    int         step;
    int32_t     W, H;
    /* language */
    char        want_lang[8];       /* one the Store has to bring */
    /* screen */
    lv_obj_t   *pad, *target, *pad_note;
    int         hit;                /* targets touched */
    lv_point_t  meas[TARGETS], want[TARGETS];
    aos_touch_cal_t old_cal;
    bool        two_ok, cal_done;
    char        cal_msg[160];
    /* Wi-Fi */
    aos_wifi_ap_t aps[MAX_APS];
    volatile int  naps;             /* -2 scanning, -1 failed, >= 0 found */
    char        join[33];
    uint32_t    join_at;            /* when the credentials went, 0 none */
    lv_obj_t   *wifi_list, *wifi_note;
    lv_obj_t   *ta, *kb, *entry;    /* the password or the name being typed */
    void      (*entry_done)(const char *text);
    /* store */
    bool        pick[8];
    bool        queued;
    uint32_t    store_seen;
} S;

/* ---- what the Store step offers -------------------------------------------- */

typedef struct {
    const char *name, *about;
    const char *cats;               /* the catalogue's categories, ',' between */
    const char *files;              /* or a list of packages */
    bool        on;                 /* ticked to begin with */
} bundle_t;

static const bundle_t BUNDLES[] = {
    { N_("Íconos dibujados"), N_("Los íconos de las apps en 3D, de juguete"), NULL, "sys-icons-juguete", true },
    { N_("Juegos"), N_("Una docena para empezar: Explorador, Corsario, Golfito, Lumbre, Puentes, billar, ajedrez…"), NULL,
      "rover,piratas,golfito,lumbre,puentes,billar,mila,metegol,mesa,sudoku,solitario,memotest", true },
    { N_("Taller"), N_("Sensores, el banco, el Programador de chips, CAN, RS485, la lógica, el terminal…"), "taller", NULL, false },
    { N_("Casa y red"), N_("Home Assistant, cámaras, MQTT, la red, impresoras 3D…"), "red", NULL, false },
    { N_("Del día a día"), N_("Notas, mapas, radio, video, fotos, el clima, la bolsa…"), "utiles,medios", NULL, false },
    { N_("Programar y crear"), N_("Python, Lua, la tortuga, dibujo, el estudio de música…"), "programar,crear", NULL, false },
};
#define NBUNDLES ((int)(sizeof BUNDLES / sizeof BUNDLES[0]))

/* what is still to be queued, after the assistant too */
#define PEND_MAX 96
static char      s_pend[PEND_MAX][32];
static int       s_npend;
static lv_timer_t *s_feeder;
static char      s_lang_pend[8];         /* applied once its pack is in */

static void feed(lv_timer_t *t)
{
    (void)t;
    aos_store_status_t st;
    aos_store_status(&st);
    while (s_npend && st.queued < 6) {
        if (!aos_store_install(s_pend[s_npend - 1], NULL)) break;
        s_npend--;
        st.queued++;
    }
    if (s_lang_pend[0]) {
        aos_lang_t langs[AOS_LANG_MAX];
        int n = aos_i18n_scan(langs, AOS_LANG_MAX);
        for (int i = 0; i < n; i++)
            if (!strcmp(langs[i].code, s_lang_pend)) {
                aos_i18n_set(s_lang_pend);
                s_lang_pend[0] = 0;
                break;
            }
    }
    if (!s_npend && !s_lang_pend[0]) {
        lv_timer_delete(s_feeder);
        s_feeder = NULL;
    }
}

static void pend_add(const char *file)
{
    for (int i = 0; i < s_npend; i++) if (!strcmp(s_pend[i], file)) return;
    if (s_npend < PEND_MAX) snprintf(s_pend[s_npend++], sizeof s_pend[0], "%s", file);
}

static bool in_list(const char *list, const char *item)
{
    size_t n = strlen(item);
    for (const char *p = list; p && *p;) {
        const char *c = strchr(p, ',');
        size_t l = c ? (size_t)(c - p) : strlen(p);
        if (l == n && !strncmp(p, item, n)) return true;
        p = c ? c + 1 : NULL;
    }
    return false;
}

/* ---- the frame ---------------------------------------------------------------- */

static void show(int step);

static lv_obj_t *button(lv_obj_t *parent, const char *text, bool primary, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, LV_SIZE_CONTENT, 88);
    lv_obj_set_style_min_width(b, 200, 0);
    lv_obj_set_style_pad_hor(b, 36, 0);
    lv_obj_set_style_radius(b, 44, 0);
    lv_obj_set_style_bg_color(b, primary ? AOS_C_ACCENT : AOS_C_CARD2, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_opa(b, LV_OPA_70, LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *l = aos_label(b, text, aos_font_body, lv_color_white());
    lv_obj_center(l);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    return b;
}

static lv_obj_t *row(lv_obj_t *parent, const char *glyph, const char *text, const char *sub, bool on,
                     lv_event_cb_t cb, void *ud)
{
    lv_obj_t *r = lv_obj_create(parent);
    lv_obj_remove_style_all(r);
    lv_obj_set_size(r, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_min_height(r, AOS_UI_ROW_H, 0);
    lv_obj_set_style_bg_color(r, AOS_C_CARD2, 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(r, lv_color_hex(0x3A3A3C), LV_STATE_PRESSED);
    lv_obj_set_style_radius(r, 22, 0);
    lv_obj_set_style_pad_hor(r, 22, 0);
    lv_obj_set_style_pad_ver(r, 12, 0);
    lv_obj_set_style_pad_column(r, 18, 0);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    if (glyph) aos_label(r, glyph, &aos_sym_44, on ? AOS_C_ACCENT : lv_color_white());
    lv_obj_t *col = lv_obj_create(r);
    lv_obj_remove_style_all(col);
    lv_obj_set_height(col, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(col, 1);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_t *l = aos_label(col, text, aos_font_body, lv_color_white());
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    if (sub && sub[0]) {
        lv_obj_t *s = aos_label(col, sub, aos_font_small, AOS_C_DIM);
        lv_obj_set_width(s, LV_PCT(100));
        lv_label_set_long_mode(s, LV_LABEL_LONG_MODE_WRAP);
    }
    if (on) aos_label(r, AOS_SYM_CHECK, &aos_sym_44, AOS_C_ACCENT);
    aos_make_decorative(r);
    if (cb) {
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(r, cb, LV_EVENT_CLICKED, ud);
    }
    return r;
}

static lv_obj_t *note(lv_obj_t *parent, const char *text)
{
    lv_obj_t *l = aos_label(parent, text, aos_font_small, AOS_C_DIM);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    return l;
}

static void back_cb(lv_event_t *e) { (void)e; if (S.step > 0) show(S.step - 1); }
static void next_cb(lv_event_t *e) { (void)e; if (S.step < ST_DONE) show(S.step + 1); }

/* the page: dots, a title, a line under it, the body, and the two buttons */
static void frame(const char *title, const char *sub, const char *next_text)
{
    lv_obj_clean(S.root);
    S.pad = S.target = S.pad_note = S.wifi_list = S.wifi_note = NULL;
    lv_obj_t *col = lv_obj_create(S.root);
    lv_obj_remove_style_all(col);
    lv_obj_set_size(col, S.W, S.H);
    lv_obj_set_style_pad_hor(col, 40, 0);
    lv_obj_set_style_pad_top(col, 70, 0);
    lv_obj_set_style_pad_bottom(col, 40, 0);
    lv_obj_set_style_pad_row(col, 16, 0);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(col, LV_OBJ_FLAG_SCROLLABLE);

    S.dots = lv_obj_create(col);
    lv_obj_remove_style_all(S.dots);
    lv_obj_set_size(S.dots, LV_PCT(100), 16);
    lv_obj_set_flex_flow(S.dots, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(S.dots, 12, 0);
    for (int i = 0; i < STEPS; i++) {
        lv_obj_t *d = lv_obj_create(S.dots);
        lv_obj_remove_style_all(d);
        lv_obj_set_size(d, i == S.step ? 40 : 14, 14);
        lv_obj_set_style_radius(d, 7, 0);
        lv_obj_set_style_bg_color(d, i <= S.step ? AOS_C_ACCENT : lv_color_hex(0x3A3A3C), 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
    }
    S.title = aos_label(col, title, aos_font_huge, lv_color_white());
    lv_obj_set_width(S.title, LV_PCT(100));
    lv_label_set_long_mode(S.title, LV_LABEL_LONG_MODE_WRAP);
    S.sub = note(col, sub);
    lv_obj_set_style_text_font(S.sub, aos_font_body, 0);

    S.body = lv_obj_create(col);
    lv_obj_remove_style_all(S.body);
    lv_obj_set_width(S.body, LV_PCT(100));
    lv_obj_set_flex_grow(S.body, 1);
    lv_obj_set_flex_flow(S.body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(S.body, 12, 0);
    lv_obj_set_style_pad_top(S.body, 12, 0);
    lv_obj_set_scroll_dir(S.body, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(S.body, LV_SCROLLBAR_MODE_ACTIVE);

    lv_obj_t *bar = lv_obj_create(col);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, LV_PCT(100), 96);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
    S.back = S.step > 0 && S.step < ST_DONE ? button(bar, _("Atrás"), false, back_cb, NULL) : NULL;
    if (S.back) lv_obj_align(S.back, LV_ALIGN_LEFT_MID, 0, 0);
    S.next = next_text ? button(bar, next_text, true, next_cb, NULL) : NULL;
    if (S.next) lv_obj_align(S.next, LV_ALIGN_RIGHT_MID, 0, 0);
}

/* ---- 1. the language ------------------------------------------------------------ */

static const struct { const char *code, *name, *hello; } LANGS[] = {
    { "es", "Español", "Hola" }, { "en", "English", "Hello" }, { "de", "Deutsch", "Hallo" },
    { "fr", "Français", "Bonjour" }, { "it", "Italiano", "Ciao" }, { "pt", "Português (Brasil)", "Olá" },
};

static void lang_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    aos_lang_t langs[AOS_LANG_MAX];
    int n = aos_i18n_scan(langs, AOS_LANG_MAX);
    bool have = false;
    for (int k = 0; k < n; k++) have |= !strcmp(langs[k].code, LANGS[i].code);
    if (have || !strcmp(LANGS[i].code, "es")) {
        aos_i18n_set(LANGS[i].code);
        S.want_lang[0] = 0;
    } else {
        /* not on the card yet: English until the Store brings it (step 6) */
        aos_i18n_set("en");
        snprintf(S.want_lang, sizeof S.want_lang, "%s", LANGS[i].code);
    }
    show(ST_LANG);
}

static void page_lang(void)
{
    char hello[96];
    snprintf(hello, sizeof hello, "Hola · Hello · Hallo · Bonjour · Ciao · Olá");
    frame(hello, _("Elegí el idioma de la placa."), C_("asistente", "Seguir"));
    const char *cur = S.want_lang[0] ? S.want_lang : aos_i18n_current();
    for (size_t i = 0; i < sizeof LANGS / sizeof LANGS[0]; i++)
        row(S.body, NULL, LANGS[i].name, LANGS[i].hello, !strcmp(cur, LANGS[i].code), lang_cb, (void *)(intptr_t)i);
    if (S.want_lang[0]) note(S.body, _("Este idioma lo baja la Tienda cuando haya red: hasta entonces, en inglés."));
}

/* ---- 2. the screen -------------------------------------------------------------- */

static void target_place(void)
{
    if (!S.target) return;
    if (S.hit < TARGETS) {
        lv_obj_set_pos(S.target, S.want[S.hit].x - 40, S.want[S.hit].y - 40);
        lv_obj_remove_flag(S.target, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(S.target, LV_OBJ_FLAG_HIDDEN);
    }
}

/* the least-squares line through the five, axis by axis: want = a * meas + b */
static void fit(const int *m, const int *w, double *a, double *b)
{
    double sx = 0, sy = 0, sxx = 0, sxy = 0;
    for (int i = 0; i < TARGETS; i++) {
        sx += m[i];
        sy += w[i];
        sxx += (double)m[i] * m[i];
        sxy += (double)m[i] * w[i];
    }
    double d = TARGETS * sxx - sx * sx;
    *a = fabs(d) < 1e-6 ? 1.0 : (TARGETS * sxy - sx * sy) / d;
    *b = (sy - *a * sx) / TARGETS;
}

static void cal_finish(void)
{
    int mx[TARGETS], my[TARGETS], wx[TARGETS], wy[TARGETS];
    int worst = 0;
    for (int i = 0; i < TARGETS; i++) {
        mx[i] = S.meas[i].x; my[i] = S.meas[i].y;
        wx[i] = S.want[i].x; wy[i] = S.want[i].y;
        int e = abs(mx[i] - wx[i]) > abs(my[i] - wy[i]) ? abs(mx[i] - wx[i]) : abs(my[i] - wy[i]);
        if (e > worst) worst = e;
    }
    S.cal_done = true;
    /* each touch against its dot, for the log: what a board test reads back */
    char d[TARGETS * 16] = "";
    for (int i = 0, o = 0; i < TARGETS && o < (int)sizeof d; i++)
        o += snprintf(d + o, sizeof d - o, " %+d,%+d", mx[i] - wx[i], my[i] - wy[i]);
    aos_hal_log("setup", "touch test: worst %d px; each dot, x,y:%s", worst, d);
    if (worst <= 16) {
        /* measured with no correction and good as they come: none is needed,
         * whatever an earlier test left (the way back from a correction) */
        aos_hal_touch_cal_set(NULL);
        snprintf(S.cal_msg, sizeof S.cal_msg, _("La pantalla responde bien: el peor toque cayó a %d píxeles del punto."), worst);
        return;
    }
    double ax, bx, ay, by;
    fit(mx, wx, &ax, &bx);
    fit(my, wy, &ay, &by);
    /* the screen's pixels are the panel's while upright, as the assistant is */
    bool sane = ax > 0.85 && ax < 1.15 && ay > 0.85 && ay < 1.15 && fabs(bx) < 110 && fabs(by) < 110;
    int after = 0;
    for (int i = 0; i < TARGETS && sane; i++) {
        int ex = (int)lround(ax * mx[i] + bx) - wx[i], ey = (int)lround(ay * my[i] + by) - wy[i];
        if (abs(ex) > after) after = abs(ex);
        if (abs(ey) > after) after = abs(ey);
    }
    aos_hal_log("setup", "touch fit: x*%.3f%+.1f, y*%.3f%+.1f; %s, %d px after", ax, bx, ay, by,
                sane && after <= 20 ? "kept" : "refused", after);
    if (!sane || after > 20) {
        aos_hal_touch_cal_set(&S.old_cal);
        snprintf(S.cal_msg, sizeof S.cal_msg, "%s", _("Los toques no siguen una regla: probá de nuevo, apuntando al centro de cada punto."));
        return;
    }
    aos_touch_cal_t c = { (int16_t)lround(ax * 1024), (int16_t)lround(ay * 1024), (int16_t)lround(bx), (int16_t)lround(by) };
    aos_hal_touch_cal_set(&c);
    snprintf(S.cal_msg, sizeof S.cal_msg, _("Los toques caían hasta %d píxeles corridos: quedó corregido (ahora, %d)."), worst, after);
}

static void pad_pressed(lv_event_t *e)
{
    (void)e;
    if (S.hit >= TARGETS) return;
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    S.meas[S.hit++] = p;
    if (S.hit == TARGETS) {
        cal_finish();
        show(ST_SCREEN);
        return;
    }
    target_place();
    lv_label_set_text_fmt(S.pad_note, _("Tocá el centro del punto (%d de %d)"), S.hit + 1, TARGETS);
}

static void cal_start_cb(lv_event_t *e)
{
    (void)e;
    S.hit = 0;
    S.cal_done = false;
    aos_hal_touch_cal_get(&S.old_cal);
    aos_hal_touch_cal_set(NULL);                    /* measured as the panel gives them */
    S.want[0] = (lv_point_t){ INSET, INSET };
    S.want[1] = (lv_point_t){ S.W - INSET, INSET };
    S.want[2] = (lv_point_t){ S.W - INSET, S.H - INSET };
    S.want[3] = (lv_point_t){ INSET, S.H - INSET };
    S.want[4] = (lv_point_t){ S.W / 2, S.H / 2 };
    /* the whole screen takes the touch, with the target drawn on it */
    S.pad = lv_obj_create(S.root);
    lv_obj_remove_style_all(S.pad);
    lv_obj_set_size(S.pad, S.W, S.H);
    lv_obj_set_style_bg_color(S.pad, lv_color_hex(0x0B0E14), 0);
    lv_obj_set_style_bg_opa(S.pad, LV_OPA_COVER, 0);
    lv_obj_add_flag(S.pad, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(S.pad, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(S.pad, pad_pressed, LV_EVENT_PRESSED, NULL);
    S.pad_note = aos_label(S.pad, "", aos_font_body, AOS_C_DIM);
    lv_obj_align(S.pad_note, LV_ALIGN_CENTER, 0, 120);
    lv_label_set_text_fmt(S.pad_note, _("Tocá el centro del punto (%d de %d)"), 1, TARGETS);
    S.target = lv_obj_create(S.pad);
    lv_obj_remove_style_all(S.target);
    lv_obj_set_size(S.target, 80, 80);
    lv_obj_set_style_radius(S.target, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_color(S.target, AOS_C_ACCENT, 0);
    lv_obj_set_style_border_width(S.target, 6, 0);
    lv_obj_t *dot = lv_obj_create(S.target);
    lv_obj_remove_style_all(dot);
    lv_obj_set_size(dot, 16, 16);
    lv_obj_set_style_radius(dot, 8, 0);
    lv_obj_set_style_bg_color(dot, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    lv_obj_center(dot);
    aos_make_decorative(S.target);
    target_place();
}

static void page_screen(void)
{
    frame(_("La pantalla"), _("Tocá cinco puntos para ver si los toques caen donde deben, y poné dos dedos a la vez."),
          C_("asistente", "Seguir"));
    row(S.body, AOS_SYM_GESTURE_TAP_BUTTON, S.cal_done ? _("Probar de nuevo") : _("Probar los toques"),
        S.cal_done ? S.cal_msg : _("Cinco puntos: las cuatro esquinas y el centro"), S.cal_done, cal_start_cb, NULL);
    row(S.body, AOS_SYM_DRAG, _("Dos dedos a la vez"),
        S.two_ok ? _("Los dos dedos se ven: anda.") : _("Poné dos dedos en cualquier parte de la pantalla"), S.two_ok, NULL,
        NULL);
}

/* ---- 3. Wi-Fi --------------------------------------------------------------------- */

static void scan_main(void *arg)
{
    (void)arg;
    int n = aos_hal_net_scan(S.aps, MAX_APS);
    S.naps = n;
}

static void wifi_scan(void)
{
    if (S.naps == -2) return;
    S.naps = -2;
    if (!aos_hal_thread_start("setup_scan", scan_main, NULL, 6144, 3)) S.naps = -1;
}

static void entry_close(void)
{
    if (S.entry) lv_obj_delete(S.entry);
    S.entry = S.ta = S.kb = NULL;
}

static void entry_event(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_READY) {
        char text[96];
        snprintf(text, sizeof text, "%s", lv_textarea_get_text(S.ta));
        void (*done)(const char *) = S.entry_done;
        entry_close();
        if (done) done(text);
    } else if (code == LV_EVENT_CANCEL) {
        entry_close();
    }
}

/* a line of text, over the page, with the system's keyboard */
static void entry_open(const char *title, const char *text, int max, bool secret, void (*done)(const char *))
{
    entry_close();
    S.entry_done = done;
    S.entry = lv_obj_create(S.root);
    lv_obj_remove_style_all(S.entry);
    lv_obj_set_size(S.entry, S.W, S.H);
    lv_obj_set_style_bg_color(S.entry, lv_color_hex(0x121216), 0);
    lv_obj_set_style_bg_opa(S.entry, LV_OPA_COVER, 0);
    lv_obj_add_flag(S.entry, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(S.entry, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *t = aos_label(S.entry, title, aos_font_title, lv_color_white());
    lv_obj_set_width(t, S.W - 80);
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_align(t, LV_ALIGN_TOP_LEFT, 40, 90);
    S.ta = lv_textarea_create(S.entry);
    lv_textarea_set_one_line(S.ta, true);
    lv_textarea_set_password_mode(S.ta, secret);
    lv_textarea_set_max_length(S.ta, (uint32_t)max);
    lv_textarea_set_text(S.ta, text ? text : "");
    lv_obj_set_size(S.ta, S.W - 80, 88);
    lv_obj_align_to(S.ta, t, LV_ALIGN_OUT_BOTTOM_LEFT, 0, 24);
    lv_obj_set_style_text_font(S.ta, aos_font_body, 0);
    lv_obj_set_style_bg_color(S.ta, AOS_C_CARD, 0);
    lv_obj_set_style_text_color(S.ta, lv_color_white(), 0);
    lv_obj_set_style_border_width(S.ta, 0, 0);
    lv_obj_set_style_radius(S.ta, 20, 0);
    lv_obj_set_style_pad_hor(S.ta, 24, 0);
    lv_obj_set_style_pad_ver(S.ta, 22, 0);
    S.kb = lv_keyboard_create(S.entry);
    lv_obj_set_size(S.kb, S.W, S.H * 2 / 5);
    lv_obj_align(S.kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    aos_keyboard_style(S.kb, aos_font_body);
    lv_keyboard_set_textarea(S.kb, S.ta);
    lv_obj_add_event_cb(S.kb, entry_event, LV_EVENT_ALL, NULL);
}

static void join_done(const char *pass)
{
    if (!aos_hal_net_set_credentials(S.join, pass)) {
        aos_ui_toast(_("La contraseña WPA2 lleva de 8 a 63 caracteres"), 2500);
        return;
    }
    S.join_at = (uint32_t)aos_hal_uptime_ms();
    show(ST_WIFI);
}

static void ap_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= S.naps) return;
    snprintf(S.join, sizeof S.join, "%s", S.aps[i].ssid);
    if (!S.aps[i].secure) {
        join_done("");
        return;
    }
    char t[80];
    snprintf(t, sizeof t, _("Contraseña de \"%s\""), S.join);
    entry_open(t, "", 63, true, join_done);
}

static void rescan_cb(lv_event_t *e) { (void)e; wifi_scan(); show(ST_WIFI); }

static void wifi_fill(void)
{
    if (!S.wifi_list) return;
    lv_obj_clean(S.wifi_list);
    if (S.naps == -2) {
        note(S.wifi_list, _("Buscando redes…"));
        return;
    }
    if (S.naps <= 0) {
        note(S.wifi_list, S.naps < 0 ? _("No se pudo buscar: la radio no responde todavía.") : _("No encontré redes."));
    }
    for (int i = 0; i < S.naps; i++) {
        char v[16];
        snprintf(v, sizeof v, "%d dBm", S.aps[i].rssi);
        row(S.wifi_list, S.aps[i].secure ? AOS_SYM_LOCK : AOS_SYM_WIFI, S.aps[i].ssid, v, false, ap_cb, (void *)(intptr_t)i);
    }
    row(S.wifi_list, AOS_SYM_MAGNIFY, _("Buscar de nuevo"), NULL, false, rescan_cb, NULL);
}

static void page_wifi(void)
{
    bool conn = aos_hal_net_wifi_state() == AOS_NET_CONNECTED;
    frame(_("Wi-Fi"), _("Para la hora, la Tienda y las actualizaciones. Sólo redes de 2,4 GHz."),
          conn ? C_("asistente", "Seguir") : _("Saltar"));
    if (conn) {
        char v[96];
        snprintf(v, sizeof v, _("Conectada a %s (%s)"), aos_hal_net_ssid(), aos_hal_net_ip());
        row(S.body, AOS_SYM_WIFI, v, NULL, true, NULL, NULL);
        S.join_at = 0;
        return;
    }
    if (S.join_at) {
        char v[96];
        snprintf(v, sizeof v, _("Conectando a %s…"), S.join);
        S.wifi_note = note(S.body, v);
    }
    S.wifi_list = lv_obj_create(S.body);
    lv_obj_remove_style_all(S.wifi_list);
    lv_obj_set_size(S.wifi_list, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(S.wifi_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(S.wifi_list, 10, 0);
    if (S.naps == -3) wifi_scan();
    wifi_fill();
}

/* ---- 4. the time and the name ------------------------------------------------------------ */

static const struct { const char *name, *tz; } TZS[] = {
    { N_("Buenos Aires (UTC−3)"), "<-03>3" }, { N_("Santiago (UTC−4/−3)"), "<-04>4<-03>,M9.1.6/24,M4.1.6/24" },
    { N_("São Paulo (UTC−3)"), "<-03>3" }, { N_("Ciudad de México (UTC−6)"), "CST6" },
    { N_("Nueva York (UTC−5/−4)"), "EST5EDT,M3.2.0,M11.1.0" }, { N_("Madrid (UTC+1/+2)"), "CET-1CEST,M3.5.0,M10.5.0/3" },
    { N_("Londres (UTC+0/+1)"), "GMT0BST,M3.5.0/1,M10.5.0/2" }, { "UTC", "UTC0" },
};

static void tz_cb(lv_event_t *e)
{
    aos_hal_timezone_set(TZS[(int)(intptr_t)lv_event_get_user_data(e)].tz);
    show(ST_TIME);
}

static void name_done(const char *name)
{
    if (!aos_hal_device_name_set(name)) aos_ui_toast(_("Sólo a-z, 0-9 y guiones"), 2000);
    show(ST_TIME);
}

static void name_cb(lv_event_t *e)
{
    (void)e;
    entry_open(_("Nombre en la red"), aos_hal_device_name(), AOS_DEVICE_NAME_MAX, false, name_done);
}

static void page_time(void)
{
    frame(_("La hora y el nombre"), _("La hora llega por la red; elegí dónde estás. El nombre es como la encontrás en la red."),
          C_("asistente", "Seguir"));
    char v[64];
    snprintf(v, sizeof v, "%s.local", aos_hal_device_name());
    row(S.body, AOS_SYM_PENCIL, _("Nombre en la red"), v, false, name_cb, NULL);
    bool ticked = false;
    for (size_t i = 0; i < sizeof TZS / sizeof TZS[0]; i++) {
        bool on = !ticked && !strcmp(TZS[i].tz, aos_hal_timezone_get());
        ticked |= on;
        row(S.body, NULL, _(TZS[i].name), NULL, on, tz_cb, (void *)(intptr_t)i);
    }
}

/* ---- 5. the guide --------------------------------------------------------------------- */

static void page_guide(void)
{
    frame(_("Cómo se usa"), _("Lo mismo que un teléfono, con alguna cosa más."), C_("asistente", "Seguir"));
    static const struct { const char *glyph, *what, *how; } G[] = {
        { AOS_SYM_CHEVRON_UP, N_("Volver al inicio"), N_("Deslizá hacia arriba desde el borde de abajo. Lento y sosteniendo: las apps abiertas.") },
        { AOS_SYM_BELL, N_("Avisos y centro de control"), N_("Desde arriba hacia abajo: a la izquierda los avisos, a la derecha el centro de control (Wi-Fi, brillo, volumen, la música y por dónde suena).") },
        { AOS_SYM_MAGNIFY, N_("Buscar"), N_("En el inicio, deslizá hacia abajo desde el medio de la pantalla.") },
        { AOS_SYM_VIEW_GRID_OUTLINE, N_("Ordenar el inicio"), N_("Mantené apretado un ícono: se mueven, se arman carpetas y se agregan widgets con \"+ Widget\".") },
        { AOS_SYM_WEB, N_("Desde la computadora"), N_("El portal: abrí el nombre de la placa con .local en el navegador (por ejemplo p4os.local). Archivos, registro, actualizaciones y una página por app.") },
        { AOS_SYM_CLOCK_OUTLINE, N_("Reposo"), N_("Si la dejás quieta, en vez de apagarse muestra un reloj grande (Ajustes, Pantalla).") },
    };
    for (size_t i = 0; i < sizeof G / sizeof G[0]; i++) row(S.body, G[i].glyph, _(G[i].what), _(G[i].how), false, NULL, NULL);
}

/* ---- 6. the Store ------------------------------------------------------------------------ */

static void pick_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    S.pick[i] = !S.pick[i];
    show(ST_STORE);
}

/* what the ticked bundles name, against the catalogue: what is not
 * installed yet goes to the list the feeder queues */
static int collect(void)
{
    int n = aos_store_count(), added = 0, have = 0, unfit = 0;
    for (int i = 0; i < n; i++) {
        aos_store_app_t a;
        if (!aos_store_app(i, &a)) continue;
        /* src < 0: on the card already and listed by no source (put there by
         * hand), so there is nothing to bring - and nowhere to bring it from */
        if (a.have[0] || a.src < 0) { have++; continue; }
        if (!a.fits) { unfit++; continue; }
        for (int b = 0; b < NBUNDLES; b++) {
            if (!S.pick[b]) continue;
            bool hit = (BUNDLES[b].files && in_list(BUNDLES[b].files, a.file)) ||
                       (BUNDLES[b].cats && a.cat[0] && in_list(BUNDLES[b].cats, a.cat) && !a.system);
            if (hit) {
                pend_add(a.file);
                added++;
                break;
            }
        }
    }
    if (S.want_lang[0]) {
        char f[24];
        snprintf(f, sizeof f, "sys-lang-%s", S.want_lang);
        pend_add(f);
        snprintf(s_lang_pend, sizeof s_lang_pend, "%s", S.want_lang);
        added++;
    }
    aos_hal_log("setup", "%d to install (catalogue %d, %d installed already, %d not for this firmware)", added, n, have,
                unfit);
    return added;
}

static void install_cb(lv_event_t *e)
{
    (void)e;
    int n = collect();
    if (n && !s_feeder) s_feeder = lv_timer_create(feed, 1000, NULL);
    S.queued = true;
    char t[96];
    snprintf(t, sizeof t, _("%d para instalar: siguen en segundo plano"), n);
    aos_ui_toast(t, 2500);
    show(ST_DONE);
}

static void page_store(void)
{
    bool net = aos_hal_net_state() == AOS_NET_CONNECTED;
    frame(_("Apps"), _("La placa trae lo básico; el resto se instala desde la Tienda, en la tarjeta."), _("Saltar"));
    if (!net) {
        note(S.body, _("Sin red no hay Tienda: cuando la tengas, abrí la Tienda desde el inicio."));
        return;
    }
    aos_store_status_t st;
    aos_store_status(&st);
    if (!aos_store_count()) {
        if (!st.busy && S.store_seen == 0) aos_store_refresh();
        S.store_seen = 1;
        note(S.body, _("Leyendo el catálogo…"));
        return;
    }
    bool any = S.want_lang[0] != 0;
    for (int b = 0; b < NBUNDLES; b++) {
        row(S.body, NULL, _(BUNDLES[b].name), _(BUNDLES[b].about), S.pick[b], pick_cb, (void *)(intptr_t)b);
        any |= S.pick[b];
    }
    if (S.want_lang[0]) note(S.body, _("Y el idioma que elegiste, que se pone solo cuando llega."));
    note(S.body, _("Se bajan de a una mientras usás la placa; la Tienda muestra cómo van."));
    /* the button below installs what is ticked; with nothing ticked it skips */
    if (any && S.next) {
        lv_obj_remove_event_cb(S.next, next_cb);
        lv_obj_add_event_cb(S.next, install_cb, LV_EVENT_CLICKED, NULL);
        lv_label_set_text(lv_obj_get_child(S.next, 0), _("Instalar"));
    }
}

/* ---- 7. done ------------------------------------------------------------------------------ */

static void finish_cb(lv_event_t *e)
{
    (void)e;
    aos_hal_pref_set_i32("setup", 1);
    if (S.timer) lv_timer_delete(S.timer);
    S.timer = NULL;
    lv_obj_delete(S.root);
    S.root = NULL;
}

static void page_done(void)
{
    frame(_("Listo"), _("La placa es tuya. Todo esto se cambia después en Ajustes."), NULL);
    row(S.body, AOS_SYM_COG, _("Ajustes"), _("Idioma, Wi-Fi, pantalla, sonido, el portal y más"), false, NULL, NULL);
    row(S.body, AOS_SYM_DOWNLOAD, _("La Tienda"), _("Juegos y herramientas para la tarjeta, y las actualizaciones"), false, NULL, NULL);
    if (s_npend == 1) {
        note(S.body, _("Falta una app por bajar: sigue sola."));
    } else if (s_npend) {
        char t[96];
        snprintf(t, sizeof t, _("Faltan %d apps por bajar: siguen solas."), s_npend);
        note(S.body, t);
    }
    lv_obj_t *b = button(S.body, _("Empezar"), true, finish_cb, NULL);
    lv_obj_set_style_align(b, LV_ALIGN_CENTER, 0);
}

/* ---- the timer: the two fingers, the scan, the connection, the catalogue ------------------ */

static void tick(lv_timer_t *t)
{
    (void)t;
    if (!S.root) return;
    if (S.step == ST_SCREEN && !S.pad && !S.two_ok) {
        aos_touch_frame_n_t f;
        if (aos_hal_touch_frame_n(&f) && f.count >= 2) {
            S.two_ok = true;
            aos_hal_log("setup", "two fingers: %d at once", f.count);
            show(ST_SCREEN);
        }
    } else if (S.step == ST_WIFI && !S.entry) {
        static int last = -9;
        if (S.naps != last && S.naps != -2) {
            last = S.naps;
            wifi_fill();
        } else if (S.naps == -2) {
            last = -2;
        }
        if (S.join_at) {
            if (aos_hal_net_wifi_state() == AOS_NET_CONNECTED) {
                show(ST_WIFI);
            } else if ((uint32_t)aos_hal_uptime_ms() - S.join_at > 25000) {
                S.join_at = 0;
                aos_ui_toast(_("No se pudo conectar: revisá la contraseña"), 3000);
                show(ST_WIFI);
            }
        }
    } else if (S.step == ST_STORE && S.store_seen == 1 && aos_store_count()) {
        S.store_seen = 2;
        show(ST_STORE);
    }
}

static void show(int step)
{
    if (!S.root) return;
    S.step = step;
    entry_close();
    switch (step) {
    case ST_LANG:   page_lang(); break;
    case ST_SCREEN: page_screen(); break;
    case ST_WIFI:   page_wifi(); break;
    case ST_TIME:   page_time(); break;
    case ST_GUIDE:  page_guide(); break;
    case ST_STORE:  page_store(); break;
    default:        page_done(); break;
    }
}

/* ---- aos_internal.h ------------------------------------------------------------------------- */

void aos_setup_start(void)
{
    if (S.root) return;
    memset(&S, 0, sizeof S);
    S.naps = -3;
    for (int b = 0; b < NBUNDLES; b++) S.pick[b] = BUNDLES[b].on;
    const aos_geo_t *g = aos_ui_geo();
    S.W = g->w;
    S.H = g->h;
    S.root = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(S.root);
    lv_obj_set_size(S.root, S.W, S.H);
    lv_obj_set_style_bg_color(S.root, lv_color_hex(0x0B0E14), 0);
    lv_obj_set_style_bg_grad_color(S.root, lv_color_hex(0x1B2A4A), 0);
    lv_obj_set_style_bg_grad_dir(S.root, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(S.root, LV_OPA_COVER, 0);
    lv_obj_add_flag(S.root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(S.root, LV_OBJ_FLAG_SCROLLABLE);
    S.timer = lv_timer_create(tick, 300, NULL);
    show(ST_LANG);
}

bool aos_setup_open(void) { return S.root != NULL; }

void aos_setup_check(void)
{
    int32_t done = 0;
    if (aos_hal_pref_get_i32("setup", &done) && done) return;
    /* a board that already has its network was set up before this existed */
    if (aos_hal_net_has_credentials()) {
        aos_hal_pref_set_i32("setup", 1);
        return;
    }
    aos_setup_start();
}
