/*
 * GOLFITO - painting a hole once, before it is played (see gt_bake.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

#include "gt_bake.h"
#include "gt_mem.h"
#include "gt_props.h"
#include "gt_scene.h"

#include <math.h>
#include <string.h>

#define PI_F 3.14159265f

/* the light, from the upper left and above */
#define LX (-0.45f)
#define LY (-0.60f)
#define LZ (0.66f)

#define SW 64                   /* stripe width */
#define ML 44                   /* left margin a stripe reads for its shadows */
#define WALL_T 10.0f            /* a wall's thickness, units */

enum { F_FLOOR = 1, F_WALL = 2, F_WATER = 4, F_EMIT = 8, F_BG = 16, F_GLOSS = 32 };

/* ---- noise ------------------------------------------------------------------------------------------- */

static uint8_t *s_noise;

uint32_t gt_hash(uint32_t a)
{
    a ^= a >> 16;
    a *= 0x7FEB352Du;
    a ^= a >> 15;
    a *= 0x846CA68Bu;
    a ^= a >> 16;
    return a;
}

static inline uint32_t h2(int x, int y)
{
    return gt_hash((uint32_t)x * 0x8DA6B343u ^ (uint32_t)y * 0xD8163841u);
}

void gt_noise_init(void)
{
    if (s_noise) return;
    s_noise = (uint8_t *)GT_MALLOC(256 * 256);
    if (!s_noise) return;
    static float acc[256];
    for (int y = 0; y < 256; y++) {
        for (int x = 0; x < 256; x++) acc[x] = 0;
        float amp = 0.5f, tot = 0;
        for (int per = 64; per >= 8; per >>= 1) {
            int n = 256 / per;
            int gy = y / per;
            float ty = (float)(y % per) / (float)per;
            ty = ty * ty * (3 - 2 * ty);
            for (int x = 0; x < 256; x++) {
                int gx = x / per;
                float tx = (float)(x % per) / (float)per;
                tx = tx * tx * (3 - 2 * tx);
                float a = (float)(h2(gx % n, gy % n) & 1023) / 1023.0f;
                float b = (float)(h2((gx + 1) % n, gy % n) & 1023) / 1023.0f;
                float c = (float)(h2(gx % n, (gy + 1) % n) & 1023) / 1023.0f;
                float d = (float)(h2((gx + 1) % n, (gy + 1) % n) & 1023) / 1023.0f;
                float v = (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * ty;
                acc[x] += v * amp;
            }
            tot += amp;
            amp *= 0.55f;
        }
        for (int x = 0; x < 256; x++) {
            float v = (acc[x] / tot - 0.5f) * 1.9f + 0.5f;
            s_noise[y * 256 + x] = (uint8_t)(v < 0 ? 0 : (v > 1 ? 255 : v * 255.0f));
        }
    }
}

float gt_noise(float x, float y)
{
    if (!s_noise) return 0.5f;
    int ix = (int)floorf(x), iy = (int)floorf(y);
    float tx = x - (float)ix, ty = y - (float)iy;
    int x0 = ix & 255, y0 = iy & 255, x1 = (ix + 1) & 255, y1 = (iy + 1) & 255;
    float a = s_noise[y0 * 256 + x0], b = s_noise[y0 * 256 + x1];
    float c = s_noise[y1 * 256 + x0], d = s_noise[y1 * 256 + x1];
    float u = a + (b - a) * tx, w = c + (d - c) * tx;
    return (u + (w - u) * ty) * (1.0f / 255.0f);
}

static inline float hashf(int x, int y)
{
    return (float)(h2(x, y) & 0xFFFF) * (1.0f / 65535.0f);
}

/* ---- the view ----------------------------------------------------------------------------------------- */

void gt_view_make(gt_view_t *v, const gt_hole_t *h, int rot, float s, int sw, int sh)
{
    memset(v, 0, sizeof *v);
    v->rot = rot;
    v->s = s;
    v->L = h->l;
    if (!rot) {
        v->vw = sw;
        v->ox = ((float)sw - h->w * s) * 0.5f;
        int top = 170, bot = 150;
        int need = (int)(h->l * s) + top + bot;
        v->vh = need > sh ? need : sh;
        v->oy = (float)top + (float)(v->vh - need) * 0.5f;
    } else {
        v->vh = sh;
        v->oy = ((float)sh - h->w * s) * 0.5f + 22.0f * s;
        int left = 170, right = 200;
        int need = (int)(h->l * s) + left + right;
        v->vw = need > sw ? need : sw;
        v->ox = (float)left + (float)(v->vw - need) * 0.5f;
    }
}

void gt_view_thumb(gt_view_t *v, const gt_hole_t *h, int w, int hh)
{
    memset(v, 0, sizeof *v);
    v->rot = 1;
    float s1 = (float)w / (h->l + 120.0f), s2 = (float)hh / (h->w + 90.0f);
    v->s = s1 < s2 ? s1 : s2;
    v->L = h->l;
    v->vw = w;
    v->vh = hh;
    v->ox = ((float)w - h->l * v->s) * 0.5f;
    v->oy = ((float)hh - h->w * v->s) * 0.5f + 8.0f * v->s;
}

/* ---- the terrain -------------------------------------------------------------------------------------- */

typedef struct {
    const gt_world_t *w;
    const gt_hole_t *h;
    const gt_theme_t *th;
    const gt_view_t *v;
    gt_surf_t *img;
    int zone[GT_MAX_SHAPES];
    int nzone;
    float hmax_px;
    /* each part's stripe buffers */
    int16_t *H[2];
    uint32_t *A[2];
    uint8_t *F[2];
    int stride;
} bk_t;

static inline float clampf(float v, float a, float b)
{
    return v < a ? a : (v > b ? b : v);
}

static inline uint32_t tint(uint32_t c, float k)
{
    return gt_scale_rgb(c, (int)(k * 256.0f));
}

static const uint32_t SPRINKLE[5] = { 0xFFE14D, 0x6FD3FF, 0x8F5BFF, 0x5CE07A, 0xFFFFFF };

/* the ground around the course */
static void ground(const bk_t *b, float cx, float cy, float sd, float *hz, uint32_t *col, uint8_t *fl)
{
    const gt_theme_t *t = b->th;
    float n = gt_noise(cx * 0.11f, cy * 0.11f);
    float n2 = gt_noise(cx * 0.37f + 91, cy * 0.37f + 17);
    *hz = t->bg_h;
    *fl = F_BG;
    switch (b->h->theme) {
    case GT_TH_BEACH: {
        float shore = -70.0f + 16.0f * sinf(cx * 0.021f + 1.3f) + (n - 0.5f) * 40.0f;
        if (cy < shore) {
            float d = shore - cy;
            float k = clampf(d / 160.0f, 0, 1);
            uint32_t c = gt_lerp_rgb(0x4FD9EA, t->bg[3], (int)(k * 255));
            if (d < 7 + n2 * 6) c = gt_lerp_rgb(c, 0xFFFFFF, 200);
            else c = gt_lerp_rgb(c, 0x9FF4FF, (int)(clampf(0.5f - fabsf(n2 - 0.5f) * 6.0f, 0, 1) * 70));
            *col = c;
            *hz = t->bg_h - 7;
            *fl = F_BG | F_WATER;
            return;
        }
        float wet = clampf(1.0f - (cy - shore) / 40.0f, 0, 1);
        float rip = sinf(cy * 0.33f + n * 9.0f) * 0.5f + 0.5f;
        uint32_t c = gt_lerp_rgb(t->bg[0], t->bg[1], (int)(rip * 90 + n * 70));
        c = gt_lerp_rgb(c, t->bg[2], (int)(wet * 200));
        if (n2 > 0.86f) c = gt_lerp_rgb(c, 0xFFFFFF, 90);
        *col = c;
        *hz += rip * 0.8f;
        return;
    }
    case GT_TH_CANDY: {
        float sw = sinf(cx * 0.05f + n * 7.0f) * 0.5f + 0.5f;
        uint32_t c = gt_lerp_rgb(t->bg[0], t->bg[1], (int)(sw * 160));
        c = gt_lerp_rgb(c, t->bg[2], (int)(clampf(n2 - 0.6f, 0, 0.4f) * 400));
        /* sprinkles: a short stick in some 12x12 cells */
        int gx = (int)floorf(cx / 12.0f), gy = (int)floorf(cy / 12.0f);
        uint32_t hs = h2(gx, gy);
        if ((hs & 7) < 3) {
            float px = gx * 12.0f + 3 + (float)((hs >> 4) & 7), py = gy * 12.0f + 3 + (float)((hs >> 8) & 7);
            float a = (float)((hs >> 12) & 255) * (PI_F / 128.0f);
            float dx = cx - px, dy = cy - py;
            float along = dx * cosf(a) + dy * sinf(a), across = -dx * sinf(a) + dy * cosf(a);
            if (fabsf(along) < 3.2f && fabsf(across) < 1.0f) {
                c = SPRINKLE[(hs >> 20) % 5];
                *hz += 1.0f;
            }
        }
        *col = c;
        *hz += sw * 1.5f;
        return;
    }
    case GT_TH_JUNGLE: {
        /* a ring of flagstones round the course */
        if (sd > -WALL_T - 34 && sd < -WALL_T - 6) {
            float u = cx / 17.0f, w = cy / 13.0f;
            int iv = (int)floorf(w);
            if (iv & 1) u += 0.5f;
            float fu = u - floorf(u), fw = w - floorf(w);
            float e = fu < fw ? fu : fw;
            float e2 = (1 - fu) < (1 - fw) ? (1 - fu) : (1 - fw);
            if (e2 < e) e = e2;
            uint32_t sc = gt_lerp_rgb(t->bg[3], 0xB0A888, (int)(hashf((int)floorf(u), iv) * 150));
            if (n2 > 0.66f) sc = gt_lerp_rgb(sc, 0x4F8F3A, 150);
            *col = e < 0.08f ? 0x2A2A1E : sc;
            *hz = t->bg_h + (e < 0.08f ? 0.0f : 1.5f);
            return;
        }
        float lv = gt_noise(cx * 0.23f + 40, cy * 0.23f);
        uint32_t c = gt_lerp_rgb(t->bg[1], t->bg[0], (int)(n * 255));
        if (lv > 0.62f) c = gt_lerp_rgb(c, t->bg[2], (int)((lv - 0.62f) * 600));
        if (n2 > 0.80f) c = gt_lerp_rgb(c, 0xB08A3A, 140);
        *col = c;
        *hz += (lv - 0.5f) * 6.0f;
        return;
    }
    case GT_TH_SPACE: {
        float neb = gt_noise(cx * 0.018f + 7, cy * 0.018f + 3);
        float neb2 = gt_noise(cx * 0.04f + 70, cy * 0.04f + 30);
        uint32_t c = gt_lerp_rgb(t->bg[0], t->bg[1], (int)(n * 200));
        c = gt_lerp_rgb(c, t->bg[2], (int)(clampf(neb - 0.48f, 0, 0.5f) * 420));
        c = gt_lerp_rgb(c, t->bg[3], (int)(clampf(neb2 - 0.55f, 0, 0.45f) * 380));
        int sx = (int)floorf(cx * 0.5f), sy = (int)floorf(cy * 0.5f);
        uint32_t hs = h2(sx, sy);
        if ((hs & 255) < 5) c = gt_lerp_rgb(c, 0xFFFFFF, 120 + (int)((hs >> 8) & 127));
        else if ((hs & 1023) < 9) c = gt_lerp_rgb(c, 0xBFD8FF, 90);
        *col = c;
        *fl = F_BG | F_EMIT;
        return;
    }
    case GT_TH_FAIR: {
        float u = cx / 15.0f, w = cy / 11.0f;
        int iv = (int)floorf(w);
        if (iv & 1) u += 0.5f;
        int iu = (int)floorf(u);
        float fu = u - (float)iu, fw = w - (float)iv;
        float ex = fu < 1 - fu ? fu : 1 - fu, ey = fw < 1 - fw ? fw : 1 - fw;
        float e = ex * 15.0f < ey * 11.0f ? ex * 15.0f : ey * 11.0f;
        uint32_t c = gt_lerp_rgb(t->bg[0], t->bg[1], (int)(hashf(iu, iv) * 255));
        if (e < 1.4f) c = t->bg[2];
        uint32_t hs = h2((int)floorf(cx / 9.0f), (int)floorf(cy / 9.0f));
        if ((hs & 63) == 0) c = (uint32_t[]){ 0xFF5CD6, 0x5CF0FF, 0xFFE46B, 0x7CFF6B }[(hs >> 8) & 3];
        *col = c;
        *hz += e < 1.4f ? 0 : 1.2f;
        return;
    }
    case GT_TH_REEF: {
        float rip = sinf(cx * 0.12f + cy * 0.05f + n * 8.0f) * 0.5f + 0.5f;
        float c1 = fabsf(sinf(cx * 0.06f + n2 * 5.0f)), c2 = fabsf(sinf(cy * 0.06f + n * 5.0f + 1.0f));
        float caus = clampf(1.0f - c1 * c2 * 4.0f, 0, 1);
        uint32_t c = gt_lerp_rgb(t->bg[2], t->bg[1], (int)(n * 200 + rip * 50));
        c = gt_lerp_rgb(c, t->bg[3], (int)(caus * caus * 90));
        float g = gt_noise(cx * 0.05f + 300, cy * 0.05f);
        if (g > 0.66f) c = gt_lerp_rgb(c, 0x2E7A5A, (int)((g - 0.66f) * 500));
        *col = c;
        *hz += rip * 1.5f;
        return;
    }
    }
    *col = t->bg[0];
}

/* a wall or a block: style by the course, t across the band (0 at the green) */
static uint32_t wall_col(const bk_t *b, float cx, float cy, float t, float along, float *dh, uint8_t *fl, bool inner)
{
    const gt_theme_t *th = b->th;
    *dh = 0;
    if (inner) {
        /* the top of a block or a roof: the style without the trim */
        if (th->wall_style == GT_WS_METAL) {
            float gx = cx / 24.0f - floorf(cx / 24.0f), gy = cy / 24.0f - floorf(cy / 24.0f);
            uint32_t c = gt_lerp_rgb(th->wall[1], th->wall[0], (int)(gt_noise(cx * 0.3f, cy * 0.3f) * 120));
            if (gx < 0.06f || gy < 0.06f) c = th->wall[2];
            if (gx > 0.45f && gx < 0.55f && gy > 0.45f && gy < 0.55f) {
                *fl |= F_EMIT;
                c = th->wall[3];
            }
            return c;
        }
        if (th->wall_style == GT_WS_FAIR) {
            float d = (cx - cy) / 14.0f;
            *fl |= F_GLOSS;
            return ((int)floorf(d) & 1) ? th->wall[0] : 0xD02040;
        }
        if (th->wall_style == GT_WS_BAMBOO) {
            float d = cx / 9.0f;
            uint32_t c = gt_lerp_rgb(th->wall[0], th->wall[1], (int)(gt_noise(cx * 0.4f, cy * 0.05f) * 160));
            if (d - floorf(d) < 0.12f) c = th->wall[2];
            return c;
        }
    }
    switch (th->wall_style) {
    case GT_WS_BAMBOO: {
        float r = along / 26.0f;
        float f = r - floorf(r);
        uint32_t c = gt_lerp_rgb(th->wall[0], th->wall[1], (int)(gt_noise(along * 0.9f, t * 3.0f) * 120));
        if (f < 0.07f || f > 0.97f) {
            c = th->wall[2];
            *dh = 1.2f;
        }
        return c;
    }
    case GT_WS_CANDY: {
        float d = (cx + cy) / 11.0f;
        int k = (int)floorf(d);
        float f = d - (float)k;
        uint32_t c = (k & 1) ? th->wall[1] : th->wall[0];
        if (f < 0.12f) c = gt_lerp_rgb(c, (k & 1) ? th->wall[0] : th->wall[1], 110);
        *fl |= F_GLOSS;
        return c;
    }
    case GT_WS_STONE: {
        float r = along / 24.0f;
        int k = (int)floorf(r);
        float f = r - (float)k;
        uint32_t c = gt_lerp_rgb(th->wall[0], th->wall[1], (int)(hashf(k, 7) * 255));
        float m = gt_noise(cx * 0.2f, cy * 0.2f);
        if (m > 0.64f) c = gt_lerp_rgb(c, th->wall[3], (int)((m - 0.64f) * 700));
        if (f < 0.06f || f > 0.96f) {
            c = th->wall[2];
            *dh = -1.5f;
        }
        return c;
    }
    case GT_WS_METAL: {
        float r = along / 40.0f;
        float f = r - floorf(r);
        uint32_t c = gt_lerp_rgb(th->wall[0], th->wall[1], (int)(t * 160 + gt_noise(along * 2.0f, 3) * 40));
        if (fabsf(t - 0.5f) < 0.13f) {
            *fl |= F_EMIT;
            return th->wall[3];
        }
        if (f < 0.03f) c = th->wall[2];
        return c;
    }
    case GT_WS_FAIR: {
        uint32_t c = th->wall[0];
        if (t > 0.70f) c = 0xD02040;
        float r = along / 30.0f;
        float f = r - floorf(r);
        if (t > 0.22f && t < 0.58f && fabsf(f - 0.5f) < 0.11f) {
            *fl |= F_EMIT;
            *dh = 1.5f;
            return th->wall[3];
        }
        *fl |= F_GLOSS;
        return c;
    }
    case GT_WS_CORAL: {
        float n = gt_noise(cx * 0.35f, cy * 0.35f);
        uint32_t c = gt_lerp_rgb(th->wall[1], th->wall[0], (int)(n * 255));
        float sp = gt_noise(cx * 0.9f + 50, cy * 0.9f);
        if (sp > 0.72f) c = th->wall[2];
        else if (sp < 0.18f) c = th->wall[3];
        *dh = (n - 0.5f) * 5.0f;
        return c;
    }
    }
    return th->wall[0];
}

static uint32_t hazard_col(const bk_t *b, float cx, float cy, float sd, uint8_t *fl)
{
    const gt_theme_t *t = b->th;
    float k = clampf(sd / 34.0f, 0, 1);
    float n = gt_noise(cx * 0.08f, cy * 0.08f);
    uint32_t c;
    switch (b->h->theme) {
    case GT_TH_CANDY: {
        float sw = sinf((cx * 0.06f + cy * 0.03f) + n * 6.0f);
        c = gt_lerp_rgb(t->haz[1], t->haz[0], (int)(k * 200));
        if (sw > 0.86f) c = gt_lerp_rgb(c, t->haz[2], 120);
        *fl |= F_GLOSS;
        break;
    }
    case GT_TH_SPACE: {
        c = gt_lerp_rgb(t->haz[1], t->haz[0], (int)(k * 255));
        uint32_t hs = h2((int)floorf(cx * 0.5f), (int)floorf(cy * 0.5f));
        if ((hs & 127) < 3) c = 0xE8E8FF;
        if (sd < 6) c = gt_lerp_rgb(t->haz[2], c, (int)(sd / 6.0f * 255));
        *fl |= F_EMIT;
        return c;
    }
    case GT_TH_REEF: {
        c = gt_lerp_rgb(t->haz[1], t->haz[0], (int)(k * 255));
        if (sd < 5) c = gt_lerp_rgb(t->haz[2], c, (int)(sd / 5.0f * 255));
        *fl |= F_EMIT;
        return c;
    }
    default:
        c = gt_lerp_rgb(t->haz[1], t->haz[0], (int)(k * 255));
        c = gt_lerp_rgb(c, 0xFFFFFF, (int)(clampf(0.5f - fabsf(n - 0.5f) * 5.0f, 0, 1) * 40));
        break;
    }
    if (sd < 3.5f) c = gt_lerp_rgb(t->haz[2], c, (int)(sd / 3.5f * 255));
    *fl |= F_WATER;
    return c;
}

static float wall_along(const gt_world_t *w, float cx, float cy)
{
    float gx = gt_world_sdf(w, cx + 1.5f, cy) - gt_world_sdf(w, cx - 1.5f, cy);
    float gy = gt_world_sdf(w, cx, cy + 1.5f) - gt_world_sdf(w, cx, cy - 1.5f);
    float l = sqrtf(gx * gx + gy * gy);
    if (l < 1e-5f) return cx + cy;
    /* the tangent, turned to a stable sense */
    float tx = -gy / l, ty = gx / l;
    if (tx < 0 || (tx == 0 && ty < 0)) {
        tx = -tx;
        ty = -ty;
    }
    return cx * tx + cy * ty;
}

/* one point of the terrain: height in picture pixels, colour, flags */
static void terrain(const bk_t *b, float vx, float vy, float *hpx, uint32_t *col, uint8_t *fl)
{
    const gt_world_t *w = b->w;
    const gt_hole_t *h = b->h;
    const gt_theme_t *th = b->th;
    const float s = b->v->s;
    float cx, cy;
    gt_view_inv(b->v, vx, vy, &cx, &cy);
    float sd = gt_world_sdf(w, cx, cy);
    float hf = gt_world_height(w, cx, cy);
    float hz = 0;
    uint32_t c = 0;
    uint8_t f = 0;
    int m = gt_world_mat(w, cx, cy) & 15;
    if (sd >= 0) {
        /* the green */
        int stripe = (int)floorf(cy / 44.0f) & 1;
        float n = gt_noise(cx * 0.09f, cy * 0.09f);
        c = gt_lerp_rgb(th->turf[stripe], th->turf[stripe ^ 1], (int)(n * 70));
        uint32_t hs = h2((int)floorf(cx), (int)floorf(cy));
        if ((hs & 31) == 0) c = gt_lerp_rgb(c, th->turf_fleck, 120);
        else if ((hs & 31) == 1) c = tint(c, 0.86f);
        if (th->wall_style == GT_WS_METAL) {
            /* a lit grid on the station's floor */
            float gx = cx / 40.0f - floorf(cx / 40.0f), gy = cy / 40.0f - floorf(cy / 40.0f);
            if (gx < 0.035f || gy < 0.035f) c = gt_lerp_rgb(c, th->wall[3], 110);
        }
        hz = hf;
        f = F_FLOOR;
        /* the zones, exactly, for clean edges */
        for (int i = 0; i < b->nzone; i++) {
            const gt_shape_t *z = &h->sh[b->zone[i]];
            if (cx < z->bb[0] - 1 || cx > z->bb[2] + 1 || cy < z->bb[1] - 1 || cy > z->bb[3] + 1) continue;
            float zd = gt_shape_sd(h, z, cx, cy);
            if (zd <= -0.6f) continue;
            int a = zd >= 0.6f ? 255 : (int)((zd + 0.6f) / 1.2f * 255.0f);
            uint32_t zc = c;
            float zh = hf;
            switch (z->op) {
            case GT_OP_WATER:
                if (m == GT_M_BRIDGE) continue;
                zc = hazard_col(b, cx, cy, zd, &f);
                zh = hf - (th->wall_style == GT_WS_METAL ? 26.0f : 5.0f);
                break;
            case GT_OP_SAND: {
                float g = gt_noise(cx * 0.5f, cy * 0.5f);
                zc = gt_lerp_rgb(th->sand[0], th->sand[1], (int)(g * 255));
                if ((hs & 15) == 3) zc = tint(zc, 0.9f);
                if ((hs & 15) == 4) zc = gt_lerp_rgb(zc, 0xFFFFFF, 100);
                zh = hf - 1.5f + g;
                break;
            }
            case GT_OP_ICE: {
                float g = gt_noise(cx * 0.04f + cy * 0.12f, cy * 0.02f);
                zc = gt_lerp_rgb(th->ice[0], th->ice[1], (int)(g * 255));
                if (g > 0.7f) zc = gt_lerp_rgb(zc, 0xFFFFFF, 140);
                f |= F_GLOSS;
                break;
            }
            case GT_OP_BOOST: {
                const float *d = h->boost_dir[z->aux & 3];
                float along = cx * d[0] + cy * d[1], across = -cx * d[1] + cy * d[0];
                float q = (along + fabsf(fmodf(across, 36.0f) - 18.0f) * 0.9f) / 26.0f;
                float fq = q - floorf(q);
                zc = gt_lerp_rgb(th->accent[1], 0x101828, 150);
                if (fq < 0.4f) {
                    zc = th->accent[1];
                    f |= F_EMIT;
                }
                break;
            }
            case GT_OP_BRIDGE: {
                float pl = cy / 12.0f;
                float fp = pl - floorf(pl);
                zc = gt_lerp_rgb(0xC08A4E, 0x9A6A38, (int)(hashf((int)floorf(pl), 3) * 255));
                if (fp < 0.1f) zc = 0x4A3018;
                zh = hf + 2.0f;
                break;
            }
            case GT_OP_PAINT: {
                float u = cx / 30.0f, v2 = cy / 30.0f;
                int k = ((int)floorf(u) + (int)floorf(v2)) & 1;
                zc = gt_lerp_rgb(c, th->paint[k], 150);
                break;
            }
            default:
                continue;
            }
            c = gt_lerp_rgb(c, zc, a);
            hz = hz + (zh - hz) * (float)a / 255.0f;
        }
        /* the cup and the tee */
        float dx = cx - h->cup_x, dy = cy - h->cup_y;
        float dc = sqrtf(dx * dx + dy * dy);
        if (dc < GT_CUP_R + 3.0f) {
            if (dc < GT_CUP_R) {
                c = gt_lerp_rgb(0x0A0A0A, 0x3A3A3A, (int)clampf((dy / GT_CUP_R + 1.0f) * 110.0f, 0, 255));
                hz = hf - 11.0f;
                f = F_FLOOR | F_EMIT;
            } else {
                c = 0xF4F4F4;
                hz = hf + 0.6f;
            }
        }
        float tx = cx - h->tee_x, ty = cy - h->tee_y;
        if (fabsf(tx) < 26 && fabsf(ty) < 18) {
            bool edge = fabsf(tx) > 23.5f || fabsf(ty) > 15.5f;
            c = edge ? 0xF2F2F2 : tint(c, 0.82f);
            hz = hf + 1.0f;
            float m1 = (tx - 17) * (tx - 17) + ty * ty, m2 = (tx + 17) * (tx + 17) + ty * ty;
            if (m1 < 12 || m2 < 12) {
                c = th->accent[0];
                hz = hf + 4.0f;
            }
        }
    } else if (sd > -WALL_T || m == GT_M_SOLID) {
        float t = clampf(-sd / WALL_T, 0, 1);
        float dh;
        bool inner = m == GT_M_SOLID && sd <= -WALL_T;
        c = wall_col(b, cx, cy, inner ? 0.5f : t, wall_along(w, cx, cy), &dh, &f, inner);
        float bevel = 1.0f - 0.18f * (2 * t - 1) * (2 * t - 1);
        if (m == GT_M_SOLID && sd <= -WALL_T) bevel = 1.0f;
        hz = hf + th->wall_h * bevel + dh;
        f |= F_WALL;
    } else {
        ground(b, cx, cy, sd, &hz, &c, &f);
        hz += hf * 0.5f;
    }
    /* roofs (tunnels, the windmill's house) over whatever is under them */
    for (int i = 0; i < b->nzone; i++) {
        const gt_shape_t *z = &h->sh[b->zone[i]];
        if (z->op != GT_OP_ROOF) continue;
        if (cx < z->bb[0] - 1 || cx > z->bb[2] + 1 || cy < z->bb[1] - 1 || cy > z->bb[3] + 1) continue;
        float zd = gt_shape_sd(h, z, cx, cy);
        if (zd <= 0) continue;
        float rh = 34.0f;
        float edge = clampf(zd / 6.0f, 0, 1);
        uint32_t rc = wall_col(b, cx, cy, 0.5f, cx, &(float){ 0 }, &f, true);
        rc = tint(rc, 0.92f + 0.08f * edge);
        float ridge = 1.0f - fabsf((cy - (z->bb[1] + z->bb[3]) * 0.5f) / ((z->bb[3] - z->bb[1]) * 0.5f + 0.01f));
        hz = hf + rh + ridge * 8.0f * edge;
        c = rc;
        f = (uint8_t)((f & F_EMIT) | F_WALL);
    }
    *hpx = hz * s;
    *col = c;
    *fl = f;
}

/* ---- shading and projection ------------------------------------------------------------------------- */

typedef struct {
    bk_t *b;
} job_t;

static void stripe(bk_t *b, int part, int x0)
{
    const gt_view_t *v = b->v;
    const int vw = v->vw, vh = v->vh;
    int x1 = x0 + SW;
    if (x1 > vw) x1 = vw;
    const int xa = x0 - ML, xb = x1 + 1, nw = xb - xa;
    int16_t *H = b->H[part];
    uint32_t *A = b->A[part];
    uint8_t *F = b->F[part];
    for (int y = 0; y < vh; y++) {
        for (int i = 0; i < nw; i++) {
            float hp;
            uint32_t c;
            uint8_t f;
            terrain(b, (float)(xa + i) + 0.5f, (float)y + 0.5f, &hp, &c, &f);
            size_t k = (size_t)y * b->stride + i;
            H[k] = (int16_t)clampf(hp * 8.0f, -32000, 32000);
            A[k] = c;
            F[k] = f;
        }
    }
    const float rise = LZ / sqrtf(LX * LX + LY * LY);
    const float sdx = LX / sqrtf(LX * LX + LY * LY), sdy = LY / sqrtf(LX * LX + LY * LY);
    const float amb = 0.50f;
    gt_surf_t *img = b->img;
    for (int x = x0; x < x1; x++) {
        int i = x - xa;
        int ymin = vh;
        for (int y = vh - 1; y >= 0; y--) {
            size_t k = (size_t)y * b->stride + i;
            float hp = H[k] * 0.125f;
            int ys = y - (int)floorf(hp * GT_KPROJ + 0.5f);
            if (ys >= ymin || ys >= vh) continue;
            uint32_t alb = A[k];
            uint8_t f = F[k];
            uint32_t top;
            if (f & F_EMIT) {
                top = alb;
            } else {
                int yu = y > 0 ? y - 1 : y, yd = y < vh - 1 ? y + 1 : y;
                float hl = H[k - 1] * 0.125f, hr = H[k + 1] * 0.125f;
                float hu = H[(size_t)yu * b->stride + i] * 0.125f, hd = H[(size_t)yd * b->stride + i] * 0.125f;
                float nx = (hl - hr) * 0.5f, ny = (hu - hd) * 0.5f, nz = 1.0f;
                float il = 1.0f / sqrtf(nx * nx + ny * ny + nz * nz);
                float dif = (nx * LX + ny * LY + nz * LZ) * il;
                if (dif < 0) dif = 0;
                float sh = amb + (1.0f - amb) * dif / LZ;
                /* the shadow: towards the light over the heights */
                float lit = 1.0f;
                float rh = hp + 0.8f;
                float px = (float)i, py = (float)y;
                for (int j = 1; j < 64; j++) {
                    px += sdx * 1.0f;
                    py += sdy * 1.0f;
                    rh += rise;
                    if (rh > b->hmax_px) break;
                    int ix = (int)px, iy = (int)py;
                    if (ix < 0 || iy < 0) break;
                    if (H[(size_t)iy * b->stride + ix] * 0.125f > rh) {
                        lit = 0.62f;
                        break;
                    }
                }
                /* the contact darkening near walls */
                float occ = 0;
                static const int8_t AO[8][2] = { { 5, 0 }, { -5, 0 }, { 0, 5 }, { 0, -5 }, { 4, 4 }, { -4, 4 }, { 4, -4 }, { -4, -4 } };
                for (int q = 0; q < 8; q++) {
                    int ax = i + AO[q][0], ay = y + AO[q][1];
                    if (ax < 0 || ax >= nw || ay < 0 || ay >= vh) continue;
                    float dh = H[(size_t)ay * b->stride + ax] * 0.125f - hp - 1.0f;
                    if (dh > 0) occ += dh;
                }
                float ao = 1.0f - clampf(occ * 0.012f, 0, 0.38f);
                float k2 = sh * lit * ao;
                top = gt_scale_rgb(alb, (int)(k2 * 256.0f));
                if ((f & (F_WATER | F_GLOSS)) && dif * il > 0.0f) {
                    float g = (nx * LX + ny * LY + nz * LZ) * il;
                    if (g > 0.97f) top = gt_lerp_rgb(top, 0xFFFFFF, (int)((g - 0.97f) * 2500.0f));
                }
            }
            int yt = ys < 0 ? 0 : ys;
            if (ys >= 0) {
                int idx = gt_idx(img, x, ys);
                img->px[idx] = gt_rgb(top);
                int d = y - ys;
                img->dep[idx] = (uint8_t)(d < 0 ? 0 : (d > 255 ? 255 : d));
            }
            /* the front face, down to what is in front */
            int ye = ymin < vh ? ymin : vh;
            int flen = ye - (ys + 1);
            if (flen > 0) {
                uint32_t side = (f & F_EMIT) && !(f & F_WALL) ? alb : alb;
                for (int yy = (ys + 1 > yt ? ys + 1 : yt); yy < ye; yy++) {
                    float fr = (float)(yy - ys) / (float)(flen + 1);
                    float kk = (f & F_EMIT) && (f & F_WALL) && b->th->wall_style == GT_WS_METAL ? 0.55f : 0.66f - 0.22f * fr;
                    if (b->th->wall_style == GT_WS_METAL && (f & F_WALL) && yy - ys == 2) kk = 1.0f;
                    int idx = gt_idx(img, x, yy);
                    img->px[idx] = gt_rgb(gt_scale_rgb(side, (int)(kk * 256.0f)));
                    int d = y - yy;
                    img->dep[idx] = (uint8_t)(d < 0 ? 0 : (d > 255 ? 255 : d));
                }
            }
            ymin = ys < 0 ? 0 : ys;
            if (ymin <= 0) break;
        }
    }
}

typedef struct {
    bk_t *b;
    int parts;
} split_arg_t;

static void part_fn(void *arg, int part)
{
    split_arg_t *a = (split_arg_t *)arg;
    bk_t *b = a->b;
    for (int x0 = part * SW; x0 < b->v->vw; x0 += SW * a->parts) stripe(b, part, x0);
}

/* ---- the lists for every frame ---------------------------------------------------------------------- */

static void lists(bk_t *b, gt_baked_t *out)
{
    const gt_world_t *w = b->w;
    const gt_hole_t *h = b->h;
    const gt_view_t *v = b->v;
    const float s = v->s;
    out->nspark = out->nedge = out->nstar = 0;
    /* sparkles on the hazards */
    for (float cy = -GT_MARGIN; cy < h->l + GT_MARGIN && out->nspark < GT_MAX_SPARK; cy += 13.0f) {
        for (float cx = -GT_MARGIN; cx < h->w + GT_MARGIN && out->nspark < GT_MAX_SPARK; cx += 13.0f) {
            uint32_t hs = h2((int)cx, (int)cy);
            float px = cx + (float)(hs & 15) - 7.5f, py = cy + (float)((hs >> 4) & 15) - 7.5f;
            if ((gt_world_mat(w, px, py) & 15) != GT_M_WATER) continue;
            if (gt_world_sdf(w, px, py) < 2) continue;
            float vx, vy;
            gt_view_fwd(v, px, py, &vx, &vy);
            vy -= (gt_world_height(w, px, py) - 5.0f) * s * GT_KPROJ;
            if (vx < 0 || vy < 0 || vx >= v->vw || vy >= v->vh) continue;
            out->spark[out->nspark][0] = (int16_t)vx;
            out->spark[out->nspark][1] = (int16_t)vy;
            out->nspark++;
        }
    }
    /* points along the walls' tops, apart */
    {
        static uint8_t used[64 * 64];
        memset(used, 0, sizeof used);
        const float sp = 34.0f;
        for (int gy = 0; gy < w->gh && out->nedge < GT_MAX_EDGE; gy += 2) {
            for (int gx = 0; gx < w->gw && out->nedge < GT_MAX_EDGE; gx += 2) {
                float d = w->sdf[(size_t)gy * w->gw + gx] * (1.0f / 16.0f);
                if (fabsf(d + WALL_T * 0.5f) > 1.1f) continue;
                float cx = w->ox + gx * GT_CELL, cy = w->oy + gy * GT_CELL;
                int bx = (int)((cx + GT_MARGIN) / sp), by = (int)((cy + GT_MARGIN) / sp);
                if (bx < 0 || by < 0 || bx >= 64 || by >= 64 || used[by * 64 + bx]) continue;
                used[by * 64 + bx] = 1;
                float vx, vy;
                gt_view_fwd(v, cx, cy, &vx, &vy);
                vy -= (gt_world_height(w, cx, cy) + b->th->wall_h) * s * GT_KPROJ;
                if (vx < 0 || vy < 0 || vx >= v->vw || vy >= v->vh) continue;
                out->edge[out->nedge][0] = (int16_t)vx;
                out->edge[out->nedge][1] = (int16_t)vy;
                out->nedge++;
            }
        }
    }
    /* points on the ground around, for what lives there */
    for (int k = 0; k < 4000 && out->nstar < GT_MAX_SPARK; k++) {
        uint32_t hs = gt_hash(h->seed + (uint32_t)k * 7919u);
        float vx = (float)(hs % (uint32_t)v->vw), vy = (float)((hs >> 12) % (uint32_t)v->vh);
        float cx, cy;
        gt_view_inv(v, vx, vy, &cx, &cy);
        if (gt_world_sdf(w, cx, cy) > -WALL_T - 6) continue;
        if ((gt_world_mat(w, cx, cy) & 15) == GT_M_SOLID) continue;
        out->star[out->nstar][0] = (int16_t)vx;
        out->star[out->nstar][1] = (int16_t)(vy - b->th->bg_h * s * GT_KPROJ);
        out->nstar++;
    }
}

uint32_t gt_bake_now_ms(void);

bool gt_bake(const gt_world_t *w, const gt_view_t *v, gt_baked_t *out, gt_split_fn split, bool props)
{
    gt_noise_init();
    bk_t b;
    memset(&b, 0, sizeof b);
    b.w = w;
    b.h = w->h;
    b.th = &gt_themes[w->h->theme % GT_TH_COUNT];
    b.v = v;
    b.img = &out->img;
    out->v = *v;
    for (int i = 0; i < w->h->nsh; i++) {
        int op = w->h->sh[i].op;
        if (op >= GT_OP_WATER && b.nzone < GT_MAX_SHAPES) b.zone[b.nzone++] = i;
    }
    b.hmax_px = (w->hmax + b.th->wall_h + 46.0f) * v->s;
    b.stride = SW + ML + 2;
    size_t n = (size_t)b.stride * v->vh;
    int parts = split ? 2 : 1;
    for (int p = 0; p < parts; p++) {
        b.H[p] = (int16_t *)GT_MALLOC(n * sizeof(int16_t));
        b.A[p] = (uint32_t *)GT_MALLOC(n * sizeof(uint32_t));
        b.F[p] = (uint8_t *)GT_MALLOC(n);
        if (!b.H[p] || !b.A[p] || !b.F[p]) {
            for (int q = 0; q <= p; q++) {
                GT_FREE(b.H[q]);
                GT_FREE(b.A[q]);
                GT_FREE(b.F[q]);
            }
            return false;
        }
    }
    /* what nothing covers (above the tallest things) */
    {
        uint16_t c = gt_rgb(b.th->bg[w->h->theme == GT_TH_BEACH ? 3 : 0]);
        for (int y = 0; y < v->vh; y++)
            for (int x = 0; x < v->vw; x++) {
                int k = gt_idx(b.img, x, y);
                b.img->px[k] = c;
                b.img->dep[k] = 0;
            }
    }
    uint32_t t0 = gt_bake_now_ms();
    split_arg_t sa = { &b, parts };
    if (!(split && split(part_fn, &sa))) {
        sa.parts = 1;
        part_fn(&sa, 0);
    }
    for (int p = 0; p < parts; p++) {
        GT_FREE(b.H[p]);
        GT_FREE(b.A[p]);
        GT_FREE(b.F[p]);
    }
    uint32_t t1 = gt_bake_now_ms();
    out->ms_terrain = t1 - t0;
    lists(&b, out);
    out->nlight = 0;
    if (props) gt_props_draw(w, v, b.th, out);
    gt_scene_bake_objects(w, out);
    out->ms_props = gt_bake_now_ms() - t1;
    return true;
}
