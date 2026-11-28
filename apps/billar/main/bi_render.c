/*
 * BILLAR - the picture (bi_render.h says how it is put together)
 */
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN) && !defined(BI_HOST)
#pragma GCC optimize("O2")
#endif
#include "bi_render.h"

#include <stdlib.h>
#include <string.h>

void *bi_alloc(size_t n);
void  bi_free(void *p);
void  bi_lamps(float out[3][3]);

#define DK    6553.0f       /* depth value = DK / z: 65530 at the near plane */
#define NEAR  0.10f
#define BG_TOP 0x0D0A08
#define BG_BOT 0x1C140E

static const uint8_t BAYER[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };

/* ---- life ------------------------------------------------------------------------------------------- */

bool bi_render_init(bi_render_t *r)
{
    memset(r, 0, sizeof *r);
    r->cap_v = 7000;
    r->cap_t = 9000;
    r->cap_tri = r->cap_t + 2000;
    r->v = (bi_vtx_t *)bi_alloc(sizeof(bi_vtx_t) * (size_t)r->cap_v);
    r->ix = (uint16_t *)bi_alloc(sizeof(uint16_t) * 3 * (size_t)r->cap_t);
    r->cv = (float *)bi_alloc(sizeof(float) * 3 * (size_t)r->cap_v);
    r->tri = (bi_tri_t *)bi_alloc(sizeof(bi_tri_t) * (size_t)r->cap_tri);
    r->bg_col[0] = (uint16_t *)bi_alloc((size_t)BI_SW * BI_SH * 2);
    r->bg_z[0] = (uint16_t *)bi_alloc((size_t)BI_SW * BI_SH * 2);
    r->bg_col[1] = (uint16_t *)bi_alloc((size_t)BI_SW * BI_SH / 2);
    r->bg_z[1] = (uint16_t *)bi_alloc((size_t)BI_SW * BI_SH / 2);
    r->bg_col[2] = (uint16_t *)bi_alloc((size_t)BI_SW * BI_SH / 8);
    r->bg_z[2] = (uint16_t *)bi_alloc((size_t)BI_SW * BI_SH / 8);
    r->digits = (uint8_t *)bi_alloc(16 * BI_DG * BI_DG);
    if (!r->v || !r->ix || !r->cv || !r->tri || !r->bg_col[0] || !r->bg_z[0] || !r->bg_col[1] || !r->bg_z[1] || !r->bg_col[2] || !r->bg_z[2] ||
        !r->digits)
        return false;
    memset(r->digits, 0, 16 * BI_DG * BI_DG);
    /* the felt's grain: a fixed noise, tiled over the screen */
    uint32_t x = 0x2545F491u;
    for (int i = 0; i < 64 * 64; i++) {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        int a = (int)(x & 7) + (int)((x >> 3) & 7) - 7;
        r->noise[i] = (int8_t)a;
    }
    r->bg_gen = 1;
    return true;
}

void bi_render_free(bi_render_t *r)
{
    bi_free(r->v);
    bi_free(r->ix);
    bi_free(r->cv);
    bi_free(r->tri);
    for (int i = 0; i < 3; i++) {
        bi_free(r->bg_col[i]);
        bi_free(r->bg_z[i]);
    }
    bi_free(r->digits);
    memset(r, 0, sizeof *r);
}

/* ---- the camera --------------------------------------------------------------------------------------- */

void bi_cam_setup(bi_render_t *r, const bi_cam_t *c, int lo)
{
    if (lo < 0 || lo > 2) lo = 0;
    r->lo = lo;
    float s = 1.0f / (float)(1 << lo);
    r->W = BI_SW >> lo;
    r->H = BI_SH >> lo;
    r->ts = 16 >> lo;
    r->f = c->fov * s;
    r->pcx = (float)r->W * 0.5f;
    r->pcy = (float)r->H * 0.5f + c->ofs_y * s;
    float cp = cosf(c->pitch), sp = sinf(c->pitch), cy = cosf(c->yaw), sy = sinf(c->yaw);
    float fx = cp * sy, fy = cp * cy, fz = -sp;
    float rx = cy, ry = -sy, rz = 0;
    float dx = fy * rz - fz * ry, dy = fz * rx - fx * rz, dz = fx * ry - fy * rx;
    float *m = r->rot;
    m[0] = rx;
    m[1] = ry;
    m[2] = rz;
    m[3] = dx;
    m[4] = dy;
    m[5] = dz;
    m[6] = fx;
    m[7] = fy;
    m[8] = fz;
    r->eye[0] = c->tx - fx * c->dist;
    r->eye[1] = c->ty - fy * c->dist;
    r->eye[2] = c->tz - fz * c->dist;
    /* the screen to the cloth's plane (z = 0) */
    float Ax = m[0] / r->f, Ay = m[1] / r->f, Az = m[2] / r->f;
    float Bx = m[3] / r->f, By = m[4] / r->f, Bz = m[5] / r->f;
    float Cx = m[6] - Ax * r->pcx - Bx * r->pcy, Cy = m[7] - Ay * r->pcx - By * r->pcy, Cz = m[8] - Az * r->pcx - Bz * r->pcy;
    float ex = r->eye[0], ey = r->eye[1], ez = r->eye[2];
    float *h = r->hom;
    h[0] = ex * Az - ez * Ax;
    h[1] = ex * Bz - ez * Bx;
    h[2] = ex * Cz - ez * Cx;
    h[3] = ey * Az - ez * Ay;
    h[4] = ey * Bz - ez * By;
    h[5] = ey * Cz - ez * Cy;
    h[6] = Az;
    h[7] = Bz;
    h[8] = Cz;
}

static inline void to_cam(const bi_render_t *r, float x, float y, float z, float *o)
{
    float px = x - r->eye[0], py = y - r->eye[1], pz = z - r->eye[2];
    const float *m = r->rot;
    o[0] = m[0] * px + m[1] * py + m[2] * pz;
    o[1] = m[3] * px + m[4] * py + m[5] * pz;
    o[2] = m[6] * px + m[7] * py + m[8] * pz;
}

bool bi_project(const bi_render_t *r, float x, float y, float z, float *sx, float *sy)
{
    float c[3];
    to_cam(r, x, y, z, c);
    if (c[2] < NEAR) return false;
    *sx = r->pcx + r->f * c[0] / c[2];
    *sy = r->pcy + r->f * c[1] / c[2];
    return true;
}

bool bi_unproject(const bi_render_t *r, float sx, float sy, float z, float *x, float *y)
{
    const float *m = r->rot;
    float dx = (sx - r->pcx) / r->f, dy = (sy - r->pcy) / r->f;
    float wx = m[0] * dx + m[3] * dy + m[6], wy = m[1] * dx + m[4] * dy + m[7], wz = m[2] * dx + m[5] * dy + m[8];
    if (fabsf(wz) < 1e-6f) return false;
    float t = (z - r->eye[2]) / wz;
    if (t <= 0) return false;
    *x = r->eye[0] + wx * t;
    *y = r->eye[1] + wy * t;
    return true;
}

/* ---- triangles ------------------------------------------------------------------------------------------ */

typedef struct {
    uint16_t *col, *z;
    int stride;
    int ox, oy;                 /* the screen pixel at col[0] */
    int x0, y0, x1, y1;         /* clip, screen */
    const int8_t *noise;
} rt_t;

static inline uint16_t pack(int r, int g, int b, int d, int n)
{
    r += (d >> 1) + n;
    g += (d >> 2) + n;
    b += (d >> 1) + n;
    r = r < 0 ? 0 : r > 255 ? 255 : r;
    g = g < 0 ? 0 : g > 255 ? 255 : g;
    b = b < 0 ? 0 : b > 255 ? 255 : b;
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

static void fill_tri(const rt_t *t, const bi_tri_t *tr)
{
    int ya = tr->by0 > t->y0 ? tr->by0 : t->y0, yb = tr->by1 < t->y1 ? tr->by1 : t->y1;
    int xa = tr->bx0 > t->x0 ? tr->bx0 : t->x0, xb = tr->bx1 < t->x1 ? tr->bx1 : t->x1;
    if (ya >= yb || xa >= xb) return;
    float x0 = tr->x0, y0 = tr->y0, x1 = tr->x1, y1 = tr->y1, x2 = tr->x2, y2 = tr->y2;
    float area = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
    if (fabsf(area) < 1e-4f) return;
    float inv = 1.0f / area, sg = area > 0 ? 1.0f : -1.0f;
    /* edges, inside >= 0 */
    float A[3], B[3], C[3];
    A[0] = (y0 - y1) * sg; B[0] = (x1 - x0) * sg; C[0] = (x0 * y1 - x1 * y0) * sg;
    A[1] = (y1 - y2) * sg; B[1] = (x2 - x1) * sg; C[1] = (x1 * y2 - x2 * y1) * sg;
    A[2] = (y2 - y0) * sg; B[2] = (x0 - x2) * sg; C[2] = (x2 * y0 - x0 * y2) * sg;
#define GRAD(a0, a1, a2, dx, dy)                                                   \
    float dx = (((a1) - (a0)) * (y2 - y0) - ((a2) - (a0)) * (y1 - y0)) * inv;        \
    float dy = (((a2) - (a0)) * (x1 - x0) - ((a1) - (a0)) * (x2 - x0)) * inv;
    GRAD(tr->z0, tr->z1, tr->z2, zdx, zdy)
    GRAD(tr->r0, tr->r1, tr->r2, rdx, rdy)
    GRAD(tr->g0, tr->g1, tr->g2, gdx, gdy)
    GRAD(tr->b0, tr->b1, tr->b2, bdx, bdy)
#undef GRAD
    int32_t zs = (int32_t)(zdx * 256.0f), rs = (int32_t)(rdx * 65536.0f), gs = (int32_t)(gdx * 65536.0f),
            bs = (int32_t)(bdx * 65536.0f);
    int mat = tr->mat;
    for (int y = ya; y < yb; y++) {
        float py = (float)y + 0.5f;
        float xl = (float)xa, xr = (float)(xb - 1);
        bool empty = false;
        for (int e = 0; e < 3; e++) {
            float K = B[e] * py + C[e];
            /* a hair wide on both sides: neighbours overlap instead of leaving cracks */
            if (A[e] > 1e-7f) xl = bi_maxf(xl, -K / A[e] - 0.5f - 0.02f);
            else if (A[e] < -1e-7f) xr = bi_minf(xr, -K / A[e] - 0.5f + 0.02f);
            else if (K < 0) empty = true;
        }
        if (empty || xl > xr) continue;
        int sx = (int)ceilf(xl), ex = (int)floorf(xr) + 1;
        if (sx < xa) sx = xa;
        if (ex > xb) ex = xb;
        if (sx >= ex) continue;
        float px = (float)sx + 0.5f;
        float dxp = px - x0, dyp = py - y0;
        int32_t zi = (int32_t)((tr->z0 + zdx * dxp + zdy * dyp) * 256.0f);
        int32_t ri = (int32_t)((tr->r0 + rdx * dxp + rdy * dyp) * 65536.0f);
        int32_t gi = (int32_t)((tr->g0 + gdx * dxp + gdy * dyp) * 65536.0f);
        int32_t bi = (int32_t)((tr->b0 + bdx * dxp + bdy * dyp) * 65536.0f);
        uint16_t *cp = t->col + (y - t->oy) * t->stride + (sx - t->ox);
        uint16_t *zp = t->z + (y - t->oy) * t->stride + (sx - t->ox);
        const uint8_t *bay = &BAYER[(y & 3) * 4];
        const int8_t *nz = t->noise + (y & 63) * 64;
        for (int x = sx; x < ex; x++) {
            int zv = zi >> 8;
            if (zv > (int)*zp) {
                *zp = (uint16_t)(zv > 65535 ? 65535 : zv);
                int n = mat == 1 ? nz[x & 63] : mat == 2 ? nz[x & 63] * 2 : 0;
                *cp = pack(ri >> 16, gi >> 16, bi >> 16, bay[x & 3], n);
            }
            cp++;
            zp++;
            zi += zs;
            ri += rs;
            gi += gs;
            bi += bs;
        }
    }
}

/* set up a camera-space triangle for the screen (all three in front) */
static bool setup_tri(const bi_render_t *r, const float *a, const float *b, const float *c, const uint8_t *ca,
                      const uint8_t *cb, const uint8_t *cc, int mat, bi_tri_t *t)
{
    float f = r->f;
    t->x0 = r->pcx + f * a[0] / a[2];
    t->y0 = r->pcy + f * a[1] / a[2];
    t->x1 = r->pcx + f * b[0] / b[2];
    t->y1 = r->pcy + f * b[1] / b[2];
    t->x2 = r->pcx + f * c[0] / c[2];
    t->y2 = r->pcy + f * c[1] / c[2];
    float mnx = bi_minf(t->x0, bi_minf(t->x1, t->x2)), mxx = bi_maxf(t->x0, bi_maxf(t->x1, t->x2));
    float mny = bi_minf(t->y0, bi_minf(t->y1, t->y2)), mxy = bi_maxf(t->y0, bi_maxf(t->y1, t->y2));
    if (mxx < 0 || mny > (float)r->H || mxy < 0 || mnx > (float)r->W) return false;
    t->bx0 = (int16_t)bi_clampf(floorf(mnx), 0, (float)r->W);
    t->bx1 = (int16_t)bi_clampf(ceilf(mxx) + 1, 0, (float)r->W);
    t->by0 = (int16_t)bi_clampf(floorf(mny), 0, (float)r->H);
    t->by1 = (int16_t)bi_clampf(ceilf(mxy) + 1, 0, (float)r->H);
    if (t->bx0 >= t->bx1 || t->by0 >= t->by1) return false;
    t->z0 = DK / a[2];
    t->z1 = DK / b[2];
    t->z2 = DK / c[2];
    t->r0 = ca[0]; t->g0 = ca[1]; t->b0 = ca[2];
    t->r1 = cb[0]; t->g1 = cb[1]; t->b1 = cb[2];
    t->r2 = cc[0]; t->g2 = cc[1]; t->b2 = cc[2];
    t->mat = (uint8_t)mat;
    return true;
}

/* a camera-space triangle, cut by the near plane: up to two on the screen */
static int add_tri(const bi_render_t *r, const float *p[3], const uint8_t *c[3], int mat, bi_tri_t *out)
{
    int inside = (p[0][2] >= NEAR) + (p[1][2] >= NEAR) + (p[2][2] >= NEAR);
    if (inside == 0) return 0;
    if (inside == 3) return setup_tri(r, p[0], p[1], p[2], c[0], c[1], c[2], mat, out) ? 1 : 0;
    float poly[4][3];
    uint8_t pc[4][3];
    int n = 0;
    for (int i = 0; i < 3; i++) {
        const float *a = p[i], *b = p[(i + 1) % 3];
        const uint8_t *ca = c[i], *cb = c[(i + 1) % 3];
        bool ia = a[2] >= NEAR, ib = b[2] >= NEAR;
        if (ia) {
            memcpy(poly[n], a, sizeof poly[n]);
            memcpy(pc[n], ca, 3);
            n++;
        }
        if (ia != ib) {
            float k = (NEAR - a[2]) / (b[2] - a[2]);
            for (int j = 0; j < 3; j++) poly[n][j] = a[j] + (b[j] - a[j]) * k;
            poly[n][2] = NEAR;
            for (int j = 0; j < 3; j++) pc[n][j] = (uint8_t)((float)ca[j] + ((float)cb[j] - (float)ca[j]) * k);
            n++;
        }
    }
    int m = 0;
    if (n >= 3 && setup_tri(r, poly[0], poly[1], poly[2], pc[0], pc[1], pc[2], mat, &out[m])) m++;
    if (n == 4 && setup_tri(r, poly[0], poly[2], poly[3], pc[0], pc[2], pc[3], mat, &out[m])) m++;
    return m;
}

/* ---- the background --------------------------------------------------------------------------------------- */

typedef struct {
    bi_render_t *r;
    int lo;
} bgjob_t;

static void bg_part(void *arg, int part)
{
    bgjob_t *j = (bgjob_t *)arg;
    bi_render_t *r = j->r;
    int W = r->W, H = r->H;
    int y0 = part ? H / 2 : 0, y1 = part ? H : H / 2;
    uint16_t *col = r->bg_col[j->lo], *z = r->bg_z[j->lo];
    for (int y = y0; y < y1; y++) {
        float k = (float)y / (float)H;
        int rr = (int)((float)((BG_TOP >> 16) & 255) * (1 - k) + (float)((BG_BOT >> 16) & 255) * k);
        int gg = (int)((float)((BG_TOP >> 8) & 255) * (1 - k) + (float)((BG_BOT >> 8) & 255) * k);
        int bb = (int)((float)(BG_TOP & 255) * (1 - k) + (float)(BG_BOT & 255) * k);
        uint16_t *cr = col + y * W;
        for (int x = 0; x < W; x++) cr[x] = pack(rr, gg, bb, BAYER[(y & 3) * 4 + (x & 3)], 0);
        memset(z + y * W, 0, (size_t)W * 2);
    }
    rt_t t = { col, z, W, 0, 0, 0, y0, W, y1, r->noise };
    for (int i = 0; i < r->ntri; i++) {
        const bi_tri_t *tr = &r->tri[i];
        if (tr->by1 <= y0 || tr->by0 >= y1) continue;
        fill_tri(&t, tr);
    }
}

bool bi_render_bg(bi_render_t *r)
{
    int lo = r->lo;
    float key[7] = { r->rot[0], r->rot[4], r->rot[8], r->eye[0], r->eye[1], r->eye[2], r->f + r->pcy * 0.001f };
    if (r->bg_valid[lo] && !memcmp(key, r->bg_key[lo], sizeof key)) return false;
    memcpy(r->bg_key[lo], key, sizeof key);
    for (int i = 0; i < r->nv; i++) to_cam(r, r->v[i].x, r->v[i].y, r->v[i].z, &r->cv[i * 3]);
    r->ntri = 0;
    for (int i = 0; i < r->nt && r->ntri + 2 <= r->cap_tri; i++) {
        const uint16_t *ix = &r->ix[i * 3];
        const float *p[3] = { &r->cv[ix[0] * 3], &r->cv[ix[1] * 3], &r->cv[ix[2] * 3] };
        const uint8_t *c[3] = { &r->v[ix[0]].r, &r->v[ix[1]].r, &r->v[ix[2]].r };
        r->ntri += add_tri(r, p, c, r->v[ix[0]].mat, &r->tri[r->ntri]);
    }
    bgjob_t j = { r, lo };
    if (!r->split || !r->split(bg_part, &j)) {
        bg_part(&j, 0);
        bg_part(&j, 1);
    }
    r->bg_valid[lo] = true;
    r->bg_gen++;
    return true;
}

/* ---- a frame's things ---------------------------------------------------------------------------------- */

static bi_item_t s_hud[24];
static int s_nhud;

void bi_render_begin(bi_render_t *r, const bi_cam_t *c, int lo)
{
    bi_cam_setup(r, c, lo);
    r->nit = r->npart = r->nball = r->nsh = r->nline = r->ncue = 0;
    s_nhud = 0;
}

static uint32_t hmix(uint32_t h, uint32_t v)
{
    h ^= v;
    h *= 0x01000193u;
    h ^= h >> 15;
    return h;
}

static uint32_t fbits(float f)
{
    uint32_t u;
    memcpy(&u, &f, 4);
    return u;
}

static const uint32_t POOL_COLORS[8] = { 0xF4F0E4, 0xF2BE1E, 0x1D4FB8, 0xD42828, 0x5E2D91, 0xF0761C, 0x1C7A3E, 0x7C1C24 };

void bi_render_balls(bi_render_t *r, const bi_sim_t *s, int mode)
{
    const float R = s->t->R;
    r->R = R;
    float lamp[3][3];
    bi_lamps(lamp);
    float up[3] = { r->rot[2], r->rot[5], r->rot[8] };
    for (int i = 0; i < s->n; i++) {
        const bi_ball_t *b = &s->b[i];
        if (b->st != BS_REST && b->st != BS_MOVE && b->st != BS_FALL) continue;
        if (r->nball >= BI_MAXB + 1) break;
        float wz = R + b->z;
        bi_bdraw_t *d = &r->ball[r->nball];
        float c[3];
        to_cam(r, b->x, b->y, wz, c);
        if (c[2] < NEAR + R) continue;
        float l2 = c[0] * c[0] + c[1] * c[1] + c[2] * c[2];
        d->cx = c[0];
        d->cy = c[1];
        d->cz = c[2];
        d->c2 = l2 - R * R;
        d->sx = r->pcx + r->f * c[0] / c[2];
        d->sy = r->pcy + r->f * c[1] / c[2];
        d->sr = r->f * R / sqrtf(d->c2 > 1e-6f ? d->c2 : 1e-6f) * 1.02f;
        d->depth = l2;
        /* camera space to the ball's own: Q^T rot^T */
        float q[9];
        q_mat(b->q, q);
        const float *m = r->rot;
        for (int a = 0; a < 3; a++) {
            for (int k = 0; k < 3; k++) {
                d->m[a * 3 + k] = q[0 * 3 + a] * m[k * 3 + 0] + q[1 * 3 + a] * m[k * 3 + 1] + q[2 * 3 + a] * m[k * 3 + 2];
            }
        }
        float il = 1.0f / sqrtf(l2);
        float vx = -c[0] * il, vy = -c[1] * il, vz = -c[2] * il;
        for (int k = 0; k < 3; k++) {
            float lx = lamp[k][0] - b->x, ly = lamp[k][1] - b->y, lz = lamp[k][2] - wz;
            float ll = 1.0f / sqrtf(lx * lx + ly * ly + lz * lz);
            lx *= ll;
            ly *= ll;
            lz *= ll;
            float cl[3] = { m[0] * lx + m[1] * ly + m[2] * lz, m[3] * lx + m[4] * ly + m[5] * lz, m[6] * lx + m[7] * ly + m[8] * lz };
            d->l[k][0] = cl[0];
            d->l[k][1] = cl[1];
            d->l[k][2] = cl[2];
            float hx = cl[0] + vx, hy = cl[1] + vy, hz = cl[2] + vz, hl = 1.0f / sqrtf(hx * hx + hy * hy + hz * hz);
            d->h[k][0] = hx * hl;
            d->h[k][1] = hy * hl;
            d->h[k][2] = hz * hl;
        }
        memcpy(d->up, up, sizeof up);
        if (mode == BI_BALLS_CAROM) {
            static const uint32_t CAROM[3] = { 0xF4F2EA, 0xF4CC3A, 0xC81E28 };
            d->albedo = CAROM[i % 3];
            d->kind = 0;
            d->num = 0;
        } else if (i == 0) {
            d->albedo = POOL_COLORS[0];
            d->kind = 0;
            d->num = 0;
        } else if (i == 8) {
            d->albedo = 0x161616;
            d->kind = 1;
            d->num = 8;
        } else if (i < 8) {
            d->albedo = POOL_COLORS[i];
            d->kind = 1;
            d->num = (uint8_t)i;
        } else {
            d->albedo = POOL_COLORS[0];
            d->band = POOL_COLORS[i - 8];
            d->kind = 2;
            d->num = (uint8_t)i;
        }
        if (d->kind == 1) d->band = d->albedo;
        r->nball++;
        /* its shadow on the cloth, fading as it drops */
        if (b->z > -R * 2 && r->nsh < BI_MAXB) {
            bi_shadow_t *h = &r->sh[r->nsh++];
            h->wx = b->x * 1.03f;
            h->wy = b->y * 1.02f;
            h->r = R * 1.5f;
            h->k = 0.62f * bi_clampf(1.0f + b->z / (R * 2), 0, 1);
        }
    }
}

void bi_render_ghost(bi_render_t *r, float x, float y, uint32_t color, float scale)
{
    if (r->nline >= 8) return;
    float c[3];
    to_cam(r, x, y, r->R, c);
    if (c[2] < NEAR + r->R) return;
    bi_line_t *l = &r->line[r->nline++];
    l->x0 = r->pcx + r->f * c[0] / c[2];
    l->y0 = r->pcy + r->f * c[1] / c[2];
    float c2 = c[0] * c[0] + c[1] * c[1] + c[2] * c[2] - r->R * r->R;
    l->x1 = r->f * r->R / sqrtf(c2 > 1e-6f ? c2 : 1e-6f) * scale;
    l->y1 = 0;
    l->ring = 1;
    l->w = r->lo ? 2.2f / (float)(1 << r->lo) + 0.3f : 2.2f;
    l->color = color;
    l->alpha = 220;
}

void bi_render_line(bi_render_t *r, float x0, float y0, float x1, float y1, float w, uint32_t color, uint8_t alpha)
{
    if (r->nline >= 8) return;
    float a[3], b[3];
    to_cam(r, x0, y0, 0.002f, a);
    to_cam(r, x1, y1, 0.002f, b);
    if (a[2] < NEAR && b[2] < NEAR) return;
    if (a[2] < NEAR || b[2] < NEAR) {
        float k = (NEAR - a[2]) / (b[2] - a[2]);
        float *p = a[2] < NEAR ? a : b;
        for (int j = 0; j < 3; j++) p[j] = a[j] + (b[j] - a[j]) * k;
        p[2] = NEAR;
    }
    bi_line_t *l = &r->line[r->nline++];
    l->x0 = r->pcx + r->f * a[0] / a[2];
    l->y0 = r->pcy + r->f * a[1] / a[2];
    l->x1 = r->pcx + r->f * b[0] / b[2];
    l->y1 = r->pcy + r->f * b[1] / b[2];
    l->w = w / (float)(1 << r->lo);
    l->color = color;
    l->alpha = alpha;
    l->ring = 0;
}

/* the cue: a turned shaft of maple, a joint, a dark butt with a wrap */
void bi_render_cue(bi_render_t *r, float bx, float by, float dirx, float diry, float pull, float a, float b, float elev)
{
    static const struct {
        float t, rad;
        uint32_t c;
    } RINGS[] = {
        { 0.000f, 0.0060f, 0x2E6FD0 }, { 0.010f, 0.0064f, 0x2E6FD0 }, { 0.011f, 0.0064f, 0xF2EEE4 },
        { 0.030f, 0.0065f, 0xF2EEE4 }, { 0.031f, 0.0065f, 0xE4C79A }, { 0.70f, 0.0105f, 0xD9B57E },
        { 0.701f, 0.0108f, 0x9EA4AA }, { 0.725f, 0.0108f, 0x9EA4AA }, { 0.726f, 0.0110f, 0x3A2010 },
        { 1.02f, 0.0128f, 0x5A2A14 }, { 1.021f, 0.0129f, 0xE8D8B0 }, { 1.030f, 0.0129f, 0xE8D8B0 },
        { 1.031f, 0.0130f, 0x1A1A1E }, { 1.36f, 0.0142f, 0x22222A }, { 1.361f, 0.0143f, 0x5A2A14 },
        { 1.44f, 0.0146f, 0x2A160A }, { 1.45f, 0.0100f, 0x111111 },
    };
    const int NR = (int)(sizeof RINGS / sizeof RINGS[0]);
    enum { SIDES = 10 };
    const float R = r->R;
    float dl = sqrtf(dirx * dirx + diry * diry);
    if (dl < 1e-6f) return;
    dirx /= dl;
    diry /= dl;
    /* the tip touches the ball at (a, b) of its face, pulled back 'pull' */
    float sx = diry, sy = -dirx;    /* right */
    float cz = sqrtf(bi_maxf(0, 1 - a * a - b * b));
    float px = bx + R * (a * sx - cz * dirx), py = by + R * (a * sy - cz * diry), pz = R + R * b;
    float ce = cosf(elev), se = sinf(elev);
    float ax = -dirx * ce, ay = -diry * ce, az = se;   /* along the cue, towards the butt */
    float gap = 0.004f + pull;
    px += ax * gap;
    py += ay * gap;
    pz += az * gap;
    /* two directions round it */
    float ux = sx, uy = sy, uz = 0;
    float vx = ay * uz - az * uy, vy = az * ux - ax * uz, vz = ax * uy - ay * ux;
    float cvs[20][SIDES][3];
    uint8_t col[20][SIDES][3];
    float cs[SIDES], sn[SIDES];
    for (int k = 0; k < SIDES; k++) {
        cs[k] = cosf((float)k * 2 * BI_PI / SIDES);
        sn[k] = sinf((float)k * 2 * BI_PI / SIDES);
    }
    for (int i = 0; i < NR; i++) {
        float t = RINGS[i].t;
        float cx = px + ax * t, cy = py + ay * t, cz2 = pz + az * t;
        for (int k = 0; k < SIDES; k++) {
            float nx = ux * cs[k] + vx * sn[k], ny = uy * cs[k] + vy * sn[k], nz = uz * cs[k] + vz * sn[k];
            float wx = cx + nx * RINGS[i].rad, wy = cy + ny * RINGS[i].rad, wz = cz2 + nz * RINGS[i].rad;
            to_cam(r, wx, wy, wz, cvs[i][k]);
            uint32_t c = RINGS[i].c;
            if (i + 1 < NR && RINGS[i + 1].t - t < 0.002f) c = RINGS[i].c;
            bi_light(wx, wy, wz, nx, ny, nz, c, 0.4f, col[i][k]);
        }
    }
    int n = 0;
    for (int i = 0; i + 1 < NR && n + 4 * SIDES <= 360; i++) {
        for (int k = 0; k < SIDES; k++) {
            int k2 = (k + 1) % SIDES;
            const float *p[3] = { cvs[i][k], cvs[i + 1][k], cvs[i + 1][k2] };
            /* the colour of a band is its start ring's: copy it to the end */
            const uint8_t *c[3] = { col[i][k], col[i][k], col[i][k2] };
            n += add_tri(r, p, c, 0, &r->cue[n]);
            const float *q[3] = { cvs[i][k], cvs[i + 1][k2], cvs[i][k2] };
            const uint8_t *d[3] = { col[i][k], col[i][k2], col[i][k2] };
            n += add_tri(r, q, d, 0, &r->cue[n]);
        }
    }
    r->ncue = n;
}

static bi_item_t *hud_item(int type)
{
    if (s_nhud >= (int)(sizeof s_hud / sizeof s_hud[0])) return NULL;
    bi_item_t *it = &s_hud[s_nhud++];
    memset(it, 0, sizeof *it);
    it->type = (uint8_t)type;
    return it;
}

void bi_render_sprite(bi_render_t *r, const bi_sprite_t *s, int x, int y, uint8_t alpha)
{
    (void)r;
    if (!s || !s->px || alpha == 0) return;
    bi_item_t *it = hud_item(IT_SPRITE);
    if (!it) return;
    it->spr = s;
    it->sx = (int16_t)x;
    it->sy = (int16_t)y;
    it->alpha = alpha;
    it->fx0 = (int16_t)x;
    it->fy0 = (int16_t)y;
    it->fx1 = (int16_t)(x + s->w);
    it->fy1 = (int16_t)(y + s->h);
}

void bi_render_fill(bi_render_t *r, int x0, int y0, int x1, int y1, int rad, uint32_t color, uint8_t alpha)
{
    (void)r;
    if (alpha == 0 || x1 <= x0 || y1 <= y0) return;
    bi_item_t *it = hud_item(IT_FILL);
    if (!it) return;
    it->fx0 = (int16_t)x0;
    it->fy0 = (int16_t)y0;
    it->fx1 = (int16_t)x1;
    it->fy1 = (int16_t)y1;
    it->rad = (int16_t)rad;
    it->color = color;
    it->alpha = alpha;
}

void bi_render_disc(bi_render_t *r, float cx, float cy, float rad, uint32_t color, uint8_t alpha)
{
    (void)r;
    bi_item_t *it = hud_item(IT_DISC);
    if (!it) return;
    it->cx = cx;
    it->cy = cy;
    it->cr = rad;
    it->color = color;
    it->alpha = alpha;
    it->fx0 = (int16_t)floorf(cx - rad - 1);
    it->fy0 = (int16_t)floorf(cy - rad - 1);
    it->fx1 = (int16_t)ceilf(cx + rad + 2);
    it->fy1 = (int16_t)ceilf(cy + rad + 2);
}

void bi_render_ring(bi_render_t *r, float cx, float cy, float rad, float w, uint32_t color, uint8_t alpha)
{
    (void)r;
    bi_item_t *it = hud_item(IT_RING);
    if (!it) return;
    it->cx = cx;
    it->cy = cy;
    it->cr = rad;
    it->cw = w;
    it->color = color;
    it->alpha = alpha;
    it->fx0 = (int16_t)floorf(cx - rad - w - 1);
    it->fy0 = (int16_t)floorf(cy - rad - w - 1);
    it->fx1 = (int16_t)ceilf(cx + rad + w + 2);
    it->fy1 = (int16_t)ceilf(cy + rad + w + 2);
}

/* ---- drawing in a tile ---------------------------------------------------------------------------------- */

typedef struct {
    uint16_t *col, *z;
    int x0, y0, n;          /* the tile's corner on the screen, its size */
} tile_t;

static inline void unpack(uint16_t c, int *r, int *g, int *b)
{
    *r = ((c >> 11) & 31) << 3 | ((c >> 13) & 7);
    *g = ((c >> 5) & 63) << 2 | ((c >> 9) & 3);
    *b = (c & 31) << 3 | ((c >> 2) & 7);
}

static inline uint16_t blend(uint16_t d, uint32_t rgb, int a)
{
    int r, g, b;
    unpack(d, &r, &g, &b);
    r += ((int)((rgb >> 16) & 255) - r) * a >> 8;
    g += ((int)((rgb >> 8) & 255) - g) * a >> 8;
    b += ((int)(rgb & 255) - b) * a >> 8;
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

static void draw_shadow(const bi_render_t *r, const bi_shadow_t *h, tile_t *t, const bi_part_t *p)
{
    int xa = p->x0 > t->x0 ? p->x0 : t->x0, xb = p->x1 < t->x0 + t->n ? p->x1 : t->x0 + t->n;
    int ya = p->y0 > t->y0 ? p->y0 : t->y0, yb = p->y1 < t->y0 + t->n ? p->y1 : t->y0 + t->n;
    const float *m = r->hom;
    float ir = 1.0f / h->r, core = 1.0f / (r->R * 0.62f);
    for (int y = ya; y < yb; y++) {
        float py = (float)y + 0.5f;
        uint16_t *cp = t->col + (y - t->y0) * t->n;
        for (int x = xa; x < xb; x++) {
            float px = (float)x + 0.5f;
            float den = m[6] * px + m[7] * py + m[8];
            if (fabsf(den) < 1e-9f) continue;
            float id = 1.0f / den;
            float X = (m[0] * px + m[1] * py + m[2]) * id - h->wx, Y = (m[3] * px + m[4] * py + m[5]) * id - h->wy;
            /* the three bulbs along the table stretch it along y */
            float d2 = X * X + Y * Y * 0.55f;
            float u = 1.0f - sqrtf(d2) * ir;
            if (u <= 0) continue;
            float s = u * u * h->k;
            float c = 1.0f - sqrtf(X * X + Y * Y) * core;
            if (c > 0) s += c * 0.30f * h->k;
            if (s > 0.85f) s = 0.85f;
            int a = (int)(s * 256.0f);
            int i = x - t->x0;
            cp[i] = blend(cp[i], 0x000000, a);
        }
    }
}

static void draw_line(const bi_line_t *l, tile_t *t, const bi_part_t *p)
{
    int xa = p->x0 > t->x0 ? p->x0 : t->x0, xb = p->x1 < t->x0 + t->n ? p->x1 : t->x0 + t->n;
    int ya = p->y0 > t->y0 ? p->y0 : t->y0, yb = p->y1 < t->y0 + t->n ? p->y1 : t->y0 + t->n;
    if (l->ring) {
        /* a ring: the ghost ball */
        float rad = l->x1, hw = l->w * 0.5f;
        for (int y = ya; y < yb; y++) {
            float dy = (float)y + 0.5f - l->y0;
            uint16_t *cp = t->col + (y - t->y0) * t->n;
            for (int x = xa; x < xb; x++) {
                float dx = (float)x + 0.5f - l->x0;
                float d = fabsf(sqrtf(dx * dx + dy * dy) - rad);
                float cov = hw + 0.5f - d;
                if (cov <= 0) continue;
                if (cov > 1) cov = 1;
                cp[x - t->x0] = blend(cp[x - t->x0], l->color, (int)(cov * (float)l->alpha));
            }
        }
        return;
    }
    float ex = l->x1 - l->x0, ey = l->y1 - l->y0, l2 = ex * ex + ey * ey;
    float hw = l->w * 0.5f;
    for (int y = ya; y < yb; y++) {
        float py = (float)y + 0.5f;
        uint16_t *cp = t->col + (y - t->y0) * t->n;
        for (int x = xa; x < xb; x++) {
            float px = (float)x + 0.5f;
            float k = l2 > 0 ? ((px - l->x0) * ex + (py - l->y0) * ey) / l2 : 0;
            k = bi_clampf(k, 0, 1);
            float dx = l->x0 + ex * k - px, dy = l->y0 + ey * k - py;
            float d = sqrtf(dx * dx + dy * dy);
            float cov = hw + 0.5f - d;
            if (cov <= 0) continue;
            if (cov > 1) cov = 1;
            cp[x - t->x0] = blend(cp[x - t->x0], l->color, (int)(cov * (float)l->alpha));
        }
    }
}

static inline float pow48(float x)
{
    float x2 = x * x, x3 = x2 * x, x6 = x3 * x3, x12 = x6 * x6, x24 = x12 * x12;
    return x24 * x24;
}

static void draw_ball(const bi_render_t *r, const bi_bdraw_t *b, tile_t *t, const bi_part_t *p)
{
    int xa = p->x0 > t->x0 ? p->x0 : t->x0, xb = p->x1 < t->x0 + t->n ? p->x1 : t->x0 + t->n;
    int ya = p->y0 > t->y0 ? p->y0 : t->y0, yb = p->y1 < t->y0 + t->n ? p->y1 : t->y0 + t->n;
    const float R = r->R, iR = 1.0f / R, f = r->f, inv_f = 1.0f / f;
    const float sr2 = b->sr * b->sr, isr = 0.5f / b->sr;
    const float ar = (float)((b->albedo >> 16) & 255), ag = (float)((b->albedo >> 8) & 255), ab = (float)(b->albedo & 255);
    const float br = (float)((b->band >> 16) & 255), bg = (float)((b->band >> 8) & 255), bb = (float)(b->band & 255);
    const float cr = (float)((r->cloth_rgb >> 16) & 255), cg = (float)((r->cloth_rgb >> 8) & 255), cb = (float)(r->cloth_rgb & 255);
    const uint8_t *dig = b->num ? r->digits + b->num * BI_DG * BI_DG : NULL;
    const float *m = b->m;
    for (int y = ya; y < yb; y++) {
        float py = (float)y + 0.5f;
        float dy = (py - r->pcy) * inv_f;
        float oy = py - b->sy;
        uint16_t *cp = t->col + (y - t->y0) * t->n;
        uint16_t *zp = t->z + (y - t->y0) * t->n;
        for (int x = xa; x < xb; x++) {
            float px = (float)x + 0.5f;
            float ox = px - b->sx;
            float rr = ox * ox + oy * oy;
            float cov = (sr2 - rr) * isr + 0.5f;
            if (cov <= 0) continue;
            if (cov > 1) cov = 1;
            float dx = (px - r->pcx) * inv_f;
            float bq = dx * b->cx + dy * b->cy + b->cz;
            float aq = dx * dx + dy * dy + 1.0f;
            float disc = bq * bq - aq * b->c2;
            if (disc < 0) disc = 0;
            float tt = (bq - sqrtf(disc)) / aq;
            if (tt <= NEAR) continue;
            int zv = (int)(DK / tt);
            int i = x - t->x0;
            if (zv <= (int)zp[i]) continue;
            float nx = (dx * tt - b->cx) * iR, ny = (dy * tt - b->cy) * iR, nz = (tt - b->cz) * iR;
            /* the colour on the ball where this is */
            float lx = m[0] * nx + m[1] * ny + m[2] * nz;
            float ly = m[3] * nx + m[4] * ny + m[5] * nz;
            float lz = m[6] * nx + m[7] * ny + m[8] * nz;
            float sr_ = ar, sg_ = ag, sb_ = ab;
            if (b->kind == 2 && fabsf(lz) < 0.52f) {
                sr_ = br;
                sg_ = bg;
                sb_ = bb;
            }
            if (b->kind && fabsf(lx) > 0.80f) {
                /* the number's circle */
                sr_ = 244;
                sg_ = 240;
                sb_ = 228;
                if (dig) {
                    float s = lx > 0 ? 1.0f : -1.0f;
                    float u = ly * s * 0.88f + 0.5f, v = -lz * 0.88f + 0.5f;
                    int ux = (int)(u * (float)BI_DG), vy = (int)(v * (float)BI_DG);
                    if (ux >= 0 && ux < BI_DG && vy >= 0 && vy < BI_DG) {
                        float k = (float)dig[vy * BI_DG + ux] * (1.0f / 255.0f);
                        sr_ += (24 - sr_) * k;
                        sg_ += (22 - sg_) * k;
                        sb_ += (22 - sb_) * k;
                    }
                }
            }
            /* light: the bulbs, the room above and the cloth below */
            float upd = nx * b->up[0] + ny * b->up[1] + nz * b->up[2];
            float amb = 0.27f + 0.12f * upd;
            float dif = 0, spc = 0;
            for (int k = 0; k < 3; k++) {
                float d = nx * b->l[k][0] + ny * b->l[k][1] + nz * b->l[k][2];
                if (d > 0) dif += d;
                float h = nx * b->h[k][0] + ny * b->h[k][1] + nz * b->h[k][2];
                if (h > 0.6f) spc += pow48(h);
            }
            float lit = amb + dif * 0.38f;
            float bounce = upd < 0 ? -upd * 0.16f : 0;
            float R8 = sr_ * lit + cr * bounce + spc * 210.0f;
            float G8 = sg_ * lit + cg * bounce + spc * 210.0f;
            float B8 = sb_ * lit + cb * bounce + spc * 200.0f;
            int ir = (int)R8, ig = (int)G8, ib = (int)B8;
            ir = ir > 255 ? 255 : ir;
            ig = ig > 255 ? 255 : ig;
            ib = ib > 255 ? 255 : ib;
            uint32_t rgb = (uint32_t)((ir << 16) | (ig << 8) | ib);
            if (cov >= 1) {
                cp[i] = (uint16_t)(((ir >> 3) << 11) | ((ig >> 2) << 5) | (ib >> 3));
                zp[i] = (uint16_t)(zv > 65535 ? 65535 : zv);
            } else {
                cp[i] = blend(cp[i], rgb, (int)(cov * 256.0f));
            }
        }
    }
}

static void draw_sprite(const bi_item_t *it, tile_t *t)
{
    const bi_sprite_t *s = it->spr;
    int xa = it->fx0 > t->x0 ? it->fx0 : t->x0, xb = it->fx1 < t->x0 + t->n ? it->fx1 : t->x0 + t->n;
    int ya = it->fy0 > t->y0 ? it->fy0 : t->y0, yb = it->fy1 < t->y0 + t->n ? it->fy1 : t->y0 + t->n;
    for (int y = ya; y < yb; y++) {
        const uint32_t *sp = s->px + (y - it->sy) * s->w;
        uint16_t *cp = t->col + (y - t->y0) * t->n;
        for (int x = xa; x < xb; x++) {
            uint32_t c = sp[x - it->sx];
            int a = (int)(c >> 24);
            if (!a) continue;
            a = a * it->alpha / 255;
            a += a >> 7;
            int i = x - t->x0;
            if (a >= 256) cp[i] = (uint16_t)((((c >> 19) & 31) << 11) | (((c >> 10) & 63) << 5) | ((c >> 3) & 31));
            else cp[i] = blend(cp[i], c & 0xFFFFFF, a);
        }
    }
}

static void draw_fill(const bi_item_t *it, tile_t *t)
{
    int xa = it->fx0 > t->x0 ? it->fx0 : t->x0, xb = it->fx1 < t->x0 + t->n ? it->fx1 : t->x0 + t->n;
    int ya = it->fy0 > t->y0 ? it->fy0 : t->y0, yb = it->fy1 < t->y0 + t->n ? it->fy1 : t->y0 + t->n;
    float rad = (float)it->rad;
    float cx0 = (float)it->fx0 + rad, cx1 = (float)it->fx1 - rad, cy0 = (float)it->fy0 + rad, cy1 = (float)it->fy1 - rad;
    for (int y = ya; y < yb; y++) {
        float py = (float)y + 0.5f;
        uint16_t *cp = t->col + (y - t->y0) * t->n;
        for (int x = xa; x < xb; x++) {
            float px = (float)x + 0.5f;
            float cov = 1;
            if (rad > 0) {
                float qx = px < cx0 ? cx0 - px : px > cx1 ? px - cx1 : 0;
                float qy = py < cy0 ? cy0 - py : py > cy1 ? py - cy1 : 0;
                if (qx > 0 || qy > 0) {
                    cov = rad + 0.5f - sqrtf(qx * qx + qy * qy);
                    if (cov <= 0) continue;
                    if (cov > 1) cov = 1;
                }
            }
            int i = x - t->x0;
            cp[i] = blend(cp[i], it->color, (int)(cov * (float)it->alpha));
        }
    }
}

static void draw_disc(const bi_item_t *it, tile_t *t, bool ring)
{
    int xa = it->fx0 > t->x0 ? it->fx0 : t->x0, xb = it->fx1 < t->x0 + t->n ? it->fx1 : t->x0 + t->n;
    int ya = it->fy0 > t->y0 ? it->fy0 : t->y0, yb = it->fy1 < t->y0 + t->n ? it->fy1 : t->y0 + t->n;
    for (int y = ya; y < yb; y++) {
        float dy = (float)y + 0.5f - it->cy;
        uint16_t *cp = t->col + (y - t->y0) * t->n;
        for (int x = xa; x < xb; x++) {
            float dx = (float)x + 0.5f - it->cx;
            float d = sqrtf(dx * dx + dy * dy);
            float cov = ring ? it->cw * 0.5f + 0.5f - fabsf(d - it->cr) : it->cr + 0.5f - d;
            if (cov <= 0) continue;
            if (cov > 1) cov = 1;
            int i = x - t->x0;
            cp[i] = blend(cp[i], it->color, (int)(cov * (float)it->alpha));
        }
    }
}

static bool overlaps(const bi_part_t *p, const tile_t *t)
{
    return p->x0 < t->x0 + t->n && p->x1 > t->x0 && p->y0 < t->y0 + t->n && p->y1 > t->y0;
}

static void draw_item(const bi_render_t *r, const bi_item_t *it, tile_t *t)
{
    switch (it->type) {
    case IT_SHADOWS:
        for (int k = 0; k < it->np; k++) {
            const bi_part_t *p = &r->part[it->p0 + k];
            if (overlaps(p, t)) draw_shadow(r, &r->sh[p->ref], t, p);
        }
        break;
    case IT_AIM:
        for (int k = 0; k < it->np; k++) {
            const bi_part_t *p = &r->part[it->p0 + k];
            if (overlaps(p, t)) draw_line(&r->line[p->ref], t, p);
        }
        break;
    case IT_BALLS:
        for (int k = 0; k < it->np; k++) {
            const bi_part_t *p = &r->part[it->p0 + k];
            if (overlaps(p, t)) draw_ball(r, &r->ball[p->ref], t, p);
        }
        break;
    case IT_CUE: {
        rt_t rt = { t->col, t->z, t->n, t->x0, t->y0, t->x0, t->y0, t->x0 + t->n, t->y0 + t->n, r->noise };
        for (int k = 0; k < it->np; k++) {
            const bi_part_t *p = &r->part[it->p0 + k];
            if (overlaps(p, t)) fill_tri(&rt, &r->cue[p->ref]);
        }
        break;
    }
    case IT_SPRITE: draw_sprite(it, t); break;
    case IT_FILL: draw_fill(it, t); break;
    case IT_DISC: draw_disc(it, t, false); break;
    case IT_RING: draw_disc(it, t, true); break;
    }
}

/* ---- composing ---------------------------------------------------------------------------------------- */

static void tile_run(bi_render_t *r, int tx, int ty)
{
    const int n = r->ts, W = r->W;
    int ti = ty * BI_TW + tx;
    uint32_t m = r->tmask[ti];
    int x0 = tx * n, y0 = ty * n;
    uint16_t *dst = r->dst + y0 * r->dst_stride + x0;
    const uint16_t *bc = r->bg_col[r->lo] + y0 * W + x0;
    const uint16_t *bz = r->bg_z[r->lo] + y0 * W + x0;
    if (!m) {
        if (r->hud_only || r->in_place) return;
        for (int y = 0; y < n; y++) memcpy(dst + y * r->dst_stride, bc + y * W, (size_t)n * 2);
        return;
    }
    uint16_t col[256], z[256];
    for (int y = 0; y < n; y++) {
        if (r->hud_only) {
            memcpy(col + y * n, dst + y * r->dst_stride, (size_t)n * 2);
        } else {
            memcpy(col + y * n, bc + y * W, (size_t)n * 2);
            memcpy(z + y * n, bz + y * W, (size_t)n * 2);
        }
    }
    tile_t t = { col, z, x0, y0, n };
    for (int i = 0; i < r->nit; i++) {
        if (m & (1u << i)) draw_item(r, &r->it[i], &t);
    }
    for (int y = 0; y < n; y++) memcpy(dst + y * r->dst_stride, col + y * n, (size_t)n * 2);
}

static void compose_part(void *arg, int part)
{
    bi_render_t *r = (bi_render_t *)arg;
    int cnt = 0;
    for (int ty = part; ty < BI_TH; ty += 2) {
        for (int tx = 0; tx < BI_TW; tx++) {
            int ti = ty * BI_TW + tx;
            if (r->dst_hash && !r->dst_full && r->dst_hash[ti] == r->thash[ti]) continue;
            tile_run(r, tx, ty);
            if (r->dst_hash) r->dst_hash[ti] = r->thash[ti];
            cnt++;
        }
    }
    r->tiles[part] = cnt;
}

static int add_part(bi_render_t *r, float x0, float y0, float x1, float y1, uint32_t hash, int ref)
{
    if (r->npart >= BI_MAXPART) return -1;
    int ix0 = (int)floorf(x0), iy0 = (int)floorf(y0), ix1 = (int)ceilf(x1), iy1 = (int)ceilf(y1);
    if (ix0 < 0) ix0 = 0;
    if (iy0 < 0) iy0 = 0;
    if (ix1 > r->W) ix1 = r->W;
    if (iy1 > r->H) iy1 = r->H;
    if (ix0 >= ix1 || iy0 >= iy1) return -1;
    bi_part_t *p = &r->part[r->npart];
    p->x0 = (int16_t)ix0;
    p->y0 = (int16_t)iy0;
    p->x1 = (int16_t)ix1;
    p->y1 = (int16_t)iy1;
    p->hash = hash;
    p->ref = ref;
    return r->npart++;
}

static bi_item_t *new_item(bi_render_t *r, int type)
{
    if (r->nit >= BI_MAXIT) return NULL;
    bi_item_t *it = &r->it[r->nit++];
    memset(it, 0, sizeof *it);
    it->type = (uint8_t)type;
    it->p0 = r->npart;
    return it;
}

static int cmp_ball(const void *a, const void *b)
{
    float x = ((const bi_bdraw_t *)a)->depth, y = ((const bi_bdraw_t *)b)->depth;
    return x < y ? 1 : x > y ? -1 : 0;
}

/* the frame's items from what was added */
static void assemble(bi_render_t *r, bool with_hud, bool only_hud)
{
    r->nit = 0;
    r->npart = 0;
    if (!only_hud) {
        bi_item_t *it = new_item(r, IT_SHADOWS);
        for (int i = 0; i < r->nsh; i++) {
            const bi_shadow_t *h = &r->sh[i];
            float mnx = 1e9f, mny = 1e9f, mxx = -1e9f, mxy = -1e9f;
            bool ok = true;
            for (int k = 0; k < 4; k++) {
                float sx, sy;
                float wx = h->wx + ((k & 1) ? h->r : -h->r), wy = h->wy + ((k & 2) ? h->r * 1.4f : -h->r * 1.4f);
                if (!bi_project(r, wx, wy, 0, &sx, &sy)) {
                    ok = false;
                    break;
                }
                mnx = bi_minf(mnx, sx);
                mxx = bi_maxf(mxx, sx);
                mny = bi_minf(mny, sy);
                mxy = bi_maxf(mxy, sy);
            }
            if (!ok) continue;
            uint32_t hh = hmix(hmix(hmix(0x5AD0u, fbits(h->wx)), fbits(h->wy)), fbits(h->k));
            add_part(r, mnx, mny, mxx + 1, mxy + 1, hh, i);
        }
        it->np = r->npart - it->p0;
        it = new_item(r, IT_AIM);
        for (int i = 0; i < r->nline; i++) {
            const bi_line_t *l = &r->line[i];
            float x0, y0, x1, y1;
            if (l->ring) {
                x0 = l->x0 - l->x1 - l->w - 1;
                x1 = l->x0 + l->x1 + l->w + 2;
                y0 = l->y0 - l->x1 - l->w - 1;
                y1 = l->y0 + l->x1 + l->w + 2;
            } else {
                x0 = bi_minf(l->x0, l->x1) - l->w - 1;
                x1 = bi_maxf(l->x0, l->x1) + l->w + 2;
                y0 = bi_minf(l->y0, l->y1) - l->w - 1;
                y1 = bi_maxf(l->y0, l->y1) + l->w + 2;
            }
            uint32_t hh = hmix(hmix(hmix(hmix(0xA13u, fbits(l->x0)), fbits(l->y0)), fbits(l->x1)), fbits(l->y1) ^ l->color);
            /* long lines: in pieces, so their parts stay near them */
            int pieces = l->ring ? 1 : (int)(sqrtf((l->x1 - l->x0) * (l->x1 - l->x0) + (l->y1 - l->y0) * (l->y1 - l->y0)) / 48.0f) + 1;
            if (pieces == 1) {
                add_part(r, x0, y0, x1, y1, hh, i);
            } else {
                for (int k = 0; k < pieces; k++) {
                    float a = (float)k / pieces, b = (float)(k + 1) / pieces;
                    float ax = l->x0 + (l->x1 - l->x0) * a, ay = l->y0 + (l->y1 - l->y0) * a;
                    float bx = l->x0 + (l->x1 - l->x0) * b, by = l->y0 + (l->y1 - l->y0) * b;
                    add_part(r, bi_minf(ax, bx) - l->w - 1, bi_minf(ay, by) - l->w - 1, bi_maxf(ax, bx) + l->w + 2,
                             bi_maxf(ay, by) + l->w + 2, hh, i);
                }
            }
        }
        it->np = r->npart - it->p0;
        qsort(r->ball, (size_t)r->nball, sizeof r->ball[0], cmp_ball);
        it = new_item(r, IT_BALLS);
        for (int i = 0; i < r->nball; i++) {
            const bi_bdraw_t *b = &r->ball[i];
            uint32_t hh = hmix(hmix(hmix(0xB411u, fbits(b->cx)), fbits(b->cy)), fbits(b->cz));
            hh = hmix(hmix(hh, fbits(b->m[0] + b->m[4] * 3.0f)), fbits(b->m[2] - b->m[7]));
            add_part(r, b->sx - b->sr - 1.5f, b->sy - b->sr - 1.5f, b->sx + b->sr + 2.5f, b->sy + b->sr + 2.5f, hh, i);
        }
        it->np = r->npart - it->p0;
        it = new_item(r, IT_CUE);
        uint32_t ch = 0xC0E;
        for (int i = 0; i < r->ncue; i++) ch = hmix(ch, fbits(r->cue[i].x0 + r->cue[i].y1 * 7.0f));
        for (int i = 0; i < r->ncue; i++) {
            const bi_tri_t *c = &r->cue[i];
            add_part(r, c->bx0, c->by0, c->bx1, c->by1, ch, i);
        }
        it->np = r->npart - it->p0;
    }
    if (with_hud) {
        for (int i = 0; i < s_nhud && r->nit < BI_MAXIT; i++) {
            bi_item_t *it = &r->it[r->nit++];
            *it = s_hud[i];
            it->p0 = r->npart;
            uint32_t hh = hmix(hmix(hmix(0x4D0u + it->type, (uint32_t)it->fx0 | ((uint32_t)it->fy0 << 16)),
                                    (uint32_t)it->fx1 | ((uint32_t)it->fy1 << 16)),
                               it->color ^ ((uint32_t)it->alpha << 24) ^ (it->spr ? it->spr->gen * 2654435761u : 0));
            hh = hmix(hh, fbits(it->cx) ^ fbits(it->cy * 3.0f) ^ fbits(it->cr));
            add_part(r, it->fx0, it->fy0, it->fx1, it->fy1, hh, 0);
            it->np = r->npart - it->p0;
        }
    }
    /* the tiles: who is on each, and a hash of it */
    uint32_t base = hmix(r->bg_gen * 2654435761u, (uint32_t)r->lo + (only_hud ? 77u : 0u));
    for (int i = 0; i < BI_NT; i++) {
        r->tmask[i] = 0;
        r->thash[i] = base;
    }
    const int n = r->ts;
    for (int i = 0; i < r->nit; i++) {
        const bi_item_t *it = &r->it[i];
        for (int k = 0; k < it->np; k++) {
            const bi_part_t *p = &r->part[it->p0 + k];
            int tx0 = p->x0 / n, ty0 = p->y0 / n, tx1 = (p->x1 - 1) / n, ty1 = (p->y1 - 1) / n;
            for (int ty = ty0; ty <= ty1; ty++) {
                for (int tx = tx0; tx <= tx1; tx++) {
                    int ti = ty * BI_TW + tx;
                    r->tmask[ti] |= 1u << i;
                    r->thash[ti] = hmix(r->thash[ti], p->hash);
                }
            }
        }
    }
}

int bi_render_end(bi_render_t *r, uint16_t *dst, int stride, uint32_t *hash, bool full)
{
    assemble(r, !r->lo, false);
    /* no buffer: over the background itself (a moving camera draws it again
     * next frame anyway), which saves copying it */
    r->in_place = dst == NULL;
    if (r->in_place) {
        dst = r->bg_col[r->lo];
        stride = r->W;
        hash = NULL;
        full = true;
    }
    r->dst = dst;
    r->dst_stride = stride;
    r->dst_hash = hash;
    r->dst_full = full;
    r->hud_only = false;
    r->tiles[0] = r->tiles[1] = 0;
    if (!r->split || !r->split(compose_part, r)) {
        compose_part(r, 0);
        compose_part(r, 1);
    }
    if (r->in_place) {
        r->bg_valid[r->lo] = false;
        r->in_place = false;
    }
    return r->tiles[0] + r->tiles[1];
}

int bi_render_hud_over(bi_render_t *r, uint16_t *dst, int stride)
{
    /* the HUD is in full-size pixels */
    int lo = r->lo;
    r->lo = 0;
    r->W = BI_SW;
    r->H = BI_SH;
    r->ts = 16;
    assemble(r, true, true);
    r->dst = dst;
    r->dst_stride = stride;
    r->dst_hash = NULL;
    r->dst_full = true;
    r->hud_only = true;
    r->tiles[0] = r->tiles[1] = 0;
    if (!r->split || !r->split(compose_part, r)) {
        compose_part(r, 0);
        compose_part(r, 1);
    }
    r->hud_only = false;
    r->lo = lo;
    return r->tiles[0] + r->tiles[1];
}

void bi_upscale(const uint16_t *src, int lo, uint16_t *dst, int dst_stride)
{
    const int k = 1 << lo, w = BI_SW >> lo, h = BI_SH >> lo;
    for (int y = 0; y < h; y++) {
        const uint16_t *a = src + y * w;
        uint16_t *d = dst + (k * y) * dst_stride;
        for (int x = 0; x < w; x++) {
            uint16_t c = a[x];
            for (int i = 0; i < k; i++) d[k * x + i] = c;
        }
        for (int i = 1; i < k; i++) memcpy(dst + (k * y + i) * dst_stride, d, (size_t)BI_SW * 2);
    }
}
