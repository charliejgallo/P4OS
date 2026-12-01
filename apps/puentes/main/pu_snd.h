/*
 * PUENTES - the sounds, all made by the app: wood that creaks and snaps,
 * steel that groans and rings, a cable's twang, the splash, the engines.
 */
#pragma once

#include <stdbool.h>

typedef enum {
    PU_SND_CLICK = 0,
    PU_SND_PLACE,
    PU_SND_DELETE,
    PU_SND_BAD,
    PU_SND_UNDO,
    PU_SND_BREAK_WOOD,
    PU_SND_BREAK_STEEL,
    PU_SND_BREAK_CABLE,
    PU_SND_BREAK_ROAD,
    PU_SND_SPLASH,
    PU_SND_WIN,
    PU_SND_LOSE,
    PU_SND_STAR,
    PU_SND_HORN,
    PU_SND_BOAT,
} pu_snd_t;

/* The system pulls the sound (aos_hal_snd_open): nothing to call per frame */
void pu_snd_open(void);
void pu_snd_close(void);
void pu_snd_enable(bool on);
void pu_snd_play(pu_snd_t id, int n);
/* The continuous ones, set every frame: the engine (0: none, 1 a car,
 * 2 a heavy one, 3 a train; load 0..1, speed 0..1), and how much the
 * bridge is suffering (0..1: wood creaks, steel groans). */
void pu_snd_engine(int kind, float load, float speed);
void pu_snd_strain(float wood, float steel);
