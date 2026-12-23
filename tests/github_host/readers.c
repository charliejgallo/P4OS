/*
 * The GitHub client's readers on the Mac: Markdown, JSON, diff, logs, the
 * paging header and the rules (where the token may go above all). First
 * what they should say of input written by hand, then what they do with
 * input made to break them: cut, random and huge.
 */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "gh.h"
#include "md_read.h"

static int fails, checks;

#define OK(c) do { checks++; if (!(c)) { fails++; printf("FAILED %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

static void same(const char *what, const char *got, const char *want)
{
    checks++;
    if (strcmp(got, want)) {
        fails++;
        printf("FAILED %s\n--- got\n%s\n--- want\n%s\n---\n", what, got, want);
    }
}

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

/* ---- Markdown as a line per block ---- */

static void dump_text(gh_buf_t *o, const mdr_doc_t *d, mdr_text_t t)
{
    for (int i = 0; i < t.n; i++) {
        const mdr_span_t *s = &t.sp[i];
        if (s->style) {
            gh_buf_str(o, "{");
            if (s->style & MDR_BOLD) gh_buf_str(o, "b");
            if (s->style & MDR_ITAL) gh_buf_str(o, "i");
            if (s->style & MDR_STRIKE) gh_buf_str(o, "s");
            if (s->style & MDR_MONO) gh_buf_str(o, "m");
            if (s->style & MDR_IMAGE) gh_buf_str(o, "!");
            if (s->link >= 0) gh_buf_printf(o, "<%s>", d->link[s->link]);
            if (s->link2 >= 0) gh_buf_printf(o, "<<%s>>", d->link[s->link2]);
            gh_buf_str(o, ":");
        }
        for (uint32_t k = 0; k < s->len; k++) {
            if (s->text[k] == '\n') gh_buf_str(o, "\\n");
            else gh_buf_add(o, s->text + k, 1);
        }
        if (s->style) gh_buf_str(o, "}");
    }
}

static char *dump(const char *md, size_t n, bool gh)
{
    mdr_doc_t *d = mdr_read(md, n, gh);
    gh_buf_t o = { 0 };
    gh_buf_str(&o, "");
    for (int i = 0; d && i < d->n; i++) {
        const mdr_block_t *b = &d->b[i];
        for (int q = 0; q < b->quote; q++) gh_buf_str(&o, ">");
        if (b->type == MDR_P) gh_buf_str(&o, b->center ? "PC" : "P");
        if (b->type == MDR_H) gh_buf_printf(&o, "H%d%s", b->level, b->center ? "C" : "");
        if (b->type == MDR_LI) {
            gh_buf_printf(&o, "L%d", b->depth);
            if (b->number >= 0) gh_buf_printf(&o, "#%d", (int)b->number);
            if (b->task >= 0) gh_buf_str(&o, b->task ? "[x]" : "[ ]");
        } else if (b->depth) {
            gh_buf_printf(&o, "/%d", b->depth);
        }
        if (b->type == MDR_HR) gh_buf_str(&o, "HR");
        if (b->type == MDR_CODE) {
            gh_buf_printf(&o, "CODE(%s) ", b->lang);
            for (uint32_t k = 0; k < b->code_len; k++) {
                if (b->code[k] == '\n') gh_buf_str(&o, "\\n");
                else gh_buf_add(&o, b->code + k, 1);
            }
        } else if (b->type == MDR_TABLE) {
            gh_buf_printf(&o, "T%dx%d ", b->rows, b->cols);
            for (int c = 0; c < b->cols; c++) gh_buf_add(&o, &b->align[c], 1);
            for (int c = 0; c < b->rows * b->cols; c++) {
                gh_buf_str(&o, c % b->cols ? "|" : " / ");
                dump_text(&o, d, b->cell[c]);
            }
        } else if (b->type != MDR_HR) {
            gh_buf_str(&o, " ");
            dump_text(&o, d, b->t);
        }
        if (i + 1 < d->n) gh_buf_str(&o, "\n");
    }
    mdr_free(d);
    return gh_buf_take(&o);
}

static void md(const char *what, const char *in, const char *want)
{
    char *g = dump(in, strlen(in), true);
    same(what, g ? g : "(null)", want);
    gh_free(g);
}

/* The README of this repository, which has some of everything: what is
 * centred there is a picture, or the words under one in italics, and what
 * was written in Markdown never is. */
static void t_our_readme(void)
{
    FILE *f = fopen("../../README.md", "rb");
    if (!f) {
        same("this repository's README", "not found", "read");
        return;
    }
    static char t[1 << 20];
    size_t n = fread(t, 1, sizeof t, f);
    fclose(f);
    mdr_doc_t *d = mdr_read(t, n, true);
    int centred = 0, tags = 0;
    char bad[400] = "", start[40] = "no such heading";
    for (const char *p = t; (p = strstr(p, "<p align=\"center\">")); p++) tags++;
    for (int i = 0; d && i < d->n; i++) {
        const mdr_block_t *b = &d->b[i];
        const mdr_span_t *s = b->t.n ? b->t.sp : NULL;
        if (b->type == MDR_H && s && !strcmp(s->text, "Getting started")) {
            snprintf(start, sizeof start, "%d%d%d", b->center, i + 1 < d->n && b[1].center, i + 2 < d->n && b[2].center);
        }
        if (!b->center) continue;
        centred++;
        bool pics = b->type == MDR_P && s;
        for (int k = 0; pics && k < b->t.n; k++) {
            if (!(s[k].style & (MDR_IMAGE | MDR_ITAL)) && strspn(s[k].text, " \n") != s[k].len) pics = false;
        }
        if (!pics && !bad[0]) snprintf(bad, sizeof bad, "block %d: %.300s", i, s ? s->text : "");
    }
    same("our README: only pictures and their words are centred", bad, "");
    same("our README: \"Getting started\" and what follows are not", start, "000");
    same("our README: and every centred block still is", centred >= tags && tags > 20 ? "yes" : "no", "yes");
    mdr_free(d);
}

static void t_markdown(void)
{
    md("headings", "# One\n## Two ##\n###### Six\n####### seven\n#nospace\n\nSet\n===\nSub\n---\n",
       "H1 One\nH2 Two\nH6 Six\nP ####### seven #nospace\nH1 Set\nH2 Sub");
    md("paragraphs", "a\nb\n\nc  \nd\\\ne\n", "P a b\nP c\\nd\\ne");
    md("emphasis", "*i* **b** ***bi*** ~~s~~ _i_ __b__ snake_case_name 2*3*4 * no *", "P {i:i} {b:b} {bi:bi} {s:s} {i:i} {b:b} snake_case_name 2{i:3}4 * no *");
    md("nested emphasis", "**bold and *both* here**", "P {b:bold and }{bi:both}{b: here}");
    md("unclosed", "**never closed and `neither", "P **never closed and `neither");
    md("code span", "a `x*y*` b ``a`b``", "P a {m:x*y*} b {m:a`b}");
    md("links", "[a](http://x.y/z) [b](<u v> \"t\") [c][r] [r] [no]\n\n[r]: https://e.org/ 'title'\n",
       "P {<http://x.y/z>:a} {<u v>:b} {<https://e.org/>:c} {<https://e.org/>:r} [no]");
    md("link with parens", "[w](https://e.org/a_(b))", "P {<https://e.org/a_(b)>:w}");
    md("autolinks", "see https://e.org/a?b=1. and <https://f.org>", "P see {<https://e.org/a?b=1>:https://e.org/a?b=1}. and {<https://f.org>:https://f.org}");
    md("images", "![alt](p.png) [![CI](b.svg)](http://ci)", "P {!<p.png>:alt} {!<b.svg><<http://ci>>:CI}");
    md("references of github", "fixes #12, by @some-one; a@b.c x#3 `#4`", "P fixes {<gh:#12>:#12}, by {<gh:@some-one>:@some-one}; a@b.c x#3 {m:#4}");
    md("emoji by name", "go :rocket: a:b:c :nothing_like_it: `:rocket:` 10:30:15", "P go \xF0\x9F\x9A\x80 a:b:c :nothing_like_it: {m::rocket:} 10:30:15");
    md("lists", "- a\n- b\n  - c\n    more\n  - d\n- e\n\n1. x\n2. y\n", "L1 a\nL1 b\nL2 c more\nL2 d\nL1 e\nL1#1 x\nL1#2 y");
    md("tasks", "- [ ] to do\n- [x] done\n", "L1[ ] to do\nL1[x] done");
    md("a paragraph and code inside an item", "- a\n\n  second\n\n  ```c\n  int x;\n  ```\n- b\n\nout\n",
       "L1 a\nP/1 second\n/1CODE(c) int x;\nL1 b\nP out");
    md("lazy item", "- a\nb\n", "L1 a b");
    md("fence", "```python title\ndef f():\n    pass\n\n```\nafter\n", "CODE(python) def f():\\n    pass\nP after");
    md("fence never closed", "~~~\nx\ny", "CODE() x\\ny");
    md("fence with a longer mark", "````\n```\n````\n", "CODE() ```");
    md("indented code", "p\n\n    a\n      b\n\n    c\nq\n", "P p\nCODE() a\\n  b\\n\\nc\nP q");
    md("quote", "> a\nb\n> > deep\n\nout\n", ">P a b\n>>P deep\nP out");
    md("quote with a list and code", "> - x\n> ```\n> y\n> ```\n", ">L1 x\n>CODE() y");
    md("rule", "a\n\n---\n***\n", "P a\nHR\nHR");
    md("table", "| A | B |\n|:--|--:|\n| 1 | `a|b` |\n| 2 \\| 3 |\nout\n", "T3x2 lr / {b:A}|{b:B} / 1|{m:a|b} / 2 | 3|\nP out");
    md("not a table", "a | b\nc | d\n", "P a | b c | d");
    md("table without bars at the ends", "A | B\n--|:-:\n1 | 2\n", "T2x2 lc / {b:A}|{b:B} / 1|2");
    md("a centred text of several lines ends at its tag", "<p align=\"center\"><em>one\ntwo.</em></p>\n\n## T\n\nx\n\n- y\n", "PC {i:one two.}\nH2 T\nP x\nL1 y");
    md("centred and never closed", "<p align=\"center\">\na\n\n# T\nb\n", "PC a\nH1 T\nP b");
    md("centred, with a blank line before the picture", "<p align=center>\n\n<img src=i alt=I>\n\n</p>\n\nb\n", "PC {!<i>:I}\nP b");
    md("a centred div reaches the Markdown in it", "<div align=\"center\">\n\n# T\n\n<p>a</p>\n<div>b\n</div>\nc\n\n</div>\n\nd\n",
       "H1C T\nPC a\nPC b\nPC c\nP d");
    md("two closed at once", "<div align=center><p align=center>a</p></div>\n<center>b\nc</center></div></p>\nd\n", "PC a\nPC b c\nP d");
    md("html", "<h1 align=\"center\">T &amp; U</h1>\n<p align=\"center\">\n<a href=\"http://a\"><img src=\"i.png\" alt=\"I\" width=20></a>\n</p>\n\nx<br>y <kbd>K</kbd> <unknown z='>'>t</unknown> 1 < 2 <!-- gone -->!\n",
       "H1C T & U\nPC {!<i.png><<http://a>>:I}\nP x\\ny {m:K} t 1 < 2 !");
    md("html comment over lines", "<!-- a\n\n# b\n-->\nc\n", "P c");
    md("details", "<details>\n<summary>More</summary>\n\ninside\n\n</details>\nend\n", "P {b:More}\nP inside\nP end");
    md("entities", "&lt;b&gt; &#169; &#x41; &nope; &#0; AT&T", "P <b> \xC2\xA9 A &nope;   AT&T");
    md("shortcode", ":rocket: 10:30:11 :nope:", "P \xF0\x9F\x9A\x80 10:30:11 :nope:");
    md("crlf", "# T\r\n\r\na\r\nb\r\n```\r\nx\r\n```\r\n", "H1 T\nP a b\nCODE() x");
    md("escapes", "\\*a\\* \\# \\\\", "P *a* # \\");
    md("empty", "", "");
    md("only marks", "- \n>\n#\n**", "L1 \nP **");
}

/* ---- JSON ---- */

static gj_doc_t *js(const char *t)
{
    return gj_parse(gh_strdup(t), strlen(t));
}

static void t_json(void)
{
    gj_doc_t *d = js(" {\"a\":{\"b\":[1,-2.5e3,\"x\\n\\u00e9\\ud83d\\ude80\\\"\"]},\"t\":true,\"n\":null,\"id\":98765432109876,\"e\":[],\"big\":99999999999} ");
    OK(d);
    const gj_t *r = gj_root(d);
    OK(r && r->type == GJ_OBJ && r->n == 6);
    const gj_t *b = gj_get(r, "a.b");
    OK(gj_len(b) == 3);
    const gj_t *it = gj_first(b);
    OK(it && gj_i(it, NULL) == 1);
    it = gj_next(b, it);
    it = gj_next(b, it);
    OK(it && !strcmp(it->s, "x\n\xC3\xA9\xF0\x9F\x9A\x80\""));
    OK(!gj_next(b, it));
    OK(gj_b(r, "t") && !gj_b(r, "n") && !gj_b(r, "zz"));
    OK(!strcmp(gj_num(r, "id"), "98765432109876"));
    OK(gj_i(r, "big") == INT32_MAX);
    OK(!*gj_s(r, "a.b.c.d") && !*gj_s(r, "t") && !*gj_s(NULL, "t"));
    OK(gj_len(gj_get(r, "e")) == 0 && !gj_first(gj_get(r, "e")));
    gj_free(d);
    static const char *const BAD[] = { "", " ", "{", "[1,", "[1,]", "{\"a\"}", "{\"a\":}", "{a:1}", "[1] x", "\"abc", "\"\\u12\"",
                                       "tru", "nul", "[1 2]", "{\"a\":1,}", "-", "\"\\q\"", "]", "[}" };
    for (size_t i = 0; i < sizeof BAD / sizeof BAD[0]; i++) {
        gj_doc_t *x = js(BAD[i]);
        checks++;
        if (x) fails++, printf("FAILED accepted as JSON: %s\n", BAD[i]);
        gj_free(x);
    }
    /* a lone surrogate must not become broken UTF-8 */
    d = js("[\"\\ud83d x\"]");
    OK(!d || (unsigned char)gj_first(gj_root(d))->s[0] != 0xED);
    gj_free(d);
    /* nested past the limit */
    size_t n = 100000;
    char *t = gh_alloc(n + 1);
    memset(t, '[', n);
    OK(!gj_parse(t, n));
    /* a string coming back out */
    gh_buf_t o = { 0 };
    gh_buf_json(&o, "a\"b\\\n\x01\xC3\xA9");
    same("json out", o.p, "\"a\\\"b\\\\\\n\\u0001\xC3\xA9\"");
    gh_buf_free(&o);
}

/* ---- the rules ---- */

static void t_rules(void)
{
    const char *A = "https://api.github.com";
    OK(gh_token_goes(A, "https://api.github.com/repos/a/b"));
    OK(gh_token_goes(A, "https://API.github.com:443/user"));
    static const char *const NO[] = {
        "http://api.github.com/user", "https://github.com/a/b", "https://api.github.com.evil.org/x",
        "https://evil.org/api.github.com", "https://api.github.com@evil.org/", "https://user:p@api.github.com/",
        "https://api.github.com:8443/", "https://raw.githubusercontent.com/a", "https://objects.githubusercontent.com/x?a=1",
        "https://xapi.github.com/", "https://api.github.com\\@evil.org/", "https://api.github.com#@evil.org/", "//api.github.com/x", "ftp://api.github.com/",
        "", "https://", "https:///user", "https://api.github.com%2eevil.org/", "https://api.github.com\t.evil.org/", "https://api.github.com./x",
    };
    for (size_t i = 0; i < sizeof NO / sizeof NO[0]; i++) {
        checks++;
        gh_url_t u;
        /* '#' ends the host as a browser reads it: then it IS the API's host */
        bool same_host = gh_url_parse(NO[i], &u) && !strcmp(u.host, "api.github.com") && u.tls && u.port == 443;
        if (gh_token_goes(A, NO[i]) && !same_host) fails++, printf("FAILED the token would go to %s\n", NO[i]);
        if (gh_token_goes(A, NO[i]) && !strchr(NO[i], '#')) fails++, printf("FAILED the token would go to %s\n", NO[i]);
    }
    OK(gh_redirect_ok(A, "https://api.github.com/x", "https://objects.githubusercontent.com/y", false));
    OK(!gh_redirect_ok(A, "https://api.github.com/x", "http://objects.githubusercontent.com/y", false));
    OK(!gh_redirect_ok(A, "https://api.github.com/x", "https://objects.githubusercontent.com/y", true));
    OK(gh_redirect_ok(A, "https://api.github.com/x", "https://api.github.com/y", true));

    char o[300];
    OK(gh_url_join(o, sizeof o, "https://h.org/a/b?q", "/c") && !strcmp(o, "https://h.org/c"));
    OK(gh_url_join(o, sizeof o, "https://h.org/a/b", "https://z.org/q") && !strcmp(o, "https://z.org/q"));
    OK(gh_url_join(o, sizeof o, "https://h.org/a/b", "//z.org/q") && !strcmp(o, "https://z.org/q"));
    OK(!gh_url_join(o, 10, "https://h.org/a/b", "/abcdefghijk"));

    OK(gh_token_valid("github_pat_11ABC_def0123456789") && gh_token_valid("ghp_abc1230123456789abcdef"));
    OK(!gh_token_valid("") && !gh_token_valid("a b") && !gh_token_valid("ghp_x\r\nX: y") && !gh_token_valid("\xC3\xA9"));
    OK(gh_token_kind("github_pat_x") == GH_TOK_FINE && gh_token_kind("ghp_x") == GH_TOK_CLASSIC && gh_token_kind("") == GH_TOK_NONE);

    char r[GH_REPO_MAX];
    OK(gh_repo_parse("a/b", r) && !strcmp(r, "a/b"));
    OK(gh_repo_parse(" https://github.com/some-one/the.repo/issues/3 ", r) && !strcmp(r, "some-one/the.repo"));
    OK(gh_repo_parse("github.com/a/b.git", r) && !strcmp(r, "a/b"));
    OK(!gh_repo_parse("just words", r) && !gh_repo_parse("a/", r) && !gh_repo_parse("a/..", r) && !gh_repo_parse("a/b?x", r));
    OK(!gh_repo_parse("https://evil.org/a/b", r));

    gh_link_t l;
    OK(gh_link_parse("https://github.com/a/b", &l) && l.kind == GH_L_REPO && !strcmp(l.repo, "a/b"));
    OK(gh_link_parse("https://github.com/a/b/pull/7/files", &l) && l.kind == GH_L_ISSUE && !strcmp(l.arg, "7"));
    OK(gh_link_parse("https://github.com/a/b/blob/main/src/x.c#L3", &l) && l.kind == GH_L_FILE && !strcmp(l.ref, "main") && !strcmp(l.arg, "src/x.c"));
    OK(gh_link_parse("https://github.com/a/b/commit/0123abc", &l) && l.kind == GH_L_COMMIT);
    OK(gh_link_parse("https://github.com/a/b/actions/runs/99887766554", &l) && l.kind == GH_L_RUN && !strcmp(l.arg, "99887766554"));
    OK(gh_link_parse("https://github.com/a/b/releases/tag/v1.0", &l) && l.kind == GH_L_RELEASE && !strcmp(l.ref, "v1.0"));
    OK(!gh_link_parse("https://e.org/a/b", &l));

    OK(gh_path_join(o, sizeof o, "docs/x", "../img/a.png") && !strcmp(o, "docs/img/a.png"));
    OK(gh_path_join(o, sizeof o, "", "./a//b.md") && !strcmp(o, "a/b.md"));
    OK(gh_path_join(o, sizeof o, "docs", "/top.md") && !strcmp(o, "top.md"));
    OK(!gh_path_join(o, sizeof o, "docs", "../../../etc") || !strstr(o, ".."));

    int nx, la;
    gh_link_header("<https://api.github.com/x?per_page=30&page=3>; rel=\"next\", <https://api.github.com/x?page=9&per_page=30>; rel=\"last\"", &nx, &la);
    OK(nx == 3 && la == 9);
    gh_link_header("<https://api.github.com/x?page=1>; rel=\"prev\", <https://api.github.com/x?page=1>; rel=\"first\"", &nx, &la);
    OK(nx == 0 && la == 0);
    gh_link_header("", &nx, &la);
    OK(!nx && !la);
    gh_link_header("<<<;;; rel=\"next\" page=", &nx, &la);
    OK(!nx);
    gh_link_header("<x?page=99999999999999>; rel=\"next\"", &nx, &la);
    OK(nx >= 0);
    gh_link_header("<https://api.github.com/x?per_page=5>; rel=\"next\"", &nx, &la);
    OK(!nx);

    OK(gh_classify(200, 5, 0, "", 0) == GH_E_NONE && gh_classify(401, 5, 0, "", 0) == GH_E_AUTH);
    OK(gh_classify(403, 0, 0, "", 0) == GH_E_LIMIT && gh_classify(429, 0, 0, "", 0) == GH_E_LIMIT);
    OK(gh_classify(403, 40, 30, "", 0) == GH_E_SLOW);
    const char *sec = "{\"message\":\"You have exceeded a secondary rate limit.\"}";
    OK(gh_classify(403, 40, 0, sec, strlen(sec)) == GH_E_SLOW);
    OK(gh_classify(403, 40, 0, "{}", 2) == GH_E_FORBIDDEN && gh_classify(404, 1, 0, "", 0) == GH_E_NOTFOUND);
    OK(gh_classify(410, 1, 0, "", 0) == GH_E_GONE && gh_classify(422, 1, 0, "", 0) == GH_E_INVALID && gh_classify(502, 1, 0, "", 0) == GH_E_SERVER);

    /* the watch without a token: never more than half of the 60 an hour */
    for (int n = 1; n <= 40; n++) OK(3600.0 / gh_watch_every(n, false, 5, 0) * n <= 30.5);
    OK(gh_watch_every(3, true, 5, 0) >= 300 && gh_watch_every(1, true, 5, 900) >= 900);

    OK(gh_time_parse("1970-01-02T00:00:01Z") == 86401 && gh_time_parse("2026-12-22T14:03:00Z") == 1797948180u);
    OK(!gh_time_parse("") && !gh_time_parse("2026-13-40") && !gh_time_parse("hello"));
}

/* ---- lines ---- */

static gh_lines_t *diff(const char *p)
{
    return gh_lines_diff(gh_strdup(p), strlen(p), "a.c");
}

static void t_lines(void)
{
    gh_lines_t *l = diff("@@ -10,4 +10,5 @@ int main\n ctx\n-old\n+new\n+more\n ctx2\n\\ No newline at end of file\n@@ -40 +41,0 @@\n-gone");
    OK(l && l->n == 9);
    if (l && l->n == 9) {
        OK(l->ln[0].type == GH_LN_HUNK);
        OK(l->ln[1].type == GH_LN_TEXT && l->ln[1].a == 10 && l->ln[1].b == 10);
        OK(l->ln[2].type == GH_LN_DEL && l->ln[2].a == 11 && l->ln[2].b == 0);
        OK(l->ln[3].type == GH_LN_ADD && l->ln[3].a == 0 && l->ln[3].b == 11);
        OK(l->ln[4].b == 12 && l->ln[5].a == 12 && l->ln[5].b == 13);
        OK(l->ln[6].type == GH_LN_NOTE);
        OK(l->ln[8].type == GH_LN_DEL && l->ln[8].a == 40);
        OK(gh_lines_find(l, 1, GH_LN_HUNK) == 7 && gh_lines_find(l, 8, GH_LN_HUNK) == -1);
    }
    gh_lines_free(l);
    /* a removed line that looks like a header is a removed line */
    l = diff("@@ -1,2 +1,1 @@\n--- a\n-@@ -9 +9 @@\n+++ b\n");
    OK(l && l->n == 4 && l->ln[1].type == GH_LN_DEL && l->ln[2].type == GH_LN_DEL && l->ln[3].type == GH_LN_ADD);
    gh_lines_free(l);
    static const char *const BAD[] = { "", "@@", "@@ -", "@@ -1,999999999999 +1 @@\n+x", "@@ garbage @@\n-x\n+y", "\n\n\n", "+", "@@ -2147483647 +2147483647 @@\n a\n b\n" };
    for (size_t i = 0; i < sizeof BAD / sizeof BAD[0]; i++) {
        l = diff(BAD[i]);
        OK(l != NULL);
        gh_lines_free(l);
    }

    const char *log =
        "2026-12-22T10:00:00.1234567Z ##[group]Run make\n"
        "2026-12-22T10:00:00.2234567Z \x1b[36;1mmake\x1b[0m\n"
        "2026-12-22T10:00:01.0000000Z ##[endgroup]\n"
        "2026-12-22T10:00:05.0000000Z ok\n"
        "no time here\n"
        "2026-12-22T10:00:09.0000000Z ##[error]Process completed with exit code 2.\n"
        "2026-12-22T10:00:10.0000000Z ##[warning]old thing\n";
    l = gh_lines_log(gh_strdup(log), strlen(log), 0, 0);
    int e = l ? gh_lines_find(l, 0, GH_LN_ERR) : -1;
    OK(e >= 0 && !strncmp(l->text + l->ln[e].off, "Process completed", 17));
    OK(l && gh_lines_find(l, 0, GH_LN_GROUP) == 0 && gh_lines_find(l, 0, GH_LN_WARN) > e);
    for (int i = 0; l && i < l->n; i++) OK(!memchr(l->text + l->ln[i].off, 0x1b, l->ln[i].len));
    OK(l && l->ln[1].len == 4);
    gh_lines_free(l);
    uint32_t t = gh_time_parse("2026-12-22T10:00:05Z");
    l = gh_lines_log(gh_strdup(log), strlen(log), t, t + 4);
    OK(l && l->n == 3 && l->ln[2].type == GH_LN_ERR);
    gh_lines_free(l);

    /* more lines than it keeps: a log keeps its end */
    gh_buf_t b = { 0 };
    for (int i = 0; i < GH_LINES_MAX + 5000; i++) gh_buf_printf(&b, "line %d\n", i);
    size_t n = b.n;
    l = gh_lines_log(gh_buf_take(&b), n, 0, 0);
    char last[24];
    snprintf(last, sizeof last, "line %d", GH_LINES_MAX + 4999);
    OK(l && l->cut && l->n <= GH_LINES_MAX && !strncmp(l->text + l->ln[l->n - 1].off, last, strlen(last)));
    gh_lines_free(l);

    /* the highlighter: pieces in order and inside the line */
    static const char *const SRC[] = {
        "int main(void) { return 0x1F; } /* open", "still */ \"str\\\"ing\" // rest", "def f(x): return 'a' # c", "<a href=\"x\">y</a>",
        "\"\"\"doc", "key: value # c", "\"unclosed", "\\", "$x = ${y}", "#include <stdio.h>", "`tpl ${a}`",
    };
    static const char *const FILES[] = { "a.c", "a.cpp", "a.py", "a.js", "a.html", "a.yml", "a.json", "a.sh", "a.rs", "a.go", "a.txt", "Makefile", "CMakeLists.txt", "a.css", "a.md", "a.toml", "a.java", "a.ts" };
    for (size_t f = 0; f < sizeof FILES / sizeof FILES[0]; f++) {
        int lang = gh_hl_lang(FILES[f]);
        uint8_t st = 0;
        for (size_t i = 0; i < sizeof SRC / sizeof SRC[0]; i++) {
            gh_tok_t k[64];
            int nk = 0;
            st = gh_hl_line(lang, st, SRC[i], strlen(SRC[i]), k, 64, &nk);
            size_t at = 0;
            for (int j = 0; j < nk; j++) {
                OK(k[j].start >= at && k[j].len > 0 && k[j].c < GH_C_KINDS);
                at = (size_t)k[j].start + k[j].len;
            }
            OK(at <= strlen(SRC[i]));
        }
    }
    gh_tok_t k[8];
    int nk = 0;
    uint8_t st = gh_hl_line(gh_hl_lang("a.c"), 0, "x /* open", 9, k, 8, &nk);
    OK(st != 0);
    st = gh_hl_line(gh_hl_lang("a.c"), st, "in */ return", 12, k, 8, &nk);
    OK(st == 0 && nk == 2 && k[0].c == GH_C_COMMENT && k[1].c == GH_C_KEY);
}

/* ---- made to break them ---- */

static uint32_t rnd_s = 12345;
static uint32_t rnd(uint32_t n)
{
    rnd_s = rnd_s * 1664525u + 1013904223u;
    return (rnd_s >> 8) % n;
}

static void t_huge(void)
{
    static const char *const PAT[] = {
        "*", "_", "`", "[", "![", "](", "<", "<a href=\"", "<!--", ">", "> ", "- ", "1. ", "#", "|", "|-", "~~", "**a", "[a](", "[a][", "&", "&#",
        "\\", "a*b_", "<b>", "</b>", "``` ", "```\n", "- a\n  ", "| a |\n|---|\n", "> - ", "\n", "    x\n", "[x]: y\n", "***a** ", "@", "#1 ", "<li>", "<h1>",
        "https://", "(", ")", "a|b\n-|-\n", "\xF0", "\t", "* * ", "[![", "_a ", "*a ", "~~a ", ":+1:", "<img src=", "` `` ",
    };
    double worst = 0;
    const char *who = "";
    char *b = malloc(MDR_IN_MAX + 1);
    for (size_t i = 0; i < sizeof PAT / sizeof PAT[0]; i++) {
        size_t k = strlen(PAT[i]), n = MDR_IN_MAX;
        for (size_t j = 0; j < n; j++) b[j] = PAT[i][j % k];
        double t = now();
        mdr_doc_t *d = mdr_read(b, n, true);
        t = now() - t;
        OK(d != NULL);
        mdr_free(d);
        if (t > worst) worst = t, who = PAT[i];
        checks++;
        if (t > 12) fails++, printf("FAILED 1 MB of \"%s\": %.1f s\n", PAT[i], t);
    }
    printf("1 MB of the same mark, the slowest: \"%s\" %.2f s\n", who, worst);
    free(b);
}

static void fuzz(int rounds)
{
    static const char *const BITS[] = {
        "**", "*", "_", "`", "```", "\n", "\n\n", "- ", "  - ", "1. ", "> ", "# ", "|", "|--|--|", "[", "]", "(", ")", "](", "![", "<a href='x'>", "</a>",
        "<img src=x>", "<br>", "<!--", "-->", "&amp;", "&#65;", "\\", "word", " ", "    ", "\t", "https://a.bc/d", "#12", "@x", "~~", "<p align=center>", "</p>",
        "<li>", "[r]: u", "\r\n", "\xC3\xA9", "\xF0\x9F\x9A\x80", "\xFF", "---", "===", "- [x] ", "<summary>", "</summary>", ":tada:", "{", "}", "\"", ":", ",",
        "@@ -1,2 +3,4 @@", "+", "-", " ", "2026-12-22T10:00:00.1Z ", "##[error]", "##[group]", "\x1b[31m", "\x1b", "/*", "*/", "'", "//", "#", "\"\"\"", "1e9", "\\u", "\\ud83d", "null", "true",
    };
    for (int i = 0; i < rounds; i++) {
        gh_buf_t b = { 0 };
        int k = 1 + (int)rnd(60);
        for (int j = 0; j < k; j++) {
            if (rnd(12) == 0) {
                char c = (char)rnd(256);
                gh_buf_add(&b, &c, 1);
            } else {
                gh_buf_str(&b, BITS[rnd(sizeof BITS / sizeof BITS[0])]);
            }
        }
        size_t n = b.n - rnd(2) * (b.n ? 1 : 0);
        /* an exact copy, so that ASan sees one byte too many */
        char *m = malloc(n ? n : 1);
        memcpy(m, b.p, n);
        mdr_doc_t *d = mdr_read(m, n, i & 1);
        for (int j = 0; d && j < d->n; j++) {
            const mdr_block_t *q = &d->b[j];
            for (int s = 0; s < q->t.n; s++) {
                const mdr_span_t *sp = &q->t.sp[s];
                if (strlen(sp->text) > sp->len || sp->link >= d->nlink || sp->link2 >= d->nlink) fails++;
            }
        }
        mdr_free(d);
        free(m);
        gj_free(gj_parse(gh_strndup(b.p, n), n));
        gh_lines_free(gh_lines_diff(gh_strndup(b.p, n), n, "x.py"));
        gh_lines_free(gh_lines_log(gh_strndup(b.p, n), n, rnd(2) ? 1 : 0, 0));
        static const char *const F[] = { "a.c", "a.py", "a.html", "a.yml", "a.json", "a.sh", "a.js", "a.md", "a.css" };
        gh_lines_t *l = gh_lines_code(gh_strndup(b.p, n), n, F[rnd(9)]);
        for (int j = 0; l && j < l->n; j++) {
            gh_tok_t tk[16];
            int nk;
            gh_hl_line(l->lang, l->ln[j].st, l->text + l->ln[j].off, l->ln[j].len, tk, 16, &nk);
        }
        gh_lines_free(l);
        char o[200], r[GH_REPO_MAX];
        gh_link_t lk;
        gh_url_t u;
        int nx, la;
        char *z = gh_strndup(b.p, n);
        gh_url_parse(z, &u);
        gh_link_parse(z, &lk);
        gh_repo_parse(z, r);
        gh_path_join(o, sizeof o, "a/b", z);
        gh_url_join(o, sizeof o, "https://h/a", z);
        gh_link_header(z, &nx, &la);
        if (gh_token_goes("https://api.github.com", z)) fails++, printf("FAILED token to %s\n", z);
        gh_free(z);
        gh_buf_free(&b);
    }
    /* and a good answer with bytes changed */
    const char *J = "{\"items\":[{\"id\":123456789012,\"t\":\"a\\u00e9\\n\",\"l\":[{\"n\":\"bug\"}],\"o\":null,\"b\":false,\"x\":-1.5e+3}],\"total\":1}";
    for (int i = 0; i < rounds; i++) {
        size_t n = strlen(J);
        char *m = gh_strdup(J);
        for (int j = 0, k = 1 + (int)rnd(4); j < k; j++) m[rnd((uint32_t)n)] = (char)rnd(256);
        if (rnd(3) == 0) n = rnd((uint32_t)n + 1);
        gj_doc_t *d = gj_parse(m, n);
        if (d) gj_s(gj_root(d), "items.t");
        gj_free(d);
    }
    checks++;
}

int main(int argc, char **argv)
{
    if (argc > 1) rnd_s = (uint32_t)atoi(argv[1]);
    t_markdown();
    t_our_readme();
    t_json();
    t_rules();
    t_lines();
    t_huge();
    fuzz(argc > 2 ? atoi(argv[2]) : 60000);
    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
