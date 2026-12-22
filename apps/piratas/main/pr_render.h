/*
 * CORSARIO - the 3D: the islands and the sea in columns, the sky, the clouds.
 *
 * Planeo's renderer, with the sea made of waves. A column of the frame is a
 * slice of the world marched from near to far (lines of equal depth, all
 * columns at once), each sample's height projected and drawn from where the
 * column was left up to it - the "voxel space" way. A water sample's height
 * is the sea's level and the waves under it (pr_sea), so the swell of a
 * storm hides what is behind its crests; its colour comes from a small
 * palette made each frame (the depth, how much of the sky the facet
 * mirrors, the foam), the land's from the map.
 *
 * The camera never rolls: the ship does, and the horizon stays level. So
 * the frame is drawn straight into the output (Planeo drew a bigger upright
 * picture and turned it), and looking up or down only moves the horizon.
 *
 * Every pass is split in two: the columns' halves for the ground and the
 * sky, the rows' for what is drawn over it (the ships, the smoke, the
 * marks). With prr_set_split() the halves go to both cores.
 *
 * The ground pass leaves, per column, where the world had covered it at a
 * few depths (prr_occ): a ship behind an island, or behind a wave's crest
 * near the camera, is hidden there.
 *
 * RGB565 in LVGL's byte order (little-endian), as the canvas and the panel.
 */
#pragma once

#include "pr_sea.h"
#include "pr_world.h"

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    float x, y, z;              /* the eye, metres (x east, y north, z up) */
    float yaw;                  /* radians, 0 looking along +x, counter-clockwise */
    float pitch;                /* radians, up + */
    float tanfov;               /* tan of half the horizontal field of view */
    float time;                 /* seconds: the waves, the foam, the clouds' drift */
    float flash;                /* a lightning's light, 0..1 */
} pr_cam_t;

/* How a point of the world lands on the frame; filled by prr_setup */
typedef struct {
    float cx, cy, cz;           /* the eye */
    float fx, fy, rx, ry;       /* forward and right, on the ground */
    float f;                    /* focal length, pixels */
    float hor;                  /* the horizon's row */
    float cxo;                  /* the frame's centre column */
    int   W, H;
    int   step;                 /* 2: the world and the clouds in pairs of columns (over 512 wide) */
} pr_proj_t;

typedef struct {
    uint32_t us_pre, us_ground, us_over, us_total;
    uint32_t us_gnd_cpu, us_sky_cpu;   /* the world's and the sky's work, both cores summed */   /* pre: the sea's tables, the palette, the lines */
    uint32_t samples, spans, lines, water;
} pr_prof_t;

/* Something drawn over the world, a band of rows at a time */
/* What a frame has to make before anything is drawn over the world: it
 * runs on the first core while the other is already at the world */
typedef void (*pr_prep_fn)(void *arg);
typedef void (*pr_over_fn)(void *arg, uint16_t *out, int W, int H, int y0, int y1);

#define PR_SLICES 12

/* How a frame is drawn, for the bench (Explorador's, rv_render.h): 0 is the
 * engine as it was in the 0.41.0 */
enum {
    PRR_RUNS  = 1,              /* a texel worked out once for the columns in a row that see it, no line nobody can see */
    PRR_BESIDE = 2,             /* 'prep' beside the world, not before it */
    PRR_FAST = 4,               /* the columns' heights in internal RAM (2.5 KB) */
    PRR_EVERY = 16,             /* every column of the world, in the frames that take them in pairs (another picture) */
};
extern int prr_mode;

bool prr_init(int maxW, int maxH);
void prr_free(void);
void prr_set_split(pw_split_fn split);

void prr_setup(const pr_cam_t *cam, int W, int H, pr_proj_t *p);
/* A point of the world on the frame: false if behind or too near; *depth
 * metres along the view */
bool prr_project(const pr_proj_t *p, float x, float y, float z, float *sx, float *sy, float *depth);

void prr_frame(const pw_world_t *w, ps_sea_t *sea, const pr_cam_t *cam, const pr_proj_t *p, uint16_t *out,
               pr_prep_fn prep, void *prep_arg, pr_over_fn over, void *over_arg, pr_prof_t *prof);

/* After prr_frame's ground pass: the rows from which down a column was
 * covered by what is nearer than slice k (prr_occ_slice of a depth: the
 * deepest slice nearer than it, -1 for none) */
/* the first core's share of the world's pass (0) and of what goes over it
 * (1), as balanced now */
float          prr_share(int pass);
int            prr_occ_slice(float depth);
const int16_t *prr_occ(int k);

/* The order of n things far first by their depth (a float every 'stride'
 * bytes from 'depth'), stable: two passes of a radix sort over 16-bit keys
 * (3 cm). The worker's only (its scratch is static); n <= PR_ORDER_MAX. The
 * insertion sorts it replaced moved whole triangles and grew with n^2. */
#define PR_ORDER_MAX 1024
void prr_order_far(const void *depth, int stride, int n, uint16_t *ord);

/* 565 helpers */
static inline uint16_t prr_565(uint32_t rgb)
{
    return (uint16_t)(((rgb >> 8) & 0xF800) | ((rgb >> 5) & 0x07E0) | ((rgb >> 3) & 0x001F));
}

/* d towards s by a32/32 */
static inline uint16_t prr_blend(uint16_t d, uint16_t s, int a32)
{
    uint32_t dd = (d | ((uint32_t)d << 16)) & 0x07E0F81Fu;
    uint32_t ss = (s | ((uint32_t)s << 16)) & 0x07E0F81Fu;
    uint32_t r = (dd + (((ss - dd) * (uint32_t)a32) >> 5)) & 0x07E0F81Fu;
    return (uint16_t)(r | (r >> 16));
}

/* the time, microseconds (the HAL's clock, or the Mac's in the bench) */
uint32_t prr_now_us(void);
