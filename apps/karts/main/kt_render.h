/*
 * KARTS - the 3D: polygons with textures, drawn in bands.
 *
 * A frame is one view or two (the split screen). Each view has a list of
 * pieces (the world's, already in the world's space, and the meshes, each
 * with its place). ktr_frame() goes over it twice, both times on both cores,
 * which take work from a counter so neither waits for the other:
 *
 *   1. the geometry: each piece's vertices onto the view, its triangles
 *      culled and cut at the near plane, and the world's left ready to draw;
 *   2. the bands: strips of KT_BAND rows. A core takes one and finishes it:
 *      the pieces in their order (nearest first), the sky where nothing was
 *      drawn, the shadows and the glows, the instruments. The band's pixels
 *      and its depth stay in the cache all through (40 KB at 640 across).
 *      Of every 16 pixels it is known which are covered and how near the
 *      farthest is, so what is behind is left before it is worked out.
 *
 * The order of the pieces is the list's, whichever core made each one, so
 * the picture does not depend on how the work was shared.
 *
 * The camera never rolls, and looking up or down only moves the horizon:
 * the depth is the distance along the ground, and 1 / depth is a plane on
 * the frame.
 *
 * RGB565 in LVGL's byte order, as the canvas and the panel.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define KT_BAND   16                /* rows a band */
#define KT_ZNEAR  0.35f             /* metres: nothing nearer is drawn */
#define KT_ZSCALE 22600.0f          /* 1 / depth to the 16 bits of the depth */
#define KT_VIEWS  2

typedef struct {
    float x, y, z;              /* the eye, metres (x east, y north, z up) */
    float yaw, pitch;           /* radians; yaw 0 along +x, counter-clockwise */
    float tanfov;               /* tan of half the horizontal field of view */
} kt_cam_t;

/* How a point of the world lands on the frame (ktr_view) */
typedef struct {
    float cx, cy, cz;           /* the eye */
    float fx, fy, rx, ry;       /* ahead and right, on the ground */
    float f;                    /* focal length, pixels */
    float hor, cxo;             /* the horizon's row, the centre column (of the frame) */
    int   x0, y0, x1, y1;       /* the view's rectangle of the frame */
    float yaw;
    float kx;                   /* tan of the half view, with a margin: for what is outside */
} kt_view_t;

/* --------------------------------------------------------------------------
 * What is drawn
 * -------------------------------------------------------------------------- */

/* a piece of the world: its vertices in the world's space, lit beforehand */
typedef struct {
    float   x, y, z;
    int16_t u, v;               /* 1/256 of a repeat of the texture */
    uint8_t l;                  /* the light, 0..255 */
    uint8_t b;                  /* the ground's blend, 0 sand .. 128 grass .. 255 rock */
} kt_wvtx_t;

typedef struct {
    uint8_t a, b, c;
    uint8_t tex;                /* KX_* (kt_tex.h) */
} kt_wtri_t;

typedef struct {
    const kt_wvtx_t *v;
    const kt_wtri_t *t;
    int16_t nv, nt;
} kt_wmesh_t;

/* a mesh of parts that move (the karts), or that stand about (the palms):
 * smooth or flat, by its normals; a colour a triangle */
typedef struct {
    float  x, y, z;
    int8_t nx, ny, nz;          /* unit * 127 */
    int8_t pad;
} kt_mvtx_t;

#define KT_M_DS    0x80             /* on a triangle's colour: both sides are seen */

typedef struct {
    uint16_t a, b, c;
    uint8_t  mat;               /* KM_* (kt_tex.h) */
    uint8_t  flags;             /* KT_M_DS */
} kt_mtri_t;

typedef struct {
    kt_mvtx_t *v;
    kt_mtri_t *t;
    int   nv, nt;
    float r;                    /* its reach from the origin */
} kt_mesh_t;

/* one thing of a view's list */
typedef struct {
    const kt_wmesh_t *w;        /* a piece of the world, or */
    const kt_mesh_t  *m;        /* a mesh, with its place: */
    float o[3];                 /* its origin in the world */
    float ax[3], ay[3], az[3];  /* its x (ahead), y (left) and z (up) in the world, with its scale */
    float dim;                  /* the light it gets, 1 all (in a tunnel's shade less) */
} kt_item_t;

/* over the solid things: flat triangles that let through (the shadows, the
 * glows, the thread) and discs; both behind what is nearer */
typedef struct {
    float    x[3], y[3], z[3];  /* z: 1 / depth of each corner, times KT_ZSCALE */
    int16_t  ya, yb;
    uint16_t col;
    uint8_t  alpha;             /* 0..32 */
    uint8_t  pad;
} kt_flat_t;

typedef struct {
    float    x, y, r;
    uint16_t z;                 /* the depth as the band keeps it */
    uint16_t col;
    uint8_t  alpha, soft;
} kt_disc_t;

#define KT_ITEMS 700
#define KT_FLATS 900
#define KT_DISCS 400

typedef struct {
    kt_view_t   v;
    kt_item_t  *item;           /* KT_ITEMS */
    int         nitem;
    kt_flat_t  *flat;           /* KT_FLATS, in the order they are drawn */
    int         nflat;
    kt_disc_t  *disc;           /* KT_DISCS, far first */
    int         ndisc;
} kt_scene_t;

/* over everything, a band at a time: rows y0..y1-1 of the frame */
typedef void (*kt_over_fn)(void *arg, int view, uint16_t *out, int W, int y0, int y1);
/* splits a job in two halves, one per core (aos_hal_worker_split) */
typedef bool (*kt_split_fn)(void (*fn)(void *arg, int part), void *arg);

/* --------------------------------------------------------------------------
 * How a frame is drawn. For the bench: all of them give the same picture,
 * but for KTR_PVS and KTR_LOD (kt_world.h), which choose what goes in it.
 * -------------------------------------------------------------------------- */
enum {
    KTR_SKIP  = 1,              /* what is behind is left before it is worked out; without it, pixel by pixel */
    KTR_NEAR  = 2,              /* the nearest first; without it the list as it was made */
    KTR_PVS   = 8,              /* only what the stretch's list says; without it everything in the view */
    KTR_LOD   = 16,             /* less detail far away; without it all of it */
};
extern int ktr_mode;

typedef struct {
    uint32_t us_geo, us_bands, us_total;
    uint32_t us_over;           /* the instruments, both cores summed */
    uint32_t us_sky;
    uint32_t items, tris, verts;
    uint32_t px;                /* the world's pixels tried (over each other included; the meshes' are not counted) */
    uint32_t dropped;           /* triangles that did not fit in the list */
    uint32_t bands[2];          /* the strips each core drew */
} kt_prof_t;

bool ktr_init(int maxW, int maxH);
void ktr_free(void);
void ktr_set_split(kt_split_fn split);
bool ktr_scene_alloc(kt_scene_t *s);
void ktr_scene_free(kt_scene_t *s);

void ktr_view(const kt_cam_t *cam, int x0, int y0, int w, int h, kt_view_t *v);
/* A point on the frame: false if behind or too near */
bool ktr_project(const kt_view_t *v, float x, float y, float z, float *sx, float *sy, float *depth);
/* whether a ball may be in the view */
static inline bool ktr_sees(const kt_view_t *v, float x, float y, float r)
{
    float dx = x - v->cx, dy = y - v->cy;
    float d = dx * v->fx + dy * v->fy;
    if (d < -r) return false;
    float lat = dx * v->rx + dy * v->ry;
    if (lat < 0) lat = -lat;
    return lat <= (d > 0 ? d : 0) * v->kx + r * 1.6f + 0.5f;
}

/* The sun, for the meshes: towards it, unit */
void ktr_sun(const float dir[3]);

/* A flat triangle in the world, over the solid things: lift is how much
 * nearer than itself it counts (1.01: a shadow on its ground) */
void ktr_flat(kt_scene_t *s, const float a[3], const float b[3], const float c[3], uint16_t col, int alpha, float lift);
void ktr_disc(kt_scene_t *s, const float p[3], float radius, uint16_t col, int alpha, bool soft, float min_px);
/* a line as thick as half metres each side, facing the eye */
void ktr_line(kt_scene_t *s, const float a[3], const float b[3], float half, uint16_t col, int alpha);
/* the discs far first; after the last one */
void ktr_scene_finish(kt_scene_t *s);

/* Draws the frame: n views (1 or 2), one under the other or alone */
void ktr_frame(kt_scene_t *const *scene, int n, uint16_t *out, int W, int H, kt_over_fn over, void *arg, kt_prof_t *prof);

/* a flat triangle of the frame, for the instruments (no depth) */
void ktr_fill(uint16_t *out, int W, int y0, int y1, const float *xs, const float *ys, uint16_t col, int alpha);

/* --------------------------------------------------------------------------
 * The world's pieces as numbers, small: what is seen from a point
 * (kt_world.c makes the stretches' lists with it)
 * -------------------------------------------------------------------------- */
#define KT_IDW 160
#define KT_IDH 96
typedef struct {
    uint16_t z[KT_IDW * KT_IDH];
    uint16_t id[KT_IDW * KT_IDH];
} kt_idbuf_t;
void ktr_id_view(const kt_cam_t *cam, kt_view_t *v);    /* a view of a kt_idbuf_t */
void ktr_id_clear(kt_idbuf_t *b);
void ktr_id_draw(kt_idbuf_t *b, const kt_view_t *v, const kt_wmesh_t *m, uint16_t id);
/* whether a box standing in the world shows any of itself */
bool ktr_id_box(const kt_idbuf_t *b, const kt_view_t *v, float x, float y, float z0, float z1, float r);

/* --------------------------------------------------------------------------
 * Helpers
 * -------------------------------------------------------------------------- */
static inline uint16_t ktr_565(uint32_t rgb)
{
    return (uint16_t)(((rgb >> 8) & 0xF800) | ((rgb >> 5) & 0x07E0) | ((rgb >> 3) & 0x001F));
}

/* d towards s by a32/32 */
static inline uint16_t ktr_blend(uint16_t d, uint16_t s, int a32)
{
    uint32_t dd = (d | ((uint32_t)d << 16)) & 0x07E0F81Fu;
    uint32_t ss = (s | ((uint32_t)s << 16)) & 0x07E0F81Fu;
    uint32_t r = (dd + (((ss - dd) * (uint32_t)a32) >> 5)) & 0x07E0F81Fu;
    return (uint16_t)(r | (r >> 16));
}

uint32_t ktr_now_us(void);          /* the app's */
extern float ktr_time;              /* seconds, for the sea: the app sets it */
extern float ktr_sea_speed;         /* 0: it is a plain of dust and stays */

/* A sine from a table of 1024: no frame takes one from libm */
extern float ktr_sin_tab[1024];
static inline float ktr_sin(float a)
{
    int i = (int)(a * (1024.0f / 6.2831853f) + 1048576.5f);
    return ktr_sin_tab[i & 1023];
}
static inline float ktr_cos(float a)
{
    return ktr_sin(a + 1.5707963f);
}

static inline int kt_iclamp(int v, int a, int b)
{
    return v < a ? a : v > b ? b : v;
}
static inline float kt_clamp(float v, float a, float b)
{
    return v < a ? a : v > b ? b : v;
}
static inline float kt_smooth(float e0, float e1, float v)
{
    float t = kt_clamp((v - e0) / (e1 - e0), 0, 1);
    return t * t * (3 - 2 * t);
}
/* an angle, -pi..pi */
static inline float kt_ang(float a)
{
    while (a > 3.1415927f) a -= 6.2831853f;
    while (a < -3.1415927f) a += 6.2831853f;
    return a;
}
