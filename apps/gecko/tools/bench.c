/*
 * GECKO - the engine on the Mac: the bot runs every world, upright and lying
 * down, pictures are saved and frames timed; and Visor 3D's rasteriser is
 * timed beside it, whose times on the board are known, so the Mac's numbers
 * can be turned into the board's (the calibration of Planeo, Corsario and
 * Tanques).
 *
 *   G=apps/gecko/main
 *   cc -O2 -DGK_HARNESS -DAOS_SIM -I$G -Iapps/visor3d/main -Icomponents/aos_hal/include \
 *      -Icomponents/aos_ui/include apps/gecko/tools/bench.c $G/gk_world.c $G/gk_game.c \
 *      $G/gk_render.c $G/gk_tex.c $G/gk_gfx.c $G/gk_pak.c $G/gk_art.c \
 *      apps/visor3d/main/v3_raster.c apps/visor3d/main/v3_mesh.c -o <dir>/bench -lm
 *   <dir>/bench <pack> <mila_hd.m3d> <out dir> [frames] [world]
 *
 * With the Mac busy its clock says little: count instructions instead
 * (/usr/bin/time -l), of "bench cal <mila_hd.m3d>" (30 renders of Visor 3D,
 * 105 ms each on one board core) and of GKB_NOCAL=1 runs with 1 and with n
 * frames (GKB_VIEW=0 upright, 1 lying down). tools/estimate.sh does it.
 *
 * One core: the two halves of each frame are drawn one after the other.
 */
#include "gk_art.h"
#include "gk_game.h"
#include "gk_pak.h"
#include "gk_render.h"
#include "gk_tex.h"
#include "gk_world.h"
#include "v3_mesh.h"
#include "v3_raster.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

void aos_hal_log(const char *tag, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    printf("  [%s] ", tag);
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
}

uint64_t aos_hal_uptime_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

static uint32_t us(void) { return (uint32_t)aos_hal_uptime_us(); }
const char *aos_hal_path_apps(void) { return "."; }
const char *aos_hal_path_data(void) { return "."; }
bool aos_hal_worker_split(void (*fn)(void *arg, int part), void *arg) { (void)fn; (void)arg; return false; }
const char *aos_tr(const char *s) { return s; }

static double ms_now(void) { return (double)aos_hal_uptime_us() / 1000.0; }

static double v3_time(v3_mesh_t *m, int w, int h, float scale, int n)
{
    v3_scratch_t s;
    v3_scratch_alloc(&s, m->nv);
    uint16_t *fb = malloc((size_t)w * h * 2), *zb = malloc((size_t)w * h * 2);
    v3_box_t fd = { 0, 0, w, h }, zd = { 0, 0, w, h };
    v3_view_t view = { 0.6f, 0.35f, 0, scale, 0, 0, V3_SOLID, 0x808890 };
    double best = 1e9;
    for (int i = 0; i < n; i++) {
        view.yaw += 0.05f;
        double t0 = ms_now();
        v3_render(m, &view, &s, fb, zb, w, h, &fd, &zd);
        double d = ms_now() - t0;
        if (d < best) best = d;
    }
    v3_scratch_free(&s);
    free(zb);
    free(fb);
    return best;
}

static void ppm(const char *path, const uint16_t *fb, int w, int h)
{
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < w * h; i++) {
        int r, g, b;
        gk_unpack(fb[i], &r, &g, &b);
        fputc(r, f);
        fputc(g, f);
        fputc(b, f);
    }
    fclose(f);
}

static const gk_view_t VIEWS[2] = { { 360, 640, 230, 300.0f, 180.0f, 2.5f, 4.0f },
                                    { 640, 360, 100, 330.0f, 320.0f, 2.6f, 4.6f } };
static const char *const WNAME[TH_N] = { "jungle", "temple", "desert", "glacier" };

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "cal")) {
        /* only the calibration, to count its instructions: 30 renders */
        v3_mesh_t mila_hd;
        if (v3_mesh_load(&mila_hd, argv[2], NULL)) v3_time(&mila_hd, 180, 320, 1.0f, 30);
        return 0;
    }
    if (argc < 4) {
        printf("bench <pack> <mila_hd.m3d> <out dir> [frames] [world]\n");
        return 1;
    }
    int frames = argc > 4 ? atoi(argv[4]) : 600;
    int only = argc > 5 ? atoi(argv[5]) : -1;
    gk_set_clock(us);
    double K = 0;
    if (!getenv("GKB_NOCAL")) {
        v3_mesh_t mila_hd;
        if (v3_mesh_load(&mila_hd, argv[2], NULL)) {
            double t = v3_time(&mila_hd, 180, 320, 1.0f, 30);
            K = 105.0 / t;
            printf("calibration: mila_hd 180x320 %.2f ms here, 105 ms on one board core -> x%.0f\n", t, K);
        }
    }
    if (!gk_pak_open(argv[1])) {
        printf("no pack\n");
        return 1;
    }
    static gk_theme_t th[TH_N];
    static gk_art_t art;
    static gk_coins_t coins;
    for (int t = 0; t < TH_N; t++)
        if (!gk_tex_load(&th[t], t)) printf("world %d missing\n", t);
    gk_art_load(&art);
    gk_coins_load(&coins);
    gk_render_t *r = gk_render_new();
    gk_render_themes(r, th);
    gk_render_coins(r, &coins);
    gk_render_gecko(r, gk_art_draw_gecko, &art);
    static gk_world_t w;
    static gk_game_t g;
    uint16_t *fb = (uint16_t *)malloc(360 * 640 * 2);
    uint8_t *mask = (uint8_t *)malloc(GK_WMAX * GK_BAND);
    for (int v = 0; v < 2; v++) {
        if (getenv("GKB_VIEW") && atoi(getenv("GKB_VIEW")) != v) continue;
        gk_render_view(r, &VIEWS[v]);
        double all = 0;
        int nall = 0;
        for (int k = 0; k < TH_N; k++) {
            if (only >= 0 && k != only) continue;
            if (!gk_world_init(&w, 7u + (uint32_t)k * 31u, (float)k * 750.0f)) return 1;
            gk_game_init(&g, &w, 3u + (uint32_t)k, 0);
            g.bot = true;
            gk_game_start(&g);
            double sum = 0, worst = 0, part[GK_PROF_N] = { 0 };
            int n = 0;
            for (int f = 0; f < frames; f++) {
                gk_game_bot(&g);
                gk_game_step(&g, 1.0f / 30.0f);
                g.events = 0;
                if (g.state == GS_OVER || g.state == GS_FALL || g.state == GS_CRASH) {
                    gk_world_init(&w, 11u + (uint32_t)f, (float)k * 750.0f);
                    gk_game_init(&g, &w, 5u + (uint32_t)f, 0);
                    g.bot = true;
                    gk_game_start(&g);
                    continue;
                }
                uint32_t t0 = us();
                gk_render_prepare(r, &g);
                gk_art_prepare(&art, &g, GK_F / GK_CAM_BACK);
                for (int y0 = 0; y0 < GK_H; y0 += GK_BAND) {
                    int y1 = y0 + GK_BAND > GK_H ? GK_H : y0 + GK_BAND;
                    gk_img_t im;
                    gk_img_init(&im, fb, GK_W, GK_H);
                    gk_img_clip(&im, 0, y0, GK_W, y1);
                    gk_render_band(r, &im, mask, y0, y1, 0);
                }
                double ms = (double)(us() - t0) / 1000.0;
                sum += ms;
                if (ms > worst) worst = ms;
                n++;
                uint32_t *c = gk_render_cycles(r, 0);
                for (int p = 0; p < GK_PROF_N; p++) {
                    part[p] += c[p] / 1000.0;
                    c[p] = 0;
                }
                if (f == frames / 2 || f == frames - 1) {
                    char path[256];
                    snprintf(path, sizeof path, "%s/%s_%s_%d.ppm", argv[3], v ? "land" : "up", WNAME[k], f);
                    ppm(path, fb, GK_W, GK_H);
                }
            }
            if (!n) continue;
            double avg = sum / n;
            all += sum;
            nall += n;
            printf("%s %s %dx%d: %.2f ms a frame (worst %.2f): prep %.2f sky %.2f wall %.2f floor %.2f sprite %.2f, %d m\n",
                   v ? "land" : "up", WNAME[k], GK_W, GK_H, avg, worst, part[GK_PROF_PREP] / n, part[GK_PROF_SKY] / n,
                   part[GK_PROF_WALL] / n, part[GK_PROF_FLOOR] / n, part[GK_PROF_SPRITE] / n, (int)g.dist);
            if (K > 0)
                printf("   board guess: %.1f ms one core, ~%.1f ms on two (%.0f fps), worst ~%.1f ms on two\n", avg * K,
                       avg * K / 1.75, 1000.0 / (avg * K / 1.75), worst * K / 1.75);
        }
        if (K > 0 && nall)
            printf("== %s: board guess ~%.1f ms a frame on two cores, %.0f fps\n", v ? "land" : "up",
                   all / nall * K / 1.75, 1000.0 / (all / nall * K / 1.75));
    }
    return 0;
}
