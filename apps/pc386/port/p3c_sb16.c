#include "p3c_port.h"
#pragma GCC optimize("O2")
#include "../core/sb16.c"

/* nothing playing and nothing left to play. What the callback would have
 * written down besides, it is here: the room there is for the next DMA */
bool p3c_sb16_quiet(SB16State *s, int free)
{
    if (s->active_out || s->audio_q != s->audio_p) return false;
    s->audio_free = free;
    return true;
}
