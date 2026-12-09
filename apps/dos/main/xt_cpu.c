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
#pragma GCC optimize("O2", "jump-tables", "tree-switch-conversion")
#endif

#include "xt.h"

#include <string.h>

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

static inline uint8_t *r8p(xt_t *m, int i) { return &m->r.b[((i & 3) << 1) | (i >> 2)]; }

/* ---------------------------------------------------------------------------
 * Memory
 * ------------------------------------------------------------------------ */

static inline uint8_t rb(xt_t *m, uint32_t a)
{
    a &= 0xFFFFF;
    uint8_t *p = m->rd[a >> 16];
    return p ? p[a & 0xFFFF] : xt_mem_rd(m, a);
}

static inline void wb(xt_t *m, uint32_t a, uint8_t v)
{
    a &= 0xFFFFF;
    uint8_t *p = m->wr[a >> 16];
    if (p) p[a & 0xFFFF] = v;
    else xt_mem_wr(m, a, v);
}

/* a word at seg:off, the offset wrapping inside the segment */
static inline uint16_t rws(xt_t *m, uint32_t base, uint16_t off)
{
    return (uint16_t)(rb(m, base + off) | rb(m, base + (uint16_t)(off + 1)) << 8);
}

static inline void wws(xt_t *m, uint32_t base, uint16_t off, uint16_t v)
{
    wb(m, base + off, (uint8_t)v);
    wb(m, base + (uint16_t)(off + 1), (uint8_t)(v >> 8));
}

static inline uint8_t fetch8(xt_t *m) { return rb(m, m->base[XS_CS] + m->ip++); }

static inline uint16_t fetch16(xt_t *m)
{
    uint16_t v = rws(m, m->base[XS_CS], m->ip);
    m->ip += 2;
    return v;
}

void xt_cpu_setseg(xt_t *m, int s, uint16_t v)
{
    m->s[s] = v;
    m->base[s] = (uint32_t)v << 4;
}

void xt_cpu_push(xt_t *m, uint16_t v)
{
    SP -= 2;
    wws(m, m->base[XS_SS], SP, v);
}

uint16_t xt_cpu_pop(xt_t *m)
{
    uint16_t v = rws(m, m->base[XS_SS], SP);
    SP += 2;
    return v;
}

#define PUSH(v) xt_cpu_push(m, (uint16_t)(v))
#define POP()   xt_cpu_pop(m)

uint16_t xt_cpu_flags(xt_t *m)
{
    if (m->is286) return (uint16_t)((FL & 0x0FD5) | 0x0002);
    return (uint16_t)((FL & 0x0FD5) | 0xF002);
}

static void set_flags(xt_t *m, uint16_t f)
{
    FL = (uint16_t)(f & 0x0FD5);
}

/* ---------------------------------------------------------------------------
 * Flags
 * ------------------------------------------------------------------------ */

static inline void szp8(xt_t *m, uint8_t r)
{
    FL = (uint16_t)((FL & ~(XF_ZF | XF_SF | XF_PF)) | (r ? 0 : XF_ZF) | (r & 0x80) | PAR[r]);
}

static inline void szp16(xt_t *m, uint16_t r)
{
    FL = (uint16_t)((FL & ~(XF_ZF | XF_SF | XF_PF)) | (r ? 0 : XF_ZF) | ((r >> 8) & 0x80) | PAR[r & 0xFF]);
}

static inline uint8_t add8(xt_t *m, uint8_t a, uint8_t b, int c)
{
    uint32_t r = (uint32_t)a + b + c;
    FL = (uint16_t)((FL & ~ARITH) | ((r >> 8) & 1) | ((a ^ b ^ r) & 0x10) | (((r ^ a) & (r ^ b) & 0x80) << 4));
    szp8(m, (uint8_t)r);
    return (uint8_t)r;
}

static inline uint16_t add16(xt_t *m, uint16_t a, uint16_t b, int c)
{
    uint32_t r = (uint32_t)a + b + c;
    FL = (uint16_t)((FL & ~ARITH) | ((r >> 16) & 1) | ((a ^ b ^ r) & 0x10) | (((r ^ a) & (r ^ b) & 0x8000) >> 4));
    szp16(m, (uint16_t)r);
    return (uint16_t)r;
}

static inline uint8_t sub8(xt_t *m, uint8_t a, uint8_t b, int c)
{
    uint32_t r = (uint32_t)a - b - c;
    FL = (uint16_t)((FL & ~ARITH) | ((r >> 8) & 1) | ((a ^ b ^ r) & 0x10) | (((a ^ b) & (a ^ r) & 0x80) << 4));
    szp8(m, (uint8_t)r);
    return (uint8_t)r;
}

static inline uint16_t sub16(xt_t *m, uint16_t a, uint16_t b, int c)
{
    uint32_t r = (uint32_t)a - b - c;
    FL = (uint16_t)((FL & ~ARITH) | ((r >> 16) & 1) | ((a ^ b ^ r) & 0x10) | (((a ^ b) & (a ^ r) & 0x8000) >> 4));
    szp16(m, (uint16_t)r);
    return (uint16_t)r;
}

static inline void logic8(xt_t *m, uint8_t r)
{
    FL &= (uint16_t)~ARITH;
    szp8(m, r);
}

static inline void logic16(xt_t *m, uint16_t r)
{
    FL &= (uint16_t)~ARITH;
    szp16(m, r);
}

/* the eight ALU operations of 00-3F, 80-83: 0 ADD 1 OR 2 ADC 3 SBB 4 AND 5 SUB 6 XOR 7 CMP */
static uint8_t alu8(xt_t *m, int op, uint8_t a, uint8_t b)
{
    switch (op) {
    case 0: return add8(m, a, b, 0);
    case 1: a |= b; logic8(m, a); return a;
    case 2: return add8(m, a, b, FL & XF_CF);
    case 3: return sub8(m, a, b, FL & XF_CF);
    case 4: a &= b; logic8(m, a); return a;
    case 5: return sub8(m, a, b, 0);
    case 6: a ^= b; logic8(m, a); return a;
    default: sub8(m, a, b, 0); return a;
    }
}

static uint16_t alu16(xt_t *m, int op, uint16_t a, uint16_t b)
{
    switch (op) {
    case 0: return add16(m, a, b, 0);
    case 1: a |= b; logic16(m, a); return a;
    case 2: return add16(m, a, b, FL & XF_CF);
    case 3: return sub16(m, a, b, FL & XF_CF);
    case 4: a &= b; logic16(m, a); return a;
    case 5: return sub16(m, a, b, 0);
    case 6: a ^= b; logic16(m, a); return a;
    default: sub16(m, a, b, 0); return a;
    }
}

/* ---------------------------------------------------------------------------
 * ModR/M
 * ------------------------------------------------------------------------ */

typedef struct {
    uint8_t  mod, reg, rm;
    uint32_t base;          /* the segment's base               */
    uint16_t off;
} ea_t;

/* the 8088's cycles to compute each form's address */
static const uint8_t EA_CYC[8] = { 7, 8, 8, 7, 5, 5, 5, 5 };

static inline void modrm(xt_t *m, ea_t *e, int seg_ovr, int *cyc)
{
    uint8_t b = fetch8(m);
    e->mod = b >> 6;
    e->reg = (b >> 3) & 7;
    e->rm = b & 7;
    if (e->mod == 3) return;
    uint16_t off;
    int seg = XS_DS;
    switch (e->rm) {
    case 0: off = (uint16_t)(BX + SI); break;
    case 1: off = (uint16_t)(BX + DI); break;
    case 2: off = (uint16_t)(BP + SI); seg = XS_SS; break;
    case 3: off = (uint16_t)(BP + DI); seg = XS_SS; break;
    case 4: off = SI; break;
    case 5: off = DI; break;
    case 6:
        if (e->mod == 0) {
            off = fetch16(m);
            *cyc += 6;
            goto done;
        }
        off = BP;
        seg = XS_SS;
        break;
    default: off = BX; break;
    }
    *cyc += EA_CYC[e->rm];
    if (e->mod == 1) {
        off = (uint16_t)(off + (int8_t)fetch8(m));
        *cyc += 4;
    } else if (e->mod == 2) {
        off = (uint16_t)(off + fetch16(m));
        *cyc += 4;
    }
done:
    if (seg_ovr >= 0) seg = seg_ovr;
    e->base = m->base[seg];
    e->off = off;
}

static inline uint8_t get8(xt_t *m, const ea_t *e, int *cyc)
{
    if (e->mod == 3) return *r8p(m, e->rm);
    *cyc += 4;
    return rb(m, e->base + e->off);
}

static inline uint16_t get16(xt_t *m, const ea_t *e, int *cyc)
{
    if (e->mod == 3) return m->r.w[e->rm];
    *cyc += 8;
    return rws(m, e->base, e->off);
}

static inline void put8(xt_t *m, const ea_t *e, uint8_t v, int *cyc)
{
    if (e->mod == 3) {
        *r8p(m, e->rm) = v;
        return;
    }
    *cyc += 4;
    wb(m, e->base + e->off, v);
}

static inline void put16(xt_t *m, const ea_t *e, uint16_t v, int *cyc)
{
    if (e->mod == 3) {
        m->r.w[e->rm] = v;
        return;
    }
    *cyc += 8;
    wws(m, e->base, e->off, v);
}

/* ---------------------------------------------------------------------------
 * Interrupts
 * ------------------------------------------------------------------------ */

void xt_cpu_int(xt_t *m, uint8_t n)
{
    PUSH(xt_cpu_flags(m));
    FL &= (uint16_t)~(XF_IF | XF_TF);
    PUSH(m->s[XS_CS]);
    PUSH(m->ip);
    uint32_t v = (uint32_t)n * 4;
    m->ip = (uint16_t)(rb(m, v) | rb(m, v + 1) << 8);
    xt_cpu_setseg(m, XS_CS, (uint16_t)(rb(m, v + 2) | rb(m, v + 3) << 8));
    m->halted = false;
}

/* an exception that returns to the instruction itself on a 286 */
static void fault(xt_t *m, uint8_t n)
{
    if (m->is286) m->ip = m->ip0;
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
    for (int s = 0; s < 4; s++) xt_cpu_setseg(m, s, 0);
    xt_cpu_setseg(m, XS_CS, 0xFFFF);
    m->ip = 0;
    m->fl = 0;
    m->halted = false;
    m->no_irq = false;
}

/* ---------------------------------------------------------------------------
 * Shifts and rotates (D0-D3, C0/C1): op 0 ROL 1 ROR 2 RCL 3 RCR 4 SHL 5 SHR
 * 6 SETMO (the 8086's undocumented: all ones) 7 SAR. A step at a time, the
 * flags as the last step leaves them (what an 8088 does with a count).
 * ------------------------------------------------------------------------ */

static uint16_t shift(xt_t *m, int op, uint16_t v, int count, bool word, int *cyc)
{
    if (m->is286) count &= 31;
    if (!count) return v;
    *cyc += 4 * count;
    uint16_t top = word ? 0x8000 : 0x80;
    uint16_t mask = word ? 0xFFFF : 0xFF;
    unsigned cf = FL & XF_CF, of = 0;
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

static void strop(xt_t *m, uint8_t op, int seg, int rep, int *cyc)
{
    bool word = op & 1;
    int d = (FL & XF_DF) ? -(word ? 2 : 1) : (word ? 2 : 1);
    uint32_t src = m->base[seg < 0 ? XS_DS : seg];
    uint32_t es = m->base[XS_ES];
    int per;
    switch (op) {
    case 0xA4: case 0xA5: per = word ? 25 : 17; break;
    case 0xA6: case 0xA7: per = word ? 30 : 22; break;
    case 0xAA: case 0xAB: per = word ? 14 : 10; break;
    case 0xAC: case 0xAD: per = word ? 16 : 12; break;
    case 0x6C: case 0x6D: case 0x6E: case 0x6F: per = word ? 16 : 10; break;
    default: per = word ? 19 : 15; break;
    }
    if (rep) *cyc += 9;
    for (;;) {
        if (rep && !CX) break;
        switch (op) {
        case 0xA4: wb(m, es + DI, rb(m, src + SI)); SI += d; DI += d; break;
        case 0xA5: wws(m, es, DI, rws(m, src, SI)); SI += d; DI += d; break;
        case 0xA6: sub8(m, rb(m, src + SI), rb(m, es + DI), 0); SI += d; DI += d; break;
        case 0xA7: sub16(m, rws(m, src, SI), rws(m, es, DI), 0); SI += d; DI += d; break;
        case 0xAA: wb(m, es + DI, AL); DI += d; break;
        case 0xAB: wws(m, es, DI, AX); DI += d; break;
        case 0xAC: AL = rb(m, src + SI); SI += d; break;
        case 0xAD: AX = rws(m, src, SI); SI += d; break;
        case 0xAE: sub8(m, AL, rb(m, es + DI), 0); DI += d; break;
        case 0xAF: sub16(m, AX, rws(m, es, DI), 0); DI += d; break;
        case 0x6C: wb(m, es + DI, xt_in(m, DX)); DI += d; break;
        case 0x6D: {
            uint16_t v = (uint16_t)(xt_in(m, DX) | xt_in(m, (uint16_t)(DX + 1)) << 8);
            wws(m, es, DI, v);
            DI += d;
            break;
        }
        case 0x6E: xt_out(m, DX, rb(m, src + SI)); SI += d; break;
        default: {
            uint16_t v = rws(m, src, SI);
            xt_out(m, DX, (uint8_t)v);
            xt_out(m, (uint16_t)(DX + 1), (uint8_t)(v >> 8));
            SI += d;
            break;
        }
        }
        *cyc += per;
        if (!rep) break;
        CX--;
        if (op == 0xA6 || op == 0xA7 || op == 0xAE || op == 0xAF) {
            bool z = (FL & XF_ZF) != 0;
            if ((rep == 1 && !z) || (rep == 2 && z)) break;
        }
        if (!CX) break;
        /* out of time, or an interrupt waits: again from the prefixes */
        if (m->cyc - ((*cyc * m->cscale) >> 8) <= 0 || (m->irq_ready && (FL & XF_IF))) {
            m->ip = m->ip0;
            break;
        }
    }
}

/* ---------------------------------------------------------------------------
 * One instruction
 * ------------------------------------------------------------------------ */

static inline bool cond(xt_t *m, int c)
{
    uint16_t f = FL;
    bool r;
    switch (c >> 1) {
    case 0: r = f & XF_OF; break;
    case 1: r = f & XF_CF; break;
    case 2: r = f & XF_ZF; break;
    case 3: r = f & (XF_CF | XF_ZF); break;
    case 4: r = f & XF_SF; break;
    case 5: r = f & XF_PF; break;
    case 6: r = ((f & XF_SF) != 0) != ((f & XF_OF) != 0); break;
    default: r = (f & XF_ZF) || (((f & XF_SF) != 0) != ((f & XF_OF) != 0)); break;
    }
    return (c & 1) ? !r : r;
}

static void invalid(xt_t *m)
{
    if (m->is286) fault(m, 6);
}

#ifdef XT_TRACE
uint16_t xt_trace[1024][6];
unsigned xt_trace_n;
#endif

static void step(xt_t *m)
{
#ifdef XT_TRACE
    {
        uint16_t *t = xt_trace[xt_trace_n++ & 1023];
        t[0] = m->s[XS_CS]; t[1] = m->ip; t[2] = AX; t[3] = m->r.w[XR_SP]; t[4] = BX; t[5] = DX;
    }
#endif
    int cyc = 0;
    int seg = -1, rep = 0;
    ea_t e;
    m->ip0 = m->ip;
    bool tf = (FL & XF_TF) != 0;
    uint8_t op;

    for (;;) {
        op = fetch8(m);
        switch (op) {
        case 0x26: seg = XS_ES; cyc += 2; continue;
        case 0x2E: seg = XS_CS; cyc += 2; continue;
        case 0x36: seg = XS_SS; cyc += 2; continue;
        case 0x3E: seg = XS_DS; cyc += 2; continue;
        case 0xF0: cyc += 2; continue;
        case 0xF2: rep = 2; cyc += 2; continue;
        case 0xF3: rep = 1; cyc += 2; continue;
        case 0xF1:
            if (m->s[XS_CS] == 0xF000) break;
            cyc += 2;
            continue;
        default: break;
        }
        break;
    }

    switch (op) {
    /* the ALU: 00-3F but the prefixes and the BCD */
    case 0x00: case 0x08: case 0x10: case 0x18: case 0x20: case 0x28: case 0x30: case 0x38: {
        modrm(m, &e, seg, &cyc);
        int a = (op >> 3) & 7;
        uint8_t r = alu8(m, a, get8(m, &e, &cyc), *r8p(m, e.reg));
        if (a != 7) put8(m, &e, r, &cyc);
        cyc += 3;
        break;
    }
    case 0x01: case 0x09: case 0x11: case 0x19: case 0x21: case 0x29: case 0x31: case 0x39: {
        modrm(m, &e, seg, &cyc);
        int a = (op >> 3) & 7;
        uint16_t r = alu16(m, a, get16(m, &e, &cyc), m->r.w[e.reg]);
        if (a != 7) put16(m, &e, r, &cyc);
        cyc += 3;
        break;
    }
    case 0x02: case 0x0A: case 0x12: case 0x1A: case 0x22: case 0x2A: case 0x32: case 0x3A: {
        modrm(m, &e, seg, &cyc);
        int a = (op >> 3) & 7;
        uint8_t *d = r8p(m, e.reg);
        uint8_t r = alu8(m, a, *d, get8(m, &e, &cyc));
        if (a != 7) *d = r;
        cyc += 3;
        break;
    }
    case 0x03: case 0x0B: case 0x13: case 0x1B: case 0x23: case 0x2B: case 0x33: case 0x3B: {
        modrm(m, &e, seg, &cyc);
        int a = (op >> 3) & 7;
        uint16_t r = alu16(m, a, m->r.w[e.reg], get16(m, &e, &cyc));
        if (a != 7) m->r.w[e.reg] = r;
        cyc += 3;
        break;
    }
    case 0x04: case 0x0C: case 0x14: case 0x1C: case 0x24: case 0x2C: case 0x34: case 0x3C: {
        int a = (op >> 3) & 7;
        uint8_t r = alu8(m, a, AL, fetch8(m));
        if (a != 7) AL = r;
        cyc += 4;
        break;
    }
    case 0x05: case 0x0D: case 0x15: case 0x1D: case 0x25: case 0x2D: case 0x35: case 0x3D: {
        int a = (op >> 3) & 7;
        uint16_t r = alu16(m, a, AX, fetch16(m));
        if (a != 7) AX = r;
        cyc += 4;
        break;
    }

    case 0x06: case 0x0E: case 0x16: case 0x1E:
        PUSH(m->s[op >> 3]);
        cyc += 14;
        break;
    case 0x07: case 0x17: case 0x1F:
        xt_cpu_setseg(m, op >> 3, POP());
        if (op == 0x17) m->no_irq = true;
        cyc += 12;
        break;
    case 0x0F:
        if (!m->is286) {
            xt_cpu_setseg(m, XS_CS, POP());         /* POP CS, the 8086's */
            cyc += 12;
            break;
        }
        {
            uint8_t o2 = fetch8(m);
            if (o2 == 0x01) {
                modrm(m, &e, seg, &cyc);
                if (e.reg == 4) put16(m, &e, 0xFFF0, &cyc);           /* SMSW */
                else if (e.reg == 6) (void)get16(m, &e, &cyc);        /* LMSW: real mode stays */
                else fault(m, 6);
            } else if (o2 == 0x05 || o2 == 0x06) {
                /* LOADALL, CLTS: nothing to do in real mode */
            } else {
                fault(m, 6);
            }
            cyc += 3;
        }
        break;

    case 0x27: {                                    /* DAA */
        uint8_t al = AL;
        bool cf = FL & XF_CF, af = FL & XF_AF;
        bool ncf = false, naf = false;
        if ((al & 0x0F) > 9 || af) {
            AL = (uint8_t)(AL + 6);
            naf = true;
        }
        if (al > (af ? 0x9F : 0x99) || cf) {
            AL = (uint8_t)(AL + 0x60);
            ncf = true;
        }
        FL = (uint16_t)((FL & ~(XF_CF | XF_AF | XF_OF)) | (ncf ? XF_CF : 0) | (naf ? XF_AF : 0) |
                        ((~al & AL & 0x80) ? XF_OF : 0));
        szp8(m, AL);
        cyc += 4;
        break;
    }
    case 0x2F: {                                    /* DAS */
        uint8_t al = AL;
        bool cf = FL & XF_CF, af = FL & XF_AF;
        bool ncf = false, naf = false;
        if ((al & 0x0F) > 9 || af) {
            AL = (uint8_t)(AL - 6);
            naf = true;
        }
        if (al > (af ? 0x9F : 0x99) || cf) {
            AL = (uint8_t)(AL - 0x60);
            ncf = true;
        }
        FL = (uint16_t)((FL & ~(XF_CF | XF_AF | XF_OF)) | (ncf ? XF_CF : 0) | (naf ? XF_AF : 0) |
                        ((al & ~AL & 0x80) ? XF_OF : 0));
        szp8(m, AL);
        cyc += 4;
        break;
    }
    case 0x37: case 0x3F: {                         /* AAA, AAS */
        bool adj = (AL & 0x0F) > 9 || (FL & XF_AF);
        uint8_t al = AL;
        if (adj) {
            if (op == 0x37) {
                if (m->is286) AX = (uint16_t)(AX + 0x106);
                else {
                    AL = (uint8_t)(AL + 6);
                    AH = (uint8_t)(AH + 1);
                }
            } else {
                if (m->is286) AX = (uint16_t)(AX - 6), AH = (uint8_t)(AH - 1);
                else {
                    AL = (uint8_t)(AL - 6);
                    AH = (uint8_t)(AH - 1);
                }
            }
        }
        szp8(m, AL);
        FL = (uint16_t)((FL & ~(XF_CF | XF_AF | XF_OF)) | (adj ? XF_CF | XF_AF : 0));
        if (op == 0x37 && adj && al >= 0x7A && al <= 0x7F) FL |= XF_OF;
        if (op == 0x3F && adj && al >= 0x80 && al <= 0x85) FL |= XF_OF;
        AL &= 0x0F;
        cyc += 8;
        break;
    }

    case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x46: case 0x47: {
        uint16_t cf = FL & XF_CF;
        m->r.w[op & 7] = add16(m, m->r.w[op & 7], 1, 0);
        FL = (uint16_t)((FL & ~XF_CF) | cf);
        cyc += 2;
        break;
    }
    case 0x48: case 0x49: case 0x4A: case 0x4B: case 0x4C: case 0x4D: case 0x4E: case 0x4F: {
        uint16_t cf = FL & XF_CF;
        m->r.w[op & 7] = sub16(m, m->r.w[op & 7], 1, 0);
        FL = (uint16_t)((FL & ~XF_CF) | cf);
        cyc += 2;
        break;
    }
    case 0x50: case 0x51: case 0x52: case 0x53: case 0x55: case 0x56: case 0x57:
        PUSH(m->r.w[op & 7]);
        cyc += 15;
        break;
    case 0x54:
        if (m->is286) PUSH(SP);
        else {
            SP -= 2;
            wws(m, m->base[XS_SS], SP, SP);
        }
        cyc += 15;
        break;
    case 0x58: case 0x59: case 0x5A: case 0x5B: case 0x5C: case 0x5D: case 0x5E: case 0x5F: {
        uint16_t v = POP();
        m->r.w[op & 7] = v;
        cyc += 12;
        break;
    }

    case 0x60:
        if (!m->is286) goto jcc;
        {
            uint16_t sp = SP;
            PUSH(AX); PUSH(CX); PUSH(DX); PUSH(BX); PUSH(sp); PUSH(BP); PUSH(SI); PUSH(DI);
            cyc += 36;
        }
        break;
    case 0x61:
        if (!m->is286) goto jcc;
        DI = POP(); SI = POP(); BP = POP(); (void)POP(); BX = POP(); DX = POP(); CX = POP(); AX = POP();
        cyc += 51;
        break;
    case 0x62:
        if (!m->is286) goto jcc;
        modrm(m, &e, seg, &cyc);
        if (e.mod == 3) {
            fault(m, 6);
            break;
        }
        {
            int16_t v = (int16_t)m->r.w[e.reg];
            int16_t lo = (int16_t)rws(m, e.base, e.off), hi = (int16_t)rws(m, e.base, (uint16_t)(e.off + 2));
            if (v < lo || v > hi) fault(m, 5);
            cyc += 33;
        }
        break;
    case 0x63: case 0x64: case 0x65: case 0x66: case 0x67:
        if (!m->is286) goto jcc;
        fault(m, 6);
        break;
    case 0x68:
        if (!m->is286) goto jcc;
        PUSH(fetch16(m));
        cyc += 10;
        break;
    case 0x6A:
        if (!m->is286) goto jcc;
        PUSH((int8_t)fetch8(m));
        cyc += 10;
        break;
    case 0x69: case 0x6B:
        if (!m->is286) goto jcc;
        {
            modrm(m, &e, seg, &cyc);
            int32_t a = (int16_t)get16(m, &e, &cyc);
            int32_t b = op == 0x69 ? (int16_t)fetch16(m) : (int8_t)fetch8(m);
            int32_t r = a * b;
            m->r.w[e.reg] = (uint16_t)r;
            bool ov = r != (int16_t)r;
            FL = (uint16_t)((FL & ~(XF_CF | XF_OF)) | (ov ? XF_CF | XF_OF : 0));
            cyc += 80;
        }
        break;
    case 0x6C: case 0x6D: case 0x6E: case 0x6F:
        if (!m->is286) goto jcc;
        strop(m, op, seg, rep ? 1 : 0, &cyc);
        break;

    case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x76: case 0x77:
    case 0x78: case 0x79: case 0x7A: case 0x7B: case 0x7C: case 0x7D: case 0x7E: case 0x7F:
    jcc: {
        int8_t d = (int8_t)fetch8(m);
        if (cond(m, op & 15)) {
            m->ip = (uint16_t)(m->ip + d);
            cyc += 16;
        } else {
            cyc += 4;
        }
        break;
    }

    case 0x80: case 0x82: {
        modrm(m, &e, seg, &cyc);
        uint8_t v = get8(m, &e, &cyc);
        uint8_t r = alu8(m, e.reg, v, fetch8(m));
        if (e.reg != 7) put8(m, &e, r, &cyc);
        cyc += 4;
        break;
    }
    case 0x81: case 0x83: {
        modrm(m, &e, seg, &cyc);
        uint16_t v = get16(m, &e, &cyc);
        uint16_t imm = op == 0x81 ? fetch16(m) : (uint16_t)(int8_t)fetch8(m);
        uint16_t r = alu16(m, e.reg, v, imm);
        if (e.reg != 7) put16(m, &e, r, &cyc);
        cyc += 4;
        break;
    }
    case 0x84:
        modrm(m, &e, seg, &cyc);
        logic8(m, (uint8_t)(get8(m, &e, &cyc) & *r8p(m, e.reg)));
        cyc += 3;
        break;
    case 0x85:
        modrm(m, &e, seg, &cyc);
        logic16(m, (uint16_t)(get16(m, &e, &cyc) & m->r.w[e.reg]));
        cyc += 3;
        break;
    case 0x86: {
        modrm(m, &e, seg, &cyc);
        uint8_t v = get8(m, &e, &cyc);
        put8(m, &e, *r8p(m, e.reg), &cyc);
        *r8p(m, e.reg) = v;
        cyc += 4;
        break;
    }
    case 0x87: {
        modrm(m, &e, seg, &cyc);
        uint16_t v = get16(m, &e, &cyc);
        put16(m, &e, m->r.w[e.reg], &cyc);
        m->r.w[e.reg] = v;
        cyc += 4;
        break;
    }
    case 0x88:
        modrm(m, &e, seg, &cyc);
        put8(m, &e, *r8p(m, e.reg), &cyc);
        cyc += 2;
        break;
    case 0x89:
        modrm(m, &e, seg, &cyc);
        put16(m, &e, m->r.w[e.reg], &cyc);
        cyc += 2;
        break;
    case 0x8A:
        modrm(m, &e, seg, &cyc);
        *r8p(m, e.reg) = get8(m, &e, &cyc);
        cyc += 2;
        break;
    case 0x8B:
        modrm(m, &e, seg, &cyc);
        m->r.w[e.reg] = get16(m, &e, &cyc);
        cyc += 2;
        break;
    case 0x8C:
        modrm(m, &e, seg, &cyc);
        if (m->is286 && e.reg > 3) {
            fault(m, 6);
            break;
        }
        put16(m, &e, m->s[e.reg & 3], &cyc);
        cyc += 2;
        break;
    case 0x8D:
        modrm(m, &e, seg, &cyc);
        if (e.mod == 3) {
            invalid(m);
            break;
        }
        m->r.w[e.reg] = e.off;
        cyc += 2;
        break;
    case 0x8E: {
        modrm(m, &e, seg, &cyc);
        int s = e.reg & 3;
        if (m->is286 && (e.reg > 3 || s == XS_CS)) {
            fault(m, 6);
            break;
        }
        xt_cpu_setseg(m, s, get16(m, &e, &cyc));
        if (s == XS_SS) m->no_irq = true;
        cyc += 2;
        break;
    }
    case 0x8F: {
        modrm(m, &e, seg, &cyc);
        uint16_t v = POP();
        put16(m, &e, v, &cyc);
        cyc += 12;
        break;
    }

    case 0x90:
        cyc += 3;
        break;
    case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97: {
        uint16_t t = AX;
        AX = m->r.w[op & 7];
        m->r.w[op & 7] = t;
        cyc += 3;
        break;
    }
    case 0x98: AX = (uint16_t)(int8_t)AL; cyc += 2; break;
    case 0x99: DX = (AX & 0x8000) ? 0xFFFF : 0; cyc += 5; break;
    case 0x9A: {
        uint16_t ip = fetch16(m), cs = fetch16(m);
        PUSH(m->s[XS_CS]);
        PUSH(m->ip);
        xt_cpu_setseg(m, XS_CS, cs);
        m->ip = ip;
        cyc += 36;
        break;
    }
    case 0x9B: cyc += 3; break;
    case 0x9C: PUSH(xt_cpu_flags(m)); cyc += 14; break;
    case 0x9D: set_flags(m, POP()); cyc += 12; break;
    case 0x9E: FL = (uint16_t)((FL & 0xFF00) | (AH & 0xD5)); cyc += 4; break;
    case 0x9F: AH = (uint8_t)((FL & 0xD5) | 0x02); cyc += 4; break;

    case 0xA0: AL = rb(m, m->base[seg < 0 ? XS_DS : seg] + fetch16(m)); cyc += 14; break;
    case 0xA1: { uint16_t o = fetch16(m); AX = rws(m, m->base[seg < 0 ? XS_DS : seg], o); cyc += 18; break; }
    case 0xA2: wb(m, m->base[seg < 0 ? XS_DS : seg] + fetch16(m), AL); cyc += 14; break;
    case 0xA3: { uint16_t o = fetch16(m); wws(m, m->base[seg < 0 ? XS_DS : seg], o, AX); cyc += 18; break; }
    case 0xA4: case 0xA5: case 0xA6: case 0xA7: case 0xAA: case 0xAB: case 0xAC: case 0xAD: case 0xAE: case 0xAF:
        strop(m, op, seg, rep, &cyc);
        break;
    case 0xA8: logic8(m, (uint8_t)(AL & fetch8(m))); cyc += 4; break;
    case 0xA9: logic16(m, (uint16_t)(AX & fetch16(m))); cyc += 4; break;

    case 0xB0: case 0xB1: case 0xB2: case 0xB3: case 0xB4: case 0xB5: case 0xB6: case 0xB7:
        *r8p(m, op & 7) = fetch8(m);
        cyc += 4;
        break;
    case 0xB8: case 0xB9: case 0xBA: case 0xBB: case 0xBC: case 0xBD: case 0xBE: case 0xBF:
        m->r.w[op & 7] = fetch16(m);
        cyc += 4;
        break;

    case 0xC0: case 0xC1:
        if (!m->is286) {
            op = (uint8_t)(op + 2);                 /* the 8086's aliases of C2/C3 */
            goto ret_near;
        }
        modrm(m, &e, seg, &cyc);
        if (op == 0xC0) {
            uint8_t v = get8(m, &e, &cyc);
            put8(m, &e, (uint8_t)shift(m, e.reg, v, fetch8(m), false, &cyc), &cyc);
        } else {
            uint16_t v = get16(m, &e, &cyc);
            put16(m, &e, shift(m, e.reg, v, fetch8(m), true, &cyc), &cyc);
        }
        cyc += 5;
        break;
    case 0xC2: case 0xC3:
    ret_near: {
        uint16_t n = op == 0xC2 ? fetch16(m) : 0;
        m->ip = POP();
        SP = (uint16_t)(SP + n);
        cyc += 20;
        break;
    }
    case 0xC4: case 0xC5:
        modrm(m, &e, seg, &cyc);
        if (e.mod == 3) {
            invalid(m);
            break;
        }
        m->r.w[e.reg] = rws(m, e.base, e.off);
        xt_cpu_setseg(m, op == 0xC4 ? XS_ES : XS_DS, rws(m, e.base, (uint16_t)(e.off + 2)));
        cyc += 24;
        break;
    case 0xC6:
        modrm(m, &e, seg, &cyc);
        put8(m, &e, fetch8(m), &cyc);
        cyc += 4;
        break;
    case 0xC7:
        modrm(m, &e, seg, &cyc);
        put16(m, &e, fetch16(m), &cyc);
        cyc += 4;
        break;
    case 0xC8:
        if (!m->is286) {
            op = 0xCA;
            goto ret_far;
        }
        {
            uint16_t size = fetch16(m);
            uint8_t level = fetch8(m) & 31;
            PUSH(BP);
            uint16_t frame = SP;
            for (int i = 1; i < level; i++) {
                BP -= 2;
                PUSH(rws(m, m->base[XS_SS], BP));
            }
            if (level) PUSH(frame);
            BP = frame;
            SP = (uint16_t)(SP - size);
            cyc += 15 + 4 * level;
        }
        break;
    case 0xC9:
        if (!m->is286) {
            op = 0xCB;
            goto ret_far;
        }
        SP = BP;
        BP = POP();
        cyc += 8;
        break;
    case 0xCA: case 0xCB:
    ret_far: {
        uint16_t n = op == 0xCA ? fetch16(m) : 0;
        m->ip = POP();
        xt_cpu_setseg(m, XS_CS, POP());
        SP = (uint16_t)(SP + n);
        cyc += 32;
        break;
    }
    case 0xCC: xt_cpu_int(m, 3); cyc += 72; break;
    case 0xCD: { uint8_t n = fetch8(m); xt_cpu_int(m, n); cyc += 71; break; }
    case 0xCE:
        if (FL & XF_OF) {
            xt_cpu_int(m, 4);
            cyc += 73;
        } else {
            cyc += 4;
        }
        break;
    case 0xCF:
        m->ip = POP();
        xt_cpu_setseg(m, XS_CS, POP());
        set_flags(m, POP());
        cyc += 44;
        break;

    case 0xD0: case 0xD1: case 0xD2: case 0xD3: {
        modrm(m, &e, seg, &cyc);
        int n = (op & 2) ? CL : 1;
        if (op & 1) {
            uint16_t v = get16(m, &e, &cyc);
            put16(m, &e, shift(m, e.reg, v, n, true, &cyc), &cyc);
        } else {
            uint8_t v = get8(m, &e, &cyc);
            put8(m, &e, (uint8_t)shift(m, e.reg, v, n, false, &cyc), &cyc);
        }
        cyc += 2;
        break;
    }
    case 0xD4: {                                    /* AAM */
        uint8_t b = fetch8(m);
        if (!b) {
            fault(m, 0);
            break;
        }
        uint8_t al = AL;
        AH = (uint8_t)(al / b);
        AL = (uint8_t)(al % b);
        szp8(m, AL);
        FL &= (uint16_t)~(XF_CF | XF_OF | XF_AF);
        cyc += 83;
        break;
    }
    case 0xD5: {                                    /* AAD: an ADD of AL and AH*b */
        uint8_t b = fetch8(m);
        uint8_t t = (uint8_t)(AH * b);
        AL = add8(m, AL, t, 0);
        AH = 0;
        cyc += 60;
        break;
    }
    case 0xD6: AL = (FL & XF_CF) ? 0xFF : 0; cyc += 3; break;   /* SALC */
    case 0xD7: AL = rb(m, m->base[seg < 0 ? XS_DS : seg] + (uint16_t)(BX + AL)); cyc += 11; break;
    case 0xD8: case 0xD9: case 0xDA: case 0xDB: case 0xDC: case 0xDD: case 0xDE: case 0xDF:
        modrm(m, &e, seg, &cyc);                    /* no coprocessor: nothing happens */
        cyc += 2;
        break;

    case 0xE0: case 0xE1: case 0xE2: {
        int8_t d = (int8_t)fetch8(m);
        CX--;
        bool z = (FL & XF_ZF) != 0;
        bool go = CX && (op == 0xE2 || (op == 0xE1 && z) || (op == 0xE0 && !z));
        if (go) {
            m->ip = (uint16_t)(m->ip + d);
            cyc += 17;
        } else {
            cyc += 5;
        }
        break;
    }
    case 0xE3: {
        int8_t d = (int8_t)fetch8(m);
        if (!CX) {
            m->ip = (uint16_t)(m->ip + d);
            cyc += 18;
        } else {
            cyc += 6;
        }
        break;
    }
    case 0xE4: AL = xt_in(m, fetch8(m)); cyc += 10; break;
    case 0xE5: { uint8_t p = fetch8(m); AL = xt_in(m, p); AH = xt_in(m, (uint8_t)(p + 1)); cyc += 14; break; }
    case 0xE6: xt_out(m, fetch8(m), AL); cyc += 10; break;
    case 0xE7: { uint8_t p = fetch8(m); xt_out(m, p, AL); xt_out(m, (uint8_t)(p + 1), AH); cyc += 14; break; }
    case 0xE8: {
        uint16_t d = fetch16(m);
        PUSH(m->ip);
        m->ip = (uint16_t)(m->ip + d);
        cyc += 23;
        break;
    }
    case 0xE9: { uint16_t d = fetch16(m); m->ip = (uint16_t)(m->ip + d); cyc += 15; break; }
    case 0xEA: {
        uint16_t ip = fetch16(m), cs = fetch16(m);
        xt_cpu_setseg(m, XS_CS, cs);
        m->ip = ip;
        cyc += 15;
        break;
    }
    case 0xEB: { int8_t d = (int8_t)fetch8(m); m->ip = (uint16_t)(m->ip + d); cyc += 15; break; }
    case 0xEC: AL = xt_in(m, DX); cyc += 8; break;
    case 0xED: AL = xt_in(m, DX); AH = xt_in(m, (uint16_t)(DX + 1)); cyc += 12; break;
    case 0xEE: xt_out(m, DX, AL); cyc += 8; break;
    case 0xEF: xt_out(m, DX, AL); xt_out(m, (uint16_t)(DX + 1), AH); cyc += 12; break;

    case 0xF1: {                                    /* the BIOS, from the ROM */
        uint8_t id = fetch8(m);
        m->hle_count[id]++;
        xt_bios_hle(m, id);
        cyc += 30;
        break;
    }
    case 0xF4: m->halted = true; cyc += 2; break;
    case 0xF5: FL ^= XF_CF; cyc += 2; break;
    case 0xF6: case 0xF7: {
        modrm(m, &e, seg, &cyc);
        bool w = op & 1;
        switch (e.reg) {
        case 0: case 1:
            if (w) {
                uint16_t v = get16(m, &e, &cyc);
                logic16(m, (uint16_t)(v & fetch16(m)));
            } else {
                uint8_t v = get8(m, &e, &cyc);
                logic8(m, (uint8_t)(v & fetch8(m)));
            }
            cyc += 5;
            break;
        case 2:
            if (w) put16(m, &e, (uint16_t)~get16(m, &e, &cyc), &cyc);
            else put8(m, &e, (uint8_t)~get8(m, &e, &cyc), &cyc);
            cyc += 3;
            break;
        case 3:
            if (w) put16(m, &e, sub16(m, 0, get16(m, &e, &cyc), 0), &cyc);
            else put8(m, &e, sub8(m, 0, get8(m, &e, &cyc), 0), &cyc);
            cyc += 3;
            break;
        case 4: case 5: {
            bool sign = e.reg == 5;
            bool ov;
            if (w) {
                uint16_t v = get16(m, &e, &cyc);
                uint32_t r;
                if (sign) r = (uint32_t)((int32_t)(int16_t)AX * (int16_t)v);
                else r = (uint32_t)AX * v;
                AX = (uint16_t)r;
                DX = (uint16_t)(r >> 16);
                ov = sign ? (int32_t)r != (int16_t)r : (r >> 16) != 0;
                cyc += sign ? 134 : 118;
            } else {
                uint8_t v = get8(m, &e, &cyc);
                if (sign) AX = (uint16_t)((int16_t)(int8_t)AL * (int8_t)v);
                else AX = (uint16_t)(AL * v);
                ov = sign ? (int16_t)AX != (int8_t)AL : AH != 0;
                cyc += sign ? 80 : 70;
            }
            FL = (uint16_t)((FL & ~(XF_CF | XF_OF)) | (ov ? XF_CF | XF_OF : 0));
            if (!m->is286) {
                /* the 8088 leaves ZF, SF, PF from the high half */
                if (w) szp16(m, DX);
                else szp8(m, AH);
                FL &= (uint16_t)~XF_ZF;
            }
            break;
        }
        default: {
            bool sign = e.reg == 7;
            bool ok;
            if (w) {
                ok = div16(m, get16(m, &e, &cyc), sign);
                cyc += sign ? 174 : 152;
            } else {
                ok = div8(m, get8(m, &e, &cyc), sign);
                cyc += sign ? 112 : 85;
            }
            if (!ok) fault(m, 0);
            break;
        }
        }
        break;
    }
    case 0xF8: FL &= (uint16_t)~XF_CF; cyc += 2; break;
    case 0xF9: FL |= XF_CF; cyc += 2; break;
    case 0xFA: FL &= (uint16_t)~XF_IF; cyc += 2; break;
    case 0xFB: FL |= XF_IF; m->no_irq = true; cyc += 2; break;
    case 0xFC: FL &= (uint16_t)~XF_DF; cyc += 2; break;
    case 0xFD: FL |= XF_DF; cyc += 2; break;
    case 0xFE: {
        modrm(m, &e, seg, &cyc);
        uint16_t cf = FL & XF_CF;
        if (e.reg == 0) put8(m, &e, add8(m, get8(m, &e, &cyc), 1, 0), &cyc);
        else if (e.reg == 1) put8(m, &e, sub8(m, get8(m, &e, &cyc), 1, 0), &cyc);
        else {
            invalid(m);
            break;
        }
        FL = (uint16_t)((FL & ~XF_CF) | cf);
        cyc += 3;
        break;
    }
    case 0xFF: {
        modrm(m, &e, seg, &cyc);
        switch (e.reg) {
        case 0: case 1: {
            uint16_t cf = FL & XF_CF;
            uint16_t v = get16(m, &e, &cyc);
            put16(m, &e, e.reg ? sub16(m, v, 1, 0) : add16(m, v, 1, 0), &cyc);
            FL = (uint16_t)((FL & ~XF_CF) | cf);
            cyc += 3;
            break;
        }
        case 2: {
            uint16_t t = get16(m, &e, &cyc);
            PUSH(m->ip);
            m->ip = t;
            cyc += 21;
            break;
        }
        case 3: {
            if (e.mod == 3) {
                invalid(m);
                break;
            }
            uint16_t ip = rws(m, e.base, e.off), cs = rws(m, e.base, (uint16_t)(e.off + 2));
            PUSH(m->s[XS_CS]);
            PUSH(m->ip);
            xt_cpu_setseg(m, XS_CS, cs);
            m->ip = ip;
            cyc += 53;
            break;
        }
        case 4:
            m->ip = get16(m, &e, &cyc);
            cyc += 11;
            break;
        case 5: {
            if (e.mod == 3) {
                invalid(m);
                break;
            }
            uint16_t ip = rws(m, e.base, e.off), cs = rws(m, e.base, (uint16_t)(e.off + 2));
            xt_cpu_setseg(m, XS_CS, cs);
            m->ip = ip;
            cyc += 24;
            break;
        }
        default: {
            if (e.reg == 7 && m->is286) {
                fault(m, 6);
                break;
            }
            uint16_t v;
            if (e.mod == 3 && e.rm == XR_SP && !m->is286) {
                SP -= 2;
                v = SP;
                wws(m, m->base[XS_SS], SP, v);
            } else {
                v = get16(m, &e, &cyc);
                PUSH(v);
            }
            cyc += 16;
            break;
        }
        }
        break;
    }
    default:
        invalid(m);
        cyc += 2;
        break;
    }

    m->cyc -= (cyc * m->cscale) >> 8;
    m->icount++;
    if (tf) xt_cpu_int(m, 1);
}

/* ---------------------------------------------------------------------------
 * The run
 * ------------------------------------------------------------------------ */

void xt_cpu_run(xt_t *m)
{
    while (m->cyc > 0) {
        if (m->irq_ready && (FL & XF_IF) && !m->no_irq) {
            int v = xt_pic_ack(m);
            if (v >= 0) {
                xt_cpu_int(m, (uint8_t)v);
                m->cyc -= (61 * m->cscale) >> 8;
            }
        }
        m->no_irq = false;
        if (m->halted) {
            m->cyc = 0;                         /* nothing until the next event */
            break;
        }
        step(m);
    }
}

/* one instruction, for the tests */
void xt_cpu_step(xt_t *m);
void xt_cpu_step(xt_t *m)
{
    step(m);
}
