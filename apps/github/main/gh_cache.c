/*
 * P4OS - GitHub client: the answers kept (gh_net.h), and files.
 *
 * On the card, one file per address in <data>/github/cache, named by its
 * hash: a header of four lines (what it is, the address, the ETag, the
 * numbers) and the body. The address is compared on reading, so two with
 * the same hash only push each other out. In memory, the last MEM_N that
 * fit in MEM_MAX, whichever the mode.
 */
#include "gh_net.h"

#include "aos_hal.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define MEM_N    40
#define MEM_MAX  (3u << 20)
#define CARD_ONE (1u << 20)         /* one answer larger than this is not kept there */
#define MAGIC    "GHC1"

typedef struct {
    char    *url;
    gh_ent_t e;
    uint32_t used;
} mem_t;

static mem_t s_m[MEM_N];
static uint32_t s_clock;
static size_t s_bytes;

uint32_t gh_now(void)
{
    return aos_hal_time_is_valid() ? (uint32_t)time(NULL) : 0;
}

const char *gh_dir(void)
{
    static char d[96];
    snprintf(d, sizeof d, "%s/github", aos_hal_path_data());
    return d;
}

void gh_mkdirs(const char *path)
{
    char p[256];
    gh_copy(p, sizeof p, path);
    for (char *s = p + 1; *s; s++) {
        if (*s != '/') continue;
        *s = '\0';
        mkdir(p, 0775);
        *s = '/';
    }
    mkdir(p, 0775);
}

char *gh_file_read(const char *path, size_t max, size_t *n)
{
    *n = 0;
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = len >= 0 && (size_t)len <= max ? gh_alloc((size_t)len + 1) : NULL;
    if (b) *n = fread(b, 1, (size_t)len, f);
    if (b && *n != (size_t)len) {
        gh_free(b);
        b = NULL;
        *n = 0;
    }
    fclose(f);
    return b;
}

bool gh_file_write(const char *path, const char *a, size_t an, const char *b, size_t bn)
{
    char tmp[300];
    snprintf(tmp, sizeof tmp, "%.290s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return false;
    bool ok = fwrite(a, 1, an, f) == an && (!bn || fwrite(b, 1, bn, f) == bn);
    ok = !fclose(f) && ok;
    if (ok) {
        unlink(path);
        ok = !rename(tmp, path);
    }
    if (!ok) unlink(tmp);
    return ok;
}

static void path_of(char *o, size_t n, const char *url)
{
    snprintf(o, n, "%.120s/cache/%08lx", gh_dir(), (unsigned long)gh_hash(url));
}

/* ---- in memory (under the lock) ---- */

static void drop(mem_t *m)
{
    if (!m->url) return;
    s_bytes -= m->e.len;
    gh_free(m->url);
    gh_free(m->e.body);
    memset(m, 0, sizeof *m);
}

static mem_t *find(const char *url)
{
    for (int i = 0; i < MEM_N; i++) if (s_m[i].url && !strcmp(s_m[i].url, url)) return &s_m[i];
    return NULL;
}

static void keep(const char *url, const gh_ent_t *e)
{
    if (e->len > MEM_MAX / 2) return;
    gh_lock();
    mem_t *m = find(url);
    if (m) drop(m);
    m = NULL;
    for (int i = 0; i < MEM_N && !m; i++) if (!s_m[i].url) m = &s_m[i];
    while (!m || s_bytes + e->len > MEM_MAX) {
        mem_t *old = NULL;
        for (int i = 0; i < MEM_N; i++) if (s_m[i].url && (!old || s_m[i].used < old->used)) old = &s_m[i];
        if (!old) break;
        drop(old);
        if (!m) m = old;
    }
    if (m) {
        m->e = *e;
        m->e.body = gh_strndup(e->body, e->len);
        m->url = gh_strdup(url);
        m->used = ++s_clock;
        s_bytes += e->len;
        if (!m->e.body || !m->url) {
            if (!m->url) {
                gh_free(m->e.body);
                s_bytes -= e->len;
                memset(m, 0, sizeof *m);
            } else {
                drop(m);
            }
        }
    }
    gh_unlock();
}

/* ---- both ---- */

bool gh_cache_get(const char *url, bool card, gh_ent_t *e)
{
    memset(e, 0, sizeof *e);
    gh_lock();
    mem_t *m = find(url);
    if (m) {
        *e = m->e;
        e->body = gh_strndup(m->e.body, m->e.len);
        m->used = ++s_clock;
    }
    gh_unlock();
    if (m) return e->body != NULL;
    if (!card) return false;
    char p[200];
    path_of(p, sizeof p, url);
    size_t n;
    char *t = gh_file_read(p, CARD_ONE + 4096, &n);
    if (!t) return false;
    char *l[4], *q = t;
    int k = 0;
    for (; k < 4; k++) {
        char *nl = memchr(q, '\n', n - (size_t)(q - t));
        if (!nl) break;
        *nl = '\0';
        l[k] = q;
        q = nl + 1;
    }
    if (k == 4 && !strcmp(l[0], MAGIC) && !strcmp(l[1], url) && strlen(l[2]) < sizeof e->etag) {
        gh_copy(e->etag, sizeof e->etag, l[2]);
        char *z = l[3];
        e->next = (int)strtol(z, &z, 10);
        e->last = (int)strtol(z, &z, 10);
        e->at = (uint32_t)strtoul(z, &z, 10);
        size_t want = (size_t)strtoul(z, &z, 10);
        e->len = n - (size_t)(q - t);
        if (want == e->len) {                   /* or the card went out half way */
            e->body = t;
            memmove(t, q, e->len);
            t[e->len] = '\0';
            keep(url, e);
            return true;
        }
    }
    gh_free(t);
    memset(e, 0, sizeof *e);
    return false;
}

static void to_card(const char *url, const gh_ent_t *e)
{
    if (e->len > CARD_ONE || strchr(url, '\n')) return;
    char p[200];
    snprintf(p, sizeof p, "%.120s/cache", gh_dir());
    gh_mkdirs(p);
    path_of(p, sizeof p, url);
    gh_buf_t h = { 0 };
    gh_buf_printf(&h, MAGIC "\n%s\n%s\n%d %d %lu %lu\n", url, e->etag, e->next, e->last, (unsigned long)e->at, (unsigned long)e->len);
    if (!h.oom) gh_file_write(p, h.p, h.n, e->body, e->len);
    gh_buf_free(&h);
}

void gh_cache_put(const char *url, bool card, const char *body, size_t n, const gh_res_t *rs)
{
    gh_ent_t e = { .body = (char *)body, .len = n, .next = rs->next, .last = rs->last, .at = gh_now() };
    gh_copy(e.etag, sizeof e.etag, rs->etag);
    keep(url, &e);
    if (card) to_card(url, &e);
}

void gh_cache_touch(const char *url, bool card, const gh_ent_t *e)
{
    gh_ent_t k = *e;
    k.at = gh_now();
    keep(url, &k);
    if (card) to_card(url, &k);
}

void gh_cache_forget(void)
{
    gh_lock();
    for (int i = 0; i < MEM_N; i++) drop(&s_m[i]);
    s_bytes = 0;
    gh_unlock();
}

typedef struct {
    char     name[24];
    uint32_t at, size;
} file_t;

static int older(const void *a, const void *b)
{
    const file_t *x = a, *y = b;
    return x->at < y->at ? -1 : x->at > y->at;
}

void gh_cache_trim(uint32_t max)
{
    enum { N = 1200 };
    char d[140], p[200];
    snprintf(d, sizeof d, "%.120s/cache", gh_dir());
    DIR *dir = opendir(d);
    if (!dir) return;
    file_t *f = gh_alloc(N * sizeof *f);
    int n = 0;
    uint64_t sum = 0;
    struct dirent *e;
    while (f && n < N && (e = readdir(dir))) {
        if (e->d_name[0] == '.' || strlen(e->d_name) >= sizeof f->name) continue;
        snprintf(p, sizeof p, "%.140s/%.40s", d, e->d_name);
        struct stat st;
        if (stat(p, &st) || S_ISDIR(st.st_mode)) continue;
        gh_copy(f[n].name, sizeof f->name, e->d_name);
        f[n].at = (uint32_t)st.st_mtime;
        f[n].size = (uint32_t)st.st_size;
        sum += f[n++].size;
    }
    closedir(dir);
    if (n && (sum > max || n == N)) {
        qsort(f, (size_t)n, sizeof *f, older);
        for (int i = 0; i < n && (sum > max || (n == N && i < N / 4)); i++) {
            snprintf(p, sizeof p, "%.140s/%.24s", d, f[i].name);
            unlink(p);
            sum -= f[i].size;
        }
    }
    gh_free(f);
}
