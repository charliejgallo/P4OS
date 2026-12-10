/*
 * P4OS - Amiga: the keyboard on the screen, and a real one.
 *
 * The Amiga 500's own layout, as its US keyboard has it, in six rows of
 * fifteen units: Esc and the ten function keys (Del and Help beside them),
 * the digits, the letters, the two Amiga keys either side of the space
 * bar, the cursor keys in an inverted T at the bottom right. The keypad is
 * left out (a real keyboard's types into it). Each key is an LVGL box; the
 * fingers come raw (am_game.c passes them on), so Shift held with one
 * finger and a key with another works, as on the real thing.
 *
 * Shift, Ctrl, Alt and the Amiga keys also stay down for the next key when
 * tapped alone (lit while they wait), which is how one types with one
 * finger, and Ctrl-Amiga-Amiga (the reset) can be done key by key. Caps
 * Lock locks until it is tapped again (the Amiga's key is down while its
 * light is on). A tap shorter than three frames is held for three, so no
 * keyboard scan misses it.
 *
 * A USB keyboard is the Amiga's key by key, by where the keys are (a US
 * layout), so games read them; the keypad is the Amiga's keypad, the
 * Windows keys are the Amiga keys, Insert and End are Help. F12 opens the
 * app's menu.
 */
#include "am.h"

#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_theme.h"
#include "aos_sys_glyphs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define KEYS_MAX     80
#define MIN_HOLD_MS  60
#define K_GAP        0xFE               /* no key: a gap in a row */

#define C_BODY       0xC9C3B2           /* the A500's beige */
#define C_KEY        0xEFEBDF
#define C_KEY_DARK   0x8E8A80           /* the function and modifier keys */
#define C_KEY_ON     0x5C7FB8
#define C_LABEL      0x2A2826
#define C_SUB        0x6E6A62
#define C_LATCH      AM_C_ACCENT

typedef struct {
    uint8_t     code;                   /* the raw key code, K_GAP            */
    uint8_t     w;                      /* width in quarter units              */
    const char *top;                    /* the shifted symbol, or NULL         */
    const char *label;
    uint8_t     dark;
} kdef_t;

/* six rows of 60 quarter units */
static const kdef_t ROW0[] = {
    { AMK_ESC, 4, NULL, "Esc", 1 }, { K_GAP, 1, NULL, "", 0 },
    { 0x50, 5, NULL, "F1", 1 }, { 0x51, 5, NULL, "F2", 1 }, { 0x52, 5, NULL, "F3", 1 }, { 0x53, 5, NULL, "F4", 1 },
    { 0x54, 5, NULL, "F5", 1 }, { 0x55, 5, NULL, "F6", 1 }, { 0x56, 5, NULL, "F7", 1 }, { 0x57, 5, NULL, "F8", 1 },
    { 0x58, 5, NULL, "F9", 1 }, { 0x59, 5, NULL, "F10", 1 }, { K_GAP, 1, NULL, "", 0 }, { AMK_DEL, 4, NULL, "Del", 1 },
};
static const kdef_t ROW1[] = {
    { 0x00, 4, "~", "`", 0 }, { 0x01, 4, "!", "1", 0 }, { 0x02, 4, "@", "2", 0 }, { 0x03, 4, "#", "3", 0 },
    { 0x04, 4, "$", "4", 0 }, { 0x05, 4, "%", "5", 0 }, { 0x06, 4, "^", "6", 0 }, { 0x07, 4, "&", "7", 0 },
    { 0x08, 4, "*", "8", 0 }, { 0x09, 4, "(", "9", 0 }, { 0x0A, 4, ")", "0", 0 }, { 0x0B, 4, "_", "-", 0 },
    { 0x0C, 4, "+", "=", 0 }, { 0x0D, 4, "|", "\\", 0 }, { AMK_BS, 4, NULL, "\xE2\x86\x90", 1 },
};
static const kdef_t ROW2[] = {
    { AMK_TAB, 6, NULL, "Tab", 1 }, { 0x10, 4, NULL, "Q", 0 }, { 0x11, 4, NULL, "W", 0 }, { 0x12, 4, NULL, "E", 0 },
    { 0x13, 4, NULL, "R", 0 }, { 0x14, 4, NULL, "T", 0 }, { 0x15, 4, NULL, "Y", 0 }, { 0x16, 4, NULL, "U", 0 },
    { 0x17, 4, NULL, "I", 0 }, { 0x18, 4, NULL, "O", 0 }, { 0x19, 4, NULL, "P", 0 }, { 0x1A, 4, "{", "[", 0 },
    { 0x1B, 4, "}", "]", 0 }, { AMK_RETURN, 6, NULL, "Return", 1 },
};
static const kdef_t ROW3[] = {
    { AMK_CTRL, 4, NULL, "Ctrl", 1 }, { AMK_CAPS, 5, NULL, "Caps", 1 }, { 0x20, 4, NULL, "A", 0 },
    { 0x21, 4, NULL, "S", 0 }, { 0x22, 4, NULL, "D", 0 }, { 0x23, 4, NULL, "F", 0 }, { 0x24, 4, NULL, "G", 0 },
    { 0x25, 4, NULL, "H", 0 }, { 0x26, 4, NULL, "J", 0 }, { 0x27, 4, NULL, "K", 0 }, { 0x28, 4, NULL, "L", 0 },
    { 0x29, 4, ":", ";", 0 }, { 0x2A, 4, "\"", "'", 0 }, { AMK_RETURN, 7, NULL, "\xE2\x86\xB5", 1 },
};
static const kdef_t ROW4[] = {
    { AMK_LSHIFT, 8, NULL, "Shift", 1 }, { 0x31, 4, NULL, "Z", 0 }, { 0x32, 4, NULL, "X", 0 },
    { 0x33, 4, NULL, "C", 0 }, { 0x34, 4, NULL, "V", 0 }, { 0x35, 4, NULL, "B", 0 }, { 0x36, 4, NULL, "N", 0 },
    { 0x37, 4, NULL, "M", 0 }, { 0x38, 4, "<", ",", 0 }, { 0x39, 4, ">", ".", 0 }, { 0x3A, 4, "?", "/", 0 },
    { AMK_RSHIFT, 4, NULL, "Shift", 1 }, { AMK_UP, 4, NULL, "\xE2\x86\x91", 1 }, { AMK_HELP, 4, NULL, "Help", 1 },
};
static const kdef_t ROW5[] = {
    { AMK_LALT, 5, NULL, "Alt", 1 }, { AMK_LAMIGA, 5, NULL, "Amiga", 1 }, { AMK_SPACE, 26, NULL, "", 0 },
    { AMK_RAMIGA, 5, NULL, "Amiga", 1 }, { AMK_RALT, 7, NULL, "Alt", 1 },
    { AMK_LEFT, 4, NULL, "\xE2\x86\x90", 1 }, { AMK_DOWN, 4, NULL, "\xE2\x86\x93", 1 },
    { AMK_RIGHT, 4, NULL, "\xE2\x86\x92", 1 },
};

typedef struct {
    const kdef_t *d;
    lv_area_t     r;                    /* screen coordinates                  */
    lv_obj_t     *o;
} kbox_t;

struct am_kbd {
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
    bool      caps;                     /* Caps Lock on                        */
    uint32_t  col[KEYS_MAX];            /* the colour painted                  */
    bool      dirty;
    lv_area_t dirty_a;
};

static bool is_mod(uint8_t c)
{
    return c >= AMK_LSHIFT && c <= AMK_RAMIGA && c != AMK_CAPS;
}

static lv_obj_t *plain(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static uint32_t base_colour(const kdef_t *d)
{
    return d->dark ? C_KEY_DARK : C_KEY;
}

/* the colour a key should have now */
static void paint(am_kbd_t *k, int i)
{
    kbox_t *b = &k->k[i];
    if (!b->o) return;
    uint8_t code = b->d->code;
    uint32_t c = base_colour(b->d);
    if (k->held[i] || k->rel_at[i]) c = C_KEY_ON;
    else if (k->latched[i] || (code == AMK_CAPS && k->caps)) c = C_LATCH;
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

bool am_kbd_take_dirty(am_kbd_t *k, lv_area_t *a)
{
    if (!k || !k->dirty) return false;
    *a = k->dirty_a;
    k->dirty = false;
    return true;
}

static void add_key(am_kbd_t *k, lv_obj_t *parent, const kdef_t *d, int x, int y, int w, int h,
                    const lv_area_t *origin)
{
    if (k->n >= KEYS_MAX) return;
    kbox_t *b = &k->k[k->n];
    b->d = d;
    int gap = w > 50 ? 4 : 3;
    lv_obj_t *o = plain(parent);
    lv_obj_set_pos(o, x + gap / 2, y + gap / 2);
    lv_obj_set_size(o, w - gap, h - gap);
    lv_obj_set_style_radius(o, w > 50 ? 9 : 6, 0);
    k->col[k->n] = base_colour(d);
    lv_obj_set_style_bg_color(o, lv_color_hex(k->col[k->n]), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(o, 2, 0);
    lv_obj_set_style_border_side(o, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(0x7A766C), 0);
    uint32_t ink = d->dark ? 0xFFFFFF : C_LABEL;
    const char *text = d->label;
    size_t len = strlen(text);
    int room = w - gap - 6;
    bool arrow = (unsigned char)text[0] >= 0xE2;
    const lv_font_t *f = aos_font_tiny;
    if ((len <= 2 || arrow) && room >= 24) f = aos_font_body;
    else if ((int)len * 11 <= room) f = aos_font_caption;
    else if ((int)len * 8 > room) {
        /* too narrow (upright): shorter words */
        switch (d->code) {
        case AMK_RETURN: text = "\xE2\x86\xB5"; break;
        case AMK_LSHIFT: case AMK_RSHIFT: text = "\xE2\x87\xA7"; break;
        case AMK_LAMIGA: case AMK_RAMIGA: text = "A"; break;
        case AMK_CTRL: text = "Ctl"; break;
        default: break;
        }
    }
    bool sub = d->top && h >= 64 && (int)strlen(d->top) * 9 <= room;
    lv_obj_t *l = lv_label_create(o);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(ink), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    if (sub) {
        lv_obj_align(l, LV_ALIGN_BOTTOM_MID, 0, -3);
        lv_obj_t *t = lv_label_create(o);
        lv_label_set_text(t, d->top);
        lv_obj_set_style_text_font(t, aos_font_caption, 0);
        lv_obj_set_style_text_color(t, lv_color_hex(d->dark ? 0xE8E8E8 : C_SUB), 0);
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

am_kbd_t *am_kbd_new(lv_obj_t *parent, int x, int y, int w, int h)
{
    am_kbd_t *k = calloc(1, sizeof *k);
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

    int pad = 8;
    int iw = w - 2 * pad, ih = h - 2 * pad;
    int rowh = ih / 6;
    const kdef_t *rows[6] = { ROW0, ROW1, ROW2, ROW3, ROW4, ROW5 };
    const int counts[6] = { sizeof ROW0 / sizeof ROW0[0], sizeof ROW1 / sizeof ROW1[0], sizeof ROW2 / sizeof ROW2[0],
                            sizeof ROW3 / sizeof ROW3[0], sizeof ROW4 / sizeof ROW4[0], sizeof ROW5 / sizeof ROW5[0] };
    for (int r = 0; r < 6; r++) {
        int q = 0;
        for (int i = 0; i < counts[r]; i++) {
            int x0 = pad + q * iw / 60, x1 = pad + (q + rows[r][i].w) * iw / 60;
            int rh = r == 0 ? rowh * 85 / 100 : rowh;
            int ry = r == 0 ? pad : pad + rowh * 85 / 100 + (r - 1) * (ih - rowh * 85 / 100) / 5;
            if (r > 0) rh = (ih - rowh * 85 / 100) / 5;
            if (rows[r][i].code != K_GAP) add_key(k, k->box, &rows[r][i], x0, ry, x1 - x0, rh, &org);
            q += rows[r][i].w;
        }
    }
    return k;
}

void am_kbd_free(am_kbd_t *k)
{
    if (!k) return;
    if (k->box && lv_obj_is_valid(k->box)) lv_obj_delete(k->box);
    free(k);
}

static int hit(am_kbd_t *k, int x, int y)
{
    for (int i = 0; i < k->n; i++) {
        const lv_area_t *r = &k->k[i].r;
        if (x >= r->x1 && x <= r->x2 && y >= r->y1 && y <= r->y2) return i;
    }
    return -1;
}

bool am_kbd_owns(am_kbd_t *k, int x, int y)
{
    if (!k || !k->box) return false;
    lv_area_t a;
    lv_obj_get_coords(k->box, &a);
    return x >= a.x1 && x <= a.x2 && y >= a.y1 && y <= a.y2;
}

static void key_down(am_kbd_t *k, int i)
{
    uint8_t c = k->k[i].d->code;
    if (c == AMK_CAPS) {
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

static void key_up(am_kbd_t *k, int i)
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

void am_kbd_finger(am_kbd_t *k, int slot, int x, int y, bool down)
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

void am_kbd_release(am_kbd_t *k)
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

static void set_bit(uint32_t held[4], int code)
{
    if (code >= 0 && code < 128) held[code >> 5] |= 1u << (code & 31);
}

void am_kbd_held(am_kbd_t *k, uint32_t held[4])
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
        set_bit(held, k->k[i].d->code);
    }
    if (k->caps) set_bit(held, AMK_CAPS);
}

/* ---------------------------------------------------------------------------
 * A real keyboard
 * ------------------------------------------------------------------------ */

/* HID usages to the Amiga's raw codes, by where the keys are */
static const uint8_t HID2AMIGA[][2] = {
    { 0x04, 0x20 }, { 0x05, 0x35 }, { 0x06, 0x33 }, { 0x07, 0x22 }, { 0x08, 0x12 }, { 0x09, 0x23 }, { 0x0A, 0x24 },
    { 0x0B, 0x25 }, { 0x0C, 0x17 }, { 0x0D, 0x26 }, { 0x0E, 0x27 }, { 0x0F, 0x28 }, { 0x10, 0x37 }, { 0x11, 0x36 },
    { 0x12, 0x18 }, { 0x13, 0x19 }, { 0x14, 0x10 }, { 0x15, 0x13 }, { 0x16, 0x21 }, { 0x17, 0x14 }, { 0x18, 0x16 },
    { 0x19, 0x34 }, { 0x1A, 0x11 }, { 0x1B, 0x32 }, { 0x1C, 0x15 }, { 0x1D, 0x31 },
    { 0x1E, 0x01 }, { 0x1F, 0x02 }, { 0x20, 0x03 }, { 0x21, 0x04 }, { 0x22, 0x05 }, { 0x23, 0x06 }, { 0x24, 0x07 },
    { 0x25, 0x08 }, { 0x26, 0x09 }, { 0x27, 0x0A },
    { 0x28, AMK_RETURN }, { 0x29, AMK_ESC }, { 0x2A, AMK_BS }, { 0x2B, AMK_TAB }, { 0x2C, AMK_SPACE },
    { 0x2D, 0x0B }, { 0x2E, 0x0C }, { 0x2F, 0x1A }, { 0x30, 0x1B }, { 0x31, 0x0D }, { 0x32, 0x2B }, { 0x33, 0x29 },
    { 0x34, 0x2A }, { 0x35, 0x00 }, { 0x36, 0x38 }, { 0x37, 0x39 }, { 0x38, 0x3A },
    { 0x3A, 0x50 }, { 0x3B, 0x51 }, { 0x3C, 0x52 }, { 0x3D, 0x53 }, { 0x3E, 0x54 }, { 0x3F, 0x55 }, { 0x40, 0x56 },
    { 0x41, 0x57 }, { 0x42, 0x58 }, { 0x43, 0x59 },
    { 0x49, AMK_HELP }, { 0x4C, AMK_DEL }, { 0x4D, AMK_HELP },
    { 0x4F, AMK_RIGHT }, { 0x50, AMK_LEFT }, { 0x51, AMK_DOWN }, { 0x52, AMK_UP },
    { 0x53, 0x5A }, { 0x54, 0x5C }, { 0x55, 0x5D }, { 0x56, 0x4A }, { 0x57, 0x5E }, { 0x58, AMK_ENTER },
    { 0x59, 0x1D }, { 0x5A, 0x1E }, { 0x5B, 0x1F }, { 0x5C, 0x2D }, { 0x5D, 0x2E }, { 0x5E, 0x2F }, { 0x5F, 0x3D },
    { 0x60, 0x3E }, { 0x61, 0x3F }, { 0x62, 0x0F }, { 0x63, 0x3C }, { 0x64, 0x30 },
};

static bool s_caps, s_caps_was;

void am_hwkbd_held(const uint8_t *usages, int n, uint8_t mods, uint32_t held[4], bool *menu)
{
    bool caps = false;
    for (int i = 0; i < n; i++) {
        uint8_t u = usages[i];
        if (u == 0x39) caps = true;                 /* Caps Lock: a lock, as the Amiga's */
        else if (u == 0x45) *menu = true;           /* F12 */
        else
            for (unsigned k = 0; k < sizeof HID2AMIGA / sizeof HID2AMIGA[0]; k++)
                if (HID2AMIGA[k][0] == u) {
                    set_bit(held, HID2AMIGA[k][1]);
                    break;
                }
    }
    if (caps && !s_caps_was) s_caps = !s_caps;
    s_caps_was = caps;
    if (s_caps) set_bit(held, AMK_CAPS);
    static const uint8_t MODS[8] = { AMK_CTRL, AMK_LSHIFT, AMK_LALT, AMK_LAMIGA,
                                     AMK_CTRL, AMK_RSHIFT, AMK_RALT, AMK_RAMIGA };
    for (int b = 0; b < 8; b++)
        if (mods & (1 << b)) set_bit(held, MODS[b]);
}

/* ---------------------------------------------------------------------------
 * Names, for the menu
 * ------------------------------------------------------------------------ */

const char *am_key_name(int key)
{
    static const struct { uint8_t k; const char *n; } N[] = {
        { AM_ACT_FIRE2, "FIRE 2" }, { AM_ACT_LCLICK, N_("Clic") }, { AM_ACT_RCLICK, N_("Clic der.") },
        { AMK_SPACE, "Space" }, { AMK_RETURN, "Return" }, { AMK_ESC, "Esc" }, { AMK_HELP, "Help" },
        { 0x50, "F1" }, { 0x51, "F2" }, { 0x52, "F3" }, { 0x53, "F4" }, { 0x54, "F5" }, { 0x55, "F6" },
        { 0x56, "F7" }, { 0x57, "F8" }, { 0x58, "F9" }, { 0x59, "F10" }, { AMK_LSHIFT, "Shift" },
        { AMK_CTRL, "Ctrl" }, { AMK_LALT, "Alt" }, { 0x15, "Y" }, { 0x36, "N" }, { 0x01, "1" }, { 0x02, "2" },
        { 0x19, "P" }, { 0x10, "Q" }, { AMK_TAB, "Tab" }, { AMK_DEL, "Del" },
    };
    for (unsigned i = 0; i < sizeof N / sizeof N[0]; i++)
        if (N[i].k == key) return N[i].n;
    return "-";
}
