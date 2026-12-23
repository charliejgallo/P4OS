/*
 * P4OS - Agenda: the app's life cycle (agd_app.h, apps/agenda/README.md).
 *
 * The screens are the small part of its life: the board starts it hidden
 * (aos_ui_boot_start_set, in agd_remind.c), and from there it waits for the
 * next reminder and updates the subscriptions. It stays with
 * AOS_APP_FLAG_BACKGROUND only while there is something to wait for;
 * otherwise the system closes it on leaving, as any other.
 *
 * destroy() waits for the files' thread: the loader unloads the .so right
 * after.
 */
#include "agd_app.h"
#include "agd_ui.h"

#include "aos_app.h"
#include "aos_hal.h"
#include "aos_icon_ops.h"

/* A page of a calendar with its lines, one done, and the bell's dot */
static const uint8_t AGD_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, 0, 2, 62, 66, 12, AIC_C_TEXT, 255),
    AIC_INTO,
    AIC_RECT(AIC_TOP_MID, 0, 0, 62, 16, 6, AIC_C_LIT(0x0B7A75), 255),
    AIC_RECT(AIC_TOP_LEFT, 9, 25, 9, 9, AIC_CIRCLE, AIC_C_LIT(0xFF9F0A), 255),
    AIC_RECT(AIC_TOP_LEFT, 24, 26, 29, 6, 3, AIC_C_LIT(0x3A3A3C), 255),
    AIC_RECT(AIC_TOP_LEFT, 9, 39, 9, 9, AIC_CIRCLE, AIC_C_LIT(0x0A84FF), 255),
    AIC_RECT(AIC_TOP_LEFT, 24, 40, 22, 6, 3, AIC_C_LIT(0x3A3A3C), 255),
    AIC_RECT(AIC_TOP_LEFT, 9, 52, 9, 9, AIC_CIRCLE, AIC_C_LIT(0xAEAEB2), 255),
    AIC_RECT(AIC_TOP_LEFT, 24, 53, 27, 6, 3, AIC_C_LIT(0xAEAEB2), 255),
    AIC_OUT,
    AIC_RECT(AIC_CENTER, 30, -30, 24, 24, AIC_CIRCLE, AIC_C_RED, 255),
    AIC_END
};

static struct {
    aos_app_t  *self;
    lv_timer_t *timer;
    int         n;
    uint32_t    ver;
    bool        hidden;
} S;

static void set_flags(void)
{
    if (!S.self) return;
    bool stay = AG.loading;             /* not known yet */
    for (int i = 0; AG.bg && !stay && i < AG.n; i++) stay = AG.c[i]->sub;
    stay |= AG.bg && agd_remind_needed();
    uint32_t f = S.self->desc.flags & ~(uint32_t)(AOS_APP_FLAG_BACKGROUND | AOS_APP_FLAG_KEEP);
    if (stay) f |= AOS_APP_FLAG_BACKGROUND;
    S.self->desc.flags = f;
}

static void take_arg(void)
{
    const char *arg = aos_ui_take_open_arg(AGD_APP_ID);
    if (arg && arg[0]) agd_ui_open_arg(arg);
}

static void timer_cb(lv_timer_t *t)
{
    (void)t;
    agd_store_tick();
    if (S.n++ % 10 == 0 || S.ver != AG.ver) {
        S.ver = AG.ver;
        agd_remind_tick();
        set_flags();
    }
    agd_portal_tick();
    agd_ui_tick();
}

static void *create(aos_app_t *self, lv_obj_t *root)
{
    memset(&S, 0, sizeof S);
    S.self = self;
    S.hidden = true;
    agd_store_open();
    agd_remind_open();
    agd_ui_create(root);
    set_flags();
    S.timer = lv_timer_create(timer_cb, 100, NULL);
    return &S;
}

static void destroy(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    if (S.timer) lv_timer_delete(S.timer);
    S.timer = NULL;
    agd_portal_stop();
    agd_remind_close(true);
    agd_ui_destroy();
    agd_store_close();
    aos_ui_set_badge(AGD_APP_ID, 0);
    S.self = NULL;
}

static void show(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    S.hidden = false;
    agd_ui_shown(true);
    take_arg();
}

static void hide(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    S.hidden = true;
    agd_ui_shown(false);
    agd_store_flush();
    /* What was saved a moment ago may be the first reminder there is: known
     * before the system decides whether to close the app, or it would be
     * closed, and not started with the board */
    agd_remind_tick();
    set_flags();
}

static bool back(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    return agd_ui_back();
}

static bool resize(aos_app_t *self, void *inst, lv_obj_t *root)
{
    (void)self;
    (void)inst;
    agd_ui_resize(root);
    return true;
}

static bool agd_init(aos_app_t *app)
{
    app->desc.id       = "aos.agenda";
    app->desc.name     = "Agenda";
    app->desc.icon     = AOS_SYM_CALENDAR;
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0x2BC4B6;
    app->desc.color_b  = 0x0B6E7A;
    app->desc.order    = 41;
    app->desc.flags    = AOS_APP_FLAG_BACKGROUND;
    aos_icon_set_ops(app, AGD_ICON, sizeof AGD_ICON);
    app->create  = create;
    app->destroy = destroy;
    app->show    = show;
    app->hide    = hide;
    app->back    = back;
    app->resize  = resize;
    return true;
}

AOS_APP_ENTRY(agd_init);
