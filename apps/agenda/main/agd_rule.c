/*
 * P4OS - Agenda: RRULE, RFC 5545 3.3.10 (agd.h).
 *
 * A rule is walked a period at a time (a year, a month, a week, a day, or
 * an instant for the three below a day). For each one the days that pass
 * every BY part are listed, crossed with the times of day, and that is the
 * period's set in order: BYSETPOS picks from it by position without ever
 * writing the set down, since its k-th element is day k / times, time
 * k % times.
 *
 * What the rule does not say comes from DTSTART (init), and DTSTART itself
 * is always the first occurrence, whether the rule gives it or not: the
 * RFC's own "every Friday the 13th" needs an EXDATE to take it off.
 */
#include "agd.h"

#include <stdio.h>
#include <stdlib.h>

#define YEAR_END    2200

/* ---- dates as text -------------------------------------------------------------------------------- */

static int two(const char *s) { return (s[0] - '0') * 10 + s[1] - '0'; }

bool agd_dt_parse(agd_dt_t *t, const char *s)
{
    memset(t, 0, sizeof *t);
    int n = 0;
    while (s[n] >= '0' && s[n] <= '9') n++;
    if (n != 8) return false;
    int y = two(s) * 100 + two(s + 2), m = two(s + 4), d = two(s + 6);
    if (m < 1 || m > 12 || d < 1 || d > agd_dim(y, m)) return false;
    int32_t day = agd_days(y, m, d);
    s += 8;
    if (!*s) {
        t->kind = AGD_T_DATE;
        t->wall = agd_wall(day, 0);
        return true;
    }
    if (*s != 'T' && *s != 't') return false;
    s++;
    n = 0;
    while (s[n] >= '0' && s[n] <= '9') n++;
    if (n != 6 && n != 4) return false;
    int hh = two(s), mm = two(s + 2), ss = n == 6 ? two(s + 4) : 0;
    if (hh > 24 || mm > 59 || ss > 60) return false;
    if (ss == 60) ss = 59;
    t->wall = agd_wall(day, hh * 3600 + mm * 60 + ss);
    t->kind = s[n] == 'Z' || s[n] == 'z' ? AGD_T_UTC : AGD_T_FLOAT;
    return true;
}

void agd_dt_print(const agd_dt_t *t, char *out, size_t n)
{
    int y, m, d;
    agd_civil(agd_day_of(t->wall), &y, &m, &d);
    int s = agd_sec_of(t->wall);
    if (y < 0) y = 0;
    if (t->kind == AGD_T_DATE) snprintf(out, n, "%04u%02u%02u", (unsigned)y % 10000, (unsigned)m % 100, (unsigned)d % 100);
    else
        snprintf(out, n, "%04u%02u%02uT%02u%02u%02u%s", (unsigned)y % 10000, (unsigned)m % 100, (unsigned)d % 100,
                 (unsigned)(s / 3600) % 100, (unsigned)(s / 60 % 60), (unsigned)(s % 60), t->kind == AGD_T_UTC ? "Z" : "");
}

/* ---- the rule as text ----------------------------------------------------------------------------- */

static const char *const FREQ[] = { "", "SECONDLY", "MINUTELY", "HOURLY", "DAILY", "WEEKLY", "MONTHLY", "YEARLY" };
static const char WD[7][3] = { "MO", "TU", "WE", "TH", "FR", "SA", "SU" };

static int wd_of(const char *s)
{
    for (int i = 0; i < 7; i++)
        if ((s[0] & ~32) == WD[i][0] && (s[1] & ~32) == WD[i][1]) return i;
    return -1;
}

/* A number of a comma list; false at the end or at rubbish. */
static bool num(const char **p, long *v)
{
    char *e;
    if (!**p || **p == ';') return false;
    *v = strtol(*p, &e, 10);
    if (e == *p) return false;
    *p = *e == ',' ? e + 1 : e;
    return true;
}

static bool part(agd_rule_t *r, const char *key, const char *v)
{
    long x;
    const char *p = v;
    if (agd_ieq(key, "FREQ")) {
        for (int i = 1; i < 8; i++)
            if (agd_ieq(v, FREQ[i])) r->freq = (uint8_t)i;
        return r->freq != 0;
    }
    if (agd_ieq(key, "INTERVAL")) {
        if (!num(&p, &x) || x < 1) return false;
        r->interval = (uint16_t)(x > 65535 ? 65535 : x);
    } else if (agd_ieq(key, "COUNT")) {
        if (!num(&p, &x) || x < 1) return false;
        r->count = (int32_t)(x > 1000000 ? 1000000 : x);
    } else if (agd_ieq(key, "UNTIL"))
        return agd_dt_parse(&r->until, v);
    else if (agd_ieq(key, "WKST")) {
        int w = wd_of(v);
        if (w < 0) return false;
        r->wkst = (uint8_t)w;
    } else if (agd_ieq(key, "BYSECOND")) {
        while (num(&p, &x)) if (x >= 0 && x < 60) r->bysec[x >> 3] |= (uint8_t)(1u << (x & 7));
    } else if (agd_ieq(key, "BYMINUTE")) {
        while (num(&p, &x)) if (x >= 0 && x < 60) r->bymin[x >> 3] |= (uint8_t)(1u << (x & 7));
    } else if (agd_ieq(key, "BYHOUR")) {
        while (num(&p, &x)) if (x >= 0 && x < 24) r->byhour |= 1u << x;
    } else if (agd_ieq(key, "BYMONTH")) {
        while (num(&p, &x)) if (x >= 1 && x <= 12) r->bymonth |= (uint16_t)(1u << x);
    } else if (agd_ieq(key, "BYMONTHDAY")) {
        while (num(&p, &x)) {
            if (x >= 1 && x <= 31) r->bymday |= 1u << x;
            if (x <= -1 && x >= -31) r->bymday_neg |= 1u << -x;
        }
    } else if (agd_ieq(key, "BYYEARDAY")) {
        while (num(&p, &x))
            if (x && x >= -366 && x <= 366 && r->nbyyday < AGD_BYYDAY_MAX) r->byyday[r->nbyyday++] = (int16_t)x;
    } else if (agd_ieq(key, "BYWEEKNO")) {
        while (num(&p, &x))
            if (x && x >= -53 && x <= 53 && r->nbyweek < AGD_BYYDAY_MAX) r->byweek[r->nbyweek++] = (int8_t)x;
    } else if (agd_ieq(key, "BYSETPOS")) {
        while (num(&p, &x))
            if (x && x >= -366 && x <= 366 && r->nbypos < AGD_BYPOS_MAX) r->bypos[r->nbypos++] = (int16_t)x;
    } else if (agd_ieq(key, "BYDAY")) {
        while (*p) {
            char *e;
            long o = 0;
            if ((*p >= '0' && *p <= '9') || *p == '-' || *p == '+') {
                o = strtol(p, &e, 10);
                p = e;
            }
            if (!p[0] || !p[1]) return false;
            int w = wd_of(p);
            if (w < 0 || o < -53 || o > 53) return false;
            if (r->nbyday < AGD_BYDAY_MAX) r->byday[r->nbyday++] = (agd_byday_t){ (int8_t)o, (uint8_t)w };
            p += 2;
            if (*p == ',') p++;
            else if (*p) return false;
        }
    }
    return true;                        /* a part we do not know (RSCALE, SKIP) is left out */
}

bool agd_rule_parse(agd_rule_t *r, const char *s)
{
    memset(r, 0, sizeof *r);
    r->interval = 1;
    char key[16], val[512];
    while (*s) {
        while (*s == ';' || *s == ' ') s++;
        size_t k = strcspn(s, "=;");
        if (s[k] != '=') {
            if (!s[k]) break;
            s += k;
            continue;
        }
        size_t v = strcspn(s + k + 1, ";");
        if (k < sizeof key && v < sizeof val) {
            memcpy(key, s, k);
            key[k] = 0;
            memcpy(val, s + k + 1, v);
            val[v] = 0;
            if (!part(r, key, agd_trim(val))) return false;
        }
        s += k + 1 + v;
    }
    return r->freq != 0;
}

static bool any8(const uint8_t b[8])
{
    for (int i = 0; i < 8; i++) if (b[i]) return true;
    return false;
}

static bool bit8(const uint8_t b[8], int i) { return b[i >> 3] >> (i & 7) & 1; }

static void put_bits(agd_buf_t *b, const char *name, const uint8_t m[8])
{
    if (!any8(m)) return;
    agd_buf_printf(b, ";%s=", name);
    bool first = true;
    for (int i = 0; i < 60; i++)
        if (bit8(m, i)) {
            agd_buf_printf(b, "%s%d", first ? "" : ",", i);
            first = false;
        }
}

static void put_mask(agd_buf_t *b, const char *name, uint32_t m, uint32_t neg)
{
    if (!m && !neg) return;
    agd_buf_printf(b, ";%s=", name);
    bool first = true;
    for (int i = 0; i < 32; i++)
        if (m >> i & 1) {
            agd_buf_printf(b, "%s%d", first ? "" : ",", i);
            first = false;
        }
    for (int i = 31; i > 0; i--)
        if (neg >> i & 1) {
            agd_buf_printf(b, "%s-%d", first ? "" : ",", i);
            first = false;
        }
}

void agd_rule_print(const agd_rule_t *r, agd_buf_t *b)
{
    agd_buf_printf(b, "FREQ=%s", FREQ[r->freq < 8 ? r->freq : 0]);
    if (r->until.kind != AGD_T_NONE) {
        char t[24];
        agd_dt_print(&r->until, t, sizeof t);
        agd_buf_printf(b, ";UNTIL=%s", t);
    } else if (r->count)
        agd_buf_printf(b, ";COUNT=%d", (int)r->count);
    if (r->interval > 1) agd_buf_printf(b, ";INTERVAL=%u", r->interval);
    put_mask(b, "BYMONTH", r->bymonth, 0);
    if (r->nbyweek) {
        agd_buf_str(b, ";BYWEEKNO=");
        for (int i = 0; i < r->nbyweek; i++) agd_buf_printf(b, "%s%d", i ? "," : "", r->byweek[i]);
    }
    if (r->nbyyday) {
        agd_buf_str(b, ";BYYEARDAY=");
        for (int i = 0; i < r->nbyyday; i++) agd_buf_printf(b, "%s%d", i ? "," : "", r->byyday[i]);
    }
    put_mask(b, "BYMONTHDAY", r->bymday, r->bymday_neg);
    if (r->nbyday) {
        agd_buf_str(b, ";BYDAY=");
        for (int i = 0; i < r->nbyday; i++) {
            if (i) agd_buf_ch(b, ',');
            if (r->byday[i].ord) agd_buf_printf(b, "%d", r->byday[i].ord);
            agd_buf_str(b, WD[r->byday[i].wd % 7]);
        }
    }
    put_mask(b, "BYHOUR", r->byhour, 0);
    put_bits(b, "BYMINUTE", r->bymin);
    put_bits(b, "BYSECOND", r->bysec);
    if (r->nbypos) {
        agd_buf_str(b, ";BYSETPOS=");
        for (int i = 0; i < r->nbypos; i++) agd_buf_printf(b, "%s%d", i ? "," : "", r->bypos[i]);
    }
    if (r->wkst) agd_buf_printf(b, ";WKST=%s", WD[r->wkst % 7]);
}

/* ---- the walk ------------------------------------------------------------------------------------- */

static int32_t step_of(int freq) { return freq == AGD_F_HOUR ? 3600 : freq == AGD_F_MIN ? 60 : 1; }

void agd_iter_init(agd_iter_t *it, const agd_rule_t *r, const agd_dt_t *start)
{
    memset(it, 0, sizeof *it);
    it->r = *r;
    it->start = *start;
    agd_rule_t *q = &it->r;
    int32_t day = agd_day_of(start->wall), sec = agd_sec_of(start->wall);
    int y, m, d;
    agd_civil(day, &y, &m, &d);
    if (!q->interval) q->interval = 1;

    bool dated = q->nbyday || q->bymday || q->bymday_neg || q->nbyyday || q->nbyweek;
    if (q->freq == AGD_F_YEAR) {
        if (!dated) {
            if (!q->bymonth) q->bymonth = (uint16_t)(1u << m);
            q->bymday = 1u << d;
        } else if (q->nbyweek && !q->nbyday && !q->bymday && !q->bymday_neg && !q->nbyyday) {
            q->nbyday = 1;
            q->byday[0] = (agd_byday_t){ 0, (uint8_t)agd_wday(day) };
        }
    } else if (q->freq == AGD_F_MONTH) {
        if (!q->nbyday && !q->bymday && !q->bymday_neg && !q->nbyyday) q->bymday = 1u << d;
    } else if (q->freq == AGD_F_WEEK) {
        if (!q->nbyday) {
            q->nbyday = 1;
            q->byday[0] = (agd_byday_t){ 0, (uint8_t)agd_wday(day) };
        }
    }

    if (start->kind == AGD_T_DATE) {
        /* a date has no hours: whatever the rule says of them is noise */
        it->nh = it->nm = it->ns = 1;
        if (q->freq < AGD_F_DAY) it->end = true;
    } else {
        if (q->freq >= AGD_F_DAY) {
            for (int i = 0; i < 24; i++) if (q->byhour >> i & 1) it->h[it->nh++] = (uint8_t)i;
            if (!it->nh) it->h[it->nh++] = (uint8_t)(sec / 3600);
        } else
            it->nh = 1;
        if (q->freq >= AGD_F_HOUR) {
            for (int i = 0; i < 60; i++) if (bit8(q->bymin, i)) it->m[it->nm++] = (uint8_t)i;
            if (!it->nm) it->m[it->nm++] = (uint8_t)(sec / 60 % 60);
        } else
            it->nm = 1;
        if (q->freq >= AGD_F_MIN) {
            for (int i = 0; i < 60; i++) if (bit8(q->bysec, i)) it->s[it->ns++] = (uint8_t)i;
            if (!it->ns) it->s[it->ns++] = (uint8_t)(sec % 60);
        } else
            it->ns = 1;
    }

    it->py = y;
    it->pm = m;
    switch (q->freq) {
    case AGD_F_WEEK: it->pt = agd_wall(day - (agd_wday(day) - q->wkst + 7) % 7, 0); break;
    case AGD_F_DAY: it->pt = agd_wall(day, 0); break;
    case AGD_F_HOUR: it->pt = agd_wall(day, sec - sec % 3600); break;
    case AGD_F_MIN: it->pt = agd_wall(day, sec - sec % 60); break;
    default: it->pt = start->wall; break;
    }
    it->last = start->wall;
    if (q->until.kind == AGD_T_UTC) it->until_utc = q->until.wall;
}

/* False: past the end */
static bool in_until(const agd_iter_t *it, int64_t wall)
{
    const agd_dt_t *u = &it->r.until;
    switch (u->kind) {
    case AGD_T_NONE: return true;
    case AGD_T_DATE: return agd_day_of(wall) <= agd_day_of(u->wall);
    case AGD_T_UTC:
        if (it->start.kind == AGD_T_DATE) return agd_day_of(wall) <= agd_day_of(agd_local(u->wall)) ||
                                                 agd_day_of(wall) <= agd_day_of(u->wall);
        return agd_dt_utc_at(&it->start, wall) <= it->until_utc;
    default: return wall <= u->wall;
    }
}

void agd_iter_seek(agd_iter_t *it, int64_t wall)
{
    const agd_rule_t *r = &it->r;
    if (r->count || it->end || wall <= it->start.wall) return;
    int32_t day = agd_day_of(wall);
    int y, m;
    agd_civil(day, &y, &m, NULL);
    int64_t k = 0;
    switch (r->freq) {
    case AGD_F_YEAR:
        k = (y - it->py) / r->interval - 1;
        if (k > 0) it->py += (int32_t)k * r->interval;
        break;
    case AGD_F_MONTH: {
        k = ((y - it->py) * 12 + m - it->pm) / r->interval - 1;
        if (k > 0) {
            int32_t t = it->py * 12 + it->pm - 1 + (int32_t)k * r->interval;
            it->py = t / 12;
            it->pm = t % 12 + 1;
        }
        break;
    }
    case AGD_F_WEEK:
        k = (day - agd_day_of(it->pt)) / (7 * r->interval) - 1;
        if (k > 0) it->pt += k * r->interval * 7 * AGD_DAY;
        break;
    case AGD_F_DAY:
        k = (day - agd_day_of(it->pt)) / r->interval - 1;
        if (k > 0) it->pt += k * r->interval * AGD_DAY;
        break;
    default: {
        int64_t st = (int64_t)step_of(r->freq) * r->interval;
        k = (wall - it->pt) / st - 1;
        if (k > 0) it->pt += k * st;
        break;
    }
    }
    if (k > 0) it->first = true;                        /* DTSTART is left behind */
}

/* The week of the year a day is in, weeks starting on wkst and the first
 * being the one with four days in the year; *of: how many that year has. */
static int week_no(int32_t day, int wkst, int *of)
{
    int32_t ws = day - (agd_wday(day) - wkst + 7) % 7;
    int y;
    agd_civil(ws + 3, &y, NULL, NULL);
    int32_t j4 = agd_days(y, 1, 4), n4 = agd_days(y + 1, 1, 4);
    int32_t w1 = j4 - (agd_wday(j4) - wkst + 7) % 7, w1n = n4 - (agd_wday(n4) - wkst + 7) % 7;
    if (of) *of = (w1n - w1) / 7;
    return (ws - w1) / 7 + 1;
}

static bool nth(int ord, int d, int len) { return ord > 0 ? (d - 1) / 7 + 1 == ord : (len - d) / 7 + 1 == -ord; }

static bool day_ok(const agd_rule_t *r, int32_t day, int y, int m, int d)
{
    if (r->bymonth && !(r->bymonth >> m & 1)) return false;
    if (r->bymday || r->bymday_neg) {
        int back = agd_dim(y, m) - d + 1;
        if (!(r->bymday >> d & 1) && !(r->bymday_neg >> back & 1)) return false;
    }
    int doy = 0, len = 0;
    if (r->nbyyday || (r->nbyday && r->freq == AGD_F_YEAR && !r->bymonth)) {
        doy = day - agd_days(y, 1, 1) + 1;
        len = agd_leap(y) ? 366 : 365;
    }
    if (r->nbyyday) {
        bool ok = false;
        for (int i = 0; i < r->nbyyday && !ok; i++) ok = r->byyday[i] == doy || r->byyday[i] == doy - len - 1;
        if (!ok) return false;
    }
    if (r->nbyweek && r->freq == AGD_F_YEAR) {
        int of, w = week_no(day, r->wkst, &of);
        bool ok = false;
        for (int i = 0; i < r->nbyweek && !ok; i++) ok = r->byweek[i] == w || r->byweek[i] == w - of - 1;
        if (!ok) return false;
    }
    if (r->nbyday) {
        int wd = agd_wday(day);
        bool ok = false;
        for (int i = 0; i < r->nbyday && !ok; i++) {
            if (r->byday[i].wd != wd) continue;
            int o = r->byday[i].ord;
            if (!o || r->nbyweek) ok = true;
            else if (r->freq == AGD_F_MONTH || (r->freq == AGD_F_YEAR && r->bymonth)) ok = nth(o, d, agd_dim(y, m));
            else if (r->freq == AGD_F_YEAR) ok = nth(o, doy, len);
            else ok = true;
        }
        if (!ok) return false;
    }
    return true;
}

static void month_days(agd_iter_t *it, int y, int m)
{
    int32_t first = agd_days(y, m, 1);
    int n = agd_dim(y, m);
    for (int d = 1; d <= n; d++)
        if (day_ok(&it->r, first + d - 1, y, m, d)) it->days[it->nd++] = (int16_t)(first + d - 1 - it->d0);
}

static bool one_day(agd_iter_t *it, int32_t day)
{
    int y, m, d;
    agd_civil(day, &y, &m, &d);
    if (!day_ok(&it->r, day, y, m, d)) return false;
    it->days[it->nd++] = (int16_t)(day - it->d0);
    return true;
}

/* The next instant of a rule below a day at or after 'to'. */
static void hop(agd_iter_t *it, int64_t to)
{
    int64_t st = (int64_t)step_of(it->r.freq) * it->r.interval;
    int64_t k = (to - it->pt + st - 1) / st;
    it->pt += (k < 1 ? 1 : k) * st;
}

static int cmp_i32(const void *a, const void *b) { return *(const int32_t *)a < *(const int32_t *)b ? -1 : *(const int32_t *)a > *(const int32_t *)b; }

/* Fills in the set of the period at the cursor and moves the cursor on. */
static void load(agd_iter_t *it)
{
    const agd_rule_t *r = &it->r;
    it->nd = 0;
    it->i = 0;
    it->total = 0;
    it->nset = 0;
    switch (r->freq) {
    case AGD_F_YEAR:
        it->d0 = agd_days(it->py, 1, 1);
        for (int m = 1; m <= 12; m++)
            if (!r->bymonth || r->bymonth >> m & 1) month_days(it, it->py, m);
        it->py += r->interval;
        break;
    case AGD_F_MONTH: {
        it->d0 = agd_days(it->py, it->pm, 1);
        if (!r->bymonth || r->bymonth >> it->pm & 1) month_days(it, it->py, it->pm);
        int32_t t = it->py * 12 + it->pm - 1 + r->interval;
        it->py = t / 12;
        it->pm = t % 12 + 1;
        break;
    }
    case AGD_F_WEEK:
        it->d0 = agd_day_of(it->pt);
        for (int k = 0; k < 7; k++) one_day(it, it->d0 + k);
        it->pt += (int64_t)r->interval * 7 * AGD_DAY;
        break;
    case AGD_F_DAY:
        it->d0 = agd_day_of(it->pt);
        one_day(it, it->d0);
        it->pt += (int64_t)r->interval * AGD_DAY;
        break;
    default: {
        int32_t day = agd_day_of(it->pt), sec = agd_sec_of(it->pt);
        it->d0 = day;
        if (!one_day(it, day)) {
            hop(it, agd_wall(day + 1, 0));
            return;
        }
        if (r->byhour && !(r->byhour >> (sec / 3600) & 1)) {
            it->nd = 0;
            hop(it, agd_wall(day, sec - sec % 3600 + 3600));
            return;
        }
        it->h[0] = (uint8_t)(sec / 3600);
        if (r->freq <= AGD_F_MIN) {
            if (any8(r->bymin) && !bit8(r->bymin, sec / 60 % 60)) {
                it->nd = 0;
                hop(it, agd_wall(day, sec - sec % 60 + 60));
                return;
            }
            it->m[0] = (uint8_t)(sec / 60 % 60);
        }
        if (r->freq == AGD_F_SEC) {
            if (any8(r->bysec) && !bit8(r->bysec, sec % 60)) it->nd = 0;
            it->s[0] = (uint8_t)(sec % 60);
        }
        it->pt += (int64_t)step_of(r->freq) * r->interval;
        break;
    }
    }
    it->total = it->nd * it->nh * it->nm * it->ns;
    if (r->nbypos && it->total) {
        for (int k = 0; k < r->nbypos; k++) {
            int32_t p = r->bypos[k] > 0 ? r->bypos[k] - 1 : it->total + r->bypos[k];
            if (p < 0 || p >= it->total) continue;
            bool dup = false;
            for (int j = 0; j < it->nset && !dup; j++) dup = it->set[j] == p;
            if (!dup) it->set[it->nset++] = p;
        }
        qsort(it->set, (size_t)it->nset, sizeof it->set[0], cmp_i32);
        it->total = it->nset;
    }
}

bool agd_iter_next(agd_iter_t *it, int64_t *wall)
{
    if (!it->first) {
        it->first = true;
        it->count = 1;
        *wall = it->start.wall;
        return true;
    }
    for (int idle = 0; !it->end;) {
        if (it->r.count && it->count >= it->r.count) break;
        while (it->i < it->total) {
            int32_t k = it->nset ? it->set[it->i] : it->i;
            it->i++;
            int32_t nt = it->nh * it->nm * it->ns, t = k % nt;
            int64_t w = agd_wall(it->d0 + it->days[k / nt],
                                 it->h[t / (it->nm * it->ns)] * 3600 + it->m[t / it->ns % it->nm] * 60 + it->s[t % it->ns]);
            if (w <= it->last) continue;
            if (!in_until(it, w)) {
                it->end = true;
                return false;
            }
            it->last = w;
            it->count++;
            *wall = w;
            return true;
        }
        /* a rule that never comes (30 February) ends somewhere */
        if (++idle > 20000 || it->py > YEAR_END || it->pt > (int64_t)7258118400) break;
        load(it);
    }
    it->end = true;
    return false;
}

bool agd_rule_has(const agd_rule_t *r, const agd_dt_t *start, int64_t wall)
{
    agd_iter_t *it = agd_alloc(sizeof *it);
    if (!it) return true;
    bool has = false;
    int64_t w;
    agd_iter_init(it, r, start);
    agd_iter_seek(it, wall);
    while (agd_iter_next(it, &w) && w <= wall)
        if (w == wall) has = true;
    agd_free(it);
    return has;
}

int64_t agd_rule_align(const agd_rule_t *r, const agd_dt_t *start)
{
    agd_iter_t *it = agd_alloc(sizeof *it);
    int64_t w = start->wall;
    if (!it) return w;
    agd_iter_init(it, r, start);
    it->first = true;
    it->last = start->wall - 1;
    if (!agd_iter_next(it, &w)) w = start->wall;
    agd_free(it);
    return w;
}
