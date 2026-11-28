/*
 * CORSARIO - the ships (see pr_ship.h)
 *
 * The model, in metres: x forward, y right (starboard), z up, the waterline
 * at z = 0. The hull stops a little under the water (what is below it would
 * only show through the sea). Each triangle keeps its colour slot and its
 * outward normal; the sails and the flag are seen from both sides.
 */
#include "pr_ship.h"

#include <math.h>
#include <string.h>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

#define MAXV  420
#define MAXT  540
#define DMAXV 240
#define DMAXT 250
#define NEAR  0.4f

enum {
    C_HULL = 0, C_BOTTOM, C_PAINT, C_WALE, C_DECK, C_INNER, C_RAIL, C_DARK, C_MAST, C_SAIL, C_FLAG, C_WHITE,
    C_WINDOW, C_LANTERN,
};
#define F_DS 1      /* seen from both sides */
#define F_FRONT 2   /* drawn over what shares its depth (the skull on the flag) */

typedef struct {
    uint16_t a, b, c;
    uint8_t  col, flags;
    float    n[3];
} mtri_t;

typedef struct {
    float (*v)[3];
    int    nv, maxv;
    mtri_t *t;
    int    nt, maxt;
} mesh_t;

typedef struct {
    float len, beam, sheer;
    int   nmast;
    float mast_x[3], mast_h[3], sail_w[3];
    float castle_x, castle_h;
    float sprit;
} cls_t;

/* masts from the bow aft: the first carries the jib */
static const cls_t CLS[PB_CLASSES] = {
    { 15.0f, 5.0f, 1.5f, 1, { 1.2f }, { 15.0f }, { 8.0f }, -4.2f, 1.1f, 5.5f },
    { 26.0f, 7.2f, 2.2f, 2, { 5.2f, -2.8f }, { 19.0f, 21.0f }, { 10.0f, 11.5f }, -7.0f, 1.8f, 7.0f },
    { 32.0f, 9.0f, 3.3f, 3, { 8.5f, 0.5f, -7.5f }, { 22.0f, 25.0f, 18.0f }, { 12.0f, 14.0f, 10.0f }, -8.5f, 3.4f, 7.5f },
};

#define NST 9
static const float ST_S[NST] = { 0.0f, 0.08f, 0.22f, 0.40f, 0.58f, 0.74f, 0.86f, 0.95f, 1.0f };
static const float ST_W[NST] = { 0.72f, 0.90f, 1.0f, 1.0f, 0.97f, 0.86f, 0.64f, 0.36f, 0.05f };
static const float ST_Z[NST] = { 0.9f, 0.55f, 0.15f, 0.0f, 0.0f, 0.12f, 0.4f, 0.75f, 1.0f };

static uint16_t s_fog;
static float  s_fog_near = 1e9f, s_fog_far = 2e9f;
static float  s_v[PB_CLASSES][MAXV][3];
static mtri_t s_t[PB_CLASSES][MAXT];
static mesh_t s_mesh[PB_CLASSES];
static bool   s_built;

/* --------------------------------------------------------------------------
 * Building
 * -------------------------------------------------------------------------- */

static int vtx(mesh_t *m, float x, float y, float z)
{
    if (m->nv >= m->maxv) return m->maxv - 1;
    m->v[m->nv][0] = x;
    m->v[m->nv][1] = y;
    m->v[m->nv][2] = z;
    return m->nv++;
}

static void tri_f(mesh_t *m, int a, int b, int c, int col, float ox, float oy, float oz, int flags)
{
    if (m->nt >= m->maxt) return;
    float e1[3], e2[3], n[3];
    for (int i = 0; i < 3; i++) {
        e1[i] = m->v[b][i] - m->v[a][i];
        e2[i] = m->v[c][i] - m->v[a][i];
    }
    n[0] = e1[1] * e2[2] - e1[2] * e2[1];
    n[1] = e1[2] * e2[0] - e1[0] * e2[2];
    n[2] = e1[0] * e2[1] - e1[1] * e2[0];
    float l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (l < 1e-6f) return;
    if (n[0] * ox + n[1] * oy + n[2] * oz < 0) {
        int t = b;
        b = c;
        c = t;
        n[0] = -n[0];
        n[1] = -n[1];
        n[2] = -n[2];
    }
    mtri_t *t = &m->t[m->nt++];
    t->a = (uint16_t)a;
    t->b = (uint16_t)b;
    t->c = (uint16_t)c;
    t->col = (uint8_t)col;
    t->flags = (uint8_t)flags;
    for (int i = 0; i < 3; i++) t->n[i] = n[i] / l;
}

static void tri(mesh_t *m, int a, int b, int c, int col, float ox, float oy, float oz)
{
    tri_f(m, a, b, c, col, ox, oy, oz, 0);
}

static void quad(mesh_t *m, int a, int b, int c, int d, int col, float ox, float oy, float oz)
{
    tri(m, a, b, c, col, ox, oy, oz);
    tri(m, a, c, d, col, ox, oy, oz);
}

static void quad_ds(mesh_t *m, int a, int b, int c, int d, int col, int flags)
{
    tri_f(m, a, b, c, col, 0, 0, 0, F_DS | flags);
    tri_f(m, a, c, d, col, 0, 0, 0, F_DS | flags);
}

/* a box from (x0, y0, z0) to (x1, y1, z1), its faces outward; the bottom left out */
static void box(mesh_t *m, float x0, float y0, float z0, float x1, float y1, float z1, int col, int top_col)
{
    int a = vtx(m, x0, y0, z0), b = vtx(m, x1, y0, z0), c = vtx(m, x1, y1, z0), d = vtx(m, x0, y1, z0);
    int e = vtx(m, x0, y0, z1), f = vtx(m, x1, y0, z1), g = vtx(m, x1, y1, z1), h = vtx(m, x0, y1, z1);
    quad(m, e, f, g, h, top_col, 0, 0, 1);
    quad(m, a, b, f, e, col, 0, -1, 0);
    quad(m, d, c, g, h, col, 0, 1, 0);
    quad(m, a, d, h, e, col, -1, 0, 0);
    quad(m, b, c, g, f, col, 1, 0, 0);
}

/* a spar: a square prism from p to q, half side r0 at p and r1 at q */
static void spar(mesh_t *m, const float *p, const float *q, float r0, float r1, int col)
{
    float d[3] = { q[0] - p[0], q[1] - p[1], q[2] - p[2] };
    float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (l < 1e-4f) return;
    for (int i = 0; i < 3; i++) d[i] /= l;
    /* two directions across it */
    float a[3] = { 0, 0, 1 };
    if (fabsf(d[2]) > 0.9f) a[0] = 1, a[2] = 0;
    float s1[3] = { d[1] * a[2] - d[2] * a[1], d[2] * a[0] - d[0] * a[2], d[0] * a[1] - d[1] * a[0] };
    float ls = sqrtf(s1[0] * s1[0] + s1[1] * s1[1] + s1[2] * s1[2]);
    for (int i = 0; i < 3; i++) s1[i] /= ls;
    float s2[3] = { d[1] * s1[2] - d[2] * s1[1], d[2] * s1[0] - d[0] * s1[2], d[0] * s1[1] - d[1] * s1[0] };
    int ip[4], iq[4];
    static const float CX[4] = { 1, -1, -1, 1 }, CY[4] = { 1, 1, -1, -1 };
    for (int k = 0; k < 4; k++) {
        ip[k] = vtx(m, p[0] + (s1[0] * CX[k] + s2[0] * CY[k]) * r0, p[1] + (s1[1] * CX[k] + s2[1] * CY[k]) * r0,
                    p[2] + (s1[2] * CX[k] + s2[2] * CY[k]) * r0);
        iq[k] = vtx(m, q[0] + (s1[0] * CX[k] + s2[0] * CY[k]) * r1, q[1] + (s1[1] * CX[k] + s2[1] * CY[k]) * r1,
                    q[2] + (s1[2] * CX[k] + s2[2] * CY[k]) * r1);
    }
    for (int k = 0; k < 4; k++) {
        int k2 = (k + 1) & 3;
        float o[3];
        for (int i = 0; i < 3; i++) o[i] = s1[i] * (CX[k] + CX[k2]) + s2[i] * (CY[k] + CY[k2]);
        quad(m, ip[k], ip[k2], iq[k2], iq[k], col, o[0], o[1], o[2]);
    }
}

static float st_x(const cls_t *c, int i)
{
    return -c->len * 0.5f + ST_S[i] * c->len;
}

static float st_w(const cls_t *c, int i)
{
    return ST_W[i] * c->beam * 0.5f;
}

static float st_zd(const cls_t *c, int i)
{
    return c->sheer + ST_Z[i] * c->sheer * 0.45f;
}

/* the deck's height at x */
static float deck_z(const cls_t *c, float x)
{
    float s = (x + c->len * 0.5f) / c->len;
    for (int i = 0; i + 1 < NST; i++) {
        if (s <= ST_S[i + 1]) {
            float t = (s - ST_S[i]) / (ST_S[i + 1] - ST_S[i]);
            if (t < 0) t = 0;
            return st_zd(c, i) + (st_zd(c, i + 1) - st_zd(c, i)) * t;
        }
    }
    return st_zd(c, NST - 1);
}

static float deck_w(const cls_t *c, float x)
{
    float s = (x + c->len * 0.5f) / c->len;
    for (int i = 0; i + 1 < NST; i++) {
        if (s <= ST_S[i + 1]) {
            float t = (s - ST_S[i]) / (ST_S[i + 1] - ST_S[i]);
            if (t < 0) t = 0;
            return st_w(c, i) + (st_w(c, i + 1) - st_w(c, i)) * t;
        }
    }
    return st_w(c, NST - 1);
}

static void build_hull(mesh_t *m, const cls_t *c)
{
    /* the rings: per side A rail top, B deck edge, C the wale's foot, D the
     * waterline, E just under it, and inside the bulwark Ai, Bi */
    enum { A = 0, B, C, D, E, AI, BI, NP };
    int ring[NST][2][NP], bot[NST];
    float rail = 0.75f;
    for (int i = 0; i < NST; i++) {
        float x = st_x(c, i), w = st_w(c, i), zd = st_zd(c, i);
        for (int s = 0; s < 2; s++) {
            float sg = s ? 1.0f : -1.0f;
            float wi = w - 0.22f > 0 ? w - 0.22f : w * 0.3f;
            ring[i][s][A] = vtx(m, x, sg * w, zd + rail);
            ring[i][s][B] = vtx(m, x, sg * w, zd);
            ring[i][s][C] = vtx(m, x, sg * w * 1.04f, zd * 0.5f);
            ring[i][s][D] = vtx(m, x, sg * w * 0.93f, 0.0f);
            ring[i][s][E] = vtx(m, x, sg * w * 0.82f, -0.4f);
            ring[i][s][AI] = vtx(m, x, sg * wi, zd + rail);
            ring[i][s][BI] = vtx(m, x, sg * wi, zd);
        }
        bot[i] = vtx(m, x, 0, -0.4f);
    }
    for (int i = 0; i + 1 < NST; i++) {
        for (int s = 0; s < 2; s++) {
            float sg = s ? 1.0f : -1.0f;
            const int *p = ring[i][s], *q = ring[i + 1][s];
            quad(m, p[A], q[A], q[B], p[B], C_PAINT, 0, sg, 0.1f);
            quad(m, p[B], q[B], q[C], p[C], C_WALE, 0, sg, 0);
            quad(m, p[C], q[C], q[D], p[D], C_HULL, 0, sg, -0.1f);
            quad(m, p[D], q[D], q[E], p[E], C_BOTTOM, 0, sg, -0.5f);
            quad(m, p[E], q[E], bot[i + 1], bot[i], C_BOTTOM, 0, 0, -1);
            quad(m, p[AI], q[AI], q[BI], p[BI], C_INNER, 0, -sg, 0);
            quad(m, p[A], q[A], q[AI], p[AI], C_RAIL, 0, 0, 1);
        }
        quad(m, ring[i][0][BI], ring[i + 1][0][BI], ring[i + 1][1][BI], ring[i][1][BI], C_DECK, 0, 0, 1);
    }
    /* the transom: the stern's face, a fan */
    {
        int order[11] = { ring[0][0][A], ring[0][0][B], ring[0][0][C], ring[0][0][D], ring[0][0][E], bot[0],
                          ring[0][1][E], ring[0][1][D], ring[0][1][C], ring[0][1][B], ring[0][1][A] };
        int mid = vtx(m, st_x(c, 0), 0, st_zd(c, 0) * 0.5f);
        for (int k = 0; k < 10; k++) tri(m, order[k], order[k + 1], mid, k < 2 || k > 7 ? C_PAINT : C_HULL, -1, 0, 0);
        tri(m, order[10], order[0], mid, C_PAINT, -1, 0, 0);
    }
    /* the quarterdeck: a raised box at the stern, windows and lanterns */
    {
        float x0 = st_x(c, 0) + 0.05f, x1 = c->castle_x;
        float zb = st_zd(c, 0) - 0.1f, zt = st_zd(c, 1) + c->castle_h;
        float w0 = st_w(c, 0) - 0.05f, w1 = deck_w(c, x1) - 0.25f;
        int a = vtx(m, x0, -w0, zb), b = vtx(m, x1, -w1, zb), cc = vtx(m, x1, w1, zb), d = vtx(m, x0, w0, zb);
        int e = vtx(m, x0, -w0, zt), f = vtx(m, x1, -w1, zt), g = vtx(m, x1, w1, zt), h = vtx(m, x0, w0, zt);
        quad(m, e, f, g, h, C_DECK, 0, 0, 1);
        quad(m, a, b, f, e, C_PAINT, 0, -1, 0);
        quad(m, d, cc, g, h, C_PAINT, 0, 1, 0);
        quad(m, a, d, h, e, C_PAINT, -1, 0, 0);
        quad(m, b, cc, g, f, C_INNER, 1, 0, 0);
        /* a door in its front, windows in its back */
        float dh = (zt - zb) * 0.7f;
        int d0 = vtx(m, x1 + 0.03f, -0.5f, zb), d1 = vtx(m, x1 + 0.03f, 0.5f, zb);
        int d2 = vtx(m, x1 + 0.03f, 0.5f, zb + dh), d3 = vtx(m, x1 + 0.03f, -0.5f, zb + dh);
        quad(m, d0, d1, d2, d3, C_DARK, 1, 0, 0);
        for (int k = -1; k <= 1; k++) {
            float y = (float)k * w0 * 0.55f, zz = zb + (zt - zb) * 0.35f;
            int q0 = vtx(m, x0 - 0.03f, y - 0.4f, zz), q1 = vtx(m, x0 - 0.03f, y + 0.4f, zz);
            int q2 = vtx(m, x0 - 0.03f, y + 0.4f, zz + 0.6f), q3 = vtx(m, x0 - 0.03f, y - 0.4f, zz + 0.6f);
            quad(m, q0, q1, q2, q3, C_WINDOW, -1, 0, 0);
        }
        /* the rail round its top */
        int r0 = vtx(m, x0, -w0, zt + 0.6f), r1 = vtx(m, x1, -w1, zt + 0.6f);
        int r2 = vtx(m, x1, w1, zt + 0.6f), r3 = vtx(m, x0, w0, zt + 0.6f);
        quad(m, e, f, r1, r0, C_RAIL, 0, -1, 0);
        quad(m, h, g, r2, r3, C_RAIL, 0, 1, 0);
        quad(m, e, h, r3, r0, C_RAIL, -1, 0, 0);
        /* the lanterns at its back corners */
        for (int s = -1; s <= 1; s += 2) {
            float y = (float)s * (w0 - 0.3f);
            box(m, x0 - 0.35f, y - 0.25f, zt + 0.6f, x0 + 0.15f, y + 0.25f, zt + 1.3f, C_LANTERN, C_DARK);
        }
    }
    /* the bowsprit */
    {
        float xb = st_x(c, NST - 1);
        float zb = st_zd(c, NST - 1);
        float p[3] = { xb - 1.5f, 0, zb + 0.2f }, q[3] = { xb + c->sprit, 0, zb + c->sprit * 0.42f };
        spar(m, p, q, 0.22f, 0.1f, C_MAST);
    }
    /* the masts and their tops */
    for (int k = 0; k < c->nmast; k++) {
        float x = c->mast_x[k], zb = deck_z(c, x), H = c->mast_h[k];
        float p[3] = { x, 0, zb }, q[3] = { x, 0, zb + H };
        spar(m, p, q, 0.28f, 0.14f, C_MAST);
        float zt = zb + H * 0.56f;
        box(m, x - 0.9f, -0.9f, zt, x + 0.9f, 0.9f, zt + 0.2f, C_MAST, C_MAST);
    }
}

static void build_ports(mesh_t *m, const cls_t *c, int cls)
{
    float pos[8][3];
    int n = prb_ports(cls, c->nmast == 1 ? 3 : c->nmast == 2 ? 5 : 6, pos);
    for (int i = 0; i < n; i++) {
        for (int s = -1; s <= 1; s += 2) {
            float x = pos[i][0], y = pos[i][1] * (float)s + 0.04f * (float)s, z = pos[i][2];
            int a = vtx(m, x - 0.32f, y, z - 0.28f), b = vtx(m, x + 0.32f, y, z - 0.28f);
            int cc = vtx(m, x + 0.32f, y, z + 0.28f), d = vtx(m, x - 0.32f, y, z + 0.28f);
            quad(m, a, b, cc, d, C_DARK, 0, (float)s, 0);
            /* the barrel's end, out of the port */
            float bp[3] = { x, y - 0.05f * (float)s, z }, bq[3] = { x, y + 0.75f * (float)s, z + 0.05f };
            spar(m, bp, bq, 0.13f, 0.11f, C_DARK);
        }
    }
}

void prb_fog(uint32_t fog_rgb, float near, float far)
{
    s_fog = prr_565(fog_rgb);
    s_fog_near = near;
    s_fog_far = far > near + 1.0f ? far : near + 1.0f;
}

static int fog_of(float z)
{
    float fa = (z - s_fog_near) / (s_fog_far - s_fog_near);
    if (fa <= 0) return 0;
    if (fa >= 1) return 32;
    return (int)(fa * fa * 0.3f * 32.0f + fa * 0.7f * 32.0f);
}

void prb_build(void)
{
    if (s_built) return;
    for (int k = 0; k < PB_CLASSES; k++) {
        mesh_t *m = &s_mesh[k];
        m->v = s_v[k];
        m->maxv = MAXV;
        m->t = s_t[k];
        m->maxt = MAXT;
        m->nv = m->nt = 0;
        build_hull(m, &CLS[k]);
        build_ports(m, &CLS[k], k);
    }
    s_built = true;
}

float prb_length(int cls)
{
    return CLS[cls % PB_CLASSES].len;
}

float prb_beam(int cls)
{
    return CLS[cls % PB_CLASSES].beam;
}

int prb_ports(int cls, int guns, float out[][3])
{
    const cls_t *c = &CLS[cls % PB_CLASSES];
    if (guns < 1) guns = 1;
    if (guns > 8) guns = 8;
    float xa = -c->len * 0.26f, xb = c->len * 0.26f;
    for (int i = 0; i < guns; i++) {
        float x = guns == 1 ? 0 : xa + (xb - xa) * (float)i / (float)(guns - 1);
        out[i][0] = x;
        out[i][1] = deck_w(c, x) * 1.03f;
        out[i][2] = deck_z(c, x) * 0.76f;
    }
    return guns;
}

int prb_masts(int cls, float out[][3])
{
    const cls_t *c = &CLS[cls % PB_CLASSES];
    for (int k = 0; k < c->nmast; k++) {
        out[k][0] = c->mast_x[k];
        out[k][1] = 0;
        out[k][2] = deck_z(c, c->mast_x[k]) + c->mast_h[k];
    }
    return c->nmast;
}

void prb_lanterns(int cls, float out[2][3])
{
    const cls_t *c = &CLS[cls % PB_CLASSES];
    float x0 = st_x(c, 0) - 0.1f, w0 = st_w(c, 0) - 0.35f, zt = st_zd(c, 1) + c->castle_h + 0.95f;
    for (int s = 0; s < 2; s++) {
        out[s][0] = x0;
        out[s][1] = s ? w0 : -w0;
        out[s][2] = zt;
    }
}

/* --------------------------------------------------------------------------
 * The rig, made each frame
 * -------------------------------------------------------------------------- */

#define NU 4
#define NV 3

static void sail(mesh_t *m, const pb_pose_t *ps, float mx, float top, float bot, float wt, float wb, float phase)
{
    float set = ps->sail_set;
    float ct = cosf(ps->trim), st = sinf(ps->trim);
    /* the yard */
    {
        float half = wt * 0.5f + 0.7f;
        float p[3] = { mx + 0.45f - half * st * -1.0f * 0, 0, top + 0.15f };
        float a[3] = { mx + 0.3f + half * st, -half * ct, top + 0.15f }, b[3] = { mx + 0.3f - half * st, half * ct, top + 0.15f };
        (void)p;
        spar(m, a, b, 0.12f, 0.12f, C_MAST);
    }
    if (set < 0.06f) {
        /* furled along the yard */
        float half = wt * 0.5f;
        int a = vtx(m, mx + 0.45f + half * st, -half * ct, top);
        int b = vtx(m, mx + 0.45f - half * st, half * ct, top);
        int c = vtx(m, mx + 0.45f - half * st, half * ct, top - 0.55f);
        int d = vtx(m, mx + 0.45f + half * st, -half * ct, top - 0.55f);
        quad_ds(m, a, b, c, d, C_SAIL, 0);
        return;
    }
    float bset = top - (top - bot) * set;
    float belly = (ps->fill * 0.14f + 0.02f) * wb;
    int idx[NV + 1][NU + 1];
    for (int iv = 0; iv <= NV; iv++) {
        float v = (float)iv / NV;
        float z = top - (top - bset) * v;
        float w = wt + (wb - wt) * v * set;
        for (int iu = 0; iu <= NU; iu++) {
            float u = (float)iu / NU;
            float y = (u - 0.5f) * w;
            float cu = 2.0f * u - 1.0f;
            float b = belly * (1.0f - cu * cu) * sinf(3.14159f * (0.2f + 0.8f * v));
            b += ps->flutter * 0.4f * sinf(ps->t * 13.0f + u * 7.0f + v * 3.0f + phase) * (0.3f + v);
            float xo = 0.45f + b;
            int k = vtx(m, mx + xo * ct - y * st, xo * st + y * ct, z);
            idx[iv][iu] = k;
        }
    }
    for (int iv = 0; iv < NV; iv++)
        for (int iu = 0; iu < NU; iu++)
            quad_ds(m, idx[iv][iu], idx[iv][iu + 1], idx[iv + 1][iu + 1], idx[iv + 1][iu], C_SAIL, 0);
}

static void build_rig(mesh_t *m, const pb_pose_t *ps)
{
    const cls_t *c = &CLS[ps->cls % PB_CLASSES];
    for (int k = 0; k < c->nmast; k++) {
        float x = c->mast_x[k], zb = deck_z(c, x), H = c->mast_h[k], w = c->sail_w[k];
        sail(m, ps, x, zb + H * 0.54f, zb + 3.0f, w, w * 1.1f, (float)k);
        sail(m, ps, x, zb + H * 0.88f, zb + H * 0.58f, w * 0.68f, w * 0.9f, (float)k + 2.0f);
    }
    /* the jib, from the first mast to the bowsprit's end, bellied to leeward */
    if (ps->sail_set > 0.1f) {
        float x = c->mast_x[0], zb = deck_z(c, x), H = c->mast_h[0];
        float xb = st_x(c, NST - 1), zbow = st_zd(c, NST - 1);
        float lee = -sinf(ps->flag_a);
        int head = vtx(m, x + 0.4f, 0, zb + H * 0.66f);
        int tack = vtx(m, xb + c->sprit * 0.95f, 0, zbow + c->sprit * 0.4f + 0.2f);
        int clew = vtx(m, xb - 1.0f, lee * 0.8f, zbow + 1.2f);
        float mid[3];
        for (int i = 0; i < 3; i++) mid[i] = (m->v[head][i] + m->v[tack][i] + m->v[clew][i]) / 3.0f;
        mid[1] += lee * (ps->fill * 1.3f + 0.1f) + ps->flutter * 0.4f * sinf(ps->t * 11.0f);
        int mi = vtx(m, mid[0], mid[1], mid[2]);
        tri_f(m, head, tack, mi, C_SAIL, 0, 0, 0, F_DS);
        tri_f(m, tack, clew, mi, C_SAIL, 0, 0, 0, F_DS);
        tri_f(m, clew, head, mi, C_SAIL, 0, 0, 0, F_DS);
    }
    /* the flag on the tallest mast, streaming downwind */
    {
        int km = 0;
        for (int k = 1; k < c->nmast; k++)
            if (c->mast_h[k] > c->mast_h[km]) km = k;
        float x = c->mast_x[km], top = deck_z(c, x) + c->mast_h[km] + 0.1f;
        float dx = cosf(ps->flag_a), dy = -sinf(ps->flag_a);
        float px = -dy, py = dx;
        float L = c->len * 0.11f, Hf = L * 0.62f;
        int up[5], dn[5];
        for (int k = 0; k <= 4; k++) {
            float s = (float)k / 4.0f;
            float wv = sinf(ps->t * 8.0f - (float)k * 1.3f) * 0.28f * s * L * 0.3f;
            float ox = x + dx * s * L + px * wv, oy = dy * s * L + py * wv;
            up[k] = vtx(m, ox, oy, top - s * 0.2f);
            dn[k] = vtx(m, ox, oy, top - Hf - s * 0.25f);
        }
        for (int k = 0; k < 4; k++) quad_ds(m, up[k], up[k + 1], dn[k + 1], dn[k], C_FLAG, 0);
        /* the skull, a white patch */
        float s0 = 0.32f, s1 = 0.62f;
        int a = vtx(m, x + dx * s0 * L, dy * s0 * L, top - Hf * 0.25f);
        int b = vtx(m, x + dx * s1 * L, dy * s1 * L, top - Hf * 0.25f);
        int cc = vtx(m, x + dx * s1 * L, dy * s1 * L, top - Hf * 0.7f);
        int d = vtx(m, x + dx * s0 * L, dy * s0 * L, top - Hf * 0.7f);
        quad_ds(m, a, b, cc, d, C_WHITE, F_FRONT);
    }
}

/* --------------------------------------------------------------------------
 * A frame
 * -------------------------------------------------------------------------- */

static inline uint16_t shade(uint32_t rgb, float k, uint32_t amb)
{
    float r = (float)((rgb >> 16) & 255) * k + (float)((amb >> 16) & 255) * 0.16f;
    float g = (float)((rgb >> 8) & 255) * k + (float)((amb >> 8) & 255) * 0.16f;
    float b = (float)(rgb & 255) * k + (float)(amb & 255) * 0.16f;
    int R = (int)r, G = (int)g, B = (int)b;
    if (R > 255) R = 255;
    if (G > 255) G = 255;
    if (B > 255) B = 255;
    if (R < 0) R = 0;
    if (G < 0) G = 0;
    if (B < 0) B = 0;
    return (uint16_t)(((R & 0xF8) << 8) | ((G & 0xFC) << 3) | (B >> 3));
}

static uint32_t darken(uint32_t rgb, float k)
{
    int r = (int)((float)((rgb >> 16) & 255) * k), g = (int)((float)((rgb >> 8) & 255) * k), b = (int)((float)(rgb & 255) * k);
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static void add_tri(pb_draw_t *d, const float *x, const float *y, float depth, uint16_t col, int alpha, int occ)
{
    if (d->n >= PB_MAXT) return;
    pb_tri_t *t = &d->t[d->n++];
    for (int i = 0; i < 3; i++) {
        t->x[i] = x[i];
        t->y[i] = y[i];
    }
    t->depth = depth;
    t->col = col;
    t->alpha = (uint8_t)alpha;
    t->occ = (int8_t)occ;
}

typedef struct {
    float lat, dz, d;
} cv_t;

/* A triangle in the eye's space: cut at the near plane, projected, kept */
static void emit(pb_draw_t *dr, const pr_proj_t *p, const cv_t *a, const cv_t *b, const cv_t *c, float depth,
                 uint16_t col, int alpha)
{
    cv_t in[3] = { *a, *b, *c }, poly[4];
    int n = 0;
    for (int i = 0; i < 3; i++) {
        const cv_t *u = &in[i], *v = &in[(i + 1) % 3];
        bool ui = u->d >= NEAR, vi = v->d >= NEAR;
        if (ui) poly[n++] = *u;
        if (ui != vi && n < 4) {
            float t = (NEAR - u->d) / (v->d - u->d);
            poly[n].lat = u->lat + (v->lat - u->lat) * t;
            poly[n].dz = u->dz + (v->dz - u->dz) * t;
            poly[n].d = NEAR;
            n++;
        }
    }
    if (n < 3) return;
    float sx[4], sy[4], dmin = 1e9f;
    for (int i = 0; i < n; i++) {
        float id = 1.0f / poly[i].d;
        sx[i] = p->cxo + p->f * poly[i].lat * id;
        sy[i] = p->hor - p->f * poly[i].dz * id;
        if (poly[i].d < dmin) dmin = poly[i].d;
    }
    int occ = prr_occ_slice(dmin);
    float x1[3] = { sx[0], sx[1], sx[2] }, y1[3] = { sy[0], sy[1], sy[2] };
    add_tri(dr, x1, y1, depth, col, alpha, occ);
    if (n == 4) {
        float x2[3] = { sx[0], sx[2], sx[3] }, y2[3] = { sy[0], sy[2], sy[3] };
        add_tri(dr, x2, y2, depth, col, alpha, occ);
    }
}

void prb_prepare(pb_draw_t *d, const pb_pose_t *ps, const pr_proj_t *p, const float sun[3], uint32_t amb_rgb,
                 bool night)
{
    prb_build();
    d->n = 0;
    d->on = false;
    const mesh_t *sm = &s_mesh[ps->cls % PB_CLASSES];
    static float dv[DMAXV][3];
    static mtri_t dt[DMAXT];
    mesh_t dm = { dv, 0, DMAXV, dt, 0, DMAXT };
    build_rig(&dm, ps);
    /* the ship's depth, and whether it is in front at all */
    float ex = prw_d(ps->p[0] - p->cx), ey = prw_d(ps->p[1] - p->cy);
    d->depth = ex * p->fx + ey * p->fy;
    float reach = CLS[ps->cls % PB_CLASSES].len * 0.8f + 20.0f;
    if (d->depth < -reach) return;
    float lat = ex * p->rx + ey * p->ry;
    if (fabsf(lat) > d->depth * 1.6f + reach) return;
    d->on = true;
    /* the colours of the slots */
    float dk = 1.0f - ps->damage * 0.45f;
    uint32_t pal[14];
    pal[C_HULL] = darken(ps->hull, dk);
    pal[C_BOTTOM] = darken(ps->hull, dk * 0.7f);
    pal[C_PAINT] = darken(ps->paint, dk);
    pal[C_WALE] = darken(ps->hull, dk * 0.55f);
    pal[C_DECK] = darken(0xB08A5C, dk);
    pal[C_INNER] = darken(0x8E6A44, dk);
    pal[C_RAIL] = darken(0x5A3E26, dk);
    pal[C_DARK] = 0x1C1A18;
    pal[C_MAST] = 0x6A4A2E;
    pal[C_SAIL] = ps->sail;
    pal[C_FLAG] = 0x141414;
    pal[C_WHITE] = 0xE8E4DA;
    pal[C_WINDOW] = night || ps->lanterns ? 0xFFC864 : 0x2A3440;
    pal[C_LANTERN] = ps->lanterns ? 0xFFE08A : 0x3A3226;
    float eye[3] = { p->cx, p->cy, p->cz };
    for (int pass = 0; pass < 2; pass++) {
        const mesh_t *m = pass ? &dm : sm;
        static cv_t cv[MAXV];
        static float wv[MAXV][3];
        for (int i = 0; i < m->nv; i++) {
            const float *v = m->v[i];
            for (int k = 0; k < 3; k++) wv[i][k] = ps->p[k] + ps->f[k] * v[0] + ps->r[k] * v[1] + ps->u[k] * v[2];
            float dx = prw_d(wv[i][0] - eye[0]), dy = prw_d(wv[i][1] - eye[1]);
            cv[i].d = dx * p->fx + dy * p->fy;
            cv[i].lat = dx * p->rx + dy * p->ry;
            cv[i].dz = wv[i][2] - eye[2];
            wv[i][0] = dx;
            wv[i][1] = dy;
            wv[i][2] = cv[i].dz;
        }
        for (int i = 0; i < m->nt; i++) {
            const mtri_t *t = &m->t[i];
            const cv_t *a = &cv[t->a], *b = &cv[t->b], *c = &cv[t->c];
            if (a->d < NEAR && b->d < NEAR && c->d < NEAR) continue;
            float n[3];
            for (int k = 0; k < 3; k++) n[k] = ps->f[k] * t->n[0] + ps->r[k] * t->n[1] + ps->u[k] * t->n[2];
            float facing = n[0] * wv[t->a][0] + n[1] * wv[t->a][1] + n[2] * wv[t->a][2];
            if (!(t->flags & F_DS) && facing >= 0) continue;
            float dif = n[0] * sun[0] + n[1] * sun[1] + n[2] * sun[2];
            int alpha = 32;
            float k;
            int col = t->col;
            if (t->flags & F_DS) {
                /* canvas: lit from either side, and a little light through it */
                k = 0.5f + 0.5f * fabsf(dif);
                if ((dif > 0) != (facing < 0)) k *= 0.85f;
                if (ps->ghost && (col == C_SAIL || col == C_FLAG)) alpha = 16;
            } else {
                if (dif < 0) dif = 0;
                k = 0.42f + 0.62f * dif;
            }
            if (night) k = k * 0.55f + 0.08f;
            uint16_t c565;
            if (col == C_LANTERN || (col == C_WINDOW && (night || ps->lanterns))) c565 = shade(pal[col], 1.0f, 0);
            else c565 = shade(pal[col], k, amb_rgb);
            float dep = (a->d + b->d + c->d) * (1.0f / 3.0f);
            int fa = fog_of(dep);
            if (fa) c565 = prr_blend(c565, s_fog, fa);
            if (t->flags & F_FRONT) dep -= 0.3f;
            emit(d, p, a, b, c, dep, c565, alpha);
        }
    }
    /* far first */
    for (int i = 1; i < d->n; i++) {
        pb_tri_t t = d->t[i];
        int j = i - 1;
        while (j >= 0 && d->t[j].depth < t.depth) {
            d->t[j + 1] = d->t[j];
            j--;
        }
        d->t[j + 1] = t;
    }
}

void prb_fill(uint16_t *out, int W, int y0, int y1, const float *xs, const float *ys, uint16_t col, int alpha,
              const int16_t *occ)
{
    float ax = xs[0], ay = ys[0], bx = xs[1], by = ys[1], cx = xs[2], cy = ys[2], t;
    if (ay > by) {
        t = ax, ax = bx, bx = t;
        t = ay, ay = by, by = t;
    }
    if (by > cy) {
        t = bx, bx = cx, cx = t;
        t = by, by = cy, cy = t;
    }
    if (ay > by) {
        t = ax, ax = bx, bx = t;
        t = ay, ay = by, by = t;
    }
    if (cy - ay < 1e-4f) return;
    int ys0 = (int)ceilf(ay - 0.5f), ys1 = (int)ceilf(cy - 0.5f);
    if (ys0 < y0) ys0 = y0;
    if (ys1 > y1) ys1 = y1;
    float il = 1.0f / (cy - ay);
    float iu = by - ay > 1e-4f ? 1.0f / (by - ay) : 0, id = cy - by > 1e-4f ? 1.0f / (cy - by) : 0;
    for (int y = ys0; y < ys1; y++) {
        float py = (float)y + 0.5f;
        float xl = ax + (cx - ax) * (py - ay) * il;
        float xr = py < by ? ax + (bx - ax) * (py - ay) * iu : bx + (cx - bx) * (py - by) * id;
        if (xl > xr) t = xl, xl = xr, xr = t;
        int xa = (int)ceilf(xl - 0.5f), xb = (int)ceilf(xr - 0.5f);
        if (xa < 0) xa = 0;
        if (xb > W) xb = W;
        uint16_t *o = out + (size_t)y * W;
        if (occ) {
            if (alpha >= 32) {
                for (int x = xa; x < xb; x++)
                    if (y < occ[x]) o[x] = col;
            } else {
                for (int x = xa; x < xb; x++)
                    if (y < occ[x]) o[x] = prr_blend(o[x], col, alpha);
            }
        } else if (alpha >= 32) {
            for (int x = xa; x < xb; x++) o[x] = col;
        } else {
            for (int x = xa; x < xb; x++) o[x] = prr_blend(o[x], col, alpha);
        }
    }
}

void prb_draw(const pb_draw_t *d, uint16_t *out, int W, int H, int y0, int y1)
{
    if (!d->on) return;
    if (y1 > H) y1 = H;
    for (int i = 0; i < d->n; i++) {
        const pb_tri_t *t = &d->t[i];
        prb_fill(out, W, y0, y1, t->x, t->y, t->col, t->alpha, prr_occ(t->occ));
    }
}
