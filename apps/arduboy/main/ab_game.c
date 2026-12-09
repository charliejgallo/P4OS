/*
 * P4OS - Arduboy: the game screen.
 *
 * The console drawn on the screen, in the user's colours, in either
 * orientation:
 *
 *   upright (720 wide)              lying down (1280 wide)
 *   +--------------------+          +------+------------------+------+
 *   | +----------------+ |          |      |                  |      |
 *   | |    picture     | |          |  ✚   |     picture      |  B   |
 *   | +----------------+ |          |      |                  | A    |
 *   |                    |          |      |        ≡         |      |
 *   |    ✚          B    |          +------+------------------+------+
 *   |             A      |
 *   |         ≡          |
 *   +--------------------+
 *
 * The picture is 128x64 Arduboy pixels at a whole factor (crisp) or as big
 * as it fits (setting "scale"); the cross and the A/B pair are as big as
 * the setting says, higher or lower, and lying down they can swap sides.
 * While the pause menu is open the picture stays in sight, above it
 * upright, to its left lying down, so the palettes and effects are seen as
 * they are chosen.
 *
 * Fingers (aos_touch_points_n, up to five): each owns what it landed on
 * until it lifts. The cross follows the finger's angle from its centre,
 * eight ways; A and B are one cluster, so a thumb between them presses
 * both, as on the real thing.
 *
 * Gamepads (aos_pad.h): the directions, A and B as such, START the menu.
 * A USB keyboard: the arrows, Z or J for A, X or K for B, Esc the menu.
 *
 * The picture goes up as the Emulador's does: ab_view draws it at a whole
 * factor, the PPA scales it into the panel's free buffer, what LVGL drew
 * around it (the console) is brought up to date in that buffer from the
 * one on screen, and the buffer is flipped to. Nothing LVGL draws overlaps
 * the picture's box. In the simulator, which has no frame buffers, a canvas.
 */
#include "ab.h"

#include "aos_app.h"
#include "aos_hal.h"
#include "aos_ui.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_gesture.h"
#include "aos_pad.h"
#include "aos_sys_glyphs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FB_N            3
#define DIRTY_N         6
#define PAD_SETTLE_MS   60

enum { K_DPAD, K_A, K_B, K_MENU, K_N };
enum { OWN_NONE = -1, OWN_FACE = 100 };

typedef struct { int x, y, w, h; } rect_t;

typedef struct {
    uint16_t *fb;
    bool      whole;
    int       nd;
    rect_t    d[DIRTY_N];
} fbrec_t;

typedef struct {
    rect_t    r;
    bool      used;
    lv_obj_t *o;
    lv_obj_t *lbl;
} key_t_;

struct ab_play {
    ab_game_t   game;
    ab_cfg_t    cfg;
    bool        own;            /* the settings are the game's own */
    bool        open, running, failed;

    lv_obj_t   *scr;
    lv_obj_t   *msg;
    lv_obj_t   *led;
    lv_obj_t   *arm[4];
    key_t_      key[K_N];

    int         w, h, ox, oy;
    bool        land;
    rect_t      pic;
    rect_t      bezel;
    int         k;              /* the factor the picture is drawn at */
    uint16_t   *img;            /* AB_W*k x AB_H*k                    */
    ab_view_t  *view;
    uint8_t     frame[AB_W * AB_H];
    uint8_t     prev[AB_W * AB_H];  /* the last one presented                       */
    uint16_t    same;               /* frames in a row equal to it                  */
    uint32_t    seq;
    uint8_t     led_on;
    bool        have_frame;
    bool        redraw;         /* the settings changed: draw the last frame again */

    /* fingers */
    uint8_t     fid[AOS_TOUCH_MAX];
    int         fown[AOS_TOUCH_MAX];
    uint8_t     touch_btn;
    uint8_t     lit;

    /* gamepads, keyboard */
    aos_pad_t   pad;
    bool        kmenu;

    bool        blocked, held;
    uint32_t    over;
    int         hz;

    /* presenting */
    fbrec_t     fbr[FB_N];
    bool        redo, pad_refr;
    uint32_t    pad_ms;
    uint16_t   *cv_buf;
    lv_obj_t   *cv;
    int         cv_w, cv_h;

    uint32_t    log_ms, shown, flips, directs, unchanged;
};

/* SETTLED frames in a row equal to the last presented one: the
 * persistence has converged (it keeps at most 208/256 a frame), so drawing
 * and uploading the same picture again would change nothing on the panel.
 * Menus and paused games stop costing LVGL's core and the memory bus. */
#define SETTLED 32

/* ---------------------------------------------------------------------------
 * Layout
 * ------------------------------------------------------------------------ */

static int size_pct(const ab_cfg_t *c)
{
    return c->size == AB_SIZE_S ? 82 : c->size == AB_SIZE_L ? 118 : 100;
}

static void key_set(ab_play_t *g, int k, int x, int y, int w, int h)
{
    g->key[k].r = (rect_t){ x, y, w, h };
    g->key[k].used = true;
}

/* The picture in a bw x bh box at (bx, by): a whole factor, or the
 * biggest 2:1 that fits. Widths even, for the PPA. */
static rect_t fit(int scale, int bx, int by, int bw, int bh, bool center_v)
{
    int pw, ph;
    if (scale == AB_SCALE_INT) {
        int k = bw / AB_W < bh / AB_H ? bw / AB_W : bh / AB_H;
        if (k < 1) k = 1;
        pw = AB_W * k;
        ph = AB_H * k;
    } else {
        pw = bw;
        ph = bw / 2;
        if (ph > bh) {
            ph = bh;
            pw = bh * 2;
        }
        pw &= ~3;
        ph = pw / 2;
    }
    return (rect_t){ bx + (bw - pw) / 2, center_v ? by + (bh - ph) / 2 : by, pw, ph };
}

/* A and B around (cx, cy): A low and to the left, B high and to the right,
 * as the Arduboy has them. */
static void face_place(ab_play_t *g, int cx, int cy, int d)
{
    int o = d * 58 / 100;
    key_set(g, K_A, cx - o - d / 2, cy + d * 30 / 100 - d / 2, d, d);
    key_set(g, K_B, cx + o - d / 2, cy - d * 30 / 100 - d / 2, d, d);
}

static void layout(ab_app_t *a, ab_play_t *g)
{
    int W = g->w, H = g->h;
    g->land = W > H;
    for (int i = 0; i < K_N; i++) g->key[i].used = false;
    int pct = size_pct(&g->cfg);
    bool menu = ab_menu_is_open(a);
    int bez = 22;

    if (!g->land) {
        int margin = 40;
        g->pic = fit(g->cfg.scale, margin, 60, W - 2 * margin, H / 3, false);
        g->bezel = (rect_t){ g->pic.x - bez, g->pic.y - bez, g->pic.w + 2 * bez, g->pic.h + 2 * bez + 26 };
        int top = g->bezel.y + g->bezel.h + 30, bot = H - 120;
        int cy = (top + bot) / 2 + g->cfg.pos_v * (bot - top) / 8;
        int D = 300 * pct / 100;
        int B = 132 * pct / 100;
        if (D > (bot - top)) D = bot - top;
        if (cy - D / 2 < top) cy = top + D / 2;
        if (cy + D / 2 > bot) cy = bot - D / 2;
        key_set(g, K_DPAD, W * 27 / 100 - D / 2, cy - D / 2, D, D);
        face_place(g, W * 73 / 100, cy, B);
        key_set(g, K_MENU, W / 2 - 60, H - 96, 120, 56);
    } else {
        /* each side band as wide as what it holds: the cross, or A and B
         * (2.16 buttons across), a margin and the screen's bezel */
        int D = 200 * pct / 100;
        int B = 96 * pct / 100;
        int cluster = B * 216 / 100;
        int band = (D > cluster ? D : cluster) + 20 + bez;
        if (menu) {
            /* the menu takes the right half: the picture to its left */
            g->pic = fit(g->cfg.scale, 24, 40, W / 2 - 48, H - 80, true);
        } else {
            g->pic = fit(g->cfg.scale, band, 30, W - 2 * band, H - 140, true);
        }
        g->bezel = (rect_t){ g->pic.x - bez, g->pic.y - bez, g->pic.w + 2 * bez, g->pic.h + 2 * bez };
        int cy = H / 2 + g->cfg.pos_h * H / 10;
        int lx = band / 2 + 4, rx = W - band / 2 - 4;
        if (g->cfg.swap) {
            int t = lx;
            lx = rx;
            rx = t;
        }
        if (cy - D / 2 < 20) cy = 20 + D / 2;
        if (cy + D / 2 > H - 20) cy = H - 20 - D / 2;
        key_set(g, K_DPAD, lx - D / 2, cy - D / 2, D, D);
        face_place(g, rx, cy, B);
        int my = g->bezel.y + g->bezel.h + 18;
        if (my + 56 > H - 8) my = H - 64;
        key_set(g, K_MENU, W / 2 - 60, my, 120, 56);
    }
    int k = ab_view_factor(g->pic.w, g->pic.h, g->cfg.scale);
    if (k != g->k || !g->img) {
        free(g->img);
        g->k = k;
        g->img = ab_psram((size_t)AB_W * k * AB_H * k * 2);
    }
    g->redraw = true;
}

/* ---------------------------------------------------------------------------
 * The console, drawn by LVGL
 * ------------------------------------------------------------------------ */

static lv_obj_t *box(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static uint32_t mix(uint32_t a, uint32_t b, int t)          /* t/256 of the way from a to b */
{
    int ar = (int)(a >> 16), ag = (int)(a >> 8 & 255), ab = (int)(a & 255);
    int br = (int)(b >> 16), bg = (int)(b >> 8 & 255), bb = (int)(b & 255);
    return (uint32_t)((ar + (br - ar) * t / 256) << 16 | (ag + (bg - ag) * t / 256) << 8 | (ab + (bb - ab) * t / 256));
}

static int luma(uint32_t c)
{
    return (int)((c >> 16) * 30 + (c >> 8 & 255) * 59 + (c & 255) * 11) / 100;
}

/* a colour that reads on 'c': white on dark, near black on light */
static uint32_t ink_on(uint32_t c)
{
    return luma(c) > 150 ? 0x1A1A1A : 0xF4F4F4;
}

static void pad_mark(ab_play_t *g, rect_t r)
{
    r.x -= 4; r.y -= 4; r.w += 8; r.h += 8;
    if (r.x < 0) { r.w += r.x; r.x = 0; }
    if (r.y < 0) { r.h += r.y; r.y = 0; }
    if (r.x + r.w > g->w) r.w = g->w - r.x;
    if (r.y + r.h > g->h) r.h = g->h - r.y;
    if (r.w <= 0 || r.h <= 0) return;
    for (int i = 0; i < FB_N; i++) {
        fbrec_t *f = &g->fbr[i];
        if (f->nd < DIRTY_N) {
            f->d[f->nd++] = r;
            continue;
        }
        rect_t *d = &f->d[DIRTY_N - 1];
        int x1 = d->x + d->w > r.x + r.w ? d->x + d->w : r.x + r.w;
        int y1 = d->y + d->h > r.y + r.h ? d->y + d->h : r.y + r.h;
        d->x = d->x < r.x ? d->x : r.x;
        d->y = d->y < r.y ? d->y : r.y;
        d->w = x1 - d->x;
        d->h = y1 - d->y;
    }
    g->pad_ms = (uint32_t)aos_hal_uptime_ms();
    g->pad_refr = true;
}

static void key_paint(ab_play_t *g, int k, bool on)
{
    key_t_ *p = &g->key[k];
    if (!p->o) return;
    uint32_t c = k == K_MENU ? mix(g->cfg.body, 0x000000, 70) : g->cfg.keys;
    lv_obj_set_style_bg_color(p->o, lv_color_hex(on ? mix(c, 0xFFFFFF, 110) : c), 0);
}

static void lit_update(ab_play_t *g, uint8_t b)
{
    uint8_t ch = (uint8_t)(b ^ g->lit);
    if (!ch) return;
    g->lit = b;
    if ((ch & AB_BTN_A) && g->key[K_A].used) {
        key_paint(g, K_A, b & AB_BTN_A);
        pad_mark(g, g->key[K_A].r);
    }
    if ((ch & AB_BTN_B) && g->key[K_B].used) {
        key_paint(g, K_B, b & AB_BTN_B);
        pad_mark(g, g->key[K_B].r);
    }
    if (ch & (AB_BTN_UP | AB_BTN_DOWN | AB_BTN_LEFT | AB_BTN_RIGHT)) {
        static const uint8_t DIRS[4] = { AB_BTN_UP, AB_BTN_DOWN, AB_BTN_LEFT, AB_BTN_RIGHT };
        for (int i = 0; i < 4; i++) {
            if (!g->arm[i]) continue;
            if (b & DIRS[i]) lv_obj_remove_flag(g->arm[i], LV_OBJ_FLAG_HIDDEN);
            else lv_obj_add_flag(g->arm[i], LV_OBJ_FLAG_HIDDEN);
        }
        pad_mark(g, g->key[K_DPAD].r);
    }
}

static void build_dpad(ab_play_t *g, lv_obj_t *parent)
{
    rect_t r = g->key[K_DPAD].r;
    int S = r.w, t = S * 33 / 100;
    uint32_t col = g->cfg.dpad;
    lv_obj_t *base = box(parent);
    lv_obj_set_pos(base, r.x, r.y);
    lv_obj_set_size(base, S, S);
    g->key[K_DPAD].o = base;

    /* a shallow well in the body under the cross */
    lv_obj_t *well = box(base);
    lv_obj_set_size(well, S, S);
    lv_obj_set_style_radius(well, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(well, lv_color_hex(mix(g->cfg.body, 0x000000, 40)), 0);
    lv_obj_set_style_bg_opa(well, LV_OPA_COVER, 0);

    for (int i = 0; i < 2; i++) {
        lv_obj_t *bar = box(base);
        if (i == 0) lv_obj_set_size(bar, t, S - 20);
        else lv_obj_set_size(bar, S - 20, t);
        lv_obj_center(bar);
        lv_obj_set_style_radius(bar, 12, 0);
        lv_obj_set_style_bg_color(bar, lv_color_hex(col), 0);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
        lv_obj_set_style_shadow_width(bar, 12, 0);
        lv_obj_set_style_shadow_color(bar, lv_color_hex(0x000000), 0);
        lv_obj_set_style_shadow_opa(bar, 110, 0);
        lv_obj_set_style_shadow_offset_y(bar, 5, 0);
    }
    int arm = (S - 20 - t) / 2;
    const struct { int x, y, w, h; } A[4] = {
        { (S - t) / 2, 10, t, arm }, { (S - t) / 2, S - 10 - arm, t, arm },
        { 10, (S - t) / 2, arm, t }, { S - 10 - arm, (S - t) / 2, arm, t },
    };
    static const char *const SYM[4] = { AOS_SYM_ARROW_UP_BOLD, AOS_SYM_ARROW_DOWN_BOLD,
                                        AOS_SYM_ARROW_LEFT_BOLD, AOS_SYM_ARROW_RIGHT_BOLD };
    uint32_t lit = mix(col, 0xFFFFFF, luma(col) > 150 ? 0 : 80);
    if (luma(col) > 150) lit = mix(col, 0x000000, 60);
    for (int i = 0; i < 4; i++) {
        lv_obj_t *l = box(base);
        lv_obj_set_pos(l, A[i].x, A[i].y);
        lv_obj_set_size(l, A[i].w, A[i].h);
        lv_obj_set_style_radius(l, 12, 0);
        lv_obj_set_style_bg_color(l, lv_color_hex(lit), 0);
        lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
        lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
        g->arm[i] = l;

        lv_obj_t *ar = lv_label_create(base);
        lv_label_set_text(ar, SYM[i]);
        lv_obj_set_style_text_font(ar, &aos_sym_28, 0);
        lv_obj_set_style_text_color(ar, lv_color_hex(ink_on(col)), 0);
        lv_obj_set_style_text_opa(ar, 120, 0);
        lv_obj_update_layout(ar);
        int lw = lv_obj_get_width(ar), lh = lv_obj_get_height(ar);
        lv_obj_set_pos(ar, A[i].x + (A[i].w - lw) / 2, A[i].y + (A[i].h - lh) / 2);
    }
    lv_obj_t *hub = box(base);
    lv_obj_set_size(hub, t * 2 / 3, t * 2 / 3);
    lv_obj_center(hub);
    lv_obj_set_style_radius(hub, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(hub, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(hub, 40, 0);
}

static void build_key(ab_play_t *g, lv_obj_t *parent, int k, const char *text, const lv_font_t *font, bool round)
{
    key_t_ *p = &g->key[k];
    lv_obj_t *o = box(parent);
    lv_obj_set_pos(o, p->r.x, p->r.y);
    lv_obj_set_size(o, p->r.w, p->r.h);
    lv_obj_set_style_radius(o, round ? LV_RADIUS_CIRCLE : p->r.h / 2, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_shadow_width(o, round ? 14 : 6, 0);
    lv_obj_set_style_shadow_color(o, lv_color_hex(0x000000), 0);
    lv_obj_set_style_shadow_opa(o, 120, 0);
    lv_obj_set_style_shadow_offset_y(o, round ? 5 : 2, 0);
    p->o = o;
    p->lbl = lv_label_create(o);
    lv_label_set_text(p->lbl, text);
    lv_obj_set_style_text_font(p->lbl, font, 0);
    uint32_t c = k == K_MENU ? mix(g->cfg.body, 0x000000, 70) : g->cfg.keys;
    lv_obj_set_style_text_color(p->lbl, lv_color_hex(ink_on(c)), 0);
    lv_obj_set_style_text_opa(p->lbl, k == K_MENU ? 220 : 170, 0);
    lv_obj_center(p->lbl);
    key_paint(g, k, false);
}

static void pad_build(ab_app_t *a, ab_play_t *g)
{
    lv_obj_t *s = g->scr;
    lv_obj_clean(s);
    for (int i = 0; i < K_N; i++) {
        g->key[i].o = NULL;
        g->key[i].lbl = NULL;
    }
    for (int i = 0; i < 4; i++) g->arm[i] = NULL;
    g->led = NULL;
    g->cv = NULL;

    /* the body: one colour (a gradient this big bands) */
    lv_obj_set_style_bg_color(s, lv_color_hex(g->cfg.body), 0);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);

    /* the screen's bezel, and the picture's well inside it (black: under
     * the picture LVGL never draws anything else) */
    lv_obj_t *bz = box(s);
    lv_obj_set_pos(bz, g->bezel.x, g->bezel.y);
    lv_obj_set_size(bz, g->bezel.w, g->bezel.h);
    lv_obj_set_style_radius(bz, 20, 0);
    lv_obj_set_style_bg_color(bz, lv_color_hex(0x0A0A0C), 0);
    lv_obj_set_style_bg_opa(bz, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(bz, 2, 0);
    lv_obj_set_style_border_color(bz, lv_color_hex(mix(g->cfg.body, 0x000000, 120)), 0);
    lv_obj_t *well = box(s);
    lv_obj_set_pos(well, g->pic.x, g->pic.y);
    lv_obj_set_size(well, g->pic.w, g->pic.h);
    lv_obj_set_style_bg_color(well, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(well, LV_OPA_COVER, 0);

    /* the LED, in the bezel's corner: lit with the game's RGB LED */
    g->led = box(s);
    lv_obj_set_size(g->led, 14, 14);
    lv_obj_set_pos(g->led, g->bezel.x + g->bezel.w - 30, g->land ? g->bezel.y + 4 : g->pic.y + g->pic.h + 12);
    lv_obj_set_style_radius(g->led, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(g->led, lv_color_hex(0x202024), 0);
    lv_obj_set_style_bg_opa(g->led, LV_OPA_COVER, 0);
    g->led_on = 0xFF;

    bool menu = ab_menu_is_open(a);
    if (!menu || !g->land) {
        if (g->key[K_DPAD].used) build_dpad(g, s);
        if (g->key[K_A].used) build_key(g, s, K_A, "A", aos_font_title, true);
        if (g->key[K_B].used) build_key(g, s, K_B, "B", aos_font_title, true);
    }
    if (!menu && g->key[K_MENU].used) build_key(g, s, K_MENU, AOS_SYM_PAUSE, &aos_sym_28, false);

    g->msg = lv_label_create(s);
    lv_label_set_long_mode(g->msg, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(g->msg, g->pic.w - 40);
    lv_obj_set_style_text_align(g->msg, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(g->msg, lv_color_hex(AB_C_TEXT), 0);
    lv_obj_set_style_text_font(g->msg, aos_font_body, 0);
    lv_obj_set_pos(g->msg, g->pic.x + 20, g->pic.y + g->pic.h / 2 - 50);
    lv_obj_add_flag(g->msg, LV_OBJ_FLAG_HIDDEN);

    g->lit = 0;
    for (int i = 0; i < FB_N; i++) g->fbr[i] = (fbrec_t){ 0 };
    g->redo = true;
    g->redraw = true;
}

static void show_msg(ab_play_t *g, const char *text)
{
    if (!g->msg) return;
    if (text) {
        lv_label_set_text(g->msg, text);
        lv_obj_remove_flag(g->msg, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(g->msg, LV_OBJ_FLAG_HIDDEN);
    }
    g->redo = true;
}

static void led_show(ab_play_t *g, uint8_t led)
{
    if (!g->led || led == g->led_on) return;
    g->led_on = led;
    uint32_t c = 0x202024;
    if (led & 7) c = (led & 1 ? 0xFF3030 : 0) | (led & 2 ? 0x30FF30 : 0) | (led & 4 ? 0x3050FF : 0);
    lv_obj_set_style_bg_color(g->led, lv_color_hex(c), 0);
    lv_obj_set_style_shadow_width(g->led, led & 7 ? 16 : 0, 0);
    lv_obj_set_style_shadow_color(g->led, lv_color_hex(c), 0);
    lv_area_t ca;
    lv_obj_get_coords(g->led, &ca);
    pad_mark(g, (rect_t){ ca.x1 - g->ox - 12, ca.y1 - g->oy - 12, 40, 40 });
}

/* ---------------------------------------------------------------------------
 * Fingers, gamepads, keyboard
 * ------------------------------------------------------------------------ */

static bool in_rect(rect_t r, int x, int y, int grow)
{
    return x >= r.x - grow && x < r.x + r.w + grow && y >= r.y - grow && y < r.y + r.h + grow;
}

static int claim(ab_play_t *g, int x, int y)
{
    if (in_rect(g->pic, x, y, 0)) return OWN_NONE;
    if (g->key[K_A].used) {
        rect_t a = g->key[K_A].r, b = g->key[K_B].r;
        int x0 = a.x < b.x ? a.x : b.x, y0 = a.y < b.y ? a.y : b.y;
        int x1 = a.x + a.w > b.x + b.w ? a.x + a.w : b.x + b.w;
        int y1 = a.y + a.h > b.y + b.h ? a.y + a.h : b.y + b.h;
        if (in_rect((rect_t){ x0, y0, x1 - x0, y1 - y0 }, x, y, 40)) return OWN_FACE;
    }
    if (g->key[K_DPAD].used && in_rect(g->key[K_DPAD].r, x, y, 50)) return K_DPAD;
    if (g->key[K_MENU].used && in_rect(g->key[K_MENU].r, x, y, 16)) return K_MENU;
    return OWN_NONE;
}

static uint8_t dpad_dirs(ab_play_t *g, int x, int y)
{
    rect_t r = g->key[K_DPAD].r;
    int dx = x - (r.x + r.w / 2), dy = y - (r.y + r.h / 2);
    int dead = r.w * 10 / 100;
    if (dx * dx + dy * dy < dead * dead) return 0;
    int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    uint8_t b = 0;
    if (ax * 1000 > ay * 414) b |= dx < 0 ? AB_BTN_LEFT : AB_BTN_RIGHT;
    if (ay * 1000 > ax * 414) b |= dy < 0 ? AB_BTN_UP : AB_BTN_DOWN;
    return b;
}

static uint8_t face_btns(ab_play_t *g, int x, int y)
{
    uint8_t b = 0;
    int best = -1, bd = 0;
    static const struct { int k; uint8_t btn; } F[2] = { { K_A, AB_BTN_A }, { K_B, AB_BTN_B } };
    for (int i = 0; i < 2; i++) {
        rect_t r = g->key[F[i].k].r;
        int cx = r.x + r.w / 2, cy = r.y + r.h / 2;
        int rad = r.w * 62 / 100;               /* a bit past the edge: between the two is both */
        int d2 = (x - cx) * (x - cx) + (y - cy) * (y - cy);
        if (d2 <= rad * rad) b |= F[i].btn;
        if (best < 0 || d2 < bd) {
            best = i;
            bd = d2;
        }
    }
    if (!b && best >= 0) b = F[best].btn;
    return b;
}

static void touch_release(ab_play_t *g)
{
    for (int i = 0; i < AOS_TOUCH_MAX; i++) {
        g->fid[i] = 0;
        g->fown[i] = OWN_NONE;
    }
    g->touch_btn = 0;
}

static void open_menu(ab_app_t *a);

static bool touch_poll(ab_app_t *a, ab_play_t *g)
{
    aos_touch_point_t pts[AOS_TOUCH_MAX];
    aos_touch_points_n(pts, AOS_TOUCH_MAX);
    uint8_t b = 0;
    for (int i = 0; i < AOS_TOUCH_MAX; i++) {
        uint8_t id = pts[i].down ? pts[i].id : 0;
        int x = (int)pts[i].x - g->ox, y = (int)pts[i].y - g->oy;
        if (id != g->fid[i]) {
            g->fid[i] = id;
            g->fown[i] = id ? claim(g, x, y) : OWN_NONE;
            if (id && g->fown[i] == K_MENU) {
                g->fown[i] = OWN_NONE;
                open_menu(a);
                return false;
            }
        }
        if (!id) continue;
        switch (g->fown[i]) {
        case K_DPAD:   b |= dpad_dirs(g, x, y); break;
        case OWN_FACE: b |= face_btns(g, x, y); break;
        default: break;
        }
    }
    g->touch_btn = b;
    return true;
}

static uint8_t kbd_read(bool *menu)
{
    uint8_t keys[16], mods = 0;
    int n = aos_hal_usb_kbd_held(keys, (int)sizeof keys, &mods);
    uint8_t b = 0;
    for (int i = 0; i < n; i++) {
        switch (keys[i]) {
        case 0x52: b |= AB_BTN_UP; break;
        case 0x51: b |= AB_BTN_DOWN; break;
        case 0x50: b |= AB_BTN_LEFT; break;
        case 0x4F: b |= AB_BTN_RIGHT; break;
        case 0x1D: case 0x0D: b |= AB_BTN_A; break;    /* z, j */
        case 0x1B: case 0x0E: b |= AB_BTN_B; break;    /* x, k */
        case 0x29: *menu = true; break;                /* Esc */
        default: break;
        }
    }
    return b;
}

static void input_poll(ab_app_t *a, ab_play_t *g)
{
    if (!touch_poll(a, g)) return;
    uint32_t now = lv_tick_get();
    aos_pad_update(&g->pad, now);
    if (aos_pad_pressed(&g->pad, AOS_PAD_START)) {
        open_menu(a);
        return;
    }
    bool km = false;
    uint8_t b = kbd_read(&km);
    if (km && !g->kmenu) {
        g->kmenu = true;
        open_menu(a);
        return;
    }
    g->kmenu = km;
    uint32_t h = g->pad.held;
    if (h & AOS_PAD_UP) b |= AB_BTN_UP;
    if (h & AOS_PAD_DOWN) b |= AB_BTN_DOWN;
    if (h & AOS_PAD_LEFT) b |= AB_BTN_LEFT;
    if (h & AOS_PAD_RIGHT) b |= AB_BTN_RIGHT;
    if (h & AOS_PAD_A) b |= AB_BTN_A;
    if (h & AOS_PAD_B) b |= AB_BTN_B;
    b |= g->touch_btn;
    ab_run_buttons(b);
    lit_update(g, b);
}

/* ---------------------------------------------------------------------------
 * Presenting
 * ------------------------------------------------------------------------ */

static rect_t to_panel(rect_t r, int rot)
{
    switch (rot) {
    case 90:  return (rect_t){ AOS_PANEL_W - (r.y + r.h), r.x, r.h, r.w };
    case 180: return (rect_t){ AOS_PANEL_W - (r.x + r.w), AOS_PANEL_H - (r.y + r.h), r.w, r.h };
    case 270: return (rect_t){ r.y, AOS_PANEL_H - (r.x + r.w), r.h, r.w };
    default:  return r;
    }
}

static void copy_box(ab_play_t *g, uint16_t *dst, const uint16_t *src, rect_t s, int rot)
{
    s.x += g->ox;
    s.y += g->oy;
    rect_t p = to_panel(s, rot);
    if (p.w <= 0 || p.h <= 0) return;
    if (p.x < 0 || p.y < 0 || p.x + p.w > AOS_PANEL_W || p.y + p.h > AOS_PANEL_H) return;
    for (int y = 0; y < p.h; y++) {
        size_t o = (size_t)(p.y + y) * AOS_PANEL_W + p.x;
        memcpy(dst + o, src + o, (size_t)p.w * 2);
    }
}

static fbrec_t *fb_rec(ab_play_t *g, uint16_t *fb)
{
    for (int i = 0; i < FB_N; i++)
        if (g->fbr[i].fb == fb) return &g->fbr[i];
    for (int i = 0; i < FB_N; i++) {
        if (!g->fbr[i].fb) {
            g->fbr[i].fb = fb;
            g->fbr[i].whole = false;
            g->fbr[i].nd = 0;
            return &g->fbr[i];
        }
    }
    return NULL;
}

static bool present_flip(ab_play_t *g, int fw, int fh)
{
    uint16_t *fb = aos_hal_display_back();
    fbrec_t *r = fb ? fb_rec(g, fb) : NULL;
    uint32_t age = 0;
    if (!r || !aos_hal_display_back_age(fb, &age, NULL)) return false;
    if (g->redo) {
        g->redo = false;
        for (int i = 0; i < FB_N; i++) g->fbr[i].whole = false;
    }
    if (age == UINT32_MAX) r->whole = false;
    if (g->pad_refr || !r->whole) {
        g->pad_refr = false;
        lv_refr_now(NULL);
    }
    int rot = aos_hal_display_get_rotation();
    rect_t p = g->pic;
    if (!aos_hal_display_blit_into_fit(fb, p.x + g->ox, p.y + g->oy, p.w, p.h, g->img, fw, fh, fw, false))
        return false;
    const uint16_t *front = NULL;
    int sw, sh;
    if (!r->whole || r->nd) {
        if (!aos_hal_display_fb(&front, &sw, &sh)) front = NULL;
    }
    if (!r->whole && front) {
        copy_box(g, fb, front, (rect_t){ 0, 0, g->w, p.y }, rot);
        copy_box(g, fb, front, (rect_t){ 0, p.y + p.h, g->w, g->h - p.y - p.h }, rot);
        copy_box(g, fb, front, (rect_t){ 0, p.y, p.x, p.h }, rot);
        copy_box(g, fb, front, (rect_t){ p.x + p.w, p.y, g->w - p.x - p.w, p.h }, rot);
        r->whole = true;
        r->nd = 0;
    } else if (front && r->nd) {
        uint32_t now = (uint32_t)aos_hal_uptime_ms();
        for (int i = 0; i < r->nd; i++) copy_box(g, fb, front, r->d[i], rot);
        if (now - g->pad_ms >= PAD_SETTLE_MS) r->nd = 0;
    }
    if (!aos_hal_display_flip(fb)) {
        r->whole = false;
        return false;
    }
    g->flips++;
    return true;
}

/* The simulator: a canvas the size of the picture, scaled on the CPU. */
static void present_canvas(ab_play_t *g, int fw, int fh)
{
    int pw = g->pic.w, ph = g->pic.h;
    if (!g->cv || g->cv_w != pw || g->cv_h != ph) {
        if (g->cv) lv_obj_delete(g->cv);
        g->cv = NULL;
        free(g->cv_buf);
        g->cv_buf = ab_psram((size_t)pw * ph * 2);
        if (!g->cv_buf) return;
        g->cv_w = pw;
        g->cv_h = ph;
        g->cv = lv_canvas_create(g->scr);
        lv_canvas_set_buffer(g->cv, g->cv_buf, pw, ph, LV_COLOR_FORMAT_RGB565);
        lv_obj_set_pos(g->cv, g->pic.x, g->pic.y);
        lv_obj_remove_flag(g->cv, LV_OBJ_FLAG_CLICKABLE);
        if (g->msg) lv_obj_move_foreground(g->msg);
    }
    if (pw == fw && ph == fh) {
        memcpy(g->cv_buf, g->img, (size_t)pw * ph * 2);
    } else {
        for (int y = 0; y < ph; y++) {
            const uint16_t *s = g->img + (size_t)(y * fh / ph) * fw;
            uint16_t *d = g->cv_buf + (size_t)y * pw;
            for (int x = 0; x < pw; x++) d[x] = s[x * fw / pw];
        }
    }
    lv_obj_invalidate(g->cv);
}

static void present(ab_play_t *g)
{
    if (!g->img || !g->view) return;
    ab_view_draw(g->view, g->frame, g->img, g->k);
    int fw = AB_W * g->k, fh = AB_H * g->k;
    bool ok = !(g->over & AOS_UI_OVER_TOAST) && present_flip(g, fw, fh);
    if (!ok) {
        ok = aos_hal_display_blit_fit(g->pic.x + g->ox, g->pic.y + g->oy, g->pic.w, g->pic.h, g->img, fw, fh, fw,
                                      false);
        if (ok) {
            g->directs++;
            g->redo = true;
        } else {
            present_canvas(g, fw, fh);
        }
    }
    g->shown++;
}

/* ---------------------------------------------------------------------------
 * The frame timer
 * ------------------------------------------------------------------------ */

static void gestures_block(ab_play_t *g, bool on)
{
    if (g->blocked != on) {
        g->blocked = on;
        aos_ui_block_gestures(on);
    }
}

static void log_rates(ab_play_t *g, uint32_t now)
{
    if (!g->log_ms) {
        g->log_ms = now;
        return;
    }
    uint32_t dt = now - g->log_ms;
    if (dt < 5000) return;
    aos_hal_log(AB_TAG, "shown %.1f/s (factor %d, %dx%d) | %u flips, %u direct, %u unchanged",
                (double)(g->shown * 1000.0f / dt), g->k, g->pic.w, g->pic.h, (unsigned)g->flips,
                (unsigned)g->directs, (unsigned)g->unchanged);
    g->log_ms = now;
    g->shown = g->flips = g->directs = g->unchanged = 0;
}

static void geometry(ab_app_t *a, ab_play_t *g)
{
    g->w = lv_obj_get_width(a->root);
    g->h = lv_obj_get_height(a->root);
    lv_area_t rc;
    lv_obj_get_coords(a->root, &rc);
    g->ox = rc.x1;
    g->oy = rc.y1;
}

static void play_frame(ab_app_t *a, ab_play_t *g)
{
    ab_run_state_t st = ab_run_state();
    if (st == AB_RUN_ERROR && !g->failed) {
        g->failed = true;
        char t[300];
        snprintf(t, sizeof t, "%s\n\n%s\n\n%s", g->game.title, ab_run_error(), _("Tocá para volver"));
        show_msg(g, t);
        gestures_block(g, false);
        return;
    }
    if (g->failed) {
        aos_touch_point_t pts[AOS_TOUCH_MAX];
        static bool was_up;
        bool down = aos_touch_points_n(pts, AOS_TOUCH_MAX) > 0;
        bool pressed = down && was_up;
        was_up = !down;
        aos_pad_update(&g->pad, lv_tick_get());
        if (aos_pad_pressed(&g->pad, AOS_PAD_A | AOS_PAD_B | AOS_PAD_START)) pressed = true;
        if (pressed) ab_play_close(a);
        return;
    }
    if (st != AB_RUN_RUNNING) return;
    if (!g->running) {
        g->running = true;
        show_msg(g, NULL);
        ab_recent_touch(&g->game);
        g->hz = aos_hal_display_refresh_request(60);
    }

    g->over = aos_ui_overlay();
    const char *cur = aos_ui_current_app();
    if (!cur || strcmp(cur, a->self->desc.id) != 0) g->over |= AOS_UI_OVER_NOT_FRONT;
    bool menu = ab_menu_is_open(a);
    bool hold = (g->over & ~(uint32_t)AOS_UI_OVER_TOAST) != 0 || menu;
    if (hold != g->held) {
        g->held = hold;
        ab_run_pause(hold);
        if (hold) {
            touch_release(g);
            ab_run_buttons(0);
            lit_update(g, 0);
        }
        gestures_block(g, !hold);
        g->redo = true;
    }
    if (menu) {
        ab_menu_step(a);
        /* the menu changed a setting: the picture shows it at once */
        if (ab_menu_is_open(a) && g->redraw && g->have_frame && !(g->over & ~(uint32_t)AOS_UI_OVER_TOAST)) {
            g->redraw = false;
            present(g);
        }
        return;
    }
    if (hold) return;
    input_poll(a, g);
    if (ab_menu_is_open(a)) return;
    uint8_t led = 0;
    if (ab_run_frame(g->frame, &g->seq, &led)) {
        g->have_frame = true;
        led_show(g, led);
        if (!memcmp(g->frame, g->prev, sizeof g->frame)) {
            if (g->same < 0xFFFF) g->same++;
        } else {
            memcpy(g->prev, g->frame, sizeof g->frame);
            g->same = 0;
        }
        if (g->same < SETTLED || g->redraw || g->redo) present(g);
        else g->unchanged++;
        g->redraw = false;
    } else if (g->redraw && g->have_frame) {
        g->redraw = false;
        present(g);
    }
    log_rates(g, (uint32_t)aos_hal_uptime_ms());
}

/* ---------------------------------------------------------------------------
 * From the app
 * ------------------------------------------------------------------------ */

static void open_menu(ab_app_t *a)
{
    ab_play_t *g = a->G;
    if (!g || !g->running || ab_menu_is_open(a)) return;
    touch_release(g);
    ab_run_pause(true);
    g->held = true;
    gestures_block(g, false);
    ab_menu_open(a);
    /* lying down the picture moves aside for the menu */
    layout(a, g);
    pad_build(a, g);
    aos_pad_reset(&g->pad, lv_tick_get());
}

bool ab_play_open(ab_app_t *a, const ab_game_t *gm)
{
    ab_play_t *g = a->G;
    if (!g) {
        g = lv_malloc_zeroed(sizeof *g);
        if (!g) return false;
        a->G = g;
    }
    uint16_t *keep_img = g->img;
    ab_view_t *keep_view = g->view;
    memset(g, 0, sizeof *g);
    g->img = keep_img;
    g->view = keep_view ? keep_view : ab_view_new();
    if (!g->view) return false;
    ab_view_clear(g->view);
    g->game = *gm;
    g->own = ab_cfg_load(g->game.key, &g->cfg);
    ab_view_config(g->view, &g->cfg);
    for (int i = 0; i < AOS_TOUCH_MAX; i++) g->fown[i] = OWN_NONE;
    g->open = true;

    g->scr = box(a->root);
    lv_obj_set_size(g->scr, LV_PCT(100), LV_PCT(100));
    lv_obj_update_layout(a->root);
    geometry(a, g);
    layout(a, g);
    pad_build(a, g);
    char t[200];
    snprintf(t, sizeof t, "%s\n%s", g->game.title, _("Cargando..."));
    show_msg(g, t);

    ab_run_volume(g->cfg.volume);
    if (!ab_run_start(&g->game, true)) {
        g->failed = true;
        snprintf(t, sizeof t, "%s\n\n%s\n\n%s", g->game.title, ab_run_error(), _("Tocá para volver"));
        show_msg(g, t);
        return true;
    }
    aos_pad_reset(&g->pad, lv_tick_get());
    aos_hal_log(AB_TAG, "opening %s (%s)", g->game.title, g->game.path);
    gestures_block(g, true);
    return true;
}

void ab_play_close(ab_app_t *a)
{
    ab_play_t *g = a->G;
    if (!g || !g->open) return;
    ab_menu_close(a);
    gestures_block(g, false);
    ab_run_stop(true);
    if (g->hz) aos_hal_display_refresh_request(0);
    g->hz = 0;
    if (g->scr) lv_obj_delete(g->scr);
    g->scr = NULL;
    g->cv = NULL;
    free(g->cv_buf);
    g->cv_buf = NULL;
    g->open = false;
    g->running = false;
    ab_lib_show(a);
}

bool ab_play_is_open(ab_app_t *a)
{
    return a->G && a->G->open;
}

void ab_play_resize(ab_app_t *a)
{
    ab_play_t *g = a->G;
    if (!g || !g->open) return;
    touch_release(g);
    geometry(a, g);
    layout(a, g);
    pad_build(a, g);
    if (!g->running && !g->failed) show_msg(g, _("Cargando..."));
    ab_menu_resize(a);
}

bool ab_play_back(ab_app_t *a)
{
    ab_play_t *g = a->G;
    if (!g || !g->open) return false;
    if (ab_menu_is_open(a)) {
        ab_menu_close(a);
        ab_play_resume(a);
        return true;
    }
    if (g->failed || !g->running) {
        ab_play_close(a);
        return true;
    }
    open_menu(a);
    return true;
}

void ab_play_destroy(ab_app_t *a)
{
    ab_play_t *g = a->G;
    if (!g) return;
    if (g->open) {
        gestures_block(g, false);
        ab_run_stop(true);
        if (g->hz) aos_hal_display_refresh_request(0);
    }
    free(g->cv_buf);
    free(g->img);
    ab_view_free(g->view);
    lv_free(g);
    a->G = NULL;
}

void ab_play_tick(ab_app_t *a)
{
    ab_play_t *g = a->G;
    if (g && g->open) play_frame(a, g);
}

/* The menu went: the game goes on, with whatever was changed. */
void ab_play_resume(ab_app_t *a)
{
    ab_play_t *g = a->G;
    if (!g || !g->open) return;
    touch_release(g);
    layout(a, g);
    pad_build(a, g);
    g->held = false;
    ab_run_pause(false);
    gestures_block(g, true);
    aos_pad_reset(&g->pad, lv_tick_get());
}

void ab_play_apply(ab_app_t *a)
{
    ab_play_t *g = a->G;
    if (!g || !g->open) return;
    ab_view_config(g->view, &g->cfg);
    ab_run_volume(g->cfg.volume);
    layout(a, g);
    pad_build(a, g);
    ab_menu_resize(a);
    g->redraw = true;
}

const ab_game_t *ab_play_game(ab_app_t *a)
{
    return a->G && a->G->open ? &a->G->game : NULL;
}

ab_cfg_t *ab_play_cfg(ab_app_t *a, bool **own)
{
    if (!a->G) return NULL;
    if (own) *own = &a->G->own;
    return &a->G->cfg;
}

void ab_play_reset(ab_app_t *a)
{
    if (!a->G || !a->G->open) return;
    ab_run_reset();
    if (a->G->view) ab_view_clear(a->G->view);
}

void ab_play_sheet_area(ab_app_t *a, int *x, int *y, int *w, int *h)
{
    ab_play_t *g = a->G;
    int W = lv_obj_get_width(a->root), H = lv_obj_get_height(a->root);
    if (!g || !g->open) {
        *x = 0; *y = 0; *w = W; *h = H;
        return;
    }
    if (W > H) {
        *x = W / 2;
        *y = 0;
        *w = W - W / 2;
        *h = H;
    } else {
        *x = 0;
        *y = g->bezel.y + g->bezel.h + 14;
        *w = W;
        *h = H - *y;
    }
}
