/*
 * EXPLORADOR - the 3D (see rv_render.h)
 */
#include "rv_render.h"
#include "rv_mem.h"

#include <math.h>
#include <string.h>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

#define RV_MAXL     640         /* lines of equal depth, at most */
#define RV_ZNEAR    1.0f
#define RV_CLOUD_FAR 5000.0f
#define NB          16          /* the pools' palette's bands of distance */
#define NSH         16          /* its shades a depth */
#define NDEP        8
#define RV_MAXW_COLS 640

typedef struct {
    float    kf;                /* pixels a height unit */
    float    z;
    int32_t  u0, v0, du, dv;    /* 16.16 texels of the level */
    const uint16_t *pal;        /* its band of the pools' palette */
    uint8_t  lev, fog, glint, sh;   /* sh: the shimmer's phase on this line */
    uint8_t  grain;             /* near: a grain finer than a texel, its strength */
} line_t;

static int16_t  *s_yb;          /* per column: the topmost row drawn */
static int16_t  *s_hd;          /* ... and the height drawn there */
static int16_t  *s_occ;         /* RV_SLICES rows of W: the covered rows at each slice */
static uint8_t  *s_gcol;        /* per column: how near the sun's glitter */
static line_t   *s_line;
static float    *s_lz;
static int       s_nlz;
static int       s_capw, s_caph;
static int       s_occ_w;
static rw_split_fn s_split;
int rvr_mode = RVR_FAST | RVR_BESIDE | RVR_RUNS;
/* s_yb and s_hd, what the columns' loops touch all the time: in internal RAM
 * (3 KB) where there is room, else in PSRAM */
uint32_t rvr_probe[RVR_P_N];
static int16_t  *s_yb_slow, *s_hd_slow, *s_yb_fast, *s_hd_fast;
static uint16_t  s_pal[NB][NDEP][NSH];
float rvr_sin_tab[1024];

/* the depths at which the covered rows are kept: nearer than Corsario's,
 * the camera rides a few metres behind the rover */
static const float SLICE_Z[RV_SLICES] = { 6, 9, 13, 18, 25, 35, 50, 72, 105, 160, 260, 450 };

void rvr_set_split(rw_split_fn split)
{
    s_split = split;
}

/* The lines' depths for an eye camh metres over the ground: close together
 * near (each a texel or less), farther apart far away */
static void make_lines(float f, float camh)
{
    float z = RV_ZNEAR;
    if (camh < 2) camh = 2;
    float kflat = 0.75f / (f * camh);
    s_nlz = 0;
    while (z < 1500.0f && s_nlz < RV_MAXL) {
        s_lz[s_nlz++] = z;
        float dz = z * (0.0115f + z * 0.000016f);
        float flat = z * z * kflat;
        if (flat > z * 0.035f) flat = z * 0.035f;
        if (flat > dz) dz = flat;
        if (dz < 0.2f) dz = 0.2f;
        z += dz;
    }
}

bool rvr_init(int maxW, int maxH)
{
    if (s_line && s_capw >= maxW && s_caph >= maxH) return true;
    rvr_free();
    s_yb = s_yb_slow = (int16_t *)rv_malloc((size_t)maxW * 2);
    s_hd = s_hd_slow = (int16_t *)rv_malloc((size_t)maxW * 2);
    s_yb_fast = (int16_t *)rv_malloc_fast((size_t)maxW * 2);
    s_hd_fast = (int16_t *)rv_malloc_fast((size_t)maxW * 2);
    s_occ = (int16_t *)rv_malloc((size_t)maxW * 2 * RV_SLICES);
    s_gcol = (uint8_t *)rv_malloc((size_t)maxW);
    s_line = (line_t *)rv_malloc(sizeof(line_t) * RV_MAXL);
    s_lz = (float *)rv_malloc(sizeof(float) * RV_MAXL);
    if (!s_yb || !s_hd || !s_occ || !s_gcol || !s_line || !s_lz) {
        rvr_free();
        return false;
    }
    s_capw = maxW;
    s_caph = maxH;
    for (int i = 0; i < 1024; i++) rvr_sin_tab[i] = sinf((float)i * (6.2831853f / 1024.0f));
    return true;
}

void rvr_free(void)
{
    rv_free(s_yb_slow);
    rv_free(s_hd_slow);
    rv_free_fast(s_yb_fast);
    rv_free_fast(s_hd_fast);
    s_yb_slow = s_hd_slow = s_yb_fast = s_hd_fast = NULL;
    rv_free(s_occ);
    rv_free(s_gcol);
    rv_free(s_line);
    rv_free(s_lz);
    s_yb = s_hd = s_occ = NULL;
    s_gcol = NULL;
    s_line = NULL;
    s_lz = NULL;
    s_capw = s_caph = 0;
}

/* --------------------------------------------------------------------------
 * The projection
 * -------------------------------------------------------------------------- */

void rvr_setup(const rv_cam_t *cam, int W, int H, rv_proj_t *p)
{
    memset(p, 0, sizeof *p);
    p->cx = cam->x;
    p->cy = cam->y;
    p->cz = cam->z;
    p->fx = cosf(cam->yaw);
    p->fy = sinf(cam->yaw);
    p->rx = p->fy;
    p->ry = -p->fx;
    p->W = W;
    p->H = H;
    p->f = (float)W * 0.5f / cam->tanfov;
    p->cxo = (float)W * 0.5f;
    p->hor = (float)H * 0.5f + p->f * tanf(cam->pitch);
}

bool rvr_project(const rv_proj_t *p, float x, float y, float z, float *sx, float *sy, float *depth)
{
    float dx = rvw_d(x - p->cx), dy = rvw_d(y - p->cy), dz = z - p->cz;
    float d = dx * p->fx + dy * p->fy;
    if (d < 0.3f) return false;
    float lat = dx * p->rx + dy * p->ry;
    float id = 1.0f / d;
    *sx = p->cxo + p->f * lat * id;
    *sy = p->hor - p->f * dz * id;
    if (depth) *depth = d;
    return true;
}

void rvr_order_far(const void *depth, int stride, int n, uint16_t *ord)
{
    static uint16_t key[RV_ORDER_MAX], tmp[RV_ORDER_MAX];
    uint32_t cnt[256];
    if (n > RV_ORDER_MAX) n = RV_ORDER_MAX;
    const uint8_t *d = (const uint8_t *)depth;
    for (int i = 0; i < n; i++) {
        float z;
        memcpy(&z, d + (size_t)i * (size_t)stride, sizeof z);
        float k = z * 32.0f;
        k = k < 0 ? 0 : k > 65535.0f ? 65535.0f : k;
        key[i] = (uint16_t)(65535 - (int)k);      /* far: a small key, first */
        tmp[i] = (uint16_t)i;
    }
    /* low byte into ord, high byte back into tmp, then copy */
    for (int pass = 0; pass < 2; pass++) {
        const uint16_t *src = pass ? ord : tmp;
        uint16_t *dst = pass ? tmp : ord;
        int sh = pass * 8;
        memset(cnt, 0, sizeof cnt);
        for (int i = 0; i < n; i++) cnt[(key[src[i]] >> sh) & 255]++;
        uint32_t sum = 0;
        for (int b = 0; b < 256; b++) {
            uint32_t c = cnt[b];
            cnt[b] = sum;
            sum += c;
        }
        for (int i = 0; i < n; i++) dst[cnt[(key[src[i]] >> sh) & 255]++] = src[i];
    }
    memcpy(ord, tmp, (size_t)n * sizeof *ord);
}

int rvr_occ_slice(float depth)
{
    int k = -1;
    for (int i = 0; i < RV_SLICES; i++)
        if (SLICE_Z[i] <= depth - 2.0f) k = i;
    return k;
}

const int16_t *rvr_occ(int k)
{
    if (k < 0 || k >= RV_SLICES || !s_occ) return NULL;
    return s_occ + (size_t)k * s_occ_w;
}

/* --------------------------------------------------------------------------
 * A frame
 * -------------------------------------------------------------------------- */

typedef struct {
    float sx, sy, r;            /* on the frame */
    float lx, ly;               /* towards the sun across its face, unit */
    float ca, sa;               /* the ring's tilt */
    uint16_t a, b, ring;
    int   bands;
    float rr;                   /* the ring's outer radius, over r */
    int   alpha;
    bool  glow;                 /* a sun: full bright, a halo round it */
} body_t;

typedef struct {
    const rw_world_t *w;
    const rv_cam_t   *cam;
    const rv_proj_t  *p;
    uint16_t         *out;
    int               nl, l0;
    int               camh;     /* units */
    int               top_u;    /* the highest anything is, units */
    uint16_t          fog, sky_top, cloud_lit, cloud_dark, sun_col, neb_a, neb_b;
    float             sun_x, sun_y, sun_r;
    bool              sun_on, moon;
    body_t            body[3];
    int               nbody;
    rv_over_fn        over;
    void             *over_arg;
    uint32_t          samples[2], spans[2], water[2];
    int               xs, ys;   /* where the two halves meet: a column, a row */
    uint32_t          t_start, t_done[2];
    uint32_t          us_gnd[2], us_sky[2];
    rv_prep_fn        prep;     /* the first half runs it before its strips */
    void             *prep_arg;
    uint32_t          us_prep;
    int               stride;   /* the frame's columns a row (0: the probe's, every row the same) */
    bool              single;   /* the probe's: column by column, whatever rvr_mode says */
    bool              covered;  /* the probe's: nothing is open */
    uint16_t          cloud[16];    /* the clouds' tints, by thickness */
} job_t;

static void snapshot(int k, int x0, int x1)
{
    int16_t *o = s_occ + (size_t)k * s_occ_w;
    memcpy(o + x0, s_yb + x0, (size_t)(x1 - x0) * 2);
}

/* The planet: columns x0..x1-1 */
/* How many columns, from one at 'a' (what is past the texel's edge, of a
 * texel 'one' wide), stay in the same texel moving 'd' a column. 'r' is
 * 1/|d|; the float's guess is put right with whole numbers. */
static inline int run_of(int32_t a, int32_t d, int32_t one, float r)
{
    if (!d) return 1 << 20;
    int32_t dist = d > 0 ? one - 1 - a : a, s = d > 0 ? d : -d;
    int32_t n = (int32_t)((float)dist * r);
    if (n * s > dist) n--;
    else if ((n + 1) * s <= dist) n++;
    return n + 1;
}

/* A texel of solid ground: its colour, with the grain and the fog */
static inline uint16_t grained(uint32_t t, int32_t u, int32_t v, int grain)
{
    /* near the eye a texel is many pixels: a grain of quarter texels keeps
     * the ground from turning into tiles */
    uint32_t gh = (((uint32_t)u >> 14) * 0x9E3779B1u) ^ (((uint32_t)v >> 14) * 0x85EBCA77u);
    gh ^= gh >> 15;
    int k = (int)(gh & 7) - 3;
    uint16_t raw = (uint16_t)t;
    if (k > 0) raw = rvr_blend(raw, 0xFFFF, (k * grain) >> 3);
    else if (k < 0) raw = rvr_blend(raw, 0, (-k * grain) >> 3);
    return raw;
}

static void ground_cols(job_t *j, int part, int x0, int x1)
{
    const rv_proj_t *p = j->p;
    int H = p->H, W = j->stride;
    int16_t *yb = s_yb, *hd = s_hd;
    for (int x = x0; x < x1; x++) {
        yb[x] = j->covered ? 0 : (int16_t)H;
        hd[x] = -32000;
    }
    int open = x1 - x0;
    uint32_t samples = 0, spans = 0, water = 0;
    float hor = p->hor;
    float camh = (float)j->camh;
    uint16_t fog = j->fog, sunc = j->sun_col;
    bool runs = (rvr_mode & RVR_RUNS) != 0, whole = runs && (rvr_mode & RVR_WHOLE) && !j->single;
    const uint8_t *gcol = s_gcol;
    int slice = 0;
    uint16_t *out = j->out;
    /* the lowest any column here may still be open to: rows only go up, so
     * an old value is never too small. Every eighth line it is looked at
     * again, and a line that could not reach it is left out whole. */
    int low = H, look = j->covered ? RV_MAXL : 0;
    for (int li = j->l0; li < j->nl && open > 0; li++) {
        const line_t *L = &s_line[li];
        while (slice < RV_SLICES && L->z >= SLICE_Z[slice]) snapshot(slice++, x0, x1);
        int lg = RW_LG - L->lev;
        uint32_t mk = (1u << lg) - 1;
        const uint32_t *map = j->w->lev[L->lev];
        int32_t du = L->du, dv = L->dv;
        int32_t u = L->u0 + du * x0, v = L->v0 + dv * x0;
        float kf = L->kf, base = hor + camh * kf;
        int fa = L->fog, gl = L->glint, sh = L->sh;
        const uint16_t *pal = L->pal;
        /* a column already covered above where the highest thing of the
         * planet would reach at this depth needs no sample: no map read
         * (behind a hill, mostly) */
        int ylim = (int)(base - (float)j->top_u * kf) - 1;
        if (ylim < 0) ylim = 0;
        if (--look < 0) {
            look = 7;
            low = 0;
            for (int x = x0; x < x1; x++)
                if (yb[x] > low) low = yb[x];
        }
        if (low <= ylim && !j->covered) continue;
        /* Near the eye many columns in a row see the same texel (ten of them
         * at 50 m), and its height on the frame and its colour are the same
         * for all: worked out once. Where a grain is drawn on the ground, the
         * same quarter of a texel. On the board it takes
         * 15-26% off the ground's time (README, "What a texel costs"). */
        int ks = L->grain ? 14 : 16;
        int32_t one = 1 << ks, adu = du < 0 ? -du : du, adv = dv < 0 ? -dv : dv;
        if (whole && adu < one / 4 && adv < one / 4) {
            /* four columns or more to a texel: the texel's whole run at
             * once, and what is asked of each column is only how far down
             * it is still open */
            float ru = adu ? 1.0f / (float)adu : 0, rv = adv ? 1.0f / (float)adv : 0;
            for (int x = x0; x < x1;) {
                if (yb[x] <= ylim) {
                    x++;
                    u += du;
                    v += dv;
                    continue;
                }
                int n = run_of(u & (one - 1), du, one, ru), nv = run_of(v & (one - 1), dv, one, rv);
                if (nv < n) n = nv;
                if (n > x1 - x) n = x1 - x;
                int e = x + n;
                uint32_t t = map[rvw_idx(((uint32_t)u >> 16) & mk, ((uint32_t)v >> 16) & mk, lg)];
                int h = (int)((t >> 16) & RW_HMASK), y = (int)(base - (float)h * kf);
                int top = y < 0 ? 0 : y;
                samples++;
                bool liquid = (t & RW_LIQUID) != 0, ready = false;
                uint16_t raw = 0, far = 0;
                for (; x < e; x++) {
                    int yt = yb[x];
                    if (top >= yt) continue;
                    uint16_t c;
                    if (liquid) {
                        int d5 = (int)(t & 31), nz = (int)((t >> 5) & 63);
                        c = pal[(d5 >> 2) * NSH + ((nz + sh + (x >> 3)) & (NSH - 1))];
                        if (gl && gcol[x]) c = rvr_blend(c, sunc, (gcol[x] * gl) >> 5);
                        if (fa) c = rvr_blend(c, fog, fa);
                        water++;
                    } else {
                        if (!ready) {
                            ready = true;
                            raw = L->grain ? grained(t, u, v, L->grain) : (uint16_t)t;
                            far = fa ? rvr_blend(raw, fog, fa) : raw;
                        }
                        c = far;
                        if (h - hd[x] > 40 && yt - y > 2 && hd[x] > -32000) {
                            c = rvr_blend(raw, 0, 9);
                            if (fa) c = rvr_blend(c, fog, fa);
                        }
                    }
                    if (y < 0) open--;
                    uint16_t *d = out + (size_t)top * W + x;
                    for (int k = yt - top; k > 0; k--, d += W) *d = c;
                    yb[x] = (int16_t)top;
                    hd[x] = (int16_t)h;
                    spans++;
                }
                u += du * n;
                v += dv * n;
            }
            continue;
        }
        uint32_t ku = ~0u, kv = ~0u, t = 0;
        int h = 0, yh = 0;
        uint16_t raw = 0, far = 0;
        bool done = false;
        for (int x = x0; x < x1; x++, u += du, v += dv) {
            int yt = yb[x];
            if (yt <= ylim) continue;
            uint32_t nu = (uint32_t)u >> ks, nv = (uint32_t)v >> ks;
            if (nu != ku || nv != kv || !runs) {
                ku = nu;
                kv = nv;
                t = map[rvw_idx(((uint32_t)u >> 16) & mk, ((uint32_t)v >> 16) & mk, lg)];
                h = (int)((t >> 16) & RW_HMASK);
                yh = (int)(base - (float)h * kf);
                done = false;
                samples++;
            }
            int y = yh;
            if (y >= yt) continue;
            uint16_t c;
            if (t & RW_LIQUID) {
                int d5 = (int)(t & 31), nz = (int)((t >> 5) & 63);
                int si = (nz + sh + (x >> 3)) & (NSH - 1);
                c = pal[(d5 >> 2) * NSH + si];
                if (gl && gcol[x]) c = rvr_blend(c, sunc, (gcol[x] * gl) >> 5);
                if (fa) c = rvr_blend(c, fog, fa);
                water++;
            } else {
                if (!done) {
                    done = true;
                    raw = L->grain ? grained(t, u, v, L->grain) : (uint16_t)t;
                    far = fa ? rvr_blend(raw, fog, fa) : raw;
                }
                c = far;
                /* a wall or a cliff: what rose since the last sample in this column */
                if (h - hd[x] > 40 && yt - y > 2 && hd[x] > -32000) {
                    c = rvr_blend(raw, 0, 9);
                    if (fa) c = rvr_blend(c, fog, fa);
                }
            }
            if (y < 0) {
                y = 0;
                open--;
            }
            uint16_t *d = out + (size_t)y * W + x;
            for (int n = yt - y; n > 0; n--, d += W) *d = c;
            yb[x] = (int16_t)y;
            hd[x] = (int16_t)h;
            spans++;
        }
    }
    while (slice < RV_SLICES) snapshot(slice++, x0, x1);
    j->samples[part] += samples;
    j->spans[part] += spans;
    j->water[part] += water;
}

/* A moon or a giant on columns x0..x1-1, where the sky shows */
static void draw_body(const job_t *j, const body_t *b, int x0, int x1)
{
    const int16_t *yb = s_yb;
    float R = b->r * (b->rr > 0 ? b->rr : 1.0f) + 1.0f;
    int ya = (int)(b->sy - R), yz = (int)(b->sy + R) + 1;
    int xa = (int)(b->sx - R), xz = (int)(b->sx + R) + 1;
    if (xa < x0) xa = x0;
    if (xz > x1) xz = x1;
    if (ya < 0) ya = 0;
    if (yz > j->p->H) yz = j->p->H;
    float ir = 1.0f / b->r;
    if (b->glow) {
        /* a second sun: a disc and a glow three times as wide */
        float R3 = b->r * 3.5f, ir3 = 1.0f / R3;
        int ya3 = (int)(b->sy - R3), yz3 = (int)(b->sy + R3) + 1, xa3 = (int)(b->sx - R3), xz3 = (int)(b->sx + R3) + 1;
        if (xa3 < x0) xa3 = x0;
        if (xz3 > x1) xz3 = x1;
        if (ya3 < 0) ya3 = 0;
        if (yz3 > j->p->H) yz3 = j->p->H;
        for (int y = ya3; y < yz3; y++) {
            uint16_t *row = j->out + (size_t)y * j->p->W;
            float dy = (float)y + 0.5f - b->sy;
            for (int x = xa3; x < xz3; x++) {
                if (y >= yb[x]) continue;
                float dx = (float)x + 0.5f - b->sx;
                float d2 = dx * dx + dy * dy;
                if (d2 < b->r * b->r) {
                    row[x] = rvr_blend(b->a, 0xFFFF, 12);
                } else {
                    float g = 1.0f - sqrtf(d2) * ir3;
                    if (g > 0) row[x] = rvr_blend(row[x], b->a, (int)(g * g * 22.0f));
                }
            }
        }
        return;
    }
    for (int y = ya; y < yz; y++) {
        uint16_t *row = j->out + (size_t)y * j->p->W;
        float my = ((float)y + 0.5f - b->sy) * ir;
        for (int x = xa; x < xz; x++) {
            if (y >= yb[x]) continue;
            float mx = ((float)x + 0.5f - b->sx) * ir;
            float d2 = mx * mx + my * my;
            /* the ring, seen tilted: an ellipse in its own frame */
            int ring_a = 0;
            bool ring_front = false;
            if (b->rr > 0) {
                float u = mx * b->ca + my * b->sa, v = -mx * b->sa + my * b->ca;
                float e = sqrtf(u * u + (v * v) / (0.26f * 0.26f));
                if (e > 1.3f && e < b->rr) {
                    float k = (e - 1.3f) / (b->rr - 1.3f);
                    /* a gap and a few bands */
                    float bandv = sinf(k * 19.0f);
                    ring_a = k > 0.55f && k < 0.62f ? 0 : (int)(14.0f + bandv * 6.0f);
                    ring_front = v > 0;
                }
            }
            uint16_t c = row[x];
            if (d2 < 1.0f && !(ring_a && ring_front)) {
                float nz = sqrtf(1.0f - d2);
                float lit = mx * b->lx + my * b->ly + nz * 0.25f;
                float k = lit < 0 ? 0.08f : 0.08f + lit * 0.95f;
                if (k > 1) k = 1;
                uint16_t base = b->a;
                if (b->bands) {
                    float v = -mx * b->sa + my * b->ca;
                    float s = sinf(v * (float)b->bands * 3.14159f + mx * 0.6f);
                    base = rvr_blend(b->a, b->b, (int)(16.0f + s * 14.0f));
                } else {
                    /* a moon's seas */
                    if ((mx + 0.3f) * (mx + 0.3f) + (my + 0.2f) * (my + 0.2f) < 0.12f ||
                        (mx - 0.25f) * (mx - 0.25f) + (my - 0.3f) * (my - 0.3f) < 0.06f)
                        base = rvr_blend(b->a, b->b, 20);
                }
                uint16_t lc = rvr_blend(0, base, (int)(k * 32.0f));
                /* the limb thins into the sky */
                int a = b->alpha;
                if (d2 > 0.9f) a = (int)((float)a * (1.0f - d2) * 10.0f);
                c = rvr_blend(c, lc, a);
            } else if (ring_a) {
                c = rvr_blend(c, b->ring, ring_a * b->alpha / 32);
            } else {
                continue;
            }
            if (ring_a && ring_front) c = rvr_blend(c, b->ring, ring_a * b->alpha / 32);
            row[x] = c;
        }
    }
}

/* The sky over what the ground left, columns x0..x1-1 */
static void sky_cols(const job_t *j, int x0, int x1)
{
    const rv_proj_t *p = j->p;
    const rw_world_t *w = j->w;
    int W = p->W;
    int16_t *yb = s_yb;
    int ymax = 0;
    for (int x = x0; x < x1; x++)
        if (yb[x] > ymax) ymax = yb[x];
    if (ymax <= 0) return;
    const uint8_t *cl = rvw_clouds();
    float f = p->f, hor = p->hor;
    uint16_t top = j->sky_top, fog = j->fog;
    bool neb = w->nebula, runs = (rvr_mode & RVR_RUNS) != 0;
    float cloud_h = (neb ? 3000.0f : w->cloud_z) - j->cam->z;
    float drift = j->cam->time * (neb ? 0.5f : 5.0f);
    uint16_t *out = j->out;
    for (int y = 0; y < ymax; y++) {
        float e = (hor - (float)y) / f;
        uint16_t sky;
        int star_a = 0;
        if (e <= 0) {
            sky = fog;
        } else {
            float t = e * 1.6f;
            if (t > 1) t = 1;
            t = sqrtf(t);
            sky = rvr_blend(fog, top, (int)(t * 32.0f));
            /* stars where the sky is dark enough: all of it at night, high
             * up at dusk */
            if (w->stars) star_a = w->night ? 32 : (int)((e - 0.18f) * 90.0f);
            if (star_a > 32) star_a = 32;
        }
        uint16_t *row = out + (size_t)y * W;
        if (e > 0.01f && cl && cloud_h > 10.0f && (w->clouds > 0 || neb || star_a > 0)) {
            float s = cloud_h / e;
            int fade = (int)((1.0f - s / (neb ? 40000.0f : RV_CLOUD_FAR)) * 40.0f);
            if (fade > 32) fade = 32;
            if (fade < 0) fade = 0;
            float k = s / f / RW_CLOUD_M * 65536.0f;
            float bx = (p->cx + s * p->fx + drift) / RW_CLOUD_M * 65536.0f;
            float by = (p->cy + s * p->fy) / RW_CLOUD_M * 65536.0f;
            int32_t du = (int32_t)(p->rx * k), dv = (int32_t)(p->ry * k);
            /* counted from column 0, so that where the halves (or the
             * strips) meet changes nothing */
            int32_t u = (int32_t)(bx - p->cxo * p->rx * k) + du * x0;
            int32_t v = (int32_t)(by - p->cxo * p->ry * k) + dv * x0;
            /* overhead many pixels in a row see the same of the clouds (a
             * star is a sixteenth of a texel) */
            int ks = star_a > 0 ? 12 : 16;
            uint32_t ku = ~0u, kv = ~0u;
            uint16_t c = sky;
            for (int x = x0; x < x1; x++, u += du, v += dv) {
                if (y >= yb[x]) continue;
                uint32_t nu = (uint32_t)u >> ks, nv = (uint32_t)v >> ks;
                if (nu == ku && nv == kv && runs) {
                    row[x] = c;
                    continue;
                }
                ku = nu;
                kv = nv;
                int d = cl[((((uint32_t)v >> 16) & 255) << 8) | (((uint32_t)u >> 16) & 255)];
                c = sky;
                if (star_a > 0 && (neb || d < 8)) {
                    uint32_t hs = ((uint32_t)u >> 12) * 0x9E3779B1u ^ ((uint32_t)v >> 12) * 0x85EBCA77u;
                    if ((hs >> 24) == 0x5A) c = rvr_blend(c, 0xFFFF, star_a);
                    else if ((hs >> 22) == 0x1A7) c = rvr_blend(c, 0xBE7F, star_a >> 1);
                }
                if (d && fade) {
                    if (neb) {
                        uint16_t nc = rvr_blend(j->neb_b, j->neb_a, d >> 3);
                        c = rvr_blend(c, nc, (d * fade) >> 10);
                    } else {
                        c = rvr_blend(c, j->cloud[d >> 4], (d * fade) >> 8);
                    }
                }
                row[x] = c;
            }
            continue;
        }
        for (int x = x0; x < x1; x++)
            if (y < yb[x]) row[x] = sky;
    }
    for (int i = 0; i < j->nbody; i++) draw_body(j, &j->body[i], x0, x1);
    /* the sun or the moon: a glow and a disc */
    if (j->sun_on) {
        float r = j->sun_r, R = r * (j->moon ? 6.0f : 5.0f);
        int ya = (int)(j->sun_y - R), yz = (int)(j->sun_y + R) + 1;
        int xa = (int)(j->sun_x - R), xz = (int)(j->sun_x + R) + 1;
        if (xa < x0) xa = x0;
        if (xz > x1) xz = x1;
        if (ya < 0) ya = 0;
        if (yz > p->H) yz = p->H;
        float ir = 1.0f / R;
        for (int y = ya; y < yz; y++) {
            uint16_t *row = out + (size_t)y * W;
            float dy = (float)y - j->sun_y;
            for (int x = xa; x < xz; x++) {
                if (y >= yb[x]) continue;
                float dx = (float)x - j->sun_x;
                float d = sqrtf(dx * dx + dy * dy);
                int a;
                if (d < r) {
                    a = 32;
                } else {
                    float g = 1.0f - d * ir;
                    if (g <= 0) continue;
                    a = (int)(g * g * (j->moon ? 12.0f : 22.0f));
                }
                row[x] = rvr_blend(row[x], j->sun_col, a);
            }
        }
    }
}

/* The ground and the sky of a half of the columns. The first half may have
 * something to make before (the frame's triangles), while the other core is
 * already at the ground: its half is narrower for it. */
static void ground_sky(void *arg, int part)
{
    job_t *j = (job_t *)arg;
    int x0 = part ? j->xs : 0, x1 = part ? j->p->W : j->xs;
    uint32_t t = rvr_now_us();
    if (!part && j->prep) {
        j->prep(j->prep_arg);
        j->us_prep = rvr_now_us() - t;
        t += j->us_prep;
    }
    ground_cols(j, part, x0, x1);
    uint32_t b = rvr_now_us();
    sky_cols(j, x0, x1);
    j->t_done[part] = rvr_now_us();
    j->us_gnd[part] = b - t;
    j->us_sky[part] = j->t_done[part] - b;
}

static void probe(const job_t *j)
{
    uint16_t *line = (uint16_t *)rv_malloc_fast((size_t)j->p->W * 2);
    for (int i = 0; i < RVR_P_N; i++) rvr_probe[i] = ~0u;
    for (int n = 0; n < 3; n++)
        for (int i = 0; i < RVR_P_N; i++) {
            job_t k = *j;
            if (i == RVR_P_NOWRITE) {
                if (!line) continue;
                k.out = line;
                k.stride = 0;
            }
            k.single = i == RVR_P_SINGLE;
            k.covered = i == RVR_P_COVERED;
            uint32_t t = rvr_now_us();
            ground_cols(&k, 0, 0, j->p->W);
            t = rvr_now_us() - t;
            if (t < rvr_probe[i]) rvr_probe[i] = t;
        }
    rv_free_fast(line);
}

static void over_half(void *arg, int part)
{
    job_t *j = (job_t *)arg;
    int H = j->p->H;
    int y0 = part ? j->ys : 0, y1 = part ? H : j->ys;
    if (j->over) j->over(j->over_arg, j->out, j->p->W, H, y0, y1);
    j->t_done[part] = rvr_now_us();
}

/* The halves' share, moved each frame so they end together (Corsario's:
 * the second half runs on LVGL's core, behind the frame LVGL presents) */
static float s_share_g = 0.5f, s_share_o = 0.5f;

static void balance(float *share, const job_t *j, int n, uint32_t first)
{
    /* 'first': what the first half does before its share, whatever its size */
    float a = (float)(j->t_done[0] - j->t_start) - (float)first, b = (float)(j->t_done[1] - j->t_start);
    float n0 = (float)n * *share, n1 = (float)n - n0;
    if (a <= 0 || b <= 0 || n0 < 1 || n1 < 1) return;
    float ra = a / n0, rb = b / n1;
    float want = (rb * (float)n - (float)first) / ((ra + rb) * (float)n);
    *share += (want - *share) * 0.25f;
    if (*share < 0.1f) *share = 0.1f;
    if (*share > 0.8f) *share = 0.8f;
}

float rvr_share(int pass)
{
    return pass ? s_share_o : s_share_g;
}

/* The pools' palette for the frame: a band of distance, a depth, a shade.
 * The shades run up and down (a triangle), so the shimmer moving along
 * them never jumps. */
static void make_palette(const rw_world_t *w, const rv_cam_t *cam, float camh, uint16_t fog, uint16_t top)
{
    if (w->liquid <= 0) return;
    float above = camh;
    if (above < 1) above = 1;
    float lit = w->liq_glow ? 1.0f : (w->night ? 0.42f : 0.55f + 0.4f * w->sun[2]);
    uint16_t body[NDEP];
    for (int d = 0; d < NDEP; d++) {
        float t = sqrtf((float)d / (NDEP - 1));
        uint32_t a = w->liq_shallow, b = w->liq_deep;
        float r = ((float)((a >> 16) & 255) * (1 - t) + (float)((b >> 16) & 255) * t) * lit;
        float g = ((float)((a >> 8) & 255) * (1 - t) + (float)((b >> 8) & 255) * t) * lit;
        float bl = ((float)(a & 255) * (1 - t) + (float)(b & 255) * t) * lit;
        uint32_t rgb = ((uint32_t)(r > 255 ? 255 : r) << 16) | ((uint32_t)(g > 255 ? 255 : g) << 8) |
                       (uint32_t)(bl > 255 ? 255 : bl);
        body[d] = rvr_565(rgb);
    }
    uint16_t hi = w->liq_glow ? rvr_565(0xE8FFD0) : rvr_blend(top, 0xFFFF, w->night ? 4 : 16);
    float pulse = w->liq_glow ? 0.5f + 0.5f * sinf(cam->time * 1.7f) : 0;
    for (int b = 0; b < NB; b++) {
        float z = 12.0f * exp2f(((float)b + 0.5f) / 2.3f);
        float e = above / z;
        float t = e * 1.6f;
        if (t > 1) t = 1;
        uint16_t refl = rvr_blend(fog, top, (int)(sqrtf(t) * 32.0f));
        float g = 1.0f - e;
        if (g < 0) g = 0;
        /* a still pool mirrors more of the sky the flatter it is seen */
        float fb = (w->liq_glow ? 0.10f : 0.30f) + 0.6f * g * g * g;
        for (int d = 0; d < NDEP; d++) {
            uint16_t *row = s_pal[b][d];
            for (int s = 0; s < NSH; s++) {
                int tri = s < NSH / 2 ? s : NSH - 1 - s;            /* 0..7..0 */
                float F = fb + ((float)tri - 3.5f) * 0.045f;
                if (F < 0.03f) F = 0.03f;
                if (F > 1.0f) F = 1.0f;
                uint16_t c = rvr_blend(body[d], refl, (int)(F * 32.0f));
                if (tri >= 7) c = rvr_blend(c, hi, w->liq_glow ? (int)(8.0f + pulse * 10.0f) : 10);
                row[s] = c;
            }
        }
    }
}

void rvr_frame(const rw_world_t *w, const rv_cam_t *cam, const rv_proj_t *p, uint16_t *out, rv_prep_fn prep,
               void *prep_arg, rv_over_fn over, void *over_arg, rv_prof_t *prof)
{
    if (prep && !(rvr_mode & RVR_BESIDE)) {
        prep(prep_arg);
        prep = NULL;
    }
    uint32_t t0 = rvr_now_us();
    job_t j;
    memset(&j, 0, sizeof j);
    j.w = w;
    j.cam = cam;
    j.p = p;
    j.out = out;
    j.stride = p->W;
    j.over = over;
    j.over_arg = over_arg;
    j.prep = prep;
    j.prep_arg = prep_arg;
    bool fast = (rvr_mode & RVR_FAST) && s_yb_fast && s_hd_fast;
    s_yb = fast ? s_yb_fast : s_yb_slow;
    s_hd = fast ? s_hd_fast : s_hd_slow;
    j.camh = (int)(cam->z * RW_HU);
    j.fog = rvr_565(w->fog);
    j.sky_top = rvr_565(w->sky_top);
    j.cloud_lit = rvr_565(w->cloud_lit);
    j.cloud_dark = rvr_565(w->cloud_dark);
    j.neb_a = rvr_565(w->neb_a);
    j.neb_b = rvr_565(w->neb_b);
    j.sun_col = rvr_565(w->night ? 0xE4F0F4 : (w->sun_col | 0x404040));
    j.moon = w->night;
    for (int i = 0; i < 16; i++) j.cloud[i] = rvr_blend(j.cloud_lit, j.cloud_dark, i);
    if (cam->flash > 0) {
        int a = (int)(cam->flash * 14.0f);
        j.fog = rvr_blend(j.fog, 0xFE60, a);
    }
    s_occ_w = p->W;
    float ground = rvw_height(w, cam->x, cam->y);
    make_lines(p->f, cam->z - ground);
    make_palette(w, cam, cam->z - w->liquid, j.fog, j.sky_top);
    j.top_u = (int)(w->hmax * RW_HU) + 2;

    /* the lines: from the first that can show anything to the fog's end. The
     * nearest is where the frame's bottom row meets the highest ground round
     * the eye. */
    float f = p->f;
    float zfar = w->fog_far;
    float hmax = 0;
    for (int gy = -2; gy <= 2; gy++)
        for (int gx = -2; gx <= 2; gx++) {
            float h = rvw_height(w, rvw_wrap(cam->x + (float)gx * 20.0f), rvw_wrap(cam->y + (float)gy * 20.0f));
            if (h > hmax) hmax = h;
        }
    float above = cam->z - hmax;
    float zfirst = RV_ZNEAR;
    if (above > 0 && (float)p->H > p->hor) zfirst = above * f / ((float)p->H - p->hor) * 0.97f;
    float inv_texm = 1.0f / RW_TEXM;
    float above_l = cam->z - w->liquid;
    float sun_el = asinf(w->sun[2]);
    const float spread = 0.07f;
    int nl = 0, l0 = 0;
    for (int i = 0; i < s_nlz && s_lz[i] < zfar; i++) {
        float z = s_lz[i];
        if (z < zfirst) {
            l0 = i + 1;
            continue;
        }
        line_t *L = &s_line[i];
        L->z = z;
        L->kf = f / z / RW_HU;
        float spacing = z / f * inv_texm;
        int lev = 0;
        while (lev < RW_LEVELS - 1 && spacing > (float)(2 << lev) * 0.75f) lev++;
        float sc = inv_texm / (float)(1 << lev) * 65536.0f;
        float lx = p->cx + p->fx * z - p->rx * (p->cxo / f) * z;
        float ly = p->cy + p->fy * z - p->ry * (p->cxo / f) * z;
        float sx = p->rx * (z / f), sy = p->ry * (z / f);
        L->u0 = (int32_t)(lx * sc);
        L->v0 = (int32_t)(ly * sc);
        L->du = (int32_t)(sx * sc);
        L->dv = (int32_t)(sy * sc);
        L->lev = (uint8_t)lev;
        float fa = (z - w->fog_near) / (zfar - w->fog_near);
        L->fog = (uint8_t)(fa <= 0 ? 0 : fa >= 1 ? 32 : (int)(fa * fa * 0.3f * 32.0f + fa * 0.7f * 32.0f));
        int band = (int)(log2f(z / 12.0f) * 2.3f);
        L->pal = &s_pal[band < 0 ? 0 : band >= NB ? NB - 1 : band][0][0];
        /* the shimmer: ripples running in, slower far away */
        L->sh = (uint8_t)((int)(z * 0.9f - cam->time * 7.0f) & (NSH - 1));
        /* the sun's glitter on a still pool */
        float gk = w->liq_glow ? 0 : 1.0f - fabsf(atan2f(above_l, z) - sun_el) / spread;
        L->glint = (uint8_t)(gk > 0 ? (int)(gk * 32.0f) : 0);
        L->grain = (uint8_t)(lev == 0 && z < 45.0f ? (z < 25.0f ? 3 : 2) : 0);
        nl = i + 1;
    }
    j.nl = nl;
    j.l0 = l0;

    /* the sun's place on the frame, and its glitter's columns */
    memset(s_gcol, 0, (size_t)p->W);
    {
        const float *sd = w->sun;
        float d = sd[0] * p->fx + sd[1] * p->fy;
        if (d > 0.05f) {
            float lat = sd[0] * p->rx + sd[1] * p->ry;
            j.sun_x = p->cxo + f * lat / d;
            j.sun_y = p->hor - f * sd[2] / d;
            j.sun_r = f * (w->night ? 0.02f : 0.016f);
            j.sun_on = !w->night;      /* at night the moon is one of the bodies */
            float as = atan2f(lat, d);
            static float s_cola[RV_MAXW_COLS];
            static int s_cola_w;
            static float s_cola_f;
            if (s_cola_w != p->W || s_cola_f != f) {
                for (int x = 0; x < p->W && x < RV_MAXW_COLS; x++) s_cola[x] = atan2f((float)x - p->cxo, f);
                s_cola_w = p->W;
                s_cola_f = f;
            }
            float iw = 1.0f / 0.06f;
            if (w->liquid > 0 && !w->liq_glow)
                for (int x = 0; x < p->W && x < RV_MAXW_COLS; x++) {
                    float g = 1.0f - fabsf(s_cola[x] - as) * iw;
                    if (g > 0) s_gcol[x] = (uint8_t)(g * 32.0f);
                }
        }
    }
    /* the bodies: where each is on the frame, lit from the sun's side */
    j.nbody = 0;
    float sun_az = atan2f(w->sun[1], w->sun[0]);
    for (int i = 0; i < w->nbody; i++) {
        const rw_body_t *wb = &w->body[i];
        float dir[3] = { cosf(wb->el) * cosf(wb->az), cosf(wb->el) * sinf(wb->az), sinf(wb->el) };
        float d = dir[0] * p->fx + dir[1] * p->fy;
        if (d < 0.05f) continue;
        float lat = dir[0] * p->rx + dir[1] * p->ry;
        body_t *b = &j.body[j.nbody];
        b->sx = p->cxo + f * lat / d;
        b->sy = p->hor - f * dir[2] / d;
        b->r = f * wb->r;
        float R = b->r * (wb->ring > 0 ? wb->ring : 1.0f);
        if (b->sx + R < 0 || b->sx - R > (float)p->W || b->sy + R < 0) continue;
        /* the sun's side across the face: by the difference of bearings and heights */
        float da = sun_az - wb->az;
        while (da > 3.14159f) da -= 6.28318f;
        while (da < -3.14159f) da += 6.28318f;
        float lx = -sinf(da), ly = -(asinf(w->sun[2]) - wb->el);
        float ll = sqrtf(lx * lx + ly * ly);
        b->lx = ll > 0 ? lx / ll : 1;
        b->ly = ll > 0 ? ly / ll : 0;
        b->ca = cosf(wb->tilt);
        b->sa = sinf(wb->tilt);
        b->a = rvr_565(wb->col_a);
        b->b = rvr_565(wb->col_b);
        b->ring = rvr_blend(b->a, 0xFFFF, 10);
        b->bands = wb->bands;
        b->rr = wb->ring;
        /* by day a body is pale behind the air */
        b->alpha = w->night ? 32 : (w->kind == RW_ESCARCHA || w->kind == RW_BRASA ? 30 : w->kind == RW_PRISMA ? 26 : 20);
        b->glow = wb->glow;
        j.nbody++;
    }

    if (rvr_mode & RVR_PROBE) probe(&j);
    uint32_t t1 = rvr_now_us();
    j.xs = ((int)((float)p->W * s_share_g) + 1) & ~1;
    j.t_start = t1;
    if (s_split && s_split(ground_sky, &j)) {
        balance(&s_share_g, &j, p->W, j.us_prep);
    } else {
        ground_sky(&j, 0);
        ground_sky(&j, 1);
    }
    uint32_t t2 = rvr_now_us();
    j.ys = (int)((float)p->H * s_share_o);
    j.t_start = t2;
    if (s_split && s_split(over_half, &j)) {
        balance(&s_share_o, &j, p->H, 0);
    } else {
        over_half(&j, 0);
        over_half(&j, 1);
    }
    uint32_t t3 = rvr_now_us();
    if (prof) {
        prof->us_pre = t1 - t0;
        prof->us_gnd_cpu = j.us_gnd[0] + j.us_gnd[1];
        prof->us_sky_cpu = j.us_sky[0] + j.us_sky[1];
        prof->us_ground = t2 - t1;
        prof->us_over = t3 - t2;
        prof->us_total = t3 - t0;
        prof->samples = j.samples[0] + j.samples[1];
        prof->spans = j.spans[0] + j.spans[1];
        prof->water = j.water[0] + j.water[1];
        prof->lines = (uint32_t)(nl - l0);
    }
}
