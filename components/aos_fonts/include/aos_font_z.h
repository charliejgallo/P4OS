/*
 * P4OS - a font whose bitmaps are deflated in the flash (tools/font_z.py
 * writes these into the generated fonts; nothing else needs this header but
 * the Monitor, for the count).
 */
#pragma once

#include "lvgl.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct aos_font_live {
    struct aos_font_live *next; /* the open ones */
    const uint8_t *bitmap;      /* inflated, on the heap (PSRAM); NULL until a glyph is measured */
    bool warned;
} aos_font_live_t;

typedef struct {                /* the font's user_data; a copy of the font carries it along */
    const uint8_t *z;
    uint32_t zlen, len;
    aos_font_live_t *live;
} aos_font_z_t;

/* the font's get_glyph_dsc and get_glyph_bitmap */
bool aos_font_z_dsc(const lv_font_t *f, lv_font_glyph_dsc_t *out, uint32_t letter, uint32_t next);
const void *aos_font_z_bitmap(lv_font_glyph_dsc_t *g, lv_draw_buf_t *buf);

/* bytes the open fonts hold */
uint32_t aos_font_z_mem(void);

/* Closes them all: each one opens again when something is written with it.
 * From LVGL's task and outside a refresh (an event, a timer), when nothing
 * is being drawn. Returns the bytes given back. */
uint32_t aos_font_z_let_go(void);

#ifdef __cplusplus
}
#endif
