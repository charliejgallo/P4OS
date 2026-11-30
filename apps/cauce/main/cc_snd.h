/*
 * CAUCE - the sound, all of it made here: filtered noise and tones mixed
 * into the streaming speaker from the game's frame timer. Besides the
 * one-shot sounds there are two that last: wood rubbing on wood while a
 * piece moves, and the ball rolling, each following a speed the game sets
 * every frame. Without the stream (another app holds the speaker) it falls
 * back to the system's beeps for the few that matter.
 */
#pragma once

#include <stdbool.h>

typedef enum {
    CC_SND_KNOCK = 0,   /* a piece lands against another, or the frame       */
    CC_SND_BLOCKED,     /* a tap on something screwed down: a dull click     */
    CC_SND_SEAM,        /* the ball runs over the seam between two pieces    */
    CC_SND_LEAVE,       /* the ball leaves its well                          */
    CC_SND_DROP,        /* the ball falls into the exit: clunk and rattle    */
    CC_SND_STAR,        /* a star of the results; n = which (0..2)           */
    CC_SND_WIN,         /* a level solved                                    */
    CC_SND_TAP,         /* a button                                          */
    CC_SND_UNDO,        /* a move taken back                                 */
} cc_snd_t;

void cc_snd_open(void);
void cc_snd_close(void);
void cc_snd_enable(bool on);
bool cc_snd_enabled(void);
void cc_snd_play(cc_snd_t id, int n);

/* The lasting sounds: 0 is silent, 1 is a piece pushed briskly or the ball
 * at full speed. They glide to the new value. */
void cc_snd_scrape(float speed);
void cc_snd_roll(float speed);

/* Keeps the stream fed: call every frame. */
void cc_snd_pump(void);
