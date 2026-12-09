/*
 * P4OS - ScummVM: the keyboard on the screen.
 *
 * What the old games ask of a keyboard: letters and numbers for Sierra's
 * parser and for a saved game's name, Enter, Esc, the arrows and the
 * function keys (F5 is the LucasArts games' own menu). Three pages:
 * letters, numbers and signs, and the special keys. Each key goes to the
 * game as ScummVM's key code (ASCII for what prints, its own codes for the
 * rest) through the callback.
 */
#include "svm.h"

#include "aos_theme.h"

#include <stdio.h>
#include <string.h>

/* ScummVM's key codes (common/keyboard.h) for what is not plain ASCII */
enum {
    K_BACKSPACE = 8, K_TAB = 9, K_RETURN = 13, K_ESCAPE = 27,
    K_UP = 273, K_DOWN = 274, K_RIGHT = 275, K_LEFT = 276, K_F1 = 282,
};

typedef struct {
    lv_obj_t *bm;
    int page;
    bool shift;
    svm_kb_key_cb cb;
    void *arg;
} kb_t;

#define S_ABC "abc"
#define S_123 "123"
#define S_FN  "Fn"
#define S_ESC "Esc"
#define S_TAB "Tab"

static const char *const MAP_LOWER[] = {
    "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "\n",
    "a", "s", "d", "f", "g", "h", "j", "k", "l", LV_SYMBOL_BACKSPACE, "\n",
    LV_SYMBOL_UP, "z", "x", "c", "v", "b", "n", "m", ",", ".", "\n",
    S_123, S_ESC, " ", LV_SYMBOL_NEW_LINE, S_FN, ""
};
static const char *const MAP_UPPER[] = {
    "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "\n",
    "A", "S", "D", "F", "G", "H", "J", "K", "L", LV_SYMBOL_BACKSPACE, "\n",
    LV_SYMBOL_UP, "Z", "X", "C", "V", "B", "N", "M", ",", ".", "\n",
    S_123, S_ESC, " ", LV_SYMBOL_NEW_LINE, S_FN, ""
};
static const char *const MAP_NUM[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
    "-", "/", ":", ";", "(", ")", "&", "@", "\"", LV_SYMBOL_BACKSPACE, "\n",
    "+", "=", "*", "#", "'", "?", "!", "<", ">", "_", "\n",
    S_ABC, S_ESC, " ", LV_SYMBOL_NEW_LINE, S_FN, ""
};
static const char *const MAP_FN[] = {
    "F1", "F2", "F3", "F4", "F5", "\n",
    "F6", "F7", "F8", "F9", "F10", "\n",
    S_TAB, LV_SYMBOL_LEFT, LV_SYMBOL_UP " ", LV_SYMBOL_DOWN, LV_SYMBOL_RIGHT, "\n",
    S_ABC, S_ESC, " ", LV_SYMBOL_NEW_LINE, S_123, ""
};

/* the space bar wide, the rest even */
static void widths(lv_obj_t *bm, const char *const *map)
{
    int i = 0;
    for (int k = 0; map[k][0]; k++) {
        if (!strcmp(map[k], "\n")) continue;
        lv_buttonmatrix_set_button_width(bm, (uint32_t)i, !strcmp(map[k], " ") ? 5 : 1);
        i++;
    }
}

static void set_page(kb_t *k)
{
    const char *const *m = k->page == 1 ? MAP_NUM : k->page == 2 ? MAP_FN : k->shift ? MAP_UPPER : MAP_LOWER;
    lv_buttonmatrix_set_map(k->bm, m);
    widths(k->bm, m);
}

static void send(kb_t *k, uint16_t key, uint16_t ascii, uint8_t mods)
{
    if (k->cb) k->cb(k->arg, key, ascii, mods);
}

static void kb_cb(lv_event_t *e)
{
    kb_t *k = lv_event_get_user_data(e);
    uint32_t id = lv_buttonmatrix_get_selected_button(k->bm);
    if (id == LV_BUTTONMATRIX_BUTTON_NONE) return;
    const char *t = lv_buttonmatrix_get_button_text(k->bm, id);
    if (!t) return;
    if (!strcmp(t, S_ABC)) { k->page = 0; set_page(k); return; }
    if (!strcmp(t, S_123)) { k->page = 1; set_page(k); return; }
    if (!strcmp(t, S_FN)) { k->page = 2; set_page(k); return; }
    if (k->page == 0 && !strcmp(t, LV_SYMBOL_UP)) { k->shift = !k->shift; set_page(k); return; }
    if (!strcmp(t, LV_SYMBOL_BACKSPACE)) { send(k, K_BACKSPACE, 8, 0); return; }
    if (!strcmp(t, LV_SYMBOL_NEW_LINE)) { send(k, K_RETURN, 13, 0); return; }
    if (!strcmp(t, S_ESC)) { send(k, K_ESCAPE, 27, 0); return; }
    if (!strcmp(t, S_TAB)) { send(k, K_TAB, 9, 0); return; }
    if (!strcmp(t, LV_SYMBOL_LEFT)) { send(k, K_LEFT, 0, 0); return; }
    if (!strcmp(t, LV_SYMBOL_RIGHT)) { send(k, K_RIGHT, 0, 0); return; }
    if (!strcmp(t, LV_SYMBOL_UP " ")) { send(k, K_UP, 0, 0); return; }
    if (!strcmp(t, LV_SYMBOL_DOWN)) { send(k, K_DOWN, 0, 0); return; }
    if (t[0] == 'F' && t[1] >= '1' && t[1] <= '9') {
        int n = t[1] - '0';
        if (t[2] == '0') n = 10;
        send(k, (uint16_t)(K_F1 + n - 1), 0, 0);
        return;
    }
    unsigned char c = (unsigned char)t[0];
    if (!c || t[1]) return;
    if (c >= 'A' && c <= 'Z') {
        send(k, (uint16_t)(c - 'A' + 'a'), c, SVM_MOD_SHIFT);
        if (k->shift) {
            k->shift = false;
            set_page(k);
        }
        return;
    }
    send(k, c, c, 0);
}

static void kb_free(lv_event_t *e)
{
    lv_free(lv_event_get_user_data(e));
}

lv_obj_t *svm_kb_create(lv_obj_t *parent, int w, int h, svm_kb_key_cb cb, void *arg)
{
    kb_t *k = lv_malloc_zeroed(sizeof *k);
    if (!k) return NULL;
    k->cb = cb;
    k->arg = arg;
    k->bm = lv_buttonmatrix_create(parent);
    lv_obj_set_size(k->bm, w, h);
    lv_obj_set_style_bg_color(k->bm, lv_color_hex(0x14141C), 0);
    lv_obj_set_style_bg_opa(k->bm, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(k->bm, 0, 0);
    lv_obj_set_style_radius(k->bm, 0, 0);
    lv_obj_set_style_pad_all(k->bm, 8, 0);
    lv_obj_set_style_pad_gap(k->bm, 8, 0);
    lv_obj_set_style_bg_color(k->bm, lv_color_hex(0x3A3A48), LV_PART_ITEMS);
    lv_obj_set_style_bg_color(k->bm, lv_color_hex(0x6A6A80), LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_set_style_text_color(k->bm, lv_color_hex(0xFFFFFF), LV_PART_ITEMS);
    lv_obj_set_style_text_font(k->bm, aos_font_small, LV_PART_ITEMS);
    lv_obj_set_style_radius(k->bm, 10, LV_PART_ITEMS);
    lv_obj_set_style_shadow_width(k->bm, 0, LV_PART_ITEMS);
    lv_obj_set_style_border_width(k->bm, 0, LV_PART_ITEMS);
    set_page(k);
    lv_obj_add_event_cb(k->bm, kb_cb, LV_EVENT_VALUE_CHANGED, k);
    lv_obj_add_event_cb(k->bm, kb_free, LV_EVENT_DELETE, k);
    return k->bm;
}
