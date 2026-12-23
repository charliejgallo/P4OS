/*
 * P4OS - GitHub client: the jobs (gh_net.h).
 *
 * A screen asks for something and goes on; one of two threads gets it and
 * the LVGL timer hands it back (gh_jobs_tick). A screen that closes drops
 * what it had asked for. Two threads, so that pictures, which are slow and
 * many, never stand before the text a person is waiting for; the second
 * one also does the background watch.
 *
 * What a GET answers with, in this order: what is kept if it is recent,
 * what GitHub says (asked with the ETag of what is kept), and what is kept
 * however old when asking did not work, marked 'stale' and with the
 * reason, so a screen shows both.
 */
#include "gh_net.h"

#include "aos_hal.h"

#include <stdio.h>
#include <stdlib.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#define FRESH_S      600        /* without a token: 60 requests an hour, and a 304 is one */
#define FRESH_TOK_S  60
#define CACHE_CARD   (8u << 20)
#define TEXT_MAX     (2u << 20)
#define JSON_MAX     (3u << 20)
#define IMG_MAX      (4u << 20)
#define ROOM_LEFT    (700u << 10)       /* for the rest of the system while a picture is decoded */
#define STACK        (24 * 1024)        /* the check of a certificate takes 7 KB */

static struct {
    gh_job_t *head;             /* in order of arrival, all states */
    volatile bool quit;
    volatile int  alive;
    volatile bool wstop;        /* the watch's own */
    volatile bool quiet;
    uint64_t last_write;
} A;

void gh_job_free(gh_job_t *j)
{
    if (!j) return;
    gh_free(j->url);
    gh_free(j->body);
    gj_free(j->doc);
    gh_free(j->text);
    gh_free(j->location);
    if (j->px) aos_hal_image_free(j->px);
    gh_free(j);
}

/* ---- in the threads ---- */

static void job_fail(gh_job_t *j, gh_err_t e, const gh_res_t *rs)
{
    j->err = e;
    if (!rs) return;
    j->status = rs->status;
    j->retry_after = rs->retry_after;
    gh_copy(j->why, sizeof j->why, rs->why);
    /* GitHub says why in "message", and in "errors" what was wrong with it */
    if (rs->body && rs->len && rs->len < 65536 && *rs->body == '{') {
        gj_doc_t *d = gj_parse(gh_strndup(rs->body, rs->len), rs->len);
        const char *m = d ? gj_s(gj_root(d), "message") : "";
        if (*m) gh_copy(j->why, sizeof j->why, m);
        gj_free(d);
    }
}

static void note_rate(const gh_res_t *rs, bool auth)
{
    gh_lock();
    if (auth == gh_has_token()) {
        if (rs->rate.limit > 0) GH.rate.limit = rs->rate.limit;
        if (rs->rate.limit > 0 && rs->rate.left >= 0) GH.rate.left = rs->rate.left;
        if (rs->rate.limit > 0 && rs->rate.reset) GH.rate.reset = rs->rate.reset;
        if (auth && rs->status) GH.bad_token = rs->status == 401;
    }
    gh_unlock();
}

/* A copy of the token for one request; wiped by who asked */
static bool token_copy(char *t, size_t n)
{
    gh_lock();
    gh_copy(t, n, GH.token);
    gh_unlock();
    return t[0] != '\0';
}

static bool spent(void)
{
    uint32_t now = gh_now();
    gh_lock();
    bool r = GH.rate.left == 0 && now && GH.rate.reset > now;
    gh_unlock();
    return r;
}

static bool to_answer(gh_job_t *j, gh_ent_t *e)
{
    j->next = e->next;
    j->last = e->last;
    j->at = e->at;
    j->len = e->len;
    if (j->kind == GH_J_TEXT) {
        j->text = e->body;
        e->body = NULL;
        return true;
    }
    j->doc = gj_parse(e->body, e->len);
    e->body = NULL;
    if (!j->doc) j->err = GH_E_PROTO;
    return j->doc != NULL;
}

static void run_get(gh_conn_t *cc, gh_job_t *j)
{
    char tok[256];
    bool auth = token_copy(tok, sizeof tok), api = gh_token_goes(gh_api_base(), j->url);
    bool card = !auth, live = j->flags & GH_F_LIVE, tail = j->flags & GH_F_TAIL;
    gh_ent_t e = { 0 };
    bool have = !tail && gh_cache_get(j->url, card, &e);
    uint32_t now = gh_now(), age = now && e.at && now >= e.at ? now - e.at : UINT32_MAX;
    if (have && !(j->flags & (GH_F_FRESH | GH_F_LIVE)) && age < (auth ? FRESH_TOK_S : FRESH_S)) {
        to_answer(j, &e);
        goto out;
    }
    if (api && spent()) {                       /* asking would only make it longer */
        j->err = GH_E_LIMIT;
        if (have && to_answer(j, &e)) j->err = GH_E_LIMIT, j->stale = true;
        goto out;
    }
    gh_req_t rq = { .method = "GET", .url = j->url, .token = tok, .etag = have ? e.etag : NULL,
                    .accept = j->flags & GH_F_RAW ? "application/vnd.github.raw+json" : NULL,
                    .max_body = j->max ? j->max : j->kind == GH_J_TEXT ? TEXT_MAX : j->flags & GH_F_SMALL ? JSON_MAX / 2 : JSON_MAX, .tail = tail,
                    .stop = &j->stop, .got = &j->got };
    gh_res_t rs;
    bool ok = gh_http(cc, &rq, &rs);
    if (api && rs.status) note_rate(&rs, auth);
    j->status = rs.status;
    if (ok && rs.status == 304 && have) {
        gh_cache_touch(j->url, card && !live, &e);
        e.at = gh_now();
        to_answer(j, &e);
    } else if (ok && rs.status != 304) {
        if (!tail && !live) gh_cache_put(j->url, card, rs.body, rs.len, &rs);
        else if (live) gh_cache_put(j->url, false, rs.body, rs.len, &rs);
        gh_ent_t n = { .body = rs.body, .len = rs.len, .next = rs.next, .last = rs.last, .at = gh_now() };
        rs.body = NULL;
        j->cut = rs.cut;
        to_answer(j, &n);
    } else {
        job_fail(j, rs.err ? rs.err : GH_E_PROTO, &rs);
        gh_err_t why = j->err;
        /* what is gone is gone; what could not be asked may still be read */
        bool old = why == GH_E_NET || why == GH_E_TLS || why == GH_E_CLOCK || why == GH_E_LIMIT || why == GH_E_SLOW || why == GH_E_SERVER;
        if (have && old && to_answer(j, &e)) j->err = why, j->stale = true;
    }
    gh_res_free(&rs);
out:
    gh_free(e.body);
    memset(tok, 0, sizeof tok);
}

static void run_write(gh_conn_t *cc, gh_job_t *j)
{
    /* GitHub asks for a second between two of these */
    while (A.last_write && aos_hal_uptime_ms() - A.last_write < 1000 && !j->stop) aos_hal_sleep_ms(50);
    char tok[256];
    token_copy(tok, sizeof tok);
    gh_req_t rq = { .method = j->method, .url = j->url, .token = tok, .body = j->body, .stop = &j->stop };
    gh_res_t rs;
    if (gh_http(cc, &rq, &rs)) {
        j->status = rs.status;
        if (rs.len) j->doc = gj_parse(rs.body, rs.len), rs.body = NULL;
    } else {
        job_fail(j, rs.err, &rs);
    }
    if (rs.status) note_rate(&rs, true);
    A.last_write = aos_hal_uptime_ms();
    gh_res_free(&rs);
    memset(tok, 0, sizeof tok);
}

/* Where a file or a log really is: the signed address of the other host */
static void run_where(gh_conn_t *cc, gh_job_t *j)
{
    char tok[256];
    bool auth = token_copy(tok, sizeof tok);
    gh_req_t rq = { .method = "GET", .url = j->url, .token = tok, .accept = "application/octet-stream", .max_body = 65536, .tail = true,
                    .no_follow = true, .stop = &j->stop };
    gh_res_t rs;
    bool ok = gh_http(cc, &rq, &rs);
    if (rs.status) note_rate(&rs, auth);
    j->status = rs.status;
    if (ok) j->location = rs.location, rs.location = NULL;
    else job_fail(j, rs.err, &rs);
    gh_res_free(&rs);
    memset(tok, 0, sizeof tok);
}

static bool looks(const char *b, size_t n)
{
    return n > 16 && (!memcmp(b, "\xFF\xD8\xFF", 3) || !memcmp(b, "\x89PNG", 4) || !memcmp(b, "BM", 2));
}

uint32_t gh_room(void)
{
#ifdef AOS_SIM
    const char *e = getenv("GH_SIM_ROOM_KB");       /* a board with that much, for the tests */
    if (e) return (uint32_t)atoi(e) * 1024u;
#endif
    uint32_t in = 0, ps = 0;
    aos_hal_heap_info(&in, &ps);
    return ps;
}

void gh_api_quiet(bool on)
{
    A.quiet = on;
}

/* The size in the header of a JPEG or a PNG; prog: a progressive JPEG */
static bool measure(const char *path, int *w, int *h, bool *prog, bool *png, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    uint8_t b[26];
    bool ok = false;
    size_t n = fread(b, 1, sizeof b, f);
    *prog = false;
    *png = n == sizeof b && !memcmp(b, "\x89PNG", 4);
    if (*png) {
        *w = (int)((uint32_t)b[16] << 24 | b[17] << 16 | b[18] << 8 | b[19]);
        *h = (int)((uint32_t)b[20] << 24 | b[21] << 16 | b[22] << 8 | b[23]);
        ok = true;
    } else if (n == sizeof b && b[0] == 0xFF && b[1] == 0xD8) {
        long at = 2;
        for (int i = 0; i < 200 && !ok; i++) {
            if (fseek(f, at, SEEK_SET) || fread(b, 1, 9, f) != 9 || b[0] != 0xFF) break;
            if (b[1] == 0xFF) {
                at++;
                continue;
            }
            if (b[1] >= 0xC0 && b[1] <= 0xCF && b[1] != 0xC4 && b[1] != 0xC8 && b[1] != 0xCC) {
                *h = b[5] << 8 | b[6];
                *w = b[7] << 8 | b[8];
                *prog = b[1] == 0xC2;
                ok = true;
            }
            at += 2 + (b[2] << 8 | b[3]);
        }
    }
    fseek(f, 0, SEEK_END);
    long l = ftell(f);
    *len = l > 0 ? (size_t)l : 0;
    fclose(f);
    return ok && *w > 0 && *h > 0 && *w < 32768 && *h < 32768;
}

/* Is there a block that large, with some more left for everybody else? */
static bool fits(size_t block, size_t others)
{
    if (gh_room() < block + others + ROOM_LEFT) return false;
    void *p = gh_try(block);
    gh_free(p);
    return p != NULL;
}

/* Is there room to decode it? The board's JPEG engine wants the whole
 * picture in one block, and complains in the log when there is none before
 * it turns to the slow way, which shrinks as it goes. Here it is known
 * beforehand. What each way takes is in aos_image_p4.c. */
static bool room_for(const char *path, const gh_job_t *j)
{
    int w, h;
    bool prog, png;
    size_t len;
    if (!measure(path, &w, &h, &prog, &png, &len)) return true;     /* the decoder will say */
    int ow = w, oh = h;
    if (ow > j->w) oh = (int)((int64_t)oh * j->w / ow), ow = j->w;
    if (oh > j->h) ow = (int)((int64_t)ow * j->h / oh), oh = j->h;
    size_t px = (size_t)w * (size_t)h, out = (size_t)ow * (size_t)oh * 2;
    if (png) return fits(px * 3, out + len);
    if (prog) return px > 2500000 || fits(px * 3, px * 3 + out + len);
    size_t whole = (size_t)((w + 15) & ~15) * (size_t)((h + 15) & ~15) * 2;
    if (px <= 4u << 20 && fits(whole, out + 2 * len)) return true;
    return (j->last_try || px > 4u << 20) && fits(out + out / 4, out + len + 65536);
}

/* The decoder reads from a file, so every picture passes by the card. One
 * got with the token leaves it as soon as it is decoded. */
static void run_image(gh_conn_t *cc, gh_job_t *j)
{
    char tok[256], path[200];
    bool auth = token_copy(tok, sizeof tok) && gh_token_goes(gh_api_base(), j->url);
    snprintf(path, sizeof path, "%.120s/cache", gh_dir());
    gh_mkdirs(path);
    snprintf(path, sizeof path, "%.120s/cache/%s%08lx.img", gh_dir(), auth ? "t" : "", (unsigned long)gh_hash(j->url));
    struct stat st;
    if (stat(path, &st) || !st.st_size) {
        gh_req_t rq = { .method = "GET", .url = j->url, .token = tok, .accept = "application/vnd.github.raw+json", .max_body = IMG_MAX, .stop = &j->stop };
        gh_res_t rs;
        bool ok = gh_http(cc, &rq, &rs);
        if (auth && rs.status) note_rate(&rs, true);
        if (!ok) job_fail(j, rs.err, &rs);
        else if (!looks(rs.body, rs.len)) j->err = GH_E_INVALID;         /* an SVG, a GIF: its words will do */
        else if (!gh_file_write(path, rs.body, rs.len, NULL, 0)) j->err = GH_E_MEM;
        gh_res_free(&rs);
    }
    memset(tok, 0, sizeof tok);
    /* decoding fights with the screen for the memory: not under a finger */
    for (int i = 0; i < 100 && A.quiet && !j->stop; i++) aos_hal_sleep_ms(50);
    if (!j->err && !j->stop && !room_for(path, j)) j->err = GH_E_MEM;
    if (!j->err && !j->stop) {
        j->px = aos_hal_image_decode(path, 0, 0, j->w, j->h, false, &j->pw, &j->ph, NULL, NULL);
        if (!j->px) j->err = GH_E_INVALID;
    }
    if (auth && (j->err != GH_E_MEM || j->stop)) unlink(path);
}

/* The pictures got with the token that waited for a room that never came */
static void sweep(void)
{
    char d[140], p[200];
    snprintf(d, sizeof d, "%.120s/cache", gh_dir());
    DIR *dir = opendir(d);
    if (!dir) return;
    struct dirent *e;
    while ((e = readdir(dir))) {
        size_t n = strlen(e->d_name);
        if (n != 13 || e->d_name[0] != 't' || strcmp(e->d_name + 9, ".img")) continue;
        snprintf(p, sizeof p, "%.140s/%.40s", d, e->d_name);
        unlink(p);
    }
    closedir(dir);
}

static gh_job_t *take(int lane)
{
    gh_job_t *r = NULL;
    gh_lock();
    for (gh_job_t *j = A.head; j && !r; j = j->nx) {
        if (j->state || (j->kind == GH_J_IMAGE) != (lane == 1)) continue;
        r = j;
        r->state = 1;
    }
    gh_unlock();
    return r;
}

static void thread(void *arg)
{
    int lane = (int)(intptr_t)arg;
    gh_conn_t c[2] = { { 0 }, { 0 } };          /* one to the API, one to the other hosts */
    if (lane == 1) sweep(), gh_cache_trim(CACHE_CARD);
    while (!A.quit) {
        gh_job_t *j = take(lane);
        if (!j) {
            if (lane == 1) gh_watch_step(&c[0], &A.wstop);
            /* a connection nobody uses is not kept open */
            for (int i = 0; i < 2; i++) if (c[i].c && aos_hal_uptime_ms() - c[i].at > 25000) gh_http_close(&c[i]);
            aos_hal_sleep_ms(30);
            continue;
        }
        gh_conn_t *cc = &c[gh_token_goes(gh_api_base(), j->url) ? 0 : 1];
        if (!j->stop) {
            switch (j->kind) {
            case GH_J_GET:
            case GH_J_TEXT: run_get(cc, j); break;
            case GH_J_WRITE: run_write(cc, j); break;
            case GH_J_WHERE: run_where(cc, j); break;
            case GH_J_IMAGE: run_image(cc, j); break;
            }
        } else {
            j->err = GH_E_STOPPED;
        }
        gh_lock();
        j->state = 2;
        gh_unlock();
    }
    gh_http_close(&c[0]);
    gh_http_close(&c[1]);
    if (lane == 1) sweep();
    gh_lock();
    A.alive--;
    gh_unlock();
}

/* ---- in LVGL's ---- */

void gh_api_start(void)
{
    memset(&A, 0, sizeof A);
    for (int i = 0; i < 2; i++) {
        A.alive++;
        if (!aos_hal_thread_start(i ? "github-img" : "github", thread, (void *)(intptr_t)i, STACK, 3 - i)) A.alive--;
    }
}

void gh_api_stop(void)
{
    gh_lock();
    A.quit = A.wstop = true;
    for (gh_job_t *j = A.head; j; j = j->nx) j->stop = true;
    gh_unlock();
    /* the .so goes right after this: every thread has to be out of it. The
     * longest wait is a connection being opened, 15 s with the network down */
    for (int i = 0; i < 1000 && A.alive > 0; i++) aos_hal_sleep_ms(20);
    if (A.alive > 0) aos_hal_log(GH_TAG, "a thread did not stop in time");
    while (A.head) {
        gh_job_t *j = A.head;
        A.head = j->nx;
        gh_job_free(j);
    }
}

static void put_job(gh_job_t *j)
{
    gh_lock();
    gh_job_t **p = &A.head;
    while (*p) p = &(*p)->nx;
    *p = j;
    gh_unlock();
}

static gh_job_t *make(uint32_t owner, int slot, gh_kind_t kind, const char *url)
{
    gh_job_t *j = gh_alloc(sizeof *j);
    if (!j) return NULL;
    j->owner = owner;
    j->slot = slot;
    j->kind = (uint8_t)kind;
    gh_buf_t b = { 0 };
    if (*url == '/') gh_buf_str(&b, gh_api_base());
    gh_buf_str(&b, url);
    j->url = gh_buf_take(&b);
    if (!j->url) {
        gh_free(j);
        return NULL;
    }
    return j;
}

gh_job_t *gh_ask(uint32_t owner, int slot, gh_kind_t kind, const char *url, int flags)
{
    gh_job_t *j = make(owner, slot, kind, url);
    if (!j) return NULL;
    j->flags = (uint8_t)flags;
    put_job(j);
    return j;
}

gh_job_t *gh_ask_image(uint32_t owner, int slot, int idx, uint32_t tag, const char *url, int w, int h, bool last)
{
    gh_job_t *j = make(owner, slot, GH_J_IMAGE, url);
    if (!j) return NULL;
    j->idx = idx;
    j->tag = tag;
    j->w = w;
    j->h = h;
    j->last_try = last;
    put_job(j);
    return j;
}

gh_job_t *gh_send(uint32_t owner, int slot, const char *method, const char *path, const char *json)
{
    gh_job_t *j = make(owner, slot, GH_J_WRITE, path);
    if (!j) return NULL;
    gh_copy(j->method, sizeof j->method, method);
    if (json) j->body = gh_strdup(json);
    if (json && !j->body) {
        gh_job_free(j);
        return NULL;
    }
    put_job(j);
    return j;
}

void gh_jobs_drop(uint32_t owner)
{
    gh_lock();
    for (gh_job_t *j = A.head; j; j = j->nx) {
        if (j->owner != owner) continue;
        j->owner = 0;
        /* a write that is on its way is not taken back: it may have arrived */
        if (j->kind != GH_J_WRITE) j->stop = true;
    }
    gh_unlock();
}

int gh_jobs_busy(uint32_t owner)
{
    int n = 0;
    gh_lock();
    for (gh_job_t *j = A.head; j; j = j->nx) if (j->owner == owner && j->kind != GH_J_IMAGE) n++;
    gh_unlock();
    return n;
}

void gh_jobs_tick(void (*done)(gh_job_t *j), bool pics)
{
    for (;;) {
        gh_lock();
        gh_job_t **p = &A.head;
        while (*p && ((*p)->state != 2 || ((*p)->kind == GH_J_IMAGE && (*p)->owner && !pics))) p = &(*p)->nx;
        gh_job_t *j = *p;
        if (j) *p = j->nx;
        gh_unlock();
        if (!j) return;
        if (j->kind == GH_J_IMAGE && j->owner) pics = false;
        if (j->owner) done(j);
        gh_job_free(j);
    }
}
