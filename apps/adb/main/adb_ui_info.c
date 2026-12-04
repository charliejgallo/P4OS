/*
 * P4OS - ADB: the Ficha tab, what the phone is (adb.h).
 *
 * All of it comes from one shell command (getprop, dumpsys battery, df,
 * ip, wm, uptime: adb_job.c), asked when the tab opens on a new connection
 * and with Actualizar. Under it, the reboots and "Pasar a Wi-Fi", which is
 * adb tcpip 5555 and then a connection to the phone's address.
 */
#include "adb.h"

#include "aos_i18n.h"
#include "aos_mono.h"
#include "aos_sys_glyphs.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <stdio.h>
#include <string.h>

static uint32_t s_seen_seq, s_asked_conn;
static lv_obj_t *s_col;

static lv_obj_t *tile(lv_obj_t *parent, int32_t w, const char *glyph, const char *title, const char *value,
                      const char *sub)
{
    lv_obj_t *c = adb_card(parent);
    lv_obj_set_size(c, w, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(c, 6, 0);
    lv_obj_t *top = lv_obj_create(c);
    lv_obj_remove_style_all(top);
    lv_obj_set_size(top, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(top, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(top, 8, 0);
    aos_label(top, glyph, &aos_sym_28, AOS_C_DIM);
    aos_label(top, title, aos_font_caption, AOS_C_DIM);
    lv_obj_t *v = aos_label(c, value, aos_font_body, AOS_C_TEXT);
    lv_obj_set_width(v, LV_PCT(100));
    lv_label_set_long_mode(v, LV_LABEL_LONG_MODE_WRAP);
    if (sub && sub[0]) {
        lv_obj_t *s = aos_label(c, sub, aos_font_caption, AOS_C_DIM);
        lv_obj_set_width(s, LV_PCT(100));
        lv_label_set_long_mode(s, LV_LABEL_LONG_MODE_WRAP);
    }
    return c;
}

static void refresh_cb(lv_event_t *e)
{
    (void)e;
    if (!adb_job(ADB_JOB_INFO, NULL, NULL, 0, 0)) aos_ui_toast(_("Esperá a que termine lo que está haciendo"), 1500);
}

static void reboot_yes(void *ud)
{
    const char *to = ud;
    adb_job(ADB_JOB_REBOOT, to, NULL, 0, 0);
}

static void reboot_cb(lv_event_t *e)
{
    const char *to = lv_event_get_user_data(e);
    const char *title = !to[0] ? _("Reiniciar el dispositivo") : !strcmp(to, "recovery") ? _("Reiniciar en recovery")
                      : _("Reiniciar en el bootloader");
    const char *text = !to[0] ? _("El dispositivo se reinicia y la conexión se corta hasta que vuelva a arrancar.")
                     : !strcmp(to, "recovery")
                         ? _("Arranca en el modo de recuperación. Desde ahí se vuelve con «Reboot system now».")
                         : _("Arranca en el bootloader: por USB la placa lo toma sola y muestra fastboot.");
    adb_confirm(title, text, _("Reiniciar"), reboot_yes, (void *)to);
}

static void tcpip_yes(void *ud)
{
    (void)ud;
    if (!adb_job(ADB_JOB_TCPIP, NULL, NULL, 0, 0)) aos_ui_toast(_("Esperá a que termine lo que está haciendo"), 1500);
}

static void tcpip_cb(lv_event_t *e)
{
    (void)e;
    adb_confirm(_("Pasar a Wi-Fi"),
                _("El dispositivo deja de hablar por el cable y escucha ADB en el puerto 5555 de su Wi-Fi, hasta que se "
                  "reinicie. La placa se conecta sola a su dirección; después se puede desenchufar."),
                _("Pasar"), tcpip_yes, NULL);
}

static void build_body(void)
{
    if (!s_col) return;
    lv_obj_clean(s_col);
    adb_lock();
    adb_info_t in = ADB_JOBS.info;
    adb_unlock();
    adb_conn_info_t ai;
    adb_conn_info(&ai);
    int32_t w = ADB_UI.cw;          /* s_col may not be laid out yet */
    char a[160], b[200];

    /* who it is */
    lv_obj_t *head = adb_card(s_col);
    lv_obj_set_size(head, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(head, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(head, 6, 0);
    const char *model = in.model[0] ? in.model : ai.model[0] ? ai.model : _("Dispositivo");
    lv_obj_t *t = aos_label(head, model, aos_font_title, AOS_C_TEXT);
    lv_obj_set_width(t, LV_PCT(100));
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
    if (in.valid) {
        snprintf(a, sizeof a, "%s%s%s", in.maker, in.device[0] ? " · " : "", in.device);
        aos_label(head, a, aos_font_small, AOS_C_DIM);
        int n = snprintf(b, sizeof b, _("Android %s (API %s)"), in.release, in.sdk);
        if (in.patch[0]) snprintf(b + n, sizeof b - n, _(" · parche %s"), in.patch);
        aos_label(head, b, aos_font_body, AOS_C_ACCENT);
    } else {
        aos_label(head, _("Leyendo…"), aos_font_small, AOS_C_DIM);
    }

    if (in.valid) {
        lv_obj_t *grid = lv_obj_create(s_col);
        lv_obj_remove_style_all(grid);
        lv_obj_set_size(grid, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_gap(grid, 12, 0);
        lv_obj_remove_flag(grid, LV_OBJ_FLAG_SCROLLABLE);
        int cols = ADB_UI.land ? 4 : 2;
        int32_t tw = (w - (cols - 1) * 12) / cols;

        if (in.battery >= 0) snprintf(a, sizeof a, "%d %%", in.battery);
        else snprintf(a, sizeof a, "-");
        b[0] = 0;
        int n = 0;
        if (in.bat_status[0]) n += snprintf(b + n, sizeof b - n, "%s", _(in.bat_status));
        if (in.bat_power[0]) n += snprintf(b + n, sizeof b - n, " (%s)", _(in.bat_power));
        if (in.bat_temp >= 0) n += snprintf(b + n, sizeof b - n, _("%s%d,%d °C"), n ? " · " : "", in.bat_temp / 10, in.bat_temp % 10);
        if (in.bat_mv > 0) snprintf(b + n, sizeof b - n, " · %d mV", in.bat_mv);
        tile(grid, tw, in.battery >= 80 ? AOS_SYM_BATTERY : in.battery >= 50 ? AOS_SYM_BATTERY_80
                     : in.battery >= 20 ? AOS_SYM_BATTERY_50 : AOS_SYM_BATTERY_20,
             _("Batería"), a, b);

        if (in.data_total_k) {
            char u[24], tt[24];
            adb_fmt_size(in.data_used_k, true, u, sizeof u);
            adb_fmt_size(in.data_total_k, true, tt, sizeof tt);
            snprintf(a, sizeof a, _("%s de %s"), u, tt);
            snprintf(b, sizeof b, _("%u %% ocupado"), (unsigned)((uint64_t)in.data_used_k * 100 / in.data_total_k));
        } else {
            snprintf(a, sizeof a, "-");
            b[0] = 0;
        }
        lv_obj_t *st = tile(grid, tw, AOS_SYM_DATABASE, _("Almacenamiento"), a, b);
        if (in.data_total_k) {
            lv_obj_t *bar = lv_bar_create(st);
            lv_obj_set_size(bar, LV_PCT(100), 10);
            lv_bar_set_range(bar, 0, 1000);
            lv_bar_set_value(bar, (int32_t)((uint64_t)in.data_used_k * 1000 / in.data_total_k), LV_ANIM_OFF);
            lv_obj_set_style_bg_color(bar, AOS_C_CARD2, 0);
            lv_obj_set_style_bg_color(bar, AOS_C_ACCENT, LV_PART_INDICATOR);
        }

        tile(grid, tw, AOS_SYM_WIFI, _("Dirección"), in.ip[0] ? in.ip : _("sin Wi-Fi"),
             ai.usb ? _("conectado por USB") : _("conectado por Wi-Fi"));
        snprintf(a, sizeof a, "%s", in.screen[0] ? in.screen : "-");
        snprintf(b, sizeof b, in.density[0] ? _("%s ppp") : "%s", in.density);
        tile(grid, tw, AOS_SYM_MONITOR, _("Pantalla"), a, b);
        tile(grid, tw, AOS_SYM_TIMER_OUTLINE, _("Encendido hace"), in.uptime[0] ? in.uptime : "-", NULL);
        tile(grid, tw, AOS_SYM_CHIP, _("Procesador"), in.abi[0] ? in.abi : "-", NULL);
        tile(grid, tw, AOS_SYM_POUND, _("Número de serie"), in.serial[0] ? in.serial : "-", NULL);
        tile(grid, tw, AOS_SYM_PACKAGE_VARIANT, _("Compilación"), in.build[0] ? in.build : "-", NULL);
    }

    lv_obj_t *row = lv_obj_create(s_col);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_gap(row, 12, 0);
    lv_obj_set_style_pad_top(row, 6, 0);
    adb_btn(row, AOS_SYM_RESTART, _("Actualizar"), refresh_cb, NULL);
    if (ai.usb) adb_btn(row, AOS_SYM_WIFI, _("Pasar a Wi-Fi"), tcpip_cb, NULL);
    adb_btn(row, AOS_SYM_POWER, _("Reiniciar"), reboot_cb, (void *)"");
    adb_btn(row, AOS_SYM_DEVELOPER_BOARD, _("Recovery"), reboot_cb, (void *)"recovery");
    adb_btn(row, AOS_SYM_CHIP, _("Bootloader"), reboot_cb, (void *)"bootloader");
}

void adb_info_build(lv_obj_t *p)
{
    s_col = lv_obj_create(p);
    lv_obj_remove_style_all(s_col);
    lv_obj_set_size(s_col, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(s_col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_col, 12, 0);
    lv_obj_set_scroll_dir(s_col, LV_DIR_VER);
    lv_obj_add_flag(s_col, LV_OBJ_FLAG_CLICKABLE);
    adb_forget_on_delete(s_col, &s_col);
    adb_lock();
    s_seen_seq = ADB_JOBS.info_seq;
    adb_unlock();
    build_body();
    adb_info_refresh(true);
}

void adb_info_refresh(bool force)
{
    (void)force;
    if (!s_col) return;
    adb_conn_info_t ai;
    adb_conn_info(&ai);
    /* a new connection asks once */
    if (ai.state == ADB_ONLINE && ai.t_conn != s_asked_conn) {
        if (adb_job(ADB_JOB_INFO, NULL, NULL, 0, 0)) s_asked_conn = ai.t_conn;
    }
    adb_lock();
    uint32_t seq = ADB_JOBS.info_seq;
    adb_unlock();
    if (seq != s_seen_seq) {
        s_seen_seq = seq;
        build_body();
    }
}
