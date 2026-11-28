/*
 * PAREJAS - the themes (see mt_art.h)
 *
 * Every picture is described in units of the card's art square: (0, 0) is
 * its centre and it spans -0.5..0.5 both ways, so the same description
 * serves the 4 x 3 board's big cards and the 6 x 6 board's small ones. The
 * flags are invented (colours and layouts no country uses as such), the
 * faces are the game's own, and the animals and the food are flat shapes in
 * the manner of a children's card game.
 */
#include "mt_art.h"
#include "aos_i18n.h"

#include <math.h>
#include <string.h>

#ifndef N_
#define N_(s) s
#endif

/* ---- the drawing context: a card's art square ---- */

static struct {
    mt_cv_t *c;
    float    cx, cy, s;
} A;

#define X(v) (A.cx + (v) * A.s)
#define Y(v) (A.cy + (v) * A.s)
#define S(v) ((v) * A.s)

static void col(uint32_t c)  { mt_col(A.c, c); mt_opa(A.c, 1); }
static void opa(float o)     { mt_opa(A.c, o); }
static void gradv(uint32_t top, uint32_t bot, float y0, float y1) { mt_grad(A.c, top, bot, Y(y0), Y(y1)); mt_opa(A.c, 1); }
static void circ(float x, float y, float r) { mt_circle(A.c, X(x), Y(y), S(r)); }
static void ring(float x, float y, float r, float w) { mt_ring(A.c, X(x), Y(y), S(r), S(w)); }
static void ell(float x, float y, float rx, float ry, float rot) { mt_ellipse(A.c, X(x), Y(y), S(rx), S(ry), rot); }
static void rr(float x, float y, float w, float h, float r, float rot) { mt_rrect(A.c, X(x), Y(y), S(w), S(h), S(r), rot); }
static void ln(float x1, float y1, float x2, float y2, float w) { mt_line(A.c, X(x1), Y(y1), X(x2), Y(y2), S(w)); }
static void arc(float x, float y, float r, float w, float a0, float a1) { mt_arc(A.c, X(x), Y(y), S(r), S(w), a0, a1); }
static void tri(float x1, float y1, float x2, float y2, float x3, float y3) { mt_tri(A.c, X(x1), Y(y1), X(x2), Y(y2), X(x3), Y(y3)); }
static void star(float x, float y, float ro, float ri, int n, float rot) { mt_star(A.c, X(x), Y(y), S(ro), S(ri), n, rot); }
static void heart(float x, float y, float size) { mt_heart(A.c, X(x), Y(y), S(size)); }

static void poly(const float *xy, int n)
{
    float p[2 * 24];
    if (n > 24) n = 24;
    for (int i = 0; i < n; i++) {
        p[2 * i] = X(xy[2 * i]);
        p[2 * i + 1] = Y(xy[2 * i + 1]);
    }
    mt_poly(A.c, p, n);
}

/* A shiny black eye */
static void eye(float x, float y, float r)
{
    col(0x2B2118);
    circ(x, y, r);
    col(0xFFFFFF);
    circ(x - r * 0.32f, y - r * 0.34f, r * 0.36f);
}

static void eyes(float sep, float y, float r)
{
    eye(-sep, y, r);
    eye(sep, y, r);
}

static void blush(float sep, float y, float r)
{
    col(0xFF7A8A);
    opa(0.45f);
    ell(-sep, y, r, r * 0.62f, 0);
    ell(sep, y, r, r * 0.62f, 0);
    opa(1);
}

static void whiskers(float y, float x0, float x1, uint32_t c)
{
    col(c);
    for (int i = -1; i <= 1; i += 2) {
        float s = (float)i;
        ln(s * x0, y, s * x1, y - 0.04f, 0.012f);
        ln(s * x0, y + 0.03f, s * x1, y + 0.05f, 0.012f);
    }
}

/* -------------------------------------------------------------------------- */
/* Animals                                                                     */

static void an_cat(void)
{
    uint32_t fur = 0xF2A541, dark = 0xC9772A;
    col(fur);
    tri(-0.34f, -0.04f, -0.30f, -0.42f, -0.06f, -0.26f);
    tri(0.34f, -0.04f, 0.30f, -0.42f, 0.06f, -0.26f);
    col(0xF7B7B0);
    tri(-0.29f, -0.12f, -0.27f, -0.34f, -0.13f, -0.24f);
    tri(0.29f, -0.12f, 0.27f, -0.34f, 0.13f, -0.24f);
    col(fur);
    ell(0, 0.04f, 0.36f, 0.31f, 0);
    col(dark);
    ln(0, -0.24f, 0, -0.15f, 0.035f);
    ln(-0.08f, -0.23f, -0.06f, -0.16f, 0.03f);
    ln(0.08f, -0.23f, 0.06f, -0.16f, 0.03f);
    col(0xFFF1DC);
    ell(0, 0.14f, 0.15f, 0.1f, 0);
    eyes(0.13f, -0.02f, 0.05f);
    col(0xE86A7A);
    tri(-0.04f, 0.07f, 0.04f, 0.07f, 0, 0.115f);
    col(0x5A3A22);
    arc(-0.035f, 0.13f, 0.035f, 0.014f, 20, 160);
    arc(0.035f, 0.13f, 0.035f, 0.014f, 20, 160);
    whiskers(0.1f, 0.16f, 0.38f, 0x6B4A2E);
}

static void an_dog(void)
{
    uint32_t fur = 0xD29B66, ear = 0x7B4B2A;
    col(ear);
    ell(-0.3f, -0.02f, 0.11f, 0.23f, 18);
    ell(0.3f, -0.02f, 0.11f, 0.23f, -18);
    col(fur);
    ell(0, 0.02f, 0.29f, 0.33f, 0);
    col(0xA8703F);
    ell(0.12f, -0.07f, 0.09f, 0.08f, 0);
    col(0xF5E2C6);
    ell(0, 0.15f, 0.17f, 0.13f, 0);
    eyes(0.12f, -0.07f, 0.045f);
    col(0x2B2118);
    ell(0, 0.08f, 0.07f, 0.05f, 0);
    col(0x5A3A22);
    arc(-0.04f, 0.15f, 0.04f, 0.014f, 10, 150);
    arc(0.04f, 0.15f, 0.04f, 0.014f, 30, 170);
    col(0xF07C8E);
    rr(0, 0.24f, 0.07f, 0.09f, 0.035f, 0);
}

static void an_rabbit(void)
{
    uint32_t fur = 0xE8E4EE;
    col(0xC9C2D4);
    ell(-0.12f, -0.27f, 0.08f, 0.21f, -8);
    ell(0.12f, -0.27f, 0.08f, 0.21f, 8);
    col(fur);
    ell(-0.12f, -0.27f, 0.065f, 0.195f, -8);
    ell(0.12f, -0.27f, 0.065f, 0.195f, 8);
    col(0xF6B8C6);
    ell(-0.12f, -0.26f, 0.032f, 0.14f, -8);
    ell(0.12f, -0.26f, 0.032f, 0.14f, 8);
    col(0xC9C2D4);
    circ(0, 0.12f, 0.285f);
    col(fur);
    circ(0, 0.12f, 0.27f);
    eyes(0.11f, 0.07f, 0.045f);
    blush(0.17f, 0.17f, 0.05f);
    col(0xF08AA0);
    ell(0, 0.15f, 0.035f, 0.025f, 0);
    col(0xFFFFFF);
    rr(-0.017f, 0.23f, 0.03f, 0.05f, 0.008f, 0);
    rr(0.017f, 0.23f, 0.03f, 0.05f, 0.008f, 0);
    col(0x8A8496);
    ln(0, 0.17f, 0, 0.2f, 0.01f);
}

static void an_bear(void)
{
    uint32_t fur = 0x9C6B43, light = 0xDDB083;
    col(fur);
    circ(-0.25f, -0.24f, 0.1f);
    circ(0.25f, -0.24f, 0.1f);
    col(light);
    circ(-0.25f, -0.24f, 0.055f);
    circ(0.25f, -0.24f, 0.055f);
    col(fur);
    circ(0, 0.03f, 0.33f);
    col(light);
    ell(0, 0.13f, 0.14f, 0.11f, 0);
    eyes(0.12f, -0.04f, 0.045f);
    col(0x3A2416);
    ell(0, 0.08f, 0.06f, 0.045f, 0);
    ln(0, 0.1f, 0, 0.15f, 0.014f);
    arc(-0.03f, 0.15f, 0.03f, 0.014f, 20, 160);
    arc(0.03f, 0.15f, 0.03f, 0.014f, 20, 160);
}

static void an_panda(void)
{
    col(0x1F1F24);
    circ(-0.25f, -0.25f, 0.1f);
    circ(0.25f, -0.25f, 0.1f);
    col(0xBDBDC4);
    ell(0, 0.02f, 0.35f, 0.32f, 0);
    col(0xFCFCFC);
    ell(0, 0.02f, 0.34f, 0.31f, 0);
    col(0x1F1F24);
    ell(-0.12f, -0.02f, 0.09f, 0.065f, 35);
    ell(0.12f, -0.02f, 0.09f, 0.065f, -35);
    col(0xFFFFFF);
    circ(-0.115f, -0.03f, 0.03f);
    circ(0.115f, -0.03f, 0.03f);
    col(0x1F1F24);
    circ(-0.11f, -0.025f, 0.017f);
    circ(0.11f, -0.025f, 0.017f);
    ell(0, 0.09f, 0.05f, 0.035f, 0);
    arc(-0.03f, 0.14f, 0.03f, 0.013f, 20, 160);
    arc(0.03f, 0.14f, 0.03f, 0.013f, 20, 160);
    blush(0.2f, 0.11f, 0.05f);
}

static void an_pig(void)
{
    uint32_t skin = 0xF7A8B8, dark = 0xE98299;
    col(dark);
    tri(-0.31f, -0.1f, -0.29f, -0.38f, -0.1f, -0.25f);
    tri(0.31f, -0.1f, 0.29f, -0.38f, 0.1f, -0.25f);
    col(skin);
    circ(0, 0.04f, 0.33f);
    eyes(0.13f, -0.06f, 0.04f);
    col(dark);
    ell(0, 0.1f, 0.14f, 0.1f, 0);
    col(0xB85A72);
    ell(-0.045f, 0.1f, 0.025f, 0.04f, 0);
    ell(0.045f, 0.1f, 0.025f, 0.04f, 0);
    blush(0.21f, 0.08f, 0.05f);
    col(0xB85A72);
    arc(0, 0.17f, 0.05f, 0.014f, 30, 150);
}

static void an_frog(void)
{
    uint32_t skin = 0x6CC24A, dark = 0x3E8A2C;
    col(skin);
    circ(-0.17f, -0.14f, 0.13f);
    circ(0.17f, -0.14f, 0.13f);
    ell(0, 0.08f, 0.38f, 0.26f, 0);
    col(0xFFFFFF);
    circ(-0.17f, -0.15f, 0.09f);
    circ(0.17f, -0.15f, 0.09f);
    eye(-0.16f, -0.14f, 0.05f);
    eye(0.16f, -0.14f, 0.05f);
    col(dark);
    arc(0, 0.02f, 0.23f, 0.025f, 25, 155);
    col(0xA6E08C);
    opa(0.7f);
    ell(0, 0.24f, 0.18f, 0.06f, 0);
    blush(0.25f, 0.14f, 0.05f);
}

static void an_lion(void)
{
    col(0xC7701F);
    star(0, 0.02f, 0.46f, 0.36f, 14, 0);
    col(0xD9822B);
    circ(0, 0.02f, 0.37f);
    col(0xF4C25B);
    circ(-0.19f, -0.17f, 0.07f);
    circ(0.19f, -0.17f, 0.07f);
    circ(0, 0.03f, 0.27f);
    col(0xD9822B);
    circ(-0.19f, -0.17f, 0.035f);
    circ(0.19f, -0.17f, 0.035f);
    eyes(0.1f, -0.03f, 0.04f);
    col(0xFBE6B0);
    circ(-0.05f, 0.11f, 0.07f);
    circ(0.05f, 0.11f, 0.07f);
    col(0x6B3B1F);
    tri(-0.045f, 0.04f, 0.045f, 0.04f, 0, 0.09f);
    ln(0, 0.09f, 0, 0.13f, 0.012f);
}

static void an_mouse(void)
{
    uint32_t fur = 0xA9A9B6;
    col(fur);
    circ(-0.25f, -0.19f, 0.17f);
    circ(0.25f, -0.19f, 0.17f);
    col(0xF4B7C5);
    circ(-0.25f, -0.19f, 0.11f);
    circ(0.25f, -0.19f, 0.11f);
    col(fur);
    ell(0, 0.08f, 0.25f, 0.24f, 0);
    eyes(0.1f, 0.03f, 0.04f);
    col(0xF08AA0);
    circ(0, 0.14f, 0.035f);
    blush(0.16f, 0.13f, 0.04f);
    whiskers(0.14f, 0.07f, 0.34f, 0x5B5B66);
}

static void an_owl(void)
{
    uint32_t body = 0x8B5E3C, light = 0xD9B88E;
    col(body);
    tri(-0.32f, -0.08f, -0.3f, -0.4f, -0.12f, -0.24f);
    tri(0.32f, -0.08f, 0.3f, -0.4f, 0.12f, -0.24f);
    ell(0, 0.04f, 0.33f, 0.36f, 0);
    col(light);
    circ(-0.13f, -0.06f, 0.14f);
    circ(0.13f, -0.06f, 0.14f);
    ell(0, 0.22f, 0.18f, 0.13f, 0);
    col(0xFFC83D);
    circ(-0.13f, -0.06f, 0.09f);
    circ(0.13f, -0.06f, 0.09f);
    eye(-0.13f, -0.06f, 0.05f);
    eye(0.13f, -0.06f, 0.05f);
    col(0xF08A24);
    tri(-0.045f, 0.05f, 0.045f, 0.05f, 0, 0.13f);
    col(body);
    for (int i = -1; i <= 1; i++) {
        arc((float)i * 0.07f, 0.2f, 0.035f, 0.014f, 20, 160);
    }
    arc(-0.035f, 0.26f, 0.035f, 0.014f, 20, 160);
    arc(0.035f, 0.26f, 0.035f, 0.014f, 20, 160);
}

static void an_chick(void)
{
    uint32_t body = 0xFFD93B, dark = 0xF2B517;
    col(dark);
    ell(-0.07f, -0.27f, 0.035f, 0.08f, -25);
    ell(0.0f, -0.29f, 0.035f, 0.085f, 0);
    ell(0.07f, -0.27f, 0.035f, 0.08f, 25);
    col(body);
    circ(0, 0.05f, 0.32f);
    col(dark);
    ell(-0.3f, 0.12f, 0.07f, 0.12f, 25);
    ell(0.3f, 0.12f, 0.07f, 0.12f, -25);
    eyes(0.11f, -0.01f, 0.045f);
    col(0xF27D1E);
    tri(-0.06f, 0.07f, 0.06f, 0.07f, 0, 0.03f);
    col(0xE0601A);
    tri(-0.05f, 0.075f, 0.05f, 0.075f, 0, 0.12f);
    blush(0.19f, 0.09f, 0.05f);
}

static void an_penguin(void)
{
    col(0x23262E);
    ell(0, 0.02f, 0.34f, 0.35f, 0);
    col(0xFCFCFC);
    circ(-0.1f, 0.0f, 0.15f);
    circ(0.1f, 0.0f, 0.15f);
    ell(0, 0.13f, 0.21f, 0.15f, 0);
    eyes(0.1f, -0.02f, 0.045f);
    col(0xF59E1B);
    ell(0, 0.08f, 0.07f, 0.04f, 0);
    col(0xE27A0E);
    ell(0, 0.1f, 0.05f, 0.02f, 0);
    blush(0.19f, 0.1f, 0.045f);
}

static void an_fox(void)
{
    uint32_t fur = 0xEE7A2B;
    col(fur);
    tri(-0.36f, -0.06f, -0.3f, -0.42f, -0.08f, -0.22f);
    tri(0.36f, -0.06f, 0.3f, -0.42f, 0.08f, -0.22f);
    col(0x4A2A1A);
    tri(-0.3f, -0.12f, -0.27f, -0.34f, -0.14f, -0.22f);
    tri(0.3f, -0.12f, 0.27f, -0.34f, 0.14f, -0.22f);
    col(fur);
    ell(0, -0.04f, 0.34f, 0.25f, 0);
    tri(-0.32f, 0.0f, 0.32f, 0.0f, 0, 0.3f);
    col(0xFFF3E4);
    tri(-0.34f, 0.02f, -0.02f, 0.06f, 0, 0.29f);
    tri(0.34f, 0.02f, 0.02f, 0.06f, 0, 0.29f);
    col(0x2B2118);
    ell(-0.13f, -0.05f, 0.05f, 0.035f, 15);
    ell(0.13f, -0.05f, 0.05f, 0.035f, -15);
    col(0xFFFFFF);
    circ(-0.145f, -0.06f, 0.014f);
    circ(0.115f, -0.06f, 0.014f);
    col(0x2B2118);
    circ(0, 0.26f, 0.045f);
}

static void an_cow(void)
{
    col(0xE8D7A8);
    ell(-0.22f, -0.3f, 0.04f, 0.09f, -30);
    ell(0.22f, -0.3f, 0.04f, 0.09f, 30);
    col(0x3A3A3A);
    ell(-0.35f, -0.12f, 0.11f, 0.055f, 15);
    ell(0.35f, -0.12f, 0.11f, 0.055f, -15);
    col(0xC4C4C4);
    ell(0, 0.0f, 0.3f, 0.33f, 0);
    col(0xFCFCFA);
    ell(0, 0.0f, 0.29f, 0.32f, 0);
    col(0x3A3A3A);
    ell(-0.14f, -0.18f, 0.1f, 0.08f, 20);
    ell(0.17f, -0.03f, 0.07f, 0.06f, -10);
    col(0xF4B6C2);
    ell(0, 0.17f, 0.2f, 0.13f, 0);
    col(0xC77A8A);
    ell(-0.07f, 0.17f, 0.025f, 0.035f, 0);
    ell(0.07f, 0.17f, 0.025f, 0.035f, 0);
    eyes(0.11f, -0.04f, 0.04f);
}

static void an_koala(void)
{
    uint32_t fur = 0x9DA3AE;
    col(fur);
    circ(-0.29f, -0.15f, 0.17f);
    circ(0.29f, -0.15f, 0.17f);
    col(0xEDEDF1);
    circ(-0.29f, -0.15f, 0.11f);
    circ(0.29f, -0.15f, 0.11f);
    col(fur);
    ell(0, 0.05f, 0.31f, 0.29f, 0);
    eyes(0.15f, -0.01f, 0.04f);
    col(0x3A3A46);
    ell(0, 0.08f, 0.075f, 0.11f, 0);
    col(0x6A6A78);
    opa(0.6f);
    ell(-0.02f, 0.04f, 0.02f, 0.035f, 0);
    blush(0.2f, 0.12f, 0.045f);
}

static void an_tiger(void)
{
    uint32_t fur = 0xF59A23, black = 0x2A1E16;
    col(fur);
    circ(-0.25f, -0.24f, 0.09f);
    circ(0.25f, -0.24f, 0.09f);
    col(0xFFF1DC);
    circ(-0.25f, -0.24f, 0.05f);
    circ(0.25f, -0.24f, 0.05f);
    col(fur);
    ell(0, 0.03f, 0.35f, 0.32f, 0);
    col(black);
    ln(0, -0.27f, 0, -0.17f, 0.04f);
    ln(-0.09f, -0.26f, -0.07f, -0.19f, 0.03f);
    ln(0.09f, -0.26f, 0.07f, -0.19f, 0.03f);
    ln(-0.35f, -0.02f, -0.24f, 0.0f, 0.035f);
    ln(-0.34f, 0.09f, -0.24f, 0.07f, 0.035f);
    ln(0.35f, -0.02f, 0.24f, 0.0f, 0.035f);
    ln(0.34f, 0.09f, 0.24f, 0.07f, 0.035f);
    col(0xFFF1DC);
    circ(-0.06f, 0.13f, 0.08f);
    circ(0.06f, 0.13f, 0.08f);
    eyes(0.12f, -0.04f, 0.045f);
    col(0xD85A6A);
    tri(-0.045f, 0.06f, 0.045f, 0.06f, 0, 0.1f);
    whiskers(0.13f, 0.12f, 0.3f, black);
}

static void an_monkey(void)
{
    uint32_t fur = 0x8A5A3B, face = 0xF1CDA4;
    col(fur);
    circ(-0.33f, 0.0f, 0.11f);
    circ(0.33f, 0.0f, 0.11f);
    col(face);
    circ(-0.33f, 0.0f, 0.065f);
    circ(0.33f, 0.0f, 0.065f);
    col(fur);
    circ(0, 0.02f, 0.31f);
    col(face);
    circ(-0.09f, -0.05f, 0.12f);
    circ(0.09f, -0.05f, 0.12f);
    ell(0, 0.11f, 0.21f, 0.15f, 0);
    eyes(0.09f, -0.05f, 0.04f);
    col(0x5A3A22);
    circ(-0.025f, 0.06f, 0.015f);
    circ(0.025f, 0.06f, 0.015f);
    arc(0, 0.1f, 0.09f, 0.016f, 30, 150);
}

static void an_sheep(void)
{
    uint32_t wool = 0xF6F4EE, edge = 0xC8C4BA;
    static const float W[][3] = {
        { -0.24f, -0.2f, 0.12f }, { 0, -0.28f, 0.13f }, { 0.24f, -0.2f, 0.12f },
        { -0.3f, 0.02f, 0.12f }, { 0.3f, 0.02f, 0.12f }, { -0.22f, 0.22f, 0.12f },
        { 0.22f, 0.22f, 0.12f }, { 0, 0.28f, 0.12f }, { 0, 0, 0.27f },
    };
    col(edge);
    for (int i = 0; i < 9; i++) circ(W[i][0], W[i][1], W[i][2] + 0.012f);
    col(wool);
    for (int i = 0; i < 9; i++) circ(W[i][0], W[i][1], W[i][2]);
    col(0x3D3838);
    ell(-0.2f, -0.03f, 0.09f, 0.04f, 20);
    ell(0.2f, -0.03f, 0.09f, 0.04f, -20);
    ell(0, 0.06f, 0.16f, 0.2f, 0);
    col(wool);
    circ(-0.06f, -0.13f, 0.06f);
    circ(0.06f, -0.13f, 0.06f);
    col(0xFFFFFF);
    circ(-0.065f, 0.02f, 0.04f);
    circ(0.065f, 0.02f, 0.04f);
    eye(-0.06f, 0.025f, 0.022f);
    eye(0.06f, 0.025f, 0.022f);
    col(0xF4A9B8);
    ell(0, 0.15f, 0.04f, 0.025f, 0);
}

static void (*const ANIMALS[MT_SYMS])(void) = {
    an_cat, an_dog, an_rabbit, an_bear, an_panda, an_pig, an_frog, an_lion, an_mouse,
    an_owl, an_chick, an_penguin, an_fox, an_cow, an_koala, an_tiger, an_monkey, an_sheep,
};

/* -------------------------------------------------------------------------- */
/* Invented flags                                                              */

enum { F_H3, F_V3, F_H2, F_V2, F_DIAG, F_NORDIC, F_CROSS, F_SALTIRE, F_HOIST, F_CHEVRON,
       F_BORDER, F_PLAIN, F_H5, F_WAVE, F_DIAGBAND, F_QUART, F_TRIC };
enum { E_NONE, E_STAR, E_CIRCLE, E_SUN, E_MOON, E_DIAMOND, E_STARS3, E_RING, E_HEART, E_TREE };

typedef struct {
    uint8_t  pat, emb;
    uint8_t  epos;          /* 0 centre, 1 the hoist (left), 2 top left */
    uint32_t c[3];
    uint32_t ec;
} flag_t;

static const flag_t FLAGS[MT_SYMS] = {
    { F_H3,      E_SUN,     0, { 0x1B998B, 0xF4F1DE, 0xE76F51 }, 0xF4A261 },
    { F_V3,      E_STAR,    0, { 0x6A4C93, 0xFFCA3A, 0x6A4C93 }, 0x6A4C93 },
    { F_DIAG,    E_CIRCLE,  0, { 0x118AB2, 0xEF476F, 0 },        0xFFFFFF },
    { F_NORDIC,  E_NONE,    0, { 0xFF9F1C, 0x2EC4B6, 0xFFFFFF }, 0 },
    { F_SALTIRE, E_DIAMOND, 0, { 0xF4A261, 0x264653, 0 },        0xE9C46A },
    { F_HOIST,   E_STAR,    1, { 0x8AC926, 0xFFFFFF, 0x1982C4 }, 0xFFFFFF },
    { F_CHEVRON, E_NONE,    0, { 0xF15BB5, 0xFEE440, 0x00BBF9 }, 0 },
    { F_BORDER,  E_HEART,   0, { 0x00BBF9, 0xF15BB5, 0 },        0xFFFFFF },
    { F_PLAIN,   E_MOON,    0, { 0x9B5DE5, 0, 0 },               0xFEE440 },
    { F_H5,      E_STARS3,  0, { 0x06D6A0, 0x073B4C, 0x073B4C }, 0xFFD166 },
    { F_CROSS,   E_NONE,    0, { 0x264653, 0xE9C46A, 0 },        0 },
    { F_V2,      E_RING,    0, { 0xFB8500, 0x023047, 0 },        0xFFB703 },
    { F_WAVE,    E_SUN,     2, { 0x48CAE4, 0x03045E, 0 },        0xFFD60A },
    { F_TRIC,    E_TREE,    0, { 0x588157, 0xDAD7CD, 0x588157 }, 0x3A5A40 },
    { F_DIAGBAND, E_STAR,   2, { 0x8338EC, 0xFFBE0B, 0 },        0xFFFFFF },
    { F_QUART,   E_CIRCLE,  0, { 0x7209B7, 0xF72585, 0 },        0xFFFFFF },
    { F_H2,      E_DIAMOND, 0, { 0xFFFFFF, 0x2A9D8F, 0 },        0xE76F51 },
    { F_H3,      E_HEART,   0, { 0xFB6F92, 0xFFE5EC, 0xFB6F92 }, 0x5E548E },
};

static void flag_emblem(const flag_t *f, float fx, float fy, float fw, float fh)
{
    float ex = fx, ey = fy, r = fh * 0.24f;
    if (f->epos == 1) {
        ex = fx - fw * 0.5f + fh * 0.22f;
    } else if (f->epos == 2) {
        ex = fx - fw * 0.5f + fw * 0.2f;
        ey = fy - fh * 0.5f + fh * 0.25f;
        r = fh * 0.17f;
    }
    col(f->ec);
    switch (f->emb) {
    case E_STAR:
        star(ex, ey, r, r * 0.42f, 5, 0);
        break;
    case E_CIRCLE:
        circ(ex, ey, r * 0.9f);
        break;
    case E_SUN:
        for (int i = 0; i < 12; i++) {
            float a = (float)i * 0.5235988f;
            ln(ex + cosf(a) * r * 0.75f, ey + sinf(a) * r * 0.75f,
               ex + cosf(a) * r * 1.15f, ey + sinf(a) * r * 1.15f, r * 0.16f);
        }
        circ(ex, ey, r * 0.6f);
        break;
    case E_MOON:
        circ(ex, ey, r);
        col(f->c[0]);
        circ(ex + r * 0.42f, ey - r * 0.12f, r * 0.86f);
        col(f->ec);
        star(ex + r * 0.75f, ey, r * 0.3f, r * 0.13f, 5, 10);
        break;
    case E_DIAMOND: {
        float p[8] = { ex, ey - r, ex + r * 0.7f, ey, ex, ey + r, ex - r * 0.7f, ey };
        poly(p, 4);
        break;
    }
    case E_STARS3:
        for (int i = -1; i <= 1; i++) {
            star(ex + (float)i * r * 0.95f, ey + (i == 0 ? -r * 0.25f : r * 0.15f),
                 r * 0.45f, r * 0.19f, 5, 0);
        }
        break;
    case E_RING:
        ring(ex, ey, r * 0.75f, r * 0.28f);
        circ(ex, ey, r * 0.22f);
        break;
    case E_HEART:
        heart(ex, ey, r * 1.9f);
        break;
    case E_TREE:
        tri(ex - r * 0.8f, ey + r * 0.2f, ex + r * 0.8f, ey + r * 0.2f, ex, ey - r * 0.6f);
        tri(ex - r * 0.65f, ey - r * 0.2f, ex + r * 0.65f, ey - r * 0.2f, ex, ey - r * 1.0f);
        rr(ex, ey + r * 0.45f, r * 0.24f, r * 0.5f, 0, 0);
        break;
    default:
        break;
    }
}

static void art_flag(int i)
{
    const flag_t *f = &FLAGS[i];
    float fw = 0.86f, fh = 0.58f, fx = 0, fy = 0;
    float l = fx - fw / 2, t = fy - fh / 2, r = fx + fw / 2, b = fy + fh / 2;

    /* the pole and its shadow */
    col(0x9A8F80);
    opa(0.35f);
    rr(0.015f, 0.025f, fw, fh, 0.02f, 0);

    mt_clip(A.c, (int)floorf(X(l)), (int)floorf(Y(t)), (int)ceilf(X(r)), (int)ceilf(Y(b)));
    const uint32_t *c = f->c;
    switch (f->pat) {
    case F_H3:
        for (int k = 0; k < 3; k++) { col(c[k]); rr(0, t + fh * (k + 0.5f) / 3, fw, fh / 3 + 0.01f, 0, 0); }
        break;
    case F_TRIC:
        col(c[0]); rr(0, 0, fw, fh, 0, 0);
        col(c[1]); rr(0, 0, fw * 0.5f, fh, 0, 0);
        break;
    case F_V3:
        for (int k = 0; k < 3; k++) { col(c[k]); rr(l + fw * (k + 0.5f) / 3, 0, fw / 3 + 0.01f, fh, 0, 0); }
        break;
    case F_H2:
        col(c[0]); rr(0, t + fh / 4, fw, fh / 2 + 0.01f, 0, 0);
        col(c[1]); rr(0, b - fh / 4, fw, fh / 2, 0, 0);
        break;
    case F_V2:
        col(c[0]); rr(l + fw / 4, 0, fw / 2 + 0.01f, fh, 0, 0);
        col(c[1]); rr(r - fw / 4, 0, fw / 2, fh, 0, 0);
        break;
    case F_DIAG:
        col(c[0]); rr(0, 0, fw, fh, 0, 0);
        col(c[1]); tri(r, t, r, b, l, b);
        break;
    case F_NORDIC:
        col(c[0]); rr(0, 0, fw, fh, 0, 0);
        col(c[2]); rr(0, 0, fw, fh * 0.24f, 0, 0); rr(l + fw * 0.34f, 0, fh * 0.24f, fh, 0, 0);
        col(c[1]); rr(0, 0, fw, fh * 0.13f, 0, 0); rr(l + fw * 0.34f, 0, fh * 0.13f, fh, 0, 0);
        break;
    case F_CROSS:
        col(c[0]); rr(0, 0, fw, fh, 0, 0);
        col(c[1]); rr(0, 0, fw, fh * 0.2f, 0, 0); rr(0, 0, fh * 0.2f, fh, 0, 0);
        break;
    case F_SALTIRE:
        col(c[0]); rr(0, 0, fw, fh, 0, 0);
        col(c[1]); ln(l, t, r, b, fh * 0.16f); ln(l, b, r, t, fh * 0.16f);
        break;
    case F_HOIST:
        col(c[0]); rr(0, t + fh / 4, fw, fh / 2 + 0.01f, 0, 0);
        col(c[1]); rr(0, b - fh / 4, fw, fh / 2, 0, 0);
        col(c[2]); tri(l, t, l, b, l + fw * 0.42f, 0);
        break;
    case F_CHEVRON:
        col(c[0]); rr(0, 0, fw, fh, 0, 0);
        col(c[1]); { float p[12] = { l, t, l + fw * 0.15f, t, l + fw * 0.55f, 0, l + fw * 0.15f, b, l, b, l + fw * 0.4f, 0 };
                     poly(p, 6); }
        col(c[2]); tri(l, t + fh * 0.18f, l, b - fh * 0.18f, l + fw * 0.26f, 0);
        break;
    case F_BORDER:
        col(c[1]); rr(0, 0, fw, fh, 0, 0);
        col(c[0]); rr(0, 0, fw - fh * 0.2f, fh * 0.8f, 0, 0);
        break;
    case F_PLAIN:
        col(c[0]); rr(0, 0, fw, fh, 0, 0);
        break;
    case F_H5:
        for (int k = 0; k < 5; k++) { col(c[k & 1]); rr(0, t + fh * (k + 0.5f) / 5, fw, fh / 5 + 0.01f, 0, 0); }
        col(c[2]); circ(0, 0, fh * 0.36f);
        break;
    case F_WAVE: {
        col(c[1]); rr(0, 0, fw, fh, 0, 0);
        col(c[0]);
        float p[2 * 24];
        for (int k = 0; k < 11; k++) {
            float x = l + fw * (float)k / 10.0f;
            p[2 * k] = x;
            p[2 * k + 1] = 0.05f + sinf((float)k * 0.63f) * 0.05f;
        }
        p[22] = r; p[23] = t; p[24] = l; p[25] = t;
        poly(p, 13);
        break;
    }
    case F_DIAGBAND:
        col(c[0]); rr(0, 0, fw, fh, 0, 0);
        col(c[1]); ln(l - 0.05f, b + 0.05f, r + 0.05f, t - 0.05f, fh * 0.28f);
        break;
    case F_QUART:
        col(c[0]); rr(0, 0, fw, fh, 0, 0);
        col(c[1]); rr(l + fw / 4, t + fh / 4, fw / 2, fh / 2, 0, 0); rr(r - fw / 4, b - fh / 4, fw / 2, fh / 2, 0, 0);
        break;
    default:
        break;
    }
    flag_emblem(f, fx, fy, fw, fh);

    /* the cloth: two soft folds of light and one of shade */
    mt_col(A.c, 0xFFFFFF);
    opa(0.16f);
    ell(l + fw * 0.3f, 0, fw * 0.09f, fh * 0.7f, 0);
    ell(l + fw * 0.75f, 0, fw * 0.07f, fh * 0.7f, 0);
    mt_col(A.c, 0x000000);
    opa(0.08f);
    ell(l + fw * 0.53f, 0, fw * 0.09f, fh * 0.7f, 0);
    mt_clip_off(A.c);
    col(0x000000);
    opa(0.18f);
    mt_rrect_line(A.c, X(0), Y(0), S(fw), S(fh), 1, 1.2f);
}

/* -------------------------------------------------------------------------- */
/* Food                                                                        */

static void leaf(float x, float y, float len, float rot)
{
    col(0x4CAF50);
    ell(x, y, len, len * 0.45f, rot);
    col(0x2E7D32);
    opa(0.6f);
    ell(x, y, len * 0.85f, len * 0.06f, rot);
}

static void shine(float x, float y, float rx, float ry, float rot)
{
    col(0xFFFFFF);
    opa(0.55f);
    ell(x, y, rx, ry, rot);
}

static void fd_apple(void)
{
    col(0x7A4A2A);
    ln(0, -0.22f, 0.04f, -0.36f, 0.035f);
    leaf(0.13f, -0.3f, 0.1f, -30);
    gradv(0xF2464B, 0xB81D2A, -0.25f, 0.35f);
    circ(-0.13f, 0.04f, 0.27f);
    circ(0.13f, 0.04f, 0.27f);
    shine(-0.17f, -0.06f, 0.05f, 0.09f, 25);
}

static void fd_pear(void)
{
    col(0x7A4A2A);
    ln(0, -0.24f, -0.03f, -0.37f, 0.03f);
    leaf(0.1f, -0.3f, 0.09f, -20);
    gradv(0xC8E05A, 0x8DB33A, -0.25f, 0.4f);
    circ(0, -0.12f, 0.15f);
    circ(0, 0.15f, 0.25f);
    rr(0, 0.0f, 0.3f, 0.25f, 0.1f, 0);
    shine(-0.11f, 0.08f, 0.04f, 0.08f, 20);
}

static void fd_cherries(void)
{
    col(0x4E7D2E);
    arc(0.08f, 0.0f, 0.34f, 0.025f, 205, 262);
    arc(-0.25f, -0.06f, 0.36f, 0.025f, 280, 330);
    leaf(0.1f, -0.33f, 0.1f, -10);
    gradv(0xE5262F, 0x9E1020, 0.0f, 0.4f);
    circ(-0.16f, 0.2f, 0.15f);
    circ(0.14f, 0.16f, 0.15f);
    shine(-0.2f, 0.15f, 0.03f, 0.05f, 25);
    shine(0.1f, 0.11f, 0.03f, 0.05f, 25);
}

static void fd_banana(void)
{
    col(0xE8B923);
    arc(0.2f, -0.2f, 0.42f, 0.17f, 95, 185);
    col(0xFFE25A);
    arc(0.2f, -0.22f, 0.4f, 0.1f, 98, 182);
    col(0x6B4A1E);
    rr(-0.22f, -0.3f, 0.05f, 0.09f, 0.015f, 15);
    circ(0.165f, 0.22f, 0.025f);
}

/* only the part of the canvas under (or over) a line: a slice, a bun */
static void clip_below(float y) { mt_clip(A.c, 0, (int)Y(y), A.c->w, A.c->h); }
static void clip_above(float y) { mt_clip(A.c, 0, 0, A.c->w, (int)Y(y)); }

static void fd_watermelon(void)
{
    clip_below(-0.08f);
    col(0x2E8B3E);
    circ(0, -0.08f, 0.42f);
    col(0xA8E07A);
    circ(0, -0.08f, 0.37f);
    col(0xF2475A);
    circ(0, -0.08f, 0.33f);
    mt_clip_off(A.c);
    col(0x2B2118);
    static const float SEED[][2] = { { -0.18f, 0.03f }, { 0, 0.07f }, { 0.18f, 0.03f }, { -0.09f, 0.15f }, { 0.09f, 0.15f } };
    for (int i = 0; i < 5; i++) ell(SEED[i][0], SEED[i][1], 0.022f, 0.035f, 0);
}

static void fd_strawberry(void)
{
    gradv(0xF0323C, 0xB4142A, -0.2f, 0.35f);
    float p[12] = { -0.3f, -0.12f, -0.22f, 0.14f, 0, 0.37f, 0.22f, 0.14f, 0.3f, -0.12f, 0, -0.2f };
    poly(p, 6);
    circ(-0.15f, -0.1f, 0.15f);
    circ(0.15f, -0.1f, 0.15f);
    col(0xFFE27A);
    for (int i = 0; i < 9; i++) {
        float x = -0.15f + 0.15f * (float)(i % 3) + ((i / 3) & 1) * 0.07f - 0.03f;
        float y = -0.06f + 0.11f * (float)(i / 3);
        if (i / 3 == 2 && i % 3 == 2) continue;
        ell(x, y, 0.014f, 0.022f, 0);
    }
    col(0x3E9B3E);
    star(0, -0.22f, 0.15f, 0.06f, 5, 180);
    rr(0, -0.32f, 0.03f, 0.08f, 0.015f, 0);
}

static void fd_pizza(void)
{
    col(0xD9954A);
    tri(-0.32f, -0.26f, 0.32f, -0.26f, 0, 0.38f);
    col(0xFFD25A);
    tri(-0.26f, -0.2f, 0.26f, -0.2f, 0, 0.3f);
    col(0xD9954A);
    rr(0, -0.27f, 0.68f, 0.1f, 0.05f, 0);
    col(0xC8382E);
    circ(-0.09f, -0.09f, 0.055f);
    circ(0.1f, -0.06f, 0.05f);
    circ(0, 0.11f, 0.045f);
    col(0x3E8E3E);
    ell(0.06f, 0.03f, 0.03f, 0.015f, 30);
    ell(-0.1f, 0.04f, 0.03f, 0.015f, -30);
}

static void fd_burger(void)
{
    clip_above(-0.04f);
    gradv(0xF5B95A, 0xD98E32, -0.32f, -0.02f);
    ell(0, -0.08f, 0.34f, 0.24f, 0);
    mt_clip_off(A.c);
    col(0xFFF4D6);
    for (int i = 0; i < 5; i++) ell(-0.16f + 0.08f * (float)i, -0.2f + ((i & 1) ? 0.03f : 0), 0.018f, 0.01f, 20);
    col(0x5FBF3F);
    rr(0, -0.03f, 0.72f, 0.06f, 0.03f, 0);
    col(0xFFC83D);
    tri(-0.32f, 0.0f, 0.32f, 0.0f, 0.0f, 0.08f);
    col(0x6E3B1E);
    rr(0, 0.07f, 0.66f, 0.1f, 0.05f, 0);
    col(0xD98E32);
    rr(0, 0.19f, 0.66f, 0.1f, 0.05f, 0);
}

static void fd_icecream(void)
{
    col(0xE0A050);
    tri(-0.18f, 0.0f, 0.18f, 0.0f, 0, 0.42f);
    col(0xC6823A);
    ln(-0.1f, 0.06f, 0.08f, 0.26f, 0.015f);
    ln(0.1f, 0.06f, -0.08f, 0.26f, 0.015f);
    col(0xF7A8C8);
    circ(0, -0.04f, 0.2f);
    col(0x9FD9F7);
    circ(-0.02f, -0.24f, 0.16f);
    col(0xF4F0E6);
    circ(0.01f, -0.37f, 0.06f);
    col(0xD8212F);
    circ(0.04f, -0.42f, 0.04f);
    shine(-0.1f, -0.1f, 0.03f, 0.05f, 30);
}

static void fd_donut(void)
{
    col(0xD9954A);
    circ(0, 0, 0.36f);
    col(0xF57FB0);
    circ(0, -0.01f, 0.32f);
    col(0xFFFCF5);
    circ(0, 0, 0.11f);
    col(0xD9954A);
    ring(0, 0, 0.12f, 0.02f);
    static const struct { float x, y, r; uint32_t c; } SPR[] = {
        { -0.2f, -0.12f, 30, 0xFFFFFF }, { 0.0f, -0.24f, -40, 0x5BC0EB }, { 0.2f, -0.14f, 70, 0xFDE74C },
        { 0.22f, 0.1f, 10, 0x9BC53D }, { 0.0f, 0.22f, -60, 0xFFFFFF }, { -0.21f, 0.12f, 45, 0x5BC0EB },
        { -0.12f, -0.22f, 100, 0x9BC53D }, { 0.13f, 0.21f, 20, 0xFDE74C },
    };
    for (unsigned i = 0; i < sizeof SPR / sizeof SPR[0]; i++) {
        col(SPR[i].c);
        rr(SPR[i].x, SPR[i].y, 0.07f, 0.022f, 0.011f, SPR[i].r);
    }
}

static void fd_cupcake(void)
{
    col(0x5BC0EB);
    float p[8] = { -0.26f, 0.0f, 0.26f, 0.0f, 0.19f, 0.36f, -0.19f, 0.36f };
    poly(p, 4);
    col(0x3A9FCF);
    for (int i = -2; i <= 2; i++) ln((float)i * 0.09f, 0.03f, (float)i * 0.066f, 0.33f, 0.02f);
    col(0xFFF0F5);
    circ(-0.16f, -0.04f, 0.12f);
    circ(0.16f, -0.04f, 0.12f);
    circ(0, -0.12f, 0.16f);
    circ(0, -0.25f, 0.1f);
    col(0xD8212F);
    circ(0.02f, -0.36f, 0.055f);
    col(0x4E7D2E);
    arc(0.1f, -0.42f, 0.08f, 0.015f, 180, 250);
}

static void fd_egg(void)
{
    col(0xFFFFFF);
    circ(-0.1f, -0.05f, 0.25f);
    circ(0.13f, 0.06f, 0.24f);
    circ(-0.06f, 0.15f, 0.2f);
    col(0xE6E0D4);
    opa(0.5f);
    arc(0.02f, 0.03f, 0.3f, 0.02f, 20, 120);
    gradv(0xFFC83D, 0xF29A1F, -0.1f, 0.15f);
    circ(0, 0.02f, 0.13f);
    shine(-0.04f, -0.03f, 0.03f, 0.04f, 30);
}

static void fd_carrot(void)
{
    col(0x4CAF50);
    ell(-0.06f, -0.3f, 0.04f, 0.12f, -25);
    ell(0.06f, -0.3f, 0.04f, 0.12f, 25);
    ell(0, -0.32f, 0.04f, 0.13f, 0);
    gradv(0xFF9A2E, 0xEB6A12, -0.2f, 0.4f);
    float p[8] = { -0.14f, -0.2f, 0.14f, -0.2f, 0.02f, 0.42f, -0.02f, 0.42f };
    poly(p, 4);
    circ(0, -0.19f, 0.14f);
    col(0xC85508);
    ln(-0.1f, -0.06f, -0.02f, -0.06f, 0.015f);
    ln(0.04f, 0.06f, 0.1f, 0.06f, 0.015f);
    ln(-0.07f, 0.18f, 0.0f, 0.18f, 0.015f);
}

static void fd_cheese(void)
{
    col(0xF2B92E);
    tri(-0.34f, 0.0f, 0.34f, -0.12f, 0.34f, 0.0f);
    col(0xFFD95A);
    rr(0, 0.15f, 0.68f, 0.3f, 0.02f, 0);
    col(0xFFE77A);
    tri(-0.34f, 0.0f, 0.34f, -0.12f, 0.34f, 0.0f);
    col(0xE9A71C);
    circ(-0.18f, 0.12f, 0.06f);
    circ(0.1f, 0.2f, 0.045f);
    circ(0.22f, 0.07f, 0.035f);
    circ(-0.03f, 0.05f, 0.03f);
    ell(0.15f, -0.05f, 0.04f, 0.015f, 0);
}

static void fd_lollipop(void)
{
    col(0xE9E2D0);
    rr(0, 0.25f, 0.045f, 0.36f, 0.02f, 0);
    col(0xFF5C8A);
    circ(0, -0.1f, 0.27f);
    col(0xFFFFFF);
    arc(0, -0.1f, 0.2f, 0.05f, 0, 300);
    arc(0, -0.1f, 0.1f, 0.05f, 120, 420);
    col(0x7AD3F2);
    ring(0, -0.1f, 0.27f, 0.035f);
}

static void fd_grapes(void)
{
    col(0x6B4A1E);
    ln(0, -0.36f, 0.03f, -0.25f, 0.03f);
    leaf(0.13f, -0.3f, 0.1f, -20);
    static const float G[][2] = { { -0.18f, -0.16f }, { 0, -0.17f }, { 0.18f, -0.16f },
                                  { -0.09f, -0.01f }, { 0.09f, -0.01f }, { -0.24f, 0.0f }, { 0.24f, 0.0f },
                                  { 0, 0.14f }, { -0.15f, 0.14f }, { 0.15f, 0.14f }, { -0.07f, 0.28f },
                                  { 0.07f, 0.28f } };
    for (int i = 0; i < 12; i++) {
        gradv(0xA066D9, 0x6A2FA8, G[i][1] - 0.1f, G[i][1] + 0.1f);
        circ(G[i][0], G[i][1], 0.09f);
        shine(G[i][0] - 0.03f, G[i][1] - 0.035f, 0.015f, 0.022f, 30);
    }
}

static void fd_lemon(void)
{
    leaf(0.18f, -0.25f, 0.1f, -40);
    gradv(0xFFE84A, 0xF2C214, -0.2f, 0.3f);
    ell(0, 0.03f, 0.34f, 0.25f, -20);
    ell(-0.32f, 0.15f, 0.06f, 0.05f, -20);
    ell(0.32f, -0.09f, 0.06f, 0.05f, -20);
    shine(-0.1f, -0.06f, 0.1f, 0.04f, -20);
}

/* the half moon of dough with its folded edge (the "repulgue") */
static void fd_empanada(void)
{
    clip_above(0.24f);
    gradv(0xF2B45E, 0xC9822E, -0.2f, 0.25f);
    circ(0, 0.18f, 0.4f);
    mt_clip_off(A.c);
    col(0xB66E26);
    for (int i = 0; i <= 12; i++) {
        float a = (180.0f + 15.0f * (float)i) * 0.017453293f;
        ell(cosf(a) * 0.38f, 0.18f + sinf(a) * 0.38f, 0.045f, 0.028f, 15.0f * (float)i + 90);
    }
    col(0xC9822E);
    rr(0, 0.22f, 0.8f, 0.04f, 0.02f, 0);
    shine(-0.12f, -0.04f, 0.08f, 0.035f, -20);
}

static void (*const FOOD[MT_SYMS])(void) = {
    fd_apple, fd_pear, fd_cherries, fd_banana, fd_watermelon, fd_strawberry, fd_pizza, fd_burger,
    fd_icecream, fd_donut, fd_cupcake, fd_egg, fd_carrot, fd_cheese, fd_lollipop, fd_grapes,
    fd_lemon, fd_empanada,
};

/* -------------------------------------------------------------------------- */
/* Faces                                                                       */

enum { EY_DOT, EY_HAPPY, EY_WINK, EY_HEART, EY_SHADES, EY_BIG, EY_SAD, EY_ANGRY, EY_SLEEP,
       EY_STAR, EY_GLASSES, EY_SPIRAL, EY_X };
enum { MO_SMILE, MO_GRIN, MO_O, MO_FLAT, MO_FROWN, MO_TONGUE, MO_KISS, MO_TEETH, MO_SMIRK,
       MO_WAVY, MO_SMALL };
enum { FX_NONE = 0, FX_TEAR = 1, FX_TEARS = 2, FX_BLUSH = 4, FX_ZZZ = 8, FX_SWEAT = 16,
       FX_HEART = 32 };

typedef struct { uint8_t eyes, mouth, fx; uint32_t top, bot; } face_t;

#define YEL 0xFFE066, 0xF6AE2D
static const face_t FACES[MT_SYMS] = {
    { EY_DOT,     MO_SMILE,  FX_NONE,  YEL },
    { EY_HAPPY,   MO_GRIN,   FX_NONE,  YEL },
    { EY_WINK,    MO_TONGUE, FX_NONE,  YEL },
    { EY_HEART,   MO_SMILE,  FX_NONE,  YEL },
    { EY_SHADES,  MO_SMIRK,  FX_NONE,  YEL },
    { EY_BIG,     MO_O,      FX_NONE,  YEL },
    { EY_SAD,     MO_FROWN,  FX_TEAR,  YEL },
    { EY_ANGRY,   MO_FROWN,  FX_NONE,  0xFF8A65, 0xE5452B },
    { EY_SLEEP,   MO_SMALL,  FX_ZZZ,   YEL },
    { EY_HAPPY,   MO_SMILE,  FX_BLUSH, YEL },
    { EY_HAPPY,   MO_GRIN,   FX_TEARS, YEL },
    { EY_STAR,    MO_GRIN,   FX_NONE,  YEL },
    { EY_GLASSES, MO_TEETH,  FX_NONE,  YEL },
    { EY_SPIRAL,  MO_WAVY,   FX_NONE,  YEL },
    { EY_BIG,     MO_TEETH,  FX_NONE,  0x9AD8F5, 0x4BA3D6 },
    { EY_X,       MO_FLAT,   FX_SWEAT, 0xB5E07A, 0x7DBB42 },
    { EY_HAPPY,   MO_KISS,   FX_HEART, YEL },
    { EY_DOT,     MO_SMALL,  FX_BLUSH, YEL },
};

static const uint32_t INK = 0x4A2C12;

static void face_eye(int kind, float x, float side)
{
    float y = -0.08f;
    switch (kind) {
    case EY_DOT:
        col(INK); ell(x, y, 0.045f, 0.065f, 0);
        col(0xFFFFFF); circ(x - 0.012f, y - 0.025f, 0.015f);
        break;
    case EY_HAPPY:
        col(INK); arc(x, y + 0.03f, 0.065f, 0.035f, 200, 340);
        break;
    case EY_WINK:
        if (side < 0) {
            col(INK); ell(x, y, 0.045f, 0.065f, 0);
            col(0xFFFFFF); circ(x - 0.012f, y - 0.025f, 0.015f);
        } else {
            col(INK); arc(x, y - 0.03f, 0.065f, 0.035f, 20, 160);
        }
        break;
    case EY_HEART:
        col(0xE8203A); heart(x, y, 0.17f);
        col(0xFFFFFF); opa(0.6f); circ(x - 0.04f, y - 0.03f, 0.018f);
        break;
    case EY_BIG:
        col(0xFFFFFF); circ(x, y, 0.085f);
        col(INK); ring(x, y, 0.085f, 0.015f); circ(x, y + 0.01f, 0.04f);
        col(0xFFFFFF); circ(x - 0.012f, y - 0.01f, 0.013f);
        break;
    case EY_SAD:
        col(INK); ell(x, y + 0.01f, 0.045f, 0.06f, 0);
        ln(x - side * 0.08f, y - 0.11f, x + side * 0.02f, y - 0.14f, 0.025f);
        break;
    case EY_ANGRY:
        col(INK); ell(x, y + 0.01f, 0.045f, 0.055f, 0);
        ln(x - side * 0.08f, y - 0.14f, x + side * 0.06f, y - 0.07f, 0.035f);
        break;
    case EY_SLEEP:
        col(INK); arc(x, y - 0.02f, 0.065f, 0.03f, 20, 160);
        break;
    case EY_STAR:
        col(0xFFB300); star(x, y, 0.1f, 0.045f, 5, 0);
        col(0xFFF3A0); star(x, y, 0.06f, 0.027f, 5, 0);
        break;
    case EY_SPIRAL:
        col(INK);
        arc(x, y, 0.07f, 0.02f, 0, 300);
        arc(x + 0.01f, y, 0.04f, 0.02f, 120, 400);
        break;
    case EY_X:
        col(INK);
        ln(x - 0.05f, y - 0.05f, x + 0.05f, y + 0.05f, 0.028f);
        ln(x - 0.05f, y + 0.05f, x + 0.05f, y - 0.05f, 0.028f);
        break;
    default:
        break;
    }
}

static void art_face(int i)
{
    const face_t *f = &FACES[i];
    float R = 0.42f;
    col(0x000000);
    opa(0.12f);
    ell(0, 0.43f, 0.3f, 0.045f, 0);
    gradv(f->top, f->bot, -R, R);
    circ(0, 0, R);
    col(0xFFFFFF);
    opa(0.35f);
    ell(-0.15f, -0.25f, 0.12f, 0.06f, -30);

    if (f->eyes == EY_SHADES) {
        col(0x1E1E24);
        rr(-0.13f, -0.08f, 0.2f, 0.13f, 0.06f, 0);
        rr(0.13f, -0.08f, 0.2f, 0.13f, 0.06f, 0);
        ln(-0.32f, -0.12f, 0.32f, -0.12f, 0.03f);
        col(0xFFFFFF);
        opa(0.35f);
        ln(-0.18f, -0.11f, -0.12f, -0.06f, 0.015f);
        ln(0.08f, -0.11f, 0.14f, -0.06f, 0.015f);
    } else if (f->eyes == EY_GLASSES) {
        col(INK); ell(-0.13f, -0.08f, 0.035f, 0.05f, 0); ell(0.13f, -0.08f, 0.035f, 0.05f, 0);
        col(0x2E3A59);
        ring(-0.13f, -0.08f, 0.1f, 0.03f);
        ring(0.13f, -0.08f, 0.1f, 0.03f);
        ln(-0.03f, -0.09f, 0.03f, -0.09f, 0.025f);
    } else {
        face_eye(f->eyes, -0.14f, -1);
        face_eye(f->eyes, 0.14f, 1);
    }

    float my = 0.15f;
    switch (f->mouth) {
    case MO_SMILE:
        col(INK); arc(0, 0.04f, 0.17f, 0.035f, 30, 150);
        break;
    case MO_GRIN:
        col(INK);
        { float p[2 * 14]; int n = 0;
          p[n++] = -0.21f; p[n++] = 0.07f; p[n++] = 0.21f; p[n++] = 0.07f;
          for (int k = 1; k < 12; k++) {
              float a = (float)k / 12.0f * 3.14159f;
              p[n++] = cosf(a) * 0.21f; p[n++] = 0.07f + sinf(a) * 0.19f;
          }
          poly(p, n / 2); }
        col(0xFFFFFF); rr(0, 0.1f, 0.3f, 0.05f, 0.02f, 0);
        col(0xF0647A); ell(0, 0.2f, 0.09f, 0.045f, 0);
        break;
    case MO_O:
        col(INK); ell(0, my + 0.02f, 0.07f, 0.09f, 0);
        col(0xB03A2E); ell(0, my + 0.04f, 0.04f, 0.05f, 0);
        break;
    case MO_FLAT:
        col(INK); ln(-0.12f, my + 0.02f, 0.12f, my + 0.02f, 0.035f);
        break;
    case MO_FROWN:
        col(INK); arc(0, my + 0.18f, 0.15f, 0.035f, 215, 325);
        break;
    case MO_TONGUE:
        col(INK); arc(0, 0.04f, 0.17f, 0.035f, 30, 150);
        col(0xF0647A); rr(0.05f, my + 0.1f, 0.1f, 0.12f, 0.05f, 0);
        col(0xD84860); ln(0.05f, my + 0.07f, 0.05f, my + 0.12f, 0.012f);
        break;
    case MO_KISS:
        col(INK); arc(0.0f, my - 0.01f, 0.035f, 0.03f, 270, 450); arc(0.0f, my + 0.06f, 0.035f, 0.03f, 270, 450);
        break;
    case MO_TEETH:
        col(INK); rr(0, my + 0.02f, 0.3f, 0.11f, 0.05f, 0);
        col(0xFFFFFF); rr(0, my + 0.02f, 0.26f, 0.075f, 0.03f, 0);
        col(INK); ln(-0.13f, my + 0.02f, 0.13f, my + 0.02f, 0.012f);
        for (int k = -2; k <= 2; k++) ln((float)k * 0.05f, my - 0.02f, (float)k * 0.05f, my + 0.06f, 0.01f);
        break;
    case MO_SMIRK:
        col(INK); arc(0.06f, 0.02f, 0.14f, 0.035f, 40, 120);
        break;
    case MO_WAVY:
        col(INK);
        arc(-0.09f, my + 0.04f, 0.05f, 0.03f, 200, 340);
        arc(0.01f, my, 0.05f, 0.03f, 20, 160);
        arc(0.1f, my + 0.04f, 0.05f, 0.03f, 200, 340);
        break;
    case MO_SMALL:
        col(INK); arc(0, my - 0.03f, 0.07f, 0.03f, 40, 140);
        break;
    default:
        break;
    }

    if (f->fx & FX_TEAR) {
        col(0x5DADE2); circ(-0.15f, 0.07f, 0.04f); tri(-0.188f, 0.06f, -0.112f, 0.06f, -0.15f, -0.01f);
    }
    if (f->fx & FX_TEARS) {
        col(0x5DADE2);
        ell(-0.29f, 0.0f, 0.05f, 0.09f, 30);
        ell(0.29f, 0.0f, 0.05f, 0.09f, -30);
    }
    if (f->fx & FX_BLUSH) blush(0.24f, 0.06f, 0.07f);
    if (f->fx & FX_ZZZ) {
        col(0x5B6CC0);
        for (int k = 0; k < 2; k++) {
            float x = 0.28f + 0.1f * (float)k, y = -0.32f - 0.1f * (float)k, z = 0.05f - 0.015f * (float)k;
            ln(x - z, y - z, x + z, y - z, 0.022f);
            ln(x + z, y - z, x - z, y + z, 0.022f);
            ln(x - z, y + z, x + z, y + z, 0.022f);
        }
    }
    if (f->fx & FX_SWEAT) {
        col(0x5DADE2); circ(0.3f, -0.18f, 0.045f); tri(0.258f, -0.2f, 0.342f, -0.2f, 0.3f, -0.29f);
    }
    if (f->fx & FX_HEART) {
        col(0xE8203A); heart(0.25f, 0.12f, 0.13f);
    }
    if (f->eyes == EY_HAPPY && f->mouth == MO_KISS) blush(0.22f, 0.05f, 0.06f);
}

/* -------------------------------------------------------------------------- */
/* Shapes and colours                                                          */

static const uint32_t SH_COL[6][2] = {
    { 0xFF6B6B, 0xD62839 }, { 0xFFD166, 0xF4A100 }, { 0x6BD66B, 0x2E9E4A },
    { 0x5DADE2, 0x1F6FB2 }, { 0xB388EB, 0x7B3FC4 }, { 0xFF9ECF, 0xE0559C },
};

static void shape_path(int shape)
{
    switch (shape) {
    case 0: circ(0, 0, 0.34f); break;
    case 1: rr(0, 0, 0.6f, 0.6f, 0.06f, 0); break;
    case 2: { float p[6] = { 0, -0.36f, 0.38f, 0.3f, -0.38f, 0.3f }; poly(p, 6 / 2); break; }
    case 3: star(0, 0.03f, 0.4f, 0.17f, 5, 0); break;
    case 4: heart(0, 0.01f, 0.72f); break;
    case 5: { float p[8] = { 0, -0.4f, 0.3f, 0, 0, 0.4f, -0.3f, 0 }; poly(p, 4); break; }
    case 6: { float p[12]; for (int k = 0; k < 6; k++) { float a = (float)k * 1.0471976f;
              p[2 * k] = cosf(a) * 0.36f; p[2 * k + 1] = sinf(a) * 0.36f; } poly(p, 6); break; }
    case 7: rr(0, 0, 0.66f, 0.22f, 0.04f, 0); rr(0, 0, 0.22f, 0.66f, 0.04f, 0); break;
    case 8: mt_crescent(A.c, X(0), Y(0), S(0.36f), S(0.17f), S(-0.1f), S(0.3f)); break;
    default: break;
    }
}

static void art_shape(int i)
{
    int shape = i % 9;
    int cl = (i < 9 ? i : i + 2) % 6;
    const uint32_t *c = SH_COL[cl];
    col(0x000000);
    opa(0.12f);
    ell(0, 0.42f, 0.28f, 0.04f, 0);
    gradv(c[0], c[1], -0.4f, 0.4f);
    shape_path(shape);
    /* a soft shine on the upper left */
    col(0xFFFFFF);
    opa(0.35f);
    if (shape == 8) {
        ell(-0.24f, -0.04f, 0.04f, 0.1f, 20);
    } else if (shape == 2) {
        ell(-0.08f, -0.02f, 0.04f, 0.1f, 30);
    } else {
        ell(-0.12f, -0.14f, 0.09f, 0.045f, -40);
    }
}

/* -------------------------------------------------------------------------- */
/* The card                                                                    */

static const char *const NAMES[MT_THEMES] = {
    N_("Animales"), N_("Banderas"), N_("Comidas"), N_("Caritas"), N_("Formas"),
};

static const uint32_t BACK[MT_THEMES][3] = {
    { 0x3FA34D, 0x24743A, 0xF4F1DE },
    { 0x2E4A7D, 0x162544, 0xF2C14E },
    { 0xD64545, 0xB83232, 0xFFFFFF },
    { 0xFFA62B, 0xF06A0C, 0xFFE066 },
    { 0x7B2CBF, 0x3C096C, 0xE0AAFF },
};

const char *mt_theme_name(int theme)
{
    return theme >= 0 && theme < MT_THEMES ? NAMES[theme] : "";
}

uint32_t mt_theme_color(int theme)
{
    return theme >= 0 && theme < MT_THEMES ? BACK[theme][0] : 0x808080;
}

static void set_square(mt_cv_t *c, float x, float y, float w, float h, float k)
{
    A.c = c;
    A.cx = x + w * 0.5f;
    A.cy = y + h * 0.5f;
    A.s = (w < h ? w : h) * k;
}

void mt_art_face(mt_cv_t *c, float x, float y, float w, float h, int theme, int sym)
{
    float m = (w < h ? w : h);
    mt_grad(c, 0xFFFDF8, 0xF2EBDD, y, y + h);
    mt_opa(c, 1);
    mt_rrect(c, x + w * 0.5f, y + h * 0.5f, w, h, m * 0.09f, 0);
    mt_col(c, BACK[theme][0]);
    mt_opa(c, 0.35f);
    mt_rrect_line(c, x + w * 0.5f, y + h * 0.5f, w - m * 0.09f, h - m * 0.09f, m * 0.06f,
                  m * 0.012f + 0.6f);

    set_square(c, x, y, w, h, 0.84f);
    sym = (sym % MT_SYMS + MT_SYMS) % MT_SYMS;
    switch (theme) {
    case MT_TH_ANIMALS: ANIMALS[sym](); break;
    case MT_TH_FLAGS:   art_flag(sym); break;
    case MT_TH_FOOD:    FOOD[sym](); break;
    case MT_TH_FACES:   art_face(sym); break;
    default:            art_shape(sym); break;
    }
    mt_opa(c, 1);
}

static void paw(float x, float y, float s, float rot)
{
    float cs = cosf(rot * 0.017453293f), sn = sinf(rot * 0.017453293f);
#define PW(dx, dy, r) circ(x + ((dx) * cs - (dy) * sn) * s, y + ((dx) * sn + (dy) * cs) * s, (r) * s)
    ell(x + (0.0f * cs - 0.25f * sn) * s, y + (0.0f * sn + 0.25f * cs) * s, 0.42f * s, 0.34f * s, rot);
    PW(-0.45f, -0.2f, 0.17f);
    PW(-0.17f, -0.48f, 0.18f);
    PW(0.17f, -0.48f, 0.18f);
    PW(0.45f, -0.2f, 0.17f);
#undef PW
}

void mt_art_back(mt_cv_t *c, float x, float y, float w, float h, int theme)
{
    const uint32_t *b = BACK[theme % MT_THEMES];
    float m = (w < h ? w : h);
    float cx = x + w * 0.5f, cy = y + h * 0.5f;
    mt_grad(c, b[0], b[1], y, y + h);
    mt_opa(c, 1);
    mt_rrect(c, cx, cy, w, h, m * 0.09f, 0);

    /* the pattern, in units of the short side, clipped to the card */
    A.c = c;
    A.cx = cx;
    A.cy = cy;
    A.s = m;
    float hw = w * 0.5f / m, hh = h * 0.5f / m;
    mt_clip(c, (int)x, (int)y, (int)(x + w), (int)(y + h));
    switch (theme) {
    case MT_TH_ANIMALS:
        mt_col(c, 0xFFFFFF);
        opa(0.13f);
        for (int j = -4; j <= 4; j++) {
            for (int i = -3; i <= 3; i++) {
                float px = (float)i * 0.3f + ((j & 1) ? 0.15f : 0), py = (float)j * 0.26f;
                if (fabsf(px) > hw + 0.1f || fabsf(py) > hh + 0.1f) continue;
                paw(px, py, 0.1f, (float)((i * 37 + j * 23) % 50) - 25);
            }
        }
        break;
    case MT_TH_FLAGS:
        mt_col(c, 0xFFFFFF);
        opa(0.08f);
        for (int i = -12; i <= 12; i++) ln((float)i * 0.12f - 1, -1, (float)i * 0.12f + 1, 1, 0.045f);
        break;
    case MT_TH_FOOD:
        mt_col(c, 0xFFFFFF);
        opa(0.42f);
        for (int i = -8; i <= 8; i += 2) {
            rr((float)i * 0.08f, 0, 0.08f, 2, 0, 0);
            rr(0, (float)i * 0.08f, 2, 0.08f, 0, 0);
        }
        break;
    case MT_TH_FACES:
        mt_col(c, 0xFFE066);
        opa(0.3f);
        for (int j = -6; j <= 6; j++) {
            for (int i = -5; i <= 5; i++) {
                circ((float)i * 0.16f + ((j & 1) ? 0.08f : 0), (float)j * 0.14f, 0.035f);
            }
        }
        break;
    default:
        for (int j = -4; j <= 4; j++) {
            for (int i = -4; i <= 4; i++) {
                mt_col(c, ((i + j) & 1) ? 0xFFFFFF : 0x000000);
                opa(((i + j) & 1) ? 0.08f : 0.12f);
                float px = (float)i * 0.2f, py = (float)j * 0.28f;
                float p[8] = { px, py - 0.14f, px + 0.1f, py, px, py + 0.14f, px - 0.1f, py };
                poly(p, 4);
            }
        }
        break;
    }
    mt_clip_off(c);

    /* the frame and the medallion */
    mt_col(c, b[2]);
    mt_opa(c, 0.55f);
    mt_rrect_line(c, cx, cy, w - m * 0.12f, h - m * 0.12f, m * 0.06f, m * 0.02f + 0.6f);
    float r = 0.21f;
    col(0x000000);
    opa(0.18f);
    circ(0, 0.015f, r + 0.02f);
    col(b[2]);
    circ(0, 0, r);
    col(b[1]);
    ring(0, 0, r - 0.025f, 0.012f);
    switch (theme) {
    case MT_TH_ANIMALS:
        col(b[0]);
        paw(0, 0.0f, 0.22f, 0);
        break;
    case MT_TH_FLAGS:
        col(b[0]);
        star(0, 0, 0.16f, 0.04f, 8, 0);
        col(b[1]);
        star(0, 0, 0.12f, 0.03f, 4, 0);
        break;
    case MT_TH_FOOD:
        col(0xE9E2D6);
        circ(0, 0, 0.13f);
        col(b[0]);
        ln(-0.075f, -0.1f, -0.075f, 0.11f, 0.02f);
        for (int k = -1; k <= 1; k++) ln(-0.075f + (float)k * 0.02f, -0.11f, -0.075f + (float)k * 0.02f, -0.05f, 0.01f);
        ln(0.075f, -0.02f, 0.075f, 0.11f, 0.02f);
        ell(0.075f, -0.06f, 0.022f, 0.055f, 0);
        break;
    case MT_TH_FACES:
        col(b[1]);
        ell(-0.06f, -0.04f, 0.022f, 0.035f, 0);
        ell(0.06f, -0.04f, 0.022f, 0.035f, 0);
        arc(0, 0.0f, 0.1f, 0.025f, 30, 150);
        break;
    default:
        col(b[0]);
        circ(-0.08f, 0.05f, 0.055f);
        rr(0.08f, 0.05f, 0.1f, 0.1f, 0.01f, 0);
        tri(-0.06f, -0.03f, 0.06f, -0.03f, 0, -0.14f);
        break;
    }
    mt_opa(c, 1);
}

void mt_art_star(mt_cv_t *c, bool lit)
{
    float s = (float)(c->w < c->h ? c->w : c->h);
    A.c = c;
    A.cx = c->w * 0.5f;
    A.cy = c->h * 0.5f;
    A.s = s;
    if (lit) {
        col(0xFFB300);
        opa(0.35f);
        mt_soft_rrect(c, A.cx, A.cy + s * 0.04f, s * 0.6f, s * 0.6f, s * 0.3f, s * 0.12f);
        gradv(0xFFE55C, 0xFFA000, -0.4f, 0.4f);
        star(0, 0.03f, 0.44f, 0.2f, 5, 0);
        col(0xFFFFFF);
        opa(0.4f);
        ell(-0.1f, -0.08f, 0.08f, 0.04f, -35);
    } else {
        col(0x3A3A3E);
        star(0, 0.03f, 0.44f, 0.2f, 5, 0);
        col(0x2A2A2E);
        star(0, 0.03f, 0.36f, 0.16f, 5, 0);
    }
    mt_opa(c, 1);
}

bool mt_art_card(mt_img_t *im, int cw, int ch, int m, int theme, int sym)
{
    int w = cw + 2 * m, h = ch + 2 * m;
    mt_cv_t c;
    if (!mt_cv_init(&c, w, h)) {
        return false;
    }
    if (!im->data && !mt_img_alloc(im, w, h)) {
        mt_cv_free(&c);
        return false;
    }
    float k = (float)(cw < ch ? cw : ch);
    if (sym < 0) {
        mt_art_back(&c, (float)m, (float)m, (float)cw, (float)ch, theme);
    } else {
        mt_art_face(&c, (float)m, (float)m, (float)cw, (float)ch, theme, sym);
    }
    mt_clip_rrect(&c, (float)w * 0.5f, (float)h * 0.5f, (float)cw, (float)ch, k * 0.09f);
    /* the card resting on the table: a short, soft shadow under it */
    c.under = true;
    mt_col(&c, 0x000000);
    mt_opa(&c, 0.4f);
    mt_soft_rrect(&c, (float)w * 0.5f, (float)h * 0.5f + k * 0.025f, (float)cw, (float)ch,
                  k * 0.09f, (float)m * 0.6f);
    mt_img_from_cv(im, &c);
    mt_cv_free(&c);
    return true;
}
