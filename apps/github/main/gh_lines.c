/*
 * P4OS - GitHub client: a text by lines - a file, a diff, a job's log -
 * for the view that draws only the ones on the screen (gh_view.c).
 */
#include "gh.h"

static gh_line_t *add(gh_lines_t *l, uint32_t off, uint32_t len)
{
    if (l->n >= GH_LINES_MAX) {
        l->cut = true;
        return NULL;
    }
    if (l->n == l->cap) {
        int c = l->cap ? l->cap * 2 : 256;
        gh_line_t *p = gh_realloc(l->ln, (size_t)c * sizeof *p);
        if (!p) {
            l->cut = true;
            return NULL;
        }
        l->ln = p;
        l->cap = c;
    }
    gh_line_t *x = &l->ln[l->n++];
    memset(x, 0, sizeof *x);
    x->off = off;
    x->len = len;
    return x;
}

/* the columns a line takes: letters, a tab to the next multiple of four */
static int columns(const char *s, uint32_t n)
{
    int c = 0;
    for (uint32_t i = 0; i < n && c < GH_COLS_MAX; i++) {
        if (s[i] == '\t') c += 4 - c % 4;
        else if (((unsigned char)s[i] & 0xC0) != 0x80) c++;
    }
    return c;
}

static gh_lines_t *start(char *text, size_t n)
{
    if (!text) return NULL;
    gh_lines_t *l = gh_alloc(sizeof *l);
    if (!l) {
        gh_free(text);
        return NULL;
    }
    l->text = text;
    l->len = n > 0xFFFFFFF0u ? 0xFFFFFFF0u : n;
    return l;
}

static void measure(gh_lines_t *l)
{
    for (int i = 0; i < l->n; i++) {
        int c = columns(l->text + l->ln[i].off, l->ln[i].len);
        if (c > l->cols) l->cols = c;
    }
}

/* the next line from *pos: its length without the line break */
static bool next_line(const gh_lines_t *l, size_t *pos, uint32_t *off, uint32_t *len)
{
    if (*pos >= l->len) return false;
    const char *s = l->text + *pos;
    const char *nl = memchr(s, '\n', l->len - *pos);
    size_t k = nl ? (size_t)(nl - s) : l->len - *pos;
    *off = (uint32_t)*pos;
    *pos += k + (nl ? 1 : 0);
    if (k && s[k - 1] == '\r') k--;
    *len = (uint32_t)k;
    return true;
}

gh_lines_t *gh_lines_code(char *text, size_t n, const char *filename)
{
    gh_lines_t *l = start(text, n);
    if (!l) return NULL;
    l->lang = gh_hl_lang(filename);
    size_t pos = 0;
    uint32_t off, len;
    uint8_t st = 0;
    while (next_line(l, &pos, &off, &len)) {
        gh_line_t *x = add(l, off, len);
        if (!x) break;
        x->a = l->n;
        x->st = st;
        st = gh_hl_line(l->lang, st, l->text + off, len, NULL, 0, NULL);
    }
    measure(l);
    return l;
}

static int number(const char **p, const char *end)
{
    int v = 0;
    while (*p < end && **p >= '0' && **p <= '9') {
        if (v < 100000000) v = v * 10 + **p - '0';
        (*p)++;
    }
    return v;
}

gh_lines_t *gh_lines_diff(char *patch, size_t n, const char *filename)
{
    gh_lines_t *l = start(patch, n);
    if (!l) return NULL;
    l->lang = gh_hl_lang(filename);
    size_t pos = 0;
    uint32_t off, len;
    int a = 0, b = 0;
    uint8_t sa = 0, sb = 0;     /* the state of each side */
    while (next_line(l, &pos, &off, &len)) {
        const char *s = l->text + off, *end = s + len;
        if (len >= 2 && s[0] == '@' && s[1] == '@') {       /* @@ -12,7 +12,9 @@ where */
            const char *p = s + 2;
            while (p < end && *p != '-') p++;
            if (p < end) p++;
            a = number(&p, end);
            while (p < end && *p != '+') p++;
            if (p < end) p++;
            b = number(&p, end);
            sa = sb = 0;
            gh_line_t *x = add(l, off, len);
            if (!x) break;
            x->type = GH_LN_HUNK;
            continue;
        }
        char c = len ? s[0] : ' ';
        if (c == '\\') {                                    /* \ No newline at end of file */
            gh_line_t *x = add(l, off, len);
            if (!x) break;
            x->type = GH_LN_NOTE;
            continue;
        }
        uint32_t skip = len ? 1 : 0;
        gh_line_t *x = add(l, off + skip, len - skip);
        if (!x) break;
        const char *t = l->text + x->off;
        if (c == '+') {
            x->type = GH_LN_ADD;
            x->b = b++;
            x->st = sb;
            sb = gh_hl_line(l->lang, sb, t, x->len, NULL, 0, NULL);
        } else if (c == '-') {
            x->type = GH_LN_DEL;
            x->a = a++;
            x->st = sa;
            sa = gh_hl_line(l->lang, sa, t, x->len, NULL, 0, NULL);
        } else {
            x->a = a++;
            x->b = b++;
            x->st = sb;
            sa = sb = gh_hl_line(l->lang, sb, t, x->len, NULL, 0, NULL);
        }
    }
    measure(l);
    return l;
}

/* ESC [ ... m and the like, taken out in place */
static uint32_t strip_ansi(char *s, uint32_t n)
{
    uint32_t w = 0;
    for (uint32_t r = 0; r < n;) {
        if (s[r] == 0x1B && r + 1 < n && s[r + 1] == '[') {
            r += 2;
            while (r < n && !((unsigned char)s[r] >= 0x40 && (unsigned char)s[r] <= 0x7E)) r++;
            if (r < n) r++;
            continue;
        }
        s[w++] = s[r++];
    }
    return w;
}

gh_lines_t *gh_lines_log(char *text, size_t n, uint32_t from, uint32_t to)
{
    gh_lines_t *l = start(text, n);
    if (!l) return NULL;
    size_t pos = 0;
    uint32_t off, len, t = 0;
    while (next_line(l, &pos, &off, &len)) {
        char *s = l->text + off;
        if (len >= 3 && !memcmp(s, "\xEF\xBB\xBF", 3)) {
            s += 3;
            off += 3;
            len -= 3;
        }
        /* 2026-12-22T14:03:00.1234567Z what the step said */
        uint32_t w = 0;
        while (w < len && w < 40 && s[w] != ' ') w++;
        if (w >= 20 && s[w - 1] == 'Z') {
            char stamp[24];
            gh_ncopy(stamp, sizeof stamp, s, 19);
            uint32_t v = gh_time_parse(stamp);
            if (v) {
                t = v;
                uint32_t skip = w < len ? w + 1 : w;
                s += skip;
                off += skip;
                len -= skip;
            }
        }
        /* the clock of a line cut to seconds, against a step's, also in seconds */
        if ((from && t && t < from) || (to && t && t > to)) continue;
        len = strip_ansi(s, len);
        uint8_t type = GH_LN_TEXT;
        static const struct { const char *w; uint8_t type; } M[] = {
            { "##[error]", GH_LN_ERR },     { "##[warning]", GH_LN_WARN }, { "##[group]", GH_LN_GROUP },
            { "##[section]", GH_LN_GROUP }, { "##[command]", GH_LN_HUNK }, { "##[notice]", GH_LN_NOTE },
            { "##[debug]", GH_LN_NOTE },    { "::error::", GH_LN_ERR },    { "[command]", GH_LN_HUNK },
        };
        if (len >= 14 && !memcmp(s, "##[endgroup]", 12)) len = 12;
        if (len == 12 && !memcmp(s, "##[endgroup]", 12)) continue;
        for (size_t i = 0; i < sizeof M / sizeof M[0]; i++) {
            size_t k = strlen(M[i].w);
            if (len >= k && !memcmp(s, M[i].w, k)) {
                type = M[i].type;
                off += (uint32_t)k;
                len -= (uint32_t)k;
                break;
            }
        }
        gh_line_t *x = add(l, off, len);
        if (!x) {
            if (!l->ln) break;
            /* full: what matters of a log is its end */
            memmove(l->ln, l->ln + GH_LINES_MAX / 4, (size_t)(l->n - GH_LINES_MAX / 4) * sizeof *l->ln);
            l->n -= GH_LINES_MAX / 4;
            x = add(l, off, len);
            if (!x) break;
        }
        x->type = type;
    }
    for (int i = 0; i < l->n; i++) l->ln[i].a = i + 1;
    measure(l);
    return l;
}

void gh_lines_free(gh_lines_t *l)
{
    if (!l) return;
    gh_free(l->text);
    gh_free(l->ln);
    gh_free(l);
}

int gh_lines_find(const gh_lines_t *l, int from, int type)
{
    for (int i = from < 0 ? 0 : from; l && i < l->n; i++) if (l->ln[i].type == type) return i;
    return -1;
}
