/*
 * P4OS - Ajustes.
 *
 * iOS-style: grouped lists with a coloured glyph per row, and pages that
 * push over each other (back, or the left-edge swipe, pops one). Written new
 * for P4OS; the watch's Settings (_pending/aos_app_settings.c) was 3.7k lines
 * of PMU switches, touch calibration and watchfaces that have no place here.
 *
 *   Wi-Fi        switch, the network in use, a scan, joining with a password
 *   Bluetooth    switch
 *   Pantalla     orientation, brightness
 *   Sonido       volume, a test tone
 *   Fondo        the wallpaper gradients
 *   Inicio       edit the home screen
 *   Expansión    the 40-pin header with who holds each pin, and the ports of
 *                modules.txt
 *   Idioma       the language packs
 *   Hora         time zone and the device's network name
 *   Almacenamiento  what fills the card, by kind, the card itself, eject
 *   Actualización   the image running and the one in the other slot, and
 *                   going back to it
 *   Diagnóstico  temperature, CPU and memory now; why this boot happened,
 *                safe mode, the hang watchdog, the last crash's dump
 *   Acerca de    board, firmware, memory, the portal's address (and a QR
 *                for the phone), what the HAL can do
 *   Desarrollador  touches and fps over everything, the log's level, the
 *                drawing preferences of /api/tune and their factory values,
 *                restarting into safe mode without the BOOT button
 */
#include "aos_apps.h"
#include "aos_i18n.h"
#include "aos_theme.h"
#include "aos_hal.h"
#include "aos_ui.h"
#include "aos_text_safe.h"
#include "aos_io.h"
#include "aos_sys_glyphs.h"
#include "aos_icon_pack.h"
#include "aos_lock.h"
#include "aos_internal.h"
#include "aos_a11y.h"
#include "aos_access.h"
#include "aos_eth.h"
#include "aos_flasher.h"
#include "aos_store.h"
#include "aos_backup.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>

#if defined(AOS_SIM)
static void *big_calloc(size_t n) { return calloc(1, n); }
#else
#include "esp_heap_caps.h"
static void *big_calloc(size_t n)
{
    void *p = heap_caps_calloc(1, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : calloc(1, n);
}
#endif

enum { PG_ROOT = 0, PG_WIFI, PG_DISPLAY, PG_SOUND, PG_WALL, PG_EXP, PG_LANG, PG_TIME, PG_ABOUT, PG_USB,
       PG_STORAGE, PG_UPDATE, PG_DIAG, PG_LOCK, PG_BT, PG_DEV, PG_PORTAL, PG_NETS, PG_ETH, PG_BACKUP, PG_A11Y, PG_BTIN, PG_COUNT };

static const char *const PG_TITLE[PG_COUNT] = { N_("Ajustes"), N_("Wi-Fi"), N_("Pantalla"), N_("Sonido"), N_("Fondo"),
                                                N_("Expansión"), N_("Idioma"), N_("Fecha y hora"), N_("Acerca de"),
                                                "USB", N_("Almacenamiento"), N_("Actualización"), N_("Diagnóstico"),
                                                N_("Pantalla de bloqueo"), "Bluetooth", N_("Desarrollador"),
                                                N_("Portal web"), N_("Redes"), "Ethernet", N_("Respaldo"),
                                                N_("Accesibilidad"), N_("Teclados y mouse") };

static struct {
    lv_obj_t *root, *page, *kb, *ta, *overlay;
    int32_t W, H;
    bool land;
    int stack[8], depth;
    /* wifi scan, filled by a thread, read by a timer */
    aos_wifi_ap_t aps[20];
    volatile int naps;              /* -3 not yet, -2 scanning, -1 failed, >=0 found */
    char join_ssid[33];
    lv_timer_t *timer;
    lv_obj_t *wifi_list, *wifi_state, *side;
    /* USB page, refreshed by the timer: the port can change by itself (an
     * eject ends disk mode) */
    lv_obj_t *usb_state, *usb_dot, *usb_tick[AOS_HAL_USB_PROBE + 1], *usb_root, *host_state, *host_dot, *host_sw;
    int usb_shown;
    int32_t PW;                     /* width of the column being filled */
    int selected;                   /* landscape: the page on the right */
    /* Storage: the count it shows; Diagnostics: the live values */
    int st_shown;
    int ap_shown;                   /* Wi-Fi: the access point's state the page shows */
    int bt_shown;                   /* Bluetooth: the state the page shows */
    int bi_shown;                   /* its keyboards and mice: the same */
    int pt_shown;                   /* Portal web: the network the page shows */
    int nets_shown;                 /* Redes and Ethernet: the state the page shows */
    lv_obj_t *dg_temp, *dg_cpu, *dg_int, *dg_psram, *dg_up;
    lv_obj_t *c6_state;             /* Update: the C6's firmware going in */
    lv_obj_t *fw_state;             /* Update: the firmware from GitHub, how far it is */
    uint32_t fw_shown;              /* and the state its rows were drawn with */
    lv_obj_t *bk_state;             /* Backup: what the job in hand, or the last one, says */
    uint32_t bk_shown;
    /* the page's own column, kept scrolled where it was when it is rebuilt */
    lv_obj_t *body;
    int body_pg;
    /* a row that asks for a second tap before it acts */
    lv_obj_t *armed;
    uint32_t armed_ms;
} U;

static void show(int page);
static void open_cb(lv_event_t *e);
static lv_obj_t *qr_strip(lv_obj_t *p);
static void qr_box(lv_obj_t *strip, const char *text, const char *caption);
static lv_obj_t *action_row(lv_obj_t *g, const char *label, lv_color_t color, lv_event_cb_t cb);
static void dev_restart_cb(lv_event_t *e);
static bool second_tap(lv_event_t *e, const char *question);
static const char *portal_root_text(void);
static aos_lang_t s_langs[AOS_LANG_MAX];

/* -------------------------------------------------------------------------- */
/* Rows                                                                        */
/* -------------------------------------------------------------------------- */

static lv_obj_t *group(lv_obj_t *parent, const char *title)
{
    if (title) {
        lv_obj_t *t = aos_label(parent, title, aos_font_caption, AOS_C_DIM);
        lv_obj_set_style_pad_left(t, 24, 0);
        lv_obj_set_style_pad_top(t, 10, 0);
    }
    lv_obj_t *g = lv_obj_create(parent);
    lv_obj_remove_style_all(g);
    lv_obj_set_size(g, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(g, AOS_C_CARD, 0);
    lv_obj_set_style_bg_opa(g, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g, AOS_UI_RADIUS, 0);
    lv_obj_set_flex_flow(g, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_clip_corner(g, false, 0);
    lv_obj_remove_flag(g, LV_OBJ_FLAG_SCROLLABLE);
    return g;
}

/* The value takes what the label leaves: in landscape the list is a 450 px
 * column, and "Keyboard and mouse" ran over "USB". LVGL sizes the row
 * before its children, so this runs when either changes size, and works from
 * widths and the alignment offsets rather than coordinates, which a child
 * gets only after its size. A value updated later (the USB mode) is cut the
 * same way. */
static void row_fit(lv_obj_t *r, lv_obj_t *l)
{
    lv_obj_t *v = lv_obj_get_user_data(r);
    if (!v) return;
    int32_t left = lv_obj_get_x_aligned(l) + lv_obj_get_width(l) + 16;
    int32_t w = lv_obj_get_content_width(r) + lv_obj_get_x_aligned(v) - left;
    lv_obj_set_width(v, w > 0 ? w : 0);
}
static void row_fit_cb(lv_event_t *e) { row_fit(lv_event_get_target(e), lv_event_get_user_data(e)); }
static void label_fit_cb(lv_event_t *e) { row_fit(lv_event_get_user_data(e), lv_event_get_target(e)); }

/* A row: optional glyph in a coloured square, the label, a value on the
 * right and a chevron when it opens something. */
static lv_obj_t *row(lv_obj_t *g, const char *glyph, uint32_t color, const char *label,
                     const char *value, bool chevron, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *r = lv_obj_create(g);
    lv_obj_remove_style_all(r);
    lv_obj_set_size(r, lv_pct(100), AOS_UI_ROW_H);
    lv_obj_set_style_pad_hor(r, 22, 0);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    if (lv_obj_get_child_count(g) > 1) {
        lv_obj_set_style_border_side(r, LV_BORDER_SIDE_TOP, 0);
        lv_obj_set_style_border_width(r, 1, 0);
        lv_obj_set_style_border_color(r, AOS_C_CARD2, 0);
    }
    bool sel = cb == open_cb && (int)(intptr_t)ud == U.selected;
    if (sel) {
        lv_obj_set_style_bg_color(r, AOS_C_ACCENT, 0);
        lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(r, AOS_UI_RADIUS, 0);
        lv_obj_set_style_border_width(r, 0, 0);
    }
    if (cb) {
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(r, AOS_C_CARD2, LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(r, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_add_event_cb(r, cb, LV_EVENT_CLICKED, ud);
    }
    int32_t x = 0;
    if (glyph) {
        lv_obj_t *sq = lv_obj_create(r);
        lv_obj_remove_style_all(sq);
        lv_obj_set_size(sq, 56, 56);
        lv_obj_set_style_radius(sq, 14, 0);
        lv_obj_set_style_bg_color(sq, lv_color_hex(color), 0);
        lv_obj_set_style_bg_opa(sq, LV_OPA_COVER, 0);
        lv_obj_align(sq, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_t *gl = lv_label_create(sq);
        lv_obj_set_style_text_font(gl, &aos_sym_28, 0);
        lv_obj_set_style_text_color(gl, lv_color_white(), 0);
        lv_label_set_text(gl, glyph);
        lv_obj_center(gl);
        aos_make_decorative(sq);
        x = 76;
    }
    lv_obj_t *l = aos_label(r, label, aos_font_body, sel ? lv_color_white() : AOS_C_TEXT);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, x, 0);
    if (chevron) {
        lv_obj_t *c = lv_label_create(r);
        lv_obj_set_style_text_font(c, &aos_sym_28, 0);
        lv_obj_set_style_text_color(c, sel ? lv_color_white() : AOS_C_DIM, 0);
        lv_label_set_text(c, AOS_SYM_CHEVRON_RIGHT);
        lv_obj_align(c, LV_ALIGN_RIGHT_MID, 0, 0);
    }
    if (value) {
        /* the tick of the chosen option is a glyph: Inter has no U+2713 */
        bool tick = !strcmp(value, AOS_SYM_CHECK);
        lv_obj_t *v = aos_label(r, value, tick ? &aos_sym_28 : aos_font_body, tick ? AOS_C_ACCENT : sel ? lv_color_white() : AOS_C_DIM);
        lv_obj_align(v, LV_ALIGN_RIGHT_MID, chevron ? -40 : 0, 0);
        lv_obj_set_user_data(r, v);
        if (!tick) {
            lv_label_set_long_mode(v, LV_LABEL_LONG_MODE_DOTS);
            lv_obj_set_height(v, lv_font_get_line_height(aos_font_body));    /* one line: dots, not a wrap */
            lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, 0);
            lv_obj_add_event_cb(r, row_fit_cb, LV_EVENT_SIZE_CHANGED, l);
            lv_obj_add_event_cb(l, label_fit_cb, LV_EVENT_SIZE_CHANGED, r);
        }
    }
    return r;
}

static lv_obj_t *row_switch(lv_obj_t *g, const char *glyph, uint32_t color, const char *label, bool on, lv_event_cb_t cb)
{
    lv_obj_t *r = row(g, glyph, color, label, NULL, false, NULL, NULL);
    lv_obj_t *sw = lv_switch_create(r);
    lv_obj_set_size(sw, 100, 56);
    lv_obj_set_style_bg_color(sw, AOS_C_GREEN, LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_state(sw, LV_STATE_CHECKED, on);
    lv_obj_align(sw, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_event_cb(sw, cb, LV_EVENT_VALUE_CHANGED, NULL);
    return r;
}

static lv_obj_t *row_slider(lv_obj_t *g, const char *glyph, int value, lv_event_cb_t cb)
{
    lv_obj_t *r = row(g, NULL, 0, "", NULL, false, NULL, NULL);
    lv_obj_t *gl = lv_label_create(r);
    lv_obj_set_style_text_font(gl, &aos_sym_44, 0);
    lv_obj_set_style_text_color(gl, AOS_C_DIM, 0);
    lv_label_set_text(gl, glyph);
    lv_obj_align(gl, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t *s = lv_slider_create(r);
    lv_obj_set_size(s, lv_pct(78), 16);
    lv_slider_set_range(s, 1, 100);
    lv_slider_set_value(s, value, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(s, AOS_C_ACCENT, LV_PART_INDICATOR);
    lv_obj_set_style_pad_all(s, 12, LV_PART_KNOB);
    lv_obj_align(s, LV_ALIGN_RIGHT_MID, -10, 0);
    lv_obj_add_event_cb(s, cb, LV_EVENT_VALUE_CHANGED, NULL);
    return r;
}

static void note(lv_obj_t *p, const char *text)
{
    lv_obj_t *l = aos_label(p, text, aos_font_caption, AOS_C_DIM);
    lv_obj_set_width(l, lv_pct(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_pad_hor(l, 24, 0);
}

/* -------------------------------------------------------------------------- */
/* Pages                                                                       */
/* -------------------------------------------------------------------------- */

static void open_cb(lv_event_t *e) { show((int)(intptr_t)lv_event_get_user_data(e)); }
/* ---- Bluetooth: the phone, and the board as a computer's keyboard ---- */

static int bt_key(void)
{
    int k = (int)aos_hal_bt_state() | aos_hal_bt_enabled() << 2 | aos_hal_bt_bonded() << 3 |
            aos_hal_bt_keyboard_enabled() << 4 | (aos_hal_bt_keyboard_host()[0] != 0) << 5;
    int pct = -1;
    if (aos_hal_bt_phone_battery(&pct)) k |= (pct + 1) << 8;
    for (const char *p = aos_hal_bt_peer(); *p; p++) k = k * 31 + *p;
    for (const char *p = aos_hal_bt_keyboard_host(); *p; p++) k = k * 31 + *p;
    return k;
}

/* the page follows by itself: the timer rebuilds it when bt_key() changes */
static void bt_page_cb(lv_event_t *e) { aos_hal_bt_enable(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED)); }
static void bt_kbd_cb(lv_event_t *e) { aos_hal_bt_keyboard_enable(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED)); }
static void bt_music_cb(lv_event_t *e) { aos_hal_media_enable(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED)); }

static void bt_forget_cb(lv_event_t *e)
{
    if (!second_tap(e, _("Tocá otra vez para olvidarlo"))) return;
    aos_hal_bt_forget();
}

/* The phone's and the computer's names are theirs, in any characters
 * ("Charlie's MacBook" with a typographic apostrophe, an emoji): drawn
 * through aos_text_safe like any text from outside. */
static const char *bt_safe(char *buf, size_t n, const char *name)
{
    aos_text_safe(buf, n, name);
    return buf;
}

static const char *bt_root_text(void)
{
    static char name[64];
    if (!aos_hal_bt_enabled()) return _("No");
    if (aos_hal_bt_state() == AOS_BT_CONNECTED && aos_hal_bt_peer()[0]) return bt_safe(name, sizeof name, aos_hal_bt_peer());
    return _("Sí");
}

static void build_bt(lv_obj_t *p)
{
    char v[64];
    U.bt_shown = bt_key();
    lv_obj_t *g = group(p, NULL);
    row_switch(g, AOS_SYM_BLUETOOTH, 0x0A84FF, "Bluetooth", aos_hal_bt_enabled(), bt_page_cb);
    if (!aos_hal_bt_enabled()) {
        note(p, _("Con el Bluetooth prendido, la placa recibe las notificaciones y la música del iPhone, y puede ser el teclado de una computadora."));
        return;
    }

    g = group(p, _("TELÉFONO"));
    aos_bt_state_t st = aos_hal_bt_state();
    char peer_s[64];
    const char *peer = bt_safe(peer_s, sizeof peer_s, aos_hal_bt_peer());
    row(g, NULL, 0, _("Estado"),
        st == AOS_BT_CONNECTED ? (peer[0] ? peer : _("conectado")) : st == AOS_BT_PAIRING ? _("emparejando")
        : aos_hal_bt_bonded() ? _("esperando que vuelva") : _("visible, sin emparejar"), false, NULL, NULL);
    int pct;
    if (st == AOS_BT_CONNECTED && aos_hal_bt_phone_battery(&pct)) {
        snprintf(v, sizeof v, "%d %%", pct);
        row(g, NULL, 0, _("Batería del teléfono"), v, false, NULL, NULL);
    }
    row_switch(g, AOS_SYM_MUSIC, 0xFF2D55, _("Música del iPhone"), aos_hal_media_enabled(), bt_music_cb);
    if (aos_hal_bt_bonded()) action_row(g, _("Olvidar el teléfono"), AOS_C_RED, bt_forget_cb);
    if (!aos_hal_bt_bonded())
        note(p, _("En el iPhone: Ajustes, Bluetooth, tocá el nombre de la placa y confirmá el número en los dos."));
    note(p, _("Con la música del iPhone, el centro de control y la pantalla de bloqueo muestran lo que suena en el teléfono y lo manejan, cuando la placa no está reproduciendo nada. Usa un poco más la radio."));

    g = group(p, _("PARA USAR EN LA PLACA"));
    aos_bt_input_t in[AOS_BT_INPUT_MAX];
    int nin = aos_hal_bt_input_list(in, AOS_BT_INPUT_MAX), here = 0;
    for (int i = 0; i < nin; i++) here += in[i].state == AOS_BT_INPUT_READY;
    char in_s[64] = "";
    if (nin == 1) bt_safe(in_s, sizeof in_s, in[0].name);
    else if (nin) snprintf(in_s, sizeof in_s, _("%d de %d"), here, nin);
    row(g, AOS_SYM_KEYBOARD, 0x30B0C7, _("Teclados y mouse"), in_s, true, open_cb, (void *)PG_BTIN);

    g = group(p, _("TECLADO BLUETOOTH"));
    row_switch(g, AOS_SYM_KEYBOARD, 0x5E5CE6, _("Teclado Bluetooth"), aos_hal_bt_keyboard_enabled(), bt_kbd_cb);
    if (aos_hal_bt_keyboard_enabled()) {
        char host_s[64];
        const char *host = bt_safe(host_s, sizeof host_s, aos_hal_bt_keyboard_host());
        row(g, NULL, 0, _("Computadora"), host[0] ? host : _("ninguna"), false, NULL, NULL);
    }
    note(p, _("La placa como teclado, mouse y teclas de medios de una computadora: se empareja desde los ajustes de Bluetooth de la Mac o la PC, y el Macro pad y las apps mandan las teclas por ahí cuando no hay un cable USB. El teléfono sigue conectado."));
}

/* ---- Bluetooth keyboards and mice for the board ---- */

static aos_bt_input_found_t s_bi_found[12];
static aos_bt_input_t s_bi[AOS_BT_INPUT_MAX];
static bool s_bi_looking;           /* this page asked for the scan */

static int bi_key(void)
{
    aos_bt_input_found_t f[12];
    aos_bt_input_t in[AOS_BT_INPUT_MAX];
    int nf = aos_hal_bt_input_found(f, 12), n = aos_hal_bt_input_list(in, AOS_BT_INPUT_MAX);
    int k = nf * 7 + n + aos_hal_bt_input_scanning() * 101 + aos_hal_bt_enabled() * 211;
    for (int i = 0; i < nf; i++) for (const char *p = f[i].name; *p; p++) k = k * 31 + *p;
    for (int i = 0; i < n; i++) k = k * 31 + (int)in[i].state * 131 + in[i].battery + (int)in[i].pin;
    return k;
}

/* left without choosing: the radio is not kept listening */
static void bi_leave(void)
{
    if (!s_bi_looking) return;
    s_bi_looking = false;
    aos_hal_bt_input_scan(false);
}

static void bi_scan_cb(lv_event_t *e) { (void)e; s_bi_looking = aos_hal_bt_input_scan(true); }
static void bi_on_cb(lv_event_t *e) { (void)e; aos_hal_bt_enable(true); }
static void bi_add_cb(lv_event_t *e)
{
    const aos_bt_input_found_t *f = &s_bi_found[(intptr_t)lv_event_get_user_data(e)];
    s_bi_looking = false;
    aos_hal_bt_input_add(f);        /* it ends the scan too */
}
static void bi_dev_cb(lv_event_t *e)
{
    const aos_bt_input_t *d = &s_bi[(intptr_t)lv_event_get_user_data(e)];
    if (!second_tap(e, _("Tocá otra vez para olvidarlo"))) return;
    aos_hal_bt_input_forget(d->addr, d->addr_type);
}

static const char *bi_kind(uint16_t looks)
{
    return looks == 0x03C1 ? _("teclado") : looks == 0x03C2 ? _("mouse") : looks == 0x03C3 || looks == 0x03C4 ? _("joystick") : "";
}

static void build_btin(lv_obj_t *p)
{
    char v[64], name[64];
    U.bi_shown = bi_key();
    if (!aos_hal_bt_enabled()) {
        action_row(group(p, NULL), _("Prender el Bluetooth"), AOS_C_ACCENT, bi_on_cb);
        note(p, _("Los teclados y mouse Bluetooth necesitan el Bluetooth de la placa prendido."));
        return;
    }
    int n = aos_hal_bt_input_list(s_bi, AOS_BT_INPUT_MAX);
    bool failed = false, lost = false;
    if (n) {
        lv_obj_t *g = group(p, _("AGREGADOS"));
        for (int i = 0; i < n; i++) {
            const aos_bt_input_t *d = &s_bi[i];
            if (d->state == AOS_BT_INPUT_READY && d->battery >= 0) snprintf(v, sizeof v, "%d %%", d->battery);
            else snprintf(v, sizeof v, "%s", d->state == AOS_BT_INPUT_READY ? _("conectado")
                          : d->state == AOS_BT_INPUT_AWAY ? _("dormido") : d->state == AOS_BT_INPUT_FAILED ? _("no se pudo")
                          : d->state == AOS_BT_INPUT_PIN ? _("esperando el código") : _("conectando"));
            failed |= d->state == AOS_BT_INPUT_FAILED && !d->lost;
            lost |= d->lost;
            row(g, NULL, 0, bt_safe(name, sizeof name, d->name), v, false, bi_dev_cb, (void *)(intptr_t)i);
        }
        for (int i = 0; i < n; i++)
            if (s_bi[i].state == AOS_BT_INPUT_PIN) {
                lv_obj_t *c = group(p, NULL);
                lv_obj_set_style_pad_all(c, 24, 0);
                lv_obj_set_flex_align(c, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
                aos_label(c, _("Escribí en el teclado"), aos_font_body, AOS_C_DIM);
                snprintf(v, sizeof v, "%06u", (unsigned)s_bi[i].pin);
                aos_label(c, v, aos_font_large, AOS_C_TEXT);
                aos_label(c, _("y después Enter"), aos_font_body, AOS_C_DIM);
            }
        if (failed) note(p, _("No se pudo conectar: ponelo otra vez en modo de emparejar y buscalo de nuevo."));
        if (lost) note(p, _("Ya no tiene la clave de esta placa, porque se emparejó con otro equipo. Hay que agregarlo de nuevo."));
        if (!failed && !lost) note(p, _("Uno dormido vuelve solo al moverlo o tocar una tecla. Tocá su nombre para olvidarlo."));
    }
    if (!aos_hal_bt_input_scanning()) {
        action_row(group(p, NULL), n ? _("Buscar otro") : _("Buscar"), AOS_C_ACCENT, bi_scan_cb);
        note(p, _("Ponelo en modo de emparejar: casi siempre es un botón que se deja apretado hasta que la luz parpadea rápido. Sirven los que son Bluetooth LE (4.0 o más nuevo); los más viejos no aparecen."));
        return;
    }
    int nf = aos_hal_bt_input_found(s_bi_found, 12);
    lv_obj_t *g = group(p, _("BUSCANDO"));
    for (int i = 0; i < nf; i++) {
        const char *k = bi_kind(s_bi_found[i].appearance);
        row(g, NULL, 0, s_bi_found[i].name[0] ? bt_safe(name, sizeof name, s_bi_found[i].name) : _("Sin nombre"), k, true, bi_add_cb,
            (void *)(intptr_t)i);
    }
    if (!nf) row(g, NULL, 0, _("Todavía ninguno"), NULL, false, NULL, NULL);
    note(p, _("Tocá el tuyo para agregarlo."));
}

static void wifi_sw_cb(lv_event_t *e) { aos_hal_net_enable(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED)); }
static void edit_home_cb(lv_event_t *e) { aos_ui_edit_home(); }

/* ---- USB ---- */

/* The rows are aos_hal_usb_mode_t's: CONSOLE, KEYS, DISK and PROBE (the
 * Programador's debug probe, started from here too); HOST is the pendrive
 * host holding the OTG controller, and has no row of its own. */
static const char *usb_name(int mode)
{
    switch (mode) {
    case AOS_HAL_USB_KEYS: return _("Teclado y mouse");   /* and gamepad, MIDI, network: the name stays short */
    case AOS_HAL_USB_DISK: return _("Disco");
    case AOS_HAL_USB_HOST: return "Host";
    case AOS_HAL_USB_PROBE: return _("Sonda");
    default:               return _("Apagado");
    }
}

/* Settings' first page: the OTG's role, and the pendrive host beside it */
static const char *usb_root_text(void)
{
    static char t[64];
    int mode = aos_hal_usb_mode();
    if (aos_hal_usb_host_on() && mode != AOS_HAL_USB_HOST)
        snprintf(t, sizeof t, mode == AOS_HAL_USB_CONSOLE ? "%s" : "%s + %s",
                 mode == AOS_HAL_USB_CONSOLE ? "Host" : usb_name(mode), "Host");
    else snprintf(t, sizeof t, "%s", usb_name(mode));
    return t;
}

/* What the OTG connector is doing now, in a sentence, and the colour of its dot. */
static const char *usb_state_text(uint32_t *color)
{
    *color = 0x8E8E93;
    if (aos_hal_usb_busy()) return _("Cambiando de modo…");
    bool pc = aos_hal_usb_connected();
    switch (aos_hal_usb_mode()) {
    case AOS_HAL_USB_KEYS:
        if (pc) {
            *color = 0x34C759;
            return aos_hal_usb_net_up() ? _("La computadora tomó la placa como teclado y mouse. El portal también contesta por el cable: 192.168.7.1")
                                        : _("La computadora tomó la placa como teclado y mouse.");
        }
        *color = 0xFF9F0A;
        return _("Esperando a la computadora. Conectá el cable al conector OTG.");
    case AOS_HAL_USB_DISK:
        if (pc) {
            *color = 0x34C759;
            return _("La computadora tiene la tarjeta. Cuando termines, expulsala ahí: vuelve sola a la placa.");
        }
        *color = 0xFF9F0A;
        return _("Esperando a la computadora. La tarjeta ya salió de la placa: las apps de la tarjeta no abren.");
    case AOS_HAL_USB_HOST:
        *color = 0x5E5CE6;
        return _("Lo usa el host de pendrives, en los pines 25 y 27.");
    case AOS_HAL_USB_PROBE:
        *color = 0x5E5CE6;
        return pc ? _("La computadora tiene la sonda CMSIS-DAP. Otro modo, acá o en el Programador, la cierra.")
                  : _("La sonda CMSIS-DAP espera a la computadora. Otro modo, acá o en el Programador, la cierra.");
    default:
        return _("El puerto está libre: la placa no aparece en la computadora.");
    }
}

/* The pendrives, a line each, and the colour of the dot. */
/* what a driver does with a device (aos_usb_dev_t.uses, comma separated),
 * in the language of the screen */
static void uses_text(const char *uses, char *out, size_t n)
{
    static const struct { const char *tok; const char *es; } T[] = {
        { "keyboard", N_("teclado") }, { "mouse", N_("mouse") }, { "gamepad", N_("joystick") }, { "media keys", N_("teclas multimedia") },
        { "system keys", N_("teclas de sistema") }, { "hub", N_("hub") }, { "disk, not mounted", N_("disco sin montar") },
        { "MIDI", N_("MIDI") }, { "serial", N_("puerto serie") }, { "camera", N_("cámara") },
        { "speaker", N_("parlante") }, { "microphone", N_("micrófono") },
    };
    size_t o = 0;
    out[0] = 0;
    while (*uses && o < n) {
        const char *e = strchr(uses, ',');
        size_t l = e ? (size_t)(e - uses) : strlen(uses);
        const char *show = NULL;
        for (size_t i = 0; i < sizeof T / sizeof T[0] && !show; i++)
            if (strlen(T[i].tok) == l && !strncmp(uses, T[i].tok, l)) show = _(T[i].es);
        o += show ? snprintf(out + o, n - o, "%s%s", o ? ", " : "", show)
                  : snprintf(out + o, n - o, "%s%.*s", o ? ", " : "", (int)l, uses);
        uses += l;
        while (*uses == ',' || *uses == ' ') uses++;
    }
}

/* Every device on the host, a line each, and the colour of the dot. */
static const char *host_state_text(uint32_t *color)
{
    static char t[640];
    *color = 0x8E8E93;
    if (!aos_hal_usb_host_on()) return _("Apagado.");
    aos_usb_dev_t dv[10];
    int n = aos_hal_usb_devices(dv, 10);
    aos_usb_refused_t rf[4];
    int nr = aos_hal_usb_refused(rf, 4);
    if (n <= 0 && nr <= 0) {
        *color = 0xFF9F0A;
        return _("Esperando dispositivos en el conector de 40 pines.");
    }
    aos_usb_host_info_t in[AOS_USB_HOST_MAX];
    int np = aos_hal_usb_host_devices(in, AOS_USB_HOST_MAX);
    size_t o = 0;
    *color = 0x34C759;
    for (int i = 0; i < n && o < sizeof t; i++) {
        char name[84], use[96];
        snprintf(name, sizeof name, "%s%s%s", dv[i].vendor, dv[i].vendor[0] && dv[i].product[0] ? " " : "", dv[i].product);
        if (!name[0]) snprintf(name, sizeof name, "%04x:%04x", dv[i].vid, dv[i].pid);
        uses_text(dv[i].uses, use, sizeof use);
        o += snprintf(t + o, sizeof t - o, "%s%s (%s%s): %s", o ? "\n" : "", name,
                      dv[i].port == AOS_HAL_USB_HOST_HEADER ? "21/23" : "25/27", dv[i].hub_port ? ", hub" : "",
                      use[0] ? use : _("sin uso todavía"));
    }
    /* what a hub has and the host could not take: a slow device behind a
     * fast hub (aos_hal_usb_refused) */
    for (int i = 0; i < nr && o < sizeof t; i++) {
        *color = 0xFF9F0A;
        o += snprintf(t + o, sizeof t - o, "%s", o ? "\n" : "");
        o += snprintf(t + o, sizeof t - o,
                      _("Puerto %d del hub (25/27): un dispositivo lento (teclado, mouse, joystick) que acá no anda. "
                        "Detrás de un hub de alta velocidad necesita un traductor (TT) que la placa no tiene: pasá el "
                        "hub a 21/23 o enchufalo directo."),
                      rf[i].hub_port);
    }
    /* why a pendrive is not mounted (the HAL's key, aos_usb_p4.c) */
    (void)N_("sin FAT32 que montar: exFAT y NTFS no se leen");
    for (int i = 0; i < np && o < sizeof t; i++)
        if (!in[i].mounted && in[i].error[0]) {
            *color = 0xFF453A;
            if (in[i].why)
                o += snprintf(t + o, sizeof t - o, "\n%s %s: %s (%s)", in[i].vendor, in[i].product, _(in[i].why),
                              in[i].err ? in[i].err : "?");
            else
                o += snprintf(t + o, sizeof t - o, "\n%s %s: %s", in[i].vendor, in[i].product, in[i].error);
        }
    return t;
}

/* A mode chosen while the probe was up: the probe closes first (its job
 * gives the port back), then this one is asked for. -1 none. */
static int s_usb_after = -1;

static void usb_refresh(void)
{
    if (s_usb_after >= 0 && !aos_flasher_busy() && !aos_hal_usb_busy()) {
        int want = s_usb_after;
        s_usb_after = -1;
        if (want != (int)aos_hal_usb_mode()) aos_hal_usb_mode_set((aos_hal_usb_mode_t)want);
    }
    int mode = aos_hal_usb_mode();
    aos_usb_host_info_t hi[AOS_USB_HOST_MAX];
    int hn = aos_hal_usb_host_on() ? aos_hal_usb_host_devices(hi, AOS_USB_HOST_MAX) : -1;
    aos_usb_dev_t dv[10];
    int nd = aos_hal_usb_devices(dv, 10);
    aos_usb_refused_t rf[4];
    int nr = aos_hal_usb_refused(rf, 4);
    int key = (mode << 4) | (aos_hal_usb_busy() << 3) | (aos_hal_usb_connected() << 2) | ((hn + 1) << 8) | (nd << 20) |
              (nr << 26);
    for (int i = 0; i < nr; i++) key = key * 31 + rf[i].hub_addr * 16 + rf[i].hub_port;
    for (int i = 0; i < hn; i++) key ^= (hi[i].device | hi[i].mounted << 1) << (12 + 2 * i);
    /* and what each device is used for, which drivers say a moment later */
    for (int i = 0; i < nd; i++)
        for (const char *c = dv[i].uses; *c; c++) key = key * 31 + *c;
    if (key == U.usb_shown) return;
    U.usb_shown = key;
    if (U.usb_root) lv_label_set_text(U.usb_root, usb_root_text());
    if (!U.usb_state) return;
    uint32_t c;
    lv_label_set_text(U.usb_state, usb_state_text(&c));
    lv_obj_set_style_bg_color(U.usb_dot, lv_color_hex(c), 0);
    for (int i = 0; i <= AOS_HAL_USB_PROBE; i++)
        if (U.usb_tick[i]) lv_obj_set_flag(U.usb_tick[i], LV_OBJ_FLAG_HIDDEN, i != mode);
    if (U.host_state) {
        lv_label_set_text(U.host_state, host_state_text(&c));
        lv_obj_set_style_bg_color(U.host_dot, lv_color_hex(c), 0);
    }
    if (U.host_sw && !aos_hal_usb_busy()) lv_obj_set_state(U.host_sw, LV_STATE_CHECKED, aos_hal_usb_host_on());
}

static void pick_row(lv_obj_t *g, const char *label, bool on, lv_event_cb_t cb, void *ud);

static void usb_pins_cb(lv_event_t *e)
{
    if (!aos_hal_usb_host_port_set((int)(intptr_t)lv_event_get_user_data(e))) {
        aos_ui_toast(_("El USB está cambiando de modo"), 1500);
        return;
    }
    show(PG_USB);
}

static void usb_audio_cb(lv_event_t *e)
{
    aos_hal_usb_audio_enable(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}

static void usb_mic_cb(lv_event_t *e)
{
    aos_hal_usb_mic_enable(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}

static void usb_layout_cb(lv_event_t *e)
{
    aos_hal_usb_kbd_layout_set((int)(intptr_t)lv_event_get_user_data(e));
    show(PG_USB);
}

static void usb_host_cb(lv_event_t *e)
{
    bool on = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    if (on && aos_hal_usb_host_port() != AOS_HAL_USB_HOST_HEADER && aos_hal_usb_mode() == AOS_HAL_USB_DISK) {
        aos_ui_toast(_("Primero expulsá la tarjeta en la computadora"), 2500);
        lv_obj_set_state(lv_event_get_target(e), LV_STATE_CHECKED, false);
        return;
    }
    if (!aos_hal_usb_host_set(on)) {
        aos_ui_toast(_("El USB está cambiando de modo"), 1500);
        lv_obj_set_state(lv_event_get_target(e), LV_STATE_CHECKED, !on);
        return;
    }
    U.usb_shown = -1;
    usb_refresh();
}

/* The header port the probe uses: the Programador's (a UART port of the
 * header, SWD's pins), uart.b when it has another */
static const char *probe_port(void)
{
    static char port[AOS_IO_PORT_NAME_MAX];
    if (!aos_hal_pref_get_str("fl_port", port, sizeof port)) port[0] = 0;
    const aos_io_port_t *pt = port[0] ? aos_io_port_find(port) : NULL;
    if (!pt || pt->kind != AOS_PORT_UART) snprintf(port, sizeof port, "uart.b");
    return port;
}

/* The probe from here: the Programador's job, on its port's SWD pins */
static void usb_probe_start(void)
{
    if (aos_hal_usb_mode() == AOS_HAL_USB_DISK) { aos_ui_toast(_("La tarjeta la tiene la computadora (modo Disco)"), 2500); return; }
    if (aos_flasher_busy()) { aos_ui_toast(_("El Programador está trabajando: esperá a que termine"), 2500); return; }
    const char *port = probe_port();
    const aos_io_port_t *pt = aos_io_port_find(port);
    const char *who = pt ? aos_io_owner(pt->pins[0]) : NULL;
    if (!who && pt) who = aos_io_owner(pt->pins[1]);
    static char t[96];
    if (who) {
        snprintf(t, sizeof t, _("%s lo tiene %s"), port, who);
        aos_ui_toast(t, 2500);
        return;
    }
    aos_flasher_opts_t o = { .family = AOS_FLASHER_SWD };
    if (!aos_flasher_probe(port, &o)) { aos_ui_toast(_("No se pudo abrir la sonda"), 2000); return; }
    snprintf(t, sizeof t, _("Sonda en %s: SWCLK al TX, SWDIO al RX"), port);
    aos_ui_toast(t, 2500);
}

static void usb_mode_cb(lv_event_t *e)
{
    int want = (int)(intptr_t)lv_event_get_user_data(e);
    if (want == (int)aos_hal_usb_mode()) return;
    if (aos_hal_usb_busy()) { aos_ui_toast(_("El USB está cambiando de modo"), 1500); return; }
    if (want == AOS_HAL_USB_PROBE) {
        usb_probe_start();
        U.usb_shown = -1;
        usb_refresh();
        return;
    }
    if (aos_hal_usb_mode() == AOS_HAL_USB_PROBE) {
        /* the probe's job closes and gives the port back; then this mode */
        aos_flasher_cancel();
        s_usb_after = want;
        U.usb_shown = -1;
        return;
    }
    if (aos_hal_usb_mode() == AOS_HAL_USB_DISK && aos_hal_usb_connected())
        aos_ui_toast(_("Mejor expulsar la tarjeta en la computadora antes"), 2500);
    if (want == AOS_HAL_USB_DISK) {
        if (!aos_hal_sd_present()) { aos_ui_toast(_("No hay tarjeta"), 1500); return; }
        /* nothing on the board may have a file open on the card */
        aos_ui_close_others();
    }
    if (!aos_hal_usb_mode_set((aos_hal_usb_mode_t)want)) aos_ui_toast(_("El USB está cambiando de modo"), 1500);
    U.usb_shown = -1;
    usb_refresh();
}

/* A mode: glyph, name, a paragraph of what happens in it, and the tick. */
static void mode_row(lv_obj_t *g, int mode, const char *glyph, uint32_t color, const char *desc, bool enabled)
{
    lv_obj_t *r = lv_obj_create(g);
    lv_obj_remove_style_all(r);
    lv_obj_set_size(r, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_hor(r, 22, 0);
    lv_obj_set_style_pad_ver(r, 20, 0);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    if (lv_obj_get_child_count(g) > 1) {
        lv_obj_set_style_border_side(r, LV_BORDER_SIDE_TOP, 0);
        lv_obj_set_style_border_width(r, 1, 0);
        lv_obj_set_style_border_color(r, AOS_C_CARD2, 0);
    }
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(r, AOS_C_CARD2, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_add_event_cb(r, usb_mode_cb, LV_EVENT_CLICKED, (void *)(intptr_t)mode);
    lv_obj_t *sq = lv_obj_create(r);
    lv_obj_remove_style_all(sq);
    lv_obj_set_size(sq, 56, 56);
    lv_obj_set_style_radius(sq, 14, 0);
    lv_obj_set_style_bg_color(sq, lv_color_hex(enabled ? color : 0x48484A), 0);
    lv_obj_set_style_bg_opa(sq, LV_OPA_COVER, 0);
    lv_obj_t *gl = lv_label_create(sq);
    lv_obj_set_style_text_font(gl, &aos_sym_28, 0);
    lv_obj_set_style_text_color(gl, lv_color_white(), 0);
    lv_label_set_text(gl, glyph);
    lv_obj_center(gl);
    aos_make_decorative(sq);
    lv_obj_t *t = aos_label(r, usb_name(mode), aos_font_body, enabled ? AOS_C_TEXT : AOS_C_DIM);
    lv_obj_set_pos(t, 76, 12);
    lv_obj_t *tick = lv_label_create(r);
    lv_obj_set_style_text_font(tick, &aos_sym_28, 0);
    lv_obj_set_style_text_color(tick, AOS_C_ACCENT, 0);
    lv_label_set_text(tick, AOS_SYM_CHECK);
    lv_obj_align(tick, LV_ALIGN_TOP_RIGHT, 0, 12);
    U.usb_tick[mode] = tick;
    lv_obj_t *d = aos_label(r, desc, aos_font_caption, AOS_C_DIM);
    lv_obj_set_width(d, lv_pct(100));
    lv_label_set_long_mode(d, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_pad_left(d, 76, 0);
    lv_obj_set_style_pad_right(d, 20, 0);
    lv_obj_set_pos(d, 0, 68);
}

/* a dot and a sentence that usb_refresh keeps up to date */
static void state_row(lv_obj_t *g, lv_obj_t **dot, lv_obj_t **label)
{
    lv_obj_t *r = lv_obj_create(g);
    lv_obj_remove_style_all(r);
    lv_obj_set_size(r, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_hor(r, 22, 0);
    lv_obj_set_style_pad_ver(r, 22, 0);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    if (lv_obj_get_child_count(g) > 1) {
        lv_obj_set_style_border_side(r, LV_BORDER_SIDE_TOP, 0);
        lv_obj_set_style_border_width(r, 1, 0);
        lv_obj_set_style_border_color(r, AOS_C_CARD2, 0);
    }
    *dot = lv_obj_create(r);
    lv_obj_remove_style_all(*dot);
    lv_obj_set_size(*dot, 18, 18);
    lv_obj_set_style_radius(*dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(*dot, LV_OPA_COVER, 0);
    lv_obj_set_pos(*dot, 0, 8);
    *label = aos_label(r, "", aos_font_body, AOS_C_TEXT);
    lv_obj_set_width(*label, lv_pct(100));
    lv_label_set_long_mode(*label, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_pad_left(*label, 36, 0);
}

static void build_usb(lv_obj_t *p)
{
    lv_obj_t *g = group(p, _("AHORA"));
    state_row(g, &U.usb_dot, &U.usb_state);

    g = group(p, _("QUÉ ES EL PUERTO OTG"));
    mode_row(g, AOS_HAL_USB_CONSOLE, AOS_SYM_POWER_PLUG_OFF, 0x8E8E93,
             _("El puerto queda libre y la placa no aparece en la computadora. La consola sigue por el conector UART, y el registro en el portal."),
             true);
    mode_row(g, AOS_HAL_USB_KEYS, AOS_SYM_KEYBOARD, 0x0A84FF,
             _("La placa es un teclado, un mouse, las teclas multimedia, un joystick y un teclado MIDI de la computadora: lo que usa el Macro pad. Además, una red por el cable: el portal contesta en 192.168.7.1 aunque no haya Wi-Fi. La tarjeta sigue en la placa. Abrir el Macro pad lo elige solo."),
             true);
    mode_row(g, AOS_HAL_USB_DISK, AOS_SYM_SD, 0xFF9F0A,
             _("La microSD aparece en la computadora como un pendrive, para copiar apps, música, fotos o mapas a la velocidad del USB. Mientras la tiene la computadora la placa no la toca: al elegirlo se cierran las otras apps, y las de la tarjeta no abren. Expulsala en la computadora y vuelve sola a la placa, con el modo de antes."),
             true);
    char probe_desc[320];
    snprintf(probe_desc, sizeof probe_desc,
             _("La placa es una sonda de depuración CMSIS-DAP: OpenOCD, pyOCD y probe-rs depuran el chip conectado por SWD a %s (SWCLK al TX, SWDIO al RX, NRST al EN). Si el host de pendrives usa el conector OTG, se lo presta mientras dure."),
             probe_port());
    mode_row(g, AOS_HAL_USB_PROBE, AOS_SYM_CHIP, 0xBF5AF2, probe_desc, true);
    note(p, _("El conector OTG es el USB 2.0 de alta velocidad del P4 (480 Mbit/s). La placa puede alimentarse por él o por el UART, y pasar de uno al otro sin reiniciarse."));

    g = group(p, _("PENDRIVES Y TECLADOS"));
    U.host_sw = lv_obj_get_child(row_switch(g, AOS_SYM_USB_PORT, 0x5E5CE6, _("Host USB"), aos_hal_usb_host_on(),
                                            usb_host_cb), -1);
    state_row(g, &U.host_dot, &U.host_state);
    note(p, _("Los pendrives se leen en /usb, desde Archivos y el portal; con un hub, hasta tres: /usb, /usb2 y /usb3, en FAT32. Un teclado escribe donde escribiría el de la pantalla cuando está abierto. El conector OTG no da 5 V: todo va al conector de 40 pines, con 5 V del pin 1 y GND del 5."));

    g = group(p, _("PINES DE DATOS"));
    int port = aos_hal_usb_host_port();
    pick_row(g, _("Pines 21 (D−) y 23 (D+)"), port == AOS_HAL_USB_HOST_HEADER, usb_pins_cb,
             (void *)(intptr_t)AOS_HAL_USB_HOST_HEADER);
    pick_row(g, _("Pines 25 (D−) y 27 (D+), o el conector OTG"), port == AOS_HAL_USB_HOST_OTG, usb_pins_cb,
             (void *)(intptr_t)AOS_HAL_USB_HOST_OTG);
    pick_row(g, _("Los dos a la vez"), port == AOS_HAL_USB_HOST_BOTH, usb_pins_cb,
             (void *)(intptr_t)AOS_HAL_USB_HOST_BOTH);
    note(p, _("21 y 23 son el segundo controlador USB del P4, de velocidad completa (12 Mbit/s): andan a la vez que cualquier modo del conector OTG. 25 y 27 son los mismos cables que el conector OTG, de alta velocidad, con cables cortos: el host le saca el modo al OTG mientras está prendido. Los dos a la vez son dos puertos, por ejemplo un teclado en uno y un pendrive en el otro."));

    g = group(p, _("AUDIO USB"));
    row_switch(g, AOS_SYM_VOLUME_HIGH, 0xFF375F, _("Sonido por la placa de audio USB"), aos_hal_usb_audio_enabled(),
               usb_audio_cb);
    row_switch(g, AOS_SYM_MICROPHONE, 0xFF9F0A, _("Grabar con su micrófono"), aos_hal_usb_mic_enabled(), usb_mic_cb);
    note(p, _("Con una placa de sonido o unos auriculares USB conectados, todo lo que suena (la música, la radio, las apps, los avisos) sale por ahí, con el volumen de la placa, y el parlante se calla. Tiene que aceptar 48 kHz."));

    g = group(p, _("TECLADO USB"));
    int lay = aos_hal_usb_kbd_layout();
    pick_row(g, _("Latinoamericano"), lay == AOS_KBD_LATAM, usb_layout_cb, (void *)(intptr_t)AOS_KBD_LATAM);
    pick_row(g, _("Estadounidense"), lay == AOS_KBD_US, usb_layout_cb, (void *)(intptr_t)AOS_KBD_US);
    U.usb_shown = -1;
    usb_refresh();
}

/* ---- Redes: every way onto a network, and which one is the way out ---- */

static int nets_key(void)
{
    aos_eth_info_t e;
    aos_eth_info(&e);
    return (int)aos_hal_net_wifi_state() | e.enabled << 4 | e.running << 5 | e.link << 6 | e.paused << 7 |
           (e.ip[0] != 0) << 8 | aos_hal_net_ap_active() << 9 | aos_hal_net_wired() << 10 |
           aos_access_wire_trusted() << 11 | (int)(e.spi_hz / 1000000) << 12;
}

/* Ethernet in a word, for a row's right side. */
static const char *eth_text(const aos_eth_info_t *e)
{
    if (!e->enabled) return _("No");
    if (e->paused) return _("En pausa");
    if (!e->running) return _("Sin módulo");
    if (!e->link) return _("Sin cable");
    return e->ip[0] ? e->ip : _("Sin dirección");
}

static void build_nets(lv_obj_t *p)
{
    U.nets_shown = nets_key();
    aos_eth_info_t e;
    aos_eth_info(&e);
    bool wifi = aos_hal_net_wifi_state() == AOS_NET_CONNECTED;
    lv_obj_t *g = group(p, _("SALIDA A INTERNET"));
    if (aos_hal_net_wired()) row(g, AOS_SYM_LAN_CONNECT, 0x34C759, _("Por cable"), aos_hal_net_wired_ip(), false, NULL, NULL);
    else if (wifi) row(g, AOS_SYM_WIFI, 0x0A84FF, aos_hal_net_ssid(), aos_hal_net_wifi_ip(), false, NULL, NULL);
    else row(g, AOS_SYM_LAN_DISCONNECT, 0x8E8E93, _("Ninguna"), NULL, false, NULL, NULL);
    note(p, _("Con cable y Wi-Fi a la vez, la placa sale por el cable. Si el cable se va, sigue por el Wi-Fi sin tocar nada."));

    g = group(p, _("CONEXIONES"));
    row(g, AOS_SYM_WIFI, 0x0A84FF, _("Wi-Fi"), wifi ? aos_hal_net_ssid() : aos_hal_net_enabled() ? _("Sin conectar") : _("No"),
        true, open_cb, (void *)PG_WIFI);
    row(g, AOS_SYM_LAN, 0x34C759, "Ethernet", eth_text(&e), true, open_cb, (void *)PG_ETH);
    row(g, AOS_SYM_ACCESS_POINT, 0xFF9F0A, _("Red propia"), aos_hal_net_ap_active() ? aos_hal_net_ap_ssid() : _("No"),
        true, open_cb, (void *)PG_WIFI);
}

static void eth_sw_cb(lv_event_t *e)
{
    aos_eth_enable(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
    show(PG_ETH);
}

static void eth_hz_cb(lv_event_t *e)
{
    aos_eth_info_t i;
    aos_eth_info(&i);
    aos_eth_set_clock((uint32_t)(uintptr_t)lv_event_get_user_data(e));
    if (i.running) {                    /* the clock is the port's: it is taken at the next start */
        aos_eth_enable(false);
        aos_eth_enable(true);
    }
    show(PG_ETH);
}

static void eth_trust_cb(lv_event_t *e)
{
    aos_access_set_wire_trusted(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
    show(PG_ETH);
}

static void build_eth(lv_obj_t *p)
{
    U.nets_shown = nets_key();
    aos_eth_info_t e;
    aos_eth_info(&e);
    char v[64];
    lv_obj_t *g = group(p, NULL);
    row_switch(g, AOS_SYM_LAN, 0x34C759, "Ethernet", e.enabled, eth_sw_cb);
    if (!e.enabled) {
        note(p, _("Red por cable con un módulo W5500 en el puerto spi.a del conector de 40 pines. Apagado, no usa el puerto."));
        return;
    }
    if (e.paused) {
        snprintf(v, sizeof v, "%s · %s", e.port, e.paused_by);
        g = group(p, _("EN PAUSA"));
        row(g, NULL, 0, _("Lo usa"), v, false, NULL, NULL);
        note(p, _("Una app está usando el puerto. Ethernet vuelve solo unos segundos después de que lo suelte."));
    } else if (!e.running) {
        char why[128];
        aos_eth_err_text(e.err, aos_tr, why, sizeof why);
        note(p, e.err[0] ? why : _("No arrancó."));
    } else {
        g = group(p, _("ESTADO"));
        if (e.link) snprintf(v, sizeof v, "%d Mbit/s, %s", e.speed_mbps, e.full_duplex ? _("dúplex completo") : _("medio dúplex"));
        else snprintf(v, sizeof v, "%s", _("Sin cable"));
        row(g, NULL, 0, _("Enlace"), v, false, NULL, NULL);
        row(g, NULL, 0, _("Dirección"), e.ip[0] ? e.ip : "—", false, NULL, NULL);
        if (e.gw[0]) row(g, NULL, 0, _("Puerta de enlace"), e.gw, false, NULL, NULL);
        snprintf(v, sizeof v, "%02X:%02X:%02X:%02X:%02X:%02X", e.mac[0], e.mac[1], e.mac[2], e.mac[3], e.mac[4], e.mac[5]);
        row(g, NULL, 0, "MAC", v, false, NULL, NULL);
        snprintf(v, sizeof v, "%s · CS %d", e.port, e.cs);
        row(g, NULL, 0, _("Puerto"), v, false, NULL, NULL);
    }
    g = group(p, _("RELOJ DEL SPI"));
    static const uint32_t HZ[3] = { 8000000, 20000000, 40000000 };
    for (int i = 0; i < 3; i++) {
        snprintf(v, sizeof v, "%u MHz", (unsigned)(HZ[i] / 1000000));
        pick_row(g, v, e.spi_hz == HZ[i], eth_hz_cb, (void *)(uintptr_t)HZ[i]);
    }
    note(p, _("Con cables sueltos, 8 MHz. Con el módulo en una placa, hasta 40: más reloj es más velocidad de red."));
    g = group(p, _("EN EL PORTAL"));
    row_switch(g, AOS_SYM_SERVER_NETWORK, 0x30B0C7, _("De confianza"), aos_access_wire_trusted(), eth_trust_cb);
    note(p, _("Una red por cable no tiene nombre para reconocerla. Con esto apagado, lo que entra por el cable se trata como una red que no es de confianza."));
    note(p, _("Mientras una app usa el puerto (Bus, EEPROM), Ethernet se pone en pausa y vuelve solo."));
}

static void build_root(lv_obj_t *p)
{
    char buf[48];
    lv_obj_t *g = group(p, NULL);
    snprintf(buf, sizeof buf, "%s", aos_hal_net_wired() ? _("Por cable")
                                    : aos_hal_net_wifi_state() == AOS_NET_CONNECTED ? aos_hal_net_ssid()
                                    : aos_hal_net_enabled() ? _("Sin conectar") : _("No"));
    row(g, aos_hal_net_wired() ? AOS_SYM_LAN_CONNECT : AOS_SYM_WIFI, 0x0A84FF, _("Redes"), buf, true, open_cb, (void *)PG_NETS);
    row(g, AOS_SYM_BLUETOOTH, 0x0A84FF, "Bluetooth", bt_root_text(), true, open_cb, (void *)PG_BT);
    lv_obj_t *u = row(g, AOS_SYM_USB, 0x636366, "USB", usb_root_text(), true, open_cb, (void *)PG_USB);
    U.usb_root = lv_obj_get_user_data(u);
    row(g, AOS_SYM_SERVER_NETWORK, 0x30B0C7, _("Portal web"), portal_root_text(), true, open_cb, (void *)PG_PORTAL);

    g = group(p, NULL);
    row(g, AOS_SYM_BRIGHTNESS_6, 0x5E5CE6, _("Pantalla"), aos_ui_landscape() ? _("Horizontal") : _("Vertical"), true,
        open_cb, (void *)PG_DISPLAY);
    {
        aos_lock_cfg_t lc;
        aos_lock_get_cfg(&lc);
        row(g, AOS_SYM_LOCK, 0x30B0C7, _("Pantalla de bloqueo"),
            !lc.enabled ? _("No") : aos_lock_pin_len() ? _("Con código") : _("Sí"), true, open_cb, (void *)PG_LOCK);
    }
    row(g, AOS_SYM_VOLUME_HIGH, 0xFF375F, _("Sonido"), NULL, true, open_cb, (void *)PG_SOUND);
    row(g, AOS_SYM_HUMAN, 0x0A84FF, _("Accesibilidad"), NULL, true, open_cb, (void *)PG_A11Y);
    row(g, AOS_SYM_PALETTE, 0x30B0C7, _("Fondo de pantalla"), NULL, true, open_cb, (void *)PG_WALL);
    row(g, AOS_SYM_VIEW_GRID_OUTLINE, 0xFF9F0A, _("Editar inicio"), NULL, true, edit_home_cb, NULL);
    note(p, _("En el modo edición, «+ Widget» suma al inicio el reloj, los sensores, Home Assistant y más; tocá un widget para elegir su tamaño y qué muestra, o para quitarlo."));

    g = group(p, NULL);
    row(g, AOS_SYM_EXPANSION_CARD, 0x8E8E93, _("Expansión"), NULL, true, open_cb, (void *)PG_EXP);
    row(g, AOS_SYM_SD, 0x8E8E93, _("Almacenamiento"), aos_hal_sd_present() ? NULL : _("sin tarjeta"), true, open_cb,
        (void *)PG_STORAGE);

    g = group(p, NULL);
    const char *lname = aos_i18n_current();
    int nl = aos_i18n_scan(s_langs, AOS_LANG_MAX);
    for (int i = 0; i < nl; i++)
        if (!strcmp(s_langs[i].code, lname)) lname = s_langs[i].name;
    row(g, AOS_SYM_TRANSLATE, 0x34C759, _("Idioma"), lname, true, open_cb, (void *)PG_LANG);
    row(g, AOS_SYM_CLOCK_OUTLINE, 0x636366, _("Fecha y hora"), NULL, true, open_cb, (void *)PG_TIME);

    g = group(p, NULL);
    row(g, AOS_SYM_DOWNLOAD, 0x34C759, _("Actualización"), aos_hal_firmware_version(), true, open_cb, (void *)PG_UPDATE);
    row(g, AOS_SYM_DATABASE, 0x0A84FF, _("Respaldo"), NULL, true, open_cb, (void *)PG_BACKUP);
    row(g, AOS_SYM_PULSE, 0xFF453A, _("Diagnóstico"),
        aos_ui_safe_mode() ? _("modo seguro") : aos_hal_hang_restarts() ? _("hubo un cuelgue") : NULL, true, open_cb,
        (void *)PG_DIAG);
    row(g, AOS_SYM_INFORMATION_OUTLINE, 0x636366, _("Acerca de"), NULL, true, open_cb, (void *)PG_ABOUT);
    row(g, AOS_SYM_FILE_CODE_OUTLINE, 0x5E5CE6, _("Desarrollador"), NULL, true, open_cb, (void *)PG_DEV);

    /* at the bottom, where a phone has "Shut Down": two taps, like
     * Desarrollador's */
    g = group(p, NULL);
    action_row(g, _("Reiniciar la placa"), AOS_C_ACCENT, dev_restart_cb);
}

/* ---- Wi-Fi ---- */

static void scan_thread(void *arg)
{
    int n = aos_hal_net_scan(U.aps, 20);
    U.naps = n < 0 ? -1 : n;
}

static void scan_cb(lv_event_t *e)
{
    if (U.naps == -2) return;
    U.naps = -2;
    if (!aos_hal_thread_start("wifiscan", scan_thread, NULL, 6144, 3)) U.naps = -1;
}

static void kb_close(void)
{
    if (U.overlay) lv_obj_delete(U.overlay);
    U.overlay = NULL;
    U.kb = U.ta = NULL;
}

/* A sheet with a title, one line of text and the keyboard. 'done' gets the
 * text when the keyboard's OK is pressed; the sheet closes either way. */
static void (*s_kb_done)(const char *text);

static bool s_kb_secret;        /* the next sheet hides what is typed (a password) */

/* The text is copied and the sheet closed before 'done' runs, so that 'done'
 * may open another one (a password asked twice). */
static void kb_finish(void)
{
    char text[128];
    snprintf(text, sizeof text, "%s", U.ta ? lv_textarea_get_text(U.ta) : "");
    void (*done)(const char *) = s_kb_done;
    kb_close();
    if (done) done(text);
    memset(text, 0, sizeof text);
}

static void kb_event_cb(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_READY) {
        kb_finish();
    } else if (c == LV_EVENT_CANCEL) {
        kb_close();
    }
}

static void kb_cancel_cb(lv_event_t *e) { kb_close(); }

static void kb_ok_cb(lv_event_t *e) { kb_finish(); }

static void kb_open(const char *title, const char *text, int max_len, const char *ok, void (*done)(const char *))
{
    kb_close();
    s_kb_done = done;
    U.overlay = lv_obj_create(U.root);
    lv_obj_remove_style_all(U.overlay);
    lv_obj_set_size(U.overlay, U.W, U.H);
    lv_obj_set_style_bg_color(U.overlay, lv_color_hex(0x121216), 0);
    lv_obj_set_style_bg_opa(U.overlay, LV_OPA_COVER, 0);
    lv_obj_add_flag(U.overlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(U.overlay, LV_OBJ_FLAG_SCROLLABLE);

    /* Cancel on the left, the action on the right, like the phone's sheets */
    for (int i = 0; i < 2; i++) {
        lv_obj_t *b = lv_obj_create(U.overlay);
        lv_obj_remove_style_all(b);
        lv_obj_set_size(b, LV_SIZE_CONTENT, 72);
        lv_obj_set_style_pad_hor(b, AOS_UI_PAD, 0);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, i ? kb_ok_cb : kb_cancel_cb, LV_EVENT_CLICKED, NULL);
        lv_obj_t *l = aos_label(b, i ? ok : _("Cancelar"), aos_font_body, AOS_C_ACCENT);
        lv_obj_center(l);
        lv_obj_align(b, i ? LV_ALIGN_TOP_RIGHT : LV_ALIGN_TOP_LEFT, 0, 0);
    }
    lv_obj_t *t = aos_label(U.overlay, title, aos_font_title, AOS_C_TEXT);
    lv_obj_set_width(t, U.W - 2 * AOS_UI_PAD);
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_align(t, LV_ALIGN_TOP_LEFT, AOS_UI_PAD, 90);
    U.ta = lv_textarea_create(U.overlay);
    lv_textarea_set_one_line(U.ta, true);
    if (s_kb_secret) lv_textarea_set_password_mode(U.ta, true);
    s_kb_secret = false;
    if (max_len) lv_textarea_set_max_length(U.ta, max_len);
    lv_textarea_set_text(U.ta, text ? text : "");
    lv_obj_set_size(U.ta, U.W - 2 * AOS_UI_PAD, 88);
    lv_obj_align_to(U.ta, t, LV_ALIGN_OUT_BOTTOM_LEFT, 0, 24);
    lv_obj_set_style_text_font(U.ta, aos_font_body, 0);
    lv_obj_set_style_bg_color(U.ta, AOS_C_CARD, 0);
    lv_obj_set_style_text_color(U.ta, AOS_C_TEXT, 0);
    lv_obj_set_style_border_width(U.ta, 0, 0);
    lv_obj_set_style_radius(U.ta, 20, 0);
    lv_obj_set_style_pad_hor(U.ta, 24, 0);
    lv_obj_set_style_pad_ver(U.ta, 22, 0);
    lv_obj_set_style_bg_color(U.ta, AOS_C_ACCENT, LV_PART_CURSOR);
    lv_obj_set_style_border_color(U.ta, AOS_C_ACCENT, LV_PART_CURSOR);
    U.kb = lv_keyboard_create(U.overlay);
    lv_obj_set_size(U.kb, U.W, U.land ? U.H / 2 : U.H * 2 / 5);
    lv_obj_align(U.kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    aos_keyboard_style(U.kb, aos_font_body);
    lv_keyboard_set_textarea(U.kb, U.ta);
    lv_obj_add_event_cb(U.kb, kb_event_cb, LV_EVENT_ALL, NULL);
}

static void join_done(const char *pass)
{
    if (aos_hal_net_set_credentials(U.join_ssid, pass)) aos_ui_toast(_("Conectando…"), 1500);
    else aos_ui_toast(_("La contraseña WPA2 lleva de 8 a 63 caracteres"), 2500);
}

static void join_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    snprintf(U.join_ssid, sizeof U.join_ssid, "%s", U.aps[i].ssid);
    if (!U.aps[i].secure) { join_done(""); return; }
    char t[64];
    snprintf(t, sizeof t, "%s \"%s\"", _("Contraseña de"), U.join_ssid);
    kb_open(t, "", 63, _("Unirse"), join_done);
}

static void forget_cb(lv_event_t *e) { aos_hal_net_forget(); show(PG_WIFI); }

static void wifi_list_fill(void)
{
    if (!U.wifi_list) return;
    lv_obj_clean(U.wifi_list);
    if (U.naps == -3) return;
    if (U.naps == -2) { row(U.wifi_list, NULL, 0, _("Buscando…"), NULL, false, NULL, NULL); return; }
    if (U.naps == -1) { row(U.wifi_list, NULL, 0, _("La búsqueda falló"), NULL, false, NULL, NULL); return; }
    for (int i = 0; i < U.naps; i++) {
        char v[24];
        snprintf(v, sizeof v, "%d dBm", U.aps[i].rssi);
        row(U.wifi_list, U.aps[i].secure ? AOS_SYM_LOCK : AOS_SYM_WIFI, 0x3A3A3C, U.aps[i].ssid, v, false, join_cb,
            (void *)(intptr_t)i);
    }
    if (!U.naps) row(U.wifi_list, NULL, 0, _("No se encontraron redes"), NULL, false, NULL, NULL);
}

/* The board's own network (aos_net_p4.c, "The access point"): for where
 * there is no network to join. Two codes: one joins the phone to it, the
 * other opens the portal once it is on. */
static int ap_key(void)
{
    int32_t want = 0;
    aos_hal_pref_get_i32("ap_on", &want);
    /* and whether its clients have a way out right now: the page's last note says so */
    return (aos_hal_net_ap_active() ? 2 : 0) | (want ? 1 : 0) | (aos_hal_net_ap_sharing() ? 4 : 0)
           | (aos_hal_net_state() == AOS_NET_CONNECTED ? 8 : 0) | aos_hal_net_ap_clients() << 4;
}

static void ap_sw_cb(lv_event_t *e)
{
    if (lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED)) {
        if (!aos_hal_net_ap_start()) aos_ui_toast(_("La radio está ocupada: probá de nuevo en un momento"), 2000);
    } else {
        aos_hal_net_ap_stop();
    }
}

/* Whoever joins the own network goes out by where the board does. It opens the networks the
 * board is on to them, so it is off until someone turns it on here, and only here. */
static void ap_share_cb(lv_event_t *e)
{
    aos_hal_net_ap_share_set(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}

static void ap_newpass_cb(lv_event_t *e)
{
    if (!second_tap(e, _("Tocá otra vez: los conectados se caen"))) return;
    char ssid[33] = "";
    aos_hal_pref_get_str("ap_ssid", ssid, sizeof ssid);
    aos_hal_net_ap_set_config(ssid, "", AOS_AP_PASS_FIXED);
    show(PG_WIFI);
}

/* A Wi-Fi QR's fields escape \ ; , : and the quote with a backslash. */
static void qr_escape(char *out, size_t n, const char *in)
{
    size_t k = 0;
    for (; *in && k + 2 < n; in++) {
        if (strchr("\\;,:\"", *in)) out[k++] = '\\';
        out[k++] = *in;
    }
    out[k] = 0;
}

static void build_ap(lv_obj_t *p)
{
    U.ap_shown = ap_key();
    lv_obj_t *g = group(p, _("RED PROPIA"));
    int32_t want = 0;
    aos_hal_pref_get_i32("ap_on", &want);
    row_switch(g, AOS_SYM_ACCESS_POINT, 0xFF9F0A, _("Punto de acceso"), want != 0, ap_sw_cb);
    if (!aos_hal_net_ap_active()) {
        if (want) row(g, NULL, 0, _("Levantándolo…"), NULL, false, NULL, NULL);
        note(p, _("La placa arma su propia red Wi-Fi, para conectarte desde el teléfono donde no hay otra. Queda prendida al reiniciar."));
        return;
    }
    const char *ssid = aos_hal_net_ap_ssid(), *pass = aos_hal_net_ap_pass();
    row(g, NULL, 0, _("Nombre"), ssid, false, NULL, NULL);
    row(g, NULL, 0, _("Contraseña"), pass, false, NULL, NULL);
    char v[48];
    snprintf(v, sizeof v, "http://%s", aos_hal_net_ap_ip());
    row(g, NULL, 0, _("Portal"), v, false, NULL, NULL);
    snprintf(v, sizeof v, "%d", aos_hal_net_ap_clients());
    row(g, NULL, 0, _("Conectados"), v, false, NULL, NULL);
    row_switch(g, AOS_SYM_LAN_CONNECT, 0x30D158, _("Compartir la salida"), aos_hal_net_ap_share(), ap_share_cb);
    action_row(g, _("Cambiar la contraseña"), AOS_C_ACCENT, ap_newpass_cb);
    char es[70], ep[130], join[220], url[40];
    qr_escape(es, sizeof es, ssid);
    qr_escape(ep, sizeof ep, pass);
    snprintf(join, sizeof join, "WIFI:T:WPA;S:%s;P:%s;;", es, ep);
    snprintf(url, sizeof url, "http://%s/", aos_hal_net_ap_ip());
    lv_obj_t *box = qr_strip(p);
    qr_box(box, join, _("1. Unite a la red de la placa con la cámara del teléfono."));
    qr_box(box, url, _("2. Después abrí el portal."));
    if (!aos_hal_net_ap_share())
        note(p, _("Mientras está prendida, la placa deja de buscar la red de casa (si ya estaba conectada, sigue). El teléfono puede avisar que esta red no tiene internet: es así, quedate conectado igual."));
    else if (!aos_hal_net_ap_sharing())
        note(p, _("Compartir la salida: ahora no, porque el cable está compartiendo el Wi-Fi (Red, Cable). Una cosa a la vez."));
    else if (aos_hal_net_state() == AOS_NET_CONNECTED)
        note(p, _("Compartir la salida: los que se unen a esta red salen por donde sale la placa (el cable, o el Wi-Fi de casa) y llegan a los equipos de esa red. Dale la contraseña sólo a quien dejarías enchufarse ahí."));
    else
        note(p, _("Compartir la salida: la placa no tiene por dónde salir ahora. Enchufá el cable (Redes, Ethernet): con esta red prendida la placa no busca el Wi-Fi de casa."));
}

static void build_wifi(lv_obj_t *p)
{
    lv_obj_t *g = group(p, NULL);
    row_switch(g, AOS_SYM_WIFI, 0x0A84FF, _("Wi-Fi"), aos_hal_net_enabled(), wifi_sw_cb);
    bool conn = aos_hal_net_wifi_state() == AOS_NET_CONNECTED;     /* the Wi-Fi's own: the wire is another page */
    char v[48];
    snprintf(v, sizeof v, "%s", conn ? aos_hal_net_ssid() : _("Sin conectar"));
    U.wifi_state = row(g, NULL, 0, _("Red"), v, false, NULL, NULL);
    if (conn) {
        row(g, NULL, 0, _("Dirección"), aos_hal_net_ip(), false, NULL, NULL);
        snprintf(v, sizeof v, "%d dBm", aos_hal_net_rssi());
        row(g, NULL, 0, _("Señal"), v, false, NULL, NULL);
    }
    if (aos_hal_net_has_credentials()) {
        lv_obj_t *r = row(g, NULL, 0, _("Olvidar esta red"), NULL, false, forget_cb, NULL);
        lv_obj_set_style_text_color(lv_obj_get_child(r, 0), AOS_C_RED, 0);
    }
    build_ap(p);
    U.wifi_list = group(p, _("REDES"));
    wifi_list_fill();
    lv_obj_t *g2 = group(p, NULL);
    row(g2, AOS_SYM_MAGNIFY, 0x0A84FF, _("Buscar de nuevo"), NULL, false, scan_cb, NULL);
    /* like the phone: opening the page looks around once */
    if (U.naps == -3 && aos_hal_net_enabled()) scan_cb(NULL);
    note(p, _("La P4 se conecta por el ESP32-C6 de la placa: sólo 2,4 GHz."));
}

/* ---- Display, sound, wallpaper ---- */

static void orient_cb(lv_event_t *e) { aos_ui_request_landscape((int)(intptr_t)lv_event_get_user_data(e)); }
static void bright_cb(lv_event_t *e) { aos_hal_brightness_set(lv_slider_get_value(lv_event_get_target(e))); }
static void vol_cb(lv_event_t *e) { aos_hal_volume_set(lv_slider_get_value(lv_event_get_target(e))); }
static void beep_cb(lv_event_t *e) { aos_hal_beep(880, 250); }
static void off_cb(lv_event_t *e)
{
    aos_hal_screen_timeouts_set((uint32_t)(uintptr_t)lv_event_get_user_data(e), 0);
    show(PG_DISPLAY);
}

/* Standby (aos_standby.c) */
static void sb_on_cb(lv_event_t *e)
{
    aos_standby_cfg_t c;
    aos_standby_get_cfg(&c);
    c.on = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    aos_standby_set_cfg(&c);
}
static void sb_style_cb(lv_event_t *e)
{
    aos_standby_cfg_t c;
    aos_standby_get_cfg(&c);
    c.style = (uint8_t)(uintptr_t)lv_event_get_user_data(e);
    aos_standby_set_cfg(&c);
    show(PG_DISPLAY);
}
static void sb_night_cb(lv_event_t *e)
{
    aos_standby_cfg_t c;
    aos_standby_get_cfg(&c);
    c.night = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    aos_standby_set_cfg(&c);
}
static void sb_bright_cb(lv_event_t *e)
{
    aos_standby_cfg_t c;
    aos_standby_get_cfg(&c);
    c.bright = (uint8_t)lv_slider_get_value(lv_event_get_target(e));
    aos_standby_set_cfg(&c);
}
static void sb_try_cb(lv_event_t *e) { (void)e; aos_standby_enter(); }

static void build_standby(lv_obj_t *p)
{
    aos_standby_cfg_t c;
    aos_standby_get_cfg(&c);
    lv_obj_t *g = group(p, _("MODO REPOSO"));
    row_switch(g, AOS_SYM_CLOCK_OUTLINE, 0xFF9F0A, _("Modo reposo"), c.on, sb_on_cb);
    static const char *const ST[] = { N_("El reloj solo"), N_("El reloj y los widgets"), N_("El reloj sobre la foto") };
    for (int i = 0; i < 3; i++)
        row(g, AOS_SYM_CLOCK_OUTLINE, 0x5E5CE6, _(ST[i]), c.style == i ? AOS_SYM_CHECK : NULL, false, sb_style_cb,
            (void *)(uintptr_t)i);
    row_switch(g, AOS_SYM_MOON_WANING_CRESCENT, 0xB3261E, _("De noche, rojo y tenue"), c.night, sb_night_cb);
    row_slider(g, AOS_SYM_BRIGHTNESS_6, c.bright, sb_bright_cb);
    row(g, AOS_SYM_CLOCK_OUTLINE, 0x34C759, _("Probar ahora"), NULL, false, sb_try_cb, NULL);
    note(p, _("Sin tocarla, en lugar de apagarse la pantalla queda como un reloj grande para verlo de lejos, acostada o parada: con los widgets de la pantalla bloqueada o sobre su foto. Llega cuando la pantalla se apagaría (con Nunca, a los dos minutos) y no sobre un juego o un video. De 22 a 7 se pone roja y tenue. Un toque la saca; con código, queda la pantalla bloqueada."));
}

static void build_display(lv_obj_t *p)
{
    lv_obj_t *g = group(p, _("ORIENTACIÓN"));
    row(g, AOS_SYM_PHONE_ROTATE_PORTRAIT, 0x5E5CE6, _("Vertical"), aos_ui_landscape() ? NULL : AOS_SYM_CHECK, false, orient_cb, (void *)0);
    row(g, AOS_SYM_PHONE_ROTATE_LANDSCAPE, 0x5E5CE6, _("Horizontal"), aos_ui_landscape() ? AOS_SYM_CHECK : NULL, false, orient_cb, (void *)1);
    note(p, _("La placa no tiene acelerómetro: la orientación se elige acá o en el Centro de control. Las apps que sólo tienen sentido de una forma giran la pantalla mientras están abiertas."));
    g = group(p, _("BRILLO"));
    row_slider(g, AOS_SYM_BRIGHTNESS_6, aos_hal_brightness_get(), bright_cb);
    uint32_t off = 0;
    aos_hal_screen_timeouts_get(&off, NULL);
    g = group(p, _("APAGAR LA PANTALLA"));
    static const uint32_t OFF_S[] = { 0, 60, 120, 300, 600, 1800 };
    static const char *const OFF_LBL[] = { N_("Nunca"), N_("1 minuto"), N_("2 minutos"), N_("5 minutos"),
                                           N_("10 minutos"), N_("30 minutos") };
    for (size_t i = 0; i < sizeof OFF_S / sizeof OFF_S[0]; i++)
        row(g, AOS_SYM_TIMER_OUTLINE, 0x8E8E93, _(OFF_LBL[i]), off == OFF_S[i] ? AOS_SYM_CHECK : NULL, false, off_cb,
            (void *)(uintptr_t)OFF_S[i]);
    note(p, _("Sin tocarla, la pantalla se atenúa diez segundos antes y después se apaga; un toque la despierta. Los juegos, el video y las apps que lo piden la mantienen encendida mientras están al frente."));
    build_standby(p);
}

static void sys_snd_cb(lv_event_t *e)
{
    aos_ui_sounds_set(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
    if (aos_ui_sounds_on()) aos_ui_sound(AOS_SND_NOTIF);
}

static void key_snd_cb(lv_event_t *e)
{
    aos_ui_keyclick_set(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
    aos_ui_sound(AOS_SND_KEY);
}

static void build_sound(lv_obj_t *p)
{
    lv_obj_t *g = group(p, _("VOLUMEN"));
    row_slider(g, AOS_SYM_VOLUME_HIGH, aos_hal_volume_get(), vol_cb);
    g = group(p, NULL);
    row(g, AOS_SYM_MUSIC, 0xFF375F, _("Probar el parlante"), NULL, false, beep_cb, NULL);
    g = group(p, _("SONIDOS DEL SISTEMA"));
    row_switch(g, AOS_SYM_BELL, 0xFF9F0A, _("Sonidos del sistema"), aos_ui_sounds_on(), sys_snd_cb);
    row_switch(g, AOS_SYM_KEYBOARD, 0x8E8E93, _("Clic del teclado"), aos_ui_keyclick_on(), key_snd_cb);
    note(p, _("Al bloquear y desbloquear, las notificaciones, las capturas y la grabación de pantalla. Se apagan también con la campana del Centro de control."));
}

static void wall_cb(lv_event_t *e) { aos_ui_set_wallpaper((int)(intptr_t)lv_event_get_user_data(e)); show(PG_WALL); }
static void wall_photo_off_cb(lv_event_t *e) { aos_ui_wall_photo_set((int)(intptr_t)lv_event_get_user_data(e), NULL); show(PG_WALL); }
static void album_off_cb(lv_event_t *e) { (void)e; aos_ui_lock_album_set(NULL); show(PG_WALL); }
static void accent_cb(lv_event_t *e)
{
    aos_theme_set_accent(aos_theme_accent_at((int)(intptr_t)lv_event_get_user_data(e)));
    aos_ui_restyle();
    show(PG_WALL);
}

/* The icon packs on the card (aos_icon_pack.h), as the wallpaper page
 * lists them; a row's user data is its index here, -1 the icons of always. */
static char s_packs[8][AOS_ICON_PACK_NAME_MAX + 1];

static void icons_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    aos_icon_pack_choose(i < 0 ? "off" : s_packs[i]);
    aos_ui_restyle();
    show(PG_WALL);
}

/* A pack's name as Settings shows it: the styles P4OS publishes have one,
 * any other pack shows its file's name. */
static const char *pack_title(const char *name)
{
    static const struct { const char *file, *title; } T[] = {
        { "juguete", N_("3D de juguete") }, { "linea", N_("Línea") },
    };
    for (size_t i = 0; i < sizeof T / sizeof T[0]; i++)
        if (!strcmp(name, T[i].file)) return _(T[i].title);
    return name;
}

static void build_icons(lv_obj_t *p)
{
    int n = aos_icon_pack_list(s_packs, 8);
    lv_obj_t *g = group(p, _("ÍCONOS"));
    const char *cur = aos_icon_pack_current();
    row(g, AOS_SYM_APPS, 0x8E8E93, _("Los de siempre"), cur ? NULL : AOS_SYM_CHECK, false, icons_cb, (void *)(intptr_t)-1);
    for (int i = 0; i < n; i++)
        row(g, AOS_SYM_APPS, 0x5E5CE6, pack_title(s_packs[i]), cur && !strcmp(cur, s_packs[i]) ? AOS_SYM_CHECK : NULL,
            false, icons_cb, (void *)(intptr_t)i);
    note(p, n ? _("Los íconos dibujados de un pack; las apps que no están en él se ven como siempre.")
              : _("Los packs de íconos se bajan de la Tienda, en Sistema."));
}

static void build_wall(lv_obj_t *p)
{
    lv_obj_t *grid = lv_obj_create(p);
    lv_obj_remove_style_all(grid);
    lv_obj_set_size(grid, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_gap(grid, 20, 0);
    int cols = U.PW > 900 ? 8 : 4;
    int32_t w = (U.PW - 2 * AOS_UI_PAD - (cols - 1) * 20) / cols;
    for (int i = 0; i < AOS_UI_WALLPAPERS; i++) {
        uint32_t a, b;
        aos_ui_wallpaper_colors(i, &a, &b);
        lv_obj_t *t = lv_obj_create(grid);
        lv_obj_remove_style_all(t);
        lv_obj_set_size(t, w, w * 16 / 9);
        lv_obj_set_style_radius(t, 20, 0);
        lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(t, lv_color_hex(a), 0);
        lv_obj_set_style_bg_grad_color(t, lv_color_hex(b), 0);
        lv_obj_set_style_bg_grad_dir(t, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_border_color(t, lv_color_white(), 0);
        lv_obj_set_style_border_width(t, i == aos_ui_wallpaper() ? 5 : 1, 0);
        lv_obj_set_style_border_opa(t, i == aos_ui_wallpaper() ? LV_OPA_COVER : LV_OPA_20, 0);
        lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(t, wall_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        if (i == AOS_UI_WALL_DYNAMIC) {         /* the time of day's: its colours now, and a clock */
            lv_obj_t *cl = lv_label_create(t);
            lv_obj_set_style_text_font(cl, &aos_sym_44, 0);
            lv_obj_set_style_text_color(cl, lv_color_white(), 0);
            lv_label_set_text(cl, AOS_SYM_CLOCK_OUTLINE);
            lv_obj_center(cl);
        }
    }
    note(p, _("El del reloj cambia con la hora del día: noche, amanecer, día y atardecer. El degradado queda debajo de la foto, si elegís una."));

    /* a photo over the gradient, chosen from Fotos */
    lv_obj_t *g = group(p, _("FOTO"));
    static const char *const WHERE[] = { N_("Inicio"), N_("Pantalla de bloqueo") };
    for (int i = 0; i < 2; i++) {
        char path[256];
        bool album = i == AOS_WALL_LOCK && aos_ui_lock_album(path, sizeof path);
        bool has = album || aos_ui_wall_photo(i, path, sizeof path);
        const char *name = has ? strrchr(path, '/') : NULL;
        name = name ? name + 1 : path;
        char shown[96];
        if (album) snprintf(shown, sizeof shown, _("%s, rotando"), name);
        else snprintf(shown, sizeof shown, "%.95s", has ? name : _("Sin foto"));
        row(g, i ? AOS_SYM_LOCK : AOS_SYM_PALETTE, i ? 0x8E8E93 : 0x30B0C7, _(WHERE[i]), shown, false, NULL, NULL);
        if (album) row(g, AOS_SYM_IMAGE, 0x30B0C7, _("Dejar la foto de ahora"), NULL, false, album_off_cb, NULL);
        if (has) row(g, AOS_SYM_CLOSE, 0xFF3B30, _("Quitar la foto"), NULL, false, wall_photo_off_cb, (void *)(intptr_t)i);
    }
    note(p, _("Elegí la foto en Fotos: abrila y tocá la paleta de arriba a la derecha. Para la pantalla de bloqueo puede ser toda la carpeta: muestra otra foto cada vez que se bloquea."));

    /* the accent: switches, selections, the active buttons */
    lv_obj_t *ag = group(p, _("COLOR DE ACENTO"));
    lv_obj_t *sw = lv_obj_create(ag);
    lv_obj_remove_style_all(sw);
    lv_obj_set_size(sw, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(sw, 18, 0);
    lv_obj_set_flex_flow(sw, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(sw, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(sw, 12, 0);         /* the nine in one row upright */
    for (int i = 0; i < aos_theme_accents(); i++) {
        uint32_t c = aos_theme_accent_at(i);
        lv_obj_t *d = lv_obj_create(sw);
        lv_obj_remove_style_all(d);
        lv_obj_set_size(d, 52, 52);
        lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(d, lv_color_hex(c), 0);
        bool on = c == aos_theme_accent_rgb();
        lv_obj_set_style_border_color(d, lv_color_white(), 0);
        lv_obj_set_style_border_width(d, on ? 5 : 0, 0);
        lv_obj_set_style_outline_color(d, lv_color_hex(c), 0);
        lv_obj_set_style_outline_width(d, on ? 3 : 0, 0);
        lv_obj_add_flag(d, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(d, 8);
        lv_obj_add_event_cb(d, accent_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }

    build_icons(p);
}

/* ---- Expansion ---- */

/* Which port of modules.txt a GPIO belongs to, as "i2c.ext SDA". */
static bool port_of(int gpio, char *out, size_t n)
{
    static const char *const ROLE[][4] = {
        [AOS_PORT_UART] = { "TX", "RX", "DE", "" }, [AOS_PORT_I2C] = { "SDA", "SCL", "", "" },
        [AOS_PORT_SPI] = { "SCK", "MOSI", "MISO", "CS" }, [AOS_PORT_GPIO] = { "", "", "", "" },
    };
    for (int i = 0; i < aos_io_port_count(); i++) {
        const aos_io_port_t *pt = aos_io_port_at(i);
        for (int k = 0; k < 4; k++)
            if (pt->pins[k] == gpio) {
                snprintf(out, n, "%s %s", pt->name, pt->kind <= AOS_PORT_GPIO ? ROLE[pt->kind][k] : "");
                return true;
            }
    }
    return false;
}

static void legend(lv_obj_t *p, const uint32_t *col, const char *const *name, int n)
{
    lv_obj_t *box = lv_obj_create(p);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_gap(box, 14, 0);
    lv_obj_set_style_pad_hor(box, 8, 0);
    for (int i = 0; i < n; i++) {
        lv_obj_t *c = lv_obj_create(box);
        lv_obj_remove_style_all(c);
        lv_obj_set_size(c, LV_SIZE_CONTENT, 36);
        lv_obj_set_flex_flow(c, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(c, 8, 0);
        lv_obj_t *sq = lv_obj_create(c);
        lv_obj_remove_style_all(sq);
        lv_obj_set_size(sq, 22, 22);
        lv_obj_set_style_radius(sq, 6, 0);
        lv_obj_set_style_bg_color(sq, lv_color_hex(col[i]), 0);
        lv_obj_set_style_bg_opa(sq, LV_OPA_COVER, 0);
        aos_label(c, aos_tr(name[i]), aos_font_caption, AOS_C_DIM);
    }
}

enum { PC_FREE, PC_PORT, PC_TAKEN, PC_CARE, PC_BOARD, PC_5V, PC_3V3, PC_GND, PC_N };
static const uint32_t PIN_COL[PC_N] = { 0x14532D, 0x155E75, 0x1E3A8A, 0x4A3A10, 0x4B1D1D, 0x7F1D1D, 0x7C2D12, 0x2C2C2E };
static const char *const PIN_NAME[PC_N] = { N_("libre"), N_("puerto"), N_("en uso"), N_("con cuidado"),
                                            N_("de la placa"), "5 V", "3V3", "GND" };

static void build_exp(lv_obj_t *p)
{
    note(p, _("El conector de 40 pines de atrás. Cada pin dice qué puerto de modules.txt lo usa, o quién lo tiene tomado ahora."));
    legend(p, PIN_COL, PIN_NAME, PC_N);
    const aos_io_pin_t *hdr = aos_io_header();
    lv_obj_t *grid = lv_obj_create(p);
    lv_obj_remove_style_all(grid);
    lv_obj_set_size(grid, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_gap(grid, 8, 0);
    int cols = U.PW > 900 ? 4 : 2;
    int32_t cw = (U.PW - 2 * AOS_UI_PAD - (cols - 1) * 8) / cols;
    for (int i = 0; i < 40; i++) {
        /* each pair as on the board: the even pin on the left, the odd one
         * (5 V's column) on the right */
        const aos_io_pin_t *pin = &hdr[i ^ 1];
        const char *owner = pin->gpio >= 0 ? aos_io_owner(pin->gpio) : NULL;
        char port[40];
        bool in_port = pin->gpio >= 0 && port_of(pin->gpio, port, sizeof port);
        int k = pin->gpio < 0 ? (pin->label[0] == '5' ? PC_5V : pin->label[0] == '3' ? PC_3V3 : PC_GND)
              : owner ? PC_TAKEN
              : (pin->flags & (AOS_PIN_RESERVED | AOS_PIN_BOARD)) ? PC_BOARD
              : in_port ? PC_PORT
              : (pin->flags & (AOS_PIN_STRAPPING | AOS_PIN_USB_JTAG)) ? PC_CARE
              : PC_FREE;
        const char *desc = owner ? owner : in_port ? port : pin->note;
        lv_obj_t *c = lv_obj_create(grid);
        lv_obj_remove_style_all(c);
        lv_obj_set_size(c, cw, 88);
        lv_obj_set_style_radius(c, 16, 0);
        lv_obj_set_style_bg_color(c, lv_color_hex(PIN_COL[k]), 0);
        lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
        lv_obj_set_style_pad_hor(c, 16, 0);
        lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_t *n = lv_label_create(c);
        lv_obj_set_style_text_font(n, aos_font_small, 0);
        lv_obj_set_style_text_color(n, AOS_C_TEXT, 0);
        lv_label_set_text_fmt(n, "%d  %s", pin->pin, pin->label);
        lv_obj_align(n, LV_ALIGN_TOP_LEFT, 0, 10);
        lv_obj_t *d = aos_label(c, desc ? desc : "", aos_font_tiny, lv_color_hex(0xC8CDD6));
        lv_obj_set_size(d, cw - 32, lv_font_get_line_height(aos_font_tiny));
        lv_label_set_long_mode(d, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_align(d, LV_ALIGN_BOTTOM_LEFT, 0, -10);
    }
    lv_obj_t *g = group(p, _("PUERTOS (modules.txt)"));
    for (int i = 0; i < aos_io_port_count(); i++) {
        const aos_io_port_t *pt = aos_io_port_at(i);
        char v[64];
        switch (pt->kind) {
        case AOS_PORT_UART:
            if (pt->pins[2] >= 0) snprintf(v, sizeof v, "TX %d  RX %d  DE %d", pt->pins[0], pt->pins[1], pt->pins[2]);
            else snprintf(v, sizeof v, "TX %d  RX %d", pt->pins[0], pt->pins[1]);
            break;
        case AOS_PORT_I2C: snprintf(v, sizeof v, "SDA %d  SCL %d", pt->pins[0], pt->pins[1]); break;
        case AOS_PORT_SPI:
            if (pt->pins[3] >= 0)
                snprintf(v, sizeof v, "SCK %d  MOSI %d  MISO %d  CS %d", pt->pins[0], pt->pins[1], pt->pins[2], pt->pins[3]);
            else snprintf(v, sizeof v, "SCK %d  MOSI %d  MISO %d", pt->pins[0], pt->pins[1], pt->pins[2]);
            break;
        default: snprintf(v, sizeof v, "GPIO %d", pt->pins[0]); break;
        }
        row(g, NULL, 0, pt->name, v, false, NULL, NULL);
    }
    if (aos_io_module_count()) {
        g = group(p, _("MÓDULOS"));
        for (int i = 0; i < aos_io_module_count(); i++) {
            const aos_io_module_t *m = aos_io_module_at(i);
            row(g, NULL, 0, m->name, m->port, false, NULL, NULL);
        }
    }
}

/* ---- Rows that ask twice ---- */

/* Going back to the other image or erasing a crash dump is one tap away
 * from a mistake: the first tap turns the row's label into the question,
 * the second within five seconds does it. */
static const char *s_armed_text;

static void disarm(void)
{
    if (U.armed) lv_label_set_text(lv_obj_get_child(U.armed, 0), s_armed_text);
    U.armed = NULL;
}

static bool second_tap(lv_event_t *e, const char *question)
{
    lv_obj_t *r = lv_event_get_current_target(e);
    if (U.armed == r) { U.armed = NULL; return true; }
    disarm();
    lv_obj_t *l = lv_obj_get_child(r, 0);
    static char was[96];
    snprintf(was, sizeof was, "%s", lv_label_get_text(l));
    s_armed_text = was;
    lv_label_set_text(l, question);
    U.armed = r;
    U.armed_ms = (uint32_t)aos_hal_uptime_ms();
    return false;
}

static lv_obj_t *action_row(lv_obj_t *g, const char *label, lv_color_t color, lv_event_cb_t cb)
{
    lv_obj_t *r = row(g, NULL, 0, label, NULL, false, cb, NULL);
    lv_obj_t *l = lv_obj_get_child(r, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_set_width(l, lv_pct(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    return r;
}

static void fmt_size(char *out, size_t n, uint64_t b)
{
    if (b >= 1073741824ull) snprintf(out, n, "%.1f GB", b / 1073741824.0);
    else if (b >= 1048576ull) snprintf(out, n, "%.0f MB", b / 1048576.0);
    else if (b >= 1024) snprintf(out, n, "%.0f KB", b / 1024.0);
    else snprintf(out, n, "%u B", (unsigned)b);
}

/* ---- Storage ---- */

/* What fills the card, by the top-level folder it lives in. The walk goes
 * through aos_hal_dir_scan (one pass per folder: FAT's stat() per file is
 * O(n^2)) in a thread of its own, and the page redraws when it is done.
 * "Otros" is the rest of what the card says is used: loose files, hidden
 * folders (a Mac's Spotlight index), and FAT's own clusters. */
enum { ST_APPS, ST_MUSIC, ST_PHOTOS, ST_VIDEOS, ST_MAPS, ST_RECS, ST_OTHER, ST_N };
static const char *const ST_NAME[ST_N] = { N_("Apps y sus datos"), N_("Música"), N_("Fotos"), N_("Videos"),
                                           N_("Mapas"), N_("Grabaciones"), N_("Otros") };
static const uint32_t ST_COL[ST_N] = { 0x0A84FF, 0xFF375F, 0xFFD60A, 0xBF5AF2, 0x30D158, 0xFF9F0A, 0x8E8E93 };
static const char *const ST_GLYPH[ST_N] = { AOS_SYM_APPS, AOS_SYM_MUSIC, AOS_SYM_IMAGE, AOS_SYM_TELEVISION,
                                            AOS_SYM_EARTH, AOS_SYM_MICROPHONE, AOS_SYM_FILE_OUTLINE };

static struct {
    volatile int state;             /* 0 not counted, 1 counting, 2 done, -1 failed */
    volatile int gen;               /* moves on every change the page shows */
    volatile uint32_t files;
    uint64_t bytes[ST_N];
} S;

#define ST_NAME_MAX 128
#define ST_DIRS_MAX 256

typedef struct {
    uint64_t bytes;
    char (*dirs)[ST_NAME_MAX];
    int ndirs;
} st_walk_t;

static bool st_walk_cb(const aos_dir_entry_t *e, void *ctx)
{
    st_walk_t *w = ctx;
    if (!strcmp(e->name, ".") || !strcmp(e->name, "..")) return true;
    if (!e->dir) {
        w->bytes += e->size;
        S.files++;
    } else if (w->ndirs < ST_DIRS_MAX && strlen(e->name) < ST_NAME_MAX) {
        snprintf(w->dirs[w->ndirs++], ST_NAME_MAX, "%s", e->name);
    }
    return true;
}

/* A folder and everything under it. The subfolders are read first and
 * walked after, so no two folders are open at once. */
static uint64_t st_walk(const char *path, int depth)
{
    st_walk_t w = { .dirs = big_calloc(ST_DIRS_MAX * ST_NAME_MAX) };
    if (!w.dirs) return 0;
    aos_hal_dir_scan(path, st_walk_cb, &w);
    uint64_t b = w.bytes;
    char *sub = big_calloc(512);
    for (int i = 0; sub && depth < 12 && i < w.ndirs; i++) {
        snprintf(sub, 512, "%s/%s", path, w.dirs[i]);
        b += st_walk(sub, depth + 1);
    }
    free(sub);
    free(w.dirs);
    return b;
}

static const char *base_of(const char *path)
{
    const char *b = path ? strrchr(path, '/') : NULL;
    return b ? b + 1 : path ? path : "";
}

static int st_kind(const char *name)
{
    static const char *const APPS[] = { "apps", "apps_off", "icons", "lang", "data", "doom", "3d", "lua", "pixel" };
    if (name[0] == '.') return ST_OTHER;
    for (size_t i = 0; i < sizeof APPS / sizeof APPS[0]; i++)
        if (!strcmp(name, APPS[i])) return ST_APPS;
    if (!strcmp(name, base_of(aos_hal_path_apps())) || !strcmp(name, base_of(aos_hal_path_data()))) return ST_APPS;
    if (!strcmp(name, base_of(aos_hal_path_music()))) return ST_MUSIC;
    if (!strcmp(name, base_of(aos_hal_path_photos()))) return ST_PHOTOS;
    if (!strcmp(name, "videos")) return ST_VIDEOS;
    if (!strcmp(name, "maps")) return ST_MAPS;
    if (!strcmp(name, base_of(aos_hal_path_recordings()))) return ST_RECS;
    return ST_OTHER;
}

static void st_thread(void *arg)
{
    (void)arg;
    const char *root = aos_hal_path_sd_root();
    st_walk_t top = { .dirs = big_calloc(ST_DIRS_MAX * ST_NAME_MAX) };
    if (!root || !top.dirs || aos_hal_dir_scan(root, st_walk_cb, &top) < 0) {
        free(top.dirs);
        S.state = -1;
        S.gen++;
        return;
    }
    S.bytes[ST_OTHER] = top.bytes;          /* loose files at the root */
    char *sub = big_calloc(512);
    for (int i = 0; sub && i < top.ndirs; i++) {
        snprintf(sub, 512, "%s/%s", root, top.dirs[i]);
        S.bytes[st_kind(top.dirs[i])] += st_walk(sub, 1);
    }
    free(sub);
    free(top.dirs);
    S.state = 2;
    S.gen++;
}

static void st_count(void)
{
    if (S.state == 1) return;
    memset((void *)S.bytes, 0, sizeof S.bytes);
    S.files = 0;
    S.state = 1;
    S.gen++;
    if (!aos_hal_thread_start("storage", st_thread, NULL, 8192, 2)) { S.state = -1; S.gen++; }
}

static void eject_cb(lv_event_t *e)
{
    if (aos_hal_usb_mode() == AOS_HAL_USB_DISK) { aos_ui_toast(_("La tarjeta la tiene la computadora (modo Disco)"), 2500); return; }
    if (S.state == 1) { aos_ui_toast(_("Esperá a que termine de contar"), 1500); return; }
    if (!second_tap(e, _("Tocá otra vez para expulsarla"))) return;
    aos_ui_close_others();          /* nothing may keep a file open on it */
    if (aos_hal_sd_release()) aos_ui_toast(_("Ya podés sacar la tarjeta"), 2500);
    else aos_ui_toast(_("No se pudo expulsar la tarjeta"), 2000);
    S.state = 0;
    show(PG_STORAGE);
}

static void mount_cb(lv_event_t *e)
{
    if (aos_hal_usb_mode() == AOS_HAL_USB_DISK) { aos_ui_toast(_("La tarjeta la tiene la computadora (modo Disco)"), 2500); return; }
    if (aos_hal_sd_reclaim()) aos_ui_toast(_("Tarjeta montada"), 1500);
    else aos_ui_toast(_("No hay tarjeta, o no se pudo leer"), 2000);
    S.state = 0;
    show(PG_STORAGE);
}

static void build_storage(lv_obj_t *p)
{
    char v[64], a[24], b[24];
    U.st_shown = S.gen;
    uint64_t tot = 0, fr = 0;
    bool card = aos_hal_sd_usage(&tot, &fr) && tot;
    if (!card) {
        lv_obj_t *g = group(p, NULL);
        row(g, AOS_SYM_SD, 0x8E8E93, _("Tarjeta"), aos_hal_usb_mode() == AOS_HAL_USB_DISK ? _("en la computadora") : _("no hay"),
            false, NULL, NULL);
        if (aos_hal_usb_mode() != AOS_HAL_USB_DISK) action_row(g, _("Montar la tarjeta"), AOS_C_ACCENT, mount_cb);
        note(p, _("Con una microSD puesta, montala acá. En modo Disco del USB la tiene la computadora: vuelve sola al expulsarla allá."));
        return;
    }
    if (S.state == 0) st_count();
    uint64_t used = tot - fr, known = 0;
    for (int k = 0; k < ST_OTHER; k++) known += S.bytes[k];

    /* the bar: one segment per kind, then the free space */
    lv_obj_t *g = group(p, NULL);
    lv_obj_set_style_pad_all(g, 22, 0);
    lv_obj_set_style_pad_row(g, 16, 0);
    fmt_size(a, sizeof a, used);
    fmt_size(b, sizeof b, tot);
    snprintf(v, sizeof v, _("%s usados de %s"), a, b);
    aos_label(g, v, aos_font_body, AOS_C_TEXT);
    lv_obj_t *bar = lv_obj_create(g);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, lv_pct(100), 28);
    lv_obj_set_style_radius(bar, 8, 0);
    lv_obj_set_style_clip_corner(bar, true, 0);
    lv_obj_set_style_bg_color(bar, AOS_C_CARD2, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(bar, 2, 0);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
    uint64_t shown[ST_N];
    memcpy(shown, S.bytes, sizeof shown);
    shown[ST_OTHER] = used > known ? used - known : 0;    /* while counting, the part not reached yet */
    for (int k = 0; k <= ST_N; k++) {
        uint64_t bytes = k < ST_N ? shown[k] : fr;
        if (!bytes) continue;
        lv_obj_t *seg = lv_obj_create(bar);
        lv_obj_remove_style_all(seg);
        lv_obj_set_height(seg, lv_pct(100));
        /* flex shares the width by grow: per-255 of the card, at least 1 */
        int grow = (int)lroundf(255.0f * (float)bytes / (float)tot);
        lv_obj_set_flex_grow(seg, (uint8_t)(grow < 1 ? 1 : grow > 255 ? 255 : grow));
        lv_obj_set_style_bg_color(seg, k == ST_N ? AOS_C_CARD2
                                       : lv_color_hex(k == ST_OTHER && S.state != 2 ? 0x48484A : ST_COL[k]), 0);
        lv_obj_set_style_bg_opa(seg, LV_OPA_COVER, 0);
    }

    g = group(p, NULL);
    for (int k = 0; k < ST_N; k++) {
        if (S.state == 2) fmt_size(v, sizeof v, shown[k]);
        else if (S.state == 1) snprintf(v, sizeof v, "…");
        else snprintf(v, sizeof v, "--");
        row(g, ST_GLYPH[k], ST_COL[k], aos_tr(ST_NAME[k]), v, false, NULL, NULL);
    }
    fmt_size(v, sizeof v, fr);
    row(g, AOS_SYM_CIRCLE_OUTLINE, 0x3A3A3C, _("Libre"), v, false, NULL, NULL);
    if (S.state == 1) {
        note(p, _("Contando lo que hay en la tarjeta…"));
    } else if (S.state == 2) {
        snprintf(v, sizeof v, _("%u archivos."), (unsigned)S.files);
        note(p, v);
    } else if (S.state < 0) {
        note(p, _("No se pudo recorrer la tarjeta."));
    }

    aos_sd_info_t si;
    if (aos_hal_sd_info(&si)) {
        g = group(p, _("LA TARJETA"));
        snprintf(v, sizeof v, "%s%s%s", si.kind ? si.kind : "?", si.fs && si.fs[0] ? " · " : "", si.fs ? si.fs : "");
        row(g, NULL, 0, _("Tipo"), v, false, NULL, NULL);
        if (si.name[0]) row(g, NULL, 0, _("Modelo"), si.name, false, NULL, NULL);
        fmt_size(v, sizeof v, si.capacity);
        row(g, NULL, 0, _("Capacidad"), v, false, NULL, NULL);
        if (si.freq_khz) {
            snprintf(v, sizeof v, _("%u MHz, %d bits"), (unsigned)(si.freq_khz / 1000), si.bus_width);
            row(g, NULL, 0, _("Bus"), v, false, NULL, NULL);
        }
        if (si.year) {
            snprintf(v, sizeof v, "%02d/%04d", si.month, si.year);
            row(g, NULL, 0, _("Fabricada"), v, false, NULL, NULL);
        }
    }
    g = group(p, NULL);
    action_row(g, _("Expulsar la tarjeta"), AOS_C_RED, eject_cb);
    note(p, _("Expulsala antes de sacarla: se cierran las otras apps, y las de la tarjeta no abren hasta que se monte de nuevo. Para copiar archivos desde la computadora, el modo Disco del USB."));
}

/* ---- Update ---- */

static void reboot_cb(lv_timer_t *t) { aos_hal_reboot(); }

static void rollback_cb(lv_event_t *e)
{
    if (!second_tap(e, _("Tocá otra vez para reiniciar con esa"))) return;
    if (!aos_hal_ota_boot_other()) {
        const char *err = aos_hal_ota_error();
        aos_ui_toast(err && err[0] ? err : _("La otra ranura no tiene una imagen entera"), 2500);
        return;
    }
    aos_ui_toast(_("Reiniciando con la versión anterior…"), 2000);
    lv_timer_t *t = lv_timer_create(reboot_cb, 1500, NULL);
    lv_timer_set_repeat_count(t, 1);
}

static const char *slot_state_text(const char *st)
{
    if (!strcmp(st, "valid"))     return _("anduvo: se puede volver");
    if (!strcmp(st, "new") || !strcmp(st, "undefined")) return _("sin probar");
    if (!strcmp(st, "pending"))   return _("a prueba");
    if (!strcmp(st, "invalid"))   return _("marcada como mala");
    if (!strcmp(st, "aborted"))   return _("a medio instalar");
    return st[0] ? st : "--";
}

/* The C6's firmware (aos_hal_net_coprocessor_update): the image waits on
 * the card, put there by the portal or tools/install_c6.sh. */
static void c6_path(char *out, size_t n)
{
    const char *root = aos_hal_path_sd_root();
    if (root) snprintf(out, n, "%s/firmware/c6.bin", root);
    else if (n) out[0] = 0;
}

static void c6_refresh(void)
{
    if (!U.c6_state) return;
    aos_c6_update_t u;
    aos_hal_net_coprocessor_status(&u);
    char v[96];
    switch (u.state) {
    case AOS_C6_SENDING:
        snprintf(v, sizeof v, _("mandando… %u %%"), (unsigned)(u.total ? (uint64_t)u.sent * 100 / u.total : 0));
        break;
    case AOS_C6_DONE: snprintf(v, sizeof v, "%s", _("listo: reiniciando")); break;
    case AOS_C6_FAILED:
        if (u.why) snprintf(v, sizeof v, "%s%s%s", _(u.why), u.err ? ": " : "", u.err ? u.err : "");
        else snprintf(v, sizeof v, "%s", u.error);
        break;
    default: v[0] = 0; break;
    }
    lv_label_set_text(U.c6_state, v);
}

static void c6_install_cb(lv_event_t *e)
{
    if (!second_tap(e, _("Tocá otra vez: sin Wi-Fi un minuto y reinicia"))) return;
    char path[96];
    c6_path(path, sizeof path);
    if (!aos_hal_net_coprocessor_update(path)) {
        aos_ui_toast(_("No se pudo empezar"), 1500);
        return;
    }
    c6_refresh();
}

static void build_update_c6(lv_obj_t *p)
{
    lv_obj_t *g = group(p, _("LA RADIO (ESP32-C6)"));
    const char *c6 = aos_hal_net_coprocessor_fw();
    row(g, NULL, 0, _("En el C6"), !c6[0] ? _("todavía no arrancó") : !strcmp(c6, "?") ? _("de fábrica (sin versión)") : c6,
        false, NULL, NULL);
    char path[96], ver[32];
    c6_path(path, sizeof path);
    if (!path[0] || !aos_hal_net_coprocessor_image(path, ver, sizeof ver)) {
        row(g, NULL, 0, _("En la tarjeta"), _("ninguna"), false, NULL, NULL);
        note(p, _("Una versión nueva del firmware del C6 se copia a /firmware/c6.bin de la tarjeta (portal o tools/install_c6.sh) y se instala desde acá."));
        return;
    }
    row(g, NULL, 0, _("En la tarjeta"), ver, false, NULL, NULL);
    aos_c6_update_t u;
    aos_hal_net_coprocessor_status(&u);
    U.c6_state = lv_obj_get_user_data(row(g, NULL, 0, _("Estado"), "", false, NULL, NULL));
    c6_refresh();
    if (u.state != AOS_C6_SENDING && u.state != AOS_C6_DONE)
        action_row(g, _("Instalar en el C6"), AOS_C_ACCENT, c6_install_cb);
    note(p, _("El C6 la escribe en su otra ranura y la revisa antes de cambiar. Mientras tanto no hay Wi-Fi, y al terminar la placa se reinicia."));
    /* esp_hosted 3 on the C6 cannot talk to a 2.x host (Espressif's
     * migration guide): another firmware on this board built on Arduino or
     * an older IDF component loses its Wi-Fi until the C6 goes back to 2.x,
     * which P4OS can still install. docs/C6.md, "Other firmware on the
     * board" (issue #2). */
    if (atoi(ver + (ver[0] == 'v' || ver[0] == 'V')) >= 3)
        note(p, _("Ojo si en esta placa usás otro firmware además de P4OS: esta versión es esp_hosted 3, y uno que traiga esp_hosted 2 (el Launcher, un sketch de Arduino, varias demos) no se entiende con ella y se queda sin Wi-Fi. Para volver, se instala desde acá un firmware 2.x del C6."));
}

/* The firmware the store's official catalogue offers for this board
 * (aos_store.h): found, downloaded, checked and written to the other slot
 * from here, and never without a tap. The restart is a tap too. */
static uint32_t fw_key(void)
{
    aos_store_fw_t fw;
    aos_store_status_t st;
    bool offered = aos_store_fw(&fw);
    aos_store_status(&st);
    uint32_t k = st.jobs_done * 16u + (offered ? 1u : 0u) + (fw.newer ? 2u : 0u) + (fw.ready ? 4u : 0u) +
                 (st.busy && !strcmp(st.job, "firmware") ? 8u : 0u);
    for (const char *c = fw.ver; *c; c++) k = k * 31u + (uint8_t)*c;
    return k;
}

static void fw_refresh(void)
{
    if (!U.fw_state) return;
    aos_store_fw_t fw;
    aos_store_status_t st;
    aos_store_fw(&fw);
    aos_store_status(&st);
    char v[160] = "";
    unsigned pct = st.total ? (unsigned)((uint64_t)st.got * 100 / st.total) : 0;
    if (st.busy && !strcmp(st.job, "firmware")) {
        if (!strcmp(st.step, "writing")) snprintf(v, sizeof v, _("escribiendo la otra ranura… %u %%"), pct);
        else snprintf(v, sizeof v, _("bajando… %u %%"), pct);
    } else if (fw.ready) snprintf(v, sizeof v, "%s", _("lista: arranca al reiniciar"));
    else if (st.busy && !strcmp(st.job, "refresh")) snprintf(v, sizeof v, "%s", _("buscando…"));
    else if (!strcmp(st.last_job, "firmware") && !st.last_ok) {
        switch (st.last_kind) {
        case AOS_STORE_E_NETWORK:    snprintf(v, sizeof v, "%s", _("no se pudo bajar: revisá la red")); break;
        case AOS_STORE_E_NOT_THERE:  snprintf(v, sizeof v, "%s", _("no está en el servidor")); break;
        case AOS_STORE_E_CLOCK:      snprintf(v, sizeof v, "%s", _("la placa todavía no tiene la hora de la red")); break;
        case AOS_STORE_E_CARD:       snprintf(v, sizeof v, "%s", _("no se pudo escribir en la tarjeta")); break;
        case AOS_STORE_E_PACKAGE:    snprintf(v, sizeof v, "%s", _("la imagen no es la publicada: no se escribió nada")); break;
        case AOS_STORE_E_FLASH:      snprintf(v, sizeof v, "%s", _("no se pudo escribir la otra ranura")); break;
        case AOS_STORE_E_CANCELLED:  snprintf(v, sizeof v, "%s", _("cancelada")); break;
        case AOS_STORE_E_UP_TO_DATE: snprintf(v, sizeof v, "%s", _("ya es la que corre")); break;
        default:                     snprintf(v, sizeof v, "%s", _("no se pudo")); break;
        }
    }
    lv_label_set_text(U.fw_state, v);
}

static void fw_check_cb(lv_event_t *e)
{
    (void)e;
    if (aos_hal_net_state() != AOS_NET_CONNECTED) { aos_ui_toast(_("Sin red"), 2000); return; }
    aos_store_refresh();
}

static void fw_install_cb(lv_event_t *e)
{
    (void)e;
    if (!aos_store_fw_install()) aos_ui_toast(_("Hay demasiadas cosas en cola"), 2500);
}

static void fw_cancel_cb(lv_event_t *e) { (void)e; aos_store_cancel(); }

static void fw_restart_cb(lv_event_t *e)
{
    if (!second_tap(e, _("Tocá otra vez para reiniciar"))) return;
    aos_ui_toast(_("Reiniciando con la versión nueva…"), 2000);
    lv_timer_t *t = lv_timer_create(reboot_cb, 1500, NULL);
    lv_timer_set_repeat_count(t, 1);
}

static void build_update_github(lv_obj_t *p)
{
    aos_store_fw_t fw;
    aos_store_status_t st;
    bool offered = aos_store_fw(&fw);
    aos_store_status(&st);
    bool mine = st.busy && !strcmp(st.job, "firmware");
    U.fw_shown = fw_key();
    lv_obj_t *g = group(p, _("DESDE GITHUB"));
    char v[80];
    static char label[64];
    if (!offered) snprintf(v, sizeof v, "%s", st.apps ? _("ninguna para esta placa") : _("todavía sin catálogo"));
    else if (!fw.newer) snprintf(v, sizeof v, "%s", _("ninguna: está al día"));
    else snprintf(v, sizeof v, "%s  ·  %.1f MB", fw.ver, fw.size / 1e6);
    row(g, NULL, 0, _("Versión nueva"), v, false, NULL, NULL);
    U.fw_state = lv_obj_get_user_data(row(g, NULL, 0, _("Estado"), "", false, NULL, NULL));
    fw_refresh();
    if (fw.ready) action_row(g, _("Reiniciar ahora"), AOS_C_ACCENT, fw_restart_cb);
    else if (mine) action_row(g, _("Cancelar"), AOS_C_RED, fw_cancel_cb);
    else {
        if (offered && fw.newer) {
            snprintf(label, sizeof label, _("Bajar e instalar %s"), fw.ver);
            action_row(g, label, AOS_C_ACCENT, fw_install_cb);
        }
        action_row(g, _("Buscar actualizaciones"), AOS_C_ACCENT, fw_check_cb);
    }
    note(p, _("La placa la baja de la última versión publicada, la revisa entera antes de escribir nada y la deja en la otra ranura. No se reinicia sola."));
}

static void build_update(lv_obj_t *p)
{
    aos_ota_info_t o;
    bool ok = aos_hal_ota_info(&o);
    build_update_github(p);
    lv_obj_t *g = group(p, _("LA QUE CORRE"));
    row(g, NULL, 0, _("Versión"), aos_hal_firmware_version(), false, NULL, NULL);
    if (ok && o.built[0]) row(g, NULL, 0, _("Compilada"), o.built, false, NULL, NULL);
    if (ok && o.slot[0]) row(g, NULL, 0, _("Ranura"), o.slot, false, NULL, NULL);
    if (ok) row(g, NULL, 0, _("Estado"), o.trial ? _("a prueba") : _("confirmada"), false, NULL, NULL);

    g = group(p, _("LA ANTERIOR"));
    if (!ok) {
        row(g, NULL, 0, _("No se pudo leer la otra ranura"), NULL, false, NULL, NULL);
    } else if (!o.other_version[0]) {
        row(g, NULL, 0, _("Ranura"), o.other_slot[0] ? o.other_slot : "--", false, NULL, NULL);
        row(g, NULL, 0, _("Imagen"), _("ninguna"), false, NULL, NULL);
    } else {
        row(g, NULL, 0, _("Versión"), o.other_version, false, NULL, NULL);
        row(g, NULL, 0, _("Compilada"), o.other_built, false, NULL, NULL);
        row(g, NULL, 0, _("Ranura"), o.other_slot, false, NULL, NULL);
        row(g, NULL, 0, _("Estado"), slot_state_text(o.other_state), false, NULL, NULL);
        if (strcmp(o.other_state, "invalid") && strcmp(o.other_state, "aborted"))
            action_row(g, _("Volver a esta versión"), AOS_C_ACCENT, rollback_cb);
    }
    note(p, _("Las versiones nuevas llegan desde GitHub, por el portal (Firmware) o con tools/ota.sh, y se escriben en la otra ranura. Arrancan a prueba: si la placa se reinicia antes de confirmarla, a los 30 s, vuelve sola a la anterior."));

    build_update_c6(p);
}

/* ---- Backup (components/aos_backup, docs/plan/RESPALDO.md) ---- */

#define BK_SHOWN 6
/* PSRAM: the list the page was drawn with, and a passphrase between its two
 * sheets (docs/MEMORY.md). Nothing here is touched from an interrupt. */
AOS_BSS_PSRAM static aos_backup_info_t s_bk[BK_SHOWN];
static int s_bk_n;
AOS_BSS_PSRAM static char s_bk_pass[64];
AOS_BSS_PSRAM static char s_bk_name[AOS_BACKUP_NAME_MAX];
AOS_BSS_PSRAM static aos_backup_folder_t s_bk_dirs[AOS_BACKUP_FOLDERS_MAX];
static int s_bk_ndirs;
static uint32_t s_bk_rev;       /* one more for what this page changes without a job: it is drawn again */

static uint32_t bk_key(void)
{
    aos_backup_status_t st;
    aos_backup_status(&st);
    return (st.jobs_done << 8) ^ (s_bk_rev << 20) ^ ((st.busy ? 1u : 0u) + (st.restart ? 2u : 0u) + (aos_hal_path_sd_root() ? 4u : 0u) +
                                                       (aos_backup_auto_sealed() ? 8u : 0u) + (aos_backup_drive() ? 16u : 0u));
}

/* What the job in hand, or the last one, says: for the Status row at the
 * top of the page, and for the toast that says how a job of the bottom of
 * the page ended, where that row is out of sight. */
static void bk_status_text(const aos_backup_status_t *stp, char *v, size_t vn)
{
    aos_backup_status_t st = *stp;
    v[0] = 0;
    bool drive_job = !strcmp(st.busy ? st.job : st.last_job, "to_drive") || !strcmp(st.busy ? st.job : st.last_job, "from_drive");
    const char *lj = st.busy ? st.job : st.last_job;
    bool look_job = !strcmp(lj, "look"), send_job = !strcmp(lj, "send");
    if (st.busy && (look_job || send_job)) snprintf(v, vn, "%s", _("conectando con el servidor…"));
    else if (st.busy && drive_job) snprintf(v, vn, _("copiando: %u archivos, %u KB"), (unsigned)st.files, (unsigned)st.kbytes);
    else if (st.busy) snprintf(v, vn, "%s", !strcmp(st.job, "restore") ? _("restaurando…") :
                                                    !strcmp(st.job, "key") ? _("preparando la clave…") : _("respaldando…"));
    else if (!aos_hal_path_sd_root()) snprintf(v, vn, "%s", _("no hay tarjeta"));
    else if (!st.last_job[0]) v[0] = 0;
    else if (st.last_ok && !strcmp(st.last_job, "restore")) snprintf(v, vn, _("restaurado: %d ajustes"), st.written);
    else if (st.last_ok && drive_job) snprintf(v, vn, _("copiados: %u archivos, %u KB"), (unsigned)st.files, (unsigned)st.kbytes);
    else if (st.last_ok && look_job) snprintf(v, vn, "%s", _("el servidor contestó y deja entrar a la placa"));
    else if (st.last_ok && send_job) snprintf(v, vn, "%s", _("enviado al servidor"));
    else if (st.last_ok) snprintf(v, vn, "%s", _("hecho"));
    else {
        switch (st.last_kind) {
        case AOS_BACKUP_E_CARD:       snprintf(v, vn, "%s", _("no se pudo escribir en la tarjeta")); break;
        case AOS_BACKUP_E_NOT_FOUND:  snprintf(v, vn, "%s", _("ese respaldo no está")); break;
        case AOS_BACKUP_E_NOT_ONE:    snprintf(v, vn, "%s", _("no es un respaldo, o está dañado")); break;
        case AOS_BACKUP_E_PASSPHRASE: snprintf(v, vn, "%s", _("esa no es su frase")); break;
        case AOS_BACKUP_E_NEWER:      snprintf(v, vn, "%s", _("es de un P4OS más nuevo")); break;
        case AOS_BACKUP_E_MEMORY:     snprintf(v, vn, "%s", _("no alcanzó la memoria")); break;
        case AOS_BACKUP_E_DRIVE:      snprintf(v, vn, "%s", _("no hay pendrive, o no se pudo escribir en él")); break;
        case AOS_BACKUP_E_SETUP:      snprintf(v, vn, "%s", _("falta el servidor, aceptar su clave o la frase de las copias")); break;
        case AOS_BACKUP_E_SERVER:     snprintf(v, vn, "%s", _("el servidor no contesta, o dijo que no")); break;
        case AOS_BACKUP_E_HOSTKEY:    snprintf(v, vn, "%s", _("el servidor muestra otra clave: no se mandó nada")); break;
        case AOS_BACKUP_E_LOGIN:      snprintf(v, vn, "%s", _("el servidor no deja entrar la clave de la placa")); break;
        default:                      snprintf(v, vn, "%s", _("no se pudo")); break;
        }
    }
}

static void bk_refresh(void)
{
    if (!U.bk_state) return;
    aos_backup_status_t st;
    char v[160];
    aos_backup_status(&st);
    bk_status_text(&st, v, sizeof v);
    lv_label_set_text(U.bk_state, v);
}

/* The pendrive's and the server's rows are a screen or two below the Status
 * row: when one of their jobs ends, a toast says how. Not for the ones the
 * page was opened after. */
static uint32_t s_bk_told = UINT32_MAX;
static void bk_tell(bool on_page)
{
    aos_backup_status_t st;
    if (!on_page) { s_bk_told = UINT32_MAX; return; }
    aos_backup_status(&st);
    if (s_bk_told == UINT32_MAX) { s_bk_told = st.jobs_done; return; }
    if (st.jobs_done == s_bk_told) return;
    s_bk_told = st.jobs_done;
    if (strcmp(st.last_job, "look") && strcmp(st.last_job, "send") && strcmp(st.last_job, "to_drive") && strcmp(st.last_job, "from_drive")) return;
    char v[160];
    bk_status_text(&st, v, sizeof v);
    if (v[0]) aos_ui_toast(v, 4000);
}

static void bk_make_cb(lv_event_t *e)
{
    (void)e;
    if (!aos_backup_make(NULL)) aos_ui_toast(_("Ya hay un respaldo en curso"), 2000);
}

/* A passphrase is typed twice: nobody can read a sealed backup back to
 * check it, and a slip of the finger would lock it for good. */
static void bk_pass2_done(const char *text)
{
    bool same = !strcmp(text, s_bk_pass);
    if (!same) aos_ui_toast(_("No son la misma frase"), 2500);
    else if (!aos_backup_make(s_bk_pass)) aos_ui_toast(_("Ya hay un respaldo en curso"), 2000);
    memset(s_bk_pass, 0, sizeof s_bk_pass);
}

static void bk_pass1_done(const char *text)
{
    if (strlen(text) < 6) { aos_ui_toast(_("Una frase de seis letras o más"), 2500); return; }
    snprintf(s_bk_pass, sizeof s_bk_pass, "%.63s", text);
    s_kb_secret = true;
    kb_open(_("La misma frase, otra vez"), "", 63, _("Respaldar"), bk_pass2_done);
}

static void bk_make_sealed_cb(lv_event_t *e)
{
    (void)e;
    s_kb_secret = true;
    kb_open(_("Una frase para cifrarlo"), "", 63, _("Seguir"), bk_pass1_done);
}

static void bk_unlock_done(const char *text)
{
    if (!aos_backup_restore(s_bk_name, text)) aos_ui_toast(_("Ya hay un respaldo en curso"), 2000);
}

static void bk_restore_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    if (i < 0 || i >= s_bk_n) return;
    if (!second_tap(e, _("Tocá otra vez: pisa los ajustes de ahora"))) return;
    snprintf(s_bk_name, sizeof s_bk_name, "%s", s_bk[i].name);
    if (s_bk[i].sealed) {
        s_kb_secret = true;
        kb_open(_("La frase de este respaldo"), "", 63, _("Restaurar"), bk_unlock_done);
    } else if (!aos_backup_restore(s_bk_name, NULL)) aos_ui_toast(_("Ya hay un respaldo en curso"), 2000);
}

static void bk_restart_cb(lv_event_t *e)
{
    if (!second_tap(e, _("Tocá otra vez para reiniciar"))) return;
    aos_ui_toast(_("Reiniciando…"), 2000);
    lv_timer_t *t = lv_timer_create(reboot_cb, 1500, NULL);
    lv_timer_set_repeat_count(t, 1);
}

/* The copies the board makes by itself: one a day when something changed,
 * and one before a firmware. A passphrase for them is typed twice here, at
 * the board, and only its key is kept. */
static void bk_auto_cb(lv_event_t *e)
{
    aos_backup_auto_set(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}

static void bk_auto_pass2_done(const char *text)
{
    bool same = !strcmp(text, s_bk_pass);
    if (!same) aos_ui_toast(_("No son la misma frase"), 2500);
    else if (!aos_backup_auto_passphrase(s_bk_pass)) aos_ui_toast(_("Ya hay un respaldo en curso"), 2000);
    memset(s_bk_pass, 0, sizeof s_bk_pass);
}

static void bk_auto_pass1_done(const char *text)
{
    if (strlen(text) < 6) { aos_ui_toast(_("Una frase de seis letras o más"), 2500); return; }
    snprintf(s_bk_pass, sizeof s_bk_pass, "%.63s", text);
    s_kb_secret = true;
    kb_open(_("La misma frase, otra vez"), "", 63, _("Cifrar"), bk_auto_pass2_done);
}

static void bk_auto_seal_cb(lv_event_t *e)
{
    if (aos_backup_auto_sealed()) {
        if (!second_tap(e, _("Tocá otra vez: las copias vuelven a ir sin contraseñas"))) return;
        aos_backup_auto_passphrase(NULL);      /* the page is drawn again by its tick: bk_key() changed */
        return;
    }
    s_kb_secret = true;
    kb_open(_("Una frase para las copias automáticas"), "", 63, _("Seguir"), bk_auto_pass1_done);
}

/* A pendrive on the USB host: the backups and the chosen folders of the
 * card to it, file by file, and back onto a new card. */
static void bk_to_drive_cb(lv_event_t *e)
{
    (void)e;
    if (!aos_backup_to_drive()) aos_ui_toast(_("Ya hay un respaldo en curso"), 2000);
}

static void bk_from_drive_cb(lv_event_t *e)
{
    if (!second_tap(e, _("Tocá otra vez: copia a la tarjeta lo que hay en el pendrive"))) return;
    if (!aos_backup_from_drive()) aos_ui_toast(_("Ya hay un respaldo en curso"), 2000);
}

static void bk_stop_cb(lv_event_t *e) { (void)e; aos_backup_cancel(); }

static void bk_dir_cb(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_target(e);
    int i = (int)(intptr_t)lv_obj_get_user_data(sw);
    if (i >= 0 && i < s_bk_ndirs) aos_backup_folder_set(s_bk_dirs[i].name, lv_obj_has_state(sw, LV_STATE_CHECKED));
}

/* A server of the person's own, by SFTP: where it is, a look at who answers
 * there, its key accepted here and nowhere else, and the week's copy. */
static void bk_srv_target_done(const char *text)
{
    /* "user@server" or "user@server:port" */
    char user[40] = "", host[96] = "";
    int port = 22;
    const char *at = strchr(text, '@');
    if (!at || at == text || !at[1] || (size_t)(at - text) >= sizeof user) { aos_ui_toast(_("Como usuario@servidor"), 2500); return; }
    memcpy(user, text, (size_t)(at - text));
    snprintf(host, sizeof host, "%.95s", at + 1);
    char *colon = strrchr(host, ':');
    if (colon) { *colon = 0; port = atoi(colon + 1); }
    aos_backup_server_t sv;
    aos_backup_server_get(&sv);
    aos_backup_server_set(host, port, user, sv.dir);
    s_bk_rev++;
}

static void bk_srv_target_cb(lv_event_t *e)
{
    (void)e;
    aos_backup_server_t sv;
    char now[160] = "";
    aos_backup_server_get(&sv);
    if (sv.host[0] && sv.port != 22) snprintf(now, sizeof now, "%s@%s:%d", sv.user, sv.host, sv.port);
    else if (sv.host[0]) snprintf(now, sizeof now, "%s@%s", sv.user, sv.host);
    kb_open(_("usuario@servidor, o usuario@servidor:puerto"), now, 140, _("Guardar"), bk_srv_target_done);
}

static void bk_srv_dir_done(const char *text)
{
    aos_backup_server_t sv;
    aos_backup_server_get(&sv);
    aos_backup_server_set(sv.host, sv.port, sv.user, text);
    s_bk_rev++;
}

static void bk_srv_dir_cb(lv_event_t *e)
{
    (void)e;
    aos_backup_server_t sv;
    aos_backup_server_get(&sv);
    kb_open(_("La carpeta del servidor"), sv.dir, 90, _("Guardar"), bk_srv_dir_done);
}

static void bk_srv_look_cb(lv_event_t *e)
{
    (void)e;
    if (!aos_backup_server_look()) aos_ui_toast(_("Ya hay un respaldo en curso"), 2000);
    else aos_ui_toast(_("Conectando con el servidor…"), 2000);
}

static void bk_srv_trust_cb(lv_event_t *e)
{
    if (!second_tap(e, _("Tocá otra vez si es la clave de tu servidor"))) return;
    aos_backup_server_trust();
    s_bk_rev++;
}

static void bk_srv_key_new_cb(lv_event_t *e)
{
    if (!second_tap(e, _("Tocá otra vez: los servidores que conocían la clave anterior dejan de dejarla entrar"))) return;
    aos_ui_toast(aos_backup_server_key_new() ? _("Clave nueva: su línea está en el portal, Respaldo") : _("No se pudo"), 3500);
    s_bk_rev++;
}

static void bk_srv_on_cb(lv_event_t *e)
{
    aos_backup_server_on(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}

static void bk_srv_send_cb(lv_event_t *e)
{
    (void)e;
    /* only sealed backups leave the board, and there are none without a
     * passphrase: said here, before a job that could only say no */
    if (!aos_backup_auto_sealed()) {
        aos_ui_toast(_("Primero elegí una frase para las copias: más arriba, «Cifrarlas con una frase…». Sin frase no sube nada."), 5000);
        return;
    }
    if (!aos_backup_server_send()) aos_ui_toast(_("Ya hay un respaldo en curso"), 2000);
    else aos_ui_toast(_("Conectando con el servidor…"), 2000);
}

/* The apps the restored backup lists and the card lacks: asked of the
 * Tienda, each with the extras it had. */
static void bk_apps_cb(lv_event_t *e)
{
    (void)e;
    aos_backup_status_t st;
    aos_backup_status(&st);
    aos_backup_app_t *apps = big_calloc(sizeof *apps * 96);
    int n = apps ? aos_backup_missing_apps(st.name, apps, 96) : 0, asked = 0;
    for (int i = 0; i < n; i++) asked += aos_store_install(apps[i].file, apps[i].packs[0] ? apps[i].packs : "need");
    free(apps);
    char msg[80];
    snprintf(msg, sizeof msg, _("Pedidas a la Tienda: %d"), asked);
    aos_ui_toast(msg, 2500);
    aos_ui_open("aos.store");
}

static void build_backup(lv_obj_t *p)
{
    aos_backup_status_t st;
    aos_backup_status(&st);
    U.bk_shown = bk_key();
    bool card = aos_hal_path_sd_root() != NULL;

    lv_obj_t *g = group(p, _("RESPALDAR"));
    U.bk_state = lv_obj_get_user_data(row(g, NULL, 0, _("Estado"), "", false, NULL, NULL));
    bk_refresh();
    if (card && !st.busy) {
        action_row(g, _("Respaldar ahora"), AOS_C_ACCENT, bk_make_cb);
        action_row(g, _("Respaldar todo, cifrado…"), AOS_C_ACCENT, bk_make_sealed_cb);
    }
    note(p, _("Guarda en la tarjeta los ajustes de la placa y de sus apps, la lista de apps y el orden del inicio. Sin frase no lleva lo que parece una contraseña o una clave. Cifrado lleva todo, y sin su frase no se puede abrir."));

    if (st.restart && !st.busy) {
        g = group(p, _("DESPUÉS DE RESTAURAR"));
        action_row(g, _("Reiniciar ahora"), AOS_C_ACCENT, bk_restart_cb);
        aos_backup_app_t *apps = big_calloc(sizeof *apps * 96);
        int n = apps ? aos_backup_missing_apps(st.name, apps, 96) : 0;
        free(apps);
        if (n > 0) {
            static char label[72];
            snprintf(label, sizeof label, _("Pedir a la Tienda las %d apps que faltan"), n);
            action_row(g, label, AOS_C_ACCENT, bk_apps_cb);
        }
        note(p, _("La mayoría de los ajustes vale recién después de reiniciar."));
    }

    g = group(p, _("COPIAS AUTOMÁTICAS"));
    row_switch(g, NULL, 0, _("Una copia por día"), aos_backup_auto_on(), bk_auto_cb);
    if (!st.busy)
        action_row(g, aos_backup_auto_sealed() ? _("Sacarles la frase") : _("Cifrarlas con una frase…"), AOS_C_ACCENT, bk_auto_seal_cb);
    note(p, aos_backup_auto_sealed()
            ? _("Si algo cambió, la placa guarda una copia por día en la tarjeta, y otra antes de instalar un firmware. Quedan las cinco últimas. Van cifradas con tu frase y llevan todo.")
            : _("Si algo cambió, la placa guarda una copia por día en la tarjeta, y otra antes de instalar un firmware. Quedan las cinco últimas. Sin frase no llevan contraseñas; con una frase llevan todo, cifrado."));

    s_bk_n = card ? aos_backup_list(s_bk, BK_SHOWN) : 0;
    g = group(p, _("EN LA TARJETA"));
    if (!s_bk_n) row(g, NULL, 0, card ? _("Todavía no hay ninguno") : _("No hay tarjeta"), NULL, false, NULL, NULL);
    for (int i = 0; i < s_bk_n && !st.busy; i++) {
        char when[40] = "", label[96];
        time_t t = (time_t)s_bk[i].made;
        struct tm tm;
        if (t && localtime_r(&t, &tm)) strftime(when, sizeof when, "%d/%m/%Y %H:%M", &tm);
        snprintf(label, sizeof label, "%s%s%s", when[0] ? when : _("sin fecha"), s_bk[i].sealed ? _("  ·  cifrado") : "",
                 s_bk[i].why == AOS_BACKUP_BEFORE_RESTORE ? _("  ·  de antes de restaurar") :
                 s_bk[i].why == AOS_BACKUP_DAILY ? _("  ·  del día") :
                 s_bk[i].why == AOS_BACKUP_BEFORE_FW ? _("  ·  de antes de actualizar") : "");
        lv_obj_t *r = action_row(g, label, AOS_C_TEXT, bk_restore_cb);
        lv_obj_set_user_data(r, (void *)(intptr_t)i);
    }
    note(p, _("Tocar uno lo restaura: escribe sus ajustes sobre los de ahora, y lo que hay queda antes en un respaldo propio. Para guardarlo en una computadora o traer uno: el portal, Respaldo."));

    if (card && aos_backup_drive()) {
        bool copying = st.busy && (!strcmp(st.job, "to_drive") || !strcmp(st.job, "from_drive"));
        g = group(p, _("PENDRIVE"));
        if (copying) action_row(g, _("Detener la copia"), AOS_C_RED, bk_stop_cb);
        else if (!st.busy) {
            action_row(g, _("Copiar al pendrive"), AOS_C_ACCENT, bk_to_drive_cb);
            action_row(g, _("Traer del pendrive"), AOS_C_ACCENT, bk_from_drive_cb);
        }
        note(p, _("Al pendrive van los respaldos y las carpetas elegidas de la tarjeta, en p4os-backup; lo que ya está no se copia de nuevo. Traer los pone en una tarjeta nueva, sin pisar un archivo más nuevo."));
        s_bk_ndirs = st.busy ? 0 : aos_backup_folders(s_bk_dirs, AOS_BACKUP_FOLDERS_MAX);
        if (s_bk_ndirs) g = group(p, _("CARPETAS QUE VAN AL PENDRIVE"));
        for (int i = 0; i < s_bk_ndirs; i++) {
            lv_obj_t *r = row_switch(g, NULL, 0, s_bk_dirs[i].name, s_bk_dirs[i].on, bk_dir_cb);
            lv_obj_set_user_data(lv_obj_get_child(r, -1), (void *)(intptr_t)i);
        }
    } else note(p, _("Con un pendrive en el host USB (Ajustes, USB) aparece acá la copia de los respaldos y de las carpetas de la tarjeta."));

    /* a server of the person's own */
    aos_backup_server_t sv;
    AOS_BSS_PSRAM static char target[160], seen_fp[80], line[200];      /* PSRAM: a page's texts (docs/MEMORY.md) */
    bool seen_in = false;
    aos_backup_server_get(&sv);
    if (sv.host[0] && sv.port != 22) snprintf(target, sizeof target, "%s@%s:%d", sv.user, sv.host, sv.port);
    else if (sv.host[0]) snprintf(target, sizeof target, "%s@%s", sv.user, sv.host);
    else snprintf(target, sizeof target, "%s", _("sin elegir"));
    g = group(p, _("SERVIDOR PROPIO (SFTP)"));
    row(g, NULL, 0, _("Servidor"), target, true, bk_srv_target_cb, NULL);
    row(g, NULL, 0, _("Carpeta"), sv.dir, true, bk_srv_dir_cb, NULL);
    if (sv.host[0] && !st.busy) action_row(g, _("Probar la conexión"), AOS_C_ACCENT, bk_srv_look_cb);
    bool seen = aos_backup_server_seen(seen_fp, sizeof seen_fp, &seen_in);
    if (seen && (!sv.pinned || strcmp(seen_fp, sv.fp))) {
        snprintf(line, sizeof line, _("El servidor muestra %s"), seen_fp);
        note(p, line);
        g = group(p, NULL);
        action_row(g, _("Aceptar esta clave"), AOS_C_GREEN, bk_srv_trust_cb);
        if (!seen_in) note(p, _("Todavía no deja entrar a la placa: falta su clave en el authorized_keys del servidor. Está en el portal, Respaldo."));
    } else if (sv.pinned) {
        snprintf(line, sizeof line, _("Clave aceptada: %s"), sv.fp);
        note(p, line);
        g = group(p, NULL);
        row_switch(g, NULL, 0, _("Una copia por semana"), sv.on, bk_srv_on_cb);
        if (!st.busy) action_row(g, _("Subir ahora"), AOS_C_ACCENT, bk_srv_send_cb);
        if (!aos_backup_auto_sealed()) {
            lv_obj_t *w = aos_label(p, _("Falta la frase de las copias automáticas (más arriba, «Cifrarlas con una frase…»): hasta que la elijas no sube nada."), aos_font_caption, AOS_C_ORANGE);
            lv_obj_set_width(w, lv_pct(100));
            lv_label_set_long_mode(w, LV_LABEL_LONG_MODE_WRAP);
            lv_obj_set_style_pad_hor(w, 24, 0);
        }
    }
    note(p, _("A un NAS o una computadora con SSH van los respaldos cifrados, y sólo esos: hace falta la frase de las copias automáticas. La placa entra con su clave, sin contraseña: la línea para el authorized_keys del servidor está en el portal, Respaldo. Un servidor que muestre otra clave que la aceptada acá no recibe nada."));

    g = group(p, _("LA CLAVE DE LA PLACA"));
    action_row(g, _("Hacer una clave nueva"), AOS_C_RED, bk_srv_key_new_cb);
    note(p, _("Es la clave con que la placa entra a otros equipos por SSH, desde acá y desde la app SSH. Una nueva reemplaza a la anterior, que deja de servir: hay que poner la línea nueva en cada servidor."));
}

/* ---- Diagnostics ---- */

static const char *reset_text(const char *k)
{
    if (!k) return "--";
    if (!strcmp(k, "power-on"))   return _("al encender");
    if (!strcmp(k, "software"))   return _("por software");
    if (!strcmp(k, "panic"))      return _("por un error (pánico)");
    if (!strcmp(k, "int-wdt"))    return _("watchdog de interrupciones");
    if (!strcmp(k, "task-wdt"))   return _("watchdog de tareas");
    if (!strcmp(k, "wdt"))        return _("watchdog");
    if (!strcmp(k, "brownout"))   return _("caída de tensión");
    if (!strcmp(k, "deep-sleep")) return _("al salir del sueño profundo");
    if (!strcmp(k, "external"))   return _("botón de reset");
    if (!strcmp(k, "usb"))        return _("por el USB");
    if (!strcmp(k, "jtag"))       return _("por JTAG");
    if (!strcmp(k, "efuse"))      return _("error de eFuse");
    if (!strcmp(k, "pwr-glitch")) return _("pico en la alimentación");
    if (!strcmp(k, "cpu-lockup")) return _("CPU trabada");
    return _("desconocido");
}

static void diag_refresh(void)
{
    char v[48];
    aos_sys_stats_t ss;
    if (aos_hal_sys_stats(&ss)) {
        if (U.dg_temp) {
            if (isnan(ss.chip_c)) snprintf(v, sizeof v, "--");
            else snprintf(v, sizeof v, "%.1f °C", ss.chip_c);
            lv_label_set_text(U.dg_temp, v);
        }
        if (U.dg_cpu) {
            if (ss.cpu_load[0] < 0) snprintf(v, sizeof v, "--");
            else snprintf(v, sizeof v, "%d %%  ·  %d %%", ss.cpu_load[0], ss.cpu_load[1]);
            lv_label_set_text(U.dg_cpu, v);
        }
    }
    aos_sys_info_t si;
    if (aos_hal_sys_info(&si)) {
        if (U.dg_int) {
            snprintf(v, sizeof v, _("%u KB (mínimo %u)"), (unsigned)(si.mem[AOS_MEM_INTERNAL].free / 1024),
                     (unsigned)(si.mem[AOS_MEM_INTERNAL].min_free / 1024));
            lv_label_set_text(U.dg_int, v);
        }
    }
    uint32_t fi = 0, fp = 0;
    aos_hal_heap_info(&fi, &fp);
    if (U.dg_psram) {
        snprintf(v, sizeof v, "%.1f MB", fp / 1048576.0);
        lv_label_set_text(U.dg_psram, v);
    }
    if (U.dg_up) {
        uint64_t up = aos_hal_uptime_ms() / 1000;
        snprintf(v, sizeof v, "%llu h %02llu min", up / 3600, (up / 60) % 60);
        lv_label_set_text(U.dg_up, v);
    }
}

static void dump_erase_cb(lv_event_t *e)
{
    if (!second_tap(e, _("Tocá otra vez para borrarlo"))) return;
    aos_ui_toast(aos_hal_coredump_erase() ? _("Volcado borrado") : _("No se pudo borrar"), 1500);
    show(PG_DIAG);
}

static void monitor_cb(lv_event_t *e) { aos_ui_open("aos.sysmon"); }

static void build_diag(lv_obj_t *p)
{
    char v[64];
    lv_obj_t *g = group(p, _("AHORA"));
    U.dg_temp = lv_obj_get_user_data(row(g, AOS_SYM_THERMOMETER, 0xFF9F0A, _("Temperatura del chip"), "--", false, NULL, NULL));
    U.dg_cpu = lv_obj_get_user_data(row(g, AOS_SYM_CHIP, 0x0A84FF, _("CPU (núcleos 0 · 1)"), "--", false, NULL, NULL));
    U.dg_int = lv_obj_get_user_data(row(g, AOS_SYM_MEMORY, 0x5E5CE6, _("Interna libre"), "--", false, NULL, NULL));
    U.dg_psram = lv_obj_get_user_data(row(g, AOS_SYM_MEMORY, 0x5E5CE6, _("PSRAM libre"), "--", false, NULL, NULL));
    U.dg_up = lv_obj_get_user_data(row(g, AOS_SYM_TIMER_OUTLINE, 0x8E8E93, _("Encendida hace"), "--", false, NULL, NULL));
    diag_refresh();

    g = group(p, _("ESTE ARRANQUE"));
    aos_sys_info_t si;
    row(g, NULL, 0, _("Motivo del reinicio"), aos_hal_sys_info(&si) ? reset_text(si.reset_reason) : "--", false, NULL, NULL);
    row(g, NULL, 0, _("Modo seguro"), aos_ui_safe_mode() ? _("sí: sin las apps de la tarjeta") : _("no"), false, NULL, NULL);
    /* the hang watchdog's restarts in a row that led to this boot */
    int hang = aos_hal_hang_restarts();
    if (hang) snprintf(v, sizeof v, "%d", hang);
    else snprintf(v, sizeof v, "%s", _("ninguno"));
    row(g, NULL, 0, _("Reinicios por cuelgue"), v, false, NULL, NULL);
    if (aos_ui_safe_mode()) note(p, _("Se arrancó con BOOT apretado: sin las apps de la tarjeta y con los ajustes de pantalla de fábrica. Reiniciá para volver a la normalidad."));

    g = group(p, _("RADIO (ESP32-C6)"));
    const char *c6 = aos_hal_net_coprocessor_fw();
    row(g, NULL, 0, _("Firmware del C6"), !c6[0] ? _("todavía no arrancó") : !strcmp(c6, "?") ? _("no la informa (firmware viejo)") : c6,
        false, NULL, NULL);
    row(g, NULL, 0, _("Conexión"), "SDIO · esp_hosted", false, NULL, NULL);
    note(p, _("El Wi-Fi lo hace el ESP32-C6 de la placa; el P4 le habla por SDIO. Esta es la versión del firmware que corre en el C6."));

    g = group(p, _("ÚLTIMO CUELGUE"));
    aos_coredump_info_t ci;
    if (!aos_hal_coredump_info(&ci) || !ci.present) {
        row(g, NULL, 0, _("Volcado"), _("ninguno"), false, NULL, NULL);
    } else {
        row(g, NULL, 0, _("Volcado"), ci.valid ? _("guardado") : _("dañado"), false, NULL, NULL);
        if (ci.task[0]) row(g, NULL, 0, _("Tarea"), ci.task, false, NULL, NULL);
        fmt_size(v, sizeof v, ci.size);
        row(g, NULL, 0, _("Tamaño"), v, false, NULL, NULL);
        if (ci.elf_sha[0]) row(g, NULL, 0, _("Firmware (ELF)"), ci.elf_sha, false, NULL, NULL);
        action_row(g, _("Borrar el volcado"), AOS_C_RED, dump_erase_cb);
        note(p, _("El volcado se baja desde el portal (Firmware, Último cuelgue) o con tools/coredump.sh, y se lee con la ELF de esa compilación."));
    }

    g = group(p, NULL);
    row(g, AOS_SYM_CHART_LINE, 0x34C759, _("Abrir el Monitor"), NULL, true, monitor_cb, NULL);
}

/* ---- QR codes ---- */

/* A row of QR codes, centred, wrapping when the column is narrow. */
static lv_obj_t *qr_strip(lv_obj_t *p)
{
    lv_obj_t *box = lv_obj_create(p);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_gap(box, 28, 0);
    return box;
}

/* One code with its caption underneath. Dark on white with a quiet zone:
 * phones read that, not the inverse. */
static void qr_box(lv_obj_t *strip, const char *text, const char *caption)
{
    lv_obj_t *col = lv_obj_create(strip);
    lv_obj_remove_style_all(col);
    lv_obj_set_size(col, 300, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(col, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(col, 12, 0);
    lv_obj_t *card = lv_obj_create(col);
    lv_obj_remove_style_all(card);
    lv_obj_set_size(card, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(card, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, AOS_UI_RADIUS, 0);
    lv_obj_set_style_pad_all(card, 20, 0);
    lv_obj_t *qr = lv_qrcode_create(card);
    lv_qrcode_set_size(qr, 260);
    lv_qrcode_set_dark_color(qr, lv_color_black());
    lv_qrcode_set_light_color(qr, lv_color_white());
    lv_qrcode_update(qr, text, (uint32_t)strlen(text));
    lv_obj_t *t = aos_label(col, caption, aos_font_caption, AOS_C_DIM);
    lv_obj_set_width(t, lv_pct(100));
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
}

/* ---- Lock screen ---- */

/* Setting, changing or removing the code goes through the lock screen's
 * own pad (aos_lock.c), over everything: the current code first (not in
 * the BOOT button's safe mode, which is how a forgotten one is removed),
 * then the new one twice. */
static struct { int len; bool remove; char first[8]; } LF;
static void lf_cancel(void *ud);

static void lock_after_new2(void);
static bool lf_new2_cb(const char *pin, void *ud)
{
    (void)ud;
    if (strcmp(pin, LF.first)) {
        memset(LF.first, 0, sizeof LF.first);
        aos_ui_toast(_("No coinciden: empezá de nuevo"), 2000);
        lock_after_new2();
        return true;            /* this sheet closes; a fresh one opens */
    }
    aos_lock_pin_set(pin);
    memset(LF.first, 0, sizeof LF.first);
    aos_lock_cfg_t c;
    aos_lock_get_cfg(&c);
    if (!c.enabled) { c.enabled = true; aos_lock_set_cfg(&c); }
    aos_ui_toast(_("Código guardado"), 1500);
    show(PG_LOCK);
    return true;
}

static bool lf_new1_cb(const char *pin, void *ud)
{
    (void)ud;
    snprintf(LF.first, sizeof LF.first, "%s", pin);
    aos_lock_pad_open(lv_layer_top(), _("Repetí el código nuevo"), LF.len, lf_new2_cb, lf_cancel, NULL);
    return false;               /* the new sheet replaced this one: nothing to close */
}

static void lf_cancel(void *ud) { (void)ud; memset(LF.first, 0, sizeof LF.first); }

static void lock_after_new2(void)
{
    aos_lock_pad_open(lv_layer_top(), _("Elegí el código nuevo"), LF.len, lf_new1_cb, lf_cancel, NULL);
}

static void lf_after_current(void)
{
    if (LF.remove) {
        aos_lock_pin_set(NULL);
        aos_ui_toast(_("Sin código"), 1500);
        show(PG_LOCK);
        return;
    }
    lock_after_new2();
}

static bool lf_current_cb(const char *pin, void *ud)
{
    (void)ud;
    if (!aos_lock_pin_check(pin)) return false;
    aos_lock_pad_close();
    lf_after_current();
    return false;               /* closed above, and maybe a new sheet opened */
}

static void lock_code_start(int len, bool remove)
{
    LF.len = len;
    LF.remove = remove;
    memset(LF.first, 0, sizeof LF.first);
    if (aos_lock_pin_len() && !aos_ui_safe_mode())
        aos_lock_pad_open(lv_layer_top(), _("Ingresá el código actual"), aos_lock_pin_len(), lf_current_cb, lf_cancel, NULL);
    else
        lf_after_current();
}

static void lock_code_cb(lv_event_t *e)
{
    int len = (int)(intptr_t)lv_event_get_user_data(e);
    if (len == 0) { if (aos_lock_pin_len()) lock_code_start(0, true); return; }
    lock_code_start(len, false);
}

static void lock_change_cb(lv_event_t *e) { lock_code_start(aos_lock_pin_len(), false); }

static void lock_sw_cb(lv_event_t *e)
{
    aos_lock_cfg_t c;
    aos_lock_get_cfg(&c);
    c.enabled = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    aos_lock_set_cfg(&c);
    show(PG_LOCK);
}

static void lock_after_cb(lv_event_t *e)
{
    aos_lock_cfg_t c;
    aos_lock_get_cfg(&c);
    c.after_s = (uint32_t)(uintptr_t)lv_event_get_user_data(e);
    aos_lock_set_cfg(&c);
    show(PG_LOCK);
}

/* the clock: user data is the field (high byte) and its value */
static void lock_clock_cb(lv_event_t *e)
{
    int v = (int)(intptr_t)lv_event_get_user_data(e);
    aos_lock_cfg_t c;
    aos_lock_get_cfg(&c);
    if (v >> 8 == 0) c.clock_size = (uint8_t)(v & 0xFF);
    else if (v >> 8 == 1) c.clock_pos = (uint8_t)(v & 0xFF);
    else c.clock_color = (uint8_t)(v & 0xFF);
    aos_lock_set_cfg(&c);
    show(PG_LOCK);
}

static void lock_notifs_cb(lv_event_t *e)
{
    aos_lock_cfg_t c;
    aos_lock_get_cfg(&c);
    c.show_notifs = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    aos_lock_set_cfg(&c);
}

static void lock_music_cb(lv_event_t *e)
{
    aos_lock_cfg_t c;
    aos_lock_get_cfg(&c);
    c.show_music = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    aos_lock_set_cfg(&c);
}

static void lock_hide_cb(lv_event_t *e)
{
    aos_lock_cfg_t c;
    aos_lock_get_cfg(&c);
    c.hide_content = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    aos_lock_set_cfg(&c);
}

static void lock_now_cb(lv_event_t *e) { aos_lock_now(); }

/* a widget on or off; its index in the switch's user data */
static void lock_widget_cb(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_target(e);
    const char *id;
    if (!aos_lock_widget_at((int)(intptr_t)lv_obj_get_user_data(sw), &id, NULL, NULL)) return;
    bool on = lv_obj_has_state(sw, LV_STATE_CHECKED);
    if (!aos_lock_widget_set(id, on)) {
        lv_obj_remove_state(sw, LV_STATE_CHECKED);
        aos_ui_toast(_("Hasta tres widgets a la vez"), 1800);
    }
}

static void build_lock(lv_obj_t *p)
{
    aos_lock_cfg_t c;
    aos_lock_get_cfg(&c);
    int len = aos_lock_pin_len();
    lv_obj_t *g = group(p, NULL);
    row_switch(g, AOS_SYM_LOCK, 0x30B0C7, _("Pantalla de bloqueo"), c.enabled, lock_sw_cb);
    note(p, _("La hora, los mensajes y la música sobre el fondo de pantalla; deslizá hacia arriba para entrar. Aparece al arrancar y cuando la pantalla estuvo apagada el tiempo que elijas."));
    if (!c.enabled) return;

    g = group(p, _("BLOQUEAR"));
    static const uint32_t AFTER[] = { 0, 60, 300, 900, 3600 };
    static const char *const AFTER_N[] = { N_("Al apagarse la pantalla"), N_("1 minuto después"), N_("5 minutos después"),
                                           N_("15 minutos después"), N_("1 hora después") };
    for (size_t i = 0; i < sizeof AFTER / sizeof AFTER[0]; i++)
        row(g, NULL, 0, _(AFTER_N[i]), c.after_s == AFTER[i] ? AOS_SYM_CHECK : NULL, false, lock_after_cb,
            (void *)(uintptr_t)AFTER[i]);
    note(p, _("Cuánto tiempo apagada antes de bloquearse. Cuándo se apaga la pantalla se elige en Pantalla."));

    g = group(p, _("CÓDIGO"));
    row(g, NULL, 0, _("Sin código"), len == 0 ? AOS_SYM_CHECK : NULL, false, lock_code_cb, (void *)(intptr_t)0);
    row(g, NULL, 0, _("Código de 4 dígitos"), len == 4 ? AOS_SYM_CHECK : NULL, false, lock_code_cb, (void *)(intptr_t)4);
    row(g, NULL, 0, _("Código de 6 dígitos"), len == 6 ? AOS_SYM_CHECK : NULL, false, lock_code_cb, (void *)(intptr_t)6);
    if (len) action_row(g, _("Cambiar el código"), AOS_C_ACCENT, lock_change_cb);
    note(p, aos_ui_safe_mode() ? _("Modo seguro: el código no se pide, así que podés quitarlo o cambiarlo sin saberlo.")
                               : _("¿Te olvidaste el código? Reiniciá con BOOT apretado (modo seguro): ahí no se pide, y lo quitás desde acá. Después de 5 intentos mal, espera 30 s, y más cada vez."));

    g = group(p, _("RELOJ"));
    static const char *const SZ[] = { N_("Grande"), N_("Mediano") };
    static const char *const POS[] = { N_("Arriba"), N_("Al medio") };
    static const char *const COL[] = { N_("Blanco"), N_("Color de acento"), N_("Tomado de la foto") };
    for (int i = 0; i < 2; i++)
        row(g, NULL, 0, _(SZ[i]), c.clock_size == i ? AOS_SYM_CHECK : NULL, false, lock_clock_cb, (void *)(intptr_t)(0 << 8 | i));
    g = group(p, NULL);
    for (int i = 0; i < 2; i++)
        row(g, NULL, 0, _(POS[i]), c.clock_pos == i ? AOS_SYM_CHECK : NULL, false, lock_clock_cb, (void *)(intptr_t)(1 << 8 | i));
    g = group(p, NULL);
    for (int i = 0; i < 3; i++)
        row(g, NULL, 0, _(COL[i]), c.clock_color == i ? AOS_SYM_CHECK : NULL, false, lock_clock_cb, (void *)(intptr_t)(2 << 8 | i));
    note(p, _("El color de la foto es el de la foto de la pantalla de bloqueo, aclarado; sin foto, el reloj queda blanco."));

    if (aos_lock_widget_count()) {
        g = group(p, _("WIDGETS"));
        for (int i = 0; i < aos_lock_widget_count(); i++) {
            const char *id, *name, *glyph;
            aos_lock_widget_at(i, &id, &name, &glyph);
            lv_obj_t *r = row_switch(g, glyph, 0x5E5CE6, _(name), aos_lock_widget_on(id), lock_widget_cb);
            lv_obj_set_user_data(lv_obj_get_child(r, -1), (void *)(intptr_t)i);
        }
        note(p, _("Debajo de la fecha, hasta tres. Cada uno aparece sólo cuando tiene algo para mostrar: una alarma puesta, un sensor conectado, la red Zigbee andando."));
    }

    g = group(p, _("QUÉ SE MUESTRA"));
    row_switch(g, AOS_SYM_BELL, 0xFF453A, _("Mensajes"), c.show_notifs, lock_notifs_cb);
    row_switch(g, AOS_SYM_MUSIC, 0xFF375F, _("Música"), c.show_music, lock_music_cb);
    row_switch(g, AOS_SYM_LOCK, 0x8E8E93, _("Ocultar el texto con código"), c.hide_content, lock_hide_cb);
    note(p, _("Los mensajes son las notificaciones: hoy las de las apps, y las del teléfono por Bluetooth y las de Home Assistant cuando lleguen. Con código y el texto oculto, se ve de qué app son pero no qué dicen."));

    g = group(p, NULL);
    action_row(g, _("Bloquear ahora"), AOS_C_ACCENT, lock_now_cb);
}

/* ---- Accessibility (aos_a11y.h) ---- */

static uint8_t s_a11y_boot_text = 0xFF;     /* the text size the screens were built with */

static void a11y_text_cb(lv_event_t *e)
{
    aos_a11y_t a;
    aos_a11y_get(&a);
    a.text = (uint8_t)(uintptr_t)lv_event_get_user_data(e);
    aos_a11y_set(&a);
    show(PG_A11Y);
}

/* which switch: its user data */
enum { A11Y_CONTRAST, A11Y_MOTION, A11Y_FLASH, A11Y_BUTTON };
static void a11y_sw_cb(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_target(e);
    bool on = lv_obj_has_state(sw, LV_STATE_CHECKED);
    aos_a11y_t a;
    aos_a11y_get(&a);
    switch ((int)(intptr_t)lv_obj_get_user_data(sw)) {
    case A11Y_CONTRAST: a.contrast = on; break;
    case A11Y_MOTION: a.motion = on; break;
    case A11Y_FLASH: a.flash = on; break;
    default: a.button = on; break;
    }
    aos_a11y_set(&a);
    /* the shell's screens drawn again with the new grey and glass */
    if ((int)(intptr_t)lv_obj_get_user_data(sw) == A11Y_CONTRAST) aos_ui_restyle();
}

static void a11y_try_cb(lv_event_t *e) { (void)e; aos_a11y_alert(); }
static void a11y_restart_cb(lv_event_t *e) { (void)e; lv_timer_create(reboot_cb, 300, NULL); }

static lv_obj_t *a11y_switch(lv_obj_t *g, const char *glyph, uint32_t color, const char *label, bool on, int which)
{
    lv_obj_t *r = row_switch(g, glyph, color, label, on, a11y_sw_cb);
    lv_obj_set_user_data(lv_obj_get_child(r, -1), (void *)(intptr_t)which);
    return r;
}

static void build_a11y(lv_obj_t *p)
{
    aos_a11y_t a;
    aos_a11y_get(&a);
    if (s_a11y_boot_text == 0xFF) s_a11y_boot_text = a.text;

    lv_obj_t *g = group(p, _("TEXTO"));
    static const char *const SZ[] = { N_("Normal"), N_("Grande"), N_("Más grande") };
    for (int i = 0; i < 3; i++)
        row(g, i == 0 ? AOS_SYM_FORMAT_SIZE : NULL, 0x0A84FF, _(SZ[i]), a.text == i ? AOS_SYM_CHECK : NULL, false,
            a11y_text_cb, (void *)(uintptr_t)i);
    if (a.text != s_a11y_boot_text) {
        g = group(p, NULL);
        action_row(g, _("Reiniciar ahora"), AOS_C_ACCENT, a11y_restart_cb);
        note(p, _("El tamaño nuevo se ve después de reiniciar: así toda la pantalla y las apps se arman de nuevo con él."));
    } else {
        note(p, _("Agranda el texto de todo el sistema y de las apps. Se aplica al reiniciar."));
    }

    g = group(p, _("VER"));
    a11y_switch(g, AOS_SYM_CONTRAST_CIRCLE, 0x8E8E93, _("Más contraste"), a.contrast, A11Y_CONTRAST);
    a11y_switch(g, AOS_SYM_MOTION_PAUSE, 0x30D158, _("Reducir movimiento"), a.motion, A11Y_MOTION);
    note(p, _("Más contraste aclara los textos grises y vuelve casi sólidos los fondos translúcidos. Reducir movimiento saca el zoom al abrir una app, el temblor del modo edición y los deslizamientos: las cosas aparecen."));

    g = group(p, _("AVISOS"));
    a11y_switch(g, AOS_SYM_FLASH_ALERT, 0xFF9F0A, _("Destello en avisos"), a.flash, A11Y_FLASH);
    if (a.flash) action_row(g, _("Probar el destello"), AOS_C_ACCENT, a11y_try_cb);
    note(p, _("La pantalla destella cuando llega una notificación o suena una alarma, para verlo aunque no se escuche."));

    g = group(p, _("TOQUE"));
    a11y_switch(g, AOS_SYM_CIRCLE_DOUBLE, 0x5E5CE6, _("Botón flotante"), a.button, A11Y_BUTTON);
    note(p, _("Un botón que queda sobre todo y se arrastra a cualquier lado. Al tocarlo: Inicio, Atrás, Centro de control, Notificaciones, Captura y Bloquear, sin gestos ni el botón BOOT."));
}

/* ---- The portal's address, for About ---- */

static void build_portal(lv_obj_t *p)
{
    char v[64];
    lv_obj_t *g = group(p, _("PORTAL WEB"));
    snprintf(v, sizeof v, "http://%s.local", aos_hal_device_name());
    row(g, NULL, 0, _("En la red"), v, false, NULL, NULL);
    bool wifi = aos_hal_net_state() == AOS_NET_CONNECTED;
    char url[48] = "";
    if (wifi) {
        snprintf(url, sizeof url, "http://%s/", aos_hal_net_ip());
        snprintf(v, sizeof v, "http://%s", aos_hal_net_ip());
        row(g, NULL, 0, _("Por Wi-Fi"), v, false, NULL, NULL);
    }
    if (aos_hal_net_ap_active()) {
        snprintf(v, sizeof v, "http://%s", aos_hal_net_ap_ip());
        row(g, NULL, 0, _("Por su red propia"), v, false, NULL, NULL);
        if (!wifi) snprintf(url, sizeof url, "http://%s/", aos_hal_net_ap_ip());
    }
    if (aos_hal_usb_net_up()) row(g, NULL, 0, _("Por el cable USB"), "http://192.168.7.1", false, NULL, NULL);
    if (!url[0]) {
        note(p, _("Sin Wi-Fi no hay código QR: el teléfono tiene que estar en la misma red que la placa, o en la red propia de la placa (Ajustes, Wi-Fi)."));
        return;
    }
    lv_obj_t *box = qr_strip(p);
    qr_box(box, url, _("Escaneálo con el teléfono para abrir el portal."));
}

/* ---- Language, time, about ---- */

static void lang_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    aos_ui_request_language(s_langs[i].code);
}

static void build_lang(lv_obj_t *p)
{
    int n = aos_i18n_scan(s_langs, AOS_LANG_MAX);
    lv_obj_t *g = group(p, NULL);
    for (int i = 0; i < n; i++)
        row(g, NULL, 0, s_langs[i].name, !strcmp(s_langs[i].code, aos_i18n_current()) ? AOS_SYM_CHECK : NULL, false, lang_cb,
            (void *)(intptr_t)i);
    note(p, _("Cambiar el idioma cierra las apps abiertas."));
}

static const struct { const char *name, *tz; } TZS[] = {
    { N_("Buenos Aires (UTC−3)"), "<-03>3" }, { N_("Santiago (UTC−4/−3)"), "<-04>4<-03>,M9.1.6/24,M4.1.6/24" },
    { N_("São Paulo (UTC−3)"), "<-03>3" }, { N_("Ciudad de México (UTC−6)"), "CST6" },
    { N_("Nueva York (UTC−5/−4)"), "EST5EDT,M3.2.0,M11.1.0" }, { N_("Madrid (UTC+1/+2)"), "CET-1CEST,M3.5.0,M10.5.0/3" },
    { N_("Londres (UTC+0/+1)"), "GMT0BST,M3.5.0/1,M10.5.0/2" }, { "UTC", "UTC0" },
};

static void tz_cb(lv_event_t *e)
{
    aos_hal_timezone_set(TZS[(int)(intptr_t)lv_event_get_user_data(e)].tz);
    show(PG_TIME);
}

static void name_done(const char *name)
{
    if (aos_hal_device_name_set(name)) show(PG_ABOUT);
    else aos_ui_toast(_("Sólo a-z, 0-9 y guiones"), 2000);
}

static void name_cb(lv_event_t *e) { kb_open(_("Nombre en la red"), aos_hal_device_name(), AOS_DEVICE_NAME_MAX, _("Listo"), name_done); }

static void build_time(lv_obj_t *p)
{
    struct tm t;
    aos_hal_time_now(&t);
    char v[48];
    snprintf(v, sizeof v, "%02d/%02d/%04d  %d:%02d", t.tm_mday, t.tm_mon + 1, t.tm_year + 1900, t.tm_hour, t.tm_min);
    lv_obj_t *g = group(p, NULL);
    row(g, NULL, 0, _("Ahora"), aos_hal_time_is_valid() ? v : _("sin hora (esperando la red)"), false, NULL, NULL);
    g = group(p, _("ZONA HORARIA"));
    bool ticked = false;
    for (size_t i = 0; i < sizeof TZS / sizeof TZS[0]; i++) {
        bool on = !ticked && !strcmp(TZS[i].tz, aos_hal_timezone_get());
        ticked |= on;
        row(g, NULL, 0, _(TZS[i].name), on ? AOS_SYM_CHECK : NULL, false, tz_cb, (void *)(intptr_t)i);
    }
    note(p, _("La hora llega por la red (SNTP). La placa no tiene reloj con pila todavía."));
}

/* the setup assistant again (aos_setup.c): idioma, pantalla, Wi-Fi, hora, Tienda */
static void setup_cb(lv_event_t *e) { (void)e; aos_setup_start(); }

static void build_about(lv_obj_t *p)
{
    char v[64];
    lv_obj_t *g = group(p, NULL);
    row(g, NULL, 0, _("Placa"), aos_hal_board_name(), false, NULL, NULL);
    row(g, NULL, 0, _("Firmware"), aos_hal_firmware_version(), false, NULL, NULL);
    row(g, NULL, 0, _("Nombre en la red"), aos_hal_device_name(), true, name_cb, NULL);
    row(g, NULL, 0, _("Asistente de inicio"), NULL, true, setup_cb, NULL);
    build_portal(p);
    g = group(p, _("MEMORIA"));
    uint32_t fi = 0, fp = 0;
    aos_hal_heap_info(&fi, &fp);
    snprintf(v, sizeof v, "%u KB", (unsigned)(fi / 1024));
    row(g, NULL, 0, _("Interna libre"), v, false, NULL, NULL);
    snprintf(v, sizeof v, "%.1f MB", fp / 1048576.0);
    row(g, NULL, 0, _("PSRAM libre"), v, false, NULL, NULL);
    uint64_t tot = 0, fr = 0;
    if (aos_hal_sd_usage(&tot, &fr)) snprintf(v, sizeof v, "%.1f / %.1f GB", fr / 1073741824.0, tot / 1073741824.0);
    else snprintf(v, sizeof v, "%s", _("sin tarjeta"));
    row(g, NULL, 0, _("microSD libre"), v, false, NULL, NULL);
    uint64_t up = aos_hal_uptime_ms() / 1000;
    snprintf(v, sizeof v, "%llu h %02llu min", up / 3600, (up / 60) % 60);
    row(g, NULL, 0, _("Encendida hace"), v, false, NULL, NULL);
    g = group(p, _("QUÉ HAY"));
    static const struct { uint32_t cap; const char *name; } CAPS[] = {
        { AOS_CAP_WIFI, "Wi-Fi" }, { AOS_CAP_BLE, "Bluetooth" }, { AOS_CAP_MIC, N_("Micrófono") },
        { AOS_CAP_SPEAKER, N_("Parlante") }, { AOS_CAP_DUPLEX, N_("Audio full dúplex") },
        { AOS_CAP_USB_DEVICE, "USB" }, { AOS_CAP_HEADER, N_("Conector de expansión") },
        { AOS_CAP_BATTERY, N_("Batería") }, { AOS_CAP_CAMERA, N_("Cámara") }, { AOS_CAP_IMU, N_("Acelerómetro") },
    };
    for (size_t i = 0; i < sizeof CAPS / sizeof CAPS[0]; i++)
        row(g, NULL, 0, aos_tr(CAPS[i].name), aos_hal_has(CAPS[i].cap) ? _("sí") : _("no"), false, NULL, NULL);
}

/* -------------------------------------------------------------------------- */
/* Navigation                                                                  */
/* -------------------------------------------------------------------------- */

static void back_btn_cb(lv_event_t *e);

/* A scrolling column holding one page. */
static lv_obj_t *column(lv_obj_t *parent, int32_t x, int32_t w)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, w, U.H);
    lv_obj_set_pos(c, x, 0);
    lv_obj_set_style_pad_hor(c, AOS_UI_PAD, 0);
    lv_obj_set_style_pad_bottom(c, 30, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(c, 14, 0);
    lv_obj_set_scroll_dir(c, LV_DIR_VER);
    return c;
}

/* ---- Portal web: who may use it (aos_access.h) ----
 * The only place where the rules and the password are set: someone who got
 * into the portal cannot open it further. */

static char s_pw_first[64];

static int portal_key(void)
{
    int k = aos_hal_net_state() == AOS_NET_CONNECTED;
    for (const char *p = aos_hal_net_ssid(); *p; p++) k = k * 31 + *p;
    return k;
}

static const char *portal_root_text(void)
{
    if (aos_hal_net_state() != AOS_NET_CONNECTED) return NULL;
    /* of the network the board goes out by: the wire when it has one */
    aos_access_t a = aos_access_need(aos_access_ip_trusted(aos_hal_net_ip()) ? AOS_ZONE_HOME : AOS_ZONE_AWAY);
    return a == AOS_ACCESS_OPEN ? _("abierto") : a == AOS_ACCESS_LOGIN ? _("con contraseña") : _("cerrado acá");
}

static void pt_trust_cb(lv_event_t *e)
{
    aos_access_trust(aos_hal_net_ssid(), lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
    show(PG_PORTAL);
}

static void pt_wire_cb(lv_event_t *e)
{
    aos_access_set_wire_trusted(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
    show(PG_PORTAL);
}

static void pt_untrust_cb(lv_event_t *e)
{
    if (!second_tap(e, _("Tocá otra vez para quitarla"))) return;
    char names[AOS_ACCESS_TRUST_MAX][33];
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < aos_access_trusted(names, AOS_ACCESS_TRUST_MAX)) aos_access_trust(names[i], false);
    show(PG_PORTAL);
}

static void pt_pw2_done(const char *t)
{
    if (strcmp(t, s_pw_first)) aos_ui_toast(_("No coinciden: la contraseña no cambió"), 2200);
    else if (aos_access_set_password(t)) aos_ui_toast(_("Contraseña guardada: los navegadores vuelven a entrar"), 2400);
    memset(s_pw_first, 0, sizeof s_pw_first);
    show(PG_PORTAL);
}

static void pt_pw2_open(void *ud)
{
    (void)ud;
    s_kb_secret = true;
    kb_open(_("Repetí la contraseña"), "", 63, _("Guardar"), pt_pw2_done);
}

static void pt_pw1_done(const char *t)
{
    if (strlen(t) < 6) {
        aos_ui_toast(_("Tiene que tener 6 caracteres o más"), 2000);
        return;
    }
    size_t n = strnlen(t, sizeof s_pw_first - 1);         /* the sheet takes 63 at most */
    memcpy(s_pw_first, t, n);
    s_pw_first[n] = 0;
    lv_async_call(pt_pw2_open, NULL);       /* after this sheet is gone */
}

static void pt_pw_cb(lv_event_t *e)
{
    s_kb_secret = true;
    kb_open(aos_access_has_password() ? _("La contraseña nueva del portal") : _("Una contraseña para el portal"),
            "", 63, _("Siguiente"), pt_pw1_done);
}

static void pt_pw_off_cb(lv_event_t *e)
{
    if (!second_tap(e, _("Tocá otra vez para quitarla"))) return;
    aos_access_set_password(NULL);
    show(PG_PORTAL);
}

static void pt_ask_cb(lv_event_t *e) { aos_access_set_ask_always(lv_event_get_user_data(e) != NULL); show(PG_PORTAL); }
static void pt_away_cb(lv_event_t *e) { aos_access_set_away_login(lv_event_get_user_data(e) != NULL); show(PG_PORTAL); }

static void pt_token_cb(lv_event_t *e)
{
    if (!second_tap(e, _("Tocá otra vez: el token de ahora deja de andar"))) return;
    aos_access_token_new();
    show(PG_PORTAL);
}

static void pt_sessions_cb(lv_event_t *e)
{
    if (!second_tap(e, _("Tocá otra vez para cerrarlas"))) return;
    aos_access_sessions_clear();
    aos_ui_toast(_("Sesiones cerradas"), 1500);
    show(PG_PORTAL);
}

static void pt_https_cb(lv_event_t *e)
{
    aos_access_set_https(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
    show(PG_PORTAL);
}

static void pt_cert_cb(lv_event_t *e)
{
    if (!second_tap(e, _("Tocá otra vez: habrá que volver a instalarla"))) return;
    aos_access_tls_forget();
    aos_ui_toast(_("Se hace uno nuevo al reiniciar"), 2000);
    show(PG_PORTAL);
}

static void pick_row(lv_obj_t *g, const char *label, bool on, lv_event_cb_t cb, void *ud);
static void dev_restart_cb(lv_event_t *e);

/* ---- SSH (components/aos_ssh, docs/SSH.md) ---- */

static void pt_ssh_cb(lv_event_t *e)
{
    aos_access_set_ssh(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
    show(PG_PORTAL);
}

static void pt_ssh_key_rm_cb(lv_event_t *e)
{
    if (!second_tap(e, _("Tocá otra vez para quitarla"))) return;
    aos_access_ssh_key_remove((int)(intptr_t)lv_event_get_user_data(e));
    show(PG_PORTAL);
}

static void pt_ssh_host_cb(lv_event_t *e)
{
    if (!second_tap(e, _("Tocá otra vez: ssh va a avisar que la placa cambió"))) return;
    aos_access_ssh_host_forget();
    aos_ui_toast(_("La placa tiene una clave nueva"), 2000);
    show(PG_PORTAL);
}

/* the comment of a key line ("type base64 comment"), else its type */
static void ssh_key_label(const char *line, char *out, size_t n)
{
    const char *b = strchr(line, ' ');
    const char *c = b ? strchr(b + 1, ' ') : NULL;
    while (c && *c == ' ') c++;
    if (c && *c) snprintf(out, n, "%s", c);
    else snprintf(out, n, "%.*s", b ? (int)(b - line) : (int)strlen(line), line);
}

static void build_ssh(lv_obj_t *p)
{
    lv_obj_t *g = group(p, "SSH");
    bool on = aos_access_ssh();
    row_switch(g, AOS_SYM_KEYBOARD_OUTLINE, 0xFF9F0A, _("SSH (puerto 22)"), on, pt_ssh_cb);
    char fp[64];
    aos_access_ssh_host_fingerprint(fp, sizeof fp);
    if (fp[0]) action_row(g, _("Clave nueva de la placa"), AOS_C_RED, pt_ssh_host_cb);
    if (on && fp[0]) {
        lv_obj_t *f = aos_label(p, fp, aos_font_caption, AOS_C_TEXT);
        lv_obj_set_width(f, lv_pct(100));
        lv_label_set_long_mode(f, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_pad_hor(f, 24, 0);
    }
    note(p, _("Una consola de la placa desde la Mac: ssh p4os.local. Sigue las reglas de arriba: donde el portal está abierto entra cualquiera, donde pide la contraseña entra con ella o con una clave de la lista, y donde está cerrado no entra nadie. Lo de arriba es la huella de la placa: ssh la muestra la primera vez."));

    char *line = malloc(1024);
    if (!line) return;
    g = group(p, _("CLAVES QUE PUEDEN ENTRAR"));
    int n = 0;
    for (int i = 0; i < AOS_ACCESS_SSH_KEYS; i++) {
        if (!aos_access_ssh_key_get(i, line, 1024)) continue;
        char label[64];
        ssh_key_label(line, label, sizeof label);
        row(g, NULL, 0, label, _("quitar"), false, pt_ssh_key_rm_cb, (void *)(intptr_t)i);
        n++;
    }
    free(line);
    if (!n) row(g, NULL, 0, _("Ninguna"), NULL, false, NULL, NULL);
    note(p, _("Una clave que no está en la lista pide permiso acá, en la pantalla, con su huella: compará con la que da ssh-keygen -lf en la Mac. Quitar una cierra las sesiones de SSH abiertas."));
}

static void build_access(lv_obj_t *p)
{
    U.pt_shown = portal_key();
    /* the Wi-Fi's own state: with a wire, aos_hal_net_state() is "connected" whatever the Wi-Fi does */
    bool up = aos_hal_net_wifi_state() == AOS_NET_CONNECTED, pw = aos_access_has_password();
    const char *ssid = aos_hal_net_ssid();
    lv_obj_t *g;
    /* the wire, when the board has one switched on: no name to know its network by, so a switch */
    aos_eth_info_t eth;
    aos_eth_info(&eth);
    if (eth.enabled || aos_hal_net_wired()) {
        g = group(p, _("LA RED POR CABLE"));
        row_switch(g, AOS_SYM_SERVER_NETWORK, 0x30B0C7, _("De confianza"), aos_access_wire_trusted(), pt_wire_cb);
        note(p, aos_access_wire_trusted()
                    ? _("De confianza: por cable el portal está abierto.")
                    : _("Por cable el portal se porta como en una red que no es de confianza. Una red por cable no tiene nombre para reconocerla: prendelo sólo donde confiás en todo lo que está enchufado."));
    }
    if (up && ssid[0]) {
        g = group(p, _("ESTA RED"));
        row_switch(g, AOS_SYM_WIFI, 0x0A84FF, ssid, aos_access_is_trusted(ssid), pt_trust_cb);
        aos_access_t a = aos_access_need(aos_access_is_trusted(ssid) ? AOS_ZONE_HOME : AOS_ZONE_AWAY);
        note(p, a == AOS_ACCESS_OPEN ? _("De confianza: en esta red el portal está abierto.")
              : a == AOS_ACCESS_LOGIN ? _("En esta red el portal pide la contraseña.")
              : _("En esta red el portal está cerrado y la placa no anuncia su nombre. Se entra por la red propia de la placa o por el cable USB."));
    }

    char names[AOS_ACCESS_TRUST_MAX][33];
    int n = aos_access_trusted(names, AOS_ACCESS_TRUST_MAX);
    g = group(p, _("REDES DE CONFIANZA"));
    if (!n) row(g, NULL, 0, _("Ninguna"), NULL, false, NULL, NULL);
    for (int i = 0; i < n; i++) row(g, NULL, 0, names[i], _("quitar"), false, pt_untrust_cb, (void *)(intptr_t)i);
    note(p, _("En una red de confianza el portal se abre como siempre. En cualquier otra, la placa no anuncia su nombre y el portal queda cerrado, o pide la contraseña si así se elige abajo."));

    g = group(p, _("CONTRASEÑA"));
    action_row(g, pw ? _("Cambiar la contraseña") : _("Poner una contraseña"), AOS_C_ACCENT, pt_pw_cb);
    if (pw) action_row(g, _("Quitar la contraseña"), AOS_C_RED, pt_pw_off_cb);
    if (pw) {
        bool always = aos_access_ask_always(), away = aos_access_away_login();
        g = group(p, _("PEDIRLA"));
        pick_row(g, _("Sólo fuera de casa"), !always, pt_ask_cb, NULL);
        pick_row(g, _("También en casa y en la red de la placa"), always, pt_ask_cb, (void *)1);
        g = group(p, _("EN REDES QUE NO SON DE CONFIANZA"));
        pick_row(g, _("Portal cerrado"), !away, pt_away_cb, NULL);
        pick_row(g, _("Abierto con la contraseña"), away, pt_away_cb, (void *)1);
    }
    note(p, _("El cable USB entra siempre, sin contraseña: quien tiene el cable tiene la placa. La contraseña y estas reglas se cambian sólo acá, nunca desde el portal."));

    g = group(p, "HTTPS");
    row_switch(g, AOS_SYM_LOCK, 0x34C759, _("HTTPS (puerto 443)"), aos_access_https(), pt_https_cb);
    char fp[100];
    aos_access_tls_fingerprint(fp, sizeof fp);
    if (fp[0]) action_row(g, _("Autoridad nueva"), AOS_C_RED, pt_cert_cb);
    action_row(g, _("Reiniciar para aplicarlo"), AOS_C_ACCENT, dev_restart_cb);
    if (fp[0]) {
        lv_obj_t *f = aos_label(p, fp, aos_font_caption, AOS_C_TEXT);
        lv_obj_set_width(f, lv_pct(100));
        lv_label_set_long_mode(f, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_pad_hor(f, 24, 0);
    }
    note(p, _("Con HTTPS, lo que viaja va cifrado, la contraseña incluida, y fuera de casa el portal manda del HTTP al HTTPS. La placa tiene su propia autoridad: se baja desde el portal (Ajustes, Seguridad) y se instala una vez como confiable en la Mac o el iPhone, y el navegador deja de avisar. Lo de arriba es su huella SHA-256, para compararla. Se aplica al reiniciar."));

    build_ssh(p);

    char v[16];
    g = group(p, _("SESIONES Y SCRIPTS"));
    snprintf(v, sizeof v, "%d", aos_access_session_count());
    row(g, NULL, 0, _("Navegadores con sesión"), v, false, NULL, NULL);
    if (aos_access_session_count()) action_row(g, _("Cerrar todas las sesiones"), AOS_C_RED, pt_sessions_cb);
    action_row(g, _("Token nuevo para scripts"), AOS_C_ACCENT, pt_token_cb);
    lv_obj_t *tk = aos_label(p, aos_access_token(), aos_font_body, AOS_C_TEXT);
    lv_obj_set_style_pad_hor(tk, 24, 0);
    note(p, _("El token reemplaza a la contraseña en los scripts de tools/ (cabecera Authorization: Bearer). Se le pasa así: P4OS_TOKEN=<token> tools/ota.sh p4os.local"));
}

/* ---- Desarrollador ---- */

/* The drawing preferences (GET/POST /api/tune, docs/MEMORY.md), read at
 * boot. A choice equal to the factory value erases the preference, so
 * "changed" is simply "there is one". */
enum { T_LVBUF, T_LVROWS, T_FBS, T_BLIT, T_BANDS, T_N };
static const char *const TUNE_KEY[T_N] = { "lvbuf", "lvrows", "fbs", "blit_hw", "bands_psram" };
static const int TUNE_DEF[T_N] = { 2, 128, 3, 1, 0 };

static int tune_get(int k)
{
    int32_t v = TUNE_DEF[k];
    aos_hal_pref_get_i32(TUNE_KEY[k], &v);
    return (int)v;
}

static bool tune_changed(void)
{
    for (int k = 0; k < T_N; k++) if (tune_get(k) != TUNE_DEF[k]) return true;
    return false;
}

static void tune_set(int k, int v)
{
    if (v == TUNE_DEF[k]) aos_hal_pref_erase(TUNE_KEY[k]);
    else aos_hal_pref_set_i32(TUNE_KEY[k], v);
}

/* user data: the key in the high half, the value in the low one */
static void tune_pick_cb(lv_event_t *e)
{
    uintptr_t u = (uintptr_t)lv_event_get_user_data(e);
    tune_set((int)(u >> 16), (int)(u & 0xFFFF));
    show(PG_DEV);
}
static void *tune_ud(int k, int v) { return (void *)(((uintptr_t)k << 16) | (uintptr_t)v); }
static void tune_blit_cb(lv_event_t *e) { tune_set(T_BLIT, lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED)); show(PG_DEV); }
static void tune_bands_cb(lv_event_t *e) { tune_set(T_BANDS, lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED)); show(PG_DEV); }

static void tune_reset_cb(lv_event_t *e)
{
    if (!second_tap(e, _("Tocá otra vez para volver a lo de fábrica"))) return;
    aos_hal_tune_reset();
    show(PG_DEV);
}

static void dev_touch_cb(lv_event_t *e) { aos_dev_set_touches(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED)); }
static void dev_fps_cb(lv_event_t *e) { aos_dev_set_fps(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED)); }
static void dev_log_cb(lv_event_t *e) { aos_dev_set_log_level((int)(intptr_t)lv_event_get_user_data(e)); show(PG_DEV); }

static void dev_restart_cb(lv_event_t *e)
{
    if (!second_tap(e, _("Tocá otra vez para reiniciar"))) return;
    lv_timer_t *t = lv_timer_create(reboot_cb, 300, NULL);
    lv_timer_set_repeat_count(t, 1);
}

/* main.c reads "safe_next" at boot, erases it and comes up as with BOOT
 * held: one boot only */
static void dev_safe_cb(lv_event_t *e)
{
    if (!second_tap(e, _("Tocá otra vez para reiniciar en modo seguro"))) return;
    aos_hal_pref_set_i32("safe_next", 1);
    lv_timer_t *t = lv_timer_create(reboot_cb, 300, NULL);
    lv_timer_set_repeat_count(t, 1);
}

static void pick_row(lv_obj_t *g, const char *label, bool on, lv_event_cb_t cb, void *ud)
{
    row(g, NULL, 0, label, on ? AOS_SYM_CHECK : NULL, false, cb, ud);
}

/* Apps in the background (aos_ui.c): the mode, and what is open now with the
 * PSRAM each one held when it was last left. */
static void bg_mode_cb(lv_event_t *e) { aos_ui_set_bg_mode((int)(intptr_t)lv_event_get_user_data(e)); show(PG_DEV); }

static void bg_close_cb(lv_event_t *e)
{
    const char *id = lv_event_get_user_data(e);
    if (!second_tap(e, _("Tocá otra vez para cerrarla"))) return;
    aos_ui_close(id);
    show(PG_DEV);
}

static void boot_off_cb(lv_event_t *e)
{
    const char *id = lv_event_get_user_data(e);
    if (!second_tap(e, _("Tocá otra vez para sacarla"))) return;
    aos_ui_boot_start_set(id, false);
    show(PG_DEV);
}

static const char *busy_text(const char *why)
{
    if (!why) return NULL;
    if (!strcmp(why, "background")) return _("en segundo plano");
    if (!strcmp(why, "busy")) return _("trabajando");
    if (!strcmp(why, "pins")) return _("usa pines del header");
    if (!strcmp(why, "audio")) return _("sonando");
    if (!strcmp(why, "microphone")) return _("con el micrófono");
    if (!strcmp(why, "recording")) return _("grabando");
    return why;
}

static void build_bg(lv_obj_t *p)
{
    lv_obj_t *g = group(p, _("APPS EN SEGUNDO PLANO"));
    int bm = aos_ui_bg_mode();
    pick_row(g, _("Automático (de fábrica)"), bm == AOS_UI_BG_AUTO, bg_mode_cb, (void *)AOS_UI_BG_AUTO);
    pick_row(g, _("Cerrar al salir"), bm == AOS_UI_BG_CLOSE, bg_mode_cb, (void *)AOS_UI_BG_CLOSE);
    pick_row(g, _("Mantener abiertas"), bm == AOS_UI_BG_KEEP, bg_mode_cb, (void *)AOS_UI_BG_KEEP);
    note(p, _("Al salir de una app, Automático cierra las de la tarjeta que no tienen nada andando, y de las del sistema las que ocupan 1 MB de PSRAM o más; Cerrar al salir cierra cualquiera que no tenga nada andando; Mantener abiertas las deja, como antes. Andando es usar pines del header, sonar, el micrófono, grabar o trabajar en segundo plano (registrar, una corrida, una alerta). Con menos de 8 MB de PSRAM libre se cierran también las escondidas que no tienen nada andando."));

    g = group(p, _("ABIERTAS AHORA"));
    aos_app_t *alive[8];
    int n = aos_ui_alive(alive, 8), shown = 0;
    for (int i = 0; i < n; i++) {
        const aos_app_t *a = alive[i];
        if (!strcmp(a->desc.id, "aos.settings")) continue;
        char v[96];
        uint32_t kb = aos_ui_app_held_kb(a);
        const char *why = busy_text(aos_ui_app_busy(a));
        if (kb >= 1024) snprintf(v, sizeof v, "%u,%u MB%s%s", (unsigned)(kb / 1024), (unsigned)(kb % 1024 * 10 / 1024),
                                 why ? " · " : "", why ? why : "");
        else snprintf(v, sizeof v, "%u KB%s%s", (unsigned)kb, why ? " · " : "", why ? why : "");
        row(g, NULL, 0, aos_tr(a->desc.name), v, false, bg_close_cb, (void *)a->desc.id);
        shown++;
    }
    if (!shown) row(g, NULL, 0, _("Ninguna, fuera de Ajustes"), NULL, false, NULL, NULL);
    uint32_t fi = 0, fp = 0;
    aos_hal_heap_info(&fi, &fp);
    char v[32];
    snprintf(v, sizeof v, "%u,%u MB", (unsigned)(fp >> 20), (unsigned)((fp & 0xFFFFF) * 10 >> 20));
    row(g, NULL, 0, _("PSRAM libre"), v, false, NULL, NULL);
    note(p, _("Lo que ocupa cada una se mide al salir de ella. Tocar una la cierra."));

    /* the apps that asked to start with the board (aos_ui.h) */
    g = group(p, _("ARRANCAN CON LA PLACA"));
    static char ids[256];
    aos_ui_boot_start_ids(ids, sizeof ids);
    static char one[8][48];
    int nb = 0;
    for (char *q = ids; *q && nb < 8; ) {
        char *e = strchr(q, ',');
        size_t k = e ? (size_t)(e - q) : strlen(q);
        snprintf(one[nb], sizeof one[nb], "%.*s", (int)k, q);
        const aos_app_t *a = aos_ui_app_find(one[nb]);
        row(g, NULL, 0, a ? aos_tr(a->desc.name) : one[nb], a ? NULL : _("no está en la tarjeta"), false,
            boot_off_cb, one[nb]);
        nb++;
        if (!e) break;
        q = e + 1;
    }
    if (!nb) row(g, NULL, 0, _("Ninguna"), NULL, false, NULL, NULL);
    note(p, _("Las apps que lo piden (un registrador de datos, por ejemplo) arrancan escondidas al prender la placa, como si las hubieras abierto y dejado. Tocar una la saca de la lista."));
}

static void build_dev(lv_obj_t *p)
{
    build_bg(p);
    lv_obj_t *g = group(p, _("EN PANTALLA"));
    row_switch(g, AOS_SYM_GESTURE_TAP_BUTTON, 0x0A84FF, _("Mostrar los toques"), aos_dev_touches(), dev_touch_cb);
    row_switch(g, AOS_SYM_SPEEDOMETER, 0x34C759, _("Mostrar los fps"), aos_dev_fps(), dev_fps_cb);
    note(p, _("Un círculo bajo cada dedo que informa el táctil (hasta dos), y los cuadros por segundo que llegan a la pantalla, arriba a la derecha. Quedan prendidos después de reiniciar."));

    g = group(p, _("REGISTRO"));
    int lv = aos_dev_log_level();
    pick_row(g, _("Sólo errores"), lv == 1, dev_log_cb, (void *)1);
    pick_row(g, _("Errores y avisos"), lv == 2, dev_log_cb, (void *)2);
    pick_row(g, _("Todo (de fábrica)"), lv == 3, dev_log_cb, (void *)3);
    note(p, _("Lo que llega al Registro del portal y a la consola serie. Este firmware no trae los mensajes de depuración."));

    g = group(p, _("DÓNDE DIBUJA LVGL"));
    int lb = tune_get(T_LVBUF);
    pick_row(g, _("Dos búferes en PSRAM (de fábrica)"), lb == 2, tune_pick_cb, tune_ud(T_LVBUF, 2));
    pick_row(g, _("Uno en PSRAM"), lb == 3, tune_pick_cb, tune_ud(T_LVBUF, 3));
    pick_row(g, _("Dos en RAM interna"), lb == 0, tune_pick_cb, tune_ud(T_LVBUF, 0));
    pick_row(g, _("Uno en RAM interna"), lb == 1, tune_pick_cb, tune_ud(T_LVBUF, 1));
    g = group(p, _("FILAS POR BÚFER"));
    int lr = tune_get(T_LVROWS);
    pick_row(g, "56", lr == 56, tune_pick_cb, tune_ud(T_LVROWS, 56));
    pick_row(g, _("128 (de fábrica)"), lr == 128, tune_pick_cb, tune_ud(T_LVROWS, 128));
    pick_row(g, "320", lr == 320, tune_pick_cb, tune_ud(T_LVROWS, 320));
    note(p, _("Medido en la placa: la pantalla entera se redibuja en 67 ms con dos internos de 56 filas, 67 ms con dos en PSRAM de 128 y 60 ms con 320; pero 320 filas le dejan poca PSRAM a Monster Hop. En RAM interna, si no alcanza, usa menos filas o vuelve a la PSRAM."));
    g = group(p, _("PANTALLA Y COPIAS"));
    int fb = tune_get(T_FBS);
    pick_row(g, _("Tres búferes del panel (de fábrica)"), fb != 1, tune_pick_cb, tune_ud(T_FBS, 3));
    pick_row(g, _("Uno solo"), fb == 1, tune_pick_cb, tune_ud(T_FBS, 1));
    row_switch(g, AOS_SYM_CHIP, 0x5E5CE6, _("Copias con el PPA"), tune_get(T_BLIT) != 0, tune_blit_cb);
    row_switch(g, AOS_SYM_MEMORY, 0xFF9F0A, _("Bandas de los juegos en PSRAM"), tune_get(T_BANDS) != 0, tune_bands_cb);
    note(p, _("Con un solo búfer del panel, las apps que dibujan la pantalla entera (los juegos) no tienen el suyo. Sin el PPA, las copias las hace la CPU. Las bandas en PSRAM hacen a Monster Hop acostado la mitad de rápido: están para medir."));
    if (tune_changed()) {
        g = group(p, NULL);
        action_row(g, _("Volver a lo de fábrica"), AOS_C_RED, tune_reset_cb);
    }
    note(p, _("Estos se leen al arrancar: hay que reiniciar. Si un ajuste no deja arrancar, el tercer arranque fallido seguido vuelve solo a lo de fábrica."));

    g = group(p, NULL);
    action_row(g, _("Reiniciar la placa"), AOS_C_ACCENT, dev_restart_cb);
    action_row(g, _("Reiniciar en modo seguro"), AOS_C_ORANGE, dev_safe_cb);
    note(p, _("El modo seguro arranca sin las apps de la tarjeta, con el dibujo de fábrica y el USB quieto, como con BOOT apretado al encender. El reinicio siguiente vuelve a la normalidad."));
}

static void fill(lv_obj_t *col, int pg, bool back)
{
    U.PW = lv_obj_get_style_width(col, 0);
    lv_obj_t *head = lv_obj_create(col);
    lv_obj_remove_style_all(head);
    lv_obj_set_size(head, lv_pct(100), back ? 120 : 90);
    if (back) {
        lv_obj_t *b = lv_obj_create(head);
        lv_obj_remove_style_all(b);
        lv_obj_set_size(b, LV_SIZE_CONTENT, 56);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, back_btn_cb, LV_EVENT_CLICKED, NULL);
        lv_obj_t *l = lv_label_create(b);
        lv_obj_set_style_text_color(l, AOS_C_ACCENT, 0);
        lv_obj_set_style_text_font(l, aos_font_body, 0);
        lv_label_set_text_fmt(l, LV_SYMBOL_LEFT "  %s", aos_tr(PG_TITLE[U.depth > 1 ? U.stack[U.depth - 2] : PG_ROOT]));
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
    }
    lv_obj_t *t = aos_label(head, aos_tr(PG_TITLE[pg]), aos_font_large, AOS_C_TEXT);
    lv_obj_align(t, LV_ALIGN_BOTTOM_LEFT, 4, 0);

    switch (pg) {
    case PG_WIFI: build_wifi(col); break;
    case PG_DISPLAY: build_display(col); break;
    case PG_SOUND: build_sound(col); break;
    case PG_WALL: build_wall(col); break;
    case PG_EXP: build_exp(col); break;
    case PG_LANG: build_lang(col); break;
    case PG_TIME: build_time(col); break;
    case PG_ABOUT: build_about(col); break;
    case PG_USB: build_usb(col); break;
    case PG_BT: build_bt(col); break;
    case PG_BTIN: build_btin(col); break;
    case PG_STORAGE: build_storage(col); break;
    case PG_UPDATE: build_update(col); break;
    case PG_BACKUP: build_backup(col); break;
    case PG_DIAG: build_diag(col); break;
    case PG_LOCK: build_lock(col); break;
    case PG_A11Y: build_a11y(col); break;
    case PG_DEV: build_dev(col); break;
    case PG_PORTAL: build_access(col); break;
    case PG_NETS: build_nets(col); break;
    case PG_ETH: build_eth(col); break;
    default: build_root(col); break;
    }
}

/* Portrait: one page, pushed over the list. Landscape: the list on the left
 * and the chosen page on the right, like the tablet's; with nothing chosen
 * yet the right side shows Redes. */
#define SIDEBAR_W 460

static void build(int pg)
{
    kb_close();
    int32_t side_y = U.side ? lv_obj_get_scroll_y(U.side) : 0;
    /* the same page again (a choice made, a state that moved): where it was */
    int32_t body_y = U.body && U.body_pg == (U.land && pg == PG_ROOT ? PG_NETS : pg) ? lv_obj_get_scroll_y(U.body) : 0;
    U.body = NULL;
    if (U.page) lv_obj_delete(U.page);
    U.wifi_list = U.wifi_state = U.side = NULL;
    U.usb_state = U.usb_dot = U.usb_root = U.host_state = U.host_dot = U.host_sw = NULL;
    U.dg_temp = U.dg_cpu = U.dg_int = U.dg_psram = U.dg_up = NULL;
    U.c6_state = NULL;
    U.fw_state = NULL;
    U.bk_state = NULL;
    U.armed = NULL;
    memset(U.usb_tick, 0, sizeof U.usb_tick);
    if (!U.land) {
        U.page = column(U.root, 0, U.W);
        U.selected = -1;
        fill(U.page, pg, pg != PG_ROOT);
        U.body = U.page;
        U.body_pg = pg;
        if (body_y) { lv_obj_update_layout(U.page); lv_obj_scroll_to_y(U.page, body_y, LV_ANIM_OFF); }
        return;
    }
    U.page = lv_obj_create(U.root);
    lv_obj_remove_style_all(U.page);
    lv_obj_set_size(U.page, U.W, U.H);
    lv_obj_remove_flag(U.page, LV_OBJ_FLAG_SCROLLABLE);
    int right = pg == PG_ROOT ? PG_NETS : pg;
    U.selected = right;
    lv_obj_t *side = column(U.page, 0, SIDEBAR_W);
    lv_obj_set_style_pad_right(side, AOS_UI_PAD / 2, 0);
    fill(side, PG_ROOT, false);
    lv_obj_update_layout(side);
    lv_obj_scroll_to_y(side, side_y, LV_ANIM_OFF);   /* choosing a page must not jump the list */
    U.side = side;
    lv_obj_t *main = column(U.page, SIDEBAR_W, U.W - SIDEBAR_W);
    lv_obj_set_style_pad_left(main, AOS_UI_PAD / 2, 0);
    fill(main, right, false);
    U.body = main;
    U.body_pg = right;
    if (body_y) { lv_obj_update_layout(main); lv_obj_scroll_to_y(main, body_y, LV_ANIM_OFF); }
}

/* Opens a page on top (or rebuilds the current one if it is the same). */
static void show(int pg)
{
    if (U.depth && U.stack[U.depth - 1] == pg) { build(pg); return; }
    /* in landscape the sidebar swaps the right-hand page, it does not stack */
    if (U.land && pg != PG_ROOT && U.depth >= 2) U.stack[U.depth - 1] = pg;
    else if (U.depth < 8) U.stack[U.depth++] = pg;
    build(pg);
}

static bool pop(void)
{
    if (U.overlay) { kb_close(); return true; }
    if (U.depth <= 1 || (U.land && U.depth <= 2)) return false;
    U.depth--;
    build(U.stack[U.depth - 1]);
    return true;
}

static void back_btn_cb(lv_event_t *e) { pop(); }

static void timer_cb(lv_timer_t *t)
{
    static int shown = -4;
    if (U.naps != shown && U.wifi_list) { shown = U.naps; wifi_list_fill(); }
    if (U.usb_state || U.usb_root) usb_refresh();
    int pg = U.land ? U.selected : U.depth ? U.stack[U.depth - 1] : PG_ROOT;
    if (pg == PG_WIFI && U.ap_shown != ap_key() && !U.overlay && !U.armed) build(pg);   /* the access point came up or down */
    if (pg == PG_BT && U.bt_shown != bt_key() && !U.overlay && !U.armed) build(pg);     /* a phone or a computer came or went */
    if (pg == PG_BTIN && U.bi_shown != bi_key() && !U.overlay && !U.armed) build(pg);   /* a device heard, added, gone */
    if (pg != PG_BTIN) bi_leave();
    if (pg == PG_PORTAL && U.pt_shown != portal_key() && !U.overlay && !U.armed) build(pg);   /* another network */
    if ((pg == PG_NETS || pg == PG_ETH) && U.nets_shown != nets_key() && !U.overlay && !U.armed) build(pg);   /* a cable, a link */
    if (pg == PG_STORAGE && U.st_shown != S.gen && !U.overlay) build(pg);   /* the count moved on */
    static int ticks;
    if (U.dg_temp && ++ticks % 3 == 0) diag_refresh();
    if (U.c6_state) c6_refresh();
    if (pg == PG_UPDATE && U.fw_shown != fw_key() && !U.overlay && !U.armed) build(pg);   /* a version found, a download ended */
    if (U.fw_state) fw_refresh();
    bk_tell(pg == PG_BACKUP);
    if (pg == PG_BACKUP && U.bk_shown != bk_key() && !U.overlay && !U.armed) build(pg);   /* a backup made, a restore ended */
    if (U.bk_state) bk_refresh();
    if (U.armed && (uint32_t)aos_hal_uptime_ms() - U.armed_ms > 5000) disarm();
}

static void *create(aos_app_t *self, lv_obj_t *root)
{
    int stack[8], depth = U.depth;
    memcpy(stack, U.stack, sizeof stack);
    int naps = U.naps;
    memset(&U, 0, sizeof U);
    U.root = root;
    U.W = lv_obj_get_width(root);
    U.H = lv_obj_get_height(root);
    U.land = U.W > U.H;
    U.naps = (naps == -2 || !depth) ? -3 : naps;
    /* a turn of the screen comes back to the same page */
    if (depth) { memcpy(U.stack, stack, sizeof stack); U.depth = depth; build(U.stack[depth - 1]); }
    else show(PG_ROOT);
    U.timer = lv_timer_create(timer_cb, 300, NULL);
    return &U;
}

static void destroy(aos_app_t *self, void *inst)
{
    if (U.timer) lv_timer_delete(U.timer);
    U.timer = NULL;
    U.page = U.side = NULL;
}

static bool back(aos_app_t *self, void *inst) { return pop(); }

/* Opened on a page (the system's search, aos_search.c): its key as the
 * open argument, the page over the list as if chosen from it */
static void settings_show(aos_app_t *self, void *inst)
{
    (void)self; (void)inst;
    const char *arg = aos_ui_take_open_arg("aos.settings");
    if (!arg) return;
    static const struct { const char *key; int pg; } K[] = {
        { "network", PG_NETS }, { "ethernet", PG_ETH }, { "wifi", PG_WIFI }, { "display", PG_DISPLAY }, { "sound", PG_SOUND }, { "wallpaper", PG_WALL },
        { "expansion", PG_EXP }, { "language", PG_LANG }, { "time", PG_TIME }, { "about", PG_ABOUT },
        { "usb", PG_USB }, { "storage", PG_STORAGE }, { "update", PG_UPDATE }, { "backup", PG_BACKUP }, { "diag", PG_DIAG },
        { "lock", PG_LOCK }, { "bluetooth", PG_BT }, { "bt_input", PG_BTIN }, { "developer", PG_DEV }, { "portal", PG_PORTAL },
        { "accessibility", PG_A11Y },
    };
    for (size_t i = 0; i < sizeof K / sizeof K[0]; i++) {
        if (strcmp(arg, K[i].key)) continue;
        kb_close();
        U.depth = 1;
        U.stack[0] = PG_ROOT;
        show(K[i].pg);
        return;
    }
}

void aos_app_settings_get(aos_app_t *app)
{
    *app = (aos_app_t){
        .desc = {
            .id = "aos.settings", .name = "Ajustes", .icon = AOS_SYM_COG,
            .color_a = 0x8E8E93, .color_b = 0x48484A,
            .flags = AOS_APP_FLAG_KEEP, .order = 900,
        },
        .create = create, .destroy = destroy, .back = back, .show = settings_show,
    };
}
