/*
 * PUENTES - the picture (see pu_draw.h)
 */
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN) && !defined(PU_HOST)
#pragma GCC optimize("O2")
#endif
#include "pu_draw.h"

#include <math.h>
#include <string.h>

/* --------------------------------------------------------------------------
 * The five places
 * -------------------------------------------------------------------------- */

enum { SIL_ROLL = 0, SIL_MESA, SIL_SEA, SIL_PEAK, SIL_PLAIN };

typedef struct {
    uint32_t sky0, sky1, sky2;
    float    skymid;
    uint32_t sun;
    float    sunx, suny, sunr;          /* fractions of the screen */
    bool     night;
    uint32_t lay[3];                    /* far, middle, near */
    int      sil;
    uint32_t haze;
    uint32_t rock0, rock1;
    int      strata;
    uint32_t crust0, crust1;
    float    crust_m;
    uint32_t water0, water1;
    uint32_t bed0, bed1;
    uint32_t cloud;
    int      road;                      /* PU_ST_ROAD or PU_ST_RAIL on the banks */
} world_t;

static const world_t WORLD[PU_WORLDS] = {
    /* the valley: a clear morning */
    { 0x3F86D6, 0x9CCDF0, 0xE4F2F8, 0.62f, 0xFFF6D8, 0.78f, 0.16f, 0.05f, false,
      { 0x8EA9C8, 0x6F9C76, 0x4F8A45 }, SIL_ROLL, 0xBFD8E2,
      0x8C6A48, 0x4E3B2A, 0, 0x5EA83E, 0x3F7E2A, 0.45f, 0x3C8CC0, 0x1B4C76, 0x8A7A58, 0x5C5040, 0xFFFFFF,
      PU_ST_ROAD },
    /* the canyon: late afternoon */
    { 0x2D4F8F, 0xE89A6A, 0xF8D49A, 0.55f, 0xFFD28A, 0.25f, 0.30f, 0.07f, false,
      { 0xC48A6E, 0xA75E40, 0x8A4428 }, SIL_MESA, 0xEDB98C,
      0xB9592F, 0x6A2814, 22, 0xE1A866, 0xB8743E, 0.40f, 0x000000, 0x000000, 0x8E5A3A, 0x5A3420, 0xFFE6D0,
      PU_ST_ROAD },
    /* the port: noon by the sea */
    { 0x2F7FD0, 0x8FC8EE, 0xDDF0FA, 0.6f, 0xFFFBEA, 0.18f, 0.12f, 0.045f, false,
      { 0x7FA0B8, 0x5D7F95, 0x3F6A7E }, SIL_SEA, 0xB9D6E6,
      0x8E9096, 0x55575E, 12, 0xB4B0A6, 0x8C887E, 0.35f, 0x2E86B4, 0x0F3D5E, 0x5E6A60, 0x3A4440, 0xFFFFFF,
      PU_ST_ROAD },
    /* the mountain: a snowy dusk */
    { 0x101C40, 0x3C5488, 0x9AA9CC, 0.55f, 0xF2F4FF, 0.72f, 0.14f, 0.035f, true,
      { 0x8C9BBE, 0x5E6C8E, 0x3F4A66 }, SIL_PEAK, 0x8D9CC0,
      0x5E6676, 0x2E3442, 16, 0xF4F7FB, 0xC8D3E2, 0.55f, 0x86AECD, 0x3A5E80, 0x4A5260, 0x2C323C, 0xD8DEEE,
      PU_ST_ROAD },
    /* the plains: golden hour */
    { 0x5A7FC8, 0xF0B27E, 0xFCDCA2, 0.58f, 0xFFE2A0, 0.70f, 0.36f, 0.06f, false,
      { 0xA59A9C, 0x8C9A5A, 0x6E8A3E }, SIL_PLAIN, 0xE8C9A0,
      0x7E5C3A, 0x463220, 0, 0x96B04A, 0x6E8A30, 0.40f, 0x4C86A8, 0x1E4A68, 0x7A6A4A, 0x4A3E2C, 0xFFF0DC,
      PU_ST_RAIL },
};

uint32_t pu_world_rgb(int w)
{
    static const uint32_t C[PU_WORLDS] = { 0x4E9A3C, 0xC0603A, 0x2E86B4, 0x7A8CC0, 0xD8A040 };
    return C[w % PU_WORLDS];
}

void pu_draw_init(void)
{
}

/* --------------------------------------------------------------------------
 * The background
 * -------------------------------------------------------------------------- */

static float sil(int kind, int layer, float X)
{
    float ph = layer * 1.7f + 0.4f;
    switch (kind) {
    case SIL_MESA: {
        float v = 0.5f + 0.5f * sinf(X * 0.045f + ph) * cosf(X * 0.017f + ph * 2);
        float h = v > 0.52f ? 0.78f + 0.03f * sinf(X * 0.9f) : v * 1.25f + 0.08f * sinf(X * 0.3f + ph);
        if (v > 0.48f && v <= 0.52f) h = 0.6f + (v - 0.48f) * 4.5f;
        return h * (layer == 0 ? 0.9f : layer == 1 ? 0.6f : 0.32f);
    }
    case SIL_PEAK: {
        float r = 1.0f - fabsf(sinf(X * 0.052f + ph));
        float h = 0.25f + 0.75f * r * r + 0.10f * sinf(X * 0.21f + ph) + 0.05f * sinf(X * 0.9f);
        return h * (layer == 0 ? 1.0f : layer == 1 ? 0.62f : 0.32f);
    }
    case SIL_SEA:
        if (layer == 0) {
            float v = sinf(X * 0.03f + 1.2f);
            return v > 0.6f ? (v - 0.6f) * 0.5f + 0.02f * sinf(X * 0.4f) : 0.0f;
        }
        if (layer == 1) {
            /* the town and its cranes on the far shore */
            float v = sinf(X * 0.021f + 3.0f);
            if (v < 0.55f) return 0;
            float b = floorf(X * 0.55f);
            float hb = 0.03f + 0.05f * (float)((int)(b * 7.31f) & 7) / 7.0f;
            float crane = fmodf(fabsf(X), 37.0f);
            if (crane < 0.5f) hb = 0.22f;
            else if (crane < 6.0f && fabsf(crane - 3.0f) < 3.0f && (int)(X) % 2 == 0) hb = pu_maxf(hb, 0.2f);
            return hb;
        }
        return 0;
    case SIL_PLAIN: {
        float h = 0.05f + 0.04f * sinf(X * 0.07f + ph) + 0.03f * sinf(X * 0.19f);
        if (layer == 2) {
            /* trees: round tops here and there */
            float c = fmodf(fabsf(X) + 1000.0f, 9.0f);
            if (c < 2.2f) h += 0.10f * sqrtf(1.0f - (c - 1.1f) * (c - 1.1f) / 1.21f);
        }
        if (layer == 0) h = 0.12f + 0.06f * sinf(X * 0.03f + 1.0f);
        return h * (layer == 0 ? 0.9f : 1.0f);
    }
    default: {
        float h = 0.45f + 0.28f * sinf(X * 0.06f + ph) + 0.16f * sinf(X * 0.15f + ph * 3) + 0.06f * sinf(X * 0.5f);
        return h * (layer == 0 ? 0.85f : layer == 1 ? 0.48f : 0.26f);
    }
    }
}

static void sky_and_mountains(const pu_view_t *v, const pu_tgt_t *t, const world_t *w)
{
    const pu_cam_t *c = &v->cam;
    int W = c->W, H = c->H;
    float hy = H * 0.5f - (0.0f - c->cy) * c->s * 0.35f + H * 0.02f;
    if (hy < H * 0.25f) hy = H * 0.25f;
    if (hy > H * 0.8f) hy = H * 0.8f;
    pu_vgrad(t, 0, (int)hy + 2, w->sky0, w->sky1, w->sky2, w->skymid);
    /* stars */
    if (w->night) {
        for (int i = 0; i < 140; i++) {
            uint32_t h = (uint32_t)i * 2654435761u;
            float x = (float)(h % 997) / 997.0f * W, y = (float)((h >> 10) % 991) / 991.0f * hy * 0.85f;
            int a = 80 + (int)((h >> 20) & 127);
            pu_rect(t, (int)x, (int)y, (h & 7) == 0 ? 2 : 1, (h & 7) == 0 ? 2 : 1, 0xFFFFFF, a);
        }
    }
    /* the sun or the moon */
    float sx = W * w->sunx - c->cx * c->s * 0.02f, sy = hy * w->suny * 2.0f;
    float sr = (W < H ? W : H) * w->sunr;
    pu_glow(t, sx, sy, sr * 5.0f, w->sun, w->night ? 40 : 90);
    pu_disc(t, sx, sy, sr, w->sun, 256);
    if (w->night) pu_disc(t, sx + sr * 0.35f, sy - sr * 0.2f, sr * 0.82f, pu_mix(w->sky0, w->sky1, 0.3f), 220);
    /* clouds */
    for (int i = 0; i < 6; i++) {
        float cx = fmodf(i * 410.0f + 137.0f - c->cx * c->s * 0.06f + 4000.0f, (float)W + 400.0f) - 200.0f;
        float cy = hy * (0.18f + 0.11f * (i % 3));
        float k = 0.7f + 0.15f * (i % 2);
        int a = w->night ? 50 : 170;
        for (int j = 0; j < 6; j++) {
            float ox = (j - 2.5f) * 26.0f * k, oy = -fabsf(j - 2.5f) * -4.0f - (j % 2) * 10.0f * k;
            pu_disc(t, cx + ox, cy + oy, (24.0f + (j % 3) * 9.0f) * k, w->cloud, a);
        }
    }
    /* three ridges, far to near, each a column at a time */
    float par[3] = { 0.12f, 0.25f, 0.45f };
    float amp[3] = { H * 0.30f, H * 0.24f, H * 0.18f };
    for (int l = 0; l < 3; l++) {
        uint32_t col = w->lay[l];
        uint32_t top = pu_mix(col, w->haze, 0.25f - l * 0.08f);
        if (w->sil == SIL_SEA && l > 0) col = top;
        uint16_t c565 = pu_565(col), t565 = pu_565(top);
        float base = hy + l * H * 0.015f;
        for (int x = t->cx0; x < t->cx1; x++) {
            float X = (x - W * 0.5f) / (c->s * par[l] + 1e-3f) * 0.9f + c->cx * 0.3f + l * 50.0f;
            float h = sil(w->sil, l, X) * amp[l];
            int ytop = (int)(base - h);
            if (ytop < t->cy0) ytop = t->cy0;
            int yend = t->cy1;
            /* snow on the peaks */
            int snow = w->sil == SIL_PEAK && l < 2 ? (int)(base - amp[l] * 0.62f) : -1;
            for (int y = ytop; y < yend; y++) {
                uint16_t *p = t->px + (size_t)y * t->stride + x;
                uint16_t cc = y < ytop + 3 ? t565 : c565;
                if (snow >= 0 && y < snow + (int)(6 * sinf(X * 0.7f))) cc = pu_565(pu_mix(0xF2F6FF, col, l * 0.35f));
                *p = cc;
            }
        }
    }
    /* the sea to the horizon */
    if (w->sil == SIL_SEA) {
        pu_vgrad(t, (int)hy, H, pu_mix(w->water0, w->sky2, 0.45f), w->water0, w->water1, 0.4f);
        for (int i = 0; i < 40; i++) {
            uint32_t h = (uint32_t)(i + 7) * 2246822519u;
            float y = hy + 4 + (float)(h % 400) / 400.0f * (H - hy) * 0.5f;
            float x = (float)((h >> 9) % 1000) / 1000.0f * W;
            pu_rect(t, (int)x, (int)y, 10 + (int)(h % 30), 1, 0xFFFFFF, 60);
        }
    } else {
        pu_vgrad(t, (int)hy + (int)(H * 0.03f), H, pu_mix(w->lay[2], w->haze, 0.3f), w->lay[2], pu_shade(w->lay[2], 0.7f), 0.5f);
    }
}

static void poly_screen(const pu_cam_t *c, const pu_poly_t *p, float *xy)
{
    for (int i = 0; i < p->n; i++) {
        xy[2 * i] = pu_sx(c, p->x[i]);
        xy[2 * i + 1] = pu_sy(c, p->y[i]);
    }
}

static void strip(const pu_tgt_t *t, const pu_cam_t *c, float x0, float x1, float y, float th, uint32_t c0, uint32_t c1,
                  int grain)
{
    float xy[8] = { pu_sx(c, x0), pu_sy(c, y), pu_sx(c, x1), pu_sy(c, y), pu_sx(c, x1), pu_sy(c, y - th),
                    pu_sx(c, x0), pu_sy(c, y - th) };
    pu_paint_t p = { 0 };
    p.c0 = c0;
    p.c1 = c1;
    p.y0 = xy[1];
    p.y1 = xy[5];
    p.grain = grain;
    p.gscale = c->s * 0.05f + 1;
    p.ox = -pu_sx(c, 0);
    p.oy = -pu_sy(c, 0);
    pu_poly(t, xy, 4, &p);
}

static void ground(const pu_view_t *v, const pu_tgt_t *t, const world_t *w)
{
    const pu_cam_t *c = &v->cam;
    const pu_level_t *L = v->L;
    const pu_terrain_t *ter = v->ter;
    float xy[2 * PU_TER_PTS];
    /* water first: the banks cover its sides */
    if (L->water > -90) {
        float wy = pu_sy(c, L->water), by = pu_sy(c, L->floor);
        pu_vgrad(t, (int)wy, (int)by + 2, pu_mix(w->water0, w->sky2, 0.35f), w->water0, w->water1, 0.25f);
        for (int i = 0; i < 70; i++) {
            uint32_t h = (uint32_t)(i + 3) * 2654435761u;
            float yy = wy + 3 + (float)(h % 1000) / 1000.0f * (by - wy) * 0.6f;
            float x = (float)((h >> 8) % 1000) / 1000.0f * c->W;
            float len = 6 + (float)(h % 40) * (1.0f - (yy - wy) / (by - wy + 1));
            pu_rect(t, (int)x, (int)yy, (int)len, 1, 0xFFFFFF, 50 + (int)(h % 60));
        }
        pu_rect(t, 0, (int)wy, c->W, 2, pu_mix(w->water0, 0xFFFFFF, 0.6f), 200);
    }
    /* the bed, the banks, the rocks */
    for (int k = 0; k < ter->npoly; k++) {
        const pu_poly_t *p = &ter->poly[k];
        poly_screen(c, p, xy);
        pu_paint_t pt = { 0 };
        bool bed = k == 2;
        pt.c0 = bed ? w->bed0 : w->rock0;
        pt.c1 = bed ? w->bed1 : w->rock1;
        pt.y0 = pu_sy(c, p->y1);
        pt.y1 = pu_sy(c, bed ? p->y1 - 6 : L->floor);
        pt.grain = 14;
        pt.gscale = c->s * 0.10f + 1;
        pt.ox = -pu_sx(c, 0);
        pt.oy = -pu_sy(c, 0);
        pt.strata = w->strata ? (int)(c->s * 0.9f) + 4 : 0;
        pu_poly(t, xy, p->n, &pt);
    }
    /* the crust on top: grass, sand, snow; and the road on it */
    float ct = w->crust_m;
    strip(t, c, -90, 0.0f, 0, ct, w->crust0, w->crust1, 8);
    float rx = (L->flags & PU_LF_NO_RIGHT) ? L->span - 0.6f : (float)L->span;
    strip(t, c, rx, L->span + 90.0f, L->yr, ct, w->crust0, w->crust1, 8);
    for (int k = 3; k < ter->npoly; k++) {
        const pu_poly_t *p = &ter->poly[k];
        strip(t, c, p->x[4], p->x[3], p->y[3], ct * 0.6f, w->crust0, w->crust1, 8);
    }
    pu_beam_style_t rs = { 0 };
    rs.style = w->road;
    rs.base = 0x555555;
    rs.upm = c->s;
    float hw = 0.16f * c->s;
    pu_beam(t, pu_sx(c, -90), pu_sy(c, -0.16f), pu_sx(c, 0), pu_sy(c, -0.16f), hw, &rs);
    pu_beam(t, pu_sx(c, rx), pu_sy(c, L->yr - 0.16f), pu_sx(c, L->span + 90.0f), pu_sy(c, L->yr - 0.16f), hw, &rs);
    /* the anchors: a concrete block, on a pylon if it stands in the air */
    for (int i = 0; i < ter->nanch; i++) {
        float ax = ter->ax[i] * 0.5f, ay = ter->ay[i] * 0.5f;
        float top = pu_terrain_top(ter, ax, ay - 0.05f);
        if (L->water > -90 && top < L->water && ay > L->water) top = L->floor;
        /* (an anchor in a cliff's face or at its edge has rock beside it: no pylon) */
        bool wall = pu_terrain_inside(ter, ax - 0.4f, ay - 0.2f, 0.0f) || pu_terrain_inside(ter, ax + 0.4f, ay - 0.2f, 0.0f);
        if (ay - top > 0.6f && !wall) {
            pu_beam_style_t cs = { 0 };
            cs.style = PU_ST_CONCRETE;
            cs.base = 0xB0ACA4;
            cs.upm = c->s;
            pu_beam(t, pu_sx(c, ax), pu_sy(c, ay - 0.2f), pu_sx(c, ax), pu_sy(c, top - 0.3f), 0.42f * c->s + 2, &cs);
        }
        float bx = pu_sx(c, ax), by = pu_sy(c, ay);
        float r = 0.36f * c->s + 4;
        pu_rect(t, (int)(bx - r), (int)(by - r * 0.6f), (int)(2 * r), (int)(r * 1.5f), 0x6E6A64, 256);
        pu_rect(t, (int)(bx - r) + 2, (int)(by - r * 0.6f) + 2, (int)(2 * r) - 4, (int)(r * 1.5f) - 4, 0x9C978E, 256);
    }
    /* the building area and the grid */
    if (v->mode == PU_VIEW_EDIT && v->grid) {
        int step = v->fine ? 1 : 2;
        int gx0 = -8, gx1 = (L->span + 4) * 2, gy0 = L->ymin * 2, gy1 = L->ymax * 2;
        for (int gy = gy0; gy <= gy1; gy += step) {
            float sy = pu_sy(c, gy * 0.5f);
            if (sy < t->cy0 - 2 || sy > t->cy1 + 2) continue;
            for (int gx = gx0; gx <= gx1; gx += step) {
                float x = gx * 0.5f, y = gy * 0.5f;
                if (pu_terrain_inside(ter, x, y, 0.02f)) continue;
                float sx = pu_sx(c, x);
                bool half = (gx & 1) || (gy & 1);
                bool major = (gx % 10 == 0) && (gy % 10 == 0);
                int sz = major ? 5 : half ? 3 : 4;
                pu_rect(t, (int)sx - sz / 2 - 1, (int)sy - sz / 2 - 1, sz + 2, sz + 2, 0x000000, half ? 50 : 90);
                pu_rect(t, (int)sx - sz / 2, (int)sy - sz / 2, sz, sz, 0xFFFFFF, major ? 240 : half ? 130 : 200);
            }
        }
        float x0 = pu_sx(c, gx0 * 0.5f), x1 = pu_sx(c, gx1 * 0.5f), y0 = pu_sy(c, gy1 * 0.5f), y1 = pu_sy(c, gy0 * 0.5f);
        pu_rect(t, (int)x0, (int)y0, (int)(x1 - x0), 1, 0xFFFFFF, 60);
        pu_rect(t, (int)x0, (int)y1, (int)(x1 - x0), 1, 0xFFFFFF, 60);
        pu_rect(t, (int)x0, (int)y0, 1, (int)(y1 - y0), 0xFFFFFF, 60);
        pu_rect(t, (int)x1, (int)y0, 1, (int)(y1 - y0), 0xFFFFFF, 60);
    }
}

void pu_draw_bg(const pu_view_t *v, const pu_tgt_t *t)
{
    const world_t *w = &WORLD[v->L->world % PU_WORLDS];
    sky_and_mountains(v, t, w);
    ground(v, t, w);
}

/* --------------------------------------------------------------------------
 * The bridge
 * -------------------------------------------------------------------------- */

static int beam_style(int mat, int world)
{
    switch (mat) {
    case PU_ROAD: return WORLD[world].road;
    case PU_WOOD: return PU_ST_WOOD;
    case PU_STEEL: return PU_ST_STEEL;
    case PU_CABLE: return PU_ST_CABLE;
    case PU_HYD: return PU_ST_HYD;
    }
    return PU_ST_FLAT;
}

static uint32_t stress_rgb(float r)
{
    float a = fabsf(r);
    if (r >= 0) {
        return a < 0.5f ? pu_mix(0xE8ECEF, 0xFFC63A, a * 2) : pu_mix(0xFFC63A, 0xFF2418, (a - 0.5f) * 2);
    }
    return a < 0.5f ? pu_mix(0xE8ECEF, 0x52C6FF, a * 2) : pu_mix(0x52C6FF, 0x3A3CFF, (a - 0.5f) * 2);
}

static float hw_px(int mat, float s)
{
    float hw = PU_MAT[mat].thick * 0.5f * s;
    float mn = mat == PU_CABLE ? 1.1f : 2.0f;
    return hw < mn ? mn : hw;
}

static void draw_beam(const pu_view_t *v, const pu_tgt_t *t, float x0, float y0, float x1, float y1, int mat,
                      float ratio, bool half, bool slack, float rest, bool beside, float hydext, uint32_t hl,
                      int idx)
{
    const pu_cam_t *c = &v->cam;
    float sx0 = pu_sx(c, x0), sy0 = pu_sy(c, y0), sx1 = pu_sx(c, x1), sy1 = pu_sy(c, y1);
    float hw = hw_px(mat, c->s);
    if (mat == PU_ROAD) {
        /* the road's surface is the line of its joints: the slab hangs under it */
        float dx = sx1 - sx0, dy = sy1 - sy0, l = sqrtf(dx * dx + dy * dy) + 1e-6f;
        float nx = -dy / l, ny = dx / l;
        if (ny < 0) {
            nx = -nx;
            ny = -ny;
        }
        sx0 += nx * hw * 0.9f;
        sy0 += ny * hw * 0.9f;
        sx1 += nx * hw * 0.9f;
        sy1 += ny * hw * 0.9f;
    }
    if (beside) {
        /* a beam beside a road: under the slab, so both show */
        float off = PU_MAT[PU_ROAD].thick * c->s * 0.95f;
        sy0 += off;
        sy1 += off;
        hw *= 0.8f;
    }
    if (mat == PU_CABLE) {
        uint32_t col = PU_MAT[PU_CABLE].rgb;
        if (v->stress && !half) col = stress_rgb(ratio);
        if (hl) col = hl;
        float sag = 0;
        if (slack) {
            float dx = x1 - x0, dy = y1 - y0, d = sqrtf(dx * dx + dy * dy);
            if (rest > d) sag = sqrtf((rest * rest - d * d) * 0.375f) * c->s;
        }
        pu_cable(t, sx0, sy0, sx1, sy1, sag, hw, col, 256);
        return;
    }
    pu_beam_style_t s = { 0 };
    s.style = beam_style(mat, v->L->world);
    s.base = PU_MAT[mat].rgb;
    s.upm = c->s;
    s.alpha = 256;
    s.ext = hydext;
    if (half) {
        s.tint = 0x2A2420;
        s.tint_k = 0.35f;
    } else if (v->stress) {
        s.tint = stress_rgb(ratio);
        s.tint_k = 0.78f;
    }
    if (hl) {
        s.tint = hl;
        s.tint_k = 0.6f;
    }
    if (ratio < -0.55f && !half) s.bow = ((idx & 1) ? 1.0f : -1.0f) * (-ratio - 0.55f) * 2.2f * pu_minf(0.12f * c->s, 7.0f);
    pu_beam(t, sx0, sy0, sx1, sy1, hw, &s);
    /* snow on the road */
    if (mat == PU_ROAD && v->L->snow && !half) {
        float nx = 0, ny = -hw * 0.95f;
        pu_line(t, sx0 + nx, sy0 + ny, sx1 + nx, sy1 + ny, pu_maxf(1.0f, hw * 0.28f), 0xF6F9FF, 240);
    }
}

static void joint(const pu_tgt_t *t, const pu_cam_t *c, float x, float y, bool anchor, uint32_t hl)
{
    float sx = pu_sx(c, x), sy = pu_sy(c, y);
    float r = 0.13f * c->s;
    if (r < 3) r = 3;
    if (anchor) r *= 1.35f;
    pu_disc(t, sx, sy, r + 1.2f, 0x1C1E22, 256);
    pu_disc(t, sx, sy, r, hl ? hl : anchor ? 0xE0A030 : 0xB4BAC2, 256);
    pu_disc(t, sx - r * 0.3f, sy - r * 0.3f, r * 0.35f, 0xFFFFFF, 150);
}

/* --------------------------------------------------------------------------
 * The vehicles and the boat
 * -------------------------------------------------------------------------- */

typedef struct {
    float ox, oy, ex, ey, ux, uy;   /* origin and axes in screen px */
} frame_t;

static void fpoly(const pu_tgt_t *t, const frame_t *f, const float *pts, int n, uint32_t c0, uint32_t c1, int alpha)
{
    float xy[40];
    float y0 = 1e9f, y1 = -1e9f;
    for (int i = 0; i < n && i < 20; i++) {
        xy[2 * i] = f->ox + pts[2 * i] * f->ex + pts[2 * i + 1] * f->ux;
        xy[2 * i + 1] = f->oy + pts[2 * i] * f->ey + pts[2 * i + 1] * f->uy;
        if (xy[2 * i + 1] < y0) y0 = xy[2 * i + 1];
        if (xy[2 * i + 1] > y1) y1 = xy[2 * i + 1];
    }
    pu_paint_t p = { 0 };
    p.c0 = c0;
    p.c1 = c1;
    p.y0 = y0;
    p.y1 = y1;
    p.alpha = alpha;
    pu_poly(t, xy, n, &p);
}

static void frect(const pu_tgt_t *t, const frame_t *f, float x0, float y0, float x1, float y1, uint32_t c0, uint32_t c1)
{
    float p[8] = { x0, y0, x1, y0, x1, y1, x0, y1 };
    fpoly(t, f, p, 4, c1, c0, 256);
}

static void wheel(const pu_tgt_t *t, const pu_cam_t *c, float x, float y, float r, float ang)
{
    float sx = pu_sx(c, x), sy = pu_sy(c, y), R = r * c->s;
    pu_disc(t, sx, sy, R, 0x1A1A1E, 256);
    pu_ring(t, sx, sy, R * 0.86f, pu_maxf(1.0f, R * 0.08f), 0x34343A, 256);
    pu_disc(t, sx, sy, R * 0.6f, 0xA8AEB8, 256);
    for (int k = 0; k < 5; k++) {
        float a = ang + k * 1.2566f;
        pu_line(t, sx, sy, sx + cosf(a) * R * 0.55f, sy + sinf(a) * R * 0.55f, pu_maxf(0.8f, R * 0.07f), 0x6C727C, 256);
    }
    pu_disc(t, sx, sy, R * 0.18f, 0x3A3E46, 256);
}

static const uint32_t CAR_RGB[4] = { 0xD8342C, 0x2F6FD8, 0xF2B31C, 0x3AA65A };

static void vehicle(const pu_view_t *v, const pu_tgt_t *t, const pu_sim_t *s, const pu_veh_t *vh, int idx)
{
    const pu_cam_t *c = &v->cam;
    const pu_pt_t *r = &s->pt[vh->p[0]], *fr = &s->pt[vh->p[1]];
    float mx = (r->x + fr->x) * 0.5f, my = (r->y + fr->y) * 0.5f;
    float ex = fr->x - r->x, ey = fr->y - r->y, l = sqrtf(ex * ex + ey * ey) + 1e-6f;
    ex /= l;
    ey /= l;
    /* up is +90 degrees from forward on the right-going ones; mirrored otherwise */
    float ux = -ey, uy = ex;
    if (vh->dir < 0) {
        ux = ey;
        uy = -ex;
    }
    frame_t f;
    f.ox = pu_sx(c, mx);
    f.oy = pu_sy(c, my);
    f.ex = ex * c->s;
    f.ey = -ey * c->s;
    f.ux = ux * c->s;
    f.uy = -uy * c->s;
    uint32_t col = CAR_RGB[idx % 4];
    switch (vh->kind) {
    case PU_V_CAR: {
        float body[] = { -1.55f, -0.12f, 1.52f, -0.12f, 1.6f, 0.2f, 1.42f, 0.42f, 0.62f, 0.5f, 0.28f, 0.92f,
                         -0.78f, 0.95f, -1.2f, 0.52f, -1.58f, 0.42f };
        fpoly(t, &f, body, 9, pu_shade(col, 1.15f), pu_shade(col, 0.7f), 256);
        float w1[] = { -1.02f, 0.5f, -0.22f, 0.5f, -0.22f, 0.86f, -0.74f, 0.86f };
        float w2[] = { -0.1f, 0.5f, 0.52f, 0.5f, 0.22f, 0.84f, -0.1f, 0.84f };
        fpoly(t, &f, w1, 4, 0xCFE8F8, 0x6A8EA8, 256);
        fpoly(t, &f, w2, 4, 0xCFE8F8, 0x6A8EA8, 256);
        frect(t, &f, 1.42f, 0.12f, 1.6f, 0.26f, 0xFFF2B0, 0xFFF2B0);
        frect(t, &f, -1.6f, 0.14f, -1.48f, 0.3f, 0xE0302A, 0xA01810);
        frect(t, &f, -1.4f, 0.18f, 1.3f, 0.22f, pu_shade(col, 0.6f), pu_shade(col, 0.6f));
        break;
    }
    case PU_V_TRUCK: {
        frect(t, &f, -2.7f, -0.12f, 2.7f, 0.2f, 0x2A2C30, 0x3A3C42);
        float cab[] = { 1.3f, 0.2f, 2.72f, 0.2f, 2.72f, 1.55f, 2.42f, 2.15f, 1.3f, 2.15f };
        fpoly(t, &f, cab, 5, 0xE84A30, 0xA02A18, 256);
        float win[] = { 1.85f, 1.3f, 2.55f, 1.3f, 2.38f, 1.95f, 1.85f, 1.95f };
        fpoly(t, &f, win, 4, 0xCFE8F8, 0x6A8EA8, 256);
        frect(t, &f, -2.72f, 0.28f, 1.22f, 2.55f, 0xF4F4F0, 0xC8CCD0);
        frect(t, &f, -2.6f, 1.25f, 1.1f, 1.55f, 0x2F6FD8, 0x2050A8);
        frect(t, &f, 2.55f, 0.35f, 2.75f, 0.55f, 0xFFF2B0, 0xFFF2B0);
        for (int k = 0; k < 6; k++) {
            float x = -2.4f + k * 0.62f;
            frect(t, &f, x, 0.35f, x + 0.03f, 2.45f, 0xB8BCC4, 0xB8BCC4);
        }
        break;
    }
    case PU_V_BUS: {
        float body[] = { -3.3f, -0.1f, 3.3f, -0.1f, 3.35f, 2.15f, 3.1f, 2.4f, -3.2f, 2.4f, -3.32f, 2.2f };
        fpoly(t, &f, body, 6, 0xF6C23A, 0xD8902A, 256);
        frect(t, &f, -3.3f, 0.35f, 3.32f, 0.55f, 0x2F6FD8, 0x2F6FD8);
        for (int k = 0; k < 7; k++) {
            float x = -3.0f + k * 0.86f;
            frect(t, &f, x, 1.2f, x + 0.7f, 2.05f, 0xCFE8F8, 0x6A8EA8);
        }
        frect(t, &f, 2.4f, 0.1f, 3.0f, 2.05f, 0x9AB8CC, 0x5A788C);
        frect(t, &f, 3.2f, 0.3f, 3.36f, 0.5f, 0xFFF2B0, 0xFFF2B0);
        break;
    }
    case PU_V_LOCO: {
        frect(t, &f, -2.35f, -0.1f, 2.35f, 0.32f, 0x26282C, 0x3A3C40);
        float hood[] = { -2.25f, 0.32f, 1.0f, 0.32f, 1.0f, 1.9f, -2.1f, 1.9f, -2.25f, 1.7f };
        fpoly(t, &f, hood, 5, 0xC8342A, 0x8A1E16, 256);
        frect(t, &f, 1.0f, 0.32f, 2.28f, 2.55f, 0xC8342A, 0x8A1E16);
        frect(t, &f, -2.25f, 0.9f, 2.28f, 1.15f, 0xF2E2B8, 0xD8C496);
        frect(t, &f, 1.35f, 1.6f, 2.1f, 2.25f, 0xCFE8F8, 0x6A8EA8);
        frect(t, &f, 0.9f, 2.55f, 2.36f, 2.7f, 0x3A3C40, 0x3A3C40);
        frect(t, &f, -1.4f, 1.9f, -1.05f, 2.35f, 0x2A2C30, 0x2A2C30);
        frect(t, &f, 2.28f, 0.45f, 2.4f, 0.65f, 0xFFF2B0, 0xFFF2B0);
        break;
    }
    case PU_V_WAGON: {
        frect(t, &f, -2.2f, -0.1f, 2.2f, 0.3f, 0x26282C, 0x3A3C40);
        if (v->L->flags & PU_LF_HEAVY) {
            frect(t, &f, -2.15f, 0.3f, 2.15f, 0.5f, 0x5A3A26, 0x5A3A26);
            for (int k = 0; k < 3; k++) {
                float x = -1.4f + k * 1.4f;
                float sx = f.ox + x * f.ex + 1.05f * f.ux, sy = f.oy + x * f.ey + 1.05f * f.uy;
                pu_disc(t, sx, sy, 0.62f * c->s, 0x7C848E, 256);
                pu_ring(t, sx, sy, 0.4f * c->s, pu_maxf(1, 0.08f * c->s), 0xA8B0BA, 256);
                pu_disc(t, sx, sy, 0.18f * c->s, 0x3A3E46, 256);
            }
        } else {
            uint32_t wc = idx & 1 ? 0x2E7A4E : 0x8A4A2A;
            frect(t, &f, -2.15f, 0.3f, 2.15f, 1.98f, pu_shade(wc, 1.15f), pu_shade(wc, 0.75f));
            for (int k = 0; k < 8; k++) {
                float x = -2.0f + k * 0.55f;
                frect(t, &f, x, 0.36f, x + 0.04f, 1.9f, pu_shade(wc, 0.6f), pu_shade(wc, 0.6f));
            }
            frect(t, &f, -0.4f, 0.4f, 0.4f, 1.85f, pu_shade(wc, 0.85f), pu_shade(wc, 0.7f));
        }
        break;
    }
    }
    for (int w = 0; w < 2; w++) {
        const pu_pt_t *p = &s->pt[vh->p[w]];
        wheel(t, c, p->x, p->y, vh->r, vh->ang[w]);
    }
}

static void boat(const pu_view_t *v, const pu_tgt_t *t, const pu_sim_t *s)
{
    const pu_cam_t *c = &v->cam;
    const pu_level_t *L = v->L;
    float z = s->boat_z;
    float k = z < 0 ? 1.0f / (1.0f - z * 0.035f) : 1.0f + z * 0.06f;
    int alpha = z > 3 ? (int)(256 * (1.0f - (z - 3) / 3.0f)) : 256;
    if (alpha <= 8) return;
    float wy = L->water + (z < 0 ? -z * 0.05f : -z * 0.18f);
    frame_t f;
    f.ox = pu_sx(c, L->chan);
    f.oy = pu_sy(c, wy);
    f.ex = c->s * k;
    f.ey = 0;
    f.ux = 0;
    f.uy = -c->s * k;
    float mast = L->mast * 0.5f;
    bool big = mast > 5;
    float hw = big ? 1.7f : 1.5f;
    float hull[] = { -hw, 1.3f, hw, 1.3f, hw * 0.78f, 0.0f, -hw * 0.78f, 0.0f };
    fpoly(t, &f, hull, 4, big ? 0x2A3E5C : 0xF2F2EE, big ? 0x16243A : 0xB8BCC0, alpha);
    float strp[] = { -hw * 0.97f, 1.05f, hw * 0.97f, 1.05f, hw * 0.93f, 0.85f, -hw * 0.93f, 0.85f };
    fpoly(t, &f, strp, 4, big ? 0xD8342C : 0x2F6FD8, big ? 0xD8342C : 0x2F6FD8, alpha);
    if (big) {
        float br[] = { -1.0f, 1.3f, 1.0f, 1.3f, 0.9f, 3.0f, -0.9f, 3.0f };
        fpoly(t, &f, br, 4, 0xF2F2EE, 0xC8CCD0, alpha);
        float w[] = { -0.75f, 2.4f, 0.75f, 2.4f, 0.72f, 2.75f, -0.72f, 2.75f };
        fpoly(t, &f, w, 4, 0x3A4A60, 0x3A4A60, alpha);
        float mm[] = { -0.07f, 3.0f, 0.07f, 3.0f, 0.07f, mast, -0.07f, mast };
        fpoly(t, &f, mm, 4, 0x8A8E96, 0x6A6E76, alpha);
        float yard[] = { -0.9f, mast - 1.2f, 0.9f, mast - 1.2f, 0.9f, mast - 1.08f, -0.9f, mast - 1.08f };
        fpoly(t, &f, yard, 4, 0x8A8E96, 0x6A6E76, alpha);
    } else {
        float cab[] = { -0.7f, 1.3f, 0.7f, 1.3f, 0.6f, 1.9f, -0.6f, 1.9f };
        fpoly(t, &f, cab, 4, 0xE0E4E8, 0xA8B0B8, alpha);
        float mm[] = { -0.05f, 1.3f, 0.05f, 1.3f, 0.05f, mast, -0.05f, mast };
        fpoly(t, &f, mm, 4, 0xC8A070, 0x8A6A40, alpha);
        float sail[] = { 0.08f, mast - 0.1f, 0.08f, 1.6f, 1.25f, 1.6f };
        fpoly(t, &f, sail, 3, 0xFFFFFF, 0xD8DCE0, alpha);
    }
    float flag[] = { 0.05f, mast, 0.55f, mast - 0.15f, 0.05f, mast - 0.32f };
    fpoly(t, &f, flag, 3, 0xF2B31C, 0xD8902A, alpha);
    /* its wake */
    pu_line(t, f.ox - hw * c->s * k, f.oy + 2, f.ox - hw * 1.8f * c->s * k, f.oy + 6, 1.2f, 0xFFFFFF, alpha / 2);
    pu_line(t, f.ox + hw * c->s * k, f.oy + 2, f.ox + hw * 1.8f * c->s * k, f.oy + 6, 1.2f, 0xFFFFFF, alpha / 2);
}

/* --------------------------------------------------------------------------
 * Everything that moves
 * -------------------------------------------------------------------------- */

static void weather(const pu_view_t *v, const pu_tgt_t *t)
{
    const pu_cam_t *c = &v->cam;
    if (v->L->snow) {
        for (int i = 0; i < 150; i++) {
            uint32_t h = (uint32_t)(i + 1) * 2654435761u;
            float sp = 30.0f + (h % 50);
            float x = fmodf((float)(h % 1000) / 1000.0f * c->W - v->t * (v->L->wind ? 90.0f : 12.0f) +
                                8.0f * sinf(v->t * 1.3f + i) + 100000.0f,
                            (float)c->W);
            float y = fmodf((float)((h >> 10) % 1000) / 1000.0f * c->H + v->t * sp, (float)c->H);
            pu_disc(t, x, y, 1.2f + (h % 3) * 0.6f, 0xFFFFFF, 200);
        }
    }
    if (v->L->wind) {
        int n = 10 + v->L->wind * 8;
        for (int i = 0; i < n; i++) {
            uint32_t h = (uint32_t)(i + 11) * 2246822519u;
            float sp = 500.0f + (h % 400);
            float len = 40.0f + (h % 80);
            float x = fmodf((float)(h % 1000) / 1000.0f * (c->W + 400) - v->t * sp + 100000.0f, (float)(c->W + 400)) - 200;
            float y = (float)((h >> 12) % 1000) / 1000.0f * c->H;
            pu_line(t, x, y, x + len, y + 2 * sinf(v->t * 3 + i), 0.8f, 0xFFFFFF, 70);
        }
    }
}

static void fx(const pu_view_t *v, const pu_tgt_t *t, const pu_sim_t *s)
{
    const pu_cam_t *c = &v->cam;
    for (int i = 0; i < s->nfx; i++) {
        const pu_fx_t *f = &s->fx[i];
        float x = pu_sx(c, f->x), y = pu_sy(c, f->y), r = pu_maxf(1.2f, f->size * c->s);
        int a = f->life > 0.3f ? 256 : (int)(f->life / 0.3f * 256);
        switch (f->kind) {
        case PU_FX_SPLASH: pu_disc(t, x, y, r, 0xE0F4FF, a * 3 / 4); break;
        case PU_FX_SPLINTER: pu_line(t, x, y, x + f->vx * 2, y - f->vy * 2, pu_maxf(0.8f, r * 0.4f), 0x9A6A3A, a); break;
        case PU_FX_SPARK:
            pu_glow(t, x, y, r * 3, 0xFFB040, a / 2);
            pu_disc(t, x, y, r * 0.6f, 0xFFF0B0, a);
            break;
        case PU_FX_DUST: pu_disc(t, x, y, r * 1.6f, 0xB8B0A4, a / 2); break;
        default: pu_disc(t, x, y, r, 0xFFFFFF, a); break;
        }
    }
}

static void test_scene(const pu_view_t *v, const pu_tgt_t *t)
{
    const pu_sim_t *s = v->sim;
    const pu_cam_t *c = &v->cam;
    if (s->boat && s->boat_z <= 0) boat(v, t, s);
    /* cables behind, then the rest, the road over it all */
    for (int pass = 0; pass < 3; pass++) {
        for (int i = 0; i < s->nb; i++) {
            const pu_beam_t *e = &s->bm[i];
            if (e->flags & PU_BF_VEH) continue;
            int want = e->mat == PU_CABLE ? 0 : e->mat == PU_ROAD ? 2 : 1;
            if (want != pass) continue;
            const pu_pt_t *a = &s->pt[e->a], *b = &s->pt[e->b];
            bool beside = false;
            if (e->mat != PU_ROAD && !(e->flags & PU_BF_HALF) && e->des != 0xFFFF && v->des) {
                /* a beam that shares its joints with a road */
                for (int k = 0; k < s->nbdes && !beside; k++) {
                    const pu_beam_t *q = &s->bm[k];
                    beside = q->mat == PU_ROAD && ((q->a == e->a && q->b == e->b) || (q->a == e->b && q->b == e->a));
                }
            }
            float ext = 0.5f;
            if (e->mat == PU_HYD) ext = 0.25f + 0.5f * (s->hyd - 0.55f) / 0.45f;
            draw_beam(v, t, a->x, a->y, b->x, b->y, e->mat, e->ratio, (e->flags & PU_BF_HALF) != 0,
                      (e->flags & PU_BF_SLACK) != 0, e->mat == PU_HYD ? e->rest0 * s->hyd : e->rest, beside, ext, 0, i);
        }
    }
    for (int n = 0; n < s->nnodes; n++) {
        const pu_pt_t *p = &s->pt[n];
        joint(t, c, p->x, p->y, (p->flags & PU_PF_FIXED) != 0, 0);
    }
    for (int k = s->nveh - 1; k >= 0; k--) vehicle(v, t, s, &s->veh[k], k);
    if (s->boat && s->boat_z > 0) boat(v, t, s);
    fx(v, t, s);
}

static void edit_scene(const pu_view_t *v, const pu_tgt_t *t)
{
    const pu_design_t *d = v->des;
    const pu_cam_t *c = &v->cam;
    for (int pass = 0; pass < 3; pass++) {
        for (int i = 0; i < d->nb; i++) {
            int m = d->bm[i];
            int want = m == PU_CABLE ? 0 : m == PU_ROAD ? 2 : 1;
            if (want != pass) continue;
            bool beside = false;
            if (m != PU_ROAD) {
                for (int k = 0; k < d->nb && !beside; k++) {
                    beside = d->bm[k] == PU_ROAD && ((d->ba[k] == d->ba[i] && d->bb[k] == d->bb[i]) ||
                                                     (d->ba[k] == d->bb[i] && d->bb[k] == d->ba[i]));
                }
            }
            uint32_t hl = (v->del_mode && v->hl_beam == i) ? 0xFF3030 : 0;
            draw_beam(v, t, d->gx[d->ba[i]] * 0.5f, d->gy[d->ba[i]] * 0.5f, d->gx[d->bb[i]] * 0.5f,
                      d->gy[d->bb[i]] * 0.5f, m, 0, false, false, 0, beside, 0.5f, hl, i);
        }
    }
    for (int n = 0; n < d->nn; n++) {
        uint32_t hl = (v->del_mode && v->hl_node == n) ? 0xFF3030 : 0;
        joint(t, c, d->gx[n] * 0.5f, d->gy[n] * 0.5f, n < d->nanch, hl);
    }
    if (v->drag) {
        float x0 = pu_sx(c, v->dgx0 * 0.5f), y0 = pu_sy(c, v->dgy0 * 0.5f);
        float x1 = pu_sx(c, v->dgx1 * 0.5f), y1 = pu_sy(c, v->dgy1 * 0.5f);
        float hw = hw_px(v->dmat, c->s);
        pu_beam_style_t s = { 0 };
        s.style = beam_style(v->dmat, v->L->world);
        s.base = PU_MAT[v->dmat].rgb;
        s.upm = c->s;
        s.alpha = 210;
        s.ghost = true;
        s.ext = 0.5f;
        if (v->dbad) {
            s.tint = 0xFF2020;
            s.tint_k = 0.6f;
        }
        if (v->dmat == PU_ROAD) {
            float dx = x1 - x0, dy = y1 - y0, l = sqrtf(dx * dx + dy * dy) + 1e-6f;
            float nx = -dy / l, ny = dx / l;
            if (ny < 0) {
                nx = -nx;
                ny = -ny;
            }
            pu_beam(t, x0 + nx * hw * 0.9f, y0 + ny * hw * 0.9f, x1 + nx * hw * 0.9f, y1 + ny * hw * 0.9f, hw, &s);
        } else if (v->dmat == PU_CABLE) {
            pu_line(t, x0, y0, x1, y1, hw, v->dbad ? 0xFF4040 : 0x2C2C30, 220);
        } else {
            pu_beam(t, x0, y0, x1, y1, hw, &s);
        }
        pu_ring(t, x1, y1, 0.3f * c->s + 6, 2.5f, v->dbad ? 0xFF4040 : 0xFFFFFF, 230);
        joint(t, c, v->dgx0 * 0.5f, v->dgy0 * 0.5f, false, 0xFFE060);
    }
    if (v->cursor) {
        float x = pu_sx(c, v->curx * 0.5f), y = pu_sy(c, v->cury * 0.5f);
        float r = 0.25f * c->s + 8;
        pu_ring(t, x, y, r, 3, 0x000000, 140);
        pu_ring(t, x, y, r, 2, 0xFFE060, 256);
        pu_line(t, x - r - 8, y, x - r + 4, y, 1.2f, 0xFFE060, 256);
        pu_line(t, x + r - 4, y, x + r + 8, y, 1.2f, 0xFFE060, 256);
        pu_line(t, x, y - r - 8, x, y - r + 4, 1.2f, 0xFFE060, 256);
        pu_line(t, x, y + r - 4, x, y + r + 8, 1.2f, 0xFFE060, 256);
    }
}

void pu_draw_fg(const pu_view_t *v, const pu_tgt_t *t)
{
    if (v->mode == PU_VIEW_EDIT) edit_scene(v, t);
    else if (v->sim) test_scene(v, t);
    if (v->mode != PU_VIEW_EDIT) weather(v, t);
}

bool pu_draw_fg_box(const pu_view_t *v, int *x0, int *y0, int *x1, int *y1)
{
    const pu_cam_t *c = &v->cam;
    if (v->mode == PU_VIEW_EDIT) {
        /* the bridge, the beam being drawn and the cursor */
        const pu_design_t *d = v->des;
        float a = 1e9f, b = 1e9f, cc = -1e9f, dd = -1e9f;
        for (int i = 0; i < d->nn; i++) {
            float x = d->gx[i] * 0.5f, y = d->gy[i] * 0.5f;
            if (x < a) a = x;
            if (x > cc) cc = x;
            if (y < b) b = y;
            if (y > dd) dd = y;
        }
        float px[3] = { v->dgx1 * 0.5f, v->curx * 0.5f, v->dgx0 * 0.5f }, py[3] = { v->dgy1 * 0.5f, v->cury * 0.5f, v->dgy0 * 0.5f };
        for (int k = 0; k < 3; k++) {
            if ((k == 0 || k == 2) && !v->drag) continue;
            if (k == 1 && !v->cursor) continue;
            if (px[k] < a) a = px[k];
            if (px[k] > cc) cc = px[k];
            if (py[k] < b) b = py[k];
            if (py[k] > dd) dd = py[k];
        }
        if (a > cc) return false;
        float m = 0.5f + 30.0f / c->s;
        int X0 = (int)pu_sx(c, a - m), X1 = (int)pu_sx(c, cc + m), Y0 = (int)pu_sy(c, dd + m), Y1 = (int)pu_sy(c, b - m);
        *x0 = X0 < 0 ? 0 : X0;
        *y0 = Y0 < 0 ? 0 : Y0;
        *x1 = X1 > c->W ? c->W : X1;
        *y1 = Y1 > c->H ? c->H : Y1;
        return *x0 < *x1 && *y0 < *y1;
    }
    if (v->L->snow || v->L->wind || !v->sim) {
        *x0 = 0;
        *y0 = 0;
        *x1 = c->W;
        *y1 = c->H;
        return true;
    }
    const pu_sim_t *s = v->sim;
    float a = 1e9f, b = 1e9f, cc = -1e9f, d = -1e9f;
    for (int i = 0; i < s->np; i++) {
        const pu_pt_t *p = &s->pt[i];
        if (p->y < -60) continue;
        float h = (p->flags & PU_PF_VEH) ? 3.4f : 0.4f;
        if (p->x - h < a) a = p->x - h;
        if (p->x + h > cc) cc = p->x + h;
        if (p->y - h < b) b = p->y - h;
        if (p->y + h > d) d = p->y + h;
    }
    for (int i = 0; i < s->nfx; i++) {
        const pu_fx_t *f = &s->fx[i];
        if (f->x - 1 < a) a = f->x - 1;
        if (f->x + 1 > cc) cc = f->x + 1;
        if (f->y - 1 < b) b = f->y - 1;
        if (f->y + 1 > d) d = f->y + 1;
    }
    if (s->boat) {
        const pu_level_t *L = v->L;
        float k = 2.2f;
        if (L->chan - 3 * k < a) a = L->chan - 3 * k;
        if (L->chan + 3 * k > cc) cc = L->chan + 3 * k;
        if (L->water - 3 < b) b = L->water - 3;
        if (L->water + L->mast * 0.5f * k + 1 > d) d = L->water + L->mast * 0.5f * k + 1;
    }
    if (a > cc) return false;
    int X0 = (int)pu_sx(c, a) - 6, X1 = (int)pu_sx(c, cc) + 6, Y0 = (int)pu_sy(c, d) - 6, Y1 = (int)pu_sy(c, b) + 6;
    if (X0 < 0) X0 = 0;
    if (Y0 < 0) Y0 = 0;
    if (X1 > c->W) X1 = c->W;
    if (Y1 > c->H) Y1 = c->H;
    if (X0 >= X1 || Y0 >= Y1) return false;
    *x0 = X0;
    *y0 = Y0;
    *x1 = X1;
    *y1 = Y1;
    return true;
}
