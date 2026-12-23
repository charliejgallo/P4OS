/*
 * KARTS - kart races with P4OS's own characters, drawn live in 3D by the
 * board (see kt_app.h for the map of the files). Lying down only.
 *
 * The threads and the frames are Explorador's. The worker (core 0) makes
 * the world, steps the race and draws each frame small (640 x 360) with
 * both cores, and leaves it in one of three slots. LVGL's timer, every 8 ms,
 * reads the fingers, the gamepads and the keyboard, and puts the newest
 * finished frame on the panel: the PPA scales it into the panel's free
 * buffer, which is then flipped to, while the worker already draws the
 * next. The menus are LVGL panels over a still frame scaled into a canvas;
 * where there is no panel to flip (the simulator) the race goes through the
 * canvas too.
 *
 * The log says every 5 s what a frame costs, by parts (on the board:
 * /api/log). karts_dev.txt in the data folder asks for the bench (dev_read).
 */
#include "kt_app.h"
#include "aos_icon_ops.h"
#include "kt_tex.h"
#include "kt_world.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TICK_MS      8
#define FRAME_MIN_US 16000
#define PERF_MS      5000
#define RESULT_AFTER 3.0f

/* both scale by a whole number of sixteenths into the 1280 x 720 screen */
static const int RES[2][2] = { { 426, 240 }, { 640, 360 } };

uint32_t ktr_now_us(void)
{
    return (uint32_t)aos_hal_uptime_us();
}

static uint32_t psram_free_kb(void)
{
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    return hp / 1024;
}

/* tenths of a millisecond from a sum of microseconds over n */
static void ms10(char *b, uint64_t us, unsigned n)
{
    unsigned t = (unsigned)(us / (n ? n : 1) / 100);
    snprintf(b, 8, "%u.%u", (t / 10) % 10000, t % 10);
}

/* --------------------------------------------------------------------------
 * The second core. In the simulator there is none: the caller does both
 * halves, or with KT_THREADS=1 a thread of the Mac takes one, to look for
 * what two at a time would break
 * -------------------------------------------------------------------------- */
#ifdef AOS_SIM_BUILTIN
#include <pthread.h>
typedef struct {
    void (*fn)(void *, int);
    void *arg;
} half_t;

static void *half_fn(void *p)
{
    half_t *h = (half_t *)p;
    h->fn(h->arg, 1);
    return NULL;
}

static bool split(void (*fn)(void *arg, int part), void *arg)
{
    if (!getenv("KT_THREADS")) return false;
    half_t h = { fn, arg };
    pthread_t t;
    if (pthread_create(&t, NULL, half_fn, &h)) return false;
    fn(arg, 0);
    pthread_join(t, NULL);
    return true;
}
#else
#define split aos_hal_worker_split
#endif

/* --------------------------------------------------------------------------
 * The worker
 * -------------------------------------------------------------------------- */
static void making(void *arg, int percent)
{
    ((app_t *)arg)->progress = percent;
}

static bool make_all(app_t *a)
{
    uint32_t t0 = ktr_now_us();
    if (!kx_init()) return false;
    a->progress = 12;
    uint32_t t1 = ktr_now_us();
    if (!kt_models_init() || !kt_track_init()) return false;
    a->progress = 16;
    uint32_t t2 = ktr_now_us();
    if (!kt_world_init(split, making, a)) return false;
    kth_map_make();
    aos_hal_log("karts", "made in %u ms: textures %u, models %u, island %u, what is seen %u",
                (unsigned)((ktr_now_us() - t0) / 1000), (unsigned)((t1 - t0) / 1000), (unsigned)((t2 - t1) / 1000),
                (unsigned)(kw_info.us_shape / 1000), (unsigned)(kw_info.us_seen / 1000));
    aos_hal_log("karts", "%d pieces of %d triangles, %d props, %d stretches of %d m that see %d things (most %d) | "
                "world %u KB, held %u KB, psram free %u KB",
                kw_info.pieces, kw_info.tris, kw_info.props, kw_info.stretches, (int)(KW_STRETCH * kt_trk.step),
                kw_info.list_mean, kw_info.list_max, (unsigned)(kw_info.bytes / 1024), (unsigned)(kt_mem_used() / 1024),
                (unsigned)psram_free_kb());
    return true;
}

static int free_slot(app_t *a)
{
    for (int i = 0; i < KA_NF; i++)
        if (__atomic_load_n(&a->fst[i], __ATOMIC_ACQUIRE) == F_FREE) return i;
    return -1;
}

static void over_fn(void *arg, int view, uint16_t *out, int W, int y0, int y1)
{
    app_t *a = (app_t *)arg;
    (void)W;
    if (a->hud_on) kth_draw(&a->lay, &a->hs, &a->text[a->H > 300 ? 1 : 0], view, out, y0, y1);
}

/* the menus' picture: the four on the grid, looked at from ahead */
static void pose_menu(app_t *a)
{
    kg_t *g = &a->game;
    kg_start(g, 1, true);
    static const float AT[KG_KARTS][2] = { { 0.2f, 0.4f }, { -1.6f, 2.7f }, { -3.6f, -0.6f }, { -5.4f, 1.9f } };
    for (int i = 0; i < KG_KARTS; i++) {
        kg_kart_t *k = &g->k[i];
        kt_on_t o;
        kt_track_at(KG_START - 6 + AT[i][0], AT[i][1], &o, &k->x, &k->y);
        k->on = o;
        k->z = o.z;
        k->yaw = atan2f(o.ty, o.tx) - 0.30f;
        k->steer = -0.4f;
    }
    const kg_kart_t *k = &g->k[0];
    kt_cam_t *c = &g->cam[0].c;
    float yaw = atan2f(k->on.ty, k->on.tx), fx = cosf(yaw), fy = sinf(yaw);
    c->x = k->x + fx * 4.6f + fy * 0.4f;
    c->y = k->y + fy * 4.6f - fx * 0.4f;
    c->z = k->z + 1.75f;
    c->yaw = yaw + 3.1415927f + 0.24f;
    g->cam[0].seg = k->on.seg;
}

static void perf_reset(app_t *a, uint32_t now)
{
    a->perf_t0 = now;
    a->perf_frames = a->perf_presents = a->perf_worst = a->perf_lost = 0;
    a->perf_frame_us = a->perf_step_us = a->perf_scene_us = a->perf_geo_us = a->perf_bands_us = 0;
    a->perf_over_us = a->perf_sky_us = a->perf_wait_us = a->perf_present_us = 0;
    a->perf_tris = a->perf_verts = a->perf_px = a->perf_items = 0;
}

/* A frame. still: for the menus and the pause (no instruments) */
static void render(app_t *a, int slot, bool still)
{
    uint32_t t0 = ktr_now_us();
    int W = a->W, H = a->H, n = a->game.players;
    ktr_time = a->game.clock + (a->game.state == KG_COUNT ? a->game.t : 3);
    if (a->lay.W != W || a->lay.H != H || a->lay.half != (n > 1)) kth_layout(&a->lay, W, H, n > 1);
    kt_scene_t *sc[2] = { &a->scene[0], &a->scene[1] };
    for (int i = 0; i < n; i++) kg_scene(&a->game, i, sc[i], 0, i * (H / n), W, H / n);
    a->hud_on = !still;
    if (!still) {
        kth_state_t *s = &a->hs;
        kth_state(s, &a->game, W, H);
        s->touch = a->touch_ui && !a->demo;
        s->st_on = a->st_on;
        s->st_bx = a->st_bx * (float)W;
        s->st_by = a->st_by * (float)H;
        s->st_x = a->st_x;
        s->held = a->btn_held;
        s->hint = a->hint;
        s->fps10 = a->fps_on ? a->fps10 : 0;
    }
    uint32_t t1 = ktr_now_us();
    kt_prof_t p;
    ktr_frame(sc, n, a->fr[slot], W, H, over_fn, a, &p);
    uint32_t t2 = ktr_now_us();
    a->fw[slot] = W;
    a->fh[slot] = H;
    a->fstill[slot] = still;
    a->fseq[slot] = ++a->seq;
    if (!still) {
        a->perf_frames++;
        a->perf_frame_us += t2 - t0;
        a->perf_scene_us += t1 - t0;
        a->perf_geo_us += p.us_geo;
        a->perf_bands_us += p.us_bands;
        a->perf_over_us += p.us_over;
        a->perf_sky_us += p.us_sky;
        a->perf_tris += p.tris;
        a->perf_verts += p.verts;
        a->perf_px += p.px;
        a->perf_items += p.items;
        if (t2 - t0 > a->perf_worst) a->perf_worst = t2 - t0;
        a->perf_lost += p.dropped;
    }
}

static void ready(app_t *a, int slot)
{
    __atomic_store_n(&a->fst[slot], F_READY, __ATOMIC_RELEASE);
}

static void step(app_t *a, float dt)
{
    kg_input_t in[KG_KARTS];
    memset(in, 0, sizeof in);
    for (int i = 0; i < a->game.players && !a->demo; i++) {
        in[i].steer = a->in_steer[i];
        in[i].brake = a->in_brake[i];
        in[i].gas = in[i].brake > 0 ? 0 : 1;        /* it goes by itself: the hands are for the rest */
        in[i].slide = a->in_slide[i];
        in[i].back = a->in_back[i];
        /* nobody at the second place: the board takes it until somebody is */
        a->game.k[i].human = a->in_has[i];
    }
    a->left += dt;
    while (a->left >= KG_DT) {
        a->left -= KG_DT;
        for (int i = 0; i < 2; i++) {
            uint32_t n = a->in_item[i];
            in[i].item = n != a->item_seen[i];
            a->item_seen[i] = n;
        }
        kg_step(&a->game, in);
    }
}

/* The engine measured on a race that is always the same: the board drives
 * the four, with the race's own fixed step, and every 2.3 s of it the frame
 * is drawn and timed in each of the engine's modes (ktr_mode), from the same
 * instant. The log gives each mode's times and how many of its pixels are
 * not the normal mode's: none may be, but for the level of detail, which is
 * meant to show, and what is drawn far first, where two things at the same
 * depth change turns. Without the list of what is seen it proves the list too: a
 * pixel that differs is a thing that was missing from it. Asked for with
 * "bench" in karts_dev.txt (dev_read). */
#define BENCH_FRAMES 24
#define BENCH_STEPS  138
#define NORMAL (KTR_BANDS | KTR_NEAR | KTR_PVS | KTR_LOD)
static const struct { uint8_t mode; const char *name; } BENCH[] = {
    { NORMAL, "normal" },                       /* the first: the others are compared with it */
    { NORMAL & ~KTR_BANDS, "two halves" },
    { NORMAL & ~KTR_PVS, "no list" },
    { NORMAL & ~KTR_NEAR, "far first" },
    { NORMAL | KTR_FAST, "depth inside" },
    { NORMAL & ~KTR_LOD, "all detail" },
    { NORMAL, "normal again" },                 /* what the order of the modes does to the times */
};
#define BENCH_MODES ((int)(sizeof BENCH / sizeof BENCH[0]))

typedef struct {
    uint64_t frame, scene, geo, bands, over, sky, tris, verts, px, items, diff;
    uint32_t sum, worst, most, lost;    /* most: triangles in one frame; lost: that did not fit */
} bench_t;

static void bench_run(app_t *a, uint16_t *ref, int size, int players)
{
    a->W = RES[size][0];
    a->H = RES[size][1];
    a->demo = true;
    a->touch_ui = true;                         /* the controls are drawn: they cost too */
    kg_start(&a->game, players, true);
    static bench_t b[BENCH_MODES];
    memset(b, 0, sizeof b);
    kg_input_t in[KG_KARTS];
    memset(in, 0, sizeof in);
    for (int n = 0; n < BENCH_FRAMES; n++) {
        for (int s = 0; s < BENCH_STEPS; s++) kg_step(&a->game, in);
        for (int m = 0; m < BENCH_MODES; m++) {
            int i;
            while ((i = free_slot(a)) < 0 && !aos_hal_worker_should_stop()) aos_hal_worker_sleep(1);
            if (i < 0 || aos_hal_worker_should_stop()) return;
            ktr_mode = BENCH[m].mode;
            __atomic_store_n(&a->fst[i], F_BUSY, __ATOMIC_RELEASE);
            perf_reset(a, 1);
            render(a, i, false);
            bench_t *q = &b[m];
            q->frame += a->perf_frame_us;
            q->scene += a->perf_scene_us;
            q->geo += a->perf_geo_us;
            q->bands += a->perf_bands_us;
            q->over += a->perf_over_us;
            q->sky += a->perf_sky_us;
            q->tris += a->perf_tris;
            q->verts += a->perf_verts;
            q->px += a->perf_px;
            q->items += a->perf_items;
            if (a->perf_worst > q->worst) q->worst = a->perf_worst;
            if (a->perf_tris + a->perf_lost > q->most) q->most = (uint32_t)a->perf_tris + a->perf_lost;
            q->lost += a->perf_lost;
            const uint16_t *px = a->fr[i];
            int np = a->W * a->H;
            uint32_t h = q->sum;
            for (int k = 0; k < np; k++) h = (h ^ px[k]) * 16777619u;
            q->sum = h;
            if (m == 0) memcpy(ref, px, (size_t)np * 2);
            else
                for (int k = 0; k < np; k++) q->diff += px[k] != ref[k];
#ifdef AOS_SIM_BUILTIN
            /* KT_DUMP=folder: the frames, to look at; KT_DUMP_MODE=n which mode's */
            if (getenv("KT_DUMP") && m == (getenv("KT_DUMP_MODE") ? atoi(getenv("KT_DUMP_MODE")) : 0)) {
                char path[256];
                snprintf(path, sizeof path, "%s/karts-%dx%d-%d-%02d.raw", getenv("KT_DUMP"), a->W, a->H, players, n);
                FILE *f = fopen(path, "wb");
                if (f) {
                    fwrite(px, 2, (size_t)np, f);
                    fclose(f);
                }
            }
#endif
            ready(a, i);
        }
    }
    for (int m = 0; m < BENCH_MODES; m++) {
        const bench_t *q = &b[m];
        char t[7][8];
        ms10(t[0], q->frame, BENCH_FRAMES);
        ms10(t[1], q->worst, 1);
        ms10(t[2], q->scene, BENCH_FRAMES);
        ms10(t[3], q->geo, BENCH_FRAMES);
        ms10(t[4], q->bands, BENCH_FRAMES);
        ms10(t[5], q->sky, BENCH_FRAMES);
        ms10(t[6], q->over, BENCH_FRAMES);
        aos_hal_log("karts", "bench %dx%d %s, %s: frame %s ms (worst %s): scene %s, geometry %s, bands %s | cpu: sky+sea %s, over %s",
                    a->W, a->H, players > 1 ? "split" : "one", BENCH[m].name, t[0], t[1], t[2], t[3], t[4], t[5], t[6]);
        aos_hal_log("karts", "  %u things, %u corners, %u triangles (most %u, lost %u), %u k px | sum %08x, %u px of a frame differ",
                    (unsigned)(q->items / BENCH_FRAMES), (unsigned)(q->verts / BENCH_FRAMES), (unsigned)(q->tris / BENCH_FRAMES), (unsigned)q->most, (unsigned)q->lost,
                    (unsigned)(q->px / BENCH_FRAMES / 1000), (unsigned)q->sum, (unsigned)(q->diff / BENCH_FRAMES));
    }
}

static void bench(app_t *a)
{
    uint16_t *ref = (uint16_t *)kt_malloc((size_t)KA_MAXW * KA_MAXH * 2);
    static const uint8_t RUN[][2] = { { 1, 1 }, { 1, 2 }, { 0, 1 }, { 0, 2 } };     /* size, players */
    for (int i = 0; ref && i < 4 && !aos_hal_worker_should_stop(); i++) bench_run(a, ref, RUN[i][0], RUN[i][1]);
    kt_free(ref);
    ktr_mode = NORMAL;
    a->dev_bench = false;
    __atomic_store_n(&a->bench_done, true, __ATOMIC_RELEASE);
}

static void worker_fn(void *arg)
{
    app_t *a = (app_t *)arg;
    ktr_set_split(split);
    if (!make_all(a)) {
        aos_hal_log("karts", "no memory for the island (psram free %u KB)", (unsigned)psram_free_kb());
        a->failed = true;
        return;
    }
    pose_menu(a);
    __atomic_store_n(&a->still_req, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&a->ready, true, __ATOMIC_RELEASE);
    uint32_t last = 0;
    while (!aos_hal_worker_should_stop()) {
        if (a->dev_bench) {
            bench(a);
            continue;
        }
        int q = a->quality;
        a->W = RES[q][0];
        a->H = RES[q][1];
        int req = __atomic_exchange_n(&a->start_req, 0, __ATOMIC_ACQ_REL);
        if (req) {
            kg_start(&a->game, req, a->demo);
            for (int i = 0; i < 2; i++) a->item_seen[i] = a->in_item[i];
            a->left = 0;
            a->over = false;
            a->racing = true;
            last = 0;
        }
        int i = free_slot(a);
        if (__atomic_load_n(&a->still_req, __ATOMIC_ACQUIRE)) {
            if (i < 0) {
                aos_hal_worker_sleep(2);
                continue;
            }
            __atomic_store_n(&a->still_req, 0, __ATOMIC_RELEASE);
            __atomic_store_n(&a->fst[i], F_BUSY, __ATOMIC_RELEASE);
            if (!a->racing) pose_menu(a);
            render(a, i, true);
            ready(a, i);
            continue;
        }
        if (!a->racing || a->paused || a->hold) {
            aos_hal_worker_sleep(10);
            last = 0;
            continue;
        }
        uint32_t now = ktr_now_us();
        if (i < 0 || (last && now - last < FRAME_MIN_US)) {
            /* no slot free: the panel has not taken the frames drawn yet */
            aos_hal_worker_sleep(1);
            if (i < 0) a->perf_wait_us += ktr_now_us() - now;
            continue;
        }
        float dt = last ? (float)(now - last) / 1e6f : KG_DT;
        if (dt > 0.07f) dt = 0.07f;
        last = now;
        __atomic_store_n(&a->fst[i], F_BUSY, __ATOMIC_RELEASE);
#ifdef AOS_SIM_BUILTIN
        /* development: KT_SPEED=n runs the race n times faster */
        if (getenv("KT_SPEED")) dt *= (float)atoi(getenv("KT_SPEED"));
#endif
        step(a, dt);
        a->perf_step_us += ktr_now_us() - now;
        render(a, i, false);
        ready(a, i);
        if (a->game.state == KG_OVER && a->game.t > RESULT_AFTER) a->over = true;
    }
    ktr_set_split(NULL);
}

/* --------------------------------------------------------------------------
 * Putting frames on the screen (LVGL's thread), Explorador's
 * -------------------------------------------------------------------------- */
static void canvas_show(app_t *a, int i)
{
    if (!a->cv_buf) {
        a->cv_buf = (uint16_t *)kt_malloc((size_t)a->SW * (size_t)a->SH * 2);
        if (!a->cv_buf) return;
        lv_canvas_set_buffer(a->canvas, a->cv_buf, a->SW, a->SH, LV_COLOR_FORMAT_RGB565);
    }
    int W = a->fw[i], H = a->fh[i];
    const uint16_t *src = a->fr[i];
    uint32_t sx = ((uint32_t)W << 16) / (uint32_t)a->SW, sy = ((uint32_t)H << 16) / (uint32_t)a->SH;
    for (int y = 0; y < a->SH; y++) {
        const uint16_t *row = src + (size_t)(((uint32_t)y * sy) >> 16) * (size_t)W;
        uint16_t *d = a->cv_buf + (size_t)y * (size_t)a->SW;
        uint32_t acc = 0;
        for (int x = 0; x < a->SW; x++, acc += sx) d[x] = row[acc >> 16];
    }
    lv_obj_remove_flag(a->canvas, LV_OBJ_FLAG_HIDDEN);
    lv_obj_invalidate(a->canvas);
}

static bool ppa_show(app_t *a, int i)
{
    uint16_t *back = aos_hal_display_back();
    if (!back) return false;
    int W = a->fw[i], H = a->fh[i];
    int k = (a->SW * 16) / W;
    if ((a->SH * 16) / H < k) k = (a->SH * 16) / H;
    int dw = W * k / 16, dh = H * k / 16;
    if (!aos_hal_display_blit_into_fit(back, (a->SW - dw) / 2, (a->SH - dh) / 2, dw, dh, a->fr[i], W, H, W, false)) return false;
    return aos_hal_display_flip(back);
}

static void present(app_t *a)
{
    int best = -1;
    uint32_t bs = 0;
    for (int i = 0; i < KA_NF; i++)
        if (__atomic_load_n(&a->fst[i], __ATOMIC_ACQUIRE) == F_READY && (best < 0 || a->fseq[i] > bs)) {
            best = i;
            bs = a->fseq[i];
        }
    if (best < 0) return;
    for (int i = 0; i < KA_NF; i++)
        if (i != best && __atomic_load_n(&a->fst[i], __ATOMIC_ACQUIRE) == F_READY) __atomic_store_n(&a->fst[i], F_FREE, __ATOMIC_RELEASE);
    if (!a->fstill[best] && a->state != KA_RACE) {
        __atomic_store_n(&a->fst[best], F_FREE, __ATOMIC_RELEASE);
        return;
    }
    uint32_t t0 = ktr_now_us();
    bool shown = false;
    if (!a->fstill[best] && a->ppa != 0) {
        shown = ppa_show(a, best);
        if (a->ppa < 0) {
            a->ppa = shown ? 1 : 0;
            aos_hal_log("karts", "frames through %s", shown ? "the PPA, flipped" : "the canvas");
        }
        if (shown) {
            __atomic_store_n(&a->fst[best], F_FREE, __ATOMIC_RELEASE);
            if (!lv_obj_has_flag(a->canvas, LV_OBJ_FLAG_HIDDEN)) lv_obj_add_flag(a->canvas, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (!shown) {
        canvas_show(a, best);
        if (a->shown >= 0 && a->shown != best) __atomic_store_n(&a->fst[a->shown], F_FREE, __ATOMIC_RELEASE);
        __atomic_store_n(&a->fst[best], F_SHOWN, __ATOMIC_RELEASE);
        a->shown = best;
    }
    if (!a->fstill[best]) {
        a->perf_present_us += ktr_now_us() - t0;
        a->perf_presents++;
    }
}

static void perf_log(app_t *a)
{
    uint32_t now = aos_hal_uptime_ms();
    if (!a->perf_t0) {
        perf_reset(a, now);
        return;
    }
    uint32_t el = now - a->perf_t0;
    if (el < PERF_MS) return;
    unsigned n = a->perf_frames ? a->perf_frames : 1, np = a->perf_presents ? a->perf_presents : 1;
    unsigned fps10 = a->perf_presents * 10000u / el;
    a->fps10 = (int)fps10;
    char t[10][8];
    ms10(t[0], a->perf_frame_us, n);
    ms10(t[1], a->perf_worst, 1);
    ms10(t[2], a->perf_step_us, n);
    ms10(t[3], a->perf_scene_us, n);
    ms10(t[4], a->perf_geo_us, n);
    ms10(t[5], a->perf_bands_us, n);
    ms10(t[6], a->perf_sky_us, n);
    ms10(t[7], a->perf_over_us, n);
    ms10(t[8], a->perf_present_us, np);
    ms10(t[9], a->perf_wait_us, n);
    /* two lines: the log cuts one at 255 characters */
    aos_hal_log("karts", "%u.%u fps %dx%d%s (drawn %u), frame %s ms (worst %s): scene %s, geometry %s, bands %s (cpu: sky+sea %s, over %s), step %s",
                fps10 / 10, fps10 % 10, a->W, a->H, a->game.players > 1 ? " split" : "", a->perf_frames, t[0], t[1], t[3], t[4], t[5], t[6], t[7], t[2]);
    aos_hal_log("karts", "  present %s ms beside it, waited %s | %u things, %u corners, %u triangles (lost %u), %u k px | psram held %u KB, free %u KB",
                t[8], t[9], (unsigned)(a->perf_items / n), (unsigned)(a->perf_verts / n), (unsigned)(a->perf_tris / n), (unsigned)a->perf_lost,
                (unsigned)(a->perf_px / n / 1000), (unsigned)(kt_mem_used() / 1024), (unsigned)psram_free_kb());
    perf_reset(a, now);
}

/* --------------------------------------------------------------------------
 * Loading
 * -------------------------------------------------------------------------- */
static void load_show(app_t *a, bool on)
{
    if (on && !a->load_box) {
        a->load_box = lv_obj_create(a->root);
        lv_obj_remove_style_all(a->load_box);
        lv_obj_set_size(a->load_box, 560, 150);
        lv_obj_center(a->load_box);
        lv_obj_set_style_bg_color(a->load_box, lv_color_hex(0x10324A), 0);
        lv_obj_set_style_bg_opa(a->load_box, LV_OPA_90, 0);
        lv_obj_set_style_radius(a->load_box, 26, 0);
        lv_obj_remove_flag(a->load_box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_t *l = lv_label_create(a->load_box);
        lv_obj_set_style_text_font(l, aos_font_body, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(0xFFFFFF), 0);
        lv_label_set_text(l, _("Armando la isla"));
        lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 30);
        a->load_bar = lv_bar_create(a->load_box);
        lv_obj_set_size(a->load_bar, 460, 14);
        lv_obj_align(a->load_bar, LV_ALIGN_BOTTOM_MID, 0, -34);
        lv_obj_set_style_bg_color(a->load_bar, lv_color_hex(0x1E4E6C), 0);
        lv_obj_set_style_bg_color(a->load_bar, lv_color_hex(0xFFB03A), LV_PART_INDICATOR);
        lv_bar_set_range(a->load_bar, 0, 100);
    }
    if (on) lv_bar_set_value(a->load_bar, a->progress, LV_ANIM_OFF);
    if (!on && a->load_box) {
        lv_obj_delete(a->load_box);
        a->load_box = a->load_bar = NULL;
    }
}

/* --------------------------------------------------------------------------
 * The races, for the screens
 * -------------------------------------------------------------------------- */

/* karts_dev.txt in the data folder: "bench" measures the engine as the app
 * opens, "auto" starts a race the board drives by itself, "split" makes it
 * of two views, "426" or "640" say the size of the frame */
static void dev_read(app_t *a)
{
    char path[160];
    snprintf(path, sizeof path, "%s/karts_dev.txt", aos_hal_path_data());
    FILE *f = fopen(path, "r");
    char b[64] = "";
    if (f) {
        size_t n = fread(b, 1, sizeof b - 1, f);
        b[n] = 0;
        fclose(f);
    }
    a->dev_auto = strstr(b, "auto") != NULL;
    a->dev_bench = strstr(b, "bench") != NULL;
    a->dev_split = strstr(b, "split") != NULL;
    a->dev_size = strstr(b, "426") ? 0 : strstr(b, "640") ? 1 : -1;
#ifdef AOS_SIM_BUILTIN
    if (getenv("KT_AUTO")) a->dev_auto = true;
    if (getenv("KT_BENCH")) a->dev_bench = true;
    if (getenv("KT_SPLIT")) a->dev_split = true;
    if (getenv("KT_SIZE")) a->dev_size = atoi(getenv("KT_SIZE")) < 640 ? 0 : 1;
#endif
    if (a->dev_auto || a->dev_bench) aos_hal_log("karts", "development:%s%s%s", a->dev_bench ? " bench" : "", a->dev_auto ? " auto" : "", a->dev_split ? " split" : "");
}

/* The menus' canvas is the size of the screen (1.8 MB); on the board the
 * race goes through the PPA and does not need it */
static void canvas_drop(app_t *a)
{
    if (a->ppa == 0 || !a->cv_buf) return;
    lv_obj_add_flag(a->canvas, LV_OBJ_FLAG_HIDDEN);
    kt_free(a->cv_buf);
    a->cv_buf = NULL;
    if (a->shown >= 0) __atomic_store_n(&a->fst[a->shown], F_FREE, __ATOMIC_RELEASE);
    a->shown = -1;
}

void kta_start(app_t *a, int players, bool demo)
{
    if (!a->ready) return;
    canvas_drop(a);
    ktn_close(a);
    a->players = players;
    a->demo = demo;
    a->paused = false;
    a->state = KA_RACE;
    a->over = false;
    a->perf_t0 = 0;
    a->hint = demo ? 0 : 1;
    __atomic_store_n(&a->start_req, players, __ATOMIC_RELEASE);
    aos_hal_display_refresh_request(60);
}

void kta_pause(app_t *a)
{
    if (a->state != KA_RACE || a->dev_bench) return;
    a->state = KA_PAUSE;
    a->paused = true;
    __atomic_store_n(&a->still_req, 1, __ATOMIC_RELEASE);
    ktn_show(a, KN_PAUSE);
}

void kta_resume(app_t *a)
{
    ktn_close(a);
    a->state = KA_RACE;
    a->paused = false;
    a->perf_t0 = 0;
}

void kta_to_menu(app_t *a)
{
    a->racing = false;
    a->paused = false;
    a->state = KA_MENU;
    __atomic_store_n(&a->still_req, 1, __ATOMIC_RELEASE);
    ktn_show(a, KN_MAIN);
}

void kta_quality(app_t *a, int q)
{
    a->quality = q ? 1 : 0;
    aos_hal_pref_set_i32("kt_q", a->quality);
    __atomic_store_n(&a->still_req, 1, __ATOMIC_RELEASE);
}

void kta_fps(app_t *a, bool on)
{
    a->fps_on = on;
    aos_hal_pref_set_i32("kt_fps", on);
}

/* --------------------------------------------------------------------------
 * The hands: fingers, gamepads, a keyboard
 * -------------------------------------------------------------------------- */
typedef struct {
    float steer, brake;
    bool  slide, back, item, has;
} hand_t;

static void touch(app_t *a, hand_t *h)
{
    aos_touch_point_t pts[AOS_TOUCH_MAX];
    aos_touch_points_n(pts, AOS_TOUCH_MAX);
    kth_layout_t L;
    kth_layout(&L, a->SW, a->SH, a->players > 1);
    bool st = false;
    uint8_t held = 0;
    for (int i = 0; i < AOS_TOUCH_MAX; i++) {
        ka_finger_t *f = &a->fing[i];
        const aos_touch_point_t *p = &pts[i];
        if (!p->down) {
            f->id = 0;
            f->role = R_NONE;
            continue;
        }
        float x = (float)p->x, y = (float)p->y;
        /* the button nearest to the finger, with some air round each */
        int b = -1;
        float bd = 1e9f;
        for (int k = 0; k < KH_BTNS; k++) {
            float dx = x - L.bx[k], dy = y - L.by[k], d = sqrtf(dx * dx + dy * dy) - L.br[k];
            if (d < 22 && d < bd) {
                bd = d;
                b = k;
            }
        }
        if (f->id != p->id || !f->id) {
            memset(f, 0, sizeof *f);
            f->id = p->id ? p->id : 0xFF;
            if (b >= 0) {
                f->role = R_BTN;
                f->btn = (uint8_t)b;
                if (b == KH_BTN_THROW) h->item = true;
                if (b == KH_BTN_PAUSE) a->boot_press = true;
            } else if (x < (float)a->SW * 0.5f && y > (float)a->SH * 0.25f) {
                f->role = R_STEER;
                a->st_bx = kt_clamp(x, L.sr, (float)a->SW * 0.5f - L.sr) / (float)a->SW;
                a->st_by = kt_clamp(y, L.sr, (float)a->SH - L.sr) / (float)a->SH;
            }
        } else if (f->role == R_BTN && b >= 0 && b != KH_BTN_PAUSE && f->btn != KH_BTN_PAUSE) {
            /* a thumb rolls from one to another without leaving the glass */
            if (b == KH_BTN_THROW && f->btn != KH_BTN_THROW) h->item = true;
            f->btn = (uint8_t)b;
        }
        if (f->role == R_STEER) {
            float v = (x - a->st_bx * (float)a->SW) / (L.sr * 0.95f);
            v = kt_clamp(v, -1, 1);
            a->st_x = v;
            /* fine near the middle */
            h->steer = -v * (0.55f + 0.45f * (v < 0 ? -v : v));
            st = true;
        } else if (f->role == R_BTN) {
            held |= (uint8_t)(1u << f->btn);
        }
    }
    if (!st) a->st_x = 0;
    a->st_on = st;
    a->btn_held = held;
    if (held & (1u << KH_BTN_SLIDE)) h->slide = true;
    if (held & (1u << KH_BTN_BRAKE)) h->brake = 1;
    h->back = h->brake > 0;
    h->has = true;
}

static bool key_in(const uint8_t *k, int n, uint8_t u)
{
    for (int i = 0; i < n; i++)
        if (k[i] == u) return true;
    return false;
}

/* one gamepad by itself, with aos_pad.h's roles */
static bool pad_one(aos_pad_t *p, int i)
{
    aos_gamepad_t g;
    uint32_t was = p->held, b = 0;
    if (!aos_hal_hid_gamepad_get(i, &g)) {
        memset(p, 0, sizeof *p);
        return false;
    }
    uint8_t d = aos_hal_hid_gamepad_dpad(&g);
    if (d & AOS_DPAD_UP) b |= AOS_PAD_UP;
    if (d & AOS_DPAD_DOWN) b |= AOS_PAD_DOWN;
    if (d & AOS_DPAD_LEFT) b |= AOS_PAD_LEFT;
    if (d & AOS_DPAD_RIGHT) b |= AOS_PAD_RIGHT;
    if (g.buttons & 0x003) b |= AOS_PAD_A;
    if (g.buttons & 0x00C) b |= AOS_PAD_B;
    if (g.buttons & 0x050) b |= AOS_PAD_L;
    if (g.buttons & 0x0A0) b |= AOS_PAD_R;
    if (g.buttons & 0x300) b |= AOS_PAD_START;
    p->held = b;
    p->pressed = b & ~was;
    p->connected = true;
    int16_t x = (g.axes & 1) ? g.axis[0] : 0;
    int ax = x < 0 ? -x : x;
    if (ax > 8000 && ax < 28000) p->analog = true;
    p->x = p->analog ? x : 0;
    return true;
}

static void pad_hand(const aos_pad_t *p, hand_t *h)
{
    float s = -(float)p->x / 32767.0f;
    if (s < 0.10f && s > -0.10f) s = 0;
    if (!p->analog) {
        if (aos_pad_held(p, AOS_PAD_LEFT)) s = 1;
        if (aos_pad_held(p, AOS_PAD_RIGHT)) s = -1;
    }
    h->steer = s;
    h->slide = aos_pad_held(p, AOS_PAD_A | AOS_PAD_R);
    h->item = aos_pad_pressed(p, AOS_PAD_B);
    h->brake = aos_pad_held(p, AOS_PAD_L) ? 1 : 0;
    h->back = aos_pad_held(p, AOS_PAD_DOWN | AOS_PAD_L);
    h->has = true;
}

/* Who drives with what. One: the first gamepad, or the keyboard, or the
 * fingers. Two: a gamepad each, or a gamepad and the keyboard. The fingers
 * take the lower view, which is where they are, when it is free. A place
 * with nobody is the board's */
static void hands(app_t *a)
{
    hand_t h[2], t;
    memset(h, 0, sizeof h);
    memset(&t, 0, sizeof t);
    touch(a, &t);
    int np = 0;
    bool start = false;
    for (int i = 0; i < AOS_GAMEPAD_MAX && np < 2; i++) {
        if (!pad_one(&a->one[np], i)) continue;
        if (aos_pad_pressed(&a->one[np], AOS_PAD_START)) start = true;
        pad_hand(&a->one[np], &h[np]);
        np++;
    }
    /* the keyboard: the arrows, space slides, enter throws, shift brakes;
     * for a second person at it, WASD with Q and E */
    uint8_t k[8], mods = 0;
    int n = aos_hal_usb_kbd_held(k, 8, &mods);
    static bool kb;
    if (n > 0) kb = true;
    if (kb && np < 2) {
        hand_t *q = &h[np];
        if (key_in(k, n, 0x50)) q->steer = 1;
        if (key_in(k, n, 0x4F)) q->steer = -1;
        q->brake = key_in(k, n, 0x51) || (mods & 0x22) ? 1 : 0;
        q->back = q->brake > 0;
        q->slide = key_in(k, n, 0x2C);
        q->item = key_in(k, n, 0x28) && !key_in(a->keys_prev, a->nkeys_prev, 0x28);
        q->has = true;
        if (np == 0 && a->players > 1) {
            q = &h[1];
            if (key_in(k, n, 0x04)) q->steer = 1;
            if (key_in(k, n, 0x07)) q->steer = -1;
            q->brake = key_in(k, n, 0x16) ? 1 : 0;
            q->back = q->brake > 0;
            q->slide = key_in(k, n, 0x14);
            q->item = key_in(k, n, 0x08) && !key_in(a->keys_prev, a->nkeys_prev, 0x08);
            q->has = q->steer != 0 || q->slide || a->in_has[1];
        }
    }
    if (key_in(k, n, 0x13) && !key_in(a->keys_prev, a->nkeys_prev, 0x13)) start = true;
    memcpy(a->keys_prev, k, sizeof k);
    a->nkeys_prev = n;
    bool touched = false;
    if (!h[a->players - 1].has) {
        h[a->players - 1] = t;
        touched = true;
    }
    a->touch_ui = touched;
    for (int i = 0; i < 2; i++) {
        a->in_steer[i] = kt_clamp(h[i].steer, -1, 1);
        a->in_brake[i] = h[i].brake;
        a->in_slide[i] = h[i].slide;
        a->in_back[i] = h[i].back;
        a->in_has[i] = h[i].has;
        if (h[i].item) a->in_item[i]++;
    }
    if (start) kta_pause(a);
}

/* The pause through LVGL as well: a touch the portal injects never reaches
 * the panel's raw samples */
static void tap_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    lv_indev_t *in = lv_indev_active();
    if (a->closing || a->state != KA_RACE || !in) return;
    lv_point_t pt;
    lv_indev_get_point(in, &pt);
    if (pt.x > a->SW - 110 && pt.y < 110) a->boot_press = true;
}

/* --------------------------------------------------------------------------
 * The clock
 * -------------------------------------------------------------------------- */
static void frame_cb(lv_timer_t *t)
{
    app_t *a = (app_t *)lv_timer_get_user_data(t);
    if (a->closing) return;
    uint32_t over = aos_ui_overlay() & ~(uint32_t)AOS_UI_OVER_TOAST;
    a->hold = over != 0;
    if (over) {
        if (a->state == KA_RACE && !a->dev_bench) kta_pause(a);
        return;
    }
    aos_pad_update(&a->pad, lv_tick_get());
    if (a->state == KA_LOAD) {
        if (a->failed) {
            load_show(a, false);
            a->state = KA_MENU;
            ktn_show(a, KN_MAIN);
            return;
        }
        if (!a->ready) {
            load_show(a, true);
            return;
        }
        load_show(a, false);
        if (a->dev_bench) {
            canvas_drop(a);
            a->state = KA_RACE;
        } else if (a->dev_auto) {
            kta_start(a, a->dev_split ? 2 : 1, true);
        } else {
            a->state = KA_MENU;
            ktn_show(a, KN_MAIN);
        }
    }
    if (a->boot_press) {
        a->boot_press = false;
        if (a->state == KA_RACE) kta_pause(a);
        else if (a->state == KA_PAUSE) kta_resume(a);
    }
    if (a->state == KA_RACE) {
        if (__atomic_exchange_n(&a->bench_done, false, __ATOMIC_ACQ_REL)) {
            aos_hal_log("karts", "bench done");
            kta_to_menu(a);
        } else if (!a->dev_bench) {
            hands(a);
            if (a->hint > 0 && a->game.state == KG_RACE) {
                float left = 5.0f - a->game.t;
                a->hint = left > 1 ? 1 : left > 0 ? left : 0;
            }
            if (a->over) {
                a->over = false;
                if (a->demo && a->dev_auto) {
                    kta_start(a, a->players, true);
                } else {
                    a->state = KA_RESULT;
                    a->paused = true;
                    __atomic_store_n(&a->still_req, 1, __ATOMIC_RELEASE);
                    ktn_show(a, KN_RESULT);
                }
            }
        }
    } else {
        ktn_pad(a);
    }
    present(a);
    if (a->state == KA_RACE && a->racing && !a->dev_bench) perf_log(a);
}

/* --------------------------------------------------------------------------
 * Life cycle
 * -------------------------------------------------------------------------- */
static void free_all(app_t *a)
{
    for (int i = 0; i < KA_NF; i++) kt_free(a->fr_mem[i]);
    kt_free(a->cv_buf);
    ktt_free(&a->text[0]);
    ktt_free(&a->text[1]);
    ktr_scene_free(&a->scene[0]);
    ktr_scene_free(&a->scene[1]);
    kt_world_free();
    kt_track_free();
    kt_models_free();
    kx_free();
    ktr_free();
}

static bool app_back(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a) return false;
    switch (a->state) {
    case KA_RACE:
        if (a->dev_bench) return false;
        kta_pause(a);
        return true;
    case KA_PAUSE: kta_resume(a); return true;
    case KA_RESULT: kta_to_menu(a); return true;
    default:
        if (a->screen == KN_SETTINGS) {
            ktn_show(a, KN_MAIN);
            return true;
        }
        return false;
    }
}

static bool app_button(aos_app_t *self, void *inst, int action)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a || (a->state != KA_RACE && a->state != KA_PAUSE)) return false;
    if (action == AOS_BUTTON_CLICK) a->boot_press = true;
    return action == AOS_BUTTON_CLICK || action == AOS_BUTTON_PRESS;
}

static void *karts_create(aos_app_t *self, lv_obj_t *root)
{
    app_t *a = (app_t *)kt_calloc(sizeof(app_t));
    if (!a) return NULL;
    uint32_t before = psram_free_kb();
    a->self = self;
    a->root = root;
    a->SW = lv_obj_get_width(root);
    a->SH = lv_obj_get_height(root);
    if (a->SW < a->SH) {
        int t = a->SW;
        a->SW = a->SH;
        a->SH = t;
    }
    bool ok = ktr_init(KA_MAXW, KA_MAXH) && ktr_scene_alloc(&a->scene[0]) && ktr_scene_alloc(&a->scene[1]);
    for (int i = 0; i < KA_NF && ok; i++) {
        /* 64-byte aligned: the PPA reads them by DMA */
        a->fr_mem[i] = (uint16_t *)kt_malloc((size_t)KA_MAXW * KA_MAXH * 2 + 64);
        if (!a->fr_mem[i]) ok = false;
        else a->fr[i] = (uint16_t *)(((uintptr_t)a->fr_mem[i] + 63) & ~(uintptr_t)63);
    }
    if (!ok) {
        aos_hal_log("karts", "out of memory (psram free %u KB)", (unsigned)before);
        free_all(a);
        kt_free(a);
        return NULL;
    }
    a->shown = -1;
    a->ppa = -1;
    a->state = KA_LOAD;
    a->players = 1;
    int32_t v;
    a->quality = aos_hal_pref_get_i32("kt_q", &v) ? v != 0 : 1;
    a->fps_on = aos_hal_pref_get_i32("kt_fps", &v) && v;
    dev_read(a);
    if (a->dev_size >= 0) a->quality = a->dev_size;
    ktt_build(&a->text[0], 240);
    ktt_build(&a->text[1], 360);
    lv_obj_set_style_bg_color(root, lv_color_hex(0x0C2A40), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    a->canvas = lv_canvas_create(root);
    lv_obj_set_pos(a->canvas, 0, 0);
    lv_obj_set_size(a->canvas, a->SW, a->SH);
    lv_obj_remove_flag(a->canvas, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(a->canvas, LV_OBJ_FLAG_HIDDEN);
    a->tap = lv_obj_create(root);
    lv_obj_remove_style_all(a->tap);
    lv_obj_set_size(a->tap, a->SW, a->SH);
    lv_obj_add_flag(a->tap, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(a->tap, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(a->tap, tap_cb, LV_EVENT_PRESSED, a);
    a->worker_ok = aos_hal_worker_start_on("karts", worker_fn, a, 12 * 1024, 0, 3);
    if (!a->worker_ok) {
        aos_hal_log("karts", "no worker");
        lv_obj_clean(root);
        free_all(a);
        kt_free(a);
        return NULL;
    }
    load_show(a, true);
    a->timer = lv_timer_create(frame_cb, TICK_MS, a);
    aos_hal_display_refresh_request(60);
    aos_hal_log("karts", "open %dx%d | psram free before %u KB, held %u KB", a->SW, a->SH, (unsigned)before, (unsigned)(kt_mem_used() / 1024));
    return a;
}

static void karts_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a) return;
    a->closing = true;
    if (a->worker_ok) aos_hal_worker_stop();
    if (a->timer) lv_timer_delete(a->timer);
    aos_hal_display_refresh_request(0);
    if (a->root) lv_obj_clean(a->root);
    free_all(a);
    kt_free(a);
    aos_hal_log("karts", "closed | peak %u KB, left %u", (unsigned)(kt_mem_peak() / 1024), (unsigned)kt_mem_used());
}

static void karts_show(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (a) a->perf_t0 = 0;
    aos_hal_display_refresh_request(60);
}

static void karts_hide(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (a) kta_pause(a);
    aos_hal_display_refresh_request(0);
}

/* The launcher icon: a pink kart with a cat's ears over it */
static const uint8_t KT_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER,   0, -14, 30, 28, 13,         AIC_C_LIT(0x2A2830), 255),
    AIC_RECT(AIC_CENTER, -11, -28, 9,  14, 3,          AIC_C_LIT(0x2A2830), 255),
    AIC_RECT(AIC_CENTER,  11, -28, 9,  14, 3,          AIC_C_LIT(0x2A2830), 255),
    AIC_RECT(AIC_CENTER,  -7, -14, 9,  10, AIC_CIRCLE, AIC_C_LIT(0xFFB02A), 255),
    AIC_RECT(AIC_CENTER,   7, -14, 9,  10, AIC_CIRCLE, AIC_C_LIT(0xFFB02A), 255),
    AIC_RECT(AIC_CENTER,   0,  13, 54, 20, 9,          AIC_C_LIT(0xFF7DB4), 255),
    AIC_RECT(AIC_CENTER, -29,  17, 15, 28, 6,          AIC_C_LIT(0x1E1C24), 255),
    AIC_RECT(AIC_CENTER,  29,  17, 15, 28, 6,          AIC_C_LIT(0x1E1C24), 255),
    AIC_END
};

static bool karts_init(aos_app_t *app)
{
    app->desc.id       = "demo.karts";
    app->desc.name     = "Karts";
    app->desc.icon     = LV_SYMBOL_PLAY;
    app->desc.icon_vec = AOS_ICON_NONE;
    aos_icon_set_ops(app, KT_ICON, sizeof KT_ICON);
    app->desc.color_a  = 0x1AA7C8;
    app->desc.color_b  = 0xFFC45A;
    app->desc.order    = 169;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN | AOS_APP_FLAG_LANDSCAPE | AOS_APP_FLAG_LONG_DRAG;

    app->create  = karts_create;
    app->destroy = karts_destroy;
    app->show    = karts_show;
    app->hide    = karts_hide;
    app->back    = app_back;
    app->button  = app_button;
    return true;
}

AOS_APP_ENTRY(karts_init);
