/*
 * PUENTES - the banks, the bed and the rocks of a level, as polygons
 */
#include "pu_level.h"

#include <math.h>
#include <string.h>

static void poly_box(pu_poly_t *p)
{
    p->x0 = p->x1 = p->x[0];
    p->y0 = p->y1 = p->y[0];
    for (int i = 1; i < p->n; i++) {
        if (p->x[i] < p->x0) p->x0 = p->x[i];
        if (p->x[i] > p->x1) p->x1 = p->x[i];
        if (p->y[i] < p->y0) p->y0 = p->y[i];
        if (p->y[i] > p->y1) p->y1 = p->y[i];
    }
}

static void pt(pu_poly_t *p, float x, float y)
{
    if (p->n >= PU_TER_PTS) return;
    p->x[p->n] = x;
    p->y[p->n] = y;
    p->n++;
}

static void anchor(pu_terrain_t *t, int hx, int hy)
{
    for (int i = 0; i < t->nanch; i++) {
        if (t->ax[i] == hx && t->ay[i] == hy) return;
    }
    if (t->nanch >= PU_MAX_ANCH + 4) return;
    t->ax[t->nanch] = (int16_t)hx;
    t->ay[t->nanch] = (int16_t)hy;
    t->nanch++;
}

/* The face of a cliff from its top down to the floor: straight for the
 * upper third (where the anchors go), then leaning out. side +1: the left
 * bank (the face looks right), -1: the right one. */
static void face(pu_poly_t *p, float x, float top, float floor, int side, bool down)
{
    float D = top - floor;
    if (D < 0.5f) D = 0.5f;
    float fx[4] = { 0, 0, 0.12f * D, 0.28f * D };
    float fy[4] = { 0, -0.32f * D, -0.66f * D, -D };
    if (fx[3] > 5.0f) fx[3] = 5.0f;
    if (fx[2] > 2.4f) fx[2] = 2.4f;
    if (down) {
        for (int i = 0; i < 4; i++) pt(p, x + side * fx[i], top + fy[i]);
    } else {
        for (int i = 3; i >= 0; i--) pt(p, x + side * fx[i], top + fy[i]);
    }
}

void pu_terrain_build(const pu_level_t *L, pu_terrain_t *t)
{
    memset(t, 0, sizeof *t);
    float span = L->span, yr = L->yr, fl = L->floor;
    /* left bank: bottom, up its face, its top */
    pu_poly_t *p = &t->poly[t->npoly++];
    pt(p, -90, fl);
    face(p, 0, 0, fl, 1, false);
    pt(p, -90, 0);
    poly_box(p);
    /* right bank */
    p = &t->poly[t->npoly++];
    /* a leaf that rests on this bank needs a ledge to rest on */
    face(p, (L->flags & PU_LF_NO_RIGHT) ? span - 0.6f : span, yr, fl, -1, true);
    pt(p, span + 90, fl);
    pt(p, span + 90, yr);
    /* (face() went down from the top: rotate so it is counter-clockwise) */
    {
        pu_poly_t q = *p;
        p->n = 0;
        pt(p, q.x[3], q.y[3]);
        pt(p, q.x[4], q.y[4]);
        pt(p, q.x[5], q.y[5]);
        for (int i = 0; i < 3; i++) pt(p, q.x[i], q.y[i]);
    }
    poly_box(p);
    /* the bed */
    p = &t->poly[t->npoly++];
    pt(p, -90, fl - 40);
    pt(p, span + 90, fl - 40);
    pt(p, span + 90, fl);
    pt(p, -90, fl);
    poly_box(p);
    /* rocks in the gap */
    for (int k = 0; k < PU_MAX_PILLARS; k++) {
        if (!L->pillar[k][0] && !L->pillar[k][1]) continue;
        float c = L->pillar[k][0], top = L->pillar[k][1];
        float wb = 1.0f + 0.16f * (top - fl);
        p = &t->poly[t->npoly++];
        pt(p, c - wb, fl);
        pt(p, c + wb, fl);
        pt(p, c + 1.3f, top - 0.6f);
        pt(p, c + 1.0f, top);
        pt(p, c - 1.0f, top);
        pt(p, c - 1.3f, top - 0.6f);
        poly_box(p);
        anchor(t, (int)(c * 2) - 2, (int)(top * 2));
        anchor(t, (int)(c * 2) + 2, (int)(top * 2));
    }
    anchor(t, 0, 0);
    if (!(L->flags & PU_LF_NO_RIGHT)) anchor(t, (int)(span * 2), (int)(yr * 2));
    for (int i = 0; i < PU_MAX_ANCH && L->anch[i][0] != 127; i++) anchor(t, L->anch[i][0], L->anch[i][1]);
}

static bool in_poly(const pu_poly_t *p, float x, float y)
{
    bool in = false;
    for (int i = 0, j = p->n - 1; i < p->n; j = i++) {
        if ((p->y[i] > y) != (p->y[j] > y)) {
            float xc = p->x[j] + (y - p->y[j]) * (p->x[i] - p->x[j]) / (p->y[i] - p->y[j]);
            if (x < xc) in = !in;
        }
    }
    return in;
}

static float edge_dist(const pu_poly_t *p, float x, float y)
{
    float best = 1e9f;
    for (int i = 0, j = p->n - 1; i < p->n; j = i++) {
        float ex = p->x[i] - p->x[j], ey = p->y[i] - p->y[j];
        float l2 = ex * ex + ey * ey;
        float u = l2 > 0 ? ((x - p->x[j]) * ex + (y - p->y[j]) * ey) / l2 : 0;
        if (u < 0) u = 0;
        if (u > 1) u = 1;
        float dx = x - (p->x[j] + u * ex), dy = y - (p->y[j] + u * ey);
        float d = dx * dx + dy * dy;
        if (d < best) best = d;
    }
    return sqrtf(best);
}

bool pu_terrain_inside(const pu_terrain_t *t, float x, float y, float eps)
{
    for (int k = 0; k < t->npoly; k++) {
        const pu_poly_t *p = &t->poly[k];
        if (x < p->x0 || x > p->x1 || y < p->y0 || y > p->y1) continue;
        if (in_poly(p, x, y) && edge_dist(p, x, y) > eps) return true;
    }
    return false;
}

float pu_terrain_top(const pu_terrain_t *t, float x, float y_from)
{
    float best = -1000;
    for (int k = 0; k < t->npoly; k++) {
        const pu_poly_t *p = &t->poly[k];
        if (x < p->x0 || x > p->x1) continue;
        for (int i = 0, j = p->n - 1; i < p->n; j = i++) {
            float xa = p->x[j], xb = p->x[i];
            if ((xa <= x && xb > x) || (xb <= x && xa > x)) {
                float y = p->y[j] + (x - xa) * (p->y[i] - p->y[j]) / (xb - xa);
                if (y <= y_from + 0.01f && y > best) best = y;
            }
        }
    }
    return best;
}
