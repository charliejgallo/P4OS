/*
 * P4OS - PC 386: the PC's keyboard on the screen, and a real one.
 *
 * The 101-key keyboard folded into six rows of fifteen units: the
 * function keys with Esc, Ins and Del on top, the main block as it is,
 * and a last row with Ctrl, Alt, the space, the arrows and Home, End,
 * PgUp, PgDn. Each key is an LVGL box; the fingers come raw (p3_game.c
 * passes them on), so Shift held with one finger and a key with another
 * works, as on a real one. The keys send set-1 scancodes, down and up.
 *
 * Shift, Ctrl and Alt tapped alone stay down for the next key (lit while
 * they wait) and let go after it: one finger types Ctrl+C. Tapped again
 * while they wait, they let go.
 *
 * A real keyboard (USB, or Bluetooth when the system has it): HID's
 * usages are the PC's keys by place, so the PC's own layout applies (US
 * unless DOS or Windows says another).
 */
#include "p3.h"

#include "aos_hal.h"
#include "aos_theme.h"
#include "aos_gesture.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define KEYS_MAX     96
#define MIN_HOLD_MS  70
#define EVQ          64

#define C_BODY       0x23232B
#define C_KEY        0x3A3A46
#define C_KEY_MOD    0x2C2C36
#define C_KEY_ON     0x6E8FB4
#define C_LATCH      0x4FA3E0
#define C_LABEL      0xF2F2F7
#define C_SUB        0x9A9AA8

typedef struct {
    uint16_t    sc;
    uint8_t     w;                      /* quarter units                       */
    const char *top;                    /* the shifted symbol, or NULL         */
    const char *label;
} kdef_t;

#define ROWS 6
static const kdef_t R0[] = {
    { 0x01, 4, NULL, "Esc" }, { 0x3B, 4, NULL, "F1" }, { 0x3C, 4, NULL, "F2" }, { 0x3D, 4, NULL, "F3" },
    { 0x3E, 4, NULL, "F4" }, { 0x3F, 4, NULL, "F5" }, { 0x40, 4, NULL, "F6" }, { 0x41, 4, NULL, "F7" },
    { 0x42, 4, NULL, "F8" }, { 0x43, 4, NULL, "F9" }, { 0x44, 4, NULL, "F10" }, { 0x57, 4, NULL, "F11" },
    { 0x58, 4, NULL, "F12" }, { 0xE052, 4, NULL, "Ins" }, { 0xE053, 4, NULL, "Del" },
};
static const kdef_t R1[] = {
    { 0x29, 4, "~", "`" }, { 0x02, 4, "!", "1" }, { 0x03, 4, "@", "2" }, { 0x04, 4, "#", "3" },
    { 0x05, 4, "$", "4" }, { 0x06, 4, "%", "5" }, { 0x07, 4, "^", "6" }, { 0x08, 4, "&", "7" },
    { 0x09, 4, "*", "8" }, { 0x0A, 4, "(", "9" }, { 0x0B, 4, ")", "0" }, { 0x0C, 4, "_", "-" },
    { 0x0D, 4, "+", "=" }, { 0x0E, 8, NULL, "\xE2\x86\x90" },
};
static const kdef_t R2[] = {
    { 0x0F, 6, NULL, "Tab" }, { 0x10, 4, NULL, "Q" }, { 0x11, 4, NULL, "W" }, { 0x12, 4, NULL, "E" },
    { 0x13, 4, NULL, "R" }, { 0x14, 4, NULL, "T" }, { 0x15, 4, NULL, "Y" }, { 0x16, 4, NULL, "U" },
    { 0x17, 4, NULL, "I" }, { 0x18, 4, NULL, "O" }, { 0x19, 4, NULL, "P" }, { 0x1A, 4, "{", "[" },
    { 0x1B, 4, "}", "]" }, { 0x2B, 6, "|", "\\" },
};
static const kdef_t R3[] = {
    { 0x3A, 7, NULL, "Caps" }, { 0x1E, 4, NULL, "A" }, { 0x1F, 4, NULL, "S" }, { 0x20, 4, NULL, "D" },
    { 0x21, 4, NULL, "F" }, { 0x22, 4, NULL, "G" }, { 0x23, 4, NULL, "H" }, { 0x24, 4, NULL, "J" },
    { 0x25, 4, NULL, "K" }, { 0x26, 4, NULL, "L" }, { 0x27, 4, ":", ";" }, { 0x28, 4, "\"", "'" },
    { 0x1C, 9, NULL, "Enter" },
};
static const kdef_t R4[] = {
    { 0x2A, 9, NULL, "Shift" }, { 0x2C, 4, NULL, "Z" }, { 0x2D, 4, NULL, "X" }, { 0x2E, 4, NULL, "C" },
    { 0x2F, 4, NULL, "V" }, { 0x30, 4, NULL, "B" }, { 0x31, 4, NULL, "N" }, { 0x32, 4, NULL, "M" },
    { 0x33, 4, "<", "," }, { 0x34, 4, ">", "." }, { 0x35, 4, "?", "/" }, { 0x36, 11, NULL, "Shift" },
};
static const kdef_t R5[] = {
    { 0x1D, 6, NULL, "Ctrl" }, { 0x38, 6, NULL, "Alt" }, { 0x39, 16, NULL, "" },
    { 0xE04B, 4, NULL, "\xE2\x86\x90" }, { 0xE048, 4, NULL, "\xE2\x86\x91" }, { 0xE050, 4, NULL, "\xE2\x86\x93" },
    { 0xE04D, 4, NULL, "\xE2\x86\x92" }, { 0xE047, 4, NULL, "Home" }, { 0xE04F, 4, NULL, "End" },
    { 0xE049, 4, NULL, "PgUp" }, { 0xE051, 4, NULL, "PgDn" },
};

typedef struct {
    const kdef_t *d;
    lv_area_t     r;                    /* screen coordinates                  */
    lv_obj_t     *o;
} kbox_t;

struct p3_kbd {
    lv_obj_t *box;
    kbox_t    k[KEYS_MAX];
    int       n;
    int       finger[AOS_TOUCH_MAX];    /* the key each finger holds, -1       */
    bool      held[KEYS_MAX];           /* by a finger                         */
    bool      sent[KEYS_MAX];           /* the PC has it down                  */
    uint32_t  down_ms[KEYS_MAX];
    uint32_t  rel_at[KEYS_MAX];         /* a short tap, let go later           */
    bool      latched[KEYS_MAX];        /* a modifier waiting for the next key */
    bool      pending[KEYS_MAX];        /* a modifier down alone so far        */
    bool      used_latch;               /* a key went with the latched ones   */
    uint32_t  col[KEYS_MAX];
    bool      dirty;
    lv_area_t dirty_a;
    uint16_t  ev_sc[EVQ];
    bool      ev_down[EVQ];
    int       nev;
};

static bool is_mod(uint16_t sc)
{
    return sc == 0x2A || sc == 0x36 || sc == 0x1D || sc == 0x38;
}

static lv_obj_t *plain(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static void paint(p3_kbd_t *k, int i)
{
    kbox_t *b = &k->k[i];
    if (!b->o) return;
    uint16_t sc = b->d->sc;
    uint32_t c = is_mod(sc) || sc == 0x3A || sc == 0x0F || sc == 0x1C || sc == 0x0E || sc == 0x01 ? C_KEY_MOD : C_KEY;
    if (k->held[i] || k->rel_at[i]) c = C_KEY_ON;
    else if (k->latched[i]) c = C_LATCH;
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

bool p3_kbd_take_dirty(p3_kbd_t *k, lv_area_t *a)
{
    if (!k || !k->dirty) return false;
    *a = k->dirty_a;
    k->dirty = false;
    return true;
}

static void add_key(p3_kbd_t *k, lv_obj_t *parent, const kdef_t *d, int x, int y, int w, int h, const lv_area_t *org)
{
    if (k->n >= KEYS_MAX) return;
    kbox_t *b = &k->k[k->n];
    b->d = d;
    int gap = w > 50 ? 5 : 3;
    lv_obj_t *o = plain(parent);
    lv_obj_set_pos(o, x + gap / 2, y + gap / 2);
    lv_obj_set_size(o, w - gap, h - gap);
    lv_obj_set_style_radius(o, w > 50 ? 10 : 7, 0);
    k->col[k->n] = 0;
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(o, 2, 0);
    lv_obj_set_style_border_side(o, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(0x121216), 0);
    const char *text = d->label;
    size_t len = strlen(text);
    int room = w - gap - 6;
    const lv_font_t *f = aos_font_tiny;
    if ((len <= 1 || (unsigned char)text[0] >= 0xE2) && room >= 24) f = aos_font_body;
    else if ((int)len * 11 <= room) f = aos_font_caption;
    bool sub = d->top && h >= 64;
    lv_obj_t *l = lv_label_create(o);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(C_LABEL), 0);
    if (sub) {
        lv_obj_align(l, LV_ALIGN_BOTTOM_MID, 0, -4);
        lv_obj_t *t = lv_label_create(o);
        lv_label_set_text(t, d->top);
        lv_obj_set_style_text_font(t, aos_font_caption, 0);
        lv_obj_set_style_text_color(t, lv_color_hex(C_SUB), 0);
        lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 2);
    } else {
        lv_obj_center(l);
    }
    b->o = o;
    b->r.x1 = org->x1 + x;
    b->r.y1 = org->y1 + y;
    b->r.x2 = b->r.x1 + w - 1;
    b->r.y2 = b->r.y1 + h - 1;
    paint(k, k->n);
    k->n++;
}

p3_kbd_t *p3_kbd_new(lv_obj_t *parent, int x, int y, int w, int h)
{
    p3_kbd_t *k = p3_psram(sizeof *k);
    if (!k) return NULL;
    memset(k, 0, sizeof *k);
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
    int pad = 6;
    int iw = w - 2 * pad, ih = h - 2 * pad;
    const kdef_t *rows[ROWS] = { R0, R1, R2, R3, R4, R5 };
    const int counts[ROWS] = { sizeof R0 / sizeof R0[0], sizeof R1 / sizeof R1[0], sizeof R2 / sizeof R2[0],
                               sizeof R3 / sizeof R3[0], sizeof R4 / sizeof R4[0], sizeof R5 / sizeof R5[0] };
    /* the function row is a little lower than the rest */
    int unit = ih * 10 / (ROWS * 10 - 2);
    int y0 = pad;
    for (int r = 0; r < ROWS; r++) {
        int rh = r == 0 ? unit * 8 / 10 : unit;
        int q = 0;
        for (int i = 0; i < counts[r]; i++) {
            int x0 = pad + q * iw / 60, x1 = pad + (q + rows[r][i].w) * iw / 60;
            add_key(k, k->box, &rows[r][i], x0, y0, x1 - x0, rh, &org);
            q += rows[r][i].w;
        }
        y0 += rh;
    }
    return k;
}

void p3_kbd_free(p3_kbd_t *k)
{
    if (!k) return;
    if (k->box && lv_obj_is_valid(k->box)) lv_obj_delete(k->box);
    free(k);
}

static int hit(p3_kbd_t *k, int x, int y)
{
    for (int i = 0; i < k->n; i++) {
        const lv_area_t *r = &k->k[i].r;
        if (x >= r->x1 && x <= r->x2 && y >= r->y1 && y <= r->y2) return i;
    }
    return -1;
}

bool p3_kbd_owns(p3_kbd_t *k, int x, int y)
{
    if (!k || !k->box) return false;
    lv_area_t a;
    lv_obj_get_coords(k->box, &a);
    return x >= a.x1 && x <= a.x2 && y >= a.y1 && y <= a.y2;
}

static void ev(p3_kbd_t *k, uint16_t sc, bool down)
{
    if (k->nev >= EVQ) return;
    k->ev_sc[k->nev] = sc;
    k->ev_down[k->nev] = down;
    k->nev++;
}

static void send(p3_kbd_t *k, int i, bool down)
{
    if (k->sent[i] == down) return;
    k->sent[i] = down;
    ev(k, k->k[i].d->sc, down);
}

static void key_down(p3_kbd_t *k, int i)
{
    uint16_t sc = k->k[i].d->sc;
    if (is_mod(sc) && k->latched[i]) {
        k->latched[i] = false;                  /* tapped again: off */
        send(k, i, false);
        paint(k, i);
        return;
    }
    k->held[i] = true;
    k->down_ms[i] = (uint32_t)aos_hal_uptime_ms();
    k->rel_at[i] = 0;
    if (is_mod(sc)) {
        k->pending[i] = true;
    } else {
        for (int j = 0; j < k->n; j++) {
            if (k->pending[j]) k->pending[j] = false;   /* a chord, not a latch */
            if (k->latched[j]) k->used_latch = true;
        }
    }
    send(k, i, true);
    paint(k, i);
}

static void key_up(p3_kbd_t *k, int i)
{
    uint16_t sc = k->k[i].d->sc;
    if (!k->held[i]) return;
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    k->held[i] = false;
    if (is_mod(sc)) {
        if (k->pending[i]) k->latched[i] = true;   /* alone: it waits for the next key */
        else send(k, i, false);
        k->pending[i] = false;
        paint(k, i);
        return;
    }
    if (now - k->down_ms[i] < MIN_HOLD_MS) k->rel_at[i] = k->down_ms[i] + MIN_HOLD_MS;
    else send(k, i, false);
    paint(k, i);
}

void p3_kbd_finger(p3_kbd_t *k, int slot, int x, int y, bool down)
{
    if (!k || slot < 0 || slot >= AOS_TOUCH_MAX) return;
    int cur = k->finger[slot];
    if (!down) {
        if (cur >= 0) key_up(k, cur);
        k->finger[slot] = -1;
        return;
    }
    if (cur >= 0) return;
    int i = hit(k, x, y);
    if (i < 0) return;
    k->finger[slot] = i;
    key_down(k, i);
}

void p3_kbd_release(p3_kbd_t *k)
{
    if (!k) return;
    for (int s = 0; s < AOS_TOUCH_MAX; s++) k->finger[s] = -1;
    for (int i = 0; i < k->n; i++) {
        k->held[i] = false;
        k->rel_at[i] = 0;
        k->pending[i] = false;
        k->latched[i] = false;
        send(k, i, false);
        paint(k, i);
    }
    k->used_latch = false;
}

int p3_kbd_events(p3_kbd_t *k, uint16_t *sc, bool *down, int max)
{
    if (!k) return 0;
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    for (int i = 0; i < k->n; i++) {
        if (k->rel_at[i] && (int32_t)(now - k->rel_at[i]) >= 0) {
            k->rel_at[i] = 0;
            send(k, i, false);
            paint(k, i);
        }
    }
    /* the latched ones let go once the key that went with them is up */
    if (k->used_latch) {
        bool any = false;
        for (int i = 0; i < k->n; i++)
            if (!is_mod(k->k[i].d->sc) && (k->held[i] || k->rel_at[i])) any = true;
        if (!any) {
            k->used_latch = false;
            for (int i = 0; i < k->n; i++) {
                if (!k->latched[i]) continue;
                k->latched[i] = false;
                send(k, i, false);
                paint(k, i);
            }
        }
    }
    int n = k->nev < max ? k->nev : max;
    for (int i = 0; i < n; i++) {
        sc[i] = k->ev_sc[i];
        down[i] = k->ev_down[i];
    }
    if (n < k->nev) memmove(k->ev_sc, k->ev_sc + n, (size_t)(k->nev - n) * sizeof k->ev_sc[0]);
    if (n < k->nev) memmove(k->ev_down, k->ev_down + n, (size_t)(k->nev - n) * sizeof k->ev_down[0]);
    k->nev -= n;
    return n;
}

/* ---------------------------------------------------------------------------
 * A real keyboard: HID usages to scancodes
 * ------------------------------------------------------------------------ */

static const uint16_t HID[0x68] = {
    [0x04] = 0x1E, [0x05] = 0x30, [0x06] = 0x2E, [0x07] = 0x20, [0x08] = 0x12, [0x09] = 0x21, [0x0A] = 0x22,
    [0x0B] = 0x23, [0x0C] = 0x17, [0x0D] = 0x24, [0x0E] = 0x25, [0x0F] = 0x26, [0x10] = 0x32, [0x11] = 0x31,
    [0x12] = 0x18, [0x13] = 0x19, [0x14] = 0x10, [0x15] = 0x13, [0x16] = 0x1F, [0x17] = 0x14, [0x18] = 0x16,
    [0x19] = 0x2F, [0x1A] = 0x11, [0x1B] = 0x2D, [0x1C] = 0x15, [0x1D] = 0x2C,
    [0x1E] = 0x02, [0x1F] = 0x03, [0x20] = 0x04, [0x21] = 0x05, [0x22] = 0x06, [0x23] = 0x07, [0x24] = 0x08,
    [0x25] = 0x09, [0x26] = 0x0A, [0x27] = 0x0B,
    [0x28] = 0x1C, [0x29] = 0x01, [0x2A] = 0x0E, [0x2B] = 0x0F, [0x2C] = 0x39, [0x2D] = 0x0C, [0x2E] = 0x0D,
    [0x2F] = 0x1A, [0x30] = 0x1B, [0x31] = 0x2B, [0x32] = 0x2B, [0x33] = 0x27, [0x34] = 0x28, [0x35] = 0x29,
    [0x36] = 0x33, [0x37] = 0x34, [0x38] = 0x35, [0x39] = 0x3A,
    [0x3A] = 0x3B, [0x3B] = 0x3C, [0x3C] = 0x3D, [0x3D] = 0x3E, [0x3E] = 0x3F, [0x3F] = 0x40, [0x40] = 0x41,
    [0x41] = 0x42, [0x42] = 0x43, [0x43] = 0x44, [0x44] = 0x57, [0x45] = 0x58,
    [0x46] = 0xE037, [0x47] = 0x46, [0x48] = 0xE11D,
    [0x49] = 0xE052, [0x4A] = 0xE047, [0x4B] = 0xE049, [0x4C] = 0xE053, [0x4D] = 0xE04F, [0x4E] = 0xE051,
    [0x4F] = 0xE04D, [0x50] = 0xE04B, [0x51] = 0xE050, [0x52] = 0xE048,
    [0x53] = 0x45, [0x54] = 0xE035, [0x55] = 0x37, [0x56] = 0x4A, [0x57] = 0x4E, [0x58] = 0xE01C,
    [0x59] = 0x4F, [0x5A] = 0x50, [0x5B] = 0x51, [0x5C] = 0x4B, [0x5D] = 0x4C, [0x5E] = 0x4D, [0x5F] = 0x47,
    [0x60] = 0x48, [0x61] = 0x49, [0x62] = 0x52, [0x63] = 0x53, [0x64] = 0x56,
};

uint16_t p3_hid_to_sc(uint8_t usage)
{
    if (usage < sizeof HID / sizeof HID[0]) return HID[usage];
    switch (usage) {
    case 0xE0: return 0x1D;
    case 0xE1: return 0x2A;
    case 0xE2: return 0x38;
    case 0xE4: return 0xE01D;
    case 0xE5: return 0x36;
    case 0xE6: return 0xE038;
    default: return 0;
    }
}

/* ---------------------------------------------------------------------------
 * Names, for the menu's gamepad keys
 * ------------------------------------------------------------------------ */

static const uint16_t PAD_KEYS[] = {
    0x1D, 0x38, 0x39, 0x1C, 0x2A, 0x01, 0x0F, 0xE048, 0xE050, 0xE04B, 0xE04D, 0x3B, 0x3C,
    0x1E, 0x2C, 0x2D, 0x2E, 0x10, 0x11, 0x12, 0x15, 0x19, 0x02, 0x03, 0x31, 0x32,
};

int p3_pad_keys(const uint16_t **list)
{
    *list = PAD_KEYS;
    return (int)(sizeof PAD_KEYS / sizeof PAD_KEYS[0]);
}

const char *p3_sc_name(uint16_t sc)
{
    const kdef_t *rows[ROWS] = { R0, R1, R2, R3, R4, R5 };
    const int counts[ROWS] = { sizeof R0 / sizeof R0[0], sizeof R1 / sizeof R1[0], sizeof R2 / sizeof R2[0],
                               sizeof R3 / sizeof R3[0], sizeof R4 / sizeof R4[0], sizeof R5 / sizeof R5[0] };
    if (sc == 0x39) return "Space";
    for (int r = 0; r < ROWS; r++)
        for (int i = 0; i < counts[r]; i++)
            if (rows[r][i].sc == sc) return rows[r][i].label;
    return "?";
}
