/*
 * P4OS - GitHub client: every list there is. They differ in the address
 * they ask for, the filters over them and what a row looks like; the pages,
 * the errors and the way back are the same for all.
 */
#include "gh_ui.h"

#include <stdio.h>
#include <stdlib.h>

#define PER_PAGE  30
#define PER_REL   3             /* a release brings all its files, hundreds in some repositories */
#define PAGES_MAX 20
#define REL_PAGES 100

typedef struct {
    char q[200];                /* a SEARCH's words */
    char label[80];             /* ISSUES: only with this one */
    char names[24][60];         /* the labels seen in what came, to choose from */
    int  nnames;
    int  acting;                /* NOTIFS: the row a write is for, -1 all of them */
    int  per, page;             /* how many it asks for at a time, and the last page that came of those */
} list_t;

static const gh_ops_t OPS;

static const gj_t *items_of(const gh_scr_t *s, int page)
{
    const gj_t *r = gj_root(s->pg[page]);
    if (s->kind == GH_LS_SEARCH) return gj_get(r, "items");
    if (s->kind == GH_LS_RUNS) return gj_get(r, "workflow_runs");
    return r;
}

static const gj_t *item_at(const gh_scr_t *s, int i)
{
    for (int p = 0; p < s->npg; p++) {
        const gj_t *a = items_of(s, p);
        for (const gj_t *it = gj_first(a); it; it = gj_next(a, it)) if (i-- == 0) return it;
    }
    return NULL;
}

/* ---- what it asks for ---- */

static void address(gh_scr_t *s, int page, gh_buf_t *b)
{
    static const char *const ST[] = { "open", "closed", "all" };
    static const char *const RS[] = { "", "failure", "in_progress", "success" };
    list_t *l = s->x;
    switch (s->kind) {
    case GH_LS_SEARCH:
        gh_buf_str(b, "/search/repositories?q=");
        gh_buf_url(b, l->q, false);
        gh_buf_str(b, "&");
        break;
    case GH_LS_MINE: gh_buf_str(b, "/user/repos?sort=pushed&"); break;
    case GH_LS_NOTIFS: gh_buf_printf(b, "/notifications?%s", s->filter ? "all=true&" : ""); break;
    case GH_LS_FILES:
        gh_buf_printf(b, "/repos/%s/contents/", s->repo);
        gh_buf_url(b, s->arg, true);
        gh_buf_str(b, "?");
        if (s->ref[0]) {
            gh_buf_str(b, "ref=");
            gh_buf_url(b, s->ref, false);
        }
        return;                                 /* it comes whole: a thousand at most */
    case GH_LS_COMMITS:
        gh_buf_printf(b, "/repos/%s/commits?", s->repo);
        if (s->ref[0]) {
            gh_buf_str(b, "sha=");
            gh_buf_url(b, s->ref, false);
            gh_buf_str(b, "&");
        }
        if (s->arg[0]) {
            gh_buf_str(b, "path=");
            gh_buf_url(b, s->arg, false);
            gh_buf_str(b, "&");
        }
        break;
    case GH_LS_ISSUES:
        gh_buf_printf(b, "/repos/%s/issues?state=%s&", s->repo, ST[s->filter % 3]);
        if (l->label[0]) {
            gh_buf_str(b, "labels=");
            gh_buf_url(b, l->label, false);
            gh_buf_str(b, "&");
        }
        break;
    case GH_LS_PULLS: gh_buf_printf(b, "/repos/%s/pulls?state=%s&", s->repo, ST[s->filter % 3]); break;
    case GH_LS_RUNS:
        gh_buf_printf(b, "/repos/%s/actions/runs?", s->repo);
        if (s->filter) gh_buf_printf(b, "status=%s&", RS[s->filter % 4]);
        break;
    case GH_LS_RELEASES: gh_buf_printf(b, "/repos/%s/releases?", s->repo); break;
    case GH_LS_BRANCHES: gh_buf_printf(b, "/repos/%s/branches?", s->repo); break;
    }
    gh_buf_printf(b, "per_page=%d&page=%d", l->per, page);
}

static void ask(gh_scr_t *s, int page, int flags)
{
    gh_buf_t b = { 0 };
    address(s, page, &b);
    if (s->kind == GH_LS_RELEASES && ((list_t *)s->x)->per > 1) flags |= GH_F_SMALL;
    if (b.p && !b.oom) gh_ask(s->id, page, GH_J_GET, b.p, flags);
    gh_buf_free(&b);
}

static void drop_pages(gh_scr_t *s)
{
    for (int i = 0; i < s->npg; i++) gj_free(s->pg[i]);
    s->npg = 0;
    s->next = 0;
    ((list_t *)s->x)->page = 0;
}

static void load(gh_scr_t *s, int flags)
{
    if (s->kind == GH_LS_RUNS) flags |= GH_F_FRESH;         /* they change by the minute */
    if (s->kind == GH_LS_NOTIFS) flags |= GH_F_LIVE;
    ask(s, 1, flags);
}

/* Again from the start, with other filters */
static void anew(gh_scr_t *s)
{
    gh_jobs_drop(s->id);
    drop_pages(s);
    s->err = GH_E_NONE;
    s->stale = false;
    s->scroll = 0;
    s->sel = s->chosen = -1;
    load(s, 0);
    ghu_dirty(s);
}

static void note_labels(gh_scr_t *s, const gj_t *a)
{
    list_t *l = s->x;
    for (const gj_t *it = gj_first(a); it; it = gj_next(a, it)) {
        const gj_t *k = gj_get(it, "labels");
        for (const gj_t *x = gj_first(k); x; x = gj_next(k, x)) {
            const char *n = gj_s(x, "name");
            int i = 0;
            while (i < l->nnames && strcmp(l->names[i], n)) i++;
            if (i == l->nnames && i < (int)(sizeof l->names / sizeof l->names[0]) && *n && strlen(n) < sizeof l->names[0])
                gh_copy(l->names[l->nnames++], sizeof l->names[0], n);
        }
    }
}

/* What a row shows of each release: the list of its files is most of a
 * megabyte, and only how many they are is wanted here */
static gj_doc_t *slim(const gj_t *a)
{
    static const char *const S[] = { "tag_name", "name", "published_at" }, *const B[] = { "prerelease", "draft" };
    gh_buf_t b = { 0 };
    gh_buf_str(&b, "[");
    for (const gj_t *it = gj_first(a); it; it = gj_next(a, it)) {
        gh_buf_str(&b, it == gj_first(a) ? "{" : ",{");
        for (int i = 0; i < 3; i++) {
            gh_buf_printf(&b, "\"%s\":", S[i]);
            gh_buf_json(&b, gj_s(it, S[i]));
            gh_buf_str(&b, ",");
        }
        for (int i = 0; i < 2; i++) gh_buf_printf(&b, "\"%s\":%s,", B[i], gj_b(it, B[i]) ? "true" : "false");
        gh_buf_printf(&b, "\"files\":%u}", (unsigned)gj_len(gj_get(it, "assets")));
    }
    gh_buf_str(&b, "]");
    size_t n = b.n;
    bool ok = !b.oom;
    char *t = gh_buf_take(&b);
    if (ok && t) return gj_parse(t, n);
    gh_free(t);
    return NULL;
}

static void job(gh_scr_t *s, gh_job_t *j)
{
    list_t *l = s->x;
    if (j->kind == GH_J_WRITE) {
        if (j->err) aos_ui_toast(ghu_err_text(j->err), 3000);
        else anew(s);
        l->acting = -1;
        return;
    }
    int page = j->slot;
    if (s->kind == GH_LS_RELEASES && l->per > 1 && (j->err == GH_E_BIG || j->err == GH_E_MEM)) {
        /* they do not fit together: from the same one on, one at a time */
        page = (page - 1) * l->per + 1;
        l->per = 1;
        l->page = page - 1;
        ask(s, page, 0);
        return;
    }
    ghu_took(s, j);
    ghu_dirty(s);
    if (!j->doc) return;
    if (page == 1) drop_pages(s);
    else if (page != l->page + 1) return;
    l->page = page;
    gj_doc_t **v = gh_realloc(s->pg, (size_t)(s->npg + 1) * sizeof *v);
    if (!v) return;
    s->pg = v;
    gj_doc_t *d = s->kind == GH_LS_RELEASES ? slim(gj_root(j->doc)) : NULL;
    s->pg[s->npg++] = d ? d : j->doc;
    if (!d) j->doc = NULL;                      /* else it goes with the job */
    s->next = j->next;
    if (s->kind == GH_LS_ISSUES) note_labels(s, items_of(s, s->npg - 1));
}

/* ---- the rows ---- */

static lv_obj_t *two(lv_obj_t *o)
{
    lv_obj_t *m = ghu_box(o, 10, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(m, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(m, 4, 0);
    lv_obj_set_flex_grow(m, 1);
    return m;
}

static lv_obj_t *tags(lv_obj_t *p, const gj_t *it)
{
    const gj_t *k = gj_get(it, "labels");
    if (!gj_len(k)) return NULL;
    lv_obj_t *r = ghu_box(p, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_gap(r, 8, 0);
    int n = 0;
    for (const gj_t *x = gj_first(k); x && n < 6; x = gj_next(k, x), n++) ghu_tag(r, gj_s(x, "name"), gj_s(x, "color"));
    return r;
}

static void row(gh_scr_t *s, lv_obj_t *p, int i, const gj_t *it, lv_event_cb_t cb)
{
    lv_obj_t *o = ghu_item(s, p, i, cb);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(o, 14, 0);
    char t[400], a[40], n[24];
    switch (s->kind) {
    case GH_LS_SEARCH:
    case GH_LS_MINE: {
        lv_obj_t *m = two(o);
        lv_obj_t *r = ghu_row(m, lv_pct(100), 10);
        if (gj_b(it, "private")) ghu_label(r, AOS_SYM_LOCK, &aos_sym_28, AOS_C_ORANGE);
        lv_obj_set_flex_grow(ghu_dots(r, gj_s(it, "full_name"), aos_font_small, AOS_C_ACCENT, 10), 1);
        ghu_label(r, AOS_SYM_STAR_OUTLINE, &aos_sym_28, AOS_C_DIM);
        ghu_count(n, sizeof n, (int)gj_i(it, "stargazers_count"));
        ghu_label(r, n, aos_font_caption, AOS_C_DIM);
        if (*gj_s(it, "description")) ghu_text(m, gj_s(it, "description"), aos_font_caption, lv_color_hex(0xC8C8CE));
        ghu_ago(a, sizeof a, gh_time_parse(gj_s(it, "pushed_at")));
        snprintf(t, sizeof t, "%.40s%s%s", gj_s(it, "language"), *gj_s(it, "language") ? "  \xC2\xB7  " : "", a);
        ghu_text(m, t, aos_font_caption, AOS_C_DIM);
        break;
    }
    case GH_LS_FILES: {
        bool dir = !strcmp(gj_s(it, "type"), "dir");
        const char *name = gj_s(it, "name"), *dot = strrchr(name, '.');
        const char *g = dir ? AOS_SYM_FOLDER : gh_hl_lang(name) ? AOS_SYM_FILE_CODE_OUTLINE : AOS_SYM_FILE_OUTLINE;
        if (!dir && dot && (!strcmp(dot, ".png") || !strcmp(dot, ".jpg") || !strcmp(dot, ".jpeg") || !strcmp(dot, ".svg") || !strcmp(dot, ".gif"))) g = AOS_SYM_FILE_IMAGE_OUTLINE;
        if (!dir && dot && (!strcmp(dot, ".md") || !strcmp(dot, ".txt"))) g = AOS_SYM_FILE_DOCUMENT_OUTLINE;
        lv_obj_set_flex_align(o, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        ghu_label(o, g, &aos_sym_28, dir ? AOS_C_ACCENT : AOS_C_DIM);
        lv_obj_set_flex_grow(ghu_dots(o, name, aos_font_small, AOS_C_TEXT, 10), 1);
        if (dir) {
            ghu_label(o, AOS_SYM_CHEVRON_RIGHT, &aos_sym_28, AOS_C_DIM);
        } else {
            ghu_size(n, sizeof n, (uint32_t)gj_i(it, "size"));
            ghu_label(o, n, aos_font_caption, AOS_C_DIM);
        }
        break;
    }
    case GH_LS_COMMITS: {
        lv_obj_t *m = two(o);
        const char *w = gj_s(it, "commit.message");
        gh_ncopy(t, sizeof t, w, strcspn(w, "\r\n"));
        ghu_text(m, t, aos_font_small, AOS_C_TEXT);
        ghu_ago(a, sizeof a, gh_time_parse(gj_s(it, "commit.committer.date")));
        const char *u = gj_s(it, "author.login");
        snprintf(t, sizeof t, "%.7s  \xC2\xB7  %.60s  \xC2\xB7  %s", gj_s(it, "sha"), *u ? u : gj_s(it, "commit.author.name"), a);
        ghu_text(m, t, aos_font_caption, AOS_C_DIM);
        break;
    }
    case GH_LS_ISSUES:
    case GH_LS_PULLS: {
        bool open = !strcmp(gj_s(it, "state"), "open"), pr = s->kind == GH_LS_PULLS || gj_get(it, "pull_request");
        bool merged = *gj_s(it, "merged_at") || *gj_s(it, "pull_request.merged_at");
        lv_color_t c = gj_b(it, "draft") && open ? AOS_C_DIM : open ? AOS_C_GREEN : merged || !pr ? AOS_C_PURPLE : AOS_C_RED;
        ghu_label(o, pr ? AOS_SYM_SWAP_HORIZONTAL : open ? AOS_SYM_CIRCLE_DOUBLE : AOS_SYM_CHECK, &aos_sym_28, c);
        lv_obj_t *m = two(o);
        ghu_text(m, gj_s(it, "title"), aos_font_small, AOS_C_TEXT);
        tags(m, it);
        ghu_ago(a, sizeof a, gh_time_parse(gj_s(it, "created_at")));
        int k = (int)gj_i(it, "comments");
        snprintf(t, sizeof t, "#%d  \xC2\xB7  %.60s  \xC2\xB7  %s", (int)gj_i(it, "number"), gj_s(it, "user.login"), a);
        lv_obj_t *r = ghu_row(m, lv_pct(100), 8);
        lv_obj_set_flex_grow(ghu_dots(r, t, aos_font_caption, AOS_C_DIM, 10), 1);
        if (k) {
            ghu_label(r, AOS_SYM_MESSAGE_TEXT_OUTLINE, &aos_sym_28, AOS_C_DIM);
            ghu_count(n, sizeof n, k);
            ghu_label(r, n, aos_font_caption, AOS_C_DIM);
        }
        break;
    }
    case GH_LS_RUNS: {
        ghu_state(o, gj_s(it, "status"), gj_s(it, "conclusion"));
        lv_obj_t *m = two(o);
        ghu_text(m, gj_s(it, "display_title"), aos_font_small, AOS_C_TEXT);
        ghu_ago(a, sizeof a, gh_time_parse(gj_s(it, "run_started_at")));
        snprintf(t, sizeof t, "%.60s #%d  \xC2\xB7  %.60s  \xC2\xB7  %s", gj_s(it, "name"), (int)gj_i(it, "run_number"), gj_s(it, "head_branch"), a);
        ghu_text(m, t, aos_font_caption, AOS_C_DIM);
        break;
    }
    case GH_LS_RELEASES: {
        lv_obj_t *m = two(o);
        lv_obj_t *r = ghu_row(m, lv_pct(100), 10);
        const char *nm = gj_s(it, "name");
        lv_obj_set_flex_grow(ghu_dots(r, *nm ? nm : gj_s(it, "tag_name"), aos_font_small, AOS_C_TEXT, 10), 1);
        if (gj_b(it, "prerelease")) ghu_tag(r, _("previa"), "B45309");
        if (gj_b(it, "draft")) ghu_tag(r, _("borrador"), "48484C");
        ghu_ago(a, sizeof a, gh_time_parse(gj_s(it, "published_at")));
        int k = gj_get(it, "files") ? (int)gj_i(it, "files") : (int)gj_len(gj_get(it, "assets"));
        snprintf(t, sizeof t, k == 1 ? _("%.60s  \xC2\xB7  %s  \xC2\xB7  %d archivo") : _("%.60s  \xC2\xB7  %s  \xC2\xB7  %d archivos"), gj_s(it, "tag_name"), a, k);
        ghu_text(m, t, aos_font_caption, AOS_C_DIM);
        break;
    }
    case GH_LS_BRANCHES: {
        lv_obj_set_flex_align(o, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        const char *b = gj_s(it, "name");
        bool on = GU.n > 1 && !strcmp(s->ref, b);
        lv_obj_set_flex_grow(ghu_dots(o, b, aos_font_small, on ? AOS_C_ACCENT : AOS_C_TEXT, 10), 1);
        if (gj_b(it, "protected")) ghu_label(o, AOS_SYM_LOCK, &aos_sym_28, AOS_C_DIM);
        if (on) ghu_label(o, AOS_SYM_CHECK, &aos_sym_28, AOS_C_ACCENT);
        break;
    }
    case GH_LS_NOTIFS: {
        const char *y = gj_s(it, "subject.type"), *w = gj_s(it, "reason");
        const char *g = !strcmp(y, "Issue") ? AOS_SYM_CIRCLE_DOUBLE : !strcmp(y, "PullRequest") ? AOS_SYM_SWAP_HORIZONTAL :
                        !strcmp(y, "Release") ? AOS_SYM_PACKAGE_VARIANT : !strcmp(y, "CheckSuite") ? AOS_SYM_PLAY : AOS_SYM_BELL_OUTLINE;
        ghu_label(o, g, &aos_sym_28, gj_b(it, "unread") ? AOS_C_ACCENT : AOS_C_DIM);
        lv_obj_t *m = two(o);
        ghu_text(m, gj_s(it, "subject.title"), aos_font_small, gj_b(it, "unread") ? AOS_C_TEXT : AOS_C_DIM);
        ghu_ago(a, sizeof a, gh_time_parse(gj_s(it, "updated_at")));
        const char *why = !strcmp(w, "review_requested") ? _("piden tu revisión") : !strcmp(w, "mention") ? _("te mencionaron") :
                          !strcmp(w, "assign") ? _("te lo asignaron") : !strcmp(w, "ci_activity") ? _("Actions") :
                          !strcmp(w, "author") ? _("es tuyo") : !strcmp(w, "comment") ? _("comentaste") : w;
        snprintf(t, sizeof t, "%.100s  \xC2\xB7  %.60s  \xC2\xB7  %s", gj_s(it, "repository.full_name"), why, a);
        ghu_text(m, t, aos_font_caption, AOS_C_DIM);
        break;
    }
    }
}

/* ---- what a touch does ---- */

static void seen_pick(int k, void *ud)
{
    gh_scr_t *s = ud;
    list_t *l = s->x;
    if (k != 0) return;
    if (l->acting < 0) {
        gh_send(s->id, 0, "PUT", "/notifications", "{\"read\":true}");
        return;
    }
    const gj_t *it = item_at(s, l->acting);
    char p[80];
    snprintf(p, sizeof p, "/notifications/threads/%.40s", gj_s(it, "id"));
    if (it) gh_send(s->id, 0, "PATCH", p, NULL);
}

static void notif_pick(int k, void *ud)
{
    gh_scr_t *s = ud;
    list_t *l = s->x;
    const gj_t *it = item_at(s, l->acting);
    if (!it) return;
    if (k == 1) {
        char p[80];
        snprintf(p, sizeof p, "/notifications/threads/%.40s", gj_s(it, "id"));
        ghu_ask_write(_("Marcar como leída"), "PATCH", p, NULL, false, seen_pick, s);
        return;
    }
    const char *u = gj_s(it, "subject.url"), *r = gj_s(it, "repository.full_name"), *y = gj_s(it, "subject.type"), *n = strrchr(u, '/');
    s->chosen = l->acting;
    if (n && (!strcmp(y, "Issue") || !strcmp(y, "PullRequest"))) gh_open_issue(s, r, atoi(n + 1));
    else if (n && !strcmp(y, "Commit")) gh_open_commit(s, r, n + 1);
    else if (!strcmp(y, "Release")) gh_open_list(s, GH_LS_RELEASES, r, "", "");
    else if (!strcmp(y, "CheckSuite")) gh_open_list(s, GH_LS_RUNS, r, "", "");
    else gh_open_repo(s, r);
}

static void row_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    int i = ghu_item_i(e);
    const gj_t *it = item_at(s, i);
    if (!it) return;
    s->chosen = i;
    switch (s->kind) {
    case GH_LS_SEARCH:
    case GH_LS_MINE: gh_open_repo(s, gj_s(it, "full_name")); break;
    case GH_LS_FILES:
        if (!strcmp(gj_s(it, "type"), "dir")) gh_open_list(s, GH_LS_FILES, s->repo, s->ref, gj_s(it, "path"));
        else gh_open_file(s, s->repo, s->ref, gj_s(it, "path"), (uint32_t)gj_i(it, "size"));
        break;
    case GH_LS_COMMITS: gh_open_commit(s, s->repo, gj_s(it, "sha")); break;
    case GH_LS_ISSUES:
    case GH_LS_PULLS: gh_open_issue(s, s->repo, (int)gj_i(it, "number")); break;
    case GH_LS_RUNS: gh_open_run(s, s->repo, gj_num(it, "id")); break;
    case GH_LS_RELEASES: gh_open_release(s, s->repo, gj_s(it, "tag_name")); break;
    case GH_LS_BRANCHES: {
        /* for the screen under this one */
        gh_scr_t *u = NULL;
        for (int k = 1; k < GU.n; k++) if (GU.st[k] == s) u = GU.st[k - 1];
        if (!u) break;
        gh_copy(u->ref, sizeof u->ref, gj_s(it, "name"));
        ghu_reload(u);
        ghu_pop();
        break;
    }
    case GH_LS_NOTIFS: {
        ((list_t *)s->x)->acting = i;
        const char *o[2] = { _("Abrir"), _("Marcar como leída") };
        ghu_sheet(gj_s(it, "subject.title"), o, gj_b(it, "unread") ? 2 : 1, notif_pick, s);
        break;
    }
    }
}

static void more_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    if (s->next && !gh_jobs_busy(s->id)) ask(s, ((list_t *)s->x)->page + 1, 0);
    ghu_dirty(s);
}

static void filter_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    int f = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    if (f == s->filter) return;
    s->filter = f;
    anew(s);
}

static void label_pick(int k, void *ud)
{
    gh_scr_t *s = ud;
    list_t *l = s->x;
    gh_copy(l->label, sizeof l->label, k > 0 && k <= l->nnames ? l->names[k - 1] : "");
    anew(s);
}

static void label_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    list_t *l = s->x;
    const char *it[25] = { _("Todas las etiquetas") };
    for (int i = 0; i < l->nnames; i++) it[i + 1] = l->names[i];
    ghu_sheet(_("Sólo con la etiqueta"), it, l->nnames + 1, label_pick, s);
}

static void ref_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    gh_open_list(s, GH_LS_BRANCHES, s->repo, s->ref, "");
}

static void reload_cb(lv_event_t *e)
{
    ghu_reload(ghu_ev(e));
}

static void new_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    if (gh_has_right(_("abrir un issue"))) gh_open_compose(s, s->repo, 0);
}

static void all_seen_cb(lv_event_t *e)
{
    gh_scr_t *s = ghu_ev(e);
    ((list_t *)s->x)->acting = -1;
    ghu_ask_write(_("Marcar todas como leídas"), "PUT", "/notifications", "{\"read\":true}", false, seen_pick, s);
}

static void filters(gh_scr_t *s, const char *const *f, int n)
{
    lv_obj_t *r = ghu_chips(s->body, lv_pct(100));
    for (int i = 0; i < n; i++) lv_obj_set_user_data(ghu_chip(r, f[i], i == s->filter, filter_cb, s), (void *)(intptr_t)i);
    list_t *l = s->x;
    if (s->kind == GH_LS_ISSUES && (l->nnames || l->label[0]))
        ghu_chip(r, l->label[0] ? l->label : _("Etiqueta"), l->label[0], label_cb, s);
}

static void build(gh_scr_t *s)
{
    static const char *const T[] = {
        [GH_LS_SEARCH] = N_("Repositorios"), [GH_LS_MINE] = N_("Mis repositorios"), [GH_LS_FILES] = N_("Archivos"), [GH_LS_COMMITS] = N_("Commits"),
        [GH_LS_ISSUES] = N_("Issues"), [GH_LS_PULLS] = N_("Pull requests"), [GH_LS_RUNS] = N_("Actions"), [GH_LS_RELEASES] = N_("Releases"),
        [GH_LS_BRANCHES] = N_("Elegir rama"), [GH_LS_NOTIFS] = N_("Notificaciones"),
    };
    list_t *l = s->x;
    const char *sub = s->kind == GH_LS_SEARCH ? l->q : s->repo, *title = _(T[s->kind]);
    char where[560];
    if (s->kind == GH_LS_FILES && s->arg[0]) {
        const char *b = strrchr(s->arg, '/');
        title = b ? b + 1 : s->arg;
        snprintf(where, sizeof where, "%s/%s", s->repo, s->arg);
        sub = where;
    } else if (s->kind == GH_LS_COMMITS && s->arg[0]) {
        sub = s->arg;
    }
    lv_obj_t *r = ghu_bar(s, title, sub);
    if (s->kind == GH_LS_ISSUES) ghu_icon(r, AOS_SYM_PLUS, AOS_C_ACCENT, new_cb, s);
    if (s->kind == GH_LS_NOTIFS && s->npg && gj_len(items_of(s, 0))) ghu_icon(r, AOS_SYM_CHECK, AOS_C_ACCENT, all_seen_cb, s);
    ghu_icon(r, AOS_SYM_RESTART, AOS_C_ACCENT, reload_cb, s);
    lv_obj_t *c = ghu_body(s, GHU_BAR);
    if (s->kind == GH_LS_ISSUES || s->kind == GH_LS_PULLS) filters(s, (const char *[]){ _("Abiertos"), _("Cerrados"), _("Todos") }, 3);
    if (s->kind == GH_LS_RUNS) filters(s, (const char *[]){ _("Todas"), _("Fallidas"), _("En curso"), _("Buenas") }, 4);
    if (s->kind == GH_LS_NOTIFS) filters(s, (const char *[]){ _("Sin leer"), _("Todas") }, 2);
    if ((s->kind == GH_LS_FILES || s->kind == GH_LS_COMMITS) && !(s->kind == GH_LS_COMMITS && s->arg[0]) && !strchr(s->arg, '/')) {
        char t[160];
        snprintf(t, sizeof t, _("Rama: %.100s"), s->ref[0] ? s->ref : _("la principal"));
        ghu_chip(ghu_chips(c, lv_pct(100)), t, false, ref_cb, s);
    }
    ghu_stale(s, c);
    int n = 0;
    for (int pass = 0; pass < (s->kind == GH_LS_FILES ? 2 : 1); pass++) {       /* the folders before the files */
        int i = 0;
        for (int p = 0; p < s->npg; p++) {
            const gj_t *a = items_of(s, p);
            for (const gj_t *it = gj_first(a); it; it = gj_next(a, it), i++) {
                if (s->kind == GH_LS_FILES && !strcmp(gj_s(it, "type"), "dir") == (pass == 1)) continue;
                row(s, c, i, it, row_cb);
                n++;
            }
        }
    }
    bool busy = gh_jobs_busy(s->id);
    if (s->err && !s->stale) {
        if (s->kind == GH_LS_NOTIFS && s->err == GH_E_FORBIDDEN && gh_tok_kind() == GH_TOK_FINE)
            ghu_wrap(c, _("GitHub no deja leer las notificaciones con un token de grano fino. Hace falta uno clásico con el permiso «notifications»."),
                     aos_font_small, AOS_C_ORANGE);
        ghu_error(s, c);
    } else if (busy) {
        ghu_wait(s, c);
    } else if (!n) {
        lv_obj_t *t = ghu_wrap(c, s->kind == GH_LS_NOTIFS ? _("No hay nada sin leer.") : s->kind == GH_LS_SEARCH ? _("Ningún repositorio con esas palabras.") :
                               s->kind == GH_LS_RUNS ? _("No hay corridas así.") : s->kind == GH_LS_RELEASES ? _("No publicó ninguna.") : _("No hay nada."),
                               aos_font_small, AOS_C_DIM);
        lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_pad_top(t, 50, 0);
    } else if (s->next && s->npg < (s->kind == GH_LS_RELEASES ? REL_PAGES : PAGES_MAX)) {
        lv_obj_t *o = ghu_item(s, c, 100000, more_cb);
        lv_obj_t *t = ghu_label(o, _("Traer más"), aos_font_small, AOS_C_ACCENT);
        lv_obj_center(t);
    } else if (s->next) {
        ghu_wrap(c, _("Hay más, pero la lista ya es muy larga: conviene filtrarla."), aos_font_caption, AOS_C_DIM);
    }
    ghu_scroll_back(s);
}

static void tick(gh_scr_t *s)
{
    /* the runs move by themselves while one is going, if there is a token to pay for it */
    if (s->kind != GH_LS_RUNS || !gh_has_token() || s->npg != 1 || gh_jobs_busy(s->id) || aos_hal_uptime_ms() - s->asked < 15000) return;
    const gj_t *a = items_of(s, 0);
    for (const gj_t *it = gj_first(a); it; it = gj_next(a, it)) {
        if (!strcmp(gj_s(it, "status"), "completed")) continue;
        s->asked = aos_hal_uptime_ms();
        ask(s, 1, GH_F_LIVE);
        return;
    }
}

static const gh_ops_t OPS = { .load = load, .build = build, .job = job, .tick = tick };

void gh_open_list(gh_scr_t *from, int kind, const char *repo, const char *ref, const char *arg)
{
    gh_scr_t *s = ghu_new(&OPS, repo);
    if (!s) return;
    list_t *l = s->x = gh_alloc(sizeof *l);
    if (!l) {
        gh_free(s);
        return;
    }
    l->acting = -1;
    l->per = kind == GH_LS_RELEASES ? PER_REL : PER_PAGE;
    s->kind = kind;
    gh_copy(s->ref, sizeof s->ref, ref);
    if (kind == GH_LS_SEARCH) gh_copy(l->q, sizeof l->q, arg);
    else gh_copy(s->arg, sizeof s->arg, arg);
    ghu_go(from, s);
}
