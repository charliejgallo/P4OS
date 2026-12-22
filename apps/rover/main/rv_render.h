/*
 * EXPLORADOR - the 3D: the ground and its pools in columns, the sky, its moons.
 *
 * Corsario's renderer (Planeo's, with the sea taken out again). A column of
 * the frame is a slice of the planet marched from near to far (lines of
 * equal depth, all columns at once), each sample's height projected and
 * drawn from where the column was left up to it - the "voxel space" way. A
 * pool's colour comes from a small palette made each frame (its depth, how
 * much of the sky it mirrors, a shimmer that runs across it), the ground's
 * from the map.
 *
 * The camera never rolls: the rover does, and the horizon stays level. So
 * the frame is drawn straight into the output, and looking up or down only
 * moves the horizon.
 *
 * Every pass is split in two: the columns' halves for the ground and the
 * sky, the rows' for what is drawn over it (the rover, the creatures, the
 * props, the shots). With rvr_set_split() the halves go to both cores.
 *
 * The ground pass leaves, per column, where the planet had covered it at a
 * few depths (rvr_occ): a spider behind a hill is hidden there.
 *
 * RGB565 in LVGL's byte order (little-endian), as the canvas and the panel.
 */
#pragma once

#include "rv_world.h"
#include "rv_world.h"

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    float x, y, z;              /* the eye, metres (x east, y north, z up) */
    float yaw;                  /* radians, 0 looking along +x, counter-clockwise */
    float pitch;                /* radians, up + */
    float tanfov;               /* tan of half the horizontal field of view */
    float time;                 /* seconds: the shimmer, the clouds' drift */
    float flash;                /* a blast's light, 0..1 */
} rv_cam_t;

/* How a point of the world lands on the frame; filled by rvr_setup */
typedef struct {
    float cx, cy, cz;           /* the eye */
    float fx, fy, rx, ry;       /* forward and right, on the ground */
    float f;                    /* focal length, pixels */
    float hor;                  /* the horizon's row */
    float cxo;                  /* the frame's centre column */
    int   W, H;
    int   step;                 /* columns drawn alike by the ground and the clouds: 2 over 512 wide */
} rv_proj_t;

typedef struct {
    uint32_t us_pre, us_ground, us_over, us_total;
    uint32_t us_gnd_cpu, us_sky_cpu;   /* the ground's and the sky's work, both cores summed */
    uint32_t samples, spans, lines, water;
} rv_prof_t;

/* Something drawn over the world, a band of rows at a time */
typedef void (*rv_over_fn)(void *arg, uint16_t *out, int W, int H, int y0, int y1);

/* What the frame needs made before 'over' and the ground does not: one core
 * makes it while the other begins with the ground */
typedef void (*rv_prep_fn)(void *arg);

/* How a frame is drawn; the picture is the same in every one of them. For
 * the bench: 0 is the engine as it was in the 0.41.0 */
enum {
    RVR_FAST   = 1,             /* the columns' state in internal RAM */
    RVR_BESIDE = 2,             /* 'prep' beside the ground, not before it */
    RVR_RUNS   = 4,             /* a texel worked out once for all the columns in a row that see it */
    RVR_EVERY  = 16,            /* every column of the ground, in the frames that take them in pairs (another picture) */
    RVR_PROBE  = 8,             /* before the frame, its ground timed on this core alone (rvr_probe) */
};
extern int rvr_mode;

/* RVR_PROBE's times, microseconds, the best of three: the ground of the
 * whole frame on one core as it is drawn; again at once, so that what the
 * second level of cache can hold is there; with its pixels written to a
 * line of internal RAM instead of the frame; and with every column covered,
 * the loop with nothing to draw */
enum { RVR_P_PLAIN = 0, RVR_P_AGAIN, RVR_P_NOWRITE, RVR_P_COVERED, RVR_P_N };
extern uint32_t rvr_probe[RVR_P_N];

#define RV_SLICES 12

bool rvr_init(int maxW, int maxH);
void rvr_free(void);
void rvr_set_split(rw_split_fn split);

void rvr_setup(const rv_cam_t *cam, int W, int H, rv_proj_t *p);
/* A point of the world on the frame: false if behind or too near; *depth
 * metres along the view */
bool rvr_project(const rv_proj_t *p, float x, float y, float z, float *sx, float *sy, float *depth);

void rvr_frame(const rw_world_t *w, const rv_cam_t *cam, const rv_proj_t *p, uint16_t *out, rv_prep_fn prep,
               void *prep_arg, rv_over_fn over, void *over_arg, rv_prof_t *prof);

/* After rvr_frame's ground pass: the rows from which down a column was
 * covered by what is nearer than slice k (rvr_occ_slice of a depth: the
 * deepest slice nearer than it, -1 for none) */
/* the first core's share of the world's pass (0) and of what goes over it
 * (1), as balanced now */
float          rvr_share(int pass);
int            rvr_occ_slice(float depth);
const int16_t *rvr_occ(int k);

/* The order of n things far first by their depth (a float every 'stride'
 * bytes from 'depth'), stable: two passes of a radix sort over 16-bit keys
 * (3 cm). The worker's only (its scratch is static); n <= RV_ORDER_MAX. Every
 * triangle of the frame goes through one sort, so things in front of each
 * other are right whatever they belong to. */
#define RV_ORDER_MAX 6144
void rvr_order_far(const void *depth, int stride, int n, uint16_t *ord);

/* 565 helpers */
static inline uint16_t rvr_565(uint32_t rgb)
{
    return (uint16_t)(((rgb >> 8) & 0xF800) | ((rgb >> 5) & 0x07E0) | ((rgb >> 3) & 0x001F));
}

/* d towards s by a32/32 */
static inline uint16_t rvr_blend(uint16_t d, uint16_t s, int a32)
{
    uint32_t dd = (d | ((uint32_t)d << 16)) & 0x07E0F81Fu;
    uint32_t ss = (s | ((uint32_t)s << 16)) & 0x07E0F81Fu;
    uint32_t r = (dd + (((ss - dd) * (uint32_t)a32) >> 5)) & 0x07E0F81Fu;
    return (uint16_t)(r | (r >> 16));
}

/* the time, microseconds (the HAL's clock, or the Mac's in the bench) */
uint32_t rvr_now_us(void);

/* A sine from a table of 1024 (made by rvr_init): the frame's animations
 * take no sine from libm (Corsario's lesson on the board) */
extern float rvr_sin_tab[1024];
static inline float rvr_sin(float a)
{
    int i = (int)(a * (1024.0f / 6.2831853f) + 1048576.5f);
    return rvr_sin_tab[i & 1023];
}
static inline float rvr_cos(float a)
{
    return rvr_sin(a + 1.5707963f);
}
