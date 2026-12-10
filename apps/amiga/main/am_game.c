/*
 * P4OS - Amiga: the screen while it runs.
 *
 *   upright (720 wide)              lying down (1280 wide)
 *   +--------------------+          +------+------------------+------+
 *   | +----------------+ |          |      |                  | ≡ ⌨ ▤|
 *   | |    picture     | |          |  L   |     picture      | 🖱 ✚ |
 *   | +----------------+ |          |      |                  |      |
 *   | ≡ ⌨ 🖱 ✚ ▤   ● ●  |          |      |                  |  R   |
 *   | +----------------+ |          +------+------------------+------+
 *   | | the keyboard,  | |
 *   | | the touchpad   | |          with the keyboard: it takes the
 *   | | or ✚ and FIRE  | |          bottom, the picture shrinks above
 *   | +----------------+ |
 *   +--------------------+
 *
 * Under the picture (or beside it, lying down) goes one of: the Amiga's
 * keyboard, a touchpad with the mouse's two buttons, a joystick (the
 * cross, FIRE and three keys of the user's choosing) in port 2, or
 * nothing; the toolbar's keys swap them. When the keyboard shows by itself
 * is a setting: always, never, or only while no USB keyboard is plugged in
 * (watched as the Amiga runs). ▤ opens the menu on its disks.
 *
 * The mouse: a finger on the picture (or on the touchpad) moves the
 * Amiga's mouse as a laptop's touchpad does, a count a lores pixel at the
 * middle speed. A tap is a click (it waits a moment for a second touch:
 * two taps are a double click); a tap and a touch again that moves drags
 * with the left button held; a finger held still half a second holds the
 * right button (Workbench's menus: hold, slide to the item, lift), and so
 * do two fingers. esp32ami's touchpad on the Tab5 works the same way. The
 * touchpad's buttons can be held while another finger moves. A USB mouse
 * (aos_ui_hwmouse_handler; a Bluetooth one when the firmware takes them as
 * input) is the Amiga's mouse as it is.
 *
 * Gamepads (aos_pad.h): the directions and A are the joystick in port 2,
 * B, L and R what the menu says (FIRE 2, Space and Return at first),
 * START the menu. A USB keyboard is the Amiga's (am_kbd.c); F12 opens the
 * menu.
 *
 * The picture goes up as the Emulador's does: am_view draws the core's
 * newest frame (only its changed lines), the PPA scales it into the
 * panel's free buffer, what LVGL drew around it is brought up to date in
 * that buffer from the one on screen, and the buffer is flipped to. In
 * the simulator, a canvas.
 */
#include "am.h"
#include "../core/amiga/include/amiga.h"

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
#define TAP_MS          260         /* a touch shorter than this, unmoved, is a tap */
#define TAP_MOVE        14
#define TAP_AGAIN_MS    240         /* a tap waits this long for a second touch */
#define HOLD_MS         500         /* a finger still this long: the right button */
#define CLICK_MS        80          /* a click's press, and the gap of a double click */

enum { T_MENU, T_KBD, T_MOUSE, T_JOY, T_DISK, T_N };
enum { OWN_NONE = -1, OWN_KBD = 1, OWN_DPAD, OWN_FIRE, OWN_X0, OWN_X1, OWN_X2, OWN_PIC, OWN_LBTN, OWN_RBTN };

typedef struct { int x, y, w, h; } rect_t;

typedef struct {
    uint16_t *fb;
    bool      whole;
    int       nd;
    rect_t    d[DIRTY_N];
} fbrec_t;

struct am_play {
    am_media_t  md;
    am_cfg_t    cfg;
    bool        own;
    bool        open, running, failed;

    lv_obj_t   *scr;
    lv_obj_t   *msg;
    lv_obj_t   *led_pwr, *led_df, *status;
    lv_obj_t   *tool_o[T_N];
    lv_obj_t   *arm[4];
    lv_obj_t   *fire_o, *lbtn_o, *rbtn_o;
    lv_obj_t   *x_o[3];
    am_kbd_t   *kbd;

    int         w, h, ox, oy;
    bool        land;
    int         panel;          /* AM_PANEL_* shown now */
    int         panel_user;     /* -1: as the setting says */
    rect_t      pic, kb_r, dpad_r, fire_r, x_r[3], pad_r, lbtn_r, rbtn_r, tool_r[T_N];
    bool        hw_kbd;
    uint32_t    hw_ms;

    uint16_t   *img;
    am_view_t  *view;
    am_pic_t    ip;             /* what of img is the picture */
    uint32_t    seq;
    bool        have_frame, redraw;

    /* fingers */
    uint8_t     fid[AOS_TOUCH_MAX];
    int         fown[AOS_TOUCH_MAX];
    int         fx[AOS_TOUCH_MAX], fy[AOS_TOUCH_MAX], sx[AOS_TOUCH_MAX], sy[AOS_TOUCH_MAX];
    uint32_t    fdown[AOS_TOUCH_MAX];
    bool        fmoved[AOS_TOUCH_MAX];
    bool        fdrag[AOS_TOUCH_MAX];   /* a touch right after a tap: the left button once it moves */
    bool        fhold[AOS_TOUCH_MAX];   /* held still: the right button */
    int         ntrack;         /* fingers on the picture or the touchpad */
    bool        two;            /* two of them came down together: the right button */
    uint8_t     tbtn;           /* the buttons the fingers on the picture hold */
    bool        tap_wait;       /* a tap, waiting to see if a touch follows */
    uint32_t    tap_until;
    int         clicks;         /* clicks being played: 1 or 2 */
    uint32_t    click_t0;
    int         acc_x, acc_y;
    bool        rebuilt;
    uint8_t     t_joy, t_x, t_btn;
    uint8_t     lit_joy, lit_x, lit_btn;
    aos_pad_t   pad;
    bool        kmenu;
    uint8_t     hm_btn;         /* the USB mouse's buttons */
    uint8_t     btn_sent;
    uint32_t    keys_sent[4];
    uint8_t     joy_sent;

    bool        blocked, held;
    uint32_t    over;
    int         hz;
    am_status_t st;
    uint32_t    st_ms;
    int8_t      shown_light;
    bool        protect_shown;
    uint8_t     shown_power;

    fbrec_t     fbr[FB_N];
    bool        redo, pad_refr;
    uint32_t    pad_ms;
    uint16_t   *cv_buf;
    lv_obj_t   *cv;
    int         cv_w, cv_h;

    uint32_t    log_ms, shown, flips, directs;
    uint64_t    draw_us;
    uint64_t    flip_us, back_us;   /* the rest of a picture: scaled and flipped; back()'s wait in it */
    uint64_t    scale_us, hand_us, refr_us;     /* in it: the PPA's scaling, the flip itself, LVGL's redraw */
    uint32_t    missed;             /* frames the machine made that were never shown */
    uint32_t    by_flipper;         /* pictures the flipper scaled and flipped (below) */
    uint64_t    fwait_us;           /* LVGL's wait for the flipper */

    uint16_t   *img2;               /* the second picture: drawn while the flipper scales the first */
    uint32_t    over_prev;
};

/* ---------------------------------------------------------------------------
 * The flipper
 *
 * The PPA's scaling of a picture to the screen took 7 to 8 ms on the board
 * (2026-12-09), all of it in ppa_do_scale_rotate_mirror(), which blocks
 * the task that calls it until the PPA is done. In LVGL's task that is
 * core 1 kept from drawing the next picture: James Pond's 13.2 ms of
 * drawing and 7 of scaling passed the 20 ms a frame has, and 3 frames a
 * second were never shown. So the common case (a buffer whose
 * surroundings are up to date: nothing of LVGL's to copy into it) goes to
 * a thread of its own on core 0, above the machine's worker: it starts the
 * PPA, sleeps while it scales (the core goes back to the 68000), flips,
 * and LVGL draws the next picture into the other buffer meanwhile. The
 * picture is written back from the cache by LVGL, on core 1, before it is
 * handed over, so the driver's own write-back on core 0 finds it clean.
 * Anything else (LVGL's redraw, the copies from the front buffer, a toast,
 * the menu) is done in LVGL's task as before, once the flipper is idle.
 * ------------------------------------------------------------------------ */

static struct {
    volatile bool    alive, quit;
    volatile int     job;           /* 1: a picture to scale and flip; 0: idle */
    am_play_t       *g;
    const uint16_t  *src;
    int              x, y, w, h, sw, sh, stride;
    /* the last job's outcome and times (read by LVGL once it is idle) */
    bool             ok, seen;
    uint32_t         back_us, scale_us, hand_us;
} F = { .ok = true, .seen = true };

static void flip_wait(am_play_t *g);
static void flipper_stop(am_play_t *g);

static am_app_t *s_app;             /* for the mouse's and keyboard's handlers */

/* ---------------------------------------------------------------------------
 * Layout
 * ------------------------------------------------------------------------ */

static int panel_default(am_play_t *g)
{
    if (g->panel_user >= 0) return g->panel_user;
    bool kbd = g->cfg.kbd == AM_KBD_ALWAYS || (g->cfg.kbd == AM_KBD_AUTO && !g->hw_kbd);
    if (kbd) return AM_PANEL_KBD;
    return g->cfg.panel == AM_PANEL_KBD ? AM_PANEL_MOUSE : g->cfg.panel;
}

/* The picture in a box: the crop's shape, as big as it fits (or a whole
 * factor of it). Widths a multiple of 4, for the PPA. */
static rect_t fit(am_play_t *g, int bx, int by, int bw, int bh, bool center_v)
{
    int cx, cy, cw, ch;
    am_view_crop(&g->cfg, g->cfg.ntsc, &cx, &cy, &cw, &ch);
    int pw, ph;
    if (g->cfg.scale == AM_SCALE_INT) {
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

/* the toolbar's keys in a box, in as few rows as keep them 64 wide */
static void tools_place(am_play_t *g, rect_t box, int bh)
{
    int cols = T_N;
    while (cols > 1 && (box.w - (cols - 1) * 10) / cols < 64) cols--;
    int bw = (box.w - (cols - 1) * 10) / cols;
    if (bw > 104) bw = 104;
    for (int i = 0; i < T_N; i++) {
        int r = i / cols, c = i % cols;
        g->tool_r[i] = (rect_t){ box.x + c * (bw + 10), box.y + r * (bh + 10), bw, bh };
    }
}

static void layout(am_app_t *a, am_play_t *g)
{
    int W = g->w, H = g->h;
    g->land = W > H;
    g->panel = panel_default(g);
    bool menu = am_menu_is_open(a);
    int pct = g->cfg.size == 0 ? 82 : g->cfg.size == 2 ? 118 : 100;
    rect_t z = { 0, 0, 0, 0 };
    g->kb_r = g->dpad_r = g->fire_r = g->pad_r = g->lbtn_r = g->rbtn_r = z;
    for (int i = 0; i < 3; i++) g->x_r[i] = z;
    for (int i = 0; i < T_N; i++) g->tool_r[i] = z;
    int B = 76;

    if (!g->land) {
        g->pic = fit(g, 0, 8, W, H / 2, false);
        int bar_y = g->pic.y + g->pic.h + 8;
        tools_place(g, (rect_t){ 16, bar_y, W - 200, B }, B);
        int top = bar_y + B + 10, bot = H - 10;
        if (menu) return;
        switch (g->panel) {
        case AM_PANEL_KBD: {
            int kh = (bot - top) < 560 ? bot - top : 560;
            g->kb_r = (rect_t){ 4, bot - kh, W - 8, kh };
            break;
        }
        case AM_PANEL_MOUSE: {
            int bh = 150;
            g->pad_r = (rect_t){ 16, top, W - 32, bot - top - bh - 12 };
            g->lbtn_r = (rect_t){ 16, bot - bh, (W - 44) / 2, bh };
            g->rbtn_r = (rect_t){ 28 + (W - 44) / 2, bot - bh, (W - 44) / 2, bh };
            break;
        }
        case AM_PANEL_JOY: {
            int D = 300 * pct / 100, F = 170 * pct / 100;
            if (D > bot - top - 20) D = bot - top - 20;
            int cy = (top + bot) / 2;
            g->dpad_r = (rect_t){ W * 28 / 100 - D / 2, cy - D / 2, D, D };
            g->fire_r = (rect_t){ W * 74 / 100 - F / 2, cy - F / 2 + 30, F, F };
            int xw = 110, xh = 56, xy = g->fire_r.y - xh - 26;
            for (int i = 0; i < 3; i++)
                g->x_r[i] = (rect_t){ W * 74 / 100 - 3 * xw / 2 - 8 + i * (xw + 8), xy, xw, xh };
            break;
        }
        default:
            g->pad_r = (rect_t){ 0, top, W, bot - top };    /* the empty part is a touchpad too */
            break;
        }
    } else {
        if (menu) {
            g->pic = fit(g, 16, 16, W / 2 - 32, H - 32, true);
            return;
        }
        if (g->panel == AM_PANEL_KBD) {
            int kh = 300, side = 112;
            g->kb_r = (rect_t){ 6, H - kh - 6, W - 12, kh };
            g->pic = fit(g, side, 8, W - 2 * side, H - kh - 22, true);
            int bh = (H - kh - 22 - 4 * 8) / T_N;
            if (bh > 72) bh = 72;
            for (int i = 0; i < T_N; i++) g->tool_r[i] = (rect_t){ W - side + 12, 8 + i * (bh + 8), 88, bh };
            return;
        }
        int band = 250 * pct / 100;
        if (band > 300) band = 300;
        if (band < 230) band = 230;
        g->pic = fit(g, band, 10, W - 2 * band, H - 20, true);
        tools_place(g, (rect_t){ W - band + 12, 10, band - 24, 72 }, 72);
        int tb = g->tool_r[T_N - 1].y + g->tool_r[T_N - 1].h + 16;     /* the toolbar's bottom */
        switch (g->panel) {
        case AM_PANEL_MOUSE:
            g->lbtn_r = (rect_t){ 16, 60, band - 32, H - 120 };
            g->rbtn_r = (rect_t){ W - band + 16, tb, band - 32, H - tb - 60 };
            break;
        case AM_PANEL_JOY: {
            int D = 220 * pct / 100, F = 150 * pct / 100;
            if (D > band - 20) D = band - 20;
            if (F > band - 40) F = band - 40;
            g->dpad_r = (rect_t){ band / 2 - D / 2, H / 2 - D / 2 + 20, D, D };
            int rx = W - band / 2;
            int xh = 52;
            g->fire_r = (rect_t){ rx - F / 2, tb + (H - 20 - xh - 16 - tb - F) / 2, F, F };
            int xw = (band - 40) / 3;
            for (int i = 0; i < 3; i++) g->x_r[i] = (rect_t){ W - band + 14 + i * (xw + 6), H - xh - 20, xw, xh };
            break;
        }
        default:
            g->pad_r = (rect_t){ 0, 0, band, H };
            break;
        }
    }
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

static void pad_mark(am_play_t *g, rect_t r)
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

static lv_obj_t *tool(am_play_t *g, rect_t r, const char *sym, const char *text, bool on)
{
    lv_obj_t *o = box(g->scr);
    lv_obj_set_pos(o, r.x, r.y);
    lv_obj_set_size(o, r.w, r.h);
    lv_obj_set_style_radius(o, 18, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(on ? AM_C_ACCENT : AM_C_CARD2), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_t *l = label(o, sym ? sym : text, sym ? &aos_sym_28 : aos_font_caption, on ? AM_C_ACCENT_INK : AM_C_TEXT);
    lv_obj_center(l);
    return o;
}

static void build_dpad(am_play_t *g)
{
    rect_t r = g->dpad_r;
    int S = r.w, t = S * 33 / 100;
    lv_obj_t *base = box(g->scr);
    lv_obj_set_pos(base, r.x, r.y);
    lv_obj_set_size(base, S, S);
    lv_obj_t *well = box(base);
    lv_obj_set_size(well, S, S);
    lv_obj_set_style_radius(well, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(well, lv_color_hex(0x070A12), 0);
    lv_obj_set_style_bg_opa(well, LV_OPA_COVER, 0);
    for (int i = 0; i < 2; i++) {
        lv_obj_t *bar = box(base);
        if (i == 0) lv_obj_set_size(bar, t, S - 20);
        else lv_obj_set_size(bar, S - 20, t);
        lv_obj_center(bar);
        lv_obj_set_style_radius(bar, 12, 0);
        lv_obj_set_style_bg_color(bar, lv_color_hex(0x222A3C), 0);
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
        lv_obj_set_style_bg_color(l, lv_color_hex(AM_C_ACCENT), 0);
        lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
        lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
        g->arm[i] = l;
        lv_obj_t *ar = label(base, SYM[i], &aos_sym_28, AM_C_DIM);
        lv_obj_update_layout(ar);
        int lw = lv_obj_get_width(ar), lh = lv_obj_get_height(ar);
        lv_obj_set_pos(ar, A[i].x + (A[i].w - lw) / 2, A[i].y + (A[i].h - lh) / 2);
    }
}

static void build_fire(am_play_t *g)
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
    lv_obj_center(label(o, "FIRE", aos_font_body, 0xFFF4F0));
    g->fire_o = o;
    for (int i = 0; i < 3; i++) {
        rect_t x = g->x_r[i];
        lv_obj_t *b = box(g->scr);
        lv_obj_set_pos(b, x.x, x.y);
        lv_obj_set_size(b, x.w, x.h);
        lv_obj_set_style_radius(b, 14, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(0x2C3650), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        const char *kn = am_key_name(g->cfg.btn[i]);
        lv_obj_t *t = label(b, kn, strlen(kn) * 11 + 8 <= (size_t)x.w ? aos_font_caption : aos_font_tiny, AM_C_TEXT);
        lv_obj_center(t);
        g->x_o[i] = b;
    }
}

static lv_obj_t *mouse_btn(am_play_t *g, rect_t r, const char *text)
{
    lv_obj_t *o = box(g->scr);
    lv_obj_set_pos(o, r.x, r.y);
    lv_obj_set_size(o, r.w, r.h);
    lv_obj_set_style_radius(o, 26, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(0xD8D2C2), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(o, 3, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(0x8E897C), 0);
    lv_obj_center(label(o, text, aos_font_body, 0x3A3631));
    return o;
}

static void build_touchpad(am_play_t *g)
{
    if (g->pad_r.w && g->panel == AM_PANEL_MOUSE) {
        lv_obj_t *p = box(g->scr);
        lv_obj_set_pos(p, g->pad_r.x, g->pad_r.y);
        lv_obj_set_size(p, g->pad_r.w, g->pad_r.h);
        lv_obj_set_style_radius(p, 26, 0);
        lv_obj_set_style_bg_color(p, lv_color_hex(AM_C_CARD), 0);
        lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(p, 2, 0);
        lv_obj_set_style_border_color(p, lv_color_hex(AM_C_CARD2), 0);
        lv_obj_t *t = label(p, _("Deslizá para mover el mouse. Un toque es un clic; tocá y volvé a apoyar "
                                 "para arrastrar; el dedo quieto (o dos dedos) es el botón derecho"),
                            aos_font_caption, AM_C_DIM);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_width(t, g->pad_r.w - 60);
        lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(t);
    }
    if (g->lbtn_r.w) g->lbtn_o = mouse_btn(g, g->lbtn_r, _("Botón izquierdo"));
    if (g->rbtn_r.w) g->rbtn_o = mouse_btn(g, g->rbtn_r, _("Botón derecho"));
}

static void lit_update(am_play_t *g, uint8_t joy, uint8_t xk, uint8_t btn)
{
    uint8_t ch = (uint8_t)(joy ^ g->lit_joy);
    if (ch & 0x0F) {
        static const uint8_t DIRS[4] = { AMIGA_JOY_UP, AMIGA_JOY_DOWN, AMIGA_JOY_LEFT, AMIGA_JOY_RIGHT };
        for (int i = 0; i < 4; i++) {
            if (!g->arm[i]) continue;
            if (joy & DIRS[i]) lv_obj_remove_flag(g->arm[i], LV_OBJ_FLAG_HIDDEN);
            else lv_obj_add_flag(g->arm[i], LV_OBJ_FLAG_HIDDEN);
        }
        if (g->dpad_r.w) pad_mark(g, g->dpad_r);
    }
    if ((ch & AMIGA_JOY_FIRE) && g->fire_o) {
        lv_obj_set_style_bg_color(g->fire_o, lv_color_hex(joy & AMIGA_JOY_FIRE ? 0xF06A5C : 0xC8352E), 0);
        pad_mark(g, g->fire_r);
    }
    g->lit_joy = joy;
    uint8_t cx = (uint8_t)(xk ^ g->lit_x);
    for (int i = 0; i < 3; i++) {
        if (!(cx & (1 << i)) || !g->x_o[i]) continue;
        lv_obj_set_style_bg_color(g->x_o[i], lv_color_hex(xk & (1 << i) ? 0x5C7FB8 : 0x2C3650), 0);
        pad_mark(g, g->x_r[i]);
    }
    g->lit_x = xk;
    uint8_t cb = (uint8_t)(btn ^ g->lit_btn);
    if ((cb & 1) && g->lbtn_o) {
        lv_obj_set_style_bg_color(g->lbtn_o, lv_color_hex(btn & 1 ? AM_C_ACCENT : 0xD8D2C2), 0);
        pad_mark(g, g->lbtn_r);
    }
    if ((cb & 2) && g->rbtn_o) {
        lv_obj_set_style_bg_color(g->rbtn_o, lv_color_hex(btn & 2 ? AM_C_ACCENT : 0xD8D2C2), 0);
        pad_mark(g, g->rbtn_r);
    }
    g->lit_btn = btn;
}

static void status_show(am_play_t *g, bool force)
{
    if (!g->led_pwr) return;
    if (!force && g->st.light == g->shown_light && g->st.power == g->shown_power) return;
    g->shown_light = g->st.light;
    g->shown_power = g->st.power;
    /* the A500's power LED dims with the sound filter off; the drive's is green */
    lv_obj_set_style_bg_color(g->led_pwr, lv_color_hex(g->st.power ? 0xFF3B30 : 0x8A2A26), 0);
    lv_obj_set_style_bg_color(g->led_df, lv_color_hex(g->st.light >= 0 ? 0x3BE05A : 0x1F3A26), 0);
    if (g->status) lv_label_set_text(g->status, g->st.light >= 0 ? (g->st.light ? "DF1" : "DF0") : "");
    lv_area_t a;
    lv_obj_get_coords(g->led_pwr, &a);
    pad_mark(g, (rect_t){ a.x1 - g->ox - 8, a.y1 - g->oy - 8, 150, 50 });
}

static void screen_build(am_app_t *a, am_play_t *g)
{
    flip_wait(g);                       /* (its buffer records are cleared below) */
    lv_obj_t *s = g->scr;
    if (g->kbd) {
        am_kbd_free(g->kbd);
        g->kbd = NULL;
    }
    lv_obj_clean(s);
    for (int i = 0; i < 4; i++) g->arm[i] = NULL;
    for (int i = 0; i < 3; i++) g->x_o[i] = NULL;
    for (int i = 0; i < T_N; i++) g->tool_o[i] = NULL;
    g->fire_o = g->lbtn_o = g->rbtn_o = g->led_pwr = g->led_df = g->status = NULL;
    g->cv = NULL;

    lv_obj_set_style_bg_color(s, lv_color_hex(AM_C_BG), 0);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
    lv_obj_t *well = box(s);
    lv_obj_set_pos(well, g->pic.x, g->pic.y);
    lv_obj_set_size(well, g->pic.w, g->pic.h);
    lv_obj_set_style_bg_color(well, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(well, LV_OPA_COVER, 0);

    bool menu = am_menu_is_open(a);
    if (!menu) {
        g->tool_o[T_MENU] = tool(g, g->tool_r[T_MENU], AOS_SYM_PAUSE, NULL, false);
        g->tool_o[T_KBD] = tool(g, g->tool_r[T_KBD], AOS_SYM_KEYBOARD, NULL, g->panel == AM_PANEL_KBD);
        g->tool_o[T_MOUSE] = tool(g, g->tool_r[T_MOUSE], AOS_SYM_MOUSE, NULL, g->panel == AM_PANEL_MOUSE);
        g->tool_o[T_JOY] = tool(g, g->tool_r[T_JOY], AOS_SYM_GAMEPAD_VARIANT, NULL, g->panel == AM_PANEL_JOY);
        g->tool_o[T_DISK] = tool(g, g->tool_r[T_DISK], NULL, "DF0:", false);
        /* the power and drive lights */
        g->led_pwr = box(s);
        g->led_df = box(s);
        for (int i = 0; i < 2; i++) {
            lv_obj_t *l = i ? g->led_df : g->led_pwr;
            lv_obj_set_size(l, 26, 10);
            lv_obj_set_style_radius(l, 3, 0);
            lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
        }
        g->status = label(s, "", aos_font_caption, AM_C_DIM);
        /* upright beside the toolbar; lying down under it */
        const rect_t *last = &g->tool_r[T_N - 1];
        int lx = g->w - 160, ly = g->tool_r[0].y + g->tool_r[0].h / 2 - 5;
        if (g->land && g->panel == AM_PANEL_KBD) {
            lx = 16;                                /* the empty band left of the picture */
            ly = 20;
        } else if (g->land) {
            lx = g->w - 130;
            ly = last->y + last->h + 4;
        }
        lv_obj_set_pos(g->led_pwr, lx, ly);
        lv_obj_set_pos(g->led_df, lx + 34, ly);
        lv_obj_set_pos(g->status, lx + 68, ly - 8);
        switch (g->panel) {
        case AM_PANEL_KBD:
            if (g->kb_r.w) g->kbd = am_kbd_new(s, g->kb_r.x, g->kb_r.y, g->kb_r.w, g->kb_r.h);
            break;
        case AM_PANEL_JOY:
            build_dpad(g);
            build_fire(g);
            break;
        default:
            build_touchpad(g);
            break;
        }
    }

    g->msg = label(s, "", aos_font_body, AM_C_TEXT);
    lv_label_set_long_mode(g->msg, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(g->msg, g->pic.w - 40);
    lv_obj_set_style_text_align(g->msg, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(g->msg, g->pic.x + 20, g->pic.y + g->pic.h / 2 - 60);
    lv_obj_add_flag(g->msg, LV_OBJ_FLAG_HIDDEN);

    g->lit_joy = g->lit_x = g->lit_btn = 0;
    g->shown_light = -2;
    status_show(g, true);
    for (int i = 0; i < FB_N; i++) g->fbr[i] = (fbrec_t){ 0 };
    g->redo = true;
    g->redraw = true;
}

static void show_msg(am_play_t *g, const char *text)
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
 * Fingers
 * ------------------------------------------------------------------------ */

static bool in_rect(rect_t r, int x, int y, int grow)
{
    return r.w > 0 && x >= r.x - grow && x < r.x + r.w + grow && y >= r.y - grow && y < r.y + r.h + grow;
}

static void open_menu(am_app_t *a, int tab);
static void panel_set(am_app_t *a, am_play_t *g, int panel);

static void mouse_release(am_play_t *g)
{
    for (int i = 0; i < AOS_TOUCH_MAX; i++) {
        g->fown[i] = OWN_NONE;
        g->fdrag[i] = false;
        g->fhold[i] = false;
    }
    g->ntrack = 0;
    g->two = false;
    g->tbtn = 0;
    g->tap_wait = false;
    g->clicks = 0;
    g->acc_x = g->acc_y = 0;
    g->t_joy = g->t_x = g->t_btn = 0;
    if (g->kbd) am_kbd_release(g->kbd);
}

static void touch_release(am_play_t *g)
{
    for (int i = 0; i < AOS_TOUCH_MAX; i++) g->fid[i] = 0;
    mouse_release(g);
}

static int claim(am_app_t *a, am_play_t *g, int x, int y)
{
    for (int t = 0; t < T_N; t++) {
        if (!in_rect(g->tool_r[t], x, y, 6)) continue;
        switch (t) {
        case T_MENU: open_menu(a, AM_TAB_MACHINE); break;
        case T_KBD: panel_set(a, g, g->panel == AM_PANEL_KBD ? AM_PANEL_NONE : AM_PANEL_KBD); break;
        case T_MOUSE: panel_set(a, g, g->panel == AM_PANEL_MOUSE ? AM_PANEL_NONE : AM_PANEL_MOUSE); break;
        case T_JOY: panel_set(a, g, g->panel == AM_PANEL_JOY ? AM_PANEL_NONE : AM_PANEL_JOY); break;
        default: open_menu(a, AM_TAB_DISKS); break;
        }
        return OWN_NONE;
    }
    if (g->kbd && am_kbd_owns(g->kbd, x + g->ox, y + g->oy)) return OWN_KBD;
    if (in_rect(g->pic, x, y, 0)) return OWN_PIC;
    if (in_rect(g->lbtn_r, x, y, 8)) return OWN_LBTN;
    if (in_rect(g->rbtn_r, x, y, 8)) return OWN_RBTN;
    if (in_rect(g->fire_r, x, y, 30)) return OWN_FIRE;
    for (int i = 0; i < 3; i++)
        if (in_rect(g->x_r[i], x, y, 6)) return OWN_X0 + i;
    if (in_rect(g->dpad_r, x, y, 60)) return OWN_DPAD;
    if (in_rect(g->pad_r, x, y, 0)) return OWN_PIC;
    return OWN_NONE;
}

static uint8_t dpad_dirs(am_play_t *g, int x, int y)
{
    rect_t r = g->dpad_r;
    int dx = x - (r.x + r.w / 2), dy = y - (r.y + r.h / 2);
    int dead = r.w * 10 / 100;
    if (dx * dx + dy * dy < dead * dead) return 0;
    int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    uint8_t b = 0;
    if (ax * 1000 > ay * 414) b |= dx < 0 ? AMIGA_JOY_LEFT : AMIGA_JOY_RIGHT;
    if (ay * 1000 > ax * 414) b |= dy < 0 ? AMIGA_JOY_UP : AMIGA_JOY_DOWN;
    return b;
}

/* motion on the glass to the Amiga's counts: across the picture's width
 * is across the shown part of the screen (a count a lores pixel), times
 * the speed */
static void track_move(am_play_t *g, int dx, int dy)
{
    static const int SPEED[5] = { 0, 160, 256, 384, 560 };
    int sp = SPEED[g->cfg.speed > 4 ? 4 : g->cfg.speed < 1 ? 1 : g->cfg.speed];
    int cx, cy, cw, ch;
    am_view_crop(&g->cfg, g->cfg.ntsc, &cx, &cy, &cw, &ch);
    int pw = g->pic.w > 0 ? g->pic.w : 640, ph = g->pic.h > 0 ? g->pic.h : 512;
    g->acc_x += dx * cw * sp / pw;
    g->acc_y += dy * ch * sp / ph;
    int mx = g->acc_x / 256, my = g->acc_y / 256;
    g->acc_x -= mx * 256;
    g->acc_y -= my * 256;
    if (mx || my) am_run_mouse(mx, my, g->btn_sent);
}

static bool touch_poll(am_app_t *a, am_play_t *g)
{
    aos_touch_point_t pts[AOS_TOUCH_MAX];
    aos_touch_points_n(pts, AOS_TOUCH_MAX);
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    uint8_t joy = 0, xk = 0, btn = 0;
    int tracking_first = -1;
    for (int i = 0; i < AOS_TOUCH_MAX; i++) {
        uint8_t id = pts[i].down ? pts[i].id : 0;
        int sx = (int)pts[i].x, sy = (int)pts[i].y;
        int x = sx - g->ox, y = sy - g->oy;
        if (id != g->fid[i]) {
            int was = g->fid[i] ? g->fown[i] : OWN_NONE;
            if (was == OWN_KBD && g->kbd) am_kbd_finger(g->kbd, i, sx, sy, false);
            if (was == OWN_PIC) {
                g->ntrack--;
                bool tap = !g->fmoved[i] && now - g->fdown[i] < TAP_MS;
                if (g->fdrag[i]) {
                    if (g->tbtn & 1) g->tbtn &= (uint8_t)~1;            /* the drag ends */
                    else if (tap) {
                        g->clicks = 2;                                  /* two taps: a double click */
                        g->click_t0 = now;
                    }
                } else if (g->fhold[i]) {
                    g->tbtn &= (uint8_t)~2;
                } else if (tap && !g->two) {
                    g->tap_wait = true;                                 /* a click, unless a touch follows */
                    g->tap_until = now + TAP_AGAIN_MS;
                }
                if (g->ntrack <= 0) {
                    g->ntrack = 0;
                    g->two = false;
                    g->tbtn &= (uint8_t)~2;
                }
                g->fdrag[i] = false;
                g->fhold[i] = false;
            }
            g->fid[i] = id;
            g->fown[i] = OWN_NONE;
            if (id) {
                g->rebuilt = false;
                int own = claim(a, g, x, y);
                if (!g->open || am_menu_is_open(a) || s_app != a) return false;
                if (g->rebuilt) {
                    g->fid[i] = id;
                    g->fown[i] = OWN_NONE;
                    return false;
                }
                g->fown[i] = own;
                if (own == OWN_KBD) am_kbd_finger(g->kbd, i, sx, sy, true);
                if (own == OWN_PIC) {
                    g->ntrack++;
                    g->fx[i] = g->sx[i] = x;
                    g->fy[i] = g->sy[i] = y;
                    g->fdown[i] = now;
                    g->fmoved[i] = false;
                    g->fdrag[i] = false;
                    g->fhold[i] = false;
                    if (g->ntrack >= 2) {
                        g->two = true;
                        g->tap_wait = false;
                        g->tbtn |= 2;               /* two fingers: the right button, held */
                    } else if (g->tap_wait && (int32_t)(now - g->tap_until) < 0) {
                        g->tap_wait = false;        /* tap, touch again: a drag (or a double click) */
                        g->fdrag[i] = true;
                    }
                }
            }
        }
        if (!id) continue;
        switch (g->fown[i]) {
        case OWN_DPAD: joy |= dpad_dirs(g, x, y); break;
        case OWN_FIRE: joy |= AMIGA_JOY_FIRE; break;
        case OWN_X0: case OWN_X1: case OWN_X2: xk |= (uint8_t)(1 << (g->fown[i] - OWN_X0)); break;
        case OWN_LBTN: btn |= 1; break;
        case OWN_RBTN: btn |= 2; break;
        case OWN_PIC: {
            int dx = x - g->fx[i], dy = y - g->fy[i];
            if (!g->fmoved[i] && (abs(x - g->sx[i]) > TAP_MOVE || abs(y - g->sy[i]) > TAP_MOVE)) {
                g->fmoved[i] = true;
                if (g->fdrag[i] && !(g->tbtn & 1)) {
                    /* the drag's press where the pointer was, before it moves */
                    g->tbtn |= 1;
                    g->btn_sent |= 1;
                    am_run_mouse(0, 0, g->btn_sent);
                }
            }
            /* the first finger that moves moves the pointer */
            if (g->fmoved[i] && (dx || dy) && tracking_first < 0) {
                track_move(g, dx, dy);
                tracking_first = i;
            }
            g->fx[i] = x;
            g->fy[i] = y;
            /* held still: the right button down (Workbench's menus: hold, slide, lift) */
            if (!g->fmoved[i] && !g->fdrag[i] && !g->fhold[i] && !g->two && g->ntrack == 1 &&
                now - g->fdown[i] >= HOLD_MS) {
                g->fhold[i] = true;
                g->tbtn |= 2;
            }
            break;
        }
        default: break;
        }
    }
    g->t_joy = joy;
    g->t_x = xk;
    g->t_btn = btn;
    return true;
}

/* ---------------------------------------------------------------------------
 * Keyboards, mice, gamepads
 * ------------------------------------------------------------------------ */

/* the real mouse, from LVGL's task */
static uint8_t hwmouse_cb(const aos_hwmouse_event_t *ev)
{
    am_app_t *a = s_app;
    am_play_t *g = a ? a->G : NULL;
    if (!g || !g->running || g->held) return 0;
    g->hm_btn = ev->buttons & 3;
    if (ev->dx || ev->dy) am_run_mouse(ev->dx, ev->dy, g->btn_sent | g->hm_btn);
    return AOS_HWMOUSE_ALL;
}

/* the real keyboard's characters: taken (the Amiga reads the keys held) */
static bool hwkbd_cb(uint32_t key, uint8_t mods)
{
    (void)key;
    (void)mods;
    am_app_t *a = s_app;
    return a && a->G && a->G->running && !a->G->held;
}

static void inputs_grab(bool on)
{
    aos_ui_hwkbd_handler(on ? hwkbd_cb : NULL);
    aos_ui_hwmouse_handler(on ? hwmouse_cb : NULL);
}

static bool hw_kbd_present(void)
{
#if defined(AOS_SIM) || defined(AOS_SIM_BUILTIN)
    if (getenv("AMIGA_SIM_KBD")) return true;
#endif
    char names[2][48];
    return aos_hal_usb_kbd_list(names, 2) > 0;
}

static void set_bit(uint32_t held[4], int code)
{
    if (code >= 0 && code < 128) held[code >> 5] |= 1u << (code & 31);
}

static void input_poll(am_app_t *a, am_play_t *g)
{
    uint32_t nowms = (uint32_t)aos_hal_uptime_ms();
    if (nowms - g->hw_ms > 1000) {
        g->hw_ms = nowms;
        bool hk = hw_kbd_present();
        if (hk != g->hw_kbd) {
            g->hw_kbd = hk;
            if (g->panel_user < 0 && panel_default(g) != g->panel) {
                mouse_release(g);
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
        open_menu(a, AM_TAB_MACHINE);
        return;
    }
    uint32_t held[4] = { 0 };
    bool km = false;
    uint8_t keys[16], mods = 0;
    int n = aos_hal_usb_kbd_held(keys, (int)sizeof keys, &mods);
    am_hwkbd_held(keys, n, mods, held, &km);
    if (km && !g->kmenu) {
        g->kmenu = true;
        open_menu(a, AM_TAB_MACHINE);
        return;
    }
    g->kmenu = km;
    if (g->kbd) {
        am_kbd_held(g->kbd, held);
        lv_area_t d;
        if (am_kbd_take_dirty(g->kbd, &d))
            pad_mark(g, (rect_t){ d.x1 - g->ox, d.y1 - g->oy, d.x2 - d.x1 + 1, d.y2 - d.y1 + 1 });
    }

    uint32_t h = g->pad.held;
    uint8_t joy = g->t_joy;
    if (h & AOS_PAD_UP) joy |= AMIGA_JOY_UP;
    if (h & AOS_PAD_DOWN) joy |= AMIGA_JOY_DOWN;
    if (h & AOS_PAD_LEFT) joy |= AMIGA_JOY_LEFT;
    if (h & AOS_PAD_RIGHT) joy |= AMIGA_JOY_RIGHT;
    if (h & AOS_PAD_A) joy |= AMIGA_JOY_FIRE;
    uint8_t xk = g->t_x, btn = g->t_btn | g->tbtn | g->hm_btn;
    if (h & AOS_PAD_B) xk |= 1;
    if (h & AOS_PAD_L) xk |= 2;
    if (h & AOS_PAD_R) xk |= 4;
    for (int i = 0; i < 3; i++) {
        if (!(xk & (1 << i))) continue;
        uint8_t k = g->cfg.btn[i];
        if (k == AM_ACT_FIRE2) joy |= AMIGA_JOY_FIRE2;
        else if (k == AM_ACT_LCLICK) btn |= 1;
        else if (k == AM_ACT_RCLICK) btn |= 2;
        else if (k < 0x68) set_bit(held, k);
    }
    /* a tap no touch followed: its click; and the clicks being played */
    uint32_t um = (uint32_t)aos_hal_uptime_ms();
    if (g->tap_wait && (int32_t)(um - g->tap_until) >= 0) {
        g->tap_wait = false;
        g->clicks = 1;
        g->click_t0 = um;
    }
    if (g->clicks) {
        uint32_t t = um - g->click_t0;
        int k = (int)(t / (2 * CLICK_MS));
        if (k >= g->clicks) g->clicks = 0;
        else if (t % (2 * CLICK_MS) < CLICK_MS) btn |= 1;
    }
    /* what changed goes to the machine */
    for (int w = 0; w < 4; w++) {
        uint32_t ch = held[w] ^ g->keys_sent[w];
        while (ch) {
            int b = __builtin_ctz(ch);
            ch &= ch - 1;
            am_run_key((uint8_t)(w * 32 + b), (held[w] >> b) & 1);
        }
        g->keys_sent[w] = held[w];
    }
    if (btn != g->btn_sent) {
        g->btn_sent = btn;
        am_run_mouse(0, 0, btn);
    }
    if (joy != g->joy_sent) {
        g->joy_sent = joy;
        am_run_joy(joy);
    }
    lit_update(g, g->t_joy, g->t_x, g->t_btn | (g->tbtn & 3));
}

/* everything let go: the menu opens, the app leaves the front */
static void inputs_none(am_play_t *g)
{
    for (int w = 0; w < 4; w++) {
        uint32_t ch = g->keys_sent[w];
        while (ch) {
            int b = __builtin_ctz(ch);
            ch &= ch - 1;
            am_run_key((uint8_t)(w * 32 + b), false);
        }
        g->keys_sent[w] = 0;
    }
    g->btn_sent = 0;
    g->hm_btn = 0;
    am_run_mouse(0, 0, 0);
    g->joy_sent = 0;
    am_run_joy(0);
    lit_update(g, 0, 0, 0);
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

static void copy_box(am_play_t *g, uint16_t *dst, const uint16_t *src, rect_t s, int rot)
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

static fbrec_t *fb_rec(am_play_t *g, uint16_t *fb)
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

static void flipper(void *arg)
{
    (void)arg;
    while (!F.quit) {
        if (!__atomic_load_n(&F.job, __ATOMIC_ACQUIRE)) {
            aos_hal_sleep_ms(1);
            continue;
        }
        am_play_t *g = F.g;
        uint64_t t0 = aos_hal_uptime_us();
        uint16_t *fb = aos_hal_display_back();
        uint64_t t1 = aos_hal_uptime_us();
        fbrec_t *r = fb ? fb_rec(g, fb) : NULL;
        uint32_t age = 0;
        bool ok = false;
        uint64_t t2 = t1, t3 = t1;
        /* only a buffer with nothing of LVGL's to bring in (present_flip()
         * does that): else this picture is not shown, and the next is
         * presented by LVGL */
        if (r && aos_hal_display_back_age(fb, &age, NULL) && age != UINT32_MAX && r->whole && !r->nd) {
            ok = aos_hal_display_blit_into_fit(fb, F.x, F.y, F.w, F.h, F.src, F.sw, F.sh, F.stride, false);
            t2 = aos_hal_uptime_us();
            if (ok) ok = aos_hal_display_flip(fb);
            t3 = aos_hal_uptime_us();
        }
        if (r && !ok) r->whole = false;
        F.ok = ok;
        F.back_us = (uint32_t)(t1 - t0);
        F.scale_us = (uint32_t)(t2 - t1);
        F.hand_us = (uint32_t)(t3 - t2);
        F.seen = false;
        __atomic_store_n(&F.job, 0, __ATOMIC_RELEASE);
    }
    F.alive = false;
}

/* Waits for the flipper's job, if one is under way, and counts it */
static void flip_wait(am_play_t *g)
{
    if (__atomic_load_n(&F.job, __ATOMIC_ACQUIRE)) {
        uint64_t t = aos_hal_uptime_us();
        for (int ms = 0; __atomic_load_n(&F.job, __ATOMIC_ACQUIRE) && ms < 500; ms++) aos_hal_sleep_ms(1);
        g->fwait_us += aos_hal_uptime_us() - t;
    }
    if (!F.seen && !__atomic_load_n(&F.job, __ATOMIC_ACQUIRE)) {
        F.seen = true;
        g->back_us += F.back_us;
        g->scale_us += F.scale_us;
        g->hand_us += F.hand_us;
        g->flip_us += F.back_us + F.scale_us + F.hand_us;
        if (F.ok) {
            g->flips++;
            g->by_flipper++;
        }
    }
}

static void flipper_stop(am_play_t *g)
{
    if (!F.alive) return;
    F.quit = true;
    for (int ms = 0; F.alive && ms < 1000; ms++) aos_hal_sleep_ms(1);
    if (F.alive) aos_hal_log(AM_TAG, "the flipper did not stop");
    else if (g) flip_wait(g);
    __atomic_store_n(&F.job, 0, __ATOMIC_RELEASE);
}

/* After a picture LVGL presented itself (present_flip() worked, so the
 * board flips): the second buffer and the thread, if there is memory */
static void flipper_start(am_play_t *g)
{
    if (F.alive) return;
    if (!g->img2) {
        g->img2 = am_psram(AM_PIC_PX * 2);
        if (!g->img2) return;               /* (one buffer: LVGL does it all, as before) */
        memcpy(g->img2, g->img, AM_PIC_PX * 2);
    }
    F.quit = false;
    F.job = 0;
    F.seen = true;
    F.ok = true;
    F.g = g;
    F.alive = true;
    if (!aos_hal_thread_start("amiga_flip", flipper, NULL, 8 * 1024, 4)) {
        F.alive = false;
        aos_hal_log(AM_TAG, "no flipper: LVGL scales the pictures");
    }
}

/* The picture in g->img to the flipper: true if it took it */
static bool flip_post(am_play_t *g)
{
    if (!F.alive || !g->img2 || g->held || g->redo || g->pad_refr || (g->over & AOS_UI_OVER_TOAST)) return false;
    flip_wait(g);
    if (!F.ok) {
        F.ok = true;
        return false;                       /* (the last one was not shown: LVGL does this one) */
    }
    for (int i = 0; i < FB_N; i++)
        if (g->fbr[i].fb && (!g->fbr[i].whole || g->fbr[i].nd)) return false;
    const uint16_t *src = g->img + g->ip.off;
    /* written back from the cache here, on core 1 (aos_hal_code_sync()'s
     * data half; its instruction half drops nothing that is code) */
    uint64_t t = aos_hal_uptime_us();
    aos_hal_code_sync((void *)src, (size_t)g->ip.stride * g->ip.h * 2);
    g->flip_us += aos_hal_uptime_us() - t;
    rect_t p = g->pic;
    F.src = src;
    F.x = p.x + g->ox;
    F.y = p.y + g->oy;
    F.w = p.w;
    F.h = p.h;
    F.sw = g->ip.w;
    F.sh = g->ip.h;
    F.stride = g->ip.stride;
    __atomic_store_n(&F.job, 1, __ATOMIC_RELEASE);
    return true;
}

static bool present_flip(am_play_t *g)
{
    flip_wait(g);
    uint64_t t = aos_hal_uptime_us();
    uint16_t *fb = aos_hal_display_back();
    g->back_us += aos_hal_uptime_us() - t;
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
        uint64_t t0 = aos_hal_uptime_us();
        lv_refr_now(NULL);
        g->refr_us += aos_hal_uptime_us() - t0;
    }
    int rot = aos_hal_display_get_rotation();
    rect_t p = g->pic;
    uint64_t t1 = aos_hal_uptime_us();
    bool scaled = aos_hal_display_blit_into_fit(fb, p.x + g->ox, p.y + g->oy, p.w, p.h, g->img + g->ip.off, g->ip.w,
                                                g->ip.h, g->ip.stride, false);
    g->scale_us += aos_hal_uptime_us() - t1;
    if (!scaled) return false;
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
    uint64_t t2 = aos_hal_uptime_us();
    bool flipped = aos_hal_display_flip(fb);
    g->hand_us += aos_hal_uptime_us() - t2;
    if (!flipped) {
        r->whole = false;
        return false;
    }
    g->flips++;
    return true;
}

/* The simulator: a canvas the size of the picture, scaled on the CPU. */
static void present_canvas(am_play_t *g)
{
    int fw = g->ip.w, fh = g->ip.h;
    int pw = g->pic.w, ph = g->pic.h;
    if (!g->cv || g->cv_w != pw || g->cv_h != ph) {
        if (g->cv) lv_obj_delete(g->cv);
        g->cv = NULL;
        free(g->cv_buf);
        g->cv_buf = am_psram((size_t)pw * ph * 2);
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
        const uint16_t *s = g->img + g->ip.off + (size_t)(y * fh / ph) * g->ip.stride;
        uint16_t *d = g->cv_buf + (size_t)y * pw;
        for (int x = 0; x < pw; x++) d[x] = s[x * fw / pw];
    }
    lv_obj_invalidate(g->cv);
}

static void present(am_play_t *g, bool new_frame)
{
    if (!g->img || !g->view) return;
    if (new_frame) {
        /* into the buffer the flipper is not reading (the one in g->img
         * may be in its hands); with one buffer, once it is done */
        uint16_t *dst = g->img2 ? g->img2 : g->img;
        if (!g->img2) flip_wait(g);
        uint64_t t = aos_hal_uptime_us();
        bool fresh = am_view_draw(g->view, g->cfg.ntsc, dst, &g->ip);
        g->draw_us += aos_hal_uptime_us() - t;
        if (!fresh && !g->redraw) return;           /* the same picture: nothing to show */
        if (fresh && dst != g->img) {
            g->img2 = g->img;
            g->img = dst;
        }
        g->have_frame = true;
    }
    if (!g->have_frame || !g->ip.w || !g->ip.h) return;
    if (flip_post(g)) {
        g->redraw = false;
        g->shown++;
        return;
    }
    uint64_t t = aos_hal_uptime_us();
    bool ok = !(g->over & AOS_UI_OVER_TOAST) && present_flip(g);
    if (!ok) {
        ok = aos_hal_display_blit_fit(g->pic.x + g->ox, g->pic.y + g->oy, g->pic.w, g->pic.h, g->img + g->ip.off,
                                      g->ip.w, g->ip.h, g->ip.stride, false);
        if (ok) {
            g->directs++;
            g->redo = true;
        } else {
            present_canvas(g);
        }
    }
    g->flip_us += aos_hal_uptime_us() - t;
    g->redraw = false;
    g->shown++;
    if (ok && g->flips && !F.alive && !g->held) flipper_start(g);
}

/* ---------------------------------------------------------------------------
 * The frame timer
 * ------------------------------------------------------------------------ */

static void gestures_block(am_play_t *g, bool on)
{
    if (g->blocked != on) {
        g->blocked = on;
        aos_ui_block_gestures(on);
    }
}

static void log_rates(am_play_t *g, uint32_t now)
{
    if (!g->log_ms) {
        g->log_ms = now;
        return;
    }
    uint32_t dt = now - g->log_ms;
    if (dt < 5000) return;
    /* a picture: drawn (the core's lines), then scaled and flipped (back()'s
     * wait for a free buffer in it); missed: frames made and never shown */
    double sh = g->shown ? (double)g->shown * 1000.0 : 1.0;
    aos_hal_log(AM_TAG, "shown %.1f/s (%dx%d into %dx%d, %.2f ms a picture, %.2f ms to flip it, %.2f of them waiting) | "
                "%u flips, %u direct, %u frames missed",
                (double)(g->shown * 1000.0f / dt), g->ip.w, g->ip.h, g->pic.w, g->pic.h, (double)g->draw_us / sh,
                (double)g->flip_us / sh, (double)g->back_us / sh, (unsigned)g->flips, (unsigned)g->directs,
                (unsigned)g->missed);
    /* the flip's parts (the PPA's scaling, the flip itself, LVGL's redraw
     * of what is over the picture, the rest: copies from the front buffer)
     * and the sprites' share of the drawing (the core's count) */
    uint64_t rp[2];
    amiga_render_profile(rp);
    aos_hal_log(AM_TAG, "a picture's flip: scaling %.2f ms, flip %.2f, LVGL %.2f, the rest %.2f | sprites %u%% of the drawing "
                "| %u by the flipper, LVGL waited %.2f ms for it", (double)g->scale_us / sh, (double)g->hand_us / sh,
                (double)g->refr_us / sh, (double)(g->flip_us - g->back_us - g->scale_us - g->hand_us - g->refr_us) / sh,
                rp[0] ? (unsigned)((rp[1] * 100 + rp[0] / 2) / rp[0]) : 0u, (unsigned)g->by_flipper,
                (double)g->fwait_us / sh);
    g->log_ms = now;
    g->shown = g->flips = g->directs = 0;
    g->draw_us = g->flip_us = g->back_us = 0;
    g->scale_us = g->hand_us = g->refr_us = 0;
    g->by_flipper = 0;
    g->fwait_us = 0;
    g->missed = 0;
}

static void geometry(am_app_t *a, am_play_t *g)
{
    g->w = lv_obj_get_width(a->root);
    g->h = lv_obj_get_height(a->root);
    lv_area_t rc;
    lv_obj_get_coords(a->root, &rc);
    g->ox = rc.x1;
    g->oy = rc.y1;
}

static void play_frame(am_app_t *a, am_play_t *g)
{
    am_run_state_t st = am_run_state();
    if (st == AM_RUN_ERROR && !g->failed) {
        g->failed = true;
        char t[400];
        snprintf(t, sizeof t, "%s\n\n%s\n\n%s", g->md.title, am_run_error(), _("Tocá para volver"));
        show_msg(g, t);
        gestures_block(g, false);
        inputs_grab(false);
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
        if (pressed) am_play_close(a);
        return;
    }
    if (st != AM_RUN_RUNNING) return;
    if (!g->running) {
        g->running = true;
        show_msg(g, NULL);
        am_recent_touch(&g->md);
        g->hz = aos_hal_display_refresh_request(g->cfg.ntsc ? 60 : 50);
        inputs_grab(true);
    }

    g->over = aos_ui_overlay();
    const char *cur = aos_ui_current_app();
    if (!cur || strcmp(cur, a->self->desc.id) != 0) g->over |= AOS_UI_OVER_NOT_FRONT;
    bool menu = am_menu_is_open(a);
    bool hold = (g->over & ~(uint32_t)AOS_UI_OVER_TOAST) != 0 || menu;
    if (g->over != g->over_prev) {
        flip_wait(g);                       /* (no flip of ours lands on what LVGL draws next) */
        g->over_prev = g->over;
    }
    if (hold != g->held) {
        flip_wait(g);
        g->held = hold;
        am_run_pause(hold);
        if (hold) {
            touch_release(g);
            inputs_none(g);
        }
        gestures_block(g, !hold);
        inputs_grab(!hold);
        g->redo = true;
    }
    if (menu) {
        am_menu_step(a);
        if (am_menu_is_open(a) && g->redraw && g->have_frame && !(g->over & ~(uint32_t)AOS_UI_OVER_TOAST))
            present(g, false);
        return;
    }
    if (hold) return;
    input_poll(a, g);
    if (!g->open || am_menu_is_open(a)) return;
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (now - g->st_ms > 100) {
        g->st_ms = now;
        am_run_status(&g->st);
        status_show(g, false);
        if (g->st.protect && !g->protect_shown) {
            g->protect_shown = true;
            char t[300];
            snprintf(t, sizeof t,
                     _("Este disco busca una pista protegida (sincronismo $%04X) que la imagen no tiene: pasa con "
                       "los discos sacados de WHDLoad o copiados sin la protección. Hace falta una copia fiel del "
                       "original, como un ADF extendido."),
                     (unsigned)g->st.protect);
            aos_ui_toast(t, 8000);
        }
    }
    uint32_t seq = g->seq;
    if (am_run_frame_ready(&g->seq)) {
        /* every second frame only, when the setting says, or when it says
         * automatic and the machine is behind (am_run.c) */
        bool half = g->cfg.skip == 2 || (g->cfg.skip == 1 && am_run_behind());
        if (half && (g->seq & 1) && seq) return;
        if (!half && seq && g->seq - seq > 1) g->missed += g->seq - seq - 1;
        present(g, true);
    } else if (g->redraw && g->have_frame) {
        present(g, false);
    }
    log_rates(g, now);
}

/* ---------------------------------------------------------------------------
 * From the app
 * ------------------------------------------------------------------------ */

static void open_menu(am_app_t *a, int tab)
{
    am_play_t *g = a->G;
    if (!g || !g->running || am_menu_is_open(a)) return;
    touch_release(g);
    inputs_none(g);
    am_run_pause(true);
    g->held = true;
    gestures_block(g, false);
    inputs_grab(false);
    am_menu_open(a, tab);
    layout(a, g);
    screen_build(a, g);
    aos_pad_reset(&g->pad, lv_tick_get());
}

static void panel_set(am_app_t *a, am_play_t *g, int panel)
{
    g->panel_user = panel;
    if (panel != AM_PANEL_KBD && panel != g->cfg.panel) {
        g->cfg.panel = (uint8_t)panel;                  /* remembered for this disk (or all) */
        am_cfg_save(g->md.key, &g->cfg, g->own);
    }
    mouse_release(g);
    inputs_none(g);
    g->rebuilt = true;
    layout(a, g);
    screen_build(a, g);
}

bool am_play_open(am_app_t *a, const am_media_t *md, bool resume)
{
    am_play_t *g = a->G;
    if (!g) {
        g = lv_malloc_zeroed(sizeof *g);
        if (!g) return false;
        a->G = g;
    }
    flipper_stop(NULL);
    uint16_t *keep_img = g->img, *keep_img2 = g->img2;
    am_view_t *keep_view = g->view;
    memset(g, 0, sizeof *g);
    g->img2 = keep_img2;
    g->img = keep_img ? keep_img : am_psram(AM_PIC_PX * 2);
    g->view = keep_view ? keep_view : am_view_new();
    if (!g->view || !g->img) return false;
    memset(g->img, 0, AM_PIC_PX * 2);
    g->md = *md;
    g->own = am_cfg_load(g->md.key, &g->cfg);
    am_view_config(g->view, &g->cfg);
    for (int i = 0; i < AOS_TOUCH_MAX; i++) g->fown[i] = OWN_NONE;
    g->panel_user = -1;
    g->hw_kbd = hw_kbd_present();
    g->hw_ms = (uint32_t)aos_hal_uptime_ms();
    g->open = true;
    s_app = a;

    g->scr = box(a->root);
    lv_obj_set_size(g->scr, LV_PCT(100), LV_PCT(100));
    lv_obj_update_layout(a->root);
    geometry(a, g);
    layout(a, g);
    screen_build(a, g);
    char t[200];
    snprintf(t, sizeof t, "%s\n%s", g->md.title, _("Cargando..."));
    show_msg(g, t);

    if (!am_run_start(&g->md, &g->cfg, resume)) {
        g->failed = true;
        snprintf(t, sizeof t, "%s\n\n%s\n\n%s", g->md.title, am_run_error(), _("Tocá para volver"));
        show_msg(g, t);
        return true;
    }
    aos_pad_reset(&g->pad, lv_tick_get());
    aos_hal_log(AM_TAG, "opening %s (%s%s%s)", g->md.title, g->md.path, g->md.entry[0] ? ": " : "", g->md.entry);
    gestures_block(g, true);
    return true;
}

void am_play_close(am_app_t *a)
{
    am_play_t *g = a->G;
    if (!g || !g->open) return;
    flipper_stop(g);                    /* (no picture of the game's flipped over what comes next) */
    am_menu_close(a);
    gestures_block(g, false);
    inputs_grab(false);
    am_run_stop(true);
    if (g->hz) aos_hal_display_refresh_request(0);
    g->hz = 0;
    if (g->kbd) am_kbd_free(g->kbd);
    g->kbd = NULL;
    if (g->scr) lv_obj_delete(g->scr);
    g->scr = NULL;
    g->cv = NULL;
    free(g->cv_buf);
    g->cv_buf = NULL;
    g->open = false;
    g->running = false;
    am_lib_show(a);
}

bool am_play_is_open(am_app_t *a) { return a->G && a->G->open; }

void am_play_restart(am_app_t *a, bool fresh_disk)
{
    am_play_t *g = a->G;
    if (!g || !g->open) return;
    am_run_stop(false);
    if (fresh_disk) {
        char p[AM_PATH_MAX];
        am_save_path(g->md.key, "st", p, sizeof p);
        remove(p);
        am_media_forget(&g->md);
    }
    g->running = false;
    g->failed = false;
    g->have_frame = false;
    g->seq = 0;
    am_view_config(g->view, &g->cfg);
    char t[200];
    snprintf(t, sizeof t, "%s\n%s", g->md.title, _("Cargando..."));
    show_msg(g, t);
    if (!am_run_start(&g->md, &g->cfg, false)) {
        g->failed = true;
        snprintf(t, sizeof t, "%s\n\n%s\n\n%s", g->md.title, am_run_error(), _("Tocá para volver"));
        show_msg(g, t);
    }
}

void am_play_resize(am_app_t *a)
{
    am_play_t *g = a->G;
    if (!g || !g->open) return;
    touch_release(g);
    geometry(a, g);
    layout(a, g);
    screen_build(a, g);
    if (!g->running && !g->failed) show_msg(g, _("Cargando..."));
    am_menu_resize(a);
}

bool am_play_back(am_app_t *a)
{
    am_play_t *g = a->G;
    if (!g || !g->open) return false;
    if (am_menu_is_open(a)) {
        am_menu_close(a);
        am_play_resume(a);
        return true;
    }
    if (g->failed || !g->running) {
        am_play_close(a);
        return true;
    }
    open_menu(a, AM_TAB_MACHINE);
    return true;
}

void am_play_destroy(am_app_t *a)
{
    am_play_t *g = a->G;
    if (!g) return;
    flipper_stop(g);
    if (g->open) {
        gestures_block(g, false);
        inputs_grab(false);
        am_run_stop(true);
        if (g->hz) aos_hal_display_refresh_request(0);
    }
    if (g->kbd) am_kbd_free(g->kbd);
    s_app = NULL;
    flipper_stop(g);
    free(g->cv_buf);
    free(g->img);
    free(g->img2);
    am_view_free(g->view);
    lv_free(g);
    a->G = NULL;
}

void am_play_tick(am_app_t *a)
{
    am_play_t *g = a->G;
    if (g && g->open) play_frame(a, g);
}

void am_play_resume(am_app_t *a)
{
    am_play_t *g = a->G;
    if (!g || !g->open) return;
    touch_release(g);
    layout(a, g);
    screen_build(a, g);
    g->held = false;
    am_run_pause(false);
    gestures_block(g, true);
    inputs_grab(true);
    aos_pad_reset(&g->pad, lv_tick_get());
}

void am_play_apply(am_app_t *a)
{
    am_play_t *g = a->G;
    if (!g || !g->open) return;
    am_view_config(g->view, &g->cfg);
    am_run_config(&g->cfg);
    g->panel_user = -1;
    layout(a, g);
    screen_build(a, g);
    am_menu_resize(a);
    /* the picture again from the last frame, with the new settings */
    flip_wait(g);                       /* (the flipper may be reading g->img) */
    if (g->running) am_view_draw(g->view, g->cfg.ntsc, g->img, &g->ip);
    g->redraw = true;
}

const am_media_t *am_play_media(am_app_t *a)
{
    return a->G && a->G->open ? &a->G->md : NULL;
}

am_cfg_t *am_play_cfg(am_app_t *a, bool **own)
{
    if (!a->G) return NULL;
    if (own) *own = &a->G->own;
    return &a->G->cfg;
}

void am_play_sheet_area(am_app_t *a, int *x, int *y, int *w, int *h)
{
    am_play_t *g = a->G;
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
