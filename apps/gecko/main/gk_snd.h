/*
 * GECKO - the sound, made as it plays (Planeo's and Corsario's way): the
 * cues of the run and a little music of the app's own for each world, both
 * synthesised here (nothing recorded, nothing borrowed). 16 kHz, pulled by
 * the system's sound thread (aos_hal_snd_open, firmware 0.37), which keeps
 * 50 ms queued whatever the frames do; the calls below take the voices'
 * lock.
 *
 * The music is a loop of four bars made from each world's seed: a scale, a
 * melody that walks it, a bass on the beats and a drum pattern, played by
 * that world's instrument (a marimba in the jungle, a plucked string in the
 * temple and the desert, bells on the glacier). The tempo follows the
 * gecko's speed.
 */
#pragma once

#include <stdbool.h>

enum {
    GX_COIN = 0, GX_JUMP, GX_SLIDE, GX_LANE, GX_TURN, GX_CRASH, GX_FALL, GX_RECORD, GX_WORLD,
    GX_CLICK, GX_GO, GX_OVER,
};

void gks_open(void);
void gks_close(void);
void gks_enable(bool sfx, bool music);
/* running: the steps and the music's tempo; speed in m/s; world TH_*;
 * music_on: the menu plays it too, slower */
void gks_set(bool running, float speed, int world, bool music_on);
void gks_cue(int id);
