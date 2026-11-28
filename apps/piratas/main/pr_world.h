/*
 * CORSARIO - a world: an archipelago in a height map that tiles, with the
 * land's colours already lit and the sea's depth kept for the renderer.
 *
 * 1024 x 1024 texels of PW_TEXM metres (2 km a side; the world repeats, so
 * the sea never meets an edge), and five smaller levels for what is far
 * away. A texel is 32 bits: the height in sixteenths of a metre and whether
 * it is water in the high half; in the low half the land's colour in RGB565
 * (lit by the world's sun, with the shadows the hills cast), or for the
 * water its depth (PW_DEPTH) and a little noise (PW_NOISE), which the
 * renderer turns into the sea's colour, its foam and its waves.
 *
 * Five worlds, each with its own weather and light: the Caribbean at noon,
 * a volcano's reefs at dusk, a sea of fog by moonlight, a storm, and the
 * ice of the north in the morning. Each has its ports (a pier, houses, a
 * lighthouse), where the missions start and end and the ship is mended.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define PW_LG       10
#define PW_N        (1 << PW_LG)
#define PW_TEXM     2.0f                    /* metres a texel at level 0 */
#define PW_SIZE     (PW_N * PW_TEXM)        /* the world's side, metres */
#define PW_HU       16.0f                   /* height units a metre */
#define PW_LEVELS   6                       /* 1024 .. 32 texels a side */
#define PW_WATER    0x80000000u             /* the texel is water */
#define PW_HMASK    0x7FFFu

/* A water texel's low half: the depth in 32 steps (25 m * (d / 31)^2, fine
 * near the shore where the foam is) and six bits of noise */
#define PW_DEPTH(t) ((uint32_t)(t) & 31u)
#define PW_NOISE(t) (((uint32_t)(t) >> 5) & 63u)
#define PW_DEPTH_M(d) (25.0f * (float)(d) * (float)(d) / 961.0f)

/* Where texel (x, y) of a level of 2^lg a side is kept: in tiles of 8 x 8
 * (256 bytes), row after row of tiles, so the samples a line of the
 * renderer takes stay close in memory whichever way it runs (Planeo's
 * measure: a plain row order made every sample of a line looking north or
 * south a miss in the cache). x and y already wrapped. */
static inline uint32_t prw_idx(uint32_t x, uint32_t y, int lg)
{
    return ((y >> 3) << (lg + 3)) | ((x >> 3) << 6) | ((y & 7) << 3) | (x & 7);
}

static inline int prw_h(uint32_t t)         /* height units */
{
    return (int)((t >> 16) & PW_HMASK);
}

enum { PW_CARIBE = 0, PW_VOLCAN, PW_NIEBLA, PW_TORMENTA, PW_HIELO, PW_WORLDS };

#define PW_PORTS 3

typedef struct {
    float x, y;                 /* the pier's end, in the water, metres */
    float yaw;                  /* from the land out to sea */
    float lx, ly;               /* the lighthouse */
} pw_port_t;

/* splits a job in two halves, one per core (aos_hal_worker_split); NULL or
 * false: the caller runs both */
typedef bool (*pw_split_fn)(void (*fn)(void *arg, int part), void *arg);

typedef struct {
    uint32_t *lev[PW_LEVELS];
    /* what making a world needs for a while (3.5 MB): the first world's
     * taken with the levels, the biggest first, let go when the world is
     * made (Planeo's lesson of 0.34.1: asked for only then, the 2 MB did
     * not fit in a PSRAM left in pieces) */
    void     *gen_hq, *gen_hh, *gen_kh, *gen_pat, *gen_warp, *gen_detail;
    int      kind;
    uint32_t seed;
    float    water;             /* the sea's level, metres */
    float    hmax;              /* the highest texel, metres */
    float    sun[3];            /* towards the sun (or the moon), unit */
    bool     night;             /* a moon instead of a sun */
    /* the look, 0xRRGGBB */
    uint32_t sky_top, sky_hor, fog, sun_col, cloud_lit, cloud_dark;
    uint32_t sea_shallow, sea_deep, foam;
    float    clouds, cloud_z;   /* how much of the sky the clouds cover; their height */
    float    fog_near, fog_far; /* metres */
    bool     stars, rain, lightning;
    /* the weather the ship feels */
    float    wind_dir;          /* where the wind blows towards, radians */
    float    wind;              /* m/s */
    float    gust;              /* how much it varies, 0..1 */
    float    wave_amp;          /* the swell's height, metres (crest over the mean) */
    float    wave_len;          /* its length, metres */
    float    whitecaps;         /* 0..1: how much of the crests foam */
    /* where a free voyage starts: open water near a port, and a heading */
    float    start[2], start_yaw;
    pw_port_t port[PW_PORTS];
    int      nport;
    uint32_t gen_ms[4];         /* heights, trees + ports + shadows, colours, levels */
} pw_world_t;

bool  prw_alloc(pw_world_t *w);
void  prw_free(pw_world_t *w);
/* Makes the world (a few seconds of both cores on the board; split may be
 * NULL). progress, if not NULL, goes 0..100 as it works. */
bool  prw_generate(pw_world_t *w, int kind, uint32_t seed, pw_split_fn split, volatile int *progress);
/* The ground (or the water's level) under a point, metres */
float prw_height(const pw_world_t *w, float x, float y);
/* The sea's depth under a point, metres; 0 on land */
float prw_depth(const pw_world_t *w, float x, float y);
/* The cloud layer: 256 x 256 densities (0..255) of 16 m, tiling */
#define PW_CLOUD_LG   8
#define PW_CLOUD_M    16.0f
const uint8_t *prw_clouds(void);
void  prw_clouds_make(uint32_t seed, float cover);
void  prw_clouds_free(void);

static inline float prw_wrap(float v)
{
    while (v < 0) v += PW_SIZE;
    while (v >= PW_SIZE) v -= PW_SIZE;
    return v;
}

/* a difference of two coordinates on the torus, -SIZE/2..SIZE/2 */
static inline float prw_d(float d)
{
    if (d > PW_SIZE * 0.5f) d -= PW_SIZE;
    if (d < -PW_SIZE * 0.5f) d += PW_SIZE;
    return d;
}
