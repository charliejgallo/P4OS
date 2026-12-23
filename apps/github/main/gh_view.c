/*
 * P4OS - GitHub client: a text by lines (gh_view.h).
 *
 * The scrolling is LVGL's own: an empty child as large as the whole text
 * tells it how far there is to go, and the text is drawn by hand from the
 * scroll's position. Heights past what LVGL's coordinates hold (about 16
 * million pixels at 29 a line) are never reached: gh_lines.c stops at
 * 60000 lines.
 *
 * The font is of fixed width, so a column is a multiplication and a line
 * is drawn from its first visible letter to its last.
 */
#include "gh_view.h"

#include "aos_fonts.h"
#include "aos_theme.h"

#include <stdio.h>

LV_FONT_DECLARE(aos_mono_18);
LV_FONT_DECLARE(aos_mono_22);
typedef struct {
    gh_lines_t *l;
    bool        own;
    ghv_opt_t   o;
    lv_obj_t   *size;
    const lv_font_t *f;
    int32_t     lh, cw, gutter, pad;
    int         mark;
} ghv_t;

static const uint32_t COL[GH_C_KINDS] = {
    [GH_C_PLAIN] = 0xD8D8DE, [GH_C_KEY] = 0xFF7AB2, [GH_C_STR] = 0xFC8D76, [GH_C_NUM] = 0xD9C97C,
    [GH_C_COMMENT] = 0x7F8C98, [GH_C_NAME] = 0x6BDFFF, [GH_C_TAG] = 0xB281EB,
};

static void rect(lv_layer_t *ly, int32_t x1, int32_t y1, int32_t x2, int32_t y2, uint32_t c, lv_opa_t opa)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(c);
    d.bg_opa = opa;
    lv_area_t a = { x1, y1, x2, y2 };
    lv_draw_rect(ly, &d, &a);
}

static void put(lv_layer_t *ly, const ghv_t *v, int32_t x, int32_t y, const char *s, uint32_t c)
{
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.font = v->f;
    d.color = lv_color_hex(c);
    d.text = s;
    d.text_local = 1;
    d.flag = LV_TEXT_FLAG_EXPAND;
    lv_area_t a = { x, y, x + 4000, y + v->lh };
    lv_draw_label(ly, &d, &a);
}

/* Bytes [a, b) of the line, which start at column 'col' (tabs already take
 * their place): only what falls between the columns [from, to) */
static int stretch(lv_layer_t *ly, const ghv_t *v, const char *s, int a, int b, int col, int from, int to, int32_t x0, int32_t y, uint32_t c)
{
    char t[400];
    int n = 0, start = -1;
    for (int i = a; i < b;) {
        int k = 1;
        while (i + k < b && ((unsigned char)s[i + k] & 0xC0) == 0x80) k++;
        int wide = s[i] == '\t' ? 4 - col % 4 : 1;
        if (col >= from && col < to && k <= 4) {
            if (start < 0) start = col;
            if (n + 8 > (int)sizeof t) {
                t[n] = '\0';
                put(ly, v, x0 + start * v->cw, y, t, c);
                n = 0;
                start = col;
            }
            if (s[i] == '\t') {
                for (int j = 0; j < wide; j++) t[n++] = ' ';
            } else if ((unsigned char)s[i] < ' ' || s[i] == 0x7F) {
                t[n++] = '.';
            } else if (k == 1 && (unsigned char)s[i] >= 0x80) {
                t[n++] = '?';                   /* a byte that is not UTF-8 */
            } else {
                memcpy(t + n, s + i, (size_t)k);
                n += k;
            }
        }
        col += wide;
        i += k;
    }
    if (n) {
        t[n] = '\0';
        put(ly, v, x0 + start * v->cw, y, t, c);
    }
    return col;
}

static void draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_current_target(e);
    ghv_t *v = lv_event_get_user_data(e);
    lv_layer_t *ly = lv_event_get_layer(e);
    lv_area_t c;
    lv_obj_get_coords(o, &c);
    int32_t sx = lv_obj_get_scroll_x(o), sy = lv_obj_get_scroll_y(o);
    const lv_area_t *clip = &ly->_clip_area;
    int32_t y0 = c.y1 + v->pad - sy;
    int first = (int)((clip->y1 - y0) / v->lh), last = (int)((clip->y2 - y0) / v->lh);
    if (first < 0) first = 0;
    if (last >= v->l->n) last = v->l->n - 1;
    int32_t x0 = c.x1 + v->gutter + 10 - sx;
    int from = (int)((sx - 10) / v->cw) - 1, to = (int)((sx + lv_area_get_width(&c) - v->gutter) / v->cw) + 1;
    if (from < 0) from = 0;

    lv_area_t text = c, keep = *clip;
    text.x1 += v->gutter;
    lv_area_t in = { LV_MAX(keep.x1, text.x1), LV_MAX(keep.y1, text.y1), LV_MIN(keep.x2, text.x2), LV_MIN(keep.y2, text.y2) };
    bool seen = in.x1 <= in.x2 && in.y1 <= in.y2;
    for (int i = first; i <= last; i++) {
        const gh_line_t *n = &v->l->ln[i];
        int32_t y = y0 + i * v->lh;
        uint32_t bg = 0;
        lv_opa_t op = LV_OPA_COVER;
        switch (n->type) {
        case GH_LN_ADD: bg = 0x12361F; break;
        case GH_LN_DEL: bg = 0x43191B; break;
        case GH_LN_HUNK: bg = 0x15273F; break;
        case GH_LN_ERR: bg = 0x5A1A1C; break;
        case GH_LN_WARN: bg = 0x4A3A10; break;
        case GH_LN_GROUP: bg = 0x232326; break;
        default: op = LV_OPA_TRANSP; break;
        }
        if (op) rect(ly, c.x1, y, c.x2, y + v->lh - 1, bg, op);
        if (i == v->mark) rect(ly, c.x1, y, c.x1 + 5, y + v->lh - 1, 0xFF9F0A, LV_OPA_COVER);
        if (!seen) continue;
        const char *s = v->l->text + n->off;
        ly->_clip_area = in;
        uint32_t plain = n->type == GH_LN_HUNK ? 0x7FB2F0 : n->type == GH_LN_NOTE ? 0x7F8C98 : n->type == GH_LN_ERR ? 0xFFD7D5 :
                         n->type == GH_LN_WARN ? 0xFFE9A8 : COL[GH_C_PLAIN];
        int at = 0, col = 0, nk = 0;
        gh_tok_t k[96];
        if (v->l->lang && n->len <= 2000 && n->type <= GH_LN_DEL) gh_hl_line(v->l->lang, n->st, s, n->len, k, 96, &nk);
        for (int j = 0; j < nk && col < to; j++) {
            if (k[j].start > at) col = stretch(ly, v, s, at, k[j].start, col, from, to, x0, y, plain);
            col = stretch(ly, v, s, k[j].start, k[j].start + k[j].len, col, from, to, x0, y, COL[k[j].c]);
            at = k[j].start + k[j].len;
        }
        if (at < (int)n->len && col < to) stretch(ly, v, s, at, (int)n->len, col, from, to, x0, y, plain);
        ly->_clip_area = keep;
    }
    if (!v->gutter) return;
    rect(ly, c.x1 + v->gutter - 2, clip->y1, c.x1 + v->gutter - 1, clip->y2, 0x2C2C2E, LV_OPA_COVER);
    for (int i = first; i <= last; i++) {
        const gh_line_t *n = &v->l->ln[i];
        int no = n->b ? (int)n->b : (int)n->a;
        if (!no) continue;
        char t[16];
        snprintf(t, sizeof t, "%d", no);
        int32_t x = c.x1 + v->gutter - 10 - (int32_t)strlen(t) * v->cw;
        put(ly, v, x, y0 + i * v->lh, t, n->type == GH_LN_ADD ? 0x4F9A66 : n->type == GH_LN_DEL ? 0xA65A5C : 0x5C5C62);
        if (n->type == GH_LN_ADD || n->type == GH_LN_DEL)
            put(ly, v, c.x1 + 6, y0 + i * v->lh, n->type == GH_LN_ADD ? "+" : "-", n->type == GH_LN_ADD ? 0x30D158 : 0xFF453A);
    }
}

static void scrolled(lv_event_t *e)
{
    lv_obj_invalidate(lv_event_get_current_target(e));      /* the gutter stays while the text moves */
}

static void gone(lv_event_t *e)
{
    ghv_t *v = lv_event_get_user_data(e);
    if (v->own) gh_lines_free(v->l);
    gh_free(v);
}

lv_obj_t *ghv_new(lv_obj_t *parent, gh_lines_t *l, bool own, const ghv_opt_t *opt)
{
    ghv_t *v = gh_alloc(sizeof *v);
    if (!v) {
        if (own) gh_lines_free(l);
        return NULL;
    }
    v->l = l;
    v->own = own;
    v->o = *opt;
    v->mark = -1;
    v->f = opt->small ? &aos_mono_18 : &aos_mono_22;
    v->lh = lv_font_get_line_height(v->f) + (opt->small ? 0 : 1);
    v->cw = lv_font_get_glyph_width(v->f, 'M', 0);
    v->pad = opt->inline_ ? 16 : 6;
    if (opt->numbers) {
        int max = 1, d = 1;
        for (int i = 0; i < l->n; i++) {
            if (l->ln[i].a > max) max = l->ln[i].a;
            if (l->ln[i].b > max) max = l->ln[i].b;
        }
        for (int k = max; k >= 10; k /= 10) d++;
        bool diff = false;
        for (int i = 0; i < l->n && !diff; i++) diff = l->ln[i].type == GH_LN_ADD || l->ln[i].type == GH_LN_DEL;
        v->gutter = (d + (diff ? 2 : 0)) * v->cw + 20;
    }
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    int32_t th = l->n * v->lh + 2 * v->pad, tw = v->gutter + 10 + (l->cols + 2) * v->cw;
    lv_obj_set_size(o, opt->w, opt->inline_ ? th : opt->h);
    if (opt->inline_) {
        lv_obj_set_style_bg_color(o, AOS_C_CARD, 0);
        lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(o, 16, 0);
        lv_obj_set_scroll_dir(o, LV_DIR_HOR);
        lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLL_CHAIN_HOR);
    } else {
        lv_obj_set_scroll_dir(o, LV_DIR_ALL);
    }
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_width(o, 6, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_color(o, lv_color_hex(0x6C6C70), LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(o, LV_OPA_70, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(o, 3, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_all(o, 4, LV_PART_SCROLLBAR);
    v->size = lv_obj_create(o);
    lv_obj_remove_style_all(v->size);
    lv_obj_remove_flag(v->size, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(v->size, tw, opt->inline_ ? 1 : th);
    lv_obj_set_user_data(o, v);
    lv_obj_add_event_cb(o, draw, LV_EVENT_DRAW_MAIN_END, v);
    lv_obj_add_event_cb(o, scrolled, LV_EVENT_SCROLL, v);
    lv_obj_add_event_cb(o, gone, LV_EVENT_DELETE, v);
    if (opt->sx || opt->sy) {
        lv_obj_update_layout(o);
        lv_obj_scroll_to(o, opt->sx, opt->sy, LV_ANIM_OFF);
    }
    return o;
}

int32_t ghv_line_h(lv_obj_t *o)
{
    return ((ghv_t *)lv_obj_get_user_data(o))->lh;
}

void ghv_goto(lv_obj_t *o, int line, bool anim)
{
    ghv_t *v = lv_obj_get_user_data(o);
    v->mark = line;
    lv_obj_update_layout(o);
    int32_t y = line * v->lh - lv_obj_get_height(o) / 3;
    lv_obj_scroll_to(o, 0, y > 0 ? y : 0, anim ? LV_ANIM_ON : LV_ANIM_OFF);
    lv_obj_invalidate(o);
}

int ghv_top(lv_obj_t *o)
{
    ghv_t *v = lv_obj_get_user_data(o);
    int32_t y = lv_obj_get_scroll_y(o);
    return y > 0 ? (int)(y / v->lh) : 0;
}

void ghv_scroll(lv_obj_t *o, int lines, int cols)
{
    ghv_t *v = lv_obj_get_user_data(o);
    lv_obj_scroll_by_bounded(o, -cols * v->cw, -lines * v->lh, LV_ANIM_OFF);
}

void ghv_pages(lv_obj_t *o, int pages)
{
    ghv_t *v = lv_obj_get_user_data(o);
    lv_obj_scroll_by_bounded(o, 0, -pages * (lv_obj_get_height(o) - 2 * v->lh), LV_ANIM_OFF);
}
