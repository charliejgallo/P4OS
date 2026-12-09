/*
 * P4OS - ZX Spectrum: the tape (zx_tape.c), as the app handles it.
 */
#pragma once

#include "zx_mach.h"

/* A tape from a .tap or .tzx image (the bytes become the tape's: it frees
 * them); NULL if it is not one. */
zx_tape_t *zx_tape_load(uint8_t *data, size_t len, bool tzx);
void zx_tape_free(zx_tape_t *tp);
void zx_tape_play(zx_mach_t *m, bool on);
void zx_tape_rewind(zx_tape_t *tp);
void zx_tape_seek(zx_tape_t *tp, int block);
int  zx_tape_block(const zx_tape_t *tp);
int  zx_tape_blocks(const zx_tape_t *tp);
bool zx_tape_ended(const zx_tape_t *tp);
int  zx_tape_permille(const zx_tape_t *tp);
/* the loading screen a tape carries (6912 bytes), for the list */
bool zx_tape_find_screen(const uint8_t *d, size_t n, bool tzx, uint8_t *out);
