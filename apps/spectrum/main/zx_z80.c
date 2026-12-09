/*
 * P4OS - ZX Spectrum: the Z80.
 *
 * Written for this app, an instruction at a time: every documented and
 * undocumented instruction, the undocumented flags (bits 5 and 3, after
 * SCF and CCF too, by the Q latch), MEMPTR (which BIT n,(HL) shows), the
 * block instructions' flags while they repeat, the R register, the three
 * interrupt modes and HALT. Checked on the Mac against Patrik Rak's
 * z80test suite (tools/zxhost.c), which compares every instruction with a
 * real Spectrum's Zilog Z80.
 *
 * Timing is the Spectrum's: each instruction's T-states are spent access
 * by access, in the order the real CPU puts its addresses on the bus, and
 * each access to a contended address (or, on the 48K and 128K, each idle
 * cycle with such an address on the bus, and the ports) waits the ULA's
 * delay at that T-state (m->ctab). The patterns are those the Spectrum
 * documentation of the emulation community measured ("pc:4, hl:3, hl:1"):
 * they are written beside each group below.
 *
 * The machine's memory and ports are reached through the inline helpers
 * at the top, so the compiler sees the whole of an instruction at once.
 */
#pragma GCC optimize("O2")

#include "zx_mach.h"

#include <string.h>

/* the flags */
#define FC 0x01
#define FN 0x02
#define FP 0x04
#define FX 0x08
#define FH 0x10
#define FY 0x20
#define FZ 0x40
#define FS 0x80

static uint8_t SZ53[256], SZ53P[256], PAR[256];
static bool tables_ready;

static void tables(void)
{
    for (int i = 0; i < 256; i++) {
        uint8_t p = 1;
        for (int b = 0; b < 8; b++) p ^= (uint8_t)((i >> b) & 1);
        PAR[i] = p ? FP : 0;
        SZ53[i] = (uint8_t)((i & (FS | FY | FX)) | (i == 0 ? FZ : 0));
        SZ53P[i] = SZ53[i] | PAR[i];
    }
    tables_ready = true;
}

/* registers */
#define A   (c->af.b.h)
#define F   (c->af.b.l)
#define B   (c->bc.b.h)
#define C   (c->bc.b.l)
#define D   (c->de.b.h)
#define E   (c->de.b.l)
#define H   (c->hl.b.h)
#define L   (c->hl.b.l)
#define AF  (c->af.w)
#define BC  (c->bc.w)
#define DE  (c->de.w)
#define HL  (c->hl.w)
#define SP  (c->sp.w)
#define PC  (c->pc.w)
#define WZ  (c->wz.w)
#define IR  ((uint16_t)(c->i << 8 | ((c->r & 0x7F) | c->r7)))

/* writing the flags also latches them in Q, for SCF and CCF */
#define FL(x) do { F = (uint8_t)(x); c->q = F; } while (0)

/* ---------------------------------------------------------------------------
 * The bus
 * ------------------------------------------------------------------------ */

static inline void cont(zx_mach_t *m, uint16_t a)
{
    if (m->cont[a >> 14]) m->t += m->ctab[m->t];
}

/* the opcode fetch: 4 T-states, R counts */
static inline uint8_t fetch(zx_mach_t *m, zx_cpu_t *c)
{
    uint16_t a = PC;
    cont(m, a);
    m->t += 4;
    c->r++;
    PC = (uint16_t)(a + 1);
    return m->rd[a >> 14][a & 0x3FFF];
}

static inline uint8_t rd(zx_mach_t *m, uint16_t a)
{
    cont(m, a);
    m->t += 3;
    return m->rd[a >> 14][a & 0x3FFF];
}

static inline void wr(zx_mach_t *m, uint16_t a, uint8_t v)
{
    cont(m, a);
    m->t += 3;
    unsigned s = a >> 14;
    if (m->scr[s] && (a & 0x3FFF) < 0x1B00) zx_vid_catchup(m, m->t - 2);
    m->wr[s][a & 0x3FFF] = v;
}

/* the byte after the opcode */
static inline uint8_t imm(zx_mach_t *m, zx_cpu_t *c)
{
    uint8_t v = rd(m, PC);
    PC++;
    return v;
}

static inline uint16_t imm16(zx_mach_t *m, zx_cpu_t *c)
{
    uint8_t lo = rd(m, PC);
    uint8_t hi = rd(m, (uint16_t)(PC + 1));
    PC += 2;
    return (uint16_t)(lo | hi << 8);
}

/* n idle cycles with address 'a' on the bus: contended on the 48K and 128K */
static inline void idle(zx_mach_t *m, uint16_t a, int n)
{
    if (m->io_cont && m->cont[a >> 14]) {
        while (n--) m->t += m->ctab[m->t] + 1u;
    } else {
        m->t += (uint32_t)n;
    }
}

static inline void push(zx_mach_t *m, zx_cpu_t *c, uint16_t v)
{
    SP--;
    wr(m, SP, (uint8_t)(v >> 8));
    SP--;
    wr(m, SP, (uint8_t)v);
}

static inline uint16_t pop(zx_mach_t *m, zx_cpu_t *c)
{
    uint8_t lo = rd(m, SP);
    SP++;
    uint8_t hi = rd(m, SP);
    SP++;
    return (uint16_t)(lo | hi << 8);
}

/* the ports: 4 T-states, contended on the 48K and 128K by the pattern of
 * the port's high byte (a contended "address") and its low bit (the ULA) */
static void io_wait(zx_mach_t *m, uint16_t port)
{
    if (!m->io_cont) {
        m->t += 4;
        return;
    }
    bool hc = m->cont[port >> 14] != 0, ula = !(port & 1);
    if (hc) {
        if (ula) {
            m->t += m->ctab[m->t] + 1u;
            m->t += m->ctab[m->t] + 3u;
        } else {
            for (int i = 0; i < 4; i++) m->t += m->ctab[m->t] + 1u;
        }
    } else if (ula) {
        m->t += 1;
        m->t += m->ctab[m->t] + 3u;
    } else {
        m->t += 4;
    }
}

static inline uint8_t in(zx_mach_t *m, uint16_t port)
{
    io_wait(m, port);
    return zx_port_in(m, port);
}

static inline void out(zx_mach_t *m, uint16_t port, uint8_t v)
{
    io_wait(m, port);
    zx_port_out(m, port, v);
}

/* ---------------------------------------------------------------------------
 * Arithmetic
 * ------------------------------------------------------------------------ */

static inline void add8(zx_cpu_t *c, uint8_t v, unsigned cy)
{
    unsigned a = A, r = a + v + cy;
    uint8_t res = (uint8_t)r;
    FL(SZ53[res] | ((a ^ v ^ res) & FH) | ((r >> 8) & FC) | (((a ^ v ^ 0x80) & (a ^ res) & 0x80) >> 5));
    A = res;
}

static inline uint8_t sub8f(zx_cpu_t *c, uint8_t v, unsigned cy)
{
    unsigned a = A, r = a - v - cy;
    uint8_t res = (uint8_t)r;
    FL(SZ53[res] | FN | ((a ^ v ^ res) & FH) | ((r >> 8) & FC) | (((a ^ v) & (a ^ res) & 0x80) >> 5));
    return res;
}

static inline void alu(zx_cpu_t *c, int op, uint8_t v)
{
    switch (op) {
    case 0: add8(c, v, 0); break;
    case 1: add8(c, v, F & FC); break;
    case 2: A = sub8f(c, v, 0); break;
    case 3: A = sub8f(c, v, F & FC); break;
    case 4: A &= v; FL(SZ53P[A] | FH); break;
    case 5: A ^= v; FL(SZ53P[A]); break;
    case 6: A |= v; FL(SZ53P[A]); break;
    default:
        sub8f(c, v, 0);
        FL((F & ~(FX | FY)) | (v & (FX | FY)));       /* CP: bits 5, 3 of the operand */
        break;
    }
}

static inline uint8_t inc8(zx_cpu_t *c, uint8_t v)
{
    uint8_t r = (uint8_t)(v + 1);
    FL((F & FC) | SZ53[r] | ((v & 0x0F) == 0x0F ? FH : 0) | (v == 0x7F ? FP : 0));
    return r;
}

static inline uint8_t dec8(zx_cpu_t *c, uint8_t v)
{
    uint8_t r = (uint8_t)(v - 1);
    FL((F & FC) | FN | SZ53[r] | ((v & 0x0F) == 0 ? FH : 0) | (v == 0x80 ? FP : 0));
    return r;
}

static inline uint16_t add16(zx_cpu_t *c, uint16_t a, uint16_t v)
{
    uint32_t r = (uint32_t)a + v;
    WZ = (uint16_t)(a + 1);
    FL((F & (FS | FZ | FP)) | ((r >> 16) & FC) | ((r >> 8) & (FX | FY)) | (((a ^ v ^ r) >> 8) & FH));
    return (uint16_t)r;
}

static inline void adc16(zx_cpu_t *c, uint16_t v)
{
    uint32_t a = HL, r = a + v + (F & FC);
    uint16_t res = (uint16_t)r;
    WZ = (uint16_t)(a + 1);
    FL(((r >> 16) & FC) | ((res >> 8) & (FS | FX | FY)) | (res ? 0 : FZ) | (((a ^ v ^ r) >> 8) & FH) |
       ((((a ^ v ^ 0x8000) & (a ^ r)) & 0x8000) ? FP : 0));
    HL = res;
}

static inline void sbc16(zx_cpu_t *c, uint16_t v)
{
    uint32_t a = HL, r = a - v - (F & FC);
    uint16_t res = (uint16_t)r;
    WZ = (uint16_t)(a + 1);
    FL(FN | ((r >> 16) & FC) | ((res >> 8) & (FS | FX | FY)) | (res ? 0 : FZ) | (((a ^ v ^ r) >> 8) & FH) |
       ((((a ^ v) & (a ^ r)) & 0x8000) ? FP : 0));
    HL = res;
}

/* the CB group's rotations and shifts */
static inline uint8_t rot(zx_cpu_t *c, int op, uint8_t v)
{
    uint8_t r, cy;
    switch (op) {
    case 0: r = (uint8_t)(v << 1 | v >> 7); cy = v >> 7; break;               /* RLC */
    case 1: r = (uint8_t)(v >> 1 | v << 7); cy = v & 1; break;                /* RRC */
    case 2: r = (uint8_t)(v << 1 | (F & FC)); cy = v >> 7; break;             /* RL  */
    case 3: r = (uint8_t)(v >> 1 | (F & FC) << 7); cy = v & 1; break;        /* RR  */
    case 4: r = (uint8_t)(v << 1); cy = v >> 7; break;                        /* SLA */
    case 5: r = (uint8_t)(v >> 1 | (v & 0x80)); cy = v & 1; break;            /* SRA */
    case 6: r = (uint8_t)(v << 1 | 1); cy = v >> 7; break;                    /* SLL */
    default: r = v >> 1; cy = v & 1; break;                                   /* SRL */
    }
    FL(SZ53P[r] | cy);
    return r;
}

/* BIT n: bits 5 and 3 from 'xy' (the register, or MEMPTR's high byte) */
static inline void bit(zx_cpu_t *c, int n, uint8_t v, uint8_t xy)
{
    uint8_t f = (uint8_t)((F & FC) | FH | (xy & (FX | FY)));
    if (!(v & (1u << n))) f |= FZ | FP;
    else if (n == 7) f |= FS;
    FL(f);
}

static void daa(zx_cpu_t *c)
{
    uint8_t a = A, diff = 0, cy = F & FC, h;
    if ((F & FH) || (a & 0x0F) > 9) diff |= 0x06;
    if (cy || a > 0x99) {
        diff |= 0x60;
        cy = FC;
    }
    if (F & FN) {
        h = (F & FH) && (a & 0x0F) < 6 ? FH : 0;
        A = (uint8_t)(a - diff);
    } else {
        h = (a & 0x0F) > 9 ? FH : 0;
        A = (uint8_t)(a + diff);
    }
    FL(SZ53P[A] | (F & FN) | cy | h);
}

/* ---------------------------------------------------------------------------
 * Registers by their code in the opcode: 0 B, 1 C, 2 D, 3 E, 4 H, 5 L,
 * 7 A (6 is memory, handled by the caller). 'xy' stands for HL, or for IX
 * or IY under a prefix (then H and L are its halves).
 * ------------------------------------------------------------------------ */

static inline uint8_t *reg(zx_cpu_t *c, zx_pair_t *xy, int r)
{
    switch (r) {
    case 0: return &B;
    case 1: return &C;
    case 2: return &D;
    case 3: return &E;
    case 4: return &xy->b.h;
    case 5: return &xy->b.l;
    default: return &A;
    }
}

/* the pairs of LD rr,nn / INC rr / ADD HL,rr / PUSH (SP or AF at 3) */
static inline uint16_t *pair_sp(zx_cpu_t *c, zx_pair_t *xy, int p)
{
    switch (p) {
    case 0: return &BC;
    case 1: return &DE;
    case 2: return &xy->w;
    default: return &SP;
    }
}

static inline bool cond(zx_cpu_t *c, int cc)
{
    switch (cc) {
    case 0: return !(F & FZ);
    case 1: return (F & FZ) != 0;
    case 2: return !(F & FC);
    case 3: return (F & FC) != 0;
    case 4: return !(F & FP);
    case 5: return (F & FP) != 0;
    case 6: return !(F & FS);
    default: return (F & FS) != 0;
    }
}

/* ---------------------------------------------------------------------------
 * CB: rotations, BIT, RES, SET.   r: pc:4, pc+1:4    (HL): + hl:3, hl:1, [hl:3]
 * ------------------------------------------------------------------------ */

static void exec_cb(zx_mach_t *m, zx_cpu_t *c)
{
    uint8_t op = fetch(m, c);
    int x = op >> 6, y = (op >> 3) & 7, z = op & 7;
    if (z == 6) {
        uint16_t a = HL;
        uint8_t v = rd(m, a);
        idle(m, a, 1);
        switch (x) {
        case 0: wr(m, a, rot(c, y, v)); break;
        case 1: bit(c, y, v, c->wz.b.h); break;
        case 2: wr(m, a, (uint8_t)(v & ~(1u << y))); break;
        default: wr(m, a, (uint8_t)(v | (1u << y))); break;
        }
        return;
    }
    uint8_t *r = reg(c, &c->hl, z);
    switch (x) {
    case 0: *r = rot(c, y, *r); break;
    case 1: bit(c, y, *r, *r); break;
    case 2: *r &= (uint8_t)~(1u << y); break;
    default: *r |= (uint8_t)(1u << y); break;
    }
}

/* DD CB d op / FD CB d op: pc:4, pc+1:4, pc+2:3, pc+3:3, pc+3:1 x2,
 * ii+d:3, ii+d:1, [ii+d:3]. The result also goes to a register when the
 * opcode names one (undocumented), but not for BIT. */
static void exec_xycb(zx_mach_t *m, zx_cpu_t *c, zx_pair_t *xy)
{
    int8_t d = (int8_t)rd(m, PC);
    uint16_t a = (uint16_t)(xy->w + d);
    WZ = a;
    uint8_t op = rd(m, (uint16_t)(PC + 1));
    idle(m, (uint16_t)(PC + 1), 2);
    PC += 2;
    int x = op >> 6, y = (op >> 3) & 7, z = op & 7;
    uint8_t v = rd(m, a);
    idle(m, a, 1);
    uint8_t r;
    switch (x) {
    case 0: r = rot(c, y, v); break;
    case 1: bit(c, y, v, c->wz.b.h); return;
    case 2: r = (uint8_t)(v & ~(1u << y)); break;
    default: r = (uint8_t)(v | (1u << y)); break;
    }
    wr(m, a, r);
    if (z != 6) *reg(c, &c->hl, z) = r;
}

/* ---------------------------------------------------------------------------
 * ED: the extended set
 * ------------------------------------------------------------------------ */

/* the block instructions' bits 5 and 3 while they repeat come from PC */
static inline void block_xy(zx_cpu_t *c)
{
    F = (uint8_t)((F & ~(FX | FY)) | (c->pc.b.h & (FX | FY)));
    c->q = F;
}

/* INI/IND/OUTI/OUTD and their repeats: the flags from the byte moved and k */
static void io_block_flags(zx_cpu_t *c, uint8_t v, unsigned k, bool repeat)
{
    uint8_t f = (uint8_t)(SZ53[B] & ~FP);
    if (v & 0x80) f |= FN;
    if (k > 255) f |= FH | FC;
    uint8_t p = (uint8_t)((k & 7) ^ B);
    if (repeat && B != 0) {
        /* while it repeats: bits 5 and 3 from PC, and P and H as the
         * next pass's B leaves them (David Banks's findings) */
        f = (uint8_t)((f & ~(FX | FY)) | (c->pc.b.h & (FX | FY)));
        if (f & FC) {
            if (v & 0x80) {
                p ^= (uint8_t)((B - 1) & 7);
                f = (uint8_t)((f & ~FH) | ((B & 0x0F) == 0x00 ? FH : 0));
            } else {
                p ^= (uint8_t)((B + 1) & 7);
                f = (uint8_t)((f & ~FH) | ((B & 0x0F) == 0x0F ? FH : 0));
            }
        } else {
            p ^= (uint8_t)(B & 7);
        }
    }
    FL(f | PAR[p]);
}

static void exec_ed(zx_mach_t *m, zx_cpu_t *c)
{
    uint8_t op = fetch(m, c);
    int y = (op >> 3) & 7, z = op & 7, p = y >> 1;
    if (op >= 0x40 && op < 0x80) {
        switch (z) {
        case 0: {                                       /* IN r,(C): pc:4, pc+1:4, IO */
            uint8_t v = in(m, BC);
            WZ = (uint16_t)(BC + 1);
            FL((F & FC) | SZ53P[v]);
            if (y != 6) *reg(c, &c->hl, y) = v;
            return;
        }
        case 1: {                                       /* OUT (C),r */
            uint8_t v = y == 6 ? 0 : *reg(c, &c->hl, y);
            out(m, BC, v);
            WZ = (uint16_t)(BC + 1);
            return;
        }
        case 2: {                                       /* SBC/ADC HL,rr: + IR:1 x7 */
            idle(m, IR, 7);
            uint16_t v = *pair_sp(c, &c->hl, p);
            if (y & 1) adc16(c, v);
            else sbc16(c, v);
            return;
        }
        case 3: {                                       /* LD (nn),rr / LD rr,(nn) */
            uint16_t a = imm16(m, c);
            uint16_t *rr = pair_sp(c, &c->hl, p);
            if (y & 1) {
                uint8_t lo = rd(m, a);
                uint8_t hi = rd(m, (uint16_t)(a + 1));
                *rr = (uint16_t)(lo | hi << 8);
            } else {
                wr(m, a, (uint8_t)*rr);
                wr(m, (uint16_t)(a + 1), (uint8_t)(*rr >> 8));
            }
            WZ = (uint16_t)(a + 1);
            return;
        }
        case 4: {                                       /* NEG */
            uint8_t v = A;
            A = 0;
            A = sub8f(c, v, 0);
            return;
        }
        case 5:                                         /* RETN, RETI: sp:3, sp+1:3 */
            c->iff1 = c->iff2;
            PC = pop(m, c);
            WZ = PC;
            return;
        case 6: {                                       /* IM 0/1/2 */
            static const uint8_t IM[8] = { 0, 0, 1, 2, 0, 0, 1, 2 };
            c->im = IM[y];
            return;
        }
        default:
            switch (y) {
            case 0: idle(m, IR, 1); c->i = A; return;                  /* LD I,A */
            case 1: idle(m, IR, 1); c->r = A; c->r7 = A & 0x80; return; /* LD R,A */
            case 2:                                                     /* LD A,I */
                idle(m, IR, 1);
                A = c->i;
                FL((F & FC) | SZ53[A] | (c->iff2 ? FP : 0));
                return;
            case 3:                                                     /* LD A,R */
                idle(m, IR, 1);
                A = (uint8_t)((c->r & 0x7F) | c->r7);
                FL((F & FC) | SZ53[A] | (c->iff2 ? FP : 0));
                return;
            case 4: case 5: {                           /* RRD, RLD: hl:3, hl:1 x4, hl:3 */
                uint16_t a = HL;
                uint8_t v = rd(m, a);
                idle(m, a, 4);
                uint8_t r;
                if (y == 4) {
                    r = (uint8_t)(A << 4 | v >> 4);
                    A = (uint8_t)((A & 0xF0) | (v & 0x0F));
                } else {
                    r = (uint8_t)(v << 4 | (A & 0x0F));
                    A = (uint8_t)((A & 0xF0) | v >> 4);
                }
                wr(m, a, r);
                WZ = (uint16_t)(a + 1);
                FL((F & FC) | SZ53P[A]);
                return;
            }
            default: return;                            /* ED 77, ED 7F: NOPs */
            }
        }
    }
    if (op < 0xA0 || op > 0xBB || z > 3) return;        /* the rest: NOPs of 8 T */

    bool dec = (y & 1) != 0, rep = y >= 6;
    switch (z) {
    case 0: {                                           /* LDI/LDD/LDIR/LDDR: hl:3, de:3, de:1 x2, [de:1 x5] */
        uint8_t v = rd(m, HL);
        wr(m, DE, v);
        idle(m, DE, 2);
        BC--;
        unsigned n = (unsigned)v + A;
        uint8_t f = (uint8_t)((F & (FS | FZ | FC)) | (BC ? FP : 0) | (n & FX) | ((n << 4) & FY));
        FL(f);
        if (rep && BC) {
            idle(m, DE, 5);
            PC -= 2;
            WZ = (uint16_t)(PC + 1);
            block_xy(c);
        }
        if (dec) { HL--; DE--; } else { HL++; DE++; }
        return;
    }
    case 1: {                                           /* CPI/CPD/CPIR/CPDR: hl:3, hl:1 x5, [hl:1 x5] */
        uint8_t v = rd(m, HL);
        idle(m, HL, 5);
        uint8_t r = (uint8_t)(A - v);
        uint8_t h = (uint8_t)((A ^ v ^ r) & FH);
        unsigned n = (unsigned)(uint8_t)(r - (h ? 1 : 0));
        BC--;
        FL((F & FC) | FN | (SZ53[r] & ~(FX | FY)) | h | (BC ? FP : 0) | (n & FX) | ((n << 4) & FY));
        if (dec) WZ--;
        else WZ++;
        if (rep && BC && r != 0) {
            idle(m, HL, 5);
            PC -= 2;
            WZ = (uint16_t)(PC + 1);
            block_xy(c);
        }
        if (dec) HL--;
        else HL++;
        return;
    }
    case 2: {                                           /* INI/IND/INIR/INDR: pc+1:4 IR:1, IO, hl:3, [hl:1 x5] */
        idle(m, IR, 1);
        uint8_t v = in(m, BC);
        WZ = (uint16_t)(dec ? BC - 1 : BC + 1);
        wr(m, HL, v);
        B--;
        unsigned k = (unsigned)v + (uint8_t)(dec ? C - 1 : C + 1);
        bool again = rep && B;
        if (again) {
            idle(m, HL, 5);
            PC -= 2;
            WZ = (uint16_t)(PC + 1);
        }
        io_block_flags(c, v, k, again);
        if (dec) HL--;
        else HL++;
        return;
    }
    default: {                                          /* OUTI/OUTD/OTIR/OTDR: pc+1:4 IR:1, hl:3, IO, [bc:1 x5] */
        idle(m, IR, 1);
        uint8_t v = rd(m, HL);
        B--;
        WZ = (uint16_t)(dec ? BC - 1 : BC + 1);
        out(m, BC, v);
        if (dec) HL--;
        else HL++;
        unsigned k = (unsigned)v + L;
        bool again = rep && B;
        if (again) {
            idle(m, BC, 5);
            PC -= 2;
            WZ = (uint16_t)(PC + 1);
        }
        io_block_flags(c, v, k, again);
        return;
    }
    }
}

/* ---------------------------------------------------------------------------
 * The main set, with or without a DD/FD prefix ('xy' is HL, IX or IY;
 * 'ix' true under a prefix)
 * ------------------------------------------------------------------------ */

/* (HL), or (IX+d) with its displacement: pc+2:3, pc+2:1 x5 */
static inline uint16_t addr_m(zx_mach_t *m, zx_cpu_t *c, zx_pair_t *xy, bool ix)
{
    if (!ix) return HL;
    int8_t d = (int8_t)rd(m, PC);
    idle(m, PC, 5);
    PC++;
    uint16_t a = (uint16_t)(xy->w + d);
    WZ = a;
    return a;
}

static void exec(zx_mach_t *m, zx_cpu_t *c, uint8_t op, zx_pair_t *xy, bool ix);

static void exec(zx_mach_t *m, zx_cpu_t *c, uint8_t op, zx_pair_t *xy, bool ix)
{
    int x = op >> 6, y = (op >> 3) & 7, z = op & 7, p = y >> 1;

    if (x == 1) {
        if (op == 0x76) {                               /* HALT: pc:4 again and again */
            c->halted = 1;
            PC--;
            return;
        }
        if (z == 6) {                                   /* LD r,(HL): hl:3 */
            uint16_t a = addr_m(m, c, xy, ix);
            *reg(c, &c->hl, y) = rd(m, a);
        } else if (y == 6) {                            /* LD (HL),r */
            uint16_t a = addr_m(m, c, xy, ix);
            wr(m, a, *reg(c, &c->hl, z));
        } else {
            *reg(c, xy, y) = *reg(c, xy, z);
        }
        return;
    }
    if (x == 2) {                                       /* ALU A,r / A,(HL) */
        uint8_t v;
        if (z == 6) v = rd(m, addr_m(m, c, xy, ix));
        else v = *reg(c, xy, z);
        alu(c, y, v);
        return;
    }

    switch (op) {
    case 0x00: return;                                                   /* NOP */
    case 0x08: {                                                         /* EX AF,AF' */
        uint16_t t = AF;
        AF = c->af_.w;
        c->af_.w = t;
        return;
    }
    case 0x10: {                                                         /* DJNZ: IR:1, pc+1:3, [pc+1:1 x5] */
        idle(m, IR, 1);
        int8_t d = (int8_t)rd(m, PC);
        if (--B) {
            idle(m, PC, 5);
            PC = (uint16_t)(PC + 1 + d);
            WZ = PC;
        } else {
            PC++;
        }
        return;
    }
    case 0x18: case 0x20: case 0x28: case 0x30: case 0x38: {            /* JR: pc+1:3, [pc+1:1 x5] */
        int8_t d = (int8_t)rd(m, PC);
        if (op == 0x18 || cond(c, y - 4)) {
            idle(m, PC, 5);
            PC = (uint16_t)(PC + 1 + d);
            WZ = PC;
        } else {
            PC++;
        }
        return;
    }
    case 0x01: case 0x11: case 0x21: case 0x31:                          /* LD rr,nn */
        *pair_sp(c, xy, p) = imm16(m, c);
        return;
    case 0x09: case 0x19: case 0x29: case 0x39:                          /* ADD HL,rr: IR:1 x7 */
        idle(m, IR, 7);
        xy->w = add16(c, xy->w, *pair_sp(c, xy, p));
        return;
    case 0x02: wr(m, BC, A); c->wz.b.l = (uint8_t)(BC + 1); c->wz.b.h = A; return;
    case 0x12: wr(m, DE, A); c->wz.b.l = (uint8_t)(DE + 1); c->wz.b.h = A; return;
    case 0x0A: A = rd(m, BC); WZ = (uint16_t)(BC + 1); return;
    case 0x1A: A = rd(m, DE); WZ = (uint16_t)(DE + 1); return;
    case 0x22: {                                                         /* LD (nn),HL */
        uint16_t a = imm16(m, c);
        wr(m, a, xy->b.l);
        wr(m, (uint16_t)(a + 1), xy->b.h);
        WZ = (uint16_t)(a + 1);
        return;
    }
    case 0x2A: {                                                         /* LD HL,(nn) */
        uint16_t a = imm16(m, c);
        xy->b.l = rd(m, a);
        xy->b.h = rd(m, (uint16_t)(a + 1));
        WZ = (uint16_t)(a + 1);
        return;
    }
    case 0x32: {                                                         /* LD (nn),A */
        uint16_t a = imm16(m, c);
        wr(m, a, A);
        c->wz.b.l = (uint8_t)(a + 1);
        c->wz.b.h = A;
        return;
    }
    case 0x3A: {                                                         /* LD A,(nn) */
        uint16_t a = imm16(m, c);
        A = rd(m, a);
        WZ = (uint16_t)(a + 1);
        return;
    }
    case 0x03: case 0x13: case 0x23: case 0x33:                          /* INC rr: IR:1 x2 */
        idle(m, IR, 2);
        (*pair_sp(c, xy, p))++;
        return;
    case 0x0B: case 0x1B: case 0x2B: case 0x3B:                          /* DEC rr */
        idle(m, IR, 2);
        (*pair_sp(c, xy, p))--;
        return;
    case 0x34: case 0x35: {                                              /* INC/DEC (HL): hl:3, hl:1, hl:3 */
        uint16_t a = addr_m(m, c, xy, ix);
        uint8_t v = rd(m, a);
        idle(m, a, 1);
        wr(m, a, op == 0x34 ? inc8(c, v) : dec8(c, v));
        return;
    }
    case 0x36: {                                                         /* LD (HL),n */
        uint16_t a;
        if (ix) {                                       /* pc+2:3, pc+3:3, pc+3:1 x2, ii+d:3 */
            int8_t d = (int8_t)rd(m, PC);
            uint8_t n = rd(m, (uint16_t)(PC + 1));
            idle(m, (uint16_t)(PC + 1), 2);
            PC += 2;
            a = (uint16_t)(xy->w + d);
            WZ = a;
            wr(m, a, n);
        } else {
            uint8_t n = imm(m, c);
            wr(m, HL, n);
        }
        return;
    }
    case 0x07:                                                           /* RLCA */
        A = (uint8_t)(A << 1 | A >> 7);
        FL((F & (FS | FZ | FP)) | (A & (FX | FY | FC)));
        return;
    case 0x0F:                                                           /* RRCA */
        FL((F & (FS | FZ | FP)) | (A & FC));
        A = (uint8_t)(A >> 1 | A << 7);
        FL(F | (A & (FX | FY)));
        return;
    case 0x17: {                                                         /* RLA */
        uint8_t r = (uint8_t)(A << 1 | (F & FC));
        FL((F & (FS | FZ | FP)) | (A >> 7) | (r & (FX | FY)));
        A = r;
        return;
    }
    case 0x1F: {                                                         /* RRA */
        uint8_t r = (uint8_t)(A >> 1 | (F & FC) << 7);
        FL((F & (FS | FZ | FP)) | (A & FC) | (r & (FX | FY)));
        A = r;
        return;
    }
    case 0x27: daa(c); return;
    case 0x2F:                                                           /* CPL */
        A = (uint8_t)~A;
        FL((F & (FS | FZ | FP | FC)) | FH | FN | (A & (FX | FY)));
        return;
    case 0x37:                                                           /* SCF */
        FL((F & (FS | FZ | FP)) | FC | (((c->q_prev ^ F) | A) & (FX | FY)));
        return;
    case 0x3F:                                                           /* CCF */
        FL(((F & (FS | FZ | FP | FC)) | ((F & FC) << 4) | (((c->q_prev ^ F) | A) & (FX | FY))) ^ FC);
        return;

    /* ---- x == 0: INC r, DEC r, LD r,n ---- */
    case 0x04: case 0x0C: case 0x14: case 0x1C: case 0x24: case 0x2C: case 0x3C: {
        uint8_t *r = reg(c, xy, y);
        *r = inc8(c, *r);
        return;
    }
    case 0x05: case 0x0D: case 0x15: case 0x1D: case 0x25: case 0x2D: case 0x3D: {
        uint8_t *r = reg(c, xy, y);
        *r = dec8(c, *r);
        return;
    }
    case 0x06: case 0x0E: case 0x16: case 0x1E: case 0x26: case 0x2E: case 0x3E:
        *reg(c, xy, y) = imm(m, c);
        return;

    /* ---- x == 3 ---- */
    case 0xC0: case 0xC8: case 0xD0: case 0xD8: case 0xE0: case 0xE8: case 0xF0: case 0xF8:
        idle(m, IR, 1);                                                  /* RET cc: IR:1, [sp:3, sp+1:3] */
        if (cond(c, y)) {
            PC = pop(m, c);
            WZ = PC;
        }
        return;
    case 0xC9: PC = pop(m, c); WZ = PC; return;                         /* RET */
    case 0xC1: case 0xD1: case 0xE1:                                     /* POP rr */
        *pair_sp(c, xy, p) = pop(m, c);
        return;
    case 0xF1: AF = pop(m, c); return;
    case 0xC5: case 0xD5: case 0xE5:                                     /* PUSH rr: IR:1, sp-1:3, sp-2:3 */
        idle(m, IR, 1);
        push(m, c, *pair_sp(c, xy, p));
        return;
    case 0xF5: idle(m, IR, 1); push(m, c, AF); return;
    case 0xC2: case 0xCA: case 0xD2: case 0xDA: case 0xE2: case 0xEA: case 0xF2: case 0xFA: {
        uint16_t a = imm16(m, c);                                        /* JP cc,nn */
        WZ = a;
        if (cond(c, y)) PC = a;
        return;
    }
    case 0xC3: WZ = imm16(m, c); PC = WZ; return;                       /* JP nn */
    case 0xE9: PC = xy->w; return;                                       /* JP (HL) */
    case 0xF9: idle(m, IR, 2); SP = xy->w; return;                      /* LD SP,HL */
    case 0xC4: case 0xCC: case 0xD4: case 0xDC: case 0xE4: case 0xEC: case 0xF4: case 0xFC:
    case 0xCD: {                                                         /* CALL: pc+2:1, sp-1:3, sp-2:3 */
        uint8_t lo = rd(m, PC);
        uint8_t hi = rd(m, (uint16_t)(PC + 1));
        uint16_t a = (uint16_t)(lo | hi << 8);
        WZ = a;
        if (op == 0xCD || cond(c, y)) {
            idle(m, (uint16_t)(PC + 1), 1);
            PC += 2;
            push(m, c, PC);
            PC = a;
        } else {
            PC += 2;
        }
        return;
    }
    case 0xC6: case 0xCE: case 0xD6: case 0xDE: case 0xE6: case 0xEE: case 0xF6: case 0xFE:
        alu(c, y, imm(m, c));                                            /* ALU A,n */
        return;
    case 0xC7: case 0xCF: case 0xD7: case 0xDF: case 0xE7: case 0xEF: case 0xF7: case 0xFF:
        idle(m, IR, 1);                                                  /* RST: IR:1, sp-1:3, sp-2:3 */
        push(m, c, PC);
        PC = (uint16_t)(y * 8);
        WZ = PC;
        return;
    case 0xD3: {                                                         /* OUT (n),A: pc+1:3, IO */
        uint8_t n = imm(m, c);
        uint16_t port = (uint16_t)(n | A << 8);
        out(m, port, A);
        c->wz.b.l = (uint8_t)(n + 1);
        c->wz.b.h = A;
        return;
    }
    case 0xDB: {                                                         /* IN A,(n) */
        uint8_t n = imm(m, c);
        uint16_t port = (uint16_t)(n | A << 8);
        WZ = (uint16_t)(port + 1);
        A = in(m, port);
        return;
    }
    case 0xE3: {                                       /* EX (SP),HL: sp:3, sp+1:3, sp+1:1, sp+1:3, sp:3, sp:1 x2 */
        uint8_t lo = rd(m, SP);
        uint8_t hi = rd(m, (uint16_t)(SP + 1));
        idle(m, (uint16_t)(SP + 1), 1);
        wr(m, (uint16_t)(SP + 1), xy->b.h);
        wr(m, SP, xy->b.l);
        idle(m, SP, 2);
        xy->w = (uint16_t)(lo | hi << 8);
        WZ = xy->w;
        return;
    }
    case 0xEB: {                                                         /* EX DE,HL (never IX) */
        uint16_t t = DE;
        DE = HL;
        HL = t;
        return;
    }
    case 0xD9: {                                                         /* EXX */
        uint16_t t;
        t = BC; BC = c->bc_.w; c->bc_.w = t;
        t = DE; DE = c->de_.w; c->de_.w = t;
        t = HL; HL = c->hl_.w; c->hl_.w = t;
        return;
    }
    case 0xF3: c->iff1 = c->iff2 = 0; return;                           /* DI */
    case 0xFB: c->iff1 = c->iff2 = 1; c->ei = 1; return;               /* EI */
    case 0xCB:
        if (ix) exec_xycb(m, c, xy);
        else exec_cb(m, c);
        return;
    case 0xED:
        exec_ed(m, c);
        return;
    case 0xDD: case 0xFD:
        /* a prefix after a prefix: the first one was a NOP of 4 T-states */
        exec(m, c, fetch(m, c), op == 0xDD ? &c->ix : &c->iy, true);
        return;
    default:
        return;
    }
}

/* ---------------------------------------------------------------------------
 * Running
 * ------------------------------------------------------------------------ */

void zx_cpu_reset(zx_cpu_t *c)
{
    if (!tables_ready) tables();
    memset(c, 0, sizeof *c);
    c->af.w = 0xFFFF;
    c->sp.w = 0xFFFF;
    c->ix.w = c->iy.w = 0xFFFF;
}

/* the interrupt: IM 0/1 as RST 38h (the bus floats to 0xFF), IM 2 through
 * the table at I*256+0xFF. 7 T-states of acknowledge, then the pushes */
static void interrupt(zx_mach_t *m, zx_cpu_t *c)
{
    if (c->halted) {
        c->halted = 0;
        PC++;
    }
    c->iff1 = c->iff2 = 0;
    c->r++;
    m->t += 7;
    push(m, c, PC);
    if (c->im == 2) {
        uint16_t v = (uint16_t)(c->i << 8 | 0xFF);
        uint8_t lo = rd(m, v);
        uint8_t hi = rd(m, (uint16_t)(v + 1));
        PC = (uint16_t)(lo | hi << 8);
    } else {
        PC = 0x0038;
    }
    WZ = PC;
    c->q = 0;
}

void zx_cpu_run(zx_mach_t *m, uint32_t until)
{
    zx_cpu_t *c = &m->cpu;
    while (m->t < until) {
        if (m->t < m->int_len && c->iff1 && !c->ei) {
            interrupt(m, c);
            continue;
        }
        c->ei = 0;
        if (c->halted && !m->cont[PC >> 14]) {
            /* halted in uncontended memory: straight to the end (or the interrupt) */
            uint32_t to = m->t < m->int_len && c->iff1 ? m->t : until;
            uint32_t n = (to - m->t + 3) / 4;
            if (!n) n = 1;
            m->t += 4 * n;
            c->r = (uint8_t)(c->r + n);
            continue;
        }
        /* the ROM's tape loader: the fast load's trap */
        if (PC == 0x056B && m->tape && zx_tape_trap(m)) continue;
        c->q_prev = c->q;
        c->q = 0;
        uint8_t op = fetch(m, c);
        if (op == 0xDD) exec(m, c, fetch(m, c), &c->ix, true);
        else if (op == 0xFD) exec(m, c, fetch(m, c), &c->iy, true);
        else exec(m, c, op, &c->hl, false);
    }
}
