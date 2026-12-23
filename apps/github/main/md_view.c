/*
 * P4OS - Markdown on the screen (md_view.h).
 *
 * A paragraph is a span group; a picture is a chip with its words that
 * turns into the picture when the pixels come. There is no slanted font on
 * the board, so what is emphasised is told by its colour.
 */
#include "md_view.h"

#include "aos_fonts.h"
#include "aos_i18n.h"
#include "aos_text_safe.h"
#include "aos_theme.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

LV_FONT_DECLARE(aos_mono_18);
LV_FONT_DECLARE(aos_mono_22);
void lv_image_cache_drop(const void *src);

#define FIRST      24           /* blocks built at once, and at each turn of the timer */
#define STEP       12
#define PAGE       500          /* then a button */
#define CELLS_MAX  360
#define CODE_MAX   (16 * 1024)
#define LOOK_MS    120
#define ASK_MAX    90000        /* an answer that never came: its screen asked again for everything */
#define TIGHT      (4u << 20)   /* less room than this: only what shows, or almost */
#define TRIES      4
#define C_BODY     lv_color_hex(0xD8D8DE)
#define C_QUOTE    lv_color_hex(0x9E9EA6)
#define C_ITAL     lv_color_hex(0xD9CBA3)
#define C_CODE     lv_color_hex(0xFFB86B)

typedef struct {
    lv_span_t *sp;
    lv_obj_t  *sg;
    int        link;
} lnk_t;

typedef struct {
    lv_obj_t      *box;
    lv_image_dsc_t dsc;
    void          *px;
    int            link, link2;
    int32_t        max_w;
    uint8_t        st, tries;
    uint32_t       at;          /* IM_WAIT: when it was put off */
} img_t;

enum { IM_NONE, IM_ASKED, IM_WAIT, IM_HERE, IM_NEVER };

struct mdv {
    mdv_t           *next;
    uint32_t         id;
    const mdr_doc_t *d;
    mdv_opt_t        o;
    lv_obj_t        *col, *more;
    lv_timer_t      *tm;
    int              at, stop;
    lnk_t           *lk;
    int              nlk, caplk;
    img_t          **im;
    int              nim, capim;
    lv_timer_t      *wt;        /* looks at which pictures are near */
    int              asking;    /* the one that is on its way, -1 none */
    uint32_t         since;
    int32_t          last_y;
    struct { lv_point_t at; uint32_t seen; } press;
};

static mdv_t   *s_all;
static uint32_t s_id;

/* ---- pieces ---- */

static lv_obj_t *box(lv_obj_t *p, int32_t w, int32_t h)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, w, h);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static bool grow(void **v, int *cap, int n, size_t sz)
{
    if (n < *cap) return true;
    int c = *cap ? *cap * 2 : 16;
    void *p = lv_realloc(*v, (size_t)c * sz);
    if (!p) return false;
    *v = p;
    *cap = c;
    return true;
}

static void open_link(mdv_t *v, int link)
{
    if (link >= 0 && link < v->d->nlink && v->o.link) v->o.link(v->o.ctx, v->d->link[link]);
}

/* A finger that slides while the screen is busy may be seen only where it
 * came down: the next reading is that it is gone, and LVGL takes it for a
 * tap. So a tap on a link counts when it was followed all along, and ended
 * where it began. */
static void press_cb(lv_event_t *e)
{
    mdv_t *v = lv_event_get_user_data(e);
    lv_indev_t *in = lv_indev_active();
    v->press.seen = lv_tick_get();
    if (in && lv_event_get_code(e) == LV_EVENT_PRESSED) lv_indev_get_point(in, &v->press.at);
}

static bool tapped(mdv_t *v, lv_obj_t *o)
{
    lv_indev_t *in = lv_indev_active();
    lv_point_t p;
    if (!in || lv_indev_get_active_obj() != o) return true;     /* not a finger on it: a keyboard, a screen reader */
    if (lv_indev_get_type(in) != LV_INDEV_TYPE_POINTER) return true;
    lv_indev_get_point(in, &p);
    return lv_tick_elaps(v->press.seen) < 120 && LV_ABS(p.x - v->press.at.x) < 20 && LV_ABS(p.y - v->press.at.y) < 20;
}

static void tappable(mdv_t *v, lv_obj_t *o, lv_event_cb_t cb)
{
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(o, press_cb, LV_EVENT_PRESSED, v);
    lv_obj_add_event_cb(o, press_cb, LV_EVENT_PRESSING, v);
    lv_obj_add_event_cb(o, cb, LV_EVENT_CLICKED, v);
}

static void span_cb(lv_event_t *e)
{
    mdv_t *v = lv_event_get_user_data(e);
    lv_obj_t *sg = lv_event_get_current_target(e);
    if (!tapped(v, sg)) return;
    lv_indev_t *in = lv_indev_active();
    if (!in) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    lv_span_t *sp = lv_spangroup_get_span_by_point(sg, &p);
    int only = -1, n = 0;
    for (int i = 0; i < v->nlk; i++) {
        if (v->lk[i].sg != sg) continue;
        if (v->lk[i].sp == sp) {
            open_link(v, v->lk[i].link);
            return;
        }
        if (v->lk[i].link != only) n++;
        only = v->lk[i].link;
    }
    /* beside it: a finger is wider than a word, and there is only one to mean */
    if (n == 1) open_link(v, only);
}

static const lv_font_t *font_of(const mdr_block_t *b)
{
    if (b->type == MDR_H) return b->level <= 1 ? aos_font_title : b->level == 2 ? aos_font_title : aos_font_body;
    return aos_font_body;
}

/* Runs [a, z) of a text, none of them a picture */
static lv_obj_t *runs(mdv_t *v, lv_obj_t *p, const mdr_text_t *t, int a, int z, const lv_font_t *f, lv_color_t c, int32_t w,
                      lv_text_align_t al)
{
    lv_obj_t *sg = lv_spangroup_create(p);
    lv_obj_remove_style_all(sg);
    lv_obj_set_width(sg, w);
    lv_spangroup_set_mode(sg, LV_SPAN_MODE_BREAK);
    lv_obj_set_style_text_font(sg, f, 0);
    lv_obj_set_style_text_color(sg, c, 0);
    lv_obj_set_style_text_line_space(sg, 4, 0);
    if (al != LV_TEXT_ALIGN_LEFT) lv_obj_set_style_text_align(sg, al, 0);
    lv_obj_remove_flag(sg, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    bool links = false;
    for (int i = a; i < z; i++) {
        const mdr_span_t *s = &t->sp[i];
        for (uint32_t at = 0; at < s->len;) {
            char raw[512], safe[700];
            uint32_t n = s->len - at < sizeof raw - 1 ? s->len - at : sizeof raw - 1;
            while (n && at + n < s->len && ((unsigned char)s->text[at + n] & 0xC0) == 0x80) n--;
            if (!n) break;
            memcpy(raw, s->text + at, n);
            raw[n] = '\0';
            at += n;
            aos_text_safe(safe, sizeof safe, raw);
            if (!safe[0]) continue;
            lv_span_t *sp = lv_spangroup_add_span(sg);
            if (!sp) break;
            lv_span_set_text(sp, safe);
            lv_style_t *y = lv_span_get_style(sp);
            if (s->style & MDR_ITAL) lv_style_set_text_color(y, C_ITAL);
            if (s->style & MDR_BOLD) lv_style_set_text_color(y, AOS_C_TEXT);
            if (s->style & MDR_STRIKE) lv_style_set_text_decor(y, LV_TEXT_DECOR_STRIKETHROUGH);
            if (s->style & MDR_MONO) {
                lv_style_set_text_font(y, &aos_mono_22);
                lv_style_set_text_color(y, C_CODE);
            }
            if (s->link >= 0 && grow((void **)&v->lk, &v->caplk, v->nlk, sizeof *v->lk)) {
                lv_style_set_text_color(y, AOS_C_ACCENT);
                v->lk[v->nlk++] = (lnk_t){ sp, sg, s->link };
                links = true;
            }
        }
    }
    lv_spangroup_refresh(sg);
    if (links) tappable(v, sg, span_cb);
    return sg;
}

static void img_cb(lv_event_t *e)
{
    mdv_t *v = lv_event_get_user_data(e);
    lv_obj_t *o = lv_event_get_current_target(e);
    if (!tapped(v, o)) return;
    for (int i = 0; i < v->nim; i++) if (v->im[i]->box == o) open_link(v, v->im[i]->link2);
}

/* What each picture measured, for when the view is built again (the way back
 * from a link): its place is there from the start and the scroll fits */
static struct { uint32_t key; uint16_t w, h; } s_size[256];
static uint8_t s_sizes;

static uint32_t size_key(const mdv_t *v, const char *url, int32_t w)
{
    uint32_t k = 2166136261u ^ (uint32_t)(uintptr_t)v->d ^ (uint32_t)w << 16;
    while (*url) k = (k ^ (uint8_t)*url++) * 16777619u;
    return k ? k : 1;
}

static int size_find(uint32_t k)
{
    for (int i = 0; i < 256; i++) if (s_size[i].key == k) return i;
    return -1;
}

static void image(mdv_t *v, lv_obj_t *p, const mdr_span_t *s, int32_t w)
{
    img_t *m = lv_malloc_zeroed(sizeof *m);
    if (!m || !grow((void **)&v->im, &v->capim, v->nim, sizeof *v->im)) {
        lv_free(m);
        return;
    }
    v->im[v->nim] = m;
    m->link = s->link;
    m->link2 = s->link2;
    m->max_w = w;
    const char *url = s->link >= 0 ? v->d->link[s->link] : "";
    /* its words, or the end of its address */
    char t[100];
    aos_text_safe(t, sizeof t, s->len ? s->text : url);
    if (!s->len) {
        const char *q = strrchr(t, '/');
        if (q && q[1]) memmove(t, q + 1, strlen(q + 1) + 1);
    }
    m->box = box(p, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(m->box, AOS_C_CARD2, 0);
    lv_obj_set_style_bg_opa(m->box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(m->box, 12, 0);
    lv_obj_set_style_pad_hor(m->box, 14, 0);
    lv_obj_set_style_pad_ver(m->box, 8, 0);
    lv_obj_t *l = aos_label(m->box, t[0] ? t : _("imagen"), aos_font_caption, m->link2 >= 0 ? AOS_C_ACCENT : C_QUOTE);
    lv_obj_set_style_max_width(l, w - 30, 0);
    if (m->link2 >= 0) {
        tappable(v, m->box, img_cb);
        lv_obj_set_ext_click_area(m->box, 12);
    }
    int z = size_find(size_key(v, url, w));
    if (z >= 0) lv_obj_set_size(m->box, s_size[z].w, s_size[z].h);
    v->nim++;
    if (!*url || !v->o.image) m->st = IM_NEVER;
}

/* ---- the pictures that are near ---- */

static void drop_px(mdv_t *v, img_t *m)
{
    if (!m->px) return;
    lv_image_cache_drop(&m->dsc);
    if (v->o.free_px) v->o.free_px(m->px);
    m->px = NULL;
}

/* Its pixels go and its place stays, so that nothing moves */
static void put_away(mdv_t *v, img_t *m)
{
    lv_obj_set_size(m->box, (int32_t)m->dsc.header.w, (int32_t)m->dsc.header.h);
    lv_obj_clean(m->box);
    lv_obj_set_style_bg_opa(m->box, LV_OPA_COVER, 0);
    drop_px(v, m);
    m->st = IM_NONE;
}

/* How far from what shows, 0 when some of it does; below is positive */
static int32_t away(const img_t *m, const lv_area_t *w)
{
    lv_area_t a;
    lv_obj_get_coords(m->box, &a);
    return a.y1 > w->y2 ? a.y1 - w->y2 : a.y2 < w->y1 ? a.y2 - w->y1 : 0;
}

static void window_of(mdv_t *v, lv_area_t *w)
{
    if (v->o.scroller) lv_obj_get_coords(v->o.scroller, w);
    else lv_area_set(w, 0, 0, lv_display_get_horizontal_resolution(NULL) - 1, lv_display_get_vertical_resolution(NULL) - 1);
}

static bool moving(mdv_t *v)
{
    for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i))
        if (lv_indev_get_state(i) == LV_INDEV_STATE_PRESSED || lv_indev_get_scroll_obj(i)) return true;
    int32_t y = v->o.scroller ? lv_obj_get_scroll_y(v->o.scroller) : 0;
    bool r = y != v->last_y;
    v->last_y = y;
    return r;
}

static void look(lv_timer_t *t)
{
    mdv_t *v = lv_timer_get_user_data(t);
    if (v->asking >= 0 && lv_tick_elaps(v->since) > ASK_MAX) {
        if (v->im[v->asking]->st == IM_ASKED) v->im[v->asking]->st = IM_NONE;
        v->asking = -1;
    }
    if (!v->nim || moving(v) || v->o.scroll > 0) return;
    lv_area_t w;
    window_of(v, &w);
    int32_t h = lv_area_get_height(&w);
    bool tight = v->o.room && v->o.room() < TIGHT;
    int32_t load = tight ? h / 8 : h * 5 / 8, keep = tight ? h / 3 : h * 5 / 4, best = INT32_MAX;
    int next = -1;
    for (int i = 0; i < v->nim; i++) {
        img_t *m = v->im[i];
        if (m->st == IM_NEVER || m->st == IM_ASKED) continue;
        int32_t d = away(m, &w), k = LV_ABS(d);
        if (m->st == IM_HERE) {
            if (k > keep) put_away(v, m);
            continue;
        }
        if (k > load) {
            m->tries = 0;
            continue;
        }
        if (m->st == IM_WAIT && lv_tick_elaps(m->at) < 1500) continue;
        if (m->tries >= TRIES) continue;
        if (d < 0) k += h;                      /* who reads goes down */
        if (k < best) best = k, next = i;
    }
    if (next < 0 || v->asking >= 0) return;
    img_t *m = v->im[next];
    if (v->o.image(v->o.ctx, v->id, next, v->d->link[m->link], (int)m->max_w, 900, m->tries)) {
        m->st = IM_ASKED;
        v->asking = next;
        v->since = lv_tick_get();
    } else {
        m->st = IM_NEVER;
    }
}

/* A text that may have pictures in it: rows of text, and rows of pictures */
static void text(mdv_t *v, lv_obj_t *p, const mdr_block_t *b, int32_t w, lv_color_t c)
{
    const mdr_text_t *t = &b->t;
    lv_text_align_t al = b->center ? LV_TEXT_ALIGN_CENTER : LV_TEXT_ALIGN_LEFT;
    for (int i = 0; i < t->n;) {
        int k = i;
        if (t->sp[i].style & MDR_IMAGE) {
            lv_obj_t *row = box(p, w, LV_SIZE_CONTENT);
            lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW_WRAP);
            lv_obj_set_flex_align(row, b->center ? LV_FLEX_ALIGN_CENTER : LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);
            lv_obj_set_style_pad_gap(row, 8, 0);
            for (; k < t->n; k++) {
                const mdr_span_t *s = &t->sp[k];
                if (s->style & MDR_IMAGE) image(v, row, s, w);
                else if (strspn(s->text, " \n\t") != s->len) break;     /* only a space between two of them */
            }
        } else {
            while (k < t->n && !(t->sp[k].style & MDR_IMAGE)) k++;
            runs(v, p, t, i, k, font_of(b), b->type == MDR_H ? AOS_C_TEXT : c, w, al);
        }
        i = k;
    }
}

static lv_obj_t *code_plain(lv_obj_t *p, const char *s, uint32_t n, int32_t w)
{
    lv_obj_t *o = box(p, w, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(o, AOS_C_CARD, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, 16, 0);
    lv_obj_set_style_pad_all(o, 18, 0);
    lv_obj_add_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLL_CHAIN_HOR);
    lv_obj_set_scroll_dir(o, LV_DIR_HOR);
    if (n > CODE_MAX) n = CODE_MAX;
    while (n && ((unsigned char)s[n] & 0xC0) == 0x80) n--;
    char *t = lv_malloc(n * 4 + 1);
    if (!t) return o;
    uint32_t k = 0;
    for (uint32_t i = 0; i < n; i++) {
        if (s[i] == '\t') for (int j = 0; j < 4; j++) t[k++] = ' ';
        else if ((unsigned char)s[i] >= ' ' || s[i] == '\n') t[k++] = s[i];
    }
    t[k] = '\0';
    aos_label(o, t, &aos_mono_18, C_BODY);
    lv_free(t);
    return o;
}

static int32_t cell_w(const mdr_text_t *t)
{
    int32_t w = 0;
    for (int i = 0; i < t->n; i++) {
        lv_point_t z;
        lv_text_get_size(&z, t->sp[i].text, t->sp[i].style & MDR_MONO ? &aos_mono_22 : aos_font_small, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        w += z.x;
        if (w > 2000) return w;
    }
    return w;
}

static void table(mdv_t *v, lv_obj_t *p, const mdr_block_t *b, int32_t w)
{
    int rows = b->rows;
    if (rows * b->cols > CELLS_MAX) rows = CELLS_MAX / b->cols;
    int32_t cw[MDR_COL_MAX], most = w * 55 / 100, sum = 0;
    for (int c = 0; c < b->cols; c++) {
        cw[c] = 40;
        for (int r = 0; r < rows; r++) {
            const mdr_text_t *t = &b->cell[r * b->cols + c];
            int32_t k = cell_w(t) + 4;
            /* a picture is not as wide as its words: its share of the table */
            for (int i = 0; i < t->n; i++) if (t->sp[i].style & MDR_IMAGE && k < w / b->cols - 28) k = w / b->cols - 28;
            if (k > cw[c]) cw[c] = k;
        }
        if (cw[c] > most && b->cols > 1) cw[c] = most;
        cw[c] += 28;
        sum += cw[c];
    }
    lv_obj_t *o = box(p, w, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_COLUMN);
    lv_obj_add_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(o, LV_DIR_HOR);
    if (sum > w) lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLL_CHAIN_HOR);
    for (int r = 0; r < rows; r++) {
        lv_obj_t *row = box(o, sum, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_bg_color(row, r ? AOS_C_CARD : AOS_C_CARD2, 0);
        lv_obj_set_style_bg_opa(row, r % 2 && r ? LV_OPA_COVER : r ? LV_OPA_50 : LV_OPA_COVER, 0);
        lv_obj_set_style_pad_ver(row, 9, 0);
        for (int c = 0; c < b->cols; c++) {
            const mdr_text_t *t = &b->cell[r * b->cols + c];
            lv_obj_t *cell = box(row, cw[c], LV_SIZE_CONTENT);
            lv_obj_set_style_pad_hor(cell, 14, 0);
            lv_text_align_t al = b->align[c] == 'r' ? LV_TEXT_ALIGN_RIGHT : b->align[c] == 'c' ? LV_TEXT_ALIGN_CENTER : LV_TEXT_ALIGN_LEFT;
            int k = 0;
            while (k < t->n && !(t->sp[k].style & MDR_IMAGE)) k++;
            if (k) runs(v, cell, t, 0, k, aos_font_small, C_BODY, cw[c] - 28, al);
            if (k < t->n) {
                lv_obj_set_flex_flow(cell, LV_FLEX_FLOW_COLUMN);
                for (; k < t->n; k++) if (t->sp[k].style & MDR_IMAGE) image(v, cell, &t->sp[k], cw[c] - 28);
            }
        }
    }
    if (rows < b->rows) {
        char m[80];
        snprintf(m, sizeof m, _("y %d filas más"), b->rows - rows);
        aos_label(o, m, aos_font_caption, C_QUOTE);
    }
}

static void one(mdv_t *v, const mdr_block_t *b)
{
    int32_t in = b->quote * 22 + (b->depth > (b->type == MDR_LI) ? (b->depth - (b->type == MDR_LI)) * 36 : 0);
    if (in > v->o.w / 3) in = v->o.w / 3;
    int32_t w = v->o.w - in;
    lv_obj_t *p = v->col;
    if (in || b->type == MDR_LI) {
        p = box(v->col, v->o.w, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_left(p, in, 0);
        lv_obj_set_flex_flow(p, b->type == MDR_LI ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(p, 8, 0);
        if (b->quote) {
            lv_obj_set_style_border_side(p, LV_BORDER_SIDE_LEFT, 0);
            lv_obj_set_style_border_width(p, 5, 0);
            lv_obj_set_style_border_color(p, lv_color_hex(0x48484C), 0);
        }
    }
    lv_color_t c = b->quote ? C_QUOTE : C_BODY;
    switch (b->type) {
    case MDR_LI: {
        char m[16] = "\xE2\x80\xA2";
        int32_t mw = 34;
        if (b->number >= 0) {
            snprintf(m, sizeof m, "%d.", (int)b->number);
            mw = b->number > 99 ? 72 : b->number > 9 ? 56 : 42;
        }
        if (b->task >= 0) {
            lv_obj_t *k = box(p, 26, 26);
            lv_obj_set_style_margin_top(k, 5, 0);
            lv_obj_set_style_margin_right(k, 14, 0);
            lv_obj_set_style_radius(k, 7, 0);
            lv_obj_set_style_border_width(k, 3, 0);
            lv_obj_set_style_border_color(k, b->task ? AOS_C_ACCENT : C_QUOTE, 0);
            if (b->task) {
                lv_obj_set_style_bg_color(k, AOS_C_ACCENT, 0);
                lv_obj_set_style_bg_opa(k, LV_OPA_COVER, 0);
                /* a tick, of two strokes: the text font has none */
                static const lv_point_precise_t P[] = { { 4, 10 }, { 8, 14 }, { 16, 5 } };
                lv_obj_t *l = lv_line_create(k);
                lv_line_set_points(l, P, 3);
                lv_obj_set_style_line_width(l, 3, 0);
                lv_obj_set_style_line_color(l, AOS_C_TEXT, 0);
                aos_make_decorative(l);
            }
            mw = 40;
        } else {
            lv_obj_t *l = aos_label(p, m, aos_font_body, C_QUOTE);
            lv_obj_set_width(l, mw);
        }
        lv_obj_t *t = box(p, w - mw, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(t, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(t, 8, 0);
        text(v, t, b, w - mw, c);
        break;
    }
    case MDR_H:
        text(v, p, b, w, AOS_C_TEXT);
        if (b->level <= 2 && !b->center) {
            lv_obj_t *l = box(v->col, v->o.w, 2);
            lv_obj_set_style_bg_color(l, AOS_C_CARD2, 0);
            lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
        }
        break;
    case MDR_P: text(v, p, b, w, c); break;
    case MDR_HR: {
        lv_obj_t *l = box(p, w, 3);
        lv_obj_set_style_bg_color(l, AOS_C_CARD2, 0);
        lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
        lv_obj_set_style_margin_ver(l, 12, 0);
        break;
    }
    case MDR_CODE: {
        lv_obj_t *o = v->o.code ? v->o.code(v->o.ctx, p, b->code, b->code_len, b->lang, w) : NULL;
        if (!o) code_plain(p, b->code, b->code_len, w);
        break;
    }
    case MDR_TABLE: table(v, p, b, w); break;
    }
}

/* ---- the whole ---- */

static void more_cb(lv_event_t *e);

static void go_on(mdv_t *v, int n)
{
    int end = v->at + n;
    if (end > v->stop) end = v->stop;
    if (end > v->d->n) end = v->d->n;
    while (v->at < end) one(v, &v->d->b[v->at++]);
    bool last = v->at >= v->d->n || v->at >= v->stop;
    if (v->o.scroll > 0 && v->o.scroller) {
        lv_obj_update_layout(v->o.scroller);
        int32_t can = lv_obj_get_scroll_y(v->o.scroller) + lv_obj_get_scroll_bottom(v->o.scroller);
        if (can >= v->o.scroll || last) {
            lv_obj_scroll_to_y(v->o.scroller, v->o.scroll, LV_ANIM_OFF);
            v->o.scroll = 0;
        }
    }
    if (!last) return;
    if (v->tm) lv_timer_pause(v->tm);
    if (v->at < v->d->n) {
        v->more = box(v->col, v->o.w, 76);
        lv_obj_set_style_radius(v->more, 20, 0);
        lv_obj_set_style_bg_color(v->more, AOS_C_CARD2, 0);
        lv_obj_set_style_bg_opa(v->more, LV_OPA_COVER, 0);
        lv_obj_add_flag(v->more, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(v->more, more_cb, LV_EVENT_CLICKED, v);
        lv_obj_center(aos_label(v->more, _("Ver más"), aos_font_body, AOS_C_ACCENT));
    } else if (v->d->cut) {
        aos_label(v->col, _("El texto sigue, pero es demasiado largo para mostrarlo entero."), aos_font_caption, C_QUOTE);
    }
}

static void tick(lv_timer_t *t)
{
    mdv_t *v = lv_timer_get_user_data(t);
    go_on(v, STEP);
}

static void more_cb(lv_event_t *e)
{
    mdv_t *v = lv_event_get_user_data(e);
    lv_obj_delete_async(v->more);
    v->more = NULL;
    v->stop += PAGE;
    if (v->tm) lv_timer_resume(v->tm);
}

static void gone_cb(lv_event_t *e)
{
    mdv_t *v = lv_event_get_user_data(e);
    for (mdv_t **p = &s_all; *p; p = &(*p)->next) {
        if (*p != v) continue;
        *p = v->next;
        break;
    }
    if (v->tm) lv_timer_delete(v->tm);
    if (v->wt) lv_timer_delete(v->wt);
    for (int i = 0; i < v->nim; i++) {
        drop_px(v, v->im[i]);
        lv_free(v->im[i]);
    }
    lv_free(v->im);
    lv_free(v->lk);
    lv_free(v);
}

lv_obj_t *mdv_new(lv_obj_t *parent, const mdr_doc_t *doc, const mdv_opt_t *o)
{
    mdv_t *v = lv_malloc_zeroed(sizeof *v);
    if (!v) return NULL;
    v->d = doc;
    v->o = *o;
    v->id = ++s_id;
    v->stop = PAGE;
    v->asking = -1;
    v->last_y = -1;
    v->next = s_all;
    s_all = v;
    v->col = box(parent, o->w, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(v->col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(v->col, 14, 0);
    lv_obj_add_event_cb(v->col, gone_cb, LV_EVENT_DELETE, v);
    if (doc->n > FIRST) v->tm = lv_timer_create(tick, 15, v);
    if (o->image) v->wt = lv_timer_create(look, LOOK_MS, v);
    lv_obj_t *col = v->col;
    go_on(v, FIRST);
    return col;
}

static mdv_t *view_of(uint32_t id)
{
    mdv_t *v = s_all;
    while (v && v->id != id) v = v->next;
    return v;
}

void mdv_image(uint32_t id, int i, void *px, int w, int h, void (*free_px)(void *))
{
    mdv_t *v = view_of(id);
    if (v && v->asking == i) v->asking = -1;
    if (!v || i < 0 || i >= v->nim || v->im[i]->px || w <= 0 || h <= 0) {
        if (px && free_px) free_px(px);
        return;
    }
    img_t *m = v->im[i];
    if (!px) {
        m->st = IM_NEVER;
        return;
    }
    lv_area_t win, was;
    lv_obj_t *sc = v->o.scroller;
    window_of(v, &win);
    lv_obj_get_coords(m->box, &was);
    int32_t tall = sc ? lv_obj_get_scroll_y(sc) + lv_obj_get_scroll_bottom(sc) : 0;
    m->st = IM_HERE;
    m->tries = 0;
    m->px = px;
    uint32_t key = size_key(v, v->d->link[m->link], m->max_w);
    int z = size_find(key);
    if (z < 0) z = s_sizes++;
    s_size[z].key = key;
    s_size[z].w = (uint16_t)w;
    s_size[z].h = (uint16_t)h;
    m->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    m->dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    m->dsc.header.w = (uint32_t)w;
    m->dsc.header.h = (uint32_t)h;
    m->dsc.header.stride = (uint32_t)w * 2;
    m->dsc.data_size = (uint32_t)w * (uint32_t)h * 2;
    m->dsc.data = px;
    lv_obj_clean(m->box);
    lv_obj_set_size(m->box, w, h);
    lv_obj_set_style_pad_all(m->box, 0, 0);
    lv_obj_set_style_bg_opa(m->box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_radius(m->box, 6, 0);
    lv_obj_t *im = lv_image_create(m->box);
    lv_image_set_src(im, &m->dsc);
    lv_obj_remove_flag(im, LV_OBJ_FLAG_CLICKABLE);
    if (!sc || was.y2 >= win.y1) return;
    /* it was over what shows: that does not move */
    lv_obj_update_layout(sc);
    int32_t more = lv_obj_get_scroll_y(sc) + lv_obj_get_scroll_bottom(sc) - tall;
    if (more) lv_obj_scroll_by(sc, 0, -more, LV_ANIM_OFF);
    v->last_y = lv_obj_get_scroll_y(sc);
}

void mdv_image_later(uint32_t id, int i)
{
    mdv_t *v = view_of(id);
    if (!v || i < 0 || i >= v->nim) return;
    if (v->asking == i) v->asking = -1;
    img_t *m = v->im[i];
    m->st = IM_WAIT;
    m->at = lv_tick_get();
    m->tries++;
    lv_area_t w;
    window_of(v, &w);
    for (int k = 0; k < v->nim; k++) if (v->im[k]->st == IM_HERE && away(v->im[k], &w)) put_away(v, v->im[k]);
}
