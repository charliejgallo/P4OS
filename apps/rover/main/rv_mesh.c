/*
 * EXPLORADOR - the things made of triangles (see rv_mesh.h)
 *
 * A part is built in a frame of its own (a wheel turned by the steering and
 * by its roll, a leg by its gait, the turret by the aim) that the current
 * transform places in the thing's space, so every model is a few lines of
 * boxes, bars, prisms and blobs. Each triangle keeps its colour, flags and
 * outward normal; the outside is told by a point inside the part.
 */
#include "rv_mesh.h"
#include "rv_mem.h"

#include <math.h>
#include <string.h>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

#define MAXV  700
#define MAXT  1000
#define NEAR  0.4f

#define F_DS    1       /* seen from both sides (glass, a pennant) */
#define F_EMIT  2       /* gives light: not shaded */
#define F_FRONT 4       /* drawn over what shares its depth (eyes, a stripe) */

typedef struct {
    uint16_t a, b, c;
    uint8_t  flags, alpha;
    uint32_t rgb;
    float    n[3];
} mtri_t;

typedef struct {
    float  v[MAXV][3];
    int    nv;
    mtri_t t[MAXT];
    int    nt;
} mesh_t;

/* where a part's frame is: o + ax * x + ay * y + az * z */
typedef struct {
    float o[3], ax[3], ay[3], az[3];
} xf_t;

static mesh_t s_m;
static xf_t   s_xf;
static uint16_t s_fog;
static float  s_fog_near = 1e9f, s_fog_far = 2e9f;

/* --------------------------------------------------------------------------
 * Frames
 * -------------------------------------------------------------------------- */

static void xf_root(void)
{
    memset(&s_xf, 0, sizeof s_xf);
    s_xf.ax[0] = s_xf.ay[1] = s_xf.az[2] = 1;
}

static void xf_point(const xf_t *x, float px, float py, float pz, float out[3])
{
    for (int i = 0; i < 3; i++) out[i] = x->o[i] + x->ax[i] * px + x->ay[i] * py + x->az[i] * pz;
}

/* A child frame at (px, py, pz) of the parent, turned left by yaw, then up
 * by pitch about its own y (pitch spins a wheel, swings a leg forward) */
static xf_t xf_child(const xf_t *par, float px, float py, float pz, float yaw, float pitch)
{
    xf_t c;
    xf_point(par, px, py, pz, c.o);
    float ca = rvr_cos(yaw), sa = rvr_sin(yaw), cp = rvr_cos(pitch), sp = rvr_sin(pitch);
    /* after the yaw */
    float X1[3] = { ca, -sa, 0 }, Y1[3] = { sa, ca, 0 }, Z1[3] = { 0, 0, 1 };
    /* after the pitch about Y1 */
    float X2[3], Z2[3];
    for (int i = 0; i < 3; i++) {
        X2[i] = cp * X1[i] + sp * Z1[i];
        Z2[i] = cp * Z1[i] - sp * X1[i];
    }
    for (int i = 0; i < 3; i++) {
        c.ax[i] = par->ax[i] * X2[0] + par->ay[i] * X2[1] + par->az[i] * X2[2];
        c.ay[i] = par->ax[i] * Y1[0] + par->ay[i] * Y1[1] + par->az[i] * Y1[2];
        c.az[i] = par->ax[i] * Z2[0] + par->ay[i] * Z2[1] + par->az[i] * Z2[2];
    }
    return c;
}

/* --------------------------------------------------------------------------
 * Building
 * -------------------------------------------------------------------------- */

static int vtx(float x, float y, float z)
{
    mesh_t *m = &s_m;
    if (m->nv >= MAXV) return MAXV - 1;
    xf_point(&s_xf, x, y, z, m->v[m->nv]);
    return m->nv++;
}

/* a triangle whose outside looks away from the point c (the thing's space);
 * with F_DS the side does not matter */
static void tri(int a, int b, int cc, uint32_t rgb, int flags, int alpha, const float *c)
{
    mesh_t *m = &s_m;
    if (m->nt >= MAXT) return;
    float e1[3], e2[3], n[3];
    for (int i = 0; i < 3; i++) {
        e1[i] = m->v[b][i] - m->v[a][i];
        e2[i] = m->v[cc][i] - m->v[a][i];
    }
    n[0] = e1[1] * e2[2] - e1[2] * e2[1];
    n[1] = e1[2] * e2[0] - e1[0] * e2[2];
    n[2] = e1[0] * e2[1] - e1[1] * e2[0];
    float l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (l < 1e-7f) return;
    if (c) {
        float o[3];
        for (int i = 0; i < 3; i++) o[i] = (m->v[a][i] + m->v[b][i] + m->v[cc][i]) * (1.0f / 3.0f) - c[i];
        if (n[0] * o[0] + n[1] * o[1] + n[2] * o[2] < 0) {
            int t = b;
            b = cc;
            cc = t;
            n[0] = -n[0];
            n[1] = -n[1];
            n[2] = -n[2];
        }
    }
    mtri_t *t = &m->t[m->nt++];
    t->a = (uint16_t)a;
    t->b = (uint16_t)b;
    t->c = (uint16_t)cc;
    t->rgb = rgb;
    t->flags = (uint8_t)flags;
    t->alpha = (uint8_t)alpha;
    for (int i = 0; i < 3; i++) t->n[i] = n[i] / l;
}

static void quad(int a, int b, int c, int d, uint32_t rgb, int flags, int alpha, const float *cen)
{
    tri(a, b, c, rgb, flags, alpha, cen);
    tri(a, c, d, rgb, flags, alpha, cen);
}

/* the centre of the current frame's point, in the thing's space */
static void cen_of(float x, float y, float z, float out[3])
{
    xf_point(&s_xf, x, y, z, out);
}

/* a box, its bottom left out */
static void box(float x0, float y0, float z0, float x1, float y1, float z1, uint32_t col, uint32_t top, int flags)
{
    float c[3];
    cen_of((x0 + x1) * 0.5f, (y0 + y1) * 0.5f, (z0 + z1) * 0.5f, c);
    int a = vtx(x0, y0, z0), b = vtx(x1, y0, z0), cc = vtx(x1, y1, z0), d = vtx(x0, y1, z0);
    int e = vtx(x0, y0, z1), f = vtx(x1, y0, z1), g = vtx(x1, y1, z1), h = vtx(x0, y1, z1);
    quad(e, f, g, h, top, flags, 32, c);
    quad(a, b, f, e, col, flags, 32, c);
    quad(d, cc, g, h, col, flags, 32, c);
    quad(a, d, h, e, col, flags, 32, c);
    quad(b, cc, g, f, col, flags, 32, c);
}

/* a bar of four sides from p to q (this frame), half side r0 at p and r1 at q */
static void bar(const float *p, const float *q, float r0, float r1, uint32_t col, int flags)
{
    float d[3] = { q[0] - p[0], q[1] - p[1], q[2] - p[2] };
    float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (l < 1e-4f) return;
    for (int i = 0; i < 3; i++) d[i] /= l;
    float a[3] = { 0, 0, 1 };
    if (fabsf(d[2]) > 0.9f) a[0] = 1, a[2] = 0;
    float s1[3] = { d[1] * a[2] - d[2] * a[1], d[2] * a[0] - d[0] * a[2], d[0] * a[1] - d[1] * a[0] };
    float ls = sqrtf(s1[0] * s1[0] + s1[1] * s1[1] + s1[2] * s1[2]);
    for (int i = 0; i < 3; i++) s1[i] /= ls;
    float s2[3] = { d[1] * s1[2] - d[2] * s1[1], d[2] * s1[0] - d[0] * s1[2], d[0] * s1[1] - d[1] * s1[0] };
    int ip[4], iq[4];
    static const float CX[4] = { 1, -1, -1, 1 }, CY[4] = { 1, 1, -1, -1 };
    for (int k = 0; k < 4; k++) {
        ip[k] = vtx(p[0] + (s1[0] * CX[k] + s2[0] * CY[k]) * r0, p[1] + (s1[1] * CX[k] + s2[1] * CY[k]) * r0,
                    p[2] + (s1[2] * CX[k] + s2[2] * CY[k]) * r0);
        iq[k] = vtx(q[0] + (s1[0] * CX[k] + s2[0] * CY[k]) * r1, q[1] + (s1[1] * CX[k] + s2[1] * CY[k]) * r1,
                    q[2] + (s1[2] * CX[k] + s2[2] * CY[k]) * r1);
    }
    float c[3];
    cen_of((p[0] + q[0]) * 0.5f, (p[1] + q[1]) * 0.5f, (p[2] + q[2]) * 0.5f, c);
    for (int k = 0; k < 4; k++) {
        int k2 = (k + 1) & 3;
        quad(ip[k], ip[k2], iq[k2], iq[k], col, flags, 32, c);
    }
}

static void barv(float x0, float y0, float z0, float x1, float y1, float z1, float r0, float r1, uint32_t col, int flags)
{
    float p[3] = { x0, y0, z0 }, q[3] = { x1, y1, z1 };
    bar(p, q, r0, r1, col, flags);
}

/* a prism of n sides standing on z: radius r0 at z0, r1 at z1 (r1 = 0: a
 * point); the top capped */
static void prism(int n, float r0, float r1, float z0, float z1, uint32_t side, uint32_t alt, uint32_t topc, int flags)
{
    int lo[12], hi[12];
    if (n > 12) n = 12;
    float c[3];
    cen_of(0, 0, (z0 + z1) * 0.5f, c);
    for (int i = 0; i < n; i++) {
        float a = (float)i * 6.2831853f / (float)n;
        float ca = rvr_cos(a), sa = rvr_sin(a);
        lo[i] = vtx(ca * r0, sa * r0, z0);
        hi[i] = r1 > 0 ? vtx(ca * r1, sa * r1, z1) : -1;
    }
    int top = r1 > 0 ? -1 : vtx(0, 0, z1);
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        uint32_t col = (i & 1) ? alt : side;
        if (top >= 0) tri(lo[i], lo[j], top, col, flags, 32, c);
        else quad(lo[i], lo[j], hi[j], hi[i], col, flags, 32, c);
    }
    if (top < 0) {
        int mid = vtx(0, 0, z1);
        for (int i = 0; i < n; i++) tri(hi[i], hi[(i + 1) % n], mid, topc, flags, 32, c);
    }
}

static uint32_t darker(uint32_t rgb, float k)
{
    int r = (int)((float)((rgb >> 16) & 255) * k), g = (int)((float)((rgb >> 8) & 255) * k), b = (int)((float)(rgb & 255) * k);
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

/* a wheel: an octagon in x-z, its tread along y (half width w), turned by
 * the frame; the outer face (side > 0: +y) silver */
static void wheel(float R, float w, int side, uint32_t rimc)
{
    int a[8], b[8];
    float c[3];
    cen_of(0, 0, 0, c);
    for (int i = 0; i < 8; i++) {
        float t = (float)i * 0.7853982f + 0.3927f;
        a[i] = vtx(rvr_cos(t) * R, -w, rvr_sin(t) * R);
        b[i] = vtx(rvr_cos(t) * R, w, rvr_sin(t) * R);
    }
    for (int i = 0; i < 8; i++) {
        int j = (i + 1) & 7;
        quad(a[i], a[j], b[j], b[i], (i & 1) ? 0x1C1C20 : 0x2C2C32, 0, 32, c);
    }
    int ma = vtx(0, -w * 1.15f, 0), mb = vtx(0, w * 1.15f, 0);
    for (int i = 0; i < 8; i++) {
        int j = (i + 1) & 7;
        uint32_t rim = (i & 1) ? rimc : darker(rimc, 0.72f);
        tri(a[i], a[j], ma, side < 0 ? rim : 0x26262A, 0, 32, c);
        tri(b[i], b[j], mb, side > 0 ? rim : 0x26262A, 0, 32, c);
    }
}

/* an ellipsoid round (cx, cy, cz), from lat0 to lat1 (0 the top, 1 the
 * bottom); the bands in mask take the second colour and flags */
static void blob(float cx, float cy, float cz, float rx, float ry, float rz, int nlat, int nlon, float lat0, float lat1,
                 uint32_t col, int flags, int alpha, uint32_t col2, int flags2, unsigned mask, float jitter, uint32_t seed)
{
    int ring[9][12];
    if (nlat > 8) nlat = 8;
    if (nlon > 12) nlon = 12;
    float c[3];
    cen_of(cx, cy, cz, c);
    int top = -1, bot = -1;
    for (int i = 0; i <= nlat; i++) {
        float la = (lat0 + (lat1 - lat0) * (float)i / (float)nlat) * 3.1415927f;
        float sz = rvr_cos(la), sr = rvr_sin(la);
        if (sr < 1e-3f) {
            int v = vtx(cx, cy, cz + rz * sz);
            if (i == 0) top = v;
            else bot = v;
            for (int j = 0; j < nlon; j++) ring[i][j] = v;
            continue;
        }
        for (int j = 0; j < nlon; j++) {
            float lo = (float)j * 6.2831853f / (float)nlon + (i & 1) * 3.1415927f / (float)nlon;
            float k = 1.0f;
            if (jitter > 0) {
                uint32_t h = (uint32_t)(i * 31 + j) * 2654435761u ^ seed;
                h ^= h >> 13;
                k = 1.0f + jitter * ((float)(h & 255) / 255.0f - 0.5f);
            }
            ring[i][j] = vtx(cx + rx * sr * rvr_cos(lo) * k, cy + ry * sr * rvr_sin(lo) * k, cz + rz * sz * k);
        }
    }
    (void)top;
    (void)bot;
    for (int i = 0; i < nlat; i++) {
        bool alt = (mask >> i) & 1;
        uint32_t cl = alt ? col2 : col;
        int fl = alt ? flags2 : flags;
        for (int j = 0; j < nlon; j++) {
            int j2 = (j + 1) % nlon;
            int a = ring[i][j], b = ring[i][j2], d = ring[i + 1][j], e = ring[i + 1][j2];
            if (a == b) tri(a, e, d, cl, fl, alpha, c);
            else if (d == e) tri(a, b, d, cl, fl, alpha, c);
            else quad(a, b, e, d, cl, fl, alpha, c);
        }
    }
    /* an open bottom (a cap): close it flat */
    if (lat1 < 0.999f && lat1 > 0.3f) {
        float z = cz + rz * rvr_cos(lat1 * 3.1415927f);
        int mid = vtx(cx, cy, z);
        for (int j = 0; j < nlon; j++) tri(ring[nlat][j], ring[nlat][(j + 1) % nlon], mid, col2, flags2 | F_DS, alpha, NULL);
    }
}

/* --------------------------------------------------------------------------
 * The rover
 * -------------------------------------------------------------------------- */

#define WX 1.35f
#define WY 1.08f
#define WR 0.55f

static xf_t turret_frame(const xf_t *root, const rm_pose_t *ps, float lift)
{
    xf_t t = xf_child(root, -1.15f, 0, 1.38f + lift, ps->aim_yaw, 0);
    return xf_child(&t, 0.25f, 0, 0.45f, 0, ps->aim_pitch);
}

static void build_rover(const rm_pose_t *ps)
{
    xf_t root = s_xf;
    uint32_t paint = ps->paint, trim = ps->trim, dark = 0x2A2C32, metal = 0x50545C;
    /* the wheels on their springs, the front ones steered */
    float lift = 0;
    for (int i = 0; i < 4; i++) {
        float x = i < 2 ? WX : -WX, y = (i & 1) ? WY : -WY;
        s_xf = xf_child(&root, x, y, WR + ps->wheel_z[i], i < 2 ? ps->steer : 0, -ps->roll);
        wheel(WR, 0.21f, (i & 1) ? 1 : -1, ps->rim ? ps->rim : 0xA8ACB4);
        lift += ps->wheel_z[i] * 0.25f;
    }
    s_xf = xf_child(&root, 0, 0, lift, 0, 0);
    /* the chassis, the tub, the hood */
    box(-1.95f, -0.78f, 0.52f, 1.95f, 0.78f, 0.95f, dark, dark, 0);
    box(-1.85f, -0.98f, 0.9f, 1.15f, 0.98f, 1.38f, paint, 0x26282C, 0);
    {
        float c[3];
        cen_of(1.6f, 0, 1.1f, c);
        int a = vtx(1.15f, -0.98f, 0.9f), b = vtx(1.15f, 0.98f, 0.9f), e = vtx(1.15f, -0.98f, 1.38f), f = vtx(1.15f, 0.98f, 1.38f);
        int g = vtx(2.15f, -0.9f, 0.9f), h = vtx(2.15f, 0.9f, 0.9f), k = vtx(2.15f, -0.9f, 1.12f), l = vtx(2.15f, 0.9f, 1.12f);
        quad(e, f, l, k, paint, 0, 32, c);
        quad(a, e, k, g, paint, 0, 32, c);
        quad(b, f, l, h, paint, 0, 32, c);
        quad(g, h, l, k, 0x1A1A1E, 0, 32, c);
        (void)a;
        /* the stripe down the hood */
        int s0 = vtx(1.15f, -0.2f, 1.39f), s1 = vtx(1.15f, 0.2f, 1.39f), s2 = vtx(2.15f, 0.2f, 1.13f), s3 = vtx(2.15f, -0.2f, 1.13f);
        quad(s0, s1, s2, s3, trim, F_FRONT, 32, c);
    }
    /* fenders over the wheels, bumpers */
    for (int i = 0; i < 4; i++) {
        float x = i < 2 ? WX : -WX, s = (i & 1) ? 1.0f : -1.0f;
        float y0 = s > 0 ? WY - 0.3f : -WY - 0.26f, y1 = s > 0 ? WY + 0.26f : -WY + 0.3f;
        box(x - 0.62f, y0, 1.18f, x + 0.62f, y1, 1.3f, darker(paint, 0.62f), darker(paint, 0.7f), 0);
    }
    box(2.1f, -0.92f, 0.62f, 2.32f, 0.92f, 0.86f, metal, metal, 0);
    box(-2.18f, -0.92f, 0.62f, -1.95f, 0.92f, 0.86f, metal, metal, 0);
    /* lamps */
    uint32_t lamp = ps->lights ? 0xFFF6D0 : 0xD8D4C0;
    int lf = ps->lights ? F_EMIT : 0;
    box(2.13f, -0.8f, 0.97f, 2.18f, -0.52f, 1.08f, lamp, lamp, lf);
    box(2.13f, 0.52f, 0.97f, 2.18f, 0.8f, 1.08f, lamp, lamp, lf);
    box(-1.9f, -0.9f, 1.1f, -1.84f, -0.65f, 1.25f, 0xFF3020, 0xFF3020, F_EMIT);
    box(-1.9f, 0.65f, 1.1f, -1.84f, 0.9f, 1.25f, 0xFF3020, 0xFF3020, F_EMIT);
    /* seats */
    for (int s = -1; s <= 1; s += 2) {
        float y0 = s < 0 ? -0.62f : 0.14f, y1 = s < 0 ? -0.14f : 0.62f;
        box(-0.1f, y0, 0.95f, 0.45f, y1, 1.28f, 0x24262C, 0x30323A, 0);
        box(-0.2f, y0, 1.28f, -0.05f, y1, 1.85f, 0x24262C, 0x30323A, 0);
    }
    /* the windscreen and the cage */
    barv(1.15f, -0.9f, 1.38f, 0.95f, -0.85f, 1.95f, 0.045f, 0.04f, dark, 0);
    barv(1.15f, 0.9f, 1.38f, 0.95f, 0.85f, 1.95f, 0.045f, 0.04f, dark, 0);
    barv(0.95f, -0.85f, 1.95f, 0.95f, 0.85f, 1.95f, 0.04f, 0.04f, dark, 0);
    {
        int a = vtx(1.13f, -0.86f, 1.4f), b = vtx(1.13f, 0.86f, 1.4f), c = vtx(0.96f, 0.82f, 1.93f), d = vtx(0.96f, -0.82f, 1.93f);
        quad(a, b, c, d, 0xA8D8F0, F_DS, 9, NULL);
    }
    for (int s = -1; s <= 1; s += 2) {
        float y = (float)s;
        barv(-0.3f, 0.92f * y, 1.38f, -0.4f, 0.82f * y, 2.25f, 0.05f, 0.05f, dark, 0);
        barv(-0.4f, 0.82f * y, 2.25f, -1.75f, 0.9f * y, 1.38f, 0.045f, 0.045f, dark, 0);
        barv(-0.4f, 0.82f * y, 2.25f, 0.95f, 0.85f * y, 1.95f, 0.04f, 0.04f, dark, 0);
    }
    barv(-0.4f, -0.82f, 2.25f, -0.4f, 0.82f, 2.25f, 0.05f, 0.05f, dark, 0);
    if (ps->lightbar) {
        box(-0.48f, -0.62f, 2.27f, -0.32f, 0.62f, 2.4f, 0x1E1E22, 0x1E1E22, 0);
        for (int k = 0; k < 4; k++) {
            float y = -0.48f + (float)k * 0.32f;
            box(-0.32f, y - 0.1f, 2.29f, -0.29f, y + 0.1f, 2.38f, lamp, lamp, lf);
        }
    }
    /* the antenna and its pennant */
    barv(-1.72f, -0.85f, 1.38f, -1.78f, -0.85f, 3.05f, 0.02f, 0.012f, 0x202024, 0);
    {
        float fl = rvr_sin(ps->t * 9.0f) * 0.12f;
        int a = vtx(-1.78f, -0.85f, 3.05f), b = vtx(-1.78f, -0.85f, 2.75f), c = vtx(-2.35f, -0.85f + fl, 2.92f);
        tri(a, b, c, ps->flag ? ps->flag : 0xFF8A20, F_DS, 32, NULL);
    }
    /* the turret */
    xf_t body = s_xf;
    s_xf = xf_child(&body, -1.15f, 0, 1.38f, ps->aim_yaw, 0);
    prism(8, 0.5f, 0.5f, 0, 0.22f, 0x44464E, 0x3C3E46, 0x4E5058, 0);
    box(-0.4f, -0.38f, 0.22f, 0.38f, 0.38f, 0.62f, 0x5C5E66, 0x666870, 0);
    box(-0.42f, -0.39f, 0.4f, 0.0f, 0.39f, 0.47f, paint, paint, 0);
    s_xf = turret_frame(&body, ps, 0);
    for (int s = -1; s <= 1; s += 2) {
        float y = 0.17f * (float)s;
        barv(-0.1f, y, 0, 1.6f, y, 0, 0.075f, 0.06f, 0x26282C, 0);
        uint32_t gl = ps->glow ? ps->glow : 0x6CF0FF;
        box(1.25f, y - 0.085f, -0.085f, 1.4f, y + 0.085f, 0.085f, gl, gl, F_EMIT);
        if (ps->muzzle > 0.05f)
            blob(1.75f, y, 0, 0.3f * ps->muzzle + 0.1f, 0.2f * ps->muzzle + 0.08f, 0.2f * ps->muzzle + 0.08f, 2, 6, 0, 1,
                 darker(gl, 1.25f) | 0x404040, F_EMIT, 26, 0, 0, 0, 0, 0);
    }
    s_xf = root;
}

void rvm_muzzle(const rm_pose_t *ps, float out[2][3])
{
    xf_t root;
    memset(&root, 0, sizeof root);
    root.ax[0] = root.ay[1] = root.az[2] = 1;
    float lift = (ps->wheel_z[0] + ps->wheel_z[1] + ps->wheel_z[2] + ps->wheel_z[3]) * 0.25f;
    xf_t t = turret_frame(&root, ps, lift);
    for (int s = 0; s < 2; s++) xf_point(&t, 1.65f, s ? 0.17f : -0.17f, 0, out[s]);
}

/* --------------------------------------------------------------------------
 * The creatures
 * -------------------------------------------------------------------------- */

static void build_martian(const rm_pose_t *ps)
{
    xf_t root = s_xf;
    uint32_t suit = 0xC8CED8, suit2 = 0xA8B0BC, skin = 0x62D44A;
    float sw = rvr_sin(ps->gait) * 0.5f * ps->stride;
    float bob = rvr_sin(ps->gait * 2.0f) * 0.03f * ps->stride;
    s_xf = xf_child(&root, 0, 0, bob, 0, 0);
    xf_t body = s_xf;
    for (int s = -1; s <= 1; s += 2) {
        s_xf = xf_child(&body, 0, 0.12f * (float)s, 0.86f, 0, sw * (float)s);
        barv(0, 0, 0, 0, 0, -0.78f, 0.075f, 0.065f, suit, 0);
        box(-0.1f, -0.08f, -0.86f, 0.17f, 0.08f, -0.74f, 0x3A3E48, 0x4A4E58, 0);
    }
    s_xf = body;
    box(-0.15f, -0.22f, 0.84f, 0.15f, 0.22f, 1.34f, suit, suit2, 0);
    box(-0.16f, -0.23f, 0.86f, 0.16f, 0.23f, 0.93f, 0x3A3E48, 0x3A3E48, 0);
    {
        int a = vtx(0.152f, -0.07f, 1.12f), b = vtx(0.152f, 0.07f, 1.12f), c = vtx(0.152f, 0.0f, 1.24f);
        tri(a, b, c, 0xFF3A3A, F_EMIT | F_FRONT | F_DS, 32, NULL);
    }
    /* the left arm swings, the right holds the ray gun out */
    s_xf = xf_child(&body, 0, -0.28f, 1.28f, 0, -sw * 0.7f);
    barv(0, 0, 0, 0, 0, -0.52f, 0.06f, 0.05f, suit, 0);
    blob(0, 0, -0.56f, 0.06f, 0.06f, 0.06f, 2, 5, 0, 1, skin, 0, 32, 0, 0, 0, 0, 0);
    s_xf = xf_child(&body, 0, 0.28f, 1.28f, 0, 1.3f);
    barv(0, 0, 0, 0, 0, -0.5f, 0.06f, 0.05f, suit, 0);
    barv(0.02f, 0, -0.48f, 0.02f, 0, -0.82f, 0.05f, 0.035f, 0x2A2E36, 0);
    box(-0.04f, -0.04f, -0.9f, 0.06f, 0.04f, -0.82f, 0x9AFF5A, 0x9AFF5A, F_EMIT);
    s_xf = body;
    prism(8, 0.17f, 0.2f, 1.32f, 1.4f, 0xE0E6EE, 0xD0D6DE, 0xE0E6EE, 0);
    /* the head, its eyes, its antennae, and the bubble round it */
    blob(0.02f, 0, 1.6f, 0.19f, 0.2f, 0.25f, 4, 8, 0, 1, skin, 0, 32, 0, 0, 0, 0, 0);
    for (int s = -1; s <= 1; s += 2) {
        float y = 0.085f * (float)s;
        int a = vtx(0.2f, y - 0.065f * (float)s, 1.6f), b = vtx(0.2f, y + 0.055f * (float)s, 1.66f);
        int c = vtx(0.185f, y + 0.06f * (float)s, 1.58f), d = vtx(0.19f, y - 0.03f * (float)s, 1.55f);
        quad(a, b, c, d, 0x0C1014, F_FRONT | F_DS, 32, NULL);
        barv(0, 0.07f * (float)s, 1.8f, -0.02f, 0.17f * (float)s, 2.03f, 0.015f, 0.012f, 0x4AA838, 0);
        box(-0.05f, 0.17f * (float)s - 0.03f, 2.02f, 0.01f, 0.17f * (float)s + 0.03f, 2.08f, 0xD8FF6A, 0xD8FF6A, F_EMIT);
    }
    blob(0.02f, 0, 1.64f, 0.33f, 0.33f, 0.35f, 4, 8, 0, 0.8f, 0xD8F4FF, F_DS, 8, 0xD8F4FF, F_DS, 0, 0, 0);
    s_xf = root;
}

static void build_robot(const rm_pose_t *ps)
{
    xf_t root = s_xf;
    uint32_t steel = 0x5E646E, steel2 = 0x737A84, dark = 0x2C3036, plate = 0xE8B820;
    if (ps->var == RM_V_BOSS) steel = 0x6A2A28, steel2 = 0x8A3A34, dark = 0x1E1C20, plate = 0xD8D8D0;
    else if (ps->var == 2) steel = 0x3A3634, steel2 = 0x4A4440, dark = 0x1E1A18, plate = 0xFF7A20;
    int pflag = ps->var == 2 ? F_EMIT : 0;
    float sw = rvr_sin(ps->gait) * 0.45f * ps->stride;
    float bob = fabsf(rvr_sin(ps->gait)) * 0.08f * ps->stride;
    s_xf = xf_child(&root, 0, 0, bob, 0, 0);
    xf_t body = s_xf;
    for (int s = -1; s <= 1; s += 2) {
        float a = sw * (float)s;
        s_xf = xf_child(&body, 0, 0.36f * (float)s, 1.5f, 0, a);
        barv(0, 0, 0, 0, 0, -0.75f, 0.17f, 0.14f, steel, 0);
        xf_t th = s_xf;
        s_xf = xf_child(&th, 0, 0, -0.75f, 0, -(a > 0 ? a : 0) * 1.2f - 0.1f);
        barv(0, 0, 0, 0, 0, -0.68f, 0.13f, 0.11f, dark, 0);
        box(-0.22f, -0.2f, -0.82f, 0.38f, 0.2f, -0.66f, steel2, steel2, 0);
    }
    s_xf = body;
    box(-0.3f, -0.46f, 1.4f, 0.3f, 0.46f, 1.66f, dark, dark, 0);
    box(-0.45f, -0.6f, 1.66f, 0.45f, 0.6f, 2.66f, steel, steel2, 0);
    {
        int a = vtx(0.455f, -0.42f, 2.05f), b = vtx(0.455f, 0.42f, 2.05f), c = vtx(0.455f, 0.42f, 2.5f), d = vtx(0.455f, -0.42f, 2.5f);
        quad(a, b, c, d, plate, F_FRONT | F_DS | pflag, 32, NULL);
        int e = vtx(0.46f, -0.12f, 2.15f), f = vtx(0.46f, 0.12f, 2.15f), g = vtx(0.46f, 0.12f, 2.4f), h = vtx(0.46f, -0.12f, 2.4f);
        float pulse = 0.6f + 0.4f * rvr_sin(ps->t * 5.0f);
        quad(e, f, g, h, darker(0xFF3020, pulse), F_FRONT | F_EMIT | F_DS, 32, NULL);
    }
    for (int s = -1; s <= 1; s += 2) {
        float y = (float)s;
        box(-0.3f, 0.6f * y - (s > 0 ? 0 : 0.32f), 2.38f, 0.3f, 0.6f * y + (s > 0 ? 0.32f : 0), 2.78f, steel2, steel2, 0);
        s_xf = xf_child(&body, 0, 0.78f * y, 2.48f, 0, 0.35f - sw * 0.3f * y);
        barv(0, 0, 0, 0, 0, -0.62f, 0.12f, 0.11f, steel, 0);
        xf_t up = s_xf;
        s_xf = xf_child(&up, 0, 0, -0.62f, 0, 1.15f);
        barv(0, 0, 0.05f, 0, 0, -0.95f, 0.19f, 0.17f, dark, 0);
        box(-0.1f, -0.1f, -1.04f, 0.1f, 0.1f, -0.94f, 0xFF4A2A, 0xFF4A2A, F_EMIT);
        if (ps->muzzle > 0.05f)
            blob(0, 0, -1.25f, 0.25f * ps->muzzle + 0.1f, 0.25f * ps->muzzle + 0.1f, 0.3f * ps->muzzle + 0.1f, 2, 6, 0, 1,
                 0xFFC860, F_EMIT, 26, 0, 0, 0, 0, 0);
    }
    s_xf = body;
    box(-0.25f, -0.3f, 2.68f, 0.3f, 0.3f, 3.08f, 0x70767E, 0x80868E, 0);
    {
        int a = vtx(0.305f, -0.24f, 2.84f), b = vtx(0.305f, 0.24f, 2.84f), c = vtx(0.305f, 0.24f, 2.95f), d = vtx(0.305f, -0.24f, 2.95f);
        quad(a, b, c, d, 0xFF2A1A, F_FRONT | F_EMIT | F_DS, 32, NULL);
    }
    if (ps->var == RM_V_BOSS) {
        /* the titan: a box of missiles on each shoulder */
        for (int s = -1; s <= 1; s += 2) {
            float y = 0.75f * (float)s;
            box(-0.4f, y - 0.32f, 2.78f, 0.35f, y + 0.32f, 3.25f, dark, steel2, 0);
            for (int k = 0; k < 4; k++)
                box(0.35f, y - 0.22f + (float)(k & 1) * 0.3f, 2.86f + (float)(k >> 1) * 0.2f, 0.4f,
                    y - 0.1f + (float)(k & 1) * 0.3f, 2.98f + (float)(k >> 1) * 0.2f, 0xFF4020, 0xFF4020, F_EMIT);
        }
    }
    barv(-0.1f, 0.18f, 3.08f, -0.12f, 0.2f, 3.55f, 0.025f, 0.015f, dark, 0);
    bool blink = rvr_sin(ps->t * 3.0f) > 0.3f;
    box(-0.16f, 0.16f, 3.53f, -0.08f, 0.24f, 3.61f, blink ? 0xFF6040 : 0x502018, blink ? 0xFF6040 : 0x502018, blink ? F_EMIT : 0);
    s_xf = root;
}

static void build_spider(const rm_pose_t *ps)
{
    xf_t root = s_xf;
    uint32_t chit = 0x2E2236, chit2 = 0x241A2A, glow = 0x56F07A, belly = 0x3C2648;
    if (ps->var == RM_V_BOSS) chit = 0x3A1E40, chit2 = 0x2A1430, glow = 0xFFC040, belly = 0x5A2470;
    float bob = rvr_sin(ps->gait * 2.0f) * 0.07f * ps->stride;
    float z = 1.3f + bob;
    blob(0.7f, 0, z, 0.75f, 0.62f, 0.45f, 4, 8, 0, 1, chit, 0, 32, 0, 0, 0, 0, 0);
    blob(-0.95f, 0, z + 0.25f, 1.25f, 1.0f, 0.85f, 6, 10, 0, 1, belly, 0, 32, glow, F_EMIT, 0x0A, 0, 0);
    if (ps->var == RM_V_BOSS) {
        /* the queen's crown */
        for (int k = 0; k < 5; k++) {
            float y = -0.36f + (float)k * 0.18f;
            barv(0.5f, y, z + 0.35f, 0.35f, y * 1.3f, z + 0.95f + (k == 2 ? 0.3f : 0), 0.06f, 0.015f, 0xF050E0, F_EMIT);
        }
    }
    /* the eyes, the fangs */
    for (int s = -1; s <= 1; s += 2) {
        float y = (float)s;
        box(1.36f, 0.1f * y - 0.05f, z + 0.18f, 1.42f, 0.1f * y + 0.05f, z + 0.28f, 0xFF3A2A, 0xFF3A2A, F_EMIT);
        box(1.3f, 0.26f * y - 0.04f, z + 0.1f, 1.36f, 0.26f * y + 0.04f, z + 0.18f, 0xFF5A2A, 0xFF5A2A, F_EMIT);
        box(1.22f, 0.36f * y - 0.03f, z + 0.2f, 1.27f, 0.36f * y + 0.03f, z + 0.26f, 0xFF5A2A, 0xFF5A2A, F_EMIT);
        barv(1.3f, 0.15f * y, z - 0.15f, 1.55f, 0.08f * y, z - 0.55f, 0.06f, 0.02f, 0xD8CCB0, 0);
    }
    /* the legs: four a side, fanned from forward to back, in two sets that step in turn */
    static const float TH[4] = { 0.65f, 1.25f, 1.85f, 2.45f };
    for (int s = -1; s <= 1; s += 2) {
        for (int k = 0; k < 4; k++) {
            float ph = ps->gait + ((k & 1) ? 3.14159f : 0) + (s > 0 ? 3.14159f : 0);
            float th = TH[k] + rvr_sin(ph) * 0.22f * ps->stride;
            float lift = rvr_cos(ph);
            lift = lift > 0 ? lift * 0.45f * ps->stride : 0;
            float dx = rvr_cos(th), dy = rvr_sin(th) * (float)s;
            float hx = 0.95f - (float)k * 0.3f, hy = 0.42f * (float)s;
            float kx = hx + dx * 1.35f, ky = hy + dy * 1.35f, kz = z + 1.0f + lift;
            float fx = hx + dx * 3.0f, fy = hy + dy * 3.0f, fz = 0.03f + lift * 0.5f;
            barv(hx, hy, z, kx, ky, kz, 0.12f, 0.09f, chit2, 0);
            barv(kx, ky, kz, fx, fy, fz, 0.09f, 0.03f, chit, 0);
        }
    }
    s_xf = root;
}

static void build_saucer(const rm_pose_t *ps)
{
    xf_t root = s_xf;
    float hz = 3.2f + rvr_sin(ps->t * 1.6f) * 0.35f;
    s_xf = xf_child(&root, 0, 0, hz, ps->t * 0.7f, 0);
    prism(12, 2.7f, 0.95f, 0, 0.5f, 0xC0C8D4, 0xA8B0BE, 0xB0B8C4, 0);
    prism(12, 2.7f, 1.05f, 0, -0.42f, 0x5E6674, 0x6A7280, 0x404650, 0);
    if (ps->var != RM_V_SMALL) {
        blob(0, 0, 0.5f, 0.15f, 0.15f, 0.2f, 2, 6, 0, 1, 0x62D44A, 0, 32, 0, 0, 0, 0, 0);
        blob(0, 0, 0.5f, 0.95f, 0.95f, 0.62f, 3, 10, 0, 0.5f, 0xB8F0FF, F_DS, 10, 0xB8F0FF, F_DS, 0, 0, 0);
    } else {
        blob(0, 0, 0.5f, 0.7f, 0.7f, 0.4f, 2, 8, 0, 0.5f, 0x3A3E48, 0, 32, 0x3A3E48, 0, 0, 0, 0);
    }
    for (int i = 0; i < 10; i++) {
        float a = (float)i * 0.6283f;
        float x = rvr_cos(a) * 2.45f, y = rvr_sin(a) * 2.45f;
        bool on = ((int)(ps->t * 6.0f) + i) % 3 == 0;
        uint32_t c = ps->var == RM_V_SMALL ? (on ? 0xFF6040 : 0x802010) : on ? 0xFFF060 : 0x50F0FF;
        box(x - 0.1f, y - 0.1f, 0.0f, x + 0.1f, y + 0.1f, 0.12f, c, c, F_EMIT);
    }
    if (ps->var == RM_V_BOSS) {
        /* the mothership: a glowing belly and a second ring of lights */
        prism(12, 1.0f, 0.6f, -0.42f, -0.6f, 0x60FF90, 0x40E070, 0x80FFB0, F_EMIT);
        for (int i = 0; i < 12; i++) {
            float a = (float)i * 0.5236f + ps->t;
            float x = rvr_cos(a) * 1.7f, y = rvr_sin(a) * 1.7f;
            box(x - 0.08f, y - 0.08f, -0.3f, x + 0.08f, y + 0.08f, -0.2f, 0xFF60E0, 0xFF60E0, F_EMIT);
        }
    }
    s_xf = root;
}

/* --------------------------------------------------------------------------
 * The missions' things
 * -------------------------------------------------------------------------- */

static void build_truck(const rm_pose_t *ps)
{
    xf_t root = s_xf;
    uint32_t white = 0xE4E4DC, stripe = 0xE87A30, dark = 0x2A2C32;
    for (int i = 0; i < 6; i++) {
        float x = (float)(1 - i / 2) * 1.9f, y = (i & 1) ? 1.25f : -1.25f;
        s_xf = xf_child(&root, x, y, 0.6f, 0, -ps->roll);
        wheel(0.6f, 0.24f, (i & 1) ? 1 : -1, 0x9A9EA8);
    }
    s_xf = root;
    box(-2.9f, -1.0f, 0.55f, 2.9f, 1.0f, 1.05f, dark, dark, 0);
    /* the cab, its windows */
    box(1.6f, -1.1f, 1.0f, 2.95f, 1.1f, 2.5f, white, white, 0);
    {
        int a = vtx(2.96f, -0.9f, 1.75f), b = vtx(2.96f, 0.9f, 1.75f), cc = vtx(2.96f, 0.85f, 2.35f), d = vtx(2.96f, -0.85f, 2.35f);
        quad(a, b, cc, d, 0x8AB8D8, F_FRONT | F_DS, 32, NULL);
    }
    /* the cargo */
    box(-2.85f, -1.15f, 1.05f, 1.45f, 1.15f, 2.9f, white, 0xD0D0C8, 0);
    box(-2.86f, -1.16f, 1.6f, 1.46f, 1.16f, 1.9f, stripe, stripe, 0);
    bool on = rvr_sin(ps->t * 8.0f) > 0;
    box(2.0f, -0.25f, 2.5f, 2.4f, 0.25f, 2.75f, on ? 0xFFB020 : 0x6A4010, on ? 0xFFB020 : 0x6A4010, on ? F_EMIT : 0);
    box(2.9f, -0.9f, 1.15f, 2.98f, -0.6f, 1.35f, 0xFFF4D0, 0xFFF4D0, F_EMIT);
    box(2.9f, 0.6f, 1.15f, 2.98f, 0.9f, 1.35f, 0xFFF4D0, 0xFFF4D0, F_EMIT);
}

static void build_antenna(const rm_pose_t *ps)
{
    xf_t root = s_xf;
    uint32_t white = 0xDCDCE0, grey = 0x6A6E78;
    box(-1.8f, -1.8f, 0, 1.8f, 1.8f, 0.45f, grey, 0x7A7E88, 0);
    for (int k = 0; k < 3; k++) {
        float a = (float)k * 2.094f;
        barv(rvr_cos(a) * 1.5f, rvr_sin(a) * 1.5f, 0.45f, 0, 0, 6.0f, 0.1f, 0.07f, white, 0);
    }
    barv(0, 0, 5.5f, 0, 0, 8.6f, 0.14f, 0.1f, white, 0);
    box(0.9f, -0.5f, 0.45f, 1.5f, 0.5f, 1.4f, 0x3A3E48, 0x4A4E58, 0);
    {
        int a = vtx(1.51f, -0.35f, 0.8f), b = vtx(1.51f, 0.35f, 0.8f), cc = vtx(1.51f, 0.35f, 1.25f), d = vtx(1.51f, -0.35f, 1.25f);
        quad(a, b, cc, d, 0x60E0FF, F_EMIT | F_FRONT | F_DS, 32, NULL);
    }
    /* the dish, turning slowly */
    s_xf = xf_child(&root, 0, 0, 8.6f, ps->t * 0.3f, -0.7f);
    blob(0, 0, 0.9f, 2.2f, 2.2f, 0.9f, 3, 10, 0.5f, 1.0f, white, F_DS, 32, white, F_DS, 0, 0, 0);
    barv(0, 0, 0, 0, 0, 1.8f, 0.05f, 0.03f, grey, 0);
    s_xf = root;
    bool on = rvr_sin(ps->t * 4.0f) > 0.2f;
    box(-0.15f, -0.15f, 8.6f, 0.15f, 0.15f, 8.9f, on ? 0xFF3020 : 0x501810, on ? 0xFF3020 : 0x501810, on ? F_EMIT : 0);
}

static void build_astronaut(const rm_pose_t *ps)
{
    xf_t root = s_xf;
    uint32_t suit = 0xF0F0EA, suit2 = 0xD0D0CA;
    for (int s = -1; s <= 1; s += 2) {
        s_xf = xf_child(&root, 0, 0.13f * (float)s, 0.86f, 0, 0);
        barv(0, 0, 0, 0, 0, -0.78f, 0.09f, 0.08f, suit, 0);
        box(-0.1f, -0.09f, -0.86f, 0.17f, 0.09f, -0.74f, 0x5A5E68, 0x6A6E78, 0);
    }
    s_xf = root;
    box(-0.17f, -0.25f, 0.84f, 0.17f, 0.25f, 1.38f, suit, suit2, 0);
    box(-0.42f, -0.2f, 0.95f, -0.17f, 0.2f, 1.42f, 0xC8C8C0, 0xD8D8D0, 0);
    box(0.17f, -0.1f, 1.05f, 0.19f, 0.1f, 1.2f, 0xFF7A20, 0xFF7A20, F_EMIT | F_FRONT);
    /* one arm waves for help */
    float wave = 2.6f + rvr_sin(ps->t * 6.0f) * 0.45f;
    s_xf = xf_child(&root, 0, 0.3f, 1.3f, 0, 0);
    s_xf = xf_child(&s_xf, 0, 0, 0, 1.57f, 0);
    s_xf = xf_child(&s_xf, 0, 0, 0, 0, wave);
    barv(0, 0, 0, 0, 0, -0.55f, 0.07f, 0.06f, suit, 0);
    s_xf = xf_child(&root, 0, -0.3f, 1.3f, 0, 0.1f);
    barv(0, 0, 0, 0, 0, -0.55f, 0.07f, 0.06f, suit, 0);
    s_xf = root;
    blob(0.02f, 0, 1.62f, 0.24f, 0.24f, 0.25f, 3, 8, 0, 1, suit, 0, 32, 0, 0, 0, 0, 0);
    {
        int a = vtx(0.235f, -0.14f, 1.55f), b = vtx(0.235f, 0.14f, 1.55f), c = vtx(0.21f, 0.12f, 1.72f), d = vtx(0.21f, -0.12f, 1.72f);
        quad(a, b, c, d, 0xE8A030, F_FRONT | F_DS, 32, NULL);
    }
}

static void build_pickup(const rm_pose_t *ps)
{
    xf_t root = s_xf;
    float bob = 1.0f + rvr_sin(ps->t * 2.5f) * 0.2f;
    s_xf = xf_child(&root, 0, 0, bob, ps->t * 2.0f, 0);
    if (ps->var == 1) {
        /* a repair box: white, a green cross on its sides */
        box(-0.4f, -0.4f, -0.4f, 0.4f, 0.4f, 0.4f, 0xE8E8E0, 0xE8E8E0, 0);
        for (int s = -1; s <= 1; s += 2) {
            float x = 0.405f * (float)s;
            int a = vtx(x, -0.08f, -0.28f), b = vtx(x, 0.08f, -0.28f), c = vtx(x, 0.08f, 0.28f), d = vtx(x, -0.08f, 0.28f);
            quad(a, b, c, d, 0x40E060, F_EMIT | F_FRONT | F_DS, 32, NULL);
            a = vtx(x, -0.28f, -0.08f), b = vtx(x, 0.28f, -0.08f), c = vtx(x, 0.28f, 0.08f), d = vtx(x, -0.28f, 0.08f);
            quad(a, b, c, d, 0x40E060, F_EMIT | F_FRONT | F_DS, 32, NULL);
        }
    } else {
        /* a crystal: two points */
        prism(4, 0.35f, 0, 0, 0.65f, 0x80F0FF, 0x50C8F0, 0x80F0FF, F_EMIT);
        prism(4, 0.35f, 0, 0, -0.5f, 0x60D8F8, 0x40A8E0, 0x60D8F8, F_EMIT);
    }
    s_xf = root;
}

static void build_lander(const rm_pose_t *ps)
{
    uint32_t white = 0xE8E8E2, grey = 0x8A8E98, stripe = 0xE87A30;
    for (int k = 0; k < 4; k++) {
        float a = (float)k * 1.5708f + 0.785f;
        float cx = rvr_cos(a), sy = rvr_sin(a);
        barv(cx * 1.6f, sy * 1.6f, 2.0f, cx * 3.0f, sy * 3.0f, 0.15f, 0.1f, 0.08f, grey, 0);
        box(cx * 3.0f - 0.35f, sy * 3.0f - 0.35f, 0, cx * 3.0f + 0.35f, sy * 3.0f + 0.35f, 0.15f, grey, grey, 0);
    }
    prism(8, 1.4f, 2.2f, 1.2f, 2.2f, 0x4A4E58, 0x3E424C, 0x4A4E58, 0);
    prism(8, 2.2f, 2.0f, 2.2f, 4.6f, white, 0xD8D8D2, white, 0);
    prism(8, 2.05f, 2.05f, 3.2f, 3.6f, stripe, darker(stripe, 0.85f), stripe, 0);
    prism(8, 2.0f, 0, 4.6f, 8.0f, white, 0xD8D8D2, white, 0);
    for (int k = 0; k < 4; k++) {
        float a = (float)k * 1.5708f;
        float x = rvr_cos(a) * 2.12f, y = rvr_sin(a) * 2.12f;
        box(x - 0.2f, y - 0.2f, 4.0f, x + 0.2f, y + 0.2f, 4.35f, 0xFFE8A0, 0xFFE8A0, F_EMIT);
    }
    bool on = rvr_sin(ps->t * 3.0f) > 0;
    box(-0.15f, -0.15f, 7.95f, 0.15f, 0.15f, 8.3f, on ? 0x40FF60 : 0x184020, on ? 0x40FF60 : 0x184020, on ? F_EMIT : 0);
}

/* The worm: a chain of rings in an arch out of the ground, as far out as
 * emerge says, its mouth at the front */
static void build_worm(const rm_pose_t *ps)
{
    bool lava = ps->var == 1;
    uint32_t skin = lava ? 0x2A2220 : 0x9A7A58, ring = lava ? 0xFF7020 : 0x6A5040;
    int ringf = lava ? F_EMIT : 0;
    const int NS = 9;
    float e = ps->emerge;
    for (int i = NS - 1; i >= 0; i--) {
        float s = (float)i / (float)(NS - 1);
        float x = 7.0f - s * 16.0f;
        float z = -3.5f + e * 11.0f * rvr_sin(3.14159f * (0.12f + 0.8f * s));
        float y = 0.7f * rvr_sin(ps->t * 2.2f + s * 5.0f);
        if (z < -2.0f) continue;
        float r = i == 0 ? 1.9f : 1.7f - s * 0.6f;
        bool band = i & 1;
        blob(x, y, z, r, r, r, 3, 7, 0, 1, band ? ring : skin, band ? ringf : 0, 32, skin, 0, 0, 0, 0);
    }
    float hz = -3.5f + e * 11.0f * rvr_sin(3.14159f * 0.12f);
    if (hz > -1.5f) {
        /* the mouth: a dark disc and a ring of teeth, open to the front */
        xf_t root = s_xf;
        s_xf = xf_child(&root, 8.6f, 0.7f * rvr_sin(ps->t * 2.2f), hz, 0, -1.2f);
        prism(8, 1.5f, 1.5f, 0, 0.12f, lava ? 0xFFA040 : 0x3A1E18, lava ? 0xFF8030 : 0x2A1410, 0x1A0A08, lava ? F_EMIT : 0);
        for (int k = 0; k < 8; k++) {
            float a = (float)k * 0.785f;
            barv(rvr_cos(a) * 1.4f, rvr_sin(a) * 1.4f, 0.1f, rvr_cos(a) * 0.9f, rvr_sin(a) * 0.9f, 0.9f, 0.14f, 0.02f,
                 0xE8E0C8, 0);
        }
        s_xf = root;
    }
}

/* --------------------------------------------------------------------------
 * The props
 * -------------------------------------------------------------------------- */

static const uint32_t CAP[4] = { 0xA050F0, 0x30D8C0, 0xF08A30, 0xF050B0 };

static void build_mushroom(const rm_pose_t *ps, int lod)
{
    float H = ps->size;
    uint32_t cap = CAP[ps->var & 3];
    if (lod >= 2) {
        /* far: a stem and a cone of a cap */
        prism(4, 0.1f * H, 0.065f * H, 0, 0.9f * H, 0xD8CCB8, 0xC8BCA8, 0xD8CCB8, 0);
        prism(6, 0.44f * H, 0, 0.86f * H, 1.1f * H, darker(cap, 0.85f), darker(cap, 0.75f), darker(cap, 0.55f), F_EMIT);
        return;
    }
    prism(lod ? 5 : 6, 0.1f * H, 0.065f * H, 0, 0.9f * H, 0xD8CCB8, 0xC8BCA8, 0xD8CCB8, 0);
    blob(0, 0, 0.88f * H, 0.44f * H, 0.44f * H, 0.24f * H, lod ? 2 : 3, lod ? 7 : 10, 0, 0.5f, darker(cap, 0.85f), F_EMIT,
         32, darker(cap, 0.55f), F_EMIT, 0, 0, 0);
    if (!lod) {
        /* glowing spots on the cap */
        for (int k = 0; k < 4; k++) {
            float a = (float)k * 1.57f + (float)ps->var;
            float x = rvr_cos(a) * 0.22f * H, y = rvr_sin(a) * 0.22f * H, zz = 0.88f * H + 0.2f * H;
            box(x - 0.04f * H, y - 0.04f * H, zz - 0.02f * H, x + 0.04f * H, y + 0.04f * H, zz + 0.012f * H, 0xFFF4E0,
                0xFFF4E0, F_EMIT);
        }
    }
}

static void build_crystal(const rm_pose_t *ps, int lod)
{
    xf_t root = s_xf;
    float S = ps->size;
    uint32_t col = (ps->var & 1) ? 0xB4A4FF : 0x8ED8FF, alt = (ps->var & 1) ? 0x9484E8 : 0x6CB8F0;
    if (ps->var >= 4) {
        /* Prisma's: pink, mint, gold, lilac */
        static const uint32_t PC[4] = { 0xFFB4E0, 0xA8F4D8, 0xFFE0A0, 0xD0B8FF };
        col = PC[ps->var & 3];
        alt = darker(col, 0.8f);
    }
    int n = lod >= 2 ? 1 : lod ? 2 : 3 + (ps->var & 1) + ((ps->var >> 1) & 1);
    for (int k = 0; k < n; k++) {
        float a = (float)k * 2.4f + (float)ps->var;
        float lean = 0.25f + 0.18f * (float)(k & 1);
        float len = S * (k == 0 ? 1.0f : 0.55f + 0.12f * (float)k);
        float r = S * (k == 0 ? 0.17f : 0.11f);
        s_xf = xf_child(&root, rvr_cos(a) * 0.15f * S * (float)(k > 0), rvr_sin(a) * 0.15f * S * (float)(k > 0), -0.2f, a,
                        k == 0 ? 0.0f : -lean);
        /* turn the leaning axis up: the child's z leans away from the middle */
        prism(6, r, r * 0.9f, 0, len * 0.78f, col, alt, col, 0);
        prism(6, r * 0.9f, 0, len * 0.78f, len, col, alt, col, 0);
    }
    s_xf = root;
}

static void build_spire(const rm_pose_t *ps)
{
    float H = ps->size;
    if (ps->var == 1 || ps->var == 3) {
        /* ice (or Prisma's glass): one tapering blade */
        uint32_t c1 = ps->var == 1 ? 0xB8E0FF : 0xF0E0FF, c2 = ps->var == 1 ? 0xC8E8FF : 0xFFF0FA;
        prism(5, 0.16f * H, 0.07f * H, 0, 0.7f * H, c1, darker(c1, 0.85f), c1, 0);
        prism(5, 0.07f * H, 0, 0.7f * H, H, c2, darker(c2, 0.85f), c2, 0);
        return;
    }
    if (ps->var == 2) {
        /* Brasa's: a black column, glowing at its cracks */
        prism(6, 0.2f * H, 0.12f * H, 0, 0.8f * H, 0x2A2422, 0x3A302C, 0x2A2422, 0);
        prism(6, 0.12f * H, 0.05f * H, 0.8f * H, H, 0xFF6A20, 0xD04A10, 0xFFA040, F_EMIT);
        return;
    }
    /* a rock pillar of layers, a wider stone on its top */
    static const uint32_t LAY[3] = { 0xA0503A, 0xC47A4E, 0x8E4430 };
    float r0 = 0.2f * H;
    for (int k = 0; k < 3; k++) {
        float z0 = (float)k * 0.28f * H, z1 = z0 + 0.28f * H;
        float ra = r0 * (1.0f - 0.16f * (float)k), rb = r0 * (0.86f - 0.16f * (float)k);
        prism(6, ra, rb, z0, z1, LAY[k], darker(LAY[k], 0.88f), LAY[k], 0);
    }
    prism(6, 0.12f * H, 0.22f * H, 0.84f * H, 0.94f * H, 0x7A3A2A, 0x6A3226, 0x9A5A40, 0);
    prism(6, 0.22f * H, 0.17f * H, 0.94f * H, H, 0x6A3226, 0x5A2A20, 0x9A5A40, 0);
}

static void build_boulder(const rm_pose_t *ps, int lod)
{
    float S = ps->size;
    blob(0, 0, 0.3f * S, 0.6f * S, 0.48f * S, 0.48f * S, lod ? 2 : 3, lod ? 5 : 6, 0, 1, ps->var >= 4 ? 0x2A2624 : 0x5A3428, 0, 32, 0, 0, 0, 0.35f,
         (uint32_t)ps->var * 977u + 13u);
}

/* --------------------------------------------------------------------------
 * Into the list
 * -------------------------------------------------------------------------- */

bool rvm_list_alloc(rm_list_t *l)
{
    l->t = (rm_tri_t *)rv_malloc(sizeof(rm_tri_t) * RM_LIST_MAX);
    l->ord = (uint16_t *)rv_malloc(sizeof(uint16_t) * RM_LIST_MAX);
    l->n = 0;
    if (!l->t || !l->ord) {
        rvm_list_free(l);
        return false;
    }
    return true;
}

void rvm_list_free(rm_list_t *l)
{
    rv_free(l->t);
    rv_free(l->ord);
    l->t = NULL;
    l->ord = NULL;
    l->n = 0;
}

void rvm_begin(rm_list_t *l)
{
    l->n = 0;
    l->objects = 0;
}

void rvm_fog(uint32_t fog_rgb, float near, float far)
{
    s_fog = rvr_565(fog_rgb);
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

static inline uint16_t shade(uint32_t rgb, float k, uint32_t amb, float ka)
{
    float r = (float)((rgb >> 16) & 255) * k + (float)((amb >> 16) & 255) * ka;
    float g = (float)((rgb >> 8) & 255) * k + (float)((amb >> 8) & 255) * ka;
    float b = (float)(rgb & 255) * k + (float)(amb & 255) * ka;
    int R = (int)r, G = (int)g, B = (int)b;
    R = R > 255 ? 255 : R < 0 ? 0 : R;
    G = G > 255 ? 255 : G < 0 ? 0 : G;
    B = B > 255 ? 255 : B < 0 ? 0 : B;
    return (uint16_t)(((R & 0xF8) << 8) | ((G & 0xFC) << 3) | (B >> 3));
}

typedef struct {
    float lat, dz, d;
} cv_t;

static void add_tri(rm_list_t *l, const float *x, const float *y, float depth, uint16_t col, int alpha, int occ)
{
    if (l->n >= RM_LIST_MAX) return;
    rm_tri_t *t = &l->t[l->n++];
    for (int i = 0; i < 3; i++) {
        t->x[i] = x[i];
        t->y[i] = y[i];
    }
    t->depth = depth;
    t->col = col;
    t->alpha = (uint8_t)alpha;
    t->occ = (int8_t)occ;
    float ya = y[0] < y[1] ? y[0] : y[1], yb = y[0] > y[1] ? y[0] : y[1];
    ya = ya < y[2] ? ya : y[2];
    yb = yb > y[2] ? yb : y[2];
    t->ya = (int16_t)(ya < -1000 ? -1000 : ya > 4000 ? 4000 : ceilf(ya - 0.5f));
    t->yb = (int16_t)(yb < -1000 ? -1000 : yb > 4000 ? 4000 : ceilf(yb - 0.5f));
}

/* A triangle in the eye's space: cut at the near plane, projected, kept */
static void emit(rm_list_t *l, const rv_proj_t *p, const cv_t *a, const cv_t *b, const cv_t *c, float depth,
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
    /* off the frame altogether */
    float xa = sx[0], xb = sx[0], ya = sy[0], yb = sy[0];
    for (int i = 1; i < n; i++) {
        xa = sx[i] < xa ? sx[i] : xa;
        xb = sx[i] > xb ? sx[i] : xb;
        ya = sy[i] < ya ? sy[i] : ya;
        yb = sy[i] > yb ? sy[i] : yb;
    }
    if (xb < 0 || xa > (float)p->W || yb < 0 || ya > (float)p->H) return;
    int occ = rvr_occ_slice(dmin);
    float x1[3] = { sx[0], sx[1], sx[2] }, y1[3] = { sy[0], sy[1], sy[2] };
    add_tri(l, x1, y1, depth, col, alpha, occ);
    if (n == 4) {
        float x2[3] = { sx[0], sx[2], sx[3] }, y2[3] = { sy[0], sy[2], sy[3] };
        add_tri(l, x2, y2, depth, col, alpha, occ);
    }
}

static float reach_of(const rm_pose_t *ps)
{
    switch (ps->kind) {
    case RM_ROVER: return 3.5f;
    case RM_SPIDER: return 4.5f;
    case RM_SAUCER: return 6.0f;
    case RM_MARTIAN: return 2.5f;
    case RM_ROBOT: return 4.0f;
    case RM_TRUCK: return 4.0f;
    case RM_ANTENNA: return 9.0f;
    case RM_ASTRONAUT: return 2.0f;
    case RM_PICKUP: return 1.5f;
    case RM_LANDER: return 8.0f;
    case RM_WORM: return 12.0f;
    default: return ps->size * 1.2f + 2.0f;
    }
}

float rvm_height(int kind)
{
    switch (kind) {
    case RM_MARTIAN: return 1.6f;
    case RM_ROBOT: return 2.4f;
    case RM_SPIDER: return 1.5f;
    case RM_SAUCER: return 3.3f;
    case RM_WORM: return 6.0f;
    case RM_TRUCK: return 1.8f;
    case RM_ANTENNA: return 4.0f;
    default: return 1.2f;
    }
}

/* --------------------------------------------------------------------------
 * The props' meshes, built once
 * -------------------------------------------------------------------------- */

/* A prop never moves, so its mesh is built once for each kind, variant and
 * level of detail, at height 1, and kept; placing it scales it by its
 * height. On the board building them each frame was most of the
 * triangles' 19 ms. */
#define CACHE_VAR 8
#define CACHE_LOD 3
#define CACHE_N   ((RM_BOULDER - RM_MUSHROOM + 1) * CACHE_VAR * CACHE_LOD)

typedef struct {
    const float (*v)[3];
    const mtri_t *t;
    int nv, nt;
} mview_t;

typedef struct {
    float  (*v)[3];
    mtri_t *t;
    int     nv, nt;
    bool    ok;
} centry_t;

static centry_t s_cache[CACHE_N];

void rvm_cache_free(void)
{
    for (int i = 0; i < CACHE_N; i++) {
        rv_free(s_cache[i].v);
        rv_free(s_cache[i].t);
    }
    memset(s_cache, 0, sizeof s_cache);
}

static void build_prop(const rm_pose_t *ps, int lod)
{
    switch (ps->kind) {
    case RM_MUSHROOM: build_mushroom(ps, lod); break;
    case RM_CRYSTAL: build_crystal(ps, lod); break;
    case RM_SPIRE: build_spire(ps); break;
    default: build_boulder(ps, lod); break;
    }
}

static mview_t prop_mesh(const rm_pose_t *ps, int lod)
{
    mview_t m;
    int k = ((ps->kind - RM_MUSHROOM) * CACHE_VAR + (ps->var & (CACHE_VAR - 1))) * CACHE_LOD + lod;
    centry_t *e = &s_cache[k];
    if (!e->ok) {
        rm_pose_t q = *ps;
        q.size = 1.0f;
        q.t = 0;
        s_m.nv = s_m.nt = 0;
        xf_root();
        build_prop(&q, lod);
        e->v = (float (*)[3])rv_malloc(sizeof(float) * 3 * (size_t)s_m.nv);
        e->t = (mtri_t *)rv_malloc(sizeof(mtri_t) * (size_t)s_m.nt);
        if (e->v && e->t) {
            memcpy(e->v, s_m.v, sizeof(float) * 3 * (size_t)s_m.nv);
            memcpy(e->t, s_m.t, sizeof(mtri_t) * (size_t)s_m.nt);
            e->nv = s_m.nv;
            e->nt = s_m.nt;
            e->ok = true;
        } else {
            /* no memory: this one is built each time, from s_m */
            rv_free(e->v);
            rv_free(e->t);
            e->v = NULL;
            e->t = NULL;
            m.v = (const float (*)[3])s_m.v;
            m.t = s_m.t;
            m.nv = s_m.nv;
            m.nt = s_m.nt;
            return m;
        }
    }
    m.v = (const float (*)[3])e->v;
    m.t = e->t;
    m.nv = e->nv;
    m.nt = e->nt;
    return m;
}

bool rvm_add(rm_list_t *l, const rm_pose_t *ps, const rv_proj_t *p, const float sun[3], uint32_t amb_rgb, bool night)
{
    float ex = rvw_d(ps->p[0] - p->cx), ey = rvw_d(ps->p[1] - p->cy);
    float depth = ex * p->fx + ey * p->fy;
    bool prop = ps->kind >= RM_MUSHROOM && ps->kind <= RM_BOULDER;
    float sc = prop ? ps->size : ps->scale > 0 ? ps->scale : 1.0f;
    float reach = prop ? reach_of(ps) : reach_of(ps) * sc;
    if (depth < -reach) return false;
    float lat = ex * p->rx + ey * p->ry;
    if (fabsf(lat) > depth * (float)p->W / p->f * 0.5f * 1.05f + reach) return false;
    mview_t m;
    if (prop) {
        int lod = depth > 150.0f ? 2 : depth > 70.0f ? 1 : 0;
        m = prop_mesh(ps, lod);
    } else {
        s_m.nv = s_m.nt = 0;
        xf_root();
        switch (ps->kind) {
        case RM_ROVER: build_rover(ps); break;
        case RM_MARTIAN: build_martian(ps); break;
        case RM_ROBOT: build_robot(ps); break;
        case RM_SPIDER: build_spider(ps); break;
        case RM_SAUCER: build_saucer(ps); break;
        case RM_TRUCK: build_truck(ps); break;
        case RM_ANTENNA: build_antenna(ps); break;
        case RM_ASTRONAUT: build_astronaut(ps); break;
        case RM_PICKUP: build_pickup(ps); break;
        case RM_LANDER: build_lander(ps); break;
        case RM_WORM: build_worm(ps); break;
        default: return false;
        }
        m.v = (const float (*)[3])s_m.v;
        m.t = s_m.t;
        m.nv = s_m.nv;
        m.nt = s_m.nt;
    }
    l->objects++;
    /* each vertex once: into the eye's space, and onto the frame when it is
     * in front of the near plane (a triangle only reads its three) */
    static cv_t cv[MAXV];
    static float wv[MAXV][3], sx[MAXV], sy[MAXV];
    float eye[3] = { p->cx, p->cy, p->cz };
    float fx[3], rx[3], ux[3];
    for (int k = 0; k < 3; k++) {
        fx[k] = ps->f[k] * sc;
        rx[k] = ps->r[k] * sc;
        ux[k] = ps->u[k] * sc;
    }
    float bx = rvw_d(ps->p[0] - eye[0]), by = rvw_d(ps->p[1] - eye[1]), bz = ps->p[2] - eye[2];
    for (int i = 0; i < m.nv; i++) {
        const float *v = m.v[i];
        float dx = bx + fx[0] * v[0] + rx[0] * v[1] + ux[0] * v[2];
        float dy = by + fx[1] * v[0] + rx[1] * v[1] + ux[1] * v[2];
        float dz = bz + fx[2] * v[0] + rx[2] * v[1] + ux[2] * v[2];
        float d = dx * p->fx + dy * p->fy;
        cv[i].d = d;
        cv[i].lat = dx * p->rx + dy * p->ry;
        cv[i].dz = dz;
        wv[i][0] = dx;
        wv[i][1] = dy;
        wv[i][2] = dz;
        if (d >= NEAR) {
            float id = p->f / d;
            sx[i] = p->cxo + cv[i].lat * id;
            sy[i] = p->hor - dz * id;
        }
    }
    float ka = night ? 0.10f : 0.18f;
    float Wf = (float)p->W, Hf = (float)p->H;
    for (int i = 0; i < m.nt; i++) {
        const mtri_t *t = &m.t[i];
        const cv_t *a = &cv[t->a], *b = &cv[t->b], *c = &cv[t->c];
        bool front = a->d >= NEAR && b->d >= NEAR && c->d >= NEAR;
        if (!front && a->d < NEAR && b->d < NEAR && c->d < NEAR) continue;
        float n[3];
        for (int k = 0; k < 3; k++) n[k] = ps->f[k] * t->n[0] + ps->r[k] * t->n[1] + ps->u[k] * t->n[2];
        float facing = n[0] * wv[t->a][0] + n[1] * wv[t->a][1] + n[2] * wv[t->a][2];
        if (!(t->flags & F_DS) && facing >= 0) continue;
        float tx[3], ty[3];
        if (front) {
            /* off the frame, or smaller than a pixel: nothing to draw */
            tx[0] = sx[t->a], tx[1] = sx[t->b], tx[2] = sx[t->c];
            ty[0] = sy[t->a], ty[1] = sy[t->b], ty[2] = sy[t->c];
            float xa = tx[0] < tx[1] ? tx[0] : tx[1], xb = tx[0] > tx[1] ? tx[0] : tx[1];
            float ya = ty[0] < ty[1] ? ty[0] : ty[1], yb = ty[0] > ty[1] ? ty[0] : ty[1];
            xa = xa < tx[2] ? xa : tx[2];
            xb = xb > tx[2] ? xb : tx[2];
            ya = ya < ty[2] ? ya : ty[2];
            yb = yb > ty[2] ? yb : ty[2];
            if (xb < 0 || xa > Wf || yb < 0 || ya > Hf) continue;
            float area = (tx[1] - tx[0]) * (ty[2] - ty[0]) - (tx[2] - tx[0]) * (ty[1] - ty[0]);
            if (area < 0.4f && area > -0.4f) continue;
        }
        uint16_t c565;
        if (t->flags & F_EMIT) {
            c565 = rvr_565(t->rgb);
        } else {
            float dif = n[0] * sun[0] + n[1] * sun[1] + n[2] * sun[2];
            float k;
            if (t->flags & F_DS) {
                k = 0.55f + 0.45f * fabsf(dif);
            } else {
                if (dif < 0) dif = 0;
                k = 0.40f + 0.64f * dif;
                /* a little light from the sky above */
                if (n[2] > 0) k += n[2] * 0.12f;
            }
            if (night) k = k * 0.5f + 0.1f;
            c565 = shade(t->rgb, k, amb_rgb, ka);
        }
        float dep = (a->d + b->d + c->d) * (1.0f / 3.0f);
        if (ps->hurt > 0.01f && !(t->flags & F_DS)) c565 = rvr_blend(c565, 0xFC10, (int)(ps->hurt * 10.0f));
        int fa = fog_of(dep);
        if (fa) c565 = rvr_blend(c565, s_fog, fa);
        if (t->flags & F_FRONT) dep -= 0.05f;
        if (front) {
            float dmin = a->d < b->d ? a->d : b->d;
            dmin = dmin < c->d ? dmin : c->d;
            add_tri(l, tx, ty, dep, c565, t->alpha, rvr_occ_slice(dmin));
        } else {
            emit(l, p, a, b, c, dep, c565, t->alpha);
        }
    }
    return true;
}

void rvm_finish(rm_list_t *l)
{
    rvr_order_far(&l->t[0].depth, (int)sizeof l->t[0], l->n, l->ord);
}

volatile uint32_t rvm_tri_px;

static uint32_t fill_px(uint16_t *out, int W, int y0, int y1, const float *xs, const float *ys, uint16_t col, int alpha,
                        const int16_t *occ);

void rvm_fill(uint16_t *out, int W, int y0, int y1, const float *xs, const float *ys, uint16_t col, int alpha,
              const int16_t *occ)
{
    fill_px(out, W, y0, y1, xs, ys, col, alpha, occ);
}

static uint32_t fill_px(uint16_t *out, int W, int y0, int y1, const float *xs, const float *ys, uint16_t col, int alpha,
                        const int16_t *occ)
{
    uint32_t px = 0;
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
    if (cy - ay < 1e-4f) return 0;
    int ys0 = (int)ceilf(ay - 0.5f), ys1 = (int)ceilf(cy - 0.5f);
    if (ys0 < y0) ys0 = y0;
    if (ys1 > y1) ys1 = y1;
    if (ys0 >= ys1) return 0;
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
        if (xa >= xb) continue;
        px += (uint32_t)(xb - xa);
        uint16_t *o = out + (size_t)y * W;
        if (occ) {
            if (alpha >= 32) {
                for (int x = xa; x < xb; x++)
                    if (y < occ[x]) o[x] = col;
            } else {
                for (int x = xa; x < xb; x++)
                    if (y < occ[x]) o[x] = rvr_blend(o[x], col, alpha);
            }
        } else if (alpha >= 32) {
            for (int x = xa; x < xb; x++) o[x] = col;
        } else {
            for (int x = xa; x < xb; x++) o[x] = rvr_blend(o[x], col, alpha);
        }
    }
    return px;
}

void rvm_draw(const rm_list_t *l, uint16_t *out, int W, int H, int y0, int y1)
{
    if (y1 > H) y1 = H;
    uint32_t px = 0;
    for (int i = 0; i < l->n; i++) {
        const rm_tri_t *t = &l->t[l->ord[i]];
        /* not in this band: nothing to work out */
        if (t->yb <= y0 || t->ya >= y1) continue;
        px += fill_px(out, W, y0, y1, t->x, t->y, t->col, t->alpha, rvr_occ(t->occ));
    }
    __atomic_fetch_add(&rvm_tri_px, px, __ATOMIC_RELAXED);
}
