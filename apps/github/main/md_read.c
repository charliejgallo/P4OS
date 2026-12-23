/*
 * P4OS - Markdown, read into blocks (md_read.h).
 *
 * Two passes of the simplest kind: the lines into blocks, keeping the quote
 * and the lists each one is in, and then each block's text into runs. There
 * is no tree: a phone's screen shows a list of paragraphs, some of them
 * indented, and that is what comes out.
 *
 * What would make it slow is a mark that opens and never closes, searched
 * for to the end of the text once per mark. Each search stops at LOOK
 * bytes, and a paragraph's text at PARA_MAX.
 */
#include "md_read.h"

#include <stdlib.h>
#include <string.h>

#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN) && !defined(GH_HOST_TEST) && !defined(MDR_PLAIN_MALLOC)
#include "esp_heap_caps.h"
static void *mem_get(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
static void mem_free(void *p) { heap_caps_free(p); }
#else
static void *mem_get(size_t n) { return malloc(n); }
static void mem_free(void *p) { free(p); }
#endif

#define LOOK      4000
#define PARA_MAX  60000
#define NEST      6
#define LISTS     8

/* ---- memory: blocks that go away together ------------------------------------------------------- */

typedef struct chunk {
    struct chunk *next;
    size_t used, cap;
    /* the data follows */
} chunk_t;

static void *get(mdr_doc_t *d, size_t n)
{
    n = (n + 7) & ~(size_t)7;
    chunk_t *c = d->arena;
    size_t head = (sizeof(chunk_t) + 7) & ~(size_t)7;
    if (!c || c->used + n > c->cap) {
        size_t cap = n > 16384 ? n : 16384;
        chunk_t *k = mem_get(head + cap);
        if (!k) return NULL;
        k->cap = cap;
        k->used = 0;
        k->next = c;
        d->arena = c = k;
    }
    void *p = (char *)c + head + c->used;
    c->used += n;
    memset(p, 0, n);
    return p;
}

typedef struct {
    char  *p;
    size_t n, cap;
} str_t;

static bool str_put(str_t *s, const char *d, size_t n)
{
    if (s->n + n + 1 > s->cap) {
        size_t c = s->cap ? s->cap : 1024;
        while (c < s->n + n + 1) c *= 2;
        char *p = mem_get(c);
        if (!p) return false;
        if (s->n) memcpy(p, s->p, s->n);
        mem_free(s->p);
        s->p = p;
        s->cap = c;
    }
    if (n) memcpy(s->p + s->n, d, n);
    s->n += n;
    s->p[s->n] = '\0';
    return true;
}

typedef struct {
    char *name, *url;
} def_t;

typedef struct {
    mdr_doc_t  *d;
    const char *s, *end;        /* the whole text */
    bool        github;
    def_t      *def;
    int         ndef;

    /* the block being put together */
    str_t       para;
    int         ptype;          /* MDR_P or MDR_LI; -1 none open */
    int         pnumber;
    int8_t      ptask;
    int         pdepth;         /* its list */
    int         plevel;         /* a heading made of HTML */
    int         quote;
    /* what is centred: a <p> or an <h1> until it closes, by its tag or by the
     * next block, as in a browser; a <div> until its own closing one */
    bool        center, center_p;
    uint32_t    divs;           /* a bit for each open <div>, the lowest the innermost */
    int         ndiv;
    struct { int indent, content; bool ordered; } list[LISTS];
    int         nlist;

    /* the runs being put together */
    mdr_span_t *sp;
    int         nsp, capsp;
    str_t       run;
    bool        oom;
} rd_t;

/* ---- characters --------------------------------------------------------------------------------- */

static bool alnum(unsigned char c)
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c >= 0x80;
}

static bool space(unsigned char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static int low(int c)
{
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

static bool is_word(const char *p, const char *e, const char *w)
{
    while (*w) {
        if (p >= e || low((unsigned char)*p) != *w) return false;
        p++;
        w++;
    }
    return true;
}

static size_t utf8(char *o, uint32_t c)
{
    if (c < 0x80) {
        o[0] = (char)c;
        return 1;
    }
    if (c < 0x800) {
        o[0] = (char)(0xC0 | (c >> 6));
        o[1] = (char)(0x80 | (c & 63));
        return 2;
    }
    if (c < 0x10000) {
        o[0] = (char)(0xE0 | (c >> 12));
        o[1] = (char)(0x80 | ((c >> 6) & 63));
        o[2] = (char)(0x80 | (c & 63));
        return 3;
    }
    o[0] = (char)(0xF0 | (c >> 18));
    o[1] = (char)(0x80 | ((c >> 12) & 63));
    o[2] = (char)(0x80 | ((c >> 6) & 63));
    o[3] = (char)(0x80 | (c & 63));
    return 4;
}

/* An entity at '&': its bytes in o (4 at most), and how much text it took; 0 none */
static size_t entity(const char *p, const char *e, char *o, size_t *on)
{
    static const struct { const char *w; const char *t; } E[] = {
        { "&amp;", "&" }, { "&lt;", "<" }, { "&gt;", ">" }, { "&quot;", "\"" }, { "&apos;", "'" },
        { "&nbsp;", "\xC2\xA0" }, { "&copy;", "\xC2\xA9" }, { "&reg;", "\xC2\xAE" }, { "&middot;", "\xC2\xB7" },
        { "&mdash;", "-" }, { "&ndash;", "-" }, { "&hellip;", "..." }, { "&bull;", "\xE2\x80\xA2" },
        { "&times;", "\xC3\x97" }, { "&laquo;", "\xC2\xAB" }, { "&raquo;", "\xC2\xBB" }, { "&rarr;", "->" },
        { "&larr;", "<-" }, { "&emsp;", " " }, { "&ensp;", " " },
    };
    if (e - p < 4) return 0;
    if (p[1] == '#') {
        uint32_t v = 0;
        const char *q = p + 2;
        bool hex = q < e && (*q == 'x' || *q == 'X');
        if (hex) q++;
        const char *from = q;
        for (; q < e && q - from < 8; q++) {
            int c = low((unsigned char)*q);
            int k = c >= '0' && c <= '9' ? c - '0' : hex && c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
            if (k < 0) break;
            v = v * (hex ? 16 : 10) + (uint32_t)k;
        }
        if (q == from || q >= e || *q != ';') return 0;
        if (v < 0x20 || v > 0x10FFFF || (v >= 0xD800 && v < 0xE000)) v = ' ';
        *on = utf8(o, v);
        return (size_t)(q + 1 - p);
    }
    for (size_t i = 0; i < sizeof E / sizeof E[0]; i++) {
        size_t k = strlen(E[i].w);
        if ((size_t)(e - p) >= k && !memcmp(p, E[i].w, k)) {
            *on = strlen(E[i].t);
            memcpy(o, E[i].t, *on);
            return k;
        }
    }
    return 0;
}

/* :rocket: and its friends, the ones READMEs use */
static size_t shortcode(const char *p, const char *e, const char **out)
{
    static const struct { const char *w; const char *t; } S[] = {
        { ":rocket:", "\xF0\x9F\x9A\x80" }, { ":tada:", "\xF0\x9F\x8E\x89" }, { ":warning:", "\xE2\x9A\xA0\xEF\xB8\x8F" },
        { ":bug:", "\xF0\x9F\x90\x9B" }, { ":sparkles:", "\xE2\x9C\xA8" }, { ":fire:", "\xF0\x9F\x94\xA5" },
        { ":heart:", "\xE2\x9D\xA4\xEF\xB8\x8F" }, { ":star:", "\xE2\xAD\x90" }, { ":white_check_mark:", "\xE2\x9C\x85" },
        { ":heavy_check_mark:", "\xE2\x9C\x94\xEF\xB8\x8F" }, { ":x:", "\xE2\x9D\x8C" }, { ":zap:", "\xE2\x9A\xA1" },
        { ":memo:", "\xF0\x9F\x93\x9D" }, { ":book:", "\xF0\x9F\x93\x96" }, { ":bulb:", "\xF0\x9F\x92\xA1" },
        { ":+1:", "\xF0\x9F\x91\x8D" }, { ":thumbsup:", "\xF0\x9F\x91\x8D" }, { ":-1:", "\xF0\x9F\x91\x8E" },
        { ":smile:", "\xF0\x9F\x98\x84" }, { ":wrench:", "\xF0\x9F\x94\xA7" }, { ":package:", "\xF0\x9F\x93\xA6" },
        { ":lock:", "\xF0\x9F\x94\x92" }, { ":construction:", "\xF0\x9F\x9A\xA7" }, { ":eyes:", "\xF0\x9F\x91\x80" },
        { ":wave:", "\xF0\x9F\x91\x8B" }, { ":clap:", "\xF0\x9F\x91\x8F" }, { ":computer:", "\xF0\x9F\x92\xBB" },
        { ":link:", "\xF0\x9F\x94\x97" }, { ":art:", "\xF0\x9F\x8E\xA8" }, { ":100:", "\xF0\x9F\x92\xAF" },
    };
    for (size_t i = 0; i < sizeof S / sizeof S[0]; i++) {
        size_t k = strlen(S[i].w);
        if ((size_t)(e - p) >= k && !memcmp(p, S[i].w, k)) {
            *out = S[i].t;
            return k;
        }
    }
    return 0;
}

/* ---- the runs of a text --------------------------------------------------------------------------- */

static int link_add(rd_t *r, const char *s, size_t n)
{
    mdr_doc_t *d = r->d;
    while (n && space((unsigned char)*s)) s++, n--;
    while (n && space((unsigned char)s[n - 1])) n--;
    if (n > 1 && s[0] == '<' && s[n - 1] == '>') s++, n -= 2;
    if (!n || n > 2000 || d->nlink >= MDR_LINK_MAX) return -1;
    if (d->nlink == d->caplink) {
        int c = d->caplink ? d->caplink * 2 : 64;
        char **v = get(d, (size_t)c * sizeof *v);
        if (!v) return -1;
        if (d->nlink) memcpy(v, d->link, (size_t)d->nlink * sizeof *v);
        d->link = v;
        d->caplink = c;
    }
    char *p = get(d, n + 1);
    if (!p) return -1;
    size_t k = 0;
    for (size_t i = 0; i < n;) {
        char o[4];
        size_t on = 0, took = s[i] == '&' ? entity(s + i, s + n, o, &on) : 0;
        if (took) {
            for (size_t j = 0; j < on; j++) p[k++] = o[j];      /* never longer than it was */
            i += took;
        } else if (s[i] == '\\' && i + 1 < n && !alnum((unsigned char)s[i + 1])) {
            i++;
        } else {
            unsigned char c = (unsigned char)s[i++];
            if (c > ' ') p[k++] = (char)c;
            else if (c == ' ') p[k++] = ' ';
        }
    }
    p[k] = '\0';
    d->link[d->nlink] = p;
    return d->nlink++;
}

static void span_end(rd_t *r, uint8_t style, int link, int link2)
{
    if (!r->run.n && !(style & MDR_IMAGE)) return;
    if (r->nsp == r->capsp) {
        int c = r->capsp ? r->capsp * 2 : 32;
        mdr_span_t *v = mem_get((size_t)c * sizeof *v);
        if (!v) {
            r->oom = true;
            r->run.n = 0;
            return;
        }
        if (r->nsp) memcpy(v, r->sp, (size_t)r->nsp * sizeof *v);
        mem_free(r->sp);
        r->sp = v;
        r->capsp = c;
    }
    char *t = get(r->d, r->run.n + 1);
    if (!t) {
        r->oom = true;
        r->run.n = 0;
        return;
    }
    if (r->run.n) memcpy(t, r->run.p, r->run.n);
    r->sp[r->nsp++] = (mdr_span_t){ .text = t, .len = (uint32_t)r->run.n, .link = (int16_t)link,
                                    .link2 = (int16_t)link2, .style = style };
    r->run.n = 0;
}

static void out(rd_t *r, const char *s, size_t n)
{
    if (!str_put(&r->run, s, n)) r->oom = true;
}

/* The matching ']' of the '[' at p, NULL none near. */
static const char *close_bracket(const char *p, const char *e)
{
    int depth = 0;
    if (e - p > LOOK) e = p + LOOK;
    for (; p < e; p++) {
        if (*p == '\\') p++;
        else if (*p == '[') depth++;
        else if (*p == ']' && --depth == 0) return p;
    }
    return NULL;
}

/* (address "title") at p: the address, and where it ends */
static const char *target(const char *p, const char *e, const char **u, size_t *un)
{
    if (p >= e || *p != '(') return NULL;
    if (e - p > LOOK) e = p + LOOK;
    p++;
    while (p < e && space((unsigned char)*p)) p++;
    const char *s = p;
    if (p < e && *p == '<') {
        while (p < e && *p != '>' && *p != '\n') p++;
        if (p >= e || *p != '>') return NULL;
        *u = s + 1;
        *un = (size_t)(p - s - 1);
        p++;
    } else {
        int depth = 0;
        while (p < e && !space((unsigned char)*p)) {
            if (*p == '\\' && p + 1 < e) p++;
            else if (*p == '(') depth++;
            else if (*p == ')' && depth-- == 0) break;
            p++;
        }
        *u = s;
        *un = (size_t)(p - s);
    }
    while (p < e && *p != ')') {
        if (*p == '"' || *p == '\'') {
            char q = *p++;
            while (p < e && *p != q) p++;
            if (p >= e) return NULL;
        } else if (!space((unsigned char)*p)) {
            return NULL;
        }
        p++;
    }
    return p < e ? p + 1 : NULL;
}

static const char *find_def(rd_t *r, const char *s, size_t n)
{
    for (int i = 0; i < r->ndef; i++) {
        const char *k = r->def[i].name;
        size_t j = 0;
        while (j < n && k[j] && low((unsigned char)k[j]) == low((unsigned char)s[j])) j++;
        if (j == n && !k[j]) return r->def[i].url;
    }
    return NULL;
}

/* An attribute of the tag [p, e): name="value" */
static bool attr(const char *p, const char *e, const char *name, const char **v, size_t *vn)
{
    size_t k = strlen(name);
    for (; p + k < e; p++) {
        if (!space((unsigned char)*p) || !is_word(p + 1, e, name)) continue;
        const char *q = p + 1 + k;
        while (q < e && space((unsigned char)*q)) q++;
        if (q >= e || *q != '=') continue;
        q++;
        while (q < e && space((unsigned char)*q)) q++;
        if (q >= e) return false;
        char c = *q;
        const char *s = c == '"' || c == '\'' ? q + 1 : q;
        const char *t = s;
        while (t < e && (c == '"' || c == '\'' ? *t != c : !space((unsigned char)*t))) t++;
        *v = s;
        *vn = (size_t)(t - s);
        return true;
    }
    return false;
}

/* The end of the tag at '<' (after its '>'), NULL when it is not one */
static const char *tag_end(const char *p, const char *e)
{
    if (e - p < 3) return NULL;
    const char *q = p + 1;
    if (*q == '/') q++;
    if (q >= e || !((*q >= 'a' && *q <= 'z') || (*q >= 'A' && *q <= 'Z'))) return NULL;
    if (e - p > LOOK) e = p + LOOK;
    char in = 0;
    for (; q < e; q++) {
        if (in) {
            if (*q == in) in = 0;
        } else if (*q == '"' || *q == '\'') {
            in = *q;
        } else if (*q == '>') {
            return q + 1;
        } else if (*q == '<') {
            return NULL;
        }
    }
    return NULL;
}

static bool tag_is(const char *p, const char *name)
{
    if (*p == '<') p++;
    if (*p == '/') p++;
    while (*name) if (low((unsigned char)*p++) != *name++) return false;
    return !alnum((unsigned char)*p);
}

static void inlines(rd_t *r, const char *p, const char *e, uint8_t st, int link, int depth);

static void image(rd_t *r, uint8_t st, int link, int img, const char *alt, size_t n)
{
    span_end(r, st, link, -1);
    if (img < 0) return;
    for (size_t i = 0; i < n; i++) if (alt[i] != '\n' && alt[i] != '\r') out(r, alt + i, 1);
    span_end(r, (uint8_t)(MDR_IMAGE | (link >= 0 ? MDR_LINK : 0)), img, link);
}

/* A run of '*', '_' or '~' at p, n long: where its closing one starts */
static const char *closing(const char *p, const char *e, char c, int n)
{
    const char *s = p;
    if (e - p > LOOK) e = p + LOOK;
    while (p < e) {
        if (*p == '\\') {
            p += 2;
            continue;
        }
        if (*p == '`') {                    /* the marks inside code are code */
            int k = 0;
            while (p + k < e && p[k] == '`') k++;
            const char *q = p + k;
            int m = 0;
            while (q < e && m != k) {
                if (*q == '`') {
                    m = 0;
                    while (q + m < e && q[m] == '`') m++;
                    q += m;
                } else {
                    q++;
                }
            }
            p = m == k ? q : p + k;
            continue;
        }
        if (*p == c) {
            int k = 0;
            while (p + k < e && p[k] == c) k++;
            bool ends = p > s && !space((unsigned char)p[-1]) && k >= n && (n < 3 ? k == n || k >= 3 : true);
            if (c == '_' && p + k < e && alnum((unsigned char)p[k])) ends = false;
            if (ends) return p + (k > n ? k - n : 0);
            p += k;
            continue;
        }
        p++;
    }
    return NULL;
}

static bool url_ch(unsigned char c)
{
    return c > ' ' && c != '<' && c != '>' && c != '"' && c != '`' && c != '|' && c != '\\' && c < 0x7F;
}

/* The names in colons that GitHub turns into emoji: those people use in a
 * README. One that is not here stays as it was written. */
static const struct { const char *name, *utf8; } EMOJI[] = {
    { "+1", "\xF0\x9F\x91\x8D" }, { "-1", "\xF0\x9F\x91\x8E" }, { "100", "\xF0\x9F\x92\xAF" }, { "apple", "\xF0\x9F\x8D\x8E" },
    { "art", "\xF0\x9F\x8E\xA8" }, { "beer", "\xF0\x9F\x8D\xBA" }, { "bell", "\xF0\x9F\x94\x94" }, { "book", "\xF0\x9F\x93\x96" },
    { "books", "\xF0\x9F\x93\x9A" }, { "boom", "\xF0\x9F\x92\xA5" }, { "bug", "\xF0\x9F\x90\x9B" }, { "bulb", "\xF0\x9F\x92\xA1" },
    { "calendar", "\xF0\x9F\x93\x85" }, { "camera", "\xF0\x9F\x93\xB7" }, { "clap", "\xF0\x9F\x91\x8F" },
    { "clipboard", "\xF0\x9F\x93\x8B" }, { "coffee", "\xE2\x98\x95" }, { "computer", "\xF0\x9F\x92\xBB" },
    { "construction", "\xF0\x9F\x9A\xA7" }, { "earth_americas", "\xF0\x9F\x8C\x8E" }, { "exclamation", "\xE2\x9D\x97" },
    { "eyes", "\xF0\x9F\x91\x80" }, { "fire", "\xF0\x9F\x94\xA5" }, { "floppy_disk", "\xF0\x9F\x92\xBE" }, { "gear", "\xE2\x9A\x99" },
    { "globe_with_meridians", "\xF0\x9F\x8C\x90" }, { "hammer", "\xF0\x9F\x94\xA8" }, { "heart", "\xE2\x9D\xA4" },
    { "heavy_check_mark", "\xE2\x9C\x94" }, { "hourglass", "\xE2\x8C\x9B" }, { "house", "\xF0\x9F\x8F\xA0" },
    { "information_source", "\xE2\x84\xB9" }, { "iphone", "\xF0\x9F\x93\xB1" }, { "key", "\xF0\x9F\x94\x91" },
    { "laughing", "\xF0\x9F\x98\x86" }, { "link", "\xF0\x9F\x94\x97" }, { "lock", "\xF0\x9F\x94\x92" }, { "mag", "\xF0\x9F\x94\x8D" },
    { "memo", "\xF0\x9F\x93\x9D" }, { "movie_camera", "\xF0\x9F\x8E\xA5" }, { "muscle", "\xF0\x9F\x92\xAA" },
    { "musical_note", "\xF0\x9F\x8E\xB5" }, { "ocean", "\xF0\x9F\x8C\x8A" }, { "package", "\xF0\x9F\x93\xA6" },
    { "penguin", "\xF0\x9F\x90\xA7" }, { "point_right", "\xF0\x9F\x91\x89" }, { "pray", "\xF0\x9F\x99\x8F" },
    { "question", "\xE2\x9D\x93" }, { "recycle", "\xE2\x99\xBB" }, { "robot", "\xF0\x9F\xA4\x96" }, { "rocket", "\xF0\x9F\x9A\x80" },
    { "seedling", "\xF0\x9F\x8C\xB1" }, { "shield", "\xF0\x9F\x9B\xA1" }, { "smile", "\xF0\x9F\x98\x84" }, { "smiley", "\xF0\x9F\x98\x83" },
    { "snake", "\xF0\x9F\x90\x8D" }, { "sparkles", "\xE2\x9C\xA8" }, { "speech_balloon", "\xF0\x9F\x92\xAC" }, { "star", "\xE2\xAD\x90" },
    { "star2", "\xF0\x9F\x8C\x9F" }, { "tada", "\xF0\x9F\x8E\x89" }, { "test_tube", "\xF0\x9F\xA7\xAA" },
    { "thinking", "\xF0\x9F\xA4\x94" }, { "thumbsup", "\xF0\x9F\x91\x8D" }, { "trophy", "\xF0\x9F\x8F\x86" },
    { "truck", "\xF0\x9F\x9A\x9A" }, { "video_game", "\xF0\x9F\x8E\xAE" }, { "warning", "\xE2\x9A\xA0" }, { "wave", "\xF0\x9F\x91\x8B" },
    { "white_check_mark", "\xE2\x9C\x85" }, { "wrench", "\xF0\x9F\x94\xA7" }, { "x", "\xE2\x9D\x8C" }, { "zap", "\xE2\x9A\xA1" },
};

static const char *emoji(const char *s, size_t n)
{
    for (size_t i = 0; i < sizeof EMOJI / sizeof EMOJI[0]; i++)
        if (strlen(EMOJI[i].name) == n && !memcmp(EMOJI[i].name, s, n)) return EMOJI[i].utf8;
    return NULL;
}

static void inlines(rd_t *r, const char *p, const char *e, uint8_t st, int link, int depth)
{
    const char *start = p;
    while (p < e && !r->oom) {
        unsigned char c = (unsigned char)*p;
        if (c == '\\' && p + 1 < e) {
            if (p[1] == '\n') {
                out(r, "\n", 1);
                p += 2;
                continue;
            }
            if (!alnum((unsigned char)p[1]) && !space((unsigned char)p[1])) {
                out(r, p + 1, 1);
                p += 2;
                continue;
            }
        }
        if (c == '\n') {
            /* two spaces before it break the line; alone it is a space */
            bool br = r->run.n >= 2 && r->run.p[r->run.n - 1] == ' ' && r->run.p[r->run.n - 2] == ' ';
            while (r->run.n && r->run.p[r->run.n - 1] == ' ') r->run.n--;
            p++;
            while (p < e && (*p == ' ' || *p == '\t')) p++;
            if (p < e) out(r, br ? "\n" : " ", 1);
            continue;
        }
        if (c == '`') {
            int k = 0;
            while (p + k < e && p[k] == '`') k++;
            const char *q = p + k, *lim = e - p > LOOK ? p + LOOK : e;
            const char *found = NULL;
            while (q < lim) {
                if (*q != '`') {
                    q++;
                    continue;
                }
                int m = 0;
                while (q + m < lim && q[m] == '`') m++;
                if (m == k) {
                    found = q;
                    break;
                }
                q += m;
            }
            if (!found) {
                out(r, p, (size_t)k);
                p += k;
                continue;
            }
            span_end(r, st, link, -1);
            const char *a = p + k, *b = found;
            if (b - a > 2 && *a == ' ' && b[-1] == ' ') a++, b--;
            for (; a < b; a++) out(r, *a == '\n' ? " " : a, 1);
            span_end(r, st | MDR_MONO, link, -1);
            p = found + k;
            continue;
        }
        if ((c == '*' || c == '_' || c == '~') && depth < NEST) {
            int k = 0;
            while (p + k < e && p[k] == (char)c) k++;
            int n = c == '~' ? (k == 2 ? 2 : 0) : k > 3 ? 0 : k;
            bool opens = n && p + k < e && !space((unsigned char)p[k]) &&
                         !(c == '_' && p > start && alnum((unsigned char)p[-1]));
            const char *q = opens ? closing(p + k, e, (char)c, n) : NULL;
            if (!q || q == p + k) {
                out(r, p, (size_t)k);
                p += k;
                continue;
            }
            span_end(r, st, link, -1);
            uint8_t add = c == '~' ? MDR_STRIKE : n == 1 ? MDR_ITAL : n == 2 ? MDR_BOLD : MDR_BOLD | MDR_ITAL;
            inlines(r, p + k, q, st | add, link, depth + 1);
            span_end(r, st | add, link, -1);
            p = q + n;
            continue;
        }
        if (c == '!' && p + 1 < e && p[1] == '[') {
            const char *cb = close_bracket(p + 1, e);
            const char *u = NULL;
            size_t un = 0;
            const char *after = cb ? target(cb + 1, e, &u, &un) : NULL;
            if (cb && !after) {
                const char *k = p + 2, *ke = cb, *a = cb + 1;
                if (cb + 1 < e && cb[1] == '[') {
                    const char *c2 = close_bracket(cb + 1, e);
                    if (c2 && c2 > cb + 2) k = cb + 2, ke = c2;
                    if (c2) a = c2 + 1;
                }
                u = find_def(r, k, (size_t)(ke - k));
                if (u) un = strlen(u), after = a;
            }
            if (after) {
                image(r, st, link, link_add(r, u, un), p + 2, (size_t)(cb - p - 2));
                p = after;
                continue;
            }
        }
        if (c == '[' && link < 0 && depth < NEST) {
            const char *cb = close_bracket(p, e);
            const char *u = NULL;
            size_t un = 0;
            const char *after = cb ? target(cb + 1, e, &u, &un) : NULL;
            if (cb && !after) {
                const char *k = p + 1, *ke = cb, *a = cb + 1;
                if (cb + 1 < e && cb[1] == '[') {
                    const char *c2 = close_bracket(cb + 1, e);
                    if (c2 && c2 > cb + 2) k = cb + 2, ke = c2;
                    if (c2) a = c2 + 1;
                }
                u = find_def(r, k, (size_t)(ke - k));
                if (u) un = strlen(u), after = a;
            }
            if (after) {
                span_end(r, st, link, -1);
                int l = link_add(r, u, un);
                inlines(r, p + 1, cb, l >= 0 ? st | MDR_LINK : st, l, depth + 1);
                span_end(r, l >= 0 ? st | MDR_LINK : st, l, -1);
                p = after;
                continue;
            }
        }
        if (c == '<') {
            /* <https://...> */
            if (is_word(p + 1, e, "http://") || is_word(p + 1, e, "https://")) {
                const char *q = p + 1;
                while (q < e && url_ch((unsigned char)*q)) q++;
                if (q < e && *q == '>') {
                    span_end(r, st, link, -1);
                    int l = link_add(r, p + 1, (size_t)(q - p - 1));
                    out(r, p + 1, (size_t)(q - p - 1));
                    span_end(r, st | MDR_LINK, l, -1);
                    p = q + 1;
                    continue;
                }
            }
            if (e - p >= 4 && !memcmp(p, "<!--", 4)) {
                const char *q = p + 4;
                while (q + 3 <= e && memcmp(q, "-->", 3)) q++;
                p = q + 3 <= e ? q + 3 : e;
                continue;
            }
            const char *t = tag_end(p, e);
            if (t) {
                const char *v;
                size_t vn;
                bool shut = p[1] == '/';
                if (tag_is(p, "br")) {
                    while (r->run.n && r->run.p[r->run.n - 1] == ' ') r->run.n--;
                    out(r, "\n", 1);
                } else if (tag_is(p, "img") && attr(p, t - 1, "src", &v, &vn)) {
                    const char *alt = "";
                    size_t an = 0;
                    attr(p, t - 1, "alt", &alt, &an);
                    image(r, st, link, link_add(r, v, vn), alt, an);
                } else if (!shut && link < 0 && tag_is(p, "a") && attr(p, t - 1, "href", &v, &vn) && depth < NEST) {
                    const char *q = t, *lim = e - t > LOOK ? t + LOOK : e;
                    while (q < lim && !(*q == '<' && q + 3 < lim && q[1] == '/' && tag_is(q, "a"))) q++;
                    if (q < lim) {
                        span_end(r, st, link, -1);
                        int l = link_add(r, v, vn);
                        inlines(r, t, q, l >= 0 ? st | MDR_LINK : st, l, depth + 1);
                        span_end(r, l >= 0 ? st | MDR_LINK : st, l, -1);
                        const char *q2 = tag_end(q, e);
                        p = q2 ? q2 : q + 1;
                        continue;
                    }
                } else if (tag_is(p, "b") || tag_is(p, "strong") || tag_is(p, "summary")) {
                    span_end(r, st, link, -1);
                    st = shut ? st & ~MDR_BOLD : st | MDR_BOLD;
                } else if (tag_is(p, "i") || tag_is(p, "em")) {
                    span_end(r, st, link, -1);
                    st = shut ? st & ~MDR_ITAL : st | MDR_ITAL;
                } else if (tag_is(p, "code") || tag_is(p, "kbd") || tag_is(p, "samp") || tag_is(p, "tt")) {
                    span_end(r, st, link, -1);
                    st = shut ? st & ~MDR_MONO : st | MDR_MONO;
                } else if (tag_is(p, "del") || tag_is(p, "s")) {
                    span_end(r, st, link, -1);
                    st = shut ? st & ~MDR_STRIKE : st | MDR_STRIKE;
                } else if ((tag_is(p, "td") || tag_is(p, "th")) && shut) {
                    out(r, "  ", 2);
                } else if (tag_is(p, "tr") && shut) {
                    out(r, "\n", 1);
                }
                p = t;
                continue;
            }
        }
        if (c == '&') {
            char o[4];
            size_t on = 0, took = entity(p, e, o, &on);
            if (took) {
                out(r, o, on);
                p += took;
                continue;
            }
        }
        if (c == ':') {
            const char *t;
            size_t took = shortcode(p, e, &t);
            if (took) {
                out(r, t, strlen(t));
                p += took;
                continue;
            }
        }
        bool fresh = p == start || !alnum((unsigned char)p[-1]);
        if (c == 'h' && link < 0 && fresh && (is_word(p, e, "https://") || is_word(p, e, "http://"))) {
            const char *q = p;
            int par = 0;
            while (q < e && url_ch((unsigned char)*q)) {
                if (*q == '(') par++;
                if (*q == ')' && par-- == 0) break;
                if (*q == '*' || *q == '[' || *q == ']') break;
                q++;
            }
            while (q > p && strchr(".,;:!?'_", q[-1])) q--;
            if (q - p > 9) {
                span_end(r, st, link, -1);
                int l = link_add(r, p, (size_t)(q - p));
                out(r, p, (size_t)(q - p));
                span_end(r, l >= 0 ? st | MDR_LINK : st, l, -1);
                p = q;
                continue;
            }
        }
        if (r->github && c == ':' && fresh && !(st & MDR_MONO)) {
            const char *q = p + 1;
            while (q < e && q - p < 24 && *q != ':' && *q > ' ') q++;
            const char *u = q < e && *q == ':' ? emoji(p + 1, (size_t)(q - p - 1)) : NULL;
            if (u) {
                out(r, u, strlen(u));
                p = q + 1;
                continue;
            }
        }
        if (r->github && link < 0 && fresh && !(st & MDR_MONO) && (c == '#' || c == '@') &&
            !(p > start && (p[-1] == '/' || p[-1] == '&'))) {
            const char *q = p + 1;
            if (c == '#') while (q < e && *q >= '0' && *q <= '9') q++;
            else while (q < e && ((*q >= 'a' && *q <= 'z') || (*q >= 'A' && *q <= 'Z') || (*q >= '0' && *q <= '9') || *q == '-')) q++;
            size_t n = (size_t)(q - p);
            if (n > 1 && n < (c == '#' ? 10 : 41) && (q == e || !alnum((unsigned char)*q)) && !(q < e && *q == '_')) {
                char u[56] = "gh:";
                memcpy(u + 3, p, n);
                span_end(r, st, link, -1);
                int l = link_add(r, u, n + 3);
                out(r, p, n);
                span_end(r, l >= 0 ? st | MDR_LINK : st, l, -1);
                p = q;
                continue;
            }
        }
        out(r, p, 1);
        p++;
    }
    span_end(r, st, link, -1);
}

static mdr_text_t text_of(rd_t *r, const char *s, size_t n, uint8_t st)
{
    mdr_text_t t = { NULL, 0 };
    r->nsp = 0;
    r->run.n = 0;
    while (n && space((unsigned char)*s)) s++, n--;
    while (n && space((unsigned char)s[n - 1])) n--;
    inlines(r, s, s + n, st, -1, 0);
    /* the space at the ends of what is left after the tags */
    while (r->nsp && !(r->sp[0].style & MDR_IMAGE)) {
        mdr_span_t *a = &r->sp[0];
        while (a->len && space((unsigned char)*a->text)) a->text++, a->len--;
        if (a->len) break;
        memmove(r->sp, r->sp + 1, (size_t)(--r->nsp) * sizeof *r->sp);
    }
    while (r->nsp && !(r->sp[r->nsp - 1].style & MDR_IMAGE)) {
        mdr_span_t *z = &r->sp[r->nsp - 1];
        while (z->len && space((unsigned char)z->text[z->len - 1])) ((char *)z->text)[--z->len] = '\0';
        if (z->len) break;
        r->nsp--;
    }
    if (!r->nsp) return t;
    t.sp = get(r->d, (size_t)r->nsp * sizeof *t.sp);
    if (!t.sp) return t;
    memcpy(t.sp, r->sp, (size_t)r->nsp * sizeof *t.sp);
    t.n = r->nsp;
    return t;
}

/* ---- the blocks ------------------------------------------------------------------------------------ */

static mdr_block_t *block(rd_t *r, int type)
{
    mdr_doc_t *d = r->d;
    if (d->n >= MDR_BLOCK_MAX) {
        d->cut = true;
        return NULL;
    }
    if (d->n == d->cap) {
        int c = d->cap ? d->cap * 2 : 64;
        mdr_block_t *b = get(d, (size_t)c * sizeof *b);     /* the old ones stay in the arena: twice at most */
        if (!b) {
            r->oom = true;
            return NULL;
        }
        if (d->n) memcpy(b, d->b, (size_t)d->n * sizeof *b);
        d->b = b;
        d->cap = c;
    }
    mdr_block_t *b = &d->b[d->n++];
    memset(b, 0, sizeof *b);
    b->type = (uint8_t)type;
    b->quote = (uint8_t)(r->quote > 8 ? 8 : r->quote);
    b->depth = (uint8_t)r->nlist;
    b->task = -1;
    b->number = -1;
    b->center = r->center || (r->divs & 1);
    return b;
}

static void flush(rd_t *r)
{
    if (r->ptype < 0) return;
    int type = r->ptype;
    r->ptype = -1;
    mdr_text_t t = text_of(r, r->para.p ? r->para.p : "", r->para.n, 0);
    r->para.n = 0;
    int level = r->plevel;
    r->plevel = 0;
    if (!t.n && type != MDR_LI) return;
    mdr_block_t *b = block(r, level && type == MDR_P ? MDR_H : type);
    if (!b) return;
    b->t = t;
    b->level = (uint8_t)level;
    if (type == MDR_LI) {
        b->number = r->pnumber;
        b->task = r->ptask;
    }
    b->depth = (uint8_t)r->pdepth;
}

static void para_open(rd_t *r, int type)
{
    flush(r);
    r->ptype = type;
    r->para.n = 0;
    r->pdepth = r->nlist;
    r->pnumber = -1;
    r->ptask = -1;
    r->plevel = 0;
}

static void para_add(rd_t *r, const char *s, size_t n)
{
    if (r->para.n + n > PARA_MAX) {             /* no person wrote this: in pieces */
        int depth = r->pdepth;
        flush(r);
        para_open(r, MDR_P);
        r->pdepth = depth;
        if (n > PARA_MAX) {
            n = PARA_MAX;
            while (n && ((unsigned char)s[n] & 0xC0) == 0x80) n--;
            r->d->cut = true;
        }
    }
    if (r->para.n) str_put(&r->para, "\n", 1);
    if (!str_put(&r->para, s, n)) r->oom = true;
}

static bool is_hr(const char *p, const char *e)
{
    char c = 0;
    int n = 0;
    for (; p < e; p++) {
        if (*p == ' ' || *p == '\t') continue;
        if (*p != '-' && *p != '*' && *p != '_') return false;
        if (c && *p != c) return false;
        c = *p;
        n++;
    }
    return n >= 3;
}

/* A list's mark at p: how long it is with its space, 0 none */
static int marker(const char *p, const char *e, bool *ordered, int *number)
{
    if (p >= e) return 0;
    if (*p == '-' || *p == '*' || *p == '+') {
        if (p + 1 < e && p[1] != ' ' && p[1] != '\t') return 0;
        *ordered = false;
        *number = -1;
        return p + 1 < e ? 2 : 1;
    }
    int k = 0, v = 0;
    while (p + k < e && k < 9 && p[k] >= '0' && p[k] <= '9') v = v * 10 + p[k++] - '0';
    if (!k || p + k >= e || (p[k] != '.' && p[k] != ')')) return 0;
    k++;
    if (p + k < e && p[k] != ' ' && p[k] != '\t') return 0;
    *ordered = true;
    *number = v;
    return p + k < e ? k + 1 : k;
}

/* | :--- | :---: | ---: | : how many columns, 0 when it is not one */
static int table_rule(const char *p, const char *e, char *align)
{
    int n = 0;
    bool pipe = false;
    while (p < e && space((unsigned char)*p)) p++;
    if (p < e && *p == '|') p++, pipe = true;
    while (p < e) {
        while (p < e && space((unsigned char)*p)) p++;
        if (p >= e) break;
        bool l = *p == ':', rr = false;
        if (l) p++;
        int k = 0;
        while (p < e && *p == '-') p++, k++;
        if (!k) return 0;
        if (p < e && *p == ':') p++, rr = true;
        while (p < e && space((unsigned char)*p)) p++;
        if (p < e) {
            if (*p != '|') return 0;
            p++;
            pipe = true;
        }
        if (n < MDR_COL_MAX) align[n] = l && rr ? 'c' : rr ? 'r' : 'l';
        n++;
    }
    return pipe ? (n > MDR_COL_MAX ? MDR_COL_MAX : n) : 0;
}

/* The cells of a row into c[0..cols) */
static void row(rd_t *r, const char *p, const char *e, mdr_text_t *c, int cols, bool head)
{
    while (p < e && space((unsigned char)*p)) p++;
    while (e > p && space((unsigned char)e[-1])) e--;
    if (p < e && *p == '|') p++;
    for (int i = 0; i < cols && p <= e; i++) {
        const char *q = p;
        bool code = false;
        while (q < e && (*q != '|' || code)) {
            if (*q == '`' && memchr(q + 1, '`', (size_t)(e - q - 1)) != NULL) code = !code;
            else if (*q == '`') code = false;
            if (*q == '\\' && q + 1 < e) q++;
            q++;
        }
        c[i] = text_of(r, p, (size_t)(q - p), head ? MDR_BOLD : 0);
        p = q + 1;
    }
}

static const char *eol(const char *p, const char *e)
{
    const char *n = memchr(p, '\n', (size_t)(e - p));
    return n ? n : e;
}

/* The line at p without its '>' marks and without 'indent' columns */
static const char *unwrap(const char *p, const char *e, int quote, int indent)
{
    for (int i = 0; i < quote; i++) {
        const char *q = p;
        while (q < e && *q == ' ') q++;
        if (q >= e || *q != '>') break;
        p = q + 1;
        if (p < e && *p == ' ') p++;
    }
    int col = 0;
    while (p < e && col < indent && (*p == ' ' || *p == '\t')) {
        col += *p == '\t' ? 4 - col % 4 : 1;
        p++;
    }
    return p;
}

/* [name]: address "title" - noted, and not shown */
static bool definition(const char *p, const char *e, const char **k, size_t *kn, const char **u, size_t *un)
{
    if (p >= e || *p != '[') return false;
    const char *c = p + 1;
    while (c < e && *c != ']' && c - p < 300) c++;
    if (c + 1 >= e || *c != ']' || c[1] != ':' || c == p + 1 || p[1] == '^') return false;
    *k = p + 1;
    *kn = (size_t)(c - p - 1);
    c += 2;
    while (c < e && space((unsigned char)*c)) c++;
    const char *s = c;
    while (c < e && !space((unsigned char)*c)) c++;
    *u = s;
    *un = (size_t)(c - s);
    return *un > 0;
}

static void definitions(rd_t *r)
{
    int cap = 0;
    bool fence = false;
    for (const char *p = r->s; p < r->end;) {
        const char *e = eol(p, r->end);
        const char *t = p;
        while (t < e && *t == ' ') t++;
        if (e - t >= 3 && (!memcmp(t, "```", 3) || !memcmp(t, "~~~", 3))) fence = !fence;
        const char *k, *u;
        size_t kn, un;
        if (!fence && t - p < 4 && r->ndef < 500 && definition(t, e, &k, &kn, &u, &un)) {
            if (r->ndef == cap) {
                int c = cap ? cap * 2 : 32;
                def_t *d = get(r->d, (size_t)c * sizeof *d);
                if (!d) return;
                if (cap) memcpy(d, r->def, (size_t)cap * sizeof *d);
                r->def = d;
                cap = c;
            }
            char *a = get(r->d, kn + 1), *b = get(r->d, un + 1);
            if (!a || !b) return;
            memcpy(a, k, kn);
            memcpy(b, u, un);
            r->def[r->ndef].name = a;
            r->def[r->ndef++].url = b;
        }
        p = e + 1;
    }
}

/* A code block: from the line after p. The text goes in one piece. */
static const char *fence(rd_t *r, const char *line, const char *p, const char *e, int indent)
{
    char c = *p;
    int n = 0;
    while (p + n < e && p[n] == c) n++;
    const char *info = p + n;
    while (info < e && space((unsigned char)*info)) info++;
    flush(r);
    mdr_block_t *b = block(r, MDR_CODE);
    if (b) {
        size_t k = 0;
        while (info + k < e && k + 1 < sizeof b->lang && !space((unsigned char)info[k]) && info[k] != ',' && info[k] != '{') {
            b->lang[k] = info[k];
            k++;
        }
        b->lang[k] = '\0';
    }
    str_t s = { 0 };
    const char *q = eol(line, r->end);
    q = q < r->end ? q + 1 : q;
    while (q < r->end) {
        const char *le = eol(q, r->end);
        const char *t = unwrap(q, le, r->quote, indent);
        const char *m = t;
        while (m < le && *m == ' ') m++;
        int k = 0;
        while (m + k < le && m[k] == c) k++;
        const char *rest = m + k;
        while (rest < le && space((unsigned char)*rest)) rest++;
        q = le < r->end ? le + 1 : le;
        if (k >= n && rest == le) break;
        const char *te = le > t && le[-1] == '\r' ? le - 1 : le;
        if (!str_put(&s, t, (size_t)(te - t)) || !str_put(&s, "\n", 1)) {
            r->oom = true;
            break;
        }
    }
    if (b) {
        while (s.n && s.p[s.n - 1] == '\n') s.n--;
        char *t = get(r->d, s.n + 1);
        if (t) {
            if (s.n) memcpy(t, s.p, s.n);
            b->code = t;
            b->code_len = (uint32_t)s.n;
        } else {
            b->code = "";
        }
    }
    mem_free(s.p);
    return q;
}

static const char *table(rd_t *r, const char *line, const char *p, const char *e, int cols, const char *align)
{
    flush(r);
    /* the rows: up to a blank line or one without a bar */
    const char *q = eol(eol(line, r->end) + 1, r->end);
    int rows = 1;
    for (const char *t = q; t < r->end && rows < 500; rows++) {
        const char *s = t + 1;
        if (s >= r->end) break;
        const char *te = eol(s, r->end);
        const char *u = unwrap(s, te, r->quote, 0);
        while (u < te && space((unsigned char)*u)) u++;
        if (u == te || !memchr(u, '|', (size_t)(te - u))) break;
        t = te;
    }
    mdr_block_t *b = block(r, MDR_TABLE);
    mdr_text_t *c = get(r->d, (size_t)rows * (size_t)cols * sizeof *c);
    if (!b || !c) return q < r->end ? q + 1 : q;
    b->cols = (uint8_t)cols;
    b->rows = (uint16_t)rows;
    b->cell = c;
    memcpy(b->align, align, (size_t)cols);
    row(r, p, e, c, cols, true);
    const char *t = q;
    for (int i = 1; i < rows; i++) {
        const char *s = t + 1;
        t = eol(s, r->end);
        row(r, unwrap(s, t, r->quote, 0), t, c + i * cols, cols, false);
    }
    return t < r->end ? t + 1 : t;
}

static const char *const BLOCKS[] = { "p", "div", "h1", "h2", "h3", "h4", "h5", "h6", "table", "tr", "tbody",
                                      "thead", "details", "summary", "ul", "ol", "li", "center", "picture",
                                      "source", "hr", "blockquote", "section", "header", "footer" };

static bool is_block(const char *tag)
{
    for (size_t i = 0; i < sizeof BLOCKS / sizeof BLOCKS[0]; i++) if (tag_is(tag, BLOCKS[i])) return true;
    return false;
}

/* A block's tag [s, te) and what it does to the centring */
static void centring(rd_t *r, const char *s, const char *te)
{
    const char *v;
    size_t vn;
    bool shut = s[1] == '/', c = tag_is(s, "center");
    if (c || tag_is(s, "div")) {
        if (shut) {
            if (r->ndiv) r->ndiv--, r->divs >>= 1;
            r->center = false;
            return;
        }
        /* one inside another is centred with it unless it says where it goes */
        bool said = attr(s, te - 1, "align", &v, &vn);
        r->divs = r->divs << 1 | (c || (said ? vn == 6 && is_word(v, v + vn, "center") : (r->divs & 1) != 0));
        if (r->ndiv < 32) r->ndiv++;
        return;
    }
    if (tag_is(s, "source") || tag_is(s, "picture") || tag_is(s, "hr")) return;
    if (shut) {
        r->center = false;
    } else if (attr(s, te - 1, "align", &v, &vn)) {
        r->center = vn == 6 && is_word(v, v + vn, "center");
        r->center_p = tag_is(s, "p");
    } else if (tag_is(s, "p")) {
        r->center = false;
    }
}

/* Where a line [a, z) ends without the closing tags of blocks at its end:
 * 'z' when it has none */
static const char *closes(const char *a, const char *z)
{
    const char *cut = z;
    for (;;) {
        while (z > a && space((unsigned char)z[-1])) z--;
        if (z == a || z[-1] != '>') return cut;
        const char *q = z - 1;
        while (q > a && *q != '<') q--;
        if (*q != '<' || q[1] != '/' || !is_block(q)) return cut;
        cut = z = q;
    }
}

/* After closes(): the block ends with the line, and those tags do their part */
static void close_all(rd_t *r, const char *q, const char *e)
{
    flush(r);
    for (; q < e; q++) if (*q == '<') centring(r, q, e);
}

static void lines(rd_t *r)
{
    const char *p = r->s;
    bool blank = true;
    while (p < r->end && !r->oom && !r->d->cut) {
        const char *line = p, *e = eol(p, r->end);
        const char *next = e < r->end ? e + 1 : e;
        if (e > p && e[-1] == '\r') e--;

        /* the quotes it is in */
        int quote = 0;
        const char *t = p;
        while (quote < 8) {
            const char *q = t;
            int sp = 0;
            while (q < e && *q == ' ' && sp < 4) q++, sp++;
            if (q >= e || *q != '>' || sp > 3) break;
            quote++;
            t = q + 1;
            if (t < e && *t == ' ') t++;
        }
        int ind = 0;
        const char *s = t;
        while (s < e && (*s == ' ' || *s == '\t')) {
            ind += *s == '\t' ? 4 - ind % 4 : 1;
            s++;
        }
        if (s == e) {                               /* a blank line */
            flush(r);
            if (quote != r->quote) {
                r->quote = quote;
                r->nlist = 0;
            }
            blank = true;
            p = next;
            continue;
        }
        /* Markdown after a blank line is a new block: the <p> does not reach it */
        if (blank && r->center && r->center_p && *s != '<') r->center = false;
        bool ordered = false;
        int number = -1;
        int mk = is_hr(s, e) ? 0 : marker(s, e, &ordered, &number);
        bool starts = mk || *s == '#' || is_hr(s, e) || (e - s >= 3 && (!memcmp(s, "```", 3) || !memcmp(s, "~~~", 3)));
        if (quote != r->quote) {
            /* a line that goes on with a quoted paragraph may leave the mark out */
            if (quote < r->quote && r->ptype >= 0 && !blank && !starts) {
                para_add(r, s, (size_t)(e - s));
                p = next;
                continue;
            }
            flush(r);
            r->quote = quote;
            r->nlist = 0;
        }
        /* the lists it is still in */
        if (r->nlist && !(r->ptype >= 0 && !blank && !starts)) {
            while (r->nlist && ind < r->list[r->nlist - 1].content) {
                if (mk && ind >= r->list[r->nlist - 1].indent && r->nlist && ind < r->list[r->nlist - 1].content) {
                    break;                          /* a brother of the last item */
                }
                r->nlist--;
            }
        }
        int base = r->nlist && !(mk && ind < r->list[r->nlist - 1].content) ? r->list[r->nlist - 1].content : 0;
        bool para = r->ptype >= 0 && !blank;
        blank = false;

        if (!para && ind - base >= 4 && !mk) {      /* code by its indent */
            str_t c = { 0 };
            const char *q = line;
            const char *last = line;
            while (q < r->end) {
                const char *le = eol(q, r->end);
                const char *u = unwrap(q, le, r->quote, 0);
                int k = 0;
                const char *v = u;
                while (v < le && (*v == ' ' || *v == '\t')) k += *v == '\t' ? 4 - k % 4 : 1, v++;
                bool empty = v == le || (*v == '\r' && v + 1 == le);
                if (!empty && k < base + 4) break;
                u = unwrap(q, le, r->quote, base + 4);
                size_t n = (size_t)(le - u);
                if (n && u[n - 1] == '\r') n--;
                if (!str_put(&c, u, empty ? 0 : n) || !str_put(&c, "\n", 1)) break;
                q = le < r->end ? le + 1 : le;
                last = q;
                if (le == r->end) break;
            }
            mdr_block_t *b = block(r, MDR_CODE);
            while (c.n && c.p[c.n - 1] == '\n') c.n--;
            char *txt = b ? get(r->d, c.n + 1) : NULL;
            if (txt) {
                if (c.n) memcpy(txt, c.p, c.n);
                b->code_len = (uint32_t)c.n;
            }
            if (b) b->code = txt ? txt : "";
            mem_free(c.p);
            p = last > line ? last : next;
            blank = true;
            continue;
        }
        if (e - s >= 3 && (!memcmp(s, "```", 3) || !memcmp(s, "~~~", 3))) {
            const char *q = s;
            while (q < e && *q == *s) q++;
            if (*s == '~' || !memchr(q, '`', (size_t)(e - q))) {     /* ```x``` is code in a line */
                p = fence(r, line, s, e, ind);
                blank = true;
                continue;
            }
        }
        if (*s == '#') {
            int k = 0;
            while (s + k < e && s[k] == '#') k++;
            if (k <= 6 && (s + k == e || s[k] == ' ' || s[k] == '\t')) {
                flush(r);
                const char *a = s + k, *z = e;
                while (z > a && space((unsigned char)z[-1])) z--;
                const char *h = z;
                while (h > a && h[-1] == '#') h--;
                if (h == a || space((unsigned char)h[-1])) z = h;
                mdr_text_t txt = text_of(r, a, (size_t)(z - a), 0);
                mdr_block_t *b = txt.n ? block(r, MDR_H) : NULL;
                if (b) {
                    b->t = txt;
                    b->level = (uint8_t)k;
                }
                p = next;
                blank = true;
                continue;
            }
        }
        /* a line of === or --- under a paragraph makes it a heading */
        if (para && r->ptype == MDR_P && (*s == '=' || *s == '-')) {
            const char *q = s;
            while (q < e && *q == *s) q++;
            while (q < e && space((unsigned char)*q)) q++;
            if (q == e && (e - s >= 2 || *s == '=')) {
                r->plevel = *s == '=' ? 1 : 2;
                flush(r);
                p = next;
                blank = true;
                continue;
            }
        }
        if (is_hr(s, e)) {
            flush(r);
            block(r, MDR_HR);
            p = next;
            blank = true;
            continue;
        }
        if (mk && !(para && r->ptype == MDR_P && ordered && number != 1 && !r->nlist)) {
            flush(r);
            while (r->nlist && ind < r->list[r->nlist - 1].indent) r->nlist--;
            if (r->nlist && ind < r->list[r->nlist - 1].content) r->nlist--;
            const char *a = s + mk;
            int pad = 0;
            while (a + pad < e && a[pad] == ' ' && pad < 4) pad++;
            if (pad == 4) pad = 0;                  /* the item starts with code */
            if (r->nlist < LISTS) {
                r->list[r->nlist].indent = ind;
                r->list[r->nlist].content = ind + mk + pad;
                r->list[r->nlist].ordered = ordered;
                r->nlist++;
            }
            para_open(r, MDR_LI);
            r->pnumber = number;
            a += pad;
            if (e - a >= 4 && a[0] == '[' && a[2] == ']' && a[3] == ' ' && (a[1] == ' ' || a[1] == 'x' || a[1] == 'X')) {
                r->ptask = a[1] == ' ' ? 0 : 1;
                a += 4;
            }
            /* a heading or a fence as the item: the item's own text */
            while (a < e && *a == '#') a++;
            if (e - a >= 3 && !memcmp(a, "```", 3)) {
                r->para.n = 0;
                p = fence(r, line, a, e, ind + mk + pad);
                blank = true;
                continue;
            }
            para_add(r, a, (size_t)(e - a));
            p = next;
            continue;
        }
        /* a table: a row with bars and a rule under it */
        if (!para && memchr(s, '|', (size_t)(e - s)) && next < r->end) {
            const char *ne = eol(next, r->end);
            char al[MDR_COL_MAX];
            const char *n2 = unwrap(next, ne, quote, 0);
            int cols = table_rule(n2, ne > n2 && ne[-1] == '\r' ? ne - 1 : ne, al);
            if (cols) {
                p = table(r, line, s, e, cols, al);
                blank = true;
                continue;
            }
        }
        const char *k, *u;
        size_t kn, un;
        if (!para && definition(s, e, &k, &kn, &u, &un)) {
            p = next;
            blank = true;
            continue;
        }
        if (*s == '<') {
            if (e - s >= 4 && !memcmp(s, "<!--", 4)) {      /* a comment, over lines too */
                const char *q = s + 4;
                while (q + 3 <= r->end && memcmp(q, "-->", 3)) q++;
                q = q + 3 <= r->end ? q + 3 : r->end;
                if (!para) {
                    p = q;
                    while (p < r->end && (*p == ' ' || *p == '\r')) p++;
                    if (p < r->end && *p == '\n') p++;
                    blank = true;
                    continue;
                }
            }
            const char *te = tag_end(s, e);
            if (te) {
                if (is_block(s)) {
                    bool shut = s[1] == '/';
                    int h = (s[1] == 'h' || s[1] == 'H') && s[2] >= '1' && s[2] <= '6' ? s[2] - '0' : 0;
                    flush(r);
                    centring(r, s, te);
                    if (tag_is(s, "hr")) block(r, MDR_HR);
                    if (tag_is(s, "li") && !shut) {
                        r->nlist = 1;
                        r->list[0].indent = 0;
                        r->list[0].content = 0;
                        para_open(r, MDR_LI);
                    } else {
                        if (shut) r->nlist = 0;
                        para_open(r, MDR_P);
                        r->plevel = h;
                    }
                    /* what follows on the line, with a closing tag at its end left out */
                    const char *z = closes(te, e);
                    bool ends = z < e;
                    bool bold = tag_is(s, "summary") && !shut;
                    if (bold) str_put(&r->para, "<b>", 3);
                    if (z > te) para_add(r, te, (size_t)(z - te));
                    if (bold && ends) str_put(&r->para, "</b>", 4);
                    if (ends) close_all(r, z, e);
                    if (tag_is(s, "li")) r->nlist = 0;
                    p = next;
                    continue;
                }
            }
        }
        if (r->ptype < 0) para_open(r, MDR_P);
        /* the </p> of a text of several lines comes at the end of the last one */
        const char *z = closes(s, e);
        if (z > s) para_add(r, s, (size_t)(z - s));
        if (z < e) close_all(r, z, e);
        p = next;
    }
    flush(r);
}

mdr_doc_t *mdr_read(const char *text, size_t n, bool github)
{
    mdr_doc_t *d = mem_get(sizeof *d);
    if (!d) return NULL;
    memset(d, 0, sizeof *d);
    if (n > MDR_IN_MAX) {
        n = MDR_IN_MAX;
        while (n && ((unsigned char)text[n] & 0xC0) == 0x80) n--;
    }
    rd_t r = { .d = d, .github = github, .ptype = -1 };
    r.s = text;
    r.end = text + n;
    if (n >= 3 && !memcmp(text, "\xEF\xBB\xBF", 3)) r.s += 3;
    definitions(&r);
    lines(&r);
    if (n == MDR_IN_MAX) d->cut = true;
    mem_free(r.para.p);
    mem_free(r.run.p);
    mem_free(r.sp);
    if (r.oom && !d->n) {
        mdr_free(d);
        return NULL;
    }
    if (r.oom) d->cut = true;
    return d;
}

void mdr_free(mdr_doc_t *d)
{
    if (!d) return;
    chunk_t *c = d->arena;
    while (c) {
        chunk_t *n = c->next;
        mem_free(c);
        c = n;
    }
    mem_free(d);
}
