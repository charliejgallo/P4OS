/*
 * EXPLORADOR - the planets (see rv_world.h)
 *
 * Corsario's stages, each over rows and split between the two cores where
 * it can be: the heights and what each texel is, at half resolution and
 * then at full with a detail noise; the stalks and the boulders the height
 * map holds; the props it cannot hold; the shadows, swept along each row
 * from the sun's side; the colours, lit, and the pools' depth; the far
 * levels. The heights live in a temporary array of 16-bit units (2 MB) and
 * the kind of each texel in the memory of level 1, filled only at the end.
 */
#include "rv_world.h"
#include "rv_mem.h"

#include <math.h>
#include <string.h>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

uint32_t rvr_now_us(void);

#define N       RW_N
#define MASK    (RW_N - 1)
#define IDX(x, y) ((((y) & MASK) << RW_LG) | ((x) & MASK))     /* the generation's own arrays, by rows */
#define TIX(x, y) rvw_idx((uint32_t)(x) & MASK, (uint32_t)(y) & MASK, RW_LG)   /* level 0, in tiles */

/* what a texel is: the high nibble of the kind byte (the low one is the
 * shadow, 0 dark .. 15 lit) */
enum {
    K_LAND = 0,     /* the planet decides by height and slope */
    K_BOULDER,
    K_STALK,        /* the night's glowing reeds */
    K_CRATER,       /* a crater's floor */
    K_CANYON,       /* a canyon's floor */
    K_MESA,         /* a mesa's top */
    K_CREVASSE,
};

/* --------------------------------------------------------------------------
 * Noise that tiles (Planeo's)
 * -------------------------------------------------------------------------- */

static inline uint32_t hash3(uint32_t x, uint32_t y, uint32_t s)
{
    uint32_t h = x * 0x8DA6B343u ^ y * 0xD8163841u ^ s * 0xCB1AB31Fu;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    h *= 0x297A2D39u;
    h ^= h >> 15;
    return h;
}

static inline float hash01(uint32_t x, uint32_t y, uint32_t s)
{
    return (float)(hash3(x, y, s) & 0xFFFFFF) * (1.0f / 16777216.0f);
}

static inline float grad(uint32_t h, float x, float y)
{
    switch (h & 7) {
    case 0: return x + y;
    case 1: return x - y;
    case 2: return -x + y;
    case 3: return -x - y;
    case 4: return x * 1.41f;
    case 5: return -x * 1.41f;
    case 6: return y * 1.41f;
    default: return -y * 1.41f;
    }
}

static uint16_t s_perm[1024];

static void perm_make(uint32_t seed)
{
    for (int i = 0; i < 1024; i++) s_perm[i] = (uint16_t)i;
    uint32_t r = seed * 2654435761u + 1u;
    for (int i = 1023; i > 0; i--) {
        r ^= r << 13;
        r ^= r >> 17;
        r ^= r << 5;
        int j = (int)(r % (uint32_t)(i + 1));
        uint16_t t = s_perm[i];
        s_perm[i] = s_perm[j];
        s_perm[j] = t;
    }
}

static inline uint32_t lat(uint32_t x, uint32_t y, uint32_t s)
{
    return s_perm[(s_perm[(x + s) & 1023] + y + (s >> 10)) & 1023];
}

/* Perlin noise of period P (a power of two, up to 1024) lattice cells, about -1..1 */
static float perlin(float x, float y, int P, uint32_t s)
{
    int ix = (int)x, iy = (int)y;
    ix -= x < (float)ix;
    iy -= y < (float)iy;
    float fx = x - (float)ix, fy = y - (float)iy;
    uint32_t m = (uint32_t)P - 1;
    uint32_t x0 = (uint32_t)ix & m, y0 = (uint32_t)iy & m, x1 = (x0 + 1) & m, y1 = (y0 + 1) & m;
    s &= 0xFFFFF;
    float u = fx * fx * fx * (fx * (fx * 6 - 15) + 10);
    float v = fy * fy * fy * (fy * (fy * 6 - 15) + 10);
    float a = grad(lat(x0, y0, s), fx, fy);
    float b = grad(lat(x1, y0, s), fx - 1, fy);
    float c = grad(lat(x0, y1, s), fx, fy - 1);
    float d = grad(lat(x1, y1, s), fx - 1, fy - 1);
    float ab = a + (b - a) * u, cd = c + (d - c) * u;
    return (ab + (cd - ab) * v) * 0.7f;
}

static int s_mincell = 2;

static float fbm(float x, float y, int cell, int oct, float gain, uint32_t s)
{
    float sum = 0, amp = 1, norm = 0;
    for (int o = 0; o < oct && cell >= s_mincell; o++) {
        float k = 1.0f / (float)cell;
        sum += amp * perlin(x * k, y * k, N / cell, s + (uint32_t)o * 7919u);
        norm += amp;
        amp *= gain;
        cell >>= 1;
    }
    return sum / norm;
}

static float ridged(float x, float y, int cell, int oct, float gain, uint32_t s)
{
    float sum = 0, amp = 1, norm = 0, w = 1;
    for (int o = 0; o < oct && cell >= s_mincell; o++) {
        float k = 1.0f / (float)cell;
        float n = 1.0f - fabsf(perlin(x * k, y * k, N / cell, s + (uint32_t)o * 104729u) * 1.3f);
        if (n < 0) n = 0;
        n *= n;
        sum += amp * n * w;
        norm += amp;
        w = n * 1.6f;
        if (w > 1) w = 1;
        amp *= gain;
        cell >>= 1;
    }
    return sum / norm;
}

static inline float clampf(float v, float a, float b)
{
    return v < a ? a : (v > b ? b : v);
}

static inline float smooth(float e0, float e1, float v)
{
    float t = clampf((v - e0) / (e1 - e0), 0, 1);
    return t * t * (3 - 2 * t);
}

/* --------------------------------------------------------------------------
 * The generation's state
 * -------------------------------------------------------------------------- */

typedef struct {
    rw_world_t *w;
    uint16_t   *hq;     /* heights, units */
    uint8_t    *kind;   /* kind << 4 | shadow */
    uint32_t    seed;
    float       wl;     /* the pools' level, metres (0: none) */
    volatile int *progress;
    int         prog0, prog1;
    uint16_t   *hh;     /* the heights at half resolution, units (16 bits: half of the floats' megabyte) */
    uint8_t    *kh;     /* ... and the kinds */
    int8_t     *pat;    /* a tiling noise of 256 x 256 for the colours' patches */
    float      *warp;   /* the slow bending of the shapes, every 8 texels: x then y */
    float      *detail; /* the finest octave, 128 x 128 texels repeated */
} gen_t;

#define WG      (N / 8)
static inline void warp_at(const gen_t *g, float x, float y, float *wx, float *wy)
{
    float gx = x * 0.125f, gy = y * 0.125f;
    int ix = (int)gx, iy = (int)gy;
    float fx = gx - (float)ix, fy = gy - (float)iy;
    int x0 = ix & (WG - 1), y0 = iy & (WG - 1), x1 = (x0 + 1) & (WG - 1), y1 = (y0 + 1) & (WG - 1);
    for (int k = 0; k < 2; k++) {
        const float *w = g->warp + k * WG * WG;
        float a = w[y0 * WG + x0], b = w[y0 * WG + x1], c = w[y1 * WG + x0], d = w[y1 * WG + x1];
        float ab = a + (b - a) * fx, cd = c + (d - c) * fx;
        float v = ab + (cd - ab) * fy;
        if (k) *wy = y + v;
        else *wx = x + v;
    }
}

static void prog(gen_t *g, int row, int part)
{
    if (!g->progress || part) return;
    *g->progress = g->prog0 + (g->prog1 - g->prog0) * row / (N / 2);
}

static inline uint16_t to_u(float m)
{
    float u = m * RW_HU;
    if (u < 0) u = 0;
    if (u > 32000) u = 32000;
    return (uint16_t)(u + 0.5f);
}

/* --------------------------------------------------------------------------
 * The heights of each planet
 * -------------------------------------------------------------------------- */

/* Craters: one or none in each cell of 64 texels, a bowl with a raised rim.
 * Returns the height to add (metres); *floor is set inside the bowl. */
static float craters(const gen_t *g, float x, float y, float amount, bool *floor)
{
    const int C = 64, NC = N / C;
    int cx = (int)(x / (float)C), cy = (int)(y / (float)C);
    float add = 0;
    *floor = false;
    for (int j = -1; j <= 1; j++)
        for (int i = -1; i <= 1; i++) {
            uint32_t qx = (uint32_t)((cx + i + NC) % NC), qy = (uint32_t)((cy + j + NC) % NC);
            uint32_t h = hash3(qx, qy, g->seed + 77);
            if ((float)(h & 255) > 255.0f * amount) continue;
            float r = 6.0f + (float)((h >> 8) & 255) / 255.0f * 20.0f;
            float ox = (float)(cx + i) * (float)C + 10.0f + (float)((h >> 16) & 63) * 0.7f;
            float oy = (float)(cy + j) * (float)C + 10.0f + (float)((h >> 22) & 63) * 0.7f;
            float dx = x - ox, dy = y - oy;
            float d = sqrtf(dx * dx + dy * dy) / r;
            if (d > 2.2f) continue;
            float rm = r * RW_TEXM;
            float depth = 0.32f * rm, rim = 0.11f * rm;
            if (d < 1.0f) {
                add += -depth * (1.0f - d * d) + rim * smooth(0.6f, 1.0f, d);
                if (d < 0.75f) *floor = true;
            } else {
                add += rim * expf(-(d - 1.0f) * 3.5f);
            }
        }
    return add;
}

/* Óxido: a red rock desert. Mesas with banded walls, canyons, dunes in the
 * low ground, craters. */
static float h_oxido(gen_t *g, float x, float y, uint8_t *k)
{
    uint32_t s = g->seed;
    float wx, wy;
    warp_at(g, x, y, &wx, &wy);
    *k = K_LAND;
    float e = fbm(wx, wy, 256, 6, 0.5f, s);
    float h = 9.0f + 16.0f * e;
    /* dunes where the ground is low */
    float low = smooth(0.0f, -0.35f, e);
    if (low > 0) {
        float ph = (x * 0.72f + y * 0.31f) * 0.11f + 4.0f * perlin(x / 64.0f, y / 64.0f, 16, s + 3);
        float du = sinf(ph);
        h += low * 1.8f * (du > 0 ? du * du : 0);
    }
    /* mesas: flat tops, steep walls */
    float m = fbm(wx * 0.9f, wy * 0.9f, 128, 4, 0.5f, s + 5);
    float lift = smooth(0.24f, 0.29f, m);
    if (lift > 0) {
        float top = 24.0f + 12.0f * (fbm(x, y, 128, 2, 0.5f, s + 6) * 0.5f + 0.5f);
        float step2 = smooth(0.36f, 0.39f, m) * 9.0f;     /* a second tier */
        h += lift * top + step2;
        if (lift > 0.98f) *k = K_MESA;
    }
    /* canyons along the lines of a ridged noise */
    float r = ridged(wx, wy, 256, 3, 0.5f, s + 9);
    float carve = smooth(0.86f, 0.96f, r);
    if (carve > 0) {
        h -= carve * (7.0f + lift * 20.0f);
        if (carve > 0.4f) *k = K_CANYON;
    }
    bool fl;
    h += craters(g, x, y, 0.28f, &fl);
    if (fl && *k != K_MESA) *k = K_CRATER;
    return h < 1.0f ? 1.0f : h;
}

/* Escarcha: snow plains, blue ice ridges, crevasses, methane lakes */
static float h_escarcha(gen_t *g, float x, float y, uint8_t *k)
{
    uint32_t s = g->seed;
    float wx, wy;
    warp_at(g, x, y, &wx, &wy);
    *k = K_LAND;
    float e = fbm(wx, wy, 256, 6, 0.5f, s);
    float h = 11.0f + 17.0f * e;
    float rg = ridged(wx, wy, 128, 5, 0.5f, s + 5);
    h += 42.0f * rg * rg * smooth(-0.05f, 0.35f, e);
    float cv = ridged(x, y, 64, 2, 0.5f, s + 11);
    float cut = smooth(0.90f, 0.97f, cv) * smooth(0.0f, 0.2f, e + 0.1f);
    if (cut > 0.3f) *k = K_CREVASSE;
    h -= cut * 5.0f;
    bool fl;
    h += craters(g, x, y, 0.08f, &fl) * 0.6f;
    return h < 0.5f ? 0.5f : h;
}

/* Brasa: black rock in ridges, volcanoes with lava in their craters, and
 * rivers of lava down the valleys */
static float h_brasa(gen_t *g, float x, float y, uint8_t *k)
{
    uint32_t s = g->seed;
    float wx, wy;
    warp_at(g, x, y, &wx, &wy);
    *k = K_LAND;
    float e = fbm(wx, wy, 256, 6, 0.5f, s);
    float h = 12.0f + 14.0f * e;
    h += 20.0f * ridged(wx, wy, 128, 5, 0.5f, s + 5) * smooth(-0.1f, 0.3f, e);
    /* the rivers: the lines of a ridged noise, cut under the lava's level */
    float r = ridged(wx * 0.8f, wy * 0.8f, 256, 2, 0.5f, s + 17);
    float riv = smooth(0.86f, 0.95f, r);
    if (riv > 0) h = h * (1.0f - riv) + (g->wl - 1.5f) * riv;
    /* three volcanoes, each a cone with a crater of lava */
    for (int i = 0; i < 3; i++) {
        float cx = (float)(hash3((uint32_t)i, 1, s) & MASK), cy = (float)(hash3((uint32_t)i, 2, s) & MASK);
        float dx = fabsf(x - cx), dy = fabsf(y - cy);
        if (dx > N / 2) dx = N - dx;
        if (dy > N / 2) dy = N - dy;
        float d = sqrtf(dx * dx + dy * dy);
        float R = 120.0f + (float)(hash3((uint32_t)i, 3, s) & 63);
        if (d >= R) continue;
        float q = 1.0f - d / R;
        float cone = 12.0f + 70.0f * q * q * (0.9f + 0.2f * ridged(x, y, 32, 2, 0.5f, s + 40 + (uint32_t)i));
        float rc = 0.16f * R;
        if (d < rc) {
            cone = g->wl - 1.0f;
            *k = K_CRATER;
        } else if (d < rc * 1.4f) {
            cone += 4.0f;
        }
        if (cone > h || d < rc) h = cone;
    }
    return h < 0.5f ? 0.5f : h;
}

/* Prisma: a white plain, long low swells, crystal ridges */
static float h_prisma(gen_t *g, float x, float y, uint8_t *k)
{
    uint32_t s = g->seed;
    float wx, wy;
    warp_at(g, x, y, &wx, &wy);
    *k = K_LAND;
    float e = fbm(wx, wy, 256, 5, 0.5f, s);
    float h = 10.0f + 12.0f * e;
    /* swells to jump off */
    h += 3.5f * sinf((wx * 0.6f + wy * 0.8f) * 0.045f) * smooth(-0.2f, 0.2f, e);
    float rg = ridged(wx, wy, 128, 4, 0.5f, s + 5);
    h += 26.0f * rg * rg * rg * smooth(0.05f, 0.35f, e);
    if (rg > 0.7f && e > 0.1f) *k = K_MESA;
    bool fl;
    h += craters(g, x, y, 0.12f, &fl) * 0.5f;
    return h < 0.5f ? 0.5f : h;
}

/* Espora: soft hills, acid pools in the hollows */
static float h_espora(gen_t *g, float x, float y, uint8_t *k)
{
    uint32_t s = g->seed;
    float wx, wy;
    warp_at(g, x, y, &wx, &wy);
    *k = K_LAND;
    float e = fbm(wx, wy, 256, 6, 0.5f, s);
    float h = 9.5f + 18.0f * e;
    h += 16.0f * ridged(wx, wy, 128, 4, 0.5f, s + 5) * smooth(-0.05f, 0.4f, e);
    return h < 0.5f ? 0.5f : h;
}

static float world_h(gen_t *g, float x, float y, uint8_t *k)
{
    switch (g->w->kind) {
    case RW_ESCARCHA: return h_escarcha(g, x, y, k);
    case RW_ESPORA: return h_espora(g, x, y, k);
    case RW_BRASA: return h_brasa(g, x, y, k);
    case RW_PRISMA: return h_prisma(g, x, y, k);
    default: return h_oxido(g, x, y, k);
    }
}

#define NH (N / 2)

static void stage_half(void *arg, int part)
{
    gen_t *g = (gen_t *)arg;
    int y0 = part ? NH / 2 : 0, y1 = part ? NH : NH / 2;
    for (int y = y0; y < y1; y++) {
        for (int x = 0; x < NH; x++) {
            uint8_t k = K_LAND;
            g->hh[y * NH + x] = to_u(world_h(g, (float)(x * 2), (float)(y * 2), &k));
            g->kh[y * NH + x] = k;
        }
        if ((y & 7) == 0) prog(g, (y - y0) * 2, part);
    }
}

static void stage_heights(void *arg, int part)
{
    gen_t *g = (gen_t *)arg;
    int y0 = part ? N / 2 : 0, y1 = part ? N : N / 2;
    float amp = g->w->kind == RW_ESCARCHA ? 1.0f : 1.4f;
    for (int y = y0; y < y1; y++) {
        for (int x = 0; x < N; x++) {
            int hx = x >> 1, hy = y >> 1;
            float fx = (float)(x & 1) * 0.5f, fy = (float)(y & 1) * 0.5f;
            int hx1 = (hx + 1) & (NH - 1), hy1 = (hy + 1) & (NH - 1);
            const float iu = 1.0f / RW_HU;
            float a = (float)g->hh[hy * NH + hx] * iu, b = (float)g->hh[hy * NH + hx1] * iu;
            float c = (float)g->hh[hy1 * NH + hx] * iu, d = (float)g->hh[hy1 * NH + hx1] * iu;
            float ab = a + (b - a) * fx, cd = c + (d - c) * fx;
            float h = ab + (cd - ab) * fy;
            uint8_t k = g->kh[hy * NH + hx];
            if (h > g->wl + 0.8f) h += amp * g->detail[((y & 127) << 7) | (x & 127)];
            g->hq[IDX(x, y)] = to_u(h);
            g->kind[IDX(x, y)] = (uint8_t)(k << 4);
        }
        if ((y & 15) == 0) prog(g, y - y0, part);
    }
}

/* --------------------------------------------------------------------------
 * Stage 2: what the height map holds (boulders, stalks) and the props
 * -------------------------------------------------------------------------- */

static inline float hm(const gen_t *g, int x, int y)
{
    return (float)g->hq[IDX(x, y)] * (1.0f / RW_HU);
}

static float slope_at(const gen_t *g, int x, int y)
{
    float dx = (hm(g, x + 1, y) - hm(g, x - 1, y)) / (2 * RW_TEXM);
    float dy = (hm(g, x, y + 1) - hm(g, x, y - 1)) / (2 * RW_TEXM);
    return sqrtf(dx * dx + dy * dy);
}

static void raise(gen_t *g, int x, int y, float top, int kind)
{
    int i = IDX(x, y);
    uint16_t u = to_u(top);
    if (u > g->hq[i]) {
        g->hq[i] = u;
        g->kind[i] = (uint8_t)(kind << 4);
    }
}

static void stamp_dome(gen_t *g, int cx, int cy, float r, float ht, int kind)
{
    float base = hm(g, cx, cy);
    int ir = (int)ceilf(r);
    for (int dy = -ir; dy <= ir; dy++)
        for (int dx = -ir; dx <= ir; dx++) {
            float d = sqrtf((float)(dx * dx + dy * dy)) / r;
            if (d > 1) continue;
            raise(g, cx + dx, cy + dy, base + ht * sqrtf(1.0f - d * d), kind);
        }
}

static void stage_small(gen_t *g)
{
    int kind = g->w->kind;
    uint32_t s = g->seed + 991;
    for (int gy = 0; gy < N; gy += 4) {
        for (int gx = 0; gx < N; gx += 4) {
            uint32_t hsh = hash3((uint32_t)gx, (uint32_t)gy, s);
            int x = gx + (int)(hsh & 3), y = gy + (int)((hsh >> 2) & 3);
            float h = hm(g, x, y);
            if (g->wl > 0 && h < g->wl + 0.6f) continue;
            float sl = slope_at(g, x, y);
            float dens = fbm((float)x, (float)y, 64, 3, 0.5f, s) + 0.6f * hash01((uint32_t)x, (uint32_t)y, s + 1) - 0.3f;
            switch (kind) {
            case RW_OXIDO:
                /* boulders, more at the foot of the walls */
                if (dens < 0.25f || sl > 0.9f) continue;
                stamp_dome(g, x, y, 0.8f + (float)((hsh >> 8) & 3) * 0.4f, 1.0f + (float)((hsh >> 12) & 3) * 0.5f,
                           K_BOULDER);
                break;
            case RW_BRASA:
                /* black boulders */
                if (dens < 0.35f || sl > 0.9f) continue;
                stamp_dome(g, x, y, 0.8f + (float)((hsh >> 8) & 3) * 0.4f, 1.0f + (float)((hsh >> 12) & 3) * 0.4f,
                           K_BOULDER);
                break;
            case RW_PRISMA:
                /* little shards that catch the light */
                if (dens < 0.5f || sl > 0.6f || ((hsh >> 20) & 3)) continue;
                raise(g, x, y, hm(g, x, y) + 0.4f + (float)((hsh >> 16) & 3) * 0.3f, K_STALK);
                break;
            case RW_ESPORA:
                /* glowing knobs, low, here and there */
                if (dens < 0.45f || sl > 0.6f || ((hsh >> 20) & 3)) continue;
                raise(g, x, y, hm(g, x, y) + 0.5f + (float)((hsh >> 16) & 3) * 0.25f, K_STALK);
                break;
            default: break;
            }
        }
    }
}

static void add_prop(rw_world_t *w, int kind, float x, float y, float z, float yaw, float size, int var)
{
    if (w->nprop >= RW_PROPS) return;
    rw_prop_t *p = &w->prop[w->nprop++];
    p->kind = (uint8_t)kind;
    p->var = (uint8_t)var;
    p->x = rvw_wrap(x);
    p->y = rvw_wrap(y);
    p->z = z;
    p->yaw = yaw;
    p->size = size;
}

static void stage_props(gen_t *g)
{
    rw_world_t *w = g->w;
    w->nprop = 0;
    uint32_t s = g->seed + 3131;
    const int STEP = w->kind == RW_ESPORA ? 14 : 20;
    for (int gy = 0; gy < N; gy += STEP)
        for (int gx = 0; gx < N; gx += STEP) {
            uint32_t h = hash3((uint32_t)gx, (uint32_t)gy, s);
            int x = gx + (int)(h % (uint32_t)STEP), y = gy + (int)((h >> 8) % (uint32_t)STEP);
            float base = hm(g, x, y);
            if (g->wl > 0 && base < g->wl + 0.8f) continue;
            float sl = slope_at(g, x, y);
            float dens = fbm((float)x, (float)y, 128, 3, 0.5f, s) * 1.4f + hash01((uint32_t)x, (uint32_t)y, s + 2) * 0.8f;
            /* sink the foot to the lowest round it */
            float z = base;
            for (int k = 0; k < 4; k++) {
                float q = hm(g, x + (k & 1 ? 2 : -2), y + (k & 2 ? 2 : -2));
                if (q < z) z = q;
            }
            float yaw = (float)((h >> 16) & 255) * (6.2831853f / 256.0f);
            float r01 = (float)((h >> 24) & 255) / 255.0f;
            switch (w->kind) {
            case RW_OXIDO:
                if (sl < 0.5f && dens > 0.75f) add_prop(w, RW_P_SPIRE, (float)x * RW_TEXM, (float)y * RW_TEXM, z, yaw,
                                                     9.0f + r01 * 12.0f, 0);
                else if (sl < 0.7f && dens > 0.35f)
                    add_prop(w, RW_P_BOULDER, (float)x * RW_TEXM, (float)y * RW_TEXM, z, yaw, 2.0f + r01 * 3.5f, (int)(h & 3));
                break;
            case RW_ESCARCHA:
                if (sl > 0.25f && sl < 0.9f && dens > 0.45f)
                    add_prop(w, RW_P_CRYSTAL, (float)x * RW_TEXM, (float)y * RW_TEXM, z, yaw, 5.0f + r01 * 7.0f, (int)(h & 3));
                else if (sl < 0.25f && dens > 0.85f)
                    add_prop(w, RW_P_SPIRE, (float)x * RW_TEXM, (float)y * RW_TEXM, z, yaw, 14.0f + r01 * 16.0f, 1);
                break;
            case RW_BRASA:
                if (sl < 0.6f && dens > 0.8f)
                    add_prop(w, RW_P_SPIRE, (float)x * RW_TEXM, (float)y * RW_TEXM, z, yaw, 8.0f + r01 * 10.0f, 2);
                else if (sl < 0.7f && dens > 0.45f)
                    add_prop(w, RW_P_BOULDER, (float)x * RW_TEXM, (float)y * RW_TEXM, z, yaw, 2.0f + r01 * 3.0f, 4 + (int)(h & 3));
                break;
            case RW_PRISMA:
                if (sl < 0.9f && dens > 0.25f)
                    add_prop(w, RW_P_CRYSTAL, (float)x * RW_TEXM, (float)y * RW_TEXM, z, yaw,
                             dens > 0.75f ? 8.0f + r01 * 8.0f : 3.0f + r01 * 4.0f, 4 + (int)(h & 3));
                else if (sl < 0.3f && dens > 0.0f && (h & 15) == 0)
                    add_prop(w, RW_P_SPIRE, (float)x * RW_TEXM, (float)y * RW_TEXM, z, yaw, 14.0f + r01 * 12.0f, 3);
                break;
            case RW_ESPORA:
                if (sl < 0.55f && dens > 0.12f)
                    add_prop(w, RW_P_MUSHROOM, (float)x * RW_TEXM, (float)y * RW_TEXM, z, yaw,
                             dens > 0.6f ? 9.0f + r01 * 10.0f : 3.5f + r01 * 5.0f, (int)(h & 3));
                break;
            default: break;
            }
        }
}

/* --------------------------------------------------------------------------
 * Stage 3: shadows, swept along each row from the sun's side
 * -------------------------------------------------------------------------- */

static void stage_shadows(void *arg, int part)
{
    gen_t *g = (gen_t *)arg;
    const float *sun = g->w->sun;
    float horiz = fabsf(sun[0]);
    if (horiz < 0.05f) horiz = 0.05f;
    int drop = (int)(RW_TEXM * sun[2] / horiz * RW_HU + 0.5f);
    if (drop < 1) drop = 1;
    int dir = sun[0] > 0 ? -1 : 1;
    int y0 = part ? N / 2 : 0, y1 = part ? N : N / 2;
    uint16_t wl_u = to_u(g->wl);
    for (int y = y0; y < y1; y++) {
        uint16_t *row = g->hq + ((size_t)y << RW_LG);
        uint8_t *kr = g->kind + ((size_t)y << RW_LG);
        int s = 0;
        for (int lap = 0; lap < 2; lap++) {
            for (int n = 0; n < N; n++) {
                int x = dir < 0 ? N - 1 - n : n;
                int h = row[x] < wl_u ? wl_u : row[x];
                s -= drop;
                if (h > s) s = h;
                if (lap) {
                    int under = s - h;
                    int lit = 15 - under / 12;
                    if (lit < 0) lit = 0;
                    kr[x] = (uint8_t)((kr[x] & 0xF0) | lit);
                }
            }
        }
    }
}

/* --------------------------------------------------------------------------
 * Stage 4: colours, and the pools' depth
 * -------------------------------------------------------------------------- */

typedef struct {
    float r, g, b;
} rgb_t;

static inline rgb_t RGB(uint32_t c)
{
    rgb_t o = { (float)((c >> 16) & 255) / 255.0f, (float)((c >> 8) & 255) / 255.0f, (float)(c & 255) / 255.0f };
    return o;
}

static inline rgb_t mixc(rgb_t a, rgb_t b, float t)
{
    rgb_t o = { a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t };
    return o;
}

static inline uint16_t to565(float r, float g, float b)
{
    int R = (int)(clampf(r, 0, 1) * 31.0f + 0.5f);
    int G = (int)(clampf(g, 0, 1) * 63.0f + 0.5f);
    int B = (int)(clampf(b, 0, 1) * 31.0f + 0.5f);
    return (uint16_t)((R << 11) | (G << 5) | B);
}

static const uint32_t STALK[] = { 0x48F4D8, 0xF060D8, 0xFFC860, 0x9AF060 };

static rgb_t albedo(gen_t *g, int x, int y, float h, float sl, int k, bool *emit)
{
    uint32_t s = g->seed;
    float n1 = hash01((uint32_t)x, (uint32_t)y, s + 5) - 0.5f;
    float n2 = (float)g->pat[((y & MASK) >> 2 & 255) * 256 + ((x & MASK) >> 2 & 255)] * (1.0f / 160.0f);
    *emit = false;
    float wl = g->wl;
    switch (g->w->kind) {
    case RW_ESCARCHA:
        if (k == K_CREVASSE) return mixc(RGB(0x1E4A8A), RGB(0x2E66AA), n1 + 0.5f);
        if (wl > 0 && h < wl + 0.9f) return mixc(RGB(0x9AA6C4), RGB(0xB8C2DA), n1 + 0.5f);
        if (sl > 1.0f) return mixc(RGB(0x34384E), RGB(0x4A4E66), n1 + 0.5f);
        if (sl > 0.45f) return mixc(RGB(0x5E9CD6), RGB(0x8CC4F0), clampf(n2 + 0.5f, 0, 1));
        return mixc(mixc(RGB(0xD8E0F2), RGB(0xF8FAFF), n1 + 0.5f), RGB(0xC4B8E8), clampf(n2 * 0.8f, 0, 0.35f));
    case RW_BRASA:
        if (k == K_BOULDER) return mixc(RGB(0x1E1A1A), RGB(0x2E2826), n1 + 0.5f);
        if (k == K_CRATER) return mixc(RGB(0x3A2420), RGB(0x4A2C24), n1 + 0.5f);
        /* the rock: black, glowing cracks in it here and there */
        if (n2 > 0.36f && sl < 0.7f && n1 > 0.25f) {
            *emit = true;
            return mixc(RGB(0xB83A10), RGB(0xFF8A2A), n1);
        }
        if (sl > 0.8f) return mixc(RGB(0x2A2422), RGB(0x3E3430), n1 + 0.5f);
        if (wl > 0 && h < wl + 1.2f) return mixc(RGB(0x4A2A1E), RGB(0x5E3420), n1 + 0.5f);
        return mixc(RGB(0x34302E), RGB(0x4E4642), clampf(n2 + 0.5f, 0, 1));
    case RW_PRISMA: {
        if (k == K_STALK) {
            *emit = true;
            static const uint32_t SH[4] = { 0xFFD8F4, 0xC8F4FF, 0xFFF4C8, 0xE0D0FF };
            return RGB(SH[hash3((uint32_t)(x / 3), (uint32_t)(y / 3), s + 9) & 3]);
        }
        /* white, with pastel bands */
        rgb_t base = mixc(RGB(0xE8E6F0), RGB(0xFFFFFF), n1 + 0.5f);
        float band = sinf(h * 0.9f + n2 * 2.0f) * 0.5f + 0.5f;
        rgb_t tint = n2 > 0 ? RGB(0xF4C8E8) : RGB(0xC0E8F4);
        if (k == K_MESA || sl > 0.7f) return mixc(RGB(0xB8C8F0), RGB(0xD8C0F4), band);
        return mixc(base, tint, band * 0.35f);
    }
    case RW_ESPORA:
        if (k == K_STALK) {
            *emit = true;
            uint32_t c = STALK[hash3((uint32_t)(x / 3), (uint32_t)(y / 3), s + 9) & 3];
            return mixc(RGB(c), RGB(0xFFFFFF), n1 > 0.3f ? 0.3f : 0.0f);
        }
        if (wl > 0 && h < wl + 1.1f) return mixc(RGB(0x2E5A3A), RGB(0x46784A), n1 + 0.5f);
        /* glowing moss in patches, bright spots in it */
        if (n2 > 0.26f && sl < 0.6f) {
            *emit = true;
            if (n1 > 0.42f) return RGB(0xF070E0);
            return mixc(RGB(0x0E5A52), RGB(0x1E9A86), clampf((n2 - 0.26f) * 3.0f, 0, 1));
        }
        if (sl > 0.8f) return mixc(RGB(0x3A3046), RGB(0x4A3E58), n1 + 0.5f);
        return mixc(RGB(0x34283E), RGB(0x54406A), clampf(n2 + 0.5f, 0, 1));
    default: {
        if (k == K_BOULDER) return mixc(RGB(0x4E2C22), RGB(0x6A3E2E), n1 + 0.5f);
        if (k == K_CRATER) return mixc(RGB(0x8A4630), RGB(0xA0583A), clampf(n2 + 0.5f, 0, 1));
        if (k == K_CANYON) return mixc(RGB(0x6A2E22), RGB(0x84402C), n1 + 0.5f);
        if (sl > 0.75f) {
            /* the walls show their layers */
            float band = sinf(h * 1.15f + n2 * 1.5f) * 0.5f + 0.5f;
            rgb_t c = mixc(RGB(0x8A3A24), RGB(0xC8784A), band);
            if (band > 0.85f) c = mixc(c, RGB(0xE8B080), 0.5f);
            return mixc(c, RGB(0x000000), n1 * 0.12f + 0.04f);
        }
        if (k == K_MESA) return mixc(RGB(0xC07A50), RGB(0xD49464), clampf(n2 + 0.5f, 0, 1));
        return mixc(RGB(0xB0502A), RGB(0xD27E46), clampf(n2 + 0.5f + n1 * 0.3f, 0, 1));
    }
    }
}

static void stage_colours(void *arg, int part)
{
    gen_t *g = (gen_t *)arg;
    rw_world_t *w = g->w;
    rgb_t sunc = RGB(w->sun_col);
    rgb_t sky = RGB(w->sky_top), hor = RGB(w->sky_hor);
    rgb_t amb = mixc(sky, hor, 0.6f);
    float ambk = w->amb;
    float sunk = w->night ? 0.55f : 1.0f;
    uint16_t wl_u = g->wl > 0 ? to_u(g->wl) : 0;
    int y0 = part ? N / 2 : 0, y1 = part ? N : N / 2;
    for (int y = y0; y < y1; y++) {
        for (int x = 0; x < N; x++) {
            int i = IDX(x, y);
            int hu = g->hq[i];
            int k = g->kind[i] >> 4, shadow = g->kind[i] & 15;
            if (hu < wl_u) {
                /* the depth in 32 steps of a square law, and a noise */
                float d = (float)(wl_u - hu) / RW_HU;
                int dq = (int)(sqrtf(d / 12.0f) * 31.0f + 0.5f);
                if (dq > 31) dq = 31;
                if (dq < 0) dq = 0;
                uint32_t nz = hash3((uint32_t)x, (uint32_t)y, g->seed + 17) & 63u;
                if (shadow < 8) nz |= 32u;
                else nz &= 31u;
                w->lev[0][TIX(x, y)] = (uint32_t)dq | (nz << 5) | ((uint32_t)wl_u << 16) | RW_LIQUID;
                continue;
            }
            float h = (float)hu / RW_HU;
            float dx = (hm(g, x + 1, y) - hm(g, x - 1, y)) / (2 * RW_TEXM);
            float dy = (hm(g, x, y + 1) - hm(g, x, y - 1)) / (2 * RW_TEXM);
            float sl = sqrtf(dx * dx + dy * dy);
            bool emit;
            rgb_t a = albedo(g, x, y, h, sl, k, &emit);
            float r, gg, b;
            if (emit) {
                r = a.r;
                gg = a.g;
                b = a.b;
            } else {
                float il = 1.0f / sqrtf(dx * dx + dy * dy + 1.0f);
                float nx = -dx * il, ny = -dy * il, nz = il;
                float dif = nx * w->sun[0] + ny * w->sun[1] + nz * w->sun[2];
                if (dif < 0) dif = 0;
                dif *= (float)shadow * (1.0f / 15.0f);
                float around = (hm(g, x + 4, y) + hm(g, x - 4, y) + hm(g, x, y + 4) + hm(g, x, y - 4)) * 0.25f;
                float ao = clampf(1.0f - (around - h) * 0.035f, 0.55f, 1.08f);
                float am = ambk * ao * (0.75f + 0.25f * nz);
                r = a.r * (amb.r * am + sunc.r * dif * sunk);
                gg = a.g * (amb.g * am + sunc.g * dif * sunk);
                b = a.b * (amb.b * am + sunc.b * dif * sunk);
                /* the night's pools light the shores round them */
                if (w->liq_glow && wl_u && h < g->wl + 2.5f) {
                    float gl = (g->wl + 2.5f - h) * 0.12f;
                    rgb_t lc = RGB(w->liq_shallow);
                    r += lc.r * gl;
                    gg += lc.g * gl;
                    b += lc.b * gl;
                }
            }
            w->lev[0][TIX(x, y)] = (uint32_t)to565(r, gg, b) | ((uint32_t)hu << 16);
        }
        if ((y & 15) == 0) prog(g, y - y0, part);
    }
}

/* --------------------------------------------------------------------------
 * Stage 5: the far levels
 * -------------------------------------------------------------------------- */

static void make_level(rw_world_t *w, int l)
{
    int n = N >> l, lg = RW_LG - l;
    const uint32_t *src = w->lev[l - 1];
    uint32_t *dst = w->lev[l];
    int slg = lg + 1;
    for (int y = 0; y < n; y++) {
        for (int x = 0; x < n; x++) {
            uint32_t X = (uint32_t)(2 * x), Y = (uint32_t)(2 * y);
            uint32_t t[4] = { src[rvw_idx(X, Y, slg)], src[rvw_idx(X + 1, Y, slg)], src[rvw_idx(X, Y + 1, slg)],
                              src[rvw_idx(X + 1, Y + 1, slg)] };
            int r = 0, g = 0, b = 0, hs = 0, hx = 0, wet = 0, dep = 0, dry = 0;
            uint32_t nz = 0;
            for (int i = 0; i < 4; i++) {
                int h = rvw_h(t[i]);
                hs += h;
                if (h > hx) hx = h;
                if (t[i] & RW_LIQUID) {
                    wet++;
                    dep += (int)RW_DEPTH(t[i]);
                    nz = RW_NOISE(t[i]);
                } else {
                    r += (t[i] >> 11) & 31;
                    g += (t[i] >> 5) & 63;
                    b += t[i] & 31;
                    dry++;
                }
            }
            if (wet >= 2) {
                uint32_t wh = 0;
                for (int i = 0; i < 4; i++)
                    if (t[i] & RW_LIQUID) {
                        wh = (uint32_t)rvw_h(t[i]);
                        break;
                    }
                dst[rvw_idx((uint32_t)x, (uint32_t)y, lg)] = (uint32_t)(dep / wet) | (nz << 5) | (wh << 16) | RW_LIQUID;
            } else {
                uint32_t h = (uint32_t)((hs / 4 + hx) / 2);
                dst[rvw_idx((uint32_t)x, (uint32_t)y, lg)] =
                    (uint32_t)(((r / dry) << 11) | ((g / dry) << 5) | (b / dry)) | (h << 16);
            }
        }
    }
}

/* --------------------------------------------------------------------------
 * Each planet's light and sky
 * -------------------------------------------------------------------------- */

static void set_sky(rw_world_t *w, int kind)
{
    float el, az;
    w->night = false;
    w->stars = false;
    w->nebula = false;
    w->liq_glow = false;
    w->cloud_z = 700.0f;
    w->nbody = 0;
    w->gravity = 9.8f;
    w->embers = false;
    memset(w->body, 0, sizeof w->body);
    switch (kind) {
    case RW_ESCARCHA:   /* a violet dusk under a ringed giant */
        el = 0.16f, az = 3.5f;
        w->sun_col = 0xFFE4EC;
        w->sky_top = 0x1E1840;
        w->sky_hor = 0xC4A4D8;
        w->fog = 0xB4A6D2;
        w->cloud_lit = 0xF0D8F0;
        w->cloud_dark = 0x6A5A8A;
        w->liq_shallow = 0x3A7A8A;
        w->liq_deep = 0x0A1A34;
        w->clouds = 0.22f;
        w->fog_near = 260;
        w->fog_far = 1150;
        w->liquid = 6.0f;
        w->amb = 0.72f;
        w->stars = true;
        w->nbody = 2;
        w->body[0] = (rw_body_t){ 0.0f, 0.13f, 0.13f, 0xE8C090, 0xB07448, 7, 2.3f, 0.38f, false };
        w->body[1] = (rw_body_t){ 0.0f, 0.24f, 0.02f, 0xDCE4F0, 0xA0A8B8, 0, 0, 0, false };
        break;
    case RW_ESPORA:     /* a night of mushrooms, a green moon, a nebula */
        el = 0.42f, az = 2.2f;
        w->night = true;
        w->stars = true;
        w->nebula = true;
        w->neb_a = 0xC03CA8;
        w->neb_b = 0x2CA8B8;
        w->sun_col = 0x9CC8E8;
        w->sky_top = 0x05060E;
        w->sky_hor = 0x3A2258;
        w->fog = 0x2A1E44;
        w->cloud_lit = 0x2A2444;
        w->cloud_dark = 0x0A0A14;
        w->liq_shallow = 0x6CFF7A;
        w->liq_deep = 0x0E7A34;
        w->liq_glow = true;
        w->clouds = 0.0f;
        w->fog_near = 120;
        w->fog_far = 720;
        w->liquid = 5.5f;
        w->amb = 2.6f;
        w->nbody = 1;
        w->body[0] = (rw_body_t){ 0.0f, 0.17f, 0.06f, 0xC8F0B0, 0x7AA880, 3, 0, 0, false };
        break;
    case RW_BRASA:      /* red dark sky, ash, lava */
        el = 0.35f, az = 2.0f;
        w->sun_col = 0xFF9A60;
        w->sky_top = 0x2A0E0C;
        w->sky_hor = 0x8A3A1E;
        w->fog = 0x5A2A1A;
        w->cloud_lit = 0x8A4A30;
        w->cloud_dark = 0x2A1814;
        w->liq_shallow = 0xFFC040;
        w->liq_deep = 0xE04010;
        w->liq_glow = true;
        w->clouds = 0.55f;
        w->cloud_z = 420.0f;
        w->fog_near = 140;
        w->fog_far = 800;
        w->liquid = 4.0f;
        w->amb = 1.3f;
        w->embers = true;
        w->nbody = 1;
        w->body[0] = (rw_body_t){ 0.0f, 0.15f, 0.05f, 0xE87040, 0x8A2A1A, 4, 0, 0, false };
        break;
    case RW_PRISMA:     /* a white plain, two suns, light gravity */
        el = 0.5f, az = 4.0f;
        w->sun_col = 0xFFF8F0;
        w->sky_top = 0x2A7EA8;
        w->sky_hor = 0xF4E8FA;
        w->fog = 0xEAE2F6;
        w->cloud_lit = 0xFFFFFF;
        w->cloud_dark = 0xC8C0E0;
        w->liq_shallow = 0;
        w->liq_deep = 0;
        w->clouds = 0.12f;
        w->fog_near = 300;
        w->fog_far = 1300;
        w->liquid = 0.0f;
        w->amb = 0.6f;
        w->gravity = 3.8f;
        w->nbody = 2;
        w->body[0] = (rw_body_t){ 0.0f, 0.12f, 0.022f, 0xFFE0A0, 0xFFC060, 0, 0, 0, true };
        w->body[1] = (rw_body_t){ 0.0f, 0.2f, 0.035f, 0xC8D8F0, 0x8098C0, 2, 1.9f, -0.5f, false };
        break;
    default:            /* Óxido: a red desert at mid-morning, two small moons */
        el = 0.62f, az = 0.9f;
        w->sun_col = 0xFFF2E4;
        w->sky_top = 0x8E5A4E;
        w->sky_hor = 0xF2C8A2;
        w->fog = 0xE4B48E;
        w->cloud_lit = 0xF8DCC4;
        w->cloud_dark = 0xB48468;
        w->liq_shallow = 0;
        w->liq_deep = 0;
        w->clouds = 0.16f;
        w->fog_near = 260;
        w->fog_far = 1200;
        w->liquid = 0.0f;
        w->amb = 0.5f;
        w->nbody = 2;
        w->body[0] = (rw_body_t){ 0.0f, 0.16f, 0.026f, 0xD8CCC0, 0x8C8078, 0, 0, 0, false };
        w->body[1] = (rw_body_t){ 0.0f, 0.23f, 0.013f, 0xC8BCB0, 0x7C706A, 0, 0, 0, false };
        break;
    }
    w->sun[0] = cosf(el) * cosf(az);
    w->sun[1] = cosf(el) * sinf(az);
    w->sun[2] = sinf(el);
}

/* --------------------------------------------------------------------------
 * The clouds
 * -------------------------------------------------------------------------- */

static uint8_t *s_cloud;

const uint8_t *rvw_clouds(void)
{
    return s_cloud;
}

void rvw_clouds_free(void)
{
    rv_free(s_cloud);
    s_cloud = NULL;
}

void rvw_clouds_make(uint32_t seed, float cover)
{
    int n = 1 << RW_CLOUD_LG;
    if (!s_cloud) s_cloud = (uint8_t *)rv_malloc((size_t)n * n);
    if (!s_cloud) return;
    for (int y = 0; y < n; y++) {
        for (int x = 0; x < n; x++) {
            float v = 0, amp = 1, norm = 0;
            int cell = 64;
            for (int o = 0; o < 5; o++) {
                v += amp * perlin((float)x / (float)cell, (float)y / (float)cell, n / cell, seed + (uint32_t)o * 31u);
                norm += amp;
                amp *= 0.55f;
                cell >>= 1;
            }
            v = v / norm + 0.5f;
            /* cover 0: the layer is kept for the nebula, its densities as they are */
            float d = cover > 0 ? (v - (1.0f - cover)) * 3.2f : (v - 0.35f) * 2.0f;
            s_cloud[y * n + x] = (uint8_t)(clampf(d, 0, 1) * 255.0f);
        }
    }
}

/* --------------------------------------------------------------------------
 * The whole
 * -------------------------------------------------------------------------- */

static void gen_free(rw_world_t *w)
{
    void **gen[] = { &w->gen_hq, &w->gen_hh, &w->gen_kh, &w->gen_pat, &w->gen_warp, &w->gen_detail };
    for (size_t k = 0; k < sizeof gen / sizeof gen[0]; k++) {
        rv_free(*gen[k]);
        *gen[k] = NULL;
    }
}

static bool gen_take(rw_world_t *w)
{
    if (!w->gen_hq) w->gen_hq = rv_malloc((size_t)N * N * 2);
    if (!w->gen_hh) w->gen_hh = rv_malloc((size_t)NH * NH * 2);
    if (!w->gen_kh) w->gen_kh = rv_malloc((size_t)NH * NH);
    if (!w->gen_warp) w->gen_warp = rv_malloc(sizeof(float) * WG * WG * 2);
    if (!w->gen_pat) w->gen_pat = rv_malloc(256 * 256);
    if (!w->gen_detail) w->gen_detail = rv_malloc(sizeof(float) * 128 * 128);
    if (w->gen_hq && w->gen_hh && w->gen_kh && w->gen_warp && w->gen_pat && w->gen_detail) return true;
    gen_free(w);
    return false;
}

bool rvw_alloc(rw_world_t *w)
{
    for (int l = 0; l < RW_LEVELS; l++) {
        if (w->lev[l]) continue;
        size_t n = (size_t)(N >> l) * (size_t)(N >> l) * 4;
        w->lev[l] = (uint32_t *)rv_malloc(n);
        if (!w->lev[l]) {
            rvw_free(w);
            return false;
        }
        if (l == 0 && !w->gen_hq) w->gen_hq = rv_malloc((size_t)N * N * 2);
        if (l == 1 && !w->gen_hh) w->gen_hh = rv_malloc((size_t)NH * NH * 2);
    }
    if (!gen_take(w)) {
        rvw_free(w);
        return false;
    }
    return true;
}

void rvw_free(rw_world_t *w)
{
    for (int l = 0; l < RW_LEVELS; l++) {
        rv_free(w->lev[l]);
        w->lev[l] = NULL;
    }
    gen_free(w);
}

/* the start: the flattest dry ground of a few spots round the middle,
 * heading to where the ground rises most (something to look at) */
static void find_start(rw_world_t *w)
{
    float bx = RW_SIZE * 0.5f, by = RW_SIZE * 0.5f, best = 1e9f;
    for (int i = 0; i < 96; i++) {
        float a = (float)i * 0.618f * 6.2831f, r = 40.0f + (float)(i % 12) * 30.0f;
        float px = rvw_wrap(RW_SIZE * 0.5f + cosf(a) * r), py = rvw_wrap(RW_SIZE * 0.5f + sinf(a) * r);
        if (rvw_liquid(w, px, py)) continue;
        float h = rvw_height(w, px, py);
        float sl = 0, ring = 0;
        for (int k = 0; k < 8; k++) {
            float q = rvw_height(w, rvw_wrap(px + cosf((float)k) * 12.0f), rvw_wrap(py + sinf((float)k) * 12.0f));
            sl += fabsf(q - h);
            /* and not down in a canyon or a crater: open ground round it */
            float o = rvw_height(w, rvw_wrap(px + cosf((float)k * 0.785f) * 60.0f), rvw_wrap(py + sinf((float)k * 0.785f) * 60.0f));
            if (o > h + 3.0f) ring += o - h - 3.0f;
        }
        sl += ring * 0.5f;
        if (sl < best) {
            best = sl;
            bx = px;
            by = py;
        }
    }
    float yaw = 0, rise = -1e9f;
    for (int k = 0; k < 16; k++) {
        float a = (float)k * 0.3927f, s = 0;
        for (int d = 1; d <= 6; d++)
            s += rvw_height(w, rvw_wrap(bx + cosf(a) * 60.0f * (float)d), rvw_wrap(by + sinf(a) * 60.0f * (float)d));
        if (s > rise) {
            rise = s;
            yaw = a;
        }
    }
    w->start[0] = bx;
    w->start[1] = by;
    w->start_yaw = yaw;
    /* the sky's bodies stand ahead, a little to the side */
    for (int i = 0; i < w->nbody; i++) w->body[i].az = yaw + (i ? 0.55f : -0.42f);
}

uint32_t (*rvw_probe)(void);

bool rvw_generate(rw_world_t *w, int kind, uint32_t seed, rw_split_fn split, volatile int *progress)
{
    if (!w->lev[0]) return false;
    gen_t g;
    memset(&g, 0, sizeof g);
    g.w = w;
    g.seed = seed * 2654435761u + 12345u;
    g.progress = progress;
    w->kind = kind % RW_WORLDS;
    w->seed = seed;
    set_sky(w, w->kind);
    g.wl = w->liquid;
    perm_make(g.seed);
    if (!gen_take(w)) return false;
    w->gen_free_kb = rvw_probe ? rvw_probe() : 0;
    g.hq = (uint16_t *)w->gen_hq;
    g.kind = (uint8_t *)w->lev[1];          /* 1 MB: level 1 is made last */
    g.hh = (uint16_t *)w->gen_hh;
    g.kh = (uint8_t *)w->gen_kh;
    g.pat = (int8_t *)w->gen_pat;
    g.warp = (float *)w->gen_warp;
    g.detail = (float *)w->gen_detail;
    uint32_t tq0 = rvr_now_us();

    for (int y = 0; y < 256; y++)
        for (int x = 0; x < 256; x++) {
            float v = perlin((float)x / 8.0f, (float)y / 8.0f, 32, g.seed + 6) +
                      0.5f * perlin((float)x / 4.0f, (float)y / 4.0f, 64, g.seed + 7);
            int q = (int)(v / 1.5f * 160.0f);
            g.pat[y * 256 + x] = (int8_t)(q < -127 ? -127 : q > 127 ? 127 : q);
        }
    for (int y = 0; y < 128; y++)
        for (int x = 0; x < 128; x++)
            g.detail[y * 128 + x] = perlin((float)x * 0.25f, (float)y * 0.25f, 32, g.seed + 999);
    {
        float amp = w->kind == RW_OXIDO || w->kind == RW_BRASA ? 40.0f : 55.0f;
        for (int y = 0; y < WG; y++)
            for (int x = 0; x < WG; x++) {
                float px = (float)(x * 8), py = (float)(y * 8);
                g.warp[y * WG + x] = amp * fbm(px + 300, py, 256, 3, 0.5f, g.seed + 11);
                g.warp[WG * WG + y * WG + x] = amp * fbm(px, py + 200, 256, 3, 0.5f, g.seed + 12);
            }
    }
    s_mincell = 4;
    g.prog0 = 0;
    g.prog1 = 35;
    if (!split || !split(stage_half, &g)) {
        stage_half(&g, 0);
        stage_half(&g, 1);
    }
    s_mincell = 2;
    g.prog0 = 35;
    g.prog1 = 45;
    if (!split || !split(stage_heights, &g)) {
        stage_heights(&g, 0);
        stage_heights(&g, 1);
    }
    uint32_t tq1 = rvr_now_us();
    stage_small(&g);
    stage_props(&g);
    if (progress) *progress = 55;
    if (!split || !split(stage_shadows, &g)) {
        stage_shadows(&g, 0);
        stage_shadows(&g, 1);
    }
    g.prog0 = 60;
    g.prog1 = 95;
    uint32_t tq2 = rvr_now_us();
    if (!split || !split(stage_colours, &g)) {
        stage_colours(&g, 0);
        stage_colours(&g, 1);
    }
    uint32_t tq3 = rvr_now_us();
    gen_free(w);
    for (int l = 1; l < RW_LEVELS; l++) make_level(w, l);
    uint32_t tq4 = rvr_now_us();
    w->gen_ms[0] = (tq1 - tq0) / 1000;
    w->gen_ms[1] = (tq2 - tq1) / 1000;
    w->gen_ms[2] = (tq3 - tq2) / 1000;
    w->gen_ms[3] = (tq4 - tq3) / 1000;
    int hx = 0;
    for (int i = 0; i < N * N; i++) {
        int h = rvw_h(w->lev[0][i]);
        if (h > hx) hx = h;
    }
    w->hmax = (float)hx / RW_HU;
    rvw_clouds_make(seed + 3, w->clouds);
    find_start(w);
    if (progress) *progress = 100;
    return true;
}

float rvw_height(const rw_world_t *w, float x, float y)
{
    float fx = x / RW_TEXM - 0.5f, fy = y / RW_TEXM - 0.5f;
    int ix = (int)floorf(fx), iy = (int)floorf(fy);
    float ax = fx - (float)ix, ay = fy - (float)iy;
    const uint32_t *m = w->lev[0];
    float a = (float)rvw_h(m[TIX(ix, iy)]), b = (float)rvw_h(m[TIX(ix + 1, iy)]);
    float c = (float)rvw_h(m[TIX(ix, iy + 1)]), d = (float)rvw_h(m[TIX(ix + 1, iy + 1)]);
    float ab = a + (b - a) * ax, cd = c + (d - c) * ax;
    return (ab + (cd - ab) * ay) / RW_HU;
}

bool rvw_liquid(const rw_world_t *w, float x, float y)
{
    int ix = (int)floorf(x / RW_TEXM), iy = (int)floorf(y / RW_TEXM);
    return (w->lev[0][TIX(ix, iy)] & RW_LIQUID) != 0;
}
