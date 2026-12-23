/* the AdLib, and a slot without it: its chip takes a good part of a core */
#include "p3c_port.h"
#include "p3c_int.h"
#undef adlib_read
#undef adlib_callback
#define adlib_read     p3c_core_adlib_read
#define adlib_callback p3c_core_adlib_callback
#include "../core/adlib.c"
#undef adlib_read
#undef adlib_callback

bool p3c_adlib_on;
uint32_t p3c_adlib_read(void *s, uint32_t port) { return p3c_adlib_on ? p3c_core_adlib_read(s, port) : 0xff; }
void p3c_adlib_callback(void *s, uint8_t *b, int n) { if (p3c_adlib_on) p3c_core_adlib_callback(s, b, n); }
