/*
 * PAREJAS - the themes: eighteen pictures and a back for each, painted in
 * code with the shapes of mt_gfx.h. No image files, nobody's drawings.
 */
#pragma once

#include "mt_gfx.h"

#define MT_THEMES   5
#define MT_SYMS     18      /* the 6 x 6 board needs eighteen pairs */

enum { MT_TH_ANIMALS = 0, MT_TH_FLAGS, MT_TH_FOOD, MT_TH_FACES, MT_TH_SHAPES };

/* The theme's name, untranslated (a N_() key) */
const char *mt_theme_name(int theme);
/* The colour of its back, for the menu */
uint32_t mt_theme_color(int theme);

/* Paints a whole card (its background included) in the rectangle x, y, w, h
 * of the canvas. The caller clips it to the card's rounded outline. */
void mt_art_face(mt_cv_t *c, float x, float y, float w, float h, int theme, int sym);
void mt_art_back(mt_cv_t *c, float x, float y, float w, float h, int theme);

/* A whole card as an image: the card of cw x ch with its resting shadow,
 * in a margin of m px. sym < 0 is the back. Allocates the image if it has
 * no pixels yet (it must then be (cw + 2m) x (ch + 2m) when it has). */
bool mt_art_card(mt_img_t *im, int cw, int ch, int m, int theme, int sym);

/* A five-pointed star for the results, gold or grey, centred in the canvas */
void mt_art_star(mt_cv_t *c, bool lit);
