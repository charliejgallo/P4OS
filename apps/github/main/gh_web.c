/*
 * P4OS - GitHub client: what the portal's page asks for
 * (apps/github/web/github.js), over the live channel.
 *
 * Lines of text in (POST /api/live?app=aos.github):
 *
 *   state                    puts "state" again
 *   fav <repo> 0|1           out of the favourites, or in
 *   watch <repo> 0|1         notices of that one
 *   move <repo> <place>
 *   opts <bits> <minutes>    GH_W_* and GH_O_*
 *   token <the token>        sets it. The answer, "tok", is whether it was
 *                            one: neither it nor a part of it is ever put
 *                            where the page can read it
 *   untoken
 *   open <repo>              on the board's screen
 *   sum                      asks GitHub how the favourites are: "sum"
 *
 * and JSON out under "state", "tok" and "sum".
 */
#include "gh_web.h"

#include "gh_ui.h"

#include <stdio.h>
#include <stdlib.h>

#define OWNER     0xFFFFFFF1u
#define SUM_FREE  6             /* without a token: two requests each, of 60 an hour */

typedef struct {
    char repo[GH_REPO_MAX];
    int  stars, issues, wait;
    char desc[200], status[24], concl[24], title[120], tag[80];
    uint32_t run_at, rel_at, pushed;
    gh_err_t err;
} sum_t;

static struct {
    bool     looked, going;
    uint32_t ver, state_at, tok_n;
    int      left;
    sum_t   *s;
    int      n;
} PT;

static void put(const char *key, gh_buf_t *b)
{
    if (!b->oom && b->p && b->n <= AOS_LIVE_BLOB_MAX) aos_hal_live_put(GH_APP_ID, key, "application/json", b->p, b->n);
    gh_buf_free(b);
}

static void put_state(void)
{
    static const char *const K[] = { "", "fine", "classic", "other" };
    gh_buf_t b = { 0 };
    gh_lock();
    gh_buf_printf(&b, "{\"token\":\"%s\",\"bad\":%s,\"login\":", K[gh_tok_kind()], GH.bad_token ? "true" : "false");
    gh_buf_json(&b, GH.login);
    gh_buf_printf(&b, ",\"limit\":%d,\"left\":%d,\"reset\":%lu,\"opts\":%d,\"every\":%d,\"favs\":[", GH.rate.limit, GH.rate.left, (unsigned long)GH.rate.reset,
                  GH.opts, GH.every);
    for (int i = 0; i < GH.nfav; i++) {
        gh_buf_str(&b, i ? ",{\"r\":" : "{\"r\":");
        gh_buf_json(&b, GH.fav[i].repo);
        gh_buf_printf(&b, ",\"w\":%s}", GH.fav[i].watch ? "true" : "false");
    }
    gh_buf_str(&b, "],\"recent\":[");
    for (int i = 0; i < GH.nrecent; i++) {
        if (i) gh_buf_str(&b, ",");
        gh_buf_json(&b, GH.recent[i]);
    }
    PT.ver = GH.ver;
    PT.left = GH.rate.left;
    gh_unlock();
    gh_buf_printf(&b, "],\"on\":%s,\"period\":%d,\"last\":%lu,\"max\":%d}", gh_watch_on() ? "true" : "false", gh_watch_on() ? gh_watch_period() : 0,
                  (unsigned long)gh_watch_last(), GH_FAV_MAX);
    put("state", &b);
}

static void put_sum(void)
{
    gh_buf_t b = { 0 };
    int wait = 0;
    gh_buf_str(&b, "{\"rows\":[");
    for (int i = 0; i < PT.n; i++) {
        const sum_t *s = &PT.s[i];
        wait += s->wait;
        gh_buf_str(&b, i ? ",{\"r\":" : "{\"r\":");
        gh_buf_json(&b, s->repo);
        gh_buf_str(&b, ",\"desc\":");
        gh_buf_json(&b, s->desc);
        gh_buf_str(&b, ",\"status\":");
        gh_buf_json(&b, s->status);
        gh_buf_str(&b, ",\"concl\":");
        gh_buf_json(&b, s->concl);
        gh_buf_str(&b, ",\"title\":");
        gh_buf_json(&b, s->title);
        gh_buf_str(&b, ",\"tag\":");
        gh_buf_json(&b, s->tag);
        gh_buf_str(&b, ",\"err\":");
        gh_buf_json(&b, ghu_err_text(s->err));
        gh_buf_printf(&b, ",\"stars\":%d,\"issues\":%d,\"run\":%lu,\"rel\":%lu,\"pushed\":%lu}", s->stars, s->issues, (unsigned long)s->run_at,
                      (unsigned long)s->rel_at, (unsigned long)s->pushed);
    }
    gh_buf_printf(&b, "],\"wait\":%d,\"at\":%lu,\"of\":%d}", wait, (unsigned long)gh_now(), GH.nfav);
    PT.going = wait > 0;
    put("sum", &b);
}

static void ask_sum(void)
{
    if (PT.going) return;
    gh_jobs_drop(OWNER);
    gh_free(PT.s);
    PT.n = 0;
    int n = GH.nfav;
    if (!gh_has_token() && n > SUM_FREE) n = SUM_FREE;
    PT.s = n ? gh_alloc((size_t)n * sizeof *PT.s) : NULL;
    if (PT.s) PT.n = n;
    for (int i = 0; i < PT.n; i++) {
        gh_copy(PT.s[i].repo, GH_REPO_MAX, GH.fav[i].repo);
        PT.s[i].stars = PT.s[i].issues = -1;
        static const char *const P[] = { "", "/actions/runs?per_page=1", "/releases?per_page=1" };
        for (int k = 0; k < (gh_has_token() ? 3 : 2); k++) {
            char p[GH_REPO_MAX + 60];
            snprintf(p, sizeof p, "/repos/%s%s", PT.s[i].repo, P[k]);
            if (gh_ask(OWNER, i * 4 + k, GH_J_GET, p, 0)) PT.s[i].wait++;
        }
    }
    put_sum();
}

bool gh_web_job(gh_job_t *j)
{
    if (j->owner == OWNER + 1) {
        if (j->doc) gh_login_set(gj_s(gj_root(j->doc), "login"));
        return true;
    }
    if (j->owner != OWNER) return false;
    int i = j->slot / 4, k = j->slot % 4;
    if (i >= PT.n) return true;
    sum_t *s = &PT.s[i];
    s->wait--;
    if (j->err && !s->err && k == 0) s->err = j->err;
    const gj_t *r = j->doc ? gj_root(j->doc) : NULL;
    if (r && k == 0) {
        s->stars = (int)gj_i(r, "stargazers_count");
        s->issues = (int)gj_i(r, "open_issues_count");
        s->pushed = gh_time_parse(gj_s(r, "pushed_at"));
        gh_copy(s->desc, sizeof s->desc, gj_s(r, "description"));
    } else if (r && k == 1) {
        const gj_t *w = gj_first(gj_get(r, "workflow_runs"));
        gh_copy(s->status, sizeof s->status, gj_s(w, "status"));
        gh_copy(s->concl, sizeof s->concl, gj_s(w, "conclusion"));
        gh_copy(s->title, sizeof s->title, gj_s(w, "display_title"));
        s->run_at = gh_time_parse(gj_s(w, "run_started_at"));
    } else if (r) {
        const gj_t *w = gj_first(r);
        gh_copy(s->tag, sizeof s->tag, gj_s(w, "tag_name"));
        s->rel_at = gh_time_parse(gj_s(w, "published_at"));
    }
    put_sum();
    return true;
}

static void line(char *l)
{
    char *a = strchr(l, ' ');
    if (a) *a++ = '\0';
    else a = l + strlen(l);
    if (!strcmp(l, "token")) {
        bool ok = *a && gh_token_set(a);
        gh_buf_t b = { 0 };
        gh_buf_printf(&b, "{\"n\":%lu,\"ok\":%s}", (unsigned long)++PT.tok_n, ok ? "true" : "false");
        put("tok", &b);
        if (ok) gh_ask(OWNER + 1, 0, GH_J_GET, "/user", GH_F_LIVE);         /* whose it is, and whether it is good */
        return;
    }
    if (!strcmp(l, "untoken")) {
        gh_token_set("");
        gh_logs_forget();
        return;
    }
    if (!strcmp(l, "sum")) {
        ask_sum();
        return;
    }
    if (!strcmp(l, "opts")) {
        char *z;
        long o = strtol(a, &z, 10), m = strtol(z, NULL, 10);
        gh_opts_set((int)o & (GH_W_FAIL | GH_W_DONE | GH_W_RELEASE | GH_W_NOTIF | GH_O_NOIMG), (int)m);
        gh_watch_kick();
        return;
    }
    /* the rest are about a repository */
    char *v = strchr(a, ' '), r[GH_REPO_MAX];
    if (v) *v++ = '\0';
    if (!*a || !gh_repo_parse(a, r)) {
        PT.ver = GH.ver - 1;
        return;
    }
    if (!strcmp(l, "fav") && v) {
        gh_fav_set(r, *v == '1');
    } else if (!strcmp(l, "watch") && v) {
        gh_fav_watch(r, *v == '1');
        gh_watch_kick();
    } else if (!strcmp(l, "move") && v) {
        gh_fav_move(gh_fav_find(r), atoi(v));
    } else if (!strcmp(l, "open")) {
        ghu_open_arg(r);
    }
    PT.ver = GH.ver - 1;
}

void gh_web_tick(void)
{
    static char buf[AOS_LIVE_MSG_MAX + 1];
    int n;
    for (int i = 0; i < 16 && (n = aos_hal_live_take(GH_APP_ID, buf, (int)sizeof buf - 1)) > 0; i++) {
        buf[n] = '\0';
        line(buf);
        PT.looked = true;
        PT.state_at = 0;
    }
    memset(buf, 0, sizeof buf);                         /* one of them may have been the token */
    if (!PT.looked) return;
    if (aos_hal_live_idle_ms(GH_APP_ID) > 15000) {
        PT.looked = false;
        return;
    }
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (PT.state_at && now - PT.state_at < (GH.ver != PT.ver || GH.rate.left != PT.left ? 500 : 5000)) return;
    PT.state_at = now ? now : 1;
    put_state();
}

void gh_web_stop(void)
{
    gh_jobs_drop(OWNER);
    gh_jobs_drop(OWNER + 1);
    aos_hal_live_clear(GH_APP_ID);
    gh_free(PT.s);
    memset(&PT, 0, sizeof PT);
}
