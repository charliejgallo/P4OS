/*
 * KARTS - the instruments (see kt_hud.h); the shapes are Explorador's
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "kt_hud.h"
#include "kt_render.h"
#include "kt_theme.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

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
            for (int i = x0; i < x1; i++) o[i] = ktr_blend(o[i], c, a);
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
                    for (; x < wb; x++) o[x] = ktr_blend(o[x], c, a);
                x--;
                continue;
            }
            float dx = (float)x + 0.5f - cx;
            float d2 = dx * dx + dy2;
            if (d2 >= out2 || (r1 > 0 && d2 <= in2)) continue;
            if (d2 <= full_out && (r1 <= 0 || d2 >= full_in)) {
                o[x] = ktr_blend(o[x], c, a);
                continue;
            }
            float d = sqrtf(d2);
            float cov = 1.0f;
            if (d > r2) cov = 1.0f - (d - r2);
            else if (r1 > 0 && d < r1) cov = 1.0f - (r1 - d);
            if (cov <= 0) continue;
            if (cov > 1) cov = 1;
            o[x] = ktr_blend(o[x], c, (int)((float)a * cov));
        }
    }
}

static void tri2(uint16_t *out, int W, int Y0, int Y1, float ax, float ay, float bx, float by, float cx, float cy, uint16_t c,
                 int a)
{
    float xs[3] = { ax, bx, cx }, ys[3] = { ay, by, cy };
    ktr_fill(out, W, Y0, Y1, xs, ys, c, a);
}

/* --------------------------------------------------------------------------
 * Layout
 * -------------------------------------------------------------------------- */
void kth_layout(kth_layout_t *L, int W, int H, bool half)
{
    memset(L, 0, sizeof *L);
    L->W = W;
    L->H = H;
    L->half = half;
    float u = (float)H / 360.0f;
    L->u = u;
    L->sr = 44 * u;
    L->sx = 84 * u;
    L->sy = (float)H - 82 * u;
    L->br[KH_BTN_SLIDE] = 44 * u;
    L->bx[KH_BTN_SLIDE] = (float)W - 62 * u;
    L->by[KH_BTN_SLIDE] = (float)H - 64 * u;
    L->br[KH_BTN_THROW] = 32 * u;
    L->bx[KH_BTN_THROW] = (float)W - 50 * u;
    L->by[KH_BTN_THROW] = (float)H - 158 * u;
    L->br[KH_BTN_BRAKE] = 29 * u;
    L->bx[KH_BTN_BRAKE] = (float)W - 152 * u;
    L->by[KH_BTN_BRAKE] = (float)H - 44 * u;
    L->br[KH_BTN_PAUSE] = 17 * u;
    L->bx[KH_BTN_PAUSE] = (float)W - 26 * u;
    L->by[KH_BTN_PAUSE] = 26 * u;
    if (!half) return;
    /* in a row along the bottom */
    L->sr = 38 * u;
    L->sx = 66 * u;
    L->sy = (float)H - 50 * u;
    L->br[KH_BTN_SLIDE] = 37 * u;
    L->bx[KH_BTN_SLIDE] = (float)W - 50 * u;
    L->by[KH_BTN_SLIDE] = (float)H - 48 * u;
    L->br[KH_BTN_THROW] = 28 * u;
    L->bx[KH_BTN_THROW] = (float)W - 124 * u;
    L->by[KH_BTN_THROW] = (float)H - 38 * u;
    L->br[KH_BTN_BRAKE] = 24 * u;
    L->bx[KH_BTN_BRAKE] = (float)W - 184 * u;
    L->by[KH_BTN_BRAKE] = (float)H - 34 * u;
}

/* --------------------------------------------------------------------------
 * The map
 * -------------------------------------------------------------------------- */
static float s_mx[KH_MAP], s_my[KH_MAP];
static float s_ox, s_oy, s_k;

void kth_map_make(void)
{
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    for (int i = 0; i < kt_trk.n; i++) {
        const kt_tp_t *p = &kt_trk.p[i];
        if (p->x < x0) x0 = p->x;
        if (p->x > x1) x1 = p->x;
        if (p->y < y0) y0 = p->y;
        if (p->y > y1) y1 = p->y;
    }
    float w = x1 - x0 > y1 - y0 ? x1 - x0 : y1 - y0;
    s_k = 1 / w;
    s_ox = (x0 + x1 - w) * 0.5f;
    s_oy = (y0 + y1 - w) * 0.5f;
    for (int i = 0; i < KH_MAP; i++) {
        const kt_tp_t *p = &kt_trk.p[i * kt_trk.n / KH_MAP];
        s_mx[i] = (p->x - s_ox) * s_k;
        s_my[i] = 1 - (p->y - s_oy) * s_k;
    }
}

static void map(const kth_layout_t *L, const kth_state_t *s, uint16_t *out, int Y0, int Y1, float x, float y, float size)
{
    int W = L->W, b = L->u > 0.8f ? 4 : 3;
    if (y + size + 4 < (float)Y0 || y - 4 > (float)Y1) return;
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < KH_MAP; i++) {
            int px = (int)(x + s_mx[i] * size), py = (int)(y + s_my[i] * size), q = pass ? b - 2 : b;
            rect(out, W, Y0, Y1, px - q / 2, py - q / 2, q, q, pass ? 0xFFFF : 0x18E5, pass ? 30 : 22);
        }
    if (s->ghost) ring(out, W, Y0, Y1, x + s->mx[KG_KARTS] * size, y + s->my[KG_KARTS] * size, 2.4f * L->u, 4.2f * L->u + 0.6f, ktr_565(0x9CF4FF), 32);
    for (int i = s->karts - 1; i >= 0; i--) {
        float px = x + s->mx[i] * size, py = y + s->my[i] * size;
        ring(out, W, Y0, Y1, px, py, 0, 5.0f * L->u + 0.8f, 0x0842, 30);
        ring(out, W, Y0, Y1, px, py, 0, 3.6f * L->u + 0.6f, s->col[i], 32);
    }
}

/* --------------------------------------------------------------------------
 * The state
 * -------------------------------------------------------------------------- */
void kth_state(kth_state_t *s, const kg_t *g, int W, int H)
{
    s->views = g->players;
    s->karts = g->karts;
    s->ghost = false;
    if (g->play && g->state != KG_COUNT) {
        int i = (int)(g->clock * 10);
        if (i < g->play->n) {
            s->ghost = true;
            s->mx[KG_KARTS] = ((float)g->play->p[i][0] * 0.01f - s_ox) * s_k;
            s->my[KG_KARTS] = 1 - ((float)g->play->p[i][1] * 0.01f - s_oy) * s_k;
        }
    }
    for (int i = 0; i < g->karts; i++) {
        s->mx[i] = (g->k[i].x - s_ox) * s_k;
        s->my[i] = 1 - (g->k[i].y - s_oy) * s_k;
        s->col[i] = ktr_565(kc_color[g->k[i].who]);
    }
    for (int i = 0; i < g->players; i++) {
        kth_view_t *v = &s->v[i];
        const kg_kart_t *k = &g->k[i];
        v->x0 = 0;
        v->w = W;
        v->h = H / g->players;
        v->y0 = i * v->h;
        v->place = k->place;
        v->lap = k->lap < 1 ? 1 : k->lap;
        v->laps = g->laps;
        v->karts = g->karts;
        v->trial = g->trial;
        v->best = g->best;
        v->item = k->item;
        v->drawing = k->item && k->item_t < KG_DRAW;
        if (v->drawing) v->item = 1 + ((int)(k->item_t * 14) + k->item) % (KI_COUNT - 1);
        v->box = k->box;
        v->time = k->done ? k->t_end : g->state == KG_COUNT ? 0 : g->clock;
        v->heat = k->heat;
        v->sliding = k->slide != 0;
        v->board = !k->human;
        v->me = s->col[i];
        v->count = g->state == KG_COUNT ? 3 - (int)g->t : 0;
        if (v->count < 0) v->count = 0;
        v->word = -1;
        v->word_t = 0;
        float lap_t = g->clock - k->t_lap;
        if (k->done) v->word = g->trial && (g->best <= 0 || k->t_end < g->best) ? KTT_W_RECORD : KTT_W_END, v->word_t = g->clock - k->t_end;
        else if (g->state == KG_RACE && g->t < 1.1f) v->word = KTT_W_GO, v->word_t = g->t;
        else if (k->sunk > 0.05f) v->word = kt_th->dry ? KTT_W_PIT : KTT_W_WATER, v->word_t = k->sunk;
        else if (k->tangle > 0) v->word = k->why == KI_HAIR ? KTT_W_YUCK : KTT_W_TIED, v->word_t = (k->why == KI_HAIR ? 1.0f : 1.5f) - k->tangle;
        else if (k->saved < 1.1f) v->word = KTT_W_SAVED, v->word_t = k->saved;
        else if (k->lap == g->laps && lap_t < 2.0f && g->laps > 1) v->word = KTT_W_LAST, v->word_t = lap_t;
    }
}

/* --------------------------------------------------------------------------
 * The pieces
 * -------------------------------------------------------------------------- */
static void clock_txt(char *b, size_t n, float t)
{
    unsigned c = (unsigned)(t * 100);
    snprintf(b, n, "%u:%02u.%02u", (c / 6000) % 100, (c / 100) % 60, c % 100);
}

static void yarn(uint16_t *out, int W, int Y0, int Y1, float x, float y, float r)
{
    if (y + r + 2 < (float)Y0 || y - r - 2 > (float)Y1) return;
    ring(out, W, Y0, Y1, x, y, 0, r, ktr_565(0xFF5E9C), 32);
    ring(out, W, Y0, Y1, x - r * 0.25f, y - r * 0.3f, 0, r * 0.45f, ktr_565(0xFF92BC), 26);
    for (int i = -1; i <= 1; i++) {
        float o = (float)i * r * 0.42f, h = r * 0.80f;
        tri2(out, W, Y0, Y1, x + o - h * 0.6f, y + h * 0.55f, x + o + h * 0.6f, y - h * 0.55f, x + o + h * 0.6f, y - h * 0.55f + r * 0.16f, ktr_565(0xC22F6C), i ? 20 : 28);
        tri2(out, W, Y0, Y1, x + o - h * 0.6f, y + h * 0.55f, x + o + h * 0.6f, y - h * 0.55f + r * 0.16f, x + o - h * 0.6f, y + h * 0.55f + r * 0.16f, ktr_565(0xC22F6C), i ? 20 : 28);
    }
}

static void quad2(uint16_t *out, int W, int Y0, int Y1, const float q[8], uint32_t rgb, int a)
{
    uint16_t c = ktr_565(rgb);
    tri2(out, W, Y0, Y1, q[0], q[1], q[2], q[3], q[4], q[5], c, a);
    tri2(out, W, Y0, Y1, q[0], q[1], q[4], q[5], q[6], q[7], c, a);
}

/* what is in hand, in a circle of radius r */
static void item(uint16_t *out, int W, int Y0, int Y1, int kind, float x, float y, float r)
{
    if (y + r + 2 < (float)Y0 || y - r - 2 > (float)Y1) return;
    switch (kind) {
    case KI_YARN: yarn(out, W, Y0, Y1, x, y, r); break;
    case KI_TUNA:
        /* the tin, a little from above, with its fish */
        ring(out, W, Y0, Y1, x, y + r * 0.42f, 0, r * 0.52f, ktr_565(0xC23A28), 32);
        rect(out, W, Y0, Y1, (int)(x - r * 0.92f), (int)(y - r * 0.38f), (int)(r * 1.84f), (int)(r * 1.0f), ktr_565(0xF0503A), 32);
        rect(out, W, Y0, Y1, (int)(x - r * 0.98f), (int)(y - r * 0.52f), (int)(r * 1.96f), (int)(r * 0.22f) + 1, ktr_565(0xDDE6EE), 32);
        rect(out, W, Y0, Y1, (int)(x - r * 0.98f), (int)(y + r * 0.58f), (int)(r * 1.96f), (int)(r * 0.22f) + 1, ktr_565(0xA8B6C4), 32);
        ring(out, W, Y0, Y1, x + r * 0.12f, y + r * 0.13f, 0, r * 0.28f, 0xFFFF, 32);
        tri2(out, W, Y0, Y1, x - r * 0.10f, y + r * 0.13f, x - r * 0.56f, y - r * 0.18f, x - r * 0.56f, y + r * 0.44f, 0xFFFF, 32);
        ring(out, W, Y0, Y1, x + r * 0.22f, y + r * 0.06f, 0, r * 0.07f, 0x1086, 32);
        break;
    case KI_HAIR:
        for (int i = 0; i < 9; i++) {
            float a = (float)i * 0.6981317f, c = ktr_cos(a), n = ktr_sin(a);
            tri2(out, W, Y0, Y1, x + (c * 0.5f - n * 0.2f) * r, y + (n * 0.5f + c * 0.2f) * r, x + (c * 0.5f + n * 0.2f) * r, y + (n * 0.5f - c * 0.2f) * r, x + (c * 1.05f - n * 0.3f) * r, y + (n * 1.05f + c * 0.3f) * r, ktr_565(0x6E6876), 32);
        }
        ring(out, W, Y0, Y1, x, y, 0, r * 0.72f, ktr_565(0x4E4856), 32);
        ring(out, W, Y0, Y1, x - r * 0.2f, y - r * 0.22f, r * 0.20f, r * 0.30f, ktr_565(0x8E8898), 26);
        break;
    case KI_BOX: {
        /* open above, with a cat's ears coming out */
        for (int m = -1; m <= 1; m += 2) tri2(out, W, Y0, Y1, x + (float)m * r * 0.10f, y - r * 0.2f, x + (float)m * r * 0.60f, y - r * 0.2f, x + (float)m * r * 0.50f, y - r * 0.98f, ktr_565(0x3A3640), 32);
        const float f0[8] = { x - r * 0.72f, y - r * 0.30f, x - r * 1.05f, y - r * 0.02f, x - r * 0.75f, y + r * 0.10f, x - r * 0.6f, y - r * 0.2f }, f1[8] = { x + r * 0.72f, y - r * 0.30f, x + r * 1.05f, y - r * 0.02f, x + r * 0.75f, y + r * 0.10f, x + r * 0.6f, y - r * 0.2f };
        rect(out, W, Y0, Y1, (int)(x - r * 0.74f), (int)(y - r * 0.32f), (int)(r * 1.48f), (int)(r * 1.12f), ktr_565(0xC89A62), 32);
        rect(out, W, Y0, Y1, (int)(x - r * 0.12f), (int)(y - r * 0.32f), (int)(r * 0.24f), (int)(r * 1.12f), ktr_565(0xE6C48E), 32);
        quad2(out, W, Y0, Y1, f0, 0xE0B87E, 32);
        quad2(out, W, Y0, Y1, f1, 0xE0B87E, 32);
        break;
    }
    default: break;
    }
}

static void view(const kth_layout_t *L, const kth_state_t *s, const ktt_set_t *t, const kth_view_t *v, uint16_t *out, int Y0, int Y1)
{
    static const uint32_t PC[4] = { 0xFFD23A, 0xE8EEF6, 0xF0A060, 0xB8C0D4 };
    int W = L->W;
    float u = L->u, x = (float)v->x0, y = (float)v->y0;
    bool half = s->views > 1;
    char b[24];
    /* the place, large, over the lap; against the clock there is none */
    int dh = t->dig[KTT_L][0].h, sh = t->dig[KTT_S][0].h;
    /* whether the band has rows from a to b: writing a number out costs more
     * than drawing it */
#define ROWS(A, B) ((A) - 2 < Y1 && (B) + 2 > Y0)
    if (!v->trial && !ROWS((int)y, (int)(y + 6 * u) + dh)) {
        /* not in this band */
    } else if (!v->trial) {
        snprintf(b, sizeof b, "%d", v->place);
        int pw = ktt_num(out, W, Y0, Y1, t, KTT_L, b, (int)(x + 16 * u), (int)(y + 4 * u), ktr_565(PC[(v->place - 1) & 3]), KTT_LEFT);
        snprintf(b, sizeof b, "/%d", v->karts);
        ktt_num(out, W, Y0, Y1, t, KTT_S, b, (int)(x + 18 * u) + pw, (int)(y + 2 * u) + dh - sh - (int)(4 * u), 0xDEFB, KTT_LEFT);
    } else {
        int bw = ktt_draw(out, W, Y0, Y1, &t->word[KTT_S][KTT_W_BEST], (int)(x + 16 * u), (int)(y + 10 * u), 0xDEFB, KTT_LEFT);
        if (v->best > 0) clock_txt(b, sizeof b, v->best);
        else snprintf(b, sizeof b, "-:--.--");
        ktt_num(out, W, Y0, Y1, t, KTT_S, b, (int)(x + 22 * u) + bw, (int)(y + 10 * u), v->best > 0 && v->time > v->best ? ktr_565(0xFF9A80) : ktr_565(0x9CF4FF), KTT_LEFT);
        dh = sh + (int)(12 * u);
    }
    int ly = (int)(y + 2 * u) + dh;
    if (ROWS(ly, ly + sh)) {
        int lw = ktt_draw(out, W, Y0, Y1, &t->word[KTT_S][KTT_W_LAP], (int)(x + 16 * u), ly, 0xFFFF, KTT_LEFT);
        snprintf(b, sizeof b, "%d/%d", v->lap, v->laps);
        ktt_num(out, W, Y0, Y1, t, KTT_S, b, (int)(x + 22 * u) + lw, ly, 0xFFFF, KTT_LEFT);
    }
    /* the time, in the middle of the top; what is in hand beside it */
    float cx = x + (float)v->w * 0.5f;
    if (ROWS((int)(y + 8 * u), (int)(y + 8 * u) + sh)) {
        clock_txt(b, sizeof b, v->time);
        ktt_num(out, W, Y0, Y1, t, KTT_S, b, (int)cx, (int)(y + 8 * u), 0xFFFF, KTT_CENTER);
    }
    float ir = 17 * u, ix = cx - 74 * u, iy = y + 24 * u;
    if (!v->trial) {
        ring(out, W, Y0, Y1, ix, iy, 0, ir + 3 * u, 0x1086, 18);
        ring(out, W, Y0, Y1, ix, iy, ir + 1.4f * u, ir + 3.4f * u, v->item && !v->drawing ? ktr_565(0xFFD23A) : 0xBDF7, v->item ? 32 : 16);
        if (v->item) item(out, W, Y0, Y1, v->item, ix, iy, ir - 3 * u);
        /* the box one is in, and how long it lasts */
        if (v->box > 0) {
            float bx = cx + 74 * u;
            item(out, W, Y0, Y1, KI_BOX, bx, iy - 2 * u, ir - 4 * u);
            rect(out, W, Y0, Y1, (int)(bx - 17 * u), (int)(iy + 15 * u), (int)(34 * u), (int)(4 * u), 0x1086, 24);
            rect(out, W, Y0, Y1, (int)(bx - 17 * u), (int)(iy + 15 * u), (int)(34 * u * v->box / 8), (int)(4 * u), ktr_565(0xFFD23A), 32);
        }
    }
    /* the tyres: three stretches, each worth a longer push */
    if (v->sliding) {
        static const float E[4] = { 0, 0.55f, 1.35f, 2.3f };
        static const uint32_t C[3] = { 0xFFB347, 0xFF5A24, 0xC4F8FF };
        int bw = (int)(40 * u), bh = (int)(9 * u), gx = (int)(3 * u);
        int bx = (int)cx - (3 * bw + 2 * gx) / 2, by = (int)(y + (float)v->h - (half ? 18 : 26) * u);
        for (int i = 0; i < 3; i++) {
            float k = kt_clamp((v->heat - E[i]) / (E[i + 1] - E[i]), 0, 1);
            int xx = bx + i * (bw + gx);
            rect(out, W, Y0, Y1, xx - 2, by - 2, bw + 4, bh + 4, 0x0842, 22);
            rect(out, W, Y0, Y1, xx, by, (int)((float)bw * k), bh, ktr_565(C[i]), k >= 1 ? 32 : 22);
        }
    }
    float ms = (half ? 66 : 84) * u;
    map(L, s, out, Y0, Y1, half ? x + (float)v->w - ms - 72 * u : x + 20 * u, y + (half ? 12 : 100) * u, ms);
    /* the count: a lamp that shrinks each second */
    float my = y + (float)v->h * 0.36f;
    if (v->count) {
        snprintf(b, sizeof b, "%d", v->count);
        ring(out, W, Y0, Y1, cx, my, 0, 36 * u, ktr_565(0xFF7A3C), 26);
        ring(out, W, Y0, Y1, cx, my, 33 * u, 37 * u, 0xFFFF, 32);
        ktt_num(out, W, Y0, Y1, t, KTT_L, b, (int)cx, (int)my - dh / 2, 0xFFFF, KTT_CENTER);
    } else if (v->word >= 0) {
        int sz = v->word == KTT_W_GO ? KTT_L : KTT_M;
        float pop = v->word_t < 0.18f ? (0.18f - v->word_t) * 90 * u : 0;
        ktt_draw(out, W, Y0, Y1, &t->word[sz][v->word], (int)cx, (int)(my - pop) - t->word[sz][v->word].h / 2,
                 v->word == KTT_W_TIED ? ktr_565(0xFF9CC4) : v->word == KTT_W_WATER || v->word == KTT_W_RECORD ? ktr_565(0x8CF0FF) : v->word == KTT_W_YUCK ? ktr_565(0xC8E07A) : ktr_565(0xFFE27A), KTT_CENTER);
    }
    if (v->board && half && !v->count && v->word < 0) ktt_draw(out, W, Y0, Y1, &t->word[KTT_S][KTT_W_BOARD], (int)cx, (int)(y + 34 * u), 0xDEFB, KTT_CENTER);
#undef ROWS
}

static void controls(const kth_layout_t *L, const kth_state_t *s, const ktt_set_t *t, uint16_t *out, int Y0, int Y1)
{
    int W = L->W;
    float u = L->u;
    /* the stick: only the way to the sides counts */
    float bx = s->st_on ? s->st_bx : L->sx, by = s->st_on ? s->st_by : L->sy, r = L->sr;
    int a = s->st_on ? 18 : 12;
    ring(out, W, Y0, Y1, bx, by, 0, r, 0x1086, a);
    ring(out, W, Y0, Y1, bx, by, r - 2 * u, r, 0xFFFF, a + 4);
    for (int k = -1; k <= 1; k += 2) {
        float x = bx + (float)k * r * 0.78f;
        tri2(out, W, Y0, Y1, x + (float)k * 7 * u, by, x, by - 7 * u, x, by + 7 * u, 0xFFFF, a + 6);
    }
    ring(out, W, Y0, Y1, bx + s->st_x * r * 0.72f, by, 0, 17 * u, 0xFFFF, s->st_on ? 26 : 16);
    static const uint32_t C[KH_BTNS] = { 0xFF7A3C, 0xFF5E9C, 0x5C6A88, 0x1C2236 };
    for (int i = 0; i < KH_BTNS; i++) {
        float x = L->bx[i], y = L->by[i], q = L->br[i];
        bool on = (s->held >> i) & 1;
        if (y + q + 2 < (float)Y0 || y - q - 2 > (float)Y1 || (i == KH_BTN_THROW && s->v[0].trial)) continue;
        ring(out, W, Y0, Y1, x, y, 0, q, ktr_565(C[i]), on ? 28 : 15);
        ring(out, W, Y0, Y1, x, y, q - 2 * u, q, 0xFFFF, on ? 32 : 20);
        if (i == KH_BTN_THROW) {
            /* what it would use; a hand's worth of nothing if there is none */
            const kth_view_t *v = &s->v[s->views - 1];
            if (v->item) item(out, W, Y0, Y1, v->item, x, y, q * 0.56f);
            else ring(out, W, Y0, Y1, x, y, 0, q * 0.16f, 0xFFFF, 14);
        } else if (i == KH_BTN_SLIDE) {
            /* two marks of tyres, turning */
            for (int m = -1; m <= 1; m += 2)
                for (int k = 0; k < 3; k++) {
                    float k0 = (float)k / 3, k1 = k0 + 0.26f, x0 = x + (float)m * q * 0.24f;
                    float xa = x0 + (k0 * k0 - 0.4f) * q * 0.5f, xb = x0 + (k1 * k1 - 0.4f) * q * 0.5f;
                    float ya = y + (0.5f - k0) * q, yb = y + (0.5f - k1) * q, h = q * 0.09f;
                    tri2(out, W, Y0, Y1, xa - h, ya, xa + h, ya, xb + h, yb, 0xFFFF, 30);
                    tri2(out, W, Y0, Y1, xa - h, ya, xb + h, yb, xb - h, yb, 0xFFFF, 30);
                }
        } else if (i == KH_BTN_BRAKE) {
            float h = q * 0.34f;
            tri2(out, W, Y0, Y1, x - h, y - h * 0.6f, x + h, y - h * 0.6f, x, y + h * 0.8f, 0xFFFF, 30);
        } else {
            rect(out, W, Y0, Y1, (int)(x - q * 0.36f), (int)(y - q * 0.4f), (int)(q * 0.26f), (int)(q * 0.8f), 0xFFFF, 32);
            rect(out, W, Y0, Y1, (int)(x + q * 0.12f), (int)(y - q * 0.4f), (int)(q * 0.26f), (int)(q * 0.8f), 0xFFFF, 32);
        }
    }
    if (s->hint > 0 && !L->half) {      /* in half the height they would cover the lap */
        static const int WD[3] = { KTT_W_SLIDE, KTT_W_THROW, KTT_W_BRAKE };
        for (int i = 0; i < 3; i++) {
            if (i == KH_BTN_THROW && s->v[0].trial) continue;
            const ktt_mask_t *m = &t->word[KTT_S][WD[i]];
            float x = L->bx[i], y = L->by[i] - L->br[i] - 2 * u - (float)m->h;
            if (x + (float)m->w / 2 > (float)W - 4) x = (float)W - 4 - (float)m->w / 2;
            ktt_draw(out, W, Y0, Y1, m, (int)x, (int)y, 0xFFFF, KTT_CENTER);
        }
        ktt_draw(out, W, Y0, Y1, &t->word[KTT_S][KTT_W_STEER], (int)L->sx, (int)(L->sy - L->sr - 2 * u) - t->word[KTT_S][KTT_W_STEER].h, 0xFFFF, KTT_CENTER);
    }
}

void kth_draw(const kth_layout_t *L, const kth_state_t *s, const ktt_set_t *t, int vi, uint16_t *out, int y0, int y1)
{
    if (!t->ok) return;
    view(L, s, t, &s->v[vi], out, y0, y1);
    /* the two views' seam */
    if (s->views > 1 && vi == 1) rect(out, L->W, y0, y1, 0, s->v[1].y0, L->W, L->u > 0.8f ? 3 : 2, 0x0842, 32);
    if (s->touch) controls(L, s, t, out, y0, y1);
    if (s->fps10 > 0 && y0 < (int)(8 * L->u) + t->dig[KTT_S][0].h + 2) {
        char b[16];
        snprintf(b, sizeof b, "%d.%d", s->fps10 / 10, s->fps10 % 10);
        ktt_num(out, L->W, y0, y1, t, KTT_S, b, (int)(L->W - 50 * L->u), (int)(8 * L->u), 0xFFE0, KTT_RIGHT);
    }
}
