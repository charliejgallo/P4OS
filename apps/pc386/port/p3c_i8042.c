#include "p3c_port.h"
#pragma GCC optimize("O2")
#include "../core/i8042.c"

/* the key kept for later, as p3c_pit_due() */
uint32_t p3c_kbd_due(void *opaque)
{
    PS2KbdState *k = ((KBDState *)opaque)->kbd;
    if (!k->delay) return UINT32_MAX;
    int32_t left = (int32_t)(k->delay_time - get_uticks());
    return left <= 0 ? 0 : (uint32_t)left;
}
