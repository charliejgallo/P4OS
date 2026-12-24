/*
 * P4OS - UI runtime: the host of the apps and the glue of the shell.
 *
 * The active screen holds three containers, bottom to top:
 *
 *     wall     the wallpaper
 *     home     the home screen (aos_home.c)
 *     apps     one root per living app; only the one in front is visible
 *
 * and lv_layer_top() holds what floats over everything: the status bar, the
 * home indicator, the pull-down panels. Banners and toasts go on
 * lv_layer_sys(), over the panels.
 *
 * System gestures are read at the input device, before LVGL sees the touch
 * (read_wrap): a drag that starts on an edge and goes the right way is taken
 * from the app (lv_indev_wait_release, so nothing under the finger clicks)
 * and drives the shell instead. Bottom edge up: home, or the switcher if
 * the finger rests. Left edge right: back. Down from the middle of the home
 * screen: the search (aos_search.c). Top edge down: notifications on
 * the left half, the control centre on the right half.
 *
 * Apps keep AmoledOS's life cycle. What P4OS adds is multitasking: leaving
 * an app with AOS_APP_FLAG_KEEP or BACKGROUND hides it instead of destroying
 * it (up to AOS_UI_ALIVE_MAX of them, the one in front and two hidden; the
 * least recently used goes first).
 * Watch apps have neither flag and are destroyed on leaving, exactly as on
 * the watch, because some of them only stop their timers in destroy().
 *
 * Apps in the background (2026-10-08). Nearly every app has KEEP, the heavy
 * games too, and a hidden game holds megabytes of PSRAM that the next one
 * may need. So on leaving, a keepable app is measured (the PSRAM free when
 * it was created, less the PSRAM free now) and looked at for anything it
 * left running: BACKGROUND, aos_ui_set_busy(), header pins claimed while it
 * was in front (aos_io_held_for_app), the worker going, the speaker or the
 * microphone open, a recording going. Then, by the "bg_mode" preference (Settings,
 * Developer): AUTO (the default) closes a card app unless it is busy, and
 * one of the firmware's if it holds 1 MB or more and is not busy (since
 * 2026-11-29: a card app kept for nothing only fragments the PSRAM, and an
 * app with something to do in the background sets BACKGROUND while it has
 * it); CLOSE closes any unless it is busy; KEEP keeps it, as before.
 * In AUTO and CLOSE, below 8 MB of free PSRAM the hidden apps that are not
 * busy are closed too, the least recently used first. Nothing in the apps
 * changes: a game holds megabytes and nothing else, and goes; the PWM app
 * holds its pins and stays; RF stays while it plays.
 */
#include "aos_a11y.h"
#include "aos_ui.h"
#include "aos_eth.h"
#include "aos_internal.h"
#include "aos_access.h"
#include "aos_lock.h"
#include "aos_pair_ui.h"
#include "aos_sshkey_ui.h"
#include "aos_backup_ui.h"
#include "aos_hal.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_menu.h"
#include "aos_icon_ops.h"
#include "aos_icon_pack.h"
#include "aos_font_z.h"
#include "aos_io.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* -------------------------------------------------------------------------- */
/* State                                                                       */
/* -------------------------------------------------------------------------- */

/* Apps live in fixed slots: a pointer to an app stays valid while it is
 * registered (the watch sorted the array in place, which moved apps under
 * the pointers the runtime kept). The order is a separate index. */
static aos_app_t s_apps[AOS_MAX_APPS] AOS_BSS_PSRAM;     /* 23 KB, read by the UI task only */
static bool      s_used[AOS_MAX_APPS];
static int       s_order[AOS_MAX_APPS];
static int       s_count;

static aos_app_t *s_cur;              /* in front, NULL on the home screen */
static aos_geo_t  s_geo;
static bool       s_landscape;        /* the person's choice               */
static int        s_forced_rot = -1;  /* an app's orientation, while in front */

static lv_obj_t *s_wall, *s_home, *s_appl;
static lv_obj_t *s_indicator;
static lv_obj_t *s_curtain;           /* the zoom from/to an icon */
static lv_area_t s_launch_rect;
static bool      s_launch_rect_valid;

static bool s_block_gestures;
static int  s_last_swipe = LV_DIR_NONE;

/* requests from other tasks, applied in aos_ui_tick() */
static volatile bool s_req_menu, s_req_icons, s_req_nav_pending;
static volatile aos_ui_nav_t s_req_nav;
static volatile int  s_req_landscape = -2;
static char s_req_open[48], s_req_lang[8], s_req_toast[96];
static volatile bool s_req_open_pending, s_req_lang_pending, s_req_toast_pending;

static void relayout_all(void);
static void wall_dyn_tick(void);
static void leave_current(bool destroy_now);

/* -------------------------------------------------------------------------- */
/* Geometry                                                                    */
/* -------------------------------------------------------------------------- */

static void geo_update(void)
{
    s_geo.w = aos_hal_screen_w();
    s_geo.h = aos_hal_screen_h();
    s_geo.landscape = s_geo.w > s_geo.h;
    s_geo.bar_h = s_geo.landscape ? 40 : 48;
    s_geo.bottom_h = s_geo.landscape ? 20 : 28;
}

const aos_geo_t *aos_ui_geo(void) { return &s_geo; }
lv_obj_t *aos_ui_wall(void) { return s_wall; }
lv_obj_t *aos_ui_home_layer(void) { return s_home; }
lv_obj_t *aos_ui_app_layer(void) { return s_appl; }

static void app_root_area(const aos_app_t *app, lv_area_t *a)
{
    bool full = app && (app->desc.flags & (AOS_APP_FLAG_FULLSCREEN | AOS_APP_FLAG_UNDER_BAR));
    a->x1 = 0;
    a->y1 = full ? 0 : s_geo.bar_h;
    a->x2 = s_geo.w - 1;
    a->y2 = s_geo.h - 1 - ((app && (app->desc.flags & AOS_APP_FLAG_FULLSCREEN)) ? 0 : s_geo.bottom_h);
}

void aos_ui_app_area(int32_t *w, int32_t *h)
{
    lv_area_t a;
    app_root_area(s_cur, &a);
    if (w) *w = lv_area_get_width(&a);
    if (h) *h = lv_area_get_height(&a);
}

/* -------------------------------------------------------------------------- */
/* Registry                                                                    */
/* -------------------------------------------------------------------------- */

static int slot_of(const char *id)
{
    for (int i = 0; i < s_count; i++) {
        aos_app_t *a = &s_apps[s_order[i]];
        if (a->desc.id && strcmp(a->desc.id, id) == 0) return s_order[i];
    }
    return -1;
}

static void sort_order(void)
{
    for (int i = 1; i < s_count; i++) {
        int key = s_order[i], j = i - 1;
        while (j >= 0 && s_apps[s_order[j]].desc.order > s_apps[key].desc.order) {
            s_order[j + 1] = s_order[j];
            j--;
        }
        s_order[j + 1] = key;
    }
}

static bool s_hold_home, s_home_dirty;

bool aos_ui_register_app(const aos_app_t *app)
{
    if (!app || !app->desc.id) return false;
    if (slot_of(app->desc.id) >= 0) {
        aos_hal_log("ui", "duplicate app: %s", app->desc.id);
        return false;
    }
    int slot = -1;
    for (int i = 0; i < AOS_MAX_APPS; i++) if (!s_used[i]) { slot = i; break; }
    if (slot < 0) {
        aos_hal_log("ui", "%s does not fit: all %d app slots are taken", app->desc.id, AOS_MAX_APPS);
        return false;
    }
    s_apps[slot] = *app;
    s_apps[slot].inst = NULL;
    s_apps[slot].root = NULL;
    s_apps[slot].running = false;
    s_apps[slot].badge = 0;
    s_used[slot] = true;
    s_order[s_count++] = slot;
    sort_order();
    if (s_hold_home) s_home_dirty = true;
    else if (s_home) aos_home_rebuild();
    return true;
}

void aos_ui_hold_home(bool hold)
{
    s_hold_home = hold;
    if (!hold && s_home_dirty) {
        s_home_dirty = false;
        if (s_home) aos_home_rebuild();
    }
}

/* apps in the background: per app, what leave_current() measured (see the
 * top of this file) */
#define BG_CLOSE_KB     1024        /* AUTO closes an app holding this much */
#define BG_LOW_KB       (8 * 1024)  /* below this much free PSRAM, hidden apps go */

static uint32_t s_psram_at_create_kb[AOS_MAX_APPS];
static uint32_t s_lent_kb[AOS_MAX_APPS];         /* what the wallpaper and the home screen let go for it */
static uint32_t s_fonts_kb[AOS_MAX_APPS];        /* the fonts open then (aos_font_z.c): not its either */
static uint32_t s_held_kb[AOS_MAX_APPS];
static uint32_t s_min_free_kb[AOS_MAX_APPS];      /* the least free PSRAM seen while it was in front */
static bool s_busy[AOS_MAX_APPS];
static const char *s_left_busy[AOS_MAX_APPS];     /* what it had running when it left */
/* an app just closed: is the PSRAM it had back? Checked a moment later
 * (its .so is unloaded on the next aos_dynapp_tick), from home, and only if
 * nothing was created meanwhile; what is missing is logged */
static uint32_t s_closed_ms[AOS_MAX_APPS], s_creates;
static uint32_t s_closed_creates[AOS_MAX_APPS];

static void need_learn(const aos_app_t *app);

static void destroy_app(aos_app_t *app)
{
    if (!app->running && !app->root) return;
    if (app->running) need_learn(app);
    aos_hwkbd_app_gone(app->desc.id);
    aos_hwmouse_app_gone(app->desc.id);
    aos_statusbar_app_gone(app->desc.id);      /* its glyph in the bar, if it had one */
    if (app->running && app->destroy) app->destroy(app, app->inst);
    if (app->root) lv_obj_delete(app->root);
    aos_i18n_app_forget(app->desc.id);         /* its strings, now that nothing points into them */
    app->inst = NULL;
    app->root = NULL;
    app->running = false;
    int s = (int)(app - s_apps);
    s_busy[s] = false;
    s_left_busy[s] = NULL;
    s_held_kb[s] = 0;
    if (s_psram_at_create_kb[s]) {
        s_closed_ms[s] = (uint32_t)aos_hal_uptime_ms() | 1;
        s_closed_creates[s] = s_creates;
    }
}

static uint32_t psram_free_kb(void);

static void closed_check_tick(void)
{
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    for (int i = 0; i < AOS_MAX_APPS; i++) {
        /* 5 s: at 1.5 s the wallpaper was still reading its photo back and
         * the home screen making its icons again after a game, and Planeo
         * looked 2 MB short that a moment later were there (on the board,
         * 2026-11-25) */
        if (!s_closed_ms[i] || now - s_closed_ms[i] < 5000) continue;
        if (s_cur || s_closed_creates[i] != s_creates) {      /* something else took memory since */
            s_closed_ms[i] = 0;
            continue;
        }
        /* the wallpaper has its photos again by now: they were never the app's */
        uint32_t free_kb = psram_free_kb(), at = s_psram_at_create_kb[i];
        at = at > s_lent_kb[i] ? at - s_lent_kb[i] : at;
        /* nor are the fonts open now that were not (aos_font_z.c) */
        free_kb += aos_font_z_mem() / 1024;
        at += s_fonts_kb[i];
        int32_t short_kb = (int32_t)at - (int32_t)free_kb;
        if (short_kb > 256) {
            aos_hal_log("ui", "%s closed, and %d KB of PSRAM did not come back (free %u KB, %u when it opened)",
                        s_apps[i].desc.id, (int)short_kb, (unsigned)free_kb, (unsigned)at);
        } else {
            aos_hal_log("ui", "%s closed: its PSRAM is back (free %u KB, %u when it opened)", s_apps[i].desc.id,
                        (unsigned)free_kb, (unsigned)at);
        }
        s_closed_ms[i] = 0;
    }
}

bool aos_ui_unregister_app(const char *id)
{
    int slot = id ? slot_of(id) : -1;
    if (slot < 0) return false;
    aos_app_t *app = &s_apps[slot];
    if (s_cur == app) aos_ui_home();
    destroy_app(app);
    aos_icon_clear_ops(id);
    s_used[slot] = false;
    for (int i = 0; i < s_count; i++) {
        if (s_order[i] == slot) {
            memmove(&s_order[i], &s_order[i + 1], (size_t)(s_count - i - 1) * sizeof(int));
            s_count--;
            break;
        }
    }
    if (s_home) aos_home_rebuild();
    return true;
}

int aos_ui_app_count(void) { return s_count; }
const aos_app_t *aos_ui_app_at(int index) { return (index >= 0 && index < s_count) ? &s_apps[s_order[index]] : NULL; }
aos_app_t *aos_ui_app_find(const char *id) { int s = id ? slot_of(id) : -1; return s >= 0 ? &s_apps[s] : NULL; }
const char *aos_ui_current_app(void) { return s_cur ? s_cur->desc.id : NULL; }
/* an app is in front, or being made (its create() runs before it is s_cur) */
static aos_app_t *s_creating;
const char *aos_ui_in_app(void) { return s_cur ? s_cur->desc.id : s_creating ? s_creating->desc.id : NULL; }
lv_obj_t *aos_ui_app_root(aos_app_t *app) { return app ? app->root : NULL; }

int aos_ui_alive(aos_app_t **out, int max)
{
    int n = 0;
    for (int i = 0; i < AOS_MAX_APPS; i++)
        if (s_used[i] && s_apps[i].running && n < max) out[n++] = &s_apps[i];
    /* most recent first */
    for (int i = 1; i < n; i++) {
        aos_app_t *k = out[i];
        int j = i - 1;
        while (j >= 0 && out[j]->last_used_ms < k->last_used_ms) { out[j + 1] = out[j]; j--; }
        out[j + 1] = k;
    }
    return n;
}

void aos_ui_set_badge(const char *id, int count)
{
    aos_app_t *a = aos_ui_app_find(id);
    if (!a || a->badge == count) return;
    a->badge = count;
    aos_home_badges_refresh();
}

/* -------------------------------------------------------------------------- */
/* Orientation                                                                 */
/* -------------------------------------------------------------------------- */

static int wanted_rotation(const aos_app_t *app)
{
    int want = s_landscape ? 90 : 0;
    if (app) {
        uint32_t f = app->desc.flags & (AOS_APP_FLAG_PORTRAIT | AOS_APP_FLAG_LANDSCAPE);
        if (f == AOS_APP_FLAG_PORTRAIT) want = 0;
        else if (f == AOS_APP_FLAG_LANDSCAPE) want = 90;
    }
    return want;
}

/* Turns the screen if 'app' needs it; returns true if it turned. */
static bool apply_rotation(const aos_app_t *app)
{
    int want = wanted_rotation(app);
    if (aos_hal_display_get_rotation() == want) return false;
    aos_hal_display_set_rotation(want);
    s_forced_rot = (want != (s_landscape ? 90 : 0)) ? want : -1;
    relayout_all();
    return true;
}

static void place_root(aos_app_t *app)
{
    lv_area_t a;
    app_root_area(app, &a);
    lv_obj_set_pos(app->root, a.x1, a.y1);
    lv_obj_set_size(app->root, lv_area_get_width(&a), lv_area_get_height(&a));
}

/* The app's UI no longer matches the screen: resize() if it can, else a new
 * one. Background apps are dealt with when they come back to the front. */
static void refit_app(aos_app_t *app)
{
    if (!app->running || app->created_rot == aos_hal_display_get_rotation()) return;
    place_root(app);
    lv_obj_update_layout(app->root);
    if (app->resize && app->resize(app, app->inst, app->root)) {
        app->created_rot = aos_hal_display_get_rotation();
        return;
    }
    aos_hwkbd_app_gone(app->desc.id);
    aos_hwmouse_app_gone(app->desc.id);
    if (app->destroy) app->destroy(app, app->inst);
    lv_obj_clean(app->root);
    s_creating = app;
    app->inst = app->create ? app->create(app, app->root) : NULL;
    s_creating = NULL;
    app->created_rot = aos_hal_display_get_rotation();
}

static void relayout_all(void)
{
    aos_search_close();             /* laid out for the other shape */
    geo_update();
    lv_obj_t *layers[] = { s_wall, s_home, s_appl };
    for (int i = 0; i < 3; i++) {
        lv_obj_set_size(layers[i], s_geo.w, s_geo.h);
        lv_obj_set_pos(layers[i], 0, 0);
    }
    aos_statusbar_layout();
    aos_panels_layout();
    aos_banner_layout();
    aos_home_rebuild();
    lv_obj_set_pos(s_indicator, (s_geo.w - lv_obj_get_width(s_indicator)) / 2, s_geo.h - s_geo.bottom_h / 2 - 3);
    if (s_cur) refit_app(s_cur);
    aos_lock_layout();
    aos_standby_layout();
    aos_pair_ui_layout();
    aos_sshkey_ui_layout();
    aos_backup_ui_layout();
    aos_wall_photo_relayout();
}

void aos_ui_set_landscape(bool landscape)
{
    s_landscape = landscape;
    aos_hal_pref_set_i32("landscape", landscape);
    apply_rotation(s_cur);
    /* the app in front forced the other orientation: nothing turns now, but
     * it will when that app leaves */
}

bool aos_ui_landscape(void) { return s_landscape; }

/* -------------------------------------------------------------------------- */
/* Opening and closing                                                         */
/* -------------------------------------------------------------------------- */

void aos_ui_set_launch_rect(const lv_area_t *icon)
{
    if (icon) { s_launch_rect = *icon; s_launch_rect_valid = true; }
    else s_launch_rect_valid = false;
}

static void curtain_anim_cb(void *var, int32_t v)
{
    /* v: 0 = the icon's rectangle, 1024 = the whole screen */
    lv_obj_t *c = var;
    lv_area_t from = s_launch_rect_valid ? s_launch_rect
                                         : (lv_area_t){ s_geo.w / 2 - 60, s_geo.h / 2 - 60, s_geo.w / 2 + 60, s_geo.h / 2 + 60 };
    int32_t x1 = from.x1 + (0 - from.x1) * v / 1024;
    int32_t y1 = from.y1 + (0 - from.y1) * v / 1024;
    int32_t x2 = from.x2 + (s_geo.w - 1 - from.x2) * v / 1024;
    int32_t y2 = from.y2 + (s_geo.h - 1 - from.y2) * v / 1024;
    lv_obj_set_pos(c, x1, y1);
    lv_obj_set_size(c, x2 - x1 + 1, y2 - y1 + 1);
    lv_obj_set_style_radius(c, AOS_UI_ICON_RADIUS + (40 - AOS_UI_ICON_RADIUS) * v / 1024, 0);
}

static void curtain_opa_cb(void *var, int32_t v) { lv_obj_set_style_opa(var, (lv_opa_t)v, 0); }

static void curtain_done(lv_anim_t *a)
{
    lv_obj_add_flag(s_curtain, LV_OBJ_FLAG_HIDDEN);
}

/* Once the app covers the screen: the home screen goes out of the draw tree,
 * and the strips above and below the app's root (status bar, home
 * indicator) take the app's background instead of the wallpaper's. */
static void home_hide_done(lv_anim_t *a)
{
    if (!s_cur) return;
    lv_obj_add_flag(s_home, LV_OBJ_FLAG_HIDDEN);
    /* nobody sees the lock screen's photo behind an app: a decode on its
     * way is dropped; one already in its PSRAM slot stays (aos_wallpaper.c:
     * the slots keep the free PSRAM in one piece). The home screen's stays
     * too; an app that needs it all says so (aos_ui_wall_photo_spare) */
    if (!aos_lock_is_locked()) aos_wall_photo_want(AOS_WALL_LOCK, false);
    lv_obj_set_style_bg_color(s_appl, lv_obj_get_style_bg_color(s_cur->root, 0), 0);
    lv_obj_set_style_bg_opa(s_appl, LV_OPA_COVER, 0);
}

/* The zoom: a plain rectangle in the app's colour grows from the icon to
 * the screen (or shrinks back), and fades while the real content shows
 * underneath. Animating the app's own tree (a scale transform) would make
 * LVGL render it into a full-screen layer on every frame. */
static void curtain_run(uint32_t color, bool opening)
{
    /* reduce motion: the app is just there */
    if (aos_a11y_reduce_motion()) {
        lv_obj_add_flag(s_curtain, LV_OBJ_FLAG_HIDDEN);
        if (opening) home_hide_done(NULL);
        return;
    }
    lv_obj_set_style_bg_color(s_curtain, lv_color_hex(color), 0);
    lv_obj_set_style_opa(s_curtain, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_curtain, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_curtain);

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_curtain);
    lv_anim_set_exec_cb(&a, curtain_anim_cb);
    lv_anim_set_values(&a, opening ? 0 : 1024, opening ? 1024 : 0);
    lv_anim_set_duration(&a, opening ? 220 : 200);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    if (opening) lv_anim_set_completed_cb(&a, home_hide_done);
    lv_anim_start(&a);

    lv_anim_t f;
    lv_anim_init(&f);
    lv_anim_set_var(&f, s_curtain);
    lv_anim_set_exec_cb(&f, curtain_opa_cb);
    lv_anim_set_values(&f, LV_OPA_COVER, LV_OPA_TRANSP);
    lv_anim_set_delay(&f, opening ? 140 : 60);
    lv_anim_set_duration(&f, 160);
    lv_anim_set_completed_cb(&f, curtain_done);
    lv_anim_start(&f);
}

static bool keepable(const aos_app_t *app)
{
    return app->desc.flags & (AOS_APP_FLAG_KEEP | AOS_APP_FLAG_BACKGROUND);
}

static const char *busy_why(const aos_app_t *app, bool leaving);

/* More than AOS_UI_ALIVE_MAX apps alive: the least recently used go, but
 * never one with something running (busy_why(): a logger in the background,
 * music, pins it drives), which would stop doing it until reopened. With
 * all of them busy the count may go over; memory has trim_for_memory(). */
static void enforce_alive_max(aos_app_t *keep)
{
    aos_app_t *alive[AOS_MAX_APPS];
    int n = aos_ui_alive(alive, AOS_MAX_APPS);
    for (int i = n - 1; i >= 0 && n > AOS_UI_ALIVE_MAX; i--) {
        if (alive[i] == keep || alive[i] == s_cur || busy_why(alive[i], false)) continue;
        aos_hal_log("ui", "closing %s: more than %d apps alive", alive[i]->desc.id, AOS_UI_ALIVE_MAX);
        destroy_app(alive[i]);
        n--;
    }
}

/* Takes the app in front off the screen (hide(), and destroy() unless it is
 * one that is kept). */
/* ---- apps in the background (see the top of this file) ---- */

static int slot_of_app(const aos_app_t *app) { return (int)(app - s_apps); }

static uint32_t psram_free_kb(void)
{
    uint32_t p = 0;
    aos_hal_heap_info(NULL, &p);
    return p / 1024;
}

static bool (*s_is_card_app)(const char *id);

void aos_ui_set_card_app_fn(bool (*fn)(const char *id)) { s_is_card_app = fn; }

int aos_ui_bg_mode(void)
{
    int32_t v = AOS_UI_BG_AUTO;
    aos_hal_pref_get_i32("bg_mode", &v);
    return v >= AOS_UI_BG_AUTO && v <= AOS_UI_BG_KEEP ? (int)v : AOS_UI_BG_AUTO;
}

void aos_ui_set_bg_mode(int mode)
{
    if (mode == AOS_UI_BG_AUTO) aos_hal_pref_erase("bg_mode");
    else aos_hal_pref_set_i32("bg_mode", mode);
}

void aos_ui_set_busy(const char *id, bool busy)
{
    int s = id ? slot_of(id) : -1;
    if (s >= 0) s_busy[s] = busy;
}

uint32_t aos_ui_app_held_kb(const aos_app_t *app) { return app ? s_held_kb[slot_of_app(app)] : 0; }

/* What the app has running that must not stop, or NULL. 'leaving': it was in
 * front just now, so the speaker, the microphone and a recording are its. */
static const char *busy_why(const aos_app_t *app, bool leaving)
{
    int s = slot_of_app(app);
    if (app->desc.flags & AOS_APP_FLAG_BACKGROUND) return "background";
    if (s_busy[s]) return "busy";
    if (aos_io_held_for_app(app->desc.id)) return "pins";
    if (leaving) {
        /* the system's one worker is the front app's: an export, a decode */
        if (aos_hal_worker_running()) return "busy";
        if (aos_hal_spk_is_open()) return "audio";
        aos_mic_status_t m;
        if (aos_hal_mic_status(&m) && m.open) return "microphone";
        aos_rec_status_t r;
        if (aos_hal_rec_status(&r) && r.state != AOS_REC_IDLE) return "recording";
        return NULL;
    }
    /* hidden: what it had when it left, while that is still going */
    const char *w = s_left_busy[s];
    if (w && !strcmp(w, "audio") && aos_hal_spk_is_open()) return w;
    if (w && !strcmp(w, "microphone")) {
        aos_mic_status_t m;
        if (aos_hal_mic_status(&m) && m.open) return w;
    }
    if (w && !strcmp(w, "recording")) {
        aos_rec_status_t r;
        if (aos_hal_rec_status(&r) && r.state != AOS_REC_IDLE) return w;
    }
    return NULL;
}

const char *aos_ui_app_busy(const aos_app_t *app) { return app && app->running ? busy_why(app, false) : NULL; }

/* Keep this app, which is leaving and could be kept, or close it? */
static bool keep_on_leaving(aos_app_t *app)
{
    int s = slot_of_app(app);
    uint32_t now = psram_free_kb(), at = s_psram_at_create_kb[s];
    s_held_kb[s] = at > now ? at - now : 0;
    const char *why = busy_why(app, true);
    s_left_busy[s] = why;
    int mode = aos_ui_bg_mode();
    /* AUTO keeps a small one of the firmware's (Ajustes, Archivos: built
     * again in a moment, but keeping them keeps where you were), never a
     * card app with nothing to do: its code and its heap are pieces of
     * PSRAM, and every one kept for nothing fragments it for the next
     * (2026-11-29). An app with something to do says so: BACKGROUND while
     * it has it, aos_ui_set_busy(), pins, audio. */
    bool small = s_held_kb[s] < BG_CLOSE_KB && !(s_is_card_app && s_is_card_app(app->desc.id));
    bool keep = mode == AOS_UI_BG_KEEP || why || (mode == AOS_UI_BG_AUTO && small);
    aos_hal_log("ui", "%s %s on leaving: it holds %u KB of PSRAM%s%s", keep ? "keeping" : "closing", app->desc.id,
                (unsigned)s_held_kb[s], why ? ", running: " : "", why ? why : "");
    return keep;
}

/* Below BG_LOW_KB of free PSRAM, the hidden apps that are not busy go, the
 * least recently used first. */
static void trim_for_memory(void)
{
    if (aos_ui_bg_mode() == AOS_UI_BG_KEEP) return;
    aos_app_t *alive[AOS_MAX_APPS];
    int n = aos_ui_alive(alive, AOS_MAX_APPS);
    for (int i = n - 1; i >= 0 && psram_free_kb() < BG_LOW_KB; i--) {
        if (alive[i] == s_cur || busy_why(alive[i], false)) continue;
        aos_hal_log("ui", "closing %s: %u KB of PSRAM free, under %u", alive[i]->desc.id, (unsigned)psram_free_kb(),
                    (unsigned)BG_LOW_KB);
        destroy_app(alive[i]);
    }
}

/* A game is opening: the apps waiting in the background go, all that are
 * not busy (playing, recording, serving the portal: busy_why), whatever the
 * free PSRAM. Planeo's world needs ~11 MB at its peak and left the board
 * with 517 KB free even with nothing else open (on the board, 2026-11-25). */
static void trim_for_game(const aos_app_t *game)
{
    aos_app_t *alive[AOS_MAX_APPS];
    int n = aos_ui_alive(alive, AOS_MAX_APPS);
    for (int i = n - 1; i >= 0; i--) {
        if (alive[i] == s_cur || alive[i] == game || busy_why(alive[i], false)) continue;
        aos_hal_log("ui", "closing %s for %s", alive[i]->desc.id, game->desc.id);
        destroy_app(alive[i]);
    }
}

/* ---- what a big app needs, learnt ----
 * The most PSRAM an app took while in front (what was free when it was
 * created, less the least seen free while it ran, sampled from the tick),
 * kept for the apps that took 3 MB or more, in the preference "app_need"
 * ("id=KB;..."). Opening one again with less free than that and a margin,
 * the apps waiting in the background that are not busy go first: Planeo
 * opens with plenty free and only then asks for ~11 MB. A game always
 * does this (trim_for_game). */
#define NEED_PREF    "app_need"
#define NEED_MIN_KB  3072
#define NEED_SPARE   1536
#define NEED_MAX     48         /* 24 were full on the board (2026-12-21) */
#define NEED_TEXT    1536

static struct { char id[40]; uint32_t kb; } s_need[NEED_MAX];
static int s_nneed = -1;                /* -1: not read yet */

static void need_load(void)
{
    if (s_nneed >= 0) return;
    s_nneed = 0;
    char t[NEED_TEXT];
    if (!aos_hal_pref_get_str(NEED_PREF, t, sizeof t)) return;
    for (char *p = t; *p && s_nneed < NEED_MAX;) {
        char *e = strchr(p, ';'), *eq = strchr(p, '=');
        if (e) *e = 0;
        if (eq && (!e || eq < e) && eq - p < (int)sizeof s_need[0].id) {
            size_t l = (size_t)(eq - p);
            memcpy(s_need[s_nneed].id, p, l);
            s_need[s_nneed].id[l] = 0;
            s_need[s_nneed].kb = (uint32_t)strtoul(eq + 1, NULL, 10);
            if (s_need[s_nneed].kb) s_nneed++;
        }
        if (!e) break;
        p = e + 1;
    }
}

/* at boot, for the log: what each took at the most, six to a line */
static void need_log(void)
{
    need_load();
    char t[200];
    int n = 0;
    for (int i = 0; i < s_nneed; i++) {
        n += snprintf(t + n, sizeof t - (size_t)n, "%s%s %u", n ? ", " : "", s_need[i].id, (unsigned)s_need[i].kb);
        if (n > 150 || i % 6 == 5 || i == s_nneed - 1) {
            aos_hal_log("ui", "the most PSRAM apps took (KB): %s", t);
            n = 0;
        }
    }
}

static uint32_t need_of(const char *id)
{
    need_load();
    for (int i = 0; i < s_nneed; i++)
        if (!strcmp(s_need[i].id, id)) return s_need[i].kb;
    return 0;
}

static void need_learn(const aos_app_t *app)
{
    int s = slot_of_app(app);
    uint32_t at = s_psram_at_create_kb[s], least = s_min_free_kb[s];
    if (!at || !least || least >= at || !app->desc.id) return;
    uint32_t kb = at - least;
    if (kb < NEED_MIN_KB || strlen(app->desc.id) >= sizeof s_need[0].id) return;
    need_load();
    int i = 0;
    while (i < s_nneed && strcmp(s_need[i].id, app->desc.id)) i++;
    if (i < s_nneed && s_need[i].kb >= kb) return;          /* the most seen stays */
    if (i == s_nneed) {
        if (s_nneed == NEED_MAX) {                          /* the smallest makes room */
            i = 0;
            for (int k = 1; k < s_nneed; k++) if (s_need[k].kb < s_need[i].kb) i = k;
            if (s_need[i].kb >= kb) return;
        } else
            s_nneed++;
    }
    snprintf(s_need[i].id, sizeof s_need[0].id, "%s", app->desc.id);
    s_need[i].kb = kb;
    char t[NEED_TEXT];
    int n = 0;
    t[0] = 0;
    for (int k = 0; k < s_nneed && n < (int)sizeof t - 60; k++)
        n += snprintf(t + n, sizeof t - (size_t)n, "%s%s=%u", k ? ";" : "", s_need[k].id, (unsigned)s_need[k].kb);
    aos_hal_pref_set_str(NEED_PREF, t);
    aos_hal_log("ui", "%s took up to %u KB of PSRAM: remembered", app->desc.id, (unsigned)kb);
}

/* the least free PSRAM while the app in front runs, every half second */
static void need_tick(void)
{
    static uint32_t last;
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (!s_cur || now - last < 500) return;
    last = now;
    int s = slot_of_app(s_cur);
    uint32_t f = psram_free_kb();
    if (!s_min_free_kb[s] || f < s_min_free_kb[s]) s_min_free_kb[s] = f;
}

/* ---- apps that start with the board (aos_ui.h) ----
 * A comma-separated list of ids in the preference "boot_apps". */
#define BOOT_KEY "boot_apps"
#define BOOT_MAX 256

void aos_ui_boot_start_ids(char *out, size_t n)
{
    if (!out || !n) return;
    out[0] = 0;
    aos_hal_pref_get_str(BOOT_KEY, out, n);
}

static bool boot_has(const char *list, const char *id)
{
    size_t l = strlen(id);
    for (const char *p = list; p && *p; ) {
        const char *e = strchr(p, ',');
        size_t k = e ? (size_t)(e - p) : strlen(p);
        if (k == l && !strncmp(p, id, l)) return true;
        p = e ? e + 1 : NULL;
    }
    return false;
}

bool aos_ui_boot_start_get(const char *id)
{
    if (!id) return false;
    char l[BOOT_MAX];
    aos_ui_boot_start_ids(l, sizeof l);
    return boot_has(l, id);
}

bool aos_ui_boot_start_set(const char *id, bool on)
{
    if (!id || !*id || strchr(id, ',')) return false;
    char l[BOOT_MAX], out[BOOT_MAX] = "";
    aos_ui_boot_start_ids(l, sizeof l);
    if (boot_has(l, id) == on) return true;
    size_t o = 0;
    /* the others as they were */
    for (const char *p = l; *p; ) {
        const char *e = strchr(p, ',');
        size_t k = e ? (size_t)(e - p) : strlen(p);
        if (k && !(k == strlen(id) && !strncmp(p, id, k)) && o + k + 2 < sizeof out) {
            if (o) out[o++] = ',';
            memcpy(out + o, p, k);
            o += k;
            out[o] = 0;
        }
        if (!e) break;
        p = e + 1;
    }
    if (on) {
        if (o + strlen(id) + 2 >= sizeof out) return false;
        if (o) out[o++] = ',';
        snprintf(out + o, sizeof out - o, "%s", id);
    }
    aos_hal_log("ui", "%s %s the board", id, on ? "now starts with" : "no longer starts with");
    return out[0] ? aos_hal_pref_set_str(BOOT_KEY, out) : (aos_hal_pref_erase(BOOT_KEY), true);
}

bool aos_ui_start_hidden(const char *id)
{
    aos_app_t *app = aos_ui_app_find(id);
    if (!app) {
        aos_hal_log("ui", "to start hidden: no such app: %s", id ? id : "(null)");
        return false;
    }
    if (app->running) return true;
    /* KEEP alone gets no ticks while hidden: one that asked to start with
     * the board has threads or timers of its own (PWM, CAN) */
    if (!(app->desc.flags & (AOS_APP_FLAG_BACKGROUND | AOS_APP_FLAG_KEEP))) {
        aos_hal_log("ui", "%s does not run hidden (no AOS_APP_FLAG_BACKGROUND nor KEEP): not started", id);
        return false;
    }
    /* what it claims and translates while it builds is its own, as in aos_ui_open() */
    aos_hal_app_context_set(app->desc.id);
    aos_i18n_app_load(app->desc.id);
    app->root = lv_obj_create(s_appl);
    lv_obj_remove_style_all(app->root);
    lv_obj_add_flag(app->root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_color(app->root, AOS_C_BG, 0);
    lv_obj_set_style_bg_opa(app->root, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(app->root, AOS_C_TEXT, 0);
    lv_obj_set_style_text_font(app->root, aos_font_body, 0);
    lv_obj_remove_flag(app->root, LV_OBJ_FLAG_SCROLLABLE);
    place_root(app);
    lv_obj_update_layout(app->root);
    trim_for_memory();
    s_psram_at_create_kb[slot_of_app(app)] = psram_free_kb();
    s_creates++;
    app->running = true;
    app->created_rot = aos_hal_display_get_rotation();
    app->last_used_ms = (uint32_t)aos_hal_uptime_ms();
    app->inst = app->create ? app->create(app, app->root) : NULL;
    if (app->hide) app->hide(app, app->inst);
    /* back to whoever is in front */
    aos_hal_app_context_set(s_cur ? s_cur->desc.id : NULL);
    if (s_cur) aos_i18n_app_load(s_cur->desc.id);
    else aos_i18n_app_unload();
    aos_hal_log("ui", "%s started hidden", id);
    return true;
}

void aos_ui_boot_start_run(void)
{
    aos_wall_photo_start();         /* after the scan: aos_wallpaper.c says why */
    if (aos_ui_safe_mode()) return;
    char l[BOOT_MAX];
    aos_ui_boot_start_ids(l, sizeof l);
    for (char *p = l; p && *p; ) {
        char *e = strchr(p, ',');
        if (e) *e = 0;
        if (*p) aos_ui_start_hidden(p);
        p = e ? e + 1 : NULL;
    }
}

/* A game: full screen, the screen kept on, not kept in the background. It
 * gets the wallpaper photos' memory while it runs (aos_wallpaper.c). */
/* the home screen and the icon pack's pictures were let go for the app in
 * front (a game, or an app known to take much): made again when it leaves */
static bool s_home_let_go;

static bool is_game(const aos_app_t *app)
{
    uint32_t f = app->desc.flags;
    return (f & AOS_APP_FLAG_FULLSCREEN) && (f & AOS_APP_FLAG_KEEP_AWAKE) &&
           !(f & (AOS_APP_FLAG_KEEP | AOS_APP_FLAG_BACKGROUND));
}

static void leave_current(bool destroy_now)
{
    aos_app_t *app = s_cur;
    if (!app) return;
    s_cur = NULL;
    if (app->hide && app->running) app->hide(app, app->inst);
    if (app->running) need_learn(app);      /* also when it stays in the background */
    if (destroy_now || !keepable(app) || !keep_on_leaving(app)) destroy_app(app);
    else if (app->root) lv_obj_add_flag(app->root, LV_OBJ_FLAG_HIDDEN);
    if (is_game(app) && !app->running) aos_wall_photo_for_game(false);
    if (s_home_let_go) {
        s_home_let_go = false;
        /* the fonts it opened lie among what it had: closed, they open
         * again where the free memory begins (after Rover the largest block
         * was 8.7 MB of 12.5 free, 12.0 before it; on the board, 2026-12-21) */
        aos_font_z_let_go();
        aos_home_suspend(false);
    }
    aos_hal_app_context_set(NULL);
    aos_hal_audio_foreground(NULL);
    aos_hal_display_refresh_request(0);     /* a rate it asked for was its own */
    aos_i18n_app_unload();
    trim_for_memory();
}

bool aos_ui_open(const char *id)
{
    aos_app_t *app = aos_ui_app_find(id);
    if (!app) {
        aos_hal_log("ui", "no such app: %s", id ? id : "(null)");
        return false;
    }
    aos_panel_close();
    aos_switcher_close();
    aos_search_close();
    if (aos_home_editing()) aos_home_edit(false);
    if (s_cur == app) {
        /* In front already, and now with something to open: a notification of
         * its own touched over it. Its show() is where it takes the argument,
         * and hide() goes first, the pair every app expects. */
        if (app->show && app->running && aos_ui_open_arg_waiting(app->desc.id)) {
            if (app->hide) app->hide(app, app->inst);
            app->show(app, app->inst);
        }
        return true;
    }

    aos_app_t *prev = s_cur;
    if (prev) leave_current(false);

    /* a game: before it turns the screen (which would make the home screen
     * again, in the other orientation, behind it) the home screen and the
     * icon pack's pictures let go of their PSRAM (aos_home_suspend) */
    bool game_starts = is_game(app) && !app->running;
    uint32_t home_kb = psram_free_kb(), fonts_kb = aos_font_z_mem() / 1024;
    /* a big app (it took that much before) with less free than it needs */
    uint32_t need = app->running ? 0 : need_of(app->desc.id);
    if (!game_starts && need && home_kb < need + NEED_SPARE) {
        aos_hal_log("ui", "%s took up to %u KB before and %u KB are free: the apps waiting in the background go",
                    app->desc.id, (unsigned)need, (unsigned)home_kb);
        trim_for_game(app);
    }
    /* A big app too (one seen taking 3 MB or more, need_learn): the home
     * screen's objects and its HD icons (~2 MB with a pack: measured on the
     * board, 2026-12-08) are no use behind it. Vision's text needs every
     * MB. Going home makes them again (leave_current), as after a game. */
    bool big = !game_starts && (need_of(app->desc.id) >= NEED_MIN_KB || (app->desc.flags & AOS_APP_FLAG_BIG));
    if (game_starts || big) {
        aos_home_suspend(true);
        aos_icon_pack_let_go();
        aos_font_z_let_go();            /* ~1 MB of them; the app opens again those it uses */
        if (game_starts) trim_for_game(app);
        s_home_let_go = true;
        aos_hal_log("ui", "home screen let go for %s: %u KB of PSRAM free (%u before)", app->desc.id,
                    (unsigned)psram_free_kb(), (unsigned)home_kb);
    }

    apply_rotation(app);
    aos_hal_app_context_set(app->desc.id);      /* what it claims now is its (aos_io) */

    /* The app's own catalogue, before create(): that is where it builds its
     * UI and calls _(). In every path -created now or back from the
     * background- because a live app goes on translating from its tick and
     * its show(). Without this only _sistema.lang ever applied, and an app's
     * own strings stayed Spanish whatever the language. */
    aos_i18n_app_load(app->desc.id);

    if (app->running && app->created_rot != aos_hal_display_get_rotation()) {
        /* was alive in the other orientation */
        lv_obj_remove_flag(app->root, LV_OBJ_FLAG_HIDDEN);
        refit_app(app);
    } else if (app->running) {
        lv_obj_remove_flag(app->root, LV_OBJ_FLAG_HIDDEN);
    } else {
        app->root = lv_obj_create(s_appl);
        lv_obj_remove_style_all(app->root);
        lv_obj_set_style_bg_color(app->root, AOS_C_BG, 0);
        lv_obj_set_style_bg_opa(app->root, LV_OPA_COVER, 0);
        lv_obj_set_style_text_color(app->root, AOS_C_TEXT, 0);
        lv_obj_set_style_text_font(app->root, aos_font_body, 0);
        lv_obj_remove_flag(app->root, LV_OBJ_FLAG_SCROLLABLE);
        place_root(app);
        lv_obj_update_layout(app->root);
        /* What the wallpaper's photos lend a full-screen app is not the
         * app's: they are back when it closes. closed_check_tick() takes
         * it off the reading it compares with; without that every game
         * "kept" the 1.9 MB of the photos (Air Hockey, Vuelos and Juegos de
         * mesa on the board, 2026-11-22), and a real leak of that size
         * would have looked the same. */
        /* a big app had the home screen and its HD icons let go too (above):
         * they come back on the way home, and the check counted them as the
         * app's (Vision "kept" 4.8 MB on the board, 2026-12-09) */
        uint32_t before_kb = (game_starts || big) ? home_kb : psram_free_kb();
        if (is_game(app)) aos_wall_photo_for_game(true);
        uint32_t after_kb = psram_free_kb();
        s_fonts_kb[slot_of_app(app)] = (game_starts || big) ? fonts_kb : aos_font_z_mem() / 1024;
        s_lent_kb[slot_of_app(app)] = after_kb > before_kb ? after_kb - before_kb : 0;
        trim_for_memory();
        s_psram_at_create_kb[slot_of_app(app)] = psram_free_kb();
        s_min_free_kb[slot_of_app(app)] = s_psram_at_create_kb[slot_of_app(app)];
        s_creates++;
        app->running = true;
        app->created_rot = aos_hal_display_get_rotation();
        s_creating = app;
        app->inst = app->create ? app->create(app, app->root) : NULL;
        s_creating = NULL;
    }
    s_cur = app;
    app->last_used_ms = (uint32_t)aos_hal_uptime_ms();
    lv_obj_set_style_translate_x(app->root, 0, 0);
    lv_obj_set_style_translate_y(app->root, 0, 0);
    lv_obj_move_foreground(app->root);
    if (app->show) app->show(app, app->inst);
    aos_hal_audio_foreground(app->desc.id);

    bool full = app->desc.flags & AOS_APP_FLAG_FULLSCREEN;
    aos_ui_statusbar_set_visible(!full);
    lv_obj_set_flag(s_indicator, LV_OBJ_FLAG_HIDDEN, full);
    if (app->desc.flags & AOS_APP_FLAG_KEEP_AWAKE) aos_hal_activity();

    enforce_alive_max(app);
    curtain_run(app->desc.color_a ? app->desc.color_a : 0x2C2C2E, true);
    s_launch_rect_valid = false;
    return true;
}

void aos_ui_close(const char *id)
{
    aos_app_t *app = aos_ui_app_find(id);
    if (!app) return;
    if (app == s_cur) {
        leave_current(true);
        aos_ui_home();
    } else {
        destroy_app(app);
    }
}

static bool s_safe_mode;
void aos_ui_set_safe_mode(bool on) { s_safe_mode = on; }
bool aos_ui_safe_mode(void) { return s_safe_mode; }

int aos_ui_make_room(void)
{
    int n = 0;
    /* also when it is still being decoded: that one is dropped as it comes */
    if (!aos_lock_is_locked() && aos_wall_photo_release(AOS_WALL_LOCK)) n++;
    if (aos_wall_photo_release(AOS_WALL_HOME)) n++;
    if (n) aos_hal_log("ui", "the wallpaper photos let go: another app needs their memory");
    for (int i = 0; i < AOS_MAX_APPS; i++) {
        aos_app_t *a = &s_apps[i];
        if (!s_used[i] || !a->running || a == s_cur) continue;
        /* a root on the screen: the app being created right now */
        if (a->root && !lv_obj_has_flag(a->root, LV_OBJ_FLAG_HIDDEN)) continue;
        const char *why = busy_why(a, false);
        if (why) continue;
        aos_hal_log("ui", "closing %s: another app needs its memory", a->desc.id);
        destroy_app(a);
        n++;
    }
    return n;
}

void aos_ui_room_back(void)
{
    if (!s_cur) aos_wall_photo_want(AOS_WALL_HOME, true);
}

void aos_ui_close_others(void)
{
    for (int i = 0; i < AOS_MAX_APPS; i++)
        if (s_used[i] && &s_apps[i] != s_cur) destroy_app(&s_apps[i]);
}

void aos_ui_home(void)
{
    aos_search_close();
    aos_panel_close();
    aos_switcher_close();
    aos_app_t *app = s_cur;
    lv_obj_remove_flag(s_home, LV_OBJ_FLAG_HIDDEN);
    aos_wall_photo_want(AOS_WALL_HOME, true);
    lv_obj_set_style_bg_opa(s_appl, LV_OPA_TRANSP, 0);
    if (app) {
        uint32_t color = app->desc.color_a ? app->desc.color_a : 0x2C2C2E;
        lv_area_t r;
        s_launch_rect_valid = aos_home_icon_rect(app->desc.id, &r);
        if (s_launch_rect_valid) s_launch_rect = r;
        leave_current(false);
        if (s_forced_rot >= 0) { s_forced_rot = -1; apply_rotation(NULL); }
        curtain_run(color, false);
    } else {
        aos_home_back();
    }
    aos_ui_statusbar_set_visible(true);
    aos_ui_statusbar_style(AOS_BAR_LIGHT);
    lv_obj_add_flag(s_indicator, LV_OBJ_FLAG_HIDDEN);
}

void aos_ui_back(void)
{
    if (aos_pair_ui_visible()) { aos_pair_ui_cancel(); return; }     /* a Bluetooth code waiting: Back is a no */
    if (aos_sshkey_ui_visible()) { aos_sshkey_ui_cancel(); return; } /* an SSH key asking: the same */
    if (aos_panel_close() || aos_switcher_close()) return;
    if (s_cur) {
        if (s_cur->back && s_cur->back(s_cur, s_cur->inst)) return;
        aos_ui_home();
        return;
    }
    aos_home_back();
}

bool aos_ui_button(int action)
{
    if (s_cur && s_cur->button) return s_cur->button(s_cur, s_cur->inst, action);
    return false;
}

void aos_ui_edit_home(void)
{
    aos_ui_home();
    aos_home_edit(true);
}

/* -------------------------------------------------------------------------- */
/* Status bar and indicator                                                    */
/* -------------------------------------------------------------------------- */

static aos_bar_style_t s_bar_style;

void aos_ui_statusbar_set_visible(bool visible)
{
    lv_obj_t *bar = aos_statusbar_obj();
    if (bar) lv_obj_set_flag(bar, LV_OBJ_FLAG_HIDDEN, !visible);
}

void aos_ui_statusbar_style(aos_bar_style_t style)
{
    s_bar_style = style;
    lv_obj_t *bar = aos_statusbar_obj();
    if (bar) lv_obj_set_style_text_color(bar, style == AOS_BAR_DARK ? lv_color_black() : lv_color_white(), 0);
    if (s_indicator) lv_obj_set_style_bg_color(s_indicator, style == AOS_BAR_DARK ? lv_color_black() : lv_color_white(), 0);
}

void aos_ui_statusbar_refresh(void) { aos_statusbar_tick(); }

void aos_ui_toast(const char *text, uint32_t ms) { aos_toast_show(text, ms); }

/* -------------------------------------------------------------------------- */
/* System gestures                                                             */
/* -------------------------------------------------------------------------- */

typedef enum { G_NONE = 0, G_HOME, G_BACK, G_NOTIF, G_CONTROL, G_SEARCH, G_DEAD } gkind_t;

static struct {
    bool     down;
    gkind_t  kind;
    bool     captured;
    int32_t  x0, y0, x, y;
    int32_t  px, py;            /* previous sample, for the speed */
    int32_t  vx, vy;            /* px per sample, smoothed */
    uint32_t t0, still_since;
} g;

static lv_indev_t *s_indev;
static lv_indev_read_cb_t s_orig_read;
static uint32_t s_reads, s_presses;

/* injected input (tests, the portal) */
static struct {
    bool active;
    int32_t x, y, x2, y2;
    uint32_t start, hold, rest;     /* rest: still pressed at the end, ms */
    bool drag;
    bool started;       /* the first read reports the start point exactly */
} s_inj;

#define EDGE_BOTTOM 36
#define EDGE_LEFT   28
#define CAPTURE_PX  18

static void gesture_begin(int32_t x, int32_t y)
{
    memset(&g, 0, sizeof g);
    g.down = true;
    g.x0 = g.x = g.px = x;
    g.y0 = g.y = g.py = y;
    g.t0 = g.still_since = lv_tick_get();
    if (s_block_gestures && s_cur) { g.kind = G_DEAD; return; }
    if (aos_lock_is_locked()) { g.kind = G_DEAD; return; }     /* the lock screen's own swipe, nothing under it */
    if (aos_switcher_is_open()) { g.kind = G_DEAD; return; }
    if (aos_panel_current() != AOS_PANEL_NONE) { g.kind = G_DEAD; return; }
    if (y >= s_geo.h - EDGE_BOTTOM) g.kind = G_HOME;
    else if (y <= s_geo.bar_h) g.kind = x < s_geo.w / 2 ? G_NOTIF : G_CONTROL;
    else if (x <= EDGE_LEFT && s_cur && !(s_cur->desc.flags & AOS_APP_FLAG_NO_SWIPE)) g.kind = G_BACK;
    else if (!s_cur && !aos_search_is_open() && aos_home_idle()) g.kind = G_SEARCH;
    else g.kind = G_DEAD;
}

static void root_follow(void)
{
    if (!s_cur || !s_cur->root) return;
    if (g.kind == G_HOME) {
        int32_t up = g.y0 - g.y;
        if (up < 0) up = 0;
        lv_obj_set_style_translate_y(s_cur->root, -up / 2, 0);
        lv_obj_set_style_opa(s_cur->root, (lv_opa_t)LV_CLAMP(90, 255 - up / 3, 255), 0);
    } else if (g.kind == G_BACK) {
        int32_t dx = g.x - g.x0;
        lv_obj_set_style_translate_x(s_cur->root, dx > 0 ? dx : 0, 0);
    }
}

static void root_anim_x(void *var, int32_t v) { lv_obj_set_style_translate_x(var, v, 0); }
static void root_anim_y(void *var, int32_t v) { lv_obj_set_style_translate_y(var, v, 0); }

static void root_snap_back(void)
{
    if (!s_cur || !s_cur->root) return;
    lv_obj_set_style_opa(s_cur->root, LV_OPA_COVER, 0);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_cur->root);
    lv_anim_set_duration(&a, 160);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    if (g.kind == G_BACK) {
        lv_anim_set_exec_cb(&a, root_anim_x);
        lv_anim_set_values(&a, lv_obj_get_style_translate_x(s_cur->root, 0), 0);
    } else {
        lv_anim_set_exec_cb(&a, root_anim_y);
        lv_anim_set_values(&a, lv_obj_get_style_translate_y(s_cur->root, 0), 0);
    }
    lv_anim_start(&a);
}

static void gesture_move(int32_t x, int32_t y)
{
    g.vx = (g.vx + (x - g.px) * 2) / 3;
    g.vy = (g.vy + (y - g.py) * 2) / 3;
    if (LV_ABS(x - g.px) > 3 || LV_ABS(y - g.py) > 3) g.still_since = lv_tick_get();
    g.px = x; g.py = y;
    g.x = x; g.y = y;

    if (!g.captured && g.kind != G_DEAD) {
        int32_t dx = x - g.x0, dy = y - g.y0;
        bool go = false;
        switch (g.kind) {
        case G_HOME:    go = -dy > CAPTURE_PX && -dy > LV_ABS(dx); break;
        case G_BACK:    go = dx > CAPTURE_PX && dx > LV_ABS(dy); break;
        case G_NOTIF:
        case G_CONTROL: go = dy > CAPTURE_PX && dy > LV_ABS(dx); break;
        /* steeper than the others: a sideways page turn must stay the home's */
        case G_SEARCH:  go = dy > CAPTURE_PX * 2 && dy > 2 * LV_ABS(dx); break;
        default: break;
        }
        if (go) {
            g.captured = true;
            /* nothing under the finger clicks or keeps scrolling */
            if (s_indev) lv_indev_wait_release(s_indev);
        } else if (LV_ABS(dx) > 40 || LV_ABS(dy) > 40) {
            g.kind = G_DEAD;    /* went the wrong way: it is the app's */
        }
    }
    if (!g.captured) return;

    switch (g.kind) {
    case G_HOME:
    case G_BACK:
        root_follow();
        if (g.kind == G_HOME && g.y0 - g.y > 90 && lv_tick_elaps(g.still_since) > 320 && !aos_switcher_is_open()) {
            /* the finger rests halfway up: the switcher */
            root_snap_back();
            aos_switcher_open();
            g.kind = G_DEAD;
        }
        break;
    case G_NOTIF:   aos_panel_drag(AOS_PANEL_NOTIF, y - g.y0); break;
    case G_CONTROL: aos_panel_drag(AOS_PANEL_CONTROL, y - g.y0); break;
    case G_SEARCH:
        aos_search_open();
        g.kind = G_DEAD;                /* the rest of this drag is nobody's */
        break;
    default: break;
    }
}

static void gesture_end(void)
{
    g.down = false;
    if (!g.captured) {
        /* an ordinary swipe over an app, for aos_ui_take_gesture() */
        int32_t dx = g.x - g.x0, dy = g.y - g.y0;
        if (LV_ABS(dx) > 60 || LV_ABS(dy) > 60) {
            s_last_swipe = LV_ABS(dx) > LV_ABS(dy) ? (dx > 0 ? LV_DIR_RIGHT : LV_DIR_LEFT)
                                                   : (dy > 0 ? LV_DIR_BOTTOM : LV_DIR_TOP);
        }
        return;
    }
    switch (g.kind) {
    case G_HOME: {
        int32_t up = g.y0 - g.y;
        if (!s_cur) {
            /* on the home screen the bottom edge closes the search, a folder
             * or the edit mode, or goes back to the first page */
            if (aos_search_is_open()) aos_search_close();
            else aos_home_back();
        } else if (up > s_geo.h / 7 || g.vy < -12) {
            if (s_cur && s_cur->root) {
                lv_obj_set_style_opa(s_cur->root, LV_OPA_COVER, 0);
                lv_obj_set_style_translate_y(s_cur->root, 0, 0);
            }
            aos_ui_home();
        } else {
            root_snap_back();
        }
        break;
    }
    case G_BACK:
        if (g.x - g.x0 > 110 || g.vx > 12) {
            if (s_cur && s_cur->root) lv_obj_set_style_translate_x(s_cur->root, 0, 0);
            aos_app_t *before = s_cur;
            if (before && before->back && before->back(before, before->inst)) {
                /* consumed: internal navigation */
            } else {
                aos_ui_home();
            }
        } else {
            root_snap_back();
        }
        break;
    case G_NOTIF:   aos_panel_release(AOS_PANEL_NOTIF, g.y - g.y0, g.vy); break;
    case G_CONTROL: aos_panel_release(AOS_PANEL_CONTROL, g.y - g.y0, g.vy); break;
    default: break;
    }
}

/* The injected finger as it is right now, for the apps that read the
 * panel's fingers themselves (aos_touch_points): see aos_ui_injected_point. */
static volatile bool s_inj_down;
static volatile int  s_inj_px, s_inj_py;

bool aos_ui_injected_point(int *x, int *y)
{
    if (!s_inj_down) return false;
    if (x) *x = s_inj_px;
    if (y) *y = s_inj_py;
    return true;
}

static void read_wrap(lv_indev_t *indev, lv_indev_data_t *d)
{
    s_orig_read(indev, d);

    bool inj = s_inj.active;
    if (s_inj.active) {
        if (!s_inj.started) { s_inj.started = true; s_inj.start = lv_tick_get(); }
        uint32_t el = lv_tick_elaps(s_inj.start);
        if (el > s_inj.hold && el <= s_inj.hold + s_inj.rest) el = s_inj.hold;
        if (el <= s_inj.hold && lv_tick_elaps(s_inj.start) <= s_inj.hold + s_inj.rest) {
            d->state = LV_INDEV_STATE_PRESSED;
            if (s_inj.drag) {
                d->point.x = s_inj.x + (s_inj.x2 - s_inj.x) * (int32_t)el / (int32_t)LV_MAX(s_inj.hold, 1);
                d->point.y = s_inj.y + (s_inj.y2 - s_inj.y) * (int32_t)el / (int32_t)LV_MAX(s_inj.hold, 1);
            } else {
                d->point.x = s_inj.x;
                d->point.y = s_inj.y;
            }
        } else {
            d->state = LV_INDEV_STATE_RELEASED;
            d->point.x = s_inj.drag ? s_inj.x2 : s_inj.x;
            d->point.y = s_inj.drag ? s_inj.y2 : s_inj.y;
            s_inj.active = false;
        }
        s_inj_px = d->point.x;
        s_inj_py = d->point.y;
    }
    s_inj_down = inj && d->state == LV_INDEV_STATE_PRESSED;

    s_reads++;
    bool pressed = d->state == LV_INDEV_STATE_PRESSED;
    /* A touch on a dark screen only wakes it: that finger does
     * not reach anything under it until it lifts. */
    static bool s_wake_touch;
    if (pressed && !g.down && !s_wake_touch && !aos_hal_display_is_on()) {
        s_wake_touch = true;
        aos_hal_activity();
    }
    if (s_wake_touch) {
        if (!pressed) s_wake_touch = false;
        d->state = LV_INDEV_STATE_RELEASED;
        return;
    }
    if (pressed && !g.down) {
        s_presses++;
        aos_hal_activity();
        gesture_begin(d->point.x, d->point.y);
    } else if (pressed) {
        gesture_move(d->point.x, d->point.y);
    } else if (g.down) {
        gesture_end();
    }
}

void aos_ui_block_gestures(bool block) { s_block_gestures = block; }

uint32_t aos_ui_overlay(void)
{
    uint32_t o = 0;
    if (!s_cur || !s_cur->running || !s_cur->root) return AOS_UI_OVER_NOT_FRONT;
    /* g.captured lasts until the next touch begins: only while the finger
     * is down does it mean a gesture in progress */
    bool held = g.down && g.captured;
    if (aos_panel_current() != AOS_PANEL_NONE || (held && (g.kind == G_NOTIF || g.kind == G_CONTROL)))
        o |= AOS_UI_OVER_PANEL;
    if (aos_switcher_is_open()) o |= AOS_UI_OVER_SWITCHER;
    if ((held && (g.kind == G_HOME || g.kind == G_BACK)) ||
        lv_obj_get_style_translate_x(s_cur->root, 0) != 0 || lv_obj_get_style_translate_y(s_cur->root, 0) != 0 ||
        lv_obj_get_style_opa(s_cur->root, 0) != LV_OPA_COVER)
        o |= AOS_UI_OVER_GESTURE;
    if (s_curtain && !lv_obj_has_flag(s_curtain, LV_OBJ_FLAG_HIDDEN)) o |= AOS_UI_OVER_CURTAIN;
    if (aos_banner_up()) o |= AOS_UI_OVER_BANNER;
    if (aos_toast_up()) o |= AOS_UI_OVER_TOAST;
    if (aos_lock_covers()) o |= AOS_UI_OVER_LOCK;
    return o;
}

int aos_ui_take_gesture(void)
{
    int d = s_last_swipe;
    s_last_swipe = LV_DIR_NONE;
    return d;
}

void aos_ui_inject_tap(int x, int y, int hold_ms)
{
    s_inj = (typeof(s_inj)){ .active = true, .x = x, .y = y, .start = lv_tick_get(), .hold = hold_ms > 0 ? hold_ms : 80 };
}

void aos_ui_inject_drag(int x, int y, int x2, int y2, int hold_ms)
{
    s_inj = (typeof(s_inj)){ .active = true, .x = x, .y = y, .x2 = x2, .y2 = y2, .drag = true,
                             .start = lv_tick_get(), .hold = hold_ms > 0 ? hold_ms : 300 };
}

void aos_ui_inject_drag_rest(int x, int y, int x2, int y2, int hold_ms, int rest_ms)
{
    aos_ui_inject_drag(x, y, x2, y2, hold_ms);
    s_inj.rest = rest_ms > 0 ? rest_ms : 0;
}

void aos_ui_touch_stats(uint32_t *reads, uint32_t *presses)
{
    if (reads) *reads = s_reads;
    if (presses) *presses = s_presses;
}

/* -------------------------------------------------------------------------- */
/* Screen capture                                                              */
/* -------------------------------------------------------------------------- */

typedef enum { SNAP_IDLE = 0, SNAP_WANTED, SNAP_READY, SNAP_FAILED, SNAP_RELEASING } snap_slot_t;
static volatile snap_slot_t s_snap_state;
static lv_draw_buf_t *s_snap_buf;

bool aos_ui_request_snapshot(bool wake)
{
    if (s_snap_state != SNAP_IDLE) return false;
    if (wake) aos_hal_activity();
    s_snap_state = SNAP_WANTED;
    return true;
}

aos_snapshot_state_t aos_ui_snapshot_peek(aos_ui_snapshot_t *out)
{
    if (s_snap_state == SNAP_FAILED) return AOS_SNAPSHOT_FAILED;
    if (s_snap_state != SNAP_READY || !s_snap_buf) return AOS_SNAPSHOT_PENDING;
    if (out) {
        out->data = s_snap_buf->data;
        out->stride = s_snap_buf->header.stride;
        out->w = (uint16_t)s_snap_buf->header.w;
        out->h = (uint16_t)s_snap_buf->header.h;
    }
    return AOS_SNAPSHOT_READY;
}

void aos_ui_snapshot_release(void)
{
    if (s_snap_state == SNAP_IDLE || s_snap_state == SNAP_WANTED) return;
    s_snap_state = SNAP_RELEASING;
}

/* Composites an ARGB8888 layer onto the RGB565 capture (LVGL's ARGB8888 is
 * B, G, R, A in memory; from AmoledOS, where the order was once wrong). */
static void blend_layer(lv_draw_buf_t *base, const lv_draw_buf_t *top)
{
    int32_t w = LV_MIN(base->header.w, top->header.w);
    int32_t h = LV_MIN(base->header.h, top->header.h);
    for (int32_t y = 0; y < h; y++) {
        uint16_t *d = (uint16_t *)(base->data + (size_t)y * base->header.stride);
        const uint8_t *s = top->data + (size_t)y * top->header.stride;
        for (int32_t x = 0; x < w; x++, s += 4) {
            uint8_t a = s[3];
            if (!a) continue;
            uint8_t sb = s[0], sg = s[1], sr = s[2];
            if (a != 255) {
                uint16_t p = d[x];
                uint8_t r5 = (p >> 11) & 0x1F, g6 = (p >> 5) & 0x3F, b5 = p & 0x1F;
                uint8_t dr = (r5 << 3) | (r5 >> 2), dg = (g6 << 2) | (g6 >> 4), db = (b5 << 3) | (b5 >> 2);
                sr = (sr * a + dr * (255 - a)) / 255;
                sg = (sg * a + dg * (255 - a)) / 255;
                sb = (sb * a + db * (255 - a)) / 255;
            }
            d[x] = ((sr & 0xF8) << 8) | ((sg & 0xFC) << 3) | (sb >> 3);
        }
    }
}

static void snapshot_tick(void)
{
    if (s_snap_state == SNAP_RELEASING) {
        if (s_snap_buf) { lv_draw_buf_destroy(s_snap_buf); s_snap_buf = NULL; }
        s_snap_state = SNAP_IDLE;
        return;
    }
    if (s_snap_state != SNAP_WANTED) return;
    s_snap_buf = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_RGB565);
    if (!s_snap_buf) { s_snap_state = SNAP_FAILED; return; }
    lv_obj_t *layers[] = { lv_layer_top(), lv_layer_sys() };
    for (int i = 0; i < 2; i++) {
        if (!lv_obj_get_child_count(layers[i])) continue;
        lv_draw_buf_t *t = lv_snapshot_take(layers[i], LV_COLOR_FORMAT_ARGB8888);
        if (t) { blend_layer(s_snap_buf, t); lv_draw_buf_destroy(t); }
    }
    s_snap_state = SNAP_READY;
}

/* -------------------------------------------------------------------------- */
/* Requests from other tasks                                                   */
/* -------------------------------------------------------------------------- */

#define CALLS 8
static struct { void (*fn)(void *); void *arg; } s_calls[CALLS];
static int s_calls_n;
static void *s_calls_mx;

bool aos_ui_request_call(void (*fn)(void *arg), void *arg)
{
    if (!s_calls_mx) return false;
    aos_hal_mutex_lock(s_calls_mx);
    bool ok = s_calls_n < CALLS;
    if (ok) { s_calls[s_calls_n].fn = fn; s_calls[s_calls_n].arg = arg; s_calls_n++; }
    aos_hal_mutex_unlock(s_calls_mx);
    return ok;
}

static void calls_tick(void)
{
    if (!s_calls_mx) { s_calls_mx = aos_hal_mutex_create(); return; }
    aos_hal_mutex_lock(s_calls_mx);
    int n = s_calls_n;
    typeof(s_calls) c;
    memcpy(c, s_calls, sizeof c);
    s_calls_n = 0;
    aos_hal_mutex_unlock(s_calls_mx);
    for (int i = 0; i < n; i++) c[i].fn(c[i].arg);
}

void aos_ui_request_menu(void) { s_req_menu = true; }
void aos_ui_request_icons(void) { s_req_icons = true; }
void aos_ui_request_nav(aos_ui_nav_t nav) { s_req_nav = nav; s_req_nav_pending = true; }
void aos_ui_request_landscape(int landscape) { s_req_landscape = landscape; }

void aos_ui_request_open(const char *id)
{
    snprintf(s_req_open, sizeof s_req_open, "%s", id ? id : "");
    s_req_open_pending = true;
}

void aos_ui_request_language(const char *code)
{
    snprintf(s_req_lang, sizeof s_req_lang, "%s", code ? code : "");
    s_req_lang_pending = true;
}

void aos_ui_request_toast(const char *text)
{
    snprintf(s_req_toast, sizeof s_req_toast, "%s", text ? text : "");
    s_req_toast_pending = true;
}

static void apply_language(const char *code)
{
    /* text is copied into the objects, and apps may keep pointers into the
     * catalogue about to be freed: every app is closed (as on the watch).
     * One working in the background (Datalog logging) starts again hidden in
     * the new language: closing it for good stopped a log after every
     * change of language (2026-10-19). */
    char again[AOS_MAX_APPS][48];
    int na = 0;
    aos_ui_home();
    for (int i = 0; i < AOS_MAX_APPS; i++) {
        if (!s_used[i]) continue;
        if (s_apps[i].running && (s_apps[i].desc.flags & AOS_APP_FLAG_BACKGROUND) && s_apps[i].desc.id)
            snprintf(again[na++], sizeof again[0], "%s", s_apps[i].desc.id);
        destroy_app(&s_apps[i]);
    }
    aos_i18n_set(code);
    for (int i = 0; i < na; i++) aos_ui_start_hidden(again[i]);
    aos_home_rebuild();
    aos_statusbar_layout();
    aos_panels_layout();
}

/* The accent changed: the shell's own screens are built again with it
 * (home, status bar, control centre, the lock screen if it is up). Apps
 * take it the next time they build. */
void aos_ui_restyle(void)
{
    aos_home_rebuild();
    aos_statusbar_layout();
    aos_panels_layout();
    aos_lock_layout();
    aos_standby_layout();
}

static void requests_tick(void)
{
    if (s_req_menu) { s_req_menu = false; aos_menu_load(); aos_home_rebuild(); }
    if (s_req_icons) { s_req_icons = false; aos_icon_scan_files(); aos_icon_pack_reload(); aos_home_rebuild(); }
    if (s_req_open_pending) { s_req_open_pending = false; aos_ui_open(s_req_open); }
    if (s_req_nav_pending) {
        s_req_nav_pending = false;
        if (s_req_nav == AOS_UI_NAV_BACK) aos_ui_back();
        else if (s_req_nav != AOS_UI_NAV_NONE) aos_ui_home();
    }
    if (s_req_lang_pending) { s_req_lang_pending = false; apply_language(s_req_lang); }
    if (s_req_toast_pending) { s_req_toast_pending = false; aos_ui_toast(s_req_toast, 2000); }
    if (s_req_landscape != -2) {
        int l = s_req_landscape;
        s_req_landscape = -2;
        aos_ui_set_landscape(l < 0 ? !s_landscape : l != 0);
    }
}

/* -------------------------------------------------------------------------- */
/* Tick                                                                        */
/* -------------------------------------------------------------------------- */

void aos_ui_tick(void)
{
    wall_dyn_tick();
    static uint32_t n;
    n++;
    requests_tick();
    calls_tick();
    snapshot_tick();
    closed_check_tick();
    need_tick();
    for (int i = 0; i < AOS_MAX_APPS; i++) {
        aos_app_t *a = &s_apps[i];
        if (!s_used[i] || !a->running || !a->tick) continue;
        if (a == s_cur || (a->desc.flags & AOS_APP_FLAG_BACKGROUND)) a->tick(a, a->inst);
    }
    aos_statusbar_apps_tick();          /* an app's glyph in the bar, set from any thread */
    aos_banner_tick();
    aos_lock_tick();
    aos_pair_ui_tick();
    aos_sshkey_ui_tick();
    aos_backup_ui_tick();           /* a new board with a backup on its card: asked once */
    aos_access_tick();              /* mDNS by the portal's rules; once a second inside */
    aos_hwkbd_tick();               /* a USB keyboard on the host types into the open keyboard */
    aos_hwmouse_tick();             /* and a USB mouse points */
    /* the screen's auto-off; an app in front with KEEP_AWAKE holds it on
     * for as long as it is in front (the flag used to count only when the
     * app opened) */
    bool awake = s_cur && s_cur->running && (s_cur->desc.flags & AOS_APP_FLAG_KEEP_AWAKE);
    aos_standby_tick(awake);        /* standby, instead of the screen going off */
    aos_hal_screen_idle_tick(awake);
    if (n % 5 == 0) {
        aos_statusbar_tick();
        aos_home_tick();
        aos_panels_tick();
    }
}

/* -------------------------------------------------------------------------- */
/* Start                                                                       */
/* -------------------------------------------------------------------------- */

static const uint32_t WALL[AOS_UI_WALLPAPERS][2] = {
    { 0x1B2A4A, 0x3A1C4A },     /* night: the default */
    { 0x0F3D3E, 0x0B1F2A },     /* lagoon */
    { 0x4A1C1C, 0x1C0F2A },     /* ember */
    { 0x1E3A1E, 0x0E1A14 },     /* moss */
    { 0x2B2B30, 0x0A0A0C },     /* graphite */
    { 0x5B3A8C, 0x1A2E5C },     /* dusk */
    { 0x7A4A12, 0x2A1A0A },     /* amber: the bench at night */
    { 0x000000, 0x000000 },     /* black */
};

/* The time of day's gradient: key moments, and a straight line in RGB
 * between one and the next, by the minute. Dark enough everywhere for the
 * white names (2026-10-22). */
static const struct { int min; uint32_t top, bottom; } DYN[] = {
    { 0,       0x0B1026, 0x1B1035 },    /* midnight */
    { 5 * 60,  0x1B2A4A, 0x3A1C4A },    /* before dawn */
    { 7 * 60,  0x3B2A5C, 0x8A4A48 },    /* dawn */
    { 10 * 60, 0x1E4A7A, 0x2E6E96 },    /* morning */
    { 15 * 60, 0x24548A, 0x3C6A98 },    /* afternoon */
    { 19 * 60, 0x4A2A5A, 0x9A5036 },    /* dusk */
    { 21 * 60, 0x1B2A4A, 0x3A1C4A },    /* evening */
    { 24 * 60, 0x0B1026, 0x1B1035 },    /* midnight again */
};

static uint32_t mix(uint32_t a, uint32_t b, int num, int den)
{
    uint32_t out = 0;
    for (int sh = 0; sh <= 16; sh += 8) {
        int ca = (int)(a >> sh & 0xFF), cb = (int)(b >> sh & 0xFF);
        out |= (uint32_t)(ca + (cb - ca) * num / den) << sh;
    }
    return out;
}

static void dyn_colors(uint32_t *top, uint32_t *bottom)
{
    struct tm t;
    aos_hal_time_now(&t);
    int m = aos_hal_time_is_valid() ? t.tm_hour * 60 + t.tm_min : 22 * 60;
    int k = 0;
    while (k + 2 < (int)(sizeof DYN / sizeof DYN[0]) && m >= DYN[k + 1].min) k++;
    int span = DYN[k + 1].min - DYN[k].min, at = m - DYN[k].min;
    *top = mix(DYN[k].top, DYN[k + 1].top, at, span);
    *bottom = mix(DYN[k].bottom, DYN[k + 1].bottom, at, span);
}

void aos_ui_wallpaper_colors(int index, uint32_t *top, uint32_t *bottom)
{
    if (index < 0 || index >= AOS_UI_WALLPAPERS) index = 0;
    uint32_t a = WALL[index][0], b = WALL[index][1];
    if (index == AOS_UI_WALL_DYNAMIC) dyn_colors(&a, &b);
    if (top) *top = a;
    if (bottom) *bottom = b;
}

static int s_wallpaper;

void aos_ui_set_wallpaper(int index)
{
    if (index < 0 || index >= AOS_UI_WALLPAPERS) index = 0;
    s_wallpaper = index;
    aos_hal_pref_set_i32("wall", index);
    if (!s_wall) return;
    uint32_t a, b;
    aos_ui_wallpaper_colors(index, &a, &b);
    lv_obj_set_style_bg_color(s_wall, lv_color_hex(a), 0);
    lv_obj_set_style_bg_grad_color(s_wall, lv_color_hex(b), 0);
}

/* The time of day's wallpaper, once a minute: the home screen's gradient
 * and the lock screen's when it changed */
static void wall_dyn_tick(void)
{
    static uint64_t next;
    static uint32_t last_a, last_b;
    uint64_t now = aos_hal_uptime_ms();
    if (s_wallpaper != AOS_UI_WALL_DYNAMIC || now < next || !s_wall) return;
    next = now + 30000;
    uint32_t a, b;
    aos_ui_wallpaper_colors(AOS_UI_WALL_DYNAMIC, &a, &b);
    if (a == last_a && b == last_b) return;
    last_a = a;
    last_b = b;
    lv_obj_set_style_bg_color(s_wall, lv_color_hex(a), 0);
    lv_obj_set_style_bg_grad_color(s_wall, lv_color_hex(b), 0);
    aos_lock_wall_refresh();
}

int aos_ui_wallpaper(void) { return s_wallpaper; }

static lv_obj_t *plain(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

/* The BOOT button (aos_hal.h). From the HAL's button thread: the press is
 * the app's first (a game may use it), under the LVGL lock; what the app
 * leaves is the system's. A press that wakes the screen does only that. A
 * click goes home; a long press saves what the screen shows to the card
 * (written here, out of the lock: it takes a few hundred ms). */
static bool s_btn_woke;

static void ui_button_cb(aos_button_t button, aos_button_action_t action)
{
    if (button != AOS_BUTTON_BOOT) return;
    if (action == AOS_BUTTON_PRESS) {
        s_btn_woke = !aos_hal_display_is_on();
        if (s_btn_woke) aos_hal_display_on(true);
        aos_hal_activity();
    }
    if (s_btn_woke) {
        if (action != AOS_BUTTON_PRESS) s_btn_woke = false;
        return;
    }
    bool used = false;
    if (action == AOS_BUTTON_CLICK && aos_pair_ui_visible()) {
        if (aos_hal_lock(300)) { aos_pair_ui_cancel(); aos_hal_unlock(); }
        return;
    }
    if (action == AOS_BUTTON_CLICK && aos_sshkey_ui_visible()) {
        if (aos_hal_lock(300)) { aos_sshkey_ui_cancel(); aos_hal_unlock(); }
        return;
    }
    if (action == AOS_BUTTON_CLICK && aos_backup_ui_visible()) {
        if (aos_hal_lock(300)) { aos_backup_ui_cancel(); aos_hal_unlock(); }
        return;
    }
    if (aos_lock_is_locked()) used = action != AOS_BUTTON_LONG;     /* locked: only the screenshot */
    else if (aos_hal_lock(300)) {
        if (s_cur && s_cur->running && s_cur->button) used = s_cur->button(s_cur, s_cur->inst, (int)action);
        if (!used && action == AOS_BUTTON_CLICK) aos_ui_home();
        aos_hal_unlock();
    }
    if (!used && action == AOS_BUTTON_LONG) {
        char path[60], msg[90];             /* a toast holds 96 */
        if (aos_hal_display_save(path, sizeof path)) {
            aos_ui_sound(AOS_SND_SHOT);
            snprintf(msg, sizeof msg, "%s %s", _("Captura guardada en"), path);
        }
        else snprintf(msg, sizeof msg, "%s", _("No se pudo guardar la captura (¿hay tarjeta?)"));
        aos_ui_request_toast(msg);
    }
}

/* A screenshot from the floating button's menu (aos_a11y.c): on a thread
 * of its own, a moment later, with the menu gone, as the BOOT button's */
static void shot_later(void *arg)
{
    (void)arg;
    aos_hal_sleep_ms(400);
    char path[60], msg[90];
    if (aos_hal_display_save(path, sizeof path)) {
        aos_ui_sound(AOS_SND_SHOT);
        snprintf(msg, sizeof msg, "%s %s", _("Captura guardada en"), path);
    } else snprintf(msg, sizeof msg, "%s", _("No se pudo guardar la captura (¿hay tarjeta?)"));
    aos_ui_request_toast(msg);
}

void aos_ui_screenshot_later(void)
{
    aos_hal_thread_start("shot", shot_later, NULL, 4096, 3);
}

/* Ethernet stops while an app has its SPI port and comes back by itself (aos_eth.h): the screen
 * says both, so that a bench tool opening the port is never a network that went away unexplained.
 * It runs in the thread that opened or closed the port, which may or may not be LVGL's. */
static void eth_pause_notice(bool paused, const char *port, const char *by)
{
    char t[96];
    if (paused) snprintf(t, sizeof t, _("Ethernet en pausa: %s lo usa %s"), port, by);
    else snprintf(t, sizeof t, "%s", _("Ethernet volvió"));
    if (aos_hal_lock(200)) {
        aos_toast_show(t, 3500);
        aos_hal_unlock();
    }
}

void aos_ui_init(void)
{
    aos_eth_on_pause(eth_pause_notice);
    aos_wall_photo_reserve();       /* before anything else of the shell's (aos_wallpaper.c) */
    aos_hal_mem_mark("the wallpaper photos' slots");
    aos_hal_set_button_cb(ui_button_cb);
    aos_theme_init();
    aos_hal_mem_mark("the theme (fonts, emoji)");
    aos_i18n_init();
    aos_hal_mem_mark("the language catalogue");
    aos_icon_scan_files();
    aos_hal_mem_mark("the icon packs' index");
    aos_menu_load();
    aos_hal_mem_mark("the menu");

    int32_t land = 0;
    aos_hal_pref_get_i32("landscape", &land);
    s_landscape = land != 0;
    aos_hal_display_set_rotation(s_landscape ? 90 : 0);
    geo_update();

    lv_obj_t *scr = lv_screen_active();
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(scr, AOS_C_BG, 0);

    s_wall = plain(scr);
    s_home = plain(scr);
    s_appl = plain(scr);
    lv_obj_remove_flag(s_appl, LV_OBJ_FLAG_CLICKABLE);
    for (lv_obj_t **o = (lv_obj_t *[]){ s_wall, s_home, s_appl, NULL }; *o; o++)
        lv_obj_set_size(*o, s_geo.w, s_geo.h);

    /* the wallpaper: one of the gradients (a JPEG from the card, later) */
    lv_obj_set_style_bg_opa(s_wall, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_grad_dir(s_wall, LV_GRAD_DIR_VER, 0);
    int32_t wp = 0;
    aos_hal_pref_get_i32("wall", &wp);
    aos_ui_set_wallpaper(wp);
    aos_wall_photo_init();

    s_curtain = plain(lv_layer_top());
    lv_obj_set_style_bg_opa(s_curtain, LV_OPA_COVER, 0);
    lv_obj_add_flag(s_curtain, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_curtain, LV_OBJ_FLAG_CLICKABLE);

    aos_home_create(s_home);
    aos_hal_mem_mark("the home screen");
    need_log();
    aos_statusbar_create(lv_layer_top());

    s_indicator = plain(lv_layer_top());
    lv_obj_set_size(s_indicator, 150, 6);
    lv_obj_set_style_radius(s_indicator, 3, 0);
    lv_obj_set_style_bg_opa(s_indicator, LV_OPA_70, 0);
    lv_obj_set_style_bg_color(s_indicator, lv_color_white(), 0);
    lv_obj_remove_flag(s_indicator, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_indicator, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_pos(s_indicator, (s_geo.w - 150) / 2, s_geo.h - s_geo.bottom_h / 2 - 3);

    aos_panels_create(lv_layer_top());
    aos_banner_create(lv_layer_sys());
    aos_lock_init();                /* over the panels; locked at boot when it is on */
    aos_a11y_start();               /* the floating button, over everything */
    aos_dev_init();                 /* Settings, Developer: touches, fps, the log's level */

    for (lv_indev_t *in = lv_indev_get_next(NULL); in; in = lv_indev_get_next(in)) {
        if (lv_indev_get_type(in) == LV_INDEV_TYPE_POINTER && !s_indev) {
            s_indev = in;
            s_orig_read = lv_indev_get_read_cb(in);
            lv_indev_set_read_cb(in, read_wrap);
            /* Read on every refresh, not only when the driver has an event:
             * the GT911 is polled (its INT may not be wired, HARDWARE.md 7),
             * and injected touches have no event of their own. */
            lv_indev_set_mode(in, LV_INDEV_MODE_TIMER);
        }
    }
    aos_statusbar_tick();
}
