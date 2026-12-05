/*
 * EXPLORADOR - the instruments (see rv_hud.h); the shapes are Corsario's
 */
#include "rv_hud.h"
#include "rv_mesh.h"
#include "rv_render.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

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
            for (int i = x0; i < x1; i++) o[i] = rvr_blend(o[i], c, a);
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
        float dy = (float)y + 0.5f - cy;
        for (int x = x0; x < x1; x++) {
            float dx = (float)x + 0.5f - cx;
            float d2 = dx * dx + dy * dy;
            if (d2 >= out2 || (r1 > 0 && d2 <= in2)) continue;
            if (d2 <= full_out && (r1 <= 0 || d2 >= full_in)) {
                o[x] = rvr_blend(o[x], c, a);
                continue;
            }
            float d = sqrtf(d2);
            float cov = 1.0f;
            if (d > r2) cov = 1.0f - (d - r2);
            else if (r1 > 0 && d < r1) cov = 1.0f - (r1 - d);
            if (cov <= 0) continue;
            if (cov > 1) cov = 1;
            o[x] = rvr_blend(o[x], c, (int)((float)a * cov));
        }
    }
}

static void tri2(uint16_t *out, int W, int Y0, int Y1, float ax, float ay, float bx, float by, float cx, float cy, uint16_t c,
                 int a)
{
    float xs[3] = { ax, bx, cx }, ys[3] = { ay, by, cy };
    rvm_fill(out, W, Y0, Y1, xs, ys, c, a, NULL);
}

/* --------------------------------------------------------------------------
 * Layout
 * -------------------------------------------------------------------------- */

void rvh_layout(rvh_layout_t *L, int W, int H)
{
    memset(L, 0, sizeof *L);
    L->W = W;
    L->H = H;
    float u = (float)H / 240.0f;
    L->u = u;
    L->btn_s = (int)(24 * u);
    L->btn_y = (int)(6 * u);
    L->btn_x[RH_BTN_PAUSE] = (int)(6 * u);
    L->btn_x[RH_BTN_PLANET] = W - (int)(6 * u) - L->btn_s;
    L->cross_r = 40 * u;
    L->stick_r = 30 * u;
    L->mv_x = 62 * u;
    L->mv_y = (float)H - 60 * u;
    L->aim_x = (float)W - 62 * u;
    L->aim_y = (float)H - 60 * u;
    L->radar_r = 28 * u;
    L->radar_x = (float)W - 6 * u - L->radar_r;
    L->radar_y = 36 * u + L->radar_r;
}

/* --------------------------------------------------------------------------
 * Pieces
 * -------------------------------------------------------------------------- */

/* A cross under a thumb: four arms, an arrow in each, the hub; while held
 * a knob where the thumb is and the arms it leans on lit */
static void cross(const rvh_layout_t *L, uint16_t *out, int Y0, int Y1, float cx, float cy, float vx, float vy, bool on,
                  uint16_t accent, bool fire)
{
    int W = L->W;
    float u = L->u, R = L->cross_r, aw = 13 * u;
    uint16_t base = 0x10A2, edge = 0xC618;
    /* the plate: a plus of two bars */
    rect(out, W, Y0, Y1, (int)(cx - R), (int)(cy - aw), (int)(2 * R), (int)(2 * aw), base, 15);
    rect(out, W, Y0, Y1, (int)(cx - aw), (int)(cy - R), (int)(2 * aw), (int)(R - aw), base, 15);
    rect(out, W, Y0, Y1, (int)(cx - aw), (int)(cy + aw), (int)(2 * aw), (int)(R - aw), base, 15);
    /* the edge, a pixel round the plus */
    int t = (int)(1.2f * u + 0.5f);
    if (t < 1) t = 1;
    rect(out, W, Y0, Y1, (int)(cx - R), (int)(cy - aw), (int)(R - aw), t, edge, 14);
    rect(out, W, Y0, Y1, (int)(cx + aw), (int)(cy - aw), (int)(R - aw), t, edge, 14);
    rect(out, W, Y0, Y1, (int)(cx - R), (int)(cy + aw) - t, (int)(R - aw), t, edge, 14);
    rect(out, W, Y0, Y1, (int)(cx + aw), (int)(cy + aw) - t, (int)(R - aw), t, edge, 14);
    rect(out, W, Y0, Y1, (int)(cx - aw), (int)(cy - R), t, (int)(R - aw), edge, 14);
    rect(out, W, Y0, Y1, (int)(cx + aw) - t, (int)(cy - R), t, (int)(R - aw), edge, 14);
    rect(out, W, Y0, Y1, (int)(cx - aw), (int)(cy + aw), t, (int)(R - aw), edge, 14);
    rect(out, W, Y0, Y1, (int)(cx + aw) - t, (int)(cy + aw), t, (int)(R - aw), edge, 14);
    rect(out, W, Y0, Y1, (int)(cx - R), (int)(cy - aw), t, (int)(2 * aw), edge, 14);
    rect(out, W, Y0, Y1, (int)(cx + R) - t, (int)(cy - aw), t, (int)(2 * aw), edge, 14);
    rect(out, W, Y0, Y1, (int)(cx - aw), (int)(cy - R), (int)(2 * aw), t, edge, 14);
    rect(out, W, Y0, Y1, (int)(cx - aw), (int)(cy + R) - t, (int)(2 * aw), t, edge, 14);
    /* the arrows, lit where the thumb leans */
    static const float DX[4] = { 0, 0, -1, 1 }, DY[4] = { -1, 1, 0, 0 };
    for (int k = 0; k < 4; k++) {
        float lean = DX[k] * vx - DY[k] * vy;
        bool lit = on && lean > 0.35f;
        float tx = cx + DX[k] * (R - 9 * u), ty = cy + DY[k] * (R - 9 * u);
        float s = 6.5f * u;
        float px = -DY[k], py = DX[k];
        tri2(out, W, Y0, Y1, tx + DX[k] * s, ty + DY[k] * s, tx - DX[k] * s * 0.4f + px * s, ty - DY[k] * s * 0.4f + py * s,
             tx - DX[k] * s * 0.4f - px * s, ty - DY[k] * s * 0.4f - py * s, lit ? accent : 0xFFFF, lit ? 32 : 22);
    }
    /* the hub */
    if (fire) {
        ring(out, W, Y0, Y1, cx, cy, 0, 8.5f * u, on ? accent : 0x18C3, on ? 26 : 16);
        ring(out, W, Y0, Y1, cx, cy, 5 * u, 6.5f * u, 0xFFFF, 24);
        rect(out, W, Y0, Y1, (int)(cx - 8 * u), (int)(cy - 0.6f * u), (int)(5 * u), (int)(1.3f * u) + 1, 0xFFFF, 24);
        rect(out, W, Y0, Y1, (int)(cx + 3 * u), (int)(cy - 0.6f * u), (int)(5 * u), (int)(1.3f * u) + 1, 0xFFFF, 24);
        rect(out, W, Y0, Y1, (int)(cx - 0.6f * u), (int)(cy - 8 * u), (int)(1.3f * u) + 1, (int)(5 * u), 0xFFFF, 24);
        rect(out, W, Y0, Y1, (int)(cx - 0.6f * u), (int)(cy + 3 * u), (int)(1.3f * u) + 1, (int)(5 * u), 0xFFFF, 24);
    } else {
        ring(out, W, Y0, Y1, cx, cy, 0, 7 * u, 0x18C3, 16);
        ring(out, W, Y0, Y1, cx, cy, 5.5f * u, 7 * u, 0xFFFF, 18);
    }
    if (on) {
        float kx = cx + vx * (R - 10 * u), ky = cy - vy * (R - 10 * u);
        ring(out, W, Y0, Y1, kx, ky, 0, 11 * u, accent, 14);
        ring(out, W, Y0, Y1, kx, ky, 8.5f * u, 11 * u, 0xFFFF, 28);
    }
}

/* The round stick under the left thumb (Planeo's): a ring where the thumb
 * landed, the knob where it is now; at rest a faint ring at home */
static void stick(const rvh_layout_t *L, const rvh_state_t *s, uint16_t *out, int Y0, int Y1, uint16_t accent)
{
    int W = L->W;
    float u = L->u, r = L->stick_r;
    /* held by the finger: where it landed (the keys drive it at home) */
    bool at = s->mv_on && s->mv_bx > 0;
    float bx = at ? s->mv_bx : L->mv_x, by = at ? s->mv_by : L->mv_y;
    if (by + r + 12 * u < (float)Y0 || by - r - 12 * u > (float)Y1) return;
    ring(out, W, Y0, Y1, bx, by, 0, r + 9 * u, 0x10A2, s->mv_on ? 14 : 10);
    ring(out, W, Y0, Y1, bx, by, r + 7.5f * u, r + 9 * u, 0xFFFF, s->mv_on ? 20 : 12);
    /* four small marks: ahead, back, the turns */
    static const float DX[4] = { 0, 0, -1, 1 }, DY[4] = { -1, 1, 0, 0 };
    for (int k = 0; k < 4; k++) {
        float tx = bx + DX[k] * (r + 3 * u), ty = by + DY[k] * (r + 3 * u), sz = 3.2f * u;
        float px = -DY[k], py = DX[k];
        tri2(out, W, Y0, Y1, tx + DX[k] * sz, ty + DY[k] * sz, tx + px * sz, ty + py * sz, tx - px * sz, ty - py * sz, 0xFFFF,
             s->mv_on ? 20 : 12);
    }
    float kx = bx + s->mv_x * r, ky = by - s->mv_y * r;
    ring(out, W, Y0, Y1, kx, ky, 0, 12 * u, s->mv_on ? accent : 0x2945, s->mv_on ? 18 : 12);
    ring(out, W, Y0, Y1, kx, ky, 10 * u, 12 * u, 0xFFFF, s->mv_on ? 28 : 16);
}

static void button(const rvh_layout_t *L, uint16_t *out, int Y0, int Y1, int b, bool pressed)
{
    int W = L->W, s = L->btn_s, x = L->btn_x[b], y = L->btn_y;
    float u = L->u;
    rect(out, W, Y0, Y1, x, y, s, s, pressed ? 0x4A69 : 0x10A2, pressed ? 26 : 18);
    float cx = (float)x + (float)s * 0.5f, cy = (float)y + (float)s * 0.5f, r = (float)s * 0.3f;
    int t = (int)(2.2f * u + 0.5f);
    if (b == RH_BTN_PAUSE) {
        rect(out, W, Y0, Y1, (int)(cx - r * 0.7f), (int)(cy - r), t, (int)(r * 2), 0xFFFF, 32);
        rect(out, W, Y0, Y1, (int)(cx + r * 0.7f) - t, (int)(cy - r), t, (int)(r * 2), 0xFFFF, 32);
    } else {
        /* a planet with its ring */
        ring(out, W, Y0, Y1, cx, cy, 0, r * 0.75f, 0xFFFF, 30);
        float ra = r * 1.35f;
        for (int k = -1; k <= 1; k += 2) {
            float x0 = cx - ra, x1 = cx + ra;
            (void)k;
            tri2(out, W, Y0, Y1, x0, cy + r * 0.25f, x1, cy - r * 0.35f, x1, cy - r * 0.1f, 0xFFFF, 26);
            tri2(out, W, Y0, Y1, x0, cy + r * 0.25f, x0, cy + r * 0.5f, x1, cy - r * 0.1f, 0xFFFF, 26);
            break;
        }
    }
}

static void radar(const rvh_layout_t *L, const rvh_state_t *s, uint16_t *out, int Y0, int Y1)
{
    int W = L->W;
    float u = L->u, R = L->radar_r, cx = L->radar_x, cy = L->radar_y;
    if (cy + R < (float)Y0 || cy - R > (float)Y1) return;
    ring(out, W, Y0, Y1, cx, cy, 0, R, 0x0862, 18);
    ring(out, W, Y0, Y1, cx, cy, R - 1.5f * u, R, 0x6E1F, 22);
    ring(out, W, Y0, Y1, cx, cy, R * 0.5f - 0.6f * u, R * 0.5f + 0.6f * u, 0x6E1F, 8);
    /* heading up: the world turned by the rover's yaw */
    float c = rvr_cos(s->yaw), sn = rvr_sin(s->yaw);
    float scale = R / 160.0f;
    for (int i = 0; i < s->ndot; i++) {
        float f = s->dot[i].dx * c + s->dot[i].dy * sn;          /* ahead */
        float rt = s->dot[i].dx * sn - s->dot[i].dy * c;         /* to the right */
        float x = rt * scale, y = -f * scale;
        float d = sqrtf(x * x + y * y);
        if (d > R - 3 * u) {
            x *= (R - 3 * u) / d;
            y *= (R - 3 * u) / d;
        }
        ring(out, W, Y0, Y1, cx + x, cy + y, 0, 2.2f * u, s->dot[i].col, 32);
    }
    /* the rover: an arrow up */
    tri2(out, W, Y0, Y1, cx, cy - 5 * u, cx - 3.5f * u, cy + 3.5f * u, cx + 3.5f * u, cy + 3.5f * u, 0xFFFF, 32);
}

static void reticle(const rvh_layout_t *L, uint16_t *out, int Y0, int Y1, float x, float y)
{
    int W = L->W;
    float u = L->u;
    uint16_t c = rvr_565(0x7CF4FF);
    ring(out, W, Y0, Y1, x, y, 6 * u, 7.3f * u, c, 26);
    int t = (int)(1.2f * u) + 1;
    rect(out, W, Y0, Y1, (int)(x - 11 * u), (int)(y) - t / 2, (int)(4 * u), t, c, 28);
    rect(out, W, Y0, Y1, (int)(x + 7 * u), (int)(y) - t / 2, (int)(4 * u), t, c, 28);
    rect(out, W, Y0, Y1, (int)(x) - t / 2, (int)(y - 11 * u), t, (int)(4 * u), c, 28);
    rect(out, W, Y0, Y1, (int)(x) - t / 2, (int)(y + 7 * u), t, (int)(4 * u), c, 28);
    ring(out, W, Y0, Y1, x, y, 0, 1.3f * u, c, 32);
}

/* --------------------------------------------------------------------------
 * The whole
 * -------------------------------------------------------------------------- */

void rvh_draw(const rvh_layout_t *L, const rvh_state_t *s, const rvt_set_t *t, uint16_t *out, int Y0, int Y1)
{
    int W = L->W, H = L->H;
    float u = L->u;
    char b[24];
    if (s->reticle) reticle(L, out, Y0, Y1, s->ret_x, s->ret_y);
    /* the top left: pause, the armour, the speed */
    for (int k = 0; k < RH_BTNS; k++) button(L, out, Y0, Y1, k, (s->pressed >> k) & 1);
    {
        int x = L->btn_x[RH_BTN_PAUSE] + L->btn_s + (int)(6 * u), y = (int)(7 * u);
        if (t && t->ok) rvt_draw(out, W, Y0, Y1, &t->word[RT_S][RT_W_ARMOR], x, y - (int)(2 * u), 0xDEFB, RT_LEFT);
        int by = y + (int)(13 * u), bw = (int)(84 * u), bh = (int)(5 * u);
        rect(out, W, Y0, Y1, x, by, bw, bh, 0x0841, 22);
        float a = s->armor < 0 ? 0 : s->armor > 1 ? 1 : s->armor;
        uint16_t ac = a > 0.5f ? rvr_565(0x5CE05A) : a > 0.25f ? rvr_565(0xF0C030) : rvr_565(0xF04A3A);
        rect(out, W, Y0, Y1, x + 1, by + 1, (int)((float)(bw - 2) * a), bh - 2, ac, 32);
        /* the guns' heat under it */
        int hy = by + bh + (int)(3 * u);
        rect(out, W, Y0, Y1, x, hy, bw, (int)(3 * u), 0x0841, 18);
        rect(out, W, Y0, Y1, x + 1, hy, (int)((float)(bw - 2) * s->heat), (int)(3 * u), rvr_blend(rvr_565(0x6CF0FF), rvr_565(0xFF5A2A), (int)(s->heat * 32.0f)), 30);
        if (t && t->ok) {
            snprintf(b, sizeof b, "%d", (int)(s->kmh + 0.5f));
            int nx = x + rvt_num(out, W, Y0, Y1, t, RT_M, b, x, hy + (int)(5 * u), 0xFFFF, RT_LEFT);
            rvt_draw(out, W, Y0, Y1, &t->word[RT_S][RT_W_KMH], nx + (int)(3 * u), hy + (int)(8 * u), 0xC618, RT_LEFT);
        }
    }
    /* the mission, small, in the middle at the top: its name and the count */
    if (t && t->ok) {
        int cx = W / 2, y = (int)(4 * u);
        rvt_draw(out, W, Y0, Y1, &t->word[RT_S][RT_W_HUNT], cx, y, rvr_565(0xFFC860), RT_CENTER);
        int y3 = y + t->word[RT_S][RT_W_HUNT].h;
        snprintf(b, sizeof b, "%d/%d", s->kills, s->total);
        int nw = rvt_num_w(t, RT_S, b);
        int ww = t->word[RT_S][RT_W_ALIENS].w;
        int x0 = cx - (nw + (int)(3 * u) + ww) / 2;
        rvt_num(out, W, Y0, Y1, t, RT_S, b, x0, y3, rvr_565(0x8CFF6A), RT_LEFT);
        rvt_draw(out, W, Y0, Y1, &t->word[RT_S][RT_W_ALIENS], x0 + nw + (int)(3 * u), y3, 0xDEFB, RT_LEFT);
    }
    radar(L, s, out, Y0, Y1);
    /* the planet's name as it is entered */
    if (t && t->ok && s->banner_t < 3.5f && s->planet >= 0) {
        const rvt_mask_t *m = &t->word[RT_L][s->planet];
        int a = s->banner_t < 2.5f ? 32 : (int)((3.5f - s->banner_t) * 32.0f);
        (void)a;
        int y = H / 2 - (int)(62 * u);
        rvt_draw(out, W, Y0, Y1, m, W / 2, y, 0xFFFF, RT_CENTER);
        rvt_draw(out, W, Y0, Y1, &t->word[RT_M][RT_W_HUNT_GOAL], W / 2, y + m->h + (int)(2 * u), rvr_565(0xFFC860),
                 RT_CENTER);
    }
    if (s->touch_ui) {
        stick(L, s, out, Y0, Y1, rvr_565(0x6CE8FF));
        cross(L, out, Y0, Y1, L->aim_x, L->aim_y, s->aim_x, s->aim_y, s->aim_on, rvr_565(0xFF6A3A), true);
        /* what each one does, only the first seconds (the pause says it again) */
        if (t && t->ok && s->hint_a > 0.02f) {
            uint16_t hc = rvr_blend(0x8410, 0xFFFF, (int)(s->hint_a * 32.0f));
            rvt_draw(out, W, Y0, Y1, &t->word[RT_S][RT_W_MOVE], (int)L->mv_x, (int)(L->mv_y - L->stick_r - 24 * u), hc,
                     RT_CENTER);
            /* kept inside the frame's right edge */
            const rvt_mask_t *m = &t->word[RT_S][RT_W_AIM];
            int x = (int)L->aim_x;
            if (x + m->w / 2 > W - (int)(4 * u)) x = W - (int)(4 * u) - m->w / 2;
            rvt_draw(out, W, Y0, Y1, m, x, (int)(L->aim_y - L->cross_r - 16 * u), hc, RT_CENTER);
        }
    }
    if (s->fps10 > 0 && t && t->ok) {
        snprintf(b, sizeof b, "%d.%d", s->fps10 / 10, s->fps10 % 10);
        rvt_num(out, W, Y0, Y1, t, RT_S, b, (int)(L->radar_x), (int)(L->radar_y + L->radar_r + 3 * u), 0xFFFF, RT_CENTER);
    }
}
