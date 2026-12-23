/*
 * KARTS - the instruments: the place, the lap, the time, what is in hand,
 * how hot the tyres are, the map, the count, the banners and the controls
 * under the thumbs. Drawn a band of rows at a time, over the world, while
 * the band is still in the cache.
 */
#pragma once

#include "kt_game.h"
#include "kt_text.h"

enum { KH_BTN_SLIDE = 0, KH_BTN_THROW, KH_BTN_BRAKE, KH_BTN_PAUSE, KH_BTNS };

typedef struct {
    int   W, H;
    bool  half;
    float u;                    /* a unit: 1 at 360 rows */
    float bx[KH_BTNS], by[KH_BTNS], br[KH_BTNS];
    float sx, sy, sr;           /* the stick at rest */
} kth_layout_t;

#define KH_MAP 96
typedef struct {
    int   x0, y0, w, h;         /* the view's rectangle */
    int   place, karts, lap, laps;
    int   item;                 /* KI_*; while it is being drawn, each in turn */
    bool  drawing, trial;
    float time, best, heat;
    float box;                  /* seconds of it left */
    bool  sliding;
    int   count;                /* 3, 2, 1; 0 none */
    int   word;                 /* KTT_W_*, -1 none */
    float word_t;               /* since it came up */
    bool  board;                /* the board drives this one */
    uint16_t me;
} kth_view_t;

typedef struct {
    int   views;
    kth_view_t v[2];
    /* the map: the circuit and the four */
    int   karts;
    float mx[KG_KARTS + 1], my[KG_KARTS + 1];       /* 0..1 of its box; the last, the ghost */
    uint16_t col[KG_KARTS];
    bool  ghost;
    /* the controls */
    bool  touch;
    bool  st_on;
    float st_bx, st_by, st_x;
    uint8_t held;               /* a bit a button */
    float hint;                 /* 0..1: their names */
    int   fps10;
} kth_state_t;

/* half: a split screen, where the controls are for the lower view and in it */
void kth_layout(kth_layout_t *L, int W, int H, bool half);
void kth_map_make(void);        /* after the circuit is made */
void kth_state(kth_state_t *s, const kg_t *g, int W, int H);
void kth_draw(const kth_layout_t *L, const kth_state_t *s, const ktt_set_t *t, int view, uint16_t *out, int y0, int y1);
