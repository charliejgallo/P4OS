/*
 * P4OS - ADB: the app, its bar and its sheets (adb.h).
 *
 * On top, the connection (the phone's name, how it is connected, a dot of
 * its state; tap it for the connection sheet) and a line with what is
 * going on. Under it, with a phone on ADB, six tabs:
 *
 *   Ficha      model, maker, Android, battery, storage, address; reboot
 *   Logcat     live, with filters by level, tag and text; pause, save
 *   Consola    an interactive shell, on screen or with a USB keyboard
 *   Archivos   the phone's folders: down to the card and up from it
 *   Apps       the packages: install an .apk of the card, uninstall
 *   Pantalla   a capture, kept on the card; touches and keys sent back
 *
 * and with one in the bootloader, the fastboot screen instead. A phone that
 * appears on the USB host is connected to on its own.
 */
#include "adb.h"

#include "aos_app.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_mono.h"
#include "aos_sys_glyphs.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

adb_ui_t ADB_UI;

/* A phone with a shell on its screen and its cable. */
static const uint8_t ADB_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER,     0,  38,  6, 14, 1,  AIC_C_TEXT, 220),            /* cable */
    AIC_RECT(AIC_CENTER,     0,  -6, 42, 72, 10, AIC_C_TEXT, 255),            /* body */
    AIC_INTO,
    AIC_RECT(AIC_CENTER,     0,  -2, 34, 56, 4,  AIC_C_LIT(0x1A2140), 255),   /* screen */
    AIC_INTO,
    AIC_RECT(AIC_TOP_LEFT,   5,   8, 12,  5, 2,  AIC_C_YELLOW, 255),          /* prompt */
    AIC_RECT(AIC_TOP_LEFT,   5,  17, 22,  5, 2,  AIC_C_TEXT, 200),
    AIC_RECT(AIC_TOP_LEFT,   5,  26, 16,  5, 2,  AIC_C_TEXT, 200),
    AIC_RECT(AIC_TOP_LEFT,   5,  35,  8,  5, 2,  AIC_C_TEAL, 255),
    AIC_OUT,
    AIC_OUT,
    AIC_END
};

static const char *const TAB_NAME[ADB_TAB_COUNT] = { N_("Ficha"), N_("Logcat"), N_("Consola"),
                                                     N_("Archivos"), N_("Apps"), N_("Pantalla") };

/* ---- widgets ---- */

lv_obj_t *adb_btn(lv_obj_t *parent, const char *glyph, const char *text, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_height(b, 72);
    lv_obj_set_style_radius(b, 20, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_bg_color(b, AOS_C_CARD2, 0);
    lv_obj_set_style_bg_color(b, AOS_C_ACCENT, LV_STATE_CHECKED);
    lv_obj_set_style_pad_hor(b, 18, 0);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(b, 8, 0);
    if (glyph) {
        lv_obj_t *g = lv_label_create(b);
        lv_obj_set_style_text_font(g, &aos_sym_28, 0);
        lv_label_set_text(g, glyph);
    }
    if (text) {
        lv_obj_t *l = lv_label_create(b);
        lv_obj_set_style_text_font(l, aos_font_small, 0);
        lv_label_set_text(l, text);
    }
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    return b;
}

lv_obj_t *adb_card(lv_obj_t *parent)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_set_style_bg_color(c, AOS_C_CARD, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(c, 20, 0);
    lv_obj_set_style_pad_all(c, 18, 0);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    return c;
}

static void forget_cb(lv_event_t *e)
{
    lv_obj_t **ref = lv_event_get_user_data(e);
    if (*ref == lv_event_get_target(e)) *ref = NULL;
}

void adb_forget_on_delete(lv_obj_t *o, lv_obj_t **ref)
{
    lv_obj_add_event_cb(o, forget_cb, LV_EVENT_DELETE, ref);
}

void adb_fmt_size(uint32_t v, bool kb, char *out, int cap)
{
    /* in KB from here on, so a 3 GB file does not overflow */
    uint32_t k = kb ? v : (v + 512) / 1024;
    if (!kb && v < 1024) snprintf(out, cap, "%u B", (unsigned)v);
    else if (k < 1024) snprintf(out, cap, "%u KB", (unsigned)k);
    else if (k < 1024 * 1024) snprintf(out, cap, "%.1f MB", (double)k / 1024);
    else snprintf(out, cap, "%.1f GB", (double)k / (1024 * 1024));
}

/* ---- sheets ---- */

static void sheet_close_cb(lv_event_t *e)
{
    (void)e;
    adb_sheet_close();
}

void adb_sheet_close(void)
{
    if (ADB_UI.sheet) lv_obj_delete(ADB_UI.sheet);
    ADB_UI.sheet = NULL;
}

lv_obj_t *adb_sheet_open(const char *title)
{
    adb_sheet_close();
    ADB_UI.sheet = lv_obj_create(ADB_UI.root);
    lv_obj_remove_style_all(ADB_UI.sheet);
    lv_obj_set_size(ADB_UI.sheet, ADB_UI.W, ADB_UI.H);
    lv_obj_set_style_bg_color(ADB_UI.sheet, lv_color_hex(0x101318), 0);
    lv_obj_set_style_bg_opa(ADB_UI.sheet, LV_OPA_COVER, 0);
    lv_obj_add_flag(ADB_UI.sheet, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(ADB_UI.sheet, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *t = aos_label(ADB_UI.sheet, title, aos_font_title, AOS_C_TEXT);
    lv_obj_set_width(t, ADB_UI.W - 2 * AOS_UI_PAD - 100);
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(t, LV_ALIGN_TOP_LEFT, AOS_UI_PAD, 22);
    lv_obj_t *x = adb_btn(ADB_UI.sheet, AOS_SYM_CLOSE, NULL, sheet_close_cb, NULL);
    lv_obj_set_width(x, 80);
    lv_obj_align(x, LV_ALIGN_TOP_RIGHT, -AOS_UI_PAD, 10);

    lv_obj_t *body = lv_obj_create(ADB_UI.sheet);
    lv_obj_remove_style_all(body);
    lv_obj_set_size(body, ADB_UI.W, ADB_UI.H - 96);
    lv_obj_set_pos(body, 0, 96);
    lv_obj_set_style_pad_hor(body, AOS_UI_PAD, 0);
    lv_obj_set_style_pad_bottom(body, 24, 0);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(body, 14, 0);
    lv_obj_set_scroll_dir(body, LV_DIR_VER);
    lv_obj_add_flag(body, LV_OBJ_FLAG_CLICKABLE);
    return body;
}

static lv_obj_t *s_text_ta;
static void (*s_text_done)(const char *);

static void text_later(void *arg)
{
    (void)arg;
    char v[256];
    snprintf(v, sizeof v, "%s", s_text_ta ? lv_textarea_get_text(s_text_ta) : "");
    void (*done)(const char *) = s_text_done;
    s_text_done = NULL;
    adb_sheet_close();
    s_text_ta = NULL;
    if (done) done(v);
}

static void text_cb(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_CANCEL) {
        s_text_done = NULL;
        lv_async_call(text_later, NULL);
    } else if (c == LV_EVENT_READY) {
        /* the keyboard keeps using itself after this event: close later */
        lv_async_call(text_later, NULL);
    }
}

void adb_text_entry(const char *title, const char *value, const char *hint, lv_keyboard_mode_t mode,
                    void (*done)(const char *))
{
    lv_obj_t *body = adb_sheet_open(title);
    s_text_done = done;
    s_text_ta = lv_textarea_create(body);
    lv_textarea_set_one_line(s_text_ta, true);
    lv_textarea_set_max_length(s_text_ta, 200);
    lv_textarea_set_text(s_text_ta, value ? value : "");
    if (hint) lv_textarea_set_placeholder_text(s_text_ta, hint);
    lv_obj_set_size(s_text_ta, LV_PCT(100), 88);
    lv_obj_set_style_text_font(s_text_ta, &aos_mono_22, 0);
    lv_obj_set_style_bg_color(s_text_ta, AOS_C_CARD, 0);
    lv_obj_set_style_text_color(s_text_ta, AOS_C_TEXT, 0);
    lv_obj_set_style_border_width(s_text_ta, 0, 0);
    lv_obj_set_style_radius(s_text_ta, 20, 0);
    lv_obj_set_style_pad_all(s_text_ta, 24, 0);
    lv_obj_t *kb = lv_keyboard_create(ADB_UI.sheet);
    lv_obj_set_size(kb, ADB_UI.W, ADB_UI.land ? ADB_UI.H / 2 : ADB_UI.H * 2 / 5);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    aos_keyboard_style(kb, aos_font_body);
    lv_keyboard_set_mode(kb, mode);
    lv_keyboard_set_textarea(kb, s_text_ta);
    lv_obj_add_event_cb(kb, text_cb, LV_EVENT_ALL, NULL);
}

static void (*s_confirm_done)(void *);
static void *s_confirm_ud;

static void confirm_yes(lv_event_t *e)
{
    (void)e;
    void (*done)(void *) = s_confirm_done;
    void *ud = s_confirm_ud;
    adb_sheet_close();
    if (done) done(ud);
}

void adb_confirm(const char *title, const char *text, const char *yes, void (*done)(void *), void *ud)
{
    lv_obj_t *body = adb_sheet_open(title);
    s_confirm_done = done;
    s_confirm_ud = ud;
    lv_obj_t *l = aos_label(body, text, aos_font_body, AOS_C_TEXT);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_t *row = lv_obj_create(body);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, 12, 0);
    lv_obj_set_style_pad_top(row, 16, 0);
    lv_obj_t *no = adb_btn(row, NULL, _("Cancelar"), sheet_close_cb, NULL);
    lv_obj_set_flex_grow(no, 1);
    lv_obj_t *ok = adb_btn(row, NULL, yes, confirm_yes, NULL);
    lv_obj_set_style_bg_color(ok, AOS_C_RED, 0);
    lv_obj_set_flex_grow(ok, 1);
}

/* ---- picking a file of the card ---- */

static void (*s_pick_done)(const char *);
static char s_pick_names[40][96];

static void pick_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    char path[200];
    const char *dir = adb_card_dir();
    snprintf(path, sizeof path, "%s/%s", dir ? dir : "", s_pick_names[i]);
    void (*done)(const char *) = s_pick_done;
    adb_sheet_close();
    if (done) done(path);
}

static bool ends_with(const char *s, const char *ext)
{
    size_t a = strlen(s), b = strlen(ext);
    return a >= b && !strcasecmp(s + a - b, ext);
}

void adb_pick_file(const char *title, const char *ext, void (*done)(const char *path))
{
    lv_obj_t *body = adb_sheet_open(title);
    s_pick_done = done;
    const char *dir = adb_card_dir();
    char where[160];
    if (ext[0]) snprintf(where, sizeof where, _("Los archivos %s de la carpeta %s de la tarjeta:"), ext, "/" ADB_DIR);
    else snprintf(where, sizeof where, _("Los archivos de la carpeta %s de la tarjeta:"), "/" ADB_DIR);
    lv_obj_t *l = aos_label(body, where, aos_font_small, AOS_C_DIM);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    int n = 0;
    DIR *d = dir ? opendir(dir) : NULL;
    if (d) {
        struct dirent *de;
        while ((de = readdir(d)) && n < 40) {
            if (de->d_name[0] == '.' || !ends_with(de->d_name, ext)) continue;
            snprintf(s_pick_names[n], sizeof s_pick_names[n], "%.95s", de->d_name);
            n++;
        }
        closedir(d);
    }
    for (int i = 0; i < n; i++) {
        char p[300], sz[24] = "";
        struct stat st;
        snprintf(p, sizeof p, "%s/%s", dir, s_pick_names[i]);
        if (!stat(p, &st)) adb_fmt_size((uint32_t)st.st_size, false, sz, sizeof sz);
        lv_obj_t *row = adb_card(body);
        lv_obj_set_size(row, LV_PCT(100), 76);
        lv_obj_set_style_pad_ver(row, 0, 0);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(row, pick_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *nm = aos_label(row, s_pick_names[i], aos_font_body, AOS_C_TEXT);
        lv_obj_set_width(nm, LV_PCT(70));
        lv_label_set_long_mode(nm, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_align(nm, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_align(aos_label(row, sz, aos_font_small, AOS_C_DIM), LV_ALIGN_RIGHT_MID, 0, 0);
        aos_make_decorative(nm);
    }
    if (!n) {
        char none[200];
        if (ext[0])
            snprintf(none, sizeof none, _("No hay archivos %s. Copialos a /%s en la tarjeta, o subilos desde el portal."),
                     ext, ADB_DIR);
        else snprintf(none, sizeof none, _("No hay archivos en /%s de la tarjeta."), ADB_DIR);
        lv_obj_t *x = aos_label(body, none, aos_font_body, AOS_C_TEXT);
        lv_obj_set_width(x, LV_PCT(100));
        lv_label_set_long_mode(x, LV_LABEL_LONG_MODE_WRAP);
    }
}

/* ---- the connection ---- */

static bool adb_online(void) { return adb_conn_state() == ADB_ONLINE; }

const char *adb_why_text(const char *why)
{
    if (!strcmp(why, "dns")) return _("no se encontró esa dirección");
    if (!strcmp(why, "refused")) return _("nadie contesta en ese puerto");
    if (!strcmp(why, "timeout")) return _("no contesta");
    if (!strcmp(why, "slots")) return _("no quedan conexiones libres en la placa");
    if (!strcmp(why, "nokey")) return _("la clave de la placa no está lista");
    if (!strcmp(why, "tls")) return _("pide emparejar con código (Android 11+): usá adb tcpip 5555");
    if (!strcmp(why, "noanswer")) return _("no es un ADB");
    if (!strcmp(why, "garbled")) return _("el dispositivo mandó algo que no se entiende");
    if (!strcmp(why, "busy")) return _("otra app tiene el aparato");
    if (!strcmp(why, "claim")) return _("no se pudo tomar la interfaz USB");
    if (!strcmp(why, "gone")) return _("se cortó");
    return why;
}

static void conn_btn_cb(lv_event_t *e)
{
    (void)e;
    adb_conn_info_t ai;
    adb_conn_info(&ai);
    int fs = adb_fb_state();
    if (ai.state == ADB_ONLINE || ai.state == ADB_CONNECTING || ai.state == ADB_AUTH || fs == ADB_ONLINE) {
        if (ai.usb && ai.state != ADB_OFF) adb_usb_forget(ai.usb_addr);
        adb_fb_info_t fi;
        adb_fb_info(&fi);
        if (fi.usb && fs == ADB_ONLINE) adb_usb_forget(fi.usb_addr);
        adb_lock();
        bool busy = ADB_JOBS.job != ADB_JOB_NONE;
        adb_unlock();
        if (busy) {
            /* the job is using the connection: it stops first */
            adb_job_cancel();
            aos_ui_toast(_("Cancelando lo que está haciendo: probá de nuevo en un momento"), 2000);
            return;
        }
        adb_log_stop();
        adb_shell_stop();
        adb_conn_disconnect();
        if (fs == ADB_ONLINE) adb_fb_disconnect();
        adb_ui_rebuild();
    } else {
        adb_conn_sheet();
    }
}

static void conn_card_cb(lv_event_t *e)
{
    (void)e;
    adb_conn_sheet();
}

void adb_ui_status(void)
{
    if (!ADB_UI.status) return;
    adb_conn_info_t ai;
    adb_conn_info(&ai);
    adb_fb_info_t fi;
    adb_fb_info(&fi);
    adb_lock();
    int job = ADB_JOBS.job;
    const char *jk = ADB_JOBS.job_key;
    char jarg[96];
    snprintf(jarg, sizeof jarg, "%s", ADB_JOBS.job_arg);
    uint32_t done = ADB_JOBS.done, total = ADB_JOBS.total;
    bool making = ADB_JOBS.key_making;
    const char *lk = ADB_JOBS.last_key;
    bool lok = ADB_JOBS.last_ok;
    char ldet[160];
    snprintf(ldet, sizeof ldet, "%s", ADB_JOBS.last_detail);
    adb_unlock();

    char buf[300];
    lv_color_t dot = AOS_C_DIM;
    if (fi.state == ADB_ONLINE) {
        snprintf(buf, sizeof buf, _("Bootloader (fastboot) · %s"), fi.where);
        dot = AOS_C_ORANGE;
    } else if (ai.state == ADB_ONLINE) {
        snprintf(buf, sizeof buf, "%s · %s", ai.model[0] ? ai.model : _("Dispositivo"), ai.where);
        dot = AOS_C_GREEN;
    } else if (ai.state == ADB_CONNECTING) {
        snprintf(buf, sizeof buf, _("Conectando · %s"), ai.where);
        dot = AOS_C_YELLOW;
    } else if (ai.state == ADB_AUTH) {
        snprintf(buf, sizeof buf, _("Esperando permiso en el dispositivo · %s"), ai.where);
        dot = AOS_C_YELLOW;
    } else {
        snprintf(buf, sizeof buf, "%s", _("Sin dispositivo · tocá para conectar"));
    }
    lv_label_set_text(ADB_UI.conn_lbl, buf);
    lv_obj_set_style_bg_color(ADB_UI.conn_dot, dot, 0);
    bool up = ai.state == ADB_ONLINE || ai.state == ADB_CONNECTING || ai.state == ADB_AUTH || fi.state == ADB_ONLINE;
    lv_label_set_text(ADB_UI.conn_btn_lbl, up ? _("Desconectar") : _("Conectar"));
    lv_obj_set_style_bg_color(ADB_UI.conn_btn, up ? AOS_C_CARD2 : AOS_C_GREEN, 0);

    lv_color_t col = AOS_C_DIM;
    if (making) {
        snprintf(buf, sizeof buf, "%s", _("Creando la clave RSA de la placa: unos segundos, una sola vez"));
    } else if (job != ADB_JOB_NONE && jk) {
        int n = snprintf(buf, sizeof buf, _(jk), jarg);
        if (total) n += snprintf(buf + n, sizeof buf - n, " · %u %%", (unsigned)((uint64_t)done * 100 / total));
        else if (done) {
            char sz[24];
            adb_fmt_size(done, false, sz, sizeof sz);
            snprintf(buf + n, sizeof buf - n, " · %s", sz);
        }
        col = AOS_C_ACCENT;
    } else if (ai.state == ADB_AUTH) {
        snprintf(buf, sizeof buf, "%s", _("En el dispositivo: «¿Permitir la depuración USB?» → Permitir (y «Siempre»)"));
        col = AOS_C_YELLOW;
    } else if (ai.state == ADB_FAILED && ai.why[0]) {
        snprintf(buf, sizeof buf, _("No se pudo conectar: %s"), adb_why_text(ai.why));
        col = AOS_C_RED;
    } else if (lk) {
        snprintf(buf, sizeof buf, _(lk), ldet);
        if (!strstr(lk, "%s") && ldet[0] && !lok) snprintf(buf + strlen(buf), sizeof buf - strlen(buf), ": %s", ldet);
        col = lok ? AOS_C_GREEN : AOS_C_RED;
    } else buf[0] = 0;
    lv_label_set_text(ADB_UI.status, buf);
    lv_obj_set_style_text_color(ADB_UI.status, col, 0);
}

/* ---- the connection sheet ---- */

static void usb_connect_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    adb_lock();
    adb_usbdev_t d = ADB_JOBS.usb[i];
    bool ok_i = i < ADB_JOBS.nusb, busy = ADB_JOBS.job != ADB_JOB_NONE;
    adb_unlock();
    if (!ok_i) return;
    if (busy) {
        aos_ui_toast(_("Esperá a que termine lo que está haciendo"), 1800);
        return;
    }
    adb_log_stop();
    adb_shell_stop();
    adb_conn_disconnect();
    adb_fb_disconnect();
    if (d.kind == ADB_USB_ADB) {
        if (!adb_conn_connect_usb(&d)) aos_ui_toast(_("La clave de la placa todavía no está lista"), 2000);
    } else {
        char why[32];
        if (!adb_fb_connect_usb(&d, why, sizeof why)) aos_ui_toast(adb_why_text(why), 2500);
    }
    adb_sheet_close();
    adb_ui_rebuild();
}

static void parse_hostport(const char *v, char *host, int hcap, int *port, int def)
{
    snprintf(host, hcap, "%s", v);
    *port = def;
    char *c = strrchr(host, ':');
    if (c && !strchr(c + 1, ':')) {
        *c = 0;
        int p = atoi(c + 1);
        if (p > 0 && p < 65536) *port = p;
    }
}

static void wifi_adb_done(const char *v)
{
    if (!v[0]) return;
    aos_hal_pref_set_str("adb_host", v);
    char host[80];
    int port;
    parse_hostport(v, host, sizeof host, &port, ADB_PORT);
    adb_log_stop();
    adb_shell_stop();
    adb_conn_disconnect();
    adb_fb_disconnect();
    if (!adb_conn_connect_tcp(host, port)) aos_ui_toast(_("La clave de la placa todavía no está lista"), 2000);
    adb_ui_rebuild();
}

/* fastboot over the network blocks while it connects: in the job thread */
static void wifi_fb_done(const char *v)
{
    if (!v[0]) return;
    aos_hal_pref_set_str("adb_fbhost", v);
    char host[80];
    int port;
    parse_hostport(v, host, sizeof host, &port, ADB_FB_PORT);
    adb_log_stop();
    adb_shell_stop();
    adb_conn_disconnect();
    if (!adb_job(ADB_JOB_FB_CONNECT, host, NULL, port, 0))
        aos_ui_toast(_("Esperá a que termine lo que está haciendo"), 1800);
    adb_ui_rebuild();
}

static void wifi_adb_cb(lv_event_t *e)
{
    (void)e;
    char last[80] = "";
    aos_hal_pref_get_str("adb_host", last, sizeof last);
    adb_text_entry(_("Dirección del dispositivo"), last, "192.168.0.20", LV_KEYBOARD_MODE_TEXT_LOWER, wifi_adb_done);
}

static void wifi_fb_cb(lv_event_t *e)
{
    (void)e;
    char last[80] = "";
    aos_hal_pref_get_str("adb_fbhost", last, sizeof last);
    adb_text_entry(_("Dirección del bootloader"), last, "192.168.0.20:5554", LV_KEYBOARD_MODE_TEXT_LOWER, wifi_fb_done);
}

static void newkey_yes(void *ud)
{
    (void)ud;
    adb_log_stop();
    adb_shell_stop();
    adb_conn_disconnect();
    if (!adb_job(ADB_JOB_NEWKEY, NULL, NULL, 0, 0)) aos_ui_toast(_("Esperá a que termine lo que está haciendo"), 1800);
    adb_ui_rebuild();
}

static void newkey_cb(lv_event_t *e)
{
    (void)e;
    adb_confirm(_("Clave nueva"),
                _("La placa se olvida de su clave y hace otra. Cada dispositivo va a volver a preguntar si la deja "
                  "depurar; la vieja se puede quitar en el dispositivo con «Revocar autorizaciones de depuración USB»."),
                _("Hacer otra"), newkey_yes, NULL);
}

static lv_obj_t *section(lv_obj_t *body, const char *text)
{
    lv_obj_t *l = aos_label(body, text, aos_font_small, AOS_C_DIM);
    lv_obj_set_style_pad_top(l, 10, 0);
    return l;
}

static lv_obj_t *para(lv_obj_t *parent, const char *text, const lv_font_t *f, lv_color_t c)
{
    lv_obj_t *l = aos_label(parent, text, f, c);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    return l;
}

void adb_conn_sheet(void)
{
    lv_obj_t *body = adb_sheet_open(_("Conexión"));
    section(body, _("POR USB"));
    adb_lock();
    int n = ADB_JOBS.nusb;
    adb_usbdev_t usb[4];
    memcpy(usb, ADB_JOBS.usb, sizeof usb);
    adb_unlock();
    for (int i = 0; i < n; i++) {
        lv_obj_t *row = adb_card(body);
        lv_obj_set_size(row, LV_PCT(100), 84);
        lv_obj_set_style_pad_ver(row, 0, 0);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(row, usb_connect_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *g = aos_label(row, AOS_SYM_USB, &aos_sym_28, usb[i].kind == ADB_USB_ADB ? AOS_C_GREEN : AOS_C_ORANGE);
        lv_obj_align(g, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_t *nm = aos_label(row, usb[i].name, aos_font_body, AOS_C_TEXT);
        lv_obj_set_width(nm, LV_PCT(62));
        lv_label_set_long_mode(nm, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_align(nm, LV_ALIGN_LEFT_MID, 48, 0);
        lv_obj_align(aos_label(row, usb[i].kind == ADB_USB_ADB ? "ADB" : "fastboot", aos_font_small, AOS_C_DIM),
                     LV_ALIGN_RIGHT_MID, 0, 0);
        aos_make_decorative(g);
        aos_make_decorative(nm);
    }
    if (!n)
        para(body, aos_hal_usb_host_on()
                       ? _("No hay ningún dispositivo Android en el USB. En el dispositivo: Opciones de desarrollador → Depuración "
                           "USB, y el cable a la placa (el host USB en el conector OTG o en el header).")
                       : _("El host USB de la placa está apagado: prendelo en Ajustes → USB."),
             aos_font_small, AOS_C_TEXT);

    section(body, _("POR WI-FI"));
    para(body, _("Con el dispositivo por USB, «Pasar a Wi-Fi» en la Ficha lo deja escuchando en el puerto 5555 (lo mismo "
                 "que adb tcpip 5555). La depuración inalámbrica con código de Android 11 no está todavía."),
         aos_font_small, AOS_C_DIM);
    lv_obj_t *row = lv_obj_create(body);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_gap(row, 12, 0);
    lv_obj_set_flex_grow(adb_btn(row, AOS_SYM_WIFI, _("ADB por Wi-Fi"), wifi_adb_cb, NULL), 1);
    lv_obj_set_flex_grow(adb_btn(row, AOS_SYM_WIFI, _("Fastboot por red"), wifi_fb_cb, NULL), 1);

    section(body, _("LA CLAVE DE LA PLACA"));
    adb_lock();
    bool ready = ADB_JOBS.key_ready, making = ADB_JOBS.key_making;
    char fp[52];
    snprintf(fp, sizeof fp, "%s", ADB_JOBS.key_fp);
    adb_unlock();
    char txt[200];
    if (making) snprintf(txt, sizeof txt, "%s", _("Creándola: unos segundos."));
    else if (ready)
        snprintf(txt, sizeof txt, _("RSA 2048. El dispositivo la muestra con esta huella:\n%s"), fp);
    else snprintf(txt, sizeof txt, "%s", _("No hay clave."));
    lv_obj_t *kl = para(body, txt, aos_font_small, AOS_C_TEXT);
    lv_obj_set_style_text_line_space(kl, 6, 0);
    lv_obj_t *nk = adb_btn(body, AOS_SYM_RESTART, _("Hacer otra clave"), newkey_cb, NULL);
    lv_obj_set_width(nk, LV_PCT(100));
}

/* ---- tabs ---- */

static void tab_cb(lv_event_t *e) { adb_ui_set_tab((int)(intptr_t)lv_event_get_user_data(e)); }

void adb_ui_set_tab(int tab)
{
    if (ADB_UI.tab == ADB_TAB_SHELL && tab != ADB_TAB_SHELL) aos_ui_hwkbd_handler(NULL);
    ADB_UI.tab = tab;
    aos_hal_pref_set_i32("adb_tab", tab);
    for (int i = 0; i < ADB_TAB_COUNT && ADB_UI.tabs[i]; i++) {
        lv_obj_set_style_bg_color(ADB_UI.tabs[i], i == tab ? AOS_C_ACCENT : AOS_C_CARD, 0);
        lv_obj_set_style_text_color(lv_obj_get_child(ADB_UI.tabs[i], 0), i == tab ? lv_color_white() : AOS_C_DIM, 0);
    }
    lv_obj_clean(ADB_UI.content);
    lv_obj_update_layout(ADB_UI.content);
    switch (tab) {
    case ADB_TAB_INFO: adb_info_build(ADB_UI.content); break;
    case ADB_TAB_LOG: adb_log_build(ADB_UI.content); break;
    case ADB_TAB_SHELL: adb_shell_build(ADB_UI.content); break;
    case ADB_TAB_FILES: adb_files_build(ADB_UI.content); break;
    case ADB_TAB_APPS: adb_apps_build(ADB_UI.content); break;
    default: adb_screen_build(ADB_UI.content); break;
    }
}

/* nothing connected: how to */
static void empty_build(lv_obj_t *p)
{
    lv_obj_t *col = lv_obj_create(p);
    lv_obj_remove_style_all(col);
    lv_obj_set_size(col, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(col, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(col, 18, 0);
    lv_obj_set_scroll_dir(col, LV_DIR_VER);
    lv_obj_add_flag(col, LV_OBJ_FLAG_CLICKABLE);
    aos_label(col, AOS_SYM_CELLPHONE_SCREENSHOT, &aos_sym_72, AOS_C_DIM);
    int st = adb_conn_state();
    const char *t = st == ADB_AUTH ? _("Mirá el dispositivo")
                  : st == ADB_CONNECTING ? _("Conectando…") : _("Enchufá un teléfono o una tablet Android");
    aos_label(col, t, aos_font_title, AOS_C_TEXT);
    lv_obj_t *l = aos_label(col,
                            st == ADB_AUTH
                                ? _("Pregunta si deja que esta computadora lo depure. Tocá «Permitir»; con «Permitir "
                                    "siempre desde esta computadora» no vuelve a preguntar. La huella que muestra es "
                                    "la de la clave de la placa, en Conexión.")
                                : _("1. En el dispositivo, Ajustes → Acerca del teléfono (o de la tablet): tocá siete veces «Número de "
                                    "compilación».\n2. En Opciones de desarrollador, prendé «Depuración USB».\n3. El "
                                    "cable a la placa: se conecta sola y el dispositivo pregunta una vez.\n\nPor Wi-Fi o "
                                    "al bootloader: tocá la barra de arriba."),
                            aos_font_body, AOS_C_DIM);
    lv_obj_set_width(l, LV_PCT(92));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_line_space(l, 8, 0);
}

static int want_mode(void)
{
    if (adb_fb_state() == ADB_ONLINE) return 1;
    if (adb_online()) return 0;
    return 2;
}

static void timer_cb(lv_timer_t *t)
{
    (void)t;
    static uint32_t ticks, last_state = 99;
    ticks++;
    adb_log_pump();
    adb_shell_pump();
    adb_web_pump();
    int mode = want_mode();
    uint32_t st = (uint32_t)adb_conn_state() * 10 + (uint32_t)adb_fb_state();
    if (mode != ADB_UI.mode || (mode == 2 && st != last_state)) {
        last_state = st;
        if (mode != 0) {
            adb_log_stop();
            adb_shell_stop();
        }
        if (!ADB_UI.sheet) adb_ui_rebuild();
    }
    if (ADB_UI.boot_click) {
        ADB_UI.boot_click = false;
        if (ADB_UI.mode == 0 && ADB_UI.tab == ADB_TAB_SCREEN) adb_job(ADB_JOB_SHOT, NULL, NULL, ADB_UI.cw, ADB_UI.ch - 90);
    }
    if (ticks % 2 == 0) adb_ui_status();
    if (ADB_UI.sheet) return;
    if (ADB_UI.mode == 1) {
        adb_fb_refresh(false);
        return;
    }
    if (ADB_UI.mode != 0) return;
    switch (ADB_UI.tab) {
    case ADB_TAB_INFO: adb_info_refresh(false); break;
    case ADB_TAB_LOG: adb_log_refresh(); break;
    case ADB_TAB_SHELL: adb_shell_refresh(); break;
    case ADB_TAB_FILES: adb_files_refresh(false); break;
    case ADB_TAB_APPS: adb_apps_refresh(false); break;
    default: adb_screen_refresh(false); break;
    }
}

void adb_ui_rebuild(void)
{
    lv_obj_t *root = ADB_UI.root;
    adb_sheet_close();
    aos_ui_hwkbd_handler(NULL);
    lv_obj_clean(root);
    memset(ADB_UI.tabs, 0, sizeof ADB_UI.tabs);
    ADB_UI.W = lv_obj_get_width(root);
    ADB_UI.H = lv_obj_get_height(root);
    ADB_UI.land = ADB_UI.W > ADB_UI.H;
    ADB_UI.mode = want_mode();
    const int32_t pad = 16;
    lv_obj_set_style_bg_color(root, lv_color_hex(0x0B0E12), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *bar = lv_obj_create(root);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, ADB_UI.W - 2 * pad, 72);
    lv_obj_set_pos(bar, pad, 8);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_gap(bar, 10, 0);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *conn = lv_obj_create(bar);
    lv_obj_remove_style_all(conn);
    lv_obj_set_height(conn, 72);
    lv_obj_set_flex_grow(conn, 1);
    lv_obj_set_style_radius(conn, 20, 0);
    lv_obj_set_style_bg_color(conn, AOS_C_CARD, 0);
    lv_obj_set_style_bg_opa(conn, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(conn, 18, 0);
    lv_obj_add_flag(conn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(conn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(conn, conn_card_cb, LV_EVENT_CLICKED, NULL);
    ADB_UI.conn_dot = lv_obj_create(conn);
    lv_obj_remove_style_all(ADB_UI.conn_dot);
    lv_obj_set_size(ADB_UI.conn_dot, 18, 18);
    lv_obj_set_style_radius(ADB_UI.conn_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(ADB_UI.conn_dot, LV_OPA_COVER, 0);
    lv_obj_align(ADB_UI.conn_dot, LV_ALIGN_LEFT_MID, 0, 0);
    ADB_UI.conn_lbl = aos_label(conn, "", aos_font_small, AOS_C_TEXT);
    lv_label_set_long_mode(ADB_UI.conn_lbl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_size(ADB_UI.conn_lbl, LV_PCT(92), lv_font_get_line_height(aos_font_small));
    lv_obj_align(ADB_UI.conn_lbl, LV_ALIGN_LEFT_MID, 32, 0);
    aos_make_decorative(ADB_UI.conn_dot);
    aos_make_decorative(ADB_UI.conn_lbl);
    ADB_UI.conn_btn = adb_btn(bar, NULL, _("Conectar"), conn_btn_cb, NULL);
    ADB_UI.conn_btn_lbl = lv_obj_get_child(ADB_UI.conn_btn, 0);
    int32_t y = 8 + 72 + 8;

    int32_t lh = lv_font_get_line_height(aos_font_caption);
    ADB_UI.status = aos_label(root, "", aos_font_caption, AOS_C_DIM);
    lv_obj_set_size(ADB_UI.status, ADB_UI.W - 2 * pad, lh);
    lv_label_set_long_mode(ADB_UI.status, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(ADB_UI.status, pad, y);
    y += lh + 10;

    if (ADB_UI.mode == 0) {
        int32_t tw = (ADB_UI.W - 2 * pad - (ADB_TAB_COUNT - 1) * 8) / ADB_TAB_COUNT;
        for (int i = 0; i < ADB_TAB_COUNT; i++) {
            lv_obj_t *t = lv_obj_create(root);
            lv_obj_remove_style_all(t);
            lv_obj_set_size(t, tw, 60);
            lv_obj_set_pos(t, pad + i * (tw + 8), y);
            lv_obj_set_style_radius(t, 16, 0);
            lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
            lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_remove_flag(t, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_add_event_cb(t, tab_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
            lv_obj_t *l = aos_label(t, _(TAB_NAME[i]), ADB_UI.land ? aos_font_small : aos_font_caption, AOS_C_TEXT);
            lv_obj_center(l);
            ADB_UI.tabs[i] = t;
        }
        y += 60 + 12;
    }

    ADB_UI.cw = ADB_UI.W - 2 * pad;
    ADB_UI.ch = ADB_UI.H - y - 12;
    ADB_UI.content = lv_obj_create(root);
    lv_obj_remove_style_all(ADB_UI.content);
    lv_obj_set_pos(ADB_UI.content, pad, y);
    lv_obj_set_size(ADB_UI.content, ADB_UI.cw, ADB_UI.ch);
    lv_obj_remove_flag(ADB_UI.content, LV_OBJ_FLAG_SCROLLABLE);

    if (ADB_UI.mode == 0) adb_ui_set_tab(ADB_UI.tab);
    else if (ADB_UI.mode == 1) adb_fb_build(ADB_UI.content);
    else empty_build(ADB_UI.content);
    adb_ui_status();
}

/* ---- the portal's page: the live channel ---- */

void adb_web_pump(void)
{
    char msg[AOS_LIVE_MSG_MAX + 1];
    int n;
    while ((n = aos_hal_live_take(ADB_ID, msg, sizeof msg - 1)) > 0) {
        msg[n] = 0;
        if (!strncmp(msg, "sh ", 3) || !strcmp(msg, "sh")) {
            /* a line, with its Enter */
            if (adb_online()) {
                char line[AOS_LIVE_MSG_MAX + 2];
                snprintf(line, sizeof line, "%s\n", n > 3 ? msg + 3 : "");
                adb_shell_send(line);
            }
        } else if (!strncmp(msg, "shraw ", 6)) {
            /* bytes in hex: ^C is "03" */
            char raw[256];
            int k = 0;
            for (const char *h = msg + 6; h[0] && h[1] && k < (int)sizeof raw - 1; h += 2) {
                unsigned v;
                if (sscanf(h, "%2x", &v) != 1) break;
                raw[k++] = (char)v;
            }
            raw[k] = 0;
            if (adb_online() && k) adb_shell_send(raw);
        } else if (!strcmp(msg, "log start")) {
            if (adb_online() && !adb_log_running()) adb_log_start();
        } else if (!strcmp(msg, "log stop")) {
            adb_log_stop();
        }
    }
    static uint32_t last;
    uint32_t now = adb_now_ms();
    if (aos_hal_live_idle_ms(ADB_ID) > 10000 || now - last < 400) return;
    last = now;
    adb_conn_info_t ai;
    adb_conn_info(&ai);
    char st[300];
    snprintf(st, sizeof st, "{\"state\":%d,\"fastboot\":%s,\"model\":\"%.40s\",\"where\":\"%.40s\",\"log\":%s}",
             ai.state, adb_fb_state() == ADB_ONLINE ? "true" : "false", ai.model, ai.where,
             adb_log_running() ? "true" : "false");
    aos_hal_live_put(ADB_ID, "st", "application/json", st, strlen(st));
    char *txt = NULL;
    int len = 0;
    adb_log_web_text(&txt, &len);
    if (txt) {
        aos_hal_live_put(ADB_ID, "log", "text/plain; charset=utf-8", txt, len);
        free(txt);
    }
    txt = NULL;
    adb_shell_web_text(&txt, &len);
    if (txt) {
        aos_hal_live_put(ADB_ID, "con", "text/plain; charset=utf-8", txt, len);
        free(txt);
    }
}

/* ---- the app ---- */

static void *create(aos_app_t *self, lv_obj_t *root)
{
    (void)self;
    memset(&ADB_UI, 0, sizeof ADB_UI);
    int32_t v;
    if (aos_hal_pref_get_i32("adb_tab", &v) && v >= 0 && v < ADB_TAB_COUNT) ADB_UI.tab = v;
    ADB_UI.root = root;
    adb_set_auto(true);
    adb_svc_start();
    adb_card_dir();
    adb_ui_rebuild();
    ADB_UI.timer = lv_timer_create(timer_cb, 200, NULL);
    return &ADB_UI;
}

static void destroy(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    if (ADB_UI.timer) lv_timer_delete(ADB_UI.timer);
    ADB_UI.timer = NULL;
    aos_ui_hwkbd_handler(NULL);
    adb_log_stop();
    adb_shell_stop();
    adb_svc_stop();
    adb_log_free();
    adb_shell_free();
    adb_screen_free();
    aos_hal_live_clear(ADB_ID);
    ADB_UI.sheet = NULL;
    ADB_UI.status = NULL;
}

static bool resize(aos_app_t *self, void *inst, lv_obj_t *root)
{
    (void)self;
    (void)inst;
    ADB_UI.root = root;
    adb_ui_rebuild();
    return true;
}

static void show(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    if (ADB_UI.timer) lv_timer_resume(ADB_UI.timer);
}

static void hide(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    /* logcat and the console keep reading in the background: the timer
     * keeps going */
}

static bool back(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    if (ADB_UI.sheet) {
        adb_sheet_close();
        return true;
    }
    return false;
}

static bool button(aos_app_t *self, void *inst, int action)
{
    (void)self;
    (void)inst;
    if (action != AOS_BUTTON_CLICK) return action == AOS_BUTTON_PRESS && ADB_UI.mode == 0 && ADB_UI.tab == ADB_TAB_SCREEN;
    if (ADB_UI.mode != 0 || ADB_UI.tab != ADB_TAB_SCREEN) return false;
    ADB_UI.boot_click = true;           /* a new capture, in the next timer round */
    return true;
}

static bool init(aos_app_t *app)
{
    app->desc.id       = "aos.adb";
    app->desc.name     = "ADB";
    app->desc.icon     = AOS_SYM_CELLPHONE_SCREENSHOT;
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0x4B5BD6;
    app->desc.color_b  = 0x1E2466;
    app->desc.flags    = AOS_APP_FLAG_KEEP;
    app->desc.order    = 126;
    aos_icon_set_ops(app, ADB_ICON, sizeof ADB_ICON);

    app->create  = create;
    app->destroy = destroy;
    app->resize  = resize;
    app->show    = show;
    app->hide    = hide;
    app->back    = back;
    app->button  = button;
    return true;
}

AOS_APP_ENTRY(init);
