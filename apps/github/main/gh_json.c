/*
 * P4OS - GitHub client: JSON, read in place (gh.h).
 *
 * A page of thirty issues is a few hundred kilobytes of text of which a
 * screen shows a tenth. The parser copies none of it: strings are unescaped
 * over themselves (they only get shorter) and the nodes point into the
 * buffer. The containers it is inside are kept in a small array and not on
 * the C stack, with a limit: nesting is the other side's to choose.
 */
#include "gh.h"

#include <stdlib.h>

typedef struct {
    gj_doc_t *d;
    char     *p, *end;
} jp_t;

static gj_t *node(jp_t *j, gj_type_t t)
{
    gj_doc_t *d = j->d;
    if (d->n == d->cap) {
        if (d->cap >= GJ_NODES_MAX) return NULL;
        uint32_t c = d->cap ? d->cap * 2 : 512;
        gj_t *v = gh_realloc(d->v, c * sizeof(gj_t));
        if (!v) return NULL;
        d->v = v;
        d->cap = c;
    }
    gj_t *n = &d->v[d->n++];
    memset(n, 0, sizeof *n);
    n->type = (uint8_t)t;
    n->skip = 1;
    return n;
}

static void ws(jp_t *j)
{
    while (j->p < j->end && (*j->p == ' ' || *j->p == '\t' || *j->p == '\n' || *j->p == '\r')) j->p++;
}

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

static char *put(char *o, uint32_t cp)
{
    if (cp < 0x80) {
        *o++ = (char)cp;
    } else if (cp < 0x800) {
        *o++ = (char)(0xC0 | (cp >> 6));
        *o++ = (char)(0x80 | (cp & 63));
    } else if (cp < 0x10000) {
        *o++ = (char)(0xE0 | (cp >> 12));
        *o++ = (char)(0x80 | ((cp >> 6) & 63));
        *o++ = (char)(0x80 | (cp & 63));
    } else {
        *o++ = (char)(0xF0 | (cp >> 18));
        *o++ = (char)(0x80 | ((cp >> 12) & 63));
        *o++ = (char)(0x80 | ((cp >> 6) & 63));
        *o++ = (char)(0x80 | (cp & 63));
    }
    return o;
}

/* At the opening quote. The text over itself, ended with a NUL that falls
 * on the closing quote at the latest. */
static char *str(jp_t *j, uint32_t *len)
{
    char *s = ++j->p, *o = s;
    while (j->p < j->end) {
        char c = *j->p++;
        if (c == '"') {
            *o = '\0';
            *len = (uint32_t)(o - s);
            return s;
        }
        if (c != '\\') {
            /* a NUL inside would end the string for everyone else */
            *o++ = c ? c : ' ';
            continue;
        }
        if (j->p >= j->end) return NULL;
        c = *j->p++;
        switch (c) {
        case 'n': *o++ = '\n'; break;
        case 't': *o++ = '\t'; break;
        case 'r': *o++ = '\r'; break;
        case 'b':
        case 'f': *o++ = ' '; break;
        case '"':
        case '\\':
        case '/': *o++ = c; break;
        case 'u': {
            if (j->end - j->p < 4) return NULL;
            int u = hex4(j->p);
            if (u < 0) return NULL;
            j->p += 4;
            uint32_t cp = (uint32_t)u;
            if (cp >= 0xD800 && cp < 0xDC00) {
                int lo = j->end - j->p >= 6 && j->p[0] == '\\' && j->p[1] == 'u' ? hex4(j->p + 2) : -1;
                if (lo >= 0xDC00 && lo < 0xE000) {
                    cp = 0x10000 + ((cp - 0xD800) << 10) + ((uint32_t)lo - 0xDC00);
                    j->p += 6;
                } else {
                    cp = '?';
                }
            } else if (cp >= 0xDC00 && cp < 0xE000) {
                cp = '?';
            } else if (!cp) {
                cp = ' ';
            }
            o = put(o, cp);
            break;
        }
        default: return NULL;
        }
    }
    return NULL;
}

/* A value that is not a container. A number is left as text: it is ended
 * with a NUL only at the end, since the byte after it is the next token. */
static bool scalar(jp_t *j, const char *key, char **num_end)
{
    char c = *j->p;
    if (c == '"') {
        uint32_t l;
        char *s = str(j, &l);
        if (!s) return false;
        gj_t *n = node(j, GJ_STR);
        if (!n) return false;
        n->key = key;
        n->s = s;
        n->n = l;
        return true;
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
        char *s = j->p++;
        while (j->p < j->end && ((*j->p >= '0' && *j->p <= '9') || *j->p == '.' || *j->p == 'e' || *j->p == 'E' ||
                                 *j->p == '+' || *j->p == '-')) {
            j->p++;
        }
        if (c == '-' && j->p - s < 2) return false;
        gj_t *n = node(j, GJ_NUM);
        if (!n) return false;
        n->key = key;
        n->s = s;
        n->n = (uint32_t)(j->p - s);
        *num_end = j->p;
        return true;
    }
    static const struct { const char *w; uint8_t n, t; } K[] = {
        { "true", 4, GJ_TRUE }, { "false", 5, GJ_FALSE }, { "null", 4, GJ_NULL },
    };
    for (int i = 0; i < 3; i++) {
        if (j->end - j->p >= K[i].n && !memcmp(j->p, K[i].w, K[i].n)) {
            gj_t *n = node(j, (gj_type_t)K[i].t);
            if (!n) return false;
            n->key = key;
            j->p += K[i].n;
            return true;
        }
    }
    return false;
}

static bool parse(jp_t *j)
{
    uint32_t in[GJ_DEPTH_MAX];
    int depth = 0;
    const char *key = NULL;
    for (;;) {
        ws(j);
        if (j->p >= j->end) return false;
        char *num_end = NULL;
        bool opened = false;
        if (*j->p == '{' || *j->p == '[') {
            if (depth == GJ_DEPTH_MAX) return false;
            gj_t *n = node(j, *j->p == '{' ? GJ_OBJ : GJ_ARR);
            if (!n) return false;
            n->key = key;
            in[depth++] = j->d->n - 1;
            j->p++;
            opened = true;
        } else if (!scalar(j, key, &num_end)) {
            return false;
        }
        /* after a value: what closes, and then a comma or the end */
        for (;;) {
            ws(j);
            if (!depth) {
                if (num_end) return false;      /* a bare number is no answer of an API */
                return j->p >= j->end;
            }
            gj_t *c = &j->d->v[in[depth - 1]];
            if (j->p >= j->end) return false;
            char ch = *j->p;
            if (num_end) {
                *num_end = '\0';                /* the byte was read above */
                num_end = NULL;
            }
            if (!opened) c->n++;
            if (ch == (c->type == GJ_OBJ ? '}' : ']')) {
                j->p++;
                c->skip = j->d->n - in[depth - 1];
                depth--;
                opened = false;
                continue;
            }
            if (!opened) {
                if (ch != ',') return false;
                j->p++;
                ws(j);
            }
            if (c->type == GJ_OBJ) {
                if (j->p >= j->end || *j->p != '"') return false;
                uint32_t l;
                key = str(j, &l);
                if (!key) return false;
                ws(j);
                if (j->p >= j->end || *j->p != ':') return false;
                j->p++;
            } else {
                key = NULL;
            }
            break;
        }
    }
}

gj_doc_t *gj_parse(char *text, size_t n)
{
    if (!text) return NULL;
    gj_doc_t *d = gh_alloc(sizeof *d);
    if (!d) {
        gh_free(text);
        return NULL;
    }
    d->buf = text;
    jp_t j = { .d = d, .p = text, .end = text + n };
    if (!parse(&j)) {
        gj_free(d);
        return NULL;
    }
    return d;
}

void gj_free(gj_doc_t *d)
{
    if (!d) return;
    gh_free(d->v);
    gh_free(d->buf);
    gh_free(d);
}

const gj_t *gj_root(const gj_doc_t *d)
{
    return d && d->n ? d->v : NULL;
}

const gj_t *gj_first(const gj_t *c)
{
    return c && (c->type == GJ_ARR || c->type == GJ_OBJ) && c->n ? c + 1 : NULL;
}

const gj_t *gj_next(const gj_t *c, const gj_t *it)
{
    const gj_t *n = it + it->skip;
    return n < c + c->skip ? n : NULL;
}

uint32_t gj_len(const gj_t *a)
{
    return a && a->type == GJ_ARR ? a->n : 0;
}

const gj_t *gj_get(const gj_t *o, const char *path)
{
    while (o && path) {
        const char *dot = strchr(path, '.');
        size_t k = dot ? (size_t)(dot - path) : strlen(path);
        if (o->type != GJ_OBJ) return NULL;
        const gj_t *it = gj_first(o);
        while (it && !(it->key && !strncmp(it->key, path, k) && !it->key[k])) it = gj_next(o, it);
        o = it;
        path = dot ? dot + 1 : NULL;
    }
    return o;
}

const char *gj_s(const gj_t *o, const char *path)
{
    const gj_t *v = gj_get(o, path);
    return v && v->type == GJ_STR ? v->s : "";
}

const char *gj_num(const gj_t *o, const char *path)
{
    const gj_t *v = gj_get(o, path);
    return v && v->type == GJ_NUM ? v->s : "";
}

int32_t gj_i(const gj_t *o, const char *path)
{
    const char *s = gj_num(o, path);
    bool neg = *s == '-';
    if (neg) s++;
    int32_t v = 0;
    for (; *s >= '0' && *s <= '9'; s++) {
        int d = *s - '0';
        if (v > (INT32_MAX - d) / 10) return neg ? INT32_MIN : INT32_MAX;
        v = v * 10 + d;
    }
    return neg ? -v : v;
}

bool gj_b(const gj_t *o, const char *path)
{
    const gj_t *v = gj_get(o, path);
    return v && v->type == GJ_TRUE;
}
