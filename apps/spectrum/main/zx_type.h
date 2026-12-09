/*
 * P4OS - ZX Spectrum: typing by itself (zx_type.c).
 */
#pragma once

#include "zx_mach.h"

#define ZX_TYPE_MAX 64
/* two keys at once: the second (a shift) goes down first */
#define ZX_TYPE2(k, shift) ((uint16_t)((k) | (shift) << 8))
#define ZX_TYPE1(k)        ZX_TYPE2(k, ZXK_NONE)
#define ZX_TYPE_WAIT       0xFEFEu     /* a second with nothing pressed */

typedef struct {
    uint16_t seq[ZX_TYPE_MAX];      /* ZX_TYPE1 or ZX_TYPE2 */
    int      n, i, wait;
    bool     down, active;
} zx_typer_t;

void zx_type_start(zx_typer_t *ty, const uint16_t *seq, int n, int wait_frames);
/* LOAD "" (48K) or the menu's loader (the rest), once the ROM is up */
void zx_type_load(zx_typer_t *ty, zx_model_t model);
void zx_type_frame(zx_typer_t *ty, zx_mach_t *m);
void zx_type_stop(zx_typer_t *ty, zx_mach_t *m);
