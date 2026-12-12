/*
 * P4OS - Linux: a RISC-V computer that boots a real Linux, with an MMU,
 * to a shell on its console.
 *
 * The machine is in core/ (rv32.h: an RV32IMA hart with Sv32 and the devices
 * Linux needs, after semu); the systems it boots are on the card, in
 * linux/ (lnx_files.c). The app is the list of them, the console (an xterm
 * on the screen, the SSH client's), the keyboard and the menu (lnx_ui.c),
 * and the machine in the worker (lnx_run.c), which keeps where it was when
 * the app closes.
 *
 * Upright and lying down, both: the console lays itself out again when the
 * board turns, without stopping Linux.
 */
#include "aos_app.h"
#include "aos_hal.h"
#include "aos_icon_ops.h"
#include "aos_ui.h"
#include "lvgl.h"

#include "lnx.h"

#define TICK_MS 40

static lv_timer_t *s_timer;
static volatile bool s_button;

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    if (s_button) {
        s_button = false;
        lnx_ui_button();
    }
    lnx_ui_tick();
}

static void *lnx_create(aos_app_t *self, lv_obj_t *root)
{
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log(LX_TAG, "opening | internal %u B, psram %u B", (unsigned)hi, (unsigned)hp);
    lv_obj_set_style_bg_color(root, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_update_layout(root);
    /* the guest's RAM wants every MB: the wallpaper's photo goes while the
     * app is in front (going home brings it back) */
    aos_ui_wall_photo_spare(true);
    lnx_ui_create(self, root);
    s_timer = lv_timer_create(tick_cb, TICK_MS, NULL);
    return self;
}

static void lnx_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    if (s_timer) lv_timer_delete(s_timer);
    s_timer = NULL;
    lnx_ui_destroy();
}

static bool lnx_back(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    return lnx_ui_back();
}

static bool lnx_resize(aos_app_t *self, void *inst, lv_obj_t *root)
{
    (void)self;
    (void)inst;
    lv_obj_update_layout(root);
    lnx_ui_resize(root);
    return true;
}

static void lnx_show(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    lnx_ui_show(true);
}

static void lnx_hide(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    lnx_ui_show(false);
}

/* BOOT: the menu, on the next tick (this comes from the HAL's task) */
static bool lnx_button(aos_app_t *self, void *inst, int action)
{
    (void)self;
    (void)inst;
    if (action != AOS_BUTTON_CLICK) return false;
    s_button = true;
    return true;
}

/* The launcher icon: a penguin, black and white, with its beak and feet. */
static const uint8_t LX_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, 0, -2, 58, 76, 29, AIC_C_LIT(0x15161A), 255),         /* the body       */
    AIC_INTO,
    AIC_RECT(AIC_CENTER, 0, 10, 40, 50, 20, AIC_C_LIT(0xF2F0E8), 255),         /* the belly      */
    AIC_RECT(AIC_TOP_MID, -9, 12, 12, 14, 6, AIC_C_LIT(0xFFFFFF), 255),        /* the eyes       */
    AIC_RECT(AIC_TOP_MID, 9, 12, 12, 14, 6, AIC_C_LIT(0xFFFFFF), 255),
    AIC_RECT(AIC_TOP_MID, -7, 17, 5, 6, 3, AIC_C_LIT(0x15161A), 255),
    AIC_RECT(AIC_TOP_MID, 7, 17, 5, 6, 3, AIC_C_LIT(0x15161A), 255),
    AIC_RECT(AIC_TOP_MID, 0, 27, 18, 8, 4, AIC_C_LIT(0xF5B728), 255),          /* the beak       */
    AIC_OUT,
    AIC_RECT(AIC_BOTTOM_MID, -14, -4, 22, 9, 4, AIC_C_LIT(0xF5B728), 255),     /* the feet       */
    AIC_RECT(AIC_BOTTOM_MID, 14, -4, 22, 9, 4, AIC_C_LIT(0xF5B728), 255),
    AIC_END
};

static bool lnx_init_app(aos_app_t *app)
{
    app->desc.id       = "demo.linux";
    app->desc.name     = "Linux";
    app->desc.icon     = LV_SYMBOL_KEYBOARD;
    app->desc.icon_vec = AOS_ICON_NONE;
    aos_icon_set_ops(app, LX_ICON, sizeof LX_ICON);
    app->desc.color_a  = 0x4A5A78;
    app->desc.color_b  = 0x161B26;
    app->desc.order    = 169;
    /* BIG: the home screen and its icons are let go when it opens */
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN | AOS_APP_FLAG_BIG;

    app->create  = lnx_create;
    app->destroy = lnx_destroy;
    app->back    = lnx_back;
    app->resize  = lnx_resize;
    app->show    = lnx_show;
    app->hide    = lnx_hide;
    app->button  = lnx_button;
    return true;
}

AOS_APP_ENTRY(lnx_init_app);
