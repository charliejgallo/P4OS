/*
 * CAUCE - the bench: the rules with plain cc, no LVGL.
 *
 *   cc -O2 -I../main cc_harness.c ../main/cc_game.c ../main/cc_levels.c \
 *      ../main/cc_art.c -lm -o /tmp/cch
 *
 *   /tmp/cch verify                  every level: parses, BFS least = the
 *                                    one written, its solution solves it
 *   /tmp/cch solve "<map>"           least moves and one solution
 *   /tmp/cch gen N LO HI COUNT SEED [stones] [metal] [cross] [blank%] [len]
 *                                    COUNT levels of N x N whose least is
 *                                    between LO and HI
 *   /tmp/cch show N                  level N (1-based) as text
 *   /tmp/cch ppm N FILE [W]          level N drawn with the game's own art,
 *                                    the box W pixels wide (default 712)
 *
 * The search: a breadth-first search over the positions of the movable
 * pieces, from the level until the first position whose channel runs from
 * the entry to the exit. Pieces of the same kind are the same piece, so a
 * position is just a kind per cell, four bits each (up to 36 cells: three
 * 64-bit words). The first layer that holds a solved position is the least
 * number of moves.
 */
#ifndef CC_NO_ART
#include "cc_art.h"
#endif
#include "cc_game.h"
#include "cc_levels.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* --------------------------------------------------------------------------
 * Positions as 192-bit keys
 * -------------------------------------------------------------------------- */

typedef struct {
    uint64_t w[3];
} pos_t;

static pos_t pos_of(const cc_board_t *b)
{
    pos_t k = { { 0, 0, 0 } };
    for (int i = 0; i < b->n * b->n; i++) {
        k.w[i / 16] |= (uint64_t)(b->kind[i] & 15) << (4 * (i % 16));
    }
    return k;
}

static void board_of(const cc_board_t *tmpl, pos_t k, cc_board_t *b)
{
    *b = *tmpl;
    for (int i = 0; i < b->n * b->n; i++) {
        b->kind[i] = (uint8_t)((k.w[i / 16] >> (4 * (i % 16))) & 15);
        if (b->kind[i] == CC_HOLE) b->hole = (int8_t)i;
    }
}

static uint64_t hash_pos(pos_t k)
{
    uint64_t h = k.w[0] * 0x9E3779B97F4A7C15ull ^ (k.w[1] + 0x632BE59BD9B4E019ull) * 0xC2B2AE3D27D4EB4Full ^
                 (k.w[2] + 0x165667B19E3779F9ull) * 0x27D4EB2F165667C5ull;
    h ^= h >> 29;
    h *= 0xBF58476D1CE4E5B9ull;
    return h ^ (h >> 32);
}

/* --------------------------------------------------------------------------
 * The search
 * -------------------------------------------------------------------------- */

static pos_t    *s_keys;
static int32_t  *s_parent;
static char     *s_move;
static uint32_t *s_table;       /* index + 1, 0 = empty */
static size_t    s_cap, s_count, s_tcap;

static void store_reset(size_t cap)
{
    if (cap > s_cap) {
        s_keys   = realloc(s_keys, cap * sizeof(pos_t));
        s_parent = realloc(s_parent, cap * sizeof(int32_t));
        s_move   = realloc(s_move, cap);
        s_cap    = cap;
        size_t t = 1;
        while (t < cap * 2) t <<= 1;
        s_table = realloc(s_table, t * sizeof(uint32_t));
        s_tcap  = t;
    }
    memset(s_table, 0, s_tcap * sizeof(uint32_t));
    s_count = 0;
}

/* Adds k if new; returns false if it was already there or there is no room. */
static bool store_add(pos_t k, int32_t parent, char move)
{
    size_t mask = s_tcap - 1;
    size_t i = (size_t)hash_pos(k) & mask;
    while (s_table[i]) {
        pos_t o = s_keys[s_table[i] - 1];
        if (o.w[0] == k.w[0] && o.w[1] == k.w[1] && o.w[2] == k.w[2]) return false;
        i = (i + 1) & mask;
    }
    if (s_count >= s_cap) return false;
    s_keys[s_count]   = k;
    s_parent[s_count] = parent;
    s_move[s_count]   = move;
    s_count++;
    s_table[i] = (uint32_t)s_count;
    return true;
}

/* Least moves from b to a solved position, -1 if none within the limit (or
 * deeper than max_depth); the solution (piece ways, 'U' 'R' 'D' 'L') goes to
 * sol if not NULL. */
static int solve(const cc_board_t *b0, char *sol, int sol_max, size_t limit, size_t *states,
                 int max_depth)
{
    store_reset(limit);
    store_add(pos_of(b0), -1, 0);
    size_t layer_start = 0, layer_end = 1;
    int depth = 0;
    cc_board_t b;
    for (;;) {
        for (size_t i = layer_start; i < layer_end; i++) {
            board_of(b0, s_keys[i], &b);
            if (cc_trace(&b, NULL)) {
                if (sol) {
                    int len = depth;
                    if (len >= sol_max) len = sol_max - 1;
                    sol[len] = 0;
                    int32_t at = (int32_t)i;
                    for (int d = depth - 1; d >= 0 && at >= 0; d--) {
                        if (d < len) sol[d] = s_move[at];
                        at = s_parent[at];
                    }
                }
                if (states) *states = s_count;
                return depth;
            }
        }
        if (layer_end == layer_start || depth >= max_depth) break;
        for (size_t i = layer_start; i < layer_end; i++) {
            board_of(b0, s_keys[i], &b);
            int hole = b.hole;
            for (int d = 0; d < 4; d++) {
                int cell = cc_neighbour(&b, hole, d);
                if (cell < 0 || b.mat[cell] != CC_WOOD) continue;
                cc_board_t nb = b;
                cc_slide(&nb, cell);
                /* The piece moved from 'cell' towards the hole: side d^2. */
                if (!store_add(pos_of(&nb), (int32_t)i, cc_way_of(d ^ 2)) &&
                    s_count >= s_cap) {
                    if (states) *states = s_count;
                    return -1;
                }
            }
        }
        layer_start = layer_end;
        layer_end   = s_count;
        depth++;
        if (layer_start == layer_end) break;
    }
    if (states) *states = s_count;
    return -1;
}

/* --------------------------------------------------------------------------
 * Text
 * -------------------------------------------------------------------------- */

static char glyph(const cc_board_t *b, int i)
{
    static const char WOOD[CC_NKINDS]  = { '.', '#', '-', '|', 'L', 'F', '7', 'J', '+' };
    static const char METAL[CC_NKINDS] = { '?', '?', 'h', 'i', '1', '2', '3', '4', 'x' };
    switch (b->mat[i]) {
    case CC_START: return "^>v<"[b->dir[i]];
    case CC_EXIT:  return "nesw"[b->dir[i]];
    case CC_STONE: return '@';
    case CC_METAL: return METAL[b->kind[i]];
    default:       return WOOD[b->kind[i]];
    }
}

static void map_of(const cc_board_t *b, char *out)
{
    int k = 0;
    for (int y = 0; y < b->n; y++) {
        if (y) out[k++] = '/';
        for (int x = 0; x < b->n; x++) out[k++] = glyph(b, y * b->n + x);
    }
    out[k] = 0;
}

static void print_board(const cc_board_t *b)
{
    for (int y = 0; y < b->n; y++) {
        printf("    ");
        for (int x = 0; x < b->n; x++) printf("%c ", glyph(b, y * b->n + x));
        printf("\n");
    }
}

/* --------------------------------------------------------------------------
 * verify
 * -------------------------------------------------------------------------- */

static int cmd_verify(void)
{
    int bad = 0;
    for (int i = 0; i < cc_level_count(); i++) {
        const cc_level_t *lv = cc_level_get(i);
        cc_board_t b;
        if (!cc_parse(lv->map, &b)) {
            printf("level %2d: BAD MAP %s\n", i + 1, lv->map);
            bad++;
            continue;
        }
        clock_t t0 = clock();
        size_t states = 0;
        char sol[128];
        int min = solve(&b, sol, sizeof sol, 40u << 20, &states, 99);
        double ms = (double)(clock() - t0) * 1000.0 / CLOCKS_PER_SEC;

        /* The solution written down has to solve it, in exactly min moves. */
        cc_board_t r = b;
        bool replay = (int)strlen(lv->sol) == lv->min;
        for (const char *p = lv->sol; *p && replay; p++) replay = cc_slide_dir(&r, *p);
        replay = replay && cc_trace(&r, NULL) > 0;
        bool ok = min == lv->min && min > 0 && replay;
        printf("level %2d  %dx%d  least %2d (written %2d)  way %2d  %9zu states %7.0f ms  %s%s\n",
               i + 1, b.n, b.n, min, lv->min, cc_trace(&r, NULL), states, ms,
               ok ? "ok" : "FAILED", replay ? "" : " (solution does not solve)");
        if (!ok) bad++;
    }
    printf("%s\n", bad ? "FAILED" : "ALL OK");
    return bad ? 1 : 0;
}

/* --------------------------------------------------------------------------
 * gen
 * -------------------------------------------------------------------------- */

static uint32_t s_rng = 1;
static uint32_t rnd(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return s_rng;
}
static int rndn(int n) { return (int)(rnd() % (uint32_t)n); }

static uint8_t kind_joining(int a, int b)
{
    uint8_t m = (uint8_t)((1u << a) | (1u << b));
    for (int k = CC_H; k <= CC_WN; k++) {
        cc_board_t t;
        memset(&t, 0, sizeof t);
        t.kind[0] = (uint8_t)k;
        if (cc_mask(&t, 0) == m) return (uint8_t)k;
    }
    return CC_BLANK;
}

/* A random way from the cell after the entry to the cell before the exit,
 * through wooden cells, written into b; may cross itself at a straight. */
static int s_path[CC_MAX_STEPS];
static int s_plen;
static int s_calls;

static bool walk(cc_board_t *b, int cell, int in, int goal, int goal_out, bool *used,
                 int depth, int want, bool cross_ok)
{
    if (++s_calls > 200000) return false;
    if (depth > 3 * CC_MAX_CELLS || depth > want + 2) return false;
    int order[4] = { 0, 1, 2, 3 };
    for (int i = 3; i > 0; i--) {
        int j = rndn(i + 1);
        int t = order[i]; order[i] = order[j]; order[j] = t;
    }
    if (cell == goal) {
        if (in == goal_out) return false;
        if (depth + 1 < want && rndn(4)) return false;   /* longer, please */
        b->kind[cell] = kind_joining(in, goal_out);
        s_path[s_plen++] = cell;
        return true;
    }
    for (int k = 0; k < 4; k++) {
        int out = order[k];
        if (out == in) continue;
        int next = cc_neighbour(b, cell, out);
        if (next < 0) continue;
        if (b->mat[next] != CC_WOOD) continue;
        if (used[next]) {
            /* Through a straight already laid across this way: a crossing,
             * and on to the cell beyond. */
            uint8_t perp = (out == CC_N || out == CC_S) ? CC_H : CC_V;
            if (!cross_ok || b->kind[next] != perp || next == goal) continue;
            int beyond = cc_neighbour(b, next, out);
            if (beyond < 0 || used[beyond] || b->mat[beyond] != CC_WOOD) continue;
            b->kind[cell] = kind_joining(in, out);
            b->kind[next] = CC_CROSS;
            used[cell] = true;
            s_path[s_plen++] = cell;
            s_path[s_plen++] = next;
            used[beyond] = true;
            if (walk(b, beyond, out ^ 2, goal, goal_out, used, depth + 2, want, cross_ok))
                return true;
            used[beyond] = false;
            s_plen -= 2;
            b->kind[next] = perp;
            used[cell] = false;
            continue;
        }
        b->kind[cell] = kind_joining(in, out);
        used[cell] = true;
        s_path[s_plen++] = cell;
        used[next] = true;
        if (walk(b, next, out ^ 2, goal, goal_out, used, depth + 1, want, cross_ok)) return true;
        used[next] = false;
        s_plen--;
        used[cell] = false;
    }
    return false;
}

static int s_blank = 25;      /* per cent of the fillers that are plain wood */
static int s_len   = 0;       /* cells the way should take, 0 = about half the board */

static bool make_solved(cc_board_t *b, int n, int stones, int metal, int cross, int want)
{
    memset(b, 0, sizeof *b);
    b->n = (uint8_t)n;
    const int cells = n * n;
    for (int i = 0; i < cells; i++) b->kind[i] = CC_BLANK;

    /* Entry and exit, apart, each opening towards the board. */
    int s, sd, e, ed, s_next, e_next;
    for (;;) {
        s = rndn(cells); sd = rndn(4);
        e = rndn(cells); ed = rndn(4);
        int dx = abs(s % n - e % n), dy = abs(s / n - e / n);
        if (s == e || dx + dy < n - 1) continue;
        s_next = cc_neighbour(b, s, sd);
        e_next = cc_neighbour(b, e, ed);
        if (s_next < 0 || e_next < 0 || s_next == e || e_next == s) continue;
        break;
    }
    b->mat[s] = CC_START; b->dir[s] = (uint8_t)sd; b->start = (int8_t)s;
    b->mat[e] = CC_EXIT;  b->dir[e] = (uint8_t)ed; b->exit  = (int8_t)e;

    /* Stones first, off the way that will be laid (retried if they cut it). */
    for (int k = 0, guard = 0; k < stones && guard < 200; k++, guard++) {
        int c = rndn(cells);
        if (b->mat[c] != CC_WOOD || c == s_next || c == e_next) { k--; continue; }
        b->mat[c] = CC_STONE;
    }

    bool used[CC_MAX_CELLS] = { false };
    s_plen = 0;
    s_calls = 0;
    used[s_next] = true;
    if (!walk(b, s_next, sd ^ 2, e_next, ed ^ 2, used, 0, want, cross > 0)) return false;

    int ncross = 0;
    for (int i = 0; i < s_plen; i++) if (b->kind[s_path[i]] == CC_CROSS) ncross++;
    if (cross > 0 && ncross == 0 && rndn(3)) return false;

    /* Metal on some of the way. */
    for (int k = 0; k < metal; k++) {
        int c = s_path[rndn(s_plen)];
        b->mat[c] = CC_METAL;
    }

    /* The hole and the fillers on what is left. */
    int free_cells[CC_MAX_CELLS], nf = 0;
    bool on_path[CC_MAX_CELLS] = { false };
    for (int i = 0; i < s_plen; i++) on_path[s_path[i]] = true;
    for (int i = 0; i < cells; i++) {
        if (b->mat[i] == CC_WOOD && !on_path[i]) free_cells[nf++] = i;
    }
    if (nf < 1) return false;
    int h = free_cells[rndn(nf)];
    b->kind[h] = CC_HOLE;
    b->hole = (int8_t)h;
    static const uint8_t FILL[] = { CC_BLANK, CC_BLANK, CC_H, CC_V, CC_NE, CC_ES, CC_SW,
                                    CC_WN, CC_H, CC_V, CC_CROSS };
    for (int i = 0; i < nf; i++) {
        int c = free_cells[i];
        if (c == h) continue;
        uint8_t k = rndn(100) < s_blank ? CC_BLANK : FILL[2 + rndn((int)sizeof FILL - 2)];
        if (k == CC_CROSS && !cross) k = CC_BLANK;
        b->kind[c] = k;
    }
    return cc_trace(b, NULL) > 0;
}

static int cmd_gen(int n, int lo, int hi, int count, uint32_t seed, int stones, int metal,
                   int cross, int blank, int len)
{
    s_blank = blank;
    s_len   = len;
    s_rng = seed ? seed : 1;
    int found = 0, tries = 0;
    size_t limit = n >= 6 ? (24u << 20) : (40u << 20);
    while (found < count && tries < 20000) {
        tries++;
        cc_board_t b;
        int want = s_len > 0 ? s_len : n * n / 2 + rndn(n * 2);
        if (!make_solved(&b, n, stones, metal, cross, want)) continue;
        /* Scramble with the hole, never straight back. */
        int steps = hi * 3 + rndn(hi * 3 + 1), last = -1;
        for (int k = 0; k < steps; k++) {
            int d, cell, guard = 0;
            do {
                d = rndn(4);
                cell = cc_neighbour(&b, b.hole, d);
            } while ((cell < 0 || b.mat[cell] != CC_WOOD || d == (last ^ 2)) && ++guard < 40);
            if (guard >= 40) break;
            cc_slide(&b, cell);
            last = d;
        }
        size_t states = 0;
        char sol[128];
        int min = solve(&b, sol, sizeof sol, limit, &states, hi);
        if (min < lo || min > hi) continue;
        char map[64];
        map_of(&b, map);
        printf("    { \"%s\", %2d, \"%s\" },   /* %zu states */\n", map, min, sol, states);
        fflush(stdout);
        found++;
    }
    return 0;
}

/* --------------------------------------------------------------------------
 * ppm: a level drawn with the game's own art, as the app lays it out
 * -------------------------------------------------------------------------- */

#ifndef CC_NO_ART
/* Blends an RGB565A8 sprite of side 'ss' onto fb (width fw) at (ox, oy). */
static void blend(uint16_t *fb, int fw, int ox, int oy, const uint8_t *spr, int ss)
{
    for (int y = 0; y < ss; y++) {
        for (int x = 0; x < ss; x++) {
            uint16_t c = (uint16_t)(spr[(y * ss + x) * 2] | (spr[(y * ss + x) * 2 + 1] << 8));
            int a = spr[ss * ss * 2 + y * ss + x];
            uint16_t *d = &fb[(size_t)(oy + y) * fw + ox + x];
            int r = ((c >> 11) * a + (*d >> 11) * (255 - a)) / 255;
            int g = (((c >> 5) & 63) * a + ((*d >> 5) & 63) * (255 - a)) / 255;
            int bl = ((c & 31) * a + (*d & 31) * (255 - a)) / 255;
            *d = (uint16_t)((r << 11) | (g << 5) | bl);
        }
    }
}

static int cmd_ppm(int idx, const char *path, int inner)
{
    cc_board_t b;
    if (idx < 0 || idx >= cc_level_count() || !cc_parse(cc_level_get(idx)->map, &b)) return 1;
    static float lut[256];
    cc_art_init(lut);
    cc_art_set_wood(b.n - 4);
    const int frame = cc_art_frame(inner);
    const int bw = inner + 2 * frame;
    uint16_t *fb = calloc((size_t)bw * bw, 2);
    cc_art_box(fb, bw, bw, frame, frame, inner, 77);
    const int s = inner / b.n;
    uint8_t *piece = malloc((size_t)s * s * 3);
    clock_t t0 = clock();
    for (int i = 0; i < b.n * b.n; i++) {
        if (i == b.hole) continue;
        cc_art_piece(piece, s, &b, i, (uint32_t)(idx * 131 + i * 31 + 7));
        blend(fb, bw, frame + (i % b.n) * s, frame + (i / b.n) * s, piece, s);
    }
    fprintf(stderr, "pieces %.1f ms\n", (double)(clock() - t0) * 1000.0 / CLOCKS_PER_SEC);
    /* The ball in the well. */
    int bs = cc_art_ball_size(s);
    uint8_t *ball = malloc((size_t)bs * bs * 3);
    float m[9] = { 0.8f, 0.6f, 0, -0.6f, 0.8f, 0, 0, 0, 1 };
    cc_art_ball(ball, s, m, 1.0f, 0.0f);
    float bc = cc_art_ball_center(s);
    blend(fb, bw, frame + (b.start % b.n) * s + s / 2 - (int)bc,
          frame + (b.start / b.n) * s + s / 2 - (int)bc, ball, bs);
    FILE *f = fopen(path, "wb");
    if (!f) return 1;
    fprintf(f, "P6\n%d %d\n255\n", bw, bw);
    for (int i = 0; i < bw * bw; i++) {
        uint16_t c = fb[i];
        unsigned char rgb[3] = { (unsigned char)((c >> 11) << 3), (unsigned char)(((c >> 5) & 63) << 2),
                                 (unsigned char)((c & 31) << 3) };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
    free(fb);
    free(piece);
    free(ball);
    return 0;
}
#endif

int main(int argc, char **argv)
{
    if (argc >= 2 && !strcmp(argv[1], "verify")) {
        return cmd_verify();
    }
    if (argc >= 3 && !strcmp(argv[1], "solve")) {
        cc_board_t b;
        if (!cc_parse(argv[2], &b)) {
            printf("bad map\n");
            return 1;
        }
        print_board(&b);
        size_t states;
        char sol[128];
        int min = solve(&b, sol, sizeof sol, 40u << 20, &states, 99);
        printf("least %d  %s  (%zu states)\n", min, sol, states);
        return 0;
    }
    if (argc >= 3 && !strcmp(argv[1], "show")) {
        int i = atoi(argv[2]) - 1;
        if (i < 0 || i >= cc_level_count()) return 1;
        cc_board_t b;
        cc_parse(cc_level_get(i)->map, &b);
        print_board(&b);
        return 0;
    }
#ifndef CC_NO_ART
    if (argc >= 4 && !strcmp(argv[1], "ppm")) {
        return cmd_ppm(atoi(argv[2]) - 1, argv[3], argc > 4 ? atoi(argv[4]) : 660);
    }
#endif
    if (argc >= 7 && !strcmp(argv[1], "gen")) {
        return cmd_gen(atoi(argv[2]), atoi(argv[3]), atoi(argv[4]), atoi(argv[5]),
                       (uint32_t)strtoul(argv[6], NULL, 10), argc > 7 ? atoi(argv[7]) : 0,
                       argc > 8 ? atoi(argv[8]) : 0, argc > 9 ? atoi(argv[9]) : 0,
                       argc > 10 ? atoi(argv[10]) : 25, argc > 11 ? atoi(argv[11]) : 0);
    }
    fprintf(stderr, "usage: verify | solve MAP | show N | ppm N FILE [inner] | gen N LO HI COUNT SEED "
                    "[stones] [metal] [cross] [blank%%] [len]\n");
    return 2;
}
