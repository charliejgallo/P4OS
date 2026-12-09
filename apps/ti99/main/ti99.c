/*
 * P4OS - TI-99/4A: the Texas Instruments home computer, from the card.
 *
 * The machine is the app's own (ti_cpu.c, ti_mach.c and their siblings:
 * the TMS9900, the TMS9918A, the TMS9919, the GROMs, the 9901, the 32K
 * expansion and TI's disk controller). The system ROMs are TI's and the
 * user brings them (ti_media.c says which, the list says what is
 * missing). Cartridges and disks come from the card's ti99/ folder
 * (ti_files.c), in a list with the last screen each one showed
 * (ti_lib.c); they play on a screen with the TI's keyboard or a joystick
 * under the picture, gamepads or a real keyboard (ti_game.c), and a menu
 * of palettes and CRT effects, the cartridge and the disks, the
 * expansions and the controls (ti_menu.c).
 *
 * Upright and lying down, both: the screen lays itself out again when the
 * board turns, without stopping the machine.
 */
#include "aos_app.h"
#include "aos_hal.h"
#include "aos_ui.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "lvgl.h"

#include "ti.h"

#include <stdio.h>
#include <stdlib.h>

#define TICK_MS 8

static void tick_cb(lv_timer_t *t)
{
    ti_app_t *a = lv_timer_get_user_data(t);
    if (ti_play_is_open(a)) ti_play_tick(a);
    else ti_lib_tick(a);
}

static void *ti_create(aos_app_t *self, lv_obj_t *root)
{
    ti_app_t *a = lv_malloc_zeroed(sizeof *a);
    if (!a) return NULL;
    a->self = self;
    a->root = root;
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log(TI_TAG, "opening | internal %u B, psram %u B", (unsigned)hi, (unsigned)hp);

    lv_obj_set_style_bg_color(root, lv_color_hex(TI_C_BG), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_update_layout(root);

    ti_folders_make();
    ti_lib_show(a);
    a->timer = lv_timer_create(tick_cb, TICK_MS, a);
    return a;
}

static void ti_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    ti_app_t *a = inst;
    if (!a) return;
    if (a->timer) lv_timer_delete(a->timer);
    a->timer = NULL;
    ti_menu_close(a);
    ti_play_destroy(a);
    if (a->M) lv_free(a->M);
    a->M = NULL;
    ti_lib_destroy(a);
    lv_obj_clean(a->root);
    lv_free(a);
}

static bool ti_back(aos_app_t *self, void *inst)
{
    (void)self;
    ti_app_t *a = inst;
    return a && ti_play_back(a);
}

static bool ti_resize(aos_app_t *self, void *inst, lv_obj_t *root)
{
    (void)self;
    (void)root;
    ti_app_t *a = inst;
    if (!a) return false;
    lv_obj_update_layout(a->root);
    if (ti_play_is_open(a)) ti_play_resize(a);
    else ti_lib_resize(a);
    return true;
}

/* The launcher icon: the 4A's silver plate and black keyboard, and the
 * colour bars of its title screen over the keys. */
static const uint8_t TI_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, 0, 2, 80, 56, 8, AIC_C_LIT(0xD4D4DA), 255),          /* the plate       */
    AIC_GRAD(AIC_C_LIT(0x8E8E96), AIC_GRAD_VER),
    AIC_INTO,
    AIC_RECT(AIC_TOP_LEFT, 6, 5, 26, 5, 2, AIC_C_LIT(0x26262C), 255),         /* the badge       */
    AIC_RECT(AIC_TOP_RIGHT, -6, 5, 30, 5, 2, AIC_C_LIT(0x3A3A42), 255),       /* the slot        */
    AIC_RECT(AIC_BOTTOM_MID, 0, -4, 70, 36, 4, AIC_C_LIT(0x121214), 255),     /* the keyboard    */
    AIC_INTO,
    AIC_RECT(AIC_TOP_LEFT, 5, 5, 60, 6, 2, AIC_C_LIT(0x5A5A62), 255),
    AIC_RECT(AIC_TOP_LEFT, 8, 14, 56, 6, 2, AIC_C_LIT(0x5A5A62), 255),
    AIC_RECT(AIC_TOP_LEFT, 5, 23, 60, 6, 2, AIC_C_LIT(0x5A5A62), 255),
    AIC_OUT,
    AIC_RECT(AIC_TOP_LEFT, 6, 13, 10, 4, 0, AIC_C_LIT(0xD4524D), 255),        /* the colour bars */
    AIC_RECT(AIC_TOP_LEFT, 18, 13, 10, 4, 0, AIC_C_LIT(0x5EDC78), 255),
    AIC_RECT(AIC_TOP_LEFT, 30, 13, 10, 4, 0, AIC_C_LIT(0x5455ED), 255),
    AIC_RECT(AIC_TOP_LEFT, 42, 13, 10, 4, 0, AIC_C_LIT(0xE6CE80), 255),
    AIC_RECT(AIC_TOP_LEFT, 54, 13, 10, 4, 0, AIC_C_LIT(0x42EBF5), 255),
    AIC_RECT(AIC_TOP_LEFT, 66, 13, 8, 4, 0, AIC_C_LIT(0xC95BBA), 255),
    AIC_OUT,
    AIC_END
};

static bool ti_init_app(aos_app_t *app)
{
    app->desc.id       = "demo.ti99";
    app->desc.name     = "TI-99/4A";
    app->desc.icon     = LV_SYMBOL_KEYBOARD;
    app->desc.icon_vec = AOS_ICON_NONE;
    aos_icon_set_ops(app, TI_ICON, sizeof TI_ICON);
    app->desc.color_a  = 0x9A9AA2;
    app->desc.color_b  = 0x2A2A30;
    app->desc.order    = 168;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN |
                         AOS_APP_FLAG_NO_SWIPE | AOS_APP_FLAG_LONG_DRAG;

    app->create  = ti_create;
    app->destroy = ti_destroy;
    app->back    = ti_back;
    app->resize  = ti_resize;
    return true;
}

AOS_APP_ENTRY(ti_init_app);
