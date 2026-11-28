/*
 * LUMBRE - LVGL over the canvas
 *
 * Words never go on the canvas (they have to translate): the HUD, the log,
 * the bag and every panel are LVGL objects on the root, styled like the
 * game (dark iron, brass edges). Upright the HUD is a bar on top and a row
 * of five buttons at the bottom; lying down, a column on the right. The
 * map's camera centres the hero in what is left (viewx..).
 *
 * The icons on the buttons and in the bag are the pack's own pixel art,
 * scaled up whole (x2, x3) into RGB565A8 images.
 */
#include "lmb.h"

#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_sys_glyphs.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <stdio.h>
#include <string.h>

#define INK   0xF2E8D8
#define GOLD  0xE6B85C
#define DIM   0x9A8E80
#define CARD  0x15111A
#define EDGE  0x7A5A32
#define RED   0xD8484C
#define EMBER 0xF0A040

static lv_obj_t *s_items[AOS_PAD_MENU_MAX];
static int s_nitems;

/* ---- images out of the pack ----------------------------------------------------- */

static uint8_t *make_image(const lmb_set_t *s, int fi, int scale, lv_image_dsc_t *d)
{
    if (!s || fi >= s->n) return NULL;
    const lmb_frame_t *f = &s->f[fi];
    int w = s->fw * scale, h = s->fh * scale;
    uint8_t *buf = (uint8_t *)lmb_alloc((size_t)w * h * 3);
    if (!buf) return NULL;
    uint16_t *col = (uint16_t *)buf;
    uint8_t *al = buf + w * h * 2;
    const uint16_t *px = lmb_px(s, fi);
    const uint8_t *fl = lmb_fl(s, fi);
    for (int r = 0; r < f->h; r++)
        for (int c = 0; c < f->w; c++) {
            if (!fl[r * f->w + c]) continue;
            for (int yy = 0; yy < scale; yy++)
                for (int xx = 0; xx < scale; xx++) {
                    int X = (f->x + c) * scale + xx, Y = (f->y + r) * scale + yy;
                    col[Y * w + X] = px[r * f->w + c];
                    al[Y * w + X] = 255;
                }
        }
    memset(d, 0, sizeof *d);
    d->header.magic = LV_IMAGE_HEADER_MAGIC;
    d->header.cf = LV_COLOR_FORMAT_RGB565A8;
    d->header.w = (uint32_t)w;
    d->header.h = (uint32_t)h;
    d->header.stride = (uint32_t)w * 2;
    d->data = buf;
    d->data_size = (uint32_t)(w * h * 3);
    return buf;
}

void lmb_ui_icons(lmb_app_t *a)
{
    const lmb_set_t *ic = lmb_set("icons"), *it = lmb_set("items");
    for (int i = 0; i < 16; i++)
        if (!a->icon_buf[i] && ic && i < ic->n) a->icon_buf[i] = make_image(ic, i, 2, &a->icon_dsc[i]);
    for (int i = 0; i < 25; i++)
        if (!a->item_buf[i] && it && i < it->n) a->item_buf[i] = make_image(it, i, 3, &a->item_dsc[i]);
}

void lmb_ui_icons_free(lmb_app_t *a)
{
    for (int i = 0; i < 16; i++) { lmb_free(a->icon_buf[i]); a->icon_buf[i] = NULL; }
    for (int i = 0; i < 25; i++) { lmb_free(a->item_buf[i]); a->item_buf[i] = NULL; }
}

/* ---- little builders ------------------------------------------------------------------ */

static void style_box(lv_obj_t *o, uint32_t bg, int opa, uint32_t edge, int radius)
{
    lv_obj_set_style_bg_color(o, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(o, (lv_opa_t)opa, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(edge), 0);
    lv_obj_set_style_border_width(o, edge ? 2 : 0, 0);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_style_pad_all(o, 0, 0);
    lv_obj_set_style_shadow_width(o, 0, 0);
}

static lv_obj_t *box(lv_obj_t *parent, uint32_t bg, int opa, uint32_t edge, int radius)
{
    lv_obj_t *o = lv_obj_create(parent);
    style_box(o, bg, opa, edge, radius);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static lv_obj_t *text(lv_obj_t *parent, const char *t, const lv_font_t *f, uint32_t col)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, t);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
    return l;
}

static void item(lv_obj_t *b)
{
    if (s_nitems < AOS_PAD_MENU_MAX) s_items[s_nitems++] = b;
}

static void style_btn(lv_obj_t *b, bool primary)
{
    lv_obj_set_style_radius(b, 12, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(primary ? 0x3E2A12 : 0x231C26), 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(primary ? 0x5E4220 : 0x3A3040), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(b, 240, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(primary ? GOLD : EDGE), 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_all(b, 6, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x141016), LV_STATE_DISABLED);
    lv_obj_set_style_border_color(b, lv_color_hex(0x3A3036), LV_STATE_DISABLED);
    /* the theme greys a disabled button out with a light filter: not here */
    lv_obj_set_style_color_filter_opa(b, 0, LV_STATE_DISABLED);
    lv_obj_set_style_text_opa(b, 120, LV_STATE_DISABLED);
}

static lv_obj_t *button(lv_obj_t *parent, const char *t, lv_event_cb_t cb, intptr_t user, bool primary)
{
    lv_obj_t *b = lv_button_create(parent);
    style_btn(b, primary);
    lv_obj_set_width(b, lv_pct(100));
    lv_obj_set_height(b, 76);
    lv_obj_t *l = text(b, t, aos_font_body, primary ? 0xFFE6A6 : INK);
    lv_obj_center(l);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)user);
    item(b);
    return b;
}

static void click(void)
{
    lmb_snd_play(SND_CLICK, 150);
}

/* ---- the HUD ---------------------------------------------------------------------------- */

static lv_obj_t *bar(lv_obj_t *parent, uint32_t col, uint32_t bg)
{
    lv_obj_t *b = lv_bar_create(parent);
    lv_obj_set_style_bg_color(b, lv_color_hex(bg), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(b, 255, LV_PART_MAIN);
    lv_obj_set_style_radius(b, 4, LV_PART_MAIN);
    lv_obj_set_style_border_color(b, lv_color_hex(0x0A080C), LV_PART_MAIN);
    lv_obj_set_style_border_width(b, 2, LV_PART_MAIN);
    lv_obj_set_style_pad_all(b, 2, LV_PART_MAIN);
    lv_obj_set_style_bg_color(b, lv_color_hex(col), LV_PART_INDICATOR);
    lv_obj_set_style_bg_grad_color(b, lv_color_hex((col & 0xFEFEFE) >> 1 | 0x101010), LV_PART_INDICATOR);
    lv_obj_set_style_bg_grad_dir(b, LV_GRAD_DIR_VER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(b, 2, LV_PART_INDICATOR);
    lv_bar_set_range(b, 0, 100);
    return b;
}

static void on_hud_btn(lv_event_t *e)
{
    lmb_app_t *a = lmb_A;
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    if (!a || !a->g || a->panel || a->g->state) return;
    if (a->now < a->anim_until && k != 3) return;
    lmb_path_stop(a);
    switch (k) {
    case 0:
    case 1:
        if (a->aiming == k + 1) {
            lmb_aim_cancel(a);
            break;
        }
        if (!lmb_skill_ready(a, k, true)) break;
        if (lmb_skill_needs_target(a, k)) lmb_aim_start(a, k);
        else lmb_skill_use(a, k, 0, 0);
        break;
    case 2: {
        lmb_aim_cancel(a);
        int s = lmb_quick_potion(a);
        if (s >= 0) lmb_item_use(a, s);
        else lmb_msg(a, DIM, _("No tenés pociones para tomar."));
        break;
    }
    case 3:
        lmb_aim_cancel(a);
        lmb_panel_bag(a);
        break;
    case 4:
        lmb_aim_cancel(a);
        lmb_act_context(a);
        break;
    }
}

static lv_obj_t *hud_button(lmb_app_t *a, lv_obj_t *parent, int k, int w, int h)
{
    lv_obj_t *b = lv_button_create(parent);
    style_btn(b, false);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_pad_all(b, 2, 0);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(b, 0, 0);
    a->btn_img[k] = lv_image_create(b);
    a->btn_lbl[k] = text(b, "", aos_font_tiny, INK);
    lv_label_set_long_mode(a->btn_lbl[k], LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(a->btn_lbl[k], w - 8);
    lv_obj_set_style_text_align(a->btn_lbl[k], LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_add_event_cb(b, on_hud_btn, LV_EVENT_CLICKED, (void *)(intptr_t)k);
    a->btn[k] = b;
    return b;
}

static void on_pause_btn(lv_event_t *e)
{
    (void)e;
    lmb_app_t *a = lmb_A;
    if (a && !a->panel) lmb_panel_pause(a);
}

static void touch_layer(lmb_app_t *a, lv_obj_t *root)
{
    a->touch = lv_obj_create(root);
    style_box(a->touch, 0, 0, 0, 0);
    lv_obj_set_style_bg_opa(a->touch, 0, 0);
    lv_obj_set_size(a->touch, lv_pct(100), lv_pct(100));
    lv_obj_remove_flag(a->touch, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(a->touch, LV_OBJ_FLAG_CLICKABLE);
    lmb_touch_attach(a, a->touch);
}

void lmb_ui_build(lmb_app_t *a)
{
    lv_obj_t *root = a->root;
    /* everything of the old layout goes; the canvas stays (it is the view) */
    if (a->touch) lv_obj_delete(a->touch);
    if (a->hud_top) lv_obj_delete(a->hud_top);
    if (a->hud_bot) lv_obj_delete(a->hud_bot);
    if (a->title_box) lv_obj_delete(a->title_box);
    a->touch = a->hud_top = a->hud_bot = a->title_box = NULL;
    for (int i = 0; i < LMB_LOG; i++) {
        if (a->log_lbl[i]) lv_obj_delete(a->log_lbl[i]);
        a->log_lbl[i] = NULL;
    }
    if (a->banner) lv_obj_delete(a->banner);
    a->banner = NULL;
    memset(a->btn, 0, sizeof a->btn);
    lmb_ui_icons(a);
    int W = lv_obj_get_width(root), H = lv_obj_get_height(root);
    touch_layer(a, root);
    if (a->screen != SCR_GAME) {
        lmb_title_ui(a);
        return;
    }
    if (!a->land) {
        /* the top bar */
        a->hud_top = box(root, 0x0C090E, 225, 0, 0);
        lv_obj_set_size(a->hud_top, W, 84);
        lv_obj_set_pos(a->hud_top, 0, 0);
        lv_obj_set_style_border_side(a->hud_top, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_color(a->hud_top, lv_color_hex(EDGE), 0);
        lv_obj_set_style_border_width(a->hud_top, 2, 0);
        a->hp_bar = bar(a->hud_top, RED, 0x30141A);
        lv_obj_set_size(a->hp_bar, 220, 26);
        lv_obj_set_pos(a->hp_bar, 16, 12);
        a->hp_lbl = text(a->hud_top, "", aos_font_caption, INK);
        lv_obj_set_pos(a->hp_lbl, 20, 44);
        a->em_bar = bar(a->hud_top, EMBER, 0x2A1C14);
        lv_obj_set_size(a->em_bar, 150, 26);
        lv_obj_set_pos(a->em_bar, 250, 12);
        a->em_lbl = text(a->hud_top, "", aos_font_caption, 0xFFC880);
        lv_obj_set_pos(a->em_lbl, 254, 44);
        a->depth_lbl = text(a->hud_top, "", aos_font_caption, 0xE0D0B8);
        lv_obj_set_width(a->depth_lbl, W - 92 - 412);
        lv_obj_set_style_text_align(a->depth_lbl, LV_TEXT_ALIGN_RIGHT, 0);
        lv_label_set_long_mode(a->depth_lbl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_height(a->depth_lbl, lv_font_get_line_height(aos_font_caption));
        lv_obj_set_pos(a->depth_lbl, 412, 10);
        a->gold_lbl = text(a->hud_top, "", aos_font_caption, 0xF0D060);
        lv_obj_set_width(a->gold_lbl, W - 92 - 412);
        lv_obj_set_style_text_align(a->gold_lbl, LV_TEXT_ALIGN_RIGHT, 0);
        lv_label_set_long_mode(a->gold_lbl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_height(a->gold_lbl, lv_font_get_line_height(aos_font_caption));
        lv_obj_set_pos(a->gold_lbl, 412, 44);
        lv_obj_t *p = lv_button_create(a->hud_top);
        style_btn(p, false);
        lv_obj_set_size(p, 72, 64);
        lv_obj_set_pos(p, W - 84, 9);
        lv_obj_t *pl = text(p, AOS_SYM_PAUSE, &aos_sym_28, GOLD);
        lv_obj_center(pl);
        lv_obj_add_event_cb(p, on_pause_btn, LV_EVENT_CLICKED, NULL);
        a->lvl_lbl = NULL;
        /* the buttons */
        a->hud_bot = box(root, 0x0C090E, 230, 0, 0);
        int bh = 168;
        lv_obj_set_size(a->hud_bot, W, bh);
        lv_obj_set_pos(a->hud_bot, 0, H - bh);
        lv_obj_set_style_border_side(a->hud_bot, LV_BORDER_SIDE_TOP, 0);
        lv_obj_set_style_border_color(a->hud_bot, lv_color_hex(EDGE), 0);
        lv_obj_set_style_border_width(a->hud_bot, 2, 0);
        int bw = (W - 24 - 4 * 8) / 5;
        for (int k = 0; k < 5; k++) {
            lv_obj_t *b = hud_button(a, a->hud_bot, k, bw, 120);
            lv_obj_set_pos(b, 12 + k * (bw + 8), 10);
        }
        for (int i = 0; i < LMB_LOG; i++) {
            a->log_lbl[i] = text(root, "", aos_font_small, INK);
            lv_obj_set_width(a->log_lbl[i], W - 32);
            lv_label_set_long_mode(a->log_lbl[i], LV_LABEL_LONG_MODE_DOTS);
            lv_obj_set_height(a->log_lbl[i], lv_font_get_line_height(aos_font_small));
            lv_obj_set_pos(a->log_lbl[i], 16, H - bh - 12 - (LMB_LOG - i) * 34);
            lv_obj_set_style_text_opa(a->log_lbl[i], 0, 0);
            lv_obj_remove_flag(a->log_lbl[i], LV_OBJ_FLAG_CLICKABLE);
        }
        a->viewx = 0;
        a->viewy = 84 / 2;
        a->vieww = a->cw;
        a->viewh = (H - 84 - bh) / 2;
    } else {
        int cwid = 300;
        a->hud_top = box(root, 0x0C090E, 230, 0, 0);
        lv_obj_set_size(a->hud_top, cwid, H);
        lv_obj_set_pos(a->hud_top, W - cwid, 0);
        lv_obj_set_style_border_side(a->hud_top, LV_BORDER_SIDE_LEFT, 0);
        lv_obj_set_style_border_color(a->hud_top, lv_color_hex(EDGE), 0);
        lv_obj_set_style_border_width(a->hud_top, 2, 0);
        a->hp_bar = bar(a->hud_top, RED, 0x30141A);
        lv_obj_set_size(a->hp_bar, cwid - 110, 24);
        lv_obj_set_pos(a->hp_bar, 14, 12);
        a->hp_lbl = text(a->hud_top, "", aos_font_caption, INK);
        lv_obj_set_pos(a->hp_lbl, 16, 40);
        a->em_bar = bar(a->hud_top, EMBER, 0x2A1C14);
        lv_obj_set_size(a->em_bar, cwid - 110, 24);
        lv_obj_set_pos(a->em_bar, 14, 72);
        a->em_lbl = text(a->hud_top, "", aos_font_caption, 0xFFC880);
        lv_obj_set_pos(a->em_lbl, 16, 100);
        a->depth_lbl = text(a->hud_top, "", aos_font_caption, 0xE0D0B8);
        lv_obj_set_pos(a->depth_lbl, 16, 134);
        lv_obj_set_width(a->depth_lbl, cwid - 30);
        lv_label_set_long_mode(a->depth_lbl, LV_LABEL_LONG_MODE_DOTS);
        a->gold_lbl = text(a->hud_top, "", aos_font_caption, 0xF0D060);
        lv_obj_set_pos(a->gold_lbl, 16, 164);
        lv_obj_t *p = lv_button_create(a->hud_top);
        style_btn(p, false);
        lv_obj_set_size(p, 72, 64);
        lv_obj_set_pos(p, cwid - 86, 14);
        lv_obj_t *pl = text(p, AOS_SYM_PAUSE, &aos_sym_28, GOLD);
        lv_obj_center(pl);
        lv_obj_add_event_cb(p, on_pause_btn, LV_EVENT_CLICKED, NULL);
        int bw = (cwid - 36) / 2, bh = 122;
        for (int k = 0; k < 5; k++) {
            lv_obj_t *b = hud_button(a, a->hud_top, k, k == 4 ? cwid - 28 : bw, k == 4 ? 104 : bh);
            int col = k % 2, row = k / 2;
            lv_obj_set_pos(b, 14 + col * (bw + 8), 200 + row * (bh + 8));
        }
        a->hud_bot = NULL;
        for (int i = 0; i < LMB_LOG; i++) {
            a->log_lbl[i] = text(root, "", aos_font_small, INK);
            lv_obj_set_width(a->log_lbl[i], W - cwid - 40);
            lv_label_set_long_mode(a->log_lbl[i], LV_LABEL_LONG_MODE_DOTS);
            lv_obj_set_height(a->log_lbl[i], lv_font_get_line_height(aos_font_small));
            lv_obj_set_pos(a->log_lbl[i], 20, H - 16 - (LMB_LOG - i) * 34);
            lv_obj_set_style_text_opa(a->log_lbl[i], 0, 0);
            lv_obj_remove_flag(a->log_lbl[i], LV_OBJ_FLAG_CLICKABLE);
        }
        a->viewx = 0;
        a->viewy = 0;
        a->vieww = (W - cwid) / 2;
        a->viewh = a->ch;
    }
    for (int i = 0; i < LMB_LOG; i++) {
        lv_obj_set_style_text_font(a->log_lbl[i], aos_font_small, 0);
        lv_obj_set_style_text_color(a->log_lbl[i], lv_color_hex(a->log_col[i] ? a->log_col[i] : INK), 0);
        lv_label_set_text(a->log_lbl[i], a->log[i]);
        /* readable on any floor: a dark halo round the letters */
        lv_obj_set_style_text_outline_stroke_color(a->log_lbl[i], lv_color_hex(0x050306), 0);
        lv_obj_set_style_text_outline_stroke_width(a->log_lbl[i], 3, 0);
        lv_obj_set_style_text_outline_stroke_opa(a->log_lbl[i], 255, 0);
    }
    a->hud_dirty = true;
    lmb_ui_update(a);
}

void lmb_ui_update(lmb_app_t *a)
{
    lmb_game_t *g = a->g;
    if (!g || a->screen != SCR_GAME || !a->hp_bar) return;
    a->hud_dirty = false;
    char buf[96];
    int mx = lmb_hero_hpmax(g), em = lmb_hero_embermax(g);
    lv_bar_set_value(a->hp_bar, mx ? g->e[0].hp * 100 / mx : 0, LV_ANIM_OFF);
    snprintf(buf, sizeof buf, "%d / %d", g->e[0].hp, mx);
    if (g->e[0].poison) snprintf(buf + strlen(buf), sizeof buf - strlen(buf), "  %s", _("envenenado"));
    lv_label_set_text(a->hp_lbl, buf);
    lv_bar_set_value(a->em_bar, em ? g->ember * 100 / em : 0, LV_ANIM_OFF);
    snprintf(buf, sizeof buf, _("Brasa %d/%d"), g->ember, em);
    lv_label_set_text(a->em_lbl, buf);
    snprintf(buf, sizeof buf, _("Piso %d · Nivel %d"), g->depth, g->level);
    lv_label_set_text(a->depth_lbl, buf);
    snprintf(buf, sizeof buf, _("%d monedas · %d ascuas"), g->gold, g->shards);
    lv_label_set_text(a->gold_lbl, buf);
    const lmb_classdef_t *cd = &lmb_classes[g->cls];
    for (int k = 0; k < 5; k++) {
        if (!a->btn[k]) continue;
        int icon = 9;
        const char *lbl = "";
        bool on = true;
        char tmp[48];
        switch (k) {
        case 0:
        case 1:
            icon = cd->icon[k];
            snprintf(tmp, sizeof tmp, "%s (%d)", _(cd->skill[k]), cd->cost[k]);
            lbl = tmp;
            on = g->ember >= cd->cost[k];
            break;
        case 2: {
            icon = 10 + 0;
            int s = lmb_quick_potion(a);
            lbl = _("Poción");
            on = s >= 0;
            if (s >= 0 && a->item_buf[lmb_item_icon(g, &g->inv[s])]) {
                lv_image_set_src(a->btn_img[k], &a->item_dsc[lmb_item_icon(g, &g->inv[s])]);
                lv_image_set_scale(a->btn_img[k], 256 * 2 / 3);
                lv_obj_set_size(a->btn_img[k], 64, 64);
                icon = -1;
            } else {
                icon = -2;
            }
            break;
        }
        case 3:
            icon = 8;
            lbl = _("Bolsa");
            break;
        case 4: {
            int x = g->e[0].x, y = g->e[0].y;
            if (g->map[y][x].t == C_STAIRS) { icon = 10; lbl = _("Bajar"); }
            else if (lmb_fitem_at(g, x, y) >= 0) { icon = 11; lbl = _("Agarrar"); }
            else { icon = 9; lbl = _("Esperar"); }
            break;
        }
        }
        if (icon >= 0 && a->icon_buf[icon]) {
            lv_image_set_src(a->btn_img[k], &a->icon_dsc[icon]);
            lv_image_set_scale(a->btn_img[k], 256);
        } else if (icon == -2 && a->item_buf[ICO_POTION]) {
            lv_image_set_src(a->btn_img[k], &a->item_dsc[ICO_POTION]);
            lv_image_set_scale(a->btn_img[k], 256 * 2 / 3);
            lv_obj_set_size(a->btn_img[k], 64, 64);
        }
        lv_label_set_text(a->btn_lbl[k], lbl);
        if (on) lv_obj_remove_state(a->btn[k], LV_STATE_DISABLED);
        else lv_obj_add_state(a->btn[k], LV_STATE_DISABLED);
        lv_obj_set_style_image_opa(a->btn_img[k], on ? 255 : 90, 0);
        bool aimed = a->aiming == k + 1;
        lv_obj_set_style_border_color(a->btn[k], lv_color_hex(aimed ? 0xFFD070 : EDGE), 0);
        lv_obj_set_style_border_width(a->btn[k], aimed ? 4 : 2, 0);
    }
}

void lmb_log_push(lmb_app_t *a, uint32_t rgb, const char *txt)
{
    for (int i = 0; i < LMB_LOG - 1; i++) {
        memcpy(a->log[i], a->log[i + 1], sizeof a->log[i]);
        a->log_t[i] = a->log_t[i + 1];
        a->log_col[i] = a->log_col[i + 1];
    }
    snprintf(a->log[LMB_LOG - 1], sizeof a->log[0], "%s", txt);
    a->log_t[LMB_LOG - 1] = a->now;
    a->log_col[LMB_LOG - 1] = rgb;
    for (int i = 0; i < LMB_LOG; i++) {
        if (!a->log_lbl[i]) continue;
        lv_label_set_text(a->log_lbl[i], a->log[i]);
        lv_obj_set_style_text_color(a->log_lbl[i], lv_color_hex(a->log_col[i] ? a->log_col[i] : INK), 0);
    }
}

void lmb_banner(lmb_app_t *a, const char *big, const char *small)
{
    if (a->banner) lv_obj_delete(a->banner);
    a->banner = box(a->root, 0x0A070C, 210, GOLD, 14);
    lv_obj_remove_flag(a->banner, LV_OBJ_FLAG_CLICKABLE);
    int W = lv_obj_get_width(a->root);
    int bw = a->land ? 620 : W - 80;
    lv_obj_set_size(a->banner, bw, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(a->banner, 16, 0);
    lv_obj_set_flex_flow(a->banner, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(a->banner, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *t = text(a->banner, big, aos_font_title, 0xFFD890);
    lv_obj_set_width(t, bw - 40);
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
    if (small && *small) {
        lv_obj_t *s = text(a->banner, small, aos_font_small, DIM);
        lv_obj_set_width(s, bw - 40);
        lv_obj_set_style_text_align(s, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(s, LV_LABEL_LONG_MODE_WRAP);
    }
    lv_obj_align(a->banner, LV_ALIGN_TOP_MID, a->land ? -150 : 0, a->land ? 60 : 130);
    a->banner_t0 = a->now;
}

void lmb_ui_frame(lmb_app_t *a)
{
    if (a->hud_dirty) lmb_ui_update(a);
    for (int i = 0; i < LMB_LOG; i++) {
        if (!a->log_lbl[i]) continue;
        uint32_t age = a->now - a->log_t[i];
        int opa = !a->log[i][0] ? 0 : age < 5000 ? 255 : age < 6500 ? (int)(255 - (age - 5000) * 255 / 1500) : 0;
        if (i < LMB_LOG - 2) opa = opa * 3 / 4;
        lv_obj_set_style_text_opa(a->log_lbl[i], (lv_opa_t)opa, 0);
    }
    if (a->banner) {
        uint32_t age = a->now - a->banner_t0;
        if (age > 2600) {
            lv_obj_delete(a->banner);
            a->banner = NULL;
        } else if (age > 2100) {
            lv_obj_set_style_opa(a->banner, (lv_opa_t)(255 - (age - 2100) * 255 / 500), 0);
        }
    }
}

/* ---- panels ---------------------------------------------------------------------------------- */

static lv_obj_t *panel_open(lmb_app_t *a, int kind, int w, int h)
{
    lmb_panel_close(a);
    s_nitems = 0;
    lv_obj_t *veil = box(a->root, 0x000000, 150, 0, 0);
    lv_obj_set_size(veil, lv_pct(100), lv_pct(100));
    lv_obj_add_flag(veil, LV_OBJ_FLAG_CLICKABLE);
    a->panel = veil;
    a->panel_kind = (uint8_t)kind;
    lv_obj_t *c = box(veil, CARD, 245, EDGE, 18);
    int W = lv_obj_get_width(a->root), H = lv_obj_get_height(a->root);
    if (w > W - 32) w = W - 32;
    if (h > H - 32) h = H - 32;
    /* as tall as what it holds, never more than the screen (then it scrolls) */
    lv_obj_set_size(c, w, LV_SIZE_CONTENT);
    lv_obj_set_style_max_height(c, h, 0);
    lv_obj_center(c);
    lv_obj_set_style_pad_all(c, 22, 0);
    lv_obj_set_style_pad_row(c, 12, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scrollbar_mode(c, LV_SCROLLBAR_MODE_OFF);
    return c;
}

static void panel_done(lmb_app_t *a, int sel)
{
    aos_pad_menu_set(&a->menu, s_items, s_nitems, sel);
}

void lmb_panel_close(lmb_app_t *a)
{
    aos_pad_menu_clear(&a->menu);
    if (a->panel) lv_obj_delete(a->panel);
    a->panel = NULL;
    a->panel_kind = PANEL_NONE;
    s_nitems = 0;
}

static lv_obj_t *wrap_text(lv_obj_t *c, const char *t, const lv_font_t *f, uint32_t col)
{
    lv_obj_t *l = text(c, t, f, col);
    lv_obj_set_width(l, lv_pct(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    return l;
}

/* -- the bag -- */

static void bag_refresh(lmb_app_t *a);

static void on_bag_slot(lv_event_t *e)
{
    lmb_app_t *a = lmb_A;
    a->panel_sel = (int8_t)(intptr_t)lv_event_get_user_data(e);
    click();
    bag_refresh(a);
}

static void on_bag_use(lv_event_t *e)
{
    (void)e;
    lmb_app_t *a = lmb_A;
    int s = a->panel_sel;
    lmb_panel_close(a);
    lmb_item_use(a, s);
}

static void on_bag_drop(lv_event_t *e)
{
    (void)e;
    lmb_app_t *a = lmb_A;
    lmb_item_drop(a, a->panel_sel);
    if (!a->g->inv[a->panel_sel].kind) a->panel_sel = -1;
    bag_refresh(a);
}

static void on_close(lv_event_t *e)
{
    (void)e;
    click();
    lmb_panel_close(lmb_A);
}

static void bag_refresh(lmb_app_t *a)
{
    lmb_game_t *g = a->g;
    lv_obj_t *c = panel_open(a, PANEL_BAG, a->land ? 1100 : 680, a->land ? 690 : 1100);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    char buf[160];
    int lo, hi;
    lmb_hero_dmg(g, &lo, &hi);
    snprintf(buf, sizeof buf, _("Daño %d-%d · Defensa %d · Luz %d"), lo, hi, lmb_hero_armor(g), lmb_hero_light(g));
    wrap_text(c, _("La bolsa"), aos_font_title, GOLD);
    wrap_text(c, buf, aos_font_small, DIM);
    lv_obj_t *grid = box(c, 0, 0, 0, 0);
    lv_obj_set_style_bg_opa(grid, 0, 0);
    int cols = a->land ? 6 : 4;
    int cell = 112;
    lv_obj_set_size(grid, cols * (cell + 10), ((LMB_INV + cols - 1) / cols) * (cell + 10));
    for (int s = 0; s < LMB_INV; s++) {
        lv_obj_t *b = lv_button_create(grid);
        style_btn(b, false);
        lv_obj_set_size(b, cell, cell);
        lv_obj_set_pos(b, (s % cols) * (cell + 10), (s / cols) * (cell + 10));
        bool equipped = s == g->eq_w || s == g->eq_a || s == g->eq_r;
        if (s == a->panel_sel) lv_obj_set_style_border_color(b, lv_color_hex(0xFFE090), 0);
        if (equipped) {
            lv_obj_set_style_bg_color(b, lv_color_hex(0x2E2414), 0);
            lv_obj_set_style_border_color(b, lv_color_hex(s == a->panel_sel ? 0xFFE090 : GOLD), 0);
        }
        if (g->inv[s].kind) {
            int ic = lmb_item_icon(g, &g->inv[s]);
            if (a->item_buf[ic]) {
                lv_obj_t *im = lv_image_create(b);
                lv_image_set_src(im, &a->item_dsc[ic]);
                lv_obj_center(im);
            }
            if (g->inv[s].qty > 1) {
                char q[8];
                snprintf(q, sizeof q, "%d", g->inv[s].qty);
                lv_obj_t *ql = text(b, q, aos_font_caption, INK);
                lv_obj_align(ql, LV_ALIGN_BOTTOM_RIGHT, -2, 0);
            }
            if (equipped) {
                lv_obj_t *el = text(b, AOS_SYM_CHECK, &aos_sym_28, GOLD);
                lv_obj_align(el, LV_ALIGN_TOP_LEFT, -2, -4);
            }
        }
        lv_obj_add_event_cb(b, on_bag_slot, LV_EVENT_CLICKED, (void *)(intptr_t)s);
        item(b);
    }
    if (a->panel_sel >= 0 && g->inv[a->panel_sel].kind) {
        lmb_item_t *it = &g->inv[a->panel_sel];
        char nm[64], ds[160];
        wrap_text(c, lmb_item_name(g, it, nm, sizeof nm), aos_font_body, INK);
        wrap_text(c, lmb_item_desc(g, it, ds, sizeof ds), aos_font_small, DIM);
        bool equip = it->kind == IK_WEAPON || it->kind == IK_ARMOR || it->kind == IK_RING;
        bool on = a->panel_sel == g->eq_w || a->panel_sel == g->eq_a || a->panel_sel == g->eq_r;
        const char *verb = !equip ? (it->kind == IK_POTION ? _("Tomar") : _("Leer")) : on ? _("Sacar") : _("Ponerse");
        button(c, verb, on_bag_use, 0, true);
        button(c, _("Soltar"), on_bag_drop, 0, false);
    } else {
        wrap_text(c, _("Tocá algo para verlo."), aos_font_small, DIM);
    }
    button(c, _("Cerrar"), on_close, 0, false);
    int sel = a->panel_sel >= 0 ? a->panel_sel : 0;
    panel_done(a, sel);
}

void lmb_panel_bag(lmb_app_t *a)
{
    a->panel_sel = -1;
    for (int s = 0; s < LMB_INV; s++)
        if (a->g->inv[s].kind) { a->panel_sel = (int8_t)s; break; }
    click();
    bag_refresh(a);
}

/* -- the pause -- */

static void on_pause_act(lv_event_t *e)
{
    lmb_app_t *a = lmb_A;
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    click();
    switch (k) {
    case 0: lmb_panel_close(a); break;
    case 1: lmb_panel_help(a); break;
    case 2:
        a->sound = !a->sound;
        lmb_snd_enable(a->sound);
        lmb_prefs_save(a);
        lmb_panel_pause(a);
        break;
    case 3: {
        /* giving up is dying: the embers are kept */
        lmb_panel_close(a);
        a->g->state = 1;
        a->g->killer = 254;
        a->death_t0 = a->now;
        a->vis[0].dying = 1;
        a->vis[0].dead_t0 = a->now;
        break;
    }
    case 4:
        lmb_panel_close(a);
        lmb_save_run(a);
        lmb_to_title(a);
        break;
    }
}

void lmb_panel_pause(lmb_app_t *a)
{
    lv_obj_t *c = panel_open(a, PANEL_PAUSE, 560, 760);
    wrap_text(c, _("Pausa"), aos_font_title, GOLD);
    char buf[120];
    snprintf(buf, sizeof buf, "%s · %s %d", _(lmb_theme_names[a->g->theme]), _("piso"), a->g->depth);
    wrap_text(c, buf, aos_font_small, DIM);
    button(c, _("Seguir"), on_pause_act, 0, true);
    button(c, _("Cómo se juega"), on_pause_act, 1, false);
    button(c, a->sound ? _("Sonido: sí") : _("Sonido: no"), on_pause_act, 2, false);
    button(c, _("Rendirse"), on_pause_act, 3, false);
    button(c, _("Guardar y salir"), on_pause_act, 4, false);
    panel_done(a, 0);
}

/* -- a long press: what is there -- */

void lmb_panel_info(lmb_app_t *a, int x, int y)
{
    lmb_game_t *g = a->g;
    if (x < 0 || y < 0 || x >= g->w || y >= g->h || !(g->map[y][x].fl & F_SEEN)) return;
    lv_obj_t *c = panel_open(a, PANEL_INFO, 600, 640);
    int m = lmb_ent_at(g, x, y);
    bool vis = g->map[y][x].fl & F_VIS;
    char buf[200];
    bool any = false;
    if (m == 0) {
        const lmb_classdef_t *cd = &lmb_classes[g->cls];
        snprintf(buf, sizeof buf, "%s, %s", _(cd->name), _(cd->title));
        wrap_text(c, buf, aos_font_title, GOLD);
        wrap_text(c, _(cd->desc), aos_font_small, INK);
        for (int k = 0; k < 2; k++) {
            snprintf(buf, sizeof buf, "%s (%d): %s", _(cd->skill[k]), cd->cost[k], _(cd->skill_desc[k]));
            wrap_text(c, buf, aos_font_small, DIM);
        }
        snprintf(buf, sizeof buf, _("Experiencia %d de %d"), g->xp, lmb_xp_next(g->level));
        wrap_text(c, buf, aos_font_small, DIM);
        any = true;
    } else if (m > 0 && vis && !g->e[m].submerged) {
        lmb_ent_t *e = &g->e[m];
        const lmb_mondef_t *d = &lmb_mons[e->type];
        wrap_text(c, _(d->name), aos_font_title, GOLD);
        wrap_text(c, _(d->desc), aos_font_small, INK);
        snprintf(buf, sizeof buf, _("Vida %d de %d · Daño %d-%d · Coraza %d"), e->hp, e->hpmax, d->dmin, d->dmax, d->armor);
        wrap_text(c, buf, aos_font_small, DIM);
        if (e->sleep) wrap_text(c, _("Duerme."), aos_font_small, 0xA0B0FF);
        if (e->frozen) wrap_text(c, _("Congelado."), aos_font_small, 0x90D8FF);
        if (e->stun) wrap_text(c, _("Aturdido."), aos_font_small, 0xFFF080);
        if (e->burn) wrap_text(c, _("Se quema."), aos_font_small, 0xFF9040);
        any = true;
    }
    int k = lmb_fitem_at(g, x, y);
    if (k >= 0 && (vis || g->map[y][x].fl & F_SEEN)) {
        char nm[64], ds[160];
        wrap_text(c, lmb_item_name(g, &g->fi[k].it, nm, sizeof nm), aos_font_body, INK);
        wrap_text(c, lmb_item_desc(g, &g->fi[k].it, ds, sizeof ds), aos_font_small, DIM);
        any = true;
    }
    if (!any) {
        const char *what = _("Piso");
        uint8_t t = g->map[y][x].t;
        if (t == C_WALL) what = _("Pared");
        else if (t == C_DOOR || t == C_DOOROPEN) what = _("Puerta");
        else if (t == C_STAIRS) what = _("Escalera hacia abajo");
        else if (t == C_WATER) what = _("Agua baja");
        else if (t == C_DEEP) what = _("Agua honda: no se puede cruzar");
        else if (t == C_LAVA) what = _("Lava: no se puede cruzar");
        else if (t == C_ALTAR) what = _("El altar de la Ascua");
        uint8_t p = g->map[y][x].prop;
        if (p == P_CHEST) what = _("Un cofre: chocalo para abrirlo");
        else if (p == P_TORCH) what = _("Una antorcha");
        else if (p == P_LANTERN) what = _("Tu farol");
        wrap_text(c, what, aos_font_body, INK);
    }
    button(c, _("Cerrar"), on_close, 0, false);
    panel_done(a, 0);
}

/* -- the end of a run -- */

static void on_end_act(lv_event_t *e)
{
    lmb_app_t *a = lmb_A;
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    click();
    lmb_panel_close(a);
    if (k == 0) {
        int cls = a->g->cls;
        bool daily = a->g->daily;
        if (daily) lmb_to_title(a);
        else lmb_new_run(a, cls, false);
    } else {
        lmb_to_title(a);
    }
}

void lmb_panel_end(lmb_app_t *a)
{
    lmb_game_t *g = a->g;
    lv_obj_t *c = panel_open(a, PANEL_END, 620, 1000);
    bool won = g->state == 2;
    const lmb_classdef_t *cd = &lmb_classes[g->cls];
    char buf[200];
    wrap_text(c, won ? _("La Ascua arde otra vez") : _("Se apagó tu luz"), aos_font_title, won ? 0xFFD070 : 0xE07060);
    snprintf(buf, sizeof buf, "%s, %s", _(cd->name), _(cd->title));
    wrap_text(c, buf, aos_font_body, INK);
    if (!won) {
        if (g->killer == 254) snprintf(buf, sizeof buf, "%s", _("Te rendiste."));
        else if (g->killer < M_N) snprintf(buf, sizeof buf, _("Te mató: %s, en el piso %d."), _(lmb_mons[g->killer].name), g->depth);
        else snprintf(buf, sizeof buf, _("Caíste en el piso %d."), g->depth);
        wrap_text(c, buf, aos_font_small, DIM);
    }
    snprintf(buf, sizeof buf, _("Nivel %d · %d monedas · %d enemigos"), g->level, g->gold, g->kills);
    wrap_text(c, buf, aos_font_small, DIM);
    snprintf(buf, sizeof buf, _("Puntaje: %d"), lmb_score(g));
    wrap_text(c, buf, aos_font_body, GOLD);
    snprintf(buf, sizeof buf, _("Te llevás %d ascuas al campamento."), g->shards + g->depth / 2);
    wrap_text(c, buf, aos_font_small, 0xFFB060);
    if (g->daily) {
        snprintf(buf, sizeof buf, _("Partida del día: tu mejor puntaje hoy es %u."), (unsigned)a->daily_best);
        wrap_text(c, buf, aos_font_small, 0xC8C0FF);
    }
    button(c, g->daily ? _("Volver") : _("Otra vez"), on_end_act, 0, true);
    if (!g->daily) button(c, _("Al campamento"), on_end_act, 1, false);
    panel_done(a, 0);
}

/* -- the camp: what the embers buy -- */

static const uint16_t UNLOCK_COST[CL_N] = { 0, 8, 0, 14 };
static const uint16_t PERK_COST[3][3] = { { 5, 10, 18 }, { 6, 12, 20 }, { 6, 12, 20 } };

static void camp_refresh(lmb_app_t *a);

static void on_camp_buy(lv_event_t *e)
{
    lmb_app_t *a = lmb_A;
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    if (k < 10) {
        int c = k;
        if (!(a->unlocked & (1 << c)) && a->shards >= UNLOCK_COST[c]) {
            a->shards = (uint16_t)(a->shards - UNLOCK_COST[c]);
            a->unlocked |= (uint8_t)(1 << c);
            lmb_snd_play(SND_LEVEL, 200);
        }
    } else {
        int p = k - 10;
        uint8_t *lv = p == 0 ? &a->perk_hp : p == 1 ? &a->perk_em : &a->perk_bag;
        if (*lv < 3 && a->shards >= PERK_COST[p][*lv]) {
            a->shards = (uint16_t)(a->shards - PERK_COST[p][*lv]);
            (*lv)++;
            lmb_snd_play(SND_LEVEL, 200);
        }
    }
    lmb_meta_save(a);
    camp_refresh(a);
}

static void on_camp_close(lv_event_t *e)
{
    (void)e;
    lmb_app_t *a = lmb_A;
    click();
    lmb_panel_close(a);
    lmb_title_ui(a);
}

static void camp_refresh(lmb_app_t *a)
{
    lv_obj_t *c = panel_open(a, PANEL_CAMP, 660, 1150);
    char buf[160];
    wrap_text(c, _("El campamento"), aos_font_title, GOLD);
    snprintf(buf, sizeof buf, _("Tenés %d ascuas. Las juntás en el pozo y no se pierden al morir."), a->shards);
    wrap_text(c, buf, aos_font_small, 0xFFB060);
    for (int cl = 0; cl < CL_N; cl++) {
        if (!UNLOCK_COST[cl]) continue;
        const lmb_classdef_t *cd = &lmb_classes[cl];
        if (a->unlocked & (1 << cl)) snprintf(buf, sizeof buf, _("%s, %s: ya viene con vos"), _(cd->name), _(cd->title));
        else snprintf(buf, sizeof buf, _("Sumar a %s, %s (%d)"), _(cd->name), _(cd->title), UNLOCK_COST[cl]);
        lv_obj_t *b = button(c, buf, on_camp_buy, cl, !(a->unlocked & (1 << cl)));
        lv_obj_set_height(b, 84);
        lv_obj_t *l = lv_obj_get_child(b, 0);
        lv_obj_set_style_text_font(l, aos_font_small, 0);
        lv_obj_set_width(l, lv_pct(95));
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        if ((a->unlocked & (1 << cl)) || a->shards < UNLOCK_COST[cl]) lv_obj_add_state(b, LV_STATE_DISABLED);
    }
    static const char *const PERK[3] = { N_("Raíces: más vida al empezar"), N_("Brasero: más brasa al empezar"),
                                         N_("Alforja: algo más en la bolsa") };
    uint8_t lv[3] = { a->perk_hp, a->perk_em, a->perk_bag };
    for (int p = 0; p < 3; p++) {
        if (lv[p] >= 3) snprintf(buf, sizeof buf, "%s (3/3)", _(PERK[p]));
        else snprintf(buf, sizeof buf, "%s (%d/3) · %d", _(PERK[p]), lv[p], PERK_COST[p][lv[p]]);
        lv_obj_t *b = button(c, buf, on_camp_buy, 10 + p, false);
        lv_obj_set_height(b, 84);
        lv_obj_t *l = lv_obj_get_child(b, 0);
        lv_obj_set_style_text_font(l, aos_font_small, 0);
        lv_obj_set_width(l, lv_pct(95));
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        if (lv[p] >= 3 || a->shards < PERK_COST[p][lv[p]]) lv_obj_add_state(b, LV_STATE_DISABLED);
    }
    snprintf(buf, sizeof buf, _("Partidas: %u · Piso más hondo: %d · Victorias: %d"), (unsigned)a->runs, a->best_depth, a->wins);
    wrap_text(c, buf, aos_font_small, DIM);
    button(c, _("Volver"), on_camp_close, 0, true);
    panel_done(a, 0);
}

void lmb_panel_camp(lmb_app_t *a)
{
    camp_refresh(a);
}

/* -- how to play -- */

static void on_help_close(lv_event_t *e)
{
    (void)e;
    lmb_app_t *a = lmb_A;
    click();
    lmb_panel_close(a);
    if (a->screen == SCR_GAME && a->g && !a->g->state) lmb_panel_pause(a);
    else lmb_title_ui(a);
}

void lmb_panel_help(lmb_app_t *a)
{
    lv_obj_t *c = panel_open(a, PANEL_HELP, 660, 1160);
    wrap_text(c, _("Cómo se juega"), aos_font_title, GOLD);
    static const char *const H[] = {
        N_("Bajá doce pisos del pozo hasta la Ascua y volvé a encenderla. Cada tres pisos cambia el lugar y espera un guardián."),
        N_("Tocá una casilla para caminar hasta ahí; tocá un enemigo al lado tuyo para pegarle. Tocá a tu héroe para esperar, agarrar lo que hay o bajar la escalera. Mantené apretado sobre algo para ver qué es."),
        N_("Abajo están tus dos habilidades (gastan brasa, que vuelve sola), la poción rápida, la bolsa y esperar."),
        N_("Ves lo que alumbra tu luz y lo que alumbran las antorchas. Las pociones y los pergaminos no dicen qué son hasta que los usás."),
        N_("Si morís, se pierde todo menos las ascuas: en el campamento compran héroes nuevos y mejoras. La partida del día es el mismo pozo para todos."),
        N_("Con joystick: la cruz camina (dos direcciones, en diagonal), A agarra, espera o baja, B abre la bolsa, L y R son las habilidades, START pausa. Al apuntar, la cruz mueve el cuadro, A confirma y B cancela."),
    };
    for (unsigned i = 0; i < sizeof H / sizeof H[0]; i++) {
        lv_obj_t *l = wrap_text(c, _(H[i]), aos_font_small, INK);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_LEFT, 0);
    }
    button(c, _("Entendido"), on_help_close, 0, true);
    panel_done(a, 0);
}

/* ---- the title -------------------------------------------------------------------------------------- */

static void on_title(lv_event_t *e)
{
    lmb_app_t *a = lmb_A;
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    click();
    switch (k) {
    case 0:
        if (a->unlocked & (1 << a->title_sel)) lmb_new_run(a, a->title_sel, false);
        break;
    case 1: lmb_new_run(a, -1, true); break;
    case 2:
        if (a->title_box) lv_obj_add_flag(a->title_box, LV_OBJ_FLAG_HIDDEN);
        lmb_panel_camp(a);
        break;
    case 3:
        if (a->title_box) lv_obj_add_flag(a->title_box, LV_OBJ_FLAG_HIDDEN);
        lmb_panel_help(a);
        break;
    case 4:
        if (lmb_load_run(a)) {
            a->screen = SCR_GAME;
            a->ended = false;
            lmb_show_floor(a);
        }
        break;
    case 5:
    case 6:
        a->title_sel = (a->title_sel + (k == 5 ? CL_N - 1 : 1)) % CL_N;
        lmb_title_ui(a);
        break;
    }
}

void lmb_title_ui(lmb_app_t *a)
{
    lmb_panel_close(a);
    if (a->title_box) lv_obj_delete(a->title_box);
    s_nitems = 0;
    int W = lv_obj_get_width(a->root), H = lv_obj_get_height(a->root);
    lv_obj_t *c = box(a->root, CARD, 225, EDGE, 18);
    a->title_box = c;
    int bw = a->land ? 520 : W - 40;
    lv_obj_set_size(c, bw, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(c, 18, 0);
    lv_obj_set_style_pad_row(c, 10, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    if (a->land) lv_obj_align(c, LV_ALIGN_RIGHT_MID, -20, 0);
    else lv_obj_align(c, LV_ALIGN_BOTTOM_MID, 0, -20);
    (void)H;
    const lmb_classdef_t *cd = &lmb_classes[a->title_sel];
    bool locked = !(a->unlocked & (1 << a->title_sel));
    /* the class, between two arrows */
    lv_obj_t *row = box(c, 0, 0, 0, 0);
    lv_obj_set_style_bg_opa(row, 0, 0);
    lv_obj_set_size(row, lv_pct(100), 84);
    lv_obj_t *l = lv_button_create(row);
    style_btn(l, false);
    lv_obj_set_size(l, 76, 76);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_center(text(l, AOS_SYM_CHEVRON_LEFT, &aos_sym_28, GOLD));
    lv_obj_add_event_cb(l, on_title, LV_EVENT_CLICKED, (void *)5);
    lv_obj_t *r = lv_button_create(row);
    style_btn(r, false);
    lv_obj_set_size(r, 76, 76);
    lv_obj_align(r, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_center(text(r, AOS_SYM_CHEVRON_RIGHT, &aos_sym_28, GOLD));
    lv_obj_add_event_cb(r, on_title, LV_EVENT_CLICKED, (void *)6);
    char buf[160];
    snprintf(buf, sizeof buf, "%s, %s", _(cd->name), _(cd->title));
    lv_obj_t *nm = text(row, buf, aos_font_body, locked ? DIM : 0xFFE0A0);
    lv_obj_set_width(nm, bw - 220);
    lv_obj_set_style_text_align(nm, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(nm, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_center(nm);
    if (locked) snprintf(buf, sizeof buf, "%s %s", _(cd->desc), _("Se suma en el campamento."));
    else snprintf(buf, sizeof buf, "%s", _(cd->desc));
    wrap_text(c, buf, aos_font_small, INK);
    snprintf(buf, sizeof buf, "%s · %s", _(cd->skill[0]), _(cd->skill[1]));
    wrap_text(c, buf, aos_font_small, 0xFFB060);
    item(l);
    item(r);
    lv_obj_t *play = button(c, _("Bajar al pozo"), on_title, 0, true);
    if (locked) lv_obj_add_state(play, LV_STATE_DISABLED);
    if (a->have_run) button(c, _("Seguir la partida"), on_title, 4, true);
    uint32_t today = lmb_today();
    if (today) {
        if (a->daily_date == today) snprintf(buf, sizeof buf, _("Partida del día (hoy: %u)"), (unsigned)a->daily_best);
        else snprintf(buf, sizeof buf, "%s", _("Partida del día"));
        button(c, buf, on_title, 1, false);
    }
    lv_obj_t *rowb = box(c, 0, 0, 0, 0);
    lv_obj_set_style_bg_opa(rowb, 0, 0);
    lv_obj_set_size(rowb, lv_pct(100), 76);
    lv_obj_set_flex_flow(rowb, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(rowb, 10, 0);
    lv_obj_t *b1 = button(rowb, _("Campamento"), on_title, 2, false);
    lv_obj_set_flex_grow(b1, 1);
    lv_obj_set_width(b1, 10);
    lv_obj_t *b2 = button(rowb, _("Ayuda"), on_title, 3, false);
    lv_obj_set_flex_grow(b2, 1);
    lv_obj_set_width(b2, 10);
    aos_pad_menu_set(&a->menu, s_items, s_nitems, 2);
}
