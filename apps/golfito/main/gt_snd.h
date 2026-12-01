/*
 * GOLFITO - the sounds, all made by the app.
 *
 * A mixer on a thread of its own (never the frame timer: a heavy frame left
 * the speaker without samples in Ruedas and Cauce) with a lock round its
 * voices. The game asks for one-off sounds (the putt, a wall, the cup, the
 * applause...) and sets three that go on by themselves: the ball rolling,
 * a magnet's hum, and the course's ambience (surf and gulls, a music box,
 * birds and insects, the station's hum, the fair's organ, the deep sea).
 */
#pragma once

#include <stdbool.h>

enum {
    GT_S_PUTT = 0,
    GT_S_WALL,
    GT_S_MOVER,
    GT_S_BUMPER,
    GT_S_CUP,
    GT_S_LIP,
    GT_S_SPLASH,
    GT_S_VOID,
    GT_S_SAND,
    GT_S_PORTAL,
    GT_S_BOOST,
    GT_S_CLAP,
    GT_S_FANFARE,
    GT_S_ACE,
    GT_S_BOGEY,
    GT_S_TAP,
    GT_S_STAR,
    GT_S_TURN,
    GT_S_WHOOSH,
};

void gt_snd_open(void);
void gt_snd_close(void);
void gt_snd_enable(bool on);
bool gt_snd_enabled(void);
/* v: how hard, 0..100; for GT_S_STAR, which star */
void gt_snd_play(int id, int v);
/* -1: none */
void gt_snd_ambience(int theme);
/* 0..100, followed smoothly */
void gt_snd_roll(int level);
void gt_snd_hum(int level);
/* quiet while a panel is over the game */
void gt_snd_pause(bool on);
