/*
 * P4OS - GitHub client: a repository (what it is, where its parts are, its
 * README), a file of it, and a commit or a file's changes.
 */
#include "gh_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <strings.h>

static bool s_small = true;         /* the size of the code's letters, for all the files */

/* ---- the repository -------------------------------------------------------------------------------- */

typedef struct {
    gh_err_t readme_err;
    bool     has_readme;
} repo_t;

static void readme(gh_scr_t *s, int flags)
{
    gh_buf_t b = { 0 };
    gh_buf_printf(&b, "/repos/%s/readme", s->repo);
    if (s->ref[0]) {
        gh_buf_str(&b, "?ref=");
        gh_buf_url(&b, s->ref, false);
    }
    if (b.p) gh_ask(s->id, 1, GH_J_TEXT, b.p, flags | GH_F_RAW);
    gh_buf_free(&b);
}

static void repo_load(gh_scr_t *s, int flags)
{
    char p[GH_REPO_MAX + 10];
    snprintf(p, sizeof p, "/repos/%s", s->repo);
    gh_ask(s->id, 0, GH_J_GET, p, flags);
    readme(s, flags);
}

static void repo_job(gh_scr_t *s, gh_job_t *j)
{
    repo_t *r = s->x;
    ghu_dirty(s);
    if (j->slot == 1) {
        r->readme_err = j->err;
        if (!j->text) return;
        mdr_free(s->md[0]);
        s->md[0] = ghu_md_read(j->text);
        r->has_readme = s->md[0] != NULL;
        r->readme_err = GH_E_NONE;
        return;
    }
    ghu_took(s, j);
    if (!j->doc) return;
    gj_free(s->doc[0]);
    s->doc[0] = j->doc;
    j->doc = NULL;
    /* as GitHub writes it, and with its new name if it moved */
    const char *n = gj_s(gj_root(s->doc[0]), "full_name");
    char k[GH_REPO_MAX];
    if (gh_repo_parse(n, k)) gh_copy(s->repo, sizeof s->repo, k);
    gh_recent_add(s->repo);
}

static void star_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    bool on = gh_fav_find(s->repo) < 0;
    if (!gh_fav_set(s->repo, on)) aos_ui_toast(_("No entran más favoritos"), 2000);
    else aos_ui_toast(on ? _("En favoritos, sólo en esta placa") : _("Fuera de favoritos"), 1600);
    ghu_dirty(s);
}

static void qr_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    char u[GH_REPO_MAX + 30];
    snprintf(u, sizeof u, "https://github.com/%s", s->repo);
    ghu_qr(u);
}

static void part_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    int k = ghu_item_i(e);
    s->chosen = k;
    gh_open_list(s, k, s->repo, k == GH_LS_FILES || k == GH_LS_COMMITS ? s->ref : "", "");
}

static void home_page_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    const char *u = gj_s(gj_root(s->doc[0]), "homepage");
    if (*u) ghu_link(s, u);
}

static void fact(lv_obj_t *p, const char *glyph, const char *t)
{
    lv_obj_t *r = ghu_row(p, LV_SIZE_CONTENT, 6);
    if (glyph) ghu_label(r, glyph, &aos_sym_28, AOS_C_DIM);
    ghu_label(r, t, aos_font_caption, lv_color_hex(0xC8C8CE));
}

static void repo_build(gh_scr_t *s)
{
    repo_t *x = s->x;
    const char *slash = strchr(s->repo, '/');
    char owner[60];
    gh_ncopy(owner, sizeof owner, s->repo, slash ? (size_t)(slash - s->repo) : 0);
    lv_obj_t *r = ghu_bar(s, slash ? slash + 1 : s->repo, owner);
    ghu_icon(r, gh_fav_find(s->repo) >= 0 ? AOS_SYM_STAR : AOS_SYM_STAR_OUTLINE, AOS_C_YELLOW, star_cb, s);
    ghu_icon(r, AOS_SYM_WEB, AOS_C_ACCENT, qr_cb, s);
    lv_obj_t *c = ghu_body(s, GHU_BAR);
    const gj_t *d = s->doc[0] ? gj_root(s->doc[0]) : NULL;
    if (!d) {
        if (gh_jobs_busy(s->id) && !s->err) ghu_wait(s, c);
        else ghu_error(s, c);
        return;
    }
    ghu_stale(s, c);
    char t[200], n[24];
    if (*gj_s(d, "description")) ghu_text(c, gj_s(d, "description"), aos_font_small, AOS_C_TEXT);
    lv_obj_t *f = ghu_box(c, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(f, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(f, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_column(f, 22, 0);
    lv_obj_set_style_pad_row(f, 6, 0);
    if (gj_b(d, "private")) fact(f, AOS_SYM_LOCK, _("privado"));
    ghu_count(n, sizeof n, (int)gj_i(d, "stargazers_count"));
    fact(f, AOS_SYM_STAR_OUTLINE, n);
    ghu_count(n, sizeof n, (int)gj_i(d, "forks_count"));
    snprintf(t, sizeof t, _("%s copias"), n);
    fact(f, NULL, t);
    char safe[80];
    if (*gj_s(d, "language")) {
        aos_text_safe(safe, sizeof safe, gj_s(d, "language"));
        fact(f, NULL, safe);
    }
    if (*gj_s(d, "license.spdx_id")) {
        aos_text_safe(safe, sizeof safe, gj_s(d, "license.spdx_id"));
        fact(f, NULL, safe);
    }
    ghu_ago(n, sizeof n, gh_time_parse(gj_s(d, "pushed_at")));
    fact(f, AOS_SYM_CLOCK_OUTLINE, n);
    if (gj_b(d, "archived")) ghu_wrap(c, _("Archivado por su dueño: ya no recibe cambios."), aos_font_caption, AOS_C_ORANGE);
    if (gh_istarts(gj_s(d, "homepage"), "http")) {
        lv_obj_t *h = ghu_text(c, gj_s(d, "homepage"), aos_font_caption, AOS_C_ACCENT);
        lv_obj_add_flag(h, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(h, 10);
        lv_obj_add_event_cb(h, home_page_cb, LV_EVENT_CLICKED, s);
    }
    const gj_t *tp = gj_get(d, "topics");
    if (gj_len(tp)) {
        lv_obj_t *g = ghu_box(c, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(g, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_gap(g, 8, 0);
        int k = 0;
        for (const gj_t *it = gj_first(tp); it && k < 12; it = gj_next(tp, it), k++) ghu_tag(g, gj_s(it, NULL), "173A5E");
    }

    /* its parts */
    static const struct { int k; const char *g, *t; } P[] = {
        { GH_LS_FILES, AOS_SYM_FOLDER, N_("Archivos") }, { GH_LS_COMMITS, AOS_SYM_CLOCK_OUTLINE, N_("Commits") },
        { GH_LS_ISSUES, AOS_SYM_CIRCLE_DOUBLE, N_("Issues") }, { GH_LS_PULLS, AOS_SYM_SWAP_HORIZONTAL, N_("Pull requests") },
        { GH_LS_RUNS, AOS_SYM_PLAY, N_("Actions") }, { GH_LS_RELEASES, AOS_SYM_PACKAGE_VARIANT, N_("Releases") },
    };
    lv_obj_t *g = ghu_box(c, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(g, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_gap(g, 12, 0);
    int cols = s->w >= 760 ? 3 : 2;
    int32_t tw = (s->w - 36 - 12 * (cols - 1)) / cols;
    for (size_t i = 0; i < sizeof P / sizeof P[0]; i++) {
        lv_obj_t *o = ghu_item(s, g, P[i].k, part_cb);
        lv_obj_set_size(o, tw, 84);
        lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(o, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(o, 14, 0);
        ghu_label(o, P[i].g, &aos_sym_28, AOS_C_ACCENT);
        lv_obj_set_flex_grow(ghu_dots(o, _(P[i].t), tw < 240 ? aos_font_caption : aos_font_small, AOS_C_TEXT, 10), 1);
    }

    /* and its README */
    if (s->md[0]) {
        lv_obj_t *l = ghu_box(c, lv_pct(100), 2);
        lv_obj_set_style_bg_color(l, AOS_C_CARD2, 0);
        lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
        lv_obj_set_style_margin_ver(l, 8, 0);
        ghu_md(s, c, s->md[0], s->w - 36, "", true);
    } else if (x->readme_err == GH_E_NOTFOUND) {
        ghu_wrap(c, _("No tiene README."), aos_font_caption, AOS_C_DIM);
    } else if (x->readme_err) {
        ghu_wrap(c, ghu_err_text(x->readme_err), aos_font_caption, AOS_C_ORANGE);
    } else {
        ghu_wait(s, c);
    }
    ghu_scroll_back(s);
}

static const gh_ops_t REPO = { .load = repo_load, .build = repo_build, .job = repo_job };

void gh_open_repo(gh_scr_t *from, const char *repo)
{
    gh_scr_t *s = ghu_new(&REPO, repo);
    if (!s) return;
    s->x = gh_alloc(sizeof(repo_t));
    ghu_go(from, s);
}

/* ---- a file ------------------------------------------------------------------------------------------- */

typedef struct {
    uint32_t size;
    bool     binary, image;
} file_t;

static bool ends(const char *s, const char *const *e)
{
    size_t n = strlen(s);
    for (; *e; e++) {
        size_t k = strlen(*e);
        if (n >= k && !strcasecmp(s + n - k, *e)) return true;
    }
    return false;
}

static void file_load(gh_scr_t *s, int flags)
{
    file_t *f = s->x;
    if (f->image) return;               /* the view asks for it */
    gh_buf_t b = { 0 };
    if (gh_has_token()) {
        gh_buf_printf(&b, "/repos/%s/contents/", s->repo);
        gh_buf_url(&b, s->arg, true);
        if (s->ref[0]) {
            gh_buf_str(&b, "?ref=");
            gh_buf_url(&b, s->ref, false);
        }
    } else {
        /* the raw files' host does not count against the hour */
        gh_buf_printf(&b, "%s/%s/", gh_raw_base(), s->repo);
        gh_buf_url(&b, s->ref[0] ? s->ref : "HEAD", true);
        gh_buf_str(&b, "/");
        gh_buf_url(&b, s->arg, true);
    }
    if (b.p && !b.oom) gh_ask(s->id, 0, GH_J_TEXT, b.p, flags | GH_F_RAW);
    gh_buf_free(&b);
}

static void file_job(gh_scr_t *s, gh_job_t *j)
{
    file_t *f = s->x;
    ghu_took(s, j);
    ghu_dirty(s);
    if (!j->text) return;
    static const char *const MD[] = { ".md", ".markdown", ".mdown", NULL };
    f->size = (uint32_t)j->len;
    f->binary = memchr(j->text, 0, j->len < 8000 ? j->len : 8000) != NULL;
    gh_lines_free(s->lines);
    s->lines = NULL;
    mdr_free(s->md[0]);
    s->md[0] = NULL;
    if (f->binary) return;
    if (ends(s->arg, MD)) s->md[0] = ghu_md_read(j->text);
    s->lines = gh_lines_code(j->text, j->len, s->arg);
    j->text = NULL;
    if (!s->lines) s->err = GH_E_MEM;
}

static void face_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    s->tab = !s->tab;
    s->scroll = s->sx = 0;
    if (s->body) lv_obj_scroll_to_y(s->body, 0, LV_ANIM_OFF);
    if (s->code) lv_obj_scroll_to(s->code, 0, 0, LV_ANIM_OFF);
    ghu_dirty(s);
}

static void size_cb(lv_event_t *e)
{
    s_small = !s_small;
    ghu_dirty(ghu_ev(e));
}

static void hist_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    gh_open_list(s, GH_LS_COMMITS, s->repo, s->ref, s->arg);
}

static void code_in(gh_scr_t *s, int32_t y, bool numbers)
{
    s->code = ghv_new(s->page, s->lines, false, &(ghv_opt_t){ .numbers = numbers, .small = s_small, .w = s->w, .h = s->h - y, .sx = s->sx, .sy = s->scroll });
    if (s->code) lv_obj_set_pos(s->code, 0, y);
}

static void file_build(gh_scr_t *s)
{
    file_t *f = s->x;
    const char *b = strrchr(s->arg, '/');
    char sub[GH_REPO_MAX + 420], z[24];
    ghu_size(z, sizeof z, f->size);
    if (s->lines) snprintf(sub, sizeof sub, _("%s  \xC2\xB7  %s  \xC2\xB7  %d líneas"), s->repo, z, s->lines->n);
    else snprintf(sub, sizeof sub, "%s", s->repo);
    lv_obj_t *r = ghu_bar(s, b ? b + 1 : s->arg, sub);
    if (s->md[0] && s->lines) ghu_icon(r, s->tab ? AOS_SYM_FILE_DOCUMENT_OUTLINE : AOS_SYM_FILE_CODE_OUTLINE, AOS_C_ACCENT, face_cb, s);
    if (s->lines && (!s->md[0] || s->tab)) ghu_icon(r, AOS_SYM_FORMAT_SIZE, AOS_C_ACCENT, size_cb, s);
    ghu_icon(r, AOS_SYM_CLOCK_OUTLINE, AOS_C_ACCENT, hist_cb, s);
    if (s->lines && (!s->md[0] || s->tab)) {
        code_in(s, GHU_BAR, true);
        return;
    }
    lv_obj_t *c = ghu_body(s, GHU_BAR);
    char dir[400];
    gh_ncopy(dir, sizeof dir, s->arg, b ? (size_t)(b - s->arg) : 0);
    if (s->md[0]) {
        ghu_stale(s, c);
        ghu_md(s, c, s->md[0], s->w - 36, dir, true);
        ghu_scroll_back(s);
    } else if (f->binary) {
        lv_obj_t *k = ghu_card(c);
        char t[200];
        ghu_wrap(k, _("No es texto"), aos_font_body, AOS_C_TEXT);
        snprintf(t, sizeof t, _("Es un archivo binario de %s: acá no hay cómo mostrarlo."), z);
        ghu_wrap(k, t, aos_font_small, AOS_C_DIM);
    } else if (s->err) {
        ghu_error(s, c);
    } else {
        ghu_wait(s, c);
    }
}

static const gh_ops_t FILE_ = { .load = file_load, .build = file_build, .job = file_job };

void gh_open_file(gh_scr_t *from, const char *repo, const char *ref, const char *path, uint32_t size)
{
    static const char *const IMG[] = { ".png", ".jpg", ".jpeg", ".bmp", NULL };
    gh_scr_t *s = ghu_new(&FILE_, repo);
    if (!s) return;
    file_t *f = s->x = gh_alloc(sizeof *f);
    if (!f) {
        gh_free(s);
        return;
    }
    gh_copy(s->ref, sizeof s->ref, ref);
    gh_copy(s->arg, sizeof s->arg, path);
    f->size = size;
    f->image = ends(path, IMG);
    if (f->image) {
        const char *b = strrchr(path, '/');
        char m[460];
        snprintf(m, sizeof m, "![%.40s](<%.400s>)", b ? b + 1 : path, b ? b + 1 : path);
        s->md[0] = ghu_md_read(m);
    }
    ghu_go(from, s);
}

/* ---- the files that changed: of a commit, of a pull request -------------------------------------------- */

void gh_files_of(gh_scr_t *s, lv_obj_t *p, const gj_t *files, int32_t w, lv_event_cb_t cb)
{
    (void)w;
    int i = 0;
    for (const gj_t *f = gj_first(files); f; f = gj_next(files, f), i++) {
        lv_obj_t *o = ghu_item(s, p, i, cb);
        lv_obj_set_flex_flow(o, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(o, 4, 0);
        const char *st = gj_s(f, "status");
        lv_color_t c = !strcmp(st, "added") ? AOS_C_GREEN : !strcmp(st, "removed") ? AOS_C_RED : AOS_C_TEXT;
        ghu_text(o, gj_s(f, "filename"), aos_font_small, c);
        lv_obj_t *r = ghu_row(o, lv_pct(100), 14);
        char t[24];
        int add = (int)gj_i(f, "additions"), del = (int)gj_i(f, "deletions");
        snprintf(t, sizeof t, "+%d", add);
        if (add) ghu_label(r, t, aos_font_caption, AOS_C_GREEN);
        snprintf(t, sizeof t, "-%d", del);
        if (del) ghu_label(r, t, aos_font_caption, AOS_C_RED);
        if (!strcmp(st, "renamed")) {
            char m[420];
            snprintf(m, sizeof m, _("antes %.390s"), gj_s(f, "previous_filename"));
            lv_obj_set_flex_grow(ghu_dots(r, m, aos_font_caption, AOS_C_DIM, 10), 1);
        } else if (!strcmp(st, "added")) {
            ghu_label(r, _("nuevo"), aos_font_caption, AOS_C_DIM);
        } else if (!strcmp(st, "removed")) {
            ghu_label(r, _("borrado"), aos_font_caption, AOS_C_DIM);
        } else if (!*gj_s(f, "patch")) {
            ghu_label(r, _("sin texto que comparar"), aos_font_caption, AOS_C_DIM);
        }
    }
}

/* ---- a commit --------------------------------------------------------------------------------------------- */

static void commit_load(gh_scr_t *s, int flags)
{
    char p[GH_REPO_MAX + 160];
    snprintf(p, sizeof p, "/repos/%s/commits/%.100s", s->repo, s->arg);
    gh_ask(s->id, 0, GH_J_GET, p, flags);
}

static void commit_job(gh_scr_t *s, gh_job_t *j)
{
    ghu_took(s, j);
    ghu_dirty(s);
    if (!j->doc) return;
    gj_free(s->doc[0]);
    s->doc[0] = j->doc;
    j->doc = NULL;
    /* its message as it is: people write lists and addresses in it */
    const char *m = gj_s(gj_root(s->doc[0]), "commit.message"), *b = strchr(m, '\n');
    mdr_free(s->md[0]);
    s->md[0] = b && b[strspn(b, "\r\n ")] ? ghu_md_read(b) : NULL;
}

static void changed_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    int i = ghu_item_i(e);
    const gj_t *a = gj_get(gj_root(s->doc[0]), "files"), *f = gj_first(a);
    while (f && i--) f = gj_next(a, f);
    if (!f) return;
    s->chosen = ghu_item_i(e);
    gh_open_diff(s, s->repo, f);
}

static void parent_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    const gj_t *p = gj_first(gj_get(gj_root(s->doc[0]), "parents"));
    if (p) gh_open_commit(s, s->repo, gj_s(p, "sha"));
}

static void commit_build(gh_scr_t *s)
{
    char t[300], a[40];
    snprintf(t, sizeof t, "%.10s", s->arg);
    ghu_bar(s, t, s->repo);
    lv_obj_t *c = ghu_body(s, GHU_BAR);
    const gj_t *d = s->doc[0] ? gj_root(s->doc[0]) : NULL;
    if (!d) {
        if (s->err) ghu_error(s, c);
        else ghu_wait(s, c);
        return;
    }
    ghu_stale(s, c);
    const char *m = gj_s(d, "commit.message");
    char head[400];
    gh_ncopy(head, sizeof head, m, strcspn(m, "\r\n"));
    ghu_text(c, head, aos_font_body, AOS_C_TEXT);
    if (s->md[0]) ghu_md(s, c, s->md[0], s->w - 36, "", false);
    ghu_ago(a, sizeof a, gh_time_parse(gj_s(d, "commit.committer.date")));
    const char *u = gj_s(d, "author.login");
    snprintf(t, sizeof t, "%.60s  \xC2\xB7  %s", *u ? u : gj_s(d, "commit.author.name"), a);
    ghu_text(c, t, aos_font_caption, AOS_C_DIM);
    const gj_t *fs = gj_get(d, "files");
    int n = (int)gj_len(fs);
    lv_obj_t *r = ghu_row(c, lv_pct(100), 14);
    snprintf(t, sizeof t, n == 1 ? _("%d archivo") : _("%d archivos"), n);
    ghu_label(r, t, aos_font_small, AOS_C_TEXT);
    snprintf(t, sizeof t, "+%d", (int)gj_i(d, "stats.additions"));
    ghu_label(r, t, aos_font_small, AOS_C_GREEN);
    snprintf(t, sizeof t, "-%d", (int)gj_i(d, "stats.deletions"));
    ghu_label(r, t, aos_font_small, AOS_C_RED);
    if (gj_len(gj_get(d, "parents"))) ghu_chip(r, _("El anterior"), false, parent_cb, s);
    gh_files_of(s, c, fs, s->w - 36, changed_cb);
    if (n >= 300) ghu_wrap(c, _("GitHub manda hasta 300 archivos por vez: puede haber más."), aos_font_caption, AOS_C_DIM);
    ghu_scroll_back(s);
}

static const gh_ops_t COMMIT = { .load = commit_load, .build = commit_build, .job = commit_job };

void gh_open_commit(gh_scr_t *from, const char *repo, const char *sha)
{
    gh_scr_t *s = ghu_new(&COMMIT, repo);
    if (!s) return;
    gh_copy(s->arg, sizeof s->arg, sha);
    ghu_go(from, s);
}

/* ---- one file's changes ------------------------------------------------------------------------------------ */

static void jump(gh_scr_t *s, int dir)
{
    if (!s->code) return;
    int at = ghv_top(s->code) + (int)(lv_obj_get_height(s->code) / 3 / ghv_line_h(s->code)), k = -1;
    if (dir > 0) {
        k = gh_lines_find(s->lines, at + 1, GH_LN_HUNK);
    } else {
        for (int i = gh_lines_find(s->lines, 0, GH_LN_HUNK); i >= 0 && i < at; i = gh_lines_find(s->lines, i + 1, GH_LN_HUNK)) k = i;
    }
    if (k >= 0) ghv_goto(s->code, k, true);
}

static void next_cb(lv_event_t *e) { jump(ghu_ev(e), 1); }
static void prev_cb(lv_event_t *e) { jump(ghu_ev(e), -1); }

static void diff_build(gh_scr_t *s)
{
    const char *b = strrchr(s->arg, '/');
    lv_obj_t *r = ghu_bar(s, b ? b + 1 : s->arg, s->arg);
    if (!s->lines) {
        lv_obj_t *c = ghu_body(s, GHU_BAR);
        ghu_wrap(ghu_card(c), _("GitHub no manda el detalle de este archivo: es binario, sólo cambió de nombre, o el cambio es demasiado grande."), aos_font_small, AOS_C_TEXT);
        return;
    }
    if (gh_lines_find(s->lines, gh_lines_find(s->lines, 0, GH_LN_HUNK) + 1, GH_LN_HUNK) >= 0) {
        ghu_icon(r, AOS_SYM_CHEVRON_UP, AOS_C_ACCENT, prev_cb, s);
        ghu_icon(r, AOS_SYM_CHEVRON_DOWN, AOS_C_ACCENT, next_cb, s);
    }
    ghu_icon(r, AOS_SYM_FORMAT_SIZE, AOS_C_ACCENT, size_cb, s);
    code_in(s, GHU_BAR, true);
}

static bool diff_key(gh_scr_t *s, uint32_t k, uint8_t mods)
{
    (void)mods;
    if (k != 'n' && k != 'p') return false;
    jump(s, k == 'n' ? 1 : -1);
    return true;
}

static const gh_ops_t DIFF = { .build = diff_build, .key = diff_key };

void gh_open_diff(gh_scr_t *from, const char *repo, const gj_t *file)
{
    gh_scr_t *s = ghu_new(&DIFF, repo);
    if (!s) return;
    gh_copy(s->arg, sizeof s->arg, gj_s(file, "filename"));
    const char *p = gj_s(file, "patch");
    if (*p) s->lines = gh_lines_diff(gh_strdup(p), strlen(p), s->arg);
    ghu_go(from, s);
}
