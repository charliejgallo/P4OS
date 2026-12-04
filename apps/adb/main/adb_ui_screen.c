/*
 * P4OS - ADB: the Pantalla tab and the fastboot screen (adb.h).
 *
 * Pantalla: screencap -p, saved on the card and shown fitted to the tab. A
 * touch on the picture is "input tap" at the same place of the phone's
 * screen, a drag is "input swipe", and the keys under it are keyevents
 * (back, home, recents, power, volume); after each, a new capture. "En
 * vivo" keeps capturing one after another while the tab is in front: a
 * slow mirror, with no software of its own on the phone.
 *
 * Fastboot: the bootloader's variables, flashing an image of the card to a
 * partition, unlocking and locking (each with its warning), and the
 * reboots.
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
#include <sys/stat.h>

/* in LVGL's private headers, which the apps do not get; it is in the table */
void lv_image_cache_drop(const void *src);

/* ======================================================================
 * Pantalla
 * ==================================================================== */

static struct {
    lv_obj_t *img, *area, *hint, *live_btn;
    lv_image_dsc_t dsc;
    uint16_t *px;               /* ours, taken from ADB_JOBS */
    int w, h, sw, sh;
    uint32_t seen;
    bool live;
    lv_point_t down;
    bool pressed;
    uint32_t again_at;          /* a capture after a touch, at this time */
} P;

static int32_t shot_w(void) { return ADB_UI.cw; }
static int32_t shot_h(void) { return ADB_UI.ch - (ADB_UI.land ? 84 : 168); }

static void shoot(void)
{
    adb_job(ADB_JOB_SHOT, NULL, NULL, shot_w(), shot_h());
}

static void shot_cb(lv_event_t *e)
{
    (void)e;
    if (!adb_job(ADB_JOB_SHOT, NULL, NULL, shot_w(), shot_h()))
        aos_ui_toast(_("Esperá a que termine lo que está haciendo"), 1500);
}

static void live_cb(lv_event_t *e)
{
    (void)e;
    P.live = !P.live;
    if (P.live) lv_obj_add_state(P.live_btn, LV_STATE_CHECKED);
    else lv_obj_remove_state(P.live_btn, LV_STATE_CHECKED);
    if (P.live) shoot();
}

static void key_cb(lv_event_t *e)
{
    char cmd[48];
    snprintf(cmd, sizeof cmd, "input keyevent %d", (int)(intptr_t)lv_event_get_user_data(e));
    if (adb_job(ADB_JOB_SHELL, cmd, NULL, 0, 0)) P.again_at = adb_now_ms() + 700;
}

/* screen point to the phone's pixel */
static bool to_phone(lv_point_t pt, int *x, int *y)
{
    if (!P.img || !P.w || !P.sw) return false;
    lv_area_t a;
    lv_obj_get_coords(P.img, &a);
    int ix = pt.x - a.x1, iy = pt.y - a.y1;
    if (ix < 0 || iy < 0 || ix >= P.w || iy >= P.h) return false;
    *x = ix * P.sw / P.w;
    *y = iy * P.sh / P.h;
    return true;
}

static void img_cb(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    lv_point_t pt;
    lv_indev_get_point(lv_indev_active(), &pt);
    if (c == LV_EVENT_PRESSED) {
        P.down = pt;
        P.pressed = true;
    } else if (c == LV_EVENT_RELEASED && P.pressed) {
        P.pressed = false;
        int x0, y0, x1, y1;
        if (!to_phone(P.down, &x0, &y0)) return;
        if (!to_phone(pt, &x1, &y1)) {
            x1 = x0;
            y1 = y0;
        }
        int dx = pt.x - P.down.x, dy = pt.y - P.down.y;
        char cmd[96];
        if (dx * dx + dy * dy < 20 * 20) snprintf(cmd, sizeof cmd, "input tap %d %d", x0, y0);
        else snprintf(cmd, sizeof cmd, "input swipe %d %d %d %d 250", x0, y0, x1, y1);
        if (adb_job(ADB_JOB_SHELL, cmd, NULL, 0, 0)) P.again_at = adb_now_ms() + 600;
    }
}

static void take_shot(void)
{
    adb_lock();
    uint16_t *px = ADB_JOBS.shot_px;
    int w = ADB_JOBS.shot_w, h = ADB_JOBS.shot_h, sw = ADB_JOBS.shot_src_w, sh = ADB_JOBS.shot_src_h;
    ADB_JOBS.shot_px = NULL;
    adb_unlock();
    if (!px) return;
    uint16_t *old = P.px;
    if (old) lv_image_cache_drop(&P.dsc);
    memset(&P.dsc, 0, sizeof P.dsc);
    P.dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    P.dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    P.dsc.header.w = (uint32_t)w;
    P.dsc.header.h = (uint32_t)h;
    P.dsc.header.stride = (uint32_t)w * 2;
    P.dsc.data = (const uint8_t *)px;
    P.dsc.data_size = (uint32_t)(w * h * 2);
    P.px = px;
    P.w = w;
    P.h = h;
    P.sw = sw;
    P.sh = sh;
    if (P.img) {
        lv_image_set_src(P.img, &P.dsc);
        lv_obj_center(P.img);
        lv_obj_remove_flag(P.img, LV_OBJ_FLAG_HIDDEN);
    }
    if (P.hint) lv_obj_add_flag(P.hint, LV_OBJ_FLAG_HIDDEN);
    if (old) aos_hal_image_free(old);
}

static lv_obj_t *key_btn(lv_obj_t *parent, const char *glyph, const char *text, int code)
{
    lv_obj_t *b = adb_btn(parent, glyph, text, key_cb, (void *)(intptr_t)code);
    lv_obj_set_size(b, 54, 64);
    lv_obj_set_style_pad_hor(b, 0, 0);
    return b;
}

void adb_screen_build(lv_obj_t *p)
{
    lv_obj_t *bar = lv_obj_create(p);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_gap(bar, 8, 0);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *cap = adb_btn(bar, AOS_SYM_CAMERA, _("Capturar"), shot_cb, NULL);
    lv_obj_set_height(cap, 64);
    lv_obj_set_style_bg_color(cap, AOS_C_ACCENT, 0);
    P.live_btn = adb_btn(bar, AOS_SYM_VIDEO, _("En vivo"), live_cb, NULL);
    lv_obj_set_height(P.live_btn, 64);
    lv_obj_set_flex_grow(P.live_btn, 1);
    lv_obj_set_style_bg_color(P.live_btn, AOS_C_RED, LV_STATE_CHECKED);
    if (P.live) lv_obj_add_state(P.live_btn, LV_STATE_CHECKED);
    adb_forget_on_delete(P.live_btn, &P.live_btn);
    key_btn(bar, AOS_SYM_ARROW_LEFT, NULL, 4);
    key_btn(bar, AOS_SYM_HOME, NULL, 3);
    key_btn(bar, AOS_SYM_APPS, NULL, 187);
    key_btn(bar, AOS_SYM_POWER, NULL, 26);
    key_btn(bar, AOS_SYM_VOLUME_HIGH, NULL, 24);
    key_btn(bar, AOS_SYM_VOLUME_LOW, NULL, 25);
    lv_obj_update_layout(bar);
    int32_t y = lv_obj_get_height(bar) + 10;

    P.area = lv_obj_create(p);
    lv_obj_remove_style_all(P.area);
    lv_obj_set_pos(P.area, 0, y);
    lv_obj_set_size(P.area, LV_PCT(100), ADB_UI.ch - y);
    lv_obj_remove_flag(P.area, LV_OBJ_FLAG_SCROLLABLE);
    adb_forget_on_delete(P.area, &P.area);
    P.img = lv_image_create(P.area);
    lv_obj_add_flag(P.img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(P.img, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(P.img, img_cb, LV_EVENT_ALL, NULL);
    adb_forget_on_delete(P.img, &P.img);
    P.hint = aos_label(P.area, _("Capturar trae la pantalla del dispositivo. Tocar la imagen toca el dispositivo; "
                                 "arrastrar desliza. BOOT también captura."),
                       aos_font_body, AOS_C_DIM);
    lv_obj_set_width(P.hint, LV_PCT(90));
    lv_label_set_long_mode(P.hint, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_center(P.hint);
    adb_forget_on_delete(P.hint, &P.hint);
    if (P.px) {
        lv_image_set_src(P.img, &P.dsc);
        lv_obj_center(P.img);
        lv_obj_add_flag(P.hint, LV_OBJ_FLAG_HIDDEN);
    } else lv_obj_add_flag(P.img, LV_OBJ_FLAG_HIDDEN);
    adb_lock();
    P.seen = ADB_JOBS.shot_seq;
    bool fresh = ADB_JOBS.shot_px != NULL;
    adb_unlock();
    if (fresh) take_shot();
}

void adb_screen_refresh(bool force)
{
    (void)force;
    adb_lock();
    uint32_t seq = ADB_JOBS.shot_seq;
    bool idle = ADB_JOBS.job == ADB_JOB_NONE;
    adb_unlock();
    if (seq != P.seen) {
        P.seen = seq;
        take_shot();
        if (P.live) shoot();
        return;
    }
    if (P.again_at && idle && (int32_t)(adb_now_ms() - P.again_at) >= 0) {
        P.again_at = 0;
        shoot();
    } else if (P.live && idle && !P.again_at) shoot();
}

/* the screen's pixels go with the app */
void adb_screen_free(void)
{
    if (P.px) {
        lv_image_cache_drop(&P.dsc);
        aos_hal_image_free(P.px);
    }
    memset(&P, 0, sizeof P);
}

/* ======================================================================
 * Fastboot
 * ==================================================================== */

static struct {
    lv_obj_t *vars, *head;
    uint32_t seen, conn_seen;
    char img[200];
    char part[48];
} F;

static const char *const PARTS[] = { "boot", "init_boot", "vendor_boot", "recovery", "dtbo", "vbmeta",
                                     "vbmeta_system", "vendor_kernel_boot", NULL };

static bool var(const char *vars, const char *key, char *out, int cap)
{
    size_t kl = strlen(key);
    for (const char *p = vars; p && *p;) {
        const char *nl = strchr(p, '\n');
        /* "(bootloader) unlocked: no" on some, "unlocked: no" on others */
        const char *q = p;
        if (!strncmp(q, "(bootloader) ", 13)) q += 13;
        if (!strncmp(q, key, kl) && q[kl] == ':') {
            q += kl + 1;
            while (*q == ' ') q++;
            int n = nl ? (int)(nl - q) : (int)strlen(q);
            if (n >= cap) n = cap - 1;
            memcpy(out, q, n);
            out[n] = 0;
            return true;
        }
        p = nl ? nl + 1 : NULL;
    }
    return false;
}

static void fb_cmd(const char *cmd)
{
    if (!adb_job(ADB_JOB_FB_CMD, cmd, NULL, 0, 0)) aos_ui_toast(_("Esperá a que termine lo que está haciendo"), 1500);
}

static void vars_cb(lv_event_t *e)
{
    (void)e;
    if (!adb_job(ADB_JOB_FB_VARS, NULL, NULL, 0, 0)) aos_ui_toast(_("Esperá a que termine lo que está haciendo"), 1500);
}

static void fb_yes(void *ud) { fb_cmd(ud); }

static void reboot_cb(lv_event_t *e) { fb_cmd(lv_event_get_user_data(e)); }

static void unlock_cb(lv_event_t *e)
{
    (void)e;
    adb_confirm(_("Desbloquear el bootloader"),
                _("ATENCIÓN: desbloquear BORRA TODO lo que hay en el dispositivo (fotos, apps, cuentas) y le saca "
                  "protecciones. Tiene que estar permitido en Opciones de desarrollador (Desbloqueo OEM). El "
                  "dispositivo pide confirmarlo con sus botones de volumen y encendido."),
                _("Desbloquear"), fb_yes, (void *)"flashing unlock");
}

static void lock_cb(lv_event_t *e)
{
    (void)e;
    adb_confirm(_("Bloquear el bootloader"),
                _("ATENCIÓN: bloquear también BORRA TODO. Con un sistema que no es el de fábrica, el dispositivo "
                  "bloqueado puede no volver a arrancar. Confirmalo en el dispositivo con sus botones."),
                _("Bloquear"), fb_yes, (void *)"flashing lock");
}

static void flash_yes(void *ud)
{
    (void)ud;
    if (!adb_job(ADB_JOB_FB_FLASH, F.part, F.img, 0, 0)) aos_ui_toast(_("Esperá a que termine lo que está haciendo"), 1500);
}

static void flash_confirm(void)
{
    struct stat st;
    char sz[24] = "?", t[480], prod[48] = "";
    if (!stat(F.img, &st)) adb_fmt_size((uint32_t)st.st_size, false, sz, sizeof sz);
    adb_lock();
    if (ADB_JOBS.vars) var(ADB_JOBS.vars, "product", prod, sizeof prod);
    adb_unlock();
    const char *name = strrchr(F.img, '/');
    snprintf(t, sizeof t,
             _("Se graba %s (%s) en la partición «%s» de %s. Lo que había ahí se pierde. Una imagen equivocada "
               "puede dejar el dispositivo sin arrancar: tiene que ser para este modelo y esta versión."),
             name ? name + 1 : F.img, sz, F.part, prod[0] ? prod : _("este dispositivo"));
    adb_confirm(_("Grabar una imagen"), t, _("Grabar"), flash_yes, NULL);
}

static void part_cb(lv_event_t *e)
{
    snprintf(F.part, sizeof F.part, "%s", (const char *)lv_event_get_user_data(e));
    flash_confirm();
}

static void part_typed(const char *v)
{
    if (!v[0]) return;
    snprintf(F.part, sizeof F.part, "%s", v);
    flash_confirm();
}

static void part_other_cb(lv_event_t *e)
{
    (void)e;
    adb_text_entry(_("Partición"), "", "boot_a", LV_KEYBOARD_MODE_TEXT_LOWER, part_typed);
}

static void img_picked(const char *path)
{
    snprintf(F.img, sizeof F.img, "%s", path);
    lv_obj_t *b = adb_sheet_open(_("¿En qué partición?"));
    lv_obj_t *grid = lv_obj_create(b);
    lv_obj_remove_style_all(grid);
    lv_obj_set_size(grid, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_gap(grid, 10, 0);
    for (int i = 0; PARTS[i]; i++) adb_btn(grid, NULL, PARTS[i], part_cb, (void *)PARTS[i]);
    adb_btn(grid, AOS_SYM_PENCIL, _("Otra…"), part_other_cb, NULL);
    lv_obj_t *l = aos_label(b, _("Con dos ranuras (A/B), «boot» graba la que está en uso; «boot_a» o «boot_b» una en "
                                 "particular."),
                            aos_font_small, AOS_C_DIM);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
}

static void flash_cb(lv_event_t *e)
{
    (void)e;
    adb_pick_file(_("Grabar una imagen"), ".img", img_picked);
}

static void fill_head(void)
{
    if (!F.head) return;
    lv_obj_clean(F.head);
    char prod[48] = "", unl[16] = "", slot[16] = "", bl[64] = "", serial[48] = "";
    adb_lock();
    if (ADB_JOBS.vars) {
        var(ADB_JOBS.vars, "product", prod, sizeof prod);
        var(ADB_JOBS.vars, "unlocked", unl, sizeof unl);
        var(ADB_JOBS.vars, "current-slot", slot, sizeof slot);
        var(ADB_JOBS.vars, "version-bootloader", bl, sizeof bl);
        var(ADB_JOBS.vars, "serialno", serial, sizeof serial);
    }
    adb_unlock();
    lv_obj_t *t = aos_label(F.head, prod[0] ? prod : _("Bootloader"), aos_font_title, AOS_C_TEXT);
    lv_obj_set_width(t, LV_PCT(100));
    char b[200];
    bool locked = !strcmp(unl, "no");
    snprintf(b, sizeof b, "%s%s%s", unl[0] ? (locked ? _("Bloqueado") : _("Desbloqueado")) : _("fastboot"),
             slot[0] ? _(" · ranura ") : "", slot);
    aos_label(F.head, b, aos_font_body, unl[0] ? (locked ? AOS_C_GREEN : AOS_C_ORANGE) : AOS_C_DIM);
    if (bl[0] || serial[0]) {
        snprintf(b, sizeof b, "%s%s%s", bl, bl[0] && serial[0] ? " · " : "", serial);
        aos_label(F.head, b, aos_font_small, AOS_C_DIM);
    }
}

static void fill_vars(void)
{
    if (!F.vars) return;
    adb_lock();
    lv_label_set_text(F.vars, ADB_JOBS.vars && ADB_JOBS.nvars ? ADB_JOBS.vars : _("Leyendo las variables…"));
    adb_unlock();
}

void adb_fb_build(lv_obj_t *p)
{
    lv_obj_t *col = lv_obj_create(p);
    lv_obj_remove_style_all(col);
    lv_obj_set_size(col, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 12, 0);
    lv_obj_set_scroll_dir(col, LV_DIR_VER);
    lv_obj_add_flag(col, LV_OBJ_FLAG_CLICKABLE);

    F.head = adb_card(col);
    lv_obj_set_size(F.head, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(F.head, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(F.head, 6, 0);
    adb_forget_on_delete(F.head, &F.head);

    lv_obj_t *row = lv_obj_create(col);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_gap(row, 10, 0);
    lv_obj_t *fl = adb_btn(row, AOS_SYM_DOWNLOAD, _("Grabar imagen…"), flash_cb, NULL);
    lv_obj_set_style_bg_color(fl, AOS_C_ACCENT, 0);
    adb_btn(row, AOS_SYM_RESTART, _("Variables"), vars_cb, NULL);
    lv_obj_t *u = adb_btn(row, AOS_SYM_LOCK_OPEN_VARIANT, _("Desbloquear"), unlock_cb, NULL);
    lv_obj_set_style_bg_color(u, lv_color_hex(0x4A2A0A), 0);
    lv_obj_t *l = adb_btn(row, AOS_SYM_LOCK, _("Bloquear"), lock_cb, NULL);
    lv_obj_set_style_bg_color(l, lv_color_hex(0x4A2A0A), 0);

    lv_obj_t *row2 = lv_obj_create(col);
    lv_obj_remove_style_all(row2);
    lv_obj_set_size(row2, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row2, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_gap(row2, 10, 0);
    adb_btn(row2, AOS_SYM_POWER, _("Arrancar el sistema"), reboot_cb, (void *)"reboot");
    adb_btn(row2, AOS_SYM_CHIP, _("Bootloader"), reboot_cb, (void *)"reboot-bootloader");
    adb_btn(row2, AOS_SYM_DEVELOPER_BOARD, _("Recovery"), reboot_cb, (void *)"reboot-recovery");

    lv_obj_t *box = adb_card(col);
    lv_obj_set_size(box, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(box, lv_color_hex(0x05070A), 0);
    F.vars = lv_label_create(box);
    lv_obj_set_width(F.vars, LV_PCT(100));
    lv_obj_set_style_text_font(F.vars, &aos_mono_18, 0);
    lv_obj_set_style_text_color(F.vars, lv_color_hex(0xD7DAE0), 0);
    lv_label_set_long_mode(F.vars, LV_LABEL_LONG_MODE_WRAP);
    adb_forget_on_delete(F.vars, &F.vars);

    adb_fb_info_t fi;
    adb_fb_info(&fi);
    adb_lock();
    F.seen = ADB_JOBS.vars_seq;
    bool none = !ADB_JOBS.vars || !ADB_JOBS.nvars;
    adb_unlock();
    /* each time the bootloader comes, its variables */
    static uint32_t built_for;
    uint32_t id = (uint32_t)fi.usb_addr * 1000 + (uint32_t)fi.usb + (uint32_t)strlen(fi.where);
    if (none || built_for != id) {
        built_for = id;
        adb_job(ADB_JOB_FB_VARS, NULL, NULL, 0, 0);
    }
    fill_head();
    fill_vars();
}

void adb_fb_refresh(bool force)
{
    adb_lock();
    uint32_t seq = ADB_JOBS.vars_seq, done_seq = ADB_JOBS.seq;
    int last = ADB_JOBS.last_job;
    bool idle = ADB_JOBS.job == ADB_JOB_NONE, ok = ADB_JOBS.last_ok;
    adb_unlock();
    /* after a flash or an unlock, the variables again */
    static uint32_t seen_done;
    if (idle && done_seq != seen_done) {
        seen_done = done_seq;
        if ((last == ADB_JOB_FB_CMD || last == ADB_JOB_FB_FLASH) && ok && adb_fb_state() == ADB_ONLINE)
            adb_job(ADB_JOB_FB_VARS, NULL, NULL, 0, 0);
    }
    if (seq != F.seen || force) {
        F.seen = seq;
        fill_head();
        fill_vars();
    }
}
