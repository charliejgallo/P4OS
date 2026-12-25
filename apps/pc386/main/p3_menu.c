/*
 * P4OS - PC 386: the menu.
 *
 * A sheet beside the paused PC, never over its picture (below it upright,
 * to its right lying down), so what is chosen is seen at once on the PC's
 * last picture. Three tabs:
 *
 *   PC         continue, the reset button, switch it off and on, leave; the
 *              volume (at once); the processor, the memory and the AdLib
 *              (when the PC is switched on again); the 32-bit test
 *   Discos     a drive, and what goes in it: the floppy and the CD change at
 *              once, the hard disks when the PC is switched on again; what
 *              it boots from; an empty disk
 *   Controles  when the keyboard shows itself, the touchpad's speed, the
 *              gamepad as keys or as a mouse, and its keys; 4:3 or the whole
 *              box
 *
 * Every choice is saved at once (p3_cfg_save). Opened by the toolbar, the
 * back gesture, START on a gamepad, the keyboard's Menu key or the BOOT
 * button; B, START or the back gesture close it. The gamepad's d-pad and
 * A go through it (the nearest button that way, an outline, A presses);
 * L and R change the tab.
 */
#include "p3.h"
#include "../port/p3c.h"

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
    F_CONTINUE, F_RESET, F_POWER, F_QUIT, F_VOLUME, F_CPU, F_FPU, F_ADLIB, F_MEM, F_TEST,
    F_DRIVE, F_MEDIA, F_BOOT, F_MAKE, F_FILL, F_OSK, F_TOUCH, F_PAD, F_PICK, F_KEY,
};

#define ITEMS_MAX 160

struct p3_menu {
    p3_app_t   *a;
    lv_obj_t   *sheet, *out;
    lv_obj_t   *col;
    lv_obj_t   *tabs[P3_TAB_N];
    int         tab;
    lv_obj_t   *items[ITEMS_MAX];
    int         n;
    int         sel;
    bool        shown;
    aos_pad_t   pad;
    bool        open;
    bool        land;
    int         close_req;          /* 1: continue, 2: quit, 3: power cycle, 4: the test */
    int         rebuild;
    bool        to_top;
    int         drive;              /* the drive whose disks are listed     */
    int         pick;               /* the gamepad button whose key is chosen */
    p3_media_t *media;
    int         nmedia;
    bool        machine_changed;    /* settings that wait for a restart     */
    bool        making;             /* an empty disk is on its way          */
    char        made[P3_NAME_MAX];
};

/* ---------------------------------------------------------------------------
 * The gamepad's outline
 * ------------------------------------------------------------------------ */

static void mark(p3_menu_t *m, bool on)
{
    if (m->sel < 0 || m->sel >= m->n) return;
    lv_obj_t *o = m->items[m->sel];
    if (!o || !lv_obj_is_valid(o)) return;
    lv_obj_set_style_outline_width(o, on ? 5 : 0, 0);
    lv_obj_set_style_outline_pad(o, on ? 4 : 0, 0);
    lv_obj_set_style_outline_color(o, lv_color_white(), 0);
    lv_obj_set_style_outline_opa(o, LV_OPA_COVER, 0);
}

static void nav_set(p3_menu_t *m, int sel)
{
    if (m->shown) mark(m, false);
    m->sel = sel >= 0 && sel < m->n ? sel : 0;
    if (m->shown) mark(m, true);
}

static void nav_move(p3_menu_t *m, uint32_t dirs)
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

static void add_item(p3_menu_t *m, lv_obj_t *o)
{
    if (m->n < ITEMS_MAX) m->items[m->n++] = o;
}

static void choice_cb(lv_event_t *e);

static lv_obj_t *choice(p3_menu_t *m, lv_obj_t *parent, int field, int value)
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
    lv_obj_t *l = label(col, text, aos_font_small, P3_C_DIM);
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
    lv_obj_t *h = label(col, text, aos_font_caption, P3_C_DIM);
    lv_obj_set_width(h, LV_PCT(100));
    lv_label_set_long_mode(h, LV_LABEL_LONG_MODE_WRAP);
}

static void chip_style(lv_obj_t *b, bool on)
{
    lv_obj_set_style_radius(b, 16, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(on ? P3_C_ACCENT : P3_C_CARD2), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x44445A), LV_STATE_PRESSED);
}

/* a row of options side by side; labels already translated when 'raw' */
static void seg_x(p3_menu_t *m, lv_obj_t *col, const char *title, int field, const char *const *labels, int n,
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
        lv_obj_t *l = label(b, raw ? labels[i] : _(labels[i]), aos_font_caption, on ? P3_C_ACCENT_INK : P3_C_TEXT);
        lv_obj_center(l);
    }
}

static void seg(p3_menu_t *m, lv_obj_t *col, const char *title, int field, const char *const *labels, int n,
                const int *values, int current)
{
    seg_x(m, col, title, field, labels, n, values, current, false);
}

/* options that wrap, for longer lists */
static lv_obj_t *chip(p3_menu_t *m, lv_obj_t *r, int field, int value, const char *text, bool on, int w)
{
    lv_obj_t *b = choice(m, r, field, value);
    lv_obj_set_size(b, w, 64);
    chip_style(b, on);
    lv_obj_t *l = label(b, text, aos_font_caption, on ? P3_C_ACCENT_INK : P3_C_TEXT);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(l, w - 16);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(l);
    return b;
}

static lv_obj_t *action(p3_menu_t *m, lv_obj_t *parent, const char *sym, const char *text, int field, uint32_t bg)
{
    lv_obj_t *b = choice(m, parent, field, 0);
    lv_obj_set_height(b, 118);
    lv_obj_set_flex_grow(b, 1);
    lv_obj_set_style_radius(b, 22, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x44445A), LV_STATE_PRESSED);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(b, 4, 0);
    label(b, sym, &aos_sym_44, P3_C_TEXT);
    lv_obj_t *l = label(b, text, aos_font_caption, P3_C_TEXT);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    return b;
}

/* ---------------------------------------------------------------------------
 * The tabs
 * ------------------------------------------------------------------------ */

static const char *const YESNO[] = { N_("No"), N_("Sí") };

static void wrapped(lv_obj_t *l, int top)
{
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_pad_top(l, top, 0);
}

static void tab_pc(p3_app_t *a, p3_menu_t *m, lv_obj_t *col)
{
    p3_cfg_t *c = &a->cfg;
    p3_status_t st;
    p3_run_status(&st);
    char sub[120];
    snprintf(sub, sizeof sub, "80%d86%s  ·  %u MB  ·  VGA", c->gen, c->fpu ? " + x87" : "", (unsigned)c->mem_mb);
    label(col, sub, aos_font_title, P3_C_TEXT);
    if (st.mips > 0) {
        char line[120];
        snprintf(line, sizeof line, _("%.1f millones de instrucciones por segundo, %.0f%% del procesador"),
                 (double)st.mips, (double)st.load);
        wrapped(label(col, line, aos_font_small, P3_C_DIM), 0);
    }
    if (p3_run_state() == P3_RUN_RUNNING && st.ram_kb && st.ram_kb < c->mem_mb * 1024u && !m->machine_changed) {
        char line[160];
        snprintf(line, sizeof line, _("La placa no tenía más memoria seguida: la PC prendió con %.1f MB."),
                 (double)st.ram_kb / 1024.0);
        wrapped(label(col, line, aos_font_small, 0xF0C060), 0);
    }
    lv_obj_t *r = row(col, 14);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    action(m, r, AOS_SYM_PLAY, _("Seguir"), F_CONTINUE, P3_C_CARD2);
    action(m, r, AOS_SYM_RESTART, _("Reiniciar"), F_RESET, P3_C_CARD2);
    action(m, r, AOS_SYM_POWER, _("Apagar y prender"), F_POWER, m->machine_changed ? 0x1D6A60 : P3_C_CARD2);
    action(m, r, AOS_SYM_CLOSE, _("Salir"), F_QUIT, P3_C_RED);
    note(col, _("Antes de apagarla o de salir, cerrá Windows desde su menú, como en una PC."));

    static const char *const VOL[] = { N_("Mudo"), "1", "2", "3", "4" };
    seg(m, col, _("Volumen"), F_VOLUME, VOL, 5, NULL, c->volume);

    if (m->machine_changed)
        wrapped(label(col, _("Los cambios de abajo valen al apagar y prender la PC."), aos_font_small, 0xF0C060), 14);
    static const char *const CPU[] = { "386", "486" };
    static const int CPUV[] = { 3, 4 };
    seg_x(m, col, _("Procesador"), F_CPU, CPU, 2, CPUV, c->gen, true);
    static const char *const MEM[] = { "4 MB", "6 MB", "8 MB", "12 MB", "16 MB" };
    static const int MEMV[] = { 4, 6, 8, 12, 16 };
    seg_x(m, col, _("Memoria"), F_MEM, MEM, 5, MEMV, c->mem_mb, true);
    note(col, _("Es memoria de la placa y va en un solo bloque: si no hay tanta, la PC prende con la que hay. "
                "Windows 95 pide 4 MB y anda mejor con 8."));
    seg(m, col, _("Coprocesador matemático"), F_FPU, YESNO, 2, NULL, c->fpu);
    seg(m, col, "AdLib", F_ADLIB, YESNO, 2, NULL, c->adlib);
    note(col, _("La Sound Blaster 16 está siempre (220h, IRQ 5, DMA 1 y 5). El sintetizador de la AdLib le saca "
                "tiempo a la PC mientras suena."));

    lv_obj_t *t = row(col, 14);
    lv_obj_set_flex_flow(t, LV_FLEX_FLOW_ROW);
    action(m, t, AOS_SYM_CHECK, _("Probar la PC"), F_TEST, P3_C_CARD2);
    note(col, _("Apaga la PC y corre un programa propio de 32 bits que revisa el procesador y mide cuánto rinde. "
                "No usa los discos."));
}

static const struct { uint32_t kb; const char *name; } SIZES[] = {
    { 1440, "1,44 MB" }, { 50u * 1024, "50 MB" }, { 120u * 1024, "120 MB" }, { 250u * 1024, "250 MB" },
    { 500u * 1024, "500 MB" }, { 1000u * 1024, "1 GB" },
};

static void tab_disks(p3_app_t *a, p3_menu_t *m, lv_obj_t *col)
{
    p3_cfg_t *c = &a->cfg;
    static const char *const DRV[] = { N_("Disquete"), N_("Disco 1"), N_("Disco 2"), "CD" };
    seg(m, col, _("Unidad"), F_DRIVE, DRV, P3_D_N, NULL, m->drive);
    const char *cur = c->drive[m->drive];
    lv_obj_t *t = label(col, cur[0] ? cur : _("(vacía)"), aos_font_title, P3_C_TEXT);
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(t, LV_PCT(100));

    int kind = m->drive == P3_D_FLOPPY ? P3_M_FLOPPY : m->drive == P3_D_CD ? P3_M_CD : P3_M_HD;
    lv_obj_t *r = row(col, 10);
    int cw = m->land ? 262 : 310;
    chip(m, r, F_MEDIA, 0xFFFF, _("Ninguno"), !cur[0], cw);
    int shown = 0;
    for (int i = 0; i < m->nmedia; i++) {
        const p3_media_t *md = &m->media[i];
        if (md->kind != kind) continue;
        chip(m, r, F_MEDIA, i, md->name, !strcmp(md->name, cur), cw);
        shown++;
    }
    if (!shown)
        note(col, kind == P3_M_FLOPPY ? _("No hay disquetes en la carpeta pc386 de la tarjeta: imágenes .img de "
                                          "1,44 MB y las demás medidas.")
                : kind == P3_M_CD ? _("No hay CD en la carpeta pc386 de la tarjeta: imágenes .iso.")
                                  : _("No hay discos rígidos en la carpeta pc386 de la tarjeta: imágenes .img, de "
                                      "hasta 2 GB."));
    note(col, kind == P3_M_HD ? _("El disco rígido cambia al apagar y prender la PC.")
            : kind == P3_M_CD ? _("El CD cambia en el momento, si la PC prendió con uno puesto.")
                              : _("El disquete cambia en el momento."));

    static const char *const BOOT[] = { N_("Disco"), N_("Disquete"), "CD" };
    seg(m, col, _("Arrancar primero de"), F_BOOT, BOOT, 3, NULL, c->boot);

    section(col, _("Crear un disco vacío"));
    lv_obj_t *n = row(col, 10);
    int sw = m->land ? 170 : 200;
    for (size_t i = 0; i < sizeof SIZES / sizeof SIZES[0]; i++)
        chip(m, n, F_MAKE, (int)i, SIZES[i].name, false, sw);
    note(col, m->making ? _("Creando el disco...")
                        : _("Queda puesto en su unidad y con formato: listo para guardar archivos o "
                            "instalar un sistema."));

    section(col, _("Instalar Windows 95"));
    note(col, _("Con tu propio CD y su clave: creá un disco de 500 MB, poné la imagen del CD (.iso) en la unidad CD "
                "y elegí Apagar y prender. La guía, paso a paso:"));
    note(col, "github.com/charliejgallo/P4OS");
    note(col, _("apps/pc386/WINDOWS95.es.md"));
}

static void tab_controls(p3_app_t *a, p3_menu_t *m, lv_obj_t *col)
{
    p3_cfg_t *c = &a->cfg;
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
                "arrastrar. Un mouse USB o Bluetooth anda solo. La PC lo ve como PS/2."));

    static const char *const PAD[] = { N_("Teclas"), N_("Mouse") };
    seg(m, col, _("El joystick de la placa"), F_PAD, PAD, 2, NULL, c->pad);
    if (c->pad == P3_PAD_MOUSE)
        note(col, _("La cruz y la palanca mueven el mouse; A es el botón izquierdo y B el derecho. L y R, las "
                    "teclas de abajo."));
    else note(col, _("La cruz son las flechas; A, B, L y R, las teclas de abajo."));

    static const char *const PICK[] = { N_("Botón A"), N_("Botón B"), N_("Botón L"), N_("Botón R") };
    seg(m, col, _("Teclas en los botones"), F_PICK, PICK, 4, NULL, m->pick);
    uint16_t cur = c->padkey[m->pick];
    const uint16_t *keys;
    int nk = p3_pad_keys(&keys);
    lv_obj_t *r = row(col, 8);
    int kw = m->land ? 108 : 124;
    for (int i = 0; i < nk; i++) chip(m, r, F_KEY, keys[i], p3_sc_name(keys[i]), keys[i] == cur, kw);
    note(col, _("START abre este menú."));
    static const char *const FILL[] = { N_("4:3, como el monitor"), N_("Llenar") };
    seg(m, col, _("Forma de la imagen"), F_FILL, FILL, 2, NULL, c->fill);
}

static void tab_cb(lv_event_t *e);

static void build_tab(p3_app_t *a, int keep_sel)
{
    p3_menu_t *m = a->M;
    lv_obj_clean(m->col);
    m->n = 0;
    for (int i = 0; i < P3_TAB_N; i++) {
        bool on = i == m->tab;
        lv_obj_set_style_bg_color(m->tabs[i], lv_color_hex(on ? P3_C_ACCENT : P3_C_CARD), 0);
        lv_obj_t *l = lv_obj_get_child(m->tabs[i], 0);
        if (l) lv_obj_set_style_text_color(l, lv_color_hex(on ? P3_C_ACCENT_INK : P3_C_TEXT), 0);
        add_item(m, m->tabs[i]);
    }
    switch (m->tab) {
    case P3_TAB_PC: tab_pc(a, m, m->col); break;
    case P3_TAB_DISKS: tab_disks(a, m, m->col); break;
    default: tab_controls(a, m, m->col); break;
    }
    lv_obj_t *pad_bottom = plain(m->col);
    lv_obj_set_size(pad_bottom, 10, 30);
    if (m->shown) mark(m, false);
    m->sel = keep_sel >= 0 && keep_sel < m->n ? keep_sel : (m->n > P3_TAB_N ? P3_TAB_N : 0);
    if (m->shown) mark(m, true);
}

/* ---------------------------------------------------------------------------
 * Choosing
 * ------------------------------------------------------------------------ */

static int index_of(p3_menu_t *m, lv_obj_t *o)
{
    for (int i = 0; i < m->n; i++)
        if (m->items[i] == o) return i;
    return -1;
}

static void choice_cb(lv_event_t *e)
{
    p3_app_t *a = lv_event_get_user_data(e);
    p3_menu_t *m = a->M;
    if (!m || !m->open) return;
    lv_obj_t *o = lv_event_get_current_target(e);
    intptr_t ud = (intptr_t)lv_obj_get_user_data(o);
    int field = (int)(ud >> 16), v = (int)(ud & 0xFFFF);
    p3_cfg_t *c = &a->cfg;
    int sel = index_of(m, o);
    bool rebuild = true, apply = true, save = true;
    switch (field) {
    case F_CONTINUE: m->close_req = 1; rebuild = apply = save = false; break;
    case F_RESET: p3_run_reset(); m->close_req = 1; rebuild = apply = save = false; break;
    case F_TEST: m->close_req = 4; rebuild = apply = save = false; break;
    case F_POWER: m->close_req = 3; rebuild = apply = save = false; break;
    case F_QUIT: m->close_req = 2; rebuild = apply = save = false; break;
    case F_VOLUME: c->volume = (uint8_t)v; break;
    case F_CPU: c->gen = (uint8_t)v; m->machine_changed = true; break;
    case F_FPU: c->fpu = (uint8_t)v; m->machine_changed = true; break;
    case F_ADLIB: c->adlib = (uint8_t)v; m->machine_changed = true; break;
    case F_MEM: c->mem_mb = (uint8_t)v; m->machine_changed = true; break;
    case F_DRIVE: m->drive = v; apply = save = false; m->to_top = false; break;
    case F_MEDIA: {
        const char *name = v == 0xFFFF || v >= m->nmedia ? "" : m->media[v].name;
        snprintf(c->drive[m->drive], sizeof c->drive[0], "%s", name);
        if (m->drive == P3_D_FLOPPY || m->drive == P3_D_CD) p3_run_insert(m->drive, name);
        else m->machine_changed = true;
        break;
    }
    case F_BOOT: c->boot = (uint8_t)v; m->machine_changed = true; break;
    case F_MAKE:
        apply = save = false;
        if (m->making) break;
        p3_media_new_name(SIZES[v].kb, m->made, sizeof m->made);
        m->making = true;
        p3_run_make(m->made, SIZES[v].kb);
        break;
    case F_FILL: c->fill = (uint8_t)v; break;
    case F_OSK: c->osk = (uint8_t)v; break;
    case F_TOUCH: c->touch_speed = (uint8_t)v; break;
    case F_PAD: c->pad = (uint8_t)v; m->machine_changed = true; break;
    case F_PICK: m->pick = v; apply = save = false; break;
    case F_KEY: c->padkey[m->pick] = (uint16_t)v; break;
    default: rebuild = apply = save = false; break;
    }
    if (save) p3_cfg_save(c);
    if (apply) p3_play_apply(a);
    if (rebuild) m->rebuild = 1 + (sel < 0 ? 0 : sel);
}

static void tab_cb(lv_event_t *e)
{
    p3_app_t *a = lv_event_get_user_data(e);
    p3_menu_t *m = a->M;
    lv_obj_t *o = lv_event_get_current_target(e);
    for (int i = 0; i < P3_TAB_N; i++) {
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

static void out_cb(lv_event_t *e)
{
    p3_menu_t *m = lv_event_get_user_data(e);
    if (!m->close_req) m->close_req = 1;
}

static void sheet_build(p3_app_t *a)
{
    p3_menu_t *m = a->M;
    int x, y, w, h;
    p3_play_sheet_area(a, &x, &y, &w, &h);
    m->land = lv_obj_get_width(a->root) > lv_obj_get_height(a->root);
    if (m->sheet) lv_obj_delete(m->sheet);
    if (!m->out) {                      /* a tap on the picture closes the menu */
        m->out = plain(a->root);
        lv_obj_set_size(m->out, LV_PCT(100), LV_PCT(100));
        lv_obj_add_flag(m->out, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(m->out, out_cb, LV_EVENT_CLICKED, m);
    }
    m->sheet = plain(a->root);
    lv_obj_set_pos(m->sheet, x, y);
    lv_obj_set_size(m->sheet, w, h);
    lv_obj_set_style_bg_color(m->sheet, lv_color_hex(P3_C_BG), 0);
    lv_obj_set_style_bg_opa(m->sheet, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(m->sheet, m->land ? 0 : 28, 0);
    lv_obj_add_flag(m->sheet, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *bar = plain(m->sheet);
    lv_obj_set_pos(bar, 24, 20);
    lv_obj_set_size(bar, w - 48, 72);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(bar, 10, 0);
    lv_obj_add_flag(bar, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    static const char *const NAMES[P3_TAB_N] = { "PC", N_("Discos"), N_("Controles") };
    for (int i = 0; i < P3_TAB_N; i++) {
        lv_obj_t *t = plain(bar);
        lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_height(t, 64);
        lv_obj_set_flex_grow(t, 1);
        lv_obj_set_style_radius(t, 32, 0);
        lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
        lv_obj_t *l = label(t, i ? _(NAMES[i]) : NAMES[i], aos_font_caption, P3_C_TEXT);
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

void p3_menu_open(p3_app_t *a, int tab)
{
    p3_menu_t *m = a->M;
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
    m->sheet = m->out = NULL;
    m->shown = false;
    m->n = 0;
    m->sel = 0;
    if (tab >= 0 && tab < P3_TAB_N) m->tab = tab;
    if (!m->media) m->media = p3_psram(P3_MEDIA_MAX * sizeof(p3_media_t));
    m->nmedia = m->media ? p3_media_scan(m->media, P3_MEDIA_MAX) : 0;
    sheet_build(a);
    aos_pad_reset(&m->pad, lv_tick_get());
}

void p3_menu_close(p3_app_t *a)
{
    p3_menu_t *m = a->M;
    if (!m || !m->open) return;
    m->open = false;
    m->n = 0;
    if (m->sheet) lv_obj_delete(m->sheet);
    if (m->out) lv_obj_delete(m->out);
    m->sheet = m->out = NULL;
    m->col = NULL;
}

void p3_menu_free(p3_app_t *a)
{
    p3_menu_t *m = a->M;
    if (!m) return;
    p3_menu_close(a);
    free(m->media);                     /* 300 names: kept between openings of the menu */
    m->media = NULL;
    m->nmedia = 0;
    lv_free(m);
    a->M = NULL;
}

bool p3_menu_is_open(p3_app_t *a)
{
    p3_menu_t *m = a->M;
    return m && m->open;
}

void p3_menu_resize(p3_app_t *a)
{
    p3_menu_t *m = a->M;
    if (!m || !m->open) return;
    int x, y, w, h;
    p3_play_sheet_area(a, &x, &y, &w, &h);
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

void p3_menu_step(p3_app_t *a)
{
    p3_menu_t *m = a->M;
    if (!m || !m->open) return;
    if (m->close_req) {
        int r = m->close_req;
        m->close_req = 0;
        p3_menu_close(a);
        if (r == 2) {
            p3_play_quit(a);
            return;
        }
        if (r == 3) {
            m->machine_changed = false;
            p3_play_resume(a);
            p3_play_restart(a, false);
            return;
        }
        if (r == 4) {
            p3_play_resume(a);
            p3_play_restart(a, true);
            return;
        }
        p3_play_resume(a);
        return;
    }
    if (m->making) {
        const char *err;
        int r = p3_run_made(&err);
        if (r >= 2) {
            m->making = false;
            if (r == 2) {
                /* in its drive: the floppy's, or the first hard disk that is empty */
                p3_cfg_t *c = &a->cfg;
                int d = !strncmp(m->made, "disquete", 8) ? P3_D_FLOPPY : c->drive[P3_D_HD1][0] ? P3_D_HD2 : P3_D_HD1;
                m->drive = d;
                m->to_top = true;               /* where it says it is in, and the CD's drive */
                snprintf(c->drive[d], sizeof c->drive[0], "%s", m->made);
                if (d == P3_D_FLOPPY) p3_run_insert(d, m->made);
                else m->machine_changed = true;
                p3_cfg_save(c);
                m->nmedia = m->media ? p3_media_scan(m->media, P3_MEDIA_MAX) : 0;
            } else {
                char t[160];
                snprintf(t, sizeof t, "%s %s", _("No se pudo crear el disco:"), err);
                aos_ui_toast(t, 4000);
            }
            m->rebuild = 1 + (m->sel < 0 ? 0 : m->sel);
        }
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
        p3_menu_close(a);
        p3_play_resume(a);
        return;
    }
    if (aos_pad_pressed(&m->pad, AOS_PAD_L | AOS_PAD_R)) {
        m->tab = (m->tab + (aos_pad_pressed(&m->pad, AOS_PAD_R) ? 1 : P3_TAB_N - 1)) % P3_TAB_N;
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
        if (m->sel != before && m->sel >= P3_TAB_N) lv_obj_scroll_to_view_recursive(m->items[m->sel], LV_ANIM_ON);
    } else if (click) {
        lv_obj_send_event(m->items[m->sel], LV_EVENT_CLICKED, NULL);
    }
}
