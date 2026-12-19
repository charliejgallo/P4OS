/*
 * P4OS - Linux: what the machine's files share inside the core.
 *
 * Everything here is hidden: in the app's shared object a default
 * visibility global is reached through the GOT, a load more on every
 * access (apps/amiga/core/am_core_port.h measured it). Only rv32.h's
 * functions are the app's.
 */
#pragma once

#include "rv32.h"

#include <string.h>

#if defined(__GNUC__) && !defined(__APPLE__)
#define RV_HIDDEN __attribute__((visibility("hidden")))
/* The interpreter's loop and what it calls on its common ways, together
 * at the start of the core's text (core/hot.ld). */
#define RV_HOT    __attribute__((section(".text.rv32_hot")))
#else
#define RV_HIDDEN
#define RV_HOT
#endif
#define RV_COLD   __attribute__((cold, noinline))
#define RV_INLINE static inline __attribute__((always_inline))

#define likely(x)   __builtin_expect(!!(x), 1)
#define unlikely(x) __builtin_expect(!!(x), 0)

/* the lowest set bit's index (x != 0): GCC makes __builtin_ctz a call to
 * libgcc's __ctzsi2 on the board, which the apps' symbol table has not */
RV_INLINE int rv32_ctz(uint32_t x)
{
    static const uint8_t k[32] = { 0, 1, 28, 2, 29, 14, 24, 3, 30, 22, 20, 15, 25, 17, 4, 8,
                                   31, 27, 13, 23, 21, 19, 16, 7, 26, 12, 18, 6, 11, 5, 10, 9 };
    return k[((x & -x) * 0x077CB531u) >> 27];
}

/* sstatus */
#define SS_SIE  (1u << 1)
#define SS_SPIE (1u << 5)
#define SS_SPP  (1u << 8)
#define SS_SUM  (1u << 18)
#define SS_MXR  (1u << 19)
#define SS_MASK (SS_SIE | SS_SPIE | SS_SPP | SS_SUM | SS_MXR)

/* sip, sie */
#define IP_SSI (1u << 1)
#define IP_STI (1u << 5)
#define IP_SEI (1u << 9)

/* exceptions */
enum {
    EXC_IALIGN = 0, EXC_IFAULT = 1, EXC_ILLEGAL = 2, EXC_BREAK = 3,
    EXC_LALIGN = 4, EXC_LFAULT = 5, EXC_SALIGN = 6, EXC_SFAULT = 7,
    EXC_ECALL_U = 8, EXC_ECALL_S = 9,
    EXC_IPAGE = 12, EXC_LPAGE = 13, EXC_SPAGE = 15,
};

/* accesses, for the page walk */
enum { ACC_R = 0, ACC_W = 1, ACC_X = 2 };

/* the PLIC's sources */
enum { IRQ_UART = 1, IRQ_NET = 2, IRQ_BLK = 3, IRQ_RTC = 4, IRQ_CON = 5 };

/* rv32_cpu.c */
RV_HIDDEN void rv32_trap(rv32_t *m, uint32_t cause, uint32_t tval, uint32_t pc);
RV_HIDDEN void rv32_tlb_flush(rv32_t *m);
RV_HIDDEN void rv32_tlb_flush_va(rv32_t *m, uint32_t va);
RV_HIDDEN void rv32_tlb_flush_nonglobal(rv32_t *m);
RV_HIDDEN void rv32_set_tlbset(rv32_t *m);
RV_HIDDEN bool rv32_irq_take(rv32_t *m);
RV_HIDDEN void rv32_uart_flush(rv32_t *m);
/* a guest physical address's bytes, for the devices' DMA: NULL if
 * [pa, pa + n) is not all RAM, or not all in one of its pieces (larger
 * buffers go through rv32_ram_read/write) */
RV_INLINE uint8_t *rv32_phys(rv32_t *m, uint32_t pa, uint32_t n)
{
    if (!n || pa >= m->ram_size || n > m->ram_size - pa) return NULL;
    if ((pa ^ (pa + n - 1)) >> RV_CHUNK_SHIFT) return NULL;
    return rv32_page(m, pa);
}

/* rv32_dev.c: the devices' registers. Accesses of 1, 2 or 4 bytes; false is
 * an access fault. Each may change an interrupt line. */
RV_HIDDEN bool rv32_mmio_read(rv32_t *m, uint32_t pa, int size, uint32_t *v);
RV_HIDDEN bool rv32_mmio_write(rv32_t *m, uint32_t pa, int size, uint32_t v);
/* the PLIC's output to the hart */
RV_HIDDEN void rv32_plic_update(rv32_t *m);
RV_HIDDEN void rv32_plic_set(rv32_t *m, int src, bool level);
/* an ECALL from S mode: the SBI. false: the hart stops (rv32_t.stop). */
RV_HIDDEN void rv32_sbi(rv32_t *m);

/* rv32_virtio.c */
RV_HIDDEN bool rv32_blk_read(rv32_t *m, uint32_t off, uint32_t *v);
RV_HIDDEN bool rv32_blk_write(rv32_t *m, uint32_t off, uint32_t v);
RV_HIDDEN bool rv32_net_read(rv32_t *m, uint32_t off, uint32_t *v);
RV_HIDDEN bool rv32_net_write(rv32_t *m, uint32_t off, uint32_t v);
RV_HIDDEN bool rv32_con_read(rv32_t *m, uint32_t off, uint32_t *v);
RV_HIDDEN bool rv32_con_write(rv32_t *m, uint32_t off, uint32_t v);
