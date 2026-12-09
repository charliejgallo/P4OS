/*
 * P4OS - ZX Spectrum: typing on the machine's keyboard by itself.
 *
 * For the automatic tape load: once the ROM is up, LOAD "" and ENTER on
 * the 48K (J is LOAD in keyword mode, SYMBOL SHIFT + P the quotes), or
 * ENTER on the 128K's menu (its first entry is "Tape Loader"; the +2A's
 * and +3's is "Loader", which tries the disk and then the tape). Each
 * key is held for a few frames and let go for a few, as fingers would:
 * the ROM reads the keyboard at each interrupt and wants to see it up
 * between two presses of the same key.
 */
#include "zx_type.h"

#include <string.h>

#define HOLD_FRAMES 3
#define GAP_FRAMES  3

void zx_type_start(zx_typer_t *ty, const uint16_t *seq, int n, int wait_frames)
{
    memset(ty, 0, sizeof *ty);
    if (n > ZX_TYPE_MAX) n = ZX_TYPE_MAX;
    memcpy(ty->seq, seq, (size_t)n * sizeof seq[0]);
    ty->n = n;
    ty->wait = wait_frames;
    ty->active = n > 0;
}

void zx_type_load(zx_typer_t *ty, zx_model_t model)
{
    static const uint16_t LOAD48[] = {
        ZX_TYPE1(ZXK_J), ZX_TYPE2(ZXK_P, ZXK_SYM), ZX_TYPE2(ZXK_P, ZXK_SYM), ZX_TYPE1(ZXK_ENTER),
    };
    static const uint16_t MENU[] = { ZX_TYPE1(ZXK_ENTER) };
    if (model == ZX_48K) zx_type_start(ty, LOAD48, 4, 110);
    else zx_type_start(ty, MENU, 1, 75);
}

void zx_type_stop(zx_typer_t *ty, zx_mach_t *m)
{
    if (ty->active && ty->down) {
        zx_key(m, (uint8_t)(ty->seq[ty->i] & 0xFF), false);
        zx_key(m, (uint8_t)(ty->seq[ty->i] >> 8), false);
    }
    ty->active = false;
}

void zx_type_frame(zx_typer_t *ty, zx_mach_t *m)
{
    if (!ty->active) return;
    uint16_t k = ty->seq[ty->i];
    if (k == ZX_TYPE_WAIT && !ty->down) {
        if (ty->wait > 0) {
            ty->wait--;
            return;
        }
        ty->wait = 50;
        ty->seq[ty->i] = ZX_TYPE1(ZXK_NONE);
        return;
    }
    uint8_t k1 = (uint8_t)(k & 0xFF), k2 = (uint8_t)(k >> 8);
    /* held again each frame: the app sets the keyboard anew before each */
    if (ty->down) {
        zx_key(m, k2, true);
        zx_key(m, k1, true);
    }
    if (ty->wait > 0) {
        ty->wait--;
        return;
    }
    if (!ty->down) {
        zx_key(m, k2, true);
        zx_key(m, k1, true);
        ty->down = true;
        ty->wait = HOLD_FRAMES;
        return;
    }
    zx_key(m, k1, false);
    zx_key(m, k2, false);
    ty->down = false;
    ty->wait = GAP_FRAMES;
    if (++ty->i >= ty->n) ty->active = false;
}
