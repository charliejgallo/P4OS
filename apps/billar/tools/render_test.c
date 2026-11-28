/*
 * BILLAR - the picture on the Mac: a frame to a PPM and what each part
 * cost (one core here; the board splits the background and the tiles in
 * two).
 *   cc -O2 -DBI_HOST -I apps/billar/main -o /tmp/rt apps/billar/tools/render_test.c \
 *      apps/billar/main/bi_render.c apps/billar/main/bi_mesh.c apps/billar/main/bi_phys.c apps/billar/main/bi_game.c -lm
 *   /tmp/rt out.ppm [yaw pitch dist] [mode wood cloth]
 */
#include "bi_game.h"
#include "bi_render.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

void *bi_alloc(size_t n) { return calloc(1, n); }
void bi_free(void *p) { free(p); }

static double now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

int main(int argc, char **argv)
{
    const char *out = argc > 1 ? argv[1] : "out.ppm";
    static bi_render_t r;
    static bi_game_t g;
    if (!bi_render_init(&r)) return 1;
    int mode = argc > 5 ? atoi(argv[5]) : GM_8BALL;
    g.nplayers = 2;
    bi_game_new(&g, mode, 15, 1234);
    bi_style_t st;
    bi_style(&st, argc > 6 ? atoi(argv[6]) : 0, argc > 7 ? atoi(argv[7]) : 0);
    double t0 = now();
    bi_mesh_build(&r, &g.tab, &st);
    double t1 = now();
    bi_cam_t cam = { 0 };
    cam.yaw = argc > 2 ? atof(argv[2]) : 0;
    cam.pitch = argc > 3 ? atof(argv[3]) : 0.95f;
    cam.dist = argc > 4 ? atof(argv[4]) : 3.1f;
    cam.fov = 1050;
    cam.ofs_y = argc > 9 ? atof(argv[9]) : -30;
    cam.ty = argc > 8 ? atof(argv[8]) : 0.0f;
    uint16_t *fb = calloc(BI_SW * BI_SH, 2);
    uint32_t *hash = calloc(BI_NT, 4);
    /* a ball or two rolling, the cue behind the white */
    g.sim.b[0].x = 0.15f;
    g.sim.b[0].y = -0.7f;
    for (int lo = 1; lo >= 0; lo--) {
        bi_render_begin(&r, &cam, lo);
        double a = now();
        bi_render_bg(&r);
        double b = now();
        bi_render_balls(&r, &g.sim, mode == GM_CAROM ? BI_BALLS_CAROM : BI_BALLS_POOL);
        float ax = cosf(g.aim), ay = sinf(g.aim);
        bi_aimhit_t h;
        g.aim = atan2f(g.sim.b[1].y - g.sim.b[0].y, g.sim.b[1].x + 0.01f - g.sim.b[0].x);
        ax = cosf(g.aim);
        ay = sinf(g.aim);
        bi_predict(&g.sim, 0, ax, ay, &h);
        bi_render_line(&r, g.sim.b[0].x, g.sim.b[0].y, h.gx, h.gy, 2.5f, 0xFFFFFF, 170);
        bi_render_ghost(&r, h.gx, h.gy, 0xFFFFFF, 1.0f);
        if (h.ball >= 0) {
            const bi_ball_t *o = &g.sim.b[h.ball];
            bi_render_line(&r, o->x, o->y, o->x + h.ox * 0.25f, o->y + h.oy * 0.25f, 2.5f, 0xFFE070, 200);
        }
        bi_render_cue(&r, g.sim.b[0].x, g.sim.b[0].y, ax, ay, 0.12f, 0, 0, 0.09f);
        bi_render_fill(&r, 20, 20, 700, 110, 24, 0x000000, 150);
        bi_render_disc(&r, 90, 1180, 60, 0xF0F0F0, 255);
        bi_render_disc(&r, 90, 1180, 10, 0xD02020, 255);
        double c = now();
        int tiles;
        if (lo) {
            static uint16_t lofb[BI_SW * BI_SH / 4];
            tiles = bi_render_end(&r, lofb, BI_SW / 2, NULL, true);
            bi_upscale(lofb, 1, fb, BI_SW);
            bi_render_hud_over(&r, fb, BI_SW);
        } else {
            tiles = bi_render_end(&r, fb, BI_SW, hash, true);
        }
        double d = now();
        printf("%s: background %.2f ms (%d triangles of %d), compose %.2f ms (%d tiles)\n", lo ? "half" : "full", (b - a) * 1000,
               r.ntri, r.nt, (d - c) * 1000, tiles);
        if (!lo && getenv("RT_SECOND")) {
            /* a frame where only the white rolls a little */
            g.sim.b[0].x += 0.01f;
            bi_render_begin(&r, &cam, 0);
            bi_render_bg(&r);
            bi_render_balls(&r, &g.sim, BI_BALLS_POOL);
            bi_render_fill(&r, 20, 20, 700, 110, 24, 0x000000, 150);
            bi_render_disc(&r, 90, 1180, 60, 0xF0F0F0, 255);
            bi_render_disc(&r, 90, 1180, 10, 0xD02020, 255);
            double e = now();
            int n2 = bi_render_end(&r, fb, BI_SW, hash, false);
            printf("next frame: %.3f ms, %d tiles\n", (now() - e) * 1000, n2);
        }
    }
    printf("mesh %.2f ms, %d vertices, %d triangles\n", (t1 - t0) * 1000, r.nv, r.nt);
    FILE *f = fopen(out, "wb");
    fprintf(f, "P6\n%d %d\n255\n", BI_SW, BI_SH);
    for (int i = 0; i < BI_SW * BI_SH; i++) {
        uint16_t c = fb[i];
        unsigned char px[3] = { (c >> 11) << 3, ((c >> 5) & 63) << 2, (c & 31) << 3 };
        fwrite(px, 1, 3, f);
    }
    fclose(f);
    return 0;
}
