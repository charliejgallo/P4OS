/* the serial port (its bytes go nowhere), the CMOS and the floppies */
#include "p3c_port.h"
#define __wasm__ 1                      /* no terminal on the serial port */
#undef putchar
#define putchar(c) ((void)(c))
#include "../core/misc.c"
#undef __wasm__
void CaptureKeyboardInput(void) {}

/* the CMOS clock's next interrupt, as p3c_pit_due() */
uint32_t p3c_rtc_due(CMOS *s)
{
	if (!(s->data[RTC_REG_B] & REG_B_PIE)) return UINT32_MAX;
	int32_t left = (int32_t)(s->irq_timeout - cmos_get_timer(s));
	return left <= 0 ? 0 : (uint32_t)((uint64_t)left * 1000000 / CMOS_FREQ);
}
