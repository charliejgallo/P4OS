/*
 * PUENTES - every level passed on the Mac, with the game's own physics.
 *
 * For each level it builds bridges from a few patterns (a deck of road
 * beams on the grid, a truss over it or under it, in wood or steel, struts
 * and cables to the level's other anchors, a hump for a mast, a leaf with
 * hydraulics for a tall one), tests each one as the game does, and prints
 * the cheapest that got everything across, with what it cost and how long
 * the physics took. A level nobody passes within its budget is an error.
 *
 *   cc -O2 -DPU_HOST -I apps/puentes/main -o /tmp/pt apps/puentes/tools/pu_test.c \
 *      apps/puentes/main/pu_phys.c apps/puentes/main/pu_terrain.c apps/puentes/main/pu_levels.c -lm
 *   /tmp/pt              all levels
 *   /tmp/pt 7            level 8 (from 0), every pattern tried
 *   /tmp/pt 7 dump       ... and the best bridge as joints and beams
 *   /tmp/pt -1 save DIR  all of them, each best bridge saved as DIR/NN.br (the
 *                        game's file: copied to the card's data/puentes, the
 *                        levels open with it built)
 */
#include "pu_phys.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct {
    int   truss;    /* 0 none, 1 over, -1 under */
    float h;        /* its height */
    int   mat;      /* its chords' material */
    int   dmat;     /* its diagonals' */
    int   arch;     /* 1: deepest in the middle */
    int   sup;      /* struts and cables to the other anchors */
    float hump;     /* the deck's rise in the middle */
    int   panel;    /* the deck's step, half metres (4 = 2 m, 2 = 1 m) */
    int   hyd;      /* a leaf lifted by hydraulics */
    int   chord;    /* a beam of the chords' material beside each road */
} pattern_t;

static int snap(float v)
{
    return (int)floorf(v * 2.0f + 0.5f);
}

static float deck_y(const pu_level_t *L, const pattern_t *p, float x)
{
    float s = L->span, u = (x - s * 0.5f) / (s * 0.5f);
    return L->yr * x / s + p->hump * (1.0f - u * u);
}

static bool add(pu_design_t *d, const pu_level_t *L, const pu_terrain_t *t, int x0, int y0, int x1, int y1, int mat)
{
    int r = pu_design_add(d, L, t, x0, y0, x1, y1, mat);
    return r == PU_ADD_OK || r == PU_ADD_DUP;
}

static bool build(pu_design_t *d, const pu_level_t *L, const pu_terrain_t *t, const pattern_t *p)
{
    pu_design_init(d, t);
    int n = L->span * 2 / p->panel;
    int dx[64], dy[64];
    int nd = 0;
    for (int i = 0; i <= n; i++) {
        int gx = i * p->panel;
        if (i == n) gx = L->span * 2;
        dx[nd] = gx;
        dy[nd] = snap(deck_y(L, p, gx * 0.5f));
        nd++;
    }
    if (dx[nd - 1] == dx[nd - 2]) nd--;
    bool ok = true;
    for (int i = 0; i + 1 < nd; i++) ok &= add(d, L, t, dx[i], dy[i], dx[i + 1], dy[i + 1], PU_ROAD);
    if (!ok) return false;
    if (p->chord) {
        for (int i = 0; i + 1 < nd; i++) ok &= add(d, L, t, dx[i], dy[i], dx[i + 1], dy[i + 1], p->mat);
        if (!ok) return false;
    }
    /* the truss: a Warren girder over or under the deck */
    if (p->truss) {
        int tx[64], ty[64];
        for (int i = 0; i + 1 < nd; i++) {
            tx[i] = (dx[i] + dx[i + 1]) / 2;
            float h = p->h;
            if (p->arch) {
                float u = (tx[i] * 0.5f - L->span * 0.5f) / (L->span * 0.5f);
                h = 1.0f + (p->h - 1.0f) * (1.0f - u * u);
            }
            ty[i] = (dy[i] + dy[i + 1]) / 2 + p->truss * snap(h);
            ok &= add(d, L, t, dx[i], dy[i], tx[i], ty[i], p->dmat);
            ok &= add(d, L, t, tx[i], ty[i], dx[i + 1], dy[i + 1], p->dmat);
            if (i > 0) ok &= add(d, L, t, tx[i - 1], ty[i - 1], tx[i], ty[i], p->mat);
        }
        if (!ok) return false;
    }
    /* the other anchors: cables from those above, struts from those below */
    if (p->sup) {
        for (int k = 0; k < t->nanch; k++) {
            int ax = t->ax[k], ay = t->ay[k];
            bool on_deck = false;
            for (int i = 0; i < nd; i++) on_deck |= dx[i] == ax && dy[i] == ay;
            if (on_deck) continue;
            float ddy = 0;
            /* the deck's height over the anchor */
            for (int i = 0; i + 1 < nd; i++) {
                if (ax >= dx[i] && ax <= dx[i + 1]) ddy = dy[i] + (dy[i + 1] - dy[i]) * (ax - dx[i]) / (float)(dx[i + 1] - dx[i] + 1e-6f);
            }
            if (ax < 0) ddy = 0;
            if (ax > L->span * 2) ddy = L->yr * 2;
            bool above = ay > ddy;
            int mat = above && (L->mats & PU_M(PU_CABLE)) ? PU_CABLE : p->mat;
            float reach = PU_MAT[mat].maxlen * 2.0f;
            int made = 0;
            for (int i = 0; i < nd; i++) {
                float ex = dx[i] - ax, ey = dy[i] - ay;
                float l = sqrtf(ex * ex + ey * ey);
                if (l > reach || l < 1) continue;
                if (mat == PU_CABLE && (dx[i] == 0 || dx[i] == L->span * 2)) continue;
                if (mat == PU_CABLE) {
                    /* cables on their own half */
                    bool left = ax < L->span;
                    if (left != (dx[i] < L->span)) continue;
                }
                if (mat != PU_CABLE && made >= 2) break;
                if (add(d, L, t, ax, ay, dx[i], dy[i], mat)) made++;
            }
        }
    }
    /* a leaf: a hydraulic from the tower to the deck */
    if (p->hyd) {
        int best = -1;
        float bl = 0;
        for (int k = 0; k < t->nanch; k++) {
            if (t->ay[k] > 4 && t->ax[k] < L->span) best = k;
        }
        if (best < 0) return false;
        int ax = t->ax[best], ay = t->ay[best];
        /* to the truss's top nodes or the deck's, the nearest within reach past 2 m */
        int bx = 0, by = 0;
        for (int i = 0; i < d->nn; i++) {
            if (i < d->nanch) continue;
            float ex = d->gx[i] - ax, ey = d->gy[i] - ay, l = sqrtf(ex * ex + ey * ey);
            if (l > PU_MAT[PU_HYD].maxlen * 2 || d->gx[i] < 4) continue;
            if (d->gx[i] > bl) {
                bl = d->gx[i];
                bx = d->gx[i];
                by = d->gy[i];
            }
        }
        if (bl == 0) return false;
        if (!add(d, L, t, ax, ay, bx, by, PU_HYD)) return false;
    }
    return true;
}

typedef struct {
    int    state, why;
    float  t, maxr;
    int    breaks;
    double us;
} result_t;

static result_t run(const pu_level_t *L, const pu_design_t *d)
{
    static pu_sim_t s;
    pu_sim_build(&s, L, d);
    result_t r = { 0 };
    clock_t c0 = clock();
    int frames = 0;
    while (s.state == PU_RUN && s.t < 90) {
        pu_sim_step(&s);
        frames++;
        if (getenv("PU_TRACE") && frames % 15 == 0) {
            float x, y, a;
            pu_veh_pose(&s, &s.veh[0], &x, &y, &a);
            int nbk = 0;
            for (int m = 0; m < PU_MATS; m++) nbk += (int)s.breaks[m];
            printf("    t=%.2f car %.2f,%.2f ang %.0f on %d%d maxr %.2f breaks %d\n", s.t, x, y, a * 57.3f, s.veh[0].on[0],
                   s.veh[0].on[1], s.max_ratio, nbk);
        }
        if (s.max_ratio > r.maxr && s.crossing) r.maxr = s.max_ratio;
    }
    r.us = (double)(clock() - c0) * 1e6 / CLOCKS_PER_SEC / frames;
    r.state = s.state;
    r.why = s.why;
    r.t = s.t;
    for (int m = 0; m < PU_MATS; m++) r.breaks += (int)s.breaks[m];
    return r;
}

static const char *WHY[] = { "", "fell", "stuck", "boat", "time" };
static const char *MAT[] = { "road", "wood", "steel", "cable", "hyd" };

static bool robust(const result_t *r)
{
    return r->state == PU_WON && r->breaks == 0 && r->maxr <= 0.92f;
}

/* Cheaper while it still passes: take beams out, steel to wood */
static int32_t optimise(pu_design_t *d, const pu_level_t *L, result_t *res, int *sims)
{
    bool better = true;
    int32_t cost = pu_design_cost(d);
    for (int pass = 0; pass < 3 && better; pass++) {
        better = false;
        for (int i = d->nb - 1; i >= 0; i--) {
            if (d->bm[i] == PU_ROAD) continue;
            for (int op = 0; op < 3; op++) {
                pu_design_t e = *d;
                if (op == 0) {
                    pu_design_del_beam(&e, i);
                } else if (op == 1) {
                    if (e.bm[i] != PU_STEEL || pu_beam_len(&e, i) > PU_MAT[PU_WOOD].maxlen ||
                        !(L->mats & PU_M(PU_WOOD)))
                        continue;
                    e.bm[i] = PU_WOOD;
                } else {
                    /* a strut that only pulls is cheaper as a cable */
                    if (e.bm[i] == PU_CABLE || e.bm[i] == PU_HYD || !(L->mats & PU_M(PU_CABLE))) continue;
                    e.bm[i] = PU_CABLE;
                }
                int32_t c = pu_design_cost(&e);
                if (c >= cost) continue;
                result_t r = run(L, &e);
                (*sims)++;
                if (robust(&r)) {
                    *d = e;
                    cost = c;
                    *res = r;
                    better = true;
                    break;
                }
            }
            if (i > d->nb) i = d->nb;
        }
    }
    return cost;
}

typedef struct {
    pattern_t p;
    int32_t   cost;
} cand_t;

static int cmp_cand(const void *a, const void *b)
{
    return ((const cand_t *)a)->cost - ((const cand_t *)b)->cost;
}

static const char *pname(const pattern_t *p, char *buf, size_t n)
{
    snprintf(buf, n, "%s h%.1f%s %s/%s sup%d hump%.1f panel%d%s%s", p->truss > 0 ? "over" : p->truss < 0 ? "under" : "none",
             p->h, p->arch ? " arch" : "", MAT[p->mat], MAT[p->dmat], p->sup, p->hump, p->panel, p->hyd ? " hyd" : "",
             p->chord ? " chord" : "");
    return buf;
}

int main(int argc, char **argv)
{
    int only = argc > 1 ? atoi(argv[1]) : -1;
    bool dump = argc > 2 && !strcmp(argv[2], "dump");
    bool verbose = argc > 2 && !strcmp(argv[2], "v");
    const char *save_dir = argc > 3 && !strcmp(argv[2], "save") ? argv[3] : NULL;
    int fails = 0;
    double worst_us = 0;
    static const float HS[] = { 1, 1.5f, 2, 2.5f, 3, 4 };
    static cand_t cand[20000];
    for (int li = 0; li < PU_LEVELS; li++) {
        if (only >= 0 && li != only) continue;
        const pu_level_t *L = &PU_LEVEL[li];
        pu_terrain_t t;
        pu_terrain_build(L, &t);
        int nc = 0;
        bool hy = (L->mats & PU_M(PU_HYD)) != 0;
        for (int hyd = hy ? 1 : 0; hyd <= (hy ? 1 : 0); hyd++)
        for (int panel = 4; panel >= 2; panel -= 2)
        for (int hu = 0; hu <= (L->mast ? 5 : 0); hu++)
        for (int tr = -1; tr <= 1; tr++)
        for (int hi = 0; hi < (tr ? 6 : 1); hi++)
        for (int arch = 0; arch <= (tr && hi > 1 ? 1 : 0); arch++)
        for (int mat = PU_WOOD; mat <= PU_STEEL; mat++)
        for (int dmat = PU_WOOD; dmat <= PU_STEEL; dmat++)
        for (int sup = 0; sup <= 1; sup++)
        for (int chord = 0; chord <= 1; chord++) {
            if (!(L->mats & PU_M(mat)) || !(L->mats & PU_M(dmat))) continue;
            if (chord && !tr) continue;
            if (!tr && (mat != dmat || (mat == PU_STEEL && !sup))) continue;
            if (hu && panel == 4 && hu > 2) continue;
            pattern_t p = { tr, HS[hi], mat, dmat, arch, sup, hu * 0.5f, panel, hyd, chord };
            pu_design_t d;
            if (!build(&d, L, &t, &p)) continue;
            if (nc < (int)(sizeof cand / sizeof cand[0])) {
                cand[nc].p = p;
                cand[nc].cost = pu_design_cost(&d);
                nc++;
            }
        }
        qsort(cand, (size_t)nc, sizeof cand[0], cmp_cand);
        int sims = 0, found = -1;
        result_t r0 = { 0 };
        char nm[96];
        for (int k = 0; k < nc && sims < 1500; k++) {
            pu_design_t d;
            build(&d, L, &t, &cand[k].p);
            result_t r = run(L, &d);
            sims++;
            if (r.us > worst_us) worst_us = r.us;
            if (verbose) {
                printf("  %-44s $%6d %s %s t=%.1f maxr=%.2f breaks=%d %.0f us\n", pname(&cand[k].p, nm, sizeof nm),
                       cand[k].cost, r.state == PU_WON ? "WON " : "lost", WHY[r.why], r.t, r.maxr, r.breaks, r.us);
            }
            if (robust(&r)) {
                found = k;
                r0 = r;
                break;
            }
        }
        if (found < 0) {
            printf("%2d %-18s NOT PASSED (%d of %d tried)\n", li + 1, L->name, sims, nc);
            fails++;
            continue;
        }
        pu_design_t d;
        build(&d, L, &t, &cand[found].p);
        int32_t c0 = cand[found].cost;
        result_t r = r0;
        int32_t c = optimise(&d, L, &r, &sims);
        if (r.us > worst_us) worst_us = r.us;
        /* a bridge that passes cleanly within the three stars' cost */
        bool ok = c <= L->star3;
        if (!ok) fails++;
        int star3 = (c + 99) / 100 * 100, star2 = (int)(star3 * 1.15f + 99) / 100 * 100;
        int budget = (int)(star3 * 1.35f + 99) / 100 * 100;
        printf("%2d %-18s $%6d -> $%6d (budget %6d, **%d ***%d) %s  [%s] t=%.1f maxr=%.2f %.0f us/frame, %d sims"
               "  => %d/%d/%d\n",
               li + 1, L->name, c0, c, L->budget, L->star2, L->star3, ok ? "ok" : "FAIL", pname(&cand[found].p, nm, sizeof nm), r.t,
               r.maxr, r.us, sims, budget, star2, star3);
        if (save_dir) {
            /* the game's own file (pu_save.c): the bridge opens built in the simulator */
            char path[512];
            snprintf(path, sizeof path, "%s/%02d.br", save_dir, li);
            FILE *f = fopen(path, "wb");
            if (f) {
                struct {
                    uint32_t magic;
                    uint16_t nn, nb, nanch, pad;
                } h = { 0x50554232u, (uint16_t)d.nn, (uint16_t)d.nb, (uint16_t)d.nanch, 0 };
                fwrite(&h, 1, sizeof h, f);
                fwrite(d.gx, 2, (size_t)d.nn, f);
                fwrite(d.gy, 2, (size_t)d.nn, f);
                fwrite(d.ba, 2, (size_t)d.nb, f);
                fwrite(d.bb, 2, (size_t)d.nb, f);
                fwrite(d.bm, 1, (size_t)d.nb, f);
                fclose(f);
            }
        }
        if (dump) {
            for (int i = 0; i < d.nb; i++) {
                printf("  %s (%.1f,%.1f)-(%.1f,%.1f)\n", MAT[d.bm[i]], d.gx[d.ba[i]] * 0.5f, d.gy[d.ba[i]] * 0.5f,
                       d.gx[d.bb[i]] * 0.5f, d.gy[d.bb[i]] * 0.5f);
            }
        }
        fflush(stdout);
    }
    printf("worst physics frame on the Mac: %.0f us\n", worst_us);
    return fails ? 1 : 0;
}
