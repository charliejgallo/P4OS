/*
 * P4OS - Agenda: the birthdays of a vCard file (agd.h). Versions 2.1, 3.0
 * and 4.0, as phones and mail programs export them: a file with every
 * contact, photographs in base64 included, which are skipped as they come.
 */
#include "agd.h"

#include <stdio.h>
#include <stdlib.h>

static int digits(const char *s)
{
    int n = 0;
    while (s[n] >= '0' && s[n] <= '9') n++;
    return n;
}

static int num(const char *s, int n)
{
    int v = 0;
    while (n--) v = v * 10 + *s++ - '0';
    return v;
}

/* 1985-04-12, 19850412, 1985-04-12T00:00:00Z, --0412, --04-12, and the
 * "1604" of an iPhone that does not know the year */
bool agd_vcf_date(const char *s, int *y, int *m, int *d)
{
    while (*s == ' ') s++;
    if (s[0] == '-' && s[1] == '-') {
        *y = 0;
        s += 2;
    } else {
        int n = digits(s);
        if (n != 4 && n != 8) return false;
        *y = num(s, 4);
        s += 4;
        if (*s == '-') s++;
    }
    if (digits(s) < 2) return false;
    *m = num(s, 2);
    s += 2;
    if (*s == '-') s++;
    if (digits(s) < 2) return false;
    *d = num(s, 2);
    s += 2;
    if (*s && *s != 'T' && *s != 't' && *s != ' ') return false;
    if (*y == 1604 || *y == 0) *y = 0;
    return *m >= 1 && *m <= 12 && *d >= 1 && *d <= agd_dim(*y ? *y : 2000, *m) && (!*y || (*y > 1800 && *y < 2200));
}

typedef struct {
    agd_read_fn rd;
    void       *ctx;
    char        in[4096];
    int         n, at;
    bool        eof;
    agd_buf_t   l;
} in_t;

static int peek(in_t *f)
{
    if (f->at == f->n) {
        if (f->eof) return -1;
        f->n = f->rd(f->ctx, f->in, (int)sizeof f->in);
        f->at = 0;
        if (f->n <= 0) {
            f->eof = true;
            f->n = 0;
            return -1;
        }
    }
    return (unsigned char)f->in[f->at];
}

/* A line; long ones (photographs) are cut. Quoted-printable of 2.1 goes
 * on in the next line after a "=". */
static bool next_line(in_t *f)
{
    f->l.n = 0;
    agd_buf_add(&f->l, "", 0);
    bool qp = false, colon = false;
    for (;;) {
        int c = peek(f);
        if (c < 0) break;
        f->at++;
        if (c == '\r' || c == '\n') {
            if (c == '\r' && peek(f) == '\n') f->at++;
            if (qp && f->l.n && f->l.p[f->l.n - 1] == '=') {
                f->l.p[--f->l.n] = 0;
                continue;
            }
            int d = peek(f);
            if (f->l.n && (d == ' ' || d == '\t')) {
                f->at++;
                continue;
            }
            if (f->l.n) break;
            continue;
        }
        if (c && f->l.n < 4096) agd_buf_ch(&f->l, (char)c);
        if (c == ':' && !colon) {
            colon = true;
            qp = f->l.p && agd_ihas(f->l.p, "QUOTED-PRINTABLE");
        }
    }
    if (f->l.n >= 3 && !memcmp(f->l.p, "\xEF\xBB\xBF", 3)) {
        memmove(f->l.p, f->l.p + 3, f->l.n - 2);
        f->l.n -= 3;
    }
    return f->l.n && !f->l.oom;
}

static int hex(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

static void unqp(char *s)
{
    char *w = s;
    for (; *s; s++) {
        if (*s == '=' && s[1] && hex(s[1]) >= 0 && hex(s[2]) >= 0) {
            *w++ = (char)(hex(s[1]) << 4 | hex(s[2]));
            s += 2;
        } else
            *w++ = *s;
    }
    *w = 0;
}

static void unesc(char *s)
{
    char *w = s;
    for (; *s; s++) {
        if (*s == '\\' && s[1]) {
            s++;
            *w++ = *s == 'n' || *s == 'N' ? ' ' : *s;
        } else
            *w++ = *s == '\n' || *s == '\r' ? ' ' : *s;
    }
    *w = 0;
}

/* "Perez;Ana;Maria;Dra.;" to "Ana Maria Perez" */
static void from_n(char *v, char *out, size_t n)
{
    char *part[5] = { v, "", "", "", "" };
    int k = 0;
    for (char *s = v; *s; s++) {
        if (*s == '\\' && s[1]) { s++; continue; }
        if (*s == ';') {
            *s = 0;
            if (++k == 5) break;
            part[k] = s + 1;
        }
    }
    static const uint8_t ORDER[3] = { 1, 2, 0 };
    agd_buf_t b = { 0 };
    for (int i = 0; i < 3; i++) {
        char *p = part[ORDER[i]];
        if (!*p) continue;
        unesc(p);
        if (b.n) agd_buf_ch(&b, ' ');
        agd_buf_str(&b, p);
    }
    agd_copy(out, n, b.p ? b.p : "");
    agd_buf_free(&b);
}

int agd_vcf_read(agd_read_fn rd, void *ctx, void (*cb)(const agd_vcf_t *v, void *ud), void *ud)
{
    in_t *f = agd_alloc(sizeof *f);
    if (!f) return 0;
    f->rd = rd;
    f->ctx = ctx;
    agd_vcf_t v = { 0 };
    char byn[sizeof v.name] = "", org[sizeof v.name] = "";
    bool in = false, has = false;
    int cards = 0, junk = 0;
    while (next_line(f)) {
        char *s = f->l.p;
        if (agd_istarts(s, "BEGIN:VCARD")) {
            memset(&v, 0, sizeof v);
            byn[0] = org[0] = 0;
            in = true;
            has = false;
            continue;
        }
        if (!in) {
            if (!cards && ++junk > 50) break;
            continue;
        }
        if (agd_istarts(s, "END:VCARD")) {
            in = false;
            cards++;
            if (!v.name[0]) agd_copy(v.name, sizeof v.name, byn[0] ? byn : org);
            if (has && v.name[0]) cb(&v, ud);
            continue;
        }
        char *c = strchr(s, ':');
        if (!c) continue;
        *c = 0;
        char *val = c + 1, *par = strchr(s, ';'), *dot;
        if (par) *par++ = 0;
        dot = strchr(s, '.');           /* "item1.FN" */
        if (dot) s = dot + 1;
        bool fn = agd_ieq(s, "FN"), nn = agd_ieq(s, "N"), og = agd_ieq(s, "ORG"), bd = agd_ieq(s, "BDAY");
        if (!fn && !nn && !og && !bd) continue;
        if (par && agd_ihas(par, "QUOTED-PRINTABLE")) unqp(val);
        char *u = agd_to_utf8(val);
        if (!u) break;
        if (fn) {
            unesc(u);
            agd_copy(v.name, sizeof v.name, agd_trim(u));
        } else if (nn)
            from_n(u, byn, sizeof byn);
        else if (og) {
            unesc(u);
            agd_copy(org, sizeof org, agd_trim(u));
        } else if (!(par && agd_ihas(par, "VALUE=text"))) {
            has = agd_vcf_date(agd_trim(u), &v.y, &v.m, &v.d);
            /* X-APPLE-OMIT-YEAR=1604: the year that means none */
            char *o = NULL;
            for (char *q = par; q && *q; q++) if (agd_istarts(q, "X-APPLE-OMIT-YEAR=")) { o = q + 18; break; }
            if (o && atoi(o) == v.y) v.y = 0;
        }
        agd_free(u);
    }
    agd_buf_free(&f->l);
    agd_free(f);
    return cards;
}
