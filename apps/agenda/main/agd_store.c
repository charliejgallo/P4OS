/*
 * P4OS - Agenda: its files, its preferences and the calendars of others
 * (agd_app.h).
 *
 *   <data>/agenda/personal.ics     one file a calendar, a list of tasks or
 *   <data>/agenda/tareas.ics       the birthdays: name and colour are in it,
 *   <data>/agenda/cumples.ics      so any one, copied elsewhere, is whole
 *   <data>/agenda/agenda.cfg       the preferences, and each calendar's here
 *   <data>/agenda/subs/s1.ics      the last good copy of a subscription
 *
 * A file is written beside itself (.tmp), pushed to the card (fsync), and
 * only then takes the name; the one it replaces stays as .bak. A power cut
 * leaves one of the two whole, and reading looks for it: the file, then the
 * .tmp, then the .bak. A file that is there and cannot be read is never
 * written over.
 *
 * A subscription's address is a password in all but name ("secret address
 * in iCal format"): it lives in a preference called sec_ag_sub<N>, which a
 * plain backup leaves out, and nowhere else: not in the log, not in
 * agenda.cfg, not in what the portal's page gets. The host is what is shown.
 */
#include "agd_app.h"

#include "aos_app.h"
#include "aos_fetch.h"
#include "aos_hal.h"
#include "aos_i18n.h"

#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

agd_state_t  AG;
agd_import_t agd_imp;

const uint32_t agd_colors[10] = { 0x0A84FF, 0x30D158, 0xFF9F0A, 0xFF453A, 0xBF5AF2, 0x64D2FF, 0xFFD60A, 0xFF375F, 0xAC8E68, 0x8E8E93 };

#define SAVE_AFTER_MS   600
#define RETRY_MIN_S     300             /* after a failed update; doubles up to six hours */
#define RETRY_MAX_S     21600
#define KEEP_DAYS       400             /* of a subscription's past */

enum { J_LOAD = 1, J_SAVE, J_SUB, J_IMPORT, J_EXPORT };

typedef struct job {
    struct job *next;
    int         kind;
    char        path[220];
    char        to[220];
    char        file[40];               /* the calendar it is about */
    uint32_t    ver;                    /* J_SAVE: the version written */
    agd_buf_t   data;
    agd_cal_t   cal;
    agd_read_t  rd;
    int         cards;
    bool        vcf;
    bool        ok, missing;
} job_t;

typedef struct {
    char     file[40];
    uint32_t saved;                     /* the version on the card */
    uint32_t since;                     /* when it was touched, ms; 0 it was not */
    bool     broken;                    /* there, and not readable: never written */
    int      fails;
} side_t;

static struct {
    void    *mx, *tz_mx;
    job_t   *in, *in_last, *out;
    volatile bool running;
    int      loads;
    bool     open;
    bool     cfg_dirty;
    uint32_t cfg_since;
    side_t   side[AGD_CAL_MAX];
    char     dir[128];
    int      export_state;
    /* the update going on */
    int      fetch;                     /* aos_fetch's id, 0 none */
    char     fetch_file[40];
    bool     parsing;
    uint32_t ask;                       /* bit i: calendar i was asked for by hand */
    uint32_t last_tick;
} S;

/* ---- small ones ---------------------------------------------------------------------------------- */

static uint32_t now_ms(void) { return lv_tick_get(); }
const char *agd_store_dir(void) { return S.dir; }
int64_t agd_now(void) { return (int64_t)time(NULL); }
int32_t agd_today(void) { return agd_day_of(agd_local(agd_now())); }

static void tz_lock(void) { aos_hal_mutex_lock(S.tz_mx); }
static void tz_unlock(void) { aos_hal_mutex_unlock(S.tz_mx); }

static bool is_file(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

static void file_path(char *out, size_t n, const char *file) { snprintf(out, n, "%s/%s", S.dir, file); }

static side_t *side_of(const char *file, bool make)
{
    side_t *hole = NULL;
    for (int i = 0; i < AGD_CAL_MAX; i++) {
        if (!strcmp(S.side[i].file, file)) return &S.side[i];
        if (!S.side[i].file[0] && !hole) hole = &S.side[i];
    }
    if (!make || !hole) return NULL;
    memset(hole, 0, sizeof *hole);
    agd_copy(hole->file, sizeof hole->file, file);
    return hole;
}

int agd_cal_index(const agd_cal_t *c)
{
    for (int i = 0; i < AG.n; i++) if (AG.c[i] == c) return i;
    return -1;
}

agd_cal_t *agd_cal_by_file(const char *file)
{
    for (int i = 0; i < AG.n; i++) if (!strcmp(AG.c[i]->file, file)) return AG.c[i];
    return NULL;
}

/* ---- the thread's side: whole files -------------------------------------------------------------- */

static bool put_file(const char *path, const char *data, size_t n)
{
    char tmp[240], bak[240];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    snprintf(bak, sizeof bak, "%s.bak", path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) return false;
    bool ok = true;
    for (size_t at = 0; ok && at < n;) {
        size_t k = n - at > 32768 ? 32768 : n - at;
        int w = (int)write(fd, data + at, k);
        if (w <= 0) ok = false;
        else at += (size_t)w;
    }
    if (ok && fsync(fd) != 0) ok = false;
    if (close(fd) != 0) ok = false;
    if (!ok) {
        unlink(tmp);
        return false;
    }
    if (is_file(path)) {
        unlink(bak);                    /* FAT does not rename over a file */
        if (rename(path, bak) != 0) return false;
    }
    return rename(tmp, path) == 0;
}

static int rd_fd(void *ctx, char *buf, int n) { return (int)read(*(int *)ctx, buf, (size_t)n); }

static bool read_ics(const char *path, agd_cal_t *c, agd_read_t *rd)
{
    int fd = open(path, O_RDONLY, 0);
    if (fd < 0) return false;
    bool ok = agd_ics_read(c, rd, rd_fd, &fd);
    close(fd);
    return ok;
}

/* The file, or what a cut left whole of it */
static void do_load(job_t *j)
{
    char alt[3][240];
    snprintf(alt[0], sizeof alt[0], "%s", j->path);
    snprintf(alt[1], sizeof alt[1], "%s.tmp", j->path);
    snprintf(alt[2], sizeof alt[2], "%s.bak", j->path);
    bool any = false;
    for (int i = 0; i < 3; i++) {
        if (!is_file(alt[i])) continue;
        any = true;
        if (read_ics(alt[i], &j->cal, &j->rd) && j->rd.whole) {
            j->ok = true;
            if (i) aos_hal_log(AGD_TAG, "%s: taken from its %s", j->file, i == 1 ? ".tmp" : ".bak");
            return;
        }
        agd_cal_clear(&j->cal);
    }
    j->missing = !any;
    if (!any) return;
    /* none is whole: what can be saved of the first, whose damaged file is
     * put aside with its name changed */
    if (read_ics(alt[0], &j->cal, &j->rd) && j->cal.n) {
        snprintf(alt[1], sizeof alt[1], "%s.roto", j->path);
        unlink(alt[1]);
        j->ok = rename(alt[0], alt[1]) == 0;
        aos_hal_log(AGD_TAG, "%s: damaged, %d read of it", j->file, j->cal.n);
    }
}

static void on_card(const agd_vcf_t *v, void *ud)
{
    job_t *j = ud;
    agd_ev_t *e = agd_ev_new(AGD_EVENT);
    agd_rule_t *r = agd_alloc(sizeof *r);
    if (e && r && agd_bday_make(e, r, v->y, v->m, v->d, AG.feb29)) {
        /* the same name and day is the same person, imported again or not */
        char uid[48], key[180];
        snprintf(key, sizeof key, "%s|%d|%d", v->name, v->m, v->d);
        snprintf(uid, sizeof uid, "bday-%08lx@p4os", (unsigned long)agd_hash(key));
        e->uid = uid;
        e->title = v->name;
        e->created = e->modified = agd_now();
        agd_ev_t *p = agd_ev_dup(e);
        if (p && !agd_cal_add(&j->cal, p)) agd_free(p);
    }
    agd_free(r);
    agd_free(e);
}

static void do_import(job_t *j)
{
    if (!read_ics(j->path, &j->cal, &j->rd) && !j->rd.is_ics) {
        int fd = open(j->path, O_RDONLY, 0);
        if (fd < 0) return;
        j->cards = agd_vcf_read(rd_fd, &fd, on_card, j);
        close(fd);
        j->vcf = true;
        j->ok = j->cards > 0;
        agd_cal_link(&j->cal);
        return;
    }
    j->ok = j->rd.is_ics;
}

static void do_sub(job_t *j)
{
    j->rd.subscribed = true;
    j->rd.since = agd_now() - (int64_t)KEEP_DAYS * AGD_DAY;
    if (!read_ics(j->path, &j->cal, &j->rd) || !j->rd.whole) {
        unlink(j->path);
        return;
    }
    unlink(j->to);
    j->ok = rename(j->path, j->to) == 0;
}

static void worker(void *arg)
{
    (void)arg;
    for (;;) {
        aos_hal_mutex_lock(S.mx);
        job_t *j = S.in;
        if (!j) {
            S.running = false;          /* under the lock: queue() sees one or the other */
            aos_hal_mutex_unlock(S.mx);
            return;
        }
        S.in = j->next;
        if (!S.in) S.in_last = NULL;
        aos_hal_mutex_unlock(S.mx);
        switch (j->kind) {
        case J_LOAD: do_load(j); break;
        case J_SAVE: case J_EXPORT: j->ok = put_file(j->path, j->data.p, j->data.n); break;
        case J_SUB: do_sub(j); break;
        case J_IMPORT: do_import(j); break;
        }
        agd_buf_free(&j->data);
        aos_hal_mutex_lock(S.mx);
        j->next = NULL;
        job_t **p = &S.out;             /* in the order they were asked */
        while (*p) p = &(*p)->next;
        *p = j;
        aos_hal_mutex_unlock(S.mx);
    }
}

static void queue(job_t *j)
{
    aos_hal_mutex_lock(S.mx);
    if (S.in_last) S.in_last->next = j;
    else S.in = j;
    S.in_last = j;
    bool start = !S.running;
    if (start) S.running = true;
    aos_hal_mutex_unlock(S.mx);
    /* no memory for a thread: here, then */
    if (start && !aos_hal_thread_start("agenda", worker, NULL, 12 * 1024, 3)) worker(NULL);
}

static job_t *job(int kind, const char *file)
{
    job_t *j = agd_alloc(sizeof *j);
    if (!j) return NULL;
    j->kind = kind;
    if (file) {
        agd_copy(j->file, sizeof j->file, file);
        file_path(j->path, sizeof j->path, file);
    }
    return j;
}

static void job_free(job_t *j)
{
    agd_cal_clear(&j->cal);
    agd_buf_free(&j->data);
    agd_free(j);
}

/* ---- the preferences ------------------------------------------------------------------------------- */

static bool local_kind(const agd_cal_t *c) { return !c->sub; }

static void cfg_text(agd_buf_t *b)
{
    agd_buf_printf(b, "agenda 1\nweek %d\nday_at %d\nfeb29 %d\nalarm %d\nbg %d\ninsist %d\nview %d\n", AG.wkst, AG.day_at, AG.feb29, AG.def_alarm, AG.bg,
                   AG.insist, AG.view);
    for (int i = 0; i < AG.n; i++) {
        const agd_cal_t *c = AG.c[i];
        if (local_kind(c)) agd_buf_printf(b, "cal %s %d %d %d %d\n", c->file, c->visible, c->quiet, (int)c->def_alarm, c->kind);
        else
            agd_buf_printf(b, "sub %s %d %d %d %d %lld %06lx %s %s\n", c->file, c->visible, c->quiet, (int)c->def_alarm, (int)c->every_min, (long long)c->last_ok,
                           (unsigned long)c->color, c->host[0] ? c->host : "-", c->name);
    }
}

static agd_cal_t *cal_new(const char *file)
{
    if (AG.n == AGD_CAL_MAX) return NULL;
    agd_cal_t *c = agd_alloc(sizeof *c);
    if (!c) return NULL;
    agd_copy(c->file, sizeof c->file, file);
    c->visible = true;
    c->def_alarm = -1;
    c->color = agd_colors[AG.n % 10];
    AG.c[AG.n++] = c;
    side_of(file, true);
    return c;
}

/* The next word of a line */
static char *word(char **s)
{
    while (**s == ' ') (*s)++;
    char *w = *s;
    while (**s && **s != ' ') (*s)++;
    if (**s) *(*s)++ = 0;
    return w;
}

static int num(char **s) { return (int)strtol(word(s), NULL, 10); }

static int64_t num64(const char *w)
{
    int64_t v = 0;
    while (*w >= '0' && *w <= '9') v = v * 10 + *w++ - '0';
    return v;
}

static void cfg_line(char *l)
{
    char *k = word(&l);
    if (!strcmp(k, "week")) AG.wkst = num(&l) % 7;
    else if (!strcmp(k, "day_at")) AG.day_at = num(&l) % 1440;
    else if (!strcmp(k, "feb29")) AG.feb29 = num(&l) == AGD_MAR1 ? AGD_MAR1 : AGD_FEB28;
    else if (!strcmp(k, "alarm")) AG.def_alarm = num(&l);
    else if (!strcmp(k, "bg")) AG.bg = num(&l) != 0;
    else if (!strcmp(k, "insist")) AG.insist = num(&l) != 0;
    else if (!strcmp(k, "view")) AG.view = num(&l);
    else if (!strcmp(k, "cal") || !strcmp(k, "sub")) {
        bool sub = k[0] == 's';
        char *file = word(&l);
        if (!*file || strstr(file, "..") || agd_cal_by_file(file)) return;
        agd_cal_t *c = cal_new(file);
        if (!c) return;
        c->visible = num(&l) != 0;
        c->quiet = num(&l) != 0;
        c->def_alarm = num(&l);
        if (!sub) {
            c->kind = (uint8_t)(num(&l) % 3);
            return;
        }
        c->sub = true;
        c->every_min = num(&l);
        if (c->every_min < 15) c->every_min = 15;
        c->last_ok = num64(word(&l));
        c->color = (uint32_t)strtoul(word(&l), NULL, 16);
        agd_copy(c->host, sizeof c->host, word(&l));
        agd_copy(c->name, sizeof c->name, agd_trim(l));
    }
}

static void cfg_read(void)
{
    static const char *const EXT[3] = { "", ".tmp", ".bak" };
    AG.wkst = 0;
    AG.day_at = 9 * 60;
    AG.def_alarm = 15;
    AG.bg = true;
    for (int i = 0; i < 3; i++) {
        char p[240];
        snprintf(p, sizeof p, "%s/agenda.cfg%s", S.dir, EXT[i]);
        int fd = open(p, O_RDONLY, 0);
        if (fd < 0) continue;
        char *t = agd_alloc(16385);
        int n = t ? (int)read(fd, t, 16384) : 0;
        close(fd);
        bool ok = n > 8 && !strncmp(t, "agenda 1", 8) && t[n - 1] == '\n';
        for (char *s = t; ok && s && *s;) {
            char *e = strchr(s, '\n');
            if (e) *e = 0;
            cfg_line(s);
            s = e ? e + 1 : NULL;
        }
        agd_free(t);
        if (ok) return;
    }
}

void agd_cfg_touch(void)
{
    S.cfg_dirty = true;
    S.cfg_since = now_ms();
    AG.ver++;
}

/* ---- opening ------------------------------------------------------------------------------------------ */

static bool found_cb(const aos_dir_entry_t *e, void *ctx)
{
    (void)ctx;
    size_t n = strlen(e->name);
    /* one somebody copied into the folder from a computer; a calendar whose
     * .ics is missing but not its .bak is found by the .cfg */
    if (e->dir || e->name[0] == '.' || n < 5 || n >= 40 || !agd_ieq(e->name + n - 4, ".ics") || strchr(e->name, ' ')) return true;
    if (!agd_cal_by_file(e->name)) cal_new(e->name);
    return true;
}

void agd_store_open(void)
{
    memset(&S, 0, sizeof S);
    memset(&AG, 0, sizeof AG);
    memset(&agd_imp, 0, sizeof agd_imp);
    S.mx = aos_hal_mutex_create();
    S.tz_mx = aos_hal_mutex_create();
    agd_tz_set_lock(tz_lock, tz_unlock);
    agd_tz_set_local(aos_hal_timezone_get());
    S.open = true;
    AG.nocard = !aos_hal_path_sd_root();
    snprintf(S.dir, sizeof S.dir, "%s/agenda", aos_hal_path_data() ? aos_hal_path_data() : "");
    if (AG.nocard) {
        AG.day_at = 9 * 60;
        return;
    }
    char p[200];
    mkdir(aos_hal_path_data(), 0777);
    mkdir(S.dir, 0777);
    snprintf(p, sizeof p, "%s/subs", S.dir);
    mkdir(p, 0777);
    cfg_read();
    aos_hal_dir_scan(S.dir, found_cb, NULL);
    for (int i = 0; i < AG.n; i++) {
        job_t *j = job(J_LOAD, AG.c[i]->file);
        if (!j) continue;
        j->rd.subscribed = AG.c[i]->sub;
        S.loads++;
        queue(j);
    }
    AG.loading = S.loads > 0;
}

/* The first time: something to write on. */
static void first_ones(void)
{
    static const struct { const char *file; int kind; } F[3] = { { "personal.ics", AGD_CAL_EVENTS }, { "tareas.ics", AGD_CAL_TASKS }, { "cumples.ics", AGD_CAL_BDAYS } };
    const char *const name[3] = { _("Personal"), _("Tareas"), _("Cumpleaños") };
    static const uint32_t COLOR[3] = { 0x0A84FF, 0xFF9F0A, 0xFF375F };
    for (int i = 0; i < 3; i++) {
        bool have = false;
        for (int k = 0; k < AG.n; k++) have |= !AG.c[k]->sub && AG.c[k]->kind == F[i].kind;
        if (have) continue;
        agd_cal_t *c = cal_new(F[i].file);
        if (!c) return;
        c->kind = (uint8_t)F[i].kind;
        c->color = COLOR[i];
        c->loaded = true;
        if (c->kind == AGD_CAL_BDAYS) c->def_alarm = 0;
        agd_copy(c->name, sizeof c->name, name[i]);
        agd_touch(c);
    }
}

/* ---- writing ------------------------------------------------------------------------------------------- */

void agd_touch(agd_cal_t *c)
{
    agd_cal_link(c);
    AG.ver++;
    if (c->sub) {
        agd_cfg_touch();
        return;
    }
    side_t *s = side_of(c->file, true);
    if (s) s->since = now_ms() | 1;
    S.cfg_dirty = true;
    S.cfg_since = now_ms();
}

static void save(agd_cal_t *c, side_t *s)
{
    s->since = 0;
    if (s->broken || AG.nocard) return;
    job_t *j = job(J_SAVE, c->file);
    if (!j) return;
    j->ver = c->ver;
    agd_ics_write(c, &j->data);
    if (j->data.oom || !j->data.p) {
        job_free(j);
        AG.save_err++;
        s->since = now_ms() | 1;
        return;
    }
    queue(j);
}

static void save_cfg(void)
{
    S.cfg_dirty = false;
    if (AG.nocard) return;
    job_t *j = job(J_SAVE, "agenda.cfg");
    if (!j) return;
    cfg_text(&j->data);
    if (j->data.p) queue(j);
    else job_free(j);
}

static void save_due(bool all)
{
    if (AG.loading) return;
    for (int i = 0; i < AG.n; i++) {
        side_t *s = side_of(AG.c[i]->file, false);
        if (s && s->since && !AG.c[i]->sub && (all || now_ms() - s->since > SAVE_AFTER_MS)) save(AG.c[i], s);
    }
    if (S.cfg_dirty && (all || now_ms() - S.cfg_since > SAVE_AFTER_MS)) save_cfg();
}

void agd_store_flush(void) { save_due(true); }

bool agd_store_busy(void) { return S.running || S.fetch || S.parsing; }

/* ---- calendars --------------------------------------------------------------------------------------------- */

agd_cal_t *agd_cal_make(int kind, const char *name, uint32_t color)
{
    /* a file's name of plain letters, whatever the calendar's */
    static const char *const STEM[3] = { "cal", "lista", "cumples" };
    char file[40], p[220];
    for (int i = 1; i < 200; i++) {
        snprintf(file, sizeof file, "%s%d.ics", STEM[kind % 3], i);
        file_path(p, sizeof p, file);
        if (!agd_cal_by_file(file) && !is_file(p)) break;
    }
    agd_cal_t *c = cal_new(file);
    if (!c) return NULL;
    c->kind = (uint8_t)kind;
    c->color = color;
    c->loaded = true;
    if (kind == AGD_CAL_BDAYS) c->def_alarm = 0;
    agd_copy(c->name, sizeof c->name, name);
    agd_touch(c);
    return c;
}

agd_cal_t *agd_cal_of_kind(int kind, bool make)
{
    static const char *const NAME[3] = { N_("Personal"), N_("Tareas"), N_("Cumpleaños") };
    for (int i = 0; i < AG.n; i++) if (!AG.c[i]->sub && AG.c[i]->kind == kind) return AG.c[i];
    return make ? agd_cal_make(kind, _(NAME[kind]), agd_colors[kind]) : NULL;
}

static void sub_key(char *out, size_t n, const agd_cal_t *c)
{
    const char *s = c->file;            /* "subs/s3.ics" */
    while (*s && (*s < '0' || *s > '9')) s++;
    snprintf(out, n, "sec_ag_sub%d", (int)strtol(s, NULL, 10) % 100);
}

bool agd_cal_remove(agd_cal_t *c)
{
    int i = agd_cal_index(c);
    if (i < 0) return false;
    char p[220], q[240];
    file_path(p, sizeof p, c->file);
    if (c->sub) {
        char key[16];
        sub_key(key, sizeof key, c);
        aos_hal_pref_erase(key);
        if (S.fetch && !strcmp(S.fetch_file, c->file)) {
            aos_fetch_release(S.fetch);
            S.fetch = 0;
        }
        unlink(p);
    } else {
        /* not gone at once: the last one stays with another ending, for who
         * did not mean it */
        snprintf(q, sizeof q, "%s.borrado", p);
        unlink(q);
        rename(p, q);
        snprintf(q, sizeof q, "%s.bak", p);
        unlink(q);
        snprintf(q, sizeof q, "%s.tmp", p);
        unlink(q);
    }
    side_t *s = side_of(c->file, false);
    if (s) memset(s, 0, sizeof *s);
    agd_cal_clear(c);
    agd_free(c);
    memmove(&AG.c[i], &AG.c[i + 1], sizeof *AG.c * (size_t)(AG.n - i - 1));
    AG.n--;
    S.ask = 0;
    agd_cfg_touch();
    return true;
}

/* ---- subscriptions ------------------------------------------------------------------------------------------- */

agd_cal_t *agd_sub_add(const char *url, const char *name, uint32_t color, const char **why)
{
    char *u = agd_alloc(1100), host[72], file[40], key[16];
    if (!u) return NULL;
    while (*url == ' ' || *url == '\n' || *url == '\t') url++;
    size_t n = strcspn(url, " \r\n\t");
    /* webcal:// is what iCloud and Outlook copy: the same address by https */
    const char *head = agd_istarts(url, "webcals://") ? url + 10 : agd_istarts(url, "webcal://") ? url + 9 : NULL;
    *why = NULL;
    if (n > 1000) *why = _("Esa dirección es demasiado larga.");
    else if (head) snprintf(u, 1100, "https://%.*s", (int)(n - (size_t)(head - url)), head);
    else if (agd_istarts(url, "https://") || agd_istarts(url, "http://")) snprintf(u, 1100, "%.*s", (int)n, url);
    else *why = _("La dirección tiene que empezar con https:// o webcal://");
    const char *h = *why ? "" : strstr(u, "://") + 3;
    const char *at = strpbrk(h, "@/?#");
    if (!*why && at && *at == '@') *why = _("Una dirección con usuario y contraseña no se puede usar.");
    size_t hn = strcspn(h, "/?#");
    if (!*why && (!hn || hn >= sizeof host)) *why = _("A esa dirección le falta el servidor.");
    agd_cal_t *c = NULL;
    if (!*why) {
        memcpy(host, h, hn);
        host[hn] = 0;
        int k = 1;
        for (; k <= AGD_SUB_MAX; k++) {
            snprintf(file, sizeof file, "subs/s%d.ics", k);
            if (!agd_cal_by_file(file)) break;
        }
        if (k > AGD_SUB_MAX || !(c = cal_new(file))) *why = _("No entran más calendarios.");
    }
    if (c) {
        c->sub = true;
        c->every_min = 120;
        c->color = color;
        c->loaded = true;
        agd_copy(c->host, sizeof c->host, host);
        agd_copy(c->name, sizeof c->name, name && *name ? name : host);
        sub_key(key, sizeof key, c);
        if (!aos_hal_pref_set_str(key, u)) {
            *why = _("No se pudo guardar la dirección.");
            agd_cal_remove(c);
            c = NULL;
        } else {
            agd_cfg_touch();
            agd_sub_update(c);
        }
    }
    memset(u, 0, 1100);
    agd_free(u);
    return c;
}

void agd_sub_update(agd_cal_t *c)
{
    for (int i = 0; i < AG.n; i++)
        if (AG.c[i]->sub && (!c || AG.c[i] == c)) S.ask |= 1u << i;
    AG.sver++;
}

bool agd_sub_updating(const agd_cal_t *c)
{
    int i = agd_cal_index(c);
    return i >= 0 && (((S.fetch || S.parsing) && !strcmp(S.fetch_file, c->file)) || (S.ask >> i & 1 && !AG.nocard));
}

static void sub_end(agd_cal_t *c, int err, int code)
{
    c->err = err;
    c->err_code = code;
    side_t *s = side_of(c->file, true);
    if (err == AGD_SUB_OK) {
        c->last_ok = agd_now();
        if (s) s->fails = 0;
    } else if (s && s->fails < 20)
        s->fails++;
    if (err) aos_hal_log(AGD_TAG, "subscription at %s: not updated (%d, %d)", c->host, err, code);
    AG.sver++;
    agd_cfg_touch();
    if (err) {                          /* nothing half way stays on the card */
        char p[240];
        file_path(p, sizeof p, c->file);
        snprintf(p + strlen(p) - 4, 10, ".new");
        unlink(p);
        agd_copy(p + strlen(p), 6, ".part");
        unlink(p);
    }
}

static void sub_start(agd_cal_t *c)
{
    char key[16], *u = agd_alloc(1100), p[220], part[240];
    if (!u) return;
    c->last_try = agd_now();
    sub_key(key, sizeof key, c);
    agd_copy(S.fetch_file, sizeof S.fetch_file, c->file);
    if (!aos_hal_pref_get_str(key, u, 1100) || !u[0]) sub_end(c, AGD_SUB_NOURL, 0);    /* a backup without credentials was restored */
    else {
        file_path(p, sizeof p, c->file);
        size_t n = strlen(p);
        snprintf(p + n - 4, 5, ".new");
        /* what an earlier try left is of another moment: from the start */
        snprintf(part, sizeof part, "%s.part", p);
        unlink(part);
        unlink(p);
        int id = aos_fetch_start(u, p, NULL, 0);
        if (id > 0) S.fetch = id;       /* both slots taken: at the next turn */
        else c->last_try = 0;
    }
    memset(u, 0, 1100);
    agd_free(u);
}

static void sub_tick(void)
{
    if (AG.loading || AG.nocard) return;
    if (S.fetch) {
        agd_cal_t *c = agd_cal_by_file(S.fetch_file);
        aos_fetch_info_t f;
        if (!c || !aos_fetch_info(S.fetch, &f)) {
            aos_fetch_release(S.fetch);
            S.fetch = 0;
            return;
        }
        if (f.state == AOS_FETCH_BUSY) {
            if (f.got > AGD_SUB_BYTES || f.total > AGD_SUB_BYTES) {
                aos_fetch_release(S.fetch);
                S.fetch = 0;
                sub_end(c, AGD_SUB_BIG, 0);
            }
            return;
        }
        aos_fetch_release(S.fetch);
        S.fetch = 0;
        if (f.state != AOS_FETCH_DONE) {
            sub_end(c, f.status >= 300 ? AGD_SUB_HTTP : f.status == AOS_FETCH_ERR_FILE ? AGD_SUB_CARD : AGD_SUB_NET, f.status);
            return;
        }
        if (f.got > AGD_SUB_BYTES) {
            sub_end(c, AGD_SUB_BIG, 0);
            return;
        }
        job_t *j = job(J_SUB, c->file);
        if (!j) return;
        agd_copy(j->to, sizeof j->to, j->path);
        snprintf(j->path + strlen(j->path) - 4, 5, ".new");
        S.parsing = true;
        queue(j);
        return;
    }
    if (S.parsing || aos_hal_net_state() != AOS_NET_CONNECTED || !aos_hal_time_is_valid()) return;
    int64_t now = agd_now();
    for (int i = 0; i < AG.n; i++) {
        agd_cal_t *c = AG.c[i];
        if (!c->sub) continue;
        side_t *s = side_of(c->file, false);
        int64_t wait = RETRY_MIN_S;
        for (int k = 1; s && k < s->fails && wait < RETRY_MAX_S; k++) wait *= 2;
        bool due = now - c->last_ok >= (int64_t)c->every_min * 60 || c->last_ok > now;
        if (c->err && now - c->last_try < wait && c->last_try <= now) due = false;
        if (!due && !(S.ask >> i & 1)) continue;
        S.ask &= ~(1u << i);
        sub_start(c);
        AG.sver++;
        return;
    }
}

/* ---- what the thread brings --------------------------------------------------------------------------------- */

static void take(agd_cal_t *c, agd_cal_t *from)
{
    agd_cal_clear(c);
    c->ev = from->ev;
    c->n = from->n;
    c->cap = from->cap;
    c->ver++;
    from->ev = NULL;
    from->n = from->cap = 0;
}

static void done(job_t *j)
{
    agd_cal_t *c = j->file[0] ? agd_cal_by_file(j->file) : NULL;
    side_t *s = c ? side_of(j->file, true) : NULL;
    switch (j->kind) {
    case J_LOAD:
        if (c) {
            if (j->ok) {
                take(c, &j->cal);
                if (!c->sub) {
                    if (j->rd.name[0]) agd_copy(c->name, sizeof c->name, j->rd.name);
                    if (j->rd.color) c->color = j->rd.color;
                    if (j->rd.kind >= 0) c->kind = (uint8_t)j->rd.kind;
                }
            } else if (!j->missing && s && !c->sub) {
                s->broken = true;
                c->err = AGD_SUB_CARD;
            } else if (c->sub)
                c->last_ok = 0;         /* its copy is gone: ask for it again */
            c->loaded = true;
            if (!c->name[0]) {
                agd_copy(c->name, sizeof c->name, c->file);
                char *dot = strchr(c->name, '.');
                if (dot) *dot = 0;
            }
        }
        if (--S.loads <= 0) {
            AG.loading = false;
            first_ones();
            aos_hal_log(AGD_TAG, "%d calendars", AG.n);
        }
        break;
    case J_SAVE:
        if (!j->ok != (AG.save_err != 0)) AG.ver++;       /* the warning comes or goes */
        if (j->ok) AG.save_err = 0;
        else {
            AG.save_err++;
            aos_hal_log(AGD_TAG, "%s could not be written", j->file);
            /* again in a while: the card may be back */
            if (s) s->since = (now_ms() + 15000) | 1;
        }
        break;
    case J_SUB:
        S.parsing = false;
        if (!c) break;
        if (j->ok) {
            /* its own name, when nobody gave it one */
            if (j->rd.name[0] && !strcmp(c->name, c->host)) agd_copy(c->name, sizeof c->name, j->rd.name);
            take(c, &j->cal);
            sub_end(c, AGD_SUB_OK, 0);
            AG.ver++;
        } else
            sub_end(c, !j->rd.is_ics ? AGD_SUB_NOTCAL : !j->rd.whole ? AGD_SUB_CUT : AGD_SUB_CARD, 0);
        break;
    case J_IMPORT:
        if (agd_imp.state != 1 || strcmp(agd_imp.path, j->path)) break;
        agd_imp.state = 3;
        if (j->ok && (agd_imp.cal = agd_alloc(sizeof *agd_imp.cal))) {
            take(agd_imp.cal, &j->cal);
            agd_imp.rd = j->rd;
            agd_imp.vcf = j->vcf;
            agd_imp.cards = j->cards;
            agd_imp.state = 2;
        }
        break;
    case J_EXPORT:
        S.export_state = j->ok ? 2 : 3;
        break;
    }
    if (j->kind == J_LOAD) AG.ver++;
    job_free(j);
}

static void take_all(void)
{
    for (;;) {
        aos_hal_mutex_lock(S.mx);
        job_t *j = S.out;
        if (j) S.out = j->next;
        aos_hal_mutex_unlock(S.mx);
        if (!j) return;
        done(j);
    }
}

void agd_store_tick(void)
{
    if (!S.open) return;
    take_all();
    if (now_ms() - S.last_tick < 300) return;
    S.last_tick = now_ms();
    if (agd_tz_set_local(aos_hal_timezone_get())) {
        for (int i = 0; i < AG.n; i++) agd_cal_link(AG.c[i]);
        AG.ver++;
    }
    save_due(false);
    sub_tick();
}

void agd_store_close(void)
{
    if (!S.open) return;
    if (S.fetch) aos_fetch_release(S.fetch);
    S.fetch = 0;
    /* a load that did not finish is let finish: without it nothing is saved */
    while (AG.loading && S.running) {
        aos_hal_sleep_ms(5);
        take_all();
    }
    take_all();
    save_due(true);
    while (S.running) aos_hal_sleep_ms(5);
    aos_hal_sleep_ms(20);               /* its last instructions are in this .so */
    S.open = false;
    while (S.out) {
        job_t *j = S.out;
        S.out = j->next;
        job_free(j);
    }
    agd_import_drop();
    for (int i = 0; i < AG.n; i++) {
        agd_cal_clear(AG.c[i]);
        agd_free(AG.c[i]);
    }
    AG.n = 0;
    agd_tz_set_lock(NULL, NULL);
    agd_tz_free_all();
}

/* ---- importing, exporting --------------------------------------------------------------------------------------- */

void agd_import_drop(void)
{
    if (agd_imp.cal) {
        agd_cal_clear(agd_imp.cal);
        agd_free(agd_imp.cal);
    }
    memset(&agd_imp, 0, sizeof agd_imp);
}

bool agd_import_start(const char *path)
{
    agd_import_drop();
    job_t *j = job(J_IMPORT, NULL);
    if (!j || strlen(path) >= sizeof agd_imp.path) {
        if (j) job_free(j);
        return false;
    }
    agd_copy(j->path, sizeof j->path, path);
    agd_copy(agd_imp.path, sizeof agd_imp.path, path);
    agd_imp.state = 1;
    queue(j);
    return true;
}

void agd_import_take(agd_cal_t *to, int *added, int *updated, int *same)
{
    *added = *updated = *same = 0;
    if (agd_imp.state != 2 || !agd_imp.cal) return;
    agd_cal_t *from = agd_imp.cal;
    int a, u, s, ev = 0, todo = 0;
    for (int i = 0; i < from->n; i++) (from->ev[i]->type == AGD_TODO ? todo++ : ev++);
    if (todo) {
        agd_cal_t *t = agd_cal_of_kind(AGD_CAL_TASKS, true);
        if (t) {
            agd_cal_merge(t, from, 1 << AGD_TODO, &a, &u, &s);
            *added += a, *updated += u, *same += s;
            agd_touch(t);
        }
    }
    if (ev) {
        bool bdays = agd_imp.vcf || agd_imp.rd.kind == AGD_CAL_BDAYS;
        if (bdays) to = agd_cal_of_kind(AGD_CAL_BDAYS, true);
        else if (!to) {
            char name[64];
            const char *b = strrchr(agd_imp.path, '/');
            agd_copy(name, sizeof name, agd_imp.rd.name[0] ? agd_imp.rd.name : b ? b + 1 : agd_imp.path);
            if (!agd_imp.rd.name[0]) {
                char *dot = strrchr(name, '.');
                if (dot) *dot = 0;
            }
            to = agd_cal_make(AGD_CAL_EVENTS, name, agd_imp.rd.color ? agd_imp.rd.color : agd_colors[AG.n % 10]);
        }
        if (to) {
            agd_cal_merge(to, from, 1 << AGD_EVENT, &a, &u, &s);
            *added += a, *updated += u, *same += s;
            agd_touch(to);
        }
    }
    agd_import_drop();
    AG.ver++;
}

bool agd_export(const agd_cal_t *c, const char *path)
{
    job_t *j = job(J_EXPORT, NULL);
    if (!j) return false;
    agd_copy(j->path, sizeof j->path, path);
    if (c) agd_ics_write(c, &j->data);
    else {
        /* all of the person's own in one: borrowed, not copied */
        agd_cal_t all;
        memset(&all, 0, sizeof all);
        agd_copy(all.name, sizeof all.name, "P4OS");
        int n = 0;
        for (int i = 0; i < AG.n; i++) if (!AG.c[i]->sub) n += AG.c[i]->n;
        all.ev = agd_alloc(sizeof *all.ev * (size_t)(n + 1));
        for (int i = 0; all.ev && i < AG.n; i++)
            for (int k = 0; !AG.c[i]->sub && k < AG.c[i]->n; k++) all.ev[all.n++] = AG.c[i]->ev[k];
        agd_ics_write(&all, &j->data);
        agd_free(all.ev);
    }
    if (j->data.oom || !j->data.p) {
        job_free(j);
        return false;
    }
    S.export_state = 1;
    queue(j);
    return true;
}

int agd_export_state(void) { return S.export_state; }
