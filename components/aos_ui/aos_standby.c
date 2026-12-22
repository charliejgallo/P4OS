/*
 * P4OS - standby (aos_standby.h in aos_internal.h; Settings, Display).
 *
 * A board left alone, instead of switching its screen off, becomes a clock
 * across the room: the time very big, the date, and either the lock
 * screen's widgets (the next alarm, the sensors, the Zigbee network) or the
 * lock screen's photo behind it. Lying down the clock takes the left and
 * the widgets the right; standing it takes the top. At night (22 to 7) it
 * goes red and as dim as it can, for a bedside. A touch ends it, and with a
 * lock code the lock screen is under it.
 *
 * There is no motion sensor on this board to see it laid on its side, as a
 * phone would: it comes when the screen would have gone off (the time in
 * Settings, Display), in the orientation the board is in, and the screen
 * then stays on. Not over an app that keeps the screen awake (a game, a
 * video), and "Try it" in Settings brings it at once.
 *
 * Preferences: sb_on, sb_style (0 the clock, 1 with the widgets, 2 over the
 * photo), sb_night, sb_bright (percent).
 */
#include "aos_internal.h"
#include "aos_ui.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_lock.h"
#include "aos_theme.h"
#include "aos_fonts.h"
#include "aos_text_safe.h"
#include "aos_sys_glyphs.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#define NIGHT_FROM  22
#define NIGHT_TO    7
#define MAX_W       8               /* widgets shown, at most */

static aos_standby_cfg_t s_cfg = { .on = false, .style = 1, .night = true, .bright = 30 };
static bool s_read;

static struct {
    lv_obj_t *layer, *time, *date, *wcol;
    lv_obj_t *wcap[MAX_W], *wglyph[MAX_W], *wtext[MAX_W];
    int nw;
    bool night;
    uint32_t last_s;
    int min_drawn;
} S;

static void cfg_read(void)
{
    if (s_read) return;
    s_read = true;
    int32_t v;
    if (aos_hal_pref_get_i32("sb_on", &v)) s_cfg.on = v != 0;
    if (aos_hal_pref_get_i32("sb_style", &v) && v >= 0 && v <= 2) s_cfg.style = (uint8_t)v;
    if (aos_hal_pref_get_i32("sb_night", &v)) s_cfg.night = v != 0;
    if (aos_hal_pref_get_i32("sb_bright", &v) && v >= 1 && v <= 100) s_cfg.bright = (uint8_t)v;
}

void aos_standby_get_cfg(aos_standby_cfg_t *out)
{
    cfg_read();
    *out = s_cfg;
}

void aos_standby_set_cfg(const aos_standby_cfg_t *c)
{
    cfg_read();
    s_cfg = *c;
    if (s_cfg.style > 2) s_cfg.style = 1;
    if (s_cfg.bright < 1) s_cfg.bright = 1;
    if (s_cfg.bright > 100) s_cfg.bright = 100;
    aos_hal_pref_set_i32("sb_on", s_cfg.on);
    aos_hal_pref_set_i32("sb_style", s_cfg.style);
    aos_hal_pref_set_i32("sb_night", s_cfg.night);
    aos_hal_pref_set_i32("sb_bright", s_cfg.bright);
}

bool aos_standby_active(void) { return S.layer != NULL; }

static bool is_night(void)
{
    if (!s_cfg.night || !aos_hal_time_is_valid()) return false;
    struct tm t;
    aos_hal_time_now(&t);
    return t.tm_hour >= NIGHT_FROM || t.tm_hour < NIGHT_TO;
}

/* the clock's colour: the accent by day, a dim red at night */
static lv_color_t ink(void) { return S.night ? lv_color_hex(0xB3261E) : lv_color_white(); }
static lv_color_t ink_dim(void) { return S.night ? lv_color_hex(0x7A1A14) : lv_color_hex(0xB8C0CC); }

static void apply_brightness(void)
{
    int b = s_cfg.bright;
    if (S.night && b > 8) b = 8;
    aos_hal_brightness_hold(b);
}

static void refresh(bool force)
{
    struct tm t;
    aos_hal_time_now(&t);
    bool valid = aos_hal_time_is_valid();
    char s[16];
    if (valid) snprintf(s, sizeof s, "%d:%02d", t.tm_hour, t.tm_min);
    else snprintf(s, sizeof s, "--:--");
    if (strcmp(lv_label_get_text(S.time), s)) lv_label_set_text(S.time, s);

    /* every ten seconds: the date, the widgets (a sensor not read yet when
     * it came shows a moment later), day or night */
    int slot = t.tm_min * 6 + t.tm_sec / 10;
    if (!force && slot == S.min_drawn) return;
    S.min_drawn = slot;
    bool night = is_night();
    if (night != S.night) {
        S.night = night;
        lv_obj_set_style_text_color(S.time, ink(), 0);
        lv_obj_set_style_text_color(S.date, ink_dim(), 0);
        apply_brightness();
    }
    static const char *const DAY[7] = { N_("domingo"), N_("lunes"), N_("martes"), N_("miércoles"), N_("jueves"),
                                        N_("viernes"), N_("sábado") };
    static const char *const MON[12] = { N_("enero"), N_("febrero"), N_("marzo"), N_("abril"), N_("mayo"), N_("junio"),
                                         N_("julio"), N_("agosto"), N_("septiembre"), N_("octubre"), N_("noviembre"),
                                         N_("diciembre") };
    char d[64];
    if (valid) snprintf(d, sizeof d, _("%s %d de %s"), aos_tr(DAY[t.tm_wday % 7]), t.tm_mday, aos_tr(MON[t.tm_mon % 12]));
    else snprintf(d, sizeof d, "%s", _("sin hora todavía"));
    if (strcmp(lv_label_get_text(S.date), d)) lv_label_set_text(S.date, d);

    for (int i = 0; i < S.nw; i++) {
        char text[64] = "";
        const char *glyph = NULL;
        uint32_t rgb = 0;
        bool show = aos_lock_widget_fill(i, text, sizeof text, &glyph, &rgb);
        lv_obj_set_flag(S.wcap[i], LV_OBJ_FLAG_HIDDEN, !show);
        if (!show) continue;
        char safe[96];
        aos_text_safe(safe, sizeof safe, text);
        if (strcmp(lv_label_get_text(S.wtext[i]), safe)) lv_label_set_text(S.wtext[i], safe);
        if (glyph && strcmp(lv_label_get_text(S.wglyph[i]), glyph)) lv_label_set_text(S.wglyph[i], glyph);
        lv_obj_set_style_text_color(S.wglyph[i], S.night ? ink() : lv_color_hex(rgb ? rgb : 0xFFFFFF), 0);
        lv_obj_set_style_text_color(S.wtext[i], S.night ? ink_dim() : lv_color_white(), 0);
    }
}

static void layer_ev(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_PRESSED) aos_standby_exit();
}

static void build(void)
{
    const aos_geo_t *g = aos_ui_geo();
    S.layer = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(S.layer);
    lv_obj_set_size(S.layer, g->w, g->h);
    lv_obj_set_style_bg_color(S.layer, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(S.layer, LV_OPA_COVER, 0);
    lv_obj_add_flag(S.layer, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(S.layer, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(S.layer, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(S.layer, layer_ev, LV_EVENT_ALL, NULL);

    /* the photo: the lock screen's, darkened, behind it all */
    const lv_image_dsc_t *photo = s_cfg.style == 2 && !S.night ? aos_wall_photo_dsc(AOS_WALL_LOCK) : NULL;
    if (photo) {
        lv_obj_t *im = lv_image_create(S.layer);
        lv_obj_remove_flag(im, LV_OBJ_FLAG_CLICKABLE);
        lv_image_set_src(im, photo);
        lv_obj_set_size(im, g->w, g->h);
        lv_image_set_inner_align(im, LV_IMAGE_ALIGN_STRETCH);
        lv_obj_center(im);
        lv_obj_set_style_image_recolor(im, lv_color_black(), 0);
        lv_obj_set_style_image_recolor_opa(im, LV_OPA_40, 0);
    }

    bool widgets = s_cfg.style == 1 && aos_lock_widget_count() > 0;
    /* lying down: the clock on the left half (all of it without widgets);
     * standing: the clock in the upper part, the widgets under it */
    int32_t cw = g->landscape && widgets ? g->w * 11 / 20 : g->w;
    int32_t ch = g->landscape ? g->h : (widgets ? g->h * 11 / 20 : g->h);
    lv_obj_t *clock = lv_obj_create(S.layer);
    lv_obj_remove_style_all(clock);
    lv_obj_set_size(clock, cw, ch);
    lv_obj_set_pos(clock, 0, 0);
    lv_obj_set_flex_flow(clock, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(clock, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(clock, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(clock, LV_OBJ_FLAG_SCROLLABLE);
    S.time = aos_label(clock, "", &aos_inter_num_144, ink());
    /* big as the screen allows: the 144 px figures doubled standing, half
     * again lying down beside the widgets */
    int32_t scale = g->landscape ? (widgets ? 360 : 460) : 400;
    lv_obj_set_style_transform_scale(S.time, scale, 0);
    lv_obj_set_style_transform_pivot_x(S.time, LV_PCT(50), 0);
    lv_obj_set_style_transform_pivot_y(S.time, LV_PCT(50), 0);
    lv_obj_set_style_pad_ver(S.time, 144 * (scale - 256) / 512, 0);
    S.date = aos_label(clock, "", aos_font_title, ink_dim());
    lv_obj_set_style_pad_top(S.date, 18, 0);

    S.nw = 0;
    if (widgets) {
        S.wcol = lv_obj_create(S.layer);
        lv_obj_remove_style_all(S.wcol);
        int32_t wx = g->landscape ? cw : 0, wy = g->landscape ? 0 : ch;
        lv_obj_set_size(S.wcol, g->w - wx, g->h - wy);
        lv_obj_set_pos(S.wcol, wx, wy);
        lv_obj_set_flex_flow(S.wcol, LV_FLEX_FLOW_COLUMN);
        /* lying down, centred in the height beside the clock; standing,
         * from the top of the lower part */
        lv_obj_set_flex_align(S.wcol, g->landscape ? LV_FLEX_ALIGN_CENTER : LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START,
                              LV_FLEX_ALIGN_START);
        lv_obj_set_style_pad_row(S.wcol, 22, 0);
        lv_obj_set_style_pad_hor(S.wcol, 40, 0);
        lv_obj_remove_flag(S.wcol, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(S.wcol, LV_OBJ_FLAG_SCROLLABLE);
        int n = aos_lock_widget_count();
        for (int i = 0; i < n && i < MAX_W; i++) {
            lv_obj_t *c = lv_obj_create(S.wcol);
            lv_obj_remove_style_all(c);
            lv_obj_set_size(c, LV_PCT(100), LV_SIZE_CONTENT);
            lv_obj_set_flex_flow(c, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_column(c, 20, 0);
            lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
            S.wcap[i] = c;
            S.wglyph[i] = aos_label(c, "", &aos_sym_44, lv_color_white());
            S.wtext[i] = aos_label(c, "", aos_font_large, lv_color_white());
            lv_obj_set_flex_grow(S.wtext[i], 1);
            lv_label_set_long_mode(S.wtext[i], LV_LABEL_LONG_MODE_DOTS);
            S.nw++;
        }
    }
    S.min_drawn = -1;
    S.night = !is_night();          /* so the first refresh sets the colours */
    refresh(true);
}

bool aos_standby_enter(void)
{
    if (S.layer) return true;
    cfg_read();
    /* with a lock code, the lock screen is what a touch finds under it */
    aos_lock_now();
    build();
    aos_lock_under_standby(true);
    apply_brightness();
    aos_hal_activity();
    aos_hal_log("ui", "standby (%s, %s)", aos_ui_geo()->landscape ? "lying down" : "standing",
                s_cfg.style == 0 ? "the clock" : s_cfg.style == 1 ? "with the widgets" : "over the photo");
    return true;
}

void aos_standby_exit(void)
{
    if (!S.layer) return;
    lv_obj_delete_async(S.layer);
    memset(&S.wcap, 0, sizeof S.wcap);
    S.layer = NULL;
    S.time = S.date = S.wcol = NULL;
    S.nw = 0;
    aos_lock_under_standby(false);
    aos_hal_brightness_hold(0);
    aos_hal_activity();
}

void aos_standby_layout(void)
{
    if (!S.layer) return;
    lv_obj_delete(S.layer);
    S.layer = NULL;
    build();
}

/* aos_ui_tick, before the screen's idle policy: in standby the screen stays
 * on; idle long enough with it on, it comes instead of the screen going off */
void aos_standby_tick(bool keep_awake)
{
    if (S.layer) {
        aos_hal_activity();
        uint32_t now = lv_tick_get() / 1000;
        if (now != S.last_s) {
            S.last_s = now;
            refresh(false);
        }
        return;
    }
    cfg_read();
    if (!s_cfg.on || keep_awake || !aos_hal_display_is_on()) return;
    uint32_t active_s = 0, aod_s = 0;
    aos_hal_screen_timeouts_get(&active_s, &aod_s);
    /* just before it would go off; with "Never", after two minutes */
    uint32_t after_ms = (active_s > 4 ? active_s - 2 : 120) * 1000u;
    if (lv_display_get_inactive_time(NULL) >= after_ms) aos_standby_enter();
}
