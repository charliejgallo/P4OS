/*
 * P4OS - GitHub client: colours for code (gh.h).
 *
 * Not a grammar per language: a table that says how each one writes its
 * comments, its strings and its words, and one reader for all. It is
 * enough to tell a comment from code, it takes no memory, and a line can
 * be coloured alone from the state it starts in: only what is on the
 * screen is ever read twice.
 */
#include "gh.h"

/* the state of a line: 0 code; 1 inside the block comment; 2, 3 inside a
 * long string (""" or ''', or a template's `) */
typedef struct {
    const char *ext;                    /* " c h cc " */
    const char *line1, *line2;          /* comments to the end of the line */
    const char *open, *close;           /* a block comment */
    const char *quotes;                 /* the characters that open a string */
    bool        triple;                 /* """ and ''' go over lines */
    bool        tick;                   /* so does ` */
    uint8_t     kind;                   /* 1: keys before ':' are names; 2: <tags>; 3: no words */
    const char *words;                  /* " if else " */
} lang_t;

#define C_WORDS " if else for while do switch case default break continue return goto sizeof typedef struct union enum static " \
                "const volatile extern inline void char short int long float double signed unsigned bool true false NULL "

static const lang_t L[] = {
    { "", NULL, NULL, NULL, NULL, "", false, false, 3, "" },
    { " c h ino ", "//", NULL, "/*", "*/", "\"'", false, false, 0, C_WORDS },
    { " cc cpp cxx hpp hh hxx mm m ", "//", NULL, "/*", "*/", "\"'", false, false, 0,
      C_WORDS "class public private protected virtual override template typename namespace using new delete this nullptr try "
              "catch throw auto constexpr operator friend explicit noexcept " },
    { " java kt kts scala groovy gradle cs ", "//", NULL, "/*", "*/", "\"'", true, false, 0,
      C_WORDS "class interface extends implements public private protected abstract final new this super null try catch finally "
              "throw throws import package instanceof byte boolean var val fun when object override using namespace string is in "
              "out async await " },
    { " js jsx mjs cjs ts tsx ", "//", NULL, "/*", "*/", "\"'", false, true, 0,
      " if else for while do switch case default break continue return function const let var class extends new this super "
      "import export from as async await yield try catch finally throw typeof instanceof in of delete void null undefined "
      "true false interface type enum implements readonly public private protected static get set " },
    { " py pyi pyw ", "#", NULL, NULL, NULL, "\"'", true, false, 0,
      " if elif else for while break continue return def class import from as with try except finally raise pass lambda yield "
      "global nonlocal assert del in is not and or None True False async await self match case " },
    { " go ", "//", NULL, "/*", "*/", "\"'", false, true, 0,
      " if else for range switch case default break continue return func type struct interface map chan go defer select "
      "package import const var nil true false string int int32 int64 uint8 uint32 byte rune error bool float64 make new "
      "append len " },
    { " rs ", "//", NULL, "/*", "*/", "\"", false, false, 0,
      " if else for while loop match break continue return fn let mut const static struct enum impl trait type use mod pub "
      "crate self Self super where as in ref move unsafe async await dyn true false Some None Ok Err u8 u16 u32 u64 i32 i64 "
      "usize f32 f64 bool str String Vec " },
    { " swift dart ", "//", NULL, "/*", "*/", "\"'", true, false, 0,
      " if else for while switch case default break continue return func let var class struct enum protocol extension import "
      "guard self nil true false init deinit public private static override try catch throw throws async await final const "
      "void int double String bool new this null " },
    { " php ", "//", "#", "/*", "*/", "\"'", false, false, 0,
      " if else elseif for foreach while switch case break continue return function class extends implements public private "
      "protected static new null true false echo use namespace try catch finally throw as fn match " },
    { " rb gemspec rakefile gemfile podfile ", "#", NULL, NULL, NULL, "\"'", false, false, 0,
      " if elsif else unless while until for in do end def class module return yield begin rescue ensure raise self nil true "
      "false and or not then case when require include attr_accessor " },
    { " sh bash zsh fish env dockerfile makefile mk cmake conf ", "#", NULL, NULL, NULL, "\"'", false, false, 0,
      " if then elif else fi for in do done while case esac function return exit export local set echo cd source FROM RUN "
      "COPY ADD ENV WORKDIR CMD ENTRYPOINT EXPOSE ARG include ifeq ifdef endif endforeach foreach " },
    { " lua ", "--", NULL, "--[[", "]]", "\"'", false, false, 0,
      " if then elseif else end for in do while repeat until function local return break nil true false and or not " },
    { " sql ", "--", NULL, "/*", "*/", "'\"", false, false, 0,
      " SELECT FROM WHERE INSERT INTO UPDATE DELETE CREATE TABLE DROP ALTER JOIN LEFT INNER ON AS AND OR NOT NULL ORDER BY "
      "GROUP HAVING LIMIT VALUES SET PRIMARY KEY select from where insert into update delete create table drop join left on "
      "as and or not null order by group limit values set " },
    { " json jsonc json5 webmanifest ", "//", NULL, NULL, NULL, "\"", false, false, 1, " true false null " },
    { " yml yaml ", "#", NULL, NULL, NULL, "\"'", false, false, 1, " true false null yes no on off " },
    { " toml ini cfg properties gitignore gitattributes editorconfig defaults ", "#", ";", NULL, NULL, "\"'", true, false, 0,
      " true false y n " },
    { " html htm xml svg vue svelte plist xaml ", NULL, NULL, "<!--", "-->", "\"'", false, false, 2, "" },
    { " css scss less ", "//", NULL, "/*", "*/", "\"'", false, false, 1, " important media import " },
    { " s asm ", ";", "#", "/*", "*/", "\"", false, false, 0, "" },
};
#define LANGS (int)(sizeof L / sizeof L[0])

static bool in_list(const char *list, const char *w, size_t n)
{
    if (!n) return false;
    for (const char *p = list; *p;) {
        while (*p == ' ') p++;
        size_t k = strcspn(p, " ");
        if (k == n && !memcmp(p, w, n)) return true;
        p += k;
    }
    return false;
}

int gh_hl_lang(const char *filename)
{
    const char *b = strrchr(filename, '/');
    b = b ? b + 1 : filename;
    const char *dot = strrchr(b, '.');
    char e[24];
    gh_copy(e, sizeof e, dot && dot[1] ? dot + 1 : b);
    for (char *p = e; *p; p++) if (*p >= 'A' && *p <= 'Z') *p = (char)(*p + 32);
    if (gh_istarts(b, "cmakelists.txt")) gh_copy(e, sizeof e, "cmake");
    if (gh_istarts(b, "dockerfile")) gh_copy(e, sizeof e, "dockerfile");
    for (int i = 1; i < LANGS; i++) if (in_list(L[i].ext, e, strlen(e))) return i;
    return 0;
}

static bool word_ch(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c >= 0x80;
}

static bool at(const char *s, size_t n, size_t i, const char *w)
{
    size_t k = w ? strlen(w) : 0;
    return k && i + k <= n && !memcmp(s + i, w, k);
}

static void tok(gh_tok_t *out, int max, int *k, size_t a, size_t b, int c)
{
    if (b <= a || a > 0xFFFF) return;
    if (b - a > 0xFFFF) b = a + 0xFFFF;
    if (out && *k < max) out[(*k)++] = (gh_tok_t){ (uint16_t)a, (uint16_t)(b - a), (uint8_t)c };
}

static size_t find(const char *s, size_t n, size_t i, const char *w)
{
    for (; i < n; i++) if (at(s, n, i, w)) return i + strlen(w);
    return 0;
}

uint8_t gh_hl_line(int lang, uint8_t st, const char *s, size_t n, gh_tok_t *out, int max, int *nout)
{
    int k = 0;
    size_t i = 0;
    if (lang <= 0 || lang >= LANGS) {
        if (nout) *nout = 0;
        return 0;
    }
    const lang_t *g = &L[lang];
    static const char *const LONG[] = { "\"\"\"", "'''", "`" };
    if (st) {
        size_t e = find(s, n, 0, st == 1 ? g->close : LONG[(st - 2) % 3]);
        tok(out, max, &k, 0, e ? e : n, st == 1 ? GH_C_COMMENT : GH_C_STR);
        if (!e) {
            if (nout) *nout = k;
            return st;
        }
        i = e;
        st = 0;
    }
    bool in_tag = false;
    while (i < n) {
        unsigned char c = (unsigned char)s[i];
        if (g->open && at(s, n, i, g->open)) {
            size_t e = find(s, n, i + strlen(g->open), g->close);
            tok(out, max, &k, i, e ? e : n, GH_C_COMMENT);
            if (!e) {
                st = 1;
                break;
            }
            i = e;
            continue;
        }
        /* '#' opens a comment at the start of a word only: ${#x}, a#b */
        const char *lc = at(s, n, i, g->line1) ? g->line1 : at(s, n, i, g->line2) ? g->line2 : NULL;
        if (lc && ((lc[0] != '#' && lc[0] != ';') || !i || s[i - 1] == ' ' || s[i - 1] == '\t') &&
            !(lc[0] == '/' && i && s[i - 1] == ':')) {
            tok(out, max, &k, i, n, GH_C_COMMENT);
            break;
        }
        int l3 = g->triple && at(s, n, i, LONG[0]) ? 0 : g->triple && at(s, n, i, LONG[1]) ? 1 : g->tick && c == '`' ? 2 : -1;
        if (l3 >= 0) {
            size_t e = find(s, n, i + strlen(LONG[l3]), LONG[l3]);
            tok(out, max, &k, i, e ? e : n, GH_C_STR);
            if (!e) {
                st = (uint8_t)(2 + l3);
                break;
            }
            i = e;
            continue;
        }
        if (c && strchr(g->quotes, c) && (g->kind != 2 || in_tag)) {
            size_t e = i + 1;
            while (e < n && s[e] != (char)c) e += s[e] == '\\' && g->kind != 2 ? 2 : 1;
            e = e < n ? e + 1 : n;
            int kind = GH_C_STR;
            if (g->kind == 1) {
                size_t q = e;
                while (q < n && s[q] == ' ') q++;
                if (q < n && s[q] == ':') kind = GH_C_NAME;
            }
            tok(out, max, &k, i, e, kind);
            i = e;
            continue;
        }
        if (g->kind == 2 && (c == '<' || c == '>' || (c == '/' && in_tag))) {
            size_t e = i + 1;
            if (c == '<') {
                in_tag = true;
                while (e < n && (word_ch((unsigned char)s[e]) || s[e] == '/' || s[e] == '!' || s[e] == '?' || s[e] == '-' || s[e] == ':')) e++;
            } else if (c == '>') {
                in_tag = false;
            }
            tok(out, max, &k, i, e, GH_C_TAG);
            i = e;
            continue;
        }
        if (c >= '0' && c <= '9') {
            size_t e = i + 1;
            while (e < n && (word_ch((unsigned char)s[e]) || s[e] == '.')) e++;
            if (g->kind != 2) tok(out, max, &k, i, e, GH_C_NUM);
            i = e;
            continue;
        }
        if (word_ch(c)) {
            size_t e = i + 1;
            while (e < n && (word_ch((unsigned char)s[e]) || (g->kind && s[e] == '-'))) e++;
            size_t q = e;
            while (q < n && s[q] == ' ') q++;
            if (in_list(g->words, s + i, e - i)) tok(out, max, &k, i, e, GH_C_KEY);
            else if (g->kind == 1 && q < n && s[q] == ':') tok(out, max, &k, i, e, GH_C_NAME);
            else if (g->kind == 0 && e < n && s[e] == '(') tok(out, max, &k, i, e, GH_C_NAME);
            else if (g->kind == 2 && in_tag) tok(out, max, &k, i, e, GH_C_NAME);
            i = e;
            continue;
        }
        if (c == '#' && lang <= 2) {                    /* #include, #define */
            size_t e = i + 1;
            while (e < n && word_ch((unsigned char)s[e])) e++;
            tok(out, max, &k, i, e, GH_C_TAG);
            i = e;
            continue;
        }
        i++;
    }
    if (nout) *nout = k;
    return st;
}
