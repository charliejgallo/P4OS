/*
 * CORSARIO - the effects (see pr_fx.h)
 */
#include "pr_fx.h"
#include "pr_ship.h"

#include <math.h>
#include <string.h>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

#define TRAIL_STEP  3.0f
#define TRAIL_LIFE  13.0f

/* --------------------------------------------------------------------------
 * Trails
 * -------------------------------------------------------------------------- */

void prf_trail_reset(pf_trail_t *tr)
{
    memset(tr, 0, sizeof *tr);
    tr->lx = -1e9f;
}

void prf_trail_step(pf_trail_t *tr, float x, float y, float halfbeam, float v, float dt)
{
    for (int i = 0; i < tr->n; i++) tr->age[(tr->head - i + PF_TRAIL) % PF_TRAIL] += dt;
    while (tr->n > 0 && tr->age[(tr->head - tr->n + 1 + PF_TRAIL) % PF_TRAIL] > TRAIL_LIFE) tr->n--;
    float dx = prw_d(x - tr->lx), dy = prw_d(y - tr->ly);
    if (tr->lx < -1e8f || dx * dx + dy * dy > TRAIL_STEP * TRAIL_STEP) {
        tr->head = (tr->head + 1) % PF_TRAIL;
        tr->x[tr->head] = x;
        tr->y[tr->head] = y;
        tr->age[tr->head] = 0;
        tr->w[tr->head] = halfbeam;
        tr->v[tr->head] = v;
        if (tr->n < PF_TRAIL) tr->n++;
        tr->lx = x;
        tr->ly = y;
    }
}

/* --------------------------------------------------------------------------
 * Particles
 * -------------------------------------------------------------------------- */

void prf_parts_reset(pf_parts_t *ps)
{
    ps->n = 0;
    if (!ps->rng) ps->rng = 0x9E3779B9u;
}

float prf_rand(pf_parts_t *ps)
{
    ps->rng ^= ps->rng << 13;
    ps->rng ^= ps->rng >> 17;
    ps->rng ^= ps->rng << 5;
    return (float)(ps->rng >> 8) * (1.0f / 16777216.0f);
}

void prf_add(pf_parts_t *ps, int kind, const float p[3], const float v[3], float life, float size)
{
    pf_part_t *q;
    if (ps->n < PF_PARTS) {
        q = &ps->p[ps->n++];
    } else {
        /* full: the oldest-looking one goes */
        int k = 0;
        for (int i = 1; i < PF_PARTS; i++)
            if (ps->p[i].life / ps->p[i].max > ps->p[k].life / ps->p[k].max) k = i;
        q = &ps->p[k];
    }
    memcpy(q->p, p, sizeof q->p);
    memcpy(q->v, v, sizeof q->v);
    q->life = 0;
    q->max = life;
    q->size = size;
    q->kind = (uint8_t)kind;
}

void prf_burst(pf_parts_t *ps, int kind, const float p[3], int n, float spread, float speed, float life, float size)
{
    for (int i = 0; i < n; i++) {
        float a = prf_rand(ps) * 6.2831853f, e = prf_rand(ps);
        float q[3] = { p[0] + cosf(a) * spread * prf_rand(ps), p[1] + sinf(a) * spread * prf_rand(ps),
                       p[2] + (prf_rand(ps) - 0.3f) * spread };
        float s = speed * (0.4f + 0.6f * prf_rand(ps));
        float v[3] = { cosf(a) * s * (1.0f - e * 0.6f), sinf(a) * s * (1.0f - e * 0.6f), s * (0.3f + e) };
        prf_add(ps, kind, q, v, life * (0.6f + 0.6f * prf_rand(ps)), size * (0.6f + 0.7f * prf_rand(ps)));
    }
}

void prf_parts_step(pf_parts_t *ps, float wl, float dt)
{
    for (int i = 0; i < ps->n;) {
        pf_part_t *q = &ps->p[i];
        q->life += dt;
        bool dead = q->life >= q->max;
        switch (q->kind) {
        case PF_SMOKE:
            q->v[2] += (1.6f - q->v[2]) * dt * 0.8f;
            q->v[0] *= 1.0f - dt * 0.9f;
            q->v[1] *= 1.0f - dt * 0.9f;
            if (q->size < 4.8f) q->size += dt * 1.3f;
            break;
        case PF_FIRE:
            q->v[2] += dt * 3.0f;
            break;
        case PF_FLASH: break;
        default:
            q->v[2] -= 9.8f * dt;
            if (q->p[2] < wl - 0.3f) dead = true;
            break;
        }
        for (int k = 0; k < 3; k++) q->p[k] += q->v[k] * dt;
        if (dead) {
            ps->p[i] = ps->p[--ps->n];
            continue;
        }
        i++;
    }
}

/* --------------------------------------------------------------------------
 * The list
 * -------------------------------------------------------------------------- */

void prf_begin(pf_list_t *l)
{
    l->nt = l->nd = 0;
    l->water_t = 0;
    l->rain = false;
}

static void add_tri(pf_list_t *l, const float *x, const float *y, float depth, uint16_t col, int alpha, int occ)
{
    if (l->nt >= PF_MAXT || alpha <= 0) return;
    pf_tri_t *t = &l->t[l->nt++];
    memcpy(t->x, x, sizeof t->x);
    memcpy(t->y, y, sizeof t->y);
    t->depth = depth;
    t->col = col;
    t->alpha = (uint8_t)(alpha > 32 ? 32 : alpha);
    t->occ = (int8_t)occ;
}

/* a quad of four world points, if all are in front */
static void quad_w(pf_list_t *l, const pr_proj_t *p, const float q[4][3], uint16_t col, int alpha)
{
    float sx[4], sy[4], d, dmin = 1e9f, dsum = 0;
    for (int k = 0; k < 4; k++) {
        if (!prr_project(p, q[k][0], q[k][1], q[k][2], &sx[k], &sy[k], &d)) return;
        if (d < dmin) dmin = d;
        dsum += d;
    }
    /* off the frame altogether */
    float xa = sx[0], xb = sx[0], ya = sy[0], yb = sy[0];
    for (int k = 1; k < 4; k++) {
        if (sx[k] < xa) xa = sx[k];
        if (sx[k] > xb) xb = sx[k];
        if (sy[k] < ya) ya = sy[k];
        if (sy[k] > yb) yb = sy[k];
    }
    if (xb < 0 || xa > (float)p->W || yb < 0 || ya > (float)p->H) return;
    int occ = prr_occ_slice(dmin);
    float x1[3] = { sx[0], sx[1], sx[2] }, y1[3] = { sy[0], sy[1], sy[2] };
    float x2[3] = { sx[0], sx[2], sx[3] }, y2[3] = { sy[0], sy[2], sy[3] };
    add_tri(l, x1, y1, dsum * 0.25f, col, alpha, occ);
    add_tri(l, x2, y2, dsum * 0.25f, col, alpha, occ);
}

void prf_wake(pf_list_t *l, const pr_proj_t *p, const ps_sea_t *sea, float wl, const pf_trail_t *tr, float t,
              uint16_t foam)
{
    if (tr->n < 2) return;
    float h[PF_TRAIL];
    int idx[PF_TRAIL];
    for (int i = 0; i < tr->n; i++) {
        idx[i] = (tr->head - i + PF_TRAIL) % PF_TRAIL;
        h[i] = wl + prs_height(sea, tr->x[idx[i]], tr->y[idx[i]], t) + 0.08f;
    }
    for (int i = 0; i + 1 < tr->n; i++) {
        int a = idx[i], b = idx[i + 1];
        float dx = prw_d(tr->x[a] - tr->x[b]), dy = prw_d(tr->y[a] - tr->y[b]);
        float ld = sqrtf(dx * dx + dy * dy);
        if (ld < 0.1f || ld > 20.0f) continue;
        float nx = -dy / ld, ny = dx / ld;
        float ax = tr->x[b] + dx, ay = tr->y[b] + dy;      /* a, unwrapped next to b */
        float va = tr->v[a] < 4.0f ? tr->v[a] / 4.0f : 1.0f;
        if (va < 0.05f) continue;
        float ga = tr->age[a], gb = tr->age[b];
        /* the churned water right behind */
        float wa = tr->w[a] * 0.55f + ga * 0.35f, wb = tr->w[b] * 0.55f + gb * 0.35f;
        int al = (int)(9.0f * (1.0f - gb / 6.0f) * va);
        if (al > 0) {
            float q[4][3] = { { ax + nx * wa, ay + ny * wa, h[i] }, { tr->x[b] + nx * wb, tr->y[b] + ny * wb, h[i + 1] },
                              { tr->x[b] - nx * wb, tr->y[b] - ny * wb, h[i + 1] }, { ax - nx * wa, ay - ny * wa, h[i] } };
            quad_w(l, p, q, foam, al);
        }
        /* the two arms of the V, spreading */
        int al2 = (int)(20.0f * (1.0f - gb / TRAIL_LIFE) * va);
        if (al2 <= 0) continue;
        for (int s = -1; s <= 1; s += 2) {
            float oa = tr->w[a] + ga * tr->v[a] * 0.34f, ob = tr->w[b] + gb * tr->v[b] * 0.34f;
            float ta = 1.1f + ga * 0.2f, tb = 1.1f + gb * 0.2f;
            float sg = (float)s;
            float q[4][3] = { { ax + nx * sg * oa, ay + ny * sg * oa, h[i] },
                              { tr->x[b] + nx * sg * ob, tr->y[b] + ny * sg * ob, h[i + 1] },
                              { tr->x[b] + nx * sg * (ob + tb), tr->y[b] + ny * sg * (ob + tb), h[i + 1] },
                              { ax + nx * sg * (oa + ta), ay + ny * sg * (oa + ta), h[i] } };
            quad_w(l, p, q, foam, al2);
        }
    }
}

#define HF_N 14

void prf_hull_foam(pf_list_t *l, const pr_proj_t *p, const ps_sea_t *sea, float wl, float x, float y, float yaw,
                   float len, float beam, float v, float t, uint16_t foam)
{
    float cy = cosf(yaw), sy = sinf(yaw);
    float in[HF_N][3], ou[HF_N][3];
    float vk = v < 0 ? 0 : v;
    for (int i = 0; i < HF_N; i++) {
        float a = (float)i * 6.2831853f / HF_N;
        float lx = cosf(a) * len * 0.5f, ly = sinf(a) * beam * 0.5f;
        if (lx > 0) ly *= 1.0f - (lx / (len * 0.5f)) * (lx / (len * 0.5f)) * 0.75f;
        float bow = cosf(a) > 0 ? cosf(a) : 0;
        float grow = 0.9f + vk * 0.16f + bow * bow * vk * 0.35f + 0.25f * sinf(t * 3.0f + (float)i);
        float ox = lx + cosf(a) * grow, oy = ly + sinf(a) * grow;
        float wx = x + cy * lx + sy * ly, wy = y + sy * lx - cy * ly;
        float vx = x + cy * ox + sy * oy, vy = y + sy * ox - cy * oy;
        in[i][0] = wx;
        in[i][1] = wy;
        in[i][2] = wl + prs_height(sea, wx, wy, t) + 0.06f;
        ou[i][0] = vx;
        ou[i][1] = vy;
        ou[i][2] = wl + prs_height(sea, vx, vy, t) + 0.06f;
    }
    for (int i = 0; i < HF_N; i++) {
        int j = (i + 1) % HF_N;
        float a = ((float)i + 0.5f) * 6.2831853f / HF_N;
        float bow = cosf(a) > 0 ? cosf(a) : 0;
        int al = (int)(10.0f + bow * vk * 2.2f);
        float q[4][3];
        memcpy(q[0], in[i], sizeof q[0]);
        memcpy(q[1], in[j], sizeof q[1]);
        memcpy(q[2], ou[j], sizeof q[2]);
        memcpy(q[3], ou[i], sizeof q[3]);
        quad_w(l, p, q, foam, al);
    }
}

void prf_end_water(pf_list_t *l)
{
    /* the water's layer far first: it blends */
    prr_order_far(&l->t[0].depth, (int)sizeof l->t[0], l->nt, l->ord_t);
    l->water_t = l->nt;
}

void prf_disc(pf_list_t *l, const pr_proj_t *p, const float q[3], float radius, uint16_t col, int alpha, bool soft,
              float min_px)
{
    if (l->nd >= PF_MAXD) return;
    float sx, sy, d;
    if (!prr_project(p, q[0], q[1], q[2], &sx, &sy, &d)) return;
    float r = p->f * radius / d;
    if (r < min_px) r = min_px;
    if (sx + r < 0 || sx - r > (float)p->W || sy + r < 0 || sy - r > (float)p->H) return;
    pf_disc_t *c = &l->d[l->nd++];
    c->x = sx;
    c->y = sy;
    c->r = r;
    c->depth = d;
    c->col = col;
    c->alpha = (uint8_t)(alpha > 32 ? 32 : alpha);
    c->soft = soft;
    c->occ = (int8_t)prr_occ_slice(d);
}

void prf_parts(pf_list_t *l, const pr_proj_t *p, const pf_parts_t *ps, bool night)
{
    for (int i = 0; i < ps->n; i++) {
        const pf_part_t *q = &ps->p[i];
        float k = q->life / q->max;
        switch (q->kind) {
        case PF_SMOKE: {
            uint16_t c = night ? 0x4228 : prr_blend(0xBDF7, 0x8C51, (int)(k * 20.0f));
            prf_disc(l, p, q->p, q->size, c, (int)(30.0f * (1.0f - k * k)), true, 1.0f);
            break;
        }
        case PF_SPRAY: prf_disc(l, p, q->p, q->size, 0xFFFF, (int)(26.0f * (1.0f - k * k)), true, 0.8f); break;
        case PF_SPLINTER: prf_disc(l, p, q->p, q->size, 0x6A88, 32, false, 0.7f); break;
        case PF_FIRE:
            prf_disc(l, p, q->p, q->size * (1.0f - k * 0.5f), prr_blend(0xFE60, 0xF920, (int)(k * 32.0f)),
                     (int)(28.0f * (1.0f - k)), true, 1.0f);
            break;
        case PF_FLASH: prf_disc(l, p, q->p, q->size, 0xFFB0, (int)(32.0f * (1.0f - k)), true, 1.5f); break;
        default: break;
        }
    }
}

void prf_ring(pf_list_t *l, const pr_proj_t *p, float x, float y, float z, float r, float w, uint16_t col, int alpha)
{
    enum { SEG = 16 };
    for (int i = 0; i < SEG; i++) {
        float a0 = (float)i * 6.2831853f / SEG, a1 = (float)(i + 1) * 6.2831853f / SEG;
        float q[4][3] = { { x + cosf(a0) * r, y + sinf(a0) * r, z },
                          { x + cosf(a1) * r, y + sinf(a1) * r, z },
                          { x + cosf(a1) * (r + w), y + sinf(a1) * (r + w), z },
                          { x + cosf(a0) * (r + w), y + sinf(a0) * (r + w), z } };
        quad_w(l, p, q, col, alpha);
    }
}

void prf_beam(pf_list_t *l, const pr_proj_t *p, float x, float y, float z0, float z1, float half, uint16_t col, int alpha)
{
    /* two strips: a bright core and a faint glow round it */
    for (int k = 0; k < 2; k++) {
        float h = k ? half : half * 2.6f;
        float q[4][3] = { { x - p->rx * h, y - p->ry * h, z0 }, { x + p->rx * h, y + p->ry * h, z0 },
                          { x + p->rx * h, y + p->ry * h, z1 }, { x - p->rx * h, y - p->ry * h, z1 } };
        quad_w(l, p, q, col, k ? alpha : alpha / 3);
    }
}

void prf_rain(pf_list_t *l, float t, uint16_t col)
{
    l->rain = true;
    l->rain_t = t;
    l->rain_col = col;
}

/* --------------------------------------------------------------------------
 * Drawing
 * -------------------------------------------------------------------------- */

/* How a soft disc fades outwards: 1.5 (1 - q)^2 in 256ths, q the square of
 * how far out, in 256ths */
static uint16_t s_soft[256];

static void draw_disc(const pf_disc_t *c, uint16_t *out, int W, int y0, int y1)
{
    if (!s_soft[0])
        for (int i = 255; i >= 0; i--) {        /* the first last: the other core may be here too */
            float g = 1.0f - ((float)i + 0.5f) / 256.0f;
            s_soft[i] = (uint16_t)(g * g * 384.0f);
        }
    const int16_t *occ = prr_occ(c->occ);
    int ya = (int)(c->y - c->r), yb = (int)(c->y + c->r) + 1;
    if (ya < y0) ya = y0;
    if (yb > y1) yb = y1;
    /* the smoke of a broadside near the camera covers the frame, a disc over
     * another: only the pixels it changes, and the falloff from the table */
    float R2 = c->r * c->r, out2 = R2 + c->r;
    if (c->soft) {
        if (c->alpha < 1) return;
        /* further out than this its share rounds to nothing */
        float g = 1.0f - sqrtf(1.0f / (1.5f * (float)c->alpha));
        if (g <= 0) return;
        out2 = R2 * g;
    }
    const float k = 256.0f / R2;
    int alpha = c->alpha;
    uint16_t col = c->col;
    for (int y = ya; y < yb; y++) {
        uint16_t *o = out + (size_t)y * W;
        float dy = (float)y + 0.5f - c->y, half2 = out2 - dy * dy;
        if (half2 <= 0) continue;
        float half = sqrtf(half2);
        int xa = (int)ceilf(c->x - half - 0.5f), xb = (int)floorf(c->x + half - 0.5f) + 1;
        if (xa < 0) xa = 0;
        if (xb > W) xb = W;
        if (!c->soft) {
            for (int x = xa; x < xb; x++) {
                if (occ && y >= occ[x]) continue;
                o[x] = alpha >= 32 ? col : prr_blend(o[x], col, alpha);
            }
            continue;
        }
        if (xa >= xb) continue;
        float dx = (float)xa + 0.5f - c->x, dy2 = dy * dy * k;
        for (int x = xa; x < xb; x++, dx += 1.0f) {
            if (occ && y >= occ[x]) continue;
            int i = (int)(dx * dx * k + dy2);
            int a = (alpha * s_soft[i > 255 ? 255 : i]) >> 8;
            if (a >= 32) o[x] = col;
            else o[x] = prr_blend(o[x], col, a);
        }
    }
}

void prf_draw_water(const pf_list_t *l, uint16_t *out, int W, int H, int y0, int y1)
{
    if (y1 > H) y1 = H;
    for (int i = 0; i < l->water_t; i++) {
        const pf_tri_t *t = &l->t[l->ord_t[i]];
        prb_fill(out, W, y0, y1, t->x, t->y, t->col, t->alpha, prr_occ(t->occ));
    }
}

void prf_draw_air(const pf_list_t *l, uint16_t *out, int W, int H, int y0, int y1)
{
    if (y1 > H) y1 = H;
    for (int i = l->water_t; i < l->nt; i++) {
        const pf_tri_t *t = &l->t[i];
        prb_fill(out, W, y0, y1, t->x, t->y, t->col, t->alpha, prr_occ(t->occ));
    }
    for (int i = 0; i < l->nd; i++) draw_disc(&l->d[l->ord_d[i]], out, W, y0, y1);
    if (l->rain) {
        /* streaks falling aslant, each its own speed and place */
        int n = W * H / 700;
        float k = (float)H / 240.0f;
        for (int i = 0; i < n; i++) {
            uint32_t h = (uint32_t)i * 2654435761u;
            float sp = (520.0f + (float)(h & 255)) * k;
            float x0 = (float)((h >> 8) % (uint32_t)(W + 60)) - 30.0f;
            float y = fmodf((float)((h >> 16) & 1023) + l->rain_t * sp, (float)H + 40.0f) - 20.0f;
            int len = (int)((7.0f + (float)(h >> 28)) * k);
            float x = x0 + y * 0.22f;
            for (int s = 0; s < len; s++) {
                int py = (int)y + s, px = (int)(x + (float)s * 0.22f);
                if (py < y0 || py >= y1 || px < 0 || px >= W) continue;
                uint16_t *o = out + (size_t)py * W + px;
                *o = prr_blend(*o, l->rain_col, 9);
            }
        }
    }
}

void prf_finish(pf_list_t *l)
{
    prr_order_far(&l->d[0].depth, (int)sizeof l->d[0], l->nd, l->ord_d);
}
