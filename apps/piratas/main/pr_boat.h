/*
 * CORSARIO - a ship under sail: how the wind drives it, how it turns and
 * floats, and the camera that follows it.
 *
 * The wind matters as it does at sea, simplified for a game: the angle
 * between the bow and where the wind comes from decides how much the sails
 * can give (nothing head to wind, the most on a broad reach, a little less
 * running before it), the wind's strength how fast that is, and the canvas
 * set how much of it the ship takes. The rudder bites with the speed: a
 * ship that has stopped does not turn. It heels to leeward and in the
 * turns, and rides the waves: its height, pitch and roll follow the sea
 * under its bow, its stern and its sides, through springs.
 */
#pragma once

#include "pr_render.h"
#include "pr_sea.h"
#include "pr_ship.h"
#include "pr_world.h"

#include <stdbool.h>

enum { PV_CHASE = 0, PV_FAR, PV_DECK, PV_VIEWS };

/* what happened in a step, a bit each */
enum { PV_EV_AGROUND = 1, PV_EV_SCRAPE = 2 };

typedef struct {
    int   cls;
    float len, beam;
    float x, y, yaw;            /* metres, radians */
    float v;                    /* forward, m/s */
    float yawrate;
    float z, pitch, roll;       /* the floating pose (pitch: bow up +, roll: starboard down +) */
    float zv, pv, rv;
    float heel;
    float f[3], r[3], u[3];     /* the axes */
    /* the hands */
    float in_sail;              /* the canvas asked for, 0..1 */
    float in_rud;               /* -1 port .. 1 starboard */
    float sail, rud;            /* as they are */
    /* the wind as the ship feels it */
    float wind_dir, wind;
    float awa;                  /* the wind's angle from the bow, + from port */
    float eff;                  /* what the sails give at that angle, 0..1 */
    /* the rig's look */
    float trim, fill, flutter, flag_a;
    /* the hull */
    float hp, hp_max;
    float speed_k, turn_k;      /* the upgrades */
    float vmax;
    float list;                 /* a damaged ship lists a little */
    float scrape_t;
    bool  sunk;
    float sink;                 /* metres gone under */
    uint32_t events;
    /* the camera */
    int   view;
    bool  cam_ok;
    float cam_yaw, cam_x, cam_y;
} pv_boat_t;

void  prv_init(pv_boat_t *b, int cls, float x, float y, float yaw);
/* What the sails give with the wind at angle a off the bow (radians, either side) */
float prv_polar(float a);
void  prv_step(pv_boat_t *b, const pw_world_t *w, const ps_sea_t *sea, float t, float dt);
/* The axes from the heading, the pitch and the roll */
void  prv_axes(pv_boat_t *b);
/* The ship's pose for the renderer, on a sea of level wl (the colours left
 * to the caller) */
void  prv_pose(const pv_boat_t *b, pb_pose_t *ps, float t, float wl);
void  prv_camera(pv_boat_t *b, const pw_world_t *w, float dt, float t, pr_cam_t *cam);
/* A heading in [-pi, pi] */
float prv_wrap(float a);
