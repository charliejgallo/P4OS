/*
 * P4OS - GitHub client: the rules, with no network and no screen (gh.h).
 *
 * The one that matters most is gh_token_goes(): the token travels to the
 * API's own host and port over TLS and to no other place. A release's file
 * and a job's log answer with a redirect to a storage of another host,
 * whose address is signed: whoever holds that address needs nothing else,
 * and whoever runs that host must not see the token.
 */
#include "gh.h"

#include <stdio.h>
#include <stdlib.h>

/* ---- addresses --------------------------------------------------------------------------------- */

static bool same_host(const char *a, const char *b)
{
    return gh_istarts(a, b) && strlen(a) == strlen(b);
}

bool gh_url_parse(const char *url, gh_url_t *u)
{
    memset(u, 0, sizeof *u);
    const char *h;
    if (gh_istarts(url, "https://")) {
        h = url + 8;
        u->tls = true;
        u->port = 443;
    } else if (gh_istarts(url, "http://")) {
        h = url + 7;
        u->port = 80;
    } else {
        return false;
    }
    size_t n = strcspn(h, "/?#");
    size_t hn = n;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)h[i];
        /* user:pass@host is how an address passes for another one */
        if (c == '@' || c == '\\' || c <= ' ' || c >= 0x7F) return false;
        if (c == ':') {
            if (hn != n) return false;
            hn = i;
        }
    }
    if (!hn || hn >= sizeof u->host) return false;
    memcpy(u->host, h, hn);
    if (hn != n) {
        int port = 0;
        for (size_t i = hn + 1; i < n; i++) {
            if (h[i] < '0' || h[i] > '9' || port > 65535) return false;
            port = port * 10 + h[i] - '0';
        }
        if (port < 1 || port > 65535) return false;
        u->port = port;
    }
    u->path = h + n;
    /* what goes into the request's first line may not start another one */
    for (const char *p = u->path; *p; p++) if ((unsigned char)*p <= ' ' || *p == 0x7F) return false;
    return true;
}

static bool on_api(const char *api, const gh_url_t *u)
{
    gh_url_t a;
    return gh_url_parse(api, &a) && a.tls && u->tls && a.port == u->port && same_host(a.host, u->host);
}

bool gh_token_goes(const char *api, const char *url)
{
    gh_url_t u;
    return gh_url_parse(url, &u) && on_api(api, &u);
}

bool gh_redirect_ok(const char *api, const char *from, const char *to, bool writes)
{
    gh_url_t f, t;
    if (!gh_url_parse(from, &f) || !gh_url_parse(to, &t)) return false;
    if (f.tls && !t.tls) return false;
    return !writes || on_api(api, &t);
}

bool gh_url_join(char *out, size_t n, const char *from, const char *loc)
{
    gh_url_t b;
    if (!gh_url_parse(from, &b)) return false;
    int k;
    if (gh_istarts(loc, "https://") || gh_istarts(loc, "http://")) {
        k = snprintf(out, n, "%s", loc);
    } else if (loc[0] == '/' && loc[1] == '/') {
        k = snprintf(out, n, "%s:%s", b.tls ? "https" : "http", loc);
    } else {
        int origin = (int)(b.path - from);
        size_t dir = strcspn(b.path, "?#");
        while (dir && b.path[dir - 1] != '/') dir--;
        if (loc[0] == '/') k = snprintf(out, n, "%.*s%s", origin, from, loc);
        else k = snprintf(out, n, "%.*s%.*s%s%s", origin, from, (int)dir, b.path, dir ? "" : "/", loc);
    }
    gh_url_t r;
    return k > 0 && (size_t)k < n && gh_url_parse(out, &r);
}

/* ---- the token --------------------------------------------------------------------------------- */

bool gh_token_valid(const char *t)
{
    size_t n = strlen(t);
    if (n < 20 || n > 255) return false;
    for (; *t; t++) {
        if (!((*t >= 'a' && *t <= 'z') || (*t >= 'A' && *t <= 'Z') || (*t >= '0' && *t <= '9') || *t == '_' ||
              *t == '-' || *t == '.')) {
            return false;
        }
    }
    return true;
}

gh_tok_kind_t gh_token_kind(const char *t)
{
    if (!t[0]) return GH_TOK_NONE;
    if (!strncmp(t, "github_pat_", 11)) return GH_TOK_FINE;
    if (!strncmp(t, "ghp_", 4)) return GH_TOK_CLASSIC;
    return GH_TOK_OTHER;
}

/* ---- names and links --------------------------------------------------------------------------- */

static bool name_char(char c, bool repo)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || (repo && (c == '_' || c == '.')) ||
           (!repo && c == '_');
}

/* "owner/name" at p: its length, 0 if it is not one */
static size_t repo_at(const char *p, char out[GH_REPO_MAX])
{
    size_t o = 0;
    while (name_char(p[o], false)) o++;
    if (!o || o > 40 || p[o] != '/') return 0;
    size_t r = 0;
    while (name_char(p[o + 1 + r], true)) r++;
    if (!r || r > 100) return 0;
    size_t used = o + 1 + r;
    size_t keep = used;
    if (r > 4 && !strncmp(p + used - 4, ".git", 4)) keep -= 4;
    const char *name = p + o + 1;
    size_t nl = keep - o - 1;
    if ((nl == 1 && name[0] == '.') || (nl == 2 && name[0] == '.' && name[1] == '.')) return 0;
    gh_ncopy(out, GH_REPO_MAX, p, keep);
    return used;
}

static const char *after_site(const char *s)
{
    static const char *const P[] = { "https://github.com/", "http://github.com/", "https://www.github.com/",
                                     "github.com/", "git@github.com:" };
    for (size_t i = 0; i < sizeof P / sizeof P[0]; i++) if (gh_istarts(s, P[i])) return s + strlen(P[i]);
    return NULL;
}

bool gh_repo_parse(const char *in, char out[GH_REPO_MAX])
{
    while (*in == ' ') in++;
    const char *p = after_site(in);
    bool site = p != NULL;
    if (!p) p = in;
    char tmp[GH_REPO_MAX];
    size_t k = repo_at(p, tmp);
    if (!k) return false;
    const char *e = p + k;
    if (!site) {
        while (*e == ' ' || *e == '/') e++;
        if (*e) return false;
    } else if (*e && *e != '/' && *e != '?' && *e != '#' && *e != ' ') {
        return false;
    }
    gh_copy(out, GH_REPO_MAX, tmp);
    return true;
}

static size_t seg(const char *p)
{
    return strcspn(p, "/?#");
}

static bool digits(const char *p, size_t n)
{
    if (!n || n > 20) return false;
    for (size_t i = 0; i < n; i++) if (p[i] < '0' || p[i] > '9') return false;
    return true;
}

static int hexd(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

/* percent-decoded, up to the query; an escaped NUL or line break is dropped */
static void decode(char *out, size_t n, const char *in, size_t len)
{
    size_t k = 0;
    for (size_t i = 0; i < len && k + 1 < n; i++) {
        char c = in[i];
        if (c == '%' && i + 2 < len && hexd(in[i + 1]) >= 0 && hexd(in[i + 2]) >= 0) {
            c = (char)(hexd(in[i + 1]) * 16 + hexd(in[i + 2]));
            i += 2;
            if ((unsigned char)c < 0x20) continue;
        }
        out[k++] = c;
    }
    while (k && ((unsigned char)out[k - 1] & 0xC0) == 0x80 && k + 1 >= n) k--;
    out[k] = '\0';
}

bool gh_link_parse(const char *url, gh_link_t *l)
{
    memset(l, 0, sizeof *l);
    const char *p = after_site(url);
    if (!p) return false;
    size_t k = repo_at(p, l->repo);
    if (!k) return false;
    /* pages of the site that look like an owner */
    static const char *const NOT[] = { "features/", "topics/", "sponsors/", "orgs/", "settings/", "marketplace/",
                                       "apps/", "users/", "about/", "login/", "search/", "collections/", "notifications/" };
    for (size_t i = 0; i < sizeof NOT / sizeof NOT[0]; i++) if (gh_istarts(l->repo, NOT[i])) return false;
    p += k;
    l->kind = GH_L_REPO;
    if (*p != '/' || !p[1]) return true;
    p++;
    size_t n = seg(p);
    const char *a = p[n] == '/' ? p + n + 1 : p + n;
    size_t an = seg(a);
    if ((n == 6 && !strncmp(p, "issues", 6)) || (n == 4 && !strncmp(p, "pull", 4))) {
        if (!digits(a, an)) return true;
        l->kind = GH_L_ISSUE;
        gh_ncopy(l->arg, sizeof l->arg, a, an);
    } else if (n == 6 && !strncmp(p, "commit", 6)) {
        if (an < 7 || an > 64) return true;
        for (size_t i = 0; i < an; i++) if (hexd(a[i]) < 0) return true;
        l->kind = GH_L_COMMIT;
        gh_ncopy(l->arg, sizeof l->arg, a, an);
    } else if (n == 4 && (!strncmp(p, "blob", 4) || !strncmp(p, "tree", 4))) {
        if (!an) return true;
        decode(l->ref, sizeof l->ref, a, an);
        const char *f = a[an] == '/' ? a + an + 1 : a + an;
        decode(l->arg, sizeof l->arg, f, strcspn(f, "?#"));
        if (p[0] == 'b' && l->arg[0]) l->kind = GH_L_FILE;
    } else if (n == 7 && !strncmp(p, "actions", 7) && !strncmp(a, "runs/", 5)) {
        const char *id = a + 5;
        if (!digits(id, seg(id))) return true;
        l->kind = GH_L_RUN;
        gh_ncopy(l->arg, sizeof l->arg, id, seg(id));
    } else if (n == 8 && !strncmp(p, "releases", 8) && !strncmp(a, "tag/", 4) && a[4]) {
        l->kind = GH_L_RELEASE;
        decode(l->ref, sizeof l->ref, a + 4, strcspn(a + 4, "?#"));
    }
    return true;
}

bool gh_path_join(char *out, size_t n, const char *dir, const char *rel)
{
    char tmp[1024];
    size_t dl = strlen(dir), rl = strcspn(rel, "?#");
    if (rel[0] == '/') dl = 0;
    if (dl + rl + 2 > sizeof tmp || !n) return false;
    memcpy(tmp, dir, dl);
    tmp[dl] = '/';
    decode(tmp + dl + 1, sizeof tmp - dl - 1, rel, rl);
    size_t k = 0;
    out[0] = '\0';
    for (const char *p = tmp; *p;) {
        size_t s = strcspn(p, "/");
        if (s == 2 && p[0] == '.' && p[1] == '.') {
            if (!k) return false;                   /* above the root */
            while (k && out[k - 1] != '/') k--;
            if (k) k--;
            out[k] = '\0';
        } else if (s && !(s == 1 && p[0] == '.')) {
            if (k + s + 2 > n) return false;
            if (k) out[k++] = '/';
            memcpy(out + k, p, s);
            k += s;
            out[k] = '\0';
        }
        p += s;
        while (*p == '/') p++;
    }
    return k > 0;
}

/* ---- paging and the limit ------------------------------------------------------------------------ */

/* <https://api.github.com/...?page=3>; rel="next", <...>; rel="last" */
void gh_link_header(const char *h, int *next, int *last)
{
    *next = *last = 0;
    while (h && *h) {
        const char *lt = strchr(h, '<');
        const char *gt = lt ? strchr(lt, '>') : NULL;
        if (!gt) return;
        int page = 0;
        for (const char *p = lt; p < gt; p++) {
            if ((*p == '?' || *p == '&') && !strncmp(p + 1, "page=", 5)) {
                page = 0;
                for (p += 6; p < gt && *p >= '0' && *p <= '9' && page < 1000000; p++) page = page * 10 + *p - '0';
                p--;
            }
        }
        const char *e = gt + 1;
        while (*e && *e != ',') e++;
        const char *rel = gh_imem(gt, (size_t)(e - gt), "rel=\"");
        if (rel) {
            if (!strncmp(rel + 5, "next\"", 5)) *next = page;
            if (!strncmp(rel + 5, "last\"", 5)) *last = page;
        }
        h = *e ? e + 1 : e;
    }
}

gh_err_t gh_classify(int status, int left, int retry_after, const char *body, size_t n)
{
    if (status >= 200 && status < 400) return GH_E_NONE;
    if (status == 401) return GH_E_AUTH;
    if (status == 403 || status == 429) {
        if (retry_after > 0) return GH_E_SLOW;
        if (left == 0) return GH_E_LIMIT;
        if (gh_imem(body, n, "secondary rate limit")) return GH_E_SLOW;
        if (gh_imem(body, n, "rate limit exceeded") || status == 429) return GH_E_LIMIT;
        return GH_E_FORBIDDEN;
    }
    if (status == 404) return GH_E_NOTFOUND;
    if (status == 410) return GH_E_GONE;
    if (status >= 500) return GH_E_SERVER;
    return status >= 400 ? GH_E_INVALID : GH_E_PROTO;
}

int gh_watch_every(int n, bool token, int asked_min, int hint)
{
    if (n < 1) n = 1;
    if (asked_min < 1) asked_min = 1;
    int s = asked_min * 60;
    int budget = token ? 1000 : 24;             /* requests an hour, of 5000 and of 60 */
    int least = (n * 3600 + budget - 1) / budget;
    if (s < least) s = least;
    if (s < hint) s = hint;
    return s > 86400 ? 86400 : s;
}
