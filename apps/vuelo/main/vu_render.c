/*
 * PLANEO - the 3D (see vu_render.h)
 */
#include "vu_render.h"
#include "vu_mem.h"

#include <math.h>
#include <string.h>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

#define VR_MAXL     640         /* lines of equal depth, at most */
#define VR_ZNEAR    1.0f
#define VR_CLOUD_Z  640.0f      /* the cloud deck, metres */
#define VR_CLOUD_FAR 5000.0f

typedef uint32_t __attribute__((may_alias)) px2_t;     /* two pixels at once */

typedef struct {
    float   kf;                 /* pixels a height unit */
    int32_t u0, v0, du, dv;     /* 16.16 texels of the level */
    uint8_t lev, fog, refl, glint;
} line_t;

static uint16_t *s_up;          /* the upright picture */
static int16_t  *s_yb;          /* per upright column: the topmost row drawn */
static int16_t  *s_hd;          /* ... and the height drawn there */
static int16_t  *s_fast;        /* both, in internal RAM (VR_FAST); NULL if there was none */
static int16_t  *s_slow_yb, *s_slow_hd;
static int16_t  *s_top, *s_bot; /* per upright column: the rows the turn shows, from and to */
static line_t   *s_line;
static float    *s_lz;          /* the lines' depths, made once */
static int       s_nlz;
static int       s_cap;         /* the upright side the buffers hold */
static vw_split_fn s_split;
int vr_mode = VR_RUNS | VR_SEEN | VR_BESIDE | VR_FAST;
static uint8_t   s_wave[64 * 64];

uint32_t vr_now_us(void);

void vr_set_split(vw_split_fn split)
{
    s_split = split;
}

static void make_lines(void)
{
    float z = VR_ZNEAR;
    s_nlz = 0;
    while (z < 1400.0f && s_nlz < VR_MAXL) {
        s_lz[s_nlz++] = z;
        float dz = z * (0.0115f + z * 0.000016f);
        if (dz < 0.2f) dz = 0.2f;
        z += dz;
    }
}

bool vr_init(int maxW, int maxH)
{
    int d = (int)ceilf(sqrtf((float)(maxW * maxW + maxH * maxH))) + 6;
    d = (d + 7) & ~7;
    if (s_up && s_cap >= d) return true;
    vr_free();
    /* its sides are at most W c + H s and W s + H c, and a margin: their
     * product is the largest at 45 degrees, a tenth less than d x d */
    float half = (float)(maxW + maxH) * 0.70711f + 7.0f;
    s_up = (uint16_t *)vu_malloc((size_t)(half * half) * 2);
    s_yb = (int16_t *)vu_malloc((size_t)d * 2);
    s_hd = (int16_t *)vu_malloc((size_t)d * 2);
    s_top = (int16_t *)vu_malloc((size_t)d * 2);
    s_bot = (int16_t *)vu_malloc((size_t)d * 2);
    /* the columns' two again in internal RAM, 3 KB while the game is open:
     * read and written at every sample of the ground. Without them, those
     * in PSRAM */
    s_fast = (int16_t *)vu_malloc_fast((size_t)d * 4);
    s_line = (line_t *)vu_malloc(sizeof(line_t) * VR_MAXL);
    s_lz = (float *)vu_malloc(sizeof(float) * VR_MAXL);
    if (!s_up || !s_yb || !s_hd || !s_top || !s_bot || !s_line || !s_lz) {
        vr_free();
        return false;
    }
    s_cap = d;
    s_slow_yb = s_yb;
    s_slow_hd = s_hd;
    make_lines();
    /* the water's ripples: a soft tiling noise of 64 x 64 */
    for (int y = 0; y < 64; y++) {
        for (int x = 0; x < 64; x++) {
            float v = sinf((float)x * 0.19635f * 2) * 0.5f + sinf((float)(x + y) * 0.19635f * 3) * 0.3f +
                      sinf((float)(y * 2 - x) * 0.19635f) * 0.4f;
            uint32_t h = (uint32_t)x * 73856093u ^ (uint32_t)y * 19349663u;
            h = (h ^ (h >> 13)) * 0x5BD1E995u;
            v += (float)((h >> 8) & 255) / 255.0f * 0.5f;
            int q = (int)((v + 1.2f) * 9.0f);
            s_wave[y * 64 + x] = (uint8_t)(q < 0 ? 0 : q > 31 ? 31 : q);
        }
    }
    return true;
}

void vr_free(void)
{
    vu_free(s_up);
    vu_free(s_slow_yb ? s_slow_yb : s_yb);
    vu_free(s_slow_hd ? s_slow_hd : s_hd);
    s_slow_yb = s_slow_hd = NULL;
    vu_free(s_top);
    vu_free(s_bot);
    s_top = s_bot = NULL;
    vu_free_fast(s_fast);
    s_fast = NULL;
    vu_free(s_line);
    vu_free(s_lz);
    s_up = NULL;
    s_yb = s_hd = NULL;
    s_line = NULL;
    s_lz = NULL;
    s_cap = 0;
}

/* --------------------------------------------------------------------------
 * The projection
 * -------------------------------------------------------------------------- */

void vr_setup(const vr_cam_t *cam, int W, int H, vr_proj_t *p)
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
    float c = cosf(cam->roll), s = -sinf(cam->roll);
    if (fabsf(cam->roll) < 0.002f) {
        c = 1;
        s = 0;
    }
    p->c = c;
    p->s = s;
    /* the upright picture: the turned output's bounding box, and a margin */
    float ac = fabsf(c), as = fabsf(s);
    int wu = (int)ceilf((float)W * ac + (float)H * as) + 4;
    int hu = (int)ceilf((float)W * as + (float)H * ac) + 4;
    if (s == 0) {
        wu = W;
        hu = H;
    }
    wu = (wu + 1) & ~1;
    if (wu > s_cap) wu = s_cap;
    if (hu > s_cap) hu = s_cap;
    p->Wu = wu;
    p->Hu = hu;
    p->cxu = (float)wu * 0.5f;
    p->cyu = (float)hu * 0.5f;
    p->cxo = (float)W * 0.5f;
    p->cyo = (float)H * 0.5f;
    p->hor = p->cyu + p->f * tanf(cam->pitch);
    p->step = W > 512 && !(vr_mode & VR_EVERY) ? 2 : 1;
}

static inline float wrapd(float d)
{
    if (d > VW_SIZE * 0.5f) d -= VW_SIZE;
    if (d < -VW_SIZE * 0.5f) d += VW_SIZE;
    return d;
}

bool vr_project(const vr_proj_t *p, float x, float y, float z, float *sx, float *sy, float *depth)
{
    float dx = wrapd(x - p->cx), dy = wrapd(y - p->cy), dz = z - p->cz;
    float d = dx * p->fx + dy * p->fy;
    if (d < 0.5f) return false;
    float lat = dx * p->rx + dy * p->ry;
    float xu = p->f * lat / d, yu = p->hor - p->f * dz / d - p->cyu;
    /* upright -> output: the inverse of the turn the output samples with */
    *sx = p->cxo + xu * p->c - yu * p->s;
    *sy = p->cyo + xu * p->s + yu * p->c;
    if (depth) *depth = d;
    return true;
}

/* --------------------------------------------------------------------------
 * A frame
 * -------------------------------------------------------------------------- */

typedef struct {
    const vw_world_t *w;
    const vr_cam_t   *cam;
    const vr_proj_t  *p;
    uint16_t         *out;
    int               nl, l0;
    int               camh;     /* units */
    int               top_u;    /* the highest anything is, units */
    uint16_t         *up;       /* the upright picture: the frame itself when it is level */
    bool              cut;      /* only what the turn shows of it */
    uint16_t          fog, sky_top, wrefl, cloud_lit, cloud_dark, sun_col;
    uint16_t          cloud[16];    /* a cloud's colour by how thick it is */
    float             sun_x, sun_y, sun_r;
    bool              sun_on;
    vr_over_fn        over;
    void             *over_arg;
    uint32_t          samples[2], spans[2];
    float             wave_t;
    uint32_t          us_gnd[2], us_sky[2];
    int               xs, ys;   /* where the two halves meet: a column, a row */
    uint32_t          t_start, t_done[2];
    vr_prep_fn        prep;     /* the first half runs it before its columns */
    void             *prep_arg;
    uint32_t          us_prep;
} job_t;

/* What the turned frame shows of a column (or a row) of the upright picture:
 * where |B t - A| <= R for both pairs of its sides */
static inline void seen(float a1, float b1, float r1, float a2, float b2, float r2, float *lo, float *hi)
{
    *lo = -1e6f;
    *hi = 1e6f;
    for (int k = 0; k < 2; k++) {
        float a = k ? a2 : a1, b = k ? b2 : b1, r = k ? r2 : r1;
        if (fabsf(b) < 1e-4f) {
            if (fabsf(a) > r) *hi = -1e6f;
            continue;
        }
        float m = a / b, h = r / fabsf(b);
        if (m - h > *lo) *lo = m - h;
        if (m + h < *hi) *hi = m + h;
    }
}

#define SEEN_PAD 3.0f           /* pixels to spare: the turn's rounding, a pair of columns */

/* The ground: columns x0..x1-1 of the upright picture, one by one or, in
 * frames over 512 wide, in pairs that share a sample (st 2, Explorador's):
 * compiled once for each */
static inline __attribute__((always_inline)) void ground_by(job_t *j, int part, int x0, int x1, const int st)
{
    const vr_proj_t *p = j->p;
    int Wu = p->Wu, Hu = p->Hu;
    int16_t *yb = s_yb, *hd = s_hd, *tp = s_top, *bt = s_bot;
    int open = 0;
    for (int x = x0; x < x1; x += st) {
        int ya = 0, yz = Hu;
        if (j->cut) {
            /* a turned frame is a slanted window on the upright picture:
             * its corners are never seen, near half of it at 45 degrees.
             * What is over the window is not worked out at all; what is
             * under it only not written, for the first wall that shows to
             * know what it rises from */
            float uu = (float)x + 0.5f * (float)st - p->cxu, lo, hi;
            seen(uu * p->c, p->s, p->cxo + SEEN_PAD, -uu * p->s, p->c, p->cyo + SEEN_PAD, &lo, &hi);
            lo += p->cyu;
            hi += p->cyu + 1.0f;
            ya = lo > 0 ? (int)lo : 0;
            yz = hi < (float)Hu ? (int)hi : Hu;
            if (yz <= ya) ya = yz = 0;
        }
        yb[x] = (int16_t)(yz > 0 ? Hu : 0);
        tp[x] = (int16_t)ya;
        bt[x] = (int16_t)yz;
        hd[x] = -32000;
        if (yz > 0) open++;
    }
    uint32_t samples = 0, spans = 0;
    float hor = p->hor;
    float camh = (float)j->camh;
    uint16_t fog = j->fog, wrefl = j->wrefl;
    uint16_t *up = j->up;
    int wt = (int)(j->wave_t * 64.0f);
    const bool runs = (vr_mode & VR_RUNS) != 0;
    int low = Hu, look = 0;
    for (int li = j->l0; li < j->nl && open > 0; li++) {
        const line_t *L = &s_line[li];
        float kf = L->kf, base = hor + camh * kf;
        /* a column already covered above where the highest thing of the
         * world would reach at this depth needs no sample: no map read
         * (behind a hill, mostly) */
        int ylim = runs ? (int)(base - (float)j->top_u * kf) - 1 : 0;
        if (ylim < 0) ylim = 0;
        /* and a line where they all are, nothing. 'low' is the lowest
         * column's row, looked at every eight lines: they only go up */
        if (--look < 0) {
            look = 7;
            low = 0;
            for (int x = x0; x < x1; x += st)
                if (yb[x] > low) low = yb[x];
        }
        if (low <= ylim) continue;
        int lg = VW_LG - L->lev;
        uint32_t mk = (1u << lg) - 1;
        const uint32_t *map = j->w->lev[L->lev];
        int32_t du = L->du, dv = L->dv;
        int32_t u = L->u0 + du * x0, v = L->v0 + dv * x0;
        if (st == 2) {          /* between the two columns */
            u += du >> 1;
            v += dv >> 1;
            du *= 2;
            dv *= 2;
        }
        int fa = L->fog, ra = L->refl, ga = L->glint;
        /* Near the eye many columns in a row see the same texel, and how
         * high it lands and its colour are the same for all: worked out
         * once. The ripples of the near water are finer than a texel. */
        uint32_t ku = ~0u, kv = ~0u, t = 0;
        int h = 0, yh = 0;
        uint16_t far = 0;
        bool done = false;
        for (int x = x0; x < x1; x += st, u += du, v += dv) {
            int yt = yb[x];
            if (yt <= ylim) continue;
            uint32_t nu = (uint32_t)u >> 16, nv = (uint32_t)v >> 16;
            if (nu != ku || nv != kv || !runs) {
                ku = nu;
                kv = nv;
                t = map[vw_idx(nu & mk, nv & mk, lg)];
                h = (int)((t >> 16) & VW_HMASK);
                yh = (int)(base - (float)h * kf);
                done = false;
                samples++;
            }
            int y = yh;
            if (y >= yt) continue;
            uint16_t c;
            if (t & VW_WATER) {
                /* the sky in it far away, ripples near */
                if (ga || !done) {
                    c = (uint16_t)t;
                    if (ga) {
                        int wv = s_wave[(((uint32_t)v >> 13) & 63) * 64 + ((((uint32_t)u >> 13) + (uint32_t)wt) & 63)];
                        c = vr_blend(c, 0xFFFF, (wv * ga) >> 6);
                    }
                    c = vr_blend(c, wrefl, ra);
                    if (fa) c = vr_blend(c, fog, fa);
                    far = c;
                    done = true;
                }
                c = far;
            } else if (h - hd[x] > 40 && yt - y > 2 && hd[x] > -32000) {
                /* a wall or a cliff: what rose since the last sample in this column */
                c = vr_blend((uint16_t)t, 0, 9);
                if (fa) c = vr_blend(c, fog, fa);
            } else {
                if (!done) {
                    done = true;
                    far = fa ? vr_blend((uint16_t)t, fog, fa) : (uint16_t)t;
                }
                c = far;
            }
            int ye = y;
            if (y <= tp[x]) {   /* up to where it is seen: closed, no sky either */
                y = tp[x];
                ye = 0;
                open--;
            }
            if (yt > bt[x]) yt = bt[x];
            uint16_t *d = up + (size_t)y * Wu + x;
            if (st == 2) {
                uint32_t cc = c | ((uint32_t)c << 16);
                for (int n = yt - y; n > 0; n--, d += Wu) *(px2_t *)d = cc;
            } else {
                for (int n = yt - y; n > 0; n--, d += Wu) *d = c;
            }
            yb[x] = (int16_t)ye;
            hd[x] = (int16_t)h;
            spans++;
        }
    }
    if (st == 2)
        for (int x = x0; x < x1; x += 2) yb[x + 1] = yb[x];
    j->samples[part] = samples;
    j->spans[part] = spans;
}

static void ground_cols(job_t *j, int part, int x0, int x1)
{
    if (j->p->step == 2) ground_by(j, part, x0, x1, 2);
    else ground_by(j, part, x0, x1, 1);
}

/* The sky over what the ground left, columns x0..x1-1 */
static void sky_cols(const job_t *j, int x0, int x1)
{
    const vr_proj_t *p = j->p;
    const vw_world_t *w = j->w;
    int Wu = p->Wu, Hu = p->Hu;
    int16_t *yb = s_yb;
    int ymax = 0;
    for (int x = x0; x < x1; x++)
        if (yb[x] > ymax) ymax = yb[x];
    if (ymax <= 0) return;
    const int xh0 = x0, xh1 = x1;
    const uint8_t *cl = vw_clouds();
    float f = p->f, hor = p->hor;
    float cover_far = VR_CLOUD_FAR;
    uint16_t top = j->sky_top, fog = j->fog;
    float cloud_h = VR_CLOUD_Z - j->cam->z;
    float drift = j->cam->time * 6.0f;
    bool stars = w->stars, runs = (vr_mode & VR_RUNS) != 0;
    for (int y = 0; y < ymax; y++) {
        if (j->cut) {
            /* the columns of this row that the turned frame shows */
            float vv = (float)y + 0.5f - p->cyu, lo, hi;
            seen(vv * p->s, p->c, p->cxo + SEEN_PAD, -vv * p->c, p->s, p->cyo + SEEN_PAD, &lo, &hi);
            if (lo >= hi) continue;
            lo += p->cxu;
            hi += p->cxu + 2.0f;
            x0 = lo > (float)xh0 ? (int)lo & ~1 : xh0;
            x1 = hi < (float)xh1 ? (int)hi & ~1 : xh1;
            if (x0 >= x1) continue;
        }
        float e = (hor - (float)y) / f;        /* tan of the elevation */
        uint16_t sky;
        if (e <= 0) {
            sky = fog;
        } else {
            float t = e * 1.6f;
            if (t > 1) t = 1;
            t = sqrtf(t);
            sky = vr_blend(fog, top, (int)(t * 32.0f));
        }
        uint16_t *row = j->up + (size_t)y * Wu;
        if (e > 0.02f && cl && cloud_h > 10.0f) {
            /* the cloud deck: a ceiling at a fixed height, linear along the row */
            float s = cloud_h / e;
            int fade = (int)((1.0f - s / cover_far) * 40.0f);
            if (fade > 32) fade = 32;
            if (fade > 0) {
                float k = s / f / VW_CLOUD_M * 65536.0f;
                float bx = (p->cx + s * p->fx + drift) / VW_CLOUD_M * 65536.0f;
                float by = (p->cy + s * p->fy) / VW_CLOUD_M * 65536.0f;
                int32_t du = (int32_t)(p->rx * k), dv = (int32_t)(p->ry * k);
                /* counted from column 0, so that where the halves meet
                 * changes nothing */
                int32_t u = (int32_t)(bx - p->cxu * p->rx * k) + du * x0;
                int32_t v = (int32_t)(by - p->cxu * p->ry * k) + dv * x0;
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
                    if (d) c = vr_blend(c, j->cloud[d >> 4], (d * fade) >> 8);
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
    x0 = xh0;
    x1 = xh1;
    /* the sun (or the moon): a glow and a disc */
    if (j->sun_on) {
        float r = j->sun_r, R = r * 4.0f;
        int ya = (int)(j->sun_y - R), yz = (int)(j->sun_y + R) + 1;
        int xa = (int)(j->sun_x - R), xz = (int)(j->sun_x + R) + 1;
        if (xa < x0) xa = x0;
        if (xz > x1) xz = x1;
        if (ya < 0) ya = 0;
        if (yz > Hu) yz = Hu;
        float ir = 1.0f / R;
        for (int y = ya; y < yz; y++) {
            uint16_t *row = j->up + (size_t)y * Wu;
            float dy = (float)y - j->sun_y;
            for (int x = xa; x < xz; x++) {
                if (y >= yb[x]) continue;
                float dx = (float)x - j->sun_x;
                float d = sqrtf(dx * dx + dy * dy);
                int a;
                if (d < r) a = 32;
                else {
                    float g = 1.0f - d * ir;
                    if (g <= 0) continue;
                    a = (int)(g * g * 20.0f);
                }
                row[x] = vr_blend(row[x], j->sun_col, a);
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
    int x0 = part ? j->xs : 0, x1 = part ? j->p->Wu : j->xs;
    uint32_t t = vr_now_us();
    if (!part && j->prep) {
        j->prep(j->prep_arg);
        j->us_prep = vr_now_us() - t;
        t += j->us_prep;
    }
    ground_cols(j, part, x0, x1);
    uint32_t b = vr_now_us();
    sky_cols(j, x0, x1);
    j->t_done[part] = vr_now_us();
    j->us_gnd[part] = b - t;
    j->us_sky[part] = j->t_done[part] - b;
}

/* The halves' share, moved each frame so they end together (Corsario's: the
 * second half runs on LVGL's core, behind the frame LVGL presents) */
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

float vr_share(int pass)
{
    return pass ? s_share_o : s_share_g;
}

/* The turn into the output, rows y0..y1-1, and what goes over it */
static void turn_half(void *arg, int part)
{
    job_t *j = (job_t *)arg;
    const vr_proj_t *p = j->p;
    int W = p->W, H = p->H, Wu = p->Wu;
    int y0 = part ? j->ys : 0, y1 = part ? H : j->ys;
    if (j->up == j->out) {
        /* level: it was drawn in its place */
    } else if (p->s == 0 && p->Wu == W && p->Hu == H) {
        memcpy(j->out + (size_t)y0 * W, s_up + (size_t)y0 * W, (size_t)(y1 - y0) * W * 2);
    } else {
        int32_t dux = (int32_t)(p->c * 65536.0f), dvx = (int32_t)(-p->s * 65536.0f);
        for (int y = y0; y < y1; y++) {
            float dy = (float)y + 0.5f - p->cyo, dx = 0.5f - p->cxo;
            float uf = p->cxu + dx * p->c + dy * p->s;
            float vf = p->cyu - dx * p->s + dy * p->c;
            int32_t u = (int32_t)(uf * 65536.0f), v = (int32_t)(vf * 65536.0f);
            uint16_t *o = j->out + (size_t)y * W;
            for (int x = 0; x < W; x++, u += dux, v += dvx) o[x] = s_up[(size_t)(v >> 16) * Wu + (u >> 16)];
        }
    }
    if (j->over) j->over(j->over_arg, j->out, W, H, y0, y1);
    j->t_done[part] = vr_now_us();
}

void vr_frame(const vw_world_t *w, const vr_cam_t *cam, const vr_proj_t *p, uint16_t *out,
              vr_prep_fn prep, void *prep_arg, vr_over_fn over, void *over_arg, vr_prof_t *prof)
{
    if (prep && !(vr_mode & VR_BESIDE)) {
        prep(prep_arg);
        prep = NULL;
    }
    /* where the columns' two arrays live: the bench changes it between frames */
    bool fast = s_fast && (vr_mode & VR_FAST);
    s_yb = fast ? s_fast : s_slow_yb;
    s_hd = fast ? s_fast + s_cap : s_slow_hd;
    uint32_t t0 = vr_now_us();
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
    j.top_u = (int)(w->hmax * VW_HU) + 2;
    bool level = p->s == 0 && p->Wu == p->W && p->Hu == p->H;
    j.up = level && (vr_mode & VR_SEEN) ? out : s_up;
    j.cut = !level && (vr_mode & VR_SEEN);
    j.camh = (int)(cam->z * VW_HU);
    j.fog = vr_565(w->fog);
    j.sky_top = vr_565(w->sky_top);
    j.cloud_lit = vr_565(w->cloud_lit);
    j.cloud_dark = vr_565(w->cloud_dark);
    for (int i = 0; i < 16; i++) j.cloud[i] = vr_blend(j.cloud_lit, j.cloud_dark, i);
    j.sun_col = vr_565(w->hour == VW_NIGHT ? 0xF0F0E0 : w->sun_col | 0x404040);
    j.wrefl = vr_blend(j.fog, j.sky_top, 10);
    j.wave_t = cam->time * 0.35f;

    /* the lines: from the first that can show anything to the fog's end */
    float f = p->f;
    float zfar = w->fog_far;
    float above = cam->z - w->hmax;
    float zfirst = VR_ZNEAR;
    if (above > 0 && (float)p->Hu > p->hor) zfirst = above * f / ((float)p->Hu - p->hor);
    float inv_texm = 1.0f / VW_TEXM;
    int nl = 0, l0 = 0;
    for (int i = 0; i < s_nlz && s_lz[i] < zfar; i++) {
        float z = s_lz[i];
        if (z < zfirst) {
            l0 = i + 1;
            continue;
        }
        line_t *L = &s_line[i];
        L->kf = f / z / VW_HU;
        float spacing = z / f * inv_texm;       /* texels of level 0 between two columns */
        int lev = 0;
        /* in pairs a little sharper than two columns ask for: the rows are
         * all there */
        if (p->step == 2) spacing *= 1.5f;
        while (lev < VW_LEVELS - 1 && spacing > (float)(2 << lev) * 0.75f) lev++;
        float sc = inv_texm / (float)(1 << lev) * 65536.0f;
        float lx = p->cx + p->fx * z - p->rx * (p->cxu / f) * z;
        float ly = p->cy + p->fy * z - p->ry * (p->cxu / f) * z;
        L->u0 = (int32_t)(lx * sc);
        L->v0 = (int32_t)(ly * sc);
        L->du = (int32_t)(p->rx * (z / f) * sc);
        L->dv = (int32_t)(p->ry * (z / f) * sc);
        L->lev = (uint8_t)lev;
        float fa = (z - w->fog_near) / (zfar - w->fog_near);
        L->fog = (uint8_t)(fa <= 0 ? 0 : fa >= 1 ? 32 : (int)(fa * fa * 0.3f * 32.0f + fa * 0.7f * 32.0f));
        float ra = z / 450.0f;
        L->refl = (uint8_t)(ra >= 1 ? 22 : (int)(ra * 22.0f) + 4);
        L->glint = (uint8_t)(z < 160.0f ? (int)((1.0f - z / 160.0f) * 10.0f) : 0);
        nl = i + 1;
    }
    j.nl = nl;
    j.l0 = l0;

    /* the sun's place in the upright picture */
    {
        const float *sd = w->sun;
        float d = sd[0] * p->fx + sd[1] * p->fy;
        if (d > 0.05f) {
            float lat = sd[0] * p->rx + sd[1] * p->ry;
            j.sun_x = p->cxu + f * lat / d;
            j.sun_y = p->hor - f * sd[2] / d;
            j.sun_r = f * 0.018f;
            j.sun_on = true;
        }
    }

    uint32_t t1 = vr_now_us();
    j.xs = ((int)((float)p->Wu * s_share_g) + 1) & ~1;
    j.t_start = t1;
    if (s_split && s_split(ground_sky, &j)) {
        balance(&s_share_g, &j, p->Wu, j.us_prep);
    } else {
        ground_sky(&j, 0);
        ground_sky(&j, 1);
    }
    uint32_t t2 = vr_now_us();
    j.ys = (int)((float)p->H * s_share_o);
    j.t_start = t2;
    if (s_split && s_split(turn_half, &j)) {
        balance(&s_share_o, &j, p->H, 0);
    } else {
        turn_half(&j, 0);
        turn_half(&j, 1);
    }
    uint32_t t3 = vr_now_us();
    if (prof) {
        prof->us_ground = t2 - t1;
        prof->us_turn = prof->us_over = t3 - t2;
        prof->us_gnd_cpu = j.us_gnd[0] + j.us_gnd[1];
        prof->us_sky_cpu = j.us_sky[0] + j.us_sky[1];
        prof->us_sky = 0;
        prof->us_total = t3 - t0;
        prof->samples = j.samples[0] + j.samples[1];
        prof->spans = j.spans[0] + j.spans[1];
        prof->lines = (uint32_t)(nl - l0);
        prof->wu = p->Wu;
        prof->hu = p->Hu;
    }
}
