/*
 * P4OS - GitHub client: the background watch.
 *
 * Off until a person turns it on, and then only for the favourites they
 * chose: runs that failed or finished, new releases, and the notifications
 * of an account whose token may read them. It goes round in the pictures'
 * thread, no more often than gh_watch_every() says, and leaves what it
 * found in a small queue: the LVGL timer turns it into notifications of
 * the system's (github.c).
 *
 * The first look at a repository only takes note of how things are. What
 * was seen is a time per repository and kind, kept on the card
 * (vistos.txt), so a restart neither repeats a notice nor loses one.
 */
#include "gh_net.h"

#include "aos_hal.h"

#include <stdio.h>
#include <stdlib.h>
#include <strings.h>

#define EV_MAX    12
#define PER_REPO  3             /* notices of a repository in one round */

typedef struct {
    char     repo[GH_REPO_MAX];
    uint32_t run, rel;          /* the newest seen, Unix time; 0 not looked at yet */
} seen_t;

static struct {
    seen_t   s[GH_FAV_MAX];
    int      n;
    uint32_t notif;
    gh_ev_t  ev[EV_MAX];
    int      ne;
    uint64_t next;              /* uptime, ms */
    uint32_t last;
    gh_err_t err;
    int      hint;              /* X-Poll-Interval */
    bool     dirty;
} W;

static volatile bool s_kick;

void gh_watch_kick(void)
{
    s_kick = true;
}

static void path(char *p, size_t n)
{
    snprintf(p, n, "%.120s/vistos.txt", gh_dir());
}

void gh_watch_load(void)
{
    memset(&W, 0, sizeof W);
    char p[160];
    path(p, sizeof p);
    size_t n;
    char *t = gh_file_read(p, 32768, &n);
    for (char *l = t; l && *l;) {
        char *e = l + strcspn(l, "\r\n");
        char *nx = e + strspn(e, "\r\n");
        *e = '\0';
        char *z;
        uint32_t a = (uint32_t)strtoul(l, &z, 10), b = (uint32_t)strtoul(z, &z, 10);
        while (*z == ' ') z++;
        if (!strcmp(z, "-")) W.notif = a;
        else if (W.n < GH_FAV_MAX && gh_repo_parse(z, W.s[W.n].repo)) {
            W.s[W.n].run = a;
            W.s[W.n++].rel = b;
        }
        l = nx;
    }
    gh_free(t);
}

static void save(void)
{
    if (!W.dirty) return;
    W.dirty = false;
    gh_buf_t b = { 0 };
    gh_buf_printf(&b, "%lu 0 -\n", (unsigned long)W.notif);
    for (int i = 0; i < W.n; i++) {
        if (gh_fav_find(W.s[i].repo) < 0) continue;
        gh_buf_printf(&b, "%lu %lu %s\n", (unsigned long)W.s[i].run, (unsigned long)W.s[i].rel, W.s[i].repo);
    }
    char p[160];
    path(p, sizeof p);
    gh_mkdirs(gh_dir());
    if (!b.oom) gh_file_write(p, b.p, b.n, NULL, 0);
    gh_buf_free(&b);
}

static seen_t *seen(const char *repo)
{
    for (int i = 0; i < W.n; i++) if (!strcasecmp(W.s[i].repo, repo)) return &W.s[i];
    int k = W.n;
    if (k == GH_FAV_MAX) {                      /* the place of one that is no longer a favourite */
        for (k = 0; k < GH_FAV_MAX && gh_fav_find(W.s[k].repo) >= 0; k++) {}
        if (k == GH_FAV_MAX) return NULL;
    } else {
        W.n++;
    }
    memset(&W.s[k], 0, sizeof W.s[k]);
    gh_copy(W.s[k].repo, GH_REPO_MAX, repo);
    return &W.s[k];
}

static void event(int kind, const char *repo, const char *id, const char *text, const char *arg)
{
    gh_lock();
    if (W.ne < EV_MAX) {
        gh_ev_t *e = &W.ev[W.ne++];
        memset(e, 0, sizeof *e);
        e->kind = kind;
        gh_copy(e->repo, sizeof e->repo, repo);
        gh_copy(e->text, sizeof e->text, text);
        gh_copy(e->arg, sizeof e->arg, arg);
        snprintf(e->key, sizeof e->key, "%d:%.40s", kind, id);
    }
    gh_unlock();
}

bool gh_watch_take(gh_ev_t *e)
{
    gh_lock();
    bool r = W.ne > 0;
    if (r) {
        *e = W.ev[0];
        memmove(&W.ev[0], &W.ev[1], (size_t)(--W.ne) * sizeof W.ev[0]);
    }
    gh_unlock();
    return r;
}

uint32_t gh_watch_last(void) { return W.last; }
gh_err_t gh_watch_err(void)  { return W.err; }

/* How many requests a round takes */
static int asks(void)
{
    int n = 0, per = ((GH.opts & (GH_W_FAIL | GH_W_DONE)) != 0) + ((GH.opts & GH_W_RELEASE) != 0);
    for (int i = 0; i < GH.nfav; i++) if (GH.fav[i].watch) n += per;
    if ((GH.opts & GH_W_NOTIF) && gh_tok_kind() == GH_TOK_CLASSIC) n++;
    return n;
}

bool gh_watch_on(void)
{
    gh_lock();
    int n = asks();
    gh_unlock();
    return n > 0;
}

int gh_watch_period(void)
{
    gh_lock();
    int s = gh_watch_every(asks(), gh_has_token(), GH.every, W.hint);
    gh_unlock();
    return s;
}

/* The answer to one address, NULL when it did not change or did not come */
static gj_doc_t *ask(gh_conn_t *c, const char *path_, volatile bool *stop, gh_err_t *err)
{
    char tok[256];
    gh_lock();
    gh_copy(tok, sizeof tok, GH.token);
    gh_unlock();
    gh_buf_t u = { 0 };
    gh_buf_printf(&u, "%s%s", gh_api_base(), path_);
    gj_doc_t *d = NULL;
    *err = GH_E_MEM;
    gh_ent_t e;
    bool have = u.p && gh_cache_get(u.p, false, &e);
    if (u.p) {
        gh_req_t rq = { .method = "GET", .url = u.p, .token = tok, .etag = have ? e.etag : NULL, .stop = stop };
        gh_res_t rs;
        bool ok = gh_http(c, &rq, &rs);
        *err = ok ? GH_E_NONE : rs.err;
        if (rs.status) {
            gh_lock();
            if (rs.rate.limit > 0) GH.rate = rs.rate;
            gh_unlock();
        }
        if (rs.poll > W.hint) W.hint = rs.poll;
        if (ok && rs.status == 200) {
            gh_cache_put(u.p, false, rs.body, rs.len, &rs);
            d = gj_parse(rs.body, rs.len);
            rs.body = NULL;
        }
        gh_res_free(&rs);
    }
    if (have) gh_free(e.body);
    gh_buf_free(&u);
    memset(tok, 0, sizeof tok);
    return d;
}

static void look_runs(const char *repo, gj_doc_t *d)
{
    seen_t *s = seen(repo);
    if (!s) return;
    uint32_t newest = s->run ? s->run : 1;
    int said = 0;
    const gj_t *a = gj_get(gj_root(d), "workflow_runs");
    for (const gj_t *r = gj_first(a); r; r = gj_next(a, r)) {
        if (strcmp(gj_s(r, "status"), "completed")) continue;
        uint32_t t = gh_time_parse(gj_s(r, "updated_at"));
        if (t > newest) newest = t;
        if (!s->run || t <= s->run || said >= PER_REPO) continue;
        const char *c = gj_s(r, "conclusion");
        bool bad = !strcmp(c, "failure") || !strcmp(c, "timed_out") || !strcmp(c, "startup_failure");
        if (!(GH.opts & (bad ? GH_W_FAIL | GH_W_DONE : GH_W_DONE))) continue;
        char text[160], arg[GH_REPO_MAX + 160];
        snprintf(text, sizeof text, "%.40s: %.100s", gj_s(r, "name"), gj_s(r, "display_title"));
        snprintf(arg, sizeof arg, "run %.141s %.24s", repo, gj_num(r, "id"));
        event(bad ? GH_W_FAIL : GH_W_DONE, repo, gj_num(r, "id"), text, arg);
        said++;
    }
    if (newest != s->run) s->run = newest, W.dirty = true;
}

static void look_releases(const char *repo, gj_doc_t *d)
{
    seen_t *s = seen(repo);
    if (!s) return;
    uint32_t newest = s->rel ? s->rel : 1;
    int said = 0;
    const gj_t *a = gj_root(d);
    for (const gj_t *r = gj_first(a); r; r = gj_next(a, r)) {
        if (gj_b(r, "draft")) continue;
        uint32_t t = gh_time_parse(gj_s(r, "published_at"));
        if (t > newest) newest = t;
        if (!s->rel || t <= s->rel || said >= PER_REPO) continue;
        char text[160], arg[GH_REPO_MAX + 160];
        const char *n = gj_s(r, "name"), *tag = gj_s(r, "tag_name");
        snprintf(text, sizeof text, "%.150s", *n ? n : tag);
        snprintf(arg, sizeof arg, "release %.141s %.120s", repo, tag);
        event(GH_W_RELEASE, repo, tag, text, arg);
        said++;
    }
    if (newest != s->rel) s->rel = newest, W.dirty = true;
}

static void look_notifs(gj_doc_t *d)
{
    uint32_t newest = W.notif ? W.notif : 1;
    int said = 0;
    const gj_t *a = gj_root(d);
    for (const gj_t *r = gj_first(a); r; r = gj_next(a, r)) {
        uint32_t t = gh_time_parse(gj_s(r, "updated_at"));
        if (t > newest) newest = t;
        if (!W.notif || t <= W.notif || said >= PER_REPO || !gj_b(r, "unread")) continue;
        event(GH_W_NOTIF, gj_s(r, "repository.full_name"), gj_s(r, "id"), gj_s(r, "subject.title"), "notifs");
        said++;
    }
    if (newest != W.notif) W.notif = newest, W.dirty = true;
}

void gh_watch_step(gh_conn_t *c, volatile bool *stop)
{
    uint64_t now = aos_hal_uptime_ms();
    if (now < W.next && !s_kick) return;
    s_kick = false;
    W.next = now + 2000;
    if (aos_hal_net_state() != AOS_NET_CONNECTED || !aos_hal_time_is_valid() || !gh_watch_on()) return;
    gh_lock();
    bool spent = GH.rate.left == 0 && GH.rate.reset > gh_now();
    gh_unlock();
    if (spent) return;
    gh_err_t err = GH_E_NONE, first = GH_E_NONE;
    for (int i = 0; i < GH_FAV_MAX && !*stop; i++) {
        char repo[GH_REPO_MAX];
        gh_lock();
        bool look = i < GH.nfav && GH.fav[i].watch;
        if (look) gh_copy(repo, sizeof repo, GH.fav[i].repo);
        int o = GH.opts;
        gh_unlock();
        if (!look) continue;
        char p[GH_REPO_MAX + 60];
        for (int k = 0; k < 2 && !*stop; k++) {
            if (!(o & (k ? GH_W_RELEASE : GH_W_FAIL | GH_W_DONE))) continue;
            snprintf(p, sizeof p, k ? "/repos/%s/releases?per_page=2" : "/repos/%s/actions/runs?per_page=20", repo);
            gj_doc_t *d = ask(c, p, stop, &err);
            if (d) k ? look_releases(repo, d) : look_runs(repo, d);
            gj_free(d);
            if (err && !first) first = err;
            if (err == GH_E_LIMIT || err == GH_E_SLOW || err == GH_E_NET) goto done;
        }
    }
    if ((GH.opts & GH_W_NOTIF) && gh_tok_kind() == GH_TOK_CLASSIC && !*stop) {
        gj_doc_t *d = ask(c, "/notifications?per_page=30", stop, &err);
        if (d) look_notifs(d);
        gj_free(d);
        if (err && !first) first = err;
    }
done:
    W.err = first;
    W.last = gh_now();
    save();
    int s = gh_watch_period();
    if (first == GH_E_NET) s = 300;             /* the network came and went: not a whole round of waiting */
    W.next = aos_hal_uptime_ms() + (uint64_t)s * 1000;
}
