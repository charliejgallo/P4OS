/*
 * P4OS - Commodore 64: the screen while it runs.
 *
 *   upright (720 wide)              lying down (1280 wide)
 *   +--------------------+          +------+------------------+------+
 *   | +----------------+ |          |      |                  |  ≡ ⌨ |
 *   | |    picture     | |          |  ✚   |     picture      |      |
 *   | +----------------+ |          |      |                  | FIRE |
 *   |  ≡  ⌨  J2    ● 1541|          |      |                  | 1 2 3|
 *   | +----------------+ |          +------+------------------+------+
 *   | |  the keyboard  | |
 *   | |  or ✚ and FIRE | |          with the keyboard: it takes the
 *   | +----------------+ |          bottom, the picture shrinks above
 *   +--------------------+
 *
 * The keyboard shows when the setting says (always, never, or only while
 * no USB keyboard is plugged in) and the ⌨ key shows or hides it at any
 * time. Without it there is a joystick: the cross, FIRE, and three keys
 * that type what the menu says (SPACE, F1 and RUN/STOP at first), the
 * same as a gamepad's B, L and R. J2 is the port the joystick is in; a
 * tap moves it to the other.
 *
 * Fingers (aos_touch_points_n, up to five): each owns what it landed on
 * until it lifts. Gamepads (aos_pad.h): the directions and A are the
 * joystick, B, L and R the three keys, START the menu. A USB keyboard
 * types into the C64 (cx_kbd.c); F12 opens the menu, PageUp is RESTORE.
 *
 * The picture goes up as the Emulador's does: cx_view draws it at a whole
 * factor, the PPA scales it into the panel's free buffer, what LVGL drew
 * around it is brought up to date in that buffer from the one on screen,
 * and the buffer is flipped to. In the simulator, a canvas.
 */
#include "cx.h"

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
#define DIRTY_N         8
#define PAD_SETTLE_MS   60
#define REDO_SETTLE_MS  250             /* a rebuilt screen: copied whole a while */
#define TAP_MS          60
#define TAP_GAP_MS      40
#define TAPS_MAX        16

enum { OWN_NONE = -1, OWN_KBD = 1, OWN_DPAD, OWN_FIRE, OWN_X0, OWN_X1, OWN_X2 };

typedef struct { int x, y, w, h; } rect_t;

typedef struct {
    uint16_t *fb;
    bool      whole;
    int       nd;
    rect_t    d[DIRTY_N];
} fbrec_t;

struct cx_play {
    cx_media_t  md;
    cx_cfg_t    cfg;
    bool        own;
    bool        open, running, failed;

    lv_obj_t   *scr;
    lv_obj_t   *msg;
    lv_obj_t   *led, *status;
    lv_obj_t   *b_menu, *b_kbd, *b_port;
    lv_obj_t   *arm[4];
    lv_obj_t   *fire_o;
    lv_obj_t   *x_o[3];
    cx_kbd_t   *kbd;

    int         w, h, ox, oy;
    bool        land;
    rect_t      pic, bar, kb_r, dpad_r, fire_r, x_r[3];
    rect_t      r_menu, r_kbd, r_port, r_80;
    lv_obj_t   *b_80;
    bool        c128;           /* the machine is a C128 (its keys, the 40/80 key) */
    bool        vdc;            /* the frames are the VDC's: 80 columns          */
    bool        caps_hw;        /* the USB keyboard's Caps Lock, held            */
    bool        caps;           /* the C128's CAPS LOCK, locked                  */
    bool        kbd_on;
    int         kbd_user;       /* -1: as the setting says; 0/1: the user's   */
    bool        hw_kbd;
    uint32_t    hw_ms;

    int         k, cw, ch;
    uint16_t   *img;
    cx_view_t  *view;
    uint8_t    *frame;
    uint32_t    seq;
    int         fb_h;
    bool        have_frame, redraw;
    bool        frame_vdc;      /* the last frame taken is the VDC's             */

    uint8_t     fid[AOS_TOUCH_MAX];
    int         fown[AOS_TOUCH_MAX];
    bool        rebuilt;        /* a finger's tap rebuilt the screen      */
    uint8_t     t_joy, t_x;
    uint8_t     lit_joy, lit_x;
    aos_pad_t   pad;
    bool        kmenu;

    /* characters from a USB keyboard, typed as taps */
    struct { uint8_t key, shift; } taps[TAPS_MAX];
    int         ntaps;
    uint32_t    tap_t;
    int         tap_phase;      /* 0 idle, 1 down, 2 gap */

    bool        blocked, held;
    uint32_t    over;
    int         hz;
    cx_status_t st;
    uint32_t    st_ms;
    uint8_t     shown_led, shown_warp, shown_exact;

    fbrec_t     fbr[FB_N];
    bool        redo, pad_refr;
    uint32_t    redo_ms;        /* when the screen was rebuilt               */
    uint32_t    pad_ms;
    uint16_t   *cv_buf;
    lv_obj_t   *cv;
    int         cv_w, cv_h;

    uint32_t    log_ms, shown, flips, directs;
};

static cx_play_t *s_play;           /* for the keyboard's handler */

/* ---------------------------------------------------------------------------
 * Layout
 * ------------------------------------------------------------------------ */

static bool want_kbd(cx_play_t *g)
{
    if (g->kbd_user >= 0) return g->kbd_user != 0;
    switch (g->cfg.kbd) {
    case CX_KBD_ALWAYS: return true;
    case CX_KBD_NEVER: return false;
    default: return !g->hw_kbd;
    }
}

/* The picture in a box: the crop's shape, as big as it fits (or a whole
 * factor of it). Widths a multiple of 4, for the PPA. */
static rect_t fit(cx_play_t *g, int bx, int by, int bw, int bh, bool center_v)
{
    int cx, cy, cw, ch;
    cx_view_crop(&g->cfg, g->fb_h, &cx, &cy, &cw, &ch);
    if (g->vdc) {
        /* 640x200 on a 4:3 monitor */
        cw = 640;
        ch = 480;
    }
    int pw, ph;
    if (g->cfg.scale == CX_SCALE_INT) {
        int k = bw / cw < bh / ch ? bw / cw : bh / ch;
        if (k < 1) k = 1;
        pw = cw * k;
        ph = ch * k;
        if (pw > bw || ph > bh) {
            pw = bw;
            ph = bw * ch / cw;
        }
    } else {
        pw = bw;
        ph = bw * ch / cw;
        if (ph > bh) {
            ph = bh;
            pw = bh * cw / ch;
        }
    }
    pw &= ~3;
    ph = pw * ch / cw;
    return (rect_t){ bx + (bw - pw) / 2, center_v ? by + (bh - ph) / 2 : by, pw, ph };
}

static void layout(cx_app_t *a, cx_play_t *g)
{
    int W = g->w, H = g->h;
    g->land = W > H;
    g->kbd_on = want_kbd(g);
    bool menu = cx_menu_is_open(a);
    int pct = g->cfg.size == 0 ? 82 : g->cfg.size == 2 ? 118 : 100;
    bool pad = g->cfg.size != CX_SIZE_HIDDEN;      /* the cross and FIRE on the screen */
    memset(&g->kb_r, 0, sizeof g->kb_r);
    memset(&g->dpad_r, 0, sizeof g->dpad_r);
    memset(&g->fire_r, 0, sizeof g->fire_r);
    memset(g->x_r, 0, sizeof g->x_r);
    int B = 76;                                     /* a toolbar button */

    if (!g->land) {
        g->pic = fit(g, 0, 8, W, H / 2, false);
        g->bar = (rect_t){ 0, g->pic.y + g->pic.h + 8, W, B };
        int top = g->bar.y + g->bar.h + 8, bot = H - 10;
        if (g->kbd_on) {
            /* at the bottom, where the thumbs are, as tall as there is room */
            int kh = (bot - top) < 560 ? bot - top : 560;
            g->kb_r = (rect_t){ 4, bot - kh, W - 8, kh };
        } else if (pad) {
            int D = 300 * pct / 100, F = 170 * pct / 100;
            if (D > bot - top - 20) D = bot - top - 20;
            int cy = (top + bot) / 2;
            g->dpad_r = (rect_t){ W * 28 / 100 - D / 2, cy - D / 2, D, D };
            g->fire_r = (rect_t){ W * 74 / 100 - F / 2, cy - F / 2 + 30, F, F };
            int xw = 110, xh = 56, xy = g->fire_r.y - xh - 26;
            for (int i = 0; i < 3; i++) g->x_r[i] = (rect_t){ W * 74 / 100 - 3 * xw / 2 - 8 + i * (xw + 8), xy, xw, xh };
        }
        int bx = 16;
        g->r_menu = (rect_t){ bx, g->bar.y, 96, B };
        g->r_kbd = (rect_t){ bx + 108, g->bar.y, 96, B };
        g->r_port = (rect_t){ bx + 216, g->bar.y, 96, B };
        g->r_80 = g->c128 ? (rect_t){ bx + 324, g->bar.y, 120, B } : (rect_t){ 0, 0, 0, 0 };
    } else {
        int side = 104;                             /* the toolbar's column */
        if (menu) {
            g->pic = fit(g, 16, 16, W / 2 - 32, H - 32, true);
            g->bar = (rect_t){ 0, 0, 0, 0 };
        } else if (g->kbd_on) {
            int kh = 300;
            g->kb_r = (rect_t){ 6, H - kh - 6, W - 12, kh };
            g->pic = fit(g, side, 8, W - 2 * side, H - kh - 22, true);
            g->bar = (rect_t){ W - side, 8, side, H - kh - 22 };
        } else if (!pad) {
            /* no joystick on the screen: the toolbar in a column, the
             * picture as big as the rest allows */
            g->pic = fit(g, side, 8, W - 2 * side, H - 16, true);
            g->bar = (rect_t){ W - side, 8, side, H - 16 };
        } else {
            int band = 250 * pct / 100;
            if (band > 300) band = 300;
            g->pic = fit(g, band, 10, W - 2 * band, H - 20, true);
            int D = 220 * pct / 100, F = 150 * pct / 100;
            if (D > band - 20) D = band - 20;
            if (F > band - 40) F = band - 40;
            g->dpad_r = (rect_t){ band / 2 - D / 2, H / 2 - D / 2 + 20, D, D };
            int rx = W - band / 2;
            g->fire_r = (rect_t){ rx - F / 2, H / 2 - F / 2 + 70, F, F };
            int xw = (band - 40) / 3, xh = 52;
            for (int i = 0; i < 3; i++) g->x_r[i] = (rect_t){ W - band + 14 + i * (xw + 6), H - xh - 20, xw, xh };
            g->bar = (rect_t){ W - band, 10, band, B };
        }
        if (!menu) {
            if (g->kbd_on || !pad) {
                int bx = g->bar.x + (g->bar.w - 88) / 2;
                g->r_menu = (rect_t){ bx, g->bar.y, 88, 72 };
                g->r_kbd = (rect_t){ bx, g->bar.y + 84, 88, 72 };
                g->r_port = (rect_t){ bx, g->bar.y + 168, 88, 72 };
                g->r_80 = g->c128 ? (rect_t){ bx, g->bar.y + 252, 88, 72 } : (rect_t){ 0, 0, 0, 0 };
            } else {
                int bw = (g->bar.w - 32) / 3;
                g->r_menu = (rect_t){ g->bar.x + 8, g->bar.y, bw, 72 };
                g->r_kbd = (rect_t){ g->bar.x + 16 + bw, g->bar.y, bw, 72 };
                g->r_port = (rect_t){ g->bar.x + 24 + 2 * bw, g->bar.y, bw, 72 };
                g->r_80 = g->c128 ? (rect_t){ g->bar.x + 8, g->bar.y + 84, g->bar.w - 32, 64 } : (rect_t){ 0, 0, 0, 0 };
            }
        } else {
            memset(&g->r_menu, 0, sizeof g->r_menu);
            memset(&g->r_kbd, 0, sizeof g->r_kbd);
            memset(&g->r_port, 0, sizeof g->r_port);
            memset(&g->r_80, 0, sizeof g->r_80);
        }
    }
    int cx, cy;
    cx_view_crop(&g->cfg, g->fb_h, &cx, &cy, &g->cw, &g->ch);
    int k = cx_view_factor(&g->cfg, g->fb_h, g->pic.w, g->pic.h);
    if (k != g->k || !g->img) {
        free(g->img);
        g->k = k;
        size_t vic = (size_t)C64_FB_W * k * C64_FB_H * k * 2, vdc = (size_t)C128_VDC_W * C128_VDC_H * 2 * 2;
        g->img = cx_psram(vic > vdc ? vic : vdc);
    }
    g->redraw = true;
}

/* ---------------------------------------------------------------------------
 * What LVGL draws
 * ------------------------------------------------------------------------ */

static lv_obj_t *box(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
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

static void pad_mark(cx_play_t *g, rect_t r)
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

static lv_obj_t *tool(cx_play_t *g, rect_t r, const char *sym, const char *text)
{
    lv_obj_t *o = box(g->scr);
    lv_obj_set_pos(o, r.x, r.y);
    lv_obj_set_size(o, r.w, r.h);
    lv_obj_set_style_radius(o, 18, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(CX_C_CARD2), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_t *l = label(o, sym ? sym : text, sym ? &aos_sym_28 : aos_font_body, CX_C_TEXT);
    lv_obj_center(l);
    return o;
}

static void port_label(cx_play_t *g)
{
    if (!g->b_port) return;
    lv_obj_t *l = lv_obj_get_child(g->b_port, 0);
    if (l) lv_label_set_text(l, g->cfg.port == 1 ? "J1" : "J2");
}

static void build_dpad(cx_play_t *g)
{
    rect_t r = g->dpad_r;
    int S = r.w, t = S * 33 / 100;
    lv_obj_t *base = box(g->scr);
    lv_obj_set_pos(base, r.x, r.y);
    lv_obj_set_size(base, S, S);
    lv_obj_t *well = box(base);
    lv_obj_set_size(well, S, S);
    lv_obj_set_style_radius(well, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(well, lv_color_hex(0x0C0B10), 0);
    lv_obj_set_style_bg_opa(well, LV_OPA_COVER, 0);
    for (int i = 0; i < 2; i++) {
        lv_obj_t *bar = box(base);
        if (i == 0) lv_obj_set_size(bar, t, S - 20);
        else lv_obj_set_size(bar, S - 20, t);
        lv_obj_center(bar);
        lv_obj_set_style_radius(bar, 12, 0);
        lv_obj_set_style_bg_color(bar, lv_color_hex(0x2A2733), 0);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    }
    int arm = (S - 20 - t) / 2;
    const struct { int x, y, w, h; } A[4] = {
        { (S - t) / 2, 10, t, arm }, { (S - t) / 2, S - 10 - arm, t, arm },
        { 10, (S - t) / 2, arm, t }, { S - 10 - arm, (S - t) / 2, arm, t },
    };
    static const char *const SYM[4] = { AOS_SYM_ARROW_UP_BOLD, AOS_SYM_ARROW_DOWN_BOLD,
                                        AOS_SYM_ARROW_LEFT_BOLD, AOS_SYM_ARROW_RIGHT_BOLD };
    for (int i = 0; i < 4; i++) {
        lv_obj_t *l = box(base);
        lv_obj_set_pos(l, A[i].x, A[i].y);
        lv_obj_set_size(l, A[i].w, A[i].h);
        lv_obj_set_style_radius(l, 12, 0);
        lv_obj_set_style_bg_color(l, lv_color_hex(CX_C_ACCENT), 0);
        lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
        lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
        g->arm[i] = l;
        lv_obj_t *ar = label(base, SYM[i], &aos_sym_28, CX_C_DIM);
        lv_obj_update_layout(ar);
        int lw = lv_obj_get_width(ar), lh = lv_obj_get_height(ar);
        lv_obj_set_pos(ar, A[i].x + (A[i].w - lw) / 2, A[i].y + (A[i].h - lh) / 2);
    }
}

static void build_fire(cx_play_t *g)
{
    rect_t r = g->fire_r;
    lv_obj_t *o = box(g->scr);
    lv_obj_set_pos(o, r.x, r.y);
    lv_obj_set_size(o, r.w, r.h);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(0xC8352E), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_shadow_width(o, 14, 0);
    lv_obj_set_style_shadow_color(o, lv_color_hex(0x000000), 0);
    lv_obj_set_style_shadow_opa(o, 120, 0);
    lv_obj_t *l = label(o, "FIRE", aos_font_body, 0xFFF4F0);
    lv_obj_center(l);
    g->fire_o = o;
    for (int i = 0; i < 3; i++) {
        rect_t x = g->x_r[i];
        lv_obj_t *b = box(g->scr);
        lv_obj_set_pos(b, x.x, x.y);
        lv_obj_set_size(b, x.w, x.h);
        lv_obj_set_style_radius(b, 14, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(0x3E3229), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        const char *kn = g->cfg.btn[i] == C64K_RUNSTOP ? "STOP" : cx_key_name(g->cfg.btn[i]);
        lv_obj_t *t = label(b, kn, strlen(kn) * 11 + 8 <= (size_t)x.w ? aos_font_caption : aos_font_tiny, 0xF4EEE4);
        lv_obj_center(t);
        g->x_o[i] = b;
    }
}

static void lit_update(cx_play_t *g, uint8_t joy, uint8_t xk)
{
    uint8_t ch = (uint8_t)(joy ^ g->lit_joy);
    if (ch & 0x0F) {
        static const uint8_t DIRS[4] = { C64J_UP, C64J_DOWN, C64J_LEFT, C64J_RIGHT };
        for (int i = 0; i < 4; i++) {
            if (!g->arm[i]) continue;
            if (joy & DIRS[i]) lv_obj_remove_flag(g->arm[i], LV_OBJ_FLAG_HIDDEN);
            else lv_obj_add_flag(g->arm[i], LV_OBJ_FLAG_HIDDEN);
        }
        if (g->dpad_r.w) pad_mark(g, g->dpad_r);
    }
    if ((ch & C64J_FIRE) && g->fire_o) {
        lv_obj_set_style_bg_color(g->fire_o, lv_color_hex(joy & C64J_FIRE ? 0xF06A5C : 0xC8352E), 0);
        pad_mark(g, g->fire_r);
    }
    g->lit_joy = joy;
    uint8_t cx = (uint8_t)(xk ^ g->lit_x);
    for (int i = 0; i < 3; i++) {
        if (!(cx & (1 << i)) || !g->x_o[i]) continue;
        lv_obj_set_style_bg_color(g->x_o[i], lv_color_hex(xk & (1 << i) ? 0x8C7A68 : 0x3E3229), 0);
        pad_mark(g, g->x_r[i]);
    }
    g->lit_x = xk;
}

static void status_show(cx_play_t *g, bool force)
{
    if (!g->led) return;
    uint8_t led = g->st.led, warp = g->st.warp, exact = g->st.exact | (g->st.cpm << 1);
    if (!force && led == g->shown_led && warp == g->shown_warp && exact == g->shown_exact) return;
    g->shown_led = led;
    g->shown_warp = warp;
    g->shown_exact = exact;
    lv_obj_set_style_bg_color(g->led, lv_color_hex(led ? 0xFF3B30 : 0x3A2020), 0);
    if (g->status) {
        char t[48];
        snprintf(t, sizeof t, "%s%s%s%s", g->st.cpm ? "CP/M  " : "", (exact & 1) ? "1541" : "",
                 (exact & 1) && warp ? "  " : "", warp ? AOS_SYM_LIGHTNING_BOLT : "");
        lv_label_set_text(g->status, t);
    }
    lv_area_t a;
    lv_obj_get_coords(g->led, &a);
    pad_mark(g, (rect_t){ a.x1 - g->ox - 8, a.y1 - g->oy - 8, 200, 60 });
}

static void screen_build(cx_app_t *a, cx_play_t *g)
{
    lv_obj_t *s = g->scr;
    if (g->kbd) {
        cx_kbd_free(g->kbd);
        g->kbd = NULL;
    }
    lv_obj_clean(s);
    for (int i = 0; i < 4; i++) g->arm[i] = NULL;
    for (int i = 0; i < 3; i++) g->x_o[i] = NULL;
    g->fire_o = g->led = g->status = NULL;
    g->b_menu = g->b_kbd = g->b_port = g->b_80 = NULL;
    g->cv = NULL;

    lv_obj_set_style_bg_color(s, lv_color_hex(CX_C_BG), 0);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
    lv_obj_t *well = box(s);
    lv_obj_set_pos(well, g->pic.x, g->pic.y);
    lv_obj_set_size(well, g->pic.w, g->pic.h);
    lv_obj_set_style_bg_color(well, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(well, LV_OPA_COVER, 0);

    bool menu = cx_menu_is_open(a);
    if (!menu) {
        g->b_menu = tool(g, g->r_menu, AOS_SYM_PAUSE, NULL);
        g->b_kbd = tool(g, g->r_kbd, AOS_SYM_KEYBOARD, NULL);
        if (g->kbd_on) lv_obj_set_style_bg_color(g->b_kbd, lv_color_hex(CX_C_ACCENT), 0);
        g->b_port = tool(g, g->r_port, NULL, "J2");
        port_label(g);
        g->b_80 = NULL;
        if (g->r_80.w) {
            g->b_80 = tool(g, g->r_80, NULL, "40/80");
            if (g->cfg.eighty) lv_obj_set_style_bg_color(g->b_80, lv_color_hex(CX_C_ACCENT), 0);
        }
        /* the drive's LED and what runs */
        g->led = box(s);
        lv_obj_set_size(g->led, 16, 16);
        lv_obj_set_style_radius(g->led, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(g->led, LV_OPA_COVER, 0);
        g->status = label(s, "", aos_font_caption, CX_C_DIM);
        if (!g->land) {
            lv_obj_set_pos(g->led, g->w - 190, g->bar.y + g->bar.h / 2 - 8);
            lv_obj_set_pos(g->status, g->w - 160, g->bar.y + g->bar.h / 2 - 14);
        } else if (g->kbd_on || g->cfg.size == CX_SIZE_HIDDEN) {
            rect_t last = g->r_80.w ? g->r_80 : g->r_port;
            lv_obj_set_pos(g->led, g->bar.x + 20, last.y + last.h + 24);
            lv_obj_set_pos(g->status, g->bar.x + 44, last.y + last.h + 18);
        } else {
            lv_obj_set_pos(g->led, g->bar.x + 20, g->bar.y + g->bar.h + 20);
            lv_obj_set_pos(g->status, g->bar.x + 44, g->bar.y + g->bar.h + 14);
        }
        if (g->kbd_on && g->kb_r.w) {
            g->kbd = cx_kbd_new(s, g->kb_r.x, g->kb_r.y, g->kb_r.w, g->kb_r.h, g->c128);
        } else if (g->dpad_r.w) {
            build_dpad(g);
            build_fire(g);
        }
    }

    g->msg = label(s, "", aos_font_body, CX_C_TEXT);
    lv_label_set_long_mode(g->msg, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(g->msg, g->pic.w - 40);
    lv_obj_set_style_text_align(g->msg, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(g->msg, g->pic.x + 20, g->pic.y + g->pic.h / 2 - 60);
    lv_obj_add_flag(g->msg, LV_OBJ_FLAG_HIDDEN);

    g->lit_joy = g->lit_x = 0;
    g->shown_led = 0xFF;
    status_show(g, true);
    for (int i = 0; i < FB_N; i++) g->fbr[i] = (fbrec_t){ 0 };
    /* everything LVGL drew before is gone: all of it drawn again, and
     * copied whole into each frame buffer until it has surely landed */
    lv_obj_invalidate(s);
    g->redo = true;
    g->redo_ms = (uint32_t)aos_hal_uptime_ms();
    g->redraw = true;
}

static void show_msg(cx_play_t *g, const char *text)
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

/* ---------------------------------------------------------------------------
 * The USB keyboard's characters
 * ------------------------------------------------------------------------ */

static void tap_push(cx_play_t *g, uint8_t key, uint8_t shift)
{
    if (g->ntaps < TAPS_MAX) {
        g->taps[g->ntaps].key = key;
        g->taps[g->ntaps].shift = shift;
        g->ntaps++;
    }
}

static bool hwkbd_cb(uint32_t key, uint8_t mods)
{
    cx_play_t *g = s_play;
    (void)mods;
    if (!g || !g->open || !g->running) return false;
    static const struct { char ch; uint8_t key, shift; } SYM[] = {
        { '!', C64K_1, 1 }, { '"', C64K_2, 1 }, { '#', C64K_3, 1 }, { '$', C64K_4, 1 }, { '%', C64K_5, 1 },
        { '&', C64K_6, 1 }, { '\'', C64K_7, 1 }, { '(', C64K_8, 1 }, { ')', C64K_9, 1 }, { '+', C64K_PLUS, 0 },
        { '-', C64K_MINUS, 0 }, { '*', C64K_ASTERISK, 0 }, { '/', C64K_SLASH, 0 }, { '=', C64K_EQUAL, 0 },
        { ':', C64K_COLON, 0 }, { ';', C64K_SEMICOLON, 0 }, { ',', C64K_COMMA, 0 }, { '.', C64K_PERIOD, 0 },
        { '<', C64K_COMMA, 1 }, { '>', C64K_PERIOD, 1 }, { '?', C64K_SLASH, 1 }, { '@', C64K_AT, 0 },
        { '[', C64K_COLON, 1 }, { ']', C64K_SEMICOLON, 1 }, { '^', C64K_UPARROW, 0 }, { '_', C64K_LEFTARROW, 0 },
        { '`', C64K_LEFTARROW, 0 },
    };
    if (key == 0xA3) {                              /* the pound sign */
        tap_push(g, C64K_POUND, 0);
        return true;
    }
    if (key < 128) {
        for (unsigned i = 0; i < sizeof SYM / sizeof SYM[0]; i++) {
            if ((uint32_t)(unsigned char)SYM[i].ch == key) {
                tap_push(g, SYM[i].key, SYM[i].shift);
                return true;
            }
        }
    }
    return true;                                    /* the rest is read as held keys */
}

static void hwkbd_grab(bool on)
{
    aos_ui_hwkbd_handler(on ? hwkbd_cb : NULL);
}

/* the tap in progress into the matrix; SHIFT only if the symbol wants it */
static void taps_apply(cx_play_t *g, uint8_t kbd[8])
{
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (!g->ntaps) {
        g->tap_phase = 0;
        return;
    }
    if (g->tap_phase == 0) {
        g->tap_phase = 1;
        g->tap_t = now;
    }
    if (g->tap_phase == 1) {
        kbd[C64K_LSHIFT >> 3] &= (uint8_t)~(1 << (C64K_LSHIFT & 7));
        kbd[C64K_RSHIFT >> 3] &= (uint8_t)~(1 << (C64K_RSHIFT & 7));
        uint8_t k = g->taps[0].key;
        kbd[k >> 3] |= (uint8_t)(1 << (k & 7));
        if (g->taps[0].shift) kbd[C64K_LSHIFT >> 3] |= (uint8_t)(1 << (C64K_LSHIFT & 7));
        if (now - g->tap_t >= TAP_MS) {
            g->tap_phase = 2;
            g->tap_t = now;
        }
    } else if (g->tap_phase == 2 && now - g->tap_t >= TAP_GAP_MS) {
        memmove(&g->taps[0], &g->taps[1], sizeof g->taps[0] * (size_t)(g->ntaps - 1));
        g->ntaps--;
        g->tap_phase = 0;
    }
}

/* ---------------------------------------------------------------------------
 * Fingers, gamepads, keyboards
 * ------------------------------------------------------------------------ */

static bool in_rect(rect_t r, int x, int y, int grow)
{
    return r.w > 0 && x >= r.x - grow && x < r.x + r.w + grow && y >= r.y - grow && y < r.y + r.h + grow;
}

static void open_menu(cx_app_t *a);
static void kbd_toggle(cx_app_t *a, cx_play_t *g);
static void port_toggle(cx_play_t *g);
static void eighty_toggle(cx_app_t *a, cx_play_t *g);

static int claim(cx_app_t *a, cx_play_t *g, int x, int y)
{
    if (in_rect(g->r_menu, x, y, 6)) {
        open_menu(a);
        return OWN_NONE;
    }
    if (in_rect(g->r_kbd, x, y, 6)) {
        kbd_toggle(a, g);
        return OWN_NONE;
    }
    if (in_rect(g->r_80, x, y, 6)) {
        eighty_toggle(a, g);
        return OWN_NONE;
    }
    if (in_rect(g->r_port, x, y, 6)) {
        port_toggle(g);
        return OWN_NONE;
    }
    if (g->kbd && cx_kbd_owns(g->kbd, x + g->ox, y + g->oy)) return OWN_KBD;
    if (in_rect(g->pic, x, y, 0)) return OWN_NONE;
    if (in_rect(g->fire_r, x, y, 30)) return OWN_FIRE;
    for (int i = 0; i < 3; i++)
        if (in_rect(g->x_r[i], x, y, 6)) return OWN_X0 + i;
    if (in_rect(g->dpad_r, x, y, 60)) return OWN_DPAD;
    return OWN_NONE;
}

static uint8_t dpad_dirs(cx_play_t *g, int x, int y)
{
    rect_t r = g->dpad_r;
    int dx = x - (r.x + r.w / 2), dy = y - (r.y + r.h / 2);
    int dead = r.w * 10 / 100;
    if (dx * dx + dy * dy < dead * dead) return 0;
    int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    uint8_t b = 0;
    if (ax * 1000 > ay * 414) b |= dx < 0 ? C64J_LEFT : C64J_RIGHT;
    if (ay * 1000 > ax * 414) b |= dy < 0 ? C64J_UP : C64J_DOWN;
    return b;
}

static void touch_release(cx_play_t *g)
{
    for (int i = 0; i < AOS_TOUCH_MAX; i++) {
        g->fid[i] = 0;
        g->fown[i] = OWN_NONE;
    }
    g->t_joy = g->t_x = 0;
    if (g->kbd) cx_kbd_release(g->kbd);
}

/* The keys and the joystick let go, the fingers kept (still down, they
 * own nothing now): after a tap that rebuilt the screen. */
static void soft_release(cx_play_t *g)
{
    for (int i = 0; i < AOS_TOUCH_MAX; i++) g->fown[i] = OWN_NONE;
    g->t_joy = g->t_x = 0;
    if (g->kbd) cx_kbd_release(g->kbd);
}

static bool touch_poll(cx_app_t *a, cx_play_t *g)
{
    aos_touch_point_t pts[AOS_TOUCH_MAX];
    aos_touch_points_n(pts, AOS_TOUCH_MAX);
    uint8_t joy = 0, xk = 0;
    for (int i = 0; i < AOS_TOUCH_MAX; i++) {
        uint8_t id = pts[i].down ? pts[i].id : 0;
        int sx = (int)pts[i].x, sy = (int)pts[i].y;
        int x = sx - g->ox, y = sy - g->oy;
        if (id != g->fid[i]) {
            if (g->fid[i] && g->fown[i] == OWN_KBD && g->kbd) cx_kbd_finger(g->kbd, i, sx, sy, false);
            g->fid[i] = id;
            g->fown[i] = OWN_NONE;
            if (id) {
                g->rebuilt = false;
                int own = claim(a, g, x, y);
                if (!g->open || cx_menu_is_open(a) || s_play != g) return false;
                if (g->rebuilt) {
                    g->fid[i] = id;
                    g->fown[i] = OWN_NONE;
                    return false;
                }
                g->fown[i] = own;
                if (own == OWN_KBD) cx_kbd_finger(g->kbd, i, sx, sy, true);
            }
        }
        if (!id) continue;
        switch (g->fown[i]) {
        case OWN_DPAD: joy |= dpad_dirs(g, x, y); break;
        case OWN_FIRE: joy |= C64J_FIRE; break;
        case OWN_X0: case OWN_X1: case OWN_X2: xk |= (uint8_t)(1 << (g->fown[i] - OWN_X0)); break;
        default: break;
        }
    }
    g->t_joy = joy;
    g->t_x = xk;
    return true;
}

static bool hw_kbd_present(void)
{
#if defined(AOS_SIM) || defined(AOS_SIM_BUILTIN)
    if (getenv("C64_SIM_KBD")) return true;
#endif
    char names[2][48];
    return aos_hal_usb_kbd_list(names, 2) > 0;
}

static void input_poll(cx_app_t *a, cx_play_t *g)
{
    uint32_t nowms = (uint32_t)aos_hal_uptime_ms();
    if (nowms - g->hw_ms > 1000) {
        g->hw_ms = nowms;
        bool hk = hw_kbd_present();
        if (hk != g->hw_kbd) {
            g->hw_kbd = hk;
            if (g->kbd_user < 0 && want_kbd(g) != g->kbd_on) {
                soft_release(g);
                layout(a, g);
                screen_build(a, g);
                return;
            }
        }
    }
    if (!touch_poll(a, g)) return;
    uint32_t now = lv_tick_get();
    aos_pad_update(&g->pad, now);
    if (aos_pad_pressed(&g->pad, AOS_PAD_START)) {
        open_menu(a);
        return;
    }
    uint8_t kbd[8] = { 0 }, ext[3] = { 0 };
    bool restore = false, km = false, caps_hw = false, caps = false;
    uint8_t keys[16], mods = 0;
    int n = aos_hal_usb_kbd_held(keys, (int)sizeof keys, &mods);
    cx_hwkbd_matrix(keys, n, mods, g->c128, kbd, ext, &restore, &caps_hw, &km);
    /* Caps Lock locks, as the C128's does */
    if (caps_hw && !g->caps_hw) g->caps = !g->caps;
    g->caps_hw = caps_hw;
    caps = g->caps;
    if (km && !g->kmenu) {
        g->kmenu = true;
        open_menu(a);
        return;
    }
    g->kmenu = km;
    if (g->kbd) {
        cx_kbd_matrix(g->kbd, kbd, ext, &restore, &caps);
        lv_area_t d;
        if (cx_kbd_take_dirty(g->kbd, &d))
            pad_mark(g, (rect_t){ d.x1 - g->ox, d.y1 - g->oy, d.x2 - d.x1 + 1, d.y2 - d.y1 + 1 });
    }
    taps_apply(g, kbd);

    uint32_t h = g->pad.held;
    uint8_t joy = g->t_joy;
    if (h & AOS_PAD_UP) joy |= C64J_UP;
    if (h & AOS_PAD_DOWN) joy |= C64J_DOWN;
    if (h & AOS_PAD_LEFT) joy |= C64J_LEFT;
    if (h & AOS_PAD_RIGHT) joy |= C64J_RIGHT;
    if (h & AOS_PAD_A) joy |= C64J_FIRE;
    uint8_t xk = g->t_x;
    if (h & AOS_PAD_B) xk |= 1;
    if (h & AOS_PAD_L) xk |= 2;
    if (h & AOS_PAD_R) xk |= 4;
    for (int i = 0; i < 3; i++) {
        if (!(xk & (1 << i))) continue;
        uint8_t k = g->cfg.btn[i];
        if (k == C64K_RESTORE) restore = true;
        else if (k < 64) kbd[k >> 3] |= (uint8_t)(1 << (k & 7));
    }
    cx_run_keys(kbd, ext, restore, caps);
    if (g->cfg.port == 1) cx_run_joy(joy, 0);
    else cx_run_joy(0, joy);
    lit_update(g, g->t_joy, g->t_x);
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

static void copy_box(cx_play_t *g, uint16_t *dst, const uint16_t *src, rect_t s, int rot)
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

/* What the PPA fills of 'box' pixels from 'src': its scale in 16ths,
 * rounded down, times the source (a pixel more for the rounding, which the
 * rim painted around it covers). */
static int ppa_len(int box, int src)
{
    int s16 = box * 16 / src;
    if (s16 < 1) return box;
    int n = (src * s16 + 15) / 16;
    return n > box ? box : n;
}

static void fill_box(cx_play_t *g, uint16_t *dst, rect_t s, int rot, uint16_t c)
{
    s.x += g->ox;
    s.y += g->oy;
    rect_t p = to_panel(s, rot);
    if (p.w <= 0 || p.h <= 0) return;
    if (p.x < 0 || p.y < 0 || p.x + p.w > AOS_PANEL_W || p.y + p.h > AOS_PANEL_H) return;
    for (int y = 0; y < p.h; y++) {
        uint16_t *o = dst + (size_t)(p.y + y) * AOS_PANEL_W + p.x;
        for (int x = 0; x < p.w; x++) o[x] = c;
    }
}

static fbrec_t *fb_rec(cx_play_t *g, uint16_t *fb)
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

static bool present_flip(cx_play_t *g, int fw, int fh)
{
    uint16_t *fb = aos_hal_display_back();
    fbrec_t *r = fb ? fb_rec(g, fb) : NULL;
    uint32_t age = 0;
    if (!r || !aos_hal_display_back_age(fb, &age, NULL)) return false;
    /* A rebuilt screen (the keyboard shown or hidden, the menu, a turn):
     * what LVGL draws reaches the buffer on screen a little after
     * lv_refr_now(), as the dirty rectangles' settling says, so for a while
     * every buffer is brought up to date whole, not once. Without it the
     * board kept the old cross and FIRE under the new keyboard in one of
     * its three buffers. */
    if (g->redo || (uint32_t)aos_hal_uptime_ms() - g->redo_ms < REDO_SETTLE_MS) {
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
    /* The PPA scales in steps of 1/16 (rounded down), so a box between two
     * steps came out up to 1/16 short: a strip inside the box that neither
     * the blit nor the copies below drew, which kept bits of earlier
     * screens in each buffer (lying down, along two edges). The picture is
     * asked at the size the PPA really makes, centred in the box, and the
     * margin around it, with a pixel's rim for the rounding, is painted
     * black (the well's colour) in every frame. */
    rect_t o = p;
    o.w = ppa_len(p.w, fw);
    o.h = ppa_len(p.h, fh);
    o.x = p.x + (p.w - o.w) / 2;
    o.y = p.y + (p.h - o.h) / 2;
    fill_box(g, fb, (rect_t){ p.x, p.y, p.w, o.y - p.y + 1 }, rot, 0);
    fill_box(g, fb, (rect_t){ p.x, o.y + o.h - 1, p.w, p.y + p.h - (o.y + o.h) + 1 }, rot, 0);
    fill_box(g, fb, (rect_t){ p.x, p.y, o.x - p.x + 1, p.h }, rot, 0);
    fill_box(g, fb, (rect_t){ o.x + o.w - 1, p.y, p.x + p.w - (o.x + o.w) + 1, p.h }, rot, 0);
    if (!aos_hal_display_blit_into_fit(fb, o.x + g->ox, o.y + g->oy, o.w, o.h, g->img, fw, fh, fw, false))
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
static void present_canvas(cx_play_t *g, int fw, int fh)
{
    int pw = g->pic.w, ph = g->pic.h;
    if (!g->cv || g->cv_w != pw || g->cv_h != ph) {
        if (g->cv) lv_obj_delete(g->cv);
        g->cv = NULL;
        free(g->cv_buf);
        g->cv_buf = cx_psram((size_t)pw * ph * 2);
        if (!g->cv_buf) return;
        g->cv_w = pw;
        g->cv_h = ph;
        g->cv = lv_canvas_create(g->scr);
        lv_canvas_set_buffer(g->cv, g->cv_buf, pw, ph, LV_COLOR_FORMAT_RGB565);
        lv_obj_set_pos(g->cv, g->pic.x, g->pic.y);
        lv_obj_remove_flag(g->cv, LV_OBJ_FLAG_CLICKABLE);
        if (g->msg) lv_obj_move_foreground(g->msg);
    }
    for (int y = 0; y < ph; y++) {
        const uint16_t *s = g->img + (size_t)(y * fh / ph) * fw;
        uint16_t *d = g->cv_buf + (size_t)y * pw;
        for (int x = 0; x < pw; x++) d[x] = s[x * fw / pw];
    }
    lv_obj_invalidate(g->cv);
}

static void present(cx_play_t *g)
{
    if (!g->img || !g->view || !g->frame) return;
    int fw, fh;
    if (g->frame_vdc) {
        cx_view_draw_vdc(g->view, g->frame, g->img);
        fw = C128_VDC_W;
        fh = C128_VDC_H * 2;
    } else {
        cx_view_draw(g->view, g->frame, g->fb_h, g->img, g->k);
        fw = g->cw * g->k;
        fh = g->ch * g->k;
    }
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

static void gestures_block(cx_play_t *g, bool on)
{
    if (g->blocked != on) {
        g->blocked = on;
        aos_ui_block_gestures(on);
    }
}

static void log_rates(cx_play_t *g, uint32_t now)
{
    if (!g->log_ms) {
        g->log_ms = now;
        return;
    }
    uint32_t dt = now - g->log_ms;
    if (dt < 5000) return;
    aos_hal_log(CX_TAG, "shown %.1f/s (factor %d, %dx%d) | %u flips, %u direct",
                (double)(g->shown * 1000.0f / dt), g->k, g->pic.w, g->pic.h, (unsigned)g->flips,
                (unsigned)g->directs);
    g->log_ms = now;
    g->shown = g->flips = g->directs = 0;
}

static void geometry(cx_app_t *a, cx_play_t *g)
{
    g->w = lv_obj_get_width(a->root);
    g->h = lv_obj_get_height(a->root);
    lv_area_t rc;
    lv_obj_get_coords(a->root, &rc);
    g->ox = rc.x1;
    g->oy = rc.y1;
}

static void play_frame(cx_app_t *a, cx_play_t *g)
{
    cx_run_state_t st = cx_run_state();
    if (st == CX_RUN_ERROR && !g->failed) {
        g->failed = true;
        char t[400];
        snprintf(t, sizeof t, "%s\n\n%s\n\n%s", g->md.title, cx_run_error(), _("Tocá para volver"));
        show_msg(g, t);
        gestures_block(g, false);
        hwkbd_grab(false);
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
        if (pressed) cx_play_close(a);
        return;
    }
    if (st != CX_RUN_RUNNING) return;
    if (!g->running) {
        g->running = true;
        show_msg(g, NULL);
        cx_recent_touch(&g->md);
        g->hz = aos_hal_display_refresh_request(60);
        hwkbd_grab(true);
    }

    g->over = aos_ui_overlay();
    const char *cur = aos_ui_current_app();
    if (!cur || strcmp(cur, a->self->desc.id) != 0) g->over |= AOS_UI_OVER_NOT_FRONT;
    bool menu = cx_menu_is_open(a);
    bool hold = (g->over & ~(uint32_t)AOS_UI_OVER_TOAST) != 0 || menu;
    if (hold != g->held) {
        g->held = hold;
        cx_run_pause(hold);
        if (hold) {
            touch_release(g);
            uint8_t none[8] = { 0 };
            cx_run_keys(none, NULL, false, g->caps);
            cx_run_joy(0, 0);
            lit_update(g, 0, 0);
        }
        gestures_block(g, !hold);
        hwkbd_grab(!hold);
        g->redo = true;
    }
    if (menu) {
        cx_menu_step(a);
        if (cx_menu_is_open(a) && g->redraw && g->have_frame && !(g->over & ~(uint32_t)AOS_UI_OVER_TOAST)) {
            g->redraw = false;
            present(g);
        }
        return;
    }
    if (hold) return;
    input_poll(a, g);
    if (!g->open || cx_menu_is_open(a)) return;
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (now - g->st_ms > 100) {
        g->st_ms = now;
        cx_run_status(&g->st);
        status_show(g, false);
        bool vdc = g->st.vdc, c128 = g->st.c128;
        if ((g->st.fb_h && g->st.fb_h != g->fb_h) || vdc != g->vdc || c128 != g->c128) {
            /* PAL and NTSC have different heights; 80 columns another shape */
            if (g->st.fb_h) g->fb_h = g->st.fb_h;
            g->vdc = vdc;
            g->c128 = c128;
            layout(a, g);
            screen_build(a, g);
        }
    }
    if (cx_run_frame(g->frame, &g->seq, &g->frame_vdc)) {
        g->have_frame = true;
        present(g);
        g->redraw = false;
    } else if (g->redraw && g->have_frame) {
        g->redraw = false;
        present(g);
    }
    log_rates(g, now);
}

/* ---------------------------------------------------------------------------
 * From the app
 * ------------------------------------------------------------------------ */

static void open_menu(cx_app_t *a)
{
    cx_play_t *g = a->G;
    if (!g || !g->running || cx_menu_is_open(a)) return;
    touch_release(g);
    cx_run_pause(true);
    g->held = true;
    gestures_block(g, false);
    hwkbd_grab(false);
    cx_menu_open(a);
    layout(a, g);
    screen_build(a, g);
    aos_pad_reset(&g->pad, lv_tick_get());
}

static void kbd_toggle(cx_app_t *a, cx_play_t *g)
{
    g->kbd_user = g->kbd_on ? 0 : 1;
    soft_release(g);
    g->rebuilt = true;
    layout(a, g);
    screen_build(a, g);
}

static void port_toggle(cx_play_t *g)
{
    g->cfg.port = g->cfg.port == 1 ? 2 : 1;
    port_label(g);
    if (g->b_port) pad_mark(g, g->r_port);
    cx_cfg_save(g->md.key, &g->cfg, g->own);
    char t[64];
    snprintf(t, sizeof t, _("Joystick en el puerto %d"), g->cfg.port);
    aos_ui_toast(t, 1200);
}

static void eighty_toggle(cx_app_t *a, cx_play_t *g)
{
    (void)a;
    g->cfg.eighty = !g->cfg.eighty;
    cx_run_eighty(g->cfg.eighty);
    cx_cfg_save(g->md.key, &g->cfg, g->own);
    aos_ui_toast(g->cfg.eighty ? _("80 columnas (el VDC)") : _("40 columnas (el VIC)"), 1200);
    soft_release(g);
    g->rebuilt = true;
}

void cx_play_kbd_toggle(cx_app_t *a)
{
    if (a->G && a->G->open) kbd_toggle(a, a->G);
}

bool cx_play_open(cx_app_t *a, const cx_media_t *md, bool resume)
{
    cx_play_t *g = a->G;
    if (!g) {
        g = lv_malloc_zeroed(sizeof *g);
        if (!g) return false;
        a->G = g;
    }
    uint16_t *keep_img = g->img;
    cx_view_t *keep_view = g->view;
    uint8_t *keep_frame = g->frame;
    memset(g, 0, sizeof *g);
    g->img = keep_img;
    g->view = keep_view ? keep_view : cx_view_new();
    g->frame = keep_frame ? keep_frame : cx_psram(CX_FRAME_BYTES);
    if (!g->view || !g->frame) return false;
    memset(g->frame, 0, CX_FRAME_BYTES);
    g->md = *md;
    g->own = cx_cfg_load(g->md.key, &g->cfg);
    if (g->md.kind == CX_M_BASIC128) g->cfg.c128 = 1;
    else if (g->md.kind == CX_M_BASIC) g->cfg.c128 = 0;
    g->c128 = g->cfg.c128;
    g->vdc = g->c128 && g->cfg.eighty;
    g->fb_h = g->cfg.ntsc ? C64_FB_H_NTSC : C64_FB_H;
    cx_view_config(g->view, &g->cfg);
    for (int i = 0; i < AOS_TOUCH_MAX; i++) g->fown[i] = OWN_NONE;
    g->kbd_user = -1;
    g->hw_kbd = hw_kbd_present();
    g->hw_ms = (uint32_t)aos_hal_uptime_ms();
    g->open = true;
    s_play = g;

    g->scr = box(a->root);
    lv_obj_set_size(g->scr, LV_PCT(100), LV_PCT(100));
    lv_obj_update_layout(a->root);
    geometry(a, g);
    layout(a, g);
    screen_build(a, g);
    char t[200];
    snprintf(t, sizeof t, "%s\n%s", g->md.title, _("Cargando..."));
    show_msg(g, t);

    if (!cx_run_start(&g->md, &g->cfg, resume)) {
        g->failed = true;
        snprintf(t, sizeof t, "%s\n\n%s\n\n%s", g->md.title, cx_run_error(), _("Tocá para volver"));
        show_msg(g, t);
        return true;
    }
    aos_pad_reset(&g->pad, lv_tick_get());
    aos_hal_log(CX_TAG, "opening %s (%s%s%s)", g->md.title, g->md.path, g->md.entry[0] ? ": " : "", g->md.entry);
    gestures_block(g, true);
    return true;
}

void cx_play_close(cx_app_t *a)
{
    cx_play_t *g = a->G;
    if (!g || !g->open) return;
    cx_menu_close(a);
    gestures_block(g, false);
    hwkbd_grab(false);
    cx_run_stop(true);
    if (g->hz) aos_hal_display_refresh_request(0);
    g->hz = 0;
    if (g->kbd) cx_kbd_free(g->kbd);
    g->kbd = NULL;
    if (g->scr) lv_obj_delete(g->scr);
    g->scr = NULL;
    g->cv = NULL;
    free(g->cv_buf);
    g->cv_buf = NULL;
    g->open = false;
    g->running = false;
    s_play = NULL;
    cx_lib_show(a);
}

bool cx_play_is_open(cx_app_t *a) { return a->G && a->G->open; }

void cx_play_resize(cx_app_t *a)
{
    cx_play_t *g = a->G;
    if (!g || !g->open) return;
    touch_release(g);
    geometry(a, g);
    layout(a, g);
    screen_build(a, g);
    if (!g->running && !g->failed) show_msg(g, _("Cargando..."));
    cx_menu_resize(a);
}

bool cx_play_back(cx_app_t *a)
{
    cx_play_t *g = a->G;
    if (!g || !g->open) return false;
    if (cx_menu_is_open(a)) {
        cx_menu_close(a);
        cx_play_resume(a);
        return true;
    }
    if (g->failed || !g->running) {
        cx_play_close(a);
        return true;
    }
    open_menu(a);
    return true;
}

void cx_play_destroy(cx_app_t *a)
{
    cx_play_t *g = a->G;
    if (!g) return;
    if (g->open) {
        gestures_block(g, false);
        hwkbd_grab(false);
        cx_run_stop(true);
        if (g->hz) aos_hal_display_refresh_request(0);
    }
    if (g->kbd) cx_kbd_free(g->kbd);
    s_play = NULL;
    free(g->cv_buf);
    free(g->img);
    free(g->frame);
    cx_view_free(g->view);
    lv_free(g);
    a->G = NULL;
}

void cx_play_tick(cx_app_t *a)
{
    cx_play_t *g = a->G;
    if (g && g->open) play_frame(a, g);
}

void cx_play_resume(cx_app_t *a)
{
    cx_play_t *g = a->G;
    if (!g || !g->open) return;
    touch_release(g);
    layout(a, g);
    screen_build(a, g);
    g->held = false;
    cx_run_pause(false);
    gestures_block(g, true);
    hwkbd_grab(true);
    aos_pad_reset(&g->pad, lv_tick_get());
}

void cx_play_apply(cx_app_t *a)
{
    cx_play_t *g = a->G;
    if (!g || !g->open) return;
    cx_view_config(g->view, &g->cfg);
    cx_run_config(&g->cfg);
    layout(a, g);
    screen_build(a, g);
    cx_menu_resize(a);
    g->redraw = true;
}

const cx_media_t *cx_play_media(cx_app_t *a)
{
    return a->G && a->G->open ? &a->G->md : NULL;
}

cx_cfg_t *cx_play_cfg(cx_app_t *a, bool **own)
{
    if (!a->G) return NULL;
    if (own) *own = &a->G->own;
    return &a->G->cfg;
}

void cx_play_sheet_area(cx_app_t *a, int *x, int *y, int *w, int *h)
{
    cx_play_t *g = a->G;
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
        *y = g->pic.y + g->pic.h + 10;
        *w = W;
        *h = H - *y;
    }
}
