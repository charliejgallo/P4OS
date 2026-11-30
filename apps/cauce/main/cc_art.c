/*
 * CAUCE - the art (see cc_art.h)
 *
 * Per pixel and in single-precision floats, which the P4's FPU does; the
 * transcendentals in the inner loops are square roots and the odd powf on
 * a screw head, and the wood's waves come from a 256-entry sine table. The
 * pieces are painted when a level opens (15 to 35 squares of 110 to 165 px),
 * the box once, the ball every frame it moves (a sprite of some 60 px).
 */
#include "cc_art.h"

#include <math.h>
#include <string.h>

#define PI_F 3.14159265f

/* The light, from the upper left and above. */
static const float LX = -0.48f, LY = -0.58f, LZ = 0.66f;

/* The felt in the tray. */
#define FELT_R 30.0f
#define FELT_G 62.0f
#define FELT_B 47.0f

static float *s_sin;
static int    s_wood;

/* fminf and fmaxf are not in the firmware's symbol table. */
static inline float minf(float a, float b) { return a < b ? a : b; }
static inline float maxf(float a, float b) { return a > b ? a : b; }

static inline float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline float mixf(float a, float b, float t)
{
    return a + (b - a) * t;
}

static inline float smooth(float e0, float e1, float x)
{
    float t = clampf((x - e0) / (e1 - e0), 0, 1);
    return t * t * (3.0f - 2.0f * t);
}

static inline uint16_t rgb565f(float r, float g, float b)
{
    int ri = (int)clampf(r, 0, 255), gi = (int)clampf(g, 0, 255), bi = (int)clampf(b, 0, 255);
    return (uint16_t)(((ri >> 3) << 11) | ((gi >> 2) << 5) | (bi >> 3));
}

void cc_art_init(float *lut)
{
    s_sin = lut;
    for (int i = 0; i < 256; i++) {
        lut[i] = sinf((float)i * (2.0f * PI_F / 256.0f));
    }
}

void cc_art_set_wood(int wood)
{
    s_wood = wood < 0 ? 0 : (wood > 2 ? 2 : wood);
}

static inline float fsin(float x)
{
    int i = (int)(x * (256.0f / (2.0f * PI_F)) + 65536.0f);
    return s_sin[i & 255];
}

/* A hash of the pixel, -1..1: grit that is the same on every call. */
static inline float grit(int x, int y, uint32_t seed)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (float)((h >> 16) & 1023) / 511.5f - 1.0f;
}

/* Value noise, smooth, -1..1, about one feature every 'cell' pixels. */
static float vnoise(float x, float y, float cell, uint32_t seed)
{
    x /= cell;
    y /= cell;
    int xi = (int)floorf(x), yi = (int)floorf(y);
    float fx = x - (float)xi, fy = y - (float)yi;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    float a = grit(xi, yi, seed), b = grit(xi + 1, yi, seed);
    float c = grit(xi, yi + 1, seed), d = grit(xi + 1, yi + 1, seed);
    return mixf(mixf(a, b, fx), mixf(c, d, fx), fy);
}

/* --------------------------------------------------------------------------
 * Wood
 * -------------------------------------------------------------------------- */

typedef struct {
    float p1, p2, p3;       /* phases                              */
    float lean;             /* how much the grain leans            */
    float tint;             /* each piece a shade lighter or darker */
    bool  across;           /* grain north-south instead of east-west */
} grain_t;

static grain_t grain_of(uint32_t seed)
{
    uint32_t h = seed * 2654435761u + 0x9E3779B9u;
    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    grain_t g;
    g.p1     = (float)(h & 255) * 0.0245f;
    g.p2     = (float)((h >> 8) & 255) * 0.0245f;
    g.p3     = (float)((h >> 16) & 255) * 0.0245f;
    g.lean   = ((float)((h >> 24) & 15) - 7.5f) * 0.012f;
    g.tint   = ((float)((h >> 4) & 7) - 3.5f) * 0.016f;
    g.across = (h >> 28) & 1;
    return g;
}

/* lum around 1 and the dark streaks' weight, 0..1. u runs along the grain;
 * k scales a piece of any size to the look of a 96 px one. */
static void wood(const grain_t *g, float u, float w, float k, int x, int y, uint32_t seed,
                 float *lum, float *line)
{
    u *= k;
    w *= k;
    w += u * g->lean;
    float v = w * 0.46f + 1.6f * fsin(u * 0.034f + g->p1) +
              0.45f * fsin(u * 0.100f + w * 0.05f + g->p2);
    float wv = 0.5f + 0.5f * fsin(v);
    float l = wv * wv;
    l = l * l * l;
    /* Fine pores along the grain: streaks of grit stretched along u. */
    float pore = grit((int)(u * 0.25f), (int)(w * 2.2f), seed + 5);
    float figure = fsin(u * 0.017f + w * 0.031f + g->p3 + 0.5f * fsin(v * 0.21f));
    *line = l;
    *lum = (1.0f + g->tint) * (1.0f - 0.16f * l + 0.05f * figure + 0.03f * pore +
                               0.018f * grit(x, y, seed));
}

/* --------------------------------------------------------------------------
 * Screws
 * -------------------------------------------------------------------------- */

/* A dome head of radius R at (cx, cy) seen at (fx, fy), with its slot (a
 * cross if 'phillips') turned by 'ang', and its shadow. brass or steel.
 * Returns true if the pixel was touched. */
static bool screw_at(float fx, float fy, float cx, float cy, float R, float ang, bool phillips,
                     bool brass, float *r, float *g, float *b)
{
    float dx = fx - cx, dy = fy - cy;
    float dist = sqrtf(dx * dx + dy * dy);
    if (dist > R + 3.0f) {
        return false;
    }
    /* The countersink: a dark ring round the head, and a shadow down-right. */
    float sx = dx - R * 0.16f, sy = dy - R * 0.22f;
    float sd = sqrtf(sx * sx + sy * sy);
    float sh = 0.55f * clampf((R + 1.6f - sd) / 2.0f, 0, 1);
    *r *= 1 - sh; *g *= 1 - sh; *b *= 1 - sh;

    float a = clampf(R + 0.5f - dist, 0, 1);
    if (a <= 0) return true;
    float q  = clampf(dist / R, 0, 0.999f);
    float nx = dx / R * 0.8f, ny = dy / R * 0.8f, nz = sqrtf(maxf(0.0f, 1 - 0.64f * q * q));
    float diff = clampf(nx * LX + ny * LY + nz * LZ, 0, 1);
    float k = 0.32f + 0.80f * diff;
    float hr, hg, hb;
    if (brass) {
        hr = 214 * k; hg = 170 * k; hb = 84 * k;
    } else {
        hr = 176 * k; hg = 180 * k; hb = 190 * k;
    }
    float spec = clampf(nx * -0.33f + ny * -0.40f + nz * 0.85f, 0, 1);
    spec = spec * spec;
    spec = spec * spec;
    spec = spec * spec;
    spec = spec * spec;                      /* ^16 */
    hr += 150 * spec; hg += 145 * spec; hb += 130 * spec;
    /* The slot. */
    float ca = cosf(ang), sa = sinf(ang);
    float u = ca * dx + sa * dy, w = -sa * dx + ca * dy;
    float half = maxf(0.7f, R * 0.13f);
    float slot = 0;
    if (fabsf(w) < half + 0.5f && fabsf(u) < R * 0.80f) slot = clampf(half + 0.5f - fabsf(w), 0, 1);
    if (phillips && fabsf(u) < half + 0.5f && fabsf(w) < R * 0.80f) {
        slot = maxf(slot, clampf(half + 0.5f - fabsf(u), 0, 1));
    }
    if (slot > 0) {
        /* Its lit wall: the side of the slot facing away from the light. */
        float lit = (w * (-sa * LX + ca * LY) > 0) ? 0.55f : 0.0f;
        float t = slot;
        hr = mixf(hr, 40 + 60 * lit, t); hg = mixf(hg, 36 + 52 * lit, t); hb = mixf(hb, 34 + 40 * lit, t);
    }
    /* The rim. */
    float rim = clampf(dist - (R - 1.2f), 0, 1);
    hr *= 1 - 0.40f * rim; hg *= 1 - 0.40f * rim; hb *= 1 - 0.40f * rim;
    *r = mixf(*r, hr, a); *g = mixf(*g, hg, a); *b = mixf(*b, hb, a);
    return true;
}

/* --------------------------------------------------------------------------
 * The box
 * -------------------------------------------------------------------------- */

int cc_art_frame(int inner)
{
    int f = (inner * 4 + 50) / 100;
    return f < 10 ? 10 : f;
}

/* Felt: fibres and a gentle mottling. lum around 1. */
static float felt(int x, int y)
{
    float n = 0.05f * grit(x, y, 911) + 0.035f * grit(x >> 1, y >> 1, 912) +
              0.04f * vnoise((float)x, (float)y, 23.0f, 913) + 0.03f * vnoise((float)x, (float)y, 7.0f, 914);
    return 1.0f + n;
}

void cc_art_box(uint16_t *fb, int w, int h, int ix, int iy, int inner, uint32_t seed)
{
    const float W = (float)w, H = (float)h;
    const float F = (float)ix;                  /* the frame's width     */
    const float rad = F * 0.85f;
    const float bg_r = 18, bg_g = 13, bg_b = 10;
    const float sw = maxf(8.0f, F * 0.55f);     /* the lip's shadow       */
    const float screw_r = maxf(3.5f, F * 0.21f);
    grain_t gr = grain_of(seed);
    const float k = 96.0f / maxf(80.0f, (float)inner / 5.0f);

    for (int y = 0; y < h; y++) {
        uint16_t *row = fb + (size_t)y * w;
        for (int x = 0; x < w; x++) {
            float fx = (float)x + 0.5f, fy = (float)y + 0.5f;
            /* The tray: felt, shaded under the lip on the top and left (the
             * light comes from there) and a little round the rest. */
            if (x >= ix && y >= iy && x < ix + inner && y < iy + inner) {
                float dt = fy - iy, dl = fx - ix, db = iy + inner - fy, dr = ix + inner - fx;
                float sh = maxf(1.0f - smooth(0, sw, dt), 1.0f - smooth(0, sw * 0.8f, dl)) * 0.62f;
                sh = maxf(sh, (1.0f - smooth(0, 5.0f, minf(db, dr))) * 0.30f);
                /* A light falloff to the corners, as felt under a lamp. */
                float cx = (fx - ix) / inner - 0.45f, cy = (fy - iy) / inner - 0.42f;
                float vig = 1.0f - 0.22f * (cx * cx + cy * cy);
                float l = felt(x, y) * vig * (1.0f - sh);
                row[x] = rgb565f(FELT_R * l, FELT_G * l, FELT_B * l);
                continue;
            }
            /* The frame's outline, rounded. */
            float qx = fabsf(fx - W * 0.5f) - (W * 0.5f - rad);
            float qy = fabsf(fy - H * 0.5f) - (H * 0.5f - rad);
            float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
            float sd = sqrtf(ox * ox + oy * oy) + minf(maxf(qx, qy), 0.0f) - rad;
            if (sd > 0.5f) {
                row[x] = rgb565f(bg_r, bg_g, bg_b);
                continue;
            }
            float cover = clampf(0.5f - sd, 0, 1);

            /* Walnut, the grain along each side of the frame, mitred. */
            float dl = fx, dr = W - fx, dt = fy, db = H - fy;
            float mh = minf(dt, db), mv = minf(dl, dr);
            bool horiz = mh < mv;
            float lum, line;
            wood(&gr, horiz ? fx : fy, horiz ? fy : fx, k, x, y, seed + (horiz ? 0u : 17u),
                 &lum, &line);
            float r = 112.0f * lum, g = 70.0f * lum * (1 - 0.08f * line),
                  b = 42.0f * lum * (1 - 0.14f * line);
            /* A satin sheen along the frame. */
            float sheen = 0.10f * (1.0f - (fx + fy) / (W + H));
            r *= 1 + sheen; g *= 1 + sheen; b *= 1 + sheen;

            /* The mitre: a hairline where the two pieces meet. */
            if (mh < F + 1 && mv < F + 1) {
                float seam = fabsf(mh - mv);
                if (seam < 1.2f) {
                    float t = 0.45f * (1.0f - seam / 1.2f);
                    r *= 1 - t; g *= 1 - t; b *= 1 - t;
                }
            }

            /* The outer edge rounded over: lit up and left. */
            float e_out = -sd;
            float rb = maxf(4.0f, F * 0.22f);
            if (e_out < rb) {
                float t = 1.0f - e_out / rb;
                float nx = 0, ny = 0;
                if (dl < rb) nx = -1; else if (dr < rb) nx = 1;
                if (dt < rb) ny = -1; else if (db < rb) ny = 1;
                if (qx > 0 && qy > 0) {
                    float l = sqrtf(qx * qx + qy * qy);
                    nx = (fx < W * 0.5f ? -qx : qx) / l;
                    ny = (fy < H * 0.5f ? -qy : qy) / l;
                }
                float kk = 1.0f + 0.75f * t * (nx * LX + ny * LY) / 0.753f;
                kk *= 1.0f - 0.25f * t * t;
                r *= kk; g *= kk; b *= kk;
            }

            /* The inner chamfer going down to the felt: the sides that face
             * the light (bottom and right of the opening) catch it. */
            float ein_x = (fy >= iy - 0.5f && fy <= iy + inner + 0.5f)
                              ? minf(fabsf(fx - ix), fabsf(fx - (ix + inner))) : 99.0f;
            float ein_y = (fx >= ix - 0.5f && fx <= ix + inner + 0.5f)
                              ? minf(fabsf(fy - iy), fabsf(fy - (iy + inner))) : 99.0f;
            float cw = maxf(3.0f, F * 0.16f);
            float ein = minf(ein_x, ein_y);
            if (ein < cw) {
                float nx = 0, ny = 0;
                if (ein_x <= ein_y) nx = fx < ix + 1 ? 1.0f : -1.0f;
                else ny = fy < iy + 1 ? 1.0f : -1.0f;
                float kk = 1.0f + 0.8f * (nx * LX + ny * LY) / 0.753f;
                float t = 1.0f - ein / cw;
                kk = mixf(1.0f, kk, smooth(0, 0.35f, t));
                r *= kk; g *= kk; b *= kk;
            }

            /* Brass screws in the four corners. */
            float scx = fx < W * 0.5f ? F * 0.56f : W - F * 0.56f;
            float scy = fy < H * 0.5f ? F * 0.56f : H - F * 0.56f;
            int corner = (fx < W * 0.5f ? 0 : 1) + (fy < H * 0.5f ? 0 : 2);
            screw_at(fx, fy, scx, scy, screw_r, 0.4f + 0.9f * (float)corner, false, true, &r, &g, &b);

            r = mixf(bg_r, r, cover); g = mixf(bg_g, g, cover); b = mixf(bg_b, b, cover);
            row[x] = rgb565f(r, g, b);
        }
    }
}

/* --------------------------------------------------------------------------
 * A piece
 * -------------------------------------------------------------------------- */

static const int8_t DXF[4] = { 0, 1, 0, -1 };
static const int8_t DYF[4] = { -1, 0, 1, 0 };

/* The channel nearest to a point: its signed distance from the centre line
 * and the direction in which that distance grows. */
typedef struct {
    float d, gx, gy;
} groove_t;

static void near_line(groove_t *best, float d, float gx, float gy)
{
    if (fabsf(d) < fabsf(best->d)) {
        best->d = d;
        best->gx = gx;
        best->gy = gy;
    }
}

/* From the centre out to side 'side', with a round end at the centre. */
static void near_half(groove_t *best, float px, float py, int side)
{
    float dx = (float)DXF[side], dy = (float)DYF[side];
    float a = px * dx + py * dy;
    if (a >= 0) {
        float pxp = -dy, pyp = dx;
        near_line(best, px * pxp + py * pyp, pxp, pyp);
    } else {
        float r = sqrtf(px * px + py * py);
        if (r > 0.001f) near_line(best, r, px / r, py / r);
    }
}

/* A bend: the quarter circle round the corner the two sides share. */
static void near_bend(groove_t *best, float fx, float fy, float s, float kx, float ky)
{
    float dx = fx - kx * s, dy = fy - ky * s;
    float r = sqrtf(dx * dx + dy * dy);
    if (r > 0.001f) near_line(best, r - s * 0.5f, dx / r, dy / r);
}

/* Lit colour of a concave U at v = d / G (-1..1). */
static float u_light(float v, float gx, float gy)
{
    float nz = sqrtf(maxf(0.0f, 1.0f - v * v));
    float dot = -v * gx * LX - v * gy * LY + nz * LZ;
    return 0.24f + 0.86f * clampf(dot, 0, 1);
}

/* The arrow painted on the entry: coverage 0..1 at a point given in the
 * entry's own frame (u towards the opening, w across), in units of s. */
static float arrow_cover(float u, float w)
{
    const float tip = -0.245f, neck = -0.335f, tail = -0.44f;
    const float half_head = 0.10f, half_shaft = 0.034f;
    float aw = fabsf(w);
    if (u > tip || u < tail) return 0;
    if (u >= neck) {
        float lim = half_head * (tip - u) / (tip - neck);
        return aw <= lim ? 1.0f : 0.0f;
    }
    return aw <= half_shaft ? 1.0f : 0.0f;
}

static void put565a8(uint8_t *out, int size, int x, int y, float r, float g, float b, float a)
{
    uint16_t c = rgb565f(r, g, b);
    uint8_t *px = out + ((size_t)y * size + x) * 2;
    px[0] = (uint8_t)(c & 255);
    px[1] = (uint8_t)(c >> 8);
    out[(size_t)size * size * 2 + (size_t)y * size + x] = (uint8_t)clampf(a * 255.0f + 0.5f, 0, 255);
}

/* The woods of the movable pieces: maple, cherry, ash. */
static const float WOOD_RGB[3][3] = {
    { 228, 184, 126 },
    { 206, 128,  86 },
    { 238, 222, 190 },
};

void cc_art_piece(uint8_t *out, int s, const cc_board_t *b, int cell, uint32_t seed)
{
    const float S  = (float)s;
    const float c  = S * 0.5f;
    const float k  = 96.0f / S;
    const float m  = maxf(1.5f, S * 0.014f);        /* margin to the cell's edge */
    const float rr = S * 0.10f;                     /* corner rounding           */
    const float bw = maxf(3.0f, S * 0.055f);        /* bevel                     */
    const float G  = S * 0.165f;                    /* half width of the channel */
    const float so = maxf(1.5f, S * 0.018f);        /* the shadow's offset       */

    const int mat  = b->mat[cell];
    const int dir  = b->dir[cell];
    const int kind = b->kind[cell];
    const bool stained = mat == CC_START || mat == CC_EXIT;
    grain_t gr = grain_of(seed);

    /* Base colours by material. */
    float br, bg, bb;
    switch (mat) {
    case CC_START: br = 188; bg = 50;  bb = 36;  break;
    case CC_EXIT:  br = 38;  bg = 90;  bb = 178; break;
    case CC_STONE: br = 140; bg = 137; bb = 132; break;
    case CC_METAL: br = 156; bg = 162; bb = 172; break;
    default:
        br = WOOD_RGB[s_wood][0]; bg = WOOD_RGB[s_wood][1]; bb = WOOD_RGB[s_wood][2];
        break;
    }

    /* The screws' slots, each turned its own way. */
    float screw_ang[4];
    for (int i = 0; i < 4; i++) {
        uint32_t hh = (seed + (uint32_t)i * 97u) * 2654435761u;
        screw_ang[i] = (float)((hh >> 20) & 255) * (PI_F / 256.0f);
    }
    const float screw_R = maxf(3.5f, S * 0.058f);
    const float screw_at_ = S * 0.155f;

    for (int y = 0; y < s; y++) {
        for (int x = 0; x < s; x++) {
            const float fx = (float)x + 0.5f, fy = (float)y + 0.5f;
            const float px = fx - c, py = fy - c;

            /* The rounded square and its outward normal. */
            const float hx = c - m - rr;
            float qx = fabsf(px) - hx, qy = fabsf(py) - hx;
            float nx, ny, sd;
            if (qx > 0 && qy > 0) {
                float l = sqrtf(qx * qx + qy * qy);
                sd = l - rr;
                nx = (px > 0 ? qx : -qx) / l;
                ny = (py > 0 ? qy : -qy) / l;
            } else if (qx > qy) {
                sd = qx - rr;
                nx = px > 0 ? 1.0f : -1.0f;
                ny = 0;
            } else {
                sd = qy - rr;
                nx = 0;
                ny = py > 0 ? 1.0f : -1.0f;
            }

            /* Its shadow on the felt, down and to the right. */
            float shq_x = fabsf(px - so) - hx, shq_y = fabsf(py - so * 1.3f) - hx;
            float sox = shq_x > 0 ? shq_x : 0, soy = shq_y > 0 ? shq_y : 0;
            float ssd = sqrtf(sox * sox + soy * soy) + minf(maxf(shq_x, shq_y), 0.0f) - rr;
            float shadow = 0.55f * (1.0f - smooth(-so, so * 1.6f, ssd));

            if (sd >= 0.5f) {
                put565a8(out, s, x, y, 0, 0, 0, shadow);
                continue;
            }
            const float cover = clampf(0.5f - sd, 0, 1);
            const float e = -sd;            /* distance inside the edge */

            /* The surface. */
            float r, g, bl, line = 0;
            if (mat == CC_STONE) {
                /* Granite: mottled, with dark mica, white quartz and a few
                 * pink grains, and broad chisel facets. */
                float h = grit(x, y, seed);
                float mott = 0.08f * vnoise(fx, fy, S * 0.22f, seed + 1) +
                             0.05f * vnoise(fx, fy, S * 0.07f, seed + 2);
                float facet = 0.05f * fsin(fx * 0.045f * k + 1.3f * fsin(fy * 0.03f * k + gr.p1)) +
                              0.04f * fsin((fx - fy) * 0.03f * k + gr.p2);
                float lum = 1.0f + mott + facet + 0.04f * h;
                r = br * lum; g = bg * lum; bl = bb * lum;
                /* Crystals in clusters a few pixels across. */
                float cs = maxf(2.2f, S * 0.022f);
                float mica = vnoise(fx, fy, cs, seed + 7), quartz = vnoise(fx, fy, cs * 1.3f, seed + 8);
                float pink = vnoise(fx, fy, cs * 1.7f, seed + 9);
                float tm = smooth(0.52f, 0.68f, mica), tq = smooth(0.56f, 0.72f, quartz);
                float tp = smooth(0.55f, 0.70f, pink);
                r = mixf(r, 196, tp * 0.55f); g = mixf(g, 150, tp * 0.55f); bl = mixf(bl, 138, tp * 0.55f);
                r = mixf(r, 232, tq * 0.6f); g = mixf(g, 228, tq * 0.6f); bl = mixf(bl, 222, tq * 0.6f);
                r = mixf(r, 40, tm * 0.8f); g = mixf(g, 40, tm * 0.8f); bl = mixf(bl, 44, tm * 0.8f);
            } else if (mat == CC_METAL) {
                /* Brushed steel: fine lines along x and a wide sheen. */
                float rowh = grit(0, y, seed) * 0.045f + grit(x / 9, y, seed + 1) * 0.03f +
                             grit(x / 31, y, seed + 2) * 0.02f;
                float sheen = 0.12f * fsin((fx - fy) * 0.03f * k + gr.p1) +
                              0.06f * fsin((fx + fy * 0.3f) * 0.011f * k + gr.p2);
                float lum = 1.0f + rowh + sheen + 0.012f * grit(x, y, seed);
                r = br * lum; g = bg * lum; bl = bb * lum;
            } else {
                float lum;
                wood(&gr, gr.across ? fy : fx, gr.across ? fx : fy, k, x, y, seed, &lum, &line);
                float stain = stained ? 1.7f : (s_wood == 2 ? 1.6f : 1.0f); /* stain and pale ash show the grain more */
                float l2 = 1.0f - (1.0f - lum) * stain;
                r  = br * l2;
                g  = bg * l2 * (1 - 0.06f * line);
                bl = bb * l2 * (1 - 0.12f * line);
            }
            /* Varnish: a broad sheen from the upper left. */
            {
                float t = 0.5f - (fx + fy) / (2.0f * S);
                float kk = 1.0f + 0.08f * t;
                r *= kk; g *= kk; bl *= kk;
            }

            /* The bevel: rounded over, the edges facing the light brighter. */
            if (e < bw) {
                float t = 1.0f - e / bw;
                float tilt = t * t * 0.6f + t * 0.4f;
                float kk = 1.0f + 0.70f * tilt * (nx * LX + ny * LY) / 0.753f;
                kk *= 1.0f - 0.10f * tilt;
                r *= kk; g *= kk; bl *= kk;
            }
            /* A hairline at the very edge, where the bevel turns down. */
            if (e < 1.2f) {
                float kk = 0.80f + 0.2f * e / 1.2f;
                r *= kk; g *= kk; bl *= kk;
            }

            /* The channel. */
            groove_t gv = { 1e9f, 0, 0 };
            if (stained) {
                near_half(&gv, px, py, dir);
            } else if (mat != CC_STONE) {
                if (kind == CC_H || kind == CC_CROSS) near_line(&gv, py, 0, 1);
                if (kind == CC_V || kind == CC_CROSS) near_line(&gv, px, 1, 0);
                if (kind == CC_NE) near_bend(&gv, fx, fy, S, 1, 0);
                if (kind == CC_ES) near_bend(&gv, fx, fy, S, 1, 1);
                if (kind == CC_SW) near_bend(&gv, fx, fy, S, 0, 1);
                if (kind == CC_WN) near_bend(&gv, fx, fy, S, 0, 0);
            }

            float vdepth = gv.d / G;
            float ggx = gv.gx, ggy = gv.gy;
            /* The entry's well, a bowl a little wider than the channel. */
            if (mat == CC_START) {
                float rw = G * 1.22f;
                float dr = sqrtf(px * px + py * py);
                float v2 = dr / rw;
                if (v2 < fabsf(vdepth) && dr > 0.001f) {
                    vdepth = v2;
                    ggx = px / dr;
                    ggy = py / dr;
                }
            }
            float av = fabsf(vdepth);
            if (av < 1.0f + 2.0f / G) {
                /* The cut's edge: a dark line, and the corner on the side
                 * away from the light catches a glint. */
                float lip = clampf(1.0f - fabsf(av - 1.0f) * G / 1.6f, 0, 1);
                float face = (vdepth * (ggx * LX + ggy * LY));
                float kl = 1.0f - 0.32f * lip + (face < 0 ? 0.22f * lip * lip : 0.0f);
                r *= kl; g *= kl; bl *= kl;
            }
            if (av < 1.0f) {
                float lum = u_light(vdepth, ggx, ggy);
                float a = clampf((1.0f - av) * G + 0.5f, 0, 1);
                float fr, fg, fb;
                if (mat == CC_METAL) {
                    /* Polished: darker steel that shines on the lit wall. */
                    float sp = clampf(lum - 0.85f, 0, 1) * 3.0f;
                    fr = 104 * lum + 150 * sp; fg = 108 * lum + 152 * sp; fb = 118 * lum + 156 * sp;
                } else {
                    /* The cut wood: the same wood, its open fibres darker. */
                    float d = 0.58f - 0.10f * line;
                    fr = br * d * lum * 1.10f;
                    fg = bg * d * lum * 1.02f;
                    fb = bb * d * lum * 0.92f;
                    /* The floor worn smooth along the middle. */
                    float mid = 1.0f - av;
                    fr *= 1 + 0.08f * mid; fg *= 1 + 0.08f * mid; fb *= 1 + 0.08f * mid;
                }
                r = mixf(r, fr, a); g = mixf(g, fg, a); bl = mixf(bl, fb, a);
            }

            /* The exit's drop: a black hole with a brass ring. */
            if (mat == CC_EXIT) {
                float rh = G * 1.28f;
                float dr = sqrtf(px * px + py * py);
                if (dr < rh + 1.0f) {
                    float ring = maxf(3.0f, S * 0.035f);
                    if (dr > rh - ring) {
                        float t = (dr - (rh - ring)) / ring * 2.0f - 1.0f;   /* -1..1 */
                        float nz = sqrtf(maxf(0, 1 - t * t));
                        float rx = dr > 0.01f ? px / dr : 0, ry = dr > 0.01f ? py / dr : 0;
                        float dot = t * rx * LX + t * ry * LY + nz * LZ;
                        float lum = 0.30f + 0.90f * clampf(dot, 0, 1);
                        float sp = clampf(dot - 0.9f, 0, 1) * 6.0f;
                        float a = clampf(rh + 0.5f - dr, 0, 1);
                        r  = mixf(r,  214 * lum + 90 * sp, a);
                        g  = mixf(g,  168 * lum + 80 * sp, a);
                        bl = mixf(bl,  82 * lum + 50 * sp, a);
                    } else {
                        /* Down the hole: the far wall lit, then black. */
                        float t = dr / (rh - ring);
                        float side = (px * 0.55f + py * 0.65f) / (dr + 0.001f);
                        float wall = clampf(side, 0, 1) * t * t * t;
                        r = 6 + 60 * wall; g = 6 + 50 * wall; bl = 9 + 40 * wall;
                    }
                }
            }

            /* The arrow of the entry, painted cream. */
            if (mat == CC_START) {
                float dx = (float)DXF[dir], dy = (float)DYF[dir];
                float cov = 0;
                for (int sy = 0; sy < 2; sy++) {
                    for (int sx = 0; sx < 2; sx++) {
                        float qpx = px - 0.25f + 0.5f * sx, qpy = py - 0.25f + 0.5f * sy;
                        float u = (qpx * dx + qpy * dy) / S;
                        float w = (-qpx * dy + qpy * dx) / S;
                        cov += arrow_cover(u, w);
                    }
                }
                if (cov > 0) {
                    float a = cov * 0.25f * 0.92f;
                    float lum = 1.0f - 0.08f * line;
                    r  = mixf(r,  246 * lum, a);
                    g  = mixf(g,  232 * lum, a);
                    bl = mixf(bl, 204 * lum, a);
                }
            }

            /* Screws on whatever is screwed down (a stone is too heavy to
             * need them): steel crosses on metal, brass slots on wood. */
            if (mat == CC_METAL || stained) {
                int ci = (fx < c ? 0 : 1) + (fy < c ? 0 : 2);
                float cx = fx < c ? screw_at_ : S - screw_at_;
                float cy = fy < c ? screw_at_ : S - screw_at_;
                screw_at(fx, fy, cx, cy, screw_R, screw_ang[ci], mat == CC_METAL, mat != CC_METAL,
                         &r, &g, &bl);
            }

            /* Over the shadow: the colour weighted by its own cover. */
            float a = cover + shadow * (1.0f - cover);
            float kk = a > 0.001f ? cover / a : 0;
            put565a8(out, s, x, y, r * kk, g * kk, bl * kk, a);
        }
    }
}

/* --------------------------------------------------------------------------
 * The ball
 * -------------------------------------------------------------------------- */

int cc_art_ball_d(int s)
{
    return (int)((float)s * 0.31f + 0.5f);
}

int cc_art_ball_size(int s)
{
    return cc_art_ball_d(s) + 10;
}

float cc_art_ball_center(int s)
{
    return (float)cc_art_ball_d(s) * 0.5f + 3.0f;
}

/* Faint marks on the steel, fixed to the ball: where they are (unit
 * vectors), how big (cosine of the angle) and how dark. */
static const float MARKS[8][5] = {
    {  0.00f,  0.00f,  1.00f, 0.955f, 0.30f },
    {  0.70f,  0.10f, -0.70f, 0.975f, 0.26f },
    { -0.60f,  0.75f,  0.28f, 0.985f, 0.24f },
    { -0.20f, -0.95f,  0.24f, 0.980f, 0.22f },
    {  0.82f, -0.40f,  0.40f, 0.988f, 0.24f },
    { -0.85f, -0.20f, -0.48f, 0.970f, 0.22f },
    {  0.10f,  0.60f, -0.79f, 0.990f, 0.26f },
    { -0.30f,  0.20f,  0.93f, 0.993f, 0.20f },
};

void cc_art_ball(uint8_t *out, int s, const float *m, float scale, float dark)
{
    const int   size = cc_art_ball_size(s);
    const float c    = cc_art_ball_center(s);
    const float R    = (float)cc_art_ball_d(s) * 0.5f * clampf(scale, 0.05f, 1.0f);
    static const float ID[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
    if (!m) m = ID;
    const float shade = 1.0f - clampf(dark, 0, 1);
    const float sh_a  = 0.55f * clampf(scale * 1.4f - 0.4f, 0, 1) * shade;

    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float dx = (float)x + 0.5f - c, dy = (float)y + 0.5f - c;
            float dist = sqrtf(dx * dx + dy * dy);
            float ab = clampf(R + 0.5f - dist, 0, 1);

            /* The shadow, soft, down and to the right. */
            float sx = dx - R * 0.22f, sy = dy - R * 0.32f;
            float sd = sqrtf(sx * sx + sy * sy);
            float as = sh_a * (1.0f - smooth(R * 0.55f, R * 1.15f, sd));

            float r = 0, g = 0, b = 0;
            if (ab > 0.0f) {
                float q  = clampf(dist / R, 0, 0.999f);
                float nx = dx / R, ny = dy / R;
                float nz = sqrtf(1.0f - q * q);
                /* What the steel mirrors: the view reflected off it. */
                float rx = 2 * nz * nx, ry = 2 * nz * ny, rz = 2 * nz * nz - 1;
                float up = clampf(rz, -1, 1);
                /* The room above: a grey ceiling, brighter straight up. */
                float sky = 150.0f + 70.0f * clampf(up, 0, 1);
                float er = sky * 0.92f, eg = sky * 0.95f, eb = sky;
                /* Round the horizon: the walnut frame and the felt. */
                float hz = 1.0f - smooth(0.0f, 0.55f, up);
                er = mixf(er, 96, hz); eg = mixf(eg, 70, hz); eb = mixf(eb, 50, hz);
                /* Below: the dark groove. */
                float low = smooth(0.0f, -0.6f, up);
                er = mixf(er, 30, low); eg = mixf(eg, 26, low); eb = mixf(eb, 24, low);
                /* The lamp, up and to the left: a window and its glow. */
                float ln = rx * LX + ry * LY + rz * LZ;
                float lw = clampf(ln, 0, 1);
                float l2 = lw * lw, l4 = l2 * l2, l8 = l4 * l4, l16 = l8 * l8;
                float spec = l16 * l16 * 1.4f + l4 * 0.30f;
                /* A second, dimmer reflection from the other side. */
                float bn = clampf(-rx * LX * 0.8f - ry * LY * 0.8f + rz * 0.5f, 0, 1);
                float b2 = bn * bn; b2 *= b2; b2 *= b2;
                spec += b2 * 0.12f;
                /* Steel: a dark base that mirrors, more at the rim. */
                float fres = 0.55f + 0.45f * (1.0f - nz) * (1.0f - nz);
                float diff = clampf(nx * LX + ny * LY + nz * LZ, 0, 1);
                r = 40.0f * diff + er * fres * 0.85f;
                g = 42.0f * diff + eg * fres * 0.85f;
                b = 46.0f * diff + eb * fres * 0.85f;
                /* The marks, carried round as it turns. */
                float lx = m[0] * nx + m[3] * ny + m[6] * nz;
                float ly = m[1] * nx + m[4] * ny + m[7] * nz;
                float lz = m[2] * nx + m[5] * ny + m[8] * nz;
                float mk = 0;
                for (int i = 0; i < 8; i++) {
                    float d = lx * MARKS[i][0] + ly * MARKS[i][1] + lz * MARKS[i][2];
                    if (d > MARKS[i][3]) {
                        float t = smooth(MARKS[i][3], MARKS[i][3] + (1.0f - MARKS[i][3]) * 0.45f, d);
                        mk = maxf(mk, t * MARKS[i][4]);
                    }
                }
                /* A fine band round it, as a ground ball has. */
                float band = fabsf(lz);
                if (band < 0.05f) mk = maxf(mk, 0.10f * (1.0f - band / 0.05f));
                r *= 1 - mk; g *= 1 - mk; b *= 1 - mk * 0.9f;
                r += 255.0f * spec; g += 252.0f * spec; b += 245.0f * spec;
                /* The dark edge where it meets its shadow. */
                float edge = smooth(0.82f, 1.0f, q);
                r *= 1 - 0.35f * edge; g *= 1 - 0.35f * edge; b *= 1 - 0.35f * edge;
                r *= shade; g *= shade; b *= shade;
            }
            float a = ab + as * (1.0f - ab);
            if (a > 0.0f) {
                float kk = ab / a;
                r *= kk; g *= kk; b *= kk;
            }
            put565a8(out, size, x, y, r, g, b, a);
        }
    }
}

/* --------------------------------------------------------------------------
 * Stars
 * -------------------------------------------------------------------------- */

static bool in_star(float x, float y, const float *vx, const float *vy)
{
    bool in = false;
    for (int i = 0, j = 9; i < 10; j = i++) {
        if (((vy[i] > y) != (vy[j] > y)) &&
            (x < (vx[j] - vx[i]) * (y - vy[i]) / (vy[j] - vy[i]) + vx[i])) {
            in = !in;
        }
    }
    return in;
}

void cc_art_star(uint8_t *out, int size, bool lit)
{
    const float cx = (float)size * 0.5f, cy = (float)size * 0.53f;
    const float ro = (float)size * 0.49f, ri = ro * 0.46f;
    float ox[10], oy[10], ix[10], iy[10];
    for (int i = 0; i < 10; i++) {
        float ang = -PI_F / 2.0f + (float)i * PI_F / 5.0f;
        float rr  = (i & 1) ? ri : ro;
        ox[i] = cx + rr * cosf(ang);
        oy[i] = cy + rr * sinf(ang);
        ix[i] = cx + rr * 0.78f * cosf(ang);
        iy[i] = cy + rr * 0.78f * sinf(ang);
    }
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            int outer = 0, inner = 0;
            for (int sy = 0; sy < 4; sy++) {
                for (int sx = 0; sx < 4; sx++) {
                    float px = (float)x + (sx + 0.5f) / 4.0f;
                    float py = (float)y + (sy + 0.5f) / 4.0f;
                    if (in_star(px, py, ox, oy)) {
                        outer++;
                        if (in_star(px, py, ix, iy)) inner++;
                    }
                }
            }
            float a = (float)outer / 16.0f, ki = outer ? (float)inner / (float)outer : 0;
            float t = (float)y / (float)size;
            /* Facets: each arm lit on the side towards the light. */
            float ang = atan2f((float)y + 0.5f - cy, (float)x + 0.5f - cx);
            float facet = 0.5f + 0.5f * sinf(ang * 5.0f + 1.0f);
            float r, g, b;
            if (lit) {
                float fr = 255.0f, fg = 222.0f - 60.0f * t, fb = 110.0f - 90.0f * t;
                fr *= 0.86f + 0.14f * facet; fg *= 0.84f + 0.16f * facet; fb *= 0.8f + 0.2f * facet;
                r = 160.0f * (1 - ki) + fr * ki;
                g = 100.0f * (1 - ki) + fg * ki;
                b =  14.0f * (1 - ki) + fb * ki;
            } else {
                r = 52.0f * (1 - ki) + (70.0f + 10 * facet) * ki;
                g = 46.0f * (1 - ki) + (62.0f + 10 * facet) * ki;
                b = 42.0f * (1 - ki) + (58.0f + 10 * facet) * ki;
            }
            put565a8(out, size, x, y, r, g, b, a);
        }
    }
}

/* --------------------------------------------------------------------------
 * A level, small and flat
 * -------------------------------------------------------------------------- */

/* Whether the point (u, v) of a cell (0..1 each way) is on its channel. */
static bool on_channel(const cc_board_t *b, int cell, float u, float v, float w)
{
    const int mat = b->mat[cell], kind = b->kind[cell];
    float px = u - 0.5f, py = v - 0.5f;
    if (mat == CC_STONE || kind == CC_HOLE) return false;
    if (mat == CC_START || mat == CC_EXIT) {
        int d = b->dir[cell];
        float a = px * DXF[d] + py * DYF[d];
        float across = fabsf(px * DYF[d] - py * DXF[d]);
        if (a >= 0 && across < w) return true;
        return px * px + py * py < (w * 1.3f) * (w * 1.3f);
    }
    bool h = kind == CC_H || kind == CC_CROSS, vv = kind == CC_V || kind == CC_CROSS;
    if (h && fabsf(py) < w) return true;
    if (vv && fabsf(px) < w) return true;
    float kx = -1, ky = -1;
    if (kind == CC_NE) { kx = 1; ky = 0; }
    if (kind == CC_ES) { kx = 1; ky = 1; }
    if (kind == CC_SW) { kx = 0; ky = 1; }
    if (kind == CC_WN) { kx = 0; ky = 0; }
    if (kx >= 0) {
        float dx = u - kx, dy = v - ky;
        float r = sqrtf(dx * dx + dy * dy);
        return fabsf(r - 0.5f) < w;
    }
    return false;
}

void cc_art_thumb(uint16_t *out, int size, const cc_board_t *b, bool dim)
{
    const int n = b->n;
    const float cs = (float)size / (float)n;
    const float pad = maxf(1.0f, cs * 0.06f);
    const float w = 0.15f;
    const float kd = dim ? 0.42f : 1.0f;
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float acc_r = 0, acc_g = 0, acc_b = 0;
            for (int sy = 0; sy < 2; sy++) {
                for (int sx = 0; sx < 2; sx++) {
                    float fx = (float)x + 0.25f + 0.5f * sx, fy = (float)y + 0.25f + 0.5f * sy;
                    int cxi = (int)(fx / cs), cyi = (int)(fy / cs);
                    if (cxi >= n) cxi = n - 1;
                    if (cyi >= n) cyi = n - 1;
                    int cell = cyi * n + cxi;
                    float lx = fx - cxi * cs, ly = fy - cyi * cs;
                    float r = FELT_R, g = FELT_G, bl = FELT_B;
                    bool in = lx > pad && ly > pad && lx < cs - pad && ly < cs - pad;
                    if (in && b->kind[cell] != CC_HOLE) {
                        switch (b->mat[cell]) {
                        case CC_START: r = 184; g = 54;  bl = 40;  break;
                        case CC_EXIT:  r = 44;  g = 94;  bl = 176; break;
                        case CC_STONE: r = 126; g = 124; bl = 120; break;
                        case CC_METAL: r = 150; g = 156; bl = 166; break;
                        default:
                            r = WOOD_RGB[s_wood][0]; g = WOOD_RGB[s_wood][1]; bl = WOOD_RGB[s_wood][2];
                            break;
                        }
                        /* A touch of light on the top left of each square. */
                        float t = 1.0f + 0.10f * (0.5f - (lx + ly) / (2.0f * cs));
                        r *= t; g *= t; bl *= t;
                        float u = lx / cs, v = ly / cs;
                        if (on_channel(b, cell, u, v, w)) {
                            r *= 0.45f; g *= 0.42f; bl *= 0.40f;
                        }
                        if (b->mat[cell] == CC_EXIT && (u - 0.5f) * (u - 0.5f) + (v - 0.5f) * (v - 0.5f) <
                                                           0.2f * 0.2f) {
                            r = 12; g = 12; bl = 14;
                        }
                    }
                    acc_r += r; acc_g += g; acc_b += bl;
                }
            }
            out[(size_t)y * size + x] = rgb565f(acc_r * 0.25f * kd, acc_g * 0.25f * kd, acc_b * 0.25f * kd);
        }
    }
}
