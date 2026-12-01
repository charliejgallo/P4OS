/*
 * GOLFITO - drawing into a picture of RGB565 pixels (see gt_draw.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

#include "gt_draw.h"
#include "gt_fast.h"

#include <math.h>
#include <string.h>

void gt_dc_init(gt_dc_t *dc, gt_surf_t *dst)
{
    memset(dc, 0, sizeof *dc);
    dc->dst = dst;
    dc->cx1 = dst->w;
    dc->cy1 = dst->h;
}

static inline uint16_t mix565(uint16_t bg, uint16_t fg, int a)
{
    uint32_t f = ((uint32_t)fg | ((uint32_t)fg << 16)) & 0x07E0F81Fu;
    uint32_t b = ((uint32_t)bg | ((uint32_t)bg << 16)) & 0x07E0F81Fu;
    uint32_t k = (uint32_t)(a + 4) >> 3;
    uint32_t r = ((((f - b) * k) >> 5) + b) & 0x07E0F81Fu;
    return (uint16_t)(r | (r >> 16));
}

uint16_t gt_mix(uint16_t dst, uint32_t rgb, int a)
{
    if (a >= 255) return gt_rgb(rgb);
    if (a <= 0) return dst;
    return mix565(dst, gt_rgb(rgb), a);
}


uint16_t gt_add(uint16_t dst, uint32_t rgb, int a)
{
    if (a <= 0) return dst;
    uint32_t d = gt_unpack(dst);
    int r = (int)((d >> 16) & 255) + (int)((((rgb >> 16) & 255) * (uint32_t)a) >> 8);
    int g = (int)((d >> 8) & 255) + (int)((((rgb >> 8) & 255) * (uint32_t)a) >> 8);
    int b = (int)(d & 255) + (int)(((rgb & 255) * (uint32_t)a) >> 8);
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

uint16_t gt_mul(uint16_t dst, int k)
{
    uint32_t r = (dst >> 11) & 31, g = (dst >> 5) & 63, b = dst & 31;
    r = (r * (uint32_t)k) >> 8;
    g = (g * (uint32_t)k) >> 8;
    b = (b * (uint32_t)k) >> 8;
    if (r > 31) r = 31;
    if (g > 63) g = 63;
    if (b > 31) b = 31;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

uint32_t gt_lerp_rgb(uint32_t a, uint32_t b, int t)
{
    if (t <= 0) return a;
    if (t >= 255) return b;
    int r = (int)((a >> 16) & 255), g = (int)((a >> 8) & 255), bl = (int)(a & 255);
    r += ((((int)(b >> 16) & 255) - r) * t) >> 8;
    g += ((((int)(b >> 8) & 255) - g) * t) >> 8;
    bl += ((((int)b & 255) - bl) * t) >> 8;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl;
}

uint32_t gt_scale_rgb(uint32_t c, int k)
{
    int r = (int)(((c >> 16) & 255) * (uint32_t)k) >> 8;
    int g = (int)(((c >> 8) & 255) * (uint32_t)k) >> 8;
    int b = (int)((c & 255) * (uint32_t)k) >> 8;
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

/* the depth test: 255 seen, ghost alpha hidden, 0 skip */
static inline int ztest(const gt_dc_t *dc, int x, int y)
{
    if (!dc->z) return 255;
    int zx = x + dc->zox, zy = y + dc->zoy;
    if (zx < 0 || zy < 0 || zx >= dc->z->w || zy >= dc->z->h) return 255;
    int d = zy + dc->z->dep[(size_t)zy * dc->z->w + zx];
    if (d <= dc->zval) return 255;
    return dc->ghost;
}

static inline bool upd_ok(const gt_surf_t *s, int x, int y)
{
    return !s->upd || s->upd[(y >> GT_TILE_SH) * s->tw + (x >> GT_TILE_SH)];
}

static inline void put(gt_dc_t *dc, int x, int y, uint32_t rgb, int a)
{
    if (x < dc->cx0 || y < dc->cy0 || x >= dc->cx1 || y >= dc->cy1) return;
    if (!upd_ok(dc->dst, x, y)) return;
    int zt = ztest(dc, x, y);
    if (!zt) return;
    if (zt < 255) a = (a * zt) >> 8;
    gt_surf_t *s = dc->dst;
    int i = gt_idx(s, x, y);
    s->px[i] = gt_mix(s->px[i], rgb, a);
    if (dc->zwrite && zt == 255 && a > 128 && s->dep) {
        int d = dc->zval - y;
        s->dep[(size_t)y * s->w + x] = (uint8_t)(d < 0 ? 0 : (d > 255 ? 255 : d));
    }
}

static inline uint32_t mixu(uint32_t h, uint32_t v)
{
    h ^= v + 0x9E3779B9u + (h << 6) + (h >> 2);
    return h;
}

static inline uint32_t mixf(uint32_t h, float f)
{
    union {
        float f;
        uint32_t u;
    } c;
    c.f = f;
    return mixu(h, c.u);
}

static uint32_t sig_of(const gt_dc_t *dc, uint32_t id, const float *v, int n, uint32_t rgb, int a)
{
    uint32_t h = mixu(id * 0x85EBCA6Bu, rgb);
    h = mixu(h, (uint32_t)a);
    h = mixu(h, (uint32_t)dc->zval);
    h = mixu(h, (uint32_t)dc->ghost | (dc->z ? 0x100u : 0));
    for (int i = 0; i < n; i++) h = mixf(h, v[i]);
    return h;
}

void gt_rec_rect(gt_surf_t *s, int x0, int y0, int x1, int y1, uint32_t sig)
{
    if (!s->rec) return;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > s->w) x1 = s->w;
    if (y1 > s->h) y1 = s->h;
    if (x0 >= x1 || y0 >= y1) return;
    int tx0 = x0 / GT_TILE, tx1 = (x1 - 1) / GT_TILE, ty0 = y0 / GT_TILE, ty1 = (y1 - 1) / GT_TILE;
    for (int ty = ty0; ty <= ty1 && ty < s->th; ty++)
        for (int tx = tx0; tx <= tx1 && tx < s->tw; tx++) {
            uint32_t *r = &s->rec[ty * s->tw + tx];
            *r = mixu(*r, sig) | 1u;
        }
}

/* the drawing's box clipped; false: nothing to draw (and when recording,
 * the box is marked and nothing is drawn either) */
static bool clip_box(const gt_dc_t *dc, float x0, float y0, float x1, float y1, int *ix0, int *iy0, int *ix1, int *iy1)
{
    int a = (int)gt_floor(x0), b = (int)gt_floor(y0), c = (int)(-gt_floor(-(x1))) + 1, d = (int)(-gt_floor(-(y1))) + 1;
    if (a < dc->cx0) a = dc->cx0;
    if (b < dc->cy0) b = dc->cy0;
    if (c > dc->cx1) c = dc->cx1;
    if (d > dc->cy1) d = dc->cy1;
    *ix0 = a;
    *iy0 = b;
    *ix1 = c;
    *iy1 = d;
    if (a >= c || b >= d) return false;
    if (dc->dst->rec) {
        gt_rec_rect(dc->dst, a, b, c, d, dc->sig);
        return false;
    }
    if (dc->dst->upd) {
        /* nothing to do if none of its tiles is being drawn again */
        const gt_surf_t *s = dc->dst;
        int tx0 = a >> GT_TILE_SH, tx1 = (c - 1) >> GT_TILE_SH, ty0 = b >> GT_TILE_SH, ty1 = (d - 1) >> GT_TILE_SH;
        for (int ty = ty0; ty <= ty1; ty++)
            for (int tx = tx0; tx <= tx1; tx++)
                if (s->upd[ty * s->tw + tx]) return true;
        return false;
    }
    return true;
}

void gt_circle_fill(gt_dc_t *dc, float cx, float cy, float r, uint32_t rgb, int a)
{
    gt_ellipse_fill(dc, cx, cy, r, r, rgb, a);
}

void gt_ellipse_fill(gt_dc_t *dc, float cx, float cy, float rx, float ry, uint32_t rgb, int a)
{
    if (dc->dst->rec) dc->sig = sig_of(dc, 1, (const float[]){ cx, cy, rx, ry }, 4, rgb, a);
    int x0, y0, x1, y1;
    if (rx <= 0 || ry <= 0) return;
    if (!clip_box(dc, cx - rx - 1, cy - ry - 1, cx + rx + 1, cy + ry + 1, &x0, &y0, &x1, &y1)) return;
    float ix = 1.0f / rx, iy = 1.0f / ry, rm = rx < ry ? rx : ry;
    float in = 1.0f - 1.2f / rm;       /* inside this (squared, roughly) no edge */
    if (in < 0) in = 0;
    in *= in;
    for (int y = y0; y < y1; y++) {
        float dy = ((float)y + 0.5f - cy) * iy;
        float r2 = 1.0f - dy * dy;
        if (r2 <= -0.3f) continue;
        /* the row's span, then the soft edges only near its ends */
        float hx = r2 > 0 ? sqrtf(r2) * rx : 0;
        int xa = (int)gt_floor(cx - hx - 1.5f), xb = (int)(-gt_floor(-(cx + hx + 1.5f)));
        if (xa < x0) xa = x0;
        if (xb > x1) xb = x1;
        for (int x = xa; x < xb; x++) {
            float dx = ((float)x + 0.5f - cx) * ix;
            float q = dx * dx + dy * dy;
            if (q < in) {
                put(dc, x, y, rgb, a);
                continue;
            }
            if (q >= 1.3f) continue;
            float e = (1.0f - sqrtf(q)) * rm + 0.5f;
            if (e <= 0) continue;
            put(dc, x, y, rgb, e >= 1 ? a : (int)((float)a * e));
        }
    }
}

void gt_ellipse_shade(gt_dc_t *dc, float cx, float cy, float rx, float ry, int k, float soft)
{
    if (dc->dst->rec) dc->sig = sig_of(dc, 2, (const float[]){ cx, cy, rx, ry, soft }, 5, 0, k);
    int x0, y0, x1, y1;
    if (rx <= 0 || ry <= 0) return;
    if (!clip_box(dc, cx - rx, cy - ry, cx + rx, cy + ry, &x0, &y0, &x1, &y1)) return;
    gt_surf_t *s = dc->dst;
    for (int y = y0; y < y1; y++) {
        float dy = ((float)y + 0.5f - cy) / ry;
        for (int x = x0; x < x1; x++) {
            float dx = ((float)x + 0.5f - cx) / rx;
            float q = dx * dx + dy * dy;
            if (q >= 1.0f) continue;
            float e = (1.0f - q) / soft;
            if (e > 1) e = 1;
            int zt = ztest(dc, x, y);
            if (zt < 255 || !upd_ok(s, x, y)) continue;
            int kk = 256 - (int)((float)(256 - k) * e);
            int i = gt_idx(s, x, y);
            s->px[i] = gt_mul(s->px[i], kk);
        }
    }
}

void gt_ring(gt_dc_t *dc, float cx, float cy, float r, float thick, uint32_t rgb, int a)
{
    if (dc->dst->rec) dc->sig = sig_of(dc, 3, (const float[]){ cx, cy, r, thick }, 4, rgb, a);
    int x0, y0, x1, y1;
    float ro = r + thick * 0.5f + 1;
    if (!clip_box(dc, cx - ro, cy - ro, cx + ro, cy + ro, &x0, &y0, &x1, &y1)) return;
    float ht = thick * 0.5f;
    float ri = r - ht - 1;
    for (int y = y0; y < y1; y++) {
        float dy = (float)y + 0.5f - cy;
        float qo = ro * ro - dy * dy;
        if (qo <= 0) continue;
        float xo = sqrtf(qo);
        float xi = ri > 0 && ri * ri - dy * dy > 0 ? sqrtf(ri * ri - dy * dy) : -1.0f;
        /* the two pieces of the row the ring crosses (one if the hole misses it) */
        int seg[2][2];
        int ns = 0;
        if (xi < 0) {
            seg[0][0] = (int)gt_floor(cx - xo);
            seg[0][1] = (int)(-gt_floor(-(cx + xo))) + 1;
            ns = 1;
        } else {
            seg[0][0] = (int)gt_floor(cx - xo);
            seg[0][1] = (int)(-gt_floor(-(cx - xi))) + 1;
            seg[1][0] = (int)gt_floor(cx + xi);
            seg[1][1] = (int)(-gt_floor(-(cx + xo))) + 1;
            ns = 2;
        }
        for (int k = 0; k < ns; k++) {
            int xa = seg[k][0] < x0 ? x0 : seg[k][0], xb = seg[k][1] > x1 ? x1 : seg[k][1];
            for (int x = xa; x < xb; x++) {
                float dx = (float)x + 0.5f - cx;
                float d = fabsf(sqrtf(dx * dx + dy * dy) - r);
                float e = ht - d + 0.5f;
                if (e <= 0) continue;
                put(dc, x, y, rgb, e >= 1 ? a : (int)((float)a * e));
            }
        }
    }
}

void gt_line(gt_dc_t *dc, float x0, float y0, float x1, float y1, float w, uint32_t rgb, int a)
{
    if (dc->dst->rec) dc->sig = sig_of(dc, 4, (const float[]){ x0, y0, x1, y1, w }, 5, rgb, a);
    int bx0, by0, bx1, by1;
    float hw = w * 0.5f;
    float mnx = x0 < x1 ? x0 : x1, mxx = x0 > x1 ? x0 : x1;
    float mny = y0 < y1 ? y0 : y1, mxy = y0 > y1 ? y0 : y1;
    if (!clip_box(dc, mnx - hw - 1, mny - hw - 1, mxx + hw + 1, mxy + hw + 1, &bx0, &by0, &bx1, &by1)) return;
    float dx = x1 - x0, dy = y1 - y0;
    float l2 = dx * dx + dy * dy;
    float il = l2 > 0 ? 1.0f / l2 : 0;
    float len = sqrtf(l2);
    /* each row only where the thick line can be: around its x at that row */
    bool steep = fabsf(dy) > 0.5f;
    float half = steep ? (hw + 1.5f) * len / fabsf(dy) + 1.0f : 0;
    for (int y = by0; y < by1; y++) {
        float py = (float)y + 0.5f;
        int xa = bx0, xb = bx1;
        if (steep) {
            float xc = x0 + (py - y0) * dx / dy;
            int ca = (int)gt_floor(xc - half), cb = (int)(-gt_floor(-(xc + half))) + 1;
            if (ca > xa) xa = ca;
            if (cb < xb) xb = cb;
        }
        for (int x = xa; x < xb; x++) {
            float px = (float)x + 0.5f;
            float t = ((px - x0) * dx + (py - y0) * dy) * il;
            if (t < 0) t = 0;
            if (t > 1) t = 1;
            float ex = px - (x0 + dx * t), ey = py - (y0 + dy * t);
            float d2 = ex * ex + ey * ey;
            if (d2 > (hw + 0.5f) * (hw + 0.5f)) continue;
            float e = hw - sqrtf(d2) + 0.5f;
            if (e <= 0) continue;
            put(dc, x, y, rgb, e >= 1 ? a : (int)((float)a * e));
        }
    }
}

void gt_glow(gt_dc_t *dc, float cx, float cy, float r, uint32_t rgb, int a)
{
    if (dc->dst->rec) dc->sig = sig_of(dc, 5, (const float[]){ cx, cy, r }, 3, rgb, a);
    int x0, y0, x1, y1;
    if (!clip_box(dc, cx - r, cy - r, cx + r, cy + r, &x0, &y0, &x1, &y1)) return;
    gt_surf_t *s = dc->dst;
    float ir2 = 1.0f / (r * r);
    for (int y = y0; y < y1; y++) {
        float dy = (float)y + 0.5f - cy;
        for (int x = x0; x < x1; x++) {
            float dx = (float)x + 0.5f - cx;
            float q = 1.0f - (dx * dx + dy * dy) * ir2;
            if (q <= 0) continue;
            int zt = ztest(dc, x, y);
            if (!zt || !upd_ok(s, x, y)) continue;
            int aa = (int)((float)a * q * q);
            if (zt < 255) aa = (aa * zt) >> 8;
            int i = gt_idx(s, x, y);
            s->px[i] = gt_add(s->px[i], rgb, aa);
        }
    }
}

void gt_rect_fill(gt_dc_t *dc, int x0, int y0, int x1, int y1, uint32_t rgb, int a)
{
    if (x0 < dc->cx0) x0 = dc->cx0;
    if (y0 < dc->cy0) y0 = dc->cy0;
    if (x1 > dc->cx1) x1 = dc->cx1;
    if (y1 > dc->cy1) y1 = dc->cy1;
    if (dc->dst->rec) {
        dc->sig = sig_of(dc, 7, (const float[]){ (float)x0, (float)y0, (float)x1, (float)y1 }, 4, rgb, a);
        gt_rec_rect(dc->dst, x0, y0, x1, y1, dc->sig);
        return;
    }
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) put(dc, x, y, rgb, a);
}

static void poly_span(gt_dc_t *dc, const float *xy, int n, int y, float *xs, int *nx)
{
    float py = (float)y + 0.5f;
    int c = 0;
    for (int i = 0, j = n - 1; i < n; j = i, i++) {
        float yi = xy[2 * i + 1], yj = xy[2 * j + 1];
        if ((yi <= py && yj > py) || (yj <= py && yi > py)) {
            float t = (py - yi) / (yj - yi);
            if (c < 16) xs[c++] = xy[2 * i] + (xy[2 * j] - xy[2 * i]) * t;
        }
    }
    for (int i = 1; i < c; i++) {
        float v = xs[i];
        int k = i - 1;
        while (k >= 0 && xs[k] > v) {
            xs[k + 1] = xs[k];
            k--;
        }
        xs[k + 1] = v;
    }
    *nx = c;
}

void gt_poly_grad(gt_dc_t *dc, const float *xy, int n, uint32_t top, uint32_t bot, float y_top, float y_bot, int a)
{
    float mny = 1e9f, mxy = -1e9f;
    for (int i = 0; i < n; i++) {
        if (xy[2 * i + 1] < mny) mny = xy[2 * i + 1];
        if (xy[2 * i + 1] > mxy) mxy = xy[2 * i + 1];
    }
    int y0 = (int)gt_floor(mny), y1 = (int)(-gt_floor(-(mxy))) + 1;
    if (y0 < dc->cy0) y0 = dc->cy0;
    if (y1 > dc->cy1) y1 = dc->cy1;
    if (dc->dst->rec) {
        float mnx = 1e9f, mxx = -1e9f;
        for (int i = 0; i < n; i++) {
            if (xy[2 * i] < mnx) mnx = xy[2 * i];
            if (xy[2 * i] > mxx) mxx = xy[2 * i];
        }
        int xa = (int)gt_floor(mnx) - 1, xb = (int)(-gt_floor(-(mxx))) + 2;
        if (xa < dc->cx0) xa = dc->cx0;
        if (xb > dc->cx1) xb = dc->cx1;
        uint32_t h = sig_of(dc, 8, (const float[]){ y_top, y_bot }, 2, top ^ (bot << 1), a);
        for (int i = 0; i < 2 * n; i++) h = mixf(h, xy[i]);
        gt_rec_rect(dc->dst, xa, y0, xb, y1, h);
        return;
    }
    float span = y_bot - y_top;
    for (int y = y0; y < y1; y++) {
        float xs[16];
        int c;
        poly_span(dc, xy, n, y, xs, &c);
        int t = span != 0 ? (int)(((float)y - y_top) / span * 255.0f) : 0;
        uint32_t col = gt_lerp_rgb(top, bot, t);
        for (int k = 0; k + 1 < c; k += 2) {
            float xa = xs[k], xb = xs[k + 1];
            int ia = (int)gt_floor(xa + 0.5f), ib = (int)gt_floor(xb + 0.5f);
            if (ia < dc->cx0) ia = dc->cx0;
            if (ib > dc->cx1) ib = dc->cx1;
            for (int x = ia; x < ib; x++) put(dc, x, y, col, a);
            /* soft ends */
            float fa = (float)ia - (xa - 0.5f), fb = xb + 0.5f - (float)ib;
            if (ia - 1 >= dc->cx0 && fa > 0 && fa < 1) put(dc, ia - 1, y, col, (int)((float)a * fa));
            if (ib < dc->cx1 && fb > 0 && fb < 1) put(dc, ib, y, col, (int)((float)a * fb));
        }
    }
}

void gt_poly_fill(gt_dc_t *dc, const float *xy, int n, uint32_t rgb, int a)
{
    gt_poly_grad(dc, xy, n, rgb, rgb, 0, 1, a);
}

void gt_sphere(gt_dc_t *dc, float cx, float cy, float r, uint32_t rgb, int a)
{
    if (dc->dst->rec) dc->sig = sig_of(dc, 6, (const float[]){ cx, cy, r }, 3, rgb, a);
    int x0, y0, x1, y1;
    if (!clip_box(dc, cx - r - 1, cy - r - 1, cx + r + 1, cy + r + 1, &x0, &y0, &x1, &y1)) return;
    float ir = 1.0f / r;
    const float lx = -0.45f, ly = -0.55f, lz = 0.70f;
    for (int y = y0; y < y1; y++) {
        float ny = ((float)y + 0.5f - cy) * ir;
        for (int x = x0; x < x1; x++) {
            float nx = ((float)x + 0.5f - cx) * ir;
            float q = nx * nx + ny * ny;
            if (q >= 1.15f) continue;
            float e = (1.0f - sqrtf(q)) * r + 0.5f;
            if (e <= 0) continue;
            float nz = q < 1 ? sqrtf(1.0f - q) : 0;
            float dif = nx * lx + ny * ly + nz * lz;
            if (dif < 0) dif = 0;
            float sh = 0.38f + 0.78f * dif;
            /* the reflected light */
            float rz = 2 * dif * nz - lz;
            float spec = rz > 0 ? rz * rz * rz * rz : 0;
            spec = spec * spec * spec;
            int k = (int)(sh * 256.0f);
            uint32_t c = gt_scale_rgb(rgb, k);
            if (spec > 0.02f) c = gt_lerp_rgb(c, 0xFFFFFF, (int)(spec * 235.0f));
            /* a darker rim, the ground's light from below */
            if (q > 0.72f) c = gt_lerp_rgb(c, gt_scale_rgb(rgb, 90), (int)((q - 0.72f) * 420.0f));
            put(dc, x, y, c, e >= 1 ? a : (int)((float)a * e));
        }
    }
}

void gt_blit_argb(gt_dc_t *dc, int x, int y, int w, int h, const uint32_t *argb, int opa)
{
    gt_surf_t *s = dc->dst;
    if (s->rec) {
        uint32_t sg = mixu(mixu(mixu(9u, (uint32_t)(uintptr_t)argb), (uint32_t)opa), (uint32_t)(x * 65536 + y));
        gt_rec_rect(s, x, y, x + w, y + h, sg);
        return;
    }
    for (int j = 0; j < h; j++) {
        int yy = y + j;
        if (yy < dc->cy0 || yy >= dc->cy1) continue;
        const uint32_t *row = argb + (size_t)j * w;
        for (int i = 0; i < w; i++) {
            int xx = x + i;
            if (xx < dc->cx0 || xx >= dc->cx1) continue;
            uint32_t p = row[i];
            int al = (int)(p >> 24);
            if (!al || !upd_ok(s, xx, yy)) continue;
            al = (al * opa) >> 8;
            int k = gt_idx(s, xx, yy);
            s->px[k] = gt_mix(s->px[k], p & 0xFFFFFF, al);
        }
    }
}

void gt_blit_565a(gt_dc_t *dc, int x, int y, int w, int h, const uint16_t *px, const uint8_t *al, const int16_t *span, int opa)
{
    gt_surf_t *s = dc->dst;
    if (s->rec) {
        uint32_t sg = mixu(mixu(mixu(10u, (uint32_t)(uintptr_t)px), (uint32_t)opa), (uint32_t)(x * 65536 + y));
        sg = mixu(sg, dc->sig);
        gt_rec_rect(s, x > dc->cx0 ? x : dc->cx0, y > dc->cy0 ? y : dc->cy0, x + w < dc->cx1 ? x + w : dc->cx1,
                    y + h < dc->cy1 ? y + h : dc->cy1, sg);
        return;
    }
    int k = opa >= 255 ? 256 : opa;
    for (int j = 0; j < h; j++) {
        int yy = y + j;
        if (yy < dc->cy0 || yy >= dc->cy1) continue;
        int i0 = span ? span[2 * j] : 0, i1 = span ? span[2 * j + 1] : w;
        if (i0 >= i1) continue;
        const uint16_t *row = px + (size_t)j * w;
        const uint8_t *ar = al + (size_t)j * w;
        int idx = gt_idx(s, x + i0, yy);
        for (int i = i0; i < i1; i++, idx += s->sx) {
            int xx = x + i;
            if (xx < dc->cx0 || xx >= dc->cx1) continue;
            int a = ar[i];
            if (!a || !upd_ok(s, xx, yy)) continue;
            if (k < 256) a = (a * k) >> 8;
            s->px[idx] = a >= 250 ? row[i] : mix565(s->px[idx], row[i], a);
        }
    }
}
