/*
 * P4OS - ZX Spectrum: the game screen.
 *
 *   upright (720 wide)               lying down (1280 wide)
 *   +--------------------+           +----------------------------+---+
 *   | +----------------+ |           |                            | ≡ |
 *   | |    picture     | |           |  ✚      picture       ●    | ⌨ |
 *   | +----------------+ |           |                       ●    | ✚ |
 *   |  ≡   ⌨   ✚   ▶ 45% |           |                            | ▶ |
 *   | 1 2 3 4 5 6 7 8 9 0|           +----------------------------+---+
 *   | Q W E R T Y U I O P|
 *   | A S D F G H J K L ↵|           with the keyboard, it takes the
 *   | ⇧ Z X C V B N M ⇧ _|           bottom and the picture the top
 *   +--------------------+
 *
 * Under the picture (or around it, lying down) goes the Spectrum's
 * keyboard, or a stick and two fire buttons, or nothing; the toolbar's
 * keys swap them while playing. When the keyboard shows by itself is a
 * setting: always, never, or only while no real keyboard is plugged in
 * (aos_hal_usb_kbd_list: USB today, and a Bluetooth one the day the
 * system takes them through the same calls), which is watched as the game
 * goes, so plugging one in hides it and unplugging shows it again.
 *
 * Fingers (aos_touch_points_n, up to five): each owns what it landed on
 * until it lifts, so several keys go down together as on the real
 * keyboard. CAPS SHIFT and SYMBOL SHIFT tapped alone latch for the next
 * key.
 *
 * A gamepad (aos_pad.h): the d-pad and A are the joystick (Kempston,
 * Sinclair, cursor or QAOP, as the setting says), B, L and R are keys of
 * the program's own choosing, START the menu. A real keyboard is the
 * Spectrum's: letters and digits, Shift is CAPS SHIFT, Ctrl or Alt is
 * SYMBOL SHIFT, Backspace DELETE, the arrows and the right Ctrl/Alt are
 * the joystick, a few symbols go with SYMBOL SHIFT, Esc the menu.
 *
 * The picture goes up as the Emulador's and Arduboy's: zx_view draws it
 * at a whole factor, the PPA scales it into the panel's free buffer, what
 * LVGL drew around it is brought up to date there from the buffer on
 * screen, and the buffer is flipped to. In the simulator, a canvas.
 */
#include "zx.h"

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
#define HW_CHECK_MS     1000

enum { P_KBD, P_JOY, P_NONE };
enum { K_MENU, K_KBD, K_JOY, K_TAPE, K_DPAD, K_FIRE, K_FIRE2, K_N };
enum { OWN_NONE = -1, OWN_KEY0 = 100 };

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
} btn_t;

struct zx_play {
    zx_game_t   game;
    zx_cfg_t    cfg;
    bool        own;
    bool        open, running, failed;
    int         panel;              /* P_*                                    */
    bool        hw_kbd;             /* a real keyboard is connected           */
    uint32_t    hw_ms, tape_ms;

    lv_obj_t   *scr;
    lv_obj_t   *msg;
    lv_obj_t   *arm[4];
    lv_obj_t   *tape_lbl;
    btn_t       key[K_N];
    zx_osk_t   *osk;

    int         w, h, ox, oy;
    bool        land;
    rect_t      pic;
    int         k, iw, ih;          /* the factor, the picture drawn (iw x ih) */
    uint16_t   *img;
    zx_view_t  *view;
    uint8_t    *frame;
    uint32_t    seq;
    bool        have_frame, redraw;

    /* fingers */
    uint8_t     fid[AOS_TOUCH_MAX];
    int         fown[AOS_TOUCH_MAX];
    uint64_t    osk_held;
    bool        caps_latch, sym_latch, latch_used;
    bool        shift_tap[2];
    uint8_t     touch_joy;
    bool        touch_fire2;
    uint8_t     lit_joy;

    /* gamepads, keyboard */
    aos_pad_t   pad;
    bool        kmenu;

    bool        blocked, held;
    uint32_t    over;
    int         hz;
    int         tape_pm;
    bool        tape_on, tape_turbo, has_tape;

    /* presenting */
    fbrec_t     fbr[FB_N];
    bool        redo, pad_refr;
    uint32_t    pad_ms;
    uint16_t   *cv_buf;
    lv_obj_t   *cv;
    int         cv_w, cv_h;

    uint32_t    log_ms, shown, flips, directs;
};

/* ---------------------------------------------------------------------------
 * Layout
 * ------------------------------------------------------------------------ */

static void key_set(zx_play_t *g, int k, int x, int y, int w, int h)
{
    g->key[k].r = (rect_t){ x, y, w, h };
    g->key[k].used = true;
}

/* the picture in a box: a whole factor of the machine's pixels, or as big
 * as it fits; widths even, for the PPA */
static rect_t fit(const zx_cfg_t *c, int bx, int by, int bw, int bh, bool center_v)
{
    int ax, ay, aw, ah;
    zx_view_area(c->border, &ax, &ay, &aw, &ah);
    int pw, ph;
    if (c->scale == ZX_SCALE_INT) {
        int k = bw / aw < bh / ah ? bw / aw : bh / ah;
        if (k < 1) k = 1;
        pw = aw * k;
        ph = ah * k;
    } else {
        pw = bw;
        ph = bw * ah / aw;
        if (ph > bh) {
            ph = bh;
            pw = bh * aw / ah;
        }
        pw &= ~3;
        ph = pw * ah / aw;
    }
    return (rect_t){ bx + (bw - pw) / 2, center_v ? by + (bh - ph) / 2 : by, pw, ph };
}

static void layout(zx_app_t *a, zx_play_t *g)
{
    int W = g->w, H = g->h;
    g->land = W > H;
    for (int i = 0; i < K_N; i++) g->key[i].used = false;
    bool menu = zx_menu_is_open(a);
    int panel = menu ? P_NONE : g->panel;

    if (!g->land) {
        int top = 16;
        g->pic = fit(&g->cfg, 8, top, W - 16, menu ? H / 2 - 120 : 560, false);
        int ty = g->pic.y + g->pic.h + 16, tb = 84;
        int bw = (W - 16 * 5) / 4;
        if (!menu) {
            key_set(g, K_MENU, 16, ty, bw, tb);
            key_set(g, K_KBD, 16 * 2 + bw, ty, bw, tb);
            key_set(g, K_JOY, 16 * 3 + bw * 2, ty, bw, tb);
            key_set(g, K_TAPE, 16 * 4 + bw * 3, ty, bw, tb);
        }
        int py = ty + tb + 16, ph = H - 16 - py;
        if (panel == P_KBD) {
            int kh = ph > 600 ? 600 : ph;
            g->key[K_DPAD].r = (rect_t){ 8, py, W - 16, kh };               /* the keyboard's box */
        } else if (panel == P_JOY) {
            int D = 320 < ph ? 320 : ph;
            int cy = py + ph / 2;
            key_set(g, K_DPAD, 40, cy - D / 2, D, D);
            key_set(g, K_FIRE, W - 40 - 170, cy - 20, 170, 170);
            key_set(g, K_FIRE2, W - 40 - 170 - 40, cy - 150, 120, 120);
        }
    } else {
        int tw = 120;                                   /* the toolbar, on the right edge */
        int area = W - tw;
        if (!menu) {
            int bh = 96, gap = 14, y0 = (H - (4 * bh + 3 * gap)) / 2;
            key_set(g, K_MENU, W - tw + 8, y0, tw - 16, bh);
            key_set(g, K_KBD, W - tw + 8, y0 + (bh + gap), tw - 16, bh);
            key_set(g, K_JOY, W - tw + 8, y0 + (bh + gap) * 2, tw - 16, bh);
            key_set(g, K_TAPE, W - tw + 8, y0 + (bh + gap) * 3, tw - 16, bh);
        }
        if (menu) {
            g->pic = fit(&g->cfg, 16, 16, W / 2 - 32, H - 32, true);
        } else if (panel == P_KBD) {
            int kh = 300;
            g->key[K_DPAD].r = (rect_t){ 8, H - kh - 8, area - 16, kh };
            g->pic = fit(&g->cfg, 8, 8, area - 16, H - kh - 24, true);
        } else if (panel == P_JOY) {
            int band = 214;
            g->pic = fit(&g->cfg, band, 8, area - band * 2, H - 16, true);
            int D = 204;
            key_set(g, K_DPAD, (band - D) / 2, H / 2 - D / 2 + 40, D, D);
            int fx = area - band;
            key_set(g, K_FIRE, fx + 40, H / 2 + 20, 150, 150);
            key_set(g, K_FIRE2, fx + 10, H / 2 - 130, 110, 110);
        } else {
            g->pic = fit(&g->cfg, 8, 8, area - 16, H - 16, true);
        }
    }
    int ax, ay, aw, ah;
    zx_view_area(g->cfg.border, &ax, &ay, &aw, &ah);
    int k = zx_view_factor(&g->cfg, g->pic.w, g->pic.h);
    if (k != g->k || !g->img || g->iw != aw * k || g->ih != ah * k) {
        free(g->img);
        g->k = k;
        g->iw = aw * k;
        g->ih = ah * k;
        g->img = zx_psram((size_t)g->iw * g->ih * 2);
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

static void pad_mark(zx_play_t *g, rect_t r)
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

static void btn_paint(zx_play_t *g, int k, bool on)
{
    btn_t *b = &g->key[k];
    if (!b->o) return;
    uint32_t c = k == K_FIRE || k == K_FIRE2 ? ZX_C_RED : ZX_C_CARD2;
    if (k == K_KBD && g->panel == P_KBD) c = 0x1E5A78;
    if (k == K_JOY && g->panel == P_JOY) c = 0x1E5A78;
    if (k == K_TAPE && g->tape_on) c = 0x1E6A40;
    if (on) c = k == K_FIRE || k == K_FIRE2 ? 0xFF7070 : ZX_C_ACCENT;
    lv_obj_set_style_bg_color(b->o, lv_color_hex(c), 0);
}

static lv_obj_t *build_btn(zx_play_t *g, int k, const char *sym, const char *text, bool round)
{
    btn_t *b = &g->key[k];
    lv_obj_t *o = box(g->scr);
    lv_obj_set_pos(o, b->r.x, b->r.y);
    lv_obj_set_size(o, b->r.w, b->r.h);
    lv_obj_set_style_radius(o, round ? LV_RADIUS_CIRCLE : 22, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    if (round) {
        lv_obj_set_style_shadow_width(o, 14, 0);
        lv_obj_set_style_shadow_color(o, lv_color_hex(0x000000), 0);
        lv_obj_set_style_shadow_opa(o, 140, 0);
        lv_obj_set_style_shadow_offset_y(o, 5, 0);
    }
    b->o = o;
    lv_obj_t *col = box(o);
    lv_obj_set_size(col, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(col, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_center(col);
    if (sym) {
        lv_obj_t *s = lv_label_create(col);
        lv_label_set_text(s, sym);
        lv_obj_set_style_text_font(s, &aos_sym_28, 0);
        lv_obj_set_style_text_color(s, lv_color_hex(ZX_C_TEXT), 0);
    }
    b->lbl = NULL;
    if (text) {
        lv_obj_t *l = lv_label_create(col);
        lv_label_set_text(l, text);
        lv_obj_set_style_text_font(l, aos_font_caption, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(ZX_C_TEXT), 0);
        b->lbl = l;
    }
    btn_paint(g, k, false);
    return o;
}

static void build_dpad(zx_play_t *g)
{
    rect_t r = g->key[K_DPAD].r;
    int S = r.w, t = S * 33 / 100;
    lv_obj_t *base = box(g->scr);
    lv_obj_set_pos(base, r.x, r.y);
    lv_obj_set_size(base, S, S);
    g->key[K_DPAD].o = base;
    lv_obj_t *well = box(base);
    lv_obj_set_size(well, S, S);
    lv_obj_set_style_radius(well, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(well, lv_color_hex(0x16161C), 0);
    lv_obj_set_style_bg_opa(well, LV_OPA_COVER, 0);
    for (int i = 0; i < 2; i++) {
        lv_obj_t *bar = box(base);
        if (i == 0) lv_obj_set_size(bar, t, S - 20);
        else lv_obj_set_size(bar, S - 20, t);
        lv_obj_center(bar);
        lv_obj_set_style_radius(bar, 12, 0);
        lv_obj_set_style_bg_color(bar, lv_color_hex(0x2C2C34), 0);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    }
    int arm = (S - 20 - t) / 2;
    const struct { int x, y, w, h; } A[4] = {
        { (S - t) / 2, 10, t, arm }, { (S - t) / 2, S - 10 - arm, t, arm },
        { 10, (S - t) / 2, arm, t }, { S - 10 - arm, (S - t) / 2, arm, t },
    };
    static const char *const SYM[4] = { AOS_SYM_ARROW_UP_BOLD, AOS_SYM_ARROW_DOWN_BOLD, AOS_SYM_ARROW_LEFT_BOLD,
                                        AOS_SYM_ARROW_RIGHT_BOLD };
    for (int i = 0; i < 4; i++) {
        lv_obj_t *l = box(base);
        lv_obj_set_pos(l, A[i].x, A[i].y);
        lv_obj_set_size(l, A[i].w, A[i].h);
        lv_obj_set_style_radius(l, 12, 0);
        lv_obj_set_style_bg_color(l, lv_color_hex(ZX_C_ACCENT), 0);
        lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
        lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
        g->arm[i] = l;
        lv_obj_t *ar = lv_label_create(base);
        lv_label_set_text(ar, SYM[i]);
        lv_obj_set_style_text_font(ar, &aos_sym_28, 0);
        lv_obj_set_style_text_color(ar, lv_color_hex(0xC8C8D0), 0);
        lv_obj_update_layout(ar);
        int lw = lv_obj_get_width(ar), lh = lv_obj_get_height(ar);
        lv_obj_set_pos(ar, A[i].x + (A[i].w - lw) / 2, A[i].y + (A[i].h - lh) / 2);
    }
}

static void tape_label(zx_play_t *g)
{
    if (!g->tape_lbl) return;
    char t[32];
    if (!g->has_tape) snprintf(t, sizeof t, "%s", _("Sin cinta"));
    else if (g->tape_turbo) snprintf(t, sizeof t, ">> %d%%", g->tape_pm / 10);
    else snprintf(t, sizeof t, "%d%%", g->tape_pm / 10);
    lv_label_set_text(g->tape_lbl, t);
}

static void pad_build(zx_app_t *a, zx_play_t *g)
{
    lv_obj_t *s = g->scr;
    lv_obj_clean(s);
    for (int i = 0; i < K_N; i++) {
        g->key[i].o = NULL;
        g->key[i].lbl = NULL;
    }
    for (int i = 0; i < 4; i++) g->arm[i] = NULL;
    g->cv = NULL;
    g->tape_lbl = NULL;
    lv_obj_set_style_bg_color(s, lv_color_hex(0x121216), 0);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);

    /* the picture's well (black: under the picture LVGL draws nothing else) */
    lv_obj_t *well = box(s);
    lv_obj_set_pos(well, g->pic.x, g->pic.y);
    lv_obj_set_size(well, g->pic.w, g->pic.h);
    lv_obj_set_style_bg_color(well, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(well, LV_OPA_COVER, 0);

    bool menu = zx_menu_is_open(a);
    if (!menu) {
        build_btn(g, K_MENU, AOS_SYM_PAUSE, _("Menú"), false);
        build_btn(g, K_KBD, AOS_SYM_KEYBOARD, _("Teclado"), false);
        build_btn(g, K_JOY, AOS_SYM_GAMEPAD_VARIANT, _("Joystick"), false);
        build_btn(g, K_TAPE, g->tape_on ? AOS_SYM_STOP : AOS_SYM_PLAY, "", false);
        g->tape_lbl = g->key[K_TAPE].lbl;
        tape_label(g);
        if (g->panel == P_KBD) {
            rect_t r = g->key[K_DPAD].r;
            zx_osk_build(g->osk, s, r.x, r.y, r.w, r.h);
        } else if (g->panel == P_JOY) {
            build_dpad(g);
            build_btn(g, K_FIRE, NULL, _("FUEGO"), true);
            const char *kn = zx_key_name(g->cfg.key_b);
            build_btn(g, K_FIRE2, NULL, kn[0] ? kn : _("FUEGO"), true);
        }
    }
    if (menu || g->panel != P_KBD) zx_osk_forget(g->osk);

    g->msg = lv_label_create(s);
    lv_label_set_long_mode(g->msg, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(g->msg, g->pic.w - 40);
    lv_obj_set_style_text_align(g->msg, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(g->msg, lv_color_hex(ZX_C_TEXT), 0);
    lv_obj_set_style_text_font(g->msg, aos_font_body, 0);
    lv_obj_set_pos(g->msg, g->pic.x + 20, g->pic.y + g->pic.h / 2 - 50);
    lv_obj_add_flag(g->msg, LV_OBJ_FLAG_HIDDEN);

    g->lit_joy = 0;
    g->osk_held = 0;
    for (int i = 0; i < FB_N; i++) g->fbr[i] = (fbrec_t){ 0 };
    g->redo = true;
    g->redraw = true;
}

static void show_msg(zx_play_t *g, const char *text)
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
 * The panel under the picture
 * ------------------------------------------------------------------------ */

/* every finger lets go of what it held; one still on the glass stays
 * inert until it lifts (a toolbar key that rebuilt the screen under it
 * must not be pressed again by the same touch) */
static void touch_release(zx_play_t *g)
{
    for (int i = 0; i < AOS_TOUCH_MAX; i++) g->fown[i] = OWN_NONE;
    g->osk_held = 0;
    g->touch_joy = 0;
    g->touch_fire2 = false;
    g->shift_tap[0] = g->shift_tap[1] = false;
}

static int panel_default(const zx_play_t *g)
{
    bool kbd = g->cfg.osk == ZX_OSK_ALWAYS || (g->cfg.osk == ZX_OSK_NO_HW && !g->hw_kbd);
    if (kbd) return P_KBD;
    return g->cfg.touch_joy ? P_JOY : P_NONE;
}

static void panel_set(zx_app_t *a, zx_play_t *g, int panel)
{
    if (panel == g->panel) return;
    g->panel = panel;
    touch_release(g);
    layout(a, g);
    pad_build(a, g);
}

static bool hw_keyboard(void)
{
    char names[2][48];
    return aos_hal_usb_kbd_list(names, 2) > 0;
}

/* ---------------------------------------------------------------------------
 * Fingers, gamepads, keyboard
 * ------------------------------------------------------------------------ */

static bool in_rect(rect_t r, int x, int y, int grow)
{
    return x >= r.x - grow && x < r.x + r.w + grow && y >= r.y - grow && y < r.y + r.h + grow;
}

static int claim(zx_play_t *g, int x, int y)
{
    if (in_rect(g->pic, x, y, 0)) return OWN_NONE;
    for (int k = K_MENU; k <= K_TAPE; k++)
        if (g->key[k].used && in_rect(g->key[k].r, x, y, 6)) return k;
    if (g->panel == P_KBD) {
        int i = zx_osk_hit(g->osk, x, y);
        return i >= 0 ? OWN_KEY0 + i : OWN_NONE;
    }
    if (g->panel == P_JOY) {
        if (g->key[K_FIRE].used && in_rect(g->key[K_FIRE].r, x, y, 30)) return K_FIRE;
        if (g->key[K_FIRE2].used && in_rect(g->key[K_FIRE2].r, x, y, 20)) return K_FIRE2;
        if (g->key[K_DPAD].used && in_rect(g->key[K_DPAD].r, x, y, 60)) return K_DPAD;
    }
    return OWN_NONE;
}

static uint8_t dpad_dirs(zx_play_t *g, int x, int y)
{
    rect_t r = g->key[K_DPAD].r;
    int dx = x - (r.x + r.w / 2), dy = y - (r.y + r.h / 2);
    int dead = r.w * 10 / 100;
    if (dx * dx + dy * dy < dead * dead) return 0;
    int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    uint8_t b = 0;
    if (ax * 1000 > ay * 414) b |= dx < 0 ? ZX_J_LEFT : ZX_J_RIGHT;
    if (ay * 1000 > ax * 414) b |= dy < 0 ? ZX_J_UP : ZX_J_DOWN;
    return b;
}

static void open_menu(zx_app_t *a);

static void toolbar(zx_app_t *a, zx_play_t *g, int k)
{
    switch (k) {
    case K_MENU: open_menu(a); break;
    case K_KBD: panel_set(a, g, g->panel == P_KBD ? (g->cfg.touch_joy ? P_JOY : P_NONE) : P_KBD); break;
    case K_JOY: panel_set(a, g, g->panel == P_JOY ? P_NONE : P_JOY); break;
    case K_TAPE:
        if (g->has_tape) zx_run_tape_play(!g->tape_on);
        break;
    default: break;
    }
}

static bool touch_poll(zx_app_t *a, zx_play_t *g)
{
    aos_touch_point_t pts[AOS_TOUCH_MAX];
    aos_touch_points_n(pts, AOS_TOUCH_MAX);
    uint64_t held = 0;
    uint8_t joy = 0;
    bool fire2 = false;
    for (int i = 0; i < AOS_TOUCH_MAX; i++) {
        uint8_t id = pts[i].down ? pts[i].id : 0;
        int x = (int)pts[i].x - g->ox, y = (int)pts[i].y - g->oy;
        if (id != g->fid[i]) {
            int was = g->fown[i];
            /* a shift let go alone: it latches (or unlatches) */
            if (was >= OWN_KEY0) {
                uint8_t code = zx_osk_code(was - OWN_KEY0);
                int sh = code == ZXK_CAPS ? 0 : code == ZXK_SYM ? 1 : -1;
                if (sh >= 0 && g->shift_tap[sh]) {
                    if (sh == 0) g->caps_latch = !g->caps_latch;
                    else g->sym_latch = !g->sym_latch;
                    g->latch_used = false;
                }
                if (sh >= 0) g->shift_tap[sh] = false;
            }
            g->fid[i] = id;
            g->fown[i] = id ? claim(g, x, y) : OWN_NONE;
            if (id && g->fown[i] >= K_MENU && g->fown[i] <= K_TAPE) {
                int k = g->fown[i];
                g->fown[i] = OWN_NONE;
                toolbar(a, g, k);
                return !zx_menu_is_open(a);
            }
            if (id && g->fown[i] >= OWN_KEY0) {
                uint8_t code = zx_osk_code(g->fown[i] - OWN_KEY0);
                if (code == ZXK_CAPS) g->shift_tap[0] = true;
                else if (code == ZXK_SYM) g->shift_tap[1] = true;
                else {
                    g->shift_tap[0] = g->shift_tap[1] = false;     /* used as a shift, not tapped */
                    if (g->caps_latch || g->sym_latch) g->latch_used = true;
                }
            }
        }
        if (!id) continue;
        int o = g->fown[i];
        if (o >= OWN_KEY0) held |= 1ull << (o - OWN_KEY0);
        else if (o == K_DPAD) joy |= dpad_dirs(g, x, y);
        else if (o == K_FIRE) joy |= ZX_J_FIRE;
        else if (o == K_FIRE2) fire2 = true;
    }
    /* a latched shift goes with the next key, and is let go after it */
    uint64_t letters = held & ~((1ull << 30) | (1ull << 38));
    if (g->latch_used && !letters) {
        g->caps_latch = g->sym_latch = false;
        g->latch_used = false;
    }
    g->osk_held = held;
    g->touch_joy = joy;
    g->touch_fire2 = fire2;
    return true;
}

static void press(uint8_t rows[8], uint8_t k)
{
    if (k != ZXK_NONE) rows[k >> 3] &= (uint8_t)~(1u << (k & 7));
}

/* a real keyboard: HID usages to the Spectrum's keys */
static void kbd_read(zx_play_t *g, uint8_t rows[8], uint8_t *joy, bool *menu)
{
    uint8_t keys[16], mods = 0;
    int n = aos_hal_usb_kbd_held(keys, (int)sizeof keys, &mods);
    bool shift = (mods & 0x22) != 0;
    bool sym = (mods & 0x55) != 0;                  /* Ctrl or Alt, either side */
    static const uint8_t DIG[10] = { ZXK_1, ZXK_2, ZXK_3, ZXK_4, ZXK_5, ZXK_6, ZXK_7, ZXK_8, ZXK_9, ZXK_0 };
    static const uint8_t LET[26] = { ZXK_A, ZXK_B, ZXK_C, ZXK_D, ZXK_E, ZXK_F, ZXK_G, ZXK_H, ZXK_I, ZXK_J,
                                     ZXK_K, ZXK_L, ZXK_M, ZXK_N, ZXK_O, ZXK_P, ZXK_Q, ZXK_R, ZXK_S, ZXK_T,
                                     ZXK_U, ZXK_V, ZXK_W, ZXK_X, ZXK_Y, ZXK_Z };
    bool any = false;
    for (int i = 0; i < n; i++) {
        uint8_t u = keys[i];
        uint8_t k = ZXK_NONE, extra = ZXK_NONE;
        if (u >= 0x04 && u <= 0x1D) k = LET[u - 0x04];
        else if (u >= 0x1E && u <= 0x27) k = DIG[u - 0x1E];
        else if (u == 0x28 || u == 0x58) k = ZXK_ENTER;
        else if (u == 0x2C) k = ZXK_SPACE;
        else if (u == 0x2A) { k = ZXK_0; extra = ZXK_CAPS; }          /* Backspace: DELETE */
        else if (u == 0x29) *menu = true;                               /* Esc */
        else if (u == 0x52) *joy |= ZX_J_UP;
        else if (u == 0x51) *joy |= ZX_J_DOWN;
        else if (u == 0x50) *joy |= ZX_J_LEFT;
        else if (u == 0x4F) *joy |= ZX_J_RIGHT;
        else if (u == 0x36) { k = ZXK_N; extra = ZXK_SYM; }             /* ,  */
        else if (u == 0x37) { k = ZXK_M; extra = ZXK_SYM; }             /* .  */
        else if (u == 0x2D) { k = ZXK_J; extra = ZXK_SYM; }             /* -  */
        else if (u == 0x2E) { k = ZXK_L; extra = ZXK_SYM; }             /* =  */
        else if (u == 0x38) { k = ZXK_V; extra = ZXK_SYM; }             /* /  */
        else if (u == 0x33) { k = ZXK_O; extra = ZXK_SYM; }             /* ;  */
        else if (u == 0x34) { k = ZXK_P; extra = ZXK_SYM; }             /* '  as " */
        if (k == ZXK_NONE) continue;
        any = true;
        press(rows, k);
        press(rows, extra);
    }
    if (mods & 0x50) *joy |= ZX_J_FIRE;                 /* the right Ctrl and Alt also fire */
    if (any || shift || sym) {
        if (shift) press(rows, ZXK_CAPS);
        if (sym && any) press(rows, ZXK_SYM);
    }
    (void)g;
}

static void lit_update(zx_play_t *g, uint8_t joy)
{
    int x, y, w, h;
    if (g->panel == P_KBD && zx_osk_light(g->osk, g->osk_held, g->caps_latch, g->sym_latch, &x, &y, &w, &h))
        pad_mark(g, (rect_t){ x, y, w, h });
    if (g->panel != P_JOY) return;
    uint8_t ch = (uint8_t)(joy ^ g->lit_joy);
    if (!ch) return;
    g->lit_joy = joy;
    static const uint8_t DIRS[4] = { ZX_J_UP, ZX_J_DOWN, ZX_J_LEFT, ZX_J_RIGHT };
    if (ch & 0x0F) {
        for (int i = 0; i < 4; i++) {
            if (!g->arm[i]) continue;
            if (joy & DIRS[i]) lv_obj_remove_flag(g->arm[i], LV_OBJ_FLAG_HIDDEN);
            else lv_obj_add_flag(g->arm[i], LV_OBJ_FLAG_HIDDEN);
        }
        pad_mark(g, g->key[K_DPAD].r);
    }
    if (ch & ZX_J_FIRE) {
        btn_paint(g, K_FIRE, joy & ZX_J_FIRE);
        pad_mark(g, g->key[K_FIRE].r);
    }
}

static void input_poll(zx_app_t *a, zx_play_t *g)
{
    if (!touch_poll(a, g)) return;
    uint32_t now = lv_tick_get();
    aos_pad_update(&g->pad, now);
    if (aos_pad_pressed(&g->pad, AOS_PAD_START)) {
        open_menu(a);
        return;
    }
    uint8_t rows[8] = { 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F };
    for (int i = 0; i < ZX_OSK_KEYS; i++)
        if (g->osk_held & (1ull << i)) press(rows, zx_osk_code(i));
    if (g->caps_latch) press(rows, ZXK_CAPS);
    if (g->sym_latch) press(rows, ZXK_SYM);
    uint8_t joy = g->touch_joy;
    if (g->touch_fire2) {
        if (g->cfg.key_b == ZXK_NONE) joy |= ZX_J_FIRE;
        else press(rows, g->cfg.key_b);
    }
    uint32_t h = g->pad.held;
    if (h & AOS_PAD_UP) joy |= ZX_J_UP;
    if (h & AOS_PAD_DOWN) joy |= ZX_J_DOWN;
    if (h & AOS_PAD_LEFT) joy |= ZX_J_LEFT;
    if (h & AOS_PAD_RIGHT) joy |= ZX_J_RIGHT;
    if (h & AOS_PAD_A) joy |= ZX_J_FIRE;
    const struct { uint32_t role; uint8_t key; } MAP[3] = {
        { AOS_PAD_B, g->cfg.key_b }, { AOS_PAD_L, g->cfg.key_l }, { AOS_PAD_R, g->cfg.key_r },
    };
    for (int i = 0; i < 3; i++) {
        if (!(h & MAP[i].role)) continue;
        if (MAP[i].key == ZXK_NONE) joy |= ZX_J_FIRE;
        else press(rows, MAP[i].key);
    }
    bool km = false;
    kbd_read(g, rows, &joy, &km);
    if (km && !g->kmenu) {
        g->kmenu = true;
        open_menu(a);
        return;
    }
    g->kmenu = km;
    zx_run_input(rows, joy);
    lit_update(g, (uint8_t)(g->touch_joy | (h & AOS_PAD_DIRS ? joy & 0x0F : 0) | (joy & ZX_J_FIRE)));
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

static void copy_box(zx_play_t *g, uint16_t *dst, const uint16_t *src, rect_t s, int rot)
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

static fbrec_t *fb_rec(zx_play_t *g, uint16_t *fb)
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

static bool present_flip(zx_play_t *g)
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
    if (!aos_hal_display_blit_into_fit(fb, p.x + g->ox, p.y + g->oy, p.w, p.h, g->img, g->iw, g->ih, g->iw, false))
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

/* the simulator: a canvas the size of the picture, scaled on the CPU */
static void present_canvas(zx_play_t *g)
{
    int pw = g->pic.w, ph = g->pic.h;
    if (!g->cv || g->cv_w != pw || g->cv_h != ph) {
        if (g->cv) lv_obj_delete(g->cv);
        g->cv = NULL;
        free(g->cv_buf);
        g->cv_buf = zx_psram((size_t)pw * ph * 2);
        if (!g->cv_buf) return;
        g->cv_w = pw;
        g->cv_h = ph;
        g->cv = lv_canvas_create(g->scr);
        lv_canvas_set_buffer(g->cv, g->cv_buf, pw, ph, LV_COLOR_FORMAT_RGB565);
        lv_obj_set_pos(g->cv, g->pic.x, g->pic.y);
        lv_obj_remove_flag(g->cv, LV_OBJ_FLAG_CLICKABLE);
        if (g->msg) lv_obj_move_foreground(g->msg);
    }
    int fw = g->iw, fh = g->ih;
    for (int y = 0; y < ph; y++) {
        const uint16_t *s = g->img + (size_t)(y * fh / ph) * fw;
        uint16_t *d = g->cv_buf + (size_t)y * pw;
        for (int x = 0; x < pw; x++) d[x] = s[x * fw / pw];
    }
    lv_obj_invalidate(g->cv);
}

static void present(zx_play_t *g)
{
    if (!g->img || !g->view || !g->frame) return;
    zx_view_draw(g->view, g->frame, g->img, g->k);
    bool ok = !(g->over & AOS_UI_OVER_TOAST) && present_flip(g);
    if (!ok) {
        ok = aos_hal_display_blit_fit(g->pic.x + g->ox, g->pic.y + g->oy, g->pic.w, g->pic.h, g->img, g->iw, g->ih,
                                      g->iw, false);
        if (ok) {
            g->directs++;
            g->redo = true;
        } else {
            present_canvas(g);
        }
    }
    g->shown++;
}

/* ---------------------------------------------------------------------------
 * The frame timer
 * ------------------------------------------------------------------------ */

static void gestures_block(zx_play_t *g, bool on)
{
    if (g->blocked != on) {
        g->blocked = on;
        aos_ui_block_gestures(on);
    }
}

static void log_rates(zx_play_t *g, uint32_t now)
{
    if (!g->log_ms) {
        g->log_ms = now;
        return;
    }
    uint32_t dt = now - g->log_ms;
    if (dt < 5000) return;
    aos_hal_log(ZX_TAG, "shown %.1f/s (factor %d, %dx%d) | %u flips, %u direct",
                (double)(g->shown * 1000.0f / dt), g->k, g->pic.w, g->pic.h, (unsigned)g->flips,
                (unsigned)g->directs);
    g->log_ms = now;
    g->shown = g->flips = g->directs = 0;
}

static void geometry(zx_app_t *a, zx_play_t *g)
{
    g->w = lv_obj_get_width(a->root);
    g->h = lv_obj_get_height(a->root);
    lv_area_t rc;
    lv_obj_get_coords(a->root, &rc);
    g->ox = rc.x1;
    g->oy = rc.y1;
}

/* the tape's state on its key */
static void tape_poll(zx_play_t *g)
{
    bool on = false, turbo = false;
    int pm = 0;
    bool has = zx_run_tape(&on, &pm, &turbo);
    if (has == g->has_tape && on == g->tape_on && turbo == g->tape_turbo && pm / 10 == g->tape_pm / 10) return;
    bool icon = on != g->tape_on;
    g->has_tape = has;
    g->tape_on = on;
    g->tape_turbo = turbo;
    g->tape_pm = pm;
    if (!g->key[K_TAPE].o) return;
    tape_label(g);
    btn_paint(g, K_TAPE, false);
    if (icon) {
        lv_obj_t *col = lv_obj_get_child(g->key[K_TAPE].o, 0);
        lv_obj_t *s = col ? lv_obj_get_child(col, 0) : NULL;
        if (s) lv_label_set_text(s, on ? AOS_SYM_STOP : AOS_SYM_PLAY);
    }
    pad_mark(g, g->key[K_TAPE].r);
}

static void play_frame(zx_app_t *a, zx_play_t *g)
{
    zx_run_state_t st = zx_run_state();
    if (st == ZX_RUN_ERROR && !g->failed) {
        g->failed = true;
        char t[300];
        snprintf(t, sizeof t, "%s\n\n%s\n\n%s", g->game.title, zx_run_error(), _("Tocá para volver"));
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
        if (pressed) zx_play_close(a);
        return;
    }
    if (st != ZX_RUN_RUNNING) return;
    if (!g->running) {
        g->running = true;
        show_msg(g, NULL);
        zx_recent_touch(&g->game);
        g->hz = aos_hal_display_refresh_request(60);
    }

    g->over = aos_ui_overlay();
    const char *cur = aos_ui_current_app();
    if (!cur || strcmp(cur, a->self->desc.id) != 0) g->over |= AOS_UI_OVER_NOT_FRONT;
    bool menu = zx_menu_is_open(a);
    bool hold = (g->over & ~(uint32_t)AOS_UI_OVER_TOAST) != 0 || menu;
    if (hold != g->held) {
        g->held = hold;
        zx_run_pause(hold);
        if (hold) {
            uint8_t up[8] = { 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F };
            touch_release(g);
            zx_run_input(up, 0);
            lit_update(g, 0);
        }
        gestures_block(g, !hold);
        g->redo = true;
    }
    if (menu) {
        zx_menu_step(a);
        if (zx_menu_is_open(a) && g->redraw && g->have_frame && !(g->over & ~(uint32_t)AOS_UI_OVER_TOAST)) {
            g->redraw = false;
            present(g);
        }
        return;
    }
    if (hold) return;

    /* a real keyboard came or went: the keyboard on the screen follows */
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (now - g->hw_ms >= HW_CHECK_MS) {
        g->hw_ms = now;
        bool hw = hw_keyboard();
        if (hw != g->hw_kbd) {
            g->hw_kbd = hw;
            if (g->cfg.osk == ZX_OSK_NO_HW) panel_set(a, g, panel_default(g));
        }
    }
    if (now - g->tape_ms >= 250) {
        g->tape_ms = now;
        tape_poll(g);
    }

    input_poll(a, g);
    if (zx_menu_is_open(a)) return;
    if (zx_run_frame(g->frame, &g->seq)) {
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

static void open_menu(zx_app_t *a)
{
    zx_play_t *g = a->G;
    if (!g || !g->running || zx_menu_is_open(a)) return;
    touch_release(g);
    zx_run_pause(true);
    g->held = true;
    gestures_block(g, false);
    zx_menu_open(a);
    layout(a, g);
    pad_build(a, g);
    aos_pad_reset(&g->pad, lv_tick_get());
}

bool zx_play_open(zx_app_t *a, const zx_game_t *gm)
{
    zx_play_t *g = a->G;
    if (!g) {
        g = lv_malloc_zeroed(sizeof *g);
        if (!g) return false;
        a->G = g;
    }
    uint16_t *keep_img = g->img;
    zx_view_t *keep_view = g->view;
    zx_osk_t *keep_osk = g->osk;
    uint8_t *keep_frame = g->frame;
    memset(g, 0, sizeof *g);
    g->img = keep_img;
    g->view = keep_view ? keep_view : zx_view_new();
    g->osk = keep_osk ? keep_osk : zx_osk_new();
    g->frame = keep_frame ? keep_frame : zx_psram(ZX_FB_W * ZX_FB_H);
    if (!g->view || !g->osk || !g->frame) return false;
    g->game = *gm;
    g->own = zx_cfg_load(g->game.key, &g->cfg);
    zx_view_config(g->view, &g->cfg);
    for (int i = 0; i < AOS_TOUCH_MAX; i++) g->fown[i] = OWN_NONE;
    g->open = true;
    g->hw_kbd = hw_keyboard();
    g->hw_ms = (uint32_t)aos_hal_uptime_ms();
    g->panel = panel_default(g);

    g->scr = box(a->root);
    lv_obj_set_size(g->scr, LV_PCT(100), LV_PCT(100));
    lv_obj_update_layout(a->root);
    geometry(a, g);
    layout(a, g);
    pad_build(a, g);
    char t[200];
    snprintf(t, sizeof t, "%s\n%s", g->game.title, _("Cargando..."));
    show_msg(g, t);

    if (!zx_run_start(&g->game, &g->cfg, true)) {
        g->failed = true;
        snprintf(t, sizeof t, "%s\n\n%s\n\n%s", g->game.title, zx_run_error(), _("Tocá para volver"));
        show_msg(g, t);
        return true;
    }
    aos_pad_reset(&g->pad, lv_tick_get());
    aos_hal_log(ZX_TAG, "opening %s (%s%s%s)", g->game.title, g->game.path, g->game.inner[0] ? " : " : "",
                g->game.inner);
    gestures_block(g, true);
    return true;
}

void zx_play_close(zx_app_t *a)
{
    zx_play_t *g = a->G;
    if (!g || !g->open) return;
    zx_menu_close(a);
    gestures_block(g, false);
    zx_run_stop(true);
    if (g->hz) aos_hal_display_refresh_request(0);
    g->hz = 0;
    if (g->scr) lv_obj_delete(g->scr);
    g->scr = NULL;
    g->cv = NULL;
    free(g->cv_buf);
    g->cv_buf = NULL;
    g->open = false;
    g->running = false;
    zx_lib_show(a);
}

bool zx_play_is_open(zx_app_t *a)
{
    return a->G && a->G->open;
}

void zx_play_resize(zx_app_t *a)
{
    zx_play_t *g = a->G;
    if (!g || !g->open) return;
    touch_release(g);
    geometry(a, g);
    layout(a, g);
    pad_build(a, g);
    if (!g->running && !g->failed) show_msg(g, _("Cargando..."));
    zx_menu_resize(a);
}

bool zx_play_back(zx_app_t *a)
{
    zx_play_t *g = a->G;
    if (!g || !g->open) return false;
    if (zx_menu_is_open(a)) {
        zx_menu_close(a);
        zx_play_resume(a);
        return true;
    }
    if (g->failed || !g->running) {
        zx_play_close(a);
        return true;
    }
    open_menu(a);
    return true;
}

void zx_play_destroy(zx_app_t *a)
{
    zx_play_t *g = a->G;
    if (!g) return;
    if (g->open) {
        gestures_block(g, false);
        zx_run_stop(true);
        if (g->hz) aos_hal_display_refresh_request(0);
    }
    free(g->cv_buf);
    free(g->img);
    free(g->frame);
    zx_view_free(g->view);
    zx_osk_free(g->osk);
    lv_free(g);
    a->G = NULL;
}

void zx_play_tick(zx_app_t *a)
{
    zx_play_t *g = a->G;
    if (g && g->open) play_frame(a, g);
}

void zx_play_resume(zx_app_t *a)
{
    zx_play_t *g = a->G;
    if (!g || !g->open) return;
    touch_release(g);
    layout(a, g);
    pad_build(a, g);
    g->held = false;
    zx_run_pause(false);
    gestures_block(g, true);
    aos_pad_reset(&g->pad, lv_tick_get());
}

void zx_play_apply(zx_app_t *a)
{
    zx_play_t *g = a->G;
    if (!g || !g->open) return;
    zx_view_config(g->view, &g->cfg);
    zx_run_config(&g->cfg);
    layout(a, g);
    pad_build(a, g);
    zx_menu_resize(a);
    g->redraw = true;
}

const zx_game_t *zx_play_game(zx_app_t *a)
{
    return a->G && a->G->open ? &a->G->game : NULL;
}

zx_cfg_t *zx_play_cfg(zx_app_t *a, bool **own)
{
    if (!a->G) return NULL;
    if (own) *own = &a->G->own;
    return &a->G->cfg;
}

/* Reset: the same machine from its start; with new_model, the program
 * loaded again from nothing on the model the settings now say. */
void zx_play_reset(zx_app_t *a, bool new_model)
{
    zx_play_t *g = a->G;
    if (!g || !g->open) return;
    if (!new_model) {
        zx_run_reset();
        return;
    }
    zx_run_stop(false);
    char p[ZX_PATH_MAX];
    zx_save_path(&g->game, "st", p, sizeof p);
    remove(p);
    g->running = false;
    g->have_frame = false;
    g->seq = 0;
    show_msg(g, _("Cargando..."));
    if (!zx_run_start(&g->game, &g->cfg, false)) {
        g->failed = true;
        show_msg(g, zx_run_error());
    }
}

void zx_play_sheet_area(zx_app_t *a, int *x, int *y, int *w, int *h)
{
    zx_play_t *g = a->G;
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
        *y = g->pic.y + g->pic.h + 14;
        *w = W;
        *h = H - *y;
    }
}
