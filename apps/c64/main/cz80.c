/*
 * P4OS - Commodore 64: the Z80 (cz80.h).
 *
 * Decoded as the Z80's opcodes are laid out (x, y, z, p, q: the fields
 * of the byte, as in Cristian Dinu's "Decoding Z80 opcodes"), so each
 * family is a few lines: the 8 registers by number (with DD/FD, H and L
 * become IXH/IXL and (HL) becomes (IX+d)), the 8 ALU operations, the
 * rotations, the conditions.
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2", "jump-tables", "tree-switch-conversion")
#endif

#include "cz80.h"

#include <string.h>

enum { FC = 1, FN = 2, FP = 4, FX = 8, FH = 16, FY = 32, FZ = 64, FS = 128 };

static uint8_t SZ53[256], SZ53P[256];

static void tables(void)
{
    static bool ready;
    if (ready) return;
    for (int i = 0; i < 256; i++) {
        uint8_t f = (uint8_t)(i & (FS | FX | FY));
        if (!i) f |= FZ;
        int ones = 0;
        for (int k = 0; k < 8; k++) ones += (i >> k) & 1;
        SZ53[i] = f;
        SZ53P[i] = (uint8_t)(f | ((ones & 1) ? 0 : FP));
    }
    ready = true;
}

void cz80_reset(cz80_t *z)
{
    tables();
    memset(z, 0, sizeof *z);
    z->a = z->f = 0xFF;
    z->sp = 0xFFFF;
}

/* ---------------------------------------------------------------------------
 * Helpers
 * ------------------------------------------------------------------------ */

#define RD(a)     b->rd(b->ctx, (uint16_t)(a))
#define WR(a, v)  b->wr(b->ctx, (uint16_t)(a), (uint8_t)(v))

static inline uint8_t fetch(cz80_t *z, const cz80_bus_t *b) { return RD(z->pc++); }

static inline uint16_t fetch16(cz80_t *z, const cz80_bus_t *b)
{
    uint8_t lo = RD(z->pc++);
    return (uint16_t)(lo | (RD(z->pc++) << 8));
}

static inline void inc_r(cz80_t *z) { z->r = (uint8_t)((z->r & 0x80) | ((z->r + 1) & 0x7F)); }

static inline void push(cz80_t *z, const cz80_bus_t *b, uint16_t v)
{
    WR(--z->sp, v >> 8);
    WR(--z->sp, v);
}

static inline uint16_t pop(cz80_t *z, const cz80_bus_t *b)
{
    uint8_t lo = RD(z->sp++);
    return (uint16_t)(lo | (RD(z->sp++) << 8));
}

static inline uint16_t BC(const cz80_t *z) { return (uint16_t)(z->b << 8 | z->c); }
static inline uint16_t DE(const cz80_t *z) { return (uint16_t)(z->d << 8 | z->e); }
static inline uint16_t HL(const cz80_t *z) { return (uint16_t)(z->h << 8 | z->l); }
static inline void setBC(cz80_t *z, uint16_t v) { z->b = (uint8_t)(v >> 8); z->c = (uint8_t)v; }
static inline void setDE(cz80_t *z, uint16_t v) { z->d = (uint8_t)(v >> 8); z->e = (uint8_t)v; }
static inline void setHL(cz80_t *z, uint16_t v) { z->h = (uint8_t)(v >> 8); z->l = (uint8_t)v; }

/* HL, IX or IY, by the prefix (0, 1 DD, 2 FD) */
static inline uint16_t xhl(const cz80_t *z, int px) { return px == 1 ? z->ix : px == 2 ? z->iy : HL(z); }
static inline void set_xhl(cz80_t *z, int px, uint16_t v)
{
    if (px == 1) z->ix = v;
    else if (px == 2) z->iy = v;
    else setHL(z, v);
}

static uint16_t rp(const cz80_t *z, int p, int px)
{
    switch (p) {
    case 0: return BC(z);
    case 1: return DE(z);
    case 2: return xhl(z, px);
    default: return z->sp;
    }
}

static void set_rp(cz80_t *z, int p, int px, uint16_t v)
{
    switch (p) {
    case 0: setBC(z, v); break;
    case 1: setDE(z, v); break;
    case 2: set_xhl(z, px, v); break;
    default: z->sp = v; break;
    }
}

/* r[i], i != 6; with a prefix and 'noidx' false, H and L are IXH and IXL */
static uint8_t get_r(const cz80_t *z, int i, int px)
{
    switch (i) {
    case 0: return z->b;
    case 1: return z->c;
    case 2: return z->d;
    case 3: return z->e;
    case 4: return px == 1 ? (uint8_t)(z->ix >> 8) : px == 2 ? (uint8_t)(z->iy >> 8) : z->h;
    case 5: return px == 1 ? (uint8_t)z->ix : px == 2 ? (uint8_t)z->iy : z->l;
    default: return z->a;
    }
}

static void set_r(cz80_t *z, int i, int px, uint8_t v)
{
    switch (i) {
    case 0: z->b = v; break;
    case 1: z->c = v; break;
    case 2: z->d = v; break;
    case 3: z->e = v; break;
    case 4:
        if (px == 1) z->ix = (uint16_t)((z->ix & 0xFF) | v << 8);
        else if (px == 2) z->iy = (uint16_t)((z->iy & 0xFF) | v << 8);
        else z->h = v;
        break;
    case 5:
        if (px == 1) z->ix = (uint16_t)((z->ix & 0xFF00) | v);
        else if (px == 2) z->iy = (uint16_t)((z->iy & 0xFF00) | v);
        else z->l = v;
        break;
    default: z->a = v; break;
    }
}

static bool cond(const cz80_t *z, int y)
{
    switch (y) {
    case 0: return !(z->f & FZ);
    case 1: return z->f & FZ;
    case 2: return !(z->f & FC);
    case 3: return z->f & FC;
    case 4: return !(z->f & FP);
    case 5: return z->f & FP;
    case 6: return !(z->f & FS);
    default: return z->f & FS;
    }
}

static void alu(cz80_t *z, int op, uint8_t v)
{
    uint8_t a = z->a;
    unsigned r;
    switch (op) {
    case 0: case 1: {                                   /* ADD, ADC */
        unsigned c = op == 1 ? (z->f & FC) : 0;
        r = a + v + c;
        z->f = (uint8_t)(SZ53[r & 255] | ((r >> 8) & FC) | ((a ^ v ^ r) & FH) | (((a ^ ~v) & (a ^ r) & 0x80) >> 5));
        z->a = (uint8_t)r;
        break;
    }
    case 2: case 3: case 7: {                           /* SUB, SBC, CP */
        unsigned c = op == 3 ? (z->f & FC) : 0;
        r = a - v - c;
        uint8_t f = (uint8_t)(FN | ((r >> 8) & FC) | ((a ^ v ^ r) & FH) | (((a ^ v) & (a ^ r) & 0x80) >> 5));
        if (op == 7) {
            z->f = (uint8_t)(f | (SZ53[r & 255] & ~(FX | FY)) | (v & (FX | FY)));
        } else {
            z->f = (uint8_t)(f | SZ53[r & 255]);
            z->a = (uint8_t)r;
        }
        break;
    }
    case 4: z->a &= v; z->f = (uint8_t)(SZ53P[z->a] | FH); break;
    case 5: z->a ^= v; z->f = SZ53P[z->a]; break;
    default: z->a |= v; z->f = SZ53P[z->a]; break;
    }
}

static uint8_t inc8(cz80_t *z, uint8_t v)
{
    uint8_t r = (uint8_t)(v + 1);
    z->f = (uint8_t)((z->f & FC) | SZ53[r] | (r == 0x80 ? FP : 0) | ((r & 0x0F) ? 0 : FH));
    return r;
}

static uint8_t dec8(cz80_t *z, uint8_t v)
{
    uint8_t r = (uint8_t)(v - 1);
    z->f = (uint8_t)((z->f & FC) | FN | SZ53[r] | (r == 0x7F ? FP : 0) | ((r & 0x0F) == 0x0F ? FH : 0));
    return r;
}

/* the CB rotations and shifts */
static uint8_t rot(cz80_t *z, int y, uint8_t v)
{
    uint8_t c, r;
    switch (y) {
    case 0: c = v >> 7; r = (uint8_t)(v << 1 | c); break;                     /* RLC */
    case 1: c = v & 1; r = (uint8_t)(v >> 1 | c << 7); break;                 /* RRC */
    case 2: c = v >> 7; r = (uint8_t)(v << 1 | (z->f & FC)); break;           /* RL  */
    case 3: c = v & 1; r = (uint8_t)(v >> 1 | (z->f & FC) << 7); break;       /* RR  */
    case 4: c = v >> 7; r = (uint8_t)(v << 1); break;                         /* SLA */
    case 5: c = v & 1; r = (uint8_t)((v >> 1) | (v & 0x80)); break;           /* SRA */
    case 6: c = v >> 7; r = (uint8_t)(v << 1 | 1); break;                     /* SLL */
    default: c = v & 1; r = (uint8_t)(v >> 1); break;                         /* SRL */
    }
    z->f = (uint8_t)(SZ53P[r] | c);
    return r;
}

static void add16(cz80_t *z, int px, uint16_t v)
{
    uint16_t hl = xhl(z, px);
    uint32_t r = (uint32_t)hl + v;
    z->wz = (uint16_t)(hl + 1);
    z->f = (uint8_t)((z->f & (FS | FZ | FP)) | ((r >> 16) & FC) | ((r >> 8) & (FX | FY)) | (((hl ^ v ^ r) >> 8) & FH));
    set_xhl(z, px, (uint16_t)r);
}

static void adc16(cz80_t *z, uint16_t v)
{
    uint16_t hl = HL(z);
    uint32_t r = (uint32_t)hl + v + (z->f & FC);
    z->wz = (uint16_t)(hl + 1);
    z->f = (uint8_t)(((r >> 16) & FC) | ((r >> 8) & (FS | FX | FY)) | ((r & 0xFFFF) ? 0 : FZ) |
                     (((hl ^ v ^ r) >> 8) & FH) | (((hl ^ ~v) & (hl ^ r) & 0x8000) >> 13));
    setHL(z, (uint16_t)r);
}

static void sbc16(cz80_t *z, uint16_t v)
{
    uint16_t hl = HL(z);
    uint32_t r = (uint32_t)hl - v - (z->f & FC);
    z->wz = (uint16_t)(hl + 1);
    z->f = (uint8_t)(FN | ((r >> 16) & FC) | ((r >> 8) & (FS | FX | FY)) | ((r & 0xFFFF) ? 0 : FZ) |
                     (((hl ^ v ^ r) >> 8) & FH) | (((hl ^ v) & (hl ^ r) & 0x8000) >> 13));
    setHL(z, (uint16_t)r);
}

static void daa(cz80_t *z)
{
    uint8_t a = z->a, f = z->f, d = 0, c = 0;
    if ((f & FH) || (a & 0x0F) > 9) d = 6;
    if ((f & FC) || a > 0x99) {
        d |= 0x60;
        c = FC;
    }
    bool h;
    if (f & FN) {
        h = (f & FH) && (a & 0x0F) < 6;
        a = (uint8_t)(a - d);
    } else {
        h = (a & 0x0F) > 9;
        a = (uint8_t)(a + d);
    }
    z->a = a;
    z->f = (uint8_t)(SZ53P[a] | c | (f & FN) | (h ? FH : 0));
}

/* ---------------------------------------------------------------------------
 * CB (and DDCB/FDCB: on (IX+d) at 'ea', the result also in r[z])
 * ------------------------------------------------------------------------ */

static int exec_cb(cz80_t *z, const cz80_bus_t *b, int px, uint16_t ea)
{
    uint8_t op = fetch(z, b);
    if (!px) inc_r(z);
    int x = op >> 6, y = (op >> 3) & 7, zz = op & 7;
    bool mem = px || zz == 6;
    if (!px && zz == 6) ea = HL(z);
    uint8_t v = mem ? RD(ea) : get_r(z, zz, 0);
    switch (x) {
    case 0: v = rot(z, y, v); break;
    case 1: {
        uint8_t r = v & (1 << y);
        z->f = (uint8_t)((z->f & FC) | FH | (r ? 0 : (FZ | FP)) | (r & FS));
        uint8_t xy = mem ? (uint8_t)(z->wz >> 8) : v;
        if (px) xy = (uint8_t)(ea >> 8);
        z->f |= xy & (FX | FY);
        return mem ? (px ? 20 : 12) : 8;
    }
    case 2: v &= (uint8_t)~(1 << y); break;
    default: v |= (uint8_t)(1 << y); break;
    }
    if (mem) {
        WR(ea, v);
        if (px && zz != 6) set_r(z, zz, 0, v);
        return px ? 23 : 15;
    }
    set_r(z, zz, 0, v);
    return 8;
}

/* ---------------------------------------------------------------------------
 * ED
 * ------------------------------------------------------------------------ */

static int block(cz80_t *z, const cz80_bus_t *b, int y, int zz)
{
    int dir = (y & 1) ? -1 : 1;
    bool rep = y >= 6;
    switch (zz) {
    case 0: {                                           /* LDI LDD LDIR LDDR */
        uint8_t v = RD(HL(z));
        WR(DE(z), v);
        setHL(z, (uint16_t)(HL(z) + dir));
        setDE(z, (uint16_t)(DE(z) + dir));
        setBC(z, (uint16_t)(BC(z) - 1));
        uint8_t n = (uint8_t)(v + z->a);
        z->f = (uint8_t)((z->f & (FS | FZ | FC)) | (BC(z) ? FP : 0) | (n & FX) | ((n & 0x02) << 4));
        if (rep && BC(z)) {
            z->pc -= 2;
            z->wz = (uint16_t)(z->pc + 1);
            return 21;
        }
        return 16;
    }
    case 1: {                                           /* CPI CPD CPIR CPDR */
        uint8_t v = RD(HL(z));
        uint8_t r = (uint8_t)(z->a - v);
        setHL(z, (uint16_t)(HL(z) + dir));
        setBC(z, (uint16_t)(BC(z) - 1));
        z->wz = (uint16_t)(z->wz + dir);
        uint8_t f = (uint8_t)((z->f & FC) | FN | (SZ53[r] & ~(FX | FY)) | ((z->a ^ v ^ r) & FH) | (BC(z) ? FP : 0));
        uint8_t n = (uint8_t)(r - ((f & FH) ? 1 : 0));
        z->f = (uint8_t)(f | (n & FX) | ((n & 0x02) << 4));
        if (rep && BC(z) && r) {
            z->pc -= 2;
            z->wz = (uint16_t)(z->pc + 1);
            return 21;
        }
        return 16;
    }
    case 2: {                                           /* INI IND INIR INDR */
        uint8_t v = b->in(b->ctx, BC(z));
        WR(HL(z), v);
        setHL(z, (uint16_t)(HL(z) + dir));
        z->b--;
        z->f = (uint8_t)(SZ53[z->b] | ((v & 0x80) ? FN : 0));
        if (rep && z->b) {
            z->pc -= 2;
            return 21;
        }
        return 16;
    }
    default: {                                          /* OUTI OUTD OTIR OTDR */
        uint8_t v = RD(HL(z));
        z->b--;
        b->out(b->ctx, BC(z), v);
        setHL(z, (uint16_t)(HL(z) + dir));
        z->f = (uint8_t)(SZ53[z->b] | ((v & 0x80) ? FN : 0));
        if (rep && z->b) {
            z->pc -= 2;
            return 21;
        }
        return 16;
    }
    }
}

static int exec_ed(cz80_t *z, const cz80_bus_t *b)
{
    uint8_t op = fetch(z, b);
    inc_r(z);
    int x = op >> 6, y = (op >> 3) & 7, zz = op & 7, p = y >> 1, q = y & 1;
    if (x == 2 && zz <= 3 && y >= 4) return block(z, b, y, zz);
    if (x != 1) return 8;
    switch (zz) {
    case 0: {
        uint8_t v = b->in(b->ctx, BC(z));
        z->wz = (uint16_t)(BC(z) + 1);
        z->f = (uint8_t)((z->f & FC) | SZ53P[v]);
        if (y != 6) set_r(z, y, 0, v);
        return 12;
    }
    case 1:
        b->out(b->ctx, BC(z), y == 6 ? 0 : get_r(z, y, 0));
        z->wz = (uint16_t)(BC(z) + 1);
        return 12;
    case 2:
        if (q) adc16(z, rp(z, p, 0));
        else sbc16(z, rp(z, p, 0));
        return 15;
    case 3: {
        uint16_t a = fetch16(z, b);
        z->wz = (uint16_t)(a + 1);
        if (!q) {
            uint16_t v = rp(z, p, 0);
            WR(a, v);
            WR(a + 1, v >> 8);
        } else {
            set_rp(z, p, 0, (uint16_t)(RD(a) | RD(a + 1) << 8));
        }
        return 20;
    }
    case 4: {
        uint8_t v = z->a;
        z->a = 0;
        alu(z, 2, v);
        return 8;
    }
    case 5:
        z->iff1 = z->iff2;
        z->pc = pop(z, b);
        z->wz = z->pc;
        return 14;
    case 6: {
        static const uint8_t IM[8] = { 0, 0, 1, 2, 0, 0, 1, 2 };
        z->im = IM[y];
        return 8;
    }
    default:
        switch (y) {
        case 0: z->i = z->a; return 9;
        case 1: z->r = z->a; return 9;
        case 2:
            z->a = z->i;
            z->f = (uint8_t)((z->f & FC) | SZ53[z->a] | (z->iff2 ? FP : 0));
            return 9;
        case 3:
            z->a = z->r;
            z->f = (uint8_t)((z->f & FC) | SZ53[z->a] | (z->iff2 ? FP : 0));
            return 9;
        case 4: {                                       /* RRD */
            uint8_t v = RD(HL(z));
            WR(HL(z), (v >> 4) | (z->a << 4));
            z->a = (uint8_t)((z->a & 0xF0) | (v & 0x0F));
            z->wz = (uint16_t)(HL(z) + 1);
            z->f = (uint8_t)((z->f & FC) | SZ53P[z->a]);
            return 18;
        }
        case 5: {                                       /* RLD */
            uint8_t v = RD(HL(z));
            WR(HL(z), (v << 4) | (z->a & 0x0F));
            z->a = (uint8_t)((z->a & 0xF0) | (v >> 4));
            z->wz = (uint16_t)(HL(z) + 1);
            z->f = (uint8_t)((z->f & FC) | SZ53P[z->a]);
            return 18;
        }
        default: return 8;
        }
    }
}

/* ---------------------------------------------------------------------------
 * The main table (px: 0, or 1 DD / 2 FD after their prefix)
 * ------------------------------------------------------------------------ */

static int exec(cz80_t *z, const cz80_bus_t *b, uint8_t op, int px)
{
    int x = op >> 6, y = (op >> 3) & 7, zz = op & 7, p = y >> 1, q = y & 1;
    int ext = px ? 4 : 0;
    /* (HL), or (IX+d): the displacement read once */
#define EA() __extension__({ uint16_t _e; if (px) { int8_t _d = (int8_t)fetch(z, b); _e = (uint16_t)(xhl(z, px) + _d); \
        z->wz = _e; } else _e = HL(z); _e; })
    switch (x) {
    case 0:
        switch (zz) {
        case 0:
            switch (y) {
            case 0: return 4;
            case 1: {
                uint8_t t = z->a; z->a = z->a2; z->a2 = t;
                t = z->f; z->f = z->f2; z->f2 = t;
                return 4;
            }
            case 2: {
                int8_t d = (int8_t)fetch(z, b);
                if (--z->b) {
                    z->pc = (uint16_t)(z->pc + d);
                    z->wz = z->pc;
                    return 13;
                }
                return 8;
            }
            default: {
                int8_t d = (int8_t)fetch(z, b);
                if (y == 3 || cond(z, y - 4)) {
                    z->pc = (uint16_t)(z->pc + d);
                    z->wz = z->pc;
                    return 12;
                }
                return 7;
            }
            }
        case 1:
            if (!q) set_rp(z, p, px, fetch16(z, b));
            else add16(z, px, rp(z, p, px));
            return q ? 11 + ext : 10 + ext;
        case 2:
            switch (y) {
            case 0: WR(BC(z), z->a); z->wz = (uint16_t)(((BC(z) + 1) & 0xFF) | z->a << 8); return 7;
            case 1: z->a = RD(BC(z)); z->wz = (uint16_t)(BC(z) + 1); return 7;
            case 2: WR(DE(z), z->a); z->wz = (uint16_t)(((DE(z) + 1) & 0xFF) | z->a << 8); return 7;
            case 3: z->a = RD(DE(z)); z->wz = (uint16_t)(DE(z) + 1); return 7;
            case 4: {
                uint16_t a = fetch16(z, b);
                uint16_t v = xhl(z, px);
                WR(a, v);
                WR(a + 1, v >> 8);
                z->wz = (uint16_t)(a + 1);
                return 16 + ext;
            }
            case 5: {
                uint16_t a = fetch16(z, b);
                set_xhl(z, px, (uint16_t)(RD(a) | RD(a + 1) << 8));
                z->wz = (uint16_t)(a + 1);
                return 16 + ext;
            }
            case 6: {
                uint16_t a = fetch16(z, b);
                WR(a, z->a);
                z->wz = (uint16_t)(((a + 1) & 0xFF) | z->a << 8);
                return 13;
            }
            default: {
                uint16_t a = fetch16(z, b);
                z->a = RD(a);
                z->wz = (uint16_t)(a + 1);
                return 13;
            }
            }
        case 3:
            set_rp(z, p, px, (uint16_t)(rp(z, p, px) + (q ? -1 : 1)));
            return 6 + ext;
        case 4: case 5:
            if (y == 6) {
                uint16_t ea = EA();
                uint8_t v = RD(ea);
                WR(ea, zz == 4 ? inc8(z, v) : dec8(z, v));
                return px ? 23 : 11;
            }
            set_r(z, y, px, zz == 4 ? inc8(z, get_r(z, y, px)) : dec8(z, get_r(z, y, px)));
            return 4 + ext;
        case 6:
            if (y == 6) {
                uint16_t ea = EA();
                WR(ea, fetch(z, b));
                return px ? 19 : 10;
            }
            set_r(z, y, px, fetch(z, b));
            return 7 + ext;
        default: {
            uint8_t a = z->a, f = z->f;
            switch (y) {
            case 0: z->a = (uint8_t)(a << 1 | a >> 7); z->f = (uint8_t)((f & (FS | FZ | FP)) | (z->a & (FX | FY)) | (a >> 7)); break;
            case 1: z->a = (uint8_t)(a >> 1 | a << 7); z->f = (uint8_t)((f & (FS | FZ | FP)) | (z->a & (FX | FY)) | (a & 1)); break;
            case 2: z->a = (uint8_t)(a << 1 | (f & FC)); z->f = (uint8_t)((f & (FS | FZ | FP)) | (z->a & (FX | FY)) | (a >> 7)); break;
            case 3: z->a = (uint8_t)(a >> 1 | (f & FC) << 7); z->f = (uint8_t)((f & (FS | FZ | FP)) | (z->a & (FX | FY)) | (a & 1)); break;
            case 4: daa(z); break;
            case 5: z->a = (uint8_t)~a; z->f = (uint8_t)((f & (FS | FZ | FP | FC)) | FH | FN | (z->a & (FX | FY))); break;
            case 6: z->f = (uint8_t)((f & (FS | FZ | FP)) | FC | (a & (FX | FY))); break;
            default: z->f = (uint8_t)((f & (FS | FZ | FP)) | ((f & FC) ? FH : FC) | (a & (FX | FY))); break;
            }
            return 4;
        }
        }
    case 1:
        if (zz == 6 && y == 6) {
            z->halted = 1;
            z->pc--;
            return 4;
        }
        if (zz == 6) {
            uint16_t ea = EA();
            set_r(z, y, 0, RD(ea));
            return px ? 19 : 7;
        }
        if (y == 6) {
            uint16_t ea = EA();
            WR(ea, get_r(z, zz, 0));
            return px ? 19 : 7;
        }
        set_r(z, y, px, get_r(z, zz, px));
        return 4 + ext;
    case 2:
        if (zz == 6) {
            uint16_t ea = EA();
            alu(z, y, RD(ea));
            return px ? 19 : 7;
        }
        alu(z, y, get_r(z, zz, px));
        return 4 + ext;
    default:
        switch (zz) {
        case 0:
            if (cond(z, y)) {
                z->pc = pop(z, b);
                z->wz = z->pc;
                return 11;
            }
            return 5;
        case 1:
            if (!q) {
                uint16_t v = pop(z, b);
                if (p == 3) {
                    z->a = (uint8_t)(v >> 8);
                    z->f = (uint8_t)v;
                } else {
                    set_rp(z, p, px, v);
                }
                return 10 + ext;
            }
            switch (p) {
            case 0: z->pc = pop(z, b); z->wz = z->pc; return 10;
            case 1: {
                uint8_t t;
                t = z->b; z->b = z->b2; z->b2 = t;
                t = z->c; z->c = z->c2; z->c2 = t;
                t = z->d; z->d = z->d2; z->d2 = t;
                t = z->e; z->e = z->e2; z->e2 = t;
                t = z->h; z->h = z->h2; z->h2 = t;
                t = z->l; z->l = z->l2; z->l2 = t;
                return 4;
            }
            case 2: z->pc = xhl(z, px); return 4 + ext;
            default: z->sp = xhl(z, px); return 6 + ext;
            }
        case 2: {
            uint16_t a = fetch16(z, b);
            z->wz = a;
            if (cond(z, y)) z->pc = a;
            return 10;
        }
        case 3:
            switch (y) {
            case 0: z->pc = fetch16(z, b); z->wz = z->pc; return 10;
            case 1:
                if (px) {
                    int8_t d = (int8_t)fetch(z, b);
                    uint16_t ea = (uint16_t)(xhl(z, px) + d);
                    z->wz = ea;
                    return exec_cb(z, b, px, ea);
                }
                return exec_cb(z, b, 0, 0);
            case 2: {
                uint8_t n = fetch(z, b);
                b->out(b->ctx, (uint16_t)(n | z->a << 8), z->a);
                z->wz = (uint16_t)(((n + 1) & 0xFF) | z->a << 8);
                return 11;
            }
            case 3: {
                uint8_t n = fetch(z, b);
                uint16_t port = (uint16_t)(n | z->a << 8);
                z->a = b->in(b->ctx, port);
                z->wz = (uint16_t)(port + 1);
                return 11;
            }
            case 4: {
                uint16_t v = (uint16_t)(RD(z->sp) | RD(z->sp + 1) << 8);
                uint16_t h = xhl(z, px);
                WR(z->sp, h);
                WR(z->sp + 1, h >> 8);
                set_xhl(z, px, v);
                z->wz = v;
                return 19 + ext;
            }
            case 5: {
                uint8_t t = z->d; z->d = z->h; z->h = t;
                t = z->e; z->e = z->l; z->l = t;
                return 4;
            }
            case 6: z->iff1 = z->iff2 = 0; return 4;
            default: z->iff1 = z->iff2 = 1; z->ei_delay = 1; return 4;
            }
        case 4: {
            uint16_t a = fetch16(z, b);
            z->wz = a;
            if (cond(z, y)) {
                push(z, b, z->pc);
                z->pc = a;
                return 17;
            }
            return 10;
        }
        case 5:
            if (!q) {
                uint16_t v = p == 3 ? (uint16_t)(z->a << 8 | z->f) : rp(z, p, px);
                push(z, b, v);
                return 11 + ext;
            }
            switch (p) {
            case 0: {
                uint16_t a = fetch16(z, b);
                push(z, b, z->pc);
                z->pc = a;
                z->wz = a;
                return 17;
            }
            case 1: case 3: {
                /* a DD or FD after a prefix: the newer one wins */
                uint8_t o = fetch(z, b);
                inc_r(z);
                return 4 + exec(z, b, o, p == 1 ? 1 : 2);
            }
            default:
                return exec_ed(z, b);
            }
        case 6:
            alu(z, y, fetch(z, b));
            return 7;
        default:
            push(z, b, z->pc);
            z->pc = (uint16_t)(y * 8);
            z->wz = z->pc;
            return 11;
        }
    }
#undef EA
}

int cz80_step(cz80_t *z, const cz80_bus_t *b, bool int_line, bool nmi)
{
    if (nmi && !z->nmi_prev) z->nmi_pend = 1;
    z->nmi_prev = nmi;
    if (z->nmi_pend) {
        z->nmi_pend = 0;
        if (z->halted) {
            z->halted = 0;
            z->pc++;
        }
        z->iff1 = 0;
        inc_r(z);
        push(z, b, z->pc);
        z->pc = 0x66;
        return 11;
    }
    if (int_line && z->iff1 && !z->ei_delay) {
        if (z->halted) {
            z->halted = 0;
            z->pc++;
        }
        z->iff1 = z->iff2 = 0;
        inc_r(z);
        push(z, b, z->pc);
        if (z->im == 2) {
            uint16_t v = (uint16_t)(z->i << 8 | 0xFF);
            z->pc = (uint16_t)(RD(v) | RD(v + 1) << 8);
            z->wz = z->pc;
            return 19;
        }
        z->pc = 0x38;
        z->wz = z->pc;
        return 13;
    }
    z->ei_delay = 0;
    uint8_t op = fetch(z, b);
    inc_r(z);
    if (op == 0xDD || op == 0xFD) {
        uint8_t o = fetch(z, b);
        inc_r(z);
        return 4 + exec(z, b, o, op == 0xDD ? 1 : 2);
    }
    return exec(z, b, op, 0);
}
