/*
 * GOLFITO - the six courses' looks: colours, walls, hazard, ground.
 */
#pragma once

#include <stdint.h>

enum { GT_TH_BEACH = 0, GT_TH_CANDY, GT_TH_JUNGLE, GT_TH_SPACE, GT_TH_FAIR, GT_TH_REEF, GT_TH_COUNT };

enum { GT_WS_BAMBOO = 0, GT_WS_CANDY, GT_WS_STONE, GT_WS_METAL, GT_WS_FAIR, GT_WS_CORAL };

typedef struct {
    const char *name;           /* N_() */
    const char *tag;            /* one line under the name, N_() */
    uint32_t turf[2];           /* the green's two mown stripes */
    uint32_t turf_fleck;        /* the grain */
    uint8_t  wall_style;
    uint32_t wall[4];           /* light, mid, dark, accent */
    float    wall_h;            /* height of a wall, units */
    uint32_t haz[3];            /* deep, shallow, foam */
    uint32_t sand[2];
    uint32_t ice[2];
    uint32_t paint[2];
    uint32_t bg[4];
    float    bg_h;              /* the ground around, below the green */
    uint32_t accent[3];         /* lights, pads, portals */
    uint32_t flag;
    uint32_t ui[3];             /* menus: top, bottom, text-on */
    uint32_t ball;              /* one player's ball */
} gt_theme_t;

extern const gt_theme_t gt_themes[GT_TH_COUNT];
