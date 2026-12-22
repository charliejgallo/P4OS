/*
 * CORSARIO - the engine on the Mac: every world made, sailed for a while by
 * an autopilot with two more ships about, pictures saved and frames timed;
 * and Visor 3D's rasteriser timed beside it, whose times on the board are
 * known, so the Mac's numbers can be turned into the board's (the same
 * calibration as Planeo's and Tanques').
 *
 *   P=apps/piratas/main
 *   cc -O2 -DPR_BENCH -DAOS_SIM -I$P -Iapps/visor3d/main -Icomponents/aos_hal/include \
 *      -Icomponents/aos_ui/include apps/piratas/tools/bench.c $P/pr_world.c $P/pr_render.c \
 *      $P/pr_sea.c $P/pr_ship.c $P/pr_boat.c $P/pr_fx.c $P/pr_mem.c apps/visor3d/main/v3_raster.c \
 *      apps/visor3d/main/v3_mesh.c -o <dir>/bench -lm
 *   <dir>/bench <out dir> [W H] [world] [seconds] [view]
 *
 * One core. Writes PPM pictures of a few moments of each voyage.
 */
#include "pr_boat.h"
#include "pr_fx.h"
#include "pr_mem.h"
#include "pr_render.h"
#include "pr_sea.h"
#include "pr_ship.h"
#include "pr_world.h"
#include "v3_mesh.h"
#include "v3_raster.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

extern uint32_t prr_lines_read;
void prr_touch_reset(void);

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

uint32_t prr_now_us(void)
{
    return (uint32_t)aos_hal_uptime_us();
}

const char *aos_hal_path_apps(void) { return "."; }
const char *aos_hal_path_data(void) { return "."; }
bool aos_hal_worker_split(void (*fn)(void *arg, int part), void *arg) { (void)fn; (void)arg; return false; }
const char *aos_tr(const char *s) { return s; }

static double ms(void) { return (double)aos_hal_uptime_us() / 1000.0; }

static void ppm(const char *dir, const char *name, const uint16_t *fb, int w, int h)
{
    char p[256];
    snprintf(p, sizeof p, "%s/%s.ppm", dir, name);
    FILE *f = fopen(p, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < w * h; i++) {
        uint16_t c = fb[i];
        uint8_t rgb[3] = { (uint8_t)((c >> 11) << 3 | (c >> 13)), (uint8_t)(((c >> 5) & 63) << 2 | ((c >> 9) & 3)),
                           (uint8_t)((c & 31) << 3 | ((c >> 2) & 7)) };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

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
        double t0 = ms();
        v3_render(m, &view, &s, fb, zb, w, h, &fd, &zd);
        double d = ms() - t0;
        if (d < best) best = d;
    }
    v3_scratch_free(&s);
    free(zb);
    free(fb);
    return best;
}

#define NSHIP 3

typedef struct {
    pb_draw_t d[NSHIP];
    int order[NSHIP];
    pf_list_t fx;
} over_t;

static void over_fn(void *arg, uint16_t *out, int W, int H, int y0, int y1)
{
    over_t *o = (over_t *)arg;
    prf_draw_water(&o->fx, out, W, H, y0, y1);
    for (int i = 0; i < NSHIP; i++) prb_draw(&o->d[o->order[i]], out, W, H, y0, y1);
    prf_draw_air(&o->fx, out, W, H, y0, y1);
}

/* a helmsman: a reach across the wind, away from the land ahead */
static void helm(pv_boat_t *b, const pw_world_t *w, float t, float side)
{
    float want = prv_wrap(b->wind_dir + 1.75f * side + 0.3f * sinf(t * 0.05f));
    float best = 1e9f, pick = want;
    for (int k = -6; k <= 6; k++) {
        float h = want + (float)k * 0.25f;
        bool ok = true;
        for (int r = 20; r <= 160 && ok; r += 20)
            ok = prw_depth(w, prw_wrap(b->x + cosf(h) * (float)r), prw_wrap(b->y + sinf(h) * (float)r)) > 2.0f;
        float cost = fabsf((float)k) + (ok ? 0 : 100) + (prv_polar(prv_wrap(b->wind_dir + 3.14159f - h)) < 0.3f ? 50 : 0);
        if (cost < best) {
            best = cost;
            pick = h;
        }
    }
    float d = prv_wrap(pick - b->yaw);
    b->in_rud = d > 0.3f ? -1 : d < -0.3f ? 1 : -d / 0.3f;
    b->in_sail = 1.0f;
}

static const char *WORLD[] = { "caribe", "volcan", "niebla", "tormenta", "hielo" };
static const uint32_t HULL[NSHIP] = { 0x4A3424, 0x2A3E66, 0x5A4632 }, PAINT[NSHIP] = { 0x8E1E1A, 0xE0B040, 0x2E5A3A };
static const uint32_t SAIL[NSHIP] = { 0xEDE4CE, 0xF4F2EA, 0xD8C8A0 };

int main(int argc, char **argv)
{
    const char *out = argc > 1 ? argv[1] : ".";
    int W = argc > 3 ? atoi(argv[2]) : 426, H = argc > 3 ? atoi(argv[3]) : 240;
    int only = argc > 4 ? atoi(argv[4]) : -1;
    float secs = argc > 5 ? (float)atof(argv[5]) : 40.0f;
    int view = argc > 6 ? atoi(argv[6]) : 0;
    double K = 0;
    {
        v3_mesh_t mila_hd;
        if (v3_mesh_load(&mila_hd, "apps/visor3d/models/mila_hd.m3d", NULL)) {
            double t = v3_time(&mila_hd, 180, 320, 1.0f, 30);
            K = 105.0 / t;
            printf("calibration: mila_hd 180x320 %.2f ms here, 105 ms on one board core -> x%.0f\n", t, K);
        }
    }
    static pw_world_t w;
    static ps_sea_t sea;
    if (!prw_alloc(&w) || !prr_init(W, H)) {
        printf("no memory\n");
        return 1;
    }
    uint16_t *fb = malloc((size_t)W * H * 2);
    static over_t ov;
    for (int k = 0; k < PW_WORLDS; k++) {
        if (only >= 0 && k != only) continue;
        double t0 = ms();
        prw_generate(&w, k, 7 + (uint32_t)k * 101u, NULL, NULL);
        double tg = ms() - t0;
        printf("\n== %s: made in %.0f ms (board ~%.1f s on two cores), highest %.0f m, %d ports\n", WORLD[k], tg,
               tg * K / 2 / 1000.0, w.hmax, w.nport);
        printf("  stages: heights %u, trees+ports+shadows %u, colours %u, levels %u ms\n", w.gen_ms[0], w.gen_ms[1],
               w.gen_ms[2], w.gen_ms[3]);
        prs_setup(&sea, &w);
        prb_fog(w.fog, w.fog_near, w.fog_far);
        pv_boat_t b[NSHIP];
        static pf_trail_t tr[NSHIP];
        static pf_parts_t parts;
        prf_parts_reset(&parts);
        for (int i = 0; i < NSHIP; i++) prf_trail_reset(&tr[i]);
        prv_init(&b[0], PB_BRIG, w.start[0], w.start[1], w.start_yaw);
        b[0].view = view;
        prv_init(&b[1], PB_GALLEON, w.start[0] + cosf(w.start_yaw) * 140 + 40, w.start[1] + sinf(w.start_yaw) * 140,
                 w.start_yaw + 0.4f);
        prv_init(&b[2], PB_SLOOP, w.start[0] + cosf(w.start_yaw + 0.5f) * 90, w.start[1] + sinf(w.start_yaw + 0.5f) * 90,
                 w.start_yaw - 0.3f);
        float dt = 1.0f / 30.0f;
        double sum = 0, worst = 0, ground = 0, over = 0, gcpu = 0, scpu = 0, precpu = 0, lines_read = 0;
        uint32_t samples = 0, lines = 0, water = 0;
        int frames = 0, shot = 0;
        for (float t = 0; t < secs; t += dt) {
            for (int i = 0; i < NSHIP; i++) {
                helm(&b[i], &w, t + (float)i * 10.0f, i == 1 ? -1.0f : 1.0f);
                prv_step(&b[i], &w, &sea, t, dt);
                prf_trail_step(&tr[i], prw_wrap(b[i].x - cosf(b[i].yaw) * b[i].len * 0.45f),
                               prw_wrap(b[i].y - sinf(b[i].yaw) * b[i].len * 0.45f), b[i].beam * 0.4f, b[i].v, dt);
            }
            /* a broadside now and then */
            if (!getenv("NOGUN") && fmodf(t, 6.0f) < dt) {
                float pos[8][3];
                int n = prb_ports(b[0].cls, 5, pos);
                for (int g = 0; g < n; g++) {
                    float q[3];
                    for (int kk = 0; kk < 3; kk++) q[kk] = b[0].f[kk] * pos[g][0] + b[0].r[kk] * (pos[g][1] + 1.0f) + b[0].u[kk] * pos[g][2];
                    q[0] += b[0].x;
                    q[1] += b[0].y;
                    q[2] += w.water + b[0].z;
                    float v[3] = { b[0].r[0] * 4, b[0].r[1] * 4, 0.5f };
                    prf_add(&parts, PF_FLASH, q, v, 0.12f, 1.2f);
                    for (int s2 = 0; s2 < 3; s2++) {
                        float v2[3] = { b[0].r[0] * (2 + s2 * 2.5f) + b[0].f[0] * b[0].v * 0.6f, b[0].r[1] * (2 + s2 * 2.5f) + b[0].f[1] * b[0].v * 0.6f, 0.4f };
                        prf_add(&parts, PF_SMOKE, q, v2, 2.6f + s2 * 0.5f, 0.8f + 0.3f * s2);
                    }
                }
            }
            prf_parts_step(&parts, w.water, dt);
            pr_cam_t cam;
            prv_camera(&b[0], &w, dt, t, &cam);
            if (w.lightning && fmodf(t, 9.0f) < 0.15f) cam.flash = 1.0f;
            pr_proj_t pr;
            prr_setup(&cam, W, H, &pr);
            pr_prof_t prof;
            double a = ms();
            float dep[NSHIP];
            uint16_t foam = prr_565(w.foam);
            prf_begin(&ov.fx);
            for (int i = 0; i < NSHIP; i++) {
                if (!getenv("NOWAKE")) prf_wake(&ov.fx, &pr, &sea, w.water, &tr[i], t, foam);
                prf_hull_foam(&ov.fx, &pr, &sea, w.water, b[i].x, b[i].y, b[i].yaw, b[i].len, b[i].beam, b[i].v, t, foam);
            }
            prf_end_water(&ov.fx);
            prf_parts(&ov.fx, &pr, &parts, w.night);
            if (w.rain) prf_rain(&ov.fx, t, prr_565(0xC8D0D8));
            prf_finish(&ov.fx);
            for (int i = 0; i < NSHIP; i++) {
                pb_pose_t ps;
                memset(&ps, 0, sizeof ps);
                prv_pose(&b[i], &ps, t, w.water);
                ps.hull = HULL[i];
                ps.paint = PAINT[i];
                ps.sail = SAIL[i];
                ps.lanterns = w.night;
                ps.ghost = w.kind == PW_NIEBLA && i == 1;
                prb_prepare(&ov.d[i], &ps, &pr, w.sun, w.sky_hor, w.night);
                dep[i] = ov.d[i].depth;
                ov.order[i] = i;
            }
            for (int i = 1; i < NSHIP; i++)
                for (int j = i; j > 0 && dep[ov.order[j]] > dep[ov.order[j - 1]]; j--) {
                    int tt = ov.order[j];
                    ov.order[j] = ov.order[j - 1];
                    ov.order[j - 1] = tt;
                }
            prr_touch_reset();
            prr_frame(&w, &sea, &cam, &pr, fb, NULL, NULL, over_fn, &ov, &prof);
            lines_read += prr_lines_read;
            double d = ms() - a;
            sum += d;
            if (d > worst) worst = d;
            ground += prof.us_ground / 1000.0;
            gcpu += prof.us_gnd_cpu / 1000.0;
            scpu += prof.us_sky_cpu / 1000.0;
            precpu += prof.us_pre / 1000.0;
            over += prof.us_over / 1000.0;
            samples += prof.samples;
            lines += prof.lines;
            water += prof.water;
            frames++;
            if (t >= (float)shot * secs / 4.0f + 3.0f && shot < 4) {
                char n[64];
                snprintf(n, sizeof n, "%s_%d", WORLD[k], shot);
                ppm(out, n, fb, W, H);
                printf("  %s: v %.1f m/s, eff %.2f, awa %.0f, heel %.0f, roll %.0f, pitch %.1f, hp %.0f\n", n, b[0].v,
                       b[0].eff, b[0].awa * 57.3f, b[0].heel * 57.3f, b[0].roll * 57.3f, b[0].pitch * 57.3f, b[0].hp);
                shot++;
            }
        }
        double avg = sum / frames;
        printf("  world %.3f ms, sky %.3f ms, sea tables + lines %.3f ms, map read %.0f KB a frame\n", gcpu / frames,
               scpu / frames, precpu / frames, lines_read / frames * 128.0 / 1024.0);
        printf("  %dx%d: %.2f ms a frame (worst %.2f), ground+sky %.2f, over %.2f, %u samples (%u water), %u lines\n", W,
               H, avg, worst, ground / frames, over / frames, samples / (uint32_t)frames, water / (uint32_t)frames,
               lines / (uint32_t)frames);
        if (K > 0)
            printf("  board guess: %.1f ms one core, ~%.1f ms on two (%.0f fps), worst ~%.1f ms on two\n", avg * K,
                   avg * K / 1.75, 1000.0 / (avg * K / 1.75), worst * K / 1.75);
    }
    printf("\nPSRAM held: %u KB\n", (unsigned)(pr_mem_peak() / 1024));
    return 0;
}
