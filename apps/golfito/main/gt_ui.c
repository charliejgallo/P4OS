/*
 * GOLFITO - the menus, the panels over a game and the HUD's sprites.
 *
 * The menus are LVGL over the canvas, which shows a hole painted by the
 * worker (the title's backdrop). The course list carries a small picture
 * of each course, painted by the worker too, with its stars and record.
 * The HUD is three sprites LVGL draws into ARGB buffers through a canvas
 * that is never on the screen, again only when what they say changes; the
 * worker lays them over every frame.
 */
#include "gt_app.h"
#include "gt_mem.h"
#include "gt_snd.h"
#include "gt_theme.h"

#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define C(x) lv_color_hex(x)

static const uint32_t LOGO_COL[7] = { 0xFF5E7E, 0xFFD23F, 0x5CF07A, 0x3FE0FF, 0xB86BFF, 0xFF9A2F, 0xFFFFFF };

/* ---- stars, drawn once ---------------------------------------------------------------------------------- */

#define STAR_PX 44
static uint8_t s_star_buf[2][STAR_PX * STAR_PX * 3];
static lv_image_dsc_t s_star[2];
static bool s_star_ok;

static void star_make(void)
{
    if (s_star_ok) return;
    for (int k = 0; k < 2; k++) {
        uint8_t *rgb = s_star_buf[k], *al = rgb + STAR_PX * STAR_PX * 2;
        uint32_t c1 = k ? 0x6A6A78 : 0xFFD23F, c2 = k ? 0x3A3A46 : 0xFF9A1F;
        float cx = STAR_PX / 2.0f, cy = STAR_PX / 2.0f + 1;
        float pts[20];
        for (int i = 0; i < 10; i++) {
            float r = (i & 1) ? STAR_PX * 0.20f : STAR_PX * 0.47f;
            float a = -1.5708f + (float)i * 0.6283f;
            pts[2 * i] = cx + cosf(a) * r;
            pts[2 * i + 1] = cy + sinf(a) * r;
        }
        for (int y = 0; y < STAR_PX; y++) {
            for (int x = 0; x < STAR_PX; x++) {
                /* coverage by 4x4 samples */
                int in = 0;
                for (int sy = 0; sy < 4; sy++) {
                    for (int sx = 0; sx < 4; sx++) {
                        float px = x + (sx + 0.5f) / 4, py = y + (sy + 0.5f) / 4;
                        bool c = false;
                        for (int i = 0, j = 9; i < 10; j = i++) {
                            float yi = pts[2 * i + 1], yj = pts[2 * j + 1];
                            if ((yi > py) != (yj > py) &&
                                px < (pts[2 * j] - pts[2 * i]) * (py - yi) / (yj - yi) + pts[2 * i])
                                c = !c;
                        }
                        in += c;
                    }
                }
                uint32_t col = gt_lerp_rgb(c1, c2, (int)((float)y / STAR_PX * 255));
                if (x + y < STAR_PX * 0.8f) col = gt_lerp_rgb(col, 0xFFFFFF, k ? 30 : 90);
                uint16_t v = gt_rgb(col);
                rgb[(y * STAR_PX + x) * 2] = (uint8_t)(v & 255);
                rgb[(y * STAR_PX + x) * 2 + 1] = (uint8_t)(v >> 8);
                al[y * STAR_PX + x] = (uint8_t)(in * 255 / 16);
            }
        }
        memset(&s_star[k], 0, sizeof s_star[k]);
        s_star[k].header.magic = LV_IMAGE_HEADER_MAGIC;
        s_star[k].header.cf = LV_COLOR_FORMAT_RGB565A8;
        s_star[k].header.w = STAR_PX;
        s_star[k].header.h = STAR_PX;
        s_star[k].header.stride = STAR_PX * 2;
        s_star[k].data = rgb;
        s_star[k].data_size = sizeof s_star_buf[k];
    }
    s_star_ok = true;
}

static lv_obj_t *stars_row(lv_obj_t *parent, int n, float scale)
{
    star_make();
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, 2, 0);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    for (int i = 0; i < 3; i++) {
        lv_obj_t *im = lv_image_create(row);
        lv_image_set_src(im, &s_star[i < n ? 0 : 1]);
        if (scale != 1.0f) {
            lv_image_set_scale(im, (uint32_t)(256 * scale));
            lv_obj_set_size(im, (int32_t)(STAR_PX * scale), (int32_t)(STAR_PX * scale));
            lv_image_set_inner_align(im, LV_IMAGE_ALIGN_CENTER);
        }
    }
    return row;
}

int gt_ui_stars(const gt_app_t *a, int total)
{
    int par = gt_course_par(a->course);
    if (total <= par - 3) return 3;
    if (total <= par) return 2;
    return 1;
}

/* ---- little builders --------------------------------------------------------------------------------- */

static lv_obj_t *label(lv_obj_t *p, const char *t, const lv_font_t *f, uint32_t col)
{
    lv_obj_t *l = lv_label_create(p);
    lv_label_set_text(l, t);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, C(col), 0);
    return l;
}

static lv_obj_t *button(lv_obj_t *p, const char *t, uint32_t c1, uint32_t c2, int w, int h, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = lv_button_create(p);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, h / 2, 0);
    lv_obj_set_style_bg_color(b, C(c1), 0);
    lv_obj_set_style_bg_grad_color(b, C(c2), 0);
    lv_obj_set_style_bg_grad_dir(b, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(b, 3, 0);
    lv_obj_set_style_border_color(b, C(0xFFFFFF), 0);
    lv_obj_set_style_border_opa(b, LV_OPA_40, 0);
    lv_obj_set_style_shadow_width(b, 18, 0);
    lv_obj_set_style_shadow_color(b, C(0x000000), 0);
    lv_obj_set_style_shadow_opa(b, LV_OPA_40, 0);
    lv_obj_set_style_shadow_offset_y(b, 6, 0);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    if (t) {
        lv_obj_t *l = label(b, t, aos_font_body, 0xFFFFFF);
        lv_obj_center(l);
    }
    return b;
}

static void tap(void)
{
    gt_snd_play(GT_S_TAP, 50);
}

/* ---- the menus -------------------------------------------------------------------------------------------- */

static void ev_courses(lv_event_t *e);
static void ev_how(lv_event_t *e);
static void ev_title(lv_event_t *e);
static void ev_players(lv_event_t *e);
static void ev_sound(lv_event_t *e);
static void ev_guide(lv_event_t *e);
static void ev_course(lv_event_t *e);

void gt_ui_build(gt_app_t *a)
{
    star_make();
    a->menu = NULL;
    a->panel = NULL;
}

void gt_ui_menu_free(gt_app_t *a)
{
    aos_pad_menu_clear(&a->pmenu);
    if (a->menu) lv_obj_delete(a->menu);
    a->menu = NULL;
    for (int c = 0; c < GT_COURSES; c++) a->thumb_img[c] = NULL;
}

static lv_obj_t *menu_base(gt_app_t *a)
{
    gt_ui_menu_free(a);
    lv_obj_t *m = lv_obj_create(a->root);
    lv_obj_remove_style_all(m);
    lv_obj_set_size(m, a->sw, a->sh);
    lv_obj_set_pos(m, 0, 0);
    lv_obj_set_style_bg_color(m, C(0x000000), 0);
    lv_obj_set_style_bg_grad_color(m, C(0x000000), 0);
    lv_obj_set_style_bg_opa(m, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_main_stop(m, 60, 0);
    lv_obj_set_style_bg_grad_stop(m, 255, 0);
    lv_obj_remove_flag(m, LV_OBJ_FLAG_SCROLLABLE);
    a->menu = m;
    return m;
}

static void pad_items(gt_app_t *a, lv_obj_t *root)
{
    lv_obj_t *items[AOS_PAD_MENU_MAX];
    int n = 0;
    /* every button under root, depth first */
    lv_obj_t *stack[16];
    int sp = 0;
    stack[sp++] = root;
    while (sp && n < AOS_PAD_MENU_MAX) {
        lv_obj_t *o = stack[--sp];
        uint32_t cnt = lv_obj_get_child_count(o);
        for (int i = (int)cnt - 1; i >= 0; i--) {
            lv_obj_t *c = lv_obj_get_child(o, i);
            if (lv_obj_check_type(c, &lv_button_class)) {
                if (n < AOS_PAD_MENU_MAX) items[n++] = c;
            } else if (lv_obj_get_child_count(c) && sp < 16) {
                stack[sp++] = c;
            }
        }
    }
    /* back to reading order */
    for (int i = 0; i < n / 2; i++) {
        lv_obj_t *t = items[i];
        items[i] = items[n - 1 - i];
        items[n - 1 - i] = t;
    }
    aos_pad_menu_set(&a->pmenu, items, n, 0);
}

static void title_logo(lv_obj_t *parent, const char *word, const lv_font_t *f)
{
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, 2, 0);
    for (int i = 0; word[i]; i++) {
        char ch[2] = { word[i], 0 };
        lv_obj_t *l = label(row, ch, f, LOGO_COL[i % 7]);
        lv_obj_set_style_text_letter_space(l, 2, 0);
        lv_obj_set_style_shadow_width(l, 0, 0);
        lv_obj_set_style_translate_y(l, (i & 1) ? -5 : 5, 0);
    }
}

static void screen_title(gt_app_t *a)
{
    lv_obj_t *m = menu_base(a);
    lv_obj_set_style_bg_opa(m, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(m, LV_OPA_TRANSP, 0);
    /* a dark veil at the bottom for the buttons */
    lv_obj_t *veil = lv_obj_create(m);
    lv_obj_remove_style_all(veil);
    lv_obj_set_size(veil, a->sw, a->land ? a->sh : a->sh * 6 / 10);
    lv_obj_align(veil, a->land ? LV_ALIGN_RIGHT_MID : LV_ALIGN_BOTTOM_MID, 0, 0);
    if (a->land) lv_obj_set_width(veil, a->sw / 2);
    lv_obj_set_style_bg_color(veil, C(0x000000), 0);
    lv_obj_set_style_bg_opa(veil, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_grad_color(veil, C(0x000000), 0);
    lv_obj_set_style_bg_grad_dir(veil, a->land ? LV_GRAD_DIR_HOR : LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_main_opa(veil, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_grad_opa(veil, LV_OPA_80, 0);
    lv_obj_set_style_bg_main_stop(veil, 0, 0);
    lv_obj_set_style_bg_grad_stop(veil, 120, 0);
    lv_obj_remove_flag(veil, LV_OBJ_FLAG_CLICKABLE);

    /* the logo on a plate */
    lv_obj_t *plate = lv_obj_create(m);
    lv_obj_remove_style_all(plate);
    lv_obj_set_size(plate, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(plate, C(0x0A2A4A), 0);
    lv_obj_set_style_bg_opa(plate, LV_OPA_80, 0);
    lv_obj_set_style_radius(plate, 36, 0);
    lv_obj_set_style_pad_hor(plate, 34, 0);
    lv_obj_set_style_pad_ver(plate, 16, 0);
    lv_obj_set_style_border_width(plate, 4, 0);
    lv_obj_set_style_border_color(plate, C(0xFFFFFF), 0);
    lv_obj_set_style_border_opa(plate, LV_OPA_70, 0);
    lv_obj_set_style_shadow_width(plate, 30, 0);
    lv_obj_set_style_shadow_opa(plate, LV_OPA_50, 0);
    lv_obj_set_flex_flow(plate, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(plate, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(plate, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    title_logo(plate, "Golfito", aos_font_huge);
    label(plate, _("Minigolf en seis mundos"), aos_font_body, 0xFFFFFF);
    if (a->land) lv_obj_align(plate, LV_ALIGN_LEFT_MID, 60, -150);
    else lv_obj_align(plate, LV_ALIGN_TOP_MID, 0, 120);

    lv_obj_t *col = lv_obj_create(m);
    lv_obj_remove_style_all(col);
    lv_obj_set_size(col, a->land ? 560 : a->sw - 80, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(col, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(col, 18, 0);
    lv_obj_set_style_pad_all(col, 12, 0);
    lv_obj_add_flag(col, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_remove_flag(col, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    if (a->land) lv_obj_align(col, LV_ALIGN_RIGHT_MID, -40, 0);
    else lv_obj_align(col, LV_ALIGN_BOTTOM_MID, 0, -70);

    int bw = a->land ? 520 : a->sw - 140;
    lv_obj_t *b = button(col, NULL, 0x3FD06A, 0x1A9E4A, bw, 104, ev_courses, a);
    lv_obj_t *bl = label(b, _("Jugar"), aos_font_title, 0xFFFFFF);
    lv_obj_center(bl);

    /* how many play */
    lv_obj_t *pr = lv_obj_create(col);
    lv_obj_remove_style_all(pr);
    lv_obj_set_size(pr, bw, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(pr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(pr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_flag(pr, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_remove_flag(pr, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    label(pr, _("Jugadores"), aos_font_body, 0xFFFFFF);
    for (int i = 1; i <= GT_PLAYERS; i++) {
        bool on = i == a->players_pref;
        static const uint32_t PC[4][2] = { { 0xFFFFFF, 0xC8D8E8 }, { 0xFF4F6E, 0xC02A48 }, { 0x3FA8FF, 0x1A6AC8 }, { 0xFFD23F, 0xD09A10 } };
        lv_obj_t *pb = button(pr, NULL, on ? PC[i - 1][0] : 0x2A3A4A, on ? PC[i - 1][1] : 0x1A2A3A, 78, 78, ev_players,
                              (void *)(intptr_t)i);
        lv_obj_t *pl = label(pb, i == 1 ? "1" : (i == 2 ? "2" : (i == 3 ? "3" : "4")), aos_font_title, on && i == 1 ? 0x1A2A3A : 0xFFFFFF);
        lv_obj_center(pl);
        if (on) lv_obj_set_style_border_opa(pb, LV_OPA_COVER, 0);
    }

    lv_obj_t *row = lv_obj_create(col);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, bw, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_flag(row, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    int sw2 = (bw - 20) / 2;
    button(row, a->sound ? _("Sonido: sí") : _("Sonido: no"), 0x3A7AD0, 0x1A4A9A, sw2, 80, ev_sound, a);
    button(row, a->guide_on ? _("Guía: sí") : _("Guía: no"), 0x9A5AE0, 0x5A2AA0, sw2, 80, ev_guide, a);
    button(col, _("Cómo se juega"), 0xFF9A2F, 0xD0601A, bw, 80, ev_how, a);
    if (a->aces > 0) {
        char t[48];
        snprintf(t, sizeof t, _("Hoyos en uno: %d"), a->aces);
        label(col, t, aos_font_small, 0xFFE070);
    }
    pad_items(a, m);
}

static void card_text(gt_app_t *a, lv_obj_t *card, int c)
{
    const gt_theme_t *th = &gt_themes[c];
    lv_obj_t *txt = lv_obj_create(card);
    lv_obj_remove_style_all(txt);
    lv_obj_set_flex_grow(txt, 1);
    lv_obj_set_height(txt, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(txt, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(txt, 4, 0);
    lv_obj_remove_flag(txt, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(txt, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_t *n = label(txt, _(th->name), a->land ? aos_font_body : aos_font_title, 0xFFFFFF);
    lv_label_set_long_mode(n, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(n, lv_pct(100));
    lv_obj_t *tg = label(txt, _(th->tag), aos_font_caption, 0xEAF4FF);
    lv_label_set_long_mode(tg, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(tg, lv_pct(100));
    char b[64];
    snprintf(b, sizeof b, _("%d hoyos · par %d"), gt_course_holes(c), gt_course_par(c));
    label(txt, b, aos_font_small, 0xFFFFFF);
    lv_obj_t *sr = lv_obj_create(txt);
    lv_obj_remove_style_all(sr);
    lv_obj_set_size(sr, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(sr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(sr, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(sr, 12, 0);
    lv_obj_remove_flag(sr, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    stars_row(sr, a->stars[c], 0.75f);
    if (a->best[c] > 0) {
        int d = a->best[c] - gt_course_par(c);
        char r[48];
        if (d == 0) snprintf(r, sizeof r, _("Récord %d (par)"), a->best[c]);
        else snprintf(r, sizeof r, _("Récord %d (%+d)"), a->best[c], d);
        label(sr, r, aos_font_small, 0xFFE070);
    }
}

static void screen_courses(gt_app_t *a)
{
    lv_obj_t *m = menu_base(a);
    lv_obj_set_style_bg_color(m, C(0x061826), 0);
    lv_obj_set_style_bg_opa(m, LV_OPA_70, 0);
    lv_obj_t *head = lv_obj_create(m);
    lv_obj_remove_style_all(head);
    lv_obj_set_size(head, a->sw, 110);
    lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_hor(head, 26, 0);
    lv_obj_set_style_pad_column(head, 20, 0);
    lv_obj_add_flag(head, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_remove_flag(head, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *bk = button(head, LV_SYMBOL_LEFT, 0x2A3A4A, 0x1A2A3A, 76, 76, ev_title, a);
    (void)bk;
    label(head, _("Elegí un campo"), aos_font_title, 0xFFFFFF);
    char pl[40];
    snprintf(pl, sizeof pl, a->players_pref == 1 ? _("1 jugador") : _("%d jugadores"), a->players_pref);
    lv_obj_t *pll = label(head, pl, aos_font_small, 0xBFD8EA);
    lv_obj_set_flex_grow(pll, 1);
    lv_obj_set_style_text_align(pll, LV_TEXT_ALIGN_RIGHT, 0);

    lv_obj_t *list = lv_obj_create(m);
    lv_obj_remove_style_all(list);
    lv_obj_set_size(list, a->sw, a->sh - 110);
    lv_obj_set_pos(list, 0, 110);
    lv_obj_set_flex_flow(list, a->land ? LV_FLEX_FLOW_ROW_WRAP : LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(list, 18, 0);
    lv_obj_set_style_pad_column(list, 18, 0);
    lv_obj_set_style_pad_top(list, 6, 0);
    lv_obj_set_style_pad_bottom(list, 40, 0);
    lv_obj_set_style_pad_hor(list, 20, 0);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
    int cw = a->land ? (a->sw - 40 - 18) / 2 : a->sw - 40;
    for (int c = 0; c < GT_COURSES; c++) {
        const gt_theme_t *th = &gt_themes[c];
        lv_obj_t *card = button(list, NULL, th->ui[0], th->ui[1], cw, 196, ev_course, (void *)(intptr_t)c);
        lv_obj_set_height(card, LV_SIZE_CONTENT);
        lv_obj_set_style_min_height(card, a->land ? 176 : 196, 0);
        lv_obj_set_style_radius(card, 28, 0);
        lv_obj_set_flex_flow(card, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_all(card, 12, 0);
        lv_obj_set_style_pad_column(card, 16, 0);
        lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(card, LV_OBJ_FLAG_SCROLL_ON_FOCUS);
        /* the course's picture, framed */
        lv_obj_t *fr = lv_obj_create(card);
        lv_obj_remove_style_all(fr);
        int tw = a->land ? 240 : 290, thh = tw * a->thumb_h / a->thumb_w;
        lv_obj_set_size(fr, tw, thh);
        lv_obj_set_style_radius(fr, 18, 0);
        lv_obj_set_style_clip_corner(fr, true, 0);
        lv_obj_set_style_bg_color(fr, C(th->bg[0]), 0);
        lv_obj_set_style_bg_opa(fr, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(fr, 3, 0);
        lv_obj_set_style_border_color(fr, C(0xFFFFFF), 0);
        lv_obj_remove_flag(fr, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(fr, LV_OBJ_FLAG_EVENT_BUBBLE);
        lv_obj_t *im = lv_image_create(fr);
        lv_obj_center(im);
        if (tw != a->thumb_w) {
            lv_image_set_scale(im, (uint32_t)(256 * tw / a->thumb_w));
        }
        lv_obj_add_flag(im, LV_OBJ_FLAG_HIDDEN);
        a->thumb_img[c] = im;
        card_text(a, card, c);
    }
    gt_ui_thumbs_ready(a);
    pad_items(a, m);
}

static void screen_how(gt_app_t *a)
{
    lv_obj_t *m = menu_base(a);
    lv_obj_set_style_bg_color(m, C(0x061826), 0);
    lv_obj_set_style_bg_opa(m, LV_OPA_80, 0);
    lv_obj_t *col = lv_obj_create(m);
    lv_obj_remove_style_all(col);
    lv_obj_set_size(col, a->sw, a->sh);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(col, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_all(col, 34, 0);
    lv_obj_set_style_pad_row(col, 16, 0);
    lv_obj_add_flag(col, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(col, LV_DIR_VER);
    lv_obj_t *head = lv_obj_create(col);
    lv_obj_remove_style_all(head);
    lv_obj_set_size(head, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(head, 20, 0);
    lv_obj_add_flag(head, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_remove_flag(head, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    button(head, LV_SYMBOL_LEFT, 0x2A3A4A, 0x1A2A3A, 76, 76, ev_title, a);
    label(head, _("Cómo se juega"), aos_font_title, 0xFFFFFF);
    static const struct {
        uint32_t col;
        const char *title, *text;
    } STEPS[] = {
        { 0x5CF07A, N_("Apuntar"), N_("Apoyá el dedo en cualquier lugar y arrastralo hacia atrás, como una gomera: la flecha muestra hacia dónde va la pelota y con cuánta fuerza.") },
        { 0xFFD23F, N_("Tirar"), N_("Soltá para tirar. Cuanto más lejos arrastrás, más fuerte sale. Si te arrepentís, volvé el dedo cerca de donde empezaste y soltá.") },
        { 0x3FE0FF, N_("Ver el hoyo"), N_("El ojo de arriba a la derecha lleva la vista al hoyo y la vuelve a la pelota. La pausa, a la izquierda, tiene la tarjeta.") },
        { 0xFF5E7E, N_("Cuidado"), N_("El agua, el chocolate, el vacío y la fosa suman un golpe y la pelota vuelve a donde estaba. La arena frena, el hielo resbala, las flechas empujan, los imanes tiran y los portales te llevan lejos.") },
        { 0xB86BFF, N_("Par y estrellas"), N_("El par es lo que hace un buen jugador. Terminar un campo da una estrella, hacerlo en su par o menos dos, y tres golpes bajo par tres.") },
        { 0xFF9A2F, N_("Con joystick"), N_("La cruz o la palanca apuntan, arriba y abajo cambian la fuerza, L y R ajustan fino, A tira, B mira el hoyo y START pausa. El celular sirve de mando desde la página Mando del portal.") },
    };
    for (unsigned i = 0; i < sizeof STEPS / sizeof STEPS[0]; i++) {
        lv_obj_t *card = lv_obj_create(col);
        lv_obj_remove_style_all(card);
        lv_obj_set_size(card, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_style_bg_color(card, C(0x16283A), 0);
        lv_obj_set_style_bg_opa(card, LV_OPA_90, 0);
        lv_obj_set_style_radius(card, 22, 0);
        lv_obj_set_style_border_width(card, 4, 0);
        lv_obj_set_style_border_side(card, LV_BORDER_SIDE_LEFT, 0);
        lv_obj_set_style_border_color(card, C(STEPS[i].col), 0);
        lv_obj_set_style_pad_all(card, 18, 0);
        lv_obj_set_style_pad_row(card, 6, 0);
        lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
        lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        label(card, _(STEPS[i].title), aos_font_body, STEPS[i].col);
        lv_obj_t *t = label(card, _(STEPS[i].text), aos_font_small, 0xE8F0F8);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_width(t, lv_pct(100));
    }
    pad_items(a, m);
}

void gt_ui_menu(gt_app_t *a, int screen)
{
    a->screen = screen;
    switch (screen) {
    case SC_COURSES: screen_courses(a); break;
    case SC_HOW: screen_how(a); break;
    default: screen_title(a); break;
    }
}

void gt_ui_thumbs_ready(gt_app_t *a)
{
    if (a->screen != SC_COURSES || !a->menu) return;
    for (int c = 0; c < GT_COURSES; c++) {
        lv_obj_t *im = a->thumb_img[c];
        if (!im || !(a->thumbs_ready & (1u << c))) continue;
        if (!lv_obj_has_flag(im, LV_OBJ_FLAG_HIDDEN)) continue;
        lv_image_dsc_t *d = &a->thumb_dsc[c];
        memset(d, 0, sizeof *d);
        d->header.magic = LV_IMAGE_HEADER_MAGIC;
        d->header.cf = LV_COLOR_FORMAT_RGB565;
        d->header.w = a->thumb_w;
        d->header.h = a->thumb_h;
        d->header.stride = a->thumb_w * 2;
        d->data = (const uint8_t *)a->thumb[c];
        d->data_size = (uint32_t)(a->thumb_w * a->thumb_h * 2);
        lv_image_set_src(im, d);
        lv_obj_remove_flag(im, LV_OBJ_FLAG_HIDDEN);
    }
}

void gt_ui_tick(gt_app_t *a)
{
    aos_pad_menu_step(&a->pmenu, &a->pad);
    if (a->screen != SC_TITLE && aos_pad_pressed(&a->pad, AOS_PAD_B)) gt_ui_menu(a, SC_TITLE);
    /* the course pictures, once, when the menu is first up */
    if (!a->thumbs_asked && !a->job) {
        a->thumbs_asked = true;
        a->job = JOB_THUMBS;
    }
}

/* ---- the menus' events -------------------------------------------------------------------------- */

static void ev_courses(lv_event_t *e)
{
    gt_app_t *a = (gt_app_t *)lv_event_get_user_data(e);
    tap();
    gt_ui_menu(a, SC_COURSES);
}

static void ev_title(lv_event_t *e)
{
    gt_app_t *a = (gt_app_t *)lv_event_get_user_data(e);
    tap();
    gt_ui_menu(a, SC_TITLE);
}

static void ev_how(lv_event_t *e)
{
    gt_app_t *a = (gt_app_t *)lv_event_get_user_data(e);
    tap();
    gt_ui_menu(a, SC_HOW);
}

static void ev_players(lv_event_t *e)
{
    gt_app_t *a = gt_A;
    a->players_pref = (int)(intptr_t)lv_event_get_user_data(e);
    tap();
    gt_prefs_save(a);
    gt_ui_menu(a, SC_TITLE);
}

static void ev_sound(lv_event_t *e)
{
    gt_app_t *a = (gt_app_t *)lv_event_get_user_data(e);
    a->sound = !a->sound;
    gt_snd_enable(a->sound);
    tap();
    gt_prefs_save(a);
    gt_ui_menu(a, SC_TITLE);
}

static void ev_guide(lv_event_t *e)
{
    gt_app_t *a = (gt_app_t *)lv_event_get_user_data(e);
    a->guide_on = !a->guide_on;
    tap();
    gt_prefs_save(a);
    gt_ui_menu(a, SC_TITLE);
}

static void ev_course(lv_event_t *e)
{
    gt_app_t *a = gt_A;
    int c = (int)(intptr_t)lv_event_get_user_data(e);
    if (a->state != ST_MENU) return;
    tap();
    gt_play_start(a, c);
}

/* ---- panels over a game --------------------------------------------------------------------------------- */

static void ev_resume(lv_event_t *e);
static void ev_card(lv_event_t *e);
static void ev_quit(lv_event_t *e);
static void ev_again(lv_event_t *e);
static void ev_other(lv_event_t *e);
static void ev_psound(lv_event_t *e);

static lv_obj_t *panel_open(gt_app_t *a, int kind)
{
    gt_ui_panel_close(a);
    gt_play_hold(a);
    gt_snd_pause(true);
    lv_obj_t *dim = lv_obj_create(a->root);
    lv_obj_remove_style_all(dim);
    lv_obj_set_size(dim, a->sw, a->sh);
    lv_obj_set_style_bg_color(dim, C(0x000000), 0);
    lv_obj_set_style_bg_opa(dim, LV_OPA_50, 0);
    lv_obj_add_flag(dim, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(dim, LV_OBJ_FLAG_SCROLLABLE);
    const gt_theme_t *th = &gt_themes[a->course];
    lv_obj_t *p = lv_obj_create(dim);
    int w = a->sw - 60;
    if (w > 680) w = 680;
    lv_obj_set_size(p, w, LV_SIZE_CONTENT);
    lv_obj_set_style_max_height(p, a->sh - 40, 0);
    lv_obj_center(p);
    lv_obj_set_style_radius(p, 32, 0);
    lv_obj_set_style_bg_color(p, C(th->ui[1]), 0);
    lv_obj_set_style_bg_grad_color(p, C(0x081420), 0);
    lv_obj_set_style_bg_grad_dir(p, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(p, 4, 0);
    lv_obj_set_style_border_color(p, C(th->ui[0]), 0);
    lv_obj_set_style_pad_all(p, 26, 0);
    lv_obj_set_style_pad_row(p, 14, 0);
    lv_obj_set_flex_flow(p, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(p, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_flag(p, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    a->panel = dim;
    a->panel_kind = kind;
    aos_pad_reset(&a->pad, lv_tick_get());
    return p;
}

void gt_ui_panel_close(gt_app_t *a)
{
    if (!a->panel) return;
    aos_pad_menu_clear(&a->pmenu);
    lv_obj_delete(a->panel);
    a->panel = NULL;
    a->panel_kind = PN_NONE;
    gt_snd_pause(false);
    aos_pad_reset(&a->pad, lv_tick_get());
}

/* the scorecard: a row for the par and one for each player */
static void scorecard(gt_app_t *a, lv_obj_t *p)
{
    int n = a->nholes;
    lv_obj_t *t = lv_obj_create(p);
    lv_obj_remove_style_all(t);
    lv_obj_set_size(t, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(t, C(0x000000), 0);
    lv_obj_set_style_bg_opa(t, LV_OPA_30, 0);
    lv_obj_set_style_radius(t, 18, 0);
    lv_obj_set_style_pad_all(t, 10, 0);
    lv_obj_set_style_pad_row(t, 6, 0);
    lv_obj_set_flex_flow(t, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(t, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    int namew = 130, cell = (a->sw - 60 > 680 ? 680 : a->sw - 60) - 52 - 20 - namew;
    cell /= (n + 1);
    if (cell > 64) cell = 64;
    for (int r = -2; r < a->nplayers; r++) {
        lv_obj_t *row = lv_obj_create(t);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        const char *nm = r == -2 ? _("Hoyo") : (r == -1 ? _("Par") : a->pl[r].name);
        uint32_t nc = r < 0 ? 0xBFD8EA : (a->pl[r].col == 0xFFFFFF ? 0xFFFFFF : a->pl[r].col);
        lv_obj_t *l = label(row, nm, aos_font_small, nc);
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_size(l, namew, lv_font_get_line_height(aos_font_small));
        int tot = 0, partot = 0;
        bool any = false;
        for (int h = 0; h <= n; h++) {
            char b[12] = "";
            uint32_t col = 0xFFFFFF;
            if (h == n) {
                if (r == -2) snprintf(b, sizeof b, "%s", _("Tot"));
                else if (r == -1) snprintf(b, sizeof b, "%d", partot);
                else if (any) snprintf(b, sizeof b, "%d", tot);
                col = 0xFFE070;
            } else if (r == -2) {
                snprintf(b, sizeof b, "%d", h + 1);
                col = 0xBFD8EA;
            } else {
                gt_hole_t *tmp = &a->hole;
                int par = 0;
                if (h == a->hole_i) par = tmp->par;
                else {
                    static gt_hole_t hh;
                    if (gt_hole_make(a->course, h, &hh)) par = hh.par;
                }
                partot += par;
                if (r == -1) {
                    snprintf(b, sizeof b, "%d", par);
                    col = 0xBFD8EA;
                } else {
                    int s = a->pl[r].strokes[h];
                    bool played = h < a->hole_i || (h == a->hole_i && (a->pl[r].holed || s > 0));
                    if (played && s > 0) {
                        snprintf(b, sizeof b, "%d", s);
                        tot += s;
                        any = true;
                        col = s < par ? 0xFFD23F : (s == par ? 0x5CF07A : 0xFFFFFF);
                        if (s == 1) col = 0xFF7AD8;
                    } else {
                        snprintf(b, sizeof b, "·");
                        col = 0x6A7A8A;
                    }
                }
            }
            lv_obj_t *c = label(row, b, aos_font_small, col);
            lv_obj_set_width(c, cell);
            lv_obj_set_style_text_align(c, LV_TEXT_ALIGN_CENTER, 0);
        }
    }
}

static void pad_panel(gt_app_t *a, lv_obj_t *p)
{
    pad_items(a, p);
}

void gt_ui_panel(gt_app_t *a, int kind)
{
    if (kind == PN_END) {
        gt_snd_roll(0);
    }
    lv_obj_t *p = panel_open(a, kind);
    const gt_theme_t *th = &gt_themes[a->course];
    char b[96];
    int bw = 460;
    switch (kind) {
    case PN_PAUSE: {
        label(p, _("Pausa"), aos_font_title, 0xFFFFFF);
        snprintf(b, sizeof b, _("%s · hoyo %d de %d"), _(th->name), a->hole_i + 1, a->nholes);
        label(p, b, aos_font_small, 0xD8E8F4);
        button(p, _("Seguir"), 0x3FD06A, 0x1A9E4A, bw, 86, ev_resume, a);
        button(p, _("Tarjeta"), 0x3A7AD0, 0x1A4A9A, bw, 80, ev_card, a);
        button(p, a->sound ? _("Sonido: sí") : _("Sonido: no"), 0x9A5AE0, 0x5A2AA0, bw, 80, ev_psound, a);
        button(p, _("Salir del campo"), 0xE0405A, 0xA02038, bw, 80, ev_quit, a);
        break;
    }
    case PN_CARD:
        label(p, _("Tarjeta"), aos_font_title, 0xFFFFFF);
        label(p, _(th->name), aos_font_small, 0xD8E8F4);
        scorecard(a, p);
        button(p, _("Seguir"), 0x3FD06A, 0x1A9E4A, bw, 86, ev_resume, a);
        break;
    case PN_END: {
        /* the best of the players: the stars and the record */
        int best = -1, bt = 9999;
        for (int i = 0; i < a->nplayers; i++) {
            int t = 0;
            for (int h = 0; h < a->nholes; h++) t += a->pl[i].strokes[h];
            a->pl[i].total = t;
            if (t < bt) {
                bt = t;
                best = i;
            }
        }
        int st = best >= 0 ? gt_ui_stars(a, bt) : 0;
        bool record = best >= 0 && (a->best[a->course] == 0 || bt < a->best[a->course]);
        if (record) a->best[a->course] = bt;
        if (st > a->stars[a->course]) a->stars[a->course] = st;
        gt_prefs_save(a);
        label(p, _("¡Campo terminado!"), aos_font_title, 0xFFE070);
        label(p, _(th->name), aos_font_body, 0xFFFFFF);
        stars_row(p, st, 1.6f);
        int par = gt_course_par(a->course);
        if (a->nplayers > 1) snprintf(b, sizeof b, _("Gana %s con %d golpes (par %d)"), a->pl[best].name, bt, par);
        else snprintf(b, sizeof b, _("%d golpes, par %d"), bt, par);
        lv_obj_t *l = label(p, b, aos_font_body, 0xFFFFFF);
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_width(l, lv_pct(100));
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        if (record) label(p, _("¡Nuevo récord!"), aos_font_body, 0xFF7AD8);
        scorecard(a, p);
        button(p, _("Jugar otra vez"), 0x3FD06A, 0x1A9E4A, bw, 86, ev_again, a);
        button(p, _("Otro campo"), 0x3A7AD0, 0x1A4A9A, bw, 80, ev_other, a);
        gt_snd_pause(false);
        for (int i = 0; i < st; i++) gt_snd_play(GT_S_STAR, i);
        gt_snd_play(GT_S_FANFARE, 80);
        gt_snd_play(GT_S_CLAP, 70);
        aos_hal_log("golfito", "course %d done: %d strokes (par %d), %d stars%s", a->course + 1, bt, par, st, record ? ", a record" : "");
        break;
    }
    }
    pad_panel(a, p);
}

static void ev_resume(lv_event_t *e)
{
    gt_app_t *a = (gt_app_t *)lv_event_get_user_data(e);
    tap();
    gt_ui_panel_close(a);
}

static void ev_card(lv_event_t *e)
{
    gt_app_t *a = (gt_app_t *)lv_event_get_user_data(e);
    tap();
    gt_ui_panel(a, PN_CARD);
}

static void ev_psound(lv_event_t *e)
{
    gt_app_t *a = (gt_app_t *)lv_event_get_user_data(e);
    a->sound = !a->sound;
    gt_snd_enable(a->sound);
    if (a->sound) gt_snd_ambience(a->hole.theme);
    gt_prefs_save(a);
    gt_ui_panel(a, PN_PAUSE);
}

static void ev_quit(lv_event_t *e)
{
    gt_app_t *a = (gt_app_t *)lv_event_get_user_data(e);
    tap();
    gt_ui_panel_close(a);
    gt_play_quit(a);
}

static void ev_again(lv_event_t *e)
{
    gt_app_t *a = (gt_app_t *)lv_event_get_user_data(e);
    tap();
    gt_ui_panel_close(a);
    a->run = false;
    gt_play_start(a, a->course);
}

static void ev_other(lv_event_t *e)
{
    gt_app_t *a = (gt_app_t *)lv_event_get_user_data(e);
    tap();
    gt_ui_panel_close(a);
    gt_play_quit(a);
}

/* ---- the HUD's sprites --------------------------------------------------------------------------------- */

static lv_layer_t s_layer;

static void spr_begin(gt_app_t *a, gt_spr_t *s)
{
    aos_hal_mutex_lock(a->spr_mx);
    lv_canvas_set_buffer(a->spr_canvas, s->px, s->w, s->h, LV_COLOR_FORMAT_ARGB8888);
    lv_canvas_fill_bg(a->spr_canvas, lv_color_black(), LV_OPA_TRANSP);
    lv_canvas_init_layer(a->spr_canvas, &s_layer);
}

static void spr_end(gt_app_t *a, gt_spr_t *s)
{
    lv_canvas_finish_layer(a->spr_canvas, &s_layer);
    /* as RGB565 and alpha, with the rows' spans: what the worker lays fast */
    for (int y = 0; y < s->h; y++) {
        int i0 = s->w, i1 = 0;
        for (int x = 0; x < s->w; x++) {
            uint32_t p = s->px[(size_t)y * s->w + x];
            uint8_t al = (uint8_t)(p >> 24);
            s->a8[(size_t)y * s->w + x] = al;
            s->c16[(size_t)y * s->w + x] = gt_rgb(p & 0xFFFFFF);
            if (al) {
                if (x < i0) i0 = x;
                i1 = x + 1;
            }
        }
        s->span[2 * y] = (int16_t)i0;
        s->span[2 * y + 1] = (int16_t)i1;
    }
    s->ver++;
    s->ok = true;
    aos_hal_mutex_unlock(a->spr_mx);
}

static void rect(int x0, int y0, int x1, int y1, int rad, uint32_t col, int opa, int border, uint32_t bcol, int bopa)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = rad;
    d.bg_color = C(col);
    d.bg_opa = (lv_opa_t)opa;
    d.border_width = border;
    d.border_color = C(bcol);
    d.border_opa = (lv_opa_t)bopa;
    lv_area_t ar = { x0, y0, x1 - 1, y1 - 1 };
    lv_draw_rect(&s_layer, &d, &ar);
}

static void text(const char *s, const lv_font_t *f, uint32_t col, int x0, int y0, int x1, int y1, lv_text_align_t al)
{
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.font = f;
    d.color = C(col);
    d.text = s;
    d.text_local = 1;
    d.align = al;
    lv_area_t ar = { x0, y0, x1 - 1, y1 - 1 };
    lv_draw_label(&s_layer, &d, &ar);
}

static bool spr_alloc(gt_spr_t *s, int w, int h)
{
    s->w = w;
    s->h = h;
    s->px = (uint32_t *)GT_MALLOC((size_t)w * h * 4);
    s->c16 = (uint16_t *)GT_MALLOC((size_t)w * h * 2);
    s->a8 = (uint8_t *)GT_MALLOC((size_t)w * h);
    s->span = (int16_t *)GT_MALLOC((size_t)h * 4);
    s->ok = false;
    return s->px && s->c16 && s->a8 && s->span;
}

bool gt_ui_hud_init(gt_app_t *a)
{
    a->spr_canvas = lv_canvas_create(a->root);
    lv_obj_add_flag(a->spr_canvas, LV_OBJ_FLAG_HIDDEN);
    int bw = a->sw - 40 > 680 ? 680 : a->sw - 40;
    bool ok = spr_alloc(&a->spr[SPR_TOP], a->sw, GT_BAR) && spr_alloc(&a->spr[SPR_BANNER], bw, 190) &&
              spr_alloc(&a->spr[SPR_HINT], bw, 76);
    a->spr[SPR_TOP].x = 0;
    a->spr[SPR_TOP].y = 0;
    a->spr[SPR_BANNER].x = (a->sw - bw) / 2;
    a->spr[SPR_BANNER].y = a->land ? a->sh / 2 - 150 : a->sh / 3 - 60;
    a->spr[SPR_HINT].x = (a->sw - bw) / 2;
    a->spr[SPR_HINT].y = a->sh - 76 - 40;
    a->top_drawn = a->top_gen - 1;
    a->banner_drawn = a->banner_gen - 1;
    return ok;
}

void gt_ui_hud_free(gt_app_t *a)
{
    aos_hal_mutex_lock(a->spr_mx);
    for (int i = 0; i < SPR_N; i++) {
        GT_FREE(a->spr[i].px);
        GT_FREE(a->spr[i].c16);
        GT_FREE(a->spr[i].a8);
        GT_FREE(a->spr[i].span);
        a->spr[i].px = NULL;
        a->spr[i].c16 = NULL;
        a->spr[i].a8 = NULL;
        a->spr[i].span = NULL;
        a->spr[i].ok = false;
    }
    aos_hal_mutex_unlock(a->spr_mx);
}

static void draw_top(gt_app_t *a)
{
    gt_spr_t *s = &a->spr[SPR_TOP];
    if (!s->px) return;
    const gt_theme_t *th = &gt_themes[a->course];
    spr_begin(a, s);
    int w = s->w, h = s->h;
    /* an opaque bar: the frames only draw it when it changes */
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = C(th->ui[1]);
    d.bg_grad.dir = LV_GRAD_DIR_VER;
    d.bg_grad.stops[0].color = C(th->ui[0]);
    d.bg_grad.stops[0].opa = LV_OPA_COVER;
    d.bg_grad.stops[0].frac = 0;
    d.bg_grad.stops[1].color = C(th->ui[1]);
    d.bg_grad.stops[1].opa = LV_OPA_COVER;
    d.bg_grad.stops[1].frac = 255;
    d.bg_grad.stops_count = 2;
    d.bg_opa = LV_OPA_COVER;
    lv_area_t ar = { 0, 0, w - 1, h - 1 };
    lv_draw_rect(&s_layer, &d, &ar);
    rect(0, h - 4, w, h, 0, 0x000000, 90, 0, 0, 0);
    /* the pause and the eye */
    rect(14, 10, 94, 90, LV_RADIUS_CIRCLE, 0x000000, 90, 3, 0xFFFFFF, 170);
    rect(42, 32, 50, 68, 2, 0xFFFFFF, 240, 0, 0, 0);
    rect(58, 32, 66, 68, 2, 0xFFFFFF, 240, 0, 0, 0);
    rect(w - 94, 10, w - 14, 90, LV_RADIUS_CIRCLE, 0x000000, 90, 3, 0xFFFFFF, 170);
    text(LV_SYMBOL_EYE_OPEN, aos_font_title, 0xFFFFFF, w - 94, 28, w - 14, 78, LV_TEXT_ALIGN_CENTER);
    char l1[64], l2[64];
    snprintf(l1, sizeof l1, _("Hoyo %d de %d · Par %d"), a->hole_i + 1, a->nholes, a->hole.par);
    const gt_player_t *p = &a->pl[a->cur];
    int st = p->strokes[a->hole_i];
    if (a->nplayers > 1) snprintf(l2, sizeof l2, _("%s · golpes: %d"), p->name, st);
    else snprintf(l2, sizeof l2, _("%s · golpes: %d"), _(a->hole.name), st);
    text(l1, aos_font_body, 0xFFFFFF, 110, 12, w - 110, 50, LV_TEXT_ALIGN_CENTER);
    if (a->nplayers > 1) rect(w / 2 - 150, 60, w / 2 - 134, 76, LV_RADIUS_CIRCLE, p->col, 255, 2, 0x000000, 160);
    text(l2, aos_font_small, a->nplayers > 1 && p->col != 0xFFFFFF ? p->col : 0xE8F2FA, 110, 54, w - 110, 88, LV_TEXT_ALIGN_CENTER);
    spr_end(a, s);
}

static void draw_banner(gt_app_t *a)
{
    gt_spr_t *s = &a->spr[SPR_BANNER];
    if (!s->px) return;
    spr_begin(a, s);
    bool two = a->banner2[0] != 0;
    int h = two ? 170 : 120;
    int y0 = (s->h - h) / 2;
    rect(6, y0 + 6, s->w - 6, y0 + h + 6, 34, 0x000000, 90, 0, 0, 0);
    rect(0, y0, s->w - 6, y0 + h, 34, 0x0A1424, 210, 5, a->banner_col, 255);
    text(a->banner, aos_font_huge, a->banner_col, 20, y0 + (two ? 14 : 24), s->w - 26, y0 + (two ? 96 : 110), LV_TEXT_ALIGN_CENTER);
    if (two) text(a->banner2, aos_font_body, 0xFFFFFF, 20, y0 + 110, s->w - 26, y0 + 156, LV_TEXT_ALIGN_CENTER);
    s->gen = a->banner_gen;
    spr_end(a, s);
}

static void draw_hint(gt_app_t *a)
{
    gt_spr_t *s = &a->spr[SPR_HINT];
    if (!s->px) return;
    spr_begin(a, s);
    rect(0, 0, s->w, s->h, 30, 0x000000, 150, 2, 0xFFFFFF, 120);
    text(_("Arrastrá hacia atrás y soltá para tirar"), aos_font_small, 0xFFFFFF, 16, 22, s->w - 16, 60, LV_TEXT_ALIGN_CENTER);
    spr_end(a, s);
}

void gt_ui_hud_update(gt_app_t *a)
{
    if (!a->spr[SPR_HINT].ok) draw_hint(a);
    if (a->top_drawn != a->top_gen) {
        a->top_drawn = a->top_gen;
        draw_top(a);
    }
    if (a->banner_drawn != a->banner_gen) {
        a->banner_drawn = a->banner_gen;
        draw_banner(a);
    }
}
