/* the serial port (its bytes go nowhere), the CMOS and the floppies */
#include "p3c_port.h"
#define __wasm__ 1                      /* no terminal on the serial port */
#undef putchar
#define putchar(c) ((void)(c))
#include "../core/misc.c"
#undef __wasm__
void CaptureKeyboardInput(void) {}
