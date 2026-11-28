/*
 * CORSARIO - the worlds (see pr_world.h)
 *
 * Made in stages, each over rows and split between the two cores where it
 * can be, the way Planeo makes its own: the heights and what each texel is
 * (a beach, a rock, ice...), at half resolution and then at full with a
 * detail noise; the trees; the ports (a pier, houses, a lighthouse); the
 * shadows, swept along each row from the sun's side; the colours, lit, and
 * the sea's depth; the far levels. The heights live in a temporary array of
 * 16-bit units (2 MB) and the kind of each texel in the memory of level 1,
 * which is only filled at the end.
 */
#include "pr_world.h"
#include "pr_mem.h"

#include <math.h>
#include <string.h>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

uint32_t prr_now_us(void);

#define N       PW_N
#define MASK    (PW_N - 1)
#define IDX(x, y) ((((y) & MASK) << PW_LG) | ((x) & MASK))     /* the generation's own arrays, by rows */
#define TIX(x, y) prw_idx((uint32_t)(x) & MASK, (uint32_t)(y) & MASK, PW_LG)   /* level 0, in tiles */

/* what a texel is: the high nibble of the kind byte (the low one is the
 * shadow, 0 dark .. 15 lit) */
enum {
    K_LAND = 0,     /* the world decides by height and slope */
    K_PALM,
    K_TREE,
    K_PINE,
    K_DEAD,         /* the fog's bare trees */
    K_ROOF,
    K_PIER,
    K_TOWER,        /* the lighthouse */
    K_LAVA,
    K_ICE,          /* the north's floating ice */
    K_PLAZA,        /* a port's beaten ground */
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

/* The lattice's hash: a shuffled table of 1024, made once per world */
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

static inline float mixf(float a, float b, float t)
{
    return a + (b - a) * t;
}

/* distance on the torus, in texels */
static inline float tdist(float x, float y, float cx, float cy)
{
    float dx = fabsf(x - cx), dy = fabsf(y - cy);
    if (dx > N / 2) dx = N - dx;
    if (dy > N / 2) dy = N - dy;
    return sqrtf(dx * dx + dy * dy);
}

static inline float pow15(float x)
{
    return x * sqrtf(x);
}

/* --------------------------------------------------------------------------
 * The generation's state
 * -------------------------------------------------------------------------- */

typedef struct {
    pw_world_t *w;
    uint16_t   *hq;     /* heights, units */
    uint8_t    *kind;   /* kind << 4 | shadow */
    uint32_t    seed;
    float       wl;     /* the sea's level, metres */
    volatile int *progress;
    int         prog0, prog1;
    float      *hh;     /* the heights at half resolution, metres */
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
    float u = m * PW_HU;
    if (u < 0) u = 0;
    if (u > 32000) u = 32000;
    return (uint16_t)(u + 0.5f);
}

/* --------------------------------------------------------------------------
 * The heights of each world. Most of each is sea: islands of a few hundred
 * metres, shelves of shallow water round them, a few rocks in the open.
 * -------------------------------------------------------------------------- */

/* the shared shape: the sea's bed below 0, the land above; e is the noise */
static float coast(gen_t *g, float e, float shelf, float bed)
{
    if (e < 0) {
        /* a shelf of shallow water close to the land, then the deep */
        float d = -e;
        return g->wl - (d < shelf ? d / shelf * 3.0f : 3.0f + (d - shelf) * bed);
    }
    return g->wl;
}

static float h_caribe(gen_t *g, float x, float y, uint8_t *k)
{
    uint32_t s = g->seed;
    float wx, wy;
    warp_at(g, x, y, &wx, &wy);
    float e = fbm(wx, wy, 256, 7, 0.5f, s) * 1.9f - 0.30f;
    /* reefs: here and there the shelf comes up to a metre under the water */
    float reef = ridged(x, y, 64, 3, 0.5f, s + 21);
    *k = K_LAND;
    if (e < 0) {
        float h = coast(g, e, 0.10f, 60.0f);
        if (e > -0.22f && reef > 0.55f) h = mixf(h, g->wl - 0.9f, smooth(0.55f, 0.8f, reef) * 0.85f);
        return h;
    }
    float m = ridged(wx, wy, 128, 5, 0.5f, s + 5);
    return g->wl + 0.5f + 50.0f * pow15(e) + 34.0f * e * m;
}

static float h_volcan(gen_t *g, float x, float y, uint8_t *k)
{
    uint32_t s = g->seed;
    *k = K_LAND;
    float cx = N * 0.5f, cy = N * 0.5f;
    float d = tdist(x, y, cx, cy);
    float ang = atan2f(y - cy, x - cx);
    float R = 230.0f, rc = 30.0f;
    float wx, wy;
    warp_at(g, x, y, &wx, &wy);
    /* the reef's islets all over, and the volcano's island in the middle */
    float e = fbm(wx, wy, 256, 6, 0.5f, s) * 1.8f - 0.36f;
    float isl = 0.55f - d / 300.0f;
    if (isl > e) e = mixf(e, isl, 0.8f);
    float h = e < 0 ? coast(g, e, 0.12f, 50.0f) : g->wl + 0.5f + 40.0f * e;
    float q = 1.0f - d / R;
    if (q > 0) {
        float gul = ridged(ang * 40.0f + 500.0f, d * 0.6f, 32, 3, 0.5f, s + 4);
        float cone = 260.0f * q * sqrtf(q) * (0.92f + 0.12f * gul) + g->wl;
        float rim = 260.0f * pow15(1.0f - rc / R) + g->wl;
        if (d < rc) cone = rim - 45.0f * sqrtf(1.0f - d / rc);
        if (cone > h) h = cone;
        if (d < rc * 0.75f) {
            *k = K_LAVA;
            h = rim - 40.0f;
        }
        for (int i = 0; i < 3; i++) {
            float a = hash01((uint32_t)i, 7, s) * 6.2831f;
            float wig = 0.18f * perlin(d / 40.0f, (float)i * 10.0f, 64, s + 40 + (uint32_t)i);
            float da = ang - a - wig;
            while (da > 3.14159f) da -= 6.28318f;
            while (da < -3.14159f) da += 6.28318f;
            float half = 3.5f / (d + 20.0f);
            if (d > rc && d < R * (0.5f + 0.25f * hash01((uint32_t)i, 9, s)) && fabsf(da) < half) {
                *k = K_LAVA;
                h -= 2.5f * (1.0f - fabsf(da) / half);
            }
        }
    }
    return h;
}

static float h_niebla(gen_t *g, float x, float y, uint8_t *k)
{
    uint32_t s = g->seed;
    float wx, wy;
    warp_at(g, x, y, &wx, &wy);
    float e = fbm(wx, wy, 256, 6, 0.5f, s) * 1.9f - 0.32f;
    *k = K_LAND;
    if (e < 0) {
        /* lone rocks standing out of the water */
        /* a few rocks standing out of the water near the islands */
        float h = coast(g, e, 0.06f, 70.0f);
        if (e > -0.12f) {
            float r = ridged(x, y, 32, 2, 0.5f, s + 31);
            if (r > 0.95f) h = g->wl + (r - 0.95f) * 160.0f;
        }
        return h;
    }
    /* jagged crags, steep from the water */
    float m = ridged(wx, wy, 64, 5, 0.55f, s + 5);
    return g->wl + 1.0f + 30.0f * sqrtf(e) + 70.0f * e * m * m;
}

static float h_tormenta(gen_t *g, float x, float y, uint8_t *k)
{
    uint32_t s = g->seed;
    float wx, wy;
    warp_at(g, x, y, &wx, &wy);
    float e = fbm(wx, wy, 256, 6, 0.5f, s) * 1.8f - 0.30f;
    *k = K_LAND;
    if (e < 0) return coast(g, e, 0.05f, 80.0f);
    /* cliffs: the land rises fast from a thin beach, then rolling tops */
    float cl = smooth(0.0f, 0.06f, e);
    float tops = fbm(x, y, 128, 4, 0.5f, s + 3) * 0.5f + 0.5f;
    return g->wl + 0.8f + 34.0f * cl + 50.0f * e * tops;
}

static float h_hielo(gen_t *g, float x, float y, uint8_t *k)
{
    uint32_t s = g->seed;
    float wx, wy;
    warp_at(g, x, y, &wx, &wy);
    float e = fbm(wx, wy, 256, 6, 0.5f, s) * 1.8f - 0.36f;
    *k = K_LAND;
    if (e < 0) {
        /* the floating ice: flat-topped blocks with steep sides */
        float ice = fbm(x, y, 32, 3, 0.5f, s + 41) + 0.3f * fbm(x, y, 128, 2, 0.5f, s + 42);
        if (ice > 0.40f && e < -0.06f) {
            *k = K_ICE;
            return g->wl + 1.5f + smooth(0.40f, 0.47f, ice) * (2.0f + 6.0f * hash01((uint32_t)(x / 24), (uint32_t)(y / 24), s));
        }
        return coast(g, e, 0.08f, 70.0f);
    }
    float m = ridged(wx, wy, 128, 6, 0.45f, s);
    return g->wl + 1.0f + 60.0f * pow15(e) + 90.0f * e * m;
}

static float world_h(gen_t *g, float x, float y, uint8_t *k)
{
    switch (g->w->kind) {
    case PW_VOLCAN: return h_volcan(g, x, y, k);
    case PW_NIEBLA: return h_niebla(g, x, y, k);
    case PW_TORMENTA: return h_tormenta(g, x, y, k);
    case PW_HIELO: return h_hielo(g, x, y, k);
    default: return h_caribe(g, x, y, k);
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
            g->hh[y * NH + x] = world_h(g, (float)(x * 2), (float)(y * 2), &k);
            g->kh[y * NH + x] = k;
        }
        if ((y & 7) == 0) prog(g, (y - y0) * 2, part);
    }
}

static void stage_heights(void *arg, int part)
{
    gen_t *g = (gen_t *)arg;
    int y0 = part ? N / 2 : 0, y1 = part ? N : N / 2;
    float amp = g->w->kind == PW_HIELO ? 2.5f : 1.3f;
    for (int y = y0; y < y1; y++) {
        for (int x = 0; x < N; x++) {
            int hx = x >> 1, hy = y >> 1;
            float fx = (float)(x & 1) * 0.5f, fy = (float)(y & 1) * 0.5f;
            int hx1 = (hx + 1) & (NH - 1), hy1 = (hy + 1) & (NH - 1);
            float a = g->hh[hy * NH + hx], b = g->hh[hy * NH + hx1];
            float c = g->hh[hy1 * NH + hx], d = g->hh[hy1 * NH + hx1];
            float ab = a + (b - a) * fx, cd = c + (d - c) * fx;
            float h = ab + (cd - ab) * fy;
            uint8_t k = g->kh[hy * NH + hx];
            if (h > g->wl + 1.5f && k != K_LAVA && k != K_ICE)
                h += amp * g->detail[((y & 127) << 7) | (x & 127)] * clampf((h - g->wl - 1.5f) * 0.3f, 0, 1);
            g->hq[IDX(x, y)] = to_u(h);
            g->kind[IDX(x, y)] = (uint8_t)(k << 4);
        }
        if ((y & 15) == 0) prog(g, y - y0, part);
    }
}

/* --------------------------------------------------------------------------
 * Stage 2: trees
 * -------------------------------------------------------------------------- */

static inline float hm(const gen_t *g, int x, int y)
{
    return (float)g->hq[IDX(x, y)] * (1.0f / PW_HU);
}

static float slope_at(const gen_t *g, int x, int y)
{
    float dx = (hm(g, x + 1, y) - hm(g, x - 1, y)) / (2 * PW_TEXM);
    float dy = (hm(g, x, y + 1) - hm(g, x, y - 1)) / (2 * PW_TEXM);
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

/* A round crown (kind K_TREE / K_PINE) */
static void stamp_tree(gen_t *g, int cx, int cy, float r, float ht, int kind)
{
    float base = hm(g, cx, cy);
    int ir = (int)ceilf(r);
    for (int dy = -ir; dy <= ir; dy++) {
        for (int dx = -ir; dx <= ir; dx++) {
            float d = sqrtf((float)(dx * dx + dy * dy)) / r;
            if (d > 1) continue;
            float prof = kind == K_PINE ? (1.0f - d) * 0.85f + 0.15f : sqrtf(1.0f - d * d) * 0.55f + 0.45f;
            raise(g, cx + dx, cy + dy, base + ht * prof, kind);
        }
    }
}

/* A palm: a tall thin trunk and a star of fronds drooping from its top */
static void stamp_palm(gen_t *g, int cx, int cy, float ht, uint32_t hsh)
{
    float base = hm(g, cx, cy);
    /* the lean: the top a texel or two off the foot */
    int lx = (int)(hsh & 3) - 1, ly = (int)((hsh >> 2) & 3) - 1;
    raise(g, cx, cy, base + ht * 0.6f, K_PALM);
    int tx = cx + lx, ty = cy + ly;
    raise(g, tx, ty, base + ht, K_PALM);
    float a0 = (float)((hsh >> 4) & 63) * 0.1f;
    for (int arm = 0; arm < 6; arm++) {
        float a = a0 + (float)arm * 1.0472f;
        float ca = cosf(a), sa = sinf(a);
        for (int s = 1; s <= 4; s++) {
            int px = tx + (int)roundf(ca * (float)s * 0.95f), py = ty + (int)roundf(sa * (float)s * 0.95f);
            float droop = (float)(s * s) * 0.32f;
            raise(g, px, py, base + ht - droop, K_PALM);
        }
    }
}

/* A bare tree: a trunk and a few crooked branches */
static void stamp_dead(gen_t *g, int cx, int cy, float ht, uint32_t hsh)
{
    float base = hm(g, cx, cy);
    raise(g, cx, cy, base + ht, K_DEAD);
    for (int b = 0; b < 3; b++) {
        float a = (float)((hsh >> (b * 5)) & 31) * 0.2027f;
        int px = cx + (int)roundf(cosf(a) * 1.6f), py = cy + (int)roundf(sinf(a) * 1.6f);
        raise(g, px, py, base + ht * (0.55f + 0.12f * (float)b), K_DEAD);
    }
}

static void stage_trees(gen_t *g)
{
    int kind = g->w->kind;
    uint32_t s = g->seed + 991;
    for (int gy = 0; gy < N; gy += 3) {
        for (int gx = 0; gx < N; gx += 3) {
            uint32_t hsh = hash3((uint32_t)gx, (uint32_t)gy, s);
            int x = gx + (int)(hsh & 3) - 1, y = gy + (int)((hsh >> 2) & 3) - 1;
            int k = g->kind[IDX(x, y)] >> 4;
            if (k != K_LAND) continue;
            float h = hm(g, x, y);
            if (h < g->wl + 1.2f) continue;
            float dens = fbm((float)x, (float)y, 64, 3, 0.5f, s) + 0.5f * hash01((uint32_t)x, (uint32_t)y, s + 1) - 0.25f;
            float sl = slope_at(g, x, y);
            float ht = 6.0f + (float)((hsh >> 8) & 7) * 0.7f;
            switch (kind) {
            case PW_CARIBE:
                if (sl > 0.6f || dens < -0.05f) continue;
                if (h < g->wl + 6.0f || (hsh >> 20) & 1) stamp_palm(g, x, y, 7.0f + (float)((hsh >> 8) & 7) * 0.6f, hsh >> 11);
                else stamp_tree(g, x, y, 1.6f + (float)((hsh >> 4) & 7) * 0.12f, ht, K_TREE);
                break;
            case PW_VOLCAN:
                if (sl > 0.5f || h > g->wl + 40.0f || dens < 0.05f) continue;
                if (h < g->wl + 8.0f) stamp_palm(g, x, y, 6.5f + (float)((hsh >> 8) & 7) * 0.5f, hsh >> 11);
                else stamp_tree(g, x, y, 1.5f, ht, K_TREE);
                break;
            case PW_NIEBLA:
                if (sl > 0.6f || dens < 0.25f || (hsh >> 24) % 7) continue;
                stamp_dead(g, x, y, 2.5f + (float)((hsh >> 8) & 7) * 0.4f, hsh >> 12);
                break;
            case PW_TORMENTA:
                if (sl > 0.5f || dens < 0.1f || h < g->wl + 5.0f) continue;
                stamp_tree(g, x, y, 1.4f + (float)((hsh >> 4) & 7) * 0.1f, ht * 0.8f, K_TREE);
                break;
            case PW_HIELO:
                if (sl > 0.75f || h > g->wl + 70.0f || dens < 0.0f) continue;
                stamp_tree(g, x, y, 1.1f + (float)((hsh >> 4) & 7) * 0.1f, 8.0f + (float)((hsh >> 8) & 7), K_PINE);
                break;
            default: break;
            }
        }
    }
}

/* --------------------------------------------------------------------------
 * The ports: where a sheltered bit of water meets a low coast. A pier out
 * into the water, a square of beaten ground, houses round it and a
 * lighthouse on the point.
 * -------------------------------------------------------------------------- */

static bool is_water(const gen_t *g, int x, int y)
{
    return hm(g, x, y) < g->wl && (g->kind[IDX(x, y)] >> 4) != K_ICE;
}

static void stamp_port(gen_t *g, pw_port_t *pt, int lx, int ly, float dx, float dy)
{
    /* (lx, ly) is the first land along (dx, dy) from the sea; the land is
     * ahead, the sea behind. The pier goes back out to sea. */
    float wl = g->wl;
    float px = -dx, py = -dy;           /* out to sea */
    float qx = -py, qy = px;            /* along the coast */
    uint32_t s = g->seed + 555 + (uint32_t)lx * 7u;
    /* the square: flattened ground a little over the water */
    for (int a = -2; a < 18; a++) {
        for (int b = -14; b <= 14; b++) {
            int x = lx + (int)roundf(dx * (float)a + qx * (float)b), y = ly + (int)roundf(dy * (float)a + qy * (float)b);
            float d = sqrtf((float)(b * b) * 0.6f + (float)(a * a) * 0.3f);
            float h = hm(g, x, y);
            float flat = wl + 1.4f;
            float t = smooth(12.0f, 8.0f, d);
            if (h < wl && a < 1) continue;          /* leave the water be */
            float nh = mixf(h, flat, t);
            g->hq[IDX(x, y)] = to_u(nh > wl + 0.6f ? nh : wl + 0.6f);
            if (t > 0.5f) g->kind[IDX(x, y)] = (uint8_t)(K_PLAZA << 4);
        }
    }
    /* the pier: 2 texels wide, 18 out */
    for (int a = -3; a < 18; a++) {
        for (int b = 0; b < 2; b++) {
            int x = lx + (int)roundf(px * (float)a + qx * (float)b), y = ly + (int)roundf(py * (float)a + qy * (float)b);
            int i = IDX(x, y);
            g->hq[i] = to_u(wl + 1.3f);
            g->kind[i] = (uint8_t)(K_PIER << 4);
        }
    }
    /* houses round the square, each its own size and roof */
    int nh = 0;
    for (int tries = 0; tries < 40 && nh < 9; tries++) {
        uint32_t h = hash3((uint32_t)tries, (uint32_t)lx, s);
        int a = 6 + (int)(h % 12u), b = (int)((h >> 8) % 27u) - 13;
        int w = 3 + (int)((h >> 16) & 1), d = 3 + (int)((h >> 17) & 1);
        float top = wl + 1.4f + 3.5f + (float)((h >> 20) & 3) * 0.8f;
        int cx = lx + (int)roundf(dx * (float)a + qx * (float)b), cy = ly + (int)roundf(dy * (float)a + qy * (float)b);
        bool ok = true;
        for (int j = -1; j <= d && ok; j++)
            for (int i = -1; i <= w && ok; i++) {
                int x = cx + i, y = cy + j;
                int k = g->kind[IDX(x, y)] >> 4;
                if (k == K_ROOF || k == K_PIER || is_water(g, x, y)) ok = false;
            }
        if (!ok) continue;
        float base = 0;
        for (int j = 0; j < d; j++)
            for (int i = 0; i < w; i++)
                if (hm(g, cx + i, cy + j) > base) base = hm(g, cx + i, cy + j);
        if (base > wl + 6.0f) continue;
        for (int j = 0; j < d; j++)
            for (int i = 0; i < w; i++) {
                int idx = IDX(cx + i, cy + j);
                /* a ridge along the middle: the roof */
                float ridge = (j == 0 || j == d - 1) ? 0.0f : 0.9f;
                g->hq[idx] = to_u((top > base + 3.0f ? top : base + 3.0f) + ridge);
                g->kind[idx] = (uint8_t)(K_ROOF << 4);
            }
        nh++;
    }
    /* the lighthouse: on the coast a little along, 2 x 2, 16 m */
    int tx = lx + (int)roundf(qx * 18.0f + dx * 2.0f), ty = ly + (int)roundf(qy * 18.0f + dy * 2.0f);
    float base = hm(g, tx, ty);
    if (base < wl + 0.5f) base = wl + 0.5f;
    for (int j = -1; j <= 2; j++)
        for (int i = -1; i <= 2; i++) {
            int idx = IDX(tx + i, ty + j);
            bool core = i >= 0 && i <= 1 && j >= 0 && j <= 1;
            g->hq[idx] = to_u(base + (core ? 17.0f : 1.5f));
            g->kind[idx] = (uint8_t)((core ? K_TOWER : K_PLAZA) << 4);
        }
    /* where a ship moors: beside the pier's end */
    float ex = (float)lx + px * 16.0f + qx * 5.0f, ey = (float)ly + py * 16.0f + qy * 5.0f;
    pt->x = prw_wrap(ex * PW_TEXM);
    pt->y = prw_wrap(ey * PW_TEXM);
    pt->yaw = atan2f(py, px);
    pt->lx = prw_wrap(((float)tx + 1.0f) * PW_TEXM);
    pt->ly = prw_wrap(((float)ty + 1.0f) * PW_TEXM);
}

static void stage_ports(gen_t *g)
{
    pw_world_t *w = g->w;
    w->nport = 0;
    uint32_t s = g->seed + 4242;
    int cand_x[PW_PORTS] = { 0 }, cand_y[PW_PORTS] = { 0 };
    for (int p = 0; p < PW_PORTS; p++) {
        float best = -1e9f;
        int bx = 0, by = 0, blx = 0, bly = 0;
        float bdx = 1, bdy = 0;
        for (int i = 0; i < 900; i++) {
            int x = (int)(hash3((uint32_t)i, (uint32_t)p, s) & MASK), y = (int)(hash3((uint32_t)i, (uint32_t)p + 9, s) & MASK);
            if (!is_water(g, x, y)) continue;
            float dep = g->wl - hm(g, x, y);
            if (dep < 2.0f || dep > 9.0f) continue;
            /* far from the other ports */
            float near = 1e9f;
            for (int q = 0; q < p; q++) {
                float d = tdist((float)x, (float)y, (float)cand_x[q], (float)cand_y[q]);
                if (d < near) near = d;
            }
            if (near < 280.0f) continue;
            /* the nearest land, in eight directions */
            for (int dir = 0; dir < 8; dir++) {
                float a = (float)dir * 0.785398f;
                float dx = cosf(a), dy = sinf(a);
                for (int r = 6; r < 30; r++) {
                    int qx = x + (int)roundf(dx * (float)r), qy = y + (int)roundf(dy * (float)r);
                    if (is_water(g, qx, qy)) continue;
                    if ((g->kind[IDX(qx, qy)] >> 4) == K_ICE) break;
                    /* a low coast: the land 10 texels in still low; open water behind */
                    float hin = hm(g, qx + (int)(dx * 10), qy + (int)(dy * 10));
                    bool open = is_water(g, x - (int)(dx * 40), y - (int)(dy * 40));
                    float score = -fabsf(hin - g->wl - 4.0f) - (float)r * 0.2f + (open ? 6.0f : 0.0f) +
                                  hash01((uint32_t)i, 3, s) * 2.0f;
                    if (hin < g->wl + 0.5f || hin > g->wl + 14.0f) score -= 20.0f;
                    if (score > best) {
                        best = score;
                        bx = x;
                        by = y;
                        blx = qx;
                        bly = qy;
                        bdx = dx;
                        bdy = dy;
                    }
                    break;
                }
            }
        }
        if (best < -15.0f) break;
        cand_x[p] = bx;
        cand_y[p] = by;
        stamp_port(g, &w->port[w->nport], blx, bly, bdx, bdy);
        w->nport++;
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
    int drop = (int)(PW_TEXM * sun[2] / horiz * PW_HU + 0.5f);
    if (drop < 1) drop = 1;
    int dir = sun[0] > 0 ? -1 : 1;
    int y0 = part ? N / 2 : 0, y1 = part ? N : N / 2;
    uint16_t wl_u = to_u(g->wl);
    for (int y = y0; y < y1; y++) {
        uint16_t *row = g->hq + ((size_t)y << PW_LG);
        uint8_t *kr = g->kind + ((size_t)y << PW_LG);
        int s = 0;
        for (int lap = 0; lap < 2; lap++) {
            for (int n = 0; n < N; n++) {
                int x = dir < 0 ? N - 1 - n : n;
                int h = row[x] < wl_u ? wl_u : row[x];      /* the water's face takes shadows too */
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
 * Stage 4: colours, and the sea's depth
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

static const uint32_t ROOFS[] = { 0xB8442C, 0xC8663A, 0x8E3A2E, 0x3E5E86, 0xD8A050, 0x6E8E5A };

static rgb_t albedo(gen_t *g, int x, int y, float h, float sl, int k, bool *emit)
{
    uint32_t s = g->seed;
    float n1 = hash01((uint32_t)x, (uint32_t)y, s + 5) - 0.5f;
    float n2 = (float)g->pat[((y & MASK) >> 2 & 255) * 256 + ((x & MASK) >> 2 & 255)] * (1.0f / 160.0f);
    *emit = false;
    float wl = g->wl;
    int wk = g->w->kind;
    switch (k) {
    case K_PALM: return mixc(RGB(0x3E8A2E), RGB(0x6AAA3A), clampf(n1 + 0.5f + n2 * 0.5f, 0, 1));
    case K_TREE:
        if (wk == PW_TORMENTA) return mixc(RGB(0x2C5428), RGB(0x3E6A32), n1 + 0.5f);
        return mixc(RGB(0x2E6B2A), RGB(0x4C8A38), clampf(n1 + 0.5f + n2, 0, 1) * 0.6f);
    case K_PINE:
        /* the north's: snow on their tops */
        if (((uint32_t)(x * 7 + y * 3) & 3) == 0) return RGB(0xE4ECF2);
        return mixc(RGB(0x1C4430), RGB(0x2C5A3A), n1 + 0.5f);
    case K_DEAD: return mixc(RGB(0x2A2622), RGB(0x3E3830), n1 + 0.5f);
    case K_ROOF: {
        uint32_t lot = hash3((uint32_t)(x / 3), (uint32_t)(y / 3), s + 78);
        rgb_t c = RGB(ROOFS[lot % 6]);
        if (wk == PW_HIELO) c = mixc(c, RGB(0xF0F4F8), 0.6f);   /* snow on the roofs */
        return mixc(c, RGB(0x000000), n1 * 0.1f + 0.05f);
    }
    case K_PIER: return mixc(RGB(0x6E4E30), RGB(0x8A6A44), ((x + y) & 1) ? 0.7f : 0.2f);
    case K_PLAZA: return mixc(RGB(0xB8A27C), RGB(0xA8946E), n1 + 0.5f);
    case K_TOWER: return RGB(0xF0EEE6);     /* a column takes its top's colour: plain white */
    case K_LAVA: {
        *emit = true;
        float hot = clampf(0.5f + n2 * 1.4f + n1 * 0.3f, 0, 1);
        return mixc(RGB(0xD8380E), RGB(0xFFC43C), hot);
    }
    case K_ICE: return mixc(RGB(0xD8ECF6), RGB(0xF4FAFF), n2 + 0.5f);
    default: break;
    }
    float beach = wl + 1.8f + n2 * 1.2f;
    switch (wk) {
    case PW_VOLCAN:
        if (h < beach) return mixc(RGB(0x3A3432), RGB(0x4A4440), n1 + 0.5f);
        if (h < wl + 35.0f && sl < 0.45f) return mixc(RGB(0x4E7034), RGB(0x6A8440), n2 + 0.5f);
        {
            rgb_t ash = mixc(RGB(0x3A3432), RGB(0x5A524C), n2 + 0.5f);
            if (sl > 1.0f) ash = mixc(ash, RGB(0x2A2626), 0.5f);
            return mixc(ash, RGB(0x6A3A2A), clampf((h - wl - 160.0f) / 100.0f, 0, 0.35f));
        }
    case PW_NIEBLA:
        if (h < beach) return mixc(RGB(0x55524A), RGB(0x6A665A), n1 + 0.5f);
        if (sl > 0.7f) return mixc(RGB(0x4A4A50), RGB(0x5E5E64), n1 + 0.5f);
        return mixc(RGB(0x34442E), RGB(0x4A5638), clampf(n2 + 0.5f, 0, 1));
    case PW_TORMENTA:
        if (h < beach) return mixc(RGB(0x8A8478), RGB(0x9A9486), n1 + 0.5f);
        if (sl > 0.8f) return mixc(RGB(0x6A6660), RGB(0x7E7A72), n1 + 0.5f);
        return mixc(RGB(0x46703A), RGB(0x5A8444), clampf(n2 + 0.5f, 0, 1));
    case PW_HIELO: {
        float snowline = wl + 12.0f + n2 * 18.0f - (0.7f - clampf(sl, 0, 0.7f)) * 20.0f;
        if (h > snowline && sl < 1.3f) return mixc(RGB(0xE8EEF5), RGB(0xFAFCFF), n1 + 0.5f);
        if (sl > 0.9f) return mixc(RGB(0x55585E), RGB(0x6E7076), n1 + 0.5f);
        if (h < beach) return RGB(0x8A8C88);
        return mixc(RGB(0x6E8656), RGB(0x8A9A6A), clampf(n2 + 0.5f, 0, 1));
    }
    default:
        if (h < beach) return mixc(RGB(0xEEDFB4), RGB(0xF8EED0), n1 + 0.5f);
        if (sl > 0.85f || h > wl + 70.0f) return mixc(RGB(0x8A8070), RGB(0x9E9484), n1 + 0.5f);
        return mixc(RGB(0x58A43C), RGB(0x88C050), clampf(n2 + 0.5f, 0, 1));
    }
}

static void stage_colours(void *arg, int part)
{
    gen_t *g = (gen_t *)arg;
    pw_world_t *w = g->w;
    rgb_t sunc = RGB(w->sun_col);
    rgb_t sky = RGB(w->sky_top), hor = RGB(w->sky_hor);
    rgb_t amb = mixc(sky, hor, 0.5f);
    float ambk = w->kind == PW_TORMENTA ? 0.85f : 0.55f;
    float sunk = w->night ? 0.7f : (w->kind == PW_TORMENTA ? 0.45f : 1.0f);
    uint16_t wl_u = to_u(g->wl);
    int y0 = part ? N / 2 : 0, y1 = part ? N : N / 2;
    for (int y = y0; y < y1; y++) {
        for (int x = 0; x < N; x++) {
            int i = IDX(x, y);
            int hu = g->hq[i];
            int k = g->kind[i] >> 4, shadow = g->kind[i] & 15;
            bool water = hu < wl_u && k != K_ICE && k != K_PIER;
            if (water) {
                /* the depth in 32 steps of a square law, and a noise */
                float d = (float)(wl_u - hu) / PW_HU;
                int dq = (int)(sqrtf(d / 25.0f) * 31.0f + 0.5f);
                if (dq > 31) dq = 31;
                if (dq < 0) dq = 0;
                uint32_t nz = hash3((uint32_t)x, (uint32_t)y, g->seed + 17) & 63u;
                /* a texel in the shadow of the land: its noise's top bit, for a darker sea */
                if (shadow < 8) nz |= 32u;
                else nz &= 31u;
                w->lev[0][TIX(x, y)] = (uint32_t)dq | (nz << 5) | ((uint32_t)wl_u << 16) | PW_WATER;
                continue;
            }
            float h = (float)hu / PW_HU;
            float dx = (hm(g, x + 1, y) - hm(g, x - 1, y)) / (2 * PW_TEXM);
            float dy = (hm(g, x, y + 1) - hm(g, x, y - 1)) / (2 * PW_TEXM);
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
                if (w->night && k == K_ROOF && (hash3((uint32_t)x, (uint32_t)y, g->seed) & 7) == 0) {
                    /* a lit window */
                    r = 1.0f;
                    gg = 0.8f;
                    b = 0.45f;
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

static void make_level(pw_world_t *w, int l)
{
    int n = N >> l, lg = PW_LG - l;
    const uint32_t *src = w->lev[l - 1];
    uint32_t *dst = w->lev[l];
    int slg = lg + 1;
    for (int y = 0; y < n; y++) {
        for (int x = 0; x < n; x++) {
            uint32_t X = (uint32_t)(2 * x), Y = (uint32_t)(2 * y);
            uint32_t t[4] = { src[prw_idx(X, Y, slg)], src[prw_idx(X + 1, Y, slg)], src[prw_idx(X, Y + 1, slg)],
                              src[prw_idx(X + 1, Y + 1, slg)] };
            int r = 0, g = 0, b = 0, hs = 0, hx = 0, wet = 0, dep = 0, dry = 0;
            uint32_t nz = 0;
            for (int i = 0; i < 4; i++) {
                int h = prw_h(t[i]);
                hs += h;
                if (h > hx) hx = h;
                if (t[i] & PW_WATER) {
                    wet++;
                    dep += (int)PW_DEPTH(t[i]);
                    nz = PW_NOISE(t[i]);
                } else {
                    r += (t[i] >> 11) & 31;
                    g += (t[i] >> 5) & 63;
                    b += t[i] & 31;
                    dry++;
                }
            }
            if (wet >= 2) {
                /* water: the sea's level as its height, the mean depth */
                uint32_t wh = 0;
                for (int i = 0; i < 4; i++)
                    if (t[i] & PW_WATER) {
                        wh = (uint32_t)prw_h(t[i]);
                        break;
                    }
                dst[prw_idx((uint32_t)x, (uint32_t)y, lg)] = (uint32_t)(dep / wet) | (nz << 5) | (wh << 16) | PW_WATER;
            } else {
                uint32_t h = (uint32_t)((hs / 4 + hx) / 2);
                dst[prw_idx((uint32_t)x, (uint32_t)y, lg)] =
                    (uint32_t)(((r / dry) << 11) | ((g / dry) << 5) | (b / dry)) | (h << 16);
            }
        }
    }
}

/* --------------------------------------------------------------------------
 * Each world's weather and light
 * -------------------------------------------------------------------------- */

static void set_weather(pw_world_t *w, int kind)
{
    float el, az;
    w->night = false;
    w->stars = false;
    w->rain = false;
    w->lightning = false;
    w->cloud_z = 640.0f;
    switch (kind) {
    case PW_VOLCAN:     /* dusk on the reefs */
        el = 0.15f, az = 3.3f;
        w->sun_col = 0xFFA060;
        w->sky_top = 0x2E3C7A;
        w->sky_hor = 0xF8A060;
        w->fog = 0xD89070;
        w->cloud_lit = 0xFFB27A;
        w->cloud_dark = 0x6E4E6E;
        w->sea_shallow = 0x3A9890;
        w->sea_deep = 0x0E3258;
        w->foam = 0xFFE2CC;
        w->clouds = 0.45f;
        w->fog_near = 300;
        w->fog_far = 1150;
        w->wind = 6.0f;
        w->gust = 0.25f;
        w->wave_amp = 0.55f;
        w->wave_len = 26.0f;
        w->whitecaps = 0.15f;
        w->water = 18.0f;
        break;
    case PW_NIEBLA:     /* moonlight and fog */
        el = 0.21f, az = 2.4f;
        w->night = true;
        w->stars = true;
        w->sun_col = 0xC4D2F0;
        w->sky_top = 0x080E1C;
        w->sky_hor = 0x2C4044;
        w->fog = 0x3A4E4C;
        w->cloud_lit = 0x3A4A52;
        w->cloud_dark = 0x10161C;
        w->sea_shallow = 0x3A625C;
        w->sea_deep = 0x0E2430;
        w->foam = 0xB8C8D0;
        w->clouds = 0.35f;
        w->fog_near = 40;
        w->fog_far = 430;
        w->wind = 3.5f;
        w->gust = 0.2f;
        w->wave_amp = 0.35f;
        w->wave_len = 22.0f;
        w->whitecaps = 0.0f;
        w->water = 16.0f;
        break;
    case PW_TORMENTA:   /* a storm */
        el = 0.7f, az = 1.0f;
        w->sun_col = 0x9AA4AC;
        w->sky_top = 0x30383F;
        w->sky_hor = 0x6C767E;
        w->fog = 0x5E686F;
        w->cloud_lit = 0x5A646C;
        w->cloud_dark = 0x1E2428;
        w->sea_shallow = 0x44706A;
        w->sea_deep = 0x14262E;
        w->foam = 0xE6ECEE;
        w->clouds = 0.97f;
        w->cloud_z = 280.0f;
        w->fog_near = 90;
        w->fog_far = 640;
        w->rain = true;
        w->lightning = true;
        w->wind = 13.0f;
        w->gust = 0.5f;
        w->wave_amp = 2.3f;
        w->wave_len = 46.0f;
        w->whitecaps = 0.75f;
        w->water = 20.0f;
        break;
    case PW_HIELO:      /* the north, a cold morning */
        el = 0.24f, az = 0.35f;
        w->sun_col = 0xFFE2C8;
        w->sky_top = 0x4E84C4;
        w->sky_hor = 0xE4DCD6;
        w->fog = 0xD6DEE6;
        w->cloud_lit = 0xFFF2E6;
        w->cloud_dark = 0x9AA4B6;
        w->sea_shallow = 0x5E96A2;
        w->sea_deep = 0x123856;
        w->foam = 0xF4F8FA;
        w->clouds = 0.40f;
        w->fog_near = 260;
        w->fog_far = 1100;
        w->wind = 9.0f;
        w->gust = 0.35f;
        w->wave_amp = 0.95f;
        w->wave_len = 32.0f;
        w->whitecaps = 0.3f;
        w->water = 20.0f;
        break;
    default:            /* the Caribbean at noon */
        el = 1.0f, az = 0.6f;
        w->sun_col = 0xFFF6E6;
        w->sky_top = 0x2470D4;
        w->sky_hor = 0xBCE0F4;
        w->fog = 0xC8E2F2;
        w->cloud_lit = 0xFFFFFF;
        w->cloud_dark = 0xA8B6C8;
        w->sea_shallow = 0x58E2D2;
        w->sea_deep = 0x0A4C8C;
        w->foam = 0xFFFFFF;
        w->clouds = 0.30f;
        w->fog_near = 350;
        w->fog_far = 1300;
        w->wind = 7.0f;
        w->gust = 0.2f;
        w->wave_amp = 0.45f;
        w->wave_len = 24.0f;
        w->whitecaps = 0.1f;
        w->water = 16.0f;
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

const uint8_t *prw_clouds(void)
{
    return s_cloud;
}

void prw_clouds_free(void)
{
    pr_free(s_cloud);
    s_cloud = NULL;
}

void prw_clouds_make(uint32_t seed, float cover)
{
    int n = 1 << PW_CLOUD_LG;
    if (!s_cloud) s_cloud = (uint8_t *)pr_malloc((size_t)n * n);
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
            float d = (v - (1.0f - cover)) * 3.2f;
            s_cloud[y * n + x] = (uint8_t)(clampf(d, 0, 1) * 255.0f);
        }
    }
}

/* --------------------------------------------------------------------------
 * The whole
 * -------------------------------------------------------------------------- */

static void gen_free(pw_world_t *w)
{
    void **gen[] = { &w->gen_hq, &w->gen_hh, &w->gen_kh, &w->gen_pat, &w->gen_warp, &w->gen_detail };
    for (size_t k = 0; k < sizeof gen / sizeof gen[0]; k++) {
        pr_free(*gen[k]);
        *gen[k] = NULL;
    }
}

static bool gen_take(pw_world_t *w)
{
    if (!w->gen_hq) w->gen_hq = pr_malloc((size_t)N * N * 2);
    if (!w->gen_hh) w->gen_hh = pr_malloc((size_t)NH * NH * 4);
    if (!w->gen_kh) w->gen_kh = pr_malloc((size_t)NH * NH);
    if (!w->gen_warp) w->gen_warp = pr_malloc(sizeof(float) * WG * WG * 2);
    if (!w->gen_pat) w->gen_pat = pr_malloc(256 * 256);
    if (!w->gen_detail) w->gen_detail = pr_malloc(sizeof(float) * 128 * 128);
    if (w->gen_hq && w->gen_hh && w->gen_kh && w->gen_warp && w->gen_pat && w->gen_detail) return true;
    gen_free(w);
    return false;
}

bool prw_alloc(pw_world_t *w)
{
    for (int l = 0; l < PW_LEVELS; l++) {
        if (w->lev[l]) continue;
        size_t n = (size_t)(N >> l) * (size_t)(N >> l) * 4;
        w->lev[l] = (uint32_t *)pr_malloc(n);
        if (!w->lev[l]) {
            prw_free(w);
            return false;
        }
        if (l == 0 && !w->gen_hq) w->gen_hq = pr_malloc((size_t)N * N * 2);
        if (l == 1 && !w->gen_hh) w->gen_hh = pr_malloc((size_t)NH * NH * 4);
    }
    if (!gen_take(w)) {
        prw_free(w);
        return false;
    }
    return true;
}

void prw_free(pw_world_t *w)
{
    for (int l = 0; l < PW_LEVELS; l++) {
        pr_free(w->lev[l]);
        w->lev[l] = NULL;
    }
    gen_free(w);
}

/* A free voyage starts off the first port, its bow to the open sea */
static void find_start(pw_world_t *w)
{
    float x = PW_SIZE * 0.5f, y = PW_SIZE * 0.5f, yaw = 0;
    if (w->nport > 0) {
        const pw_port_t *p = &w->port[0];
        yaw = p->yaw;
        x = p->x + cosf(yaw) * 50.0f;
        y = p->y + sinf(yaw) * 50.0f;
        /* back towards the port until the water is deep enough */
        for (int i = 0; i < 20 && prw_depth(w, prw_wrap(x), prw_wrap(y)) < 4.0f; i++) {
            x += cosf(yaw) * 10.0f;
            y += sinf(yaw) * 10.0f;
        }
    } else {
        /* the deepest of a few spots */
        float best = -1;
        for (int i = 0; i < 64; i++) {
            float a = (float)i * 0.618f * 6.2831f, r = 200.0f + (float)(i % 8) * 60.0f;
            float px = PW_SIZE * 0.5f + cosf(a) * r, py = PW_SIZE * 0.5f + sinf(a) * r;
            float d = prw_depth(w, prw_wrap(px), prw_wrap(py));
            if (d > best) {
                best = d;
                x = px;
                y = py;
                yaw = a;
            }
        }
    }
    w->start[0] = prw_wrap(x);
    w->start[1] = prw_wrap(y);
    w->start_yaw = yaw;
}

bool prw_generate(pw_world_t *w, int kind, uint32_t seed, pw_split_fn split, volatile int *progress)
{
    if (!w->lev[0]) return false;
    gen_t g;
    memset(&g, 0, sizeof g);
    g.w = w;
    g.seed = seed * 2654435761u + 12345u;
    g.progress = progress;
    w->kind = kind % PW_WORLDS;
    w->seed = seed;
    set_weather(w, w->kind);
    g.wl = w->water;
    /* the wind: from the seed, so a world always blows the same way */
    w->wind_dir = (float)(hash3(seed, 1, 2) & 1023) * (6.2831853f / 1024.0f);
    perm_make(g.seed);
    if (!gen_take(w)) return false;
    g.hq = (uint16_t *)w->gen_hq;
    g.kind = (uint8_t *)w->lev[1];          /* 1 MB: level 1 is made last */
    g.hh = (float *)w->gen_hh;
    g.kh = (uint8_t *)w->gen_kh;
    g.pat = (int8_t *)w->gen_pat;
    g.warp = (float *)w->gen_warp;
    g.detail = (float *)w->gen_detail;
    uint32_t tq0 = prr_now_us();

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
        float amp = 50, xo = 300, yo = 0;
        int cell = 256;
        if (w->kind == PW_NIEBLA) amp = 70, cell = 128;
        if (w->kind == PW_VOLCAN) amp = 30;
        for (int y = 0; y < WG; y++)
            for (int x = 0; x < WG; x++) {
                float px = (float)(x * 8), py = (float)(y * 8);
                g.warp[y * WG + x] = amp * fbm(px + xo, py, cell, 3, 0.5f, g.seed + 11);
                g.warp[WG * WG + y * WG + x] = amp * fbm(px, py + yo + 200, cell, 3, 0.5f, g.seed + 12);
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
    uint32_t tq1 = prr_now_us();
    stage_ports(&g);
    stage_trees(&g);
    if (progress) *progress = 55;
    if (!split || !split(stage_shadows, &g)) {
        stage_shadows(&g, 0);
        stage_shadows(&g, 1);
    }
    g.prog0 = 60;
    g.prog1 = 95;
    uint32_t tq2 = prr_now_us();
    if (!split || !split(stage_colours, &g)) {
        stage_colours(&g, 0);
        stage_colours(&g, 1);
    }
    uint32_t tq3 = prr_now_us();
    gen_free(w);
    for (int l = 1; l < PW_LEVELS; l++) make_level(w, l);
    uint32_t tq4 = prr_now_us();
    w->gen_ms[0] = (tq1 - tq0) / 1000;
    w->gen_ms[1] = (tq2 - tq1) / 1000;
    w->gen_ms[2] = (tq3 - tq2) / 1000;
    w->gen_ms[3] = (tq4 - tq3) / 1000;
    int hx = 0;
    for (int i = 0; i < N * N; i++) {
        int h = prw_h(w->lev[0][i]);
        if (h > hx) hx = h;
    }
    w->hmax = (float)hx / PW_HU;
    prw_clouds_make(seed + 3, w->clouds);
    find_start(w);
    if (progress) *progress = 100;
    return true;
}

float prw_height(const pw_world_t *w, float x, float y)
{
    float fx = x / PW_TEXM - 0.5f, fy = y / PW_TEXM - 0.5f;
    int ix = (int)floorf(fx), iy = (int)floorf(fy);
    float ax = fx - (float)ix, ay = fy - (float)iy;
    const uint32_t *m = w->lev[0];
    float a = (float)prw_h(m[TIX(ix, iy)]), b = (float)prw_h(m[TIX(ix + 1, iy)]);
    float c = (float)prw_h(m[TIX(ix, iy + 1)]), d = (float)prw_h(m[TIX(ix + 1, iy + 1)]);
    float ab = a + (b - a) * ax, cd = c + (d - c) * ax;
    return (ab + (cd - ab) * ay) / PW_HU;
}

float prw_depth(const pw_world_t *w, float x, float y)
{
    int ix = (int)floorf(x / PW_TEXM), iy = (int)floorf(y / PW_TEXM);
    uint32_t t = w->lev[0][TIX(ix, iy)];
    if (!(t & PW_WATER)) return 0;
    return PW_DEPTH_M(PW_DEPTH(t));
}
