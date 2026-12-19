/*
 * P4OS - Linux: the screens (LVGL's task).
 *
 *   the list     the systems in linux/ on the card, a card each: a tap
 *                boots it, or brings it back where it was left. Under them
 *                the settings: the machine's memory, the keyboard on the
 *                screen, the letters' size, keeping where it was.
 *   the console  a bar on top (back, the system's name and how it is
 *                going, the keyboard, the menu), the terminal under it and
 *                the keyboard at the bottom when it is up. A tap on the
 *                terminal shows or hides the keyboard; a finger dragged
 *                goes through the scrollback. A USB or Bluetooth keyboard
 *                types straight in, and with one the screen's starts down.
 *   the menu     restart, power off, save and leave. The board's BOOT
 *                button opens it too.
 *
 * Going back from the console saves the machine and returns to the list
 * (or only returns, with keeping where it was off), showing the progress.
 */

#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_sys_glyphs.h"
#include "aos_text_safe.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lnx.h"

#define BAR_H     84
#define C_TERM_BG 0x0D1117
#define C_BAR     0x161B22

enum { SCR_LIST = 0, SCR_TERM };

static struct {
    aos_app_t *self;
    lv_obj_t *root;
    int32_t W, H;
    bool land;
    int screen;
    lnx_cfg_t cfg;
    lnx_sys_t sys[LX_SYS_MAX];
    int nsys;
    bool shown;

    lv_obj_t *pack_label;           /* the pack being put on the card */
    bool disk_busy;                 /* the pack's disk in place of the user's */

    struct {
        bool on, leaving, saving;
        lnx_sys_t s;
        lnx_term_t *term;
        lnx_view_t *view;
        lnx_kbd_t *kbd;
        bool kbd_on;
        lv_obj_t *bar, *title, *status, *msg, *msg_text, *msg_btns, *menu;
        int cols, rows;
        uint32_t bells, status_ms;
        lnx_run_state_t shown_state;
    } tm;
} U;

static void build_ui(void);
static void open_term(int index);
static void close_term(void);

/* ---- small pieces ---- */

static lv_obj_t *box(lv_obj_t *parent, int32_t w, int32_t h)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, w, h);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static lv_obj_t *round_btn(lv_obj_t *parent, const char *glyph, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = box(parent, 68, 68);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x2C2C2E), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_90, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x48484A), LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(b, 10);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    lv_obj_t *l = aos_label(b, glyph, &aos_sym_44, AOS_C_TEXT);
    lv_obj_center(l);
    aos_make_decorative(l);
    return b;
}

static lv_obj_t *wrap_label(lv_obj_t *parent, const char *text, const lv_font_t *font, lv_color_t c)
{
    lv_obj_t *l = aos_label(parent, text, font, c);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(l, lv_pct(100));
    aos_make_decorative(l);
    return l;
}

static void set_text(lv_obj_t *l, const char *t)
{
    if (!l) return;
    const char *cur = lv_label_get_text(l);
    if (!cur || strcmp(cur, t)) lv_label_set_text(l, t);
}

/* "3,2" with the comma the user reads */
static void fmt_tenths(char *out, size_t n, uint32_t ms)
{
    snprintf(out, n, "%u,%u", (unsigned)(ms / 1000), (unsigned)(ms % 1000 / 100));
}

/* ---- the list ---- */

static void sys_cb(lv_event_t *e) { open_term((int)(intptr_t)lv_event_get_user_data(e)); }

/* a settings row: its name on the left, the value on a button that goes
 * round the choices */
typedef struct {
    const char *name;
    uint8_t *val;
    int n;
    const char *const *opts;
} lnx_setting_t;

static const char *const RAM_OPTS[] = { N_("Automática"), "8 MB", "12 MB", "16 MB", "24 MB", "32 MB" };
static const uint8_t RAM_MB[] = { 0, 8, 12, 16, 24, 32 };
static const char *const OSK_OPTS[] = { N_("Automático"), N_("Siempre"), N_("Nunca") };
static const char *const BIG_OPTS[] = { N_("Normal"), N_("Grande") };
static const char *const YESNO_OPTS[] = { N_("No"), N_("Sí") };
static uint8_t s_ram_idx;

static void setting_cb(lv_event_t *e)
{
    lnx_setting_t *s = lv_event_get_user_data(e);
    *s->val = (uint8_t)((*s->val + 1) % s->n);
    lv_obj_t *l = lv_obj_get_child(lv_event_get_target(e), 0);
    set_text(l, _(s->opts[*s->val]));
    U.cfg.ram_mb = RAM_MB[s_ram_idx];
    lnx_cfg_save(&U.cfg);
}

static void setting_row(lv_obj_t *col, lnx_setting_t *s)
{
    lv_obj_t *r = box(col, lv_pct(100), AOS_UI_ROW_H);
    lv_obj_t *l = aos_label(r, _(s->name), aos_font_body, AOS_C_TEXT);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
    aos_make_decorative(l);
    lv_obj_t *b = box(r, LV_SIZE_CONTENT, 68);
    lv_obj_set_style_pad_hor(b, 24, 0);
    lv_obj_set_style_radius(b, 34, 0);
    lv_obj_set_style_bg_color(b, AOS_C_CARD2, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x48484A), LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(b, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_event_cb(b, setting_cb, LV_EVENT_CLICKED, s);
    lv_obj_t *v = aos_label(b, _(s->opts[*s->val]), aos_font_body, AOS_C_ACCENT);
    lv_obj_center(v);
    aos_make_decorative(v);
}

static lv_obj_t *card(lv_obj_t *parent)
{
    lv_obj_t *c = box(parent, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(c, AOS_C_CARD, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(c, AOS_UI_RADIUS, 0);
    lv_obj_set_style_pad_all(c, 28, 0);
    lv_obj_set_style_pad_row(c, 8, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    return c;
}

/* the pack brings another disk: use it (the user's kept as .old) or not */
static void disk_new_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= U.nsys) return;
    if (!lnx_pack_disk_start(U.sys[i].dir)) {
        aos_ui_toast(_("No se pudo cambiar el disco"), 2500);
        return;
    }
    U.disk_busy = true;
    build_ui();
}

static void disk_keep_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= U.nsys) return;
    lnx_pack_disk_keep(U.sys[i].dir);
    build_ui();
}

static void disk_offer(lv_obj_t *page, int i)
{
    lv_obj_t *c = card(page);
    lv_obj_set_style_border_color(c, AOS_C_ACCENT, 0);
    lv_obj_set_style_border_width(c, 2, 0);
    char safe[LX_NAME_MAX * 2], line[320];
    aos_text_safe(safe, sizeof safe, U.sys[i].title);
    snprintf(line, sizeof line, _("El paquete trae un disco nuevo para %s. Si lo usás, el tuyo queda guardado "
                                  "como rootfs.ext4.old en la tarjeta."), safe);
    wrap_label(c, line, aos_font_small, AOS_C_TEXT);
    lv_obj_t *row = box(c, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_gap(row, 16, 0);
    lv_obj_set_style_pad_top(row, 8, 0);
    aos_button(row, _("Usar el nuevo"), AOS_C_ACCENT, disk_new_cb, (void *)(intptr_t)i);
    aos_button(row, _("Seguir con el mío"), AOS_C_CARD2, disk_keep_cb, (void *)(intptr_t)i);
}

static void build_list(void)
{
    /* the rows change U.cfg's bytes in place; the memory's by its index */
    static lnx_setting_t S[4];
    s_ram_idx = 0;
    for (int i = 0; i < (int)(sizeof RAM_MB); i++)
        if (RAM_MB[i] == U.cfg.ram_mb) s_ram_idx = (uint8_t)i;
    S[0] = (lnx_setting_t){ N_("Memoria"), &s_ram_idx, (int)(sizeof RAM_MB), RAM_OPTS };
    S[1] = (lnx_setting_t){ N_("Teclado en pantalla"), &U.cfg.osk, 3, OSK_OPTS };
    S[2] = (lnx_setting_t){ N_("Letra"), &U.cfg.big, 2, BIG_OPTS };
    S[3] = (lnx_setting_t){ N_("Seguir donde quedó"), &U.cfg.save, 2, YESNO_OPTS };

    lv_obj_t *page = box(U.root, U.W, U.H);
    lv_obj_set_style_bg_color(page, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(page, LV_OPA_COVER, 0);
    lv_obj_add_flag(page, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(page, LV_DIR_VER);
    lv_obj_set_flex_flow(page, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(page, AOS_UI_PAD, 0);
    lv_obj_set_style_pad_top(page, 64, 0);
    lv_obj_set_style_pad_row(page, 20, 0);

    lv_obj_t *t = aos_label(page, "Linux", aos_font_title, AOS_C_TEXT);
    aos_make_decorative(t);
    wrap_label(page, _("Una computadora RISC-V emulada que arranca un Linux de verdad, con su consola."),
               aos_font_small, AOS_C_DIM);

    U.pack_label = NULL;
    if (U.disk_busy) {
        lv_obj_t *c = card(page);
        wrap_label(c, _("Poniendo el disco nuevo en la tarjeta…"), aos_font_body, AOS_C_TEXT);
        U.pack_label = aos_label(c, "", aos_font_small, AOS_C_ACCENT);
        aos_make_decorative(U.pack_label);
    } else if (lnx_pack_start()) {
        lv_obj_t *c = card(page);
        wrap_label(c, _("Poniendo Linux en la tarjeta: el kernel y su disco, una sola vez."), aos_font_body,
                   AOS_C_TEXT);
        U.pack_label = aos_label(c, "", aos_font_small, AOS_C_ACCENT);
        aos_make_decorative(U.pack_label);
    }
    U.nsys = U.pack_label ? 0 : lnx_sys_scan(U.sys, LX_SYS_MAX);
    if (!U.nsys && !U.pack_label) {
        lv_obj_t *c = card(page);
        wrap_label(c, _("No hay ningún sistema en la carpeta linux de la tarjeta."), aos_font_body, AOS_C_TEXT);
        wrap_label(c, _("Bajá el paquete de Linux desde la Tienda, o copiá una carpeta con el kernel (Image) "
                        "y su disco (rootfs.ext4) en linux/ de la tarjeta."),
                   aos_font_small, AOS_C_DIM);
    }
    for (int i = 0; i < U.nsys; i++) {
        lnx_sys_t *s = &U.sys[i];
        lv_obj_t *c = card(page);
        lv_obj_set_flex_flow(c, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(c, 24, 0);
        lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(c, AOS_C_CARD2, LV_STATE_PRESSED);
        lv_obj_add_event_cb(c, sys_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *ic = aos_icon_create(c, &U.self->desc, 88);
        if (ic) aos_make_decorative(ic);
        lv_obj_t *col = box(c, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(col, 1);
        lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(col, 6, 0);
        char safe[LX_NAME_MAX * 2];
        aos_text_safe(safe, sizeof safe, s->title);
        lv_obj_t *n = aos_label(col, safe, aos_font_body, AOS_C_TEXT);
        aos_make_decorative(n);
        char line[160];
        if (s->has_disk)
            snprintf(line, sizeof line, _("Kernel de %u KB, disco de %u MB"), (unsigned)s->kernel_kb,
                     (unsigned)s->disk_mb);
        else snprintf(line, sizeof line, _("Kernel de %u KB, sin disco"), (unsigned)s->kernel_kb);
        lv_obj_t *d = aos_label(col, line, aos_font_small, AOS_C_DIM);
        aos_make_decorative(d);
        if (s->has_state && U.cfg.save) {
            lv_obj_t *k = aos_label(col, _("Sigue donde quedó"), aos_font_small, AOS_C_GREEN);
            aos_make_decorative(k);
        }
        aos_make_decorative(col);
        if (s->has_disk && lnx_pack_disk_offer(s->dir)) disk_offer(page, i);
    }

    lv_obj_t *c = card(page);
    lv_obj_set_style_pad_ver(c, 8, 0);
    lv_obj_set_style_pad_row(c, 0, 0);
    for (int i = 0; i < 4; i++) setting_row(c, &S[i]);
}

/* ---- the console: keys ---- */

static void send_key(void *user, uint32_t key, uint8_t mods)
{
    (void)user;
    if (!U.tm.on) return;
    char b[16];
    lnx_term_lock(U.tm.term);
    bool app = lnx_term_app_cursor(U.tm.term);
    lnx_term_unlock(U.tm.term);
    size_t n = lnx_key_bytes(key, mods, app, b);
    if (n) lnx_run_send(b, n);
    lnx_view_to_bottom(U.tm.view);
}

static bool hwkey_cb(uint32_t key, uint8_t mods)
{
    if (!U.tm.on || U.tm.menu) return false;
    uint32_t k;
    uint8_t m;
    if (!lnx_hwkey(key, mods, &k, &m)) return false;
    send_key(NULL, k, m);
    return true;
}

/* ---- the console: layout ---- */

static void term_layout(void);

static void kbd_hide(void *user)
{
    (void)user;
    U.tm.kbd_on = false;
    term_layout();
}

static void tap_cb(void *user)
{
    (void)user;
    U.tm.kbd_on = !U.tm.kbd_on;
    term_layout();
}

static void kbd_btn_cb(lv_event_t *e)
{
    (void)e;
    tap_cb(NULL);
}

static void term_layout(void)
{
    if (U.tm.kbd) {
        lnx_kbd_delete(U.tm.kbd);
        U.tm.kbd = NULL;
    }
    int32_t kh = 0;
    if (U.tm.kbd_on) {
        U.tm.kbd = lnx_kbd_create(U.root, U.W, U.land, send_key, kbd_hide, NULL);
        kh = lnx_kbd_height(U.tm.kbd);
    }
    lv_obj_t *vo = lnx_view_obj(U.tm.view);
    lv_obj_set_pos(vo, 0, BAR_H);
    int cols, rows;
    lnx_view_set_size(U.tm.view, U.W, U.H - BAR_H - kh, &cols, &rows);
    if (cols != U.tm.cols || rows != U.tm.rows) {
        U.tm.cols = cols;
        U.tm.rows = rows;
        lnx_term_lock(U.tm.term);
        lnx_term_resize(U.tm.term, cols, rows);
        lnx_run_size(cols, rows);
        lnx_term_unlock(U.tm.term);
    }
    if (U.tm.msg) lv_obj_align(U.tm.msg, LV_ALIGN_TOP_MID, 0, BAR_H + 80);
}

/* ---- the console: the menu ---- */

static void menu_close(void)
{
    if (U.tm.menu) lv_obj_delete(U.tm.menu);
    U.tm.menu = NULL;
}

static void leave(bool save)
{
    menu_close();
    if (U.tm.leaving) return;
    U.tm.leaving = true;
    lnx_run_state_t st = lnx_run_state();
    if (st == LX_RUN_RUNNING || st == LX_RUN_LOADING) {
        U.tm.saving = save;
        lnx_run_finish(save);
    }
}

static void m_close_cb(lv_event_t *e) { (void)e; menu_close(); }
static void m_save_cb(lv_event_t *e) { (void)e; leave(true); }
static void m_off_cb(lv_event_t *e) { (void)e; leave(false); }

static void m_reset_cb(lv_event_t *e)
{
    (void)e;
    menu_close();
    lnx_run_reset();
    lnx_term_lock(U.tm.term);
    static const char clr[] = "\x1b[0m\x1b[2J\x1b[H";
    lnx_term_feed(U.tm.term, (const uint8_t *)clr, sizeof clr - 1);
    lnx_term_unlock(U.tm.term);
}

static void menu_open(void)
{
    if (U.tm.menu || !U.tm.on) return;
    lv_obj_t *dim = box(U.root, U.W, U.H);
    lv_obj_set_style_bg_color(dim, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(dim, LV_OPA_70, 0);
    lv_obj_add_flag(dim, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(dim, m_close_cb, LV_EVENT_CLICKED, NULL);
    U.tm.menu = dim;
    lv_obj_t *c = box(dim, LV_MIN(U.W - 48, 560), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(c, AOS_C_CARD, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(c, AOS_UI_RADIUS, 0);
    lv_obj_set_style_pad_all(c, 32, 0);
    lv_obj_set_style_pad_row(c, 18, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);              /* a tap on it does not close it */
    lv_obj_align(c, LV_ALIGN_CENTER, 0, 0);

    char safe[LX_NAME_MAX * 2];
    aos_text_safe(safe, sizeof safe, U.tm.s.title);
    lv_obj_t *t = aos_label(c, safe, aos_font_title, AOS_C_TEXT);
    aos_make_decorative(t);
    lnx_status_t st;
    lnx_run_status(&st);
    char line[200], up[16];
    fmt_tenths(up, sizeof up, st.prompt_ms);
    if (st.resumed) snprintf(line, sizeof line, _("%u MB de memoria; siguió donde había quedado."), (unsigned)st.ram_mb);
    else if (st.prompt_ms)
        snprintf(line, sizeof line, _("%u MB de memoria; arrancó en %s s."), (unsigned)st.ram_mb, up);
    else snprintf(line, sizeof line, _("%u MB de memoria; arrancando."), (unsigned)st.ram_mb);
    wrap_label(c, line, aos_font_small, AOS_C_DIM);

    lv_obj_t *b;
    if (U.cfg.save) {
        b = aos_button(c, _("Guardar y salir"), AOS_C_ACCENT, m_save_cb, NULL);
        lv_obj_set_width(b, lv_pct(100));
    }
    b = aos_button(c, _("Reiniciar"), AOS_C_CARD2, m_reset_cb, NULL);
    lv_obj_set_width(b, lv_pct(100));
    b = aos_button(c, _("Apagar sin guardar"), AOS_C_RED, m_off_cb, NULL);
    lv_obj_set_width(b, lv_pct(100));
    b = aos_button(c, _("Seguir"), AOS_C_CARD2, m_close_cb, NULL);
    lv_obj_set_width(b, lv_pct(100));
}

static void menu_btn_cb(lv_event_t *e)
{
    (void)e;
    menu_open();
}

static void back_btn_cb(lv_event_t *e)
{
    (void)e;
    leave(U.cfg.save);
}

static void msg_back_cb(lv_event_t *e)
{
    (void)e;
    close_term();
    U.screen = SCR_LIST;
    build_ui();
}

static void build_term(void)
{
    lv_obj_t *page = box(U.root, U.W, U.H);
    lv_obj_set_style_bg_color(page, lv_color_hex(C_TERM_BG), 0);
    lv_obj_set_style_bg_opa(page, LV_OPA_COVER, 0);

    U.tm.bar = box(page, U.W, BAR_H);
    lv_obj_set_style_bg_color(U.tm.bar, lv_color_hex(C_BAR), 0);
    lv_obj_set_style_bg_opa(U.tm.bar, LV_OPA_COVER, 0);
    lv_obj_t *bk = round_btn(U.tm.bar, AOS_SYM_CHEVRON_LEFT, back_btn_cb, NULL);
    lv_obj_align(bk, LV_ALIGN_LEFT_MID, 12, 0);
    int32_t tw = U.W - 96 - 2 * 80 - 24;
    char safe[LX_NAME_MAX * 2];
    aos_text_safe(safe, sizeof safe, U.tm.s.title);
    U.tm.title = aos_label(U.tm.bar, safe, aos_font_small, AOS_C_TEXT);
    lv_label_set_long_mode(U.tm.title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_size(U.tm.title, tw, lv_font_get_line_height(aos_font_small));
    lv_obj_align(U.tm.title, LV_ALIGN_LEFT_MID, 96, -15);
    aos_make_decorative(U.tm.title);
    U.tm.status = aos_label(U.tm.bar, "", aos_font_caption, AOS_C_DIM);
    lv_label_set_long_mode(U.tm.status, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_size(U.tm.status, tw, lv_font_get_line_height(aos_font_caption));
    lv_obj_align(U.tm.status, LV_ALIGN_LEFT_MID, 96, 17);
    aos_make_decorative(U.tm.status);
    lv_obj_t *mb = round_btn(U.tm.bar, AOS_SYM_DOTS_HORIZONTAL, menu_btn_cb, NULL);
    lv_obj_align(mb, LV_ALIGN_RIGHT_MID, -12, 0);
    lv_obj_t *kb = round_btn(U.tm.bar, AOS_SYM_KEYBOARD, kbd_btn_cb, NULL);
    lv_obj_align(kb, LV_ALIGN_RIGHT_MID, -12 - 68 - 12, 0);

    U.tm.view = lnx_view_create(page, U.tm.term, U.cfg.big);
    lnx_view_on_tap(U.tm.view, tap_cb, NULL);

    U.tm.msg = box(page, U.W - 2 * AOS_UI_PAD, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(U.tm.msg, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(U.tm.msg, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(U.tm.msg, 28, 0);
    lv_obj_set_style_pad_row(U.tm.msg, 18, 0);
    lv_obj_set_style_bg_color(U.tm.msg, AOS_C_CARD, 0);
    lv_obj_set_style_bg_opa(U.tm.msg, LV_OPA_90, 0);
    lv_obj_set_style_radius(U.tm.msg, AOS_UI_RADIUS, 0);
    U.tm.msg_text = aos_label(U.tm.msg, "", aos_font_body, AOS_C_TEXT);
    lv_label_set_long_mode(U.tm.msg_text, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(U.tm.msg_text, lv_pct(100));
    lv_obj_set_style_text_align(U.tm.msg_text, LV_TEXT_ALIGN_CENTER, 0);
    U.tm.msg_btns = box(U.tm.msg, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(U.tm.msg_btns, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(U.tm.msg_btns, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(U.tm.msg_btns, 16, 0);
    aos_button(U.tm.msg_btns, _("Volver"), AOS_C_CARD2, msg_back_cb, NULL);
    lv_obj_add_flag(U.tm.msg_btns, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(U.tm.msg, LV_OBJ_FLAG_HIDDEN);

    U.tm.cols = U.tm.rows = 0;
    U.tm.shown_state = (lnx_run_state_t)-1;
    term_layout();
}

static void show_msg(const char *text, bool buttons)
{
    if (!U.tm.msg) return;
    if (!text) {
        lv_obj_add_flag(U.tm.msg, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_remove_flag(U.tm.msg, LV_OBJ_FLAG_HIDDEN);
    set_text(U.tm.msg_text, text);
    if (buttons) lv_obj_remove_flag(U.tm.msg_btns, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(U.tm.msg_btns, LV_OBJ_FLAG_HIDDEN);
}

static void open_term(int index)
{
    if (index < 0 || index >= U.nsys) return;
    memset(&U.tm, 0, sizeof U.tm);
    U.tm.s = U.sys[index];
    char kbds[1][48];
    bool hw = aos_hal_usb_kbd_list(kbds, 1) > 0 || aos_hal_usb_keys_ready();
    U.tm.kbd_on = U.cfg.osk == LX_OSK_ALWAYS || (U.cfg.osk == LX_OSK_AUTO && !hw);
    U.tm.term = lnx_term_new(80, 24);
    if (!U.tm.term) {
        aos_ui_toast(_("No hay memoria para la terminal"), 2000);
        return;
    }
    U.tm.on = true;
    U.screen = SCR_TERM;
    lnx_copy(U.cfg.last, sizeof U.cfg.last, U.tm.s.dir);
    lnx_cfg_save(&U.cfg);
    lv_obj_clean(U.root);
    build_term();
    lnx_run_start(&U.tm.s, &U.cfg, U.cfg.save && U.tm.s.has_state);
    aos_ui_set_busy(U.self->desc.id, true);
    aos_ui_hwkbd_handler(hwkey_cb);
}

static void close_term(void)
{
    if (!U.tm.on) return;
    aos_ui_hwkbd_handler(NULL);
    lnx_run_stop(false);
    menu_close();
    if (U.tm.kbd) lnx_kbd_delete(U.tm.kbd);
    if (U.tm.view) lnx_view_delete(U.tm.view);
    lnx_term_free(U.tm.term);
    aos_ui_set_busy(U.self->desc.id, false);
    memset(&U.tm, 0, sizeof U.tm);
}

/* ---- the timer ---- */

/* Development: LINUX_TYPE="root\n^ls\n" types its ^-separated pieces one
 * at each prompt ("# ", "$ " or "login: "), for screenshots and tests. */
static void type_steps(const uint8_t *d, size_t n)
{
    static const char *next;
    static char tail[8];
    static bool started;
    if (!started) {
        started = true;
        next = getenv("LINUX_TYPE");
    }
    if (!next || !*next) return;
    for (size_t i = 0; i < n; i++) {
        memmove(tail, tail + 1, sizeof tail - 1);
        tail[sizeof tail - 1] = (char)d[i];
        const char *t = tail + sizeof tail;
        if (t[-1] != ' ' || !(t[-2] == '#' || t[-2] == '$' || !memcmp(t - 7, "login: ", 7))) continue;
        while (*next && *next != '^') {
            if (*next == '\\' && next[1] == 'n') {
                lnx_run_send("\r", 1);
                next += 2;
            } else lnx_run_send(next++, 1);
        }
        if (*next == '^') next++;
        if (!*next) return;
    }
}

static void term_frame(void)
{
    static uint8_t buf[8192];
    lnx_run_state_t st = lnx_run_state();
    /* leaving: once the worker is done (saved), back to the list */
    if (U.tm.leaving && st != LX_RUN_RUNNING && st != LX_RUN_LOADING && st != LX_RUN_SAVING) {
        close_term();
        U.screen = SCR_LIST;
        build_ui();
        return;
    }
    /* the console's bytes into the terminal, its answers back */
    size_t n;
    int guard = 0;
    while ((n = lnx_run_take(buf, sizeof buf)) > 0 && guard++ < 8) {
        lnx_term_lock(U.tm.term);
        lnx_term_feed(U.tm.term, buf, n);
        type_steps(buf, n);
        uint8_t rep[64];
        size_t rn = lnx_term_take_reply(U.tm.term, rep, sizeof rep);
        lnx_term_unlock(U.tm.term);
        if (rn) lnx_run_send(rep, rn);
    }
    lnx_term_lock(U.tm.term);
    uint32_t bells = lnx_term_bells(U.tm.term);
    lnx_term_unlock(U.tm.term);
    if (bells != U.tm.bells) {
        U.tm.bells = bells;
        aos_hal_beep(880, 40);
    }
    lnx_view_refresh(U.tm.view);

    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (st != U.tm.shown_state || now - U.tm.status_ms >= 500) {
        U.tm.status_ms = now;
        lnx_status_t s;
        lnx_run_status(&s);
        char line[160], t1[16];
        switch (st) {
        case LX_RUN_LOADING:
            snprintf(line, sizeof line, U.cfg.save && U.tm.s.has_state ? _("Volviendo donde quedó… %u %%")
                                                                       : _("Cargando el kernel… %u %%"),
                     (unsigned)s.progress);
            set_text(U.tm.status, line);
            break;
        case LX_RUN_RUNNING:
            if (!s.prompt_ms && !s.resumed) {
                fmt_tenths(t1, sizeof t1, s.boot_ms);
                snprintf(line, sizeof line, s.user_ms ? _("Arrancando los programas… %s s")
                                                      : _("Arrancando el kernel… %s s"), t1);
            } else if (s.resumed && s.mips < 0.05f) {
                snprintf(line, sizeof line, "%s", _("Siguió donde había quedado"));
            } else {
                char mips[16];
                snprintf(mips, sizeof mips, "%.1f", (double)s.mips);
                for (char *p = mips; *p; p++)
                    if (*p == '.') *p = ',';
                snprintf(line, sizeof line, _("%s M instrucciones/s, %u MB"), mips, (unsigned)s.ram_mb);
            }
            set_text(U.tm.status, line);
            break;
        case LX_RUN_SAVING:
            snprintf(line, sizeof line, _("Guardando dónde quedó… %u %%"), (unsigned)s.progress);
            set_text(U.tm.status, line);
            break;
        default:
            break;
        }
        if (st != U.tm.shown_state) {
            U.tm.shown_state = st;
            if (st == LX_RUN_ERROR) {
                snprintf(line, sizeof line, "%s", lnx_run_error());
                show_msg(line, true);
                set_text(U.tm.status, _("No arrancó"));
            } else if (st == LX_RUN_OFF) {
                show_msg(_("Linux se apagó."), true);
                set_text(U.tm.status, _("Apagado"));
            } else if (st == LX_RUN_SAVING) {
                show_msg(_("Guardando dónde quedó…"), false);
            } else show_msg(NULL, false);
        }
    }
}

void lnx_ui_tick(void)
{
    if (U.screen == SCR_TERM && U.tm.on) term_frame();
    if (U.screen == SCR_LIST && U.pack_label) {
        uint8_t pct;
        int r = lnx_pack_poll(&pct);
        char t[64];
        snprintf(t, sizeof t, "%u %%", (unsigned)pct);
        set_text(U.pack_label, t);
        if (r == 2 || r == -1) {
            if (r == -1) aos_ui_toast(_("No se pudo poner Linux en la tarjeta"), 3000);
            U.pack_label = NULL;
            U.disk_busy = false;
            build_ui();
        }
    }
}

/* ---- the app ---- */

static void build_ui(void)
{
    menu_close();
    lv_obj_clean(U.root);
    U.W = lv_obj_get_width(U.root);
    U.H = lv_obj_get_height(U.root);
    U.land = U.W > U.H;
    if (U.screen == SCR_TERM) build_term();
    else build_list();
}

void lnx_ui_create(aos_app_t *self, lv_obj_t *root)
{
    memset(&U, 0, sizeof U);
    U.self = self;
    U.root = root;
    U.shown = true;
    lnx_folders_make();
    lnx_cfg_load(&U.cfg);
    U.screen = SCR_LIST;
    build_ui();
    /* Development: LINUX_OPEN=<n> opens the n-th system at once */
    const char *open = getenv("LINUX_OPEN");
    if (open && open[0] >= '0' && open[0] <= '9') open_term(open[0] - '0');
}

void lnx_ui_destroy(void)
{
    if (U.tm.on) {
        aos_ui_hwkbd_handler(NULL);
        lnx_run_stop(U.cfg.save && !U.tm.leaving);
    }
    close_term();
    lv_obj_clean(U.root);
}

bool lnx_ui_back(void)
{
    if (U.screen != SCR_TERM) return false;
    if (U.tm.menu) {
        menu_close();
        return true;
    }
    lnx_run_state_t st = lnx_run_state();
    if (st == LX_RUN_ERROR || st == LX_RUN_OFF || st == LX_RUN_IDLE) {
        close_term();
        U.screen = SCR_LIST;
        build_ui();
        return true;
    }
    leave(U.cfg.save);
    return true;
}

void lnx_ui_resize(lv_obj_t *root)
{
    U.root = root;
    if (U.screen == SCR_TERM && U.tm.on) {
        /* the machine and the terminal carry on */
        menu_close();
        if (U.tm.kbd) lnx_kbd_delete(U.tm.kbd);
        if (U.tm.view) lnx_view_delete(U.tm.view);
        U.tm.kbd = NULL;
        U.tm.view = NULL;
        lv_obj_clean(U.root);
        U.W = lv_obj_get_width(root);
        U.H = lv_obj_get_height(root);
        U.land = U.W > U.H;
        build_term();
        return;
    }
    build_ui();
}

void lnx_ui_button(void)
{
    if (U.screen != SCR_TERM) return;
    if (U.tm.menu) menu_close();
    else menu_open();
}

void lnx_ui_show(bool shown)
{
    U.shown = shown;
    if (U.tm.on) lnx_run_pause(!shown);
}
