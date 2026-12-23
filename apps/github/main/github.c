/*
 * P4OS - GitHub client: the app's life cycle (apps/github/README.md).
 *
 * Two threads of its own do the network (gh_api.c) and start and end with
 * the app. It stays in the background only while there is something to do
 * there: the notices a person turned on, or a download. destroy() waits
 * for the threads: the loader unloads the .so right after.
 */
#include "gh_ui.h"
#include "gh_web.h"

#include "aos_app.h"
#include "aos_icon_ops.h"

#include <stdio.h>

/* A trunk, a branch that leaves it and three knots */
static const uint8_t GH_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, -15, 0, 7, 44, 3, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, 17, -4, 7, 20, 3, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, 1, 11, 40, 7, 3, AIC_C_TEXT, 255),
    AIC_ROT(-300),
    AIC_RECT(AIC_CENTER, -15, -24, 20, 20, AIC_CIRCLE, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, -15, 24, 20, 20, AIC_CIRCLE, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, 17, -17, 22, 22, AIC_CIRCLE, AIC_C_YELLOW, 255),
    AIC_END
};

static struct {
    aos_app_t  *self;
    lv_timer_t *timer;
} S;

static void set_flags(void)
{
    if (!S.self) return;
    uint32_t f = S.self->desc.flags & ~(uint32_t)(AOS_APP_FLAG_BACKGROUND | AOS_APP_FLAG_KEEP);
    if (gh_watch_on() || gh_dl_busy()) f |= AOS_APP_FLAG_BACKGROUND;
    S.self->desc.flags = f;
}

static void notices(void)
{
    gh_ev_t e;
    while (gh_watch_take(&e)) {
        char t[GH_REPO_MAX + 60], m[330];
        const char *w = e.kind == GH_W_FAIL ? _("Falló en %s") : e.kind == GH_W_DONE ? _("Terminó bien en %s") : e.kind == GH_W_RELEASE ? _("Release en %s") : "%s";
        snprintf(t, sizeof t, w, e.repo);
        aos_text_safe(m, sizeof m, e.text);
        aos_ui_notify(GH_APP_ID, AOS_NOTIF_OTHER, e.key, t, m, e.arg);
    }
}

static void timer_cb(lv_timer_t *t)
{
    (void)t;
    set_flags();
    notices();
    ghu_tick();
    gh_web_tick();
}

static void *create(aos_app_t *self, lv_obj_t *root)
{
    memset(&S, 0, sizeof S);
    S.self = self;
    gh_store_load();
    gh_watch_load();
    set_flags();
    gh_api_start();
    ghu_create(root);
    S.timer = lv_timer_create(timer_cb, 100, NULL);
    aos_hal_log(GH_TAG, "%d favourite(s), token: %s", GH.nfav, gh_has_token() ? "yes" : "no");
    return &S;
}

static void destroy(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    if (S.timer) lv_timer_delete(S.timer);
    S.timer = NULL;
    aos_ui_hwkbd_handler(NULL);
    gh_dl_stop();
    gh_web_stop();
    ghu_destroy();
    gh_api_stop();
    gh_logs_forget();
    gh_cache_forget();
    memset(GH.token, 0, sizeof GH.token);
    S.self = NULL;
}

static void show(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    ghu_shown(true);
    aos_ui_hwkbd_handler(ghu_key);
    const char *arg = aos_ui_take_open_arg(GH_APP_ID);
    if (arg && arg[0]) ghu_open_arg(arg);
}

static void hide(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    aos_ui_hwkbd_handler(NULL);
    ghu_shown(false);
    set_flags();                /* the system decides right after this whether to keep the app */
}

static bool back(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    return ghu_back();
}

static bool resize(aos_app_t *self, void *inst, lv_obj_t *root)
{
    (void)self;
    (void)inst;
    GU.root = root;
    ghu_rebuild();
    return true;
}

static bool gh_init(aos_app_t *app)
{
    app->desc.id       = "aos.github";
    app->desc.name     = "Ramas";       /* a literal: tools/gen_lang.py reads it */
    app->desc.icon     = AOS_SYM_FILE_CODE_OUTLINE;
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0x7A5AE0;
    app->desc.color_b  = 0x33248A;
    app->desc.order    = 46;
    app->desc.flags    = 0;
    aos_icon_set_ops(app, GH_ICON, sizeof GH_ICON);
    app->create  = create;
    app->destroy = destroy;
    app->show    = show;
    app->hide    = hide;
    app->back    = back;
    app->resize  = resize;
    return true;
}

AOS_APP_ENTRY(gh_init);
