/*
 * P4OS - ScummVM: the list of games.
 *
 * A row per folder of /sdcard/scummvm with the name ScummVM gave the game,
 * the last played first. Folders that are new or changed are named by
 * ScummVM's detection (detect.so) in a thread of the app's, after the
 * Store's packs waiting to be unpacked; the list says what it is doing
 * meanwhile and builds itself again when the thread is done.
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

#define ROWS_MAX 200

extern volatile int svm_pak_progress;

struct svm_lib {
    svm_games_t games;
    lv_obj_t *page, *list, *status, *count;
    lv_obj_t *rows[ROWS_MAX];
    int nrows;
    /* the thread's work and what it reports */
    volatile bool busy, done;
    volatile int phase;             /* 1 unpacking, 2 naming */
    char what[96];
    svm_games_t found;
    char err[160];
    aos_pad_t pad;
    aos_pad_menu_t pm;
};

static const char *engine_name(const char *e)
{
    if (!strcmp(e, "scumm")) return "LucasArts (SCUMM)";
    if (!strcmp(e, "agi")) return "Sierra (AGI)";
    if (!strcmp(e, "sci")) return "Sierra (SCI)";
    if (!strcmp(e, "sky")) return "Revolution (Sky)";
    if (!strcmp(e, "queen")) return "IBI (Queen)";
    if (!strcmp(e, "lure")) return "Revolution (Lure)";
    if (!strcmp(e, "drascula")) return "Alcachofa Soft (Drascula)";
    return e;
}

static uint32_t engine_color(const char *e)
{
    if (!strcmp(e, "scumm")) return 0x5E5CE6;
    if (!strcmp(e, "agi")) return 0xFF9F0A;
    if (!strcmp(e, "sci")) return 0xFF453A;
    if (!strcmp(e, "sky")) return 0x40C8E0;
    if (!strcmp(e, "queen")) return 0x30D158;
    if (!strcmp(e, "lure")) return 0xBF5AF2;
    if (!strcmp(e, "drascula")) return 0xFF375F;
    return 0x8E8E93;
}

/* ---------------------------------------------------------------------------
 * The thread: packs, then naming
 * ------------------------------------------------------------------------ */

static void work_main(void *arg)
{
    svm_lib_t *l = arg;
    char name[120];
    l->phase = 1;
    while (svm_pak_next(name, sizeof name)) {
        snprintf(l->what, sizeof l->what, "%.95s", name);
        if (!svm_pak_unpack(name, l->err, sizeof l->err)) break;
    }
    l->phase = 2;
    svm_games_scan(&l->found);
    bool changed = false;
    for (int i = 0; i < l->found.n; i++) {
        svm_game_t *g = &l->found.v[i];
        if (g->target[0]) continue;
        snprintf(l->what, sizeof l->what, "%s", g->folder);
        if (!svm_mod_detect(g->folder, g)) {
            /* not a game ScummVM knows: listed by its folder, to be tried
             * again when its files change */
            g->engine[0] = 0;
            snprintf(g->target, sizeof g->target, "-");
        }
        changed = true;
    }
    svm_mod_close();
    if (changed || l->found.n) svm_games_save(&l->found);
    l->done = true;
}

static void work_start(svm_lib_t *l)
{
    if (l->busy) return;
    l->busy = true;
    l->done = false;
    l->phase = 0;
    l->what[0] = 0;
    l->err[0] = 0;
    if (!aos_hal_thread_start("svm_lib", work_main, l, 16384, 3)) {
        l->busy = false;
        l->done = false;
    }
}

/* ---------------------------------------------------------------------------
 * The list
 * ------------------------------------------------------------------------ */

static int game_cmp(const void *pa, const void *pb)
{
    const svm_game_t *a = pa, *b = pb;
    bool ka = a->engine[0], kb = b->engine[0];
    if (ka != kb) return ka ? -1 : 1;
    if (a->last != b->last) return a->last > b->last ? -1 : 1;
    return strcasecmp(a->desc, b->desc);
}

static void row_cb(lv_event_t *e)
{
    svm_app_t *a = lv_event_get_user_data(e);
    svm_lib_t *l = a->L;
    if (!l || l->busy) return;
    int i = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    if (i < 0 || i >= l->games.n) return;
    svm_game_t *g = &l->games.v[i];
    if (!g->engine[0]) {
        aos_ui_toast(_("ScummVM no reconoce los archivos de esta carpeta"), 2500);
        return;
    }
    /* the last played goes first next time */
    uint32_t top = 0;
    for (int k = 0; k < l->games.n; k++)
        if (l->games.v[k].last > top) top = l->games.v[k].last;
    g->last = top + 1;
    svm_games_save(&l->games);
    svm_game_t copy = *g;
    svm_lib_destroy(a);
    svm_game_open(a, &copy);
}

static void set_cb(lv_event_t *e)
{
    svm_app_t *a = lv_event_get_user_data(e);
    if (a->L && a->L->busy) return;
    svm_lib_destroy(a);
    svm_set_show(a);
}

static void again_cb(lv_event_t *e)
{
    svm_app_t *a = lv_event_get_user_data(e);
    if (!a->L || a->L->busy) return;
    /* forget the names: every folder is named again */
    for (int i = 0; i < a->L->games.n; i++) a->L->games.v[i].stamp = 0;
    svm_games_save(&a->L->games);
    work_start(a->L);
    svm_lib_resize(a);
}

static lv_obj_t *box(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static lv_obj_t *small_button(lv_obj_t *parent, const char *text, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_height(b, 64);
    lv_obj_set_style_radius(b, 32, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(SVM_C_CARD), 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_hor(b, 22, 0);
    lv_obj_t *t = lv_label_create(b);
    lv_label_set_text(t, text);
    lv_obj_set_style_text_font(t, aos_font_small, 0);
    lv_obj_set_style_text_color(t, lv_color_hex(0xFFFFFF), 0);
    lv_obj_center(t);
    lv_obj_set_width(b, LV_SIZE_CONTENT);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    return b;
}

static void build(svm_app_t *a)
{
    svm_lib_t *l = a->L;
    lv_obj_clean(a->root);
    l->nrows = 0;
    int w = lv_obj_get_width(a->root), h = lv_obj_get_height(a->root);
    bool land = w > h;

    l->page = box(a->root);
    lv_obj_set_size(l->page, w, h);
    lv_obj_set_style_bg_color(l->page, lv_color_hex(SVM_C_BG), 0);
    lv_obj_set_style_bg_opa(l->page, LV_OPA_COVER, 0);
    lv_obj_set_flex_flow(l->page, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_hor(l->page, land ? 48 : 28, 0);
    lv_obj_set_style_pad_top(l->page, 20, 0);
    lv_obj_set_style_pad_row(l->page, 12, 0);

    lv_obj_t *head = box(l->page);
    lv_obj_set_size(head, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(head, 12, 0);
    lv_obj_t *col = box(head);
    lv_obj_set_flex_grow(col, 1);
    lv_obj_set_height(col, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_t *title = lv_label_create(col);
    lv_label_set_text(title, "ScummVM");
    lv_obj_set_style_text_font(title, aos_font_title, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(0xFFFFFF), 0);
    l->count = lv_label_create(col);
    lv_obj_set_style_text_font(l->count, aos_font_small, 0);
    lv_obj_set_style_text_color(l->count, lv_color_hex(0x8E8E93), 0);
    lv_obj_t *again = small_button(head, LV_SYMBOL_REFRESH, again_cb, a);
    lv_obj_t *gear = small_button(head, LV_SYMBOL_SETTINGS "  ", set_cb, a);
    lv_label_set_text(lv_obj_get_child(gear, 0), LV_SYMBOL_SETTINGS);

    l->status = lv_label_create(l->page);
    lv_obj_set_width(l->status, LV_PCT(100));
    lv_label_set_long_mode(l->status, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(l->status, aos_font_small, 0);
    lv_obj_set_style_text_color(l->status, lv_color_hex(0xFFD60A), 0);
    lv_obj_add_flag(l->status, LV_OBJ_FLAG_HIDDEN);

    l->list = lv_obj_create(l->page);
    lv_obj_remove_style_all(l->list);
    lv_obj_set_width(l->list, LV_PCT(100));
    lv_obj_set_flex_grow(l->list, 1);
    lv_obj_add_flag(l->list, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_flex_flow(l->list, land ? LV_FLEX_FLOW_ROW_WRAP : LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(l->list, 14, 0);
    lv_obj_set_style_pad_column(l->list, 14, 0);
    lv_obj_set_style_pad_bottom(l->list, 28, 0);
    lv_obj_set_scroll_dir(l->list, LV_DIR_VER);

    qsort(l->games.v, (size_t)l->games.n, sizeof l->games.v[0], game_cmp);
    int known = 0;
    int row_w = land ? (w - 96 - 14) / 2 : w - 56;
    for (int i = 0; i < l->games.n && l->nrows < ROWS_MAX; i++) {
        svm_game_t *g = &l->games.v[i];
        if (g->engine[0]) known++;
        lv_obj_t *r = lv_obj_create(l->list);
        lv_obj_remove_style_all(r);
        lv_obj_set_size(r, row_w, 118);
        lv_obj_set_style_bg_color(r, lv_color_hex(SVM_C_CARD), 0);
        lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(r, lv_color_hex(0x2C2C3A), LV_STATE_PRESSED);
        lv_obj_set_style_radius(r, 20, 0);
        lv_obj_set_style_pad_all(r, 18, 0);
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_user_data(r, (void *)(intptr_t)i);
        lv_obj_add_event_cb(r, row_cb, LV_EVENT_CLICKED, a);

        lv_obj_t *dot = box(r);
        lv_obj_set_size(dot, 14, 82);
        lv_obj_set_style_radius(dot, 7, 0);
        lv_obj_set_style_bg_color(dot, lv_color_hex(engine_color(g->engine)), 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
        lv_obj_align(dot, LV_ALIGN_LEFT_MID, 0, 0);

        /* "Beneath a Steel Sky (v0.0348 Floppy/DOS)": the name on top,
         * the version under it */
        char name[96], variant[64] = "";
        snprintf(name, sizeof name, "%s", g->desc);
        char *par = strrchr(name, '(');
        if (par && par > name && par[-1] == ' ' && name[strlen(name) - 1] == ')') {
            snprintf(variant, sizeof variant, "%.*s", (int)(strlen(par) - 2), par + 1);
            par[-1] = 0;
        }
        lv_obj_t *t = lv_label_create(r);
        lv_obj_set_size(t, row_w - 36 - 34, lv_font_get_line_height(aos_font_body));
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
        lv_label_set_text(t, name);
        lv_obj_set_style_text_font(t, aos_font_body, 0);
        lv_obj_set_style_text_color(t, lv_color_hex(g->engine[0] ? 0xFFFFFF : 0x8E8E93), 0);
        lv_obj_align(t, LV_ALIGN_TOP_LEFT, 34, 0);

        char sub[200];
        if (g->engine[0] && variant[0]) snprintf(sub, sizeof sub, "%s  ·  %s", variant, engine_name(g->engine));
        else if (g->engine[0]) snprintf(sub, sizeof sub, "%s  ·  %s", engine_name(g->engine), g->folder);
        else snprintf(sub, sizeof sub, "%s  ·  %s", _("No reconocido"), g->folder);
        lv_obj_t *s = lv_label_create(r);
        lv_obj_set_size(s, row_w - 36 - 34, lv_font_get_line_height(aos_font_small));
        lv_label_set_long_mode(s, LV_LABEL_LONG_MODE_DOTS);
        lv_label_set_text(s, sub);
        lv_obj_set_style_text_font(s, aos_font_small, 0);
        lv_obj_set_style_text_color(s, lv_color_hex(0x8E8E93), 0);
        lv_obj_align(s, LV_ALIGN_BOTTOM_LEFT, 34, 0);
        l->rows[l->nrows++] = r;
    }

    char c[80];
    if (known == 1) snprintf(c, sizeof c, "%s", _("1 juego"));
    else snprintf(c, sizeof c, _("%d juegos"), known);
    lv_label_set_text(l->count, c);

    if (!l->games.n && !l->busy) {
        lv_obj_t *t = lv_label_create(l->list);
        lv_obj_set_width(t, LV_PCT(100));
        lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_font(t, aos_font_small, 0);
        lv_obj_set_style_text_color(t, lv_color_hex(0xC7C7CC), 0);
        lv_obj_set_style_text_line_space(t, 6, 0);
        lv_label_set_text(t, _("No hay juegos todavía.\n\n"
                               "Copiá cada juego en una carpeta propia dentro de scummvm/ en la tarjeta "
                               "(por ejemplo scummvm/monkey/), con sus archivos tal como vienen: "
                               "ScummVM lo reconoce solo.\n\n"
                               "En la Tienda están los juegos libres que ScummVM puede repartir: "
                               "Beneath a Steel Sky, Flight of the Amazon Queen, "
                               "Lure of the Temptress y Drascula."));
    }
    /* the joystick walks the rows (as many as its menu holds) and the two
     * buttons on top */
    lv_obj_t *items[AOS_PAD_MENU_MAX];
    int n = 0;
    for (int i = 0; i < l->nrows && n < AOS_PAD_MENU_MAX - 2; i++) items[n++] = l->rows[i];
    items[n++] = again;
    items[n++] = gear;
    aos_pad_menu_set(&l->pm, items, n, 0);
}

static void status_update(svm_lib_t *l)
{
    if (!l->status) return;
    if (!l->busy && !l->err[0]) {
        lv_obj_add_flag(l->status, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    char t[200];
    if (l->err[0] && !l->busy) snprintf(t, sizeof t, "%s", l->err);
    else if (l->phase == 1) snprintf(t, sizeof t, _("Desempacando %s... %d%%"), l->what, svm_pak_progress);
    else if (l->what[0]) snprintf(t, sizeof t, _("Reconociendo %s..."), l->what);
    else snprintf(t, sizeof t, "%s", _("Buscando juegos..."));
    lv_label_set_text(l->status, t);
    lv_obj_remove_flag(l->status, LV_OBJ_FLAG_HIDDEN);
}

void svm_lib_show(svm_app_t *a)
{
    a->scr = SVM_SCR_LIB;
    if (!a->L) {
        a->L = calloc(1, sizeof *a->L);
        if (!a->L) return;
    }
    svm_lib_t *l = a->L;
    svm_games_scan(&l->games);
    aos_pad_reset(&l->pad, lv_tick_get());
    build(a);
    /* anything new or changed on the card (or a pack waiting): name it */
    bool unknown = false;
    for (int i = 0; i < l->games.n; i++)
        if (!l->games.v[i].target[0]) unknown = true;
    char pak[120];
    if (unknown || svm_pak_next(pak, sizeof pak)) work_start(l);
    status_update(l);
}

void svm_lib_resize(svm_app_t *a)
{
    if (a->L) {
        build(a);
        status_update(a->L);
    }
}

void svm_lib_destroy(svm_app_t *a)
{
    svm_lib_t *l = a->L;
    if (!l) return;
    /* the thread holds the list: wait for it (a detection takes a second) */
    while (l->busy && !l->done) aos_hal_sleep_ms(20);
    aos_pad_menu_clear(&l->pm);
    svm_games_free(&l->games);
    svm_games_free(&l->found);
    lv_obj_clean(a->root);
    free(l);
    a->L = NULL;
}

void svm_lib_tick(svm_app_t *a)
{
    svm_lib_t *l = a->L;
    if (!l) return;
    if (l->busy) {
        status_update(l);
        if (l->done) {
            l->busy = false;
            svm_games_free(&l->games);
            l->games = l->found;
            memset(&l->found, 0, sizeof l->found);
            build(a);
            status_update(l);
        }
        return;
    }
    aos_pad_update(&l->pad, lv_tick_get());
    aos_pad_menu_step(&l->pm, &l->pad);
}
