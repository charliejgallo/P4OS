/*
 * PUENTES - the thirty levels, six in each of five places
 *
 * Every one was passed by a bridge of tools/pu_test.c within its budget
 * (the README says how), and the stars are set against what those cost.
 */
#include "pu_level.h"
#ifndef PU_HOST
#include "aos_i18n.h"
#endif

#ifndef N_
#define N_(s) s
#endif

#define R   PU_M(PU_ROAD)
#define W   PU_M(PU_WOOD)
#define S   PU_M(PU_STEEL)
#define C   PU_M(PU_CABLE)
#define HY  PU_M(PU_HYD)
#define NOA .anch = { { 127, 0 } }
#define ANCH(...) .anch = { __VA_ARGS__, { 127, 0 } }
#define CAR   PU_V_CAR
#define TRUCK PU_V_TRUCK
#define BUS   PU_V_BUS
#define LOCO  PU_V_LOCO
#define WAGON PU_V_WAGON

const char *const PU_WORLD_NAME[PU_WORLDS] = {
    N_("El valle"), N_("El cañón"), N_("El puerto"), N_("La montaña"), N_("La llanura"),
};

const pu_level_t PU_LEVEL[PU_LEVELS] = {
    /* ---- the valley: a river between green banks ---- */
    { .name = N_("El arroyo"), .world = 0, .span = 6, .floor = -5, .water = -3, .ymin = -4, .ymax = 6,
      .mats = R | W, .veh = { CAR }, NOA, .budget = 4000, .star2 = 3400, .star3 = 2900 },
    { .name = N_("Triángulos"), .world = 0, .span = 10, .floor = -6, .water = -4, .ymin = -5, .ymax = 7,
      .mats = R | W, .veh = { CAR }, NOA, .budget = 7200, .star2 = 6100, .star3 = 5300 },
    { .name = N_("Desde abajo"), .world = 0, .span = 12, .floor = -7, .water = -5, .ymin = -5, .ymax = 7,
      .mats = R | W, .veh = { CAR }, ANCH({ 0, -6 }, { 24, -6 }), .budget = 9200, .star2 = 7900, .star3 = 6800 },
    { .name = N_("La isla"), .world = 0, .span = 18, .floor = -7, .water = -5, .ymin = -5, .ymax = 7,
      .mats = R | W | S, .veh = { CAR }, .pillar = { { 9, -2 } }, NOA,
      .budget = 13300, .star2 = 11300, .star3 = 9800 },
    { .name = N_("Dos autos"), .world = 0, .span = 12, .floor = -6, .water = -4, .ymin = -5, .ymax = 7,
      .mats = R | W | S, .veh = { CAR, CAR }, NOA, .budget = 9500, .star2 = 8100, .star3 = 7000 },
    { .name = N_("El camión"), .world = 0, .span = 12, .floor = -7, .water = -5, .ymin = -6, .ymax = 7,
      .mats = R | W | S, .veh = { TRUCK }, ANCH({ 0, -6 }, { 24, -6 }), .budget = 16900, .star2 = 14400, .star3 = 12500 },

    /* ---- the canyon: red rock, dry and deep ---- */
    { .name = N_("La grieta"), .world = 1, .span = 8, .floor = -16, .water = -100, .ymin = -8, .ymax = 7,
      .mats = R | W | S, .veh = { CAR }, NOA, .budget = 5200, .star2 = 4400, .star3 = 3800 },
    { .name = N_("El escalón"), .world = 1, .span = 12, .yr = 2, .floor = -16, .water = -100, .ymin = -8, .ymax = 8,
      .mats = R | W | S, .veh = { CAR }, NOA, .budget = 14200, .star2 = 12100, .star3 = 10500 },
    { .name = N_("Colgante"), .world = 1, .span = 20, .floor = -18, .water = -100, .ymin = -8, .ymax = 9,
      .mats = R | W | C, .veh = { CAR }, ANCH({ -2, 14 }, { 42, 14 }), .budget = 23100, .star2 = 19700, .star3 = 17100 },
    { .name = N_("El pilar"), .world = 1, .span = 24, .floor = -18, .water = -100, .ymin = -8, .ymax = 8,
      .mats = R | W | S, .veh = { CAR }, .pillar = { { 12, 0 } }, NOA,
      .budget = 19600, .star2 = 16700, .star3 = 14500 },
    { .name = N_("Ida y vuelta"), .world = 1, .span = 14, .floor = -16, .water = -100, .ymin = -8, .ymax = 8,
      .flags = PU_LF_BACK, .mats = R | W | S, .veh = { CAR, CAR }, NOA, .budget = 12200, .star2 = 10400, .star3 = 9000 },
    { .name = N_("El gran cañón"), .world = 1, .span = 26, .floor = -20, .water = -100, .ymin = -8, .ymax = 10,
      .mats = R | W | S | C, .veh = { TRUCK }, ANCH({ -2, 16 }, { 54, 16 }), .budget = 36800, .star2 = 31300, .star3 = 27200 },

    /* ---- the port: the sea, and boats that come through ---- */
    { .name = N_("El muelle"), .world = 2, .span = 10, .floor = -8, .water = -3, .ymin = -6, .ymax = 7,
      .mats = R | W | S, .veh = { CAR }, .mast = 4, .chan = 5, NOA, .budget = 7500, .star2 = 6400, .star3 = 5500 },
    { .name = N_("El velero"), .world = 2, .span = 12, .floor = -8, .water = -3, .ymin = -6, .ymax = 8,
      .mats = R | W | S | C, .veh = { CAR }, .mast = 7, .chan = 6, NOA, .budget = 9800, .star2 = 8300, .star3 = 7200 },
    { .name = N_("El levadizo"), .world = 2, .span = 12, .floor = -8, .water = -2, .ymin = -6, .ymax = 10,
      .flags = PU_LF_NO_RIGHT, .mats = R | W | S | C | HY, .veh = { CAR }, .mast = 16, .chan = 10,
      ANCH({ -2, 16 }), .budget = 17300, .star2 = 14800, .star3 = 12800 },
    { .name = N_("El colectivo"), .world = 2, .span = 16, .floor = -8, .water = -3, .ymin = -6, .ymax = 8,
      .mats = R | W | S, .veh = { BUS }, .pillar = { { 8, -3 } }, NOA, .budget = 15700, .star2 = 13400, .star3 = 11600 },
    { .name = N_("El carguero"), .world = 2, .span = 12, .floor = -8, .water = -2, .ymin = -6, .ymax = 11,
      .flags = PU_LF_NO_RIGHT, .mats = R | W | S | C | HY, .veh = { CAR, CAR }, .mast = 18, .chan = 10,
      ANCH({ -2, 16 }), .budget = 16400, .star2 = 14000, .star3 = 12100 },
    { .name = N_("La bahía"), .world = 2, .span = 24, .floor = -9, .water = -3, .ymin = -7, .ymax = 8,
      .mats = R | W | S, .veh = { CAR, CAR }, .mast = 4, .chan = 12, .pillar = { { 6, -1 }, { 18, -1 } }, NOA,
      .budget = 18400, .star2 = 15700, .star3 = 13600 },

    /* ---- the mountain: snow, ice and wind ---- */
    { .name = N_("Primera nevada"), .world = 3, .span = 10, .floor = -9, .water = -6, .ymin = -6, .ymax = 7,
      .mats = R | W | S, .veh = { CAR }, .snow = 1, NOA, .budget = 7500, .star2 = 6400, .star3 = 5500 },
    { .name = N_("Ventisca"), .world = 3, .span = 14, .floor = -10, .water = -7, .ymin = -6, .ymax = 8,
      .mats = R | W | S, .veh = { CAR }, .wind = 2, NOA, .budget = 11300, .star2 = 9600, .star3 = 8300 },
    { .name = N_("Cuesta helada"), .world = 3, .span = 12, .yr = 2, .floor = -10, .water = -7, .ymin = -6, .ymax = 8,
      .mats = R | W | S, .veh = { CAR }, .snow = 1, NOA, .budget = 14500, .star2 = 12400, .star3 = 10700 },
    { .name = N_("La cumbre"), .world = 3, .span = 20, .floor = -14, .water = -100, .ymin = -8, .ymax = 10,
      .mats = R | W | S | C, .veh = { CAR }, .wind = 2, ANCH({ -2, 14 }, { 42, 14 }),
      .budget = 23100, .star2 = 19700, .star3 = 17100 },
    { .name = N_("El quitanieves"), .world = 3, .span = 14, .floor = -10, .water = -7, .ymin = -7, .ymax = 8,
      .mats = R | W | S, .veh = { TRUCK }, .snow = 1, ANCH({ 0, -6 }, { 28, -6 }),
      .budget = 18700, .star2 = 15900, .star3 = 13800 },
    { .name = N_("Tormenta"), .world = 3, .span = 22, .floor = -12, .water = -8, .ymin = -7, .ymax = 9,
      .mats = R | W | S | C, .veh = { BUS }, .snow = 1, .wind = 3, .pillar = { { 11, -2 } }, NOA,
      .budget = 22300, .star2 = 19000, .star3 = 16500 },

    /* ---- the plains: the railway ---- */
    { .name = N_("La trocha"), .world = 4, .span = 10, .floor = -7, .water = -5, .ymin = -6, .ymax = 7,
      .mats = R | W | S, .veh = { LOCO, WAGON }, NOA, .budget = 12700, .star2 = 10900, .star3 = 9400 },
    { .name = N_("El viaducto"), .world = 4, .span = 18, .floor = -10, .water = -7, .ymin = -7, .ymax = 8,
      .mats = R | W | S, .veh = { LOCO, WAGON, WAGON }, .pillar = { { 9, -2 } }, NOA,
      .budget = 23700, .star2 = 20200, .star3 = 17500 },
    { .name = N_("Carga pesada"), .world = 4, .span = 14, .floor = -9, .water = -6, .ymin = -7, .ymax = 8,
      .flags = PU_LF_HEAVY, .mats = R | W | S, .veh = { LOCO, WAGON }, ANCH({ 0, -6 }, { 28, -6 }),
      .budget = 17100, .star2 = 14500, .star3 = 12600 },
    { .name = N_("El río ancho"), .world = 4, .span = 28, .floor = -9, .water = -5, .ymin = -7, .ymax = 8,
      .mats = R | W | S, .veh = { LOCO, WAGON }, .pillar = { { 9, -2 }, { 19, -2 } }, NOA,
      .budget = 31500, .star2 = 26800, .star3 = 23300 },
    { .name = N_("Ventarrón"), .world = 4, .span = 16, .floor = -10, .water = -7, .ymin = -7, .ymax = 8,
      .mats = R | W | S | C, .veh = { LOCO, WAGON }, .wind = 3, NOA, .budget = 26800, .star2 = 22800, .star3 = 19800 },
    { .name = N_("El último puente"), .world = 4, .span = 30, .floor = -10, .water = -4, .ymin = -7, .ymax = 11,
      .mats = R | W | S | C, .veh = { LOCO, WAGON, WAGON }, .mast = 4, .chan = 15, .pillar = { { 7, -2 }, { 23, -2 } },
      ANCH({ -2, 18 }, { 62, 18 }), .budget = 35400, .star2 = 30200, .star3 = 26200 },
};
