/*
 * P4OS - Atari ST: a 520 or 1040 ST (a 68000 at 8 MHz, the GLUE and the
 * MMU, the Shifter's three resolutions, the MFP 68901, the YM2149, the
 * keyboard's ACIA and the IKBD with its mouse and joysticks, the WD1772
 * and its DMA), or an STE, and its floppies from the card.
 *
 * The machine is esp32ste's (Robert Lucencic, MIT) with Musashi's 68000
 * (Karl Stenerud, MIT) as the Amiga app carries it, in core/ with the
 * changes core/README.md lists; the 68000 runs on one of the P4's cores
 * and the picture is drawn on the other. The TOS is EmuTOS (GPL, a pack of
 * the Store's) or the user's own, in the card's atarist/tos folder. A list
 * to pick the disk (ats_lib.c); the picture with its borders and effects
 * (ats_view.c); the ST's keyboard on the screen or a USB one, the mouse by
 * a finger or a real one, a joystick of fingers or a gamepad (ats_game.c,
 * ats_kbd.c); a menu for the machine, the disks, the controls and the
 * picture (ats_menu.c).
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

#include "ats.h"

#include <stdio.h>
#include <stdlib.h>

#define TICK_MS 8

static void tick_cb(lv_timer_t *t)
{
    ats_app_t *a = lv_timer_get_user_data(t);
    if (ats_play_is_open(a)) ats_play_tick(a);
    else ats_lib_tick(a);
}

static void *ats_create(aos_app_t *self, lv_obj_t *root)
{
    ats_app_t *a = lv_malloc_zeroed(sizeof *a);
    if (!a) return NULL;
    a->self = self;
    a->root = root;
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log(ATS_TAG, "opening | internal %u B, psram %u B", (unsigned)hi, (unsigned)hp);

    lv_obj_set_style_bg_color(root, lv_color_hex(ATS_C_BG), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_update_layout(root);

    ats_folders_make();
    ats_lib_show(a);
    a->timer = lv_timer_create(tick_cb, TICK_MS, a);
    return a;
}

static void ats_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    ats_app_t *a = inst;
    if (!a) return;
    if (a->timer) lv_timer_delete(a->timer);
    a->timer = NULL;
    ats_menu_close(a);
    ats_play_destroy(a);
    if (a->M) lv_free(a->M);
    a->M = NULL;
    ats_lib_destroy(a);
    lv_obj_clean(a->root);
    lv_free(a);
}

static bool ats_back(aos_app_t *self, void *inst)
{
    (void)self;
    ats_app_t *a = inst;
    return a && ats_play_back(a);
}

static bool ats_resize(aos_app_t *self, void *inst, lv_obj_t *root)
{
    (void)self;
    (void)root;
    ats_app_t *a = inst;
    if (!a) return false;
    lv_obj_update_layout(a->root);
    if (ats_play_is_open(a)) ats_play_resize(a);
    else ats_lib_resize(a);
    return true;
}

/* The launcher icon: GEM's green desktop with its white menu bar, a
 * window, and a pointer. */
static const uint8_t ATS_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, 0, 0, 66, 52, 5, AIC_C_LIT(0x00A800), 255),          /* the desktop   */
    AIC_INTO,
    AIC_RECT(AIC_TOP_MID, 0, 0, 66, 9, 0, AIC_C_LIT(0xFFFFFF), 255),           /* the menu bar  */
    AIC_RECT(AIC_TOP_LEFT, 6, 15, 38, 28, 1, AIC_C_LIT(0xFFFFFF), 255),        /* a window      */
    AIC_INTO,
    AIC_RECT(AIC_TOP_MID, 0, 0, 38, 6, 0, AIC_C_LIT(0x202020), 255),           /* its title bar */
    AIC_OUT,
    AIC_RECT(AIC_TOP_LEFT, 48, 30, 5, 12, 0, AIC_C_LIT(0x101010), 255),        /* the pointer   */
    AIC_RECT(AIC_TOP_LEFT, 48, 30, 10, 5, 0, AIC_C_LIT(0x101010), 255),
    AIC_OUT,
    AIC_END
};

static bool ats_init_app(aos_app_t *app)
{
    app->desc.id       = "demo.atarist";
    app->desc.name     = "Atari ST";
    app->desc.icon     = LV_SYMBOL_SAVE;
    app->desc.icon_vec = AOS_ICON_NONE;
    aos_icon_set_ops(app, ATS_ICON, sizeof ATS_ICON);
    app->desc.color_a  = 0x00A800;
    app->desc.color_b  = 0x1A1A1A;
    app->desc.order    = 168;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN |
                         AOS_APP_FLAG_NO_SWIPE | AOS_APP_FLAG_LONG_DRAG;

    app->create  = ats_create;
    app->destroy = ats_destroy;
    app->back    = ats_back;
    app->resize  = ats_resize;
    return true;
}

AOS_APP_ENTRY(ats_init_app);
