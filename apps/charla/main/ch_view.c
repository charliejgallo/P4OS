/*
 * P4OS - Charla: the conversation on screen.
 *
 * Each message is a row of the list: the person's on the right in the
 * accent colour, the model's across the width on a card. A finished answer
 * is drawn with a little of its Markdown understood: code blocks in a mono
 * font on a darker box, list items with a bullet, the asterisks of bold and
 * the backticks of inline code taken out. The answer being written is one
 * label, as plain text, until it ends. Holding a message copies it.
 */
#include "ch.h"

#include "aos_fonts.h"
#include "aos_mono.h"
#include "aos_text_safe.h"

#define LIVE_PLACEHOLDER "…"

void ch_set_label(lv_obj_t *l, const char *text)
{
    size_t n = strlen(text);
    char *safe = malloc(n * 2 + 16);
    if (!safe) {
        lv_label_set_text(l, text);
        return;
    }
    aos_text_safe(safe, n * 2 + 16, text);
    lv_label_set_text(l, safe);
    free(safe);
}

static void copy_cb(lv_event_t *e)
{
    ch_t *c = lv_event_get_user_data(e);
    int i = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    if (i < 0 || i >= c->nmsg) return;
    aos_ui_clip_set(c->msgs[i].text);
    aos_ui_toast(_("Copiado"), 1200);
}

static void say_cb(lv_event_t *e)
{
    ch_t *c = lv_event_get_user_data(e);
    ch_say(c, (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e)));
}

static lv_obj_t *row_new(ch_t *c, bool right)
{
    lv_obj_t *row = lv_obj_create(c->list);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, right ? LV_FLEX_ALIGN_END : LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    return row;
}

static lv_obj_t *text_label(lv_obj_t *parent, const char *text, const lv_font_t *font, lv_color_t col)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, col, 0);
    lv_obj_set_style_text_line_space(l, 4, 0);
    ch_set_label(l, text);
    return l;
}

/* Whether the mono font draws every character of 'text' (it has ASCII and
 * little more: "≈" or "Ω" in a code block would be boxes). */
static bool mono_ok(const char *text)
{
    const unsigned char *p = (const unsigned char *)text;
    while (*p) {
        uint32_t cp = *p;
        int n = 1;
        if (cp >= 0xF0) { cp &= 0x07; n = 4; }
        else if (cp >= 0xE0) { cp &= 0x0F; n = 3; }
        else if (cp >= 0xC0) { cp &= 0x1F; n = 2; }
        for (int i = 1; i < n && p[i]; i++) cp = (cp << 6) | (p[i] & 0x3F);
        if (cp >= 0x80) {
            lv_font_glyph_dsc_t g;
            if (!lv_font_get_glyph_dsc(&aos_mono_18, &g, cp, 0)) return false;
        }
        for (int i = 0; i < n && *p; i++) p++;
    }
    return true;
}

/* A line of Markdown made plain: "# x" -> "x", "- x" / "* x" -> "• x",
 * "**", "__" and "`" out. Appends to 'o'. */
static int md_line(char *o, const char *s, int n)
{
    int w = 0, i = 0;
    while (i < n && s[i] == '#') i++;
    if (i > 0 && i < n && s[i] == ' ') i++;
    else i = 0;
    int ind = 0;
    while (i + ind < n && s[i + ind] == ' ') ind++;
    if (i + ind + 1 < n && (s[i + ind] == '-' || s[i + ind] == '*' || s[i + ind] == '+') && s[i + ind + 1] == ' ') {
        for (int k = 0; k < ind; k++) o[w++] = ' ';
        memcpy(o + w, "• ", 4);                         /* U+2022 and a space */
        w += 4;
        i += ind + 2;
    }
    for (; i < n; i++) {
        if ((s[i] == '*' || s[i] == '_') && i + 1 < n && s[i + 1] == s[i]) {
            i++;
            continue;
        }
        if (s[i] == '`') continue;
        o[w++] = s[i];
    }
    return w;
}

static void add_answer(ch_t *c, lv_obj_t *bubble, const char *text)
{
    int n = (int)strlen(text);
    char *seg = malloc(n * 2 + 16);
    if (!seg) return;
    int sl = 0;
    bool code = false;
    const char *p = text, *end = text + n;
    while (p <= end) {
        const char *nl = memchr(p, '\n', end - p);
        const char *le = nl ? nl : end;
        int ll = (int)(le - p);
        if (ll >= 3 && !memcmp(p, "```", 3)) {
            /* a fence: what was gathered goes out as its own block */
            while (sl && seg[sl - 1] == '\n') sl--;
            int st = 0;
            while (st < sl && seg[st] == '\n') st++;
            if (sl > st) {
                seg[sl] = 0;
                memmove(seg, seg + st, sl - st + 1);
                sl -= st;
                if (code) {
                    lv_obj_t *box = lv_obj_create(bubble);
                    lv_obj_remove_style_all(box);
                    lv_obj_set_size(box, LV_PCT(100), LV_SIZE_CONTENT);
                    lv_obj_set_style_bg_color(box, lv_color_hex(0x0E0E10), 0);
                    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
                    lv_obj_set_style_radius(box, 10, 0);
                    lv_obj_set_style_pad_all(box, 12, 0);
                    lv_obj_remove_flag(box, LV_OBJ_FLAG_CLICKABLE);
                    lv_obj_add_flag(box, LV_OBJ_FLAG_EVENT_BUBBLE);
                    lv_obj_t *l = text_label(box, seg, mono_ok(seg) ? &aos_mono_18 : aos_font_caption,
                                             lv_color_hex(0xC8E1FF));
                    lv_obj_add_flag(l, LV_OBJ_FLAG_EVENT_BUBBLE);
                } else {
                    lv_obj_t *l = text_label(bubble, seg, aos_font_small, AOS_C_TEXT);
                    lv_obj_add_flag(l, LV_OBJ_FLAG_EVENT_BUBBLE);
                }
            }
            sl = 0;
            code = !code;
        } else {
            if (code) {
                memcpy(seg + sl, p, ll);
                sl += ll;
            } else {
                sl += md_line(seg + sl, p, ll);
            }
            seg[sl++] = '\n';
        }
        if (!nl) break;
        p = nl + 1;
    }
    while (sl && seg[sl - 1] == '\n') sl--;
    int st = 0;
    while (st < sl && seg[st] == '\n') st++;
    if (sl > st) {
        seg[sl] = 0;
        lv_obj_t *l = text_label(bubble, seg + st, code && mono_ok(seg + st) ? &aos_mono_18 : aos_font_small,
                                 AOS_C_TEXT);
        lv_obj_add_flag(l, LV_OBJ_FLAG_EVENT_BUBBLE);
    }
    free(seg);
}

static lv_obj_t *bubble_new(ch_t *c, char role)
{
    lv_obj_t *row = row_new(c, role == 'u');
    lv_obj_t *b = lv_obj_create(row);
    lv_obj_remove_style_all(b);
    lv_obj_set_style_radius(b, 20, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(b, 18, 0);
    lv_obj_set_style_pad_ver(b, 12, 0);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    if (role == 'u') {
        lv_obj_set_style_bg_color(b, AOS_C_ACCENT, 0);
        lv_obj_set_size(b, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_style_max_width(b, LV_PCT(84), 0);
    } else {
        lv_obj_set_style_bg_color(b, AOS_C_CARD, 0);
        lv_obj_set_size(b, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(b, 10, 0);
    }
    return b;
}

lv_obj_t *ch_view_add(ch_t *c, char role, const char *text)
{
    lv_obj_t *b = bubble_new(c, role);
    if (role == 'u') {
        lv_obj_t *l = lv_label_create(b);
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_font(l, aos_font_small, 0);
        lv_obj_set_style_text_color(l, lv_color_white(), 0);
        /* the label carries the width: content up to the bubble's most */
        lv_obj_set_width(l, LV_SIZE_CONTENT);
        lv_obj_set_style_max_width(l, lv_obj_get_content_width(c->list) * 84 / 100 - 36, 0);
        ch_set_label(l, text);
        lv_obj_add_flag(l, LV_OBJ_FLAG_EVENT_BUBBLE);
    } else {
        add_answer(c, b, text);
    }
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_user_data(b, (void *)(intptr_t)(c->nmsg - 1));
    lv_obj_add_event_cb(b, copy_cb, LV_EVENT_LONG_PRESSED, c);
    if (role == 'a') lv_obj_add_event_cb(b, say_cb, LV_EVENT_SHORT_CLICKED, c);
    return b;
}

void ch_view_rebuild(ch_t *c)
{
    lv_obj_clean(c->list);
    c->live_lbl = NULL;
    if (!c->nmsg) {
        lv_obj_t *row = row_new(c, false);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_top(row, 80, 0);
        lv_obj_t *l = lv_label_create(row);
        lv_obj_set_width(l, LV_PCT(80));
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_color(l, AOS_C_DIM, 0);
        lv_obj_set_style_text_font(l, aos_font_small, 0);
        ch_svc_t *s = ch_svc_by_id(c, c->active);
        lv_label_set_text(l, s ? _("Escribí abajo para empezar una conversación.")
                                : _("Para empezar, agregá un servicio en Ajustes: OpenAI, Anthropic, OpenRouter, "
                                    "Groq, Gemini o un servidor en tu red como Ollama o LM Studio."));
        return;
    }
    for (int i = 0; i < c->nmsg; i++) {
        /* user data of the bubble is its message's index */
        int keep = c->nmsg;
        c->nmsg = i + 1;
        ch_view_add(c, c->msgs[i].role, c->msgs[i].text);
        c->nmsg = keep;
    }
    ch_view_bottom(c);
}

void ch_view_live(ch_t *c, const char *text)
{
    if (!c->live_lbl) {
        lv_obj_t *b = bubble_new(c, 'a');
        c->live_lbl = text_label(b, LIVE_PLACEHOLDER, aos_font_small, AOS_C_TEXT);
    }
    ch_set_label(c->live_lbl, text && text[0] ? text : LIVE_PLACEHOLDER);
}

void ch_view_error(ch_t *c, const char *text)
{
    lv_obj_t *row = row_new(c, false);
    lv_obj_t *l = text_label(row, text, aos_font_caption, AOS_C_RED);
    lv_obj_set_style_pad_hor(l, 12, 0);
}

void ch_view_bottom(ch_t *c)
{
    lv_obj_update_layout(c->list);
    int32_t below = lv_obj_get_scroll_bottom(c->list);
    if (below > 0) lv_obj_scroll_by(c->list, 0, -below, LV_ANIM_OFF);
}
