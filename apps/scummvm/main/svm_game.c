/*
 * P4OS - ScummVM: the game screen.
 *
 * The picture ScummVM makes (svm_api.h's frames) scaled to the screen by
 * the PPA into the panel's free buffer and flipped, as the Emulador
 * presents its consoles; a bar of buttons beside it (ScummVM's menu, the
 * keyboard, the right button, skip, quit); the keyboard on the screen when
 * the settings or the game want it; and below the picture, upright, a
 * trackpad.
 *
 * The pointer, three ways at once:
 * - the finger, read raw (aos_touch_points_n) on the picture and on the
 *   trackpad: on the picture a tap clicks where it lands, dragging moves
 *   the pointer without clicking (to read what is under it), holding still
 *   or a second finger is the right button; as a trackpad (the zone below,
 *   or the picture when the settings say so) the finger moves the pointer
 *   by how much it moves and a tap clicks where the pointer is;
 * - a USB or Bluetooth mouse (aos_ui_hwmouse_handler): over the picture
 *   its arrow is the game's pointer and its buttons and wheel the game's;
 *   over the bar it is a finger, as anywhere else in the system;
 * - a joystick (aos_pad.h): the d-pad or the stick move the pointer, A and
 *   B are the buttons, START ScummVM's menu, L Esc and R the keyboard.
 *
 * Everything here runs in LVGL's task, from the app's timer.
 */
#include "svm.h"

#include "aos_gesture.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_pad.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FB_N        3
#define DIRTY_N     8
#define LOG_MS      5000
#define CLICK_MS    70          /* a button held this long for a tap: engines that poll see it */
#define HOLD_MS     550         /* a still finger this long is the right button */
#define MOVE_PX     14          /* past this a finger is moving the pointer, not tapping */
#define TAP_MS      260         /* a trackpad tap */

/* ScummVM's key codes (common/keyboard.h) */
enum {
    K_BACKSPACE = 8, K_TAB = 9, K_RETURN = 13, K_ESCAPE = 27, K_DELETE = 127,
    K_UP = 273, K_DOWN = 274, K_RIGHT = 275, K_LEFT = 276, K_HOME = 278, K_END = 279,
    K_F1 = 282,
};

typedef struct { int x, y, w, h; } rect_t;

typedef struct {
    uint16_t *fb;
    bool whole;
    int nd;
    rect_t d[DIRTY_N];
} fbrec_t;

struct svm_play {
    svm_app_t *a;
    const svm_api_t *api;
    svm_game_t game;
    lv_obj_t *scr, *bar, *kb, *msg, *padzone;
    lv_obj_t *b_kb, *b_right, *b_quit;
    int W, H, ox, oy;
    bool land;
    rect_t pic, pad;
    int fw, fh;             /* the last frame's size: the coordinates of the input */
    bool overlay;

    /* presenting */
    fbrec_t fbr[FB_N];
    bool redo;
    lv_obj_t *cv;
    uint16_t *cv_buf;
    int cv_w, cv_h;
    uint16_t *sm_buf;
    size_t sm_cap;
    bool hooked;

    /* state */
    bool running, failed, closing;
    uint32_t over;
    bool held, blocked;
    char err[400];

    /* the finger */
    uint8_t tid;
    int zone;               /* 1 the picture, 2 the trackpad */
    bool rel;               /* this finger moves the pointer by how much it moves */
    float x0, y0, lx, ly, accx, accy;
    uint32_t t0;
    bool moved, consumed;
    bool right_armed;
    uint8_t up_type;
    uint32_t up_at;

    /* the joystick */
    aos_pad_t joy;
    float pax, pay;
    uint32_t pad_last, dir_since;

    /* the mouse */
    uint8_t mbtn;

    /* the keyboard */
    bool kb_on;
    int kb_user;            /* -1: the settings decide; else shown or not, by the button */
    bool hw_kbd, wants_text;
    uint32_t hw_ms;
    uint16_t fkeys;

    uint32_t quit_ms, t_open;
    uint32_t log_ms, shown, flips, directs;
};

static svm_play_t *s_cur;      /* for the mouse's and the keyboard's handlers */

static void layout(svm_play_t *g);
static void game_close(svm_app_t *a);

/* ---------------------------------------------------------------------------
 * Input to the game
 * ------------------------------------------------------------------------ */

static void post(svm_play_t *g, uint8_t type, int x, int y)
{
    svm_event_t e = { 0 };
    e.type = type;
    e.x = (int16_t)x;
    e.y = (int16_t)y;
    g->api->post(&e);
}

static void post_key(svm_play_t *g, uint16_t key, uint16_t ascii, uint8_t mods)
{
    svm_event_t e = { 0 };
    e.type = SVM_EV_KEYDOWN;
    e.key = key;
    e.ascii = ascii;
    e.mods = mods;
    g->api->post(&e);
    e.type = SVM_EV_KEYUP;
    g->api->post(&e);
}

/* a pending button release, sent CLICK_MS after its press */
static void up_flush(svm_play_t *g)
{
    if (g->up_type) {
        post(g, g->up_type, 0, 0);
        g->up_type = 0;
    }
}

static void click(svm_play_t *g, bool right)
{
    up_flush(g);
    if (g->right_armed) {
        right = true;
        g->right_armed = false;
        if (g->b_right) lv_obj_set_style_bg_color(g->b_right, lv_color_hex(0x2C2C3A), 0);
    }
    post(g, right ? SVM_EV_RDOWN : SVM_EV_LDOWN, 0, 0);
    g->up_type = right ? SVM_EV_RUP : SVM_EV_LUP;
    g->up_at = (uint32_t)aos_hal_uptime_ms() + CLICK_MS;
}

static bool inside(rect_t r, int x, int y)
{
    return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

/* a point of the screen (the root's coordinates) in the frame's */
static void to_frame(svm_play_t *g, float x, float y, int *fx, int *fy)
{
    int px = (int)((x - g->pic.x) * g->fw / (g->pic.w ? g->pic.w : 1));
    int py = (int)((y - g->pic.y) * g->fh / (g->pic.h ? g->pic.h : 1));
    *fx = px < 0 ? 0 : px >= g->fw ? g->fw - 1 : px;
    *fy = py < 0 ? 0 : py >= g->fh ? g->fh - 1 : py;
}

static void move_rel(svm_play_t *g, float dx, float dy)
{
    g->accx += dx;
    g->accy += dy;
    int ix = (int)g->accx, iy = (int)g->accy;
    if (!ix && !iy) return;
    g->accx -= ix;
    g->accy -= iy;
    post(g, SVM_EV_MOVE_REL, ix, iy);
}

/* ---- the finger ---- */

static void touch_poll(svm_play_t *g)
{
    aos_touch_point_t pts[AOS_TOUCH_MAX];
    aos_touch_points_n(pts, AOS_TOUCH_MAX);
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    const aos_touch_point_t *mine = NULL;
    int others = 0;
    for (int i = 0; i < AOS_TOUCH_MAX; i++) {
        if (!pts[i].down) continue;
        if (g->tid && pts[i].id == g->tid) mine = &pts[i];
        else others++;
    }

    if (g->tid && !mine) {
        /* the finger went up */
        if (!g->consumed) {
            if (!g->rel && !g->moved) click(g, false);
            else if (g->rel && !g->moved && now - g->t0 < TAP_MS) click(g, false);
        }
        g->tid = 0;
    }
    if (!g->tid) {
        /* a new finger, on the picture or the trackpad */
        for (int i = 0; i < AOS_TOUCH_MAX; i++) {
            if (!pts[i].down) continue;
            float x = pts[i].x - g->ox, y = pts[i].y - g->oy;
            int zone = inside(g->pic, (int)x, (int)y) ? 1 : (g->pad.w && inside(g->pad, (int)x, (int)y)) ? 2 : 0;
            if (!zone) continue;
            /* a finger already down when the game came up is not ours */
            if (pts[i].t_down < g->t_open) continue;
            g->tid = pts[i].id;
            g->zone = zone;
            g->rel = zone == 2 || svm_set.ptr == SVM_PTR_PAD;
            g->x0 = g->lx = x;
            g->y0 = g->ly = y;
            g->t0 = now;
            g->moved = g->consumed = false;
            g->accx = g->accy = 0;
            if (!g->rel) {
                int fx, fy;
                to_frame(g, x, y, &fx, &fy);
                post(g, SVM_EV_MOVE, fx, fy);
            }
            return;
        }
        return;
    }

    float x = mine->x - g->ox, y = mine->y - g->oy;
    float ddx = x - g->x0, ddy = y - g->y0;
    if (!g->moved && ddx * ddx + ddy * ddy > MOVE_PX * MOVE_PX) g->moved = true;
    if (g->moved && (x != g->lx || y != g->ly)) {
        if (g->rel) {
            float k = (float)g->fw / (g->pic.w ? g->pic.w : 1) * (0.5f + svm_set.speed * 0.15f);
            move_rel(g, (x - g->lx) * k, (y - g->ly) * k);
        } else {
            int fx, fy;
            to_frame(g, x, y, &fx, &fy);
            post(g, SVM_EV_MOVE, fx, fy);
        }
    }
    g->lx = x;
    g->ly = y;
    if (g->consumed) return;
    /* a second finger, or one held still: the right button */
    if (others > 0 || (!g->moved && now - g->t0 >= HOLD_MS)) {
        g->consumed = true;
        click(g, true);
    }
}

/* ---- the mouse ---- */

static uint8_t mouse_cb(const aos_hwmouse_event_t *ev)
{
    svm_play_t *g = s_cur;
    if (!g || !g->running || g->held || g->failed) return 0;
    int x = ev->x - g->ox, y = ev->y - g->oy;
    if (!inside(g->pic, x, y) && !g->mbtn) return 0;     /* over the bar: a finger */
    int fx, fy;
    to_frame(g, (float)x, (float)y, &fx, &fy);
    post(g, SVM_EV_MOVE, fx, fy);
    static const uint8_t DOWN[3] = { SVM_EV_LDOWN, SVM_EV_RDOWN, SVM_EV_MDOWN };
    static const uint8_t UP[3] = { SVM_EV_LUP, SVM_EV_RUP, SVM_EV_MUP };
    for (int b = 0; b < 3; b++) {
        if (ev->pressed & (1u << b)) {
            up_flush(g);
            post(g, DOWN[b], 0, 0);
        }
        if (ev->released & (1u << b)) post(g, UP[b], 0, 0);
    }
    g->mbtn = ev->buttons & 7;
    if (ev->wheel) post(g, SVM_EV_WHEEL, 0, ev->wheel);
    return AOS_HWMOUSE_ALL;
}

/* ---- the keyboard ---- */

static bool kbd_cb(uint32_t key, uint8_t mods)
{
    svm_play_t *g = s_cur;
    if (!g || !g->running || g->failed) return false;
    uint8_t m = 0;
    if (mods & 0x11) m |= SVM_MOD_CTRL;
    if (mods & 0x22) m |= SVM_MOD_SHIFT;
    if (mods & 0x44) m |= SVM_MOD_ALT;
    switch (key) {
    case AOS_KEY_UP:        post_key(g, K_UP, 0, m); return true;
    case AOS_KEY_DOWN:      post_key(g, K_DOWN, 0, m); return true;
    case AOS_KEY_LEFT:      post_key(g, K_LEFT, 0, m); return true;
    case AOS_KEY_RIGHT:     post_key(g, K_RIGHT, 0, m); return true;
    case AOS_KEY_ESC:       post_key(g, K_ESCAPE, 27, m); return true;
    case AOS_KEY_DEL:       post_key(g, K_DELETE, 127, m); return true;
    case AOS_KEY_BACKSPACE: post_key(g, K_BACKSPACE, 8, m); return true;
    case AOS_KEY_ENTER:     post_key(g, K_RETURN, 13, m); return true;
    case AOS_KEY_NEXT:      post_key(g, K_TAB, 9, m); return true;
    case AOS_KEY_PREV:      post_key(g, K_TAB, 9, m | SVM_MOD_SHIFT); return true;
    case AOS_KEY_HOME:      post_key(g, K_HOME, 0, m); return true;
    case AOS_KEY_END:       post_key(g, K_END, 0, m); return true;
    default: break;
    }
    if (key >= AOS_KEY_CONSUMER) return false;
    if (key >= 32 && key < 256) {
        uint16_t code = (uint16_t)key;
        if (key >= 'A' && key <= 'Z') {
            code = (uint16_t)(key - 'A' + 'a');
            m |= SVM_MOD_SHIFT;
        } else if (key >= 128) {
            code = 0;           /* no key code: the character alone (ñ, á) */
        }
        post_key(g, code, (uint16_t)key, m);
        return true;
    }
    return false;
}

/* the function keys, which the keyboard's events do not carry: from the
 * keys held (HID usages 0x3A..0x45 are F1..F12) */
static void fkeys_poll(svm_play_t *g)
{
    uint8_t u[8], mods = 0;
    int n = aos_hal_usb_kbd_held(u, 8, &mods);
    uint16_t now = 0;
    for (int i = 0; i < n; i++)
        if (u[i] >= 0x3A && u[i] <= 0x45) now |= (uint16_t)(1u << (u[i] - 0x3A));
    uint16_t went = now & ~g->fkeys;
    g->fkeys = now;
    for (int i = 0; i < 12; i++)
        if (went & (1u << i)) post_key(g, (uint16_t)(K_F1 + i), 0, (mods & 0x11) ? SVM_MOD_CTRL : 0);
}

static bool kbd_present(void)
{
    char names[2][48];
    return aos_hal_usb_kbd_list(names, 2) > 0;
}

static void osk_key(void *arg, uint16_t key, uint16_t ascii, uint8_t mods)
{
    svm_play_t *g = arg;
    if (g->running) post_key(g, key, ascii, mods);
}

/* ---- the joystick ---- */

static void pad_poll(svm_play_t *g)
{
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    aos_pad_update(&g->joy, now);
    aos_pad_t *p = &g->joy;
    uint32_t dt = now - g->pad_last;
    g->pad_last = now;
    if (dt > 100) dt = 100;
    if (!p->connected) return;
    if (aos_pad_pressed(p, AOS_PAD_A)) { up_flush(g); post(g, SVM_EV_LDOWN, 0, 0); }
    if (p->released & AOS_PAD_A) post(g, SVM_EV_LUP, 0, 0);
    if (aos_pad_pressed(p, AOS_PAD_B)) { up_flush(g); post(g, SVM_EV_RDOWN, 0, 0); }
    if (p->released & AOS_PAD_B) post(g, SVM_EV_RUP, 0, 0);
    if (aos_pad_pressed(p, AOS_PAD_START)) post(g, SVM_EV_MENU, 0, 0);
    if (aos_pad_pressed(p, AOS_PAD_L)) post_key(g, K_ESCAPE, 27, 0);
    if (aos_pad_pressed(p, AOS_PAD_R)) {
        g->kb_user = g->kb_on ? 0 : 1;
        layout(g);
    }
    /* the pointer: game pixels a second, faster the longer a direction is held */
    float vx = 0, vy = 0;
    if (p->analog && (p->x || p->y)) {
        vx = p->x / 32767.0f;
        vy = p->y / 32767.0f;
        if (fabsf(vx) < 0.12f) vx = 0;
        if (fabsf(vy) < 0.12f) vy = 0;
    } else {
        if (aos_pad_held(p, AOS_PAD_LEFT)) vx = -1;
        if (aos_pad_held(p, AOS_PAD_RIGHT)) vx = 1;
        if (aos_pad_held(p, AOS_PAD_UP)) vy = -1;
        if (aos_pad_held(p, AOS_PAD_DOWN)) vy = 1;
    }
    if (vx == 0 && vy == 0) {
        g->dir_since = 0;
        return;
    }
    if (!g->dir_since) g->dir_since = now;
    float speed = (30.0f + svm_set.speed * 22.0f) * (now - g->dir_since > 500 ? 2.0f : 1.0f);
    move_rel(g, vx * speed * dt / 1000.0f, vy * speed * dt / 1000.0f);
}

/* ---------------------------------------------------------------------------
 * Presenting (as apps/emulador/main/em_game.c)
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

static void copy_box(svm_play_t *g, uint16_t *dst, const uint16_t *src, rect_t s, int rot)
{
    s.x += g->ox;
    s.y += g->oy;
    rect_t p = to_panel(s, rot);
    if (p.x < 0) { p.w += p.x; p.x = 0; }
    if (p.y < 0) { p.h += p.y; p.y = 0; }
    if (p.x + p.w > AOS_PANEL_W) p.w = AOS_PANEL_W - p.x;
    if (p.y + p.h > AOS_PANEL_H) p.h = AOS_PANEL_H - p.y;
    if (p.w <= 0 || p.h <= 0) return;
    for (int y = 0; y < p.h; y++) {
        size_t o = (size_t)(p.y + y) * AOS_PANEL_W + p.x;
        memcpy(dst + o, src + o, (size_t)p.w * 2);
    }
}

static fbrec_t *fb_rec(svm_play_t *g, uint16_t *fb)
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

/* what LVGL redrew outside the picture (a button pressed, the keyboard)
 * goes into every buffer before it is shown */
static void mark(svm_play_t *g, rect_t r)
{
    for (int i = 0; i < FB_N; i++) {
        fbrec_t *f = &g->fbr[i];
        if (!f->whole) continue;
        if (f->nd < DIRTY_N) {
            f->d[f->nd++] = r;
        } else {
            f->whole = false;
            f->nd = 0;
        }
    }
}

static void invalidate_cb(lv_event_t *e)
{
    svm_play_t *g = lv_event_get_user_data(e);
    const lv_area_t *ar = lv_event_get_param(e);
    if (!g || !ar) return;
    rect_t r = { ar->x1 - g->ox, ar->y1 - g->oy, ar->x2 - ar->x1 + 1, ar->y2 - ar->y1 + 1 };
    mark(g, r);
}

static bool present_flip(svm_play_t *g, const uint16_t *f, int fw, int fh, int stride)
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
    if (!r->whole || r->nd) lv_refr_now(NULL);
    int rot = aos_hal_display_get_rotation();
    rect_t p = g->pic;
    if (!aos_hal_display_blit_into_fit(fb, p.x + g->ox, p.y + g->oy, p.w, p.h, f, fw, fh, stride, false)) return false;
    const uint16_t *front = NULL;
    int sw, sh;
    if (!r->whole || r->nd) {
        if (!aos_hal_display_fb(&front, &sw, &sh)) front = NULL;
    }
    if (!r->whole && front) {
        copy_box(g, fb, front, (rect_t){ 0, 0, g->W, p.y }, rot);
        copy_box(g, fb, front, (rect_t){ 0, p.y + p.h, g->W, g->H - p.y - p.h }, rot);
        copy_box(g, fb, front, (rect_t){ 0, p.y, p.x, p.h }, rot);
        copy_box(g, fb, front, (rect_t){ p.x + p.w, p.y, g->W - p.x - p.w, p.h }, rot);
        r->whole = true;
        r->nd = 0;
    } else if (front && r->nd) {
        for (int i = 0; i < r->nd; i++) copy_box(g, fb, front, r->d[i], rot);
        r->nd = 0;
    }
    if (!aos_hal_display_flip(fb)) {
        r->whole = false;
        return false;
    }
    g->flips++;
    return true;
}

/* the simulator: a canvas the size of the picture, scaled on the CPU */
static void present_canvas(svm_play_t *g, const uint16_t *f, int fw, int fh, int stride)
{
    int pw = g->pic.w, ph = g->pic.h;
    if (!g->cv || g->cv_w != pw || g->cv_h != ph) {
        if (g->cv) lv_obj_delete(g->cv);
        g->cv = NULL;
        free(g->cv_buf);
        g->cv_buf = svm_psram((size_t)pw * ph * 2);
        if (!g->cv_buf) return;
        g->cv_w = pw;
        g->cv_h = ph;
        g->cv = lv_canvas_create(g->scr);
        lv_canvas_set_buffer(g->cv, g->cv_buf, pw, ph, LV_COLOR_FORMAT_RGB565);
        lv_obj_set_pos(g->cv, g->pic.x, g->pic.y);
        lv_obj_remove_flag(g->cv, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_move_to_index(g->cv, 0);
    }
    for (int y = 0; y < ph; y++) {
        const uint16_t *s = f + (size_t)(y * fh / ph) * stride;
        uint16_t *d = g->cv_buf + (size_t)y * pw;
        for (int x = 0; x < pw; x++) d[x] = s[x * fw / pw];
    }
    lv_obj_invalidate(g->cv);
}

/* smoothing: the frame at twice its size, each new pixel the mean of its
 * neighbours; the PPA scales that the rest of the way */
static inline uint16_t mix2(uint16_t a, uint16_t b)
{
    return (uint16_t)(((a & 0xF7DE) >> 1) + ((b & 0xF7DE) >> 1));
}

static const uint16_t *smooth2x(svm_play_t *g, const uint16_t *f, int w, int h, int stride)
{
    size_t need = (size_t)w * h * 4;
    if (need > g->sm_cap) {
        free(g->sm_buf);
        g->sm_buf = svm_psram(need * 2);
        g->sm_cap = g->sm_buf ? need : 0;
        if (!g->sm_buf) return NULL;
    }
    int ow = w * 2;
    for (int y = 0; y < h; y++) {
        const uint16_t *s0 = f + (size_t)y * stride;
        const uint16_t *s1 = y + 1 < h ? s0 + stride : s0;
        uint16_t *d0 = g->sm_buf + (size_t)(y * 2) * ow;
        uint16_t *d1 = d0 + ow;
        for (int x = 0; x < w; x++) {
            uint16_t a = s0[x], b = x + 1 < w ? s0[x + 1] : a;
            uint16_t c = s1[x], d = x + 1 < w ? s1[x + 1] : c;
            uint16_t ab = mix2(a, b), ac = mix2(a, c);
            d0[x * 2] = a;
            d0[x * 2 + 1] = ab;
            d1[x * 2] = ac;
            d1[x * 2 + 1] = mix2(ab, mix2(c, d));
        }
    }
    return g->sm_buf;
}

static void push_frame(svm_play_t *g)
{
    svm_frame_t f;
    if (!g->api->frame_take(&f)) return;
    if (f.w != g->fw || f.h != g->fh) {
        g->fw = f.w;
        g->fh = f.h;
        layout(g);
        aos_hal_log(SVM_TAG, "picture %dx%d -> %dx%d at %d,%d", f.w, f.h, g->pic.w, g->pic.h, g->pic.x, g->pic.y);
    }
    g->overlay = f.overlay;
    const uint16_t *src = f.px;
    int w = f.w, h = f.h, stride = f.stride;
    if (svm_set.smooth) {
        const uint16_t *s = smooth2x(g, f.px, f.w, f.h, f.stride);
        if (s) {
            src = s;
            w *= 2;
            h *= 2;
            stride = w;
        }
    }
    bool ok = !(g->over & AOS_UI_OVER_TOAST) && present_flip(g, src, w, h, stride);
    if (!ok) {
        ok = aos_hal_display_blit_fit(g->pic.x + g->ox, g->pic.y + g->oy, g->pic.w, g->pic.h, src, w, h, stride, false);
        if (ok) {
            g->directs++;
            g->redo = true;
        } else {
            present_canvas(g, src, w, h, stride);
        }
    }
    g->api->frame_release();
    g->shown++;
}

/* ---------------------------------------------------------------------------
 * The screen
 * ------------------------------------------------------------------------ */

static rect_t fit(svm_play_t *g, int ax, int ay, int aw, int ah)
{
    int fw = g->fw > 0 ? g->fw : 320, fh = g->fh > 0 ? g->fh : 200;
    rect_t r;
    if (svm_set.scale == SVM_SCALE_INT) {
        int k = aw / fw < ah / fh ? aw / fw : ah / fh;
        if (k < 1) k = 1;
        r.w = fw * k;
        r.h = fh * k;
        if (r.w > aw || r.h > ah) {
            /* smaller than the picture: fill instead */
            float s = (float)aw / fw < (float)ah / fh ? (float)aw / fw : (float)ah / fh;
            r.w = (int)(fw * s);
            r.h = (int)(fh * s);
        }
    } else {
        /* 320x200 and 640x400 were shown 4:3 */
        float dh = (svm_set.aspect && fw * 10 == fh * 16) ? fh * 1.2f : (float)fh;
        float s = (float)aw / fw < (float)ah / dh ? (float)aw / fw : (float)ah / dh;
        r.w = (int)(fw * s);
        r.h = (int)(dh * s);
    }
    r.w &= ~1;
    r.h &= ~1;
    r.x = ax + (aw - r.w) / 2;
    r.y = ay + (ah - r.h) / 2;
    return r;
}

static void style_btn(lv_obj_t *b)
{
    lv_obj_set_style_bg_color(b, lv_color_hex(0x2C2C3A), 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x4A4A60), LV_STATE_PRESSED);
    lv_obj_set_style_radius(b, 18, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_all(b, 4, 0);
}

static lv_obj_t *bar_btn(svm_play_t *g, const char *sym, const char *text, int w, int h, lv_event_cb_t cb)
{
    lv_obj_t *b = lv_button_create(g->bar);
    lv_obj_set_size(b, w, h);
    style_btn(b);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(b, 2, 0);
    lv_obj_t *i = lv_label_create(b);
    lv_label_set_text(i, sym);
    lv_obj_set_style_text_font(i, aos_font_body, 0);
    lv_obj_set_style_text_color(i, lv_color_hex(0xFFFFFF), 0);
    lv_obj_t *t = lv_label_create(b);
    lv_label_set_text(t, text);
    lv_obj_set_style_text_font(t, aos_font_tiny, 0);
    lv_obj_set_style_text_color(t, lv_color_hex(0xC7C7CC), 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, g);
    return b;
}

static void menu_cb(lv_event_t *e)
{
    svm_play_t *g = lv_event_get_user_data(e);
    if (g->running) post(g, SVM_EV_MENU, 0, 0);
}

static void kb_cb(lv_event_t *e)
{
    svm_play_t *g = lv_event_get_user_data(e);
    g->kb_user = g->kb_on ? 0 : 1;
    layout(g);
}

static void right_cb(lv_event_t *e)
{
    svm_play_t *g = lv_event_get_user_data(e);
    g->right_armed = !g->right_armed;
    lv_obj_set_style_bg_color(g->b_right, lv_color_hex(g->right_armed ? 0x0A84FF : 0x2C2C3A), 0);
}

static void skip_cb(lv_event_t *e)
{
    svm_play_t *g = lv_event_get_user_data(e);
    if (g->running) post_key(g, K_ESCAPE, 27, 0);
}

static void quit_cb(lv_event_t *e)
{
    svm_play_t *g = lv_event_get_user_data(e);
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (g->quit_ms && now - g->quit_ms < 3000) {
        g->closing = true;
        return;
    }
    g->quit_ms = now;
    aos_ui_toast(_("Tocá de nuevo para salir del juego (lo que no guardaste se pierde)"), 2500);
}

static bool kb_wanted(svm_play_t *g)
{
    if (g->kb_user >= 0) return g->kb_user != 0;
    switch (svm_set.kb) {
    case SVM_KB_ALWAYS: return true;
    case SVM_KB_NOHW:   return !g->hw_kbd;
    case SVM_KB_NEVER:  return false;
    default:            return g->wants_text && !g->hw_kbd;
    }
}

static void layout(svm_play_t *g)
{
    svm_app_t *a = g->a;
    lv_obj_update_layout(a->root);
    lv_area_t rc;
    lv_obj_get_coords(a->root, &rc);
    g->ox = rc.x1;
    g->oy = rc.y1;
    g->W = lv_obj_get_width(a->root);
    g->H = lv_obj_get_height(a->root);
    g->land = g->W > g->H;
    g->kb_on = kb_wanted(g);

    if (g->cv) {
        lv_obj_delete(g->cv);
        g->cv = NULL;
    }
    if (g->bar) lv_obj_delete(g->bar);
    if (g->kb) lv_obj_delete(g->kb);
    if (g->padzone) lv_obj_delete(g->padzone);
    g->bar = g->kb = g->padzone = NULL;
    g->pad = (rect_t){ 0 };

    int W = g->W, H = g->H;
    rect_t barr, kbr = { 0 };
    if (!g->land) {
        int barh = 104, kbh = g->kb_on ? 380 : 0;
        int room = H - barh - kbh - (g->kb_on ? 0 : 180);
        g->pic = fit(g, 0, 0, W, room);
        g->pic.y = 0;
        barr = (rect_t){ 0, g->pic.h, W, barh };
        if (g->kb_on) kbr = (rect_t){ 0, barr.y + barh, W, kbh };
        int py = barr.y + barh + kbh;
        if (H - py >= 140) g->pad = (rect_t){ 16, py + 12, W - 32, H - py - 28 };
    } else {
        int barw = 124, kbh = g->kb_on ? 300 : 0;
        g->pic = fit(g, 0, 0, W - barw, H - kbh);
        barr = (rect_t){ W - barw, 0, barw, H };
        if (g->kb_on) kbr = (rect_t){ 0, H - kbh, W - barw, kbh };
    }

    g->bar = lv_obj_create(g->scr);
    lv_obj_remove_style_all(g->bar);
    lv_obj_set_pos(g->bar, barr.x, barr.y);
    lv_obj_set_size(g->bar, barr.w, barr.h);
    lv_obj_remove_flag(g->bar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(g->bar, g->land ? LV_FLEX_FLOW_COLUMN : LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(g->bar, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    int bw = g->land ? barr.w - 16 : (barr.w - 6 * 10) / 5;
    int bh = g->land ? (barr.h - 6 * 10) / 5 : barr.h - 16;
    bar_btn(g, LV_SYMBOL_LIST, _("Menú"), bw, bh, menu_cb);
    g->b_kb = bar_btn(g, LV_SYMBOL_KEYBOARD, _("Teclado"), bw, bh, kb_cb);
    g->b_right = bar_btn(g, LV_SYMBOL_EDIT, _("Derecho"), bw, bh, right_cb);
    bar_btn(g, LV_SYMBOL_NEXT, _("Saltar"), bw, bh, skip_cb);
    g->b_quit = bar_btn(g, LV_SYMBOL_CLOSE, _("Salir"), bw, bh, quit_cb);
    if (g->kb_on) lv_obj_set_style_bg_color(g->b_kb, lv_color_hex(0x0A84FF), 0);
    if (g->right_armed) lv_obj_set_style_bg_color(g->b_right, lv_color_hex(0x0A84FF), 0);

    if (g->kb_on) {
        g->kb = svm_kb_create(g->scr, kbr.w, kbr.h, osk_key, g);
        if (g->kb) lv_obj_set_pos(g->kb, kbr.x, kbr.y);
    }
    if (g->pad.w) {
        g->padzone = lv_obj_create(g->scr);
        lv_obj_remove_style_all(g->padzone);
        lv_obj_set_pos(g->padzone, g->pad.x, g->pad.y);
        lv_obj_set_size(g->padzone, g->pad.w, g->pad.h);
        lv_obj_remove_flag(g->padzone, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(g->padzone, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_radius(g->padzone, 28, 0);
        lv_obj_set_style_border_width(g->padzone, 2, 0);
        lv_obj_set_style_border_color(g->padzone, lv_color_hex(0x2C2C3A), 0);
        lv_obj_set_style_bg_color(g->padzone, lv_color_hex(0x101018), 0);
        lv_obj_set_style_bg_opa(g->padzone, LV_OPA_COVER, 0);
        lv_obj_t *t = lv_label_create(g->padzone);
        lv_obj_set_width(t, g->pad.w - 60);
        lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_font(t, aos_font_small, 0);
        lv_obj_set_style_text_color(t, lv_color_hex(0x5A5A6E), 0);
        lv_obj_set_style_text_line_space(t, 6, 0);
        lv_label_set_text(t, _("Panel táctil\n\nMové el puntero y tocá para hacer clic.\n"
                               "Dos dedos o mantener apretado: botón derecho."));
        lv_obj_center(t);
    }
    if (g->msg) lv_obj_set_pos(g->msg, g->pic.x, g->pic.y), lv_obj_set_size(g->msg, g->pic.w, g->pic.h);
    for (int i = 0; i < FB_N; i++) g->fbr[i] = (fbrec_t){ 0 };
    g->redo = true;
}

static void show_msg(svm_play_t *g, const char *text)
{
    if (!text) {
        if (g->msg) lv_obj_delete(g->msg);
        g->msg = NULL;
        return;
    }
    if (!g->msg) {
        g->msg = lv_label_create(g->scr);
        lv_label_set_long_mode(g->msg, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(g->msg, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_font(g->msg, aos_font_body, 0);
        lv_obj_set_style_text_color(g->msg, lv_color_hex(0xFFFFFF), 0);
        lv_obj_set_style_bg_color(g->msg, lv_color_hex(0x000000), 0);
        lv_obj_set_style_bg_opa(g->msg, LV_OPA_COVER, 0);
        lv_obj_set_style_pad_top(g->msg, g->pic.h / 3, 0);
        lv_obj_set_style_pad_hor(g->msg, 24, 0);
    }
    lv_obj_set_pos(g->msg, g->pic.x, g->pic.y);
    lv_obj_set_size(g->msg, g->pic.w, g->pic.h);
    lv_label_set_text(g->msg, text);
}

/* ---------------------------------------------------------------------------
 * Opening and closing
 * ------------------------------------------------------------------------ */

bool svm_game_open(svm_app_t *a, const svm_game_t *game)
{
    svm_play_t *g = calloc(1, sizeof *g);
    if (!g) return false;
    a->G = g;
    a->scr = SVM_SCR_GAME;
    g->a = a;
    g->game = *game;
    g->fw = 320;
    g->fh = 200;
    g->kb_user = -1;
    g->hw_kbd = kbd_present();
    lv_obj_clean(a->root);
    g->scr = lv_obj_create(a->root);
    lv_obj_remove_style_all(g->scr);
    lv_obj_set_size(g->scr, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(g->scr, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(g->scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(g->scr, LV_OBJ_FLAG_SCROLLABLE);
    layout(g);
    char t[200];
    snprintf(t, sizeof t, _("Abriendo %s..."), g->game.desc);
    show_msg(g, t);
    lv_refr_now(NULL);

    char err[160];
    g->api = svm_mod_open(g->game.engine, err, sizeof err);
    if (!g->api) {
        g->failed = true;
        snprintf(g->err, sizeof g->err, "%s\n\n%s\n\n%s", g->game.desc, err, _("Tocá para volver"));
        show_msg(g, g->err);
        return true;
    }
    svm_opts_t o;
    memset(&o, 0, sizeof o);
    o.rate = 22050;
    o.subtitles = svm_set.subs;
    o.speech = svm_set.speech;
    o.music_volume = o.sfx_volume = o.speech_volume = svm_set.volume * 255 / 10;
    o.talkspeed = 60;
    snprintf(o.music, sizeof o.music, "%s", svm_set.music == 1 ? "pcspk" : svm_set.music == 2 ? "null" : "adlib");
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log(SVM_TAG, "starting %s (%s, %s) | internal %u B, psram %u B", g->game.target, g->game.engine,
                g->game.folder, (unsigned)hi, (unsigned)hp);
    if (!g->api->start(svm_ini(), g->game.target, &o)) {
        g->failed = true;
        snprintf(g->err, sizeof g->err, "%s\n\n%s\n\n%s", g->game.desc, _("No se pudo arrancar ScummVM"),
                 _("Tocá para volver"));
        show_msg(g, g->err);
        return true;
    }
    g->running = true;
    s_cur = g;
    aos_ui_hwmouse_handler(mouse_cb);
    aos_ui_hwkbd_handler(kbd_cb);
    lv_display_add_event_cb(lv_display_get_default(), invalidate_cb, LV_EVENT_INVALIDATE_AREA, g);
    g->hooked = true;
    aos_pad_reset(&g->joy, (uint32_t)aos_hal_uptime_ms());
    g->pad_last = (uint32_t)aos_hal_uptime_ms();
    g->log_ms = (uint32_t)aos_hal_uptime_ms();
    g->t0 = g->t_open = g->log_ms;
    return true;
}

static void gestures_block(svm_play_t *g, bool on)
{
    if (g->blocked != on) {
        g->blocked = on;
        aos_ui_block_gestures(on);
    }
}

/* ends the game and lets ScummVM go; false: it did not end in time */
static bool game_end(svm_play_t *g)
{
    if (s_cur == g) {
        aos_ui_hwmouse_handler(NULL);
        aos_ui_hwkbd_handler(NULL);
        s_cur = NULL;
    }
    if (g->hooked) {
        lv_display_remove_event_cb_with_user_data(lv_display_get_default(), invalidate_cb, g);
        g->hooked = false;
    }
    gestures_block(g, false);
    bool ok = true;
    if (g->api) {
        ok = g->api->shutdown(5000);
        if (ok) svm_mod_close();
        else aos_hal_log(SVM_TAG, "ScummVM did not stop: its module stays loaded");
        g->api = NULL;
    }
    g->running = false;
    return ok;
}

void svm_game_destroy(svm_app_t *a)
{
    svm_play_t *g = a->G;
    if (!g) return;
    game_end(g);
    free(g->cv_buf);
    free(g->sm_buf);
    lv_obj_clean(a->root);
    free(g);
    a->G = NULL;
}

static void game_close(svm_app_t *a)
{
    svm_game_destroy(a);
    svm_lib_show(a);
}

bool svm_game_back(svm_app_t *a)
{
    svm_play_t *g = a->G;
    if (!g) return false;
    if (g->failed || !g->running) {
        game_close(a);
        return true;
    }
    post(g, SVM_EV_MENU, 0, 0);
    return true;
}

void svm_game_resize(svm_app_t *a)
{
    svm_play_t *g = a->G;
    if (!g) return;
    layout(g);
    if (g->msg) show_msg(g, lv_label_get_text(g->msg));
}

static void log_rates(svm_play_t *g, uint32_t now)
{
    uint32_t dt = now - g->log_ms;
    if (dt < LOG_MS) return;
    char s[80] = "";
    if (g->api) g->api->stats(s, sizeof s);
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log(SVM_TAG, "%s: %.1f fps shown (%s) | %u flips, %u direct | psram %u B free",
                g->game.target, (double)(g->shown * 1000.0f / dt), s, (unsigned)g->flips, (unsigned)g->directs,
                (unsigned)hp);
    g->log_ms = now;
    g->shown = g->flips = g->directs = 0;
}

void svm_game_tick(svm_app_t *a)
{
    svm_play_t *g = a->G;
    if (!g) return;
    uint32_t now = (uint32_t)aos_hal_uptime_ms();

    if (g->failed) {
        /* a tap (a finger that lands after the message) or A goes back */
        aos_touch_point_t pts[AOS_TOUCH_MAX];
        bool down = aos_touch_points_n(pts, AOS_TOUCH_MAX) > 0;
        aos_pad_update(&g->joy, now);
        if ((down && !g->tid && now - g->t0 > 600) || aos_pad_pressed(&g->joy, AOS_PAD_A | AOS_PAD_START)) {
            game_close(a);
            return;
        }
        g->tid = down ? 1 : 0;
        return;
    }
    if (g->closing) {
        game_close(a);
        return;
    }
    if (!g->running) return;

    int st = g->api->state();
    if (st == SVM_ST_ENDED || st == SVM_ST_FAILED) {
        const char *e = g->api->error();
        if (st == SVM_ST_FAILED) {
            snprintf(g->err, sizeof g->err, "%s\n\n%s\n\n%s", g->game.desc,
                     e && e[0] ? e : _("ScummVM se detuvo"), _("Tocá para volver"));
        }
        bool failed = st == SVM_ST_FAILED;
        if (!game_end(g)) failed = true;
        if (failed) {
            g->failed = true;
            g->t0 = now;
            g->tid = 1;
            show_msg(g, g->err);
        } else {
            game_close(a);
        }
        return;
    }

    g->over = aos_ui_overlay();
    const char *cur = aos_ui_current_app();
    if (!cur || strcmp(cur, a->self->desc.id) != 0) g->over |= AOS_UI_OVER_NOT_FRONT;
    bool hold = (g->over & ~(uint32_t)AOS_UI_OVER_TOAST) != 0;
    if (hold != g->held) {
        g->held = hold;
        g->api->pause(hold);
        if (hold) {
            up_flush(g);
            g->tid = 0;
        }
        gestures_block(g, !hold);
        g->redo = true;
    }
    if (hold) return;
    if (!g->blocked) gestures_block(g, true);

    /* the keyboard: what the settings, the game and the keyboards plugged in say */
    if (now - g->hw_ms > 1000) {
        g->hw_ms = now;
        bool hw = kbd_present();
        if (hw != g->hw_kbd) {
            g->hw_kbd = hw;
            g->kb_user = -1;
        }
    }
    bool wt = g->api->wants_text();
    if (wt != g->wants_text) {
        g->wants_text = wt;
        g->kb_user = -1;
    }
    if (kb_wanted(g) != g->kb_on) layout(g);

    if (g->up_type && (int32_t)(now - g->up_at) >= 0) up_flush(g);
    touch_poll(g);
    pad_poll(g);
    fkeys_poll(g);

    uint32_t before = g->shown;
    push_frame(g);
    if (g->shown != before && g->msg) show_msg(g, NULL);
    log_rates(g, now);
}
