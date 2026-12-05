/*
 * EXPLORADOR - what is drawn over the drive, inside the frame: the controls
 * under the thumbs (a round stick on the left drives, wherever the thumb
 * lands; a cross on the right turns the turret and fires while it is
 * held), the armour and the speed, the mission and its
 * count, a radar round the rover (heading up), the reticle where the guns
 * point, the planet's name when it is entered, pause and the camera in the
 * top corners. Sizes are in units of the frame's height / 240.
 */
#pragma once

#include "rv_text.h"

#include <stdbool.h>
#include <stdint.h>

enum { RH_BTN_PAUSE = 0, RH_BTN_VIEW, RH_BTNS };

#define RH_DOTS 24

typedef struct {
    float dx, dy;               /* metres from the rover, the world's axes */
    uint16_t col;
} rvh_dot_t;

typedef struct {
    float armor;                /* 0..1 */
    float heat;                 /* the guns, 0 cool .. 1 too hot */
    float kmh;
    float mv_x, mv_y;           /* the stick, -1..1 each (y up +) */
    bool  mv_on;
    float mv_bx, mv_by;         /* its base while held, frame px (where the thumb landed) */
    float aim_x, aim_y;         /* the right cross */
    bool  aim_on;
    bool  reticle;
    float ret_x, ret_y;         /* frame px */
    float yaw;                  /* the rover's heading, for the radar */
    rvh_dot_t dot[RH_DOTS];
    int   ndot;
    float shield;               /* 0..1 of the armour's bar, over it */
    bool  hot;
    /* the mission */
    int   kind;                 /* RG_*, RG_FREE */
    int   got, goal;            /* what is done of what is asked */
    float bar;                  /* the truck's, the antenna's or the boss's, 0..1; < 0 none */
    int   bar_word;             /* its name: an RT_W_ word */
    float to_go;                /* the escort: metres left, < 0 none */
    float clock;                /* seconds since ¡VAMOS! (negative: the count) */
    float limit;                /* 0 none */
    int   credits;              /* the free drive's purse */
    int   banner;               /* an RT_W_ word, -1 none */
    float banner_t;
    bool  done;
    /* the next thing to go to */
    bool  mark, mark_on;        /* there is one; it is on the frame */
    float mark_x, mark_y, mark_dx, mark_dy, mark_d;
    int   planet;               /* RT_W_OXIDO.. */
    float intro_t;              /* seconds since the planet was entered */
    uint8_t pressed;            /* the buttons held, a bit each */
    int   fps10;
    bool  touch_ui;             /* draw the controls (not with a gamepad) */
    float hint_a;               /* the words under the controls, 0 gone .. 1 (only the first seconds) */
} rvh_state_t;

typedef struct {
    int W, H;
    float u;
    int btn_x[RH_BTNS], btn_y, btn_s;
    float mv_x, mv_y, aim_x, aim_y;   /* the stick's home, the cross's centre */
    float stick_r;                    /* how far the stick's knob goes */
    float cross_r;                    /* an arm's reach */
    float radar_x, radar_y, radar_r;
} rvh_layout_t;

void rvh_layout(rvh_layout_t *L, int W, int H);
/* rows Y0..Y1-1 only: each core draws its band */
void rvh_draw(const rvh_layout_t *L, const rvh_state_t *s, const rvt_set_t *t, uint16_t *out, int Y0, int Y1);
