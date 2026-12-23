/*
 * P4OS - PC 386: a 386 or 486 PC with VGA, disks and sound, on the board.
 *
 * The PC is Tiny386 (core/, BSD-3), on a layer of its own (port/). Its
 * disks are images on the card, in pc386/: a floppy, two hard disks and a
 * CD (p3_files.c); the menu makes empty ones. It is for what the DOS app
 * can't do: 32-bit software with paging, up to Windows 95, slower than that
 * one.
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

#include "p3.h"

#include <string.h>

#define TICK_MS 8

static void tick_cb(lv_timer_t *t)
{
    p3_app_t *a = lv_timer_get_user_data(t);
    if (a->button_req) {
        a->button_req = false;
        p3_play_button(a);
    }
    p3_play_tick(a);
}

static void *p3_create(aos_app_t *self, lv_obj_t *root)
{
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log(P3_TAG, "opening | internal %u B, psram %u B", (unsigned)hi, (unsigned)hp);
    /* the PC's memory is one piece of 4 to 16 MB: the wallpaper's photo goes
     * while the app is in front (going home brings it back), and the piece
     * is taken before anything of the app's can land in it */
    aos_ui_wall_photo_spare(true);
    p3_folders_make();
    p3_cfg_t cfg;
    memset(&cfg, 0, sizeof cfg);
    p3_cfg_load(&cfg);
    p3_ram_reserve(cfg.mem_mb);

    p3_app_t *a = lv_malloc_zeroed(sizeof *a);
    if (!a) {
        p3_ram_reserve(0);
        return NULL;
    }
    a->self = self;
    a->root = root;
    a->psram_open = hp;
    a->cfg = cfg;

    lv_obj_set_style_bg_color(root, lv_color_hex(P3_C_BG), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_update_layout(root);

    p3_play_open(a);
    if (a->cfg.test) {                  /* asked for in ajustes.txt: once */
        a->cfg.test = 0;
        p3_cfg_save(&a->cfg);
    }
    a->timer = lv_timer_create(tick_cb, TICK_MS, a);
    return a;
}

static void p3_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    p3_app_t *a = inst;
    if (!a) return;
    if (a->timer) lv_timer_delete(a->timer);
    a->timer = NULL;
    p3_menu_free(a);
    p3_play_destroy(a);
    p3_ram_reserve(0);
    lv_obj_clean(a->root);
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log(P3_TAG, "closed | internal %u B, psram %u B (%d against the opening)", (unsigned)hi, (unsigned)hp,
                (int)(hp - a->psram_open));
    lv_free(a);
}

static bool p3_back(aos_app_t *self, void *inst)
{
    (void)self;
    p3_app_t *a = inst;
    return a && p3_play_back(a);
}

static bool p3_resize(aos_app_t *self, void *inst, lv_obj_t *root)
{
    (void)self;
    (void)root;
    p3_app_t *a = inst;
    if (!a) return false;
    lv_obj_update_layout(a->root);
    p3_play_resize(a);
    return true;
}

/* BOOT: the menu, on the next frame (this comes from the HAL's task) */
static bool p3_button(aos_app_t *self, void *inst, int action)
{
    (void)self;
    p3_app_t *a = inst;
    if (!a || action != AOS_BUTTON_CLICK) return false;
    a->button_req = true;
    return true;
}

/* The launcher icon: a grey tower beside a monitor with a window on it. */
static const uint8_t P3_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, -14, -8, 62, 52, 6, AIC_C_LIT(0xD4D6D2), 255),         /* the monitor  */
    AIC_INTO,
    AIC_RECT(AIC_CENTER, 0, -2, 50, 38, 3, AIC_C_LIT(0x0E7C7B), 255),           /* the desktop  */
    AIC_INTO,
    AIC_RECT(AIC_TOP_LEFT, 6, 6, 30, 22, 1, AIC_C_LIT(0xE6E8E4), 255),          /* a window     */
    AIC_RECT(AIC_TOP_LEFT, 6, 6, 30, 6, 1, AIC_C_LIT(0x1B2F8C), 255),
    AIC_RECT(AIC_BOTTOM_MID, 0, 0, 50, 5, 0, AIC_C_LIT(0xC4C8C4), 255),
    AIC_OUT,
    AIC_OUT,
    AIC_RECT(AIC_CENTER, -14, 24, 34, 8, 3, AIC_C_LIT(0xB2B5B0), 255),          /* its foot     */
    AIC_RECT(AIC_CENTER, 34, -2, 24, 66, 4, AIC_C_LIT(0xC8CBC6), 255),          /* the tower    */
    AIC_INTO,
    AIC_RECT(AIC_TOP_MID, 0, 7, 16, 4, 1, AIC_C_LIT(0x6E7470), 255),
    AIC_RECT(AIC_TOP_MID, 0, 15, 16, 3, 1, AIC_C_LIT(0x6E7470), 255),
    AIC_RECT(AIC_BOTTOM_MID, 0, -10, 6, 6, 3, AIC_C_LIT(0x3FE08A), 255),
    AIC_OUT,
    AIC_END
};
_Static_assert(sizeof P3_ICON <= 256, "the launcher's icons are 256 bytes at most");

static bool p3_init_app(aos_app_t *app)
{
    app->desc.id       = "demo.pc386";
    app->desc.name     = "PC 386";
    app->desc.icon     = LV_SYMBOL_KEYBOARD;
    app->desc.icon_vec = AOS_ICON_NONE;
    aos_icon_set_ops(app, P3_ICON, sizeof P3_ICON);
    app->desc.color_a  = 0x4C6A78;
    app->desc.color_b  = 0x16242C;
    app->desc.order    = 169;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN | AOS_APP_FLAG_BIG |
                         AOS_APP_FLAG_NO_SWIPE | AOS_APP_FLAG_LONG_DRAG;

    app->create  = p3_create;
    app->destroy = p3_destroy;
    app->back    = p3_back;
    app->resize  = p3_resize;
    app->button  = p3_button;
    return true;
}

AOS_APP_ENTRY(p3_init_app);
