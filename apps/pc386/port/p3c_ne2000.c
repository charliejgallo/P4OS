/* no network card: its ports read as an empty slot's, or Windows would find
 * one and wait for a network */
#include "p3c_port.h"
#include "../core/ne2000.h"
struct NE2000State { int none; };
void ne2000_ioport_write(void *o, uint32_t a, uint32_t v) { (void)o; (void)a; (void)v; }
uint32_t ne2000_ioport_read(void *o, uint32_t a) { (void)o; (void)a; return 0xff; }
void ne2000_reset_ioport_write(void *o, uint32_t a, uint32_t v) { (void)o; (void)a; (void)v; }
uint32_t ne2000_reset_ioport_read(void *o, uint32_t a) { (void)o; (void)a; return 0xff; }
void ne2000_asic_ioport_write(void *o, uint32_t a, uint32_t v) { (void)o; (void)a; (void)v; }
uint32_t ne2000_asic_ioport_read(void *o, uint32_t a) { (void)o; (void)a; return 0xffff; }
void ne2000_step(NE2000State *s) { (void)s; }
NE2000State *isa_ne2000_init(int base, int irq, void *pic, void (*set_irq)(void *, int, int))
{
    (void)base; (void)irq; (void)pic; (void)set_irq;
    return calloc(1, sizeof(NE2000State));
}
