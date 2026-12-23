/*
 * P4OS - GitHub client: the first screen. A field to open a repository by
 * its name or to look for one, what is left of the hour's requests, the
 * favourites and what was opened lately.
 */
#include "gh_ui.h"

#include <stdio.h>

enum { R_MINE = 1000, R_NOTIFS, R_RECENT = 2000 };

typedef struct {
    lv_obj_t *ta, *bar, *left;
    int       seen_left;
    uint32_t  ver;
    char      typed[200];
    int       menu;
} home_t;

static void go_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    home_t *h = s->x;
    char t[200], repo[GH_REPO_MAX];
    gh_copy(t, sizeof t, lv_textarea_get_text(h->ta));
    char *p = t;
    while (*p == ' ') p++;
    if (!*p) return;
    gh_copy(h->typed, sizeof h->typed, p);
    ghu_kb_hide();
    s->chosen = -1;
    if (gh_repo_parse(p, repo)) {
        gh_link_t l;
        if (gh_link_parse(p, &l) && l.kind != GH_L_REPO) ghu_link(s, p);
        else gh_open_repo(s, repo);
    } else {
        gh_open_list(s, GH_LS_SEARCH, "", "", p);
    }
}

static void row_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    int i = ghu_item_i(e);
    s->chosen = i;
    if (i == R_MINE) gh_open_list(s, GH_LS_MINE, "", "", "");
    else if (i == R_NOTIFS) gh_open_list(s, GH_LS_NOTIFS, "", "", "");
    else if (i >= R_RECENT && i - R_RECENT < GH.nrecent) gh_open_repo(s, GH.recent[i - R_RECENT]);
    else if (i < GH.nfav) gh_open_repo(s, GH.fav[i].repo);
}

static void menu_pick(int k, void *ud)
{
    gh_scr_t *s = ud;
    int i = ((home_t *)s->x)->menu;
    if (i < 0 || i >= GH.nfav) return;
    char repo[GH_REPO_MAX];
    gh_copy(repo, sizeof repo, GH.fav[i].repo);
    if (k == 0) {
        bool on = !GH.fav[i].watch;
        gh_fav_watch(repo, on);
        gh_watch_kick();
        if (on && !(GH.opts & (GH_W_FAIL | GH_W_DONE | GH_W_RELEASE))) aos_ui_toast(_("Falta elegir de qué avisar, en Ajustes"), 3000);
    } else if (k == 1) {
        gh_fav_move(i, i - 1);
    } else if (k == 2) {
        gh_fav_move(i, i + 1);
    } else if (k == 3) {
        gh_fav_set(repo, false);
    }
    ghu_dirty(s);
}

static void menu_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    int i = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    if (i >= GH.nfav) return;
    ((home_t *)s->x)->menu = i;
    const char *it[4] = { GH.fav[i].watch ? _("No avisar más de este") : _("Avisar de este"), _("Subir"), _("Bajar"), _("!Quitar de favoritos") };
    ghu_sheet(GH.fav[i].repo, it, 4, menu_pick, s);
}

static void conf_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    s->chosen = -1;
    gh_open_settings(s);
}

static void limit_text(home_t *h)
{
    gh_lock();
    gh_rate_t r = GH.rate;
    gh_unlock();
    char t[160], c[16] = "";
    uint32_t now = gh_now();
    if (r.reset && now && r.reset <= now) r.left = r.limit;         /* the hour went by */
    if (r.limit <= 0) {
        gh_copy(t, sizeof t, gh_has_token() ? _("Con token: 5000 consultas por hora") : _("Sin cuenta: 60 consultas por hora"));
    } else {
        if (r.reset > now) ghu_clock(c, sizeof c, r.reset);
        if (c[0]) snprintf(t, sizeof t, _("Quedan %d de %d consultas hasta las %s"), r.left, r.limit, c);
        else snprintf(t, sizeof t, _("Quedan %d de %d consultas"), r.left, r.limit);
    }
    lv_label_set_text(h->left, t);
    lv_bar_set_range(h->bar, 0, r.limit > 0 ? r.limit : 1);
    lv_bar_set_value(h->bar, r.limit > 0 ? r.left : 1, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(h->bar, r.limit > 0 && r.left * 5 < r.limit ? AOS_C_ORANGE : AOS_C_GREEN, LV_PART_INDICATOR);
    h->seen_left = r.left;
}

static void simple(gh_scr_t *s, lv_obj_t *p, int i, const char *glyph, lv_color_t c, const char *text, int menu, bool bell)
{
    lv_obj_t *o = ghu_item(s, p, i, row_cb);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(o, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(o, 16, 0);
    lv_obj_set_height(o, 76);
    lv_obj_set_style_pad_ver(o, 0, 0);
    ghu_label(o, glyph, &aos_sym_28, c);
    lv_obj_t *l = ghu_dots(o, text, aos_font_small, AOS_C_TEXT, 10);
    lv_obj_set_flex_grow(l, 1);
    if (bell) ghu_label(o, AOS_SYM_BELL, &aos_sym_28, AOS_C_DIM);
    if (menu >= 0) {
        lv_obj_t *b = ghu_icon(o, AOS_SYM_DOTS_HORIZONTAL, AOS_C_DIM, menu_cb, s);
        lv_obj_set_width(b, 56);
        lv_obj_set_user_data(b, (void *)(intptr_t)menu);
    }
}

static void build(gh_scr_t *s)
{
    home_t *h = s->x;
    lv_obj_t *r = ghu_bar(s, GH_NAME, NULL);
    if (gh_tok_kind() == GH_TOK_CLASSIC) {
        lv_obj_t *b = ghu_icon(r, AOS_SYM_BELL_OUTLINE, AOS_C_ACCENT, row_cb, s);
        lv_obj_set_user_data(b, (void *)(intptr_t)R_NOTIFS);
    }
    ghu_icon(r, AOS_SYM_COG, AOS_C_ACCENT, conf_cb, s);
    lv_obj_t *c = ghu_body(s, GHU_BAR);

    lv_obj_t *f = ghu_row(c, lv_pct(100), 10);
    h->ta = ghu_field(f, _("dueño/nombre, o qué buscar"), h->typed, true);
    lv_obj_set_flex_grow(h->ta, 1);
    lv_obj_add_event_cb(h->ta, go_cb, LV_EVENT_READY, s);
    ghu_icon(f, AOS_SYM_MAGNIFY, AOS_C_ACCENT, go_cb, s);

    lv_obj_t *k = ghu_box(c, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(k, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(k, 8, 0);
    lv_obj_set_style_pad_hor(k, 6, 0);
    h->left = ghu_wrap(k, "", aos_font_caption, AOS_C_DIM);
    h->bar = lv_bar_create(k);
    lv_obj_set_size(h->bar, lv_pct(100), 6);
    lv_obj_set_style_bg_color(h->bar, AOS_C_CARD2, 0);
    lv_obj_set_style_bg_opa(h->bar, LV_OPA_COVER, 0);
    limit_text(h);

    if (gh_has_token()) {
        char t[100];
        if (GH.bad_token) ghu_wrap(c, _("GitHub no acepta el token cargado: puede estar vencido. Se cambia en Ajustes."), aos_font_caption, AOS_C_ORANGE);
        if (GH.login[0]) snprintf(t, sizeof t, _("Mis repositorios (%s)"), GH.login);
        else gh_copy(t, sizeof t, _("Mis repositorios"));
        simple(s, c, R_MINE, AOS_SYM_ACCOUNT_CIRCLE, AOS_C_ACCENT, t, -1, false);
        if (gh_tok_kind() == GH_TOK_CLASSIC) simple(s, c, R_NOTIFS, AOS_SYM_BELL_OUTLINE, AOS_C_ACCENT, _("Notificaciones"), -1, false);
    }
    if (GH.nfav) {
        ghu_label(c, _("Favoritos"), aos_font_small, AOS_C_DIM);
        for (int i = 0; i < GH.nfav; i++) simple(s, c, i, AOS_SYM_STAR, AOS_C_YELLOW, GH.fav[i].repo, i, GH.fav[i].watch);
    }
    bool head = false;
    for (int i = 0; i < GH.nrecent; i++) {
        if (gh_fav_find(GH.recent[i]) >= 0) continue;
        if (!head) ghu_label(c, _("Abiertos hace poco"), aos_font_small, AOS_C_DIM);
        head = true;
        simple(s, c, R_RECENT + i, AOS_SYM_CLOCK_OUTLINE, AOS_C_DIM, GH.recent[i], -1, false);
    }
    if (!GH.nfav && !head) {
        lv_obj_t *w = ghu_card(c);
        ghu_wrap(w, _("Repositorios de GitHub, en la placa"), aos_font_body, AOS_C_TEXT);
        ghu_wrap(w, _("Escribí arriba el dueño y el nombre de un repositorio público, como están en su dirección, o palabras para buscarlo. "
                      "No hace falta una cuenta. Los que marques con la estrella quedan en esta pantalla."), aos_font_small, lv_color_hex(0xC8C8CE));
        ghu_wrap(w, _("Esta aplicación no es de GitHub ni tiene relación con esa empresa."), aos_font_caption, AOS_C_DIM);
    }
    ghu_kb_attach(s->page, c);
    h->ver = GH.ver;
    ghu_scroll_back(s);
}

static void tick(gh_scr_t *s)
{
    home_t *h = s->x;
    if (h->left && h->seen_left != GH.rate.left) limit_text(h);
    if (h->ver != GH.ver) ghu_dirty(s);         /* the page of the portal touched the favourites */
}

/* Whose token it is, to say it before each write */
static void job(gh_scr_t *s, gh_job_t *j)
{
    if (!j->doc) return;
    gh_login_set(gj_s(gj_root(j->doc), "login"));
    ghu_dirty(s);
}

static void load(gh_scr_t *s, int flags)
{
    if (gh_has_token() && (!GH.login[0] || flags)) gh_ask(s->id, 0, GH_J_GET, "/user", GH_F_LIVE);
}

static bool key(gh_scr_t *s, uint32_t k, uint8_t mods)
{
    (void)mods;
    home_t *h = s->x;
    if (k != '/' || !h->ta) return false;
    lv_obj_send_event(h->ta, LV_EVENT_CLICKED, NULL);
    return true;
}

static const gh_ops_t OPS = { .load = load, .build = build, .job = job, .tick = tick, .key = key };

void gh_open_home(void)
{
    gh_scr_t *s = ghu_new(&OPS, NULL);
    if (!s) return;
    s->x = gh_alloc(sizeof(home_t));
    if (!s->x) {
        gh_free(s);
        return;
    }
    ghu_go(NULL, s);
}
