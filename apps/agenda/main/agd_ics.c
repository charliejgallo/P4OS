/*
 * P4OS - Agenda: reading and writing iCalendar, RFC 5545 (agd.h).
 *
 * The reader goes line by line and keeps in memory only what it is
 * reading, so a subscription of some megabytes does not need them twice.
 * It is forgiving: files in the wild come with bare LF, a BOM, Latin-1, no
 * UID, a DTEND before its DTSTART. What it cannot make sense of is counted
 * and skipped, never fatal.
 *
 * A TZID may be named before its VTIMEZONE comes, so while reading a time's
 * zone is a place in a list of names, and they become zones at the end.
 *
 * What it does not understand of an event (ATTENDEE, CATEGORIES, X-...) is
 * kept in 'extra' and written back, except in a subscription, which nobody
 * writes.
 */
#include "agd.h"

#include <stdio.h>
#include <stdlib.h>

#define LINE_MAX_   65536
#define TZ_MAX      64
#define DATES_MAX   2000                /* EXDATE or RDATE of one event */

/* ---- small ones ------------------------------------------------------------------------------------ */

/* "P1DT2H", "-PT15M", "P2W": nominal days, and seconds */
bool agd_dur_parse(const char *s, int32_t *days, int64_t *secs)
{
    int sign = 1;
    if (*s == '+' || *s == '-') sign = *s++ == '-' ? -1 : 1;
    if (*s != 'P' && *s != 'p') return false;
    s++;
    bool time = false, any = false;
    int64_t d = 0, t = 0;
    for (; *s; s++) {
        if (*s == 'T' || *s == 't') {
            if (time) return false;
            time = true;
            continue;
        }
        if (*s < '0' || *s > '9') return false;
        int64_t v = 0;
        while (*s >= '0' && *s <= '9') {
            if (v < 100000000) v = v * 10 + *s - '0';
            s++;
        }
        any = true;
        switch (*s) {
        case 'W': case 'w': d += v * 7; break;
        case 'D': case 'd': d += v; break;
        case 'H': case 'h': t += v * 3600; break;
        case 'M': case 'm': t += v * 60; break;
        case 'S': case 's': t += v; break;
        default: return false;
        }
    }
    if (!any || d > 36500 || t > 36500LL * AGD_DAY) return false;
    *days = (int32_t)(sign * d);
    *secs = sign * t;
    return true;
}

/* "\, \; \n \\" back to what they are, in place */
static void unescape(char *s)
{
    char *w = s;
    for (; *s; s++) {
        if (*s == '\\' && s[1]) {
            s++;
            *w++ = *s == 'n' || *s == 'N' ? '\n' : *s;
        } else if (*s != '\r')
            *w++ = *s;
    }
    *w = 0;
}

static uint32_t color_of(const char *s)
{
    static const struct { const char *name; uint32_t c; } CSS[] = {
        { "red", 0xFF0000 }, { "green", 0x008000 }, { "blue", 0x0000FF }, { "yellow", 0xFFFF00 }, { "orange", 0xFFA500 },
        { "purple", 0x800080 }, { "pink", 0xFFC0CB }, { "brown", 0xA52A2A }, { "gray", 0x808080 }, { "grey", 0x808080 },
        { "teal", 0x008080 }, { "navy", 0x000080 }, { "maroon", 0x800000 }, { "olive", 0x808000 }, { "lime", 0x00FF00 },
        { "aqua", 0x00FFFF }, { "cyan", 0x00FFFF }, { "magenta", 0xFF00FF }, { "fuchsia", 0xFF00FF }, { "tomato", 0xFF6347 },
        { "turquoise", 0x40E0D0 }, { "violet", 0xEE82EE }, { "indigo", 0x4B0082 }, { "gold", 0xFFD700 }, { "crimson", 0xDC143C },
        { "salmon", 0xFA8072 }, { "steelblue", 0x4682B4 }, { "royalblue", 0x4169E1 }, { "dodgerblue", 0x1E90FF },
        { "seagreen", 0x2E8B57 }, { "limegreen", 0x32CD32 }, { "slategray", 0x708090 },
    };
    while (*s == ' ') s++;
    if (*s == '#') {
        char h[7] = { 0 };
        for (int i = 0; i < 6; i++) {
            char c = s[1 + i];
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return 0;
            h[i] = c;
        }
        uint32_t v = (uint32_t)strtoul(h, NULL, 16);
        return v ? v : 0x010101;        /* 0 means "none" */
    }
    for (unsigned i = 0; i < sizeof CSS / sizeof *CSS; i++) if (agd_ieq(s, CSS[i].name)) return CSS[i].c;
    return 0;
}

/* ---- a line ---------------------------------------------------------------------------------------- */

typedef struct {
    agd_read_fn rd;
    void       *ctx;
    char        in[4096];
    int         n, at;
    bool        eof, err;
    agd_buf_t   l;                      /* the line, unfolded */
    bool        first;
} lines_t;

static int peek(lines_t *f)
{
    if (f->at == f->n) {
        if (f->eof) return -1;
        f->n = f->rd(f->ctx, f->in, (int)sizeof f->in);
        f->at = 0;
        if (f->n <= 0) {
            f->err = f->n < 0;
            f->eof = true;
            f->n = 0;
            return -1;
        }
    }
    return (unsigned char)f->in[f->at];
}

/* The next line with something in it */
static bool next_line(lines_t *f)
{
    f->l.n = 0;
    agd_buf_add(&f->l, "", 0);
    for (;;) {
        int c = peek(f);
        if (c < 0) break;
        f->at++;
        if (c == '\r' || c == '\n') {
            if (c == '\r' && peek(f) == '\n') f->at++;
            int d = peek(f);
            if ((d == ' ' || d == '\t') && f->l.n) {
                f->at++;                /* folded: it goes on */
                continue;
            }
            if (f->l.n) break;
            continue;
        }
        if (!c) continue;
        if (f->l.n < LINE_MAX_) agd_buf_ch(&f->l, (char)c);
    }
    if (!f->first) {
        f->first = true;
        if (f->l.n >= 3 && !memcmp(f->l.p, "\xEF\xBB\xBF", 3)) {
            memmove(f->l.p, f->l.p + 3, f->l.n - 2);
            f->l.n -= 3;
        }
    }
    return f->l.n && !f->l.oom;
}

typedef struct {
    char *name, *par, *val;             /* par: ";A=B;C=D" with its first ';' off, or "" */
} prop_t;

/* Cuts the line: name, parameters, value */
static bool split(char *s, prop_t *p)
{
    bool q = false;
    char *c = s, *semi = NULL;
    for (; *c; c++) {
        if (*c == '"') q = !q;
        else if (!q && *c == ';' && !semi) semi = c;
        else if (!q && *c == ':') break;
    }
    if (!*c) {                          /* a quote that never closes */
        c = strchr(s, ':');
        if (!c) return false;
        if (semi > c) semi = NULL;
    }
    *c = 0;
    p->val = c + 1;
    p->name = s;
    p->par = "";
    if (semi) {
        *semi = 0;
        p->par = semi + 1;
    }
    return *s != 0;
}

static bool param(const prop_t *p, const char *key, char *out, size_t n)
{
    size_t k = strlen(key);
    for (const char *s = p->par; *s;) {
        bool q = false;
        const char *e = s;
        for (; *e && (q || *e != ';'); e++) if (*e == '"') q = !q;
        if (agd_istarts(s, key) && s[k] == '=') {
            s += k + 1;
            size_t l = (size_t)(e - s);
            if (l >= 2 && *s == '"' && e[-1] == '"') s++, l -= 2;
            if (l >= n) l = n - 1;
            memcpy(out, s, l);
            out[l] = 0;
            return true;
        }
        s = *e ? e + 1 : e;
    }
    return false;
}

/* ---- the reader ------------------------------------------------------------------------------------- */

typedef struct {
    agd_cal_t  *c;
    agd_read_t *o;
    lines_t     f;
    char        tz[TZ_MAX][72];
    int16_t     own[TZ_MAX];            /* the zone of its VTIMEZONE + 1 */
    int         ntz;
    /* the event being read */
    agd_ev_t    e;
    agd_rule_t  rule;
    bool        has_due, dur_seen;
    agd_dt_t    due;
    agd_dt_t   *ex, *rd;
    int         nex, nrd, cex, crd;
    agd_alarm_t al[AGD_ALARMS_MAX];
    char       *uid, *title, *place, *notes, *url;
    agd_buf_t   extra;
    bool        bad;
} rd_t;

static int slot(rd_t *r, const char *tzid)
{
    char id[72];
    agd_copy(id, sizeof id, tzid);
    for (int i = 0; i < r->ntz; i++) if (!strcmp(r->tz[i], id)) return i;
    if (r->ntz == TZ_MAX) return -1;
    memcpy(r->tz[r->ntz], id, sizeof id);
    return r->ntz++;
}

static bool when(rd_t *r, const prop_t *p, const char *v, agd_dt_t *t)
{
    char id[128];
    if (!agd_dt_parse(t, v)) return false;
    if (t->kind == AGD_T_FLOAT && param(p, "TZID", id, sizeof id) && id[0]) {
        int k = slot(r, id);
        if (k >= 0) {
            t->kind = AGD_T_ZONE;
            t->zone = (int16_t)k;
        }
    }
    return true;
}

static void whens(rd_t *r, prop_t *p, agd_dt_t **l, int *n, int *cap)
{
    for (char *s = p->val; s && *s;) {
        char *e = strchr(s, ',');
        if (e) *e = 0;
        char *per = strchr(s, '/');             /* RDATE;VALUE=PERIOD: when it starts */
        if (per) *per = 0;
        agd_dt_t t;
        if (*n < DATES_MAX && when(r, p, agd_trim(s), &t)) {
            if (*n == *cap) {
                int k = *cap ? *cap * 2 : 8;
                agd_dt_t *q = agd_realloc(*l, sizeof *q * (size_t)k);
                if (!q) return;
                *l = q;
                *cap = k;
            }
            (*l)[(*n)++] = t;
        }
        s = e ? e + 1 : NULL;
    }
}

static void text(char **to, const char *v)
{
    agd_free(*to);
    *to = agd_strdup(v);
    if (*to) unescape(*to);
}

static void ev_reset(rd_t *r, int type)
{
    memset(&r->e, 0, sizeof r->e);
    r->e.type = (uint8_t)type;
    r->nex = r->nrd = 0;
    r->has_due = r->dur_seen = r->bad = false;
    agd_free(r->uid);
    agd_free(r->title);
    agd_free(r->place);
    agd_free(r->notes);
    agd_free(r->url);
    r->uid = r->title = r->place = r->notes = r->url = NULL;
    r->extra.n = 0;
    if (r->extra.p) r->extra.p[0] = 0;
}

static void keep_line(rd_t *r, const char *raw)
{
    if (r->o->subscribed || r->extra.n > 64000) return;
    agd_buf_str(&r->extra, raw);
    agd_buf_ch(&r->extra, '\n');
}

static bool is(const char *a, const char *b) { return agd_ieq(a, b); }

static int64_t stamp(const char *v)
{
    agd_dt_t t;
    return agd_dt_parse(&t, v) ? t.wall : 0;
}

/* Skips a component we do not read; copies it to extra when there is one */
static bool skip(rd_t *r, const char *what, bool keep)
{
    char name[48];
    agd_copy(name, sizeof name, what);
    int deep = 1;
    while (deep && next_line(&r->f)) {
        if (keep) keep_line(r, r->f.l.p);
        if (agd_istarts(r->f.l.p, "BEGIN:")) deep++;
        else if (agd_istarts(r->f.l.p, "END:")) deep--;
    }
    return !deep;
}

/* From after BEGIN:VALARM to its END. One we can ring is read; the others
 * (an e-mail) are kept as they came. */
static bool read_alarm(rd_t *r)
{
    agd_buf_t raw = { 0 };
    agd_alarm_t a = { 0 };
    bool ok = false, ring = true, end = false;
    int deep = 0;
    agd_buf_str(&raw, "BEGIN:VALARM\n");
    while (next_line(&r->f)) {
        char *s = r->f.l.p;
        if (raw.n < 32000) {
            agd_buf_str(&raw, s);
            agd_buf_ch(&raw, '\n');
        }
        if (agd_istarts(s, "BEGIN:")) { deep++; continue; }
        if (agd_istarts(s, "END:")) {
            if (deep) { deep--; continue; }
            end = true;
            break;
        }
        prop_t p;
        char v[24];
        if (deep || !split(s, &p)) continue;
        if (is(p.name, "TRIGGER")) {
            int32_t d;
            int64_t t;
            agd_dt_t w;
            char *val = agd_trim(p.val);
            if (agd_dur_parse(val, &d, &t)) {
                int64_t off = (int64_t)d * AGD_DAY + t;
                ok = off > -4000LL * AGD_DAY && off < 4000LL * AGD_DAY;
                a.off = (int32_t)off;
                a.from_end = param(&p, "RELATED", v, sizeof v) && is(v, "END");
            } else if (agd_dt_parse(&w, val) && w.kind != AGD_T_DATE) {
                a.is_abs = 1;
                a.at = w.wall;          /* always in UTC */
                ok = true;
            }
        } else if (is(p.name, "ACTION")) {
            char *val = agd_trim(p.val);
            if (is(val, "NONE") || is(val, "EMAIL") || is(val, "PROCEDURE")) ring = false;
        }
    }
    if (ok && ring && r->e.nal < AGD_ALARMS_MAX) {
        bool had = false;
        for (int i = 0; i < r->e.nal; i++)
            had |= r->al[i].is_abs == a.is_abs && r->al[i].off == a.off && r->al[i].at == a.at && r->al[i].from_end == a.from_end;
        if (!had) r->al[r->e.nal++] = a;
    } else if (!r->o->subscribed && raw.p && r->extra.n < 64000)
        agd_buf_add(&r->extra, raw.p, raw.n);
    agd_buf_free(&raw);
    return end;
}

static void ev_prop(rd_t *r, const char *raw, prop_t *p)
{
    agd_ev_t *e = &r->e;
    char *v = p->val;
    const char *n = p->name;
    if (is(n, "UID")) text(&r->uid, agd_trim(v));
    else if (is(n, "SUMMARY")) text(&r->title, v);
    else if (is(n, "LOCATION")) text(&r->place, v);
    else if (is(n, "DESCRIPTION")) text(&r->notes, v);
    else if (is(n, "URL")) text(&r->url, agd_trim(v));
    else if (is(n, "DTSTART")) r->bad |= !when(r, p, agd_trim(v), &e->start);
    else if (is(n, "DTEND")) { if (!when(r, p, agd_trim(v), &e->end)) e->end.kind = AGD_T_NONE; }
    else if (is(n, "DUE")) r->has_due = when(r, p, agd_trim(v), &r->due);
    else if (is(n, "DURATION")) {
        int32_t d;
        int64_t t;
        if (agd_dur_parse(agd_trim(v), &d, &t) && d >= 0 && t >= 0) {
            e->ddays = d;
            e->dur = t;
            r->dur_seen = true;
        }
    } else if (is(n, "RRULE")) {
        if (e->rule) keep_line(r, raw);         /* a second one: nobody writes them any more */
        else if (agd_rule_parse(&r->rule, agd_trim(v))) e->rule = &r->rule;
        else {
            keep_line(r, raw);
            r->o->bad++;
        }
    } else if (is(n, "EXDATE")) whens(r, p, &r->ex, &r->nex, &r->cex);
    else if (is(n, "RDATE")) whens(r, p, &r->rd, &r->nrd, &r->crd);
    else if (is(n, "RECURRENCE-ID")) { if (!when(r, p, agd_trim(v), &e->rid)) r->bad = true; }
    else if (is(n, "PRIORITY")) {
        int x = atoi(v);
        e->prio = (uint8_t)(x < 0 || x > 9 ? 0 : x);
    } else if (is(n, "PERCENT-COMPLETE")) {
        int x = atoi(v);
        e->pct = (uint8_t)(x < 0 ? 0 : x > 100 ? 100 : x);
    } else if (is(n, "STATUS")) {
        v = agd_trim(v);
        if (is(v, "CANCELLED")) e->flags |= AGD_FL_CANCELLED;
        else if (is(v, "COMPLETED")) e->flags |= AGD_FL_DONE;
        else if (!is(v, "CONFIRMED") && !is(v, "NEEDS-ACTION")) keep_line(r, raw);
    } else if (is(n, "COMPLETED")) {
        e->done_at = stamp(agd_trim(v));
        e->flags |= AGD_FL_DONE;
    } else if (is(n, "TRANSP")) {
        if (is(agd_trim(v), "TRANSPARENT")) e->flags |= AGD_FL_FREE;
    } else if (is(n, "SEQUENCE")) e->seq = (int32_t)strtol(v, NULL, 10);
    else if (is(n, "CREATED")) e->created = stamp(agd_trim(v));
    else if (is(n, "LAST-MODIFIED")) e->modified = stamp(agd_trim(v));
    else if (is(n, "DTSTAMP")) { if (!e->modified) e->modified = stamp(agd_trim(v)); }
    else if (is(n, "COLOR")) { if (!e->color) e->color = color_of(v); }
    else if (is(n, "X-P4OS-COLOR")) e->color = color_of(v);
    else if (is(n, "X-P4OS-BIRTHDAY")) e->flags |= AGD_FL_BDAY | (is(agd_trim(v), "NOYEAR") ? AGD_FL_NOYEAR : 0);
    else keep_line(r, raw);
}

static void ev_done(rd_t *r)
{
    agd_ev_t *e = &r->e;
    agd_read_t *o = r->o;
    if (e->type == AGD_TODO) {
        if (r->has_due) {
            if (e->start.kind == AGD_T_NONE) e->start = r->due;
            else if (r->due.kind != e->start.kind || r->due.wall != e->start.wall || r->due.zone != e->start.zone) e->end = r->due;
        }
        r->bad = false;
        if (e->flags & AGD_FL_DONE) e->pct = 100;
    }
    if (r->bad || (e->type == AGD_EVENT && e->start.kind == AGD_T_NONE)) {
        o->bad++;
        return;
    }
    if (o->since && !e->rule && !r->nrd && e->type == AGD_EVENT && e->rid.kind == AGD_T_NONE) {
        int64_t last = e->end.kind != AGD_T_NONE ? e->end.wall : e->start.wall + (int64_t)e->ddays * AGD_DAY + e->dur;
        if (last < o->since - 2 * AGD_DAY && e->start.wall < o->since - 2 * AGD_DAY) {
            o->dropped++;
            return;
        }
    }
    if (r->c->n >= (o->max ? o->max : 20000)) {
        o->dropped++;
        return;
    }
    char uid[32];
    if (!r->uid || !*r->uid) {
        uint32_t h = agd_hash(r->title ? r->title : "");
        h = agd_hash_more(h, &e->start.wall, sizeof e->start.wall);
        snprintf(uid, sizeof uid, "agd-%08lx", (unsigned long)h);
        e->uid = uid;
    } else
        e->uid = r->uid;
    e->title = r->title;
    e->place = r->place;
    e->notes = r->notes;
    e->url = r->url;
    e->extra = r->extra.n ? r->extra.p : NULL;
    e->ex = r->ex;
    e->nex = (uint16_t)r->nex;
    e->rd = r->rd;
    e->nrd = (uint16_t)r->nrd;
    e->al = r->al;
    agd_ev_t *n = agd_ev_dup(e);
    if (!n || !agd_cal_add(r->c, n)) {
        agd_free(n);
        r->f.l.oom = true;
        return;
    }
    if (e->type == AGD_TODO) o->todos++;
    else o->events++;
}

static bool read_ev(rd_t *r, int type)
{
    ev_reset(r, type);
    while (next_line(&r->f)) {
        char *s = r->f.l.p;
        if (agd_istarts(s, "BEGIN:VALARM")) {
            if (!read_alarm(r)) return false;
            continue;
        }
        if (agd_istarts(s, "BEGIN:")) {
            keep_line(r, s);
            if (!skip(r, s + 6, true)) return false;
            continue;
        }
        if (agd_istarts(s, "END:")) {
            ev_done(r);
            return true;
        }
        char *u = agd_to_utf8(s);
        char *raw = u && !r->o->subscribed ? agd_strdup(u) : NULL;
        prop_t p;
        if (u && split(u, &p)) ev_prop(r, raw ? raw : "", &p);
        agd_free(raw);
        agd_free(u);
    }
    return false;
}

/* +0530, -0300, +001720 */
static bool offset(const char *s, int32_t *o)
{
    int sign = *s == '-' ? -1 : 1, d[6], n = 0;
    if (*s == '+' || *s == '-') s++;
    while (n < 6 && *s >= '0' && *s <= '9') d[n++] = *s++ - '0';
    if (n < 4) return false;
    *o = sign * ((d[0] * 10 + d[1]) * 3600 + (d[2] * 10 + d[3]) * 60 + (n == 6 ? d[4] * 10 + d[5] : 0));
    return *o > -AGD_DAY && *o < AGD_DAY;
}

#define OBS_MAX 24                      /* the last ones win: some files tell every year since 1900 */

static bool read_zone(rd_t *r)
{
    agd_obs_t *o = agd_alloc(sizeof *o * OBS_MAX);
    agd_rule_t *rules = agd_alloc(sizeof *rules * OBS_MAX);
    agd_buf_t raw = { 0 };
    char id[72] = "";
    int n = 0, deep = 0;
    bool end = false, start = false, from = false, to = false;
    agd_obs_t *w = NULL;
    agd_buf_str(&raw, "BEGIN:VTIMEZONE\r\n");
    while (o && rules && next_line(&r->f)) {
        char *s = r->f.l.p;
        if (raw.n < 24000) {
            agd_buf_str(&raw, s);
            agd_buf_str(&raw, "\r\n");
        }
        if (agd_istarts(s, "BEGIN:")) {
            deep++;
            if (deep == 1) {
                if (n == OBS_MAX) {
                    memmove(o, o + 1, sizeof *o * (OBS_MAX - 1));
                    memmove(rules, rules + 1, sizeof *rules * (OBS_MAX - 1));
                    n--;
                }
                w = &o[n];
                memset(w, 0, sizeof *w);
                start = from = to = false;
            }
            continue;
        }
        if (agd_istarts(s, "END:")) {
            if (!deep) {
                end = true;
                break;
            }
            if (deep == 1 && w && start && from && to) n++;
            if (deep == 1) w = NULL;
            deep--;
            continue;
        }
        prop_t p;
        agd_dt_t t;
        if (!split(s, &p)) continue;
        char *v = agd_trim(p.val);
        if (!deep) {
            if (is(p.name, "TZID")) agd_copy(id, sizeof id, v);
        } else if (deep == 1 && w) {
            if (is(p.name, "DTSTART") && agd_dt_parse(&t, v)) {
                w->start = t.wall;
                start = true;
            } else if (is(p.name, "TZOFFSETFROM")) from = offset(v, &w->from);
            else if (is(p.name, "TZOFFSETTO")) to = offset(v, &w->to);
            else if (is(p.name, "RRULE")) w->has_rule = agd_rule_parse(&rules[n], v);
            else if (is(p.name, "RDATE")) {
                for (char *q = v; q && *q;) {
                    char *c = strchr(q, ',');
                    if (c) *c = 0;
                    if (w->nrdate < 64 && agd_dt_parse(&t, q)) w->rdate[w->nrdate++] = t.wall + (t.kind == AGD_T_UTC ? w->from : 0);
                    q = c ? c + 1 : NULL;
                }
            }
        }
    }
    if (end && id[0] && n) {
        for (int i = 0; i < n; i++) o[i].rule = o[i].has_rule ? &rules[i] : NULL;
        /* this file's own, whatever others called the same way say */
        int z = agd_tz_observed(id, o, n, raw.oom || raw.n >= 24000 ? NULL : raw.p), k = slot(r, id);
        if (z >= 0 && k >= 0) r->own[k] = (int16_t)(z + 1);
    }
    agd_free(o);
    agd_free(rules);
    agd_buf_free(&raw);
    return end;
}

/* ---- at the end: zones, and how long things last --------------------------------------------------- */

static void place(agd_dt_t *t, const int16_t *z)
{
    if (t->kind != AGD_T_ZONE) return;
    t->zone = z[t->zone];
    if (t->zone < 0) {                  /* nobody knows that name: the board's own time */
        t->kind = AGD_T_FLOAT;
        t->zone = 0;
    }
}

static void length(agd_ev_t *e)
{
    if (e->type == AGD_TODO || e->end.kind == AGD_T_NONE) {
        if (e->type == AGD_EVENT && e->start.kind == AGD_T_DATE) {
            if (e->dur > 0) e->ddays += (int32_t)((e->dur + AGD_DAY - 1) / AGD_DAY);
            e->dur = 0;
            if (e->ddays < 1) e->ddays = 1;
        }
        return;
    }
    e->ddays = 0;
    e->dur = 0;
    if (e->start.kind == AGD_T_DATE) {
        int32_t d = agd_day_of(e->end.wall) - agd_day_of(e->start.wall);
        if (e->end.kind != AGD_T_DATE && agd_sec_of(e->end.wall)) d++;
        e->ddays = d < 1 ? 1 : d;
    } else {
        int64_t b = e->end.kind == AGD_T_DATE ? agd_dt_utc_at(&e->start, e->end.wall) : agd_dt_utc(&e->end);
        e->dur = b - agd_dt_utc(&e->start);
        if (e->dur < 0) e->dur = 0;
    }
    e->end.kind = AGD_T_NONE;           /* said by the length from here on */
}

bool agd_ics_read(agd_cal_t *c, agd_read_t *o, agd_read_fn fn, void *ctx)
{
    rd_t *r = agd_alloc(sizeof *r);
    if (!r) return false;
    r->c = c;
    r->o = o;
    r->f.rd = fn;
    r->f.ctx = ctx;
    o->is_ics = o->whole = false;
    o->events = o->todos = o->dropped = o->bad = 0;
    o->name[0] = 0;
    o->color = 0;
    o->kind = -1;
    int first = c->n, junk = 0;
    bool in = false;
    while (next_line(&r->f)) {
        char *s = r->f.l.p;
        if (!in) {
            if (agd_istarts(s, "BEGIN:VCALENDAR")) {
                in = o->is_ics = true;
                o->whole = false;
            } else if (!o->is_ics && ++junk > 20)
                break;                  /* a web page, a picture */
            continue;
        }
        if (agd_istarts(s, "BEGIN:VEVENT")) { if (!read_ev(r, AGD_EVENT)) break; }
        else if (agd_istarts(s, "BEGIN:VTODO")) { if (!read_ev(r, AGD_TODO)) break; }
        else if (agd_istarts(s, "BEGIN:VTIMEZONE")) { if (!read_zone(r)) break; }
        else if (agd_istarts(s, "BEGIN:")) {
            if (!skip(r, s + 6, false)) break;
            o->dropped++;
        } else if (agd_istarts(s, "END:VCALENDAR")) {
            in = false;
            o->whole = true;
        } else {
            char *u = agd_to_utf8(s);
            prop_t p;
            if (u && split(u, &p)) {
                if (is(p.name, "X-WR-CALNAME") || (is(p.name, "NAME") && !o->name[0])) {
                    unescape(p.val);
                    agd_copy(o->name, sizeof o->name, agd_trim(p.val));
                } else if (is(p.name, "X-APPLE-CALENDAR-COLOR") || (is(p.name, "COLOR") && !o->color)) {
                    uint32_t k = color_of(p.val);
                    if (k) o->color = k;
                } else if (is(p.name, "X-P4OS-KIND")) {
                    char *v = agd_trim(p.val);
                    o->kind = is(v, "TASKS") ? AGD_CAL_TASKS : is(v, "BIRTHDAYS") ? AGD_CAL_BDAYS : AGD_CAL_EVENTS;
                }
            }
            agd_free(u);
        }
        if (r->f.l.oom) break;
    }
    bool ok = o->is_ics && !r->f.err && !r->f.l.oom;

    int16_t z[TZ_MAX];
    for (int i = 0; i < r->ntz; i++) {
        z[i] = (int16_t)(r->own[i] ? r->own[i] - 1 : agd_tz_named(r->tz[i]));
        if (z[i] < 0) z[i] = (int16_t)agd_tz_find(r->tz[i]);
    }
    int keep = first;
    for (int i = first; i < c->n; i++) {
        agd_ev_t *e = c->ev[i];
        place(&e->start, z);
        place(&e->end, z);
        place(&e->rid, z);
        for (int k = 0; k < e->nex; k++) place(&e->ex[k], z);
        for (int k = 0; k < e->nrd; k++) place(&e->rd[k], z);
        length(e);
        c->ev[keep++] = e;
    }
    c->n = keep;

    ev_reset(r, 0);
    agd_free(r->ex);
    agd_free(r->rd);
    agd_buf_free(&r->extra);
    agd_buf_free(&r->f.l);
    agd_free(r);
    agd_cal_link(c);
    if (ok && o->since) {
        /* the repeated ones that ended long ago */
        for (int i = c->n - 1; i >= first; i--) {
            agd_ev_t *e = c->ev[i];
            if (e->hi < o->since && e->rid.kind == AGD_T_NONE && !e->ovr && e->type == AGD_EVENT) {
                agd_free(e);
                memmove(&c->ev[i], &c->ev[i + 1], sizeof *c->ev * (size_t)(c->n - i - 1));
                c->n--;
                o->dropped++;
                o->events--;
            }
        }
    }
    return ok;
}

typedef struct { const char *s; size_t n; } mem_t;

static int rd_mem(void *ctx, char *buf, int n)
{
    mem_t *m = ctx;
    if ((size_t)n > m->n) n = (int)m->n;
    memcpy(buf, m->s, (size_t)n);
    m->s += n;
    m->n -= (size_t)n;
    return n;
}

bool agd_ics_read_mem(agd_cal_t *c, agd_read_t *o, const char *s, size_t n)
{
    mem_t m = { s, n };
    return agd_ics_read(c, o, rd_mem, &m);
}

/* ---- the writer ------------------------------------------------------------------------------------------ */

/* A content line: at most 75 bytes, cut between characters */
static void line(agd_buf_t *b, const char *s)
{
    size_t n = strlen(s), room = 75;
    while (n > room) {
        size_t k = room;
        while (k > 1 && ((unsigned char)s[k] & 0xC0) == 0x80) k--;
        agd_buf_add(b, s, k);
        agd_buf_str(b, "\r\n ");
        s += k;
        n -= k;
        room = 74;
    }
    agd_buf_add(b, s, n);
    agd_buf_str(b, "\r\n");
}

static void w_text(agd_buf_t *b, agd_buf_t *t, const char *name, const char *v)
{
    if (!v || !*v) return;
    t->n = 0;
    agd_buf_str(t, name);
    agd_buf_ch(t, ':');
    for (; *v; v++) {
        if (*v == '\n') agd_buf_str(t, "\\n");
        else if (*v == '\\' || *v == ';' || *v == ',') {
            agd_buf_ch(t, '\\');
            agd_buf_ch(t, *v);
        } else if ((unsigned char)*v >= 0x20 || *v == '\t')
            agd_buf_ch(t, *v);
    }
    if (t->p && !t->oom) line(b, t->p);
}

typedef struct {
    int16_t z[TZ_MAX];
    int     n;
} used_t;

/* A zone's name in this file: two files may have come with different
 * zones under one name. */
static void zname(const used_t *u, int zone, char *out, size_t n)
{
    int k = 1;
    for (int i = 0; i < u->n && u->z[i] != zone; i++) if (!strcmp(agd_tz_id(u->z[i]), agd_tz_id(zone))) k++;
    if (k > 1) snprintf(out, n, "%.71s (%d)", agd_tz_id(zone), k);
    else snprintf(out, n, "%.71s", agd_tz_id(zone));
}

static void w_dt(agd_buf_t *b, const used_t *u, const char *name, const agd_dt_t *t)
{
    char v[24], id[88], l[176];
    bool known = false;
    for (int i = 0; i < u->n; i++) known |= u->z[i] == t->zone;
    if (t->kind == AGD_T_ZONE && known) {
        agd_dt_print(t, v, sizeof v);
        zname(u, t->zone, id, sizeof id);
        /* these characters would end the parameter */
        bool q = strpbrk(id, ":;,") != NULL;
        snprintf(l, sizeof l, "%s;TZID=%s%s%s:%s", name, q ? "\"" : "", id, q ? "\"" : "", v);
    } else if (t->kind == AGD_T_ZONE) {
        agd_dt_t x = { .wall = agd_dt_utc(t), .kind = AGD_T_UTC };
        agd_dt_print(&x, v, sizeof v);
        snprintf(l, sizeof l, "%s:%s", name, v);
    } else {
        agd_dt_print(t, v, sizeof v);
        snprintf(l, sizeof l, "%s%s:%s", name, t->kind == AGD_T_DATE ? ";VALUE=DATE" : "", v);
    }
    line(b, l);
}

static void w_stamp(agd_buf_t *b, const char *name, int64_t utc)
{
    char v[24];
    agd_dt_t t = { .wall = utc, .kind = AGD_T_UTC };
    agd_dt_print(&t, v, sizeof v);
    agd_buf_printf(b, "%s:%s\r\n", name, v);
}

static void w_dur(agd_buf_t *b, const char *name, int32_t days, int64_t s)
{
    bool neg = days < 0 || s < 0;
    if (neg) days = -days, s = -s;
    agd_buf_printf(b, "%s:%sP", name, neg ? "-" : "");
    if (days) agd_buf_printf(b, "%ldD", (long)days);
    if (s || !days) {
        agd_buf_ch(b, 'T');
        if (s / 3600) agd_buf_printf(b, "%ldH", (long)(s / 3600));
        if (s / 60 % 60) agd_buf_printf(b, "%ldM", (long)(s / 60 % 60));
        if (s % 60 || !s) agd_buf_printf(b, "%ldS", (long)(s % 60));
    }
    agd_buf_str(b, "\r\n");
}

static void use(used_t *u, const agd_dt_t *t)
{
    if (t->kind != AGD_T_ZONE) return;
    for (int i = 0; i < u->n; i++) if (u->z[i] == t->zone) return;
    if (u->n < TZ_MAX) u->z[u->n++] = t->zone;
}

static void w_ev(agd_buf_t *b, agd_buf_t *t, const used_t *u, const agd_ev_t *e)
{
    bool todo = e->type == AGD_TODO;
    agd_buf_str(b, todo ? "BEGIN:VTODO\r\n" : "BEGIN:VEVENT\r\n");
    w_text(b, t, "UID", e->uid);
    w_stamp(b, "DTSTAMP", e->modified ? e->modified : e->created);
    if (e->created) w_stamp(b, "CREATED", e->created);
    if (e->modified) w_stamp(b, "LAST-MODIFIED", e->modified);
    if (e->seq) agd_buf_printf(b, "SEQUENCE:%ld\r\n", (long)e->seq);
    if (e->rid.kind != AGD_T_NONE) w_dt(b, u, "RECURRENCE-ID", &e->rid);
    if (todo) {
        if (e->start.kind != AGD_T_NONE) {
            /* a rule counts from DTSTART: a repeated task has both */
            if (e->rule || e->end.kind != AGD_T_NONE) w_dt(b, u, "DTSTART", &e->start);
            w_dt(b, u, "DUE", e->end.kind != AGD_T_NONE ? &e->end : &e->start);
        }
        if (e->flags & AGD_FL_DONE) {
            agd_buf_str(b, "STATUS:COMPLETED\r\nPERCENT-COMPLETE:100\r\n");
            if (e->done_at) w_stamp(b, "COMPLETED", e->done_at);
        } else if (e->pct)
            agd_buf_printf(b, "PERCENT-COMPLETE:%u\r\n", (unsigned)e->pct);
    } else {
        w_dt(b, u, "DTSTART", &e->start);
        if (e->start.kind == AGD_T_DATE) {
            agd_dt_t x = e->start;
            x.wall += (int64_t)(e->ddays > 1 ? e->ddays : 1) * AGD_DAY;
            w_dt(b, u, "DTEND", &x);
        } else if (e->ddays)
            w_dur(b, "DURATION", e->ddays, e->dur);
        else if (e->dur) {
            agd_dt_t x = e->start;
            int64_t end = agd_dt_utc(&e->start) + e->dur;
            x.wall = e->start.kind == AGD_T_UTC ? end : agd_tz_to_wall(e->start.kind == AGD_T_ZONE ? e->start.zone : agd_tz_local(), end);
            /* the hour that comes twice cannot be told by its wall time */
            if (agd_dt_utc(&x) == end) w_dt(b, u, "DTEND", &x);
            else w_dur(b, "DURATION", 0, e->dur);
        }
        if (e->flags & AGD_FL_FREE) agd_buf_str(b, "TRANSP:TRANSPARENT\r\n");
    }
    if (e->flags & AGD_FL_CANCELLED) agd_buf_str(b, "STATUS:CANCELLED\r\n");
    w_text(b, t, "SUMMARY", e->title);
    w_text(b, t, "LOCATION", e->place);
    w_text(b, t, "DESCRIPTION", e->notes);
    if (e->url && *e->url) {
        t->n = 0;
        agd_buf_printf(t, "URL:%s", e->url);
        if (t->p) line(b, t->p);
    }
    if (e->prio) agd_buf_printf(b, "PRIORITY:%u\r\n", (unsigned)e->prio);
    if (e->color) agd_buf_printf(b, "X-P4OS-COLOR:#%06lX\r\n", (unsigned long)(e->color & 0xFFFFFF));
    if (e->flags & AGD_FL_BDAY) agd_buf_printf(b, "X-P4OS-BIRTHDAY:%s\r\n", e->flags & AGD_FL_NOYEAR ? "NOYEAR" : "YEAR");
    if (e->rule) {
        t->n = 0;
        agd_buf_str(t, "RRULE:");
        agd_rule_print(e->rule, t);
        if (t->p) line(b, t->p);
    }
    for (int i = 0; i < e->nex; i++) w_dt(b, u, "EXDATE", &e->ex[i]);
    for (int i = 0; i < e->nrd; i++) w_dt(b, u, "RDATE", &e->rd[i]);
    for (const char *s = e->extra; s && *s;) {
        const char *q = strchr(s, '\n');
        size_t k = q ? (size_t)(q - s) : strlen(s);
        t->n = 0;
        agd_buf_add(t, s, k);
        if (k && t->p) line(b, t->p);
        s += k + (q != NULL);
    }
    for (int i = 0; i < e->nal; i++) {
        const agd_alarm_t *a = &e->al[i];
        agd_buf_str(b, "BEGIN:VALARM\r\nACTION:DISPLAY\r\n");
        if (a->is_abs) {
            char v[24];
            agd_dt_t x = { .wall = a->at, .kind = AGD_T_UTC };
            agd_dt_print(&x, v, sizeof v);
            agd_buf_printf(b, "TRIGGER;VALUE=DATE-TIME:%s\r\n", v);
        } else {
            int32_t d = a->off / AGD_DAY;
            w_dur(b, a->from_end ? "TRIGGER;RELATED=END" : "TRIGGER", d, a->off - (int64_t)d * AGD_DAY);
        }
        w_text(b, t, "DESCRIPTION", e->title && *e->title ? e->title : "-");
        agd_buf_str(b, "END:VALARM\r\n");
    }
    agd_buf_str(b, todo ? "END:VTODO\r\n" : "END:VEVENT\r\n");
}

void agd_ics_write(const agd_cal_t *c, agd_buf_t *b)
{
    static const char *const KIND[] = { "EVENTS", "TASKS", "BIRTHDAYS" };
    agd_buf_t t = { 0 };
    used_t *u = agd_alloc(sizeof *u);
    if (!u) {
        b->oom = true;
        return;
    }
    agd_buf_str(b, "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//P4OS//Agenda//EN\r\nCALSCALE:GREGORIAN\r\n");
    w_text(b, &t, "X-WR-CALNAME", c->name);
    if (c->color) agd_buf_printf(b, "X-APPLE-CALENDAR-COLOR:#%06lX\r\n", (unsigned long)(c->color & 0xFFFFFF));
    agd_buf_printf(b, "X-P4OS-KIND:%s\r\n", KIND[c->kind <= AGD_CAL_BDAYS ? c->kind : 0]);
    for (int i = 0; i < c->n; i++) {
        const agd_ev_t *e = c->ev[i];
        use(u, &e->start);
        use(u, &e->end);
        use(u, &e->rid);
        for (int k = 0; k < e->nex; k++) use(u, &e->ex[k]);
        for (int k = 0; k < e->nrd; k++) use(u, &e->rd[k]);
    }
    for (int i = 0; i < u->n; i++) {
        char id[88];
        zname(u, u->z[i], id, sizeof id);
        if (!strcmp(id, agd_tz_id(u->z[i]))) {
            agd_tz_vtimezone(b, u->z[i]);
            continue;
        }
        t.n = 0;
        agd_tz_vtimezone(&t, u->z[i]);
        char *p = t.p ? strstr(t.p, "\nTZID") : NULL;
        if (!p) continue;
        agd_buf_add(b, t.p, (size_t)(p + 1 - t.p));
        agd_buf_printf(b, "TZID:%s\r\n", id);
        p = strchr(p + 1, '\n');
        if (p) agd_buf_str(b, p + 1);
    }
    for (int i = 0; i < c->n; i++) w_ev(b, &t, u, c->ev[i]);
    agd_buf_str(b, "END:VCALENDAR\r\n");
    if (t.oom) b->oom = true;
    agd_buf_free(&t);
    agd_free(u);
}
