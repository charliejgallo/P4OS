/*
 * P4OS - Commodore 64: the keyboard on the screen, and a real one.
 *
 * The C64's own layout, row for row (the arrow and the pound on the top
 * row, RESTORE beside the arrow, RUN/STOP and SHIFT LOCK by the A, the
 * cursor keys on the right of the bottom row, the four function keys in a
 * column of their own), in the brown of the first machines. Each key is an
 * LVGL box; the fingers come raw (cx_game.c passes them on), so SHIFT held
 * with one finger and a key with another works, as on the real thing.
 *
 * SHIFT, C= and CTRL also stay down for the next key when tapped alone
 * (lit while they wait), which is how one types with one finger; SHIFT
 * LOCK locks until it is tapped again. A tap shorter than three frames is
 * held for three, so the KERNAL's scan (and a game's) cannot miss it.
 *
 * A USB keyboard: letters, digits and the keys with a place of their own
 * on both (RETURN, DEL, the cursors, the F keys, Esc for RUN/STOP,
 * PageUp for RESTORE, Tab for CTRL, Ctrl and Alt for C=) are mapped by
 * where they are, so games read them; symbols are typed by what they
 * are (cx_game.c gets them from the system as characters, whatever the
 * keyboard's layout, and taps the C64's key for each).
 */
#include "cx.h"

#include "aos_hal.h"
#include "aos_theme.h"
#include "aos_sys_glyphs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define KEYS_MAX     96
#define MIN_HOLD_MS  60
#define K_SHLOCK     0xFE               /* SHIFT LOCK: the left SHIFT, locked */

#define C_BODY       0x4E4136
#define C_KEY        0x2E2620
#define C_KEY_ON     0x8C7A68
#define C_FKEY       0xB7AA92
#define C_LABEL      0xF4EEE4
#define C_SUB        0xC2B5A2
#define C_LATCH      0x7C70DA

typedef struct {
    uint8_t     code;                   /* C64K_*, K_SHLOCK                    */
    uint8_t     w;                      /* width in quarter units              */
    const char *top;                    /* the shifted symbol, or NULL         */
    const char *label;
} kdef_t;

/* the rows: 16 units, then the F key column; widths in quarter units */
static const kdef_t ROW1[] = {
    { C64K_LEFTARROW, 4, NULL, "\xE2\x86\x90" }, { C64K_1, 4, "!", "1" }, { C64K_2, 4, "\"", "2" },
    { C64K_3, 4, "#", "3" }, { C64K_4, 4, "$", "4" }, { C64K_5, 4, "%", "5" }, { C64K_6, 4, "&", "6" },
    { C64K_7, 4, "'", "7" }, { C64K_8, 4, "(", "8" }, { C64K_9, 4, ")", "9" }, { C64K_0, 4, NULL, "0" },
    { C64K_PLUS, 4, NULL, "+" }, { C64K_MINUS, 4, NULL, "-" }, { C64K_POUND, 4, NULL, "\xC2\xA3" },
    { C64K_HOME, 4, "CLR", "HOME" }, { C64K_DEL, 4, "INST", "DEL" },
};
static const kdef_t ROW2[] = {
    { C64K_CTRL, 6, NULL, "CTRL" }, { C64K_Q, 4, NULL, "Q" }, { C64K_W, 4, NULL, "W" }, { C64K_E, 4, NULL, "E" },
    { C64K_R, 4, NULL, "R" }, { C64K_T, 4, NULL, "T" }, { C64K_Y, 4, NULL, "Y" }, { C64K_U, 4, NULL, "U" },
    { C64K_I, 4, NULL, "I" }, { C64K_O, 4, NULL, "O" }, { C64K_P, 4, NULL, "P" }, { C64K_AT, 4, NULL, "@" },
    { C64K_ASTERISK, 4, NULL, "*" }, { C64K_UPARROW, 4, "\xCF\x80", "\xE2\x86\x91" },
    { C64K_RESTORE, 6, NULL, "RESTORE" },
};
static const kdef_t ROW3[] = {
    { C64K_RUNSTOP, 4, "RUN", "STOP" }, { K_SHLOCK, 4, "SHIFT", "LOCK" }, { C64K_A, 4, NULL, "A" },
    { C64K_S, 4, NULL, "S" }, { C64K_D, 4, NULL, "D" }, { C64K_F, 4, NULL, "F" }, { C64K_G, 4, NULL, "G" },
    { C64K_H, 4, NULL, "H" }, { C64K_J, 4, NULL, "J" }, { C64K_K, 4, NULL, "K" }, { C64K_L, 4, NULL, "L" },
    { C64K_COLON, 4, "[", ":" }, { C64K_SEMICOLON, 4, "]", ";" }, { C64K_EQUAL, 4, NULL, "=" },
    { C64K_RETURN, 8, NULL, "RETURN" },
};
static const kdef_t ROW4[] = {
    { C64K_CBM, 4, NULL, "C=" }, { C64K_LSHIFT, 6, NULL, "SHIFT" }, { C64K_Z, 4, NULL, "Z" },
    { C64K_X, 4, NULL, "X" }, { C64K_C, 4, NULL, "C" }, { C64K_V, 4, NULL, "V" }, { C64K_B, 4, NULL, "B" },
    { C64K_N, 4, NULL, "N" }, { C64K_M, 4, NULL, "M" }, { C64K_COMMA, 4, "<", "," }, { C64K_PERIOD, 4, ">", "." },
    { C64K_SLASH, 4, "?", "/" }, { C64K_RSHIFT, 6, NULL, "SHIFT" }, { C64K_CRSR_DN, 4, "\xE2\x86\x91", "\xE2\x86\x93" },
    { C64K_CRSR_RT, 4, "\xE2\x86\x90", "\xE2\x86\x92" },
};
/* the C128's own, in a row above (its real place is a row above too) */
static const kdef_t ROW128[] = {
    { C128K_ESC, 6, NULL, "ESC" }, { C128K_TAB, 6, NULL, "TAB" }, { C128K_ALT, 6, NULL, "ALT" },
    { C128K_CAPSLOCK, 8, "CAPS", "LOCK" }, { C128K_HELP, 6, NULL, "HELP" }, { C128K_LF, 6, "LINE", "FEED" },
    { C128K_NOSCROLL, 8, "NO", "SCROLL" }, { 0xFD, 2, NULL, "" },
    { C128K_UP, 6, NULL, "\xE2\x86\x91" }, { C128K_DOWN, 6, NULL, "\xE2\x86\x93" },
    { C128K_LEFT, 6, NULL, "\xE2\x86\x90" }, { C128K_RIGHT, 6, NULL, "\xE2\x86\x92" },
};
static const kdef_t FKEYS[4] = {
    { C64K_F1, 6, "F2", "F1" }, { C64K_F3, 6, "F4", "F3" }, { C64K_F5, 6, "F6", "F5" }, { C64K_F7, 6, "F8", "F7" },
};

typedef struct {
    const kdef_t *d;
    lv_area_t     r;                    /* screen coordinates                  */
    lv_obj_t     *o;
    bool          fkey;
} kbox_t;

struct cx_kbd {
    lv_obj_t *box;
    kbox_t    k[KEYS_MAX];
    int       n;
    int       finger[AOS_TOUCH_MAX];    /* the key each finger holds, -1       */
    bool      held[KEYS_MAX];
    uint32_t  down_ms[KEYS_MAX];
    uint32_t  rel_at[KEYS_MAX];         /* a short tap, released later         */
    bool      latched[KEYS_MAX];        /* a modifier waiting for the next key */
    bool      pending[KEYS_MAX];        /* a modifier down alone so far        */
    uint32_t  unlatch_at;               /* when the waiting modifiers let go   */
    bool      lock;                     /* SHIFT LOCK                          */
    bool      caps;                     /* the C128's CAPS LOCK                */
    uint32_t  col[KEYS_MAX];            /* the colour painted                  */
    bool      dirty;
    lv_area_t dirty_a;
};

static bool is_mod(uint8_t c)
{
    return c == C64K_LSHIFT || c == C64K_RSHIFT || c == C64K_CBM || c == C64K_CTRL;
}

static lv_obj_t *plain(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

/* the colour a key should have now */
static void paint(cx_kbd_t *k, int i)
{
    kbox_t *b = &k->k[i];
    if (!b->o) return;
    uint8_t code = b->d->code;
    uint32_t c = b->fkey ? C_FKEY : C_KEY;
    if (k->held[i] || k->rel_at[i]) c = C_KEY_ON;
    else if (k->latched[i] || (code == K_SHLOCK && k->lock) || (code == C128K_CAPSLOCK && k->caps)) c = C_LATCH;
    if (c == k->col[i]) return;
    k->col[i] = c;
    lv_obj_set_style_bg_color(b->o, lv_color_hex(c), 0);
    if (!k->dirty) {
        k->dirty_a = b->r;
        k->dirty = true;
    } else {
        lv_area_t *d = &k->dirty_a;
        if (b->r.x1 < d->x1) d->x1 = b->r.x1;
        if (b->r.y1 < d->y1) d->y1 = b->r.y1;
        if (b->r.x2 > d->x2) d->x2 = b->r.x2;
        if (b->r.y2 > d->y2) d->y2 = b->r.y2;
    }
}

bool cx_kbd_take_dirty(cx_kbd_t *k, lv_area_t *a)
{
    if (!k || !k->dirty) return false;
    *a = k->dirty_a;
    k->dirty = false;
    return true;
}

static void add_key(cx_kbd_t *k, lv_obj_t *parent, const kdef_t *d, int x, int y, int w, int h, bool fkey,
                    const lv_area_t *origin)
{
    if (k->n >= KEYS_MAX) return;
    kbox_t *b = &k->k[k->n];
    b->d = d;
    b->fkey = fkey;
    int gap = w > 50 ? 4 : 3;
    lv_obj_t *o = plain(parent);
    lv_obj_set_pos(o, x + gap / 2, y + gap / 2);
    lv_obj_set_size(o, w - gap, h - gap);
    lv_obj_set_style_radius(o, w > 50 ? 10 : 7, 0);
    k->col[k->n] = fkey ? C_FKEY : C_KEY;
    lv_obj_set_style_bg_color(o, lv_color_hex(k->col[k->n]), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(o, 2, 0);
    lv_obj_set_style_border_side(o, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(0x15110E), 0);
    uint32_t ink = fkey ? 0x2A231C : C_LABEL;
    /* the biggest font the label fits in (about 0.55 em a letter) */
    const char *text = d->label;
    size_t len = strlen(text);
    int room = w - gap - 6;
    const lv_font_t *f = aos_font_tiny;
    if (len <= 2 && room >= 24) f = aos_font_body;
    else if ((int)len * 11 <= room) f = aos_font_caption;
    else if ((int)len * 9 > room) {
        /* too narrow (upright): the C64's own words, shortened */
        switch (d->code) {
        case C64K_RESTORE: text = "RES-\nTORE"; break;
        case C64K_HOME: text = "HM"; break;
        case C64K_RUNSTOP: text = "R/S"; break;
        case K_SHLOCK: text = "LCK"; break;
        case C64K_RETURN: text = "RET"; break;
        default: break;
        }
    }
    bool sub = d->top && h >= 70 && (int)strlen(d->top) * 9 <= room;
    char joined[24];
    if (d->top && !sub && d->code >= C128K_HELP && (int)(strlen(d->top) + 1 + len) * 9 <= room) {
        /* one line: CAPS LOCK, LINE FEED, NO SCROLL */
        snprintf(joined, sizeof joined, "%s %s", d->top, d->label);
        text = joined;
        f = aos_font_tiny;
    }
    lv_obj_t *l = lv_label_create(o);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(ink), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    if (sub) {
        lv_obj_align(l, LV_ALIGN_BOTTOM_MID, 0, -3);
        lv_obj_t *t = lv_label_create(o);
        lv_label_set_text(t, d->top);
        int tl = (int)strlen(d->top);
        lv_obj_set_style_text_font(t, tl * 11 <= room ? aos_font_caption : aos_font_tiny, 0);
        lv_obj_set_style_text_color(t, lv_color_hex(fkey ? 0x4A3F33 : C_SUB), 0);
        lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 1);
    } else {
        lv_obj_center(l);
    }
    b->o = o;
    b->r.x1 = origin->x1 + x;
    b->r.y1 = origin->y1 + y;
    b->r.x2 = b->r.x1 + w - 1;
    b->r.y2 = b->r.y1 + h - 1;
    k->n++;
}

cx_kbd_t *cx_kbd_new(lv_obj_t *parent, int x, int y, int w, int h, bool c128)
{
    cx_kbd_t *k = calloc(1, sizeof *k);
    if (!k) return NULL;
    for (int i = 0; i < AOS_TOUCH_MAX; i++) k->finger[i] = -1;
    k->box = plain(parent);
    lv_obj_set_pos(k->box, x, y);
    lv_obj_set_size(k->box, w, h);
    lv_obj_set_style_bg_color(k->box, lv_color_hex(C_BODY), 0);
    lv_obj_set_style_bg_opa(k->box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(k->box, 14, 0);
    lv_obj_update_layout(parent);
    lv_area_t org;
    lv_obj_get_coords(k->box, &org);

    /* 16 units of keys, half a unit of gap, 1.5 of the F column: 72 quarters */
    int pad = 8;
    int iw = w - 2 * pad, ih = h - 2 * pad;
    int nrows = c128 ? 6 : 5;
    int rowh = ih / nrows;
    int top = pad;
    if (c128) {
        int q = 0;
        for (unsigned i = 0; i < sizeof ROW128 / sizeof ROW128[0]; i++) {
            int x0 = pad + q * iw / 72, x1 = pad + (q + ROW128[i].w) * iw / 72;
            if (ROW128[i].code != 0xFD) add_key(k, k->box, &ROW128[i], x0, top, x1 - x0, rowh, true, &org);
            q += ROW128[i].w;
        }
        top += rowh;
    }
    const kdef_t *rows[4] = { ROW1, ROW2, ROW3, ROW4 };
    const int counts[4] = { sizeof ROW1 / sizeof ROW1[0], sizeof ROW2 / sizeof ROW2[0], sizeof ROW3 / sizeof ROW3[0],
                            sizeof ROW4 / sizeof ROW4[0] };
    for (int r = 0; r < 4; r++) {
        int q = 0;
        for (int i = 0; i < counts[r]; i++) {
            int x0 = pad + q * iw / 72, x1 = pad + (q + rows[r][i].w) * iw / 72;
            add_key(k, k->box, &rows[r][i], x0, top + r * rowh, x1 - x0, rowh, false, &org);
            q += rows[r][i].w;
        }
        int fx = pad + 66 * iw / 72;
        add_key(k, k->box, &FKEYS[r], fx, top + r * rowh, pad + iw - fx, rowh, true, &org);
    }
    static const kdef_t SPACE = { C64K_SPACE, 36, NULL, "" };
    int sx = pad + 14 * iw / 72;
    add_key(k, k->box, &SPACE, sx, top + 4 * rowh, 36 * iw / 72, rowh, false, &org);
    return k;
}

void cx_kbd_free(cx_kbd_t *k)
{
    if (!k) return;
    if (k->box && lv_obj_is_valid(k->box)) lv_obj_delete(k->box);
    free(k);
}

static int hit(cx_kbd_t *k, int x, int y)
{
    for (int i = 0; i < k->n; i++) {
        const lv_area_t *r = &k->k[i].r;
        if (x >= r->x1 && x <= r->x2 && y >= r->y1 && y <= r->y2) return i;
    }
    return -1;
}

bool cx_kbd_owns(cx_kbd_t *k, int x, int y)
{
    if (!k || !k->box) return false;
    lv_area_t a;
    lv_obj_get_coords(k->box, &a);
    return x >= a.x1 && x <= a.x2 && y >= a.y1 && y <= a.y2;
}

static void key_down(cx_kbd_t *k, int i)
{
    uint8_t c = k->k[i].d->code;
    if (c == K_SHLOCK) {
        k->lock = !k->lock;
        paint(k, i);
        return;
    }
    if (c == C128K_CAPSLOCK) {
        k->caps = !k->caps;
        paint(k, i);
        return;
    }
    if (is_mod(c) && k->latched[i]) {
        k->latched[i] = false;                      /* tapped again: off */
        paint(k, i);
        return;
    }
    k->held[i] = true;
    k->down_ms[i] = (uint32_t)aos_hal_uptime_ms();
    k->rel_at[i] = 0;
    if (is_mod(c)) k->pending[i] = true;
    else
        for (int j = 0; j < k->n; j++) k->pending[j] = false;   /* a chord, not a latch */
    paint(k, i);
}

static void key_up(cx_kbd_t *k, int i)
{
    uint8_t c = k->k[i].d->code;
    if (!k->held[i]) return;
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    k->held[i] = false;
    if (is_mod(c)) {
        if (k->pending[i]) k->latched[i] = true;
        k->pending[i] = false;
        paint(k, i);
        return;
    }
    uint32_t at = now;
    if (now - k->down_ms[i] < MIN_HOLD_MS) {
        at = k->down_ms[i] + MIN_HOLD_MS;
        k->rel_at[i] = at;
    }
    for (int j = 0; j < k->n; j++)
        if (k->latched[j]) k->unlatch_at = at ? at : 1;
    paint(k, i);
}

void cx_kbd_finger(cx_kbd_t *k, int slot, int x, int y, bool down)
{
    if (!k || slot < 0 || slot >= AOS_TOUCH_MAX) return;
    int cur = k->finger[slot];
    if (!down) {
        if (cur >= 0) key_up(k, cur);
        k->finger[slot] = -1;
        return;
    }
    if (cur >= 0) return;                           /* a finger keeps its key */
    int i = hit(k, x, y);
    if (i < 0) return;
    k->finger[slot] = i;
    key_down(k, i);
}

void cx_kbd_release(cx_kbd_t *k)
{
    if (!k) return;
    for (int s = 0; s < AOS_TOUCH_MAX; s++) k->finger[s] = -1;
    for (int i = 0; i < k->n; i++) {
        k->held[i] = false;
        k->rel_at[i] = 0;
        k->pending[i] = false;
        k->latched[i] = false;
        paint(k, i);
    }
    k->unlatch_at = 0;
}

void cx_kbd_matrix(cx_kbd_t *k, uint8_t kbd[8], uint8_t ext[3], bool *restore, bool *caps)
{
    if (!k) return;
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (k->unlatch_at && (int32_t)(now - k->unlatch_at) >= 0) {
        k->unlatch_at = 0;
        for (int j = 0; j < k->n; j++) {
            if (!k->latched[j]) continue;
            k->latched[j] = false;
            paint(k, j);
        }
    }
    for (int i = 0; i < k->n; i++) {
        if (k->rel_at[i] && (int32_t)(now - k->rel_at[i]) >= 0) {
            k->rel_at[i] = 0;
            paint(k, i);
        }
        if (!k->held[i] && !k->latched[i] && !k->rel_at[i]) continue;
        uint8_t c = k->k[i].d->code;
        if (c == C64K_RESTORE) *restore = true;
        else if (c < 64) kbd[c >> 3] |= (uint8_t)(1 << (c & 7));
        else if (c >= C128K_HELP && c <= C128K_NOSCROLL) ext[(c - C128K_HELP) >> 3] |= (uint8_t)(1 << ((c - C128K_HELP) & 7));
    }
    if (k->lock) kbd[C64K_LSHIFT >> 3] |= (uint8_t)(1 << (C64K_LSHIFT & 7));
    if (k->caps) *caps = true;
}

/* ---------------------------------------------------------------------------
 * A real keyboard
 * ------------------------------------------------------------------------ */

static const struct { uint8_t usage, key, shift; } HWMAP[] = {
    { 0x28, C64K_RETURN, 0 },   { 0x29, C64K_RUNSTOP, 0 },  { 0x2A, C64K_DEL, 0 },     { 0x2B, C64K_CTRL, 0 },
    { 0x2C, C64K_SPACE, 0 },    { 0x49, C64K_DEL, 1 },      { 0x4A, C64K_HOME, 0 },    { 0x4C, C64K_DEL, 0 },
    { 0x4D, C64K_HOME, 1 },     { 0x4E, C64K_UPARROW, 0 },  { 0x4F, C64K_CRSR_RT, 0 }, { 0x50, C64K_CRSR_RT, 1 },
    { 0x51, C64K_CRSR_DN, 0 },  { 0x52, C64K_CRSR_DN, 1 },  { 0x3A, C64K_F1, 0 },      { 0x3B, C64K_F1, 1 },
    { 0x3C, C64K_F3, 0 },       { 0x3D, C64K_F3, 1 },       { 0x3E, C64K_F5, 0 },      { 0x3F, C64K_F5, 1 },
    { 0x40, C64K_F7, 0 },       { 0x41, C64K_F7, 1 },       { 0x54, C64K_SLASH, 0 },   { 0x55, C64K_ASTERISK, 0 },
    { 0x56, C64K_MINUS, 0 },    { 0x57, C64K_PLUS, 0 },     { 0x58, C64K_RETURN, 0 },
};

static const uint8_t LETTERS[26] = {
    C64K_A, C64K_B, C64K_C, C64K_D, C64K_E, C64K_F, C64K_G, C64K_H, C64K_I, C64K_J, C64K_K, C64K_L, C64K_M,
    C64K_N, C64K_O, C64K_P, C64K_Q, C64K_R, C64K_S, C64K_T, C64K_U, C64K_V, C64K_W, C64K_X, C64K_Y, C64K_Z,
};
static const uint8_t DIGITS[10] = { C64K_1, C64K_2, C64K_3, C64K_4, C64K_5, C64K_6, C64K_7, C64K_8, C64K_9, C64K_0 };

static void set_key(uint8_t kbd[8], int key)
{
    if (key >= 0 && key < 64) kbd[key >> 3] |= (uint8_t)(1 << (key & 7));
}

static void set_ext(uint8_t ext[3], int key)
{
    int k = key - C128K_HELP;
    ext[k >> 3] |= (uint8_t)(1 << (k & 7));
}

/* the C128's own keys on a PC keyboard: false if the usage is not one */
static bool hw128(uint8_t u, uint8_t kbd[8], uint8_t ext[3], bool *caps)
{
    static const struct { uint8_t usage, key; } M[] = {
        { 0x29, C128K_ESC }, { 0x2B, C128K_TAB }, { 0x42, C128K_HELP }, { 0x43, C128K_LF },
        { 0x47, C128K_NOSCROLL }, { 0x52, C128K_UP }, { 0x51, C128K_DOWN }, { 0x50, C128K_LEFT },
        { 0x4F, C128K_RIGHT }, { 0x59, C128K_KP1 }, { 0x5A, C128K_KP2 }, { 0x5B, C128K_KP3 },
        { 0x5C, C128K_KP4 }, { 0x5D, C128K_KP5 }, { 0x5E, C128K_KP6 }, { 0x5F, C128K_KP7 },
        { 0x60, C128K_KP8 }, { 0x61, C128K_KP9 }, { 0x62, C128K_KP0 }, { 0x63, C128K_KPDOT },
        { 0x57, C128K_KPPLUS }, { 0x56, C128K_KPMINUS }, { 0x58, C128K_ENTER },
    };
    if (u == 0x39) {
        *caps = true;
        return true;
    }
    if (u == 0x44 || u == 0x4D) {                   /* F11, End: RUN/STOP */
        set_key(kbd, C64K_RUNSTOP);
        return true;
    }
    for (unsigned i = 0; i < sizeof M / sizeof M[0]; i++) {
        if (M[i].usage != u) continue;
        set_ext(ext, M[i].key);
        return true;
    }
    return false;
}

void cx_hwkbd_matrix(const uint8_t *usages, int n, uint8_t mods, bool c128, uint8_t kbd[8], uint8_t ext[3],
                     bool *restore, bool *caps, bool *menu)
{
    bool shift = (mods & 0x22) != 0;
    for (int i = 0; i < n; i++) {
        uint8_t u = usages[i];
        if (c128 && hw128(u, kbd, ext, caps)) continue;
        if (u >= 0x04 && u <= 0x1D) {
            set_key(kbd, LETTERS[u - 0x04]);
        } else if (u >= 0x1E && u <= 0x27) {
            /* with SHIFT the digits are symbols, typed by what they are */
            if (!shift) set_key(kbd, DIGITS[u - 0x1E]);
        } else if (u == 0x4B) {
            *restore = true;
        } else if (u == 0x45) {
            *menu = true;
        } else {
            for (unsigned k = 0; k < sizeof HWMAP / sizeof HWMAP[0]; k++) {
                if (HWMAP[k].usage != u) continue;
                set_key(kbd, HWMAP[k].key);
                if (HWMAP[k].shift) set_key(kbd, C64K_LSHIFT);
                break;
            }
        }
    }
    if (mods & 0x02) set_key(kbd, C64K_LSHIFT);
    if (mods & 0x20) set_key(kbd, C64K_RSHIFT);
    if (c128) {
        if (mods & 0x01) set_key(kbd, C64K_CTRL);  /* left Ctrl              */
        if (mods & 0x04) set_ext(ext, C128K_ALT);  /* left Alt               */
        if (mods & 0xD8) set_key(kbd, C64K_CBM);   /* the GUIs, right Ctrl/Alt */
    } else {
        if (mods & 0x45) set_key(kbd, C64K_CBM);   /* left Ctrl, the Alts */
        if (mods & 0x10) set_key(kbd, C64K_CTRL);  /* right Ctrl          */
    }
}

/* ---------------------------------------------------------------------------
 * Names, for the menu
 * ------------------------------------------------------------------------ */

const char *cx_key_name(int key)
{
    static const struct { uint8_t k; const char *n; } N[] = {
        { C64K_SPACE, "SPACE" }, { C64K_RETURN, "RETURN" }, { C64K_RUNSTOP, "RUN/STOP" }, { C64K_F1, "F1" },
        { C64K_F3, "F3" }, { C64K_F5, "F5" }, { C64K_F7, "F7" }, { C64K_CBM, "C=" }, { C64K_LSHIFT, "SHIFT" },
        { C64K_CTRL, "CTRL" }, { C64K_Y, "Y" }, { C64K_N, "N" }, { C64K_1, "1" }, { C64K_2, "2" },
        { C64K_P, "P" }, { C64K_Q, "Q" }, { C64K_M, "M" }, { C64K_CRSR_DN, "CRSR" }, { C64K_RESTORE, "RESTORE" },
    };
    for (unsigned i = 0; i < sizeof N / sizeof N[0]; i++)
        if (N[i].k == key) return N[i].n;
    return "-";
}
