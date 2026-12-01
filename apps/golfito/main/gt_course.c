/*
 * GOLFITO - building a hole and its grids (see gt_course.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

#include "gt_course.h"
#include "gt_fast.h"
#include "gt_mem.h"

#include <math.h>
#include <string.h>

#define PI_F 3.14159265f

void (*gt_yield_hook)(void);
volatile bool gt_abort;
volatile int gt_progress;
float gt_sin_tab[1025];
static bool s_fast;

void gt_fast_init(void)
{
    if (s_fast) return;
    for (int i = 0; i <= 1024; i++) gt_sin_tab[i] = sinf((float)i * (6.2831853f / 1024.0f));
    s_fast = true;
}

static float clampf(float v, float a, float b)
{
    return v < a ? a : (v > b ? b : v);
}

static float smooth01(float t)
{
    t = clampf(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

/* ---- building ---------------------------------------------------------------------------------- */

void gt_h_begin(gt_hole_t *h, const char *name, int par, float w, float l)
{
    uint8_t theme = h->theme, index = h->index;
    memset(h, 0, sizeof *h);
    h->theme = theme;
    h->index = index;
    h->name = name;
    h->par = (uint8_t)par;
    h->w = w;
    h->l = l;
    h->seed = 0x9E3779B9u * (uint32_t)(theme * 16 + index + 1);
}

static gt_shape_t *shape_new(gt_hole_t *h, int kind, int op)
{
    if (h->nsh >= GT_MAX_SHAPES) return NULL;
    gt_shape_t *s = &h->sh[h->nsh];
    memset(s, 0, sizeof *s);
    s->kind = (uint8_t)kind;
    s->op = (uint8_t)op;
    return s;
}

int gt_circle(gt_hole_t *h, int op, float x, float y, float r)
{
    gt_shape_t *s = shape_new(h, GT_SH_CIRCLE, op);
    if (!s) return -1;
    s->a[0] = x;
    s->a[1] = y;
    s->a[2] = r;
    s->bb[0] = x - r;
    s->bb[1] = y - r;
    s->bb[2] = x + r;
    s->bb[3] = y + r;
    return h->nsh++;
}

int gt_capsule(gt_hole_t *h, int op, float x0, float y0, float x1, float y1, float r)
{
    gt_shape_t *s = shape_new(h, GT_SH_CAPSULE, op);
    if (!s) return -1;
    s->a[0] = x0;
    s->a[1] = y0;
    s->a[2] = x1;
    s->a[3] = y1;
    s->a[4] = r;
    s->bb[0] = (x0 < x1 ? x0 : x1) - r;
    s->bb[1] = (y0 < y1 ? y0 : y1) - r;
    s->bb[2] = (x0 > x1 ? x0 : x1) + r;
    s->bb[3] = (y0 > y1 ? y0 : y1) + r;
    return h->nsh++;
}

int gt_box(gt_hole_t *h, int op, float cx, float cy, float hw, float hh, float ang_deg, float rad)
{
    gt_shape_t *s = shape_new(h, GT_SH_BOX, op);
    if (!s) return -1;
    float a = ang_deg * (PI_F / 180.0f);
    s->a[0] = cx;
    s->a[1] = cy;
    s->a[2] = hw;
    s->a[3] = hh;
    s->a[4] = cosf(a);
    s->a[5] = sinf(a);
    s->a[6] = rad;
    float ex = fabsf(s->a[4]) * hw + fabsf(s->a[5]) * hh;
    float ey = fabsf(s->a[5]) * hw + fabsf(s->a[4]) * hh;
    s->bb[0] = cx - ex;
    s->bb[1] = cy - ey;
    s->bb[2] = cx + ex;
    s->bb[3] = cy + ey;
    return h->nsh++;
}

int gt_rect(gt_hole_t *h, int op, float x0, float y0, float x1, float y1)
{
    return gt_box(h, op, (x0 + x1) * 0.5f, (y0 + y1) * 0.5f, fabsf(x1 - x0) * 0.5f, fabsf(y1 - y0) * 0.5f, 0, 0);
}

int gt_poly(gt_hole_t *h, int op, int n, const float *xy)
{
    if (h->npts + n > GT_MAX_PTS || n < 3) return -1;
    gt_shape_t *s = shape_new(h, GT_SH_POLY, op);
    if (!s) return -1;
    s->a[0] = (float)h->npts;
    s->a[1] = (float)n;
    s->bb[0] = s->bb[1] = 1e9f;
    s->bb[2] = s->bb[3] = -1e9f;
    for (int i = 0; i < n; i++) {
        gt_pt_t *p = &h->pts[h->npts++];
        p->x = xy[2 * i];
        p->y = xy[2 * i + 1];
        if (p->x < s->bb[0]) s->bb[0] = p->x;
        if (p->y < s->bb[1]) s->bb[1] = p->y;
        if (p->x > s->bb[2]) s->bb[2] = p->x;
        if (p->y > s->bb[3]) s->bb[3] = p->y;
    }
    return h->nsh++;
}

void gt_path(gt_hole_t *h, int op, float r, int n, const float *xy)
{
    for (int i = 0; i + 1 < n; i++) {
        gt_capsule(h, op, xy[2 * i], xy[2 * i + 1], xy[2 * i + 2], xy[2 * i + 3], r);
    }
}

void gt_arc(gt_hole_t *h, int op, float cx, float cy, float R, float a0, float a1, float r, int segs)
{
    if (segs < 1) segs = 1;
    float px = 0, py = 0;
    for (int i = 0; i <= segs; i++) {
        float a = (a0 + (a1 - a0) * (float)i / (float)segs) * (PI_F / 180.0f);
        float x = cx + cosf(a) * R, y = cy + sinf(a) * R;
        if (i > 0) gt_capsule(h, op, px, py, x, y, r);
        px = x;
        py = y;
    }
}

void gt_tee(gt_hole_t *h, float x, float y)
{
    h->tee_x = x;
    h->tee_y = y;
}

void gt_cup(gt_hole_t *h, float x, float y)
{
    h->cup_x = x;
    h->cup_y = y;
}

static gt_hop_t *hop_new(gt_hole_t *h, int kind, int shape)
{
    if (h->nhop >= GT_MAX_HOPS) return NULL;
    gt_hop_t *o = &h->hop[h->nhop++];
    memset(o, 0, sizeof *o);
    o->kind = (uint8_t)kind;
    o->shape = (int16_t)shape;
    return o;
}

void gt_hill(gt_hole_t *h, float x, float y, float r, float amp)
{
    gt_hop_t *o = hop_new(h, GT_H_HILL, -1);
    if (!o) return;
    o->a[0] = x;
    o->a[1] = y;
    o->a[2] = r;
    o->a[3] = amp;
}

void gt_tier(gt_hole_t *h, int shape, float height, float ramp)
{
    gt_hop_t *o = hop_new(h, GT_H_TIER, shape);
    if (!o) return;
    o->a[0] = height;
    o->a[1] = ramp;
}

void gt_slope(gt_hole_t *h, int shape, float nx, float ny, float grade, float ramp)
{
    gt_hop_t *o = hop_new(h, GT_H_SLOPE, shape);
    if (!o) return;
    float l = sqrtf(nx * nx + ny * ny);
    o->a[0] = nx / l;
    o->a[1] = ny / l;
    o->a[2] = grade;
    o->a[3] = ramp;
}

void gt_wave(gt_hole_t *h, int shape, float nx, float ny, float amp, float wl, float ramp)
{
    gt_hop_t *o = hop_new(h, GT_H_WAVE, shape);
    if (!o) return;
    float l = sqrtf(nx * nx + ny * ny);
    o->a[0] = nx / l;
    o->a[1] = ny / l;
    o->a[2] = amp;
    o->a[3] = wl;
    o->a[4] = ramp;
}

void gt_boost(gt_hole_t *h, int shape, float dir_deg)
{
    if (shape < 0 || h->nboost >= 4) return;
    float a = dir_deg * (PI_F / 180.0f);
    h->boost_dir[h->nboost][0] = cosf(a);
    h->boost_dir[h->nboost][1] = sinf(a);
    h->sh[shape].aux = (uint8_t)h->nboost++;
}

static gt_obj_t *obj_new(gt_hole_t *h, int kind)
{
    if (h->nobj >= GT_MAX_OBJS) return NULL;
    gt_obj_t *o = &h->obj[h->nobj++];
    memset(o, 0, sizeof *o);
    o->kind = (uint8_t)kind;
    return o;
}

void gt_turnstile(gt_hole_t *h, float x, float y, float len, int n, float speed, float phase)
{
    gt_obj_t *o = obj_new(h, GT_O_TURNSTILE);
    if (!o) return;
    o->a[0] = x;
    o->a[1] = y;
    o->a[2] = len;
    o->a[3] = (float)n;
    o->a[4] = speed;
    o->a[5] = 6.0f;
    o->a[6] = phase;
    gt_circle(h, GT_OP_SOLID, x, y, 11.0f);
}

void gt_windmill(gt_hole_t *h, float x, float y, float halfw, float speed, float phase)
{
    gt_obj_t *o = obj_new(h, GT_O_WINDMILL);
    if (!o) return;
    o->a[0] = x;
    o->a[1] = y;
    o->a[2] = halfw;
    o->a[3] = speed;
    o->a[4] = phase;
    /* the house: two blocks beside the door and a roof over it */
    gt_box(h, GT_OP_SOLID, x - halfw - 36, y, 36, 34, 0, 4);
    gt_box(h, GT_OP_SOLID, x + halfw + 36, y, 36, 34, 0, 4);
    gt_box(h, GT_OP_ROOF, x, y, halfw + 2, 34, 0, 0);
}

void gt_pendulum(gt_hole_t *h, float x, float y, float amp, float period, float bob, float phase, int along)
{
    gt_obj_t *o = obj_new(h, GT_O_PENDULUM);
    if (!o) return;
    o->a[0] = x;
    o->a[1] = y;
    o->a[2] = amp;
    o->a[3] = period;
    o->a[4] = bob;
    o->a[5] = phase;
    o->a[6] = (float)along;
}

void gt_slider(gt_hole_t *h, float x0, float y0, float x1, float y1, float hw, float hh, float period, float phase)
{
    gt_obj_t *o = obj_new(h, GT_O_SLIDER);
    if (!o) return;
    o->a[0] = x0;
    o->a[1] = y0;
    o->a[2] = x1;
    o->a[3] = y1;
    o->a[4] = hw;
    o->a[5] = hh;
    o->a[6] = period;
    o->a[7] = phase;
}

void gt_bumper(gt_hole_t *h, float x, float y, float r)
{
    gt_obj_t *o = obj_new(h, GT_O_BUMPER);
    if (!o) return;
    o->a[0] = x;
    o->a[1] = y;
    o->a[2] = r;
}

void gt_magnet(gt_hole_t *h, float x, float y, float radius, float strength)
{
    gt_obj_t *o = obj_new(h, GT_O_MAGNET);
    if (!o) return;
    o->a[0] = x;
    o->a[1] = y;
    o->a[2] = radius;
    o->a[3] = strength;
}

void gt_portal(gt_hole_t *h, float x0, float y0, float x1, float y1, float turn_deg)
{
    gt_obj_t *o = obj_new(h, GT_O_PORTAL);
    if (!o) return;
    o->a[0] = x0;
    o->a[1] = y0;
    o->a[2] = x1;
    o->a[3] = y1;
    o->a[4] = turn_deg * (PI_F / 180.0f);
}

/* ---- distances ---------------------------------------------------------------------------------- */

static float seg_dist(float px, float py, float ax, float ay, float bx, float by)
{
    float dx = bx - ax, dy = by - ay;
    float l2 = dx * dx + dy * dy;
    float t = l2 > 0 ? ((px - ax) * dx + (py - ay) * dy) / l2 : 0;
    t = clampf(t, 0.0f, 1.0f);
    float ex = px - (ax + dx * t), ey = py - (ay + dy * t);
    return sqrtf(ex * ex + ey * ey);
}

float gt_shape_sd(const gt_hole_t *h, const gt_shape_t *s, float x, float y)
{
    switch (s->kind) {
    case GT_SH_CIRCLE: {
        float dx = x - s->a[0], dy = y - s->a[1];
        return s->a[2] - sqrtf(dx * dx + dy * dy);
    }
    case GT_SH_CAPSULE:
        return s->a[4] - seg_dist(x, y, s->a[0], s->a[1], s->a[2], s->a[3]);
    case GT_SH_BOX: {
        float dx = x - s->a[0], dy = y - s->a[1];
        float lx = dx * s->a[4] + dy * s->a[5];
        float ly = -dx * s->a[5] + dy * s->a[4];
        float r = s->a[6];
        float qx = fabsf(lx) - (s->a[2] - r), qy = fabsf(ly) - (s->a[3] - r);
        float mx = qx > 0 ? qx : 0, my = qy > 0 ? qy : 0;
        float out = sqrtf(mx * mx + my * my);
        float in = qx > qy ? qx : qy;
        if (in > 0) in = 0;
        return -(out + in - r);
    }
    case GT_SH_POLY: {
        int i0 = (int)s->a[0], n = (int)s->a[1];
        const gt_pt_t *v = &h->pts[i0];
        float dx = x - v[0].x, dy = y - v[0].y;
        float d = dx * dx + dy * dy;
        float sg = 1.0f;
        for (int i = 0, j = n - 1; i < n; j = i, i++) {
            float ex = v[j].x - v[i].x, ey = v[j].y - v[i].y;
            float wx = x - v[i].x, wy = y - v[i].y;
            float l2 = ex * ex + ey * ey;
            float t = l2 > 0 ? clampf((wx * ex + wy * ey) / l2, 0.0f, 1.0f) : 0;
            float bx = wx - ex * t, by = wy - ey * t;
            float dd = bx * bx + by * by;
            if (dd < d) d = dd;
            bool c1 = y >= v[i].y, c2 = y < v[j].y, c3 = ex * wy > ey * wx;
            if ((c1 && c2 && c3) || (!c1 && !c2 && !c3)) sg = -sg;
        }
        return -sg * sqrtf(d);
    }
    }
    return -1e9f;
}

/* ---- the world -------------------------------------------------------------------------------------- */

static float hop_value(const gt_hole_t *h, const gt_hop_t *o, float x, float y)
{
    if (o->kind == GT_H_HILL) {
        float dx = x - o->a[0], dy = y - o->a[1];
        float d = sqrtf(dx * dx + dy * dy);
        if (d >= o->a[2]) return 0;
        return o->a[3] * 0.5f * (1.0f + gt_cos(PI_F * d / o->a[2]));
    }
    if (o->shape < 0 || o->shape >= h->nsh) return 0;
    const gt_shape_t *s = &h->sh[o->shape];
    float sd = gt_shape_sd(h, s, x, y);
    if (sd <= 0) return 0;
    switch (o->kind) {
    case GT_H_TIER:
        return o->a[0] * smooth01(o->a[1] > 0 ? sd / o->a[1] : 1.0f);
    case GT_H_SLOPE: {
        float cx = (s->bb[0] + s->bb[2]) * 0.5f, cy = (s->bb[1] + s->bb[3]) * 0.5f;
        float w = smooth01(o->a[3] > 0 ? sd / o->a[3] : 1.0f);
        return o->a[2] * ((x - cx) * o->a[0] + (y - cy) * o->a[1]) * w;
    }
    case GT_H_WAVE: {
        float w = smooth01(o->a[4] > 0 ? sd / o->a[4] : 1.0f);
        float p = (x * o->a[0] + y * o->a[1]) / o->a[3];
        return o->a[2] * gt_sin(p * 2.0f * PI_F) * w;
    }
    }
    return 0;
}

bool gt_world_build(gt_world_t *w, const gt_hole_t *h)
{
    gt_fast_init();
    memset(w, 0, sizeof *w);
    w->h = h;
    w->gw = (int)((h->w + 2 * GT_MARGIN) / GT_CELL) + 1;
    w->gh = (int)((h->l + 2 * GT_MARGIN) / GT_CELL) + 1;
    w->ox = -GT_MARGIN;
    w->oy = -GT_MARGIN;
    w->hw = (int)((h->w + 2 * GT_MARGIN) / GT_HCELL) + 2;
    w->hh = (int)((h->l + 2 * GT_MARGIN) / GT_HCELL) + 2;
    size_t n = (size_t)w->gw * w->gh;
    w->sdf = (int16_t *)GT_MALLOC(n * sizeof(int16_t));
    w->mat = (uint8_t *)GT_MALLOC(n);
    w->hgt = (float *)GT_MALLOC((size_t)w->hw * w->hh * sizeof(float));
    if (!w->sdf || !w->mat || !w->hgt) {
        gt_world_free(w);
        return false;
    }
    const float D = GT_SDF_CLAMP;
    for (int gy = 0; gy < w->gh; gy++) {
        if (1) {
            gt_yield();
            if (gt_abort) {
                gt_world_free(w);
                return false;
            }
        }
        float y = w->oy + gy * GT_CELL;
        for (int gx = 0; gx < w->gw; gx++) {
            float x = w->ox + gx * GT_CELL;
            float s = -D;
            uint8_t m = GT_M_OUT;
            bool solid = false;
            for (int i = 0; i < h->nsh; i++) {
                const gt_shape_t *sh = &h->sh[i];
                bool near = x > sh->bb[0] - D && x < sh->bb[2] + D && y > sh->bb[1] - D && y < sh->bb[3] + D;
                if (!near) continue;
                float d = gt_shape_sd(h, sh, x, y);
                switch (sh->op) {
                case GT_OP_FLOOR:
                    if (d > s) s = d;
                    break;
                case GT_OP_SOLID:
                    if (-d < s) s = -d;
                    if (d > 0) solid = true;
                    break;
                case GT_OP_CUT:
                    if (-d < s) s = -d;
                    if (d > 0) solid = false;
                    break;
                case GT_OP_WATER:
                    if (d > 0) m = GT_M_WATER;
                    break;
                case GT_OP_SAND:
                    if (d > 0) m = GT_M_SAND;
                    break;
                case GT_OP_ICE:
                    if (d > 0) m = GT_M_ICE;
                    break;
                case GT_OP_BOOST:
                    if (d > 0) m = (uint8_t)(GT_M_BOOST | (sh->aux << 4));
                    break;
                case GT_OP_BRIDGE:
                    if (d > 0) m = GT_M_BRIDGE;
                    break;
                default:
                    break;
                }
            }
            s = clampf(s, -D, D);
            size_t k = (size_t)gy * w->gw + gx;
            w->sdf[k] = (int16_t)(s * 16.0f);
            if (s >= 0) w->mat[k] = m == GT_M_OUT ? GT_M_FLOOR : m;
            else w->mat[k] = solid ? GT_M_SOLID : GT_M_OUT;
        }
    }
    w->hmin = 1e9f;
    w->hmax = -1e9f;
    for (int gy = 0; gy < w->hh; gy++) {
        gt_yield();
        float y = w->oy + gy * GT_HCELL;
        for (int gx = 0; gx < w->hw; gx++) {
            float x = w->ox + gx * GT_HCELL;
            float v = 0;
            for (int i = 0; i < h->nhop; i++) v += hop_value(h, &h->hop[i], x, y);
            w->hgt[(size_t)gy * w->hw + gx] = v;
            if (v < w->hmin) w->hmin = v;
            if (v > w->hmax) w->hmax = v;
        }
    }
    return true;
}

void gt_world_free(gt_world_t *w)
{
    GT_FREE(w->sdf);
    GT_FREE(w->mat);
    GT_FREE(w->hgt);
    w->sdf = NULL;
    w->mat = NULL;
    w->hgt = NULL;
}

float gt_world_sdf(const gt_world_t *w, float x, float y)
{
    float fx = (x - w->ox) / GT_CELL, fy = (y - w->oy) / GT_CELL;
    if (fx < 0 || fy < 0 || fx >= w->gw - 1 || fy >= w->gh - 1) return -GT_SDF_CLAMP;
    int ix = (int)fx, iy = (int)fy;
    float tx = fx - ix, ty = fy - iy;
    const int16_t *p = &w->sdf[(size_t)iy * w->gw + ix];
    float a = p[0] + (p[1] - p[0]) * tx;
    float b = p[w->gw] + (p[w->gw + 1] - p[w->gw]) * tx;
    return (a + (b - a) * ty) * (1.0f / 16.0f);
}

float gt_world_height(const gt_world_t *w, float x, float y)
{
    float fx = (x - w->ox) / GT_HCELL, fy = (y - w->oy) / GT_HCELL;
    if (fx < 0) fx = 0;
    if (fy < 0) fy = 0;
    if (fx > w->hw - 1.001f) fx = w->hw - 1.001f;
    if (fy > w->hh - 1.001f) fy = w->hh - 1.001f;
    int ix = (int)fx, iy = (int)fy;
    float tx = fx - ix, ty = fy - iy;
    const float *p = &w->hgt[(size_t)iy * w->hw + ix];
    float a = p[0] + (p[1] - p[0]) * tx;
    float b = p[w->hw] + (p[w->hw + 1] - p[w->hw]) * tx;
    return a + (b - a) * ty;
}

void gt_world_grad(const gt_world_t *w, float x, float y, float *gx, float *gy)
{
    const float e = 2.0f;
    *gx = (gt_world_height(w, x + e, y) - gt_world_height(w, x - e, y)) / (2 * e);
    *gy = (gt_world_height(w, x, y + e) - gt_world_height(w, x, y - e)) / (2 * e);
}

int gt_world_mat(const gt_world_t *w, float x, float y)
{
    int ix = (int)((x - w->ox) / GT_CELL + 0.5f), iy = (int)((y - w->oy) / GT_CELL + 0.5f);
    if (ix < 0 || iy < 0 || ix >= w->gw || iy >= w->gh) return GT_M_OUT;
    return w->mat[(size_t)iy * w->gw + ix];
}

void gt_mover_at(const gt_obj_t *o, float t, gt_mover_t *m)
{
    memset(m, 0, sizeof *m);
    m->x = o->a[0];
    m->y = o->a[1];
    switch (o->kind) {
    case GT_O_TURNSTILE:
        m->ang = o->a[6] + o->a[4] * t;
        break;
    case GT_O_WINDMILL: {
        m->ang = o->a[4] + o->a[3] * t;
        float q = fmodf(m->ang, PI_F * 0.5f);
        if (q < 0) q += PI_F * 0.5f;
        m->shut = q < 0.30f || q > PI_F * 0.5f - 0.30f;
        break;
    }
    case GT_O_PENDULUM: {
        float w = 2.0f * PI_F / o->a[3];
        float s = sinf(w * t + o->a[5]);
        float off = o->a[2] * s;
        float v = o->a[2] * w * cosf(w * t + o->a[5]);
        if (o->a[6] > 0.5f) {
            m->y += off;
            m->vy = v;
        } else {
            m->x += off;
            m->vx = v;
        }
        m->z = o->a[4] + 26.0f * s * s;
        break;
    }
    case GT_O_SLIDER: {
        float w = 2.0f * PI_F / o->a[6];
        float c = cosf(w * t + o->a[7]);
        float k = 0.5f - 0.5f * c;
        float dk = 0.5f * w * sinf(w * t + o->a[7]);
        m->x = o->a[0] + (o->a[2] - o->a[0]) * k;
        m->y = o->a[1] + (o->a[3] - o->a[1]) * k;
        m->vx = (o->a[2] - o->a[0]) * dk;
        m->vy = (o->a[3] - o->a[1]) * dk;
        break;
    }
    default:
        break;
    }
}
