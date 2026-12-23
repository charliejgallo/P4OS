/*
 * KARTS - the race: how a kart moves, who drives it, what is picked up and
 * thrown, and how all of it goes into a view's list.
 *
 * Steps of KG_DT whatever the frames do, and nothing random but from its own
 * seed: the same hands give the same race, which is what the bench needs.
 */
#pragma once

#include "kt_models.h"
#include "kt_render.h"
#include "kt_track.h"

#include <stdbool.h>
#include <stdint.h>

#define KG_DT     (1.0f / 60.0f)
#define KG_KARTS  4
#define KG_LAPS   3
#define KG_START  58.0f         /* metres along: the gate */
#define KG_TRAIL  44            /* marks a tyre leaves behind */

typedef struct {
    float steer;                /* -1 right .. 1 left */
    float gas, brake;           /* 0..1 */
    bool  slide;                /* held: the drift */
    bool  item;                 /* pressed since the last step */
    bool  back;                 /* thrown behind */
} kg_input_t;

/* what a tyre is worth when the slide ends: by how hot it got */
enum { KG_COLD = 0, KG_WARM, KG_HOT, KG_WHITE };

typedef struct {
    float x, y, z, heat;        /* heat < 0: no mark there */
} kg_mark_t;

typedef struct {
    int   who;                  /* KC_* */
    bool  human;
    float x, y, z, vx, vy, vz;
    float yaw, spin;            /* spin: what it turns by itself, hit */
    float v;                    /* along its nose, m/s */
    float steer;                /* the wheels, smoothed */
    float slip;                 /* the body's angle to its way, drawn */
    int   slide;                /* -1, 1: sliding to that side; 0 not */
    float heat;                 /* the rear tyres', seconds of slide */
    float boost;                /* seconds left of the push */
    bool  air;
    float air_t;
    float squash, roll, pitch, wheel;
    float nx, ny, nz;           /* the ground's normal, smoothed */
    float tangle;               /* seconds left tied up in yarn */
    float sunk;                 /* seconds in the water */
    float ghost;                /* seconds blinking after it is put back */
    bool  sand, wet;
    kt_on_t on;
    float dist;                 /* metres raced from the gate; negative before it */
    float best_s;               /* where to put it back */
    int   lap;                  /* from 1; 0 before the gate */
    int   place;                /* from 1 */
    bool  done;
    float t_lap, t_best, t_end;
    int   item;                 /* balls of yarn in hand */
    float item_t;
    /* for the board's drivers */
    float lat, skill, think;
    kg_mark_t mark[2][KG_TRAIL];
    int   nmark;                /* how many were left: the next place, round */
    float mark_d;
    uint8_t ev;                 /* what just happened, KG_EV_*, for the banners and one day the sound */
} kg_kart_t;

enum { KG_EV_HIT = 1, KG_EV_PICK = 2, KG_EV_LAP = 4, KG_EV_BOOST = 8, KG_EV_SPLASH = 16, KG_EV_LAND = 32 };

/* a ball of yarn on its way */
#define KG_YARNS  6
#define KG_THREAD 26
typedef struct {
    bool  on;
    int   from, to;             /* the kart that threw it; whom it goes for, -1 nobody */
    float s, lat, v, t;
    float x, y, z, roll;
    float th[KG_THREAD][3];     /* the thread it leaves */
    int   nth;
    float th_d;
} kg_yarn_t;

#define KG_BITS 180
typedef struct {
    float p[3], v[3];
    float t, life, r, grow;
    uint16_t col;
    uint8_t alpha, soft, fall;
} kg_bit_t;

enum { KG_COUNT = 0, KG_RACE, KG_OVER };

typedef struct {
    int   state;
    float t;                    /* the state's clock */
    float clock;                /* since the start */
    int   players;              /* 1 or 2 */
    int   laps;
    kg_kart_t k[KG_KARTS];
    kg_yarn_t yarn[KG_YARNS];
    float cap_t[24];            /* seconds until each capsule is back */
    kg_bit_t bit[KG_BITS];
    int   nbit;
    uint32_t seed;
    struct {
        kt_cam_t c;
        float yaw, wide;
        int   seg;
        bool  fresh;
    } cam[2];
} kg_t;

/* in: KG_KARTS of them, only the people's are read; auto_all: the board
 * drives everyone */
void kg_start(kg_t *g, int players, bool auto_all);
void kg_step(kg_t *g, const kg_input_t *in);
/* the view of a player (0, 1) into its rectangle, and all that is seen */
void kg_scene(kg_t *g, int view, kt_scene_t *s, int x0, int y0, int w, int h);
/* how hot the tyres are, KG_* */
int  kg_heat(const kg_kart_t *k);
