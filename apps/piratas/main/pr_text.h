/*
 * CORSARIO - words and numbers inside the frame (Planeo's).
 *
 * The frame is small (426 x 240 by default) and the panel shows it three
 * times larger, so the words are drawn into it at its own size. LVGL
 * renders each word once, in the language of the moment, into an alpha
 * mask (prt_build, LVGL's thread); the worker draws the masks with a dark
 * edge (prt_draw). Numbers are drawn glyph by glyph from masks of
 * "0123456789:.,/+-" made the same way.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

enum { PT_S = 0, PT_M, PT_L, PT_SIZES };

/* the words, each in every size */
enum {
    PT_W_BUOYS = 0, PT_W_SMUGGLE, PT_W_RACE, PT_W_ATTACK, PT_W_FREE,
    PT_W_GO, PT_W_FINISH, PT_W_WIN, PT_W_LOST, PT_W_LOADED, PT_W_DELIVERED,
    PT_W_SUNK, PT_W_YOU_SUNK, PT_W_AGROUND, PT_W_IRONS, PT_W_HIT, PT_W_RECORD,
    PT_W_KN, PT_W_M, PT_W_FIRST, PT_W_SECOND, PT_W_THIRD, PT_W_FOURTH,
    PT_W_TOLOAD, PT_W_TODELIVER, PT_W_PORT, PT_W_SPOTTED, PT_W_TIMEUP, PT_W_LAST,
    PT_W_REPAIRED, PT_W_SHIPS, PT_W_CARGO_LOST,
    PT_WORDS
};

#define PT_DIGITS "0123456789:.,/+-"
#define PT_NDIG   16

typedef struct {
    uint8_t *a;                 /* the word's cover, 0..32, w x h */
    uint8_t *e;                 /* its dark edge, 0..32, (w + 2) x (h + 2) from (-1, -1) */
    int16_t  w, h;
} prt_mask_t;

typedef struct {
    prt_mask_t word[PT_SIZES][PT_WORDS];
    prt_mask_t dig[PT_SIZES][PT_NDIG];
    int       frame_h;            /* the frame height they were made for */
    bool      ok;
} prt_set_t;

/* LVGL's thread: every word for frames of height H (the sizes follow) */
bool prt_build(prt_set_t *t, int H);
void prt_free(prt_set_t *t);

enum { PT_LEFT = 0, PT_CENTER, PT_RIGHT };

/* A mask at (x, y) (its top; x as align says), colour 565, with a dark
 * edge, on rows Y0..Y1-1 only (each core draws its band); returns its width */
int prt_draw(uint16_t *out, int W, int Y0, int Y1, const prt_mask_t *m, int x, int y, uint16_t col, int align);
/* A number or a time ("1:23.4", "120"): only PT_DIGITS */
int prt_num(uint16_t *out, int W, int Y0, int Y1, const prt_set_t *t, int size, const char *s, int x, int y, uint16_t col,
           int align);
int prt_num_w(const prt_set_t *t, int size, const char *s);
