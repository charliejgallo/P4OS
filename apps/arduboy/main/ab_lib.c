/*
 * P4OS - Arduboy: the list of games.
 *
 * A card per game, the last played first: its picture (the package's
 * banner or cart image, or the picture beside a .hex in its folder), its
 * title and author, and "FX" when it brings data for the FX flash. One
 * column upright, two lying down. A tap plays it.
 *
 * The card is read in a thread of its own (ab_scan reads every package's
 * info.json and takes its picture out to the cache), and so are the
 * pictures (aos_hal_image_decode is slow by LVGL's measure); the timer
 * puts each on its card as it comes. The thread is waited for when the
 * app closes.
 *
 * A gamepad goes through the cards with the d-pad, A plays.
 */
#include "ab.h"

#include "aos_app.h"
#include "aos_hal.h"
#include "aos_ui.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_pad.h"
#include "aos_sys_glyphs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define THUMB_W 192
#define THUMB_H 96

typedef struct {
    uint16_t      *px;
    int            w, h;
    volatile bool  ready;
    bool           shown;
    lv_image_dsc_t dsc;
} thumb_t;

struct ab_lib {
    ab_game_t     *games;
    thumb_t       *thumbs;
    int            n;
    volatile bool  scanning, scanned, stop, thread_done;
    bool           built;

    lv_obj_t      *scr;
    lv_obj_t      *list;
    lv_obj_t     **card;
    lv_obj_t     **img;
    lv_obj_t      *refresh;

    aos_pad_t      pad;
    int            sel;
    bool           shown;
};

/* ---------------------------------------------------------------------------
 * The thread
 * ------------------------------------------------------------------------ */

static void scan_thread(void *arg)
{
    ab_lib_t *L = arg;
    L->n = ab_scan(L->games, AB_GAMES_MAX);
    __atomic_store_n(&L->scanned, true, __ATOMIC_RELEASE);
    for (int i = 0; i < L->n && !L->stop; i++) {
        if (!L->games[i].image[0]) continue;
        int w = 0, h = 0;
        uint16_t *px = aos_hal_image_decode(L->games[i].image, 0, 0, THUMB_W, THUMB_H, true, &w, &h, NULL, NULL);
        if (!px) continue;
        L->thumbs[i].px = px;
        L->thumbs[i].w = w;
        L->thumbs[i].h = h;
        __atomic_store_n(&L->thumbs[i].ready, true, __ATOMIC_RELEASE);
    }
    L->scanning = false;
    __atomic_store_n(&L->thread_done, true, __ATOMIC_RELEASE);
}

static void thumbs_free(ab_lib_t *L)
{
    if (!L->thumbs) return;
    for (int i = 0; i < AB_GAMES_MAX; i++) {
        if (L->thumbs[i].px) aos_hal_image_free(L->thumbs[i].px);
    }
    memset(L->thumbs, 0, sizeof(thumb_t) * AB_GAMES_MAX);
}

static void wait_thread(ab_lib_t *L)
{
    if (!L->scanning) return;
    L->stop = true;
    for (int i = 0; i < 400 && !L->thread_done; i++) aos_hal_sleep_ms(10);
}

static void scan_start(ab_lib_t *L)
{
    wait_thread(L);
    thumbs_free(L);
    L->n = 0;
    L->scanned = false;
    L->stop = false;
    L->thread_done = false;
    L->built = false;
    L->scanning = true;
    if (!aos_hal_thread_start("ab_scan", scan_thread, L, 12 * 1024, 2)) {
        L->scanning = false;
        L->n = ab_scan(L->games, AB_GAMES_MAX);
        L->scanned = true;
        L->thread_done = true;
    }
}

/* ---------------------------------------------------------------------------
 * The screen
 * ------------------------------------------------------------------------ */

static lv_obj_t *plain(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static lv_obj_t *label(lv_obj_t *parent, const char *text, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    return l;
}

static void card_cb(lv_event_t *e)
{
    ab_app_t *a = lv_event_get_user_data(e);
    ab_lib_t *L = a->L;
    int i = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    if (!L || i < 0 || i >= L->n) return;
    ab_game_t g = L->games[i];
    /* the played one goes first next time (not while the thread still
     * puts pictures in by index) */
    if (i > 0 && !L->scanning) {
        ab_game_t t = L->games[i];
        thumb_t th = L->thumbs[i];
        memmove(&L->games[1], &L->games[0], sizeof(ab_game_t) * (size_t)i);
        memmove(&L->thumbs[1], &L->thumbs[0], sizeof(thumb_t) * (size_t)i);
        L->games[0] = t;
        L->thumbs[0] = th;
    }
    L->sel = 0;
    if (L->scr) {
        lv_obj_delete_async(L->scr);
        L->scr = NULL;
        L->list = NULL;
    }
    ab_play_open(a, &g);
}

static void refresh_cb(lv_event_t *e)
{
    ab_app_t *a = lv_event_get_user_data(e);
    ab_lib_t *L = a->L;
    if (L && !L->scanning) {
        /* the cards show the pictures about to be freed: they go first */
        lv_obj_clean(L->list);
        free(L->card);
        free(L->img);
        L->card = NULL;
        L->img = NULL;
        L->built = false;
        L->sel = 0;
        scan_start(L);
        label(L->list, _("Buscando juegos..."), aos_font_body, AB_C_DIM);
    }
}

static void mark(ab_lib_t *L, bool on)
{
    if (L->sel < 0 || L->sel >= L->n || !L->card || !L->card[L->sel]) return;
    lv_obj_t *o = L->card[L->sel];
    lv_obj_set_style_outline_width(o, on ? 5 : 0, 0);
    lv_obj_set_style_outline_pad(o, on ? 4 : 0, 0);
    lv_obj_set_style_outline_color(o, lv_color_white(), 0);
    lv_obj_set_style_outline_opa(o, LV_OPA_COVER, 0);
}

static void build_list(ab_app_t *a)
{
    ab_lib_t *L = a->L;
    lv_obj_clean(L->list);
    free(L->card);
    free(L->img);
    L->card = calloc((size_t)(L->n ? L->n : 1), sizeof(lv_obj_t *));
    L->img = calloc((size_t)(L->n ? L->n : 1), sizeof(lv_obj_t *));
    L->built = true;
    int W = lv_obj_get_width(a->root), H = lv_obj_get_height(a->root);
    bool land = W > H;
    lv_obj_t *count = lv_obj_get_child(L->scr, 1);
    if (count) {
        char t[48];
        snprintf(t, sizeof t, L->n == 1 ? _("%d juego") : _("%d juegos"), L->n);
        lv_label_set_text(count, L->n ? t : "");
    }
    if (!L->n) {
        lv_obj_t *box = plain(L->list);
        lv_obj_set_width(box, LV_PCT(100));
        lv_obj_set_height(box, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_all(box, 30, 0);
        lv_obj_set_style_pad_row(box, 18, 0);
        lv_obj_set_style_bg_color(box, lv_color_hex(AB_C_CARD), 0);
        lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(box, 24, 0);
        label(box, AOS_SYM_GAMEPAD_VARIANT, &aos_sym_72, AB_C_ACCENT);
        lv_obj_t *t = label(box, _("No hay juegos en la tarjeta"), aos_font_title, AB_C_TEXT);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_width(t, LV_PCT(100));
        char p[200];
        snprintf(p, sizeof p, _("Poné los juegos (.hex o .arduboy) en la carpeta %s de la tarjeta, sueltos o "
                                "una carpeta por juego. Hay muchos libres en la comunidad de Arduboy."),
                 "arduboy/");
        lv_obj_t *d = label(box, p, aos_font_body, AB_C_DIM);
        lv_label_set_long_mode(d, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_width(d, LV_PCT(100));
        return;
    }
    int cw = land ? (W - 24 * 2 - 20) / 2 : W - 48;
    for (int i = 0; i < L->n; i++) {
        const ab_game_t *g = &L->games[i];
        lv_obj_t *c = plain(L->list);
        lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(c, cw, THUMB_H + 32);
        lv_obj_set_style_bg_color(c, lv_color_hex(AB_C_CARD), 0);
        lv_obj_set_style_bg_color(c, lv_color_hex(AB_C_CARD2), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(c, 22, 0);
        lv_obj_set_user_data(c, (void *)(intptr_t)i);
        lv_obj_add_event_cb(c, card_cb, LV_EVENT_CLICKED, a);
        L->card[i] = c;

        /* the picture's frame: black, the size of the thumbnail */
        lv_obj_t *fr = plain(c);
        lv_obj_set_pos(fr, 16, 16);
        lv_obj_set_size(fr, THUMB_W, THUMB_H);
        lv_obj_set_style_bg_color(fr, lv_color_hex(0x000000), 0);
        lv_obj_set_style_bg_opa(fr, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(fr, 10, 0);
        lv_obj_set_style_clip_corner(fr, true, 0);
        lv_obj_remove_flag(fr, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(fr, LV_OBJ_FLAG_EVENT_BUBBLE);
        lv_obj_t *ph = label(fr, AOS_SYM_GAMEPAD_VARIANT, &aos_sym_44, 0x3A3A48);
        lv_obj_center(ph);
        lv_obj_t *im = lv_image_create(fr);
        lv_obj_center(im);
        lv_obj_add_flag(im, LV_OBJ_FLAG_HIDDEN);
        L->img[i] = im;
        L->thumbs[i].shown = false;

        int tx = 16 + THUMB_W + 20, tw = cw - tx - 16;
        lv_obj_t *t = label(c, g->title, aos_font_body, AB_C_TEXT);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_size(t, tw, lv_font_get_line_height(aos_font_body));
        lv_obj_set_pos(t, tx, 28);
        lv_obj_t *au = label(c, g->author[0] ? g->author : (g->pkg ? ".arduboy" : ".hex"), aos_font_caption, AB_C_DIM);
        lv_label_set_long_mode(au, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_size(au, tw, lv_font_get_line_height(aos_font_caption));
        lv_obj_set_pos(au, tx, 70);
        if (g->fx) {
            lv_obj_t *fx = plain(c);
            lv_obj_set_size(fx, 54, 30);
            lv_obj_set_pos(fx, tx, 100);
            lv_obj_set_style_radius(fx, 8, 0);
            lv_obj_set_style_bg_color(fx, lv_color_hex(0x30507A), 0);
            lv_obj_set_style_bg_opa(fx, LV_OPA_COVER, 0);
            lv_obj_t *l = label(fx, "FX", aos_font_caption, 0xDDEBFF);
            lv_obj_center(l);
        }
    }
    if (L->sel >= L->n) L->sel = 0;
    if (L->shown) mark(L, true);
}

static void put_thumbs(ab_lib_t *L)
{
    if (!L->built || !L->img) return;
    for (int i = 0; i < L->n; i++) {
        thumb_t *t = &L->thumbs[i];
        if (t->shown || !__atomic_load_n(&t->ready, __ATOMIC_ACQUIRE) || !L->img[i]) continue;
        memset(&t->dsc, 0, sizeof t->dsc);
        t->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        t->dsc.header.cf = LV_COLOR_FORMAT_RGB565;
        t->dsc.header.w = (uint32_t)t->w;
        t->dsc.header.h = (uint32_t)t->h;
        t->dsc.header.stride = (uint32_t)t->w * 2;
        t->dsc.data_size = (uint32_t)(t->w * t->h * 2);
        t->dsc.data = (const uint8_t *)t->px;
        lv_image_set_src(L->img[i], &t->dsc);
        lv_obj_remove_flag(L->img[i], LV_OBJ_FLAG_HIDDEN);
        t->shown = true;
    }
}

void ab_lib_show(ab_app_t *a)
{
    ab_lib_t *L = a->L;
    if (!L) {
        L = lv_malloc_zeroed(sizeof *L);
        if (!L) return;
        L->games = ab_psram(sizeof(ab_game_t) * AB_GAMES_MAX);
        L->thumbs = ab_psram(sizeof(thumb_t) * AB_GAMES_MAX);
        if (!L->games || !L->thumbs) {
            free(L->games);
            free(L->thumbs);
            lv_free(L);
            return;
        }
        memset(L->thumbs, 0, sizeof(thumb_t) * AB_GAMES_MAX);
        a->L = L;
        scan_start(L);
    }
    if (L->scr) lv_obj_delete(L->scr);
    int W = lv_obj_get_width(a->root), H = lv_obj_get_height(a->root);
    L->scr = plain(a->root);
    lv_obj_set_size(L->scr, W, H);
    lv_obj_set_style_bg_color(L->scr, lv_color_hex(AB_C_BG), 0);
    lv_obj_set_style_bg_opa(L->scr, LV_OPA_COVER, 0);

    lv_obj_t *title = label(L->scr, "Arduboy", aos_font_title, AB_C_TEXT);
    lv_obj_set_pos(title, 28, 26);
    lv_obj_t *count = label(L->scr, "", aos_font_small, AB_C_DIM);
    lv_obj_set_pos(count, 30, 74);

    L->refresh = plain(L->scr);
    lv_obj_add_flag(L->refresh, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(L->refresh, 72, 72);
    lv_obj_set_pos(L->refresh, W - 96, 22);
    lv_obj_set_style_radius(L->refresh, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(L->refresh, lv_color_hex(AB_C_CARD), 0);
    lv_obj_set_style_bg_color(L->refresh, lv_color_hex(AB_C_CARD2), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(L->refresh, LV_OPA_COVER, 0);
    lv_obj_t *rl = label(L->refresh, AOS_SYM_RESTART, &aos_sym_28, AB_C_TEXT);
    lv_obj_center(rl);
    lv_obj_add_event_cb(L->refresh, refresh_cb, LV_EVENT_CLICKED, a);

    L->list = plain(L->scr);
    lv_obj_set_pos(L->list, 0, 116);
    lv_obj_set_size(L->list, W, H - 116);
    lv_obj_add_flag(L->list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(L->list, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(L->list, LV_DIR_VER);
    lv_obj_set_flex_flow(L->list, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_left(L->list, 24, 0);
    lv_obj_set_style_pad_right(L->list, 24, 0);
    lv_obj_set_style_pad_top(L->list, 10, 0);
    lv_obj_set_style_pad_bottom(L->list, 40, 0);
    lv_obj_set_style_pad_row(L->list, 18, 0);
    lv_obj_set_style_pad_column(L->list, 20, 0);
    L->built = false;
    if (L->scanned) {
        for (int i = 0; i < L->n; i++) L->thumbs[i].shown = false;
        build_list(a);
        put_thumbs(L);
    } else {
        lv_obj_t *l = label(L->list, _("Buscando juegos..."), aos_font_body, AB_C_DIM);
        (void)l;
    }
    aos_pad_reset(&L->pad, lv_tick_get());
}

void ab_lib_tick(ab_app_t *a)
{
    ab_lib_t *L = a->L;
    if (!L || !L->scr) return;
    if (L->scanned && !L->built) build_list(a);
    put_thumbs(L);
    if (L->scanning) lv_obj_add_state(L->refresh, LV_STATE_DISABLED);
    else lv_obj_remove_state(L->refresh, LV_STATE_DISABLED);

    aos_pad_update(&L->pad, lv_tick_get());
    if (!L->built || !L->n) return;
    uint32_t dirs = L->pad.repeat & AOS_PAD_DIRS;
    bool go = aos_pad_pressed(&L->pad, AOS_PAD_A | AOS_PAD_START);
    if (!dirs && !go) return;
    if (!L->shown) {
        L->shown = true;
        mark(L, true);
        return;
    }
    if (go) {
        lv_obj_send_event(L->card[L->sel], LV_EVENT_CLICKED, NULL);
        return;
    }
    int W = lv_obj_get_width(a->root), H = lv_obj_get_height(a->root);
    int cols = W > H ? 2 : 1;
    int s = L->sel;
    if (dirs & AOS_PAD_UP) s -= cols;
    if (dirs & AOS_PAD_DOWN) s += cols;
    if ((dirs & AOS_PAD_LEFT) && cols > 1 && s % cols) s--;
    if ((dirs & AOS_PAD_RIGHT) && cols > 1 && s % cols < cols - 1) s++;
    if (s < 0) s = 0;
    if (s >= L->n) s = L->n - 1;
    if (s != L->sel) {
        mark(L, false);
        L->sel = s;
        mark(L, true);
        lv_obj_scroll_to_view(L->card[s], LV_ANIM_ON);
    }
}

void ab_lib_resize(ab_app_t *a)
{
    if (a->L && a->L->scr) ab_lib_show(a);
}

void ab_lib_destroy(ab_app_t *a)
{
    ab_lib_t *L = a->L;
    if (!L) return;
    wait_thread(L);
    thumbs_free(L);
    free(L->card);
    free(L->img);
    free(L->games);
    free(L->thumbs);
    lv_free(L);
    a->L = NULL;
}
