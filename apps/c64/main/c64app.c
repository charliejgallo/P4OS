/*
 * P4OS - Commodore 64: the computer of the 80s, its disks, tapes,
 * cartridges and programs from the card.
 *
 * The machine is written for the app (c64_*.c: the 6510, the VIC-II, the
 * two CIAs, the SID, the 1541): fast rather than exact to the cycle, so it
 * runs at full speed on the P4 with its sound. The ROMs are the user's, in
 * the card's c64/bios folder (cx_files.c says which are missing). A list
 * to pick what to run (cx_lib.c); the picture with its palettes and
 * effects (cx_view.c); the C64's keyboard on the screen, or a USB one, and
 * a joystick of fingers or a gamepad (cx_game.c, cx_kbd.c); a menu for
 * the machine, the disks and tapes, the controls and the picture
 * (cx_menu.c).
 *
 * Upright and lying down: the screen lays itself out again when the board
 * turns, without stopping the machine.
 */
#include "aos_app.h"
#include "aos_hal.h"
#include "aos_ui.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "lvgl.h"

#include "cx.h"

#include <stdio.h>
#include <stdlib.h>

#define TICK_MS 8

static void tick_cb(lv_timer_t *t)
{
    cx_app_t *a = lv_timer_get_user_data(t);
    if (cx_play_is_open(a)) cx_play_tick(a);
    else cx_lib_tick(a);
}

static void *cx_create(aos_app_t *self, lv_obj_t *root)
{
    cx_app_t *a = lv_malloc_zeroed(sizeof *a);
    if (!a) return NULL;
    a->self = self;
    a->root = root;
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log(CX_TAG, "opening | internal %u B, psram %u B", (unsigned)hi, (unsigned)hp);

    lv_obj_set_style_bg_color(root, lv_color_hex(CX_C_BG), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_update_layout(root);

    cx_folders_make();
    cx_lib_show(a);
    a->timer = lv_timer_create(tick_cb, TICK_MS, a);
    return a;
}

static void cx_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    cx_app_t *a = inst;
    if (!a) return;
    if (a->timer) lv_timer_delete(a->timer);
    a->timer = NULL;
    cx_menu_close(a);
    cx_play_destroy(a);
    if (a->M) lv_free(a->M);
    a->M = NULL;
    cx_lib_destroy(a);
    lv_obj_clean(a->root);
    lv_free(a);
}

static bool cx_back(aos_app_t *self, void *inst)
{
    (void)self;
    cx_app_t *a = inst;
    return a && cx_play_back(a);
}

static bool cx_resize(aos_app_t *self, void *inst, lv_obj_t *root)
{
    (void)self;
    (void)root;
    cx_app_t *a = inst;
    if (!a) return false;
    lv_obj_update_layout(a->root);
    if (cx_play_is_open(a)) cx_play_resize(a);
    else cx_lib_resize(a);
    return true;
}

/* The launcher icon: the screen as it powers up, light blue around dark
 * blue, two lines of text and the cursor. */
static const uint8_t CX_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, 0, 0, 72, 60, 10, AIC_C_LIT(0x8A7EE6), 255),          /* the border    */
    AIC_INTO,
    AIC_RECT(AIC_CENTER, 0, 0, 56, 44, 4, AIC_C_LIT(0x3E31A2), 255),           /* the screen    */
    AIC_INTO,
    AIC_RECT(AIC_TOP_LEFT, 6, 7, 40, 5, 1, AIC_C_LIT(0x8A7EE6), 255),          /* the lines     */
    AIC_RECT(AIC_TOP_LEFT, 6, 17, 30, 5, 1, AIC_C_LIT(0x8A7EE6), 255),
    AIC_RECT(AIC_TOP_LEFT, 6, 27, 18, 5, 1, AIC_C_LIT(0x8A7EE6), 255),
    AIC_RECT(AIC_TOP_LEFT, 26, 27, 6, 8, 0, AIC_C_LIT(0xE8E4FF), 255),         /* the cursor    */
    AIC_OUT,
    AIC_OUT,
    AIC_END
};

static bool cx_init_app(aos_app_t *app)
{
    app->desc.id       = "demo.c64";
    app->desc.name     = "Commodore 64";
    app->desc.icon     = LV_SYMBOL_KEYBOARD;
    app->desc.icon_vec = AOS_ICON_NONE;
    aos_icon_set_ops(app, CX_ICON, sizeof CX_ICON);
    app->desc.color_a  = 0x7C70DA;
    app->desc.color_b  = 0x352879;
    app->desc.order    = 166;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN |
                         AOS_APP_FLAG_NO_SWIPE | AOS_APP_FLAG_LONG_DRAG;

    app->create  = cx_create;
    app->destroy = cx_destroy;
    app->back    = cx_back;
    app->resize  = cx_resize;
    return true;
}

AOS_APP_ENTRY(cx_init_app);
