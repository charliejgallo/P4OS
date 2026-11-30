/*
 * PUENTES - pixels (see pu_gfx.h)
 */
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN) && !defined(PU_HOST)
#pragma GCC optimize("O2")
#endif
#include "pu_gfx.h"

#include <math.h>
#include <string.h>

static const uint8_t BAYER[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };

/* a 128 x 128 tileable grain, built once */
#define NT 128
static uint8_t s_tex[NT * NT];
static bool s_tex_ok;

static uint32_t hash2(int x, int y)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

static float vnoise(float x, float y, int period)
{
    int xi = (int)floorf(x), yi = (int)floorf(y);
    float fx = x - xi, fy = y - yi;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    int x0 = ((xi % period) + period) % period, y0 = ((yi % period) + period) % period;
    int x1 = (x0 + 1) % period, y1 = (y0 + 1) % period;
    float a = (hash2(x0, y0) & 0xFFFF) / 65535.0f, b = (hash2(x1, y0) & 0xFFFF) / 65535.0f;
    float c = (hash2(x0, y1) & 0xFFFF) / 65535.0f, d = (hash2(x1, y1) & 0xFFFF) / 65535.0f;
    return (a + (b - a) * fx) + ((c + (d - c) * fx) - (a + (b - a) * fx)) * fy;
}

float pu_noise(float x, float y)
{
    return vnoise(x, y, 1 << 20);
}

static void tex_init(void)
{
    if (s_tex_ok) return;
    for (int y = 0; y < NT; y++) {
        for (int x = 0; x < NT; x++) {
            float v = 0, amp = 0.5f, tot = 0;
            int per = 8;
            for (int o = 0; o < 4; o++) {
                v += vnoise(x * per / (float)NT, y * per / (float)NT, per) * amp;
                tot += amp;
                amp *= 0.5f;
                per *= 2;
            }
            int q = (int)(v / tot * 255.0f);
            s_tex[y * NT + x] = (uint8_t)(q < 0 ? 0 : q > 255 ? 255 : q);
        }
    }
    s_tex_ok = true;
}

static inline int tex(int x, int y)
{
    return s_tex[((y & (NT - 1)) << 7) | (x & (NT - 1))];
}

uint32_t pu_mix(uint32_t a, uint32_t b, float t)
{
    if (t <= 0) return a;
    if (t >= 1) return b;
    int k = (int)(t * 256);
    int r = ((a >> 16) & 255) + ((((int)((b >> 16) & 255) - (int)((a >> 16) & 255)) * k) >> 8);
    int g = ((a >> 8) & 255) + ((((int)((b >> 8) & 255) - (int)((a >> 8) & 255)) * k) >> 8);
    int bl = (a & 255) + ((((int)(b & 255) - (int)(a & 255)) * k) >> 8);
    return (uint32_t)(r << 16 | g << 8 | bl);
}

uint32_t pu_shade(uint32_t c, float k)
{
    int r = (int)(((c >> 16) & 255) * k), g = (int)(((c >> 8) & 255) * k), b = (int)((c & 255) * k);
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    if (r < 0) r = 0;
    if (g < 0) g = 0;
    if (b < 0) b = 0;
    return (uint32_t)(r << 16 | g << 8 | b);
}

/* r, g, b in 0..255 x 16 (4 bits of fraction), dithered at (x, y) */
static inline uint16_t dith(int r16, int g16, int b16, int x, int y)
{
    int d = BAYER[y & 3][x & 3];
    int r = (r16 + (d << 3)) >> 7, g = (g16 + (d << 2)) >> 6, b = (b16 + (d << 3)) >> 7;
    if (r > 31) r = 31;
    if (g > 63) g = 63;
    if (b > 31) b = 31;
    if (r < 0) r = 0;
    if (g < 0) g = 0;
    if (b < 0) b = 0;
    return (uint16_t)(r << 11 | g << 5 | b);
}

void pu_vgrad(const pu_tgt_t *t, int y0, int y1, uint32_t c0, uint32_t c1, uint32_t c2, float mid)
{
    tex_init();
    int ya = y0 < t->cy0 ? t->cy0 : y0, yb = y1 > t->cy1 ? t->cy1 : y1;
    float span = (float)(y1 - y0);
    if (span < 1) span = 1;
    for (int y = ya; y < yb; y++) {
        float f = (y - y0) / span;
        uint32_t c = f < mid ? pu_mix(c0, c1, f / mid) : pu_mix(c1, c2, (f - mid) / (1 - mid));
        int r = ((c >> 16) & 255) << 4, g = ((c >> 8) & 255) << 4, b = (c & 255) << 4;
        uint16_t pat[4];
        for (int k = 0; k < 4; k++) pat[k] = dith(r, g, b, k, y);
        uint16_t *row = t->px + (size_t)y * t->stride;
        for (int x = t->cx0; x < t->cx1; x++) row[x] = pat[x & 3];
    }
}

void pu_rect(const pu_tgt_t *t, int x, int y, int w, int h, uint32_t rgb, int alpha)
{
    int x0 = x < t->cx0 ? t->cx0 : x, x1 = x + w > t->cx1 ? t->cx1 : x + w;
    int y0 = y < t->cy0 ? t->cy0 : y, y1 = y + h > t->cy1 ? t->cy1 : y + h;
    if (x0 >= x1 || y0 >= y1) return;
    uint16_t c = pu_565(rgb);
    int a = alpha >> 3;
    for (int yy = y0; yy < y1; yy++) {
        uint16_t *row = t->px + (size_t)yy * t->stride;
        if (a >= 32) {
            for (int xx = x0; xx < x1; xx++) row[xx] = c;
        } else {
            for (int xx = x0; xx < x1; xx++) row[xx] = pu_blend(row[xx], c, a);
        }
    }
}

/* --------------------------------------------------------------------------
 * Polygons
 * -------------------------------------------------------------------------- */

#define MAXW 1280

void pu_poly(const pu_tgt_t *t, const float *xy, int n, const pu_paint_t *p)
{
    tex_init();
    if (n < 3) return;
    float minx = 1e9f, maxx = -1e9f, miny = 1e9f, maxy = -1e9f;
    for (int i = 0; i < n; i++) {
        if (xy[2 * i] < minx) minx = xy[2 * i];
        if (xy[2 * i] > maxx) maxx = xy[2 * i];
        if (xy[2 * i + 1] < miny) miny = xy[2 * i + 1];
        if (xy[2 * i + 1] > maxy) maxy = xy[2 * i + 1];
    }
    int x0 = (int)floorf(minx), x1 = (int)ceilf(maxx) + 1, y0 = (int)floorf(miny), y1 = (int)ceilf(maxy) + 1;
    if (x0 < t->cx0) x0 = t->cx0;
    if (x1 > t->cx1) x1 = t->cx1;
    if (y0 < t->cy0) y0 = t->cy0;
    if (y1 > t->cy1) y1 = t->cy1;
    if (x0 >= x1 || y0 >= y1) return;
    int16_t cov[MAXW + 2];
    float xs[32];
    float gspan = p->y1 - p->y0;
    if (fabsf(gspan) < 1) gspan = 1;
    float gs = p->gscale > 0 ? 1.0f / p->gscale : 1.0f;
    int alpha = p->alpha > 0 ? p->alpha : 256;
    for (int y = y0; y < y1; y++) {
        memset(cov + x0, 0, sizeof(int16_t) * (size_t)(x1 - x0 + 1));
        int lo = x1, hi = x0;
        for (int s = 0; s < 4; s++) {
            float ys = y + (s + 0.5f) * 0.25f;
            int nx = 0;
            for (int i = 0, j = n - 1; i < n && nx < 32; j = i++) {
                float ya = xy[2 * j + 1], yb = xy[2 * i + 1];
                if ((ya <= ys) != (yb <= ys)) {
                    float xa = xy[2 * j], xb = xy[2 * i];
                    xs[nx++] = xa + (ys - ya) * (xb - xa) / (yb - ya);
                }
            }
            for (int i = 1; i < nx; i++) {
                float v = xs[i];
                int k = i - 1;
                while (k >= 0 && xs[k] > v) {
                    xs[k + 1] = xs[k];
                    k--;
                }
                xs[k + 1] = v;
            }
            for (int i = 0; i + 1 < nx; i += 2) {
                float xa = xs[i], xb = xs[i + 1];
                if (xa < x0) xa = (float)x0;
                if (xb > x1) xb = (float)x1;
                if (xb <= xa) continue;
                int ia = (int)xa, ib = (int)xb;
                if (ia < lo) lo = ia;
                if (ib > hi) hi = ib;
                if (ia == ib) {
                    cov[ia] += (int16_t)((xb - xa) * 16);
                } else {
                    cov[ia] += (int16_t)((ia + 1 - xa) * 16);
                    for (int k = ia + 1; k < ib; k++) cov[k] += 16;
                    if (ib < x1) cov[ib] += (int16_t)((xb - ib) * 16);
                }
            }
        }
        if (hi >= x1) hi = x1 - 1;
        if (lo > hi) continue;
        float f = (y - p->y0) / gspan;
        uint32_t c = pu_mix(p->c0, p->c1, f < 0 ? 0 : f > 1 ? 1 : f);
        int cr = (c >> 16) & 255, cg = (c >> 8) & 255, cb = c & 255;
        uint16_t *row = t->px + (size_t)y * t->stride;
        int ty = (int)((y + p->oy) * gs);
        bool band = false;
        if (p->strata > 0) {
            int yy = (int)(y + p->oy);
            band = (yy % p->strata) < (p->strata >> 3) + 1;
        }
        for (int x = lo; x <= hi; x++) {
            int cv = cov[x];
            if (cv <= 0) continue;
            int k = 256;
            if (p->grain) k += ((tex((int)((x + p->ox) * gs), ty) - 128) * p->grain) >> 4;
            if (band) {
                int w = tex((int)((x + p->ox) * 0.05f), (int)((y + p->oy) * 0.05f));
                if (w > 110) k = k * 200 >> 8;
            }
            int r = (cr * k) >> 4, g = (cg * k) >> 4, b = (cb * k) >> 4;
            uint16_t col = dith(r, g, b, x, y);
            int a = cv >= 64 ? alpha : (cv * alpha) >> 6;
            if (a >= 256) row[x] = col;
            else row[x] = pu_blend(row[x], col, a >> 3);
        }
    }
}

/* --------------------------------------------------------------------------
 * Discs, rings, glows
 * -------------------------------------------------------------------------- */

void pu_disc(const pu_tgt_t *t, float cx, float cy, float r, uint32_t rgb, int alpha)
{
    int x0 = (int)floorf(cx - r - 1), x1 = (int)ceilf(cx + r + 1), y0 = (int)floorf(cy - r - 1),
        y1 = (int)ceilf(cy + r + 1);
    if (x0 < t->cx0) x0 = t->cx0;
    if (x1 > t->cx1) x1 = t->cx1;
    if (y0 < t->cy0) y0 = t->cy0;
    if (y1 > t->cy1) y1 = t->cy1;
    uint16_t c = pu_565(rgb);
    for (int y = y0; y < y1; y++) {
        uint16_t *row = t->px + (size_t)y * t->stride;
        float dy = y + 0.5f - cy;
        for (int x = x0; x < x1; x++) {
            float dx = x + 0.5f - cx;
            float d = sqrtf(dx * dx + dy * dy);
            float a = r + 0.5f - d;
            if (a <= 0) continue;
            int aa = a >= 1 ? alpha : (int)(a * alpha);
            row[x] = aa >= 256 ? c : pu_blend(row[x], c, aa >> 3);
        }
    }
}

void pu_ring(const pu_tgt_t *t, float cx, float cy, float r, float w, uint32_t rgb, int alpha)
{
    float ro = r + w * 0.5f;
    int x0 = (int)floorf(cx - ro - 1), x1 = (int)ceilf(cx + ro + 1), y0 = (int)floorf(cy - ro - 1),
        y1 = (int)ceilf(cy + ro + 1);
    if (x0 < t->cx0) x0 = t->cx0;
    if (x1 > t->cx1) x1 = t->cx1;
    if (y0 < t->cy0) y0 = t->cy0;
    if (y1 > t->cy1) y1 = t->cy1;
    uint16_t c = pu_565(rgb);
    for (int y = y0; y < y1; y++) {
        uint16_t *row = t->px + (size_t)y * t->stride;
        float dy = y + 0.5f - cy;
        for (int x = x0; x < x1; x++) {
            float dx = x + 0.5f - cx;
            float d = fabsf(sqrtf(dx * dx + dy * dy) - r);
            float a = w * 0.5f + 0.5f - d;
            if (a <= 0) continue;
            int aa = a >= 1 ? alpha : (int)(a * alpha);
            row[x] = aa >= 256 ? c : pu_blend(row[x], c, aa >> 3);
        }
    }
}

void pu_glow(const pu_tgt_t *t, float cx, float cy, float r, uint32_t rgb, int a0)
{
    int x0 = (int)floorf(cx - r), x1 = (int)ceilf(cx + r), y0 = (int)floorf(cy - r), y1 = (int)ceilf(cy + r);
    if (x0 < t->cx0) x0 = t->cx0;
    if (x1 > t->cx1) x1 = t->cx1;
    if (y0 < t->cy0) y0 = t->cy0;
    if (y1 > t->cy1) y1 = t->cy1;
    uint16_t c = pu_565(rgb);
    float ir2 = 1.0f / (r * r);
    for (int y = y0; y < y1; y++) {
        uint16_t *row = t->px + (size_t)y * t->stride;
        float dy = y + 0.5f - cy;
        for (int x = x0; x < x1; x++) {
            float dx = x + 0.5f - cx;
            float q = 1.0f - (dx * dx + dy * dy) * ir2;
            if (q <= 0) continue;
            int a = (int)(q * q * a0) + BAYER[y & 3][x & 3] / 2;
            if (a > 0) row[x] = pu_blend(row[x], c, a > 256 ? 32 : a >> 3);
        }
    }
}

/* --------------------------------------------------------------------------
 * Beams
 * -------------------------------------------------------------------------- */

static inline uint32_t rgb_k(int r, int g, int b)
{
    if (r < 0) r = 0;
    if (g < 0) g = 0;
    if (b < 0) b = 0;
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    return (uint32_t)(r << 16 | g << 8 | b);
}

/* the look of a beam at (u metres along, v -1..1 across: -1 is its upper side) */
static uint32_t beam_px(const pu_beam_style_t *s, float u, float v, int tx, int ty)
{
    uint32_t c = s->base;
    int r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255;
    float av = v < 0 ? -v : v;
    float k = 1.0f;
    switch (s->style) {
    case PU_ST_WOOD: {
        /* grain along the beam, darker edges, the light from above */
        int n = tex(tx, (int)(v * 9.0f) + 40);
        int st = tex((int)(u * 6.0f), (int)(v * 3.5f) + 7);
        k = 0.82f + (n - 128) * 0.0012f + (st > 150 ? -0.12f : 0.0f) - v * 0.14f;
        if (av > 0.78f) k -= 0.22f;
        break;
    }
    case PU_ST_STEEL: {
        /* an I-beam from the side: flanges top and bottom, the web between */
        if (av > 0.62f) k = v < 0 ? 1.18f : 0.78f;
        else k = 0.92f - v * 0.10f;
        if (av > 0.62f && av < 0.72f) k -= 0.25f;
        k += (tex(tx, ty) - 128) * 0.0008f;
        break;
    }
    case PU_ST_ROAD: {
        if (v < -0.55f) {
            /* asphalt, with its light kerb on top */
            r = 0x40; g = 0x43; b = 0x48;
            k = v < -0.85f ? 1.45f : 0.95f + (tex(tx, ty) - 128) * 0.002f;
        } else {
            /* the slab's face: concrete, its joint every metre and a half */
            r = 0xA8; g = 0xA3; b = 0x98;
            k = 1.02f - (v + 0.55f) * 0.22f + (tex(tx, ty) - 128) * 0.0015f;
            float f = u / 1.5f - floorf(u / 1.5f);
            if (f < 0.03f) k *= 0.72f;
            if (v > 0.72f) k *= 0.68f;
        }
        break;
    }
    case PU_ST_RAIL: {
        if (v < -0.62f) {
            /* the rail */
            r = 0xB8; g = 0xBC; b = 0xC2;
            k = v < -0.85f ? 1.25f : 0.85f;
        } else if (v < -0.18f) {
            /* sleepers on the ballast */
            float f = u / 0.6f - floorf(u / 0.6f);
            if (f < 0.55f) {
                r = 0x6A; g = 0x48; b = 0x2E;
                k = 0.95f + (tex(tx, ty) - 128) * 0.002f;
            } else {
                r = 0x7C; g = 0x76; b = 0x6C;
                k = 0.8f + (tex(tx * 3, ty * 3) - 128) * 0.004f;
            }
        } else {
            /* the girder under them */
            r = 0x5A; g = 0x63; b = 0x6E;
            k = 1.0f - (v + 0.18f) * 0.3f;
            float f = u / 1.0f - floorf(u / 1.0f);
            if (f < 0.05f) k *= 0.7f;
        }
        break;
    }
    case PU_ST_CABLE:
        k = 1.0f - v * 0.5f + (v < -0.3f ? 0.5f : 0.0f);
        break;
    case PU_ST_HYD: {
        float L = s->upm > 0 ? 1.0f : 1.0f;
        (void)L;
        if (u <= s->ext) {
            k = 1.15f - av * av * 0.6f - v * 0.15f;
        } else {
            if (av > 0.42f) return 0xFF000000u;     /* the rod is thinner: nothing here */
            r = 0xD8; g = 0xDC; b = 0xE0;
            k = 1.1f - av * 1.2f - v * 0.2f;
        }
        break;
    }
    case PU_ST_CONCRETE:
        k = 0.95f - v * 0.08f + (tex(tx, ty) - 128) * 0.0025f;
        if (av > 0.86f) k *= 0.75f;
        break;
    default:
        k = 1.05f - av * av * 0.4f - v * 0.1f;
        break;
    }
    uint32_t out = rgb_k((int)(r * k), (int)(g * k), (int)(b * k));
    if (s->tint_k > 0) out = pu_mix(out, s->tint, s->tint_k);
    if (s->ghost) out = pu_mix(out, 0xFFFFFF, 0.25f);
    return out;
}

void pu_beam(const pu_tgt_t *t, float x0, float y0, float x1, float y1, float hw, const pu_beam_style_t *s)
{
    tex_init();
    float dx = x1 - x0, dy = y1 - y0;
    float L = sqrtf(dx * dx + dy * dy);
    if (L < 0.5f) return;
    float tx = dx / L, ty = dy / L;
    /* the normal pointing up on the screen: v = -1 is the upper side */
    float nx = -ty, ny = tx;
    if (ny > 0 || (ny == 0 && nx > 0)) {
        nx = -nx;
        ny = -ny;
    }
    float ext = s->round ? hw : hw * 0.35f;
    float bow = s->bow;
    float reach = hw + fabsf(bow) + 1.5f;
    float bx0 = pu_minf(x0, x1) - reach - ext, bx1 = pu_maxf(x0, x1) + reach + ext;
    float by0 = pu_minf(y0, y1) - reach - ext, by1 = pu_maxf(y0, y1) + reach + ext;
    int ya = (int)floorf(by0), yb = (int)ceilf(by1);
    if (ya < t->cy0) ya = t->cy0;
    if (yb > t->cy1) yb = t->cy1;
    float upm = s->upm > 0 ? s->upm : 30.0f;
    float iupm = 1.0f / upm, ihw = 1.0f / hw;
    int alpha = s->alpha > 0 ? s->alpha : 256;
    for (int y = ya; y < yb; y++) {
        float py = y + 0.5f - y0;
        /* the columns where the beam can be on this row */
        float xa = bx0, xb = bx1;
        /* |(x - x0) nx + py ny| <= reach  and  -ext - 1 <= (x - x0) tx + py ty <= L + ext + 1 */
        if (fabsf(nx) > 1e-4f) {
            float c = py * ny;
            float e0 = (-reach - c) / nx, e1 = (reach - c) / nx;
            if (e0 > e1) {
                float q = e0;
                e0 = e1;
                e1 = q;
            }
            if (x0 + e0 > xa) xa = x0 + e0;
            if (x0 + e1 < xb) xb = x0 + e1;
        } else if (fabsf(py * ny) > reach) {
            continue;
        }
        if (fabsf(tx) > 1e-4f) {
            float c = py * ty;
            float e0 = (-ext - 1.0f - c) / tx, e1 = (L + ext + 1.0f - c) / tx;
            if (e0 > e1) {
                float q = e0;
                e0 = e1;
                e1 = q;
            }
            if (x0 + e0 > xa) xa = x0 + e0;
            if (x0 + e1 < xb) xb = x0 + e1;
        }
        int ia = (int)floorf(xa), ib = (int)ceilf(xb);
        if (ia < t->cx0) ia = t->cx0;
        if (ib > t->cx1) ib = t->cx1;
        uint16_t *row = t->px + (size_t)y * t->stride;
        for (int x = ia; x < ib; x++) {
            float px = x + 0.5f - x0;
            float u = px * tx + py * ty;
            float d = px * nx + py * ny;
            if (bow != 0 && u > 0 && u < L) {
                float q = u / L;
                d -= bow * 4.0f * q * (1 - q);
            }
            float a;
            if (s->round) {
                float uu = u < 0 ? -u : u > L ? u - L : 0;
                float dd = sqrtf(uu * uu + d * d);
                a = hw + 0.5f - dd;
            } else {
                a = hw + 0.5f - fabsf(d);
                float e = u < 0 ? u + ext + 0.5f : L + ext + 0.5f - u;
                if (e < a) a = e;
            }
            if (a <= 0) continue;
            float v = d * ihw;
            if (v < -1) v = -1;
            if (v > 1) v = 1;
            uint32_t c = beam_px(s, u * iupm, v, (int)(u * 0.7f), (int)(d * 0.7f) + 64);
            if (c & 0xFF000000u) continue;
            int aa = a >= 1 ? alpha : (int)(a * alpha);
            uint16_t col = pu_565(c);
            row[x] = aa >= 256 ? col : pu_blend(row[x], col, aa >> 3);
        }
    }
}

void pu_line(const pu_tgt_t *t, float x0, float y0, float x1, float y1, float hw, uint32_t rgb, int alpha)
{
    pu_beam_style_t s = { 0 };
    s.style = -1;
    s.base = rgb;
    s.round = true;
    s.alpha = alpha;
    /* flat colour: the default style shades a little across; keep it plain */
    float dx = x1 - x0, dy = y1 - y0;
    float L = sqrtf(dx * dx + dy * dy);
    if (L < 0.3f) {
        pu_disc(t, x0, y0, hw, rgb, alpha);
        return;
    }
    pu_beam(t, x0, y0, x1, y1, hw, &s);
}

void pu_cable(const pu_tgt_t *t, float x0, float y0, float x1, float y1, float sag, float hw, uint32_t rgb, int alpha)
{
    int n = sag > 2 ? 8 : 1;
    float px = x0, py = y0;
    for (int i = 1; i <= n; i++) {
        float q = (float)i / n;
        float x = x0 + (x1 - x0) * q, y = y0 + (y1 - y0) * q + sag * 4.0f * q * (1 - q);
        pu_line(t, px, py, x, y, hw, rgb, alpha);
        px = x;
        py = y;
    }
}

void pu_star(const pu_tgt_t *t, float x, float y, float r, uint32_t rgb, int alpha)
{
    float xy[20];
    for (int i = 0; i < 10; i++) {
        float a = -1.5707963f + i * 0.6283185f;
        float rr = (i & 1) ? r * 0.45f : r;
        xy[2 * i] = x + cosf(a) * rr;
        xy[2 * i + 1] = y + sinf(a) * rr;
    }
    pu_paint_t p = { 0 };
    p.c0 = rgb;
    p.c1 = pu_shade(rgb, 0.8f);
    p.y0 = y - r;
    p.y1 = y + r;
    p.alpha = alpha;
    pu_poly(t, xy, 10, &p);
}

void pu_copy(const pu_tgt_t *t, const uint16_t *src, int x0, int y0, int x1, int y1)
{
    if (x0 < t->cx0) x0 = t->cx0;
    if (x1 > t->cx1) x1 = t->cx1;
    if (y0 < t->cy0) y0 = t->cy0;
    if (y1 > t->cy1) y1 = t->cy1;
    if (x0 >= x1) return;
    for (int y = y0; y < y1; y++) {
        memcpy(t->px + (size_t)y * t->stride + x0, src + (size_t)y * t->stride + x0, sizeof(uint16_t) * (size_t)(x1 - x0));
    }
}
