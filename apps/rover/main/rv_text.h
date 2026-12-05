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
    /* the planets, as rw_world's kinds */
    RT_W_OXIDO = 0, RT_W_ESCARCHA, RT_W_ESPORA, RT_W_BRASA, RT_W_PRISMA,
    /* the missions' kinds, as rv_game's RG_*, then the free drive */
    RT_W_K_HUNT, RT_W_K_RECON, RT_W_K_ESCORT, RT_W_K_SURVIVE, RT_W_K_DEFEND, RT_W_K_RESCUE, RT_W_K_COLLECT,
    RT_W_K_BOSS, RT_W_K_FREE,
    /* ... and what each asks, the same order */
    RT_W_G_HUNT, RT_W_G_RECON, RT_W_G_ESCORT, RT_W_G_SURVIVE, RT_W_G_DEFEND, RT_W_G_RESCUE, RT_W_G_COLLECT,
    RT_W_G_BOSS, RT_W_G_FREE,
    /* the counts */
    RT_W_ALIENS, RT_W_BEACONS, RT_W_ASTROS, RT_W_CRYSTALS, RT_W_TRUCK, RT_W_ANTENNA, RT_W_M, RT_W_CREDITS,
    RT_W_TO_GO, RT_W_ABOARD,
    /* the bosses, as the planets */
    RT_W_B_OXIDO, RT_W_B_ESCARCHA, RT_W_B_ESPORA, RT_W_B_BRASA, RT_W_B_PRISMA,
    /* the banners */
    RT_W_GO, RT_W_POINT, RT_W_RESCUED, RT_W_TO_SHIP, RT_W_CRYSTAL, RT_W_REPAIRED, RT_W_WAVE, RT_W_BOSS, RT_W_WIN,
    RT_W_WRECKED, RT_W_TIMEUP, RT_W_TRUCK_LOST, RT_W_ANT_LOST, RT_W_SHIP_COMING, RT_W_HOT, RT_W_BASE,
    /* the controls */
    RT_W_MOVE, RT_W_AIM, RT_W_KMH, RT_W_ARMOR,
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
