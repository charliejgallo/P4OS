/*
 * P4OS - Arduboy: the pause menu.
 *
 * A sheet beside the paused game, never over its picture (below it
 * upright, to its right lying down), so that what is chosen is seen at
 * once on the game's own last frame. Three tabs:
 *
 *   Juego    continue, start over, quit; the volume; whether the settings
 *            are this game's own or everyone's;
 *   Imagen   the palette (or two colours of one's own), the LCD's grid,
 *            scanlines, persistence, brightness, the scale;
 *   Consola  the colours of the body, the A/B buttons and the cross, the
 *            controls' size, their height, and lying down which side the
 *            cross is on.
 *
 * Every choice is saved at once (ab_cfg_save) to the game's file when the
 * settings are its own, else to the global one. Opened by the console's ≡
 * key, the back gesture, START on a gamepad or Esc; B, START or the back
 * gesture close it. The gamepad's d-pad and A go through it, as
 * aos_pad_menu.h does it (the nearest button that way, an outline, A
 * clicks), written out here because a tab has more buttons than its 32;
 * L and R change the tab, and the list scrolls to follow.
 */
#include "ab.h"

#include "aos_app.h"
#include "aos_hal.h"
#include "aos_ui.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_pad.h"
#include "aos_sys_glyphs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { TAB_GAME, TAB_PICTURE, TAB_CONSOLE, TAB_N };

/* what a choice button changes */
enum {
    F_PALETTE, F_INK, F_PAPER, F_GRID, F_SCAN, F_GHOST, F_BRIGHT, F_SCALE,
    F_BODY, F_KEYS, F_DPAD, F_SIZE, F_POS, F_SWAP, F_VOLUME, F_OWN,
    F_CONTINUE, F_RESET, F_QUIT, F_TAB,
};

#define ITEMS_MAX 96

struct ab_menu {
    ab_app_t      *a;
    lv_obj_t      *sheet;
    lv_obj_t      *col;
    lv_obj_t      *tabs[TAB_N];
    int            tab;
    lv_obj_t      *items[ITEMS_MAX];
    int            n;
    int            sel;
    bool           shown;               /* the outline is on: the pad was used */
    aos_pad_t      pad;
    bool           open;
    bool           land;
    int            close_req;           /* 1: continue, 2: quit */
    int            rebuild;             /* 0, or 1 + the item to keep selected */
    bool           to_top;
};

static const uint32_t SWATCH[] = {
    0x0E0F11, 0x2E3138, 0x5A5F6A, 0xC8CCD2, 0xF4F4F2, 0xE5484D, 0xF08A24, 0xF5C518,
    0x3BB273, 0x1E9E9A, 0x2F6FDE, 0x1B2A6B, 0x7C4DDB, 0xE0569B, 0x8B5A2B, 0xB8A27A,
};
#define SWATCH_N (int)(sizeof SWATCH / sizeof SWATCH[0])

static const uint32_t INKS[] = {
    0xFFFFFF, 0xEEF6FF, 0xFFB000, 0x33FF66, 0x0F380F, 0x23211E, 0xFF4040, 0x40C0FF,
    0xFFE070, 0xB080FF, 0x000000, 0x9BBC0F, 0x1838C8, 0xE8E2D0, 0x140A00, 0x2A0030,
};
#define INKS_N (int)(sizeof INKS / sizeof INKS[0])

static ab_menu_t *M_of(ab_app_t *a) { return a->M; }

static void build_tab(ab_app_t *a, int keep_sel);

/* ---------------------------------------------------------------------------
 * The gamepad's outline
 * ------------------------------------------------------------------------ */

static void mark(ab_menu_t *m, bool on)
{
    if (m->sel < 0 || m->sel >= m->n) return;
    lv_obj_t *o = m->items[m->sel];
    if (!o || !lv_obj_is_valid(o)) return;
    lv_obj_set_style_outline_width(o, on ? 5 : 0, 0);
    lv_obj_set_style_outline_pad(o, on ? 4 : 0, 0);
    lv_obj_set_style_outline_color(o, lv_color_white(), 0);
    lv_obj_set_style_outline_opa(o, LV_OPA_COVER, 0);
}

static void nav_set(ab_menu_t *m, int sel)
{
    if (m->shown) mark(m, false);
    m->sel = sel >= 0 && sel < m->n ? sel : 0;
    if (m->shown) mark(m, true);
}

/* the nearest button in the direction pressed, by where they are on screen */
static void nav_move(ab_menu_t *m, uint32_t dirs)
{
    lv_area_t a;
    lv_obj_get_coords(m->items[m->sel], &a);
    int32_t cx = (a.x1 + a.x2) / 2, cy = (a.y1 + a.y2) / 2;
    int32_t best = INT32_MAX, bi = -1;
    for (int i = 0; i < m->n; i++) {
        if (i == m->sel) continue;
        lv_area_t b;
        lv_obj_get_coords(m->items[i], &b);
        int32_t dx = (b.x1 + b.x2) / 2 - cx, dy = (b.y1 + b.y2) / 2 - cy;
        int32_t along, across;
        if (dirs & AOS_PAD_UP) { along = -dy; across = dx; }
        else if (dirs & AOS_PAD_DOWN) { along = dy; across = dx; }
        else if (dirs & AOS_PAD_LEFT) { along = -dx; across = dy; }
        else { along = dx; across = dy; }
        if (along <= 4) continue;
        if (across < 0) across = -across;
        int32_t d = along + across * 3;           /* stay in the row or column */
        if (d < best) {
            best = d;
            bi = i;
        }
    }
    if (bi >= 0) nav_set(m, bi);
}

/* ---------------------------------------------------------------------------
 * Building blocks
 * ------------------------------------------------------------------------ */

static lv_obj_t *plain(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static lv_obj_t *label(lv_obj_t *parent, const char *text, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    return l;
}

static void add_item(ab_menu_t *m, lv_obj_t *o)
{
    if (m->n < ITEMS_MAX) m->items[m->n++] = o;
}

static void choice_cb(lv_event_t *e);

/* a choice: 'field' and 'value' ride in the object's user data */
static lv_obj_t *choice(ab_menu_t *m, lv_obj_t *parent, int field, int value, bool on)
{
    lv_obj_t *b = plain(parent);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_user_data(b, (void *)(intptr_t)(field << 16 | (value & 0xFFFF)));
    lv_obj_add_event_cb(b, choice_cb, LV_EVENT_CLICKED, m->a);
    (void)on;
    add_item(m, b);
    return b;
}

static lv_obj_t *section(lv_obj_t *col, const char *text)
{
    lv_obj_t *l = label(col, text, aos_font_small, AB_C_DIM);
    lv_obj_set_style_pad_top(l, 14, 0);
    return l;
}

static lv_obj_t *row(lv_obj_t *col, int gap)
{
    lv_obj_t *r = plain(col);
    lv_obj_set_width(r, LV_PCT(100));
    lv_obj_set_height(r, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(r, gap, 0);
    lv_obj_set_style_pad_row(r, gap, 0);
    lv_obj_set_style_pad_all(r, 10, 0);            /* room for the pad's outline */
    return r;
}

/* a row of text options, as many as fit side by side */
static void seg(ab_menu_t *m, lv_obj_t *col, const char *title, int field, const char *const *labels, int n,
                const int *values, int current)
{
    if (title) section(col, title);
    lv_obj_t *r = row(col, 10);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    for (int i = 0; i < n; i++) {
        int v = values ? values[i] : i;
        bool on = v == current;
        lv_obj_t *b = choice(m, r, field, v, on);
        lv_obj_set_height(b, 64);
        lv_obj_set_flex_grow(b, 1);
        lv_obj_set_style_radius(b, 16, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(on ? AB_C_ACCENT : AB_C_CARD2), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(0x44445A), LV_STATE_PRESSED);
        const char *t = labels[i];
        bool sym = (unsigned char)t[0] >= 0xF0;
        lv_obj_t *l = label(b, sym ? t : _(t), sym ? &aos_sym_28 : aos_font_caption,
                            on ? 0x06201A : AB_C_TEXT);
        lv_obj_center(l);
    }
}

/* a grid of colour swatches */
static void swatches(ab_menu_t *m, lv_obj_t *col, const char *title, int field, const uint32_t *cols, int n,
                     uint32_t current)
{
    section(col, title);
    lv_obj_t *r = row(col, 12);
    for (int i = 0; i < n; i++) {
        bool on = cols[i] == current;
        lv_obj_t *b = choice(m, r, field, i, on);
        lv_obj_set_size(b, 60, 60);
        lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(cols[i]), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(b, on ? 5 : 2, 0);
        lv_obj_set_style_border_color(b, lv_color_hex(on ? AB_C_ACCENT : 0x50505E), 0);
        if (on) {
            lv_obj_t *l = label(b, AOS_SYM_CHECK, &aos_sym_28,
                                ((cols[i] >> 16) * 30 + (cols[i] >> 8 & 255) * 59 + (cols[i] & 255) * 11) / 100 > 150
                                    ? 0x101010 : 0xFFFFFF);
            lv_obj_center(l);
        }
    }
}

static lv_obj_t *action(ab_menu_t *m, lv_obj_t *parent, const char *sym, const char *text, int field, uint32_t bg)
{
    lv_obj_t *b = choice(m, parent, field, 0, false);
    lv_obj_set_height(b, 104);
    lv_obj_set_flex_grow(b, 1);
    lv_obj_set_style_radius(b, 22, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x44445A), LV_STATE_PRESSED);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(b, 4, 0);
    label(b, sym, &aos_sym_44, AB_C_TEXT);
    label(b, text, aos_font_caption, AB_C_TEXT);
    return b;
}

/* ---------------------------------------------------------------------------
 * The tabs
 * ------------------------------------------------------------------------ */

static void tab_game(ab_app_t *a, ab_menu_t *m, lv_obj_t *col)
{
    const ab_game_t *g = ab_play_game(a);
    bool *own = NULL;
    ab_cfg_t *c = ab_play_cfg(a, &own);
    if (g) {
        lv_obj_t *t = label(col, g->title, aos_font_title, AB_C_TEXT);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_width(t, LV_PCT(100));
        if (g->author[0]) label(col, g->author, aos_font_small, AB_C_DIM);
    }
    lv_obj_t *r = row(col, 14);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    action(m, r, AOS_SYM_PLAY, _("Seguir"), F_CONTINUE, AB_C_CARD2);
    action(m, r, AOS_SYM_RESTART, _("Reiniciar"), F_RESET, AB_C_CARD2);
    action(m, r, AOS_SYM_CLOSE, _("Salir"), F_QUIT, 0x5A2026);

    static const char *const VOL[] = { N_("Mudo"), "1", "2", "3", "4" };
    seg(m, col, _("Volumen"), F_VOLUME, VOL, 5, NULL, c->volume);

    static const char *const OWN[] = { N_("Todos los juegos"), N_("Sólo este juego") };
    seg(m, col, _("Estos ajustes valen para"), F_OWN, OWN, 2, NULL, *own ? 1 : 0);

    lv_obj_t *hint = label(col, _("Joystick: A elige, B vuelve, START sigue jugando."), aos_font_caption, AB_C_DIM);
    lv_obj_set_width(hint, LV_PCT(100));
    lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_pad_top(hint, 18, 0);
}

static void tab_picture(ab_app_t *a, ab_menu_t *m, lv_obj_t *col)
{
    ab_cfg_t *c = ab_play_cfg(a, NULL);
    section(col, _("Paleta"));
    lv_obj_t *r = row(col, 12);
    for (int p = 0; p < AB_PAL_N; p++) {
        ab_cfg_t t = *c;
        t.palette = (uint8_t)p;
        uint32_t paper, ink;
        ab_cfg_colors(&t, &paper, &ink);
        bool on = c->palette == p;
        lv_obj_t *b = choice(m, r, F_PALETTE, p, on);
        lv_obj_set_size(b, m->land ? 182 : 150, 92);
        lv_obj_set_style_radius(b, 16, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(paper), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(b, on ? 5 : 2, 0);
        lv_obj_set_style_border_color(b, lv_color_hex(on ? AB_C_ACCENT : 0x50505E), 0);
        lv_obj_t *l = label(b, _(ab_palette_name(p)), aos_font_caption, ink);
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_width(l, (m->land ? 182 : 150) - 20);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(l);
    }
    if (c->palette == AB_PAL_CUSTOM) {
        swatches(m, col, _("Tinta (lo encendido)"), F_INK, INKS, INKS_N, c->ink);
        swatches(m, col, _("Fondo (lo apagado)"), F_PAPER, INKS, INKS_N, c->paper);
    }
    static const char *const GRID[] = { N_("No"), N_("Suave"), N_("Marcada") };
    seg(m, col, _("Grilla de LCD"), F_GRID, GRID, 3, NULL, c->grid);
    static const char *const SCAN[] = { N_("No"), N_("Suaves"), N_("Marcadas") };
    seg(m, col, _("Líneas de barrido"), F_SCAN, SCAN, 3, NULL, c->scan);
    static const char *const GHOST[] = { N_("No"), N_("Poco"), N_("Medio"), N_("Mucho") };
    seg(m, col, _("Fantasma (estela de LCD)"), F_GHOST, GHOST, 4, NULL, c->ghost);
    static const char *const BR[] = { "60%", "80%", "100%", "120%", "140%" };
    static const int BRV[] = { 60, 80, 100, 120, 140 };
    seg(m, col, _("Brillo"), F_BRIGHT, BR, 5, BRV, c->bright);
    static const char *const SC[] = { N_("Entera (nítida)"), N_("Llenar") };
    seg(m, col, _("Escala"), F_SCALE, SC, 2, NULL, c->scale);
}

static void tab_console(ab_app_t *a, ab_menu_t *m, lv_obj_t *col)
{
    ab_cfg_t *c = ab_play_cfg(a, NULL);
    swatches(m, col, _("Cuerpo"), F_BODY, SWATCH, SWATCH_N, c->body);
    swatches(m, col, _("Botones A y B"), F_KEYS, SWATCH, SWATCH_N, c->keys);
    swatches(m, col, _("Cruz"), F_DPAD, SWATCH, SWATCH_N, c->dpad);
    static const char *const SZ[] = { N_("Chicos"), N_("Medianos"), N_("Grandes") };
    seg(m, col, _("Tamaño de los controles"), F_SIZE, SZ, 3, NULL, c->size);
    static const char *const POS[] = { AOS_SYM_CHEVRON_UP AOS_SYM_CHEVRON_UP, AOS_SYM_CHEVRON_UP, AOS_SYM_MINUS,
                                       AOS_SYM_CHEVRON_DOWN, AOS_SYM_CHEVRON_DOWN AOS_SYM_CHEVRON_DOWN };
    static const int POSV[] = { -2, -1, 0, 1, 2 };
    seg(m, col, m->land ? _("Altura de los controles (acostada)") : _("Altura de los controles (de pie)"),
        F_POS, POS, 5, POSV, m->land ? c->pos_h : c->pos_v);
    if (m->land) {
        static const char *const SW[] = { N_("Cruz a la izquierda"), N_("Cruz a la derecha") };
        seg(m, col, _("Lados"), F_SWAP, SW, 2, NULL, c->swap ? 1 : 0);
    }
}

static void tab_cb(lv_event_t *e);

static void build_tab(ab_app_t *a, int keep_sel)
{
    ab_menu_t *m = M_of(a);
    lv_obj_clean(m->col);
    m->n = 0;
    for (int i = 0; i < TAB_N; i++) {
        bool on = i == m->tab;
        lv_obj_set_style_bg_color(m->tabs[i], lv_color_hex(on ? AB_C_ACCENT : AB_C_CARD), 0);
        lv_obj_t *l = lv_obj_get_child(m->tabs[i], 0);
        if (l) lv_obj_set_style_text_color(l, lv_color_hex(on ? 0x06201A : AB_C_TEXT), 0);
        add_item(m, m->tabs[i]);
    }
    switch (m->tab) {
    case TAB_GAME: tab_game(a, m, m->col); break;
    case TAB_PICTURE: tab_picture(a, m, m->col); break;
    default: tab_console(a, m, m->col); break;
    }
    lv_obj_t *pad_bottom = plain(m->col);
    lv_obj_set_size(pad_bottom, 10, 30);
    if (m->shown) mark(m, false);
    m->sel = keep_sel >= 0 && keep_sel < m->n ? keep_sel : (m->n > TAB_N ? TAB_N : 0);
    if (m->shown) mark(m, true);
}

/* ---------------------------------------------------------------------------
 * Choosing
 * ------------------------------------------------------------------------ */

static void save(ab_app_t *a)
{
    const ab_game_t *g = ab_play_game(a);
    bool *own = NULL;
    ab_cfg_t *c = ab_play_cfg(a, &own);
    if (!g || !c) return;
    ab_cfg_save(g->key, c, *own);
}

static int index_of(ab_menu_t *m, lv_obj_t *o)
{
    for (int i = 0; i < m->n; i++)
        if (m->items[i] == o) return i;
    return -1;
}

static void choice_cb(lv_event_t *e)
{
    ab_app_t *a = lv_event_get_user_data(e);
    ab_menu_t *m = M_of(a);
    if (!m || !m->open) return;
    lv_obj_t *o = lv_event_get_current_target(e);
    intptr_t ud = (intptr_t)lv_obj_get_user_data(o);
    int field = (int)(ud >> 16), v = (int)(int16_t)(ud & 0xFFFF);
    bool *own = NULL;
    ab_cfg_t *c = ab_play_cfg(a, &own);
    if (!c) return;
    int sel = index_of(m, o);
    bool rebuild = true, apply = true;
    switch (field) {
    case F_PALETTE: c->palette = (uint8_t)v; break;
    case F_INK: c->ink = INKS[v]; break;
    case F_PAPER: c->paper = INKS[v]; break;
    case F_GRID: c->grid = (uint8_t)v; break;
    case F_SCAN: c->scan = (uint8_t)v; break;
    case F_GHOST: c->ghost = (uint8_t)v; break;
    case F_BRIGHT: c->bright = (uint8_t)v; break;
    case F_SCALE: c->scale = (uint8_t)v; break;
    case F_BODY: c->body = SWATCH[v]; break;
    case F_KEYS: c->keys = SWATCH[v]; break;
    case F_DPAD: c->dpad = SWATCH[v]; break;
    case F_SIZE: c->size = (uint8_t)v; break;
    case F_POS: if (m->land) c->pos_h = (int8_t)v; else c->pos_v = (int8_t)v; break;
    case F_SWAP: c->swap = v != 0; break;
    case F_VOLUME: c->volume = (uint8_t)v; break;
    case F_OWN: {
        const ab_game_t *g = ab_play_game(a);
        *own = v != 0;
        if (!*own && g) {
            /* back to everyone's: this game takes the global settings again */
            ab_cfg_save(g->key, c, false);
            ab_cfg_load(NULL, c);
            break;
        }
        break;
    }
    case F_CONTINUE: m->close_req = 1; rebuild = apply = false; break;
    case F_RESET: ab_play_reset(a); m->close_req = 1; rebuild = apply = false; break;
    case F_QUIT: m->close_req = 2; rebuild = apply = false; break;
    default: rebuild = apply = false; break;
    }
    if (apply) {
        save(a);
        ab_play_apply(a);
    }
    /* not here: this button is one of those the rebuild deletes */
    if (rebuild) m->rebuild = 1 + (sel < 0 ? 0 : sel);
}

static void tab_cb(lv_event_t *e)
{
    ab_app_t *a = lv_event_get_user_data(e);
    ab_menu_t *m = M_of(a);
    lv_obj_t *o = lv_event_get_current_target(e);
    for (int i = 0; i < TAB_N; i++) {
        if (m->tabs[i] == o && m->tab != i) {
            m->tab = i;
            m->rebuild = 1 + i;
            m->to_top = true;
        }
    }
}

/* ---------------------------------------------------------------------------
 * The sheet
 * ------------------------------------------------------------------------ */

static void sheet_build(ab_app_t *a)
{
    ab_menu_t *m = M_of(a);
    int x, y, w, h;
    ab_play_sheet_area(a, &x, &y, &w, &h);
    m->land = lv_obj_get_width(a->root) > lv_obj_get_height(a->root);
    if (m->sheet) lv_obj_delete(m->sheet);
    m->sheet = plain(a->root);
    lv_obj_set_pos(m->sheet, x, y);
    lv_obj_set_size(m->sheet, w, h);
    lv_obj_set_style_bg_color(m->sheet, lv_color_hex(AB_C_BG), 0);
    lv_obj_set_style_bg_opa(m->sheet, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(m->sheet, m->land ? 0 : 28, 0);
    lv_obj_add_flag(m->sheet, LV_OBJ_FLAG_CLICKABLE);     /* the console under it takes no taps */

    /* the tabs */
    lv_obj_t *bar = plain(m->sheet);
    lv_obj_set_pos(bar, 24, 20);
    lv_obj_set_size(bar, w - 48, 72);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(bar, 12, 0);
    lv_obj_add_flag(bar, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    static const char *const NAMES[TAB_N] = { N_("Juego"), N_("Imagen"), N_("Consola") };
    for (int i = 0; i < TAB_N; i++) {
        lv_obj_t *t = plain(bar);
        lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_height(t, 64);
        lv_obj_set_flex_grow(t, 1);
        lv_obj_set_style_radius(t, 32, 0);
        lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
        lv_obj_t *l = label(t, _(NAMES[i]), aos_font_body, AB_C_TEXT);
        lv_obj_center(l);
        lv_obj_add_event_cb(t, tab_cb, LV_EVENT_CLICKED, a);
        m->tabs[i] = t;
    }

    m->col = plain(m->sheet);
    lv_obj_set_pos(m->col, 0, 100);
    lv_obj_set_size(m->col, w, h - 100);
    lv_obj_add_flag(m->col, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(m->col, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(m->col, LV_DIR_VER);
    lv_obj_set_flex_flow(m->col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_left(m->col, 24, 0);
    lv_obj_set_style_pad_right(m->col, 24, 0);
    lv_obj_set_style_pad_top(m->col, 6, 0);
    lv_obj_set_style_pad_row(m->col, 6, 0);
    build_tab(a, -1);
}

void ab_menu_open(ab_app_t *a)
{
    ab_menu_t *m = M_of(a);
    if (!m) {
        m = lv_malloc_zeroed(sizeof *m);
        if (!m) return;
        a->M = m;
    }
    m->a = a;
    m->open = true;
    m->close_req = 0;
    m->rebuild = 0;
    m->sheet = NULL;
    m->shown = false;
    m->n = 0;
    m->sel = 0;
    sheet_build(a);
    aos_pad_reset(&m->pad, lv_tick_get());
}

void ab_menu_close(ab_app_t *a)
{
    ab_menu_t *m = M_of(a);
    if (!m || !m->open) return;
    m->open = false;
    m->n = 0;
    if (m->sheet) lv_obj_delete(m->sheet);
    m->sheet = NULL;
    m->col = NULL;
}

bool ab_menu_is_open(ab_app_t *a)
{
    ab_menu_t *m = M_of(a);
    return m && m->open;
}

void ab_menu_resize(ab_app_t *a)
{
    ab_menu_t *m = M_of(a);
    if (!m || !m->open) return;
    int x, y, w, h;
    ab_play_sheet_area(a, &x, &y, &w, &h);
    bool land = lv_obj_get_width(a->root) > lv_obj_get_height(a->root);
    if (land != m->land || !m->sheet) {
        int sel = m->sel;
        sheet_build(a);
        nav_set(m, sel);
        return;
    }
    lv_obj_set_pos(m->sheet, x, y);
    lv_obj_set_size(m->sheet, w, h);
    lv_obj_set_size(m->col, w, h - 100);
}

void ab_menu_step(ab_app_t *a)
{
    ab_menu_t *m = M_of(a);
    if (!m || !m->open) return;
    if (m->close_req) {
        int r = m->close_req;
        m->close_req = 0;
        ab_menu_close(a);
        if (r == 2) ab_play_close(a);
        else ab_play_resume(a);
        return;
    }
    if (m->rebuild) {
        int keep = m->rebuild - 1;
        m->rebuild = 0;
        int32_t sy = m->to_top ? 0 : lv_obj_get_scroll_y(m->col);
        m->to_top = false;
        build_tab(a, keep);
        lv_obj_update_layout(m->col);
        lv_obj_scroll_to_y(m->col, sy, LV_ANIM_OFF);
        return;
    }
    aos_pad_update(&m->pad, lv_tick_get());
    if (aos_pad_pressed(&m->pad, AOS_PAD_B | AOS_PAD_START)) {
        ab_menu_close(a);
        ab_play_resume(a);
        return;
    }
    /* L and R change the tab */
    if (aos_pad_pressed(&m->pad, AOS_PAD_L | AOS_PAD_R)) {
        m->tab = (m->tab + (aos_pad_pressed(&m->pad, AOS_PAD_R) ? 1 : TAB_N - 1)) % TAB_N;
        m->rebuild = 1 + m->tab;
        m->to_top = true;
        return;
    }
    uint32_t dirs = m->pad.repeat & AOS_PAD_DIRS;
    bool click = aos_pad_pressed(&m->pad, AOS_PAD_A);
    if (!m->n || (!dirs && !click)) return;
    if (!m->shown) {
        /* the first press only shows where it is */
        m->shown = true;
        mark(m, true);
        return;
    }
    if (dirs) {
        int before = m->sel;
        nav_move(m, dirs);
        if (m->sel != before && m->sel >= TAB_N) lv_obj_scroll_to_view_recursive(m->items[m->sel], LV_ANIM_ON);
    } else if (click) {
        lv_obj_send_event(m->items[m->sel], LV_EVENT_CLICKED, NULL);
    }
}
