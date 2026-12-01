/*
 * GOLFITO - the six courses and their holes.
 *
 * Each hole is a function that builds it with the calls of gt_course.h.
 * Pars were checked by tools/gt_harness.c (the "solve" command), which
 * searches every hole for its fewest strokes: the par is that plus one on
 * most holes, so a hole in one is possible and a par is a good round.
 */
#include "gt_course.h"
#include "gt_theme.h"

#ifndef N_
#define N_(s) (s)
#endif

#define F GT_OP_FLOOR
#define S GT_OP_SOLID
#define C GT_OP_CUT
#define W GT_OP_WATER
#define SA GT_OP_SAND
#define IC GT_OP_ICE
#define BO GT_OP_BOOST
#define BR GT_OP_BRIDGE
#define RF GT_OP_ROOF
#define PA GT_OP_PAINT

typedef void (*hole_fn)(gt_hole_t *h);

/* ==== Bahía Coco: the basics, sand, a lagoon, a windmill =============================================== */

static void beach1(gt_hole_t *h)
{
    gt_h_begin(h, N_("Arena tibia"), 2, 560, 900);
    gt_rect(h, F, 170, 150, 390, 860);
    gt_circle(h, F, 280, 190, 140);
    gt_tee(h, 280, 790);
    gt_cup(h, 280, 180);
    gt_hill(h, 280, 500, 100, 9);
    gt_circle(h, SA, 180, 330, 34);
}

static void beach2(gt_hole_t *h)
{
    gt_h_begin(h, N_("La laguna"), 3, 580, 1250);
    gt_rect(h, F, 120, 760, 340, 1210);
    gt_rect(h, F, 120, 380, 460, 800);
    gt_circle(h, F, 340, 250, 150);
    gt_capsule(h, W, 140, 560, 440, 560, 46);
    gt_rect(h, BR, 210, 500, 290, 620);
    gt_rect(h, S, 204, 520, 210, 600);
    gt_rect(h, S, 290, 520, 296, 600);
    gt_tee(h, 230, 1140);
    gt_cup(h, 360, 230);
    gt_circle(h, SA, 430, 330, 36);
}

static void beach3(gt_hole_t *h)
{
    gt_h_begin(h, N_("Caracola"), 4, 580, 1300);
    gt_rect(h, F, 70, 420, 250, 1260);
    gt_rect(h, F, 330, 420, 510, 1000);
    gt_arc(h, F, 290, 420, 170, 180, 360, 90, 16);
    gt_rect(h, S, 250, 430, 330, 1000);
    gt_tee(h, 160, 1190);
    gt_cup(h, 420, 900);
    int bank = gt_box(h, F, 290, 300, 260, 120, 0, 0);
    gt_slope(h, bank, 0, 1, 0.10f, 40);
    gt_circle(h, SA, 420, 640, 40);
    gt_hill(h, 160, 800, 70, 7);
}

static void beach4(gt_hole_t *h)
{
    gt_h_begin(h, N_("Médano"), 2, 600, 1350);
    gt_box(h, F, 300, 780, 220, 520, 0, 120);
    gt_circle(h, F, 300, 250, 150);
    gt_tee(h, 300, 1220);
    gt_cup(h, 300, 230);
    gt_hill(h, 300, 700, 170, 34);
    gt_hill(h, 300, 240, 120, -14);
    gt_circle(h, SA, 160, 700, 48);
    gt_circle(h, SA, 445, 640, 44);
    gt_circle(h, SA, 300, 420, 36);
}

static void beach5(gt_hole_t *h)
{
    gt_h_begin(h, N_("Molino del muelle"), 3, 560, 1350);
    gt_rect(h, F, 180, 300, 380, 1310);
    gt_circle(h, F, 280, 250, 160);
    gt_windmill(h, 280, 700, 28, 1.25f, 0.3f);
    gt_tee(h, 280, 1240);
    gt_cup(h, 280, 220);
    gt_capsule(h, W, 140, 420, 230, 420, 30);
    gt_hill(h, 280, 1000, 90, 8);
    gt_circle(h, PA, 280, 230, 70);
}

static void beach6(gt_hole_t *h)
{
    gt_h_begin(h, N_("Isla del tesoro"), 4, 600, 1500);
    gt_rect(h, F, 60, 1050, 320, 1460);
    gt_rect(h, F, 60, 150, 540, 1100);
    gt_capsule(h, W, 60, 860, 470, 860, 62);
    gt_capsule(h, W, 130, 470, 540, 470, 62);
    gt_rect(h, BR, 368, 790, 462, 930);
    gt_rect(h, BR, 138, 400, 232, 540);
    gt_tee(h, 190, 1390);
    gt_cup(h, 420, 260);
    gt_turnstile(h, 300, 660, 78, 3, 1.0f, 0);
    gt_circle(h, SA, 470, 1020, 36);
}

static const hole_fn BEACH[] = { beach1, beach2, beach3, beach4, beach5, beach6 };

/* ==== Reino Caramelo: bumpers, a chocolate river, turnstiles, ramps ==================================== */

static void candy1(gt_hole_t *h)
{
    gt_h_begin(h, N_("Gomitas"), 2, 600, 1100);
    gt_box(h, F, 300, 640, 230, 420, 0, 80);
    gt_tee(h, 300, 1000);
    gt_cup(h, 300, 290);
    gt_bumper(h, 300, 560, 22);
    gt_bumper(h, 200, 470, 20);
    gt_bumper(h, 400, 470, 20);
    gt_bumper(h, 230, 680, 18);
    gt_bumper(h, 370, 680, 18);
    gt_bumper(h, 300, 400, 18);
    gt_circle(h, PA, 300, 290, 60);
}

static void candy2(gt_hole_t *h)
{
    gt_h_begin(h, N_("Río de chocolate"), 3, 600, 1450);
    const float p[] = { 160, 1380, 160, 1000, 440, 760, 440, 450, 200, 220 };
    gt_path(h, F, 95, 5, p);
    gt_circle(h, F, 200, 220, 120);
    gt_capsule(h, W, 260, 940, 420, 1060, 40);
    gt_capsule(h, W, 300, 560, 540, 560, 44);
    gt_rect(h, BR, 400, 490, 480, 630);
    gt_tee(h, 160, 1320);
    gt_cup(h, 200, 200);
    gt_hill(h, 440, 760, 80, 9);
}

static void candy3(gt_hole_t *h)
{
    gt_h_begin(h, N_("Bastón"), 4, 600, 1300);
    gt_rect(h, F, 70, 330, 250, 1260);
    gt_arc(h, F, 320, 330, 160, 180, 360, 90, 18);
    gt_rect(h, F, 390, 330, 570, 760);
    gt_rect(h, S, 250, 340, 390, 1260);
    gt_tee(h, 160, 1190);
    gt_cup(h, 480, 680);
    gt_bumper(h, 320, 190, 20);
    int bend = gt_circle(h, F, 320, 330, 250);
    (void)bend;
    gt_rect(h, S, 230, 340, 410, 1260);
    gt_hill(h, 480, 680, 80, -10);
}

static void candy4(gt_hole_t *h)
{
    gt_h_begin(h, N_("Molinete de menta"), 3, 600, 1250);
    gt_rect(h, F, 210, 700, 390, 1210);
    gt_circle(h, F, 300, 560, 250);
    gt_rect(h, F, 210, 160, 390, 400);
    gt_circle(h, F, 300, 200, 120);
    gt_turnstile(h, 300, 560, 118, 3, 0.8f, 0.4f);
    gt_tee(h, 300, 1140);
    gt_cup(h, 300, 190);
    gt_circle(h, PA, 300, 560, 32);
}

static void candy5(gt_hole_t *h)
{
    gt_h_begin(h, N_("Tobogán"), 2, 560, 1500);
    gt_rect(h, F, 180, 260, 380, 1460);
    gt_circle(h, F, 280, 260, 160);
    int up = gt_rect(h, F, 180, 260, 380, 900);
    gt_tier(h, up, 30, 220);
    gt_hill(h, 280, 260, 150, -26);
    gt_tee(h, 280, 1390);
    gt_cup(h, 280, 250);
    gt_circle(h, SA, 380, 330, 34);
    gt_bumper(h, 230, 560, 16);
    gt_bumper(h, 330, 560, 16);
}

static void candy6(gt_hole_t *h)
{
    gt_h_begin(h, N_("El castillo"), 3, 600, 1650);
    gt_rect(h, F, 60, 1250, 330, 1610);
    gt_rect(h, F, 60, 900, 540, 1300);
    gt_rect(h, F, 270, 520, 540, 950);
    gt_rect(h, F, 60, 360, 540, 580);
    gt_circle(h, F, 180, 240, 150);
    gt_slider(h, 300, 1100, 500, 1100, 36, 14, 2.8f, 0);
    gt_slider(h, 320, 760, 490, 760, 30, 14, 2.2f, 1.5f);
    gt_box(h, S, 120, 470, 60, 60, 0, 8);
    gt_box(h, S, 480, 470, 60, 60, 0, 8);
    gt_box(h, RF, 300, 470, 120, 50, 0, 0);
    gt_tee(h, 190, 1540);
    gt_cup(h, 170, 230);
    gt_bumper(h, 120, 1000, 18);
    gt_capsule(h, W, 60, 1180, 160, 1180, 30);
}

static const hole_fn CANDY[] = { candy1, candy2, candy3, candy4, candy5, candy6 };

/* ==== Templo Jade: terraces, pendulums, a river, a maze ================================================== */

static void jungle1(gt_hole_t *h)
{
    gt_h_begin(h, N_("Escalinata"), 3, 560, 1500);
    gt_rect(h, F, 170, 200, 390, 1460);
    gt_circle(h, F, 280, 230, 150);
    int t1 = gt_rect(h, F, 140, 100, 420, 1020);
    int t2 = gt_rect(h, F, 140, 100, 420, 700);
    int t3 = gt_rect(h, F, 140, 100, 420, 420);
    gt_tier(h, t1, 16, 70);
    gt_tier(h, t2, 16, 70);
    gt_tier(h, t3, 14, 60);
    gt_tee(h, 280, 1390);
    gt_cup(h, 280, 220);
    gt_box(h, S, 200, 860, 20, 20, 0, 4);
    gt_box(h, S, 360, 560, 20, 20, 0, 4);
}

static void jungle2(gt_hole_t *h)
{
    gt_h_begin(h, N_("Péndulos de piedra"), 3, 560, 1550);
    gt_rect(h, F, 170, 260, 390, 1510);
    gt_circle(h, F, 280, 240, 150);
    gt_pendulum(h, 280, 1050, 90, 2.6f, 20, 0, 0);
    gt_pendulum(h, 280, 700, 90, 2.0f, 20, 1.6f, 0);
    gt_tee(h, 280, 1440);
    gt_cup(h, 280, 230);
    gt_circle(h, SA, 380, 420, 34);
    gt_hill(h, 280, 880, 80, 7);
}

static void jungle3(gt_hole_t *h)
{
    gt_h_begin(h, N_("Río sagrado"), 4, 600, 1400);
    gt_rect(h, F, 60, 160, 540, 1360);
    gt_capsule(h, W, 60, 1000, 540, 1000, 52);
    gt_capsule(h, W, 60, 520, 540, 520, 52);
    gt_rect(h, BR, 110, 940, 190, 1060);
    gt_rect(h, BR, 410, 460, 490, 580);
    gt_tee(h, 300, 1290);
    gt_cup(h, 300, 280);
    gt_box(h, S, 300, 760, 70, 26, 0, 10);
    gt_circle(h, SA, 450, 820, 40);
    gt_hill(h, 150, 700, 80, 8);
}

static void jungle4(gt_hole_t *h)
{
    gt_h_begin(h, N_("Laberinto"), 4, 600, 1450);
    gt_rect(h, F, 60, 160, 540, 1410);
    gt_rect(h, S, 60, 1100, 400, 1130);
    gt_rect(h, S, 200, 820, 540, 850);
    gt_rect(h, S, 60, 540, 400, 570);
    gt_box(h, S, 300, 980, 18, 18, 0, 4);
    gt_box(h, S, 300, 700, 18, 18, 0, 4);
    gt_box(h, S, 160, 400, 16, 16, 0, 4);
    gt_box(h, S, 440, 400, 16, 16, 0, 4);
    gt_tee(h, 150, 1330);
    gt_cup(h, 300, 260);
    gt_circle(h, SA, 470, 700, 40);
}

static void jungle5(gt_hole_t *h)
{
    gt_h_begin(h, N_("Túnel del ídolo"), 3, 600, 1400);
    const float p[] = { 140, 1340, 140, 900, 300, 700, 460, 500, 460, 260 };
    gt_path(h, F, 90, 5, p);
    gt_circle(h, F, 400, 230, 140);
    gt_box(h, RF, 300, 720, 120, 60, -51, 0);
    gt_tee(h, 140, 1270);
    gt_cup(h, 400, 220);
    gt_circle(h, SA, 250, 260, 40);
    gt_hill(h, 140, 1080, 70, 8);
}

static void jungle6(gt_hole_t *h)
{
    gt_h_begin(h, N_("El altar"), 3, 600, 1600);
    gt_rect(h, F, 190, 900, 410, 1560);
    gt_circle(h, F, 300, 760, 230);
    gt_rect(h, F, 190, 300, 410, 620);
    gt_circle(h, F, 300, 260, 160);
    gt_turnstile(h, 300, 760, 140, 3, 1.1f, 0);
    int alt = gt_rect(h, F, 150, 100, 450, 520);
    gt_tier(h, alt, 26, 150);
    gt_hill(h, 300, 250, 110, -12);
    gt_tee(h, 300, 1490);
    gt_cup(h, 300, 240);
    gt_circle(h, W, 300, 1120, 42);
}

static const hole_fn JUNGLE[] = { jungle1, jungle2, jungle3, jungle4, jungle5, jungle6 };

/* ==== Órbita Nueve: ice, the void, portals, magnets, boost pads ======================================= */

static void space1(gt_hole_t *h)
{
    gt_h_begin(h, N_("Gravedad cero"), 2, 560, 1200);
    gt_rect(h, F, 140, 200, 420, 1160);
    gt_circle(h, F, 280, 230, 150);
    gt_rect(h, IC, 140, 500, 420, 900);
    gt_circle(h, W, 190, 650, 40);
    gt_circle(h, W, 370, 650, 40);
    gt_tee(h, 280, 1090);
    gt_cup(h, 280, 230);
    gt_circle(h, PA, 280, 230, 70);
}

static void space2(gt_hole_t *h)
{
    gt_h_begin(h, N_("Portal"), 2, 600, 1300);
    gt_rect(h, F, 60, 700, 260, 1260);
    gt_circle(h, F, 160, 660, 110);
    gt_rect(h, F, 340, 160, 540, 700);
    gt_circle(h, F, 440, 220, 120);
    gt_rect(h, W, 260, 160, 340, 1260);
    gt_portal(h, 160, 640, 440, 640, 0);
    gt_tee(h, 160, 1190);
    gt_cup(h, 440, 210);
    gt_magnet(h, 160, 820, 120, 500);
}

static void space3(gt_hole_t *h)
{
    gt_h_begin(h, N_("Imanes"), 2, 600, 1300);
    gt_box(h, F, 300, 720, 240, 520, 0, 160);
    gt_circle(h, W, 300, 720, 110);
    gt_magnet(h, 120, 720, 190, 950);
    gt_magnet(h, 480, 480, 170, 850);
    gt_tee(h, 300, 1150);
    gt_cup(h, 300, 290);
    gt_circle(h, PA, 300, 290, 60);
}

static void space4(gt_hole_t *h)
{
    gt_h_begin(h, N_("Esclusas"), 3, 560, 1500);
    gt_rect(h, F, 170, 250, 390, 1460);
    gt_circle(h, F, 280, 240, 150);
    gt_slider(h, 228, 1060, 332, 1060, 52, 12, 2.4f, 0);
    gt_slider(h, 228, 800, 332, 800, 52, 12, 2.0f, 1.0f);
    gt_slider(h, 332, 540, 228, 540, 52, 12, 1.7f, 2.0f);
    gt_tee(h, 280, 1390);
    gt_cup(h, 280, 230);
    gt_rect(h, IC, 170, 600, 390, 760);
}

static void space5(gt_hole_t *h)
{
    gt_h_begin(h, N_("Aceleradores"), 3, 600, 1450);
    gt_rect(h, F, 60, 400, 240, 1410);
    gt_arc(h, F, 300, 400, 150, 180, 360, 90, 16);
    gt_rect(h, F, 360, 400, 540, 1000);
    gt_rect(h, S, 240, 410, 360, 1410);
    int b1 = gt_rect(h, BO, 90, 700, 210, 860);
    gt_boost(h, b1, 270);
    int b2 = gt_rect(h, BO, 390, 560, 510, 700);
    gt_boost(h, b2, 90);
    gt_circle(h, W, 450, 820, 34);
    gt_tee(h, 150, 1340);
    gt_cup(h, 450, 940);
}

static void space6(gt_hole_t *h)
{
    gt_h_begin(h, N_("El anillo"), 3, 600, 1350);
    gt_circle(h, F, 300, 640, 280);
    gt_circle(h, W, 300, 640, 130);
    gt_rect(h, F, 210, 900, 390, 1310);
    gt_rect(h, S, 290, 360, 310, 520);
    gt_portal(h, 470, 820, 130, 470, 180);
    gt_magnet(h, 300, 640, 230, 420);
    gt_tee(h, 300, 1240);
    gt_cup(h, 420, 450);
    gt_rect(h, IC, 120, 560, 200, 760);
}

static const hole_fn SPACE[] = { space1, space2, space3, space4, space5, space6 };

/* ==== Feria de Medianoche: ducks, the wheel, bumpers, waves, the carousel ============================= */

static void fair1(gt_hole_t *h)
{
    gt_h_begin(h, N_("Patitos"), 3, 600, 1300);
    gt_rect(h, F, 150, 220, 450, 1260);
    gt_circle(h, F, 300, 240, 150);
    gt_capsule(h, W, 150, 760, 450, 760, 60);
    gt_rect(h, BR, 250, 680, 350, 840);
    gt_slider(h, 175, 960, 425, 960, 22, 16, 3.0f, 0);
    gt_slider(h, 425, 560, 175, 560, 22, 16, 2.6f, 0.8f);
    gt_tee(h, 300, 1190);
    gt_cup(h, 300, 230);
}

static void fair2(gt_hole_t *h)
{
    gt_h_begin(h, N_("La vuelta al mundo"), 3, 560, 1400);
    gt_rect(h, F, 180, 300, 380, 1360);
    gt_circle(h, F, 280, 260, 150);
    gt_windmill(h, 280, 760, 26, 1.6f, 0.0f);
    gt_bumper(h, 220, 1000, 16);
    gt_bumper(h, 340, 1000, 16);
    gt_tee(h, 280, 1290);
    gt_cup(h, 280, 240);
    gt_hill(h, 280, 260, 120, -10);
}

static void fair3(gt_hole_t *h)
{
    gt_h_begin(h, N_("Flipper"), 2, 600, 1300);
    const float tri[] = { 60, 1250, 540, 1250, 540, 500, 300, 200, 60, 500 };
    gt_poly(h, F, 5, tri);
    gt_bumper(h, 200, 800, 24);
    gt_bumper(h, 400, 800, 24);
    gt_bumper(h, 300, 620, 24);
    gt_bumper(h, 300, 960, 18);
    gt_bumper(h, 150, 560, 16);
    gt_bumper(h, 450, 560, 16);
    gt_tee(h, 300, 1170);
    gt_cup(h, 300, 330);
    gt_box(h, S, 300, 450, 40, 10, 0, 5);
}

static void fair4(gt_hole_t *h)
{
    gt_h_begin(h, N_("Montaña rusa"), 2, 560, 1550);
    gt_rect(h, F, 170, 260, 390, 1510);
    gt_circle(h, F, 280, 250, 150);
    int wv = gt_rect(h, F, 170, 420, 390, 1200);
    gt_wave(h, wv, 0, 1, 11, 150, 60);
    gt_tee(h, 280, 1440);
    gt_cup(h, 280, 240);
    gt_circle(h, SA, 190, 320, 34);
    gt_circle(h, SA, 370, 320, 34);
}

static void fair5(gt_hole_t *h)
{
    gt_h_begin(h, N_("Calesita"), 3, 600, 1300);
    gt_rect(h, F, 210, 760, 390, 1260);
    gt_circle(h, F, 300, 620, 270);
    gt_rect(h, F, 210, 160, 390, 420);
    gt_circle(h, F, 300, 210, 130);
    gt_turnstile(h, 300, 620, 140, 3, -0.7f, 0.3f);
    gt_bumper(h, 150, 620, 16);
    gt_bumper(h, 450, 620, 16);
    gt_tee(h, 300, 1190);
    gt_cup(h, 300, 200);
}

static void fair6(gt_hole_t *h)
{
    gt_h_begin(h, N_("Gran final"), 3, 600, 1650);
    gt_rect(h, F, 60, 1150, 300, 1610);
    gt_rect(h, F, 60, 900, 540, 1200);
    gt_rect(h, F, 340, 300, 540, 950);
    gt_circle(h, F, 200, 260, 150);
    gt_rect(h, F, 200, 160, 540, 380);
    int b = gt_rect(h, BO, 370, 600, 510, 760);
    gt_boost(h, b, 270);
    gt_bumper(h, 440, 1050, 18);
    gt_bumper(h, 250, 1050, 18);
    gt_portal(h, 120, 950, 300, 330, 0);
    gt_windmill(h, 440, 860, 24, 1.4f, 0.8f);
    gt_tee(h, 180, 1540);
    gt_cup(h, 180, 250);
    gt_capsule(h, W, 340, 450, 540, 450, 30);
}

static const hole_fn FAIR[] = { fair1, fair2, fair3, fair4, fair5, fair6 };

/* ==== Arrecife Hondo: currents, trenches, an anchor, a whirlpool, caves ============================== */

static void reef1(gt_hole_t *h)
{
    gt_h_begin(h, N_("Corriente"), 2, 600, 1250);
    gt_rect(h, F, 120, 220, 480, 1210);
    gt_circle(h, F, 300, 240, 170);
    int c1 = gt_rect(h, BO, 120, 760, 480, 860);
    gt_boost(h, c1, 0);
    int c2 = gt_rect(h, BO, 120, 480, 480, 560);
    gt_boost(h, c2, 180);
    gt_tee(h, 300, 1140);
    gt_cup(h, 300, 240);
    gt_circle(h, SA, 420, 1000, 36);
}

static void reef2(gt_hole_t *h)
{
    gt_h_begin(h, N_("La fosa"), 3, 600, 1300);
    gt_rect(h, F, 100, 200, 500, 1260);
    gt_circle(h, F, 300, 240, 170);
    gt_capsule(h, W, 100, 720, 500, 720, 90);
    gt_rect(h, BR, 380, 620, 440, 820);
    gt_tee(h, 220, 1190);
    gt_cup(h, 300, 240);
    gt_circle(h, SA, 180, 420, 40);
}

static void reef3(gt_hole_t *h)
{
    gt_h_begin(h, N_("El ancla"), 2, 560, 1450);
    gt_rect(h, F, 170, 260, 390, 1410);
    gt_circle(h, F, 280, 250, 150);
    gt_pendulum(h, 280, 800, 92, 2.4f, 24, 0.5f, 0);
    gt_tee(h, 280, 1340);
    gt_cup(h, 280, 240);
    gt_circle(h, SA, 190, 1050, 32);
    gt_hill(h, 280, 520, 80, 9);
}

static void reef4(gt_hole_t *h)
{
    gt_h_begin(h, N_("Remolino"), 2, 600, 1300);
    gt_rect(h, F, 210, 680, 390, 1260);
    gt_circle(h, F, 300, 530, 260);
    gt_magnet(h, 300, 560, 190, 420);
    gt_hill(h, 300, 560, 150, -10);
    gt_rect(h, S, 290, 270, 310, 400);
    gt_tee(h, 300, 1190);
    gt_cup(h, 390, 340);
    gt_circle(h, W, 200, 420, 34);
}

static void reef5(gt_hole_t *h)
{
    gt_h_begin(h, N_("Cueva de coral"), 3, 600, 1450);
    gt_arc(h, F, 300, 1050, 180, 180, 360, 85, 14);
    gt_arc(h, F, 300, 690, 180, 0, 180, 85, 14);
    gt_rect(h, F, 30, 1050, 205, 1410);
    gt_capsule(h, F, 480, 690, 480, 1050, 85);
    gt_capsule(h, F, 120, 690, 120, 300, 85);
    gt_circle(h, F, 200, 260, 120);
    gt_box(h, RF, 300, 870, 120, 40, 0, 0);
    gt_tee(h, 120, 1340);
    gt_cup(h, 200, 240);
    gt_circle(h, SA, 300, 480, 30);
}

static void reef6(gt_hole_t *h)
{
    gt_h_begin(h, N_("Tesoro hundido"), 3, 600, 1700);
    const float p[] = { 440, 1640, 440, 1250, 160, 1000, 160, 700, 440, 450, 440, 260 };
    gt_path(h, F, 92, 6, p);
    gt_circle(h, F, 400, 240, 150);
    gt_capsule(h, W, 300, 1120, 480, 1250, 34);
    gt_slider(h, 90, 850, 230, 850, 26, 14, 2.4f, 0);
    int cur = gt_rect(h, BO, 230, 520, 380, 680);
    gt_boost(h, cur, 315);
    gt_pendulum(h, 400, 380, 80, 2.2f, 20, 0, 0);
    gt_tee(h, 440, 1580);
    gt_cup(h, 400, 230);
}

static const hole_fn REEF[] = { reef1, reef2, reef3, reef4, reef5, reef6 };

/* ==== the table ========================================================================================= */

static const struct {
    const hole_fn *fn;
    int n;
} COURSES[GT_COURSES] = {
    { BEACH, (int)(sizeof BEACH / sizeof BEACH[0]) },
    { CANDY, (int)(sizeof CANDY / sizeof CANDY[0]) },
    { JUNGLE, (int)(sizeof JUNGLE / sizeof JUNGLE[0]) },
    { SPACE, (int)(sizeof SPACE / sizeof SPACE[0]) },
    { FAIR, (int)(sizeof FAIR / sizeof FAIR[0]) },
    { REEF, (int)(sizeof REEF / sizeof REEF[0]) },
};

int gt_course_holes(int course)
{
    if (course < 0 || course >= GT_COURSES) return 0;
    return COURSES[course].n;
}

bool gt_hole_make(int course, int hole, gt_hole_t *out)
{
    if (course < 0 || course >= GT_COURSES || hole < 0 || hole >= COURSES[course].n) return false;
    out->theme = (uint8_t)course;
    out->index = (uint8_t)hole;
    COURSES[course].fn[hole](out);
    out->theme = (uint8_t)course;
    out->index = (uint8_t)hole;
    return true;
}

int gt_course_par(int course)
{
    static gt_hole_t tmp;
    int p = 0;
    for (int i = 0; i < gt_course_holes(course); i++) {
        if (gt_hole_make(course, i, &tmp)) p += tmp.par;
    }
    return p;
}
