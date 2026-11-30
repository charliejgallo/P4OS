/*
 * RUEDAS - the sound: a handful of voices (filtered noise and tones) mixed
 * into the streaming speaker on a thread of its own. Every sound is made
 * here; there are no sample files. Without the stream (another app holds
 * the speaker) it falls back to the system's beeps.
 */
#pragma once

#include <stdbool.h>

typedef enum {
    RD_SND_TICK = 0,    /* a bead passes a slot                          */
    RD_SND_SEAT,        /* a wheel settles on its slots                  */
    RD_SND_LIFT,        /* a wheel taken in hand                         */
    RD_SND_UNDO,
    RD_SND_PEARL,       /* a pearl lands on a crossing ('n' raises it)   */
    RD_SND_TAP,         /* a button                                      */
    RD_SND_LOCKED,      /* a level not open yet                          */
    RD_SND_ROLL,        /* the beads rolling in when a level opens       */
    RD_SND_SPIN,        /* a wheel's lap of honour ('n': which wheel)    */
    RD_SND_STAR,        /* a star of the results ('n': which)            */
    RD_SND_WIN,
} rd_snd_t;

void rd_snd_open(void);
void rd_snd_close(void);
void rd_snd_enable(bool on);
bool rd_snd_enabled(void);
void rd_snd_play(rd_snd_t id, int n);
/* Feeds the stream from the frame timer, only if the mixer's thread could
 * not start: call every frame anyway. */
void rd_snd_pump(void);
