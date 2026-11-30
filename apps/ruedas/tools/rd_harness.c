/*
 * RUEDAS - the bench. Compiles the rules (and the art) with plain cc:
 *
 *   cd apps/ruedas/tools
 *   cc -O2 -I../main rd_harness.c ../main/rd_model.c ../main/rd_levels.c \
 *      ../main/rd_art.c -lm -o /tmp/rdh
 *
 *   /tmp/rdh geom                 every layout: slots, crossings, clearances
 *   /tmp/rdh verify               every level: solvable, and its minimum is
 *                                 the one written in rd_levels.c
 *   /tmp/rdh solve <lay> <scr>    least moves for one scramble
 *   /tmp/rdh gen <lay> <min> <count> [seed] [turns]
 *                                 scrambles whose least is exactly <min>
 *   /tmp/rdh ppm <level> <out.ppm> [W H [f [solved [shapes]]]]
 *                                 a level as the app draws it on a W*H
 *                                 screen (720x1280), track 0 turned f slots
 *                                 and lifted, solved instead of scrambled,
 *                                 the beads with their marks
 *
 * The solver measures moves the way the game counts them: one move is one
 * turn of one wheel by any amount. It searches from the scramble and from the
 * solved state at once, a layer at a time from whichever side is smaller,
 * and stops at the first layer where the two meet; the shortest of the
 * meetings in that layer is the least number of moves.
 */
#include "rd_art.h"
#include "rd_levels.h"
#include "rd_model.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef unsigned __int128 key_t128;

/* --------------------------------------------------------------------------
 * State keys: three bits a slot
 * -------------------------------------------------------------------------- */

static key_t128 encode(const rd_geom_t *g, const uint8_t *col)
{
    key_t128 k = 0;
    for (int s = 0; s < g->nslots; s++) {
        k |= (key_t128)(col[s] & 7) << (3 * s);
    }
    return k;
}

static void decode(const rd_geom_t *g, key_t128 k, uint8_t *col)
{
    for (int s = 0; s < g->nslots; s++) {
        col[s] = (uint8_t)((k >> (3 * s)) & 7);
    }
}

/* --------------------------------------------------------------------------
 * A growing open-addressing set with a depth per key
 * -------------------------------------------------------------------------- */

typedef struct {
    key_t128 *keys;
    uint8_t  *depth;
    size_t    cap, used;
} kset_t;

static uint64_t hash128(key_t128 k)
{
    uint64_t a = (uint64_t)k, b = (uint64_t)(k >> 64);
    uint64_t h = a * 0x9E3779B97F4A7C15ull ^ (b + 0x632BE59BD9B4E019ull) * 0xC2B2AE3D27D4EB4Full;
    h ^= h >> 29;
    return h;
}

static void kset_init(kset_t *s, size_t cap)
{
    s->cap   = cap;
    s->used  = 0;
    s->keys  = calloc(cap, sizeof(key_t128));
    s->depth = calloc(cap, 1);
    if (!s->keys || !s->depth) {
        fprintf(stderr, "out of memory\n");
        exit(2);
    }
}

static void kset_free(kset_t *s)
{
    free(s->keys);
    free(s->depth);
}

static int kset_get(const kset_t *s, key_t128 k)
{
    size_t m = s->cap - 1, i = hash128(k) & m;
    while (s->keys[i]) {
        if (s->keys[i] == k) return s->depth[i];
        i = (i + 1) & m;
    }
    return -1;
}

static void kset_put(kset_t *s, key_t128 k, int d);

static void kset_grow(kset_t *s)
{
    kset_t n;
    kset_init(&n, s->cap * 2);
    for (size_t i = 0; i < s->cap; i++) {
        if (s->keys[i]) kset_put(&n, s->keys[i], s->depth[i]);
    }
    kset_free(s);
    *s = n;
}

static void kset_put(kset_t *s, key_t128 k, int d)
{
    if ((s->used + 1) * 2 > s->cap) {
        kset_grow(s);
    }
    size_t m = s->cap - 1, i = hash128(k) & m;
    while (s->keys[i]) {
        if (s->keys[i] == k) return;
        i = (i + 1) & m;
    }
    s->keys[i]  = k;
    s->depth[i] = (uint8_t)d;
    s->used++;
}

/* --------------------------------------------------------------------------
 * Two-sided search
 * -------------------------------------------------------------------------- */

typedef struct {
    key_t128 *v;
    size_t    n, cap;
} klist_t;

static void kl_push(klist_t *l, key_t128 k)
{
    if (l->n == l->cap) {
        l->cap = l->cap ? l->cap * 2 : 1024;
        l->v   = realloc(l->v, l->cap * sizeof(key_t128));
        if (!l->v) { fprintf(stderr, "out of memory\n"); exit(2); }
    }
    l->v[l->n++] = k;
}

static size_t s_states;     /* states stored, for the report */

static int solve_min(const rd_geom_t *g, const uint8_t *start, int limit)
{
    uint8_t goal[RD_MAX_SLOTS];
    rd_reset(g, goal);
    key_t128 ks = encode(g, start), kg = encode(g, goal);
    if (ks == kg) return 0;

    kset_t  vis[2];
    klist_t fr[2] = { { 0 }, { 0 } };
    int     dep[2] = { 0, 0 };
    kset_init(&vis[0], 1 << 16);
    kset_init(&vis[1], 1 << 16);
    kset_put(&vis[0], ks, 0);  kl_push(&fr[0], ks);
    kset_put(&vis[1], kg, 0);  kl_push(&fr[1], kg);

    int best = -1;
    while (best < 0 && dep[0] + dep[1] < limit) {
        int side = (fr[0].n <= fr[1].n) ? 0 : 1;
        klist_t next = { 0 };
        uint8_t col[RD_MAX_SLOTS], tmp[RD_MAX_SLOTS];
        for (size_t i = 0; i < fr[side].n; i++) {
            decode(g, fr[side].v[i], col);
            for (int t = 0; t < g->ntracks; t++) {
                for (int k = 1; k < g->tr[t].n; k++) {
                    memcpy(tmp, col, (size_t)g->nslots);
                    rd_rotate(g, tmp, t, k);
                    key_t128 nk = encode(g, tmp);
                    int od = kset_get(&vis[1 - side], nk);
                    if (od >= 0) {
                        int len = dep[side] + 1 + od;
                        if (best < 0 || len < best) best = len;
                    }
                    if (kset_get(&vis[side], nk) < 0) {
                        kset_put(&vis[side], nk, dep[side] + 1);
                        kl_push(&next, nk);
                    }
                }
            }
        }
        free(fr[side].v);
        fr[side] = next;
        dep[side]++;
        if (fr[side].n == 0) break;
    }
    s_states = vis[0].used + vis[1].used;
    kset_free(&vis[0]);  kset_free(&vis[1]);
    free(fr[0].v);  free(fr[1].v);
    return best;
}

/* --------------------------------------------------------------------------
 * geom: what each layout looks like in numbers
 * -------------------------------------------------------------------------- */

static float dist2(float ax, float ay, float bx, float by)
{
    float dx = ax - bx, dy = ay - by;
    return dx * dx + dy * dy;
}

static int cmd_geom(void)
{
    int bad = 0;
    for (int L = 0; L < RD_LAY_COUNT; L++) {
        rd_geom_t g;
        if (!rd_geom_build(&g, L)) {
            printf("%-8s FAILED to build\n", rd_layout_name(L));
            bad++;
            continue;
        }
        int shared = 0;
        for (int s = 0; s < g.nslots; s++) shared += g.owner2[s] >= 0;

        /* Still: the closest two slots. */
        float still = 1e9f;
        for (int a = 0; a < g.nslots; a++)
            for (int b = a + 1; b < g.nslots; b++) {
                float d = sqrtf(dist2(g.sx[a], g.sy[a], g.sx[b], g.sy[b]));
                if (d < still) still = d;
            }

        /* Turning: every track's beads swept through a whole slot, against
         * every bead that stays put. */
        float moving = 1e9f;
        for (int t = 0; t < g.ntracks; t++) {
            bool on[RD_MAX_SLOTS] = { false };
            for (int k = 0; k < g.tr[t].n; k++) on[g.cyc[t][k]] = true;
            for (int k = 0; k < g.tr[t].n; k++) {
                for (int f = 0; f < 20; f++) {
                    float x, y;
                    rd_track_point(&g.tr[t], (float)k + f / 20.0f, &x, &y);
                    for (int s = 0; s < g.nslots; s++) {
                        if (on[s]) continue;
                        float d = sqrtf(dist2(x, y, g.sx[s], g.sy[s]));
                        if (d < moving) moving = d;
                    }
                }
            }
        }

        /* Bounds: beads inside the board, and every track reachable above
         * the touch limit (390). */
        float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
        for (int s = 0; s < g.nslots; s++) {
            if (g.sx[s] < x0) x0 = g.sx[s];
            if (g.sx[s] > x1) x1 = g.sx[s];
            if (g.sy[s] < y0) y0 = g.sy[s];
            if (g.sy[s] > y1) y1 = g.sy[s];
        }
        const float R = g.bead_d * 0.5f;
        bool out = (x0 - R < 10) || (x1 + R > 358) || (y0 - R < 52) || (y1 + R > 398);

        printf("%-8s tracks %d  slots %2d  crossings %d  bead %d  spacing",
               rd_layout_name(L), g.ntracks, g.nslots, shared, g.bead_d);
        for (int t = 0; t < g.ntracks; t++) printf(" %.1f", rd_track_spacing(&g.tr[t]));
        printf("\n         still %.1f  turning %.1f  box x %.0f..%.0f y %.0f..%.0f  hubs",
               still, moving, x0 - R, x1 + R, y0 - R, y1 + R);
        for (int t = 0; t < g.ntracks; t++) printf(" %d", g.hub[t]);
        printf("%s%s%s\n",
               still < g.bead_d + 2 ? "  STILL-OVERLAP" : "",
               moving < g.bead_d - 4 ? "  TURN-OVERLAP" : "",
               out ? "  OUT-OF-BOARD" : "");
        bad += still < g.bead_d + 2;
        bad += moving < g.bead_d - 4;
        bad += out;
    }
    return bad ? 1 : 0;
}

/* --------------------------------------------------------------------------
 * solve / gen / verify
 * -------------------------------------------------------------------------- */

static const char *const ENUM_NAMES[RD_LAY_COUNT] = {
    "PAR", "CRUCE", "OCHO", "CADENA", "FLOR", "TREBOL", "CRUZ", "TRIANGULO", "RONDA",
};

static int layout_by_name(const char *s)
{
    for (int L = 0; L < RD_LAY_COUNT; L++) {
        if (strcasecmp(s, rd_layout_name(L)) == 0 || strcasecmp(s, ENUM_NAMES[L]) == 0) return L;
    }
    return atoi(s);
}

static int cmd_solve(const char *lay, const char *scr)
{
    rd_geom_t g;
    if (!rd_geom_build(&g, layout_by_name(lay))) return 1;
    uint8_t col[RD_MAX_SLOTS];
    rd_reset(&g, col);
    if (!rd_apply_scramble(&g, col, scr)) {
        printf("bad scramble\n");
        return 1;
    }
    int m = solve_min(&g, col, 40);
    printf("%s %s -> %d moves (%zu states)\n", rd_layout_name(g.layout), scr, m, s_states);
    return 0;
}

static uint32_t s_rng = 12345;
static uint32_t rnd(void)
{
    s_rng ^= s_rng << 13;  s_rng ^= s_rng >> 17;  s_rng ^= s_rng << 5;
    return s_rng;
}

/* A scramble worth playing: every track turned at least once, and no slot
 * left alone where the solved state had it is not required, but a level
 * where a whole wheel is already right reads as a gift, so it is refused. */
static bool wheel_already_done(const rd_geom_t *g, const uint8_t *col)
{
    for (int t = 0; t < g->ntracks; t++) {
        bool done = true;
        for (int k = 0; k < g->tr[t].n; k++) {
            int s = g->cyc[t][k];
            if (g->owner2[s] < 0 && col[s] != g->goal[s]) { done = false; break; }
        }
        if (done) return true;
    }
    return false;
}

static int cmd_gen(int L, int want, int count, uint32_t seed, int turns)
{
    rd_geom_t g;
    if (!rd_geom_build(&g, L)) return 1;
    s_rng = seed ? seed : 12345;
    if (turns <= 0) turns = want + 2;
    int found = 0;
    for (int tries = 0; tries < 200000 && found < count; tries++) {
        char scr[128];
        int  pos = 0, last = -1;
        uint8_t col[RD_MAX_SLOTS];
        rd_reset(&g, col);
        bool used[RD_MAX_TRACKS] = { false };
        for (int i = 0; i < turns; i++) {
            int t;
            do { t = (int)(rnd() % (uint32_t)g.ntracks); } while (t == last);
            int k = 1 + (int)(rnd() % (uint32_t)(g.tr[t].n - 1));
            rd_rotate(&g, col, t, k);
            pos += snprintf(scr + pos, sizeof(scr) - (size_t)pos, "%c%d", 'a' + t, k);
            last = t;
            used[t] = true;
        }
        bool all = true;
        for (int t = 0; t < g.ntracks; t++) all = all && used[t];
        if (!all || wheel_already_done(&g, col)) continue;
        int m = solve_min(&g, col, want + 1);
        if (m == want) {
            printf("    { RD_LAY_%s, \"%s\", %d },\n", ENUM_NAMES[L], scr, m);
            fflush(stdout);
            found++;
        }
    }
    return found == count ? 0 : 1;
}

static int cmd_verify(void)
{
    int bad = 0;
    for (int i = 0; i < rd_level_count(); i++) {
        const rd_level_t *lv = rd_level_get(i);
        rd_geom_t g;
        if (!rd_geom_build(&g, lv->layout)) {
            printf("level %2d: layout %d does not build\n", i + 1, lv->layout);
            bad++;
            continue;
        }
        uint8_t col[RD_MAX_SLOTS];
        rd_reset(&g, col);
        if (!rd_apply_scramble(&g, col, lv->scramble)) {
            printf("level %2d: bad scramble '%s'\n", i + 1, lv->scramble);
            bad++;
            continue;
        }
        int m = solve_min(&g, col, lv->min + 1);
        bool ok = (m == lv->min) && m > 0;
        printf("level %2d  %-7s %-22s min %d  solver %d  %8zu states  %s\n",
               i + 1, rd_layout_name(lv->layout), lv->scramble, lv->min, m,
               s_states, ok ? "ok" : "MISMATCH");
        bad += !ok;
    }
    printf("%s\n", bad ? "FAILED" : "ALL OK");
    return bad ? 1 : 0;
}

/* --------------------------------------------------------------------------
 * ppm: a level as the app draws it, without LVGL
 * -------------------------------------------------------------------------- */

static void blend_sprite(uint16_t *fb, int W, int H, const uint8_t *spr, int sw, int sh,
                         int x0, int y0)
{
    const uint8_t *alpha = spr + (size_t)sw * sh * 2;
    for (int y = 0; y < sh; y++) {
        int py = y0 + y;
        if (py < 0 || py >= H) continue;
        for (int x = 0; x < sw; x++) {
            int px = x0 + x;
            if (px < 0 || px >= W) continue;
            int a = alpha[y * sw + x];
            if (!a) continue;
            uint16_t c = (uint16_t)(spr[(y * sw + x) * 2] | (spr[(y * sw + x) * 2 + 1] << 8));
            uint16_t d = fb[py * W + px];
            int sr = (c >> 11) << 3, sg = ((c >> 5) & 63) << 2, sb = (c & 31) << 3;
            int dr = (d >> 11) << 3, dg = ((d >> 5) & 63) << 2, db = (d & 31) << 3;
            int r = (sr * a + dr * (255 - a)) / 255;
            int gg = (sg * a + dg * (255 - a)) / 255;
            int b = (sb * a + db * (255 - a)) / 255;
            fb[py * W + px] = (uint16_t)(((r >> 3) << 11) | ((gg >> 2) << 5) | (b >> 3));
        }
    }
}

/* The spokes turned by 'deg' degrees, nearest pixel: enough for a picture. */
static void blend_rotated(uint16_t *fb, int W, int H, const uint8_t *spr, int sw,
                          float cx, float cy, float deg)
{
    float ca = cosf(-deg * 3.14159265f / 180.0f), sa = sinf(-deg * 3.14159265f / 180.0f);
    const uint8_t *alpha = spr + (size_t)sw * sw * 2;
    float c = sw * 0.5f;
    for (int y = (int)(cy - c); y < (int)(cy + c) + 1; y++) {
        for (int x = (int)(cx - c); x < (int)(cx + c) + 1; x++) {
            if (x < 0 || y < 0 || x >= W || y >= H) continue;
            float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
            int sx = (int)(c + dx * ca - dy * sa), sy = (int)(c + dx * sa + dy * ca);
            if (sx < 0 || sy < 0 || sx >= sw || sy >= sw) continue;
            int a = alpha[sy * sw + sx];
            if (!a) continue;
            uint16_t cc = (uint16_t)(spr[(sy * sw + sx) * 2] | (spr[(sy * sw + sx) * 2 + 1] << 8));
            uint16_t d = fb[y * W + x];
            int sr = (cc >> 11) << 3, sg = ((cc >> 5) & 63) << 2, sb = (cc & 31) << 3;
            int dr = (d >> 11) << 3, dg = ((d >> 5) & 63) << 2, db = (d & 31) << 3;
            int r = (sr * a + dr * (255 - a)) / 255;
            int gg = (sg * a + dg * (255 - a)) / 255;
            int b = (sb * a + db * (255 - a)) / 255;
            fb[y * W + x] = (uint16_t)(((r >> 3) << 11) | ((gg >> 2) << 5) | (b >> 3));
        }
    }
}

static int cmd_ppm(int level, const char *out, int W, int H, float f, int solved, int shapes)
{
    const rd_level_t *lv = rd_level_get(level - 1);
    rd_geom_t g, sg;
    if (!rd_geom_build(&g, lv->layout)) return 1;
    uint8_t col[RD_MAX_SLOTS];
    rd_reset(&g, col);
    if (!solved) rd_apply_scramble(&g, col, lv->scramble);

    rd_view_t v;
    rd_art_view(&v, W, H);
    v.mat = rd_art_material(lv->layout);
    rd_art_fit(&g, &v, &sg, 2.4f);

    uint16_t *fb = malloc((size_t)W * H * 2);
    clock_t c0 = clock();
    rd_art_wood(fb, &v, 0, H);
    clock_t c1 = clock();
    rd_art_tracks(fb, &v, &sg, 0, H);
    clock_t c2 = clock();
    fprintf(stderr, "wood %.1f ms, tracks %.1f ms (scale %.2f, bead %d)\n",
            (c1 - c0) * 1000.0 / CLOCKS_PER_SEC, (c2 - c1) * 1000.0 / CLOCKS_PER_SEC, v.s, sg.bead_d);

    /* the plates' spokes and knobs */
    for (int t = 0; t < sg.ntracks; t++) {
        float pr = rd_art_plate_radius(&v, &sg, t);
        if (pr <= 0) continue;
        int kr = rd_art_knob_radius(pr);
        if (sg.tr[t].len == 0.0f) {
            int ss = rd_art_spokes_size(pr);
            uint8_t *sp = malloc((size_t)ss * ss * 3);
            rd_art_spokes(sp, pr, sg.tr[t].n, sg.tr[t].phase, kr, v.mat.steel);
            float deg = (t == 0 ? f : 0.0f) * 360.0f / sg.tr[t].n;
            blend_rotated(fb, W, H, sp, ss, sg.tr[t].cx, sg.tr[t].cy, deg);
            free(sp);
        }
        int ks = rd_art_knob_size(kr);
        uint8_t *kn = malloc((size_t)ks * ks * 3);
        rd_art_knob(kn, kr, t, v.mat.steel);
        blend_sprite(fb, W, H, kn, ks, ks, (int)(sg.tr[t].cx - kr - 3), (int)(sg.tr[t].cy - kr - 3));
        free(kn);
    }

    const int sw = rd_art_bead_size(sg.bead_d);
    const float cc = rd_art_bead_center(sg.bead_d);
    uint8_t *spr[2][RD_NCOLORS];
    for (int l = 0; l < 2; l++)
        for (int c = 0; c < RD_NCOLORS; c++) {
            spr[l][c] = malloc((size_t)sw * sw * 3);
            rd_art_bead(spr[l][c], sg.bead_d, c, l == 1, shapes);
        }
    bool on0[RD_MAX_SLOTS] = { false };
    for (int k = 0; k < sg.tr[0].n; k++) on0[sg.cyc[0][k]] = true;
    for (int s = 0; s < sg.nslots; s++) {
        if (on0[s] && f != 0.0f) continue;
        blend_sprite(fb, W, H, spr[0][col[s]], sw, sw, (int)floorf(sg.sx[s] - cc + 0.5f),
                     (int)floorf(sg.sy[s] - cc + 0.5f));
    }
    if (f != 0.0f) {
        for (int k = 0; k < sg.tr[0].n; k++) {
            float x, y;
            rd_track_point(&sg.tr[0], (float)k + f, &x, &y);
            int s = sg.cyc[0][k];
            blend_sprite(fb, W, H, spr[1][col[s]], sw, sw, (int)floorf(x - cc + 0.5f),
                         (int)floorf(y - cc + 0.5f));
        }
    }

    /* the stars and the thumbnail in a corner, to look at them */
    uint8_t *st = malloc(110 * 110 * 3);
    rd_art_star(st, 110, true);
    blend_sprite(fb, W, H, st, 110, 110, 20, 20);
    rd_art_star(st, 110, false);
    blend_sprite(fb, W, H, st, 110, 110, 140, 20);
    free(st);
    uint8_t *th = malloc(130 * 130 * 3);
    rd_art_thumb(th, 130, &g);
    blend_sprite(fb, W, H, th, 130, 130, W - 150, 10);
    free(th);

    FILE *fp = fopen(out, "wb");
    if (!fp) return 1;
    fprintf(fp, "P6\n%d %d\n255\n", W, H);
    for (int i = 0; i < W * H; i++) {
        uint16_t c = fb[i];
        unsigned char px[3] = { (unsigned char)((c >> 11) << 3),
                                (unsigned char)(((c >> 5) & 63) << 2),
                                (unsigned char)((c & 31) << 3) };
        fwrite(px, 1, 3, fp);
    }
    fclose(fp);
    free(fb);
    for (int l = 0; l < 2; l++)
        for (int c = 0; c < RD_NCOLORS; c++) free(spr[l][c]);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: rdh geom | verify | solve <lay> <scr> | "
                        "gen <lay> <min> <count> [seed] [turns] | ppm <level> <out> [W H f solved shapes]\n");
        return 2;
    }
    if (!strcmp(argv[1], "geom"))   return cmd_geom();
    if (!strcmp(argv[1], "verify")) return cmd_verify();
    if (!strcmp(argv[1], "solve") && argc >= 4) return cmd_solve(argv[2], argv[3]);
    if (!strcmp(argv[1], "gen") && argc >= 5)
        return cmd_gen(layout_by_name(argv[2]), atoi(argv[3]), atoi(argv[4]),
                       argc > 5 ? (uint32_t)strtoul(argv[5], NULL, 10) : 0,
                       argc > 6 ? atoi(argv[6]) : 0);
    if (!strcmp(argv[1], "ppm") && argc >= 4)
        return cmd_ppm(atoi(argv[2]), argv[3], argc > 5 ? atoi(argv[4]) : 720,
                       argc > 5 ? atoi(argv[5]) : 1280, argc > 6 ? (float)atof(argv[6]) : 0.0f,
                       argc > 7 ? atoi(argv[7]) : 0, argc > 8 ? atoi(argv[8]) : 0);
    fprintf(stderr, "unknown command\n");
    return 2;
}
