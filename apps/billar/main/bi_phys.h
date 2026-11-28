/*
 * BILLAR - the physics of the balls on the cloth.
 *
 * The table is seen from above in metres: x across (the short side), y
 * along it (the head, where the break is played from, at -L/2), z up from
 * the cloth. Each ball slides, rolls and spins about the vertical:
 *
 *   - sliding: the cloth's friction (mu_s) acts against the slip of the
 *     contact point, slowing the ball and turning it towards rolling; a
 *     ball with draw or follow keeps sliding until its spin matches
 *     (and comes back, or runs on);
 *   - rolling: a small rolling resistance (mu_r);
 *   - spinning (side, about z): decays by itself (mu_sp) and is handed on
 *     at the cushions.
 *
 * Collisions are impulses: between balls with restitution and a little
 * friction (throw, and spin carried across), and against the cushions'
 * noses (segments; their ends round off the jaws) at the nose's height,
 * above the ball's centre, with the rubber's restitution and friction,
 * which is how side spin changes the angle off a cushion. A ball whose
 * centre goes over a pocket's hole falls. Fixed steps of 0.5 ms, so a
 * ball at 8 m/s moves 4 mm a step: nothing passes through anything.
 *
 * No HAL here: the harness (tools/harness.c) runs it on the Mac.
 */
#pragma once

#include "bi_math.h"

#include <stdbool.h>
#include <stdint.h>

#define BI_MAXB   16
#define BI_MAXSEG 24
#define BI_DT     0.0005f
#define BI_G      9.81f

enum { BI_POOL, BI_CAROM };

enum {
    BS_REST,        /* on the table, still */
    BS_MOVE,        /* on the table, sliding or rolling or spinning */
    BS_FALL,        /* dropping into a pocket */
    BS_GONE,        /* in a pocket */
    BS_OFF,         /* not in this game */
};

typedef struct {
    float x0, y0, x1, y1;
} bi_seg_t;

typedef struct {
    float x, y;     /* the hole's centre */
    float r;        /* a ball whose centre comes this near falls */
    float hole;     /* the hole drawn (a little bigger) */
    float ax, ay;   /* where a shot aims to drop a ball in it */
    float dx, dy;   /* the way into it (unit, outwards) */
    bool  side;
} bi_pocket_t;

typedef struct {
    int   kind;
    float L, W, R;          /* the cloth inside the cushions' noses; the ball's radius */
    float nose_h;           /* the nose's height above the cloth */
    float cush_w;           /* nose to rail */
    float rail_w;           /* the wooden rail */
    float mu_s, mu_r, mu_sp, e_b, mu_b, e_c, mu_c;
    float vmax;             /* the hardest shot */
    int   nseg;
    bi_seg_t seg[BI_MAXSEG];
    int   seg_cush[BI_MAXSEG];  /* which cushion each segment is (0..5), for the drawing */
    int   npk;
    bi_pocket_t pk[6];
    /* the cushions' noses as drawn: per cushion its nose segment and its two jaws */
    int   ncush;
    float cush[6][8];       /* jaw0 back, nose start, nose end, jaw1 back: x,y each */
} bi_table_t;

typedef struct {
    float x, y;
    float vx, vy;
    float wx, wy, wz;
    bi_q  q;
    float z;                /* below the cloth while falling */
    float fall_t;
    uint8_t st;
    int8_t  pocket;
} bi_ball_t;

enum { EV_BALL, EV_CUSH, EV_POCKET, EV_STRIKE };

typedef struct {
    uint8_t type, a, b;
    float   speed;
} bi_event_t;

/* what happened in a shot, for the rules */
typedef struct {
    int   first_hit;            /* the first ball the cue ball touched, -1 none */
    int   second_hit;           /* the second other ball it touched (carom), -1 */
    int   cush_before_second;   /* cushions of the cue ball before it touched second_hit */
    int   cue_cush;             /* cushions of the cue ball so far */
    bool  rail_after_hit;       /* a ball touched a cushion after the first contact */
    int   npot;
    uint8_t pot[BI_MAXB];       /* the balls pocketed, in order */
    int8_t  pot_pk[BI_MAXB];
    int   cue_hits;             /* contacts of the cue ball with others */
} bi_shot_t;

typedef struct {
    const bi_table_t *t;
    int       n;                /* balls in use; 0 is the cue ball (carom: the shooter's) */
    int       cue;              /* the ball struck */
    bi_ball_t b[BI_MAXB];
    bi_shot_t shot;
    float     time;
    bool      quiet;            /* no events (the board's thinking) */
    float     dt;               /* the step: BI_DT, or twice that when the board thinks */
    int       nev;
    bi_event_t ev[48];
} bi_sim_t;

void bi_table_pool(bi_table_t *t);
void bi_table_carom(bi_table_t *t);

void bi_sim_init(bi_sim_t *s, const bi_table_t *t, int n);
/* the cue ball struck towards (dx, dy) at 'speed' m/s, the tip at (a, b)
 * of its face in radii: a to the right, b up (follow), |(a, b)| <= 0.5 */
void bi_sim_strike(bi_sim_t *s, int cue, float dx, float dy, float speed, float a, float b);
void bi_sim_step(bi_sim_t *s);
/* steps while anything moves, up to 'secs'; true while something still does */
bool bi_sim_run(bi_sim_t *s, float secs);
bool bi_sim_moving(const bi_sim_t *s);
/* a ball could stand at (x, y): on the cloth and touching none (but 'skip') */
bool bi_sim_free(const bi_sim_t *s, float x, float y, int skip);
/* the speed a shot needs for a ball to roll 'dist' metres after leaving at it */
float bi_roll_speed(const bi_table_t *t, float dist);
/* the cue's power (0..1) for a speed, and back */
float bi_power_speed(const bi_table_t *t, float p);
float bi_speed_power(const bi_table_t *t, float v);
