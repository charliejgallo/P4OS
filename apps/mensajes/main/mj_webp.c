/*
 * P4OS - Mensajes: WebP to ARGB8888 (mj_webp.h says what and why).
 */
#include "mj_webp.h"

#include <stdio.h>
#include <string.h>

#include "mj_port.h"
#include "src/webp/decode.h"

#define WEBP_FILE_MAX (2 * 1024 * 1024)   /* a sticker is ~20-60 KB */

bool mj_webp_is(const uint8_t *h, size_t n)
{
    return n >= 12 && !memcmp(h, "RIFF", 4) && !memcmp(h + 8, "WEBP", 4);
}

uint8_t *mj_webp_decode(const char *path, int max_w, int max_h, int *w, int *h)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *data = n > 12 && n <= WEBP_FILE_MAX ? (uint8_t *)mj_malloc((size_t)n) : NULL;
    if (!data || fread(data, 1, (size_t)n, f) != (size_t)n) {
        fclose(f);
        mj_free(data);
        return NULL;
    }
    fclose(f);
    uint8_t *out = NULL;
    WebPDecoderConfig cfg;
    if (!WebPInitDecoderConfig(&cfg)) goto done;
    if (WebPGetFeatures(data, (size_t)n, &cfg.input) != VP8_STATUS_OK || cfg.input.has_animation ||
        cfg.input.width <= 0 || cfg.input.height <= 0)
        goto done;
    /* scaled inside the decoder: a 512 px sticker shown at 200 never exists
     * whole in memory */
    int sw = cfg.input.width, sh = cfg.input.height;
    if (sw > max_w || sh > max_h) {
        if ((int64_t)sw * max_h > (int64_t)sh * max_w) {
            sh = (int)((int64_t)sh * max_w / sw);
            sw = max_w;
        } else {
            sw = (int)((int64_t)sw * max_h / sh);
            sh = max_h;
        }
        if (sw < 1) sw = 1;
        if (sh < 1) sh = 1;
        cfg.options.use_scaling = 1;
        cfg.options.scaled_width = sw;
        cfg.options.scaled_height = sh;
    }
    size_t stride = (size_t)sw * 4;
    out = (uint8_t *)mj_malloc(stride * (size_t)sh);
    if (!out) goto done;
    cfg.output.colorspace = MODE_BGRA;
    cfg.output.is_external_memory = 1;
    cfg.output.u.RGBA.rgba = out;
    cfg.output.u.RGBA.stride = (int)stride;
    cfg.output.u.RGBA.size = stride * (size_t)sh;
    if (WebPDecode(data, (size_t)n, &cfg) != VP8_STATUS_OK) {
        mj_free(out);
        out = NULL;
        goto done;
    }
    *w = sw;
    *h = sh;
done:
    WebPFreeDecBuffer(&cfg.output);
    mj_free(data);
    return out;
}
