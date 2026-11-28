/*
 * BILLAR - the table and the room as a mesh, lit by the lamp.
 *
 * The lamp hangs over the table with three bulbs in a row along it, each
 * under a shade that throws its light down in a cone: the cloth is
 * brightest under them, the rails a little less, the floor round the
 * table is lit in a pool and the room fades to dark. The light is worked
 * out once per vertex (the cloth's grid is dense along the cushions, so
 * the shade they cast on the cloth reads), and the balls take the same
 * bulbs per pixel (bi_render.c).
 *
 * Everything is the table's own geometry from bi_phys: the cushions'
 * noses and jaws are the segments the balls bounce off, the pockets'
 * holes are where they fall.
 */
#include "bi_render.h"

#ifdef BI_HOST
#define N_(s) (s)
#else
#include "aos_i18n.h"
#endif

#include <stdlib.h>
#include <string.h>

static float s_lamp[3][3];
static float s_lamp_k = 0.62f;

const char *const bi_wood_names[BI_WOODS] = { N_("Roble"), N_("Nogal"), N_("Caoba"), N_("Negra") };
const char *const bi_cloth_names[BI_CLOTHS] = { N_("Verde"), N_("Azul"), N_("Bordó"), N_("Gris"), N_("Turquesa") };

void bi_style(bi_style_t *s, int wood, int cloth)
{
    static const uint32_t CLOTH[BI_CLOTHS] = { 0x1F7A3E, 0x1F5FA8, 0x7A1F2E, 0x5A6268, 0x14837F };
    static const uint32_t WOOD[BI_WOODS][2] = {
        { 0xB07A45, 0x7A4E28 }, { 0x6B4428, 0x3F2615 }, { 0x8E3A22, 0x56200F }, { 0x2A2A2E, 0x141416 },
    };
    static const uint32_t TRIM[BI_WOODS] = { 0x3A2414, 0x1E120A, 0x2A0F08, 0x9AA0A8 };
    if (wood < 0 || wood >= BI_WOODS) wood = 0;
    if (cloth < 0 || cloth >= BI_CLOTHS) cloth = 0;
    s->cloth = CLOTH[cloth];
    s->wood = WOOD[wood][0];
    s->wood2 = WOOD[wood][1];
    s->rail_trim = TRIM[wood];
    s->pocket = wood == 3 ? 0x8C9298 : 0x24160E;
    s->diamond = 0xEDE6D6;
    s->floor = 0x4A3424;
    s->wall = 0x1A1410;
    s->wood_gloss = wood == 3 ? 0.5f : 0.25f;
}

void bi_light(float x, float y, float z, float nx, float ny, float nz, uint32_t rgb, float gloss, uint8_t out[3])
{
    float I = 0.10f;
    for (int i = 0; i < 3; i++) {
        float lx = s_lamp[i][0] - x, ly = s_lamp[i][1] - y, lz = s_lamp[i][2] - z;
        float d2 = lx * lx + ly * ly + lz * lz, d = sqrtf(d2);
        if (d < 1e-4f) continue;
        float nl = (nx * lx + ny * ly + nz * lz) / d;
        if (nl <= 0) continue;
        /* the shade: light goes down in a cone */
        float c = lz / d;
        float cone = bi_clampf((c - 0.25f) / 0.45f, 0, 1);
        cone = cone * cone * (3 - 2 * cone);
        I += s_lamp_k * nl * cone / (0.9f + 0.55f * d2);
    }
    /* a little sheen on what is up and glossy */
    if (gloss > 0 && nz > 0.5f) I *= 1.0f + gloss * 0.15f;
    float k = I < 1.0f ? powf(I, 0.85f) : I;
    int r = (int)((float)((rgb >> 16) & 255) * k), g = (int)((float)((rgb >> 8) & 255) * k), b = (int)((float)(rgb & 255) * k);
    out[0] = (uint8_t)(r > 255 ? 255 : r);
    out[1] = (uint8_t)(g > 255 ? 255 : g);
    out[2] = (uint8_t)(b > 255 ? 255 : b);
}

/* ---- building ---------------------------------------------------------------------------------------- */

static int vtx(bi_render_t *r, float x, float y, float z, float nx, float ny, float nz, uint32_t rgb, float k, int mat)
{
    if (r->nv >= r->cap_v) return 0;
    bi_vtx_t *v = &r->v[r->nv];
    v->x = x;
    v->y = y;
    v->z = z;
    uint8_t c[3];
    bi_light(x, y, z, nx, ny, nz, rgb, 0, c);
    v->r = (uint8_t)((float)c[0] * k);
    v->g = (uint8_t)((float)c[1] * k);
    v->b = (uint8_t)((float)c[2] * k);
    v->mat = (uint8_t)mat;
    return r->nv++;
}

static void tri(bi_render_t *r, int a, int b, int c)
{
    if (r->nt >= r->cap_t) return;
    uint16_t *t = &r->ix[r->nt * 3];
    t[0] = (uint16_t)a;
    t[1] = (uint16_t)b;
    t[2] = (uint16_t)c;
    r->nt++;
}

static void quad(bi_render_t *r, int a, int b, int c, int d)
{
    tri(r, a, b, c);
    tri(r, a, c, d);
}

/* a quad split along its length into n pieces, lit at each point */
static void strip(bi_render_t *r, const float p0[3], const float p1[3], const float q0[3], const float q1[3], int n,
                  float nx, float ny, float nz, uint32_t rgb, int mat)
{
    int prev_a = -1, prev_b = -1;
    for (int i = 0; i <= n; i++) {
        float k = (float)i / (float)n;
        int a = vtx(r, p0[0] + (p1[0] - p0[0]) * k, p0[1] + (p1[1] - p0[1]) * k, p0[2] + (p1[2] - p0[2]) * k, nx, ny, nz, rgb, 1, mat);
        int b = vtx(r, q0[0] + (q1[0] - q0[0]) * k, q0[1] + (q1[1] - q0[1]) * k, q0[2] + (q1[2] - q0[2]) * k, nx, ny, nz, rgb, 1, mat);
        if (i > 0) quad(r, prev_a, a, b, prev_b);
        prev_a = a;
        prev_b = b;
    }
}

static void face_normal(const float a[3], const float b[3], const float c[3], float n[3])
{
    float ux = b[0] - a[0], uy = b[1] - a[1], uz = b[2] - a[2];
    float vx = c[0] - a[0], vy = c[1] - a[1], vz = c[2] - a[2];
    n[0] = uy * vz - uz * vy;
    n[1] = uz * vx - ux * vz;
    n[2] = ux * vy - uy * vx;
    float l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (l > 0) {
        n[0] /= l;
        n[1] /= l;
        n[2] /= l;
    }
}

static void P3(float *p, float x, float y, float z)
{
    p[0] = x;
    p[1] = y;
    p[2] = z;
}

/* a box from (x0,y0,z0) to (x1,y1,z1): its four sides and bottom */
static void box(bi_render_t *r, float x0, float y0, float z0, float x1, float y1, float z1, uint32_t rgb)
{
    float a[3], b[3], c[3], d[3];
    P3(a, x0, y0, z1); P3(b, x1, y0, z1); P3(c, x0, y0, z0); P3(d, x1, y0, z0);
    strip(r, a, b, c, d, 1, 0, -1, 0, rgb, 0);
    P3(a, x1, y1, z1); P3(b, x0, y1, z1); P3(c, x1, y1, z0); P3(d, x0, y1, z0);
    strip(r, a, b, c, d, 1, 0, 1, 0, rgb, 0);
    P3(a, x0, y1, z1); P3(b, x0, y0, z1); P3(c, x0, y1, z0); P3(d, x0, y0, z0);
    strip(r, a, b, c, d, 1, -1, 0, 0, rgb, 0);
    P3(a, x1, y0, z1); P3(b, x1, y1, z1); P3(c, x1, y0, z0); P3(d, x1, y1, z0);
    strip(r, a, b, c, d, 1, 1, 0, 0, rgb, 0);
}

static uint32_t shade_rgb(uint32_t c, float k)
{
    int r = (int)((float)((c >> 16) & 255) * k), g = (int)((float)((c >> 8) & 255) * k), b = (int)((float)(c & 255) * k);
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    return (uint32_t)((r << 16) | (g << 8) | b);
}

/* the cloth's grid lines along one axis: dense towards the noses */
static int grid_lines(float h, float *out, int max)
{
    static const float EDGE[] = { 0.0f, 0.010f, 0.024f, 0.045f, 0.075f, 0.12f };
    int n = 0;
    for (int i = 0; i < 6 && n < max; i++) out[n++] = -h + EDGE[i];
    float a = -h + 0.12f, b = h - 0.12f;
    int steps = (int)((b - a) / 0.095f) + 1;
    for (int i = 1; i < steps && n < max; i++) out[n++] = a + (b - a) * (float)i / (float)steps;
    for (int i = 5; i >= 0 && n < max; i--) out[n++] = h - EDGE[i];
    return n;
}

static float ao_edge(float d)
{
    return 1.0f - 0.42f * expf(-d / 0.028f);
}

/* a fan: a half disc (or a whole one) flat at height z */
static void fan(bi_render_t *r, float cx, float cy, float z, float rad, float a0, float a1, int n, uint32_t rim, uint32_t mid)
{
    int c = vtx(r, cx, cy, z, 0, 0, 1, mid, 1, 0);
    int prev = -1;
    for (int i = 0; i <= n; i++) {
        float a = a0 + (a1 - a0) * (float)i / (float)n;
        int v = vtx(r, cx + cosf(a) * rad, cy + sinf(a) * rad, z, 0, 0, 1, rim, 1, 0);
        if (prev >= 0) tri(r, c, prev, v);
        prev = v;
    }
}

static void ring(bi_render_t *r, float cx, float cy, float z, float r0, float r1, float a0, float a1, int n, uint32_t rgb)
{
    int pa = -1, pb = -1;
    for (int i = 0; i <= n; i++) {
        float a = a0 + (a1 - a0) * (float)i / (float)n;
        float c = cosf(a), s = sinf(a);
        /* a rounded liner: the outer edge a little lower, lit as it bends */
        int va = vtx(r, cx + c * r0, cy + s * r0, z, 0, 0, 1, rgb, 0.85f, 0);
        int vb = vtx(r, cx + c * r1, cy + s * r1, z - 0.004f, c * 0.5f, s * 0.5f, 0.85f, rgb, 1.0f, 0);
        if (i > 0) quad(r, pa, va, vb, pb);
        pa = va;
        pb = vb;
    }
}

bool bi_mesh_build(bi_render_t *r, const bi_table_t *t, const bi_style_t *st)
{
    r->nv = r->nt = 0;
    r->cloth_rgb = st->cloth;
    const float hw = t->W / 2, hl = t->L / 2, cw = t->cush_w, rw = t->rail_w;
    const float nose = t->nose_h, cback = nose + 0.006f, rail = cback + 0.004f;
    /* the lamp: three bulbs along the table, high over it */
    for (int i = 0; i < 3; i++) {
        s_lamp[i][0] = 0;
        s_lamp[i][1] = (float)(i - 1) * t->L * 0.29f;
        s_lamp[i][2] = 1.0f;
    }

    /* the cloth */
    float gx[48], gy[64];
    int nx = grid_lines(hw, gx, 48), ny = grid_lines(hl, gy, 64);
    int base = r->nv;
    for (int j = 0; j < ny; j++) {
        for (int i = 0; i < nx; i++) {
            float x = gx[i], y = gy[j];
            float k = ao_edge(hw - fabsf(x)) * ao_edge(hl - fabsf(y));
            vtx(r, x, y, 0, 0, 0, 1, st->cloth, k, 1);
        }
    }
    for (int j = 0; j + 1 < ny; j++) {
        for (int i = 0; i + 1 < nx; i++) {
            int a = base + j * nx + i;
            quad(r, a, a + 1, a + nx + 1, a + nx);
        }
    }

    /* the pockets' holes in the slate */
    for (int k = 0; k < t->npk; k++) {
        const bi_pocket_t *p = &t->pk[k];
        fan(r, p->x, p->y, 0.004f, p->hole, 0, 2 * BI_PI, 24, 0x0A0806, 0x000000);
    }

    /* the cushions: top, nose, jaws */
    uint32_t cush = shade_rgb(st->cloth, 0.92f);
    for (int c = 0; c < t->ncush; c++) {
        const float *k = t->cush[c];
        float p0[3], p1[3], p2[3], p3[3];
        P3(p0, k[0], k[1], cback);
        P3(p1, k[2], k[3], nose);
        P3(p2, k[4], k[5], nose);
        P3(p3, k[6], k[7], cback);
        /* the nose's direction, and outwards */
        float ex = k[4] - k[2], ey = k[5] - k[3], el = sqrtf(ex * ex + ey * ey);
        ex /= el;
        ey /= el;
        float ox = ey, oy = -ex;
        /* outwards is away from the table's centre */
        if (ox * k[2] + oy * k[3] < 0) {
            ox = -ox;
            oy = -oy;
        }
        /* the back line: p0 to p3 along the rail */
        float n[3];
        face_normal(p1, p2, p3, n);
        if (n[2] < 0) {
            n[0] = -n[0];
            n[1] = -n[1];
            n[2] = -n[2];
        }
        int seg = (int)(el / 0.12f) + 2;
        /* top: p1..p2 against the matching stretch of the back line */
        float b1[3], b2[3];
        P3(b1, k[2] + ox * cw, k[3] + oy * cw, cback);
        P3(b2, k[4] + ox * cw, k[5] + oy * cw, cback);
        strip(r, p1, p2, b1, b2, seg, n[0] * 0.6f - ox * 0.3f, n[1] * 0.6f - oy * 0.3f, 0.9f, cush, 0);
        /* the corners of the top over the jaws */
        int a = vtx(r, p0[0], p0[1], p0[2], 0, 0, 1, cush, 1, 0), b = vtx(r, p1[0], p1[1], p1[2], 0, 0, 1, cush, 1, 0);
        int cc = vtx(r, b1[0], b1[1], b1[2], 0, 0, 1, cush, 1, 0);
        tri(r, a, b, cc);
        a = vtx(r, p2[0], p2[1], p2[2], 0, 0, 1, cush, 1, 0);
        b = vtx(r, p3[0], p3[1], p3[2], 0, 0, 1, cush, 1, 0);
        cc = vtx(r, b2[0], b2[1], b2[2], 0, 0, 1, cush, 1, 0);
        tri(r, a, b, cc);
        /* the nose: down to the cloth, tucked in under it */
        float q1[3], q2[3];
        P3(q1, k[2] + ox * 0.010f, k[3] + oy * 0.010f, 0);
        P3(q2, k[4] + ox * 0.010f, k[5] + oy * 0.010f, 0);
        strip(r, p1, p2, q1, q2, seg, -ox * 0.6f, -oy * 0.6f, -0.3f, shade_rgb(cush, 0.80f), 0);
        /* the jaws: down into the pocket */
        float j0[3], j1[3];
        P3(j0, k[0], k[1], -0.03f);
        P3(j1, k[2] + ox * 0.010f, k[3] + oy * 0.010f, 0);
        strip(r, p0, p1, j0, j1, 1, -ox, -oy, 0, shade_rgb(cush, 0.6f), 0);
        P3(j0, k[4] + ox * 0.010f, k[5] + oy * 0.010f, 0);
        P3(j1, k[6], k[7], -0.03f);
        strip(r, p2, p3, j0, j1, 1, -ox, -oy, 0, shade_rgb(cush, 0.6f), 0);
    }

    /* the rails: their tops, the step down to the cushions, the bevel, the outside */
    const float X0 = hw + cw, X1 = hw + cw + rw, Y0 = hl + cw, Y1 = hl + cw + rw, bev = 0.014f;
    for (int side = -1; side <= 1; side += 2) {
        float s = (float)side;
        float a[3], b[3], c[3], d[3];
        /* long rail */
        P3(a, s * X0, -Y1, rail); P3(b, s * X0, Y1, rail); P3(c, s * (X1 - bev), -Y1, rail); P3(d, s * (X1 - bev), Y1, rail);
        strip(r, a, b, c, d, 14, 0, 0, 1, st->wood, 0);
        P3(a, s * (X1 - bev), -Y1, rail); P3(b, s * (X1 - bev), Y1, rail); P3(c, s * X1, -Y1, rail - bev); P3(d, s * X1, Y1, rail - bev);
        strip(r, a, b, c, d, 14, s * 0.7f, 0, 0.7f, st->wood, 0);
        P3(a, s * X1, -Y1, rail - bev); P3(b, s * X1, Y1, rail - bev); P3(c, s * X1, -Y1, -0.11f); P3(d, s * X1, Y1, -0.11f);
        strip(r, a, b, c, d, 14, s, 0, 0, st->wood2, 0);
        P3(a, s * X0, -Y0, cback); P3(b, s * X0, Y0, cback); P3(c, s * X0, -Y0, rail); P3(d, s * X0, Y0, rail);
        strip(r, a, b, c, d, 8, -s, 0, 0.3f, st->rail_trim, 0);
        /* short rail */
        P3(a, -X0, s * Y0, rail); P3(b, X0, s * Y0, rail); P3(c, -X0, s * (Y1 - bev), rail); P3(d, X0, s * (Y1 - bev), rail);
        strip(r, a, b, c, d, 8, 0, 0, 1, st->wood, 0);
        P3(a, -X1, s * (Y1 - bev), rail); P3(b, X1, s * (Y1 - bev), rail); P3(c, -X1, s * Y1, rail - bev); P3(d, X1, s * Y1, rail - bev);
        strip(r, a, b, c, d, 8, 0, s * 0.7f, 0.7f, st->wood, 0);
        P3(a, -X1, s * Y1, rail - bev); P3(b, X1, s * Y1, rail - bev); P3(c, -X1, s * Y1, -0.11f); P3(d, X1, s * Y1, -0.11f);
        strip(r, a, b, c, d, 8, 0, s, 0, st->wood2, 0);
        /* the corners of the long rail's top that the short rail does not cover */
        P3(a, -X0, s * Y0, rail); P3(b, X0, s * Y0, rail); P3(c, -X0, s * Y0, cback); P3(d, X0, s * Y0, cback);
        strip(r, a, b, c, d, 6, 0, -s, 0.3f, st->rail_trim, 0);
    }
    /* the sights */
    {
        float mid = X0 + rw * 0.42f;
        int nl = t->kind == BI_POOL ? 3 : 3;
        for (int side = -1; side <= 1; side += 2) {
            float s = (float)side;
            for (int k = -nl; k <= nl; k++) {
                if (k == 0 && t->kind == BI_POOL) continue;
                float y = (float)k * t->L / 8;
                int a = vtx(r, s * mid, y - 0.014f, rail + 0.0025f, 0, 0, 1, st->diamond, 1, 0);
                int b = vtx(r, s * (mid + 0.008f), y, rail + 0.0025f, 0, 0, 1, st->diamond, 1, 0);
                int c = vtx(r, s * mid, y + 0.014f, rail + 0.0025f, 0, 0, 1, st->diamond, 1, 0);
                int d = vtx(r, s * (mid - 0.008f), y, rail + 0.0025f, 0, 0, 1, st->diamond, 1, 0);
                quad(r, a, b, c, d);
            }
            float my = Y0 + rw * 0.42f;
            for (int k = -1; k <= 1; k++) {
                float x = (float)k * t->W / 4;
                int a = vtx(r, x - 0.014f, s * my, rail + 0.0025f, 0, 0, 1, st->diamond, 1, 0);
                int b = vtx(r, x, s * (my + 0.008f), rail + 0.0025f, 0, 0, 1, st->diamond, 1, 0);
                int c = vtx(r, x + 0.014f, s * my, rail + 0.0025f, 0, 0, 1, st->diamond, 1, 0);
                int d = vtx(r, x, s * (my - 0.008f), rail + 0.0025f, 0, 0, 1, st->diamond, 1, 0);
                quad(r, a, b, c, d);
            }
        }
    }
    /* the pockets through the rail: the hole and its liner */
    for (int k = 0; k < t->npk; k++) {
        const bi_pocket_t *p = &t->pk[k];
        /* the mouth at the rail's inner edge: between the backs of the two
         * jaws nearest the pocket */
        float bx[2] = { 0, 0 }, by[2] = { 0, 0 }, bd[2] = { 1e9f, 1e9f };
        for (int c = 0; c < t->ncush; c++) {
            for (int e = 0; e <= 6; e += 6) {
                float px = t->cush[c][e], py = t->cush[c][e + 1];
                float d = (px - p->x) * (px - p->x) + (py - p->y) * (py - p->y);
                if (d < bd[0]) {
                    bd[1] = bd[0]; bx[1] = bx[0]; by[1] = by[0];
                    bd[0] = d; bx[0] = px; by[0] = py;
                } else if (d < bd[1]) {
                    bd[1] = d; bx[1] = px; by[1] = py;
                }
            }
        }
        float mx = (bx[0] + bx[1]) * 0.5f, my = (by[0] + by[1]) * 0.5f;
        float rr = 0.5f * sqrtf((bx[0] - bx[1]) * (bx[0] - bx[1]) + (by[0] - by[1]) * (by[0] - by[1]));
        float ang = atan2f(p->dy, p->dx);
        const float spread = 1.62f;
        ring(r, mx, my, rail + 0.004f, rr, rr + 0.032f, ang - spread, ang + spread, 18, st->pocket);
        fan(r, mx, my, rail + 0.009f, rr, ang - spread, ang + spread, 18, 0x050403, 0x000000);
    }

    /* the body and the legs */
    float fx = X1 - 0.012f, fy = Y1 - 0.012f;
    box(r, -fx, -fy, -0.27f, fx, fy, -0.11f, shade_rgb(st->wood2, 0.9f));
    int legs = t->kind == BI_POOL ? 3 : 2;
    for (int i = 0; i < legs; i++) {
        float y = legs == 3 ? (float)(i - 1) * (fy - 0.13f) : (i ? 1.0f : -1.0f) * (fy - 0.13f);
        for (int side = -1; side <= 1; side += 2) {
            float x = (float)side * (fx - 0.13f);
            box(r, x - 0.065f, y - 0.065f, -0.79f, x + 0.065f, y + 0.065f, -0.27f, shade_rgb(st->wood2, 0.8f));
        }
    }

    /* the floor: lit in a pool under the lamp, darker under the table */
    {
        const int N = 14;
        const float FX = 3.6f, FY = 4.6f;
        int fb = r->nv;
        for (int j = 0; j <= N; j++) {
            for (int i = 0; i <= N; i++) {
                float x = -FX + 2 * FX * (float)i / N, y = -FY + 2 * FY * (float)j / N;
                float dx = fabsf(x) - X1, dy = fabsf(y) - Y1;
                float out = sqrtf(bi_maxf(dx, 0) * bi_maxf(dx, 0) + bi_maxf(dy, 0) * bi_maxf(dy, 0));
                float under = dx < 0 && dy < 0 ? 0.45f : 0.45f + 0.55f * bi_clampf(out / 0.9f, 0, 1);
                vtx(r, x, y, -0.79f, 0, 0, 1, st->floor, under, 2);
            }
        }
        for (int j = 0; j < N; j++) {
            for (int i = 0; i < N; i++) {
                int a = fb + j * (N + 1) + i;
                quad(r, a, a + 1, a + N + 2, a + N + 1);
            }
        }
    }
    r->mesh_gen++;
    r->bg_valid[0] = r->bg_valid[1] = false;
    return r->nv < r->cap_v && r->nt < r->cap_t;
}

/* the bulbs, for the balls */
void bi_lamps(float out[3][3]);
void bi_lamps(float out[3][3])
{
    memcpy(out, s_lamp, sizeof s_lamp);
}
