/*
 * P4OS - Parejas: find the pairs (a memory game; the folder and the id keep
 * its working name, memotest).
 *
 * Cards face down on the table; two are turned over at a time and, if they
 * show the same picture, they stay up. Boards from 4 x 3 to 6 x 6, five
 * themes painted by the game itself (mt_art.c), and four ways to play: alone
 * against the clock or counting tries, two people taking turns on the same
 * screen, or against the board, whose memory is as good as the level says.
 *
 * Every card on the table is an lv_image of a picture rendered once at the
 * card's size (with its resting shadow); a card that is moving borrows one of
 * a handful of "slots", an image redrawn every frame by mt_warp() with the
 * card turned in perspective and lifted off its shadow. The game is a state
 * machine driven by a single 30 ms timer, which also moves the deal, the
 * shakes, the wave of the win and the confetti, reads the gamepad and feeds
 * the sound.
 *
 * Both orientations: a turn of the screen rebuilds the interface from the
 * game's state, which lives apart from the objects; the clock does not stop
 * for it, a pause does.
 *
 * Gamepad (docs/GAMEPAD.md): the d-pad walks a frame over the cards, A turns
 * one over, START pauses; the menus are walked with the d-pad and A, B goes
 * back. The phone's Mando page plays the same, as one more pad.
 */
#include "aos_app.h"
#include "aos_theme.h"
#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_ui.h"
#include "aos_pad.h"
#include "aos_pad_menu.h"
#include "aos_icon_ops.h"

#include "mt_gfx.h"
#include "mt_art.h"
#include "mt_snd.h"

#include <math.h>
#include <stdio.h>
#include <string.h>


#define MAX_CARDS   36
#define SLOTS       6
#define PREVIEW     5

#define FLIP_MS     340
#define POP_MS      420
#define DEAL_MS     330
#define DEAL_STEP   45
#define LOOK_MS     800         /* two cards up that are not a pair: time to look */
#define SHAKE_MS    260

#define C_P1        0x0A84FF
#define C_P2        0xFF9F0A

enum { MODE_TIME = 0, MODE_MOVES, MODE_DUO, MODE_BOT, MODES };
enum { C_DOWN = 0, C_UP, C_DONE };
enum { ST_IDLE = 0, ST_PLAY, ST_JUDGE, ST_OVER };
enum { A_NONE = 0, A_FLIP, A_POP };
enum { OV_NONE = 0, OV_PAUSE, OV_END };
enum { LEVELS = 4 };

static const uint8_t SIZE_A[6] = { 4, 4, 5, 6, 6, 6 };
static const uint8_t SIZE_B[6] = { 3, 4, 4, 4, 5, 6 };
#define SIZES 6

static const char *const MODE_NAME[MODES] = {
    N_("Contra reloj"), N_("Por intentos"), N_("Dos jugadores"), N_("Contra la placa"),
};
static const char *const LEVEL_NAME[LEVELS] = {
    N_("Distraída"), N_("Atenta"), N_("Memoriosa"), N_("Infalible"),
};
/* what the board keeps of a card it sees, and what it loses each turn */
static const float LEARN[LEVELS]  = { 0.35f, 0.6f, 0.85f, 1.0f };
static const float FORGET[LEVELS] = { 0.22f, 0.09f, 0.03f, 0.0f };

/* -------------------------------------------------------------------------- */
/* State                                                                       */

typedef struct {
    int cw, ch;             /* the card */
    int m;                  /* margin of the still images (their shadow) */
    int M;                  /* margin of the moving ones */
    mt_img_t slot[SLOTS];
    lv_obj_t *slot_obj[SLOTS];
    int8_t   slot_owner[SLOTS];
    int      nslots;
} geom_t;

typedef struct {
    lv_obj_t *img;          /* the still picture */
    lv_obj_t *token;        /* who took it (two players) */
    int       x, y;         /* the card's top left, in the parent */
    const mt_img_t *shown;  /* what img shows */
    const mt_img_t *from, *to;
    uint8_t   anim;
    int8_t    slot;
    uint32_t  t0;
    uint16_t  dur;
    int16_t   tx, ty;       /* the translation the image has now */
    int16_t   tok_ty;       /* and the token's */
} card_view_t;

typedef struct {
    uint8_t sym, state, owner, seen;
} card_t;

typedef struct {
    float x, y, vx, vy, ph, vph;
    uint32_t col;
    uint8_t w, h;
} bit_t;

/* Few, so that each one's box can be invalidated by itself: LVGL keeps 32
 * dirty areas a frame and repaints the whole screen past that, which on the
 * board is the results' dim and panel and every card, every frame. */
#define BITS 24

typedef struct {
    /* settings */
    int  mode, size, theme, level;
    bool sound;

    /* records */
    int32_t best_ms[SIZES], best_moves[SIZES];
    int32_t stars[SIZES];           /* 2 bits each: time, tries, against the board */

    /* the game */
    bool    in_game;
    int     A, B, n;
    card_t  c[MAX_CARDS];
    uint8_t syms[MT_SYMS];          /* which pictures this game uses */
    int     state;
    int     pick[2], npick;
    int     turn;
    int     pairs[2];
    int     moves;
    int     found;
    int     streak;
    uint32_t t_start, t_end, t_pause, judge_at;
    bool    judge_match;
    bool    shaking;
    uint32_t shake_t0;
    int     result_stars;
    bool    record;
    int8_t  mem[MAX_CARDS];
    int     bot_step;
    int     bot_plan[2];
    uint32_t bot_at;

    /* the table */
    geom_t      g;
    card_view_t v[MAX_CARDS];
    mt_img_t    face[MT_SYMS];
    bool        face_ok[MT_SYMS];
    mt_img_t    back;
    lv_obj_t   *board;
    int         cols, rows;
    uint32_t    deal_t0;
    bool        dealing;
    uint32_t    wave_t0;
    bool        waving;
    int         cur;
    bool        cur_shown;
    lv_obj_t   *cursor, *bot_cursor;

    /* the interface */
    lv_obj_t  *root;
    int32_t    W, H;
    bool       land;
    lv_obj_t  *page;
    lv_obj_t  *box[3], *box_cap[3], *box_val[3];
    lv_obj_t  *msg;
    lv_obj_t  *pause_btn;
    int        overlay;
    lv_obj_t  *ov;
    lv_obj_t  *ov_star[3];
    int        ov_scale[3];         /* what each star was last set to */
    uint32_t   ov_t0;
    int        ov_stars_shown;
    lv_obj_t  *confetti;
    bit_t      bits[BITS];
    uint32_t   confetti_t0;
    bool       confetti_on;
    uint32_t   end_at;              /* when the results panel comes up */
    char       last_clock[16];

    /* the menu */
    lv_obj_t  *m_mode[MODES], *m_level[LEVELS], *m_size[SIZES], *m_theme[MT_THEMES];
    lv_obj_t  *m_size_star[SIZES][3];
    lv_obj_t  *m_level_cap;
    lv_obj_t  *m_desc;
    lv_obj_t  *m_record;
    lv_obj_t  *m_play;
    geom_t      pg;
    card_view_t pv[PREVIEW];
    mt_img_t    p_img[PREVIEW + 1];  /* the back and a few faces */
    mt_img_t    thumb[MT_THEMES];
    uint32_t    p_next;
    int         p_theme;

    mt_img_t  star_img[2];          /* small: lit, unlit */
    mt_img_t  star_big[2];

    aos_pad_t      pad;
    aos_pad_menu_t pm;
    lv_timer_t    *timer;
    uint32_t       rng;
    bool           pending_button;

    /* what a frame costs, logged every few seconds */
    uint32_t       perf_t0, perf_frames, perf_us, perf_max_us;
} mt_state_t;

static mt_state_t s_mt;
#define S s_mt

static void ui_build(void);
static void board_layout_and_build(void);
static void hud_update(void);
static void overlay_close(void);
static void pause_open(void);
static void end_open(void);
static void menu_refresh(void);
static void game_start(void);
static void go_menu(void);

/* -------------------------------------------------------------------------- */
/* Little things                                                               */

static uint32_t rnd(void)
{
    uint32_t x = S.rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    S.rng = x;
    return x;
}

static float frand(void)
{
    return (float)(rnd() & 0xFFFFFF) / 16777216.0f;
}

static uint32_t now_ms(void)
{
    return lv_tick_get();
}

static float ease_io(float t)
{
    if (t <= 0) return 0;
    if (t >= 1) return 1;
    return t < 0.5f ? 2 * t * t : 1 - 2 * (1 - t) * (1 - t);
}

static float ease_out(float t)
{
    if (t <= 0) return 0;
    if (t >= 1) return 1;
    float u = 1 - t;
    return 1 - u * u * u;
}

static lv_obj_t *box_obj(lv_obj_t *parent, int x, int y, int w, int h, lv_color_t bg, int radius)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, bg, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static lv_obj_t *label(lv_obj_t *parent, const char *text, const lv_font_t *font, lv_color_t color)
{
    lv_obj_t *l = aos_label(parent, text, font, color);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

static lv_obj_t *button(lv_obj_t *parent, const char *text, int x, int y, int w, int h,
                        lv_color_t bg, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = box_obj(parent, x, y, w, h, bg, h / 2 < 28 ? h / 2 : 28);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x48484A), LV_STATE_PRESSED);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    if (text) {
        lv_obj_t *l = label(b, text, aos_font_body, AOS_C_TEXT);
        lv_obj_set_width(l, w - 16);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_center(l);
    }
    return b;
}

static void fmt_time(char *buf, size_t n, uint32_t ms)
{
    uint32_t s = ms / 1000;
    snprintf(buf, n, "%u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
}

static uint32_t player_color(int p)
{
    return p ? C_P2 : C_P1;
}

/* -------------------------------------------------------------------------- */
/* Preferences                                                                 */

static int32_t pref_i(const char *k, int32_t def, int32_t lo, int32_t hi)
{
    int32_t v = 0;
    if (aos_hal_pref_get_i32(k, &v) && v >= lo && v <= hi) {
        return v;
    }
    return def;
}

static void prefs_load(void)
{
    S.mode = pref_i("mt_mode", MODE_TIME, 0, MODES - 1);
    S.size = pref_i("mt_size", 0, 0, SIZES - 1);
    S.theme = pref_i("mt_theme", 0, 0, MT_THEMES - 1);
    S.level = pref_i("mt_level", 1, 0, LEVELS - 1);
    S.sound = pref_i("mt_snd", 1, 0, 1) != 0;
    char k[16];
    for (int i = 0; i < SIZES; i++) {
        snprintf(k, sizeof k, "mt_bt%d", i);
        S.best_ms[i] = pref_i(k, 0, 0, 0x7FFFFFFF);
        snprintf(k, sizeof k, "mt_bm%d", i);
        S.best_moves[i] = pref_i(k, 0, 0, 9999);
        snprintf(k, sizeof k, "mt_st%d", i);
        S.stars[i] = pref_i(k, 0, 0, 63);
    }
}

static void prefs_save_settings(void)
{
    aos_hal_pref_set_i32("mt_mode", S.mode);
    aos_hal_pref_set_i32("mt_size", S.size);
    aos_hal_pref_set_i32("mt_theme", S.theme);
    aos_hal_pref_set_i32("mt_level", S.level);
    aos_hal_pref_set_i32("mt_snd", S.sound ? 1 : 0);
}

/* the stars kept for a board, in the mode's two bits (none for two players) */
static int stars_of(int size, int mode)
{
    int sh = mode == MODE_TIME ? 0 : mode == MODE_MOVES ? 2 : mode == MODE_BOT ? 4 : -1;
    return sh < 0 ? 0 : (S.stars[size] >> sh) & 3;
}

static void stars_set(int size, int mode, int n)
{
    int sh = mode == MODE_TIME ? 0 : mode == MODE_MOVES ? 2 : mode == MODE_BOT ? 4 : -1;
    if (sh < 0 || n <= stars_of(size, mode)) return;
    S.stars[size] = (S.stars[size] & ~(3 << sh)) | (n << sh);
    char k[16];
    snprintf(k, sizeof k, "mt_st%d", size);
    aos_hal_pref_set_i32(k, S.stars[size]);
}

/* -------------------------------------------------------------------------- */
/* Moving cards: the slots and the flip                                        */

static void geom_free(geom_t *g)
{
    for (int i = 0; i < SLOTS; i++) {
        mt_img_free(&g->slot[i]);
        g->slot_obj[i] = NULL;
        g->slot_owner[i] = -1;
    }
    g->nslots = 0;
}

/* The slots' images and objects; the objects go in 'parent', over the cards. */
static void geom_slots(geom_t *g, lv_obj_t *parent, int n)
{
    for (int i = 0; i < n && i < SLOTS; i++) {
        if (!g->slot[i].data && !mt_img_alloc(&g->slot[i], g->cw + 2 * g->M, g->ch + 2 * g->M)) {
            break;
        }
        lv_obj_t *o = lv_image_create(parent);
        lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
        g->slot_obj[i] = o;
        g->slot_owner[i] = -1;
        g->nslots = i + 1;
    }
}

static void view_release(geom_t *g, card_view_t *v)
{
    if (v->slot >= 0) {
        lv_obj_add_flag(g->slot_obj[v->slot], LV_OBJ_FLAG_HIDDEN);
        g->slot_owner[v->slot] = -1;
        v->slot = -1;
    }
    if (v->img) {
        lv_obj_remove_flag(v->img, LV_OBJ_FLAG_HIDDEN);
    }
    v->anim = A_NONE;
}

static void view_show(card_view_t *v, const mt_img_t *im)
{
    v->shown = im;
    if (v->img && im && im->data) {
        lv_image_set_src(v->img, &im->dsc);
    }
}

/* A style set to the value it already has still invalidates the object (and,
 * on the board, a frame of a whole board of them costs dearly): the
 * translation is only set when it changes. */
static void view_translate(card_view_t *v, int tx, int ty)
{
    if (!v->img) return;
    if (tx != v->tx) {
        lv_obj_set_style_translate_x(v->img, tx, 0);
        v->tx = (int16_t)tx;
    }
    if (ty != v->ty) {
        lv_obj_set_style_translate_y(v->img, ty, 0);
        v->ty = (int16_t)ty;
    }
}

/* Starts an animation of a card: a flip from what it shows to 'to', or a
 * pop (it jumps and lands) of what it shows. Without a free slot the card
 * changes at once: a game must never wait for a picture. */
static void view_animate(geom_t *g, card_view_t *v, int idx, int kind, const mt_img_t *to)
{
    if (v->anim != A_NONE) {
        view_show(v, v->to);
        view_release(g, v);
    }
    int s = -1;
    for (int i = 0; i < g->nslots; i++) {
        if (g->slot_owner[i] < 0) {
            s = i;
            break;
        }
    }
    v->from = v->shown;
    v->to = kind == A_FLIP ? to : v->shown;
    if (s < 0 || !v->from || !v->to) {
        view_show(v, v->to);
        return;
    }
    g->slot_owner[s] = (int8_t)idx;
    v->slot = (int8_t)s;
    v->anim = (uint8_t)kind;
    v->t0 = now_ms();
    v->dur = kind == A_FLIP ? FLIP_MS : POP_MS;
    lv_obj_t *o = g->slot_obj[s];
    lv_obj_set_pos(o, v->x - g->M, v->y - g->M);
    lv_image_set_src(o, &g->slot[s].dsc);
    lv_obj_move_foreground(o);
}

/* One frame of a moving card. True while it moves. */
static bool view_step(geom_t *g, card_view_t *v, uint32_t now)
{
    if (v->anim == A_NONE || v->slot < 0) {
        return false;
    }
    float t = (float)(int32_t)(now - v->t0) / (float)v->dur;
    if (t >= 1) {
        view_show(v, v->to);
        view_release(g, v);
        return false;
    }
    if (t < 0) t = 0;
    mt_img_t *dst = &g->slot[v->slot];
    if (v->anim == A_FLIP) {
        float e = ease_io(t);
        float th = e * 3.14159265f;
        float lift = sinf(th);
        mt_warp(dst, v->from, v->to, g->m, g->cw, g->ch, th, lift, 1.0f + 0.09f * lift,
                1.0f - 0.25f * lift);
    } else {
        float k = sinf(t * 3.14159265f);
        float bounce = k * (1.0f - 0.35f * t);
        mt_warp(dst, v->to, v->to, g->m, g->cw, g->ch, 0, bounce * 0.8f, 1.0f + 0.13f * bounce,
                1.0f);
    }
    /* same picture, new pixels: only the area is redrawn */
    lv_obj_t *o = g->slot_obj[v->slot];
    lv_obj_invalidate(o);
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
        if (v->img) lv_obj_add_flag(v->img, LV_OBJ_FLAG_HIDDEN);
    }
    return true;
}

/* -------------------------------------------------------------------------- */
/* Pictures                                                                    */

static const mt_img_t *face_of(int i)
{
    int sym = S.c[i].sym;
    if (!S.face_ok[sym]) {
        S.face_ok[sym] = mt_art_card(&S.face[sym], S.g.cw, S.g.ch, S.g.m, S.theme, S.syms[sym]);
    }
    return S.face_ok[sym] ? &S.face[sym] : &S.back;
}

/* One face per frame before the deal: on the board a face is tens of
 * milliseconds, and drawing them while the cards fly would make the deal
 * stutter. The deal waits for the last one (a fraction of a second with the
 * table empty). True when they are all there. */
static bool faces_render_one(void)
{
    if (!S.in_game) return true;
    for (int s = 0; s < S.n / 2; s++) {
        if (!S.face_ok[s] && !S.face[s].data) {
            S.face_ok[s] = mt_art_card(&S.face[s], S.g.cw, S.g.ch, S.g.m, S.theme, S.syms[s]);
            /* without memory for it the card shows its back: the deal goes on */
            return !S.face_ok[s];
        }
    }
    return true;
}

static void board_images_free(void)
{
    for (int i = 0; i < MT_SYMS; i++) {
        mt_img_free(&S.face[i]);
        S.face_ok[i] = false;
    }
    mt_img_free(&S.back);
    geom_free(&S.g);
}

static void menu_images_free(void)
{
    for (int i = 0; i <= PREVIEW; i++) mt_img_free(&S.p_img[i]);
    for (int i = 0; i < MT_THEMES; i++) mt_img_free(&S.thumb[i]);
    for (int i = 0; i < 2; i++) {
        mt_img_free(&S.star_img[i]);
        mt_img_free(&S.star_big[i]);
    }
    geom_free(&S.pg);
}

static bool star_make(mt_img_t *im, int size, bool lit)
{
    if (im->data) return true;
    mt_cv_t c;
    if (!mt_cv_init(&c, size, size)) return false;
    mt_art_star(&c, lit);
    bool ok = mt_img_alloc(im, size, size);
    if (ok) mt_img_from_cv(im, &c);
    mt_cv_free(&c);
    return ok;
}

/* -------------------------------------------------------------------------- */
/* The board on screen                                                         */

static void cell_of(int i, int *col, int *row)
{
    int lx = i % S.A, ly = i / S.A;
    if (S.land) {
        *col = lx;
        *row = ly;
    } else {
        *col = ly;
        *row = lx;
    }
}

static int index_at(int col, int row)
{
    if (col < 0 || row < 0 || col >= S.cols || row >= S.rows) return -1;
    return S.land ? row * S.A + col : col * S.A + row;
}

static void cursor_place(void)
{
    if (!S.cursor) return;
    if (!S.cur_shown || S.state == ST_OVER || S.overlay != OV_NONE) {
        lv_obj_add_flag(S.cursor, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    card_view_t *v = &S.v[S.cur];
    int p = S.g.cw / 18 + 6;
    lv_obj_set_pos(S.cursor, v->x - p, v->y - p);
    lv_obj_set_size(S.cursor, S.g.cw + 2 * p, S.g.ch + 2 * p);
    uint32_t c = S.mode == MODE_DUO ? player_color(S.turn) : 0xFFFFFF;
    lv_obj_set_style_border_color(S.cursor, lv_color_hex(c), 0);
    lv_obj_remove_flag(S.cursor, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(S.cursor);
}

static void bot_cursor_place(int i)
{
    if (!S.bot_cursor) return;
    if (i < 0) {
        lv_obj_add_flag(S.bot_cursor, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    card_view_t *v = &S.v[i];
    int p = S.g.cw / 18 + 6;
    lv_obj_set_pos(S.bot_cursor, v->x - p, v->y - p);
    lv_obj_set_size(S.bot_cursor, S.g.cw + 2 * p, S.g.ch + 2 * p);
    lv_obj_remove_flag(S.bot_cursor, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(S.bot_cursor);
}

static void token_make(int i)
{
    card_view_t *v = &S.v[i];
    if (v->token || !S.board) return;
    bool duel = S.mode == MODE_DUO || S.mode == MODE_BOT;
    int d = S.g.cw / 6 + 12;
    if (d > 44) d = 44;
    if (d < 32) d = 32;
    v->token = box_obj(S.board, v->x + S.g.cw - d * 3 / 4, v->y - d / 4, d, d,
                       lv_color_hex(duel ? player_color(S.c[i].owner) : 0x30D158), LV_RADIUS_CIRCLE);
    lv_obj_set_style_border_width(v->token, 3, 0);
    lv_obj_set_style_border_color(v->token, lv_color_white(), 0);
    if (!duel) {
        lv_obj_t *l = label(v->token, LV_SYMBOL_OK, aos_font_small, AOS_C_TEXT);
        lv_obj_center(l);
    }
}

static void card_done_look(int i)
{
    if (S.v[i].img) {
        lv_obj_set_style_image_opa(S.v[i].img, 215, 0);
    }
    token_make(i);
}

static void board_click_cb(lv_event_t *e);

/* LVGL 9.5 clips even an "overflow visible" parent to its extra draw area:
 * a card lifted in a flip, its shadow and the frame of the cursor reach that
 * far out of the board. */
static void ext_draw_cb(lv_event_t *e)
{
    lv_event_set_ext_draw_size(e, (int32_t)(intptr_t)lv_event_get_user_data(e));
}

static void overflow(lv_obj_t *o, int32_t ext)
{
    lv_obj_add_flag(o, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_add_event_cb(o, ext_draw_cb, LV_EVENT_REFR_EXT_DRAW_SIZE, (void *)(intptr_t)ext);
    lv_obj_refresh_ext_draw_size(o);
}

/* Sizes the cards to the board's area and builds the table from the game's
 * state. The pictures are rendered here (the back) and in the next frames
 * (the faces). */
static void board_layout_and_build(void)
{
    int ax, ay, aw, ah;
    if (S.land) {
        ax = 348;
        ay = 24;
        aw = S.W - ax - 24;
        ah = S.H - 48;
        S.cols = S.A;
        S.rows = S.B;
    } else {
        ax = 16;
        ay = 192;
        aw = S.W - 32;
        ah = S.H - ay - 128;
        S.cols = S.B;
        S.rows = S.A;
    }
    int gap = aw / S.cols / 14;
    if (gap < 8) gap = 8;
    if (gap > 16) gap = 16;
    float R = 0.76f;
    float cw = (float)(aw - (S.cols - 1) * gap) / (float)S.cols;
    float ch = (float)(ah - (S.rows - 1) * gap) / (float)S.rows;
    if (cw / ch > R) cw = ch * R;
    else ch = cw / R;
    geom_t *g = &S.g;
    g->cw = (int)cw;
    g->ch = (int)ch;
    g->m = g->cw / 12 + 4;
    g->M = g->cw * 3 / 10 + 6;
    int bw = S.cols * g->cw + (S.cols - 1) * gap, bh = S.rows * g->ch + (S.rows - 1) * gap;
    int bx = ax + (aw - bw) / 2, by = ay + (ah - bh) / 2;

    S.board = lv_obj_create(S.page);
    lv_obj_remove_style_all(S.board);
    lv_obj_set_pos(S.board, bx, by);
    lv_obj_set_size(S.board, bw, bh);
    overflow(S.board, g->M + bh / 2);
    lv_obj_remove_flag(S.board, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(S.board, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(S.board, board_click_cb, LV_EVENT_CLICKED, NULL);

    mt_art_card(&S.back, g->cw, g->ch, g->m, S.theme, -1);

    for (int i = 0; i < S.n; i++) {
        card_view_t *v = &S.v[i];
        memset(v, 0, sizeof(*v));
        v->slot = -1;
        int col, row;
        cell_of(i, &col, &row);
        v->x = col * (g->cw + gap);
        v->y = row * (g->ch + gap);
        v->img = lv_image_create(S.board);
        lv_obj_remove_flag(v->img, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_pos(v->img, v->x - g->m, v->y - g->m);
        view_show(v, S.c[i].state == C_DOWN ? &S.back : face_of(i));
        if (S.c[i].state == C_DONE) {
            card_done_look(i);
        }
        if (S.dealing) {
            lv_obj_add_flag(v->img, LV_OBJ_FLAG_HIDDEN);
        }
    }
    geom_slots(g, S.board, SLOTS);

    S.cursor = box_obj(S.board, 0, 0, 10, 10, AOS_C_BG, g->cw / 8 + 8);
    lv_obj_set_style_bg_opa(S.cursor, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(S.cursor, g->cw > 140 ? 7 : 5, 0);
    lv_obj_set_style_border_color(S.cursor, lv_color_white(), 0);
    lv_obj_add_flag(S.cursor, LV_OBJ_FLAG_HIDDEN);
    S.bot_cursor = box_obj(S.board, 0, 0, 10, 10, AOS_C_BG, g->cw / 8 + 8);
    lv_obj_set_style_bg_opa(S.bot_cursor, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(S.bot_cursor, g->cw > 140 ? 7 : 5, 0);
    lv_obj_set_style_border_color(S.bot_cursor, lv_color_hex(C_P2), 0);
    lv_obj_add_flag(S.bot_cursor, LV_OBJ_FLAG_HIDDEN);
    cursor_place();
}

/* -------------------------------------------------------------------------- */
/* The deal, the shake and the wave                                            */

static void deal_step(uint32_t now)
{
    if (!S.dealing) return;
    int bw = lv_obj_get_width(S.board), bh = lv_obj_get_height(S.board);
    bool all = true;
    for (int i = 0; i < S.n; i++) {
        card_view_t *v = &S.v[i];
        int32_t dt = (int32_t)(now - S.deal_t0) - i * DEAL_STEP;
        if (dt < 0) {
            all = false;
            continue;
        }
        float t = (float)dt / (float)DEAL_MS;
        bool hidden = lv_obj_has_flag(v->img, LV_OBJ_FLAG_HIDDEN);
        if (t >= 1 && !hidden && !v->tx && !v->ty) {
            continue;               /* landed: nothing to set */
        }
        if (hidden && t < 1 && i % 2 == 0) mt_snd_play(MT_SND_DEAL, 0);
        float e = ease_out(t);
        int fx = bw / 2 - S.g.cw / 2 - v->x, fy = bh + S.g.ch - v->y;
        view_translate(v, (int)((float)fx * (1 - e)), (int)((float)fy * (1 - e)));
        if (hidden) lv_obj_remove_flag(v->img, LV_OBJ_FLAG_HIDDEN);
        if (t < 1) all = false;
    }
    if (all) {
        S.dealing = false;
        S.t_start = now;
        hud_update();
    }
}

static void shake_step(uint32_t now)
{
    if (!S.shaking) return;
    float t = (float)(int32_t)(now - S.shake_t0) / (float)SHAKE_MS;
    int dx = 0;
    if (t >= 1) {
        S.shaking = false;
    } else {
        dx = (int)(sinf(t * 6.2831853f * 3) * (float)S.g.cw * 0.05f * (1 - t));
    }
    for (int k = 0; k < 2; k++) {
        int i = S.pick[k];
        if (i >= 0) view_translate(&S.v[i], dx, S.v[i].ty);
    }
}

static void wave_step(uint32_t now)
{
    if (!S.waving) return;
    bool any = false;
    for (int i = 0; i < S.n; i++) {
        int col, row;
        cell_of(i, &col, &row);
        int32_t dt = (int32_t)(now - S.wave_t0) - (col + row) * 70;
        float t = (float)dt / 460.0f;
        int dy = 0;
        if (dt < 0) {
            any = true;
        } else if (t < 1) {
            dy = -(int)(sinf(t * 3.14159265f) * (float)S.g.ch * 0.16f);
            any = true;
        }
        view_translate(&S.v[i], S.v[i].tx, dy);
        if (S.v[i].token && S.v[i].tok_ty != dy) {
            lv_obj_set_style_translate_y(S.v[i].token, dy, 0);
            S.v[i].tok_ty = (int16_t)dy;
        }
    }
    if (!any) S.waving = false;
}

/* ---- confetti: drawn by hand on one object over the board ---- */

static const uint32_t CONF_COL[] = { 0xFF453A, 0xFFD60A, 0x30D158, 0x0A84FF, 0xBF5AF2, 0xFF9F0A, 0x64D2FF, 0xFF375F };

static void confetti_draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target_obj(e), &a);
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_opa = LV_OPA_COVER;
    d.radius = 2;
    for (int i = 0; i < BITS; i++) {
        bit_t *b = &S.bits[i];
        if (b->y < -20 || b->y > (float)S.H + 20) continue;
        /* a flake turning in the air looks narrower and wider */
        int w = (int)((float)b->w * fabsf(cosf(b->ph))) + 2;
        lv_area_t r = { a.x1 + (int)b->x - w / 2, a.y1 + (int)b->y - b->h / 2,
                        a.x1 + (int)b->x + w / 2, a.y1 + (int)b->y + b->h / 2 };
        d.bg_color = lv_color_hex(b->col);
        lv_draw_rect(layer, &d, &r);
    }
}

static void confetti_start(void)
{
    for (int i = 0; i < BITS; i++) {
        bit_t *b = &S.bits[i];
        b->x = frand() * (float)S.W;
        b->y = -frand() * (float)S.H * 0.6f - 20;
        b->vx = (frand() - 0.5f) * 3;
        b->vy = 5 + frand() * 6;
        b->ph = frand() * 6.28f;
        b->vph = 0.12f + frand() * 0.25f;
        b->col = CONF_COL[rnd() % 8];
        b->w = (uint8_t)(14 + rnd() % 10);
        b->h = (uint8_t)(16 + rnd() % 12);
    }
    S.confetti_on = true;
    S.confetti_t0 = now_ms();
    if (S.confetti) {
        lv_obj_remove_flag(S.confetti, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(S.confetti);
    }
}

static void confetti_step(uint32_t now)
{
    if (!S.confetti_on || !S.confetti) return;
    bool any = false;
    bool more = (int32_t)(now - S.confetti_t0) < 3200;
    lv_area_t o;
    lv_obj_get_coords(S.confetti, &o);
    for (int i = 0; i < BITS; i++) {
        bit_t *b = &S.bits[i];
        float x0 = b->x, y0 = b->y;
        b->x += b->vx + sinf(b->ph * 0.5f) * 1.2f;
        b->y += b->vy;
        b->ph += b->vph;
        /* where it was and where it is, in screen coordinates */
        int hw = b->w / 2 + 3, hh = b->h / 2 + 3;
        lv_area_t r = {
            o.x1 + (int)(x0 < b->x ? x0 : b->x) - hw, o.y1 + (int)(y0 < b->y ? y0 : b->y) - hh,
            o.x1 + (int)(x0 > b->x ? x0 : b->x) + hw, o.y1 + (int)(y0 > b->y ? y0 : b->y) + hh,
        };
        if (r.y2 >= o.y1 && r.y1 <= o.y2) lv_obj_invalidate_area(S.confetti, &r);
        if (b->y > (float)S.H + 20 && more) {
            b->y = -20 - frand() * 40;
            b->x = frand() * (float)S.W;
        }
        if (b->y <= (float)S.H + 20) any = true;
    }
    if (!any) {
        S.confetti_on = false;
        lv_obj_add_flag(S.confetti, LV_OBJ_FLAG_HIDDEN);
    }
}

/* -------------------------------------------------------------------------- */
/* The game                                                                    */

static int total_pairs(void)
{
    return S.n / 2;
}

static uint32_t clock_ms(uint32_t now)
{
    if (S.dealing || !S.in_game) return 0;
    if (S.state == ST_OVER) return S.t_end - S.t_start;
    if (S.overlay == OV_PAUSE) return S.t_pause - S.t_start;
    return now - S.t_start;
}

static int bot_turn(void)
{
    return S.mode == MODE_BOT && S.turn == 1;
}

static void set_msg(const char *text, uint32_t color)
{
    if (S.msg) {
        lv_label_set_text(S.msg, text);
        lv_obj_set_style_text_color(S.msg, lv_color_hex(color), 0);
    }
}

static void turn_msg(void)
{
    if (S.mode == MODE_DUO) {
        char b[64];
        snprintf(b, sizeof b, _("Turno del jugador %d"), S.turn + 1);
        set_msg(b, player_color(S.turn));
    } else if (S.mode == MODE_BOT) {
        set_msg(S.turn ? _("La placa piensa…") : _("Tu turno"), player_color(S.turn));
    } else {
        set_msg(_("Encontrá los pares"), 0x8E8E93);
    }
}

static void bot_observe(int i)
{
    if (S.mode != MODE_BOT) return;
    if (frand() < LEARN[S.level]) S.mem[i] = (int8_t)S.c[i].sym;
}

static void bot_forget(void)
{
    for (int i = 0; i < S.n; i++) {
        if (S.mem[i] >= 0 && frand() < FORGET[S.level]) S.mem[i] = -1;
    }
}

static void game_new(void)
{
    S.A = SIZE_A[S.size];
    S.B = SIZE_B[S.size];
    S.n = S.A * S.B;
    int np = S.n / 2;
    /* which pictures: a random handful of the eighteen */
    uint8_t all[MT_SYMS];
    for (int i = 0; i < MT_SYMS; i++) all[i] = (uint8_t)i;
    for (int i = MT_SYMS - 1; i > 0; i--) {
        int j = (int)(rnd() % (uint32_t)(i + 1));
        uint8_t t = all[i]; all[i] = all[j]; all[j] = t;
    }
    memcpy(S.syms, all, sizeof S.syms);
    for (int i = 0; i < S.n; i++) {
        S.c[i].sym = (uint8_t)(i / 2);
        S.c[i].state = C_DOWN;
        S.c[i].owner = 0;
        S.c[i].seen = 0;
        S.mem[i] = -1;
    }
    for (int i = S.n - 1; i > 0; i--) {
        int j = (int)(rnd() % (uint32_t)(i + 1));
        uint8_t t = S.c[i].sym; S.c[i].sym = S.c[j].sym; S.c[j].sym = t;
    }
    (void)np;
    S.state = ST_PLAY;
    S.npick = 0;
    S.pick[0] = S.pick[1] = -1;
    S.turn = 0;
    S.pairs[0] = S.pairs[1] = 0;
    S.moves = 0;
    S.found = 0;
    S.streak = 0;
    S.bot_step = 0;
    S.record = false;
    S.result_stars = 0;
    S.shaking = S.waving = false;
    S.dealing = true;
    S.deal_t0 = now_ms() + 120;
    S.t_start = S.t_end = 0;
    S.cur = 0;
    S.in_game = true;
    S.overlay = OV_NONE;
    S.last_clock[0] = 0;
}

static void game_over(void)
{
    S.state = ST_OVER;
    S.t_end = now_ms();
    int N = total_pairs();
    uint32_t ms = S.t_end - S.t_start;
    int st = 0;
    bool won = true;
    S.record = false;
    char k[16];
    if (S.mode == MODE_TIME) {
        uint32_t sec = ms / 1000;
        st = sec <= (uint32_t)(3 * N + 6) ? 3 : sec <= (uint32_t)(5 * N + 12) ? 2 : 1;
        if (!S.best_ms[S.size] || (int32_t)ms < S.best_ms[S.size]) {
            S.record = true;
            S.best_ms[S.size] = (int32_t)ms;
            snprintf(k, sizeof k, "mt_bt%d", S.size);
            aos_hal_pref_set_i32(k, (int32_t)ms);
        }
    } else if (S.mode == MODE_MOVES) {
        st = S.moves <= N + N / 2 + 1 ? 3 : S.moves <= 2 * N + 2 ? 2 : 1;
        if (!S.best_moves[S.size] || S.moves < S.best_moves[S.size]) {
            S.record = true;
            S.best_moves[S.size] = S.moves;
            snprintf(k, sizeof k, "mt_bm%d", S.size);
            aos_hal_pref_set_i32(k, S.moves);
        }
    } else if (S.mode == MODE_BOT) {
        won = S.pairs[0] > S.pairs[1];
        if (won) {
            float share = (float)S.pairs[0] / (float)N;
            st = share >= 0.75f ? 3 : share >= 0.6f ? 2 : 1;
        }
    }
    S.result_stars = st;
    stars_set(S.size, S.mode, st);
    bot_cursor_place(-1);
    cursor_place();
    hud_update();
    if (won) {
        S.wave_t0 = now_ms() + 150;
        S.waving = true;
        confetti_start();
        mt_snd_play(MT_SND_WIN, 0);
        set_msg(_("¡Listo!"), 0x30D158);
    } else {
        mt_snd_play(S.pairs[0] == S.pairs[1] ? MT_SND_TURN : MT_SND_LOSE, 0);
        set_msg("", 0x8E8E93);
    }
    S.end_at = now_ms() + (won ? 1500 : 900);
}

static void flip_up(int i)
{
    S.c[i].state = C_UP;
    S.c[i].seen++;
    view_animate(&S.g, &S.v[i], i, A_FLIP, face_of(i));
    mt_snd_play(MT_SND_FLIP, 0);
    bot_observe(i);
}

/* A card chosen, by a finger, the pad or the board. */
static void pick(int i)
{
    if (!S.in_game || S.state != ST_PLAY || S.dealing || S.overlay != OV_NONE) return;
    if (i < 0 || i >= S.n || S.c[i].state != C_DOWN || S.npick >= 2) return;
    flip_up(i);
    S.pick[S.npick++] = i;
    if (S.npick == 2) {
        S.moves++;
        S.state = ST_JUDGE;
        S.judge_match = S.c[S.pick[0]].sym == S.c[S.pick[1]].sym;
        S.judge_at = now_ms() + FLIP_MS + (S.judge_match ? 120 : LOOK_MS);
        hud_update();
    }
}

static void judge(uint32_t now)
{
    int a = S.pick[0], b = S.pick[1];
    if (S.judge_match) {
        S.c[a].state = S.c[b].state = C_DONE;
        S.c[a].owner = S.c[b].owner = (uint8_t)S.turn;
        S.pairs[S.turn]++;
        S.found++;
        S.streak++;
        view_animate(&S.g, &S.v[a], a, A_POP, NULL);
        view_animate(&S.g, &S.v[b], b, A_POP, NULL);
        card_done_look(a);
        card_done_look(b);
        mt_snd_play(MT_SND_MATCH, S.streak - 1);
        for (int i = 0; i < S.n; i++) {
            if (S.mem[i] == (int8_t)S.c[a].sym) S.mem[i] = -1;
        }
        S.npick = 0;
        S.pick[0] = S.pick[1] = -1;
        S.state = ST_PLAY;
        if (S.found == total_pairs()) {
            S.judge_at = now;
            game_over();
            return;
        }
        if (S.mode == MODE_DUO || S.mode == MODE_BOT) {
            set_msg(_("¡Par! Seguís jugando"), player_color(S.turn));
        } else {
            set_msg(_("¡Par!"), 0x30D158);
        }
        S.bot_step = 0;
        S.bot_at = now + 700;
        hud_update();
        return;
    }
    /* not a pair: a shake, and both go back down */
    if (!S.shaking && (int32_t)(now - S.judge_at) < SHAKE_MS) {
        S.shaking = true;
        S.shake_t0 = now;
        mt_snd_play(MT_SND_MISS, 0);
        return;
    }
    if (S.shaking) return;
    for (int k = 0; k < 2; k++) {
        int i = S.pick[k];
        S.c[i].state = C_DOWN;
        view_translate(&S.v[i], 0, S.v[i].ty);
        view_animate(&S.g, &S.v[i], i, A_FLIP, &S.back);
    }
    mt_snd_play(MT_SND_BACK, 0);
    S.npick = 0;
    S.pick[0] = S.pick[1] = -1;
    S.streak = 0;
    S.state = ST_PLAY;
    if (S.mode == MODE_DUO || S.mode == MODE_BOT) {
        S.turn ^= 1;
        bot_forget();
        S.bot_step = 0;
        S.bot_at = now + 600;
        mt_snd_play(MT_SND_TURN, 0);
    }
    turn_msg();
    cursor_place();
    hud_update();
}

/* ---- the board as a player ---- */

static int pick_unknown(int not_this)
{
    int cand[MAX_CARDS], n = 0;
    /* never seen first, then whatever it does not remember */
    for (int pass = 0; pass < 3 && !n; pass++) {
        for (int i = 0; i < S.n; i++) {
            if (i == not_this || S.c[i].state != C_DOWN) continue;
            if (pass == 0 && (S.c[i].seen || S.mem[i] >= 0)) continue;
            if (pass == 1 && S.mem[i] >= 0) continue;
            cand[n++] = i;
        }
    }
    return n ? cand[rnd() % (uint32_t)n] : -1;
}

static void bot_tick(uint32_t now)
{
    if (!bot_turn() || S.state != ST_PLAY || S.dealing || S.overlay != OV_NONE) return;
    if ((int32_t)(now - S.bot_at) < 0) return;
    switch (S.bot_step) {
    case 0: {
        /* a pair it remembers, or a card it does not know */
        S.bot_plan[0] = S.bot_plan[1] = -1;
        for (int i = 0; i < S.n && S.bot_plan[0] < 0; i++) {
            if (S.c[i].state != C_DOWN || S.mem[i] < 0) continue;
            for (int j = i + 1; j < S.n; j++) {
                if (S.c[j].state == C_DOWN && S.mem[j] == S.mem[i]) {
                    S.bot_plan[0] = i;
                    S.bot_plan[1] = j;
                    break;
                }
            }
        }
        if (S.bot_plan[0] < 0) S.bot_plan[0] = pick_unknown(-1);
        if (S.bot_plan[0] < 0) return;
        bot_cursor_place(S.bot_plan[0]);
        S.bot_step = 1;
        S.bot_at = now + 420;
        break;
    }
    case 1:
        pick(S.bot_plan[0]);
        S.bot_step = 2;
        S.bot_at = now + FLIP_MS + 500;
        break;
    case 2: {
        int first = S.bot_plan[0];
        int second = S.bot_plan[1];
        if (second < 0) {
            int8_t want = (int8_t)S.c[first].sym;
            /* it has just seen the first one: does it remember the other? */
            for (int j = 0; j < S.n; j++) {
                if (j != first && S.c[j].state == C_DOWN && S.mem[j] == want) {
                    second = j;
                    break;
                }
            }
        }
        if (second < 0) second = pick_unknown(first);
        if (second < 0) return;
        S.bot_plan[1] = second;
        bot_cursor_place(second);
        S.bot_step = 3;
        S.bot_at = now + 420;
        break;
    }
    case 3:
        pick(S.bot_plan[1]);
        bot_cursor_place(-1);
        S.bot_step = 4;
        break;
    default:
        break;
    }
}

/* -------------------------------------------------------------------------- */
/* Input                                                                       */

static void board_click_cb(lv_event_t *e)
{
    (void)e;
    if (bot_turn()) return;
    lv_indev_t *in = lv_indev_active();
    if (!in || !S.board) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    lv_area_t a;
    lv_obj_get_coords(S.board, &a);
    int x = p.x - a.x1, y = p.y - a.y1;
    for (int i = 0; i < S.n; i++) {
        card_view_t *v = &S.v[i];
        if (x >= v->x && x < v->x + S.g.cw && y >= v->y && y < v->y + S.g.ch) {
            S.cur = i;
            S.cur_shown = false;
            cursor_place();
            pick(i);
            return;
        }
    }
}

static void pad_game(void)
{
    aos_pad_t *p = &S.pad;
    if (aos_pad_pressed(p, AOS_PAD_START)) {
        if (S.state != ST_OVER) pause_open();
        return;
    }
    if (S.state == ST_OVER || S.dealing) return;
    uint32_t d = p->repeat & AOS_PAD_DIRS;
    bool a = aos_pad_pressed(p, AOS_PAD_A);
    if (!d && !a) return;
    if (!S.cur_shown) {
        S.cur_shown = true;
        cursor_place();
        return;
    }
    if (d) {
        int col, row;
        cell_of(S.cur, &col, &row);
        if (d & AOS_PAD_UP) row--;
        if (d & AOS_PAD_DOWN) row++;
        if (d & AOS_PAD_LEFT) col--;
        if (d & AOS_PAD_RIGHT) col++;
        if (col < 0) col = S.cols - 1;
        if (col >= S.cols) col = 0;
        if (row < 0) row = S.rows - 1;
        if (row >= S.rows) row = 0;
        int i = index_at(col, row);
        if (i >= 0) S.cur = i;
        cursor_place();
    }
    if (a && !bot_turn()) pick(S.cur);
}

/* -------------------------------------------------------------------------- */
/* The HUD                                                                     */

static void pause_cb(lv_event_t *e)
{
    (void)e;
    mt_snd_play(MT_SND_TAP, 0);
    pause_open();
}

static lv_obj_t *stat_box(int i, int x, int y, int w, int h)
{
    lv_obj_t *b = box_obj(S.page, x, y, w, h, AOS_C_CARD, 24);
    S.box[i] = b;
    S.box_cap[i] = label(b, "", aos_font_small, AOS_C_DIM);
    lv_obj_set_width(S.box_cap[i], w - 16);
    lv_obj_set_style_text_align(S.box_cap[i], LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(S.box_cap[i], LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(S.box_cap[i], LV_ALIGN_TOP_MID, 0, 10);
    S.box_val[i] = label(b, "", aos_font_title, AOS_C_TEXT);
    lv_obj_set_width(S.box_val[i], w - 16);
    lv_obj_set_style_text_align(S.box_val[i], LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(S.box_val[i], LV_ALIGN_BOTTOM_MID, 0, -10);
    lv_obj_set_style_border_color(b, AOS_C_CARD2, 0);
    lv_obj_set_style_border_width(b, 3, 0);
    return b;
}

static void hud_build(void)
{
    int nbox = (S.mode == MODE_DUO || S.mode == MODE_BOT) ? 2 : 3;
    for (int i = 0; i < 3; i++) S.box[i] = NULL;
    if (S.land) {
        S.pause_btn = button(S.page, LV_SYMBOL_PAUSE, 24, 30, 96, 96, AOS_C_CARD2, pause_cb, NULL);
        lv_obj_t *t = label(S.page, _("Parejas"), aos_font_body, AOS_C_DIM);
        lv_obj_set_pos(t, 140, 62);
        for (int i = 0; i < nbox; i++) stat_box(i, 24, 150 + i * 122, 300, 108);
        S.msg = aos_label_boxed(S.page, "", aos_font_body, AOS_C_DIM, 300, 120);
        lv_obj_set_pos(S.msg, 24, S.H - 150);
    } else {
        S.pause_btn = button(S.page, LV_SYMBOL_PAUSE, 20, 60, 96, 96, AOS_C_CARD2, pause_cb, NULL);
        int x0 = 132, w = (S.W - x0 - 20 - (nbox - 1) * 12) / nbox;
        for (int i = 0; i < nbox; i++) stat_box(i, x0 + i * (w + 12), 52, w, 112);
        S.msg = aos_label_boxed(S.page, "", aos_font_body, AOS_C_DIM, S.W - 40, 80);
        lv_obj_set_pos(S.msg, 20, S.H - 112);
    }
    lv_label_set_long_mode(S.msg, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_remove_flag(S.msg, LV_OBJ_FLAG_CLICKABLE);
}

static void hud_update(void)
{
    if (!S.in_game || !S.box[0]) return;
    char b[48];
    uint32_t now = now_ms();
    if (S.mode == MODE_DUO || S.mode == MODE_BOT) {
        for (int p = 0; p < 2; p++) {
            const char *who;
            char wb[48];
            if (S.mode == MODE_BOT) {
                who = p ? _("Placa") : _("Vos");
            } else {
                snprintf(wb, sizeof wb, _("Jugador %d"), p + 1);
                who = wb;
            }
            lv_label_set_text(S.box_cap[p], who);
            snprintf(b, sizeof b, "%d", S.pairs[p]);
            lv_label_set_text(S.box_val[p], b);
            bool on = S.turn == p && S.state != ST_OVER;
            lv_obj_set_style_border_color(S.box[p], on ? lv_color_hex(player_color(p)) : AOS_C_CARD2, 0);
            lv_obj_set_style_text_color(S.box_val[p], lv_color_hex(player_color(p)), 0);
        }
        return;
    }
    lv_label_set_text(S.box_cap[0], _("Tiempo"));
    fmt_time(b, sizeof b, clock_ms(now));
    lv_label_set_text(S.box_val[0], b);
    strncpy(S.last_clock, b, sizeof S.last_clock - 1);
    lv_label_set_text(S.box_cap[1], _("Intentos"));
    snprintf(b, sizeof b, "%d", S.moves);
    lv_label_set_text(S.box_val[1], b);
    lv_label_set_text(S.box_cap[2], _("Pares"));
    snprintf(b, sizeof b, "%d/%d", S.found, total_pairs());
    lv_label_set_text(S.box_val[2], b);
    int main_box = S.mode == MODE_TIME ? 0 : 1;
    for (int i = 0; i < 3; i++) {
        lv_obj_set_style_text_color(S.box_val[i], i == main_box ? AOS_C_ACCENT : AOS_C_TEXT, 0);
    }
}

static void hud_clock(uint32_t now)
{
    if (!S.in_game || S.mode == MODE_DUO || S.mode == MODE_BOT || !S.box_val[0]) return;
    char b[16];
    fmt_time(b, sizeof b, clock_ms(now));
    if (strcmp(b, S.last_clock) != 0) {
        lv_label_set_text(S.box_val[0], b);
        strncpy(S.last_clock, b, sizeof S.last_clock - 1);
    }
}

/* -------------------------------------------------------------------------- */
/* Overlays: the pause and the results                                         */

static void ov_resume_cb(lv_event_t *e)
{
    (void)e;
    mt_snd_play(MT_SND_TAP, 0);
    overlay_close();
}

static void ov_again_cb(lv_event_t *e)
{
    (void)e;
    mt_snd_play(MT_SND_TAP, 0);
    game_start();
}

static void ov_menu_cb(lv_event_t *e)
{
    (void)e;
    mt_snd_play(MT_SND_TAP, 0);
    go_menu();
}

static void ov_sound_cb(lv_event_t *e)
{
    lv_obj_t *b = lv_event_get_target_obj(e);
    S.sound = !S.sound;
    mt_snd_enable(S.sound);
    prefs_save_settings();
    lv_obj_t *l = lv_obj_get_child(b, 0);
    if (l) lv_label_set_text(l, S.sound ? _("Sonido: sí") : _("Sonido: no"));
    mt_snd_play(MT_SND_TAP, 0);
}

static lv_obj_t *ov_panel(int w, int h)
{
    S.ov = box_obj(S.root, 0, 0, S.W, S.H, AOS_C_BG, 0);
    lv_obj_set_style_bg_opa(S.ov, LV_OPA_70, 0);
    lv_obj_add_flag(S.ov, LV_OBJ_FLAG_CLICKABLE);       /* the table under it does not get touches */
    lv_obj_t *p = box_obj(S.ov, (S.W - w) / 2, (S.H - h) / 2, w, h, AOS_C_CARD, 36);
    lv_obj_set_style_border_width(p, 2, 0);
    lv_obj_set_style_border_color(p, AOS_C_CARD2, 0);
    lv_obj_add_flag(p, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    return p;
}

static void pause_open(void)
{
    if (!S.in_game || S.overlay != OV_NONE) return;
    S.overlay = OV_PAUSE;
    S.t_pause = now_ms();
    int w = S.land ? 560 : 600, bh = 92, gap = 18;
    int h = 120 + 4 * (bh + gap) + 20;
    lv_obj_t *p = ov_panel(w, h);
    lv_obj_t *t = label(p, _("Pausa"), aos_font_title, AOS_C_TEXT);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 36);
    lv_obj_t *items[4];
    int y = 120;
    items[0] = button(p, _("Seguir"), 40, y, w - 80, bh, AOS_C_ACCENT, ov_resume_cb, NULL);
    y += bh + gap;
    items[1] = button(p, _("Empezar de nuevo"), 40, y, w - 80, bh, AOS_C_CARD2, ov_again_cb, NULL);
    y += bh + gap;
    items[2] = button(p, _("Menú"), 40, y, w - 80, bh, AOS_C_CARD2, ov_menu_cb, NULL);
    y += bh + gap;
    items[3] = button(p, S.sound ? _("Sonido: sí") : _("Sonido: no"), 40, y, w - 80, bh,
                      AOS_C_CARD2, ov_sound_cb, NULL);
    aos_pad_menu_set(&S.pm, items, 4, 0);
    cursor_place();
    bot_cursor_place(-1);
}

static void overlay_close(void)
{
    if (S.overlay == OV_PAUSE && S.in_game) {
        uint32_t now = now_ms();
        S.t_start += now - S.t_pause;
        S.bot_at += now - S.t_pause;
        if (S.state == ST_JUDGE) S.judge_at += now - S.t_pause;
    }
    if (S.ov) lv_obj_delete(S.ov);
    S.ov = NULL;
    for (int i = 0; i < 3; i++) S.ov_star[i] = NULL;
    S.overlay = OV_NONE;
    aos_pad_menu_clear(&S.pm);
    aos_pad_reset(&S.pad, now_ms());
    cursor_place();
    if (bot_turn() && S.bot_step == 1) bot_cursor_place(S.bot_plan[0]);
    if (bot_turn() && S.bot_step == 3) bot_cursor_place(S.bot_plan[1]);
}

static void end_open(void)
{
    if (S.overlay != OV_NONE) return;
    S.overlay = OV_END;
    bool stars = S.mode != MODE_DUO && S.result_stars > 0;
    int w = S.land ? 620 : 640;
    int h = 150 + (stars ? 150 : 0) + 150 + 2 * 110;
    lv_obj_t *p = ov_panel(w, h);
    char b[96];
    const char *title;
    uint32_t tc = 0xFFFFFF;
    if (S.mode == MODE_DUO) {
        if (S.pairs[0] == S.pairs[1]) {
            title = _("¡Empate!");
        } else {
            int wnr = S.pairs[1] > S.pairs[0];
            snprintf(b, sizeof b, _("¡Ganó el jugador %d!"), wnr + 1);
            title = b;
            tc = player_color(wnr);
        }
    } else if (S.mode == MODE_BOT) {
        title = S.pairs[0] > S.pairs[1] ? _("¡Le ganaste a la placa!")
              : S.pairs[0] == S.pairs[1] ? _("¡Empate!") : _("Ganó la placa");
        tc = S.pairs[0] >= S.pairs[1] ? 0x30D158 : C_P2;
    } else {
        title = _("¡Completaste el tablero!");
    }
    lv_obj_t *t = aos_label_boxed(p, title, aos_font_title, lv_color_hex(tc), w - 40, 96);
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 34);
    int y = 140;
    S.ov_stars_shown = 0;
    S.ov_t0 = now_ms();
    if (stars) {
        star_make(&S.star_big[0], 120, true);
        star_make(&S.star_big[1], 120, false);
        for (int i = 0; i < 3; i++) {
            lv_obj_t *im = lv_image_create(p);
            lv_obj_remove_flag(im, LV_OBJ_FLAG_CLICKABLE);
            lv_image_set_src(im, &S.star_big[1].dsc);
            lv_obj_set_pos(im, w / 2 - 60 + (i - 1) * 150, y + (i == 1 ? -10 : 10));
            lv_image_set_pivot(im, 60, 60);
            S.ov_star[i] = im;
            S.ov_scale[i] = 256;
        }
        y += 150;
    }
    char l1[96] = "", l2[96] = "";
    char tb[16];
    if (S.mode == MODE_TIME || S.mode == MODE_MOVES) {
        fmt_time(tb, sizeof tb, S.t_end - S.t_start);
        snprintf(l1, sizeof l1, _("%s · %d intentos"), tb, S.moves);
        if (S.record) {
            snprintf(l2, sizeof l2, "%s", _("¡Nuevo récord!"));
        } else if (S.mode == MODE_TIME && S.best_ms[S.size]) {
            fmt_time(tb, sizeof tb, (uint32_t)S.best_ms[S.size]);
            snprintf(l2, sizeof l2, _("Récord: %s"), tb);
        } else if (S.best_moves[S.size]) {
            snprintf(l2, sizeof l2, _("Récord: %d intentos"), (int)S.best_moves[S.size]);
        }
    } else {
        snprintf(l1, sizeof l1, "%d - %d", S.pairs[0], S.pairs[1]);
        if (S.mode == MODE_BOT) snprintf(l2, sizeof l2, _("Placa %s"), _(LEVEL_NAME[S.level]));
    }
    lv_obj_t *a = aos_label_boxed(p, l1, aos_font_title, AOS_C_TEXT, w - 40, 50);
    lv_obj_align(a, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_t *bl = aos_label_boxed(p, l2, aos_font_body, S.record ? AOS_C_YELLOW : AOS_C_DIM, w - 40, 44);
    lv_obj_align(bl, LV_ALIGN_TOP_MID, 0, y + 64);
    y += 150;
    lv_obj_t *items[2];
    items[0] = button(p, _("Otra vez"), 40, y, w - 80, 92, AOS_C_ACCENT, ov_again_cb, NULL);
    items[1] = button(p, _("Menú"), 40, y + 110, w - 80, 92, AOS_C_CARD2, ov_menu_cb, NULL);
    aos_pad_menu_set(&S.pm, items, 2, 0);
    if (S.confetti) lv_obj_move_foreground(S.confetti);
}

/* the stars land one after the other */
static void end_step(uint32_t now)
{
    if (S.overlay != OV_END || !S.ov_star[0]) return;
    for (int i = 0; i < 3; i++) {
        int32_t dt = (int32_t)(now - S.ov_t0) - 350 - i * 380;
        if (dt < 0 || !S.ov_star[i]) continue;
        bool lit = i < S.result_stars;
        if (i >= S.ov_stars_shown) {
            S.ov_stars_shown = i + 1;
            lv_image_set_src(S.ov_star[i], &S.star_big[lit ? 0 : 1].dsc);
            if (lit) mt_snd_play(MT_SND_STAR, i);
        }
        float t = (float)dt / 380.0f;
        int sc = 256;
        if (lit && t < 1) sc = 256 + (int)(sinf(t * 3.14159f) * 120.0f * (1 - t * 0.5f));
        if (sc != S.ov_scale[i]) {
            lv_image_set_scale(S.ov_star[i], (uint32_t)sc);
            S.ov_scale[i] = sc;
        }
    }
}

/* -------------------------------------------------------------------------- */
/* The menu                                                                    */

static void menu_pad_items(void);

static void mode_cb(lv_event_t *e)
{
    S.mode = (int)(intptr_t)lv_event_get_user_data(e);
    mt_snd_play(MT_SND_TAP, 0);
    prefs_save_settings();
    menu_refresh();
}

static void level_cb(lv_event_t *e)
{
    S.level = (int)(intptr_t)lv_event_get_user_data(e);
    mt_snd_play(MT_SND_TAP, 0);
    prefs_save_settings();
    menu_refresh();
}

static void size_cb(lv_event_t *e)
{
    S.size = (int)(intptr_t)lv_event_get_user_data(e);
    mt_snd_play(MT_SND_TAP, 0);
    prefs_save_settings();
    menu_refresh();
}

static void preview_load(void);

static void theme_cb(lv_event_t *e)
{
    S.theme = (int)(intptr_t)lv_event_get_user_data(e);
    mt_snd_play(MT_SND_TAP, 0);
    prefs_save_settings();
    preview_load();
    menu_refresh();
}

static void play_cb(lv_event_t *e)
{
    (void)e;
    mt_snd_play(MT_SND_TAP, 0);
    game_start();
}

static void chip_style(lv_obj_t *b, bool on, uint32_t tint)
{
    lv_obj_set_style_bg_color(b, on ? lv_color_hex(tint) : AOS_C_CARD, 0);
    lv_obj_set_style_border_width(b, on ? 0 : 2, 0);
    lv_obj_set_style_border_color(b, AOS_C_CARD2, 0);
}

static void menu_refresh(void)
{
    if (!S.m_play) return;
    uint32_t acc = aos_theme_accent_rgb();
    for (int i = 0; i < MODES; i++) chip_style(S.m_mode[i], i == S.mode, acc);
    for (int i = 0; i < LEVELS; i++) {
        chip_style(S.m_level[i], i == S.level, C_P2);
        if (S.mode == MODE_BOT) lv_obj_remove_flag(S.m_level[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(S.m_level[i], LV_OBJ_FLAG_HIDDEN);
    }
    if (S.mode == MODE_BOT) {
        lv_obj_remove_flag(S.m_level_cap, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(S.m_desc, LV_OBJ_FLAG_HIDDEN);
    } else {
        static const char *const DESC[MODES] = {
            N_("Encontrá todos los pares lo más rápido que puedas."),
            N_("Sin apuro: cuenta cuántas veces das vuelta dos cartas."),
            N_("Dos personas por turnos. Quien encuentra un par sigue jugando."),
            "",
        };
        lv_obj_add_flag(S.m_level_cap, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(S.m_desc, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(S.m_desc, _(DESC[S.mode]));
    }
    for (int i = 0; i < SIZES; i++) {
        chip_style(S.m_size[i], i == S.size, acc);
        int st = stars_of(i, S.mode);
        for (int k = 0; k < 3; k++) {
            lv_obj_t *im = S.m_size_star[i][k];
            if (!im) continue;
            if (S.mode == MODE_DUO) {
                lv_obj_add_flag(im, LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_remove_flag(im, LV_OBJ_FLAG_HIDDEN);
                lv_image_set_src(im, &S.star_img[k < st ? 0 : 1].dsc);
            }
        }
    }
    for (int i = 0; i < MT_THEMES; i++) {
        lv_obj_set_style_border_width(S.m_theme[i], i == S.theme ? 4 : 2, 0);
        lv_obj_set_style_border_color(S.m_theme[i], i == S.theme ? lv_color_hex(acc) : AOS_C_CARD2, 0);
        lv_obj_set_style_bg_color(S.m_theme[i], i == S.theme ? AOS_C_CARD2 : AOS_C_CARD, 0);
    }
    char b[96], t[16];
    b[0] = 0;
    if (S.mode == MODE_TIME && S.best_ms[S.size]) {
        fmt_time(t, sizeof t, (uint32_t)S.best_ms[S.size]);
        snprintf(b, sizeof b, _("Récord en %d×%d: %s"), SIZE_A[S.size], SIZE_B[S.size], t);
    } else if (S.mode == MODE_MOVES && S.best_moves[S.size]) {
        snprintf(b, sizeof b, _("Récord en %d×%d: %d intentos"), SIZE_A[S.size], SIZE_B[S.size],
                 (int)S.best_moves[S.size]);
    } else if (S.mode == MODE_DUO) {
        snprintf(b, sizeof b, "%s", _("Gana quien junta más pares"));
    } else if (S.mode == MODE_BOT) {
        static const char *const HINT[LEVELS] = {
            N_("Se olvida de casi todo"), N_("Se acuerda de bastante"),
            N_("Casi no se olvida de nada"), N_("No se olvida de nada"),
        };
        snprintf(b, sizeof b, "%s", _(HINT[S.level]));
    } else {
        snprintf(b, sizeof b, "%s", _("Sin récord todavía"));
    }
    lv_label_set_text(S.m_record, b);
    menu_pad_items();
}

static void menu_pad_items(void)
{
    lv_obj_t *items[MODES + LEVELS + SIZES + MT_THEMES + 1];
    int n = 0, sel = 0;
    for (int i = 0; i < MODES; i++) items[n++] = S.m_mode[i];
    if (S.mode == MODE_BOT) for (int i = 0; i < LEVELS; i++) items[n++] = S.m_level[i];
    for (int i = 0; i < SIZES; i++) items[n++] = S.m_size[i];
    for (int i = 0; i < MT_THEMES; i++) items[n++] = S.m_theme[i];
    items[n++] = S.m_play;
    lv_obj_t *cur = aos_pad_menu_selected(&S.pm);
    sel = n - 1;
    for (int i = 0; i < n; i++) {
        if (items[i] == cur) sel = i;
    }
    aos_pad_menu_set(&S.pm, items, n, sel);
}

/* The menu's little table: five cards of the theme that turn over now and
 * then, the back and four faces. */
static void preview_load(void)
{
    geom_t *g = &S.pg;
    for (int i = 0; i <= PREVIEW; i++) {
        mt_img_free(&S.p_img[i]);
    }
    for (int i = 0; i < PREVIEW; i++) S.pv[i].shown = NULL;
    mt_art_card(&S.p_img[0], g->cw, g->ch, g->m, S.theme, -1);
    static const int PICK[MT_THEMES][PREVIEW] = {
        { 0, 4, 7, 10, 12 }, { 0, 2, 7, 12, 9 }, { 0, 9, 17, 6, 8 }, { 1, 3, 4, 11, 5 }, { 3, 4, 0, 11, 15 },
    };
    for (int i = 0; i < PREVIEW; i++) {
        mt_art_card(&S.p_img[i + 1], g->cw, g->ch, g->m, S.theme, PICK[S.theme][i]);
    }
    for (int i = 0; i < PREVIEW; i++) {
        card_view_t *v = &S.pv[i];
        if (v->anim != A_NONE) view_release(g, v);
        view_show(v, (i == 1 || i == 3) ? &S.p_img[i + 1] : &S.p_img[0]);
    }
    S.p_theme = S.theme;
}

static void preview_step(uint32_t now)
{
    if (S.in_game || !S.pv[0].img) return;
    for (int i = 0; i < PREVIEW; i++) view_step(&S.pg, &S.pv[i], now);
    if ((int32_t)(now - S.p_next) < 0) return;
    S.p_next = now + 1100 + rnd() % 900;
    int i = (int)(rnd() % PREVIEW);
    card_view_t *v = &S.pv[i];
    if (v->anim != A_NONE) return;
    const mt_img_t *to = v->shown == &S.p_img[0] ? &S.p_img[i + 1] : &S.p_img[0];
    view_animate(&S.pg, v, i, A_FLIP, to);
}

static lv_obj_t *caption(lv_obj_t *parent, const char *text, int x, int y)
{
    lv_obj_t *l = label(parent, text, aos_font_small, AOS_C_DIM);
    lv_obj_set_pos(l, x, y);
    return l;
}

static void menu_build(void)
{
    lv_obj_t *pg = S.page;
    bool L = S.land;
    int W = S.W;

    /* the title and the little table */
    int lx = L ? 40 : 20, lw = L ? 520 : W - 40;
    lv_obj_t *title = label(pg, _("Parejas"), aos_font_huge, AOS_C_TEXT);
    lv_obj_set_width(title, lw);
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(title, lx, L ? 36 : 44);

    geom_t *g = &S.pg;
    g->cw = L ? 88 : 104;
    g->ch = g->cw * 4 / 3;
    g->m = g->cw / 12 + 4;
    g->M = g->cw * 3 / 10 + 6;
    lv_obj_t *table = lv_obj_create(pg);
    lv_obj_remove_style_all(table);
    int tgap = 14, tw = PREVIEW * g->cw + (PREVIEW - 1) * tgap;
    lv_obj_set_size(table, tw, g->ch);
    lv_obj_set_pos(table, lx + (lw - tw) / 2, L ? 140 : 140);
    overflow(table, g->M + 12);
    lv_obj_remove_flag(table, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(table, LV_OBJ_FLAG_CLICKABLE);
    for (int i = 0; i < PREVIEW; i++) {
        card_view_t *v = &S.pv[i];
        memset(v, 0, sizeof(*v));
        v->slot = -1;
        v->x = i * (g->cw + tgap);
        v->y = (i == 2) ? -10 : (i == 1 || i == 3) ? -4 : 0;
        v->img = lv_image_create(table);
        lv_obj_remove_flag(v->img, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_pos(v->img, v->x - g->m, v->y - g->m);
    }
    geom_slots(g, table, 2);
    preview_load();
    S.p_next = now_ms() + 700;

    star_make(&S.star_img[0], 24, true);
    star_make(&S.star_img[1], 24, false);

    /* the choices */
    int rx = L ? 600 : 20, rw = L ? W - 600 - 32 : W - 40;
    int y = L ? 24 : 340;
    caption(pg, _("Modo"), rx + 4, y);
    y += 34;
    int mw = (rw - 14) / 2, mh = L ? 72 : 84;
    for (int i = 0; i < MODES; i++) {
        S.m_mode[i] = button(pg, _(MODE_NAME[i]), rx + (i & 1) * (mw + 14), y + (i >> 1) * (mh + 12),
                             mw, mh, AOS_C_CARD, mode_cb, (void *)(intptr_t)i);
    }
    y += 2 * mh + 12 + 22;

    S.m_level_cap = caption(pg, _("Memoria de la placa"), rx + 4, y);
    int lvw = (rw - 3 * 10) / 4, lvh = L ? 60 : 68;
    for (int i = 0; i < LEVELS; i++) {
        S.m_level[i] = button(pg, _(LEVEL_NAME[i]), rx + i * (lvw + 10), y + 34, lvw, lvh,
                              AOS_C_CARD, level_cb, (void *)(intptr_t)i);
        lv_obj_set_style_text_font(lv_obj_get_child(S.m_level[i], 0), aos_font_small, 0);
    }
    S.m_desc = aos_label_boxed(pg, "", aos_font_body, AOS_C_DIM, rw - 8, 34 + lvh);
    lv_label_set_long_mode(S.m_desc, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(S.m_desc, LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_set_pos(S.m_desc, rx + 4, y + 8);
    lv_obj_remove_flag(S.m_desc, LV_OBJ_FLAG_CLICKABLE);
    y += 34 + lvh + 22;

    caption(pg, _("Tablero"), rx + 4, y);
    y += 34;
    int sw = (rw - 5 * 10) / 6, sh = L ? 84 : 96;
    for (int i = 0; i < SIZES; i++) {
        char t[16];
        snprintf(t, sizeof t, "%d×%d", SIZE_A[i], SIZE_B[i]);
        lv_obj_t *b = button(pg, NULL, rx + i * (sw + 10), y, sw, sh, AOS_C_CARD, size_cb, (void *)(intptr_t)i);
        lv_obj_t *l = label(b, t, aos_font_body, AOS_C_TEXT);
        lv_obj_align(l, LV_ALIGN_TOP_MID, 0, L ? 8 : 12);
        for (int k = 0; k < 3; k++) {
            lv_obj_t *im = lv_image_create(b);
            lv_obj_remove_flag(im, LV_OBJ_FLAG_CLICKABLE);
            lv_image_set_src(im, &S.star_img[1].dsc);
            lv_obj_align(im, LV_ALIGN_BOTTOM_MID, (k - 1) * 24, L ? -8 : -12);
            S.m_size_star[i][k] = im;
        }
        S.m_size[i] = b;
    }
    y += sh + 22;

    caption(pg, _("Tema"), rx + 4, y);
    y += 34;
    int thw = (rw - 4 * 10) / 5, thh = L ? 150 : 168;
    int tcw = L ? 62 : 70, tch = tcw * 4 / 3, tm = tcw / 12 + 4;
    for (int i = 0; i < MT_THEMES; i++) {
        lv_obj_t *b = button(pg, NULL, rx + i * (thw + 10), y, thw, thh, AOS_C_CARD, theme_cb, (void *)(intptr_t)i);
        lv_obj_set_style_radius(b, 22, 0);
        if (!S.thumb[i].data) mt_art_card(&S.thumb[i], tcw, tch, tm, i, -1);
        lv_obj_t *im = lv_image_create(b);
        lv_obj_remove_flag(im, LV_OBJ_FLAG_CLICKABLE);
        lv_image_set_src(im, &S.thumb[i].dsc);
        lv_obj_align(im, LV_ALIGN_TOP_MID, 0, 10 - tm);
        lv_obj_t *l = label(b, _(mt_theme_name(i)), aos_font_small, AOS_C_TEXT);
        lv_obj_set_width(l, thw - 8);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_align(l, LV_ALIGN_BOTTOM_MID, 0, -8);
        S.m_theme[i] = b;
    }
    y += thh + 24;

    /* the record and the play button */
    int py;
    if (L) {
        S.m_record = aos_label_boxed(pg, "", aos_font_body, AOS_C_DIM, lw, 80);
        lv_obj_set_pos(S.m_record, lx, 360);
        py = S.H - 150;
    } else {
        S.m_record = aos_label_boxed(pg, "", aos_font_body, AOS_C_DIM, W - 40, 44);
        lv_obj_set_pos(S.m_record, 20, y);
        py = y + 64;
        if (py > S.H - 150) py = S.H - 150;
    }
    lv_label_set_long_mode(S.m_record, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_remove_flag(S.m_record, LV_OBJ_FLAG_CLICKABLE);
    S.m_play = button(pg, _("Jugar"), lx + 40, py, lw - 80, 108, AOS_C_GREEN, play_cb, NULL);
    lv_obj_set_style_text_font(lv_obj_get_child(S.m_play, 0), aos_font_title, 0);
    menu_refresh();
}

/* -------------------------------------------------------------------------- */
/* Screens                                                                     */

static void root_size(void)
{
    lv_obj_update_layout(S.root);
    S.W = lv_obj_get_width(S.root);
    S.H = lv_obj_get_height(S.root);
    if (S.W <= 0 || S.H <= 0) aos_ui_app_area(&S.W, &S.H);
    S.land = S.W > S.H;
}

static void views_forget(void)
{
    for (int i = 0; i < MAX_CARDS; i++) {
        memset(&S.v[i], 0, sizeof(S.v[i]));
        S.v[i].slot = -1;
    }
    for (int i = 0; i < PREVIEW; i++) {
        memset(&S.pv[i], 0, sizeof(S.pv[i]));
        S.pv[i].slot = -1;
    }
    for (int i = 0; i < MODES; i++) S.m_mode[i] = NULL;
    for (int i = 0; i < LEVELS; i++) S.m_level[i] = NULL;
    for (int i = 0; i < SIZES; i++) {
        S.m_size[i] = NULL;
        for (int k = 0; k < 3; k++) S.m_size_star[i][k] = NULL;
    }
    for (int i = 0; i < MT_THEMES; i++) S.m_theme[i] = NULL;
    for (int i = 0; i < 3; i++) {
        S.box[i] = S.box_cap[i] = S.box_val[i] = NULL;
        S.ov_star[i] = NULL;
    }
    S.m_play = S.m_record = S.m_level_cap = S.m_desc = NULL;
    S.board = S.cursor = S.bot_cursor = S.msg = S.pause_btn = S.ov = S.confetti = S.page = NULL;
    for (int i = 0; i < SLOTS; i++) {
        S.g.slot_obj[i] = NULL;
        S.pg.slot_obj[i] = NULL;
        S.g.slot_owner[i] = -1;
        S.pg.slot_owner[i] = -1;
    }
}

/* Everything on screen from the state: the menu, or the game with whatever
 * panel it had up. Objects first, then the pictures they pointed at. */
static void ui_build(void)
{
    int ov = S.overlay;
    lv_obj_clean(S.root);
    views_forget();
    board_images_free();
    geom_free(&S.pg);
    if (S.in_game) {
        menu_images_free();
    }
    aos_pad_menu_clear(&S.pm);
    root_size();
    S.page = aos_page(S.root);
    lv_obj_remove_flag(S.page, LV_OBJ_FLAG_SCROLLABLE);
    S.overlay = OV_NONE;
    if (!S.in_game) {
        menu_build();
        return;
    }
    hud_build();
    board_layout_and_build();
    S.confetti = lv_obj_create(S.root);
    lv_obj_remove_style_all(S.confetti);
    lv_obj_set_size(S.confetti, S.W, S.H);
    lv_obj_remove_flag(S.confetti, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(S.confetti, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(S.confetti, confetti_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    if (!S.confetti_on) lv_obj_add_flag(S.confetti, LV_OBJ_FLAG_HIDDEN);
    hud_update();
    if (S.state == ST_OVER) {
        set_msg("", 0x8E8E93);
    } else {
        turn_msg();
    }
    if (ov == OV_PAUSE) {
        uint32_t tp = S.t_pause;
        pause_open();
        S.t_pause = tp;
    } else if (ov == OV_END) {
        end_open();
        S.ov_t0 = now_ms() - 5000;
    }
}

static void game_start(void)
{
    if (S.ov) {
        lv_obj_delete(S.ov);
        S.ov = NULL;
    }
    S.overlay = OV_NONE;
    S.confetti_on = false;
    game_new();
    ui_build();
    turn_msg();
    aos_pad_reset(&S.pad, now_ms());
}

static void go_menu(void)
{
    S.in_game = false;
    S.overlay = OV_NONE;
    S.confetti_on = false;
    ui_build();
    aos_pad_reset(&S.pad, now_ms());
}

/* -------------------------------------------------------------------------- */
/* The simulator's helper                                                      */

#ifdef AOS_SIM_BUILTIN
#include <stdlib.h>
/* MT_SIM_AUTO=<n> finds n pairs by itself (in the human's turns), and
 * MT_SIM_MISS=<percent> makes it miss now and then: for the screenshots and
 * for trying the end of a game without playing it. Not in the board's .so. */
static int      s_auto = -1, s_miss;
static uint32_t s_auto_at;

static void sim_auto(uint32_t now)
{
    if (s_auto < 0) {
        const char *e = getenv("MT_SIM_AUTO"), *m = getenv("MT_SIM_MISS");
        s_auto = e ? atoi(e) : 0;
        s_miss = m ? atoi(m) : 0;
    }
    if (s_auto <= 0 || !S.in_game || S.dealing || S.state != ST_PLAY || S.overlay || bot_turn()) return;
    if ((int32_t)(now - s_auto_at) < 0) return;
    if (S.npick == 0) {
        int down[MAX_CARDS], nd = 0;
        for (int i = 0; i < S.n; i++) {
            if (S.c[i].state == C_DOWN) down[nd++] = i;
        }
        if (nd) pick(down[rnd() % (uint32_t)nd]);
        s_auto_at = now + 420;
    } else if (S.npick == 1) {
        int want = S.c[S.pick[0]].sym, j = -1;
        bool miss = (int)(rnd() % 100) < s_miss;
        for (int k = 0; k < S.n; k++) {
            if (k == S.pick[0] || S.c[k].state != C_DOWN) continue;
            if ((S.c[k].sym == want) == miss) continue;
            j = k;
            break;
        }
        if (j < 0) {
            for (int k = 0; k < S.n; k++) {
                if (k != S.pick[0] && S.c[k].state == C_DOWN && S.c[k].sym == want) j = k;
            }
        }
        if (j >= 0) {
            if (S.c[j].sym == want) s_auto--;
            pick(j);
        }
        s_auto_at = now + 500;
    }
}
#endif

/* -------------------------------------------------------------------------- */
/* The frame                                                                   */

static void frame_body(uint32_t now);

/* The game's work per frame (not LVGL's drawing, which comes after), and
 * how many frames there were: in the log, as the other games do. */
static void frame_cb(lv_timer_t *t)
{
    (void)t;
    uint32_t now = now_ms();
    uint32_t t0 = (uint32_t)aos_hal_uptime_us();
    frame_body(now);
    uint32_t us = (uint32_t)aos_hal_uptime_us() - t0;
    S.perf_frames++;
    S.perf_us += us;
    if (us > S.perf_max_us) S.perf_max_us = us;
    if ((int32_t)(now - S.perf_t0) >= 5000) {
        if (S.in_game && S.perf_frames) {
            aos_hal_log("memotest", "%u frames in %u ms, game work %u us average, %u us at most (cards %dx%d)",
                        (unsigned)S.perf_frames, (unsigned)(now - S.perf_t0),
                        (unsigned)(S.perf_us / S.perf_frames), (unsigned)S.perf_max_us, S.g.cw, S.g.ch);
        }
        S.perf_t0 = now;
        S.perf_frames = S.perf_us = S.perf_max_us = 0;
    }
}

static void frame_body(uint32_t now)
{

    /* nothing moves under the system's panels */
    if (aos_ui_overlay() & ~AOS_UI_OVER_TOAST) {
        return;
    }

    aos_pad_update(&S.pad, now);
    if (S.pending_button) {
        S.pending_button = false;
        if (S.in_game && S.overlay == OV_NONE && S.state != ST_OVER) pause_open();
        else if (S.overlay == OV_PAUSE) overlay_close();
    }

    if (!S.in_game) {
        if (aos_pad_pressed(&S.pad, AOS_PAD_START)) {
            game_start();
            return;
        }
        aos_pad_menu_step(&S.pm, &S.pad);
        preview_step(now);
        return;
    }

    if (S.overlay != OV_NONE) {
        if (S.overlay == OV_PAUSE && aos_pad_pressed(&S.pad, AOS_PAD_B | AOS_PAD_START)) {
            overlay_close();
        } else if (S.overlay == OV_END && aos_pad_pressed(&S.pad, AOS_PAD_START)) {
            game_start();
            return;
        } else if (S.overlay == OV_END && aos_pad_pressed(&S.pad, AOS_PAD_B)) {
            go_menu();
            return;
        } else {
            aos_pad_menu_step(&S.pm, &S.pad);
        }
        if (!S.in_game) return;
        end_step(now);
        /* the win goes on under the results */
        for (int i = 0; i < S.n; i++) view_step(&S.g, &S.v[i], now);
        wave_step(now);
        confetti_step(now);
        return;
    }

    pad_game();
    if (!S.in_game || S.overlay != OV_NONE) return;

    if (!faces_render_one() && S.dealing) {
        S.deal_t0 = now + 60;
    }
    deal_step(now);
    for (int i = 0; i < S.n; i++) view_step(&S.g, &S.v[i], now);
    shake_step(now);
    wave_step(now);
    confetti_step(now);

    if (S.state == ST_JUDGE && (int32_t)(now - S.judge_at) >= 0) {
        judge(now);
    }
    bot_tick(now);
#ifdef AOS_SIM_BUILTIN
    sim_auto(now);
#endif
    hud_clock(now);

    if (S.state == ST_OVER && S.overlay == OV_NONE && (int32_t)(now - S.end_at) >= 0) {
        end_open();
    }
}

/* -------------------------------------------------------------------------- */
/* The app                                                                     */

static void *create(aos_app_t *self, lv_obj_t *root)
{
    (void)self;
    memset(&S, 0, sizeof(S));
    S.rng = (uint32_t)aos_hal_uptime_ms() * 2654435761u | 1u;
    S.root = root;
    prefs_load();
    mt_snd_enable(S.sound);
    mt_snd_open();
    lv_obj_set_style_bg_color(root, lv_color_hex(0x0B0B0E), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    ui_build();
    aos_pad_reset(&S.pad, now_ms());
    S.timer = lv_timer_create(frame_cb, 30, NULL);
    return &S;
}

static bool resize(aos_app_t *self, void *inst, lv_obj_t *root)
{
    (void)self;
    (void)inst;
    S.root = root;
    /* the moving things are brought to their end, then all is built again */
    S.dealing = false;
    S.shaking = false;
    S.waving = false;
    if (S.in_game && S.t_start == 0) S.t_start = now_ms();
    ui_build();
    return true;
}

static void destroy(aos_app_t *self, void *inst)
{
    (void)inst;
    if (S.timer) {
        lv_timer_delete(S.timer);
        S.timer = NULL;
    }
    mt_snd_close();
    if (self && self->root) {
        lv_obj_clean(self->root);
    }
    board_images_free();
    menu_images_free();
    memset(&S, 0, sizeof(S));
}

static void show(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    mt_snd_open();
}

static void hide(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    if (S.in_game && S.overlay == OV_NONE && S.state != ST_OVER) pause_open();
    mt_snd_close();
}

static bool back(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    if (!S.in_game) return false;
    if (S.overlay == OV_PAUSE) {
        go_menu();
        return true;
    }
    if (S.overlay == OV_END || S.state == ST_OVER) {
        go_menu();
        return true;
    }
    pause_open();
    return true;
}

static bool button_cb(aos_app_t *self, void *inst, int action)
{
    (void)self;
    (void)inst;
    if (action == AOS_BUTTON_CLICK && S.in_game) {
        S.pending_button = true;
        return true;
    }
    return false;
}

/* Two cards fanned out: one face down (the green back with its medallion)
 * and one face up with a red heart made of two circles and a square. */
static const uint8_t MT_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, -12, 3, 38, 52, 7, AIC_C_LIT(0x2E8B3E), 255),
    AIC_ROT(-130),
    AIC_INTO,
    AIC_RECT(AIC_CENTER, 0, 0, 30, 44, 5, AIC_C_LIT(0x3FA34D), 255),
    AIC_RECT(AIC_CENTER, 0, 0, 16, 16, AIC_CIRCLE, AIC_C_LIT(0xF4F1DE), 255),
    AIC_OUT,
    AIC_RECT(AIC_CENTER, 12, -2, 38, 52, 7, AIC_C_LIT(0xFFFDF8), 255),
    AIC_ROT(110),
    AIC_INTO,
    AIC_RECT(AIC_CENTER, 0, 3, 13, 13, 2, AIC_C_LIT(0xE8203A), 255),
    AIC_ROT(450),
    AIC_RECT(AIC_CENTER, -4, -2, 14, 14, AIC_CIRCLE, AIC_C_LIT(0xE8203A), 255),
    AIC_RECT(AIC_CENTER, 4, -2, 14, 14, AIC_CIRCLE, AIC_C_LIT(0xE8203A), 255),
    AIC_OUT,
    AIC_END
};

static bool memotest_init(aos_app_t *app)
{
    app->desc.id       = "demo.memotest";
    app->desc.name     = "Parejas";
    app->desc.icon     = LV_SYMBOL_IMAGE;
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0xFF6B8B;
    app->desc.color_b  = 0x7B2CBF;
    app->desc.flags    = AOS_APP_FLAG_FULLSCREEN | AOS_APP_FLAG_KEEP_AWAKE;
    app->desc.order    = 160;
    aos_icon_set_ops(app, MT_ICON, sizeof MT_ICON);

    app->create  = create;
    app->destroy = destroy;
    app->resize  = resize;
    app->show    = show;
    app->hide    = hide;
    app->back    = back;
    app->button  = button_cb;
    return true;
}

AOS_APP_ENTRY(memotest_init);
