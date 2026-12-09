/*
 * P4OS - TI-99/4A: the TMS9900.
 *
 * Sixteen registers that are not in the chip: the workspace pointer (WP)
 * says where in memory they are, and every instruction reads and writes
 * them there (on the TI, almost always in the scratchpad at >8300). Then
 * the program counter and the status register:
 *
 *   ST  bit 15 L> (logical greater)    11 OV (overflow)
 *          14 A> (arithmetic greater)  10 OP (odd parity, bytes)
 *          13 EQ                        9 X  (in an XOP)
 *          12 C  (carry)              3-0 the interrupt mask
 *
 * (bit 15 the leftmost, which TI calls bit 0). Each instruction costs the
 * clock cycles of the data manual's table for it and its addressing
 * modes; the memory accesses add their wait states where they happen
 * (ti_bus.h). Every access the real chip makes is made, the read of a
 * destination before it is written included, so the cycles come out as
 * the hardware's and the memory-mapped ports see what they would.
 *
 * Interrupts: the TI wires the 9901's request as level 1; it is taken
 * between instructions when the mask in ST lets level 1 in, except right
 * after BLWP and XOP and after taking one (the routine's first instruction
 * always runs), as the chip does.
 */
#pragma GCC optimize("O2", "jump-tables", "tree-switch-conversion")

#include "ti_bus.h"

#include <string.h>

#define ST_LGT 0x8000
#define ST_AGT 0x4000
#define ST_EQ  0x2000
#define ST_C   0x1000
#define ST_OV  0x0800
#define ST_OP  0x0400
#define ST_X   0x0200

static uint8_t s_parity[256];
static bool s_parity_ready;

static void parity_init(void)
{
    for (int i = 0; i < 256; i++) {
        int b = 0;
        for (int k = 0; k < 8; k++) b += (i >> k) & 1;
        s_parity[i] = (uint8_t)(b & 1);
    }
    s_parity_ready = true;
}

/* ---------------------------------------------------------------------------
 * Helpers
 * ------------------------------------------------------------------------ */

#define RD(a)     ti_rd16(m, (uint16_t)(a))
#define WR(a, v)  ti_wr16(m, (uint16_t)(a), (uint16_t)(v))
#define REG(n)    ((uint16_t)(m->cpu.wp + 2 * (n)))

static inline uint16_t fetch(ti_mach_t *m)
{
    uint16_t v = RD(m->cpu.pc);
    m->cpu.pc += 2;
    return v;
}

static inline uint8_t byte_of(uint16_t w, uint16_t a)
{
    return (a & 1) ? (uint8_t)w : (uint8_t)(w >> 8);
}

static inline uint16_t byte_into(uint16_t w, uint16_t a, uint8_t b)
{
    return (a & 1) ? (uint16_t)((w & 0xFF00) | b) : (uint16_t)((w & 0x00FF) | (b << 8));
}

/* L>, A> and EQ: the value compared with zero */
static inline void st_lae(ti_cpu_t *c, uint16_t v)
{
    c->st &= (uint16_t)~(ST_LGT | ST_AGT | ST_EQ);
    if (!v) c->st |= ST_EQ;
    else c->st |= (v & 0x8000) ? ST_LGT : (ST_LGT | ST_AGT);
}

/* the same for a byte, and its parity */
static inline void st_lae8(ti_cpu_t *c, uint8_t v)
{
    st_lae(c, (uint16_t)(v << 8));
    c->st &= (uint16_t)~ST_OP;
    if (s_parity[v]) c->st |= ST_OP;
}

/* s compared with d */
static inline void st_cmp(ti_cpu_t *c, uint16_t s, uint16_t d)
{
    c->st &= (uint16_t)~(ST_LGT | ST_AGT | ST_EQ);
    if (s == d) c->st |= ST_EQ;
    else {
        if (s > d) c->st |= ST_LGT;
        if ((int16_t)s > (int16_t)d) c->st |= ST_AGT;
    }
}

/* d + s, and its flags (bytes come in their word's top half) */
static inline uint16_t add(ti_cpu_t *c, uint16_t d, uint16_t s)
{
    uint32_t r = (uint32_t)d + s;
    uint16_t w = (uint16_t)r;
    c->st &= (uint16_t)~(ST_C | ST_OV);
    if (r > 0xFFFF) c->st |= ST_C;
    if (~(d ^ s) & (d ^ w) & 0x8000) c->st |= ST_OV;
    st_lae(c, w);
    return w;
}

/* d - s: the carry is set when nothing was borrowed */
static inline uint16_t sub(ti_cpu_t *c, uint16_t d, uint16_t s)
{
    uint16_t w = (uint16_t)(d - s);
    c->st &= (uint16_t)~(ST_C | ST_OV);
    if (d >= s) c->st |= ST_C;
    if ((d ^ s) & (d ^ w) & 0x8000) c->st |= ST_OV;
    st_lae(c, w);
    return w;
}

/* an operand's address (T: 0 register, 1 indirect, 2 symbolic/indexed,
 * 3 indirect with increment) */
static inline uint16_t ea(ti_mach_t *m, int t, int r, bool byte)
{
    uint16_t ra = REG(r);
    switch (t) {
    case 0:
        return ra;
    case 1:
        m->clk += 4;
        return RD(ra);
    case 2: {
        m->clk += 8;
        uint16_t w = fetch(m);
        return r ? (uint16_t)(w + RD(ra)) : w;
    }
    default: {
        m->clk += byte ? 6 : 8;
        uint16_t a = RD(ra);
        WR(ra, a + (byte ? 1 : 2));
        return a;
    }
    }
}

static inline uint16_t cru_base(ti_mach_t *m)
{
    return (uint16_t)((RD(REG(12)) >> 1) & 0xFFF);
}

/* a context switch: the new workspace and PC, the old ones in R13-R15 */
static void context(ti_mach_t *m, uint16_t nwp, uint16_t npc)
{
    ti_cpu_t *c = &m->cpu;
    uint16_t owp = c->wp, opc = c->pc;
    c->wp = nwp;
    WR(REG(13), owp);
    WR(REG(14), opc);
    WR(REG(15), c->st);
    c->pc = npc;
}

/* ---------------------------------------------------------------------------
 * The instructions
 * ------------------------------------------------------------------------ */

static void exec(ti_mach_t *m, uint16_t op);

/* two operands, general: SZC S C A MOV SOC and their bytes */
static void fmt1(ti_mach_t *m, uint16_t op)
{
    ti_cpu_t *c = &m->cpu;
    bool byte = (op & 0x1000) != 0;
    int kind = op >> 13;                                /* 2 SZC 3 S 4 C 5 A 6 MOV 7 SOC */
    uint16_t sa = ea(m, (op >> 4) & 3, op & 15, byte);
    uint16_t sw = RD(sa);
    uint16_t s = byte ? (uint16_t)(byte_of(sw, sa) << 8) : sw;
    uint16_t da = ea(m, (op >> 10) & 3, (op >> 6) & 15, byte);
    m->clk += 14;
    if (kind == 4) {                                    /* C, CB: no write */
        uint16_t dw = RD(da);
        uint16_t d = byte ? (uint16_t)(byte_of(dw, da) << 8) : dw;
        st_cmp(c, s, d);
        if (byte) {
            c->st &= (uint16_t)~ST_OP;
            if (s_parity[s >> 8]) c->st |= ST_OP;
        }
        return;
    }
    uint16_t dw = RD(da);                               /* read before write, MOV too */
    uint16_t d = byte ? (uint16_t)(byte_of(dw, da) << 8) : dw;
    uint16_t r;
    switch (kind) {
    case 2: r = d & (uint16_t)~s; st_lae(c, r); break;  /* SZC */
    case 3: r = sub(c, d, s); break;                    /* S   */
    case 5: r = add(c, d, s); break;                    /* A   */
    case 6: r = s; st_lae(c, r); break;                 /* MOV */
    default: r = d | s; st_lae(c, r); break;            /* SOC */
    }
    if (byte) {
        c->st &= (uint16_t)~ST_OP;
        if (s_parity[r >> 8]) c->st |= ST_OP;
        WR(da, byte_into(dw, da, (uint8_t)(r >> 8)));
    } else {
        WR(da, r);
    }
}

/* jumps, and the CRU's single bits */
static void fmt2(ti_mach_t *m, uint16_t op)
{
    ti_cpu_t *c = &m->cpu;
    int8_t disp = (int8_t)(op & 0xFF);
    uint16_t st = c->st;
    bool go;
    switch ((op >> 8) & 0xFF) {
    case 0x10: go = true; break;                                                /* JMP */
    case 0x11: go = !(st & ST_AGT) && !(st & ST_EQ); break;                     /* JLT */
    case 0x12: go = !(st & ST_LGT) || (st & ST_EQ); break;                      /* JLE */
    case 0x13: go = (st & ST_EQ) != 0; break;                                   /* JEQ */
    case 0x14: go = (st & (ST_LGT | ST_EQ)) != 0; break;                        /* JHE */
    case 0x15: go = (st & ST_AGT) != 0; break;                                  /* JGT */
    case 0x16: go = !(st & ST_EQ); break;                                       /* JNE */
    case 0x17: go = !(st & ST_C); break;                                        /* JNC */
    case 0x18: go = (st & ST_C) != 0; break;                                    /* JOC */
    case 0x19: go = !(st & ST_OV); break;                                       /* JNO */
    case 0x1A: go = !(st & ST_LGT) && !(st & ST_EQ); break;                     /* JL  */
    case 0x1B: go = (st & ST_LGT) && !(st & ST_EQ); break;                      /* JH  */
    case 0x1C: go = (st & ST_OP) != 0; break;                                   /* JOP */
    case 0x1D:                                                                  /* SBO */
        m->clk += 12;
        ti_cru_write(m, (uint16_t)((cru_base(m) + disp) & 0xFFF), 1);
        return;
    case 0x1E:                                                                  /* SBZ */
        m->clk += 12;
        ti_cru_write(m, (uint16_t)((cru_base(m) + disp) & 0xFFF), 0);
        return;
    default:                                                                    /* TB  */
        m->clk += 12;
        c->st &= (uint16_t)~ST_EQ;
        if (ti_cru_read(m, (uint16_t)((cru_base(m) + disp) & 0xFFF))) c->st |= ST_EQ;
        return;
    }
    if (go) {
        c->pc = (uint16_t)(c->pc + disp * 2);
        m->clk += 10;
    } else {
        m->clk += 8;
    }
}

/* COC CZC XOR XOP LDCR STCR MPY DIV */
static void fmt3(ti_mach_t *m, uint16_t op)
{
    ti_cpu_t *c = &m->cpu;
    int d = (op >> 6) & 15;
    int kind = (op >> 10) & 7;                          /* 0 COC 1 CZC 2 XOR 3 XOP 4 LDCR 5 STCR 6 MPY 7 DIV */
    if (kind == 4 || kind == 5) {
        int n = d ? d : 16;
        bool byte = n <= 8;
        uint16_t sa = ea(m, (op >> 4) & 3, op & 15, byte);
        uint16_t base = cru_base(m);
        if (kind == 4) {
            uint16_t w = RD(sa);
            uint16_t v = byte ? byte_of(w, sa) : w;
            for (int i = 0; i < n; i++) ti_cru_write(m, (uint16_t)((base + i) & 0xFFF), (v >> i) & 1);
            if (byte) st_lae8(c, (uint8_t)v);
            else st_lae(c, v);
            m->clk += 20 + 2 * n;
        } else {
            uint16_t v = 0;
            for (int i = 0; i < n; i++)
                if (ti_cru_read(m, (uint16_t)((base + i) & 0xFFF))) v |= (uint16_t)(1u << i);
            uint16_t w = RD(sa);
            if (byte) {
                WR(sa, byte_into(w, sa, (uint8_t)v));
                st_lae8(c, (uint8_t)v);
            } else {
                WR(sa, v);
                st_lae(c, v);
            }
            m->clk += n == 16 ? 60 : n < 8 ? 42 : n == 8 ? 44 : 58;
        }
        return;
    }
    uint16_t sa = ea(m, (op >> 4) & 3, op & 15, false);
    if (kind == 3) {                                    /* XOP */
        uint16_t v = (uint16_t)(0x40 + d * 4);
        uint16_t nwp = RD(v), npc = RD(v + 2);
        context(m, nwp, npc);
        WR(REG(11), sa);
        c->st |= ST_X;
        c->no_int = 1;
        m->clk += 36;
        return;
    }
    uint16_t s = RD(sa);
    uint16_t ra = REG(d);
    switch (kind) {
    case 0: {                                           /* COC */
        uint16_t w = RD(ra);
        c->st &= (uint16_t)~ST_EQ;
        if ((s & w) == s) c->st |= ST_EQ;
        m->clk += 14;
        break;
    }
    case 1: {                                           /* CZC */
        uint16_t w = RD(ra);
        c->st &= (uint16_t)~ST_EQ;
        if (!(s & w)) c->st |= ST_EQ;
        m->clk += 14;
        break;
    }
    case 2: {                                           /* XOR */
        uint16_t w = (uint16_t)(RD(ra) ^ s);
        WR(ra, w);
        st_lae(c, w);
        m->clk += 14;
        break;
    }
    case 6: {                                           /* MPY */
        uint32_t p = (uint32_t)RD(ra) * s;
        WR(ra, p >> 16);
        WR(ra + 2, p);
        m->clk += 52;
        break;
    }
    default: {                                          /* DIV */
        uint16_t hi = RD(ra);
        if (s <= hi) {
            c->st |= ST_OV;
            m->clk += 16;
            break;
        }
        uint32_t dd = (uint32_t)hi << 16 | RD(ra + 2);
        WR(ra, dd / s);
        WR(ra + 2, dd % s);
        c->st &= (uint16_t)~ST_OV;
        m->clk += 108;
        break;
    }
    }
}

/* SRA SRL SLA SRC */
static void fmt5(ti_mach_t *m, uint16_t op)
{
    ti_cpu_t *c = &m->cpu;
    uint16_t ra = REG(op & 15);
    int n = (op >> 4) & 15;
    m->clk += 12;
    if (!n) {
        n = RD(REG(0)) & 15;
        if (!n) n = 16;
        m->clk += 8;
    }
    m->clk += 2 * n;
    uint16_t v = RD(ra), r;
    bool carry;
    c->st &= (uint16_t)~ST_C;
    switch ((op >> 8) & 3) {
    case 0:                                             /* SRA */
        carry = (((int32_t)(int16_t)v >> (n - 1)) & 1) != 0;
        r = (uint16_t)((int32_t)(int16_t)v >> n);
        break;
    case 1:                                             /* SRL */
        carry = ((v >> (n - 1)) & 1) != 0;
        r = (uint16_t)((uint32_t)v >> n);
        break;
    case 2: {                                           /* SLA */
        carry = (((uint32_t)v << (n - 1)) & 0x8000) != 0;
        r = (uint16_t)((uint32_t)v << n);
        /* the sign changed at some step: the top n+1 bits were not all equal */
        uint16_t mask = n >= 15 ? 0xFFFF : (uint16_t)(0xFFFF << (15 - n));
        uint16_t t = v & mask;
        c->st &= (uint16_t)~ST_OV;
        if (t != 0 && t != mask) c->st |= ST_OV;
        break;
    }
    default:                                            /* SRC */
        r = (uint16_t)((v >> (n & 15)) | (v << ((16 - n) & 15)));
        if (n == 16) r = v;
        carry = (r & 0x8000) != 0;
        break;
    }
    if (carry) c->st |= ST_C;
    st_lae(c, r);
    WR(ra, r);
}

/* one operand: BLWP B X CLR NEG INV INC INCT DEC DECT BL SWPB SETO ABS */
static void fmt6(ti_mach_t *m, uint16_t op)
{
    ti_cpu_t *c = &m->cpu;
    int kind = (op >> 6) & 15;
    uint16_t a = ea(m, (op >> 4) & 3, op & 15, false);
    switch (kind) {
    case 0: {                                           /* BLWP */
        uint16_t nwp = RD(a), npc = RD(a + 2);
        context(m, nwp, npc);
        c->no_int = 1;
        m->clk += 26;
        return;
    }
    case 1: c->pc = a; m->clk += 8; return;             /* B */
    case 2: {                                           /* X */
        uint16_t ins = RD(a);
        m->clk += 8;
        exec(m, ins);
        return;
    }
    case 10:                                            /* BL */
        WR(REG(11), c->pc);
        c->pc = a;
        m->clk += 12;
        return;
    default: break;
    }
    uint16_t v = RD(a), r;
    m->clk += 10;
    switch (kind) {
    case 3: r = 0; break;                                                   /* CLR  */
    case 4:                                                                 /* NEG  */
        r = (uint16_t)-v;
        c->st &= (uint16_t)~(ST_C | ST_OV);
        if (!v) c->st |= ST_C;
        if (v == 0x8000) c->st |= ST_OV;
        st_lae(c, r);
        m->clk += 2;
        break;
    case 5: r = (uint16_t)~v; st_lae(c, r); break;                          /* INV  */
    case 6: r = add(c, v, 1); break;                                        /* INC  */
    case 7: r = add(c, v, 2); break;                                        /* INCT */
    case 8: r = sub(c, v, 1); break;                                        /* DEC  */
    case 9: r = sub(c, v, 2); break;                                        /* DECT */
    case 11: r = (uint16_t)(v << 8 | v >> 8); break;                        /* SWPB */
    case 12: r = 0xFFFF; break;                                             /* SETO */
    case 13:                                                                /* ABS  */
        st_lae(c, v);
        c->st &= (uint16_t)~(ST_C | ST_OV);
        if (v == 0x8000) c->st |= ST_OV;
        r = (v & 0x8000) ? (uint16_t)-v : v;
        m->clk += (v & 0x8000) ? 4 : 2;
        break;
    default: return;                                                        /* not an instruction */
    }
    WR(a, r);
}

/* immediates and controls: LI AI ANDI ORI CI STWP STST LWPI LIMI IDLE RSET RTWP CKON CKOF LREX */
static void fmt8(ti_mach_t *m, uint16_t op)
{
    ti_cpu_t *c = &m->cpu;
    uint16_t ra = REG(op & 15);
    switch (op & 0xFFE0) {
    case 0x0200: { uint16_t v = fetch(m); WR(ra, v); st_lae(c, v); m->clk += 12; break; }          /* LI   */
    case 0x0220: { uint16_t i = fetch(m); WR(ra, add(c, RD(ra), i)); m->clk += 14; break; }         /* AI   */
    case 0x0240: { uint16_t i = fetch(m); uint16_t v = RD(ra) & i; WR(ra, v); st_lae(c, v); m->clk += 14; break; }
    case 0x0260: { uint16_t i = fetch(m); uint16_t v = RD(ra) | i; WR(ra, v); st_lae(c, v); m->clk += 14; break; }
    case 0x0280: { uint16_t i = fetch(m); st_cmp(c, RD(ra), i); m->clk += 14; break; }              /* CI   */
    case 0x02A0: WR(ra, c->wp); m->clk += 8; break;                                                  /* STWP */
    case 0x02C0: WR(ra, c->st); m->clk += 8; break;                                                  /* STST */
    case 0x02E0: c->wp = fetch(m); m->clk += 10; break;                                              /* LWPI */
    case 0x0300:                                                                                     /* LIMI */
        c->st = (uint16_t)((c->st & 0xFFF0) | (fetch(m) & 15));
        m->clk += 16;
        break;
    case 0x0340: c->idle = 1; m->clk += 12; break;                                                   /* IDLE */
    case 0x0360: c->st &= 0xFFF0; m->clk += 12; break;                                               /* RSET */
    case 0x0380: {                                                                                   /* RTWP */
        uint16_t st = RD(REG(15)), pc = RD(REG(14)), wp = RD(REG(13));
        c->st = st;
        c->pc = pc;
        c->wp = wp;
        m->clk += 14;
        break;
    }
    default: m->clk += 12; break;                                                                    /* CKON CKOF LREX */
    }
}

static void exec(ti_mach_t *m, uint16_t op)
{
    if (op >= 0x4000) fmt1(m, op);
    else if (op >= 0x2000) fmt3(m, op);
    else if (op >= 0x1000) fmt2(m, op);
    else if (op >= 0x0C00) m->clk += 6;                 /* not an instruction */
    else if (op >= 0x0800) fmt5(m, op);
    else if (op >= 0x0400) {
        if (op < 0x0780) fmt6(m, op);
        else m->clk += 6;
    } else if (op >= 0x0200) fmt8(m, op);
    else m->clk += 6;
}

/* ---------------------------------------------------------------------------
 * Running
 * ------------------------------------------------------------------------ */

void ti_cpu_reset(ti_mach_t *m)
{
    if (!s_parity_ready) parity_init();
    ti_cpu_t *c = &m->cpu;
    memset(c, 0, sizeof *c);
    uint16_t wp = ti_rd16(m, 0x0000), pc = ti_rd16(m, 0x0002);
    c->wp = wp;
    c->pc = pc;
    c->st = 0;
    c->no_int = 1;
}

/* the 9901's request, taken at level 1 when the mask lets it in */
static inline bool take_int(ti_mach_t *m)
{
    ti_cpu_t *c = &m->cpu;
    if (!m->intreq || (c->st & 15) < 1) return false;
    uint16_t nwp = ti_rd16(m, 0x0004), npc = ti_rd16(m, 0x0006);
    context(m, nwp, npc);
    c->st &= 0xFFF0;                                    /* level 1 - 1 */
    c->idle = 0;
    c->no_int = 1;
    m->clk += 22;
    return true;
}

void ti_cpu_run(ti_mach_t *m, int32_t until)
{
    ti_cpu_t *c = &m->cpu;
    while (m->clk < until) {
        if (c->idle) {
            if (!take_int(m)) {
                m->clk = until;
                return;
            }
            continue;
        }
        uint16_t op = fetch(m);
#ifdef TI_TRACE                                         /* tools/tihost.c's traces, when asked */
        TI_TRACE(m, op);
#endif
        exec(m, op);
        if (c->no_int) c->no_int = 0;
        else if (m->intreq) take_int(m);
    }
}
