/*
 * GOLFITO - cheap maths for the loops that run once per pixel or per cell.
 *
 * On the board floorf, sinf, cosf and fmodf are library calls (dozens to
 * hundreds of cycles each) and the painter called them for every pixel of a
 * hole: a hole took 13-17 s to paint. Here a floor is an int conversion and
 * a sine is a lookup in a 1024-entry table with a linear step.
 *
 * And what lets a long job share the board: gt_yield_hook, called every few
 * rows (the app sleeps a millisecond in it, so the idle task, the panel's
 * refresh and the watchdog get their turn), gt_abort (the app is closing:
 * stop as soon as possible) and gt_progress (0..1000, for the bar).
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

extern void (*gt_yield_hook)(void);
extern volatile bool gt_abort;
extern volatile int gt_progress;

static inline void gt_yield(void)
{
    if (gt_yield_hook) gt_yield_hook();
}

static inline float gt_floor(float x)
{
    int i = (int)x;
    return (float)(x < (float)i ? i - 1 : i);
}

static inline int gt_ifloor(float x)
{
    int i = (int)x;
    return x < (float)i ? i - 1 : i;
}

static inline float gt_fmod(float x, float m)
{
    return x - gt_floor(x / m) * m;
}

extern float gt_sin_tab[1025];
void gt_fast_init(void);

static inline float gt_sin(float x)
{
    /* 1024 entries a turn */
    float u = x * 162.97466f;
    int i = gt_ifloor(u);
    float t = u - (float)i;
    i &= 1023;
    return gt_sin_tab[i] + (gt_sin_tab[i + 1] - gt_sin_tab[i]) * t;
}

static inline float gt_cos(float x)
{
    return gt_sin(x + 1.5707963f);
}
