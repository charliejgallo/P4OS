/*
 * P4OS - Mensajes: an Ogg Opus file read as PCM, for the voice messages.
 *
 * Telegram's voice messages are Opus in an Ogg file (RFC 7845), mono at 48
 * kHz. The firmware has no Opus decoder an app can use (esp_audio_codec's
 * objects are not position-independent, so they cannot go into a .so), so
 * libopus's decoder is vendored in opus/: only the decoder, fixed point, no
 * float API (see opus/VENDOR.md). This file is the page reader in front of
 * it: Ogg pages, the packets in their segments (also when one runs on into
 * the next page), OpusHead (channels, pre-skip, gain) and the packets
 * decoded one at a time, a frame at most 120 ms, so nothing longer than a
 * frame is ever held: a minute decoded whole would be 5.8 MB at 48 kHz.
 *
 * The output is mono 16-bit at the rate asked for (8, 12, 16, 24 or 48 kHz:
 * Opus decodes straight to any of them, and less is cheaper).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct mj_ogg mj_ogg_t;

/* NULL when the file is not Ogg Opus (or there is no memory); 'why' gets a
 * word for the log. */
mj_ogg_t *mj_ogg_open(const char *path, int rate, const char **why);
/* Up to max samples (mono); 0 at the end, < 0 on a broken file. */
int       mj_ogg_read(mj_ogg_t *o, int16_t *pcm, int max);
/* What was given out so far, in ms. */
uint32_t  mj_ogg_pos_ms(const mj_ogg_t *o);
/* The length, from the last page's granule position (0 when unknown). */
uint32_t  mj_ogg_duration_ms(const mj_ogg_t *o);
/* The decoder's state and buffers, for the measure. */
size_t    mj_ogg_bytes(const mj_ogg_t *o);
void      mj_ogg_close(mj_ogg_t *o);
