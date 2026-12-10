/*
 * P4OS - Amiga: the pause menu.
 *
 * A sheet beside the paused machine, never over its picture (below it
 * upright, to its right lying down), so what is chosen for the picture is
 * seen at once on the last frame. Four tabs:
 *
 *   Máquina    continue, reset, quit; save and load where it is; the
 *              volume; the Kickstart, the memory, PAL or NTSC (these three
 *              start the machine again); the floppy's hurry; whose
 *              settings these are;
 *   Discos     what is in DF0: and DF1:, out with it, and the disks to put
 *              in either (the zip's or the folder's disks first, then the
 *              card's); the disk as it came, from the start;
 *   Controles  what goes under the picture (touchpad, joystick, nothing),
 *              the keyboard on the screen (always, never, or only without
 *              a USB keyboard), the touchpad's speed, what B, L and R (and
 *              the three keys beside FIRE) do, the joystick's size;
 *   Imagen     the overscan, scanlines, the CRT's mask, a PAL monitor's
 *              colours, the scale, frames drawn.
 *
 * Every choice is saved at once to the disk's file when the settings are
 * its own, else to the global one. The gamepad's d-pad and A go through
 * it (the nearest button that way, an outline, A clicks); L and R change
 * the tab; B or START close it.
 */
#include "am.h"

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

enum {
    F_OVER, F_SCAN, F_CRT, F_MONO, F_SCALE, F_SKIP,
    F_KICK, F_MEM, F_NTSC, F_TURBO, F_VOLUME, F_OWN,
    F_PANEL, F_KBD, F_SPEED, F_BTN_B, F_BTN_L, F_BTN_R, F_SIZE,
    F_CONTINUE, F_RESET, F_QUIT, F_SAVE, F_LOAD,
    F_DF0, F_DF1, F_EJECT, F_MORE, F_ORIGINAL,
};

#define ITEMS_MAX   220
#define MEDIA_SHOWN 40

struct am_menu {
    am_app_t      *a;
    lv_obj_t      *sheet;
    lv_obj_t      *col;
    lv_obj_t      *tabs[AM_TAB_N];
    int            tab;
    lv_obj_t      *items[ITEMS_MAX];
    int            n;
    int            sel;
    bool           shown;
    aos_pad_t      pad;
    bool           open;
    bool           land;
    int            close_req;           /* 1: continue, 2: quit, 3: start again, 4: from the disk as it came */
    int            rebuild;
    bool           to_top;
    /* the Discos tab's lists */
    am_media_t    *sib;
    int            nsib;
    bool           more;
    const am_media_t *lib;
    int            nlib;
    am_kick_t      kicks[AM_KICKS_MAX];
    int            nkicks;
};

static const uint8_t BTN_KEYS[] = { AM_ACT_FIRE2, AM_ACT_LCLICK, AM_ACT_RCLICK, AMK_SPACE, AMK_RETURN, AMK_ESC,
                                    0x50, 0x51, 0x52, 0x53, 0x54, AMK_HELP, AMK_LSHIFT, AMK_CTRL, AMK_LALT, 0x15,
                                    0x36, 0x01, 0x02, 0x19, AMK_TAB };
#define BTN_KEYS_N (int)(sizeof BTN_KEYS / sizeof BTN_KEYS[0])

static am_menu_t *M_of(am_app_t *a) { return a->M; }

/* ---------------------------------------------------------------------------
 * The gamepad's outline
 * ------------------------------------------------------------------------ */

static void mark(am_menu_t *m, bool on)
{
    if (m->sel < 0 || m->sel >= m->n) return;
    lv_obj_t *o = m->items[m->sel];
    if (!o || !lv_obj_is_valid(o)) return;
    lv_obj_set_style_outline_width(o, on ? 5 : 0, 0);
    lv_obj_set_style_outline_pad(o, on ? 4 : 0, 0);
    lv_obj_set_style_outline_color(o, lv_color_white(), 0);
    lv_obj_set_style_outline_opa(o, LV_OPA_COVER, 0);
}

static void nav_set(am_menu_t *m, int sel)
{
    if (m->shown) mark(m, false);
    m->sel = sel >= 0 && sel < m->n ? sel : 0;
    if (m->shown) mark(m, true);
}

static void nav_move(am_menu_t *m, uint32_t dirs)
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

static void add_item(am_menu_t *m, lv_obj_t *o)
{
    if (m->n < ITEMS_MAX) m->items[m->n++] = o;
}

static void choice_cb(lv_event_t *e);

static lv_obj_t *choice(am_menu_t *m, lv_obj_t *parent, int field, int value)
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
    lv_obj_t *l = label(col, text, aos_font_small, AM_C_DIM);
    lv_obj_set_style_pad_top(l, 14, 0);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    return l;
}

static void note(lv_obj_t *col, const char *text)
{
    lv_obj_t *n = label(col, text, aos_font_caption, AM_C_DIM);
    lv_obj_set_width(n, LV_PCT(100));
    lv_label_set_long_mode(n, LV_LABEL_LONG_MODE_WRAP);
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
    lv_obj_set_style_bg_color(b, lv_color_hex(on ? AM_C_ACCENT : AM_C_CARD2), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x3A4868), LV_STATE_PRESSED);
}

static void seg(am_menu_t *m, lv_obj_t *col, const char *title, int field, const char *const *labels, int n,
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
        lv_obj_t *l = label(b, sym ? t : _(t), sym ? &aos_sym_28 : aos_font_caption, on ? AM_C_ACCENT_INK : AM_C_TEXT);
        lv_obj_center(l);
    }
}

/* a wrapping column of wide choices (the Kickstarts, the memory) */
static void list_choices(am_menu_t *m, lv_obj_t *col, const char *title, int field, const char *const *labels, int n,
                         int current)
{
    section(col, title);
    lv_obj_t *r = row(col, 8);
    for (int i = 0; i < n; i++) {
        bool on = i == current;
        lv_obj_t *b = choice(m, r, field, i);
        lv_obj_set_size(b, LV_PCT(100), 60);
        style_btn(b, on);
        lv_obj_t *l = label(b, labels[i], aos_font_caption, on ? AM_C_ACCENT_INK : AM_C_TEXT);
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_width(l, LV_PCT(90));
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 18, 0);
    }
}

/* a wrapping row of keys to choose */
static void keys_row(am_menu_t *m, lv_obj_t *col, const char *title, int field, uint8_t current)
{
    section(col, title);
    lv_obj_t *r = row(col, 8);
    for (int i = 0; i < BTN_KEYS_N; i++) {
        bool on = BTN_KEYS[i] == current;
        lv_obj_t *b = choice(m, r, field, BTN_KEYS[i]);
        lv_obj_set_size(b, m->land ? 118 : 128, 56);
        style_btn(b, on);
        const char *kn = am_key_name(BTN_KEYS[i]);
        bool act = BTN_KEYS[i] >= AM_ACT_FIRE2;
        lv_obj_t *l = label(b, act && BTN_KEYS[i] != AM_ACT_FIRE2 ? _(kn) : kn, aos_font_caption,
                            on ? AM_C_ACCENT_INK : AM_C_TEXT);
        lv_obj_center(l);
    }
}

static lv_obj_t *action(am_menu_t *m, lv_obj_t *parent, const char *sym, const char *text, int field, int value,
                        uint32_t bg)
{
    lv_obj_t *b = choice(m, parent, field, value);
    lv_obj_set_height(b, 104);
    lv_obj_set_flex_grow(b, 1);
    lv_obj_set_style_radius(b, 22, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x3A4868), LV_STATE_PRESSED);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(b, 4, 0);
    label(b, sym, &aos_sym_44, AM_C_TEXT);
    label(b, text, aos_font_caption, AM_C_TEXT);
    return b;
}

/* a disk: its name, and a key for each drive */
static void disk_line(am_menu_t *m, lv_obj_t *col, const char *title, int value)
{
    lv_obj_t *r = plain(col);
    lv_obj_set_size(r, LV_PCT(100), 72);
    lv_obj_set_style_bg_color(r, lv_color_hex(AM_C_CARD), 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(r, 16, 0);
    lv_obj_t *s = label(r, AOS_SYM_SD, &aos_sym_28, AM_C_DIM);
    lv_obj_align(s, LV_ALIGN_LEFT_MID, 14, 0);
    int bw = 96;
    lv_obj_t *l = label(r, title, aos_font_body, AM_C_TEXT);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(l, (m->land ? 600 : 676) - 70 - 2 * (bw + 10) - 20);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 56, 0);
    for (int d = 0; d < 2; d++) {
        lv_obj_t *b = choice(m, r, d ? F_DF1 : F_DF0, value);
        lv_obj_set_size(b, bw, 56);
        style_btn(b, false);
        lv_obj_align(b, LV_ALIGN_RIGHT_MID, d ? -8 : -8 - bw - 10, 0);
        lv_obj_center(label(b, d ? "DF1:" : "DF0:", aos_font_caption, AM_C_TEXT));
    }
}

/* ---------------------------------------------------------------------------
 * The tabs
 * ------------------------------------------------------------------------ */

static void tab_machine(am_app_t *a, am_menu_t *m, lv_obj_t *col)
{
    const am_media_t *md = am_play_media(a);
    bool *own = NULL;
    am_cfg_t *c = am_play_cfg(a, &own);
    am_status_t st;
    am_run_status(&st);
    if (md) {
        lv_obj_t *t = label(col, md->title, aos_font_title, AM_C_TEXT);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_width(t, LV_PCT(100));
    }
    if (st.kick[0]) note(col, st.kick);
    lv_obj_t *r = row(col, 14);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    action(m, r, AOS_SYM_PLAY, _("Seguir"), F_CONTINUE, 0, AM_C_CARD2);
    action(m, r, AOS_SYM_RESTART, _("Reiniciar"), F_RESET, 0, AM_C_CARD2);
    action(m, r, AOS_SYM_CLOSE, _("Salir"), F_QUIT, 0, 0x5A2026);
    lv_obj_t *r2 = row(col, 14);
    lv_obj_set_flex_flow(r2, LV_FLEX_FLOW_ROW);
    action(m, r2, AOS_SYM_DOWNLOAD, _("Guardar aquí"), F_SAVE, 0, AM_C_CARD2);
    action(m, r2, AOS_SYM_RESTART, _("Volver a lo guardado"), F_LOAD, 0, AM_C_CARD2);

    static const char *const VOL[] = { N_("Mudo"), "1", "2", "3", "4" };
    seg(m, col, _("Volumen"), F_VOLUME, VOL, 5, NULL, c->volume);

    /* the Kickstart: automatic, or one of those on the card */
    m->nkicks = am_kicks_find(m->kicks, AM_KICKS_MAX);
    const char *names[AM_KICKS_MAX + 1];
    char autoname[80];
    const am_kick_t *best = am_kick_pick(m->kicks, m->nkicks, 0);
    snprintf(autoname, sizeof autoname, "%s (%s)", _("Automático"), best ? best->name : _("ninguno"));
    names[0] = autoname;
    static char kn[AM_KICKS_MAX][64];
    for (int i = 0; i < m->nkicks; i++) {
        snprintf(kn[i], sizeof kn[i], "%s%s", m->kicks[i].name,
                 m->kicks[i].needs_020 ? _(" (del A1200: no sirve)")
                 : m->kicks[i].aros && !m->kicks[i].ext[0] ? _(" (falta aros-ext)") : "");
        names[i + 1] = kn[i];
    }
    list_choices(m, col, _("Kickstart (cambiarlo reinicia la máquina)"), F_KICK, names, m->nkicks + 1,
                 c->kick <= m->nkicks ? c->kick : 0);
    const char *mems[AM_MEM_N];
    for (int i = 0; i < AM_MEM_N; i++) mems[i] = _(am_mem_name(i));
    list_choices(m, col, _("Memoria (cambiarla reinicia la máquina)"), F_MEM, mems, AM_MEM_N, c->mem);
    static const char *const VID[] = { "PAL", "NTSC" };
    seg(m, col, _("Video (cambiarlo reinicia la máquina)"), F_NTSC, VID, 2, NULL, c->ntsc);
    static const char *const TURBO[] = { N_("Como la real"), N_("Rápida") };
    seg(m, col, _("Disquetera"), F_TURBO, TURBO, 2, NULL, c->turbo);
    note(col, _("La rápida gira ocho veces más ligero con los discos de AmigaDOS; los que tienen cargador propio "
                "van siempre a la velocidad real. Vale desde el próximo disco que se pone."));
    static const char *const OWN[] = { N_("Todos los discos"), N_("Sólo este") };
    seg(m, col, _("Estos ajustes valen para"), F_OWN, OWN, 2, NULL, *own ? 1 : 0);
    lv_obj_t *hint = label(col, _("Joystick: A elige, B vuelve, L y R cambian de pestaña. "
                                  "Ctrl y las dos teclas Amiga juntas reinician el Amiga, como el de verdad."),
                           aos_font_caption, AM_C_DIM);
    lv_obj_set_width(hint, LV_PCT(100));
    lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_pad_top(hint, 18, 0);
}

static void tab_disks(am_app_t *a, am_menu_t *m, lv_obj_t *col)
{
    const am_media_t *md = am_play_media(a);
    am_status_t st;
    am_run_status(&st);
    for (int d = 0; d < 2; d++) {
        section(col, d ? "DF1:" : "DF0:");
        if (st.df[d]) {
            lv_obj_t *r = row(col, 10);
            lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_t *t = label(r, st.dfname[d][0] ? st.dfname[d] : _("Un disco"), aos_font_body, AM_C_TEXT);
            lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
            lv_obj_set_flex_grow(t, 1);
            lv_obj_t *b = choice(m, r, F_EJECT, d);
            lv_obj_set_size(b, 150, 60);
            style_btn(b, false);
            lv_obj_center(label(b, _("Sacarlo"), aos_font_caption, AM_C_TEXT));
        } else {
            note(col, _("Vacía."));
        }
    }
    if (!m->sib && md && md->kind != AM_M_SYSTEM) {
        m->sib = am_psram(sizeof(am_media_t) * 16);
        if (m->sib) m->nsib = am_media_siblings(md, m->sib, 16);
    }
    if (m->nsib > 1) {
        section(col, _("Los discos de este juego"));
        for (int i = 0; i < m->nsib; i++) disk_line(m, col, m->sib[i].title, i);
    }
    section(col, _("Poner otro de la tarjeta"));
    m->nlib = am_lib_media(a, &m->lib);
    int shown = 0;
    for (int i = 0; i < m->nlib && (m->more || shown < 8); i++) {
        if (m->lib[i].kind == AM_M_SYSTEM) continue;
        if (shown >= MEDIA_SHOWN) break;
        disk_line(m, col, m->lib[i].title, 1000 + i);
        shown++;
    }
    if (!shown) note(col, _("No hay otros discos en la carpeta amiga de la tarjeta."));
    if (!m->more && shown >= 8) {
        lv_obj_t *b = choice(m, col, F_MORE, 0);
        lv_obj_set_size(b, LV_PCT(100), 56);
        style_btn(b, false);
        lv_obj_center(label(b, _("Ver más"), aos_font_caption, AM_C_TEXT));
    }
    if (md && md->kind != AM_M_SYSTEM) {
        section(col, _("El disco como vino"));
        note(col, _("El Amiga escribe en una copia del disco (los puntajes, lo que se guarda): el de la tarjeta "
                    "queda como estaba. Esto tira la copia y lo guardado y arranca de cero."));
        lv_obj_t *b = choice(m, col, F_ORIGINAL, 0);
        lv_obj_set_size(b, LV_PCT(100), 60);
        style_btn(b, false);
        lv_obj_center(label(b, _("Empezar de cero con el disco original"), aos_font_caption, AM_C_TEXT));
    }
}

static void tab_controls(am_app_t *a, am_menu_t *m, lv_obj_t *col)
{
    am_cfg_t *c = am_play_cfg(a, NULL);
    static const char *const PAN[] = { N_("Touchpad"), N_("Joystick"), N_("Nada") };
    static const int PANV[] = { AM_PANEL_MOUSE, AM_PANEL_JOY, AM_PANEL_NONE };
    seg(m, col, _("Debajo de la imagen, sin teclado"), F_PANEL, PAN, 3, PANV, c->panel);
    note(col, _("La imagen misma es un touchpad siempre: deslizá para mover el mouse y tocá para hacer clic "
                "(dos toques, doble clic). Para arrastrar, tocá y volvé a apoyar el dedo. El dedo quieto medio "
                "segundo, o dos dedos, aprietan el botón derecho: los menús del Workbench se abren así, se "
                "desliza hasta la opción y se suelta. Un mouse USB también anda. El joystick va "
                "en el puerto 2."));
    static const char *const KB[] = { N_("Sin teclado USB"), N_("Siempre"), N_("Nunca") };
    seg(m, col, _("El teclado en la pantalla"), F_KBD, KB, 3, NULL, c->kbd);
    static const char *const SP[] = { N_("Lento"), N_("Normal"), N_("Rápido"), N_("Muy rápido") };
    static const int SPV[] = { 1, 2, 3, 4 };
    seg(m, col, _("Velocidad del touchpad"), F_SPEED, SP, 4, SPV, c->speed);
    keys_row(m, col, _("Botón B (y la primera tecla junto a FIRE)"), F_BTN_B, c->btn[AM_BTN_B]);
    keys_row(m, col, _("Botón L (la segunda)"), F_BTN_L, c->btn[AM_BTN_L]);
    keys_row(m, col, _("Botón R (la tercera)"), F_BTN_R, c->btn[AM_BTN_R]);
    static const char *const SZ[] = { N_("Chico"), N_("Mediano"), N_("Grande") };
    seg(m, col, _("Tamaño del joystick en la pantalla"), F_SIZE, SZ, 3, NULL, c->size);
}

static void tab_picture(am_app_t *a, am_menu_t *m, lv_obj_t *col)
{
    am_cfg_t *c = am_play_cfg(a, NULL);
    static const char *const OV[] = { N_("Todo"), N_("Normal"), N_("Justo") };
    seg(m, col, _("Overscan (el borde alrededor)"), F_OVER, OV, 3, NULL, c->over);
    static const char *const SCAN[] = { N_("No"), N_("Suaves"), N_("Marcadas") };
    seg(m, col, _("Líneas de barrido"), F_SCAN, SCAN, 3, NULL, c->scan);
    static const char *const ONOFF[] = { N_("No"), N_("Sí") };
    seg(m, col, _("Máscara de monitor CRT"), F_CRT, ONOFF, 2, NULL, c->crt);
    seg(m, col, _("Colores de un monitor PAL"), F_MONO, ONOFF, 2, NULL, c->mono);
    static const char *const SC[] = { N_("Llenar"), N_("Entera (nítida)") };
    seg(m, col, _("Escala"), F_SCALE, SC, 2, NULL, c->scale);
    static const char *const SK[] = { N_("Todos"), N_("Automático"), N_("La mitad") };
    seg(m, col, _("Cuadros que se dibujan"), F_SKIP, SK, 3, NULL, c->skip);
    note(col, _("Dibujar la imagen le quita tiempo al Amiga. En automático, cuando un juego no llega a su "
                "velocidad se dibuja uno de cada dos cuadros y el juego corre a su velocidad."));
}

static void build_tab(am_app_t *a, int keep_sel)
{
    am_menu_t *m = M_of(a);
    lv_obj_clean(m->col);
    m->n = 0;
    for (int i = 0; i < AM_TAB_N; i++) {
        bool on = i == m->tab;
        lv_obj_set_style_bg_color(m->tabs[i], lv_color_hex(on ? AM_C_ACCENT : AM_C_CARD), 0);
        lv_obj_t *l = lv_obj_get_child(m->tabs[i], 0);
        if (l) lv_obj_set_style_text_color(l, lv_color_hex(on ? AM_C_ACCENT_INK : AM_C_TEXT), 0);
        add_item(m, m->tabs[i]);
    }
    switch (m->tab) {
    case AM_TAB_MACHINE: tab_machine(a, m, m->col); break;
    case AM_TAB_DISKS: tab_disks(a, m, m->col); break;
    case AM_TAB_CONTROLS: tab_controls(a, m, m->col); break;
    default: tab_picture(a, m, m->col); break;
    }
    lv_obj_t *pad_bottom = plain(m->col);
    lv_obj_set_size(pad_bottom, 10, 30);
    if (m->shown) mark(m, false);
    m->sel = keep_sel >= 0 && keep_sel < m->n ? keep_sel : (m->n > AM_TAB_N ? AM_TAB_N : 0);
    if (m->shown) mark(m, true);
}

/* ---------------------------------------------------------------------------
 * Choosing
 * ------------------------------------------------------------------------ */

static void save(am_app_t *a)
{
    const am_media_t *md = am_play_media(a);
    bool *own = NULL;
    am_cfg_t *c = am_play_cfg(a, &own);
    if (!md || !c) return;
    am_cfg_save(md->key, c, *own);
}

static int index_of(am_menu_t *m, lv_obj_t *o)
{
    for (int i = 0; i < m->n; i++)
        if (m->items[i] == o) return i;
    return -1;
}

static void choice_cb(lv_event_t *e)
{
    am_app_t *a = lv_event_get_user_data(e);
    am_menu_t *m = M_of(a);
    if (!m || !m->open) return;
    lv_obj_t *o = lv_event_get_current_target(e);
    intptr_t ud = (intptr_t)lv_obj_get_user_data(o);
    int field = (int)(ud >> 16), v = (int)(int16_t)(ud & 0xFFFF);
    bool *own = NULL;
    am_cfg_t *c = am_play_cfg(a, &own);
    if (!c) return;
    int sel = index_of(m, o);
    bool rebuild = true, apply = true;
    switch (field) {
    case F_OVER: c->over = (uint8_t)v; break;
    case F_SCAN: c->scan = (uint8_t)v; break;
    case F_CRT: c->crt = (uint8_t)v; break;
    case F_MONO: c->mono = (uint8_t)v; break;
    case F_SCALE: c->scale = (uint8_t)v; break;
    case F_SKIP: c->skip = (uint8_t)v; break;
    case F_TURBO: c->turbo = (uint8_t)v; break;
    case F_VOLUME: c->volume = (uint8_t)v; break;
    case F_PANEL: c->panel = (uint8_t)v; break;
    case F_KBD: c->kbd = (uint8_t)v; break;
    case F_SPEED: c->speed = (uint8_t)v; break;
    case F_BTN_B: c->btn[AM_BTN_B] = (uint8_t)v; break;
    case F_BTN_L: c->btn[AM_BTN_L] = (uint8_t)v; break;
    case F_BTN_R: c->btn[AM_BTN_R] = (uint8_t)v; break;
    case F_SIZE: c->size = (uint8_t)v; break;
    case F_KICK: case F_MEM: case F_NTSC: {
        uint8_t *f = field == F_KICK ? &c->kick : field == F_MEM ? &c->mem : &c->ntsc;
        if (*f == v) {
            rebuild = apply = false;
            break;
        }
        *f = (uint8_t)v;
        save(a);
        m->close_req = 3;
        rebuild = apply = false;
        break;
    }
    case F_OWN: {
        const am_media_t *md = am_play_media(a);
        *own = v != 0;
        if (!*own && md) {
            am_cfg_save(md->key, c, false);
            am_cfg_load(NULL, c);
        }
        break;
    }
    case F_CONTINUE: m->close_req = 1; rebuild = apply = false; break;
    case F_RESET: am_run_reset(); m->close_req = 1; rebuild = apply = false; break;
    case F_QUIT: m->close_req = 2; rebuild = apply = false; break;
    case F_SAVE:
        am_run_state_slot(true);
        aos_ui_toast(_("Guardado"), 1200);
        m->close_req = 1;
        rebuild = apply = false;
        break;
    case F_LOAD:
        am_run_state_slot(false);
        m->close_req = 1;
        rebuild = apply = false;
        break;
    case F_DF0: case F_DF1: {
        const am_media_t *md = NULL;
        if (v >= 1000 && v - 1000 < m->nlib) md = &m->lib[v - 1000];
        else if (v >= 0 && v < m->nsib && m->sib) md = &m->sib[v];
        if (md) {
            int d = field == F_DF1;
            am_run_insert(d, md);
            char t[120];
            snprintf(t, sizeof t, "%s: %s", d ? "DF1" : "DF0", md->title);
            aos_ui_toast(t, 1500);
        }
        m->close_req = 1;
        rebuild = apply = false;
        break;
    }
    case F_EJECT: am_run_eject(v); apply = false; break;
    case F_MORE: m->more = true; apply = false; break;
    case F_ORIGINAL: m->close_req = 4; rebuild = apply = false; break;
    default: rebuild = apply = false; break;
    }
    if (apply) {
        save(a);
        am_play_apply(a);
    }
    if (rebuild) m->rebuild = 1 + (sel < 0 ? 0 : sel);
}

static void tab_cb(lv_event_t *e)
{
    am_app_t *a = lv_event_get_user_data(e);
    am_menu_t *m = M_of(a);
    lv_obj_t *o = lv_event_get_current_target(e);
    for (int i = 0; i < AM_TAB_N; i++) {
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

static void sheet_build(am_app_t *a)
{
    am_menu_t *m = M_of(a);
    int x, y, w, h;
    am_play_sheet_area(a, &x, &y, &w, &h);
    m->land = lv_obj_get_width(a->root) > lv_obj_get_height(a->root);
    if (m->sheet) lv_obj_delete(m->sheet);
    m->sheet = plain(a->root);
    lv_obj_set_pos(m->sheet, x, y);
    lv_obj_set_size(m->sheet, w, h);
    lv_obj_set_style_bg_color(m->sheet, lv_color_hex(AM_C_BG), 0);
    lv_obj_set_style_bg_opa(m->sheet, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(m->sheet, m->land ? 0 : 28, 0);
    lv_obj_add_flag(m->sheet, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *bar = plain(m->sheet);
    lv_obj_set_pos(bar, 20, 18);
    lv_obj_set_size(bar, w - 40, 72);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(bar, 10, 0);
    lv_obj_add_flag(bar, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    static const char *const NAMES[AM_TAB_N] = { N_("Máquina"), N_("Discos"), N_("Controles"), N_("Imagen") };
    for (int i = 0; i < AM_TAB_N; i++) {
        lv_obj_t *t = plain(bar);
        lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_height(t, 64);
        lv_obj_set_flex_grow(t, 1);
        lv_obj_set_style_radius(t, 32, 0);
        lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
        lv_obj_t *l = label(t, _(NAMES[i]), aos_font_caption, AM_C_TEXT);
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

void am_menu_open(am_app_t *a, int tab)
{
    am_menu_t *m = M_of(a);
    if (!m) {
        m = lv_malloc_zeroed(sizeof *m);
        if (!m) return;
        a->M = m;
    }
    m->a = a;
    m->open = true;
    m->tab = tab >= 0 && tab < AM_TAB_N ? tab : AM_TAB_MACHINE;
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

void am_menu_close(am_app_t *a)
{
    am_menu_t *m = M_of(a);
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

bool am_menu_is_open(am_app_t *a)
{
    am_menu_t *m = M_of(a);
    return m && m->open;
}

void am_menu_resize(am_app_t *a)
{
    am_menu_t *m = M_of(a);
    if (!m || !m->open) return;
    int x, y, w, h;
    am_play_sheet_area(a, &x, &y, &w, &h);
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

void am_menu_step(am_app_t *a)
{
    am_menu_t *m = M_of(a);
    if (!m || !m->open) return;
    if (m->close_req) {
        int r = m->close_req;
        m->close_req = 0;
        am_menu_close(a);
        if (r == 2) {
            am_play_close(a);
        } else {
            am_play_resume(a);
            if (r >= 3) am_play_restart(a, r == 4);
        }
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
        am_menu_close(a);
        am_play_resume(a);
        return;
    }
    if (aos_pad_pressed(&m->pad, AOS_PAD_L | AOS_PAD_R)) {
        m->tab = (m->tab + (aos_pad_pressed(&m->pad, AOS_PAD_R) ? 1 : AM_TAB_N - 1)) % AM_TAB_N;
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
        if (m->sel != before && m->sel >= AM_TAB_N) lv_obj_scroll_to_view_recursive(m->items[m->sel], LV_ANIM_ON);
    } else if (click) {
        lv_obj_send_event(m->items[m->sel], LV_EVENT_CLICKED, NULL);
    }
}
