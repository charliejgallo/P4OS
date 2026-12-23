/*
 * P4OS - Agenda: time zones (agd.h).
 *
 * Every zone ends up as the same thing, a sorted list of the instants its
 * offset changes at, whatever it came from:
 *
 *   - a POSIX rule, which is how the board keeps its own zone and what
 *     agd_zones.c has for the names of the tz database and of Windows;
 *   - the VTIMEZONE a calendar brings, its STANDARD and DAYLIGHT parts with
 *     their RRULE and RDATE.
 *
 * The C library's own TZ is one for the whole program and belongs to the
 * system's clock, so nothing here touches it.
 *
 * Zones are kept until the app closes: the events hold their index. A
 * calendar being read by the worker thread adds them, so adding takes the
 * lock agd_store.c gives; an entry never changes once it is in.
 */
#include "agd.h"

#include <stdio.h>
#include <stdlib.h>

#define ZONES_MAX   96
#define YEAR_FROM   1970
#define YEAR_TO     2100

typedef struct {
    char         id[72];
    uint32_t     hash;
    int32_t      base;          /* before the first change */
    agd_trans_t *t;
    int          n;
    char        *raw;
    char         rule[64];
} zone_t;

static zone_t *Z[ZONES_MAX];
static volatile int s_n;
static int s_local = -1;
static void (*s_lock)(void), (*s_unlock)(void);

void agd_tz_set_lock(void (*lock)(void), void (*unlock)(void))
{
    s_lock = lock;
    s_unlock = unlock;
}

static void lock(void) { if (s_lock) s_lock(); }
static void unlock(void) { if (s_unlock) s_unlock(); }

static void zone_free(zone_t *z)
{
    if (!z) return;
    agd_free(z->t);
    agd_free(z->raw);
    agd_free(z);
}

void agd_tz_free_all(void)
{
    for (int i = 0; i < s_n; i++) {
        zone_free(Z[i]);
        Z[i] = NULL;
    }
    s_n = 0;
    s_local = -1;
}

/* Takes z; the index of the one already there when it is the same. */
static int zone_add(zone_t *z)
{
    uint32_t h = agd_hash_more(2166136261u, &z->base, sizeof z->base);
    for (int i = 0; i < z->n; i++) {
        h = agd_hash_more(h, &z->t[i].at, sizeof z->t[i].at);
        h = agd_hash_more(h, &z->t[i].after, sizeof z->t[i].after);
    }
    z->hash = h;
    lock();
    int r = -1;
    for (int i = 0; i < s_n && r < 0; i++)
        if (Z[i]->hash == h && !strcmp(Z[i]->id, z->id)) r = i;
    if (r < 0 && s_n < ZONES_MAX) {
        r = s_n;
        Z[r] = z;
        __sync_synchronize();
        s_n = r + 1;
        z = NULL;
    }
    unlock();
    zone_free(z);
    return r;
}

/* ---- POSIX rules ---------------------------------------------------------------------------------- */

typedef struct {
    char    kind;               /* 'M', 'J', 'n', 0 none */
    int     m, w, d;            /* d: the weekday (0 Sunday), or the day of the year */
    int32_t sec;
} prule_t;

typedef struct {
    int32_t std, dst;           /* seconds east */
    bool    has_dst;
    prule_t r[2];               /* when DST starts, when it ends */
} posix_t;

static bool digit(char c) { return c >= '0' && c <= '9'; }

static bool p_name(const char **p)
{
    const char *s = *p;
    if (*s == '<') {
        while (*s && *s != '>') s++;
        if (!*s) return false;
        s++;
    } else
        while ((*s >= 'A' && *s <= 'Z') || (*s >= 'a' && *s <= 'z')) s++;
    if (s - *p < 1) return false;
    *p = s;
    return true;
}

static bool p_num(const char **p, int *v)
{
    if (!digit(**p)) return false;
    int n = 0;
    while (digit(**p) && n < 100000) n = n * 10 + *(*p)++ - '0';
    *v = n;
    return true;
}

static bool p_time(const char **p, int32_t *sec)
{
    int sign = 1, h, m = 0, s = 0;
    if (**p == '-' || **p == '+') sign = *(*p)++ == '-' ? -1 : 1;
    if (!p_num(p, &h)) return false;
    if (**p == ':') {
        (*p)++;
        if (!p_num(p, &m)) return false;
        if (**p == ':') {
            (*p)++;
            if (!p_num(p, &s)) return false;
        }
    }
    if (h > 167 || m > 59 || s > 59) return false;
    *sec = sign * (h * 3600 + m * 60 + s);
    return true;
}

static bool p_rule(const char **p, prule_t *r)
{
    r->sec = 7200;
    if (**p == 'M') {
        (*p)++;
        r->kind = 'M';
        if (!p_num(p, &r->m) || *(*p)++ != '.' || !p_num(p, &r->w) || *(*p)++ != '.' || !p_num(p, &r->d)) return false;
        if (r->m < 1 || r->m > 12 || r->w < 1 || r->w > 5 || r->d > 6) return false;
    } else {
        r->kind = 'n';
        if (**p == 'J') {
            r->kind = 'J';
            (*p)++;
        }
        if (!p_num(p, &r->d) || r->d > 365) return false;
    }
    if (**p == '/') {
        (*p)++;
        if (!p_time(p, &r->sec)) return false;
    }
    return true;
}

static bool posix_parse(const char *s, posix_t *o)
{
    memset(o, 0, sizeof *o);
    if (!s || !p_name(&s) || !p_time(&s, &o->std)) return false;
    o->std = -o->std;
    if (!*s) return true;
    if (!p_name(&s)) return false;
    o->has_dst = true;
    o->dst = o->std + 3600;
    if (*s && *s != ',') {
        if (!p_time(&s, &o->dst)) return false;
        o->dst = -o->dst;
    }
    if (!*s) s = ",M3.2.0,M11.1.0";
    for (int i = 0; i < 2; i++) {
        if (*s++ != ',' || !p_rule(&s, &o->r[i])) return false;
    }
    return !*s;
}

/* The wall time a rule fires at in a year */
static int64_t rule_wall(const prule_t *r, int y)
{
    int32_t day;
    if (r->kind == 'M') {
        int32_t first = agd_days(y, r->m, 1);
        int wd = (agd_wday(first) + 1) % 7;             /* 0 Sunday */
        int d = 1 + (r->d - wd + 7) % 7 + (r->w - 1) * 7;
        while (d > agd_dim(y, r->m)) d -= 7;
        day = first + d - 1;
    } else if (r->kind == 'J')
        day = agd_days(y, 1, 1) + r->d - 1 + (agd_leap(y) && r->d >= 60);
    else
        day = agd_days(y, 1, 1) + r->d;
    return agd_wall(day, 0) + r->sec;
}

static int cmp_trans(const void *a, const void *b) { return agd_cmp_i64(&((const agd_trans_t *)a)->at, &((const agd_trans_t *)b)->at); }

int agd_tz_posix(const char *id, const char *rule)
{
    posix_t p;
    if (!posix_parse(rule, &p)) return -1;
    zone_t *z = agd_alloc(sizeof *z);
    if (!z) return -1;
    agd_copy(z->id, sizeof z->id, id);
    agd_copy(z->rule, sizeof z->rule, rule);
    z->base = p.std;
    if (p.has_dst) {
        z->t = agd_alloc(sizeof *z->t * 2 * (YEAR_TO - YEAR_FROM));
        if (!z->t) {
            agd_free(z);
            return -1;
        }
        for (int y = YEAR_FROM; y < YEAR_TO; y++) {
            z->t[z->n++] = (agd_trans_t){ rule_wall(&p.r[0], y) - p.std, p.std, p.dst };
            z->t[z->n++] = (agd_trans_t){ rule_wall(&p.r[1], y) - p.dst, p.dst, p.std };
        }
        qsort(z->t, (size_t)z->n, sizeof *z->t, cmp_trans);
        z->base = z->t[0].before;
    }
    return zone_add(z);
}

/* ---- names ------------------------------------------------------------------------------------------ */

int agd_tz_find(const char *id)
{
    for (int i = s_n - 1; i >= 0; i--)
        if (!strcmp(Z[i]->id, id)) return i;
    return -1;
}

/* "UTC-03:00", "(GMT-03.00) Buenos Aires", "GMT+0530" */
static int by_offset(const char *id)
{
    const char *s = strstr(id, "UTC");
    if (!s) s = strstr(id, "GMT");
    if (!s) return -1;
    s += 3;
    if (*s != '+' && *s != '-') return -1;
    int sign = *s++ == '-' ? -1 : 1, h = 0, m = 0, k = 0;
    while (digit(*s) && k < 2) h = h * 10 + *s++ - '0', k++;
    if (!k) return -1;
    if (*s == ':' || *s == '.') s++;
    for (k = 0; digit(*s) && k < 2; k++) m = m * 10 + *s++ - '0';
    if (h > 15 || m > 59) return -1;
    char r[24];
    snprintf(r, sizeof r, "<x>%s%d:%02u", sign > 0 ? "-" : "", h, (unsigned)m % 60);
    return agd_tz_posix(id, r);
}

int agd_tz_named(const char *tzid)
{
    /* "/mozilla.org/20070129_1/America/New_York": the name is at the end */
    for (const char *s = tzid; s; s = strchr(s, '/')) {
        if (*s == '/') s++;
        for (int i = 0; i < agd_zone_names_n; i++)
            if (agd_ieq(agd_zone_names[i].name, s)) return agd_tz_posix(tzid, agd_zone_rules[agd_zone_names[i].rule]);
    }
    return by_offset(tzid);
}

const char *agd_tz_id(int z) { return z >= 0 && z < s_n ? Z[z]->id : ""; }
const char *agd_tz_raw(int z) { return z >= 0 && z < s_n ? Z[z]->raw : NULL; }
const char *agd_tz_rule(int z) { return z >= 0 && z < s_n && Z[z]->rule[0] ? Z[z]->rule : NULL; }

/* ---- a calendar's VTIMEZONE ------------------------------------------------------------------------- */

int agd_tz_observed(const char *id, const agd_obs_t *o, int n, const char *raw)
{
    if (n < 1) return -1;
    zone_t *z = agd_alloc(sizeof *z);
    if (!z) return -1;
    agd_copy(z->id, sizeof z->id, id);
    int cap = 0;
    bool oom = false;
    const int64_t stop = agd_wall(agd_days(YEAR_TO, 1, 1), 0);
    for (int i = 0; i < n && !oom; i++) {
        agd_iter_t *it = NULL;
        if (o[i].has_rule && o[i].rule) {
            it = agd_alloc(sizeof *it);
            if (!it) { oom = true; break; }
            agd_dt_t st = { .wall = o[i].start, .kind = AGD_T_FLOAT };
            agd_rule_t r = *o[i].rule;
            /* UNTIL is in UTC and the onsets are told in the offset before */
            if (r.until.kind == AGD_T_UTC) {
                r.until.wall += o[i].from;
                r.until.kind = AGD_T_FLOAT;
            }
            agd_iter_init(it, &r, &st);
        }
        for (int k = 0; !oom; k++) {
            int64_t w;
            if (it) {
                if (!agd_iter_next(it, &w)) break;
            } else if (k == 0)
                w = o[i].start;
            else if (k <= o[i].nrdate)
                w = o[i].rdate[k - 1];
            else
                break;
            if (w >= stop || k > 400) break;
            if (z->n == cap) {
                cap = cap ? cap * 2 : 64;
                agd_trans_t *t = agd_realloc(z->t, sizeof *t * (size_t)cap);
                if (!t) { oom = true; break; }
                z->t = t;
            }
            z->t[z->n++] = (agd_trans_t){ w - o[i].from, o[i].from, o[i].to };
        }
        agd_free(it);
    }
    if (oom || !z->n) {
        zone_free(z);
        return -1;
    }
    qsort(z->t, (size_t)z->n, sizeof *z->t, cmp_trans);
    z->base = z->t[0].before;
    /* what the file says it was before a change, and what the change before
     * it left, are the same in a sound file: trust the second */
    for (int i = 1; i < z->n; i++) z->t[i].before = z->t[i - 1].after;
    if (raw) z->raw = agd_strdup(raw);
    return zone_add(z);
}

/* ---- from one time to the other ----------------------------------------------------------------------- */

int32_t agd_tz_offset(int zi, int64_t utc)
{
    if (zi < 0 || zi >= s_n) return 0;
    const zone_t *z = Z[zi];
    int a = 0, b = z->n;                /* the first change after utc */
    while (a < b) {
        int m = (a + b) / 2;
        if (z->t[m].at <= utc) a = m + 1;
        else b = m;
    }
    return a ? z->t[a - 1].after : z->base;
}

int64_t agd_tz_to_wall(int zi, int64_t utc) { return utc + agd_tz_offset(zi, utc); }

/* RFC 5545, 3.3.5: an hour that happens twice is the first one, and one
 * that never happens is read with the offset from before the gap. Both come
 * out of asking which change the wall time has passed by the clock that was
 * there before it, and then, in the hour after a gap, stepping back. */
int64_t agd_tz_to_utc(int zi, int64_t wall)
{
    if (zi < 0 || zi >= s_n) return wall;
    const zone_t *z = Z[zi];
    int a = 0, b = z->n;
    while (a < b) {
        int m = (a + b) / 2;
        if (z->t[m].at + z->t[m].before <= wall) a = m + 1;
        else b = m;
    }
    if (!a) return wall - z->base;
    const agd_trans_t *t = &z->t[a - 1];
    if (wall < t->at + t->after) return wall - t->before;
    return wall - t->after;
}

/* ---- the board's own ------------------------------------------------------------------------------------ */

int agd_tz_local(void) { return s_local; }

static bool same_zone(const zone_t *a, const zone_t *b)
{
    return a->hash == b->hash && a->n == b->n && a->base == b->base;
}

bool agd_tz_set_local(const char *posix)
{
    static const char *const UTC = "UTC0";
    if (!posix || !*posix) posix = UTC;
    if (s_local >= 0 && !strcmp(Z[s_local]->rule, posix)) return false;
    /* its name: the first of the table with that very rule, or one that
     * does the same ("ART3" and "<-03>3") */
    const char *name = NULL;
    for (int i = 0; i < agd_zone_names_n && !name; i++)
        if (!strcmp(agd_zone_rules[agd_zone_names[i].rule], posix)) name = agd_zone_names[i].name;
    int z = -1;
    if (!name) {
        z = agd_tz_posix(posix, posix);
        if (z < 0) {                    /* not a rule: better UTC than nothing */
            posix = UTC;
            name = "Etc/UTC";
        } else {
            for (int i = 0; i < agd_zone_names_n && !name; i++) {
                const char *r = agd_zone_rules[agd_zone_names[i].rule];
                posix_t a, b;
                if (!posix_parse(r, &a) || !posix_parse(posix, &b) || a.std != b.std || a.has_dst != b.has_dst) continue;
                if (a.has_dst && (a.dst != b.dst || rule_wall(&a.r[0], 2026) != rule_wall(&b.r[0], 2026) ||
                                  rule_wall(&a.r[1], 2027) != rule_wall(&b.r[1], 2027))) continue;
                name = agd_zone_names[i].name;
            }
        }
    }
    if (name) {
        int k = agd_tz_posix(name, posix);
        if (k >= 0) z = k;
    }
    bool changed = s_local < 0 || z < 0 || !same_zone(Z[s_local], Z[z]);
    if (z >= 0) s_local = z;
    return changed;
}

int64_t agd_dt_utc_at(const agd_dt_t *t, int64_t wall)
{
    switch (t->kind) {
    case AGD_T_UTC: return wall;
    case AGD_T_ZONE: return agd_tz_to_utc(t->zone, wall);
    default: return agd_tz_to_utc(s_local, wall);
    }
}

int64_t agd_dt_utc(const agd_dt_t *t) { return agd_dt_utc_at(t, t->wall); }

bool agd_dt_same(const agd_dt_t *a, const agd_dt_t *b)
{
    if (a->kind == b->kind && (a->kind != AGD_T_ZONE || a->zone == b->zone)) return a->wall == b->wall;
    if (a->kind != AGD_T_DATE && b->kind != AGD_T_DATE && (a->kind == AGD_T_FLOAT || b->kind == AGD_T_FLOAT))
        return a->wall == b->wall;      /* an EXDATE written with no zone means the event's */
    if (a->kind == AGD_T_DATE) return agd_day_of(b->wall) == agd_day_of(a->wall);
    if (b->kind == AGD_T_DATE) return agd_day_of(a->wall) == agd_day_of(b->wall);
    return agd_dt_utc(a) == agd_dt_utc(b);
}

/* ---- writing one ---------------------------------------------------------------------------------------- */

static void put_off(agd_buf_t *b, const char *name, int32_t o)
{
    char s = o < 0 ? '-' : '+';
    if (o < 0) o = -o;
    if (o % 60) agd_buf_printf(b, "%s:%c%02d%02d%02d\r\n", name, s, (int)(o / 3600), (int)(o / 60 % 60), (int)(o % 60));
    else agd_buf_printf(b, "%s:%c%02d%02d\r\n", name, s, (int)(o / 3600), (int)(o / 60 % 60));
}

static void put_when(agd_buf_t *b, int64_t wall)
{
    char t[24];
    agd_dt_t d = { .wall = wall, .kind = AGD_T_FLOAT };
    agd_dt_print(&d, t, sizeof t);
    agd_buf_str(b, t);
}

static void put_obs(agd_buf_t *b, const zone_t *z, const prule_t *r, bool dst, int32_t from, int32_t to)
{
    static const char *const WD[7] = { "SU", "MO", "TU", "WE", "TH", "FR", "SA" };
    const char *what = dst ? "DAYLIGHT" : "STANDARD";
    agd_buf_printf(b, "BEGIN:%s\r\n", what);
    put_off(b, "TZOFFSETFROM", from);
    put_off(b, "TZOFFSETTO", to);
    if (!r) {
        agd_buf_str(b, "DTSTART:19700101T000000\r\n");
    } else {
        int32_t shift = agd_day_of(r->sec);
        agd_buf_str(b, "DTSTART:");
        put_when(b, rule_wall(r, YEAR_FROM));
        agd_buf_str(b, "\r\n");
        int lo = r->w < 5 ? (r->w - 1) * 7 + 1 + shift : -7 + shift;
        int hi = lo + 6;
        if (r->kind == 'M' && !shift)
            agd_buf_printf(b, "RRULE:FREQ=YEARLY;BYMONTH=%d;BYDAY=%d%s\r\n", r->m, r->w == 5 ? -1 : r->w, WD[r->d]);
        else if (r->kind == 'M' && (r->w < 5 ? lo >= 1 && hi <= 28 : hi <= -1)) {
            /* "the first Saturday at 24:00": the Sunday of the 2nd to the 8th */
            agd_buf_printf(b, "RRULE:FREQ=YEARLY;BYMONTH=%d;BYDAY=%s;BYMONTHDAY=", r->m, WD[((r->d + shift) % 7 + 7) % 7]);
            for (int k = lo; k <= hi; k++) agd_buf_printf(b, "%s%d", k > lo ? "," : "", k);
            agd_buf_str(b, "\r\n");
        } else {
            for (int y = 2000; y < 2060; y++) {
                agd_buf_str(b, "RDATE:");
                put_when(b, rule_wall(r, y));
                agd_buf_str(b, "\r\n");
            }
        }
    }
    (void)z;
    agd_buf_printf(b, "END:%s\r\n", what);
}

void agd_tz_vtimezone(agd_buf_t *b, int zi)
{
    if (zi < 0 || zi >= s_n) return;
    const zone_t *z = Z[zi];
    if (z->raw) {
        agd_buf_str(b, z->raw);
        return;
    }
    posix_t p;
    if (!posix_parse(z->rule, &p)) return;
    agd_buf_printf(b, "BEGIN:VTIMEZONE\r\nTZID:%s\r\n", z->id);
    if (p.has_dst) {
        put_obs(b, z, &p.r[0], true, p.std, p.dst);
        put_obs(b, z, &p.r[1], false, p.dst, p.std);
    } else
        put_obs(b, z, NULL, false, p.std, p.std);
    agd_buf_str(b, "END:VTIMEZONE\r\n");
}
