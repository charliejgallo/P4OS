/*
 * PUENTES - the levels: the gap, its banks, the anchors, what has to cross.
 *
 * The world is in metres, y up. The left bank's road is at y = 0 and ends at
 * x = 0; the right bank's at y = yr, from x = span. Grid positions (the
 * anchors, the player's joints) are in half metres. No HAL here: the Mac's
 * test (tools/pu_test.c) builds every level with the same code.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define PU_WORLDS       5
#define PU_PER_WORLD    6
#define PU_LEVELS       (PU_WORLDS * PU_PER_WORLD)

enum { PU_ROAD = 0, PU_WOOD, PU_STEEL, PU_CABLE, PU_HYD, PU_MATS };
#define PU_M(m) (1u << (m))

enum {
    PU_V_NONE = 0,
    PU_V_CAR,
    PU_V_TRUCK,
    PU_V_BUS,
    PU_V_LOCO,
    PU_V_WAGON,
    PU_V_KINDS
};

/* level flags */
#define PU_LF_NO_RIGHT 0x01     /* no anchor at the right bank's edge: a leaf rests on it */
#define PU_LF_BACK     0x02     /* the second vehicle comes from the right */
#define PU_LF_HEAVY    0x04     /* the wagons are loaded (twice the mass) */

#define PU_MAX_ANCH    12
#define PU_MAX_PILLARS 2
#define PU_TER_PTS     16

typedef struct {
    const char *name;           /* N_() */
    uint8_t world;
    int8_t  span;               /* m */
    int8_t  yr;                 /* the right road's height, m */
    int8_t  floor;              /* the bottom of the gap, m */
    int8_t  water;              /* the water's level, m; -100: dry */
    int8_t  ymin, ymax;         /* where joints may go, m */
    uint8_t flags;
    uint8_t mats;               /* PU_M() of the materials offered */
    uint8_t veh[4];             /* PU_V_*, in the order they leave */
    uint8_t mast;               /* a boat comes through: its mast's top over the water, half metres; 0: none */
    int8_t  chan;               /* ... through the channel centred here, m */
    uint8_t wind;               /* 0..3 */
    uint8_t snow;               /* 0/1 */
    int8_t  pillar[PU_MAX_PILLARS][2]; /* a rock in the gap: centre x, top y (m); 0,0: none */
    int8_t  anch[PU_MAX_ANCH][2];      /* more anchors, half metres; ends at 127 */
    int32_t budget, star2, star3;      /* $: within the budget one star, two, three */
} pu_level_t;

extern const pu_level_t PU_LEVEL[PU_LEVELS];
extern const char *const PU_WORLD_NAME[PU_WORLDS];   /* N_() */

/* A bank or a pillar as a polygon, counter-clockwise, in metres */
typedef struct {
    int   n;
    float x[PU_TER_PTS], y[PU_TER_PTS];
    float x0, y0, x1, y1;       /* its box */
} pu_poly_t;

typedef struct {
    int       npoly;
    pu_poly_t poly[3 + PU_MAX_PILLARS];
    /* the anchors, half metres */
    int       nanch;
    int16_t   ax[PU_MAX_ANCH + 4], ay[PU_MAX_ANCH + 4];
} pu_terrain_t;

void pu_terrain_build(const pu_level_t *L, pu_terrain_t *t);
/* Inside some bank or pillar (strictly, by more than eps metres)? */
bool pu_terrain_inside(const pu_terrain_t *t, float x, float y, float eps);
/* The ground's top at x (the highest surface under y_from), or -1000 */
float pu_terrain_top(const pu_terrain_t *t, float x, float y_from);
