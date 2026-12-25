#include "p3c_port.h"
#include "../core/i8254.c"

/* the timer's next interrupt, in microseconds from now: 0, it is due;
 * UINT32_MAX, none. As i8254_update_irq() decides it */
uint32_t p3c_pit_due(PITState *pit)
{
	PITChannelState *s = pit->channels;
	uint32_t gone = get_uticks() - s->count_load_time;
	uint64_t at;                            /* in the timer's counts since it was loaded */
	if (s->irq == -1) return UINT32_MAX;
	switch (pit_mode(s)) {
	case 2:
	case 3:
		if (pit->owed) {
			if (p3c_guest_waits()) return 0;
			at = (uint64_t)pit->given_at + s->count / 2;
			break;
		}
		at = (uint64_t)s->last_irq_count + s->count + 1;
		break;
	case 0:
	case 4:
		if (s->reload_pending || s->last_irq_count) return UINT32_MAX;
		at = s->count;
		break;
	default:
		return UINT32_MAX;
	}
	at = (at * 1000000 + PIT_FREQ - 1) / PIT_FREQ;
	return at <= gone ? 0 : at - gone > UINT32_MAX ? UINT32_MAX : (uint32_t)(at - gone);
}

/* between two of the timer's interrupts, in microseconds; UINT32_MAX when
 * it isn't giving them one after another */
uint32_t p3c_pit_period(PITState *pit)
{
	PITChannelState *s = pit->channels;
	int m = pit_mode(s);
	return s->irq != -1 && (m == 2 || m == 3) ? (uint32_t)((uint64_t)s->count * 1000000 / PIT_FREQ) : UINT32_MAX;
}
