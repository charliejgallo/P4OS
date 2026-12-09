/*
 * P4OS - ZX Spectrum: its keyboard on the screen.
 *
 * The forty keys in the 48K's four rows, each with its letter in white
 * and, in red, what it types with SYMBOL SHIFT, as the rubber keys had
 * them printed:
 *
 *   1 2 3 4 5 6 7 8 9 0
 *   Q W E R T Y U I O P
 *   A S D F G H J K L ENTER
 *   CAPS Z X C V B N M SYMB SPACE
 *
 * The keys are LVGL objects (a box and two labels); the game screen
 * (zx_game.c) decides with zx_osk_hit() which one each finger is on and
 * lights them with zx_osk_light(), so several fingers press several keys
 * as on the real one. The two shifts can also be latched with a tap.
 */
#include "zx.h"

#include "aos_theme.h"
#include "aos_i18n.h"

#include <stdlib.h>
#include <string.h>

typedef struct { int x, y, w, h; } box_t;

struct zx_osk {
    box_t     r[ZX_OSK_KEYS];
    lv_obj_t *o[ZX_OSK_KEYS];
    uint64_t  lit;
    bool      caps, sym;
    bool      built;
};

static const uint8_t CODE[ZX_OSK_KEYS] = {
    ZXK_1, ZXK_2, ZXK_3, ZXK_4, ZXK_5, ZXK_6, ZXK_7, ZXK_8, ZXK_9, ZXK_0,
    ZXK_Q, ZXK_W, ZXK_E, ZXK_R, ZXK_T, ZXK_Y, ZXK_U, ZXK_I, ZXK_O, ZXK_P,
    ZXK_A, ZXK_S, ZXK_D, ZXK_F, ZXK_G, ZXK_H, ZXK_J, ZXK_K, ZXK_L, ZXK_ENTER,
    ZXK_CAPS, ZXK_Z, ZXK_X, ZXK_C, ZXK_V, ZXK_B, ZXK_N, ZXK_M, ZXK_SYM, ZXK_SPACE,
};

static const char *const MAIN[ZX_OSK_KEYS] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0",
    "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P",
    "A", "S", "D", "F", "G", "H", "J", "K", "L", "ENTER",
    "CAPS", "Z", "X", "C", "V", "B", "N", "M", "SYMB", "SPACE",
};

/* what SYMBOL SHIFT gives (the ones with words, as the keys print them) */
static const char *const SYM[ZX_OSK_KEYS] = {
    "!", "@", "#", "$", "%", "&", "'", "(", ")", "_",
    "<=", "<>", ">=", "<", ">", "AND", "OR", "AT", ";", "\"",
    "STOP", "NOT", "STEP", "TO", "THEN", "^", "-", "+", "=", "",
    "", ":", "\xC2\xA3", "?", "/", "*", ",", ".", "", "BREAK",
};

/* what CAPS SHIFT does on some of the digits (the cursor keys among them) */
static const char *const CAPSFN[10] = {
    "EDIT", "", "", "", "\xE2\x86\x90", "\xE2\x86\x93", "\xE2\x86\x91", "\xE2\x86\x92", "GRAPH", "DEL",
};

#define KEY_BG      0x3A3A40
#define KEY_BG_SH   0x24242A
#define KEY_LIT     0x2FB8E8
#define KEY_LATCH   0xC8A030
#define KEY_TEXT    0xF4F4F4
#define KEY_RED     0xF0484C

zx_osk_t *zx_osk_new(void)
{
    zx_osk_t *k = zx_psram(sizeof *k);
    if (k) memset(k, 0, sizeof *k);
    return k;
}

void zx_osk_free(zx_osk_t *k)
{
    free(k);
}

void zx_osk_forget(zx_osk_t *k)
{
    k->built = false;
    memset(k->o, 0, sizeof k->o);
}

uint8_t zx_osk_code(int i)
{
    return i >= 0 && i < ZX_OSK_KEYS ? CODE[i] : ZXK_NONE;
}

const char *zx_key_name(uint8_t code)
{
    if (code == ZXK_NONE) return "";
    for (int i = 0; i < ZX_OSK_KEYS; i++) {
        if (CODE[i] != code) continue;
        if (code == ZXK_CAPS) return "CAPS SHIFT";
        if (code == ZXK_SYM) return "SYMBOL SHIFT";
        return MAIN[i];
    }
    return "";
}

static bool shift_key(int i)
{
    return CODE[i] == ZXK_CAPS || CODE[i] == ZXK_SYM || CODE[i] == ZXK_ENTER || CODE[i] == ZXK_SPACE;
}

static uint32_t key_color(const zx_osk_t *k, int i)
{
    if (k->lit & (1ull << i)) return KEY_LIT;
    if ((CODE[i] == ZXK_CAPS && k->caps) || (CODE[i] == ZXK_SYM && k->sym)) return KEY_LATCH;
    return shift_key(i) ? KEY_BG_SH : KEY_BG;
}

void zx_osk_build(zx_osk_t *k, lv_obj_t *parent, int x, int y, int w, int h)
{
    k->built = true;
    k->lit = 0;
    int gap = w > 900 ? 10 : 7;
    int kw = (w - gap * 11) / 10, kh = (h - gap * 5) / 4;
    bool big = kh >= 100 && kw >= 90;
    const lv_font_t *fmain = big ? aos_font_title : aos_font_body;
    const lv_font_t *fword = big ? aos_font_small : kw >= 80 ? aos_font_caption : aos_font_tiny;
    const lv_font_t *fsym = kh >= 80 && kw >= 80 ? aos_font_caption : aos_font_tiny;

    /* the body: black, with the rainbow in its corner */
    lv_obj_t *body = lv_obj_create(parent);
    lv_obj_remove_style_all(body);
    lv_obj_remove_flag(body, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(body, x, y);
    lv_obj_set_size(body, w, h);
    lv_obj_set_style_bg_color(body, lv_color_hex(0x0B0B0D), 0);
    lv_obj_set_style_bg_opa(body, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(body, 18, 0);

    for (int i = 0; i < ZX_OSK_KEYS; i++) {
        int row = i / 10, col = i % 10;
        box_t b = { gap + col * (kw + gap), gap + row * (kh + gap), kw, kh };
        k->r[i] = (box_t){ x + b.x, y + b.y, b.w, b.h };
        lv_obj_t *o = lv_obj_create(body);
        lv_obj_remove_style_all(o);
        lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_pos(o, b.x, b.y);
        lv_obj_set_size(o, b.w, b.h);
        lv_obj_set_style_radius(o, 10, 0);
        lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(o, lv_color_hex(key_color(k, i)), 0);
        lv_obj_set_style_border_width(o, 1, 0);
        lv_obj_set_style_border_color(o, lv_color_hex(0x55555E), 0);
        lv_obj_set_style_border_side(o, LV_BORDER_SIDE_TOP, 0);
        k->o[i] = o;

        bool word = strlen(MAIN[i]) > 2;
        lv_obj_t *l = lv_label_create(o);
        lv_label_set_text(l, MAIN[i]);
        lv_obj_set_style_text_font(l, word ? fword : fmain, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(KEY_TEXT), 0);
        lv_obj_align(l, word ? LV_ALIGN_CENTER : LV_ALIGN_BOTTOM_LEFT, word ? 0 : 8, word ? 0 : -2);

        if (SYM[i][0]) {
            lv_obj_t *s = lv_label_create(o);
            lv_label_set_text(s, SYM[i]);
            lv_obj_set_style_text_font(s, word ? aos_font_tiny : fsym, 0);
            lv_obj_set_style_text_color(s, lv_color_hex(KEY_RED), 0);
            if (word) lv_obj_align(s, LV_ALIGN_TOP_RIGHT, -6, 2);
            else lv_obj_align(s, LV_ALIGN_TOP_RIGHT, -6, 3);
        }
        if (row == 0 && kh >= 64 && CAPSFN[col][0]) {
            lv_obj_t *c = lv_label_create(o);
            lv_label_set_text(c, CAPSFN[col]);
            lv_obj_set_style_text_font(c, aos_font_tiny, 0);
            lv_obj_set_style_text_color(c, lv_color_hex(0xB8B8C0), 0);
            lv_obj_align(c, LV_ALIGN_TOP_LEFT, 6, 3);
        }
    }

    /* the stripes of the 128K's and +2's case, top right of the body */
    static const uint32_t RAINBOW[4] = { 0xE03030, 0xF0D020, 0x30B040, 0x30A8E0 };
    for (int i = 0; i < 4; i++) {
        lv_obj_t *s = lv_obj_create(body);
        lv_obj_remove_style_all(s);
        lv_obj_remove_flag(s, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(s, 10, gap > 3 ? gap - 2 : 2);
        lv_obj_set_pos(s, w - 70 + i * 12, 1);
        lv_obj_set_style_bg_color(s, lv_color_hex(RAINBOW[i]), 0);
        lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
    }
}

int zx_osk_hit(const zx_osk_t *k, int x, int y)
{
    if (!k->built) return -1;
    int best = -1, bd = 0;
    for (int i = 0; i < ZX_OSK_KEYS; i++) {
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

bool zx_osk_light(zx_osk_t *k, uint64_t held, bool caps, bool sym, int *x, int *y, int *w, int *h)
{
    if (!k->built) return false;
    uint64_t was = k->lit;
    bool was_caps = k->caps, was_sym = k->sym;
    k->lit = held;
    k->caps = caps;
    k->sym = sym;
    int x0 = 1 << 30, y0 = 1 << 30, x1 = -1, y1 = -1;
    for (int i = 0; i < ZX_OSK_KEYS; i++) {
        bool ch = ((was ^ held) >> i) & 1;
        if (CODE[i] == ZXK_CAPS && was_caps != caps) ch = true;
        if (CODE[i] == ZXK_SYM && was_sym != sym) ch = true;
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
