/*
 * EXPLORADOR - a rover with a turret on five unknown planets, drawn live in
 * 3D (see rv_app.h for the map of the files).
 *
 * Missions on each planet (hunts, beacons, escorts, waves, a defence,
 * rescues, crystals, a boss) and a free drive with a base to put in at;
 * stars, records, credits, the garage. Lying down only.
 *
 * Corsario's threads and frames. The worker (core 0) makes the planets and
 * drives: it steps the rover, the shots and the creatures, draws the frame
 * small (426 x 240 at the normal quality) with both cores (rvr_frame splits
 * every pass and balances the split each frame) and leaves it in one of
 * three slots. LVGL's timer, every 8 ms, reads the fingers, the gamepad and
 * the keyboard, hands the sound its cues and values, and puts the newest
 * finished frame on the panel: the PPA scales it into the panel's free
 * buffer, which is then flipped to, while the worker already draws the
 * next. The menus are LVGL panels over a still frame scaled into a canvas;
 * where there is no panel to flip (the simulator) the drive goes through
 * the canvas too.
 *
 * The log says every 5 s what a frame costs, by parts (on the board:
 * /api/log).
 */
#include "rv_app.h"
#include "aos_icon_ops.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TICK_MS      8
#define FRAME_MIN_US 16000
#define PERF_MS      5000
#define RESULT_AFTER 2.6f
#define PROP_RANGE   300.0f
#define FOE_RANGE    700.0f

/* The frame's sizes, Planeo's: each scales by a whole number of sixteenths
 * into the 1280 x 720 screen */
static const int RES[RA_QUALITIES + 1][2] = { { 320, 180 }, { 426, 240 }, { 512, 288 },
                                              { 640, 360 } /* on trial, dev_640 */ };

uint32_t rvr_now_us(void)
{
    return (uint32_t)aos_hal_uptime_us();
}

static const char *const WORLD_LOG[RW_WORLDS] = { "oxido", "escarcha", "espora", "brasa", "prisma" };

static uint32_t psram_free_kb(void)
{
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    return hp / 1024;
}

static void ups_of(const app_t *a, int up[RU_UPS])
{
    for (int i = 0; i < RU_UPS; i++) up[i] = a->save.up[i];
}

/* --------------------------------------------------------------------------
 * The worker
 * -------------------------------------------------------------------------- */

static void make_world(app_t *a, int req)
{
    uint32_t t0 = rvr_now_us();
    a->progress = 0;
    bool ok = rvw_generate(&a->world, req, 11u + (uint32_t)req * 131u, aos_hal_worker_split, &a->progress);
    rvm_fog(a->world.fog, a->world.fog_near, a->world.fog_far);
    uint32_t ms = (rvr_now_us() - t0) / 1000;
    uint32_t fk = psram_free_kb();
    uint32_t least = a->world.gen_free_kb && a->world.gen_free_kb < fk ? a->world.gen_free_kb : fk;
    if (!a->psram_least || least < a->psram_least) a->psram_least = least;
    aos_hal_log("rover", "planet %s made in %u ms (heights %u, props+shadows %u, colours %u, levels %u), %d props, "
                "highest %d m | psram held %u KB, free %u KB, %u KB while making it",
                WORLD_LOG[req % RW_WORLDS], (unsigned)ms, (unsigned)a->world.gen_ms[0], (unsigned)a->world.gen_ms[1],
                (unsigned)a->world.gen_ms[2], (unsigned)a->world.gen_ms[3], a->world.nprop, (int)a->world.hmax,
                (unsigned)(rv_mem_used() / 1024), (unsigned)fk, (unsigned)a->world.gen_free_kb);
    a->wkind = req;
    a->near_ok = false;
    if (!a->driving) {
        /* the menus' picture: the rover and the creatures in a row */
        int up[RU_UPS];
        ups_of(a, up);
        rvg_start(&a->game, &a->world, -1, up);
        rvg_showcase(&a->game, &a->world);
        __atomic_store_n(&a->still_req, 1, __ATOMIC_RELEASE);
    }
    int expect = req;
    if (__atomic_compare_exchange_n(&a->gen_req, &expect, -1, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) a->world_ok = ok;
}

static void perf_reset(app_t *a, uint32_t now);
static void ms10(char *b, uint64_t us, unsigned n);

static int free_slot(app_t *a)
{
    for (int i = 0; i < RA_NF; i++)
        if (__atomic_load_n(&a->fst[i], __ATOMIC_ACQUIRE) == F_FREE) return i;
    return -1;
}

static void over_fn(void *arg, uint16_t *out, int W, int H, int y0, int y1)
{
    app_t *a = (app_t *)arg;
    int part = y0 == 0 ? 0 : 1;
    uint32_t t0 = rvr_now_us();
    rvm_draw(&a->tris, out, W, H, y0, y1);
    uint32_t t1 = rvr_now_us();
    rvf_draw(&a->fx, out, W, H, y0, y1);
    uint32_t t2 = rvr_now_us();
    if (a->hud_on) rvh_draw(&a->lay, &a->hs, &a->text, out, y0, y1);
    uint32_t t3 = rvr_now_us();
    a->ovt[part][0] = t1 - t0;
    a->ovt[part][1] = t2 - t1;
    a->ovt[part][2] = t3 - t2;
}


static void camera(app_t *a, float dt, bool still, rv_cam_t *cam)
{
    const rg_rover_t *r = &a->game.r;
    const rw_world_t *w = &a->world;
    memset(cam, 0, sizeof *cam);
    cam->tanfov = 0.8f;
    cam->time = a->game.t;
    cam->flash = a->game.flash;
    bool menu = still && !a->driving;
    if (menu || a->showcase || a->cam_mode == 1) {
        /* ahead and to the left of the rover, low, looking back at it (and
         * at the creatures in a row); the garage's closer, the rover on the
         * left of the frame */
        float fx = rvr_cos(r->yaw), fy = rvr_sin(r->yaw), rx = fy, ry = -fx;
        bool gar = menu && a->garage_view;
        float ahead = gar ? 7.5f : menu || a->showcase ? 13.0f : 9.0f, side = gar ? -2.5f : menu || a->showcase ? -5.0f : -6.5f;
        float ex = r->x + fx * ahead + rx * side, ey = r->y + fy * ahead + ry * side;
        float lx = r->x + fx * (gar ? 0.0f : -1.5f) + rx * (gar ? -3.2f : -1.0f);
        float ly = r->y + fy * (gar ? 0.0f : -1.5f) + ry * (gar ? -3.2f : -1.0f);
        if (!menu && !a->showcase) {
            lx = r->x + fx;
            ly = r->y + fy;
        }
        cam->x = rvw_wrap(ex);
        cam->y = rvw_wrap(ey);
        float g = rvw_height(w, cam->x, cam->y);
        cam->z = (r->z > g ? r->z : g) + (gar ? 2.0f : 2.6f);
        cam->yaw = atan2f(ly - ey, lx - ex);
        cam->pitch = gar ? -0.12f : -0.1f;
        return;
    }
    /* behind and above, the heading followed a little late */
    if (!a->cam_ok) {
        a->cam_yaw = r->yaw;
        a->cam_ok = true;
    }
    float e = r->yaw - a->cam_yaw;
    while (e > 3.14159f) e -= 6.28318f;
    while (e < -3.14159f) e += 6.28318f;
    float k = dt * 3.0f;
    a->cam_yaw += e * (k > 1 ? 1 : k);
    /* the two heights, as Corsario's: near and low, far and high; the
     * camera glides from one to the other */
    float want_back = a->view ? 22.0f : 10.5f, want_up = a->view ? 11.0f : 4.3f;
    float ahead = a->view ? 22.0f : 14.0f;
    if (a->cam_back <= 0) a->cam_back = want_back, a->cam_up = want_up;
    float kv = dt * 3.0f;
    kv = kv > 1 ? 1 : kv;
    a->cam_back += (want_back - a->cam_back) * kv;
    a->cam_up += (want_up - a->cam_up) * kv;
    float cy = rvr_cos(a->cam_yaw), sy = rvr_sin(a->cam_yaw);
    cam->x = rvw_wrap(r->x - cy * a->cam_back);
    cam->y = rvw_wrap(r->y - sy * a->cam_back);
    float g = rvw_height(w, cam->x, cam->y);
    float z = r->z + a->cam_up;
    if (z < g + 2.0f) z = g + 2.0f;
    cam->z = z;
    cam->yaw = a->cam_yaw;
    /* looking at a point ahead of the rover, a little over the ground */
    float dz = r->z + 1.0f - z, dh = a->cam_back + ahead;
    cam->pitch = atan2f(dz, dh);
}

static void pose_at(rm_pose_t *ps, int kind, float x, float y, float z, float yaw, float t)
{
    memset(ps, 0, sizeof *ps);
    ps->kind = kind;
    ps->p[0] = x;
    ps->p[1] = y;
    ps->p[2] = z;
    ps->f[0] = rvr_cos(yaw);
    ps->f[1] = rvr_sin(yaw);
    ps->r[0] = ps->f[1];
    ps->r[1] = -ps->f[0];
    ps->u[2] = 1;
    ps->t = t;
}

static bool near_cam(const rv_cam_t *cam, float x, float y, float range)
{
    float dx = rvw_d(x - cam->x), dy = rvw_d(y - cam->y);
    return dx * dx + dy * dy < range * range;
}

/* The props in sight's reach, in the planet's order: three thousand of them
 * were gone through every frame (84 KB of PSRAM). The list is made again
 * when the camera has gone NEAR_MORE metres from where it was made. */
#define NEAR_MORE 40.0f

static void near_props(app_t *a, const rv_cam_t *cam)
{
    const rw_world_t *w = &a->world;
    if (a->near_ok && near_cam(cam, a->near_x, a->near_y, NEAR_MORE)) return;
    a->nnear = 0;
    for (int i = 0; i < w->nprop; i++)
        if (near_cam(cam, w->prop[i].x, w->prop[i].y, PROP_RANGE + NEAR_MORE + 1.0f)) a->near[a->nnear++] = (uint16_t)i;
    a->near_x = cam->x;
    a->near_y = cam->y;
    a->near_ok = true;
}

typedef struct {
    app_t    *a;
    rv_cam_t  cam;
    rv_proj_t pr;
    bool      still;
    uint32_t  us_things, us_fx, us_hud;
} things_t;

/* What goes over the ground, made ready: the triangles, the effects and the
 * instruments' state. The ground needs none of it, so rvr_frame() runs it
 * on one core while the other begins with the ground. */
static void frame_things(void *arg)
{
    things_t *ft = (things_t *)arg;
    app_t *a = ft->a;
    uint32_t t0 = rvr_now_us();
    int W = a->W, H = a->H;
    bool still = ft->still;
    rg_game_t *g = &a->game;
    rw_world_t *w = &a->world;
    rv_cam_t cam = ft->cam;
    rv_proj_t pr = ft->pr;
    uint32_t amb = w->sky_hor;
    bool garage = still && !a->driving && a->garage_view;
    /* the things of triangles: the props near, the mission's things, the
     * creatures, the rover */
    rvm_begin(&a->tris);
    rm_pose_t ps;
    near_props(a, &cam);
    for (int i = 0; i < a->nnear; i++) {
        const rw_prop_t *q = &w->prop[a->near[i]];
        if (!near_cam(&cam, q->x, q->y, PROP_RANGE)) continue;
        pose_at(&ps, RM_MUSHROOM + q->kind, q->x, q->y, q->z, q->yaw, g->t);
        ps.size = q->size;
        ps.var = q->var;
        rvm_add(&a->tris, &ps, &pr, w->sun, amb, w->night);
    }
    if (g->lander && near_cam(&cam, g->lx, g->ly, FOE_RANGE)) {
        pose_at(&ps, RM_LANDER, g->lx, g->ly, g->lz, g->lyaw, g->t);
        rvm_add(&a->tris, &ps, &pr, w->sun, amb, w->night);
    }
    if (g->ant.on && near_cam(&cam, g->ant.x, g->ant.y, FOE_RANGE)) {
        pose_at(&ps, RM_ANTENNA, g->ant.x, g->ant.y, g->ant.z, 0, g->t);
        ps.hurt = g->ant.hurt;
        rvm_add(&a->tris, &ps, &pr, w->sun, amb, w->night);
    }
    if (g->truck.on && near_cam(&cam, g->truck.x, g->truck.y, FOE_RANGE)) {
        rvg_truck_pose(g, &ps);
        rvm_add(&a->tris, &ps, &pr, w->sun, amb, w->night);
    }
    for (int i = 0; i < RG_ITEMS; i++) {
        const rg_item_t *it = &g->item[i];
        if (!it->on || it->kind == RI_BEACON || !near_cam(&cam, it->x, it->y, PROP_RANGE)) continue;
        if (it->kind == RI_ASTRO) {
            float yaw = atan2f(rvw_d(g->r.y - it->y), rvw_d(g->r.x - it->x));
            pose_at(&ps, RM_ASTRONAUT, it->x, it->y, it->z, yaw, it->t);
        } else {
            pose_at(&ps, RM_PICKUP, it->x, it->y, it->z, 0, it->t);
            ps.var = it->kind == RI_REPAIR ? 1 : 0;
        }
        rvm_add(&a->tris, &ps, &pr, w->sun, amb, w->night);
    }
    for (int i = 0; i < RG_FOES && !garage; i++) {
        if (!g->foe[i].on || !near_cam(&cam, g->foe[i].x, g->foe[i].y, FOE_RANGE)) continue;
        rvg_foe_pose(g, i, &ps);
        rvm_add(&a->tris, &ps, &pr, w->sun, amb, w->night);
    }
    if (!g->r.wrecked || g->r.wreck_t < 0.15f) {
        rvg_rover_pose(g, &ps, w->night);
        rvm_add(&a->tris, &ps, &pr, w->sun, amb, w->night);
    }
    rvm_finish(&a->tris);
    uint32_t tp = rvr_now_us();
    /* the effects: the particles, the shots, the beacons */
    rvf_begin(&a->fx);
    rvf_parts(&a->fx, &pr, &g->parts);
    for (int i = 0; i < RG_SHOTS; i++) {
        const rg_shot_t *s = &g->shot[i];
        if (!s->on) continue;
        bool rocket = s->home != -1;
        float l = s->mine && !rocket ? 0.035f : 0.09f;
        float tail[3] = { s->p[0] - s->v[0] * l, s->p[1] - s->v[1] * l, s->p[2] - s->v[2] * l };
        rvf_streak(&a->fx, &pr, tail, s->p, s->mine ? (rocket ? 0.18f : 0.09f) : 0.16f, s->col, 30);
        rvf_disc(&a->fx, &pr, s->p, s->mine ? (rocket ? 0.8f : 0.45f) : 0.6f, s->col, 20, true, 1.5f);
    }
    uint16_t gold = rvr_565(0xFFD040);
    for (int i = 0; i < RG_ITEMS; i++) {
        const rg_item_t *it = &g->item[i];
        if (!it->on || !near_cam(&cam, it->x, it->y, 900.0f)) continue;
        if (it->kind == RI_BEACON) {
            /* the next beacon tall and bright, the others faint */
            bool next = true;
            for (int k = 0; k < i; k++)
                if (g->item[k].on && g->item[k].kind == RI_BEACON) next = false;
            rvf_beam(&a->fx, &pr, it->x, it->y, it->z, it->z + (next ? 60.0f : 25.0f), next ? 1.2f : 0.6f, next ? gold : 0xFFFF,
                     next ? 18 : 7);
            if (next) rvf_ring(&a->fx, &pr, it->x, it->y, it->z + 0.2f, 11.0f, 1.2f, gold, 12);
        } else if (it->kind == RI_ASTRO) {
            rvf_beam(&a->fx, &pr, it->x, it->y, it->z, it->z + 30.0f, 0.5f, rvr_565(0xFF9A40), 9);
        } else if (it->kind == RI_CRYSTAL) {
            float q[3] = { it->x, it->y, it->z + 1.0f };
            rvf_disc(&a->fx, &pr, q, 1.4f, rvr_565(0x60E0FF), 12, true, 1.0f);
        }
    }
    if (g->lander && (g->kind == RG_FREE || (g->kind == RG_RESCUE && g->aboard >= g->goal) || g->kind == RG_ESCORT))
        rvf_beam(&a->fx, &pr, g->lx, g->ly, g->lz, g->lz + 70.0f, 1.4f, rvr_565(0x60FF90), 12);
    if (g->r.shield > 0.01f && g->r.hurt > 0.3f) {
        float q[3] = { g->r.x, g->r.y, g->r.z + 1.1f };
        rvf_disc(&a->fx, &pr, q, 3.0f, rvr_565(0x7CC8FF), (int)(g->r.hurt * 12.0f), true, 2.0f);
    }
    rvf_finish(&a->fx);
    uint32_t tf = rvr_now_us();
    /* the instruments' state; they are drawn in the bands over the world */
    a->hud_on = !still && !a->showcase;
    uint32_t th0 = rvr_now_us();
    if (a->hud_on) {
        rvh_state_t *s = &a->hs;
        const rg_rover_t *r = &g->r;
        if (a->lay.W != W || a->lay.H != H) rvh_layout(&a->lay, W, H);
        s->armor = r->armor;
        s->shield = r->shield;
        s->heat = r->heat;
        s->hot = r->hot;
        s->kmh = fabsf(r->v) * 3.6f;
        s->mv_x = -a->in_steer;
        s->mv_y = a->in_thr;
        s->mv_on = a->mv_on;
        s->mv_bx = a->mv_bx;
        s->mv_by = a->mv_by;
        s->hint_a = a->hints_seen ? 0.0f : a->drive_t < 4.0f ? 1.0f : a->drive_t < 5.0f ? 5.0f - a->drive_t : 0.0f;
        s->aim_x = a->in_ax;
        s->aim_y = a->in_ay;
        s->aim_on = a->in_aim;
        s->yaw = r->yaw;
        s->planet = RT_W_OXIDO + a->wkind % RW_WORLDS;
        s->intro_t = a->intro_t;
        s->pressed = a->btn_held;
        s->fps10 = a->cfg.fps ? a->fps10 : 0;
        s->touch_ui = !a->pad.connected;
        s->kind = g->kind;
        s->goal = g->goal;
        s->got = g->kind == RG_HUNT ? g->kills : g->got;
        s->clock = g->t;
        s->limit = g->limit;
        s->credits = a->save.credits + g->credits;
        s->banner = g->banner;
        s->banner_t = g->banner_t;
        s->done = g->state == RG_ST_DONE;
        s->bar = -1;
        s->to_go = -1;
        if (g->kind == RG_ESCORT) {
            s->bar = g->truck.on ? g->truck.hp : 0;
            s->bar_word = RT_W_TRUCK;
            float dx = rvw_d(g->lx - g->truck.x), dy = rvw_d(g->ly - g->truck.y);
            s->to_go = sqrtf(dx * dx + dy * dy);
        } else if (g->kind == RG_DEFEND) {
            s->bar = g->ant.on ? g->ant.hp : 0;
            s->bar_word = RT_W_ANTENNA;
        } else if (g->kind == RG_BOSS && g->boss >= 0) {
            const rg_foe_t *b = &g->foe[g->boss];
            s->bar = b->on ? b->hp / b->hp_max : 0;
            s->bar_word = RT_W_B_OXIDO + w->kind;
        }
        s->ndot = 0;
        for (int i = 0; i < RG_FOES && s->ndot < RH_DOTS; i++) {
            const rg_foe_t *f = &g->foe[i];
            if (!f->on) continue;
            rvh_dot_t *d = &s->dot[s->ndot++];
            d->dx = rvw_d(f->x - r->x);
            d->dy = rvw_d(f->y - r->y);
            d->col = f->boss ? rvr_565(0xFF2020) : f->kind == RM_SAUCER ? rvr_565(0xFF60E0) : rvr_565(0xFF4A3A);
        }
        float ox, oy, oz, sx, sy, sd;
        s->mark = g->state != RG_ST_DONE && rvg_objective(g, &ox, &oy, &oz);
        if (s->mark) {
            if (s->ndot < RH_DOTS) {
                rvh_dot_t *d = &s->dot[s->ndot++];
                d->dx = rvw_d(ox - r->x);
                d->dy = rvw_d(oy - r->y);
                d->col = rvr_565(0xFFD040);
            }
            s->mark_on = rvr_project(&pr, ox, oy, oz, &sx, &sy, &sd) && sx > 0 && sx < (float)W && sy > 0 && sy < (float)H;
            s->mark_x = sx;
            s->mark_y = sy;
            float cx = rvw_d(ox - cam.x), cy = rvw_d(oy - cam.y);
            s->mark_dx = cx * pr.rx + cy * pr.ry;
            float fwd = cx * pr.fx + cy * pr.fy;
            s->mark_dy = fwd > 0 ? -fabsf(fwd) * 0.25f : -fwd;
            float ddx = rvw_d(ox - r->x), ddy = rvw_d(oy - r->y);
            s->mark_d = sqrtf(ddx * ddx + ddy * ddy);
        }
        float ap[3];
        rvg_aim_point(g, ap);
        s->reticle = !r->wrecked && rvr_project(&pr, ap[0], ap[1], ap[2], &sx, &sy, NULL);
        s->ret_x = sx;
        s->ret_y = sy;
    }
    ft->us_hud = rvr_now_us() - th0;
    ft->us_things = tp - t0;
    ft->us_fx = tf - tp;
}

/* A frame. still: for the menus and the pause (no instruments; in the menus
 * the rover and the creatures in a row) */
static void render(app_t *a, int slot, float dt, bool still)
{
    uint32_t t0 = rvr_now_us();
    int W = a->W, H = a->H;
    things_t ft = { .a = a, .still = still };
    camera(a, dt, still, &ft.cam);
    rvr_setup(&ft.cam, W, H, &ft.pr);
    rv_prof_t prof;
    uint16_t *out = a->fr[slot];
    memset(a->ovt, 0, sizeof a->ovt);
    __atomic_store_n(&rvm_tri_px, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&rvf_disc_px, 0, __ATOMIC_RELAXED);
    rvr_frame(&a->world, &ft.cam, &ft.pr, out, frame_things, &ft, over_fn, a, &prof);
    uint32_t t2 = rvr_now_us();
    a->fw[slot] = W;
    a->fh[slot] = H;
    a->fstill[slot] = still;
    a->fseq[slot] = ++a->seq;
    __atomic_store_n(&a->fst[slot], F_READY, __ATOMIC_RELEASE);
    if (!still) {
        a->perf_frames++;
        a->perf_frame_us += t2 - t0;
        a->perf_obj_us += ft.us_things;
        a->perf_fx_us += ft.us_fx;
        a->perf_pre_us += prof.us_pre;
        a->perf_ground_us += prof.us_ground;
        a->perf_gnd_cpu += prof.us_gnd_cpu;
        a->perf_sky_cpu += prof.us_sky_cpu;
        a->perf_over_us += prof.us_over;
        a->perf_hud_us += ft.us_hud;
        a->perf_samples += prof.samples;
        a->perf_lines += prof.lines;
        a->perf_tris += (uint64_t)a->tris.n;
        a->perf_objs += (uint64_t)a->tris.objects;
        for (int k = 0; k < 3; k++) a->perf_ov[k] += a->ovt[0][k] + a->ovt[1][k];
        if (prof.us_over > a->perf_over_max) a->perf_over_max = prof.us_over;
        uint32_t tp = __atomic_load_n(&rvm_tri_px, __ATOMIC_RELAXED), dp = __atomic_load_n(&rvf_disc_px, __ATOMIC_RELAXED);
        a->perf_tpx += tp;
        a->perf_dpx += dp;
        if (tp > a->perf_tpx_max) a->perf_tpx_max = tp;
        if (dp > a->perf_dpx_max) a->perf_dpx_max = dp;
    }
}

static void step(app_t *a, float dt)
{
    rg_game_t *g = &a->game;
    if (!g->autopilot) {
        g->in_throttle = a->in_thr;
        g->in_steer = a->in_steer;
        g->in_aim_x = a->in_ax;
        g->in_aim_y = a->in_ay;
        g->in_aim = a->in_aim;
    }
    g->in_fire = a->in_fire;
    g->in_turn = a->in_turn;
#ifdef AOS_SIM_BUILTIN
    /* development: RV_SPEED=n runs the drive n times faster */
    if (getenv("RV_SPEED")) dt *= (float)atoi(getenv("RV_SPEED"));
#endif
    a->intro_t += dt;
    a->drive_t += dt;
    if (a->showcase) {
        /* everyone stands; only time goes on */
        g->t += dt;
        for (int i = 0; i < RG_FOES; i++) g->foe[i].t += dt;
        return;
    }
    float left = dt;
    while (left > 0) {
        float h = left > 1.0f / 60.0f ? 1.0f / 60.0f : left;
        rvg_step(g, &a->world, h);
        left -= h;
    }
    if (g->events) {
        __atomic_fetch_or(&a->events, g->events, __ATOMIC_RELAXED);
        g->events = 0;
    }
    if (g->at_base) {
        g->at_base = false;
        a->at_base = true;
    }
}

/* The engine measured on drives that are always the same: on each planet the
 * rover drives itself with a fixed step, and every 0.4 s of the drive the
 * frame is drawn and timed in each of the engine's modes (rvr_mode), from
 * the same instant. The log gives each mode's times and a sum of its
 * pixels, which must not change from one mode to another, nor from one
 * build to the next unless the picture was meant to. Asked for with "bench"
 * in rover_dev.txt (dev_read). Nothing is kept: the drives never end. */
#define BENCH_FRAMES 24
/* as it was; each change alone; all of them */
static const uint8_t BENCH_MODE[] = { 0, RVR_FAST, RVR_BESIDE, RVR_RUNS, RVR_BESIDE | RVR_RUNS,
                                      RVR_FAST | RVR_BESIDE | RVR_RUNS,
                                      /* only in the frames that take the ground's columns in pairs */
                                      RVR_FAST | RVR_BESIDE | RVR_RUNS | RVR_EVERY };
#define BENCH_MODES ((int)(sizeof BENCH_MODE))

typedef struct {
    uint64_t frame, things, world, over, gnd, sky, hud;
    uint32_t sum;
} bench_t;

static void bench(app_t *a)
{
    int up[RU_UPS] = { 0 };
    int normal = rvr_mode, modes = a->W > 512 ? BENCH_MODES : BENCH_MODES - 1;
    for (int k = 0; k < RW_WORLDS && !aos_hal_worker_should_stop(); k++) {
        if (!a->world_ok || a->wkind != k) {
            __atomic_store_n(&a->gen_req, k, __ATOMIC_RELEASE);
            make_world(a, k);
        }
        a->mission = k * RG_MISSIONS / RW_WORLDS;
        a->game.autopilot = true;
        rvg_start(&a->game, &a->world, a->mission, up);
        a->cam_ok = false;
        a->cam_back = 0;
        a->intro_t = 0;
        bench_t b[BENCH_MODES];
        memset(b, 0, sizeof b);
        uint64_t tris = 0, samples = 0, worked = 0;
        for (int n = 0; n < BENCH_FRAMES && !aos_hal_worker_should_stop(); n++) {
            for (int s = 0; s < 12; s++) step(a, 1.0f / 30.0f);
            for (int m = 0; m < modes; m++) {
                int i;
                while ((i = free_slot(a)) < 0 && !aos_hal_worker_should_stop()) aos_hal_worker_sleep(1);
                if (i < 0) break;
                rvr_mode = BENCH_MODE[m];
                __atomic_store_n(&a->fst[i], F_BUSY, __ATOMIC_RELEASE);
                perf_reset(a, 1);
                /* the camera glides once, with the first mode */
                render(a, i, m ? 0 : 0.4f, false);
                b[m].frame += a->perf_frame_us;
                b[m].things += a->perf_obj_us;
                b[m].gnd += a->perf_gnd_cpu;
                b[m].sky += a->perf_sky_cpu;
                b[m].hud += a->perf_ov[2];
                b[m].world += a->perf_ground_us;
                b[m].over += a->perf_over_us;
                tris += a->perf_tris;
                if (!m) samples += a->perf_samples;
                if (BENCH_MODE[m] == normal) worked += a->perf_samples;
                uint32_t h = b[m].sum;
                const uint16_t *px = a->fr[i];
                for (int q = 0; q < a->W * a->H; q++) h = (h ^ px[q]) * 16777619u;
                b[m].sum = h;
#ifdef AOS_SIM_BUILTIN
                /* RV_DUMP=folder: a few of the frames, to look at */
                if (getenv("RV_DUMP") && n % 8 == 6 && (BENCH_MODE[m] | RVR_EVERY) == (normal | RVR_EVERY)) {
                    char path[256];
                    snprintf(path, sizeof path, "%s/%s-%02d-%dx%d%s.raw", getenv("RV_DUMP"), WORLD_LOG[k], n, a->W, a->H,
                             BENCH_MODE[m] & RVR_EVERY ? "-every" : "");
                    FILE *f = fopen(path, "wb");
                    if (f) {
                        fwrite(px, 2, (size_t)a->W * a->H, f);
                        fclose(f);
                    }
                }
#endif
            }
        }
        /* closed halfway: some modes have a frame more than others */
        if (aos_hal_worker_should_stop()) break;
        for (int m = 0; m < modes; m++) {
            char t[7][8];
            ms10(t[0], b[m].frame, BENCH_FRAMES);
            ms10(t[1], b[m].things, BENCH_FRAMES);
            ms10(t[2], b[m].world, BENCH_FRAMES);
            ms10(t[3], b[m].over, BENCH_FRAMES);
            ms10(t[4], b[m].gnd, BENCH_FRAMES);
            ms10(t[5], b[m].sky, BENCH_FRAMES);
            ms10(t[6], b[m].hud, BENCH_FRAMES);
            aos_hal_log("rover", "bench %s mode %d: frame %s ms (ground+sky %s, over+hud %s) cpu: ground %s, sky %s, things %s, "
                        "hud %s, sum %08x%s",
                        WORLD_LOG[k], BENCH_MODE[m], t[0], t[2], t[3], t[4], t[5], t[1], t[6], (unsigned)b[m].sum,
                        b[m].sum == b[0].sum || (BENCH_MODE[m] & RVR_EVERY) ? "" : " DIFFERENT");
        }
        /* where the ground's time goes, with nothing else on (the panel has
         * its frame by now) */
        aos_hal_worker_sleep(60);
        int f = free_slot(a);
        if (f >= 0) {
            __atomic_store_n(&a->fst[f], F_BUSY, __ATOMIC_RELEASE);
            rvr_mode = normal | RVR_PROBE;
            render(a, f, 0, false);
            aos_hal_log("rover", "bench %s, the ground on one core alone: %u us, again %u, written nowhere %u, all covered %u",
                        WORLD_LOG[k], (unsigned)rvr_probe[RVR_P_PLAIN], (unsigned)rvr_probe[RVR_P_AGAIN],
                        (unsigned)rvr_probe[RVR_P_NOWRITE], (unsigned)rvr_probe[RVR_P_COVERED]);
        }
        aos_hal_log("rover", "bench %s: %u triangles, %u k samples a frame, %u k worked out", WORLD_LOG[k],
                    (unsigned)(tris / (BENCH_FRAMES * modes)), (unsigned)(samples / BENCH_FRAMES / 1000),
                    (unsigned)(worked / BENCH_FRAMES / 1000));
    }
    rvr_mode = normal;
    a->dev_bench = false;
    __atomic_store_n(&a->bench_done, true, __ATOMIC_RELEASE);
}

static void worker_fn(void *arg)
{
    app_t *a = (app_t *)arg;
    rvr_set_split(aos_hal_worker_split);
    uint32_t last = 0;
    while (!aos_hal_worker_should_stop()) {
        int req = __atomic_load_n(&a->gen_req, __ATOMIC_ACQUIRE);
        if (req >= 0) {
            make_world(a, req);
            last = 0;
            continue;
        }
        if (!a->world_ok) {
            aos_hal_worker_sleep(10);
            continue;
        }
        if (__atomic_load_n(&a->start_req, __ATOMIC_ACQUIRE)) {
            int up[RU_UPS];
            ups_of(a, up);
            rvg_set_looks(a->save.sel);
            a->game.autopilot = a->dev_auto;
            a->game.staged = a->dev_stage;
            rvg_start(&a->game, &a->world, a->mission, up);
            if (a->showcase) rvg_showcase(&a->game, &a->world);
            a->cam_ok = false;
            a->intro_t = 0;
            a->driving = true;
            last = 0;
            __atomic_store_n(&a->start_req, 0, __ATOMIC_RELEASE);
            if (a->dev_bench) bench(a);
        }
        if (a->repair_req) {
            rvg_repair(&a->game);
            a->repair_req = false;
        }
        int i = free_slot(a);
        if (__atomic_load_n(&a->still_req, __ATOMIC_ACQUIRE)) {
            if (i < 0) {
                aos_hal_worker_sleep(2);
                continue;
            }
            __atomic_store_n(&a->fst[i], F_BUSY, __ATOMIC_RELEASE);
            rvg_set_looks(a->save.sel);
            render(a, i, 0, true);
            __atomic_store_n(&a->still_req, 0, __ATOMIC_RELEASE);
            continue;
        }
        if (!a->driving || a->paused || a->hold) {
            aos_hal_worker_sleep(10);
            last = 0;
            continue;
        }
        uint32_t now = rvr_now_us();
        if (i < 0 || (last && now - last < FRAME_MIN_US)) {
            /* no slot free: the panel has not taken the frames drawn yet */
            uint32_t w0 = rvr_now_us();
            aos_hal_worker_sleep(1);
            if (i < 0) a->perf_wait_us += rvr_now_us() - w0;
            continue;
        }
        float dt = last ? (float)(now - last) / 1e6f : 1.0f / 60.0f;
        if (dt > 0.05f) dt = 0.05f;
        last = now;
        __atomic_store_n(&a->fst[i], F_BUSY, __ATOMIC_RELEASE);
        uint32_t ts = rvr_now_us();
        step(a, dt);
        a->perf_step_us += rvr_now_us() - ts;
        render(a, i, dt, false);
    }
    rvr_set_split(NULL);
}

/* --------------------------------------------------------------------------
 * Putting frames on the screen (LVGL's thread), Corsario's
 * -------------------------------------------------------------------------- */

static void canvas_show(app_t *a, int i)
{
    if (!a->cv_buf) {
        a->cv_buf = (uint16_t *)rv_malloc((size_t)a->SW * a->SH * 2);
        if (!a->cv_buf) return;
        lv_canvas_set_buffer(a->canvas, a->cv_buf, a->SW, a->SH, LV_COLOR_FORMAT_RGB565);
    }
    int W = a->fw[i], H = a->fh[i];
    const uint16_t *src = a->fr[i];
    uint32_t sx = ((uint32_t)W << 16) / (uint32_t)a->SW, sy = ((uint32_t)H << 16) / (uint32_t)a->SH;
    for (int y = 0; y < a->SH; y++) {
        const uint16_t *row = src + (size_t)((y * sy) >> 16) * W;
        uint16_t *d = a->cv_buf + (size_t)y * a->SW;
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
    int x = (a->SW - dw) / 2, y = (a->SH - dh) / 2;
    if (!aos_hal_display_blit_into_fit(back, x, y, dw, dh, a->fr[i], W, H, W, false)) return false;
    return aos_hal_display_flip(back);
}

static void present(app_t *a)
{
    int best = -1;
    uint32_t bs = 0;
    for (int i = 0; i < RA_NF; i++) {
        if (__atomic_load_n(&a->fst[i], __ATOMIC_ACQUIRE) == F_READY && (best < 0 || a->fseq[i] > bs)) {
            best = i;
            bs = a->fseq[i];
        }
    }
    if (best < 0) return;
    for (int i = 0; i < RA_NF; i++)
        if (i != best && __atomic_load_n(&a->fst[i], __ATOMIC_ACQUIRE) == F_READY)
            __atomic_store_n(&a->fst[i], F_FREE, __ATOMIC_RELEASE);
    if (!a->fstill[best] && a->state != RA_DRIVE) {
        __atomic_store_n(&a->fst[best], F_FREE, __ATOMIC_RELEASE);
        return;
    }
    uint32_t t0 = rvr_now_us();
    bool shown = false;
    if (!a->fstill[best] && a->ppa != 0) {
        shown = ppa_show(a, best);
        if (a->ppa < 0) {
            a->ppa = shown ? 1 : 0;
            aos_hal_log("rover", "frames through %s", shown ? "the PPA, flipped" : "the canvas");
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
        a->perf_present_us += rvr_now_us() - t0;
        a->perf_presents++;
    }
}

static void perf_reset(app_t *a, uint32_t now)
{
    a->perf_t0 = now;
    a->perf_frames = a->perf_presents = 0;
    a->perf_frame_us = a->perf_ground_us = a->perf_over_us = a->perf_hud_us = a->perf_present_us = 0;
    a->perf_gnd_cpu = a->perf_sky_cpu = 0;
    a->perf_obj_us = a->perf_fx_us = a->perf_pre_us = a->perf_step_us = a->perf_wait_us = 0;
    a->perf_samples = a->perf_lines = a->perf_tris = a->perf_objs = 0;
    a->perf_ov[0] = a->perf_ov[1] = a->perf_ov[2] = 0;
    a->perf_over_max = a->perf_tpx = a->perf_dpx = a->perf_tpx_max = a->perf_dpx_max = 0;
}

/* tenths of a millisecond from a sum of microseconds over n */
static void ms10(char *b, uint64_t us, unsigned n)
{
    unsigned t = (unsigned)(us / n / 100);
    snprintf(b, 8, "%u.%u", (t / 10) % 10000, t % 10);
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
    char fr[8], ob[8], fx[8], pr[8], gr[8], ov[8], hu[8], st[8], ps[8], wt[8], gc[8], sc[8];
    ms10(wt, a->perf_wait_us, n);
    ms10(fr, a->perf_frame_us, n);
    ms10(ob, a->perf_obj_us, n);
    ms10(fx, a->perf_fx_us, n);
    ms10(pr, a->perf_pre_us, n);
    ms10(gr, a->perf_ground_us, n);
    ms10(ov, a->perf_over_us, n);
    ms10(hu, a->perf_hud_us, n);
    ms10(st, a->perf_step_us, n);
    ms10(ps, a->perf_present_us, np);
    /* two lines: the log cuts one at 255 characters */
    ms10(gc, a->perf_gnd_cpu, n);
    ms10(sc, a->perf_sky_cpu, n);
    /* the things, the effects and the instruments' state are made beside
     * the ground: its time has theirs within */
    aos_hal_log("rover", "%u.%u fps %dx%d (drawn %u), frame %s ms: pre %s, ground+sky %s (cpu: ground %s, sky %s, "
                "things %s, effects %s, hud state %s), over+hud %s, step %s",
                fps10 / 10, fps10 % 10, a->W, a->H, a->perf_frames, fr, pr, gr, gc, sc, ob, fx, hu, ov, st);
    aos_hal_log("rover", "  present %s ms beside it, waited %s, share of over %d %%, %u k samples, %u lines, %u things, "
                "%u triangles, %s, mission %d",
                ps, wt, (int)(rvr_share(1) * 100.0f + 0.5f),
                (unsigned)(a->perf_samples / n / 1000), (unsigned)(a->perf_lines / n), (unsigned)(a->perf_objs / n),
                (unsigned)(a->perf_tris / n), WORLD_LOG[a->wkind % RW_WORLDS], a->mission);
    {
        /* the third: the memory, and what the pass over the ground did
         * (both cores' time summed, the frame's worst, the pixels) */
        uint32_t fk = psram_free_kb();
        if (!a->psram_least || fk < a->psram_least) a->psram_least = fk;
        char t1[8], t2[8], t3[8], om[8];
        ms10(t1, a->perf_ov[0], n);
        ms10(t2, a->perf_ov[1], n);
        ms10(t3, a->perf_ov[2], n);
        ms10(om, a->perf_over_max, 1);
        aos_hal_log("rover", "  psram held %u KB, free %u KB, least %u KB | over cpu: tris %s, effects %s, hud %s, worst over %s ms | "
                    "px: tris %u k (worst %u k), discs %u k (worst %u k)",
                    (unsigned)(rv_mem_used() / 1024), (unsigned)fk, (unsigned)a->psram_least, t1, t2, t3, om,
                    (unsigned)(a->perf_tpx / n / 1000), (unsigned)(a->perf_tpx_max / 1000),
                    (unsigned)(a->perf_dpx / n / 1000), (unsigned)(a->perf_dpx_max / 1000));
    }
#ifdef AOS_SIM_BUILTIN
    {
        const rg_game_t *g = &a->game;
        aos_hal_log("rover", "dbg kind %d state %d t %d kills %d got %d/%d alive? armor %d truck %d ant %d boss %d cr %d",
                    g->kind, g->state, (int)g->t, g->kills, g->got, g->goal, (int)(g->r.armor * 100),
                    (int)(g->truck.hp * 100), (int)(g->ant.hp * 100),
                    g->boss >= 0 && g->foe[g->boss].on ? (int)g->foe[g->boss].hp : -1, g->credits);
    }
#endif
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
        lv_obj_set_style_bg_color(a->load_box, lv_color_hex(0x161226), 0);
        lv_obj_set_style_bg_opa(a->load_box, LV_OPA_90, 0);
        lv_obj_set_style_radius(a->load_box, 26, 0);
        lv_obj_remove_flag(a->load_box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        a->load_lbl = lv_label_create(a->load_box);
        lv_obj_set_style_text_font(a->load_lbl, aos_font_body, 0);
        lv_obj_set_style_text_color(a->load_lbl, lv_color_hex(0xFFFFFF), 0);
        lv_obj_align(a->load_lbl, LV_ALIGN_TOP_MID, 0, 30);
        a->load_bar = lv_bar_create(a->load_box);
        lv_obj_set_size(a->load_bar, 460, 14);
        lv_obj_align(a->load_bar, LV_ALIGN_BOTTOM_MID, 0, -34);
        lv_obj_set_style_bg_color(a->load_bar, lv_color_hex(0x2E2846), 0);
        lv_obj_set_style_bg_color(a->load_bar, lv_color_hex(0xE8A030), LV_PART_INDICATOR);
        lv_bar_set_range(a->load_bar, 0, 100);
        lv_obj_invalidate(a->root);
    }
    if (!on && a->load_box) {
        lv_obj_delete(a->load_box);
        a->load_box = a->load_lbl = a->load_bar = NULL;
    }
}

static void load_update(app_t *a)
{
    if (!a->load_box) return;
    int req = a->gen_req;
    int k = req >= 0 ? req : a->wkind;
    char b[96];
    snprintf(b, sizeof b, _("Armando el planeta: %s"), _(RN_WORLD_NAME[k % RW_WORLDS]));
    lv_label_set_text(a->load_lbl, b);
    lv_bar_set_value(a->load_bar, a->progress, LV_ANIM_OFF);
}

static void ask_world(app_t *a, int k)
{
    k %= RW_WORLDS;
    if (a->world_ok && a->gen_req < 0 && a->wkind == k) return;
    a->world_ok = false;
    __atomic_store_n(&a->gen_req, k, __ATOMIC_RELEASE);
}

/* --------------------------------------------------------------------------
 * The drives, for the screens
 * -------------------------------------------------------------------------- */

/* rover_dev.txt in the data folder: "auto" drives by itself (to measure),
 * "bench" measures the engine, "640" draws at 640 x 360 */
static void dev_read(app_t *a)
{
    char path[160];
    snprintf(path, sizeof path, "%s/rover_dev.txt", aos_hal_path_data());
    FILE *f = fopen(path, "r");
    char b[64] = "";
    if (f) {
        size_t n = fread(b, 1, sizeof b - 1, f);
        b[n] = 0;
        fclose(f);
    }
    a->dev_auto = strstr(b, "auto") != NULL;
    a->dev_bench = strstr(b, "bench") != NULL;
    a->dev_640 = strstr(b, "640") != NULL;
#ifdef AOS_SIM_BUILTIN
    if (getenv("RV_AUTO")) a->dev_auto = true;
    if (getenv("RV_BENCH")) a->dev_bench = true;
    if (getenv("RV_640")) a->dev_640 = true;
    if (getenv("RV_STAGE")) a->dev_stage = atoi(getenv("RV_STAGE"));
    if (getenv("RV_SHOWCASE")) a->showcase = true;
    if (getenv("RV_CAM")) a->cam_mode = atoi(getenv("RV_CAM"));
#endif
    if (a->dev_auto) aos_hal_log("rover", "development: the rover drives by itself");
}

static void drive_begin(app_t *a)
{
    dev_read(a);
    rvn_close(a);
    a->state = RA_DRIVE;
    a->paused = false;
    a->result_up = false;
    a->done_t = 0;
    a->perf_t0 = 0;
    a->events = 0;
    a->at_base = false;
    __atomic_store_n(&a->start_req, 1, __ATOMIC_RELEASE);
    aos_hal_display_refresh_request(60);
}

/* The menus' canvas is the size of the screen (1.8 MB); the drive goes
 * through the PPA on the board, so it is let go before a planet is made
 * (the 3.4 MB a planet takes while it is made came on top of it there:
 * 576 KB of PSRAM left at the least). The pause and the results take it
 * again, when no planet is being made. */
static void canvas_drop(app_t *a)
{
    if (a->ppa == 0 || !a->cv_buf) return;
    lv_obj_add_flag(a->canvas, LV_OBJ_FLAG_HIDDEN);
    rv_free(a->cv_buf);
    a->cv_buf = NULL;
    if (a->shown >= 0) __atomic_store_n(&a->fst[a->shown], F_FREE, __ATOMIC_RELEASE);
    a->shown = -1;
}

void rva_start_mission(app_t *a, int mission)
{
    if (mission < 0 || mission >= RG_MISSIONS) return;
    canvas_drop(a);
    a->driving = false;
    a->mission = mission;
    ask_world(a, rvg_mission_world(mission));
    drive_begin(a);
}

void rva_start_free(app_t *a, int world)
{
    canvas_drop(a);
    a->driving = false;
    a->mission = -1;
    ask_world(a, world);
    drive_begin(a);
}

void rva_restart(app_t *a)
{
    canvas_drop(a);
    a->driving = false;
    drive_begin(a);
}

void rva_pause(app_t *a)
{
    if (a->state != RA_DRIVE || !a->driving) return;
    a->state = RA_PAUSE;
    a->paused = true;
    __atomic_store_n(&a->still_req, 1, __ATOMIC_RELEASE);
    rvn_show(a, RN_PAUSE);
}

void rva_resume(app_t *a)
{
    rvn_close(a);
    a->state = RA_DRIVE;
    a->paused = false;
    a->perf_t0 = 0;
}

void rva_to_menu(app_t *a)
{
    a->driving = false;
    a->paused = false;
    a->state = RA_MENU;
    a->garage_view = false;
    /* the menus' picture again: the rover parked, the creatures in a row */
    int up[RU_UPS];
    ups_of(a, up);
    rvg_start(&a->game, &a->world, -1, up);
    rvg_showcase(&a->game, &a->world);
    __atomic_store_n(&a->still_req, 1, __ATOMIC_RELEASE);
    rvn_show(a, RN_MAIN);
}

bool rva_world_open(app_t *a, int world)
{
    return rvg_total_stars(&a->save) >= rvg_world_needs(world);
}

/* The menus keep the planet they have behind them: making another for a
 * tab took 3.5-4.5 s and 3.4 MB more on the board */
void rva_show_world(app_t *a, int world)
{
    (void)a;
    (void)world;
}

void rva_menu_view(app_t *a, bool garage)
{
    a->garage_view = garage;
    __atomic_store_n(&a->still_req, 1, __ATOMIC_RELEASE);
}

void rva_buy(app_t *a, int up)
{
    int lv = a->save.up[up];
    int cost = rvg_up_cost(up, lv);
    if (!cost || a->save.credits < cost) return;
    a->save.credits -= cost;
    a->save.up[up] = (uint8_t)(lv + 1);
    rvg_store(&a->save);
    rvx_cue(RX_BUY);
    /* at the base, the rover has it now */
    if (a->state == RA_BASE) {
        int ups[RU_UPS];
        ups_of(a, ups);
        memcpy(a->game.up, ups, sizeof ups);
        rvg_stats(&a->game.st, ups);
    }
    aos_hal_log("rover", "bought upgrade %d to level %d, %d credits left", up, lv + 1, (int)a->save.credits);
}

void rva_look(app_t *a, int kind, int opt)
{
    if (kind < 0 || kind >= RC_KINDS || opt < 0 || opt >= RC_OPTS) return;
    if (!((a->save.own[kind] >> opt) & 1)) {
        int cost = rvg_look_cost(kind, opt);
        if (a->save.credits < cost) return;
        a->save.credits -= cost;
        a->save.own[kind] |= (uint8_t)(1u << opt);
        rvx_cue(RX_BUY);
    }
    a->save.sel[kind] = (uint8_t)opt;
    rvg_store(&a->save);
    rvg_set_looks(a->save.sel);
    __atomic_store_n(&a->still_req, 1, __ATOMIC_RELEASE);
}

void rva_repair(app_t *a)
{
    a->repair_req = true;
    a->game.r.armor = 1.0f;
    rvx_cue(RX_REPAIR);
}

void rva_leave_base(app_t *a)
{
    rvn_close(a);
    a->state = RA_DRIVE;
    a->paused = false;
    a->perf_t0 = 0;
}

void rva_cfg_store(app_t *a)
{
    aos_hal_pref_set_i32("ex_snd", a->cfg.sound);
    aos_hal_pref_set_i32("ex_q", a->cfg.quality);
    aos_hal_pref_set_i32("ex_cam", a->view);
    aos_hal_pref_set_i32("ex_fps", a->cfg.fps);
    rvx_enable(a->cfg.sound);
}

void rva_quality(app_t *a, int q)
{
    q = q < 0 ? 0 : q >= RA_QUALITIES ? RA_QUALITIES - 1 : q;
    a->cfg.quality = q;
    if (a->dev_640) q = RA_QUALITIES;
    a->W = RES[q][0];
    a->H = RES[q][1];
    rvt_build(&a->text, a->H);
    rvh_layout(&a->lay, a->W, a->H);
    __atomic_store_n(&a->still_req, 1, __ATOMIC_RELEASE);
}

static void cfg_load(app_t *a)
{
    int32_t v;
    a->cfg.sound = !aos_hal_pref_get_i32("ex_snd", &v) || v;
    a->cfg.quality = aos_hal_pref_get_i32("ex_q", &v) && v >= 0 && v < RA_QUALITIES ? v : 1;
    a->view = aos_hal_pref_get_i32("ex_cam", &v) && v == 1 ? 1 : 0;
    a->cfg.fps = aos_hal_pref_get_i32("ex_fps", &v) && v;
    a->hints_seen = aos_hal_pref_get_i32("ex_hints", &v) && v;
}

/* --------------------------------------------------------------------------
 * The hands: fingers, the gamepad, the keyboard
 * -------------------------------------------------------------------------- */

static void view_next(app_t *a)
{
    a->view = (a->view + 1) % 2;
    aos_hal_pref_set_i32("ex_cam", a->view);
}

static void button(app_t *a, int b)
{
    rvx_cue(RX_CLICK);
    if (b == RH_BTN_PAUSE) rva_pause(a);
    else view_next(a);
}

static int hit_button(const rvh_layout_t *L, float fx, float fy)
{
    int pad = (int)(8 * L->u);
    for (int b = 0; b < RH_BTNS; b++)
        if (fx >= L->btn_x[b] - pad && fx < L->btn_x[b] + L->btn_s + pad && fy < L->btn_y + L->btn_s + pad) return b;
    return -1;
}

/* a finger on the stick or the cross: where it leans, a unit disc (y up +) */
static void lean(float R, float cx, float cy, float fx, float fy, float *vx, float *vy)
{
    float x = (fx - cx) / R, y = (cy - fy) / R;
    float d = sqrtf(x * x + y * y);
    if (d > 1) {
        x /= d;
        y /= d;
    }
    if (d < 0.12f) x = y = 0;
    *vx = x;
    *vy = y;
}

static void touch(app_t *a)
{
    aos_touch_point_t pts[AOS_TOUCH_MAX];
    aos_touch_points_n(pts, AOS_TOUCH_MAX);
    int W = a->W, H = a->H;
    rvh_layout_t L;
    rvh_layout(&L, W, H);
    float kx = (float)W / (float)a->SW, ky = (float)H / (float)a->SH;
    bool mv = false, aim = false;
    uint8_t held = 0;
    for (int i = 0; i < AOS_TOUCH_MAX; i++) {
        ra_finger_t *f = &a->fing[i];
        const aos_touch_point_t *p = &pts[i];
        if (!p->down) {
            f->id = 0;
            f->role = R_NONE;
            continue;
        }
        float fx = p->x * kx, fy = p->y * ky;
        if (f->id != p->id || !f->id) {
            memset(f, 0, sizeof *f);
            f->id = p->id ? p->id : 0xFF;
            int b = hit_button(&L, fx, fy);
            if (b >= 0) {
                f->role = R_BTN;
                f->btn = (uint8_t)b;
                if (!(a->lv_btn_ms && lv_tick_get() - a->lv_btn_ms < 400)) {
                    a->raw_btn_ms = lv_tick_get();
                    button(a, b);
                }
            } else if (fy > (float)H * 0.35f) {
                f->role = fx < (float)W * 0.5f ? R_MOVE : R_AIM;
                if (f->role == R_MOVE) {
                    /* the stick's base where the thumb lands, whole on the frame */
                    float m = L.stick_r + 10 * L.u;
                    float bx = fx < m ? m : fx > (float)W * 0.5f - m ? (float)W * 0.5f - m : fx;
                    float by = fy > (float)H - m ? (float)H - m : fy;
                    a->mv_bx = bx;
                    a->mv_by = by;
                }
            }
        }
        float vx, vy;
        switch (f->role) {
        case R_MOVE:
            lean(L.stick_r, a->mv_bx, a->mv_by, fx, fy, &vx, &vy);
            a->in_thr = vy;
            a->in_steer = -vx;
            mv = true;
            break;
        case R_AIM:
            lean(L.cross_r, L.aim_x, L.aim_y, fx, fy, &vx, &vy);
            a->in_ax = vx;
            a->in_ay = vy;
            aim = vx != 0 || vy != 0;
            break;
        case R_BTN:
            if (f->btn < RH_BTNS) held |= (uint8_t)(1u << f->btn);
            break;
        default: break;
        }
    }
    a->btn_held = held;
    if (!a->pad.connected && a->nkeys_prev == 0) {
        if (!mv) a->in_thr = a->in_steer = 0;
        a->mv_on = mv;
        a->in_aim = aim;
    }
}

/* The buttons through LVGL as well: a touch the portal injects never
 * reaches the panel's raw samples */
static void tap_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    if (a->closing || a->state != RA_DRIVE) return;
    lv_indev_t *indev = lv_indev_active();
    if (!indev) return;
    lv_point_t pt;
    lv_indev_get_point(indev, &pt);
    uint32_t now = lv_tick_get();
    if (a->raw_btn_ms && now - a->raw_btn_ms < 400) return;
    rvh_layout_t L;
    rvh_layout(&L, a->W, a->H);
    float fx = (float)pt.x * (float)a->W / (float)a->SW, fy = (float)pt.y * (float)a->H / (float)a->SH;
    int b = hit_button(&L, fx, fy);
    if (b >= 0) {
        a->lv_btn_ms = now;
        button(a, b);
    }
}

static bool key_in(const uint8_t *k, int n, uint8_t u)
{
    for (int i = 0; i < n; i++)
        if (k[i] == u) return true;
    return false;
}

/* the right stick of the first pad that has one: Z and Rz, or Rx and Ry */
static bool right_stick(float *x, float *y)
{
    for (int i = 0; i < AOS_GAMEPAD_MAX; i++) {
        aos_gamepad_t p;
        if (!aos_hal_hid_gamepad_get(i, &p)) continue;
        int ax = -1, ay = -1;
        if ((p.axes & (1u << 2)) && (p.axes & (1u << 5))) ax = 2, ay = 5;
        else if ((p.axes & (1u << 3)) && (p.axes & (1u << 4))) ax = 3, ay = 4;
        if (ax < 0) continue;
        *x = (float)p.axis[ax] / 32767.0f;
        *y = -(float)p.axis[ay] / 32767.0f;
        return true;
    }
    return false;
}

static void hands(app_t *a)
{
    touch(a);
    a->in_fire = false;
    a->in_turn = 0;
    /* the gamepad: the left stick or the d-pad drives, the right stick aims
     * and fires, A fires ahead, L and R turn the turret, B the camera,
     * START pauses */
    if (a->pad.connected) {
        float t = 0, s = 0;
        if (a->pad.x || a->pad.y) {
            t = -(float)a->pad.y / 32767.0f;
            s = -(float)a->pad.x / 32767.0f;
        }
        if (aos_pad_held(&a->pad, AOS_PAD_UP)) t = 1;
        if (aos_pad_held(&a->pad, AOS_PAD_DOWN)) t = -1;
        if (aos_pad_held(&a->pad, AOS_PAD_LEFT)) s = 1;
        if (aos_pad_held(&a->pad, AOS_PAD_RIGHT)) s = -1;
        a->in_thr = t;
        a->in_steer = s;
        a->mv_on = t != 0 || s != 0;
        float rx = 0, ry = 0;
        bool st = right_stick(&rx, &ry) && rx * rx + ry * ry > 0.35f * 0.35f;
        a->in_aim = st;
        if (st) {
            a->in_ax = rx;
            a->in_ay = ry;
        }
        if (aos_pad_held(&a->pad, AOS_PAD_A)) a->in_fire = true;
        if (aos_pad_held(&a->pad, AOS_PAD_L)) a->in_turn = 2.4f;
        if (aos_pad_held(&a->pad, AOS_PAD_R)) a->in_turn = -2.4f;
        if (aos_pad_pressed(&a->pad, AOS_PAD_B)) button(a, RH_BTN_VIEW);
        if (aos_pad_pressed(&a->pad, AOS_PAD_START)) button(a, RH_BTN_PAUSE);
    }
    /* a keyboard: WASD drives, the arrows aim and fire, space fires ahead,
     * C the camera, P pauses */
    uint8_t k[8], mods = 0;
    int n = aos_hal_usb_kbd_held(k, 8, &mods);
    if (n > 0 || a->nkeys_prev > 0) {
        float t = 0, s = 0, ax = 0, ay = 0;
        if (key_in(k, n, 0x1A)) t = 1;
        if (key_in(k, n, 0x16)) t = -1;
        if (key_in(k, n, 0x04)) s = 1;
        if (key_in(k, n, 0x07)) s = -1;
        if (key_in(k, n, 0x52)) ay = 1;
        if (key_in(k, n, 0x51)) ay = -1;
        if (key_in(k, n, 0x50)) ax = -1;
        if (key_in(k, n, 0x4F)) ax = 1;
        if (!a->pad.connected) {
            a->in_thr = t;
            a->in_steer = s;
            a->mv_on = t != 0 || s != 0;
            a->in_aim = ax != 0 || ay != 0;
            if (a->in_aim) {
                a->in_ax = ax;
                a->in_ay = ay;
            }
        }
        if (key_in(k, n, 0x2C)) a->in_fire = true;
        if (key_in(k, n, 0x13) && !key_in(a->keys_prev, a->nkeys_prev, 0x13)) button(a, RH_BTN_PAUSE);
        if (key_in(k, n, 0x06) && !key_in(a->keys_prev, a->nkeys_prev, 0x06)) button(a, RH_BTN_VIEW);
        memcpy(a->keys_prev, k, sizeof k);
        a->nkeys_prev = n;
    }
}

/* --------------------------------------------------------------------------
 * The clock
 * -------------------------------------------------------------------------- */

static void sounds(app_t *a)
{
    uint32_t ev = __atomic_exchange_n(&a->events, 0, __ATOMIC_ACQ_REL);
    static const struct {
        uint32_t ev;
        int cue;
    } MAP[] = {
        { RG_EV_FIRE, RX_FIRE }, { RG_EV_ZAP, RX_ZAP }, { RG_EV_HIT, RX_HIT }, { RG_EV_HURT, RX_HURT },
        { RG_EV_BLAST, RX_BLAST }, { RG_EV_BIG_BLAST, RX_BIG_BLAST }, { RG_EV_ROCKET, RX_ROCKET },
        { RG_EV_SHIELD, RX_SHIELD }, { RG_EV_PICK, RX_PICK }, { RG_EV_POINT, RX_POINT }, { RG_EV_RESCUE, RX_RESCUE },
        { RG_EV_REPAIR, RX_REPAIR }, { RG_EV_COUNT, RX_COUNT }, { RG_EV_GO, RX_GO }, { RG_EV_WIN, RX_WIN },
        { RG_EV_LOST, RX_LOST }, { RG_EV_WAVE, RX_WAVE }, { RG_EV_BOSS, RX_BOSS }, { RG_EV_LAND, RX_LAND },
        { RG_EV_BASE, RX_BASE }, { RG_EV_HOT, RX_HOT },
    };
    for (size_t i = 0; i < sizeof MAP / sizeof MAP[0]; i++)
        if (ev & MAP[i].ev) rvx_cue(MAP[i].cue);
    const rg_rover_t *r = &a->game.r;
    bool on = a->state == RA_DRIVE && a->driving && !r->wrecked;
    float thr = a->in_thr < 0 ? -a->in_thr : a->in_thr;
    rvx_set(r->v, thr, r->air, a->world.kind == RW_BRASA || a->world.kind == RW_ESCARCHA ? 0.8f : 0.4f, on);
}

static void results(app_t *a, float dt)
{
    rg_game_t *g = &a->game;
    if (a->state != RA_DRIVE || !a->driving || g->state != RG_ST_DONE || a->result_up || a->mission < 0) return;
    a->done_t += dt;
    if (a->done_t < RESULT_AFTER) return;
    a->result_up = true;
    int m = a->mission;
    a->result_won = g->won;
    a->result_stars = g->won ? g->stars : 0;
    a->result_time = g->final_t;
    a->result_record = false;
    a->result_credits = g->credits;
    a->save.credits += g->credits;
    if (m >= 0 && m < RG_MISSIONS && g->won) {
        uint32_t ms = (uint32_t)(g->final_t * 1000.0f);
        if (!a->save.best_ms[m] || ms < a->save.best_ms[m]) {
            a->result_record = a->save.best_ms[m] != 0;
            a->save.best_ms[m] = ms;
        }
        if (g->stars > a->save.stars[m]) a->save.stars[m] = (uint8_t)g->stars;
    }
    rvg_store(&a->save);
    aos_hal_log("rover", "mission %d %s (%d) in %d.%d s, %d stars, %d credits%s, %d destroyed", m,
                g->won ? "done" : "lost", g->fail, (int)g->final_t, (int)(g->final_t * 10.0f) % 10, a->result_stars,
                a->result_credits, a->result_record ? ", a record" : "", g->kills);
    a->state = RA_RESULT;
    a->paused = true;
    __atomic_store_n(&a->still_req, 1, __ATOMIC_RELEASE);
    rvn_show(a, RN_RESULT);
}

/* the free drive: the base's panel when the rover stops on it; the credits
 * found go to the purse */
static void base_check(app_t *a)
{
    if (a->state != RA_DRIVE || !a->at_base) return;
    a->at_base = false;
    a->save.credits += a->game.credits;
    a->game.credits = 0;
    rvg_store(&a->save);
    a->state = RA_BASE;
    a->paused = true;
    __atomic_store_n(&a->still_req, 1, __ATOMIC_RELEASE);
    rvn_show(a, RN_BASE);
}

static void frame_cb(lv_timer_t *t)
{
    app_t *a = (app_t *)lv_timer_get_user_data(t);
    if (a->closing) return;
    static uint32_t last;
    uint32_t now = lv_tick_get();
    float dt = last ? (float)(now - last) / 1000.0f : 0.008f;
    last = now;
    if (dt > 0.1f) dt = 0.1f;
    uint32_t over = aos_ui_overlay() & ~(uint32_t)AOS_UI_OVER_TOAST;
    const uint32_t PAUSING = AOS_UI_OVER_PANEL | AOS_UI_OVER_SWITCHER | AOS_UI_OVER_GESTURE | AOS_UI_OVER_LOCK |
                             AOS_UI_OVER_NOT_FRONT;
    a->hold = over != 0;
    if (over) {
        if ((over & PAUSING) && a->state == RA_DRIVE && a->driving) rva_pause(a);
        rvx_set(0, 0, false, 0, false);
        return;
    }
    aos_pad_update(&a->pad, now);
    if (a->boot_press) {
        a->boot_press = false;
        if (a->state == RA_DRIVE) rva_pause(a);
        else if (a->state == RA_PAUSE) rva_resume(a);
    }
    bool loading = a->gen_req >= 0 || !a->world_ok;
    if (loading) {
        load_show(a, true);
        load_update(a);
    } else if (a->load_box) {
        load_show(a, false);
        a->perf_t0 = 0;
    }
    if (a->state == RA_DRIVE) {
        if (!a->dev_bench) {
            hands(a);
            results(a, dt);
            base_check(a);
        }
        if (__atomic_exchange_n(&a->bench_done, false, __ATOMIC_ACQ_REL)) {
            aos_hal_log("rover", "bench done");
            rva_to_menu(a);
        }
    } else {
        rvn_pad(a);
    }
    if (!a->hints_seen && a->drive_t > 5.0f) {
        a->hints_seen = true;
        aos_hal_pref_set_i32("ex_hints", 1);
    }
    sounds(a);
    if (!loading) present(a);
    if (a->state == RA_DRIVE && a->driving && !loading && !a->dev_bench) perf_log(a);
}

/* --------------------------------------------------------------------------
 * Life cycle
 * -------------------------------------------------------------------------- */

static void free_all(app_t *a)
{
    for (int i = 0; i < RA_NF; i++) {
        rv_free(a->fr_mem[i]);
        a->fr_mem[i] = a->fr[i] = NULL;
    }
    rv_free(a->cv_buf);
    a->cv_buf = NULL;
    rvt_free(&a->text);
    rvm_list_free(&a->tris);
    rvm_cache_free();
    rvw_free(&a->world);
    rvw_clouds_free();
    rvr_free();
}

static bool app_back(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a) return false;
    switch (a->state) {
    case RA_DRIVE: rva_pause(a); return true;
    case RA_PAUSE:
        if (a->screen == RN_HELP) rvn_show(a, RN_PAUSE);
        else rva_resume(a);
        return true;
    case RA_BASE: rva_leave_base(a); return true;
    case RA_RESULT: rva_to_menu(a); return true;
    default:
        if (a->screen != RN_MAIN) {
            rvn_show(a, RN_MAIN);
            return true;
        }
        return false;
    }
}

static bool app_button(aos_app_t *self, void *inst, int action)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a || (a->state != RA_DRIVE && a->state != RA_PAUSE)) return false;
    if (action == AOS_BUTTON_CLICK) a->boot_press = true;
    return action == AOS_BUTTON_CLICK || action == AOS_BUTTON_PRESS;
}

static void *rover_create(aos_app_t *self, lv_obj_t *root)
{
    app_t *a = (app_t *)rv_calloc(sizeof(app_t));
    if (!a) return NULL;
    a->self = self;
    a->root = root;
    a->SW = lv_obj_get_width(root);
    a->SH = lv_obj_get_height(root);
    if (a->SW < a->SH) {
        int t = a->SW;
        a->SW = a->SH;
        a->SH = t;
    }
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    rvw_probe = psram_free_kb;
    bool ok = rvw_alloc(&a->world) && rvr_init(RA_MAXW, RA_MAXH) && rvm_list_alloc(&a->tris);
    for (int i = 0; i < RA_NF && ok; i++) {
        /* 64-byte aligned: the PPA reads them by DMA */
        a->fr_mem[i] = (uint16_t *)rv_malloc((size_t)RA_MAXW * RA_MAXH * 2 + 64);
        if (!a->fr_mem[i]) ok = false;
        else a->fr[i] = (uint16_t *)(((uintptr_t)a->fr_mem[i] + 63) & ~(uintptr_t)63);
    }
    if (!ok) {
        aos_hal_log("rover", "out of memory (psram free %u KB)", (unsigned)(hp / 1024));
        free_all(a);
        rv_free(a);
        return NULL;
    }
    a->shown = -1;
    a->ppa = -1;
    a->gen_req = -1;
    a->mission = -1;
    a->state = RA_MENU;
    a->screen = RN_NONE;
    cfg_load(a);
    rvg_load(&a->save);
    rvg_set_looks(a->save.sel);
    rvx_enable(a->cfg.sound);
    dev_read(a);
#ifdef AOS_SIM_BUILTIN
    /* development: RV_STARS=n the first n missions with three stars,
     * RV_CREDITS=n, RV_UP=n every upgrade at level n (none kept) */
    if (getenv("RV_STARS"))
        for (int m = 0; m < RG_MISSIONS && m < atoi(getenv("RV_STARS")); m++) {
            a->save.stars[m] = 3;
            a->save.best_ms[m] = 90000u + (uint32_t)m * 17300u % 90000u;
        }
    if (getenv("RV_CREDITS")) a->save.credits = atoi(getenv("RV_CREDITS"));
    if (getenv("RV_UP"))
        for (int u = 0; u < RU_UPS; u++) a->save.up[u] = (uint8_t)(atoi(getenv("RV_UP")) % 4);
    if (getenv("RV_VIEW")) a->view = atoi(getenv("RV_VIEW")) & 1;
#endif
    lv_obj_set_style_bg_color(root, lv_color_hex(0x0A0814), 0);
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
    rva_quality(a, a->cfg.quality);
    a->worker_ok = aos_hal_worker_start_on("rover", worker_fn, a, 12 * 1024, 0, 3);
    if (!a->worker_ok) {
        aos_hal_log("rover", "no worker");
        lv_obj_clean(root);
        free_all(a);
        rv_free(a);
        return NULL;
    }
    int first = RW_OXIDO;
#ifdef AOS_SIM_BUILTIN
    /* development: RV_WORLD=0..4 the planet the menus open on */
    if (getenv("RV_WORLD")) first = atoi(getenv("RV_WORLD")) % RW_WORLDS;
#endif
    a->menu_world = first;
    a->free_world = first;
    ask_world(a, first);
    __atomic_store_n(&a->still_req, 1, __ATOMIC_RELEASE);
    rvn_show(a, RN_MAIN);
    a->timer = lv_timer_create(frame_cb, TICK_MS, a);
    rvx_open();
    aos_hal_display_refresh_request(60);
    aos_hal_log("rover", "ready %dx%d, frames %dx%d | psram free before %u KB, held %u KB, %d stars, %d credits", a->SW,
                a->SH, a->W, a->H, (unsigned)(hp / 1024), (unsigned)(rv_mem_used() / 1024),
                rvg_total_stars(&a->save), (int)a->save.credits);
    if (a->dev_bench) rva_start_mission(a, 0);
#ifdef AOS_SIM_BUILTIN
    /* development: RV_MISSION=0..24 straight into it, RV_FREE=planet,
     * RV_SCREEN=n a menu screen (RN_*), RV_SHOWCASE=1 the lineup alone */
    if (getenv("RV_MISSION")) rva_start_mission(a, atoi(getenv("RV_MISSION")) % RG_MISSIONS);
    else if (getenv("RV_FREE")) rva_start_free(a, atoi(getenv("RV_FREE")) % RW_WORLDS);
    else if (getenv("RV_SCREEN")) rvn_show(a, atoi(getenv("RV_SCREEN")));
    else if (a->showcase) rvn_close(a);
    if (getenv("RV_TAB")) {
        a->garage_tab = atoi(getenv("RV_TAB")) % 3;
        if (a->screen == RN_GARAGE) rvn_show(a, RN_GARAGE);
    }
#endif
    return a;
}

static void rover_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a) return;
    a->closing = true;
    if (a->worker_ok) aos_hal_worker_stop();
    if (a->timer) lv_timer_delete(a->timer);
    rvx_close();
    aos_hal_display_refresh_request(0);
    if (a->root) lv_obj_clean(a->root);
    aos_hal_log("rover", "closing | peak %u KB", (unsigned)(rv_mem_peak() / 1024));
    free_all(a);
    rv_free(a);
}

static void rover_show(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (a) a->perf_t0 = 0;
    rvx_open();
    aos_hal_display_refresh_request(60);
}

static void rover_hide(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (a && a->state == RA_DRIVE && a->driving) rva_pause(a);
    rvx_close();
    aos_hal_display_refresh_request(0);
}

/* The launcher icon: an orange rover with a turret, under a ringed planet.
 * The name is Explorador; the folder and the id stay "rover" (as Corsario's
 * stay "piratas"). */
static const uint8_t RV_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER,  16, -26, 30, 30, AIC_CIRCLE, AIC_C_LIT(0xE8C090), 255),
    AIC_RECT(AIC_CENTER,  16, -26, 52, 6,  3,          AIC_C_LIT(0xF4E4D0), 200),
    AIC_RECT(AIC_CENTER,   0,  12, 66, 18, 5,          AIC_C_LIT(0xE8A030), 255),
    AIC_RECT(AIC_CENTER, -10,   0, 22, 10, 3,          AIC_C_LIT(0x5C5E66), 255),
    AIC_RECT(AIC_CENTER,   8,  -3, 30, 5,  2,          AIC_C_LIT(0x26282C), 255),
    AIC_RECT(AIC_CENTER, -20,  24, 18, 18, AIC_CIRCLE, AIC_C_LIT(0x1C1C20), 255),
    AIC_RECT(AIC_CENTER,  20,  24, 18, 18, AIC_CIRCLE, AIC_C_LIT(0x1C1C20), 255),
    AIC_END
};

static bool rover_init(aos_app_t *app)
{
    app->desc.id       = "demo.rover";
    app->desc.name     = "Explorador";
    app->desc.icon     = LV_SYMBOL_PLAY;
    app->desc.icon_vec = AOS_ICON_NONE;
    aos_icon_set_ops(app, RV_ICON, sizeof RV_ICON);
    app->desc.color_a  = 0x3A2A6E;
    app->desc.color_b  = 0xE87A40;
    app->desc.order    = 168;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN | AOS_APP_FLAG_LANDSCAPE |
                         AOS_APP_FLAG_LONG_DRAG;

    app->create  = rover_create;
    app->destroy = rover_destroy;
    app->show    = rover_show;
    app->hide    = rover_hide;
    app->back    = app_back;
    app->button  = app_button;
    return true;
}

AOS_APP_ENTRY(rover_init);
