/*
 * P4OS - ScummVM: the graphic adventures of the eighties and nineties
 * (LucasArts, Sierra, Revolution and others) with ScummVM's own engines.
 *
 * ScummVM does not emulate a PC: it runs each game with an engine written
 * for it, so the board plays them at their own speed. The list of games
 * (svm_lib.c), the settings (svm_set.c) and the game screen (svm_game.c)
 * are this app's; ScummVM itself, C++ and megabytes of it, is in the
 * modules of the card's apps/scummvm/, one per engine, opened only while a
 * game plays (svm_mod.c, svm_api.h; port/ is the backend that makes
 * ScummVM run on P4OS).
 *
 * Upright and lying down, both; with the finger, a USB or Bluetooth mouse
 * or a joystick; the keyboard on the screen when the game asks for text or
 * the settings say. The games live on the card under /sdcard/scummvm, a
 * folder each; the free ones come from the Store as packs.
 */
#include "aos_app.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_ui.h"
#include "lvgl.h"

#include "svm.h"

#include <stdio.h>
#include <stdlib.h>

#define TICK_MS 8

static void tick_cb(lv_timer_t *t)
{
    svm_app_t *a = lv_timer_get_user_data(t);
    switch (a->scr) {
    case SVM_SCR_GAME: svm_game_tick(a); break;
    case SVM_SCR_SET:  svm_set_tick(a); break;
    default:           svm_lib_tick(a); break;
    }
}

static void *svm_create(aos_app_t *self, lv_obj_t *root)
{
    svm_app_t *a = calloc(1, sizeof *a);
    if (!a) return NULL;
    a->self = self;
    a->root = root;
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log(SVM_TAG, "opening | internal %u B, psram %u B", (unsigned)hi, (unsigned)hp);
    lv_obj_set_style_bg_color(root, lv_color_hex(SVM_C_BG), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    svm_settings_load();
    svm_folders_make();
    svm_lib_show(a);
    a->timer = lv_timer_create(tick_cb, TICK_MS, a);
    return a;
}

static void svm_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    svm_app_t *a = inst;
    if (!a) return;
    if (a->timer) lv_timer_delete(a->timer);
    a->timer = NULL;
    svm_game_destroy(a);
    svm_lib_destroy(a);
    if (a->scr == SVM_SCR_SET) svm_set_destroy(a);
    svm_mod_close();
    lv_obj_clean(a->root);
    free(a);
}

static bool svm_back(aos_app_t *self, void *inst)
{
    (void)self;
    svm_app_t *a = inst;
    if (!a) return false;
    if (a->scr == SVM_SCR_GAME) return svm_game_back(a);
    if (a->scr == SVM_SCR_SET) {
        svm_set_destroy(a);
        svm_lib_show(a);
        return true;
    }
    return false;
}

static bool svm_resize(aos_app_t *self, void *inst, lv_obj_t *root)
{
    (void)self;
    (void)root;
    svm_app_t *a = inst;
    if (!a) return false;
    lv_obj_update_layout(a->root);
    switch (a->scr) {
    case SVM_SCR_GAME: svm_game_resize(a); break;
    case SVM_SCR_SET:  svm_set_destroy(a); svm_set_show(a); break;
    default:           svm_lib_resize(a); break;
    }
    return true;
}

/* The launcher icon: a screen at dusk with an adventure's crosshair
 * pointer on it and the verbs' strip below. */
static const uint8_t SVM_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, 0, 0, 66, 56, 9, AIC_C_LIT(0x3A1C71), 255),           /* the sky       */
    AIC_GRAD(AIC_C_LIT(0xFF8A3D), AIC_GRAD_VER),
    AIC_INTO,
    AIC_RECT(AIC_TOP_RIGHT, -9, 7, 12, 12, AIC_CIRCLE, AIC_C_LIT(0xFFE8A3), 255), /* the moon   */
    AIC_RECT(AIC_BOTTOM_MID, 0, 0, 66, 15, 0, AIC_C_LIT(0x150C26), 255),       /* the verbs     */
    AIC_INTO,
    AIC_RECT(AIC_LEFT_MID, 6, 0, 14, 4, 1, AIC_C_LIT(0x7FE0A0), 255),
    AIC_RECT(AIC_CENTER, 0, 0, 14, 4, 1, AIC_C_LIT(0x7FE0A0), 255),
    AIC_RECT(AIC_RIGHT_MID, -6, 0, 14, 4, 1, AIC_C_LIT(0x7FE0A0), 255),
    AIC_OUT,
    AIC_RECT(AIC_CENTER, 0, -14, 4, 9, 1, AIC_C_LIT(0xFFFFFF), 255),           /* the crosshair */
    AIC_RECT(AIC_CENTER, 0, 2, 4, 9, 1, AIC_C_LIT(0xFFFFFF), 255),
    AIC_RECT(AIC_CENTER, -8, -6, 9, 4, 1, AIC_C_LIT(0xFFFFFF), 255),
    AIC_RECT(AIC_CENTER, 8, -6, 9, 4, 1, AIC_C_LIT(0xFFFFFF), 255),
    AIC_OUT,
    AIC_END
};

static bool svm_init(aos_app_t *app)
{
    app->desc.id       = "demo.scummvm";
    app->desc.name     = "ScummVM";
    app->desc.icon     = LV_SYMBOL_PLAY;
    app->desc.icon_vec = AOS_ICON_NONE;
    aos_icon_set_ops(app, SVM_ICON, sizeof SVM_ICON);
    app->desc.color_a  = 0x5E5CE6;
    app->desc.color_b  = 0xFF8A3D;
    app->desc.order    = 165;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN |
                         AOS_APP_FLAG_NO_SWIPE | AOS_APP_FLAG_LONG_DRAG;

    app->create  = svm_create;
    app->destroy = svm_destroy;
    app->back    = svm_back;
    app->resize  = svm_resize;
    return true;
}

AOS_APP_ENTRY(svm_init);
