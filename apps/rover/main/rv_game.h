/*
 * EXPLORADOR - the drive (the style sample's): the rover on its four springs,
 * the turret that follows the right cross, the shots, and the creatures
 * that come for it (martians in silver suits, walking robots, giant
 * spiders, a saucer). Each planet has its own: martians on Óxido, robots
 * on Escarcha, spiders on Espora, saucers on all three.
 */
#pragma once

#include "rv_fx.h"
#include "rv_mesh.h"
#include "rv_world.h"

#include <stdbool.h>
#include <stdint.h>

#define RG_FOES  16
#define RG_SHOTS 64
#define RG_HUNT  12             /* the sample's mission: this many to get */

typedef struct {
    float x, y, z;              /* the middle of the axles on the ground */
    float yaw;                  /* heading, radians */
    float v;                    /* forward speed, m/s */
    float steer;                /* the front wheels now, left + */
    float roll;                 /* the wheels' turn */
    float wheel_z[4];
    float f[3], r[3], u[3];     /* the body's frame, on the ground's slope */
    float aim_yaw, aim_pitch;   /* the turret, from the body */
    float armor, heat;
    bool  hot;                  /* overheated: no shots until it cools */
    float reload;
    float muzzle;
    int   barrel;
    float hurt;
} rg_rover_t;

typedef struct {
    bool  on;
    int   kind;                 /* RM_MARTIAN.. */
    float x, y, z, yaw, v;
    float gait;
    float hp;
    float hurt, muzzle;
    float shot_t;               /* until its next shot */
    float orbit;                /* which way it circles */
    float t;
} rg_foe_t;

typedef struct {
    bool     on, mine;
    float    p[3], v[3];
    float    life;
    uint16_t col;
} rg_shot_t;

enum {
    RG_EV_FIRE = 1u << 0, RG_EV_HIT = 1u << 1, RG_EV_BLAST = 1u << 2, RG_EV_HURT = 1u << 3, RG_EV_ZAP = 1u << 4,
};

typedef struct {
    rg_rover_t r;
    rg_foe_t   foe[RG_FOES];
    rg_shot_t  shot[RG_SHOTS];
    rf_parts_t parts;
    int        kills, total;
    float      t;
    uint32_t   rng;
    float      respawn;
    float      flash;
    uint32_t   events;
    /* the hands, -1..1 */
    float in_throttle, in_steer;
    float in_aim_x, in_aim_y;   /* the right cross (up: ahead) */
    bool  in_aim;               /* held: turn the turret there and fire */
    bool  in_fire;              /* fire where the turret looks */
    float in_turn;              /* turn the turret by hand (L/R), rad/s */
    bool  autopilot;
    int   staged;               /* development: 1 straight on slowly, 2 standing, the creatures ahead (pictures) */
    float stage_yaw;
} rg_game_t;

void rvg_start(rg_game_t *g, const rw_world_t *w);
void rvg_step(rg_game_t *g, const rw_world_t *w, float dt);
/* the poses for the frame */
void rvg_rover_pose(const rg_game_t *g, rm_pose_t *ps, bool night);
void rvg_foe_pose(const rg_game_t *g, int i, rm_pose_t *ps);
/* where the guns point, for the reticle */
void rvg_aim_point(const rg_game_t *g, float out[3]);
/* development: the creatures lined up beside the rover, standing, for a picture */
void rvg_showcase(rg_game_t *g, const rw_world_t *w);
