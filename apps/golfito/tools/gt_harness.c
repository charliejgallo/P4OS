/*
 * GOLFITO - the holes on the Mac, without a screen.
 *
 *   cc -O2 -DGT_HOST -I../main -o /tmp/gt gt_harness.c ../main/gt_course.c ../main/gt_phys.c \
 *      ../main/gt_holes.c ../main/gt_bake.c ../main/gt_props.c ../main/gt_draw.c ../main/gt_theme.c -lm
 *
 *   gt bake C H out.ppm [land]   the hole's picture, upright (or lying down)
 *   gt thumb C H out.ppm         the menu's small picture
 *   gt solve [C [H]]             fewest strokes of every hole, against its par
 *   gt check [C [H]]             thousands of shots: none leaves the course or hangs
 *   gt shot C H deg power        one shot from the tee, where it ends
 *
 * solve: from the tee, a fan of shots (angles every 2 degrees, 18 powers,
 * each started at another moment of the moving things); the places they
 * stop in are merged on a 12-unit grid and the most promising ones (by the
 * distance to the cup) are searched again, up to the par plus one.
 */
#include "gt_bake.h"
#include "gt_course.h"
#include "gt_phys.h"
#include "gt_scene.h"
#include "gt_theme.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define PI_F 3.14159265f

uint32_t gt_bake_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

static gt_hole_t H;
static gt_world_t W;

static bool load(int c, int h)
{
    if (!gt_hole_make(c, h, &H)) return false;
    if (W.sdf) gt_world_free(&W);
    return gt_world_build(&W, &H);
}

static void write_ppm(const char *path, const gt_surf_t *s)
{
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", s->w, s->h);
    for (int y = 0; y < s->h; y++) {
        for (int x = 0; x < s->w; x++) {
            uint32_t c = gt_unpack(s->px[gt_idx(s, x, y)]);
            fputc((c >> 16) & 255, f);
            fputc((c >> 8) & 255, f);
            fputc(c & 255, f);
        }
    }
    fclose(f);
}

static int cmd_bake(int c, int h, const char *out, int land, int thumb)
{
    if (!load(c, h)) return 1;
    gt_view_t v;
    if (thumb) gt_view_thumb(&v, &H, 300, 170);
    else gt_view_make(&v, &H, land, 1.0f, land ? 1280 : 720, land ? 720 : 1280);
    static gt_baked_t bk;
    memset(&bk, 0, sizeof bk);
    bk.img.w = v.vw;
    bk.img.h = v.vh;
    bk.img.px = malloc((size_t)v.vw * v.vh * 2);
    bk.img.dep = malloc((size_t)v.vw * v.vh);
    if (land) {
        /* as the board keeps it lying down: the panel's rows are the picture's columns */
        bk.img.base = 719;
        bk.img.sx = 720;
        bk.img.sy = -1;
    } else {
        bk.img.base = 0;
        bk.img.sx = 1;
        bk.img.sy = v.vw;
    }
    if (!gt_bake(&W, &v, &bk, NULL, true)) return 2;
    printf("%s: %dx%d, terrain %u ms, props %u ms, %d sparks %d edges %d lights %d stars\n", H.name, v.vw, v.vh,
           bk.ms_terrain, bk.ms_props, bk.nspark, bk.nedge, bk.nlight, bk.nstar);
    write_ppm(out, &bk.img);
    free(bk.img.px);
    free(bk.img.dep);
    return 0;
}

/* ---- the search ---------------------------------------------------------------------------------------- */

typedef struct {
    float x, y, t;
    float d;
} node_t;

#define NANG   180
#define NPOW   18
#define BEAM   28

static float dist_cup(float x, float y)
{
    float dx = x - H.cup_x, dy = y - H.cup_y;
    return sqrtf(dx * dx + dy * dy);
}

static int cmp_node(const void *a, const void *b)
{
    float d = ((const node_t *)a)->d - ((const node_t *)b)->d;
    return d < 0 ? -1 : (d > 0 ? 1 : 0);
}

/* fewest strokes from the tee, up to 'limit'; how many first shots go in */
static int solve_hole(int limit, int *aces, int *escapes, int *hangs, float *ace_ang, float *ace_pow)
{
    static node_t cur[BEAM], next[NANG * NPOW];
    int ncur = 1;
    cur[0].x = H.tee_x;
    cur[0].y = H.tee_y;
    cur[0].t = 0;
    *aces = *escapes = *hangs = 0;
    for (int depth = 1; depth <= limit; depth++) {
        int nn = 0;
        static uint8_t seen[256 * 256];
        memset(seen, 0, sizeof seen);
        for (int c = 0; c < ncur; c++) {
            for (int a = 0; a < NANG; a++) {
                for (int p = 0; p < NPOW; p++) {
                    float ang = (float)a * 2.0f * PI_F / NANG;
                    float pw = 0.08f + 0.92f * (float)(p + 1) / NPOW;
                    gt_ball_t b;
                    gt_ball_place(&b, &W, cur[c].x, cur[c].y);
                    W.t = cur[c].t + (float)((a * 7 + p * 3) % 16) * 0.23f;
                    int st = gt_play_shot(&W, &b, ang, pw, 25.0f);
                    if (st == GT_B_CUP) {
                        if (depth == 1) {
                            (*aces)++;
                            *ace_ang = ang * 180.0f / PI_F;
                            *ace_pow = pw;
                            continue;
                        }
                        return depth;
                    }
                    if (st == GT_B_ROLL) {
                        (*hangs)++;
                        continue;
                    }
                    if (st == GT_B_SPLASH) continue;
                    if (gt_world_sdf(&W, b.x, b.y) < GT_BALL_R - 1.5f) (*escapes)++;
                    int gx = (int)((b.x + 64) / 12), gy = (int)((b.y + 64) / 12);
                    if (gx < 0 || gy < 0 || gx >= 256 || gy >= 256) {
                        (*escapes)++;
                        continue;
                    }
                    if (seen[gy * 256 + gx]) continue;
                    seen[gy * 256 + gx] = 1;
                    next[nn].x = b.x;
                    next[nn].y = b.y;
                    next[nn].t = W.t;
                    next[nn].d = dist_cup(b.x, b.y);
                    nn++;
                }
            }
        }
        if (depth == 1 && *aces) return 1;
        if (!nn) return 99;
        qsort(next, (size_t)nn, sizeof(node_t), cmp_node);
        /* the nearest few, and some spread along the way (a path round a wall
         * is not always the nearest) */
        ncur = 0;
        for (int i = 0; i < nn && ncur < BEAM; i++) {
            if (ncur < BEAM * 2 / 3 || (i % (nn / (BEAM / 3) + 1)) == 0) cur[ncur++] = next[i];
        }
    }
    return 99;
}

static void cmd_solve(int c0, int c1, int h0, int h1)
{
    int total_bad = 0;
    for (int c = c0; c <= c1; c++) {
        int par_sum = 0, min_sum = 0;
        for (int h = h0; h <= h1 && h < gt_course_holes(c); h++) {
            if (!load(c, h)) continue;
            int aces, esc, hang;
            float aa = 0, ap = 0;
            clock_t t0 = clock();
            int m = solve_hole(H.par + 1, &aces, &esc, &hang, &aa, &ap);
            double secs = (double)(clock() - t0) / CLOCKS_PER_SEC;
            /* the par a good player makes: one more than the fewest, but a
             * lucky ace (under a quarter of a percent of the shots) does not
             * count, and an easy one (over 1.2 %) makes it a par 2 */
            float rate = (float)aces / (NANG * NPOW);
            int sug = m >= 99 ? 0 : (m == 1 ? (rate < 0.0025f ? 3 : 2) : m + 1);
            if (sug > 5) sug = 5;
            const char *verdict = m >= 99 ? "NOT FOUND" : (sug != H.par ? "change par" : "ok");
            if (strcmp(verdict, "ok") != 0) total_bad++;
            printf("%d.%d %-22s par %d  fewest %s%d  aces %d/%d  escapes %d hangs %d  (%.1f s) %s %d\n", c + 1, h + 1, H.name,
                   H.par, m >= 99 ? ">" : "", m >= 99 ? H.par + 1 : m, aces, NANG * NPOW, esc, hang, secs, verdict, sug);
            if (aces) printf("      an ace: %.0f deg, power %.2f\n", aa, ap);
            par_sum += H.par;
            min_sum += m >= 99 ? H.par + 2 : m;
            fflush(stdout);
        }
        printf("course %d: par %d, fewest %d\n", c + 1, par_sum, min_sum);
    }
    printf("%d holes to look at\n", total_bad);
}

static void cmd_shot(int c, int h, float deg, float pw)
{
    if (!load(c, h)) return;
    gt_ball_t b;
    gt_ball_place(&b, &W, H.tee_x, H.tee_y);
    W.t = 0;
    gt_ball_shoot(&b, deg * PI_F / 180.0f, pw);
    for (int i = 0; i < 480 * 20; i++) {
        gt_events_t ev = { 0 };
        gt_step(&W, &b, &ev);
        if (ev.bits & ~(GT_E_STOP | GT_E_MAGNET | GT_E_BOOST)) printf("t %.3f events %04x at %.0f,%.0f v %.0f\n", W.t, ev.bits, b.x, b.y, ev.wall_v);
        if (gt_ball_done(&b)) break;
    }
    printf("end: state %d at %.1f,%.1f after %.2f s (cup %.0f,%.0f)\n", b.state, b.x, b.y, W.t, H.cup_x, H.cup_y);
}

/* the first shot from the tee that never stops, and how it ends */
static void cmd_hang(int c, int h)
{
    if (!load(c, h)) return;
    for (int a = 0; a < NANG; a++) {
        for (int p = 0; p < NPOW; p++) {
            float ang = (float)a * 2.0f * PI_F / NANG, pw = 0.08f + 0.92f * (float)(p + 1) / NPOW;
            gt_ball_t b;
            gt_ball_place(&b, &W, H.tee_x, H.tee_y);
            W.t = (float)((a * 7 + p * 3) % 16) * 0.23f;
            if (gt_play_shot(&W, &b, ang, pw, 25.0f) != GT_B_ROLL) continue;
            printf("hang: %.0f deg power %.2f\n", ang * 180 / PI_F, pw);
            for (int i = 0; i < 6; i++) {
                for (int k = 0; k < 240; k++) gt_step(&W, &b, NULL);
                float gx, gy;
                gt_world_grad(&W, b.x, b.y, &gx, &gy);
                printf("  at %.1f,%.1f v %.1f,%.1f state %d mat %d sdf %.1f grad %.3f,%.3f\n", b.x, b.y, b.vx, b.vy, b.state, b.mat,
                       gt_world_sdf(&W, b.x, b.y), gx, gy);
            }
            return;
        }
    }
    printf("no hangs\n");
}

/* one frame of play: the picture, the life, the moving things and a ball */
static int cmd_frame(int c, int h, float t, const char *out, int land)
{
    if (!load(c, h)) return 1;
    gt_view_t v;
    int sw = land ? 1280 : 720, sh = land ? 720 : 1280;
    gt_view_make(&v, &H, land, 1.0f, sw, sh);
    static gt_baked_t bk;
    memset(&bk, 0, sizeof bk);
    bk.img.w = v.vw;
    bk.img.h = v.vh;
    bk.img.px = malloc((size_t)v.vw * v.vh * 2);
    bk.img.dep = malloc((size_t)v.vw * v.vh);
    bk.img.sx = 1;
    bk.img.sy = v.vw;
    if (!gt_bake(&W, &v, &bk, NULL, true)) return 2;
    gt_surf_t scr = { 0 };
    scr.w = sw;
    scr.h = sh;
    scr.px = malloc((size_t)sw * sh * 2);
    scr.sx = 1;
    scr.sy = sw;
    /* the ball a third of the way to the cup, the camera on it */
    gt_frame_t f;
    memset(&f, 0, sizeof f);
    static gt_fx_t fx;
    gt_fx_reset(&fx);
    f.w = &W;
    f.bk = &bk;
    f.th = &gt_themes[H.theme];
    f.t = t;
    f.anim = t;
    f.fx = &fx;
    f.dst = &scr;
    f.nball = 2;
    float bx = H.tee_x + (H.cup_x - H.tee_x) * 0.35f, by = H.tee_y + (H.cup_y - H.tee_y) * 0.35f;
    if (gt_world_sdf(&W, bx, by) < 12) {
        bx = H.tee_x;
        by = H.tee_y - 60;
    }
    f.ball[0] = (gt_ballview_t){ .x = bx, .y = by, .z = gt_world_height(&W, bx, by), .col = 0xFFFFFF, .show = 1, .state = GT_B_REST };
    f.ball[1] = (gt_ballview_t){ .x = H.tee_x + 20, .y = H.tee_y, .z = gt_world_height(&W, H.tee_x + 20, H.tee_y), .col = 0x3FA0FF, .show = 1, .dim = 1 };
    f.aiming = true;
    f.aim_ang = atan2f(H.cup_y - by, H.cup_x - bx);
    f.aim_pow = 0.55f;
    f.nguide = gt_guide(&W, bx, by, f.aim_ang, 220, 80, f.guide);
    float px, py;
    gt_scene_proj(&bk, bx, by, 0, &px, &py);
    f.camx = (int)px - sw / 2;
    f.camy = (int)py - sh / 2;
    if (f.camx < 0) f.camx = 0;
    if (f.camy < 0) f.camy = 0;
    if (f.camx > v.vw - sw) f.camx = v.vw - sw;
    if (f.camy > v.vh - sh) f.camy = v.vh - sh;
    for (int y = 0; y < sh; y++)
        for (int x = 0; x < sw; x++) scr.px[y * sw + x] = bk.img.px[gt_idx(&bk.img, x + f.camx, y + f.camy)];
    gt_fx_confetti(&fx, px, py - 100, 40);
    for (int k = 0; k < 20; k++) gt_fx_step(&fx, 1.0f / 30);
    extern double gt_prof[4];
    uint32_t t0 = gt_bake_now_ms();
    for (int k = 0; k < 50; k++) {
        f.anim = t + k * 0.033f;
        gt_scene_draw(&f);
    }
    printf("scene: %.2f ms a frame (Mac): life %.2f, glows %.2f\n", (gt_bake_now_ms() - t0) / 50.0f, gt_prof[0] * 1000 / 50, gt_prof[1] * 1000 / 50);
    write_ppm(out, &scr);
    return 0;
}

int main(int argc, char **argv)
{
    gt_noise_init();
    if (argc >= 5 && !strcmp(argv[1], "bake")) return cmd_bake(atoi(argv[2]) - 1, atoi(argv[3]) - 1, argv[4], argc > 5, 0);
    if (argc >= 5 && !strcmp(argv[1], "thumb")) return cmd_bake(atoi(argv[2]) - 1, atoi(argv[3]) - 1, argv[4], 0, 1);
    if (argc >= 2 && !strcmp(argv[1], "solve")) {
        int c0 = 0, c1 = GT_COURSES - 1, h0 = 0, h1 = GT_HOLES_MAX - 1;
        if (argc >= 3) c0 = c1 = atoi(argv[2]) - 1;
        if (argc >= 4) h0 = h1 = atoi(argv[3]) - 1;
        cmd_solve(c0, c1, h0, h1);
        return 0;
    }
    if (argc >= 6 && !strcmp(argv[1], "frame")) return cmd_frame(atoi(argv[2]) - 1, atoi(argv[3]) - 1, (float)atof(argv[4]), argv[5], argc > 6);
    if (argc >= 4 && !strcmp(argv[1], "hang")) {
        cmd_hang(atoi(argv[2]) - 1, atoi(argv[3]) - 1);
        return 0;
    }
    if (argc >= 6 && !strcmp(argv[1], "shot")) {
        cmd_shot(atoi(argv[2]) - 1, atoi(argv[3]) - 1, (float)atof(argv[4]), (float)atof(argv[5]));
        return 0;
    }
    fprintf(stderr, "gt bake|thumb|solve|shot ...\n");
    return 1;
}
