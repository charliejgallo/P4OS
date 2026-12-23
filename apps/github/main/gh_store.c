/*
 * P4OS - GitHub client: what the app remembers (gh_net.h).
 *
 * The token is a preference with "token" in its name, which is what keeps
 * it out of the backups and the lists of preferences (docs/BACKUP.md). It
 * is read here and used by gh_api.c, and nothing writes it to the log, to
 * the card or to the page.
 *
 * The favourites are a text file, one "owner/name" a line with " *" behind
 * those the watch looks at, so that a person can edit it.
 */
#include "gh_net.h"

#include "aos_hal.h"

#include <stdio.h>
#include <stdlib.h>
#include <strings.h>

#define K_TOKEN "gh_token"
#define K_LOGIN "gh_login"
#define K_OPTS  "gh_opts"
#define K_EVERY "gh_every"

gh_app_t GH;
static void *s_mx;

void gh_lock(void)
{
    if (s_mx) aos_hal_mutex_lock(s_mx);
}

void gh_unlock(void)
{
    if (s_mx) aos_hal_mutex_unlock(s_mx);
}

static void fav_save(void)
{
    gh_buf_t b = { 0 };
    gh_lock();
    for (int i = 0; i < GH.nfav; i++) gh_buf_printf(&b, "%s%s\n", GH.fav[i].repo, GH.fav[i].watch ? " *" : "");
    GH.ver++;
    gh_unlock();
    char p[160];
    gh_mkdirs(gh_dir());
    snprintf(p, sizeof p, "%.120s/favoritos.txt", gh_dir());
    if (!b.oom) gh_file_write(p, b.p ? b.p : "", b.n, NULL, 0);
    gh_buf_free(&b);
}

static void recent_save(void)
{
    gh_buf_t b = { 0 };
    for (int i = 0; i < GH.nrecent; i++) gh_buf_printf(&b, "%s\n", GH.recent[i]);
    char p[160];
    gh_mkdirs(gh_dir());
    snprintf(p, sizeof p, "%.120s/recientes.txt", gh_dir());
    if (!b.oom) gh_file_write(p, b.p ? b.p : "", b.n, NULL, 0);
    gh_buf_free(&b);
}

/* Each good line of a list file */
static void read_list(const char *name, bool fav)
{
    char p[160];
    snprintf(p, sizeof p, "%.120s/%.30s", gh_dir(), name);
    size_t n;
    char *t = gh_file_read(p, 64 * 1024, &n);
    for (char *l = t; l && *l;) {
        char *e = l + strcspn(l, "\r\n");
        char *nx = e + strspn(e, "\r\n");
        *e = '\0';
        char *star = strchr(l, '*');
        if (star) *star = '\0';
        char r[GH_REPO_MAX];
        if (gh_repo_parse(l, r)) {
            if (fav && GH.nfav < GH_FAV_MAX && gh_fav_find(r) < 0) {
                gh_copy(GH.fav[GH.nfav].repo, GH_REPO_MAX, r);
                GH.fav[GH.nfav++].watch = star != NULL;
            } else if (!fav && GH.nrecent < (int)(sizeof GH.recent / sizeof GH.recent[0])) {
                gh_copy(GH.recent[GH.nrecent++], GH_REPO_MAX, r);
            }
        }
        l = nx;
    }
    gh_free(t);
}

void gh_store_load(void)
{
    if (!s_mx) s_mx = aos_hal_mutex_create();
    memset(&GH, 0, sizeof GH);
    GH.rate = (gh_rate_t){ -1, -1, 0 };
    GH.every = 15;
    aos_hal_pref_get_str(K_TOKEN, GH.token, sizeof GH.token);
    if (!gh_token_valid(GH.token)) memset(GH.token, 0, sizeof GH.token);
    aos_hal_pref_get_str(K_LOGIN, GH.login, sizeof GH.login);
    int32_t v;
    if (aos_hal_pref_get_i32(K_OPTS, &v)) GH.opts = (int)v;
    if (aos_hal_pref_get_i32(K_EVERY, &v) && v >= 5 && v <= 240) GH.every = (int)v;
    read_list("favoritos.txt", true);
    read_list("recientes.txt", false);
}

bool gh_has_token(void)
{
    return GH.token[0] != '\0';
}

gh_tok_kind_t gh_tok_kind(void)
{
    return gh_token_kind(GH.token);
}

bool gh_token_set(const char *t)
{
    while (*t == ' ' || *t == '\n' || *t == '\r' || *t == '\t') t++;
    char k[sizeof GH.token];
    size_t n = strlen(t);
    while (n && (t[n - 1] == ' ' || t[n - 1] == '\n' || t[n - 1] == '\r' || t[n - 1] == '\t')) n--;
    if (n >= sizeof k) return false;
    memcpy(k, t, n);
    k[n] = '\0';
    bool ok = !n || gh_token_valid(k);
    if (ok) {
        gh_lock();
        memset(GH.token, 0, sizeof GH.token);
        gh_copy(GH.token, sizeof GH.token, k);
        GH.login[0] = '\0';
        GH.bad_token = false;
        GH.rate = (gh_rate_t){ -1, -1, 0 };
        GH.ver++;
        gh_unlock();
        if (n) aos_hal_pref_set_str(K_TOKEN, k);
        else aos_hal_pref_erase(K_TOKEN);
        aos_hal_pref_erase(K_LOGIN);
        gh_cache_forget();                  /* it was seen with the other one */
    }
    memset(k, 0, sizeof k);
    return ok;
}

void gh_login_set(const char *l)
{
    if (!*l || !strcmp(l, GH.login)) return;
    gh_lock();
    gh_copy(GH.login, sizeof GH.login, l);
    GH.ver++;
    gh_unlock();
    aos_hal_pref_set_str(K_LOGIN, GH.login);
}

void gh_opts_set(int opts, int every)
{
    gh_lock();
    GH.opts = opts;
    GH.every = every < 5 ? 5 : every > 240 ? 240 : every;
    GH.ver++;
    gh_unlock();
    aos_hal_pref_set_i32(K_OPTS, opts);
    aos_hal_pref_set_i32(K_EVERY, GH.every);
}

int gh_fav_find(const char *repo)
{
    for (int i = 0; i < GH.nfav; i++) if (!strcasecmp(GH.fav[i].repo, repo)) return i;
    return -1;
}

bool gh_fav_set(const char *repo, bool on)
{
    int i = gh_fav_find(repo);
    if (on == (i >= 0)) return true;
    gh_lock();
    if (on && GH.nfav < GH_FAV_MAX) {
        gh_copy(GH.fav[GH.nfav].repo, GH_REPO_MAX, repo);
        GH.fav[GH.nfav++].watch = false;
    } else if (!on) {
        memmove(&GH.fav[i], &GH.fav[i + 1], (size_t)(GH.nfav - i - 1) * sizeof GH.fav[0]);
        GH.nfav--;
    } else {
        gh_unlock();
        return false;
    }
    gh_unlock();
    fav_save();
    return true;
}

void gh_fav_watch(const char *repo, bool on)
{
    int i = gh_fav_find(repo);
    if (i < 0 || GH.fav[i].watch == on) return;
    GH.fav[i].watch = on;
    fav_save();
}

void gh_fav_move(int i, int to)
{
    if (i < 0 || i >= GH.nfav || to < 0 || to >= GH.nfav || i == to) return;
    gh_lock();
    gh_fav_t f = GH.fav[i];
    if (to > i) memmove(&GH.fav[i], &GH.fav[i + 1], (size_t)(to - i) * sizeof f);
    else memmove(&GH.fav[to + 1], &GH.fav[to], (size_t)(i - to) * sizeof f);
    GH.fav[to] = f;
    gh_unlock();
    fav_save();
}

void gh_recent_add(const char *repo)
{
    int max = (int)(sizeof GH.recent / sizeof GH.recent[0]), i = 0;
    while (i < GH.nrecent && strcasecmp(GH.recent[i], repo)) i++;
    if (i == 0 && GH.nrecent) return;
    if (i == GH.nrecent && GH.nrecent < max) GH.nrecent++;
    if (i == max) i = max - 1;
    char r[GH_REPO_MAX];
    gh_copy(r, sizeof r, repo);
    memmove(GH.recent[1], GH.recent[0], (size_t)i * GH_REPO_MAX);
    gh_copy(GH.recent[0], GH_REPO_MAX, r);
    GH.ver++;
    recent_save();
}
