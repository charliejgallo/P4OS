/*
 * P4OS - ZX Spectrum: the +3's disk drive (zx_fdc.c), as the app handles it.
 */
#pragma once

#include "zx_mach.h"

zx_fdc_t *zx_fdc_new(void);
void zx_fdc_free(zx_fdc_t *f);
void zx_fdc_reset(zx_fdc_t *f);
/* A .dsk image into drive A: (the bytes become the drive's; NULL takes the
 * disk out); false if it is not one. */
bool zx_fdc_insert(zx_fdc_t *f, uint8_t *img, size_t len);
bool zx_fdc_has_disk(const zx_fdc_t *f);
/* the Spectrum wrote to the disk: the image, to keep */
bool zx_fdc_dirty(const zx_fdc_t *f);
const uint8_t *zx_fdc_image(const zx_fdc_t *f, size_t *len);
void zx_fdc_clean(zx_fdc_t *f);
