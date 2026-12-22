/*
 * CORSARIO - the instruments (see pr_hud.h); the font and the shapes are
 * Planeo's
 */
#include "pr_hud.h"
#include "pr_game.h"
#include "pr_render.h"
#include "pr_ship.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

/* --------------------------------------------------------------------------
 * The font: 5 x 7, a row a byte, bit 4 the left column
 * -------------------------------------------------------------------------- */

typedef struct {
    char    c;
    uint8_t r[7];
} glyph_t;

static const glyph_t FONT[] = {
    { '0', { 0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E } }, { '1', { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E } },
    { '2', { 0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F } }, { '3', { 0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E } },
    { '4', { 0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02 } }, { '5', { 0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E } },
    { '6', { 0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E } }, { '7', { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 } },
    { '8', { 0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E } }, { '9', { 0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C } },
    { 'A', { 0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 } }, { 'B', { 0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E } },
    { 'C', { 0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E } }, { 'D', { 0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C } },
    { 'E', { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F } }, { 'F', { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10 } },
    { 'G', { 0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F } }, { 'H', { 0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 } },
    { 'I', { 0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E } }, { 'J', { 0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C } },
    { 'K', { 0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11 } }, { 'L', { 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F } },
    { 'M', { 0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11 } }, { 'N', { 0x11, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11 } },
    { 'O', { 0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E } }, { 'P', { 0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10 } },
    { 'Q', { 0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D } }, { 'R', { 0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11 } },
    { 'S', { 0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E } }, { 'T', { 0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04 } },
    { 'U', { 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E } }, { 'V', { 0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04 } },
    { 'W', { 0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A } }, { 'X', { 0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11 } },
    { 'Y', { 0x11, 0x11, 0x11, 0x0A, 0x04, 0x04, 0x04 } }, { 'Z', { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F } },
    { '/', { 0x01, 0x01, 0x02, 0x04, 0x08, 0x10, 0x10 } }, { '.', { 0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C } },
    { ':', { 0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x0C, 0x00 } }, { '-', { 0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00 } },
    { '%', { 0x18, 0x19, 0x02, 0x04, 0x08, 0x13, 0x03 } }, { '!', { 0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04 } },
    { ',', { 0x00, 0x00, 0x00, 0x00, 0x0C, 0x04, 0x08 } },
};

static const uint8_t *glyph(char c)
{
    if (c >= 'a' && c <= 'z') c = (char)(c - 32);
    for (size_t i = 0; i < sizeof FONT / sizeof FONT[0]; i++)
        if (FONT[i].c == c) return FONT[i].r;
    return NULL;
}

static inline void put(uint16_t *out, int W, int Y0, int Y1, int x, int y, uint16_t c)
{
    if ((unsigned)x < (unsigned)W && y >= Y0 && y < Y1) out[y * W + x] = c;
}

static void block(uint16_t *out, int W, int Y0, int Y1, int x, int y, int s, uint16_t c)
{
    for (int j = 0; j < s; j++)
        for (int i = 0; i < s; i++) put(out, W, Y0, Y1, x + i, y + j, c);
}

int prh_text_w(const char *txt, int s)
{
    int n = (int)strlen(txt);
    return n ? n * 6 * s - s : 0;
}

int prh_text(uint16_t *out, int W, int Y0, int Y1, int x, int y, int s, const char *txt, uint16_t col)
{
    /* the edge first: every lit pixel's neighbours in dark */
    for (int pass = 0; pass < 2; pass++) {
        int cx = x;
        for (const char *p = txt; *p; p++, cx += 6 * s) {
            const uint8_t *g = glyph(*p);
            if (!g) continue;
            for (int r = 0; r < 7; r++)
                for (int b = 0; b < 5; b++) {
                    if (!(g[r] & (0x10 >> b))) continue;
                    int px = cx + b * s, py = y + r * s;
                    if (pass == 0) {
                        block(out, W, Y0, Y1, px - 1, py - 1, s + 2, 0x18C3);
                    } else {
                        block(out, W, Y0, Y1, px, py, s, col);
                    }
                }
        }
    }
    return prh_text_w(txt, s);
}

/* --------------------------------------------------------------------------
 * Shapes
 * -------------------------------------------------------------------------- */

static void rect(uint16_t *out, int W, int Y0, int Y1, int x, int y, int w, int h, uint16_t c, int a)
{
    int x0 = x < 0 ? 0 : x, y0 = y < Y0 ? Y0 : y, x1 = x + w > W ? W : x + w, y1 = y + h > Y1 ? Y1 : y + h;
    for (int j = y0; j < y1; j++) {
        uint16_t *o = out + j * W;
        if (a >= 32)
            for (int i = x0; i < x1; i++) o[i] = c;
        else
            for (int i = x0; i < x1; i++) o[i] = prr_blend(o[i], c, a);
    }
}

/* a disc (r1 = 0) or a ring between r1 and r2, soft at the edges */
static void ring(uint16_t *out, int W, int Y0, int Y1, float cx, float cy, float r1, float r2, uint16_t c, int a)
{
    int x0 = (int)(cx - r2 - 1), x1 = (int)(cx + r2 + 2), y0 = (int)(cy - r2 - 1), y1 = (int)(cy + r2 + 2);
    if (x0 < 0) x0 = 0;
    if (y0 < Y0) y0 = Y0;
    if (x1 > W) x1 = W;
    if (y1 > Y1) y1 = Y1;
    float out2 = (r2 + 1) * (r2 + 1), full_out = r2 * r2;
    float in2 = r1 > 1 ? (r1 - 1) * (r1 - 1) : 0, full_in = r1 * r1;
    for (int y = y0; y < y1; y++) {
        uint16_t *o = out + y * W;
        float dy = (float)y + 0.5f - cy, dy2 = dy * dy;
        if (dy2 >= out2) continue;
        /* only the pixels this row of it can have: a thin ring is mostly
         * its hole (a pixel to spare on each side; the test below decides) */
        float half = sqrtf(out2 - dy2) + 1.0f, hole = r1 > 0 && dy2 < in2 ? sqrtf(in2 - dy2) - 1.0f : 0;
        int xa = (int)(cx - half) - 1, xb = (int)(cx + half) + 2;
        int ha = x1, hb = x1;
        if (hole > 1.0f) {
            ha = (int)(cx - hole) + 1;
            hb = (int)(cx + hole) - 1;
        }
        if (xa < x0) xa = x0;
        if (xb > x1) xb = x1;
        /* and the pixels that are surely whole: no distance to work out */
        int wa = x1, wb = x1;
        if (dy2 < full_out && (r1 <= 0 || dy2 >= full_in)) {
            float in = sqrtf(full_out - dy2) - 1.0f;
            if (in > 1.0f) {
                wa = (int)(cx - in) + 1;
                wb = (int)(cx + in) - 1;
                if (wa < xa) wa = xa;
                if (wb > xb) wb = xb;
            }
        }
        for (int x = xa; x < xb; x++) {
            if (x >= ha && x < hb) {
                x = hb - 1;
                continue;
            }
            if (x >= wa && x < wb) {
                if (a >= 32)
                    for (; x < wb; x++) o[x] = c;
                else
                    for (; x < wb; x++) o[x] = prr_blend(o[x], c, a);
                x--;
                continue;
            }
            float dx = (float)x + 0.5f - cx;
            float d2 = dx * dx + dy2;
            if (d2 >= out2 || (r1 > 0 && d2 <= in2)) continue;
            if (d2 <= full_out && (r1 <= 0 || d2 >= full_in)) {
                o[x] = prr_blend(o[x], c, a);
                continue;
            }
            float d = sqrtf(d2);
            float cov = 1.0f;
            if (d > r2) cov = 1.0f - (d - r2);
            else if (r1 > 0 && d < r1) cov = 1.0f - (r1 - d);
            if (cov <= 0) continue;
            if (cov > 1) cov = 1;
            o[x] = prr_blend(o[x], c, (int)((float)a * cov));
        }
    }
}

/* --------------------------------------------------------------------------
 * Layout and drawing
 * -------------------------------------------------------------------------- */

void prh_layout(prh_layout_t *L, int W, int H)
{
    memset(L, 0, sizeof *L);
    L->W = W;
    L->H = H;
    float u = (float)H / 240.0f;
    L->u = u;
    L->btn_s = (int)(24 * u);
    L->btn_y = (int)(6 * u);
    L->btn_x[PH_BTN_PAUSE] = (int)(6 * u);
    L->btn_x[PH_BTN_VIEW] = W - (int)(6 * u) - L->btn_s;
    L->sail_x0 = W - (int)(28 * u);
    L->sail_x1 = W - (int)(13 * u);
    L->sail_y0 = (int)(110 * u);
    L->sail_y1 = H - (int)(22 * u);
    L->fire_r = 21 * u;
    L->fire_y = (float)H - 34 * u;
    L->fire_x[0] = (float)W - 140 * u;
    L->fire_x[1] = (float)W - 84 * u;
    L->wheel_r = 26 * u;
    L->wheel_x = 60 * u;
    L->wheel_y = (float)H - 46 * u;
    L->map_r = 33 * u;
    L->map_x = (float)W - 6 * u - L->map_r;
    L->map_y = 36 * u + L->map_r;
}

static void icon(uint16_t *out, int W, int Y0, int Y1, int i, int x, int y, int s, uint16_t c, float u)
{
    float cx = (float)x + (float)s * 0.5f, cy = (float)y + (float)s * 0.5f, r = (float)s * 0.3f;
    int t = (int)(2.2f * u + 0.5f);
    if (i == PH_BTN_PAUSE) {
        rect(out, W, Y0, Y1, (int)(cx - r * 0.7f), (int)(cy - r), t, (int)(r * 2), c, 32);
        rect(out, W, Y0, Y1, (int)(cx + r * 0.7f) - t, (int)(cy - r), t, (int)(r * 2), c, 32);
    } else {
        rect(out, W, Y0, Y1, (int)(cx - r * 1.1f), (int)(cy - r * 0.6f), (int)(r * 2.2f), (int)(r * 1.4f), c, 32);
        ring(out, W, Y0, Y1, cx, cy + r * 0.1f, 0, r * 0.45f, 0x2124, 32);
        rect(out, W, Y0, Y1, (int)(cx - r * 0.4f), (int)(cy - r * 0.95f), (int)(r * 0.8f), (int)(r * 0.4f), c, 32);
    }
}

static void tri2(uint16_t *out, int W, int Y0, int Y1, float ax, float ay, float bx, float by, float cx, float cy, uint16_t c,
                 int a)
{
    float xs[3] = { ax, bx, cx }, ys[3] = { ay, by, cy };
    prb_fill(out, W, Y0, Y1, xs, ys, c, a, NULL);
}

/* an arrowhead at (x, y) pointing along (dx, dy) */
static void arrow(uint16_t *out, int W, int Y0, int Y1, float x, float y, float dx, float dy, float sz, uint16_t c)
{
    float px = -dy, py = dx;
    float xs[3] = { x + dx * sz, x - dx * sz * 0.6f + px * sz * 0.8f, x - dx * sz * 0.6f - px * sz * 0.8f };
    float ys[3] = { y + dy * sz, y - dy * sz * 0.6f + py * sz * 0.8f, y - dy * sz * 0.6f - py * sz * 0.8f };
    float xo[3], yo[3];
    for (int k = 0; k < 3; k++) {
        xo[k] = x + (xs[k] - x) * 1.35f;
        yo[k] = y + (ys[k] - y) * 1.35f;
    }
    prb_fill(out, W, Y0, Y1, xo, yo, 0x0841, 18, NULL);
    prb_fill(out, W, Y0, Y1, xs, ys, c, 32, NULL);
}

/* the chart: heading up, about 10 m a pixel at 240 rows */
static void chart(const prh_layout_t *L, const prh_state_t *s, uint16_t *out, int Y0, int Y1)
{
    int W = L->W;
    float cx = L->map_x, cy = L->map_y, R = L->map_r;
    float scale = 320.0f / R;                       /* metres a pixel */
    float fx = cosf(s->yaw), fy = sinf(s->yaw), rx = sinf(s->yaw), ry = -cosf(s->yaw);
    const pw_world_t *w = s->world;
    uint16_t sea = prr_565(0x0E2A44), land = prr_565(0xC8B888), shore = prr_565(0x5E9AA6);
    int ya = (int)(cy - R), yb = (int)(cy + R) + 1, xa = (int)(cx - R), xb = (int)(cx + R) + 1;
    if (ya < Y0) ya = Y0;
    if (yb > Y1) yb = Y1;
    if (xa < 0) xa = 0;
    if (xb > W) xb = W;
    const int lv = 3, lg = PW_LG - lv;
    const uint32_t mk = (1u << lg) - 1;
    float tm = PW_TEXM * (float)(1 << lv);
    float itm = 1.0f / tm, off = PW_SIZE * 8.0f;     /* keeps the texel's sum positive for the cast */
    for (int y = ya; y < yb; y++) {
        uint16_t *o = out + (size_t)y * W;
        float dy = (float)y + 0.5f - cy;
        float dx0 = (float)xa + 0.5f - cx;
        /* the world's point under the row's first pixel, and its step */
        float wx = (s->x + (fx * -dy + rx * dx0) * scale + off) * itm, wy = (s->y + (fy * -dy + ry * dx0) * scale + off) * itm;
        float sx = rx * scale * itm, sy = ry * scale * itm;
        for (int x = xa; x < xb; x++, wx += sx, wy += sy) {
            float dx = (float)x + 0.5f - cx;
            float d2 = dx * dx + dy * dy;
            if (d2 > R * R) continue;
            uint16_t c = sea;
            int a = 20;
            if (w && w->lev[lv]) {
                uint32_t t = w->lev[lv][prw_idx((uint32_t)(int)wx & mk, (uint32_t)(int)wy & mk, lg)];
                if (!(t & PW_WATER)) c = land, a = 26;
                else if (PW_DEPTH(t) < 10) c = shore;
            }
            if (d2 > (R - 1.5f * L->u) * (R - 1.5f * L->u)) c = 0xFFFF, a = 14;
            o[x] = prr_blend(o[x], c, a);
        }
    }
    /* the dots: the other ships, the ports, the marks */
    for (int i = 0; i < s->ndot; i++) {
        const prh_dot_t *d = &s->dot[i];
        float px = (d->dx * rx + d->dy * ry) / scale, py = -(d->dx * fx + d->dy * fy) / scale;
        float l = sqrtf(px * px + py * py), lim = R - 3.0f * L->u;
        if (l > lim) {
            if (!d->big) continue;
            px *= lim / l;
            py *= lim / l;
        }
        ring(out, W, Y0, Y1, cx + px, cy + py, 0, (d->big ? 2.6f : 1.8f) * L->u, d->col, 32);
    }
    /* the ship */
    float u = L->u;
    tri2(out, W, Y0, Y1, cx, cy - 5 * u, cx - 3.2f * u, cy + 4 * u, cx + 3.2f * u, cy + 4 * u, 0xFFFF, 32);
    /* the wind on the rim, pointing in, coloured by what it gives */
    float wx = -sinf(s->awa), wy = -cosf(s->awa);
    uint16_t wc = s->eff <= 0 ? prr_565(0xFF4A3A) : s->eff < 0.6f ? prr_565(0xFFC23C) : prr_565(0x7CE8FF);
    arrow(out, W, Y0, Y1, cx + wx * (R + 1.0f * u), cy + wy * (R + 1.0f * u), -wx, -wy, 6.0f * u, wc);
}

static void wheel(const prh_layout_t *L, const prh_state_t *s, uint16_t *out, int Y0, int Y1)
{
    int W = L->W;
    float u = L->u;
    float x = s->rud_on ? s->rud_bx : L->wheel_x, y = L->wheel_y, r = L->wheel_r;
    uint16_t wood = prr_565(0xC89A5C);
    int a = s->rud_on ? 26 : 16;
    ring(out, W, Y0, Y1, x, y, r - 4 * u, r - 1.5f * u, wood, a);
    ring(out, W, Y0, Y1, x, y, 0, 4 * u, wood, a);
    float rot = s->rud * 1.7f;
    for (int k = 0; k < 6; k++) {
        float an = rot + (float)k * 1.0472f;
        float cs = cosf(an), sn = sinf(an);
        float px = -sn, py = cs;
        float x0 = x + sn * 3 * u, y0 = y - cs * 3 * u, x1 = x + sn * (r + 3 * u), y1 = y - cs * (r + 3 * u);
        float t = 1.2f * u;
        tri2(out, W, Y0, Y1, x0 + px * t, y0 + py * t, x1 + px * t, y1 + py * t, x1 - px * t, y1 - py * t, wood, a);
        tri2(out, W, Y0, Y1, x0 + px * t, y0 + py * t, x1 - px * t, y1 - py * t, x0 - px * t, y0 - py * t, wood, a);
        if (k == 0) ring(out, W, Y0, Y1, x1, y1, 0, 2.4f * u, prr_565(0xFFC23C), a);
    }
    /* which way it turns */
    float ah = 4 * u;
    tri2(out, W, Y0, Y1, x - r - 9 * u, y, x - r - 4 * u, y - ah, x - r - 4 * u, y + ah, 0xFFFF, 14);
    tri2(out, W, Y0, Y1, x + r + 9 * u, y, x + r + 4 * u, y - ah, x + r + 4 * u, y + ah, 0xFFFF, 14);
}

static void fire_button(const prh_layout_t *L, const prh_state_t *s, uint16_t *out, int Y0, int Y1, int side)
{
    int W = L->W;
    float u = L->u;
    float x = L->fire_x[side], y = L->fire_y, r = L->fire_r;
    bool held = (s->pressed >> (4 + side)) & 1;
    float rl = s->reload[side];
    ring(out, W, Y0, Y1, x, y, 0, r, held ? prr_565(0xFF8A1E) : 0x0000, held ? 24 : 13);
    /* the reload: a ring that fills */
    if (rl > 0) {
        float stop = (1.0f - rl) * 6.2831853f;
        for (int k = 0; k < 24; k++) {
            float a0 = (float)k / 24.0f * 6.2831853f;
            if (a0 > stop) break;
            float a1 = a0 + 6.2831853f / 24.0f;
            float c0 = sinf(a0), s0 = -cosf(a0), c1 = sinf(a1), s1 = -cosf(a1);
            float ri = r - 3 * u;
            tri2(out, W, Y0, Y1, x + c0 * ri, y + s0 * ri, x + c0 * r, y + s0 * r, x + c1 * r, y + s1 * r, 0x9CF3, 22);
            tri2(out, W, Y0, Y1, x + c0 * ri, y + s0 * ri, x + c1 * r, y + s1 * r, x + c1 * ri, y + s1 * ri, 0x9CF3, 22);
        }
    } else {
        ring(out, W, Y0, Y1, x, y, r - 2.5f * u, r, prr_565(0xFF8A1E), 30);
    }
    /* a gun's mouth and the way it fires */
    uint16_t c = rl > 0 ? prr_565(0x8A8A8A) : 0xFFFF;
    float d = side ? 1.0f : -1.0f;
    ring(out, W, Y0, Y1, x - d * 4 * u, y, 0, 5 * u, c, 30);
    ring(out, W, Y0, Y1, x - d * 4 * u, y, 0, 2.5f * u, 0x0000, 30);
    arrow(out, W, Y0, Y1, x + d * 8 * u, y, d, 0, 5 * u, c);
}

static const int KIND_WORD[] = { PT_W_BUOYS, PT_W_SMUGGLE, PT_W_RACE, PT_W_ATTACK };
static const int PLACE_WORD[] = { PT_W_FIRST, PT_W_SECOND, PT_W_THIRD, PT_W_FOURTH };

void prh_draw(const prh_layout_t *L, const prh_state_t *s, const prt_set_t *t, uint16_t *out, int Y0, int Y1)
{
    int W = L->W, H = L->H;
    float u = L->u;
    char b[48];
    uint16_t white = 0xFFFF, amber = prr_565(0xFFC23C), red = prr_565(0xFF4A3A), green = prr_565(0x7CFF8C);
    int top = (int)(6 * u);
    for (int i = 0; i < PH_BTNS; i++) {
        bool on = (s->pressed >> i) & 1;
        int bx = L->btn_x[i], by = L->btn_y, bs = L->btn_s;
        ring(out, W, Y0, Y1, (float)bx + (float)bs * 0.5f, (float)by + (float)bs * 0.5f, 0, (float)bs * 0.5f,
             on ? prr_565(0xFF8A1E) : 0x0000, on ? 26 : 13);
        icon(out, W, Y0, Y1, i, bx, by, bs, white, u);
    }
    if (t && t->ok) {
        /* the speed, and the hull under it */
        int x = L->btn_x[PH_BTN_PAUSE] + L->btn_s + (int)(8 * u);
        snprintf(b, sizeof b, "%d", (int)(s->speed_kn + 0.5f));
        int w = prt_num(out, W, Y0, Y1, t, PT_M, b, x, top, white, PT_LEFT);
        int dy = t->dig[PT_M][0].h - t->word[PT_S][PT_W_KN].h - (int)(2 * u);
        prt_draw(out, W, Y0, Y1, &t->word[PT_S][PT_W_KN], x + w + (int)(3 * u), top + dy, white, PT_LEFT);
        int hy = top + t->dig[PT_M][0].h + (int)(2 * u), hw = (int)(64 * u), hh = (int)(5 * u);
        rect(out, W, Y0, Y1, x, hy, hw, hh, 0x0000, 14);
        float hp = s->hp < 0 ? 0 : s->hp;
        uint16_t hc = hp > 0.6f ? green : hp > 0.3f ? amber : red;
        rect(out, W, Y0, Y1, x + 1, hy + 1, (int)((float)(hw - 2) * hp), hh - 2, hc, 28);
        /* the mission */
        if (s->kind >= 0 && s->kind < PG_KINDS) {
            int cx = W / 2 - (int)(10 * u);
            int y = top;
            const prt_mask_t *kw = &t->word[PT_S][KIND_WORD[s->kind]];
            b[0] = 0;
            if (s->kind == PG_BUOYS || s->kind == PG_RACE) snprintf(b, sizeof b, "%d/%d", s->next, s->npt);
            else if (s->kind == PG_ATTACK) snprintf(b, sizeof b, "%d/%d", s->sunk, s->targets);
            int wn = b[0] ? prt_num_w(t, PT_S, b) + (int)(5 * u) : 0;
            int ww = kw->w + wn;
            prt_draw(out, W, Y0, Y1, kw, cx - ww / 2, y, amber, PT_LEFT);
            if (b[0]) prt_num(out, W, Y0, Y1, t, PT_S, b, cx - ww / 2 + kw->w + (int)(5 * u), y, white, PT_LEFT);
            y += kw->h;
            if (s->clock >= 0 || s->done) {
                float shown = s->clock;
                bool late = false;
                if (s->limit > 0 && !s->done) {
                    shown = s->limit - s->clock;
                    late = shown < 30.0f;
                }
                prm_fmt_time(b, sizeof b, shown);
                prt_num(out, W, Y0, Y1, t, PT_M, b, cx, y, late ? red : white, PT_CENTER);
                if (s->kind == PG_RACE && s->place > 0 && s->place <= 4) {
                    const prt_mask_t *pm = &t->word[PT_S][PLACE_WORD[s->place - 1]];
                    prt_draw(out, W, Y0, Y1, pm, cx + prt_num_w(t, PT_M, b) / 2 + (int)(6 * u),
                             y + t->dig[PT_M][0].h - pm->h - (int)(2 * u), s->place == 1 ? green : amber, PT_LEFT);
                }
                y += t->dig[PT_M][0].h;
            }
            if (s->kind == PG_SMUGGLE && !s->done)
                prt_draw(out, W, Y0, Y1, &t->word[PT_S][s->carrying ? PT_W_TODELIVER : PT_W_TOLOAD], cx, y, white, PT_CENTER);
            if (s->clock < 0) {
                int n = (int)ceilf(-s->clock);
                snprintf(b, sizeof b, "%d", n);
                prt_num(out, W, Y0, Y1, t, PT_L, b, cx, y, amber, PT_CENTER);
            }
        }
        /* a banner, a moment */
        if (s->banner >= 0 && s->banner < PT_WORDS && (s->banner_t < 1.8f || s->done)) {
            const prt_mask_t *m = &t->word[PT_L][s->banner];
            uint16_t c = s->banner == PT_W_YOU_SUNK || s->banner == PT_W_LOST || s->banner == PT_W_AGROUND ||
                                 s->banner == PT_W_TIMEUP || s->banner == PT_W_SPOTTED
                             ? red
                             : amber;
            prt_draw(out, W, Y0, Y1, m, W / 2, H / 2 - (int)(56 * u), c, PT_CENTER);
        } else if (s->irons) {
            prt_draw(out, W, Y0, Y1, &t->word[PT_M][PT_W_IRONS], W / 2, (int)(70 * u), amber, PT_CENTER);
        }
        /* the arrow to the next mark */
        if (s->target && !s->done) {
            float ax, ay, m = 26 * u;
            if (s->target_on) {
                ax = s->tx;
                ay = s->ty - 16 * u;
                if (ay < 84 * u) ay = 84 * u;
            } else {
                float cx = (float)W * 0.5f, cy = (float)H * 0.5f;
                float top_m = 50 * u;
                float kx = s->tdx != 0 ? ((s->tdx > 0 ? (float)W - m - 52 * u : m) - cx) / s->tdx : 1e9f;
                float ky = s->tdy != 0 ? ((s->tdy > 0 ? (float)H - m - 30 * u : top_m) - cy) / s->tdy : 1e9f;
                float k = kx < ky ? kx : ky;
                ax = cx + s->tdx * k;
                ay = cy + s->tdy * k;
                /* never over the broadsides */
                if (ay > (float)H - 70 * u && ax > L->fire_x[0] - L->fire_r - 30 * u) ax = L->fire_x[0] - L->fire_r - 30 * u;
                /* never over the chart */
                if (ax > L->map_x - L->map_r - 24 * u && ay < L->map_y + L->map_r + 18 * u) ay = L->map_y + L->map_r + 18 * u;
            }
            if (s->target_on) arrow(out, W, Y0, Y1, ax, ay, 0, 1, 6 * u, amber);
            else arrow(out, W, Y0, Y1, ax, ay, s->tdx, s->tdy, 7 * u, amber);
            snprintf(b, sizeof b, "%d", (int)(s->tdist + 0.5f));
            float lx = ax - s->tdx * 14 * u, ly = ay - s->tdy * 14 * u - (float)t->dig[PT_S][0].h * 0.5f;
            if (s->target_on) ly = ay - 12 * u - (float)t->dig[PT_S][0].h;
            int wm = prt_num(out, W, Y0, Y1, t, PT_S, b, (int)lx, (int)ly, white, PT_CENTER);
            prt_draw(out, W, Y0, Y1, &t->word[PT_S][PT_W_M], (int)lx + wm / 2 + (int)(2 * u), (int)ly, white, PT_LEFT);
        }
    }
    chart(L, s, out, Y0, Y1);
    /* the sails: how much canvas */
    {
        int x0 = L->sail_x0, x1 = L->sail_x1, y0 = L->sail_y0, y1 = L->sail_y1;
        rect(out, W, Y0, Y1, x0, y0, x1 - x0, y1 - y0, 0x0000, 11);
        int fy = y1 - (int)((float)(y1 - y0) * s->sail_now);
        rect(out, W, Y0, Y1, x0 + 2, fy, x1 - x0 - 4, y1 - fy, prr_565(0xF2E6C8), 18);
        int ky = y1 - (int)((float)(y1 - y0) * s->sail);
        rect(out, W, Y0, Y1, x0 - 3, ky - (int)(2 * u), x1 - x0 + 6, (int)(4 * u), white, 30);
        /* a sail over it */
        float cx = (float)(x0 + x1) * 0.5f, sy = (float)y0 - 14 * u;
        tri2(out, W, Y0, Y1, cx - 6 * u, sy - 6 * u, cx + 6 * u, sy - 6 * u, cx + 7 * u, sy + 6 * u, 0xFFFF, 22);
        tri2(out, W, Y0, Y1, cx - 6 * u, sy - 6 * u, cx + 7 * u, sy + 6 * u, cx - 7 * u, sy + 6 * u, 0xFFFF, 22);
        rect(out, W, Y0, Y1, (int)(cx - 0.6f * u), (int)(sy - 9 * u), (int)(1.4f * u + 0.5f), (int)(18 * u), prr_565(0xC89A5C), 30);
    }
    fire_button(L, s, out, Y0, Y1, 0);
    fire_button(L, s, out, Y0, Y1, 1);
    wheel(L, s, out, Y0, Y1);
    if (s->fps10 > 0) {
        snprintf(b, sizeof b, "%d.%d FPS %dX%d", s->fps10 / 10, s->fps10 % 10, s->res_w, s->res_h);
        prh_text(out, W, Y0, Y1, (W - prh_text_w(b, 1)) / 2, H - (int)(10 * u), 1, b, white);
    }
}
