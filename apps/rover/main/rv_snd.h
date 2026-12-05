/*
 * EXPLORADOR - the sound, made as it plays (Corsario's way): the engine (a
 * growl whose pitch follows the speed, rougher off the ground), the wind
 * of the planet, the tyres on the ground; and the cues: the guns' zap, the
 * creatures' shots, hits, blasts, a rocket, the shield, the pickups, the
 * mission's. 16 kHz, pulled by the system's sound thread (aos_hal_snd_open,
 * firmware 0.37) with 50 ms queued.
 */
#pragma once

#include <stdbool.h>

enum {
    RX_FIRE = 0, RX_ZAP, RX_HIT, RX_HURT, RX_BLAST, RX_BIG_BLAST, RX_ROCKET, RX_SHIELD, RX_PICK, RX_POINT, RX_RESCUE,
    RX_REPAIR, RX_COUNT, RX_GO, RX_WIN, RX_LOST, RX_WAVE, RX_BOSS, RX_LAND, RX_CLICK, RX_BASE, RX_HOT, RX_BUY,
};

void rvx_open(void);
void rvx_close(void);
void rvx_enable(bool on);
/* speed m/s, throttle 0..1, in the air, the wind 0..1; driving false: quiet */
void rvx_set(float speed, float throttle, bool air, float wind, bool driving);
void rvx_cue(int id);
