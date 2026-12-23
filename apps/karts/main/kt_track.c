/*
 * KARTS - the circuit (see kt_track.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "kt_track.h"
#include "kt_mem.h"
#include "kt_render.h"

#include <math.h>
#include <string.h>

kt_track_t kt_trk;
float kt_cut_a0, kt_cut_a1, kt_cut_b0, kt_cut_b1;

/* The knots the line goes through; the flags hold from `f0` to `f1` of the
 * way (0..1) to the next one */
typedef struct {
    float x, y, z, hw;
    uint8_t flags;
    float f0, f1;
} knot_t;

static const knot_t BAY[] = {
    { -70, -155, 2.4f, 7.5f, 0, 0, 0 },         /* the port, along the beach */
    { 0, -158, 2.4f, 7.5f, 0, 0, 0 },
    { 65, -152, 2.6f, 7.2f, 0, 0, 0 },
    { 118, -128, 3.2f, 7.0f, TF_BRIDGE, 0.55f, 1 },
    { 150, -82, 5.0f, 6.5f, TF_BRIDGE, 0, 1 },  /* the bridge over the inlet */
    { 143, -30, 6.4f, 6.5f, TF_BRIDGE, 0, 0.35f },
    { 100, 8, 8.4f, 6.8f, TF_BRIDGE, 0.62f, 1 },
    { 45, 28, 12.0f, 6.5f, TF_BRIDGE, 0, 0.75f },   /* over the other road */
    { -20, 50, 13.4f, 6.8f, 0, 0, 0 },
    { -78, 84, 12.4f, 7.0f, 0, 0, 0 },
    { -112, 128, 10.0f, 7.2f, 0, 0, 0 },
    { -92, 172, 8.4f, 7.2f, TF_TUNNEL, 0.75f, 1 },
    { -38, 186, 7.4f, 7.0f, TF_TUNNEL, 0, 0.70f },
    { 30, 178, 7.0f, 7.0f, 0, 0, 0 },
    { 92, 160, 7.6f, 7.0f, 0, 0, 0 },
    { 136, 122, 9.0f, 7.0f, 0, 0, 0 },
    { 118, 84, 10.0f, 7.0f, 0, 0, 0 },
    { 70, 56, 8.0f, 7.0f, 0, 0, 0 },
    { 24, 30, 4.4f, 7.0f, 0, 0, 0 },            /* under the viaduct */
    { -20, -2, 3.8f, 7.0f, 0, 0, 0 },
    { -74, -22, 3.6f, 7.0f, 0, 0, 0 },
    { -132, -32, 3.2f, 7.2f, 0, 0, 0 },
    { -174, -62, 2.8f, 7.5f, 0, 0, 0 },
    { -178, -110, 2.5f, 7.5f, 0, 0, 0 },
    { -136, -146, 2.4f, 7.5f, 0, 0, 0 },
};
#define NK ((int)(sizeof BAY / sizeof BAY[0]))

/* metres along: set on the way out of a bend, and before the jump */
const kt_pad_t kt_pads[] = {
    { 345, 2.6f, 9, 2.4f }, { 690, -2.6f, 9, 2.4f }, { 976, 0, 10, 2.8f }, { 1140, -3, 9, 2.4f },
};
const int kt_npads = (int)(sizeof kt_pads / sizeof kt_pads[0]);

const kt_spot_t kt_capsules[] = {
    { 150, -4.5f }, { 150, -1.5f }, { 150, 1.5f }, { 150, 4.5f },
    { 440, -3 }, { 440, 0 }, { 440, 3 },
    { 800, -4 }, { 800, -1.3f }, { 800, 1.3f }, { 800, 4 },
    { 1190, -3.6f }, { 1190, 0 }, { 1190, 3.6f },
};
const int kt_ncapsules = (int)(sizeof kt_capsules / sizeof kt_capsules[0]);

static float cr(float a, float b, float c, float d, float t)
{
    return 0.5f * (2 * b + (c - a) * t + (2 * a - 5 * b + 4 * c - d) * t * t + (3 * b - a - 3 * c + d) * t * t * t);
}

static void at(float k, float o[4], uint8_t *flags)
{
    int i = (int)k;
    float t = k - (float)i;
    i %= NK;
    const knot_t *a = &BAY[(i + NK - 1) % NK], *b = &BAY[i], *c = &BAY[(i + 1) % NK], *d = &BAY[(i + 2) % NK];
    o[0] = cr(a->x, b->x, c->x, d->x, t);
    o[1] = cr(a->y, b->y, c->y, d->y, t);
    o[2] = cr(a->z, b->z, c->z, d->z, t);
    o[3] = b->hw + (c->hw - b->hw) * t;
    *flags = b->flags && t >= b->f0 && t < b->f1 ? b->flags : 0;
}

/* The jump: the road rises to a lip, is missing for a while and goes on
 * lower. By metres, so it does not depend on the knots */
#define JUMP_AT   1008.0f
#define JUMP_UP   16.0f
#define JUMP_GAP  14.0f

bool kt_track_init(void)
{
    enum { FINE = 24 };
    int nf = NK * FINE;
    float *len = kt_malloc(sizeof(float) * (size_t)(nf + 1));
    if (!len) return false;
    float p[4], q[4];
    uint8_t f;
    at(0, p, &f);
    len[0] = 0;
    for (int i = 1; i <= nf; i++) {
        at((float)i / FINE, q, &f);
        float dx = q[0] - p[0], dy = q[1] - p[1];
        len[i] = len[i - 1] + sqrtf(dx * dx + dy * dy);
        memcpy(p, q, sizeof p);
    }
    kt_track_t *t = &kt_trk;
    t->len = len[nf];
    t->n = (int)(t->len / 2.0f + 0.5f);
    t->step = t->len / (float)t->n;
    t->p = kt_calloc(sizeof(kt_tp_t) * (size_t)t->n);
    if (!t->p) {
        kt_free(len);
        return false;
    }
    int j = 0;
    for (int i = 0; i < t->n; i++) {
        float s = (float)i * t->step;
        while (j < nf - 1 && len[j + 1] < s) j++;
        float k = ((float)j + (s - len[j]) / (len[j + 1] - len[j])) / FINE;
        kt_tp_t *o = &t->p[i];
        at(k, p, &o->flags);
        o->x = p[0];
        o->y = p[1];
        o->z = p[2];
        o->hw = p[3];
    }
    kt_free(len);
    int n = t->n;
    /* the knots' curve bends by jerks: the points are pulled to the mean of
     * their neighbours a few times and the wheel turns once in a bend */
    for (int k = 0; k < 36; k++) {
        float px = t->p[n - 1].x, py = t->p[n - 1].y, x0 = t->p[0].x, y0 = t->p[0].y;
        for (int i = 0; i < n; i++) {
            kt_tp_t *o = &t->p[i];
            float nx = i == n - 1 ? x0 : t->p[i + 1].x, ny = i == n - 1 ? y0 : t->p[i + 1].y;
            float x = o->x, y = o->y;
            o->x = x * 0.5f + (px + nx) * 0.25f;
            o->y = y * 0.5f + (py + ny) * 0.25f;
            px = x;
            py = y;
        }
    }
    for (int i = 0; i < n; i++) {
        float s = (float)i * t->step;
        kt_tp_t *o = &t->p[i];
        if (s >= JUMP_AT - JUMP_UP && s < JUMP_AT + 0.01f) {
            float k = (s - (JUMP_AT - JUMP_UP)) / JUMP_UP;
            o->z += 2.3f * k * k;
            o->flags |= TF_RAMP | TF_BRIDGE;
        }
        if (s > JUMP_AT - t->step * 0.5f && s < JUMP_AT + JUMP_GAP) o->flags = TF_GAP;
        else if (s >= JUMP_AT + JUMP_GAP && s < JUMP_AT + JUMP_GAP + 8) o->flags |= TF_BRIDGE;
    }
    for (int i = 0; i < n; i++) {
        kt_tp_t *o = &t->p[i];
        const kt_tp_t *a = &t->p[kt_seg_wrap(i - 1)], *b = &t->p[kt_seg_wrap(i + 1)];
        float dx = b->x - a->x, dy = b->y - a->y, l = sqrtf(dx * dx + dy * dy);
        o->tx = dx / l;
        o->ty = dy / l;
        o->slope = (b->z - o->z) / t->step;
    }
    for (int i = 0; i < n; i++) {
        kt_tp_t *o = &t->p[i];
        const kt_tp_t *a = &t->p[kt_seg_wrap(i - 3)], *b = &t->p[kt_seg_wrap(i + 3)];
        o->curve = (a->tx * b->ty - a->ty * b->tx) / (6 * t->step);
    }
    /* The good line: towards the inside of the bend, prepared from before,
     * and smooth. The mean of the bends around, wide */
    for (int i = 0; i < n; i++) {
        float m = 0, w = 0, mx = 0;
        for (int k = -14; k <= 14; k++) {
            float c = t->p[kt_seg_wrap(i + k)].curve, g = 15.0f - (float)(k < 0 ? -k : k);
            m += c * g;
            w += g;
            if (k >= -3 && k <= 6 && fabsf(c) > mx) mx = fabsf(c);
        }
        kt_tp_t *o = &t->p[i];
        o->line = kt_clamp(m / w * 150.0f, -0.62f, 0.62f) * o->hw;
        o->vmax = mx > 0.004f ? sqrtf(16.0f / mx) : 60;
        if (fabsf(m / w) > 0.0105f && !(o->flags & (TF_BRIDGE | TF_GAP | TF_TUNNEL))) o->flags |= TF_KERB;
    }
    /* the cut over the beach: from the road coming down to the one leaving */
    kt_on_t e;
    kt_track_find(-86, -25, n * 3 / 4, n, &e);
    kt_cut_a0 = e.s - 10;
    kt_cut_a1 = e.s + 160;
    kt_track_find(-60, -155, 4, n, &e);
    kt_cut_b0 = kt_cut_a0 + 90;
    kt_cut_b1 = e.s + 20;
    return true;
}

void kt_track_free(void)
{
    kt_free(kt_trk.p);
    memset(&kt_trk, 0, sizeof kt_trk);
}

void kt_track_find(float x, float y, int seg, int around, kt_on_t *o)
{
    const kt_track_t *t = &kt_trk;
    int best = seg;
    float bd = 1e18f, bt = 0;
    int from = -around, to = around;
    if (2 * around + 1 >= t->n) {
        from = 0;
        to = t->n - 1;
        seg = 0;
    }
    for (int k = from; k <= to; k++) {
        int i = kt_seg_wrap(seg + k);
        const kt_tp_t *a = &t->p[i], *b = &t->p[kt_seg_wrap(i + 1)];
        float dx = b->x - a->x, dy = b->y - a->y;
        float u = ((x - a->x) * dx + (y - a->y) * dy) / (dx * dx + dy * dy);
        u = kt_clamp(u, 0, 1);
        float ex = x - a->x - dx * u, ey = y - a->y - dy * u, d = ex * ex + ey * ey;
        if (d < bd) {
            bd = d;
            best = i;
            bt = u;
        }
    }
    const kt_tp_t *a = &t->p[best], *b = &t->p[kt_seg_wrap(best + 1)];
    float tx = a->tx + (b->tx - a->tx) * bt, ty = a->ty + (b->ty - a->ty) * bt;
    float l = 1.0f / sqrtf(tx * tx + ty * ty);
    o->seg = best;
    o->tx = tx * l;
    o->ty = ty * l;
    o->s = ((float)best + bt) * t->step;
    float cx = a->x + (b->x - a->x) * bt, cy = a->y + (b->y - a->y) * bt;
    o->lat = -(x - cx) * o->ty + (y - cy) * o->tx;
    o->z = a->z + (b->z - a->z) * bt;
    o->slope = a->slope;
    o->hw = a->hw + (b->hw - a->hw) * bt;
    o->flags = a->flags;
}

void kt_track_at(float s, float lat, kt_on_t *o, float *x, float *y)
{
    const kt_track_t *t = &kt_trk;
    while (s < 0) s += t->len;
    while (s >= t->len) s -= t->len;
    float k = s / t->step;
    int i = (int)k;
    if (i >= t->n) i = t->n - 1;
    float u = k - (float)i;
    const kt_tp_t *a = &t->p[i], *b = &t->p[kt_seg_wrap(i + 1)];
    float tx = a->tx + (b->tx - a->tx) * u, ty = a->ty + (b->ty - a->ty) * u;
    float l = 1.0f / sqrtf(tx * tx + ty * ty);
    o->seg = i;
    o->s = s;
    o->lat = lat;
    o->tx = tx * l;
    o->ty = ty * l;
    o->z = a->z + (b->z - a->z) * u;
    o->slope = a->slope;
    o->hw = a->hw + (b->hw - a->hw) * u;
    o->flags = a->flags;
    *x = a->x + (b->x - a->x) * u - o->ty * lat;
    *y = a->y + (b->y - a->y) * u + o->tx * lat;
}
