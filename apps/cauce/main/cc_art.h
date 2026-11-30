/*
 * CAUCE - the art, drawn in code into plain buffers (no LVGL, so the bench
 * can draw it too).
 *
 *   the box     a walnut frame, mitred at the corners and screwed with brass,
 *               round a tray lined with green felt; the frame's lip throws
 *               a shadow on the felt. RGB565, painted once.
 *   a piece     one square of RGB565A8: wood with its grain (each piece its
 *               own), stained red for the entry and blue for the exit, or
 *               granite, or brushed steel; the channel carved into it as a U
 *               lit from the upper left; the bevel; screws in the corners of
 *               whatever is screwed down; the well and the arrow of the
 *               entry, the drop of the exit with its brass ring. Round the
 *               rounded square, its own soft shadow on the felt.
 *   the ball    a polished steel ball with its shadow, RGB565A8, drawn every
 *               frame it moves: what it mirrors stays put while a few faint
 *               marks on the steel turn with it, so it is seen to roll.
 *   the stars   a five-pointed star in gold and in grey, RGB565A8.
 *   a thumb     a level drawn small and flat for the level list, RGB565.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "cc_game.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The wood's waves come from a sine table that the caller keeps (256
 * floats, in PSRAM with the rest: static data would go to internal RAM). */
#define CC_ART_LUT_BYTES (256 * sizeof(float))
void cc_art_init(float *lut);

/* The colours of things the app draws with LVGL around the art. */
#define CC_ART_FELT   0x1C3A2C      /* the tray's felt, roughly           */
#define CC_ART_BG     0x120D0A      /* what lies outside the box          */

/* The frame's width for a tray of side 'inner'. */
int  cc_art_frame(int inner);

/* The box: w x h, with the tray's inside at (ix, iy), side 'inner'. 'seed'
 * picks the walnut's grain. */
void cc_art_box(uint16_t *fb, int w, int h, int ix, int iy, int inner, uint32_t seed);

/* The wood of the movable pieces: 0 maple (4x4), 1 cherry (5x5), 2 ash (6x6). */
void cc_art_set_wood(int wood);

/* The piece on 'cell' of b, s x s, RGB565A8 (s*s*3 bytes). 'seed' picks
 * its grain. */
void cc_art_piece(uint8_t *out, int s, const cc_board_t *b, int cell, uint32_t seed);

/* The ball for pieces of side s: a sprite of cc_art_ball_size(s) a side,
 * RGB565A8, the ball's centre cc_art_ball_center(s) from its top-left.
 * m is the ball's turn (3x3, row-major, NULL for none), 'scale' shrinks it
 * as it falls (1 = on the board) and 'dark' darkens it (0..1). */
int   cc_art_ball_d(int s);
int   cc_art_ball_size(int s);
float cc_art_ball_center(int s);
void  cc_art_ball(uint8_t *out, int s, const float *m, float scale, float dark);

/* A star of side 'size', RGB565A8 (size*size*3 bytes). */
void cc_art_star(uint8_t *out, int size, bool lit);

/* A level drawn flat, size x size, RGB565, for the level list. 'dim'
 * darkens it (a level not open yet). */
void cc_art_thumb(uint16_t *out, int size, const cc_board_t *b, bool dim);

#ifdef __cplusplus
}
#endif
