/*
 * P4OS - Celulares: the Consola tab, an interactive shell (cel.h).
 *
 * "shell:" with no command is the phone's shell on a pty: it echoes what
 * is typed, edits the line itself and colours with escape sequences. The
 * text that comes back goes through a small terminal of its own: escape
 * sequences dropped, backspace and a lone carriage return obeyed, the last
 * 24 KB kept. Typing is by line on the screen's keyboard (Enter sends it)
 * or key by key from a USB keyboard while the screen's one is down, so
 * Ctrl-C, Tab and the arrows reach the shell; buttons send those too.
 */
#include "cel.h"

#include "aos_i18n.h"
#include "aos_mono.h"
#include "aos_sys_glyphs.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEXT_CAP (24 * 1024)

static struct {
    int stream;
    char *text;             /* PSRAM */
    int len;
    bool dirty, ended, cr;
    int esc;                /* 0 none, 1 after ESC, 2 CSI, 3 OSC, 4 OSC after ESC */
    lv_obj_t *box, *lbl, *ta, *kb, *kb_btn;
    char hist[12][120];
    int nhist, hpos;
} S = { .stream = -1 };

static void put(char c)
{
    if (!S.text) return;
    if (S.len >= TEXT_CAP - 8) {
        /* keep the newer half, from a line's start */
        int cut = S.len / 2;
        while (cut < S.len && S.text[cut] != '\n') cut++;
        if (cut < S.len) cut++;
        memmove(S.text, S.text + cut, S.len - cut);
        S.len -= cut;
    }
    S.text[S.len++] = c;
    S.text[S.len] = 0;
}

static void line_start(void)
{
    while (S.len > 0 && S.text[S.len - 1] != '\n') S.len--;
    if (S.text) S.text[S.len] = 0;
}

static void feed(const char *b, int n)
{
    for (int i = 0; i < n; i++) {
        unsigned char c = (unsigned char)b[i];
        if (S.esc == 1) {
            S.esc = c == '[' ? 2 : c == ']' ? 3 : 0;
            continue;
        }
        if (S.esc == 2) {
            if (c >= 0x40 && c <= 0x7E) S.esc = 0;
            continue;
        }
        if (S.esc == 3) {
            if (c == 7) S.esc = 0;
            else if (c == 0x1b) S.esc = 4;
            continue;
        }
        if (S.esc == 4) {
            S.esc = 0;
            continue;
        }
        if (S.cr) {
            S.cr = false;
            if (c != '\n') line_start();
        }
        if (c == 0x1b) S.esc = 1;
        else if (c == '\r') S.cr = true;
        else if (c == '\n') put('\n');
        else if (c == '\b') {
            /* one character back, a whole UTF-8 one */
            while (S.len > 0 && S.text[S.len - 1] != '\n') {
                unsigned char d = (unsigned char)S.text[--S.len];
                if ((d & 0xC0) != 0x80) break;
            }
            if (S.text) S.text[S.len] = 0;
        } else if (c == '\t') {
            for (int k = 0; k < 4; k++) put(' ');
        } else if (c >= 0x20 || c >= 0x80) put((char)c);
    }
    S.dirty = true;
}

static void open_shell(void)
{
    if (!S.text) S.text = heap_caps_malloc(TEXT_CAP, MALLOC_CAP_SPIRAM);
    if (!S.text) return;
    if (!S.len) S.text[0] = 0;
    S.stream = cel_open("shell:", 128 * 1024, 8 * 1024);
    S.ended = S.stream < 0;
    S.esc = 0;
    S.cr = false;
}

void cel_shell_stop(void)
{
    if (S.stream >= 0) cel_close(S.stream);
    S.stream = -1;
}

void cel_shell_free(void)
{
    cel_shell_stop();
    free(S.text);
    S.text = NULL;
    S.len = 0;
    S.box = S.lbl = S.ta = S.kb = NULL;
}

bool cel_shell_send(const char *text)
{
    if (S.stream < 0) open_shell();
    if (S.stream < 0) return false;
    int n = (int)strlen(text);
    return cel_write(S.stream, text, n, 300) == n;
}

void cel_shell_pump(void)
{
    if (S.stream < 0) return;
    static char buf[4096];
    for (int round = 0; round < 8; round++) {
        int n = cel_read(S.stream, buf, sizeof buf, 0);
        if (n < 0) {
            cel_close(S.stream);
            S.stream = -1;
            S.ended = true;
            const char *t = _("\n[la sesión terminó]\n");
            feed(t, (int)strlen(t));
            return;
        }
        if (n == 0) return;
        feed(buf, n);
    }
}

void cel_shell_refresh(void)
{
    if (!S.lbl || !S.dirty) return;
    S.dirty = false;
    bool at_end = lv_obj_get_scroll_bottom(S.box) < 40;
    lv_label_set_text(S.lbl, S.text ? S.text : "");
    if (at_end) {
        lv_obj_update_layout(S.box);
        lv_obj_scroll_to_y(S.box, LV_COORD_MAX, LV_ANIM_OFF);
    }
}

/* ---- typing ---- */

static void send_bytes(const char *b)
{
    if (S.stream < 0 && cel_adb_state() == CEL_ONLINE) open_shell();
    if (S.stream >= 0) cel_write(S.stream, b, (int)strlen(b), 300);
}

static void send_line(void)
{
    if (!S.ta) return;
    const char *t = lv_textarea_get_text(S.ta);
    char line[260];
    snprintf(line, sizeof line, "%s\n", t);
    if (t[0]) {
        if (S.nhist == 12) {
            memmove(S.hist[0], S.hist[1], sizeof S.hist[0] * 11);
            S.nhist--;
        }
        snprintf(S.hist[S.nhist++], sizeof S.hist[0], "%s", t);
    }
    S.hpos = S.nhist;
    send_bytes(line);
    lv_textarea_set_text(S.ta, "");
}

static void kb_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) == LV_EVENT_READY) send_line();
}

static void send_cb(lv_event_t *e)
{
    (void)e;
    send_line();
}

static void set_kb(bool on)
{
    if (!S.kb) return;
    if (on) lv_obj_remove_flag(S.kb, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(S.kb, LV_OBJ_FLAG_HIDDEN);
    if (S.kb_btn) {
        if (on) lv_obj_add_state(S.kb_btn, LV_STATE_CHECKED);
        else lv_obj_remove_state(S.kb_btn, LV_STATE_CHECKED);
    }
    /* the terminal takes what the keyboard leaves, and keeps its end in view */
    lv_obj_update_layout(lv_obj_get_parent(S.box));
    lv_obj_scroll_to_y(S.box, LV_COORD_MAX, LV_ANIM_OFF);
    S.dirty = true;
}

static void kb_toggle_cb(lv_event_t *e)
{
    (void)e;
    set_kb(lv_obj_has_flag(S.kb, LV_OBJ_FLAG_HIDDEN));
}

static void key_cb(lv_event_t *e)
{
    const char *seq = lv_event_get_user_data(e);
    if (!strcmp(seq, "up") || !strcmp(seq, "down")) {
        /* history of this screen's lines, in the field */
        if (!S.ta || !S.nhist) return;
        if (seq[0] == 'u' && S.hpos > 0) S.hpos--;
        else if (seq[0] == 'd' && S.hpos < S.nhist) S.hpos++;
        lv_textarea_set_text(S.ta, S.hpos < S.nhist ? S.hist[S.hpos] : "");
        return;
    }
    send_bytes(seq);
}

static void again_cb(lv_event_t *e)
{
    (void)e;
    if (S.stream < 0 && cel_adb_state() == CEL_ONLINE) open_shell();
}

/* a USB keyboard, key by key, while the screen's keyboard is down */
static bool hw_key(uint32_t key, uint8_t mods)
{
    if (S.kb && !lv_obj_has_flag(S.kb, LV_OBJ_FLAG_HIDDEN)) return false;
    char b[8] = { 0 };
    bool ctrl = mods & 0x11;
    switch (key) {
    case AOS_KEY_ENTER: strcpy(b, "\n"); break;
    case AOS_KEY_BACKSPACE: b[0] = 0x7f; break;
    case AOS_KEY_DEL: strcpy(b, "\x1b[3~"); break;
    case AOS_KEY_NEXT: b[0] = '\t'; break;
    case AOS_KEY_ESC: b[0] = 0x1b; break;
    case AOS_KEY_UP: strcpy(b, "\x1b[A"); break;
    case AOS_KEY_DOWN: strcpy(b, "\x1b[B"); break;
    case AOS_KEY_RIGHT: strcpy(b, "\x1b[C"); break;
    case AOS_KEY_LEFT: strcpy(b, "\x1b[D"); break;
    case AOS_KEY_HOME: strcpy(b, "\x1b[H"); break;
    case AOS_KEY_END: strcpy(b, "\x1b[F"); break;
    default:
        if (key >= AOS_KEY_CONSUMER) return false;
        if (ctrl && ((key >= 'a' && key <= 'z') || (key >= 'A' && key <= 'Z'))) {
            b[0] = (char)(key & 0x1f);
        } else if (key < 0x80) {
            b[0] = (char)key;
        } else if (key < 0x800) {
            b[0] = (char)(0xC0 | key >> 6);
            b[1] = (char)(0x80 | (key & 0x3F));
        } else if (key < 0x10000) {
            b[0] = (char)(0xE0 | key >> 12);
            b[1] = (char)(0x80 | ((key >> 6) & 0x3F));
            b[2] = (char)(0x80 | (key & 0x3F));
        } else return false;
    }
    send_bytes(b);
    return true;
}

static lv_obj_t *small_btn(lv_obj_t *parent, const char *text, const char *seq)
{
    lv_obj_t *b = cel_btn(parent, NULL, text, key_cb, (void *)seq);
    lv_obj_set_height(b, 64);
    lv_obj_set_style_pad_hor(b, 14, 0);
    return b;
}

void cel_shell_build(lv_obj_t *p)
{
    if (S.stream < 0 && !S.ended && cel_adb_state() == CEL_ONLINE) open_shell();

    lv_obj_t *col = lv_obj_create(p);
    lv_obj_remove_style_all(col);
    lv_obj_set_size(col, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 8, 0);
    lv_obj_remove_flag(col, LV_OBJ_FLAG_SCROLLABLE);

    S.box = lv_obj_create(col);
    lv_obj_remove_style_all(S.box);
    lv_obj_set_width(S.box, LV_PCT(100));
    lv_obj_set_flex_grow(S.box, 1);
    lv_obj_set_style_bg_color(S.box, lv_color_hex(0x05070A), 0);
    lv_obj_set_style_bg_opa(S.box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(S.box, 16, 0);
    lv_obj_set_style_pad_all(S.box, 12, 0);
    lv_obj_set_scroll_dir(S.box, LV_DIR_VER);
    lv_obj_add_flag(S.box, LV_OBJ_FLAG_CLICKABLE);
    cel_forget_on_delete(S.box, &S.box);
    S.lbl = lv_label_create(S.box);
    lv_obj_set_width(S.lbl, LV_PCT(100));
    lv_obj_set_style_text_font(S.lbl, &aos_mono_18, 0);
    lv_obj_set_style_text_color(S.lbl, lv_color_hex(0xD7DAE0), 0);
    lv_label_set_long_mode(S.lbl, LV_LABEL_LONG_MODE_WRAP);
    lv_label_set_text(S.lbl, "");
    cel_forget_on_delete(S.lbl, &S.lbl);

    /* the line and its buttons */
    lv_obj_t *row = lv_obj_create(col);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_PCT(100), 72);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, 8, 0);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    S.ta = lv_textarea_create(row);
    lv_textarea_set_one_line(S.ta, true);
    lv_textarea_set_placeholder_text(S.ta, _("un comando, y Enter"));
    lv_obj_set_height(S.ta, 72);
    lv_obj_set_flex_grow(S.ta, 1);
    lv_obj_set_style_text_font(S.ta, &aos_mono_22, 0);
    lv_obj_set_style_bg_color(S.ta, AOS_C_CARD, 0);
    lv_obj_set_style_text_color(S.ta, AOS_C_TEXT, 0);
    lv_obj_set_style_border_width(S.ta, 0, 0);
    lv_obj_set_style_radius(S.ta, 20, 0);
    lv_obj_set_style_pad_all(S.ta, 20, 0);
    cel_forget_on_delete(S.ta, &S.ta);
    cel_btn(row, AOS_SYM_SEND, NULL, send_cb, NULL);
    S.kb_btn = cel_btn(row, AOS_SYM_KEYBOARD, NULL, kb_toggle_cb, NULL);
    cel_forget_on_delete(S.kb_btn, &S.kb_btn);

    lv_obj_t *keys = lv_obj_create(col);
    lv_obj_remove_style_all(keys);
    lv_obj_set_size(keys, LV_PCT(100), 64);
    lv_obj_set_flex_flow(keys, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(keys, 8, 0);
    lv_obj_set_scroll_dir(keys, LV_DIR_HOR);
    small_btn(keys, "Ctrl-C", "\x03");
    small_btn(keys, "Ctrl-D", "\x04");
    small_btn(keys, "Tab", "\t");
    small_btn(keys, "Esc", "\x1b");
    lv_obj_t *u = small_btn(keys, NULL, "up");
    aos_label(u, AOS_SYM_CHEVRON_UP, &aos_sym_28, AOS_C_TEXT);
    lv_obj_t *d = small_btn(keys, NULL, "down");
    aos_label(d, AOS_SYM_CHEVRON_DOWN, &aos_sym_28, AOS_C_TEXT);
    lv_obj_t *ag = cel_btn(keys, AOS_SYM_RESTART, _("Otra sesión"), again_cb, NULL);
    lv_obj_set_height(ag, 64);

    /* the keyboard of the screen, at the bottom when it is up */
    S.kb = lv_keyboard_create(col);
    lv_obj_set_size(S.kb, LV_PCT(100), CEL_UI.land ? CEL_UI.ch / 2 : CEL_UI.ch * 2 / 5);
    aos_keyboard_style(S.kb, aos_font_body);
    lv_keyboard_set_textarea(S.kb, S.ta);
    lv_obj_add_event_cb(S.kb, kb_cb, LV_EVENT_READY, NULL);
    cel_forget_on_delete(S.kb, &S.kb);
    lv_obj_add_flag(S.kb, LV_OBJ_FLAG_HIDDEN);

    aos_ui_hwkbd_handler(hw_key);
    S.dirty = true;
    cel_shell_refresh();
}

void cel_shell_web_text(char **out, int *len)
{
    *out = NULL;
    *len = 0;
    if (!S.text || !S.len) return;
    int n = S.len < AOS_LIVE_BLOB_MAX - 64 ? S.len : AOS_LIVE_BLOB_MAX - 64;
    char *b = malloc(n + 1);
    if (!b) return;
    memcpy(b, S.text + S.len - n, n);
    b[n] = 0;
    *out = b;
    *len = n;
}
