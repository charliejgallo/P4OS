/*
 * P4OS - ADB: the Archivos and Apps tabs (adb.h).
 *
 * Archivos walks the phone's folders with sync's LIST (adb_job.c); a file
 * goes down to the card's adb folder, one of that folder goes up to
 * the folder in view. Apps lists the packages (pm list packages, the
 * user's, and the system's on request), installs an .apk of the card (up
 * by sync to /data/local/tmp, then pm install) and opens, stops or
 * uninstalls one.
 */
#include "adb.h"

#include "aos_i18n.h"
#include "aos_mono.h"
#include "aos_sys_glyphs.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define SHOW_MAX 200

/* ======================================================================
 * Archivos
 * ==================================================================== */

static char s_path[256] = "/sdcard";
static uint32_t s_ls_seen = UINT32_MAX, s_ls_conn;
static lv_obj_t *s_flist, *s_path_lbl;
static adb_dent_t s_sel;

static void go(const char *path)
{
    snprintf(s_path, sizeof s_path, "%s", path[0] ? path : "/");
    if (s_path_lbl) lv_label_set_text(s_path_lbl, s_path);
    if (!adb_job(ADB_JOB_LS, s_path, NULL, 0, 0)) aos_ui_toast(_("Esperá a que termine lo que está haciendo"), 1500);
}

static void join(char *out, int cap, const char *dir, const char *name)
{
    snprintf(out, cap, "%s%s%s", dir, dir[0] && dir[strlen(dir) - 1] == '/' ? "" : "/", name);
}

static void up_cb(lv_event_t *e)
{
    (void)e;
    char p[256];
    snprintf(p, sizeof p, "%s", s_path);
    char *s = strrchr(p, '/');
    if (!s || s == p) snprintf(p, sizeof p, "/");
    else *s = 0;
    go(p);
}

static void short_cb(lv_event_t *e) { go(lv_event_get_user_data(e)); }
static void reload_cb(lv_event_t *e)
{
    (void)e;
    go(s_path);
}

static void upload_pick(const char *local)
{
    if (!adb_job(ADB_JOB_PUSH, local, s_path, 0, 0)) aos_ui_toast(_("Esperá a que termine lo que está haciendo"), 1500);
}

static void upload_cb(lv_event_t *e)
{
    (void)e;
    adb_pick_file(_("Subir al dispositivo"), "", upload_pick);
}

static void mkdir_done(const char *v)
{
    if (!v[0] || strchr(v, '/')) return;
    char p[300];
    join(p, sizeof p, s_path, v);
    adb_job(ADB_JOB_MKDIR, p, NULL, 0, 0);
}

static void mkdir_cb(lv_event_t *e)
{
    (void)e;
    adb_text_entry(_("Carpeta nueva"), "", _("nombre"), LV_KEYBOARD_MODE_TEXT_LOWER, mkdir_done);
}

static void pull_cb(lv_event_t *e)
{
    (void)e;
    char p[300];
    join(p, sizeof p, s_path, s_sel.name);
    adb_sheet_close();
    if (!adb_job(ADB_JOB_PULL, p, NULL, (int)s_sel.size, 0))
        aos_ui_toast(_("Esperá a que termine lo que está haciendo"), 1500);
}

static void rm_yes(void *ud)
{
    (void)ud;
    char p[300];
    join(p, sizeof p, s_path, s_sel.name);
    adb_job(ADB_JOB_RM, p, NULL, 0, 0);
}

static void rm_cb(lv_event_t *e)
{
    (void)e;
    char t[300];
    snprintf(t, sizeof t,
             ADB_S_ISDIR(s_sel.mode) ? _("Se borra la carpeta %s del dispositivo con todo lo que tiene. No se puede deshacer.")
                                     : _("Se borra %s del dispositivo. No se puede deshacer."),
             s_sel.name);
    adb_confirm(_("Borrar"), t, _("Borrar"), rm_yes, NULL);
}

static void open_cb(lv_event_t *e)
{
    (void)e;
    char p[300];
    join(p, sizeof p, s_path, s_sel.name);
    adb_sheet_close();
    go(p);
}

static void file_sheet(void)
{
    lv_obj_t *b = adb_sheet_open(s_sel.name);
    char t[400], sz[24], when[40] = "";
    adb_fmt_size(s_sel.size, false, sz, sizeof sz);
    time_t tt = (time_t)s_sel.mtime;
    struct tm tm;
    if (s_sel.mtime && localtime_r(&tt, &tm))
        snprintf(when, sizeof when, "%04d-%02d-%02d %02d:%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                 tm.tm_hour, tm.tm_min);
    char p[300];
    join(p, sizeof p, s_path, s_sel.name);
    snprintf(t, sizeof t, "%s\n%s · %s", p, ADB_S_ISDIR(s_sel.mode) ? _("carpeta") : sz, when);
    lv_obj_t *l = aos_label(b, t, aos_font_small, AOS_C_DIM);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    if (ADB_S_ISDIR(s_sel.mode) || ADB_S_ISLNK(s_sel.mode)) {
        lv_obj_set_width(adb_btn(b, AOS_SYM_FOLDER_OPEN, _("Abrir"), open_cb, NULL), LV_PCT(100));
    } else {
        snprintf(t, sizeof t, _("Bajar a la tarjeta (/%s)"), ADB_DIR);
        lv_obj_set_width(adb_btn(b, AOS_SYM_DOWNLOAD, t, pull_cb, NULL), LV_PCT(100));
    }
    lv_obj_t *rm = adb_btn(b, AOS_SYM_DELETE, _("Borrar"), rm_cb, NULL);
    lv_obj_set_width(rm, LV_PCT(100));
    lv_obj_set_style_bg_color(rm, lv_color_hex(0x4A1D1A), 0);
}

static void row_cb(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    adb_lock();
    bool ok = ADB_JOBS.ls && i < ADB_JOBS.nls;
    if (ok) s_sel = ADB_JOBS.ls[i];
    adb_unlock();
    if (!ok) return;
    bool dir = ADB_S_ISDIR(s_sel.mode) || ADB_S_ISLNK(s_sel.mode);
    if (c == LV_EVENT_LONG_PRESSED || !dir) {
        file_sheet();
        return;
    }
    if (c == LV_EVENT_SHORT_CLICKED) {
        char p[300];
        join(p, sizeof p, s_path, s_sel.name);
        go(p);
    }
}

static void build_list(void)
{
    if (!s_flist) return;
    lv_obj_clean(s_flist);
    adb_lock();
    int n = ADB_JOBS.nls;
    bool ok = ADB_JOBS.ls_ok;
    adb_unlock();
    if (!ok) {
        aos_label(s_flist, _("No se pudo leer esta carpeta (puede no tener permiso)."), aos_font_body, AOS_C_DIM);
        return;
    }
    if (!n) {
        aos_label(s_flist, _("Vacía"), aos_font_body, AOS_C_DIM);
        return;
    }
    for (int i = 0; i < n && i < SHOW_MAX; i++) {
        adb_lock();
        adb_dent_t d = ADB_JOBS.ls[i];
        adb_unlock();
        bool dir = ADB_S_ISDIR(d.mode) || ADB_S_ISLNK(d.mode);
        lv_obj_t *row = lv_obj_create(s_flist);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, LV_PCT(100), 64);
        lv_obj_set_style_bg_color(row, AOS_C_CARD, 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(row, AOS_C_CARD2, LV_STATE_PRESSED);
        lv_obj_set_style_radius(row, 14, 0);
        lv_obj_set_style_pad_hor(row, 16, 0);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(row, row_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)i);
        lv_obj_add_event_cb(row, row_cb, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)i);
        lv_obj_t *g = aos_label(row, dir ? AOS_SYM_FOLDER : AOS_SYM_FILE_OUTLINE, &aos_sym_28,
                                dir ? AOS_C_ACCENT : AOS_C_DIM);
        lv_obj_align(g, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_t *nm = aos_label(row, d.name, aos_font_small, AOS_C_TEXT);
        lv_obj_set_size(nm, ADB_UI.cw - 230, lv_font_get_line_height(aos_font_small));
        lv_label_set_long_mode(nm, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_align(nm, LV_ALIGN_LEFT_MID, 44, 0);
        char sz[24] = "";
        if (!dir) adb_fmt_size(d.size, false, sz, sizeof sz);
        else if (ADB_S_ISLNK(d.mode)) snprintf(sz, sizeof sz, "→");
        lv_obj_align(aos_label(row, sz, aos_font_caption, AOS_C_DIM), LV_ALIGN_RIGHT_MID, 0, 0);
        aos_make_decorative(g);
        aos_make_decorative(nm);
    }
    if (n > SHOW_MAX) {
        char t[80];
        snprintf(t, sizeof t, _("y %d más"), n - SHOW_MAX);
        aos_label(s_flist, t, aos_font_small, AOS_C_DIM);
    }
}

static lv_obj_t *pill(lv_obj_t *parent, const char *text, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, LV_SIZE_CONTENT, 56);
    lv_obj_set_style_pad_hor(b, 18, 0);
    lv_obj_set_style_radius(b, 28, 0);
    lv_obj_set_style_bg_color(b, AOS_C_CARD2, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    lv_obj_center(aos_label(b, text, aos_font_small, AOS_C_TEXT));
    return b;
}

void adb_files_build(lv_obj_t *p)
{
    lv_obj_t *col = lv_obj_create(p);
    lv_obj_remove_style_all(col);
    lv_obj_set_size(col, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 10, 0);
    lv_obj_remove_flag(col, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *bar = lv_obj_create(col);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, LV_PCT(100), 72);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(bar, 8, 0);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
    adb_btn(bar, AOS_SYM_ARROW_UP, NULL, up_cb, NULL);
    s_path_lbl = aos_label(bar, s_path, &aos_mono_22, AOS_C_TEXT);
    lv_obj_set_flex_grow(s_path_lbl, 1);
    lv_label_set_long_mode(s_path_lbl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(s_path_lbl, lv_font_get_line_height(&aos_mono_22));
    adb_forget_on_delete(s_path_lbl, &s_path_lbl);
    adb_btn(bar, AOS_SYM_RESTART, NULL, reload_cb, NULL);
    adb_btn(bar, AOS_SYM_FOLDER_PLUS, NULL, mkdir_cb, NULL);
    adb_btn(bar, AOS_SYM_ARROW_UP_BOLD, ADB_UI.land ? _("Subir") : NULL, upload_cb, NULL);

    lv_obj_t *sc = lv_obj_create(col);
    lv_obj_remove_style_all(sc);
    lv_obj_set_size(sc, LV_PCT(100), 56);
    lv_obj_set_flex_flow(sc, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(sc, 8, 0);
    lv_obj_set_scroll_dir(sc, LV_DIR_HOR);
    pill(sc, _("Interno"), short_cb, (void *)"/sdcard");
    pill(sc, _("Cámara"), short_cb, (void *)"/sdcard/DCIM/Camera");
    pill(sc, _("Descargas"), short_cb, (void *)"/sdcard/Download");
    pill(sc, _("Capturas"), short_cb, (void *)"/sdcard/Pictures/Screenshots");
    pill(sc, "/data/local/tmp", short_cb, (void *)"/data/local/tmp");
    pill(sc, "/", short_cb, (void *)"/");

    s_flist = lv_obj_create(col);
    lv_obj_remove_style_all(s_flist);
    lv_obj_set_width(s_flist, LV_PCT(100));
    lv_obj_set_flex_grow(s_flist, 1);
    lv_obj_set_flex_flow(s_flist, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_flist, 6, 0);
    lv_obj_set_scroll_dir(s_flist, LV_DIR_VER);
    lv_obj_add_flag(s_flist, LV_OBJ_FLAG_CLICKABLE);
    adb_forget_on_delete(s_flist, &s_flist);

    adb_conn_info_t ai;
    adb_conn_info(&ai);
    adb_lock();
    bool have = ADB_JOBS.ls && !strcmp(ADB_JOBS.ls_path, s_path);
    adb_unlock();
    if (!have || ai.t_conn != s_ls_conn) {
        s_ls_conn = ai.t_conn;
        go(s_path);
        aos_label(s_flist, _("Leyendo…"), aos_font_body, AOS_C_DIM);
    } else {
        s_ls_seen = UINT32_MAX;
        adb_files_refresh(true);
    }
}

void adb_files_refresh(bool force)
{
    if (!s_flist) return;
    adb_lock();
    uint32_t seq = ADB_JOBS.ls_seq;
    int last = ADB_JOBS.last_job;
    bool idle = ADB_JOBS.job == ADB_JOB_NONE;
    uint32_t done_seq = ADB_JOBS.seq;
    char path[256];
    snprintf(path, sizeof path, "%s", ADB_JOBS.ls_path);
    adb_unlock();
    /* after a file went up, a folder was made or something was deleted:
     * read the folder again */
    static uint32_t seen_done;
    if (idle && done_seq != seen_done) {
        seen_done = done_seq;
        if (last == ADB_JOB_PUSH || last == ADB_JOB_RM || last == ADB_JOB_MKDIR) {
            go(s_path);
            return;
        }
    }
    if (seq != s_ls_seen || force) {
        s_ls_seen = seq;
        if (strcmp(path, s_path)) {
            snprintf(s_path, sizeof s_path, "%s", path);
            if (s_path_lbl) lv_label_set_text(s_path_lbl, s_path);
        }
        build_list();
    }
}

/* ======================================================================
 * Apps
 * ==================================================================== */

static bool s_all;
static char s_find[48];
static uint32_t s_pk_seen = UINT32_MAX, s_pk_conn;
static lv_obj_t *s_plist, *s_all_pill;
static char s_pkg[96];
static bool s_pkg_sys;

static void install_pick(const char *path)
{
    if (!adb_job(ADB_JOB_INSTALL, path, NULL, 0, 0)) aos_ui_toast(_("Esperá a que termine lo que está haciendo"), 1500);
}

static void install_cb(lv_event_t *e)
{
    (void)e;
    adb_pick_file(_("Instalar una app"), ".apk", install_pick);
}

static void reload_pk_cb(lv_event_t *e)
{
    (void)e;
    if (!adb_job(ADB_JOB_PKGS, NULL, NULL, s_all, 0)) aos_ui_toast(_("Esperá a que termine lo que está haciendo"), 1500);
}

static void all_cb(lv_event_t *e)
{
    (void)e;
    s_all = !s_all;
    lv_obj_set_style_bg_color(s_all_pill, s_all ? AOS_C_ACCENT : AOS_C_CARD2, 0);
    adb_job(ADB_JOB_PKGS, NULL, NULL, s_all, 0);
}

static void find_done(const char *v)
{
    snprintf(s_find, sizeof s_find, "%s", v);
    adb_ui_set_tab(ADB_TAB_APPS);
}

static void find_cb(lv_event_t *e)
{
    (void)e;
    adb_text_entry(_("Buscar una app"), s_find, "com.ejemplo", LV_KEYBOARD_MODE_TEXT_LOWER, find_done);
}

static void uninstall_yes(void *ud)
{
    (void)ud;
    adb_job(ADB_JOB_UNINSTALL, s_pkg, NULL, 0, 0);
}

static void uninstall_cb(lv_event_t *e)
{
    (void)e;
    char t[240];
    snprintf(t, sizeof t, _("Se desinstala %s del dispositivo, con sus datos."), s_pkg);
    adb_confirm(_("Desinstalar"), t, _("Desinstalar"), uninstall_yes, NULL);
}

static void launch_cb(lv_event_t *e)
{
    (void)e;
    char cmd[200];
    snprintf(cmd, sizeof cmd, "monkey -p %.120s -c android.intent.category.LAUNCHER 1", s_pkg);
    adb_sheet_close();
    adb_job(ADB_JOB_SHELL, cmd, N_("Abierta en el dispositivo"), 0, 0);
}

static void stop_cb(lv_event_t *e)
{
    (void)e;
    char cmd[200];
    snprintf(cmd, sizeof cmd, "am force-stop %.120s", s_pkg);
    adb_sheet_close();
    adb_job(ADB_JOB_SHELL, cmd, N_("Detenida"), 0, 0);
}

static void pkg_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    adb_lock();
    bool ok = ADB_JOBS.pkgs && i < ADB_JOBS.npkgs;
    if (ok) {
        snprintf(s_pkg, sizeof s_pkg, "%s", ADB_JOBS.pkgs[i].name);
        s_pkg_sys = ADB_JOBS.pkgs[i].system;
    }
    adb_unlock();
    if (!ok) return;
    lv_obj_t *b = adb_sheet_open(s_pkg);
    if (s_pkg_sys) aos_label(b, _("Viene con el sistema."), aos_font_small, AOS_C_DIM);
    lv_obj_set_width(adb_btn(b, AOS_SYM_PLAY, _("Abrir en el dispositivo"), launch_cb, NULL), LV_PCT(100));
    lv_obj_set_width(adb_btn(b, AOS_SYM_STOP, _("Forzar la detención"), stop_cb, NULL), LV_PCT(100));
    if (!s_pkg_sys) {
        lv_obj_t *u = adb_btn(b, AOS_SYM_DELETE, _("Desinstalar"), uninstall_cb, NULL);
        lv_obj_set_width(u, LV_PCT(100));
        lv_obj_set_style_bg_color(u, lv_color_hex(0x4A1D1A), 0);
    }
}

static bool has_ci(const char *hay, const char *needle)
{
    size_t n = strlen(needle);
    for (const char *p = hay; *p; p++)
        if (!strncasecmp(p, needle, n)) return true;
    return !n;
}

static void build_pkgs(void)
{
    if (!s_plist) return;
    lv_obj_clean(s_plist);
    adb_lock();
    int n = ADB_JOBS.npkgs, shown = 0, match = 0;
    adb_unlock();
    for (int i = 0; i < n; i++) {
        adb_lock();
        adb_pkg_t pk = ADB_JOBS.pkgs[i];
        adb_unlock();
        if (s_find[0] && !has_ci(pk.name, s_find)) continue;
        match++;
        if (shown >= SHOW_MAX) continue;
        shown++;
        lv_obj_t *row = lv_obj_create(s_plist);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, LV_PCT(100), 64);
        lv_obj_set_style_bg_color(row, AOS_C_CARD, 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(row, AOS_C_CARD2, LV_STATE_PRESSED);
        lv_obj_set_style_radius(row, 14, 0);
        lv_obj_set_style_pad_hor(row, 16, 0);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(row, pkg_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *g = aos_label(row, AOS_SYM_PACKAGE_VARIANT, &aos_sym_28, pk.system ? AOS_C_DIM : AOS_C_ACCENT);
        lv_obj_align(g, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_t *nm = aos_label(row, pk.name, &aos_mono_22, pk.system ? AOS_C_DIM : AOS_C_TEXT);
        lv_obj_set_size(nm, ADB_UI.cw - 100, lv_font_get_line_height(&aos_mono_22));
        lv_label_set_long_mode(nm, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_align(nm, LV_ALIGN_LEFT_MID, 44, 0);
        aos_make_decorative(g);
        aos_make_decorative(nm);
    }
    char t[120];
    if (!n) snprintf(t, sizeof t, "%s", _("Ninguna app"));
    else if (match > shown) snprintf(t, sizeof t, _("%d de %d: buscá para ver las otras"), shown, match);
    else snprintf(t, sizeof t, _("%d apps"), match);
    aos_label(s_plist, t, aos_font_small, AOS_C_DIM);
}

void adb_apps_build(lv_obj_t *p)
{
    lv_obj_t *col = lv_obj_create(p);
    lv_obj_remove_style_all(col);
    lv_obj_set_size(col, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 10, 0);
    lv_obj_remove_flag(col, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *bar = lv_obj_create(col);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(bar, 8, 0);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *ins = adb_btn(bar, AOS_SYM_DOWNLOAD, _("Instalar .apk"), install_cb, NULL);
    lv_obj_set_style_bg_color(ins, AOS_C_ACCENT, 0);
    s_all_pill = pill(bar, _("Del sistema"), all_cb, NULL);
    lv_obj_set_height(s_all_pill, 72);
    lv_obj_set_style_bg_color(s_all_pill, s_all ? AOS_C_ACCENT : AOS_C_CARD2, 0);
    lv_obj_t *fp = pill(bar, s_find[0] ? s_find : _("Buscar"), find_cb, NULL);
    lv_obj_set_height(fp, 72);
    adb_btn(bar, AOS_SYM_RESTART, NULL, reload_pk_cb, NULL);

    s_plist = lv_obj_create(col);
    lv_obj_remove_style_all(s_plist);
    lv_obj_set_width(s_plist, LV_PCT(100));
    lv_obj_set_flex_grow(s_plist, 1);
    lv_obj_set_flex_flow(s_plist, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_plist, 6, 0);
    lv_obj_set_scroll_dir(s_plist, LV_DIR_VER);
    lv_obj_add_flag(s_plist, LV_OBJ_FLAG_CLICKABLE);
    adb_forget_on_delete(s_plist, &s_plist);

    adb_conn_info_t ai;
    adb_conn_info(&ai);
    if (ai.t_conn != s_pk_conn) {
        s_pk_conn = ai.t_conn;
        adb_job(ADB_JOB_PKGS, NULL, NULL, s_all, 0);
        aos_label(s_plist, _("Leyendo…"), aos_font_body, AOS_C_DIM);
    } else {
        s_pk_seen = UINT32_MAX;
        adb_apps_refresh(true);
    }
}

void adb_apps_refresh(bool force)
{
    if (!s_plist) return;
    adb_lock();
    uint32_t seq = ADB_JOBS.pkgs_seq;
    int last = ADB_JOBS.last_job;
    bool idle = ADB_JOBS.job == ADB_JOB_NONE;
    uint32_t done_seq = ADB_JOBS.seq;
    adb_unlock();
    static uint32_t seen_done;
    if (idle && done_seq != seen_done) {
        seen_done = done_seq;
        if (last == ADB_JOB_INSTALL) {
            adb_job(ADB_JOB_PKGS, NULL, NULL, s_all, 0);
            return;
        }
    }
    if (seq != s_pk_seen || force) {
        s_pk_seen = seq;
        build_pkgs();
    }
}
