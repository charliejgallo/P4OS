/*
 * BILLAR - the picture.
 *
 * Two layers. The room and the table (cloth, cushions, rails, pockets,
 * body, legs, floor) are a mesh of a few thousand triangles lit once by
 * the lamp's three bulbs (bi_mesh.c); they are rasterised with a depth
 * buffer into a background only when the camera moves, at half the
 * pixels while it moves. Over it, every frame, the things that move are
 * composed in 16 x 16 tiles: the balls' shadows, the guide, the balls
 * (traced per pixel as spheres, with their number and stripe turning with
 * them and the bulbs' highlights), the cue (triangles), and the HUD's
 * sprites. A tile is drawn again only when what is on it changed (a hash
 * of its things, per buffer: the panel has three).
 *
 * No HAL here: the app hands in the two cores (split) and the buffers.
 */
#pragma once

#include "bi_math.h"
#include "bi_phys.h"

#include <stdbool.h>
#include <stdint.h>

#define BI_SW 720
#define BI_SH 1280
#define BI_TW 45
#define BI_TH 80
#define BI_NT (BI_TW * BI_TH)
#define BI_MAXIT 32
#define BI_MAXPART 720
#define BI_DG 40            /* a digit's square in the balls' atlas */

/* the camera: orbiting a point on the table */
typedef struct {
    float yaw, pitch, dist;     /* radians; yaw 0 looks along +y from the head */
    float tx, ty, tz;
    float fov;                  /* focal length in pixels at full size */
    float ofs_y;                /* the principal point's offset down the screen */
} bi_cam_t;

/* a vertex of the static mesh: where it is and its lit colour */
typedef struct {
    float x, y, z;
    uint8_t r, g, b, mat;
} bi_vtx_t;

/* a triangle on the screen, ready to fill */
typedef struct {
    float x0, y0, x1, y1, x2, y2;
    float z0, z1, z2;           /* the depth values (1/z, scaled) */
    float r0, g0, b0, r1, g1, b1, r2, g2, b2;
    int16_t bx0, by0, bx1, by1; /* its box on the screen */
    uint8_t mat;
} bi_tri_t;

/* a sprite: ARGB8888, straight alpha (LVGL's canvas) */
typedef struct {
    const uint32_t *px;
    int w, h;
    uint32_t gen;
} bi_sprite_t;

enum { BI_BALLS_POOL, BI_BALLS_CAROM };

enum { IT_SHADOWS, IT_AIM, IT_BALLS, IT_CUE, IT_SPRITE, IT_FILL, IT_DISC, IT_RING };

typedef struct {
    int16_t x0, y0, x1, y1;     /* its box, in the target's pixels, exclusive */
    uint32_t hash;
    int      ref;               /* what it draws, in the item's own list */
} bi_part_t;

typedef struct {
    uint8_t type;
    uint8_t alpha;
    int     p0, np;             /* its parts */
    /* sprites and fills */
    const bi_sprite_t *spr;
    int16_t sx, sy;
    uint32_t color;             /* 0xRRGGBB */
    int16_t fx0, fy0, fx1, fy1, rad;
    float   cx, cy, cr, cw;     /* discs and rings */
} bi_item_t;

/* a ball as drawn this frame */
typedef struct {
    float cx, cy, cz;           /* its centre, camera space */
    float c2;                   /* |C|^2 - R^2 */
    float sx, sy, sr;           /* on the screen */
    float m[9];                 /* camera space -> the ball's own */
    float l[3][3], h[3][3];     /* the bulbs' directions and half vectors, camera space */
    float up[3];
    float depth;
    uint32_t albedo, band;      /* the ball's colour; the stripe's or the circle's */
    uint8_t kind;               /* 0 plain, 1 solid with number, 2 stripe, 3 ghost */
    uint8_t num;
} bi_bdraw_t;

typedef struct {
    float wx, wy, r, k;         /* on the cloth: centre, size, strength */
} bi_shadow_t;

typedef struct {
    float x0, y0, x1, y1, w;    /* screen */
    uint32_t color;
    uint8_t alpha;
    uint8_t ring;               /* a ring: centre (x0, y0), radius x1 */
} bi_line_t;

typedef struct bi_render {
    /* the static mesh */
    bi_vtx_t *v;
    int       nv, cap_v;
    uint16_t *ix;
    int       nt, cap_t;
    /* per camera */
    float    *cv;               /* camera-space vertices: x, y, z */
    bi_tri_t *tri;
    int       ntri, cap_tri;
    uint16_t *bg_col[3], *bg_z[3];  /* full, half, a quarter */
    uint32_t  bg_gen;
    bool      bg_valid[3];
    float     bg_key[3][7];
    /* the frame */
    int       lo;               /* 0 full, 1 half, 2 a quarter */
    int       W, H, ts;
    float     f, pcx, pcy;      /* projection at this size */
    float     rot[9];           /* world -> camera rows */
    float     eye[3];
    float     hom[9];           /* screen -> cloth plane */
    float     R;                /* the balls' radius */
    bi_item_t it[BI_MAXIT];
    int       nit;
    bi_part_t part[BI_MAXPART];
    int       npart;
    bi_bdraw_t ball[BI_MAXB + 2];
    int       nball;
    bi_shadow_t sh[BI_MAXB];
    int       nsh;
    bi_line_t line[8];
    int       nline;
    bi_tri_t  cue[360];
    int       ncue;
    uint32_t  tmask[BI_NT];
    uint32_t  thash[BI_NT];
    /* drawing a frame across the cores */
    uint16_t *dst;
    int       dst_stride;
    uint32_t *dst_hash;
    bool      dst_full;
    bool      hud_only;         /* draw only the HUD's items, over what dst holds */
    bool      in_place;         /* composing over the background itself */
    int       tiles[2];
    bool    (*split)(void (*fn)(void *arg, int part), void *arg);
    /* the balls' digits, A8 */
    uint8_t  *digits;           /* 16 x BI_DG x BI_DG */
    uint32_t  cloth_rgb;        /* for the light the balls get from below */
    int8_t    noise[64 * 64];
    uint32_t  mesh_gen;
} bi_render_t;

/* the table's look */
typedef struct {
    uint32_t cloth, wood, wood2, rail_trim, pocket, diamond, floor, wall;
    float    wood_gloss;
} bi_style_t;

#define BI_WOODS  4
#define BI_CLOTHS 5
extern const char *const bi_wood_names[BI_WOODS];
extern const char *const bi_cloth_names[BI_CLOTHS];
void bi_style(bi_style_t *s, int wood, int cloth);

bool bi_render_init(bi_render_t *r);
void bi_render_free(bi_render_t *r);
/* bi_mesh.c: the table and the room */
bool bi_mesh_build(bi_render_t *r, const bi_table_t *t, const bi_style_t *st);
/* the light at a point with a normal, 0..1 per channel of 'rgb' */
void bi_light(float x, float y, float z, float nx, float ny, float nz, uint32_t rgb, float gloss, uint8_t out[3]);

/* a frame: begin, add what moves, end */
void bi_render_begin(bi_render_t *r, const bi_cam_t *c, int lo);
/* the background for this camera (the expensive part; only if it changed) */
bool bi_render_bg(bi_render_t *r);
void bi_render_balls(bi_render_t *r, const bi_sim_t *s, int mode);
void bi_render_ghost(bi_render_t *r, float x, float y, uint32_t color, float scale);
void bi_render_cue(bi_render_t *r, float bx, float by, float dirx, float diry, float pull, float a, float b, float elev);
void bi_render_line(bi_render_t *r, float x0, float y0, float x1, float y1, float w, uint32_t color, uint8_t alpha);
void bi_render_sprite(bi_render_t *r, const bi_sprite_t *s, int x, int y, uint8_t alpha);
void bi_render_fill(bi_render_t *r, int x0, int y0, int x1, int y1, int rad, uint32_t color, uint8_t alpha);
void bi_render_disc(bi_render_t *r, float cx, float cy, float rad, uint32_t color, uint8_t alpha);
void bi_render_ring(bi_render_t *r, float cx, float cy, float rad, float w, uint32_t color, uint8_t alpha);
/* half or a quarter size (lo 1 or 2) to full, for the simulator (the
 * board's PPA does it there) */
void bi_upscale(const uint16_t *src, int lo, uint16_t *dst, int dst_stride);
/* compose into 'dst' (stride pixels a row); 'hash' remembers what each of
 * its tiles shows (NULL: draw all); returns the tiles drawn. dst NULL:
 * over the background itself (bg_col[lo]), which then has to be drawn
 * again: for a moving camera */
int  bi_render_end(bi_render_t *r, uint16_t *dst, int stride, uint32_t *hash, bool full);
/* only the HUD's items, over a frame already in dst (full size) */
int  bi_render_hud_over(bi_render_t *r, uint16_t *dst, int stride);

/* a world point to the screen at the current size; false behind the camera */
bool bi_project(const bi_render_t *r, float x, float y, float z, float *sx, float *sy);
/* a screen point (current size) to the cloth's plane at height z */
bool bi_unproject(const bi_render_t *r, float sx, float sy, float z, float *x, float *y);
/* the camera's frame, for code that needs it without a frame (input) */
void bi_cam_setup(bi_render_t *r, const bi_cam_t *c, int lo);
