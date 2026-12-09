/*
 * P4OS - Commodore 64: the pause menu.
 *
 * A sheet beside the paused machine, never over its picture (below it
 * upright, to its right lying down), so what is chosen for the picture is
 * seen at once on the last frame. Four tabs:
 *
 *   Máquina    continue, reset, quit; save and load where it is; the
 *              volume; PAL or NTSC, the SID (6581 or 8580), the drive
 *              (fast, or the real 1541 for the loaders that need it) and
 *              whether loads hurry; whose settings these are;
 *   Medios     the disk in the drive and the others to put in its place
 *              (the zip's or the folder's sides first, then the card's),
 *              the tape's PLAY, STOP and rewind, the cartridge out, and a
 *              few things typed for you (LOAD"$",8, LIST, RUN...);
 *   Controles  the joystick's port, the keyboard on the screen (always,
 *              never, or only without a USB keyboard), what B, L and R
 *              (and the three keys beside FIRE) type, the joystick's size;
 *   Imagen     the palette, the border, scanlines, the CRT's mask, the
 *              TV's soft colours, brightness, saturation, the scale.
 *
 * Every choice is saved at once to the program's file when the settings
 * are its own, else to the global one. The gamepad's d-pad and A go
 * through it (the nearest button that way, an outline, A clicks); L and R
 * change the tab; B or START close it.
 */
#include "cx.h"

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

enum { TAB_MACHINE, TAB_MEDIA, TAB_CONTROLS, TAB_PICTURE, TAB_N };

enum {
    F_PALETTE, F_BORDER, F_SCAN, F_CRT, F_BLUR, F_BRIGHT, F_SAT, F_SCALE,
    F_NTSC, F_SID, F_DRIVE, F_WARP, F_VOLUME, F_OWN,
    F_PORT, F_KBD, F_BTN_B, F_BTN_L, F_BTN_R, F_SIZE, F_C128, F_EIGHTY,
    F_CONTINUE, F_RESET, F_QUIT, F_SAVE, F_LOAD,
    F_INSERT, F_EJECT, F_TAPE, F_TYPE, F_MORE,
};

#define ITEMS_MAX   200
#define MEDIA_SHOWN 40

struct cx_menu {
    cx_app_t      *a;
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
    /* the Medios tab's lists */
    cx_media_t    *sib;
    int            nsib;
    bool           more;
    const cx_media_t *lib;
    int            nlib;
};

static const uint8_t BTN_KEYS[] = { C64K_SPACE, C64K_RETURN, C64K_RUNSTOP, C64K_F1, C64K_F3, C64K_F5, C64K_F7,
                                    C64K_CBM, C64K_Y, C64K_N, C64K_1, C64K_2, C64K_P, C64K_Q, C64K_M,
                                    C64K_RESTORE };
#define BTN_KEYS_N (int)(sizeof BTN_KEYS / sizeof BTN_KEYS[0])

static const char *const TYPED[] = { "LOAD\"$\",8\r", "LIST\r", "LOAD\"*\",8,1\r", "RUN\r", "SYS64738\r" };
static const char *const TYPED_LABEL[] = { "LOAD\"$\",8", "LIST", "LOAD\"*\",8,1", "RUN", "SYS 64738" };

static cx_menu_t *M_of(cx_app_t *a) { return a->M; }

/* ---------------------------------------------------------------------------
 * The gamepad's outline
 * ------------------------------------------------------------------------ */

static void mark(cx_menu_t *m, bool on)
{
    if (m->sel < 0 || m->sel >= m->n) return;
    lv_obj_t *o = m->items[m->sel];
    if (!o || !lv_obj_is_valid(o)) return;
    lv_obj_set_style_outline_width(o, on ? 5 : 0, 0);
    lv_obj_set_style_outline_pad(o, on ? 4 : 0, 0);
    lv_obj_set_style_outline_color(o, lv_color_white(), 0);
    lv_obj_set_style_outline_opa(o, LV_OPA_COVER, 0);
}

static void nav_set(cx_menu_t *m, int sel)
{
    if (m->shown) mark(m, false);
    m->sel = sel >= 0 && sel < m->n ? sel : 0;
    if (m->shown) mark(m, true);
}

static void nav_move(cx_menu_t *m, uint32_t dirs)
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

static void add_item(cx_menu_t *m, lv_obj_t *o)
{
    if (m->n < ITEMS_MAX) m->items[m->n++] = o;
}

static void choice_cb(lv_event_t *e);

static lv_obj_t *choice(cx_menu_t *m, lv_obj_t *parent, int field, int value)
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
    lv_obj_t *l = label(col, text, aos_font_small, CX_C_DIM);
    lv_obj_set_style_pad_top(l, 14, 0);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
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

static void style_btn(lv_obj_t *b, bool on)
{
    lv_obj_set_style_radius(b, 16, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(on ? CX_C_ACCENT : CX_C_CARD2), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x4A4560), LV_STATE_PRESSED);
}

static void seg(cx_menu_t *m, lv_obj_t *col, const char *title, int field, const char *const *labels, int n,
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
        style_btn(b, on);
        const char *t = labels[i];
        bool sym = (unsigned char)t[0] >= 0xF0;
        lv_obj_t *l = label(b, sym ? t : _(t), sym ? &aos_sym_28 : aos_font_caption, on ? CX_C_ACCENT_INK : CX_C_TEXT);
        lv_obj_center(l);
    }
}

/* a wrapping row of keys to choose */
static void keys_row(cx_menu_t *m, lv_obj_t *col, const char *title, int field, uint8_t current)
{
    section(col, title);
    lv_obj_t *r = row(col, 8);
    for (int i = 0; i < BTN_KEYS_N; i++) {
        bool on = BTN_KEYS[i] == current;
        lv_obj_t *b = choice(m, r, field, BTN_KEYS[i]);
        lv_obj_set_size(b, m->land ? 118 : 128, 56);
        style_btn(b, on);
        lv_obj_t *l = label(b, cx_key_name(BTN_KEYS[i]), aos_font_caption, on ? CX_C_ACCENT_INK : CX_C_TEXT);
        lv_obj_center(l);
    }
}

static lv_obj_t *action(cx_menu_t *m, lv_obj_t *parent, const char *sym, const char *text, int field, int value,
                        uint32_t bg)
{
    lv_obj_t *b = choice(m, parent, field, value);
    lv_obj_set_height(b, 104);
    lv_obj_set_flex_grow(b, 1);
    lv_obj_set_style_radius(b, 22, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x4A4560), LV_STATE_PRESSED);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(b, 4, 0);
    label(b, sym, &aos_sym_44, CX_C_TEXT);
    label(b, text, aos_font_caption, CX_C_TEXT);
    return b;
}

/* a wide button with a line of text (a disk, a thing to type) */
static lv_obj_t *line_btn(cx_menu_t *m, lv_obj_t *col, const char *sym, const char *text, int field, int value,
                          bool on)
{
    lv_obj_t *b = choice(m, col, field, value);
    lv_obj_set_size(b, LV_PCT(100), 64);
    style_btn(b, on);
    lv_obj_t *s = label(b, sym, &aos_sym_28, on ? CX_C_ACCENT_INK : CX_C_DIM);
    lv_obj_align(s, LV_ALIGN_LEFT_MID, 16, 0);
    lv_obj_t *l = label(b, text, aos_font_body, on ? CX_C_ACCENT_INK : CX_C_TEXT);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(l, (m->land ? 560 : 640) - 90);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 60, 0);
    return b;
}

/* ---------------------------------------------------------------------------
 * The tabs
 * ------------------------------------------------------------------------ */

static void tab_machine(cx_app_t *a, cx_menu_t *m, lv_obj_t *col)
{
    const cx_media_t *md = cx_play_media(a);
    bool *own = NULL;
    cx_cfg_t *c = cx_play_cfg(a, &own);
    if (md) {
        lv_obj_t *t = label(col, md->title, aos_font_title, CX_C_TEXT);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_width(t, LV_PCT(100));
    }
    lv_obj_t *r = row(col, 14);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    action(m, r, AOS_SYM_PLAY, _("Seguir"), F_CONTINUE, 0, CX_C_CARD2);
    action(m, r, AOS_SYM_RESTART, _("Reiniciar"), F_RESET, 0, CX_C_CARD2);
    action(m, r, AOS_SYM_CLOSE, _("Salir"), F_QUIT, 0, 0x5A2026);
    lv_obj_t *r2 = row(col, 14);
    lv_obj_set_flex_flow(r2, LV_FLEX_FLOW_ROW);
    action(m, r2, AOS_SYM_DOWNLOAD, _("Guardar aquí"), F_SAVE, 0, CX_C_CARD2);
    action(m, r2, AOS_SYM_RESTART, _("Volver a lo guardado"), F_LOAD, 0, CX_C_CARD2);

    static const char *const VOL[] = { N_("Mudo"), "1", "2", "3", "4" };
    seg(m, col, _("Volumen"), F_VOLUME, VOL, 5, NULL, c->volume);
    static const char *const MACH[] = { "C64", "C128" };
    seg(m, col, _("Computadora (cambiarla reinicia)"), F_C128, MACH, 2, NULL, c->c128);
    char miss128[96];
    cx_roms_check128(miss128, sizeof miss128);
    if (miss128[0]) {
        char t[200];
        snprintf(t, sizeof t, _("Para el C128 faltan en c64/bios: %s."), miss128);
        lv_obj_t *n128 = label(col, t, aos_font_caption, CX_C_DIM);
        lv_obj_set_width(n128, LV_PCT(100));
        lv_label_set_long_mode(n128, LV_LABEL_LONG_MODE_WRAP);
    }
    if (c->c128) {
        static const char *const EIGHTY[] = { N_("40 columnas (VIC)"), N_("80 columnas (VDC)") };
        seg(m, col, _("La pantalla del C128"), F_EIGHTY, EIGHTY, 2, NULL, c->eighty);
    }
    static const char *const VID[] = { "PAL", "NTSC" };
    seg(m, col, _("Video (cambiarlo reinicia la máquina)"), F_NTSC, VID, 2, NULL, c->ntsc);
    static const char *const SID[] = { "SID 6581", "SID 8580" };
    seg(m, col, _("Sonido"), F_SID, SID, 2, NULL, c->sid8580);
    bool have_1541 = false, open = false;
    char miss[96];
    cx_roms_check(miss, sizeof miss, &have_1541, &open);
    static const char *const DRV[] = { N_("Rápida"), N_("Exacta (1541)") };
    seg(m, col, _("Carga de disco"), F_DRIVE, DRV, 2, NULL, c->drive);
    lv_obj_t *note = label(col,
                           !have_1541 ? _("La exacta necesita la ROM de la 1541 en c64/bios.")
                           : open     ? _("Con las Open ROMs la carga rápida sólo hace LOAD; para lo demás, la exacta.")
                                      : _("La rápida carga al instante; si un juego se cuelga cargando, probá la exacta."),
                           aos_font_caption, CX_C_DIM);
    lv_obj_set_width(note, LV_PCT(100));
    lv_label_set_long_mode(note, LV_LABEL_LONG_MODE_WRAP);
    static const char *const WARP[] = { N_("No"), N_("Sí") };
    seg(m, col, _("Acelerar mientras carga"), F_WARP, WARP, 2, NULL, c->warp);
    static const char *const OWN[] = { N_("Todos los programas"), N_("Sólo este") };
    seg(m, col, _("Estos ajustes valen para"), F_OWN, OWN, 2, NULL, *own ? 1 : 0);
    lv_obj_t *hint = label(col, _("Joystick: A elige, B vuelve, L y R cambian de pestaña."), aos_font_caption, CX_C_DIM);
    lv_obj_set_width(hint, LV_PCT(100));
    lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_pad_top(hint, 18, 0);
}

static const char *kind_sym(int k)
{
    switch (k) {
    case CX_M_TAPE: case CX_M_T64: return AOS_SYM_RECORD;
    case CX_M_CART: return AOS_SYM_CHIP;
    case CX_M_PRG: return AOS_SYM_FILE_IMAGE_OUTLINE;
    default: return AOS_SYM_SD;
    }
}

static void tab_media(cx_app_t *a, cx_menu_t *m, lv_obj_t *col)
{
    const cx_media_t *md = cx_play_media(a);
    cx_status_t st;
    cx_run_status(&st);

    section(col, _("Disquetera"));
    if (st.disk) {
        lv_obj_t *r = row(col, 10);
        lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
        lv_obj_t *b = choice(m, r, F_EJECT, CX_M_DISK);
        lv_obj_set_height(b, 64);
        lv_obj_set_flex_grow(b, 1);
        style_btn(b, false);
        lv_obj_center(label(b, _("Sacar el disco"), aos_font_caption, CX_C_TEXT));
    } else {
        label(col, _("No hay un disco puesto."), aos_font_caption, CX_C_DIM);
    }
    if (!m->sib && md && md->kind != CX_M_BASIC) {
        m->sib = cx_psram(sizeof(cx_media_t) * 16);
        if (m->sib) m->nsib = cx_media_siblings(md, m->sib, 16);
    }
    if (m->nsib > 1 || (m->nsib == 1 && md && strcmp(m->sib[0].key, md->key))) {
        section(col, _("Los discos de este juego"));
        for (int i = 0; i < m->nsib; i++)
            line_btn(m, col, kind_sym(m->sib[i].kind), m->sib[i].title, F_INSERT, i, false);
    }
    section(col, _("Poner otro de la tarjeta"));
    m->nlib = cx_lib_media(a, &m->lib);
    int shown = 0;
    for (int i = 0; i < m->nlib && (m->more || shown < 8); i++) {
        int k = m->lib[i].kind;
        if (k != CX_M_DISK && k != CX_M_TAPE && k != CX_M_T64 && k != CX_M_PRG) continue;
        if (shown >= MEDIA_SHOWN) break;
        line_btn(m, col, kind_sym(k), m->lib[i].title, F_INSERT, 1000 + i, false);
        shown++;
    }
    if (!m->more && shown >= 8) {
        lv_obj_t *b = choice(m, col, F_MORE, 0);
        lv_obj_set_size(b, LV_PCT(100), 56);
        style_btn(b, false);
        lv_obj_center(label(b, _("Ver más"), aos_font_caption, CX_C_TEXT));
    }

    section(col, _("Datasette"));
    if (st.tape) {
        static const char *const T[] = { AOS_SYM_STOP, AOS_SYM_PLAY, AOS_SYM_RESTART };
        static const int TV[] = { 0, 1, 2 };
        seg(m, col, NULL, F_TAPE, T, 3, TV, st.tape_play ? 1 : 0);
        lv_obj_t *r = row(col, 10);
        lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
        lv_obj_t *b = choice(m, r, F_EJECT, CX_M_TAPE);
        lv_obj_set_height(b, 64);
        lv_obj_set_flex_grow(b, 1);
        style_btn(b, false);
        lv_obj_center(label(b, _("Sacar la cinta"), aos_font_caption, CX_C_TEXT));
    } else {
        label(col, _("No hay una cinta puesta."), aos_font_caption, CX_C_DIM);
    }
    if (md && md->kind == CX_M_CART) {
        section(col, _("Cartucho"));
        lv_obj_t *r = row(col, 10);
        lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
        lv_obj_t *b = choice(m, r, F_EJECT, CX_M_CART);
        lv_obj_set_height(b, 64);
        lv_obj_set_flex_grow(b, 1);
        style_btn(b, false);
        lv_obj_center(label(b, _("Sacar el cartucho (reinicia)"), aos_font_caption, CX_C_TEXT));
    }
    section(col, _("Escribir por vos"));
    lv_obj_t *r = row(col, 8);
    for (int i = 0; i < (int)(sizeof TYPED / sizeof TYPED[0]); i++) {
        lv_obj_t *b = choice(m, r, F_TYPE, i);
        lv_obj_set_size(b, LV_SIZE_CONTENT, 56);
        lv_obj_set_style_pad_hor(b, 18, 0);
        style_btn(b, false);
        lv_obj_center(label(b, TYPED_LABEL[i], aos_font_caption, CX_C_TEXT));
    }
}

static void tab_controls(cx_app_t *a, cx_menu_t *m, lv_obj_t *col)
{
    cx_cfg_t *c = cx_play_cfg(a, NULL);
    static const char *const PORT[] = { N_("Puerto 1"), N_("Puerto 2") };
    static const int PORTV[] = { 1, 2 };
    seg(m, col, _("El joystick está en el"), F_PORT, PORT, 2, PORTV, c->port);
    lv_obj_t *n = label(col, _("Casi todos los juegos usan el puerto 2; si el tuyo no se mueve, probá el 1."),
                        aos_font_caption, CX_C_DIM);
    lv_obj_set_width(n, LV_PCT(100));
    lv_label_set_long_mode(n, LV_LABEL_LONG_MODE_WRAP);
    static const char *const KB[] = { N_("Sin teclado USB"), N_("Siempre"), N_("Nunca") };
    seg(m, col, _("El teclado en la pantalla"), F_KBD, KB, 3, NULL, c->kbd);
    keys_row(m, col, _("Botón B (y la primera tecla junto a FIRE)"), F_BTN_B, c->btn[CX_BTN_B]);
    keys_row(m, col, _("Botón L (la segunda)"), F_BTN_L, c->btn[CX_BTN_L]);
    keys_row(m, col, _("Botón R (la tercera)"), F_BTN_R, c->btn[CX_BTN_R]);
    static const char *const SZ[] = { N_("Chico"), N_("Mediano"), N_("Grande"), N_("Oculto") };
    seg(m, col, _("El joystick en la pantalla"), F_SIZE, SZ, 4, NULL, c->size);
}

static void tab_picture(cx_app_t *a, cx_menu_t *m, lv_obj_t *col)
{
    cx_cfg_t *c = cx_play_cfg(a, NULL);
    section(col, _("Paleta"));
    lv_obj_t *r = row(col, 12);
    int cw = m->land ? 182 : 196;
    for (int p = 0; p < CX_PAL_N; p++) {
        bool on = c->palette == p;
        lv_obj_t *b = choice(m, r, F_PALETTE, p);
        lv_obj_set_size(b, cw, 112);
        lv_obj_set_style_radius(b, 16, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(CX_C_CARD), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(b, on ? 5 : 2, 0);
        lv_obj_set_style_border_color(b, lv_color_hex(on ? CX_C_ACCENT : 0x50505E), 0);
        /* the 16 colours in a strip */
        const uint32_t *pal = cx_palette(p);
        int sw = (cw - 24) / 16;
        for (int i = 0; i < 16; i++) {
            lv_obj_t *sq = plain(b);
            lv_obj_remove_flag(sq, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_size(sq, sw, 26);
            lv_obj_set_pos(sq, 12 + i * sw - 2, 12);
            lv_obj_set_style_bg_color(sq, lv_color_hex(pal[i]), 0);
            lv_obj_set_style_bg_opa(sq, LV_OPA_COVER, 0);
        }
        lv_obj_t *l = label(b, _(cx_palette_name(p)), aos_font_caption, CX_C_TEXT);
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_width(l, cw - 20);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(l, LV_ALIGN_BOTTOM_MID, 0, -8);
    }
    static const char *const BOR[] = { N_("Completo"), N_("Fino"), N_("Sin borde") };
    seg(m, col, _("Borde"), F_BORDER, BOR, 3, NULL, c->border);
    static const char *const SCAN[] = { N_("No"), N_("Suaves"), N_("Marcadas") };
    seg(m, col, _("Líneas de barrido"), F_SCAN, SCAN, 3, NULL, c->scan);
    static const char *const ONOFF[] = { N_("No"), N_("Sí") };
    seg(m, col, _("Máscara de monitor CRT"), F_CRT, ONOFF, 2, NULL, c->crt);
    seg(m, col, _("Colores suaves de TV"), F_BLUR, ONOFF, 2, NULL, c->blur);
    static const char *const BR[] = { "70%", "85%", "100%", "115%", "130%" };
    static const int BRV[] = { 70, 85, 100, 115, 130 };
    seg(m, col, _("Brillo"), F_BRIGHT, BR, 5, BRV, c->bright);
    static const char *const SAT[] = { "0%", "50%", "100%", "125%", "150%" };
    static const int SATV[] = { 0, 50, 100, 125, 150 };
    seg(m, col, _("Saturación"), F_SAT, SAT, 5, SATV, c->sat);
    static const char *const SC[] = { N_("Llenar"), N_("Entera (nítida)") };
    seg(m, col, _("Escala"), F_SCALE, SC, 2, NULL, c->scale);
}

static void tab_cb(lv_event_t *e);

static void build_tab(cx_app_t *a, int keep_sel)
{
    cx_menu_t *m = M_of(a);
    lv_obj_clean(m->col);
    m->n = 0;
    for (int i = 0; i < TAB_N; i++) {
        bool on = i == m->tab;
        lv_obj_set_style_bg_color(m->tabs[i], lv_color_hex(on ? CX_C_ACCENT : CX_C_CARD), 0);
        lv_obj_t *l = lv_obj_get_child(m->tabs[i], 0);
        if (l) lv_obj_set_style_text_color(l, lv_color_hex(on ? CX_C_ACCENT_INK : CX_C_TEXT), 0);
        add_item(m, m->tabs[i]);
    }
    switch (m->tab) {
    case TAB_MACHINE: tab_machine(a, m, m->col); break;
    case TAB_MEDIA: tab_media(a, m, m->col); break;
    case TAB_CONTROLS: tab_controls(a, m, m->col); break;
    default: tab_picture(a, m, m->col); break;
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

static void save(cx_app_t *a)
{
    const cx_media_t *md = cx_play_media(a);
    bool *own = NULL;
    cx_cfg_t *c = cx_play_cfg(a, &own);
    if (!md || !c) return;
    cx_cfg_save(md->key, c, *own);
}

static int index_of(cx_menu_t *m, lv_obj_t *o)
{
    for (int i = 0; i < m->n; i++)
        if (m->items[i] == o) return i;
    return -1;
}

static void choice_cb(lv_event_t *e)
{
    cx_app_t *a = lv_event_get_user_data(e);
    cx_menu_t *m = M_of(a);
    if (!m || !m->open) return;
    lv_obj_t *o = lv_event_get_current_target(e);
    intptr_t ud = (intptr_t)lv_obj_get_user_data(o);
    int field = (int)(ud >> 16), v = (int)(int16_t)(ud & 0xFFFF);
    bool *own = NULL;
    cx_cfg_t *c = cx_play_cfg(a, &own);
    if (!c) return;
    int sel = index_of(m, o);
    bool rebuild = true, apply = true;
    switch (field) {
    case F_PALETTE: c->palette = (uint8_t)v; break;
    case F_BORDER: c->border = (uint8_t)v; break;
    case F_SCAN: c->scan = (uint8_t)v; break;
    case F_CRT: c->crt = (uint8_t)v; break;
    case F_BLUR: c->blur = (uint8_t)v; break;
    case F_BRIGHT: c->bright = (uint8_t)v; break;
    case F_SAT: c->sat = (uint8_t)v; break;
    case F_SCALE: c->scale = (uint8_t)v; break;
    case F_NTSC: c->ntsc = (uint8_t)v; break;
    case F_SID: c->sid8580 = (uint8_t)v; break;
    case F_DRIVE: c->drive = (uint8_t)v; break;
    case F_WARP: c->warp = (uint8_t)v; break;
    case F_VOLUME: c->volume = (uint8_t)v; break;
    case F_PORT: c->port = (uint8_t)v; break;
    case F_KBD: c->kbd = (uint8_t)v; break;
    case F_BTN_B: c->btn[CX_BTN_B] = (uint8_t)v; break;
    case F_BTN_L: c->btn[CX_BTN_L] = (uint8_t)v; break;
    case F_BTN_R: c->btn[CX_BTN_R] = (uint8_t)v; break;
    case F_SIZE: c->size = (uint8_t)v; break;
    case F_C128: c->c128 = (uint8_t)v; break;
    case F_EIGHTY: c->eighty = (uint8_t)v; break;
    case F_OWN: {
        const cx_media_t *md = cx_play_media(a);
        *own = v != 0;
        if (!*own && md) {
            cx_cfg_save(md->key, c, false);
            cx_cfg_load(NULL, c);
        }
        break;
    }
    case F_CONTINUE: m->close_req = 1; rebuild = apply = false; break;
    case F_RESET: cx_run_reset(); m->close_req = 1; rebuild = apply = false; break;
    case F_QUIT: m->close_req = 2; rebuild = apply = false; break;
    case F_SAVE:
        cx_run_state_slot(true);
        aos_ui_toast(_("Guardado"), 1200);
        m->close_req = 1;
        rebuild = apply = false;
        break;
    case F_LOAD:
        cx_run_state_slot(false);
        m->close_req = 1;
        rebuild = apply = false;
        break;
    case F_INSERT: {
        const cx_media_t *md = NULL;
        if (v >= 1000 && v - 1000 < m->nlib) md = &m->lib[v - 1000];
        else if (v >= 0 && v < m->nsib && m->sib) md = &m->sib[v];
        if (md) {
            cx_run_insert(md, false);
            char t[120];
            snprintf(t, sizeof t, "%s: %s", _("Puesto"), md->title);
            aos_ui_toast(t, 1500);
        }
        m->close_req = 1;
        rebuild = apply = false;
        break;
    }
    case F_EJECT: cx_run_eject(v); apply = false; break;
    case F_TAPE: cx_run_tape(v); apply = false; if (v == 1) m->close_req = 1; break;
    case F_TYPE:
        if (v >= 0 && v < (int)(sizeof TYPED / sizeof TYPED[0])) cx_run_type(TYPED[v]);
        m->close_req = 1;
        rebuild = apply = false;
        break;
    case F_MORE: m->more = true; apply = false; break;
    default: rebuild = apply = false; break;
    }
    if (apply) {
        save(a);
        cx_play_apply(a);
    }
    if (rebuild) m->rebuild = 1 + (sel < 0 ? 0 : sel);
}

static void tab_cb(lv_event_t *e)
{
    cx_app_t *a = lv_event_get_user_data(e);
    cx_menu_t *m = M_of(a);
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

static void sheet_build(cx_app_t *a)
{
    cx_menu_t *m = M_of(a);
    int x, y, w, h;
    cx_play_sheet_area(a, &x, &y, &w, &h);
    m->land = lv_obj_get_width(a->root) > lv_obj_get_height(a->root);
    if (m->sheet) lv_obj_delete(m->sheet);
    m->sheet = plain(a->root);
    lv_obj_set_pos(m->sheet, x, y);
    lv_obj_set_size(m->sheet, w, h);
    lv_obj_set_style_bg_color(m->sheet, lv_color_hex(CX_C_BG), 0);
    lv_obj_set_style_bg_opa(m->sheet, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(m->sheet, m->land ? 0 : 28, 0);
    lv_obj_add_flag(m->sheet, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *bar = plain(m->sheet);
    lv_obj_set_pos(bar, 20, 18);
    lv_obj_set_size(bar, w - 40, 72);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(bar, 10, 0);
    lv_obj_add_flag(bar, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    static const char *const NAMES[TAB_N] = { N_("Máquina"), N_("Medios"), N_("Controles"), N_("Imagen") };
    for (int i = 0; i < TAB_N; i++) {
        lv_obj_t *t = plain(bar);
        lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_height(t, 64);
        lv_obj_set_flex_grow(t, 1);
        lv_obj_set_style_radius(t, 32, 0);
        lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
        lv_obj_t *l = label(t, _(NAMES[i]), aos_font_caption, CX_C_TEXT);
        lv_obj_center(l);
        lv_obj_add_event_cb(t, tab_cb, LV_EVENT_CLICKED, a);
        m->tabs[i] = t;
    }

    m->col = plain(m->sheet);
    lv_obj_set_pos(m->col, 0, 98);
    lv_obj_set_size(m->col, w, h - 98);
    lv_obj_add_flag(m->col, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(m->col, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(m->col, LV_DIR_VER);
    lv_obj_set_flex_flow(m->col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_left(m->col, 22, 0);
    lv_obj_set_style_pad_right(m->col, 22, 0);
    lv_obj_set_style_pad_top(m->col, 6, 0);
    lv_obj_set_style_pad_row(m->col, 6, 0);
    build_tab(a, -1);
}

void cx_menu_open(cx_app_t *a)
{
    cx_menu_t *m = M_of(a);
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
    m->more = false;
    free(m->sib);
    m->sib = NULL;
    m->nsib = 0;
    sheet_build(a);
    aos_pad_reset(&m->pad, lv_tick_get());
}

void cx_menu_close(cx_app_t *a)
{
    cx_menu_t *m = M_of(a);
    if (!m || !m->open) return;
    m->open = false;
    m->n = 0;
    if (m->sheet) lv_obj_delete(m->sheet);
    m->sheet = NULL;
    m->col = NULL;
    free(m->sib);
    m->sib = NULL;
    m->nsib = 0;
}

bool cx_menu_is_open(cx_app_t *a)
{
    cx_menu_t *m = M_of(a);
    return m && m->open;
}

void cx_menu_resize(cx_app_t *a)
{
    cx_menu_t *m = M_of(a);
    if (!m || !m->open) return;
    int x, y, w, h;
    cx_play_sheet_area(a, &x, &y, &w, &h);
    bool land = lv_obj_get_width(a->root) > lv_obj_get_height(a->root);
    if (land != m->land || !m->sheet) {
        int sel = m->sel;
        sheet_build(a);
        nav_set(m, sel);
        return;
    }
    lv_obj_set_pos(m->sheet, x, y);
    lv_obj_set_size(m->sheet, w, h);
    lv_obj_set_size(m->col, w, h - 98);
}

void cx_menu_step(cx_app_t *a)
{
    cx_menu_t *m = M_of(a);
    if (!m || !m->open) return;
    if (m->close_req) {
        int r = m->close_req;
        m->close_req = 0;
        cx_menu_close(a);
        if (r == 2) cx_play_close(a);
        else cx_play_resume(a);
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
        cx_menu_close(a);
        cx_play_resume(a);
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
