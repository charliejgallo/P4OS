/*
 * PUENTES - a frame on the Mac, to look at the picture without the simulator
 *
 *   cc -O2 -DPU_HOST -I apps/puentes/main -o /tmp/pr apps/puentes/tools/pu_render.c \
 *      apps/puentes/main/pu_phys.c apps/puentes/main/pu_terrain.c apps/puentes/main/pu_levels.c \
 *      apps/puentes/main/pu_gfx.c apps/puentes/main/pu_draw.c -lm
 *   /tmp/pr out.ppm <level 0..29> <seconds> [w h] [edit] [stress]
 */
#include "pu_draw.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void truss(pu_design_t *d, const pu_level_t *L, const pu_terrain_t *t)
{
    pu_design_init(d, t);
    int n = L->span / 2;
    for (int i = 0; i < n; i++) {
        int x0 = i * 4, x1 = (i + 1) * 4;
        int y0 = L->yr * x0 / L->span, y1 = L->yr * x1 / L->span;
        pu_design_add(d, L, t, x0, y0, x1, y1, PU_ROAD);
        pu_design_add(d, L, t, x0, y0, x0 + 2, y0 - 4, PU_STEEL);
        pu_design_add(d, L, t, x0 + 2, y0 - 4, x1, y1, PU_STEEL);
        if (i > 0) pu_design_add(d, L, t, x0 - 2, y0 - 4, x0 + 2, y0 - 4, PU_WOOD);
        pu_design_add(d, L, t, x0, y0, x0 + 2, y0 + 5, PU_WOOD);
        pu_design_add(d, L, t, x0 + 2, y0 + 5, x1, y1, PU_WOOD);
        if (i > 0) pu_design_add(d, L, t, x0 - 2, y0 + 5, x0 + 2, y0 + 5, PU_STEEL);
    }
    for (int k = 0; k < t->nanch; k++) {
        if (t->ay[k] > 4) {
            for (int i = 1; i < n; i++) pu_design_add(d, L, t, t->ax[k], t->ay[k], i * 4, 0, PU_CABLE);
        }
    }
}

int main(int argc, char **argv)
{
    if (argc < 4) return 1;
    int li = atoi(argv[2]);
    float T = (float)atof(argv[3]);
    int W = argc > 5 ? atoi(argv[4]) : 720, H = argc > 5 ? atoi(argv[5]) : 1280;
    bool edit = false, stress = false;
    for (int i = 4; i < argc; i++) {
        if (!strcmp(argv[i], "edit")) edit = true;
        if (!strcmp(argv[i], "stress")) stress = true;
    }
    const pu_level_t *L = &PU_LEVEL[li];
    static pu_terrain_t ter;
    pu_terrain_build(L, &ter);
    static pu_design_t d;
    truss(&d, L, &ter);
    static pu_sim_t s;
    pu_sim_build(&s, L, &d);
    while (s.t < T) pu_sim_step(&s);
    uint16_t *px = calloc((size_t)W * H, 2);
    pu_tgt_t t = { px, W, H, W, 0, 0, W, H };
    pu_view_t v = { 0 };
    v.mode = edit ? PU_VIEW_EDIT : PU_VIEW_TEST;
    v.L = L;
    v.ter = &ter;
    v.des = &d;
    v.sim = &s;
    v.grid = true;
    v.stress = stress;
    v.t = T;
    float span = L->span + 8.0f;
    v.cam.W = W;
    v.cam.H = H;
    v.cam.s = W / span;
    if (v.cam.s * 16 > H) v.cam.s = H / 16.0f;
    v.cam.cx = L->span * 0.5f;
    v.cam.cy = 0.5f;
    clock_t c0 = clock();
    pu_draw_bg(&v, &t);
    clock_t c1 = clock();
    pu_draw_fg(&v, &t);
    clock_t c2 = clock();
    fprintf(stderr, "bg %.2f ms, fg %.2f ms, cost $%d\n", (c1 - c0) * 1000.0 / CLOCKS_PER_SEC,
            (c2 - c1) * 1000.0 / CLOCKS_PER_SEC, pu_design_cost(&d));
    FILE *f = fopen(argv[1], "wb");
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (int i = 0; i < W * H; i++) {
        uint16_t c = px[i];
        unsigned char rgb[3] = { (unsigned char)((c >> 11) << 3), (unsigned char)(((c >> 5) & 63) << 2),
                                 (unsigned char)((c & 31) << 3) };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
    return 0;
}
