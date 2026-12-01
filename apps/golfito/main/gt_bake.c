/*
 * GOLFITO - painting a hole once, before it is played (see gt_bake.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

#include "gt_bake.h"
#include "gt_fast.h"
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

#define ML 40                   /* the columns a part reads to its left, for the shadows */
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
    int ix = (int)gt_floor(x), iy = (int)gt_floor(y);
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
        float shore = -70.0f + 16.0f * gt_sin(cx * 0.021f + 1.3f) + (n - 0.5f) * 40.0f;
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
        float rip = gt_sin(cy * 0.33f + n * 9.0f) * 0.5f + 0.5f;
        uint32_t c = gt_lerp_rgb(t->bg[0], t->bg[1], (int)(rip * 90 + n * 70));
        c = gt_lerp_rgb(c, t->bg[2], (int)(wet * 200));
        if (n2 > 0.86f) c = gt_lerp_rgb(c, 0xFFFFFF, 90);
        *col = c;
        *hz += rip * 0.8f;
        return;
    }
    case GT_TH_CANDY: {
        float sw = gt_sin(cx * 0.05f + n * 7.0f) * 0.5f + 0.5f;
        uint32_t c = gt_lerp_rgb(t->bg[0], t->bg[1], (int)(sw * 160));
        c = gt_lerp_rgb(c, t->bg[2], (int)(clampf(n2 - 0.6f, 0, 0.4f) * 400));
        /* sprinkles: a short stick in some 12x12 cells */
        int gx = (int)gt_floor(cx / 12.0f), gy = (int)gt_floor(cy / 12.0f);
        uint32_t hs = h2(gx, gy);
        if ((hs & 7) < 3) {
            float px = gx * 12.0f + 3 + (float)((hs >> 4) & 7), py = gy * 12.0f + 3 + (float)((hs >> 8) & 7);
            float a = (float)((hs >> 12) & 255) * (PI_F / 128.0f);
            float dx = cx - px, dy = cy - py;
            float along = dx * gt_cos(a) + dy * gt_sin(a), across = -dx * gt_sin(a) + dy * gt_cos(a);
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
            int iv = (int)gt_floor(w);
            if (iv & 1) u += 0.5f;
            float fu = u - gt_floor(u), fw = w - gt_floor(w);
            float e = fu < fw ? fu : fw;
            float e2 = (1 - fu) < (1 - fw) ? (1 - fu) : (1 - fw);
            if (e2 < e) e = e2;
            uint32_t sc = gt_lerp_rgb(t->bg[3], 0xB0A888, (int)(hashf((int)gt_floor(u), iv) * 150));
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
        int sx = (int)gt_floor(cx * 0.5f), sy = (int)gt_floor(cy * 0.5f);
        uint32_t hs = h2(sx, sy);
        if ((hs & 255) < 5) c = gt_lerp_rgb(c, 0xFFFFFF, 120 + (int)((hs >> 8) & 127));
        else if ((hs & 1023) < 9) c = gt_lerp_rgb(c, 0xBFD8FF, 90);
        *col = c;
        *fl = F_BG | F_EMIT;
        return;
    }
    case GT_TH_FAIR: {
        float u = cx / 15.0f, w = cy / 11.0f;
        int iv = (int)gt_floor(w);
        if (iv & 1) u += 0.5f;
        int iu = (int)gt_floor(u);
        float fu = u - (float)iu, fw = w - (float)iv;
        float ex = fu < 1 - fu ? fu : 1 - fu, ey = fw < 1 - fw ? fw : 1 - fw;
        float e = ex * 15.0f < ey * 11.0f ? ex * 15.0f : ey * 11.0f;
        uint32_t c = gt_lerp_rgb(t->bg[0], t->bg[1], (int)(hashf(iu, iv) * 255));
        if (e < 1.4f) c = t->bg[2];
        uint32_t hs = h2((int)gt_floor(cx / 9.0f), (int)gt_floor(cy / 9.0f));
        if ((hs & 63) == 0) c = (uint32_t[]){ 0xFF5CD6, 0x5CF0FF, 0xFFE46B, 0x7CFF6B }[(hs >> 8) & 3];
        *col = c;
        *hz += e < 1.4f ? 0 : 1.2f;
        return;
    }
    case GT_TH_REEF: {
        float rip = gt_sin(cx * 0.12f + cy * 0.05f + n * 8.0f) * 0.5f + 0.5f;
        float c1 = fabsf(gt_sin(cx * 0.06f + n2 * 5.0f)), c2 = fabsf(gt_sin(cy * 0.06f + n * 5.0f + 1.0f));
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
            float gx = cx / 24.0f - gt_floor(cx / 24.0f), gy = cy / 24.0f - gt_floor(cy / 24.0f);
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
            return ((int)gt_floor(d) & 1) ? th->wall[0] : 0xD02040;
        }
        if (th->wall_style == GT_WS_BAMBOO) {
            float d = cx / 9.0f;
            uint32_t c = gt_lerp_rgb(th->wall[0], th->wall[1], (int)(gt_noise(cx * 0.4f, cy * 0.05f) * 160));
            if (d - gt_floor(d) < 0.12f) c = th->wall[2];
            return c;
        }
    }
    switch (th->wall_style) {
    case GT_WS_BAMBOO: {
        float r = along / 26.0f;
        float f = r - gt_floor(r);
        uint32_t c = gt_lerp_rgb(th->wall[0], th->wall[1], (int)(gt_noise(along * 0.9f, t * 3.0f) * 120));
        if (f < 0.07f || f > 0.97f) {
            c = th->wall[2];
            *dh = 1.2f;
        }
        return c;
    }
    case GT_WS_CANDY: {
        float d = (cx + cy) / 11.0f;
        int k = (int)gt_floor(d);
        float f = d - (float)k;
        uint32_t c = (k & 1) ? th->wall[1] : th->wall[0];
        if (f < 0.12f) c = gt_lerp_rgb(c, (k & 1) ? th->wall[0] : th->wall[1], 110);
        *fl |= F_GLOSS;
        return c;
    }
    case GT_WS_STONE: {
        float r = along / 24.0f;
        int k = (int)gt_floor(r);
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
        float f = r - gt_floor(r);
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
        float f = r - gt_floor(r);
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
        float sw = gt_sin((cx * 0.06f + cy * 0.03f) + n * 6.0f);
        c = gt_lerp_rgb(t->haz[1], t->haz[0], (int)(k * 200));
        if (sw > 0.86f) c = gt_lerp_rgb(c, t->haz[2], 120);
        *fl |= F_GLOSS;
        break;
    }
    case GT_TH_SPACE: {
        c = gt_lerp_rgb(t->haz[1], t->haz[0], (int)(k * 255));
        uint32_t hs = h2((int)gt_floor(cx * 0.5f), (int)gt_floor(cy * 0.5f));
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
        int stripe = (int)gt_floor(cy / 44.0f) & 1;
        float n = gt_noise(cx * 0.09f, cy * 0.09f);
        c = gt_lerp_rgb(th->turf[stripe], th->turf[stripe ^ 1], (int)(n * 70));
        uint32_t hs = h2((int)gt_floor(cx), (int)gt_floor(cy));
        if ((hs & 31) == 0) c = gt_lerp_rgb(c, th->turf_fleck, 120);
        else if ((hs & 31) == 1) c = tint(c, 0.86f);
        if (th->wall_style == GT_WS_METAL) {
            /* a lit grid on the station's floor */
            float gx = cx / 40.0f - gt_floor(cx / 40.0f), gy = cy / 40.0f - gt_floor(cy / 40.0f);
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
                float q = (along + fabsf(gt_fmod(across, 36.0f) - 18.0f) * 0.9f) / 26.0f;
                float fq = q - gt_floor(q);
                zc = gt_lerp_rgb(th->accent[1], 0x101828, 150);
                if (fq < 0.4f) {
                    zc = th->accent[1];
                    f |= F_EMIT;
                }
                break;
            }
            case GT_OP_BRIDGE: {
                float pl = cy / 12.0f;
                float fp = pl - gt_floor(pl);
                zc = gt_lerp_rgb(0xC08A4E, 0x9A6A38, (int)(hashf((int)gt_floor(pl), 3) * 255));
                if (fp < 0.1f) zc = 0x4A3018;
                zh = hf + 2.0f;
                break;
            }
            case GT_OP_PAINT: {
                float u = cx / 30.0f, v2 = cy / 30.0f;
                int k = ((int)gt_floor(u) + (int)gt_floor(v2)) & 1;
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

/* The picture is painted row by row from the back (the top) to the front,
 * each row whole and left to right: a nearer row paints over what a farther
 * one left, so a wall hides what stands behind it and its front face goes
 * down to the next row's ground. The heights of the last NR rows are kept
 * in a ring (the shadows look up to ~48 rows back, towards the light), the
 * colours and flags of the next few (the darkening at the walls' feet looks
 * 4 rows ahead). Everything is read along rows: the first version walked
 * the picture by columns, and on the board each read of a column was a
 * miss in the PSRAM's cache (a hole took 13-17 s). */
#define NR    64                /* rows of heights kept */
#define NA    8                 /* rows of colours kept */
#define AHEAD 5                 /* rows computed ahead of the one drawn */

typedef struct {
    int xs, xe;                 /* the columns this part draws */
    int xa, nw;                 /* the columns it computes (with the shadows' margin) */
    int16_t *H;                 /* NR rows of nw */
    uint32_t *A;                /* NA rows of nw */
    uint8_t *F;
    int done;                   /* rows computed */
} part_t;

static void compute_row(bk_t *b, part_t *p, int y)
{
    int16_t *H = p->H + (size_t)(y % NR) * p->nw;
    uint32_t *A = p->A + (size_t)(y % NA) * p->nw;
    uint8_t *F = p->F + (size_t)(y % NA) * p->nw;
    for (int i = 0; i < p->nw; i++) {
        float hp;
        uint32_t c;
        uint8_t f;
        terrain(b, (float)(p->xa + i) + 0.5f, (float)y + 0.5f, &hp, &c, &f);
        H[i] = (int16_t)clampf(hp * 8.0f, -32000, 32000);
        A[i] = c;
        F[i] = f;
    }
}

static inline float hat(const part_t *p, int y, int i)
{
    return p->H[(size_t)(y % NR) * p->nw + i] * 0.125f;
}

static void draw_row(bk_t *b, part_t *p, int y)
{
    const gt_view_t *v = b->v;
    const int vh = v->vh;
    const float rise2 = 2.0f * LZ / sqrtf(LX * LX + LY * LY);
    const float sdx = 2.0f * LX / sqrtf(LX * LX + LY * LY), sdy = 2.0f * LY / sqrtf(LX * LX + LY * LY);
    const float amb = 0.50f;
    gt_surf_t *img = b->img;
    const uint32_t *A = p->A + (size_t)(y % NA) * p->nw;
    const uint8_t *F = p->F + (size_t)(y % NA) * p->nw;
    const int16_t *Hr = p->H + (size_t)(y % NR) * p->nw;
    const int16_t *Hu = p->H + (size_t)((y > 0 ? y - 1 : y) % NR) * p->nw;
    const int16_t *Hd = p->H + (size_t)((y < vh - 1 ? y + 1 : y) % NR) * p->nw;
    const int y_ao_u = y >= 4 ? y - 4 : 0, y_ao_d = y + 4 < vh ? y + 4 : vh - 1;
    const int16_t *Hau = p->H + (size_t)(y_ao_u % NR) * p->nw;
    const int16_t *Had = p->H + (size_t)(y_ao_d % NR) * p->nw;
    const bool metal = b->th->wall_style == GT_WS_METAL;
    for (int x = p->xs; x < p->xe; x++) {
        int i = x - p->xa;
        float hp = Hr[i] * 0.125f;
        int ys = y - gt_ifloor(hp * GT_KPROJ + 0.5f);
        if (ys >= vh) continue;
        /* where the next row's ground shows: the face goes down to it */
        int ye = vh;
        if (y + 1 < vh) ye = y + 1 - gt_ifloor(Hd[i] * 0.125f * GT_KPROJ + 0.5f);
        if (ye > vh) ye = vh;
        if (ye <= 0) continue;
        uint32_t alb = A[i];
        uint8_t f = F[i];
        uint32_t top;
        if (f & F_EMIT) {
            top = alb;
        } else {
            float hl = Hr[i - 1] * 0.125f, hr = Hr[i + 1] * 0.125f;
            float hu = Hu[i] * 0.125f, hd = Hd[i] * 0.125f;
            float nx = (hl - hr) * 0.5f, ny = (hu - hd) * 0.5f;
            float il = 1.0f / sqrtf(nx * nx + ny * ny + 1.0f);
            float dif = (nx * LX + ny * LY + LZ) * il;
            if (dif < 0) dif = 0;
            float sh = amb + (1.0f - amb) * dif / LZ;
            /* the shadow: towards the light over the heights, two pixels a step */
            float lit = 1.0f;
            float rh = hp + 0.8f;
            if (rh + 1.0f < b->hmax_px) {
                float px = (float)i, py = (float)y;
                for (int j = 0; j < 30; j++) {
                    px += sdx;
                    py += sdy;
                    rh += rise2;
                    if (rh > b->hmax_px) break;
                    int ix = (int)px, iy = (int)py;
                    if (ix < 0 || iy < 0 || iy <= y - NR + AHEAD) break;
                    if (hat(p, iy, ix) > rh) {
                        lit = 0.62f;
                        break;
                    }
                }
            }
            /* the darkening at the foot of what stands up next to it */
            float occ = 0, d;
            if (i >= 4 && (d = Hr[i - 4] * 0.125f - hp - 1.0f) > 0) occ += d;
            if (i + 4 < p->nw && (d = Hr[i + 4] * 0.125f - hp - 1.0f) > 0) occ += d;
            if ((d = Hau[i] * 0.125f - hp - 1.0f) > 0) occ += d;
            if ((d = Had[i] * 0.125f - hp - 1.0f) > 0) occ += d;
            float ao = 1.0f - clampf(occ * 0.022f, 0, 0.38f);
            top = gt_scale_rgb(alb, (int)(sh * lit * ao * 256.0f));
            if ((f & (F_WATER | F_GLOSS)) && dif > 0.97f) top = gt_lerp_rgb(top, 0xFFFFFF, (int)((dif - 0.97f) * 2500.0f));
        }
        if (ys >= 0) {
            int idx = gt_idx(img, x, ys);
            img->px[idx] = gt_rgb(top);
            int dd = y - ys;
            img->dep[(size_t)ys * img->w + x] = (uint8_t)(dd < 0 ? 0 : (dd > 255 ? 255 : dd));
        }
        /* the front face */
        int y0 = ys + 1 < 0 ? 0 : ys + 1;
        int flen = ye - (ys + 1);
        if (flen > 0) {
            bool neon = metal && (f & F_WALL);
            for (int yy = y0; yy < ye; yy++) {
                int k = yy - ys;
                int kk = neon ? (k == 2 ? 256 : 141) : 169 - 56 * k / (flen + 1);
                int idx = gt_idx(img, x, yy);
                img->px[idx] = gt_rgb(gt_scale_rgb(alb, kk));
                int dd = y - yy;
                img->dep[(size_t)yy * img->w + x] = (uint8_t)(dd < 0 ? 0 : (dd > 255 ? 255 : dd));
            }
        }
    }
}

typedef struct {
    bk_t *b;
    int parts;
    part_t p[2];
} split_arg_t;

static void part_fn(void *arg, int part)
{
    split_arg_t *a = (split_arg_t *)arg;
    bk_t *b = a->b;
    part_t *p = &a->p[part];
    const int vh = b->v->vh;
    p->done = 0;
    for (int y = 0; y < vh; y++) {
        int want = y + AHEAD < vh ? y + AHEAD : vh - 1;
        while (p->done <= want) compute_row(b, p, p->done++);
        draw_row(b, p, y);
        if (part == 0) gt_progress = 1000 * y / vh;
        gt_yield();
        if (gt_abort) return;
    }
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
    int parts = split ? 2 : 1;
    static split_arg_t sa;
    memset(&sa, 0, sizeof sa);
    sa.b = &b;
    sa.parts = parts;
    bool ok = true;
    for (int k = 0; k < parts; k++) {
        part_t *p = &sa.p[k];
        p->xs = v->vw * k / parts;
        p->xe = v->vw * (k + 1) / parts;
        p->xa = p->xs - ML;
        p->nw = p->xe + 1 - p->xa;
        p->H = (int16_t *)GT_MALLOC((size_t)p->nw * NR * sizeof(int16_t));
        p->A = (uint32_t *)GT_MALLOC((size_t)p->nw * NA * sizeof(uint32_t));
        p->F = (uint8_t *)GT_MALLOC((size_t)p->nw * NA);
        if (!p->H || !p->A || !p->F) ok = false;
    }
    /* what nothing covers (above the tallest things) */
    if (ok) {
        uint16_t c = gt_rgb(b.th->bg[w->h->theme == GT_TH_BEACH ? 3 : 0]);
        for (int y = 0; y < v->vh; y++) {
            for (int x = 0; x < v->vw; x++) b.img->px[gt_idx(b.img, x, y)] = c;
            if ((y & 7) == 7) gt_yield();
        }
        memset(b.img->dep, 0, (size_t)v->vw * v->vh);
    }
    uint32_t t0 = gt_bake_now_ms();
    if (ok && !(split && split(part_fn, &sa))) {
        if (parts == 2) {
            part_fn(&sa, 0);
            part_fn(&sa, 1);
        } else {
            part_fn(&sa, 0);
        }
    }
    for (int k = 0; k < parts; k++) {
        GT_FREE(sa.p[k].H);
        GT_FREE(sa.p[k].A);
        GT_FREE(sa.p[k].F);
    }
    if (!ok || gt_abort) return false;
    uint32_t t1 = gt_bake_now_ms();
    out->ms_terrain = t1 - t0;
    lists(&b, out);
    out->nlight = 0;
    if (props) gt_props_draw(w, v, b.th, out);
    gt_scene_bake_objects(w, out);
    out->ms_props = gt_bake_now_ms() - t1;
    return true;
}
