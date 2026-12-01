/*
 * GOLFITO - the ball.
 *
 * Fixed steps of 1/480 s. The ball rolls with a friction that depends on
 * what is under it, falls down the slopes of the height grid, bounces off
 * the walls (the distance grid) and off whatever moves, is pulled by
 * magnets, pushed by boost pads, carried by portals, and drops into the cup
 * when it comes slowly enough. Deterministic: the same shot from the same
 * place at the same clock ends in the same place, which is what lets the
 * tools/ harness search every hole for its fewest strokes.
 */
#pragma once

#include "gt_course.h"

#define GT_DT        (1.0f / 480.0f)
#define GT_VMAX      1250.0f     /* the strongest shot, units/s */

enum { GT_B_REST = 0, GT_B_ROLL, GT_B_CUP, GT_B_SPLASH };

/* what happened in a step, for the sounds and the painter */
enum {
    GT_E_WALL    = 1u << 0,
    GT_E_MOVER   = 1u << 1,
    GT_E_BUMPER  = 1u << 2,
    GT_E_SPLASH  = 1u << 3,
    GT_E_SAND    = 1u << 4,     /* rolled into sand */
    GT_E_PORTAL  = 1u << 5,
    GT_E_CUP     = 1u << 6,
    GT_E_LIP     = 1u << 7,     /* went over the cup too fast */
    GT_E_STOP    = 1u << 8,
    GT_E_BOOST   = 1u << 9,
    GT_E_MAGNET  = 1u << 10,    /* inside a magnet's pull */
};

typedef struct {
    float x, y, vx, vy;
    float z;                    /* the floor's height under the ball */
    uint8_t state;
    uint8_t mat;                /* material under it */
    uint8_t portal_lock;        /* just came out of a portal: which one, +1 */
    float rest_t;               /* time at rest */
    float roll;                 /* distance rolled (for the dimples) */
    float last_x, last_y;       /* where the shot started (water puts it back) */
    float cup_t;                /* time in the cup (the drop) */
} gt_ball_t;

typedef struct {
    uint32_t bits;
    float wall_v;               /* the strongest hit's speed into the wall */
    int   obj;                  /* the bumper or portal */
    float x, y;                 /* where */
} gt_events_t;

void gt_ball_place(gt_ball_t *b, const gt_world_t *w, float x, float y);
void gt_ball_shoot(gt_ball_t *b, float ang, float power);   /* power 0..1 */
/* one step; the world's clock goes on with it */
void gt_step(gt_world_t *w, gt_ball_t *b, gt_events_t *ev);
/* a resting ball is done with its shot (rest long enough, in, or wet) */
bool gt_ball_done(const gt_ball_t *b);

/* the aim's short guide: from the ball along ang until it would touch a
 * wall (up to len); then the bounce, as far again as 'after'. Returns the
 * number of points written (2 or 3) */
int gt_guide(const gt_world_t *w, float x, float y, float ang, float len, float after, float *pts);

/* a whole shot, played to its end, for the harness. Returns the state, and
 * the ball where it stopped. max_s: seconds before giving up. */
int gt_play_shot(gt_world_t *w, gt_ball_t *b, float ang, float power, float max_s);
