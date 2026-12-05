/*
 * EXPLORADOR - a planet: a height map that tiles, with the ground's colours
 * already lit and the depth of its pools kept for the renderer (Corsario's
 * world, with land where Corsario had sea).
 *
 * 1024 x 1024 texels of RW_TEXM metres (2 km a side; the planet repeats, so
 * the drive never meets an edge), and five smaller levels for what is far
 * away. A texel is 32 bits: the height in sixteenths of a metre and whether
 * it is liquid in the high half; in the low half the ground's colour in
 * RGB565 (lit by the planet's sun, with the shadows the hills cast), or for
 * a pool its depth (RW_DEPTH) and a little noise (RW_NOISE), which the
 * renderer turns into the liquid's colour and its shimmer.
 *
 * Each planet has its light and its sky (moons, a ringed giant, a nebula),
 * its liquid (none, methane, acid), and its props: things the height map
 * cannot hold (a mushroom's cap stands over the ground, a crystal leans),
 * drawn as triangles near the camera.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define RW_LG       10
#define RW_N        (1 << RW_LG)
#define RW_TEXM     2.0f                    /* metres a texel at level 0 */
#define RW_SIZE     (RW_N * RW_TEXM)        /* the planet's side, metres */
#define RW_HU       16.0f                   /* height units a metre */
#define RW_LEVELS   6                       /* 1024 .. 32 texels a side */
#define RW_LIQUID   0x80000000u             /* the texel is liquid */
#define RW_HMASK    0x7FFFu

/* A liquid texel's low half: the depth in 32 steps (12 m * (d / 31)^2) and
 * six bits of noise */
#define RW_DEPTH(t) ((uint32_t)(t) & 31u)
#define RW_NOISE(t) (((uint32_t)(t) >> 5) & 63u)

/* Where texel (x, y) of a level of 2^lg a side is kept: in tiles of 8 x 8
 * (Planeo's measure: the samples of a line stay close in memory whichever
 * way it runs). x and y already wrapped. */
static inline uint32_t rvw_idx(uint32_t x, uint32_t y, int lg)
{
    return ((y >> 3) << (lg + 3)) | ((x >> 3) << 6) | ((y & 7) << 3) | (x & 7);
}

static inline int rvw_h(uint32_t t)         /* height units */
{
    return (int)((t >> 16) & RW_HMASK);
}

/* the planets: red rock desert by day, ice and methane under a ringed
 * giant, a night of giant mushrooms and acid, black rock and rivers of
 * lava, a white plain of crystals under two suns with little gravity */
enum { RW_OXIDO = 0, RW_ESCARCHA, RW_ESPORA, RW_BRASA, RW_PRISMA, RW_WORLDS };

/* something in the sky: a moon, a planet with rings */
typedef struct {
    float    az, el;            /* where, radians */
    float    r;                 /* its angular radius, radians */
    uint32_t col_a, col_b;      /* lit side, bands */
    int      bands;             /* stripes across it, 0 none */
    float    ring;              /* the ring's outer radius over r, 0 none */
    float    tilt;              /* the ring's tilt, radians */
    bool     glow;              /* a second sun: it gives light, with a halo */
} rw_body_t;

/* the props: drawn as meshes when near */
enum { RW_P_MUSHROOM = 0, RW_P_CRYSTAL, RW_P_SPIRE, RW_P_BOULDER, RW_P_KINDS };

typedef struct {
    float    x, y, z;           /* its foot, metres */
    float    yaw, size;
    uint8_t  kind, var;
} rw_prop_t;

#define RW_PROPS 3000

/* splits a job in two halves, one per core (aos_hal_worker_split); NULL or
 * false: the caller runs both */
typedef bool (*rw_split_fn)(void (*fn)(void *arg, int part), void *arg);

typedef struct {
    uint32_t *lev[RW_LEVELS];
    /* what making a planet needs for a while (3.5 MB), let go when it is made */
    void     *gen_hq, *gen_hh, *gen_kh, *gen_pat, *gen_warp, *gen_detail;
    int      kind;
    uint32_t seed;
    float    liquid;            /* the pools' level, metres (0: none) */
    float    hmax;              /* the highest texel, metres */
    float    sun[3];            /* towards the sun (or the moon), unit */
    bool     night;
    /* the look, 0xRRGGBB */
    uint32_t sky_top, sky_hor, fog, sun_col, cloud_lit, cloud_dark;
    uint32_t liq_shallow, liq_deep;
    bool     liq_glow;          /* the liquid gives light (acid) */
    float    clouds, cloud_z;   /* how much of the sky the clouds cover; their height */
    float    fog_near, fog_far; /* metres */
    bool     stars, nebula;
    uint32_t neb_a, neb_b;      /* the nebula's two colours */
    float    amb;               /* how much the sky lights what the sun does not */
    float    gravity;           /* m/s2: Prisma's is light, the rover flies off the crests */
    bool     embers;            /* sparks drifting in the air (Brasa) */
    rw_body_t body[3];
    int      nbody;
    /* where a drive starts: open ground, and a heading */
    float    start[2], start_yaw;
    rw_prop_t prop[RW_PROPS];
    int      nprop;
    uint32_t gen_ms[4];         /* heights, props + shadows, colours, levels */
    uint32_t gen_free_kb;       /* the PSRAM left while it was made (rvw_probe), KB */
} rw_world_t;

/* the app's: how much PSRAM is left, KB (asked while a planet is made, at its peak) */
extern uint32_t (*rvw_probe)(void);

bool  rvw_alloc(rw_world_t *w);
void  rvw_free(rw_world_t *w);
/* Makes the planet (a few seconds of both cores on the board; split may be
 * NULL). progress, if not NULL, goes 0..100 as it works. */
bool  rvw_generate(rw_world_t *w, int kind, uint32_t seed, rw_split_fn split, volatile int *progress);
/* The ground (or a pool's surface) under a point, metres */
float rvw_height(const rw_world_t *w, float x, float y);
/* whether a point is in a pool */
bool  rvw_liquid(const rw_world_t *w, float x, float y);
/* The cloud layer: 256 x 256 densities (0..255) of 16 m, tiling */
#define RW_CLOUD_LG   8
#define RW_CLOUD_M    16.0f
const uint8_t *rvw_clouds(void);
void  rvw_clouds_make(uint32_t seed, float cover);
void  rvw_clouds_free(void);

static inline float rvw_wrap(float v)
{
    while (v < 0) v += RW_SIZE;
    while (v >= RW_SIZE) v -= RW_SIZE;
    return v;
}

/* a difference of two coordinates on the torus, -SIZE/2..SIZE/2 */
static inline float rvw_d(float d)
{
    if (d > RW_SIZE * 0.5f) d -= RW_SIZE;
    if (d < -RW_SIZE * 0.5f) d += RW_SIZE;
    return d;
}
