/*
 * CORSARIO - a pirate ship among islands drawn live in 3D (see pr_app.h for
 * the map of the files).
 *
 * Missions in five worlds made from seeds (buoys, smuggling, races, attacks)
 * and a free voyage with ports to put in at; records, stars, gold and the
 * shipyard. Lying down only.
 *
 * Threads, as in Planeo. The worker (core 0) makes the worlds and sails:
 * it steps the ships and the mission, draws the frame small (426 x 240 at
 * the normal quality) with both cores (prr_frame splits every pass) and
 * leaves it in one of three slots. LVGL's timer, every 8 ms, reads the
 * fingers, the gamepad and the keyboard, hands the sound its cues and
 * values (a thread of the system's pulls the samples, pr_snd.c), and puts
 * the newest finished frame on the panel: the PPA scales it up into the panel's
 * free buffer, which is then flipped to, while the worker already draws the
 * next. The menus are LVGL panels over a still frame scaled into a canvas;
 * where there is no panel to flip (the simulator) the voyage goes through
 * the canvas too.
 *
 * The log says every 5 s what a frame costs (on the board: /api/log).
 */
#include "pr_app.h"
#include "aos_icon_ops.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TICK_MS      8
#define FRAME_MIN_US 16000
#define PERF_MS      5000
#define RESULT_AFTER 2.6f
#define VIEW_RANGE   900.0f         /* ships farther than this are not drawn */

/* The frame's sizes, Planeo's: each scales by a whole number of sixteenths
 * into the 1280 x 720 screen */
static const int RES[PA_QUALITIES][2] = { { 320, 180 }, { 426, 240 }, { 640, 360 } };

uint32_t prr_now_us(void)
{
    return (uint32_t)aos_hal_uptime_us();
}

static const char *const WORLD_LOG[PW_WORLDS] = { "caribe", "volcan", "niebla", "tormenta", "hielo" };

/* --------------------------------------------------------------------------
 * The worker
 * -------------------------------------------------------------------------- */

static void make_world(app_t *a, int req)
{
    uint32_t t0 = prr_now_us();
    a->progress = 0;
    bool ok = prw_generate(&a->world, req, 7u + (uint32_t)req * 101u, aos_hal_worker_split, &a->progress);
    prs_setup(&a->sea, &a->world);
    prb_fog(a->world.fog, a->world.fog_near, a->world.fog_far);
    uint32_t ms = (prr_now_us() - t0) / 1000;
    aos_hal_log("piratas", "world %s made in %u ms (heights %u, ports+trees+shadows %u, colours %u, levels %u), "
                "%d ports, highest %d m | psram held %u KB",
                WORLD_LOG[req % PW_WORLDS], (unsigned)ms, (unsigned)a->world.gen_ms[0], (unsigned)a->world.gen_ms[1],
                (unsigned)a->world.gen_ms[2], (unsigned)a->world.gen_ms[3], a->world.nport, (int)a->world.hmax,
                (unsigned)(pr_mem_used() / 1024));
    a->wkind = req;
    if (!a->sailing) {
        int up[PG_UPS];
        for (int i = 0; i < PG_UPS; i++) up[i] = a->save.up[i];
        prm_start(&a->game, &a->world, &a->sea, -1, up);
    }
    int expect = req;
    if (__atomic_compare_exchange_n(&a->gen_req, &expect, -1, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) a->world_ok = ok;
}

static int free_slot(app_t *a)
{
    for (int i = 0; i < PA_NF; i++)
        if (__atomic_load_n(&a->fst[i], __ATOMIC_ACQUIRE) == F_FREE) return i;
    return -1;
}

static void over_fn(void *arg, uint16_t *out, int W, int H, int y0, int y1)
{
    app_t *a = (app_t *)arg;
    prf_draw_water(&a->fx, out, W, H, y0, y1);
    for (int i = 0; i < a->nord; i++) prb_draw(&a->draw[a->order[i]], out, W, H, y0, y1);
    prf_draw_air(&a->fx, out, W, H, y0, y1);
    /* the instruments in this band too: they were 6 ms on one core after
     * everything else (on the board, 2026-12-04) */
    if (a->hud_on) prh_draw(&a->lay, &a->hs, &a->text, out, y0, y1);
}

/* the marks of the mission: where they are, and the next one */
static bool next_mark(const pg_game_t *g, float *x, float *y, uint16_t *col)
{
    switch (g->kind) {
    case PG_BUOYS:
    case PG_RACE:
        if (g->next >= g->npt) return false;
        *x = g->pt[g->next].x;
        *y = g->pt[g->next].y;
        *col = prr_565(0xFFB43C);
        return true;
    case PG_SMUGGLE:
        if (g->next >= 2) return false;
        *x = g->pt[g->next].x;
        *y = g->pt[g->next].y;
        *col = g->next == 0 ? prr_565(0x6CFF8A) : prr_565(0xFF8A3C);
        return true;
    case PG_ATTACK: {
        /* the nearest of the convoy */
        float bd = 1e18f;
        bool any = false;
        for (int i = 1; i < PG_SHIPS; i++) {
            const pg_ship_t *s = &g->s[i];
            if (!s->on || s->role != PG_CONVOY || s->b.sunk) continue;
            float dx = prw_d(s->b.x - g->s[0].b.x), dy = prw_d(s->b.y - g->s[0].b.y);
            if (dx * dx + dy * dy < bd) {
                bd = dx * dx + dy * dy;
                *x = s->b.x;
                *y = s->b.y;
                any = true;
            }
        }
        *col = prr_565(0xFF5A4A);
        return any;
    }
    default: return false;
    }
}

static void marks(app_t *a, const pr_proj_t *pr)
{
    const pg_game_t *g = &a->game;
    const pw_world_t *w = &a->world;
    float wl = w->water;
    if (g->kind == PG_BUOYS || g->kind == PG_RACE) {
        for (int i = g->next; i < g->npt && i < g->next + 3; i++) {
            float x = g->pt[i].x, y = g->pt[i].y;
            float z = wl + prs_height(&a->sea, x, y, a->t);
            bool nx = i == g->next;
            float ball[3] = { x, y, z + 0.9f };
            prf_disc(&a->fx, pr, ball, 1.3f, nx ? prr_565(0xE8402E) : prr_565(0xE8E0D0), 32, false, 1.5f);
            prf_beam(&a->fx, pr, x, y, z, z + (nx ? 40.0f : 16.0f), nx ? 0.9f : 0.5f,
                     nx ? prr_565(0xFFB43C) : 0xFFFF, nx ? 16 : 7);
            if (nx) prf_ring(&a->fx, pr, x, y, z + 0.1f, PG_BUOY_R - 2.0f, 1.0f, prr_565(0xFFB43C), 10);
        }
    } else if (g->kind == PG_SMUGGLE && g->next < 2) {
        for (int i = g->next; i < 2; i++) {
            float x = g->pt[i].x, y = g->pt[i].y;
            float z = wl + prs_height(&a->sea, x, y, a->t);
            uint16_t c = i == 0 ? prr_565(0x6CFF8A) : prr_565(0xFF8A3C);
            prf_beam(&a->fx, pr, x, y, z, z + 45.0f, 1.1f, c, i == g->next ? 16 : 6);
            if (i == g->next && i == 0) prf_ring(&a->fx, pr, x, y, z + 0.1f, 28.0f, 1.5f, c, 10);
        }
    }
}

static const uint32_t PAINT_GHOST = 0x2E3432;

/* The frame's triangles: the ships, their wakes, the marks and the effects.
 * prr_frame runs it on one core while the other starts the sea. */
typedef struct {
    app_t           *a;
    const pr_cam_t  *cam;
    const pr_proj_t *pr;
    bool             menu;
    uint32_t         us_ships, us_fx;
} make_t;

static void make_over(void *arg)
{
    make_t *m = (make_t *)arg;
    app_t *a = m->a;
    const pr_cam_t *cam = m->cam;
    const pr_proj_t *pr = m->pr;
    bool menu = m->menu;
    pg_game_t *g = &a->game;
    pw_world_t *w = &a->world;
    pv_boat_t *pb = &g->s[0].b;
    uint32_t t0 = prr_now_us();
    /* the ships, far first */
    a->nord = 0;
    float dep[PG_SHIPS];
    for (int i = 0; i < PG_SHIPS; i++) {
        pg_ship_t *s = &g->s[i];
        a->draw[i].on = false;
        if (!s->on) continue;
        float dx = prw_d(s->b.x - cam->x), dy = prw_d(s->b.y - cam->y);
        if (dx * dx + dy * dy > VIEW_RANGE * VIEW_RANGE) continue;
        if (i == 0 && pb->view == PV_DECK && !menu) {
            /* the deck's camera stands on her: she is drawn, cut at the eye */
        }
        pb_pose_t ps;
        memset(&ps, 0, sizeof ps);
        prv_pose(&s->b, &ps, a->t, w->water);
        ps.hull = s->hull;
        ps.paint = s->paint;
        ps.sail = s->sail;
        ps.guns = s->guns;
        ps.lanterns = w->night || w->kind == PW_TORMENTA;
        ps.ghost = s->ghost;
        if (s->ghost) ps.paint = PAINT_GHOST;
        prb_prepare(&a->draw[i], &ps, pr, w->sun, w->sky_hor, w->night);
        if (!a->draw[i].on) continue;
        dep[i] = a->draw[i].depth;
        int k = a->nord++;
        while (k > 0 && dep[a->order[k - 1]] < dep[i]) {
            a->order[k] = a->order[k - 1];
            k--;
        }
        a->order[k] = i;
    }
    /* the effects */
    uint16_t foam = prr_565(w->foam);
    if (w->night) foam = prr_blend(foam, 0, 10);
    uint32_t tp = prr_now_us();
    prf_begin(&a->fx);
    for (int i = 0; i < PG_SHIPS; i++) {
        pg_ship_t *s = &g->s[i];
        if (!s->on) continue;
        float dx = prw_d(s->b.x - cam->x), dy = prw_d(s->b.y - cam->y);
        if (dx * dx + dy * dy > 500.0f * 500.0f) continue;
        prf_wake(&a->fx, pr, &a->sea, w->water, &s->trail, a->t, foam);
        if (!s->b.sunk)
            prf_hull_foam(&a->fx, pr, &a->sea, w->water, s->b.x, s->b.y, s->b.yaw, s->b.len, s->b.beam, s->b.v, a->t, foam);
    }
    if (!menu) marks(a, pr);
    prf_end_water(&a->fx);
    prf_parts(&a->fx, pr, &g->parts, w->night);
    for (int i = 0; i < PG_BALLS; i++)
        if (g->ball[i].on && g->ball[i].life >= 0) prf_disc(&a->fx, pr, g->ball[i].p, 0.22f, 0x10A2, 32, false, 1.0f);
    if (w->night || w->kind == PW_TORMENTA) {
        /* the lanterns' glow, and the lighthouses' */
        for (int i = 0; i < PG_SHIPS; i++) {
            const pg_ship_t *s = &g->s[i];
            if (!s->on || s->b.sunk || !a->draw[i].on) continue;
            float lt[2][3];
            prb_lanterns(s->b.cls, lt);
            for (int k = 0; k < 2; k++) {
                float q[3];
                for (int c = 0; c < 3; c++) q[c] = s->b.f[c] * lt[k][0] + s->b.r[c] * lt[k][1] + s->b.u[c] * lt[k][2];
                q[0] += s->b.x;
                q[1] += s->b.y;
                q[2] += w->water + s->b.z;
                prf_disc(&a->fx, pr, q, 1.4f, prr_565(0xFFD070), 14, true, 1.5f);
            }
        }
        for (int i = 0; i < w->nport; i++) {
            float q[3] = { w->port[i].lx, w->port[i].ly, prw_height(w, w->port[i].lx, w->port[i].ly) + 0.5f };
            float pulse = 0.6f + 0.4f * sinf(a->t * 2.0f + (float)i);
            prf_disc(&a->fx, pr, q, 7.0f, prr_565(0xFFE6A0), (int)(18.0f * pulse), true, 2.0f);
        }
    }
    if (w->rain && !menu) prf_rain(&a->fx, a->t, prr_565(0xC8D2DC));
    prf_finish(&a->fx);
    m->us_ships = tp - t0;
    m->us_fx = prr_now_us() - tp;
}

/* A frame of the voyage. still: for the menus and the pause (no
 * instruments; in the menus a view from beside the ship) */
static void render(app_t *a, int slot, float dt, bool still)
{
    uint32_t t0 = prr_now_us();
    int W = a->W, H = a->H;
    pg_game_t *g = &a->game;
    pw_world_t *w = &a->world;
    pv_boat_t *pb = &g->s[0].b;
    pr_cam_t cam;
    bool menu = still && !a->sailing;
    if (menu) {
        /* off the bow, a little to the side, looking back along her */
        float ex = pb->x + cosf(pb->yaw) * 46.0f + sinf(pb->yaw) * 44.0f;
        float ey = pb->y + sinf(pb->yaw) * 46.0f - cosf(pb->yaw) * 44.0f;
        float ez = w->water + 6.0f;
        float dx = prw_d(pb->x - ex), dy = prw_d(pb->y - ey);
        cam.x = prw_wrap(ex);
        cam.y = prw_wrap(ey);
        cam.z = ez;
        /* the ship on the right, the menu's panel on the left */
        cam.yaw = atan2f(dy, dx) + 0.42f;
        cam.pitch = 0.12f;
        cam.tanfov = 0.8f;
        cam.time = a->t;
        cam.flash = 0;
    } else {
        prv_camera(pb, w, still ? 0 : dt, a->t, &cam);
        cam.flash = g->flash;
    }
    pr_proj_t pr;
    prr_setup(&cam, W, H, &pr);
    /* the instruments' state; they are drawn in the bands over the world */
    a->hud_on = !still;
    uint32_t th0 = prr_now_us();
    if (!still) {
        if (a->lay.W != W || a->lay.H != H) prh_layout(&a->lay, W, H);
        prh_state_t *s = &a->hs;
        pg_ship_t *ps = &g->s[0];
        s->speed_kn = (pb->v > 0 ? pb->v : 0) * 1.944f;
        s->hp = pb->hp / pb->hp_max;
        s->sail = pb->in_sail;
        s->sail_now = pb->sail;
        s->rud = pb->rud;
        s->rud_on = a->rud_on;
        s->rud_bx = a->rud_bx * (float)W / (float)a->SW;
        for (int k = 0; k < 2; k++) {
            float r = ps->reload[k] / ps->reload_s;
            s->reload[k] = r < 0 ? 0 : r > 1 ? 1 : r;
        }
        s->eff = pb->eff;
        s->awa = pb->awa;
        s->yaw = pb->yaw;
        s->x = pb->x;
        s->y = pb->y;
        s->world = w;
        s->pressed = a->btn_held;
        s->kind = g->kind;
        s->next = g->next;
        s->npt = g->npt;
        s->done = g->state == PG_ST_DONE;
        s->clock = s->done ? g->final_t : g->t;
        s->limit = g->limit;
        s->carrying = g->carrying;
        s->place = g->place;
        s->sunk = g->sunk;
        s->targets = g->targets;
        s->banner = g->banner;
        s->banner_t = g->banner_t;
        s->irons = pb->eff <= 0 && pb->sail > 0.2f && !pb->sunk && g->state != PG_ST_COUNT;
        s->fps10 = a->cfg.fps ? a->fps10 : 0;
        s->res_w = W;
        s->res_h = H;
        /* the chart's dots */
        s->ndot = 0;
        for (int i = 0; i < w->nport && s->ndot < PH_DOTS; i++) {
            prh_dot_t *d = &s->dot[s->ndot++];
            d->dx = prw_d(w->port[i].x - pb->x);
            d->dy = prw_d(w->port[i].y - pb->y);
            d->col = prr_565(0xFFA040);
            d->big = g->kind == PG_FREE;
        }
        for (int i = 1; i < PG_SHIPS && s->ndot < PH_DOTS; i++) {
            const pg_ship_t *o = &g->s[i];
            if (!o->on || o->b.sunk) continue;
            prh_dot_t *d = &s->dot[s->ndot++];
            d->dx = prw_d(o->b.x - pb->x);
            d->dy = prw_d(o->b.y - pb->y);
            d->col = o->hostile ? prr_565(0xFF4A3A) : o->role == PG_RIVAL ? prr_565(0x7CFF8C) : 0xFFFF;
            d->big = o->role == PG_CONVOY;
        }
        float mx, my;
        uint16_t mc;
        s->target = next_mark(g, &mx, &my, &mc) && g->state != PG_ST_DONE;
        if (s->target && s->ndot < PH_DOTS) {
            prh_dot_t *d = &s->dot[s->ndot++];
            d->dx = prw_d(mx - pb->x);
            d->dy = prw_d(my - pb->y);
            d->col = mc;
            d->big = 1;
        }
        if (s->target) {
            float dx = prw_d(mx - pb->x), dy = prw_d(my - pb->y);
            s->tdist = sqrtf(dx * dx + dy * dy);
            float z = w->water + 8.0f;
            float sx, sy;
            s->target_on = prr_project(&pr, mx, my, z, &sx, &sy, NULL) && sx > 0 && sx < (float)W && sy > 0 && sy < (float)H;
            s->tx = sx;
            s->ty = sy;
            float cx = prw_d(mx - cam.x), cy = prw_d(my - cam.y);
            float lat = cx * pr.rx + cy * pr.ry, fwd = cx * pr.fx + cy * pr.fy;
            float l = sqrtf(lat * lat + fwd * fwd);
            s->tdx = l > 0 ? lat / l : 0;
            s->tdy = l > 0 ? (fwd > 0 ? -fabsf(fwd) / l * 0.3f : -fwd / l) : 0;
            float n = sqrtf(s->tdx * s->tdx + s->tdy * s->tdy);
            if (n > 0) {
                s->tdx /= n;
                s->tdy /= n;
            }
        }
    }
    uint32_t th1 = prr_now_us();
    pr_prof_t prof;
    uint16_t *out = a->fr[slot];
    make_t mk = { a, &cam, &pr, menu, 0, 0 };
    prr_frame(w, &a->sea, &cam, &pr, out, make_over, &mk, over_fn, a, &prof);
    a->prof = prof;
    uint32_t t2 = prr_now_us();
    a->fw[slot] = W;
    a->fh[slot] = H;
    a->fstill[slot] = still;
    a->fseq[slot] = ++a->seq;
    __atomic_store_n(&a->fst[slot], F_READY, __ATOMIC_RELEASE);
    if (!still) {
        a->perf_frames++;
        a->perf_frame_us += t2 - t0;
        a->perf_ships_us += mk.us_ships;
        a->perf_fx_us += mk.us_fx;
        a->perf_pre_us += prof.us_pre;
        a->perf_ground_us += prof.us_ground;
        a->perf_over_us += prof.us_over;
        a->perf_hud_us += th1 - th0;
        a->perf_samples += prof.samples;
        a->perf_lines += prof.lines;
    }
}

/* development: a helmsman for the player, to measure without hands */
static void autopilot(app_t *a, float dt)
{
    pg_game_t *g = &a->game;
    pv_boat_t *b = &g->s[0].b;
    float mx, my;
    uint16_t mc;
    if (!next_mark(g, &mx, &my, &mc)) {
        float h = prv_wrap(b->wind_dir + 1.8f + 0.5f * sinf(a->t * 0.03f));
        mx = b->x + cosf(h) * 300.0f;
        my = b->y + sinf(h) * 300.0f;
    }
#ifdef AOS_SIM_BUILTIN
    /* PI_PORT=n: in a free voyage, into port n, slowly at the end */
    bool to_port = false;
    if (g->kind == PG_FREE && getenv("PI_PORT") && a->world.nport) {
        const pw_port_t *pt = &a->world.port[atoi(getenv("PI_PORT")) % a->world.nport];
        mx = pt->x;
        my = pt->y;
        to_port = true;
    }
#endif
    /* a fight: to the beam of the nearest enemy within 260 m */
    float best = 260.0f * 260.0f;
    for (int i = 1; i < PG_SHIPS; i++) {
        const pg_ship_t *o = &g->s[i];
        if (!o->on || o->b.sunk || !(o->hostile || o->role == PG_CONVOY)) continue;
        float dx = prw_d(o->b.x - b->x), dy = prw_d(o->b.y - b->y);
        if (dx * dx + dy * dy > best) continue;
        best = dx * dx + dy * dy;
        float side = -dx * o->b.r[0] - dy * o->b.r[1] >= 0 ? 1.0f : -1.0f;
        mx = o->b.x + o->b.r[0] * side * 70.0f + cosf(o->b.yaw) * 20.0f;
        my = o->b.y + o->b.r[1] * side * 70.0f + sinf(o->b.yaw) * 20.0f;
    }
    prm_steer(&g->s[0], &a->world, mx, my, dt);
    b->in_sail = 1.0f;
#ifdef AOS_SIM_BUILTIN
    if (to_port) {
        float dx = prw_d(mx - b->x), dy = prw_d(my - b->y);
        if (dx * dx + dy * dy < 120.0f * 120.0f) b->in_sail = 0.15f;
    }
#endif
    /* the cove of a smuggling run is taken slowly */
    if (g->kind == PG_SMUGGLE && !g->carrying && next_mark(g, &mx, &my, &mc)) {
        float dx = prw_d(mx - b->x), dy = prw_d(my - b->y);
        if (dx * dx + dy * dy < 90.0f * 90.0f) b->in_sail = 0.25f;
    }
    /* and a broadside at whatever is abeam */
    if (g->lean != 0) prm_fire(g, 0, g->lean > 0 ? 1 : 0, &a->sea, &a->world);
}

static void step(app_t *a, float dt)
{
    pg_game_t *g = &a->game;
    pv_boat_t *pb = &g->s[0].b;
    pb->in_rud = a->in_rud;
    pb->in_sail = a->in_sail;
    for (int k = 0; k < 2; k++) {
        int n = a->fire_n[k];
        if (n != a->fire_seen[k]) {
            a->fire_seen[k] = n;
            prm_fire(g, 0, k, &a->sea, &a->world);
        }
    }
    if (a->dev_auto && g->state == PG_ST_SAIL) autopilot(a, dt);
    int vn = a->in_view_n;
    if (vn != a->view_seen) {
        a->view_seen = vn;
        pb->view = (pb->view + 1) % PV_VIEWS;
        pb->cam_ok = false;
    }
#ifdef AOS_SIM_BUILTIN
    /* development: PI_SPEED=n runs the voyage n times faster */
    if (getenv("PI_SPEED")) dt *= (float)atoi(getenv("PI_SPEED"));
#endif
    float left = dt;
    while (left > 0) {
        float h = left > 1.0f / 60.0f ? 1.0f / 60.0f : left;
        prm_step(g, &a->world, &a->sea, a->t, h);
        a->t += h;
        left -= h;
    }
    if (g->events) {
        __atomic_fetch_or(&a->events, g->events, __ATOMIC_RELAXED);
        g->events = 0;
    }
}

/* The engine measured on voyages that are always the same (Explorador's
 * bench): in each world the ship sails by itself with a fixed step, and
 * every 0.4 s the frame is drawn and timed in each of the engine's modes
 * (prr_mode), from the same instant. The log gives each mode's times and a
 * sum of its pixels, which must not change from one mode to another, nor
 * from one build to the next unless the picture was meant to. Asked for with
 * "bench" in the dev file (dev_read). Nothing is kept. */
#define BENCH_FRAMES 24
static const uint8_t BENCH_MODE[] = { 0, PRR_RUNS, PRR_RUNS | PRR_BESIDE, PRR_RUNS | PRR_BESIDE | PRR_FAST,
                                     PRR_RUNS | PRR_BESIDE | PRR_FAST | PRR_EVERY /* only over 512 wide */ };
#define BENCH_MODES ((int)(sizeof BENCH_MODE))

typedef struct {
    uint64_t frame, world, over, gnd, sky, samples;
    uint32_t sum;
} bench_t;

static void tenths(char *b, uint64_t us, unsigned n)
{
    unsigned t = (unsigned)(us / n / 100);
    snprintf(b, 8, "%u.%u", (t / 10) % 10000, t % 10);
}

static void bench(app_t *a)
{
    int normal = prr_mode, modes = a->W > 512 ? BENCH_MODES : BENCH_MODES - 1;
    for (int k = 0; k < PW_WORLDS && !aos_hal_worker_should_stop(); k++) {
        int m0 = 0, up[PG_UPS] = { 0 };
        while (m0 < PG_MISSIONS - 1 && prm_mission_world(m0) != k) m0++;
        if (!a->world_ok || a->wkind != k) {
            __atomic_store_n(&a->gen_req, k, __ATOMIC_RELEASE);
            make_world(a, k);
        }
        a->mission = m0;
        a->dev_auto = true;
        a->t = 0;
        prm_start(&a->game, &a->world, &a->sea, a->mission, up);
        bench_t b[BENCH_MODES];
        memset(b, 0, sizeof b);
        for (int n = 0; n < BENCH_FRAMES && !aos_hal_worker_should_stop(); n++) {
            for (int s = 0; s < 12; s++) step(a, 1.0f / 30.0f);
            for (int m = 0; m < modes; m++) {
                int i;
                while ((i = free_slot(a)) < 0 && !aos_hal_worker_should_stop()) aos_hal_worker_sleep(1);
                if (i < 0) break;
                prr_mode = BENCH_MODE[m];
                __atomic_store_n(&a->fst[i], F_BUSY, __ATOMIC_RELEASE);
                uint32_t t = prr_now_us();
                /* the camera glides once, with the first mode */
                render(a, i, m ? 0 : 0.4f, false);
                b[m].frame += prr_now_us() - t;
                b[m].world += a->prof.us_ground;
                b[m].over += a->prof.us_over;
                b[m].gnd += a->prof.us_gnd_cpu;
                b[m].sky += a->prof.us_sky_cpu;
                b[m].samples += a->prof.samples;
                uint32_t h = b[m].sum;
                const uint16_t *px = a->fr[i];
                for (int q = 0; q < a->W * a->H; q++) h = (h ^ px[q]) * 16777619u;
                b[m].sum = h;
#ifdef AOS_SIM_BUILTIN
                /* PI_DUMP=folder: a few of the frames, to look at */
                if (getenv("PI_DUMP") && n % 8 == 6 && m) {
                    char path[256];
                    snprintf(path, sizeof path, "%s/%s-%02d-%dx%d%s.raw", getenv("PI_DUMP"), WORLD_LOG[k], n, a->W,
                             a->H, BENCH_MODE[m] & PRR_EVERY ? "-every" : "");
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
            char t[5][8];
            tenths(t[0], b[m].frame, BENCH_FRAMES);
            tenths(t[1], b[m].world, BENCH_FRAMES);
            tenths(t[2], b[m].over, BENCH_FRAMES);
            tenths(t[3], b[m].gnd, BENCH_FRAMES);
            tenths(t[4], b[m].sky, BENCH_FRAMES);
            aos_hal_log("piratas", "bench %s mode %d: frame %s ms (ground+sky %s, over %s) cpu: ground %s, sky %s, "
                        "%u k samples, sum %08x%s",
                        WORLD_LOG[k], BENCH_MODE[m], t[0], t[1], t[2], t[3], t[4],
                        (unsigned)(b[m].samples / BENCH_FRAMES / 1000), (unsigned)b[m].sum,
                        b[m].sum == b[0].sum || (BENCH_MODE[m] & PRR_EVERY) ? "" : " DIFFERENT");
        }
    }
    prr_mode = normal;
    a->dev_auto = false;
    a->dev_bench = false;
    __atomic_store_n(&a->bench_done, true, __ATOMIC_RELEASE);
}

static void worker_fn(void *arg)
{
    app_t *a = (app_t *)arg;
    prr_set_split(aos_hal_worker_split);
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
            int up[PG_UPS];
            for (int i = 0; i < PG_UPS; i++) up[i] = a->save.up[i];
            prm_start(&a->game, &a->world, &a->sea, a->mission, up);
            a->game.s[0].b.view = a->cfg.view;
            a->view_seen = a->in_view_n;
            a->fire_seen[0] = a->fire_n[0];
            a->fire_seen[1] = a->fire_n[1];
            a->in_sail = a->game.s[0].b.in_sail;
            a->t = 0;
            a->port_seen = -1;
            a->sailing = true;
            last = 0;
            __atomic_store_n(&a->start_req, 0, __ATOMIC_RELEASE);
            if (a->dev_bench) bench(a);
        }
        if (a->repair_req) {
            prm_repair(&a->game);
            a->repair_req = false;
        }
        int i = free_slot(a);
        if (__atomic_load_n(&a->still_req, __ATOMIC_ACQUIRE)) {
            if (i < 0) {
                aos_hal_worker_sleep(2);
                continue;
            }
            __atomic_store_n(&a->fst[i], F_BUSY, __ATOMIC_RELEASE);
            render(a, i, 0, true);
            __atomic_store_n(&a->still_req, 0, __ATOMIC_RELEASE);
            continue;
        }
        if (!a->sailing || a->paused || a->hold) {
            aos_hal_worker_sleep(10);
            last = 0;
            continue;
        }
        uint32_t now = prr_now_us();
        if (i < 0 || (last && now - last < FRAME_MIN_US)) {
            /* no slot free: the panel has not taken the frames drawn yet */
            uint32_t w0 = prr_now_us();
            aos_hal_worker_sleep(1);
            if (i < 0) a->perf_wait_us += prr_now_us() - w0;
            continue;
        }
        float dt = last ? (float)(now - last) / 1e6f : 1.0f / 60.0f;
        if (dt > 0.05f) dt = 0.05f;
        last = now;
        __atomic_store_n(&a->fst[i], F_BUSY, __ATOMIC_RELEASE);
        uint32_t ts = prr_now_us();
        step(a, dt);
        a->perf_step_us += prr_now_us() - ts;
        render(a, i, dt, false);
    }
    prr_set_split(NULL);
}

/* --------------------------------------------------------------------------
 * Putting frames on the screen (LVGL's thread), Planeo's
 * -------------------------------------------------------------------------- */

static void canvas_show(app_t *a, int i)
{
    if (!a->cv_buf) {
        a->cv_buf = (uint16_t *)pr_malloc((size_t)a->SW * a->SH * 2);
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
    for (int i = 0; i < PA_NF; i++) {
        if (__atomic_load_n(&a->fst[i], __ATOMIC_ACQUIRE) == F_READY && (best < 0 || a->fseq[i] > bs)) {
            best = i;
            bs = a->fseq[i];
        }
    }
    if (best < 0) return;
    for (int i = 0; i < PA_NF; i++)
        if (i != best && __atomic_load_n(&a->fst[i], __ATOMIC_ACQUIRE) == F_READY)
            __atomic_store_n(&a->fst[i], F_FREE, __ATOMIC_RELEASE);
    if (!a->fstill[best] && a->state != PA_SAIL) {
        __atomic_store_n(&a->fst[best], F_FREE, __ATOMIC_RELEASE);
        return;
    }
    uint32_t t0 = prr_now_us();
    bool shown = false;
    if (!a->fstill[best] && a->ppa != 0) {
        shown = ppa_show(a, best);
        if (a->ppa < 0) {
            a->ppa = shown ? 1 : 0;
            aos_hal_log("piratas", "frames through %s", shown ? "the PPA, flipped" : "the canvas");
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
        a->perf_present_us += prr_now_us() - t0;
        a->perf_presents++;
    }
}

static void perf_reset(app_t *a, uint32_t now)
{
    a->perf_t0 = now;
    a->perf_frames = a->perf_presents = 0;
    a->perf_frame_us = a->perf_ground_us = a->perf_over_us = a->perf_hud_us = a->perf_present_us = 0;
    a->perf_ships_us = a->perf_fx_us = a->perf_pre_us = a->perf_step_us = a->perf_wait_us = 0;
    a->perf_samples = a->perf_lines = 0;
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
    char fr[8], sh[8], fx[8], pr[8], gr[8], ov[8], hu[8], st[8], ps[8], wt[8];
    ms10(wt, a->perf_wait_us, n);
    ms10(fr, a->perf_frame_us, n);
    ms10(sh, a->perf_ships_us, n);
    ms10(fx, a->perf_fx_us, n);
    ms10(pr, a->perf_pre_us, n);
    ms10(gr, a->perf_ground_us, n);
    ms10(ov, a->perf_over_us, n);
    ms10(hu, a->perf_hud_us, n);
    ms10(st, a->perf_step_us, n);
    ms10(ps, a->perf_present_us, np);
    /* two lines: the log cuts one at 255 characters (2026-12-05) */
    aos_hal_log("piratas", "%u.%u fps %dx%d (drawn %u), frame %s ms: ships %s, effects %s, sea %s, world+sky %s, "
                "over+hud %s, hud state %s, step %s",
                fps10 / 10, fps10 % 10, a->W, a->H, a->perf_frames, fr, sh, fx, pr, gr, ov, hu, st);
    aos_hal_log("piratas", "  present %s ms beside it, waited %s, share %d/%d %%, %u k samples, %u lines, %s, mission %d, "
                "%d ships",
                ps, wt, (int)(prr_share(0) * 100.0f + 0.5f), (int)(prr_share(1) * 100.0f + 0.5f),
                (unsigned)(a->perf_samples / n / 1000), (unsigned)(a->perf_lines / n), WORLD_LOG[a->wkind % PW_WORLDS],
                a->mission, a->nord);
#ifdef AOS_SIM_BUILTIN
    {
        const pg_game_t *g = &a->game;
        const pv_boat_t *b = &g->s[0].b;
        aos_hal_log("piratas", "dbg kind %d state %d t %d next %d/%d place %d carry %d sunk %d/%d hp %d v %d eff %d gold %d port %d",
                    g->kind, g->state, (int)g->t, g->next, g->npt, g->place, g->carrying, g->sunk, g->targets,
                    (int)b->hp, (int)b->v, (int)(b->eff * 100), g->gold, g->in_port);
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
        lv_obj_set_style_bg_color(a->load_box, lv_color_hex(0x10202C), 0);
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
        lv_obj_set_style_bg_color(a->load_bar, lv_color_hex(0x2A4258), 0);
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
    snprintf(b, sizeof b, _("Armando el mundo: %s"), _(PN_WORLD_NAME[k % PW_WORLDS]));
    lv_label_set_text(a->load_lbl, b);
    lv_bar_set_value(a->load_bar, a->progress, LV_ANIM_OFF);
}

static void ask_world(app_t *a, int k)
{
    k %= PW_WORLDS;
    if (a->world_ok && a->gen_req < 0 && a->wkind == k) return;
    a->world_ok = false;
    __atomic_store_n(&a->gen_req, k, __ATOMIC_RELEASE);
}

/* --------------------------------------------------------------------------
 * The voyages, for the screens
 * -------------------------------------------------------------------------- */

/* piratas_dev.txt in the data folder: "auto" sails by itself */
static void dev_read(app_t *a)
{
    char path[160];
    snprintf(path, sizeof path, "%s/piratas_dev.txt", aos_hal_path_data());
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
    if (getenv("PI_AUTO")) a->dev_auto = true;
    if (getenv("PI_BENCH")) a->dev_bench = true;
    if (getenv("PI_640")) a->dev_640 = true;
#endif
    if (a->dev_auto) aos_hal_log("piratas", "development: the ship sails by itself");
}

static void voyage_begin(app_t *a)
{
    dev_read(a);
    prn_close(a);
    a->state = PA_SAIL;
    a->paused = false;
    a->result_up = false;
    a->done_t = 0;
    a->perf_t0 = 0;
    a->events = 0;
    __atomic_store_n(&a->start_req, 1, __ATOMIC_RELEASE);
    aos_hal_display_refresh_request(60);
}

void pra_start_mission(app_t *a, int mission)
{
    a->sailing = false;
    a->mission = mission;
    ask_world(a, prm_mission_world(mission));
    voyage_begin(a);
}

void pra_start_free(app_t *a, int world)
{
    a->sailing = false;
    a->mission = -1;
    ask_world(a, world);
    voyage_begin(a);
}

void pra_restart(app_t *a)
{
    a->sailing = false;
    voyage_begin(a);
}

void pra_pause(app_t *a)
{
    if (a->state != PA_SAIL || !a->sailing) return;
    a->state = PA_PAUSE;
    a->paused = true;
    __atomic_store_n(&a->still_req, 1, __ATOMIC_RELEASE);
    prn_show(a, PN_PAUSE);
}

void pra_resume(app_t *a)
{
    prn_close(a);
    a->state = PA_SAIL;
    a->paused = false;
    a->perf_t0 = 0;
}

void pra_to_menu(app_t *a)
{
    a->sailing = false;
    a->paused = false;
    a->state = PA_MENU;
    __atomic_store_n(&a->still_req, 1, __ATOMIC_RELEASE);
    prn_show(a, PN_MAIN);
}

bool pra_world_open(app_t *a, int world)
{
    return prm_total_stars(&a->save) >= prm_world_needs(world);
}

void pra_buy(app_t *a, int up)
{
    int lv = a->save.up[up];
    int cost = prm_up_cost(up, lv);
    if (!cost || a->save.gold < cost) return;
    a->save.gold -= cost;
    a->save.up[up] = (uint8_t)(lv + 1);
    prm_store(&a->save);
    /* in port, the ship now has it */
    if (a->state == PA_PORT) {
        int ups[PG_UPS];
        for (int i = 0; i < PG_UPS; i++) ups[i] = a->save.up[i];
        prm_apply_upgrades(&a->game.s[0], ups);
        memcpy(a->game.up, ups, sizeof ups);
    }
    aos_hal_log("piratas", "bought upgrade %d to level %d, %d gold left", up, lv + 1, (int)a->save.gold);
}

int pra_repair_cost(app_t *a)
{
    const pv_boat_t *b = &a->game.s[0].b;
    int c = (int)((b->hp_max - b->hp) * 1.5f + 0.5f);
    return c < 0 ? 0 : c;
}

void pra_repair(app_t *a)
{
    int c = pra_repair_cost(a);
    if (c <= 0 || a->save.gold < c) return;
    a->save.gold -= c;
    prm_store(&a->save);
    a->repair_req = true;
}

void pra_leave_port(app_t *a)
{
    prn_close(a);
    a->state = PA_SAIL;
    a->paused = false;
    a->perf_t0 = 0;
}

void pra_cfg_store(app_t *a)
{
    aos_hal_pref_set_i32("pi_snd", a->cfg.sound);
    aos_hal_pref_set_i32("pi_q", a->cfg.quality);
    aos_hal_pref_set_i32("pi_cam", a->cfg.view);
    aos_hal_pref_set_i32("pi_fps", a->cfg.fps);
    prx_enable(a->cfg.sound);
}

void pra_quality(app_t *a, int q)
{
    q = q < 0 ? 0 : q >= PA_QUALITIES ? PA_QUALITIES - 1 : q;
    a->cfg.quality = q;
    if (a->dev_640) q = PA_QUALITIES - 1;
    a->W = RES[q][0];
    a->H = RES[q][1];
    prt_build(&a->text, a->H);
    prh_layout(&a->lay, a->W, a->H);
}

static void cfg_load(app_t *a)
{
    int32_t v;
    a->cfg.sound = !aos_hal_pref_get_i32("pi_snd", &v) || v;
    a->cfg.quality = aos_hal_pref_get_i32("pi_q", &v) && v >= 0 && v < PA_QUALITIES ? v : 1;
    a->cfg.view = aos_hal_pref_get_i32("pi_cam", &v) && v >= 0 && v < PV_VIEWS ? v : PV_CHASE;
    a->cfg.fps = aos_hal_pref_get_i32("pi_fps", &v) && v;
}

/* --------------------------------------------------------------------------
 * The hands: fingers, the gamepad, the keyboard
 * -------------------------------------------------------------------------- */

static void button(app_t *a, int b)
{
    prx_cue(PX_CLICK);
    if (b == PH_BTN_PAUSE) pra_pause(a);
    else a->in_view_n++;
}

static void fire(app_t *a, int side)
{
    a->fire_n[side]++;
}

static int hit_button(const prh_layout_t *L, float fx, float fy)
{
    int pad = (int)(8 * L->u);
    for (int b = 0; b < PH_BTNS; b++)
        if (fx >= L->btn_x[b] - pad && fx < L->btn_x[b] + L->btn_s + pad && fy < L->btn_y + L->btn_s + pad) return b;
    return -1;
}

static int hit_fire(const prh_layout_t *L, float fx, float fy)
{
    for (int s = 0; s < 2; s++) {
        float dx = fx - L->fire_x[s], dy = fy - L->fire_y, r = L->fire_r + 7 * L->u;
        if (dx * dx + dy * dy < r * r) return s;
    }
    return -1;
}

static void touch(app_t *a)
{
    aos_touch_point_t pts[AOS_TOUCH_MAX];
    aos_touch_points_n(pts, AOS_TOUCH_MAX);
    int W = a->W, H = a->H;
    prh_layout_t L;
    prh_layout(&L, W, H);
    float kx = (float)W / (float)a->SW, ky = (float)H / (float)a->SH;
    bool wheel = false;
    uint8_t held = 0;
    for (int i = 0; i < AOS_TOUCH_MAX; i++) {
        pra_finger_t *f = &a->fing[i];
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
            f->x0 = p->x;
            f->y0 = p->y;
            int b = hit_button(&L, fx, fy);
            if (b >= 0) {
                f->role = R_BTN;
                f->btn = (uint8_t)b;
                if (!(a->lv_btn_ms && lv_tick_get() - a->lv_btn_ms < 400)) {
                    a->raw_btn_ms = lv_tick_get();
                    button(a, b);
                }
            }
            int fs = f->role ? -1 : hit_fire(&L, fx, fy);
            if (fs >= 0) {
                f->role = R_FIRE;
                f->btn = (uint8_t)fs;
                if (!(a->lv_btn_ms && lv_tick_get() - a->lv_btn_ms < 400)) {
                    a->raw_btn_ms = lv_tick_get();
                    fire(a, fs);
                }
            }
            if (!f->role && fx >= L.sail_x0 - 24 * L.u && fy >= L.sail_y0 - 30 * L.u) f->role = R_SAIL;
            if (!f->role && fx < (float)W * 0.5f && fy > (float)H * 0.3f) {
                f->role = R_WHEEL;
                float m = L.wheel_r * 1.4f / kx;
                f->x0 = p->x < m ? m : p->x;
            }
        }
        switch (f->role) {
        case R_WHEEL: {
            float r = L.wheel_r * 1.5f / kx;
            float d = (p->x - f->x0) / r;
            a->in_rud = d < -1 ? -1 : d > 1 ? 1 : d;
            a->rud_bx = f->x0;
            wheel = true;
            break;
        }
        case R_SAIL: {
            float t = 1.0f - (fy - (float)L.sail_y0) / (float)(L.sail_y1 - L.sail_y0);
            a->in_sail = t < 0 ? 0 : t > 1 ? 1 : t;
            break;
        }
        case R_BTN: held |= (uint8_t)(1u << f->btn); break;
        case R_FIRE: held |= (uint8_t)(16u << f->btn); break;
        default: break;
        }
    }
    a->rud_on = wheel;
    if (!wheel && !a->pad.connected && a->nkeys_prev == 0) a->in_rud *= 0.0f;
    a->btn_held = held;
}

/* The buttons through LVGL as well: a touch the portal injects (POST
 * /api/touch) never reaches the panel's raw samples */
static void tap_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    if (a->closing || a->state != PA_SAIL) return;
    lv_indev_t *indev = lv_indev_active();
    if (!indev) return;
    lv_point_t pt;
    lv_indev_get_point(indev, &pt);
    uint32_t now = lv_tick_get();
    if (a->raw_btn_ms && now - a->raw_btn_ms < 400) return;
    prh_layout_t L;
    prh_layout(&L, a->W, a->H);
    float fx = (float)pt.x * (float)a->W / (float)a->SW, fy = (float)pt.y * (float)a->H / (float)a->SH;
    int b = hit_button(&L, fx, fy);
    if (b >= 0) {
        a->lv_btn_ms = now;
        button(a, b);
        return;
    }
    int fs = hit_fire(&L, fx, fy);
    if (fs >= 0) {
        a->lv_btn_ms = now;
        fire(a, fs);
    }
}

static bool key_in(const uint8_t *k, int n, uint8_t u)
{
    for (int i = 0; i < n; i++)
        if (k[i] == u) return true;
    return false;
}

static void hands(app_t *a, float dt)
{
    touch(a);
    float r = a->in_rud;
    /* the gamepad: left and right the rudder, up and down the sails; L and
     * R a broadside to port or starboard, A to where the enemy is, B the
     * camera, START the pause */
    if (a->pad.connected) {
        if (!a->rud_on) {
            r = 0;
            if (a->pad.x) r = (float)a->pad.x / 32767.0f;
            if (aos_pad_held(&a->pad, AOS_PAD_LEFT)) r = -1;
            if (aos_pad_held(&a->pad, AOS_PAD_RIGHT)) r = 1;
        }
        float s = a->in_sail;
        if (aos_pad_held(&a->pad, AOS_PAD_UP)) s += dt * 0.6f;
        if (aos_pad_held(&a->pad, AOS_PAD_DOWN)) s -= dt * 0.6f;
        a->in_sail = s < 0 ? 0 : s > 1 ? 1 : s;
        if (aos_pad_pressed(&a->pad, AOS_PAD_L)) fire(a, 0);
        if (aos_pad_pressed(&a->pad, AOS_PAD_R)) fire(a, 1);
        if (aos_pad_pressed(&a->pad, AOS_PAD_A)) {
            float lean = a->game.lean;
            if (lean < 0) fire(a, 0);
            else if (lean > 0) fire(a, 1);
            else {
                fire(a, 0);
                fire(a, 1);
            }
        }
        if (aos_pad_pressed(&a->pad, AOS_PAD_B)) button(a, PH_BTN_VIEW);
        if (aos_pad_pressed(&a->pad, AOS_PAD_START)) button(a, PH_BTN_PAUSE);
    }
    /* a keyboard: the arrows, Q and E the broadsides, C the camera, P the pause */
    uint8_t k[8], mods = 0;
    int n = aos_hal_usb_kbd_held(k, 8, &mods);
    if (n > 0 || a->nkeys_prev > 0) {
        if (!a->rud_on && !a->pad.connected) r = 0;
        if (key_in(k, n, 0x50)) r = -1;
        if (key_in(k, n, 0x4F)) r = 1;
        float s = a->in_sail;
        if (key_in(k, n, 0x52)) s += dt * 0.6f;
        if (key_in(k, n, 0x51)) s -= dt * 0.6f;
        a->in_sail = s < 0 ? 0 : s > 1 ? 1 : s;
        if (key_in(k, n, 0x14) && !key_in(a->keys_prev, a->nkeys_prev, 0x14)) fire(a, 0);
        if (key_in(k, n, 0x08) && !key_in(a->keys_prev, a->nkeys_prev, 0x08)) fire(a, 1);
        if (key_in(k, n, 0x06) && !key_in(a->keys_prev, a->nkeys_prev, 0x06)) button(a, PH_BTN_VIEW);
        if (key_in(k, n, 0x13) && !key_in(a->keys_prev, a->nkeys_prev, 0x13)) button(a, PH_BTN_PAUSE);
        memcpy(a->keys_prev, k, sizeof k);
        a->nkeys_prev = n;
    }
    a->in_rud = r;
}

/* --------------------------------------------------------------------------
 * The clock
 * -------------------------------------------------------------------------- */

static void sounds(app_t *a)
{
    uint32_t ev = __atomic_exchange_n(&a->events, 0, __ATOMIC_ACQ_REL);
    if (ev & PG_EV_COUNT) prx_cue(PX_COUNT);
    if (ev & PG_EV_GO) prx_cue(PX_GO);
    if (ev & PG_EV_FIRE) prx_cue(PX_FIRE);
    if (ev & PG_EV_FAR_FIRE) prx_cue(PX_FAR_FIRE);
    if (ev & PG_EV_SPLASH) prx_cue(PX_SPLASH);
    if (ev & PG_EV_HIT) prx_cue(PX_HIT);
    if (ev & PG_EV_HURT) prx_cue(PX_HURT);
    if (ev & (PG_EV_SUNK | PG_EV_YOU_SUNK)) prx_cue(PX_SUNK);
    if (ev & PG_EV_BUOY) prx_cue(PX_BUOY);
    if (ev & PG_EV_LOAD) prx_cue(PX_LOAD);
    if (ev & PG_EV_FINISH) prx_cue(PX_FINISH);
    if (ev & PG_EV_LOST) prx_cue(PX_LOST);
    if (ev & PG_EV_THUNDER) prx_cue(PX_THUNDER);
    if (ev & PG_EV_PORT) prx_cue(PX_BELL);
    if (ev & PG_EV_AGROUND) prx_cue(PX_AGROUND);
    if (ev & PG_EV_SPOTTED) prx_cue(PX_SPOTTED);
    const pv_boat_t *b = &a->game.s[0].b;
    bool on = a->state == PA_SAIL && a->sailing;
    prx_set(b->v, b->wind, b->flutter * b->sail, b->heel, on);
}

static void results(app_t *a, float dt)
{
    pg_game_t *g = &a->game;
    if (a->state != PA_SAIL || !a->sailing || g->state != PG_ST_DONE || a->result_up) return;
    a->done_t += dt;
    if (a->done_t < RESULT_AFTER) return;
    a->result_up = true;
    int m = a->mission;
    a->result_won = g->won;
    a->result_stars = g->won ? g->stars : 0;
    a->result_time = g->final_t;
    a->result_record = false;
    a->result_gold = g->won ? g->gold : g->gold / 2;
    a->save.gold += a->result_gold;
    if (m >= 0 && m < PG_MISSIONS && g->won) {
        uint32_t ms = (uint32_t)(g->final_t * 1000.0f);
        if (!a->save.best_ms[m] || ms < a->save.best_ms[m]) {
            a->result_record = a->save.best_ms[m] != 0;
            a->save.best_ms[m] = ms;
        }
        if (g->stars > a->save.stars[m]) a->save.stars[m] = (uint8_t)g->stars;
    }
    prm_store(&a->save);
    aos_hal_log("piratas", "mission %d %s (%d) in %d.%d s, %d stars, %d gold%s", m, g->won ? "done" : "lost", g->fail,
                (int)g->final_t, (int)(g->final_t * 10.0f) % 10, a->result_stars, a->result_gold,
                a->result_record ? ", a record" : "");
    a->state = PA_RESULT;
    a->paused = true;
    __atomic_store_n(&a->still_req, 1, __ATOMIC_RELEASE);
    prn_show(a, PN_RESULT);
}

/* free: a port's panel when the ship comes in */
static void port_check(app_t *a)
{
    pg_game_t *g = &a->game;
    if (a->state != PA_SAIL || g->kind != PG_FREE) return;
    if (g->in_port < 0) {
        a->port_seen = -1;
        return;
    }
    if (g->in_port == a->port_seen) return;
    a->port_seen = g->in_port;
    /* the gold won at sea goes to the purse */
    a->save.gold += g->gold;
    g->gold = 0;
    prm_store(&a->save);
    a->state = PA_PORT;
    a->paused = true;
    __atomic_store_n(&a->still_req, 1, __ATOMIC_RELEASE);
    prn_show(a, PN_PORT);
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
        if ((over & PAUSING) && a->state == PA_SAIL && a->sailing) pra_pause(a);
        prx_set(0, 0, 0, 0, false);
        return;
    }
    aos_pad_update(&a->pad, now);
    if (a->boot_press) {
        a->boot_press = false;
        if (a->state == PA_SAIL) pra_pause(a);
        else if (a->state == PA_PAUSE) pra_resume(a);
    }
    bool loading = a->gen_req >= 0 || !a->world_ok;
    if (loading) {
        load_show(a, true);
        load_update(a);
    } else if (a->load_box) {
        load_show(a, false);
        a->perf_t0 = 0;
    }
    if (a->state == PA_SAIL) {
        if (!a->dev_bench) {
            hands(a, dt);
            results(a, dt);
            port_check(a);
        }
        if (__atomic_exchange_n(&a->bench_done, false, __ATOMIC_ACQ_REL)) {
            aos_hal_log("piratas", "bench done");
            pra_to_menu(a);
        }
    } else {
        prn_pad(a);
    }
    sounds(a);
    if (!loading) present(a);
    if (a->state == PA_SAIL && a->sailing && !loading && !a->dev_bench) perf_log(a);
}

/* --------------------------------------------------------------------------
 * Life cycle
 * -------------------------------------------------------------------------- */

static void free_all(app_t *a)
{
    for (int i = 0; i < PA_NF; i++) {
        pr_free(a->fr_mem[i]);
        a->fr_mem[i] = a->fr[i] = NULL;
    }
    pr_free(a->cv_buf);
    a->cv_buf = NULL;
    prt_free(&a->text);
    prw_free(&a->world);
    prw_clouds_free();
    prr_free();
}

static bool app_back(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a) return false;
    switch (a->state) {
    case PA_SAIL: pra_pause(a); return true;
    case PA_PAUSE: pra_resume(a); return true;
    case PA_PORT: pra_leave_port(a); return true;
    case PA_RESULT: pra_to_menu(a); return true;
    default:
        if (a->screen != PN_MAIN) {
            prn_show(a, PN_MAIN);
            return true;
        }
        return false;
    }
}

static bool app_button(aos_app_t *self, void *inst, int action)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a || (a->state != PA_SAIL && a->state != PA_PAUSE)) return false;
    if (action == AOS_BUTTON_CLICK) a->boot_press = true;
    return action == AOS_BUTTON_CLICK || action == AOS_BUTTON_PRESS;
}

static void *piratas_create(aos_app_t *self, lv_obj_t *root)
{
    app_t *a = (app_t *)pr_calloc(sizeof(app_t));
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
    bool ok = prw_alloc(&a->world) && prr_init(PA_MAXW, PA_MAXH);
    for (int i = 0; i < PA_NF && ok; i++) {
        /* 64-byte aligned: the PPA reads them by DMA */
        a->fr_mem[i] = (uint16_t *)pr_malloc((size_t)PA_MAXW * PA_MAXH * 2 + 64);
        if (!a->fr_mem[i]) ok = false;
        else a->fr[i] = (uint16_t *)(((uintptr_t)a->fr_mem[i] + 63) & ~(uintptr_t)63);
    }
    if (!ok) {
        aos_hal_log("piratas", "out of memory (psram free %u KB)", (unsigned)(hp / 1024));
        free_all(a);
        pr_free(a);
        return NULL;
    }
    a->shown = -1;
    a->ppa = -1;
    a->in_sail = 0.6f;
    a->gen_req = -1;
    a->mission = -1;
    a->state = PA_MENU;
    a->screen = PN_NONE;
    a->port_seen = -1;
    cfg_load(a);
    dev_read(a);
    prm_load(&a->save);
    prx_enable(a->cfg.sound);
#ifdef AOS_SIM_BUILTIN
    /* development: PI_STARS=n the first n missions with three stars, PI_GOLD=n (not kept) */
    if (getenv("PI_STARS"))
        for (int m = 0; m < PG_MISSIONS && m < atoi(getenv("PI_STARS")); m++) {
            a->save.stars[m] = 3;
            a->save.best_ms[m] = 140000u + (uint32_t)m * 17300u % 90000u;
        }
    if (getenv("PI_GOLD")) a->save.gold = atoi(getenv("PI_GOLD"));
    if (getenv("PI_UP"))
        for (int u = 0; u < PG_UPS; u++) a->save.up[u] = (uint8_t)(atoi(getenv("PI_UP")) % 4);
#endif
    lv_obj_set_style_bg_color(root, lv_color_hex(0x0A1420), 0);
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
    pra_quality(a, a->cfg.quality);
    prb_build();
    a->worker_ok = aos_hal_worker_start_on("piratas", worker_fn, a, 12 * 1024, 0, 3);
    if (!a->worker_ok) {
        aos_hal_log("piratas", "no worker");
        lv_obj_clean(root);
        free_all(a);
        pr_free(a);
        return NULL;
    }
    a->menu_world = 0;
    a->free_world = 0;
    ask_world(a, PW_CARIBE);
    __atomic_store_n(&a->still_req, 1, __ATOMIC_RELEASE);
    prn_show(a, PN_MAIN);
    a->timer = lv_timer_create(frame_cb, TICK_MS, a);
    prx_open();
    aos_hal_log("piratas", "ready %dx%d, frames %dx%d | psram free before %u KB, held %u KB, %d stars, %d gold", a->SW,
                a->SH, a->W, a->H, (unsigned)(hp / 1024), (unsigned)(pr_mem_used() / 1024),
                prm_total_stars(&a->save), (int)a->save.gold);
    if (a->dev_bench) pra_start_mission(a, 0);
#ifdef AOS_SIM_BUILTIN
    /* development: PI_MISSION=0..19 straight into it, PI_FREE=world */
    if (getenv("PI_MISSION")) pra_start_mission(a, atoi(getenv("PI_MISSION")) % PG_MISSIONS);
    else if (getenv("PI_FREE")) pra_start_free(a, atoi(getenv("PI_FREE")) % PW_WORLDS);
    if (getenv("PI_VIEW")) a->cfg.view = atoi(getenv("PI_VIEW")) % PV_VIEWS;
#endif
    return a;
}

static void piratas_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a) return;
    a->closing = true;
    if (a->worker_ok) aos_hal_worker_stop();
    if (a->timer) lv_timer_delete(a->timer);
    prx_close();
    aos_hal_display_refresh_request(0);
    if (a->root) lv_obj_clean(a->root);
    aos_hal_log("piratas", "closing | peak %u KB", (unsigned)(pr_mem_peak() / 1024));
    free_all(a);
    pr_free(a);
}

static void piratas_show(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (a) a->perf_t0 = 0;
    prx_open();
    aos_hal_display_refresh_request(60);
}

static void piratas_hide(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (a && a->state == PA_SAIL && a->sailing) pra_pause(a);
    prx_close();
    aos_hal_display_refresh_request(0);
}

/* The launcher icon: a white sail on a black hull over the sea, at dusk */
static const uint8_t PI_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER,   0,  22, 74, 14, 7,          AIC_C_LIT(0x2A1C14), 255),
    AIC_RECT(AIC_CENTER,   0, -10, 6,  56, 3,          AIC_C_LIT(0x6A4A2E), 255),
    AIC_RECT(AIC_CENTER,   0, -16, 46, 20, 4,          AIC_C_LIT(0xF4ECD8), 255),
    AIC_RECT(AIC_CENTER,   0,   5, 54, 18, 4,          AIC_C_LIT(0xF4ECD8), 255),
    AIC_RECT(AIC_CENTER,   6, -38, 14, 9,  2,          AIC_C_LIT(0x141414), 255),
    AIC_END
};

static bool piratas_init(aos_app_t *app)
{
    app->desc.id       = "demo.piratas";
    app->desc.name     = "Corsario";
    app->desc.icon     = LV_SYMBOL_PLAY;
    app->desc.icon_vec = AOS_ICON_NONE;
    aos_icon_set_ops(app, PI_ICON, sizeof PI_ICON);
    app->desc.color_a  = 0x1E6E9E;
    app->desc.color_b  = 0xF0A050;
    app->desc.order    = 167;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN | AOS_APP_FLAG_LANDSCAPE |
                         AOS_APP_FLAG_LONG_DRAG;

    app->create  = piratas_create;
    app->destroy = piratas_destroy;
    app->show    = piratas_show;
    app->hide    = piratas_hide;
    app->back    = app_back;
    app->button  = app_button;
    return true;
}

AOS_APP_ENTRY(piratas_init);
