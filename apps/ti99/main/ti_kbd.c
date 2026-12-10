/*
 * P4OS - TI-99/4A: its keyboard on the screen.
 *
 * The 4A's 48 keys, in four rows of eleven and the bottom one:
 *
 *   1 2 3 4 5 6 7 8 9 0 =
 *   Q W E R T Y U I O P /
 *   A S D F G H J K L ; ENTER
 *   SHIFT Z X C V B N M , . SHIFT
 *   ALPHA LOCK   CTRL   SPACE   FCTN
 *
 * (the real one has CTRL beside the A and nothing beside the space; here
 * it goes below, so the rows line up). Each key carries its letter, in
 * white what it types with SHIFT over the digits and the symbols, and in
 * amber what it does with FCTN, as the strip over the 4A's keys said:
 * DEL, INS, ERASE, CLEAR... and the arrows on E, S, D and X.
 *
 * The keys are LVGL objects; the game screen (ti_game.c) decides with
 * ti_osk_hit() which one each finger is on and lights them with
 * ti_osk_light(), so several fingers press several keys as on the real
 * one. SHIFT, CTRL and FCTN tapped alone hold for the next key; ALPHA
 * LOCK stays down until tapped again, as the real one locks.
 */
#include "ti.h"

#include "aos_theme.h"
#include "aos_i18n.h"

#include <stdlib.h>
#include <string.h>

typedef struct { int x, y, w, h; } box_t;

struct ti_osk {
    box_t     r[TI_OSK_KEYS];
    lv_obj_t *o[TI_OSK_KEYS];
    uint64_t  lit;
    uint8_t   latched;
    bool      alpha;
    bool      built;
};

static const uint8_t CODE[TI_OSK_KEYS] = {
    TIK_1, TIK_2, TIK_3, TIK_4, TIK_5, TIK_6, TIK_7, TIK_8, TIK_9, TIK_0, TIK_EQUALS,
    TIK_Q, TIK_W, TIK_E, TIK_R, TIK_T, TIK_Y, TIK_U, TIK_I, TIK_O, TIK_P, TIK_SLASH,
    TIK_A, TIK_S, TIK_D, TIK_F, TIK_G, TIK_H, TIK_J, TIK_K, TIK_L, TIK_SEMI, TIK_ENTER,
    TIK_SHIFT, TIK_Z, TIK_X, TIK_C, TIK_V, TIK_B, TIK_N, TIK_M, TIK_COMMA, TIK_PERIOD, TIK_SHIFT,
    TIK_ALPHA, TIK_CTRL, TIK_SPACE, TIK_FCTN,
};

static const char *const MAIN[TI_OSK_KEYS] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "=",
    "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "/",
    "A", "S", "D", "F", "G", "H", "J", "K", "L", ";", "ENTER",
    "SHIFT", "Z", "X", "C", "V", "B", "N", "M", ",", ".", "SHIFT",
    "ALPHA LOCK", "CTRL", "", "FCTN",
};

/* what SHIFT types (the letters are just capitals) */
static const char *const SHIFTED[TI_OSK_KEYS] = {
    "!", "@", "#", "$", "%", "^", "&", "*", "(", ")", "+",
    "", "", "", "", "", "", "", "", "", "", "-",
    "", "", "", "", "", "", "", "", "", ":", "",
    "", "", "", "", "", "", "", "", "<", ">", "",
    "", "", "", "",
};

#define UP    "\xE2\x86\x91"
#define DOWN  "\xE2\x86\x93"
#define LEFT  "\xE2\x86\x90"
#define RIGHT "\xE2\x86\x92"

/* what FCTN does, as the strip over the keys said */
static const char *const FCTN[TI_OSK_KEYS] = {
    "DEL", "INS", "ERASE", "CLEAR", "BEGIN", "PROC'D", "AID", "REDO", "BACK", "", "QUIT",
    "", "~", UP, "[", "]", "", "_", "?", "'", "\"", "",
    "|", LEFT, RIGHT, "{", "}", "", "", "", "", "", "",
    "", "\\", DOWN, "`", "", "", "", "", "", "", "",
    "", "", "", "",
};

/* the width of each key, in tenths of a key */
static const uint8_t WIDTH[TI_OSK_KEYS] = {
    10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
    10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
    10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
    10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
    25, 20, 40, 25,
};
static const uint8_t ROW_START[6] = { 0, 11, 22, 33, 44, 48 };

#define KEY_BG      0x3C3C42
#define KEY_BG_MOD  0x26262C
#define KEY_LIT     0xE0B040
#define KEY_LATCH   0x2F9AD0
#define KEY_TEXT    0xF4F4F4
#define KEY_SHIFTED 0xB8B8C2
#define KEY_FCTN    0xE8A848

ti_osk_t *ti_osk_new(void)
{
    ti_osk_t *k = ti_psram(sizeof *k);
    if (k) memset(k, 0, sizeof *k);
    return k;
}

void ti_osk_free(ti_osk_t *k)
{
    free(k);
}

void ti_osk_forget(ti_osk_t *k)
{
    k->built = false;
    memset(k->o, 0, sizeof k->o);
}

uint8_t ti_osk_code(int i)
{
    return i >= 0 && i < TI_OSK_KEYS ? CODE[i] : TIK_NONE;
}

const char *ti_key_name(uint8_t code)
{
    if (code == TIK_NONE) return "";
    if (code == TIK_SPACE) return "SPACE";
    if (code == TIK_ALPHA) return "ALPHA";
    for (int i = 0; i < TI_OSK_KEYS; i++)
        if (CODE[i] == code) return MAIN[i];
    return "";
}

static int mod_bit(uint8_t code)
{
    return code == TIK_SHIFT ? 1 : code == TIK_CTRL ? 2 : code == TIK_FCTN ? 4 : 0;
}

static bool dark_key(int i)
{
    return mod_bit(CODE[i]) || CODE[i] == TIK_ENTER || CODE[i] == TIK_ALPHA;
}

static uint32_t key_color(const ti_osk_t *k, int i)
{
    if (k->lit & (1ull << i)) return KEY_LIT;
    if ((k->latched & mod_bit(CODE[i])) || (CODE[i] == TIK_ALPHA && k->alpha)) return KEY_LATCH;
    return dark_key(i) ? KEY_BG_MOD : KEY_BG;
}

void ti_osk_build(ti_osk_t *k, lv_obj_t *parent, int x, int y, int w, int h)
{
    k->built = true;
    k->lit = 0;
    int gap = w > 900 ? 9 : 6;
    int unit = (w - gap * 12) / 11;                         /* a key's width */
    int kh = (h - gap * 6) / 5;
    bool big = kh >= 92 && unit >= 80;
    const lv_font_t *fmain = big ? aos_font_title : aos_font_body;
    const lv_font_t *fword = unit >= 80 ? aos_font_caption : aos_font_tiny;
    const lv_font_t *fsmall = kh >= 76 && unit >= 70 ? aos_font_caption : aos_font_tiny;
    int x0 = (w - (unit * 11 + gap * 10)) / 2;

    /* the body: the 4A's black keyboard well, with its silver edge above */
    lv_obj_t *body = lv_obj_create(parent);
    lv_obj_remove_style_all(body);
    lv_obj_remove_flag(body, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(body, x, y);
    lv_obj_set_size(body, w, h);
    lv_obj_set_style_bg_color(body, lv_color_hex(0x0C0C0E), 0);
    lv_obj_set_style_bg_opa(body, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(body, 18, 0);
    lv_obj_set_style_border_width(body, 3, 0);
    lv_obj_set_style_border_side(body, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_color(body, lv_color_hex(0xA8A8B0), 0);

    for (int row = 0; row < 5; row++) {
        int kx = x0;
        for (int i = ROW_START[row]; i < ROW_START[row + 1]; i++) {
            int kw = unit * WIDTH[i] / 10 + gap * (WIDTH[i] - 10) / 10;
            if (i == TI_OSK_KEYS - 1) kw = x0 + unit * 11 + gap * 10 - kx;  /* the last one fills the row */
            box_t b = { kx, gap + row * (kh + gap), kw, kh };
            kx += kw + gap;
            k->r[i] = (box_t){ x + b.x, y + b.y, b.w, b.h };
            lv_obj_t *o = lv_obj_create(body);
            lv_obj_remove_style_all(o);
            lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_pos(o, b.x, b.y);
            lv_obj_set_size(o, b.w, b.h);
            lv_obj_set_style_radius(o, 9, 0);
            lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_color(o, lv_color_hex(key_color(k, i)), 0);
            lv_obj_set_style_border_width(o, 1, 0);
            lv_obj_set_style_border_color(o, lv_color_hex(0x5A5A64), 0);
            lv_obj_set_style_border_side(o, LV_BORDER_SIDE_TOP, 0);
            k->o[i] = o;

            bool word = strlen(MAIN[i]) > 2;
            if (MAIN[i][0]) {
                lv_obj_t *l = lv_label_create(o);
                lv_label_set_text(l, MAIN[i]);
                lv_obj_set_style_text_font(l, word ? fword : fmain, 0);
                lv_obj_set_style_text_color(l, lv_color_hex(KEY_TEXT), 0);
                if (word) lv_obj_align(l, LV_ALIGN_CENTER, 0, kh >= 70 && FCTN[i][0] ? 8 : 0);
                else lv_obj_align(l, LV_ALIGN_BOTTOM_LEFT, 7, -2);
            }
            /* a word of FCTN's (DEL, ERASE...) across the top, its symbol
             * then down at the right; a single sign of FCTN's top left */
            bool fn_word = strlen(FCTN[i]) > 3 && (unsigned char)FCTN[i][0] < 0xE2;
            if (SHIFTED[i][0]) {
                lv_obj_t *sh = lv_label_create(o);
                lv_label_set_text(sh, SHIFTED[i]);
                lv_obj_set_style_text_font(sh, fsmall, 0);
                lv_obj_set_style_text_color(sh, lv_color_hex(KEY_SHIFTED), 0);
                if (fn_word) lv_obj_align(sh, LV_ALIGN_BOTTOM_RIGHT, -6, -4);
                else lv_obj_align(sh, LV_ALIGN_TOP_RIGHT, -6, 3);
            }
            if (FCTN[i][0] && (kh >= 64 || !fn_word)) {
                lv_obj_t *f = lv_label_create(o);
                lv_label_set_text(f, FCTN[i]);
                lv_obj_set_style_text_font(f, fn_word ? aos_font_tiny : fsmall, 0);
                lv_obj_set_style_text_color(f, lv_color_hex(KEY_FCTN), 0);
                if (fn_word) lv_obj_align(f, LV_ALIGN_TOP_MID, 0, 3);
                else lv_obj_align(f, LV_ALIGN_TOP_LEFT, 6, 3);
            }
        }
    }
}

int ti_osk_hit(const ti_osk_t *k, int x, int y)
{
    if (!k->built) return -1;
    int best = -1, bd = 0;
    for (int i = 0; i < TI_OSK_KEYS; i++) {
        const box_t *b = &k->r[i];
        /* inside a key, or the nearest one within a few pixels of a gap */
        int dx = x < b->x ? b->x - x : x >= b->x + b->w ? x - (b->x + b->w - 1) : 0;
        int dy = y < b->y ? b->y - y : y >= b->y + b->h ? y - (b->y + b->h - 1) : 0;
        int d = dx * dx + dy * dy;
        if (d == 0) return i;
        if (d < 12 * 12 && (best < 0 || d < bd)) {
            best = i;
            bd = d;
        }
    }
    return best;
}

bool ti_osk_light(ti_osk_t *k, uint64_t held, uint8_t latched, bool alpha, int *x, int *y, int *w, int *h)
{
    if (!k->built) return false;
    uint64_t was = k->lit;
    uint8_t was_latched = k->latched;
    bool was_alpha = k->alpha;
    k->lit = held;
    k->latched = latched;
    k->alpha = alpha;
    int x0 = 1 << 30, y0 = 1 << 30, x1 = -1, y1 = -1;
    for (int i = 0; i < TI_OSK_KEYS; i++) {
        bool ch = ((was ^ held) >> i) & 1;
        int mb = mod_bit(CODE[i]);
        if (mb && ((was_latched ^ latched) & mb)) ch = true;
        if (CODE[i] == TIK_ALPHA && was_alpha != alpha) ch = true;
        if (!ch || !k->o[i]) continue;
        lv_obj_set_style_bg_color(k->o[i], lv_color_hex(key_color(k, i)), 0);
        const box_t *b = &k->r[i];
        if (b->x < x0) x0 = b->x;
        if (b->y < y0) y0 = b->y;
        if (b->x + b->w > x1) x1 = b->x + b->w;
        if (b->y + b->h > y1) y1 = b->y + b->h;
    }
    if (x1 < 0) return false;
    *x = x0;
    *y = y0;
    *w = x1 - x0;
    *h = y1 - y0;
    return true;
}
