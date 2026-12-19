/*
 * P4OS - DOS: the menu.
 *
 * A sheet beside the paused PC, never over its picture (below it upright,
 * to its right lying down), so what is chosen is seen at once on the PC's
 * last frame. Four tabs:
 *
 *   PC         continue, Ctrl+Alt+Del, switch it off and on, leave; the
 *              volume and the clock (they change at once); the CPU, the
 *              video card, the sound cards, the mouse and the memory
 *              (they change when the PC is switched on again)
 *   Discos     a drive, and what goes in it: floppies change at once (the
 *              PC sees the disk changed), the hard disks and folders when
 *              the PC starts again; which drive it boots from; FreeDOS
 *              written to dos/c again
 *   Imagen     colour or a phosphor, scanlines, a CRT's mask, brightness,
 *              4:3 or the whole box
 *   Controles  when the keyboard shows itself, the touchpad's speed, the
 *              gamepad as keys or as the PC's joystick, and its keys
 *
 * Every choice is saved at once (ds_cfg_save). Opened by the toolbar, the
 * back gesture, START on a gamepad, the keyboard's Menu key or the BOOT
 * button; B, START or the back gesture close it. The gamepad's d-pad and
 * A go through it (the nearest button that way, an outline, A presses);
 * L and R change the tab.
 */
#include "ds.h"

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

/* what a choice button changes */
enum {
    F_CONTINUE, F_CAD, F_POWER, F_QUIT, F_VOLUME, F_SPEED, F_CPU, F_VIDEO, F_ADLIB, F_SB, F_MOUSE, F_MEM, F_EXT,
    F_DRIVE, F_MEDIA, F_BOOT, F_FREEDOS, F_PALETTE, F_SCAN, F_MASK, F_BRIGHT, F_FILL, F_OSK, F_TOUCH, F_PAD,
    F_PICK, F_KEY,
};

#define ITEMS_MAX 160

struct ds_menu {
    ds_app_t   *a;
    lv_obj_t   *sheet;
    lv_obj_t   *col;
    lv_obj_t   *tabs[DS_TAB_N];
    int         tab;
    lv_obj_t   *items[ITEMS_MAX];
    int         n;
    int         sel;
    bool        shown;
    aos_pad_t   pad;
    bool        open;
    bool        land;
    int         close_req;          /* 1: continue, 2: quit, 3: power cycle */
    int         rebuild;
    bool        to_top;
    int         drive;              /* the drive whose disks are listed     */
    int         pick;               /* the gamepad button whose key is chosen */
    ds_media_t *media;
    int         nmedia;
    bool        machine_changed;    /* settings that wait for a restart     */
};

/* ---------------------------------------------------------------------------
 * The gamepad's outline
 * ------------------------------------------------------------------------ */

static void mark(ds_menu_t *m, bool on)
{
    if (m->sel < 0 || m->sel >= m->n) return;
    lv_obj_t *o = m->items[m->sel];
    if (!o || !lv_obj_is_valid(o)) return;
    lv_obj_set_style_outline_width(o, on ? 5 : 0, 0);
    lv_obj_set_style_outline_pad(o, on ? 4 : 0, 0);
    lv_obj_set_style_outline_color(o, lv_color_white(), 0);
    lv_obj_set_style_outline_opa(o, LV_OPA_COVER, 0);
}

static void nav_set(ds_menu_t *m, int sel)
{
    if (m->shown) mark(m, false);
    m->sel = sel >= 0 && sel < m->n ? sel : 0;
    if (m->shown) mark(m, true);
}

static void nav_move(ds_menu_t *m, uint32_t dirs)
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

static void add_item(ds_menu_t *m, lv_obj_t *o)
{
    if (m->n < ITEMS_MAX) m->items[m->n++] = o;
}

static void choice_cb(lv_event_t *e);

static lv_obj_t *choice(ds_menu_t *m, lv_obj_t *parent, int field, int value)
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
    lv_obj_t *l = label(col, text, aos_font_small, DS_C_DIM);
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
    lv_obj_t *h = label(col, text, aos_font_caption, DS_C_DIM);
    lv_obj_set_width(h, LV_PCT(100));
    lv_label_set_long_mode(h, LV_LABEL_LONG_MODE_WRAP);
}

static void chip_style(lv_obj_t *b, bool on)
{
    lv_obj_set_style_radius(b, 16, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(on ? DS_C_ACCENT : DS_C_CARD2), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x44445A), LV_STATE_PRESSED);
}

/* a row of options side by side; labels already translated when 'raw' */
static void seg_x(ds_menu_t *m, lv_obj_t *col, const char *title, int field, const char *const *labels, int n,
                  const int *values, int current, bool raw)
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
        chip_style(b, on);
        lv_obj_t *l = label(b, raw ? labels[i] : _(labels[i]), aos_font_caption, on ? DS_C_ACCENT_INK : DS_C_TEXT);
        lv_obj_center(l);
    }
}

static void seg(ds_menu_t *m, lv_obj_t *col, const char *title, int field, const char *const *labels, int n,
                const int *values, int current)
{
    seg_x(m, col, title, field, labels, n, values, current, false);
}

/* options that wrap, for longer lists */
static lv_obj_t *chip(ds_menu_t *m, lv_obj_t *r, int field, int value, const char *text, bool on, int w)
{
    lv_obj_t *b = choice(m, r, field, value);
    lv_obj_set_size(b, w, 64);
    chip_style(b, on);
    lv_obj_t *l = label(b, text, aos_font_caption, on ? DS_C_ACCENT_INK : DS_C_TEXT);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(l, w - 16);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(l);
    return b;
}

static lv_obj_t *action(ds_menu_t *m, lv_obj_t *parent, const char *sym, const char *text, int field, uint32_t bg)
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
    label(b, sym, &aos_sym_44, DS_C_TEXT);
    lv_obj_t *l = label(b, text, aos_font_caption, DS_C_TEXT);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    return b;
}

/* ---------------------------------------------------------------------------
 * The tabs
 * ------------------------------------------------------------------------ */

static const char *const YESNO[] = { N_("No"), N_("Sí") };

static void tab_pc(ds_app_t *a, ds_menu_t *m, lv_obj_t *col)
{
    ds_cfg_t *c = &a->cfg;
    ds_status_t st;
    ds_run_status(&st);
    char sub[120];
    static const char *const CARD[] = { "CGA", "EGA", "VGA", "Hercules" };
    if (c->cpu == XT_CPU_286 && c->ext_kb)
        snprintf(sub, sizeof sub, "%s  ·  %s  ·  %d KB + %d MB", "80286", CARD[c->video & 3], c->mem_kb,
                 c->ext_kb / 1024);
    else
        snprintf(sub, sizeof sub, "%s  ·  %s  ·  %d KB", c->cpu == XT_CPU_286 ? "80286" : "8088",
                 CARD[c->video & 3], c->mem_kb);
    lv_obj_t *t = label(col, sub, aos_font_title, DS_C_TEXT);
    lv_obj_set_width(t, LV_PCT(100));
    if (st.fps > 0) {
        char line[96];
        snprintf(line, sizeof line, _("%.1f MHz, %.0f%% del procesador de la placa"), (double)st.mhz,
                 (double)st.load);
        label(col, line, aos_font_small, DS_C_DIM);
    }
    lv_obj_t *r = row(col, 14);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    action(m, r, AOS_SYM_PLAY, _("Seguir"), F_CONTINUE, DS_C_CARD2);
    action(m, r, AOS_SYM_RESTART, "Ctrl+Alt+Del", F_CAD, DS_C_CARD2);
    action(m, r, AOS_SYM_POWER, _("Apagar y prender"), F_POWER, m->machine_changed ? 0x1E5A78 : DS_C_CARD2);
    action(m, r, AOS_SYM_CLOSE, _("Salir"), F_QUIT, 0x5A2026);

    static const char *const VOL[] = { N_("Mudo"), "1", "2", "3", "4" };
    seg(m, col, _("Volumen"), F_VOLUME, VOL, 5, NULL, c->volume);

    section(col, _("Velocidad"));
    lv_obj_t *sr = row(col, 10);
    int cw = m->land ? 170 : 200;
    for (int i = 0; i < DS_SPEED_N; i++) {
        const char *n = i == DS_SPEED_MAX ? _("Lo más rápido") : ds_speed_name(i);
        chip(m, sr, F_SPEED, i, n, c->speed == i, cw);
    }
    note(col, _("Muchos juegos de la época van demasiado rápido en una PC rápida: 4,77 MHz es la XT de IBM. "
                "La velocidad cambia en el momento."));

    if (m->machine_changed) {
        lv_obj_t *w = label(col, _("Los cambios de abajo valen al apagar y prender la PC."), aos_font_small,
                            0xF0C060);
        lv_obj_set_width(w, LV_PCT(100));
        lv_label_set_long_mode(w, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_pad_top(w, 14, 0);
    }
    static const char *const CPU[] = { "8088", "80286" };
    seg_x(m, col, _("Procesador"), F_CPU, CPU, 2, NULL, c->cpu, true);
    static const char *const VID[] = { "CGA", "EGA", "VGA", "Hercules" };
    seg_x(m, col, _("Placa de video"), F_VIDEO, VID, 4, NULL, c->video, true);
    seg(m, col, "AdLib", F_ADLIB, YESNO, 2, NULL, c->adlib);
    seg(m, col, "Sound Blaster", F_SB, YESNO, 2, NULL, c->sb);
    seg(m, col, _("Mouse (en COM1)"), F_MOUSE, YESNO, 2, NULL, c->mouse);
    static const char *const MEM[] = { "256 KB", "512 KB", "640 KB" };
    static const int MEMV[] = { 256, 512, 640 };
    seg_x(m, col, _("Memoria"), F_MEM, MEM, 3, MEMV, c->mem_kb, true);
    if (c->cpu == XT_CPU_286) {
        static const char *const EXT[] = { N_("Ninguna"), "1 MB", "2 MB", "4 MB" };
        static const int EXTV[] = { 0, 1024, 2048, 4096 };
        seg(m, col, _("Memoria extendida"), F_EXT, EXT, 4, EXTV, c->ext_kb);
    }
    note(col, _("El 286 tiene modo real y modo protegido, como un AT: los programas para 8086, 80186 y 286, "
                "HIMEM, los extensores de DOS y Windows 3.x en modo estándar, que pide 1 MB extendido. "
                "Sin coprocesador."));
}

static void tab_disks(ds_app_t *a, ds_menu_t *m, lv_obj_t *col)
{
    ds_cfg_t *c = &a->cfg;
    static const char *const DRV[] = { "A:", "B:", "C:", "D:" };
    seg_x(m, col, _("Unidad"), F_DRIVE, DRV, 4, NULL, m->drive, true);
    const char *cur = c->drive[m->drive];
    char line[200];
    snprintf(line, sizeof line, "%s %s", DRV[m->drive], cur[0] ? cur : _("(vacía)"));
    lv_obj_t *t = label(col, line, aos_font_title, DS_C_TEXT);
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(t, LV_PCT(100));

    bool floppy = m->drive < 2;
    lv_obj_t *r = row(col, 10);
    int cw = m->land ? 262 : 310;
    chip(m, r, F_MEDIA, 0xFFFF, floppy ? _("Sacar el disquete") : _("Ninguno"), !cur[0], cw);
    int shown = 0;
    for (int i = 0; i < m->nmedia; i++) {
        const ds_media_t *md = &m->media[i];
        bool fits = floppy ? md->kind == DS_M_FLOPPY : md->kind != DS_M_FLOPPY;
        if (!fits) continue;
        char text[DS_NAME_MAX * 2 + 16];
        if (md->kind == DS_M_FOLDER) snprintf(text, sizeof text, "%s/", md->name);
        else snprintf(text, sizeof text, "%s", md->name);
        chip(m, r, F_MEDIA, i, text, !strcmp(md->name, cur), cw);
        shown++;
    }
    if (!shown) note(col, floppy ? _("No hay imágenes de disquete en la carpeta dos/ de la tarjeta (.img, .ima).")
                                  : _("No hay carpetas ni imágenes de disco rígido en dos/."));
    note(col, floppy ? _("El disquete cambia en el momento: el programa lo ve como un disco nuevo.")
                     : _("Una carpeta de dos/ es un disco rígido: lo que DOS escribe vuelve a la tarjeta. "
                         "El cambio vale al apagar y prender la PC."));

    static const char *const BOOT[] = { "C:", "A:" };
    seg_x(m, col, _("Arrancar de"), F_BOOT, BOOT, 2, NULL, c->boot_a, true);
    note(col, _("Los juegos que arrancan solos de un disquete, desde A:. FreeDOS está en C:, la carpeta dos/c."));
    lv_obj_t *rr = row(col, 14);
    lv_obj_set_flex_flow(rr, LV_FLEX_FLOW_ROW);
    action(m, rr, AOS_SYM_RESTART, _("Escribir FreeDOS en dos/c de nuevo"), F_FREEDOS, DS_C_CARD2);
}

static void tab_picture(ds_app_t *a, ds_menu_t *m, lv_obj_t *col)
{
    ds_cfg_t *c = &a->cfg;
    section(col, _("Colores"));
    lv_obj_t *r = row(col, 12);
    int bw = m->land ? 176 : 196;
    for (int p = 0; p < DS_PAL_N; p++) {
        bool on = c->palette == p;
        lv_obj_t *b = choice(m, r, F_PALETTE, p);
        lv_obj_set_size(b, bw, 92);
        lv_obj_set_style_radius(b, 16, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(DS_C_CARD2), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(b, on ? 5 : 2, 0);
        lv_obj_set_style_border_color(b, lv_color_hex(on ? DS_C_ACCENT : 0x50505E), 0);
        lv_obj_set_style_clip_corner(b, true, 0);
        for (int i = 0; i < 4; i++) {
            lv_obj_t *s = plain(b);
            lv_obj_remove_flag(s, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_size(s, (bw - 4) / 4 + 1, 26);
            lv_obj_set_pos(s, i * (bw - 4) / 4, 92 - 4 - 26);
            lv_obj_set_style_bg_color(s, lv_color_hex(ds_palette_swatch(p, i)), 0);
            lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
        }
        lv_obj_t *l = label(b, _(ds_palette_name(p)), aos_font_caption, DS_C_TEXT);
        lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 12);
    }
    static const char *const SCAN[] = { N_("No"), N_("Suaves"), N_("Marcadas") };
    seg(m, col, _("Líneas de barrido"), F_SCAN, SCAN, 3, NULL, c->scan);
    static const char *const MASK[] = { N_("No"), N_("Suave"), N_("Marcada") };
    seg(m, col, _("Máscara de monitor"), F_MASK, MASK, 3, NULL, c->mask);
    static const char *const BR[] = { "60%", "80%", "100%", "120%", "140%" };
    static const int BRV[] = { 60, 80, 100, 120, 140 };
    seg_x(m, col, _("Brillo"), F_BRIGHT, BR, 5, BRV, c->bright, true);
    static const char *const FILL[] = { N_("4:3, como el monitor"), N_("Llenar") };
    seg(m, col, _("Forma"), F_FILL, FILL, 2, NULL, c->fill);
    note(col, _("Las líneas de barrido se ven en los modos de 200 líneas (CGA, EGA y el 13h del VGA)."));
}

static void tab_controls(ds_app_t *a, ds_menu_t *m, lv_obj_t *col)
{
    ds_cfg_t *c = &a->cfg;
    static const char *const OSK[] = { N_("Siempre"), N_("Nunca"), N_("Sin teclado físico") };
    seg(m, col, _("Teclado en pantalla"), F_OSK, OSK, 3, NULL, c->osk);
    note(col, _("Con \"Sin teclado físico\", se oculta solo cuando hay un teclado conectado. La tecla Teclado "
                "de la barra lo muestra y lo oculta igual. Shift, Ctrl y Alt tocados solos esperan la tecla "
                "siguiente."));
    static const char *const SP[] = { N_("Lento"), N_("Normal"), N_("Rápido"), N_("Muy rápido") };
    static const int SPV[] = { 1, 2, 3, 4 };
    seg(m, col, _("Mouse con el dedo"), F_TOUCH, SP, 4, SPV, c->touch_speed);
    note(col, _("El dedo sobre la imagen mueve el mouse como un touchpad: tocar es hacer clic, tocar con dos "
                "dedos es el botón derecho, y dejar el dedo quieto un momento aprieta el izquierdo para "
                "arrastrar. Un mouse USB o Bluetooth anda solo. DOS lo ve en COM1 (CuteMouse)."));

    static const char *const PAD[] = { N_("Teclas"), N_("Joystick de la PC") };
    seg(m, col, _("El joystick de la placa"), F_PAD, PAD, 2, NULL, c->pad);
    if (c->pad == DS_PAD_GAMEPORT)
        note(col, _("La cruz y la palanca son el joystick del puerto de juegos; A y B sus botones. L y R, "
                    "las teclas de abajo. Cambia al apagar y prender la PC."));
    else note(col, _("La cruz son las flechas; A, B, L y R, las teclas de abajo."));

    static const char *const PICK[] = { N_("Botón A"), N_("Botón B"), N_("Botón L"), N_("Botón R") };
    seg(m, col, _("Teclas en los botones"), F_PICK, PICK, 4, NULL, m->pick);
    uint16_t cur = c->padkey[m->pick];
    const uint16_t *keys;
    int nk = ds_pad_keys(&keys);
    lv_obj_t *r = row(col, 8);
    int kw = m->land ? 108 : 124;
    for (int i = 0; i < nk; i++) chip(m, r, F_KEY, keys[i], ds_sc_name(keys[i]), keys[i] == cur, kw);
    note(col, _("START abre este menú."));
}

static void tab_cb(lv_event_t *e);

static void build_tab(ds_app_t *a, int keep_sel)
{
    ds_menu_t *m = a->M;
    lv_obj_clean(m->col);
    m->n = 0;
    for (int i = 0; i < DS_TAB_N; i++) {
        bool on = i == m->tab;
        lv_obj_set_style_bg_color(m->tabs[i], lv_color_hex(on ? DS_C_ACCENT : DS_C_CARD), 0);
        lv_obj_t *l = lv_obj_get_child(m->tabs[i], 0);
        if (l) lv_obj_set_style_text_color(l, lv_color_hex(on ? DS_C_ACCENT_INK : DS_C_TEXT), 0);
        add_item(m, m->tabs[i]);
    }
    switch (m->tab) {
    case DS_TAB_PC: tab_pc(a, m, m->col); break;
    case DS_TAB_DISKS: tab_disks(a, m, m->col); break;
    case DS_TAB_PICTURE: tab_picture(a, m, m->col); break;
    default: tab_controls(a, m, m->col); break;
    }
    lv_obj_t *pad_bottom = plain(m->col);
    lv_obj_set_size(pad_bottom, 10, 30);
    if (m->shown) mark(m, false);
    m->sel = keep_sel >= 0 && keep_sel < m->n ? keep_sel : (m->n > DS_TAB_N ? DS_TAB_N : 0);
    if (m->shown) mark(m, true);
}

/* ---------------------------------------------------------------------------
 * Choosing
 * ------------------------------------------------------------------------ */

static int index_of(ds_menu_t *m, lv_obj_t *o)
{
    for (int i = 0; i < m->n; i++)
        if (m->items[i] == o) return i;
    return -1;
}

static void choice_cb(lv_event_t *e)
{
    ds_app_t *a = lv_event_get_user_data(e);
    ds_menu_t *m = a->M;
    if (!m || !m->open) return;
    lv_obj_t *o = lv_event_get_current_target(e);
    intptr_t ud = (intptr_t)lv_obj_get_user_data(o);
    int field = (int)(ud >> 16), v = (int)(ud & 0xFFFF);
    ds_cfg_t *c = &a->cfg;
    int sel = index_of(m, o);
    bool rebuild = true, apply = true, save = true;
    switch (field) {
    case F_CONTINUE: m->close_req = 1; rebuild = apply = save = false; break;
    case F_CAD: ds_run_reset(); m->close_req = 1; rebuild = apply = save = false; break;
    case F_POWER: m->close_req = 3; rebuild = apply = save = false; break;
    case F_QUIT: m->close_req = 2; rebuild = apply = save = false; break;
    case F_VOLUME: c->volume = (uint8_t)v; break;
    case F_SPEED: c->speed = (uint8_t)v; break;
    case F_CPU: c->cpu = (uint8_t)v; m->machine_changed = true; break;
    case F_VIDEO: c->video = (uint8_t)v; m->machine_changed = true; break;
    case F_ADLIB: c->adlib = (uint8_t)v; m->machine_changed = true; break;
    case F_SB: c->sb = (uint8_t)v; m->machine_changed = true; break;
    case F_MOUSE: c->mouse = (uint8_t)v; m->machine_changed = true; break;
    case F_MEM: c->mem_kb = (uint16_t)v; m->machine_changed = true; break;
    case F_EXT: c->ext_kb = (uint16_t)v; m->machine_changed = true; break;
    case F_DRIVE: m->drive = v; apply = save = false; m->to_top = false; break;
    case F_MEDIA: {
        const char *name = v == 0xFFFF || v >= m->nmedia ? "" : m->media[v].name;
        snprintf(c->drive[m->drive], sizeof c->drive[0], "%s", name);
        if (m->drive < 2) ds_run_insert(m->drive, name);
        else m->machine_changed = true;
        break;
    }
    case F_BOOT: c->boot_a = (uint8_t)v; m->machine_changed = true; break;
    case F_FREEDOS:
        aos_ui_toast(ds_freedos_install(true) ? _("FreeDOS está en dos/c de nuevo") : _("No se pudo escribir FreeDOS"),
                     2500);
        apply = save = false;
        break;
    case F_PALETTE: c->palette = (uint8_t)v; break;
    case F_SCAN: c->scan = (uint8_t)v; break;
    case F_MASK: c->mask = (uint8_t)v; break;
    case F_BRIGHT: c->bright = (uint8_t)v; break;
    case F_FILL: c->fill = (uint8_t)v; break;
    case F_OSK: c->osk = (uint8_t)v; break;
    case F_TOUCH: c->touch_speed = (uint8_t)v; break;
    case F_PAD: c->pad = (uint8_t)v; m->machine_changed = true; break;
    case F_PICK: m->pick = v; apply = save = false; break;
    case F_KEY: c->padkey[m->pick] = (uint16_t)v; break;
    default: rebuild = apply = save = false; break;
    }
    if (save) ds_cfg_save(c);
    if (apply) ds_play_apply(a);
    if (rebuild) m->rebuild = 1 + (sel < 0 ? 0 : sel);
}

static void tab_cb(lv_event_t *e)
{
    ds_app_t *a = lv_event_get_user_data(e);
    ds_menu_t *m = a->M;
    lv_obj_t *o = lv_event_get_current_target(e);
    for (int i = 0; i < DS_TAB_N; i++) {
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

static void sheet_build(ds_app_t *a)
{
    ds_menu_t *m = a->M;
    int x, y, w, h;
    ds_play_sheet_area(a, &x, &y, &w, &h);
    m->land = lv_obj_get_width(a->root) > lv_obj_get_height(a->root);
    if (m->sheet) lv_obj_delete(m->sheet);
    m->sheet = plain(a->root);
    lv_obj_set_pos(m->sheet, x, y);
    lv_obj_set_size(m->sheet, w, h);
    lv_obj_set_style_bg_color(m->sheet, lv_color_hex(DS_C_BG), 0);
    lv_obj_set_style_bg_opa(m->sheet, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(m->sheet, m->land ? 0 : 28, 0);
    lv_obj_add_flag(m->sheet, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *bar = plain(m->sheet);
    lv_obj_set_pos(bar, 24, 20);
    lv_obj_set_size(bar, w - 48, 72);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(bar, 10, 0);
    lv_obj_add_flag(bar, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    static const char *const NAMES[DS_TAB_N] = { "PC", N_("Discos"), N_("Imagen"), N_("Controles") };
    for (int i = 0; i < DS_TAB_N; i++) {
        lv_obj_t *t = plain(bar);
        lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_height(t, 64);
        lv_obj_set_flex_grow(t, 1);
        lv_obj_set_style_radius(t, 32, 0);
        lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
        lv_obj_t *l = label(t, i ? _(NAMES[i]) : NAMES[i], aos_font_caption, DS_C_TEXT);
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

void ds_menu_open(ds_app_t *a, int tab)
{
    ds_menu_t *m = a->M;
    if (!m) {
        m = lv_malloc_zeroed(sizeof *m);
        if (!m) return;
        a->M = m;
        m->drive = 0;
    }
    m->a = a;
    m->open = true;
    m->close_req = 0;
    m->rebuild = 0;
    m->sheet = NULL;
    m->shown = false;
    m->n = 0;
    m->sel = 0;
    if (tab >= 0 && tab < DS_TAB_N) m->tab = tab;
    if (!m->media) m->media = ds_psram(DS_MEDIA_MAX * sizeof(ds_media_t));
    m->nmedia = m->media ? ds_media_scan(m->media, DS_MEDIA_MAX) : 0;
    sheet_build(a);
    aos_pad_reset(&m->pad, lv_tick_get());
}

void ds_menu_close(ds_app_t *a)
{
    ds_menu_t *m = a->M;
    if (!m || !m->open) return;
    m->open = false;
    m->n = 0;
    if (m->sheet) lv_obj_delete(m->sheet);
    m->sheet = NULL;
    m->col = NULL;
}

void ds_menu_free(ds_app_t *a)
{
    ds_menu_t *m = a->M;
    if (!m) return;
    ds_menu_close(a);
    free(m->media);                     /* 300 names: kept between openings of the menu */
    m->media = NULL;
    m->nmedia = 0;
    lv_free(m);
    a->M = NULL;
}

bool ds_menu_is_open(ds_app_t *a)
{
    ds_menu_t *m = a->M;
    return m && m->open;
}

void ds_menu_resize(ds_app_t *a)
{
    ds_menu_t *m = a->M;
    if (!m || !m->open) return;
    int x, y, w, h;
    ds_play_sheet_area(a, &x, &y, &w, &h);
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

void ds_menu_step(ds_app_t *a)
{
    ds_menu_t *m = a->M;
    if (!m || !m->open) return;
    if (m->close_req) {
        int r = m->close_req;
        m->close_req = 0;
        ds_menu_close(a);
        if (r == 2) {
            ds_play_quit(a);
            return;
        }
        if (r == 3) {
            m->machine_changed = false;
            ds_play_resume(a);
            ds_play_restart(a);
            return;
        }
        ds_play_resume(a);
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
        ds_menu_close(a);
        ds_play_resume(a);
        return;
    }
    if (aos_pad_pressed(&m->pad, AOS_PAD_L | AOS_PAD_R)) {
        m->tab = (m->tab + (aos_pad_pressed(&m->pad, AOS_PAD_R) ? 1 : DS_TAB_N - 1)) % DS_TAB_N;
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
        if (m->sel != before && m->sel >= DS_TAB_N) lv_obj_scroll_to_view_recursive(m->items[m->sel], LV_ANIM_ON);
    } else if (click) {
        lv_obj_send_event(m->items[m->sel], LV_EVENT_CLICKED, NULL);
    }
}
