/*
 * CORSARIO - the sound, made as it plays (Planeo's way): the sea against the
 * hull (noise that grows and brightens with the speed, and breathes with
 * the swell), the wind in the rigging, the timbers creaking, the sails
 * flapping head to wind; and the cues: a broadside, a splash, a hit, the
 * thunder, the port's bell, the mission's. 16 kHz, pulled by the system's
 * sound thread (aos_hal_snd_open, firmware 0.37) with 50 ms queued, so a
 * slow frame does not break it.
 */
#pragma once

#include <stdbool.h>

enum {
    PX_FIRE = 0, PX_FAR_FIRE, PX_SPLASH, PX_HIT, PX_HURT, PX_SUNK, PX_BUOY, PX_LOAD, PX_DELIVER, PX_COUNT, PX_GO,
    PX_FINISH, PX_LOST, PX_CLICK, PX_THUNDER, PX_BELL, PX_AGROUND, PX_SPOTTED,
};

void prx_open(void);
void prx_close(void);
void prx_enable(bool on);
/* speed m/s, wind m/s, flap 0..1 (the sails head to wind), sailing false: quiet */
void prx_set(float speed, float wind, float flap, float heel, bool sailing);
void prx_cue(int id);
