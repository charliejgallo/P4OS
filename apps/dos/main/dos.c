/*
 * P4OS - DOS: a PC of the XT/AT years, with FreeDOS, on the board.
 *
 * The PC is the app's own (xt_*.c: an 8088 or a 286 in real mode, its
 * BIOS written in C, CGA, EGA, VGA and Hercules, the speaker, an AdLib and
 * a Sound Blaster, a serial mouse, the game port). It boots FreeDOS from
 * the card's dos/c folder, which is its C: (ds_files.c writes FreeDOS there
 * the first time): games and programs are copied into that folder from a
 * computer, and what DOS writes goes back to it. Floppy and hard disk
 * images in dos/ go in A:, B: and D: from the menu.
 *
 * It opens straight into the PC, which switches itself on. Upright and
 * lying down, both: the screen lays itself out again when the board turns,
 * without stopping the PC.
 */
#include "aos_app.h"
#include "aos_hal.h"
#include "aos_ui.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "lvgl.h"

#include "ds.h"

#include <stdio.h>
#include <stdlib.h>

#define TICK_MS 8

static void tick_cb(lv_timer_t *t)
{
    ds_app_t *a = lv_timer_get_user_data(t);
    if (a->button_req) {
        a->button_req = false;
        ds_play_button(a);
    }
    ds_play_tick(a);
}

static void *ds_create(aos_app_t *self, lv_obj_t *root)
{
    ds_app_t *a = lv_malloc_zeroed(sizeof *a);
    if (!a) return NULL;
    a->self = self;
    a->root = root;
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log(DS_TAG, "opening | internal %u B, psram %u B", (unsigned)hi, (unsigned)hp);
    a->psram_open = hp;

    lv_obj_set_style_bg_color(root, lv_color_hex(DS_C_BG), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_update_layout(root);

    ds_folders_make();
    ds_freedos_install(false);
    ds_cfg_load(&a->cfg);
    ds_play_open(a);
    a->timer = lv_timer_create(tick_cb, TICK_MS, a);
    return a;
}

static void ds_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    ds_app_t *a = inst;
    if (!a) return;
    if (a->timer) lv_timer_delete(a->timer);
    a->timer = NULL;
    ds_menu_free(a);
    ds_play_destroy(a);
    lv_obj_clean(a->root);
    /* all the app's own memory is back by here (the worker stopped, the PC,
     * its disks and pictures freed): what is still missing against the
     * opening is the firmware's (the .so's code goes on the next tick) */
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log(DS_TAG, "closed | internal %u B, psram %u B (%d against the opening)", (unsigned)hi, (unsigned)hp,
                (int)(hp - a->psram_open));
    lv_free(a);
}

static bool ds_back(aos_app_t *self, void *inst)
{
    (void)self;
    ds_app_t *a = inst;
    return a && ds_play_back(a);
}

static bool ds_resize(aos_app_t *self, void *inst, lv_obj_t *root)
{
    (void)self;
    (void)root;
    ds_app_t *a = inst;
    if (!a) return false;
    lv_obj_update_layout(a->root);
    ds_play_resize(a);
    return true;
}

/* BOOT: the menu, on the next frame (this comes from the HAL's task) */
static bool ds_button(aos_app_t *self, void *inst, int action)
{
    (void)self;
    ds_app_t *a = inst;
    if (!a || action != AOS_BUTTON_CLICK) return false;
    a->button_req = true;
    return true;
}

/* The launcher icon: a beige PC monitor with a DOS prompt on its screen. */
static const uint8_t DS_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, 0, -6, 76, 60, 8, AIC_C_LIT(0xD8D0B8), 255),           /* the monitor    */
    AIC_GRAD(AIC_C_LIT(0xA89E86), AIC_GRAD_VER),
    AIC_INTO,
    AIC_RECT(AIC_CENTER, 0, -2, 62, 44, 4, AIC_C_LIT(0x0A0E0A), 255),           /* the screen     */
    AIC_INTO,
    AIC_RECT(AIC_TOP_LEFT, 6, 8, 16, 5, 0, AIC_C_LIT(0xC8C8C8), 255),           /* C:\>           */
    AIC_RECT(AIC_TOP_LEFT, 25, 8, 5, 5, 0, AIC_C_LIT(0xC8C8C8), 255),
    AIC_RECT(AIC_TOP_LEFT, 6, 18, 30, 5, 0, AIC_C_LIT(0x707070), 255),
    AIC_RECT(AIC_TOP_LEFT, 6, 28, 12, 5, 0, AIC_C_LIT(0xC8C8C8), 255),
    AIC_RECT(AIC_TOP_LEFT, 21, 30, 8, 3, 0, AIC_C_LIT(0x40E070), 255),         /* the cursor     */
    AIC_OUT,
    AIC_OUT,
    AIC_RECT(AIC_BOTTOM_MID, 0, -6, 52, 10, 3, AIC_C_LIT(0xB8AE96), 255),       /* the base       */
    AIC_END
};

static bool ds_init_app(aos_app_t *app)
{
    app->desc.id       = "demo.dos";
    app->desc.name     = "DOS";
    app->desc.icon     = LV_SYMBOL_KEYBOARD;
    app->desc.icon_vec = AOS_ICON_NONE;
    aos_icon_set_ops(app, DS_ICON, sizeof DS_ICON);
    app->desc.color_a  = 0x2A4A78;
    app->desc.color_b  = 0x0E1A2C;
    app->desc.order    = 168;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN |
                         AOS_APP_FLAG_NO_SWIPE | AOS_APP_FLAG_LONG_DRAG;

    app->create  = ds_create;
    app->destroy = ds_destroy;
    app->back    = ds_back;
    app->resize  = ds_resize;
    app->button  = ds_button;
    return true;
}

AOS_APP_ENTRY(ds_init_app);
