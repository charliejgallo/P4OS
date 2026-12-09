/*
 * P4OS - Commodore 64: the 6502 family, as a template.
 *
 * Included twice: by c64_main.c for the C64's 6510 and by c64_drive.c for
 * the 1541's 6502. The includer defines, before including:
 *
 *   CPU_FN            the function's name: void CPU_FN(CPU_T *m)
 *   CPU_T             the machine's type
 *   CPU_S(m)          the c64_cpu_t
 *   CPU_CLK(m)        the cycle counter (an lvalue, uint32_t)
 *   CPU_DONE(m)       true when it should return (checked between
 *                     instructions)
 *   CPU_RD(m,a)       a read, CPU_WR(m,a,v) a write (any address)
 *   CPU_RDZ(m,a)      a read in page 0, CPU_WRZ(m,a,v) a write there
 *   CPU_STK(m)        the stack page (uint8_t *, 256 bytes)
 *   CPU_IRQ(m)        the IRQ line is asserted
 *   CPU_NMI(m)        the NMI line is asserted (the edge is found here)
 *   CPU_JAM(m)        a KIL opcode at PC: the traps' hook, true if it
 *                     handled it (registers are in the struct while it runs)
 *   CPU_SO(m)         before an instruction that reads V: the 1541 sets it
 *                     from its byte-ready line
 *   CPU_TICK(m,n)     n cycles gone (optional: CPU_CLK(m) += n; the C128's
 *                     8502 at 2 MHz counts them in halves)
 *
 * Every cycle is counted at the start of the instruction (its base count;
 * page crossings and branches add theirs as they happen), so a read or a
 * write to I/O sees the clock of the instruction's end, which for most of
 * them is the cycle the access really happens on.
 */

static const uint8_t CPU_CYC[256] = {
    7,6,0,8,3,3,5,5,3,2,2,2,4,4,6,6,  2,5,0,8,4,4,6,6,2,4,2,7,4,4,7,7,
    6,6,0,8,3,3,5,5,4,2,2,2,4,4,6,6,  2,5,0,8,4,4,6,6,2,4,2,7,4,4,7,7,
    6,6,0,8,3,3,5,5,3,2,2,2,3,4,6,6,  2,5,0,8,4,4,6,6,2,4,2,7,4,4,7,7,
    6,6,0,8,3,3,5,5,4,2,2,2,5,4,6,6,  2,5,0,8,4,4,6,6,2,4,2,7,4,4,7,7,
    2,6,2,6,3,3,3,3,2,2,2,2,4,4,4,4,  2,6,0,6,4,4,4,4,2,5,2,5,5,5,5,5,
    2,6,2,6,3,3,3,3,2,2,2,2,4,4,4,4,  2,5,0,5,4,4,4,4,2,4,2,4,4,4,4,4,
    2,6,2,8,3,3,5,5,2,2,2,2,4,4,6,6,  2,5,0,8,4,4,6,6,2,4,2,7,4,4,7,7,
    2,6,2,8,3,3,5,5,2,2,2,2,4,4,6,6,  2,5,0,8,4,4,6,6,2,4,2,7,4,4,7,7,
};

#ifndef CPU_TICK
#define CPU_TICK(m, n) (CPU_CLK(m) += (n))
#endif

static void CPU_FN(CPU_T *m)
{
    c64_cpu_t *cpu = CPU_S(m);
    uint8_t *stk = CPU_STK(m);
    uint16_t pc = cpu->pc;
    uint8_t a = cpu->a, x = cpu->x, y = cpu->y, s = cpu->s;
    uint8_t fn = cpu->n ? 0x80 : 0, fv = cpu->v, fd = cpu->d, fi = cpu->i;
    uint8_t fz = cpu->z ? 0 : 1, fc = cpu->c;

#define SAVE_REGS() do { cpu->pc = pc; cpu->a = a; cpu->x = x; cpu->y = y; cpu->s = s;        \
        cpu->n = (fn & 0x80) != 0; cpu->v = fv; cpu->d = fd; cpu->i = fi; cpu->z = fz == 0;   \
        cpu->c = fc; } while (0)
#define LOAD_REGS() do { pc = cpu->pc; a = cpu->a; x = cpu->x; y = cpu->y; s = cpu->s;          \
        fn = cpu->n ? 0x80 : 0; fv = cpu->v; fd = cpu->d; fi = cpu->i; fz = cpu->z ? 0 : 1;   \
        fc = cpu->c; } while (0)
#define PSTATUS(b) ((uint8_t)((fn & 0x80) | (fv ? 0x40 : 0) | 0x20 | ((b) ? 0x10 : 0) |       \
        (fd ? 0x08 : 0) | (fi ? 0x04 : 0) | (fz ? 0 : 0x02) | (fc ? 1 : 0)))
#define SETP(p) do { uint8_t _p = (p); fn = _p & 0x80; fv = (_p >> 6) & 1; fd = (_p >> 3) & 1;    \
        fi = (_p >> 2) & 1; fz = (_p & 2) ? 0 : 1; fc = _p & 1; } while (0)
#define PUSH(v) (stk[s--] = (uint8_t)(v))
#define PULL()  (stk[++s])
#define NZ(v)   (fn = fz = (uint8_t)(v))
#define RD16(ad) ((uint16_t)(CPU_RD(m, (ad)) | (CPU_RD(m, (uint16_t)((ad) + 1)) << 8)))
#define IMM()   (CPU_RD(m, pc++))
#define A_ZP()  (CPU_RD(m, pc++))
#define A_ZPX() ((uint8_t)(CPU_RD(m, pc++) + x))
#define A_ZPY() ((uint8_t)(CPU_RD(m, pc++) + y))
#define A_ABS() (pc += 2, RD16((uint16_t)(pc - 2)))
#define A_IZX() __extension__({ uint8_t _z = (uint8_t)(CPU_RD(m, pc++) + x);                     \
        (uint16_t)(CPU_RDZ(m, _z) | (CPU_RDZ(m, (uint8_t)(_z + 1)) << 8)); })
#define IZ_BASE() __extension__({ uint8_t _z = CPU_RD(m, pc++);                                  \
        (uint16_t)(CPU_RDZ(m, _z) | (CPU_RDZ(m, (uint8_t)(_z + 1)) << 8)); })
/* indexed, for reads: a page crossed costs a cycle */
#define IDX_R(base, i) __extension__({ uint16_t _b = (base); uint16_t _e = (uint16_t)(_b + (i)); \
        if ((_e ^ _b) & 0xFF00) CPU_TICK(m, 1); _e; })
#define A_ABX_R() IDX_R(A_ABS(), x)
#define A_ABY_R() IDX_R(A_ABS(), y)
#define A_IZY_R() IDX_R(IZ_BASE(), y)
#define A_ABX_W() ((uint16_t)(A_ABS() + x))
#define A_ABY_W() ((uint16_t)(A_ABS() + y))
#define A_IZY_W() ((uint16_t)(IZ_BASE() + y))

#define OP_ADC(val) do { uint8_t _m = (val);                                                     \
        if (!fd) { unsigned _t = a + _m + fc; fv = (~(a ^ _m) & (a ^ _t) & 0x80) != 0;          \
            fc = _t > 0xFF; a = (uint8_t)_t; NZ(a); }                                           \
        else { unsigned _t = (a & 0xF) + (_m & 0xF) + fc; if (_t > 9) _t += 6;                  \
            _t = (_t <= 0x0F) ? (_t & 0xF) + (a & 0xF0) + (_m & 0xF0)                           \
                              : (_t & 0xF) + (a & 0xF0) + (_m & 0xF0) + 0x10;                    \
            fz = (uint8_t)(a + _m + fc); fn = (uint8_t)_t;                                      \
            fv = ((a ^ _t) & 0x80) && !((a ^ _m) & 0x80);                                       \
            if ((_t & 0x1F0) > 0x90) _t += 0x60; fc = (_t & 0xFF0) > 0xF0; a = (uint8_t)_t; }   \
    } while (0)
#define OP_SBC(val) do { uint8_t _m = (val); unsigned _t = (unsigned)a - _m - (fc ? 0 : 1);       \
        if (!fd) { fv = ((a ^ _t) & (a ^ _m) & 0x80) != 0; fc = _t < 0x100; a = (uint8_t)_t;      \
            NZ(a); }                                                                             \
        else { unsigned _l = (a & 0xF) - (_m & 0xF) - (fc ? 0 : 1);                              \
            if (_l & 0x10) _l = ((_l - 6) & 0xF) | ((a & 0xF0) - (_m & 0xF0) - 0x10);            \
            else _l = (_l & 0xF) | ((a & 0xF0) - (_m & 0xF0));                                   \
            if (_l & 0x100) _l -= 0x60;                                                          \
            fc = _t < 0x100; NZ(_t); fv = ((a ^ _t) & (a ^ _m) & 0x80) != 0; a = (uint8_t)_l; }  \
    } while (0)
#define OP_CMP(r, val) do { unsigned _t = (unsigned)(r) - (val); fc = _t < 0x100; NZ(_t); } while (0)
#define OP_ASL(v) (fc = (v) >> 7, (v) = (uint8_t)((v) << 1), NZ(v))
#define OP_LSR(v) (fc = (v) & 1, (v) >>= 1, NZ(v))
#define OP_ROL(v) do { uint8_t _c = fc; fc = (v) >> 7; (v) = (uint8_t)(((v) << 1) | _c); NZ(v); } while (0)
#define OP_ROR(v) do { uint8_t _c = fc; fc = (v) & 1; (v) = (uint8_t)(((v) >> 1) | (_c << 7)); NZ(v); } while (0)
#define BRANCH(cond) do { int8_t _o = (int8_t)CPU_RD(m, pc++);                                    \
        if (cond) { uint16_t _n = (uint16_t)(pc + _o); CPU_TICK(m, ((_n ^ pc) & 0xFF00) ? 2 : 1); \
            pc = _n; } } while (0)
/* read-modify-write in memory: the 6502 writes the old value back first
 * (that is how INC $D019 acknowledges every VIC interrupt) */
#define RMW(addr, body) do { uint16_t _ea = (addr); uint8_t _v = CPU_RD(m, _ea);                  \
        CPU_WR(m, _ea, _v); body; CPU_WR(m, _ea, _v); } while (0)
#define RMWZ(addr, body) do { uint8_t _ea = (addr); uint8_t _v = CPU_RDZ(m, _ea); body;           \
        CPU_WRZ(m, _ea, _v); } while (0)
/* SHA, SHX, SHY, TAS: the value ANDed with the address's high byte + 1,
 * and on a page crossing that value becomes the high byte */
#define SH_STORE(base, idx, r) do { uint16_t _b = (base); uint16_t _e = (uint16_t)(_b + (idx));   \
        uint8_t _v = (uint8_t)((r) & ((_b >> 8) + 1));                                          \
        if ((_e ^ _b) & 0xFF00) _e = (uint16_t)((_v << 8) | (_e & 0xFF));                       \
        CPU_WR(m, _e, _v); } while (0)

    while (!CPU_DONE(m)) {
        /* interrupts, between instructions */
        {
            uint8_t nl = CPU_NMI(m) ? 1 : 0;
            if (nl != cpu->nmi_prev) {
                cpu->nmi_prev = nl;
                if (nl) cpu->nmi_pend = 1;
            }
            if (cpu->nmi_pend) {
                cpu->nmi_pend = 0;
                PUSH(pc >> 8);
                PUSH(pc);
                PUSH(PSTATUS(0));
                fi = 1;
                pc = RD16(0xFFFA);
                CPU_TICK(m, 7);
                cpu->jam = 0;
                continue;
            }
            if (!fi && CPU_IRQ(m)) {
                PUSH(pc >> 8);
                PUSH(pc);
                PUSH(PSTATUS(0));
                fi = 1;
                pc = RD16(0xFFFE);
                CPU_TICK(m, 7);
                continue;
            }
        }

        uint8_t op = CPU_RD(m, pc);
        pc++;
        CPU_TICK(m, CPU_CYC[op]);
        switch (op) {
        /* ---- loads and stores ---- */
        case 0xA9: a = IMM(); NZ(a); break;
        case 0xA5: a = CPU_RDZ(m, A_ZP()); NZ(a); break;
        case 0xB5: a = CPU_RDZ(m, A_ZPX()); NZ(a); break;
        case 0xAD: a = CPU_RD(m, A_ABS()); NZ(a); break;
        case 0xBD: a = CPU_RD(m, A_ABX_R()); NZ(a); break;
        case 0xB9: a = CPU_RD(m, A_ABY_R()); NZ(a); break;
        case 0xA1: a = CPU_RD(m, A_IZX()); NZ(a); break;
        case 0xB1: a = CPU_RD(m, A_IZY_R()); NZ(a); break;
        case 0xA2: x = IMM(); NZ(x); break;
        case 0xA6: x = CPU_RDZ(m, A_ZP()); NZ(x); break;
        case 0xB6: x = CPU_RDZ(m, A_ZPY()); NZ(x); break;
        case 0xAE: x = CPU_RD(m, A_ABS()); NZ(x); break;
        case 0xBE: x = CPU_RD(m, A_ABY_R()); NZ(x); break;
        case 0xA0: y = IMM(); NZ(y); break;
        case 0xA4: y = CPU_RDZ(m, A_ZP()); NZ(y); break;
        case 0xB4: y = CPU_RDZ(m, A_ZPX()); NZ(y); break;
        case 0xAC: y = CPU_RD(m, A_ABS()); NZ(y); break;
        case 0xBC: y = CPU_RD(m, A_ABX_R()); NZ(y); break;
        case 0x85: CPU_WRZ(m, A_ZP(), a); break;
        case 0x95: CPU_WRZ(m, A_ZPX(), a); break;
        case 0x8D: CPU_WR(m, A_ABS(), a); break;
        case 0x9D: CPU_WR(m, A_ABX_W(), a); break;
        case 0x99: CPU_WR(m, A_ABY_W(), a); break;
        case 0x81: CPU_WR(m, A_IZX(), a); break;
        case 0x91: CPU_WR(m, A_IZY_W(), a); break;
        case 0x86: CPU_WRZ(m, A_ZP(), x); break;
        case 0x96: CPU_WRZ(m, A_ZPY(), x); break;
        case 0x8E: CPU_WR(m, A_ABS(), x); break;
        case 0x84: CPU_WRZ(m, A_ZP(), y); break;
        case 0x94: CPU_WRZ(m, A_ZPX(), y); break;
        case 0x8C: CPU_WR(m, A_ABS(), y); break;

        /* ---- transfers ---- */
        case 0xAA: x = a; NZ(x); break;
        case 0xA8: y = a; NZ(y); break;
        case 0x8A: a = x; NZ(a); break;
        case 0x98: a = y; NZ(a); break;
        case 0xBA: x = s; NZ(x); break;
        case 0x9A: s = x; break;

        /* ---- stack ---- */
        case 0x48: PUSH(a); break;
        case 0x68: a = PULL(); NZ(a); break;
        case 0x08: CPU_SO(m); PUSH(PSTATUS(1)); break;
        case 0x28: SETP(PULL()); break;

        /* ---- logic and arithmetic ---- */
#define GROUP_RD(base, expr_imm)                                                                \
        case base + 0x09: { uint8_t v = IMM(); expr_imm; } break;                               \
        case base + 0x05: { uint8_t v = CPU_RDZ(m, A_ZP()); expr_imm; } break;                  \
        case base + 0x15: { uint8_t v = CPU_RDZ(m, A_ZPX()); expr_imm; } break;                 \
        case base + 0x0D: { uint8_t v = CPU_RD(m, A_ABS()); expr_imm; } break;                  \
        case base + 0x1D: { uint8_t v = CPU_RD(m, A_ABX_R()); expr_imm; } break;                \
        case base + 0x19: { uint8_t v = CPU_RD(m, A_ABY_R()); expr_imm; } break;                \
        case base + 0x01: { uint8_t v = CPU_RD(m, A_IZX()); expr_imm; } break;                  \
        case base + 0x11: { uint8_t v = CPU_RD(m, A_IZY_R()); expr_imm; } break;
        GROUP_RD(0x00, (a |= v, NZ(a)))
        GROUP_RD(0x20, (a &= v, NZ(a)))
        GROUP_RD(0x40, (a ^= v, NZ(a)))
        GROUP_RD(0x60, OP_ADC(v))
        GROUP_RD(0xC0, OP_CMP(a, v))
        GROUP_RD(0xE0, OP_SBC(v))
#undef GROUP_RD
        case 0xEB: { uint8_t v = IMM(); OP_SBC(v); } break;
        case 0xE0: { uint8_t v = IMM(); OP_CMP(x, v); } break;
        case 0xE4: { uint8_t v = CPU_RDZ(m, A_ZP()); OP_CMP(x, v); } break;
        case 0xEC: { uint8_t v = CPU_RD(m, A_ABS()); OP_CMP(x, v); } break;
        case 0xC0: { uint8_t v = IMM(); OP_CMP(y, v); } break;
        case 0xC4: { uint8_t v = CPU_RDZ(m, A_ZP()); OP_CMP(y, v); } break;
        case 0xCC: { uint8_t v = CPU_RD(m, A_ABS()); OP_CMP(y, v); } break;
        case 0x24: { uint8_t v = CPU_RDZ(m, A_ZP()); fn = v; fv = (v >> 6) & 1; fz = a & v; } break;
        case 0x2C: { uint8_t v = CPU_RD(m, A_ABS()); fn = v; fv = (v >> 6) & 1; fz = a & v; } break;

        /* ---- shifts and increments ---- */
        case 0x0A: OP_ASL(a); break;
        case 0x4A: OP_LSR(a); break;
        case 0x2A: OP_ROL(a); break;
        case 0x6A: OP_ROR(a); break;
#define GROUP_RMW(base, body)                                                                   \
        case base + 0x06: RMWZ(A_ZP(), body); break;                                            \
        case base + 0x16: RMWZ(A_ZPX(), body); break;                                           \
        case base + 0x0E: RMW(A_ABS(), body); break;                                            \
        case base + 0x1E: RMW(A_ABX_W(), body); break;
        GROUP_RMW(0x00, OP_ASL(_v))
        GROUP_RMW(0x40, OP_LSR(_v))
        GROUP_RMW(0x20, OP_ROL(_v))
        GROUP_RMW(0x60, OP_ROR(_v))
        GROUP_RMW(0xC0, (_v--, NZ(_v)))
        GROUP_RMW(0xE0, (_v++, NZ(_v)))
#undef GROUP_RMW
        case 0xE8: x++; NZ(x); break;
        case 0xC8: y++; NZ(y); break;
        case 0xCA: x--; NZ(x); break;
        case 0x88: y--; NZ(y); break;

        /* ---- flags ---- */
        case 0x18: fc = 0; break;
        case 0x38: fc = 1; break;
        case 0x58: fi = 0; break;
        case 0x78: fi = 1; break;
        case 0xB8: CPU_SO(m); fv = 0; break;
        case 0xD8: fd = 0; break;
        case 0xF8: fd = 1; break;

        /* ---- jumps and branches ---- */
        case 0x4C: pc = RD16(pc); break;
        case 0x6C: { uint16_t p = RD16(pc);
                     pc = (uint16_t)(CPU_RD(m, p) | (CPU_RD(m, (uint16_t)((p & 0xFF00) | ((p + 1) & 0xFF))) << 8)); }
                   break;
        case 0x20: { uint16_t t = RD16(pc); pc++; PUSH(pc >> 8); PUSH(pc); pc = t; } break;
        case 0x60: { uint16_t lo = PULL(); pc = (uint16_t)((lo | (PULL() << 8)) + 1); } break;
        case 0x40: { SETP(PULL()); uint16_t lo = PULL(); pc = (uint16_t)(lo | (PULL() << 8)); } break;
        case 0x00: pc++; PUSH(pc >> 8); PUSH(pc); PUSH(PSTATUS(1)); fi = 1; pc = RD16(0xFFFE); break;
        case 0x10: BRANCH(!(fn & 0x80)); break;
        case 0x30: BRANCH(fn & 0x80); break;
        case 0x50: CPU_SO(m); BRANCH(!fv); break;
        case 0x70: CPU_SO(m); BRANCH(fv); break;
        case 0x90: BRANCH(!fc); break;
        case 0xB0: BRANCH(fc); break;
        case 0xD0: BRANCH(fz); break;
        case 0xF0: BRANCH(!fz); break;
        case 0xEA: break;

        /* ---- the undocumented ones ---- */
#define GROUP_ILL(base, body)                                                                   \
        case base + 0x07: RMWZ(A_ZP(), body); break;                                            \
        case base + 0x17: RMWZ(A_ZPX(), body); break;                                           \
        case base + 0x0F: RMW(A_ABS(), body); break;                                            \
        case base + 0x1F: RMW(A_ABX_W(), body); break;                                          \
        case base + 0x1B: RMW(A_ABY_W(), body); break;                                          \
        case base + 0x03: RMW(A_IZX(), body); break;                                            \
        case base + 0x13: RMW(A_IZY_W(), body); break;
        GROUP_ILL(0x00, (OP_ASL(_v), a |= _v, NZ(a)))                         /* SLO */
        GROUP_ILL(0x20, do { OP_ROL(_v); a &= _v; NZ(a); } while (0))         /* RLA */
        GROUP_ILL(0x40, (OP_LSR(_v), a ^= _v, NZ(a)))                         /* SRE */
        GROUP_ILL(0x60, do { OP_ROR(_v); OP_ADC(_v); } while (0))             /* RRA */
        GROUP_ILL(0xC0, do { _v--; OP_CMP(a, _v); } while (0))                /* DCP */
        GROUP_ILL(0xE0, do { _v++; OP_SBC(_v); } while (0))                   /* ISC */
#undef GROUP_ILL
        case 0x87: CPU_WRZ(m, A_ZP(), a & x); break;                          /* SAX */
        case 0x97: CPU_WRZ(m, A_ZPY(), a & x); break;
        case 0x8F: CPU_WR(m, A_ABS(), a & x); break;
        case 0x83: CPU_WR(m, A_IZX(), a & x); break;
        case 0xA7: a = x = CPU_RDZ(m, A_ZP()); NZ(a); break;                  /* LAX */
        case 0xB7: a = x = CPU_RDZ(m, A_ZPY()); NZ(a); break;
        case 0xAF: a = x = CPU_RD(m, A_ABS()); NZ(a); break;
        case 0xBF: a = x = CPU_RD(m, A_ABY_R()); NZ(a); break;
        case 0xA3: a = x = CPU_RD(m, A_IZX()); NZ(a); break;
        case 0xB3: a = x = CPU_RD(m, A_IZY_R()); NZ(a); break;
        case 0xAB: a = x = (uint8_t)((a | 0xEE) & IMM()); NZ(a); break;       /* LXA */
        case 0x8B: a = (uint8_t)((a | 0xEE) & x & IMM()); NZ(a); break;       /* ANE */
        case 0x0B: case 0x2B: a &= IMM(); NZ(a); fc = a >> 7; break;          /* ANC */
        case 0x4B: a &= IMM(); OP_LSR(a); break;                              /* ALR */
        case 0x6B: {                                                          /* ARR */
            uint8_t t = a & IMM();
            if (!fd) {
                a = (uint8_t)((t >> 1) | (fc << 7));
                NZ(a);
                fc = (a >> 6) & 1;
                fv = ((a >> 6) ^ (a >> 5)) & 1;
            } else {
                uint8_t r = (uint8_t)((t >> 1) | (fc << 7));
                fn = fc ? 0x80 : 0;
                fz = r;
                fv = ((t ^ r) & 0x40) != 0;
                if ((t & 0x0F) + (t & 0x01) > 5) r = (uint8_t)((r & 0xF0) | ((r + 6) & 0x0F));
                fc = ((t & 0xF0) + (t & 0x10)) > 0x50;
                if (fc) r = (uint8_t)(r + 0x60);
                a = r;
            }
        } break;
        case 0xCB: { unsigned t = (unsigned)(a & x) - IMM(); fc = t < 0x100; x = (uint8_t)t; NZ(x); }
                   break;                                                     /* SBX */
        case 0xBB: a = x = s = CPU_RD(m, A_ABY_R()) & s; NZ(a); break;        /* LAS */
        case 0x93: SH_STORE(IZ_BASE(), y, a & x); break;                      /* SHA */
        case 0x9F: SH_STORE(A_ABS(), y, a & x); break;
        case 0x9E: SH_STORE(A_ABS(), y, x); break;                            /* SHX */
        case 0x9C: SH_STORE(A_ABS(), x, y); break;                            /* SHY */
        case 0x9B: s = a & x; SH_STORE(A_ABS(), y, s); break;                 /* TAS */
        /* NOPs that read */
        case 0x1A: case 0x3A: case 0x5A: case 0x7A: case 0xDA: case 0xFA: break;
        case 0x80: case 0x82: case 0x89: case 0xC2: case 0xE2: pc++; break;
        case 0x04: case 0x44: case 0x64: pc++; break;
        case 0x14: case 0x34: case 0x54: case 0x74: case 0xD4: case 0xF4: pc++; break;
        case 0x0C: (void)CPU_RD(m, A_ABS()); break;
        case 0x1C: case 0x3C: case 0x5C: case 0x7C: case 0xDC: case 0xFC:
            (void)CPU_RD(m, A_ABX_R()); break;
        /* KIL: the traps' opcode, or the processor stops */
        default:
            pc--;
            SAVE_REGS();
            if (CPU_JAM(m)) {
                LOAD_REGS();
                break;
            }
            cpu->jam = 1;
            CPU_TICK(m, 2);
            /* stuck: burn the time until an interrupt or a reset */
            break;
        }
    }
    SAVE_REGS();

#undef SAVE_REGS
#undef LOAD_REGS
#undef PSTATUS
#undef SETP
#undef PUSH
#undef PULL
#undef NZ
#undef RD16
#undef IMM
#undef A_ZP
#undef A_ZPX
#undef A_ZPY
#undef A_ABS
#undef A_IZX
#undef IZ_BASE
#undef IDX_R
#undef A_ABX_R
#undef A_ABY_R
#undef A_IZY_R
#undef A_ABX_W
#undef A_ABY_W
#undef A_IZY_W
#undef OP_ADC
#undef OP_SBC
#undef OP_CMP
#undef OP_ASL
#undef OP_LSR
#undef OP_ROL
#undef OP_ROR
#undef BRANCH
#undef RMW
#undef RMWZ
#undef SH_STORE
}
#undef CPU_TICK
