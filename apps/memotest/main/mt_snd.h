/*
 * PAREJAS - the sound: a handful of voices (filtered noise and tones)
 * mixed into the streaming speaker from the game's frame timer. Every sound
 * is made here; there are no sample files. Without the stream (another app
 * holds the speaker) it falls back to the system's beeps.
 */
#pragma once

#include <stdbool.h>

typedef enum {
    MT_SND_FLIP = 0,    /* a card turned over: the swish of cardboard */
    MT_SND_BACK,        /* turned face down again */
    MT_SND_MATCH,       /* a pair */
    MT_SND_MISS,        /* not a pair */
    MT_SND_TAP,         /* a button */
    MT_SND_DEAL,        /* a card lands on the table */
    MT_SND_STAR,        /* a star of the results (pitch rises with 'n') */
    MT_SND_WIN,
    MT_SND_LOSE,
    MT_SND_TURN,        /* the other player's turn */
} mt_snd_t;

void mt_snd_open(void);
void mt_snd_close(void);
void mt_snd_enable(bool on);
bool mt_snd_enabled(void);
void mt_snd_play(mt_snd_t id, int n);
/* Keeps the stream fed: call every frame. */
void mt_snd_pump(void);
