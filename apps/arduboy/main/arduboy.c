/*
 * P4OS - Arduboy: the little 8-bit console's games, from the card.
 *
 * The Arduboy is an ATmega32U4 with a 128x64 monochrome OLED, six buttons
 * and a piezo. This app is that machine (ab_avr.c, written for it), its
 * games as .hex files or .arduboy packages in the card's arduboy/ folder
 * (ab_files.c), a list to pick them (ab_lib.c), and the console drawn on
 * the screen in the user's colours, played with the fingers, a USB gamepad
 * or a keyboard (ab_game.c), with a menu of palettes and effects for the
 * picture and of colours, sizes and places for the console (ab_menu.c).
 *
 * Upright and lying down, both: the screen lays itself out again when the
 * board turns, without stopping the game.
 */
#include "aos_app.h"
#include "aos_hal.h"
#include "aos_ui.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "lvgl.h"

#include "ab.h"

#include <stdio.h>
#include <stdlib.h>

#define TICK_MS 8

static void tick_cb(lv_timer_t *t)
{
    ab_app_t *a = lv_timer_get_user_data(t);
    if (ab_play_is_open(a)) ab_play_tick(a);
    else ab_lib_tick(a);
}

static void *ab_create(aos_app_t *self, lv_obj_t *root)
{
    ab_app_t *a = lv_malloc_zeroed(sizeof *a);
    if (!a) return NULL;
    a->self = self;
    a->root = root;
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log(AB_TAG, "opening | internal %u B, psram %u B", (unsigned)hi, (unsigned)hp);

    lv_obj_set_style_bg_color(root, lv_color_hex(AB_C_BG), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_update_layout(root);

    ab_folders_make();
    ab_lib_show(a);
    a->timer = lv_timer_create(tick_cb, TICK_MS, a);
    return a;
}

static void ab_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    ab_app_t *a = inst;
    if (!a) return;
    if (a->timer) lv_timer_delete(a->timer);
    a->timer = NULL;
    ab_menu_close(a);
    ab_play_destroy(a);
    if (a->M) lv_free(a->M);
    a->M = NULL;
    ab_lib_destroy(a);
    lv_obj_clean(a->root);
    lv_free(a);
}

static bool ab_back(aos_app_t *self, void *inst)
{
    (void)self;
    ab_app_t *a = inst;
    return a && ab_play_back(a);
}

static bool ab_resize(aos_app_t *self, void *inst, lv_obj_t *root)
{
    (void)self;
    (void)root;
    ab_app_t *a = inst;
    if (!a) return false;
    lv_obj_update_layout(a->root);
    if (ab_play_is_open(a)) ab_play_resize(a);
    else ab_lib_resize(a);
    return true;
}

/* The launcher icon: the console upright, its screen with a sprite on it,
 * the cross and the two buttons below. */
static const uint8_t AB_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, 0, 0, 56, 76, 9, AIC_C_LIT(0xD6DAE0), 255),          /* the body       */
    AIC_GRAD(AIC_C_LIT(0x8E949E), AIC_GRAD_VER),
    AIC_INTO,
    AIC_RECT(AIC_TOP_MID, 0, 6, 46, 28, 4, AIC_C_LIT(0x0C0C0E), 255),         /* the screen     */
    AIC_INTO,
    AIC_RECT(AIC_CENTER, -9, 3, 9, 9, 2, AIC_C_LIT(0xEEF6FF), 255),            /* a sprite       */
    AIC_RECT(AIC_CENTER, 8, -4, 12, 4, 1, AIC_C_LIT(0xEEF6FF), 255),
    AIC_RECT(AIC_BOTTOM_MID, 0, -3, 38, 2, 0, AIC_C_LIT(0xEEF6FF), 200),       /* the ground     */
    AIC_OUT,
    AIC_RECT(AIC_TOP_LEFT, 7, 48, 18, 6, 2, AIC_C_LIT(0x1A1B1F), 255),        /* the cross      */
    AIC_RECT(AIC_TOP_LEFT, 13, 42, 6, 18, 2, AIC_C_LIT(0x1A1B1F), 255),
    AIC_RECT(AIC_TOP_LEFT, 31, 50, 9, 9, AIC_CIRCLE, AIC_C_LIT(0xE5484D), 255),/* A and B        */
    AIC_RECT(AIC_TOP_LEFT, 42, 43, 9, 9, AIC_CIRCLE, AIC_C_LIT(0xE5484D), 255),
    AIC_OUT,
    AIC_END
};

static bool ab_init_app(aos_app_t *app)
{
    app->desc.id       = "demo.arduboy";
    app->desc.name     = "Arduboy";
    app->desc.icon     = LV_SYMBOL_PLAY;
    app->desc.icon_vec = AOS_ICON_NONE;
    aos_icon_set_ops(app, AB_ICON, sizeof AB_ICON);
    app->desc.color_a  = 0x2BB5A0;
    app->desc.color_b  = 0x1A4C7A;
    app->desc.order    = 165;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN |
                         AOS_APP_FLAG_NO_SWIPE | AOS_APP_FLAG_LONG_DRAG;

    app->create  = ab_create;
    app->destroy = ab_destroy;
    app->back    = ab_back;
    app->resize  = ab_resize;
    return true;
}

AOS_APP_ENTRY(ab_init_app);
