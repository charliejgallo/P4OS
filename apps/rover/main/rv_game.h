/*
 * EXPLORADOR - the game: the rover, its turret and its shots, the creatures
 * that come for it, and what each mission asks.
 *
 * The rover rides four springs over the ground and flies off the crests
 * (far, on Prisma's light gravity); the turret follows the right cross and
 * fires while it is held. Each planet has its creatures (martians on
 * Óxido, robots on Escarcha, spiders on Espora, the forge's robots on
 * Brasa, drones on Prisma, saucers everywhere) and its boss (a worm under
 * the sand, a titan, the spiders' queen, a worm under the lava, the
 * mothership).
 *
 * Five missions a planet, each of a kind:
 *   - Cacería: so many invaders to destroy;
 *   - Reconocimiento: beacons in order, against the clock;
 *   - Escolta: a truck to the base, the creatures after it;
 *   - Supervivencia: hold on until the ship comes, the waves growing;
 *   - Defensa: the antenna, against waves that come for it;
 *   - Rescate: the stranded astronauts, and back to the ship in time;
 *   - Recolección: the crystals, against the clock;
 *   - Jefe: the planet's boss.
 * And the free drive: any planet, crystals for credits, creatures that
 * keep coming, a base that mends the rover and sells upgrades.
 *
 * Arcade: the armour mends itself slowly, repair boxes lie about, there
 * are many creatures and they fall fast.
 */
#pragma once

#include "rv_fx.h"
#include "rv_mesh.h"
#include "rv_world.h"

#include <stdbool.h>
#include <stdint.h>

#define RG_FOES   24
#define RG_SHOTS  96
#define RG_ITEMS  24
#define RG_PATH   12

enum { RG_HUNT = 0, RG_RECON, RG_ESCORT, RG_SURVIVE, RG_DEFEND, RG_RESCUE, RG_COLLECT, RG_BOSS, RG_KINDS, RG_FREE = 15 };
#define RG_PER_WORLD 5
#define RG_MISSIONS  (RW_WORLDS * RG_PER_WORLD)

enum { RG_ST_COUNT = 0, RG_ST_RUN, RG_ST_DONE };

/* the upgrades, levels 0..3 each: performance, then weapons */
enum {
    RU_ENGINE = 0, RU_SUSP, RU_TIRES, RU_ARMOR,
    RU_RATE, RU_COOL, RU_POWER, RU_ROCKETS, RU_SHIELD,
    RU_UPS
};
#define RU_PERF 4               /* the first four are performance */

/* the looks: each a choice among RC_OPTS, bought once */
enum { RC_PAINT = 0, RC_STRIPE, RC_RIMS, RC_SHOTS, RC_FLAG, RC_KINDS };
#define RC_OPTS 6

/* what lies about: beacons, astronauts, crystals, repair boxes */
enum { RI_BEACON = 0, RI_ASTRO, RI_CRYSTAL, RI_REPAIR };

/* events for the sound and the banners, a bit each */
enum {
    RG_EV_FIRE = 1u << 0, RG_EV_HIT = 1u << 1, RG_EV_BLAST = 1u << 2, RG_EV_HURT = 1u << 3, RG_EV_ZAP = 1u << 4,
    RG_EV_COUNT = 1u << 5, RG_EV_GO = 1u << 6, RG_EV_POINT = 1u << 7, RG_EV_PICK = 1u << 8, RG_EV_RESCUE = 1u << 9,
    RG_EV_WIN = 1u << 10, RG_EV_LOST = 1u << 11, RG_EV_WAVE = 1u << 12, RG_EV_BOSS = 1u << 13, RG_EV_ROCKET = 1u << 14,
    RG_EV_LAND = 1u << 15, RG_EV_SHIELD = 1u << 16, RG_EV_REPAIR = 1u << 17, RG_EV_BASE = 1u << 18,
    RG_EV_HOT = 1u << 19, RG_EV_BIG_BLAST = 1u << 20,
};

/* why a mission ended badly */
enum { RG_FAIL_NONE = 0, RG_FAIL_WRECKED, RG_FAIL_TIME, RG_FAIL_TRUCK, RG_FAIL_ANTENNA };

typedef struct {
    float x, y, z;              /* the middle of the axles on the ground */
    float yaw;                  /* heading, radians */
    float v;                    /* forward speed, m/s */
    float vz;                   /* up, m/s: off a crest it flies */
    bool  air;
    float air_t;
    float steer;                /* the front wheels now, left + */
    float roll;                 /* the wheels' turn */
    float wheel_z[4];
    float f[3], r[3], u[3];     /* the body's frame, on the ground's slope */
    float aim_yaw, aim_pitch;   /* the turret, from the body */
    float armor, shield;        /* 0..1 the armour; the shield on top of it */
    float shield_t;             /* since the last hit */
    float heat;
    bool  hot;                  /* overheated: no shots until it cools */
    float reload, rocket_t;
    float muzzle;
    int   barrel;
    float hurt;
    bool  wrecked;
    float wreck_t;
    float damage;               /* all it took this mission, for the stars */
} rg_rover_t;

typedef struct {
    bool  on;
    int   kind;                 /* RM_MARTIAN.. */
    int   var;
    float scale;
    bool  boss;
    float x, y, z, yaw, v;
    float gait;
    float hp, hp_max;
    float hurt, muzzle;
    float shot_t;               /* until its next shot */
    float orbit;                /* which way it circles */
    float t;
    int   goal;                 /* what it goes for: 0 the rover, 1 the truck, 2 the antenna */
    float emerge;               /* the worm: 0 under .. 1 risen */
    int   phase;                /* the boss's phase */
    float phase_t;
    float spawn_t;              /* a boss's minions */
} rg_foe_t;

typedef struct {
    bool     on, mine;
    float    p[3], v[3];
    float    life;
    float    dmg;
    float    splash;            /* metres round the hit that also take it */
    int      home;              /* a rocket's target, -1 none */
    uint16_t col;
} rg_shot_t;

typedef struct {
    bool  on;
    int   kind;                 /* RI_* */
    float x, y, z;
    float t;
    bool  aboard;               /* an astronaut picked up */
} rg_item_t;

typedef struct {
    float x, y, yaw, v, roll;
    float hp;                   /* 0..1 */
    int   next;                 /* the path's next point */
    float hurt;
    bool  on;
    float f[3], r[3], u[3], z;
} rg_truck_t;

typedef struct {
    bool  on;
    float x, y, z;
    float hp;
    float hurt;
} rg_antenna_t;

/* the rover's numbers from its upgrades */
typedef struct {
    float vmax, accel, wall, steer, armor_k;
    float reload, heat_k, dmg, splash, rocket_s, shield_max;
} rg_stats_t;

typedef struct {
    int        mission, kind, world;     /* mission 0..24, -1 free */
    int        diff;                     /* 0..4: how hard */
    int        state;
    float      t;                        /* since ¡VAMOS!; counting down before */
    float      limit;                    /* a time limit, 0 none */
    rg_rover_t r;
    rg_stats_t st;
    rg_foe_t   foe[RG_FOES];
    rg_shot_t  shot[RG_SHOTS];
    rg_item_t  item[RG_ITEMS];
    rf_parts_t parts;
    rg_truck_t truck;
    rg_antenna_t ant;
    float      px[RG_PATH], py[RG_PATH];  /* the escort's road, or the beacons */
    int        npath;
    bool       lander;                   /* the ship (rescue, survive's end, the free drive's base) */
    float      lx, ly, lz, lyaw;
    /* the count */
    int        kills, goal, got;         /* destroyed; what is asked; what is done (beacons, crystals, astronauts) */
    int        aboard;
    int        boss;                     /* the boss's foe, -1 none */
    float      wave_t;
    int        wave;
    float      spawn_t;
    int        alive_max;
    /* the end */
    float      final_t;
    int        stars;
    bool       won;
    int        fail;
    float      par[3];
    int        credits;                  /* what this run earned */
    int        found;                    /* the free drive: crystals picked up */
    uint32_t   rng;
    float      flash;
    uint32_t   events;
    int        banner;                   /* an RT_W_ word, -1 none */
    float      banner_t;
    bool       at_base;                  /* the free drive: stopped on the base */
    bool       base_left;                /* ... and has left it since */
    /* the hands, -1..1 */
    float in_throttle, in_steer;
    float in_aim_x, in_aim_y;            /* the right cross (up: ahead) */
    bool  in_aim;                        /* held: turn the turret there and fire */
    bool  in_fire;                       /* fire where the turret looks */
    float in_turn;                       /* turn the turret by hand (L/R), rad/s */
    bool  autopilot;
    int   staged;                        /* development: 1 straight on slowly, 2 standing (pictures) */
    float stage_yaw;
    int   up[RU_UPS];
} rg_game_t;

/* The missions: their planet and kind */
int  rvg_mission_world(int mission);
int  rvg_mission_kind(int mission);

/* A drive on the planet just made: a mission or free (-1) */
void rvg_start(rg_game_t *g, const rw_world_t *w, int mission, const int up[RU_UPS]);
void rvg_step(rg_game_t *g, const rw_world_t *w, float dt);
/* the poses for the frame */
void rvg_rover_pose(const rg_game_t *g, rm_pose_t *ps, bool night);
void rvg_foe_pose(const rg_game_t *g, int i, rm_pose_t *ps);
void rvg_truck_pose(const rg_game_t *g, rm_pose_t *ps);
/* where the guns point, for the reticle */
void rvg_aim_point(const rg_game_t *g, float out[3]);
/* the next thing to go to, for the marker and the radar; false if none */
bool rvg_objective(const rg_game_t *g, float *x, float *y, float *z);
/* the free drive's base: the rover mended */
void rvg_repair(rg_game_t *g);
void rvg_stats(rg_stats_t *st, const int up[RU_UPS]);
/* development: the creatures lined up beside the rover, standing, for a picture */
void rvg_showcase(rg_game_t *g, const rw_world_t *w);

/* What is kept: stars, records, credits, upgrades, looks */
typedef struct {
    uint8_t  stars[RG_MISSIONS];
    uint32_t best_ms[RG_MISSIONS];
    int32_t  credits;
    uint8_t  up[RU_UPS];
    uint8_t  own[RC_KINDS];     /* the options bought, a bit each (the first is free) */
    uint8_t  sel[RC_KINDS];
} rg_save_t;

void rvg_load(rg_save_t *s);
void rvg_store(const rg_save_t *s);
int  rvg_total_stars(const rg_save_t *s);
int  rvg_world_needs(int world);
int  rvg_up_cost(int up, int level);
int  rvg_look_cost(int kind, int opt);
/* the looks' colours, 0xRRGGBB */
uint32_t rvg_look(int kind, int opt);
void rvg_fmt_time(char *b, int n, float t);
/* the rover's pose takes the looks from here */
void rvg_set_looks(const uint8_t sel[RC_KINDS]);
