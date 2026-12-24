#include "p3c_port.h"
#pragma GCC optimize("O2")
#include "../core/sb16.c"

/* nothing playing and nothing left to play */
bool p3c_sb16_quiet(SB16State *s)
{
    if (s->active_out || s->audio_q != s->audio_p) return false;
    s->audio_free = AUDIO_BUF_LEN * 4;      /* as the callback leaves it */
    return true;
}
