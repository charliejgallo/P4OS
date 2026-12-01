/*
 * GOLFITO - minigolf on six themed courses
 *
 * A tropical bay, a candy kingdom, a jungle temple, a space station, a fair
 * at night and a deep reef: six holes each, with curves, ramps and
 * terraces, bridges and tunnels, windmills, turnstiles, pendulums and
 * sliders, bumpers, magnets, portals, boost pads, water and sand. One to
 * four players on the same board, a scorecard, stars and records.
 *
 * The hole is painted once (gt_bake.c, gt_props.c) into a picture larger
 * than the screen, seen from above and a little from the front; every
 * frame the window the camera looks at is copied into the panel's free
 * buffer and the moving things, the ball and the HUD go over it
 * (gt_scene.c), then the buffer is flipped. The physics is gt_phys.c.
 *
 * Threads: the app's worker (core 0) plays the game (the ball in steps of
 * 1/480 s, the phases, the camera) and draws each frame; LVGL's thread
 * reads the fingers and the pads into the shared state, draws the HUD's
 * sprites when what they say changes, and owns the menus and the panels.
 * While a panel is over the game the worker holds and LVGL shows the last
 * frame from a canvas. The sound has its own thread (gt_snd.c).
 */
#include "gt_app.h"
#include "gt_fast.h"
#include "gt_mem.h"
#include "gt_snd.h"
#include "gt_theme.h"

#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PI_F         3.14159265f
#define FRAME_MS     16
#define PERF_MS      5000
#define WORKER_STACK (24 * 1024)
#define PANEL_W      720
#define PANEL_H      1280

gt_app_t *gt_A;

extern void lv_image_cache_drop(const void *src);

uint32_t gt_bake_now_ms(void)
{
    return (uint32_t)aos_hal_uptime_ms();
}

static const uint32_t BALL_COL[GT_PLAYERS] = { 0xFFFFFF, 0xFF4F6E, 0x3FA8FF, 0xFFD23F };

/* ---- the settings and the records ----------------------------------------------------------------- */

static void prefs_path(char *p, size_t n)
{
    const char *d = aos_hal_path_data();
    snprintf(p, n, "%.120s/golfito.txt", d ? d : ".");
}

static void prefs_load(gt_app_t *a)
{
    a->sound = true;
    a->guide_on = true;
    a->players_pref = 1;
    for (int i = 0; i < GT_COURSES; i++) {
        a->best[i] = 0;
        a->stars[i] = 0;
    }
    char p[160];
    prefs_path(p, sizeof p);
    FILE *f = fopen(p, "rb");
    if (!f) return;
    char line[64];
    while (fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        int v = atoi(eq + 1);
        if (!strcmp(line, "sonido")) a->sound = v != 0;
        else if (!strcmp(line, "guia")) a->guide_on = v != 0;
        else if (!strcmp(line, "jugadores")) a->players_pref = v >= 1 && v <= GT_PLAYERS ? v : 1;
        else if (!strcmp(line, "hoyos_en_uno")) a->aces = v;
        else if (line[0] == 'c' && line[1] >= '1' && line[1] <= '6' && line[2] == '_') {
            int c = line[1] - '1';
            if (!strcmp(line + 3, "mejor")) a->best[c] = v;
            else if (!strcmp(line + 3, "estrellas")) a->stars[c] = v;
        }
    }
    fclose(f);
}

void gt_prefs_save(gt_app_t *a)
{
    char p[160];
    prefs_path(p, sizeof p);
    FILE *f = fopen(p, "wb");
    if (!f) return;
    char line[48];
    snprintf(line, sizeof line, "sonido=%d\n", a->sound ? 1 : 0);
    fputs(line, f);
    snprintf(line, sizeof line, "guia=%d\n", a->guide_on ? 1 : 0);
    fputs(line, f);
    snprintf(line, sizeof line, "jugadores=%d\n", a->players_pref);
    fputs(line, f);
    snprintf(line, sizeof line, "hoyos_en_uno=%d\n", a->aces);
    fputs(line, f);
    for (int c = 0; c < GT_COURSES; c++) {
        snprintf(line, sizeof line, "c%d_mejor=%d\n", c + 1, a->best[c]);
        fputs(line, f);
        snprintf(line, sizeof line, "c%d_estrellas=%d\n", c + 1, a->stars[c]);
        fputs(line, f);
    }
    fclose(f);
}

/* ---- the picture and the screen ------------------------------------------------------------------- */

/* how the panel's free buffer maps the screen, for a rotation */
static void panel_surf(gt_surf_t *s, uint16_t *px, int rot)
{
    memset(s, 0, sizeof *s);
    s->px = px;
    switch (rot) {
    case 90:
        s->w = PANEL_H;
        s->h = PANEL_W;
        s->base = PANEL_W - 1;
        s->sx = PANEL_W;
        s->sy = -1;
        break;
    case 270:
        s->w = PANEL_H;
        s->h = PANEL_W;
        s->base = (PANEL_H - 1) * PANEL_W;
        s->sx = -PANEL_W;
        s->sy = 1;
        break;
    case 180:
        s->w = PANEL_W;
        s->h = PANEL_H;
        s->base = PANEL_H * PANEL_W - 1;
        s->sx = -1;
        s->sy = -PANEL_W;
        break;
    default:
        s->w = PANEL_W;
        s->h = PANEL_H;
        s->base = 0;
        s->sx = 1;
        s->sy = PANEL_W;
        break;
    }
}

/* the hole's picture laid out as the panel is, so the camera's window is
 * one block of memory (flip), or as the screen is (the canvas) */
static void img_surf(gt_app_t *a, gt_surf_t *s, int vw, int vh, bool panel)
{
    s->w = vw;
    s->h = vh;
    s->px = (uint16_t *)a->img_mem;
    s->dep = a->img_mem + (size_t)vw * vh * 2;
    if (!panel) {
        s->base = 0;
        s->sx = 1;
        s->sy = vw;
        return;
    }
    switch (a->rot) {
    case 90:
        s->base = PANEL_W - 1;
        s->sx = PANEL_W;
        s->sy = -1;
        break;
    case 270:
        s->base = (vw - 1) * PANEL_W;
        s->sx = -PANEL_W;
        s->sy = 1;
        break;
    case 180:
        s->base = (vh - 1) * PANEL_W + PANEL_W - 1;
        s->sx = -1;
        s->sy = -PANEL_W;
        break;
    default:
        s->base = 0;
        s->sx = 1;
        s->sy = vw;
        break;
    }
}

static bool flip_possible(gt_app_t *a)
{
    if (!aos_hal_display_back()) return false;
    if (a->land) return a->sw == PANEL_H && a->sh == PANEL_W && (a->rot == 90 || a->rot == 270);
    return a->sw == PANEL_W && a->sh == PANEL_H && (a->rot == 0 || a->rot == 180);
}

typedef struct {
    uint16_t *dst;
    const uint16_t *src;
    size_t n;
} copy_t;

static void copy_half(void *arg, int part)
{
    copy_t *c = (copy_t *)arg;
    size_t h = c->n / 2;
    if (part == 0) memcpy(c->dst, c->src, h * 2);
    else memcpy(c->dst + h, c->src + h, (c->n - h) * 2);
}

/* where the camera's window starts in the picture laid out as the panel */
static size_t window_off(gt_app_t *a)
{
    const gt_surf_t *img = &a->bk.img;
    int cx = (int)a->camx, cy = (int)a->camy;
    switch (a->rot) {
    case 90: return (size_t)cx * PANEL_W;
    case 270: return (size_t)(img->w - a->sw - cx) * PANEL_W;
    case 180: return (size_t)(img->h - a->sh - cy) * PANEL_W;
    default: return (size_t)cy * PANEL_W;
    }
}

/* the camera's whole window of the picture into the frame, under the bar */
static void copy_window(gt_app_t *a, gt_surf_t *dst, bool panel, bool split)
{
    const gt_surf_t *img = &a->bk.img;
    int cx = (int)a->camx, cy = (int)a->camy;
    if (panel) {
        const uint16_t *src = img->px + window_off(a);
        if (a->rot == 0 &&
            aos_hal_display_blit_into(dst->px, 0, GT_BAR, a->sw, a->sh - GT_BAR, src + (size_t)GT_BAR * PANEL_W))
            return;
        copy_t c = { dst->px, src, (size_t)PANEL_W * PANEL_H };
        if (!(split && aos_hal_worker_split(copy_half, &c))) memcpy(dst->px, src, c.n * 2);
        return;
    }
    if (img->sx == 1 && dst->sx == 1) {
        for (int y = GT_BAR; y < a->sh; y++)
            memcpy(dst->px + gt_idx(dst, 0, y), img->px + gt_idx(img, cx, y + cy), (size_t)a->sw * 2);
        return;
    }
    for (int y = GT_BAR; y < a->sh; y++)
        for (int x = 0; x < a->sw; x++) dst->px[gt_idx(dst, x, y)] = img->px[gt_idx(img, x + cx, y + cy)];
}

/* one tile of the picture back into the frame (what was drawn over it goes) */
static void restore_tile(gt_app_t *a, gt_surf_t *dst, int tx, int ty)
{
    const gt_surf_t *img = &a->bk.img;
    int cx = (int)a->camx, cy = (int)a->camy;
    int x0 = tx * GT_TILE, y0 = ty * GT_TILE, x1 = x0 + GT_TILE, y1 = y0 + GT_TILE;
    if (y0 < GT_BAR) y0 = GT_BAR;
    if (x1 > a->sw) x1 = a->sw;
    if (y1 > a->sh) y1 = a->sh;
    if (img->sx == 1 && dst->sx == 1) {
        for (int y = y0; y < y1; y++)
            memcpy(dst->px + gt_idx(dst, x0, y), img->px + gt_idx(img, x0 + cx, y + cy), (size_t)(x1 - x0) * 2);
        return;
    }
    if (img->sy == 1 && dst->sy == 1) {
        /* lying down, the picture as the panel: a screen column is a panel row */
        for (int x = x0; x < x1; x++)
            memcpy(dst->px + gt_idx(dst, x, y0), img->px + gt_idx(img, x + cx, y0 + cy), (size_t)(y1 - y0) * 2);
        return;
    }
    if (img->sy == -1 && dst->sy == -1) {
        for (int x = x0; x < x1; x++)
            memcpy(dst->px + gt_idx(dst, x, y1 - 1), img->px + gt_idx(img, x + cx, y1 - 1 + cy), (size_t)(y1 - y0) * 2);
        return;
    }
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) dst->px[gt_idx(dst, x, y)] = img->px[gt_idx(img, x + cx, y + cy)];
}

/* ---- the frame ------------------------------------------------------------------------------------------ */

/* the bar on top: opaque, drawn only when it changed or the buffer lost it */
static void bar_over(gt_app_t *a, gt_surf_t *dst)
{
    gt_dc_t dc;
    gt_dc_init(&dc, dst);
    aos_hal_mutex_lock(a->spr_mx);
    gt_spr_t *t = &a->spr[SPR_TOP];
    if (t->ok) gt_blit_565a(&dc, t->x, t->y, t->w, t->h, t->c16, t->a8, t->span, 255);
    aos_hal_mutex_unlock(a->spr_mx);
}

/* the banner and the hint, over the green while they are up */
static void hud_over(gt_app_t *a, gt_surf_t *dst)
{
    gt_dc_t dc;
    gt_dc_init(&dc, dst);
    dc.cy0 = GT_BAR;
    aos_hal_mutex_lock(a->spr_mx);
    gt_spr_t *h = &a->spr[SPR_HINT];
    if (h->ok && a->phase == PH_AIM && !a->hint_done && a->nplayers > 0) {
        dc.sig = h->ver;
        gt_blit_565a(&dc, h->x, h->y, h->w, h->h, h->c16, h->a8, h->span, (int)(200 + 55 * sinf(a->anim * 3)));
    }
    gt_spr_t *b = &a->spr[SPR_BANNER];
    if (b->ok && a->banner_t >= 0 && b->gen == a->banner_gen) {
        float bt = a->banner_t;
        int al = bt < 0.2f ? (int)(bt / 0.2f * 255) : (bt > 2.0f ? (int)((2.4f - bt) / 0.4f * 255) : 255);
        if (al > 0) {
            int dy = bt < 0.2f ? (int)((0.2f - bt) * 120) : 0;
            dc.sig = b->ver;
            gt_blit_565a(&dc, b->x, b->y + dy, b->w, b->h, b->c16, b->a8, b->span, al > 255 ? 255 : al);
        }
    }
    aos_hal_mutex_unlock(a->spr_mx);
}

static void scene_draw(gt_app_t *a, gt_surf_t *dst)
{
    gt_frame_t f;
    memset(&f, 0, sizeof f);
    f.w = &a->world;
    f.bk = &a->bk;
    f.th = &gt_themes[a->hole.theme % GT_TH_COUNT];
    f.t = a->world.t;
    f.anim = a->anim;
    f.camx = (int)a->camx;
    f.camy = (int)a->camy;
    f.dst = dst;
    f.fx = &a->fx;
    f.clip_top = GT_BAR;
    f.nball = a->nplayers;
    f.active = a->cur;
    for (int i = 0; i < a->nplayers; i++) {
        const gt_player_t *p = &a->pl[i];
        gt_ballview_t *b = &f.ball[i];
        b->x = p->ball.x;
        b->y = p->ball.y;
        b->z = p->ball.z;
        b->vx = p->ball.vx;
        b->vy = p->ball.vy;
        b->roll = p->ball.roll;
        b->cup_t = p->ball.cup_t;
        b->state = p->ball.state;
        b->col = p->col;
        b->dim = i != a->cur;
        b->show = !(p->holed && i != a->cur) && p->ball.state != GT_B_SPLASH && !(a->phase == PH_INTRO && i != a->cur);
    }
    f.aiming = a->phase == PH_AIM && (a->drag || a->pad_aim) && a->pl[a->cur].ball.state == GT_B_REST && a->aim_pow > 0.02f;
    if (f.aiming) {
        f.aim_ang = a->aim_ang;
        f.aim_pow = a->aim_pow;
        f.nguide = a->guide_on ? a->nguide : 0;
        memcpy(f.guide, a->guide, sizeof f.guide);
        f.finger = a->drag;
        f.fx_ = a->dx1;
        f.fy_ = a->dy1;
    }
    f.cup_glow = a->phase == PH_HOLED ? (1.0f - a->phase_t / 2.4f) : 0;
    gt_scene_draw(&f);
}

/* ---- presenting: the three buffers and what each one still holds ------------------------------------
 *
 * The panel has three buffers that take turns. Copying the camera's whole
 * window into the free one every frame was 31 ms on the board, and the
 * PSRAM it reads is the one the panel refreshes from. So each frame is
 * first "drawn" without drawing: the tiles of 32x32 that every drawing
 * would touch are marked. A buffer keeps the marks of the frame it holds;
 * putting the new frame in it means copying back from the picture the
 * tiles of the old frame and of the new one, and drawing. The whole window
 * is copied only when the camera moved, when the buffer is not the one we
 * think (aos_hal_display_back_age) or when LVGL drew into it. The bar on top
 * is opaque and drawn when it changed or the buffer is new to it.
 * In the simulator three buffers of our own play the panel's. */

#if defined(AOS_SIM) || defined(AOS_SIM_BUILTIN)
#define OWN_BUFS 3
#else
#define OWN_BUFS 1
#endif

static void present_free(gt_app_t *a)
{
    GT_FREE(a->rec);
    GT_FREE(a->upd);
    a->rec = NULL;
    a->upd = NULL;
    for (int i = 0; i < 3; i++) {
        GT_FREE(a->pb[i].mask);
        a->pb[i].mask = NULL;
        a->pb[i].ok = false;
        a->pb[i].buf = NULL;
        if (i < OWN_BUFS && OWN_BUFS > 1) GT_FREE(a->own[i]);
        a->own[i] = NULL;
    }
}

/* the tiles' marks, and in the simulator the three buffers that play the panel's */
static bool present_alloc(gt_app_t *a)
{
    present_free(a);
    a->tw = (a->sw + GT_TILE - 1) / GT_TILE;
    a->th = (a->sh + GT_TILE - 1) / GT_TILE;
    size_t nt = (size_t)a->tw * a->th;
    a->rec = (uint32_t *)GT_MALLOC(nt * 4);
    a->upd = (uint8_t *)GT_MALLOC(nt);
    bool ok = a->rec && a->upd;
    for (int i = 0; i < 3; i++) {
        a->pb[i].mask = (uint32_t *)GT_MALLOC(nt * 4);
        if (!a->pb[i].mask) ok = false;
        else memset(a->pb[i].mask, 0, nt * 4);
    }
    if (!aos_hal_display_back()) {
        if (OWN_BUFS > 1) {
            for (int i = 0; i < OWN_BUFS; i++) {
                a->own[i] = (uint16_t *)GT_MALLOC((size_t)a->sw * a->sh * 2);
                if (!a->own[i]) ok = false;
            }
        } else {
            a->own[0] = a->fb;
        }
    }
    return ok;
}

static gt_pbuf_t *pbuf_for(gt_app_t *a, uint16_t *buf)
{
    for (int i = 0; i < 3; i++)
        if (a->pb[i].buf == buf) return &a->pb[i];
    /* a buffer we have not met: the oldest place */
    int best = 0;
    for (int i = 1; i < 3; i++)
        if (a->pb[i].flip < a->pb[best].flip) best = i;
    gt_pbuf_t *p = &a->pb[best];
    p->buf = buf;
    p->ok = false;
    return p;
}

void gt_present_reset(gt_app_t *a)
{
    for (int i = 0; i < 3; i++) {
        a->pb[i].ok = false;
        a->pb[i].flip = 0;
    }
}

static uint16_t *own_back(gt_app_t *a, uint32_t *since)
{
    int n = 0;
    for (int i = 0; i < OWN_BUFS; i++)
        if (a->own[i]) n++;
    if (!n) return NULL;
    int k = (int)(a->flips % (uint32_t)n);
    if (n == 1) {
        *since = 0;
    } else {
        gt_pbuf_t *p = pbuf_for(a, a->own[k]);
        *since = p->ok ? a->flips - p->flip : UINT32_MAX;
    }
    return a->own[k];
}

/* draws the frame into the panel's free buffer and flips, or into the canvas */
static void present(gt_app_t *a)
{
    uint32_t t0 = (uint32_t)aos_hal_uptime_us();
    uint32_t since = UINT32_MAX;
    bool touched = false, own = false;
    uint16_t *b = a->flip_ok ? aos_hal_display_back() : NULL;
    gt_surf_t s;
    if (b) {
        panel_surf(&s, b, a->rot);
        if (!aos_hal_display_back_age(b, &since, &touched)) touched = true;
    } else {
        b = own_back(a, &since);
        own = true;
        if (!b) b = a->fb;
        memset(&s, 0, sizeof s);
        s.px = b;
        s.w = a->sw;
        s.h = a->sh;
        s.sx = 1;
        s.sy = a->sw;
    }
    gt_pbuf_t *p = pbuf_for(a, b);
    s.tw = a->tw;
    s.th = a->th;
    /* what this frame will draw, tile by tile */
    const int nt = a->tw * a->th;
    memset(a->rec, 0, (size_t)nt * 4);
    s.rec = a->rec;
    scene_draw(a, &s);
    hud_over(a, &s);
    s.rec = NULL;
    uint32_t t1 = (uint32_t)aos_hal_uptime_us();
    int cx = (int)a->camx, cy = (int)a->camy;
    bool known = p->ok && !touched && since != UINT32_MAX && (own ? true : since == a->flips - p->flip) && p->camx == cx &&
                 p->camy == cy && !a->full_next;
    int tiles = 0;
    if (!known) {
        copy_window(a, &s, !own && a->img_panel, a->worker_on);
        a->perf_full++;
        p->top = a->spr[SPR_TOP].ver - 1;
        s.upd = NULL;
    } else {
        /* a tile is put back and drawn again only if what goes in it is not
         * exactly what the buffer already has */
        for (int k = 0; k < nt; k++) {
            uint8_t u = a->rec[k] != p->mask[k];
            a->upd[k] = u;
            if (!u) continue;
            restore_tile(a, &s, k % a->tw, k / a->tw);
            tiles++;
        }
        s.upd = a->upd;
    }
    uint32_t t2 = (uint32_t)aos_hal_uptime_us();
    if (!known || tiles) {
        scene_draw(a, &s);
    }
    uint32_t t3 = (uint32_t)aos_hal_uptime_us();
    if (!known || tiles) hud_over(a, &s);
    s.upd = NULL;
    if (p->top != a->spr[SPR_TOP].ver) {
        p->top = a->spr[SPR_TOP].ver;
        bar_over(a, &s);
    }
    uint32_t t4 = (uint32_t)aos_hal_uptime_us();
    memcpy(p->mask, a->rec, (size_t)nt * 4);
    p->camx = cx;
    p->camy = cy;
    a->flips++;
    p->flip = a->flips;
    p->ok = true;
    a->full_next = false;
    if (!own) {
        aos_hal_display_flip(b);
    } else {
        if (b != a->fb) memcpy(a->fb, b, (size_t)a->sw * a->sh * 2);
        a->frame_gen++;
    }
    a->perf_tiles += (uint32_t)tiles;
    a->perf_copy_us += t2 - t1;
    a->perf_scene_us += (t1 - t0) + (t3 - t2);
    a->perf_hud_us += t4 - t3;
}

/* the last frame into the canvas, for what LVGL draws over it */
static void render_to_canvas(gt_app_t *a)
{
    if (!a->baked) return;
    gt_surf_t s;
    memset(&s, 0, sizeof s);
    s.px = a->fb;
    s.w = a->sw;
    s.h = a->sh;
    s.sx = 1;
    s.sy = a->sw;
    copy_window(a, &s, false, false);
    scene_draw(a, &s);
    hud_over(a, &s);
    bar_over(a, &s);
    a->full_next = true;
}

/* ---- the camera ------------------------------------------------------------------------------------------ */

static void cam_clamp(gt_app_t *a, float *x, float *y)
{
    float mx = (float)(a->bk.img.w - a->sw), my = (float)(a->bk.img.h - a->sh);
    if (*x > mx) *x = mx;
    if (*y > my) *y = my;
    if (*x < 0) *x = 0;
    if (*y < 0) *y = 0;
}

static void cam_point(gt_app_t *a, float cx, float cy, float z, float *x, float *y)
{
    float px, py;
    gt_scene_proj(&a->bk, cx, cy, z, &px, &py);
    *x = px - a->sw * 0.5f;
    *y = py - a->sh * 0.5f;
}

static void cam_goal(gt_app_t *a, float *gx, float *gy)
{
    const gt_ball_t *b = &a->pl[a->cur].ball;
    float bx, by, cx, cy;
    cam_point(a, b->x, b->y, b->z, &bx, &by);
    cam_point(a, a->hole.cup_x, a->hole.cup_y, 0, &cx, &cy);
    float k = a->phase == PH_ROLL ? 0.15f : 0.4f;
    float x = bx + (cx - bx) * k, y = by + (cy - by) * k;
    if (a->phase == PH_ROLL) {
        float lx, ly;
        cam_point(a, b->x + b->vx * 0.35f, b->y + b->vy * 0.35f, b->z, &lx, &ly);
        x += (lx - bx) * 0.8f;
        y += (ly - by) * 0.8f;
    }
    /* the ball stays well inside the screen */
    float mxx = a->sw * 0.32f, myy = a->sh * 0.34f;
    if (x < bx - mxx) x = bx - mxx;
    if (x > bx + mxx) x = bx + mxx;
    if (y < by - myy) y = by - myy;
    if (y > by + myy) y = by + myy;
    if (a->view_cup) {
        x = cx;
        y = cy;
    }
    cam_clamp(a, &x, &y);
    *gx = x;
    *gy = y;
}

static void cam_step(gt_app_t *a, float dt)
{
    float gx, gy;
    cam_goal(a, &gx, &gy);
    float k = 1.0f - expf(-dt * (a->phase == PH_ROLL ? 5.0f : 3.5f));
    /* close enough: it stays still (a still camera redraws only what moves) */
    float dx = gx - a->camx, dy = gy - a->camy;
    if (dx * dx + dy * dy < 4.0f && a->phase != PH_ROLL) return;
    a->camx += dx * k;
    a->camy += dy * k;
    cam_clamp(a, &a->camx, &a->camy);
}

/* ---- the game ------------------------------------------------------------------------------------------ */

void gt_set_banner(gt_app_t *a, const char *l1, const char *l2, uint32_t col)
{
    snprintf(a->banner, sizeof a->banner, "%s", l1 ? l1 : "");
    snprintf(a->banner2, sizeof a->banner2, "%s", l2 ? l2 : "");
    a->banner_col = col;
    a->banner_t = 0;
    a->banner_gen++;
}

static int max_strokes(const gt_app_t *a)
{
    int m = a->hole.par + 5;
    return m > 10 ? 10 : m;
}

static const char *result_name(int strokes, int par)
{
    if (strokes == 1) return _("¡Hoyo en uno!");
    switch (strokes - par) {
    case -3: return _("¡Albatros!");
    case -2: return _("¡Águila!");
    case -1: return _("¡Birdie!");
    case 0: return _("Par");
    case 1: return _("Bogey");
    case 2: return _("Doble bogey");
    default: return strokes - par < -3 ? _("¡Increíble!") : _("Hoyo terminado");
    }
}

static void hole_begin(gt_app_t *a)
{
    for (int i = 0; i < a->nplayers; i++) {
        gt_player_t *p = &a->pl[i];
        p->holed = false;
        p->strokes[a->hole_i] = 0;
        gt_ball_place(&p->ball, &a->world, a->hole.tee_x + (float)(i - (a->nplayers - 1) * 0.5f) * 3.0f, a->hole.tee_y);
    }
    a->cur = 0;
    a->world.t = 0;
    a->phase = PH_INTRO;
    a->phase_t = 0;
    a->view_cup = false;
    a->drag = false;
    a->pad_aim = false;
    a->shoot = false;
    gt_fx_reset(&a->fx);
    /* the camera starts on the cup */
    float x, y;
    cam_point(a, a->hole.cup_x, a->hole.cup_y, 0, &x, &y);
    cam_clamp(a, &x, &y);
    a->camx = x;
    a->camy = y;
    char l1[64], l2[64];
    snprintf(l1, sizeof l1, _("Hoyo %d · Par %d"), a->hole_i + 1, a->hole.par);
    snprintf(l2, sizeof l2, "%s", _(a->hole.name));
    gt_set_banner(a, l1, l2, gt_themes[a->hole.theme].flag);
    a->top_gen++;
    gt_snd_ambience(a->hole.theme);
    gt_snd_play(GT_S_WHOOSH, 50);
}

static int next_player(gt_app_t *a)
{
    for (int k = 1; k <= a->nplayers; k++) {
        int i = (a->cur + k) % a->nplayers;
        if (!a->pl[i].holed) return i;
    }
    return -1;
}

static void turn_next(gt_app_t *a)
{
    int n = next_player(a);
    if (n < 0) {
        /* everyone is in: the next hole, or the end */
        if (a->hole_i + 1 >= a->nholes) {
            a->phase = PH_END;
            a->phase_t = 0;
            a->ask_panel = PN_END;
            gt_snd_roll(0);
            return;
        }
        a->hole_i++;
        /* the last frame stays on the canvas under the progress */
        render_to_canvas(a);
        a->frame_gen++;
        a->baked = false;
        a->run = false;
        a->job = JOB_HOLE;
        return;
    }
    bool changed = n != a->cur;
    a->cur = n;
    a->phase = PH_AIM;
    a->phase_t = 0;
    a->pad_aim = false;
    a->view_cup = false;
    a->top_gen++;
    if (changed && a->nplayers > 1) {
        char l1[64];
        snprintf(l1, sizeof l1, _("Turno de %s"), a->pl[n].name);
        gt_set_banner(a, l1, "", a->pl[n].col == 0xFFFFFF ? 0xE8E8E8 : a->pl[n].col);
        gt_snd_play(GT_S_TURN, 50);
    }
}

static void holed(gt_app_t *a, bool picked_up)
{
    gt_player_t *p = &a->pl[a->cur];
    p->holed = true;
    int s = p->strokes[a->hole_i];
    a->last_result = s - a->hole.par;
    a->phase = PH_HOLED;
    a->phase_t = 0;
    float px, py;
    gt_scene_proj(&a->bk, a->hole.cup_x, a->hole.cup_y, 0, &px, &py);
    if (picked_up) {
        gt_set_banner(a, _("Máximo de golpes"), "", 0xFFB040);
        gt_snd_play(GT_S_BOGEY, 50);
        return;
    }
    char l2[64];
    if (a->nplayers > 1) snprintf(l2, sizeof l2, s == 1 ? _("%s: 1 golpe") : _("%s: %d golpes"), p->name, s);
    else snprintf(l2, sizeof l2, s == 1 ? _("1 golpe") : _("%d golpes"), s);
    gt_set_banner(a, result_name(s, a->hole.par), l2, s - a->hole.par <= -1 ? 0xFFD23F : (s - a->hole.par == 0 ? 0x5CF07A : 0xFFFFFF));
    if (s == 1) {
        gt_snd_play(GT_S_ACE, 100);
        gt_fx_confetti(&a->fx, px, py, 110);
        a->aces++;
    } else if (s <= a->hole.par) {
        gt_snd_play(GT_S_FANFARE, 80);
        gt_snd_play(GT_S_CLAP, s < a->hole.par ? 90 : 50);
        gt_fx_confetti(&a->fx, px, py, s < a->hole.par ? 80 : 45);
    } else {
        gt_snd_play(GT_S_CLAP, 20);
        gt_fx_stars(&a->fx, px, py, 0xFFFFFF, 12);
    }
    a->top_gen++;
}

static void shot_over(gt_app_t *a)
{
    gt_player_t *p = &a->pl[a->cur];
    gt_snd_roll(0);
    gt_snd_hum(0);
    a->fx.ntrail = 0;
    if (p->ball.state == GT_B_CUP) {
        holed(a, false);
        return;
    }
    if (p->ball.state == GT_B_SPLASH) {
        p->strokes[a->hole_i]++;
        a->top_gen++;
        a->phase = PH_WAIT;
        a->phase_t = 0;
        return;
    }
    if (p->strokes[a->hole_i] >= max_strokes(a)) {
        holed(a, true);
        return;
    }
    turn_next(a);
}

static const char *splash_text(int theme)
{
    switch (theme) {
    case GT_TH_CANDY: return _("¡Al chocolate!");
    case GT_TH_SPACE: return _("¡Al vacío!");
    case GT_TH_REEF: return _("¡A la fosa!");
    default: return _("¡Al agua!");
    }
}

static void events(gt_app_t *a, const gt_events_t *ev, const gt_ball_t *b)
{
    if (!ev->bits) return;
    float px, py;
    gt_scene_proj(&a->bk, b->x, b->y, b->z, &px, &py);
    const gt_theme_t *th = &gt_themes[a->hole.theme];
    if (ev->bits & GT_E_WALL) gt_snd_play(GT_S_WALL, (int)(ev->wall_v / 11.0f));
    if (ev->bits & GT_E_MOVER) gt_snd_play(GT_S_MOVER, (int)(ev->wall_v / 10.0f));
    if (ev->bits & GT_E_BUMPER) {
        gt_snd_play(GT_S_BUMPER, 80);
        if (ev->obj >= 0 && ev->obj < GT_MAX_OBJS) a->fx.bump_flash[ev->obj] = 1.0f;
        gt_fx_stars(&a->fx, px, py, th->accent[1], 8);
    }
    if (ev->bits & GT_E_SAND) {
        gt_snd_play(GT_S_SAND, 60);
        gt_fx_puff(&a->fx, px, py, th->sand[0], 14);
    }
    if (ev->bits & GT_E_PORTAL) {
        gt_snd_play(GT_S_PORTAL, 70);
        a->fx.portal_flash = 1.0f;
        gt_fx_stars(&a->fx, px, py, th->accent[2], 14);
    }
    if (ev->bits & GT_E_LIP) gt_snd_play(GT_S_LIP, 50);
    if (ev->bits & GT_E_CUP) {
        gt_snd_play(GT_S_CUP, 80);
        gt_fx_stars(&a->fx, px, py, 0xFFF0A0, 18);
    }
    if (ev->bits & GT_E_SPLASH) {
        bool space = a->hole.theme == GT_TH_SPACE || a->hole.theme == GT_TH_REEF;
        gt_snd_play(space ? GT_S_VOID : GT_S_SPLASH, 80);
        gt_fx_splash(&a->fx, px, py, th->haz[1 + (space ? 1 : 0)], 30);
        gt_set_banner(a, splash_text(a->hole.theme), _("Un golpe más"), 0x7FD8FF);
    }
}

static void phys_frame(gt_app_t *a, float dt)
{
    gt_player_t *p = &a->pl[a->cur];
    static float acc;
    acc += dt;
    int steps = (int)(acc / GT_DT);
    if (steps > 48) steps = 48;
    acc -= steps * GT_DT;
    if (acc > GT_DT * 4) acc = 0;
    gt_events_t all;
    memset(&all, 0, sizeof all);
    bool boost = false, magnet = false;
    for (int i = 0; i < steps; i++) {
        gt_events_t ev;
        memset(&ev, 0, sizeof ev);
        ev.obj = -1;
        gt_step(&a->world, &p->ball, &ev);
        if (ev.bits & GT_E_BOOST) boost = true;
        if (ev.bits & GT_E_MAGNET) magnet = true;
        if (ev.wall_v > all.wall_v || (ev.bits & ~all.bits)) {
            if (ev.wall_v > all.wall_v) all.wall_v = ev.wall_v;
            if (ev.obj >= 0) all.obj = ev.obj;
        }
        all.bits |= ev.bits;
        if (p->ball.state == GT_B_CUP || p->ball.state == GT_B_SPLASH) {
            /* the movers go on without the ball */
            for (int k = i + 1; k < steps; k++) a->world.t += GT_DT;
            break;
        }
    }
    events(a, &all, &p->ball);
    static bool was_boost;
    if (boost && !was_boost) gt_snd_play(GT_S_BOOST, 60);
    was_boost = boost;
    gt_snd_hum(magnet ? 60 : 0);
    float sp = sqrtf(p->ball.vx * p->ball.vx + p->ball.vy * p->ball.vy);
    gt_snd_roll(p->ball.state == GT_B_ROLL ? (int)(sp / 11.0f) : 0);
    float px, py;
    gt_scene_proj(&a->bk, p->ball.x, p->ball.y, p->ball.z + GT_BALL_R, &px, &py);
    gt_fx_trail(&a->fx, px, py, p->ball.state == GT_B_ROLL && sp > 260);
}

static void update_guide(gt_app_t *a)
{
    const gt_ball_t *b = &a->pl[a->cur].ball;
    a->nguide = gt_guide(&a->world, b->x, b->y, a->aim_ang, 90 + 240 * a->aim_pow, 70 * a->aim_pow, a->guide);
}

static void play_frame(gt_app_t *a)
{
    uint32_t now = (uint32_t)aos_hal_uptime_us();
    float dt = a->last_us ? (float)(now - a->last_us) / 1e6f : 0.016f;
    a->last_us = now;
    if (dt > 0.05f) dt = 0.05f;
    if (dt < 0.001f) dt = 0.001f;
    a->anim += dt;
    a->phase_t += dt;
    if (a->banner_t >= 0) {
        a->banner_t += dt;
        if (a->banner_t > 2.4f) a->banner_t = -1;
    }
    gt_player_t *p = &a->pl[a->cur];
    uint32_t tp = (uint32_t)aos_hal_uptime_us();
    switch (a->phase) {
    case PH_INTRO: {
        /* from the cup back to the tee */
        float dur = 2.0f;
        float gx, gy, sx, sy;
        cam_point(a, a->hole.cup_x, a->hole.cup_y, 0, &sx, &sy);
        cam_clamp(a, &sx, &sy);
        cam_goal(a, &gx, &gy);
        float u = a->phase_t < 0.6f ? 0 : (a->phase_t - 0.6f) / (dur - 0.6f);
        if (u > 1) u = 1;
        u = u * u * (3 - 2 * u);
        a->camx = sx + (gx - sx) * u;
        a->camy = sy + (gy - sy) * u;
        a->world.t += dt;
        if (a->phase_t >= dur + 0.3f || a->shoot) {
            a->shoot = false;
            a->phase = PH_AIM;
            a->phase_t = 0;
            a->aim_ang = atan2f(a->hole.cup_y - p->ball.y, a->hole.cup_x - p->ball.x);
            a->aim_pow = 0.5f;
        }
        break;
    }
    case PH_AIM:
        phys_frame(a, dt);
        if (p->ball.state != GT_B_REST) {
            /* something moving hit it: wait for it to stop */
            if (gt_ball_done(&p->ball) && p->ball.state != GT_B_ROLL) shot_over(a);
            a->shoot = false;
        } else if (a->shoot && p->ball.rest_t > 0.1f) {
            a->shoot = false;
            a->hint_done = true;
            p->strokes[a->hole_i]++;
            a->top_gen++;
            gt_ball_shoot(&p->ball, a->shoot_ang, a->shoot_pow);
            gt_snd_play(GT_S_PUTT, (int)(a->shoot_pow * 100));
            a->phase = PH_ROLL;
            a->phase_t = 0;
            a->drag = false;
            a->pad_aim = false;
            a->view_cup = false;
        }
        if ((a->drag || a->pad_aim) && a->phase == PH_AIM) update_guide(a);
        cam_step(a, dt);
        break;
    case PH_ROLL:
        phys_frame(a, dt);
        cam_step(a, dt);
        if (gt_ball_done(&p->ball)) shot_over(a);
        else if (a->phase_t > 30) {
            /* never: a ball that does not stop in half a minute */
            p->ball.state = GT_B_REST;
            p->ball.vx = p->ball.vy = 0;
            shot_over(a);
        }
        break;
    case PH_WAIT:
        a->world.t += dt;
        cam_step(a, dt);
        if (a->phase_t > 1.0f) {
            /* back where the shot was hit from */
            gt_ball_place(&p->ball, &a->world, p->ball.last_x, p->ball.last_y);
            if (p->strokes[a->hole_i] >= max_strokes(a)) holed(a, true);
            else turn_next(a);
        }
        break;
    case PH_HOLED:
        a->world.t += dt;
        p->ball.cup_t += dt;
        cam_step(a, dt);
        if (a->phase_t > 2.4f) turn_next(a);
        break;
    case PH_END:
        a->world.t += dt;
        break;
    }
    if (a->hole.theme == GT_TH_FAIR) gt_fx_fireworks(&a->fx, a->hole.seed, a->anim, (int)a->camx, (int)a->camy, a->sw, a->sh);
    gt_fx_step(&a->fx, dt);
    a->perf_phys_us += (uint32_t)aos_hal_uptime_us() - tp;
    present(a);
    a->perf_frames++;
    if (!a->perf_t0) a->perf_t0 = (uint32_t)aos_hal_uptime_ms();
    uint32_t ms = (uint32_t)aos_hal_uptime_ms() - a->perf_t0;
    if (ms >= PERF_MS && a->perf_frames) {
        float n = (float)a->perf_frames;
        aos_hal_log("golfito",
                    "%.1f fps, a frame: copy %.2f ms, scene %.2f ms, HUD %.2f ms, game %.2f ms; %u%% whole, %.0f tiles of %d otherwise; flip %d, %s, hole %d.%d",
                    n * 1000.0f / (float)ms, a->perf_copy_us / n / 1000.0f, a->perf_scene_us / n / 1000.0f, a->perf_hud_us / n / 1000.0f,
                    a->perf_phys_us / n / 1000.0f, (unsigned)(a->perf_full * 100 / a->perf_frames),
                    a->perf_frames > a->perf_full ? (float)a->perf_tiles / (float)(a->perf_frames - a->perf_full) : 0.0f, a->tw * a->th,
                    a->flip_ok ? 1 : 0, a->land ? "lying down" : "upright", a->course + 1, a->hole_i + 1);
        a->perf_t0 = (uint32_t)aos_hal_uptime_ms();
        a->perf_frames = a->perf_copy_us = a->perf_scene_us = a->perf_hud_us = a->perf_phys_us = 0;
        a->perf_full = a->perf_tiles = 0;
    }
}

/* ---- jobs for the worker ------------------------------------------------------------------------------ */

static bool split_cb(void (*fn)(void *arg, int part), void *arg)
{
    return aos_hal_worker_split(fn, arg);
}

/* builds and paints a hole into the picture, upright or lying down */
static bool bake_hole(gt_app_t *a, int course, int hole, bool for_flip)
{
    a->baked = false;
    gt_world_free(&a->world);
    if (!gt_hole_make(course, hole, &a->hole)) return false;
    uint32_t tw0 = (uint32_t)aos_hal_uptime_ms();
    if (!gt_world_build(&a->world, &a->hole)) {
        if (!gt_abort) aos_hal_log("golfito", "no memory for the hole's grids");
        return false;
    }
    uint32_t ms_world = (uint32_t)aos_hal_uptime_ms() - tw0;
    gt_view_t v;
    gt_view_make(&v, &a->hole, a->land ? 1 : 0, 1.0f, a->sw, a->sh);
    size_t need = (size_t)v.vw * v.vh * 3;
    if (need > a->img_cap) {
        GT_FREE(a->img_mem);
        a->img_mem = (uint8_t *)GT_MALLOC(need);
        a->img_cap = a->img_mem ? need : 0;
        if (!a->img_mem) {
            aos_hal_log("golfito", "no memory for the hole's picture (%u KB)", (unsigned)(need / 1024));
            return false;
        }
    }
    img_surf(a, &a->bk.img, v.vw, v.vh, for_flip);
    a->img_panel = for_flip;
    if (!gt_bake(&a->world, &v, &a->bk, a->worker_on ? split_cb : NULL, true)) {
        if (!gt_abort) aos_hal_log("golfito", "no memory to paint the hole");
        return false;
    }
    aos_hal_log("golfito", "hole %d.%d painted in %u ms (grids %u, terrain %u, props %u), %dx%d, %u KB", course + 1, hole + 1,
                (unsigned)((uint32_t)aos_hal_uptime_ms() - tw0), (unsigned)ms_world, (unsigned)a->bk.ms_terrain,
                (unsigned)a->bk.ms_props, v.vw, v.vh, (unsigned)(need / 1024));
    a->baked = true;
    return true;
}

static void job_thumbs(gt_app_t *a)
{
    static gt_hole_t h;
    static gt_world_t w;
    static gt_baked_t bk;
    int tw = a->thumb_w, th = a->thumb_h;
    uint8_t *dep = (uint8_t *)GT_MALLOC((size_t)tw * th);
    if (!dep) return;
    for (int c = 0; c < GT_COURSES && !aos_hal_worker_should_stop(); c++) {
        if (!a->thumb[c]) continue;
        int pick = c == 0 ? 3 : (c == 1 ? 1 : (c == 3 ? 5 : 4));
        if (!gt_hole_make(c, pick, &h) || !gt_world_build(&w, &h)) continue;
        gt_view_t v;
        gt_view_thumb(&v, &h, tw, th);
        memset(&bk, 0, sizeof bk);
        bk.img.px = a->thumb[c];
        bk.img.dep = dep;
        bk.img.w = tw;
        bk.img.h = th;
        bk.img.sx = 1;
        bk.img.sy = tw;
        gt_bake(&w, &v, &bk, NULL, true);
        gt_world_free(&w);
        a->thumbs_ready |= (uint8_t)(1u << c);
    }
    GT_FREE(dep);
}

/* the title's backdrop: a hole, the camera on its cup, into the canvas */
static void job_title(gt_app_t *a)
{
    if (!bake_hole(a, a->title_course, 0, false)) return;
    a->nplayers = 0;
    float x, y;
    cam_point(a, a->hole.cup_x, a->hole.cup_y + (a->land ? 0 : 160), 0, &x, &y);
    cam_clamp(a, &x, &y);
    a->camx = x;
    a->camy = y;
    a->anim = 1.0f;
    gt_fx_reset(&a->fx);
    gt_surf_t s;
    memset(&s, 0, sizeof s);
    s.px = a->fb;
    s.w = a->sw;
    s.h = a->sh;
    s.sx = 1;
    s.sy = a->sw;
    copy_window(a, &s, false, false);
    scene_draw(a, &s);
}

/* A job paints: a hole, the title's backdrop, the menu's pictures. It runs
 * on a thread of its own below LVGL and the worker (priority 2), which
 * sleeps a millisecond every few rows (gt_yield_hook): painting a hole
 * on the worker without letting go stalled the panel's refresh and woke
 * the watchdog. Nothing it writes is read meanwhile: the worker is held
 * and the hole is marked unpainted until hole_begin(), under the lock. */
static void job_yield(void)
{
    /* a millisecond off every 6 or so: the painting keeps most of the core */
    static volatile uint32_t last;
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (now - last < 6) return;
    aos_hal_sleep_ms(1);
    last = (uint32_t)aos_hal_uptime_ms();
}

static void do_job(gt_app_t *a)
{
    int j = a->job;
    uint32_t t0 = (uint32_t)aos_hal_uptime_ms();
    gt_progress = 0;
    switch (j) {
    case JOB_HOLE: {
        bool ok = bake_hole(a, a->course, a->hole_i, a->flip_ok);
        aos_hal_mutex_lock(a->mx);
        if (ok) hole_begin(a);
        else if (!gt_abort) a->ask_panel = PN_END;
        aos_hal_mutex_unlock(a->mx);
        break;
    }
    case JOB_THUMBS:
        job_thumbs(a);
        break;
    case JOB_TITLE:
        job_title(a);
        break;
    }
    if (j != JOB_HOLE) aos_hal_log("golfito", "job %d done in %u ms", j, (unsigned)((uint32_t)aos_hal_uptime_ms() - t0));
    /* another may have been asked for meanwhile */
    if (a->job == j) a->job = JOB_NONE;
    a->job_done = true;
}

static void job_main(void *arg)
{
    gt_app_t *a = (gt_app_t *)arg;
    while (a->job && !gt_abort) do_job(a);
    a->bake_busy = false;
}

/* from LVGL's thread: starts the job's thread if one is asked for */
static void job_pump(gt_app_t *a)
{
    if (!a->job || a->bake_busy) return;
    a->bake_busy = true;
    gt_yield_hook = job_yield;
    if (!aos_hal_thread_start("gt_paint", job_main, a, 16 * 1024, 2)) {
        aos_hal_log("golfito", "no thread to paint: on LVGL's");
        gt_yield_hook = NULL;
        while (a->job) do_job(a);
        a->bake_busy = false;
    }
}

static void wait_job(gt_app_t *a, bool abort)
{
    if (abort) gt_abort = true;
    for (int i = 0; i < 600 && a->bake_busy; i++) aos_hal_sleep_ms(5);
    if (a->bake_busy) aos_hal_log("golfito", "the painting thread did not stop");
    gt_abort = false;
}

static void worker_fn(void *arg)
{
    gt_app_t *a = (gt_app_t *)arg;
    while (!aos_hal_worker_should_stop()) {
        if (!a->run) {
            a->last_us = 0;
            aos_hal_worker_sleep(8);
            continue;
        }
        uint32_t t0 = (uint32_t)aos_hal_uptime_us();
        aos_hal_mutex_lock(a->mx);
        if (a->run && a->baked) play_frame(a);
        aos_hal_mutex_unlock(a->mx);
        uint32_t ms = ((uint32_t)aos_hal_uptime_us() - t0) / 1000;
        aos_hal_worker_sleep(ms < FRAME_MS - 1 ? FRAME_MS - ms : 1);
    }
}

/* ---- playing: from LVGL's thread ------------------------------------------------------------------- */

static void players_reset(gt_app_t *a)
{
    a->nplayers = a->players_pref;
    for (int i = 0; i < GT_PLAYERS; i++) {
        gt_player_t *p = &a->pl[i];
        memset(p, 0, sizeof *p);
        if (a->nplayers == 1) snprintf(p->name, sizeof p->name, "%s", _("Vos"));
        else snprintf(p->name, sizeof p->name, _("Jugador %d"), i + 1);
        p->col = a->nplayers == 1 ? 0xFFFFFF : BALL_COL[i];
    }
}

void gt_play_start(gt_app_t *a, int course)
{
    gt_ui_menu_free(a);
    a->course = course;
    a->hole_i = 0;
    a->nholes = gt_course_holes(course);
    players_reset(a);
    a->rot = aos_hal_display_get_rotation();
    a->flip_ok = flip_possible(a);
    a->state = ST_LOAD;
    a->panel_kind = PN_NONE;
    a->ask_panel = PN_NONE;
    a->banner_t = -1;
    a->perf_t0 = 0;
    a->perf_frames = 0;
    lv_obj_remove_flag(a->loading, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(a->touch, LV_OBJ_FLAG_HIDDEN);
    aos_hal_display_refresh_request(60);
    a->job_done = false;
    a->job = JOB_HOLE;
    aos_hal_log("golfito", "course %d, %d players, flip %d, rotation %d", course + 1, a->nplayers, a->flip_ok ? 1 : 0, a->rot);
}

void gt_play_quit(gt_app_t *a)
{
    a->run = false;
    aos_hal_mutex_lock(a->mx);
    a->state = ST_MENU;
    aos_hal_mutex_unlock(a->mx);
    gt_snd_roll(0);
    gt_snd_hum(0);
    gt_snd_ambience(-1);
    lv_obj_add_flag(a->touch, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(a->loading, LV_OBJ_FLAG_HIDDEN);
    aos_hal_display_refresh_request(0);
    gt_ui_menu(a, SC_COURSES);
}

void gt_play_hold(gt_app_t *a)
{
    if (!a->run) return;
    a->run = false;
    aos_hal_mutex_lock(a->mx);
    render_to_canvas(a);
    aos_hal_mutex_unlock(a->mx);
    lv_obj_invalidate(a->canvas);
}

static void play_resume(gt_app_t *a)
{
    if (a->run || a->state != ST_PLAY || a->job) return;
    a->last_us = 0;
    a->run = true;
}

/* ---- the fingers ---------------------------------------------------------------------------------------- */

static bool in_circle(float x, float y, float cx, float cy, float r)
{
    return (x - cx) * (x - cx) + (y - cy) * (y - cy) < r * r;
}

/* the screen's direction (ux, uy) as a course direction */
static float screen_to_course_ang(const gt_app_t *a, float ux, float uy)
{
    if (a->land) return atan2f(-ux, uy);
    return atan2f(uy, ux);
}

static void touch_cb(lv_event_t *e)
{
    gt_app_t *a = (gt_app_t *)lv_event_get_user_data(e);
    if (a->state != ST_PLAY || a->panel) return;
    lv_event_code_t code = lv_event_get_code(e);
    lv_point_t pt;
    lv_indev_t *in = lv_indev_active();
    if (!in) return;
    lv_indev_get_point(in, &pt);
    float x = (float)pt.x, y = (float)pt.y;
    aos_hal_mutex_lock(a->mx);
    if (code == LV_EVENT_PRESSED) {
        if (in_circle(x, y, 58, 52, 46)) {
            a->button_pause = true;
        } else if (in_circle(x, y, a->sw - 58, 52, 46)) {
            a->view_cup = !a->view_cup;
            gt_snd_play(GT_S_TAP, 40);
        } else if (a->phase == PH_INTRO) {
            a->shoot = true;
        } else if (a->phase == PH_AIM) {
            a->drag = true;
            a->pad_aim = false;
            a->view_cup = false;
            a->dx0 = a->dx1 = x;
            a->dy0 = a->dy1 = y;
            a->aim_pow = 0;
        }
    } else if (code == LV_EVENT_PRESSING && a->drag) {
        a->dx1 = x;
        a->dy1 = y;
        float ux = a->dx0 - x, uy = a->dy0 - y;
        float len = sqrtf(ux * ux + uy * uy);
        float full = 0.42f * (float)(a->sw < a->sh ? a->sw : a->sh);
        float p = len / full;
        if (p > 1) p = 1;
        a->aim_pow = powf(p, 1.15f);
        if (len > 4) a->aim_ang = screen_to_course_ang(a, ux, uy);
    } else if ((code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) && a->drag) {
        a->drag = false;
        float ux = a->dx0 - a->dx1, uy = a->dy0 - a->dy1;
        float len = sqrtf(ux * ux + uy * uy);
        if (code == LV_EVENT_RELEASED && len > 26 && a->phase == PH_AIM) {
            a->shoot_ang = a->aim_ang;
            a->shoot_pow = a->aim_pow < 0.03f ? 0.03f : a->aim_pow;
            a->shoot = true;
        }
    }
    aos_hal_mutex_unlock(a->mx);
}

/* ---- the pad, in the game ---------------------------------------------------------------------------- */

static void pad_play(gt_app_t *a)
{
    aos_pad_t *pd = &a->pad;
    if (!pd->held && !pd->released && !pd->x && !pd->y) return;
    aos_hal_mutex_lock(a->mx);
    if (aos_pad_pressed(pd, AOS_PAD_START)) a->button_pause = true;
    if (a->phase == PH_INTRO && aos_pad_pressed(pd, AOS_PAD_A | AOS_PAD_B)) a->shoot = true;
    if (a->phase == PH_AIM && !a->drag) {
        float step = 0;
        if (aos_pad_repeat(pd, AOS_PAD_LEFT)) step -= 2.0f;
        if (aos_pad_repeat(pd, AOS_PAD_RIGHT)) step += 2.0f;
        if (aos_pad_repeat(pd, AOS_PAD_L)) step -= 0.5f;
        if (aos_pad_repeat(pd, AOS_PAD_R)) step += 0.5f;
        if (pd->x > 6000 || pd->x < -6000) step += (float)pd->x / 32767.0f * 1.6f;
        float pw = 0;
        if (aos_pad_repeat(pd, AOS_PAD_UP)) pw += 0.04f;
        if (aos_pad_repeat(pd, AOS_PAD_DOWN)) pw -= 0.04f;
        if (pd->y > 6000 || pd->y < -6000) pw -= (float)pd->y / 32767.0f * 0.012f;
        if (step != 0 || pw != 0) {
            if (!a->pad_aim) {
                a->pad_aim = true;
                if (a->aim_pow < 0.05f) a->aim_pow = 0.5f;
            }
            a->aim_ang += step * (PI_F / 180.0f);
            a->aim_pow += pw;
            if (a->aim_pow < 0.04f) a->aim_pow = 0.04f;
            if (a->aim_pow > 1) a->aim_pow = 1;
            a->view_cup = false;
        }
        if (aos_pad_pressed(pd, AOS_PAD_A)) {
            if (!a->pad_aim) {
                a->pad_aim = true;
                if (a->aim_pow < 0.05f) a->aim_pow = 0.5f;
            } else {
                a->shoot_ang = a->aim_ang;
                a->shoot_pow = a->aim_pow;
                a->shoot = true;
            }
        }
        if (aos_pad_pressed(pd, AOS_PAD_B)) a->view_cup = !a->view_cup;
    }
    aos_hal_mutex_unlock(a->mx);
}

/* ---- LVGL's timer -------------------------------------------------------------------------------------- */

static void play_tick(gt_app_t *a)
{
    uint32_t over = aos_ui_overlay() & ~(uint32_t)AOS_UI_OVER_TOAST;
    if (over) {
        const uint32_t PAUSING = AOS_UI_OVER_PANEL | AOS_UI_OVER_SWITCHER | AOS_UI_OVER_GESTURE | AOS_UI_OVER_NOT_FRONT |
                                 AOS_UI_OVER_LOCK;
        if ((over & PAUSING) && !a->panel) gt_ui_panel(a, PN_PAUSE);
        gt_play_hold(a);
        return;
    }
    if (a->ask_panel && !a->panel) {
        int k = a->ask_panel;
        a->ask_panel = PN_NONE;
        gt_ui_panel(a, k);
        return;
    }
    if (a->panel) {
        if (a->panel_kind == PN_PAUSE && aos_pad_pressed(&a->pad, AOS_PAD_B | AOS_PAD_START)) {
            gt_ui_panel_close(a);
            return;
        }
        aos_pad_menu_step(&a->pmenu, &a->pad);
        return;
    }
    if (a->button_pause) {
        a->button_pause = false;
        gt_ui_panel(a, PN_PAUSE);
        return;
    }
    if (!a->run) play_resume(a);
    pad_play(a);
    gt_ui_hud_update(a);
    if (a->frame_seen != a->frame_gen) {
        a->frame_seen = a->frame_gen;
        if (!a->flip_ok) lv_obj_invalidate(a->canvas);
    }
}

static void timer_cb(lv_timer_t *t)
{
    gt_app_t *a = (gt_app_t *)lv_timer_get_user_data(t);
    if (a->closing) return;
    aos_pad_update(&a->pad, lv_tick_get());
    job_pump(a);
    bool painting_hole = (a->job == JOB_HOLE || (a->bake_busy && !a->baked)) && a->state != ST_MENU;
    if (painting_hole) {
        if (lv_obj_has_flag(a->loading, LV_OBJ_FLAG_HIDDEN)) {
            lv_obj_remove_flag(a->loading, LV_OBJ_FLAG_HIDDEN);
            lv_obj_invalidate(a->canvas);
        }
        lv_bar_set_value(a->bar, gt_progress / 10, LV_ANIM_OFF);
    }
    if (a->frame_seen != a->frame_gen && !a->run) {
        a->frame_seen = a->frame_gen;
        lv_obj_invalidate(a->canvas);
    }
    if (a->job_done && !a->job) {
        a->job_done = false;
        if ((a->state == ST_LOAD || a->state == ST_PLAY) && a->baked) {
            a->state = ST_PLAY;
            lv_obj_add_flag(a->loading, LV_OBJ_FLAG_HIDDEN);
            gt_ui_hud_update(a);
            gt_present_reset(a);
            a->last_us = 0;
            a->run = true;
        } else if (a->state == ST_MENU) {
            lv_obj_invalidate(a->canvas);
            gt_ui_thumbs_ready(a);
        }
    }
    if (a->state == ST_PLAY) play_tick(a);
    else if (a->state == ST_MENU) gt_ui_tick(a);
    if (!a->worker_on && a->run && a->state == ST_PLAY) {
        aos_hal_mutex_lock(a->mx);
        play_frame(a);
        aos_hal_mutex_unlock(a->mx);
    }
    if (a->state == ST_MENU && a->thumbs_ready) gt_ui_thumbs_ready(a);
}

/* ---- the life cycle ---------------------------------------------------------------------------------- */

#if defined(AOS_SIM) || defined(AOS_SIM_BUILTIN)
/* GT_PLAY=c,h starts that hole; GT_AIM=deg,power shows the aim (captures) */
static void sim_switches(gt_app_t *a)
{
    const char *p = getenv("GT_PLAY");
    if (!p) return;
    int c = atoi(p) - 1, h = 0;
    const char *k = strchr(p, ',');
    if (k) h = atoi(k + 1) - 1;
    if (c < 0 || c >= GT_COURSES) return;
    const char *np = getenv("GT_PLAYERS");
    if (np) a->players_pref = atoi(np) >= 1 && atoi(np) <= 4 ? atoi(np) : 1;
    gt_play_start(a, c);
    a->hole_i = h > 0 && h < a->nholes ? h : 0;
}

static void sim_aim(gt_app_t *a)
{
    static bool done;
    const char *p = getenv("GT_AIM");
    if (!p || done || a->state != ST_PLAY || a->phase != PH_AIM) return;
    done = true;
    float deg = (float)atof(p), pw = 0.6f;
    const char *k = strchr(p, ',');
    if (k) pw = (float)atof(k + 1);
    aos_hal_mutex_lock(a->mx);
    a->pad_aim = true;
    a->aim_ang = deg * PI_F / 180.0f;
    a->aim_pow = pw;
    a->hint_done = getenv("GT_HINT") == NULL;
    aos_hal_mutex_unlock(a->mx);
}

/* GT_AUTO=1: the board plays by itself, straight at the cup (to see every phase) */
static void sim_auto(gt_app_t *a)
{
    static uint32_t since;
    if (!getenv("GT_AUTO") || a->state != ST_PLAY || a->panel) return;
    aos_hal_mutex_lock(a->mx);
    if (a->phase == PH_INTRO) a->shoot = true;
    if (a->phase == PH_AIM && a->pl[a->cur].ball.state == GT_B_REST && !a->shoot) {
        if (!since) since = (uint32_t)aos_hal_uptime_ms();
        const gt_ball_t *b = &a->pl[a->cur].ball;
        float dx = a->hole.cup_x - b->x, dy = a->hole.cup_y - b->y;
        a->pad_aim = true;
        a->aim_ang = atan2f(dy, dx);
        a->aim_pow = sqrtf(dx * dx + dy * dy) / 1300.0f + 0.12f;
        if (a->aim_pow > 1) a->aim_pow = 1;
        if ((uint32_t)aos_hal_uptime_ms() - since > 700) {
            since = 0;
            a->shoot_ang = a->aim_ang;
            a->shoot_pow = a->aim_pow;
            a->shoot = true;
        }
    }
    aos_hal_mutex_unlock(a->mx);
}

static void sim_timer(lv_timer_t *t)
{
    gt_app_t *a = (gt_app_t *)lv_timer_get_user_data(t);
    if (a->closing) return;
    sim_aim(a);
    sim_auto(a);
}
#endif

static void build_base(gt_app_t *a)
{
    lv_obj_t *root = a->root;
    lv_obj_clean(root);
    lv_obj_set_style_bg_color(root, lv_color_hex(0x0A1A2A), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    a->canvas = lv_canvas_create(root);
    lv_canvas_set_buffer(a->canvas, a->fb, a->sw, a->sh, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(a->canvas, 0, 0);
    lv_obj_remove_flag(a->canvas, LV_OBJ_FLAG_CLICKABLE);
    a->touch = lv_obj_create(root);
    lv_obj_remove_style_all(a->touch);
    lv_obj_set_size(a->touch, a->sw, a->sh);
    lv_obj_set_pos(a->touch, 0, 0);
    lv_obj_add_flag(a->touch, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(a->touch, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(a->touch, touch_cb, LV_EVENT_PRESSED, a);
    lv_obj_add_event_cb(a->touch, touch_cb, LV_EVENT_PRESSING, a);
    lv_obj_add_event_cb(a->touch, touch_cb, LV_EVENT_RELEASED, a);
    lv_obj_add_event_cb(a->touch, touch_cb, LV_EVENT_PRESS_LOST, a);
    lv_obj_add_flag(a->touch, LV_OBJ_FLAG_HIDDEN);
    a->loading = lv_obj_create(root);
    lv_obj_remove_style_all(a->loading);
    lv_obj_set_size(a->loading, 460, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(a->loading, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(a->loading, LV_OPA_70, 0);
    lv_obj_set_style_radius(a->loading, 26, 0);
    lv_obj_set_style_pad_all(a->loading, 22, 0);
    lv_obj_set_style_pad_row(a->loading, 16, 0);
    lv_obj_set_flex_flow(a->loading, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(a->loading, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(a->loading, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *lt = lv_label_create(a->loading);
    lv_label_set_text(lt, _("Preparando el hoyo..."));
    lv_obj_set_style_text_font(lt, aos_font_body, 0);
    lv_obj_set_style_text_color(lt, lv_color_hex(0xFFFFFF), 0);
    a->bar = lv_bar_create(a->loading);
    lv_obj_set_size(a->bar, 400, 18);
    lv_bar_set_range(a->bar, 0, 100);
    lv_obj_set_style_bg_color(a->bar, lv_color_hex(0x2A3A4A), 0);
    lv_obj_set_style_bg_color(a->bar, lv_color_hex(0x5CF07A), LV_PART_INDICATOR);
    lv_obj_set_style_radius(a->bar, 9, 0);
    lv_obj_set_style_radius(a->bar, 9, LV_PART_INDICATOR);
    lv_obj_center(a->loading);
    lv_obj_add_flag(a->loading, LV_OBJ_FLAG_HIDDEN);
    gt_ui_build(a);
}

static void *gt_create(aos_app_t *self, lv_obj_t *root)
{
    gt_app_t *a = (gt_app_t *)GT_MALLOC(sizeof(gt_app_t));
    if (!a) return NULL;
    memset(a, 0, sizeof *a);
    gt_A = a;
    a->self = self;
    a->root = root;
    a->sw = lv_obj_get_width(root);
    a->sh = lv_obj_get_height(root);
    a->land = a->sw > a->sh;
    a->rot = aos_hal_display_get_rotation();
    a->banner_t = -1;
    a->fx.rng = (uint32_t)aos_hal_uptime_us() | 1u;
    a->title_course = (int)(aos_hal_uptime_us() % GT_COURSES);
    a->fb = (uint16_t *)GT_MALLOC((size_t)a->sw * a->sh * 2);
    a->mx = aos_hal_mutex_create();
    a->spr_mx = aos_hal_mutex_create();
    a->thumb_w = 300;
    a->thumb_h = 170;
    for (int c = 0; c < GT_COURSES; c++) a->thumb[c] = (uint16_t *)GT_MALLOC((size_t)a->thumb_w * a->thumb_h * 2);
    if (!a->fb || !a->mx || !a->spr_mx) {
        aos_hal_log("golfito", "no memory");
        GT_FREE(a->fb);
        GT_FREE(a);
        gt_A = NULL;
        return NULL;
    }
    memset(a->fb, 0, (size_t)a->sw * a->sh * 2);
    if (!present_alloc(a)) aos_hal_log("golfito", "no memory for the frames' tiles");
    gt_noise_init();
    prefs_load(a);
    gt_snd_enable(a->sound);
    gt_snd_open();
    build_base(a);
    gt_ui_hud_init(a);
    a->worker_on = aos_hal_worker_start_on("golfito", worker_fn, a, WORKER_STACK, 0, 3);
    if (!a->worker_on) aos_hal_log("golfito", "no worker: everything on LVGL's thread");
    a->state = ST_MENU;
    gt_ui_menu(a, SC_TITLE);
    a->job = JOB_TITLE;
    a->timer = lv_timer_create(timer_cb, FRAME_MS, a);
#if defined(AOS_SIM) || defined(AOS_SIM_BUILTIN)
    a->sim_timer = lv_timer_create(sim_timer, 100, a);
#endif
    aos_hal_log("golfito", "open, %dx%d", a->sw, a->sh);
#if defined(AOS_SIM) || defined(AOS_SIM_BUILTIN)
    sim_switches(a);
#endif
    return a;
}


static bool gt_resize(aos_app_t *self, void *inst, lv_obj_t *root)
{
    (void)self;
    gt_app_t *a = (gt_app_t *)inst;
    a->run = false;
    wait_job(a, true);
    aos_hal_mutex_lock(a->mx);
    int w = lv_obj_get_width(root), h = lv_obj_get_height(root);
    if (w * h != a->sw * a->sh) {
        GT_FREE(a->fb);
        a->fb = (uint16_t *)GT_MALLOC((size_t)w * h * 2);
    }
    a->root = root;
    a->sw = w;
    a->sh = h;
    a->land = w > h;
    a->rot = aos_hal_display_get_rotation();
    a->baked = false;
    aos_hal_mutex_unlock(a->mx);
    if (!a->fb) return false;
    memset(a->fb, 0, (size_t)w * h * 2);
    present_alloc(a);
    a->panel = NULL;
    a->menu = NULL;
    aos_pad_menu_clear(&a->pmenu);
    gt_ui_hud_free(a);
    build_base(a);
    gt_ui_hud_init(a);
    if (a->state == ST_MENU) {
        gt_ui_menu(a, a->screen);
        a->job = JOB_TITLE;
    } else {
        /* the same hole again, painted for the new shape; the scores stay */
        a->flip_ok = flip_possible(a);
        a->state = ST_LOAD;
        lv_obj_remove_flag(a->loading, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(a->touch, LV_OBJ_FLAG_HIDDEN);
        a->job_done = false;
        a->job = JOB_HOLE;
    }
    return true;
}

static void gt_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    gt_app_t *a = (gt_app_t *)inst;
    if (!a) return;
    a->closing = true;
    a->run = false;
    wait_job(a, true);
    if (a->worker_on) aos_hal_worker_stop();
    if (a->timer) lv_timer_delete(a->timer);
    if (a->sim_timer) lv_timer_delete(a->sim_timer);
    gt_snd_close();
    gt_prefs_save(a);
    aos_hal_display_refresh_request(0);
    lv_obj_clean(a->root);
    gt_ui_hud_free(a);
    gt_world_free(&a->world);
    GT_FREE(a->img_mem);
    GT_FREE(a->fb);
    present_free(a);
    for (int c = 0; c < GT_COURSES; c++) GT_FREE(a->thumb[c]);
    lv_image_cache_drop(NULL);
    GT_FREE(a);
    gt_A = NULL;
}

static void gt_show(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    gt_snd_open();
    if (gt_A && gt_A->state == ST_PLAY) gt_snd_ambience(gt_A->hole.theme);
}

static void gt_hide(aos_app_t *self, void *inst)
{
    (void)self;
    gt_app_t *a = (gt_app_t *)inst;
    if (a && a->state == ST_PLAY) gt_play_hold(a);
    gt_snd_close();
}

static bool gt_back(aos_app_t *self, void *inst)
{
    (void)self;
    gt_app_t *a = (gt_app_t *)inst;
    if (!a) return false;
    if (a->state == ST_PLAY || a->state == ST_LOAD) {
        if (a->panel) gt_ui_panel_close(a);
        else gt_ui_panel(a, PN_PAUSE);
        return true;
    }
    if (a->screen != SC_TITLE) {
        gt_ui_menu(a, SC_TITLE);
        return true;
    }
    return false;
}

static bool gt_button(aos_app_t *self, void *inst, int ev)
{
    (void)self;
    gt_app_t *a = (gt_app_t *)inst;
    if (!a || a->state != ST_PLAY || ev != AOS_BUTTON_CLICK) return false;
    a->button_pause = true;
    return true;
}

/* The icon: a green with its cup, the flag and a ball. */
static const uint8_t GT_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, 0, 16, 84, 44, AIC_CIRCLE, AIC_C_LIT(0x2FD58C), 255),
    AIC_BORDER(AIC_DIV(26), AIC_C_LIT(0x168C5A), 255),
    AIC_RECT(AIC_CENTER, 10, 20, 16, 8, AIC_CIRCLE, AIC_C_LIT(0x0A2A1A), 255),
    AIC_RECT(AIC_CENTER, 11, -12, 4, 60, 2, AIC_C_LIT(0xFFFFFF), 255),
    AIC_RECT(AIC_CENTER, 23, -33, 22, 16, 3, AIC_C_LIT(0xFF3B5C), 255),
    AIC_RECT(AIC_CENTER, -20, 20, 18, 18, AIC_CIRCLE, AIC_C_LIT(0xFFFFFF), 255),
    AIC_RECT(AIC_CENTER, -23, 17, 6, 6, AIC_CIRCLE, AIC_C_LIT(0xD8E8F0), 255),
    AIC_END
};

static bool gt_init(aos_app_t *app)
{
    app->desc.id = "demo.golfito";
    app->desc.name = "Golfito";
    app->desc.icon = "G";
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a = 0x3FC8F0;
    app->desc.color_b = 0x1060B0;
    app->desc.order = 169;
    app->desc.flags = AOS_APP_FLAG_FULLSCREEN | AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_LONG_DRAG | AOS_APP_FLAG_NO_SWIPE;
    aos_icon_set_ops(app, GT_ICON, sizeof GT_ICON);
    app->create = gt_create;
    app->destroy = gt_destroy;
    app->resize = gt_resize;
    app->show = gt_show;
    app->hide = gt_hide;
    app->back = gt_back;
    app->button = gt_button;
    return true;
}

AOS_APP_ENTRY(gt_init);
