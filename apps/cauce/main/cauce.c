/*
 * P4OS - Cauce: a sliding puzzle of wooden pieces in a box, one square
 * empty. Each piece carries a stretch of channel; the red entry, where a
 * steel ball waits in its well, and the blue exit, where it drops, are
 * screwed down, and so are the stone blocks and the steel pieces. Slide the
 * pieces until the channel runs unbroken from one to the other, and the
 * ball rolls along it into the hole.
 *
 * 48 levels in three woods: maple 4x4, cherry 5x5, ash 6x6, each with its
 * least number of moves found by a breadth-first search (tools/cc_harness.c)
 * and one solution of that length written next to it. Three stars at the
 * least, two up to half as many again, one for solving it.
 *
 * How it is put together:
 *
 *   cc_game    the rules: the map, sliding, following the channel. No LVGL.
 *   cc_levels  the maps.
 *   cc_art     the box, the pieces, the ball, the stars and the level
 *              thumbnails, painted in code into plain buffers. No LVGL.
 *   cc_snd     every sound, made here and mixed into the speaker stream.
 *
 * And here: the box is one image painted once per orientation; every piece
 * is an image of its own (RGB565A8, with its shadow), painted when a level
 * opens, so a slide moves one object and LVGL repaints only where it was
 * and where it is. The ball is an image over them all, painted again every
 * frame it rolls so the marks on the steel turn with it. One 16 ms timer
 * moves the slides, rolls the ball, runs the results' stars and sparks,
 * reads the gamepad and feeds the sound.
 *
 * Both orientations: a turn of the screen builds everything again from the
 * game's state, which lives apart from the objects.
 *
 * Gamepad (docs/GAMEPAD.md): a direction slides the piece next to the gap
 * that way; B or L undoes, R starts over, START goes to the level list. On
 * the list the D-pad walks the levels and A opens one; on the results the
 * D-pad and A, START for the next level. The phone's Mando page plays the
 * same, as one more pad.
 */
#include "aos_app.h"
#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_pad.h"
#include "aos_pad_menu.h"
#include "aos_sys_glyphs.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include "cc_art.h"
#include "cc_game.h"
#include "cc_levels.h"
#include "cc_snd.h"

#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
#include "esp_heap_caps.h"
#endif

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* In the firmware's symbol table, declared in a header of LVGL's that the
 * apps do not get. */
void lv_image_cache_drop(const void *src);

/* --------------------------------------------------------------------------
 * Measurements and colours
 * -------------------------------------------------------------------------- */

#define MAX_LEVELS  48
#define CHAPTERS    3
#define PER_CHAPTER 16
#define MAX_HIST    1024
#define MAX_SLIDES  8
#define MAX_SPARKS  36

#define TAP_PX      14              /* less than this and it was a tap          */
#define COMMIT      0.30f           /* of a cell dragged, and it goes           */
#define FRAME_MS    16
#define SLIDE_MS    120
#define BACK_MS     110             /* a piece let go short of the way back     */
#define HOME_MS     260             /* the pieces going home on a restart       */

#define STAR_SM     24              /* the tiles' stars                         */
#define STAR_MD     52              /* the stars under the box                  */
#define STAR_BG     120             /* the results' stars                       */
#define STRIP_GAP   4
#define STRIP_W     (3 * STAR_SM + 2 * STRIP_GAP)

#define C_CREAM     0xF3E3C3
#define C_DIM       0xA89580
#define C_GOLD      0xFFC83D
#define C_CARD      0x231912
#define C_CARD_LINE 0x3C2B1E
#define C_WALNUT_HI 0x6E4528
#define C_WALNUT_LO 0x472A16
#define C_BRASS_HI  0xF0C75A
#define C_BRASS_LO  0xB98526
#define C_INK       0x2A1A08

#define KEY_BEST    "cauce_best"    /* two hex digits a level: its best, 00 none */
#define KEY_LAST    "cauce_last"
#define KEY_SOUND   "cauce_snd"

static const char *const CHAPTER_NAME[CHAPTERS] = { N_("Arce"), N_("Cerezo"), N_("Fresno") };

typedef enum {
    ST_MENU = 0,
    ST_PLAY,
    ST_ROLL,        /* the ball is on its way: hands off */
    ST_WIN,
} cc_state_t;

typedef struct {
    int      obj;
    int32_t  x0, y0, x1, y1;
    uint32_t t0, ms;
    bool     knock;                 /* a knock when it lands */
} slide_t;

typedef struct {
    lv_obj_t *o;
    float     x, y, vx, vy;
    uint32_t  t0, life;
} spark_t;

typedef struct {
    lv_obj_t  *root;
    int        W, H;
    bool       land;
    bool       built;
    lv_timer_t *timer;
    bool       closing;
    bool       no_save;             /* a development switch is on */
    bool       pending_button;

    /* --- art --- */
    float         *lut;
    uint16_t      *box_buf;
    lv_image_dsc_t box_dsc;
    int            inner, frame, box_w;
    int            box_painted;     /* the inner side it was painted for */
    uint8_t       *piece_buf[CC_MAX_CELLS];
    size_t         piece_cap;
    lv_image_dsc_t piece_dsc[CC_MAX_CELLS];
    int            painted_level, painted_s;
    uint8_t       *ball_buf;
    size_t         ball_cap;
    lv_image_dsc_t ball_dsc;
    float          ball_m[9];
    uint8_t       *star_buf[3][2];  /* small, mid, big x dim, lit */
    lv_image_dsc_t star_dsc[3][2];
    uint8_t       *strip_buf[4];
    lv_image_dsc_t strip_dsc[4];
    uint16_t      *thumb_buf[MAX_LEVELS];
    lv_image_dsc_t thumb_dsc[MAX_LEVELS];
    int            thumb_size;
    int8_t         thumb_dim[MAX_LEVELS];   /* -1 not painted */

    /* --- the game --- */
    cc_state_t state;
    int        level;
    int        s;                   /* a piece's side */
    cc_board_t board;
    int8_t     obj_at[CC_MAX_CELLS]; /* cell -> piece object, -1 none */
    int8_t     obj_home[CC_MAX_CELLS]; /* piece object -> the cell it starts on */
    int        nobj;
    int8_t     hist[MAX_HIST];      /* the hole before each move */
    int        nhist;
    uint8_t    best[MAX_LEVELS];
    bool       sound;
    bool       record;              /* the last solve beat the best */
    int        prev_best;

    slide_t slides[MAX_SLIDES];
    int     nslides;
    int     shake_obj;
    uint32_t shake_t0;

    /* --- the finger --- */
    bool    pressed;
    int     press_x, press_y;
    int     press_cell;
    int     line_n;
    int     line_cells[CC_MAX_N];
    int     line_dir;               /* the way the line would move, -1 none */
    int     drag_off;
    int     scrape_off;             /* the offset the scrape last heard */

    /* --- the roll --- */
    cc_step_t steps[CC_MAX_STEPS];
    int       nsteps;
    float     roll_len, roll_d, roll_v;
    uint32_t  roll_wait, roll_last;
    int       roll_cell;
    int       roll_phase;           /* 0 waiting, 1 rolling, 2 dropping, 3 down */
    float     ball_x, ball_y;
    float     drop_x, drop_y;
    uint32_t  drop_t0;

    /* --- the results --- */
    uint32_t win_t0;
    int      win_stars;
    int      win_popped;
    bool     win_slid;              /* the panel is up */
    uint8_t  win_settled;           /* a bit for each star that has settled */
    bool     win_measured;          /* the results' frames logged */
    uint32_t win_frames, win_worst, win_last;
    spark_t  sparks[MAX_SPARKS];

    /* --- objects: play --- */
    lv_obj_t *play;
    lv_obj_t *box_img;
    lv_obj_t *tray;
    lv_obj_t *piece[CC_MAX_CELLS];
    lv_obj_t *ball;
    lv_obj_t *lbl_title, *lbl_sub;
    lv_obj_t *lbl_moves, *lbl_min, *lbl_best;
    lv_obj_t *hud_star[3];
    lv_obj_t *btn_undo, *btn_restart, *btn_levels, *btn_sound, *lbl_sound;

    /* --- objects: the level list --- */
    lv_obj_t *menu;
    lv_obj_t *menu_list;
    lv_obj_t *btn_play;
    lv_obj_t *lbl_play;
    lv_obj_t *lbl_total;
    lv_obj_t *chap_lbl[CHAPTERS];
    lv_obj_t *tile[MAX_LEVELS];
    lv_obj_t *tile_img[MAX_LEVELS];
    lv_obj_t *tile_lock[MAX_LEVELS];
    lv_obj_t *tile_num[MAX_LEVELS];
    lv_obj_t *tile_strip[MAX_LEVELS];
    int       menu_cursor;          /* -1 the play button */
    bool      menu_cursor_shown;

    /* --- objects: the results --- */
    lv_obj_t *win_dim, *win_panel;
    lv_obj_t *win_title, *win_info, *win_rec;
    lv_obj_t *win_star[3];
    lv_obj_t *btn_next, *btn_again, *btn_list;
    int32_t   win_panel_y;

    aos_pad_t      pad;
    aos_pad_menu_t pm;

    /* --- measures --- */
    uint32_t perf_t0, perf_frames, perf_us, perf_max_us;
} cc_app_t;

static cc_app_t S;

/* --------------------------------------------------------------------------
 * Small things
 * -------------------------------------------------------------------------- */

static uint32_t now_ms(void)
{
    return (uint32_t)aos_hal_uptime_ms();
}

static const char *env(const char *name)
{
#ifdef AOS_SIM_BUILTIN
    const char *v = getenv(name);
    return v && v[0] ? v : NULL;
#else
    (void)name;
    return NULL;
#endif
}

static int chapter_of(int level)
{
    int c = level / PER_CHAPTER;
    return c >= CHAPTERS ? CHAPTERS - 1 : c;
}

/* Everything big goes to PSRAM (docs/MEMORY.md). */
static void *ps_alloc(size_t n)
{
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
    return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return malloc(n);
#endif
}

static lv_obj_t *plain(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *text)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    if (text) lv_label_set_text(l, text);
    return l;
}

static lv_obj_t *image(lv_obj_t *parent, const lv_image_dsc_t *src)
{
    lv_obj_t *im = lv_image_create(parent);
    lv_obj_remove_flag(im, LV_OBJ_FLAG_CLICKABLE);
    if (src) lv_image_set_src(im, src);
    return im;
}

static void make_dsc(lv_image_dsc_t *d, const void *data, int w, int h, lv_color_format_t cf)
{
    memset(d, 0, sizeof(*d));
    d->header.magic  = LV_IMAGE_HEADER_MAGIC;
    d->header.cf     = cf;
    d->header.w      = (uint32_t)w;
    d->header.h      = (uint32_t)h;
    d->header.stride = (uint32_t)(w * 2);
    d->data_size     = (uint32_t)(w * h * (cf == LV_COLOR_FORMAT_RGB565A8 ? 3 : 2));
    d->data          = data;
}

static void cb_tap_sound(lv_event_t *e)
{
    (void)e;
    cc_snd_play(CC_SND_TAP, 0);
}

/* A button of the game: walnut, or brass for the one that goes on. */
static lv_obj_t *button(lv_obj_t *parent, const char *text, bool brass, int w, int h,
                        lv_event_cb_t cb, lv_obj_t **lbl_out)
{
    lv_obj_t *b = plain(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, h / 2 < 26 ? h / 2 : 26, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(brass ? C_BRASS_HI : C_WALNUT_HI), 0);
    lv_obj_set_style_bg_grad_color(b, lv_color_hex(brass ? C_BRASS_LO : C_WALNUT_LO), 0);
    lv_obj_set_style_bg_grad_dir(b, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(brass ? 0xFFE39A : 0x8E6340), 0);
    lv_obj_set_style_border_side(b, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(brass ? C_BRASS_LO : C_WALNUT_LO), LV_STATE_PRESSED);
    lv_obj_set_style_transform_scale_x(b, 244, LV_STATE_PRESSED);
    lv_obj_set_style_transform_scale_y(b, 244, LV_STATE_PRESSED);
    lv_obj_set_style_transform_pivot_x(b, w / 2, 0);
    lv_obj_set_style_transform_pivot_y(b, h / 2, 0);
    lv_obj_set_style_opa(b, LV_OPA_40, LV_STATE_DISABLED);
    lv_obj_set_style_color_filter_opa(b, 0, LV_STATE_DISABLED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, cb_tap_sound, LV_EVENT_PRESSED, NULL);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = label(b, aos_font_body, brass ? C_INK : C_CREAM, text);
    lv_obj_center(l);
    if (lbl_out) *lbl_out = l;
    return b;
}

static lv_obj_t *card(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *c = plain(parent);
    lv_obj_set_pos(c, x, y);
    lv_obj_set_size(c, w, h);
    lv_obj_set_style_radius(c, 24, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(c, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_border_width(c, 1, 0);
    lv_obj_set_style_border_color(c, lv_color_hex(C_CARD_LINE), 0);
    return c;
}

/* --------------------------------------------------------------------------
 * Progress, kept
 * -------------------------------------------------------------------------- */

static void prefs_load(void)
{
    char buf[2 * MAX_LEVELS + 8];
    memset(S.best, 0, sizeof(S.best));
    if (aos_hal_pref_get_str(KEY_BEST, buf, sizeof(buf))) {
        for (int i = 0; i < MAX_LEVELS && buf[2 * i] && buf[2 * i + 1]; i++) {
            char hex[3] = { buf[2 * i], buf[2 * i + 1], 0 };
            S.best[i] = (uint8_t)strtol(hex, NULL, 16);
        }
    }
    int32_t v = 0;
    S.level = aos_hal_pref_get_i32(KEY_LAST, &v) ? (int)v : 0;
    if (S.level < 0 || S.level >= cc_level_count()) S.level = 0;
    v = 1;
    aos_hal_pref_get_i32(KEY_SOUND, &v);
    S.sound = v != 0;
}

static void prefs_save(void)
{
    if (S.no_save) return;
    char buf[2 * MAX_LEVELS + 1];
    static const char HEX[] = "0123456789abcdef";
    for (int i = 0; i < MAX_LEVELS; i++) {
        buf[2 * i] = HEX[S.best[i] >> 4];
        buf[2 * i + 1] = HEX[S.best[i] & 15];
    }
    buf[2 * MAX_LEVELS] = 0;
    aos_hal_pref_set_str(KEY_BEST, buf);
    aos_hal_pref_set_i32(KEY_LAST, S.level);
    aos_hal_pref_set_i32(KEY_SOUND, S.sound ? 1 : 0);
}

static int stars_of(int i)
{
    return S.best[i] ? cc_stars(S.best[i], cc_level_get(i)->min) : 0;
}

/* A level opens when the one before it is solved; one solved stays open
 * whatever happened to the others. */
static bool unlocked(int i)
{
    if (env("CAUCE_ALL")) return true;
    return i == 0 || S.best[i] > 0 || S.best[i - 1] > 0;
}

/* The first open level not yet solved, or the last one played. */
static int next_level(void)
{
    for (int i = 0; i < cc_level_count(); i++) {
        if (!S.best[i] && unlocked(i)) return i;
    }
    return S.level;
}

/* --------------------------------------------------------------------------
 * Sprites
 * -------------------------------------------------------------------------- */

static bool make_stars(void)
{
    static const int SIZE[3] = { STAR_SM, STAR_MD, STAR_BG };
    for (int k = 0; k < 3; k++) {
        for (int lit = 0; lit < 2; lit++) {
            if (S.star_buf[k][lit]) continue;
            S.star_buf[k][lit] = ps_alloc((size_t)SIZE[k] * SIZE[k] * 3);
            if (!S.star_buf[k][lit]) return false;
            cc_art_star(S.star_buf[k][lit], SIZE[k], lit != 0);
            make_dsc(&S.star_dsc[k][lit], S.star_buf[k][lit], SIZE[k], SIZE[k], LV_COLOR_FORMAT_RGB565A8);
        }
    }
    /* The tiles' strips: none, one, two and three stars lit. */
    for (int n = 0; n < 4; n++) {
        if (S.strip_buf[n]) continue;
        uint8_t *buf = ps_alloc((size_t)STRIP_W * STAR_SM * 3);
        if (!buf) return false;
        memset(buf, 0, (size_t)STRIP_W * STAR_SM * 3);
        for (int k = 0; k < 3; k++) {
            const uint8_t *src = S.star_buf[0][k < n ? 1 : 0];
            const int x0 = k * (STAR_SM + STRIP_GAP);
            for (int y = 0; y < STAR_SM; y++) {
                memcpy(buf + ((size_t)y * STRIP_W + x0) * 2, src + (size_t)y * STAR_SM * 2, STAR_SM * 2);
                memcpy(buf + (size_t)STRIP_W * STAR_SM * 2 + (size_t)y * STRIP_W + x0,
                       src + STAR_SM * STAR_SM * 2 + (size_t)y * STAR_SM, STAR_SM);
            }
        }
        S.strip_buf[n] = buf;
        make_dsc(&S.strip_dsc[n], buf, STRIP_W, STAR_SM, LV_COLOR_FORMAT_RGB565A8);
    }
    return true;
}

/* The ball's buffer for pieces of side s. */
static bool ball_buffer(int s)
{
    const int size = cc_art_ball_size(s);
    const size_t need = (size_t)size * size * 3;
    if (need > S.ball_cap) {
        uint8_t *p = ps_alloc(need);
        if (!p) return false;
        if (S.ball) lv_image_set_src(S.ball, NULL);
        free(S.ball_buf);
        S.ball_buf = p;
        S.ball_cap = need;
    }
    make_dsc(&S.ball_dsc, S.ball_buf, size, size, LV_COLOR_FORMAT_RGB565A8);
    return true;
}

static void ball_paint(float scale, float dark)
{
    if (!S.ball_buf || !S.ball) return;
    cc_art_ball(S.ball_buf, S.s, S.ball_m, scale, dark);
    lv_image_cache_drop(&S.ball_dsc);
    lv_image_set_src(S.ball, &S.ball_dsc);
    lv_obj_invalidate(S.ball);
}

/* Turns the ball by a roll of (dx, dy) pixels on the board. */
static void ball_turn(float dx, float dy)
{
    float d = sqrtf(dx * dx + dy * dy);
    if (d < 0.01f) return;
    float R = (float)cc_art_ball_d(S.s) * 0.5f;
    float ang = d / R;
    /* About the axis lying flat across the way it goes. */
    float ax = -dy / d, ay = dx / d;
    float c = cosf(ang), sn = sinf(ang), t = 1 - c;
    float r[9] = {
        t * ax * ax + c, t * ax * ay,      sn * ay,
        t * ax * ay,      t * ay * ay + c, -sn * ax,
        -sn * ay,         sn * ax,          c,
    };
    float m[9];
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            m[i * 3 + j] = r[i * 3] * S.ball_m[j] + r[i * 3 + 1] * S.ball_m[3 + j] +
                           r[i * 3 + 2] * S.ball_m[6 + j];
        }
    }
    memcpy(S.ball_m, m, sizeof(m));
}

/* --------------------------------------------------------------------------
 * The pieces on the board
 * -------------------------------------------------------------------------- */

static int32_t cell_x(int cell)
{
    return (int32_t)((cell % S.board.n) * S.s);
}

static int32_t cell_y(int cell)
{
    return (int32_t)((cell / S.board.n) * S.s);
}

static void place_piece(int cell)
{
    int o = S.obj_at[cell];
    if (o >= 0 && S.piece[o]) lv_obj_set_pos(S.piece[o], cell_x(cell), cell_y(cell));
}

static void place_ball(float x, float y)
{
    S.ball_x = x;
    S.ball_y = y;
    if (!S.ball) return;
    float c = cc_art_ball_center(S.s);
    lv_obj_set_pos(S.ball, (int32_t)floorf(x - c + 0.5f), (int32_t)floorf(y - c + 0.5f));
}

static void ball_home(void)
{
    const int st = S.board.start;
    place_ball((float)cell_x(st) + S.s * 0.5f, (float)cell_y(st) + S.s * 0.5f);
    if (S.ball) lv_obj_remove_flag(S.ball, LV_OBJ_FLAG_HIDDEN);
    ball_paint(1.0f, 0.0f);
}

/* Paints the level's pieces into their buffers (the cell each starts on
 * picks its grain, so a piece looks the same every time). */
static void paint_pieces(void)
{
    const int s = S.s;
    const size_t need = (size_t)s * s * 3;
    if (need > S.piece_cap) {
        for (int i = 0; i < CC_MAX_CELLS; i++) {
            if (S.piece[i]) lv_image_set_src(S.piece[i], NULL);
            free(S.piece_buf[i]);
            S.piece_buf[i] = NULL;
        }
        for (int i = 0; i < CC_MAX_CELLS; i++) {
            S.piece_buf[i] = ps_alloc(need);
            if (!S.piece_buf[i]) {
                aos_hal_log("cauce", "no memory for the pieces");
                return;
            }
        }
        S.piece_cap = need;
    }
    const uint32_t t0 = now_ms();
    cc_board_t home;
    cc_parse(cc_level_get(S.level)->map, &home);
    cc_art_set_wood(chapter_of(S.level));
    for (int o = 0; o < S.nobj; o++) {
        const int cell = S.obj_home[o];
        cc_art_piece(S.piece_buf[o], s, &home, cell, (uint32_t)(S.level * 131 + cell * 31 + 7));
        make_dsc(&S.piece_dsc[o], S.piece_buf[o], s, s, LV_COLOR_FORMAT_RGB565A8);
        lv_image_cache_drop(&S.piece_dsc[o]);
    }
    S.painted_level = S.level;
    S.painted_s = s;
    aos_hal_log("cauce", "level %d (%dx%d): %d pieces of %d px painted in %u ms", S.level + 1,
                S.board.n, S.board.n, S.nobj, s, (unsigned)(now_ms() - t0));
}

/* --------------------------------------------------------------------------
 * The heads-up: moves, least, stars
 * -------------------------------------------------------------------------- */

static void update_hud(void)
{
    if (!S.play) return;
    const cc_level_t *lv = cc_level_get(S.level);
    lv_label_set_text_fmt(S.lbl_moves, "%d", S.nhist);
    lv_label_set_text_fmt(S.lbl_min, "%d", lv->min);
    if (S.best[S.level]) {
        lv_label_set_text_fmt(S.lbl_best, _("Tu mejor: %d"), S.best[S.level]);
    } else {
        lv_label_set_text(S.lbl_best, _("Sin resolver"));
    }
    const int st = cc_stars(S.nhist, lv->min);
    for (int k = 0; k < 3; k++) lv_image_set_src(S.hud_star[k], &S.star_dsc[1][k < st ? 1 : 0]);
    const bool can_undo = S.nhist > 0 && S.state == ST_PLAY;
    if (can_undo) lv_obj_remove_state(S.btn_undo, LV_STATE_DISABLED);
    else lv_obj_add_state(S.btn_undo, LV_STATE_DISABLED);
    if (S.state == ST_PLAY && S.nhist > 0) lv_obj_remove_state(S.btn_restart, LV_STATE_DISABLED);
    else lv_obj_add_state(S.btn_restart, LV_STATE_DISABLED);
}

static void update_title(void)
{
    if (!S.play) return;
    lv_label_set_text_fmt(S.lbl_title, _("Nivel %d"), S.level + 1);
    lv_label_set_text_fmt(S.lbl_sub, "%s  ·  %d×%d", _(CHAPTER_NAME[chapter_of(S.level)]), S.board.n,
                          S.board.n);
}

/* --------------------------------------------------------------------------
 * Moving pieces
 * -------------------------------------------------------------------------- */

static void finish_slides(void)
{
    for (int i = 0; i < S.nslides; i++) {
        if (S.piece[S.slides[i].obj]) {
            lv_obj_set_pos(S.piece[S.slides[i].obj], S.slides[i].x1, S.slides[i].y1);
        }
    }
    S.nslides = 0;
    cc_snd_scrape(0);
}

/* Animates piece object 'obj' from where it is drawn to cell 'cell'. */
static void slide_to(int obj, int cell, uint32_t ms, bool knock)
{
    if (!S.piece[obj]) return;
    for (int i = 0; i < S.nslides; i++) {
        if (S.slides[i].obj == obj) {
            S.slides[i] = S.slides[--S.nslides];
            break;
        }
    }
    if (S.nslides >= MAX_SLIDES) finish_slides();
    slide_t *sl = &S.slides[S.nslides++];
    sl->obj   = obj;
    sl->x0    = lv_obj_get_x(S.piece[obj]);
    sl->y0    = lv_obj_get_y(S.piece[obj]);
    sl->x1    = cell_x(cell);
    sl->y1    = cell_y(cell);
    sl->t0    = now_ms();
    sl->ms    = ms;
    sl->knock = knock;
}

static void start_roll(void);

/* After every move: is the way open? */
static void check_solved(void)
{
    S.nsteps = cc_trace(&S.board, S.steps);
    if (S.nsteps > 0) start_roll();
}

/* The piece on 'cell' slides into the hole; counted (or not, for an undo),
 * and animated from wherever it is drawn now. */
static bool move_piece(int cell, bool count, uint32_t ms)
{
    const int hole = S.board.hole;
    const int obj  = S.obj_at[cell];
    if (obj < 0 || !cc_slide(&S.board, cell)) return false;
    S.obj_at[hole] = (int8_t)obj;
    S.obj_at[cell] = -1;
    if (count && S.nhist < MAX_HIST) S.hist[S.nhist++] = (int8_t)hole;
    slide_to(obj, hole, ms, true);
    return true;
}

/* The pieces between the hole and 'cell', in a line, all wooden: the cells
 * from the one next to the hole out to 'cell'. Returns how many (0 if the
 * line is broken or 'cell' is not in line with the hole) and the way they
 * would move. */
static int line_to(int cell, int *cells, int *way)
{
    const cc_board_t *b = &S.board;
    const int n = b->n;
    const int hx = b->hole % n, hy = b->hole / n, cx = cell % n, cy = cell / n;
    int d;
    if (hx == cx && cy < hy)      d = CC_N;
    else if (hx == cx && cy > hy) d = CC_S;
    else if (hy == cy && cx > hx) d = CC_E;
    else if (hy == cy && cx < hx) d = CC_W;
    else return 0;
    int k = 0, at = b->hole;
    do {
        at = cc_neighbour(b, at, d);
        if (at < 0 || b->mat[at] != CC_WOOD) return 0;
        cells[k++] = at;
    } while (at != cell);
    if (way) *way = d ^ 2;
    return k;
}

static void shake(int cell)
{
    int o = cell >= 0 ? S.obj_at[cell] : -1;
    if (o < 0) return;
    S.shake_obj = o;
    S.shake_t0 = now_ms();
}

/* A piece told to move: by a direction (the pad), it is the one on the far
 * side of the hole. */
static void pad_slide(int way)
{
    if (S.state != ST_PLAY) return;
    finish_slides();
    int cell = cc_neighbour(&S.board, S.board.hole, way ^ 2);
    if (cell < 0) {
        cc_snd_play(CC_SND_BLOCKED, 0);
        return;
    }
    if (S.board.mat[cell] != CC_WOOD) {
        cc_snd_play(CC_SND_BLOCKED, 0);
        shake(cell);
        return;
    }
    move_piece(cell, true, SLIDE_MS);
    cc_snd_scrape(0.55f);
    update_hud();
    check_solved();
}

static void undo(void)
{
    if (S.state != ST_PLAY || S.nhist == 0) return;
    finish_slides();
    S.pressed = false;
    int cell = S.hist[--S.nhist];
    move_piece(cell, false, SLIDE_MS);
    cc_snd_play(CC_SND_UNDO, 0);
    update_hud();
}

/* --------------------------------------------------------------------------
 * The roll
 * -------------------------------------------------------------------------- */

static const int8_t DXI[4] = { 0, 1, 0, -1 };
static const int8_t DYI[4] = { -1, 0, 1, 0 };

static float step_len(const cc_step_t *st)
{
    const float c = S.s * 0.5f;
    if (st->in < 0 || st->out < 0) return c;           /* the well, the drop */
    if ((st->in ^ 2) == st->out) return (float)S.s;     /* straight on        */
    return c * 1.5707963f;                              /* a quarter circle   */
}

/* Where the ball is 'f' (0..1) of the way through step st, on the tray,
 * pushed 'out' pixels to the outside of a bend. */
static void step_point(const cc_step_t *st, float f, float out, float *x, float *y)
{
    const float s = (float)S.s, c = s * 0.5f;
    const float ox = (float)cell_x(st->cell), oy = (float)cell_y(st->cell);
    float px, py;
    if (st->in < 0) {                       /* from the well out */
        px = c + DXI[st->out] * c * f;
        py = c + DYI[st->out] * c * f;
    } else if (st->out < 0) {               /* in to the drop   */
        px = c + DXI[st->in] * c * (1 - f);
        py = c + DYI[st->in] * c * (1 - f);
    } else if ((st->in ^ 2) == st->out) {   /* straight         */
        px = c + DXI[st->in] * c * (1 - 2 * f);
        py = c + DYI[st->in] * c * (1 - 2 * f);
    } else {
        /* Round the corner the two sides share. */
        const float kx = c + (DXI[st->in] + DXI[st->out]) * c;
        const float ky = c + (DYI[st->in] + DYI[st->out]) * c;
        const float a0 = atan2f(c + DYI[st->in] * c - ky, c + DXI[st->in] * c - kx);
        const float a1 = atan2f(c + DYI[st->out] * c - ky, c + DXI[st->out] * c - kx);
        float da = a1 - a0;
        while (da > 3.14159265f) da -= 6.2831853f;
        while (da < -3.14159265f) da += 6.2831853f;
        float ang = a0 + da * f;
        px = kx + (c + out) * cosf(ang);
        py = ky + (c + out) * sinf(ang);
    }
    *x = ox + px;
    *y = oy + py;
}

/* The step the ball is in at distance d, and how far through it. */
static int step_at(float d, float *f)
{
    for (int i = 0; i < S.nsteps; i++) {
        float l = step_len(&S.steps[i]);
        if (d <= l || i == S.nsteps - 1) {
            *f = l > 0 ? (d < l ? d / l : 1.0f) : 1.0f;
            return i;
        }
        d -= l;
    }
    *f = 1;
    return S.nsteps - 1;
}

static bool is_bend(const cc_step_t *st)
{
    return st->in >= 0 && st->out >= 0 && (st->in ^ 2) != st->out;
}

static void start_roll(void)
{
    S.state = ST_ROLL;
    S.pressed = false;
    S.roll_len = 0;
    for (int i = 0; i < S.nsteps; i++) S.roll_len += step_len(&S.steps[i]);
    S.roll_d = 0;
    S.roll_v = 0;
    S.roll_cell = 0;
    S.roll_phase = 0;
    S.roll_wait = now_ms() + SLIDE_MS + 220;
    S.roll_last = S.roll_wait;

    /* The score, kept now: whatever happens next the level is solved. */
    const int moves = S.nhist;
    S.prev_best = S.best[S.level];
    S.record = S.prev_best != 0 && moves < S.prev_best;
    if (!S.best[S.level] || moves < S.best[S.level]) {
        S.best[S.level] = (uint8_t)(moves > 255 ? 255 : moves);
    }
    prefs_save();
    update_hud();
}

static void show_win(void);

/* One frame of the roll: a slope pulls the ball along at a steady rate, the
 * bends brake it with the square of its speed, and the steel turns as it
 * goes. Speeds in pieces per second, so every board feels the same. */
static void roll_step(uint32_t now)
{
    if (S.roll_phase == 0) {
        if ((int32_t)(now - S.roll_wait) < 0) return;
        S.roll_phase = 1;
        S.roll_last = now;
        cc_snd_play(CC_SND_LEAVE, 0);
    }
    const float s = (float)S.s;
    float dt = (float)(now - S.roll_last) * 0.001f;
    if (dt > 0.05f) dt = 0.05f;
    S.roll_last = now;

    if (S.roll_phase == 1) {
        float f;
        int i = step_at(S.roll_d, &f);
        float v = S.roll_v;                         /* pieces a second */
        float acc = 3.2f;
        if (i == 0) acc = 1.6f + 6.0f * f;          /* out of the well, gently */
        if (is_bend(&S.steps[i])) acc -= 0.22f * v * v;
        v += acc * dt;
        if (v > 6.5f) v = 6.5f;
        if (v < 0.4f) v = 0.4f;
        S.roll_v = v;
        S.roll_d += v * s * dt;

        /* The drop starts where the channel meets the brass ring. */
        const float drop_at = S.roll_len - s * 0.20f;
        if (S.roll_d >= drop_at) {
            S.roll_d = drop_at;
            S.roll_phase = 2;
            S.drop_t0 = now;
        }
        i = step_at(S.roll_d, &f);
        if (i != S.roll_cell) {
            S.roll_cell = i;
            cc_snd_play(CC_SND_SEAM, (int)(v * 15));
        }
        /* Fast round a bend, it rides up the outer wall a little. */
        float out = is_bend(&S.steps[i]) ? v * v * 0.0016f * s : 0.0f;
        if (out > s * 0.03f) out = s * 0.03f;
        float x, y;
        step_point(&S.steps[i], f, out, &x, &y);
        ball_turn(x - S.ball_x, y - S.ball_y);
        place_ball(x, y);
        ball_paint(1.0f, 0.0f);
        cc_snd_roll(v / 6.5f);
        if (S.roll_phase == 2) {
            S.drop_x = x;
            S.drop_y = y;
            cc_snd_roll(0);
            cc_snd_play(CC_SND_DROP, 0);
        }
        return;
    }

    if (S.roll_phase == 2) {
        /* Over the rim and down: it slows, shrinks and goes dark. */
        float t = (float)(now - S.drop_t0) / 420.0f;
        if (t > 1) t = 1;
        const int ex = S.board.exit;
        float cx = (float)cell_x(ex) + s * 0.5f, cy = (float)cell_y(ex) + s * 0.5f;
        float e = 1.0f - (1.0f - t) * (1.0f - t);
        float x = S.drop_x + (cx - S.drop_x) * e, y = S.drop_y + (cy - S.drop_y) * e;
        ball_turn(x - S.ball_x, y - S.ball_y);
        place_ball(x, y);
        ball_paint(1.0f - 0.55f * t * t, t * t);
        if (t >= 1) {
            S.roll_phase = 3;
            S.drop_t0 = now;
            if (S.ball) lv_obj_add_flag(S.ball, LV_OBJ_FLAG_HIDDEN);
        }
        return;
    }

    if (S.roll_phase == 3 && (int32_t)(now - S.drop_t0) >= 300) {
        S.roll_phase = 4;
        show_win();
    }
}

/* --------------------------------------------------------------------------
 * Levels
 * -------------------------------------------------------------------------- */

/* Sets the pieces' objects up for the board as it is (after a level opens
 * or the screen turns). */
static void sync_pieces(void)
{
    for (int i = 0; i < CC_MAX_CELLS; i++) {
        if (!S.piece[i]) continue;
        if (i < S.nobj) {
            lv_image_set_src(S.piece[i], &S.piece_dsc[i]);
            lv_obj_remove_flag(S.piece[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(S.piece[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
    for (int c = 0; c < S.board.n * S.board.n; c++) place_piece(c);
}

static void load_level(int idx)
{
    if (idx < 0) idx = 0;
    if (idx >= cc_level_count()) idx = cc_level_count() - 1;
    finish_slides();
    cc_snd_roll(0);
    S.level    = idx;
    S.pressed  = false;
    S.nhist    = 0;
    S.state    = ST_PLAY;
    S.shake_obj = -1;
    memset(S.ball_m, 0, sizeof(S.ball_m));
    S.ball_m[0] = S.ball_m[4] = S.ball_m[8] = 1.0f;

    const cc_level_t *lv = cc_level_get(idx);
    if (!cc_parse(lv->map, &S.board)) {
        aos_hal_log("cauce", "level %d: bad map", idx + 1);
        cc_parse(cc_level_get(0)->map, &S.board);
    }
    S.s = S.inner / S.board.n;
    int obj = 0;
    for (int i = 0; i < CC_MAX_CELLS; i++) S.obj_at[i] = -1;
    for (int i = 0; i < S.board.n * S.board.n; i++) {
        if (i == S.board.hole) continue;
        S.obj_at[i] = (int8_t)obj;
        S.obj_home[obj] = (int8_t)i;
        obj++;
    }
    S.nobj = obj;
    paint_pieces();
    ball_buffer(S.s);
    sync_pieces();
    ball_home();
    if (S.ball) lv_obj_move_to_index(S.ball, -1);
    update_title();
    update_hud();
    prefs_save();
}

/* Back to the start: the pieces slide home, all at once. */
static void restart(void)
{
    if (S.state != ST_PLAY) return;
    finish_slides();
    S.pressed = false;
    if (S.nhist == 0) return;
    cc_parse(cc_level_get(S.level)->map, &S.board);
    for (int i = 0; i < CC_MAX_CELLS; i++) S.obj_at[i] = -1;
    S.nslides = 0;
    for (int o = 0; o < S.nobj; o++) {
        S.obj_at[S.obj_home[o]] = (int8_t)o;
        int32_t x = lv_obj_get_x(S.piece[o]), y = lv_obj_get_y(S.piece[o]);
        if (x != cell_x(S.obj_home[o]) || y != cell_y(S.obj_home[o])) {
            if (S.nslides < MAX_SLIDES) {
                slide_to(o, S.obj_home[o], HOME_MS, S.nslides == 0);
            } else {
                place_piece(S.obj_home[o]);
            }
        }
    }
    S.nhist = 0;
    cc_snd_play(CC_SND_UNDO, 0);
    update_hud();
}

/* --------------------------------------------------------------------------
 * The finger on the board
 * -------------------------------------------------------------------------- */

static int cell_at(int x, int y)
{
    if (x < 0 || y < 0 || x >= S.inner || y >= S.inner || S.s <= 0) return -1;
    int c = (y / S.s) * S.board.n + x / S.s;
    return c < S.board.n * S.board.n ? c : -1;
}

static void line_place(int off)
{
    for (int k = 0; k < S.line_n; k++) {
        const int cell = S.line_cells[k];
        const int o = S.obj_at[cell];
        if (o < 0) continue;
        lv_obj_set_pos(S.piece[o], cell_x(cell) + DXI[S.line_dir] * off,
                       cell_y(cell) + DYI[S.line_dir] * off);
    }
}

static void board_press(int x, int y)
{
    finish_slides();
    S.pressed = false;
    if (S.state != ST_PLAY) return;
    int cell = cell_at(x, y);
    if (cell < 0 || cell == S.board.hole) return;
    if (S.board.mat[cell] != CC_WOOD) {
        cc_snd_play(CC_SND_BLOCKED, 0);
        shake(cell);
        return;
    }
    S.pressed    = true;
    S.press_x    = x;
    S.press_y    = y;
    S.press_cell = cell;
    S.drag_off   = 0;
    S.scrape_off = 0;
    S.line_n     = line_to(cell, S.line_cells, &S.line_dir);
    if (S.line_n <= 0) {
        S.line_dir = -1;
        return;
    }
    for (int k = 0; k < S.line_n; k++) {
        int o = S.obj_at[S.line_cells[k]];
        if (o >= 0) lv_obj_move_to_index(S.piece[o], -1);
    }
    lv_obj_move_to_index(S.ball, -1);
}

static int toward(int x, int y, int d)
{
    return (x - S.press_x) * DXI[d] + (y - S.press_y) * DYI[d];
}

static void board_move(int x, int y)
{
    if (!S.pressed || S.line_dir < 0 || S.state != ST_PLAY) return;
    int off = toward(x, y, S.line_dir);
    if (off < 0) off = 0;
    if (off > S.s) off = S.s;
    S.drag_off = off;
    line_place(off);
}

static void board_release(int x, int y)
{
    if (!S.pressed) return;
    S.pressed = false;
    cc_snd_scrape(0);
    if (S.state != ST_PLAY) return;
    const int dx = x - S.press_x, dy = y - S.press_y;
    const bool tap = dx * dx + dy * dy < TAP_PX * TAP_PX;
    if (S.line_dir < 0) {
        /* Not in line with the gap: it budges, nothing more. */
        if (tap) {
            cc_snd_play(CC_SND_BLOCKED, 0);
            shake(S.press_cell);
        }
        return;
    }
    /* The release point counts too: a quick swipe may come as a press and
     * a release with nothing in between. */
    board_move(x, y);
    if (tap || S.drag_off >= (int)(S.s * COMMIT)) {
        uint32_t ms = (uint32_t)(SLIDE_MS * (S.s - S.drag_off) / S.s) + 40;
        for (int k = 0; k < S.line_n; k++) move_piece(S.line_cells[k], true, ms);
        if (tap) cc_snd_scrape(0.5f);
        update_hud();
        check_solved();
    } else {
        for (int k = 0; k < S.line_n; k++) {
            int o = S.obj_at[S.line_cells[k]];
            if (o >= 0) slide_to(o, S.line_cells[k], BACK_MS, false);
        }
    }
}

static void board_event(lv_event_t *e)
{
    if (S.closing || !S.tray) return;
    lv_indev_t *indev = lv_indev_active();
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    lv_area_t a;
    lv_obj_get_coords(S.tray, &a);
    const int x = p.x - a.x1, y = p.y - a.y1;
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
 * Screens
 * -------------------------------------------------------------------------- */

static void build_ui(void);
static void refresh_menu(void);

static void hide_win(void)
{
    if (S.win_dim) lv_obj_add_flag(S.win_dim, LV_OBJ_FLAG_HIDDEN);
    if (S.win_panel) lv_obj_add_flag(S.win_panel, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < MAX_SPARKS; i++) {
        if (S.sparks[i].o) lv_obj_add_flag(S.sparks[i].o, LV_OBJ_FLAG_HIDDEN);
        S.sparks[i].life = 0;
    }
    aos_pad_menu_clear(&S.pm);
}

static void menu_mark(bool on);

static void show_menu(void)
{
    finish_slides();
    cc_snd_roll(0);
    S.pressed = false;
    S.state   = ST_MENU;
    hide_win();
    lv_obj_add_flag(S.play, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(S.menu, LV_OBJ_FLAG_HIDDEN);
    refresh_menu();
    menu_mark(false);
    S.menu_cursor = S.level;
    if (S.menu_cursor_shown) menu_mark(true);
    if (S.tile[S.level]) lv_obj_scroll_to_view(S.tile[S.level], LV_ANIM_OFF);
    aos_pad_reset(&S.pad, now_ms());
}

static void start_level(int idx)
{
    hide_win();
    lv_obj_add_flag(S.menu, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(S.play, LV_OBJ_FLAG_HIDDEN);
    load_level(idx);
    aos_pad_reset(&S.pad, now_ms());
}

static void spark_burst(int32_t cx, int32_t cy)
{
    uint32_t seed = now_ms() * 2654435761u;
    int made = 0;
    for (int i = 0; i < MAX_SPARKS && made < 12; i++) {
        spark_t *sp = &S.sparks[i];
        if (sp->life || !sp->o) continue;
        seed = seed * 1664525u + 1013904223u;
        float ang = (float)(seed >> 8 & 1023) * (6.2831853f / 1024.0f);
        float v = 0.25f + (float)(seed >> 20 & 255) / 255.0f * 0.35f;
        sp->x = (float)cx;
        sp->y = (float)cy;
        sp->vx = cosf(ang) * v;
        sp->vy = sinf(ang) * v - 0.12f;
        sp->t0 = now_ms();
        sp->life = 520 + (seed >> 4 & 255);
        lv_obj_remove_flag(sp->o, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_to_index(sp->o, -1);
        made++;
    }
}

static void sparks_step(uint32_t now)
{
    for (int i = 0; i < MAX_SPARKS; i++) {
        spark_t *sp = &S.sparks[i];
        if (!sp->life || !sp->o) continue;
        uint32_t age = now - sp->t0;
        if (age >= sp->life) {
            sp->life = 0;
            lv_obj_add_flag(sp->o, LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        float t = (float)age;
        float x = sp->x + sp->vx * t, y = sp->y + sp->vy * t + 0.0004f * t * t;
        lv_obj_set_pos(sp->o, (int32_t)x - 5, (int32_t)y - 5);
        /* bg_opa, not opa: a part opacity would draw it on a layer of its own */
        lv_obj_set_style_bg_opa(sp->o, (lv_opa_t)(255 * (1.0f - (float)age / (float)sp->life)), 0);
    }
}

static void show_win(void)
{
    const cc_level_t *lv = cc_level_get(S.level);
    const int  moves = S.nhist;
    const int  st    = cc_stars(moves, lv->min);
    bool last = true;
    for (int i = 0; i < cc_level_count(); i++) if (!S.best[i]) last = false;

    S.state = ST_WIN;
    S.win_t0 = now_ms();
    S.win_stars = st;
    S.win_popped = 0;
    S.win_slid = false;
    S.win_settled = 0;
    S.win_measured = false;
    S.win_frames = 0;
    S.win_worst = 0;
    S.win_last = S.win_t0;
    lv_label_set_text(S.win_title, last ? _("¡Todos resueltos!") : _("¡Adentro!"));
    if (moves == 1) {
        lv_label_set_text_fmt(S.win_info, _("En %d movimiento. El mínimo es %d."), moves, lv->min);
    } else {
        lv_label_set_text_fmt(S.win_info, _("En %d movimientos. El mínimo es %d."), moves, lv->min);
    }
    if (moves <= lv->min) {
        lv_label_set_text(S.win_rec, _("¡Perfecto: con el mínimo!"));
    } else if (S.record) {
        lv_label_set_text_fmt(S.win_rec, _("¡Récord! Antes: %d"), S.prev_best);
    } else if (S.prev_best) {
        lv_label_set_text_fmt(S.win_rec, _("Tu mejor sigue siendo %d"), S.prev_best);
    } else {
        lv_label_set_text(S.win_rec, _("Probá llegar con menos movimientos"));
    }
    for (int k = 0; k < 3; k++) {
        lv_image_set_src(S.win_star[k], &S.star_dsc[2][0]);
        lv_image_set_scale(S.win_star[k], 0);
    }
    const bool has_next = S.level + 1 < cc_level_count();
    if (has_next) lv_obj_remove_flag(S.btn_next, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(S.btn_next, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(S.win_dim, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(S.win_panel, LV_OBJ_FLAG_HIDDEN);
    /* The board darkens at once (its dim is drawn once, not faded over the
     * whole screen frame after frame) and the panel comes up from below. */
    lv_obj_set_y(S.win_panel, S.win_panel_y + 90);
    lv_obj_t *items[] = { S.btn_list, S.btn_again, S.btn_next };
    aos_pad_menu_set(&S.pm, items, 3, has_next ? 2 : 1);
    cc_snd_play(CC_SND_WIN, 0);
    update_hud();
    aos_pad_reset(&S.pad, now_ms());
}

/* The results come in: the panel rises, the stars pop one after another
 * with a spray of sparks for each one earned. Each property is touched only
 * while it changes, and never set again once it has settled: every set
 * makes LVGL draw that object again. */
static void win_step(uint32_t now)
{
    uint32_t age = now - S.win_t0;
    if (!S.win_slid) {
        float t = (float)age / 240.0f;
        if (t >= 1) {
            lv_obj_set_y(S.win_panel, S.win_panel_y);
            S.win_slid = true;
        } else {
            float e = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
            lv_obj_set_y(S.win_panel, S.win_panel_y + (int32_t)((1.0f - e) * 90));
        }
    }

    for (int k = 0; k < 3; k++) {
        if (S.win_settled & (1u << k)) continue;
        const uint32_t at = 300 + (uint32_t)k * 260;
        if (age < at) continue;
        if (S.win_popped <= k) {
            S.win_popped = k + 1;
            bool lit = k < S.win_stars;
            lv_image_set_src(S.win_star[k], &S.star_dsc[2][lit ? 1 : 0]);
            if (lit) {
                cc_snd_play(CC_SND_STAR, k);
                lv_area_t a, r;
                lv_obj_get_coords(S.win_star[k], &a);
                lv_obj_get_coords(S.root, &r);
                spark_burst((a.x1 + a.x2) / 2 - r.x1, (a.y1 + a.y2) / 2 - r.y1);
            }
        }
        /* Over-shoot and settle. */
        float u = (float)(age - at) / 300.0f;
        if (u >= 1) {
            lv_image_set_scale(S.win_star[k], LV_SCALE_NONE);
            S.win_settled |= (uint8_t)(1u << k);
            continue;
        }
        float sc = u < 0.6f ? 1.25f * (u / 0.6f) : 1.25f - 0.25f * ((u - 0.6f) / 0.4f);
        lv_image_set_scale(S.win_star[k], (uint32_t)(256 * sc));
    }
}

/* Whether the results are still moving (the panel, a star or a spark). */
static bool win_moving(void)
{
    if (!S.win_slid || S.win_settled != 7) return true;
    for (int i = 0; i < MAX_SPARKS; i++) if (S.sparks[i].life) return true;
    return false;
}

/* Counts the results' frames and the longest gap between two, and logs
 * them once it has all settled: on the board that is how the animation is
 * measured. */
static void win_measure(uint32_t now)
{
    if (S.win_measured) return;
    uint32_t gap = now - S.win_last;
    S.win_last = now;
    S.win_frames++;
    if (gap > S.win_worst) S.win_worst = gap;
    if (!win_moving()) {
        S.win_measured = true;
        aos_hal_log("cauce", "results: %u frames in %u ms, worst frame %u ms",
                    (unsigned)S.win_frames, (unsigned)(now - S.win_t0), (unsigned)S.win_worst);
    }
}

/* --------------------------------------------------------------------------
 * The level list
 * -------------------------------------------------------------------------- */

static void paint_thumb(int i, bool dim)
{
    if (!S.thumb_buf[i] || S.thumb_dim[i] == (int8_t)dim) return;
    cc_board_t b;
    if (!cc_parse(cc_level_get(i)->map, &b)) return;
    cc_art_set_wood(chapter_of(i));
    cc_art_thumb(S.thumb_buf[i], S.thumb_size, &b, dim);
    make_dsc(&S.thumb_dsc[i], S.thumb_buf[i], S.thumb_size, S.thumb_size, LV_COLOR_FORMAT_RGB565);
    lv_image_cache_drop(&S.thumb_dsc[i]);
    S.thumb_dim[i] = (int8_t)dim;
    if (S.tile_img[i]) {
        lv_image_set_src(S.tile_img[i], &S.thumb_dsc[i]);
        lv_obj_invalidate(S.tile_img[i]);
    }
}

static void refresh_menu(void)
{
    if (!S.menu) return;
    int total = 0;
    int chap[CHAPTERS] = { 0 };
    const int next = next_level();
    for (int i = 0; i < cc_level_count() && i < MAX_LEVELS; i++) {
        int st = stars_of(i);
        total += st;
        chap[chapter_of(i)] += st;
        bool open = unlocked(i);
        paint_thumb(i, !open);
        if (!S.tile[i]) continue;
        lv_obj_set_style_border_color(S.tile[i], lv_color_hex(i == next ? C_GOLD : C_CARD_LINE), 0);
        lv_obj_set_style_border_width(S.tile[i], i == next ? 3 : 1, 0);
        lv_image_set_src(S.tile_strip[i], &S.strip_dsc[st]);
        if (open) {
            lv_obj_add_flag(S.tile_lock[i], LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(S.tile_strip[i], LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_text_color(S.tile_num[i], lv_color_hex(C_CREAM), 0);
        } else {
            lv_obj_remove_flag(S.tile_lock[i], LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(S.tile_strip[i], LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_text_color(S.tile_num[i], lv_color_hex(0x6A5A4C), 0);
        }
    }
    for (int c = 0; c < CHAPTERS; c++) {
        if (S.chap_lbl[c]) {
            lv_label_set_text_fmt(S.chap_lbl[c], "%d/%d", chap[c], 3 * PER_CHAPTER);
        }
    }
    lv_label_set_text_fmt(S.lbl_total, _("%d de %d estrellas"), total, 3 * cc_level_count());
    lv_label_set_text_fmt(S.lbl_play, _("Jugar el nivel %d"), next + 1);
}

static void menu_mark(bool on)
{
    lv_obj_t *o = S.menu_cursor < 0 ? S.btn_play : S.tile[S.menu_cursor];
    if (!o) return;
    lv_obj_set_style_outline_width(o, on ? 5 : 0, 0);
    lv_obj_set_style_outline_pad(o, on ? 4 : 0, 0);
    lv_obj_set_style_outline_color(o, lv_color_white(), 0);
    lv_obj_set_style_outline_opa(o, LV_OPA_COVER, 0);
}

/* The nearest tile from the cursor in direction (dx, dy), by where they lie
 * on the screen: -1 for the play button above the first row, or the
 * cursor itself if there is nothing that way. */
static int menu_neighbour(int dx, int dy)
{
    lv_obj_t *cur = S.menu_cursor < 0 ? S.btn_play : S.tile[S.menu_cursor];
    if (!cur) return S.menu_cursor;
    lv_area_t a;
    lv_obj_get_coords(cur, &a);
    const int cx = (a.x1 + a.x2) / 2, cy = (a.y1 + a.y2) / 2;
    int best = S.menu_cursor, best_score = 0x7FFFFFFF;
    for (int i = 0; i < cc_level_count(); i++) {
        if (!S.tile[i] || i == S.menu_cursor) continue;
        lv_area_t b;
        lv_obj_get_coords(S.tile[i], &b);
        const int x = (b.x1 + b.x2) / 2 - cx, y = (b.y1 + b.y2) / 2 - cy;
        int along = x * dx + y * dy, across = dx ? (y < 0 ? -y : y) : (x < 0 ? -x : x);
        if (along <= 10) continue;
        if (dx && across > 20) continue;            /* left and right stay on the row */
        int score = along + across * 3;
        if (score < best_score) {
            best_score = score;
            best = i;
        }
    }
    if (best == S.menu_cursor && dy < 0 && S.menu_cursor >= 0) return -1;
    return best;
}

static void menu_pad(void)
{
    aos_pad_t *p = &S.pad;
    if (aos_pad_pressed(p, AOS_PAD_START)) {
        start_level(next_level());
        return;
    }
    int dx = 0, dy = 0;
    if (aos_pad_repeat(p, AOS_PAD_LEFT)) dx = -1;
    else if (aos_pad_repeat(p, AOS_PAD_RIGHT)) dx = 1;
    else if (aos_pad_repeat(p, AOS_PAD_UP)) dy = -1;
    else if (aos_pad_repeat(p, AOS_PAD_DOWN)) dy = 1;
    if (dx || dy) {
        if (!S.menu_cursor_shown) {
            S.menu_cursor_shown = true;
        } else {
            menu_mark(false);
            if (S.menu_cursor < 0) {
                if (dy > 0) S.menu_cursor = 0;
            } else {
                S.menu_cursor = menu_neighbour(dx, dy);
            }
        }
        menu_mark(true);
        cc_snd_play(CC_SND_TAP, 0);
        lv_obj_t *o = S.menu_cursor < 0 ? S.btn_play : S.tile[S.menu_cursor];
        if (o) lv_obj_scroll_to_view(o, LV_ANIM_ON);
    }
    if (aos_pad_pressed(p, AOS_PAD_A) && S.menu_cursor_shown) {
        if (S.menu_cursor < 0) {
            start_level(next_level());
        } else if (unlocked(S.menu_cursor)) {
            cc_snd_play(CC_SND_TAP, 0);
            start_level(S.menu_cursor);
        } else {
            cc_snd_play(CC_SND_BLOCKED, 0);
        }
    }
}

/* --------------------------------------------------------------------------
 * Buttons
 * -------------------------------------------------------------------------- */

static void cb_levels(lv_event_t *e)
{
    (void)e;
    if (S.state == ST_ROLL) return;
    show_menu();
}

static void cb_restart(lv_event_t *e)
{
    (void)e;
    restart();
}

static void cb_undo(lv_event_t *e)
{
    (void)e;
    undo();
}

static void sound_label(void)
{
    if (S.lbl_sound) lv_label_set_text(S.lbl_sound, S.sound ? AOS_SYM_VOLUME_HIGH : AOS_SYM_VOLUME_OFF);
}

static void cb_sound(lv_event_t *e)
{
    (void)e;
    S.sound = !S.sound;
    cc_snd_enable(S.sound);
    sound_label();
    prefs_save();
}

static void cb_next(lv_event_t *e)
{
    (void)e;
    if (S.level + 1 < cc_level_count()) start_level(S.level + 1);
}

static void cb_again(lv_event_t *e)
{
    (void)e;
    start_level(S.level);
}

static void cb_list(lv_event_t *e)
{
    (void)e;
    show_menu();
}

static void cb_play(lv_event_t *e)
{
    (void)e;
    start_level(next_level());
}

static void cb_tile(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= cc_level_count()) return;
    if (!unlocked(i)) {
        cc_snd_play(CC_SND_BLOCKED, 0);
        return;
    }
    start_level(i);
}

/* --------------------------------------------------------------------------
 * Building the screens
 * -------------------------------------------------------------------------- */

static lv_obj_t *round_btn(lv_obj_t *parent, int x, int y, int d, const char *glyph, bool sym_font,
                           lv_event_cb_t cb, lv_obj_t **lbl_out)
{
    lv_obj_t *b = button(parent, "", false, d, d, cb, lbl_out);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_t *l = lv_obj_get_child(b, 0);
    if (sym_font) lv_obj_set_style_text_font(l, &aos_sym_44, 0);
    lv_label_set_text(l, glyph);
    lv_obj_center(l);
    return b;
}

/* The box's image: painted for this tray's side, once. */
static bool box_paint(void)
{
    if (S.box_painted == S.inner && S.box_buf) return true;
    const int w = S.box_w;
    if (S.box_img) lv_image_set_src(S.box_img, NULL);
    free(S.box_buf);
    S.box_buf = ps_alloc((size_t)w * w * 2);
    if (!S.box_buf) return false;
    const uint32_t t0 = now_ms();
    cc_art_box(S.box_buf, w, w, S.frame, S.frame, S.inner, 77);
    make_dsc(&S.box_dsc, S.box_buf, w, w, LV_COLOR_FORMAT_RGB565);
    lv_image_cache_drop(&S.box_dsc);
    S.box_painted = S.inner;
    aos_hal_log("cauce", "box %d px painted in %u ms", w, (unsigned)(now_ms() - t0));
    return true;
}

static void build_play(void)
{
    const int W = S.W, H = S.H;
    S.play = plain(S.root);
    lv_obj_set_size(S.play, W, H);

    int bx, by;
    if (!S.land) {
        bx = (W - S.box_w) / 2;
        by = 148;
    } else {
        bx = 36;
        by = (H - S.box_w) / 2;
    }
    box_paint();
    S.box_img = image(S.play, &S.box_dsc);
    lv_obj_set_pos(S.box_img, bx, by);

    S.tray = plain(S.play);
    lv_obj_set_pos(S.tray, bx + S.frame, by + S.frame);
    lv_obj_set_size(S.tray, S.inner, S.inner);
    lv_obj_add_flag(S.tray, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(S.tray, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_add_event_cb(S.tray, board_event, LV_EVENT_ALL, NULL);
    for (int i = 0; i < CC_MAX_CELLS; i++) {
        S.piece[i] = image(S.tray, NULL);
        lv_obj_add_flag(S.piece[i], LV_OBJ_FLAG_HIDDEN);
    }
    S.ball = image(S.tray, NULL);

    /* The header: the level list, the level's name, the sound. */
    int hx0, hx1, hy;
    if (!S.land) {
        hx0 = 24;
        hx1 = W - 24;
        hy = 38;
    } else {
        hx0 = bx + S.box_w + 36;
        hx1 = W - 36;
        hy = 40;
    }
    const int rb = 84;
    S.btn_levels = round_btn(S.play, hx0, hy, rb, LV_SYMBOL_LIST, false, cb_levels, NULL);
    S.btn_sound = round_btn(S.play, hx1 - rb, hy, rb, "", true, cb_sound, &S.lbl_sound);
    sound_label();
    S.lbl_title = label(S.play, aos_font_title, C_CREAM, "");
    lv_obj_set_width(S.lbl_title, hx1 - hx0 - 2 * rb - 20);
    lv_obj_set_style_text_align(S.lbl_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(S.lbl_title, hx0 + rb + 10, hy + 2);
    S.lbl_sub = label(S.play, aos_font_caption, C_DIM, "");
    lv_obj_set_width(S.lbl_sub, hx1 - hx0 - 2 * rb - 20);
    lv_obj_set_style_text_align(S.lbl_sub, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(S.lbl_sub, hx0 + rb + 10, hy + 50);

    /* The card under the box: moves, least, stars. */
    int cx, cy, cw, ch = 176;
    if (!S.land) {
        cx = 24;
        cy = by + S.box_w + 26;
        cw = W - 48;
    } else {
        cx = hx0;
        cy = hy + rb + 40;
        cw = hx1 - hx0;
    }
    lv_obj_t *c = card(S.play, cx, cy, cw, ch);
    const int col = cw / 3;
    for (int k = 0; k < 2; k++) {
        lv_obj_t *cap = label(c, aos_font_caption, C_DIM, k == 0 ? _("Movimientos") : _("Mínimo"));
        lv_obj_set_width(cap, col);
        lv_obj_set_style_text_align(cap, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(cap, k * col, 22);
        lv_obj_t *num = label(c, aos_font_large, k == 0 ? C_CREAM : C_GOLD, "0");
        lv_obj_set_width(num, col);
        lv_obj_set_style_text_align(num, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(num, k * col, 58);
        if (k == 0) S.lbl_moves = num;
        else S.lbl_min = num;
    }
    for (int k = 0; k < 3; k++) {
        S.hud_star[k] = image(c, &S.star_dsc[1][0]);
        lv_obj_set_pos(S.hud_star[k], 2 * col + (col - 3 * STAR_MD - 8) / 2 + k * (STAR_MD + 4), 30);
    }
    S.lbl_best = label(c, aos_font_caption, C_DIM, "");
    lv_obj_set_width(S.lbl_best, col);
    lv_obj_set_style_text_align(S.lbl_best, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(S.lbl_best, 2 * col, 102);
    /* Two thin rules between the columns. */
    for (int k = 1; k < 3; k++) {
        lv_obj_t *r = plain(c);
        lv_obj_set_size(r, 1, ch - 48);
        lv_obj_set_pos(r, k * col, 24);
        lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(r, lv_color_hex(C_CARD_LINE), 0);
    }

    /* Undo and start over. */
    const int bh = 100;
    int bw2, by2;
    if (!S.land) {
        bw2 = (W - 48 - 24) / 2;
        by2 = cy + ch + 28;
    } else {
        bw2 = (cw - 24) / 2;
        by2 = cy + ch + 28;
    }
    S.btn_undo = button(S.play, LV_SYMBOL_LEFT "  ", false, bw2, bh, cb_undo, NULL);
    lv_label_set_text_fmt(lv_obj_get_child(S.btn_undo, 0), "%s  %s", LV_SYMBOL_LEFT, _("Deshacer"));
    lv_obj_set_pos(S.btn_undo, cx, by2);
    S.btn_restart = button(S.play, "", false, bw2, bh, cb_restart, NULL);
    lv_label_set_text_fmt(lv_obj_get_child(S.btn_restart, 0), "%s  %s", LV_SYMBOL_REFRESH, _("Reiniciar"));
    lv_obj_set_pos(S.btn_restart, cx + bw2 + 24, by2);

    if (S.land) {
        /* The rule of the game, in the room left under the buttons. */
        lv_obj_t *hint = label(S.play, aos_font_caption, 0x7D6B5A,
                               _("Deslizá las piezas hasta unir la entrada roja con la salida azul."));
        lv_obj_set_width(hint, cw);
        lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(hint, cx, by2 + bh + 30);
    } else {
        lv_obj_t *hint = label(S.play, aos_font_caption, 0x7D6B5A,
                               _("Deslizá las piezas hasta unir la entrada roja con la salida azul."));
        lv_obj_set_width(hint, W - 80);
        lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(hint, 40, by2 + bh + 26);
    }

    /* The results, over everything. */
    S.win_dim = plain(S.play);
    lv_obj_set_size(S.win_dim, W, H);
    lv_obj_set_style_bg_opa(S.win_dim, 150, 0);
    lv_obj_set_style_bg_color(S.win_dim, lv_color_hex(0x000000), 0);
    lv_obj_add_flag(S.win_dim, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(S.win_dim, LV_OBJ_FLAG_HIDDEN);

    const int pw = S.land ? 640 : W - 64, ph = 560;
    S.win_panel = plain(S.play);
    lv_obj_set_size(S.win_panel, pw, ph);
    S.win_panel_y = S.land ? (H - ph) / 2 : by + S.box_w / 2 - ph / 2 + 20;
    lv_obj_set_pos(S.win_panel, (W - pw) / 2, S.win_panel_y);
    lv_obj_set_style_radius(S.win_panel, 32, 0);
    lv_obj_set_style_bg_opa(S.win_panel, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(S.win_panel, lv_color_hex(0x2E2117), 0);
    lv_obj_set_style_bg_grad_color(S.win_panel, lv_color_hex(0x1A120C), 0);
    lv_obj_set_style_bg_grad_dir(S.win_panel, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_border_width(S.win_panel, 3, 0);
    lv_obj_set_style_border_color(S.win_panel, lv_color_hex(0x7A5232), 0);
    lv_obj_set_style_shadow_width(S.win_panel, 40, 0);
    lv_obj_set_style_shadow_color(S.win_panel, lv_color_hex(0x000000), 0);
    lv_obj_set_style_shadow_opa(S.win_panel, LV_OPA_60, 0);
    lv_obj_add_flag(S.win_panel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(S.win_panel, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_add_flag(S.win_panel, LV_OBJ_FLAG_HIDDEN);

    S.win_title = label(S.win_panel, aos_font_title, C_GOLD, "");
    lv_obj_set_width(S.win_title, pw);
    lv_obj_set_style_text_align(S.win_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(S.win_title, 0, 36);
    for (int k = 0; k < 3; k++) {
        S.win_star[k] = image(S.win_panel, &S.star_dsc[2][0]);
        lv_image_set_pivot(S.win_star[k], STAR_BG / 2, STAR_BG / 2);
        int sx = pw / 2 - STAR_BG / 2 + (k - 1) * (STAR_BG + 26);
        lv_obj_set_pos(S.win_star[k], sx, 108 + (k == 1 ? -16 : 6));
    }
    S.win_info = label(S.win_panel, aos_font_body, C_CREAM, "");
    lv_obj_set_width(S.win_info, pw - 40);
    lv_obj_set_style_text_align(S.win_info, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(S.win_info, 20, 270);
    S.win_rec = label(S.win_panel, aos_font_small, C_DIM, "");
    lv_obj_set_width(S.win_rec, pw - 40);
    lv_obj_set_style_text_align(S.win_rec, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(S.win_rec, 20, 318);

    const int gb = 20, bw3 = (pw - 48 - 2 * gb) / 3;
    S.btn_list = button(S.win_panel, "", false, bw3, 96, cb_list, NULL);
    lv_label_set_text(lv_obj_get_child(S.btn_list, 0), _("Niveles"));
    lv_obj_set_pos(S.btn_list, 24, ph - 96 - 36);
    S.btn_again = button(S.win_panel, "", false, bw3, 96, cb_again, NULL);
    lv_label_set_text(lv_obj_get_child(S.btn_again, 0), _("Otra vez"));
    lv_obj_set_pos(S.btn_again, 24 + bw3 + gb, ph - 96 - 36);
    S.btn_next = button(S.win_panel, "", true, bw3, 96, cb_next, NULL);
    lv_label_set_text(lv_obj_get_child(S.btn_next, 0), _("Siguiente"));
    lv_obj_set_pos(S.btn_next, 24 + 2 * (bw3 + gb), ph - 96 - 36);

    for (int i = 0; i < MAX_SPARKS; i++) {
        lv_obj_t *o = plain(S.play);
        lv_obj_set_size(o, 10, 10);
        lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(o, lv_color_hex(i % 3 ? C_GOLD : 0xFFF2C4), 0);
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
        S.sparks[i].o = o;
        S.sparks[i].life = 0;
    }
}

static void build_menu(void)
{
    const int W = S.W, H = S.H;
    S.menu = plain(S.root);
    lv_obj_set_size(S.menu, W, H);

    S.menu_list = plain(S.menu);
    lv_obj_set_size(S.menu_list, W, H);
    lv_obj_add_flag(S.menu_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(S.menu_list, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(S.menu_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(S.menu_list, LV_SCROLLBAR_MODE_OFF);

    const int side = S.land ? 40 : 24;
    const int cols = S.land ? 7 : 4;
    const int gap = 16;
    const int tw = (W - 2 * side - (cols - 1) * gap) / cols;
    const int thumb = tw - 28;
    const int th = thumb + 14 + 66;
    int y = 40;

    /* The title, and the way into the next level. */
    lv_obj_t *t = label(S.menu_list, aos_font_huge, C_CREAM, "Cauce");
    lv_obj_set_pos(t, side, y);
    lv_obj_t *sub = label(S.menu_list, aos_font_small, C_DIM,
                          _("Deslizá las piezas, uní la entrada con la salida y la bolita rueda."));
    lv_label_set_long_mode(sub, LV_LABEL_LONG_MODE_WRAP);
    S.lbl_total = label(S.menu_list, aos_font_small, C_GOLD, "");
    const int pbw = S.land ? 420 : W - 2 * side;
    S.btn_play = button(S.menu_list, "", true, pbw, 100, cb_play, &S.lbl_play);
    if (!S.land) {
        lv_obj_set_width(sub, W - 2 * side);
        lv_obj_set_pos(sub, side, y + 84);
        lv_obj_set_pos(S.lbl_total, side, y + 160);
        lv_obj_set_pos(S.btn_play, side, y + 210);
        y += 350;
    } else {
        lv_obj_set_width(sub, W - 2 * side - pbw - 40);
        lv_obj_set_pos(sub, side, y + 84);
        lv_obj_set_pos(S.lbl_total, side, y + 160);
        lv_obj_set_pos(S.btn_play, W - side - pbw, y + 20);
        y += 230;
    }

    /* The thumbnails' buffers, for this size. */
    if (S.thumb_size != thumb) {
        for (int i = 0; i < MAX_LEVELS; i++) {
            free(S.thumb_buf[i]);
            S.thumb_buf[i] = ps_alloc((size_t)thumb * thumb * 2);
            S.thumb_dim[i] = -1;
        }
        S.thumb_size = thumb;
    }

    for (int c = 0; c < CHAPTERS; c++) {
        lv_obj_t *h = label(S.menu_list, aos_font_title, C_CREAM, "");
        lv_label_set_text_fmt(h, "%s  ·  %d×%d", _(CHAPTER_NAME[c]), 4 + c, 4 + c);
        lv_obj_set_pos(h, side, y);
        lv_obj_t *si = image(S.menu_list, &S.star_dsc[0][1]);
        lv_obj_set_pos(si, W - side - 120, y + 10);
        S.chap_lbl[c] = label(S.menu_list, aos_font_small, C_DIM, "");
        lv_obj_set_pos(S.chap_lbl[c], W - side - 88, y + 8);
        y += 64;
        int i0 = c * PER_CHAPTER;
        for (int k = 0; k < PER_CHAPTER && i0 + k < cc_level_count(); k++) {
            const int i = i0 + k;
            const int x = side + (k % cols) * (tw + gap);
            const int ty = y + (k / cols) * (th + gap);
            lv_obj_t *tile = plain(S.menu_list);
            lv_obj_set_pos(tile, x, ty);
            lv_obj_set_size(tile, tw, th);
            lv_obj_set_style_radius(tile, 20, 0);
            lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_color(tile, lv_color_hex(C_CARD), 0);
            lv_obj_set_style_bg_color(tile, lv_color_hex(0x35261A), LV_STATE_PRESSED);
            lv_obj_set_style_border_width(tile, 1, 0);
            lv_obj_set_style_border_color(tile, lv_color_hex(C_CARD_LINE), 0);
            lv_obj_add_flag(tile, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(tile, cb_tile, LV_EVENT_CLICKED, (void *)(intptr_t)i);
            S.tile[i] = tile;
            S.tile_img[i] = image(tile, NULL);
            lv_obj_set_pos(S.tile_img[i], 14, 14);
            S.tile_lock[i] = label(tile, &aos_sym_44, 0xD8C8B0, AOS_SYM_LOCK);
            lv_obj_set_pos(S.tile_lock[i], 14 + thumb / 2 - 22, 14 + thumb / 2 - 24);
            S.tile_num[i] = label(tile, aos_font_body, C_CREAM, "");
            lv_label_set_text_fmt(S.tile_num[i], "%d", i + 1);
            lv_obj_set_pos(S.tile_num[i], 16, thumb + 26);
            S.tile_strip[i] = image(tile, &S.strip_dsc[0]);
            lv_obj_set_pos(S.tile_strip[i], tw - STRIP_W - 12, thumb + 32);
        }
        int rows = (PER_CHAPTER + cols - 1) / cols;
        y += rows * (th + gap) + 34;
    }
    lv_obj_t *pad = plain(S.menu_list);
    lv_obj_set_size(pad, 10, 40);
    lv_obj_set_pos(pad, 0, y);
    for (int i = 0; i < MAX_LEVELS; i++) S.thumb_dim[i] = S.thumb_buf[i] ? S.thumb_dim[i] : -1;
}

static void build_ui(void)
{
    lv_obj_clean(S.root);
    S.play = S.menu = NULL;
    S.ball = S.tray = S.box_img = NULL;
    memset(S.piece, 0, sizeof(S.piece));
    memset(S.tile, 0, sizeof(S.tile));
    memset(S.tile_img, 0, sizeof(S.tile_img));
    memset(S.chap_lbl, 0, sizeof(S.chap_lbl));
    memset(S.sparks, 0, sizeof(S.sparks));
    S.lbl_sound = NULL;
    S.win_dim = S.win_panel = NULL;
    aos_pad_menu_clear(&S.pm);

    S.W = lv_obj_get_width(S.root);
    S.H = lv_obj_get_height(S.root);
    S.land = S.W > S.H;
    lv_obj_set_style_bg_color(S.root, lv_color_hex(0x1C1410), 0);
    lv_obj_set_style_bg_grad_color(S.root, lv_color_hex(0x0A0705), 0);
    lv_obj_set_style_bg_grad_dir(S.root, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(S.root, LV_OPA_COVER, 0);

    /* The tray: the largest multiple of 60 (so 4, 5 and 6 pieces divide it)
     * that fits with its frame. */
    const int room = S.land ? S.H - 40 : (S.W - 6 < S.H * 56 / 100 ? S.W - 6 : S.H * 56 / 100);
    int inner = 840;
    while (inner > 240 && inner + 2 * cc_art_frame(inner) > room) inner -= 60;
    S.inner = inner;
    S.frame = cc_art_frame(inner);
    S.box_w = inner + 2 * S.frame;

    build_play();
    build_menu();
    S.built = true;
}

/* Puts the game's state back on the objects just built. */
static void restore_view(void)
{
    if (S.state == ST_MENU) {
        lv_obj_add_flag(S.play, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(S.menu, LV_OBJ_FLAG_HIDDEN);
        refresh_menu();
        if (S.tile[S.level]) lv_obj_scroll_to_view(S.tile[S.level], LV_ANIM_OFF);
        return;
    }
    lv_obj_add_flag(S.menu, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(S.play, LV_OBJ_FLAG_HIDDEN);
    S.s = S.inner / S.board.n;
    if (S.painted_s != S.s || S.painted_level != S.level) paint_pieces();
    ball_buffer(S.s);
    sync_pieces();
    update_title();
    if (S.state == ST_ROLL || S.state == ST_WIN) {
        /* Mid-roll the ball has gone down by the time the screen settles. */
        if (S.ball) lv_obj_add_flag(S.ball, LV_OBJ_FLAG_HIDDEN);
        S.roll_phase = 4;
        show_win();
        S.win_t0 = now_ms() - 2000;
        S.win_popped = 0;
        S.win_measured = true;      /* a turned screen is no measure */
    } else {
        ball_home();
        lv_obj_move_to_index(S.ball, -1);
    }
    update_hud();
}

/* --------------------------------------------------------------------------
 * The frame
 * -------------------------------------------------------------------------- */

static void play_pad(void)
{
    aos_pad_t *p = &S.pad;
    if (aos_pad_pressed(p, AOS_PAD_START)) {
        show_menu();
        return;
    }
    if (S.state != ST_PLAY) return;
    if (aos_pad_pressed(p, AOS_PAD_B | AOS_PAD_L)) undo();
    if (aos_pad_pressed(p, AOS_PAD_R)) restart();
    if (aos_pad_repeat(p, AOS_PAD_UP)) pad_slide(CC_N);
    else if (aos_pad_repeat(p, AOS_PAD_DOWN)) pad_slide(CC_S);
    else if (aos_pad_repeat(p, AOS_PAD_LEFT)) pad_slide(CC_W);
    else if (aos_pad_repeat(p, AOS_PAD_RIGHT)) pad_slide(CC_E);
}

static float ease_out(float t)
{
    float u = 1.0f - t;
    return 1.0f - u * u * u;
}

static void slides_step(uint32_t now)
{
    bool knock = false;
    float speed = 0;
    for (int i = 0; i < S.nslides;) {
        slide_t *sl = &S.slides[i];
        lv_obj_t *o = S.piece[sl->obj];
        float t = (float)(now - sl->t0) / (float)sl->ms;
        if (t >= 1.0f || !o) {
            if (o) lv_obj_set_pos(o, sl->x1, sl->y1);
            knock |= sl->knock;
            S.slides[i] = S.slides[--S.nslides];
            continue;
        }
        float e = ease_out(t);
        lv_obj_set_pos(o, sl->x0 + (int32_t)((sl->x1 - sl->x0) * e),
                       sl->y0 + (int32_t)((sl->y1 - sl->y0) * e));
        speed = 0.35f + 0.5f * (1.0f - t);
        i++;
    }
    if (knock) cc_snd_play(CC_SND_KNOCK, 0);
    if (!S.pressed) cc_snd_scrape(speed);
}

static void shake_step(uint32_t now)
{
    if (S.shake_obj < 0 || !S.piece[S.shake_obj]) return;
    uint32_t age = now - S.shake_t0;
    int cell = -1;
    for (int c = 0; c < S.board.n * S.board.n; c++) if (S.obj_at[c] == S.shake_obj) cell = c;
    if (cell < 0) {
        S.shake_obj = -1;
        return;
    }
    if (age >= 220) {
        place_piece(cell);
        S.shake_obj = -1;
        return;
    }
    float t = (float)age / 220.0f;
    int dx = (int)(sinf(t * 6.2831853f * 3.0f) * 5.0f * (1.0f - t));
    lv_obj_set_pos(S.piece[S.shake_obj], cell_x(cell) + dx, cell_y(cell));
}

/* The drag's scrape: louder as the finger pushes faster. */
static void drag_sound(void)
{
    if (!S.pressed || S.line_dir < 0) return;
    int d = S.drag_off - S.scrape_off;
    if (d < 0) d = -d;
    S.scrape_off = S.drag_off;
    cc_snd_scrape((float)d / (S.s * 0.06f + 1.0f));
}

#ifdef AOS_SIM_BUILTIN
/* Development switches, simulator only (getenv is NULL on the board). With
 * any of them on no progress is saved: the simulator's prefs are shared. */
static void sim_switches(void)
{
    static bool done;
    if (done) return;
    done = true;
    const char *lv = env("CAUCE_LEVEL");
    const char *pr = env("CAUCE_PROGRESS");
    if (pr) {
        int n = atoi(pr);
        for (int i = 0; i < n && i < MAX_LEVELS; i++) {
            int min = cc_level_get(i)->min;
            S.best[i] = (uint8_t)(i % 5 == 3 ? min + min / 2 : (i % 4 == 2 ? min + 2 : min));
        }
        refresh_menu();
    }
    if (!lv) return;
    int idx = atoi(lv) - 1;
    start_level(idx);
    const char *play = env("CAUCE_PLAY");
    const char *win = env("CAUCE_WIN");
    const cc_level_t *l = cc_level_get(S.level);
    int k = play ? atoi(play) : (win ? (int)strlen(l->sol) : 0);
    if (env("CAUCE_EXTRA")) {
        /* A detour first: a move and its way back. */
        int n = atoi(env("CAUCE_EXTRA"));
        for (int i = 0; i < n; i++) {
            for (int d = 0; d < 4; d++) {
                int cell = cc_neighbour(&S.board, S.board.hole, d);
                if (cell >= 0 && S.board.mat[cell] == CC_WOOD) {
                    move_piece(cell, true, 1);
                    break;
                }
            }
        }
    }
    for (int i = 0; i < k && l->sol[i]; i++) {
        int d;
        switch (l->sol[i]) {
        case 'U': d = CC_N; break;
        case 'R': d = CC_E; break;
        case 'D': d = CC_S; break;
        default:  d = CC_W; break;
        }
        int cell = cc_neighbour(&S.board, S.board.hole, d ^ 2);
        if (cell >= 0) move_piece(cell, true, 1);
    }
    finish_slides();
    update_hud();
    if (win) check_solved();
    const char *drag = env("CAUCE_DRAG");
    if (drag && S.state == ST_PLAY) {
        for (int d = 0; d < 4; d++) {
            int cell = cc_neighbour(&S.board, S.board.hole, d);
            if (cell >= 0 && S.board.mat[cell] == CC_WOOD) {
                S.line_n = 1;
                S.line_cells[0] = cell;
                S.line_dir = d ^ 2;
                line_place(S.s * atoi(drag) / 100);
                break;
            }
        }
    }
}
#endif

static void frame_body(uint32_t now)
{
    if (aos_ui_overlay() & ~AOS_UI_OVER_TOAST) {
        cc_snd_scrape(0);
        cc_snd_roll(0);
        return;
    }
#ifdef AOS_SIM_BUILTIN
    sim_switches();
#endif
    aos_pad_update(&S.pad, now);
    if (S.pending_button) {
        S.pending_button = false;
        if (S.state == ST_PLAY) undo();
    }

    switch (S.state) {
    case ST_MENU:
        menu_pad();
        break;
    case ST_PLAY:
        play_pad();
        break;
    case ST_ROLL:
        break;
    case ST_WIN:
        if (aos_pad_pressed(&S.pad, AOS_PAD_START) && S.level + 1 < cc_level_count()) {
            start_level(S.level + 1);
            return;
        }
        if (aos_pad_pressed(&S.pad, AOS_PAD_B)) {
            show_menu();
            return;
        }
        aos_pad_menu_step(&S.pm, &S.pad);
        break;
    }
    if (S.state == ST_MENU) return;

    slides_step(now);
    shake_step(now);
    drag_sound();
    if (S.state == ST_ROLL) {
#ifdef AOS_SIM_BUILTIN
        const char *fr = env("CAUCE_ROLL");
        if (fr && S.roll_phase == 1 && S.roll_d >= S.roll_len * (float)atoi(fr) / 100.0f) {
            return;
        }
#endif
        roll_step(now);
    }
    if (S.state == ST_WIN) win_step(now);
    sparks_step(now);
    if (S.state == ST_WIN) win_measure(now);
}

static void frame_cb(lv_timer_t *t)
{
    (void)t;
    if (S.closing || !S.built) return;
    const uint32_t now = now_ms();
    const uint64_t t0 = aos_hal_uptime_us();
    frame_body(now);
    uint32_t us = (uint32_t)(aos_hal_uptime_us() - t0);
    S.perf_frames++;
    S.perf_us += us;
    if (us > S.perf_max_us) S.perf_max_us = us;
    if ((int32_t)(now - S.perf_t0) >= 5000) {
        if (S.state == ST_ROLL || S.nslides || S.pressed) {
            aos_hal_log("cauce", "%u frames in 5 s, game work %u us avg, %u us max",
                        (unsigned)S.perf_frames, (unsigned)(S.perf_us / (S.perf_frames ? S.perf_frames : 1)),
                        (unsigned)S.perf_max_us);
        }
        S.perf_t0 = now;
        S.perf_frames = S.perf_us = S.perf_max_us = 0;
    }
}

/* --------------------------------------------------------------------------
 * The app
 * -------------------------------------------------------------------------- */

static void free_art(void)
{
    free(S.box_buf);
    for (int i = 0; i < CC_MAX_CELLS; i++) free(S.piece_buf[i]);
    free(S.ball_buf);
    for (int k = 0; k < 3; k++) for (int l = 0; l < 2; l++) free(S.star_buf[k][l]);
    for (int n = 0; n < 4; n++) free(S.strip_buf[n]);
    for (int i = 0; i < MAX_LEVELS; i++) free(S.thumb_buf[i]);
    free(S.lut);
}

static void *create(aos_app_t *self, lv_obj_t *root)
{
    (void)self;
    memset(&S, 0, sizeof(S));
    S.root = root;
    S.shake_obj = -1;
    S.painted_level = -1;
    S.menu_cursor = 0;
    S.ball_m[0] = S.ball_m[4] = S.ball_m[8] = 1.0f;
    for (int i = 0; i < MAX_LEVELS; i++) S.thumb_dim[i] = -1;
#ifdef AOS_SIM_BUILTIN
    S.no_save = env("CAUCE_LEVEL") || env("CAUCE_ALL") || env("CAUCE_PROGRESS");
#endif
    S.lut = ps_alloc(CC_ART_LUT_BYTES);
    if (!S.lut) return NULL;
    cc_art_init(S.lut);
    prefs_load();
    if (!make_stars()) {
        free_art();
        return NULL;
    }
    cc_snd_enable(S.sound);
    cc_snd_open();
    S.state = ST_MENU;
    cc_parse(cc_level_get(S.level)->map, &S.board);
    build_ui();
    restore_view();
    aos_pad_reset(&S.pad, now_ms());
    S.perf_t0 = now_ms();
    S.timer = lv_timer_create(frame_cb, FRAME_MS, NULL);
    return &S;
}

static bool resize(aos_app_t *self, void *inst, lv_obj_t *root)
{
    (void)self;
    (void)inst;
    S.root = root;
    finish_slides();
    S.pressed = false;
    S.shake_obj = -1;
    build_ui();
    restore_view();
    return true;
}

static void destroy(aos_app_t *self, void *inst)
{
    (void)inst;
    S.closing = true;
    if (S.timer) {
        lv_timer_delete(S.timer);
        S.timer = NULL;
    }
    cc_snd_close();
    if (self && self->root) lv_obj_clean(self->root);
    free_art();
    memset(&S, 0, sizeof(S));
}

static void show(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    cc_snd_open();
}

static void hide(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    cc_snd_close();
}

static bool back(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    if (S.state == ST_MENU) return false;
    if (S.state == ST_ROLL) return true;
    show_menu();
    return true;
}

static bool button_cb(aos_app_t *self, void *inst, int action)
{
    (void)self;
    (void)inst;
    if (action == AOS_BUTTON_CLICK && S.state == ST_PLAY) {
        S.pending_button = true;    /* BOOT undoes, in the next frame */
        return true;
    }
    return false;
}

/* The icon: a walnut square with a maple piece carrying a bend of channel
 * and the steel ball in it. */
static const uint8_t CC_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, 0, 0, 56, 56, 10, AIC_C_LIT(0x6E4528), 255),
    AIC_RECT(AIC_CENTER, 0, 0, 46, 46, 6, AIC_C_LIT(0x1C3A2C), 255),
    AIC_RECT(AIC_CENTER, -1, -1, 40, 40, 6, AIC_C_LIT(0xE4B87E), 255),
    AIC_RECT(AIC_CENTER, 9, 9, 38, 38, AIC_CIRCLE, AIC_C_LIT(0x8A5A30), 255),
    AIC_RECT(AIC_CENTER, 9, 9, 18, 18, AIC_CIRCLE, AIC_C_LIT(0xE4B87E), 255),
    AIC_RECT(AIC_CENTER, 19, 19, 20, 20, 0, AIC_C_LIT(0x1C3A2C), 255),
    AIC_RECT(AIC_CENTER, -1, 9, 11, 11, AIC_CIRCLE, AIC_C_LIT(0xC9D0DA), 255),
    AIC_RECT(AIC_CENTER, -3, 7, 4, 4, AIC_CIRCLE, AIC_C_LIT(0xFFFFFF), 255),
    AIC_END
};

static bool cauce_init(aos_app_t *app)
{
    app->desc.id       = "demo.cauce";
    app->desc.name     = "Cauce";
    app->desc.icon     = LV_SYMBOL_SHUFFLE;
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0xC98B4E;
    app->desc.color_b  = 0x5A3418;
    app->desc.flags    = AOS_APP_FLAG_FULLSCREEN | AOS_APP_FLAG_KEEP_AWAKE;
    app->desc.order    = 160;
    aos_icon_set_ops(app, CC_ICON, sizeof CC_ICON);

    app->create  = create;
    app->destroy = destroy;
    app->resize  = resize;
    app->show    = show;
    app->hide    = hide;
    app->back    = back;
    app->button  = button_cb;
    return true;
}

AOS_APP_ENTRY(cauce_init);
