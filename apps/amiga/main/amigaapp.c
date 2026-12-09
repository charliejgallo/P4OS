/*
 * P4OS - Amiga: an Amiga 500 (a 68000 at 7.09 MHz, the OCS or ECS chips,
 * 512 KB of chip RAM and 512 KB of slow RAM) and its floppies from the card.
 *
 * The machine is esp32ami's (Robert Lucencic, MIT) with Musashi's 68000
 * (Karl Stenerud, MIT), carried in core/ with the changes core/README.md
 * lists; the 68000 runs on one of the P4's cores and the picture is drawn
 * on the other. The Kickstart is the user's, in the card's amiga/bios
 * folder, or AROS's free one (am_files.c says what is missing). A list to
 * pick the disk (am_lib.c); the picture with its overscan and effects
 * (am_view.c); the Amiga's keyboard on the screen or a USB one, the mouse
 * by a finger or a real one, a joystick of fingers or a gamepad
 * (am_game.c, am_kbd.c); a menu for the machine, the disks, the controls
 * and the picture (am_menu.c).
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

#include "am.h"

#include <stdio.h>
#include <stdlib.h>

#define TICK_MS 8

static void tick_cb(lv_timer_t *t)
{
    am_app_t *a = lv_timer_get_user_data(t);
    if (am_play_is_open(a)) am_play_tick(a);
    else am_lib_tick(a);
}

static void *am_create(aos_app_t *self, lv_obj_t *root)
{
    am_app_t *a = lv_malloc_zeroed(sizeof *a);
    if (!a) return NULL;
    a->self = self;
    a->root = root;
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log(AM_TAG, "opening | internal %u B, psram %u B", (unsigned)hi, (unsigned)hp);

    lv_obj_set_style_bg_color(root, lv_color_hex(AM_C_BG), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_update_layout(root);

    am_folders_make();
    am_lib_show(a);
    a->timer = lv_timer_create(tick_cb, TICK_MS, a);
    return a;
}

static void am_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    am_app_t *a = inst;
    if (!a) return;
    if (a->timer) lv_timer_delete(a->timer);
    a->timer = NULL;
    am_menu_close(a);
    am_play_destroy(a);
    if (a->M) lv_free(a->M);
    a->M = NULL;
    am_lib_destroy(a);
    lv_obj_clean(a->root);
    lv_free(a);
}

static bool am_back(aos_app_t *self, void *inst)
{
    (void)self;
    am_app_t *a = inst;
    return a && am_play_back(a);
}

static bool am_resize(aos_app_t *self, void *inst, lv_obj_t *root)
{
    (void)self;
    (void)root;
    am_app_t *a = inst;
    if (!a) return false;
    lv_obj_update_layout(a->root);
    if (am_play_is_open(a)) am_play_resize(a);
    else am_lib_resize(a);
    return true;
}

/* The launcher icon: a floppy in Workbench 1.3's blue, its metal shutter
 * and a white label with an orange stripe. */
static const uint8_t AM_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, 0, 0, 60, 64, 6, AIC_C_LIT(0x0055AA), 255),          /* the disk      */
    AIC_INTO,
    AIC_RECT(AIC_TOP_MID, 4, 0, 30, 22, 2, AIC_C_LIT(0xC8CCD4), 255),          /* the shutter   */
    AIC_INTO,
    AIC_RECT(AIC_LEFT_MID, 18, 0, 6, 14, 1, AIC_C_LIT(0x0055AA), 255),         /* its window    */
    AIC_OUT,
    AIC_RECT(AIC_BOTTOM_MID, 0, -4, 48, 30, 3, AIC_C_LIT(0xFFFFFF), 255),      /* the label     */
    AIC_INTO,
    AIC_RECT(AIC_TOP_MID, 0, 5, 40, 5, 1, AIC_C_LIT(0xFF8A00), 255),           /* its stripe    */
    AIC_RECT(AIC_TOP_LEFT, 4, 15, 26, 3, 1, AIC_C_LIT(0x7A869A), 255),         /* its writing   */
    AIC_RECT(AIC_TOP_LEFT, 4, 21, 18, 3, 1, AIC_C_LIT(0x7A869A), 255),
    AIC_OUT,
    AIC_OUT,
    AIC_END
};

static bool am_init_app(aos_app_t *app)
{
    app->desc.id       = "demo.amiga";
    app->desc.name     = "Amiga";
    app->desc.icon     = LV_SYMBOL_SAVE;
    app->desc.icon_vec = AOS_ICON_NONE;
    aos_icon_set_ops(app, AM_ICON, sizeof AM_ICON);
    app->desc.color_a  = 0xFF8A00;
    app->desc.color_b  = 0x0055AA;
    app->desc.order    = 167;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN |
                         AOS_APP_FLAG_NO_SWIPE | AOS_APP_FLAG_LONG_DRAG;

    app->create  = am_create;
    app->destroy = am_destroy;
    app->back    = am_back;
    app->resize  = am_resize;
    return true;
}

AOS_APP_ENTRY(am_init_app);
