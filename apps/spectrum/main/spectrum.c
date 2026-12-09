/*
 * P4OS - ZX Spectrum: the 48K, the 128K and the +2/+3, from the card.
 *
 * The machine is the app's own (zx_z80.c, zx_mach.c and their siblings:
 * the Z80, the ULA, the AY, the tape and the +3's disk), with the ROMs
 * Amstrad lets emulators carry (roms/). Its programs are tapes,
 * snapshots and disks in the card's spectrum/ folder (zx_files.c), in a
 * list with their loading screens (zx_lib.c); they play on a screen with
 * the Spectrum's keyboard or a joystick under the picture, a gamepad or a
 * real keyboard (zx_game.c), and a menu of palettes and CRT effects, the
 * model, the joystick's interface and the keys on the gamepad (zx_menu.c).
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

#include "zx.h"

#include <stdio.h>
#include <stdlib.h>

#define TICK_MS 8

static void tick_cb(lv_timer_t *t)
{
    zx_app_t *a = lv_timer_get_user_data(t);
    if (zx_play_is_open(a)) zx_play_tick(a);
    else zx_lib_tick(a);
}

static void *zx_create(aos_app_t *self, lv_obj_t *root)
{
    zx_app_t *a = lv_malloc_zeroed(sizeof *a);
    if (!a) return NULL;
    a->self = self;
    a->root = root;
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log(ZX_TAG, "opening | internal %u B, psram %u B", (unsigned)hi, (unsigned)hp);

    lv_obj_set_style_bg_color(root, lv_color_hex(ZX_C_BG), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_update_layout(root);

    zx_folders_make();
    zx_lib_show(a);
    a->timer = lv_timer_create(tick_cb, TICK_MS, a);
    return a;
}

static void zx_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    zx_app_t *a = inst;
    if (!a) return;
    if (a->timer) lv_timer_delete(a->timer);
    a->timer = NULL;
    zx_menu_close(a);
    zx_play_destroy(a);
    if (a->M) lv_free(a->M);
    a->M = NULL;
    zx_lib_destroy(a);
    lv_obj_clean(a->root);
    lv_free(a);
}

static bool zx_back(aos_app_t *self, void *inst)
{
    (void)self;
    zx_app_t *a = inst;
    return a && zx_play_back(a);
}

static bool zx_resize(aos_app_t *self, void *inst, lv_obj_t *root)
{
    (void)self;
    (void)root;
    zx_app_t *a = inst;
    if (!a) return false;
    lv_obj_update_layout(a->root);
    if (zx_play_is_open(a)) zx_play_resize(a);
    else zx_lib_resize(a);
    return true;
}

/* The launcher icon: the 48K's black wedge, its rows of keys and the
 * rainbow of its later cases in the corner. */
static const uint8_t ZX_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, 0, 2, 78, 54, 8, AIC_C_LIT(0x2A2A30), 255),           /* the body       */
    AIC_GRAD(AIC_C_LIT(0x0C0C0E), AIC_GRAD_VER),
    AIC_INTO,
    AIC_RECT(AIC_TOP_LEFT, 7, 8, 50, 6, 2, AIC_C_LIT(0x6A6A74), 255),          /* the key rows   */
    AIC_RECT(AIC_TOP_LEFT, 9, 18, 50, 6, 2, AIC_C_LIT(0x6A6A74), 255),
    AIC_RECT(AIC_TOP_LEFT, 11, 28, 50, 6, 2, AIC_C_LIT(0x6A6A74), 255),
    AIC_RECT(AIC_TOP_LEFT, 7, 38, 40, 6, 2, AIC_C_LIT(0x6A6A74), 255),
    AIC_RECT(AIC_BOTTOM_RIGHT, -22, -4, 5, 22, 0, AIC_C_LIT(0xE03030), 255),   /* the rainbow    */
    AIC_ROT(300),
    AIC_RECT(AIC_BOTTOM_RIGHT, -16, -4, 5, 22, 0, AIC_C_LIT(0xF0D020), 255),
    AIC_ROT(300),
    AIC_RECT(AIC_BOTTOM_RIGHT, -10, -4, 5, 22, 0, AIC_C_LIT(0x30B040), 255),
    AIC_ROT(300),
    AIC_RECT(AIC_BOTTOM_RIGHT, -4, -4, 5, 22, 0, AIC_C_LIT(0x30A8E0), 255),
    AIC_ROT(300),
    AIC_OUT,
    AIC_END
};

static bool zx_init_app(aos_app_t *app)
{
    app->desc.id       = "demo.spectrum";
    app->desc.name     = "ZX Spectrum";
    app->desc.icon     = LV_SYMBOL_KEYBOARD;
    app->desc.icon_vec = AOS_ICON_NONE;
    aos_icon_set_ops(app, ZX_ICON, sizeof ZX_ICON);
    app->desc.color_a  = 0x3A3A44;
    app->desc.color_b  = 0x101014;
    app->desc.order    = 166;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN |
                         AOS_APP_FLAG_NO_SWIPE | AOS_APP_FLAG_LONG_DRAG;

    app->create  = zx_create;
    app->destroy = zx_destroy;
    app->back    = zx_back;
    app->resize  = zx_resize;
    return true;
}

AOS_APP_ENTRY(zx_init_app);
