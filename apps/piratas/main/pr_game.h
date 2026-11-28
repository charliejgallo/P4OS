/*
 * CORSARIO - the game: the ships at sea, the guns, and what each voyage asks.
 *
 * The player's ship is the first; the others sail by a helmsman of their
 * own (to a point, round the land, tacking when the wind is ahead) with a
 * part to play: a trader going about its business, a navy ship that hunts
 * the player, a rival in a race, a ghost.
 *
 * Guns fire a broadside from one side: every port of that side throws a
 * ball, aimed (the player's too, a little) at the nearest enemy abeam on
 * that side, or straight out. A side reloads in a few seconds. A ball that
 * strikes a hull takes off some of it and throws splinters; a ship with
 * little left burns and lists; with nothing left it sinks.
 *
 * The missions, each in its world:
 *   - Boyas: a course of buoys, in order, against the clock;
 *   - Contrabando: cargo from one port to another before time runs out,
 *     past navy ships that chase whoever they see;
 *   - Regata: the same kind of course against rival ships, in the later
 *     worlds with their guns run out;
 *   - Ataque: a convoy to sink, its escort firing back.
 * And the free voyage: any world, ports to put in at, traders about.
 */
#pragma once

#include "pr_boat.h"
#include "pr_fx.h"
#include "pr_sea.h"
#include "pr_ship.h"
#include "pr_world.h"

#include <stdbool.h>
#include <stdint.h>

#define PG_SHIPS    7
#define PG_BALLS    56
#define PG_MAXPTS   16
#define PG_BUOY_R   18.0f       /* metres from a buoy that count as rounding it */
#define PG_PORT_R   45.0f       /* a port's mooring: inside it, slow, is in port */

enum { PG_BUOYS = 0, PG_SMUGGLE, PG_RACE, PG_ATTACK, PG_KINDS, PG_FREE = 9 };
#define PG_MISSIONS (PW_WORLDS * PG_KINDS)

enum { PG_PLAYER = 0, PG_TRADER, PG_NAVY, PG_RIVAL, PG_ESCORT, PG_CONVOY };
enum { PG_ST_COUNT = 0, PG_ST_SAIL, PG_ST_DONE };

/* events for the sound and the banners, a bit each */
enum {
    PG_EV_FIRE = 1, PG_EV_SPLASH = 2, PG_EV_HIT = 4, PG_EV_HURT = 8, PG_EV_SUNK = 16, PG_EV_YOU_SUNK = 32,
    PG_EV_BUOY = 64, PG_EV_LOAD = 128, PG_EV_DELIVER = 256, PG_EV_FINISH = 512, PG_EV_GO = 1024,
    PG_EV_COUNT = 2048, PG_EV_AGROUND = 4096, PG_EV_PORT = 8192, PG_EV_SPOTTED = 16384, PG_EV_FAR_FIRE = 32768,
    PG_EV_THUNDER = 65536, PG_EV_LOST = 131072,
};

/* the upgrades a port sells, levels 0..3 each */
enum { PG_UP_SAILS = 0, PG_UP_HULL, PG_UP_GUNS, PG_UP_RELOAD, PG_UPS };

typedef struct {
    bool       on;
    int        role;
    pv_boat_t  b;
    uint32_t   hull, paint, sail;
    bool       ghost;
    pf_trail_t trail;
    int        guns;                /* ports a side */
    float      reload[2];           /* seconds left, port and starboard */
    float      reload_s;            /* seconds a side takes */
    float      dmg;                 /* hull a ball takes off */
    /* the helmsman */
    float      tx, ty;              /* where it sails */
    int        next;                /* a race's next buoy */
    float      think;
    bool       give_way;
    int        tack;                /* the tack it keeps, +1 or -1 */            /* easing its sails to let another pass */
    float      burn;                /* the smoke's clock */
    float      sunk_t;
    bool       hostile;
    float      seen;                /* a navy ship: how long it has seen the player */
} pg_ship_t;

typedef struct {
    bool  on;
    int   owner;
    float p[3], v[3];
    float life;
} pg_ball_t;

typedef struct {
    float x, y;
} pg_pt_t;

typedef struct {
    int      mission, kind, world;  /* mission 0..19, or -1 free */
    int      state;
    float    t;                     /* the clock: since ¡ZARPAMOS!, counting down before */
    float    limit;                 /* a time limit, 0 none */
    pg_ship_t s[PG_SHIPS];
    pg_ball_t ball[PG_BALLS];
    pf_parts_t parts;
    /* the course: buoys, or the ports of a delivery */
    pg_pt_t  pt[PG_MAXPTS];
    int      npt, next;
    bool     carrying;
    int      targets, sunk;         /* the attack: ships to sink, sunk */
    int      place;                 /* the race: the player's place now */
    /* the end */
    float    final_t;
    int      stars;
    bool     won;
    float    par[3];
    int      gold;                  /* what it pays */
    int      fail;                  /* why it was lost: a PT_W_ word, -1 none */
    uint32_t events;
    float    banner_t;
    int      banner;
    float    thunder_t, flash;
    int      in_port;               /* the port the player is moored at, -1 none */
    float    port_t;
    float    lean;                  /* where the nearest enemy is: -1 port, 1 starboard, 0 none */
    int      up[PG_UPS];
} pg_game_t;

/* The mission's world, and kind */
int  prm_mission_world(int mission);
int  prm_mission_kind(int mission);

/* A voyage in the world just made: a mission or free (-1), with the
 * player's upgrades */
void prm_start(pg_game_t *g, const pw_world_t *w, const ps_sea_t *sea, int mission, const int up[PG_UPS]);
void prm_step(pg_game_t *g, const pw_world_t *w, const ps_sea_t *sea, float t, float dt);
/* The player's broadside: side 0 port, 1 starboard; false if not loaded */
bool prm_fire(pg_game_t *g, int ship, int side, const ps_sea_t *sea, const pw_world_t *w);
/* A helmsman for a ship: to (tx, ty) round the land, tacking when the wind
 * is ahead */
void prm_steer(pg_ship_t *s, const pw_world_t *w, float tx, float ty, float dt);
/* Mends the player's ship (a port does) */
void prm_repair(pg_game_t *g);
/* the player's ship's upgrades as numbers */
void prm_apply_upgrades(pg_ship_t *s, const int up[PG_UPS]);

/* Records: stars, the best time and the gold, kept in preferences */
typedef struct {
    uint8_t  stars[PG_MISSIONS];
    uint32_t best_ms[PG_MISSIONS];
    int32_t  gold;
    uint8_t  up[PG_UPS];
} pg_save_t;

void prm_load(pg_save_t *s);
void prm_store(const pg_save_t *s);
int  prm_total_stars(const pg_save_t *s);
int  prm_world_needs(int world);
/* what the next level of an upgrade costs, 0 at the top */
int  prm_up_cost(int up, int level);
void prm_fmt_time(char *b, int n, float t);
