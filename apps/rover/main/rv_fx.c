/*
 * EXPLORADOR - shots, dust, sparks, blasts (see rv_fx.h)
 */
#include "rv_fx.h"
#include "rv_mesh.h"

#include <math.h>
#include <string.h>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

/* --------------------------------------------------------------------------
 * The particles
 * -------------------------------------------------------------------------- */

void rvf_parts_reset(rf_parts_t *ps)
{
    ps->n = 0;
    if (!ps->rng) ps->rng = 0x9E3779B9u;
}

float rvf_rand(rf_parts_t *ps)
{
    ps->rng ^= ps->rng << 13;
    ps->rng ^= ps->rng >> 17;
    ps->rng ^= ps->rng << 5;
    return (float)(ps->rng & 0xFFFFFF) * (1.0f / 16777216.0f);
}

void rvf_add(rf_parts_t *ps, int kind, const float p[3], const float v[3], float life, float size, uint16_t col)
{
    rf_part_t *q;
    if (ps->n < RF_PARTS) {
        q = &ps->p[ps->n++];
    } else {
        /* full: the oldest goes */
        int o = 0;
        for (int i = 1; i < ps->n; i++)
            if (ps->p[i].life > ps->p[o].life) o = i;
        q = &ps->p[o];
    }
    memcpy(q->p, p, sizeof q->p);
    memcpy(q->v, v, sizeof q->v);
    q->life = 0;
    q->max = life;
    q->size = size;
    q->col = col;
    q->kind = (uint8_t)kind;
}

void rvf_burst(rf_parts_t *ps, int kind, const float p[3], int n, float spread, float speed, float life, float size,
               uint16_t col)
{
    for (int i = 0; i < n; i++) {
        float a = rvf_rand(ps) * 6.2831853f, e = rvf_rand(ps) * 1.4f - 0.2f;
        float s = speed * (0.4f + 0.6f * rvf_rand(ps));
        float ce = rvr_cos(e);
        float v[3] = { rvr_cos(a) * ce * s, rvr_sin(a) * ce * s, rvr_sin(e) * s };
        float q[3] = { p[0] + (rvf_rand(ps) - 0.5f) * spread, p[1] + (rvf_rand(ps) - 0.5f) * spread,
                       p[2] + (rvf_rand(ps) - 0.5f) * spread };
        rvf_add(ps, kind, q, v, life * (0.6f + 0.6f * rvf_rand(ps)), size * (0.7f + 0.6f * rvf_rand(ps)), col);
    }
}

void rvf_parts_step(rf_parts_t *ps, const rw_world_t *w, float dt)
{
    int k = 0;
    for (int i = 0; i < ps->n; i++) {
        rf_part_t *q = &ps->p[i];
        q->life += dt;
        if (q->life >= q->max) continue;
        float g = 0, drag = 0;
        switch (q->kind) {
        case RF_SPARK: g = 9.0f, drag = 1.0f; break;
        case RF_DEBRIS:
        case RF_GOO: g = 9.8f, drag = 0.3f; break;
        case RF_SMOKE: g = -1.2f, drag = 1.6f; q->size += dt * 1.2f; break;
        case RF_DUST: g = -0.25f, drag = 2.2f; q->size += dt * 0.6f; break;
        case RF_FIRE: g = -2.5f, drag = 2.0f; break;
        default: break;
        }
        q->v[2] -= g * dt;
        float d = 1.0f - drag * dt;
        if (d < 0) d = 0;
        for (int c = 0; c < 3; c++) {
            q->v[c] *= d;
            q->p[c] += q->v[c] * dt;
        }
        if (q->kind == RF_SPARK || q->kind == RF_DEBRIS || q->kind == RF_GOO) {
            float gz = rvw_height(w, rvw_wrap(q->p[0]), rvw_wrap(q->p[1]));
            if (q->p[2] < gz) {
                q->p[2] = gz;
                q->v[2] = -q->v[2] * 0.3f;
                q->v[0] *= 0.6f;
                q->v[1] *= 0.6f;
            }
        }
        ps->p[k++] = *q;
    }
    ps->n = k;
}

/* --------------------------------------------------------------------------
 * The list
 * -------------------------------------------------------------------------- */

void rvf_begin(rf_list_t *l)
{
    l->nt = 0;
    l->nd = 0;
}

void rvf_disc(rf_list_t *l, const rv_proj_t *p, const float q[3], float radius, uint16_t col, int alpha, bool soft,
              float min_px)
{
    if (l->nd >= RF_MAXD) return;
    float sx, sy, d;
    if (!rvr_project(p, q[0], q[1], q[2], &sx, &sy, &d)) return;
    float r = p->f * radius / d;
    if (r < min_px) r = min_px;
    if (sx + r < 0 || sx - r > (float)p->W || sy + r < 0 || sy - r > (float)p->H) return;
    rf_disc_t *c = &l->d[l->nd++];
    c->x = sx;
    c->y = sy;
    c->r = r;
    c->depth = d;
    c->col = col;
    c->alpha = (uint8_t)(alpha > 32 ? 32 : alpha);
    c->soft = soft;
    c->occ = (int8_t)rvr_occ_slice(d);
}

static void add_tri(rf_list_t *l, const float *x, const float *y, float depth, uint16_t col, int alpha, int occ)
{
    if (l->nt >= RF_MAXT) return;
    rf_tri_t *t = &l->t[l->nt++];
    for (int i = 0; i < 3; i++) {
        t->x[i] = x[i];
        t->y[i] = y[i];
    }
    t->depth = depth;
    t->col = col;
    t->alpha = (uint8_t)alpha;
    t->occ = (int8_t)occ;
}

void rvf_streak(rf_list_t *l, const rv_proj_t *p, const float a[3], const float b[3], float half, uint16_t col, int alpha)
{
    float ax, ay, ad, bx, by, bd;
    if (!rvr_project(p, a[0], a[1], a[2], &ax, &ay, &ad)) return;
    if (!rvr_project(p, b[0], b[1], b[2], &bx, &by, &bd)) return;
    float dx = bx - ax, dy = by - ay;
    float len = sqrtf(dx * dx + dy * dy);
    float ha = p->f * half / ad, hb = p->f * half / bd;
    if (ha < 0.6f) ha = 0.6f;
    if (hb < 0.6f) hb = 0.6f;
    float nx, ny;
    if (len < 0.5f) {
        nx = 1, ny = 0;
        dx = 0, dy = 1;
    } else {
        nx = -dy / len;
        ny = dx / len;
    }
    int occ = rvr_occ_slice(ad < bd ? ad : bd);
    /* a soft wide glow and a bright core */
    for (int k = 0; k < 2; k++) {
        float m = k ? 1.0f : 2.6f;
        uint16_t c = k ? rvr_blend(col, 0xFFFF, 18) : col;
        int al = k ? alpha : alpha / 3;
        float x[4] = { ax + nx * ha * m, bx + nx * hb * m, bx - nx * hb * m, ax - nx * ha * m };
        float y[4] = { ay + ny * ha * m, by + ny * hb * m, by - ny * hb * m, ay - ny * ha * m };
        float x1[3] = { x[0], x[1], x[2] }, y1[3] = { y[0], y[1], y[2] };
        float x2[3] = { x[0], x[2], x[3] }, y2[3] = { y[0], y[2], y[3] };
        add_tri(l, x1, y1, ad, c, al, occ);
        add_tri(l, x2, y2, ad, c, al, occ);
    }
}

void rvf_ring(rf_list_t *l, const rv_proj_t *p, float x, float y, float z, float r, float w, uint16_t col, int alpha)
{
    enum { SEG = 20 };
    for (int i = 0; i < SEG; i++) {
        float a0 = (float)i * 6.2831853f / SEG, a1 = (float)(i + 1) * 6.2831853f / SEG;
        float q[4][3] = { { x + rvr_cos(a0) * r, y + rvr_sin(a0) * r, z },
                          { x + rvr_cos(a1) * r, y + rvr_sin(a1) * r, z },
                          { x + rvr_cos(a1) * (r + w), y + rvr_sin(a1) * (r + w), z },
                          { x + rvr_cos(a0) * (r + w), y + rvr_sin(a0) * (r + w), z } };
        float sx[4], sy[4], d[4];
        bool ok = true;
        for (int k = 0; k < 4 && ok; k++) ok = rvr_project(p, q[k][0], q[k][1], q[k][2], &sx[k], &sy[k], &d[k]);
        if (!ok) continue;
        float x1[3] = { sx[0], sx[1], sx[2] }, y1[3] = { sy[0], sy[1], sy[2] };
        float x2[3] = { sx[0], sx[2], sx[3] }, y2[3] = { sy[0], sy[2], sy[3] };
        int occ = rvr_occ_slice(d[0]);
        add_tri(l, x1, y1, d[0], col, alpha, occ);
        add_tri(l, x2, y2, d[0], col, alpha, occ);
    }
}

void rvf_beam(rf_list_t *l, const rv_proj_t *p, float x, float y, float z0, float z1, float half, uint16_t col, int alpha)
{
    /* two strips: a bright core and a faint glow round it */
    for (int k = 0; k < 2; k++) {
        float h = k ? half : half * 2.6f;
        float q[4][3] = { { x - p->rx * h, y - p->ry * h, z0 }, { x + p->rx * h, y + p->ry * h, z0 },
                          { x + p->rx * h, y + p->ry * h, z1 }, { x - p->rx * h, y - p->ry * h, z1 } };
        float sx[4], sy[4], d[4];
        bool ok = true;
        for (int i = 0; i < 4 && ok; i++) ok = rvr_project(p, q[i][0], q[i][1], q[i][2], &sx[i], &sy[i], &d[i]);
        if (!ok) return;
        float x1[3] = { sx[0], sx[1], sx[2] }, y1[3] = { sy[0], sy[1], sy[2] };
        float x2[3] = { sx[0], sx[2], sx[3] }, y2[3] = { sy[0], sy[2], sy[3] };
        int occ = rvr_occ_slice(d[0]);
        int a = k ? alpha : alpha / 3;
        add_tri(l, x1, y1, d[0], col, a, occ);
        add_tri(l, x2, y2, d[0], col, a, occ);
    }
}

void rvf_parts(rf_list_t *l, const rv_proj_t *p, const rf_parts_t *ps)
{
    for (int i = 0; i < ps->n; i++) {
        const rf_part_t *q = &ps->p[i];
        float k = q->life / q->max;
        switch (q->kind) {
        case RF_DUST: rvf_disc(l, p, q->p, q->size, q->col, (int)(12.0f * (1.0f - k)), true, 1.0f); break;
        case RF_SMOKE:
            rvf_disc(l, p, q->p, q->size, rvr_blend(0x4208, 0x8C51, (int)(k * 24.0f)), (int)(28.0f * (1.0f - k * k)), true,
                     1.0f);
            break;
        case RF_SPARK: rvf_disc(l, p, q->p, q->size, rvr_blend(0xFFFF, q->col, (int)(k * 32.0f)), 32, false, 0.7f); break;
        case RF_GOO: rvf_disc(l, p, q->p, q->size, q->col, 30, false, 0.8f); break;
        case RF_DEBRIS: rvf_disc(l, p, q->p, q->size, q->col, 32, false, 0.8f); break;
        case RF_FIRE:
            rvf_disc(l, p, q->p, q->size * (1.0f - k * 0.4f), rvr_blend(0xFF60, 0xF920, (int)(k * 32.0f)),
                     (int)(30.0f * (1.0f - k)), true, 1.0f);
            break;
        case RF_FLASH: rvf_disc(l, p, q->p, q->size, q->col, (int)(32.0f * (1.0f - k)), true, 1.5f); break;
        default: break;
        }
    }
}

void rvf_finish(rf_list_t *l)
{
    rvr_order_far(&l->d[0].depth, (int)sizeof l->d[0], l->nd, l->ord_d);
}

/* --------------------------------------------------------------------------
 * Drawing
 * -------------------------------------------------------------------------- */

/* the pixels the discs covered, both cores (the log's) */
volatile uint32_t rvf_disc_px;

/* a glow's falloff by the distance squared over the radius squared, in 64
 * steps: 1.5 (1 - q)^2, as 0..1 * 256 */
static uint16_t s_soft[65];

/* A disc, row by row: its span from one root a row, a glow's falloff from
 * the table. A glow is never drawn wider than RF_GLOW_MAX pixels (dust
 * right in front of the camera, a blast's flash: on the board a disc of a
 * hundred pixels was most of the over pass) */
#define RF_GLOW_MAX 30.0f
#define RF_SOLID_MAX 14.0f
static void draw_disc(const rf_disc_t *c, uint16_t *out, int W, int y0, int y1)
{
    if (!s_soft[0])
        for (int i = 0; i <= 64; i++) {
            float g = 1.0f - (float)i / 64.0f;
            float a = g * g * 1.5f;
            s_soft[i] = (uint16_t)((a > 1 ? 1 : a) * 256.0f + 0.5f);
        }
    const int16_t *occ = rvr_occ(c->occ);
    float r = c->r;
    int alpha = c->alpha;
    float rmax = c->soft ? RF_GLOW_MAX : RF_SOLID_MAX;
    if (r > rmax) {
        /* wider than that: as wide as allowed, fainter */
        alpha = (int)((float)alpha * (0.5f + 0.5f * rmax / r));
        r = rmax;
    }
    if (alpha <= 1) return;
    int ya = (int)(c->y - r), yb = (int)(c->y + r) + 1;
    if (ya < y0) ya = y0;
    if (yb > y1) yb = y1;
    float r2 = r * r, k64 = 64.0f / r2;
    uint32_t px = 0;
    for (int y = ya; y < yb; y++) {
        float dy = (float)y + 0.5f - c->y, dy2 = dy * dy;
        if (dy2 >= r2) continue;
        float hw = sqrtf(r2 - dy2);
        int xa = (int)ceilf(c->x - hw - 0.5f), xb = (int)ceilf(c->x + hw - 0.5f);
        if (xa < 0) xa = 0;
        if (xb > W) xb = W;
        if (xa >= xb) continue;
        px += (uint32_t)(xb - xa);
        uint16_t *o = out + (size_t)y * W;
        if (!c->soft) {
            for (int x = xa; x < xb; x++) {
                if (occ && y >= occ[x]) continue;
                o[x] = alpha >= 32 ? c->col : rvr_blend(o[x], c->col, alpha);
            }
            continue;
        }
        float dx = (float)xa + 0.5f - c->x;
        for (int x = xa; x < xb; x++, dx += 1.0f) {
            if (occ && y >= occ[x]) continue;
            int q = (int)((dx * dx + dy2) * k64);
            if (q > 64) q = 64;
            int a = (alpha * s_soft[q]) >> 8;
            if (a > 32) a = 32;
            if (a) o[x] = rvr_blend(o[x], c->col, a);
        }
    }
    __atomic_fetch_add(&rvf_disc_px, px, __ATOMIC_RELAXED);
}

void rvf_draw(const rf_list_t *l, uint16_t *out, int W, int H, int y0, int y1)
{
    if (y1 > H) y1 = H;
    for (int i = 0; i < l->nd; i++) draw_disc(&l->d[l->ord_d[i]], out, W, y0, y1);
    for (int i = 0; i < l->nt; i++) {
        const rf_tri_t *t = &l->t[i];
        rvm_fill(out, W, y0, y1, t->x, t->y, t->col, t->alpha, rvr_occ(t->occ));
    }
}
