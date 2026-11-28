/*
 * BILLAR - the board as a player (bi_ai.c). It thinks a little at a time
 * (bi_ai_step), so the worker keeps drawing while it does.
 */
#pragma once

#include "bi_game.h"

#define BI_AI_MAXC 176

typedef struct {
    float aim, speed, a, b;
    float score;
    int   obj, pocket;
} bi_aicand_t;

typedef struct {
    bool  ready;
    /* the shot */
    float aim, speed, a, b;
    bool  place;                /* ball in hand: put the cue ball at (px, py) first */
    float px, py;
    /* the thinking */
    int   phase;
    int   n, next;
    bi_aicand_t c[BI_AI_MAXC];
    int   best;
    bool  safety;               /* nothing to pot: safeties and kicks */
    float best_score;
    int   sims;
    uint32_t rnd;
    bi_game_t *work;            /* a copy to try shots on (PSRAM, the caller's) */
    /* carom: the grid */
    int   na, ns, nv;           /* angles, spins, speeds */
    uint8_t hit[1600];           /* points found, per angle x spin x speed */
    float base;                 /* the first angle */
} bi_ai_t;

void bi_ai_begin(bi_ai_t *ai, const bi_game_t *g, bi_game_t *work, uint32_t seed);
/* thinks through up to 'sims' tries; true when the shot is chosen */
bool bi_ai_step(bi_ai_t *ai, const bi_game_t *g, int sims);
