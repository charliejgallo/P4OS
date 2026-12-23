/*
 * P4OS - GitHub client: HTTP/1.1 over the HAL's connection.
 *
 * aos_hal_http_* gives the body and the status; this API lives as much in
 * its headers (the ETag, the pages, what is left of the hour), and its
 * redirects lead to other hosts, where the token must not go. So this is
 * the app's own client over aos_tls.c, as Cartero's, in a thread of the
 * app's.
 *
 * The rule about the token is one line, in request(): each hop asks
 * gh_token_goes() again with the address it is about to be sent to. There
 * is no other place that writes it.
 *
 * TLS is the HAL's, with its store of authorities: a certificate that
 * cannot be verified is refused, and there is no switch for that.
 */
#include "gh_net.h"

#include "aos_hal.h"
#define tinfl_decompress gh_tinfl_decompress
#include "../third/tinfl.h"

#include <stdio.h>
#include <stdlib.h>
#include <strings.h>

typedef struct aos_tls aos_tls_t;
aos_tls_t *aos_tls_new(void);
void aos_tls_free(aos_tls_t *c);
int  aos_tls_open(aos_tls_t *c, const char *host, int port, unsigned flags, int timeout_ms, char *why, size_t why_n);
bool aos_tls_send(aos_tls_t *c, const void *buf, int len, int timeout_ms);
int  aos_tls_recv(aos_tls_t *c, void *buf, int max, int timeout_ms);
#define TLS_ENCRYPT  0x01u
#define TLS_NODELAY  0x02u
#define TLS_TIMEOUT  (-2)

#define HDR_MAX   (16 * 1024)
#define BLOCK     8192
#define SLICE_MS  200
#define KEEP_MS   20000
#define MAX_HOPS  5
#define LOC_MAX   4096

/* The fake server of the simulator and of the tests (tools/fake_github_api.py).
 * The board's build has one address and no way to change it. */
#if defined(AOS_SIM) || defined(AOS_SIM_BUILTIN) || defined(GH_HOST_TEST)
static const char *base(const char *env, const char *real)
{
    const char *e = getenv(env);
    return e && *e ? e : real;
}
const char *gh_api_base(void) { return base("GH_SIM_API", "https://api.github.com"); }
const char *gh_raw_base(void) { return base("GH_SIM_RAW", "https://raw.githubusercontent.com"); }
#else
const char *gh_api_base(void) { return "https://api.github.com"; }
const char *gh_raw_base(void) { return "https://raw.githubusercontent.com"; }
#endif

void gh_http_close(gh_conn_t *cc)
{
    if (cc->c) aos_tls_free(cc->c);
    cc->c = NULL;
}

void gh_res_free(gh_res_t *rs)
{
    gh_free(rs->body);
    gh_free(rs->location);
    memset(rs, 0, sizeof *rs);
}

static bool fail(gh_res_t *rs, gh_err_t e, const char *why)
{
    rs->err = e;
    gh_copy(rs->why, sizeof rs->why, why);
    return false;
}

/* ---- the body ----------------------------------------------------------------------------------- */

/* An answer that comes compressed. GitHub's lists repeat themselves so much
 * (the whole of who uploaded it, in each file of a release) that they take
 * fifteen times less on the way; nothing is longer than 'max' once open. */
typedef struct {
    tinfl_decompressor d;
    uint8_t dict[TINFL_LZ_DICT_SIZE];
    size_t  at;
    int     st;                 /* 0..9 gzip's fixed header, then its optional parts, GZ_BODY, GZ_DONE */
    int     flg, left;
} gz_t;

enum { GZ_XLEN = 10, GZ_XLEN2, GZ_EXTRA, GZ_NAME, GZ_NOTE, GZ_CRC, GZ_BODY, GZ_DONE };

typedef struct {
    char  *p;
    size_t len, cap, max;
    bool   tail, cut, big, oom, bad;
    gz_t  *gz;
    /* chunked */
    bool   ck;
    int    st;                  /* 0 the size's line, 1 data, 2 the line after it, 3 done */
    size_t left;
    char   line[20];
    int    ll;
} in_t;

static void add(in_t *b, const char *s, size_t n)
{
    if (b->big || b->oom || !n) return;
    if (b->len + n > b->max) {
        if (!b->tail) {
            b->big = true;
            return;
        }
        /* keep the end: half of it goes at a time, so each byte moves once
         * or twice however long the answer is */
        b->cut = true;
        if (n >= b->max / 2) {
            s += n - b->max / 2;
            n = b->max / 2;
            b->len = 0;
        } else {
            size_t keep = b->max / 2;
            if (keep > b->len) keep = b->len;
            memmove(b->p, b->p + b->len - keep, keep);
            b->len = keep;
        }
    }
    if (b->len + n + 1 > b->cap) {
        size_t c = b->cap ? b->cap : 16384;
        /* past half a mega not by doubling: there may be no block that large */
        while (c < b->len + n + 1) c += c < 512 * 1024 ? c : 256 * 1024;
        if (c > b->max + 1) c = b->max + 1;
        char *p = gh_realloc(b->p, c);
        if (!p) {
            b->oom = true;
            return;
        }
        b->p = p;
        b->cap = c;
    }
    memcpy(b->p + b->len, s, n);
    b->len += n;
}

/* The next part of the header there is, after the one numbered 'k' */
static void gz_next(gz_t *z, int k)
{
    z->left = 2;
    z->st = k < GZ_XLEN && (z->flg & 4) ? GZ_XLEN : k < GZ_NAME && (z->flg & 8) ? GZ_NAME :
            k < GZ_NOTE && (z->flg & 16) ? GZ_NOTE : k < GZ_CRC && (z->flg & 2) ? GZ_CRC : GZ_BODY;
}

static void put(in_t *b, const char *s, size_t n)
{
    gz_t *z = b->gz;
    if (!z) {
        add(b, s, n);
        return;
    }
    for (; n && z->st < GZ_BODY && !b->bad; s++, n--) {
        static const uint8_t M[] = { 0x1F, 0x8B, 8 };
        uint8_t c = (uint8_t)*s;
        if (z->st < 3 && c != M[z->st]) b->bad = true;
        if (z->st == 3) z->flg = c;
        switch (z->st) {
        default: z->st++; break;
        case 9: gz_next(z, 9); break;
        case GZ_XLEN:
            z->left = c;
            z->st = GZ_XLEN2;
            break;
        case GZ_XLEN2:
            z->left |= c << 8;
            z->st = GZ_EXTRA;
            if (!z->left) gz_next(z, GZ_EXTRA);
            break;
        case GZ_EXTRA:
        case GZ_CRC: if (!--z->left) gz_next(z, z->st); break;
        case GZ_NAME:
        case GZ_NOTE: if (!c) gz_next(z, z->st); break;
        }
    }
    while (z->st == GZ_BODY && !b->bad && !b->big && !b->oom) {
        size_t in = n, out = TINFL_LZ_DICT_SIZE - z->at;
        tinfl_status r = tinfl_decompress(&z->d, (const mz_uint8 *)s, &in, z->dict, z->dict + z->at, &out, TINFL_FLAG_HAS_MORE_INPUT);
        s += in;
        n -= in;
        add(b, (const char *)z->dict + z->at, out);
        z->at = (z->at + out) & (TINFL_LZ_DICT_SIZE - 1);
        if (r == TINFL_STATUS_DONE) z->st = GZ_DONE;        /* its check is left: TLS has done that */
        else if (r < 0) b->bad = true;
        else if (r == TINFL_STATUS_NEEDS_MORE_INPUT && !n) break;
    }
}

static int hex(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

/* false when the last chunk went by, or when it makes no sense (st -1) */
static bool feed(in_t *b, const char *s, size_t n)
{
    if (!b->ck) {
        put(b, s, n);
        return true;
    }
    for (size_t i = 0; i < n;) {
        if (b->st == 1) {
            size_t k = n - i < b->left ? n - i : b->left;
            put(b, s + i, k);
            i += k;
            b->left -= k;
            if (!b->left) b->st = 2;
        } else if (b->st == 2) {
            if (s[i++] == '\n') b->st = 0;
        } else {
            char c = s[i++];
            if (c != '\n') {
                if (b->ll < (int)sizeof b->line) b->line[b->ll++] = c;
                continue;
            }
            size_t v = 0;
            int k = 0;
            for (; k < b->ll && k < 8 && hex(b->line[k]) >= 0; k++) v = v * 16 + (size_t)hex(b->line[k]);
            b->ll = 0;
            if (!k || v > 0x7FFFFFFF) {
                b->st = -1;
                return false;
            }
            if (!v) {
                b->st = 3;
                return false;
            }
            b->left = v;
            b->st = 1;
        }
    }
    return true;
}

/* ---- the headers ----------------------------------------------------------------------------------- */

static const char *header(const char *h, const char *name, size_t *n)
{
    size_t k = strlen(name);
    for (const char *p = strstr(h, "\r\n"); p && p[2]; p = strstr(p + 2, "\r\n")) {
        const char *l = p + 2;
        if (strncasecmp(l, name, k) || l[k] != ':') continue;
        l += k + 1;
        while (*l == ' ' || *l == '\t') l++;
        const char *e = strstr(l, "\r\n");
        *n = e ? (size_t)(e - l) : strlen(l);
        while (*n && (l[*n - 1] == ' ' || l[*n - 1] == '\t')) (*n)--;
        return l;
    }
    *n = 0;
    return NULL;
}

static int num(const char *h, const char *name, int none)
{
    size_t n;
    const char *v = header(h, name, &n);
    if (!v || !n || *v < '0' || *v > '9') return none;
    int r = 0;
    for (size_t i = 0; i < n && v[i] >= '0' && v[i] <= '9'; i++) {
        if (r > 214748363) return INT32_MAX;
        r = r * 10 + v[i] - '0';
    }
    return r;
}

/* 1 done; 0 a kept connection was dead (nothing came: try a fresh one); -1 failed */
static int request(gh_conn_t *cc, const gh_req_t *rq, const char *url, const gh_url_t *u, bool first, bool reused,
                   uint64_t deadline, gh_res_t *rs, char **loc)
{
    bool api = gh_token_goes(gh_api_base(), url);           /* it is the API itself */
    gh_buf_t q = { 0 };
    gh_buf_str(&q, first ? rq->method : "GET");
    gh_buf_str(&q, " ");
    if (*u->path != '/') gh_buf_str(&q, "/");
    for (const char *p = u->path; *p && *p != '#'; p++) {
        if ((unsigned char)*p <= ' ') gh_buf_printf(&q, "%%%02X", (unsigned char)*p);
        else gh_buf_add(&q, p, 1);
    }
    gh_buf_str(&q, " HTTP/1.1\r\nHost: ");
    gh_buf_str(&q, u->host);
    if (u->port != (u->tls ? 443 : 80)) gh_buf_printf(&q, ":%d", u->port);
    gh_buf_str(&q, "\r\nUser-Agent: P4OS-app\r\nConnection: keep-alive\r\nAccept-Encoding: ");
    gh_buf_str(&q, api && !rq->tail ? "gzip" : "identity");
    gh_buf_str(&q, "\r\nAccept: ");
    gh_buf_str(&q, api ? rq->accept ? rq->accept : "application/vnd.github+json" : "*/*");
    gh_buf_str(&q, "\r\n");
    if (api) gh_buf_str(&q, "X-GitHub-Api-Version: " GH_API_VERSION "\r\n");
    rs->auth = false;
    if (rq->token && *rq->token && gh_token_valid(rq->token) && gh_token_goes(gh_api_base(), url)) {
        gh_buf_printf(&q, "Authorization: Bearer %s\r\n", rq->token);
        rs->auth = true;
    }
    if (first && rq->etag && *rq->etag) gh_buf_printf(&q, "If-None-Match: %s\r\n", rq->etag);
    else if (first && rq->since && *rq->since) gh_buf_printf(&q, "If-Modified-Since: %s\r\n", rq->since);
    bool body = first && rq->body;
    if (body) gh_buf_printf(&q, "Content-Type: application/json; charset=utf-8\r\nContent-Length: %u\r\n", (unsigned)strlen(rq->body));
    else if (first && strcmp(rq->method, "GET")) gh_buf_str(&q, "Content-Length: 0\r\n");
    gh_buf_str(&q, "\r\n");
    if (body) gh_buf_str(&q, rq->body);
    bool oom = q.oom;
    uint64_t t = aos_hal_uptime_ms();
    bool sent = !oom && aos_tls_send(cc->c, q.p, (int)q.n, (int)(deadline > t ? deadline - t : 1));
    if (q.p) memset(q.p, 0, q.n);           /* the token was in there */
    gh_buf_free(&q);
    if (!sent) {
        if (reused && !oom) return 0;
        fail(rs, oom ? GH_E_MEM : GH_E_NET, oom ? "no memory for the request" : "the request could not be sent");
        return -1;
    }

    char *h = gh_alloc(HDR_MAX + 1), *e = NULL;
    char *blk = gh_alloc(BLOCK);
    if (!h || !blk) {
        gh_free(h);
        gh_free(blk);
        fail(rs, GH_E_MEM, "no memory for the answer");
        return -1;
    }
    int hl = 0, rc = -1;
    in_t b = { .max = rq->max_body ? rq->max_body : 3u << 20, .tail = rq->tail };
    bool keep = false;
    for (;;) {
        while (!e) {
            if (rq->stop && *rq->stop) {
                fail(rs, GH_E_STOPPED, "stopped");
                goto out;
            }
            if (aos_hal_uptime_ms() > deadline) {
                fail(rs, GH_E_NET, "no answer in time");
                goto out;
            }
            if (hl >= HDR_MAX) {
                fail(rs, GH_E_PROTO, "the headers are too long");
                goto out;
            }
            int n = aos_tls_recv(cc->c, h + hl, HDR_MAX - hl, SLICE_MS);
            if (n == TLS_TIMEOUT) continue;
            if (n <= 0) {
                if (!hl && reused) rc = 0;
                else fail(rs, GH_E_NET, hl ? "the answer was cut short" : "the server closed the connection");
                goto out;
            }
            for (int i = hl; i < hl + n; i++) if (!h[i]) h[i] = ' ';
            hl += n;
            h[hl] = '\0';
            e = strstr(h, "\r\n\r\n");
        }
        if (strncmp(h, "HTTP/1.", 7) || h[8] != ' ') {
            fail(rs, GH_E_PROTO, "the answer is not HTTP");
            goto out;
        }
        rs->status = atoi(h + 9);
        if (rs->status < 100 || rs->status > 199) break;
        int k = (int)(e - h) + 4;           /* "100 Continue": the next one */
        memmove(h, h + k, (size_t)(hl - k) + 1);
        hl -= k;
        e = strstr(h, "\r\n\r\n");
    }
    int he = (int)(e - h) + 4;
    /* what came of the body with them, before the headers are cut at their end */
    int extra = hl - he;
    char *ex = NULL;
    if (extra > 0) {
        ex = gh_alloc((size_t)extra);
        if (!ex) {
            fail(rs, GH_E_MEM, "no memory for the answer");
            goto out;
        }
        memcpy(ex, h + he, (size_t)extra);
    }
    e[2] = '\0';

    size_t n;
    const char *v;
    v = header(h, "ETag", &n);
    if (n < sizeof rs->etag) gh_ncopy(rs->etag, sizeof rs->etag, v ? v : "", n);
    v = header(h, "Last-Modified", &n);
    if (n < sizeof rs->modified) gh_ncopy(rs->modified, sizeof rs->modified, v ? v : "", n);
    if (api) {
        v = header(h, "Link", &n);
        if (v) {
            char *l = gh_strndup(v, n);
            if (l) gh_link_header(l, &rs->next, &rs->last);
            gh_free(l);
        }
        v = header(h, "X-RateLimit-Resource", &n);
        if (!v || (n == 4 && !strncasecmp(v, "core", 4))) {
            rs->rate.limit = num(h, "X-RateLimit-Limit", -1);
            rs->rate.reset = (uint32_t)num(h, "X-RateLimit-Reset", 0);
        }
        rs->rate.left = num(h, "X-RateLimit-Remaining", -1);
        rs->retry_after = num(h, "Retry-After", 0);
        rs->poll = num(h, "X-Poll-Interval", 0);
    }
    v = header(h, "Location", &n);
    if (v && n && n < LOC_MAX && rs->status >= 300 && rs->status < 400 && rs->status != 304) *loc = gh_strndup(v, n);

    int clen = num(h, "Content-Length", -1);
    v = header(h, "Transfer-Encoding", &n);
    b.ck = v && n >= 7 && !strncasecmp(v + n - 7, "chunked", 7);
    v = header(h, "Connection", &n);
    keep = h[7] == '1' && !(v && !strncasecmp(v, "close", 5));
    bool none = !strcmp(first ? rq->method : "GET", "HEAD") || rs->status == 204 || rs->status == 205 || rs->status == 304;
    if (none) b.ck = false, clen = 0;
    if (!b.ck && clen < 0) keep = false;
    if (*loc) b.max = 65536, b.tail = true;     /* a redirect's own page is not wanted */
    if (!b.tail && clen > 0 && (size_t)clen > b.max) b.big = true;
    v = header(h, "Content-Encoding", &n);
    if (v && n && !none && !b.tail && !b.big) {
        if (n != 4 || strncasecmp(v, "gzip", 4)) b.bad = true;
        else if (!(b.gz = gh_alloc(sizeof *b.gz))) b.oom = true;
        else tinfl_init(&b.gz->d);
    }

    size_t got = 0;
    bool more = !b.big && !b.bad && !b.oom;
    if (more && extra > 0) {
        got = (size_t)extra;
        if (!none) more = feed(&b, ex, (size_t)extra);
    }
    gh_free(ex);
    uint64_t last = aos_hal_uptime_ms();
    while (more && !b.big && !b.oom && !b.bad && !(!b.ck && clen >= 0 && got >= (size_t)clen)) {
        if (rq->stop && *rq->stop) {
            keep = false;
            fail(rs, GH_E_STOPPED, "stopped");
            goto out;
        }
        /* a long answer may take as long as it needs while it keeps coming */
        if (aos_hal_uptime_ms() - last > 20000) {
            keep = false;
            fail(rs, GH_E_NET, "the answer stopped half way");
            goto out;
        }
        int r = aos_tls_recv(cc->c, blk, BLOCK, SLICE_MS);
        if (r == TLS_TIMEOUT) continue;
        if (r <= 0) {
            keep = false;
            if (b.ck || clen >= 0) {
                fail(rs, GH_E_NET, "the answer was cut short");
                goto out;
            }
            break;
        }
        last = aos_hal_uptime_ms();
        got += (size_t)r;
        if (rq->got) *rq->got = (uint32_t)got;
        more = feed(&b, blk, (size_t)r);
    }
    if (b.gz && b.gz->st && b.gz->st != GZ_DONE && !b.big && !b.oom) b.bad = true;
    if (b.oom || b.big || b.bad || b.st < 0) {
        keep = false;
        fail(rs, b.oom ? GH_E_MEM : b.big ? GH_E_BIG : GH_E_PROTO,
             b.oom ? "no memory for the answer" : b.big ? "the answer is too long" : "the answer makes no sense");
        goto out;
    }
    if (!b.p) b.p = gh_alloc(1);
    if (!b.p) {
        fail(rs, GH_E_MEM, "no memory for the answer");
        goto out;
    }
    b.p[b.len] = '\0';
    gh_free(rs->body);
    rs->body = b.p;
    rs->len = b.len;
    rs->cut = b.cut;
    b.p = NULL;
    rc = 1;
out:
    gh_free(b.p);
    gh_free(b.gz);
    gh_free(h);
    gh_free(blk);
    if (keep && rc == 1) cc->at = aos_hal_uptime_ms();
    else gh_http_close(cc);
    return rc;
}

bool gh_http(gh_conn_t *cc, const gh_req_t *rq, gh_res_t *rs)
{
    memset(rs, 0, sizeof *rs);
    rs->rate = (gh_rate_t){ -1, -1, 0 };
    bool writes = strcmp(rq->method, "GET") && strcmp(rq->method, "HEAD");
    uint64_t deadline = aos_hal_uptime_ms() + (uint64_t)(rq->timeout_s > 0 ? rq->timeout_s : 25) * 1000;
    char *url = gh_strdup(rq->url);
    if (!url) return fail(rs, GH_E_MEM, "no memory");
    bool ok = false;
    for (;;) {
        gh_url_t u;
        if (!gh_url_parse(url, &u)) {
            fail(rs, rs->hops ? GH_E_REDIRECT : GH_E_PROTO, "the address is not one");
            break;
        }
        if (rq->stop && *rq->stop) {
            fail(rs, GH_E_STOPPED, "stopped");
            break;
        }
        /* a kept connection may have died without saying: reading again is
         * harmless, and writing twice is not, so a write opens its own */
        bool reuse = cc->c && !writes && cc->port == u.port && cc->tls == u.tls && !strcmp(cc->host, u.host) &&
                     aos_hal_uptime_ms() - cc->at < KEEP_MS;
        char *loc = NULL;
        int rc = 0;
        if (reuse) rc = request(cc, rq, url, &u, !rs->hops, true, deadline, rs, &loc);
        if (!rc) {
            gh_http_close(cc);
            aos_tls_t *c = aos_tls_new();
            char why[120] = "";
            uint64_t t = aos_hal_uptime_ms();
            int left = (int)(deadline > t ? deadline - t : 1);
            int r = c ? aos_tls_open(c, u.host, u.port, (u.tls ? TLS_ENCRYPT : 0) | TLS_NODELAY, left < 15000 ? left : 15000,
                                     why, sizeof why) : AOS_HTTP_ERR_MEM;
            if (r) {
                if (c) aos_tls_free(c);
                fail(rs, r == AOS_HTTP_ERR_SIN_HORA ? GH_E_CLOCK : r == AOS_HTTP_ERR_TLS ? GH_E_TLS :
                         r == AOS_HTTP_ERR_MEM ? GH_E_MEM : GH_E_NET, why[0] ? why : "no connection");
                break;
            }
            cc->c = c;
            gh_copy(cc->host, sizeof cc->host, u.host);
            cc->port = u.port;
            cc->tls = u.tls;
            rc = request(cc, rq, url, &u, !rs->hops, false, deadline, rs, &loc);
        }
        if (rc <= 0) {
            if (!rc) fail(rs, GH_E_NET, "the server closed the connection");
            gh_free(loc);
            break;
        }
        if (loc) {
            char *to = gh_alloc(LOC_MAX);
            bool good = to && gh_url_join(to, LOC_MAX, url, loc) && gh_redirect_ok(gh_api_base(), url, to, writes);
            gh_free(loc);
            if (!good || (writes && rs->status != 307 && rs->status != 308) || (!rq->no_follow && rs->hops >= MAX_HOPS)) {
                gh_free(to);
                fail(rs, GH_E_REDIRECT, rs->hops >= MAX_HOPS ? "too many redirects" : "a redirect that is not followed");
                break;
            }
            if (rq->no_follow) {
                rs->location = to;
                ok = true;
                break;
            }
            /* a write sent again to where the API moved it: its method and body
             * go too, which only happens on the API's own host */
            if (writes) {
                gh_free(to);
                fail(rs, GH_E_REDIRECT, "the repository has moved: open it by its new name");
                break;
            }
            gh_free(url);
            url = to;
            rs->hops++;
            continue;
        }
        rs->err = rs->status == 304 ? GH_E_NONE : gh_classify(rs->status, rs->rate.left, rs->retry_after, rs->body, rs->len);
        ok = rs->err == GH_E_NONE;
        if (!ok) snprintf(rs->why, sizeof rs->why, "HTTP %d", rs->status);
        break;
    }
    gh_free(url);
    return ok;
}
