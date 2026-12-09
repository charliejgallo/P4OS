/*
 * (tune) The 68000 and its memory in one compilation unit: mem.c's bus
 * callbacks, then Musashi's core and its opcode handlers, which reach the
 * callbacks' quick paths inline (no call for a read, a write or an
 * instruction word from plain memory). Built instead of mem.c, m68kcpu.c
 * and m68kops.c; nothing else changes.
 *
 * Musashi is Copyright Karl Stenerud, MIT licence (musashi/readme.txt);
 * mem.c is esp32ami's (MIT, see LICENSE). This file: the same MIT terms.
 */
#define AMI_CPU_UNIT
#include "mem.c"

/* Musashi's handlers and its loop take the inline ones */
#define m68k_read_memory_8(a)       mem_read8(a)
#define m68k_read_memory_16(a)      mem_read16(a)
#define m68k_read_memory_32(a)      mem_read32(a)
#define m68k_write_memory_8(a, v)   mem_write8((a), (v))
#define m68k_write_memory_16(a, v)  mem_write16((a), (v))
#define m68k_write_memory_32(a, v)  mem_write32((a), (v))
#define m68k_read_immediate_16(a)   mem_imm16(a)
#define m68k_read_immediate_32(a)   mem_imm32(a)
#define m68k_read_pcrelative_8(a)   mem_read8((a) & 0xFFFFFF)
#define m68k_read_pcrelative_16(a)  mem_read16((a) & 0xFFFFFF)
#define m68k_read_pcrelative_32(a)  mem_read32((a) & 0xFFFFFF)

/* an instruction word by the PC, and the quick loop's own function (a
 * 68000-only build: the 68EC020's words come another way) */
#ifdef AMI_68000_ONLY
#define M68K_PROGRAM_WORD(pc)       prefetch16((pc), false)
#define M68K_OPCODE_WORD(pc)        prefetch16((pc), true)
#define M68K_QUICK_LOOP_FUNC
#endif

#include "m68kcpu.c"
#include "m68kops.c"

/* (state.c) The 68000's registers and Musashi's own state, then mem.c's
 * (the bus, the prefetch). Between two frames: no slice under way. The
 * CPU's kind and its tables are amiga_init()'s; the callbacks too. */
void cpu_state(ami_state_t *st)
{
    m68ki_cpu_core *c = &m68ki_cpu;
    ST(st, c->ir);
    ST(st, c->ppc);
    ST(st, c->pc);
    ST(st, c->dar);
    ST(st, c->sp);
    ST(st, c->vbr);
    ST(st, c->sfc);
    ST(st, c->dfc);
    ST(st, c->cacr);
    ST(st, c->caar);
    ST(st, c->t1_flag);
    ST(st, c->t0_flag);
    ST(st, c->s_flag);
    ST(st, c->m_flag);
    ST(st, c->x_flag);
    ST(st, c->n_flag);
    ST(st, c->not_z_flag);
    ST(st, c->v_flag);
    ST(st, c->c_flag);
    ST(st, c->int_mask);
    ST(st, c->int_level);
    ST(st, c->stopped);
    ST(st, c->pref_addr);
    ST(st, c->pref_data);
    /* (fields a build may not have: always in the state, 0 there) */
    uint32_t pref2 = 0, valid = 0, fault = 0, tail = 0;
#if M68K_EMULATE_PREFETCH
    pref2 = c->pref_data2;
    valid = c->pref_valid;
#endif
#ifdef M68K_FAULT_ADDRESS
    fault = m68ki_fault_address;
#endif
#ifdef M68K_BUS_SLOTS
    tail = m68ki_slot_tail;
#endif
    ST(st, pref2);
    ST(st, valid);
    ST(st, fault);
    ST(st, tail);
    if (st->load) {
#if M68K_EMULATE_PREFETCH
        c->pref_data2 = pref2;
        c->pref_valid = valid;
#endif
#ifdef M68K_FAULT_ADDRESS
        m68ki_fault_address = fault;
#endif
#ifdef M68K_BUS_SLOTS
        m68ki_slot_tail = tail;
#endif
    }
    ST(st, c->instr_mode);
    ST(st, c->run_mode);
    ST(st, c->reset_cycles);
    ST(st, c->virq_state);
    ST(st, c->nmi_pending);
    ST(st, m68ki_initial_cycles);
    ST(st, m68ki_remaining_cycles);
    ST(st, m68ki_tracing);
    ST(st, m68ki_address_space);
    mem_state(st);
}
