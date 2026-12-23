/*
 * P4OS - Agenda: the portal's page (apps/agenda/web/agenda.js), over the
 * live channel (docs/PORTAL-PAGES.md, "Live data").
 *
 * The page knows nothing about iCalendar, repetitions or zones: it asks,
 * and draws. Each line is "<n> <what> ...", and the answer to n comes under
 * the key "ack" (the last ones, [{"n":..,"ok":..,"why":..}]) once it is done; what was asked
 * for is under its own key, with the same n:
 *
 *   state                          "state": calendars, today, why a reminder may not ring
 *   range <day> <day>              "range": what happens in those days (days since 1970,
 *                                  minutes of the board's clock)
 *   tasks | bdays | find <text>    "tasks", "bdays", "find"
 *   get <wall> <exc> <file> <uid>  "event": everything of one, as the editor has it
 *   put <path>                     a JSON the page left with fsPut: a new one, or changed
 *   del <scope> <wall> <exc> <file> <uid>
 *   done <0|1> <file> <uid>
 *   calset <file> <what> <value>   name, color, visible, quiet, every, alarm
 *   calnew <kind> <color> <name>   caldel <file>   update <file|->
 *   sub <color> <name>\n<address>  the address only comes in: nothing sends it out
 *   import <path>  importto <file|->\n<name>  importdrop     "imp" in the state
 *   export <file|->                "export": where it was left, for the page to fetch
 *
 * Long things go by files in <data>/agenda/web/, which are deleted.
 */
#include "agd_ui.h"

#include "aos_hal.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#define FULL (60 * 1024)                /* the channel takes 64 KB */

#define ACKS 6

static struct {
    bool     looked, swept;
    int      state_n;                   /* the last state asked for: the ones that go by themselves keep it */
    struct { int n; bool ok; char why[160]; } ack[ACKS];       /* the last ones: two pages may be asking */
    uint32_t ver, sver, state_ms;
    int      imp;
    int      export_n;                  /* the line whose export is being written */
    char     export_path[220];
} PT;

void agd_portal_stop(void)
{
    aos_hal_live_clear(AGD_APP_ID);
    memset(&PT, 0, sizeof PT);
}

static void put(const char *key, agd_buf_t *b)
{
    if (!b->oom && b->p) aos_hal_live_put(AGD_APP_ID, key, "application/json", b->p, b->n);
    agd_buf_free(b);
}

static void ack(int n, bool ok, const char *why)
{
    agd_buf_t b = { 0 };
    memmove(&PT.ack[1], &PT.ack[0], sizeof PT.ack[0] * (ACKS - 1));
    PT.ack[0].n = n;
    PT.ack[0].ok = ok;
    agd_copy(PT.ack[0].why, sizeof PT.ack[0].why, why ? why : "");
    for (int i = 0; i < ACKS && PT.ack[i].n; i++) {
        agd_buf_printf(&b, "%s{\"n\":%d,\"ok\":%s,\"why\":", i ? "," : "[", PT.ack[i].n, PT.ack[i].ok ? "true" : "false");
        agd_buf_json(&b, PT.ack[i].why);
        agd_buf_str(&b, "}");
    }
    agd_buf_str(&b, "]");
    put("ack", &b);
}

/* ",\"key\":\"text\"" */
static void str(agd_buf_t *b, const char *key, const char *s)
{
    agd_buf_printf(b, ",\"%s\":", key);
    agd_buf_json(b, s);
}

static const char *web_dir(void)
{
    static char d[200];
    snprintf(d, sizeof d, "%s/web", agd_store_dir());
    return d;
}

/* A path as the portal names it, from the card's root; and back, only
 * inside the page's own folder. */
static const char *to_web(const char *p)
{
    const char *sd = aos_hal_path_sd_root();
    return sd && !strncmp(p, sd, strlen(sd)) ? p + strlen(sd) : p;
}

static bool from_web(char *out, size_t n, const char *p)
{
    const char *sd = aos_hal_path_sd_root(), *d = web_dir();
    snprintf(out, n, "%s%s", sd && strncmp(p, sd, strlen(sd)) ? sd : "", p);
    size_t l = strlen(d);
    return !strncmp(out, d, l) && out[l] == '/' && !strchr(out + l + 1, '/') && !strstr(out, "..");
}

/* ---- what the page draws ---------------------------------------------------------------------------- */

static void put_state(int n)
{
    agd_buf_t b = { 0 };
    PT.ver = AG.ver;
    PT.sver = AG.sver;
    PT.imp = agd_imp.state;
    PT.state_ms = (uint32_t)aos_hal_uptime_ms();
    PT.state_n = n;
    char t[160];
    unsigned m = agd_remind_mute();
    agd_buf_printf(&b, "{\"n\":%d,\"ver\":%lu,\"loading\":%s,\"nocard\":%s,\"today\":%ld,\"min\":%ld,\"wkst\":%d,\"day_at\":%d,\"def\":%d", n, (unsigned long)AG.ver,
                   AG.loading ? "true" : "false", AG.nocard ? "true" : "false", (long)agd_today(), (long)(agd_sec_of(agd_local(agd_now())) / 60), AG.wkst, AG.day_at,
                   AG.def_alarm);
    agd_buf_str(&b, ",\"colors\":[");
    for (int i = 0; i < 10; i++) agd_buf_printf(&b, "%s\"%06lx\"", i ? "," : "", (unsigned long)agd_colors[i]);
    agd_buf_str(&b, "],\"mute\":[");
    const char *w;
    for (int i = 0; (w = agd_mute_text(m, i)); i++) {
        if (i) agd_buf_ch(&b, ',');
        agd_buf_json(&b, w);
    }
    agd_buf_str(&b, "],\"cals\":[");
    for (int i = 0; i < AG.n; i++) {
        const agd_cal_t *c = AG.c[i];
        agd_buf_printf(&b, "%s{\"i\":%d,\"kind\":%d,\"sub\":%s,\"visible\":%s,\"quiet\":%s,\"alarm\":%d,\"every\":%d,\"count\":%d,\"color\":\"%06lx\"", i ? "," : "", i, c->kind,
                       c->sub ? "true" : "false", c->visible ? "true" : "false", c->quiet ? "true" : "false", (int)c->def_alarm, (int)c->every_min, c->n, (unsigned long)c->color);
        str(&b, "file", c->file);
        str(&b, "name", c->name);
        if (c->sub) {
            agd_ui_sub(t, sizeof t, c);
            str(&b, "status", t);
            str(&b, "host", c->host);
            agd_buf_printf(&b, ",\"bad\":%s", c->err && !agd_sub_updating(c) ? "true" : "false");
        }
        agd_buf_ch(&b, '}');
    }
    agd_buf_printf(&b, "],\"imp\":{\"state\":%d", agd_imp.state);
    if (agd_imp.state == 2) {
        int todo = 0;
        for (int i = 0; i < agd_imp.cal->n; i++) todo += agd_imp.cal->ev[i]->type == AGD_TODO;
        agd_buf_printf(&b, ",\"events\":%d,\"tasks\":%d,\"vcf\":%s,\"cards\":%d,\"bdays\":%s,\"whole\":%s", agd_imp.cal->n - todo, todo, agd_imp.vcf ? "true" : "false",
                       agd_imp.cards, agd_imp.vcf || agd_imp.rd.kind == AGD_CAL_BDAYS ? "true" : "false", agd_imp.vcf || agd_imp.rd.whole ? "true" : "false");
        str(&b, "name", agd_imp.rd.name);
    }
    agd_buf_str(&b, "}}");
    put("state", &b);
}

static void occ(agd_buf_t *b, const agd_occ_t *o)
{
    const agd_ev_t *e = o->ev;
    int64_t a = agd_local(o->t0), z = agd_local(o->t1);
    bool exc = e->rid.kind != AGD_T_NONE;
    agd_buf_printf(b, "{\"c\":%d,\"d0\":%ld,\"d1\":%ld,\"m0\":%ld,\"m1\":%ld,\"dz\":%ld,\"ad\":%s,\"w\":%lld,\"x\":%d,\"r\":%s,\"b\":%s,\"age\":%d", o->cal, (long)o->day0, (long)o->day1,
                   (long)(agd_sec_of(a) / 60), (long)(agd_sec_of(z) / 60), (long)agd_day_of(z), o->allday ? "true" : "false", (long long)(exc ? e->rid.wall : o->wall), exc,
                   e->rule || exc ? "true" : "false", e->flags & AGD_FL_BDAY ? "true" : "false", o->age);
    if (e->color) agd_buf_printf(b, ",\"col\":\"%06lx\"", (unsigned long)e->color);
    str(b, "u", e->uid);
    str(b, "t", e->title);
    if (e->place[0]) str(b, "p", e->place);
    agd_buf_ch(b, '}');
}

static void put_occs(int n, const char *key, agd_occs_t *o, int32_t a, int32_t z, bool newest)
{
    agd_buf_t b = { 0 };
    agd_buf_printf(&b, "{\"n\":%d,\"a\":%ld,\"z\":%ld,\"rows\":[", n, (long)a, (long)z);
    int i = 0;
    for (; i < o->n && b.n < FULL - 2000; i++) {
        if (i) agd_buf_ch(&b, ',');
        occ(&b, &o->o[newest ? o->n - 1 - i : i]);
    }
    agd_buf_printf(&b, "],\"more\":%d}", o->n - i);
    put(key, &b);
    agd_occ_free(o);
}

static void put_find(int n, const char *q)
{
    agd_occs_t o = { .max = 3000 };
    int32_t today = agd_today();
    for (int i = 0; i < AG.n && strlen(q) > 1; i++)
        for (int k = 0; k < AG.c[i]->n; k++) {
            agd_ev_t *e = AG.c[i]->ev[k];
            if (e->type == AGD_EVENT && (agd_ihas(e->title, q) || agd_ihas(e->place, q) || agd_ihas(e->notes, q)))
                agd_occ_ev(&o, e, i, agd_local_utc(agd_wall(today - 366, 0)), agd_local_utc(agd_wall(today + 366, 0)));
        }
    agd_occ_sort(&o);
    put_occs(n, "find", &o, today - 366, today + 366, false);
}

static void put_tasks(int n)
{
    agd_buf_t b = { 0 };
    int more = 0;
    bool first = true;
    agd_buf_printf(&b, "{\"n\":%d,\"rows\":[", n);
    /* what is left to do first: if something does not fit, it is of the done */
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < AG.n; i++)
            for (int k = 0; k < AG.c[i]->n; k++) {
                const agd_ev_t *e = AG.c[i]->ev[k];
                bool done = e->flags & AGD_FL_DONE, ht;
                if (e->type != AGD_TODO || done != (pass == 1) || e->flags & AGD_FL_CANCELLED) continue;
                if (b.n > FULL - 2000) {
                    more++;
                    continue;
                }
                int64_t due = agd_todo_due(e, &ht);
                agd_buf_printf(&b, "%s{\"c\":%d,\"done\":%s,\"prio\":%d,\"r\":%s,\"w\":%lld,\"at\":%lld", first ? "" : ",", i, done ? "true" : "false", e->prio, e->rule ? "true" : "false",
                               (long long)e->start.wall, (long long)e->done_at);
                if (due != AGD_FOREVER) {
                    int64_t w = agd_local(due);
                    agd_buf_printf(&b, ",\"d\":%ld,\"m\":%ld", (long)agd_day_of(w), ht ? (long)(agd_sec_of(w) / 60) : -1L);
                }
                str(&b, "u", e->uid);
                str(&b, "t", e->title);
                agd_buf_ch(&b, '}');
                first = false;
            }
    agd_buf_printf(&b, "],\"more\":%d}", more);
    put("tasks", &b);
}

static void put_bdays(int n)
{
    agd_buf_t b = { 0 };
    bool first = true;
    agd_buf_printf(&b, "{\"n\":%d,\"rows\":[", n);
    for (int i = 0; i < AG.n; i++)
        for (int k = 0; k < AG.c[i]->n && b.n < FULL - 2000; k++) {
            const agd_ev_t *e = AG.c[i]->ev[k];
            int32_t day;
            int age;
            if (!(e->flags & AGD_FL_BDAY) || !agd_bday_next(e, agd_today(), &day, &age)) continue;
            agd_buf_printf(&b, "%s{\"c\":%d,\"d\":%ld,\"age\":%d,\"w\":%lld", first ? "" : ",", i, (long)day, age, (long long)e->start.wall);
            str(&b, "u", e->uid);
            str(&b, "t", e->title);
            agd_buf_ch(&b, '}');
            first = false;
        }
    agd_buf_str(&b, "]}");
    put("bdays", &b);
}

/* Everything of one, as the board's editor has it */
static bool put_event(int n, const agd_ref_t *r)
{
    agd_cal_t *c;
    agd_ev_t *e;
    if (!agd_ref_find(r, &c, &e)) return false;
    agd_form_t *f = agd_alloc(sizeof *f);
    if (!f) return false;
    agd_form_load(f, c, e, r->wall);
    agd_buf_t b = { 0 };
    agd_buf_printf(&b, "{\"n\":%d,\"task\":%s,\"bday\":%s,\"year\":%s,\"series\":%s,\"w\":%lld,\"x\":%d,\"ro\":%s,\"ad\":%s,\"dated\":%s,\"d0\":%ld,\"m0\":%d,\"d1\":%ld,\"m1\":%d,\"prio\":%d,\"done\":%s", n,
                   f->task ? "true" : "false", f->bday ? "true" : "false", f->year ? "true" : "false", f->series ? "true" : "false", (long long)r->wall, r->exc, c->sub ? "true" : "false",
                   f->allday ? "true" : "false", f->dated ? "true" : "false", (long)f->d0, f->m0, (long)f->d1, f->m1, f->prio, e->flags & AGD_FL_DONE ? "true" : "false");
    str(&b, "file", c->file);
    str(&b, "u", e->uid);
    str(&b, "t", e->title);
    str(&b, "p", e->place);
    str(&b, "notes", e->notes);
    str(&b, "url", e->url);
    if (f->color) agd_buf_printf(&b, ",\"col\":\"%06lx\"", (unsigned long)f->color);
    agd_buf_str(&b, ",\"al\":[");
    for (int i = 0; i < f->nal; i++) {
        char t[80];
        agd_ui_alarm(t, sizeof t, &f->al[i], f->allday);
        agd_buf_printf(&b, "%s{\"off\":%ld,\"keep\":%s,\"text\":", i ? "," : "", (long)f->al[i].off, f->al[i].is_abs || f->al[i].from_end ? "true" : "false");
        agd_buf_json(&b, t);
        agd_buf_ch(&b, '}');
    }
    agd_buf_ch(&b, ']');
    if (f->ruled && !f->bday) {
        char t[200];
        const agd_rule_t *q = &f->rule;
        unsigned wd = 0;
        for (int i = 0; i < q->nbyday; i++) wd |= 1u << q->byday[i].wd;
        agd_ui_rule(t, sizeof t, q, &e->start);
        agd_buf_printf(&b, ",\"rule\":{\"freq\":%d,\"every\":%d,\"wd\":%u,\"shape\":%d,\"count\":%ld,\"until\":%ld", q->freq, q->interval ? q->interval : 1, wd, agd_rule_shape(q, &e->start), (long)q->count,
                       q->until.kind == AGD_T_NONE ? 0L : (long)agd_day_of(q->until.kind == AGD_T_UTC ? agd_local(q->until.wall) : q->until.wall));
        str(&b, "text", t);
        agd_buf_ch(&b, '}');
    }
    agd_buf_ch(&b, '}');
    put("event", &b);
    agd_free(f);
    return true;
}

/* ---- what it sends ------------------------------------------------------------------------------------ */

static int hex4(const char *p)
{
    int v = 0;
    for (int i = 0; i < 4; i++) {
        char c = p[i];
        int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) return -1;
        v = v * 16 + d;
    }
    return v;
}

static void utf8(agd_buf_t *b, uint32_t c)
{
    char o[4];
    int n = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
    if (n == 1) o[0] = (char)c;
    else {
        for (int i = n - 1; i; i--) o[i] = (char)(0x80 | (c & 63)), c >>= 6;
        o[0] = (char)((n == 2 ? 0xC0 : n == 3 ? 0xE0 : 0xF0) | c);
    }
    agd_buf_add(b, o, (size_t)n);
}

/* The value of "key" in the page's flat object, text or number, cut to n.
 * A quote inside a text is always escaped there, so "key": is never found
 * inside one. */
static bool field(const char *j, const char *key, char *out, size_t n)
{
    char pat[24];
    out[0] = 0;
    snprintf(pat, sizeof pat, "\"%s\":", key);
    const char *p = strstr(j, pat);
    if (!p) return false;
    p += strlen(pat);
    agd_buf_t b = { 0 };
    if (*p != '"') while (*p && *p != ',' && *p != '}') agd_buf_ch(&b, *p++);
    else
        for (p++; *p && *p != '"'; p++) {
            if (*p != '\\') {
                agd_buf_ch(&b, *p);
                continue;
            }
            if (!*++p) break;
            if (*p == 'n') agd_buf_ch(&b, '\n');
            else if (*p == 't') agd_buf_ch(&b, '\t');
            else if (*p == 'u') {
                int c = hex4(p + 1), d;
                if (c < 0) break;
                p += 4;
                if (c >= 0xD800 && c < 0xDC00) {
                    if (p[1] != '\\' || p[2] != 'u' || (d = hex4(p + 3)) < 0xDC00 || d > 0xDFFF) continue;
                    c = 0x10000 + ((c - 0xD800) << 10) + (d - 0xDC00);
                    p += 6;
                }
                if (c >= 32) utf8(&b, (uint32_t)c);
            } else if (*p != 'r' && *p != 'b' && *p != 'f')
                agd_buf_ch(&b, *p);
        }
    if (b.p && !b.oom) agd_copy(out, n, b.p);
    agd_buf_free(&b);
    return true;
}

static long num(const char *j, const char *key, long def)
{
    char t[24];
    return field(j, key, t, sizeof t) && t[0] ? (t[0] == 't' ? 1 : t[0] == 'f' ? 0 : strtol(t, NULL, 10)) : def;
}

static const char *take_form(const char *path)
{
    char p[260];
    if (!from_web(p, sizeof p, path)) return "path";
    char *j = agd_alloc(16 * 1024 + 1);
    agd_form_t *f = agd_alloc(sizeof *f);
    const char *why = NULL;
    int fd = open(p, O_RDONLY, 0), n = 0, k;
    if (j && fd >= 0) while (n < 16 * 1024 && (k = (int)read(fd, j + n, (size_t)(16 * 1024 - n))) > 0) n += k;
    if (fd >= 0) close(fd);
    unlink(p);
    if (!j || !f || !n) {
        why = _("No se pudo leer lo que mandó la página");
        goto out;
    }
    char t[600];
    if (num(j, "isnew", 0)) {
        f->on = f->isnew = true;
        f->task = num(j, "task", 0);
        f->bday = num(j, "bday", 0);
    } else {
        agd_ref_t r;
        agd_cal_t *c;
        agd_ev_t *e;
        memset(&r, 0, sizeof r);
        field(j, "from", r.file, sizeof r.file);
        field(j, "u", r.uid, sizeof r.uid);
        field(j, "w", t, sizeof t);
        r.wall = agd_ll(t);
        r.exc = num(j, "x", 0);
        if (!agd_ref_find(&r, &c, &e)) {
            why = _("Ese evento ya no está");
            goto out;
        }
        if (c->sub) {
            why = _("Es de sólo lectura");
            goto out;
        }
        agd_form_load(f, c, e, r.wall);
    }
    field(j, "file", f->file, sizeof f->file);
    field(j, "t", f->title, sizeof f->title);
    field(j, "p", f->place, sizeof f->place);
    field(j, "notes", f->notes, sizeof f->notes);
    f->allday = f->bday || num(j, "ad", 0);
    f->dated = num(j, "dated", 0);
    f->year = num(j, "year", 0);
    f->d0 = (int32_t)num(j, "d0", agd_today());
    f->d1 = (int32_t)num(j, "d1", f->d0);
    f->m0 = (int)num(j, "m0", 0);
    f->m1 = (int)num(j, "m1", 0);
    f->prio = (int)num(j, "prio", 0);
    if (field(j, "col", t, sizeof t)) f->color = (uint32_t)strtoul(t, NULL, 16) & 0xFFFFFF;
    if (f->m0 < 0 || f->m0 > 1439 || f->m1 < 0 || f->m1 > 1439 || f->d0 < -80000 || f->d0 > 100000 || f->d1 > 100000) {
        why = _("Esa fecha no se entiende");
        goto out;
    }
    if (!f->task && !f->bday && (f->d1 < f->d0 || (!f->allday && f->d1 == f->d0 && f->m1 < f->m0))) {
        why = _("Termina antes de empezar");
        goto out;
    }
    if (f->bday && !*agd_trim(f->title)) {
        why = _("Falta el nombre");
        goto out;
    }
    agd_cal_t *to = agd_cal_by_file(f->file);
    if (!to || to->sub) {               /* none said: the first of its kind */
        to = agd_cal_of_kind(f->task ? AGD_CAL_TASKS : f->bday ? AGD_CAL_BDAYS : AGD_CAL_EVENTS, true);
        if (to) agd_copy(f->file, sizeof f->file, to->file);
    }
    /* "-900,0": what is kept as it was (of a kind the page does not
     * write) stays at the front */
    if (field(j, "al", t, sizeof t)) {
        int keep = 0;
        for (int i = 0; i < f->nal; i++) if (f->al[i].is_abs || f->al[i].from_end) f->al[keep++] = f->al[i];
        if (!num(j, "alkeep", 1)) keep = 0;
        f->nal = keep;
        for (char *s = t; *s && f->nal < AGD_ALARMS_MAX;) {
            char *e;
            long v = strtol(s, &e, 10);
            if (e == s) break;
            f->al[f->nal++] = (agd_alarm_t){ .off = (int32_t)v };
            s = *e == ',' ? e + 1 : e;
        }
    }
    /* "=": as it was */
    if (field(j, "rrule", t, sizeof t) && strcmp(t, "=")) {
        f->ruled = t[0] != 0;
        if (f->ruled && !agd_rule_parse(&f->rule, t)) {
            why = _("Esa repetición no se entiende");
            goto out;
        }
    }
    int scope = (int)num(j, "scope", AGD_ALL);
    if (!agd_form_save(f, f->isnew || f->task ? AGD_ALL : scope)) why = _("No hay memoria para guardarlo");
out:
    agd_free(j);
    agd_free(f);
    return why;
}

static bool ref_read(agd_ref_t *r, const char *s)
{
    long long w;
    int exc, k = 0;
    memset(r, 0, sizeof *r);
    if (sscanf(s, "%lld %d %39s %n", &w, &exc, r->file, &k) < 3 || !k) return false;
    r->wall = w;
    r->exc = exc != 0;
    agd_copy(r->uid, sizeof r->uid, s + k);
    return true;
}

static const char *cal_set(const char *s)
{
    char file[40], what[12];
    int k = 0;
    if (sscanf(s, "%39s %11s %n", file, what, &k) < 2 || !k) return "calset";
    agd_cal_t *c = agd_cal_by_file(file);
    if (!c) return _("Ese calendario ya no está");
    const char *v = s + k;
    int n = (int)strtol(v, NULL, 10);
    if (!strcmp(what, "name") && *v) agd_copy(c->name, sizeof c->name, v);
    else if (!strcmp(what, "color")) c->color = (uint32_t)strtoul(v, NULL, 16) & 0xFFFFFF;
    else if (!strcmp(what, "visible")) c->visible = n != 0;
    else if (!strcmp(what, "quiet")) c->quiet = n != 0;
    else if (!strcmp(what, "alarm")) c->def_alarm = n < -1 ? -1 : n;
    else if (!strcmp(what, "every")) c->every_min = n < 15 ? 15 : n;
    else return "calset";
    if (!c->sub && (what[0] == 'n' || what[0] == 'c')) agd_touch(c);
    AG.ver++;
    agd_cfg_touch();
    return NULL;
}

static void line(char *l)
{
    char cmd[12] = "", p[260];
    int n = 0, k = 0;
    const char *why = NULL;
    if (sscanf(l, "%d %11s %n", &n, cmd, &k) < 2) return;
    char *s = k ? l + k : l + strlen(l);
    agd_ref_t r;
    agd_cal_t *c;
    agd_ev_t *e;
    if (!strcmp(cmd, "state")) {
        put_state(n);
        return;
    }
    if (AG.loading) {
        ack(n, false, _("Agenda está abriendo los archivos"));
        return;
    }
    if (!strcmp(cmd, "range")) {
        long a, z;
        if (sscanf(s, "%ld %ld", &a, &z) != 2 || z < a || z - a > 400 || a < -80000 || z > 100000) return;
        agd_occs_t o = { .max = 2000 };
        agd_occs_between(&o, (int32_t)a, (int32_t)z);
        put_occs(n, "range", &o, (int32_t)a, (int32_t)z, false);
        return;
    }
    if (!strcmp(cmd, "tasks")) put_tasks(n);
    else if (!strcmp(cmd, "bdays")) put_bdays(n);
    else if (!strcmp(cmd, "find")) put_find(n, s);
    else if (!strcmp(cmd, "get")) {
        if (!ref_read(&r, s) || !put_event(n, &r)) ack(n, false, _("Ese evento ya no está"));
    } else if (!strcmp(cmd, "put")) {
        why = take_form(s);
        ack(n, !why, why);
    } else if (!strcmp(cmd, "del")) {
        int scope = 0;
        if (sscanf(s, "%d %n", &scope, &k) < 1 || !ref_read(&r, s + k) || !agd_ref_find(&r, &c, &e)) why = _("Ese evento ya no está");
        else if (c->sub) why = _("Es de sólo lectura");
        else {
            agd_remind_unsnooze(e->uh, r.wall);
            agd_edit_del(c, e, r.wall, scope);
            agd_touch(c);
        }
        ack(n, !why, why);
    } else if (!strcmp(cmd, "done")) {
        int on = 0;
        memset(&r, 0, sizeof r);
        if (sscanf(s, "%d %39s %n", &on, r.file, &k) < 2) return;
        agd_copy(r.uid, sizeof r.uid, s + k);
        if (!agd_ref_find(&r, &c, &e)) why = _("Esa tarea ya no está");
        else if (c->sub) why = _("Es de sólo lectura");
        else {
            agd_remind_unsnooze(e->uh, e->start.wall);
            agd_todo_done(c, e, on, agd_now());
            agd_touch(c);
        }
        ack(n, !why, why);
    } else if (!strcmp(cmd, "calset")) {
        why = cal_set(s);
        ack(n, !why, why);
    } else if (!strcmp(cmd, "calnew")) {
        int kind = 0;
        unsigned long col = 0;
        if (sscanf(s, "%d %lx %n", &kind, &col, &k) < 2 || !s[k] || kind < 0 || kind > AGD_CAL_BDAYS) why = _("Falta el nombre");
        else if (!agd_cal_make(kind, s + k, (uint32_t)col & 0xFFFFFF)) why = _("No entran más calendarios.");
        AG.ver++;
        ack(n, !why, why);
    } else if (!strcmp(cmd, "caldel")) {
        c = agd_cal_by_file(agd_trim(s));
        if (c) agd_cal_remove(c);
        AG.ver++;
        ack(n, c != NULL, c ? NULL : _("Ese calendario ya no está"));
    } else if (!strcmp(cmd, "update")) {
        c = agd_cal_by_file(agd_trim(s));
        agd_sub_update(c);
        ack(n, true, NULL);
    } else if (!strcmp(cmd, "sub")) {
        unsigned long col = 0;
        char *u = strchr(s, '\n');
        if (!u || sscanf(s, "%lx %n", &col, &k) < 1) return;
        *u++ = 0;
        c = agd_sub_add(u, agd_trim(s + k), (uint32_t)col & 0xFFFFFF, &why);
        AG.ver++;
        ack(n, c != NULL, why);
    } else if (!strcmp(cmd, "import")) {
        if (!from_web(p, sizeof p, s) || !agd_import_start(p)) why = _("No se pudo leer lo que mandó la página");
        ack(n, !why, why);
    } else if (!strcmp(cmd, "importto") || !strcmp(cmd, "importdrop")) {
        int a = 0, u = 0, same = 0;
        agd_copy(p, sizeof p, agd_imp.path);
        /* the page's file has a name of its own: the person's comes after */
        char *nl = strchr(s, '\n');
        if (nl) {
            *nl++ = 0;
            if (!agd_imp.rd.name[0]) agd_copy(agd_imp.rd.name, sizeof agd_imp.rd.name, agd_trim(nl));
        }
        if (cmd[6] == 't') agd_import_take(agd_cal_by_file(agd_trim(s)), &a, &u, &same);
        else agd_import_drop();
        if (!strncmp(p, web_dir(), strlen(web_dir()))) unlink(p);       /* the page's copy, not somebody's file */
        char t[120];
        snprintf(t, sizeof t, _("Nuevos: %d. Actualizados: %d. Ya estaban: %d."), a, u, same);
        ack(n, true, t);
    } else if (!strcmp(cmd, "export")) {
        c = agd_cal_by_file(agd_trim(s));
        snprintf(PT.export_path, sizeof PT.export_path, "%s/export.ics", web_dir());
        if (agd_export(c, PT.export_path)) PT.export_n = n;
        else ack(n, false, _("No se pudo exportar"));
    }
}

static bool sweep_one(const aos_dir_entry_t *e, void *arg)
{
    char p[300];
    (void)arg;
    if (e->dir) return true;
    snprintf(p, sizeof p, "%s/%.80s", web_dir(), e->name);
    unlink(p);
    return true;
}

/* What a page left half way, the time before. Only as the app starts: what
 * is there later is on its way. */
static void sweep(void)
{
    PT.swept = true;
    if (!AG.nocard) aos_hal_dir_scan(web_dir(), sweep_one, NULL);
}

void agd_portal_tick(void)
{
    char buf[AOS_LIVE_MSG_MAX + 1];
    int n;
    for (int guard = 0; guard < 16 && (n = aos_hal_live_take(AGD_APP_ID, buf, AOS_LIVE_MSG_MAX)) > 0; guard++) {
        buf[n] = 0;
        if (!PT.looked && !AG.nocard) mkdir(web_dir(), 0777);
        if (!PT.swept) sweep();
        PT.looked = true;
        line(buf);
        memset(buf, 0, sizeof buf);     /* a subscription's address goes through here */
    }
    if (!PT.looked) return;
    if (PT.export_n && agd_export_state() != 1) {
        agd_buf_t b = { 0 };
        agd_buf_printf(&b, "{\"n\":%d,\"ok\":%s,\"path\":", PT.export_n, agd_export_state() == 2 ? "true" : "false");
        agd_buf_json(&b, to_web(PT.export_path));
        agd_buf_str(&b, "}");
        put("export", &b);
        PT.export_n = 0;
    }
    if (aos_hal_live_idle_ms(AGD_APP_ID) > 15000) {
        PT.looked = false;
        return;
    }
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if ((AG.ver != PT.ver || AG.sver != PT.sver || agd_imp.state != PT.imp || now - PT.state_ms > 20000) && now - PT.state_ms > 400)
        put_state(PT.state_n);
}
