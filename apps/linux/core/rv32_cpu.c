/*
 * P4OS - Linux: the hart. RV32IMA in supervisor and user mode, Sv32.
 *
 * The semantics are semu's (riscv.c, MIT): the privileged state a kernel
 * in S mode sees, the SBI below it answered in C (rv32_dev.c). The
 * interpreter is this app's own, made for the board's core, an in-order
 * RV32 at 360 MHz, with what DOS and the Amiga measured there
 * (apps/dos/README.md, "Speed"):
 *
 * - One function runs the instructions, threaded: each case ends with its
 *   own copy of the next instruction's start and of the jump through the
 *   table (GCC's labels as values). The table is indexed by the opcode and
 *   funct3 together (1024 entries), so most instructions reach their own
 *   code in one jump: ADDI, LW, BNE, SLLI... Without the C extension every
 *   instruction is a 32-bit word, aligned.
 * - The code through one pointer: the current page's bytes in the host's
 *   memory. Going on to the next instruction is a compare with the page's
 *   end; a branch or a jump within the page is a subtraction and a mask.
 *   Leaving the page looks up a small TLB for fetching.
 * - Instructions are counted on taken jumps and at a page's end, not one
 *   by one: the distance from where the straight run began.
 * - Loads and stores through a software TLB of 512 entries (one per page,
 *   reading and writing sharing it), three sets: user, supervisor, and
 *   supervisor with SUM. A hit is a shift, a mask, a compare of the
 *   address (with its low bits, so a misaligned access misses) and the
 *   access itself. Misses, misaligned accesses and the devices go the slow
 *   way, out of the common one.
 * - The rare instructions (CSRs, SRET, ECALL, WFI, SFENCE, the atomics)
 *   call out and come back through the fetch.
 */
#ifndef __clang__
/* As DOS's xt_cpu.c (apps/dos/README.md, "Speed"): the app is built -Os,
 * the interpreter -O2. no-crossjumping, no-tree-tail-merge: each case
 * keeps its own copy of the next instruction's dispatch, which GCC would
 * fold back into one shared jump. reorder-blocks-algorithm=simple: the
 * rare ways stay near their case, within a branch's reach. */
#pragma GCC optimize("O2", "no-crossjumping", "no-tree-tail-merge", "reorder-blocks-algorithm=simple")
#endif

#include "rv32_priv.h"

#if defined(__clang__)
#pragma clang diagnostic ignored "-Winitializer-overrides"
#elif defined(__GNUC__)
#pragma GCC diagnostic ignored "-Woverride-init"
#endif

/* ---- the TLBs ---- */

RV_HOT void rv32_set_tlbset(rv32_t *m)
{
    m->ts = &m->tlb[m->priv == 0 ? 0 : (m->sstatus & SS_SUM) ? 2 : 1];
}

/* Which entries came from a 4 MB superpage: an SFENCE.VMA of one address
 * drops all of them in that address's 4 MB, since the leaf entry it
 * names covers them all. And which are global (the PTE's G bit: the
 * kernel's own pages), which a change of address space keeps. */
#define TLB_WORDS ((RV_TLB_N + RV_TLBX_N) / 32)
static uint32_t s_super[3][TLB_WORDS];
static uint32_t s_global[3][TLB_WORDS];

void rv32_tlb_flush(rv32_t *m)
{
    memset(m->tlb, 0xFF, sizeof m->tlb);
    memset(s_super, 0, sizeof s_super);
    memset(s_global, 0, sizeof s_global);
}

/* Everything but the global entries: what a new address space (satp) or
 * an SFENCE.VMA naming an address space (rs2) drops. Linux without ASIDs
 * switches processes so, and the kernel's pages stay. */
void rv32_tlb_flush_nonglobal(rv32_t *m)
{
    for (int s = 0; s < 3; s++) {
        rv32_tlbset_t *t = &m->tlb[s];
        for (int w = 0; w < TLB_WORDS; w++) {
            uint32_t keep = s_global[s][w];
            if (keep == 0xFFFFFFFFu) continue;
            for (int b = 0; b < 32; b++) {
                if (keep & (1u << b)) continue;
                int i = w * 32 + b;
                if (i < RV_TLB_N) t->d[i].rtag = t->d[i].wtag = RV_TLB_NONE;
                else t->x[i - RV_TLB_N].tag = RV_TLB_NONE;
            }
            s_super[s][w] &= keep;
        }
    }
}

void rv32_tlb_flush_va(rv32_t *m, uint32_t va)
{
    uint32_t page = va & ~0xFFFu;
    for (int s = 0; s < 3; s++) {
        rv32_tlbset_t *t = &m->tlb[s];
        rv32_tlbe_t *e = &t->d[(va >> 12) & (RV_TLB_N - 1)];
        if (e->rtag == page || e->wtag == page) e->rtag = e->wtag = RV_TLB_NONE;
        rv32_tlbx_t *xe = &t->x[(va >> 12) & (RV_TLBX_N - 1)];
        if (xe->tag == page) xe->tag = RV_TLB_NONE;
        for (int w = 0; w < (RV_TLB_N + RV_TLBX_N) / 32; w++) {
            uint32_t bits = s_super[s][w];
            while (bits) {
                int b = rv32_ctz(bits);
                bits &= bits - 1;
                int i = w * 32 + b;
                if (i < RV_TLB_N) {
                    rv32_tlbe_t *d = &t->d[i];
                    uint32_t tag = d->rtag != RV_TLB_NONE ? d->rtag : d->wtag;
                    if (tag == RV_TLB_NONE || (tag >> 22) == (va >> 22)) {
                        d->rtag = d->wtag = RV_TLB_NONE;
                        s_super[s][w] &= ~(1u << b);
                    }
                } else {
                    rv32_tlbx_t *x = &t->x[i - RV_TLB_N];
                    if (x->tag == RV_TLB_NONE || (x->tag >> 22) == (va >> 22)) {
                        x->tag = RV_TLB_NONE;
                        s_super[s][w] &= ~(1u << b);
                    }
                }
            }
        }
    }
}

static inline void super_mark(rv32_t *m, int i, bool super, bool global)
{
    int s = (int)(m->ts - m->tlb);
    uint32_t b = 1u << (i & 31);
    if (super) s_super[s][i >> 5] |= b;
    else s_super[s][i >> 5] &= ~b;
    if (global) s_global[s][i >> 5] |= b;
    else s_global[s][i >> 5] &= ~b;
}

/* ---- the page walk ---- */

static const uint8_t k_pfault[3] = { EXC_LPAGE, EXC_SPAGE, EXC_IPAGE };
static const uint8_t k_afault[3] = { EXC_LFAULT, EXC_SFAULT, EXC_IFAULT };

/* va to a physical address for 'acc' in the hart's mode: 0 and *pa (and
 * *pte, *super), or the exception's cause. Sets the accessed and dirty
 * bits, as hardware may. */
RV_HOT static int walk(rv32_t *m, uint32_t va, int acc, uint32_t *pa, uint32_t *pte_out, bool *super)
{
    *super = false;
    if (!(m->satp >> 31) || m->priv > 1) {          /* bare */
        *pa = va;
        *pte_out = 0xCF;                            /* V R W X A D, not U nor G */
        return 0;
    }
    uint32_t ppn = m->satp & 0x3FFFFF;
    if (ppn >> 20) return k_afault[acc];
    uint32_t *pp = (uint32_t *)rv32_phys(m, (ppn << 12) + ((va >> 22) << 2), 4);
    if (!pp) return k_afault[acc];
    uint32_t pte = *pp;
    if (!(pte & 1) || (pte & 6) == 4) return k_pfault[acc];
    uint32_t page;
    if (!(pte & 0xA)) {                             /* a pointer to the next level */
        ppn = pte >> 10;
        if (ppn >> 20) return k_afault[acc];
        pp = (uint32_t *)rv32_phys(m, (ppn << 12) + (((va >> 12) & 0x3FF) << 2), 4);
        if (!pp) return k_afault[acc];
        pte = *pp;
        if (!(pte & 1) || (pte & 6) == 4 || !(pte & 0xA)) return k_pfault[acc];
        ppn = pte >> 10;
        if (ppn >> 20) return k_afault[acc];
        page = ppn << 12;
    } else {                                        /* a 4 MB superpage */
        ppn = pte >> 10;
        if (ppn & 0x3FF) return k_pfault[acc];
        if (ppn >> 20) return k_afault[acc];
        page = (ppn << 12) | (va & 0x3FF000);
        *super = true;
    }
    if (m->priv == 0) {
        if (!(pte & 0x10)) return k_pfault[acc];
    } else if (pte & 0x10) {
        if (acc == ACC_X || !(m->sstatus & SS_SUM)) return k_pfault[acc];
    }
    switch (acc) {
    case ACC_R:
        if (!(pte & 2) && !((m->sstatus & SS_MXR) && (pte & 8))) return k_pfault[acc];
        break;
    case ACC_W:
        if (!(pte & 4)) return k_pfault[acc];
        break;
    default:
        if (!(pte & 8)) return k_pfault[acc];
        break;
    }
    uint32_t want = 0x40u | (acc == ACC_W ? 0x80u : 0);
    if ((pte & want) != want) {
        pte |= want;
        *pp = pte;
    }
    *pa = page | (va & 0xFFF);
    *pte_out = pte;
    return 0;
}

/* A data access's translation, filling the TLB when it is RAM: 0 (RAM,
 * *pa), -1 (a device, *pa) or the exception's cause. */
RV_HOT static int xlate_d(rv32_t *m, uint32_t va, int acc, uint32_t *pa)
{
    uint32_t pte;
    bool super;
    int c = walk(m, va, acc, pa, &pte, &super);
    if (c) return c;
    m->n_tlbmiss++;
    uint32_t ppage = *pa & ~0xFFFu, vpage = va & ~0xFFFu;
    if (ppage >= m->ram_size) return -1;
    int i = (va >> 12) & (RV_TLB_N - 1);
    rv32_tlbe_t *e = &m->ts->d[i];
    uintptr_t add = (uintptr_t)rv32_page(m, ppage) - vpage;
    if (e->add != add || (e->rtag != vpage && e->wtag != vpage)) {
        e->rtag = e->wtag = RV_TLB_NONE;
        e->add = add;
    }
    if (acc == ACC_W) {
        e->rtag = e->wtag = vpage;
    } else {
        e->rtag = vpage;
        /* writable and already dirty: writes hit too */
        if ((pte & 0x84) == 0x84 && (m->priv == 0 || !(pte & 0x10) || (m->sstatus & SS_SUM)))
            e->wtag = vpage;
    }
    super_mark(m, i, super, (pte & 0x20) != 0);
    return 0;
}

/* The fetch TLB's entry for pc, or the exception's cause. */
RV_HOT static int fetch_fill(rv32_t *m, uint32_t pc)
{
    if (pc & 3) return EXC_IALIGN;
    m->n_tlbmiss++;
    uint32_t pa, pte;
    bool super;
    int c = walk(m, pc, ACC_X, &pa, &pte, &super);
    if (c) return c;
    uint32_t ppage = pa & ~0xFFFu;
    if (ppage >= m->ram_size) return EXC_IFAULT;
    int i = (pc >> 12) & (RV_TLBX_N - 1);
    rv32_tlbx_t *x = &m->ts->x[i];
    x->tag = pc & ~0xFFFu;
    x->add = (uintptr_t)rv32_page(m, ppage) - x->tag;
    super_mark(m, RV_TLB_N + i, super, (pte & 0x20) != 0);
    return 0;
}

/* ---- the slow ways of loads and stores ---- */

/* size 1, 2 or 4; *v zero-extended. 0 or a cause (*bad: the address). */
static int load_slow(rv32_t *m, uint32_t va, int size, uint32_t *v, uint32_t *bad)
{
    if ((va & (size - 1)) && (va & 0xFFF) + (uint32_t)size <= 4096) {
        /* misaligned within a page: one translation, the bytes one by one
         * (the board's core may not take a misaligned word itself) */
        const rv32_tlbe_t *e = &m->ts->d[(va >> 12) & (RV_TLB_N - 1)];
        uint32_t pa;
        if (e->rtag != (va & ~0xFFFu)) {
            int c = xlate_d(m, va, ACC_R, &pa);
            if (c) {
                if (c > 0) {
                    *bad = va;
                    return c;
                }
                goto bytes;                         /* a device's registers */
            }
        }
        const uint8_t *p = (const uint8_t *)(e->add + va);
        uint32_t r = 0;
        for (int i = 0; i < size; i++) r |= (uint32_t)p[i] << (8 * i);
        *v = r;
        return 0;
    }
bytes:
    if (va & (size - 1)) {                          /* across two pages: byte by byte */
        uint32_t r = 0;
        for (int i = 0; i < size; i++) {
            uint32_t b;
            int c = load_slow(m, va + i, 1, &b, bad);
            if (c) return c;
            r |= b << (8 * i);
        }
        *v = r;
        return 0;
    }
    uint32_t pa;
    int c = xlate_d(m, va, ACC_R, &pa);
    if (c > 0) {
        *bad = va;
        return c;
    }
    if (c == 0) {
        const uint8_t *p = rv32_page(m, pa);
        *v = size == 4 ? *(const uint32_t *)p : size == 2 ? *(const uint16_t *)p : *p;
        return 0;
    }
    m->n_mmio++;
    if (!rv32_mmio_read(m, pa, size, v)) {
        *bad = va;
        return EXC_LFAULT;
    }
    return 0;
}

static int store_slow(rv32_t *m, uint32_t va, int size, uint32_t v, uint32_t *bad)
{
    if ((va & (size - 1)) && (va & 0xFFF) + (uint32_t)size <= 4096) {
        const rv32_tlbe_t *e = &m->ts->d[(va >> 12) & (RV_TLB_N - 1)];
        uint32_t pa;
        if (e->wtag != (va & ~0xFFFu)) {
            int c = xlate_d(m, va, ACC_W, &pa);
            if (c) {
                if (c > 0) {
                    *bad = va;
                    return c;
                }
                goto bytes;
            }
        }
        uint8_t *p = (uint8_t *)(e->add + va);
        for (int i = 0; i < size; i++) p[i] = (uint8_t)(v >> (8 * i));
        return 0;
    }
bytes:
    if (va & (size - 1)) {
        /* both pages first, so a fault leaves memory as it was */
        uint32_t pa;
        for (int i = 0; i < size; i += size - 1) {
            int c = xlate_d(m, va + i, ACC_W, &pa);
            if (c > 0) {
                *bad = va + i;
                return c;
            }
        }
        for (int i = 0; i < size; i++) {
            int c = store_slow(m, va + i, 1, (v >> (8 * i)) & 0xFF, bad);
            if (c) return c;
        }
        return 0;
    }
    uint32_t pa;
    int c = xlate_d(m, va, ACC_W, &pa);
    if (c > 0) {
        *bad = va;
        return c;
    }
    if (c == 0) {
        uint8_t *p = rv32_page(m, pa);
        if (size == 4) *(uint32_t *)p = v;
        else if (size == 2) *(uint16_t *)p = (uint16_t)v;
        else *p = (uint8_t)v;
        return 0;
    }
    m->n_mmio++;
    if (!rv32_mmio_write(m, pa, size, v)) {
        *bad = va;
        return EXC_SFAULT;
    }
    return 0;
}

/* ---- traps ---- */

void rv32_trap(rv32_t *m, uint32_t cause, uint32_t tval, uint32_t pc)
{
    m->scause = cause;
    m->stval = tval;
    m->sepc = pc;
    uint32_t s = m->sstatus;
    s = (s & ~(SS_SIE | SS_SPIE | SS_SPP)) | ((s & SS_SIE) ? SS_SPIE : 0) | (m->priv ? SS_SPP : 0);
    m->sstatus = s;
    m->priv = 1;
    m->pc = (m->stvec & ~3u) + (((m->stvec & 1) && (cause >> 31)) ? 4 * (cause & 31) : 0);
    m->resv = 0;
    rv32_set_tlbset(m);
    m->n_traps++;
}

/* Takes an interrupt that is pending, enabled and allowed now. */
bool rv32_irq_take(rv32_t *m)
{
    uint32_t p = m->sip & m->sie;
    if (!p || (m->priv && !(m->sstatus & SS_SIE))) return false;
    uint32_t irq = (p & IP_SEI) ? 9 : (p & IP_SSI) ? 1 : 5;
    m->n_irqs++;
    rv32_trap(m, 0x80000000u | irq, 0, m->pc);
    return true;
}

bool rv32_irq_pending(const rv32_t *m) { return (m->sip & m->sie) != 0; }

/* ---- CSRs ---- */

/* 0: done; 1: done, and the loop looks again at the mode, the TLB set and
 * the interrupts; -1: an illegal instruction. */
static int csr_op(rv32_t *m, uint32_t insn)
{
    uint32_t f3 = (insn >> 12) & 7, rs1 = (insn >> 15) & 31, rd = (insn >> 7) & 31;
    uint32_t csr = insn >> 20;
    uint32_t src = (f3 & 4) ? rs1 : m->x[rs1];
    bool wr = (f3 & 3) == 1 || rs1 != 0;
    if (((csr >> 8) & 3) > m->priv) return -1;
    if (wr && (csr >> 10) == 3) return -1;
    uint32_t old;
    switch (csr) {
    case 0xC00: case 0xC01: case 0xC02:
    case 0xC80: case 0xC81: case 0xC82: {
        if (m->priv == 0 && !(m->scounteren & (1u << (csr & 3)))) return -1;
        uint64_t v = (csr & 3) == 1 ? rv32_time(m) : m->instret;
        old = (csr & 0x80) ? (uint32_t)(v >> 32) : (uint32_t)v;
        break;
    }
    case 0x100: old = m->sstatus & SS_MASK; break;
    case 0x104: old = m->sie; break;
    case 0x105: old = m->stvec; break;
    case 0x106: old = m->scounteren; break;
    case 0x10A: old = 0; break;                 /* senvcfg: nothing to enable */
    case 0x140: old = m->sscratch; break;
    case 0x141: old = m->sepc; break;
    case 0x142: old = m->scause; break;
    case 0x143: old = m->stval; break;
    case 0x144: old = m->sip; break;
    case 0x180: old = m->satp; break;
    default: return -1;
    }
    uint32_t nv = (f3 & 3) == 1 ? src : (f3 & 3) == 2 ? (old | src) : (old & ~src);
    if (rd) m->x[rd] = old;
    if (!wr) return 0;
    switch (csr) {
    case 0x100: {
        uint32_t was = m->sstatus;
        m->sstatus = nv & SS_MASK;
        if ((was ^ m->sstatus) & SS_MXR) rv32_tlb_flush(m);
        if ((was ^ m->sstatus) & SS_SUM) rv32_set_tlbset(m);
        return ((m->sstatus & ~was) & SS_SIE) ? 1 : 0;
    }
    case 0x104: m->sie = nv & (IP_SSI | IP_STI | IP_SEI); return 1;
    case 0x105: m->stvec = nv & ~2u; return 0;
    case 0x106: m->scounteren = nv & 7; return 0;
    case 0x10A: return 0;
    case 0x140: m->sscratch = nv; return 0;
    case 0x141: m->sepc = nv & ~3u; return 0;
    case 0x142: m->scause = nv; return 0;
    case 0x143: m->stval = nv; return 0;
    case 0x144: m->sip = (m->sip & ~IP_SSI) | (nv & IP_SSI); return 1;
    case 0x180:
        /* Sv32 or bare; no ASIDs (the kernel finds none and flushes) */
        m->satp = nv & 0x803FFFFFu;
        m->resv = 0;
        rv32_tlb_flush_nonglobal(m);
        return 1;
    }
    return 0;
}

/* ---- the atomics ---- */

static int amo_op(rv32_t *m, uint32_t insn, uint32_t *bad)
{
    uint32_t f5 = insn >> 27, rd = (insn >> 7) & 31;
    uint32_t va = m->x[(insn >> 15) & 31], b = m->x[(insn >> 20) & 31];
    uint32_t pa, page = va & ~0xFFFu;
    int c;
    /* through the TLB first: the kernel's spinlocks and counters are
     * atomics, a third of a million of them to the prompt, and each one
     * walked the page tables before (measured: they were most of the
     * board's TLB misses) */
    const rv32_tlbe_t *e = &m->ts->d[(va >> 12) & (RV_TLB_N - 1)];
    *bad = va;
    if (f5 == 2) {                                  /* LR.W */
        if (va & 3) return EXC_LALIGN;
        const uint32_t *lp;
        if (e->rtag == page) lp = (const uint32_t *)(e->add + va);
        else {
            c = xlate_d(m, va, ACC_R, &pa);
            if (c) return c > 0 ? c : EXC_LFAULT;
            lp = (const uint32_t *)rv32_page(m, pa);
        }
        uint32_t v = *lp;
        /* the reservation by the virtual address: one hart, and a trap,
         * SRET or a new satp clears it */
        m->resv = va | 1;
        if (rd) m->x[rd] = v;
        return 0;
    }
    if (va & 3) return EXC_SALIGN;
    uint32_t *p;
    if (e->wtag == page) p = (uint32_t *)(e->add + va);
    else {
        c = xlate_d(m, va, ACC_W, &pa);
        if (c) return c > 0 ? c : EXC_SFAULT;
        p = (uint32_t *)rv32_page(m, pa);
    }
    if (f5 == 3) {                                  /* SC.W */
        bool ok = m->resv == (va | 1);
        m->resv = 0;
        if (ok) *p = b;
        if (rd) m->x[rd] = ok ? 0 : 1;
        return 0;
    }
    uint32_t a = *p, r;
    switch (f5) {
    case 0x01: r = b; break;                                        /* SWAP */
    case 0x00: r = a + b; break;                                    /* ADD */
    case 0x04: r = a ^ b; break;                                    /* XOR */
    case 0x0C: r = a & b; break;                                    /* AND */
    case 0x08: r = a | b; break;                                    /* OR */
    case 0x10: r = (int32_t)a < (int32_t)b ? a : b; break;          /* MIN */
    case 0x14: r = (int32_t)a > (int32_t)b ? a : b; break;          /* MAX */
    case 0x18: r = a < b ? a : b; break;                            /* MINU */
    case 0x1C: r = a > b ? a : b; break;                            /* MAXU */
    default: return EXC_ILLEGAL;
    }
    *p = r;
    if (rd) m->x[rd] = a;
    return 0;
}

/* ---- the loop ---- */

#define OPX(op, f3) ((op) | ((f3) << 7))
#define ALLF3(op, l) [OPX(op, 0)] = &&l, [OPX(op, 1)] = &&l, [OPX(op, 2)] = &&l, [OPX(op, 3)] = &&l, \
                     [OPX(op, 4)] = &&l, [OPX(op, 5)] = &&l, [OPX(op, 6)] = &&l, [OPX(op, 7)] = &&l

#define REG(sh) (*(uint32_t *)((char *)x + ((insn >> (sh)) & 0x7C)))
#define RS1     REG(13)
#define RS2     REG(18)
#define SET_RD(v) do { uint32_t v_ = (v); REG(5) = v_; x[0] = 0; } while (0)
#define IMM_I   ((int32_t)insn >> 20)
#define IMM_S   ((uint32_t)((int32_t)(insn & 0xFE000000u) >> 20) | ((insn >> 7) & 0x1F))
#define IMM_B   ((uint32_t)((int32_t)(insn & 0x80000000u) >> 19) | ((insn & 0x80) << 4) | \
                 ((insn >> 20) & 0x7E0) | ((insn >> 7) & 0x1E))
#define IMM_J   ((uint32_t)((int32_t)(insn & 0x80000000u) >> 11) | (insn & 0xFF000) | \
                 ((insn >> 9) & 0x800) | ((insn >> 20) & 0x7FE))
#define INSN_PC() ((uint32_t)((uintptr_t)ip - pdelta))

/* the next instruction: the page's end, or its own case */
#define DISPATCH() do {                                                         \
        if (unlikely(ip == pend)) goto page_end;                               \
        insn = *ip;                                                            \
        goto *T[(insn & 0x7F) | ((insn >> 5) & 0x380)];                        \
    } while (0)
#define NEXT() do { ip++; DISPATCH(); } while (0)

/* a taken branch or jump to host address t (in this page) or guest
 * address tva (anywhere) */
#define JUMP_HOST(t) do {                                                       \
        const uint32_t *t_ = (t);                                              \
        n += (char *)ip - (char *)seg;                                         \
        if (unlikely(((uintptr_t)t_ - pbase) & ~(uintptr_t)0xFFC)) {          \
            pc = (uint32_t)((uintptr_t)t_ - pdelta);                           \
            goto jump_far;                                                     \
        }                                                                      \
        ip = t_;                                                               \
        seg = t_ - 1;                                                          \
        if (unlikely(n >= lim)) goto out_ip;                                   \
        DISPATCH();                                                            \
    } while (0)

#define LOAD(size, conv) do {                                                   \
        uint32_t va = RS1 + IMM_I;                                             \
        const rv32_tlbe_t *e = &ts->d[(va >> 12) & (RV_TLB_N - 1)];              \
        if (unlikely((va & (0xFFFFF000u | (size - 1))) != e->rtag)) {         \
            ls_va = va; ls_size = size; goto load_slow_way;                    \
        }                                                                      \
        SET_RD(conv(e->add + va));                                             \
        NEXT();                                                                \
    } while (0)

#define STORE(size, type) do {                                                  \
        uint32_t va = RS1 + IMM_S;                                             \
        const rv32_tlbe_t *e = &ts->d[(va >> 12) & (RV_TLB_N - 1)];              \
        if (unlikely((va & (0xFFFFF000u | (size - 1))) != e->wtag)) {         \
            ls_va = va; ls_size = size; goto store_slow_way;                   \
        }                                                                      \
        *(type *)(e->add + va) = (type)RS2;                                    \
        NEXT();                                                                \
    } while (0)

#define C_LB(a)  ((uint32_t)(int32_t)*(const int8_t *)(a))
#define C_LH(a)  ((uint32_t)(int32_t)*(const int16_t *)(a))
#define C_LW(a)  (*(const uint32_t *)(a))
#define C_LBU(a) ((uint32_t)*(const uint8_t *)(a))
#define C_LHU(a) ((uint32_t)*(const uint16_t *)(a))

RV_HOT int rv32_run(rv32_t *m, int budget)
{
    static const void *const T[1024] = {
        [0 ... 1023] = &&ill,
        [OPX(0x03, 0)] = &&lb, [OPX(0x03, 1)] = &&lh, [OPX(0x03, 2)] = &&lw,
        [OPX(0x03, 4)] = &&lbu, [OPX(0x03, 5)] = &&lhu,
        [OPX(0x0F, 0)] = &&fence, [OPX(0x0F, 1)] = &&fence,
        [OPX(0x13, 0)] = &&addi, [OPX(0x13, 1)] = &&slli, [OPX(0x13, 2)] = &&slti,
        [OPX(0x13, 3)] = &&sltiu, [OPX(0x13, 4)] = &&xori, [OPX(0x13, 5)] = &&srxi,
        [OPX(0x13, 6)] = &&ori, [OPX(0x13, 7)] = &&andi,
        ALLF3(0x17, auipc),
        [OPX(0x23, 0)] = &&sb, [OPX(0x23, 1)] = &&sh, [OPX(0x23, 2)] = &&sw,
        [OPX(0x2F, 2)] = &&amo,
        [OPX(0x33, 0)] = &&op0, [OPX(0x33, 1)] = &&op1, [OPX(0x33, 2)] = &&op2,
        [OPX(0x33, 3)] = &&op3, [OPX(0x33, 4)] = &&op4, [OPX(0x33, 5)] = &&op5,
        [OPX(0x33, 6)] = &&op6, [OPX(0x33, 7)] = &&op7,
        ALLF3(0x37, lui),
        [OPX(0x63, 0)] = &&beq, [OPX(0x63, 1)] = &&bne, [OPX(0x63, 4)] = &&blt,
        [OPX(0x63, 5)] = &&bge, [OPX(0x63, 6)] = &&bltu, [OPX(0x63, 7)] = &&bgeu,
        [OPX(0x67, 0)] = &&jalr,
        ALLF3(0x6F, jal),
        [OPX(0x73, 0)] = &&sys, [OPX(0x73, 1)] = &&csr, [OPX(0x73, 2)] = &&csr,
        [OPX(0x73, 3)] = &&csr, [OPX(0x73, 5)] = &&csr, [OPX(0x73, 6)] = &&csr,
        [OPX(0x73, 7)] = &&csr,
    };

    uint32_t *const x = m->x;
    rv32_tlbset_t *ts = m->ts;
    const uint32_t *ip, *pend, *seg;
    uintptr_t pbase, pdelta;
    intptr_t n = 0;
    const intptr_t lim = (intptr_t)budget * 4;
    uint32_t insn, pc = m->pc;
    uint32_t ls_va, bad;
    int ls_size, c;
    int ret = RV_RUN_BUDGET;

    if (m->stop) return m->stop;

fetch: {
        /* pc: where to go on; ts: the set for the mode */
        const rv32_tlbx_t *xe = &ts->x[(pc >> 12) & (RV_TLBX_N - 1)];
        if (unlikely(xe->tag != (pc & 0xFFFFF003u))) {
            c = fetch_fill(m, pc);
            if (unlikely(c)) {
                rv32_trap(m, (uint32_t)c, pc, pc);
                pc = m->pc;
                ts = m->ts;
                n += 4;
                if (n >= lim) goto out_pc;
                goto fetch;
            }
        }
        pdelta = xe->add;
        ip = (const uint32_t *)(pdelta + pc);
        pbase = pdelta + (pc & ~0xFFFu);
        pend = (const uint32_t *)(pbase + 4096);
        seg = ip - 1;
        DISPATCH();
    }

page_end:
    n += (char *)(ip - 1) - (char *)seg;
    pc = INSN_PC();
    if (n >= lim) goto out_pc;
    goto fetch;

jump_far:
    /* n is counted; pc is the target */
    if (n >= lim) goto out_pc;
    goto fetch;

out_ip:
    pc = INSN_PC();
out_pc:
    m->pc = pc;
    m->instret += (uint64_t)(n >> 2);
    return ret;

    /* a trap from the instruction at ip: cause c, value bad */
exc:
    n += (char *)ip - (char *)seg;
    rv32_trap(m, (uint32_t)c, bad, INSN_PC());
    pc = m->pc;
    ts = m->ts;
    if (n >= lim) goto out_pc;
    goto fetch;

    /* the instruction at ip is done and changed the mode, the TLBs or the
     * interrupts: on from pc, looking at the interrupts first */
again:
    n += (char *)ip - (char *)seg;
    m->pc = pc;
    if (rv32_irq_take(m)) pc = m->pc;
    ts = m->ts;
    if (n >= lim || m->stop) {
        if (m->stop) ret = m->stop;
        goto out_pc;
    }
    goto fetch;

ill:
    c = EXC_ILLEGAL;
    bad = insn;
    goto exc;

load_slow_way: {
        uint32_t v;
        c = load_slow(m, ls_va, ls_size, &v, &bad);
        if (unlikely(c)) goto exc;
        ts = m->ts;
        switch ((insn >> 12) & 7) {
        case 0: v = (uint32_t)(int32_t)(int8_t)v; break;
        case 1: v = (uint32_t)(int32_t)(int16_t)v; break;
        }
        SET_RD(v);
        NEXT();
    }

store_slow_way:
    c = store_slow(m, ls_va, ls_size, RS2, &bad);
    if (unlikely(c)) goto exc;
    ts = m->ts;
    NEXT();

    /* ---- the instructions ---- */

lb:  LOAD(1, C_LB);
lh:  LOAD(2, C_LH);
lw:  LOAD(4, C_LW);
lbu: LOAD(1, C_LBU);
lhu: LOAD(2, C_LHU);
sb:  STORE(1, uint8_t);
sh:  STORE(2, uint16_t);
sw:  STORE(4, uint32_t);

fence:
    NEXT();

addi:  SET_RD(RS1 + IMM_I); NEXT();
slti:  SET_RD((int32_t)RS1 < IMM_I); NEXT();
sltiu: SET_RD(RS1 < (uint32_t)IMM_I); NEXT();
xori:  SET_RD(RS1 ^ IMM_I); NEXT();
ori:   SET_RD(RS1 | IMM_I); NEXT();
andi:  SET_RD(RS1 & IMM_I); NEXT();
slli:
    if (unlikely(insn >> 25)) goto ill;
    SET_RD(RS1 << ((insn >> 20) & 31));
    NEXT();
srxi:
    if (likely((insn >> 25) == 0)) SET_RD(RS1 >> ((insn >> 20) & 31));
    else if ((insn >> 25) == 0x20) SET_RD((uint32_t)((int32_t)RS1 >> ((insn >> 20) & 31)));
    else goto ill;
    NEXT();

lui:   SET_RD(insn & 0xFFFFF000u); NEXT();
auipc: SET_RD(INSN_PC() + (insn & 0xFFFFF000u)); NEXT();

op0: {
        uint32_t a = RS1, b = RS2, f7 = insn >> 25;
        if (likely(f7 == 0)) SET_RD(a + b);
        else if (f7 == 0x20) SET_RD(a - b);
        else if (f7 == 1) SET_RD(a * b);
        else goto ill;
        NEXT();
    }
op1: {
        uint32_t a = RS1, b = RS2, f7 = insn >> 25;
        if (likely(f7 == 0)) SET_RD(a << (b & 31));
        else if (f7 == 1) SET_RD((uint32_t)(((int64_t)(int32_t)a * (int64_t)(int32_t)b) >> 32));
        else goto ill;
        NEXT();
    }
op2: {
        uint32_t a = RS1, b = RS2, f7 = insn >> 25;
        if (likely(f7 == 0)) SET_RD((int32_t)a < (int32_t)b);
        else if (f7 == 1) SET_RD((uint32_t)(((int64_t)(int32_t)a * (int64_t)(uint64_t)b) >> 32));
        else goto ill;
        NEXT();
    }
op3: {
        uint32_t a = RS1, b = RS2, f7 = insn >> 25;
        if (likely(f7 == 0)) SET_RD(a < b);
        else if (f7 == 1) SET_RD((uint32_t)(((uint64_t)a * (uint64_t)b) >> 32));
        else goto ill;
        NEXT();
    }
op4: {
        uint32_t a = RS1, b = RS2, f7 = insn >> 25;
        if (likely(f7 == 0)) SET_RD(a ^ b);
        else if (f7 == 1) {
            if (unlikely(b == 0)) SET_RD(0xFFFFFFFFu);
            else if (unlikely(a == 0x80000000u && b == 0xFFFFFFFFu)) SET_RD(a);
            else SET_RD((uint32_t)((int32_t)a / (int32_t)b));
        } else goto ill;
        NEXT();
    }
op5: {
        uint32_t a = RS1, b = RS2, f7 = insn >> 25;
        if (likely(f7 == 0)) SET_RD(a >> (b & 31));
        else if (f7 == 0x20) SET_RD((uint32_t)((int32_t)a >> (b & 31)));
        else if (f7 == 1) SET_RD(b ? a / b : 0xFFFFFFFFu);
        else goto ill;
        NEXT();
    }
op6: {
        uint32_t a = RS1, b = RS2, f7 = insn >> 25;
        if (likely(f7 == 0)) SET_RD(a | b);
        else if (f7 == 1) {
            if (unlikely(b == 0)) SET_RD(a);
            else if (unlikely(a == 0x80000000u && b == 0xFFFFFFFFu)) SET_RD(0);
            else SET_RD((uint32_t)((int32_t)a % (int32_t)b));
        } else goto ill;
        NEXT();
    }
op7: {
        uint32_t a = RS1, b = RS2, f7 = insn >> 25;
        if (likely(f7 == 0)) SET_RD(a & b);
        else if (f7 == 1) SET_RD(b ? a % b : a);
        else goto ill;
        NEXT();
    }

beq:  if (RS1 == RS2) JUMP_HOST((const uint32_t *)((const char *)ip + (int32_t)IMM_B)); NEXT();
bne:  if (RS1 != RS2) JUMP_HOST((const uint32_t *)((const char *)ip + (int32_t)IMM_B)); NEXT();
blt:  if ((int32_t)RS1 < (int32_t)RS2) JUMP_HOST((const uint32_t *)((const char *)ip + (int32_t)IMM_B)); NEXT();
bge:  if ((int32_t)RS1 >= (int32_t)RS2) JUMP_HOST((const uint32_t *)((const char *)ip + (int32_t)IMM_B)); NEXT();
bltu: if (RS1 < RS2) JUMP_HOST((const uint32_t *)((const char *)ip + (int32_t)IMM_B)); NEXT();
bgeu: if (RS1 >= RS2) JUMP_HOST((const uint32_t *)((const char *)ip + (int32_t)IMM_B)); NEXT();

jal: {
        uint32_t link = INSN_PC() + 4;
        const uint32_t *t = (const uint32_t *)((const char *)ip + (int32_t)IMM_J);
        SET_RD(link);
        JUMP_HOST(t);
    }
jalr: {
        uint32_t tva = (RS1 + IMM_I) & ~1u;
        uint32_t link = INSN_PC() + 4;
        SET_RD(link);
        JUMP_HOST((const uint32_t *)(pdelta + tva));
    }

amo:
    c = amo_op(m, insn, &bad);
    if (unlikely(c)) goto exc;
    ts = m->ts;
    NEXT();

csr:
    c = csr_op(m, insn);
    ts = m->ts;                                     /* SUM may have changed */
    if (likely(c == 0)) NEXT();
    if (c < 0) goto ill;
    pc = INSN_PC() + 4;
    goto again;

sys: {
        uint32_t f12 = insn >> 20;
        if ((insn >> 25) == 0x09) {                 /* SFENCE.VMA */
            if (m->priv == 0 || (insn & 0xF80)) goto ill;
            uint32_t rs1 = (insn >> 15) & 31, rs2 = (insn >> 20) & 31;
            if (rs1) rv32_tlb_flush_va(m, x[rs1]);
            else if (rs2) rv32_tlb_flush_nonglobal(m);      /* an address space: the global ones stay */
            else rv32_tlb_flush(m);
            pc = INSN_PC() + 4;
            goto again;
        }
        if (insn & 0x000FFF80u) goto ill;           /* rs1, rd */
        switch (f12) {
        case 0x000:                                 /* ECALL */
            if (m->priv == 0) {
                c = EXC_ECALL_U;
                bad = 0;
                goto exc;
            }
            m->pc = INSN_PC();
            rv32_sbi(m);
            pc = INSN_PC() + 4;
            goto again;
        case 0x001:                                 /* EBREAK */
            c = EXC_BREAK;
            bad = INSN_PC();
            goto exc;
        case 0x102:                                 /* SRET */
            if (m->priv == 0) goto ill;
            {
                uint32_t s = m->sstatus;
                pc = m->sepc;
                m->priv = (s & SS_SPP) ? 1 : 0;
                m->sstatus = (s & ~(SS_SIE | SS_SPP)) | ((s & SS_SPIE) ? SS_SIE : 0) | SS_SPIE;
                m->resv = 0;
                rv32_set_tlbset(m);
            }
            goto again;
        case 0x105:                                 /* WFI */
            if (m->priv == 0) goto ill;
            n += (char *)ip - (char *)seg;
            pc = INSN_PC() + 4;
            m->pc = pc;
            if (rv32_irq_take(m)) {
                pc = m->pc;
                ts = m->ts;
                if (n >= lim) goto out_pc;
                goto fetch;
            }
            m->n_wfi++;
            ret = RV_RUN_WFI;
            goto out_pc;
        }
        goto ill;
    }
}
