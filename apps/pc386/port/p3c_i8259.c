#include "p3c_port.h"
#pragma GCC optimize("O2")
#include "../core/i8259.c"

/* is this one asked for, or being attended? */
int i8259_irq_busy(void *pic, int irq)
{
	PicState *s = &((PicState2 *)pic)->pics[irq >> 3];
	return (s->irr | s->isr) >> (irq & 7) & 1;
}
