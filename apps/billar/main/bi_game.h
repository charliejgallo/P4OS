/*
 * BILLAR - a game: the balls on their table, whose turn it is, and the
 * rules of each mode (bi_game.c). No HAL and no drawing, so the harness
 * plays whole games on the Mac.
 */
#pragma once

#include "bi_phys.h"

#include <stdbool.h>
#include <stdint.h>

enum {
    GM_8BALL,       /* bola 8: lisas y rayadas, la 8 al final */
    GM_9BALL,       /* bola 9: siempre la más baja primero */
    GM_CAROM,       /* carambola a tres bandas */
    GM_DRILL,       /* práctica: un tiro armado */
    GM_FREE,        /* práctica libre: las quince, sin reglas */
    GM_N
};

enum { GS_AIM, GS_SHOT, GS_OVER };

/* 8-ball's groups */
enum { GR_OPEN, GR_SOLIDS, GR_STRIPES };

/* what a drill asks for */
enum { DC_POT, DC_STOP, DC_DRAW, DC_FOLLOW, DC_HIT, DC_POINT };

#define BI_DRILLS 11

typedef struct {
    int   kind;             /* BI_POOL or BI_CAROM */
    const char *title;      /* N_() keys */
    const char *hint;
    int   check;            /* DC_* */
    int   target;           /* the ball, or -1 */
    int   pocket;           /* -1 any */
} bi_drill_t;

extern const bi_drill_t bi_drills[BI_DRILLS];

typedef struct {
    int   mode;
    bi_table_t tab;
    bi_sim_t   sim;
    int   state;
    int   cur;                  /* whose turn: 0 or 1 */
    int   nplayers;             /* 1 (practice) or 2 */
    bool  ai[2];                /* the board plays this side */
    int   level;                /* the board's, 0..3 */
    int   group[2];             /* 8-ball */
    int   score[2];             /* carom points; pool: balls of the group pocketed */
    int   race;                 /* carom: points to win */
    int   innings;              /* carom: turns played */
    int   run, best_run;        /* carom: the current and the best series */
    int   winner;               /* -1 still on */
    bool  in_hand;              /* the cue ball can be placed */
    bool  kitchen;              /* ... only behind the head string */
    bool  breakshot;
    bool  foul;                 /* the last shot */
    int   fouls_row[2];         /* 9-ball: three in a row lose */
    int   drill;                /* GM_DRILL: which */
    int   drill_ok;             /* the last attempt: 1 made, 0 missed, -1 none yet */
    int   drill_made, drill_tries;
    float drill_cx, drill_cy;   /* the cue ball's start, for draw and follow */
    float drill_ox, drill_oy;   /* the target's start */
    /* the shot being taken */
    float aim;                  /* radians: the direction (cos, sin) */
    float spin_a, spin_b;       /* the tip on the ball, radii */
    float elev;                 /* the cue's elevation, radians (drawing) */
    /* what the last shot did, for the messages: an N_() key and a ball */
    const char *msg;
    int   msg_ball;
    uint32_t msg_gen;
    uint32_t turn_gen;          /* changes with every turn */
    uint32_t rnd;
} bi_game_t;

void bi_game_new(bi_game_t *g, int mode, int race, uint32_t seed);
void bi_game_drill(bi_game_t *g, int drill);        /* set up (or again) a drill */
/* the cue ball the player shoots (carom: their own) */
int  bi_game_cue(const bi_game_t *g);
/* take the shot with the game's aim and spin at 'speed' m/s */
void bi_game_shoot(bi_game_t *g, float speed);
/* the balls stopped: apply the rules */
void bi_game_shot_end(bi_game_t *g);
/* a ball in hand may go to (x, y) */
bool bi_game_can_place(const bi_game_t *g, float x, float y);
bool bi_game_place(bi_game_t *g, float x, float y);
/* the balls this player may hit first; true for 'ball' if legal */
bool bi_game_legal_first(const bi_game_t *g, int ball);
/* 8-ball: the player is on the 8 */
bool bi_game_on_eight(const bi_game_t *g, int player);
int  bi_game_lowest(const bi_game_t *g);
int  bi_game_left(const bi_game_t *g, int group);  /* balls of a group still on the table */
bool bi_ball_on(const bi_game_t *g, int i);

/* where a shot along 'aim' first touches something: the cue ball's centre
 * at the contact (gx, gy), the ball it touches (-1 a cushion, -2 nothing),
 * and the ways the object ball and the cue ball leave */
typedef struct {
    int   ball;
    float gx, gy;
    float ox, oy;           /* object ball's direction */
    float cx, cy;           /* cue ball's tangent */
    float cut;              /* cosine of the cut */
} bi_aimhit_t;

void bi_predict(const bi_sim_t *s, int cue, float dx, float dy, bi_aimhit_t *h);
