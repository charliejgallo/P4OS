/*
 * P4OS - DOS: the CPU, an 8088 or a 286 in real mode.
 *
 * An interpreter of the whole 8086 set, the undocumented aliases included
 * (POP CS, SALC, the 60-6F jumps, C0/C1 and C8/C9 as returns), checked in
 * the Mac against SingleStepTests' 8088 suite (tools/xtcpu_test.c). With
 * the 286 it takes the 80186's additions instead (PUSHA, POPA, BOUND, the
 * immediate PUSH, IMUL and shifts, INS/OUTS, ENTER/LEAVE) and behaves as a
 * 286 does where the two differ: PUSH SP pushes the old value, the flags'
 * top four bits read 0, shift counts are taken modulo 32, a divide error
 * returns to the faulting instruction, and 0F is the 286's prefix (SMSW,
 * LMSW, the rest an invalid opcode).
 *
 * Time: every instruction costs its 8088 cycles, roughly (the register
 * form's from Intel's tables, plus the effective address and 4 a byte of
 * memory moved: the 8088's bus); a 286 pays the same scaled by cscale/256,
 * about what a 286 gains on an 8088 at the same clock. Good enough for the
 * games that time themselves by the CPU to run as they did.
 *
 * The BIOS: the opcode F1 followed by a byte, from the ROM's segment
 * (F000), calls xt_bios_hle(); anywhere else F1 is what it is on an 8088,
 * a LOCK.
 */
#ifndef __clang__
/* no-crossjumping, no-tree-tail-merge: the loop's cases each end with their
 * own copy of the next instruction's start and jump (xt_exec.inc), which
 * GCC would otherwise fold back into one shared jump. reorder-blocks-
 * algorithm=simple: the rare ways stay near their case instead of at the
 * end of a 56 KB function, out of a branch's reach (4 KB), where every
 * check became a branch over a jump, taken on the common way (782 of
 * them in the loop; 115 so) */
#pragma GCC optimize("O2", "jump-tables", "tree-switch-conversion", "no-crossjumping", "no-tree-tail-merge", \
                     "reorder-blocks-algorithm=simple")
#endif

#include "xt.h"

#include <string.h>

#define LIKELY(x)   __builtin_expect(!!(x), 1)
#define UNLIKELY(x) __builtin_expect(!!(x), 0)
#define AINLINE     inline __attribute__((always_inline))
/* the loop and what it calls each instruction, together in the text */
#if defined(__GNUC__) && !defined(__APPLE__)
#define HOT __attribute__((section(".text.xt_hot")))
#else
#define HOT
#endif

#define AX (m->r.w[XR_AX])
#define CX (m->r.w[XR_CX])
#define DX (m->r.w[XR_DX])
#define BX (m->r.w[XR_BX])
#define SP (m->r.w[XR_SP])
#define BP (m->r.w[XR_BP])
#define SI (m->r.w[XR_SI])
#define DI (m->r.w[XR_DI])
#define AL (m->r.b[0])
#define AH (m->r.b[1])
#define CL (m->r.b[2])
#define FL (m->fl)

#define ARITH (XF_CF | XF_PF | XF_AF | XF_ZF | XF_SF | XF_OF)

static uint8_t PAR[256];               /* XF_PF for an even number of ones */

static AINLINE uint8_t *r8p(xt_t *m, int i) { return &m->r.b[((i & 3) << 1) | (i >> 2)]; }

/* ---------------------------------------------------------------------------
 * Memory
 * ------------------------------------------------------------------------ */

static AINLINE uint8_t rb(xt_t *m, uint32_t a)
{
    a &= m->amask;
    uint8_t *p = m->rd[a >> 16];
    return p ? p[a & 0xFFFF] : xt_mem_rd(m, a);
}

static AINLINE void wb(xt_t *m, uint32_t a, uint8_t v)
{
    a &= m->amask;
    uint8_t *p = m->wr[a >> 16];
    if (p) p[a & 0xFFFF] = v;
    else xt_mem_wr(m, a, v);
}

/* a word at seg:off, the offset wrapping inside the segment (real mode) */
static uint16_t HOT rws(xt_t *m, uint32_t base, uint16_t off)
{
    return (uint16_t)(rb(m, base + off) | rb(m, base + (uint16_t)(off + 1)) << 8);
}

static void HOT wws(xt_t *m, uint32_t base, uint16_t off, uint16_t v)
{
    wb(m, base + off, (uint8_t)v);
    wb(m, base + (uint16_t)(off + 1), (uint8_t)(v >> 8));
}

/* Protected mode: may this segment be read (written) at off, size bytes?
 * No: the fault (#GP, #SS for the stack) waits in m->pmfault. */
static bool HOT pm_access(xt_t *m, int s, uint32_t off, uint32_t size, bool write)
{
    uint8_t ar = m->sar[s];
    uint32_t lim = m->slimit[s], last = off + size - 1;
    bool ok = (ar & 0x90) == 0x90;                  /* present, code or data (not null) */
    if (ok) {
        if (ar & 8) ok = !write && (ar & 2);        /* code: read if readable */
        else if (write) ok = (ar & 2) != 0;         /* data: write if writable */
    }
    if (ok) {
        if (!(ar & 8) && (ar & 4)) ok = off > lim && last <= 0xFFFF;   /* expand down */
        else ok = last <= lim;
    }
    if (!ok) xt_pm_raise(m, s == XS_SS ? 12 : 13, 0);
    return ok;
}

/* The slow way: no window (video memory, a hole, the limit's edge, a
 * protected-mode segment that can't have one). In protected mode the
 * checks; a failed one returns 0 with the fault waiting. */
static __attribute__((noinline)) uint8_t HOT rb_slow(xt_t *m, int s, uint32_t off)
{
    if (UNLIKELY(m->pm) && !pm_access(m, s, off, 1, false)) return 0;
    return rb(m, m->base[s] + off);
}

static __attribute__((noinline)) uint32_t HOT rw_slow(xt_t *m, int s, uint32_t off)
{
    if (UNLIKELY(m->pm) && !pm_access(m, s, off, 2, false)) return 0;
    return rws(m, m->base[s], (uint16_t)off);
}

static __attribute__((noinline)) void HOT wb_slow(xt_t *m, int s, uint32_t off, uint8_t v)
{
    if (UNLIKELY(m->pm) && !pm_access(m, s, off, 1, true)) return;
    wb(m, m->base[s] + off, v);
}

static __attribute__((noinline)) void HOT ww_slow(xt_t *m, int s, uint32_t off, uint16_t v)
{
    if (UNLIKELY(m->pm) && !pm_access(m, s, off, 2, true)) return;
    wws(m, m->base[s], (uint16_t)off, v);
}

/* The window: a segment whose [base, base + limit] is plain memory (RAM,
 * or the ROM for reading) gets a pointer to it, an access one compare and
 * one load. The rest goes the slow way. */
static AINLINE uint8_t rb_s(xt_t *m, int s, uint32_t off)
{
    if (LIKELY(off < m->srlimb[s])) return m->srd[s][off];
    return rb_slow(m, s, off);
}

static AINLINE uint32_t rw_s(xt_t *m, int s, uint32_t off)
{
    if (LIKELY(off < m->srlim[s])) {
        const uint8_t *p = m->srd[s];
        return (uint32_t)p[off] | (uint32_t)p[off + 1] << 8;   /* 16 bits, no mask */
    }
    return rw_slow(m, s, off);
}

static AINLINE void wb_s(xt_t *m, int s, uint32_t off, uint8_t v)
{
    if (LIKELY(off < m->swlimb[s])) m->swr[s][off] = v;
    else wb_slow(m, s, off, v);
}

static AINLINE void ww_s(xt_t *m, int s, uint32_t off, uint16_t v)
{
    if (LIKELY(off < m->swlim[s])) {
        uint8_t *p = m->swr[s];
        p[off] = (uint8_t)v;
        p[off + 1] = (uint8_t)(v >> 8);
        return;
    }
    ww_slow(m, s, off, v);
}

static void HOT seg_window(xt_t *m, int s)
{
    m->srd[s] = m->swr[s] = NULL;
    m->srlim[s] = m->swlim[s] = m->srlimb[s] = m->swlimb[s] = 0;
    if (s == XS_CS) {
        m->cwin = NULL;
        m->cwlim = 0;
    }
    if (!m->mem) return;
    uint32_t b = m->base[s], lim = m->slimit[s], e = b + lim;
    uint8_t ar = m->sar[s];
    bool rd_ok = true, wr_ok = true;
    if (m->pm) {
        /* present code or data, not expand-down (the slow way checks those) */
        if ((ar & 0x90) != 0x90 || (!(ar & 8) && (ar & 4))) return;
        rd_ok = !(ar & 8) || (ar & 2);
        wr_ok = !(ar & 8) && (ar & 2);
    }
    if (e > m->amask) return;                       /* across 1 MB without A20, or 16 MB */
    bool rd_all = true, wr_all = true;
    for (uint32_t p = b >> 16; p <= e >> 16; p++) {
        uint8_t *w = m->mem + (p << 16);
        if (p >= 256 || m->rd[p] != w || (p << 16) >= m->mem_size) rd_all = false;
        if (p >= 256 || m->wr[p] != w || (p << 16) >= m->mem_size) wr_all = false;
    }
    if (rd_all) {
        if (rd_ok) {
            m->srd[s] = m->mem + b;
            m->srlim[s] = lim;                      /* a word at off: off + 1 <= limit */
            m->srlimb[s] = lim + 1;
        }
        if (s == XS_CS) {
            m->cwin = m->mem + b;                   /* an instruction (16 prefixes and 6 bytes) fits */
            m->cwlim = lim >= 0x1E ? lim - 0x1E : 0;
        }
    }
    if (wr_all && wr_ok) {
        m->swr[s] = m->mem + b;
        m->swlim[s] = lim;
        m->swlimb[s] = lim + 1;
    }
}

void HOT xt_cpu_setseg(xt_t *m, int s, uint16_t v)
{
    m->s[s] = v;
    m->base[s] = (uint32_t)v << 4;
    seg_window(m, s);
}

void xt_cpu_setcache(xt_t *m, int s, uint16_t sel, uint32_t base, uint16_t limit, uint8_t ar)
{
    m->s[s] = sel;
    m->base[s] = base & 0xFFFFFF;
    m->slimit[s] = limit;
    m->sar[s] = ar;
    seg_window(m, s);
}

/* the pages changed (a video mode, A20, the mode): the windows again */
void xt_cpu_remap(xt_t *m)
{
    for (int s = 0; s < 4; s++) seg_window(m, s);
}

void xt_cpu_push(xt_t *m, uint16_t v)
{
    SP -= 2;
    ww_s(m, XS_SS, SP, v);
}

uint16_t xt_cpu_pop(xt_t *m)
{
    uint16_t v = rw_s(m, XS_SS, SP);
    SP += 2;
    return v;
}

#define PUSH(v) xt_cpu_push(m, (uint16_t)(v))
#define POP()   xt_cpu_pop(m)

static void flags_sync(xt_t *m);

uint16_t HOT xt_cpu_flags(xt_t *m)
{
    flags_sync(m);
    if (m->pm) return (uint16_t)((FL & 0x7FD5) | 0x0002);     /* IOPL and NT too */
    if (m->is286) return (uint16_t)((FL & 0x0FD5) | 0x0002);
    return (uint16_t)((FL & 0x0FD5) | 0xF002);
}

static void set_flags(xt_t *m, uint16_t f)
{
    FL = (uint16_t)(f & 0x0FD5);
    m->lop = 0;
}

/* ---------------------------------------------------------------------------
 * Flags. The arithmetic ones (CF PF AF ZF SF OF) are kept lazily: an ADD,
 * SUB, CMP, logic operation, INC or DEC only notes its operands and
 * result, and the flags are worked out when something reads them (a
 * conditional jump, ADC, PUSHF, an interrupt). Most results are never
 * looked at: the next operation replaces them. The rest of the
 * instructions (shifts, BCD, MUL) settle the lazy state first and write
 * FL as they always did.
 * ------------------------------------------------------------------------ */

/* the shifts by one (SHL, SHR, SAR) too: the result with CF above it (bit
 * 8 or 16), SHR's operand for OF; AF set, as shift() sets it */
enum { LF_NONE, LF_ADD8, LF_ADD16, LF_SUB8, LF_SUB16, LF_LOG8, LF_LOG16, LF_INC8, LF_INC16, LF_DEC8, LF_DEC16,
       LF_SHL8, LF_SHL16, LF_SHR8, LF_SHR16, LF_SAR8, LF_SAR16,
       LF_MUL8, LF_MUL16 };          /* MUL, IMUL: the high half, CF=OF above it */

static AINLINE uint16_t szp8v(uint32_t r)
{
    r &= 0xFF;
    return (uint16_t)((r ? 0 : XF_ZF) | (r & 0x80) | PAR[r]);
}

static AINLINE uint16_t szp16v(uint32_t r)
{
    r &= 0xFFFF;
    return (uint16_t)((r ? 0 : XF_ZF) | ((r >> 8) & 0x80) | PAR[r & 0xFF]);
}

/* the arithmetic flags the lazy state stands for */
static uint16_t HOT lazy_eval(const xt_t *m)
{
    uint32_t r = m->lres, a = m->la, b = m->lb;
    switch (m->lop) {
    case LF_ADD8:
        return (uint16_t)(((r >> 8) & 1) | ((a ^ b ^ r) & 0x10) | (((r ^ a) & (r ^ b) & 0x80) << 4) | szp8v(r));
    case LF_ADD16:
        return (uint16_t)(((r >> 16) & 1) | ((a ^ b ^ r) & 0x10) | (((r ^ a) & (r ^ b) & 0x8000) >> 4) | szp16v(r));
    case LF_SUB8:
        return (uint16_t)(((r >> 8) & 1) | ((a ^ b ^ r) & 0x10) | (((a ^ b) & (a ^ r) & 0x80) << 4) | szp8v(r));
    case LF_SUB16:
        return (uint16_t)(((r >> 16) & 1) | ((a ^ b ^ r) & 0x10) | (((a ^ b) & (a ^ r) & 0x8000) >> 4) | szp16v(r));
    case LF_LOG8: return szp8v(r);
    case LF_LOG16: return szp16v(r);
    case LF_INC8:
        return (uint16_t)(((r >> 31) & 1) | ((a ^ 1 ^ r) & 0x10) | (((r ^ a) & (r ^ 1) & 0x80) << 4) | szp8v(r));
    case LF_INC16:
        return (uint16_t)(((r >> 31) & 1) | ((a ^ 1 ^ r) & 0x10) | (((r ^ a) & (r ^ 1) & 0x8000) >> 4) | szp16v(r));
    case LF_DEC8:
        return (uint16_t)(((r >> 31) & 1) | ((a ^ 1 ^ r) & 0x10) | (((a ^ 1) & (a ^ r) & 0x80) << 4) | szp8v(r));
    case LF_DEC16:
        return (uint16_t)(((r >> 31) & 1) | ((a ^ 1 ^ r) & 0x10) | (((a ^ 1) & (a ^ r) & 0x8000) >> 4) | szp16v(r));
    case LF_MUL8: return (uint16_t)((((r >> 8) & 1) ? XF_CF | XF_OF : 0) | (szp8v(r) & ~XF_ZF));
    case LF_MUL16: return (uint16_t)((((r >> 16) & 1) ? XF_CF | XF_OF : 0) | (szp16v(r) & ~XF_ZF));
    case LF_SHL8: return (uint16_t)(((r >> 8) & 1) | ((((r >> 7) ^ (r >> 8)) & 1) << 11) | XF_AF | szp8v(r));
    case LF_SHL16: return (uint16_t)(((r >> 16) & 1) | ((((r >> 15) ^ (r >> 16)) & 1) << 11) | XF_AF | szp16v(r));
    case LF_SHR8: return (uint16_t)(((r >> 8) & 1) | (((a >> 7) & 1) << 11) | XF_AF | szp8v(r));
    case LF_SHR16: return (uint16_t)(((r >> 16) & 1) | (((a >> 15) & 1) << 11) | XF_AF | szp16v(r));
    case LF_SAR8: return (uint16_t)(((r >> 8) & 1) | XF_AF | szp8v(r));
    case LF_SAR16: return (uint16_t)(((r >> 16) & 1) | XF_AF | szp16v(r));
    default: return (uint16_t)(m->fl & ARITH);
    }
}

static void flags_sync(xt_t *m)
{
    if (!m->lop) return;
    FL = (uint16_t)((FL & ~ARITH) | lazy_eval(m));
    m->lop = LF_NONE;
}

/* the whole of FL as it stands, without settling it */
static AINLINE uint16_t flags_now(const xt_t *m)
{
    return m->lop ? (uint16_t)((m->fl & ~ARITH) | lazy_eval(m)) : m->fl;
}

/* where CF is in lres, by the lazy operation (INC and DEC keep the one
 * before them in bit 31; LOG's results never reach it) */
static const uint8_t CF_POS[] = {
    [LF_ADD8] = 8, [LF_ADD16] = 16, [LF_SUB8] = 8, [LF_SUB16] = 16, [LF_LOG8] = 31, [LF_LOG16] = 31,
    [LF_INC8] = 31, [LF_INC16] = 31, [LF_DEC8] = 31, [LF_DEC16] = 31, [LF_SHL8] = 8, [LF_SHL16] = 16,
    [LF_SHR8] = 8, [LF_SHR16] = 16, [LF_SAR8] = 8, [LF_SAR16] = 16, [LF_MUL8] = 8, [LF_MUL16] = 16,
};

static AINLINE unsigned cf_now(const xt_t *m)
{
    unsigned op = m->lop;
    if (op == LF_NONE) return m->fl & XF_CF;
    return (m->lres >> CF_POS[op]) & 1;
}

static AINLINE bool zf_now(const xt_t *m)
{
    switch (m->lop) {
    case LF_NONE: return (m->fl & XF_ZF) != 0;
    case LF_ADD8: case LF_SUB8: case LF_LOG8: case LF_INC8: case LF_DEC8:
    case LF_SHL8: case LF_SHR8: case LF_SAR8: return (m->lres & 0xFF) == 0;
    case LF_MUL8: case LF_MUL16: return false;
    default: return (m->lres & 0xFFFF) == 0;
    }
}

/* for the instructions that still set the flags themselves (after a sync) */
static inline void szp8(xt_t *m, uint8_t r)
{
    FL = (uint16_t)((FL & ~(XF_ZF | XF_SF | XF_PF)) | szp8v(r));
}

static inline void szp16(xt_t *m, uint16_t r)
{
    FL = (uint16_t)((FL & ~(XF_ZF | XF_SF | XF_PF)) | szp16v(r));
}

static AINLINE void lazy(xt_t *m, uint8_t op, uint32_t a, uint32_t b, uint32_t r)
{
    m->lop = op;
    m->la = a;
    m->lb = b;
    m->lres = r;
}

static AINLINE uint8_t add8(xt_t *m, uint8_t a, uint8_t b, int c)
{
    uint32_t r = (uint32_t)a + b + c;
    lazy(m, LF_ADD8, a, b, r);
    return (uint8_t)r;
}

static AINLINE uint16_t add16(xt_t *m, uint16_t a, uint16_t b, int c)
{
    uint32_t r = (uint32_t)a + b + c;
    lazy(m, LF_ADD16, a, b, r);
    return (uint16_t)r;
}

static AINLINE uint8_t sub8(xt_t *m, uint8_t a, uint8_t b, int c)
{
    uint32_t r = (uint32_t)a - b - c;
    lazy(m, LF_SUB8, a, b, r);
    return (uint8_t)r;
}

static AINLINE uint16_t sub16(xt_t *m, uint16_t a, uint16_t b, int c)
{
    uint32_t r = (uint32_t)a - b - c;
    lazy(m, LF_SUB16, a, b, r);
    return (uint16_t)r;
}

static AINLINE void logic8(xt_t *m, uint8_t r)
{
    m->lop = LF_LOG8;
    m->lres = r;
}

static AINLINE void logic16(xt_t *m, uint16_t r)
{
    m->lop = LF_LOG16;
    m->lres = r;
}

/* INC and DEC leave CF as it was */
static AINLINE uint8_t inc8(xt_t *m, uint8_t a, bool dec, unsigned cf)
{
    uint32_t r = (dec ? (uint32_t)a - 1 : (uint32_t)a + 1) & 0xFF;
    m->lop = dec ? LF_DEC8 : LF_INC8;               /* lb: 1, taken as known */
    m->la = a;
    m->lres = r | (uint32_t)cf << 31;               /* CF as it was */
    return (uint8_t)r;
}

static AINLINE uint16_t inc16(xt_t *m, uint16_t a, bool dec, unsigned cf)
{
    uint32_t r = (dec ? (uint32_t)a - 1 : (uint32_t)a + 1) & 0xFFFF;
    m->lop = dec ? LF_DEC16 : LF_INC16;
    m->la = a;
    m->lres = r | (uint32_t)cf << 31;
    return (uint16_t)r;
}

/* the eight ALU operations of 00-3F, 80-83: 0 ADD 1 OR 2 ADC 3 SBB 4 AND 5 SUB 6 XOR 7 CMP */
static AINLINE uint8_t alu8(xt_t *m, int op, uint8_t a, uint8_t b)
{
    switch (op) {
    case 0: return add8(m, a, b, 0);
    case 1: a |= b; logic8(m, a); return a;
    case 2: return add8(m, a, b, (int)cf_now(m));
    case 3: return sub8(m, a, b, (int)cf_now(m));
    case 4: a &= b; logic8(m, a); return a;
    case 5: return sub8(m, a, b, 0);
    case 6: a ^= b; logic8(m, a); return a;
    default: sub8(m, a, b, 0); return a;
    }
}

static AINLINE uint16_t alu16(xt_t *m, int op, uint16_t a, uint16_t b)
{
    switch (op) {
    case 0: return add16(m, a, b, 0);
    case 1: a |= b; logic16(m, a); return a;
    case 2: return add16(m, a, b, (int)cf_now(m));
    case 3: return sub16(m, a, b, (int)cf_now(m));
    case 4: a &= b; logic16(m, a); return a;
    case 5: return sub16(m, a, b, 0);
    case 6: a ^= b; logic16(m, a); return a;
    default: sub16(m, a, b, 0); return a;
    }
}

/* ---------------------------------------------------------------------------
 * ModR/M
 * ------------------------------------------------------------------------ */


/* The address of a ModR/M with memory (mod 0-2), by (mod << 3) | rm: the
 * two registers added (8: none, m->r.w[8] is 0), the segment << 8, the
 * displacement's bytes << 10, the 8088's cycles << 12. */
#define EA(r1, r2, s, len, c) ((r1) | (r2) << 4 | (s) << 8 | (len) << 10 | (c) << 12)
static const uint32_t EA_TAB[24] = {
    EA(XR_BX, XR_SI, XS_DS, 0, 7), EA(XR_BX, XR_DI, XS_DS, 0, 8), EA(XR_BP, XR_SI, XS_SS, 0, 8),
    EA(XR_BP, XR_DI, XS_SS, 0, 7), EA(XR_SI, 8, XS_DS, 0, 5),     EA(XR_DI, 8, XS_DS, 0, 5),
    EA(8, 8, XS_DS, 2, 6),         EA(XR_BX, 8, XS_DS, 0, 5),
    EA(XR_BX, XR_SI, XS_DS, 1, 11), EA(XR_BX, XR_DI, XS_DS, 1, 12), EA(XR_BP, XR_SI, XS_SS, 1, 12),
    EA(XR_BP, XR_DI, XS_SS, 1, 11), EA(XR_SI, 8, XS_DS, 1, 9),      EA(XR_DI, 8, XS_DS, 1, 9),
    EA(XR_BP, 8, XS_SS, 1, 9),      EA(XR_BX, 8, XS_DS, 1, 9),
    EA(XR_BX, XR_SI, XS_DS, 2, 11), EA(XR_BX, XR_DI, XS_DS, 2, 12), EA(XR_BP, XR_SI, XS_SS, 2, 12),
    EA(XR_BP, XR_DI, XS_SS, 2, 11), EA(XR_SI, 8, XS_DS, 2, 9),      EA(XR_DI, 8, XS_DS, 2, 9),
    EA(XR_BP, 8, XS_SS, 2, 9),      EA(XR_BX, 8, XS_DS, 2, 9),
};
#undef EA

/* The code where CS's window can't be read straight (video memory, a
 * hole) or near the segment's end: the next 32 bytes copied, the offset
 * wrapping; returns the pointer that cp[ip] reads them through. */
static __attribute__((noinline)) const uint8_t *code_copy(xt_t *m, uint8_t *buf, uint16_t ip)
{
    for (int i = 0; i < 32; i++) buf[i] = rb(m, m->base[XS_CS] + (uint16_t)(ip + i));
    return (const uint8_t *)((uintptr_t)buf - ip);
}


/* ---------------------------------------------------------------------------
 * Interrupts
 * ------------------------------------------------------------------------ */

void HOT xt_cpu_int(xt_t *m, uint8_t n)
{
    if (m->pm) {                                    /* through the IDT's gates */
        xt_pm_interrupt(m, n);
        m->halted = false;
        return;
    }
    PUSH(xt_cpu_flags(m));
    FL &= (uint16_t)~(XF_IF | XF_TF);
    PUSH(m->s[XS_CS]);
    PUSH(m->ip);
    uint32_t v = m->idt_base + (uint32_t)n * 4;     /* a 286's real mode: the IDTR's base */
    m->ip = (uint16_t)(rb(m, v) | rb(m, v + 1) << 8);
    xt_cpu_setseg(m, XS_CS, (uint16_t)(rb(m, v + 2) | rb(m, v + 3) << 8));
    m->halted = false;
}

/* an exception that returns to the instruction itself on a 286 */
static void fault(xt_t *m, uint8_t n)
{
    if (m->is286) m->ip = (uint16_t)m->ip0;
    xt_cpu_int(m, n);
}

void xt_cpu_reset(xt_t *m)
{
    static bool par_done;
    if (!par_done) {
        for (int i = 0; i < 256; i++) {
            int b = 0;
            for (int k = 0; k < 8; k++) b += (i >> k) & 1;
            PAR[i] = (b & 1) ? 0 : XF_PF;
        }
        par_done = true;
    }
    memset(&m->r, 0, sizeof m->r);
    /* real mode: the descriptors' limits 64 KB, the rights a data segment's */
    m->pm = false;
    m->cpl = 0;
    m->msw = 0;
    m->idt_base = 0;
    m->idt_limit = 0x3FF;
    m->gdt_base = 0;
    m->gdt_limit = 0xFFFF;
    m->ldt_sel = m->tr_sel = 0;
    m->ldt_base = m->tr_base = 0;
    m->ldt_limit = m->tr_limit = 0;
    m->ldt_ar = m->tr_ar = 0;
    m->pmfault = false;
    if (!m->amask) m->amask = 0xFFFFF;
    for (int s = 0; s < 4; s++) xt_cpu_setcache(m, s, 0, 0, 0xFFFF, 0x93);
    xt_cpu_setseg(m, XS_CS, 0xFFFF);
    m->ip = 0;
    m->fl = 0;
    m->lop = LF_NONE;
    m->halted = false;
    m->no_irq = false;
}

/* ---------------------------------------------------------------------------
 * Shifts and rotates (D0-D3, C0/C1): op 0 ROL 1 ROR 2 RCL 3 RCR 4 SHL 5 SHR
 * 6 SETMO (the 8086's undocumented: all ones) 7 SAR. A step at a time, the
 * flags as the last step leaves them (what an 8088 does with a count).
 * ------------------------------------------------------------------------ */

/* count: masked already (the 286's), its cycles counted by the caller */
static uint16_t HOT shift(xt_t *m, int op, uint16_t v, int count, bool word)
{
    if (!count) return v;
    /* the rotates keep SZAP and RCL/RCR read CF: they settle the lazy state;
     * the shifts set every flag themselves */
    if (op < 4) flags_sync(m);
    else m->lop = LF_NONE;
    uint16_t top = word ? 0x8000 : 0x80;
    uint16_t mask = word ? 0xFFFF : 0xFF;
    unsigned cf = FL & XF_CF, of = 0;           /* settled above when it matters */
    v &= mask;
    for (int i = 0; i < count; i++) {
        uint16_t in = v;
        switch (op) {
        case 0:
            cf = (in & top) ? 1 : 0;
            v = (uint16_t)(((in << 1) | cf) & mask);
            of = ((v & top) != 0) != cf;
            break;
        case 1:
            cf = in & 1;
            v = (uint16_t)((in >> 1) | (cf ? top : 0));
            of = ((v & top) != 0) != ((v & (top >> 1)) != 0);
            break;
        case 2: {
            unsigned out = (in & top) ? 1 : 0;
            v = (uint16_t)(((in << 1) | cf) & mask);
            cf = out;
            of = ((v & top) != 0) != cf;
            break;
        }
        case 3: {
            unsigned out = in & 1;
            v = (uint16_t)((in >> 1) | (cf ? top : 0));
            cf = out;
            of = ((v & top) != 0) != ((v & (top >> 1)) != 0);
            break;
        }
        case 4:
            cf = (in & top) ? 1 : 0;
            v = (uint16_t)((in << 1) & mask);
            of = ((v & top) != 0) != cf;
            break;
        case 5:
            cf = in & 1;
            v = (uint16_t)(in >> 1);
            of = (in & top) != 0;
            break;
        case 6:
            cf = 0;
            v = mask;
            of = 0;
            break;
        default:
            cf = in & 1;
            v = (uint16_t)((in >> 1) | (in & top));
            of = 0;
            break;
        }
    }
    FL = (uint16_t)((FL & ~(XF_CF | XF_OF)) | cf | (of ? XF_OF : 0));
    if (op >= 4) {
        if (word) szp16(m, v);
        else szp8(m, (uint8_t)v);
        FL = (uint16_t)((FL & ~XF_AF) | (op == 6 ? 0 : XF_AF));
    }
    return v;
}

/* SHL, SHR, SAR by one, without the loop, their flags left lazy (op: the
 * ModR/M's reg, 4 5 or 7) */
static AINLINE uint16_t shift1(xt_t *m, int op, uint16_t v, bool word)
{
    unsigned sz = word ? 16 : 8;
    uint32_t r;
    if (op == 4) {
        r = (uint32_t)v << 1;                       /* CF lands above */
        m->lop = word ? LF_SHL16 : LF_SHL8;
    } else if (op == 5) {
        r = (uint32_t)(v >> 1) | (uint32_t)(v & 1) << sz;
        m->la = v;
        m->lop = word ? LF_SHR16 : LF_SHR8;
    } else {
        uint32_t top = word ? 0x8000 : 0x80;
        r = (uint32_t)(v >> 1) | (v & top) | (uint32_t)(v & 1) << sz;
        m->lop = word ? LF_SAR16 : LF_SAR8;
    }
    m->lres = r;
    return (uint16_t)(r & (word ? 0xFFFF : 0xFF));
}

/* SHL, SHR, SAR by n, 1 <= n < the width: as shift() leaves them (the
 * last bit out in CF, OF of the last step) but lazily, no loop */
static AINLINE uint16_t shiftn(xt_t *m, int op, uint16_t v, int n, bool word)
{
    unsigned sz = word ? 16 : 8;
    uint32_t mask = word ? 0xFFFF : 0xFF, r;
    v &= (uint16_t)mask;
    if (op == 4) {
        r = ((uint32_t)v << n) & (mask << 1 | 1);  /* the last out lands above */
        m->lop = word ? LF_SHL16 : LF_SHL8;
    } else if (op == 5) {
        uint32_t in = (uint32_t)v >> (n - 1);       /* the last step's operand */
        r = (in >> 1) | (in & 1) << sz;
        m->la = in;
        m->lop = word ? LF_SHR16 : LF_SHR8;
    } else {
        int32_t sv = word ? (int16_t)v : (int8_t)v;
        uint32_t in = (uint32_t)(sv >> (n - 1));
        r = ((in >> 1) & mask) | (in & 1) << sz;
        m->lop = word ? LF_SAR16 : LF_SAR8;
    }
    m->lres = r;
    return (uint16_t)(r & mask);
}

/* ---------------------------------------------------------------------------
 * Multiply and divide (F6/F7)
 * ------------------------------------------------------------------------ */

/* false: a divide error */
static bool div8(xt_t *m, uint8_t d, bool sign)
{
    if (!d) return false;
    if (!sign) {
        uint16_t q = AX / d, r = AX % d;
        if (q > 0xFF) return false;
        AL = (uint8_t)q;
        AH = (uint8_t)r;
        return true;
    }
    int32_t n = (int16_t)AX, dv = (int8_t)d;
    int32_t q = n / dv, r = n % dv;
    if (q > 127 || q < (m->is286 ? -128 : -127)) return false;
    AL = (uint8_t)q;
    AH = (uint8_t)r;
    return true;
}

static bool div16(xt_t *m, uint16_t d, bool sign)
{
    if (!d) return false;
    uint32_t n = (uint32_t)DX << 16 | AX;
    if (!sign) {
        uint32_t q = n / d, r = n % d;
        if (q > 0xFFFF) return false;
        AX = (uint16_t)q;
        DX = (uint16_t)r;
        return true;
    }
    int32_t sn = (int32_t)n, dv = (int16_t)d;
    if (sn == INT32_MIN && dv == -1) return false;
    int32_t q = sn / dv, r = sn % dv;
    if (q > 32767 || q < (m->is286 ? -32768 : -32767)) return false;
    AX = (uint16_t)q;
    DX = (uint16_t)r;
    return true;
}

/* ---------------------------------------------------------------------------
 * The string instructions, REP or not. A REP that runs out of the budget, or
 * finds an interrupt waiting, stops with IP back on its prefixes: it goes on
 * where it was after the interrupt, as on the real thing.
 * ------------------------------------------------------------------------ */

/* the cycles it took (the 8088's, as the instructions count them) */
static int HOT strop(xt_t *m, uint8_t op, int seg, int rep)
{
    int cyc = 0;
    bool word = op & 1;
    int d = (FL & XF_DF) ? -(word ? 2 : 1) : (word ? 2 : 1);
    int src = seg < 0 ? XS_DS : seg;
    const int es = XS_ES;
    int per;
    switch (op) {
    case 0xA4: case 0xA5: per = word ? 25 : 17; break;
    case 0xA6: case 0xA7: per = word ? 30 : 22; break;
    case 0xAA: case 0xAB: per = word ? 14 : 10; break;
    case 0xAC: case 0xAD: per = word ? 16 : 12; break;
    case 0x6C: case 0x6D: case 0x6E: case 0x6F: per = word ? 16 : 10; break;
    default: per = word ? 19 : 15; break;
    }
    if (rep) cyc += 9;
    for (;;) {
        if (rep && !CX) break;
        uint16_t si0 = SI, di0 = DI;
        switch (op) {
        case 0xA4: wb_s(m, es, DI, rb_s(m, src, SI)); SI += d; DI += d; break;
        case 0xA5: ww_s(m, es, DI, rw_s(m, src, SI)); SI += d; DI += d; break;
        case 0xA6: sub8(m, rb_s(m, src, SI), rb_s(m, es, DI), 0); SI += d; DI += d; break;
        case 0xA7: sub16(m, rw_s(m, src, SI), rw_s(m, es, DI), 0); SI += d; DI += d; break;
        case 0xAA: wb_s(m, es, DI, AL); DI += d; break;
        case 0xAB: ww_s(m, es, DI, AX); DI += d; break;
        case 0xAC: AL = rb_s(m, src, SI); SI += d; break;
        case 0xAD: AX = rw_s(m, src, SI); SI += d; break;
        case 0xAE: sub8(m, AL, rb_s(m, es, DI), 0); DI += d; break;
        case 0xAF: sub16(m, AX, rw_s(m, es, DI), 0); DI += d; break;
        case 0x6C: wb_s(m, es, DI, xt_in(m, DX)); DI += d; break;
        case 0x6D: {
            uint16_t v = (uint16_t)(xt_in(m, DX) | xt_in(m, (uint16_t)(DX + 1)) << 8);
            ww_s(m, es, DI, v);
            DI += d;
            break;
        }
        case 0x6E: xt_out(m, DX, rb_s(m, src, SI)); SI += d; break;
        default: {
            uint16_t v = rw_s(m, src, SI);
            xt_out(m, DX, (uint8_t)v);
            xt_out(m, (uint16_t)(DX + 1), (uint8_t)(v >> 8));
            SI += d;
            break;
        }
        }
        if (UNLIKELY(m->pmfault)) {                /* a protected-mode fault: this one undone */
            SI = si0;
            DI = di0;
            return cyc;
        }
        cyc += per;
        if (!rep) break;
        CX--;
        if (op == 0xA6 || op == 0xA7 || op == 0xAE || op == 0xAF) {
            bool z = zf_now(m);
            if ((rep == 1 && !z) || (rep == 2 && z)) break;
        }
        if (!CX) break;
        /* out of time, or an interrupt waits: again from the prefixes */
        if (m->cyc - ((cyc * m->cscale) >> 8) <= 0 || (m->irq_ready && (FL & XF_IF))) {
            m->ip = (uint16_t)m->ip0;
            break;
        }
    }
    return cyc;
}

/* ---------------------------------------------------------------------------
 * One instruction
 * ------------------------------------------------------------------------ */

static AINLINE bool sf_now(const xt_t *m)
{
    switch (m->lop) {
    case LF_NONE: return (m->fl & XF_SF) != 0;
    case LF_ADD8: case LF_SUB8: case LF_LOG8: case LF_INC8: case LF_DEC8:
    case LF_SHL8: case LF_SHR8: case LF_SAR8: case LF_MUL8: return (m->lres & 0x80) != 0;
    default: return (m->lres & 0x8000) != 0;
    }
}

/* a condition, from the one flag it needs when it can */
static AINLINE bool cond(xt_t *m, int c)
{
    bool r;
    switch (c >> 1) {
    case 1: r = cf_now(m); break;
    case 2: r = zf_now(m); break;
    case 3: r = cf_now(m) || zf_now(m); break;
    case 4: r = sf_now(m); break;
    default: {
        uint16_t f = flags_now(m);
        switch (c >> 1) {
        case 0: r = f & XF_OF; break;
        case 5: r = f & XF_PF; break;
        case 6: r = ((f & XF_SF) != 0) != ((f & XF_OF) != 0); break;
        default: r = (f & XF_ZF) || (((f & XF_SF) != 0) != ((f & XF_OF) != 0)); break;
        }
        break;
    }
    }
    return (c & 1) ? !r : r;
}

#ifdef XT_TRACE
uint16_t xt_trace[1024][6];
unsigned xt_trace_n;
#endif

/* ---------------------------------------------------------------------------
 * The profile: the time of each part of the instructions (fetch and decode,
 * the execution, memory, the flags, the calls out: ports, interrupts, the
 * BIOS; and the loop between instructions), taken in a copy of the loop
 * that marks where each part begins (cpu_exec_prof). The board's RISC-V
 * reads its cycle counter (mcycle) in one instruction; the Mac, the ARM's
 * counter (24 MHz: summed over millions of parts it still averages out).
 * The marks cost time themselves: what one costs is measured at the start
 * and taken off.
 * ------------------------------------------------------------------------ */

bool xt_prof_on;
static uint64_t s_prof[XT_PROF_N];
static uint64_t s_prof_marks[XT_PROF_N];
static uint64_t s_prof_instr;
static uint32_t s_prof_mark_cost = UINT32_MAX;

static inline uint32_t prof_now(void)
{
#if defined(__riscv)
    uint32_t c;
    __asm__ volatile("csrr %0, mcycle" : "=r"(c));
    return c;
#elif defined(__aarch64__)
    uint64_t c;
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(c));
    return (uint32_t)c;
#else
    return 0;
#endif
}

/* the counter's rate: 0 for the CPU's own cycles (the board) */
uint32_t xt_prof_hz(void)
{
#if defined(__riscv)
    return 0;
#elif defined(__aarch64__)
    uint64_t f;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(f));
    return (uint32_t)f;
#else
    return 0;
#endif
}

bool xt_prof_ops;
static uint64_t s_op_t[256];
static uint32_t s_op_n[256];
static uint64_t s_op_instr;

typedef struct {
    uint32_t at;
    int part;
    bool ops;                       /* the opcodes' profile, not the parts' */
    int op;                         /* the instruction being timed, -1 none */
    uint32_t t[XT_PROF_N];
    uint32_t n[XT_PROF_N];
} prof_t;

static inline __attribute__((always_inline)) void prof_to(prof_t *p, int part)
{
    if (p->ops) return;
    uint32_t now = prof_now();
    p->t[p->part] += now - p->at;
    p->n[p->part]++;
    p->at = now;
    p->part = part;
}

/* an instruction starts: the time since the last start, to the last one's opcode */
static inline __attribute__((always_inline)) void prof_op(prof_t *p)
{
    if (!p->ops) return;
    uint32_t now = prof_now();
    if (p->op >= 0) {
        s_op_t[p->op] += now - p->at;
        s_op_n[p->op]++;
    }
    p->at = now;
    p->op = -1;
}

static void prof_begin(prof_t *p)
{
    memset(p, 0, sizeof *p);
    if (s_prof_mark_cost == UINT32_MAX) {
        /* a thousand marks in a row: what one costs */
        p->at = prof_now();
        for (int i = 0; i < 1000; i++) prof_to(p, i & 1);
        uint32_t c = (p->t[0] + p->t[1]) / 1000;
        s_prof_mark_cost = c;
        memset(p, 0, sizeof *p);
    }
    p->part = XT_PROF_LOOP;
    p->ops = xt_prof_ops;
    p->op = -1;
    p->at = prof_now();
}

static void prof_end(prof_t *p, uint32_t instr)
{
    if (p->ops) {
        s_op_instr += instr;
        return;
    }
    for (int i = 0; i < XT_PROF_N; i++) {
        s_prof[i] += p->t[i];
        s_prof_marks[i] += p->n[i];
    }
    s_prof_instr += instr;
}

/* The marks' cost taken off each part. What a mark costs in the loop is
 * not what it costs alone (the core overlaps it with the work around it):
 * with the plain loop's time for the same span (plain_t over plain_n
 * instructions, xt_cpu_loop_time) it is what makes the profiled loop as
 * fast as the plain one; without, the cost measured alone. */
void xt_cpu_profile(xt_prof_t *p, uint64_t plain_t, uint64_t plain_n)
{
    uint64_t raw = 0, marks = 0;
    for (int i = 0; i < XT_PROF_N; i++) {
        raw += s_prof[i];
        marks += s_prof_marks[i];
    }
    p->instr = s_prof_instr;
    p->raw = raw;
    p->marks = marks;
    uint64_t cost16 = (uint64_t)(s_prof_mark_cost == UINT32_MAX ? 0 : s_prof_mark_cost) << 16;
    if (plain_n && s_prof_instr && marks) {
        uint64_t want = plain_t * s_prof_instr / plain_n;      /* the plain loop's, for these */
        cost16 = raw > want ? ((raw - want) << 16) / marks : 0;
    }
    p->mark16 = cost16;
    for (int i = 0; i < XT_PROF_N; i++) {
        uint64_t c = (cost16 * s_prof_marks[i]) >> 16;
        p->t[i] = s_prof[i] > c ? s_prof[i] - c : 0;
    }
    memset(s_prof, 0, sizeof s_prof);
    memset(s_prof_marks, 0, sizeof s_prof_marks);
    s_prof_instr = 0;
}

/* ---------------------------------------------------------------------------
 * The run: the loop twice, plain and with the profile's marks
 * ------------------------------------------------------------------------ */

#define XT_PROF 0
#define EXEC_NAME cpu_exec
#define EXEC_ATTR HOT
#include "xt_exec.inc"
#undef XT_PROF
#undef EXEC_NAME
#undef EXEC_ATTR

#define XT_PROF 1
#define EXEC_NAME cpu_exec_prof
#define EXEC_ATTR __attribute__((noinline))
#include "xt_exec.inc"
#undef XT_PROF
#undef EXEC_NAME
#undef EXEC_ATTR

/* The opcodes' profile, taken: each one's time (with one mark an
 * instruction in it) and count, and the instructions; starts again. */
void xt_cpu_profile_ops(uint64_t t[256], uint32_t n[256], uint64_t *instr)
{
    memcpy(t, s_op_t, sizeof s_op_t);
    memcpy(n, s_op_n, sizeof s_op_n);
    *instr = s_op_instr;
    memset(s_op_t, 0, sizeof s_op_t);
    memset(s_op_n, 0, sizeof s_op_n);
    s_op_instr = 0;
}

/* the plain loop's own time, every run: two reads of the counter a run */
static uint64_t s_loop_t, s_loop_instr;

void HOT xt_cpu_run(xt_t *m)
{
    if (UNLIKELY(xt_prof_on)) {
        cpu_exec_prof(m, false);
        return;
    }
    uint32_t t0 = prof_now(), i0 = m->icount;
    cpu_exec(m, false);
    s_loop_t += prof_now() - t0;
    s_loop_instr += m->icount - i0;
}

void xt_cpu_loop_time(uint64_t *t, uint64_t *instr)
{
    *t = s_loop_t;
    *instr = s_loop_instr;
    s_loop_t = s_loop_instr = 0;
}

uint32_t xt_prof_now(void)
{
    return prof_now();
}

/* one instruction, for the tests (either loop) */
void xt_cpu_step(xt_t *m)
{
    if (xt_prof_on) cpu_exec_prof(m, true);
    else cpu_exec(m, true);
}
