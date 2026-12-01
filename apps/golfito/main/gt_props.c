/*
 * GOLFITO - the props around a course (see gt_props.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

#include "gt_fast.h"
#include "gt_props.h"

#include <math.h>
#include <string.h>

#define PI_F 3.14159265f
#define MAXP 260

typedef struct {
    float x, y;                 /* the base, picture pixels */
    float k;                    /* size */
    uint8_t type;
    uint32_t seed;
} prop_t;

/* how far a shadow falls per pixel of height, picture pixels */
#define SHX 0.55f
#define SHY 0.42f

static float rnd01(uint32_t *s)
{
    *s ^= *s << 13;
    *s ^= *s >> 17;
    *s ^= *s << 5;
    return (float)(*s & 0xFFFF) / 65535.0f;
}

static void shadow(gt_dc_t *dc, float x, float y, float rx, float ry, float hgt)
{
    int zv = dc->zval;
    dc->zval = (int)y + 60;
    gt_ellipse_shade(dc, x + hgt * SHX, y + hgt * SHY * 0.5f, rx, ry, 150, 0.6f);
    dc->zval = zv;
}

/* an upright cylinder: strips from lit to dark, and its lid */
static void cylinder(gt_dc_t *dc, float x, float yb, float r, float h, uint32_t c, bool lid)
{
    const int N = 7;
    for (int i = 0; i < N; i++) {
        float a0 = -r + 2 * r * (float)i / N, a1 = -r + 2 * r * (float)(i + 1) / N;
        float m = (a0 + a1) * 0.5f / r;
        float k = 0.62f + 0.5f * (1.0f - (m + 0.45f) * (m + 0.45f));
        if (k < 0.45f) k = 0.45f;
        uint32_t cc = gt_scale_rgb(c, (int)(k * 256));
        float q[8] = { x + a0, yb - h, x + a1 + 0.6f, yb - h, x + a1 + 0.6f, yb, x + a0, yb };
        gt_poly_fill(dc, q, 4, cc, 255);
    }
    gt_ellipse_fill(dc, x, yb, r, r * 0.38f, gt_scale_rgb(c, 150), 255);
    if (lid) gt_ellipse_fill(dc, x, yb - h, r, r * 0.38f, gt_scale_rgb(c, 300), 255);
}

static void leaf(gt_dc_t *dc, float x, float y, float ang, float len, float wid, float droop, uint32_t c1, uint32_t c2)
{
    float ca = gt_cos(ang), sa = gt_sin(ang);
    float tx = x + ca * len, ty = y + sa * len * 0.6f + droop;
    float mx = x + ca * len * 0.5f, my = y + sa * len * 0.3f + droop * 0.3f;
    float px = -sa * wid, py = ca * wid * 0.6f;
    float q[8] = { x, y, mx + px, my + py, tx, ty, mx - px, my - py };
    gt_poly_fill(dc, q, 4, c1, 255);
    float q2[6] = { x, y, mx + px * 0.5f, my + py * 0.5f, tx, ty };
    gt_poly_fill(dc, q2, 3, c2, 255);
    gt_line(dc, x, y, tx, ty, 1.2f, gt_scale_rgb(c1, 180), 200);
}

/* ---- the beach -------------------------------------------------------------------------------------- */

static void palm(gt_dc_t *dc, prop_t *p)
{
    uint32_t sd = p->seed;
    float k = p->k, H = 105 * k;
    float lean = (rnd01(&sd) - 0.5f) * 50 * k;
    shadow(dc, p->x, p->y, 40 * k, 22 * k, H * 0.8f);
    float px = p->x, py = p->y;
    for (int i = 0; i < 9; i++) {
        float t1 = (float)(i + 1) / 9.0f;
        float nx = p->x + lean * t1 * t1, ny = p->y - H * t1;
        gt_line(dc, px, py, nx, ny, (9.0f - i * 0.4f) * k, (i & 1) ? 0xB58650 : 0xCFA06A, 255);
        gt_line(dc, px - 2 * k, py, nx - 2 * k, ny, 2.0f * k, 0xE8C08A, 160);
        px = nx;
        py = ny;
    }
    float tx = px, ty = py;
    int n = 8;
    float a0 = rnd01(&sd) * PI_F;
    for (int i = 0; i < n; i++) {
        float a = a0 + (float)i * 2 * PI_F / n;
        float sa = gt_sin(a);
        leaf(dc, tx, ty, a, (48 + rnd01(&sd) * 12) * k, 11 * k, (sa > 0 ? 18 : 10) * k, 0x1E8C3A, 0x3CC75A);
    }
    gt_sphere(dc, tx - 4 * k, ty + 4 * k, 5 * k, 0x6A4220, 255);
    gt_sphere(dc, tx + 4 * k, ty + 5 * k, 5 * k, 0x5A3618, 255);
    gt_sphere(dc, tx, ty + 1 * k, 5 * k, 0x7A4C26, 255);
}

static void umbrella(gt_dc_t *dc, prop_t *p)
{
    static const uint32_t C[4][2] = { { 0xFF4F6E, 0xFFFFFF }, { 0x2FB5FF, 0xFFF06A }, { 0xFF9A2F, 0xFFFFFF }, { 0x8A5CFF, 0x5CFFD0 } };
    int ci = (int)(p->seed % 4);
    float k = p->k, H = 52 * k;
    shadow(dc, p->x, p->y, 36 * k, 22 * k, H * 0.6f);
    gt_line(dc, p->x, p->y, p->x, p->y - H, 3 * k, 0xEDEDED, 255);
    float cx = p->x, cy = p->y - H;
    float rx = 38 * k, ry = 22 * k;
    for (int i = 0; i < 8; i++) {
        float a0 = (float)i * PI_F / 4, a1 = (float)(i + 1) * PI_F / 4;
        float q[6] = { cx, cy - 6 * k, cx + gt_cos(a0) * rx, cy + gt_sin(a0) * ry, cx + gt_cos(a1) * rx, cy + gt_sin(a1) * ry };
        uint32_t c = C[ci][i & 1];
        float sh = 0.85f + 0.25f * gt_cos((a0 + a1) * 0.5f + 2.2f);
        gt_poly_fill(dc, q, 3, gt_scale_rgb(c, (int)(sh * 256)), 255);
    }
    gt_circle_fill(dc, cx, cy - 6 * k, 3 * k, 0xFFFFFF, 255);
}

static void starfish(gt_dc_t *dc, prop_t *p)
{
    float k = p->k * 0.9f;
    float q[20];
    float a0 = (float)(p->seed & 255) * 0.0245f;
    for (int i = 0; i < 10; i++) {
        float r = (i & 1) ? 5 * k : 13 * k;
        float a = a0 + (float)i * PI_F / 5;
        q[2 * i] = p->x + gt_cos(a) * r;
        q[2 * i + 1] = p->y + gt_sin(a) * r * 0.7f;
    }
    gt_poly_fill(dc, q, 10, (p->seed & 256) ? 0xFF7A3A : 0xFF4F8A, 255);
    gt_circle_fill(dc, p->x, p->y, 2.4f * k, 0xFFD0A0, 255);
}

static void castle(gt_dc_t *dc, prop_t *p)
{
    float k = p->k;
    shadow(dc, p->x, p->y, 40 * k, 16 * k, 20 * k);
    float q[8] = { p->x - 34 * k, p->y - 20 * k, p->x + 34 * k, p->y - 20 * k, p->x + 34 * k, p->y, p->x - 34 * k, p->y };
    gt_poly_grad(dc, q, 4, 0xF2D49A, 0xC9A56A, p->y - 20 * k, p->y, 255);
    cylinder(dc, p->x - 24 * k, p->y - 2 * k, 9 * k, 34 * k, 0xEBCB8E, true);
    cylinder(dc, p->x + 24 * k, p->y - 2 * k, 9 * k, 34 * k, 0xEBCB8E, true);
    cylinder(dc, p->x, p->y - 8 * k, 12 * k, 44 * k, 0xF2D49A, true);
    gt_line(dc, p->x, p->y - 52 * k, p->x, p->y - 70 * k, 1.5f * k, 0x6A4A2A, 255);
    float f[6] = { p->x, p->y - 70 * k, p->x + 14 * k, p->y - 65 * k, p->x, p->y - 60 * k };
    gt_poly_fill(dc, f, 3, 0xFF3B5C, 255);
}

static void surfboard(gt_dc_t *dc, prop_t *p)
{
    static const uint32_t C[3] = { 0xFFD23F, 0x3FE0FF, 0xFF5E7E };
    float k = p->k;
    shadow(dc, p->x, p->y, 10 * k, 5 * k, 50 * k);
    uint32_t c = C[p->seed % 3];
    gt_ellipse_fill(dc, p->x, p->y - 32 * k, 11 * k, 36 * k, gt_scale_rgb(c, 200), 255);
    gt_ellipse_fill(dc, p->x - 1.5f * k, p->y - 33 * k, 9 * k, 34 * k, c, 255);
    gt_line(dc, p->x - 1.5f * k, p->y - 64 * k, p->x - 1.5f * k, p->y - 2 * k, 2.2f * k, 0xFFFFFF, 220);
}

/* ---- candy ------------------------------------------------------------------------------------------- */

static void lollipop(gt_dc_t *dc, prop_t *p)
{
    static const uint32_t C[4][2] = { { 0xFF3B7A, 0xFFFFFF }, { 0x7A4BFF, 0xFFE14D }, { 0x2FD0A0, 0xFFFFFF }, { 0xFF8A2F, 0xFFE9A0 } };
    int ci = (int)(p->seed % 4);
    float k = p->k, H = 62 * k, r = 26 * k;
    shadow(dc, p->x, p->y, r, r * 0.55f, H);
    gt_line(dc, p->x, p->y, p->x, p->y - H, 4 * k, 0xF6F0EA, 255);
    float cx = p->x, cy = p->y - H - r * 0.7f;
    /* the swirl */
    int x0 = (int)(cx - r - 1), x1 = (int)(cx + r + 2), y0 = (int)(cy - r - 1), y1 = (int)(cy + r + 2);
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            float dx = (float)x + 0.5f - cx, dy = (float)y + 0.5f - cy;
            float d = sqrtf(dx * dx + dy * dy);
            if (d > r) continue;
            float a = atan2f(dy, dx);
            float sp = a / (2 * PI_F) * 3.0f + d / (7.0f * k);
            uint32_t c = ((int)gt_floor(sp) & 1) ? C[ci][0] : C[ci][1];
            float sh = 1.05f - 0.35f * ((dx + dy) / (2 * r) + 0.5f) * (d / r);
            c = gt_scale_rgb(c, (int)(sh * 256));
            gt_rect_fill(dc, x, y, x + 1, y + 1, c, d > r - 1 ? 128 : 255);
        }
    }
    gt_ring(dc, cx, cy, r - 1, 2 * k, 0xFFFFFF, 90);
    gt_glow(dc, cx - r * 0.4f, cy - r * 0.4f, r * 0.5f, 0xFFFFFF, 90);
}

static void gumdrop(gt_dc_t *dc, prop_t *p)
{
    static const uint32_t C[5] = { 0xFF3B5C, 0x3FD06A, 0xFFB52F, 0x7A4BFF, 0x2FB5FF };
    uint32_t c = C[p->seed % 5];
    float k = p->k, r = 17 * k;
    shadow(dc, p->x, p->y, r, r * 0.5f, 14 * k);
    gt_ellipse_fill(dc, p->x, p->y - 2 * k, r, r * 0.45f, gt_scale_rgb(c, 150), 255);
    gt_sphere(dc, p->x, p->y - r * 0.8f, r, c, 255);
    uint32_t sd = p->seed;
    for (int i = 0; i < 9; i++) {
        float a = rnd01(&sd) * 2 * PI_F, d = rnd01(&sd) * r * 0.8f;
        gt_circle_fill(dc, p->x + gt_cos(a) * d, p->y - r * 0.8f + gt_sin(a) * d, 1.2f * k, 0xFFFFFF, 220);
    }
}

static void cane(gt_dc_t *dc, prop_t *p)
{
    float k = p->k, H = 70 * k, R = 14 * k;
    shadow(dc, p->x, p->y, 10 * k, 6 * k, H);
    float pts[2 * 20];
    int n = 0;
    for (int i = 0; i <= 8; i++) {
        pts[2 * n] = p->x;
        pts[2 * n + 1] = p->y - H * (float)i / 8.0f;
        n++;
    }
    for (int i = 1; i <= 9; i++) {
        float a = PI_F + (float)i / 9.0f * PI_F;
        pts[2 * n] = p->x + R + gt_cos(a) * R;
        pts[2 * n + 1] = p->y - H + gt_sin(a) * R;
        n++;
    }
    for (int i = 0; i + 1 < n; i++) {
        gt_line(dc, pts[2 * i], pts[2 * i + 1], pts[2 * i + 2], pts[2 * i + 3], 8 * k, (i & 1) ? 0xF2384F : 0xFFFFFF, 255);
    }
    gt_line(dc, p->x - 2 * k, p->y, p->x - 2 * k, p->y - H, 1.6f * k, 0xFFFFFF, 120);
}

static void cupcake(gt_dc_t *dc, prop_t *p)
{
    static const uint32_t F[3] = { 0xFFB0D8, 0xB8F0FF, 0xFFF0A0 };
    float k = p->k;
    shadow(dc, p->x, p->y, 22 * k, 10 * k, 30 * k);
    float q[8] = { p->x - 16 * k, p->y - 22 * k, p->x + 16 * k, p->y - 22 * k, p->x + 12 * k, p->y, p->x - 12 * k, p->y };
    gt_poly_grad(dc, q, 4, 0x7AD0FF, 0x3A8AD0, p->y - 22 * k, p->y, 255);
    for (int i = -3; i <= 3; i++) gt_line(dc, p->x + i * 4 * k, p->y - 21 * k, p->x + i * 3 * k, p->y - 1, 1.0f * k, 0x2A6AB0, 200);
    uint32_t f = F[p->seed % 3];
    gt_ellipse_fill(dc, p->x, p->y - 26 * k, 20 * k, 10 * k, gt_scale_rgb(f, 220), 255);
    gt_ellipse_fill(dc, p->x, p->y - 32 * k, 15 * k, 9 * k, f, 255);
    gt_ellipse_fill(dc, p->x, p->y - 37 * k, 9 * k, 6 * k, gt_scale_rgb(f, 280), 255);
    gt_sphere(dc, p->x + 2 * k, p->y - 45 * k, 5 * k, 0xE0102A, 255);
}

static void tower(gt_dc_t *dc, prop_t *p)
{
    float k = p->k, H = 110 * k, r = 24 * k;
    shadow(dc, p->x, p->y, r * 1.2f, r * 0.6f, H);
    cylinder(dc, p->x, p->y, r, H, 0xFFB8D8, false);
    /* windows */
    for (int i = 0; i < 3; i++) gt_ellipse_fill(dc, p->x, p->y - H * (0.3f + 0.22f * i), 4 * k, 7 * k, 0x8A2F6E, 255);
    float q[6] = { p->x - r - 4 * k, p->y - H, p->x + r + 4 * k, p->y - H, p->x, p->y - H - 56 * k };
    gt_poly_grad(dc, q, 3, 0xB04BFF, 0x7A2FD0, p->y - H - 56 * k, p->y - H, 255);
    gt_ellipse_fill(dc, p->x, p->y - H, r + 4 * k, 8 * k, 0xFFFFFF, 255);
    gt_line(dc, p->x, p->y - H - 56 * k, p->x, p->y - H - 74 * k, 1.5f * k, 0xFFFFFF, 255);
    float f[6] = { p->x, p->y - H - 74 * k, p->x + 16 * k, p->y - H - 69 * k, p->x, p->y - H - 64 * k };
    gt_poly_fill(dc, f, 3, 0xFFE14D, 255);
}

/* ---- the jungle --------------------------------------------------------------------------------------- */

static void tree(gt_dc_t *dc, prop_t *p)
{
    float k = p->k, H = 70 * k;
    shadow(dc, p->x, p->y, 52 * k, 30 * k, H);
    cylinder(dc, p->x, p->y, 8 * k, H, 0x6A4A2A, false);
    uint32_t sd = p->seed;
    static const uint32_t G[4] = { 0x1E5A1E, 0x2C7A28, 0x3E9A34, 0x5EC048 };
    for (int l = 0; l < 4; l++) {
        int n = 6 - l;
        for (int i = 0; i < n; i++) {
            float a = rnd01(&sd) * 2 * PI_F, d = (34 - l * 9) * k * rnd01(&sd);
            float r = (26 - l * 4) * k;
            gt_circle_fill(dc, p->x + gt_cos(a) * d - l * 3 * k, p->y - H - 8 * k + gt_sin(a) * d * 0.6f - l * 6 * k, r, G[l], 255);
        }
    }
}

static void fern(gt_dc_t *dc, prop_t *p)
{
    float k = p->k;
    uint32_t sd = p->seed;
    for (int i = 0; i < 9; i++) {
        float a = -PI_F + (float)i / 8.0f * PI_F + (rnd01(&sd) - 0.5f) * 0.3f;
        float L = (26 + rnd01(&sd) * 10) * k;
        float tx = p->x + gt_cos(a) * L, ty = p->y + gt_sin(a) * L * 0.6f - 6 * k;
        gt_line(dc, p->x, p->y, tx, ty, 2.0f * k, 0x2E7A28, 255);
        for (int j = 1; j < 6; j++) {
            float t = (float)j / 6.0f;
            float mx = p->x + (tx - p->x) * t, my = p->y + (ty - p->y) * t;
            float px = -gt_sin(a) * 7 * k * (1 - t), py = gt_cos(a) * 7 * k * (1 - t);
            gt_line(dc, mx, my, mx + px, my + py - 2 * k, 2.2f * k, 0x48A83A, 255);
            gt_line(dc, mx, my, mx - px, my - py - 2 * k, 2.2f * k, 0x3E9A34, 255);
        }
    }
}

static void pillar(gt_dc_t *dc, prop_t *p)
{
    float k = p->k, H = (54 + (float)(p->seed % 30)) * k;
    shadow(dc, p->x, p->y, 16 * k, 9 * k, H);
    cylinder(dc, p->x, p->y, 12 * k, H, 0xB8B298, false);
    for (int i = 1; i < 4; i++) gt_line(dc, p->x - 11 * k, p->y - H * i / 4, p->x + 11 * k, p->y - H * i / 4, 1, 0x7A765E, 160);
    float q[8] = { p->x - 17 * k, p->y - H - 8 * k, p->x + 17 * k, p->y - H - 8 * k, p->x + 17 * k, p->y - H, p->x - 17 * k, p->y - H };
    gt_poly_grad(dc, q, 4, 0xD8D2B8, 0x9A947A, p->y - H - 8 * k, p->y - H, 255);
    gt_ellipse_fill(dc, p->x, p->y - H - 8 * k, 17 * k, 5 * k, 0xE4DEC4, 255);
    gt_ellipse_fill(dc, p->x - 4 * k, p->y - H - 8 * k, 6 * k, 2.5f * k, 0x4F9A3A, 200);
}

static void idol(gt_dc_t *dc, prop_t *p)
{
    float k = p->k;
    shadow(dc, p->x, p->y, 26 * k, 12 * k, 46 * k);
    float q[8] = { p->x - 22 * k, p->y - 48 * k, p->x + 22 * k, p->y - 48 * k, p->x + 24 * k, p->y, p->x - 24 * k, p->y };
    gt_poly_grad(dc, q, 4, 0xA8A288, 0x6E6A54, p->y - 48 * k, p->y, 255);
    gt_rect_fill(dc, (int)(p->x - 15 * k), (int)(p->y - 38 * k), (int)(p->x - 4 * k), (int)(p->y - 31 * k), 0x3A382C, 255);
    gt_rect_fill(dc, (int)(p->x + 4 * k), (int)(p->y - 38 * k), (int)(p->x + 15 * k), (int)(p->y - 31 * k), 0x3A382C, 255);
    gt_sphere(dc, p->x - 9.5f * k, p->y - 34.5f * k, 3 * k, 0x2AF0A0, 255);
    gt_sphere(dc, p->x + 9.5f * k, p->y - 34.5f * k, 3 * k, 0x2AF0A0, 255);
    gt_rect_fill(dc, (int)(p->x - 12 * k), (int)(p->y - 20 * k), (int)(p->x + 12 * k), (int)(p->y - 14 * k), 0x3A382C, 255);
    for (int i = -2; i <= 2; i++)
        gt_rect_fill(dc, (int)(p->x + i * 5 * k - 1.5f * k), (int)(p->y - 20 * k), (int)(p->x + i * 5 * k + 1.5f * k),
                     (int)(p->y - 16 * k), 0xD8D2B8, 255);
}

static void torch(gt_dc_t *dc, prop_t *p, gt_baked_t *out)
{
    float k = p->k, H = 46 * k;
    shadow(dc, p->x, p->y, 6 * k, 4 * k, H);
    gt_line(dc, p->x, p->y, p->x, p->y - H, 4 * k, 0x5A3A1E, 255);
    float q[8] = { p->x - 9 * k, p->y - H - 6 * k, p->x + 9 * k, p->y - H - 6 * k, p->x + 5 * k, p->y - H + 2 * k, p->x - 5 * k, p->y - H + 2 * k };
    gt_poly_fill(dc, q, 4, 0x8A6A3A, 255);
    if (out->nlight < GT_MAX_LIGHTS) {
        gt_light_t *l = &out->light[out->nlight++];
        l->x = (int16_t)p->x;
        l->y = (int16_t)(p->y - H - 8 * k);
        l->kind = GT_L_TORCH;
        l->size = (uint8_t)(k * 10);
        l->seed = (uint16_t)p->seed;
    }
}

static void flowers(gt_dc_t *dc, prop_t *p)
{
    static const uint32_t C[4] = { 0xFF4F8A, 0xFFE14D, 0xFF8A2F, 0xD05CFF };
    uint32_t sd = p->seed;
    float k = p->k;
    for (int i = 0; i < 7; i++) {
        float x = p->x + (rnd01(&sd) - 0.5f) * 30 * k, y = p->y + (rnd01(&sd) - 0.5f) * 16 * k;
        gt_line(dc, x, y, x, y - 8 * k, 1.2f * k, 0x2E7A28, 255);
        uint32_t c = C[(sd >> 3) & 3];
        for (int j = 0; j < 5; j++) {
            float a = (float)j * 1.2566f;
            gt_circle_fill(dc, x + gt_cos(a) * 3 * k, y - 8 * k + gt_sin(a) * 2.2f * k, 2.2f * k, c, 255);
        }
        gt_circle_fill(dc, x, y - 8 * k, 1.5f * k, 0xFFF4B0, 255);
    }
}

/* ---- space -------------------------------------------------------------------------------------------- */

static void antenna(gt_dc_t *dc, prop_t *p, gt_baked_t *out)
{
    float k = p->k, H = 64 * k;
    shadow(dc, p->x, p->y, 14 * k, 7 * k, H * 0.5f);
    cylinder(dc, p->x, p->y, 9 * k, 10 * k, 0x6A7488, true);
    gt_line(dc, p->x, p->y - 8 * k, p->x, p->y - H, 3 * k, 0xC8D2E0, 255);
    gt_line(dc, p->x, p->y - H * 0.6f, p->x + 20 * k, p->y - H * 0.75f, 2 * k, 0xA0AABC, 255);
    gt_ellipse_fill(dc, p->x + 22 * k, p->y - H * 0.78f, 14 * k, 10 * k, 0xE8EEF6, 255);
    gt_ellipse_fill(dc, p->x + 24 * k, p->y - H * 0.78f, 9 * k, 6 * k, 0xB0BACC, 255);
    if (out->nlight < GT_MAX_LIGHTS) {
        gt_light_t *l = &out->light[out->nlight++];
        l->x = (int16_t)p->x;
        l->y = (int16_t)(p->y - H);
        l->kind = GT_L_BEACON;
        l->size = (uint8_t)(k * 10);
        l->seed = (uint16_t)p->seed;
    }
}

static void panel(gt_dc_t *dc, prop_t *p)
{
    float k = p->k, H = 36 * k;
    shadow(dc, p->x, p->y, 30 * k, 12 * k, H);
    gt_line(dc, p->x, p->y, p->x, p->y - H, 3 * k, 0x8F9BB0, 255);
    float q[8] = { p->x - 34 * k, p->y - H - 14 * k, p->x + 34 * k, p->y - H - 22 * k, p->x + 36 * k, p->y - H + 2 * k,
                   p->x - 32 * k, p->y - H + 8 * k };
    gt_poly_grad(dc, q, 4, 0x3A7AE0, 0x1A3A9A, p->y - H - 22 * k, p->y - H + 8 * k, 255);
    for (int i = 1; i < 6; i++) {
        float t = (float)i / 6.0f;
        gt_line(dc, q[0] + (q[2] - q[0]) * t, q[1] + (q[3] - q[1]) * t, q[6] + (q[4] - q[6]) * t, q[7] + (q[5] - q[7]) * t, 1,
                0x9AD0FF, 150);
    }
    gt_line(dc, (q[0] + q[6]) / 2, (q[1] + q[7]) / 2, (q[2] + q[4]) / 2, (q[3] + q[5]) / 2, 1, 0x9AD0FF, 150);
}

static void asteroid(gt_dc_t *dc, prop_t *p)
{
    float k = p->k, r = 16 * k;
    shadow(dc, p->x, p->y, r, r * 0.5f, 40 * k);
    float cy = p->y - 30 * k;
    gt_sphere(dc, p->x, cy, r, 0x8A8070, 255);
    uint32_t sd = p->seed;
    for (int i = 0; i < 4; i++) {
        float a = rnd01(&sd) * 2 * PI_F, d = rnd01(&sd) * r * 0.6f;
        gt_circle_fill(dc, p->x + gt_cos(a) * d, cy + gt_sin(a) * d, (2 + rnd01(&sd) * 3) * k, 0x5E564A, 200);
    }
}

static void planet(gt_dc_t *dc, prop_t *p, gt_baked_t *out)
{
    float k = p->k, r = 62 * k;
    float cx = p->x, cy = p->y - 40 * k;
    gt_glow(dc, cx, cy, r * 1.5f, 0x5A3AFF, 110);
    gt_ring(dc, cx, cy, r * 1.55f, 7 * k, 0xE0C890, 170);
    gt_sphere(dc, cx, cy, r, 0xFF8A5C, 255);
    for (int i = -3; i <= 3; i++) {
        float y = cy + i * r * 0.24f;
        float hw = sqrtf(r * r - (y - cy) * (y - cy) + 0.01f);
        gt_line(dc, cx - hw * 0.92f, y, cx + hw * 0.92f, y + 2 * k, 3.2f * k, (i & 1) ? 0xFFD0A0 : 0xC0503A, 70);
    }
    gt_ring(dc, cx, cy + 8 * k, r * 1.35f, 4 * k, 0xFFE8B8, 120);
    if (out->nlight < GT_MAX_LIGHTS) {
        gt_light_t *l = &out->light[out->nlight++];
        l->x = (int16_t)cx;
        l->y = (int16_t)cy;
        l->kind = GT_L_PLANET;
        l->size = (uint8_t)(r);
        l->seed = (uint16_t)p->seed;
    }
}

/* ---- the fair ------------------------------------------------------------------------------------------ */

static void lamp(gt_dc_t *dc, prop_t *p, gt_baked_t *out)
{
    float k = p->k, H = 70 * k;
    gt_ellipse_fill(dc, p->x, p->y, 42 * k, 24 * k, 0x3A3050, 60);
    gt_line(dc, p->x, p->y, p->x, p->y - H, 4 * k, 0x2A2A3A, 255);
    gt_line(dc, p->x - 1 * k, p->y, p->x - 1 * k, p->y - H, 1.2f * k, 0x6A6A8A, 255);
    gt_sphere(dc, p->x, p->y - H - 8 * k, 9 * k, 0xFFF0B0, 255);
    if (out->nlight < GT_MAX_LIGHTS) {
        gt_light_t *l = &out->light[out->nlight++];
        l->x = (int16_t)p->x;
        l->y = (int16_t)(p->y - H - 8 * k);
        l->kind = GT_L_LAMP;
        l->size = (uint8_t)(k * 10);
        l->seed = (uint16_t)p->seed;
    }
}

static void tent(gt_dc_t *dc, prop_t *p)
{
    static const uint32_t C[3][2] = { { 0xE3304F, 0xFFFFFF }, { 0x2F6AE0, 0xFFE46B }, { 0x9A2FE0, 0xFFFFFF } };
    int ci = (int)(p->seed % 3);
    float k = p->k, r = 36 * k, H = 34 * k, T = 40 * k;
    shadow(dc, p->x, p->y, r, r * 0.45f, H + T * 0.5f);
    for (int i = 0; i < 8; i++) {
        float x0 = p->x - r + 2 * r * i / 8, x1 = p->x - r + 2 * r * (i + 1) / 8;
        float q[8] = { x0, p->y - H, x1 + 0.5f, p->y - H, x1 + 0.5f, p->y, x0, p->y };
        float m = ((x0 + x1) * 0.5f - p->x) / r;
        gt_poly_fill(dc, q, 4, gt_scale_rgb(C[ci][i & 1], (int)((0.95f - 0.35f * m) * 256)), 255);
    }
    gt_ellipse_fill(dc, p->x, p->y, r, r * 0.3f, gt_scale_rgb(C[ci][0], 160), 255);
    for (int i = 0; i < 8; i++) {
        float x0 = p->x - r + 2 * r * i / 8, x1 = p->x - r + 2 * r * (i + 1) / 8;
        float q[6] = { x0, p->y - H, x1, p->y - H, p->x, p->y - H - T };
        float m = ((x0 + x1) * 0.5f - p->x) / r;
        gt_poly_fill(dc, q, 3, gt_scale_rgb(C[ci][(i + 1) & 1], (int)((1.05f - 0.35f * m) * 256)), 255);
    }
    gt_rect_fill(dc, (int)(p->x - 7 * k), (int)(p->y - 22 * k), (int)(p->x + 7 * k), (int)p->y, 0x1A1020, 255);
    gt_line(dc, p->x, p->y - H - T, p->x, p->y - H - T - 14 * k, 1.5f * k, 0xFFFFFF, 255);
    float f[6] = { p->x, p->y - H - T - 14 * k, p->x + 12 * k, p->y - H - T - 10 * k, p->x, p->y - H - T - 6 * k };
    gt_poly_fill(dc, f, 3, 0xFFE46B, 255);
}

static void balloons(gt_dc_t *dc, prop_t *p)
{
    static const uint32_t C[5] = { 0xFF3B5C, 0x2FB5FF, 0xFFE14D, 0x5CF07A, 0xFF5CD6 };
    float k = p->k;
    uint32_t sd = p->seed;
    gt_ellipse_fill(dc, p->x, p->y, 6 * k, 3 * k, 0x101020, 120);
    for (int i = 0; i < 5; i++) {
        float bx = p->x + (rnd01(&sd) - 0.5f) * 34 * k, by = p->y - (62 + rnd01(&sd) * 22) * k;
        gt_line(dc, p->x, p->y, bx, by + 10 * k, 1.0f, 0xDDDDDD, 200);
        gt_ellipse_fill(dc, bx, by, 10 * k, 12 * k, C[(sd >> 5) % 5], 255);
        gt_ellipse_fill(dc, bx - 3 * k, by - 4 * k, 3 * k, 4 * k, 0xFFFFFF, 140);
    }
}

static void wheel_anchor(gt_dc_t *dc, prop_t *p, gt_baked_t *out)
{
    float k = p->k, H = 120 * k;
    /* the legs; the wheel itself turns every frame */
    gt_line(dc, p->x - 40 * k, p->y, p->x, p->y - H, 6 * k, 0xC0C8E0, 255);
    gt_line(dc, p->x + 40 * k, p->y, p->x, p->y - H, 6 * k, 0xA0A8C0, 255);
    gt_rect_fill(dc, (int)(p->x - 30 * k), (int)(p->y - 10 * k), (int)(p->x + 30 * k), (int)p->y, 0xE3304F, 255);
    if (out->nlight < GT_MAX_LIGHTS) {
        gt_light_t *l = &out->light[out->nlight++];
        l->x = (int16_t)p->x;
        l->y = (int16_t)(p->y - H);
        l->kind = GT_L_WHEEL;
        l->size = (uint8_t)(k * 100 > 255 ? 255 : k * 100);
        l->seed = (uint16_t)p->seed;
    }
}

/* ---- the reef ---------------------------------------------------------------------------------------- */

static void coral(gt_dc_t *dc, prop_t *p)
{
    static const uint32_t C[4] = { 0xFF6F91, 0xFF9A3A, 0xB86BFF, 0xFFD23F };
    uint32_t c = C[p->seed % 4];
    float k = p->k;
    uint32_t sd = p->seed;
    shadow(dc, p->x, p->y, 22 * k, 10 * k, 24 * k);
    for (int b = 0; b < 6; b++) {
        float a = -PI_F * 0.5f + (rnd01(&sd) - 0.5f) * 1.6f;
        float L = (22 + rnd01(&sd) * 18) * k;
        float x1 = p->x + gt_cos(a) * L, y1 = p->y + gt_sin(a) * L;
        gt_line(dc, p->x, p->y, x1, y1, 6 * k, gt_scale_rgb(c, 200), 255);
        float a2 = a + (rnd01(&sd) - 0.5f) * 1.2f;
        float x2 = x1 + gt_cos(a2) * L * 0.5f, y2 = y1 + gt_sin(a2) * L * 0.5f;
        gt_line(dc, x1, y1, x2, y2, 4.5f * k, c, 255);
        gt_circle_fill(dc, x2, y2, 3.5f * k, gt_scale_rgb(c, 320), 255);
        gt_circle_fill(dc, x1, y1, 3.5f * k, gt_scale_rgb(c, 300), 255);
    }
}

static void brain(gt_dc_t *dc, prop_t *p)
{
    float k = p->k, r = 20 * k;
    shadow(dc, p->x, p->y, r, r * 0.5f, 12 * k);
    gt_ellipse_fill(dc, p->x, p->y - r * 0.4f, r, r * 0.8f, 0xC8A060, 255);
    for (int i = 0; i < 5; i++) {
        float y = p->y - r * 0.9f + i * r * 0.3f;
        for (int j = -3; j < 3; j++) {
            float x = p->x + j * r * 0.28f;
            gt_line(dc, x, y, x + r * 0.14f, y + ((j + i) & 1 ? 3 : -3) * k, 1.6f * k, 0x8A6A30, 180);
        }
    }
    gt_glow(dc, p->x - r * 0.3f, p->y - r * 0.8f, r * 0.6f, 0xFFF0C0, 60);
}

static void anemone(gt_dc_t *dc, prop_t *p)
{
    float k = p->k;
    uint32_t sd = p->seed;
    uint32_t c = (p->seed & 1) ? 0xFF7AC8 : 0x7AF0C8;
    gt_ellipse_fill(dc, p->x, p->y, 10 * k, 5 * k, 0x8A3A6A, 255);
    for (int i = 0; i < 14; i++) {
        float a = -PI_F + (float)i / 13.0f * PI_F + (rnd01(&sd) - 0.5f) * 0.2f;
        float L = (16 + rnd01(&sd) * 8) * k;
        float x1 = p->x + gt_cos(a) * L * 0.9f, y1 = p->y + gt_sin(a) * L - 4 * k;
        gt_line(dc, p->x, p->y - 2 * k, x1, y1, 2.2f * k, c, 255);
        gt_circle_fill(dc, x1, y1, 2.0f * k, gt_scale_rgb(c, 330), 255);
    }
}

static void chest(gt_dc_t *dc, prop_t *p)
{
    float k = p->k;
    shadow(dc, p->x, p->y, 26 * k, 10 * k, 22 * k);
    float q[8] = { p->x - 24 * k, p->y - 20 * k, p->x + 24 * k, p->y - 20 * k, p->x + 24 * k, p->y, p->x - 24 * k, p->y };
    gt_poly_grad(dc, q, 4, 0x8A5A2A, 0x5A3A1A, p->y - 20 * k, p->y, 255);
    gt_ellipse_fill(dc, p->x, p->y - 20 * k, 24 * k, 9 * k, 0x9A6A34, 255);
    gt_glow(dc, p->x, p->y - 24 * k, 24 * k, 0xFFD447, 150);
    for (int i = 0; i < 6; i++) gt_circle_fill(dc, p->x - 12 * k + i * 5 * k, p->y - 24 * k - (i & 1) * 2 * k, 3 * k, 0xFFD447, 255);
    gt_rect_fill(dc, (int)(p->x - 25 * k), (int)(p->y - 12 * k), (int)(p->x + 25 * k), (int)(p->y - 9 * k), 0xE0B040, 255);
    gt_rect_fill(dc, (int)(p->x - 3 * k), (int)(p->y - 14 * k), (int)(p->x + 3 * k), (int)(p->y - 6 * k), 0xFFE070, 255);
}

static void vent(gt_dc_t *dc, prop_t *p, gt_baked_t *out)
{
    float k = p->k;
    gt_ellipse_fill(dc, p->x, p->y, 14 * k, 7 * k, 0x3A4A5A, 255);
    gt_ellipse_fill(dc, p->x, p->y - 2 * k, 8 * k, 4 * k, 0x101820, 255);
    if (out->nlight < GT_MAX_LIGHTS) {
        gt_light_t *l = &out->light[out->nlight++];
        l->x = (int16_t)p->x;
        l->y = (int16_t)(p->y - 2 * k);
        l->kind = GT_L_VENT;
        l->size = (uint8_t)(k * 10);
        l->seed = (uint16_t)p->seed;
    }
}

static void kelp(gt_dc_t *dc, prop_t *p, gt_baked_t *out)
{
    float k = p->k;
    gt_ellipse_fill(dc, p->x, p->y, 10 * k, 5 * k, 0x2A4A3A, 255);
    if (out->nlight < GT_MAX_LIGHTS) {
        gt_light_t *l = &out->light[out->nlight++];
        l->x = (int16_t)p->x;
        l->y = (int16_t)p->y;
        l->kind = GT_L_KELP;
        l->size = (uint8_t)(k * 10);
        l->seed = (uint16_t)p->seed;
    }
}

/* ---- placing ------------------------------------------------------------------------------------------ */

enum {
    P_PALM, P_UMB, P_STAR, P_CASTLE, P_SURF,
    P_LOLLY, P_GUM, P_CANE, P_CUPCAKE, P_TOWER,
    P_TREE, P_FERN, P_PILLAR, P_IDOL, P_TORCH, P_FLOWERS,
    P_ANTENNA, P_PANEL, P_ROCK, P_PLANET,
    P_LAMP, P_TENT, P_BALLOON, P_WHEEL,
    P_CORAL, P_BRAIN, P_ANEMONE, P_CHEST, P_VENT, P_KELP,
};

/* each prop: its footprint radius and its height, picture pixels at k = 1 */
static const struct {
    uint8_t r, h;
} SIZE[] = {
    [P_PALM] = { 40, 150 }, [P_UMB] = { 36, 70 }, [P_STAR] = { 12, 4 }, [P_CASTLE] = { 36, 70 }, [P_SURF] = { 12, 70 },
    [P_LOLLY] = { 28, 120 }, [P_GUM] = { 18, 34 }, [P_CANE] = { 20, 90 }, [P_CUPCAKE] = { 22, 52 }, [P_TOWER] = { 30, 190 },
    [P_TREE] = { 50, 130 }, [P_FERN] = { 30, 20 }, [P_PILLAR] = { 18, 100 }, [P_IDOL] = { 26, 50 }, [P_TORCH] = { 10, 70 },
    [P_FLOWERS] = { 18, 14 },
    [P_ANTENNA] = { 30, 70 }, [P_PANEL] = { 36, 60 }, [P_ROCK] = { 18, 50 }, [P_PLANET] = { 90, 150 },
    [P_LAMP] = { 14, 90 }, [P_TENT] = { 38, 95 }, [P_BALLOON] = { 20, 100 }, [P_WHEEL] = { 110, 230 },
    [P_CORAL] = { 26, 50 }, [P_BRAIN] = { 22, 30 }, [P_ANEMONE] = { 18, 26 }, [P_CHEST] = { 26, 34 }, [P_VENT] = { 14, 6 },
    [P_KELP] = { 14, 90 },
};

static const uint8_t MIX[GT_TH_COUNT][10] = {
    { P_PALM, P_PALM, P_UMB, P_STAR, P_PALM, P_SURF, P_UMB, P_STAR, P_CASTLE, P_PALM },
    { P_LOLLY, P_GUM, P_CANE, P_CUPCAKE, P_LOLLY, P_GUM, P_GUM, P_CANE, P_LOLLY, P_CUPCAKE },
    { P_TREE, P_FERN, P_PILLAR, P_TORCH, P_TREE, P_FLOWERS, P_FERN, P_IDOL, P_TREE, P_TREE },
    { P_ANTENNA, P_PANEL, P_ROCK, P_ANTENNA, P_PANEL, P_PANEL, P_ROCK, P_ANTENNA, P_PANEL, P_ANTENNA },
    { P_LAMP, P_TENT, P_BALLOON, P_TENT, P_TENT, P_LAMP, P_BALLOON, P_TENT, P_BALLOON, P_BALLOON },
    { P_CORAL, P_BRAIN, P_ANEMONE, P_KELP, P_CORAL, P_VENT, P_KELP, P_CORAL, P_ANEMONE, P_CHEST },
};

/* the big one of each course, where there is room */
static const int8_t LANDMARK[GT_TH_COUNT] = { P_CASTLE, P_TOWER, P_IDOL, P_PLANET, P_WHEEL, P_CHEST };

static bool clear_at(const gt_world_t *w, const gt_view_t *v, float x, float y, float r, float hgt)
{
    float cx, cy;
    /* the footprint */
    for (int i = 0; i < 9; i++) {
        float ox = (i % 3 - 1) * r, oy = (i / 3 - 1) * r * 0.6f;
        gt_view_inv(v, x + ox, y + oy, &cx, &cy);
        if (gt_world_sdf(w, cx, cy) > -14.0f) return false;
        if ((gt_world_mat(w, cx, cy) & 15) == GT_M_SOLID) return false;
    }
    /* and what it covers above itself */
    for (float t = 0; t <= hgt; t += 10) {
        for (int j = -1; j <= 1; j++) {
            gt_view_inv(v, x + j * r * 0.8f, y - t - 10.0f, &cx, &cy);
            if (gt_world_sdf(w, cx, cy) > -12.0f) return false;
        }
    }
    if (x < -r * 0.3f || x > v->vw + r * 0.3f || y - hgt < 4 || y > v->vh + 10) return false;
    return true;
}

static bool on_sea(const gt_world_t *w, const gt_view_t *v, float x, float y)
{
    float cx, cy;
    gt_view_inv(v, x, y, &cx, &cy);
    (void)w;
    float n = gt_noise(cx * 0.11f, cy * 0.11f);
    float shore = -70.0f + 16.0f * gt_sin(cx * 0.021f + 1.3f) + (n - 0.5f) * 40.0f;
    return cy < shore + 22.0f;
}

static void draw_one(gt_dc_t *dc, prop_t *p, gt_baked_t *out)
{
    switch (p->type) {
    case P_PALM: palm(dc, p); break;
    case P_UMB: umbrella(dc, p); break;
    case P_STAR: starfish(dc, p); break;
    case P_CASTLE: castle(dc, p); break;
    case P_SURF: surfboard(dc, p); break;
    case P_LOLLY: lollipop(dc, p); break;
    case P_GUM: gumdrop(dc, p); break;
    case P_CANE: cane(dc, p); break;
    case P_CUPCAKE: cupcake(dc, p); break;
    case P_TOWER: tower(dc, p); break;
    case P_TREE: tree(dc, p); break;
    case P_FERN: fern(dc, p); break;
    case P_PILLAR: pillar(dc, p); break;
    case P_IDOL: idol(dc, p); break;
    case P_TORCH: torch(dc, p, out); break;
    case P_FLOWERS: flowers(dc, p); break;
    case P_ANTENNA: antenna(dc, p, out); break;
    case P_PANEL: panel(dc, p); break;
    case P_ROCK: asteroid(dc, p); break;
    case P_PLANET: planet(dc, p, out); break;
    case P_LAMP: lamp(dc, p, out); break;
    case P_TENT: tent(dc, p); break;
    case P_BALLOON: balloons(dc, p); break;
    case P_WHEEL: wheel_anchor(dc, p, out); break;
    case P_CORAL: coral(dc, p); break;
    case P_BRAIN: brain(dc, p); break;
    case P_ANEMONE: anemone(dc, p); break;
    case P_CHEST: chest(dc, p); break;
    case P_VENT: vent(dc, p, out); break;
    case P_KELP: kelp(dc, p, out); break;
    }
}

void gt_props_draw(const gt_world_t *w, const gt_view_t *v, const gt_theme_t *th, gt_baked_t *out)
{
    static prop_t P[MAXP];
    int n = 0;
    const int theme = w->h->theme % GT_TH_COUNT;
    uint32_t sd = w->h->seed | 1u;
    const float s = v->s;
    float kb = s < 0.999f ? s * 1.25f : 1.0f;
    /* the landmark first: the roomiest spot on a coarse search */
    {
        int t = LANDMARK[theme];
        float best = -1, bx = 0, by = 0;
        float k = kb * (t == P_WHEEL || t == P_PLANET ? 1.0f : 1.4f);
        for (int gy = 1; gy < 40; gy++) {
            for (int gx = 1; gx < 20; gx++) {
                float x = v->vw * gx / 20.0f, y = v->vh * gy / 40.0f;
                if (!clear_at(w, v, x, y, SIZE[t].r * k, SIZE[t].h * k)) continue;
                if (theme == GT_TH_BEACH && on_sea(w, v, x, y)) continue;
                float cx, cy;
                gt_view_inv(v, x, y, &cx, &cy);
                float d = -gt_world_sdf(w, cx, cy) + (float)(gt_hash((uint32_t)(gx * 77 + gy)) & 7);
                if (d > best) {
                    best = d;
                    bx = x;
                    by = y;
                }
            }
        }
        if (best > 0) {
            P[n].x = bx;
            P[n].y = by;
            P[n].k = k;
            P[n].type = (uint8_t)t;
            P[n].seed = gt_hash(sd++);
            n++;
        }
    }
    /* then the rest, on a jittered grid */
    const float step = 58.0f * (s < 1 ? s * 1.4f : 1.0f);
    for (float y = 0; y < v->vh + 40 && n < MAXP; y += step) {
        for (float x = 0; x < v->vw && n < MAXP; x += step) {
            uint32_t hs = gt_hash(sd++);
            float px = x + (float)(hs & 63) / 63.0f * step, py = y + (float)((hs >> 6) & 63) / 63.0f * step;
            int t = MIX[theme][(hs >> 12) % 10];
            float k = kb * (0.8f + (float)((hs >> 16) & 63) / 63.0f * 0.45f);
            if (!clear_at(w, v, px, py, SIZE[t].r * k, SIZE[t].h * k)) continue;
            if (theme == GT_TH_BEACH && on_sea(w, v, px, py)) continue;
            /* not on top of another */
            bool near = false;
            for (int i = 0; i < n; i++) {
                float dx = P[i].x - px, dy = P[i].y - py;
                float rr = (SIZE[P[i].type].r * P[i].k + SIZE[t].r * k) * 0.8f;
                if (dx * dx + dy * dy < rr * rr) {
                    near = true;
                    break;
                }
            }
            if (near) continue;
            P[n].x = px;
            P[n].y = py;
            P[n].k = k;
            P[n].type = (uint8_t)t;
            P[n].seed = gt_hash(hs);
            n++;
        }
    }
    /* back to front */
    for (int i = 1; i < n; i++) {
        prop_t p = P[i];
        int j = i - 1;
        while (j >= 0 && P[j].y > p.y) {
            P[j + 1] = P[j];
            j--;
        }
        P[j + 1] = p;
    }
    gt_dc_t dc;
    gt_dc_init(&dc, &out->img);
    dc.z = &out->img;
    dc.zwrite = true;
    for (int i = 0; i < n; i++) {
        dc.zval = (int)P[i].y + 2;
        draw_one(&dc, &P[i], out);
        if ((i & 3) == 3) gt_yield();
    }
    (void)th;
}
