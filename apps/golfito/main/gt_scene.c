/*
 * GOLFITO - what is drawn every frame over the hole's picture (see gt_scene.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

#include "gt_scene.h"
#include "gt_phys.h"

#include <math.h>
#include <string.h>

#define PI_F 3.14159265f
#define K GT_KPROJ

static inline float fracf(float x)
{
    return x - floorf(x);
}

static inline float hsh(uint32_t a)
{
    return (float)(gt_hash(a) & 0xFFFF) / 65535.0f;
}

void gt_scene_proj(const gt_baked_t *bk, float cx, float cy, float z, float *px, float *py)
{
    float vx, vy;
    gt_view_fwd(&bk->v, cx, cy, &vx, &vy);
    *px = vx;
    *py = vy - z * bk->v.s * K;
}

/* the ground row of a course point (its depth) */
static float ground_vy(const gt_baked_t *bk, float cx, float cy)
{
    float vx, vy;
    gt_view_fwd(&bk->v, cx, cy, &vx, &vy);
    return vy;
}

/* ---- particles ---------------------------------------------------------------------------------------- */

static float frnd(gt_fx_t *fx)
{
    fx->rng ^= fx->rng << 13;
    fx->rng ^= fx->rng >> 17;
    fx->rng ^= fx->rng << 5;
    return (float)(fx->rng & 0xFFFF) / 65535.0f;
}

void gt_fx_reset(gt_fx_t *fx)
{
    uint32_t r = fx->rng ? fx->rng : 0x1234567u;
    memset(fx, 0, sizeof *fx);
    fx->rng = r;
}

static gt_part_t *part_new(gt_fx_t *fx)
{
    if (fx->n < GT_MAX_PART) return &fx->p[fx->n++];
    /* the oldest goes */
    int best = 0;
    for (int i = 1; i < fx->n; i++)
        if (fx->p[i].age / fx->p[i].life > fx->p[best].age / fx->p[best].life) best = i;
    return &fx->p[best];
}

void gt_fx_step(gt_fx_t *fx, float dt)
{
    int j = 0;
    for (int i = 0; i < fx->n; i++) {
        gt_part_t *p = &fx->p[i];
        p->age += dt;
        if (p->age >= p->life) continue;
        p->x += p->vx * dt;
        p->y += p->vy * dt;
        p->z += p->vz * dt;
        if (p->kind == GT_P_DROP || p->kind == GT_P_DOT || p->kind == GT_P_CONF) {
            p->vz -= 520.0f * dt;
            if (p->z < 0) {
                p->z = 0;
                p->vz = -p->vz * 0.3f;
                p->vx *= 0.6f;
                p->vy *= 0.6f;
            }
        }
        if (p->kind == GT_P_CONF) {
            p->vx *= 1.0f - 1.2f * dt;
            p->vy *= 1.0f - 1.2f * dt;
            if (p->vz < -60) p->vz = -60;
        }
        if (p->kind == GT_P_FW) {
            p->vz -= 60.0f * dt;
            p->vx *= 1.0f - 0.9f * dt;
            p->vy *= 1.0f - 0.9f * dt;
            p->vz *= 1.0f - 0.9f * dt;
        }
        fx->p[j++] = *p;
    }
    fx->n = j;
    for (int i = 0; i < GT_MAX_OBJS; i++) {
        fx->bump_flash[i] -= dt * 2.5f;
        if (fx->bump_flash[i] < 0) fx->bump_flash[i] = 0;
    }
    fx->portal_flash -= dt * 2.0f;
    if (fx->portal_flash < 0) fx->portal_flash = 0;
}

void gt_fx_splash(gt_fx_t *fx, float x, float y, uint32_t col, int n)
{
    for (int i = 0; i < n; i++) {
        gt_part_t *p = part_new(fx);
        float a = frnd(fx) * 2 * PI_F, sp = 40 + frnd(fx) * 120;
        p->x = x;
        p->y = y;
        p->z = 2;
        p->vx = cosf(a) * sp;
        p->vy = sinf(a) * sp * 0.7f;
        p->vz = 160 + frnd(fx) * 220;
        p->life = 0.7f + frnd(fx) * 0.5f;
        p->age = 0;
        p->col = col;
        p->kind = GT_P_DROP;
        p->size = (uint8_t)(2 + frnd(fx) * 3);
    }
    gt_fx_ring(fx, x, y, col);
}

void gt_fx_puff(gt_fx_t *fx, float x, float y, uint32_t col, int n)
{
    for (int i = 0; i < n; i++) {
        gt_part_t *p = part_new(fx);
        float a = frnd(fx) * 2 * PI_F, sp = 20 + frnd(fx) * 70;
        p->x = x;
        p->y = y;
        p->z = 1;
        p->vx = cosf(a) * sp;
        p->vy = sinf(a) * sp * 0.7f;
        p->vz = 40 + frnd(fx) * 90;
        p->life = 0.5f + frnd(fx) * 0.4f;
        p->age = 0;
        p->col = col;
        p->kind = GT_P_DOT;
        p->size = (uint8_t)(2 + frnd(fx) * 2);
    }
}

void gt_fx_confetti(gt_fx_t *fx, float x, float y, int n)
{
    static const uint32_t C[6] = { 0xFF3B5C, 0xFFD23F, 0x3FE0FF, 0x5CF07A, 0xB86BFF, 0xFFFFFF };
    for (int i = 0; i < n; i++) {
        gt_part_t *p = part_new(fx);
        float a = frnd(fx) * 2 * PI_F, sp = 60 + frnd(fx) * 220;
        p->x = x;
        p->y = y;
        p->z = 10;
        p->vx = cosf(a) * sp;
        p->vy = sinf(a) * sp * 0.6f;
        p->vz = 260 + frnd(fx) * 260;
        p->life = 1.6f + frnd(fx) * 1.2f;
        p->age = 0;
        p->col = C[(int)(frnd(fx) * 5.99f)];
        p->kind = GT_P_CONF;
        p->size = (uint8_t)(3 + frnd(fx) * 3);
    }
}

void gt_fx_stars(gt_fx_t *fx, float x, float y, uint32_t col, int n)
{
    for (int i = 0; i < n; i++) {
        gt_part_t *p = part_new(fx);
        float a = frnd(fx) * 2 * PI_F, sp = 30 + frnd(fx) * 90;
        p->x = x;
        p->y = y;
        p->z = 6 + frnd(fx) * 10;
        p->vx = cosf(a) * sp;
        p->vy = sinf(a) * sp * 0.7f;
        p->vz = 30 + frnd(fx) * 60;
        p->life = 0.5f + frnd(fx) * 0.5f;
        p->age = 0;
        p->col = col;
        p->kind = GT_P_STAR;
        p->size = (uint8_t)(3 + frnd(fx) * 3);
    }
}

void gt_fx_ring(gt_fx_t *fx, float x, float y, uint32_t col)
{
    gt_part_t *p = part_new(fx);
    memset(p, 0, sizeof *p);
    p->x = x;
    p->y = y;
    p->life = 0.6f;
    p->col = col;
    p->kind = GT_P_RING;
    p->size = 30;
}

static void fx_firework(gt_fx_t *fx, float x, float y, float z, uint32_t col)
{
    for (int i = 0; i < 26; i++) {
        gt_part_t *p = part_new(fx);
        float a = (float)i / 26.0f * 2 * PI_F, sp = 90 + frnd(fx) * 30;
        p->x = x;
        p->y = y;
        p->z = z;
        p->vx = cosf(a) * sp;
        p->vy = 0;
        p->vz = sinf(a) * sp;
        p->life = 1.1f + frnd(fx) * 0.4f;
        p->age = 0;
        p->col = col;
        p->kind = GT_P_FW;
        p->size = 3;
    }
}

void gt_fx_trail(gt_fx_t *fx, float x, float y, bool moving)
{
    if (!moving) {
        if (fx->ntrail > 0) fx->ntrail--;
        return;
    }
    memmove(&fx->trail[1], &fx->trail[0], sizeof(fx->trail[0]) * (GT_TRAIL - 1));
    fx->trail[0][0] = x;
    fx->trail[0][1] = y;
    if (fx->ntrail < GT_TRAIL) fx->ntrail++;
}

/* ---- the static parts, baked ----------------------------------------------------------------------- */

static void cyl(gt_dc_t *dc, float x, float yb, float r, float h, uint32_t c)
{
    const int N = 6;
    for (int i = 0; i < N; i++) {
        float a0 = -r + 2 * r * (float)i / N, a1 = -r + 2 * r * (float)(i + 1) / N;
        float m = (a0 + a1) * 0.5f / r;
        float k = 0.6f + 0.5f * (1.0f - (m + 0.45f) * (m + 0.45f));
        float q[8] = { x + a0, yb - h, x + a1 + 0.6f, yb - h, x + a1 + 0.6f, yb, x + a0, yb };
        gt_poly_fill(dc, q, 4, gt_scale_rgb(c, (int)(k * 256)), 255);
    }
    gt_ellipse_fill(dc, x, yb, r, r * 0.4f, gt_scale_rgb(c, 140), 255);
    gt_ellipse_fill(dc, x, yb - h, r, r * 0.4f, gt_scale_rgb(c, 290), 255);
}

void gt_scene_bake_objects(const gt_world_t *w, gt_baked_t *bk)
{
    const gt_hole_t *h = w->h;
    const gt_theme_t *th = &gt_themes[h->theme % GT_TH_COUNT];
    const float s = bk->v.s;
    gt_dc_t dc;
    gt_dc_init(&dc, &bk->img);
    dc.z = &bk->img;
    dc.zwrite = true;
    for (int i = 0; i < h->nobj; i++) {
        const gt_obj_t *o = &h->obj[i];
        float gz = gt_world_height(w, o->a[0], o->a[1]);
        float px, py;
        gt_scene_proj(bk, o->a[0], o->a[1], gz, &px, &py);
        dc.zval = (int)ground_vy(bk, o->a[0], o->a[1]) + 4;
        switch (o->kind) {
        case GT_O_BUMPER: {
            float r = o->a[2] * s;
            gt_ellipse_shade(&dc, px + 6 * s, py + 4 * s, r * 1.2f, r * 0.8f, 150, 0.6f);
            uint32_t c = th->accent[h->theme == GT_TH_CANDY ? 2 : 0];
            if (h->theme == GT_TH_CANDY) {
                static const uint32_t GC[4] = { 0xFF3B5C, 0x3FD06A, 0xFFB52F, 0x7A4BFF };
                c = GC[i & 3];
                cyl(&dc, px, py, r, 6 * s, gt_scale_rgb(c, 180));
                gt_sphere(&dc, px, py - 8 * s, r * 0.98f, c, 255);
                for (int k = 0; k < 7; k++) {
                    float a = (float)k * 0.9f + i, d = r * 0.55f * fracf(k * 0.37f + 0.2f);
                    gt_circle_fill(&dc, px + cosf(a) * d, py - 8 * s - r * 0.2f + sinf(a) * d * 0.7f, 1.4f * s, 0xFFFFFF, 220);
                }
            } else {
                cyl(&dc, px, py, r, 12 * s, gt_scale_rgb(c, 200));
                gt_ellipse_fill(&dc, px, py - 12 * s, r, r * 0.45f, 0xFFFFFF, 255);
                gt_ellipse_fill(&dc, px, py - 13 * s, r * 0.7f, r * 0.32f, c, 255);
                gt_sphere(&dc, px, py - 15 * s, r * 0.32f, 0xFFFFFF, 255);
            }
            break;
        }
        case GT_O_MAGNET: {
            float r = o->a[2] * s;
            /* the field, painted faint on the floor */
            for (int k = 1; k <= 3; k++) gt_ring(&dc, px, py, r * k / 3.2f, 2 * s, th->accent[1], 40);
            gt_ellipse_shade(&dc, px + 10 * s, py + 6 * s, 26 * s, 12 * s, 150, 0.6f);
            float hz = 24 * s;
            for (int k = 0; k <= 10; k++) {
                float a = PI_F + (float)k / 10.0f * PI_F;
                float x0 = px + cosf(a) * 16 * s, y0 = py - hz + sinf(a) * 12 * s;
                gt_circle_fill(&dc, x0, y0, 6 * s, 0xE0202A, 255);
            }
            gt_line(&dc, px - 16 * s, py - hz, px - 16 * s, py - 6 * s, 12 * s, 0xE0202A, 255);
            gt_line(&dc, px + 16 * s, py - hz, px + 16 * s, py - 6 * s, 12 * s, 0xB01820, 255);
            gt_rect_fill(&dc, (int)(px - 22 * s), (int)(py - 10 * s), (int)(px - 10 * s), (int)(py - 1 * s), 0xE8ECF2, 255);
            gt_rect_fill(&dc, (int)(px + 10 * s), (int)(py - 10 * s), (int)(px + 22 * s), (int)(py - 1 * s), 0xB8C0CC, 255);
            gt_line(&dc, px - 18 * s, py - hz - 8 * s, px - 6 * s, py - hz - 12 * s, 2 * s, 0xFF8A90, 200);
            break;
        }
        case GT_O_PORTAL: {
            for (int e = 0; e < 2; e++) {
                float qx, qy;
                float cx = o->a[e * 2], cy = o->a[e * 2 + 1];
                gt_scene_proj(bk, cx, cy, gt_world_height(w, cx, cy), &qx, &qy);
                dc.zval = (int)ground_vy(bk, cx, cy) + 4;
                uint32_t c = e ? th->accent[2] : th->accent[0];
                gt_ellipse_fill(&dc, qx, qy, 22 * s, 16 * s, 0x0A0A1A, 255);
                gt_ring(&dc, qx, qy, 20 * s, 4 * s, c, 255);
                gt_ring(&dc, qx, qy, 14 * s, 2 * s, gt_scale_rgb(c, 180), 200);
                gt_glow(&dc, qx, qy, 30 * s, c, 90);
            }
            break;
        }
        case GT_O_TURNSTILE:
            gt_sphere(&dc, px, py - th->wall_h * s * K - 6 * s, 10 * s, th->accent[0], 255);
            break;
        case GT_O_PENDULUM: {
            float post = o->a[2] + o->a[4] + 18;
            for (int e = -1; e <= 1; e += 2) {
                float cx = o->a[0] + (o->a[6] > 0.5f ? 0 : e * post), cy = o->a[1] + (o->a[6] > 0.5f ? e * post : 0);
                float qx, qy;
                gt_scene_proj(bk, cx, cy, gt_world_height(w, cx, cy), &qx, &qy);
                dc.zval = (int)ground_vy(bk, cx, cy) + 4;
                gt_ellipse_shade(&dc, qx + 20 * s, qy + 10 * s, 10 * s, 6 * s, 160, 0.6f);
                cyl(&dc, qx, qy, 8 * s, 80 * s * K, h->theme == GT_TH_REEF ? 0x6A5A4A : th->wall[1]);
            }
            break;
        }
        case GT_O_WINDMILL: {
            /* the tower over the house, the blades turn every frame */
            float fx0, fy0;
            float gy = o->a[1] + 34;
            gt_scene_proj(bk, o->a[0], o->a[1] - 10, gz + th->wall_h + 30, &fx0, &fy0);
            dc.zval = (int)ground_vy(bk, o->a[0], gy) - 2;
            uint32_t c1 = h->theme == GT_TH_FAIR ? 0xE3304F : 0xF4F0E8, c2 = h->theme == GT_TH_FAIR ? 0xFFD35A : 0x2F80C8;
            float bw = (o->a[2] + 30) * s, tw = 24 * s, th2 = 70 * s;
            float q[8] = { fx0 - bw, fy0, fx0 + bw, fy0, fx0 + tw, fy0 - th2, fx0 - tw, fy0 - th2 };
            gt_poly_grad(&dc, q, 4, gt_scale_rgb(c1, 280), gt_scale_rgb(c1, 190), fy0 - th2, fy0, 255);
            for (int k = 1; k < 4; k++) {
                float yy = fy0 - th2 * k / 4.0f, ww = bw + (tw - bw) * k / 4.0f;
                gt_line(&dc, fx0 - ww, yy, fx0 + ww, yy, 1.5f * s, gt_scale_rgb(c1, 150), 160);
            }
            float r[6] = { fx0 - tw - 8 * s, fy0 - th2, fx0 + tw + 8 * s, fy0 - th2, fx0, fy0 - th2 - 30 * s };
            gt_poly_grad(&dc, r, 3, gt_scale_rgb(c2, 300), c2, fy0 - th2 - 30 * s, fy0 - th2, 255);
            gt_rect_fill(&dc, (int)(fx0 - 7 * s), (int)(fy0 - th2 * 0.55f), (int)(fx0 + 7 * s), (int)(fy0 - th2 * 0.35f), 0x2A3A5A, 255);
            break;
        }
        default:
            break;
        }
    }
}

/* ---- every frame ------------------------------------------------------------------------------------- */

typedef struct {
    float vy;
    int16_t kind, idx;
} item_t;

enum { IT_BALL = 0, IT_TURN, IT_WIND, IT_PEND, IT_SLIDE, IT_FLAG };

static void dc_for(gt_frame_t *f, gt_dc_t *dc, float ground)
{
    gt_dc_init(dc, f->dst);
    dc->z = &f->bk->img;
    dc->zox = f->camx;
    dc->zoy = f->camy;
    dc->zval = (int)ground;
}

#define SX(px) ((px) - (float)f->camx)
#define SY(py) ((py) - (float)f->camy)

static bool on_screen(gt_frame_t *f, float px, float py, float r)
{
    float x = SX(px), y = SY(py);
    return x > -r && y > -r && x < f->dst->w + r && y < f->dst->h + r;
}

/* ---- the scenery's life ---- */

static void life(gt_frame_t *f, gt_dc_t *dc)
{
    const gt_baked_t *bk = f->bk;
    const float t = f->anim;
    const int theme = f->w->h->theme;
    const uint32_t seed = f->w->h->seed;
    /* the water: sparkles that come and go */
    for (int i = 0; i < bk->nspark; i++) {
        float px = bk->spark[i][0], py = bk->spark[i][1];
        if (!on_screen(f, px, py, 8)) continue;
        float ph = hsh((uint32_t)i * 2654435761u) * 6.28f;
        float k = sinf(t * 1.7f + ph);
        if (k < 0.55f) continue;
        k = (k - 0.55f) / 0.45f;
        float x = SX(px) + sinf(t * 0.7f + ph) * 3, y = SY(py);
        switch (theme) {
        case GT_TH_CANDY:
            gt_ring(dc, x, y, 2 + k * 5, 1.5f, 0x9A6038, (int)(200 * (1 - k * 0.5f)));
            break;
        case GT_TH_SPACE:
            gt_glow(dc, x, y, 6 + 6 * k, 0xC8B8FF, (int)(180 * k));
            break;
        case GT_TH_REEF:
            gt_glow(dc, x, y - k * 10, 5 + 3 * k, 0x6FE4FF, (int)(170 * k));
            break;
        default:
            gt_line(dc, x - 5 * k, y, x + 5 * k, y, 1.6f, 0xFFFFFF, (int)(230 * k));
            gt_line(dc, x, y - 2.5f * k, x, y + 2.5f * k, 1.4f, 0xFFFFFF, (int)(180 * k));
            break;
        }
    }
    /* the lights the props left */
    for (int i = 0; i < bk->nlight; i++) {
        const gt_light_t *l = &bk->light[i];
        float px = l->x, py = l->y, k = (float)l->size / 10.0f;
        if (!on_screen(f, px, py, l->kind == GT_L_WHEEL ? 140 : 60)) continue;
        float x = SX(px), y = SY(py);
        float ph = (float)(l->seed & 255) * 0.0245f;
        dc->zval = (int)(py + 200);
        switch (l->kind) {
        case GT_L_TORCH: {
            float fl = 0.85f + 0.15f * sinf(t * 13 + ph) + 0.08f * sinf(t * 23 + ph * 2);
            gt_glow(dc, x, y - 4 * k, 22 * k * fl, 0xFF7A10, 70);
            float q[8] = { x - 6 * k, y, x, y - 22 * k * fl, x + 6 * k, y, x, y + 3 * k };
            gt_poly_fill(dc, q, 4, 0xFF5A10, 235);
            float q2[8] = { x - 3.5f * k, y, x + sinf(t * 9 + ph) * 1.5f, y - 14 * k * fl, x + 3.5f * k, y, x, y + 2 * k };
            gt_poly_fill(dc, q2, 4, 0xFFC840, 245);
            gt_ellipse_fill(dc, x, y - 1 * k, 1.8f * k, 3 * k, 0xFFF4C0, 255);
            break;
        }
        case GT_L_LAMP: {
            float fl = 0.85f + 0.15f * sinf(t * 2.0f + ph);
            gt_glow(dc, x, y, 26 * k * fl, 0xFFB850, 70);
            gt_glow(dc, x, y, 9 * k, 0xFFFFFF, 90);
            break;
        }
        case GT_L_BEACON: {
            bool on = fracf(t * 0.8f + ph) < 0.18f;
            uint32_t c = (l->seed & 1) ? 0xFF3040 : 0x40FF80;
            gt_circle_fill(dc, x, y, 3 * k, on ? 0xFFFFFF : gt_scale_rgb(c, 120), 255);
            if (on) gt_glow(dc, x, y, 26 * k, c, 200);
            break;
        }
        case GT_L_KELP: {
            dc->zval = (int)(py + 2);
            for (int strand = 0; strand < 2; strand++) {
                float bx = x + (strand * 2 - 1) * 4 * k, by = y;
                float lx = bx, ly = by;
                for (int j = 1; j <= 6; j++) {
                    float tt = (float)j / 6.0f;
                    float nx = bx + sinf(t * 1.3f + ph + strand + tt * 3.0f) * 14 * k * tt, ny = by - 90 * k * tt;
                    gt_line(dc, lx, ly, nx, ny, (6 - 4 * tt) * k, strand == 1 ? 0x3EA85A : 0x2E8A4A, 255);
                    if (j & 1) gt_ellipse_fill(dc, nx + 5 * k, ny, 5 * k, 2.5f * k, 0x5CC870, 220);
                    lx = nx;
                    ly = ny;
                }
            }
            break;
        }
        case GT_L_VENT: {
            for (int j = 0; j < 5; j++) {
                float u = fracf(t * 0.45f + j * 0.2f + ph);
                float bx = x + sinf(u * 9 + j) * 6 * k, by = y - u * 150 * k;
                gt_ring(dc, bx, by, (2 + u * 4) * k, 1.2f, 0xCFF8FF, (int)(220 * (1 - u)));
            }
            break;
        }
        case GT_L_WHEEL: {
            k = (float)l->size / 100.0f;
            float R = 92 * k, a0 = t * 0.35f;
            gt_ring(dc, x, y, R, 5 * k, 0xC8D0E8, 255);
            gt_ring(dc, x, y, R * 0.55f, 3 * k, 0xA0A8C8, 255);
            static const uint32_t GC[6] = { 0xFF3B5C, 0xFFD23F, 0x3FE0FF, 0x5CF07A, 0xB86BFF, 0xFF8A2F };
            for (int j = 0; j < 12; j++) {
                float a = a0 + (float)j * PI_F / 6;
                float ex = x + cosf(a) * R, ey = y + sinf(a) * R;
                gt_line(dc, x, y, ex, ey, 2 * k, 0xB0B8D0, 255);
                bool on = ((int)(t * 4) + j) % 3 == 0;
                gt_circle_fill(dc, ex, ey, 3 * k, on ? 0xFFFFFF : 0xFFE070, 255);
                if (on) gt_glow(dc, ex, ey, 14 * k, 0xFFE070, 150);
                gt_line(dc, ex, ey, ex, ey + 10 * k, 1.5f * k, 0x606880, 255);
                gt_ellipse_fill(dc, ex, ey + 16 * k, 9 * k, 7 * k, GC[j % 6], 255);
            }
            gt_sphere(dc, x, y, 9 * k, 0xFFD35A, 255);
            break;
        }
        case GT_L_PLANET: {
            float a = t * 0.2f;
            float rx = l->size * 1.45f, ry = l->size * 0.3f;
            gt_glow(dc, x + cosf(a) * rx, y + 8 + sinf(a) * ry, 12, 0xFFFFFF, 150);
            break;
        }
        default:
            break;
        }
    }
    /* lights along the walls */
    if (theme == GT_TH_FAIR || theme == GT_TH_SPACE) {
        for (int i = 0; i < bk->nedge; i++) {
            float px = bk->edge[i][0], py = bk->edge[i][1];
            if (!on_screen(f, px, py, 20)) continue;
            float x = SX(px), y = SY(py);
            dc->zval = (int)(py + 20 + f->th->wall_h * K);
            if (theme == GT_TH_FAIR) {
                bool on = ((i + (int)(t * 5)) % 4) < 2;
                uint32_t c = (i % 3 == 0) ? 0xFFE46B : ((i % 3 == 1) ? 0xFF5CD6 : 0x5CF0FF);
                gt_circle_fill(dc, x, y, 3.2f, on ? 0xFFFFFF : gt_scale_rgb(c, 150), 255);
                if (on) gt_glow(dc, x, y, 14, c, 170);
            } else {
                float k = fracf(t * 0.5f - (float)i * 0.04f);
                if (k < 0.15f) gt_glow(dc, x, y, 16, 0x3CF2FF, (int)(220 * (1 - k / 0.15f)));
            }
        }
    }
    /* what lives on the ground and in the air */
    dc->z = NULL;
    switch (theme) {
    case GT_TH_BEACH:
        /* gulls with their shadows */
        for (int i = 0; i < 3; i++) {
            float sp = 50 + 20 * hsh(seed + i);
            float span = (float)bk->v.vw + 300;
            float u = fmodf(t * sp + hsh(seed * 3 + i) * span, span) - 150;
            float px = bk->v.rot ? u : u, py = (float)bk->v.vh * (0.2f + 0.6f * hsh(seed + 17 * i)) + sinf(t * 0.5f + i) * 40;
            if (bk->v.rot == 0) {
                px = fmodf(t * sp * 0.8f + hsh(seed * 5 + i) * (bk->v.vw + 300), (float)bk->v.vw + 300) - 150;
            }
            float x = SX(px), y = SY(py);
            if (x < -60 || x > f->dst->w + 60 || y < -60 || y > f->dst->h + 120) continue;
            float flap = sinf(t * 7 + i * 2);
            gt_ellipse_shade(dc, x + 60, y + 90, 10, 4, 170, 0.7f);
            gt_line(dc, x, y, x - 14, y - 6 - flap * 6, 3, 0xFFFFFF, 255);
            gt_line(dc, x, y, x + 14, y - 6 - flap * 6, 3, 0xF0F0F0, 255);
            gt_line(dc, x - 14, y - 6 - flap * 6, x - 20, y - 2 - flap * 8, 2, 0x404040, 255);
            gt_line(dc, x + 14, y - 6 - flap * 6, x + 20, y - 2 - flap * 8, 2, 0x404040, 255);
            gt_circle_fill(dc, x + 3, y, 2, 0xFFB020, 255);
        }
        /* crabs walking sideways on the sand */
        for (int i = 0; i < bk->nstar && i < 4; i++) {
            int j = (int)(hsh(seed + 99 * i) * (bk->nstar - 1));
            float px = bk->star[j][0] + sinf(t * 0.6f + i) * 30, py = bk->star[j][1];
            if (!on_screen(f, px, py, 20)) continue;
            float x = SX(px), y = SY(py);
            float leg = sinf(t * 10 + i) * 2;
            gt_ellipse_fill(dc, x, y, 8, 5, 0xE8402A, 255);
            for (int e = -1; e <= 1; e += 2) {
                gt_line(dc, x + 6 * e, y + 1, x + 11 * e, y + 4 + leg * e, 1.5f, 0xC0301F, 255);
                gt_circle_fill(dc, x + 9 * e, y - 5, 2.6f, 0xFF5A40, 255);
            }
            gt_circle_fill(dc, x - 2, y - 4, 1.4f, 0x000000, 255);
            gt_circle_fill(dc, x + 2, y - 4, 1.4f, 0x000000, 255);
        }
        break;
    case GT_TH_CANDY:
        for (int i = 0; i < bk->nstar; i += 3) {
            float px = bk->star[i][0], py = bk->star[i][1];
            if (!on_screen(f, px, py, 10)) continue;
            float k = sinf(t * 2.3f + i);
            if (k < 0.8f) continue;
            k = (k - 0.8f) * 5;
            float x = SX(px), y = SY(py) - 6;
            gt_line(dc, x - 6 * k, y, x + 6 * k, y, 1.5f, 0xFFFFFF, 230);
            gt_line(dc, x, y - 6 * k, x, y + 6 * k, 1.5f, 0xFFFFFF, 230);
        }
        /* bubbles of sugar floating up */
        for (int i = 0; i < 10; i++) {
            float u = fracf(t * 0.06f + hsh(seed + i * 31));
            float px = hsh(seed + i * 7) * bk->v.vw + sinf(t + i) * 20;
            float py = (float)bk->v.vh * (1.0f - u);
            if (!on_screen(f, px, py, 20)) continue;
            gt_ring(dc, SX(px), SY(py), 7, 1.5f, 0xFFFFFF, 160);
            gt_circle_fill(dc, SX(px) - 2, SY(py) - 2, 2, 0xFFFFFF, 200);
        }
        break;
    case GT_TH_JUNGLE:
        /* fireflies */
        for (int i = 0; i < bk->nstar && i < 40; i++) {
            float px = bk->star[i][0] + sinf(t * 0.7f + i * 1.7f) * 26, py = bk->star[i][1] - 20 + sinf(t * 0.9f + i) * 18;
            if (!on_screen(f, px, py, 20)) continue;
            float k = 0.5f + 0.5f * sinf(t * 3 + i * 2.1f);
            gt_glow(dc, SX(px), SY(py), 10, 0xC8FF60, (int)(200 * k));
            gt_circle_fill(dc, SX(px), SY(py), 1.6f, 0xF4FFB0, (int)(255 * k));
        }
        /* butterflies */
        for (int i = 0; i < 3; i++) {
            float cx = hsh(seed + i * 11) * bk->v.vw, cy = hsh(seed + i * 13) * bk->v.vh;
            float px = cx + sinf(t * 0.4f + i) * 120, py = cy + sinf(t * 0.6f + i * 2) * 80 - 40;
            if (!on_screen(f, px, py, 20)) continue;
            float w = fabsf(sinf(t * 12 + i)) * 7 + 2;
            uint32_t c = i == 0 ? 0xFF8A20 : (i == 1 ? 0x3FB8FF : 0xFF4FA0);
            gt_ellipse_fill(dc, SX(px) - w * 0.6f, SY(py), w, 5, c, 255);
            gt_ellipse_fill(dc, SX(px) + w * 0.6f, SY(py), w, 5, c, 255);
            gt_line(dc, SX(px), SY(py) - 4, SX(px), SY(py) + 4, 1.5f, 0x202020, 255);
        }
        break;
    case GT_TH_SPACE: {
        for (int i = 0; i < bk->nstar; i += 2) {
            float px = bk->star[i][0], py = bk->star[i][1];
            if (!on_screen(f, px, py, 10)) continue;
            float k = sinf(t * (1.5f + (i & 3) * 0.5f) + i);
            if (k < 0.6f) continue;
            k = (k - 0.6f) * 2.5f;
            gt_glow(dc, SX(px), SY(py), 7 * k + 2, 0xFFFFFF, (int)(220 * k));
        }
        /* a shooting star now and then */
        float slot = floorf(t / 4.0f), u = (t - slot * 4.0f) / 0.7f;
        if (u < 1) {
            float sx0 = hsh((uint32_t)slot * 7 + seed) * f->dst->w, sy0 = hsh((uint32_t)slot * 13 + seed) * f->dst->h * 0.6f;
            float x = sx0 + u * 260, y = sy0 + u * 120;
            gt_line(dc, x - 60, y - 28, x, y, 2.5f, 0xFFFFFF, (int)(200 * (1 - u)));
            gt_glow(dc, x, y, 10, 0xBFE8FF, (int)(230 * (1 - u)));
        }
        break;
    }
    case GT_TH_FAIR: {
        /* fireworks: one burst every 2.5 s above the screen's upper half */
        float slot = floorf(t / 2.5f), u = t - slot * 2.5f;
        if (u < 0.03f && f->fx) {
            static const uint32_t FC[4] = { 0xFF5CD6, 0x5CF0FF, 0xFFE46B, 0x7CFF6B };
            float x = (float)f->camx + hsh((uint32_t)slot + seed) * f->dst->w;
            float y = (float)f->camy + f->dst->h * (0.25f + 0.25f * hsh((uint32_t)slot * 3 + seed));
            fx_firework(f->fx, x, y + 160, 160, FC[(int)slot & 3]);
        }
        break;
    }
    case GT_TH_REEF:
        /* fish crossing */
        for (int i = 0; i < 6; i++) {
            float sp = 40 + 30 * hsh(seed + i * 5);
            float span = (float)(bk->v.rot ? bk->v.vw : bk->v.vw) + 200;
            float dir = (i & 1) ? 1.0f : -1.0f;
            float u = fmodf(t * sp + hsh(seed + i) * span, span) - 100;
            float px = dir > 0 ? u : span - 200 - u;
            float py = hsh(seed + i * 3) * bk->v.vh + sinf(t + i) * 20;
            if (!on_screen(f, px, py, 40)) continue;
            static const uint32_t FC[4] = { 0xFF8A20, 0xFFE040, 0x40C8FF, 0xFF5090 };
            uint32_t c = FC[i & 3];
            float x = SX(px), y = SY(py);
            for (int k = 0; k < 3; k++) {
                float ox = -dir * k * 22, oy = (k - 1) * 10 + sinf(t * 2 + k) * 3;
                float tw = sinf(t * 10 + k + i) * 3;
                float q[6] = { x + ox - dir * 10, y + oy, x + ox - dir * 17, y + oy - 6 + tw, x + ox - dir * 17, y + oy + 6 + tw };
                gt_poly_fill(dc, q, 3, gt_scale_rgb(c, 200), 255);
                gt_ellipse_fill(dc, x + ox, y + oy, 11, 6, c, 255);
                gt_line(dc, x + ox - dir * 2, y + oy - 5, x + ox - dir * 2, y + oy + 5, 2, 0xFFFFFF, 160);
                gt_circle_fill(dc, x + ox + dir * 6, y + oy - 1, 1.6f, 0x000000, 255);
            }
        }
        break;
    }
}

/* ---- the moving things ---- */

static void draw_turnstile(gt_frame_t *f, const gt_obj_t *o)
{
    gt_mover_t m;
    gt_mover_at(o, f->t, &m);
    const float s = f->bk->v.s;
    float gz = gt_world_height(f->w, o->a[0], o->a[1]);
    float hz = gz + f->th->wall_h * 0.9f;
    float hx, hy;
    gt_scene_proj(f->bk, o->a[0], o->a[1], hz, &hx, &hy);
    gt_dc_t dc;
    dc_for(f, &dc, ground_vy(f->bk, o->a[0], o->a[1]) + o->a[2] * s);
    dc.ghost = 0;
    int n = (int)o->a[3];
    uint32_t c = f->th->accent[0], c2 = f->th->wall[0];
    for (int pass = 0; pass < 2; pass++) {
        for (int k = 0; k < n; k++) {
            float a = m.ang + (float)k * 2.0f * PI_F / (float)n;
            float tx = o->a[0] + cosf(a) * o->a[2], ty = o->a[1] + sinf(a) * o->a[2];
            float ex, ey;
            if (pass == 0) {
                /* the shadows on the green */
                float sx0, sy0;
                gt_scene_proj(f->bk, o->a[0] + 9, o->a[1] + 7, gz, &sx0, &sy0);
                gt_scene_proj(f->bk, tx + 9, ty + 7, gz, &ex, &ey);
                gt_line(&dc, SX(sx0), SY(sy0), SX(ex), SY(ey), 10 * s, 0x000000, 70);
                continue;
            }
            gt_scene_proj(f->bk, tx, ty, hz, &ex, &ey);
            gt_line(&dc, SX(hx), SY(hy) + 4 * s, SX(ex), SY(ey) + 4 * s, 12 * s, gt_scale_rgb(c, 150), 255);
            gt_line(&dc, SX(hx), SY(hy), SX(ex), SY(ey), 11 * s, c, 255);
            gt_line(&dc, SX(hx), SY(hy) - 2 * s, SX(ex), SY(ey) - 2 * s, 3 * s, gt_scale_rgb(c2, 300), 200);
            gt_sphere(&dc, SX(ex), SY(ey), 7 * s, c2, 255);
        }
    }
    gt_sphere(&dc, SX(hx), SY(hy), 12 * s, c2, 255);
}

static void draw_windmill(gt_frame_t *f, const gt_obj_t *o)
{
    gt_mover_t m;
    gt_mover_at(o, f->t, &m);
    const float s = f->bk->v.s;
    float gz = gt_world_height(f->w, o->a[0], o->a[1]);
    float hx, hy;
    gt_scene_proj(f->bk, o->a[0], o->a[1] - 10, gz + f->th->wall_h + 30 + 70 / K * 0.55f, &hx, &hy);
    gt_dc_t dc;
    dc_for(f, &dc, ground_vy(f->bk, o->a[0], o->a[1] + 40));
    bool fair = f->w->h->theme == GT_TH_FAIR;
    for (int k = 0; k < 4; k++) {
        /* angle 0 points down: the blade in the door */
        float a = m.ang + (float)k * PI_F * 0.5f + PI_F * 0.5f;
        float ca = cosf(a), sa = sinf(a);
        float L = 92 * s, w0 = 5 * s, w1 = 17 * s;
        float px = -sa, py = ca;
        float q[8] = { hx + ca * 10 * s + px * w0, hy + sa * 10 * s + py * w0, hx + ca * L + px * w1, hy + sa * L + py * w1,
                       hx + ca * L - px * 2 * s, hy + sa * L - py * 2 * s, hx + ca * 10 * s - px * 2 * s, hy + sa * 10 * s - py * 2 * s };
        for (int j = 0; j < 4; j++) {
            q[2 * j] = SX(q[2 * j]);
            q[2 * j + 1] = SY(q[2 * j + 1]);
        }
        gt_poly_fill(&dc, q, 4, fair ? ((k & 1) ? 0xFFD35A : 0xE3304F) : 0xF8F4EC, 245);
        gt_line(&dc, SX(hx), SY(hy), SX(hx + ca * L), SY(hy + sa * L), 3 * s, fair ? 0xFFF4B8 : 0x8A5E28, 255);
        for (int j = 1; j < 4; j++) {
            float d = L * j / 4.0f, ww = w0 + (w1 - w0) * j / 4.0f;
            gt_line(&dc, SX(hx + ca * d), SY(hy + sa * d), SX(hx + ca * d + px * ww), SY(hy + sa * d + py * ww), 1.5f * s,
                    0x8A5E28, 200);
            if (fair) {
                bool on = ((int)(f->anim * 6) + j + k) % 2;
                float bx = SX(hx + ca * d + px * ww * 0.5f), by = SY(hy + sa * d + py * ww * 0.5f);
                gt_circle_fill(&dc, bx, by, 2.5f * s, on ? 0xFFFFFF : 0xFFE070, 255);
                if (on) gt_glow(&dc, bx, by, 10 * s, 0xFFE070, 140);
            }
        }
    }
    gt_sphere(&dc, SX(hx), SY(hy), 8 * s, fair ? 0xFFD35A : 0xC03030, 255);
}

static void draw_pendulum(gt_frame_t *f, const gt_obj_t *o, int part)
{
    gt_mover_t m;
    gt_mover_at(o, f->t, &m);
    const float s = f->bk->v.s;
    float gz = gt_world_height(f->w, o->a[0], o->a[1]);
    float post = o->a[2] + o->a[4] + 18;
    bool along = o->a[6] > 0.5f;
    float topz = gz + 80;
    float ax, ay, bx, by, cx, cy;
    gt_scene_proj(f->bk, o->a[0] - (along ? 0 : post), o->a[1] - (along ? post : 0), topz, &ax, &ay);
    gt_scene_proj(f->bk, o->a[0] + (along ? 0 : post), o->a[1] + (along ? post : 0), topz, &bx, &by);
    gt_scene_proj(f->bk, o->a[0], o->a[1], topz, &cx, &cy);
    gt_dc_t dc;
    dc_for(f, &dc, ground_vy(f->bk, o->a[0], o->a[1]) + 2);
    int theme = f->w->h->theme;
    uint32_t bob = theme == GT_TH_JUNGLE ? 0x9A947A : (theme == GT_TH_REEF ? 0x50606A : f->th->accent[0]);
    if (part == 0) {
        /* the shadow and the bob */
        float shx, shy;
        gt_scene_proj(f->bk, m.x + m.z * 0.5f, m.y + m.z * 0.35f, gz, &shx, &shy);
        gt_ellipse_shade(&dc, SX(shx), SY(shy), o->a[4] * s * 1.1f, o->a[4] * s * 0.6f, 150, 0.6f);
        float px, py;
        gt_scene_proj(f->bk, m.x, m.y, gz + m.z, &px, &py);
        gt_line(&dc, SX(cx), SY(cy), SX(px), SY(py), 3 * s, theme == GT_TH_REEF ? 0x8A8070 : 0x6A5030, 255);
        if (theme == GT_TH_REEF) {
            /* an anchor */
            float r = o->a[4] * s;
            gt_line(&dc, SX(px), SY(py) - r, SX(px), SY(py) + r, 5 * s, bob, 255);
            gt_line(&dc, SX(px) - r * 0.6f, SY(py) - r * 0.5f, SX(px) + r * 0.6f, SY(py) - r * 0.5f, 4 * s, bob, 255);
            for (int e = -1; e <= 1; e += 2) gt_line(&dc, SX(px), SY(py) + r, SX(px) + e * r, SY(py) + r * 0.3f, 5 * s, bob, 255);
            gt_ring(&dc, SX(px), SY(py) - r - 4 * s, 4 * s, 2.5f * s, bob, 255);
        } else {
            gt_sphere(&dc, SX(px), SY(py), o->a[4] * s, bob, 255);
            if (theme == GT_TH_JUNGLE) {
                for (int k = -1; k <= 1; k++)
                    gt_line(&dc, SX(px) - o->a[4] * s * 0.7f, SY(py) + k * 6 * s, SX(px) + o->a[4] * s * 0.7f, SY(py) + k * 6 * s, 1.5f,
                            0x5E5A48, 140);
            }
        }
    } else {
        /* the beam, over everything under it */
        dc.zval = (int)ground_vy(f->bk, o->a[0], o->a[1]) + 8;
        gt_line(&dc, SX(ax), SY(ay) + 3 * s, SX(bx), SY(by) + 3 * s, 10 * s, gt_scale_rgb(f->th->wall[1], 150), 255);
        gt_line(&dc, SX(ax), SY(ay), SX(bx), SY(by), 9 * s, f->th->wall[1], 255);
        gt_line(&dc, SX(ax), SY(ay) - 2 * s, SX(bx), SY(by) - 2 * s, 2.5f * s, gt_scale_rgb(f->th->wall[0], 280), 220);
    }
}

static void draw_slider(gt_frame_t *f, const gt_obj_t *o)
{
    gt_mover_t m;
    gt_mover_at(o, f->t, &m);
    const float s = f->bk->v.s;
    float gz = gt_world_height(f->w, m.x, m.y);
    float hw = o->a[4], hh = o->a[5];
    int theme = f->w->h->theme;
    gt_dc_t dc;
    dc_for(f, &dc, ground_vy(f->bk, m.x, m.y) + hh * s);
    float px, py;
    gt_scene_proj(f->bk, m.x, m.y, gz, &px, &py);
    if (theme == GT_TH_FAIR || theme == GT_TH_REEF) {
        /* a duck, or a fish, the size of the block */
        float r = (hw > hh ? hw : hh) * s;
        float dir = m.vx + m.vy >= 0 ? 1.0f : -1.0f;
        if (f->bk->v.rot) dir = -dir;
        gt_ellipse_shade(&dc, SX(px) + 6 * s, SY(py) + 4 * s, r * 1.1f, r * 0.55f, 150, 0.6f);
        if (theme == GT_TH_FAIR) {
            gt_ellipse_fill(&dc, SX(px), SY(py) - 10 * s, r, r * 0.6f, 0xF2C020, 255);
            gt_ellipse_fill(&dc, SX(px) - 2 * s, SY(py) - 13 * s, r * 0.8f, r * 0.42f, 0xFFDC40, 255);
            gt_sphere(&dc, SX(px) + dir * r * 0.55f, SY(py) - 24 * s, 10 * s, 0xFFDC40, 255);
            float bq[6] = { SX(px) + dir * (r * 0.55f + 8 * s), SY(py) - 25 * s, SX(px) + dir * (r * 0.55f + 18 * s), SY(py) - 22 * s,
                            SX(px) + dir * (r * 0.55f + 8 * s), SY(py) - 19 * s };
            gt_poly_fill(&dc, bq, 3, 0xFF7A1A, 255);
            gt_circle_fill(&dc, SX(px) + dir * (r * 0.55f + 4 * s), SY(py) - 27 * s, 2 * s, 0x101010, 255);
        } else {
            float q[6] = { SX(px) - dir * r * 0.8f, SY(py) - 10 * s, SX(px) - dir * r * 1.4f, SY(py) - 20 * s,
                           SX(px) - dir * r * 1.4f, SY(py) };
            gt_poly_fill(&dc, q, 3, 0xE06010, 255);
            gt_ellipse_fill(&dc, SX(px), SY(py) - 10 * s, r, r * 0.55f, 0xFF8A20, 255);
            gt_line(&dc, SX(px), SY(py) - 10 * s - r * 0.5f, SX(px), SY(py) - 10 * s + r * 0.5f, 4 * s, 0xFFFFFF, 230);
            gt_circle_fill(&dc, SX(px) + dir * r * 0.55f, SY(py) - 13 * s, 3 * s, 0xFFFFFF, 255);
            gt_circle_fill(&dc, SX(px) + dir * r * 0.58f, SY(py) - 13 * s, 1.6f * s, 0x101010, 255);
        }
        return;
    }
    /* a block: its top and its front */
    float H = 20;
    float c[4][2];
    const float sx[4] = { -1, 1, 1, -1 }, sy[4] = { -1, -1, 1, 1 };
    for (int k = 0; k < 4; k++) gt_scene_proj(f->bk, m.x + sx[k] * hw, m.y + sy[k] * hh, gz + H, &c[k][0], &c[k][1]);
    float b[4][2];
    for (int k = 0; k < 4; k++) gt_scene_proj(f->bk, m.x + sx[k] * hw, m.y + sy[k] * hh, gz, &b[k][0], &b[k][1]);
    /* the shadow */
    float sh[8];
    for (int k = 0; k < 4; k++) {
        sh[2 * k] = SX(b[k][0]) + 10 * s;
        sh[2 * k + 1] = SY(b[k][1]) + 7 * s;
    }
    gt_poly_fill(&dc, sh, 4, 0x000000, 80);
    uint32_t top = theme == GT_TH_CANDY ? 0xFF9ACB : (theme == GT_TH_SPACE ? 0xC8D2E0 : (theme == GT_TH_JUNGLE ? 0xA8A288 : 0xC08A4E));
    /* the face toward the camera: the lowest edge on the screen */
    int lo = 0;
    for (int k = 1; k < 4; k++)
        if (c[k][1] + c[(k + 1) % 4][1] > c[lo][1] + c[(lo + 1) % 4][1]) lo = k;
    int l2 = (lo + 1) % 4;
    float fq[8] = { SX(c[lo][0]), SY(c[lo][1]), SX(c[l2][0]), SY(c[l2][1]), SX(b[l2][0]), SY(b[l2][1]), SX(b[lo][0]), SY(b[lo][1]) };
    gt_poly_fill(&dc, fq, 4, gt_scale_rgb(top, 160), 255);
    float tq[8];
    for (int k = 0; k < 4; k++) {
        tq[2 * k] = SX(c[k][0]);
        tq[2 * k + 1] = SY(c[k][1]);
    }
    gt_poly_fill(&dc, tq, 4, top, 255);
    if (theme == GT_TH_SPACE) {
        gt_line(&dc, (tq[0] + tq[6]) / 2, (tq[1] + tq[7]) / 2, (tq[2] + tq[4]) / 2, (tq[3] + tq[5]) / 2, 3 * s, 0x3CF2FF, 255);
        gt_line(&dc, fq[6], fq[7] - 3 * s, fq[4], fq[5] - 3 * s, 2 * s, 0xFFC040, 220);
    } else if (theme == GT_TH_CANDY) {
        for (int k = 1; k < 4; k++) {
            float u = k / 4.0f;
            gt_line(&dc, tq[0] + (tq[2] - tq[0]) * u, tq[1] + (tq[3] - tq[1]) * u, tq[6] + (tq[4] - tq[6]) * u,
                    tq[7] + (tq[5] - tq[7]) * u, 3 * s, 0xFFFFFF, 220);
        }
    } else {
        gt_line(&dc, tq[0], tq[1], tq[4], tq[5], 2 * s, gt_scale_rgb(top, 140), 200);
        gt_line(&dc, tq[2], tq[3], tq[6], tq[7], 2 * s, gt_scale_rgb(top, 140), 200);
    }
}

static void draw_glows(gt_frame_t *f)
{
    const gt_hole_t *h = f->w->h;
    const float s = f->bk->v.s, t = f->anim;
    gt_dc_t dc;
    for (int i = 0; i < h->nobj; i++) {
        const gt_obj_t *o = &h->obj[i];
        float gz = gt_world_height(f->w, o->a[0], o->a[1]);
        float px, py;
        gt_scene_proj(f->bk, o->a[0], o->a[1], gz, &px, &py);
        dc_for(f, &dc, ground_vy(f->bk, o->a[0], o->a[1]) + 30);
        dc.z = NULL;            /* on the floor: a wall in front would cut them straight */
        switch (o->kind) {
        case GT_O_BUMPER: {
            float k = f->fx ? f->fx->bump_flash[i] : 0;
            if (k <= 0) break;
            gt_ring(&dc, SX(px), SY(py) - 10 * s, o->a[2] * s * (1.2f + (1 - k) * 0.8f), 4 * s, 0xFFFFFF, (int)(255 * k));
            gt_glow(&dc, SX(px), SY(py) - 12 * s, o->a[2] * s * 2.2f, f->th->accent[1], (int)(220 * k));
            break;
        }
        case GT_O_MAGNET:
            if (!on_screen(f, px, py, o->a[2] * s)) break;
            for (int k = 0; k < 3; k++) {
                float u = fracf(t * 0.6f + k / 3.0f);
                gt_ring(&dc, SX(px), SY(py), o->a[2] * s * (1 - u), 2.5f * s, f->th->accent[1], (int)(150 * u));
            }
            gt_glow(&dc, SX(px), SY(py) - 24 * s, 24 * s, 0xFF6060, (int)(100 + 60 * sinf(t * 4)));
            break;
        case GT_O_PORTAL:
            for (int e = 0; e < 2; e++) {
                float qx, qy;
                float cx = o->a[e * 2], cy = o->a[e * 2 + 1];
                gt_scene_proj(f->bk, cx, cy, gt_world_height(f->w, cx, cy), &qx, &qy);
                if (!on_screen(f, qx, qy, 40)) continue;
                uint32_t c = e ? f->th->accent[2] : f->th->accent[0];
                float sp = e ? -3.0f : 3.0f;
                for (int k = 0; k < 6; k++) {
                    float a = t * sp + k * PI_F / 3;
                    float r = 6 * s + 10 * s * fracf(t * 0.8f + k / 6.0f);
                    gt_circle_fill(&dc, SX(qx) + cosf(a) * r, SY(qy) + sinf(a) * r * 0.72f, 2.4f * s, c, 230);
                }
                float fl = f->fx ? f->fx->portal_flash : 0;
                gt_glow(&dc, SX(qx), SY(qy), (26 + 20 * fl) * s, c, (int)(90 + 40 * sinf(t * 5 + e) + 150 * fl));
            }
            break;
        default:
            break;
        }
    }
}

static void draw_flag(gt_frame_t *f)
{
    const gt_hole_t *h = f->w->h;
    const float s = f->bk->v.s, t = f->anim;
    float gz = gt_world_height(f->w, h->cup_x, h->cup_y);
    float bx, by, tx, ty;
    gt_scene_proj(f->bk, h->cup_x, h->cup_y, gz, &bx, &by);
    gt_scene_proj(f->bk, h->cup_x, h->cup_y, gz + 78, &tx, &ty);
    gt_dc_t dc;
    dc_for(f, &dc, ground_vy(f->bk, h->cup_x, h->cup_y) + 2);
    /* lifts away when the ball is close */
    float near = 1e9f;
    for (int i = 0; i < f->nball; i++) {
        if (!f->ball[i].show) continue;
        float dx = f->ball[i].x - h->cup_x, dy = f->ball[i].y - h->cup_y;
        float d = sqrtf(dx * dx + dy * dy);
        if (d < near) near = d;
    }
    int a = near < 60 ? 70 : (near < 140 ? 70 + (int)((near - 60) / 80 * 185) : 255);
    if (f->cup_glow > 0) gt_glow(&dc, SX(bx), SY(by), 60 * s, f->th->flag, (int)(200 * f->cup_glow));
    gt_line(&dc, SX(bx) + 18 * s, SY(by) + 8 * s, SX(bx) + 50 * s, SY(by) + 30 * s, 3 * s, 0x000000, a / 4);
    gt_line(&dc, SX(bx), SY(by), SX(tx), SY(ty), 3 * s, 0xF4F4F4, a);
    float q[2 * 10];
    int n = 0;
    for (int k = 0; k <= 4; k++) {
        float u = k / 4.0f;
        q[2 * n] = SX(tx) + u * 34 * s;
        q[2 * n + 1] = SY(ty) + sinf(t * 6 - u * 3) * 3 * s * u;
        n++;
    }
    for (int k = 4; k >= 0; k--) {
        float u = k / 4.0f;
        q[2 * n] = SX(tx) + u * 34 * s;
        q[2 * n + 1] = SY(ty) + (22 - 11 * u) * s + sinf(t * 6 - u * 3) * 3 * s * u;
        if (k == 4) q[2 * n + 1] = SY(ty) + 11 * s + sinf(t * 6 - 3) * 3 * s;
        n++;
    }
    gt_poly_fill(&dc, q, n, f->th->flag, a);
    gt_circle_fill(&dc, SX(tx), SY(ty), 3 * s, 0xFFD040, a);
}

static void draw_ball(gt_frame_t *f, int i)
{
    const gt_ballview_t *b = &f->ball[i];
    const float s = f->bk->v.s;
    float r = GT_BALL_R * s * (b->dim ? 0.9f : 1.0f);
    float sink = 0;
    if (b->state == GT_B_CUP) {
        sink = b->cup_t / 0.25f;
        if (sink >= 1) return;
    }
    float gx, gy;
    gt_scene_proj(f->bk, b->x, b->y, b->z, &gx, &gy);
    float px, py;
    gt_scene_proj(f->bk, b->x, b->y, b->z + GT_BALL_R * (1 - sink * 1.6f), &px, &py);
    gt_dc_t dc;
    dc_for(f, &dc, ground_vy(f->bk, b->x, b->y) + r * 0.6f);
    dc.ghost = 90;
    if (sink == 0) gt_ellipse_shade(&dc, SX(gx) + 3.5f * s, SY(gy) + 2.5f * s, r * 1.15f, r * 0.62f, 140, 0.6f);
    uint32_t c = b->col;
    if (sink > 0) c = gt_scale_rgb(c, (int)(256 * (1 - sink * 0.7f)));
    gt_sphere(&dc, SX(px), SY(py), r * (1 - sink * 0.3f), c, b->dim ? 200 : 255);
    /* two dimples that turn with the roll */
    float sp = sqrtf(b->vx * b->vx + b->vy * b->vy);
    float dx = 0, dy = -1;
    if (sp > 1) {
        float vx, vy, ox, oy;
        gt_view_fwd(&f->bk->v, b->x + b->vx / sp, b->y + b->vy / sp, &vx, &vy);
        gt_view_fwd(&f->bk->v, b->x, b->y, &ox, &oy);
        dx = vx - ox;
        dy = vy - oy;
        float l = sqrtf(dx * dx + dy * dy);
        if (l > 0) {
            dx /= l;
            dy /= l;
        }
    }
    for (int k = 0; k < 2; k++) {
        float a = b->roll / GT_BALL_R + k * PI_F;
        float ca = cosf(a);
        if (ca < 0.15f) continue;
        float o = sinf(a) * r * 0.62f;
        float side = (k ? 0.3f : -0.3f) * r;
        gt_circle_fill(&dc, SX(px) + dx * o - dy * side, SY(py) + dy * o * 0.8f + dx * side, 1.5f * s * ca, gt_scale_rgb(c, 170), 150);
    }
    if (!b->dim && i == f->active && b->state == GT_B_REST && !f->aiming) {
        /* whose turn: a soft ring that breathes */
        float k = 0.5f + 0.5f * sinf(f->anim * 4);
        gt_ring(&dc, SX(gx), SY(gy), r * (1.8f + 0.4f * k), 2 * s, 0xFFFFFF, (int)(110 + 100 * k));
    }
}

static void draw_aim(gt_frame_t *f)
{
    const gt_ballview_t *b = &f->ball[f->active];
    const float s = f->bk->v.s;
    gt_dc_t dc;
    dc_for(f, &dc, 1e6f);
    dc.z = NULL;
    float gz = b->z + 2;
    /* the short guide: dots, fading */
    float pts[6];
    for (int k = 0; k < f->nguide; k++) gt_scene_proj(f->bk, f->guide[2 * k], f->guide[2 * k + 1], gz, &pts[2 * k], &pts[2 * k + 1]);
    float gone = 0, total = 0;
    for (int k = 0; k + 1 < f->nguide; k++) {
        float dx = pts[2 * k + 2] - pts[2 * k], dy = pts[2 * k + 3] - pts[2 * k + 1];
        total += sqrtf(dx * dx + dy * dy);
    }
    float phase = fracf(f->anim * 1.5f) * 16 * s;
    for (int k = 0; k + 1 < f->nguide; k++) {
        float x0 = pts[2 * k], y0 = pts[2 * k + 1], x1 = pts[2 * k + 2], y1 = pts[2 * k + 3];
        float dx = x1 - x0, dy = y1 - y0, l = sqrtf(dx * dx + dy * dy);
        if (l < 1) continue;
        for (float d = (k == 0 ? 22 * s + phase : phase); d < l; d += 16 * s) {
            float u = (gone + d) / (total + 1);
            int a = (int)(240 * (1 - u * 0.85f));
            gt_circle_fill(&dc, SX(x0 + dx * d / l), SY(y0 + dy * d / l), (k ? 2.6f : 3.4f) * s, 0xFFFFFF, a);
        }
        gone += l;
    }
    /* the power: an arrow out of the ball, green to red */
    float p = f->aim_pow;
    uint32_t col = p < 0.5f ? gt_lerp_rgb(0x4CE060, 0xFFE040, (int)(p * 2 * 255)) : gt_lerp_rgb(0xFFE040, 0xFF3030, (int)((p - 0.5f) * 2 * 255));
    float ex, ey, bx, by;
    gt_scene_proj(f->bk, b->x, b->y, gz, &bx, &by);
    float L = 16 + 70 * p;
    gt_scene_proj(f->bk, b->x + cosf(f->aim_ang) * L, b->y + sinf(f->aim_ang) * L, gz, &ex, &ey);
    float dx = ex - bx, dy = ey - by, l = sqrtf(dx * dx + dy * dy);
    if (l > 1) {
        dx /= l;
        dy /= l;
        float sx0 = SX(bx) + dx * 14 * s, sy0 = SY(by) + dy * 14 * s;
        float tx = SX(ex) + dx * 14 * s, ty = SY(ey) + dy * 14 * s;
        gt_line(&dc, sx0, sy0, tx, ty, 9 * s, 0x000000, 90);
        gt_line(&dc, sx0, sy0, tx, ty, 6 * s, col, 255);
        float q[6] = { tx + dx * 14 * s, ty + dy * 14 * s, tx - dy * 10 * s, ty + dx * 10 * s, tx + dy * 10 * s, ty - dx * 10 * s };
        gt_poly_fill(&dc, q, 3, col, 255);
    }
    /* the rubber band to the finger */
    if (f->finger) {
        gt_line(&dc, SX(bx), SY(by), f->fx_, f->fy_, 2.5f, 0xFFFFFF, 120);
        gt_ring(&dc, f->fx_, f->fy_, 16, 3, col, 200);
    }
}

static void draw_parts(gt_frame_t *f)
{
    if (!f->fx) return;
    gt_dc_t dc;
    dc_for(f, &dc, 1e6f);
    dc.z = NULL;
    for (int i = 0; i < f->fx->n; i++) {
        const gt_part_t *p = &f->fx->p[i];
        float u = p->age / p->life;
        int a = (int)(255 * (1 - u * u));
        float x = SX(p->x), y = SY(p->y - p->z * K);
        switch (p->kind) {
        case GT_P_DROP:
        case GT_P_DOT:
            gt_circle_fill(&dc, x, y, p->size * (1 - u * 0.5f), p->col, a);
            break;
        case GT_P_CONF: {
            float w = cosf(p->age * 9 + i) * p->size;
            gt_rect_fill(&dc, (int)(x - fabsf(w)), (int)(y - 2), (int)(x + fabsf(w) + 1), (int)(y + 2), p->col, a);
            break;
        }
        case GT_P_STAR:
            gt_glow(&dc, x, y, p->size * 3, p->col, a);
            gt_line(&dc, x - p->size, y, x + p->size, y, 1.5f, 0xFFFFFF, a);
            gt_line(&dc, x, y - p->size, x, y + p->size, 1.5f, 0xFFFFFF, a);
            break;
        case GT_P_RING:
            gt_ring(&dc, x, y, 6 + u * p->size, 3 * (1 - u) + 1, p->col, (int)(220 * (1 - u)));
            break;
        case GT_P_FW:
            gt_glow(&dc, x, y, 7, p->col, a);
            gt_circle_fill(&dc, x, y, 1.8f, 0xFFFFFF, a);
            break;
        }
    }
}

static void draw_trail(gt_frame_t *f)
{
    if (!f->fx || f->fx->ntrail < 2) return;
    gt_dc_t dc;
    dc_for(f, &dc, 1e6f);
    dc.z = NULL;
    const gt_ballview_t *b = &f->ball[f->active];
    for (int i = 1; i < f->fx->ntrail; i++) {
        float u = (float)i / GT_TRAIL;
        gt_line(&dc, SX(f->fx->trail[i - 1][0]), SY(f->fx->trail[i - 1][1]), SX(f->fx->trail[i][0]), SY(f->fx->trail[i][1]),
                GT_BALL_R * f->bk->v.s * 1.3f * (1 - u), b->col, (int)(90 * (1 - u)));
    }
}

#ifdef GT_HOST
#include <time.h>
double gt_prof[4];
static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}
#define PROF(i, x) do { double t0_ = now_s(); x; gt_prof[i] += now_s() - t0_; } while (0)
#else
#define PROF(i, x) x
#endif

void gt_scene_draw(gt_frame_t *f)
{
    gt_dc_t dc;
    dc_for(f, &dc, 0);
    dc.ghost = 0;
    PROF(0, life(f, &dc));
    PROF(1, draw_glows(f));
    draw_trail(f);
    /* the things that stand up, back to front */
    item_t it[GT_MAX_OBJS * 2 + 6];
    int n = 0;
    const gt_hole_t *h = f->w->h;
    for (int i = 0; i < h->nobj; i++) {
        const gt_obj_t *o = &h->obj[i];
        switch (o->kind) {
        case GT_O_TURNSTILE:
            it[n++] = (item_t){ ground_vy(f->bk, o->a[0], o->a[1]), IT_TURN, (int16_t)i };
            break;
        case GT_O_WINDMILL:
            it[n++] = (item_t){ ground_vy(f->bk, o->a[0], o->a[1] + 36), IT_WIND, (int16_t)i };
            break;
        case GT_O_PENDULUM: {
            gt_mover_t m;
            gt_mover_at(o, f->t, &m);
            it[n++] = (item_t){ ground_vy(f->bk, m.x, m.y), IT_PEND, (int16_t)i };
            it[n++] = (item_t){ ground_vy(f->bk, o->a[0], o->a[1]) + 0.5f, IT_PEND, (int16_t)(i + 100) };
            break;
        }
        case GT_O_SLIDER: {
            gt_mover_t m;
            gt_mover_at(o, f->t, &m);
            it[n++] = (item_t){ ground_vy(f->bk, m.x, m.y), IT_SLIDE, (int16_t)i };
            break;
        }
        default:
            break;
        }
    }
    it[n++] = (item_t){ ground_vy(f->bk, h->cup_x, h->cup_y), IT_FLAG, 0 };
    for (int i = 0; i < f->nball; i++) {
        if (!f->ball[i].show) continue;
        it[n++] = (item_t){ ground_vy(f->bk, f->ball[i].x, f->ball[i].y) + (i == f->active ? 0.2f : 0.1f), IT_BALL, (int16_t)i };
    }
    for (int i = 1; i < n; i++) {
        item_t x = it[i];
        int j = i - 1;
        while (j >= 0 && it[j].vy > x.vy) {
            it[j + 1] = it[j];
            j--;
        }
        it[j + 1] = x;
    }
    for (int i = 0; i < n; i++) {
        switch (it[i].kind) {
        case IT_BALL: draw_ball(f, it[i].idx); break;
        case IT_TURN: draw_turnstile(f, &h->obj[it[i].idx]); break;
        case IT_WIND: draw_windmill(f, &h->obj[it[i].idx]); break;
        case IT_PEND:
            if (it[i].idx >= 100) draw_pendulum(f, &h->obj[it[i].idx - 100], 1);
            else draw_pendulum(f, &h->obj[it[i].idx], 0);
            break;
        case IT_SLIDE: draw_slider(f, &h->obj[it[i].idx]); break;
        case IT_FLAG: draw_flag(f); break;
        }
    }
    if (f->aiming) draw_aim(f);
    draw_parts(f);
}
