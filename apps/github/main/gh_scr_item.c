/*
 * P4OS - GitHub client: an issue or a pull request (for the API the second
 * is one of the first with something more), and writing: a comment, a new
 * issue. What is written is shown whole, with its address, before it goes.
 */
#include "gh_ui.h"

#include <stdio.h>
#include <stdlib.h>

enum { S_ISSUE, S_PULL, S_FILES, S_REVIEWS, S_LINES, S_STATE, S_COMMENTS = 100 };
enum { T_TALK, T_FILES, T_REVIEWS };

typedef struct {
    mdr_doc_t **md;             /* the comments', in their order */
    int         nmd;
    gj_doc_t   *lines;          /* the comments on lines of code */
    mdr_doc_t **rmd, **lmd;     /* of the reviews and of those */
    int         nrmd, nlmd;
    bool        pr, asked_files, asked_reviews;
    bool        busy;           /* a write is on its way */
    gh_err_t    ferr, rerr, cerr;
    int         fnext;
} item_t;

static int number(const gh_scr_t *s)
{
    return atoi(s->arg);
}

static void ask(gh_scr_t *s, int slot, const char *tail, int flags)
{
    char p[GH_REPO_MAX + 100];
    snprintf(p, sizeof p, "/repos/%s/%s/%d%s", s->repo, slot == S_PULL || slot == S_FILES || slot == S_REVIEWS || slot == S_LINES ? "pulls" : "issues",
             number(s), tail);
    gh_ask(s->id, slot, GH_J_GET, p, flags);
}

static void md_drop(mdr_doc_t ***v, int *n)
{
    for (int i = 0; i < *n; i++) mdr_free((*v)[i]);
    gh_free(*v);
    *v = NULL;
    *n = 0;
}

/* The bodies of a list of comments, read. Added to those there are. */
static void md_add(mdr_doc_t ***v, int *n, const gj_t *a)
{
    int k = (int)gj_len(a);
    mdr_doc_t **w = gh_realloc(*v, (size_t)(*n + k + 1) * sizeof *w);
    if (!w) return;
    *v = w;
    for (const gj_t *it = gj_first(a); it; it = gj_next(a, it)) w[(*n)++] = ghu_md_read(gj_s(it, "body"));
}

static void load(gh_scr_t *s, int flags)
{
    item_t *x = s->x;
    ask(s, S_ISSUE, "", flags);
    ask(s, S_COMMENTS + 1, "/comments?per_page=50&page=1", flags);
    if (flags) {
        x->asked_files = x->asked_reviews = false;
        if (x->pr) ask(s, S_PULL, "", flags);
    }
}

static void tab_load(gh_scr_t *s)
{
    item_t *x = s->x;
    if (s->tab == T_FILES && !x->asked_files) {
        x->asked_files = true;
        ask(s, S_FILES, "/files?per_page=100", 0);
    }
    if (s->tab == T_REVIEWS && !x->asked_reviews) {
        x->asked_reviews = true;
        ask(s, S_REVIEWS, "/reviews?per_page=50", 0);
        ask(s, S_LINES, "/comments?per_page=50", 0);
    }
}

static void take(gj_doc_t **to, gh_job_t *j)
{
    gj_free(*to);
    *to = j->doc;
    j->doc = NULL;
}

static void job(gh_scr_t *s, gh_job_t *j)
{
    item_t *x = s->x;
    ghu_dirty(s);
    if (j->kind == GH_J_WRITE) {
        x->busy = false;
        if (j->err) {
            char t[260];
            snprintf(t, sizeof t, "%s %.160s", ghu_err_text(j->err), j->why);
            aos_ui_toast(t, 4000);
            return;
        }
        if (j->doc && gj_i(gj_root(j->doc), "number") == number(s)) take(&s->doc[0], j);
        aos_ui_toast(_("Hecho"), 1500);
        return;
    }
    switch (j->slot) {
    case S_ISSUE:
        ghu_took(s, j);
        if (!j->doc) return;
        take(&s->doc[0], j);
        mdr_free(s->md[0]);
        s->md[0] = ghu_md_read(gj_s(gj_root(s->doc[0]), "body"));
        x->pr = gj_get(gj_root(s->doc[0]), "pull_request") != NULL;
        if (x->pr && !s->doc[1]) ask(s, S_PULL, "", 0);
        if (x->pr && s->tab) tab_load(s);
        return;
    case S_PULL:
        if (j->doc) take(&s->doc[1], j);
        return;
    case S_FILES:
        x->ferr = j->err;
        x->fnext = j->next;
        if (j->doc) take(&s->doc[2], j);
        return;
    case S_REVIEWS:
        x->rerr = j->err;
        if (!j->doc) return;
        take(&s->doc[3], j);
        md_drop(&x->rmd, &x->nrmd);
        md_add(&x->rmd, &x->nrmd, gj_root(s->doc[3]));
        return;
    case S_LINES:
        if (!j->doc) return;
        take(&x->lines, j);
        md_drop(&x->lmd, &x->nlmd);
        md_add(&x->lmd, &x->nlmd, gj_root(x->lines));
        return;
    }
    x->cerr = j->err;
    if (!j->doc) return;
    int page = j->slot - S_COMMENTS;
    if (page == 1) {
        for (int i = 0; i < s->npg; i++) gj_free(s->pg[i]);
        s->npg = 0;
        md_drop(&x->md, &x->nmd);
    } else if (page != s->npg + 1) {
        return;
    }
    gj_doc_t **v = gh_realloc(s->pg, (size_t)(s->npg + 1) * sizeof *v);
    if (!v) return;
    s->pg = v;
    v[s->npg++] = j->doc;
    j->doc = NULL;
    s->next = j->next;
    md_add(&x->md, &x->nmd, gj_root(v[s->npg - 1]));
}

/* ---- what is sent ---- */

static void state_body(gh_scr_t *s, gh_buf_t *b, char *p, size_t n)
{
    bool open = !strcmp(gj_s(gj_root(s->doc[0]), "state"), "open");
    snprintf(p, n, "/repos/%s/issues/%d", s->repo, number(s));
    gh_buf_str(b, open ? "{\"state\":\"closed\"}" : "{\"state\":\"open\"}");
}

static void state_go(int k, void *ud)
{
    gh_scr_t *s = ud;
    item_t *x = s->x;
    if (k != 0 || x->busy) return;
    char p[GH_REPO_MAX + 60];
    gh_buf_t b = { 0 };
    state_body(s, &b, p, sizeof p);
    if (b.p) x->busy = gh_send(s->id, S_STATE, "PATCH", p, b.p) != NULL;
    gh_buf_free(&b);
    ghu_dirty(s);
}

static void state_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    item_t *x = s->x;
    bool open = !strcmp(gj_s(gj_root(s->doc[0]), "state"), "open");
    if (!gh_has_right(open ? _("cerrarlo") : _("reabrirlo"))) return;
    char p[GH_REPO_MAX + 60], t[200];
    gh_buf_t b = { 0 };
    state_body(s, &b, p, sizeof p);
    snprintf(t, sizeof t, open ? x->pr ? _("Cerrar el pull request #%d sin incorporarlo") : _("Cerrar el issue #%d") : _("Reabrir #%d"), number(s));
    if (b.p) ghu_ask_write(t, "PATCH", p, b.p, open, state_go, s);
    gh_buf_free(&b);
}

static void comment_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    if (gh_has_right(_("comentar"))) gh_open_compose(s, s->repo, number(s));
}

/* ---- how it looks ---- */

/* Who, when, and what they are to the project */
static void who(lv_obj_t *p, const gj_t *it, const char *when)
{
    lv_obj_t *r = ghu_row(p, lv_pct(100), 12);
    const char *u = gj_s(it, "user.login"), *as = gj_s(it, "author_association");
    char t[120], a[40], l[2] = { *u >= 'a' && *u <= 'z' ? (char)(*u - 32) : *u ? *u : '?', 0 };
    lv_obj_t *c = ghu_box(r, 40, 40);
    lv_obj_set_style_radius(c, 20, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(c, lv_color_hsv_to_rgb((uint16_t)(gh_hash(u) % 360), 55, 60), 0);
    lv_obj_center(ghu_label(c, l, aos_font_caption, AOS_C_TEXT));
    ghu_ago(a, sizeof a, gh_time_parse(gj_s(it, when)));
    const char *rol = !strcmp(as, "OWNER") ? _("dueño") : !strcmp(as, "MEMBER") || !strcmp(as, "COLLABORATOR") ? _("del proyecto") : "";
    snprintf(t, sizeof t, "%.60s%s%s", u, *rol ? "  \xC2\xB7  " : "", rol);
    lv_obj_set_flex_grow(ghu_dots(r, t, aos_font_caption, AOS_C_TEXT, 10), 1);
    ghu_label(r, a, aos_font_caption, AOS_C_DIM);
}

static void said(gh_scr_t *s, lv_obj_t *c, const gj_t *it, const char *when, const mdr_doc_t *md, const char *none)
{
    lv_obj_t *k = ghu_card(c);
    who(k, it, when);
    if (md && md->n) ghu_md(s, k, md, s->w - 36 - 36, "", false);
    else if (none) ghu_label(k, none, aos_font_caption, AOS_C_DIM);
}

static void tab_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    s->tab = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    s->scroll = 0;
    s->sel = -1;
    if (s->body) lv_obj_scroll_to_y(s->body, 0, LV_ANIM_OFF);
    tab_load(s);
    ghu_dirty(s);
}

static void file_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    int i = ghu_item_i(e);
    const gj_t *a = gj_root(s->doc[2]), *f = gj_first(a);
    while (f && i--) f = gj_next(a, f);
    if (!f) return;
    s->chosen = ghu_item_i(e);
    gh_open_diff(s, s->repo, f);
}

static void more_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    char t[60];
    snprintf(t, sizeof t, "/comments?per_page=50&page=%d", s->npg + 1);
    if (s->next && !gh_jobs_busy(s->id)) ask(s, S_COMMENTS + s->npg + 1, t, 0);
    ghu_dirty(s);
}

static void talk(gh_scr_t *s, lv_obj_t *c, const gj_t *d)
{
    item_t *x = s->x;
    said(s, c, d, "created_at", s->md[0], _("Sin descripción."));
    int i = 0;
    for (int p = 0; p < s->npg; p++) {
        const gj_t *a = gj_root(s->pg[p]);
        for (const gj_t *it = gj_first(a); it; it = gj_next(a, it), i++) said(s, c, it, "created_at", i < x->nmd ? x->md[i] : NULL, NULL);
    }
    if (x->cerr) ghu_wrap(c, ghu_err_text(x->cerr), aos_font_caption, AOS_C_ORANGE);
    else if (!s->npg && gj_i(d, "comments")) ghu_wait(s, c);
    if (s->next) lv_obj_center(ghu_label(ghu_item(s, c, 100000, more_cb), _("Traer más"), aos_font_small, AOS_C_ACCENT));
    if (gj_b(d, "locked")) ghu_wrap(c, _("La conversación está cerrada con llave: sólo comentan los del proyecto."), aos_font_caption, AOS_C_ORANGE);
    lv_obj_t *r = ghu_box(c, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_gap(r, 12, 0);
    lv_obj_set_style_pad_top(r, 8, 0);
    if (x->busy) {
        ghu_label(r, _("Mandando..."), aos_font_small, AOS_C_DIM);
        return;
    }
    bool open = !strcmp(gj_s(d, "state"), "open"), merged = *gj_s(d, "pull_request.merged_at");
    ghu_btn(r, AOS_SYM_PENCIL, _("Comentar"), AOS_C_CARD2, comment_cb, s);
    if (!merged) ghu_btn(r, open ? AOS_SYM_CHECK : AOS_SYM_RESTART, open ? _("Cerrar") : _("Reabrir"), AOS_C_CARD2, state_cb, s);
}

static void reviews(gh_scr_t *s, lv_obj_t *c)
{
    item_t *x = s->x;
    if (!s->doc[3]) {
        if (x->rerr) ghu_wrap(c, ghu_err_text(x->rerr), aos_font_small, AOS_C_ORANGE);
        else ghu_wait(s, c);
        return;
    }
    const gj_t *a = gj_root(s->doc[3]);
    int i = 0;
    for (const gj_t *it = gj_first(a); it; it = gj_next(a, it), i++) {
        const char *st = gj_s(it, "state");
        const char *w = !strcmp(st, "APPROVED") ? _("Lo aprobó") : !strcmp(st, "CHANGES_REQUESTED") ? _("Pidió cambios") :
                        !strcmp(st, "DISMISSED") ? _("Revisión descartada") : !strcmp(st, "PENDING") ? _("Sin mandar") : _("Comentó");
        lv_color_t k = !strcmp(st, "APPROVED") ? AOS_C_GREEN : !strcmp(st, "CHANGES_REQUESTED") ? AOS_C_RED : AOS_C_DIM;
        lv_obj_t *o = ghu_card(c);
        who(o, it, "submitted_at");
        ghu_label(o, w, aos_font_small, k);
        if (i < x->nrmd && x->rmd[i] && x->rmd[i]->n) ghu_md(s, o, x->rmd[i], s->w - 72, "", false);
    }
    if (!i) ghu_label(c, _("Nadie lo revisó todavía."), aos_font_small, AOS_C_DIM);
    a = x->lines ? gj_root(x->lines) : NULL;
    if (!gj_len(a)) return;
    ghu_label(c, _("Sobre el código"), aos_font_small, AOS_C_DIM);
    i = 0;
    for (const gj_t *it = gj_first(a); it; it = gj_next(a, it), i++) {
        lv_obj_t *o = ghu_card(c);
        char t[440];
        int l = (int)gj_i(it, "line");
        if (l) snprintf(t, sizeof t, _("%.390s, línea %d"), gj_s(it, "path"), l);
        else snprintf(t, sizeof t, "%.400s", gj_s(it, "path"));
        if (!gj_i(it, "in_reply_to_id") && !*gj_num(it, "in_reply_to_id")) {
            ghu_text(o, t, aos_font_caption, AOS_C_ACCENT);
            const char *h = gj_s(it, "diff_hunk");
            /* the last lines of the piece: those it speaks of */
            const char *e = h + strlen(h);
            for (int k = 0; e > h && k < 6; e--) if (e[-1] == '\n' && ++k == 6) break;
            gh_lines_t *d = *h ? gh_lines_diff(gh_strdup(e > h ? e : h), strlen(e > h ? e : h), gj_s(it, "path")) : NULL;
            if (d) ghv_new(o, d, true, &(ghv_opt_t){ .small = true, .inline_ = true, .w = s->w - 72 });
        }
        who(o, it, "created_at");
        if (i < x->nlmd && x->lmd[i]) ghu_md(s, o, x->lmd[i], s->w - 72, "", false);
    }
}

static void build(gh_scr_t *s)
{
    item_t *x = s->x;
    char t[300], n[24];
    snprintf(t, sizeof t, "#%d", number(s));
    lv_obj_t *r = ghu_bar(s, t, s->repo);
    (void)r;
    lv_obj_t *c = ghu_body(s, GHU_BAR);
    const gj_t *d = s->doc[0] ? gj_root(s->doc[0]) : NULL;
    if (!d) {
        if (s->err) ghu_error(s, c);
        else ghu_wait(s, c);
        return;
    }
    ghu_stale(s, c);
    ghu_text(c, gj_s(d, "title"), aos_font_body, AOS_C_TEXT);
    bool open = !strcmp(gj_s(d, "state"), "open"), merged = *gj_s(d, "pull_request.merged_at"), draft = gj_b(d, "draft");
    lv_obj_t *g = ghu_box(c, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(g, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_gap(g, 8, 0);
    ghu_tag(g, merged ? _("incorporado") : !open ? _("cerrado") : draft ? _("borrador") : _("abierto"),
            merged ? "8250DF" : !open ? x->pr ? "CF222E" : "8250DF" : draft ? "48484C" : "1F883D");
    const gj_t *k = gj_get(d, "labels");
    for (const gj_t *it = gj_first(k); it; it = gj_next(k, it)) ghu_tag(g, gj_s(it, "name"), gj_s(it, "color"));
    k = gj_get(d, "assignees");
    if (gj_len(k) || *gj_s(d, "milestone.title")) {
        gh_buf_t b = { 0 };
        for (const gj_t *it = gj_first(k); it; it = gj_next(k, it)) gh_buf_printf(&b, "%s%s", b.n ? ", " : "", gj_s(it, "login"));
        if (b.n) {
            snprintf(t, sizeof t, _("A cargo de %.200s"), b.p);
            ghu_text(c, t, aos_font_caption, AOS_C_DIM);
        }
        gh_buf_free(&b);
        if (*gj_s(d, "milestone.title")) {
            snprintf(t, sizeof t, _("Hito: %.200s"), gj_s(d, "milestone.title"));
            ghu_text(c, t, aos_font_caption, AOS_C_DIM);
        }
    }
    if (x->pr) {
        const gj_t *p = s->doc[1] ? gj_root(s->doc[1]) : NULL;
        if (p) {
            snprintf(t, sizeof t, _("De %.120s a %.120s"), gj_s(p, "head.label"), gj_s(p, "base.ref"));
            ghu_text(c, t, aos_font_caption, AOS_C_DIM);
            lv_obj_t *q = ghu_row(c, lv_pct(100), 14);
            snprintf(t, sizeof t, "+%d", (int)gj_i(p, "additions"));
            ghu_label(q, t, aos_font_caption, AOS_C_GREEN);
            snprintf(t, sizeof t, "-%d", (int)gj_i(p, "deletions"));
            ghu_label(q, t, aos_font_caption, AOS_C_RED);
            if (open && !strcmp(gj_s(p, "mergeable_state"), "dirty")) ghu_label(q, _("choca con la rama de destino"), aos_font_caption, AOS_C_ORANGE);
        }
        lv_obj_t *h = ghu_chips(c, lv_pct(100));
        lv_obj_set_user_data(ghu_chip(h, _("Conversación"), s->tab == T_TALK, tab_cb, s), (void *)(intptr_t)T_TALK);
        ghu_count(n, sizeof n, p ? (int)gj_i(p, "changed_files") : 0);
        snprintf(t, sizeof t, p ? _("Cambios (%s)") : _("Cambios"), n);
        lv_obj_set_user_data(ghu_chip(h, t, s->tab == T_FILES, tab_cb, s), (void *)(intptr_t)T_FILES);
        lv_obj_set_user_data(ghu_chip(h, _("Revisiones"), s->tab == T_REVIEWS, tab_cb, s), (void *)(intptr_t)T_REVIEWS);
    }
    if (s->tab == T_FILES) {
        if (s->doc[2]) gh_files_of(s, c, gj_root(s->doc[2]), s->w - 36, file_cb);
        else if (x->ferr) ghu_wrap(c, ghu_err_text(x->ferr), aos_font_small, AOS_C_ORANGE);
        else ghu_wait(s, c);
        if (s->doc[2] && x->fnext) ghu_wrap(c, _("Son los primeros 100: el resto se ve en la página de GitHub."), aos_font_caption, AOS_C_DIM);
    } else if (s->tab == T_REVIEWS) {
        reviews(s, c);
    } else {
        talk(s, c, d);
    }
    ghu_scroll_back(s);
}

static void close_(gh_scr_t *s)
{
    item_t *x = s->x;
    md_drop(&x->md, &x->nmd);
    md_drop(&x->rmd, &x->nrmd);
    md_drop(&x->lmd, &x->nlmd);
    gj_free(x->lines);
}

static bool key(gh_scr_t *s, uint32_t k, uint8_t mods)
{
    (void)mods;
    item_t *x = s->x;
    if (!x->pr || k < '1' || k > '3') return false;
    s->tab = (int)k - '1';
    s->scroll = 0;
    tab_load(s);
    ghu_dirty(s);
    return true;
}

static const gh_ops_t OPS = { .load = load, .build = build, .job = job, .close = close_, .key = key };

void gh_open_issue(gh_scr_t *from, const char *repo, int n)
{
    if (n <= 0) return;
    gh_scr_t *s = ghu_new(&OPS, repo);
    if (!s) return;
    s->x = gh_alloc(sizeof(item_t));
    if (!s->x) {
        gh_free(s);
        return;
    }
    snprintf(s->arg, sizeof s->arg, "%d", n);
    ghu_go(from, s);
}

/* ---- writing ------------------------------------------------------------------------------------------------ */

#define TEXT_MAX 60000              /* GitHub takes 65536 */

typedef struct {
    char *title, *text;             /* what is written, kept while the screen is made again */
    bool  busy, leave;
} comp_t;

static void keep_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    comp_t *x = s->x;
    lv_obj_t *ta = lv_event_get_target(e);
    char **p = lv_textarea_get_one_line(ta) ? &x->title : &x->text;
    gh_free(*p);
    *p = gh_strdup(lv_textarea_get_text(ta));
}

static bool request(gh_scr_t *s, char *path, size_t n, gh_buf_t *b)
{
    comp_t *x = s->x;
    if (number(s)) {
        snprintf(path, n, "/repos/%s/issues/%d/comments", s->repo, number(s));
        gh_buf_str(b, "{\"body\":");
    } else {
        snprintf(path, n, "/repos/%s/issues", s->repo);
        gh_buf_str(b, "{\"title\":");
        gh_buf_json(b, x->title ? x->title : "");
        gh_buf_str(b, ",\"body\":");
    }
    gh_buf_json(b, x->text ? x->text : "");
    gh_buf_str(b, "}");
    return b->p && !b->oom;
}

static void send_go(int k, void *ud)
{
    gh_scr_t *s = ud;
    comp_t *x = s->x;
    if (k != 0 || x->busy) return;
    char p[GH_REPO_MAX + 60];
    gh_buf_t b = { 0 };
    if (request(s, p, sizeof p, &b)) x->busy = gh_send(s->id, 0, "POST", p, b.p) != NULL;
    gh_buf_free(&b);
    ghu_dirty(s);
}

static bool blank(const char *t)
{
    return !t || !t[strspn(t, " \r\n\t")];
}

static void send_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    comp_t *x = s->x;
    if (x->busy) return;
    if (number(s) ? blank(x->text) : blank(x->title)) {
        aos_ui_toast(number(s) ? _("Falta escribir el comentario") : _("Falta el título"), 2000);
        return;
    }
    char p[GH_REPO_MAX + 60], t[GH_REPO_MAX + 80];
    gh_buf_t b = { 0 };
    if (number(s)) snprintf(t, sizeof t, _("Comentar en %s #%d"), s->repo, number(s));
    else snprintf(t, sizeof t, _("Abrir un issue en %s"), s->repo);
    if (request(s, p, sizeof p, &b)) ghu_ask_write(t, "POST", p, b.p, false, send_go, s);
    gh_buf_free(&b);
}

static void comp_job(gh_scr_t *s, gh_job_t *j)
{
    comp_t *x = s->x;
    x->busy = false;
    if (j->err) {
        gh_copy(s->why, sizeof s->why, j->why);
        s->err = j->err;
        ghu_dirty(s);
        return;
    }
    aos_ui_toast(number(s) ? _("Comentario mandado") : _("Issue abierto"), 2000);
    gh_scr_t *under = GU.n > 1 && ghu_top() == s ? GU.st[GU.n - 2] : NULL;
    int n = number(s) ? 0 : (int)gj_i(gj_root(j->doc), "number");
    x->leave = true;
    if (!under) return;
    if (under->op->load) under->op->load(under, GH_F_FRESH);
    if (n) gh_open_issue(under, under->repo, n);
    else ghu_pop();
}

static void leave_pick(int k, void *ud)
{
    if (k != 0) return;
    ((comp_t *)((gh_scr_t *)ud)->x)->leave = true;
    ghu_pop();
}

static bool comp_back(gh_scr_t *s)
{
    comp_t *x = s->x;
    if (x->leave || (blank(x->text) && blank(x->title))) return false;
    ghu_ask(NULL, x->busy ? _("Se está mandando. Si salís ahora no vas a ver si llegó.") : _("Lo que escribiste no se mandó y se pierde."), _("Salir igual"), true, leave_pick, s);
    return true;
}

static void comp_build(gh_scr_t *s)
{
    comp_t *x = s->x;
    lv_obj_t *r = ghu_bar(s, number(s) ? _("Comentar") : _("Issue nuevo"), s->repo);
    if (!x->busy) ghu_icon(r, AOS_SYM_SEND, AOS_C_ACCENT, send_cb, s);
    lv_obj_t *c = ghu_body(s, GHU_BAR);
    if (s->err) {
        char t[260];
        snprintf(t, sizeof t, "%s %.160s", ghu_err_text(s->err), s->why);
        ghu_text(c, t, aos_font_small, AOS_C_ORANGE);
    }
    if (!number(s)) {
        lv_obj_t *t = ghu_field(c, _("Título"), x->title, true);
        lv_textarea_set_max_length(t, 250);
        lv_obj_add_event_cb(t, keep_cb, LV_EVENT_VALUE_CHANGED, s);
    }
    lv_obj_t *t = ghu_field(c, number(s) ? _("El comentario, en Markdown") : _("Qué pasa, en Markdown"), x->text, false);
    lv_obj_set_height(t, GU.land ? 260 : 520);
    lv_textarea_set_max_length(t, TEXT_MAX);
    lv_obj_add_event_cb(t, keep_cb, LV_EVENT_VALUE_CHANGED, s);
    if (x->busy) ghu_label(c, _("Mandando..."), aos_font_small, AOS_C_DIM);
    else ghu_btn(c, AOS_SYM_SEND, _("Mandar"), AOS_C_ACCENT, send_cb, s);
    ghu_wrap(c, _("Antes de mandarlo se muestra qué sale y a dónde."), aos_font_caption, AOS_C_DIM);
    ghu_kb_attach(s->page, c);
}

static void comp_close(gh_scr_t *s)
{
    comp_t *x = s->x;
    gh_free(x->title);
    gh_free(x->text);
}

static const gh_ops_t COMPOSE = { .build = comp_build, .job = comp_job, .back = comp_back, .close = comp_close };

void gh_open_compose(gh_scr_t *from, const char *repo, int n)
{
    gh_scr_t *s = ghu_new(&COMPOSE, repo);
    if (!s) return;
    s->x = gh_alloc(sizeof(comp_t));
    if (!s->x) {
        gh_free(s);
        return;
    }
    snprintf(s->arg, sizeof s->arg, "%d", n);
    ghu_go(from, s);
}
