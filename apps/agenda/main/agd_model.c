/*
 * P4OS - Agenda: events in memory, what of them falls between two moments,
 * and what changing a repeated one does (agd.h).
 *
 * An event is one block: the struct, its rule, its lists and its texts, one
 * after the other. A calendar of five thousand is then five thousand
 * blocks and not forty thousand, and changing one is making another and
 * putting it in its place.
 *
 * The exceptions of a series (RECURRENCE-ID) are events of their own in
 * the same list. agd_cal_link() hangs them from their series, which skips
 * the times they take over.
 */
#include "agd.h"
#ifndef AGD_HOST
#include "aos_hal.h"
#endif

#include <stdio.h>
#include <stdlib.h>

#define PER_EVENT_MAX 750               /* times of one event in one query: a rule by the second */

/* ---- one event ------------------------------------------------------------------------------------- */

static size_t up8(size_t n) { return (n + 7) & ~(size_t)7; }

agd_ev_t *agd_ev_dup(const agd_ev_t *e)
{
    const char *const s[6] = { e->uid, e->title, e->place, e->notes, e->url, e->extra };
    size_t n = up8(sizeof *e), l[6];
    if (e->rule) n += up8(sizeof *e->rule);
    n += up8(sizeof *e->ex * e->nex) + up8(sizeof *e->rd * e->nrd) + up8(sizeof *e->al * e->nal);
    for (int i = 0; i < 6; i++) n += l[i] = (s[i] ? strlen(s[i]) : 0) + 1;
    char *b = agd_alloc(n);
    if (!b) return NULL;
    agd_ev_t *o = (agd_ev_t *)b;
    *o = *e;
    char *p = b + up8(sizeof *e);
#define TAKE(field, count)                                          \
    if (e->field && (count)) {                                      \
        memcpy(p, e->field, sizeof *e->field * (size_t)(count));    \
        o->field = (void *)p;                                       \
        p += up8(sizeof *e->field * (size_t)(count));               \
    } else                                                          \
        o->field = NULL
    TAKE(rule, 1);
    TAKE(ex, e->nex);
    TAKE(rd, e->nrd);
    TAKE(al, e->nal);
#undef TAKE
    if (!o->ex) o->nex = 0;
    if (!o->rd) o->nrd = 0;
    if (!o->al) o->nal = 0;
    const char **d[6] = { &o->uid, &o->title, &o->place, &o->notes, &o->url, &o->extra };
    for (int i = 0; i < 6; i++) {
        if (l[i] > 1) memcpy(p, s[i], l[i]);
        *d[i] = p;
        p += l[i];
    }
    o->uh = agd_hash(o->uid);
    o->ovr = NULL;
    return o;
}

agd_ev_t *agd_ev_new(int type)
{
    agd_ev_t *e = agd_alloc(sizeof *e);
    if (!e) return NULL;
    e->type = (uint8_t)type;
    e->uid = e->title = e->place = e->notes = e->url = e->extra = "";
    return e;
}

bool agd_ev_allday(const agd_ev_t *e) { return e->start.kind == AGD_T_DATE; }

int64_t agd_ev_end(const agd_ev_t *e, int64_t wall, int64_t utc)
{
    if (agd_ev_allday(e)) return agd_local_utc(wall + (int64_t)(e->ddays > 0 ? e->ddays : 1) * AGD_DAY);
    if (e->ddays) return agd_dt_utc_at(&e->start, wall + (int64_t)e->ddays * AGD_DAY) + e->dur;
    return utc + (e->dur > 0 ? e->dur : 0);
}

/* ---- a calendar --------------------------------------------------------------------------------------- */

bool agd_cal_add(agd_cal_t *c, agd_ev_t *e)
{
    if (!e) return false;
    if (c->n == c->cap) {
        int cap = c->cap ? c->cap * 2 : 32;
        agd_ev_t **p = agd_realloc(c->ev, sizeof *p * (size_t)cap);
        if (!p) return false;
        c->ev = p;
        c->cap = cap;
    }
    c->ev[c->n++] = e;
    c->ver++;
    return true;
}

void agd_cal_del(agd_cal_t *c, agd_ev_t *e)
{
    for (int i = 0; i < c->n; i++) {
        if (c->ev[i] != e) continue;
        memmove(&c->ev[i], &c->ev[i + 1], sizeof *c->ev * (size_t)(c->n - i - 1));
        c->n--;
        c->ver++;
        agd_free(e);
        return;
    }
}

void agd_cal_clear(agd_cal_t *c)
{
    for (int i = 0; i < c->n; i++) agd_free(c->ev[i]);
    agd_free(c->ev);
    c->ev = NULL;
    c->n = c->cap = 0;
    c->ver++;
}

agd_ev_t *agd_cal_find(const agd_cal_t *c, const char *uid)
{
    uint32_t h = agd_hash(uid);
    for (int i = 0; i < c->n; i++)
        if (c->ev[i]->uh == h && c->ev[i]->rid.kind == AGD_T_NONE && !strcmp(c->ev[i]->uid, uid)) return c->ev[i];
    return NULL;
}

agd_ev_t *agd_cal_find_rid(const agd_cal_t *c, const char *uid, int64_t rid_wall)
{
    uint32_t h = agd_hash(uid);
    for (int i = 0; i < c->n; i++)
        if (c->ev[i]->uh == h && c->ev[i]->rid.kind != AGD_T_NONE && c->ev[i]->rid.wall == rid_wall &&
            !strcmp(c->ev[i]->uid, uid)) return c->ev[i];
    return NULL;
}

/* Nothing of an event happens before lo nor after hi. */
static void bounds(agd_ev_t *e, agd_iter_t *it)
{
    if (e->start.kind == AGD_T_NONE) {
        e->lo = INT64_MIN;
        e->hi = AGD_FOREVER;
        return;
    }
    int64_t u = agd_dt_utc(&e->start);
    e->lo = u;
    e->hi = agd_ev_end(e, e->start.wall, u);
    int64_t len = e->hi - e->lo;
    if (e->rule) {
        const agd_rule_t *r = e->rule;
        if (r->count && it) {
            int64_t w, last = e->start.wall;
            int k = 0;
            agd_iter_init(it, r, &e->start);
            while (k++ < 20000 && agd_iter_next(it, &w)) last = w;
            e->hi = agd_dt_utc_at(&e->start, last) + len;
        } else if (r->until.kind != AGD_T_NONE)
            e->hi = agd_dt_utc(&r->until) + (r->until.kind == AGD_T_DATE ? AGD_DAY : 0) + len;
        else
            e->hi = AGD_FOREVER;
    }
    for (int i = 0; i < e->nrd; i++) {
        int64_t t = agd_dt_utc(&e->rd[i]);
        if (t < e->lo) e->lo = t;
        if (e->hi != AGD_FOREVER && t + len > e->hi) e->hi = t + len;
    }
    /* whole days and times with no zone move with the board's, and a night
     * the clock changes is an hour longer */
    e->lo -= AGD_DAY;
    if (e->hi != AGD_FOREVER) e->hi += AGD_DAY;
}

static int cmp_uh(const void *a, const void *b)
{
    uint32_t x = (*(agd_ev_t *const *)a)->uh, y = (*(agd_ev_t *const *)b)->uh;
    return x < y ? -1 : x > y;
}

void agd_cal_link(agd_cal_t *c)
{
    agd_iter_t *it = agd_alloc(sizeof *it);
    int exc = 0;
    for (int i = 0; i < c->n; i++) {
        c->ev[i]->ovr = NULL;
        bounds(c->ev[i], it);
        exc += c->ev[i]->rid.kind != AGD_T_NONE;
    }
    agd_free(it);
    c->ver++;
    if (!exc) return;
    agd_ev_t **m = agd_alloc(sizeof *m * (size_t)(c->n - exc + 1));
    if (!m) return;
    int nm = 0;
    for (int i = 0; i < c->n; i++) if (c->ev[i]->rid.kind == AGD_T_NONE) m[nm++] = c->ev[i];
    qsort(m, (size_t)nm, sizeof *m, cmp_uh);
    for (int i = 0; i < c->n; i++) {
        agd_ev_t *e = c->ev[i];
        if (e->rid.kind == AGD_T_NONE) continue;
        int a = 0, b = nm;
        while (a < b) {
            int k = (a + b) / 2;
            if (m[k]->uh < e->uh) a = k + 1;
            else b = k;
        }
        while (a < nm && m[a]->uh == e->uh && strcmp(m[a]->uid, e->uid)) a++;
        if (a < nm && m[a]->uh == e->uh) {
            e->ovr = m[a]->ovr;
            m[a]->ovr = e;
        }
    }
    agd_free(m);
}

/* ---- what happens when -------------------------------------------------------------------------------- */

static bool taken_off(const agd_ev_t *e, int64_t wall)
{
    agd_dt_t t = e->start;
    t.wall = wall;
    for (int i = 0; i < e->nex; i++) if (agd_dt_same(&e->ex[i], &t)) return true;
    for (const agd_ev_t *o = e->ovr; o; o = o->ovr) if (agd_dt_same(&o->rid, &t)) return true;
    return false;
}

static bool emit(agd_occs_t *out, agd_ev_t *e, int cal, int64_t wall, int64_t utc, int64_t from, int64_t to)
{
    agd_occ_t o = { .ev = e, .wall = wall, .cal = (int16_t)cal, .age = -1 };
    o.t1 = agd_ev_end(e, wall, utc);
    o.allday = agd_ev_allday(e);
    if (o.allday) {
        o.day0 = agd_day_of(wall);
        o.day1 = o.day0 + (e->ddays > 1 ? e->ddays : 1) - 1;
        o.t0 = agd_local_utc(agd_wall(o.day0, 0));
    } else {
        o.t0 = utc;
        o.day0 = agd_day_of(agd_local(o.t0));
        o.day1 = o.t1 > o.t0 ? agd_day_of(agd_local(o.t1 - 1)) : o.day0;
    }
    if (o.t0 >= to || (o.t1 <= from && !(o.t1 == o.t0 && o.t0 >= from))) return true;
    if (e->flags & AGD_FL_BDAY && !(e->flags & AGD_FL_NOYEAR)) {
        int y, y0;
        agd_civil(o.day0, &y, NULL, NULL);
        agd_civil(agd_day_of(e->start.wall), &y0, NULL, NULL);
        o.age = (int16_t)(y - y0);
    }
    if (out->n >= (out->max ? out->max : 4000)) return false;
    if (out->n == out->cap) {
        int cap = out->cap ? out->cap * 2 : 64;
        agd_occ_t *p = agd_realloc(out->o, sizeof *p * (size_t)cap);
        if (!p) return false;
        out->o = p;
        out->cap = cap;
    }
    out->o[out->n++] = o;
    return true;
}

void agd_occ_ev(agd_occs_t *out, agd_ev_t *e, int cal, int64_t from, int64_t to)
{
    if (e->start.kind == AGD_T_NONE || e->flags & AGD_FL_CANCELLED || e->hi < from || e->lo > to) return;
    int64_t u0 = agd_dt_utc(&e->start);
    if (e->rid.kind != AGD_T_NONE || (!e->rule && !e->nrd)) {
        if (e->rid.kind != AGD_T_NONE || !taken_off(e, e->start.wall)) emit(out, e, cal, e->start.wall, u0, from, to);
        return;
    }
    int64_t len = agd_ev_end(e, e->start.wall, u0) - u0;
    if (e->rule) {
        agd_iter_t *it = agd_alloc(sizeof *it);
        if (!it) return;
        agd_iter_init(it, e->rule, &e->start);
        agd_iter_seek(it, from - len - 2 * AGD_DAY);
        int64_t w;
        for (int k = 0; k < PER_EVENT_MAX && agd_iter_next(it, &w);) {
            int64_t u = agd_dt_utc_at(&e->start, w);
            if (u >= to + AGD_DAY) break;
            if (u + len + AGD_DAY < from || taken_off(e, w)) continue;
            k++;
            if (!emit(out, e, cal, w, u, from, to)) break;
        }
        agd_free(it);
    } else if (!taken_off(e, e->start.wall))
        emit(out, e, cal, e->start.wall, u0, from, to);
    for (int i = 0; i < e->nrd; i++) {
        int64_t u = agd_dt_utc(&e->rd[i]), w = e->rd[i].wall;
        bool same = e->rd[i].kind == e->start.kind && e->rd[i].zone == e->start.zone;
        if (!same && e->start.kind == AGD_T_DATE) w = agd_wall(agd_day_of(w), 0);
        else if (!same) w = e->start.kind == AGD_T_UTC ? u : agd_tz_to_wall(e->start.kind == AGD_T_ZONE ? e->start.zone : agd_tz_local(), u);
        if (w == e->start.wall || taken_off(e, w) || (e->rule && agd_rule_has(e->rule, &e->start, w))) continue;
        emit(out, e, cal, w, u, from, to);
    }
}

void agd_occ_cal(agd_occs_t *out, const agd_cal_t *c, int cal, int64_t from, int64_t to)
{
    for (int i = 0; i < c->n; i++)
        if (c->ev[i]->type == AGD_EVENT) agd_occ_ev(out, c->ev[i], cal, from, to);
}

static int cmp_occ(const void *x, const void *y)
{
    const agd_occ_t *a = x, *b = y;
    if (a->day0 != b->day0) return a->day0 < b->day0 ? -1 : 1;
    if (a->allday != b->allday) return a->allday ? -1 : 1;
    if (a->t0 != b->t0) return a->t0 < b->t0 ? -1 : 1;
    if (a->t1 != b->t1) return a->t1 > b->t1 ? -1 : 1;
    if (a->cal != b->cal) return a->cal - b->cal;
    return strcmp(a->ev->title, b->ev->title);
}

void agd_occ_sort(agd_occs_t *out)
{
    if (out->n > 1) qsort(out->o, (size_t)out->n, sizeof *out->o, cmp_occ);
}

void agd_occ_free(agd_occs_t *out)
{
    agd_free(out->o);
    memset(out, 0, sizeof *out);
}

/* ---- side by side --------------------------------------------------------------------------------------- */

void agd_spans(agd_span_t *s, int n)
{
    if (n < 1) return;
    int16_t *ix = agd_alloc(sizeof *ix * (size_t)n * 2);
    if (!ix) return;
    int16_t *grp = ix + n;
    for (int i = 0; i < n; i++) {               /* by start, the longer first */
        int j = i;
        while (j && (s[ix[j - 1]].a > s[i].a || (s[ix[j - 1]].a == s[i].a && s[ix[j - 1]].b < s[i].b))) ix[j] = ix[j - 1], j--;
        ix[j] = (int16_t)i;
    }
    int ng = 0, cols = 0;
    int32_t end = INT32_MIN;
    for (int i = 0; i <= n; i++) {
        agd_span_t *e = i < n ? &s[ix[i]] : NULL;
        if (!e || e->a >= end) {                /* nothing before it reaches here: a group is whole */
            for (int k = 0; k < ng; k++) s[grp[k]].cols = (int16_t)cols;
            ng = cols = 0;
            end = INT32_MIN;
            if (!e) break;
        }
        int c = 0;
        for (bool hit = true; hit;) {
            hit = false;
            for (int k = 0; k < ng && !hit; k++)
                if (s[grp[k]].col == c && s[grp[k]].b > e->a) hit = true;
            if (hit) c++;
        }
        e->col = (int16_t)c;
        if (c + 1 > cols) cols = c + 1;
        if (e->b > end) end = e->b;
        grp[ng++] = ix[i];
    }
    agd_free(ix);
}

/* ---- changing a series ----------------------------------------------------------------------------------- */

static agd_ev_t *swap(agd_cal_t *c, agd_ev_t *old, const agd_ev_t *with)
{
    agd_ev_t *n = agd_ev_dup(with);
    if (!n) return NULL;
    for (int i = 0; i < c->n; i++)
        if (c->ev[i] == old) {
            c->ev[i] = n;
            c->ver++;
            agd_free(old);
            return n;
        }
    if (agd_cal_add(c, n)) return n;
    agd_free(n);
    return NULL;
}

static bool same_uid(const agd_ev_t *a, const agd_ev_t *b) { return a->uh == b->uh && !strcmp(a->uid, b->uid); }

/* The exceptions of m from 'from' on (INT64_MIN: all) */
static void drop_exceptions(agd_cal_t *c, const agd_ev_t *m, int64_t from)
{
    for (int i = c->n - 1; i >= 0; i--)
        if (c->ev[i] != m && c->ev[i]->rid.kind != AGD_T_NONE && c->ev[i]->rid.wall >= from && same_uid(c->ev[i], m))
            agd_cal_del(c, c->ev[i]);
}

/* m ends before the time at 'wall'. */
static agd_ev_t *cut(agd_cal_t *c, agd_ev_t *m, int64_t wall)
{
    agd_ev_t t = *m;
    agd_rule_t r;
    memset(&r, 0, sizeof r);
    if (m->rule) {
        r = *m->rule;
        r.count = 0;
        r.until = m->start;
        if (m->start.kind == AGD_T_DATE) r.until.wall = wall - AGD_DAY;
        else if (m->start.kind == AGD_T_FLOAT) r.until.wall = wall - 1;
        else r.until = (agd_dt_t){ .wall = agd_dt_utc_at(&m->start, wall) - 1, .kind = AGD_T_UTC };
        t.rule = &r;
    }
    agd_dt_t *l = agd_alloc(sizeof *l * (size_t)(m->nex + m->nrd + 1));
    if (!l) return NULL;
    int64_t lim = agd_dt_utc_at(&m->start, wall);
    int nx = 0, nd = 0;
    for (int i = 0; i < m->nex; i++) if (agd_dt_utc(&m->ex[i]) < lim) l[nx++] = m->ex[i];
    for (int i = 0; i < m->nrd; i++) if (agd_dt_utc(&m->rd[i]) < lim) l[nx + nd++] = m->rd[i];
    t.ex = l;
    t.nex = (uint16_t)nx;
    t.rd = l + nx;
    t.nrd = (uint16_t)nd;
    t.seq++;
    agd_ev_t *n = swap(c, m, &t);
    agd_free(l);
    return n;
}

bool agd_edit_del(agd_cal_t *c, agd_ev_t *m, int64_t wall, int scope)
{
    if (m->rid.kind != AGD_T_NONE) {
        agd_ev_t *master = agd_cal_find(c, m->uid);
        int64_t rid = m->rid.wall;
        if (!master) {
            agd_cal_del(c, m);
            agd_cal_link(c);
            return true;
        }
        m = master;
        wall = rid;
    }
    if (scope == AGD_ALL || (!m->rule && !m->nrd) || (scope == AGD_FOLLOWING && wall <= m->start.wall)) {
        drop_exceptions(c, m, INT64_MIN);
        agd_cal_del(c, m);
    } else if (scope == AGD_FOLLOWING) {
        drop_exceptions(c, m, wall);
        if (!cut(c, m, wall)) return false;
    } else {
        agd_ev_t *o = agd_cal_find_rid(c, m->uid, wall);
        if (o) agd_cal_del(c, o);
        agd_ev_t t = *m;
        t.ex = agd_alloc(sizeof *t.ex * (size_t)(m->nex + 1));
        if (!t.ex) return false;
        if (m->nex) memcpy(t.ex, m->ex, sizeof *t.ex * m->nex);
        t.ex[m->nex] = m->start;
        t.ex[m->nex].wall = wall;
        t.nex++;
        t.seq++;
        agd_dt_t *l = t.ex;
        bool ok = swap(c, m, &t) != NULL;
        agd_free(l);
        if (!ok) return false;
    }
    agd_cal_link(c);
    return true;
}

/* How many times of a series come before one of them */
static int before(const agd_ev_t *m, int64_t wall)
{
    agd_iter_t *it = agd_alloc(sizeof *it);
    if (!it) return 0;
    int n = 0;
    int64_t w;
    agd_iter_init(it, m->rule, &m->start);
    while (n < 20000 && agd_iter_next(it, &w) && w < wall) n++;
    agd_free(it);
    return n;
}

void agd_ev_uid(char *out, size_t n)
{
    static uint32_t seq;
    static uint32_t seed;
#ifdef AGD_HOST
    if (!seed) seed = 0x9E3779B9u;
#else
    uint32_t r = 0;
    aos_hal_random(&r, sizeof r);
    seed ^= r;
#endif
    seed = seed * 1664525u + 1013904223u;
    uint32_t a = seed;
    seed = seed * 1664525u + 1013904223u;
    snprintf(out, n, "%08lx%08lx-%lu@p4os", (unsigned long)a, (unsigned long)seed, (unsigned long)++seq);
}

agd_ev_t *agd_edit_put(agd_cal_t *c, agd_ev_t *m, int64_t wall, int scope, const agd_ev_t *e)
{
    agd_ev_t t = *e, *n = NULL;
    agd_rule_t r;
    if (e->rule) {
        r = *e->rule;
        t.rule = &r;
    }
    bool series = m->rule || m->nrd;
    t.created = m->created;
    t.seq = m->seq + 1;
    t.extra = m->extra;

    if (m->rid.kind != AGD_T_NONE || (series && scope == AGD_ONLY)) {
        /* one of them, by itself */
        t.uid = m->uid;
        t.rule = NULL;
        t.ex = t.rd = NULL;
        t.nex = t.nrd = 0;
        if (m->rid.kind != AGD_T_NONE) t.rid = m->rid;
        else {
            t.rid = m->start;
            t.rid.wall = wall;
        }
        agd_ev_t *o = m->rid.kind != AGD_T_NONE ? m : agd_cal_find_rid(c, m->uid, wall);
        n = swap(c, o, &t);             /* no such o: it is added */
        if (n) agd_cal_link(c);
        return n;
    }

    if (scope == AGD_FOLLOWING && series && wall <= m->start.wall) scope = AGD_ALL;
    bool like = t.start.kind == m->start.kind && t.start.zone == m->start.zone;
    int64_t by = t.start.wall - wall;           /* how far the form moved it */
    agd_dt_t *l = NULL;
    char uid[48];
    if (series && scope == AGD_FOLLOWING) {
        if (t.rule && m->rule && m->rule->count && r.count == m->rule->count) {
            r.count -= before(m, wall);
            if (r.count < 1) r.count = 1;
        }
        agd_ev_uid(uid, sizeof uid);
        t.uid = uid;
        t.seq = 0;
    } else {
        t.uid = m->uid;
        if (series && like) t.start.wall = m->start.wall + by;
        else if (series) {
            /* whole days now, or no longer: the first one keeps its date */
            t.start.wall = agd_wall(agd_day_of(m->start.wall) + agd_day_of(t.start.wall) - agd_day_of(wall), agd_sec_of(t.start.wall));
        }
    }
    if (t.rule) {
        int64_t a = agd_rule_align(&r, &t.start);
        if (a != t.start.wall && t.end.kind != AGD_T_NONE) t.end.wall += a - t.start.wall;
        t.start.wall = a;
    }
    /* the dates taken off and the added ones, moved with it, when they still
     * are times of the series */
    t.ex = t.rd = NULL;
    t.nex = t.nrd = 0;
    if (series && like && t.rule && (m->nex || m->nrd)) {
        l = agd_alloc(sizeof *l * (size_t)(m->nex + m->nrd));
        if (!l) return NULL;
        int k = 0;
        for (int i = 0; i < m->nex; i++) {
            agd_dt_t x = m->ex[i];
            if (scope == AGD_FOLLOWING && agd_dt_utc(&x) < agd_dt_utc_at(&m->start, wall)) continue;
            if (x.kind != m->start.kind || x.zone != m->start.zone) {
                x.wall = m->start.kind == AGD_T_DATE ? agd_wall(agd_day_of(x.wall), 0) : m->start.kind == AGD_T_UTC ? agd_dt_utc(&x) :
                         agd_tz_to_wall(m->start.kind == AGD_T_ZONE ? m->start.zone : agd_tz_local(), agd_dt_utc(&x));
                x.kind = m->start.kind;
                x.zone = m->start.zone;
            }
            x.wall += by;
            if (agd_rule_has(&r, &t.start, x.wall)) l[k++] = x;
        }
        t.ex = l;
        t.nex = (uint16_t)k;
        for (int i = 0; i < m->nrd; i++) {
            if (scope == AGD_FOLLOWING && agd_dt_utc(&m->rd[i]) < agd_dt_utc_at(&m->start, wall)) continue;
            l[k] = m->rd[i];
            l[k++].wall += by;
            t.nrd++;
        }
        t.rd = l + t.nex;
    }
    if (series) {
        for (int i = c->n - 1; i >= 0; i--) {
            agd_ev_t *o = c->ev[i];
            if (o == m || o->rid.kind == AGD_T_NONE || !same_uid(o, m)) continue;
            if (scope == AGD_FOLLOWING && o->rid.wall < wall) continue;
            if (!like || !t.rule || !agd_rule_has(&r, &t.start, o->rid.wall + by)) {
                agd_cal_del(c, o);
                continue;
            }
            agd_ev_t x = *o;
            x.uid = t.uid;
            x.rid.wall += by;
            swap(c, o, &x);
        }
    }
    if (series && scope == AGD_FOLLOWING) {
        n = agd_ev_dup(&t);             /* before the cut: t's texts may be m's */
        if (n && (!cut(c, m, wall) || !agd_cal_add(c, n))) {
            agd_free(n);
            n = NULL;
        }
    } else
        n = swap(c, m, &t);
    agd_free(l);
    agd_cal_link(c);
    return n;
}

/* ---- tasks -------------------------------------------------------------------------------------------------- */

int64_t agd_todo_due(const agd_ev_t *e, bool *has_time)
{
    const agd_dt_t *t = e->end.kind != AGD_T_NONE ? &e->end : &e->start;
    if (has_time) *has_time = t->kind != AGD_T_NONE && t->kind != AGD_T_DATE;
    return t->kind == AGD_T_NONE ? AGD_FOREVER : agd_dt_utc(t);
}

bool agd_todo_done(agd_cal_t *c, agd_ev_t *e, bool done, int64_t now)
{
    agd_ev_t t = *e;
    t.seq++;
    t.modified = now;
    if (done && e->rule && e->start.kind != AGD_T_NONE) {
        /* the next time after this one, and after today when it was late */
        agd_iter_t *it = agd_alloc(sizeof *it);
        if (!it) return false;
        int64_t late = agd_wall(agd_day_of(agd_local(now)) + 1, 0), w, next = 0;
        bool found = false;
        int gone = 0;
        agd_iter_init(it, e->rule, &e->start);
        while (!found && gone < 20000 && agd_iter_next(it, &w)) {
            if (w > e->start.wall && w >= late) {
                found = true;
                next = w;
            } else
                gone++;
        }
        agd_free(it);
        if (found) {
            char uid[48];
            agd_ev_t d = t;
            agd_ev_uid(uid, sizeof uid);
            d.uid = uid;
            d.rule = NULL;
            d.nex = d.nrd = d.nal = 0;
            d.flags |= AGD_FL_DONE;
            d.pct = 100;
            d.done_at = now;
            agd_ev_t *p = agd_ev_dup(&d);
            if (p && !agd_cal_add(c, p)) agd_free(p);
            agd_rule_t r = *e->rule;
            if (r.count) r.count -= gone;
            t.rule = &r;
            if (t.end.kind != AGD_T_NONE) t.end.wall += next - t.start.wall;
            t.start.wall = next;
            swap(c, e, &t);
            agd_cal_link(c);
            return false;
        }
    }
    if (done) {
        t.flags |= AGD_FL_DONE;
        t.pct = 100;
        t.done_at = now;
    } else {
        t.flags &= (uint16_t)~AGD_FL_DONE;
        t.pct = 0;
        t.done_at = 0;
    }
    swap(c, e, &t);
    agd_cal_link(c);
    return done;
}

/* ---- birthdays ------------------------------------------------------------------------------------------------ */

/* Somebody born on a 29 February has a birthday every year. A plain yearly
 * rule gives one in four, so theirs says "the last day of February" or
 * "the 60th day of the year" (which is 1 March when there is no 29), and
 * any other calendar reads both the same way. */
bool agd_bday_make(agd_ev_t *e, agd_rule_t *r, int y, int m, int d, int feb29)
{
    if (m < 1 || m > 12 || d < 1 || d > agd_dim(y ? y : 2000, m)) return false;
    e->flags |= AGD_FL_BDAY | AGD_FL_FREE;
    e->flags &= (uint16_t)~AGD_FL_NOYEAR;
    if (!y) {
        e->flags |= AGD_FL_NOYEAR;
        y = 1604;                       /* what the iPhone writes for "no year" */
    }
    e->start = (agd_dt_t){ .wall = agd_wall(agd_days(y, m, d), 0), .kind = AGD_T_DATE };
    e->end = (agd_dt_t){ .kind = AGD_T_NONE };
    e->ddays = 1;
    e->dur = 0;
    memset(r, 0, sizeof *r);
    r->freq = AGD_F_YEAR;
    r->interval = 1;
    if (m == 2 && d == 29) {
        if (feb29 == AGD_MAR1) {
            r->nbyyday = 1;
            r->byyday[0] = 60;
        } else {
            r->bymonth = 1u << 2;
            r->bymday_neg = 1u << 1;
        }
    }
    e->rule = r;
    return true;
}

void agd_bday_date(const agd_ev_t *e, int *y, int *m, int *d)
{
    agd_civil(agd_day_of(e->start.wall), y, m, d);
    if (e->flags & AGD_FL_NOYEAR && y) *y = 0;
}

bool agd_bday_next(const agd_ev_t *e, int32_t from, int32_t *day, int *age)
{
    int y0, m, d, y;
    if (e->start.kind == AGD_T_NONE) return false;
    agd_civil(agd_day_of(e->start.wall), &y0, &m, &d);
    agd_civil(from, &y, NULL, NULL);
    if (y < y0) y = y0;
    for (;; y++) {
        int32_t t;
        if (m == 2 && d == 29 && !agd_leap(y)) t = e->rule && e->rule->nbyyday ? agd_days(y, 3, 1) : agd_days(y, 2, 28);
        else t = agd_days(y, m, d);
        if (t < from) continue;
        *day = t;
        if (age) *age = e->flags & AGD_FL_NOYEAR ? -1 : y - y0;
        return true;
    }
}

/* ---- two calendars into one -------------------------------------------------------------------------------------- */

void agd_cal_merge(agd_cal_t *to, agd_cal_t *from, int types, int *added, int *updated, int *same)
{
    int na = 0, nu = 0, ns = 0, keep = 0;
    int had = to->n;                    /* what comes is new to what was there, not to itself */
    for (int i = 0; i < from->n; i++) {
        agd_ev_t *e = from->ev[i], *o = NULL;
        if (!(types >> e->type & 1)) {
            from->ev[keep++] = e;
            continue;
        }
        for (int k = 0; k < had && !o; k++) {
            agd_ev_t *x = to->ev[k];
            if (x->uh == e->uh && x->rid.kind == e->rid.kind && x->rid.wall == e->rid.wall && !strcmp(x->uid, e->uid)) o = x;
        }
        if (!o) {
            if (agd_cal_add(to, e)) na++;
            else agd_free(e);
        } else if (e->seq > o->seq || (e->seq == o->seq && e->modified > o->modified)) {
            for (int k = 0; k < had; k++) if (to->ev[k] == o) to->ev[k] = e;
            agd_free(o);
            nu++;
        } else {
            agd_free(e);
            ns++;
        }
    }
    from->n = keep;
    agd_cal_link(to);
    if (added) *added = na;
    if (updated) *updated = nu;
    if (same) *same = ns;
}
