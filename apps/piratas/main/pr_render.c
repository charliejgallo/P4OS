/*
 * CORSARIO - the 3D (see pr_render.h)
 */
#include "pr_render.h"
#include "pr_mem.h"

#include <math.h>
#include <string.h>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

#define PR_MAXL     640         /* lines of equal depth, at most */
#define PR_ZNEAR    1.0f
#define PR_CLOUD_FAR 5000.0f
#define NB          16          /* the water palette's bands of distance */
#define NPI         20          /* its entries a depth: 16 shades, 4 foams */
#define NDEP        8
#define PR_MAXW_COLS 640

typedef uint32_t __attribute__((may_alias)) px2_t;     /* two pixels at once */

typedef struct {
    float    kf;                /* pixels a height unit */
    float    z;
    int32_t  u0, v0, du, dv;    /* 16.16 texels of the level */
    uint32_t ph[PS_COMP];       /* the waves' phases at the line's first column */
    int32_t  dph[PS_COMP];
    const uint32_t *lut;        /* the wave tables of its distance; NULL: a flat sea */
    const uint16_t *pal;        /* its band of the water's palette */
    uint8_t  lev, fog, glint, short_waves;   /* short_waves: the two short trains count here */
} line_t;

static int16_t  *s_yb;          /* per column: the topmost row drawn */
static int16_t  *s_hd;          /* ... and the height drawn there */
static int16_t  *s_fast;        /* both, in internal RAM (PRR_FAST); NULL if there was none */
static int16_t  *s_slow_yb, *s_slow_hd;
static int16_t  *s_occ;         /* PR_SLICES rows of W: the covered rows at each slice */
static uint8_t  *s_gcol;        /* per column: how near the sun's glitter */
static line_t   *s_line;
static float    *s_lz;
static int       s_nlz;
static int       s_capw, s_caph;
static int       s_occ_w;
static pw_split_fn s_split;
int prr_mode = PRR_RUNS | PRR_BESIDE | PRR_FAST;
static uint16_t  s_pal[NB][NDEP][NPI];
static uint8_t   s_damp[32];

/* the depths at which the covered rows are kept */
static const float SLICE_Z[PR_SLICES] = { 9, 13, 18, 24, 32, 44, 60, 90, 140, 220, 350, 600 };

#ifdef PR_BENCH
/* the bench: which 128-byte lines of each level a frame reads */
static uint8_t s_touched[PW_LEVELS][(PW_N * PW_N * 4 / 128) / 8];
uint32_t prr_lines_read;

static void prr_touch(int lev, uint32_t idx)
{
    uint32_t line = idx * 4 / 128;
    uint8_t *b = &s_touched[lev][line >> 3];
    if (!(*b & (1u << (line & 7)))) {
        *b |= (uint8_t)(1u << (line & 7));
        prr_lines_read++;
    }
}

void prr_touch_reset(void)
{
    memset(s_touched, 0, sizeof s_touched);
    prr_lines_read = 0;
}
#endif

void prr_set_split(pw_split_fn split)
{
    s_split = split;
}

/* The lines' depths for an eye camh metres over the sea: close together
 * near (each a texel or less), and far apart where many would land on the
 * same row of a flat sea (a low eye sees the far water edge on). Islands
 * there keep a line every 3.5 % of the distance. */
static void make_lines(float f, float camh)
{
    float z = PR_ZNEAR;
    if (camh < 2) camh = 2;
    float kflat = 0.75f / (f * camh);
    s_nlz = 0;
    while (z < 1500.0f && s_nlz < PR_MAXL) {
        s_lz[s_nlz++] = z;
        float dz = z * (0.0115f + z * 0.000016f);
        float flat = z * z * kflat;
        if (flat > z * 0.035f) flat = z * 0.035f;
        if (flat > dz) dz = flat;
        if (dz < 0.2f) dz = 0.2f;
        z += dz;
    }
}

bool prr_init(int maxW, int maxH)
{
    if (s_line && s_capw >= maxW && s_caph >= maxH) return true;
    prr_free();
    s_yb = (int16_t *)pr_malloc((size_t)maxW * 2);
    s_hd = (int16_t *)pr_malloc((size_t)maxW * 2);
    /* the same two in internal RAM, 2.5 KB while the game is open: read and
     * written at every sample of the world. Without them, those in PSRAM */
    s_fast = (int16_t *)pr_malloc_fast((size_t)maxW * 4);
    s_occ = (int16_t *)pr_malloc((size_t)maxW * 2 * PR_SLICES);
    s_gcol = (uint8_t *)pr_malloc((size_t)maxW);
    s_line = (line_t *)pr_malloc(sizeof(line_t) * PR_MAXL);
    s_lz = (float *)pr_malloc(sizeof(float) * PR_MAXL);
    if (!s_yb || !s_hd || !s_occ || !s_gcol || !s_line || !s_lz) {
        prr_free();
        return false;
    }
    s_slow_yb = s_yb;
    s_slow_hd = s_hd;
    s_capw = maxW;
    s_caph = maxH;
    /* the waves shrink over the shallows: by the depth's step */
    for (int d = 0; d < 32; d++) s_damp[d] = (uint8_t)(d >= 7 ? 16 : 3 + d * 2);
    return true;
}

void prr_free(void)
{
    pr_free(s_slow_yb ? s_slow_yb : s_yb);
    pr_free(s_slow_hd ? s_slow_hd : s_hd);
    s_slow_yb = s_slow_hd = NULL;
    pr_free_fast(s_fast);
    s_fast = NULL;
    pr_free(s_occ);
    pr_free(s_gcol);
    pr_free(s_line);
    pr_free(s_lz);
    s_yb = s_hd = s_occ = NULL;
    s_gcol = NULL;
    s_line = NULL;
    s_lz = NULL;
    s_capw = s_caph = 0;
}

/* --------------------------------------------------------------------------
 * The projection
 * -------------------------------------------------------------------------- */

void prr_setup(const pr_cam_t *cam, int W, int H, pr_proj_t *p)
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
    p->step = W > 512 && !(prr_mode & PRR_EVERY) ? 2 : 1;
}

bool prr_project(const pr_proj_t *p, float x, float y, float z, float *sx, float *sy, float *depth)
{
    float dx = prw_d(x - p->cx), dy = prw_d(y - p->cy), dz = z - p->cz;
    float d = dx * p->fx + dy * p->fy;
    if (d < 0.3f) return false;
    float lat = dx * p->rx + dy * p->ry;
    float id = 1.0f / d;
    *sx = p->cxo + p->f * lat * id;
    *sy = p->hor - p->f * dz * id;
    if (depth) *depth = d;
    return true;
}

void prr_order_far(const void *depth, int stride, int n, uint16_t *ord)
{
    static uint16_t key[PR_ORDER_MAX], tmp[PR_ORDER_MAX];
    uint32_t cnt[256];
    if (n > PR_ORDER_MAX) n = PR_ORDER_MAX;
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

int prr_occ_slice(float depth)
{
    int k = -1;
    for (int i = 0; i < PR_SLICES; i++)
        if (SLICE_Z[i] <= depth - 2.0f) k = i;
    return k;
}

const int16_t *prr_occ(int k)
{
    if (k < 0 || k >= PR_SLICES || !s_occ) return NULL;
    return s_occ + (size_t)k * s_occ_w;
}

/* --------------------------------------------------------------------------
 * A frame
 * -------------------------------------------------------------------------- */

typedef struct {
    const pw_world_t *w;
    const pr_cam_t   *cam;
    const pr_proj_t  *p;
    uint16_t         *out;
    int               nl, l0;
    int               camh;     /* units */
    int               capthr;   /* the wave's height in units over which its crest foams */
    int               top_u;    /* the highest anything is, units: the world's top or a crest */
    int               wtop_u;   /* the highest a wave can be, units */
    int               tfoam;    /* the shore foam's phase */
    uint16_t          fog, sky_top, cloud_lit, cloud_dark, sun_col;
    float             sun_x, sun_y, sun_r;
    bool              sun_on, moon;
    pr_over_fn        over;
    void             *over_arg;
    uint32_t          samples[2], spans[2], water[2];
    int               xs, ys;   /* where the two halves meet: a column, a row */
    uint32_t          t_start, t_done[2];
    uint32_t          us_gnd[2], us_sky[2];
    uint16_t          cloud[16];    /* a cloud's colour by how thick it is */
    pr_prep_fn        prep;     /* the first half runs it before its columns */
    void             *prep_arg;
    uint32_t          us_prep;
} job_t;

/* The shore: lines of foam running in, and the wash on the sand */
static inline int shore(int si, int d5, int nz, int tf)
{
    if (d5 <= 1) return 17 + (nz & 1);
    int ph = (d5 * 28 + (nz & 15) * 3 + tf) & 255;
    return ph < 72 - d5 * 7 ? 16 + (d5 < 4 ? 2 : 1) : si;
}

static void snapshot(int k, int x0, int x1, int st)
{
    int16_t *o = s_occ + (size_t)k * s_occ_w;
    if (st == 1) {
        memcpy(o + x0, s_yb + x0, (size_t)(x1 - x0) * 2);
        return;
    }
    for (int x = x0; x < x1; x += 2) o[x] = o[x + 1] = s_yb[x];
}

/* The world: columns x0..x1-1, one by one or, over 512 wide, in pairs that
 * share a sample (st 2, Explorador's): compiled once for each */
static inline __attribute__((always_inline)) void ground_by(job_t *j, int part, int x0, int x1, const int st)
{
    const pr_proj_t *p = j->p;
    int W = p->W, H = p->H;
    int16_t *yb = s_yb, *hd = s_hd;
    for (int x = x0; x < x1; x++) {
        yb[x] = (int16_t)H;
        hd[x] = -32000;
    }
    int open = (x1 - x0) / st;
    uint32_t samples = 0, spans = 0, water = 0;
    float hor = p->hor;
    float camh = (float)j->camh;
    uint16_t fog = j->fog, sunc = j->sun_col;
    int capthr = j->capthr, tf = j->tfoam;
    const uint8_t *damp = s_damp, *gcol = s_gcol;
    const bool runs = (prr_mode & PRR_RUNS) != 0;
    int slice = 0, low = H, look = 0;
    uint16_t *out = j->out;
    for (int li = j->l0; li < j->nl && open > 0; li++) {
        const line_t *L = &s_line[li];
        while (slice < PR_SLICES && L->z >= SLICE_Z[slice]) snapshot(slice++, x0, x1, st);
        int lg = PW_LG - L->lev;
        uint32_t mk = (1u << lg) - 1;
        const uint32_t *map = j->w->lev[L->lev];
        float kf = L->kf, base = hor + camh * kf;
        /* a column already covered above where the highest thing of the
         * world (or the highest crest) would reach at this depth needs no
         * sample: no map read, no waves (behind an island, mostly) */
        int ylim = (int)(base - (float)j->top_u * kf) - 1;
        if (ylim < 0) ylim = 0;
        int ywave = (int)(base - (float)j->wtop_u * kf) - 1;
        /* and a line where they all are, nothing. 'low' is the lowest
         * column's row, looked at every eight lines: they only go up */
        if (--look < 0) {
            look = 7;
            low = 0;
            for (int x = x0; x < x1; x += st)
                if (yb[x] > low) low = yb[x];
        }
        if (runs && low <= ylim) continue;
        int32_t du = L->du, dv = L->dv;
        int32_t u = L->u0 + du * x0, v = L->v0 + dv * x0;
        int fa = L->fog, gl = L->glint;
        const uint32_t *lut = L->lut;
        const uint16_t *pal = L->pal;
        int sw = L->short_waves;
        int hb = (sw ? 4 : 2) * PS_HBIAS, sb = (sw ? 4 : 2) * PS_SBIAS;
        uint32_t p0 = L->ph[0] + (uint32_t)L->dph[0] * (uint32_t)x0, p1 = L->ph[1] + (uint32_t)L->dph[1] * (uint32_t)x0;
        uint32_t p2 = L->ph[2] + (uint32_t)L->dph[2] * (uint32_t)x0, p3 = L->ph[3] + (uint32_t)L->dph[3] * (uint32_t)x0;
        uint32_t d0 = (uint32_t)L->dph[0], d1 = (uint32_t)L->dph[1], d2 = (uint32_t)L->dph[2], d3 = (uint32_t)L->dph[3];
        if (st == 2) {          /* between the two columns */
            u += du >> 1;
            v += dv >> 1;
            p0 += (uint32_t)(L->dph[0] >> 1);
            p1 += (uint32_t)(L->dph[1] >> 1);
            p2 += (uint32_t)(L->dph[2] >> 1);
            p3 += (uint32_t)(L->dph[3] >> 1);
            du *= 2;
            dv *= 2;
            d0 *= 2;
            d1 *= 2;
            d2 *= 2;
            d3 *= 2;
        }
        /* Near the eye many columns in a row see the same texel, and what
         * the texel is, how high it lands and its colour are the same for
         * all: worked out once. Not the waved water, whose height and shade
         * move from one column to the next: it only saves the map's read. */
        uint32_t ku = ~0u, kv = ~0u, t = 0;
        int h0 = 0, yh = 0;
        uint16_t far = 0;
        bool done = false;
        for (int x = x0; x < x1; x += st, u += du, v += dv, p0 += d0, p1 += d1, p2 += d2, p3 += d3) {
            int yt = yb[x];
            if (yt <= ylim) continue;
            uint32_t nu = (uint32_t)u >> 16, nv = (uint32_t)v >> 16;
            if (nu != ku || nv != kv || !runs) {
                ku = nu;
                kv = nv;
                t = map[prw_idx(nu & mk, nv & mk, lg)];
#ifdef PR_BENCH
                prr_touch(L->lev, prw_idx(nu & mk, nv & mk, lg));
#endif
                h0 = (int)((t >> 16) & PW_HMASK);
                yh = (int)(base - (float)h0 * kf);
                done = false;
                samples++;
            }
            int h = h0, y = yh;
            uint16_t c;
            if (t & PW_WATER) {
                if (yt <= ywave) continue;
                int si;
                if (lut) {
                    int d5 = (int)(t & 31), nz = (int)((t >> 5) & 63);
                    uint32_t acc = lut[p0 >> 24] + lut[256 + (p1 >> 24)];
                    if (sw) acc += lut[512 + (p2 >> 24)] + lut[768 + (p3 >> 24)];
                    int hw = (int)(acc & 0xFFFF) - hb;
                    int sl = (int)(acc >> 16) - sb;
                    h += (hw * damp[d5]) >> 4;
                    y = (int)(base - (float)h * kf);
                    if (y >= yt) continue;
                    si = 8 - ((sl * 7) >> 6);
                    if (si < 0) si = 0;
                    if (si > 15) si = 15;
                    int cap = capthr + (nz & 15) * 2;
                    if (hw > cap) {
                        int fo = (hw - cap) >> 3;
                        si = 16 + (fo > 3 ? 3 : fo);
                    }
                    if (d5 < 9) si = shore(si, d5, nz, tf);
                    c = pal[(d5 >> 2) * NPI + si];
                    if (gl && si >= 11 && si < 16) {
                        int g = gcol[x] * gl;
                        if (g) c = prr_blend(c, sunc, g >> 5);
                    }
                    if (fa) c = prr_blend(c, fog, fa);
                } else {
                    /* the far sea, flat: no shade of it glitters */
                    if (y >= yt) continue;
                    if (!done) {
                        int d5 = (int)(t & 31), nz = (int)((t >> 5) & 63);
                        done = true;
                        si = 7 + (nz & 1);
                        if (d5 < 9) si = shore(si, d5, nz, tf);
                        far = pal[(d5 >> 2) * NPI + si];
                        if (fa) far = prr_blend(far, fog, fa);
                    }
                    c = far;
                }
#ifdef PR_BENCH
                water++;
#endif
            } else {
                if (y >= yt) continue;
                /* a wall or a cliff: what rose since the last sample in this column */
                if (h - hd[x] > 40 && yt - y > 2 && hd[x] > -32000) {
                    c = prr_blend((uint16_t)t, 0, 9);
                    if (fa) c = prr_blend(c, fog, fa);
                } else {
                    if (!done) {
                        done = true;
                        far = fa ? prr_blend((uint16_t)t, fog, fa) : (uint16_t)t;
                    }
                    c = far;
                }
            }
            if (y < 0) {
                y = 0;
                open--;
            }
            uint16_t *d = out + (size_t)y * W + x;
            if (st == 2) {
                uint32_t cc = c | ((uint32_t)c << 16);
                for (int n = yt - y; n > 0; n--, d += W) *(px2_t *)d = cc;
            } else {
                for (int n = yt - y; n > 0; n--, d += W) *d = c;
            }
            yb[x] = (int16_t)y;
            hd[x] = (int16_t)h;
#ifdef PR_BENCH
            spans++;
#endif
        }
    }
    while (slice < PR_SLICES) snapshot(slice++, x0, x1, st);
    if (st == 2)
        for (int x = x0; x < x1; x += 2) yb[x + 1] = yb[x];
    j->samples[part] = samples;
    j->spans[part] = spans;
    j->water[part] = water;
}

static void ground_cols(job_t *j, int part, int x0, int x1)
{
    if (j->p->step == 2) ground_by(j, part, x0, x1, 2);
    else ground_by(j, part, x0, x1, 1);
}

/* The sky over what the ground left, columns x0..x1-1 */
static void sky_cols(const job_t *j, int x0, int x1)
{
    const pr_proj_t *p = j->p;
    const pw_world_t *w = j->w;
    int W = p->W;
    int16_t *yb = s_yb;
    int ymax = 0;
    for (int x = x0; x < x1; x++)
        if (yb[x] > ymax) ymax = yb[x];
    if (ymax <= 0) return;
    const uint8_t *cl = prw_clouds();
    float f = p->f, hor = p->hor;
    uint16_t top = j->sky_top, fog = j->fog;
    float cloud_h = w->cloud_z - j->cam->z;
    float drift = j->cam->time * (w->rain ? 14.0f : 6.0f);
    bool stars = w->stars, runs = (prr_mode & PRR_RUNS) != 0;
    uint16_t *out = j->out;
    for (int y = 0; y < ymax; y++) {
        float e = (hor - (float)y) / f;
        uint16_t sky;
        if (e <= 0) {
            sky = fog;
        } else {
            float t = e * 1.6f;
            if (t > 1) t = 1;
            t = sqrtf(t);
            sky = prr_blend(fog, top, (int)(t * 32.0f));
        }
        uint16_t *row = out + (size_t)y * W;
        if (e > 0.01f && cl && cloud_h > 10.0f) {
            float s = cloud_h / e;
            int fade = (int)((1.0f - s / PR_CLOUD_FAR) * 40.0f);
            if (fade > 32) fade = 32;
            if (fade > 0) {
                float k = s / f / PW_CLOUD_M * 65536.0f;
                float bx = (p->cx + s * p->fx + drift) / PW_CLOUD_M * 65536.0f;
                float by = (p->cy + s * p->fy) / PW_CLOUD_M * 65536.0f;
                int32_t du = (int32_t)(p->rx * k), dv = (int32_t)(p->ry * k);
                /* counted from column 0, so that where the halves meet
                 * changes nothing */
                int32_t u = (int32_t)(bx - p->cxo * p->rx * k) + du * x0;
                int32_t v = (int32_t)(by - p->cxo * p->ry * k) + dv * x0;
                const int st = p->step;
                du *= st;
                dv *= st;
                /* overhead many pixels in a row see the same of the clouds
                 * (a star is a sixteenth of a texel) */
                int ks = stars ? 12 : 16;
                uint32_t ku = ~0u, kv = ~0u;
                uint16_t c = sky;
                /* a star smaller than a pair of columns is in one of them
                 * only, or it would be a dash */
                bool dot = st == 2 && (du < 0 ? -du : du) + (dv < 0 ? -dv : dv) >= 1 << 12;
                for (int x = x0; x < x1; x += st, u += du, v += dv) {
                    if (y >= yb[x]) continue;
                    uint32_t nu = (uint32_t)u >> ks, nv = (uint32_t)v >> ks;
                    if (nu == ku && nv == kv && runs) {
                        row[x] = c;
                        if (st == 2) row[x + 1] = c;
                        continue;
                    }
                    ku = nu;
                    kv = nv;
                    int d = cl[((((uint32_t)v >> 16) & 255) << 8) | (((uint32_t)u >> 16) & 255)];
                    c = sky;
                    bool star = false;
                    if (stars && d < 8) {
                        uint32_t hs = ((uint32_t)u >> 12) * 0x9E3779B1u ^ ((uint32_t)v >> 12) * 0x85EBCA77u;
                        star = (hs >> 24) == 0x5A;
                        if (star) c = 0xFFFF;
                    }
                    if (d) c = prr_blend(c, j->cloud[d >> 4], (d * fade) >> 8);
                    row[x] = c;
                    if (st == 2) {
                        /* beside a star, the sky without it (under 8 a cloud
                         * is nothing) */
                        if (star && dot) c = sky;
                        row[x + 1] = c;
                    }
                }
                continue;
            }
        }
        for (int x = x0; x < x1; x++)
            if (y < yb[x]) row[x] = sky;
    }
    /* the sun or the moon: a glow and a disc */
    if (j->sun_on) {
        float r = j->sun_r, R = r * (j->moon ? 6.0f : 4.0f);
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
                    if (j->moon) {
                        /* the moon's seas: two darker patches */
                        float mx = dx / r, my = dy / r;
                        if ((mx + 0.3f) * (mx + 0.3f) + (my + 0.2f) * (my + 0.2f) < 0.12f ||
                            (mx - 0.25f) * (mx - 0.25f) + (my - 0.3f) * (my - 0.3f) < 0.06f)
                            a = 26;
                    }
                } else {
                    float g = 1.0f - d * ir;
                    if (g <= 0) continue;
                    a = (int)(g * g * (j->moon ? 12.0f : 20.0f));
                }
                row[x] = prr_blend(row[x], j->sun_col, a);
            }
        }
    }
}

/* The world and the sky of a half of the columns. The first half may have
 * something to make before (the frame's triangles), while the other core is
 * already at the world: its half is narrower for it. */
static void ground_sky(void *arg, int part)
{
    job_t *j = (job_t *)arg;
    int x0 = part ? j->xs : 0, x1 = part ? j->p->W : j->xs;
    uint32_t t = prr_now_us();
    if (!part && j->prep) {
        j->prep(j->prep_arg);
        j->us_prep = prr_now_us() - t;
        t += j->us_prep;
    }
    ground_cols(j, part, x0, x1);
    uint32_t b = prr_now_us();
    sky_cols(j, x0, x1);
    j->t_done[part] = prr_now_us();
    j->us_gnd[part] = b - t;
    j->us_sky[part] = j->t_done[part] - b;
}

static void over_half(void *arg, int part)
{
    job_t *j = (job_t *)arg;
    int H = j->p->H;
    int y0 = part ? j->ys : 0, y1 = part ? H : j->ys;
    if (j->over) j->over(j->over_arg, j->out, j->p->W, H, y0, y1);
    j->t_done[part] = prr_now_us();
}

/* The halves' share, moved each frame so they end together. The second
 * half runs on LVGL's core below LVGL's priority, behind the frame LVGL
 * presents there (11 ms through the PPA on the board): an even split left
 * the first core idle while it waited. */
static float s_share_g = 0.5f, s_share_o = 0.5f;

static void balance(float *share, const job_t *j, int n, uint32_t first)
{
    /* 'first': what the first half does before its share, whatever its size */
    float a = (float)(j->t_done[0] - j->t_start) - (float)first, b = (float)(j->t_done[1] - j->t_start);
    float n0 = (float)n * *share, n1 = (float)n - n0;
    if (a <= 0 || b <= 0 || n0 < 1 || n1 < 1) return;
    /* each part's time per column (or row); the share that ends both at once */
    float ra = a / n0, rb = b / n1;
    float want = (rb * (float)n - (float)first) / ((ra + rb) * (float)n);
    *share += (want - *share) * 0.25f;
    if (*share < 0.1f) *share = 0.1f;
    if (*share > 0.8f) *share = 0.8f;
}

float prr_share(int pass)
{
    return pass ? s_share_o : s_share_g;
}

/* The water's palette for the frame: a band of distance, a depth, a shade
 * (how much the facet mirrors the sky) or a foam */
static void make_palette(const pw_world_t *w, const pr_cam_t *cam, uint16_t fog, uint16_t top, float flash)
{
    float above = cam->z - w->water;
    if (above < 1) above = 1;
    /* the water's own colour by depth, lit */
    float lit = w->night ? 0.42f : (w->kind == PW_TORMENTA ? 0.75f : 0.62f + 0.4f * w->sun[2]);
    uint16_t body[NDEP];
    for (int d = 0; d < NDEP; d++) {
        float t = (float)d / (NDEP - 1);
        t = sqrtf(t);
        uint32_t a = w->sea_shallow, b = w->sea_deep;
        float r = ((float)((a >> 16) & 255) * (1 - t) + (float)((b >> 16) & 255) * t) * lit;
        float g = ((float)((a >> 8) & 255) * (1 - t) + (float)((b >> 8) & 255) * t) * lit;
        float bl = ((float)(a & 255) * (1 - t) + (float)(b & 255) * t) * lit;
        uint32_t rgb = ((uint32_t)(r > 255 ? 255 : r) << 16) | ((uint32_t)(g > 255 ? 255 : g) << 8) |
                       (uint32_t)(bl > 255 ? 255 : bl);
        body[d] = prr_565(rgb);
    }
    uint16_t foam = prr_565(w->foam);
    if (w->night) foam = prr_blend(foam, 0, 12);
    uint16_t hi = prr_blend(top, 0xFFFF, w->night ? 4 : 14);
    for (int b = 0; b < NB; b++) {
        /* the band's middle depth: 12 m * 2^(b / 2.3) */
        float z = 12.0f * exp2f(((float)b + 0.5f) / 2.3f);
        float e = above / z;                    /* the mirrored elevation */
        float t = e * 1.6f;
        if (t > 1) t = 1;
        uint16_t refl = prr_blend(fog, top, (int)(sqrtf(t) * 32.0f));
        if (flash > 0) refl = prr_blend(refl, 0xF7BF, (int)(flash * 20.0f));
        float g = 1.0f - e;
        if (g < 0) g = 0;
        float fb = 0.22f + 0.7f * g * g * g;
        for (int d = 0; d < NDEP; d++) {
            uint16_t *row = s_pal[b][d];
            /* the shallows show their bottom more than the sky */
            float fd = fb * (d < 2 ? 0.7f : 1.0f);
            for (int s = 0; s < 16; s++) {
                float F = fd + (float)(s - 8) * 0.065f;
                if (F < 0.04f) F = 0.04f;
                if (F > 1.0f) F = 1.0f;
                uint16_t c = prr_blend(body[d], refl, (int)(F * 32.0f));
                if (s >= 14) c = prr_blend(c, hi, (s - 13) * 5);
                if (s <= 1) c = prr_blend(c, 0, 4 - s * 2);
                row[s] = c;
            }
            uint16_t mid = row[8];
            static const uint8_t FOAM[4] = { 13, 19, 25, 30 };
            for (int k = 0; k < 4; k++) row[16 + k] = prr_blend(mid, foam, FOAM[k]);
        }
    }
}

void prr_frame(const pw_world_t *w, ps_sea_t *sea, const pr_cam_t *cam, const pr_proj_t *p, uint16_t *out,
               pr_prep_fn prep, void *prep_arg, pr_over_fn over, void *over_arg, pr_prof_t *prof)
{
    if (prep && !(prr_mode & PRR_BESIDE)) {
        prep(prep_arg);
        prep = NULL;
    }
    /* where the columns' two arrays live: the bench changes it between frames */
    bool fast = s_fast && (prr_mode & PRR_FAST);
    s_yb = fast ? s_fast : s_slow_yb;
    s_hd = fast ? s_fast + s_capw : s_slow_hd;
    uint32_t t0 = prr_now_us();
    job_t j;
    memset(&j, 0, sizeof j);
    j.w = w;
    j.cam = cam;
    j.p = p;
    j.out = out;
    j.over = over;
    j.over_arg = over_arg;
    j.prep = prep;
    j.prep_arg = prep_arg;
    j.camh = (int)(cam->z * PW_HU);
    j.fog = prr_565(w->fog);
    j.sky_top = prr_565(w->sky_top);
    j.cloud_lit = prr_565(w->cloud_lit);
    j.cloud_dark = prr_565(w->cloud_dark);
    j.sun_col = prr_565(w->night ? 0xF4F2E4 : (w->sun_col | 0x404040));
    j.moon = w->night;
    if (cam->flash > 0) {
        int a = (int)(cam->flash * 26.0f);
        j.fog = prr_blend(j.fog, 0xEF7D, a);
        j.sky_top = prr_blend(j.sky_top, 0xE73C, a);
        j.cloud_dark = prr_blend(j.cloud_dark, 0xD69A, a);
        j.cloud_lit = prr_blend(j.cloud_lit, 0xFFFF, a);
    }
    for (int i = 0; i < 16; i++) j.cloud[i] = prr_blend(j.cloud_lit, j.cloud_dark, i);
    s_occ_w = p->W;
    make_lines(p->f, cam->z - w->water);
    /* the sea for the frame */
    prs_frame(sea, cam->time, p->fx, p->fy);
    make_palette(w, cam, j.fog, j.sky_top, cam->flash);
    float maxc = 0;
    for (int i = 0; i < PS_COMP; i++) maxc += sea->amp[i] * 1.25f;
    j.capthr = (int)(maxc * PW_HU * (0.93f - 0.48f * w->whitecaps));
    j.wtop_u = (int)((w->water + maxc) * PW_HU) + 2;
    j.top_u = (int)(w->hmax * PW_HU) + 2;
    if (j.top_u < j.wtop_u) j.top_u = j.wtop_u;
    j.tfoam = (int)(cam->time * 38.0f) & 255;

    /* the lines: from the first that can show anything to the fog's end. The
     * nearest is where the frame's bottom row meets the highest thing round
     * the eye. */
    float f = p->f;
    float zfar = w->fog_far;
    float hmax = w->water + maxc;
    for (int gy = -2; gy <= 2; gy++)
        for (int gx = -2; gx <= 2; gx++) {
            float h = prw_height(w, prw_wrap(cam->x + (float)gx * 25.0f), prw_wrap(cam->y + (float)gy * 25.0f));
            if (h > hmax) hmax = h;
        }
    float above = cam->z - hmax;
    float zfirst = PR_ZNEAR;
    if (above > 0 && (float)p->H > p->hor) zfirst = above * f / ((float)p->H - p->hor) * 0.97f;
    float inv_texm = 1.0f / PW_TEXM;
    float above_w = cam->z - w->water;
    float sun_el = asinf(w->sun[2]);
    float slope_max = 0;
    for (int i = 0; i < PS_COMP; i++)
        slope_max += sea->amp[i] * 2.0f * sqrtf(sea->kx[i] * sea->kx[i] + sea->ky[i] * sea->ky[i]);
    float spread = 0.05f + slope_max * 0.9f;
    int nl = 0, l0 = 0;
    for (int i = 0; i < s_nlz && s_lz[i] < zfar; i++) {
        float z = s_lz[i];
        if (z < zfirst) {
            l0 = i + 1;
            continue;
        }
        line_t *L = &s_line[i];
        L->z = z;
        L->kf = f / z / PW_HU;
        float spacing = z / f * inv_texm;
        int lev = 0;
        /* in pairs a little sharper than two columns ask for: the rows are
         * all there */
        if (p->step == 2) spacing *= 1.5f;
        while (lev < PW_LEVELS - 1 && spacing > (float)(2 << lev) * 0.75f) lev++;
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
        /* the waves: all four near, the long ones far, none at the end */
        int set = z < 60.0f ? 0 : z < 150.0f ? 1 : z < 320.0f ? 2 : z < 620.0f ? 3 : -1;
        L->lut = set >= 0 ? sea->lut[set] : NULL;
        L->short_waves = set >= 0 && set < 2;
        if (set >= 0) prs_line(sea, lx, ly, sx, sy, L->ph, L->dph);
        else memset(L->dph, 0, sizeof L->dph);
        int band = (int)(log2f(z / 12.0f) * 2.3f);
        L->pal = &s_pal[band < 0 ? 0 : band >= NB ? NB - 1 : band][0][0];
        /* the sun's glitter: where the water mirrors it, give or take the waves */
        float dep = atan2f(above_w, z);
        float gk = 1.0f - fabsf(dep - sun_el) / spread;
        L->glint = (uint8_t)(gk > 0 ? (int)(gk * 32.0f) : 0);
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
            j.sun_r = f * (w->night ? 0.026f : 0.018f);
            j.sun_on = true;
            float as = atan2f(lat, d);
            float width = 0.04f + spread * 0.35f;
            /* each column's bearing, made again only when the frame or the lens change */
            static float s_cola[PR_MAXW_COLS];
            static int s_cola_w;
            static float s_cola_f;
            if (s_cola_w != p->W || s_cola_f != f) {
                for (int x = 0; x < p->W && x < PR_MAXW_COLS; x++) s_cola[x] = atan2f((float)x - p->cxo, f);
                s_cola_w = p->W;
                s_cola_f = f;
            }
            float iw = 1.0f / width;
            for (int x = 0; x < p->W && x < PR_MAXW_COLS; x++) {
                float g = 1.0f - fabsf(s_cola[x] - as) * iw;
                if (g > 0) s_gcol[x] = (uint8_t)(g * 32.0f);
            }
        }
    }

    uint32_t t1 = prr_now_us();
    j.xs = ((int)((float)p->W * s_share_g) + 1) & ~1;
    j.t_start = t1;
    if (s_split && s_split(ground_sky, &j)) {
        balance(&s_share_g, &j, p->W, j.us_prep);
    } else {
        ground_sky(&j, 0);
        ground_sky(&j, 1);
    }
    uint32_t t2 = prr_now_us();
    j.ys = (int)((float)p->H * s_share_o);
    j.t_start = t2;
    if (s_split && s_split(over_half, &j)) {
        balance(&s_share_o, &j, p->H, 0);
    } else {
        over_half(&j, 0);
        over_half(&j, 1);
    }
    uint32_t t3 = prr_now_us();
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
