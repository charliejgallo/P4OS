/*
 * KARTS - the 3D (see kt_render.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "kt_render.h"
#include "kt_mem.h"
#include "kt_tex.h"

#include <math.h>
#include <string.h>

int   ktr_mode = KTR_BANDS | KTR_NEAR | KTR_PVS | KTR_LOD;
float ktr_sin_tab[1024];

#define MAXW      640
#define TRI_CAP   14400             /* a split screen with the four karts together takes 13600 */
#define SCRATCH   2048          /* vertices of the biggest mesh */
#define ITEM_CAP  (KT_ITEMS * KT_VIEWS)
#define BAND_CAP  64

/* a vertex on the frame, with what goes across the triangle */
typedef struct {
    float x, y, iz;
    float u, v, l, b;
} sv_t;

/* a triangle ready to be drawn: its edges, and its planes from the frame's
 * corner. The texture's and the light's are over the depth. */
typedef struct {
    float   lx, ls, ay;         /* the long edge, from the top corner */
    float   tx, ts;             /* the short one of the top, from the same corner */
    float   bx, bs, my;         /* and the one of the bottom, from the middle one */
    int16_t ya, ym, yb;
    uint8_t left;               /* the long edge is the left one */
    uint8_t mesh;               /* a mesh's: one colour, its light across */
    uint8_t mat;                /* the texture, or the colour */
    uint8_t fog;
    float   i0, ix, iy;
    float   l0, lx1, ly;
    float   u0, ux, uy;
    float   v0, vx, vy;
    float   b0, bx1, by;
    float   k;                  /* texels a pixel, squared, at depth 1: times depth cubed */
} tri_t;

typedef struct {
    int32_t first;              /* in s_tri; a core fills from the front, the other from the back */
    int16_t n;
    int8_t  step;
    uint8_t ba, bb;             /* the bands it is in */
} range_t;

typedef struct {
    sv_t     sv[SCRATCH];
    float    d[SCRATCH];
    uint32_t px, tris, verts, dropped, items, us_over, us_sky, bands;
    int      ntri;
} core_t;

static tri_t   *s_tri;
static uint8_t *s_ba, *s_bb;            /* each triangle's bands, apart: a band looks at all of them */
static range_t *s_range;
static core_t  *s_core[2];
static uint16_t *s_z[2], *s_zfast[2], *s_zfull;
static uint16_t *s_skyx[KT_VIEWS][2];   /* the sky's column of each of the view's */
static int      s_skyw[KT_VIEWS];
static float    s_skyf[KT_VIEWS];
static kt_split_fn s_split;
static float    s_sun[3] = { 0.4f, 0.3f, 0.86f };
static int      s_maxh;
static float    s_rec[17];

static struct {
    kt_scene_t *const *sc;
    int       n;
    uint16_t *out;
    int       W, H;
    kt_over_fn over;
    void     *arg;
    int       base[KT_VIEWS + 1];       /* where each view's items begin in s_range */
    int       bh;                       /* rows a band */
    int       nband;
    struct { int16_t view, y0, y1; } band[BAND_CAP];
    int       next;                     /* the counter both cores take from */
} F;

float ktr_time;                         /* seconds, for the sea (the app sets it) */
float ktr_sea_speed = 1;

bool ktr_init(int maxW, int maxH)
{
    if (maxW > MAXW) return false;
    s_maxh = maxH;
    for (int i = 0; i < 1024; i++) ktr_sin_tab[i] = sinf((float)i * (6.2831853f / 1024));
    for (int i = 1; i <= 16; i++) s_rec[i] = 1.0f / (float)i;
    s_tri = kt_malloc(sizeof(tri_t) * TRI_CAP);
    s_ba = kt_malloc(TRI_CAP);
    s_bb = kt_malloc(TRI_CAP);
    s_range = kt_malloc(sizeof(range_t) * ITEM_CAP);
    bool ok = s_tri && s_ba && s_bb && s_range;
    for (int i = 0; i < 2; i++) {
        s_core[i] = kt_calloc(sizeof(core_t));
        s_z[i] = kt_malloc(KT_BAND * MAXW * 2);
        ok = ok && s_core[i] && s_z[i];
    }
    for (int v = 0; v < KT_VIEWS; v++) {
        s_skyx[v][0] = kt_malloc(MAXW * 4);
        s_skyx[v][1] = s_skyx[v][0] ? s_skyx[v][0] + MAXW : NULL;
        s_skyw[v] = 0;
        ok = ok && s_skyx[v][0];
    }
    if (!ok) ktr_free();
    return ok;
}

void ktr_free(void)
{
    kt_free(s_tri);
    kt_free(s_ba);
    kt_free(s_bb);
    kt_free(s_range);
    kt_free(s_zfull);
    s_tri = NULL;
    s_ba = s_bb = NULL;
    s_range = NULL;
    s_zfull = NULL;
    for (int i = 0; i < 2; i++) {
        kt_free(s_core[i]);
        kt_free(s_z[i]);
        if (s_zfast[i]) kt_free_fast(s_zfast[i]);
        s_core[i] = NULL;
        s_z[i] = s_zfast[i] = NULL;
    }
    for (int v = 0; v < KT_VIEWS; v++) {
        kt_free(s_skyx[v][0]);
        s_skyx[v][0] = s_skyx[v][1] = NULL;
    }
}

void ktr_set_split(kt_split_fn split)
{
    s_split = split;
}

void ktr_sun(const float dir[3])
{
    memcpy(s_sun, dir, sizeof s_sun);
}

bool ktr_scene_alloc(kt_scene_t *s)
{
    memset(s, 0, sizeof *s);
    s->item = kt_malloc(sizeof(kt_item_t) * KT_ITEMS);
    s->flat = kt_malloc(sizeof(kt_flat_t) * KT_FLATS);
    s->disc = kt_malloc(sizeof(kt_disc_t) * KT_DISCS);
    if (s->item && s->flat && s->disc) return true;
    ktr_scene_free(s);
    return false;
}

void ktr_scene_free(kt_scene_t *s)
{
    kt_free(s->item);
    kt_free(s->flat);
    kt_free(s->disc);
    memset(s, 0, sizeof *s);
}

/* --------------------------------------------------------------------------
 * The view
 * -------------------------------------------------------------------------- */
void ktr_view(const kt_cam_t *cam, int x0, int y0, int w, int h, kt_view_t *v)
{
    v->cx = cam->x;
    v->cy = cam->y;
    v->cz = cam->z;
    v->fx = cosf(cam->yaw);
    v->fy = sinf(cam->yaw);
    v->rx = v->fy;
    v->ry = -v->fx;
    v->yaw = cam->yaw;
    v->f = (float)w * 0.5f / cam->tanfov;
    v->hor = (float)y0 + (float)h * 0.5f + v->f * tanf(cam->pitch);
    v->cxo = (float)x0 + (float)w * 0.5f;
    v->x0 = x0;
    v->y0 = y0;
    v->x1 = x0 + w;
    v->y1 = y0 + h;
    v->kx = cam->tanfov * 1.02f;
}

bool ktr_project(const kt_view_t *v, float x, float y, float z, float *sx, float *sy, float *depth)
{
    float dx = x - v->cx, dy = y - v->cy;
    float d = dx * v->fx + dy * v->fy;
    if (d < KT_ZNEAR) return false;
    float iz = 1.0f / d;
    *sx = v->cxo + (dx * v->rx + dy * v->ry) * v->f * iz;
    *sy = v->hor - (z - v->cz) * v->f * iz;
    *depth = d;
    return true;
}

static inline int fog_step(float d)
{
    int f = (int)((d - KT_FOG0) * ((KX_FOGS - 1) / (KT_FOG1 - KT_FOG0)) + 0.5f);
    return f < 0 ? 0 : f > KX_FOGS - 1 ? KX_FOGS - 1 : f;
}

/* the same with half a step more in every other row: the steps blend */
static inline int fog_row(float d, int y)
{
    int f = (int)((d - KT_FOG0) * ((KX_FOGS - 1) / (KT_FOG1 - KT_FOG0)) + ((y & 1) ? 0.75f : 0.25f));
    return f < 0 ? 0 : f > KX_FOGS - 1 ? KX_FOGS - 1 : f;
}

/* A sliver's planes, taken to the ends of a row, may give any number at all:
 * the nearest integer there is. The board's own instruction does so; in C it
 * is not defined */
static inline int32_t sat(float v)
{
#if defined(__riscv)
    int32_t i;
    __asm__("fcvt.w.s %0, %1, rtz" : "=r"(i) : "f"(v));
    return i;
#else
    return v >= 2147483520.0f ? 2147483520 : v <= -2147483520.0f ? -2147483520 : v == v ? (int32_t)v : 0;
#endif
}

static inline int ceil_px(float v)      /* the first pixel whose centre is at or after v */
{
    float c = v - 0.5f;
    int i = (int)c;
    return (float)i < c ? i + 1 : i;
}

/* --------------------------------------------------------------------------
 * The geometry
 * -------------------------------------------------------------------------- */
typedef struct {
    const kt_view_t *v;
    core_t  *c;
    range_t *r;
    int      core, bands_y0, bh;
    uint8_t  mesh, mat, fog, bias;
} geo_t;

static void setup(geo_t *g, const sv_t *a, const sv_t *b, const sv_t *c, bool ds)
{
    const kt_view_t *v = g->v;
    float area = (b->x - a->x) * (c->y - a->y) - (c->x - a->x) * (b->y - a->y);
    if (area >= 0) {
        if (!ds || area < 1e-4f) return;
    } else if (area > -1e-4f) {
        return;
    }
    float mnx = a->x < b->x ? a->x : b->x, mxx = a->x > b->x ? a->x : b->x;
    if (c->x < mnx) mnx = c->x;
    if (c->x > mxx) mxx = c->x;
    if (mxx <= (float)v->x0 || mnx >= (float)v->x1) return;

    /* the corners by height */
    const sv_t *p = a, *q = b, *r = c, *t;
    if (q->y < p->y) { t = p; p = q; q = t; }
    if (r->y < p->y) { t = p; p = r; r = t; }
    if (r->y < q->y) { t = q; q = r; r = t; }
    if (r->y <= (float)v->y0 || p->y >= (float)v->y1) return;
    int ya = p->y <= (float)v->y0 ? v->y0 : ceil_px(p->y);
    int yb = r->y >= (float)v->y1 ? v->y1 : ceil_px(r->y);
    if (ya < v->y0) ya = v->y0;
    if (yb > v->y1) yb = v->y1;
    if (ya >= yb) return;
    /* between two columns of centres there is nothing to draw */
    if (mxx - mnx < 1.0f && ceil_px(mnx) >= ceil_px(mxx)) return;

    core_t *k = g->c;
    if (s_core[0]->ntri + s_core[1]->ntri >= TRI_CAP - 8) {
        k->dropped++;
        return;
    }
    int at = g->core ? TRI_CAP - 1 - k->ntri : k->ntri;
    k->ntri++;
    if (g->r->n == 0) g->r->first = at;
    g->r->n++;
    int ba = (ya - v->y0) / g->bh, bb = (yb - 1 - v->y0) / g->bh;
    s_ba[at] = (uint8_t)ba;
    s_bb[at] = (uint8_t)bb;
    if (ba < g->r->ba) g->r->ba = (uint8_t)ba;
    if (bb > g->r->bb) g->r->bb = (uint8_t)bb;

    tri_t *o = &s_tri[at];
    float ym = q->y;
    o->ya = (int16_t)ya;
    o->yb = (int16_t)yb;
    int m = ym <= (float)ya ? ya : ym >= (float)yb ? yb : ceil_px(ym);
    o->ym = (int16_t)m;
    float hl = r->y - p->y, ht = q->y - p->y, hb = r->y - q->y;
    o->ay = p->y;
    o->my = ym;
    o->lx = p->x;
    o->ls = (r->x - p->x) / hl;
    o->tx = p->x;
    o->ts = ht > 0 ? (q->x - p->x) / ht : 0;
    o->bx = q->x;
    o->bs = hb > 0 ? (r->x - q->x) / hb : 0;
    /* which side of the long edge the middle corner is */
    o->left = ((r->x - p->x) * ht - (q->x - p->x) * hl) < 0;

    float inv = 1.0f / area;
    float e1x = b->x - a->x, e1y = b->y - a->y, e2x = c->x - a->x, e2y = c->y - a->y;
#define PLANE(P0, PX, PY, A, B, C) do { \
        float d1 = (B) - (A), d2 = (C) - (A); \
        PX = (d1 * e2y - d2 * e1y) * inv; \
        PY = (d2 * e1x - d1 * e2x) * inv; \
        P0 = (A) - PX * a->x - PY * a->y; \
    } while (0)
    PLANE(o->i0, o->ix, o->iy, a->iz, b->iz, c->iz);
    o->mesh = g->mesh;
    o->mat = g->mat;
    o->fog = g->fog;
    if (g->mesh) {
        PLANE(o->l0, o->lx1, o->ly, a->l, b->l, c->l);
        return;
    }
    PLANE(o->l0, o->lx1, o->ly, a->l * a->iz, b->l * b->iz, c->l * c->iz);
    float sd = (float)(1 << kx_tex[g->mat].wl);
    PLANE(o->u0, o->ux, o->uy, a->u * a->iz * sd, b->u * b->iz * sd, c->u * c->iz * sd);
    PLANE(o->v0, o->vx, o->vy, a->v * a->iz * sd, b->v * b->iz * sd, c->v * c->iz * sd);
    if (g->mat == KX_GROUND) PLANE(o->b0, o->bx1, o->by, a->b * a->iz, b->b * b->iz, c->b * c->iz);
    /* the texture's area under a pixel is this times the depth cubed: the
     * determinant of the three planes */
    float det = o->i0 * (o->ux * o->vy - o->uy * o->vx) - o->u0 * (o->ix * o->vy - o->iy * o->vx) + o->v0 * (o->ix * o->uy - o->iy * o->ux);
    o->k = det < 0 ? -det : det;
#undef PLANE
}

/* the point of an edge at the near plane; always from the end that is
 * behind, so the two triangles of an edge get the same one */
static void cut(const kt_view_t *v, const sv_t *in, float din, const float *pin, const sv_t *out, float dout, const float *pout, sv_t *o)
{
    float t = (KT_ZNEAR - dout) / (din - dout);
    float lat = pout[0] + (pin[0] - pout[0]) * t, up = pout[1] + (pin[1] - pout[1]) * t;
    o->iz = 1.0f / KT_ZNEAR;
    o->x = v->cxo + lat * v->f * o->iz;
    o->y = v->hor - up * v->f * o->iz;
    o->u = out->u + (in->u - out->u) * t;
    o->v = out->v + (in->v - out->v) * t;
    o->l = out->l + (in->l - out->l) * t;
    o->b = out->b + (in->b - out->b) * t;
}

/* a triangle with something behind the near plane; p: each corner's side and
 * height from the eye */
static void setup_cut(geo_t *g, const sv_t *s[3], const float d[3], const float p[3][2], bool ds)
{
    sv_t o[4];
    int n = 0;
    for (int i = 0; i < 3; i++) {
        int j = i == 2 ? 0 : i + 1;
        bool a = d[i] >= KT_ZNEAR, b = d[j] >= KT_ZNEAR;
        if (a) o[n++] = *s[i];
        if (a && !b) cut(g->v, s[i], d[i], p[i], s[j], d[j], p[j], &o[n++]);
        else if (b && !a) cut(g->v, s[j], d[j], p[j], s[i], d[i], p[i], &o[n++]);
    }
    for (int i = 2; i < n; i++) setup(g, &o[0], &o[i - 1], &o[i], ds);
}

static void geo_world(geo_t *g, const kt_item_t *it)
{
    const kt_view_t *v = g->v;
    const kt_wmesh_t *w = it->w;
    sv_t *sv = g->c->sv;
    float *d = g->c->d;
    bool any = false;
    g->c->verts += (uint32_t)w->nv;
    for (int i = 0; i < w->nv; i++) {
        const kt_wvtx_t *p = &w->v[i];
        float dx = p->x - v->cx, dy = p->y - v->cy;
        float dd = dx * v->fx + dy * v->fy;
        d[i] = dd;
        sv_t *o = &sv[i];
        o->u = (float)p->u * (1.0f / 256);
        o->v = (float)p->v * (1.0f / 256);
        o->l = (float)p->l;
        o->b = (float)p->b;
        if (dd >= KT_ZNEAR) {
            float iz = 1.0f / dd;
            o->iz = iz;
            iz *= v->f;
            o->x = v->cxo + (dx * v->rx + dy * v->ry) * iz;
            o->y = v->hor - (p->z - v->cz) * iz;
            any = true;
        }
    }
    if (!any) return;
    for (int i = 0; i < w->nt; i++) {
        const kt_wtri_t *t = &w->t[i];
        g->mat = t->tex;
        int near = (d[t->a] < KT_ZNEAR) + (d[t->b] < KT_ZNEAR) + (d[t->c] < KT_ZNEAR);
        if (near == 0) {
            setup(g, &sv[t->a], &sv[t->b], &sv[t->c], false);
        } else if (near < 3) {
            const uint8_t id[3] = { t->a, t->b, t->c };
            const sv_t *s[3];
            float dd[3], p[3][2];
            for (int j = 0; j < 3; j++) {
                const kt_wvtx_t *q = &w->v[id[j]];
                s[j] = &sv[id[j]];
                dd[j] = d[id[j]];
                p[j][0] = (q->x - v->cx) * v->rx + (q->y - v->cy) * v->ry;
                p[j][1] = q->z - v->cz;
            }
            setup_cut(g, s, dd, (const float (*)[2])p, false);
        }
    }
}

static void geo_mesh(geo_t *g, const kt_item_t *it)
{
    const kt_view_t *v = g->v;
    const kt_mesh_t *m = it->m;
    sv_t *sv = g->c->sv;
    float *d = g->c->d;
    /* the mesh's axes seen from the eye: depth, side, height */
    float ox = it->o[0] - v->cx, oy = it->o[1] - v->cy, oz = it->o[2] - v->cz;
    float Do = ox * v->fx + oy * v->fy, Lo = ox * v->rx + oy * v->ry;
    float Dx = it->ax[0] * v->fx + it->ax[1] * v->fy, Dy = it->ay[0] * v->fx + it->ay[1] * v->fy, Dz = it->az[0] * v->fx + it->az[1] * v->fy;
    float Lx = it->ax[0] * v->rx + it->ax[1] * v->ry, Ly = it->ay[0] * v->rx + it->ay[1] * v->ry, Lz = it->az[0] * v->rx + it->az[1] * v->ry;
    /* the sun and the half way to the eye, in the mesh's own axes */
    float s2 = it->ax[0] * it->ax[0] + it->ax[1] * it->ax[1] + it->ax[2] * it->ax[2];
    float is = 1.0f / (sqrtf(s2) * 127.0f);
    float dist = sqrtf(ox * ox + oy * oy + oz * oz) + 0.01f;
    float H[3] = { s_sun[0] - ox / dist, s_sun[1] - oy / dist, s_sun[2] - oz / dist };
    float hl = 1.0f / (sqrtf(H[0] * H[0] + H[1] * H[1] + H[2] * H[2]) + 1e-4f);
#define DOT(A, B) ((A)[0] * (B)[0] + (A)[1] * (B)[1] + (A)[2] * (B)[2])
    float sx = DOT(it->ax, s_sun) * is, sy = DOT(it->ay, s_sun) * is, sz = DOT(it->az, s_sun) * is;
    float hx = DOT(it->ax, H) * is * hl, hy = DOT(it->ay, H) * is * hl, hz = DOT(it->az, H) * is * hl;
    float ux = it->ax[2] * is, uy = it->ay[2] * is, uz = it->az[2] * is;
    bool any = false;
    int nv = m->nv > SCRATCH ? SCRATCH : m->nv;
    g->fog = (uint8_t)fog_step(Do);
    g->c->verts += (uint32_t)nv;
    for (int i = 0; i < nv; i++) {
        const kt_mvtx_t *p = &m->v[i];
        float dd = Do + p->x * Dx + p->y * Dy + p->z * Dz;
        d[i] = dd;
        sv_t *o = &sv[i];
        float nx = (float)p->nx, ny = (float)p->ny, nz = (float)p->nz;
        float n = nx * sx + ny * sy + nz * sz;
        float h = nx * hx + ny * hy + nz * hz;
        float l = 8.0f + 3.5f * (nx * ux + ny * uy + nz * uz);
        if (n > 0) l += 13.5f * n * it->dim;
        if (h > 0.8f) {
            h *= h;
            h *= h;
            h *= h;
            l += 11.0f * h * h * it->dim;
        }
        o->l = l < 0 ? 0 : l > 31.4f ? 31.4f : l;
        if (dd >= KT_ZNEAR) {
            float iz = 1.0f / dd;
            o->iz = iz;
            iz *= v->f;
            o->x = v->cxo + (Lo + p->x * Lx + p->y * Ly + p->z * Lz) * iz;
            o->y = v->hor - (oz + p->x * it->ax[2] + p->y * it->ay[2] + p->z * it->az[2]) * iz;
            any = true;
        }
    }
    if (!any) return;
    for (int i = 0; i < m->nt; i++) {
        const kt_mtri_t *t = &m->t[i];
        g->mat = t->mat;
        bool ds = (t->flags & KT_M_DS) != 0;
        int near = (d[t->a] < KT_ZNEAR) + (d[t->b] < KT_ZNEAR) + (d[t->c] < KT_ZNEAR);
        if (near == 0) {
            setup(g, &sv[t->a], &sv[t->b], &sv[t->c], ds);
        } else if (near < 3) {
            const uint16_t id[3] = { t->a, t->b, t->c };
            const sv_t *s[3];
            float dd[3], p[3][2];
            for (int j = 0; j < 3; j++) {
                const kt_mvtx_t *q = &m->v[id[j]];
                sv_t *o = &sv[id[j]];
                o->u = o->v = o->b = 0;
                s[j] = o;
                dd[j] = d[id[j]];
                p[j][0] = Lo + q->x * Lx + q->y * Ly + q->z * Lz;
                p[j][1] = oz + q->x * it->ax[2] + q->y * it->ay[2] + q->z * it->az[2];
            }
            setup_cut(g, s, dd, (const float (*)[2])p, ds);
        }
    }
#undef DOT
}

static void geo_part(void *arg, int part)
{
    (void)arg;
    core_t *c = s_core[part];
    int total = F.base[F.n];
    for (;;) {
        /* a few at a time: the counter's line travels between the cores */
        int i = __atomic_fetch_add(&F.next, 4, __ATOMIC_RELAXED);
        if (i >= total) break;
        int e = i + 4 < total ? i + 4 : total;
        for (; i < e; i++) {
            int w = F.n > 1 && i >= F.base[1] ? 1 : 0;
            const kt_scene_t *s = F.sc[w];
            const kt_item_t *it = &s->item[i - F.base[w]];
            range_t *r = &s_range[i];
            r->n = 0;
            r->first = 0;
            r->step = part ? -1 : 1;
            r->ba = 255;
            r->bb = 0;
            geo_t g = { .v = &s->v, .c = c, .r = r, .core = part, .bh = F.bh, .mesh = it->w == NULL };
            if (it->w) geo_world(&g, it);
            else geo_mesh(&g, it);
            c->tris += (uint32_t)r->n;
            c->items++;
        }
    }
}

/* --------------------------------------------------------------------------
 * The pixels
 * -------------------------------------------------------------------------- */
static inline bool row_span(const tri_t *t, int y, const kt_view_t *v, int *x0, int *x1)
{
    float yc = (float)y + 0.5f;
    float a = t->lx + (yc - t->ay) * t->ls;
    float b = y < t->ym ? t->tx + (yc - t->ay) * t->ts : t->bx + (yc - t->my) * t->bs;
    if (!t->left) {
        float s = a;
        a = b;
        b = s;
    }
    if (b <= (float)v->x0 || a >= (float)v->x1) return false;
    int i = a <= (float)v->x0 ? v->x0 : ceil_px(a);
    int j = b >= (float)v->x1 ? v->x1 : ceil_px(b);
    if (i < v->x0) i = v->x0;
    if (j > v->x1) j = v->x1;
    *x0 = i;
    *x1 = j;
    return i < j;
}

static inline uint32_t z_fix(float iz)
{
    float z = iz * (KT_ZSCALE * 65536.0f);
    return z < 65536.0f ? 65536u : z > 4294900000.0f ? 4294900000u : (uint32_t)z;
}

static void fill_mesh(const tri_t *t, const kt_view_t *v, uint16_t *out, int W, uint16_t *zb, int zy, int y0, int y1, core_t *c)
{
    const uint16_t *ramp = km_ramp + ((int)t->fog * KM_COUNT + t->mat) * KM_LIGHTS;
    uint32_t dz = (uint32_t)sat(t->ix * (KT_ZSCALE * 65536.0f)), dl = (uint32_t)sat(t->lx1 * 65536.0f);
    for (int y = y0; y < y1; y++) {
        int x0, x1;
        if (!row_span(t, y, v, &x0, &x1)) continue;
        float fx = (float)x0 + 0.5f, fy = (float)y + 0.5f;
        uint32_t z = z_fix(t->i0 + fx * t->ix + fy * t->iy);
        uint32_t l = (uint32_t)sat((t->l0 + fx * t->lx1 + fy * t->ly) * 65536.0f);
        uint16_t *zp = zb + (y - zy) * W + x0, *o = out + y * W + x0;
        int n = x1 - x0;
        c->px += (uint32_t)n;
        /* the ends may fall a hair out of the ramp */
        if (n == 1 || l > (31u << 16) || l + dl * (uint32_t)(n - 1) > (31u << 16)) {
            for (; n > 0; n--, zp++, o++) {
                if ((z >> 16) > *zp) {
                    int k = (int32_t)l >> 16;
                    *zp = (uint16_t)(z >> 16);
                    *o = ramp[k < 0 ? 0 : k > 31 ? 31 : k];
                }
                z += dz;
                l += dl;
            }
            continue;
        }
        for (; n > 0; n--, zp++, o++) {
            if ((z >> 16) > *zp) {
                *zp = (uint16_t)(z >> 16);
                *o = ramp[l >> 16];
            }
            z += dz;
            l += dl;
        }
    }
}

/* texels a pixel, squared, to the size of the texture to read */
static inline int mip_of(float k, int nmip)
{
    union { float f; uint32_t i; } u = { k * 1.7f };
    int e = ((int)(u.i >> 23) - 127) >> 1;
    return e < 0 ? 0 : e >= nmip ? nmip - 1 : e;
}

/* the ground's mix, 32 a step: just under the last one's end */
#define BTOP ((float)(KX_BLENDS * 32) - 0.01f)

static void fill_world(const tri_t *t, const kt_view_t *v, uint16_t *out, int W, uint16_t *zb, int zy, int y0, int y1, core_t *c)
{
    const kt_tex_t *tx = &kx_tex[t->mat];
    const bool ground = t->mat == KX_GROUND;
    /* the road over its ground: from high up and far away the depth's steps
     * are more than the hand that separates them */
    const uint32_t over = t->mat == KX_ROAD || t->mat == KX_KERB || t->mat == KX_WOOD ? 2u << 16 : 0;
    for (int y = y0; y < y1; y++) {
        int x0, x1;
        if (!row_span(t, y, v, &x0, &x1)) continue;
        float fx = (float)x0 + 0.5f, fy = (float)y + 0.5f;
        float iz = t->i0 + fx * t->ix + fy * t->iy;
        float uz = t->u0 + fx * t->ux + fy * t->uy;
        float vz = t->v0 + fx * t->vx + fy * t->vy;
        float lz = t->l0 + fx * t->lx1 + fy * t->ly;
        float bz = 0, b = 0;
        if (iz < 1e-4f) iz = 1e-4f;
        float w = 1.0f / iz, u = uz * w, vv = vz * w;
        if (ground) {
            bz = t->b0 + fx * t->bx1 + fy * t->by;
            b = kt_clamp(bz * w, 0, BTOP);
        }
        uint16_t *zp = zb + (y - zy) * W + x0, *o = out + y * W + x0;
        int n = x1 - x0, x = x0;
        c->px += (uint32_t)n;
        float adz = t->ix < 0 ? -t->ix : t->ix;
        /* a wall going away needs its divisions nearer to each other */
        int span = adz * 200.0f > iz ? 8 : 16;
        while (n > 0) {
            int m = n < span ? n : span;
            float fm = (float)m;
            float iz2 = iz + t->ix * fm;
            uz += t->ux * fm;
            vz += t->vx * fm;
            lz += t->lx1 * fm;
            if (iz2 < 1e-4f) iz2 = 1e-4f;
            float w2 = 1.0f / iz2, u2 = uz * w2, v2 = vz * w2;
            int l = sat(lz * w2) >> 4;
            l = l < 0 ? 0 : l > KX_LIGHTS - 1 ? KX_LIGHTS - 1 : l;
            int fog = fog_row(w2, y);
            int mip = mip_of(t->k * w * w * w2, tx->nmip);
            const uint8_t *tex = tx->mip[mip];
            int wl = tx->wl - mip;
            float sc = (float)(65536 >> mip);
            float rs = sc * s_rec[m];
            uint32_t tu = (uint32_t)sat(u * sc), tv = (uint32_t)sat(vv * sc);
            uint32_t du = (uint32_t)sat((u2 - u) * rs), dv = (uint32_t)sat((v2 - vv) * rs);
            uint32_t mu = (1u << wl) - 1, mv = mu << wl;
            int sh = 16 - wl;
            uint32_t z = z_fix(iz);
            if (z < 0xFFF00000u) z += over;
            uint32_t dz = (uint32_t)sat(t->ix * (KT_ZSCALE * 65536.0f));
            const uint16_t *tab = tx->tab + (l * KX_FOGS + fog) * 64;
            /* near, a texel is many pixels: the place read is shaken by less
             * than a texel, in a pattern of 2 x 2, and the edges blur. The
             * shake is in the two steps, so it costs nothing a pixel */
            uint32_t du1 = du, dv1 = dv, du2 = du, dv2 = dv;
            if (mip == 0) {
                uint32_t e = ((x ^ y) & 1) ? 0x8000u : (uint32_t)-0x8000;
                if (y & 1) {
                    tu += (x & 1) ? 0x4000u : (uint32_t)-0x4000;
                    tv += (x & 1) ? (uint32_t)-0x2000 : 0x6000u;
                } else {
                    tu += (x & 1) ? (uint32_t)-0x2000 : 0x6000u;
                    tv += (x & 1) ? 0x4000u : (uint32_t)-0x4000;
                }
                du1 += e;
                dv1 -= e;
                du2 -= e;
                dv2 += e;
            }
            int k = m;
#define TEXEL() (tex[((tv >> sh) & mv) | ((tu >> 16) & mu)])
            if (ground) {
                bz += t->bx1 * fm;
                /* a sliver's may be anything: never out of the tables */
                float b2 = kt_clamp(bz * w2, 0, BTOP);
                int32_t bb = (int32_t)(b * 2048.0f), db = (int32_t)((b2 - b) * 2048.0f * s_rec[m]);
                b = b2;
                enum { STEP = KX_LIGHTS * KX_FOGS * 64 };
                if ((bb >> 16) == ((bb + db * m) >> 16)) {
                    tab += (bb >> 16) * STEP;
                    goto plain;
                }
                for (; k > 0; k--, zp++, o++) {
                    if ((z >> 16) > *zp) {
                        *zp = (uint16_t)(z >> 16);
                        *o = tab[(bb >> 16) * STEP + TEXEL()];
                    }
                    z += dz;
                    bb += db;
                    if ((m - k) & 1) {
                        tu += du2;
                        tv += dv2;
                    } else {
                        tu += du1;
                        tv += dv1;
                    }
                }
            } else {
            plain:
                for (; k > 1; k -= 2, zp += 2, o += 2) {
                    if ((z >> 16) > zp[0]) {
                        zp[0] = (uint16_t)(z >> 16);
                        o[0] = tab[TEXEL()];
                    }
                    z += dz;
                    tu += du1;
                    tv += dv1;
                    if ((z >> 16) > zp[1]) {
                        zp[1] = (uint16_t)(z >> 16);
                        o[1] = tab[TEXEL()];
                    }
                    z += dz;
                    tu += du2;
                    tv += dv2;
                }
                if (k) {
                    if ((z >> 16) > *zp) {
                        *zp = (uint16_t)(z >> 16);
                        *o = tab[TEXEL()];
                    }
                    zp++;
                    o++;
                }
            }
#undef TEXEL
            iz = iz2;
            w = w2;
            u = u2;
            vv = v2;
            n -= m;
            x += m;
        }
    }
}

static void fill_sky(const kt_view_t *v, int vi, uint16_t *out, int W, const uint16_t *zb, int zy, int y0, int y1)
{
    int off = (int)(-v->yaw * (KX_SKYW / 6.2831853f) * 64.0f);
    float kr = KX_SKYH / (KX_SKYTAN * v->f);
    for (int y = y0; y < y1 && (float)y < v->hor; y++) {
        float r = (v->hor - (float)y - 0.5f) * kr + ((y & 1) ? 0.5f : 0.0f);
        int row = r < 0 ? 0 : r > KX_SKYH - 1 ? KX_SKYH - 1 : (int)r;
        const uint16_t *s = kx_sky + row * KX_SKYW, *cx = s_skyx[vi][y & 1];
        const uint16_t *z = zb + (y - zy) * W;
        uint16_t *o = out + y * W;
        for (int x = v->x0; x < v->x1; x++)
            if (!z[x]) o[x] = s[(((int)cx[x - v->x0] + off) >> 6) & (KX_SKYW - 1)];
    }
}

/* the sea is the plane at 0: a row of it has one depth, and what is drawn
 * already says how deep the bottom is. Foam where it touches */
static void fill_sea(const kt_view_t *v, uint16_t *out, int W, uint16_t *zb, int zy, int y0, int y1)
{
    float cz = v->cz < 0.3f ? 0.3f : v->cz;
    int first = (int)(v->hor + 0.5f);
    if (first < y0) first = y0;
    int t1 = (int)(ktr_time * ktr_sea_speed * 5.0f * 65536.0f) & 0x7FFFFF, t2 = (int)(ktr_time * ktr_sea_speed * 3.6f * 65536.0f) & 0x7FFFFF;
    for (int y = first; y < y1; y++) {
        float dy = (float)y + 0.5f - v->hor;
        if (dy < 0.25f) dy = 0.25f;
        float d = cz * v->f / dy;
        uint32_t zs = (uint32_t)(KT_ZSCALE / d);
        if (zs < 1) zs = 1;
        const uint16_t *z = zb + (y - zy) * W;
        uint16_t *o = out + y * W;
        int x = v->x0;
        while (x < v->x1 && z[x] >= zs) x++;
        if (x >= v->x1) continue;
        const uint16_t *tab = kx_sea_tab + fog_row(d, y) * KX_SEAD * 64;
        /* 10 texels a metre */
        float px = d / v->f;
        float k = 10.0f * px * (d / cz) * 10.0f * px;       /* texels a pixel, squared */
        int mip = mip_of(k, KX_SEAM);
        const uint8_t *tex = kx_sea[mip];
        int wl = 7 - mip, sh = 16 - wl;
        uint32_t mu = (1u << wl) - 1, mv = mu << wl;
        float sc = 10.0f / (float)(1 << mip);
        float wx = v->cx + d * v->fx - (v->cxo - 0.5f - (float)x) * px * v->rx;
        float wy = v->cy + d * v->fy - (v->cxo - 0.5f - (float)x) * px * v->ry;
        int32_t u = (int32_t)(wx * sc * 65536.0f), w = (int32_t)(wy * sc * 65536.0f);
        int32_t du = (int32_t)(px * v->rx * sc * 65536.0f), dw = (int32_t)(px * v->ry * sc * 65536.0f);
        int32_t s1 = t1 >> mip, s2 = t2 >> mip;
        /* the depth of the water, from how much farther the bottom is */
        uint32_t rk = (uint32_t)(65536.0f / (float)zs);
        int32_t hk = (int32_t)(cz * (15.0f / 2.4f) * 256.0f);
        for (; x < v->x1; x++, u += du, w += dw) {
            uint32_t zg = z[x];
            if (zg >= zs) continue;
            uint32_t a = tex[(((uint32_t)(w + s2) >> sh) & mv) | (((uint32_t)(u + s1) >> 16) & mu)];
            uint32_t b = tex[(((uint32_t)(u - s2) >> sh) & mv) | (((uint32_t)(w - s1) >> 16) & mu)];
            a += b;
            if (!zg) {
                o[x] = tab[(KX_SEAD - 1) * 64 + a];
                continue;
            }
            int32_t r = (int32_t)(((zs - zg) * rk) >> 8);           /* 0..256: how much of the way */
            int32_t h = (((r * (256 + r)) >> 8) * hk) >> 16;
            /* the waves come and go on the beach */
            if (h > KX_SEAD - 1) h = KX_SEAD - 1;
            int al = kx_sea_alpha[h];
            uint16_t c = tab[h * 64 + a];
            o[x] = al >= 32 ? c : ktr_blend(o[x], c, al);
        }
    }
}

static void fill_flat(const kt_flat_t *f, const kt_view_t *v, uint16_t *out, int W, const uint16_t *zb, int zy, int y0, int y1)
{
    if (y0 < f->ya) y0 = f->ya;
    if (y1 > f->yb) y1 = f->yb;
    if (y0 >= y1) return;
    float area = (f->x[1] - f->x[0]) * (f->y[2] - f->y[0]) - (f->x[2] - f->x[0]) * (f->y[1] - f->y[0]);
    if (area < 1e-3f && area > -1e-3f) return;
    float inv = 1.0f / area;
    float d1 = f->z[1] - f->z[0], d2 = f->z[2] - f->z[0];
    float zx = (d1 * (f->y[2] - f->y[0]) - d2 * (f->y[1] - f->y[0])) * inv;
    float zy1 = (d2 * (f->x[1] - f->x[0]) - d1 * (f->x[2] - f->x[0])) * inv;
    for (int y = y0; y < y1; y++) {
        float yc = (float)y + 0.5f, a = 1e9f, b = -1e9f;
        for (int i = 0; i < 3; i++) {
            int j = i == 2 ? 0 : i + 1;
            float ya = f->y[i], yb = f->y[j];
            if ((ya <= yc) == (yb <= yc)) continue;
            /* always from the higher end: neighbours share the edge exactly */
            float x = ya < yb ? f->x[i] + (yc - ya) * (f->x[j] - f->x[i]) / (yb - ya) : f->x[j] + (yc - yb) * (f->x[i] - f->x[j]) / (ya - yb);
            if (x < a) a = x;
            if (x > b) b = x;
        }
        if (b <= (float)v->x0 || a >= (float)v->x1) continue;
        int x0 = a <= (float)v->x0 ? v->x0 : ceil_px(a), x1 = b >= (float)v->x1 ? v->x1 : ceil_px(b);
        if (x1 > v->x1) x1 = v->x1;
        float z = f->z[0] + ((float)x0 + 0.5f - f->x[0]) * zx + (yc - f->y[0]) * zy1;
        const uint16_t *zp = zb + (y - zy) * W;
        uint16_t *o = out + y * W;
        uint32_t zi = (uint32_t)(kt_clamp(z, 0, 65535) * 512.0f), dz = (uint32_t)sat(zx * 512.0f);
        for (int x = x0; x < x1; x++, zi += dz)
            if (((int32_t)zi >> 9) >= (int32_t)zp[x]) o[x] = ktr_blend(o[x], f->col, f->alpha);
    }
}

static void fill_disc(const kt_disc_t *s, const kt_view_t *v, uint16_t *out, int W, const uint16_t *zb, int zy, int y0, int y1)
{
    int ya = (int)(s->y - s->r), yb = (int)(s->y + s->r) + 1;
    if (ya < y0) ya = y0;
    if (yb > y1) yb = y1;
    float r2 = s->r * s->r, ir2 = 1.0f / r2;
    for (int y = ya; y < yb; y++) {
        float dy = (float)y + 0.5f - s->y, h = r2 - dy * dy;
        if (h <= 0) continue;
        h = sqrtf(h);
        int x0 = (int)(s->x - h + 0.5f), x1 = (int)(s->x + h + 0.5f);
        if (x0 < v->x0) x0 = v->x0;
        if (x1 > v->x1) x1 = v->x1;
        const uint16_t *zp = zb + (y - zy) * W;
        uint16_t *o = out + y * W;
        if (!s->soft) {
            for (int x = x0; x < x1; x++)
                if (s->z >= zp[x]) o[x] = ktr_blend(o[x], s->col, s->alpha);
            continue;
        }
        float a0 = (float)s->alpha * 1.5f;
        for (int x = x0; x < x1; x++) {
            if (s->z < zp[x]) continue;
            float dx = (float)x + 0.5f - s->x;
            int a = (int)(a0 * (1.0f - (dx * dx + dy * dy) * ir2));
            if (a > 0) o[x] = ktr_blend(o[x], s->col, a > s->alpha ? s->alpha : a);
        }
    }
}

static void draw_band(int bi, int part, uint16_t *zb)
{
    int vi = F.band[bi].view, y0 = F.band[bi].y0, y1 = F.band[bi].y1;
    const kt_scene_t *s = F.sc[vi];
    const kt_view_t *v = &s->v;
    core_t *c = s_core[part];
    int W = F.W, b = (y0 - v->y0) / F.bh;
    memset(zb, 0, (size_t)(y1 - y0) * (size_t)W * 2);
    for (int i = F.base[vi]; i < F.base[vi + 1]; i++) {
        const range_t *r = &s_range[i];
        if (!r->n || b < r->ba || b > r->bb) continue;
        int at = r->first;
        for (int k = 0; k < r->n; k++, at += r->step) {
            if (b < s_ba[at] || b > s_bb[at]) continue;
            const tri_t *t = &s_tri[at];
            int ya = t->ya > y0 ? t->ya : y0, yb = t->yb < y1 ? t->yb : y1;
            if (t->mesh) fill_mesh(t, v, F.out, W, zb, y0, ya, yb, c);
            else fill_world(t, v, F.out, W, zb, y0, ya, yb, c);
        }
    }
    uint32_t t0 = ktr_now_us();
    fill_sky(v, vi, F.out, W, zb, y0, y0, y1);
    if ((float)y1 > v->hor) fill_sea(v, F.out, W, zb, y0, y0, y1);
    uint32_t t1 = ktr_now_us();
    c->us_sky += t1 - t0;
    for (int i = 0; i < s->nflat; i++)
        if (s->flat[i].ya < y1 && s->flat[i].yb > y0) fill_flat(&s->flat[i], v, F.out, W, zb, y0, y0, y1);
    for (int i = 0; i < s->ndisc; i++) {
        const kt_disc_t *d = &s->disc[i];
        if (d->y - d->r < (float)y1 && d->y + d->r > (float)y0) fill_disc(d, v, F.out, W, zb, y0, y0, y1);
    }
    if (F.over) F.over(F.arg, vi, F.out, W, y0, y1);
    c->us_over += ktr_now_us() - t1;
    c->bands++;
}

static void band_part(void *arg, int part)
{
    (void)arg;
    if (!(ktr_mode & KTR_BANDS)) {
        /* two big pieces and no counter: to compare */
        for (int i = part; i < F.nband; i += 2) draw_band(i, part, s_zfull + (size_t)F.band[i].y0 * (size_t)F.W);
        return;
    }
    uint16_t *z = (ktr_mode & KTR_FAST) && s_zfast[part] ? s_zfast[part] : s_z[part];
    for (;;) {
        int i = __atomic_fetch_add(&F.next, 1, __ATOMIC_RELAXED);
        if (i >= F.nband) break;
        draw_band(i, part, z);
    }
}

static void both(void (*fn)(void *, int))
{
    F.next = 0;
    if (s_split && s_split(fn, NULL)) return;
    fn(NULL, 0);
    fn(NULL, 1);
}

static void sky_columns(int vi, const kt_view_t *v)
{
    int w = v->x1 - v->x0;
    if (s_skyw[vi] == w && s_skyf[vi] == v->f) return;
    s_skyw[vi] = w;
    s_skyf[vi] = v->f;
    for (int x = 0; x < w; x++) {
        /* to the right the angle goes down and the column up */
        float a = atan2f((float)x + 0.5f - (float)w * 0.5f, v->f) * (KX_SKYW / 6.2831853f) + KX_SKYW;
        s_skyx[vi][0][x] = (uint16_t)((int)(a * 64 + ((x & 1) ? 32 : 0)) & 0xFFFF);
        s_skyx[vi][1][x] = (uint16_t)((int)(a * 64 + ((x & 1) ? 0 : 32)) & 0xFFFF);
    }
}

void ktr_frame(kt_scene_t *const *scene, int n, uint16_t *out, int W, int H, kt_over_fn over, void *arg, kt_prof_t *prof)
{
    uint32_t t0 = ktr_now_us();
    F.sc = scene;
    F.n = n;
    F.out = out;
    F.W = W;
    F.H = H;
    F.over = over;
    F.arg = arg;
    if ((ktr_mode & KTR_FAST) && !s_zfast[0]) {
        for (int i = 0; i < 2; i++) s_zfast[i] = kt_malloc_fast(KT_BAND * MAXW * 2);
    } else if (!(ktr_mode & KTR_FAST) && (s_zfast[0] || s_zfast[1])) {
        for (int i = 0; i < 2; i++) {
            if (s_zfast[i]) kt_free_fast(s_zfast[i]);
            s_zfast[i] = NULL;
        }
    }
    if (!(ktr_mode & KTR_BANDS) && !s_zfull) {
        s_zfull = kt_malloc((size_t)MAXW * (size_t)s_maxh * 2);
        if (!s_zfull) ktr_mode |= KTR_BANDS;
    }
    F.bh = (ktr_mode & KTR_BANDS) ? KT_BAND : (H / n + 1) / 2;
    F.nband = 0;
    F.base[0] = 0;
    for (int i = 0; i < n; i++) {
        const kt_view_t *v = &scene[i]->v;
        F.base[i + 1] = F.base[i] + scene[i]->nitem;
        sky_columns(i, v);
        for (int y = v->y0; y < v->y1 && F.nband < BAND_CAP; y += F.bh) {
            F.band[F.nband].view = (int16_t)i;
            F.band[F.nband].y0 = (int16_t)y;
            F.band[F.nband++].y1 = (int16_t)(y + F.bh < v->y1 ? y + F.bh : v->y1);
        }
    }
    for (int i = 0; i < 2; i++) {
        core_t *c = s_core[i];
        c->px = c->tris = c->verts = c->dropped = c->items = c->us_over = c->us_sky = c->bands = 0;
        c->ntri = 0;
    }
    both(geo_part);
    uint32_t t1 = ktr_now_us();
    both(band_part);
    uint32_t t2 = ktr_now_us();
    if (prof) {
        const core_t *a = s_core[0], *b = s_core[1];
        prof->us_geo = t1 - t0;
        prof->us_bands = t2 - t1;
        prof->us_total = t2 - t0;
        prof->us_over = a->us_over + b->us_over;
        prof->us_sky = a->us_sky + b->us_sky;
        prof->items = a->items + b->items;
        prof->tris = a->tris + b->tris;
        prof->verts = a->verts + b->verts;
        prof->px = a->px + b->px;
        prof->dropped = a->dropped + b->dropped;
        prof->bands[0] = a->bands;
        prof->bands[1] = b->bands;
    }
}

/* --------------------------------------------------------------------------
 * What lets through
 * -------------------------------------------------------------------------- */
void ktr_flat(kt_scene_t *s, const float a[3], const float b[3], const float c[3], uint16_t col, int alpha, float lift)
{
    if (s->nflat >= KT_FLATS || alpha <= 0) return;
    kt_flat_t *f = &s->flat[s->nflat];
    const float *p[3] = { a, b, c };
    float mn = 1e9f, mx = -1e9f, lx = 1e9f, rx = -1e9f;
    for (int i = 0; i < 3; i++) {
        float d;
        if (!ktr_project(&s->v, p[i][0], p[i][1], p[i][2], &f->x[i], &f->y[i], &d)) return;
        f->z[i] = KT_ZSCALE * lift / d;
        if (f->y[i] < mn) mn = f->y[i];
        if (f->y[i] > mx) mx = f->y[i];
        if (f->x[i] < lx) lx = f->x[i];
        if (f->x[i] > rx) rx = f->x[i];
    }
    if (rx < (float)s->v.x0 || lx > (float)s->v.x1 || mx <= (float)s->v.y0 || mn >= (float)s->v.y1) return;
    int ya = mn <= (float)s->v.y0 ? s->v.y0 : ceil_px(mn), yb = mx >= (float)s->v.y1 ? s->v.y1 : ceil_px(mx);
    if (ya >= yb) return;
    f->ya = (int16_t)ya;
    f->yb = (int16_t)yb;
    f->col = col;
    f->alpha = (uint8_t)(alpha > 32 ? 32 : alpha);
    s->nflat++;
}

void ktr_line(kt_scene_t *s, const float a[3], const float b[3], float half, uint16_t col, int alpha)
{
    /* across it and across the way it is looked at */
    const kt_view_t *v = &s->v;
    float dx = b[0] - a[0], dy = b[1] - a[1], dz = b[2] - a[2];
    float ex = a[0] - v->cx, ey = a[1] - v->cy, ez = a[2] - v->cz;
    float nx = dy * ez - dz * ey, ny = dz * ex - dx * ez, nz = dx * ey - dy * ex;
    float n = sqrtf(nx * nx + ny * ny + nz * nz);
    if (n < 1e-5f) return;
    n = half / n;
    nx *= n;
    ny *= n;
    nz *= n;
    float p[4][3] = { { a[0] + nx, a[1] + ny, a[2] + nz }, { b[0] + nx, b[1] + ny, b[2] + nz },
                      { b[0] - nx, b[1] - ny, b[2] - nz }, { a[0] - nx, a[1] - ny, a[2] - nz } };
    ktr_flat(s, p[0], p[1], p[2], col, alpha, 1.004f);
    ktr_flat(s, p[0], p[2], p[3], col, alpha, 1.004f);
}

void ktr_disc(kt_scene_t *s, const float p[3], float radius, uint16_t col, int alpha, bool soft, float min_px)
{
    if (s->ndisc >= KT_DISCS || alpha <= 0) return;
    kt_disc_t *o = &s->disc[s->ndisc];
    float d;
    if (!ktr_project(&s->v, p[0], p[1], p[2], &o->x, &o->y, &d)) return;
    float r = radius * s->v.f / d;
    if (r < min_px) r = min_px;
    if (r < 0.4f || r > 400) return;
    if (o->x + r < (float)s->v.x0 || o->x - r > (float)s->v.x1 || o->y + r < (float)s->v.y0 || o->y - r > (float)s->v.y1) return;
    o->r = r;
    float z = KT_ZSCALE / (d - radius * 0.4f > KT_ZNEAR ? d - radius * 0.4f : KT_ZNEAR);
    o->z = (uint16_t)(z > 65535 ? 65535 : z);
    o->col = col;
    o->alpha = (uint8_t)(alpha > 32 ? 32 : alpha);
    o->soft = soft;
    s->ndisc++;
}

void ktr_scene_finish(kt_scene_t *s)
{
    /* they come nearly in order: by insertion */
    for (int i = 1; i < s->ndisc; i++) {
        kt_disc_t t = s->disc[i];
        int j = i;
        while (j > 0 && s->disc[j - 1].z > t.z) {
            s->disc[j] = s->disc[j - 1];
            j--;
        }
        s->disc[j] = t;
    }
}

void ktr_fill(uint16_t *out, int W, int y0, int y1, const float *xs, const float *ys, uint16_t col, int alpha)
{
    for (int y = y0; y < y1; y++) {
        float yc = (float)y + 0.5f, a = 1e9f, b = -1e9f;
        for (int i = 0; i < 3; i++) {
            int j = i == 2 ? 0 : i + 1;
            if ((ys[i] <= yc) == (ys[j] <= yc)) continue;
            float x = xs[i] + (yc - ys[i]) * (xs[j] - xs[i]) / (ys[j] - ys[i]);
            if (x < a) a = x;
            if (x > b) b = x;
        }
        if (b <= 0 || a >= (float)W || a > b) continue;
        int x0 = a <= 0 ? 0 : ceil_px(a), x1 = b >= (float)W ? W : ceil_px(b);
        uint16_t *o = out + y * W;
        if (alpha >= 32) for (int x = x0; x < x1; x++) o[x] = col;
        else for (int x = x0; x < x1; x++) o[x] = ktr_blend(o[x], col, alpha);
    }
}

/* --------------------------------------------------------------------------
 * The pieces as numbers
 * -------------------------------------------------------------------------- */
void ktr_id_view(const kt_cam_t *cam, kt_view_t *v)
{
    ktr_view(cam, 0, 0, KT_IDW, KT_IDH, v);
}

void ktr_id_clear(kt_idbuf_t *b)
{
    memset(b, 0, sizeof *b);
}

static void id_tri(kt_idbuf_t *b, const float x[3], const float y[3], const float iz[3], uint16_t id)
{
    float area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
    if (area >= -1e-6f) return;
    float inv = 1.0f / area, d1 = iz[1] - iz[0], d2 = iz[2] - iz[0];
    float zx = (d1 * (y[2] - y[0]) - d2 * (y[1] - y[0])) * inv, zy = (d2 * (x[1] - x[0]) - d1 * (x[2] - x[0])) * inv;
    float mn = y[0], mx = y[0];
    for (int i = 1; i < 3; i++) {
        if (y[i] < mn) mn = y[i];
        if (y[i] > mx) mx = y[i];
    }
    if (mx <= 0 || mn >= KT_IDH) return;
    int y0 = mn <= 0 ? 0 : ceil_px(mn), y1 = mx >= KT_IDH ? KT_IDH : ceil_px(mx);
    for (int r = y0; r < y1; r++) {
        float yc = (float)r + 0.5f, a = 1e9f, e = -1e9f;
        for (int i = 0; i < 3; i++) {
            int j = i == 2 ? 0 : i + 1;
            if ((y[i] <= yc) == (y[j] <= yc)) continue;
            float xx = x[i] + (yc - y[i]) * (x[j] - x[i]) / (y[j] - y[i]);
            if (xx < a) a = xx;
            if (xx > e) e = xx;
        }
        if (e <= 0 || a >= KT_IDW || a > e) continue;
        int x0 = a <= 0 ? 0 : ceil_px(a), x1 = e >= KT_IDW ? KT_IDW : ceil_px(e);
        float z = iz[0] + ((float)x0 + 0.5f - x[0]) * zx + (yc - y[0]) * zy;
        uint16_t *zp = b->z + r * KT_IDW, *ip = b->id + r * KT_IDW;
        for (int xx = x0; xx < x1; xx++, z += zx) {
            int k = (int)(z * KT_ZSCALE);
            if (k > 65535) k = 65535;
            if (k > zp[xx]) {
                zp[xx] = (uint16_t)k;
                ip[xx] = id;
            }
        }
    }
}

void ktr_id_draw(kt_idbuf_t *b, const kt_view_t *v, const kt_wmesh_t *m, uint16_t id)
{
    float p[256][3];
    if (m->nv > 256) return;
    for (int i = 0; i < m->nv; i++) {
        float dx = m->v[i].x - v->cx, dy = m->v[i].y - v->cy;
        p[i][0] = dx * v->fx + dy * v->fy;
        p[i][1] = dx * v->rx + dy * v->ry;
        p[i][2] = m->v[i].z - v->cz;
    }
    for (int i = 0; i < m->nt; i++) {
        const uint8_t id3[3] = { m->t[i].a, m->t[i].b, m->t[i].c };
        float q[4][3];
        int n = 0;
        for (int k = 0; k < 3; k++) {
            const float *a = p[id3[k]], *c = p[id3[k == 2 ? 0 : k + 1]];
            bool ia = a[0] >= KT_ZNEAR, ic = c[0] >= KT_ZNEAR;
            if (ia) memcpy(q[n++], a, sizeof q[0]);
            if (ia != ic) {
                float t = (KT_ZNEAR - a[0]) / (c[0] - a[0]);
                q[n][0] = KT_ZNEAR;
                q[n][1] = a[1] + (c[1] - a[1]) * t;
                q[n][2] = a[2] + (c[2] - a[2]) * t;
                n++;
            }
        }
        if (n < 3) continue;
        float x[4], y[4], z[4];
        for (int k = 0; k < n; k++) {
            z[k] = 1.0f / q[k][0];
            x[k] = v->cxo + q[k][1] * v->f * z[k];
            y[k] = v->hor - q[k][2] * v->f * z[k];
        }
        id_tri(b, x, y, z, id);
        if (n == 4) {
            float x2[3] = { x[0], x[2], x[3] }, y2[3] = { y[0], y[2], y[3] }, z2[3] = { z[0], z[2], z[3] };
            id_tri(b, x2, y2, z2, id);
        }
    }
}

bool ktr_id_box(const kt_idbuf_t *b, const kt_view_t *v, float x, float y, float z0, float z1, float r)
{
    float dx = x - v->cx, dy = y - v->cy;
    float d = dx * v->fx + dy * v->fy - r;
    float lat = dx * v->rx + dy * v->ry;
    if (d < 1.0f) return d > -2 * r - 1.0f && lat < 3 * r + 3 && lat > -3 * r - 3;
    float iz = 1.0f / d, k = v->f * iz;
    float x0 = v->cxo + (lat - r) * k - 1, x1 = v->cxo + (lat + r) * k + 1;
    float ya = v->hor - (z1 - v->cz) * k - 1, yb = v->hor - (z0 - v->cz) * k + 1;
    if (x1 < 0 || x0 >= KT_IDW || yb < 0 || ya >= KT_IDH) return false;
    int xi = x0 < 0 ? 0 : (int)x0, xj = x1 >= KT_IDW ? KT_IDW - 1 : (int)x1;
    int yi = ya < 0 ? 0 : (int)ya, yj = yb >= KT_IDH ? KT_IDH - 1 : (int)yb;
    int z = (int)(KT_ZSCALE * iz);
    for (int j = yi; j <= yj; j++)
        for (int i = xi; i <= xj; i++)
            if (b->z[j * KT_IDW + i] <= z) return true;
    return false;
}
