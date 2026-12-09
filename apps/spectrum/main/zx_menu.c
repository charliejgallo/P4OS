/*
 * P4OS - ZX Spectrum: the pause menu.
 *
 * A sheet beside the paused game, never over its picture (below it
 * upright, to its right lying down), so that what is chosen is seen at
 * once on the game's own last frame. Four tabs:
 *
 *   Juego      continue, start over, quit; the tape (play, stop, rewind,
 *              the fast load, hearing it); the volume; whether the
 *              settings are this program's own or everyone's;
 *   Imagen     the palette, scanlines, a CRT's mask, brightness, how much
 *              border, the scale;
 *   Máquina    the model (48K, 128K, +2, +2A, +3, or the file's), and
 *              the joystick interface;
 *   Controles  when the keyboard shows itself on the screen, the stick on
 *              the screen, and the keys the gamepad's B, L and R press.
 *
 * Every choice is saved at once (zx_cfg_save). Opened by the toolbar's
 * key, the back gesture, START on a gamepad or Esc; B, START or the back
 * gesture close it. The gamepad's d-pad and A go through it (the nearest
 * button that way, an outline, A clicks); L and R change the tab.
 */
#include "zx.h"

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

enum { TAB_GAME, TAB_PICTURE, TAB_MACHINE, TAB_CONTROLS, TAB_N };

/* what a choice button changes */
enum {
    F_PALETTE, F_SCAN, F_MASK, F_BRIGHT, F_BORDER, F_SCALE,
    F_MODEL, F_JOY, F_FAST, F_TAPESND, F_VOLUME, F_OWN, F_OSK, F_TOUCHJOY, F_PICK, F_KEY,
    F_CONTINUE, F_RESET, F_QUIT, F_NEWMODEL, F_TAPE_PLAY, F_TAPE_STOP, F_TAPE_REWIND,
};

#define ITEMS_MAX 96

struct zx_menu {
    zx_app_t      *a;
    lv_obj_t      *sheet;
    lv_obj_t      *col;
    lv_obj_t      *tabs[TAB_N];
    int            tab;
    lv_obj_t      *items[ITEMS_MAX];
    int            n;
    int            sel;
    bool           shown;
    aos_pad_t      pad;
    bool           open;
    bool           land;
    int            close_req;           /* 1: continue, 2: quit */
    int            rebuild;
    bool           to_top;
    int            pick;                /* the gamepad button whose key is chosen: 0 B, 1 L, 2 R */
};

static zx_menu_t *M_of(zx_app_t *a) { return a->M; }

/* ---------------------------------------------------------------------------
 * The gamepad's outline
 * ------------------------------------------------------------------------ */

static void mark(zx_menu_t *m, bool on)
{
    if (m->sel < 0 || m->sel >= m->n) return;
    lv_obj_t *o = m->items[m->sel];
    if (!o || !lv_obj_is_valid(o)) return;
    lv_obj_set_style_outline_width(o, on ? 5 : 0, 0);
    lv_obj_set_style_outline_pad(o, on ? 4 : 0, 0);
    lv_obj_set_style_outline_color(o, lv_color_white(), 0);
    lv_obj_set_style_outline_opa(o, LV_OPA_COVER, 0);
}

static void nav_set(zx_menu_t *m, int sel)
{
    if (m->shown) mark(m, false);
    m->sel = sel >= 0 && sel < m->n ? sel : 0;
    if (m->shown) mark(m, true);
}

static void nav_move(zx_menu_t *m, uint32_t dirs)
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
        int32_t d = along + across * 3;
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

static void add_item(zx_menu_t *m, lv_obj_t *o)
{
    if (m->n < ITEMS_MAX) m->items[m->n++] = o;
}

static void choice_cb(lv_event_t *e);

static lv_obj_t *choice(zx_menu_t *m, lv_obj_t *parent, int field, int value)
{
    lv_obj_t *b = plain(parent);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_user_data(b, (void *)(intptr_t)(field << 16 | (value & 0xFFFF)));
    lv_obj_add_event_cb(b, choice_cb, LV_EVENT_CLICKED, m->a);
    add_item(m, b);
    return b;
}

static lv_obj_t *section(lv_obj_t *col, const char *text)
{
    lv_obj_t *l = label(col, text, aos_font_small, ZX_C_DIM);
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
    lv_obj_set_style_pad_all(r, 10, 0);
    return r;
}

static void note(lv_obj_t *col, const char *text)
{
    lv_obj_t *h = label(col, text, aos_font_caption, ZX_C_DIM);
    lv_obj_set_width(h, LV_PCT(100));
    lv_label_set_long_mode(h, LV_LABEL_LONG_MODE_WRAP);
}

/* a row of text options, as many as fit side by side */
static void seg(zx_menu_t *m, lv_obj_t *col, const char *title, int field, const char *const *labels, int n,
                const int *values, int current)
{
    if (title) section(col, title);
    lv_obj_t *r = row(col, 10);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    for (int i = 0; i < n; i++) {
        int v = values ? values[i] : i;
        bool on = v == current;
        lv_obj_t *b = choice(m, r, field, v);
        lv_obj_set_height(b, 64);
        lv_obj_set_flex_grow(b, 1);
        lv_obj_set_style_radius(b, 16, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(on ? ZX_C_ACCENT : ZX_C_CARD2), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(0x44445A), LV_STATE_PRESSED);
        const char *t = labels[i];
        bool sym = (unsigned char)t[0] >= 0xF0;
        lv_obj_t *l = label(b, sym ? t : _(t), sym ? &aos_sym_28 : aos_font_caption, on ? 0x04202C : ZX_C_TEXT);
        lv_obj_center(l);
    }
}

static lv_obj_t *action(zx_menu_t *m, lv_obj_t *parent, const char *sym, const char *text, int field, uint32_t bg)
{
    lv_obj_t *b = choice(m, parent, field, 0);
    lv_obj_set_height(b, 104);
    lv_obj_set_flex_grow(b, 1);
    lv_obj_set_style_radius(b, 22, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x44445A), LV_STATE_PRESSED);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(b, 4, 0);
    label(b, sym, &aos_sym_44, ZX_C_TEXT);
    label(b, text, aos_font_caption, ZX_C_TEXT);
    return b;
}

/* ---------------------------------------------------------------------------
 * The tabs
 * ------------------------------------------------------------------------ */

static const char *const YESNO[] = { N_("No"), N_("Sí") };

static void tab_game(zx_app_t *a, zx_menu_t *m, lv_obj_t *col)
{
    const zx_game_t *g = zx_play_game(a);
    bool *own = NULL;
    zx_cfg_t *c = zx_play_cfg(a, &own);
    if (g) {
        lv_obj_t *t = label(col, g->title, aos_font_title, ZX_C_TEXT);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_width(t, LV_PCT(100));
        char sub[80];
        snprintf(sub, sizeof sub, "ZX Spectrum %s%s%s", zx_model_name(zx_run_model()), g->kind ? "  ·  " : "",
                 zx_kind_name(g->kind));
        label(col, sub, aos_font_small, ZX_C_DIM);
    }
    lv_obj_t *r = row(col, 14);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    action(m, r, AOS_SYM_PLAY, _("Seguir"), F_CONTINUE, ZX_C_CARD2);
    action(m, r, AOS_SYM_RESTART, _("Reiniciar"), F_RESET, ZX_C_CARD2);
    action(m, r, AOS_SYM_CLOSE, _("Salir"), F_QUIT, 0x5A2026);

    bool playing = false, turbo = false;
    int pm = 0;
    if (zx_run_tape(&playing, &pm, &turbo)) {
        char t[64];
        snprintf(t, sizeof t, "%s  %d%%", _("Cinta"), pm / 10);
        section(col, t);
        lv_obj_t *tr = row(col, 14);
        lv_obj_set_flex_flow(tr, LV_FLEX_FLOW_ROW);
        if (playing) action(m, tr, AOS_SYM_STOP, _("Parar"), F_TAPE_STOP, 0x1E6A40);
        else action(m, tr, AOS_SYM_PLAY, _("Reproducir"), F_TAPE_PLAY, ZX_C_CARD2);
        action(m, tr, AOS_SYM_SKIP_PREVIOUS, _("Rebobinar"), F_TAPE_REWIND, ZX_C_CARD2);
        seg(m, col, _("Carga rápida"), F_FAST, YESNO, 2, NULL, c->fast);
        seg(m, col, _("Escuchar la cinta"), F_TAPESND, YESNO, 2, NULL, c->tape_snd);
    }

    static const char *const VOL[] = { N_("Mudo"), "1", "2", "3", "4" };
    seg(m, col, _("Volumen"), F_VOLUME, VOL, 5, NULL, c->volume);

    static const char *const OWN[] = { N_("Todos los programas"), N_("Sólo este") };
    seg(m, col, _("Estos ajustes valen para"), F_OWN, OWN, 2, NULL, *own ? 1 : 0);

    lv_obj_t *hint = label(col, _("Joystick: A elige, B vuelve, START sigue jugando."), aos_font_caption, ZX_C_DIM);
    lv_obj_set_width(hint, LV_PCT(100));
    lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_pad_top(hint, 18, 0);
}

static void tab_picture(zx_app_t *a, zx_menu_t *m, lv_obj_t *col)
{
    zx_cfg_t *c = zx_play_cfg(a, NULL);
    section(col, _("Colores"));
    lv_obj_t *r = row(col, 12);
    int bw = m->land ? 176 : 196;
    for (int p = 0; p < ZX_PAL_N; p++) {
        uint32_t pal[16];
        zx_palette(p, pal);
        bool on = c->palette == p;
        lv_obj_t *b = choice(m, r, F_PALETTE, p);
        lv_obj_set_size(b, bw, 92);
        lv_obj_set_style_radius(b, 16, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(ZX_C_CARD2), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(b, on ? 5 : 2, 0);
        lv_obj_set_style_border_color(b, lv_color_hex(on ? ZX_C_ACCENT : 0x50505E), 0);
        lv_obj_set_style_clip_corner(b, true, 0);
        /* the eight bright colours in a strip */
        for (int i = 0; i < 8; i++) {
            lv_obj_t *s = plain(b);
            lv_obj_remove_flag(s, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_size(s, (bw - 4) / 8 + 1, 26);
            lv_obj_set_pos(s, i * (bw - 4) / 8, 92 - 4 - 26);
            lv_obj_set_style_bg_color(s, lv_color_hex(pal[8 + i]), 0);
            lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
        }
        lv_obj_t *l = label(b, _(zx_palette_name(p)), aos_font_caption, ZX_C_TEXT);
        lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 12);
    }
    static const char *const SCAN[] = { N_("No"), N_("Suaves"), N_("Marcadas") };
    seg(m, col, _("Líneas de barrido"), F_SCAN, SCAN, 3, NULL, c->scan);
    static const char *const MASK[] = { N_("No"), N_("Suave"), N_("Marcada") };
    seg(m, col, _("Máscara de televisor"), F_MASK, MASK, 3, NULL, c->mask);
    static const char *const BR[] = { "60%", "80%", "100%", "120%", "140%" };
    static const int BRV[] = { 60, 80, 100, 120, 140 };
    seg(m, col, _("Brillo"), F_BRIGHT, BR, 5, BRV, c->bright);
    static const char *const BRD[] = { N_("Entero"), N_("Normal"), N_("Fino"), N_("Sin borde") };
    seg(m, col, _("Borde"), F_BORDER, BRD, 4, NULL, c->border);
    static const char *const SC[] = { N_("Entera (nítida)"), N_("Llenar") };
    seg(m, col, _("Escala"), F_SCALE, SC, 2, NULL, c->scale);
}

static void tab_machine(zx_app_t *a, zx_menu_t *m, lv_obj_t *col)
{
    zx_cfg_t *c = zx_play_cfg(a, NULL);
    const zx_game_t *g = zx_play_game(a);
    static const char *const MODEL[] = { N_("Automático"), "48K", "128K", "+2", "+2A", "+3" };
    static const int MODELV[] = { ZX_MODEL_AUTO, ZX_48K, ZX_128K, ZX_PLUS2, ZX_PLUS2A, ZX_PLUS3 };
    section(col, _("Modelo"));
    lv_obj_t *r = row(col, 10);
    for (int i = 0; i < 6; i++) {
        bool on = c->model == MODELV[i];
        lv_obj_t *b = choice(m, r, F_MODEL, MODELV[i]);
        lv_obj_set_size(b, m->land ? 176 : 210, 64);
        lv_obj_set_style_radius(b, 16, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(on ? ZX_C_ACCENT : ZX_C_CARD2), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_t *l = label(b, i ? MODEL[i] : _(MODEL[i]), aos_font_caption, on ? 0x04202C : ZX_C_TEXT);
        lv_obj_center(l);
    }
    note(col, g && (g->kind == ZX_K_Z80 || g->kind == ZX_K_SNA)
                  ? _("Un snapshot corre siempre en la máquina donde se sacó.")
                  : g && g->kind == ZX_K_DSK ? _("Un disco corre siempre en el +3.")
                                             : _("Automático: un 128K para las cintas. El cambio vale al cargar "
                                                 "de nuevo."));
    lv_obj_t *rr = row(col, 14);
    lv_obj_set_flex_flow(rr, LV_FLEX_FLOW_ROW);
    action(m, rr, AOS_SYM_RESTART, _("Cargar de nuevo"), F_NEWMODEL, ZX_C_CARD2);

    static const char *const JOY[] = { "Kempston", "Sinclair 1", "Sinclair 2", N_("Cursor"), "QAOP" };
    section(col, _("Interfaz del joystick"));
    lv_obj_t *jr = row(col, 10);
    for (int i = 0; i < ZX_JOY_N; i++) {
        bool on = c->joy == i;
        lv_obj_t *b = choice(m, jr, F_JOY, i);
        lv_obj_set_size(b, m->land ? 176 : 210, 64);
        lv_obj_set_style_radius(b, 16, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(on ? ZX_C_ACCENT : ZX_C_CARD2), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_t *l = label(b, i == ZX_JOY_CURSOR ? _(JOY[i]) : JOY[i], aos_font_caption, on ? 0x04202C : ZX_C_TEXT);
        lv_obj_center(l);
    }
    note(col, _("Sinclair 1: 6 7 8 9 0. Sinclair 2: 1 2 3 4 5. Cursor: 5 6 7 8 0. QAOP: Q A O P y espacio."));
}

static void tab_controls(zx_app_t *a, zx_menu_t *m, lv_obj_t *col)
{
    zx_cfg_t *c = zx_play_cfg(a, NULL);
    static const char *const OSK[] = { N_("Siempre"), N_("Nunca"), N_("Sin teclado físico") };
    seg(m, col, _("Teclado en pantalla"), F_OSK, OSK, 3, NULL, c->osk);
    note(col, _("Con \"Sin teclado físico\", se oculta solo cuando hay un teclado enchufado en la placa. La "
                "tecla Teclado de la barra lo muestra y lo oculta igual."));
    seg(m, col, _("Joystick en pantalla"), F_TOUCHJOY, YESNO, 2, NULL, c->touch_joy);

    static const char *const PICK[] = { N_("Botón B"), N_("Botón L"), N_("Botón R") };
    seg(m, col, _("Teclas en los botones del joystick"), F_PICK, PICK, 3, NULL, m->pick);
    uint8_t cur = m->pick == 0 ? c->key_b : m->pick == 1 ? c->key_l : c->key_r;
    lv_obj_t *r = row(col, 8);
    int kw = m->land ? 52 : 56;
    for (int i = -1; i < ZX_OSK_KEYS; i++) {
        uint8_t code = i < 0 ? ZXK_NONE : zx_osk_code(i);
        bool on = code == cur;
        lv_obj_t *b = choice(m, r, F_KEY, code);
        const char *n = i < 0 ? _("Fuego") : zx_key_name(code);
        bool wide = i < 0 || strlen(n) > 2;
        lv_obj_set_size(b, wide ? kw * 2 + 8 : kw, 56);
        lv_obj_set_style_radius(b, 10, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(on ? ZX_C_ACCENT : ZX_C_CARD2), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        const char *shown = code == ZXK_CAPS ? "CAPS" : code == ZXK_SYM ? "SYMB" : n;
        lv_obj_t *l = label(b, shown, aos_font_caption, on ? 0x04202C : ZX_C_TEXT);
        lv_obj_center(l);
    }
    note(col, _("A es el fuego del joystick; START abre este menú."));
}

static void tab_cb(lv_event_t *e);

static void build_tab(zx_app_t *a, int keep_sel)
{
    zx_menu_t *m = M_of(a);
    lv_obj_clean(m->col);
    m->n = 0;
    for (int i = 0; i < TAB_N; i++) {
        bool on = i == m->tab;
        lv_obj_set_style_bg_color(m->tabs[i], lv_color_hex(on ? ZX_C_ACCENT : ZX_C_CARD), 0);
        lv_obj_t *l = lv_obj_get_child(m->tabs[i], 0);
        if (l) lv_obj_set_style_text_color(l, lv_color_hex(on ? 0x04202C : ZX_C_TEXT), 0);
        add_item(m, m->tabs[i]);
    }
    switch (m->tab) {
    case TAB_GAME: tab_game(a, m, m->col); break;
    case TAB_PICTURE: tab_picture(a, m, m->col); break;
    case TAB_MACHINE: tab_machine(a, m, m->col); break;
    default: tab_controls(a, m, m->col); break;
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

static void save(zx_app_t *a)
{
    const zx_game_t *g = zx_play_game(a);
    bool *own = NULL;
    zx_cfg_t *c = zx_play_cfg(a, &own);
    if (!g || !c) return;
    zx_cfg_save(g->key, c, *own);
}

static int index_of(zx_menu_t *m, lv_obj_t *o)
{
    for (int i = 0; i < m->n; i++)
        if (m->items[i] == o) return i;
    return -1;
}

static void choice_cb(lv_event_t *e)
{
    zx_app_t *a = lv_event_get_user_data(e);
    zx_menu_t *m = M_of(a);
    if (!m || !m->open) return;
    lv_obj_t *o = lv_event_get_current_target(e);
    intptr_t ud = (intptr_t)lv_obj_get_user_data(o);
    int field = (int)(ud >> 16), v = (int)(ud & 0xFFFF);
    bool *own = NULL;
    zx_cfg_t *c = zx_play_cfg(a, &own);
    if (!c) return;
    int sel = index_of(m, o);
    bool rebuild = true, apply = true;
    switch (field) {
    case F_PALETTE: c->palette = (uint8_t)v; break;
    case F_SCAN: c->scan = (uint8_t)v; break;
    case F_MASK: c->mask = (uint8_t)v; break;
    case F_BRIGHT: c->bright = (uint8_t)v; break;
    case F_BORDER: c->border = (uint8_t)v; break;
    case F_SCALE: c->scale = (uint8_t)v; break;
    case F_MODEL: c->model = (uint8_t)v; break;
    case F_JOY: c->joy = (uint8_t)v; break;
    case F_FAST: c->fast = (uint8_t)v; break;
    case F_TAPESND: c->tape_snd = (uint8_t)v; break;
    case F_VOLUME: c->volume = (uint8_t)v; break;
    case F_OSK: c->osk = (uint8_t)v; break;
    case F_TOUCHJOY: c->touch_joy = (uint8_t)v; break;
    case F_PICK: m->pick = v; apply = false; break;
    case F_KEY:
        if (m->pick == 0) c->key_b = (uint8_t)v;
        else if (m->pick == 1) c->key_l = (uint8_t)v;
        else c->key_r = (uint8_t)v;
        break;
    case F_OWN: {
        const zx_game_t *g = zx_play_game(a);
        *own = v != 0;
        if (!*own && g) {
            /* back to everyone's: this program takes the global settings again */
            zx_cfg_save(g->key, c, false);
            zx_cfg_load(NULL, c);
        }
        break;
    }
    case F_CONTINUE: m->close_req = 1; rebuild = apply = false; break;
    case F_RESET: zx_play_reset(a, false); m->close_req = 1; rebuild = apply = false; break;
    case F_NEWMODEL: zx_play_reset(a, true); m->close_req = 1; rebuild = apply = false; break;
    case F_QUIT: m->close_req = 2; rebuild = apply = false; break;
    case F_TAPE_PLAY: zx_run_tape_play(true); m->close_req = 1; rebuild = apply = false; break;
    case F_TAPE_STOP: zx_run_tape_play(false); apply = false; break;
    case F_TAPE_REWIND: zx_run_tape_rewind(); apply = false; break;
    default: rebuild = apply = false; break;
    }
    if (apply) {
        save(a);
        zx_play_apply(a);
    }
    if (rebuild) m->rebuild = 1 + (sel < 0 ? 0 : sel);
}

static void tab_cb(lv_event_t *e)
{
    zx_app_t *a = lv_event_get_user_data(e);
    zx_menu_t *m = M_of(a);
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

static void sheet_build(zx_app_t *a)
{
    zx_menu_t *m = M_of(a);
    int x, y, w, h;
    zx_play_sheet_area(a, &x, &y, &w, &h);
    m->land = lv_obj_get_width(a->root) > lv_obj_get_height(a->root);
    if (m->sheet) lv_obj_delete(m->sheet);
    m->sheet = plain(a->root);
    lv_obj_set_pos(m->sheet, x, y);
    lv_obj_set_size(m->sheet, w, h);
    lv_obj_set_style_bg_color(m->sheet, lv_color_hex(ZX_C_BG), 0);
    lv_obj_set_style_bg_opa(m->sheet, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(m->sheet, m->land ? 0 : 28, 0);
    lv_obj_add_flag(m->sheet, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *bar = plain(m->sheet);
    lv_obj_set_pos(bar, 24, 20);
    lv_obj_set_size(bar, w - 48, 72);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(bar, 10, 0);
    lv_obj_add_flag(bar, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    static const char *const NAMES[TAB_N] = { N_("Juego"), N_("Imagen"), N_("Máquina"), N_("Controles") };
    for (int i = 0; i < TAB_N; i++) {
        lv_obj_t *t = plain(bar);
        lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_height(t, 64);
        lv_obj_set_flex_grow(t, 1);
        lv_obj_set_style_radius(t, 32, 0);
        lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
        lv_obj_t *l = label(t, _(NAMES[i]), aos_font_caption, ZX_C_TEXT);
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

void zx_menu_open(zx_app_t *a)
{
    zx_menu_t *m = M_of(a);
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

void zx_menu_close(zx_app_t *a)
{
    zx_menu_t *m = M_of(a);
    if (!m || !m->open) return;
    m->open = false;
    m->n = 0;
    if (m->sheet) lv_obj_delete(m->sheet);
    m->sheet = NULL;
    m->col = NULL;
}

bool zx_menu_is_open(zx_app_t *a)
{
    zx_menu_t *m = M_of(a);
    return m && m->open;
}

void zx_menu_resize(zx_app_t *a)
{
    zx_menu_t *m = M_of(a);
    if (!m || !m->open) return;
    int x, y, w, h;
    zx_play_sheet_area(a, &x, &y, &w, &h);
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

void zx_menu_step(zx_app_t *a)
{
    zx_menu_t *m = M_of(a);
    if (!m || !m->open) return;
    if (m->close_req) {
        int r = m->close_req;
        m->close_req = 0;
        zx_menu_close(a);
        if (r == 2) zx_play_close(a);
        else zx_play_resume(a);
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
        zx_menu_close(a);
        zx_play_resume(a);
        return;
    }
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
