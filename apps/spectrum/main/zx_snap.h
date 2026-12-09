/*
 * P4OS - ZX Spectrum: snapshots and the saved state (zx_snap.c).
 */
#pragma once

#include "zx_mach.h"

/* The model a .z80 (sna false) or .sna snapshot needs, -1 if it is not
 * one this app runs. */
int  zx_snap_model(const uint8_t *d, size_t n, bool sna);
/* Into a machine already set up for that model and reset. */
bool zx_snap_load(zx_mach_t *m, const uint8_t *d, size_t n, bool sna);

size_t zx_state_size(void);
size_t zx_state_save(const zx_mach_t *m, int tape_block, uint8_t *out);
/* the model a saved state is of, -1 if it is not one of ours */
int  zx_state_model(const uint8_t *in, size_t n);
bool zx_state_load(zx_mach_t *m, const uint8_t *in, size_t n, int *tape_block);
/* the screen a snapshot holds (6912 bytes), for the list */
bool zx_snap_screen(const uint8_t *d, size_t n, bool sna, uint8_t *out);
