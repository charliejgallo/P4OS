/*
 * P4OS - TI-99/4A: the pause menu.
 *
 * A sheet beside the paused game, never over its picture (below it
 * upright, to its right lying down), so that what is chosen is seen at
 * once on the game's own last frame. Four tabs:
 *
 *   Juego      continue, power off and on, quit; the volume; whether the
 *              settings are this program's own or everyone's;
 *   Imagen     the palette, scanlines, a CRT's mask, brightness, how much
 *              border, the scale;
 *   Máquina    the cartridge in the slot and the disks in DSK1-DSK3 (a
 *              disk changes at once, while the machine runs; a cartridge
 *              starts the machine again), a new blank disk, the 32K
 *              expansion and the disk card, the cartridge chosen in the
 *              console's menu by itself, ALPHA LOCK when it starts;
 *   Controles  when the keyboard shows itself on the screen, the stick on
 *              the screen, the arrows of a real keyboard, which joystick
 *              the first gamepad is, and the keys its B, L and R press.
 *
 * Every choice is saved at once (ti_cfg_save, ti_slots_save). Opened by
 * the toolbar's key, the back gesture, START on a gamepad or Esc; B, START
 * or the back gesture close it. The gamepad's d-pad and A go through it
 * (the nearest button that way, an outline, A clicks); L and R change the
 * tab.
 */
#include "ti.h"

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
    F_MEM32K, F_DISK, F_AUTOSTART, F_ALPHA, F_VOLUME, F_OWN,
    F_OSK, F_TOUCHJOY, F_ARROWS, F_PADJOY, F_PICK, F_KEY,
    F_CONTINUE, F_RESET, F_QUIT, F_RELOAD,
    F_SLOT,                 /* choose what goes in a slot: 0 the cartridge, 1-3 a drive */
    F_CHOOSE,               /* the thing chosen: an index into the list, -1 none, -2 a new disk */
    F_CHOOSE_BACK,
    F_DISK_CART,            /* the cartridge disks go with: this one */
};

#define ITEMS_MAX 120
#define TI_MENU_FIRST TAB_N       /* the first item under the tabs */

struct ti_menu {
    ti_app_t      *a;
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
    int            slot;                /* choosing for a slot: -1 not, 0 the cartridge, 1-3 a drive */
};

static ti_menu_t *M_of(ti_app_t *a) { return a->M; }

/* ---------------------------------------------------------------------------
 * The gamepad's outline
 * ------------------------------------------------------------------------ */

static void mark(ti_menu_t *m, bool on)
{
    if (m->sel < 0 || m->sel >= m->n) return;
    lv_obj_t *o = m->items[m->sel];
    if (!o || !lv_obj_is_valid(o)) return;
    lv_obj_set_style_outline_width(o, on ? 5 : 0, 0);
    lv_obj_set_style_outline_pad(o, on ? 4 : 0, 0);
    lv_obj_set_style_outline_color(o, lv_color_white(), 0);
    lv_obj_set_style_outline_opa(o, LV_OPA_COVER, 0);
}

static void nav_set(ti_menu_t *m, int sel)
{
    if (m->shown) mark(m, false);
    m->sel = sel >= 0 && sel < m->n ? sel : 0;
    if (m->shown) mark(m, true);
}

static void nav_move(ti_menu_t *m, uint32_t dirs)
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

static void add_item(ti_menu_t *m, lv_obj_t *o)
{
    if (m->n < ITEMS_MAX) m->items[m->n++] = o;
}

static void choice_cb(lv_event_t *e);

static lv_obj_t *choice(ti_menu_t *m, lv_obj_t *parent, int field, int value)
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
    lv_obj_t *l = label(col, text, aos_font_small, TI_C_DIM);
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
    lv_obj_t *h = label(col, text, aos_font_caption, TI_C_DIM);
    lv_obj_set_width(h, LV_PCT(100));
    lv_label_set_long_mode(h, LV_LABEL_LONG_MODE_WRAP);
}

/* a row of text options, as many as fit side by side */
static void seg(ti_menu_t *m, lv_obj_t *col, const char *title, int field, const char *const *labels, int n,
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
        lv_obj_set_style_bg_color(b, lv_color_hex(on ? TI_C_ACCENT : TI_C_CARD2), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(0x44445A), LV_STATE_PRESSED);
        const char *t = labels[i];
        bool sym = (unsigned char)t[0] >= 0xF0;
        lv_obj_t *l = label(b, sym ? t : _(t), sym ? &aos_sym_28 : aos_font_caption, on ? TI_C_ON_ACCENT : TI_C_TEXT);
        lv_obj_center(l);
    }
}

static lv_obj_t *action(ti_menu_t *m, lv_obj_t *parent, const char *sym, const char *text, int field, uint32_t bg)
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
    label(b, sym, &aos_sym_44, TI_C_TEXT);
    label(b, text, aos_font_caption, TI_C_TEXT);
    return b;
}

/* ---------------------------------------------------------------------------
 * The tabs
 * ------------------------------------------------------------------------ */

static const char *const YESNO[] = { N_("No"), N_("Sí") };

static const char *slot_title(ti_app_t *a, const char *key)
{
    int n = 0;
    const ti_game_t *list = ti_lib_games(a, &n);
    const ti_game_t *g = ti_find(list, n, key);
    if (g) return g->title;
    const ti_game_t *cur = ti_play_game(a);
    if (cur && key && !strcmp(cur->key, key)) return cur->title;
    /* not in the list yet (a disk just made): its key, '_' as spaces */
    static char t[TI_NAME_MAX];
    snprintf(t, sizeof t, "%s", key ? key : "");
    for (char *p = t; *p; p++)
        if (*p == '_') *p = ' ';
    return t;
}

static void tab_game(ti_app_t *a, ti_menu_t *m, lv_obj_t *col)
{
    const ti_game_t *g = ti_play_game(a);
    bool *own = NULL;
    ti_cfg_t *c = ti_play_cfg(a, &own);
    ti_slots_t *sl = ti_play_slots(a);
    if (g) {
        lv_obj_t *t = label(col, g->title, aos_font_title, TI_C_TEXT);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_width(t, LV_PCT(100));
        char sub[200];
        int k = snprintf(sub, sizeof sub, "TI-99/4A");
        if (sl && sl->cart[0]) k += snprintf(sub + k, sizeof sub - (size_t)k, "  ·  %s", slot_title(a, sl->cart));
        for (int d = 0; sl && d < 3 && k < (int)sizeof sub - 8; d++)
            if (sl->dsk[d][0]) k += snprintf(sub + k, sizeof sub - (size_t)k, "  ·  DSK%d", d + 1);
        lv_obj_t *st = label(col, sub, aos_font_small, TI_C_DIM);
        lv_label_set_long_mode(st, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_width(st, LV_PCT(100));
    }
    lv_obj_t *r = row(col, 14);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    action(m, r, AOS_SYM_PLAY, _("Seguir"), F_CONTINUE, TI_C_CARD2);
    action(m, r, AOS_SYM_RESTART, _("Reiniciar"), F_RESET, TI_C_CARD2);
    action(m, r, AOS_SYM_CLOSE, _("Salir"), F_QUIT, 0x5A2026);

    static const char *const VOL[] = { N_("Mudo"), "1", "2", "3", "4" };
    seg(m, col, _("Volumen"), F_VOLUME, VOL, 5, NULL, c->volume);

    static const char *const OWN[] = { N_("Todos los programas"), N_("Sólo este") };
    seg(m, col, _("Estos ajustes valen para"), F_OWN, OWN, 2, NULL, *own ? 1 : 0);

    lv_obj_t *hint = label(col, _("Joystick: A elige, B vuelve, START sigue jugando."), aos_font_caption, TI_C_DIM);
    lv_obj_set_width(hint, LV_PCT(100));
    lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_pad_top(hint, 18, 0);
}

static void tab_picture(ti_app_t *a, ti_menu_t *m, lv_obj_t *col)
{
    ti_cfg_t *c = ti_play_cfg(a, NULL);
    section(col, _("Colores"));
    lv_obj_t *r = row(col, 12);
    int bw = m->land ? 176 : 196;
    for (int p = 0; p < TI_PAL_N; p++) {
        uint32_t pal[16];
        ti_palette(p, pal);
        bool on = c->palette == p;
        lv_obj_t *b = choice(m, r, F_PALETTE, p);
        lv_obj_set_size(b, bw, 92);
        lv_obj_set_style_radius(b, 16, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(TI_C_CARD2), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(b, on ? 5 : 2, 0);
        lv_obj_set_style_border_color(b, lv_color_hex(on ? TI_C_ACCENT : 0x50505E), 0);
        lv_obj_set_style_clip_corner(b, true, 0);
        /* eight of its colours in a strip, as the title screen's bars */
        static const uint8_t SHOW[8] = { 2, 4, 6, 7, 10, 13, 9, 15 };
        for (int i = 0; i < 8; i++) {
            lv_obj_t *s = plain(b);
            lv_obj_remove_flag(s, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_size(s, (bw - 4) / 8 + 1, 26);
            lv_obj_set_pos(s, i * (bw - 4) / 8, 92 - 4 - 26);
            lv_obj_set_style_bg_color(s, lv_color_hex(pal[SHOW[i]]), 0);
            lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
        }
        lv_obj_t *l = label(b, _(ti_palette_name(p)), aos_font_caption, TI_C_TEXT);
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

/* a slot's line: what is in it and the key to change it */
static void slot_row(ti_app_t *a, ti_menu_t *m, lv_obj_t *col, const char *name, const char *key, int slot,
                     bool enabled)
{
    lv_obj_t *r = row(col, 12);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    if (name[0]) {
        lv_obj_t *n = label(r, name, aos_font_body, TI_C_ACCENT);
        lv_obj_set_width(n, 90);
    }
    const char *t = key && key[0] ? slot_title(a, key) : slot ? _("Vacía") : _("Ninguno");
    lv_obj_t *v = label(r, t, aos_font_body, key && key[0] ? TI_C_TEXT : TI_C_DIM);
    lv_label_set_long_mode(v, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_flex_grow(v, 1);
    if (!enabled) return;
    lv_obj_t *b = choice(m, r, F_SLOT, slot);
    lv_obj_set_size(b, 150, 60);
    lv_obj_set_style_radius(b, 16, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(TI_C_CARD2), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x44445A), LV_STATE_PRESSED);
    lv_obj_t *l = label(b, _("Cambiar"), aos_font_caption, TI_C_TEXT);
    lv_obj_center(l);
}

/* the list of what can go in a slot */
static void tab_choose(ti_app_t *a, ti_menu_t *m, lv_obj_t *col)
{
    int n = 0;
    const ti_game_t *list = ti_lib_games(a, &n);
    ti_slots_t *sl = ti_play_slots(a);
    bool cart = m->slot == 0;
    const char *cur = cart ? sl->cart : sl->dsk[m->slot - 1];
    char t[64];
    if (cart) snprintf(t, sizeof t, "%s", _("El cartucho"));
    else snprintf(t, sizeof t, "%s DSK%d", _("El disco de"), m->slot);
    label(col, t, aos_font_title, TI_C_TEXT);
    lv_obj_t *top = row(col, 12);
    lv_obj_set_flex_flow(top, LV_FLEX_FLOW_ROW);
    action(m, top, AOS_SYM_ARROW_LEFT, _("Volver"), F_CHOOSE_BACK, TI_C_CARD2);
    lv_obj_t *none = action(m, top, AOS_SYM_CLOSE, cart ? _("Ninguno") : _("Vacía"), F_CHOOSE, TI_C_CARD2);
    lv_obj_set_user_data(none, (void *)(intptr_t)(F_CHOOSE << 16 | 0xFFFF));
    if (!cart) {
        lv_obj_t *nw = action(m, top, AOS_SYM_PLUS, _("Disco nuevo"), F_CHOOSE, TI_C_CARD2);
        lv_obj_set_user_data(nw, (void *)(intptr_t)(F_CHOOSE << 16 | 0xFFFE));
    }
    note(col, cart ? _("Cambiar el cartucho arranca la máquina de nuevo.")
                   : _("El disco cambia en el momento, con la máquina andando. Lo que el programa escribe en "
                       "él queda en una copia aparte."));
    int shown = 0;
    for (int i = 0; i < n && m->n < ITEMS_MAX - 4; i++) {
        const ti_game_t *g = &list[i];
        if (g->kind != (cart ? TI_K_CART : TI_K_DSK)) continue;
        bool on = !strcmp(g->key, cur);
        lv_obj_t *b = choice(m, col, F_CHOOSE, i);
        lv_obj_set_size(b, LV_PCT(100), 64);
        lv_obj_set_style_radius(b, 16, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(on ? TI_C_ACCENT : TI_C_CARD), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(0x44445A), LV_STATE_PRESSED);
        lv_obj_t *l = label(b, g->title, aos_font_body, on ? TI_C_ON_ACCENT : TI_C_TEXT);
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_width(l, LV_PCT(90));
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 20, 0);
        shown++;
    }
    if (!shown)
        note(col, cart ? _("No hay cartuchos en la carpeta ti99/ de la tarjeta.")
                       : _("No hay discos en la carpeta ti99/ de la tarjeta: tocá \"Disco nuevo\"."));
}

static void tab_machine(ti_app_t *a, ti_menu_t *m, lv_obj_t *col)
{
    if (m->slot >= 0) {
        tab_choose(a, m, col);
        return;
    }
    ti_cfg_t *c = ti_play_cfg(a, NULL);
    ti_slots_t *sl = ti_play_slots(a);
    const ti_game_t *g = ti_play_game(a);
    bool card = ti_run_has_disk_card();
    section(col, _("Cartucho"));
    slot_row(a, m, col, "", sl->cart, 0, true);
    section(col, _("Discos"));
    if (!card) {
        bool dsr = false;
        ti_bios_present(&dsr);
        note(col, !dsr ? _("Sin el controlador de disco: falta su ROM (disk.bin) en la carpeta ti99/bios/.")
                       : _("El controlador de disco está apagado (abajo)."));
    }
    for (int d = 0; d < 3; d++) {
        char n[8];
        snprintf(n, sizeof n, "DSK%d", d + 1);
        slot_row(a, m, col, n, sl->dsk[d], d + 1, card);
    }
    if (g && g->kind == TI_K_DSK && sl->cart[0]) {
        char disk_cart[TI_NAME_MAX];
        ti_disk_cart_get(disk_cart, sizeof disk_cart);
        if (strcmp(disk_cart, sl->cart) != 0) {
            lv_obj_t *r = row(col, 14);
            lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
            action(m, r, AOS_SYM_CHECK, _("Este cartucho para todos los discos"), F_DISK_CART, TI_C_CARD2);
        }
    }

    seg(m, col, _("Expansión de memoria de 32K"), F_MEM32K, YESNO, 2, NULL, c->mem32k);
    seg(m, col, _("Controlador de disco"), F_DISK, YESNO, 2, NULL, c->disk);
    seg(m, col, _("Elegir el cartucho solo al prender"), F_AUTOSTART, YESNO, 2, NULL, c->autostart);
    seg(m, col, _("ALPHA LOCK al prender"), F_ALPHA, YESNO, 2, NULL, c->alpha);
    note(col, _("La memoria y el controlador valen al prender de nuevo:"));
    lv_obj_t *rr = row(col, 14);
    lv_obj_set_flex_flow(rr, LV_FLEX_FLOW_ROW);
    action(m, rr, AOS_SYM_POWER, _("Prender de nuevo"), F_RELOAD, TI_C_CARD2);
}

static void tab_controls(ti_app_t *a, ti_menu_t *m, lv_obj_t *col)
{
    ti_cfg_t *c = ti_play_cfg(a, NULL);
    static const char *const OSK[] = { N_("Siempre"), N_("Nunca"), N_("Sin teclado físico") };
    seg(m, col, _("Teclado en pantalla"), F_OSK, OSK, 3, NULL, c->osk);
    note(col, _("Con \"Sin teclado físico\", se oculta solo cuando hay un teclado enchufado en la placa. La "
                "tecla Teclado de la barra lo muestra y lo oculta igual."));
    seg(m, col, _("Joystick en pantalla"), F_TOUCHJOY, YESNO, 2, NULL, c->touch_joy);
    static const char *const ARR[] = { N_("Cursor (FCTN)"), N_("Joystick 1") };
    seg(m, col, _("Flechas del teclado físico"), F_ARROWS, ARR, 2, NULL, c->arrows);
    static const char *const PJ[] = { N_("Joystick 1"), N_("Joystick 2") };
    seg(m, col, _("El primer joystick USB es"), F_PADJOY, PJ, 2, NULL, c->pad_joy);
    note(col, _("Un segundo joystick USB es el otro."));

    static const char *const PICK[] = { N_("Botón B"), N_("Botón L"), N_("Botón R") };
    seg(m, col, _("Teclas en los botones del joystick"), F_PICK, PICK, 3, NULL, m->pick);
    uint8_t cur = m->pick == 0 ? c->key_b : m->pick == 1 ? c->key_l : c->key_r;
    lv_obj_t *r = row(col, 8);
    int kw = m->land ? 52 : 56;
    for (int i = -1; i < TI_OSK_KEYS; i++) {
        uint8_t code = i < 0 ? TIK_NONE : ti_osk_code(i);
        if (code == TIK_ALPHA || (i > 0 && code == TIK_SHIFT && ti_osk_code(i - 1) != TIK_ENTER)) continue;
        bool on = code == cur;
        lv_obj_t *b = choice(m, r, F_KEY, code);
        const char *n = i < 0 ? "FIRE" : ti_key_name(code);
        bool wide = i < 0 || strlen(n) > 2;
        lv_obj_set_size(b, wide ? kw * 2 + 8 : kw, 56);
        lv_obj_set_style_radius(b, 10, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(on ? TI_C_ACCENT : TI_C_CARD2), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_t *l = label(b, n, aos_font_caption, on ? TI_C_ON_ACCENT : TI_C_TEXT);
        lv_obj_center(l);
    }
    note(col, _("A es el disparo del joystick; START abre este menú."));
}

static void tab_cb(lv_event_t *e);

static void build_tab(ti_app_t *a, int keep_sel)
{
    ti_menu_t *m = M_of(a);
    lv_obj_clean(m->col);
    m->n = 0;
    for (int i = 0; i < TAB_N; i++) {
        bool on = i == m->tab;
        lv_obj_set_style_bg_color(m->tabs[i], lv_color_hex(on ? TI_C_ACCENT : TI_C_CARD), 0);
        lv_obj_t *l = lv_obj_get_child(m->tabs[i], 0);
        if (l) lv_obj_set_style_text_color(l, lv_color_hex(on ? TI_C_ON_ACCENT : TI_C_TEXT), 0);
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

static void save(ti_app_t *a)
{
    const ti_game_t *g = ti_play_game(a);
    bool *own = NULL;
    ti_cfg_t *c = ti_play_cfg(a, &own);
    if (!g || !c) return;
    ti_cfg_save(g->key, c, *own);
}

static int index_of(ti_menu_t *m, lv_obj_t *o)
{
    for (int i = 0; i < m->n; i++)
        if (m->items[i] == o) return i;
    return -1;
}

static void choice_cb(lv_event_t *e)
{
    ti_app_t *a = lv_event_get_user_data(e);
    ti_menu_t *m = M_of(a);
    if (!m || !m->open) return;
    lv_obj_t *o = lv_event_get_current_target(e);
    intptr_t ud = (intptr_t)lv_obj_get_user_data(o);
    int field = (int)(ud >> 16), v = (int)(ud & 0xFFFF);
    bool *own = NULL;
    ti_cfg_t *c = ti_play_cfg(a, &own);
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
    case F_MEM32K: c->mem32k = (uint8_t)v; break;
    case F_DISK: c->disk = (uint8_t)v; break;
    case F_AUTOSTART: c->autostart = (uint8_t)v; break;
    case F_ALPHA: c->alpha = (uint8_t)v; break;
    case F_VOLUME: c->volume = (uint8_t)v; break;
    case F_OSK: c->osk = (uint8_t)v; break;
    case F_TOUCHJOY: c->touch_joy = (uint8_t)v; break;
    case F_ARROWS: c->arrows = (uint8_t)v; break;
    case F_PADJOY: c->pad_joy = (uint8_t)v; break;
    case F_PICK: m->pick = v; apply = false; break;
    case F_KEY:
        if (m->pick == 0) c->key_b = (uint8_t)v;
        else if (m->pick == 1) c->key_l = (uint8_t)v;
        else c->key_r = (uint8_t)v;
        break;
    case F_OWN: {
        const ti_game_t *g = ti_play_game(a);
        *own = v != 0;
        if (!*own && g) {
            /* back to everyone's: this program takes the global settings again */
            ti_cfg_save(g->key, c, false);
            ti_cfg_load(NULL, c);
        }
        break;
    }
    case F_SLOT:
        m->slot = v;
        m->to_top = true;
        sel = TI_MENU_FIRST;
        apply = false;
        break;
    case F_CHOOSE_BACK:
        m->slot = -1;
        m->to_top = true;
        sel = TI_MENU_FIRST;
        apply = false;
        break;
    case F_CHOOSE: {
        apply = false;
        int n = 0;
        const ti_game_t *list = ti_lib_games(a, &n);
        ti_slots_t *sl = ti_play_slots(a);
        const ti_game_t *g = ti_play_game(a);
        int slot = m->slot;
        int idx = v == 0xFFFF ? -1 : v == 0xFFFE ? -2 : v;
        ti_game_t fresh;
        const ti_game_t *pick = idx >= 0 && idx < n ? &list[idx] : NULL;
        if (idx == -2) {
            if (!ti_disk_new(&fresh)) {
                aos_ui_toast(_("No se pudo crear el disco"), 2000);
                break;
            }
            pick = &fresh;
            ti_lib_rescan(a);
        }
        m->slot = -1;
        m->to_top = true;
        sel = TI_MENU_FIRST;
        if (!sl || !g || slot < 0) break;
        if (slot == 0) {
            snprintf(sl->cart, sizeof sl->cart, "%s", pick ? pick->key : "");
            ti_slots_save(g, sl);
            ti_play_reset(a, true);
            m->close_req = 1;
            rebuild = false;
        } else {
            snprintf(sl->dsk[slot - 1], sizeof sl->dsk[0], "%s", pick ? pick->key : "");
            ti_slots_save(g, sl);
            ti_run_disk(slot - 1, pick);
        }
        break;
    }
    case F_DISK_CART: {
        ti_slots_t *sl = ti_play_slots(a);
        if (sl) ti_disk_cart_set(sl->cart);
        apply = false;
        break;
    }
    case F_CONTINUE: m->close_req = 1; rebuild = apply = false; break;
    case F_RESET: ti_play_reset(a, false); m->close_req = 1; rebuild = apply = false; break;
    case F_RELOAD: ti_play_reset(a, true); m->close_req = 1; rebuild = apply = false; break;
    case F_QUIT: m->close_req = 2; rebuild = apply = false; break;
    default: rebuild = apply = false; break;
    }
    if (apply) {
        save(a);
        ti_play_apply(a);
    }
    if (rebuild) m->rebuild = 1 + (sel < 0 ? 0 : sel);
}

static void tab_cb(lv_event_t *e)
{
    ti_app_t *a = lv_event_get_user_data(e);
    ti_menu_t *m = M_of(a);
    lv_obj_t *o = lv_event_get_current_target(e);
    for (int i = 0; i < TAB_N; i++) {
        if (m->tabs[i] == o && m->tab != i) {
            m->tab = i;
            m->slot = -1;
            m->rebuild = 1 + i;
            m->to_top = true;
        }
    }
}

/* ---------------------------------------------------------------------------
 * The sheet
 * ------------------------------------------------------------------------ */

static void sheet_build(ti_app_t *a)
{
    ti_menu_t *m = M_of(a);
    int x, y, w, h;
    ti_play_sheet_area(a, &x, &y, &w, &h);
    m->land = lv_obj_get_width(a->root) > lv_obj_get_height(a->root);
    if (m->sheet) lv_obj_delete(m->sheet);
    m->sheet = plain(a->root);
    lv_obj_set_pos(m->sheet, x, y);
    lv_obj_set_size(m->sheet, w, h);
    lv_obj_set_style_bg_color(m->sheet, lv_color_hex(TI_C_BG), 0);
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
        lv_obj_t *l = label(t, _(NAMES[i]), aos_font_caption, TI_C_TEXT);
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

void ti_menu_open(ti_app_t *a)
{
    ti_menu_t *m = M_of(a);
    if (!m) {
        m = lv_malloc_zeroed(sizeof *m);
        if (!m) return;
        a->M = m;
    }
    m->a = a;
    m->open = true;
    m->slot = -1;
    m->close_req = 0;
    m->rebuild = 0;
    m->sheet = NULL;
    m->shown = false;
    m->n = 0;
    m->sel = 0;
    sheet_build(a);
    aos_pad_reset(&m->pad, lv_tick_get());
}

void ti_menu_close(ti_app_t *a)
{
    ti_menu_t *m = M_of(a);
    if (!m || !m->open) return;
    m->open = false;
    m->n = 0;
    if (m->sheet) lv_obj_delete(m->sheet);
    m->sheet = NULL;
    m->col = NULL;
}

void ti_menu_show_disks(ti_app_t *a)
{
    ti_menu_t *m = M_of(a);
    if (!m || !m->open) return;
    m->tab = TAB_MACHINE;
    m->slot = -1;
    m->rebuild = 1;
    m->to_top = true;
}

bool ti_menu_is_open(ti_app_t *a)
{
    ti_menu_t *m = M_of(a);
    return m && m->open;
}

void ti_menu_resize(ti_app_t *a)
{
    ti_menu_t *m = M_of(a);
    if (!m || !m->open) return;
    int x, y, w, h;
    ti_play_sheet_area(a, &x, &y, &w, &h);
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

void ti_menu_step(ti_app_t *a)
{
    ti_menu_t *m = M_of(a);
    if (!m || !m->open) return;
    if (m->close_req) {
        int r = m->close_req;
        m->close_req = 0;
        ti_menu_close(a);
        if (r == 2) ti_play_close(a);
        else ti_play_resume(a);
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
        ti_menu_close(a);
        ti_play_resume(a);
        return;
    }
    if (aos_pad_pressed(&m->pad, AOS_PAD_L | AOS_PAD_R)) {
        m->tab = (m->tab + (aos_pad_pressed(&m->pad, AOS_PAD_R) ? 1 : TAB_N - 1)) % TAB_N;
        m->slot = -1;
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
