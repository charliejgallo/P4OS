/*
 * PAREJAS - drawing (see mt_gfx.h)
 */
#include "mt_gfx.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN) && !defined(MT_HARNESS)
#include "esp_heap_caps.h"
#define PS_MALLOC(n) heap_caps_malloc((n), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define PS_FREE(p)   heap_caps_free(p)
#else
#define PS_MALLOC(n) malloc(n)
#define PS_FREE(p)   free(p)
#endif

/* lvgl.h does not bring the image cache's header (it lives in
 * misc/cache/instance/), but the function is in the firmware's table. */
extern void lv_image_cache_drop(const void *src);

#define DEG 0.017453293f

static inline float mnf(float a, float b) { return a < b ? a : b; }
static inline float mxf(float a, float b) { return a > b ? a : b; }
static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

/* Big buffers go to PSRAM, always (the internal RAM is the system's). */
static void *ps_alloc(size_t n)
{
    void *p = PS_MALLOC(n);
    if (p) {
        memset(p, 0, n);
    }
    return p;
}

/* -------------------------------------------------------------------------- */
/* Canvas                                                                      */

bool mt_cv_init(mt_cv_t *c, int w, int h)
{
    memset(c, 0, sizeof(*c));
    c->px = ps_alloc((size_t)w * h * 4);
    if (!c->px) {
        return false;
    }
    c->w = w;
    c->h = h;
    c->opa = 1.0f;
    c->c1 = c->c2 = 0xFFFFFF;
    mt_clip_off(c);
    return true;
}

void mt_clip(mt_cv_t *c, int x0, int y0, int x1, int y1)
{
    c->cx0 = x0 < 0 ? 0 : x0;
    c->cy0 = y0 < 0 ? 0 : y0;
    c->cx1 = x1 > c->w ? c->w : x1;
    c->cy1 = y1 > c->h ? c->h : y1;
}

void mt_clip_off(mt_cv_t *c)
{
    c->cx0 = c->cy0 = 0;
    c->cx1 = c->w;
    c->cy1 = c->h;
}

void mt_cv_free(mt_cv_t *c)
{
    if (c->px) {
        PS_FREE(c->px);
    }
    c->px = NULL;
}

void mt_col(mt_cv_t *c, uint32_t rgb)
{
    c->c1 = c->c2 = rgb;
    c->grad = false;
}

void mt_grad(mt_cv_t *c, uint32_t top, uint32_t bottom, float y0, float y1)
{
    c->c1 = top;
    c->c2 = bottom;
    c->gy0 = y0;
    c->gy1 = y1 > y0 + 1 ? y1 : y0 + 1;
    c->grad = true;
}

void mt_opa(mt_cv_t *c, float opa)
{
    c->opa = clampf(opa, 0, 1);
}

typedef float (*sdf_fn)(float x, float y, const void *ctx);

/* The heart of the painter: every pixel of the box gets the brush with the
 * coverage that its distance to the edge gives. 'soft' is the width of the
 * transition in pixels (1 = anti-aliasing). */
static void fill(mt_cv_t *c, float bx0, float by0, float bx1, float by1,
                 sdf_fn f, const void *ctx, float soft)
{
    int x0 = (int)floorf(bx0 - soft - 1), y0 = (int)floorf(by0 - soft - 1);
    int x1 = (int)ceilf(bx1 + soft + 1), y1 = (int)ceilf(by1 + soft + 1);
    if (x0 < c->cx0) x0 = c->cx0;
    if (y0 < c->cy0) y0 = c->cy0;
    if (x1 > c->cx1) x1 = c->cx1;
    if (y1 > c->cy1) y1 = c->cy1;
    if (x0 >= x1 || y0 >= y1 || c->opa <= 0) {
        return;
    }
    float inv = 1.0f / soft;
    int r1 = (c->c1 >> 16) & 255, g1 = (c->c1 >> 8) & 255, b1 = c->c1 & 255;
    int r2 = (c->c2 >> 16) & 255, g2 = (c->c2 >> 8) & 255, b2 = c->c2 & 255;
    for (int y = y0; y < y1; y++) {
        float fy = (float)y + 0.5f;
        int r = r1, g = g1, b = b1;
        if (c->grad) {
            float t = clampf((fy - c->gy0) / (c->gy1 - c->gy0), 0, 1);
            r = r1 + (int)((float)(r2 - r1) * t);
            g = g1 + (int)((float)(g2 - g1) * t);
            b = b1 + (int)((float)(b2 - b1) * t);
        }
        uint8_t *p = c->px + ((size_t)y * c->w + x0) * 4;
        for (int x = x0; x < x1; x++, p += 4) {
            float d = f((float)x + 0.5f, fy, ctx);
            float cov = 0.5f - d * inv;
            if (cov <= 0) {
                continue;
            }
            if (cov > 1) {
                cov = 1;
            } else if (soft > 1.5f) {
                cov = cov * cov * (3 - 2 * cov);
            }
            int a = (int)(cov * c->opa * 255.0f + 0.5f);
            if (a <= 0) {
                continue;
            }
            int sr = r * a / 255, sg = g * a / 255, sb = b * a / 255;
            if (c->under) {
                int k = 255 - p[3];
                p[0] = (uint8_t)(p[0] + sr * k / 255);
                p[1] = (uint8_t)(p[1] + sg * k / 255);
                p[2] = (uint8_t)(p[2] + sb * k / 255);
                p[3] = (uint8_t)(p[3] + a * k / 255);
            } else {
                int k = 255 - a;
                p[0] = (uint8_t)(sr + p[0] * k / 255);
                p[1] = (uint8_t)(sg + p[1] * k / 255);
                p[2] = (uint8_t)(sb + p[2] * k / 255);
                p[3] = (uint8_t)(a + p[3] * k / 255);
            }
        }
    }
}

/* ---- distance functions ---- */

typedef struct { float cx, cy, r, w; } circ_t;

static float sd_circle(float x, float y, const void *v)
{
    const circ_t *k = v;
    float dx = x - k->cx, dy = y - k->cy;
    return sqrtf(dx * dx + dy * dy) - k->r;
}

static float sd_ring(float x, float y, const void *v)
{
    const circ_t *k = v;
    float dx = x - k->cx, dy = y - k->cy;
    return fabsf(sqrtf(dx * dx + dy * dy) - k->r) - k->w * 0.5f;
}

typedef struct { float cx, cy, hw, hh, r, cs, sn, w; } box_t;

static inline void to_local(const box_t *k, float x, float y, float *lx, float *ly)
{
    float dx = x - k->cx, dy = y - k->cy;
    *lx = dx * k->cs + dy * k->sn;
    *ly = -dx * k->sn + dy * k->cs;
}

static float sd_rrect_raw(const box_t *k, float lx, float ly)
{
    float qx = fabsf(lx) - (k->hw - k->r), qy = fabsf(ly) - (k->hh - k->r);
    float ox = mxf(qx, 0), oy = mxf(qy, 0);
    return sqrtf(ox * ox + oy * oy) + mnf(mxf(qx, qy), 0) - k->r;
}

static float sd_rrect(float x, float y, const void *v)
{
    const box_t *k = v;
    float lx, ly;
    to_local(k, x, y, &lx, &ly);
    return sd_rrect_raw(k, lx, ly);
}

static float sd_rrect_line(float x, float y, const void *v)
{
    const box_t *k = v;
    float lx, ly;
    to_local(k, x, y, &lx, &ly);
    return fabsf(sd_rrect_raw(k, lx, ly)) - k->w * 0.5f;
}

/* Not exact away from the edge, but right at it, which is all the
 * anti-aliasing needs (the usual gradient approximation). */
static float sd_ellipse(float x, float y, const void *v)
{
    const box_t *k = v;
    float lx, ly;
    to_local(k, x, y, &lx, &ly);
    float ax = lx / k->hw, ay = ly / k->hh;
    float k0 = sqrtf(ax * ax + ay * ay);
    float bx = lx / (k->hw * k->hw), by = ly / (k->hh * k->hh);
    float k1 = sqrtf(bx * bx + by * by);
    if (k1 < 1e-6f) {
        return -mnf(k->hw, k->hh);
    }
    return k0 * (k0 - 1.0f) / k1;
}

typedef struct { float x1, y1, x2, y2, w; } seg_t;

static float seg_dist(float x, float y, float x1, float y1, float x2, float y2)
{
    float px = x - x1, py = y - y1, bx = x2 - x1, by = y2 - y1;
    float bb = bx * bx + by * by;
    float h = bb > 0 ? clampf((px * bx + py * by) / bb, 0, 1) : 0;
    float dx = px - bx * h, dy = py - by * h;
    return sqrtf(dx * dx + dy * dy);
}

static float sd_line(float x, float y, const void *v)
{
    const seg_t *k = v;
    return seg_dist(x, y, k->x1, k->y1, k->x2, k->y2) - k->w * 0.5f;
}

typedef struct { float cx, cy, r, w, a0, span; float ex0, ey0, ex1, ey1; } arc_t;

static float sd_arc(float x, float y, const void *v)
{
    const arc_t *k = v;
    float dx = x - k->cx, dy = y - k->cy;
    float a = atan2f(dy, dx) / DEG - k->a0;
    while (a < 0) a += 360.0f;
    while (a >= 360.0f) a -= 360.0f;
    if (a <= k->span) {
        return fabsf(sqrtf(dx * dx + dy * dy) - k->r) - k->w * 0.5f;
    }
    float d0x = x - k->ex0, d0y = y - k->ey0, d1x = x - k->ex1, d1y = y - k->ey1;
    return sqrtf(mnf(d0x * d0x + d0y * d0y, d1x * d1x + d1y * d1y)) - k->w * 0.5f;
}

typedef struct { const float *xy; int n; } poly_t;

/* Distance to the nearest edge, negative inside by the even-odd rule. */
static float sd_poly(float x, float y, const void *v)
{
    const poly_t *k = v;
    float best = 1e30f;
    bool inside = false;
    for (int i = 0, j = k->n - 1; i < k->n; j = i++) {
        float xi = k->xy[2 * i], yi = k->xy[2 * i + 1];
        float xj = k->xy[2 * j], yj = k->xy[2 * j + 1];
        float ex = xj - xi, ey = yj - yi, wx = x - xi, wy = y - yi;
        float ee = ex * ex + ey * ey;
        float h = ee > 0 ? clampf((wx * ex + wy * ey) / ee, 0, 1) : 0;
        float bx = wx - ex * h, by = wy - ey * h;
        float d = bx * bx + by * by;
        if (d < best) best = d;
        if ((yi > y) != (yj > y) && x < xi + (y - yi) * ex / ey) {
            inside = !inside;
        }
    }
    float d = sqrtf(best);
    return inside ? -d : d;
}

/* ---- shapes ---- */

void mt_circle(mt_cv_t *c, float cx, float cy, float r)
{
    circ_t k = { cx, cy, r, 0 };
    fill(c, cx - r, cy - r, cx + r, cy + r, sd_circle, &k, 1);
}

void mt_ring(mt_cv_t *c, float cx, float cy, float r, float width)
{
    circ_t k = { cx, cy, r, width };
    float e = r + width;
    fill(c, cx - e, cy - e, cx + e, cy + e, sd_ring, &k, 1);
}

static box_t make_box(float cx, float cy, float w, float h, float r, float rot)
{
    box_t k = { cx, cy, w * 0.5f, h * 0.5f, 0, cosf(rot * DEG), sinf(rot * DEG), 0 };
    float m = mnf(k.hw, k.hh);
    k.r = clampf(r, 0, m);
    return k;
}

static void box_bounds(const box_t *k, float pad, float *x0, float *y0, float *x1, float *y1)
{
    float ex = fabsf(k->hw * k->cs) + fabsf(k->hh * k->sn) + pad;
    float ey = fabsf(k->hw * k->sn) + fabsf(k->hh * k->cs) + pad;
    *x0 = k->cx - ex;
    *x1 = k->cx + ex;
    *y0 = k->cy - ey;
    *y1 = k->cy + ey;
}

void mt_ellipse(mt_cv_t *c, float cx, float cy, float rx, float ry, float rot)
{
    box_t k = make_box(cx, cy, 2 * rx, 2 * ry, 0, rot);
    float x0, y0, x1, y1;
    box_bounds(&k, 0, &x0, &y0, &x1, &y1);
    fill(c, x0, y0, x1, y1, sd_ellipse, &k, 1);
}

void mt_rrect(mt_cv_t *c, float cx, float cy, float w, float h, float r, float rot)
{
    box_t k = make_box(cx, cy, w, h, r, rot);
    float x0, y0, x1, y1;
    box_bounds(&k, 0, &x0, &y0, &x1, &y1);
    fill(c, x0, y0, x1, y1, sd_rrect, &k, 1);
}

void mt_rrect_line(mt_cv_t *c, float cx, float cy, float w, float h, float r, float width)
{
    box_t k = make_box(cx, cy, w, h, r, 0);
    k.w = width;
    float x0, y0, x1, y1;
    box_bounds(&k, width, &x0, &y0, &x1, &y1);
    fill(c, x0, y0, x1, y1, sd_rrect_line, &k, 1);
}

void mt_soft_rrect(mt_cv_t *c, float cx, float cy, float w, float h, float r, float blur)
{
    box_t k = make_box(cx, cy, w, h, r, 0);
    float x0, y0, x1, y1;
    box_bounds(&k, blur, &x0, &y0, &x1, &y1);
    fill(c, x0, y0, x1, y1, sd_rrect, &k, blur < 1 ? 1 : blur);
}

void mt_line(mt_cv_t *c, float x1, float y1, float x2, float y2, float width)
{
    seg_t k = { x1, y1, x2, y2, width };
    float e = width * 0.5f;
    fill(c, mnf(x1, x2) - e, mnf(y1, y2) - e, mxf(x1, x2) + e, mxf(y1, y2) + e, sd_line, &k, 1);
}

void mt_arc(mt_cv_t *c, float cx, float cy, float r, float width, float a0, float a1)
{
    arc_t k;
    k.cx = cx;
    k.cy = cy;
    k.r = r;
    k.w = width;
    k.a0 = a0;
    k.span = a1 - a0;
    while (k.span < 0) k.span += 360.0f;
    k.ex0 = cx + cosf(a0 * DEG) * r;
    k.ey0 = cy + sinf(a0 * DEG) * r;
    k.ex1 = cx + cosf(a1 * DEG) * r;
    k.ey1 = cy + sinf(a1 * DEG) * r;
    float e = r + width;
    fill(c, cx - e, cy - e, cx + e, cy + e, sd_arc, &k, 1);
}

void mt_poly(mt_cv_t *c, const float *xy, int n)
{
    if (n < 3) {
        return;
    }
    float x0 = xy[0], x1 = xy[0], y0 = xy[1], y1 = xy[1];
    for (int i = 1; i < n; i++) {
        x0 = mnf(x0, xy[2 * i]);
        x1 = mxf(x1, xy[2 * i]);
        y0 = mnf(y0, xy[2 * i + 1]);
        y1 = mxf(y1, xy[2 * i + 1]);
    }
    poly_t k = { xy, n };
    fill(c, x0, y0, x1, y1, sd_poly, &k, 1);
}

void mt_tri(mt_cv_t *c, float x1, float y1, float x2, float y2, float x3, float y3)
{
    float xy[6] = { x1, y1, x2, y2, x3, y3 };
    mt_poly(c, xy, 3);
}

void mt_star(mt_cv_t *c, float cx, float cy, float r_out, float r_in, int points, float rot)
{
    float xy[2 * 24];
    if (points > 12) points = 12;
    int n = points * 2;
    for (int i = 0; i < n; i++) {
        float a = (rot - 90.0f + 180.0f * (float)i / (float)points) * DEG;
        float r = (i & 1) ? r_in : r_out;
        xy[2 * i] = cx + cosf(a) * r;
        xy[2 * i + 1] = cy + sinf(a) * r;
    }
    mt_poly(c, xy, n);
}

/* The classic parametric heart, 'size' wide. */
void mt_heart(mt_cv_t *c, float cx, float cy, float size)
{
    float xy[2 * 48];
    float k = size / 34.0f;
    for (int i = 0; i < 48; i++) {
        float t = 6.2831853f * (float)i / 48.0f;
        float s = sinf(t);
        xy[2 * i] = cx + 16.0f * s * s * s * k;
        xy[2 * i + 1] = cy - (13.0f * cosf(t) - 5.0f * cosf(2 * t) - 2.0f * cosf(3 * t) - cosf(4 * t)) * k
                        - 1.5f * k;
    }
    mt_poly(c, xy, 48);
}

typedef struct { float cx, cy, r, ox, oy, r2; } cres_t;

static float sd_crescent(float x, float y, const void *v)
{
    const cres_t *k = v;
    float dx = x - k->cx, dy = y - k->cy;
    float d1 = sqrtf(dx * dx + dy * dy) - k->r;
    float ex = dx - k->ox, ey = dy - k->oy;
    float d2 = k->r2 - sqrtf(ex * ex + ey * ey);
    return mxf(d1, d2);
}

void mt_crescent(mt_cv_t *c, float cx, float cy, float r, float ox, float oy, float r2)
{
    cres_t k = { cx, cy, r, ox, oy, r2 };
    fill(c, cx - r, cy - r, cx + r, cy + r, sd_crescent, &k, 1);
}

void mt_clip_rrect(mt_cv_t *c, float cx, float cy, float w, float h, float r)
{
    box_t k = make_box(cx, cy, w, h, r, 0);
    for (int y = 0; y < c->h; y++) {
        uint8_t *p = c->px + (size_t)y * c->w * 4;
        for (int x = 0; x < c->w; x++, p += 4) {
            if (!p[3]) {
                continue;
            }
            float d = sd_rrect_raw(&k, (float)x + 0.5f - cx, (float)y + 0.5f - cy);
            float cov = 0.5f - d;
            if (cov >= 1) {
                continue;
            }
            if (cov <= 0) {
                p[0] = p[1] = p[2] = p[3] = 0;
                continue;
            }
            int a = (int)(cov * 256.0f);
            p[0] = (uint8_t)(p[0] * a >> 8);
            p[1] = (uint8_t)(p[1] * a >> 8);
            p[2] = (uint8_t)(p[2] * a >> 8);
            p[3] = (uint8_t)(p[3] * a >> 8);
        }
    }
}

/* -------------------------------------------------------------------------- */
/* Images                                                                      */

bool mt_img_alloc(mt_img_t *im, int w, int h)
{
    memset(im, 0, sizeof(*im));
    size_t bytes = (size_t)w * h * 3;
    im->data = ps_alloc(bytes);
    if (!im->data) {
        return false;
    }
    im->w = w;
    im->h = h;
    im->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    im->dsc.header.cf = LV_COLOR_FORMAT_RGB565A8;
    im->dsc.header.w = (uint32_t)w;
    im->dsc.header.h = (uint32_t)h;
    im->dsc.header.stride = (uint32_t)(w * 2);
    im->dsc.data = im->data;
    im->dsc.data_size = (uint32_t)bytes;
    return true;
}

void mt_img_free(mt_img_t *im)
{
    if (im->data) {
        /* LVGL's cache is keyed by the descriptor's address: an entry left
         * behind would point at freed memory. */
        lv_image_cache_drop(&im->dsc);
        PS_FREE(im->data);
    }
    memset(im, 0, sizeof(*im));
}

void mt_img_touch(mt_img_t *im)
{
    if (im->data) {
        lv_image_cache_drop(&im->dsc);
    }
}

void mt_img_from_cv(mt_img_t *im, const mt_cv_t *c)
{
    int n = im->w * im->h;
    if (c->w != im->w || c->h != im->h) {
        return;
    }
    uint16_t *col = (uint16_t *)im->data;
    uint8_t *alpha = im->data + (size_t)n * 2;
    const uint8_t *p = c->px;
    for (int i = 0; i < n; i++, p += 4) {
        int a = p[3];
        alpha[i] = (uint8_t)a;
        if (!a) {
            col[i] = 0;
            continue;
        }
        int r = p[0], g = p[1], b = p[2];
        if (a < 255) {
            r = r * 255 / a;
            g = g * 255 / a;
            b = b * 255 / a;
            if (r > 255) r = 255;
            if (g > 255) g = 255;
            if (b > 255) b = 255;
        }
        col[i] = (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
    }
    mt_img_touch(im);
}

/* -------------------------------------------------------------------------- */
/* The flip                                                                    */

/* A 565 colour times k/256. */
static inline uint16_t shade565(uint16_t c, int k)
{
    int r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
    r = r * k >> 8;
    g = g * k >> 8;
    b = b * k >> 8;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

void mt_warp(mt_img_t *dst, const mt_img_t *a, const mt_img_t *b, int ma,
             int cw, int ch, float theta, float lift, float scale, float shade)
{
    int dw = dst->w, dh = dst->h, n = dw * dh;
    uint16_t *dc = (uint16_t *)dst->data;
    uint8_t *da = dst->data + (size_t)n * 2;
    memset(da, 0, (size_t)n);

    float cx = (float)dw * 0.5f, cy = (float)dh * 0.5f;
    float cs = cosf(theta), sn = sinf(theta);
    float W = (float)cw, H = (float)ch;

    /* The shadow: as wide as the card looks, further down and softer the
     * higher the card is. Painted straight into the alpha plane, black. */
    {
        float sw = W * mxf(fabsf(cs), 0.08f) * scale, sh = H * scale;
        float blur = W * (0.035f + 0.07f * lift);
        float ox = W * 0.03f * lift, oy = H * (0.025f + 0.07f * lift);
        float opa = 0.42f - 0.14f * lift;
        box_t k = make_box(cx + ox, cy + oy, sw, sh, W * 0.09f, 0);
        int x0 = (int)(cx + ox - sw * 0.5f - blur - 1), x1 = (int)(cx + ox + sw * 0.5f + blur + 2);
        int y0 = (int)(cy + oy - sh * 0.5f - blur - 1), y1 = (int)(cy + oy + sh * 0.5f + blur + 2);
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > dw) x1 = dw;
        if (y1 > dh) y1 = dh;
        float inv = 1.0f / blur;
        for (int y = y0; y < y1; y++) {
            for (int x = x0; x < x1; x++) {
                float d = sd_rrect_raw(&k, (float)x + 0.5f - k.cx, (float)y + 0.5f - k.cy);
                float t = 0.5f - d * inv;
                if (t <= 0) continue;
                if (t > 1) t = 1;
                t = t * t * (3 - 2 * t);
                int i = y * dw + x;
                da[i] = (uint8_t)(t * opa * 255.0f);
                dc[i] = 0;
            }
        }
    }

    /* The card. A point u across the card (0 at the axis) turns to
     * x = u cos, z = u sin, and is seen from a camera D away: x' = x D / (D + z).
     * For every column x' of the picture, solve for u, and the column is the
     * card's column u, as tall as its depth allows. */
    const mt_img_t *src = cs >= 0 ? a : b;
    float flipx = cs >= 0 ? 1.0f : -1.0f;
    if (!src || !src->data) {
        return;
    }
    float D = W * 2.4f;
    float hw = W * 0.5f;
    float xa = scale * hw * cs * D / (D + hw * sn);
    float xb = scale * -hw * cs * D / (D - hw * sn);
    int c0 = (int)floorf(cx + mnf(xa, xb)), c1 = (int)ceilf(cx + mxf(xa, xb));
    if (c0 < 0) c0 = 0;
    if (c1 > dw) c1 = dw;

    int sw = src->w, sn_ = src->w * src->h;
    const uint16_t *sc = (const uint16_t *)src->data;
    const uint8_t *sa = src->data + (size_t)sn_ * 2;
    int sh_base = (int)(shade * 256.0f);

    for (int x = c0; x < c1; x++) {
        float xp = (float)x + 0.5f - cx;
        float den = scale * cs * D - xp * sn;
        if (fabsf(den) < 1e-4f) continue;
        float u = xp * D / den;
        if (u < -hw || u > hw) continue;
        float k = scale * D / (D + u * sn);
        int su = ma + (int)(hw + u * flipx);
        if (su < ma) su = ma;
        if (su >= ma + cw) su = ma + cw - 1;
        float hh = H * 0.5f * k;
        int r0 = (int)floorf(cy - hh), r1 = (int)ceilf(cy + hh);
        if (r0 < 0) r0 = 0;
        if (r1 > dh) r1 = dh;
        /* the side that comes nearer catches a little more light */
        int lk = sh_base + (int)(u * sn * 0.25f / hw * 64.0f);
        if (lk > 256) lk = 256;
        if (lk < 40) lk = 40;
        float vstep = 1.0f / k;
        float v = ((float)r0 + 0.5f - cy) * vstep + H * 0.5f;
        for (int y = r0; y < r1; y++, v += vstep) {
            int sv = (int)v;
            if (sv < 0 || sv >= ch) continue;
            int si = (ma + sv) * sw + su;
            int s_a = sa[si];
            if (!s_a) continue;
            int di = y * dw + x;
            int d_a = da[di];
            uint16_t col = sc[si];
            int out_a = s_a + d_a * (255 - s_a) / 255;
            /* over the black shadow: the colour keeps its share */
            int kk = lk;
            if (out_a > s_a) kk = lk * s_a / out_a;
            dc[di] = kk >= 256 ? col : shade565(col, kk);
            da[di] = (uint8_t)out_a;
        }
    }
    mt_img_touch(dst);
}
