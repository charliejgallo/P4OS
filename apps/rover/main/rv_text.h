/*
 * EXPLORADOR - words and numbers inside the frame (Planeo's).
 *
 * The frame is small (426 x 240 by default) and the panel shows it three
 * times larger, so the words are drawn into it at its own size. LVGL
 * renders each word once, in the language of the moment, into an alpha
 * mask (rvt_build, LVGL's thread); the worker draws the masks with a dark
 * edge (rvt_draw). Numbers are drawn glyph by glyph from masks of
 * "0123456789:.,/+-" made the same way.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

enum { RT_S = 0, RT_M, RT_L, RT_SIZES };

/* the words, each in every size */
enum {
    RT_W_OXIDO = 0, RT_W_ESCARCHA, RT_W_ESPORA,
    RT_W_HUNT, RT_W_HUNT_GOAL, RT_W_ALIENS, RT_W_MOVE, RT_W_AIM, RT_W_KMH, RT_W_ARMOR, RT_W_FREE,
    RT_WORDS
};

#define RT_DIGITS "0123456789:.,/+-"
#define RT_NDIG   16

typedef struct {
    uint8_t *a;                 /* the word's cover, 0..32, w x h */
    uint8_t *e;                 /* its dark edge, 0..32, (w + 2) x (h + 2) from (-1, -1) */
    int16_t  w, h;
} rvt_mask_t;

typedef struct {
    rvt_mask_t word[RT_SIZES][RT_WORDS];
    rvt_mask_t dig[RT_SIZES][RT_NDIG];
    int       frame_h;            /* the frame height they were made for */
    bool      ok;
} rvt_set_t;

/* LVGL's thread: every word for frames of height H (the sizes follow) */
bool rvt_build(rvt_set_t *t, int H);
void rvt_free(rvt_set_t *t);

enum { RT_LEFT = 0, RT_CENTER, RT_RIGHT };

/* A mask at (x, y) (its top; x as align says), colour 565, with a dark
 * edge, on rows Y0..Y1-1 only (each core draws its band); returns its width */
int rvt_draw(uint16_t *out, int W, int Y0, int Y1, const rvt_mask_t *m, int x, int y, uint16_t col, int align);
/* A number or a time ("1:23.4", "120"): only RT_DIGITS */
int rvt_num(uint16_t *out, int W, int Y0, int Y1, const rvt_set_t *t, int size, const char *s, int x, int y, uint16_t col,
           int align);
int rvt_num_w(const rvt_set_t *t, int size, const char *s);
