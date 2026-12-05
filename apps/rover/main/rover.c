/*
 * EXPLORADOR - the style sample: a rover with a turret on three unknown planets,
 * creatures coming for it, drawn live in 3D (see rv_app.h for the files).
 *
 * Corsario's threads and frames. The worker (core 0) makes the planets and
 * drives: it steps the rover, the shots and the creatures, draws the frame
 * small (426 x 240) with both cores (rvr_frame splits every pass and
 * balances the split each frame) and leaves it in one of three slots.
 * LVGL's timer, every 8 ms, reads the fingers, the gamepad and the keyboard
 * and puts the newest finished frame on the panel: the PPA scales it into
 * the panel's free buffer, which is then flipped to, while the worker
 * already draws the next. Where there is no panel to flip (the simulator)
 * the frames go through a canvas.
 *
 * No menus yet: the sample opens on the first planet; the pause goes to
 * the next. The top right button changes the camera's height. The log says every 5 s what a frame costs, by parts.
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
#define PROP_RANGE   300.0f
#define FOE_RANGE    700.0f

uint32_t rvr_now_us(void)
{
    return (uint32_t)aos_hal_uptime_us();
}

static const char *const WORLD_LOG[RW_WORLDS] = { "oxido", "escarcha", "espora" };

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
    aos_hal_log("rover", "planet %s made in %u ms (heights %u, props+shadows %u, colours %u, levels %u), %d props, "
                "highest %d m | psram held %u KB",
                WORLD_LOG[req % RW_WORLDS], (unsigned)ms, (unsigned)a->world.gen_ms[0], (unsigned)a->world.gen_ms[1],
                (unsigned)a->world.gen_ms[2], (unsigned)a->world.gen_ms[3], a->world.nprop, (int)a->world.hmax,
                (unsigned)(rv_mem_used() / 1024));
    a->wkind = req;
    a->game.autopilot = a->dev_auto;
    rvg_start(&a->game, &a->world);
    if (a->showcase) rvg_showcase(&a->game, &a->world);
    a->cam_ok = false;
    a->banner_t = 0;
    a->perf_t0 = 0;
    int expect = req;
    if (__atomic_compare_exchange_n(&a->gen_req, &expect, -1, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) a->world_ok = ok;
}

static int free_slot(app_t *a)
{
    for (int i = 0; i < RA_NF; i++)
        if (__atomic_load_n(&a->fst[i], __ATOMIC_ACQUIRE) == F_FREE) return i;
    return -1;
}

static void over_fn(void *arg, uint16_t *out, int W, int H, int y0, int y1)
{
    app_t *a = (app_t *)arg;
    rvm_draw(&a->tris, out, W, H, y0, y1);
    rvf_draw(&a->fx, out, W, H, y0, y1);
    if (!a->showcase) rvh_draw(&a->lay, &a->hs, &a->text, out, y0, y1);
}

static void camera(app_t *a, float dt, rv_cam_t *cam)
{
    const rg_rover_t *r = &a->game.r;
    const rw_world_t *w = &a->world;
    memset(cam, 0, sizeof *cam);
    cam->tanfov = 0.8f;
    cam->time = a->game.t;
    cam->flash = a->game.flash;
    if (a->showcase || a->cam_mode == 1) {
        /* ahead and to the left of the rover, low, looking back at it and
         * at whatever stands before it */
        float fx = rvr_cos(r->yaw), fy = rvr_sin(r->yaw), rx = fy, ry = -fx;
        float ahead = a->showcase ? 13.0f : 9.0f, side = a->showcase ? -5.0f : -6.5f;
        float ex = r->x + fx * ahead + rx * side, ey = r->y + fy * ahead + ry * side;
        float lx = r->x + fx * (a->showcase ? -1.5f : 1.0f) + rx * (a->showcase ? -1.0f : 0.0f);
        float ly = r->y + fy * (a->showcase ? -1.5f : 1.0f) + ry * (a->showcase ? -1.0f : 0.0f);
        cam->x = rvw_wrap(ex);
        cam->y = rvw_wrap(ey);
        float g = rvw_height(w, cam->x, cam->y);
        cam->z = (r->z > g ? r->z : g) + (a->showcase ? 2.6f : 2.4f);
        cam->yaw = atan2f(ly - ey, lx - ex);
        cam->pitch = -0.1f;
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

static void render(app_t *a, int slot, float dt)
{
    uint32_t t0 = rvr_now_us();
    int W = a->W, H = a->H;
    rg_game_t *g = &a->game;
    rw_world_t *w = &a->world;
    rv_cam_t cam;
    camera(a, dt, &cam);
    rv_proj_t pr;
    rvr_setup(&cam, W, H, &pr);
    uint32_t amb = w->sky_hor;
    /* the things of triangles: the props near, the creatures, the rover */
    rvm_begin(&a->tris);
    for (int i = 0; i < w->nprop; i++) {
        const rw_prop_t *q = &w->prop[i];
        float dx = rvw_d(q->x - cam.x), dy = rvw_d(q->y - cam.y);
        if (dx * dx + dy * dy > PROP_RANGE * PROP_RANGE) continue;
        rm_pose_t ps;
        memset(&ps, 0, sizeof ps);
        ps.kind = RM_MUSHROOM + q->kind;
        ps.p[0] = q->x;
        ps.p[1] = q->y;
        ps.p[2] = q->z;
        ps.f[0] = rvr_cos(q->yaw);
        ps.f[1] = rvr_sin(q->yaw);
        ps.r[0] = ps.f[1];
        ps.r[1] = -ps.f[0];
        ps.u[2] = 1;
        ps.size = q->size;
        ps.var = q->var;
        ps.t = g->t;
        rvm_add(&a->tris, &ps, &pr, w->sun, amb, w->night);
    }
    for (int i = 0; i < RG_FOES; i++) {
        if (!g->foe[i].on) continue;
        float dx = rvw_d(g->foe[i].x - cam.x), dy = rvw_d(g->foe[i].y - cam.y);
        if (dx * dx + dy * dy > FOE_RANGE * FOE_RANGE) continue;
        rm_pose_t ps;
        rvg_foe_pose(g, i, &ps);
        rvm_add(&a->tris, &ps, &pr, w->sun, amb, w->night);
    }
    {
        rm_pose_t ps;
        rvg_rover_pose(g, &ps, w->night);
        rvm_add(&a->tris, &ps, &pr, w->sun, amb, w->night);
    }
    rvm_finish(&a->tris);
    uint32_t tp = rvr_now_us();
    /* the effects: the particles, the shots, the glows */
    rvf_begin(&a->fx);
    rvf_parts(&a->fx, &pr, &g->parts);
    for (int i = 0; i < RG_SHOTS; i++) {
        const rg_shot_t *s = &g->shot[i];
        if (!s->on) continue;
        float l = s->mine ? 0.035f : 0.09f;
        float tail[3] = { s->p[0] - s->v[0] * l, s->p[1] - s->v[1] * l, s->p[2] - s->v[2] * l };
        rvf_streak(&a->fx, &pr, tail, s->p, s->mine ? 0.09f : 0.16f, s->col, 30);
        rvf_disc(&a->fx, &pr, s->p, s->mine ? 0.45f : 0.6f, s->col, 20, true, 1.5f);
    }
    rvf_finish(&a->fx);
    uint32_t tf = rvr_now_us();
    /* the instruments' state; they are drawn in the bands over the world */
    uint32_t th0 = rvr_now_us();
    {
        rvh_state_t *s = &a->hs;
        const rg_rover_t *r = &g->r;
        if (a->lay.W != W || a->lay.H != H) rvh_layout(&a->lay, W, H);
        s->armor = r->armor;
        s->heat = r->heat;
        s->kmh = fabsf(r->v) * 3.6f;
        s->mv_x = -a->in_steer;
        s->mv_y = a->in_thr;
        s->mv_on = a->mv_on;
        s->mv_bx = a->mv_bx;
        s->mv_by = a->mv_by;
        /* the words under the controls: the very first drive only, 4 s and
         * a fade; after that the pause is the help */
        s->hint_a = a->hints_seen ? 0.0f : a->drive_t < 4.0f ? 1.0f : a->drive_t < 5.0f ? 5.0f - a->drive_t : 0.0f;
        s->aim_x = a->in_ax;
        s->aim_y = a->in_ay;
        s->aim_on = a->in_aim;
        s->yaw = r->yaw;
        s->kills = g->kills;
        s->total = g->total;
        s->planet = RT_W_OXIDO + a->wkind % RW_WORLDS;
        s->banner_t = a->banner_t;
        s->pressed = a->btn_held;
        s->fps10 = 0;
        s->touch_ui = !a->pad.connected;
        s->ndot = 0;
        for (int i = 0; i < RG_FOES && s->ndot < RH_DOTS; i++) {
            const rg_foe_t *f = &g->foe[i];
            if (!f->on) continue;
            rvh_dot_t *d = &s->dot[s->ndot++];
            d->dx = rvw_d(f->x - r->x);
            d->dy = rvw_d(f->y - r->y);
            d->col = f->kind == RM_SAUCER ? rvr_565(0xFF60E0) : rvr_565(0xFF4A3A);
        }
        float ap[3], sx, sy;
        rvg_aim_point(g, ap);
        s->reticle = rvr_project(&pr, ap[0], ap[1], ap[2], &sx, &sy, NULL);
        s->ret_x = sx;
        s->ret_y = sy;
    }
    uint32_t th1 = rvr_now_us();
    rv_prof_t prof;
    uint16_t *out = a->fr[slot];
    rvr_frame(w, &cam, &pr, out, over_fn, a, &prof);
    uint32_t t2 = rvr_now_us();
    a->fw[slot] = W;
    a->fh[slot] = H;
    a->fseq[slot] = ++a->seq;
    __atomic_store_n(&a->fst[slot], F_READY, __ATOMIC_RELEASE);
    a->perf_frames++;
    a->perf_frame_us += t2 - t0;
    a->perf_obj_us += tp - t0;
    a->perf_fx_us += tf - tp;
    a->perf_pre_us += prof.us_pre;
    a->perf_ground_us += prof.us_ground;
    a->perf_over_us += prof.us_over;
    a->perf_hud_us += th1 - th0;
    a->perf_samples += prof.samples;
    a->perf_lines += prof.lines;
    a->perf_tris += (uint64_t)a->tris.n;
    a->perf_objs += (uint64_t)a->tris.objects;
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
    a->banner_t += dt;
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
        if (!a->world_ok || a->paused || a->hold) {
            aos_hal_worker_sleep(10);
            last = 0;
            continue;
        }
        int i = free_slot(a);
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
        render(a, i, dt);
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
    uint32_t t0 = rvr_now_us();
    bool shown = false;
    if (a->ppa != 0) {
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
    a->perf_present_us += rvr_now_us() - t0;
    a->perf_presents++;
}

static void perf_reset(app_t *a, uint32_t now)
{
    a->perf_t0 = now;
    a->perf_frames = a->perf_presents = 0;
    a->perf_frame_us = a->perf_ground_us = a->perf_over_us = a->perf_hud_us = a->perf_present_us = 0;
    a->perf_obj_us = a->perf_fx_us = a->perf_pre_us = a->perf_step_us = a->perf_wait_us = 0;
    a->perf_samples = a->perf_lines = a->perf_tris = a->perf_objs = 0;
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
    char fr[8], ob[8], fx[8], pr[8], gr[8], ov[8], hu[8], st[8], ps[8], wt[8];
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
    aos_hal_log("rover", "%u.%u fps %dx%d (drawn %u), frame %s ms: things %s, effects %s, pre %s, ground+sky %s, "
                "over+hud %s, hud state %s, step %s",
                fps10 / 10, fps10 % 10, a->W, a->H, a->perf_frames, fr, ob, fx, pr, gr, ov, hu, st);
    aos_hal_log("rover", "  present %s ms beside it, waited %s, share %d/%d %%, %u k samples, %u lines, %u things, "
                "%u triangles, %s",
                ps, wt, (int)(rvr_share(0) * 100.0f + 0.5f), (int)(rvr_share(1) * 100.0f + 0.5f),
                (unsigned)(a->perf_samples / n / 1000), (unsigned)(a->perf_lines / n), (unsigned)(a->perf_objs / n),
                (unsigned)(a->perf_tris / n), WORLD_LOG[a->wkind % RW_WORLDS]);
    perf_reset(a, now);
}

/* --------------------------------------------------------------------------
 * Loading, pausing, the planets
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

static const char *const PLANET[RW_WORLDS] = { N_("Óxido"), N_("Escarcha"), N_("Espora") };

static void load_update(app_t *a)
{
    if (!a->load_box) return;
    int req = a->gen_req;
    int k = req >= 0 ? req : a->wkind;
    char b[96];
    snprintf(b, sizeof b, _("Armando el planeta: %s"), _(PLANET[k % RW_WORLDS]));
    lv_label_set_text(a->load_lbl, b);
    lv_bar_set_value(a->load_bar, a->progress, LV_ANIM_OFF);
}

static void ask_world(app_t *a, int k)
{
    k %= RW_WORLDS;
    a->world_ok = false;
    __atomic_store_n(&a->gen_req, k, __ATOMIC_RELEASE);
}

static void planet_cb(lv_event_t *e);

static void pause_set(app_t *a, bool on)
{
    a->paused = on;
    if (on) a->pause_ms = lv_tick_get();
    if (on && !a->pause_lbl) {
        /* the pause is also the help: what each control does */
        a->pause_lbl = lv_obj_create(a->root);
        lv_obj_t *b = a->pause_lbl;
        lv_obj_remove_style_all(b);
        lv_obj_set_size(b, 760, LV_SIZE_CONTENT);
        lv_obj_center(b);
        lv_obj_set_style_bg_color(b, lv_color_hex(0x161226), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_90, 0);
        lv_obj_set_style_radius(b, 26, 0);
        lv_obj_set_style_pad_all(b, 30, 0);
        lv_obj_set_style_pad_row(b, 14, 0);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_t *t = lv_label_create(b);
        lv_obj_set_style_text_font(t, aos_font_title, 0);
        lv_obj_set_style_text_color(t, lv_color_hex(0xFFFFFF), 0);
        lv_label_set_text(t, _("Pausa"));
        static const char *const HELP[] = {
            N_("Palanca izquierda: manejar. Apoyá el pulgar donde quieras y movelo."),
            N_("Cruceta derecha: apuntar la torreta. Mientras la tocás, dispara."),
            N_("Cámara (arriba a la derecha): detrás del vehículo, cerca o alta."),
            N_("Con joystick: una palanca maneja, la otra apunta y dispara; A dispara, L y R giran la torreta, B la cámara."),
        };
        for (size_t i = 0; i < sizeof HELP / sizeof HELP[0]; i++) {
            lv_obj_t *l = lv_label_create(b);
            lv_obj_set_width(l, lv_pct(100));
            lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
            lv_obj_set_style_text_font(l, aos_font_body, 0);
            lv_obj_set_style_text_color(l, lv_color_hex(0xD8D4E8), 0);
            lv_label_set_text(l, _(HELP[i]));
        }
        lv_obj_t *row = lv_obj_create(b);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_top(row, 8, 0);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_t *g = lv_label_create(row);
        lv_obj_set_style_text_font(g, aos_font_body, 0);
        lv_obj_set_style_text_color(g, lv_color_hex(0xFFC860), 0);
        lv_label_set_text(g, _("Tocá la pantalla para seguir"));
        lv_obj_t *pb = lv_button_create(row);
        lv_obj_set_style_bg_color(pb, lv_color_hex(0x3A2A6E), 0);
        lv_obj_set_style_radius(pb, 16, 0);
        lv_obj_set_style_pad_hor(pb, 24, 0);
        lv_obj_set_style_pad_ver(pb, 14, 0);
        lv_obj_add_event_cb(pb, planet_cb, LV_EVENT_CLICKED, a);
        lv_obj_t *pl = lv_label_create(pb);
        lv_obj_set_style_text_font(pl, aos_font_body, 0);
        lv_label_set_text(pl, _("Otro planeta"));
    }
    if (!on && a->pause_lbl) {
        lv_obj_delete(a->pause_lbl);
        a->pause_lbl = NULL;
        a->perf_t0 = 0;
    }
}

/* rover_dev.txt in the data folder: "auto" drives by itself (to measure) */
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
#ifdef AOS_SIM_BUILTIN
    if (getenv("RV_AUTO")) a->dev_auto = true;
    if (getenv("RV_STAGE")) a->game.staged = atoi(getenv("RV_STAGE"));
    if (getenv("RV_SHOWCASE")) a->showcase = true;
    if (getenv("RV_CAM")) a->cam_mode = atoi(getenv("RV_CAM"));
    if (getenv("RV_VIEW")) a->view = atoi(getenv("RV_VIEW")) & 1;
#endif
    if (a->dev_auto) aos_hal_log("rover", "development: the rover drives by itself");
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
    if (b == RH_BTN_PAUSE) pause_set(a, !a->paused);
    else view_next(a);
}

/* the sample's: the next planet, from the pause */
static void planet_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    if (a->closing || a->gen_req >= 0) return;
    pause_set(a, false);
    ask_world(a, a->wkind + 1);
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
            if (a->paused) {
                /* the pause's panel is LVGL's: a touch on it goes there */
                f->role = R_BTN;
                f->btn = 0xFF;
                continue;
            }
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
    if (a->closing) return;
    lv_indev_t *indev = lv_indev_active();
    if (!indev) return;
    lv_point_t pt;
    lv_indev_get_point(indev, &pt);
    uint32_t now = lv_tick_get();
    if (a->raw_btn_ms && now - a->raw_btn_ms < 400) return;
    if (a->paused) {
        if (now - a->pause_ms > 400) pause_set(a, false);
        return;
    }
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
        if (aos_pad_pressed(&a->pad, AOS_PAD_START)) button(a, RH_BTN_PAUSE);
        if (aos_pad_pressed(&a->pad, AOS_PAD_B)) {
            if (a->paused) pause_set(a, false);
            else button(a, RH_BTN_VIEW);
        }
    }
    /* a keyboard: WASD drives, the arrows aim and fire, space fires ahead,
     * C the camera, P pauses, M the next planet */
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
        if (key_in(k, n, 0x10) && !key_in(a->keys_prev, a->nkeys_prev, 0x10) && a->gen_req < 0) ask_world(a, a->wkind + 1);
        memcpy(a->keys_prev, k, sizeof k);
        a->nkeys_prev = n;
    }
}

/* --------------------------------------------------------------------------
 * The clock
 * -------------------------------------------------------------------------- */

static void frame_cb(lv_timer_t *t)
{
    app_t *a = (app_t *)lv_timer_get_user_data(t);
    if (a->closing) return;
    uint32_t now = lv_tick_get();
    uint32_t over = aos_ui_overlay() & ~(uint32_t)AOS_UI_OVER_TOAST;
    const uint32_t PAUSING = AOS_UI_OVER_PANEL | AOS_UI_OVER_SWITCHER | AOS_UI_OVER_GESTURE | AOS_UI_OVER_LOCK |
                             AOS_UI_OVER_NOT_FRONT;
    a->hold = over != 0;
    if (over) {
        if ((over & PAUSING) && !a->paused) pause_set(a, true);
        return;
    }
    aos_pad_update(&a->pad, now);
    if (a->boot_press) {
        a->boot_press = false;
        pause_set(a, !a->paused);
    }
    bool loading = a->gen_req >= 0 || !a->world_ok;
    if (loading) {
        load_show(a, true);
        load_update(a);
    } else if (a->load_box) {
        load_show(a, false);
        a->perf_t0 = 0;
    }
    hands(a);
    if (!a->hints_seen && a->drive_t > 5.0f) {
        a->hints_seen = true;
        aos_hal_pref_set_i32("ex_hints", 1);
    }
    if (!loading) present(a);
    if (!loading && !a->paused) perf_log(a);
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
    rvw_free(&a->world);
    rvw_clouds_free();
    rvr_free();
}

static bool app_back(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a) return false;
    if (!a->paused) {
        pause_set(a, true);
        return true;
    }
    return false;
}

static bool app_button(aos_app_t *self, void *inst, int action)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a) return false;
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
    a->W = 426;
    a->H = 240;
    {
        int32_t v;
        a->view = aos_hal_pref_get_i32("ex_cam", &v) && v == 1 ? 1 : 0;
        a->hints_seen = aos_hal_pref_get_i32("ex_hints", &v) && v;
    }
    dev_read(a);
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
    rvt_build(&a->text, a->H);
    rvh_layout(&a->lay, a->W, a->H);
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
    /* development: RV_WORLD=0..2 the planet to open on */
    if (getenv("RV_WORLD")) first = atoi(getenv("RV_WORLD")) % RW_WORLDS;
#endif
    ask_world(a, first);
    a->timer = lv_timer_create(frame_cb, TICK_MS, a);
    aos_hal_display_refresh_request(60);
    aos_hal_log("rover", "ready %dx%d, frames %dx%d | psram free before %u KB, held %u KB", a->SW, a->SH, a->W, a->H,
                (unsigned)(hp / 1024), (unsigned)(rv_mem_used() / 1024));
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
    aos_hal_display_refresh_request(60);
}

static void rover_hide(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (a && !a->paused) pause_set(a, true);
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
