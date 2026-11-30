/*
 * RUEDAS - the art (see rd_art.h)
 *
 * Everything here is per pixel and in single-precision floats. The wood is
 * the dearest part (two octaves of value noise a pixel), and it is painted
 * once per orientation; a level copies it and paints its tracks over, only
 * inside the tracks' boxes. Both take a range of rows, so the app can give
 * half to each core.
 *
 * The light comes from the upper left, the same for every part, so a bead,
 * a lip and a knob agree on where their highlights are.
 */
#include "rd_art.h"

#include <math.h>
#include <string.h>

#define PI_F 3.14159265f

static const uint32_t COLORS[RD_NCOLORS] = {
    0xE0262E,   /* red    */
    0x1E6FEA,   /* blue   */
    0xF6C21A,   /* yellow */
    0x23A84A,   /* green  */
    0x9A3FD0,   /* violet */
    0xF1EADF,   /* pearl  */
};

uint32_t rd_art_color(int c)
{
    if (c < 0 || c >= RD_NCOLORS) {
        return 0x808080;
    }
    return COLORS[c];
}

rd_material_t rd_art_material(int layout)
{
    rd_material_t m = { 0, false };
    switch (layout) {
    case RD_LAY_PAR:       m.wood = 0; break;
    case RD_LAY_TRIANGULO: m.wood = 1; break;
    case RD_LAY_CRUCE:     m.wood = 2; m.steel = true; break;
    case RD_LAY_OCHO:      m.wood = 0; break;
    case RD_LAY_CADENA:    m.wood = 1; break;
    case RD_LAY_RONDA:     m.wood = 2; m.steel = true; break;
    case RD_LAY_FLOR:      m.wood = 0; m.steel = true; break;
    case RD_LAY_TREBOL:    m.wood = 1; m.steel = true; break;
    case RD_LAY_CRUZ:      m.wood = 2; m.steel = true; break;
    default: break;
    }
    return m;
}

/* --------------------------------------------------------------------------
 * Small things
 * -------------------------------------------------------------------------- */

static inline float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline float sat(float v)
{
    return clampf(v, 0.0f, 1.0f);
}

static inline float smooth(float e0, float e1, float x)
{
    float t = sat((x - e0) / (e1 - e0));
    return t * t * (3.0f - 2.0f * t);
}

static inline uint16_t rgb565f(float r, float g, float b)
{
    int ri = (int)clampf(r, 0, 255), gi = (int)clampf(g, 0, 255), bi = (int)clampf(b, 0, 255);
    return (uint16_t)(((ri >> 3) << 11) | ((gi >> 2) << 5) | (bi >> 3));
}

static inline void unpack565(uint16_t c, float *r, float *g, float *b)
{
    *r = (float)((c >> 11) << 3);
    *g = (float)(((c >> 5) & 63) << 2);
    *b = (float)((c & 31) << 3);
}

#define CR(c) ((float)(((c) >> 16) & 255))
#define CG(c) ((float)(((c) >> 8) & 255))
#define CB(c) ((float)((c) & 255))

static const float LX = -0.50f, LY = -0.62f, LZ = 0.60f;   /* the light */

static inline uint32_t hash2(int x, int y)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

/* -1..1, the same on every call */
static inline float hashf(int x, int y)
{
    return (float)(hash2(x, y) & 1023) / 511.5f - 1.0f;
}

/* Smooth value noise, -1..1. */
static float vnoise(float x, float y)
{
    float fx = floorf(x), fy = floorf(y);
    int ix = (int)fx, iy = (int)fy;
    float tx = x - fx, ty = y - fy;
    tx = tx * tx * (3.0f - 2.0f * tx);
    ty = ty * ty * (3.0f - 2.0f * ty);
    float a = hashf(ix, iy), b = hashf(ix + 1, iy);
    float c = hashf(ix, iy + 1), d = hashf(ix + 1, iy + 1);
    float ab = a + (b - a) * tx, cd = c + (d - c) * tx;
    return ab + (cd - ab) * ty;
}

/* A rounded rectangle: how far inside (negative: outside), and the outward
 * direction of its nearest edge. */
static float rrect(float x, float y, float x0, float y0, float x1, float y1, float rad,
                   float *ox, float *oy)
{
    float ix = clampf(x, x0 + rad, x1 - rad), iy = clampf(y, y0 + rad, y1 - rad);
    float dx = x - ix, dy = y - iy;
    if (dx != 0.0f || dy != 0.0f) {
        float d = sqrtf(dx * dx + dy * dy);
        if (ox) { *ox = dx / d; *oy = dy / d; }
        return rad - d;
    }
    float e = x - x0, ex = -1, ey = 0;
    if (x1 - x < e) { e = x1 - x; ex = 1; ey = 0; }
    if (y - y0 < e) { e = y - y0; ex = 0; ey = -1; }
    if (y1 - y < e) { e = y1 - y; ex = 0; ey = 1; }
    if (ox) { *ox = ex; *oy = ey; }
    return e + rad;     /* inside the straight part: past the corner radius */
}

/* --------------------------------------------------------------------------
 * The wood
 * -------------------------------------------------------------------------- */

typedef struct {
    float lr, lg, lb;       /* early wood, light */
    float dr, dg, db;       /* late wood, the grain's lines */
} wood_t;

static const wood_t WOODS[3] = {
    { 206, 158, 104,  152, 102,  58 },     /* oak    */
    { 184, 104,  66,  128,  62,  36 },     /* cherry */
    { 132,  90,  58,   78,  50,  30 },     /* walnut */
};
static const wood_t FRAME_WOOD = { 104, 66, 40, 58, 34, 20 };

/* One pixel of planked wood. u runs along the grain, w across it; 'pw' is
 * a plank's width. */
static void wood_px(const wood_t *wd, float u, float w, float pw, float *r, float *g, float *b,
                    bool seams)
{
    int   plank = (int)floorf(w / pw);
    float ps    = (float)plank;
    float wl    = w - ps * pw;              /* across the plank */
    float tone  = 0.93f + 0.10f * hashf(plank, 7);

    /* Growth rings cut at a slant: lines across the plank that drift along
     * it, bent by a slow noise; tight dark lines over a wide figure. */
    float q = wl * 0.050f + 2.6f * vnoise(u * 0.0032f + ps * 5.3f, wl * 0.010f + ps * 1.7f)
            + 0.9f * vnoise(u * 0.011f + 40.0f, wl * 0.03f + ps) + ps * 0.61f;
    float f = q - floorf(q);
    float l = 1.0f - fabsf(2.0f * f - 1.0f);
    float l2 = l * l;
    float line = l2 * l2 * l2;
    float fig  = 0.5f + 0.5f * vnoise(u * 0.0024f + ps * 9.0f, wl * 0.0060f);
    float fib  = vnoise(u * 0.09f, w * 0.85f);
    float k = sat(0.62f * line + 0.22f * fig);

    float lum = tone * (1.0f + 0.045f * fib + 0.025f * hashf((int)u, (int)w));
    *r = (wd->lr + (wd->dr - wd->lr) * k) * lum;
    *g = (wd->lg + (wd->dg - wd->lg) * k) * lum;
    *b = (wd->lb + (wd->db - wd->lb) * k) * lum;

    if (seams) {
        /* The joint between planks: a dark line, its lit edge on the left. */
        float e0 = wl, e1 = pw - wl;
        if (e0 < 1.6f) {
            float a = 0.55f * (1.0f - e0 / 1.6f);
            *r *= 1 - a;  *g *= 1 - a;  *b *= 1 - a;
        } else if (e0 < 3.2f) {
            float a = 0.10f * (1.0f - (e0 - 1.6f) / 1.6f);
            *r += 255 * a * 0.4f;  *g += 255 * a * 0.3f;  *b += 255 * a * 0.2f;
        }
        if (e1 < 1.2f) {
            float a = 0.35f * (1.0f - e1 / 1.2f);
            *r *= 1 - a;  *g *= 1 - a;  *b *= 1 - a;
        }
    }
}

void rd_art_wood(uint16_t *fb, const rd_view_t *v, int y0, int y1)
{
    const wood_t *wd = &WOODS[v->mat.wood < 0 || v->mat.wood > 2 ? 0 : v->mat.wood];
    const float F   = (float)v->frame;
    const float ox0 = (float)v->fx0 - F, oy0 = (float)v->fy0 - F;
    const float ox1 = (float)v->fx1 + F, oy1 = (float)v->fy1 + F;
    const float ORAD = F + 18.0f, IRAD = 18.0f;
    const bool  tall = (v->fy1 - v->fy0) >= (v->fx1 - v->fx0);
    const float shortside = tall ? (float)(v->fx1 - v->fx0) : (float)(v->fy1 - v->fy0);
    const float pw  = shortside / (shortside > 600 ? 5.0f : 4.0f);
    const float cxw = (float)v->W * 0.5f, cyw = (float)v->H * 0.5f;
    const float diag = sqrtf(cxw * cxw + cyw * cyw);

    if (y0 < 0) y0 = 0;
    if (y1 > v->H) y1 = v->H;
    for (int y = y0; y < y1; y++) {
        uint16_t *row = fb + (size_t)y * v->W;
        const float fy = (float)y + 0.5f;
        for (int x = 0; x < v->W; x++) {
            const float fx = (float)x + 0.5f;
            float r, g, b;
            float onx, ony;
            float outer = rrect(fx, fy, ox0, oy0, ox1, oy1, ORAD, &onx, &ony);

            if (outer <= 0.0f) {
                /* The table: dark slate with a little texture, darker away
                 * from the middle, and the board's shadow down and right. */
                float dx = fx - cxw, dy = fy - cyw;
                float vig = 1.0f - 0.45f * (dx * dx + dy * dy) / (diag * diag);
                float n = 0.5f + 0.5f * vnoise(fx * 0.02f, fy * 0.02f);
                float t = (22.0f + 6.0f * n + 2.0f * hashf(x, y)) * vig;
                float sd = rrect(fx - 10.0f, fy - 14.0f, ox0, oy0, ox1, oy1, ORAD, NULL, NULL);
                float sh = 1.0f - 0.65f * smooth(-26.0f, 6.0f, sd);
                r = t * 1.05f * sh;
                g = t * 0.98f * sh;
                b = t * 0.92f * sh;
                if (outer > -1.0f) {        /* its antialiased edge */
                    float a = outer + 1.0f;
                    r *= 1 - a * 0.5f;  g *= 1 - a * 0.5f;  b *= 1 - a * 0.5f;
                }
                row[x] = rgb565f(r, g, b);
                continue;
            }

            float inner = rrect(fx, fy, (float)v->fx0, (float)v->fy0, (float)v->fx1,
                                (float)v->fy1, IRAD, NULL, NULL);
            if (inner <= 0.0f) {
                /* The frame: walnut with its grain along each side (mitred
                 * at the corners), rounded over on both edges. */
                float t = sat(outer / F);           /* 0 outside .. 1 inside */
                float ax = fabsf(onx), ay = fabsf(ony);
                bool  side = ax > ay;               /* left or right band */
                wood_px(&FRAME_WOOD, side ? fy : fx, side ? fx * 3.1f : fy * 3.1f, 1e6f, &r, &g, &b,
                        false);
                float slope = cosf(t * PI_F) * 0.85f;   /* outward at the outer edge */
                float nx = onx * slope, ny = ony * slope;
                float nz = sqrtf(sat(1.0f - slope * slope));
                float dif = sat(nx * LX + ny * LY + nz * LZ);
                float hx = LX, hy = LY, hz = LZ + 1.0f;
                float hn = sqrtf(hx * hx + hy * hy + hz * hz);
                float spec = powf(sat((nx * hx + ny * hy + nz * hz) / hn), 24.0f);
                float lum = 0.38f + 0.85f * dif;
                r = r * lum + 120.0f * spec;
                g = g * lum + 100.0f * spec;
                b = b * lum + 80.0f * spec;
                /* the edges: a dark line where the frame meets the table and
                 * the board */
                float ea = sat(1.0f - outer) * 0.7f + sat(1.0f - (F - outer + inner)) * 0.0f;
                if (inner > -1.2f) {
                    float a = (inner + 1.2f) / 1.2f;
                    ea = ea > a * 0.8f ? ea : a * 0.8f;
                }
                r *= 1 - ea;  g *= 1 - ea;  b *= 1 - ea;
                row[x] = rgb565f(r, g, b);
                continue;
            }

            /* The board: planks along its long side, a varnish sheen from
             * the upper left, and the frame's shadow on its top and left. */
            if (tall) {
                wood_px(wd, fy, fx - (float)v->fx0, pw, &r, &g, &b, true);
            } else {
                wood_px(wd, fx, fy - (float)v->fy0, pw, &r, &g, &b, true);
            }
            float gx = (fx - (float)v->fx0) / (float)(v->fx1 - v->fx0);
            float gy = (fy - (float)v->fy0) / (float)(v->fy1 - v->fy0);
            float sheen = 1.0f + 0.10f * (1.0f - sat(sqrtf((gx - 0.25f) * (gx - 0.25f) +
                                                           (gy - 0.2f) * (gy - 0.2f)) * 1.4f));
            sheen *= 1.0f - 0.10f * ((gx - 0.5f) * (gx - 0.5f) + (gy - 0.5f) * (gy - 0.5f)) * 2.0f;
            float dl = fx - (float)v->fx0, dt = fy - (float)v->fy0;
            float shade = 1.0f - 0.42f * (1.0f - smooth(0.0f, 14.0f, dt < dl ? dt : dl));
            shade *= 1.0f - 0.25f * (1.0f - smooth(0.0f, 3.0f, inner));
            r *= sheen * shade;
            g *= sheen * shade;
            b *= sheen * shade;
            row[x] = rgb565f(r, g, b);
        }
    }
}

/* --------------------------------------------------------------------------
 * The tracks
 * -------------------------------------------------------------------------- */

/* Widths, in pixels, from the bead radius and the design scale. */
typedef struct {
    float R;        /* bead radius                     */
    float G;        /* groove half width               */
    float L;        /* lip width                       */
    float S0, S1;   /* the colour stripe, from the centre line */
    float P;        /* the plate starts here, inwards  */
} widths_t;

static widths_t widths(const rd_view_t *v, const rd_geom_t *sg)
{
    widths_t w;
    w.R  = (float)sg->bead_d * 0.5f;
    w.G  = w.R * 0.66f;
    w.L  = 2.3f * v->s;
    w.S0 = w.R + 1.2f * v->s;
    w.S1 = w.S0 + 4.2f * v->s;
    w.P  = w.S1 + 1.6f * v->s;
    return w;
}

float rd_art_plate_radius(const rd_view_t *v, const rd_geom_t *sg, int t)
{
    if (t < 0 || t >= sg->ntracks || !sg->hub[t]) {
        return 0.0f;
    }
    widths_t w = widths(v, sg);
    float r = sg->tr[t].rad - w.P;
    return r > 8.0f ? r : 0.0f;
}

int rd_art_knob_radius(float plate_r)
{
    float k = plate_r * 0.40f;
    if (k > 44.0f) k = 44.0f;
    if (k < 12.0f) k = 12.0f;
    return (int)k;
}

static void metal_color(bool steel, float *r, float *g, float *b)
{
    if (steel) { *r = 196; *g = 200; *b = 206; }
    else       { *r = 214; *g = 170; *b =  84; }
}

/* A rounded rim seen from above: t 0..1 across it, 'ax, ay' the direction
 * across (from t = 0 to t = 1). Returns the lit colour. */
static void rim_shade(float t, float ax, float ay, float mr, float mg, float mb,
                      float *r, float *g, float *b)
{
    float slope = -cosf(t * PI_F) * 0.9f;   /* faces back at t=0, ahead at t=1 */
    float nx = ax * slope, ny = ay * slope, nz = sqrtf(sat(1.0f - slope * slope));
    float dif = sat(nx * LX + ny * LY + nz * LZ);
    float hx = LX, hy = LY, hz = LZ + 1.0f;
    float hn = sqrtf(hx * hx + hy * hy + hz * hz);
    float sp = sat((nx * hx + ny * hy + nz * hz) / hn);
    sp = sp * sp;  sp = sp * sp;  sp = sp * sp;  sp = sp * sp;  sp = sp * sp;   /* ^32 */
    float lum = 0.30f + 0.85f * dif;
    *r = mr * lum + 255.0f * sp * 0.9f;
    *g = mg * lum + 255.0f * sp * 0.9f;
    *b = mb * lum + 255.0f * sp * 0.9f;
}

void rd_art_tracks(uint16_t *fb, const rd_view_t *v, const rd_geom_t *sg, int y0, int y1)
{
    const widths_t w = widths(v, sg);
    const int nt = sg->ntracks;
    float bx0[RD_MAX_TRACKS], bx1[RD_MAX_TRACKS], by0[RD_MAX_TRACKS], by1[RD_MAX_TRACKS];
    float plate[RD_MAX_TRACKS];
    float ux0 = 1e9f, ux1 = -1e9f, uy0 = 1e9f, uy1 = -1e9f;
    for (int t = 0; t < nt; t++) {
        const rd_track_t *tr = &sg->tr[t];
        float m = tr->rad + w.S1 + 3.0f;
        bx0[t] = tr->cx - m;  bx1[t] = tr->cx + m;
        by0[t] = tr->cy - tr->len * 0.5f - m;  by1[t] = tr->cy + tr->len * 0.5f + m;
        plate[t] = rd_art_plate_radius(v, sg, t);
        if (bx0[t] < ux0) ux0 = bx0[t];
        if (bx1[t] > ux1) ux1 = bx1[t];
        if (by0[t] < uy0) uy0 = by0[t];
        if (by1[t] > uy1) uy1 = by1[t];
    }
    float mr, mg, mb;
    metal_color(v->mat.steel, &mr, &mg, &mb);
    const float lang = atan2f(LY, LX);

    int ry0 = y0 > (int)uy0 ? y0 : (int)uy0;
    int ry1 = y1 < (int)uy1 + 1 ? y1 : (int)uy1 + 1;
    int rx0 = (int)ux0 < 0 ? 0 : (int)ux0, rx1 = (int)ux1 + 1 > v->W ? v->W : (int)ux1 + 1;

    for (int y = ry0; y < ry1; y++) {
        if (y < 0 || y >= v->H) continue;
        uint16_t *row = fb + (size_t)y * v->W;
        const float fy = (float)y + 0.5f;
        for (int x = rx0; x < rx1; x++) {
            const float fx = (float)x + 0.5f;
            float sig[RD_MAX_TRACKS], sd[RD_MAX_TRACKS];
            float best = 1e9f;
            int   bt = -1, any = 0;
            for (int t = 0; t < nt; t++) {
                sig[t] = 1e9f;
                sd[t]  = 1e9f;
                if (fx < bx0[t] || fx > bx1[t] || fy < by0[t] || fy > by1[t]) continue;
                sd[t]  = rd_track_spine_dist(&sg->tr[t], fx, fy);
                sig[t] = sd[t] - sg->tr[t].rad;
                any = 1;
                float d = fabsf(sig[t]);
                if (d < best) { best = d; bt = t; }
            }
            if (!any) continue;

            float r, g, b;
            unpack565(row[x], &r, &g, &b);
            bool touched = false;

            /* radial direction of the best track at this pixel */
            float rx = 0, ry = 0;
            if (bt >= 0) {
                const rd_track_t *tr = &sg->tr[bt];
                float hl = tr->len * 0.5f;
                float yc = clampf(fy, tr->cy - hl, tr->cy + hl);
                float s = sd[bt] > 0.01f ? sd[bt] : 1.0f;
                rx = (fx - tr->cx) / s;
                ry = (fy - yc) / s;
            }

            if (bt >= 0 && best < w.G + 1.0f) {
                /* The groove: a U-shaped channel, dark, lit from the upper
                 * left, with a little of its wheel's colour. */
                float vv = clampf(sig[bt] / w.G, -1.0f, 1.0f);
                float nz = sqrtf(1.0f - vv * vv);
                float dot = -vv * rx * LX - vv * ry * LY + nz * LZ;
                float lum = 0.50f + 0.55f * sat(dot);
                uint32_t tc = COLORS[bt];
                /* the same wood cut into, darker, or a steel channel */
                float gr, gg, gb;
                if (v->mat.steel) {
                    gr = r * 0.30f + 58.0f;  gg = g * 0.30f + 60.0f;  gb = b * 0.30f + 66.0f;
                } else {
                    gr = r * 0.62f;  gg = g * 0.55f;  gb = b * 0.50f;
                }
                gr = (gr * 0.88f + CR(tc) * 0.12f * 0.6f) * lum;
                gg = (gg * 0.88f + CG(tc) * 0.12f * 0.6f) * lum;
                gb = (gb * 0.88f + CB(tc) * 0.12f * 0.6f) * lum;
                /* the bottom of the channel darker, worn smooth */
                float deep = 1.0f - 0.22f * (1.0f - vv * vv);
                float a = sat(w.G + 0.5f - best);
                r = r * (1 - a) + gr * deep * a;
                g = g * (1 - a) + gg * deep * a;
                b = b * (1 - a) + gb * deep * a;
                touched = true;
            } else if (bt >= 0 && best < w.G + w.L + 0.5f) {
                /* A lip: polished metal, rounded, on each side. Where the
                 * lip of one track would run through another's groove the
                 * groove above has won already. */
                float t = sat((best - w.G) / w.L);
                float sgn = sig[bt] > 0 ? 1.0f : -1.0f;
                float lr, lg, lb;
                rim_shade(t, rx * sgn, ry * sgn, mr, mg, mb, &lr, &lg, &lb);
                float a = sat(w.G + w.L + 0.5f - best) * sat(best - w.G + 0.5f + 1.0f);
                r = r * (1 - a) + lr * a;
                g = g * (1 - a) + lg * a;
                b = b * (1 - a) + lb * a;
                touched = true;
            } else {
                /* Inside a wheel: the colour stripe, then its plate. */
                for (int t = 0; t < nt; t++) {
                    float s = -sig[t];
                    if (s < w.S0 - 1.0f || s > 1e8f) continue;
                    bool clear = true;
                    for (int o = 0; o < nt; o++) {
                        if (o != t && fabsf(sig[o]) < w.S1 + 2.0f) { clear = false; break; }
                    }
                    if (!clear) continue;
                    uint32_t tc = COLORS[t];
                    if (s <= w.S1 + 1.0f) {
                        /* enamel, glossy, a highlight on its lit side */
                        float k = sat((s - w.S0) / (w.S1 - w.S0));
                        const rd_track_t *tr = &sg->tr[t];
                        float hl = tr->len * 0.5f;
                        float yc = clampf(fy, tr->cy - hl, tr->cy + hl);
                        float q = sd[t] > 0.01f ? sd[t] : 1.0f;
                        float px = (fx - tr->cx) / q, py = (fy - yc) / q;
                        float facing = -(px * LX + py * LY);     /* lit side of the ring: inner edge */
                        float lum = 0.80f + 0.22f * facing * (0.5f - k) * 2.0f + 0.10f * (1 - k);
                        float a = sat(s - (w.S0 - 0.5f)) * sat((w.S1 + 0.5f) - s) * 0.95f;
                        r = r * (1 - a) + CR(tc) * lum * a;
                        g = g * (1 - a) + CG(tc) * lum * a;
                        b = b * (1 - a) + CB(tc) * lum * a;
                        touched = true;
                    } else if (plate[t] > 0.0f && s >= w.P - 1.0f) {
                        /* the plate, a hair raised: turned wood or brushed
                         * steel, both the same all the way round, so it
                         * never shows that it turns (the spokes do) */
                        const rd_track_t *tr = &sg->tr[t];
                        float hl = tr->len * 0.5f;
                        float yc = clampf(fy, tr->cy - hl, tr->cy + hl);
                        float dx = fx - tr->cx, dy = fy - yc;
                        float rho = sd[t];
                        float edge = s - w.P;            /* from the plate's rim inwards */
                        float pr, pg, pb;
                        if (v->mat.steel) {
                            float th = atan2f(dy, dx);
                            float c = cosf(th - lang);
                            float c2 = c * c;
                            float sheen = c2 * c2 * c2 * c2;
                            float ring = vnoise(rho * 0.9f, (float)t * 17.0f) * 0.05f +
                                         vnoise(rho * 4.0f, (float)t * 3.0f) * 0.03f;
                            float lum = 0.72f + ring + 0.38f * sheen;
                            pr = 172 * lum;  pg = 176 * lum;  pb = 184 * lum;
                        } else {
                            float ring = sinf(rho * 0.55f + 2.0f * vnoise(rho * 0.05f, (float)t)) * 0.035f +
                                         vnoise(rho * 1.7f, (float)t * 9.0f) * 0.035f;
                            float lum = 0.94f + ring;
                            pr = 222 * lum;  pg = 184 * lum;  pb = 128 * lum;
                        }
                        /* its rim: rounded, lit on the upper left */
                        if (edge < 3.0f * v->s) {
                            float tt = sat(edge / (3.0f * v->s));
                            float q = rho > 0.01f ? rho : 1.0f;
                            float ax = -dx / q, ay = -dy / q;      /* inwards */
                            float slope = cosf(tt * PI_F * 0.5f) * 0.8f;
                            float nx = -ax * slope, ny = -ay * slope;
                            float nz = sqrtf(sat(1.0f - slope * slope));
                            float lum = 0.55f + 0.7f * sat(nx * LX + ny * LY + nz * LZ);
                            pr *= lum;  pg *= lum;  pb *= lum;
                        }
                        float a = sat(edge + 1.0f);
                        r = r * (1 - a) + pr * a;
                        g = g * (1 - a) + pg * a;
                        b = b * (1 - a) + pb * a;
                        touched = true;
                    } else if (s > w.S1 + 1.0f && s < w.P) {
                        /* the seam between stripe and plate */
                        r *= 0.55f;  g *= 0.55f;  b *= 0.55f;
                        touched = true;
                    }
                }
                /* the outer side of a lip throws a little shadow on the wood */
                if (!touched && bt >= 0 && sig[bt] > 0 && best < w.G + w.L + 3.0f * v->s) {
                    float a = 0.28f * (1.0f - (best - w.G - w.L) / (3.0f * v->s));
                    float lit = -(rx * LX + ry * LY);   /* a lip lit from that side casts none */
                    a *= sat(0.6f - lit);
                    r *= 1 - a;  g *= 1 - a;  b *= 1 - a;
                    touched = true;
                }
            }
            if (touched) {
                row[x] = rgb565f(r, g, b);
            }
        }
    }

    /* The sockets, a shade darker, and a raised brass ring round every
     * crossing: the pearls go there. Over the grooves, slot by slot. */
    for (int s = 0; s < sg->nslots; s++) {
        bool  cross = sg->owner2[s] >= 0;
        float R  = w.R;
        float ri = R + 0.8f * v->s, ro = R + 4.2f * v->s;
        float ext = cross ? ro : R + 1.0f;
        int x0 = (int)(sg->sx[s] - ext - 2), x1 = (int)(sg->sx[s] + ext + 2);
        int ya = (int)(sg->sy[s] - ext - 2), yb = (int)(sg->sy[s] + ext + 2);
        if (ya < y0) ya = y0;
        if (yb >= y1) yb = y1 - 1;
        for (int y = ya; y <= yb; y++) {
            if (y < 0 || y >= v->H) continue;
            for (int x = x0; x <= x1; x++) {
                if (x < 0 || x >= v->W) continue;
                float dx = (float)x + 0.5f - sg->sx[s], dy = (float)y + 0.5f - sg->sy[s];
                float d = sqrtf(dx * dx + dy * dy);
                float r, g, b;
                unpack565(fb[(size_t)y * v->W + x], &r, &g, &b);
                if (d < R + 0.5f) {
                    float q = d / R;
                    float k = 1.0f - 0.28f * sat(R + 0.5f - d) * (1.0f - 0.6f * q * q);
                    /* the socket's own rim: lit on the far side */
                    float rim = smooth(0.80f, 1.0f, q) * sat(-(dx * LX + dy * LY) / (d + 0.01f));
                    k += 0.18f * rim;
                    r *= k;  g *= k;  b *= k;
                }
                if (cross && d > ri - 1.0f && d < ro + 1.0f) {
                    float t = sat((d - ri) / (ro - ri));
                    float lr, lg, lb;
                    float q = d > 0.01f ? d : 1.0f;
                    rim_shade(t, dx / q, dy / q, 222, 176, 80, &lr, &lg, &lb);
                    float a = sat(d - ri + 1.0f) * sat(ro + 0.5f - d);
                    r = r * (1 - a) + lr * a;
                    g = g * (1 - a) + lg * a;
                    b = b * (1 - a) + lb * a;
                }
                fb[(size_t)y * v->W + x] = rgb565f(r, g, b);
            }
        }
    }
}

/* --------------------------------------------------------------------------
 * Sprites
 * -------------------------------------------------------------------------- */

static void put565a8(uint8_t *out, int size, int x, int y, float r, float g, float b, float a)
{
    uint16_t c = rgb565f(r, g, b);
    uint8_t *px = out + ((size_t)y * size + x) * 2;
    px[0] = (uint8_t)(c & 255);
    px[1] = (uint8_t)(c >> 8);
    out[(size_t)size * size * 2 + (size_t)y * size + x] = (uint8_t)clampf(a * 255.0f + 0.5f, 0, 255);
}

/* Beads: the sprite holds the bead and its shadow, lifted or not, with the
 * bead at the same place in both, so swapping one for the other in hand
 * does not move it. */
int rd_art_bead_size(int d)
{
    return (int)ceilf((float)d * 1.42f) + 4;
}

float rd_art_bead_center(int d)
{
    return (float)d * 0.5f + 2.0f;
}

/* The mark of a colour, 0..1 inside (antialiased), in bead units
 * (x, y from -1 to 1). */
static float shape_mask(int color, float x, float y, float px)
{
    float ax = fabsf(x), ay = fabsf(y);
    float d;
    switch (color) {
    case 0: {                                   /* ring */
        float rr = sqrtf(x * x + y * y);
        d = fabsf(rr - 0.30f) - 0.085f;
        break;
    }
    case 1:                                     /* square */
        d = (ax > ay ? ax : ay) - 0.27f;
        break;
    case 2: {                                   /* triangle, point up */
        /* apex (0, -0.34), base at y = 0.22 from x = -0.32 to 0.32 */
        float e1 = y - 0.22f;
        float e2 = 0.868f * ax - 0.496f * (y + 0.34f);
        d = e1 > e2 ? e1 : e2;
        break;
    }
    case 3:                                     /* diamond */
        d = (ax + ay) * 0.7071f - 0.25f;
        break;
    case 4: {                                   /* cross */
        float d1 = (ax - 0.30f > ay - 0.09f ? ax - 0.30f : ay - 0.09f);
        float d2 = (ay - 0.30f > ax - 0.09f ? ay - 0.30f : ax - 0.09f);
        d = d1 < d2 ? d1 : d2;
        break;
    }
    default:
        return 0.0f;
    }
    return sat(0.5f - d / px);
}

void rd_art_bead(uint8_t *out, int d, int color, bool lifted, bool shape)
{
    const int   size = rd_art_bead_size(d);
    const float c    = rd_art_bead_center(d);
    const float R    = (float)d * 0.5f;
    const uint32_t base = COLORS[color < 0 || color >= RD_NCOLORS ? 0 : color];
    const bool  pearl = (color == RD_PEARL);
    const float soff  = lifted ? 0.20f * (float)d : 0.07f * (float)d;
    const float sblur = lifted ? 0.20f * (float)d : 0.09f * (float)d;
    const float sop   = lifted ? 0.34f : 0.55f;
    float hx = LX, hy = LY, hz = LZ + 1.0f;
    float hn = sqrtf(hx * hx + hy * hy + hz * hz);
    hx /= hn;  hy /= hn;  hz /= hn;
    const float br = CR(base), bg = CG(base), bb = CB(base);

    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float dx = (float)x + 0.5f - c, dy = (float)y + 0.5f - c;
            float dist = sqrtf(dx * dx + dy * dy);
            float ab = sat(R + 0.5f - dist);

            /* the shadow: the same disc, down and right, soft */
            float sx = dx - soff * 0.75f, sy = dy - soff;
            float sdist = sqrtf(sx * sx + sy * sy);
            float as = sop * sat((R + sblur * 0.5f - sdist) / sblur);
            as *= as > 0 ? 1.0f : 0.0f;

            float r = 0, g = 0, b = 0;
            if (ab > 0.0f) {
                float q  = sat(dist / R);
                if (q > 0.999f) q = 0.999f;
                float nx = dx / R, ny = dy / R;
                float nz = sqrtf(1.0f - q * q);
                float ndl = nx * LX + ny * LY + nz * LZ;
                float diff = sat(ndl * 0.85f + 0.15f);
                float nh   = sat(nx * hx + ny * hy + nz * hz);
                float fres = 1.0f - nz;
                float f2 = fres * fres;
                if (pearl) {
                    /* Nacre: soft white, pink one side of the light and
                     * green-blue the other, a broad sheen. */
                    float k = 0.62f + 0.45f * diff;
                    float side = nx * 0.8f - ny * 0.6f;
                    r = (br + 14.0f * side + 6.0f) * k;
                    g = (bg - 6.0f * side + 2.0f) * k;
                    b = (bb - 16.0f * side + 4.0f) * k;
                    float sp = powf(nh, 14.0f) * 0.55f + powf(nh, 90.0f) * 0.6f;
                    r += 255 * sp;  g += 255 * sp;  b += 255 * sp;
                    r *= 1.0f - 0.25f * f2;  g *= 1.0f - 0.25f * f2;  b *= 1.0f - 0.22f * f2;
                } else {
                    /* Glass: the body lit by the light, and the light that
                     * went through it glowing on the far side, low right. */
                    float k = 0.22f + 0.78f * diff;
                    float gx = -LX, gy = -LY;
                    float gl = sat((nx * gx + ny * gy) * 1.15f - 0.15f) * (0.4f + 0.6f * nz);
                    gl = gl * gl;
                    r = br * k + (br * 0.6f + 255 * 0.4f) * gl * 0.55f;
                    g = bg * k + (bg * 0.6f + 255 * 0.4f) * gl * 0.55f;
                    b = bb * k + (bb * 0.6f + 255 * 0.4f) * gl * 0.55f;
                    /* the rim darker, with a warm reflection of the board */
                    float rim = f2 * fres;
                    r = r * (1.0f - 0.55f * rim) + 120.0f * rim * 0.35f;
                    g = g * (1.0f - 0.55f * rim) +  80.0f * rim * 0.35f;
                    b = b * (1.0f - 0.55f * rim) +  40.0f * rim * 0.35f;
                    /* a hard highlight and a soft one, and the window */
                    float sp = powf(nh, 70.0f) * 1.1f + powf(nh, 9.0f) * 0.18f;
                    r += 255 * sp;  g += 255 * sp;  b += 255 * sp;
                }
                if (shape && !pearl) {
                    /* the mark, engraved: darker, with its lower edge lit */
                    float px = 1.0f / R;
                    float m = shape_mask(color, nx, ny, px);
                    if (m > 0.0f) {
                        float me = shape_mask(color, nx - 1.3f * px, ny - 1.3f * px, px);
                        float k2 = 1.0f - 0.38f * m;
                        r *= k2;  g *= k2;  b *= k2;
                        float lit = sat(m - me) * 0.45f;
                        r += 255 * lit;  g += 255 * lit;  b += 255 * lit;
                    }
                }
            }
            float a = ab + as * (1.0f - ab);
            if (a > 0.0f) {
                float k = ab / a;           /* the shadow is black */
                r *= k;  g *= k;  b *= k;
            }
            put565a8(out, size, x, y, r, g, b, a);
        }
    }
}

int rd_art_spokes_size(float r)
{
    return 2 * (int)ceilf(r) + 2;
}

void rd_art_spokes(uint8_t *out, float r, int n, float phase, int knob_r, bool steel)
{
    const int   size = rd_art_spokes_size(r);
    const float c    = (float)size * 0.5f;
    const float lw   = r * 0.030f + 0.9f;           /* half width of a line */
    const float pin  = r * 0.065f + 1.5f;
    const float rp   = r * 0.80f;                   /* the pins' circle   */
    const float r0   = (float)knob_r + 2.0f, r1 = rp - pin - 1.0f;
    float ca[RD_MAX_N], sa[RD_MAX_N];
    for (int k = 0; k < n && k < RD_MAX_N; k++) {
        float ang = ((float)k + phase) * (2.0f * PI_F / (float)n);
        ca[k] = cosf(ang);
        sa[k] = sinf(ang);
    }
    float mr, mg, mb;
    metal_color(!steel, &mr, &mg, &mb);     /* brass pins on steel, steel on wood */
    if (!steel) { mr = 216; mg = 174; mb = 86; }

    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float dx = (float)x + 0.5f - c, dy = (float)y + 0.5f - c;
            float rr = sqrtf(dx * dx + dy * dy);
            float r_ = 0, g_ = 0, b_ = 0, a = 0;
            /* an engraved ring just inside the pins */
            float ringd = fabsf(rr - (rp + pin + 3.0f));
            if (ringd < 1.2f && rr < r - 1.0f) {
                a = 0.30f * (1.0f - ringd / 1.2f);
            }
            for (int k = 0; k < n; k++) {
                /* along and across the spoke */
                float al = dx * ca[k] + dy * sa[k];
                float ac = -dx * sa[k] + dy * ca[k];
                if (al > r0 && al < r1) {
                    float e = fabsf(ac);
                    if (e < lw + 1.0f) {
                        float m = sat(lw + 0.5f - e);
                        if (m > a) {
                            a = m * 0.42f;
                            r_ = g_ = b_ = 0;
                        }
                        /* the engraving's lit far edge */
                        float edge = sat(1.0f - fabsf(e - lw)) * (ac * (-sa[k] * LX + ca[k] * LY) < 0 ? 0.25f : 0.0f);
                        if (edge > 0.01f) { r_ = g_ = b_ = 255; a = edge; }
                    }
                }
                /* the pin, a little brass dome */
                float px = dx - rp * ca[k], py = dy - rp * sa[k];
                float pd = sqrtf(px * px + py * py);
                if (pd < pin + 1.0f) {
                    float pa = sat(pin + 0.5f - pd);
                    float q = pd / pin;
                    if (q > 0.999f) q = 0.999f;
                    float nz = sqrtf(1.0f - q * q);
                    float dif = sat((px / pin) * LX + (py / pin) * LY + nz * LZ);
                    float lum = 0.35f + 0.85f * dif;
                    float sp = powf(dif, 24.0f);
                    float pr = mr * lum + 255 * sp, pg = mg * lum + 255 * sp, pb = mb * lum + 255 * sp;
                    r_ = r_ * (1 - pa) + pr * pa;
                    g_ = g_ * (1 - pa) + pg * pa;
                    b_ = b_ * (1 - pa) + pb * pa;
                    a  = a * (1 - pa) + pa;
                }
            }
            put565a8(out, size, x, y, r_, g_, b_, a);
        }
    }
}

int rd_art_knob_size(int r)
{
    return 2 * r + 8;
}

void rd_art_knob(uint8_t *out, int r, int color, bool steel)
{
    const int   size = rd_art_knob_size(r);
    const float c  = (float)r + 3.0f;
    const float RK = (float)r, RI = RK * 0.56f;
    const uint32_t tc = COLORS[color < 0 || color >= RD_NCOLORS ? 0 : color];
    float kr0, kg0, kb0;
    if (steel) { kr0 = 190; kg0 = 194; kb0 = 202; }
    else       { kr0 = 150; kg0 = 98;  kb0 = 58; }
    const float lang = atan2f(LY, LX);

    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float dx = (float)x + 0.5f - c, dy = (float)y + 0.5f - c;
            float d = sqrtf(dx * dx + dy * dy);
            float r_ = 0, g_ = 0, b_ = 0;
            /* its shadow, down and right */
            float sx = dx - RK * 0.10f, sy = dy - RK * 0.14f;
            float sd = sqrtf(sx * sx + sy * sy);
            float as = 0.45f * sat((RK + 3.0f - sd) / 5.0f);
            float ak = 0.0f;
            if (d < RK + 0.5f) {
                ak = sat(RK + 0.5f - d);
                float q  = sat(d / RK);
                float nz = sqrtf(sat(1.0f - q * q * 0.80f));
                float nx = dx / RK, ny = dy / RK;
                float ndl = nx * LX + ny * LY + nz * LZ;
                float lum = 0.45f + 0.70f * sat(ndl);
                float kr = kr0 * lum, kg = kg0 * lum, kb = kb0 * lum;
                if (steel) {
                    float th = atan2f(dy, dx);
                    float cc = cosf(th - lang);
                    float sh = cc * cc;  sh = sh * sh;  sh = sh * sh;
                    kr += 60 * sh;  kg += 60 * sh;  kb += 64 * sh;
                } else {
                    float ring = sinf(d * 1.3f) * 0.05f;
                    kr *= 1 + ring;  kg *= 1 + ring;  kb *= 1 + ring;
                }
                /* a fine groove round the inlay */
                if (fabsf(d - (RI + 2.0f)) < 1.0f) {
                    kr *= 0.6f;  kg *= 0.6f;  kb *= 0.6f;
                }
                if (d < RI + 0.5f) {
                    float ai = sat(RI + 0.5f - d);
                    float qi = d / RI;
                    float nzi = sqrtf(sat(1.0f - qi * qi));
                    float dot = (dx / RI) * LX + (dy / RI) * LY + nzi * LZ;
                    float li = 0.40f + 0.75f * sat(dot);
                    float spec = dot > 0.92f ? (dot - 0.92f) / 0.08f : 0.0f;
                    float ir = CR(tc) * li + 255.0f * spec * 0.85f;
                    float ig = CG(tc) * li + 255.0f * spec * 0.85f;
                    float ib = CB(tc) * li + 255.0f * spec * 0.85f;
                    kr = kr * (1 - ai) + ir * ai;
                    kg = kg * (1 - ai) + ig * ai;
                    kb = kb * (1 - ai) + ib * ai;
                }
                r_ = kr;  g_ = kg;  b_ = kb;
            }
            float a = ak + as * (1.0f - ak);
            if (a > 0.0f) {
                float k = ak / a;
                r_ *= k;  g_ *= k;  b_ *= k;
            }
            put565a8(out, size, x, y, r_, g_, b_, a);
        }
    }
}

/* --------------------------------------------------------------------------
 * Stars
 * -------------------------------------------------------------------------- */

void rd_art_star(uint8_t *out, int size, bool lit)
{
    const float cx = (float)size * 0.5f, cy = (float)size * 0.54f;
    const float ro = (float)size * 0.48f, ri = ro * 0.47f;
    float vx[10], vy[10];
    for (int i = 0; i < 10; i++) {
        float ang = -PI_F / 2.0f + (float)i * PI_F / 5.0f;
        float rr  = (i & 1) ? ri : ro;
        vx[i] = cx + rr * cosf(ang);
        vy[i] = cy + rr * sinf(ang);
    }
    /* each facet (centre, v[i], v[i+1]) leans away from the centre across
     * its outer edge */
    float fnx[10], fny[10];
    for (int i = 0; i < 10; i++) {
        int j = (i + 1) % 10;
        float ex = vx[j] - vx[i], ey = vy[j] - vy[i];
        float n = sqrtf(ex * ex + ey * ey);
        fnx[i] = ey / n;
        fny[i] = -ex / n;
        /* point it outwards */
        float mx = (vx[i] + vx[j]) * 0.5f - cx, my = (vy[i] + vy[j]) * 0.5f - cy;
        if (fnx[i] * mx + fny[i] * my < 0) { fnx[i] = -fnx[i]; fny[i] = -fny[i]; }
    }
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float acc_r = 0, acc_g = 0, acc_b = 0;
            int   cov = 0;
            for (int sy = 0; sy < 3; sy++) {
                for (int sx = 0; sx < 3; sx++) {
                    float px = (float)x + (sx + 0.5f) / 3.0f;
                    float py = (float)y + (sy + 0.5f) / 3.0f;
                    bool in = false;
                    for (int i = 0, j = 9; i < 10; j = i++) {
                        if (((vy[i] > py) != (vy[j] > py)) &&
                            (px < (vx[j] - vx[i]) * (py - vy[i]) / (vy[j] - vy[i]) + vx[i])) {
                            in = !in;
                        }
                    }
                    if (!in) continue;
                    cov++;
                    /* which facet: by angle */
                    float ang = atan2f(py - cy, px - cx) + PI_F / 2.0f;
                    while (ang < 0) ang += 2.0f * PI_F;
                    int f = (int)(ang / (PI_F / 5.0f)) % 10;
                    float tilt = 0.55f;
                    float nx = fnx[f] * tilt, ny = fny[f] * tilt, nz = sqrtf(1.0f - tilt * tilt);
                    float dif = sat(nx * LX + ny * LY + nz * LZ);
                    float r, g, b;
                    if (lit) {
                        float k = 0.45f + 0.75f * dif;
                        r = 255 * k;  g = 196 * k;  b = 40 * k;
                        float sp = powf(dif, 12.0f);
                        r += 60 * sp;  g += 70 * sp;  b += 120 * sp;
                    } else {
                        float k = 0.55f + 0.5f * dif;
                        r = 70 * k;  g = 64 * k;  b = 62 * k;
                    }
                    acc_r += r;  acc_g += g;  acc_b += b;
                }
            }
            if (!cov) {
                put565a8(out, size, x, y, 0, 0, 0, 0);
                continue;
            }
            /* a thin dark outline where the coverage falls off */
            float a = (float)cov / 9.0f;
            float k = a < 1.0f ? 0.55f + 0.45f * a : 1.0f;
            put565a8(out, size, x, y, acc_r / cov * k, acc_g / cov * k, acc_b / cov * k, a);
        }
    }
}

/* --------------------------------------------------------------------------
 * Layouts
 * -------------------------------------------------------------------------- */

void rd_art_bounds(const rd_geom_t *g, float *x0, float *y0, float *x1, float *y1)
{
    float m = (float)g->bead_d * 0.5f + 9.0f;    /* the lips and the rings */
    float a = 1e9f, b = 1e9f, c = -1e9f, d = -1e9f;
    for (int t = 0; t < g->ntracks; t++) {
        const rd_track_t *tr = &g->tr[t];
        float l = tr->cx - tr->rad - m, r = tr->cx + tr->rad + m;
        float u = tr->cy - tr->len * 0.5f - tr->rad - m, w = tr->cy + tr->len * 0.5f + tr->rad + m;
        if (l < a) a = l;
        if (u < b) b = u;
        if (r > c) c = r;
        if (w > d) d = w;
    }
    *x0 = a;  *y0 = b;  *x1 = c;  *y1 = d;
}

void rd_art_thumb(uint8_t *out, int size, const rd_geom_t *g)
{
    float x0, y0, x1, y1;
    rd_art_bounds(g, &x0, &y0, &x1, &y1);
    float bw = x1 - x0, bh = y1 - y0;
    float s = ((float)size - 4.0f) / (bw > bh ? bw : bh);
    float ox = ((float)size - bw * s) * 0.5f - x0 * s;
    float oy = ((float)size - bh * s) * 0.5f - y0 * s;
    const float lw = (float)g->bead_d * s * 0.34f;      /* half width of a track */
    const float br = (float)g->bead_d * s * 0.46f;      /* a bead */

    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float px = ((float)x + 0.5f - ox) / s, py = ((float)y + 0.5f - oy) / s;
            float a = 0, r = 0, gg = 0, b = 0;
            for (int t = 0; t < g->ntracks; t++) {
                float d = fabsf(rd_track_spine_dist(&g->tr[t], px, py) - g->tr[t].rad) * s;
                float m = sat(lw + 0.5f - d);
                if (m > a) {
                    a = m;
                    r = 70;  gg = 42;  b = 22;
                }
            }
            for (int k = 0; k < g->nslots; k++) {
                float dx = ((float)x + 0.5f) - (ox + g->sx[k] * s);
                float dy = ((float)y + 0.5f) - (oy + g->sy[k] * s);
                float d = sqrtf(dx * dx + dy * dy);
                if (d > br + 1.0f) continue;
                float m = sat(br + 0.5f - d);
                uint32_t c = COLORS[g->goal[k]];
                float q = d / br;
                float lum = 0.75f + 0.45f * sat(-(dx * LX + dy * LY) / (br + 0.01f)) - 0.2f * q * q;
                float hl = sat(1.0f - sqrtf((dx + br * 0.35f) * (dx + br * 0.35f) +
                                            (dy + br * 0.40f) * (dy + br * 0.40f)) / (br * 0.35f));
                float cr = CR(c) * lum + 255 * hl * 0.7f;
                float cg = CG(c) * lum + 255 * hl * 0.7f;
                float cb = CB(c) * lum + 255 * hl * 0.7f;
                r  = r * (1 - m) + cr * m;
                gg = gg * (1 - m) + cg * m;
                b  = b * (1 - m) + cb * m;
                a  = a * (1 - m) + m;
            }
            put565a8(out, size, x, y, r, gg, b, a);
        }
    }
}

void rd_art_fit(const rd_geom_t *g, rd_view_t *v, rd_geom_t *sg, float smax)
{
    float x0, y0, x1, y1;
    rd_art_bounds(g, &x0, &y0, &x1, &y1);
    const float pad = 10.0f;
    float aw = (float)(v->fx1 - v->fx0) - 2.0f * pad, ah = (float)(v->fy1 - v->fy0) - 2.0f * pad;
    float s = aw / (x1 - x0);
    if (ah / (y1 - y0) < s) s = ah / (y1 - y0);
    if (s > smax) s = smax;
    float ox = (float)(v->fx0 + v->fx1) * 0.5f - (x0 + x1) * 0.5f * s;
    float oy = (float)(v->fy0 + v->fy1) * 0.5f - (y0 + y1) * 0.5f * s;
    v->s = s;
    *sg = *g;
    for (int t = 0; t < g->ntracks; t++) {
        sg->tr[t].cx  = ox + g->tr[t].cx * s;
        sg->tr[t].cy  = oy + g->tr[t].cy * s;
        sg->tr[t].len = g->tr[t].len * s;
        sg->tr[t].rad = g->tr[t].rad * s;
    }
    for (int k = 0; k < g->nslots; k++) {
        sg->sx[k] = ox + g->sx[k] * s;
        sg->sy[k] = oy + g->sy[k] * s;
    }
    sg->bead_d = (int)((float)g->bead_d * s + 0.5f);
}

void rd_art_view(rd_view_t *v, int W, int H)
{
    memset(v, 0, sizeof(*v));
    v->W = W;
    v->H = H;
    v->frame = 22;
    const int F = v->frame;
    if (H >= W) {
        v->fx0 = 14 + F;          v->fx1 = W - 14 - F;
        v->fy0 = 150 + F;         v->fy1 = H - 178 - F;
    } else {
        v->fx0 = 14 + F;          v->fx1 = W - 350 - F;
        v->fy0 = 14 + F;          v->fy1 = H - 14 - F;
    }
    v->s = 1.0f;
}
