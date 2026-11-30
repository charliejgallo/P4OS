/*
 * RUEDAS
 *
 * A puzzle of wheels and rings carrying coloured beads. A bead moves from
 * one wheel to another only through a crossing, the single point (or few
 * points) where two tracks meet; the goal is every colour on its own wheel
 * and a pearl on every crossing. 36 levels in nine layouts, each with its
 * least number of moves measured by a solver, and stars for getting close.
 * Ported from AmoledOS's watch game and redrawn for the P4's 720x1280.
 *
 * How it is put together:
 *
 *   rd_model   the geometry and the rules: tracks, slots, crossings, turns,
 *              the move count. No LVGL (tools/rd_harness.c solves with it).
 *   rd_levels  the levels: a layout and the turns that scramble it.
 *   rd_art     the wood, the tracks and the sprites, drawn in code.
 *   rd_snd     the sounds, synthesised.
 *
 * What is left here is the screen. The board is ONE canvas, RGB565 at 1:1,
 * the size of the screen: the wood is painted once per orientation and
 * kept, and a level copies it and carves its tracks in, on a worker with
 * half the rows on each core while a curtain hides it. Over the canvas are
 * lv_image objects: the spokes of each wheel with a free middle (turned with
 * it), the knobs, and one bead per slot. Turning a wheel moves its beads
 * and its spokes, and nothing else changes, so LVGL repaints only there.
 *
 * Input: drag a wheel round and the beads follow the finger; let go and it
 * settles on the nearest slot. A tap turns it one slot, clockwise on the
 * right half of the wheel and anticlockwise on the left. A gamepad (or the
 * phone as one) picks a wheel with the D-pad and turns it with A and B.
 */
#include "aos_app.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_pad.h"
#include "aos_pad_menu.h"
#include "aos_sys_glyphs.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include "rd_mem.h"

#include "rd_art.h"
#include "rd_levels.h"
#include "rd_model.h"
#include "rd_snd.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* --------------------------------------------------------------------------
 * Measurements and colours
 * -------------------------------------------------------------------------- */

#define MAX_LEVELS   40
#define STAR_S       26             /* the little stars, three to a strip   */
#define STRIP_W      (3 * STAR_S + 6)
#define STAR_M       44             /* the HUD's                             */
#define STAR_B       128            /* the win panel's                       */
#define THUMB        112
#define BTN          72
#define CONFETTI     28
#define FRAME_MS     16
#define TAP_PX       14             /* less than this and it was a tap       */

#define C_GOLD       0xFFC83D
#define C_CREAM      0xF3DDB5
#define C_WOODTXT    0xE3B57A
#define C_INK        0x3A2212
#define C_CARD       0x4A3020
#define C_CARD_LO    0x2E1C12
#define C_TILE       0xEBCB94
#define C_TILE_LO    0xC9965C
#define C_GREEN      0x34C759


typedef enum {
    ST_MENU = 0,
    ST_LOAD,        /* the curtain falls, the board is painted     */
    ST_PLAY,
    ST_CELEB,       /* the wheels' lap of honour and the hop       */
    ST_WIN,         /* the results                                 */
} rd_state_t;

typedef enum {
    AN_NONE = 0,
    AN_TURN,        /* a tap, a pad's turn, or a drag settling: counted */
    AN_UNDO,        /* the same, not counted                            */
} rd_anim_t;

typedef struct {
    uint8_t       *data;
    lv_image_dsc_t dsc;
} spr_t;

typedef struct {
    aos_app_t  *self;
    lv_obj_t   *root;
    int         W, H;
    bool        land;
    rd_state_t  state;
    bool        closing;

    /* --- kept --- */
    uint8_t     stars[MAX_LEVELS];
    uint8_t     best[MAX_LEVELS];
    bool        sound, marks;

    /* --- the level --- */
    int         level;
    rd_geom_t   geom;               /* design units: the rules       */
    rd_geom_t   sg;                 /* the same, in screen pixels    */
    rd_view_t   view;
    uint8_t     col[RD_MAX_SLOTS];
    uint8_t     obj_at[RD_MAX_SLOTS];
    rd_hist_t   hist;
    bool        lifted[RD_MAX_TRACKS];

    /* --- the canvas and its painting --- */
    uint16_t   *wood;               /* W*H, the wood alone           */
    uint16_t   *board;              /* W*H, the wood and the tracks  */
    int         wood_w, wood_h, wood_kind;
    volatile int job_done;
    volatile int job_phase;
    bool        job_wood, job_on_worker;
    uint32_t    load_t0;

    /* --- sprites --- */
    int         bead_d;
    bool        bead_marks;
    spr_t       bead[2][RD_NCOLORS];   /* seated, lifted */
    float       bead_c;
    spr_t       spokes[RD_MAX_TRACKS];
    spr_t       knob[RD_MAX_TRACKS];
    spr_t       strip[4];               /* 0..3 little stars lit */
    spr_t       star_m[2];              /* dim, lit */
    spr_t       star_b[2];
    spr_t       thumb[RD_LAY_COUNT];

    /* --- play page --- */
    lv_obj_t   *play;
    lv_obj_t   *canvas;
    lv_obj_t   *spokes_img[RD_MAX_TRACKS];
    lv_obj_t   *knob_img[RD_MAX_TRACKS];
    lv_obj_t   *bead_img[RD_MAX_SLOTS];
    lv_obj_t   *cursor;
    lv_obj_t   *lbl_title, *lbl_sub;
    lv_obj_t   *lbl_moves, *lbl_min;
    lv_obj_t   *hud_star[3];
    lv_obj_t   *btn_undo, *btn_restart, *btn_levels;

    /* --- the finger --- */
    bool        pressed, dragging;
    int         drag_track;
    float       drag_last_u, drag_acc;
    int         drag_tick;
    int         press_x, press_y;

    /* --- a turn --- */
    rd_anim_t   anim;
    int         anim_track;
    float       anim_from, anim_to;
    uint32_t    anim_t0, anim_ms;
    int         anim_tick;

    /* --- timelines --- */
    uint32_t    roll_t0;            /* beads rolling in            */
    bool        rolling;
    uint32_t    celeb_t0;
    int         celeb_spun;         /* wheels whose lap has begun   */
    uint32_t    win_t0;
    int         win_stars, win_shown;
    /* what the results' entrance last set, so it is set only on a change:
     * every style set invalidates the object, and the dim covers the
     * whole screen */
    int         win_dim_opa, win_panel_y, win_star_scale[3];
    bool        win_settled;
    int16_t     cf_w[CONFETTI];
    int         cover_dir;          /* +1 falling, -1 lifting, 0    */
    int         cover_opa;
    uint32_t    cover_t0;

    /* --- menu --- */
    lv_obj_t   *menu;
    lv_obj_t   *menu_scroll;
    lv_obj_t   *tile[MAX_LEVELS];
    lv_obj_t   *tile_num[MAX_LEVELS];
    lv_obj_t   *tile_strip[MAX_LEVELS];
    lv_obj_t   *tile_lock[MAX_LEVELS];
    lv_obj_t   *lbl_total;
    lv_obj_t   *btn_sound, *lbl_sound, *btn_marks, *lbl_marks;
    int         menu_sel;
    bool        menu_pad_shown;

    /* --- win --- */
    lv_obj_t   *win_dim;
    lv_obj_t   *win_panel;
    lv_obj_t   *win_title, *win_info, *win_note;
    lv_obj_t   *win_star_dim[3], *win_star[3];
    lv_obj_t   *btn_next, *btn_again, *btn_menu2;
    lv_obj_t   *confetti[CONFETTI];
    float       cf_x[CONFETTI], cf_y[CONFETTI], cf_vx[CONFETTI], cf_vy[CONFETTI], cf_ph[CONFETTI];
    bool        confetti_on;

    lv_obj_t   *cover;
    lv_timer_t *timer;
    lv_timer_t *sim_timer;

    /* --- gamepad --- */
    aos_pad_t      pad;
    aos_pad_menu_t pm;
    int            pad_track;
    bool           pad_used;

    /* --- measuring --- */
    uint32_t perf_t0, perf_frames, perf_us, perf_max_us;
    /* the win, from the laps to the last star settling: frames and the
     * longest gap between two, for the log */
    bool     wm_on;
    uint32_t wm_t0, wm_last, wm_frames, wm_worst, wm_work_max;
    uint32_t rng;
} rd_app_t;

static rd_app_t *A;

/* In the firmware's table but declared in a private header of LVGL's. */
extern void lv_image_cache_drop(const void *src);

/* --------------------------------------------------------------------------
 * Small things
 * -------------------------------------------------------------------------- */

static uint32_t now_ms(void)
{
    return (uint32_t)aos_hal_uptime_ms();
}

static uint32_t rnd(void)
{
    A->rng ^= A->rng << 13;
    A->rng ^= A->rng >> 17;
    A->rng ^= A->rng << 5;
    return A->rng;
}

static float frand(void)
{
    return (float)(rnd() & 0xFFFF) / 65535.0f;
}

static lv_obj_t *plain(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

static lv_obj_t *image(lv_obj_t *parent)
{
    lv_obj_t *im = lv_image_create(parent);
    lv_obj_remove_flag(im, LV_OBJ_FLAG_CLICKABLE);
    return im;
}

/* A round wooden button with a glyph of the system's symbol font. */
static lv_obj_t *round_btn(lv_obj_t *parent, const char *glyph, lv_event_cb_t cb)
{
    lv_obj_t *b = plain(parent);
    lv_obj_set_size(b, BTN, BTN);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x5C3A22), 0);
    lv_obj_set_style_bg_grad_color(b, lv_color_hex(0x37220F), 0);
    lv_obj_set_style_bg_grad_dir(b, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(0xB0814F), 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_border_opa(b, LV_OPA_70, 0);
    lv_obj_set_style_shadow_width(b, 14, 0);
    lv_obj_set_style_shadow_offset_y(b, 4, 0);
    lv_obj_set_style_shadow_opa(b, LV_OPA_50, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x8A5A34), LV_STATE_PRESSED);
    lv_obj_set_style_transform_scale(b, 236, LV_STATE_PRESSED);
    lv_obj_set_style_color_filter_opa(b, 0, LV_STATE_DISABLED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = label(b, &aos_sym_44, C_CREAM);
    lv_label_set_text(l, glyph);
    lv_obj_center(l);
    return b;
}

static lv_obj_t *text_btn(lv_obj_t *parent, const char *text, uint32_t c0, uint32_t c1,
                          uint32_t fg, int w, lv_event_cb_t cb)
{
    lv_obj_t *b = plain(parent);
    lv_obj_set_size(b, w, 80);
    lv_obj_set_style_radius(b, 40, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(c0), 0);
    lv_obj_set_style_bg_grad_color(b, lv_color_hex(c1), 0);
    lv_obj_set_style_bg_grad_dir(b, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_transform_scale(b, 240, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(b, LV_OPA_80, LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = label(b, aos_font_body, fg);
    lv_label_set_text(l, text);
    lv_obj_center(l);
    return b;
}

/* --------------------------------------------------------------------------
 * Sprites
 * -------------------------------------------------------------------------- */

static bool spr_alloc(spr_t *s, int w, int h)
{
    s->data = PS_MALLOC((size_t)w * h * 3);
    if (!s->data) {
        return false;
    }
    memset(&s->dsc, 0, sizeof(s->dsc));
    s->dsc.header.magic  = LV_IMAGE_HEADER_MAGIC;
    s->dsc.header.cf     = LV_COLOR_FORMAT_RGB565A8;
    s->dsc.header.w      = (uint32_t)w;
    s->dsc.header.h      = (uint32_t)h;
    s->dsc.header.stride = (uint32_t)(w * 2);
    s->dsc.data_size     = (uint32_t)(w * h * 3);
    s->dsc.data          = s->data;
    return true;
}

/* Only once nothing points at it any more: LVGL may have it cached. */
static void spr_free(spr_t *s)
{
    if (s->data) {
        lv_image_cache_drop(&s->dsc);
        PS_FREE(s->data);
    }
    memset(s, 0, sizeof(*s));
}

static bool make_static_art(void)
{
    spr_t lit, dim;
    if (!spr_alloc(&lit, STAR_S, STAR_S) || !spr_alloc(&dim, STAR_S, STAR_S)) {
        return false;
    }
    rd_art_star(lit.data, STAR_S, true);
    rd_art_star(dim.data, STAR_S, false);
    for (int n = 0; n < 4; n++) {
        if (!spr_alloc(&A->strip[n], STRIP_W, STAR_S)) return false;
        uint8_t *buf = A->strip[n].data;
        memset(buf, 0, (size_t)STRIP_W * STAR_S * 3);
        for (int k = 0; k < 3; k++) {
            const uint8_t *src = (k < n) ? lit.data : dim.data;
            const int x0 = k * (STAR_S + 3);
            for (int y = 0; y < STAR_S; y++) {
                memcpy(buf + ((size_t)y * STRIP_W + x0) * 2, src + (size_t)y * STAR_S * 2, STAR_S * 2);
                memcpy(buf + (size_t)STRIP_W * STAR_S * 2 + (size_t)y * STRIP_W + x0,
                       src + STAR_S * STAR_S * 2 + (size_t)y * STAR_S, STAR_S);
            }
        }
    }
    PS_FREE(lit.data);
    PS_FREE(dim.data);
    for (int k = 0; k < 2; k++) {
        if (!spr_alloc(&A->star_m[k], STAR_M, STAR_M)) return false;
        rd_art_star(A->star_m[k].data, STAR_M, k == 1);
        if (!spr_alloc(&A->star_b[k], STAR_B, STAR_B)) return false;
        rd_art_star(A->star_b[k].data, STAR_B, k == 1);
    }
    for (int L = 0; L < RD_LAY_COUNT; L++) {
        rd_geom_t g;
        if (!rd_geom_build(&g, L) || !spr_alloc(&A->thumb[L], THUMB, THUMB)) return false;
        rd_art_thumb(A->thumb[L].data, THUMB, &g);
    }
    return true;
}

/* The beads for this level's diameter: made again only when it (or the
 * marks) changed. The new ones go on the images before the old ones go. */
static void make_beads(void)
{
    const int d = A->sg.bead_d;
    if (d == A->bead_d && A->marks == A->bead_marks && A->bead[0][0].data) {
        return;
    }
    spr_t old[2][RD_NCOLORS];
    memcpy(old, A->bead, sizeof(old));
    const int size = rd_art_bead_size(d);
    for (int l = 0; l < 2; l++) {
        for (int c = 0; c < RD_NCOLORS; c++) {
            if (!spr_alloc(&A->bead[l][c], size, size)) {
                A->bead[l][c] = old[l][c];      /* keep the old ones */
                memset(&old[l][c], 0, sizeof(spr_t));
                continue;
            }
            rd_art_bead(A->bead[l][c].data, d, c, l == 1, A->marks);
        }
    }
    A->bead_d     = d;
    A->bead_marks = A->marks;
    A->bead_c     = rd_art_bead_center(d);
    for (int s = 0; s < RD_MAX_SLOTS; s++) {
        lv_image_set_src(A->bead_img[s], NULL);
    }
    for (int l = 0; l < 2; l++) {
        for (int c = 0; c < RD_NCOLORS; c++) {
            spr_free(&old[l][c]);
        }
    }
}

/* --------------------------------------------------------------------------
 * Kept: stars (two bits a level, fifteen a key), best moves (a byte, four a
 * key), and the switches.
 * -------------------------------------------------------------------------- */

static int32_t pref_i32(const char *k, int32_t def)
{
    int32_t v = def;
    aos_hal_pref_get_i32(k, &v);
    return v;
}

static void load_prefs(void)
{
    char key[16];
    for (int w = 0; w < 3; w++) {
        snprintf(key, sizeof(key), "ruedas_s%d", w);
        uint32_t v = (uint32_t)pref_i32(key, 0);
        for (int i = 0; i < 15 && w * 15 + i < MAX_LEVELS; i++) {
            A->stars[w * 15 + i] = (uint8_t)((v >> (2 * i)) & 3);
        }
    }
    for (int w = 0; w < MAX_LEVELS / 4; w++) {
        snprintf(key, sizeof(key), "ruedas_b%d", w);
        uint32_t v = (uint32_t)pref_i32(key, 0);
        for (int i = 0; i < 4; i++) {
            A->best[w * 4 + i] = (uint8_t)((v >> (8 * i)) & 255);
        }
    }
    A->sound = pref_i32("ruedas_snd", 1) != 0;
    A->marks = pref_i32("ruedas_mark", 0) != 0;
}

static void save_progress(void)
{
    char key[16];
    for (int w = 0; w < 3; w++) {
        uint32_t v = 0;
        for (int i = 0; i < 15 && w * 15 + i < MAX_LEVELS; i++) {
            v |= (uint32_t)(A->stars[w * 15 + i] & 3) << (2 * i);
        }
        snprintf(key, sizeof(key), "ruedas_s%d", w);
        aos_hal_pref_set_i32(key, (int32_t)v);
    }
    for (int w = 0; w < MAX_LEVELS / 4; w++) {
        uint32_t v = 0;
        for (int i = 0; i < 4; i++) {
            v |= (uint32_t)A->best[w * 4 + i] << (8 * i);
        }
        snprintf(key, sizeof(key), "ruedas_b%d", w);
        aos_hal_pref_set_i32(key, (int32_t)v);
    }
}

/* A level opens when the one before it is solved; one already solved stays
 * open whatever happened to the others. */
static bool unlocked(int i)
{
    return i == 0 || A->stars[i] > 0 || A->stars[i - 1] > 0;
}

static int next_to_play(void)
{
    for (int i = 0; i < rd_level_count(); i++) {
        if (A->stars[i] == 0 && unlocked(i)) return i;
    }
    for (int i = 0; i < rd_level_count(); i++) {
        if (A->stars[i] < 3) return i;
    }
    return 0;
}

/* --------------------------------------------------------------------------
 * The beads on the board
 * -------------------------------------------------------------------------- */

static void place_bead(int obj, float x, float y)
{
    /* floorf, not lroundf: lroundf is not in the firmware's symbol table. */
    lv_obj_set_pos(A->bead_img[obj], (int32_t)floorf(x - A->bead_c + 0.5f),
                   (int32_t)floorf(y - A->bead_c + 0.5f));
}

static void place_all(void)
{
    for (int s = 0; s < A->sg.nslots; s++) {
        place_bead(A->obj_at[s], A->sg.sx[s], A->sg.sy[s]);
    }
}

static void spokes_angle(int t, float f)
{
    if (!A->spokes_img[t] || !A->spokes[t].data) return;
    float deg = f * 360.0f / (float)A->sg.tr[t].n;
    deg = fmodf(deg, 360.0f);
    if (deg < 0) deg += 360.0f;
    lv_image_set_rotation(A->spokes_img[t], (int32_t)(deg * 10.0f));
}

/* Track t drawn turned 'f' slots from where its beads are. */
static void show_track(int t, float f)
{
    const rd_track_t *tr = &A->sg.tr[t];
    for (int k = 0; k < tr->n; k++) {
        float x, y;
        rd_track_point(tr, (float)k + f, &x, &y);
        place_bead(A->obj_at[A->sg.cyc[t][k]], x, y);
    }
    spokes_angle(t, f);
}

/* A wheel in hand: its beads come off the board (the lifted sprites, with
 * the shadow further away) and over the others, which they pass close to
 * near a crossing. */
static void lift_track(int t, bool up)
{
    A->lifted[t] = up;
    for (int k = 0; k < A->sg.tr[t].n; k++) {
        int s = A->sg.cyc[t][k];
        lv_obj_t *o = A->bead_img[A->obj_at[s]];
        lv_image_set_src(o, &A->bead[up ? 1 : 0][A->col[s]].dsc);
        if (up) lv_obj_move_foreground(o);
    }
    if (up && A->cursor) lv_obj_move_foreground(A->cursor);
}

static void seat_all(void)
{
    for (int s = 0; s < A->sg.nslots; s++) {
        lv_image_set_src(A->bead_img[A->obj_at[s]], &A->bead[0][A->col[s]].dsc);
    }
    for (int t = 0; t < RD_MAX_TRACKS; t++) A->lifted[t] = false;
}

static void update_hud(void)
{
    const rd_level_t *lv = rd_level_get(A->level);
    char buf[48];
    snprintf(buf, sizeof(buf), "%d", A->hist.len);
    lv_label_set_text(A->lbl_moves, buf);
    snprintf(buf, sizeof(buf), "%d", lv->min);
    lv_label_set_text(A->lbl_min, buf);
    int st = rd_stars(A->hist.len, lv->min);
    for (int k = 0; k < 3; k++) {
        lv_image_set_src(A->hud_star[k], &A->star_m[k < st ? 1 : 0].dsc);
    }
    if (A->hist.len > 0) {
        lv_obj_remove_state(A->btn_undo, LV_STATE_DISABLED);
        lv_obj_set_style_opa(A->btn_undo, LV_OPA_COVER, 0);
    } else {
        lv_obj_add_state(A->btn_undo, LV_STATE_DISABLED);
        lv_obj_set_style_opa(A->btn_undo, LV_OPA_40, 0);
    }
}

/* The gamepad's frame round the chosen wheel. */
static void place_cursor(void)
{
    if (!A->cursor) return;
    if (!A->pad_used || A->state != ST_PLAY || A->pad_track >= A->sg.ntracks) {
        lv_obj_add_flag(A->cursor, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    const rd_track_t *tr = &A->sg.tr[A->pad_track];
    float m = tr->rad + (float)A->sg.bead_d * 0.5f + 10.0f;
    lv_obj_set_size(A->cursor, (int32_t)(2 * m), (int32_t)(2 * m + tr->len));
    lv_obj_set_pos(A->cursor, (int32_t)(tr->cx - m), (int32_t)(tr->cy - tr->len * 0.5f - m));
    lv_obj_set_style_radius(A->cursor, (int32_t)m, 0);
    lv_obj_remove_flag(A->cursor, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(A->cursor);
}

/* --------------------------------------------------------------------------
 * Painting a level: on the worker, half the rows on each core
 * -------------------------------------------------------------------------- */

static void paint_part(void *arg, int part)
{
    (void)arg;
    const int H = A->view.H;
    const int y0 = part ? H / 2 : 0, y1 = part ? H : H / 2;
    if (A->job_phase == 0) {
        rd_art_wood(A->wood, &A->view, y0, y1);
    } else {
        rd_art_tracks(A->board, &A->view, &A->sg, y0, y1);
    }
}

static void paint_halves(void)
{
    if (!A->job_on_worker || !aos_hal_worker_split(paint_part, NULL)) {
        paint_part(NULL, 0);
        paint_part(NULL, 1);
    }
}

static void paint_job(void *arg)
{
    (void)arg;
    if (A->job_wood) {
        A->job_phase = 0;
        paint_halves();
    }
    memcpy(A->board, A->wood, (size_t)A->view.W * A->view.H * 2);
    A->job_phase = 1;
    paint_halves();
    A->job_done = 1;
}

static void prepare_paint(void)
{
    const rd_level_t *lv = rd_level_get(A->level);
    rd_geom_build(&A->geom, lv->layout);
    rd_art_view(&A->view, A->W, A->H);
    A->view.mat = rd_art_material(lv->layout);
    rd_art_fit(&A->geom, &A->view, &A->sg, 2.6f);
    A->job_wood = !(A->wood_w == A->W && A->wood_h == A->H && A->wood_kind == A->view.mat.wood);
    A->wood_w = A->W;
    A->wood_h = A->H;
    A->wood_kind = A->view.mat.wood;
    A->job_done = 0;
    A->job_on_worker = false;
    A->load_t0 = now_ms();
}

static void start_paint(void)
{
    prepare_paint();
    A->job_on_worker = aos_hal_worker_start("ruedas", paint_job, NULL, 6144);
    if (!A->job_on_worker) {
        paint_job(NULL);        /* another app has the worker: here, then */
    }
}

/* --------------------------------------------------------------------------
 * Opening a level, once painted
 * -------------------------------------------------------------------------- */

static void hubs_free(void)
{
    for (int t = 0; t < RD_MAX_TRACKS; t++) {
        if (A->spokes_img[t]) lv_image_set_src(A->spokes_img[t], NULL);
        if (A->knob_img[t]) lv_image_set_src(A->knob_img[t], NULL);
        spr_free(&A->spokes[t]);
        spr_free(&A->knob[t]);
    }
}

static void make_hubs(void)
{
    hubs_free();
    for (int t = 0; t < RD_MAX_TRACKS; t++) {
        lv_obj_add_flag(A->spokes_img[t], LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(A->knob_img[t], LV_OBJ_FLAG_HIDDEN);
        if (t >= A->sg.ntracks) continue;
        float pr = rd_art_plate_radius(&A->view, &A->sg, t);
        if (pr <= 0.0f) continue;
        const rd_track_t *tr = &A->sg.tr[t];
        int kr = rd_art_knob_radius(pr);
        if (tr->len == 0.0f) {
            int ss = rd_art_spokes_size(pr);
            if (spr_alloc(&A->spokes[t], ss, ss)) {
                rd_art_spokes(A->spokes[t].data, pr, tr->n, tr->phase, kr, A->view.mat.steel);
                lv_obj_t *im = A->spokes_img[t];
                lv_image_set_src(im, &A->spokes[t].dsc);
                lv_image_set_pivot(im, ss / 2, ss / 2);
                lv_image_set_rotation(im, 0);
                lv_obj_set_pos(im, (int32_t)(tr->cx - (float)ss * 0.5f), (int32_t)(tr->cy - (float)ss * 0.5f));
                lv_obj_remove_flag(im, LV_OBJ_FLAG_HIDDEN);
            }
        }
        int ks = rd_art_knob_size(kr);
        if (spr_alloc(&A->knob[t], ks, ks)) {
            rd_art_knob(A->knob[t].data, kr, t, A->view.mat.steel);
            lv_obj_t *im = A->knob_img[t];
            lv_image_set_src(im, &A->knob[t].dsc);
            lv_obj_set_pos(im, (int32_t)(tr->cx - (float)kr - 3.0f), (int32_t)(tr->cy - (float)kr - 3.0f));
            lv_obj_remove_flag(im, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void level_painted(void)
{
    const rd_level_t *lv = rd_level_get(A->level);
    aos_hal_log("ruedas", "level %d (%s): board painted in %u ms%s, scale %.2f, bead %d px",
                A->level + 1, rd_layout_name(lv->layout), (unsigned)(now_ms() - A->load_t0),
                A->job_wood ? " with the wood" : "", (double)A->view.s, A->sg.bead_d);
    lv_obj_invalidate(A->canvas);
    make_beads();
    make_hubs();

    rd_reset(&A->geom, A->col);
    rd_apply_scramble(&A->geom, A->col, lv->scramble);
    rd_hist_clear(&A->hist);
    for (int s = 0; s < RD_MAX_SLOTS; s++) {
        if (s < A->sg.nslots) {
            A->obj_at[s] = (uint8_t)s;
            lv_image_set_src(A->bead_img[s], &A->bead[0][A->col[s]].dsc);
            lv_obj_remove_flag(A->bead_img[s], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(A->bead_img[s], LV_OBJ_FLAG_HIDDEN);
        }
    }
    for (int t = 0; t < RD_MAX_TRACKS; t++) A->lifted[t] = false;

    char buf[48];
    snprintf(buf, sizeof(buf), _("Nivel %d"), A->level + 1);
    lv_label_set_text(A->lbl_title, buf);
    snprintf(buf, sizeof(buf), _("%s · %d ruedas"), _(rd_layout_name(lv->layout)), A->geom.ntracks);
    lv_label_set_text(A->lbl_sub, buf);
    update_hud();
    if (A->pad_track >= A->sg.ntracks) A->pad_track = 0;

    A->state   = ST_PLAY;
    A->anim    = AN_NONE;
    A->rolling = true;
    A->roll_t0 = now_ms();
    for (int t = 0; t < A->sg.ntracks; t++) show_track(t, -1.5f);
    place_cursor();
    A->cover_dir = -1;
    A->cover_t0  = now_ms();
    rd_snd_play(RD_SND_ROLL, 0);
}

/* --------------------------------------------------------------------------
 * Turning
 * -------------------------------------------------------------------------- */

static void celebrate(void);

/* The turn is over: the colours and the bead objects move to their new
 * slots, and the move is counted (or uncounted, for an undo). */
static void commit_turn(int t, int k, bool count)
{
    const int n = A->sg.tr[t].n;
    k %= n;
    if (k < 0) k += n;
    int pearls_before = 0, pearls_after = 0;
    for (int s = 0; s < A->sg.nslots; s++) {
        if (A->sg.owner2[s] >= 0 && A->col[s] == RD_PEARL) pearls_before++;
    }
    if (k != 0) {
        rd_rotate(&A->geom, A->col, t, k);
        rd_rotate(&A->geom, A->obj_at, t, k);
        if (count) {
            rd_hist_push(&A->hist, &A->geom, t, k);
        }
    }
    for (int s = 0; s < A->sg.nslots; s++) {
        if (A->sg.owner2[s] >= 0 && A->col[s] == RD_PEARL) pearls_after++;
    }
    lift_track(t, false);
    show_track(t, 0.0f);
    update_hud();
    rd_snd_play(RD_SND_SEAT, 0);
    if (pearls_after > pearls_before) {
        rd_snd_play(RD_SND_PEARL, pearls_after);
    }

    if (A->state == ST_PLAY && rd_solved(&A->geom, A->col)) {
        celebrate();
    }
}

static float ease_out_back(float t)
{
    const float c1 = 1.5f, c3 = c1 + 1.0f;
    float u = t - 1.0f;
    return 1.0f + c3 * u * u * u + c1 * u * u;
}

static float ease_in_out(float t)
{
    return t < 0.5f ? 4.0f * t * t * t : 1.0f - powf(-2.0f * t + 2.0f, 3.0f) * 0.5f;
}

static void start_turn(rd_anim_t kind, int t, float from, float to, uint32_t ms)
{
    A->anim       = kind;
    A->anim_track = t;
    A->anim_from  = from;
    A->anim_to    = to;
    A->anim_t0    = now_ms();
    A->anim_ms    = ms;
    A->anim_tick  = (int)floorf(from + 0.5f);
    if (!A->lifted[t]) lift_track(t, true);
}

/* A turn in flight is finished at once when the finger comes back: the
 * next move should never wait for the last one's animation. */
static void finish_anim(void)
{
    if (A->anim == AN_TURN || A->anim == AN_UNDO) {
        rd_anim_t kind = A->anim;
        A->anim = AN_NONE;
        commit_turn(A->anim_track, (int)floorf(A->anim_to + 0.5f), kind == AN_TURN);
    }
}

static void finish_roll(void)
{
    if (!A->rolling) return;
    A->rolling = false;
    for (int t = 0; t < A->sg.ntracks; t++) show_track(t, 0.0f);
}

static void turn_by(int t, int dir)
{
    finish_roll();
    finish_anim();
    if (A->state != ST_PLAY) return;
    start_turn(AN_TURN, t, 0.0f, (float)dir, 300);
}

static void anim_step(uint32_t now)
{
    if (A->anim == AN_NONE) return;
    float t = (float)(now - A->anim_t0) / (float)A->anim_ms;
    if (t > 1.0f) t = 1.0f;
    float f = A->anim_from + (A->anim_to - A->anim_from) * ease_out_back(t);
    show_track(A->anim_track, f);
    int tick = (int)floorf(f + 0.5f);
    if (tick != A->anim_tick && t < 1.0f) {
        A->anim_tick = tick;
        rd_snd_play(RD_SND_TICK, 0);
    }
    if (t >= 1.0f) {
        finish_anim();
    }
}

static void roll_step(uint32_t now)
{
    if (!A->rolling) return;
    bool done = true;
    for (int t = 0; t < A->sg.ntracks; t++) {
        float lt = (float)((int32_t)(now - A->roll_t0) - 90 * t) / 620.0f;
        if (lt < 0) { done = false; continue; }
        if (lt > 1) lt = 1;
        else done = false;
        show_track(t, -1.5f + 1.5f * ease_out_back(lt));
    }
    if (done) finish_roll();
}

/* --------------------------------------------------------------------------
 * The finger
 * -------------------------------------------------------------------------- */

/* Which track a press belongs to: the one whose groove is nearest, if it is
 * near enough; else the one it is inside of (the knob, the plate). */
static int track_at(float x, float y)
{
    const rd_geom_t *g = &A->sg;
    int   best = -1;
    float bd   = (float)g->bead_d * 1.1f;
    for (int t = 0; t < g->ntracks; t++) {
        float d = fabsf(rd_track_spine_dist(&g->tr[t], x, y) - g->tr[t].rad);
        if (d < bd) {
            bd   = d;
            best = t;
        }
    }
    if (best >= 0) {
        return best;
    }
    float inner = 1e9f;
    for (int t = 0; t < g->ntracks; t++) {
        float sd = rd_track_spine_dist(&g->tr[t], x, y);
        if (sd < g->tr[t].rad && sd < inner) {
            inner = sd;
            best  = t;
        }
    }
    return best;
}

static float wrap_half(float d, int n)
{
    float h = (float)n * 0.5f;
    while (d > h)  d -= (float)n;
    while (d < -h) d += (float)n;
    return d;
}

static void board_press(int x, int y)
{
    finish_roll();
    finish_anim();
    if (A->state != ST_PLAY) {
        return;
    }
    int t = track_at((float)x, (float)y);
    if (t < 0) {
        return;
    }
    A->pressed     = true;
    A->dragging    = false;
    A->drag_track  = t;
    A->drag_acc    = 0.0f;
    A->drag_tick   = 0;
    A->press_x     = x;
    A->press_y     = y;
    A->drag_last_u = rd_track_project(&A->sg.tr[t], (float)x, (float)y, NULL);
}

static void board_move(int x, int y)
{
    if (!A->pressed || A->state != ST_PLAY) {
        return;
    }
    const rd_track_t *tr = &A->sg.tr[A->drag_track];
    float u = rd_track_project(tr, (float)x, (float)y, NULL);
    A->drag_acc   += wrap_half(u - A->drag_last_u, tr->n);
    A->drag_last_u = u;

    if (!A->dragging) {
        int dx = x - A->press_x, dy = y - A->press_y;
        if (dx * dx + dy * dy < TAP_PX * TAP_PX) {
            return;
        }
        A->dragging = true;
        lift_track(A->drag_track, true);
        rd_snd_play(RD_SND_LIFT, 0);
    }
    show_track(A->drag_track, A->drag_acc);
    int tick = (int)floorf(A->drag_acc + 0.5f);
    if (tick != A->drag_tick) {
        A->drag_tick = tick;
        rd_snd_play(RD_SND_TICK, 0);
    }
}

static void board_release(int x, int y)
{
    (void)y;
    if (!A->pressed) {
        return;
    }
    A->pressed = false;
    if (A->state != ST_PLAY) {
        return;
    }
    const int t = A->drag_track;
    if (A->dragging) {
        float to = roundf(A->drag_acc);
        start_turn(AN_TURN, t, A->drag_acc, to, 140 + (uint32_t)(fabsf(to - A->drag_acc) * 220.0f));
    } else {
        /* A tap: one slot, clockwise on the right half of the wheel. */
        int dir = ((float)x >= A->sg.tr[t].cx) ? 1 : -1;
        start_turn(AN_TURN, t, 0.0f, (float)dir, 300);
    }
}

static void board_event(lv_event_t *e)
{
    if (!A || A->closing) {
        return;
    }
    lv_indev_t *indev = lv_indev_active();
    if (!indev) {
        return;
    }
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    lv_area_t c;
    lv_obj_get_coords(A->play, &c);
    int x = p.x - c.x1, y = p.y - c.y1;
    switch (lv_event_get_code(e)) {
    case LV_EVENT_PRESSED:
        board_press(x, y);
        break;
    case LV_EVENT_PRESSING:
        board_move(x, y);
        break;
    case LV_EVENT_RELEASED:
    case LV_EVENT_PRESS_LOST:
        board_release(x, y);
        break;
    default:
        break;
    }
}

/* --------------------------------------------------------------------------
 * Winning
 * -------------------------------------------------------------------------- */

static void show_win(void);

static void celebrate(void)
{
    const rd_level_t *lv = rd_level_get(A->level);
    int st = rd_stars(A->hist.len, lv->min);
    A->win_stars = st;
    bool better = st > A->stars[A->level];
    if (better) A->stars[A->level] = (uint8_t)st;
    int mv = A->hist.len > 255 ? 255 : A->hist.len;
    if (A->best[A->level] == 0 || mv < A->best[A->level]) {
        A->best[A->level] = (uint8_t)mv;
        better = true;
    }
    if (better) save_progress();
    A->state      = ST_CELEB;
    A->celeb_t0   = now_ms();
    A->wm_on      = true;
    A->wm_t0      = A->wm_last = A->celeb_t0;
    A->wm_frames  = A->wm_worst = A->wm_work_max = 0;
    A->celeb_spun = 0;
    if (A->cursor) lv_obj_add_flag(A->cursor, LV_OBJ_FLAG_HIDDEN);
}

/* Each wheel goes once round in turn (a whole lap leaves every bead where
 * it was), then every bead hops off its track in a wave. */
#define CELEB_STAGGER 170
#define CELEB_LAP     760
#define CELEB_HOP     800

static void celeb_step(uint32_t now)
{
    const int nt = A->sg.ntracks;
    int32_t el = (int32_t)(now - A->celeb_t0);
    for (int t = 0; t < nt; t++) {
        int32_t lt = el - CELEB_STAGGER * t;
        if (lt < 0) continue;
        if (A->celeb_spun <= t) {
            A->celeb_spun = t + 1;
            lift_track(t, true);
            rd_snd_play(RD_SND_SPIN, t);
        }
        if (lt <= CELEB_LAP) {
            float f = ease_in_out((float)lt / (float)CELEB_LAP) * (float)A->sg.tr[t].n;
            show_track(t, f);
        } else if (A->lifted[t]) {
            show_track(t, 0.0f);
            lift_track(t, false);
        }
    }
    int32_t hop0 = CELEB_STAGGER * (nt - 1) + CELEB_LAP + 60;
    if (el >= hop0) {
        float t = (float)(el - hop0) / (float)CELEB_HOP;
        if (t > 1) t = 1;
        for (int tr = 0; tr < nt; tr++) {
            const rd_track_t *T = &A->sg.tr[tr];
            for (int k = 0; k < T->n; k++) {
                int s = A->sg.cyc[tr][k];
                if (A->sg.owner[s] != tr) continue;      /* a crossing hops once */
                float local = (t - 0.45f * (float)k / (float)T->n) / 0.4f;
                float h = (local > 0.0f && local < 1.0f)
                        ? sinf(local * 3.14159f) * (float)A->sg.bead_d * 0.22f : 0.0f;
                float nx, ny;
                rd_track_normal(T, (float)k, &nx, &ny);
                place_bead(A->obj_at[s], A->sg.sx[s] + nx * h, A->sg.sy[s] + ny * h);
            }
        }
        if (t >= 1.0f) {
            place_all();
            seat_all();
            show_win();
        }
    }
}

static void confetti_start(void)
{
    static const uint32_t CC[] = { 0xE0262E, 0x1E6FEA, 0xF6C21A, 0x23A84A, 0x9A3FD0, 0xF1EADF, 0xFFC83D };
    for (int i = 0; i < CONFETTI; i++) {
        lv_obj_t *o = A->confetti[i];
        A->cf_x[i]  = frand() * (float)A->W;
        A->cf_y[i]  = -40.0f - frand() * (float)A->H * 0.6f;
        A->cf_vx[i] = (frand() - 0.5f) * 0.12f;
        A->cf_vy[i] = 0.25f + frand() * 0.25f;
        A->cf_ph[i] = frand() * 6.28f;
        lv_obj_set_style_bg_color(o, lv_color_hex(CC[i % 7]), 0);
        A->cf_w[i] = -1;
        lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(o);
    }
    A->confetti_on = true;
}

static void confetti_stop(void)
{
    for (int i = 0; i < CONFETTI; i++) {
        if (A->confetti[i]) lv_obj_add_flag(A->confetti[i], LV_OBJ_FLAG_HIDDEN);
    }
    A->confetti_on = false;
}

static void confetti_step(uint32_t dt)
{
    if (!A->confetti_on) return;
    bool any = false;
    for (int i = 0; i < CONFETTI; i++) {
        if (A->cf_y[i] >= (float)A->H + 20) continue;     /* fallen: left alone */
        A->cf_ph[i] += 0.006f * (float)dt;
        A->cf_x[i]  += (A->cf_vx[i] + 0.05f * sinf(A->cf_ph[i] * 0.7f)) * (float)dt;
        A->cf_y[i]  += A->cf_vy[i] * (float)dt;
        any = true;
        /* a piece of paper turning: its width follows a cosine */
        int w = (int)(3.0f + 9.0f * fabsf(cosf(A->cf_ph[i])));
        if (w != A->cf_w[i]) {
            A->cf_w[i] = (int16_t)w;
            lv_obj_set_size(A->confetti[i], w, 16);
        }
        lv_obj_set_pos(A->confetti[i], (int32_t)A->cf_x[i] - w / 2, (int32_t)A->cf_y[i]);
    }
    if (!any) confetti_stop();
}

static void show_win(void)
{
    const rd_level_t *lv = rd_level_get(A->level);
    const int moves = A->hist.len, st = A->win_stars;
    const bool last = A->level + 1 >= rd_level_count();

    lv_label_set_text(A->win_title, st == 3 ? _("¡Perfecto!") : st == 2 ? _("¡Muy bien!") : _("¡Resuelto!"));
    char buf[96];
    snprintf(buf, sizeof(buf),
             moves == 1 ? _("%d movimiento · mínimo %d") : _("%d movimientos · mínimo %d"),
             moves, lv->min);
    lv_label_set_text(A->win_info, buf);
    if (st < 3) {
        snprintf(buf, sizeof(buf), _("Se puede en %d. Tu récord: %d."), lv->min, A->best[A->level]);
    } else if (last) {
        snprintf(buf, sizeof(buf), "%s", _("Ése era el último nivel."));
    } else {
        snprintf(buf, sizeof(buf), "%s", _("Tan pocos como se puede."));
    }
    lv_label_set_text(A->win_note, buf);
    for (int k = 0; k < 3; k++) {
        lv_obj_add_flag(A->win_star[k], LV_OBJ_FLAG_HIDDEN);
    }
    if (last) lv_obj_add_flag(A->btn_next, LV_OBJ_FLAG_HIDDEN);
    else      lv_obj_remove_flag(A->btn_next, LV_OBJ_FLAG_HIDDEN);

    A->win_dim_opa = 0;
    A->win_panel_y = A->H;
    A->win_settled = false;
    for (int k = 0; k < 3; k++) A->win_star_scale[k] = -1;
    lv_obj_set_style_bg_opa(A->win_dim, 0, 0);
    lv_obj_remove_flag(A->win_dim, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(A->win_panel, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_translate_y(A->win_panel, A->H, 0);
    lv_obj_move_foreground(A->win_dim);
    lv_obj_move_foreground(A->win_panel);
    A->state     = ST_WIN;
    A->win_t0    = now_ms();
    A->win_shown = 0;
    rd_snd_play(RD_SND_WIN, 0);
    confetti_start();

    lv_obj_t *items[3];
    int n = 0;
    items[n++] = A->btn_menu2;
    items[n++] = A->btn_again;
    if (!last) items[n++] = A->btn_next;
    aos_pad_menu_set(&A->pm, items, n, last ? 1 : 2);
    aos_pad_reset(&A->pad, now_ms());
}

static void win_measured(uint32_t now)
{
    if (!A->wm_on) return;
    A->wm_on = false;
    aos_hal_log("ruedas", "win: %u frames in %u ms, worst gap between frames %u ms, "
                "game work %u us at most",
                (unsigned)A->wm_frames, (unsigned)(now - A->wm_t0), (unsigned)A->wm_worst,
                (unsigned)A->wm_work_max);
}

/* The results come in: the dim fades in three steps (each one repaints the
 * whole screen), the panel slides up, the stars pop one by one. Each
 * property is set only when its value changes, and nothing once all of it
 * has settled: the confetti alone moves on, a few small areas a frame. */
static void win_step(uint32_t now)
{
    if (A->win_settled) return;
    int32_t el = (int32_t)(now - A->win_t0);
    bool moving = false;

    int opa = el * 150 / 180;
    if (opa >= 150) opa = 150;
    else moving = true;
    opa = opa / 50 * 50;
    if (opa != A->win_dim_opa) {
        A->win_dim_opa = opa;
        lv_obj_set_style_bg_opa(A->win_dim, (lv_opa_t)opa, 0);
    }

    float t = (float)el / 380.0f;
    if (t >= 1.0f) t = 1.0f;
    else moving = true;
    int y = (int)((1.0f - ease_out_back(t)) * 260.0f);
    if (y != A->win_panel_y) {
        A->win_panel_y = y;
        lv_obj_set_style_translate_y(A->win_panel, y, 0);
    }

    for (int k = 0; k < A->win_stars && k < 3; k++) {
        int32_t at = 400 + 260 * k;
        if (el < at) {
            moving = true;
            continue;
        }
        if (A->win_shown <= k) {
            A->win_shown = k + 1;
            lv_obj_remove_flag(A->win_star[k], LV_OBJ_FLAG_HIDDEN);
            rd_snd_play(RD_SND_STAR, k);
        }
        float u = (float)(el - at) / 300.0f;
        if (u >= 1.0f) u = 1.0f;
        else moving = true;
        int sc = (int)(256.0f * ease_out_back(u));
        if (sc < 8) sc = 8;
        if (sc != A->win_star_scale[k]) {
            A->win_star_scale[k] = sc;
            lv_image_set_scale(A->win_star[k], (uint32_t)sc);
        }
    }
    if (!moving) {
        A->win_settled = true;
        win_measured(now);
    }
}

static void hide_win(void)
{
    A->wm_on = false;
    lv_obj_add_flag(A->win_dim, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(A->win_panel, LV_OBJ_FLAG_HIDDEN);
    confetti_stop();
    aos_pad_menu_clear(&A->pm);
}

/* --------------------------------------------------------------------------
 * Screens
 * -------------------------------------------------------------------------- */

static void refresh_menu(void);
static void menu_mark(bool on);

static void go_menu(void)
{
    finish_roll();
    finish_anim();
    hide_win();
    A->anim    = AN_NONE;
    A->pressed = false;
    A->state   = ST_MENU;
    A->cover_dir = 0;
    lv_obj_add_flag(A->cover, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(A->play, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(A->menu, LV_OBJ_FLAG_HIDDEN);
    refresh_menu();
    aos_pad_reset(&A->pad, now_ms());
}

/* The curtain falls, the board is painted behind it, and it lifts with the
 * beads rolling in. */
static void go_level(int idx)
{
    if (idx < 0) idx = 0;
    if (idx >= rd_level_count()) idx = rd_level_count() - 1;
    finish_roll();
    finish_anim();
    A->level   = idx;
    A->pressed = false;
    A->state   = ST_LOAD;
    A->cover_dir = 1;
    A->cover_t0  = now_ms();
    lv_obj_set_style_bg_opa(A->cover, 0, 0);
    lv_obj_remove_flag(A->cover, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(A->cover);
    aos_hal_pref_set_i32("ruedas_last", idx);
    aos_pad_reset(&A->pad, now_ms());
}

/* The same level again: no painting, the beads roll back to the start. */
static void restart_level(void)
{
    finish_roll();
    finish_anim();
    hide_win();
    const rd_level_t *lv = rd_level_get(A->level);
    rd_reset(&A->geom, A->col);
    rd_apply_scramble(&A->geom, A->col, lv->scramble);
    rd_hist_clear(&A->hist);
    for (int s = 0; s < A->sg.nslots; s++) A->obj_at[s] = (uint8_t)s;
    seat_all();
    update_hud();
    A->state   = ST_PLAY;
    A->rolling = true;
    A->roll_t0 = now_ms();
    for (int t = 0; t < A->sg.ntracks; t++) show_track(t, -1.5f);
    place_cursor();
    rd_snd_play(RD_SND_ROLL, 0);
    aos_pad_reset(&A->pad, now_ms());
}

static void cover_step(uint32_t now)
{
    if (A->cover_dir == 0) return;
    int32_t el = (int32_t)(now - A->cover_t0);
    if (A->cover_dir > 0) {
        int opa = el * 255 / 150;
        if (opa >= 255) {
            opa = 255;
            A->cover_dir = 0;
            lv_obj_set_style_bg_opa(A->cover, LV_OPA_COVER, 0);
            /* behind the curtain: the play page, painted */
            hide_win();
            lv_obj_add_flag(A->menu, LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(A->play, LV_OBJ_FLAG_HIDDEN);
            for (int s = 0; s < RD_MAX_SLOTS; s++) lv_obj_add_flag(A->bead_img[s], LV_OBJ_FLAG_HIDDEN);
            start_paint();
            return;
        }
        lv_obj_set_style_bg_opa(A->cover, (lv_opa_t)opa, 0);
    } else {
        int opa = 255 - el * 255 / 260;
        if (opa <= 0) {
            A->cover_dir = 0;
            lv_obj_add_flag(A->cover, LV_OBJ_FLAG_HIDDEN);
            return;
        }
        lv_obj_set_style_bg_opa(A->cover, (lv_opa_t)opa, 0);
    }
}

/* --------------------------------------------------------------------------
 * Buttons
 * -------------------------------------------------------------------------- */

static void cb_levels(lv_event_t *e)
{
    (void)e;
    rd_snd_play(RD_SND_TAP, 0);
    go_menu();
}

static void cb_restart(lv_event_t *e)
{
    (void)e;
    if (A->state != ST_PLAY && A->state != ST_WIN) return;
    rd_snd_play(RD_SND_TAP, 0);
    restart_level();
}

static void do_undo(void)
{
    finish_roll();
    finish_anim();
    if (A->state != ST_PLAY) {
        return;
    }
    int t, k;
    if (!rd_hist_pop(&A->hist, &t, &k)) {
        return;
    }
    update_hud();
    rd_snd_play(RD_SND_UNDO, 0);
    start_turn(AN_UNDO, t, 0.0f, (float)k, 260 + 60 * (uint32_t)(k < 0 ? -k : k));
}

static void cb_undo(lv_event_t *e)
{
    (void)e;
    do_undo();
}

static void cb_next(lv_event_t *e)
{
    (void)e;
    rd_snd_play(RD_SND_TAP, 0);
    go_level(A->level + 1);
}

static void cb_tile(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target_obj(e));
    if (A->state != ST_MENU) return;
    if (!unlocked(i)) {
        rd_snd_play(RD_SND_LOCKED, 0);
        aos_ui_toast(_("Primero resolvé el nivel anterior"), 1500);
        return;
    }
    rd_snd_play(RD_SND_TAP, 0);
    A->menu_sel = i;
    go_level(i);
}

static void set_switch_labels(void)
{
    lv_label_set_text(A->lbl_sound, A->sound ? AOS_SYM_VOLUME_HIGH : AOS_SYM_VOLUME_OFF);
    lv_obj_set_style_text_color(A->lbl_marks, lv_color_hex(A->marks ? C_GOLD : 0x8E7A66), 0);
    lv_obj_set_style_border_color(A->btn_marks, lv_color_hex(A->marks ? C_GOLD : 0xB0814F), 0);
}

static void cb_sound(lv_event_t *e)
{
    (void)e;
    A->sound = !A->sound;
    rd_snd_enable(A->sound);
    aos_hal_pref_set_i32("ruedas_snd", A->sound ? 1 : 0);
    rd_snd_play(RD_SND_TAP, 0);
    set_switch_labels();
}

static void cb_marks(lv_event_t *e)
{
    (void)e;
    A->marks = !A->marks;
    aos_hal_pref_set_i32("ruedas_mark", A->marks ? 1 : 0);
    rd_snd_play(RD_SND_TAP, 0);
    set_switch_labels();
    aos_ui_toast(A->marks ? _("Cada color con su marca") : _("Cuentas lisas"), 1400);
}

/* --------------------------------------------------------------------------
 * The menu
 * -------------------------------------------------------------------------- */

static void refresh_menu(void)
{
    int total = 0;
    const int next = next_to_play();
    for (int i = 0; i < rd_level_count(); i++) {
        total += A->stars[i];
        lv_obj_t *t = A->tile[i];
        if (!t) continue;
        bool open = unlocked(i);
        lv_obj_set_style_bg_color(t, lv_color_hex(open ? C_TILE : 0x3A2A1E), 0);
        lv_obj_set_style_bg_grad_color(t, lv_color_hex(open ? C_TILE_LO : 0x2A1C12), 0);
        lv_obj_set_style_border_width(t, i == next ? 4 : 0, 0);
        lv_obj_set_style_text_color(A->tile_num[i], lv_color_hex(open ? C_INK : 0x6E5A48), 0);
        lv_image_set_src(A->tile_strip[i], &A->strip[A->stars[i]].dsc);
        if (open) {
            lv_obj_remove_flag(A->tile_strip[i], LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(A->tile_lock[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(A->tile_strip[i], LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(A->tile_lock[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
    char buf[48];
    snprintf(buf, sizeof(buf), _("%d de %d"), total, 3 * rd_level_count());
    lv_label_set_text(A->lbl_total, buf);
    if (A->menu_sel < 0 || A->menu_sel >= rd_level_count()) A->menu_sel = next;
    if (A->tile[A->menu_sel]) lv_obj_scroll_to_view_recursive(A->tile[A->menu_sel], LV_ANIM_OFF);
    menu_mark(A->menu_pad_shown);
}

static void menu_mark(bool on)
{
    for (int i = 0; i < rd_level_count(); i++) {
        if (!A->tile[i]) continue;
        bool m = on && i == A->menu_sel;
        lv_obj_set_style_outline_width(A->tile[i], m ? 5 : 0, 0);
        lv_obj_set_style_outline_pad(A->tile[i], m ? 4 : 0, 0);
        lv_obj_set_style_outline_color(A->tile[i], lv_color_white(), 0);
    }
}

/* The D-pad over the tiles: left and right go level by level, up and down
 * to the same place in the layout above or below. */
static void menu_pad(void)
{
    uint32_t r = A->pad.repeat;
    bool any = (r & AOS_PAD_DIRS) || aos_pad_pressed(&A->pad, AOS_PAD_A);
    if (!any) {
        if (aos_pad_pressed(&A->pad, AOS_PAD_START)) {
            go_level(next_to_play());
        }
        return;
    }
    if (!A->menu_pad_shown) {
        A->menu_pad_shown = true;
        menu_mark(true);
        return;
    }
    const int n = rd_level_count();
    int sel = A->menu_sel;
    if (r & AOS_PAD_LEFT && sel > 0) sel--;
    if (r & AOS_PAD_RIGHT && sel < n - 1) sel++;
    if (r & (AOS_PAD_UP | AOS_PAD_DOWN)) {
        /* the position inside its layout, kept across */
        int lay = rd_level_get(sel)->layout, first = sel;
        while (first > 0 && rd_level_get(first - 1)->layout == lay) first--;
        int pos = sel - first;
        int target = -1;
        if (r & AOS_PAD_UP && first > 0) {
            int ps = first - 1, pl = rd_level_get(ps)->layout;
            while (ps > 0 && rd_level_get(ps - 1)->layout == pl) ps--;
            target = ps + pos;
            if (target >= first) target = first - 1;
        } else if (r & AOS_PAD_DOWN) {
            int ns = first;
            while (ns < n && rd_level_get(ns)->layout == lay) ns++;
            if (ns < n) {
                int nl = rd_level_get(ns)->layout, ne = ns;
                while (ne < n && rd_level_get(ne)->layout == nl) ne++;
                target = ns + pos;
                if (target >= ne) target = ne - 1;
            }
        }
        if (target >= 0) sel = target;
    }
    if (sel != A->menu_sel) {
        A->menu_sel = sel;
        menu_mark(true);
        lv_obj_scroll_to_view_recursive(A->tile[sel], LV_ANIM_ON);
        rd_snd_play(RD_SND_TICK, 0);
    }
    if (aos_pad_pressed(&A->pad, AOS_PAD_A)) {
        if (unlocked(sel)) {
            rd_snd_play(RD_SND_TAP, 0);
            go_level(sel);
        } else {
            rd_snd_play(RD_SND_LOCKED, 0);
        }
    }
}

/* --------------------------------------------------------------------------
 * The gamepad in a level
 * -------------------------------------------------------------------------- */

/* The nearest wheel's centre in a direction. */
static int pad_next_track(uint32_t dir)
{
    const rd_track_t *c = &A->sg.tr[A->pad_track];
    int best = -1;
    float bd = 1e9f;
    for (int t = 0; t < A->sg.ntracks; t++) {
        if (t == A->pad_track) continue;
        float dx = A->sg.tr[t].cx - c->cx, dy = A->sg.tr[t].cy - c->cy;
        float along, across;
        if (dir & AOS_PAD_LEFT)       { along = -dx; across = dy; }
        else if (dir & AOS_PAD_RIGHT) { along = dx;  across = dy; }
        else if (dir & AOS_PAD_UP)    { along = -dy; across = dx; }
        else                          { along = dy;  across = dx; }
        if (along < 8.0f) continue;
        float d = along + 2.0f * fabsf(across);
        if (d < bd) { bd = d; best = t; }
    }
    return best;
}

static void play_pad(void)
{
    aos_pad_t *p = &A->pad;
    if (!(p->pressed | (p->repeat & AOS_PAD_DIRS))) return;
    if (aos_pad_pressed(p, AOS_PAD_START)) {
        go_menu();
        return;
    }
    if (!A->pad_used) {
        A->pad_used = true;
        place_cursor();
        if (!(p->pressed & (AOS_PAD_A | AOS_PAD_B))) return;
    }
    uint32_t dirs = p->repeat & AOS_PAD_DIRS;
    if (dirs) {
        int t = pad_next_track(dirs);
        if (t >= 0) {
            A->pad_track = t;
            place_cursor();
            rd_snd_play(RD_SND_TICK, 0);
        }
    }
    if (aos_pad_pressed(p, AOS_PAD_A)) turn_by(A->pad_track, 1);
    if (aos_pad_pressed(p, AOS_PAD_B)) turn_by(A->pad_track, -1);
    if (aos_pad_pressed(p, AOS_PAD_L)) do_undo();
    if (aos_pad_pressed(p, AOS_PAD_R)) restart_level();
}

/* --------------------------------------------------------------------------
 * The frame
 * -------------------------------------------------------------------------- */

static void frame_body(uint32_t now, uint32_t dt);

static void frame_cb(lv_timer_t *t)
{
    (void)t;
    if (!A || A->closing) return;
    static uint32_t last;
    uint32_t now = now_ms();
    uint32_t dt = last ? now - last : FRAME_MS;
    if (dt > 60) dt = 60;
    last = now;
    uint32_t t0 = (uint32_t)aos_hal_uptime_us();
    frame_body(now, dt);
    uint32_t us = (uint32_t)aos_hal_uptime_us() - t0;
    if (A->wm_on) {
        A->wm_frames++;
        if (now - A->wm_last > A->wm_worst) A->wm_worst = now - A->wm_last;
        if (us > A->wm_work_max) A->wm_work_max = us;
        A->wm_last = now;
    }
    A->perf_frames++;
    A->perf_us += us;
    if (us > A->perf_max_us) A->perf_max_us = us;
    if ((int32_t)(now - A->perf_t0) >= 5000) {
        if (A->state != ST_MENU && A->perf_frames) {
            aos_hal_log("ruedas", "%u frames in %u ms, game work %u us average, %u us at most",
                        (unsigned)A->perf_frames, (unsigned)(now - A->perf_t0),
                        (unsigned)(A->perf_us / A->perf_frames), (unsigned)A->perf_max_us);
        }
        A->perf_t0 = now;
        A->perf_frames = A->perf_us = A->perf_max_us = 0;
    }
}

static void frame_body(uint32_t now, uint32_t dt)
{
    rd_snd_pump();

    if (A->state == ST_LOAD && A->cover_dir == 0 && A->job_done) {
        if (A->job_on_worker) aos_hal_worker_stop();
        A->job_on_worker = false;
        A->job_done = 0;
        level_painted();
    }
    cover_step(now);

    /* nothing moves under the system's panels */
    if (aos_ui_overlay() & ~AOS_UI_OVER_TOAST) {
        return;
    }
    aos_pad_update(&A->pad, now);

    switch (A->state) {
    case ST_MENU:
        menu_pad();
        break;
    case ST_PLAY:
        roll_step(now);
        anim_step(now);
        if (A->cover_dir == 0) play_pad();
        break;
    case ST_CELEB:
        celeb_step(now);
        break;
    case ST_WIN:
        win_step(now);
        if (aos_pad_pressed(&A->pad, AOS_PAD_B)) {
            go_menu();
        } else if (aos_pad_pressed(&A->pad, AOS_PAD_START)) {
            if (A->level + 1 < rd_level_count()) go_level(A->level + 1);
            else go_menu();
        } else {
            aos_pad_menu_step(&A->pm, &A->pad);
        }
        break;
    default:
        break;
    }
    confetti_step(dt);
}

/* --------------------------------------------------------------------------
 * Building
 * -------------------------------------------------------------------------- */

static lv_obj_t *caption_pair(lv_obj_t *parent, const char *cap, lv_obj_t **value, int w)
{
    lv_obj_t *box = plain(parent);
    lv_obj_set_size(box, w, 104);
    lv_obj_t *c = label(box, aos_font_caption, 0xB89A78);
    lv_label_set_text(c, cap);
    lv_obj_align(c, LV_ALIGN_TOP_MID, 0, 4);
    *value = label(box, aos_font_large, C_CREAM);
    lv_label_set_text(*value, "0");
    lv_obj_align(*value, LV_ALIGN_TOP_MID, 0, 34);
    return box;
}

static void build_play(void)
{
    const int W = A->W, H = A->H;
    A->play = plain(A->root);
    lv_obj_set_size(A->play, W, H);
    lv_obj_add_flag(A->play, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(A->play, board_event, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(A->play, board_event, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(A->play, board_event, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(A->play, board_event, LV_EVENT_PRESS_LOST, NULL);

    A->canvas = lv_canvas_create(A->play);
    lv_canvas_set_buffer(A->canvas, A->board, W, H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(A->canvas, 0, 0);
    lv_obj_remove_flag(A->canvas, LV_OBJ_FLAG_CLICKABLE);

    for (int t = 0; t < RD_MAX_TRACKS; t++) {
        A->spokes_img[t] = image(A->play);
        lv_image_set_antialias(A->spokes_img[t], true);
        lv_obj_add_flag(A->spokes_img[t], LV_OBJ_FLAG_HIDDEN);
    }
    for (int t = 0; t < RD_MAX_TRACKS; t++) {
        A->knob_img[t] = image(A->play);
        lv_obj_add_flag(A->knob_img[t], LV_OBJ_FLAG_HIDDEN);
    }
    for (int s = 0; s < RD_MAX_SLOTS; s++) {
        A->bead_img[s] = image(A->play);
        lv_obj_add_flag(A->bead_img[s], LV_OBJ_FLAG_HIDDEN);
    }
    A->cursor = plain(A->play);
    lv_obj_set_style_border_color(A->cursor, lv_color_white(), 0);
    lv_obj_set_style_border_width(A->cursor, 5, 0);
    lv_obj_set_style_border_opa(A->cursor, LV_OPA_80, 0);
    lv_obj_add_flag(A->cursor, LV_OBJ_FLAG_HIDDEN);

    /* The header and the counts: on the table above and below the board
     * upright, in a column on the right lying down. */
    rd_view_t v;
    rd_art_view(&v, W, H);
    int hx, hw, hy;     /* the header's box */
    if (!A->land) {
        hx = 0;  hw = W;  hy = 30;
    } else {
        hx = v.fx1 + v.frame + 14;  hw = W - hx - 14;  hy = 36;
    }
    lv_obj_t *col = plain(A->play);
    lv_obj_set_pos(col, hx, 0);
    lv_obj_set_size(col, hw, H);

    if (!A->land) {
        A->btn_levels = round_btn(col, AOS_SYM_VIEW_GRID_OUTLINE, cb_levels);
        lv_obj_set_pos(A->btn_levels, 28, hy);
        A->btn_restart = round_btn(col, AOS_SYM_RESTART, cb_restart);
        lv_obj_set_pos(A->btn_restart, W - 28 - BTN, hy);
        A->btn_undo = round_btn(col, AOS_SYM_ARROW_U_LEFT_TOP, cb_undo);
        lv_obj_set_pos(A->btn_undo, W - 28 - 2 * BTN - 18, hy);

        A->lbl_title = label(col, aos_font_title, C_CREAM);
        lv_obj_set_pos(A->lbl_title, 28 + BTN + 22, hy + 2);
        A->lbl_sub = label(col, aos_font_small, 0xB89A78);
        lv_obj_set_width(A->lbl_sub, W - 2 * (28 + BTN) - BTN - 70);
        lv_label_set_long_mode(A->lbl_sub, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(A->lbl_sub, 28 + BTN + 22, hy + 46);

        /* below the board: moves, the stars they are worth, the least */
        const int by = v.fy1 + v.frame + 30;
        lv_obj_t *m = caption_pair(col, _("MOVIMIENTOS"), &A->lbl_moves, 220);
        lv_obj_set_pos(m, 20, by);
        lv_obj_t *n = caption_pair(col, _("MÍNIMO"), &A->lbl_min, 220);
        lv_obj_set_pos(n, W - 240, by);
        for (int k = 0; k < 3; k++) {
            A->hud_star[k] = image(col);
            lv_obj_set_pos(A->hud_star[k], W / 2 - STAR_M / 2 + (k - 1) * (STAR_M + 10),
                           by + 30 + (k == 1 ? -6 : 0));
        }
    } else {
        A->lbl_title = label(col, aos_font_title, C_CREAM);
        lv_obj_set_pos(A->lbl_title, 0, hy);
        A->lbl_sub = label(col, aos_font_small, 0xB89A78);
        lv_obj_set_width(A->lbl_sub, hw);
        lv_label_set_long_mode(A->lbl_sub, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(A->lbl_sub, 0, hy + 46);

        lv_obj_t *m = caption_pair(col, _("MOVIMIENTOS"), &A->lbl_moves, hw / 2);
        lv_obj_set_pos(m, 0, 190);
        lv_obj_t *n = caption_pair(col, _("MÍNIMO"), &A->lbl_min, hw / 2);
        lv_obj_set_pos(n, hw / 2, 190);
        for (int k = 0; k < 3; k++) {
            A->hud_star[k] = image(col);
            lv_obj_set_pos(A->hud_star[k], hw / 2 - STAR_M / 2 + (k - 1) * (STAR_M + 12),
                           340 + (k == 1 ? -6 : 0));
        }
        const int gap = (hw - 3 * BTN) / 4;
        const int y = H - 36 - BTN - 30;
        A->btn_levels = round_btn(col, AOS_SYM_VIEW_GRID_OUTLINE, cb_levels);
        lv_obj_set_pos(A->btn_levels, gap, y);
        A->btn_undo = round_btn(col, AOS_SYM_ARROW_U_LEFT_TOP, cb_undo);
        lv_obj_set_pos(A->btn_undo, 2 * gap + BTN, y);
        A->btn_restart = round_btn(col, AOS_SYM_RESTART, cb_restart);
        lv_obj_set_pos(A->btn_restart, 3 * gap + 2 * BTN, y);
    }
}

static void build_menu(void)
{
    const int W = A->W, H = A->H;
    A->menu = plain(A->root);
    lv_obj_set_size(A->menu, W, H);
    lv_obj_set_style_bg_opa(A->menu, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(A->menu, lv_color_hex(0x1E140D), 0);
    lv_obj_set_style_bg_grad_color(A->menu, lv_color_hex(0x070504), 0);
    lv_obj_set_style_bg_grad_dir(A->menu, LV_GRAD_DIR_VER, 0);

    const int top = A->land ? 112 : 176;
    /* the title, the stars so far and the switches on one row, what it is
     * about under them */
    lv_obj_t *title = label(A->menu, aos_font_huge, C_WOODTXT);
    lv_label_set_text(title, _("Ruedas"));
    lv_obj_set_pos(title, 36, A->land ? 14 : 34);
    lv_obj_t *sub = label(A->menu, aos_font_caption, 0x9C8468);
    lv_label_set_text(sub, _("Cada color en su rueda, una perla en cada cruce"));
    lv_label_set_long_mode(sub, LV_LABEL_LONG_MODE_DOTS);
    if (A->land) {
        lv_obj_set_size(sub, W - 36 - 290 - 2 * BTN - 16 - 36 - 200, lv_font_get_line_height(aos_font_caption));
        lv_obj_set_pos(sub, 290, 48);
    } else {
        lv_obj_set_size(sub, W - 72, lv_font_get_line_height(aos_font_caption));
        lv_obj_set_pos(sub, 40, 118);
    }

    A->btn_marks = round_btn(A->menu, AOS_SYM_SHAPE_OUTLINE, cb_marks);
    lv_obj_set_pos(A->btn_marks, W - 36 - BTN, A->land ? 20 : 36);
    A->lbl_marks = lv_obj_get_child(A->btn_marks, 0);
    A->btn_sound = round_btn(A->menu, AOS_SYM_VOLUME_HIGH, cb_sound);
    lv_obj_set_pos(A->btn_sound, W - 36 - 2 * BTN - 16, A->land ? 20 : 36);
    A->lbl_sound = lv_obj_get_child(A->btn_sound, 0);

    lv_obj_t *st = image(A->menu);
    lv_image_set_src(st, &A->star_m[1].dsc);
    A->lbl_total = label(A->menu, aos_font_body, C_GOLD);
    const int sx = W - 36 - 2 * BTN - 16 - 196;
    lv_obj_set_pos(st, sx, A->land ? 34 : 50);
    lv_obj_set_pos(A->lbl_total, sx + STAR_M + 8, A->land ? 40 : 56);

    /* the layouts, a card each, scrolling */
    A->menu_scroll = plain(A->menu);
    lv_obj_set_pos(A->menu_scroll, 0, top);
    lv_obj_set_size(A->menu_scroll, W, H - top);
    lv_obj_add_flag(A->menu_scroll, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(A->menu_scroll, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(A->menu_scroll, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(A->menu_scroll, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(A->menu_scroll, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_all(A->menu_scroll, 18, 0);
    lv_obj_set_style_pad_bottom(A->menu_scroll, 60, 0);
    lv_obj_set_style_pad_row(A->menu_scroll, 18, 0);
    lv_obj_set_style_pad_column(A->menu_scroll, 18, 0);

    const int cw = A->land ? (W - 3 * 18) / 2 : W - 2 * 18;
    const int th = A->land ? 104 : THUMB;
    const int tw = (cw - 2 * 14 - th - 14 - 4 * 10) / 5;
    const int tile_h = 104;
    memset(A->tile, 0, sizeof(A->tile));
    int i = 0;
    while (i < rd_level_count() && i < MAX_LEVELS) {
        int lay = rd_level_get(i)->layout, j = i;
        while (j < rd_level_count() && j < MAX_LEVELS && rd_level_get(j)->layout == lay) j++;

        lv_obj_t *card = plain(A->menu_scroll);
        lv_obj_set_size(card, cw, 14 + 40 + 8 + tile_h + 16);
        lv_obj_set_style_radius(card, 24, 0);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(card, lv_color_hex(C_CARD), 0);
        lv_obj_set_style_bg_grad_color(card, lv_color_hex(C_CARD_LO), 0);
        lv_obj_set_style_bg_grad_dir(card, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_border_color(card, lv_color_hex(0x7A5636), 0);
        lv_obj_set_style_border_width(card, 2, 0);
        lv_obj_set_style_border_opa(card, LV_OPA_60, 0);
        lv_obj_add_flag(card, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
        lv_obj_add_flag(card, LV_OBJ_FLAG_EVENT_BUBBLE);

        rd_geom_t g;
        rd_geom_build(&g, lay);
        lv_obj_t *name = label(card, aos_font_body, C_CREAM);
        lv_label_set_text(name, _(rd_layout_name(lay)));
        lv_obj_set_pos(name, 18, 12);
        lv_obj_t *info = label(card, aos_font_caption, 0xA88C6C);
        int crossings = 0;
        for (int k = 0; k < g.nslots; k++) crossings += g.owner2[k] >= 0;
        char buf[64];
        snprintf(buf, sizeof(buf), crossings == 1 ? _("%d ruedas · %d cuentas · 1 cruce")
                                                  : _("%d ruedas · %d cuentas · %d cruces"),
                 g.ntracks, g.nslots, crossings);
        lv_label_set_text(info, buf);
        lv_obj_align(info, LV_ALIGN_TOP_RIGHT, -18, 18);

        lv_obj_t *plate = plain(card);
        lv_obj_set_size(plate, th, th);
        lv_obj_set_pos(plate, 14, 14 + 40 + 8 + (tile_h - th) / 2);
        lv_obj_set_style_radius(plate, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(plate, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(plate, lv_color_hex(0xC99A62), 0);
        lv_obj_set_style_bg_grad_color(plate, lv_color_hex(0x9A6A3A), 0);
        lv_obj_set_style_bg_grad_dir(plate, LV_GRAD_DIR_VER, 0);
        lv_obj_t *thumb = image(plate);
        lv_image_set_src(thumb, &A->thumb[lay].dsc);
        if (th != THUMB) lv_image_set_scale(thumb, (uint32_t)(256 * th / THUMB));
        lv_obj_center(thumb);

        for (int k = i; k < j; k++) {
            lv_obj_t *t = plain(card);
            lv_obj_set_size(t, tw, tile_h);
            lv_obj_set_pos(t, 14 + th + 14 + (k - i) * (tw + 10), 14 + 40 + 8);
            lv_obj_set_style_radius(t, 18, 0);
            lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_grad_dir(t, LV_GRAD_DIR_VER, 0);
            lv_obj_set_style_border_color(t, lv_color_hex(C_GOLD), 0);
            lv_obj_set_style_shadow_width(t, 10, 0);
            lv_obj_set_style_shadow_offset_y(t, 3, 0);
            lv_obj_set_style_shadow_opa(t, LV_OPA_50, 0);
            lv_obj_set_style_transform_scale(t, 240, LV_STATE_PRESSED);
            lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_user_data(t, (void *)(intptr_t)k);
            lv_obj_add_event_cb(t, cb_tile, LV_EVENT_CLICKED, NULL);

            char num[16];
            snprintf(num, sizeof(num), "%d", k + 1);
            lv_obj_t *l = label(t, aos_font_title, C_INK);
            lv_label_set_text(l, num);
            lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 12);

            lv_obj_t *sp = image(t);
            lv_obj_align(sp, LV_ALIGN_BOTTOM_MID, 0, -12);
            if (tw < STRIP_W + 6) lv_image_set_scale(sp, (uint32_t)(256 * (tw - 6) / STRIP_W));

            lv_obj_t *lk = label(t, &aos_sym_28, 0x6E5A48);
            lv_label_set_text(lk, AOS_SYM_LOCK);
            lv_obj_align(lk, LV_ALIGN_BOTTOM_MID, 0, -12);

            A->tile[k]       = t;
            A->tile_num[k]   = l;
            A->tile_strip[k] = sp;
            A->tile_lock[k]  = lk;
        }
        i = j;
    }

    lv_obj_t *help = label(A->menu_scroll, aos_font_small, 0x8C7458);
    lv_obj_set_width(help, cw - 40);
    lv_obj_set_style_text_align(help, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(help, LV_LABEL_LONG_MODE_WRAP);
    lv_label_set_text(help, _("Arrastrá una rueda y las cuentas la siguen; un toque la gira un lugar. "
                              "Una cuenta pasa de una rueda a otra sólo por un cruce."));
    set_switch_labels();
}

static void build_win(void)
{
    const int W = A->W, H = A->H;
    A->win_dim = plain(A->root);
    lv_obj_set_size(A->win_dim, W, H);
    lv_obj_set_style_bg_color(A->win_dim, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(A->win_dim, LV_OPA_50, 0);
    lv_obj_add_flag(A->win_dim, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);

    const int pw = A->land ? 640 : 620, ph = 560;
    A->win_panel = plain(A->root);
    lv_obj_set_size(A->win_panel, pw, ph);
    if (A->land) {
        rd_view_t v;
        rd_art_view(&v, W, H);
        lv_obj_set_pos(A->win_panel, (v.fx0 + v.fx1) / 2 - pw / 2, (H - ph) / 2);
    } else {
        lv_obj_set_pos(A->win_panel, (W - pw) / 2, (H - ph) / 2 - 40);
    }
    lv_obj_set_style_radius(A->win_panel, 36, 0);
    lv_obj_set_style_bg_opa(A->win_panel, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(A->win_panel, lv_color_hex(0x4E321F), 0);
    lv_obj_set_style_bg_grad_color(A->win_panel, lv_color_hex(0x24160C), 0);
    lv_obj_set_style_bg_grad_dir(A->win_panel, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_border_color(A->win_panel, lv_color_hex(0xC89A5E), 0);
    lv_obj_set_style_border_width(A->win_panel, 4, 0);
    lv_obj_add_flag(A->win_panel, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_OVERFLOW_VISIBLE);

    A->win_title = label(A->win_panel, aos_font_large, C_GOLD);
    lv_obj_set_width(A->win_title, pw - 40);
    lv_obj_set_style_text_align(A->win_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(A->win_title, 20, 30);

    for (int k = 0; k < 3; k++) {
        int x = pw / 2 - STAR_B / 2 + (k - 1) * (STAR_B + 18);
        int y = 100 + (k == 1 ? 0 : 18);
        A->win_star_dim[k] = image(A->win_panel);
        lv_image_set_src(A->win_star_dim[k], &A->star_b[0].dsc);
        lv_obj_set_pos(A->win_star_dim[k], x, y);
        A->win_star[k] = image(A->win_panel);
        lv_image_set_src(A->win_star[k], &A->star_b[1].dsc);
        lv_image_set_pivot(A->win_star[k], STAR_B / 2, STAR_B / 2);
        lv_obj_set_pos(A->win_star[k], x, y);
        lv_obj_add_flag(A->win_star[k], LV_OBJ_FLAG_HIDDEN);
    }

    A->win_info = label(A->win_panel, aos_font_body, C_CREAM);
    lv_obj_set_width(A->win_info, pw - 40);
    lv_obj_set_style_text_align(A->win_info, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(A->win_info, 20, 272);

    A->win_note = label(A->win_panel, aos_font_small, 0xB89A78);
    lv_obj_set_width(A->win_note, pw - 60);
    lv_obj_set_style_text_align(A->win_note, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(A->win_note, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(A->win_note, 30, 320);

    const int bw = (pw - 4 * 20) / 3;
    A->btn_menu2 = text_btn(A->win_panel, _("Niveles"), 0x7A5636, 0x5A3C22, C_CREAM, bw, cb_levels);
    lv_obj_set_pos(A->btn_menu2, 20, ph - 80 - 36);
    A->btn_again = text_btn(A->win_panel, _("Otra vez"), 0x7A5636, 0x5A3C22, C_CREAM, bw, cb_restart);
    lv_obj_set_pos(A->btn_again, 40 + bw, ph - 80 - 36);
    A->btn_next = text_btn(A->win_panel, _("Siguiente"), 0x4CD964, 0x24A140, 0x0B2410, bw, cb_next);
    lv_obj_set_pos(A->btn_next, 60 + 2 * bw, ph - 80 - 36);

    for (int i = 0; i < CONFETTI; i++) {
        lv_obj_t *o = plain(A->root);
        lv_obj_set_size(o, 10, 16);
        lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(o, 2, 0);
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
        A->confetti[i] = o;
    }

    A->cover = plain(A->root);
    lv_obj_set_size(A->cover, W, H);
    lv_obj_set_style_bg_color(A->cover, lv_color_hex(0x080604), 0);
    lv_obj_set_style_bg_opa(A->cover, 0, 0);
    lv_obj_add_flag(A->cover, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_CLICKABLE);
}

static void build_ui(void)
{
    lv_obj_clean(A->root);
    A->W = lv_obj_get_width(A->root);
    A->H = lv_obj_get_height(A->root);
    A->land = A->W > A->H;
    lv_obj_set_style_bg_color(A->root, lv_color_hex(0x0B0806), 0);
    lv_obj_set_style_bg_opa(A->root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(A->root, LV_OBJ_FLAG_SCROLLABLE);
    build_play();
    build_menu();
    build_win();
}

/* --------------------------------------------------------------------------
 * The simulator's switches (not in the board's .so):
 *
 *   RUEDAS_LEVEL=N    opens level N (1-based) straight away
 *   RUEDAS_TURN=h     ... and holds its first wheel turned h hundredths of a
 *                     slot, lifted (for a picture of a turn)
 *   RUEDAS_WIN=1      ... and solves it by playing the scramble backwards,
 *                     the turns committed one by one as a finger's are
 *   RUEDAS_PLAY=a1b3  ... and plays those turns (a solution from a solver,
 *                     for a picture of three stars)
 *   RUEDAS_ALL=1      every level open
 *   RUEDAS_STARS=N    the first N levels solved, with stars from a pattern
 * -------------------------------------------------------------------------- */

#ifdef AOS_SIM_BUILTIN
static int s_sim_level = -1, s_sim_turn = -1000;
static bool s_sim_win;
static const char *s_sim_play;

static void sim_switches(void)
{
    const char *e;
    if ((e = getenv("RUEDAS_ALL")) && e[0]) {
        for (int i = 0; i < rd_level_count(); i++) {
            if (!A->stars[i]) A->stars[i] = 1;
        }
    }
    if ((e = getenv("RUEDAS_STARS")) && e[0]) {
        static const uint8_t P[] = { 3, 3, 2, 3, 3, 1, 3, 2, 3, 3, 2, 3, 3, 3, 1, 2 };
        int n = atoi(e);
        for (int i = 0; i < n && i < rd_level_count(); i++) A->stars[i] = P[i % 16];
    }
    refresh_menu();
    if ((e = getenv("RUEDAS_LEVEL")) && e[0]) {
        s_sim_level = atoi(e) - 1;
        go_level(s_sim_level);
    }
    if ((e = getenv("RUEDAS_TURN")) && e[0]) s_sim_turn = atoi(e);
    s_sim_win = (e = getenv("RUEDAS_WIN")) && e[0];
    s_sim_play = getenv("RUEDAS_PLAY");
}

/* After the level opens: the turn held, or the solution played. */
static void sim_after_open(void)
{
    if (s_sim_level < 0 || A->state != ST_PLAY || A->rolling) return;
    s_sim_level = -1;
    if (s_sim_turn > -1000) {
        lift_track(0, true);
        show_track(0, (float)s_sim_turn / 100.0f);
    }
    if (s_sim_win) {
        int tr[64], am[64];
        int n = rd_parse_scramble(&A->geom, rd_level_get(A->level)->scramble, tr, am, 64);
        for (int i = n - 1; i >= 0 && A->state == ST_PLAY; i--) {
            commit_turn(tr[i], -am[i], true);
        }
    }
    if (s_sim_play && s_sim_play[0]) {
        int tr[64], am[64];
        int n = rd_parse_scramble(&A->geom, s_sim_play, tr, am, 64);
        for (int i = 0; i < n && A->state == ST_PLAY; i++) {
            commit_turn(tr[i], am[i], true);
        }
    }
}

static void sim_timer(lv_timer_t *t)
{
    (void)t;
    if (A && !A->closing) sim_after_open();
}
#endif

/* --------------------------------------------------------------------------
 * Life cycle
 * -------------------------------------------------------------------------- */

static void *rd_create(aos_app_t *self, lv_obj_t *root)
{
    A = PS_MALLOC(sizeof(rd_app_t));
    if (!A) {
        return NULL;
    }
    memset(A, 0, sizeof(*A));
    A->self = self;
    A->root = root;
    A->rng  = (uint32_t)aos_hal_uptime_ms() * 2654435761u | 1u;
    A->menu_sel = -1;
    const int px = lv_obj_get_width(root) * lv_obj_get_height(root);
    A->wood  = PS_MALLOC((size_t)px * 2);
    A->board = PS_MALLOC((size_t)px * 2);
    if (!A->wood || !A->board || !make_static_art()) {
        aos_hal_log("ruedas", "no memory for the board");
        PS_FREE(A->wood);
        PS_FREE(A->board);
        PS_FREE(A);
        A = NULL;
        return NULL;
    }
    memset(A->board, 0, (size_t)px * 2);
    load_prefs();
    rd_snd_enable(A->sound);
    rd_snd_open();
    build_ui();
    A->timer = lv_timer_create(frame_cb, FRAME_MS, NULL);
    go_menu();
#ifdef AOS_SIM_BUILTIN
    sim_switches();
    A->sim_timer = lv_timer_create(sim_timer, 100, NULL);
#endif
    return A;
}

/* Turned: everything is built again for the new shape, and the level (if
 * one is open) painted again behind the curtain. */
static bool rd_resize(aos_app_t *self, void *inst, lv_obj_t *root)
{
    (void)self;
    (void)inst;
    if (A->job_on_worker) {
        aos_hal_worker_stop();
        A->job_on_worker = false;
    }
    rd_state_t was = A->state;
    A->anim = AN_NONE;
    A->rolling = false;
    A->pressed = false;
    A->root = root;
    for (int t = 0; t < RD_MAX_TRACKS; t++) {
        spr_free(&A->spokes[t]);
        spr_free(&A->knob[t]);
    }
    A->wood_w = 0;
    build_ui();
    go_menu();
    if (was != ST_MENU) {
        /* The position is kept: the level painted again here (the screen
         * just turned, a moment more does not show), the beads put back. */
        uint8_t col[RD_MAX_SLOTS];
        rd_hist_t hist = A->hist;
        memcpy(col, A->col, sizeof(col));
        lv_obj_add_flag(A->menu, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(A->play, LV_OBJ_FLAG_HIDDEN);
        A->state = ST_LOAD;
        prepare_paint();
        paint_job(NULL);
        A->job_done = 0;
        level_painted();
        finish_roll();
        memcpy(A->col, col, sizeof(col));
        A->hist = hist;
        for (int s = 0; s < A->sg.nslots; s++) A->obj_at[s] = (uint8_t)s;
        seat_all();
        place_all();
        update_hud();
        A->cover_dir = 0;
        lv_obj_add_flag(A->cover, LV_OBJ_FLAG_HIDDEN);
        if ((was == ST_WIN || was == ST_CELEB) && rd_solved(&A->geom, A->col)) {
            A->win_stars = rd_stars(A->hist.len, rd_level_get(A->level)->min);
            show_win();
            A->win_t0 -= 2000;          /* already shown: no fanfare again */
            confetti_stop();
        }
    }
    return true;
}

static void rd_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    if (!A) return;
    A->closing = true;
    if (A->job_on_worker) {
        aos_hal_worker_stop();
    }
    if (A->timer) {
        lv_timer_delete(A->timer);
    }
    if (A->sim_timer) {
        lv_timer_delete(A->sim_timer);
    }
    rd_snd_close();
    lv_obj_clean(A->root);
    for (int l = 0; l < 2; l++)
        for (int c = 0; c < RD_NCOLORS; c++) spr_free(&A->bead[l][c]);
    for (int t = 0; t < RD_MAX_TRACKS; t++) {
        spr_free(&A->spokes[t]);
        spr_free(&A->knob[t]);
    }
    for (int n = 0; n < 4; n++) spr_free(&A->strip[n]);
    for (int k = 0; k < 2; k++) {
        spr_free(&A->star_m[k]);
        spr_free(&A->star_b[k]);
    }
    for (int L = 0; L < RD_LAY_COUNT; L++) spr_free(&A->thumb[L]);
    lv_image_cache_drop(NULL);
    PS_FREE(A->wood);
    PS_FREE(A->board);
    PS_FREE(A);
    A = NULL;
}

static void rd_show(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    rd_snd_open();
}

static void rd_hide(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    rd_snd_close();
}

static bool rd_back(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    if (A && A->state != ST_MENU) {
        go_menu();
        return true;
    }
    return false;
}

/* The icon: two wheels touching, red beads on one and blue on the other,
 * and a pearl where they meet. */
static const uint8_t RD_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, -19, 0, 40, 40, AIC_CIRCLE, AIC_C_LIT(0xE3B57A), 0),
    AIC_BORDER(AIC_DIV(14), AIC_C_LIT(0xE3B57A), 255),
    AIC_RECT(AIC_CENTER, 19, 0, 40, 40, AIC_CIRCLE, AIC_C_LIT(0xE3B57A), 0),
    AIC_BORDER(AIC_DIV(14), AIC_C_LIT(0xE3B57A), 255),
    AIC_RECT(AIC_CENTER, -19, -20, 14, 14, AIC_CIRCLE, AIC_C_LIT(0xE0262E), 255),
    AIC_RECT(AIC_CENTER, -39, 0, 14, 14, AIC_CIRCLE, AIC_C_LIT(0xE0262E), 255),
    AIC_RECT(AIC_CENTER, -19, 20, 14, 14, AIC_CIRCLE, AIC_C_LIT(0xE0262E), 255),
    AIC_RECT(AIC_CENTER, 19, -20, 14, 14, AIC_CIRCLE, AIC_C_LIT(0x2F80FF), 255),
    AIC_RECT(AIC_CENTER, 39, 0, 14, 14, AIC_CIRCLE, AIC_C_LIT(0x2F80FF), 255),
    AIC_RECT(AIC_CENTER, 19, 20, 14, 14, AIC_CIRCLE, AIC_C_LIT(0x2F80FF), 255),
    AIC_RECT(AIC_CENTER, 0, 0, 15, 15, AIC_CIRCLE, AIC_C_LIT(0xF4EEE2), 255),
    AIC_END
};

static bool rd_init(aos_app_t *app)
{
    app->desc.id       = "demo.ruedas";
    app->desc.name     = "Ruedas";
    app->desc.icon     = "R";
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0x9A5F2E;
    app->desc.color_b  = 0x3A2010;
    app->desc.order    = 161;
    app->desc.flags    = AOS_APP_FLAG_FULLSCREEN | AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_LONG_DRAG;
    aos_icon_set_ops(app, RD_ICON, sizeof RD_ICON);

    app->create  = rd_create;
    app->destroy = rd_destroy;
    app->resize  = rd_resize;
    app->show    = rd_show;
    app->hide    = rd_hide;
    app->back    = rd_back;
    return true;
}

AOS_APP_ENTRY(rd_init);
