/*
 * P4OS - PC 386: the screen.
 *
 *   upright (720 wide)               lying down (1280 wide)
 *   +--------------------+           +----------------------------+---+
 *   | +----------------+ |           |                            | ≡ |
 *   | |  the PC, 4:3   | |           |        the PC, 4:3         | ⌨ |
 *   | +----------------+ |           |                            | ◉ |
 *   |  ≡   ⌨   ◉   ▣    |           |                            | ▣ |
 *   | Esc F1 ...  Ins Del|           +----------------------------+---+
 *   | ` 1 2 3 ...     ←  |
 *   | Tab Q W E ...   \  |           with the keyboard, it takes the
 *   | Caps A S D ... Ent |           bottom and the picture the top
 *   | Shift Z X ...  Shf |
 *   | Ctl Alt ___ ←↑↓→.. |
 *   +--------------------+
 *
 * Under the picture goes the PC's keyboard, or a touchpad with its two
 * buttons, or nothing; the toolbar's keys swap them. When the keyboard
 * shows by itself is a setting: always, never, or only while no real
 * keyboard is connected (aos_hal_usb_kbd_list), watched as the PC runs.
 *
 * The mouse: a finger on the picture (or the touchpad) moves the PC's
 * mouse as a laptop's touchpad does; a tap is a click, a tap with two
 * fingers the right button, a finger held still a moment holds the left
 * one down to drag. The touchpad's buttons can be held while another
 * finger moves. A USB or Bluetooth mouse (aos_ui_hwmouse_handler) is the
 * PC's mouse as it is, its wheel too. The PC sees a PS/2 mouse.
 *
 * A real keyboard is the PC's, key by key (p3_hid_to_sc), with the
 * typematic repeat a PC keyboard does itself; the Menu key opens the
 * menu. A gamepad (aos_pad.h): the d-pad and A, B, L, R are keys of the
 * user's choosing, or the stick moves the mouse and A and B are its
 * buttons; START is the menu.
 *
 * The picture: thirty times a second at most, the VGA's memory is drawn
 * (port/p3c_vga.c) into a buffer of the mode's own size, only what changed;
 * if something did, the PPA scales it into the panel's free buffer, what
 * LVGL drew around it is brought up to date there from the buffer on
 * screen, and the buffer is flipped to. In the simulator, a canvas.
 */
#include "p3.h"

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
#define TAP_MS          260
#define TAP_MOVE        14
#define HOLD_MS         450
#define CLICK_MS        90
#define REPEAT_DELAY    500
#define REPEAT_MS       40
#define PIC_MS          33

enum { P_KBD, P_TOUCH, P_NONE };
enum { K_MENU, K_KBD, K_TOUCH, K_DISK, K_LBTN, K_RBTN, K_TRACK, K_N };
enum { OWN_NONE = -1, OWN_PIC = 50, OWN_KBD = 51 };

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

struct p3_play {
    bool        open, running, failed, off;
    int         panel;
    bool        hw_kbd;
    uint32_t    hw_ms, st_ms;

    lv_obj_t   *scr;
    lv_obj_t   *msg;
    btn_t       key[K_N];
    p3_kbd_t   *kbd;

    int         w, h, ox, oy;
    bool        land;
    rect_t      box;                    /* where the picture goes */
    rect_t      pic;                    /* and what it takes of it, see pic_fit() */
    int         dw, dh;                 /* asked of the scaler for that: rounded up */
    uint16_t   *img;                    /* the picture, iw x ih               */
    int         iw, ih;
    size_t      img_n;                  /* pixels img holds                   */
    uint32_t    pic_ms;
    bool        have_frame, redraw, whole;

    /* fingers */
    uint8_t     fid[AOS_TOUCH_MAX];
    int         fown[AOS_TOUCH_MAX];
    int         fx[AOS_TOUCH_MAX], fy[AOS_TOUCH_MAX];
    int         sx[AOS_TOUCH_MAX], sy[AOS_TOUCH_MAX];
    uint32_t    fdown[AOS_TOUCH_MAX];
    bool        fmoved[AOS_TOUCH_MAX];
    bool        fdrag[AOS_TOUCH_MAX];
    int         ntrack;                 /* fingers on the picture/touchpad now */
    bool        two_tap;                /* a second finger came: a right click when they lift */
    int32_t     acc_x, acc_y;           /* fractions of a mickey, /256 */
    uint8_t     tbtn;                   /* the buttons the touch holds */
    uint32_t    click_until;
    uint8_t     click_btn;

    /* the real mouse, keyboard, gamepad */
    int32_t     hm_dx, hm_dy;
    uint8_t     hm_btn, pad_btn;
    uint32_t    pad_mv;
    uint8_t     hid_held[16];
    int         hid_n;
    uint16_t    rep_sc;
    uint32_t    rep_at;
    aos_pad_t   pad;
    uint32_t    pad_prev;
    uint8_t     mouse_sent;

    bool        blocked, held;
    uint32_t    over;
    int         hz;
    bool        disk_busy;

    /* presenting */
    fbrec_t     fbr[FB_N];
    bool        redo, pad_refr;
    uint32_t    pad_ms;
    uint16_t   *cv_buf;
    lv_obj_t   *cv;
    int         cv_w, cv_h;

    uint32_t    over_prev;
    uint32_t    log_ms, shown, flips, directs;
    uint32_t    looks, draw_us, show_us;    /* and what they cost */
};

static p3_app_t *s_app;                         /* for the mouse's and keyboard's handlers */

/* ---------------------------------------------------------------------------
 * Layout
 * ------------------------------------------------------------------------ */

static void key_set(p3_play_t *g, int k, int x, int y, int w, int h)
{
    g->key[k].r = (rect_t){ x, y, w, h };
    g->key[k].used = true;
}

/* the 4:3 picture in a box, centred */
static rect_t fit(const p3_cfg_t *c, int bx, int by, int bw, int bh, bool center_v)
{
    int pw = bw, ph = bw * 3 / 4;
    if (ph > bh) {
        ph = bh;
        pw = bh * 4 / 3;
    }
    if (c->fill) {
        pw = bw;
        ph = bh;
    }
    pw &= ~3;
    ph &= ~1;
    return (rect_t){ bx + (bw - pw) / 2, center_v ? by + (bh - ph) / 2 : by, pw, ph };
}

/* The board's scaler goes in steps of 1/16, so a picture seldom fills the box:
 * what it will take, centred. The rest of the box is LVGL's background, drawn
 * again when this changes, or the last mode's edges would stay there. 720
 * wide (upright) and 960x720 (on its side) are exact for 640x480. */
static void pic_fit(p3_play_t *g)
{
    rect_t r = g->box;
    g->dw = r.w;
    g->dh = r.h;
    if (g->iw > 0 && g->ih > 0) {
        int sx = r.w * 16 / g->iw, sy = r.h * 16 / g->ih;
        if (sx > 0 && sy > 0) {
            r.w = g->iw * sx / 16;
            r.h = g->ih * sy / 16;
            g->dw = (g->iw * sx + 15) / 16;     /* it rounds down from this to the same step */
            g->dh = (g->ih * sy + 15) / 16;
        }
        r.x += (g->box.w - r.w) / 2;
        r.y += (g->box.h - r.h) / 2;
    }
    if (!memcmp(&r, &g->pic, sizeof r)) return;
    g->pic = r;
    g->redo = g->redraw = g->pad_refr = true;
    if (g->scr) lv_obj_invalidate(g->scr);
}

static void layout(p3_app_t *a, p3_play_t *g)
{
    int W = g->w, H = g->h;
    g->land = W > H;
    for (int i = 0; i < K_N; i++) g->key[i].used = false;
    bool menu = p3_menu_is_open(a);
    int panel = menu ? P_NONE : g->panel;
    const p3_cfg_t *c = &a->cfg;

    if (!g->land) {
        g->box = fit(c, 0, 8, W, menu ? H / 2 - 100 : 560, false);
        int ty = g->box.y + g->box.h + 14, tb = 84;
        int bw = (W - 16 * 5) / 4;
        if (!menu) {
            key_set(g, K_MENU, 16, ty, bw, tb);
            key_set(g, K_KBD, 16 * 2 + bw, ty, bw, tb);
            key_set(g, K_TOUCH, 16 * 3 + bw * 2, ty, bw, tb);
            key_set(g, K_DISK, 16 * 4 + bw * 3, ty, bw, tb);
        }
        int py = ty + tb + 14, ph = H - 10 - py;
        if (panel == P_KBD) {
            g->key[K_TRACK].r = (rect_t){ 6, py, W - 12, ph };           /* the keyboard's box */
        } else if (panel == P_TOUCH) {
            int bh = 120;
            key_set(g, K_TRACK, 16, py, W - 32, ph - bh - 14);
            key_set(g, K_LBTN, 16, py + ph - bh, (W - 48) / 2, bh);
            key_set(g, K_RBTN, 32 + (W - 48) / 2, py + ph - bh, (W - 48) / 2, bh);
        }
    } else {
        int tw = 120;
        int area = W - tw;
        if (!menu) {
            int bh = 96, gap = 14, y0 = (H - (4 * bh + 3 * gap)) / 2;
            key_set(g, K_MENU, W - tw + 8, y0, tw - 16, bh);
            key_set(g, K_KBD, W - tw + 8, y0 + (bh + gap), tw - 16, bh);
            key_set(g, K_TOUCH, W - tw + 8, y0 + (bh + gap) * 2, tw - 16, bh);
            key_set(g, K_DISK, W - tw + 8, y0 + (bh + gap) * 3, tw - 16, bh);
        }
        if (menu) {
            g->box = fit(c, 16, 16, W / 2 - 32, H - 32, true);
        } else if (panel == P_KBD) {
            int kh = 330;
            g->key[K_TRACK].r = (rect_t){ 6, H - kh - 6, area - 12, kh };
            g->box = fit(c, 8, 6, area - 16, H - kh - 18, true);
        } else if (panel == P_TOUCH) {
            int bw = 170;
            g->box = fit(c, 8, 8, area - bw - 24, H - 16, true);
            int bx = area - bw - 8;
            key_set(g, K_LBTN, bx, H / 2 - 190, bw, 170);
            key_set(g, K_RBTN, bx, H / 2 + 20, bw, 170);
        } else {
            g->box = fit(c, 0, 0, area, H, true);
        }
    }
    pic_fit(g);
    g->redraw = true;
}

/* the picture's buffer, for the mode there is */
static bool img_size(p3_play_t *g)
{
    int w = g->iw ? g->iw : 640, h = g->ih ? g->ih : 400;
    p3_run_picture_size(&w, &h);
    if (g->img && w == g->iw && h == g->ih) return true;
    if (!g->img || (size_t)w * h > g->img_n) {
        free(g->img);
        g->img = p3_psram((size_t)w * h * 2);
        g->img_n = g->img ? (size_t)w * h : 0;
    }
    g->iw = g->img ? w : 0;
    g->ih = g->img ? h : 0;
    g->whole = true;
    pic_fit(g);
    return g->img != NULL;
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

static void pad_mark(p3_play_t *g, rect_t r)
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

static void btn_paint(p3_play_t *g, int k, bool on)
{
    btn_t *b = &g->key[k];
    if (!b->o) return;
    uint32_t c = P3_C_CARD2;
    if (k == K_KBD && g->panel == P_KBD) c = 0x1E5A78;
    if (k == K_TOUCH && g->panel == P_TOUCH) c = 0x1E5A78;
    if (k == K_DISK && g->disk_busy) c = 0x6A4A1E;
    if (k == K_TRACK) c = 0x22222A;
    if (on) c = P3_C_ACCENT;
    lv_obj_set_style_bg_color(b->o, lv_color_hex(c), 0);
}

static lv_obj_t *build_btn(p3_play_t *g, int k, const char *sym, const char *text)
{
    btn_t *b = &g->key[k];
    lv_obj_t *o = box(g->scr);
    lv_obj_set_pos(o, b->r.x, b->r.y);
    lv_obj_set_size(o, b->r.w, b->r.h);
    lv_obj_set_style_radius(o, 22, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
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
        lv_obj_set_style_text_color(s, lv_color_hex(P3_C_TEXT), 0);
    }
    b->lbl = NULL;
    if (text) {
        lv_obj_t *l = lv_label_create(col);
        lv_label_set_text(l, text);
        lv_obj_set_style_text_font(l, aos_font_caption, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(k == K_TRACK ? P3_C_DIM : P3_C_TEXT), 0);
        b->lbl = l;
    }
    btn_paint(g, k, false);
    return o;
}

static void pad_build(p3_app_t *a, p3_play_t *g)
{
    lv_obj_t *s = g->scr;
    if (g->kbd) {
        p3_kbd_free(g->kbd);
        g->kbd = NULL;
    }
    lv_obj_clean(s);
    for (int i = 0; i < K_N; i++) {
        g->key[i].o = NULL;
        g->key[i].lbl = NULL;
    }
    g->cv = NULL;
    lv_obj_set_style_bg_color(s, lv_color_hex(0x0C0C10), 0);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);

    lv_obj_t *well = box(s);
    lv_obj_set_pos(well, g->box.x, g->box.y);
    lv_obj_set_size(well, g->box.w, g->box.h);
    lv_obj_set_style_bg_color(well, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(well, LV_OPA_COVER, 0);

    bool menu = p3_menu_is_open(a);
    if (!menu) {
        build_btn(g, K_MENU, AOS_SYM_PAUSE, _("Menú"));
        build_btn(g, K_KBD, AOS_SYM_KEYBOARD, _("Teclado"));
        build_btn(g, K_TOUCH, AOS_SYM_MOUSE, _("Mouse"));
        build_btn(g, K_DISK, AOS_SYM_SD, _("Discos"));
        if (g->panel == P_KBD) {
            rect_t r = g->key[K_TRACK].r;
            g->kbd = p3_kbd_new(s, r.x, r.y, r.w, r.h);
        } else if (g->panel == P_TOUCH) {
            if (g->key[K_TRACK].used) build_btn(g, K_TRACK, NULL, _("Deslizá para mover el mouse"));
            build_btn(g, K_LBTN, NULL, _("Izquierdo"));
            build_btn(g, K_RBTN, NULL, _("Derecho"));
        }
    }

    g->msg = lv_label_create(s);
    lv_label_set_long_mode(g->msg, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(g->msg, g->box.w - 40);
    lv_obj_set_style_text_align(g->msg, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(g->msg, lv_color_hex(P3_C_TEXT), 0);
    lv_obj_set_style_text_font(g->msg, aos_font_body, 0);
    lv_obj_set_style_bg_color(g->msg, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(g->msg, 200, 0);
    lv_obj_set_style_pad_all(g->msg, 16, 0);
    lv_obj_set_style_radius(g->msg, 16, 0);
    lv_obj_set_pos(g->msg, g->box.x + 20, g->box.y + g->box.h / 2 - 80);
    lv_obj_add_flag(g->msg, LV_OBJ_FLAG_HIDDEN);

    for (int i = 0; i < FB_N; i++) g->fbr[i] = (fbrec_t){ 0 };
    g->redo = true;
    g->redraw = true;
}

static void show_msg(p3_play_t *g, const char *text)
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

static void mouse_release(p3_play_t *g)
{
    for (int i = 0; i < AOS_TOUCH_MAX; i++) {
        g->fown[i] = OWN_NONE;
        g->fdrag[i] = false;
    }
    g->ntrack = 0;
    g->two_tap = false;
    g->tbtn = 0;
    g->click_until = 0;
    g->acc_x = g->acc_y = 0;
}

static void keys_release(p3_play_t *g)
{
    if (g->kbd) {
        p3_kbd_release(g->kbd);
        uint16_t sc[64];
        bool dn[64];
        int n = p3_kbd_events(g->kbd, sc, dn, 64);
        for (int i = 0; i < n; i++) p3_run_key(sc[i], dn[i]);
    }
    for (int i = 0; i < g->hid_n; i++) {
        uint16_t sc = p3_hid_to_sc(g->hid_held[i]);
        if (sc) p3_run_key(sc, false);
    }
    g->hid_n = 0;
    g->rep_sc = 0;
}

static int panel_default(const p3_app_t *a, const p3_play_t *g)
{
    bool kbd = a->cfg.osk == P3_OSK_ALWAYS || (a->cfg.osk == P3_OSK_NO_HW && !g->hw_kbd);
    return kbd ? P_KBD : P_NONE;
}

static void panel_set(p3_app_t *a, p3_play_t *g, int panel)
{
    if (panel == g->panel) return;
    keys_release(g);
    mouse_release(g);
    g->panel = panel;
    layout(a, g);
    pad_build(a, g);
}

static bool hw_keyboard(void)
{
    char names[2][48];
    return aos_hal_usb_kbd_list(names, 2) > 0;
}

/* ---------------------------------------------------------------------------
 * Fingers
 * ------------------------------------------------------------------------ */

static bool in_rect(rect_t r, int x, int y, int grow)
{
    return x >= r.x - grow && x < r.x + r.w + grow && y >= r.y - grow && y < r.y + r.h + grow;
}

static void open_menu(p3_app_t *a, int tab);

static void toolbar(p3_app_t *a, p3_play_t *g, int k)
{
    switch (k) {
    case K_MENU: open_menu(a, P3_TAB_PC); break;
    case K_KBD: panel_set(a, g, g->panel == P_KBD ? P_NONE : P_KBD); break;
    case K_TOUCH: panel_set(a, g, g->panel == P_TOUCH ? P_NONE : P_TOUCH); break;
    case K_DISK: open_menu(a, P3_TAB_DISKS); break;
    default: break;
    }
}

static int claim(p3_play_t *g, int x, int y)
{
    for (int k = K_MENU; k <= K_DISK; k++)
        if (g->key[k].used && in_rect(g->key[k].r, x, y, 6)) return k;
    if (g->panel == P_TOUCH) {
        if (g->key[K_LBTN].used && in_rect(g->key[K_LBTN].r, x, y, 8)) return K_LBTN;
        if (g->key[K_RBTN].used && in_rect(g->key[K_RBTN].r, x, y, 8)) return K_RBTN;
        if (g->key[K_TRACK].used && in_rect(g->key[K_TRACK].r, x, y, 0)) return OWN_PIC;
    }
    if (in_rect(g->pic, x, y, 0)) return OWN_PIC;
    if (g->panel == P_KBD && g->kbd && p3_kbd_owns(g->kbd, x + g->ox, y + g->oy)) return OWN_KBD;
    return OWN_NONE;
}

/* motion on the screen to the PC's: a point of a 640x480 screen each */
static void track_move(p3_app_t *a, p3_play_t *g, int dx, int dy)
{
    static const int SPEED[5] = { 0, 180, 256, 384, 560 };
    int sp = SPEED[a->cfg.touch_speed > 4 ? 4 : a->cfg.touch_speed];
    int pw = g->pic.w > 0 ? g->pic.w : 640, ph = g->pic.h > 0 ? g->pic.h : 480;
    g->acc_x += dx * 640 * sp / pw;
    g->acc_y += dy * 480 * sp / ph;
    int mx = g->acc_x / 256, my = g->acc_y / 256;
    g->acc_x -= mx * 256;
    g->acc_y -= my * 256;
    if (mx || my) p3_run_mouse(mx, my, 0, 0xFF);
}

static void touch_poll(p3_app_t *a, p3_play_t *g)
{
    aos_touch_point_t pts[AOS_TOUCH_MAX];
    aos_touch_points_n(pts, AOS_TOUCH_MAX);
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    uint8_t btn_hold = 0;
    for (int i = 0; i < AOS_TOUCH_MAX; i++) {
        uint8_t id = pts[i].down ? pts[i].id : 0;
        int x = (int)pts[i].x - g->ox, y = (int)pts[i].y - g->oy;
        if (id != g->fid[i]) {
            int was = g->fown[i];
            /* a finger lifts */
            if (was == OWN_KBD) p3_kbd_finger(g->kbd, i, 0, 0, false);
            if (was == OWN_PIC) {
                g->ntrack--;
                bool tap = !g->fmoved[i] && now - g->fdown[i] < TAP_MS;
                if (g->fdrag[i]) g->tbtn &= (uint8_t)~1;
                else if (g->two_tap && g->ntrack == 0) {
                    g->click_btn = 2;
                    g->click_until = now + CLICK_MS;
                    g->two_tap = false;
                } else if (tap && !g->two_tap) {
                    g->click_btn = 1;
                    g->click_until = now + CLICK_MS;
                }
                if (g->ntrack <= 0) {
                    g->ntrack = 0;
                    if (!g->fdrag[i] && !tap) g->two_tap = false;
                }
                g->fdrag[i] = false;
            }
            g->fid[i] = id;
            g->fown[i] = id ? claim(g, x, y) : OWN_NONE;
            if (id) {
                int o = g->fown[i];
                if (o >= K_MENU && o <= K_DISK) {
                    g->fown[i] = OWN_NONE;
                    toolbar(a, g, o);
                    return;
                }
                if (o == OWN_KBD) p3_kbd_finger(g->kbd, i, x + g->ox, y + g->oy, true);
                if (o == OWN_PIC) {
                    g->ntrack++;
                    if (g->ntrack == 2) g->two_tap = true;
                    g->fx[i] = g->sx[i] = x;
                    g->fy[i] = g->sy[i] = y;
                    g->fdown[i] = now;
                    g->fmoved[i] = false;
                    g->fdrag[i] = false;
                }
            }
        }
        if (!id) continue;
        int o = g->fown[i];
        if (o == K_LBTN) btn_hold |= 1;
        else if (o == K_RBTN) btn_hold |= 2;
        else if (o == OWN_PIC) {
            int dx = x - g->fx[i], dy = y - g->fy[i];
            if (abs(x - g->sx[i]) > TAP_MOVE || abs(y - g->sy[i]) > TAP_MOVE) g->fmoved[i] = true;
            if (g->fmoved[i] && g->ntrack == 1) track_move(a, g, dx, dy);
            g->fx[i] = x;
            g->fy[i] = y;
            /* held still: the left button down, to drag */
            if (!g->fmoved[i] && !g->fdrag[i] && g->ntrack == 1 && now - g->fdown[i] >= HOLD_MS) {
                g->fdrag[i] = true;
                g->tbtn |= 1;
            }
            if (g->fdrag[i] && (dx || dy)) g->fmoved[i] = true;
        }
    }
    uint8_t lit = btn_hold;
    if (g->panel == P_TOUCH) {
        static uint8_t was;
        if ((lit ^ was) & 1) { btn_paint(g, K_LBTN, lit & 1); pad_mark(g, g->key[K_LBTN].r); }
        if ((lit ^ was) & 2) { btn_paint(g, K_RBTN, lit & 2); pad_mark(g, g->key[K_RBTN].r); }
        was = lit;
    }
    uint8_t b = g->tbtn | btn_hold | g->hm_btn | g->pad_btn;
    if (g->click_until) {
        if ((int32_t)(now - g->click_until) < 0) b |= g->click_btn;
        else g->click_until = 0;
    }
    if (b != g->mouse_sent) {
        g->mouse_sent = b;
        p3_run_mouse(0, 0, 0, b);
    }
}

/* ---------------------------------------------------------------------------
 * Keyboards and gamepads
 * ------------------------------------------------------------------------ */

static bool is_modifier(uint16_t sc)
{
    return sc == 0x2A || sc == 0x36 || sc == 0x1D || sc == 0xE01D || sc == 0x38 || sc == 0xE038 || sc == 0x3A ||
           sc == 0x45 || sc == 0x46;
}

static void key_out(p3_play_t *g, uint16_t sc, bool down)
{
    p3_run_key(sc, down);
    if (is_modifier(sc)) return;
    if (down) {
        g->rep_sc = sc;
        g->rep_at = (uint32_t)aos_hal_uptime_ms() + REPEAT_DELAY;
    } else if (g->rep_sc == sc) {
        g->rep_sc = 0;
    }
}

static void kbd_poll(p3_app_t *a, p3_play_t *g)
{
    /* the one on the screen */
    if (g->kbd) {
        uint16_t sc[32];
        bool dn[32];
        int n = p3_kbd_events(g->kbd, sc, dn, 32);
        for (int i = 0; i < n; i++) key_out(g, sc[i], dn[i]);
        lv_area_t r;
        if (p3_kbd_take_dirty(g->kbd, &r))
            pad_mark(g, (rect_t){ r.x1 - g->ox, r.y1 - g->oy, r.x2 - r.x1 + 1, r.y2 - r.y1 + 1 });
    }
    /* a real one: what is held now against what was. Two changes may come in
     * one look: what was let go goes first (or the next letter would be a
     * capital too), the modifiers last of it; and they are the first pressed
     * (or Ctrl+Esc would be Esc, then Ctrl) */
    uint8_t keys[16], mods = 0;
    int n = aos_hal_usb_kbd_held(keys, (int)sizeof keys, &mods);
    uint8_t now_held[16];
    int nn = 0;
    for (int b = 0; b < 8; b++)
        if (mods & (1 << b)) now_held[nn++] = (uint8_t)(0xE0 + b);
    for (int i = 0; i < n && nn < 16; i++) now_held[nn++] = keys[i];
    bool menu = false;
    for (int j = g->hid_n; j--;) {
        if (memchr(now_held, g->hid_held[j], (size_t)nn)) continue;
        uint16_t sc = p3_hid_to_sc(g->hid_held[j]);
        if (sc) key_out(g, sc, false);
    }
    for (int i = 0; i < nn; i++) {
        if (memchr(g->hid_held, now_held[i], (size_t)g->hid_n)) continue;
        if (now_held[i] == 0x65) {
            menu = true;
            continue;
        }
        uint16_t sc = p3_hid_to_sc(now_held[i]);
        if (sc) key_out(g, sc, true);
    }
    g->hid_n = nn;
    memcpy(g->hid_held, now_held, (size_t)g->hid_n);
    /* the PC keyboard's own repeat */
    uint32_t t = (uint32_t)aos_hal_uptime_ms();
    if (g->rep_sc && (int32_t)(t - g->rep_at) >= 0) {
        p3_run_key(g->rep_sc, true);
        g->rep_at = t + REPEAT_MS;
    }
    if (menu) open_menu(a, P3_TAB_PC);
}

static void pad_poll(p3_app_t *a, p3_play_t *g)
{
    aos_pad_update(&g->pad, lv_tick_get());
    if (aos_pad_pressed(&g->pad, AOS_PAD_START)) {
        open_menu(a, P3_TAB_PC);
        return;
    }
    uint32_t h = g->pad.held;
    uint32_t ch = h ^ g->pad_prev;
    g->pad_prev = h;
    const p3_cfg_t *c = &a->cfg;
    g->pad_btn = 0;
    if (c->pad == P3_PAD_MOUSE) {
        int x = (h & AOS_PAD_LEFT) ? -32767 : (h & AOS_PAD_RIGHT) ? 32767 : 0;
        int y = (h & AOS_PAD_UP) ? -32767 : (h & AOS_PAD_DOWN) ? 32767 : 0;
        int16_t sx = 0, sy = 0;
        bool conn = false;
        aos_pad_bits(&sx, &sy, &conn);
        if (conn && (sx || sy) && !(h & AOS_PAD_DIRS)) {
            x = sx;
            y = sy;
        }
        /* so many points a second, whatever the frames */
        uint32_t t = (uint32_t)aos_hal_uptime_ms(), dt = t - g->pad_mv;
        g->pad_mv = t;
        if (dt > 50) dt = 50;
        g->acc_x += x / 128 * (int)(dt * c->touch_speed) / 4;
        g->acc_y += y / 128 * (int)(dt * c->touch_speed) / 4;
        int mx = g->acc_x / 256, my = g->acc_y / 256;
        g->acc_x -= mx * 256;
        g->acc_y -= my * 256;
        if (mx || my) p3_run_mouse(mx, my, 0, 0xFF);
        g->pad_btn = (uint8_t)(((h & AOS_PAD_A) ? 1 : 0) | ((h & AOS_PAD_B) ? 2 : 0));
        ch &= AOS_PAD_L | AOS_PAD_R;
    }
    if (!ch) return;
    static const struct { uint32_t role; uint16_t sc; int key; } MAP[8] = {
        { AOS_PAD_UP, 0xE048, -1 }, { AOS_PAD_DOWN, 0xE050, -1 }, { AOS_PAD_LEFT, 0xE04B, -1 },
        { AOS_PAD_RIGHT, 0xE04D, -1 }, { AOS_PAD_A, 0, P3_PADKEY_A }, { AOS_PAD_B, 0, P3_PADKEY_B },
        { AOS_PAD_L, 0, P3_PADKEY_L }, { AOS_PAD_R, 0, P3_PADKEY_R },
    };
    for (int i = 0; i < 8; i++) {
        if (!(ch & MAP[i].role)) continue;
        uint16_t sc = MAP[i].key >= 0 ? c->padkey[MAP[i].key] : MAP[i].sc;
        if (sc) key_out(g, sc, (h & MAP[i].role) != 0);
    }
}

/* the real mouse, from LVGL's task */
static uint8_t hwmouse_cb(const aos_hwmouse_event_t *ev)
{
    p3_app_t *a = s_app;
    p3_play_t *g = a ? a->G : NULL;
    if (!g || !g->running || g->held) return 0;
    if (ev->dx || ev->dy || ev->wheel) p3_run_mouse(ev->dx, ev->dy, -ev->wheel, 0xFF);
    g->hm_btn = ev->buttons & 7;
    return AOS_HWMOUSE_ALL;
}

/* the real keyboard's events: taken, the PC reads the keys held instead */
static bool hwkbd_cb(uint32_t key, uint8_t mods)
{
    (void)key;
    (void)mods;
    p3_app_t *a = s_app;
    return a && a->G && a->G->running && !a->G->held;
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

static void copy_box(p3_play_t *g, uint16_t *dst, const uint16_t *src, rect_t s, int rot)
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

static fbrec_t *fb_rec(p3_play_t *g, uint16_t *fb)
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

static bool present_flip(p3_play_t *g)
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
    if (!aos_hal_display_blit_into_fit(fb, p.x + g->ox, p.y + g->oy, g->dw, g->dh, g->img, g->iw, g->ih, g->iw, false))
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
static void present_canvas(p3_play_t *g)
{
    int pw = g->pic.w, ph = g->pic.h;
    if (!g->cv || g->cv_w != pw || g->cv_h != ph) {
        if (g->cv) lv_obj_delete(g->cv);
        g->cv = NULL;
        free(g->cv_buf);
        g->cv_buf = p3_psram((size_t)pw * ph * 2);
        if (!g->cv_buf) return;
        g->cv_w = pw;
        g->cv_h = ph;
        g->cv = lv_canvas_create(g->scr);
        lv_canvas_set_buffer(g->cv, g->cv_buf, pw, ph, LV_COLOR_FORMAT_RGB565);
        lv_obj_set_pos(g->cv, g->pic.x, g->pic.y);
        lv_obj_remove_flag(g->cv, LV_OBJ_FLAG_CLICKABLE);
        if (g->msg) lv_obj_move_foreground(g->msg);
    }
    lv_obj_set_pos(g->cv, g->pic.x, g->pic.y);
    int fw = g->iw, fh = g->ih;
    for (int y = 0; y < ph; y++) {
        const uint16_t *s = g->img + (size_t)(y * fh / ph) * fw;
        uint16_t *d = g->cv_buf + (size_t)y * pw;
        for (int x = 0; x < pw; x++) d[x] = s[x * fw / pw];
    }
    lv_obj_invalidate(g->cv);
}

static void present(p3_play_t *g)
{
    if (!g->img) return;
    bool ok = !(g->over & AOS_UI_OVER_TOAST) && present_flip(g);
    if (!ok) {
        if (g->pad_refr) {              /* LVGL's part first: it would land on the picture */
            g->pad_refr = false;
            lv_refr_now(NULL);
        }
        ok = aos_hal_display_blit_fit(g->pic.x + g->ox, g->pic.y + g->oy, g->dw, g->dh, g->img, g->iw, g->ih,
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

static void gestures_block(p3_play_t *g, bool on)
{
    if (g->blocked != on) {
        g->blocked = on;
        aos_ui_block_gestures(on);
    }
}

static void geometry(p3_app_t *a, p3_play_t *g)
{
    g->w = lv_obj_get_width(a->root);
    g->h = lv_obj_get_height(a->root);
    lv_area_t rc;
    lv_obj_get_coords(a->root, &rc);
    g->ox = rc.x1;
    g->oy = rc.y1;
}

static void log_rates(p3_play_t *g, uint32_t now)
{
    if (!g->log_ms) {
        g->log_ms = now;
        return;
    }
    uint32_t dt = now - g->log_ms;
    if (dt < 5000) return;
    if (g->looks)
        aos_hal_log(P3_TAG, "shown %.1f/s of %.1f looks (%dx%d into %dx%d), %.1f ms to draw and %.1f to show | %u flips, "
                    "%u direct", (double)(g->shown * 1000.0f / dt), (double)(g->looks * 1000.0f / dt), g->iw, g->ih,
                    g->pic.w, g->pic.h, (double)(g->draw_us / 1000.0f / g->looks),
                    g->shown ? (double)(g->show_us / 1000.0f / g->shown) : 0.0, (unsigned)g->flips, (unsigned)g->directs);
    g->log_ms = now;
    g->shown = g->flips = g->directs = g->looks = g->draw_us = g->show_us = 0;
}

static void status_poll(p3_app_t *a, p3_play_t *g)
{
    (void)a;
    p3_status_t st;
    p3_run_status(&st);
    if (st.unsaved != g->disk_busy) {
        g->disk_busy = st.unsaved;
        btn_paint(g, K_DISK, false);
        if (g->key[K_DISK].lbl) lv_label_set_text(g->key[K_DISK].lbl, g->disk_busy ? _("Guardando") : _("Discos"));
        pad_mark(g, g->key[K_DISK].r);
    }
}

/* the VGA's memory into the picture, and it up when it isn't the same */
static void picture(p3_play_t *g, uint32_t now)
{
    if (!g->redraw && now - g->pic_ms < PIC_MS) return;
    g->pic_ms = now;
    if (!img_size(g)) return;
    uint64_t t0 = aos_hal_uptime_us();
    bool drew = p3_run_picture(g->img, g->iw, g->ih, g->whole);
    uint64_t t1 = aos_hal_uptime_us();
    g->looks++;
    g->draw_us += (uint32_t)(t1 - t0);
    g->whole = false;
    if (drew) g->have_frame = true;
    if (!g->have_frame || (!drew && !g->redraw)) return;
    g->redraw = false;
    present(g);
    g->show_us += (uint32_t)(aos_hal_uptime_us() - t1);
}

static void play_frame(p3_app_t *a, p3_play_t *g)
{
    p3_run_state_t st = p3_run_state();
    if (st == P3_RUN_ERROR && !g->failed) {
        g->failed = true;
        char t[300];
        snprintf(t, sizeof t, "%s\n\n%s", p3_run_error(), _("Tocá para abrir el menú"));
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
        if (pressed && !p3_menu_is_open(a)) open_menu(a, P3_TAB_DISKS);
        if (p3_menu_is_open(a)) p3_menu_step(a);
        return;
    }
    if (st == P3_RUN_OFF && !g->off) {
        g->off = true;
        show_msg(g, _("La PC se apagó sola. En el menú se la vuelve a prender."));
    }
    if (st != P3_RUN_RUNNING && st != P3_RUN_OFF) return;
    if (!g->running) {
        g->running = true;
        show_msg(g, NULL);
        g->hz = aos_hal_display_refresh_request(60);
    }

    g->over = aos_ui_overlay();
    const char *cur = aos_ui_current_app();
    if (!cur || strcmp(cur, a->self->desc.id) != 0) g->over |= AOS_UI_OVER_NOT_FRONT;
    bool menu = p3_menu_is_open(a);
    bool hold = (g->over & ~(uint32_t)AOS_UI_OVER_TOAST) != 0 || menu;
    if (g->over != g->over_prev) {
        /* What the system puts over the app, LVGL erases with the app's
         * black, and a PC at rest has nothing new to cover it with: the
         * picture goes up again when it leaves. A toast erases a piece as
         * it comes too, since it is laid out in the corner (0, 0) before it
         * goes to its place: upright, where it isn't over the picture, that
         * is covered at once; lying down it would take the toast with it. */
        bool left = (g->over_prev & ~g->over) != 0;
        bool toast = (g->over & ~g->over_prev & AOS_UI_OVER_TOAST) != 0;
        if (left || (toast && !g->land)) g->redo = g->redraw = g->pad_refr = true;
        g->over_prev = g->over;
    }
    if (hold != g->held) {
        g->held = hold;
        p3_run_pause(hold);
        if (hold) {
            keys_release(g);
            mouse_release(g);
            p3_run_mouse(0, 0, 0, 0);
            g->mouse_sent = 0;
        }
        gestures_block(g, !hold);
        g->redo = true;
    }
    if (menu) {
        p3_menu_step(a);
        if (p3_menu_is_open(a) && g->redraw && !(g->over & ~(uint32_t)AOS_UI_OVER_TOAST)) picture(g, 0);
        return;
    }
    if (hold) return;

    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (now - g->hw_ms >= HW_CHECK_MS) {
        g->hw_ms = now;
        bool hw = hw_keyboard();
        if (hw != g->hw_kbd) {
            g->hw_kbd = hw;
            if (a->cfg.osk == P3_OSK_NO_HW) panel_set(a, g, panel_default(a, g));
        }
    }
    if (now - g->st_ms >= 300) {
        g->st_ms = now;
        status_poll(a, g);
    }
    touch_poll(a, g);
    if (p3_menu_is_open(a)) return;
    kbd_poll(a, g);
    if (p3_menu_is_open(a)) return;
    pad_poll(a, g);
    if (p3_menu_is_open(a)) return;

    picture(g, now);
    log_rates(g, now);
}

/* ---------------------------------------------------------------------------
 * From the app
 * ------------------------------------------------------------------------ */

static void open_menu(p3_app_t *a, int tab)
{
    p3_play_t *g = a->G;
    if (!g || p3_menu_is_open(a)) return;
    keys_release(g);
    mouse_release(g);
    p3_run_pause(true);
    g->held = true;
    gestures_block(g, false);
    p3_menu_open(a, tab);
    layout(a, g);
    pad_build(a, g);
    aos_pad_reset(&g->pad, lv_tick_get());
}

static bool start(p3_app_t *a, p3_play_t *g)
{
    g->running = false;
    g->failed = false;
    g->have_frame = false;
    g->off = false;
    g->whole = true;
    show_msg(g, _("Encendiendo la PC..."));
    if (!p3_run_start(&a->cfg)) {
        g->failed = true;
        char t[300];
        snprintf(t, sizeof t, "%s\n\n%s", p3_run_error(), _("Tocá para abrir el menú"));
        show_msg(g, t);
        return false;
    }
    return true;
}

void p3_play_open(p3_app_t *a)
{
    p3_play_t *g = a->G;
    if (!g) {
        g = lv_malloc_zeroed(sizeof *g);
        if (!g) return;
        a->G = g;
    }
    s_app = a;
    for (int i = 0; i < AOS_TOUCH_MAX; i++) g->fown[i] = OWN_NONE;
    g->open = true;
    g->hw_kbd = hw_keyboard();
    g->hw_ms = (uint32_t)aos_hal_uptime_ms();
    g->panel = panel_default(a, g);

    g->scr = box(a->root);
    lv_obj_set_size(g->scr, LV_PCT(100), LV_PCT(100));
    lv_obj_update_layout(a->root);
    geometry(a, g);
    layout(a, g);
    pad_build(a, g);
    aos_ui_hwmouse_handler(hwmouse_cb);
    aos_ui_hwkbd_handler(hwkbd_cb);
    aos_pad_reset(&g->pad, lv_tick_get());
    if (start(a, g)) gestures_block(g, true);
}

void p3_play_restart(p3_app_t *a, bool test)
{
    p3_play_t *g = a->G;
    if (!g || !g->open) return;
    p3_run_stop();
    a->cfg.test = test;
    start(a, g);
}

static void quit_async(void *arg)
{
    p3_app_t *a = arg;
    aos_ui_close(a->self->desc.id);
}

/* the PC off (its writes on the card) and the app closed, after this event */
void p3_play_quit(p3_app_t *a)
{
    p3_play_t *g = a->G;
    if (g && g->open) {
        p3_run_stop();
        g->open = false;
    }
    lv_async_call(quit_async, a);
}

void p3_play_resize(p3_app_t *a)
{
    p3_play_t *g = a->G;
    if (!g || !g->open) return;
    keys_release(g);
    mouse_release(g);
    geometry(a, g);
    layout(a, g);
    pad_build(a, g);
    aos_hal_log(P3_TAG, "the screen is %dx%d now, turned %d", g->w, g->h, aos_hal_display_get_rotation());
    if (!g->running && !g->failed) show_msg(g, _("Encendiendo la PC..."));
    p3_menu_resize(a);
}

bool p3_play_back(p3_app_t *a)
{
    p3_play_t *g = a->G;
    if (!g || !g->open) return false;
    if (p3_menu_is_open(a)) {
        p3_menu_close(a);
        p3_play_resume(a);
        return true;
    }
    open_menu(a, P3_TAB_PC);
    return true;
}

bool p3_play_button(p3_app_t *a)
{
    p3_play_t *g = a->G;
    if (!g || !g->open) return false;
    if (!p3_menu_is_open(a)) open_menu(a, P3_TAB_PC);
    return true;
}

void p3_play_destroy(p3_app_t *a)
{
    p3_play_t *g = a->G;
    if (!g) return;
    aos_ui_hwmouse_handler(NULL);
    aos_ui_hwkbd_handler(NULL);
    if (g->open) {
        gestures_block(g, false);
        p3_run_stop();
        if (g->hz) aos_hal_display_refresh_request(0);
    }
    if (g->kbd) p3_kbd_free(g->kbd);
    free(g->cv_buf);
    free(g->img);
    lv_free(g);
    a->G = NULL;
    s_app = NULL;
}

void p3_play_tick(p3_app_t *a)
{
    p3_play_t *g = a->G;
    if (g && g->open) play_frame(a, g);
}

void p3_play_resume(p3_app_t *a)
{
    p3_play_t *g = a->G;
    if (!g || !g->open) return;
    mouse_release(g);
    layout(a, g);
    pad_build(a, g);
    if (g->failed) return;
    g->held = false;
    p3_run_pause(false);
    gestures_block(g, true);
    aos_pad_reset(&g->pad, lv_tick_get());
}

void p3_play_apply(p3_app_t *a)
{
    p3_play_t *g = a->G;
    if (!g || !g->open) return;
    p3_run_config(&a->cfg);
    layout(a, g);
    pad_build(a, g);
    p3_menu_resize(a);
    g->redraw = true;
}

void p3_play_sheet_area(p3_app_t *a, int *x, int *y, int *w, int *h)
{
    p3_play_t *g = a->G;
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
        *y = g->box.y + g->box.h + 14;
        *w = W;
        *h = H - *y;
    }
}
