/*
 * KARTS - the textures and the colours (see kt_tex.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "kt_tex.h"
#include "kt_mem.h"
#include "kt_render.h"
#include "kt_theme.h"

#include <math.h>
#include <string.h>

kt_tex_t  kx_tex[KX_COUNT];
uint16_t *km_ramp, *kx_sky, *kx_sea_tab;
uint8_t  *kx_sea[KX_SEAM];
static uint8_t  *s_texel[KX_COUNT];
static uint16_t *s_tab[KX_COUNT];

/* how much of the bottom shows through the water, by its depth: 0..32 of water */
uint8_t kx_sea_alpha[KX_SEAD];
static const uint8_t WATER[KX_SEAD] = { 20, 15, 11, 12, 13, 15, 17, 19, 21, 23, 25, 27, 28, 29, 31, 32 };
/* dust has no bottom to see */
static const uint8_t DUST[KX_SEAD] = { 6, 14, 21, 26, 29, 31, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32 };

/* --------------------------------------------------------------------------
 * Noise
 * -------------------------------------------------------------------------- */
static inline uint32_t hash2(int x, int y, uint32_t s)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + s * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

static inline float hashf(int x, int y, uint32_t s)
{
    return (float)(hash2(x, y, s) & 0xFFFF) * (1.0f / 65535.0f);
}

float kx_noise(float x, float y, int rep, uint32_t seed)
{
    float fx = floorf(x), fy = floorf(y);
    int ix = (int)fx, iy = (int)fy;
    float tx = x - fx, ty = y - fy;
    tx = tx * tx * (3 - 2 * tx);
    ty = ty * ty * (3 - 2 * ty);
    int ix1 = ix + 1, iy1 = iy + 1;
    if (rep > 0) {
        ix = ((ix % rep) + rep) % rep;
        iy = ((iy % rep) + rep) % rep;
        ix1 = (ix + 1) % rep;
        iy1 = (iy + 1) % rep;
    }
    float a = hashf(ix, iy, seed), b = hashf(ix1, iy, seed);
    float c = hashf(ix, iy1, seed), d = hashf(ix1, iy1, seed);
    a += (b - a) * tx;
    c += (d - c) * tx;
    return a + (c - a) * ty;
}

float kx_fbm(float x, float y, int rep, uint32_t seed, int oct)
{
    float s = 0, a = 0.5f, t = 0;
    for (int i = 0; i < oct; i++) {
        s += a * kx_noise(x, y, rep, seed + (uint32_t)i * 17);
        t += a;
        a *= 0.5f;
        x *= 2;
        y *= 2;
        rep *= 2;
    }
    return s / t;
}

/* --------------------------------------------------------------------------
 * Colours
 * -------------------------------------------------------------------------- */
typedef struct { float r, g, b; } rgb_t;

static rgb_t hex(uint32_t c)
{
    rgb_t o = { (float)((c >> 16) & 255), (float)((c >> 8) & 255), (float)(c & 255) };
    return o;
}

static rgb_t mix(rgb_t a, rgb_t b, float t)
{
    t = kt_clamp(t, 0, 1);
    rgb_t o = { a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t };
    return o;
}

static rgb_t mul(rgb_t a, float k)
{
    rgb_t o = { a.r * k, a.g * k, a.b * k };
    return o;
}

static uint32_t pack(rgb_t c)
{
    int r = (int)kt_clamp(c.r, 0, 255), g = (int)kt_clamp(c.g, 0, 255), b = (int)kt_clamp(c.b, 0, 255);
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static uint16_t to565(rgb_t c)
{
    return ktr_565(pack(c));
}

/* the haze a step of the table stands for */
static float fog_of(int f)
{
    return KT_FOGMAX * (float)f / (KX_FOGS - 1);
}

/* the sun's light and the shade each have their colour */
static rgb_t lit(rgb_t c, float l)
{
    const float *sh = kt_th->sh, *su = kt_th->su;
    rgb_t o = { c.r * (sh[0] + (su[0] - sh[0]) * l), c.g * (sh[1] + (su[1] - sh[1]) * l), c.b * (sh[2] + (su[2] - sh[2]) * l) };
    return o;
}

static void make_rows(uint16_t *t, const rgb_t *pal, int n)
{
    rgb_t hz = hex(kt_th->haze);
    for (int l = 0; l < KX_LIGHTS; l++)
        for (int f = 0; f < KX_FOGS; f++)
            for (int i = 0; i < n; i++)
                *t++ = to565(mix(lit(pal[i], (float)l / (KX_LIGHTS - 1)), hz, fog_of(f)));
}

/* --------------------------------------------------------------------------
 * A painted image to 64 colours of its own, and its small sizes
 * -------------------------------------------------------------------------- */
static int nearest(const rgb_t *pal, rgb_t c)
{
    int best = 0;
    float bd = 1e9f;
    for (int i = 0; i < 64; i++) {
        float r = pal[i].r - c.r, g = pal[i].g - c.g, b = pal[i].b - c.b;
        float d = r * r * 0.7f + g * g + b * b * 0.5f;
        if (d < bd) {
            bd = d;
            best = i;
        }
    }
    return best;
}

/* img: side * side of 0xRRGGBB, used up */
static bool tex_make(int id, uint32_t *img, int wl)
{
    int side = 1 << wl, n = side * side, total = 0;
    kt_tex_t *t = &kx_tex[id];
    t->wl = (uint8_t)wl;
    t->nmip = 0;
    for (int m = 0; m < KX_MIPS && m <= wl - 2; m++) {
        total += n >> (2 * m);
        t->nmip++;
    }
    s_texel[id] = kt_malloc((size_t)total);
    s_tab[id] = kt_malloc(KX_LIGHTS * KX_FOGS * 64 * 2);
    rgb_t *pal = kt_malloc(sizeof(rgb_t) * 64 * 2);
    int16_t *quick = kt_malloc(4096 * 2);
    bool ok = s_texel[id] && s_tab[id] && pal && quick;
    if (ok) {
        /* a few rounds of means over a sample of it */
        rgb_t *sum = pal + 64;
        int cnt[64];
        for (int i = 0; i < 64; i++) pal[i] = hex(img[hash2(i, 7, 3) % (uint32_t)n]);
        int step = n > 4096 ? n / 2048 + 1 : 2;
        for (int k = 0; k < 5; k++) {
            memset(sum, 0, sizeof(rgb_t) * 64);
            memset(cnt, 0, sizeof cnt);
            for (int i = k; i < n; i += step) {
                rgb_t c = hex(img[i]);
                int j = nearest(pal, c);
                sum[j].r += c.r;
                sum[j].g += c.g;
                sum[j].b += c.b;
                cnt[j]++;
            }
            for (int i = 0; i < 64; i++) {
                if (cnt[i]) pal[i] = mul(sum[i], 1.0f / (float)cnt[i]);
                else pal[i] = hex(img[hash2(i, k, 11) % (uint32_t)n]);
            }
        }
        make_rows(s_tab[id], pal, 64);
        for (int i = 0; i < 4096; i++) quick[i] = -1;
        uint8_t *o = s_texel[id];
        for (int m = 0; m < t->nmip; m++) {
            int s = side >> m;
            t->mip[m] = o;
            for (int i = 0; i < s * s; i++) {
                uint32_t c = img[i];
                int q = (int)(((c >> 12) & 0xF00) | ((c >> 8) & 0xF0) | ((c >> 4) & 0xF));
                /* the first size deserves the exact colour; the small ones the quick one */
                if (m == 0) {
                    o[i] = (uint8_t)nearest(pal, hex(c));
                } else {
                    if (quick[q] < 0) quick[q] = (int16_t)nearest(pal, hex(c));
                    o[i] = (uint8_t)quick[q];
                }
            }
            o += s * s;
            for (int y = 0; y < s / 2; y++)
                for (int x = 0; x < s / 2; x++) {
                    uint32_t a = img[y * 2 * s + x * 2], b = img[y * 2 * s + x * 2 + 1];
                    uint32_t c = img[(y * 2 + 1) * s + x * 2], d = img[(y * 2 + 1) * s + x * 2 + 1];
                    uint32_t rb = ((a & 0xFF00FF) + (b & 0xFF00FF) + (c & 0xFF00FF) + (d & 0xFF00FF) + 0x20002) >> 2;
                    uint32_t g = (((a >> 8) & 0xFF) + ((b >> 8) & 0xFF) + ((c >> 8) & 0xFF) + ((d >> 8) & 0xFF) + 2) >> 2;
                    img[y * (s / 2) + x] = (rb & 0xFF00FF) | (g << 8);
                }
        }
        t->tab = s_tab[id];
    }
    kt_free(pal);
    kt_free(quick);
    return ok;
}

/* --------------------------------------------------------------------------
 * The pictures
 * -------------------------------------------------------------------------- */
#define SIDE(wl) (1 << (wl))

/* u goes across the road, v along it: 13 m each */
static void paint_road(uint32_t *o, int s)
{
    rgb_t tar = hex(kt_th->tar[0]), tar2 = hex(kt_th->tar[1]), warm = hex(kt_th->tar[2]);
    rgb_t sand = hex(kt_th->edge), line = hex(kt_th->line);
    for (int y = 0; y < s; y++)
        for (int x = 0; x < s; x++) {
            float u = (x + 0.5f) / s, v = (y + 0.5f) / s;
            float n = kx_fbm(u * 6, v * 6, 6, 1, 4), g = hashf(x, y, 5), g2 = kx_noise(u * 64, v * 64, 64, 6);
            rgb_t c = mix(tar, tar2, kt_smooth(0.35f, 0.7f, n));
            c = mix(c, warm, 0.5f * kt_smooth(0.5f, 0.75f, kx_fbm(u * 4, v * 4, 4, 9, 3)));
            c = mul(c, 0.93f + 0.10f * g2 + 0.07f * g);
            /* where the wheels go, darker and smoother */
            float w = fabsf(fabsf(u - 0.5f) - 0.2f);
            c = mul(c, 1.0f - 0.10f * (1 - kt_smooth(0.02f, 0.10f, w)));
            /* seams of the slabs, thin */
            float jv = fabsf(v - 0.5f);
            if (jv < 0.006f) c = mul(c, 0.80f);
            /* worn paint: the line of the middle, broken, and one at each side */
            float wear = kx_noise(u * 48, v * 48, 48, 21) * 0.6f + g * 0.4f;
            float e = fabsf(u - 0.5f);
            float dv = v * 2 - floorf(v * 2);
            bool mid = e < 0.013f && dv > 0.22f && dv < 0.72f;
            bool side = e > 0.434f && e < 0.452f;
            if ((mid || side) && wear > 0.24f) c = mix(c, line, 0.55f + 0.4f * wear);
            /* the ground gets in from the sides */
            float in = kt_smooth(0.455f, 0.5f, e + (kx_fbm(u * 8, v * 8, 8, 33, 3) - 0.5f) * 0.075f);
            float sp = kt_smooth(0.66f, 0.80f, kx_fbm(u * 7 + 3, v * 7, 7, 40, 4)) * 0.50f;
            c = mix(c, mul(sand, 0.90f + 0.14f * g2), in > sp ? in : sp);
            o[y * s + x] = pack(c);
        }
}

static void paint_kerb(uint32_t *o, int s)
{
    rgb_t a = hex(kt_th->kerb[0]), b = hex(kt_th->kerb[1]);
    for (int y = 0; y < s; y++)
        for (int x = 0; x < s; x++) {
            float u = (x + 0.5f) / s, v = (y + 0.5f) / s;
            float g = kx_noise(u * 16, v * 16, 16, 3) * 0.6f + hashf(x, y, 8) * 0.4f;
            rgb_t c = v < 0.5f ? a : b;
            c = mul(c, 0.88f + 0.16f * g);
            float j = v < 0.5f ? v : v - 0.5f;
            if (j < 0.03f || j > 0.47f) c = mul(c, 0.72f);
            if (u < 0.08f || u > 0.92f) c = mul(c, 0.85f);
            if (g > 0.80f) c = mix(c, hex(0xCBB48A), 0.4f);
            o[y * s + x] = pack(c);
        }
}

/* planks across (along u), eight in a repeat of v */
static void paint_wood(uint32_t *o, int s)
{
    const uint32_t *tone = kt_th->wood;
    for (int y = 0; y < s; y++)
        for (int x = 0; x < s; x++) {
            float u = (x + 0.5f) / s, v = (y + 0.5f) / s;
            int p = (int)(v * 8);
            float f = v * 8 - (float)p;
            rgb_t c = hex(tone[hash2(p, 2, 9) & 3]);
            float grain = kx_fbm(u * 4, v * 64, 64, 77, 2);
            float gr2 = kx_noise(u * 4 + (float)p * 1.7f, f * 5, 0, 50);
            c = mul(c, 0.78f + 0.22f * grain + 0.16f * gr2);
            if (f < 0.09f) c = mul(c, 0.45f);
            else if (f < 0.17f) c = mul(c, 1.14f);
            else if (f > 0.93f) c = mul(c, 0.72f);
            float nx = fabsf(u - 0.1f), nx2 = fabsf(u - 0.9f);
            if ((nx < 0.012f || nx2 < 0.012f) && fabsf(f - 0.5f) < 0.11f) c = hex(0x4A3A32);
            o[y * s + x] = pack(c);
        }
}

static void paint_rock(uint32_t *o, int s)
{
    rgb_t a = hex(kt_th->stone[0]), b = hex(kt_th->stone[1]), d = hex(kt_th->stone[2]);
    for (int y = 0; y < s; y++)
        for (int x = 0; x < s; x++) {
            float u = (x + 0.5f) / s, v = (y + 0.5f) / s;
            float wob = kx_fbm(u * 4, v * 4, 4, 60, 3);
            float st = kx_noise(u * 2, v * 12 + wob * 3, 12, 61);
            float n = kx_fbm(u * 8, v * 8, 8, 62, 4);
            rgb_t c = mix(b, a, kt_smooth(0.2f, 0.7f, st * 0.6f + n * 0.5f));
            c = mix(c, d, kt_smooth(0.62f, 0.85f, n) * 0.8f);
            float cr = fabsf(kx_fbm(u * 5, v * 5, 5, 63, 3) - 0.5f);
            c = mul(c, 0.68f + 0.32f * kt_smooth(0.0f, 0.045f, cr));
            o[y * s + x] = pack(mul(c, 0.94f + 0.1f * hashf(x, y, 64)));
        }
}

/* corrugated iron: sheets of two colours, waves, and rust running down */
static void paint_sheet(uint32_t *o, int s)
{
    for (int y = 0; y < s; y++)
        for (int x = 0; x < s; x++) {
            float u = (x + 0.5f) / s, v = (y + 0.5f) / s;
            rgb_t c = hex(kt_th->wall[(int)(u * 2) ^ (int)(v * 2)]);
            c = mul(c, 0.86f + 0.20f * ktr_sin(u * 6.2831853f * 16));
            float rust = kx_fbm(u * 8, v * 3, 0, 74, 4);
            c = mix(c, hex(0x7C4630), 0.75f * kt_smooth(0.52f, 0.70f, rust));
            float e = v * 2 - floorf(v * 2), e2 = u * 2 - floorf(u * 2);
            if (e < 0.05f || e2 < 0.03f) c = mul(c, 0.55f);
            o[y * s + x] = pack(mul(c, 0.94f + 0.10f * hashf(x, y, 75)));
        }
}

/* blocks */
static void paint_wall(uint32_t *o, int s)
{
    if (kt_th->sheet) {
        paint_sheet(o, s);
        return;
    }
    for (int y = 0; y < s; y++)
        for (int x = 0; x < s; x++) {
            float u = (x + 0.5f) / s, v = (y + 0.5f) / s;
            int row = (int)(v * 6);
            float fv = v * 6 - (float)row, uu = u * 4 + ((row & 1) ? 0.5f : 0);
            int col = (int)uu;
            float fu = uu - (float)col;
            rgb_t c = mix(hex(kt_th->wall[0]), hex(kt_th->wall[1]), hashf(col & 3, row, 71));
            c = mul(c, 0.86f + 0.24f * kx_fbm(u * 8, v * 8, 8, 72, 3));
            float e = fu < 1 - fu ? fu : 1 - fu, e2 = fv < 1 - fv ? fv : 1 - fv;
            e *= 1.4f;
            if (e2 < e) e = e2;
            if (e < 0.06f) c = mul(c, 0.62f);
            else if (fv < 0.16f) c = mul(c, 1.08f);
            o[y * s + x] = pack(c);
        }
}

static void paint_check(uint32_t *o, int s)
{
    for (int y = 0; y < s; y++)
        for (int x = 0; x < s; x++) {
            bool w = ((x * 4 / s) + (y * 4 / s)) & 1;
            rgb_t c = w ? hex(0xFBF4E4) : hex(0x2C2A38);
            o[y * s + x] = pack(mul(c, 0.92f + 0.1f * hashf(x, y, 81)));
        }
}

/* a board with an arrow head pointing to +u */
static void paint_arrow(uint32_t *o, int s)
{
    for (int y = 0; y < s; y++)
        for (int x = 0; x < s; x++) {
            float u = (x + 0.5f) / s, v = fabsf((y + 0.5f) / s - 0.5f);
            float k = u + v * 0.9f;
            rgb_t c = hex(kt_th->board[0]);
            if (k > 0.42f && k < 0.78f && v < 0.40f) c = hex(kt_th->board[1]);
            if (u < 0.04f || u > 0.96f || v > 0.46f) c = hex(0xF6E7C8);
            o[y * s + x] = pack(mul(c, 0.93f + 0.09f * kx_noise(u * 16, v * 16, 16, 90)));
        }
}

static void paint_cloth(uint32_t *o, int s)
{
    for (int y = 0; y < s; y++)
        for (int x = 0; x < s; x++) {
            float u = (x + 0.5f) / s, v = (y + 0.5f) / s;
            rgb_t c = ((int)(u * 4) & 1) ? hex(kt_th->cloth[0]) : hex(kt_th->cloth[1]);
            o[y * s + x] = pack(mul(c, 0.88f + 0.12f * ktr_sin(v * 6.2831853f) + 0.05f * hashf(x, y, 95)));
        }
}

/* the strip that pushes: waves of light going forward (+v) */
static void paint_pad(uint32_t *o, int s)
{
    for (int y = 0; y < s; y++)
        for (int x = 0; x < s; x++) {
            float u = fabsf((x + 0.5f) / s - 0.5f), v = (y + 0.5f) / s;
            float k = v + u * 0.8f;
            k -= floorf(k * 2) * 0.5f;
            rgb_t c = mix(hex(0x0E5E78), hex(0x8CFFF0), kt_smooth(0.0f, 0.24f, 0.25f - fabsf(k - 0.25f)));
            if (u > 0.45f) c = hex(0xF5FFFB);
            o[y * s + x] = pack(c);
        }
}

static bool make_ground(void)
{
    enum { WL = 7, S = 128 };
    kt_tex_t *t = &kx_tex[KX_GROUND];
    int total = 0;
    t->wl = WL;
    t->nmip = 0;
    for (int m = 0; m < KX_MIPS; m++, t->nmip++) total += (S * S) >> (2 * m);
    s_texel[KX_GROUND] = kt_malloc((size_t)total);
    s_tab[KX_GROUND] = kt_malloc(8 * KX_LIGHTS * KX_FOGS * 64 * 2);
    if (!s_texel[KX_GROUND] || !s_tab[KX_GROUND]) return false;
    uint8_t *o = s_texel[KX_GROUND];
    t->mip[0] = o;
    for (int y = 0; y < S; y++)
        for (int x = 0; x < S; x++) {
            float u = (x + 0.5f) / S, v = (y + 0.5f) / S;
            float g = 0.55f * kx_fbm(u * 8, v * 8, 8, 101, 4) + 0.28f * kx_noise(u * 40, v * 40, 40, 102) + 0.17f * hashf(x, y, 103);
            o[y * S + x] = (uint8_t)kt_clamp((g - 0.2f) / 0.6f * 63, 0, 63);
        }
    for (int m = 1; m < t->nmip; m++) {
        const uint8_t *a = o;
        int s = S >> (m - 1);
        o += s * s;
        t->mip[m] = o;
        for (int y = 0; y < s / 2; y++)
            for (int x = 0; x < s / 2; x++)
                o[y * (s / 2) + x] = (uint8_t)((a[y * 2 * s + x * 2] + a[y * 2 * s + x * 2 + 1] + a[(y * 2 + 1) * s + x * 2] +
                                                a[(y * 2 + 1) * s + x * 2 + 1] + 2) >> 2);
    }
    rgb_t pal[64];
    for (int b = 0; b < 8; b++) {
        for (int i = 0; i < 64; i++) {
            float g = (float)i / 63;
            rgb_t sand = mix(hex(kt_th->sand[0]), hex(kt_th->sand[1]), kt_smooth(0.1f, 0.85f, g));
            rgb_t grass = mix(hex(kt_th->grass[0]), hex(kt_th->grass[1]), kt_smooth(0.12f, 0.88f, g));
            rgb_t rock = mix(hex(kt_th->rock[0]), hex(kt_th->rock[1]), kt_smooth(0.1f, 0.9f, g));
            if (b <= 4) {
                float w = b == 0 ? 0 : b == 4 ? 1 : kt_smooth(0.25f, 0.75f, (float)b / 4 + (0.5f - g) * 1.1f);
                pal[i] = mix(sand, grass, w);
            } else {
                float w = b == 7 ? 1 : kt_smooth(0.25f, 0.75f, (float)(b - 4) / 3 + (0.5f - g) * 1.1f);
                pal[i] = mix(grass, rock, w);
            }
        }
        make_rows(s_tab[KX_GROUND] + b * KX_LIGHTS * KX_FOGS * 64, pal, 64);
    }
    t->tab = s_tab[KX_GROUND];
    return true;
}

/* --------------------------------------------------------------------------
 * The meshes' ramps
 * -------------------------------------------------------------------------- */
#define GLOSS 1
#define GLOW  2
#define THIN  4                         /* the light goes through: a leaf, a sail */
static const struct { uint32_t c; uint8_t f; } MAT[KM_COUNT] = {
    [KM_BLACK] = { 0x2A2830, 0 },       [KM_DARK] = { 0x3E4250, GLOSS },    [KM_GREY] = { 0x8E94A2, 0 },
    [KM_STEEL] = { 0xB9C2CE, GLOSS },   [KM_WHITE] = { 0xF7F5F0, GLOSS },   [KM_CREAM] = { 0xF9E8C4, 0 },
    [KM_RED] = { 0xF0352F, GLOSS },     [KM_CORAL] = { 0xFF6B52, GLOSS },   [KM_ORANGE] = { 0xFF9420, GLOSS },
    [KM_YELLOW] = { 0xFFD52E, GLOSS },  [KM_GOLD] = { 0xF2B632, GLOSS },    [KM_LIME] = { 0xA6E22E, GLOSS },
    [KM_GREEN] = { 0x35B04A, GLOSS },   [KM_TEAL] = { 0x14A79B, GLOSS },    [KM_CYAN] = { 0x35D3EE, GLOSS },
    [KM_SKY] = { 0x5FB4FF, GLOSS },     [KM_BLUE] = { 0x2C68E8, GLOSS },    [KM_NAVY] = { 0x28386E, GLOSS },
    [KM_PURPLE] = { 0x8B49DE, GLOSS },  [KM_PINK] = { 0xFF7DB4, GLOSS },    [KM_BROWN] = { 0x7A4A2C, 0 },
    [KM_TAN] = { 0xD6A874, 0 },         [KM_SKIN] = { 0xF4BE96, 0 },
    [KM_FUR] = { 0x35323E, 0 },         [KM_FUR2] = { 0x57525F, 0 },
    [KM_AMBER] = { 0xFFB02A, GLOSS },   [KM_PUPIL] = { 0x141218, GLOSS },   [KM_ROSE] = { 0xF59AAE, 0 },
    [KM_GECKO] = { 0xF4C04A, 0 },       [KM_GECKO2] = { 0xFBEFD2, 0 },      [KM_SPOT] = { 0x4A2F1A, 0 },
    [KM_MARTIAN] = { 0x62D44A, 0 },     [KM_SUIT] = { 0xC9D0DC, GLOSS },    [KM_GLASS] = { 0xBFEFFF, GLOSS },
    [KM_GLOW] = { 0x7CF6FF, GLOW },     [KM_GLOWRED] = { 0xFF5A3C, GLOW },  [KM_GLOWLIME] = { 0xDCFF70, GLOW },
    [KM_TRUNK] = { 0xB58A5E, 0 },       [KM_FROND] = { 0x4DB23E, THIN },       [KM_FROND2] = { 0x8CD04A, THIN },
    [KM_COCO] = { 0x6E4A2C, 0 },        [KM_WOOD] = { 0xB07A48, 0 },        [KM_WOOD2] = { 0x8A5C36, 0 },
    [KM_STONE] = { 0xC6A585, 0 },       [KM_LEAF] = { 0x3E9A3C, 0 },        [KM_SAIL] = { 0xFFF3DC, THIN },
    [KM_FLAGBLK] = { 0x2B2A3A, 0 },     [KM_YARN] = { 0xFF5E9C, 0 },        [KM_YARN2] = { 0xD93A7E, 0 },
    [KM_CAPA] = { 0xFF8A2A, GLOSS },    [KM_CAPB] = { 0xF4FBFF, GLOSS },    [KM_TYRE] = { 0x34343C, 0 },
    [KM_SEAT] = { 0x4C3A34, 0 },        [KM_CHROME] = { 0xDCE6EE, GLOSS },  [KM_VISOR] = { 0x1C2A44, GLOSS },
};

static bool make_ramps(void)
{
    km_ramp = kt_malloc(KX_FOGS * KM_COUNT * KM_LIGHTS * 2);
    if (!km_ramp) return false;
    rgb_t hz = hex(kt_th->haze), white = hex(0xFFFFFF);
    uint16_t *o = km_ramp;
    for (int f = 0; f < KX_FOGS; f++)
        for (int m = 0; m < KM_COUNT; m++)
            for (int l = 0; l < KM_LIGHTS; l++) {
                rgb_t c = hex(m == KM_STONE ? kt_th->m_stone : m == KM_LEAF ? kt_th->m_leaf : m == KM_FROND ? kt_th->m_frond : m == KM_FROND2 ? kt_th->m_frond2 : MAT[m].c);
                float k = (float)l / 24;                /* the top quarter is the shine */
                if ((MAT[m].f & THIN) && k < 1) k = 0.42f + 0.58f * k;
                if (MAT[m].f & GLOW) {
                    c = mix(c, white, 0.35f * (float)l / 31);
                } else {
                    c = lit(c, k > 1 ? 1 : k);
                    if (k > 1) c = mix(c, white, (k - 1) * ((MAT[m].f & GLOSS) ? 2.6f : 0.35f));
                }
                *o++ = to565(mix(c, hz, fog_of(f)));
            }
    return true;
}

/* --------------------------------------------------------------------------
 * The sky and the sea
 * -------------------------------------------------------------------------- */
static bool make_sky(void)
{
    kx_sky = kt_malloc(KX_SKYW * KX_SKYH * 2);
    if (!kx_sky) return false;
    static const uint8_t bay[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
    rgb_t low = hex(kt_th->haze), midc = hex(kt_th->mid), top = hex(kt_th->top);
    /* row 0 is the horizon */
    for (int y = 0; y < KX_SKYH; y++) {
        float e = (float)y / (KX_SKYH - 1);
        rgb_t base = e < 0.35f ? mix(low, midc, kt_smooth(0, 0.35f, e)) : mix(midc, top, kt_smooth(0.30f, 1.0f, e));
        for (int x = 0; x < KX_SKYW; x++) {
            float u = (float)x / KX_SKYW;
            /* heaps of cloud with a flat foot, a few rows of them */
            float cl = 0, sh = 0;
            for (int k = 0; k < 2; k++) {
                float foot = k ? 0.50f : 0.16f, hi = k ? 0.34f : 0.26f;
                float n = kx_fbm(u * (k ? 14 : 24), e * (k ? 14 : 26), k ? 14 : 24, 200u + (uint32_t)k, 4);
                float where = kx_noise(u * (k ? 7 : 9), 0.5f, k ? 7 : 9, 210u + (uint32_t)k);
                float hgt = foot + hi * kt_smooth(0.45f, 0.95f, where) * (0.45f + 0.8f * n);
                float in = kt_smooth(foot - 0.015f, foot + 0.02f, e) * kt_smooth(0.0f, 0.05f, hgt - e) *
                           kt_smooth(0.48f, 0.60f, where);
                if (in > cl) {
                    cl = in;
                    sh = kt_clamp((e - foot) / (hgt - foot + 0.01f) * 0.8f + (n - 0.5f) * 0.9f, 0, 1);
                }
            }
            rgb_t c = base;
            /* stars, where it is dark; the moons; then the clouds before them */
            if (kt_th->stars > 0 && e > 0.12f) {
                uint32_t h = hash2(x, y, 240);
                if ((h & 1023) < 5) c = mix(c, hex(0xFFFFFF), kt_th->stars * (0.35f + 0.65f * (float)((h >> 12) & 255) / 255) * kt_smooth(0.12f, 0.45f, e));
            }
            for (int k = 0; k < 2; k++) {
                const kt_body_t *q = &kt_th->body[k];
                if (q->r <= 0) continue;
                float du = u - q->u;
                du -= floorf(du + 0.5f);
                float bx = du * 6.2831853f / q->r, by = (e - q->e) * KX_SKYTAN / q->r, d = sqrtf(bx * bx + by * by);
                if (d > 1.05f) {
                    c = mix(c, hex(q->lit), 0.30f * kt_smooth(2.6f, 1.0f, d));
                    continue;
                }
                /* the round of the shade, moved to a side, and some seas on it */
                float sx = bx + (1 - q->shade) * 2, day = q->shade > 0 ? kt_smooth(0.75f, 1.05f, sqrtf(sx * sx + by * by)) : 1;
                float sea = q->shade > 0 ? kt_smooth(0.50f, 0.62f, kx_fbm(bx * 2.2f + 9, by * 2.2f + 9, 0, 250u + (uint32_t)k, 3)) * 0.30f : 0;
                rgb_t bc = mix(hex(q->lit), hex(q->dark), (1 - day) * (q->shade > 0 ? 0.9f : 0) + sea * day);
                c = mix(c, bc, kt_smooth(1.05f, 0.95f, d));
            }
            c = mix(c, mix(hex(kt_th->cloud_lo), hex(kt_th->cloud_hi), sh), cl * kt_th->cloud);
            /* what is far away, with the air's colour */
            float is = kx_noise(u * 18, 0.3f, 18, 230), isl = kt_th->isle_h * kt_smooth(kt_th->isle_min, 0.95f, is) * (0.7f + 0.6f * kx_noise(u * 90, 0.1f, 90, 231));
            if (e < isl) c = mix(hex(kt_th->isle), low, 0.30f + 0.3f * (1 - e / (isl + 0.001f)));
            float d = ((float)bay[y & 3][x & 3] / 16 - 0.47f) * 7;
            c.r += d;
            c.g += d * 0.5f;
            c.b += d;
            kx_sky[y * KX_SKYW + x] = to565(c);
        }
    }
    return true;
}

static bool make_sea(void)
{
    uint8_t *sea = kt_malloc(KX_SEAW * KX_SEAW * 4 / 3 + 16);
    kx_sea[0] = sea;
    kx_sea_tab = kt_malloc(KX_FOGS * KX_SEAD * 64 * 2);
    if (!sea || !kx_sea_tab) return false;
    for (int y = 0; y < KX_SEAW; y++)
        for (int x = 0; x < KX_SEAW; x++) {
            float u = (float)x / KX_SEAW, v = (float)y / KX_SEAW;
            float wx = kx_noise(u * 4, v * 4, 4, 300) * 0.9f, wy = kx_noise(u * 4, v * 4, 4, 301) * 0.9f;
            float r = 1 - fabsf(2 * kx_noise(u * 8 + wx, v * 8 + wy, 8, 302) - 1);
            float r2 = 1 - fabsf(2 * kx_noise(u * 16 + wy, v * 16 + wx, 16, 303) - 1);
            float h = 0.62f * r * r * r + 0.38f * r2 * r2;
            sea[y * KX_SEAW + x] = (uint8_t)kt_clamp(h * 32, 0, 31);
        }
    for (int m = 1; m < KX_SEAM; m++) {
        const uint8_t *a = kx_sea[m - 1];
        int s = KX_SEAW >> (m - 1);
        uint8_t *b = kx_sea[m] = kx_sea[m - 1] + s * s;
        for (int y = 0; y < s / 2; y++)
            for (int x = 0; x < s / 2; x++)
                b[y * (s / 2) + x] = (uint8_t)((a[y * 2 * s + x * 2] + a[y * 2 * s + x * 2 + 1] + a[(y * 2 + 1) * s + x * 2] +
                                                a[(y * 2 + 1) * s + x * 2 + 1] + 2) >> 2);
    }
    memcpy(kx_sea_alpha, kt_th->dry ? DUST : WATER, sizeof kx_sea_alpha);
    ktr_sea_speed = kt_th->sea_speed;
    rgb_t hz = hex(kt_th->haze);
    uint16_t *o = kx_sea_tab;
    for (int f = 0; f < KX_FOGS; f++)
        for (int d = 0; d < KX_SEAD; d++)
            for (int w = 0; w < 64; w++) {
                float t = (float)d / (KX_SEAD - 1), k = (float)w / 62;
                rgb_t c = t < 0.4f ? mix(hex(kt_th->sea[0]), hex(kt_th->sea[1]), t / 0.4f) : mix(hex(kt_th->sea[1]), hex(kt_th->sea[2]), (t - 0.4f) / 0.6f);
                c = mul(c, 0.90f + 0.22f * k);
                c = mix(c, hex(kt_th->foam), kt_smooth(0.62f, 0.90f, k) * (kt_th->dry ? 0.45f : 0.8f));
                if (d <= 1 && !kt_th->dry) c = mix(c, hex(kt_th->foam), d == 0 ? 0.95f : 0.35f + 0.6f * kt_smooth(0.25f, 0.5f, k));
                *o++ = to565(mix(c, hz, fog_of(f)));
            }
    return true;
}

bool kx_init(void)
{
    static const struct { uint8_t id, wl; void (*fn)(uint32_t *, int); } P[] = {
        { KX_ROAD, 8, paint_road },   { KX_KERB, 6, paint_kerb },   { KX_WOOD, 7, paint_wood },
        { KX_ROCK, 7, paint_rock },   { KX_WALL, 7, paint_wall },   { KX_CHECK, 5, paint_check },
        { KX_ARROW, 6, paint_arrow }, { KX_CLOTH, 5, paint_cloth }, { KX_PAD, 6, paint_pad },
    };
    uint32_t *img = kt_malloc(256 * 256 * 4);
    bool ok = img != NULL;
    for (unsigned i = 0; ok && i < sizeof P / sizeof P[0]; i++) {
        P[i].fn(img, SIDE(P[i].wl));
        ok = tex_make(P[i].id, img, P[i].wl);
    }
    kt_free(img);
    ok = ok && make_ground() && make_ramps() && make_sky() && make_sea();
    if (!ok) kx_free();
    return ok;
}

void kx_free(void)
{
    for (int i = 0; i < KX_COUNT; i++) {
        kt_free(s_texel[i]);
        kt_free(s_tab[i]);
        s_texel[i] = NULL;
        s_tab[i] = NULL;
    }
    kt_free(km_ramp);
    kt_free(kx_sky);
    kt_free(kx_sea[0]);
    kt_free(kx_sea_tab);
    km_ramp = kx_sky = kx_sea_tab = NULL;
    memset(kx_sea, 0, sizeof kx_sea);
}
