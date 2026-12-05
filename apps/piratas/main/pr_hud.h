/*
 * CORSARIO - what is drawn over the voyage, inside the frame: the speed and
 * the hull, a chart round the ship (heading up: the islands, the ports, the
 * other ships, the next mark, and the wind on its rim, coloured by what the
 * sails can give), the mission's state and its clock, the banners, the
 * arrow to the next mark, and the hands' controls: the wheel under the
 * left thumb, the sails and the two broadsides under the right, pause and
 * camera in the top corners. Sizes are in units of the frame's height / 240.
 */
#pragma once

#include "pr_text.h"
#include "pr_world.h"

#include <stdbool.h>
#include <stdint.h>

enum { PH_BTN_PAUSE = 0, PH_BTN_VIEW, PH_BTNS };

#define PH_DOTS 12

typedef struct {
    float dx, dy;               /* metres from the ship, the world's axes */
    uint16_t col;
    uint8_t  big;
} prh_dot_t;

typedef struct {
    float speed_kn;
    float hp;                   /* 0..1 */
    float sail;                 /* asked, 0..1 */
    float sail_now;
    float rud;                  /* -1..1 */
    bool  rud_on;
    float rud_bx;               /* the wheel's base where the thumb landed, frame px */
    float reload[2];            /* 0 loaded .. 1 just fired */
    float eff;                  /* what the sails give */
    float awa;                  /* the wind off the bow, + from port */
    float yaw;                  /* the heading, for the chart */
    float x, y;                 /* where, for the chart's land */
    const pw_world_t *world;
    prh_dot_t dot[PH_DOTS];
    int   ndot;
    uint8_t pressed;            /* buttons held, a bit each (the two fires: bits 4 and 5) */
    /* the mission */
    int   kind;                 /* PG_*, PG_FREE */
    int   next, npt;
    float clock;                /* seconds (negative: the countdown) */
    float limit;                /* a time limit, 0 none */
    bool  done, carrying;
    int   place, rivals;
    int   sunk, targets;
    int   gold;
    int   banner;               /* a PT_W_ word, -1 none */
    float banner_t;
    bool  irons;
    bool  target, target_on;
    float tx, ty, tdist, tdx, tdy;
    int   fps10;
    int   res_w, res_h;
} prh_state_t;

typedef struct {
    int W, H;
    float u;
    int btn_x[PH_BTNS], btn_y, btn_s;
    int sail_x0, sail_x1, sail_y0, sail_y1;
    float fire_x[2], fire_y, fire_r;   /* the two broadsides: port, starboard */
    float wheel_x, wheel_y, wheel_r;   /* its home */
    float map_x, map_y, map_r;
} prh_layout_t;

void prh_layout(prh_layout_t *L, int W, int H);
/* rows Y0..Y1-1 only: each core draws its band */
void prh_draw(const prh_layout_t *L, const prh_state_t *s, const prt_set_t *t, uint16_t *out, int Y0, int Y1);
/* A line of the pixel font (upper case ASCII), scale s, with an edge */
int  prh_text(uint16_t *out, int W, int Y0, int Y1, int x, int y, int s, const char *txt, uint16_t col);
int  prh_text_w(const char *txt, int s);
