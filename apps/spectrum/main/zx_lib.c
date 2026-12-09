/*
 * P4OS - ZX Spectrum: the list of programs.
 *
 * At the top, the bare machines (a 48K, a 128K, a +3) to switch on and
 * type BASIC into. Then a card per program on the card, the last played
 * first: its loading screen (the SCREEN$ its tape carries, or the screen
 * of its snapshot), its title and what it is (TAP, TZX, Z80, SNA, DSK).
 * One column upright, two lying down. A tap plays it.
 *
 * The card is read in a thread of its own (zx_scan looks into every file
 * the first time for its picture, and leaves it in the cache), and so
 * are the thumbnails; the timer puts each on its card as it comes.
 *
 * A gamepad goes through the cards with the d-pad, A plays.
 */
#include "zx.h"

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

#define THUMB_W 128
#define THUMB_H 96
#define MACHINES 3

typedef struct {
    uint16_t      *px;
    volatile bool  ready;
    bool           shown;
    lv_image_dsc_t dsc;
} thumb_t;

struct zx_lib {
    zx_game_t     *games;
    thumb_t       *thumbs;
    int            n;
    volatile bool  scanning, scanned, stop, thread_done;
    bool           built;

    lv_obj_t      *scr;
    lv_obj_t      *list;
    lv_obj_t      *count;
    lv_obj_t     **card;               /* MACHINES + n: the machines first */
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
    zx_lib_t *L = arg;
    L->n = zx_scan(L->games, ZX_GAMES_MAX);
    __atomic_store_n(&L->scanned, true, __ATOMIC_RELEASE);
    uint8_t *scr = zx_psram(6912);
    for (int i = 0; i < L->n && !L->stop && scr; i++) {
        if (!L->games[i].shot || !zx_shot_read(&L->games[i], scr)) continue;
        uint16_t *px = zx_psram(THUMB_W * THUMB_H * 2);
        if (!px) break;
        zx_view_thumb(scr, px);
        L->thumbs[i].px = px;
        __atomic_store_n(&L->thumbs[i].ready, true, __ATOMIC_RELEASE);
    }
    free(scr);
    L->scanning = false;
    __atomic_store_n(&L->thread_done, true, __ATOMIC_RELEASE);
}

static void thumbs_free(zx_lib_t *L)
{
    if (!L->thumbs) return;
    for (int i = 0; i < ZX_GAMES_MAX; i++) free(L->thumbs[i].px);
    memset(L->thumbs, 0, sizeof(thumb_t) * ZX_GAMES_MAX);
}

static void wait_thread(zx_lib_t *L)
{
    if (!L->scanning) return;
    L->stop = true;
    for (int i = 0; i < 600 && !L->thread_done; i++) aos_hal_sleep_ms(10);
}

static void scan_start(zx_lib_t *L)
{
    wait_thread(L);
    thumbs_free(L);
    L->n = 0;
    L->scanned = false;
    L->stop = false;
    L->thread_done = false;
    L->built = false;
    L->scanning = true;
    if (!aos_hal_thread_start("zx_scan", scan_thread, L, 12 * 1024, 2)) {
        L->scanning = false;
        L->n = zx_scan(L->games, ZX_GAMES_MAX);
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

static const zx_model_t MACHINE[MACHINES] = { ZX_48K, ZX_128K, ZX_PLUS3 };

static void card_cb(lv_event_t *e)
{
    zx_app_t *a = lv_event_get_user_data(e);
    zx_lib_t *L = a->L;
    int i = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    if (!L) return;
    zx_game_t g;
    if (i < 0) {
        zx_basic_game(&g, MACHINE[-i - 1]);
    } else {
        if (i >= L->n) return;
        g = L->games[i];
        /* the played one goes first next time (not while the thread still
         * puts pictures in by index) */
        if (i > 0 && !L->scanning) {
            zx_game_t t = L->games[i];
            thumb_t th = L->thumbs[i];
            memmove(&L->games[1], &L->games[0], sizeof(zx_game_t) * (size_t)i);
            memmove(&L->thumbs[1], &L->thumbs[0], sizeof(thumb_t) * (size_t)i);
            L->games[0] = t;
            L->thumbs[0] = th;
        }
    }
    L->sel = 0;
    if (L->scr) {
        lv_obj_delete_async(L->scr);
        L->scr = NULL;
        L->list = NULL;
    }
    zx_play_open(a, &g);
}

static void refresh_cb(lv_event_t *e)
{
    zx_app_t *a = lv_event_get_user_data(e);
    zx_lib_t *L = a->L;
    if (L && !L->scanning) {
        lv_obj_clean(L->list);
        free(L->card);
        free(L->img);
        L->card = NULL;
        L->img = NULL;
        L->built = false;
        L->sel = 0;
        scan_start(L);
        label(L->list, _("Buscando programas..."), aos_font_body, ZX_C_DIM);
    }
}

static void mark(zx_lib_t *L, bool on)
{
    if (L->sel < 0 || L->sel >= L->n + MACHINES || !L->card || !L->card[L->sel]) return;
    lv_obj_t *o = L->card[L->sel];
    lv_obj_set_style_outline_width(o, on ? 5 : 0, 0);
    lv_obj_set_style_outline_pad(o, on ? 4 : 0, 0);
    lv_obj_set_style_outline_color(o, lv_color_white(), 0);
    lv_obj_set_style_outline_opa(o, LV_OPA_COVER, 0);
}

/* the rainbow of the 128K's case, as a little badge */
static void rainbow(lv_obj_t *parent, int x, int y, int h)
{
    static const uint32_t C[4] = { 0xE03030, 0xF0D020, 0x30B040, 0x30A8E0 };
    for (int i = 0; i < 4; i++) {
        lv_obj_t *s = plain(parent);
        lv_obj_remove_flag(s, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(s, 12, h);
        lv_obj_set_pos(s, x + i * 13, y);
        lv_obj_set_style_bg_color(s, lv_color_hex(C[i]), 0);
        lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
    }
}

static void build_machines(zx_app_t *a, int W, bool land)
{
    zx_lib_t *L = a->L;
    int cw = ((land ? W : W) - 48 - 20 * (MACHINES - 1)) / MACHINES;
    for (int i = 0; i < MACHINES; i++) {
        lv_obj_t *c = plain(L->list);
        lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(c, cw, 110);
        lv_obj_set_style_bg_color(c, lv_color_hex(0x15151A), 0);
        lv_obj_set_style_bg_color(c, lv_color_hex(ZX_C_CARD2), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(c, 20, 0);
        lv_obj_set_style_border_width(c, 2, 0);
        lv_obj_set_style_border_color(c, lv_color_hex(0x34343E), 0);
        lv_obj_set_user_data(c, (void *)(intptr_t)(-i - 1));
        lv_obj_add_event_cb(c, card_cb, LV_EVENT_CLICKED, a);
        L->card[i] = c;
        char t[24];
        snprintf(t, sizeof t, "%s", zx_model_name(MACHINE[i]));
        lv_obj_t *l = label(c, t, aos_font_title, ZX_C_TEXT);
        lv_obj_set_pos(l, 18, 14);
        lv_obj_t *s = label(c, _("BASIC"), aos_font_caption, ZX_C_DIM);
        lv_obj_set_pos(s, 20, 64);
        rainbow(c, cw - 76, 76, 18);
    }
}

static void build_list(zx_app_t *a)
{
    zx_lib_t *L = a->L;
    lv_obj_clean(L->list);
    free(L->card);
    free(L->img);
    L->card = calloc((size_t)(L->n + MACHINES), sizeof(lv_obj_t *));
    L->img = calloc((size_t)(L->n ? L->n : 1), sizeof(lv_obj_t *));
    L->built = true;
    int W = lv_obj_get_width(a->root), H = lv_obj_get_height(a->root);
    bool land = W > H;
    if (L->count) {
        char t[48];
        snprintf(t, sizeof t, L->n == 1 ? _("%d programa") : _("%d programas"), L->n);
        lv_label_set_text(L->count, L->n ? t : "");
    }
    if (!L->card || !L->img) return;
    build_machines(a, W, land);
    if (!L->n) {
        lv_obj_t *box = plain(L->list);
        lv_obj_set_width(box, LV_PCT(100));
        lv_obj_set_height(box, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_all(box, 30, 0);
        lv_obj_set_style_pad_row(box, 18, 0);
        lv_obj_set_style_bg_color(box, lv_color_hex(ZX_C_CARD), 0);
        lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(box, 24, 0);
        lv_obj_t *t = label(box, _("No hay programas en la tarjeta"), aos_font_title, ZX_C_TEXT);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_width(t, LV_PCT(100));
        char p[300];
        snprintf(p, sizeof p,
                 _("Poné cintas (.tap, .tzx), snapshots (.z80, .sna) o discos del +3 (.dsk) en la carpeta %s de "
                   "la tarjeta, sueltos, en un .zip o una carpeta por juego. Mientras tanto, prendé una máquina "
                   "de arriba y escribí en BASIC."),
                 "spectrum/");
        lv_obj_t *d = label(box, p, aos_font_body, ZX_C_DIM);
        lv_label_set_long_mode(d, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_width(d, LV_PCT(100));
        return;
    }
    int cw = land ? (W - 24 * 2 - 20) / 2 : W - 48;
    for (int i = 0; i < L->n; i++) {
        const zx_game_t *g = &L->games[i];
        lv_obj_t *c = plain(L->list);
        lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(c, cw, THUMB_H + 32);
        lv_obj_set_style_bg_color(c, lv_color_hex(ZX_C_CARD), 0);
        lv_obj_set_style_bg_color(c, lv_color_hex(ZX_C_CARD2), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(c, 22, 0);
        lv_obj_set_user_data(c, (void *)(intptr_t)i);
        lv_obj_add_event_cb(c, card_cb, LV_EVENT_CLICKED, a);
        L->card[MACHINES + i] = c;

        lv_obj_t *fr = plain(c);
        lv_obj_set_pos(fr, 16, 16);
        lv_obj_set_size(fr, THUMB_W, THUMB_H);
        lv_obj_set_style_bg_color(fr, lv_color_hex(0x000000), 0);
        lv_obj_set_style_bg_opa(fr, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(fr, 8, 0);
        lv_obj_set_style_clip_corner(fr, true, 0);
        lv_obj_remove_flag(fr, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(fr, LV_OBJ_FLAG_EVENT_BUBBLE);
        rainbow(fr, THUMB_W / 2 - 26, THUMB_H / 2 - 12, 24);
        lv_obj_t *im = lv_image_create(fr);
        lv_obj_center(im);
        lv_obj_add_flag(im, LV_OBJ_FLAG_HIDDEN);
        L->img[i] = im;
        L->thumbs[i].shown = false;

        int tx = 16 + THUMB_W + 20, tw = cw - tx - 16;
        lv_obj_t *t = label(c, g->title, aos_font_body, ZX_C_TEXT);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_size(t, tw, lv_font_get_line_height(aos_font_body));
        lv_obj_set_pos(t, tx, 26);
        lv_obj_t *kb = plain(c);
        lv_obj_set_size(kb, 64, 32);
        lv_obj_set_pos(kb, tx, 74);
        lv_obj_set_style_radius(kb, 8, 0);
        static const uint32_t KC[] = { 0x444450, 0x2F5E8A, 0x2F5E8A, 0x7A4A20, 0x7A4A20, 0x3A6A30 };
        lv_obj_set_style_bg_color(kb, lv_color_hex(KC[g->kind <= ZX_K_DSK ? g->kind : 0]), 0);
        lv_obj_set_style_bg_opa(kb, LV_OPA_COVER, 0);
        lv_obj_t *kl = label(kb, zx_kind_name(g->kind), aos_font_caption, 0xEEF2FF);
        lv_obj_center(kl);
        if (g->inner[0]) {
            lv_obj_t *z = label(c, "ZIP", aos_font_caption, ZX_C_DIM);
            lv_obj_set_pos(z, tx + 80, 78);
        }
    }
    if (L->sel >= L->n + MACHINES) L->sel = 0;
    if (L->shown) mark(L, true);
}

static void put_thumbs(zx_lib_t *L)
{
    if (!L->built || !L->img) return;
    for (int i = 0; i < L->n; i++) {
        thumb_t *t = &L->thumbs[i];
        if (t->shown || !__atomic_load_n(&t->ready, __ATOMIC_ACQUIRE) || !L->img[i]) continue;
        memset(&t->dsc, 0, sizeof t->dsc);
        t->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        t->dsc.header.cf = LV_COLOR_FORMAT_RGB565;
        t->dsc.header.w = THUMB_W;
        t->dsc.header.h = THUMB_H;
        t->dsc.header.stride = THUMB_W * 2;
        t->dsc.data_size = THUMB_W * THUMB_H * 2;
        t->dsc.data = (const uint8_t *)t->px;
        lv_image_set_src(L->img[i], &t->dsc);
        lv_obj_remove_flag(L->img[i], LV_OBJ_FLAG_HIDDEN);
        t->shown = true;
    }
}

void zx_lib_show(zx_app_t *a)
{
    zx_lib_t *L = a->L;
    if (!L) {
        L = lv_malloc_zeroed(sizeof *L);
        if (!L) return;
        L->games = zx_psram(sizeof(zx_game_t) * ZX_GAMES_MAX);
        L->thumbs = zx_psram(sizeof(thumb_t) * ZX_GAMES_MAX);
        if (!L->games || !L->thumbs) {
            free(L->games);
            free(L->thumbs);
            lv_free(L);
            return;
        }
        memset(L->thumbs, 0, sizeof(thumb_t) * ZX_GAMES_MAX);
        a->L = L;
        scan_start(L);
    }
    if (L->scr) lv_obj_delete(L->scr);
    int W = lv_obj_get_width(a->root), H = lv_obj_get_height(a->root);
    L->scr = plain(a->root);
    lv_obj_set_size(L->scr, W, H);
    lv_obj_set_style_bg_color(L->scr, lv_color_hex(ZX_C_BG), 0);
    lv_obj_set_style_bg_opa(L->scr, LV_OPA_COVER, 0);

    lv_obj_t *title = label(L->scr, "ZX Spectrum", aos_font_title, ZX_C_TEXT);
    lv_obj_set_pos(title, 28, 26);
    rainbow(L->scr, 300, 36, 26);
    L->count = label(L->scr, "", aos_font_small, ZX_C_DIM);
    lv_obj_set_pos(L->count, 30, 74);

    L->refresh = plain(L->scr);
    lv_obj_add_flag(L->refresh, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(L->refresh, 72, 72);
    lv_obj_set_pos(L->refresh, W - 96, 22);
    lv_obj_set_style_radius(L->refresh, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(L->refresh, lv_color_hex(ZX_C_CARD), 0);
    lv_obj_set_style_bg_color(L->refresh, lv_color_hex(ZX_C_CARD2), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(L->refresh, LV_OPA_COVER, 0);
    lv_obj_t *rl = label(L->refresh, AOS_SYM_RESTART, &aos_sym_28, ZX_C_TEXT);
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
        label(L->list, _("Buscando programas..."), aos_font_body, ZX_C_DIM);
    }
    aos_pad_reset(&L->pad, lv_tick_get());
}

void zx_lib_tick(zx_app_t *a)
{
    zx_lib_t *L = a->L;
    if (!L || !L->scr) return;
    if (L->scanned && !L->built) build_list(a);
    put_thumbs(L);
    if (L->scanning) lv_obj_add_state(L->refresh, LV_STATE_DISABLED);
    else lv_obj_remove_state(L->refresh, LV_STATE_DISABLED);

    aos_pad_update(&L->pad, lv_tick_get());
    if (!L->built || !L->card) return;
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
    /* the machines are a row of three; the programs one or two columns */
    int W = lv_obj_get_width(a->root), H = lv_obj_get_height(a->root);
    int cols = W > H ? 2 : 1;
    int s = L->sel, total = L->n + MACHINES;
    if (s < MACHINES) {
        if (dirs & AOS_PAD_LEFT) s--;
        if (dirs & AOS_PAD_RIGHT) s++;
        if (dirs & AOS_PAD_DOWN) s = MACHINES;
        if (s < 0) s = 0;
        if (s >= MACHINES && !(dirs & AOS_PAD_DOWN)) s = MACHINES - 1;
    } else {
        int j = s - MACHINES;
        if (dirs & AOS_PAD_UP) j -= cols;
        if (dirs & AOS_PAD_DOWN) j += cols;
        if ((dirs & AOS_PAD_LEFT) && cols > 1 && j % cols) j--;
        if ((dirs & AOS_PAD_RIGHT) && cols > 1 && j % cols < cols - 1) j++;
        s = j < 0 ? 0 : MACHINES + j;
    }
    if (s >= total) s = total - 1;
    if (s != L->sel) {
        mark(L, false);
        L->sel = s;
        mark(L, true);
        lv_obj_scroll_to_view(L->card[s], LV_ANIM_ON);
    }
}

void zx_lib_resize(zx_app_t *a)
{
    if (a->L && a->L->scr) zx_lib_show(a);
}

void zx_lib_destroy(zx_app_t *a)
{
    zx_lib_t *L = a->L;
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
