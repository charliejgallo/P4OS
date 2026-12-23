/*
 * The Agenda's engine (apps/agenda/main/agd_*.c) driven from a text of
 * commands, one a line, for tests/agenda_host/run.sh.
 */
#include "agd.h"

#include <stdio.h>
#include <stdlib.h>

static agd_cal_t C;

static int rd_file(void *ctx, char *buf, int n)
{
    /* pieces of odd sizes, as a network gives them */
    static int k;
    int want = 1 + (k = (k * 7 + 13) % 997);
    return (int)fread(buf, 1, (size_t)(want < n ? want : n), ctx);
}

static const char *wall(int64_t w)
{
    static char t[4][24];
    static int i;
    char *o = t[i++ & 3];
    agd_dt_t d = { .wall = w, .kind = AGD_T_FLOAT };
    agd_dt_print(&d, o, 24);
    return o;
}

static void js(const char *k, const char *v)
{
    agd_buf_t b = { 0 };
    agd_buf_json(&b, v);
    printf(",\"%s\":%s", k, b.p);
    agd_buf_free(&b);
}

static void show(int64_t from, int64_t to)
{
    agd_occs_t o = { 0 };
    agd_occ_cal(&o, &C, 0, from, to);
    agd_occ_sort(&o);
    printf("[");
    for (int i = 0; i < o.n; i++) {
        agd_occ_t *x = &o.o[i];
        printf("%s{\"t0\":%lld,\"t1\":%lld,\"wall\":\"%s\",\"at\":\"%s\",\"all\":%d,\"day0\":%d,\"day1\":%d,\"age\":%d", i ? "," : "", (long long)x->t0,
               (long long)x->t1, wall(x->wall), wall(agd_local(x->t0)), x->allday, x->day0, x->day1, x->age);
        js("title", x->ev->title);
        js("uid", x->ev->uid);
        printf("}");
    }
    printf("]\n");
    agd_occ_free(&o);
}

static agd_dt_t dt(const char *s)
{
    agd_dt_t t = { 0 };
    agd_dt_parse(&t, s);
    return t;
}

static void on_bday(const agd_vcf_t *v, void *ud)
{
    int *n = ud;
    printf("%s{\"y\":%d,\"m\":%d,\"d\":%d", (*n)++ ? "," : "", v->y, v->m, v->d);
    js("name", v->name);
    printf("}");
}

int main(void)
{
    static char l[70000];
    setvbuf(stdout, NULL, _IOLBF, 1 << 16);
    agd_tz_set_local("UTC0");
    while (fgets(l, sizeof l, stdin)) {
        l[strcspn(l, "\n")] = 0;
        char *a[8] = { 0 };
        int n = 0;
        for (char *s = l; s && n < 8;) {
            a[n++] = s;
            s = strchr(s, '|');
            if (s) *s++ = 0;
        }
        const char *c = a[0];
        if (!strcmp(c, "rule")) {               /* start | rule | how many | seek */
            agd_dt_t st = dt(a[1]);
            agd_rule_t r;
            if (!agd_rule_parse(&r, a[2])) { printf("\"bad\"\n"); continue; }
            agd_iter_t *it = agd_alloc(sizeof *it);
            agd_iter_init(it, &r, &st);
            int64_t w, from = INT64_MIN;
            if (a[4] && *a[4]) agd_iter_seek(it, from = dt(a[4]).wall);
            printf("[");
            for (int k = 0; k < atoi(a[3]) && agd_iter_next(it, &w);)
                if (w >= from) printf("%s\"%s\"", k++ ? "," : "", wall(w));
            printf("]\n");
            agd_free(it);
        } else if (!strcmp(c, "print")) {
            agd_rule_t r;
            agd_buf_t b = { 0 };
            if (agd_rule_parse(&r, a[1])) agd_rule_print(&r, &b);
            printf("\"%s\"\n", b.p ? b.p : "bad");
            agd_buf_free(&b);
        } else if (!strcmp(c, "local"))
            printf("%d\n", agd_tz_set_local(a[1]));
        else if (!strcmp(c, "localname"))
            printf("\"%s\"\n", agd_tz_id(agd_tz_local()));
        else if (!strcmp(c, "named"))
            printf("%d\n", agd_tz_named(a[1]));
        else if (!strcmp(c, "off"))             /* zone | utc */
            printf("%d\n", agd_tz_offset(atoi(a[1]), atoll(a[2])));
        else if (!strcmp(c, "toutc"))
            printf("%lld\n", (long long)agd_tz_to_utc(atoi(a[1]), atoll(a[2])));
        else if (!strcmp(c, "vtz")) {           /* zone | file */
            agd_buf_t b = { 0 };
            agd_buf_str(&b, "BEGIN:VCALENDAR\r\n");
            agd_tz_vtimezone(&b, atoi(a[1]));
            agd_buf_str(&b, "BEGIN:VEVENT\r\nUID:x\r\nDTSTART;TZID=");
            agd_buf_str(&b, agd_tz_id(atoi(a[1])));
            agd_buf_str(&b, ":20260101T000000\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n");
            agd_cal_t t = { 0 };
            agd_read_t o = { 0 };
            agd_ics_read_mem(&t, &o, b.p, b.n);
            printf("%d\n", t.n == 1 && t.ev[0]->start.kind == AGD_T_ZONE ? t.ev[0]->start.zone : -1);
            agd_cal_clear(&t);
            agd_buf_free(&b);
        } else if (!strcmp(c, "read")) {        /* file | subscribed | since */
            FILE *f = fopen(a[1], "rb");
            agd_read_t o = { .subscribed = a[2] && atoi(a[2]), .since = a[3] ? atoll(a[3]) : 0 };
            agd_cal_clear(&C);
            bool ok = f && agd_ics_read(&C, &o, rd_file, f);
            if (f) fclose(f);
            C.kind = o.kind > 0 ? (uint8_t)o.kind : 0;
            C.color = o.color;
            agd_copy(C.name, sizeof C.name, o.name);
            printf("{\"ok\":%d,\"ics\":%d,\"whole\":%d,\"events\":%d,\"todos\":%d,\"dropped\":%d,\"bad\":%d,\"color\":%u,\"kind\":%d,\"n\":%d", ok, o.is_ics, o.whole,
                   o.events, o.todos, o.dropped, o.bad, (unsigned)o.color, o.kind, C.n);
            js("name", o.name);
            printf("}\n");
        } else if (!strcmp(c, "write")) {
            agd_buf_t b = { 0 };
            agd_ics_write(&C, &b);
            FILE *f = fopen(a[1], "wb");
            fwrite(b.p, 1, b.n, f);
            fclose(f);
            printf("%zu\n", b.n);
            agd_buf_free(&b);
        } else if (!strcmp(c, "merge")) {       /* file: into what there is */
            FILE *f = fopen(a[1], "rb");
            agd_read_t o = { 0 };
            agd_cal_t t = { 0 };
            int x = 0, y = 0, z = 0;
            if (f && agd_ics_read(&t, &o, rd_file, f)) agd_cal_merge(&C, &t, 3, &x, &y, &z);
            if (f) fclose(f);
            agd_cal_clear(&t);
            printf("[%d,%d,%d]\n", x, y, z);
        } else if (!strcmp(c, "show"))          /* from | to, the board's time */
            show(agd_local_utc(dt(a[1]).wall), agd_local_utc(dt(a[2]).wall));
        else if (!strcmp(c, "ev")) {            /* one of them, by its place */
            int i = atoi(a[1]);
            if (i >= C.n) { printf("null\n"); continue; }
            agd_ev_t *e = C.ev[i];
            agd_buf_t b = { 0 };
            if (e->rule) agd_rule_print(e->rule, &b);
            bool ht;
            int64_t due = e->type == AGD_TODO ? agd_todo_due(e, &ht) : 0;
            printf("{\"type\":%d,\"flags\":%d,\"prio\":%d,\"pct\":%d,\"kind\":%d,\"start\":\"%s\",\"dur\":%lld,\"ddays\":%d,\"nex\":%d,\"nrd\":%d,\"rid\":%d,\"seq\":%d,"
                   "\"color\":%u,\"zone\":\"%s\",\"due\":%lld,\"done\":%lld,\"al\":[",
                   e->type, e->flags, e->prio, e->pct, e->start.kind, wall(e->start.wall), (long long)e->dur, e->ddays, e->nex, e->nrd, e->rid.kind, e->seq,
                   (unsigned)e->color, e->start.kind == AGD_T_ZONE ? agd_tz_id(e->start.zone) : "", (long long)due, (long long)e->done_at);
            for (int k = 0; k < e->nal; k++) printf("%s[%d,%d,%d,%lld]", k ? "," : "", e->al[k].off, e->al[k].from_end, e->al[k].is_abs, (long long)e->al[k].at);
            printf("]");
            js("title", e->title);
            js("place", e->place);
            js("notes", e->notes);
            js("url", e->url);
            js("uid", e->uid);
            js("extra", e->extra);
            js("rule", b.p ? b.p : "");
            printf("}\n");
            agd_buf_free(&b);
        } else if (!strcmp(c, "del")) {         /* uid | wall | scope */
            agd_ev_t *m = agd_cal_find(&C, a[1]);
            printf("%d\n", m && agd_edit_del(&C, m, dt(a[2]).wall, atoi(a[3])));
        } else if (!strcmp(c, "put")) {         /* uid | wall | scope | new start | new title | new rule ("-": the same) */
            agd_ev_t *m = agd_cal_find(&C, a[1]);
            if (!m) { printf("0\n"); continue; }
            agd_ev_t e = *m;
            agd_rule_t r;
            agd_dt_t s = dt(a[4]);
            e.start.wall = s.wall;
            if (s.kind == AGD_T_DATE) e.start.kind = AGD_T_DATE, e.ddays = 1, e.dur = 0;
            else if (m->start.kind == AGD_T_DATE) e.start.kind = AGD_T_FLOAT, e.ddays = 0, e.dur = 3600;
            e.title = a[5];
            if (strcmp(a[6], "-")) e.rule = agd_rule_parse(&r, a[6]) ? &r : NULL;
            printf("%d\n", agd_edit_put(&C, m, dt(a[2]).wall, atoi(a[3]), &e) != NULL);
        } else if (!strcmp(c, "done")) {        /* uid | done | now */
            agd_ev_t *m = agd_cal_find(&C, a[1]);
            printf("%d\n", m ? agd_todo_done(&C, m, atoi(a[2]), atoll(a[3])) : -1);
        } else if (!strcmp(c, "bday")) {        /* y | m | d | feb29 | from: adds it, and says the next */
            agd_ev_t *e = agd_ev_new(AGD_EVENT);
            agd_rule_t r;
            char uid[48];
            agd_ev_uid(uid, sizeof uid);
            e->uid = uid;
            e->title = "B";
            int32_t day = 0;
            int age = 0;
            bool ok = agd_bday_make(e, &r, atoi(a[1]), atoi(a[2]), atoi(a[3]), atoi(a[4]));
            if (ok) agd_bday_next(e, agd_day_of(dt(a[5]).wall), &day, &age);
            printf("[%d,\"%s\",%d]\n", ok, wall(agd_wall(day, 0)), age);
            if (ok) agd_cal_add(&C, agd_ev_dup(e));
            agd_free(e);
            agd_cal_link(&C);
        } else if (!strcmp(c, "clear")) {
            agd_cal_clear(&C);
            printf("0\n");
        } else if (!strcmp(c, "vcf")) {
            FILE *f = fopen(a[1], "rb");
            int k = 0;
            printf("{\"b\":[");
            int cards = f ? agd_vcf_read(rd_file, f, on_bday, &k) : -1;
            if (f) fclose(f);
            printf("],\"cards\":%d}\n", cards);
        } else if (!strcmp(c, "dur")) {
            int32_t d = 0;
            int64_t s = 0;
            bool ok = agd_dur_parse(a[1], &d, &s);
            printf("[%d,%d,%lld]\n", ok, d, (long long)s);
        } else if (!strcmp(c, "spans")) {       /* a-b,a-b */
            agd_span_t s[64];
            int k = 0;
            for (char *p = a[1]; p && *p && k < 64; k++) {
                s[k] = (agd_span_t){ 0 };
                s[k].a = (int32_t)strtol(p, &p, 10);
                s[k].b = (int32_t)strtol(p + 1, &p, 10);
                if (*p == ',') p++;
            }
            agd_spans(s, k);
            printf("[");
            for (int i = 0; i < k; i++) printf("%s[%d,%d]", i ? "," : "", s[i].col, s[i].cols);
            printf("]\n");
        } else if (!strcmp(c, "has"))
            printf("%d\n", agd_ihas(a[1], a[2]));
        else if (!strcmp(c, "week"))
            printf("%d\n", agd_iso_week(agd_day_of(dt(a[1]).wall)));
        else
            printf("\"?\"\n");
    }
    agd_cal_clear(&C);
    agd_tz_free_all();
    return 0;
}
