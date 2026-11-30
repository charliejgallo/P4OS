/*
 * PUENTES - build a bridge over a gap and watch whether it holds.
 *
 * Beams of road, wood, steel, cable and hydraulics between joints on a
 * grid, within a budget; "Probar" sends the vehicles across and the
 * physics says whether it holds. Thirty levels in five places.
 *
 * This file is the core: life cycle, the worker that draws the frames, the
 * thread that runs the physics, and which screen is up. The screens are
 * pu_ui.c, the fingers and the gamepad pu_input.c.
 *
 * Threads:
 *   LVGL's task   input, the widgets, the sound, and every 16 ms asks for a
 *                 frame when the worker is free;
 *   the worker    draws it (the landscape again if the camera moved, then
 *                 only the part of the screen that changed) into the buffer
 *                 the canvas is not showing, both cores on the board;
 *   the physics   steps the test at 60 Hz of game time (slower or faster
 *                 as asked) behind a lock; the worker copies it per frame.
 */
#include "pu_app.h"
#include "aos_icon_ops.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
#include "esp_heap_caps.h"
#endif

#define FRAME_MS 16

/* --------------------------------------------------------------------------
 * Memory: PSRAM first
 * -------------------------------------------------------------------------- */

void *pu_alloc(size_t n)
{
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
    void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    void *p = malloc(n);
#endif
    if (p) memset(p, 0, n);
    return p;
}

void pu_free(void *p)
{
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
    if (p) heap_caps_free(p);
#else
    free(p);
#endif
}

/* --------------------------------------------------------------------------
 * The icon: a truss over a gap, in the launcher's own shapes
 * -------------------------------------------------------------------------- */

static const uint8_t PU_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, 0, 26, 76, 14, 0, AIC_C_BG, 120),          /* the water */
    AIC_RECT(AIC_BOTTOM_LEFT, 0, 0, 20, 34, 4, AIC_C_TEXT, 200),    /* the banks */
    AIC_RECT(AIC_BOTTOM_RIGHT, 0, 0, 20, 34, 4, AIC_C_TEXT, 200),
    AIC_RECT(AIC_CENTER, 0, 6, 84, 7, 3, AIC_C_TEXT, 255),          /* the road */
    AIC_RECT(AIC_CENTER, 0, -14, 52, 5, 2, AIC_C_TEXT, 255),        /* the top chord */
    AIC_RECT(AIC_CENTER, -21, -4, 5, 26, 2, AIC_C_TEXT, 255),       /* the posts */
    AIC_RECT(AIC_CENTER, 0, -4, 5, 26, 2, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, 21, -4, 5, 26, 2, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, -32, -4, 22, 5, 2, AIC_C_TEXT, 255),       /* the ends */
    AIC_RECT(AIC_CENTER, 32, -4, 22, 5, 2, AIC_C_TEXT, 255),
    AIC_END
};

/* --------------------------------------------------------------------------
 * The worker
 * -------------------------------------------------------------------------- */

static void box_or(pu_box_t *a, const pu_box_t *b)
{
    if (b->x0 >= b->x1) return;
    if (a->x0 >= a->x1) {
        *a = *b;
        return;
    }
    if (b->x0 < a->x0) a->x0 = b->x0;
    if (b->y0 < a->y0) a->y0 = b->y0;
    if (b->x1 > a->x1) a->x1 = b->x1;
    if (b->y1 > a->y1) a->y1 = b->y1;
}

typedef struct {
    app_t   *a;
    bool     bg;
    pu_box_t box;
} half_job_t;

static void half(void *arg, int part)
{
    half_job_t *j = (half_job_t *)arg;
    app_t *a = j->a;
    if (j->bg) {
        int mid = a->H / 2;
        pu_tgt_t t = { a->bg, a->W, a->H, a->W, 0, part ? mid : 0, a->W, part ? a->H : mid };
        pu_draw_bg(&a->req, &t);
        return;
    }
    int mid = (j->box.y0 + j->box.y1) / 2;
    pu_tgt_t t = { a->fb[a->target], a->W, a->H, a->W, j->box.x0, part ? mid : j->box.y0, j->box.x1,
                   part ? j->box.y1 : mid };
    pu_copy(&t, a->bg, t.cx0, t.cy0, t.cx1, t.cy1);
    pu_draw_fg(&a->req, &t);
}

static void split(half_job_t *j)
{
    if (!aos_hal_worker_split(half, j)) {
        half(j, 0);
        half(j, 1);
    }
}

static void render(app_t *a)
{
    pu_view_t *v = &a->req;
    pu_box_t full = { 0, 0, a->W, a->H };
    pu_box_t box = full;
    if (v->mode != PU_VIEW_EDIT) {
        pua_sim_lock(a);
        memcpy(a->vsim, a->sim, sizeof(pu_sim_t));
        pua_sim_unlock(a);
        v->sim = a->vsim;
    } else {
        v->des = &a->req_des;
    }
    if (!a->req_bg) {
        pu_box_t b;
        if (pu_draw_fg_box(v, &b.x0, &b.y0, &b.x1, &b.y1)) box = b;
        else box.x0 = box.x1 = 0;
    }
    uint64_t t0 = aos_hal_uptime_us();
    half_job_t j = { a, true, full };
    if (a->req_bg) {
        split(&j);
        a->stale[0] = a->stale[1] = full;
    }
    uint64_t t1 = aos_hal_uptime_us();
    j.bg = false;
    j.box = box;
    box_or(&j.box, &a->stale[a->target]);
    if (j.box.x0 < j.box.x1) split(&j);
    a->stale[a->target] = box;
    a->req_box = box;
    if (a->req_bg) a->req_box = full;
    uint64_t t2 = aos_hal_uptime_us();
    a->bg_us = (uint32_t)(t1 - t0);
    a->draw_us = (uint32_t)(t2 - t0);
}

static void worker_fn(void *arg)
{
    app_t *a = (app_t *)arg;
    while (!aos_hal_worker_should_stop()) {
        if (__atomic_load_n(&a->job, __ATOMIC_ACQUIRE) == JOB_RENDER) {
            render(a);
            __atomic_store_n(&a->job, JOB_DONE, __ATOMIC_RELEASE);
        } else {
            aos_hal_worker_sleep(2);
        }
    }
}

/* --------------------------------------------------------------------------
 * The physics' thread
 * -------------------------------------------------------------------------- */

static void *s_mtx;

void pua_sim_lock(app_t *a)
{
    (void)a;
    aos_hal_mutex_lock(s_mtx);
}

void pua_sim_unlock(app_t *a)
{
    (void)a;
    aos_hal_mutex_unlock(s_mtx);
}

static void phys_fn(void *arg)
{
    app_t *a = (app_t *)arg;
    uint64_t last = aos_hal_uptime_us();
    float acc = 0;
    const float step = 1.0f / PU_HZ;
    while (!a->ph_stop) {
        uint64_t now = aos_hal_uptime_us();
        float dt = (float)(uint32_t)(now - last) * 1e-6f;
        last = now;
        if (dt > 0.1f) dt = 0.1f;
        if (a->ph_run) {
            acc += dt * a->speed;
            int n = 0;
            while (acc >= step && n < 4 && !a->ph_stop) {
                aos_hal_mutex_lock(s_mtx);
                uint64_t t0 = aos_hal_uptime_us();
                pu_sim_step(a->sim);
                a->ph_us += (uint32_t)(aos_hal_uptime_us() - t0);
                a->ph_steps++;
                aos_hal_mutex_unlock(s_mtx);
                acc -= step;
                n++;
            }
            if (n == 4) acc = 0;
        } else {
            acc = 0;
        }
        aos_hal_sleep_ms(4);
    }
    a->ph_alive = false;
}

/* --------------------------------------------------------------------------
 * Frames
 * -------------------------------------------------------------------------- */

void pua_redraw(app_t *a, bool landscape_too)
{
    a->dirty = true;
    if (landscape_too) a->bg_dirty = true;
}

static void fill_req(app_t *a)
{
    pu_view_t *v = &a->req;
    memset(v, 0, sizeof *v);
    v->cam = a->cam;
    v->L = a->L;
    v->ter = &a->ter;
    v->t = (float)(aos_hal_uptime_ms() % 1000000) / 1000.0f;
    v->hl_beam = v->hl_node = -1;
    if (a->screen == SC_EDIT) {
        v->mode = PU_VIEW_EDIT;
        a->req_des = a->des;
        v->des = &a->req_des;
        v->grid = true;
        v->fine = a->save.fine;
        v->drag = a->dragging;
        v->dmat = a->mat;
        v->dgx0 = a->dgx0;
        v->dgy0 = a->dgy0;
        v->dgx1 = a->dgx1;
        v->dgy1 = a->dgy1;
        v->dbad = a->dbad;
        v->del_mode = a->del_mode;
        v->hl_beam = a->hl_beam;
        v->hl_node = a->hl_node;
        v->cursor = a->cursor_on;
        v->curx = a->curx;
        v->cury = a->cury;
    } else {
        v->mode = a->screen == SC_TEST ? PU_VIEW_TEST : PU_VIEW_TITLE;
        v->stress = a->screen == SC_TEST && a->save.stress;
        v->des = &a->des;
    }
}

static void perf(app_t *a, uint32_t now)
{
    a->perf_frames++;
    a->perf_draw += a->draw_us;
    a->perf_bg += a->req_bg ? a->bg_us : 0;
    uint32_t el = now - a->perf_t0;
    if (el < 5000) return;
    unsigned n = a->perf_frames ? a->perf_frames : 1;
    unsigned steps = a->ph_steps ? a->ph_steps : 1;
    aos_hal_log(PU_TAG, "%.1f fps %dx%d, a frame %u.%u ms (landscape %u ms in all), physics %u us a step (%u steps), box %dx%d",
                a->perf_frames * 1000.0f / el, a->W, a->H, (unsigned)(a->perf_draw / n / 1000),
                (unsigned)(a->perf_draw / n / 100 % 10), (unsigned)(a->perf_bg / 1000), (unsigned)(a->ph_us / steps),
                (unsigned)a->ph_steps, a->last.x1 - a->last.x0, a->last.y1 - a->last.y0);
    a->perf_t0 = now;
    a->perf_frames = 0;
    a->perf_draw = a->perf_bg = 0;
    a->ph_us = a->ph_steps = 0;
}

static bool animating(app_t *a)
{
    return a->screen == SC_TEST || a->screen == SC_TITLE || a->screen == SC_LEVELS;
}

static void push_frames(app_t *a, uint32_t now)
{
    int job = __atomic_load_n(&a->job, __ATOMIC_ACQUIRE);
    if (job == JOB_DONE) {
        a->shown = a->target;
        lv_canvas_set_buffer(a->canvas, a->fb[a->shown], a->W, a->H, LV_COLOR_FORMAT_RGB565);
        pu_box_t inv = a->req_box;
        box_or(&inv, &a->last);
        a->last = a->req_box;
        if (inv.x0 < inv.x1) {
            lv_area_t ar;
            lv_obj_get_coords(a->canvas, &ar);
            lv_area_t r = { (int32_t)(ar.x1 + inv.x0), (int32_t)(ar.y1 + inv.y0), (int32_t)(ar.x1 + inv.x1 - 1),
                            (int32_t)(ar.y1 + inv.y1 - 1) };
            lv_obj_invalidate_area(a->canvas, &r);
        }
        perf(a, now);
        __atomic_store_n(&a->job, JOB_IDLE, __ATOMIC_RELEASE);
        job = JOB_IDLE;
    }
    if (job != JOB_IDLE) return;
    if (!a->dirty && !a->bg_dirty && !animating(a)) return;
    fill_req(a);
    a->req_bg = a->bg_dirty;
    a->dirty = a->bg_dirty = false;
    a->target = a->shown ^ 1;
    if (a->worker_ok) {
        __atomic_store_n(&a->job, JOB_RENDER, __ATOMIC_RELEASE);
    } else {
        render(a);
        __atomic_store_n(&a->job, JOB_DONE, __ATOMIC_RELEASE);
    }
}

/* --------------------------------------------------------------------------
 * Levels, tests, the title's bridge
 * -------------------------------------------------------------------------- */

void pua_cam_fit(app_t *a)
{
    const pu_level_t *L = a->L;
    float x0 = -3.5f, x1 = L->span + 3.5f;
    float ylo = (L->yr < 0 ? L->yr : 0) - 6.5f, yhi = 4.0f;
    for (int i = 0; i < a->ter.nanch; i++) {
        if (a->ter.ay[i] * 0.5f + 2.0f > yhi) yhi = a->ter.ay[i] * 0.5f + 2.0f;
    }
    if (L->mast && L->water + L->mast * 0.5f + 1.0f > yhi) yhi = L->water + L->mast * 0.5f + 1.0f;
    int avail = a->H - a->top_h - a->bot_h;
    float s = a->W / (x1 - x0);
    if (s * (yhi - ylo) > avail) s = avail / (yhi - ylo);
    if (s > 120) s = 120;
    a->cam.W = a->W;
    a->cam.H = a->H;
    a->cam.s = s;
    a->cam.cx = (x0 + x1) * 0.5f;
    float mid = a->top_h + avail * 0.5f;
    a->cam.cy = (ylo + yhi) * 0.5f + (a->H * 0.5f - mid) / s;
    a->cam_tx = a->cam.cx;
    a->cam_ty = a->cam.cy;
    a->cam_ts = a->cam.s;
    pua_redraw(a, true);
}

void pua_level_open(app_t *a, int level)
{
    a->level = level;
    a->L = &PU_LEVEL[level];
    pu_terrain_build(a->L, &a->ter);
    if (!pus_design_load(level, &a->des, &a->ter)) pu_design_init(&a->des, &a->ter);
    a->nundo = 0;
    a->mat = PU_ROAD;
    a->del_mode = false;
    a->dragging = false;
    a->cursor_on = false;
    a->curx = 0;
    a->cury = 0;
    a->save.world = (uint8_t)(level / PU_PER_WORLD);
}

void pua_test_start(app_t *a)
{
    pus_design_store(a->level, &a->des);
    pua_sim_lock(a);
    pu_sim_build(a->sim, a->L, &a->des);
    pua_sim_unlock(a);
    a->seen_breaks = a->seen_splash = 0;
    a->result = PU_RUN;
    a->result_up = false;
    a->speed = 1.0f;
    a->ph_run = true;
    a->demo = false;
    if (a->L->veh[0] == PU_V_LOCO) pu_snd_play(PU_SND_HORN, 0);
    if (a->L->mast) pu_snd_play(PU_SND_BOAT, 0);
}

void pua_test_stop(app_t *a)
{
    a->ph_run = false;
    pu_snd_engine(0, 0, 0);
    pu_snd_strain(0, 0);
}

/* The title's bridge: a truss under a road on the second level, a car on it */
void pua_demo(app_t *a)
{
    pua_level_open(a, 1);
    pu_design_t *d = &a->des;
    pu_design_init(d, &a->ter);
    const pu_level_t *L = a->L;
    int n = L->span / 2;
    for (int i = 0; i < n; i++) {
        int x0 = i * 4, x1 = (i + 1) * 4;
        float u = ((x0 + 2) * 0.5f - L->span * 0.5f) / (L->span * 0.5f);
        int h = 2 + (int)(3.0f * (1.0f - u * u) + 0.5f);     /* half metres: 1 to 2.5 m deep */
        pu_design_add(d, L, &a->ter, x0, 0, x1, 0, PU_ROAD);
        pu_design_add(d, L, &a->ter, x0, 0, x0 + 2, -h, PU_WOOD);
        pu_design_add(d, L, &a->ter, x0 + 2, -h, x1, 0, PU_WOOD);
    }
    for (int i = 1; i < n; i++) {
        int k0 = -1, k1 = -1;
        for (int q = 0; q < d->nn; q++) {
            if (d->gx[q] == i * 4 - 2 && d->gy[q] < 0) k0 = q;
            if (d->gx[q] == i * 4 + 2 && d->gy[q] < 0) k1 = q;
        }
        if (k0 >= 0 && k1 >= 0) pu_design_add(d, L, &a->ter, d->gx[k0], d->gy[k0], d->gx[k1], d->gy[k1], PU_STEEL);
    }
    pua_sim_lock(a);
    pu_sim_build(a->sim, a->L, &a->des);
    pua_sim_unlock(a);
    a->speed = 1.0f;
    a->ph_run = true;
    a->demo = true;
}

/* --------------------------------------------------------------------------
 * The frame
 * -------------------------------------------------------------------------- */

static bool app_back(aos_app_t *self, void *inst);
static volatile int s_button;

static void frame_cb(lv_timer_t *t)
{
    app_t *a = (app_t *)lv_timer_get_user_data(t);
    if (a->closing) return;
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (!a->perf_t0) a->perf_t0 = now;
    pu_snd_pump();
    if (aos_ui_overlay() & ~(uint32_t)AOS_UI_OVER_TOAST) {
        if (a->ph_run) a->speed = 0;
        return;
    }
    if (a->screen == SC_TEST && a->speed == 0) a->speed = 1;
    if (a->demo && a->speed == 0) a->speed = 1;
    if (s_button) {
        s_button = 0;
        app_back(a->self, a);
    }
    pui_pad(a);
    if (a->screen == SC_TEST) pui_test_tick(a);
    if (a->screen == SC_TITLE && a->demo) {
        /* the title's car crosses again and again */
        pua_sim_lock(a);
        bool again = a->sim->state != PU_RUN && a->sim->t - a->sim->end_t > 2.5f;
        if (again) pu_sim_build(a->sim, a->L, &a->des);
        pua_sim_unlock(a);
    }
    push_frames(a, now);
    a->last_ms = now;
}

/* --------------------------------------------------------------------------
 * Life cycle
 * -------------------------------------------------------------------------- */

static void free_bufs(app_t *a)
{
    pu_free(a->fb[0]);
    pu_free(a->fb[1]);
    pu_free(a->bg);
    pu_free(a->sim);
    pu_free(a->vsim);
    pu_free(a->undo);
    a->fb[0] = a->fb[1] = a->bg = NULL;
    a->sim = a->vsim = NULL;
    a->undo = NULL;
}

static bool alloc_bufs(app_t *a)
{
    size_t px = (size_t)a->W * a->H;
    a->fb[0] = (uint16_t *)pu_alloc(px * 2);
    a->fb[1] = (uint16_t *)pu_alloc(px * 2);
    a->bg = (uint16_t *)pu_alloc(px * 2);
    if (!a->sim) a->sim = (pu_sim_t *)pu_alloc(sizeof(pu_sim_t));
    if (!a->vsim) a->vsim = (pu_sim_t *)pu_alloc(sizeof(pu_sim_t));
    if (!a->undo) a->undo = (pu_design_t *)pu_alloc(sizeof(pu_design_t) * PU_UNDO);
    return a->fb[0] && a->fb[1] && a->bg && a->sim && a->vsim && a->undo;
}

static void build_all(app_t *a)
{
    lv_obj_t *root = a->root;
    lv_obj_update_layout(root);
    a->W = lv_obj_get_width(root);
    a->H = lv_obj_get_height(root);
    bool land = a->W > a->H;
    a->top_h = land ? 96 : 110;
    a->bot_h = land ? 112 : 230;
    lv_obj_set_style_bg_color(root, lv_color_hex(0x203040), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    a->canvas = lv_canvas_create(root);
    lv_canvas_set_buffer(a->canvas, a->fb[a->shown], a->W, a->H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(a->canvas, 0, 0);
    lv_obj_remove_flag(a->canvas, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    pin_attach(a);
    a->ui = NULL;
    a->stale[0] = a->stale[1] = (pu_box_t){ 0, 0, a->W, a->H };
    a->last = (pu_box_t){ 0, 0, a->W, a->H };
}

static bool app_resize(aos_app_t *self, void *inst, lv_obj_t *root)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a || a->closing) return false;
    for (int i = 0; i < 400 && __atomic_load_n(&a->job, __ATOMIC_ACQUIRE) == JOB_RENDER; i++) aos_hal_sleep_ms(5);
    if (__atomic_load_n(&a->job, __ATOMIC_ACQUIRE) == JOB_RENDER) return false;
    __atomic_store_n(&a->job, JOB_IDLE, __ATOMIC_RELEASE);
    a->root = root;
    lv_obj_clean(root);
    a->ui = NULL;
    a->panel = NULL;
    /* the same pixels, turned: the buffers keep their size */
    build_all(a);
    if (a->L) pua_cam_fit(a);
    pui_screen(a, a->screen);
    pua_redraw(a, true);
    aos_hal_log(PU_TAG, "the screen turned: %dx%d", a->W, a->H);
    return true;
}

static bool app_back(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a) return false;
    switch (a->screen) {
    case SC_TITLE:
        return false;
    case SC_LEVELS:
        pui_screen(a, SC_TITLE);
        return true;
    case SC_EDIT:
        pus_design_store(a->level, &a->des);
        pui_screen(a, SC_LEVELS);
        return true;
    case SC_TEST:
        pua_test_stop(a);
        pui_screen(a, SC_EDIT);
        return true;
    }
    return false;
}

static bool app_button(aos_app_t *self, void *inst, int action)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a || action != AOS_BUTTON_CLICK || a->screen == SC_TITLE) return false;
    /* BOOT is "back" inside the game, acted on in the next frame */
    s_button = 1;
    return true;
}

static void *app_create(aos_app_t *self, lv_obj_t *root)
{
    app_t *a = (app_t *)lv_malloc_zeroed(sizeof(app_t));
    if (!a) return NULL;
    a->self = self;
    a->root = root;
    if (!s_mtx) s_mtx = aos_hal_mutex_create();
    lv_obj_update_layout(root);
    int w = lv_obj_get_width(root), h = lv_obj_get_height(root);
    /* buffers for the bigger of the two orientations' areas (the same) */
    a->W = w;
    a->H = h;
    if (!s_mtx || !alloc_bufs(a)) {
        aos_hal_log(PU_TAG, "out of memory");
        free_bufs(a);
        lv_free(a);
        return NULL;
    }
    pus_load(&a->save);
    pu_snd_enable(a->save.sound);
    pu_snd_open();
    pui_stars_init();
    a->speed = 1;
    build_all(a);
    a->ph_alive = true;
    if (!aos_hal_thread_start("puentes-fis", phys_fn, a, 24 * 1024, 3)) {
        a->ph_alive = false;
        aos_hal_log(PU_TAG, "no physics thread");
    }
    a->worker_ok = aos_hal_worker_start_on("puentes", worker_fn, a, 16 * 1024, 0, 3);
    if (!a->worker_ok) aos_hal_log(PU_TAG, "no worker: drawing in LVGL's task");
    pua_demo(a);
    pua_cam_fit(a);
    pui_screen(a, SC_TITLE);
    a->timer = lv_timer_create(frame_cb, FRAME_MS, a);
    aos_hal_log(PU_TAG, "ready %dx%d, %u KB of PSRAM held", a->W, a->H,
                (unsigned)((a->W * a->H * 6 + sizeof(pu_sim_t) * 2 + sizeof(pu_design_t) * PU_UNDO) / 1024));
#ifdef AOS_SIM_BUILTIN
    /* development: PU_LEVEL=n opens the builder there, PU_TEST=1 tests it
     * at once, PU_SCREEN=levels the list */
    const char *e = getenv("PU_LEVEL");
    if (e && e[0]) {
        pua_test_stop(a);
        pua_level_open(a, atoi(e) % PU_LEVELS);
        pua_cam_fit(a);
        pui_screen(a, SC_EDIT);
        if (getenv("PU_TEST")) {
            pua_test_start(a);
            pui_screen(a, SC_TEST);
        }
    }
    e = getenv("PU_SCREEN");
    if (e && e[0] == 'l') pui_screen(a, SC_LEVELS);
#endif
    return a;
}

static void app_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a) return;
    a->closing = true;
    if (a->timer) lv_timer_delete(a->timer);
    if (a->worker_ok) aos_hal_worker_stop();
    a->ph_stop = true;
    for (int i = 0; i < 600 && a->ph_alive; i++) aos_hal_sleep_ms(5);
    if (a->screen == SC_EDIT || a->screen == SC_TEST) pus_design_store(a->level, &a->des);
    pus_store(&a->save);
    pu_snd_close();
    if (a->root) lv_obj_clean(a->root);
    pui_free();
    if (!a->ph_alive) {
        free_bufs(a);
        lv_free(a);
    } else {
        /* the thread is still in a step: leave it its memory rather than crash */
        aos_hal_log(PU_TAG, "the physics thread did not stop");
    }
}

static void app_show(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a) return;
    pu_snd_open();
    pua_redraw(a, true);
}

static void app_hide(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a) return;
    pu_snd_close();
    if (a->screen == SC_EDIT || a->screen == SC_TEST) pus_design_store(a->level, &a->des);
    pus_store(&a->save);
}

static bool puentes_init(aos_app_t *app)
{
    app->desc.id       = "demo.puentes";
    app->desc.name     = "Puentes";
    app->desc.icon     = LV_SYMBOL_SHUFFLE;
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0xF2A33A;
    app->desc.color_b  = 0x2F6FB8;
    app->desc.order    = 168;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN | AOS_APP_FLAG_NO_SWIPE |
                         AOS_APP_FLAG_LONG_DRAG;
    aos_icon_set_ops(app, PU_ICON, sizeof PU_ICON);
    app->create  = app_create;
    app->destroy = app_destroy;
    app->show    = app_show;
    app->hide    = app_hide;
    app->back    = app_back;
    app->button  = app_button;
    app->resize  = app_resize;
    return true;
}

AOS_APP_ENTRY(puentes_init);
