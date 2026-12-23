/*
 * P4OS - GitHub client: the settings. The token (typed here or on the
 * portal's page, never shown again), what it needs to be allowed, the
 * notices, and what is kept on the card.
 */
#include "gh_ui.h"

#include <stdio.h>
#include <stdlib.h>

typedef struct {
    lv_obj_t *ta;
    char      typed[256];
    uint32_t  ver;
    bool      asked, perms;
} conf_t;

static void whose(gh_scr_t *s)
{
    conf_t *x = s->x;
    if (!gh_has_token() || GH.login[0] || x->asked) return;
    x->asked = true;
    gh_ask(s->id, 0, GH_J_GET, "/user", GH_F_LIVE);
}

static void load(gh_scr_t *s, int flags)
{
    (void)flags;
    whose(s);
}

static void job(gh_scr_t *s, gh_job_t *j)
{
    ghu_took(s, j);
    ghu_dirty(s);
    if (!j->doc) return;
    gh_login_set(gj_s(gj_root(j->doc), "login"));
}

static void typed_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    gh_copy(((conf_t *)s->x)->typed, 256, lv_textarea_get_text(lv_event_get_target(e)));
}

static void save_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    conf_t *x = s->x;
    if (!x->typed[0]) {
        aos_ui_toast(_("Falta escribir el token"), 1800);
        return;
    }
    bool ok = gh_token_set(x->typed);
    if (!ok) {
        aos_ui_toast(_("Eso no es un token de GitHub: empiezan con github_pat_ o ghp_"), 3000);
        return;
    }
    memset(x->typed, 0, sizeof x->typed);
    if (x->ta) lv_textarea_set_text(x->ta, "");
    x->asked = false;
    s->err = GH_E_NONE;
    whose(s);
    ghu_kb_hide();
    ghu_dirty(s);
}

static void drop_go(int k, void *ud)
{
    if (k != 0) return;
    gh_token_set("");
    gh_logs_forget();
    ((conf_t *)((gh_scr_t *)ud)->x)->asked = false;
    ((gh_scr_t *)ud)->err = GH_E_NONE;
    ghu_dirty(ud);
}

static void drop_cb(lv_event_t *e)
{
    ghu_ask(_("Quitar el token"), _("Se borra de la placa. En GitHub sigue existiendo: si no lo vas a usar más, conviene revocarlo allá."), _("Quitar"), true, drop_go, ghu_ev(e));
}

static void perms_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    conf_t *x = s->x;
    x->perms = !x->perms;
    ghu_dirty(s);
}

static void page_cb(lv_event_t *e)
{
    (void)e;
    ghu_qr("https://github.com/settings/personal-access-tokens/new");
}

static void opt_cb(lv_event_t *e)
{
    int bit = (int)(intptr_t)lv_event_get_user_data(e);
    bool on = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    if (bit == GH_O_NOIMG) on = !on;
    gh_opts_set(on ? GH.opts | bit : GH.opts & ~bit, GH.every);
    if (bit != GH_O_NOIMG) gh_watch_kick();
}

static void every_cb(lv_event_t *e)
{
    gh_opts_set(GH.opts, (int)(intptr_t)lv_event_get_user_data(e));
    gh_watch_kick();
}

static void boot_cb(lv_event_t *e)
{
    aos_ui_boot_start_set(GH_APP_ID, lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}

static void clear_cb(lv_event_t *e)
{
    (void)e;
    gh_cache_forget();
    gh_cache_trim(0);
    gh_logs_forget();
    aos_ui_toast(_("Se borró lo guardado"), 1600);
}

static void head(lv_obj_t *c, const char *t)
{
    lv_obj_t *l = ghu_label(c, t, aos_font_small, AOS_C_DIM);
    lv_obj_set_style_pad_top(l, 10, 0);
}

static void perm(lv_obj_t *c, const char *name, const char *what)
{
    lv_obj_t *l = ghu_label(c, name, aos_font_label, AOS_C_TEXT);
    (void)l;
    ghu_wrap(c, what, aos_font_caption, AOS_C_DIM);
}

static void build(gh_scr_t *s)
{
    conf_t *x = s->x;
    char t[400];
    ghu_bar(s, _("Ajustes"), NULL);
    lv_obj_t *c = ghu_body(s, GHU_BAR);

    head(c, _("Token de tu cuenta"));
    lv_obj_t *k = ghu_card(c);
    gh_tok_kind_t kind = gh_tok_kind();
    if (kind == GH_TOK_NONE) {
        ghu_wrap(k, _("Sin token se ve todo lo público. Hace falta uno para lo privado, los registros de Actions, las notificaciones y para escribir."), aos_font_small, AOS_C_TEXT);
    } else {
        const char *w = kind == GH_TOK_FINE ? _("de grano fino") : kind == GH_TOK_CLASSIC ? _("clásico") : _("de otro tipo");
        if (GH.login[0]) snprintf(t, sizeof t, _("Hay uno cargado, %s, de %s."), w, GH.login);
        else snprintf(t, sizeof t, _("Hay uno cargado, %s."), w);
        ghu_text(k, t, aos_font_small, AOS_C_TEXT);
        if (GH.bad_token || s->err == GH_E_AUTH) ghu_wrap(k, ghu_err_text(GH_E_AUTH), aos_font_caption, AOS_C_ORANGE);
        else if (s->err) ghu_wrap(k, ghu_err_text(s->err), aos_font_caption, AOS_C_ORANGE);
        if (kind == GH_TOK_CLASSIC)
            ghu_wrap(k, _("Los clásicos valen para todos tus repositorios. Uno de grano fino se puede limitar a unos pocos."), aos_font_caption, AOS_C_DIM);
    }
    x->ta = ghu_field(k, kind ? _("Otro token, en lugar de ese") : _("github_pat_..."), x->typed, true);
    lv_obj_set_style_bg_color(x->ta, AOS_C_CARD2, 0);
    lv_textarea_set_password_mode(x->ta, true);
    lv_textarea_set_max_length(x->ta, 255);
    lv_obj_add_event_cb(x->ta, typed_cb, LV_EVENT_VALUE_CHANGED, s);
    lv_obj_add_event_cb(x->ta, save_cb, LV_EVENT_READY, s);
    lv_obj_t *r = ghu_box(k, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_gap(r, 12, 0);
    ghu_btn(r, NULL, _("Guardar"), AOS_C_ACCENT, save_cb, s);
    if (kind) ghu_btn(r, NULL, _("Quitar"), AOS_C_CARD2, drop_cb, s);
    ghu_btn(r, NULL, _("Crear uno"), AOS_C_CARD2, page_cb, s);
    ghu_wrap(k, _("Es largo para escribirlo acá: en la página del portal se puede pegar. Queda en la placa, no se vuelve a mostrar, y sólo viaja a api.github.com."), aos_font_caption, AOS_C_DIM);

    k = ghu_card(c);
    lv_obj_t *o = ghu_item(s, k, 0, perms_cb);
    lv_obj_set_style_pad_all(o, 6, 0);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(o, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_flex_grow(ghu_dots(o, _("Qué permisos darle"), aos_font_small, AOS_C_ACCENT, 10), 1);
    ghu_label(o, x->perms ? AOS_SYM_CHEVRON_UP : AOS_SYM_CHEVRON_DOWN, &aos_sym_28, AOS_C_DIM);
    if (x->perms) {
        ghu_wrap(k, _("Uno de grano fino, sólo con los repositorios que quieras ver acá. Con todo en «Read-only» alcanza para leer, y la aplicación no puede cambiar nada aunque quiera."),
                 aos_font_small, AOS_C_TEXT);
        perm(k, "Metadata: Read-only", _("Lo pone GitHub solo: ver que el repositorio existe."));
        perm(k, "Contents: Read-only", _("El código, los commits, las ramas y las releases."));
        perm(k, "Issues: Read-only", _("Leerlos. Con «Read and write» se puede comentar, abrir, cerrar y reabrir."));
        perm(k, "Pull requests: Read-only", _("Leerlos. Con «Read and write» se puede comentar y cerrar."));
        perm(k, "Actions: Read-only", _("Las corridas y sus registros. Con «Read and write» se puede relanzar."));
        perm(k, _("Notificaciones"), _("GitHub no las da con los de grano fino: piden uno clásico, con «notifications» solamente."));
    }

    head(c, _("Avisos con la aplicación cerrada"));
    k = ghu_card(c);
    ghu_wrap(k, _("Sólo de los favoritos que elijas, desde sus tres puntos en la pantalla de inicio."), aos_font_caption, AOS_C_DIM);
    ghu_switch(k, _("Una corrida falló"), GH.opts & GH_W_FAIL, opt_cb, (void *)(intptr_t)GH_W_FAIL);
    ghu_switch(k, _("Una corrida terminó bien"), GH.opts & GH_W_DONE, opt_cb, (void *)(intptr_t)GH_W_DONE);
    ghu_switch(k, _("Salió una release"), GH.opts & GH_W_RELEASE, opt_cb, (void *)(intptr_t)GH_W_RELEASE);
    if (kind == GH_TOK_CLASSIC) ghu_switch(k, _("Una notificación de tu cuenta"), GH.opts & GH_W_NOTIF, opt_cb, (void *)(intptr_t)GH_W_NOTIF);
    r = ghu_chips(k, lv_pct(100));
    static const int EV[] = { 5, 15, 30, 60 };
    for (int i = 0; i < 4; i++) {
        snprintf(t, sizeof t, _("Cada %d min"), EV[i]);
        ghu_chip(r, t, GH.every == EV[i], every_cb, (void *)(intptr_t)EV[i]);
    }
    if (gh_watch_on()) {
        int p = (gh_watch_period() + 59) / 60, n = 0;
        for (int i = 0; i < GH.nfav; i++) n += GH.fav[i].watch;
        char a[40];
        ghu_ago(a, sizeof a, gh_watch_last());
        snprintf(t, sizeof t, p > GH.every ? _("Mira %d favoritos cada %d min: más seguido se comería las consultas de la hora. Última vez: %s.") :
                 _("Mira %d favoritos cada %d min. Última vez: %s."), n, p, a);
        ghu_wrap(k, t, aos_font_caption, AOS_C_DIM);
        if (gh_watch_err()) ghu_wrap(k, ghu_err_text(gh_watch_err()), aos_font_caption, AOS_C_ORANGE);
    }
    ghu_switch(k, _("Empezar a mirar al prender la placa"), aos_ui_boot_start_get(GH_APP_ID), boot_cb, NULL);

    head(c, _("Lo demás"));
    k = ghu_card(c);
    ghu_switch(k, _("Mostrar las imágenes de los textos"), !(GH.opts & GH_O_NOIMG), opt_cb, (void *)(intptr_t)GH_O_NOIMG);
    ghu_wrap(k, _("Se piden al servidor donde estén, que puede no ser GitHub y ve tu dirección de internet."), aos_font_caption, AOS_C_DIM);
    ghu_btn(k, NULL, _("Borrar lo guardado"), AOS_C_CARD2, clear_cb, s);
    ghu_wrap(k, _("Las páginas públicas ya vistas, para no pedirlas de nuevo. Lo que se lee con el token no se guarda en la tarjeta."), aos_font_caption, AOS_C_DIM);

    k = ghu_card(c);
    ghu_wrap(k, _("Esta aplicación no es de GitHub ni tiene relación con esa empresa: usa su API pública. GitHub es una marca de GitHub, Inc."), aos_font_caption, AOS_C_DIM);
    ghu_kb_attach(s->page, c);
    x->ver = GH.ver;
    ghu_scroll_back(s);
}

static void tick(gh_scr_t *s)
{
    conf_t *x = s->x;
    if (x->ver == GH.ver) return;
    if (!GH.login[0]) x->asked = false;         /* the page of the portal changed the token */
    whose(s);
    ghu_dirty(s);
}

static void close_(gh_scr_t *s)
{
    memset(((conf_t *)s->x)->typed, 0, 256);
}

static const gh_ops_t OPS = { .load = load, .build = build, .job = job, .tick = tick, .close = close_ };

void gh_open_settings(gh_scr_t *from)
{
    for (int i = 0; i < GU.n; i++) if (GU.st[i]->op == &OPS) return;
    gh_scr_t *s = ghu_new(&OPS, NULL);
    if (!s) return;
    s->x = gh_alloc(sizeof(conf_t));
    if (!s->x) {
        gh_free(s);
        return;
    }
    ghu_go(from, s);
}
