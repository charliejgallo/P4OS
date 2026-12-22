/*
 * CORSARIO - words in the frame (see pr_text.h)
 */
#include "pr_text.h"
#include "pr_mem.h"
#include "pr_render.h"

#include "aos_fonts.h"
#include "aos_i18n.h"
#include "lvgl.h"

#include <string.h>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

static const char *const WORD[PT_WORDS] = {
    N_("BOYAS"), N_("CONTRABANDO"), N_("REGATA"), N_("ATAQUE"), N_("NAVEGACIÓN LIBRE"),
    N_("¡ZARPAMOS!"), N_("¡LLEGASTE!"), N_("¡GANASTE!"), N_("PERDISTE"), N_("¡CARGA A BORDO!"), N_("¡ENTREGADA!"),
    N_("¡HUNDIDO!"), N_("¡TE HUNDIERON!"), N_("¡ENCALLASTE!"), N_("PROA AL VIENTO"), N_("¡IMPACTO!"), N_("¡RÉCORD!"),
    N_("nudos"), N_("m"), N_("1.º"), N_("2.º"), N_("3.º"), N_("4.º"),
    N_("Buscá la carga"), N_("Llevala a destino"), N_("PUERTO"), N_("¡TE VIERON!"), N_("SE ACABÓ EL TIEMPO"),
    N_("ÚLTIMA BOYA"), N_("¡REPARADO!"), N_("barcos"), N_("¡SE PERDIÓ LA CARGA!"),
};

static bool make(prt_mask_t *m, const char *txt, const lv_font_t *font)
{
    memset(m, 0, sizeof *m);
    lv_point_t sz;
    lv_text_get_size(&sz, txt, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int w = sz.x + 2, h = sz.y;
    if (w <= 2 || h <= 0) return false;
    lv_draw_buf_t *db = lv_draw_buf_create((uint32_t)w, (uint32_t)h, LV_COLOR_FORMAT_L8, 0);
    if (!db) return false;
    lv_obj_t *c = lv_canvas_create(lv_layer_top());
    lv_obj_add_flag(c, LV_OBJ_FLAG_HIDDEN);
    lv_canvas_set_draw_buf(c, db);
    lv_canvas_fill_bg(c, lv_color_hex(0x000000), LV_OPA_COVER);
    lv_layer_t layer;
    lv_canvas_init_layer(c, &layer);
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.color = lv_color_hex(0xFFFFFF);
    d.font = font;
    d.text = txt;
    d.text_local = 1;
    lv_area_t area = { 1, 0, w - 1, h - 1 };
    lv_draw_label(&layer, &d, &area);
    lv_canvas_finish_layer(c, &layer);
    /* the cover and the edge made once here, not every frame: the edge was
     * nine blends a covered pixel, a good part of the instruments' 6 ms on
     * the board */
    int ew = w + 2, eh = h + 2;
    m->a = (uint8_t *)pr_malloc((size_t)w * h + (size_t)ew * eh);
    if (m->a) {
        m->e = m->a + (size_t)w * h;
        m->w = (int16_t)w;
        m->h = (int16_t)h;
        memset(m->e, 0, (size_t)ew * eh);
        for (int y = 0; y < h; y++) {
            const uint8_t *src = db->data + (size_t)y * db->header.stride;
            for (int x = 0; x < w; x++) {
                int a = src[x];
                m->a[(size_t)y * w + x] = (uint8_t)(a < 24 ? 0 : (a + 4) >> 3);
                if (a < 24) continue;
                int k = (a * 22) >> 8;
                for (int dy = 0; dy < 3; dy++)
                    for (int dx = 0; dx < 3; dx++) {
                        uint8_t *e = &m->e[(size_t)(y + dy) * ew + x + dx];
                        int v = *e + k;
                        *e = (uint8_t)(v > 28 ? 28 : v);
                    }
            }
        }
    }
    lv_obj_delete(c);
    lv_draw_buf_destroy(db);
    return m->a != NULL;
}

/* The words pr_hud.c draws at a size: the small ones all, in the middle size
 * the warnings, in the large one what can be a banner. A mask is a byte a
 * pixel twice over, and at 640 x 360 the rest of them were half a megabyte or more. */
static bool used(int size, int word)
{
    if (size == PT_S) return true;
    bool warning = word == PT_W_IRONS;
    if (size == PT_M) return warning;
    switch (word) {
    case PT_W_BUOYS:
    case PT_W_SMUGGLE:
    case PT_W_RACE:
    case PT_W_ATTACK:
    case PT_W_FREE:
    case PT_W_KN:
    case PT_W_M:
    case PT_W_FIRST:
    case PT_W_SECOND:
    case PT_W_THIRD:
    case PT_W_FOURTH:
    case PT_W_TOLOAD:
    case PT_W_TODELIVER:
    case PT_W_SHIPS:
        return false;
    default:
        return !warning;
    }
}

bool prt_build(prt_set_t *t, int H)
{
    prt_free(t);
    const lv_font_t *f[PT_SIZES];
    if (H <= 180) {
        f[0] = &aos_inter_14;
        f[1] = &aos_inter_16;
        f[2] = &aos_inter_24;
    } else if (H <= 240) {
        f[0] = &aos_inter_14;
        f[1] = &aos_inter_20;
        f[2] = &aos_inter_32;
    } else if (H <= 288) {
        f[0] = &aos_inter_16;
        f[1] = &aos_inter_24;
        f[2] = &aos_inter_36;
    } else {
        f[0] = &aos_inter_20;
        f[1] = &aos_inter_28;
        f[2] = &aos_inter_48;
    }
    for (int s = 0; s < PT_SIZES; s++) {
        for (int i = 0; i < PT_WORDS; i++)
            if (used(s, i)) make(&t->word[s][i], _(WORD[i]), f[s]);
        for (int i = 0; i < PT_NDIG; i++) {
            char c[2] = { PT_DIGITS[i], 0 };
            make(&t->dig[s][i], c, f[s]);
        }
    }
    t->frame_h = H;
    t->ok = true;
    return true;
}

void prt_free(prt_set_t *t)
{
    for (int s = 0; s < PT_SIZES; s++) {
        for (int i = 0; i < PT_WORDS; i++) pr_free(t->word[s][i].a);
        for (int i = 0; i < PT_NDIG; i++) pr_free(t->dig[s][i].a);
    }
    memset(t, 0, sizeof *t);
}

/* --------------------------------------------------------------------------
 * Drawing
 * -------------------------------------------------------------------------- */

static void blit(uint16_t *out, int W, int Y0, int Y1, const prt_mask_t *m, int x0, int y0, uint16_t col)
{
    int ew = m->w + 2;
    for (int y = -1; y <= m->h; y++) {
        int oy = y0 + y;
        if (oy < Y0 || oy >= Y1) continue;
        uint16_t *o = out + (size_t)oy * W;
        const uint8_t *er = m->e + (size_t)(y + 1) * ew;
        const uint8_t *ar = (y >= 0 && y < m->h) ? m->a + (size_t)y * m->w : NULL;
        for (int x = -1; x <= m->w; x++) {
            int ox = x0 + x;
            if ((unsigned)ox >= (unsigned)W) continue;
            int ea = er[x + 1], ta = ar && x >= 0 && x < m->w ? ar[x] : 0;
            if (!ea && !ta) continue;
            uint16_t c = o[ox];
            if (ea) c = prr_blend(c, 0x0841, ea);
            if (ta) c = prr_blend(c, col, ta);
            o[ox] = c;
        }
    }
}

int prt_draw(uint16_t *out, int W, int Y0, int Y1, const prt_mask_t *m, int x, int y, uint16_t col, int align)
{
    if (!m || !m->a) return 0;
    if (align == PT_CENTER) x -= m->w / 2;
    else if (align == PT_RIGHT) x -= m->w;
    blit(out, W, Y0, Y1, m, x, y, col);
    return m->w;
}

static const prt_mask_t *dig(const prt_set_t *t, int size, char c)
{
    const char *p = strchr(PT_DIGITS, c);
    if (!p || !c) return NULL;
    return &t->dig[size][p - PT_DIGITS];
}

int prt_num_w(const prt_set_t *t, int size, const char *s)
{
    int w = 0;
    for (; *s; s++) {
        const prt_mask_t *m = dig(t, size, *s);
        if (m && m->a) w += m->w - 1;
        else if (*s == ' ') w += t->dig[size][0].w / 2;
    }
    return w;
}

int prt_num(uint16_t *out, int W, int Y0, int Y1, const prt_set_t *t, int size, const char *s, int x, int y, uint16_t col,
           int align)
{
    if (!t->ok) return 0;
    int w = prt_num_w(t, size, s);
    if (align == PT_CENTER) x -= w / 2;
    else if (align == PT_RIGHT) x -= w;
    for (; *s; s++) {
        const prt_mask_t *m = dig(t, size, *s);
        if (m && m->a) {
            blit(out, W, Y0, Y1, m, x, y, col);
            x += m->w - 1;
        } else if (*s == ' ') {
            x += t->dig[size][0].w / 2;
        }
    }
    return w;
}
