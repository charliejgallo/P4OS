/*
 * P4OS - Mensajes: WebP pictures, for the stickers.
 *
 * Telegram's stickers and their thumbnails are WebP (with alpha), which
 * aos_hal_image_decode does not read and the firmware has no decoder for.
 * libwebp's decoder is vendored in webp/ (VP8 lossy, VP8L lossless and the
 * alpha channel; no encoder, no animation: webp/VENDOR.md). This is the
 * one call in front of it.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* "RIFF....WEBP" at the start of a file's first 12 bytes. */
bool mj_webp_is(const uint8_t *head, size_t n);

/* The picture of a WebP file scaled down (never up) to fit max_w x max_h,
 * as LVGL's ARGB8888 (bytes B, G, R, A, not premultiplied), w * 4 bytes a
 * row. mj_malloc'd (PSRAM); NULL if it is not a WebP it can read (an
 * animated one, say). */
uint8_t *mj_webp_decode(const char *path, int max_w, int max_h, int *w, int *h);
