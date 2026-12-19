/*
 * P4OS - Atari ST: the list of disks on the card.
 *
 * A card per disk (or a zip or folder with a game's disks), the last
 * played first: its picture (one beside it with the same name, or the
 * folder's), its name, how many disks. "Sin disco", the machine with the
 * drive empty (TOS's GEM desktop), always heads the list. One column
 * upright, two lying down. A tap starts it with the disk in A:.
 *
 * If no TOS is there (neither the user's in atarist/tos nor EmuTOS's pack
 * from the Store) a note at the top says what goes where; the list is
 * there anyway.
 *
 * The card is read in a thread of its own (zips are opened to see what is
 * in them), and so are the pictures; the timer puts each on its card as
 * it comes. A gamepad goes through the cards with the d-pad, A starts.
 */
#include "ats.h"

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

#define THUMB_W 176
#define THUMB_H 124

typedef struct {
    uint16_t      *px;
    int            w, h;
    volatile bool  ready;
    bool           shown;
    lv_image_dsc_t dsc;
} thumb_t;

struct ats_lib {
    ats_media_t    *media;
    thumb_t       *thumbs;
    int            n;
    volatile bool  scanning, scanned, stop, thread_done;
    bool           built;

    lv_obj_t      *scr;
    lv_obj_t      *list;
    lv_obj_t      *count;
    lv_obj_t     **card;
    lv_obj_t     **img;
    lv_obj_t      *refresh;

    aos_pad_t      pad;
    int            sel;
    bool           shown;
    char           missing[96];
    int            ntos;
    char           tos[48];
};

/* ---------------------------------------------------------------------------
 * The thread
 * ------------------------------------------------------------------------ */

static void scan_thread(void *arg)
{
    ats_lib_t *L = arg;
    L->n = ats_scan(L->media, ATS_MEDIA_MAX);
    __atomic_store_n(&L->scanned, true, __ATOMIC_RELEASE);
    for (int i = 0; i < L->n && !L->stop; i++) {
        if (!L->media[i].image[0]) continue;
        int w = 0, h = 0;
        uint16_t *px = aos_hal_image_decode(L->media[i].image, 0, 0, THUMB_W, THUMB_H, true, &w, &h, NULL, NULL);
        if (!px) continue;
        L->thumbs[i].px = px;
        L->thumbs[i].w = w;
        L->thumbs[i].h = h;
        __atomic_store_n(&L->thumbs[i].ready, true, __ATOMIC_RELEASE);
    }
    L->scanning = false;
    __atomic_store_n(&L->thread_done, true, __ATOMIC_RELEASE);
}

static void thumbs_free(ats_lib_t *L)
{
    if (!L->thumbs) return;
    for (int i = 0; i < ATS_MEDIA_MAX; i++)
        if (L->thumbs[i].px) aos_hal_image_free(L->thumbs[i].px);
    memset(L->thumbs, 0, sizeof(thumb_t) * ATS_MEDIA_MAX);
}

static void wait_thread(ats_lib_t *L)
{
    if (!L->scanning) return;
    L->stop = true;
    for (int i = 0; i < 400 && !L->thread_done; i++) aos_hal_sleep_ms(10);
}

static void scan_start(ats_lib_t *L)
{
    wait_thread(L);
    thumbs_free(L);
    L->n = 0;
    L->scanned = false;
    L->stop = false;
    L->thread_done = false;
    L->built = false;
    L->scanning = true;
    {
        ats_tos_t *k = ats_psram(sizeof(ats_tos_t) * ATS_TOS_MAX);
        L->ntos = k ? ats_tos_find(k, ATS_TOS_MAX) : 0;
        const ats_tos_t *best = k ? ats_tos_pick(k, L->ntos, 0) : NULL;
        snprintf(L->tos, sizeof L->tos, "%s", best ? best->name : "");
        L->missing[0] = best ? 0 : 1;
        free(k);
    }
    if (!aos_hal_thread_start("ats_scan", scan_thread, L, 12 * 1024, 2)) {
        L->scanning = false;
        L->n = ats_scan(L->media, ATS_MEDIA_MAX);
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

static const char *kind_name(const ats_media_t *md)
{
    switch (md->kind) {
    case ATS_M_ST: case ATS_M_MSA: return md->disks > 1 ? N_("Disquetes") : N_("Disquete");
    case ATS_M_STX: return md->disks > 1 ? N_("Disquetes (Pasti)") : N_("Disquete (Pasti)");
    case ATS_M_SYSTEM: return N_("La disquetera vacía: arranca el escritorio GEM");
    default: return "";
    }
}

static const char *kind_sym(int k)
{
    switch (k) {
    case ATS_M_SYSTEM: return AOS_SYM_CHIP;
    default: return AOS_SYM_SD;
    }
}

static void card_cb(lv_event_t *e)
{
    ats_app_t *a = lv_event_get_user_data(e);
    ats_lib_t *L = a->L;
    int i = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    if (!L || i < 0 || i >= L->n) return;
    ats_media_t md = L->media[i];
    if (i > 1 && !L->scanning) {
        /* the played one goes up, under "Sin disco" */
        ats_media_t t = L->media[i];
        thumb_t th = L->thumbs[i];
        memmove(&L->media[2], &L->media[1], sizeof(ats_media_t) * (size_t)(i - 1));
        memmove(&L->thumbs[2], &L->thumbs[1], sizeof(thumb_t) * (size_t)(i - 1));
        L->media[1] = t;
        L->thumbs[1] = th;
    }
    L->sel = 0;
    if (L->scr) {
        lv_obj_delete_async(L->scr);
        L->scr = NULL;
        L->list = NULL;
    }
    ats_play_open(a, &md);
}

static void refresh_cb(lv_event_t *e)
{
    ats_app_t *a = lv_event_get_user_data(e);
    ats_lib_t *L = a->L;
    if (L && !L->scanning) {
        lv_obj_clean(L->list);
        free(L->card);
        free(L->img);
        L->card = NULL;
        L->img = NULL;
        L->built = false;
        L->sel = 0;
        scan_start(L);
        label(L->list, _("Buscando en la tarjeta..."), aos_font_body, ATS_C_DIM);
    }
}

static void mark(ats_lib_t *L, bool on)
{
    if (L->sel < 0 || L->sel >= L->n || !L->card || !L->card[L->sel]) return;
    lv_obj_t *o = L->card[L->sel];
    lv_obj_set_style_outline_width(o, on ? 5 : 0, 0);
    lv_obj_set_style_outline_pad(o, on ? 4 : 0, 0);
    lv_obj_set_style_outline_color(o, lv_color_white(), 0);
    lv_obj_set_style_outline_opa(o, LV_OPA_COVER, 0);
}

static void note_box(ats_lib_t *L, int w, const char *sym, uint32_t sym_c, const char *title, const char *text)
{
    lv_obj_t *box = plain(L->list);
    lv_obj_set_width(box, w);
    lv_obj_set_height(box, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(box, 26, 0);
    lv_obj_set_style_pad_row(box, 12, 0);
    lv_obj_set_style_bg_color(box, lv_color_hex(ATS_C_CARD), 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(box, 24, 0);
    lv_obj_t *row = plain(box);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 16, 0);
    label(row, sym, &aos_sym_44, sym_c);
    lv_obj_t *t = label(row, title, aos_font_title, ATS_C_TEXT);
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_flex_grow(t, 1);
    lv_obj_t *d = label(box, text, aos_font_body, ATS_C_DIM);
    lv_label_set_long_mode(d, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(d, LV_PCT(100));
}

static void build_list(ats_app_t *a)
{
    ats_lib_t *L = a->L;
    lv_obj_clean(L->list);
    free(L->card);
    free(L->img);
    L->card = calloc((size_t)(L->n ? L->n : 1), sizeof(lv_obj_t *));
    L->img = calloc((size_t)(L->n ? L->n : 1), sizeof(lv_obj_t *));
    L->built = true;
    int W = lv_obj_get_width(a->root), H = lv_obj_get_height(a->root);
    bool land = W > H;
    int full = W - 48;
    if (L->count) {
        char t[120];
        int progs = L->n > 0 ? L->n - 1 : 0;
        snprintf(t, sizeof t, progs == 1 ? _("%d disco") : _("%d discos"), progs);
        if (L->tos[0]) {
            size_t l = strlen(t);
            snprintf(t + l, sizeof t - l, "  \xC2\xB7  %s", L->tos);
        }
        lv_label_set_text(L->count, t);
    }
    if (L->missing[0]) {
        note_box(L, full, AOS_SYM_CHIP, 0xF0A030, _("Falta el TOS"),
                 _("El ST arranca con EmuTOS, un TOS libre (GPL) que se baja desde la Tienda junto con la app. "
                   "Si tenés el TOS de tu Atari (1.02, 1.04, 1.62 o 2.06), copialo a la carpeta atarist/tos de la "
                   "tarjeta, con cualquier nombre: la app lo prefiere."));
    }
    int cw = land ? (W - 24 * 2 - 20) / 2 : full;
    for (int i = 0; i < L->n; i++) {
        const ats_media_t *md = &L->media[i];
        lv_obj_t *c = plain(L->list);
        lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(c, cw, THUMB_H + 28);
        lv_obj_set_style_bg_color(c, lv_color_hex(ATS_C_CARD), 0);
        lv_obj_set_style_bg_color(c, lv_color_hex(ATS_C_CARD2), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(c, 22, 0);
        lv_obj_set_user_data(c, (void *)(intptr_t)i);
        lv_obj_add_event_cb(c, card_cb, LV_EVENT_CLICKED, a);
        L->card[i] = c;

        lv_obj_t *fr = plain(c);
        lv_obj_set_pos(fr, 14, 14);
        lv_obj_set_size(fr, THUMB_W, THUMB_H);
        bool basic = md->kind == ATS_M_SYSTEM;
        lv_obj_set_style_bg_color(fr, lv_color_hex(basic ? 0xFFFFFF : 0x050A07), 0);
        lv_obj_set_style_bg_opa(fr, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(fr, 10, 0);
        lv_obj_set_style_clip_corner(fr, true, 0);
        if (basic) {
            lv_obj_set_style_border_width(fr, 10, 0);
            lv_obj_set_style_border_color(fr, lv_color_hex(0xFFFFFF), 0);
        }
        lv_obj_remove_flag(fr, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(fr, LV_OBJ_FLAG_EVENT_BUBBLE);
        if (basic) {
            /* an Atari floppy: black, its shutter and label */
            lv_obj_t *dk = plain(fr);
            lv_obj_set_size(dk, 70, 74);
            lv_obj_center(dk);
            lv_obj_set_style_bg_color(dk, lv_color_hex(0x26282C), 0);
            lv_obj_set_style_bg_opa(dk, LV_OPA_COVER, 0);
            lv_obj_set_style_radius(dk, 6, 0);
            lv_obj_t *sh = plain(dk);
            lv_obj_set_size(sh, 40, 22);
            lv_obj_align(sh, LV_ALIGN_TOP_MID, 0, 0);
            lv_obj_set_style_bg_color(sh, lv_color_hex(0xB8B8B8), 0);
            lv_obj_set_style_bg_opa(sh, LV_OPA_COVER, 0);
            lv_obj_t *lb = plain(dk);
            lv_obj_set_size(lb, 54, 30);
            lv_obj_align(lb, LV_ALIGN_BOTTOM_MID, 0, -4);
            lv_obj_set_style_bg_color(lb, lv_color_hex(0xFFFFFF), 0);
            lv_obj_set_style_bg_opa(lb, LV_OPA_COVER, 0);
        } else {
            lv_obj_t *ph = label(fr, kind_sym(md->kind), &aos_sym_44, 0x2C4A38);
            lv_obj_center(ph);
        }
        lv_obj_t *im = lv_image_create(fr);
        lv_obj_center(im);
        lv_obj_add_flag(im, LV_OBJ_FLAG_HIDDEN);
        L->img[i] = im;
        L->thumbs[i].shown = false;

        int tx = 14 + THUMB_W + 20, tw = cw - tx - 16;
        lv_obj_t *t = label(c, md->title, aos_font_body, ATS_C_TEXT);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_size(t, tw, lv_font_get_line_height(aos_font_body));
        lv_obj_set_pos(t, tx, 30);
        char sub[96];
        if (md->disks > 1) snprintf(sub, sizeof sub, "%s (%d)", _(kind_name(md)), md->disks);
        else snprintf(sub, sizeof sub, "%s", _(kind_name(md)));
        lv_obj_t *k = label(c, sub, aos_font_caption, ATS_C_DIM);
        lv_label_set_long_mode(k, basic ? LV_LABEL_LONG_MODE_WRAP : LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_width(k, tw);
        if (!basic) lv_obj_set_height(k, lv_font_get_line_height(aos_font_caption));
        lv_obj_set_pos(k, tx, 74);
        if (md->entry[0]) {
            lv_obj_t *z = plain(c);
            lv_obj_set_size(z, 58, 30);
            lv_obj_set_pos(z, tx, 108);
            lv_obj_set_style_radius(z, 8, 0);
            lv_obj_set_style_bg_color(z, lv_color_hex(0x3A3460), 0);
            lv_obj_set_style_bg_opa(z, LV_OPA_COVER, 0);
            lv_obj_center(label(z, "ZIP", aos_font_caption, 0xDCD8FF));
        }
    }
    if (L->n <= 1) {
        char p[480];
        snprintf(p, sizeof p,
                 _("Poné disquetes de Atari ST (.st, .msa o .stx), sueltos o en .zip, en la carpeta %s de la "
                   "tarjeta, o una carpeta por juego con sus discos. Los programas sueltos (.prg) van en %s: el ST "
                   "la ve como la unidad C:."),
                 "atarist/", "atarist/c");
        note_box(L, full, AOS_SYM_SD, ATS_C_ACCENT, _("No hay discos en la tarjeta"), p);
    }
    if (L->sel >= L->n) L->sel = 0;
    if (L->shown) mark(L, true);
}

static void put_thumbs(ats_lib_t *L)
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

void ats_lib_show(ats_app_t *a)
{
    ats_lib_t *L = a->L;
    if (!L) {
        L = lv_malloc_zeroed(sizeof *L);
        if (!L) return;
        L->media = ats_psram(sizeof(ats_media_t) * ATS_MEDIA_MAX);
        L->thumbs = ats_psram(sizeof(thumb_t) * ATS_MEDIA_MAX);
        if (!L->media || !L->thumbs) {
            free(L->media);
            free(L->thumbs);
            lv_free(L);
            return;
        }
        memset(L->thumbs, 0, sizeof(thumb_t) * ATS_MEDIA_MAX);
        a->L = L;
        scan_start(L);
    }
    if (L->scr) lv_obj_delete(L->scr);
    int W = lv_obj_get_width(a->root), H = lv_obj_get_height(a->root);
    L->scr = plain(a->root);
    lv_obj_set_size(L->scr, W, H);
    lv_obj_set_style_bg_color(L->scr, lv_color_hex(ATS_C_BG), 0);
    lv_obj_set_style_bg_opa(L->scr, LV_OPA_COVER, 0);

    lv_obj_t *title = label(L->scr, "Atari ST", aos_font_title, ATS_C_TEXT);
    lv_obj_set_pos(title, 28, 26);
    L->count = label(L->scr, "", aos_font_small, ATS_C_DIM);
    lv_obj_set_pos(L->count, 30, 74);

    L->refresh = plain(L->scr);
    lv_obj_add_flag(L->refresh, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(L->refresh, 72, 72);
    lv_obj_set_pos(L->refresh, W - 96, 22);
    lv_obj_set_style_radius(L->refresh, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(L->refresh, lv_color_hex(ATS_C_CARD), 0);
    lv_obj_set_style_bg_color(L->refresh, lv_color_hex(ATS_C_CARD2), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(L->refresh, LV_OPA_COVER, 0);
    lv_obj_t *rl = label(L->refresh, AOS_SYM_RESTART, &aos_sym_28, ATS_C_TEXT);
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
        label(L->list, _("Buscando en la tarjeta..."), aos_font_body, ATS_C_DIM);
    }
    aos_pad_reset(&L->pad, lv_tick_get());
}

void ats_lib_tick(ats_app_t *a)
{
    ats_lib_t *L = a->L;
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

void ats_lib_resize(ats_app_t *a)
{
    if (a->L && a->L->scr) ats_lib_show(a);
}

void ats_lib_destroy(ats_app_t *a)
{
    ats_lib_t *L = a->L;
    if (!L) return;
    wait_thread(L);
    thumbs_free(L);
    free(L->card);
    free(L->img);
    free(L->media);
    free(L->thumbs);
    lv_free(L);
    a->L = NULL;
}

int ats_lib_media(ats_app_t *a, const ats_media_t **out)
{
    ats_lib_t *L = a->L;
    if (!L || !L->scanned) {
        *out = NULL;
        return 0;
    }
    *out = L->media;
    return L->n;
}
