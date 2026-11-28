/*
 * CORSARIO - the sea's waves: four trains of waves (two long swells along
 * the wind, two shorter across it), each a sharpened sine (crests pointed,
 * troughs flat) that travels at its own speed. Their wave numbers are whole
 * cycles across the world, so the sea tiles as the land does.
 *
 * The ship floats on prs_height(). The renderer never calls a sine: a line
 * of equal depth crosses each train with a phase that grows by the same
 * step from column to column, so each sample adds four steps and reads four
 * small tables made once a frame (prs_frame), which hold the height and the
 * slope along the camera's view packed in one word: the slope says how much
 * of the sky a facet mirrors.
 */
#pragma once

#include "pr_world.h"

#include <stdbool.h>
#include <stdint.h>

#define PS_COMP     4
#define PS_SETS     4           /* the tables at four distances: the short waves fade far away */
#define PS_LUT      256
#define PS_HBIAS    1024        /* each table's height bias, units */
#define PS_SBIAS    1024        /* ... and its slope's, 1/256 */

typedef struct {
    int   nx[PS_COMP], ny[PS_COMP];   /* cycles across the world */
    float amp[PS_COMP];               /* metres */
    float omega[PS_COMP];             /* radians a second */
    float ph0[PS_COMP];               /* cycles */
    float kx[PS_COMP], ky[PS_COMP];   /* radians a metre */
    float t;                          /* the time of the tables */
    /* the frame's tables: height | slope << 16, biased */
    uint32_t lut[PS_SETS][PS_COMP * PS_LUT];
} ps_sea_t;

void  prs_setup(ps_sea_t *s, const pw_world_t *w);
/* The sea's height over its level at (x, y), metres, at time t */
float prs_height(const ps_sea_t *s, float x, float y, float t);
/* The tables for a frame at time t, the camera looking along (fx, fy) */
void  prs_frame(ps_sea_t *s, float t, float fx, float fy);
/* A line from (x, y) stepping (dx, dy) metres a column: the start phases
 * and the steps, 32-bit cycles */
void  prs_line(const ps_sea_t *s, float x, float y, float dx, float dy, uint32_t ph[PS_COMP], int32_t dph[PS_COMP]);
/* The wind at time t: where it blows towards (radians) and how hard (m/s),
 * the world's own with its gusts and a slow swing */
void  prs_wind(const pw_world_t *w, float t, float *dir, float *speed);
