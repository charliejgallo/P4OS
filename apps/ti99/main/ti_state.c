/*
 * P4OS - TI-99/4A: the machine's state, kept and brought back.
 *
 * A header, then the parts as they are in memory: the CPU, the scratchpad
 * and the 32K, the VDP with its 16K, the sound chip, the GROMs' counter,
 * the 9901, the cartridge's bank and RAM, the DSR's switch and the disk
 * controller's registers. The disks are not in it: each one is kept as a
 * file of its own (ti_run.c). The same app on the same machine reads it
 * back; another version's state is refused and the program starts over.
 */
#include "ti_mach.h"

#include <string.h>

#define MAGIC   "TI99ST02"

typedef struct {
    char      magic[8];
    uint32_t  size;
    ti_cpu_t  cpu;
    int32_t   clk;
    uint8_t   scratch[256];
    uint8_t   ram32[32768];
    ti_vdp_t  vdp;
    ti_snd_t  snd;
    ti_grom_t gr;
    ti_9901_t t9901;
    uint8_t   vdp_int, dsr_on, has_fdc, alpha;
    uint32_t  bank;
    uint8_t   cart_ram[4096];
    int64_t   snd_half;
} state_t;

size_t ti_state_size(void)
{
    return sizeof(state_t) + ti_fdc_state_size();
}

void ti_state_save(const ti_mach_t *m, uint8_t *out)
{
    state_t *s = (state_t *)out;
    memset(s, 0, sizeof *s);
    memcpy(s->magic, MAGIC, 8);
    s->size = (uint32_t)ti_state_size();
    s->cpu = m->cpu;
    s->clk = m->clk;
    memcpy(s->scratch, m->scratch, 256);
    if (m->ram32) memcpy(s->ram32, m->ram32, 32768);
    s->vdp = m->vdp;
    s->snd = m->snd;
    s->gr = m->gr;
    s->t9901 = m->t9901;
    s->vdp_int = m->vdp_int;
    s->dsr_on = m->dsr_on;
    s->alpha = m->alpha_lock;
    s->bank = m->cart.bank;
    if (m->cart.ram) memcpy(s->cart_ram, m->cart.ram, 4096);
    s->snd_half = m->snd_half;
    s->has_fdc = m->fdc != NULL;
    if (m->fdc) ti_fdc_state_save(m->fdc, out + sizeof *s);
}

bool ti_state_load(ti_mach_t *m, const uint8_t *in, size_t len)
{
    const state_t *s = (const state_t *)in;
    if (len != ti_state_size() || memcmp(s->magic, MAGIC, 8) || s->size != len) return false;
    m->cpu = s->cpu;
    m->clk = s->clk;
    memcpy(m->scratch, s->scratch, 256);
    if (m->ram32) memcpy(m->ram32, s->ram32, 32768);
    m->vdp = s->vdp;
    m->snd = s->snd;
    m->gr = s->gr;
    m->t9901 = s->t9901;
    m->vdp_int = s->vdp_int;
    m->dsr_on = s->dsr_on && m->dsr_disk;
    m->alpha_lock = s->alpha;
    if (m->cart.rom && s->bank < m->cart.banks) m->cart.bank = s->bank;
    if (m->cart.ram) memcpy(m->cart.ram, s->cart_ram, 4096);
    m->snd_half = s->snd_half;
    if (m->fdc && s->has_fdc) ti_fdc_state_load(m->fdc, in + sizeof *s);
    ti_map(m);
    ti_int_update(m);
    return true;
}
