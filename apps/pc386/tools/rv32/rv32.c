/*
 * P4OS - PC 386: how much an interpreter costs on the board's kind of CPU,
 * without the board. Runs a static RV32IMAFC program (tools/Makefile
 * makes it with ESP-IDF's own compiler and flags), counts its instructions
 * and follows the ESP32-P4's caches: 16 KB of L1 for code, 64 KB for data,
 * both of 64-byte lines, and 256 KB of L2 of 128-byte lines before the
 * PSRAM.
 *
 *   rv32 <elf> [arguments]
 *
 * It isn't the chip: cycles are an estimate (what each thing costs is in
 * C_*, set so that the DOS app's 8086 gives what the board measured).
 * ECALLs: a7 = 1 write(1, a0, a1), 2 the end, 3 the instructions so far
 * (a0, a1), 4 the estimated cycles and the time asleep, 10 sleep a0 microseconds,
 * 12 where the cycles since the last 12 went, by function, under the name a0; 5 open(a0, a1), 6 read, 7 lseek, 8 close, 9 write to a file.
 */
#include <fcntl.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define BASE 0x10000000u
#define SIZE (64u << 20)
#define C_JUMP 1                        /* a taken jump the predictor knows */
#define C_MISS 6                        /* one it doesn't */
#define C_L2 14                         /* a line from the L2 */
#ifndef C_PSRAM
#define C_PSRAM 110                     /* one from the PSRAM */
#endif

static uint8_t *M;
static uint32_t x[32], pc;
static union { float f; uint32_t u; } f[32];
static uint32_t *D;                     /* the instructions, expanded; 0: not seen */
static uint8_t *L;                      /* their length */
static uint64_t n_ins, n_l1i, n_l1d, n_l2, n_br, n_bad, n_load, n_use;
static double extra;
static uint64_t slept;                  /* cycles */
static float *P;                        /* the cycles by address, since the last report */
#define NOW() ((double)n_ins + (double)n_use + extra)

static void die(const char *s) { fprintf(stderr, "rv32: %s at %08x after %llu\n", s, pc, (unsigned long long)n_ins); exit(3); }

struct cache { int ways, sets, shift; uint32_t tag[4096]; uint32_t age[4096]; uint32_t t; };
static struct cache ci = { 4, 64, 6 }, cd = { 2, 512, 6 }, c2 = { 8, 256, 7 };
static inline int look(struct cache *c, uint32_t a)
{
    uint32_t l = a >> c->shift, s = l % (uint32_t)c->sets, b = s * (uint32_t)c->ways, old = b;
    c->t++;
    for (uint32_t i = b; i < b + (uint32_t)c->ways; i++) {
        if (c->tag[i] == l) { c->age[i] = c->t; return 1; }
        if (c->age[i] < c->age[old]) old = i;
    }
    c->tag[old] = l;
    c->age[old] = c->t;
    return 0;
}
static uint32_t li = ~0u, ld1 = ~0u;
static void miss(uint32_t a) { if (look(&c2, a)) extra += C_L2; else { extra += C_L2 + C_PSRAM; n_l2++; } }
static inline void fetch(uint32_t a) { if (a >> 6 != li) { li = a >> 6; if (!look(&ci, a)) { n_l1i++; miss(a); } } }
static inline void data(uint32_t a) { if (a >> 6 != ld1) { ld1 = a >> 6; if (!look(&cd, a)) { n_l1d++; miss(a); } } }

/* ---- where they go */
struct sym { uint32_t a; const char *s; double c; };
static struct sym *Y;
static int n_sym;
static int by_a(const void *a, const void *b) { uint32_t i = ((const struct sym *)a)->a, j = ((const struct sym *)b)->a; return i < j ? -1 : i > j; }
static int by_c(const void *a, const void *b) { double i = ((const struct sym *)a)->c, j = ((const struct sym *)b)->c; return i > j ? -1 : i < j; }
static void symbols(int fd, uint32_t so, int sn)
{
    for (int i = 0; i < sn; i++) {
        uint32_t h[10], g[10];
        pread(fd, h, 40, so + i * 40);
        if (h[1] != 2) continue;
        pread(fd, g, 40, so + h[6] * 40);
        uint32_t *t = malloc(h[5]);
        char *n = malloc(g[5]);
        pread(fd, t, h[5], h[4]);
        pread(fd, n, g[5], g[4]);
        Y = calloc(h[5] / 16 + 1, sizeof *Y);
        for (uint32_t *q = t; q < t + h[5] / 4; q += 4)
            if ((q[3] & 15) == 2 && q[2]) Y[n_sym++] = (struct sym){ q[1], n + q[0], 0 };
        free(t);
    }
    qsort(Y, (size_t)n_sym, sizeof *Y, by_a);
}
static void report(const char *name)
{
    static double c0;
    static uint64_t sl0, l20, i0, d0;
    double all = NOW() - c0, wall = all + (double)(slept - sl0);
    printf("== %s: %.1f M cycles in %.2f s, %.1f%% of the core; %llu lines of PSRAM, %llu L1 code, %llu L1 data\n", name, all / 1e6,
           wall / 360e6, 100 * all / wall, (unsigned long long)(n_l2 - l20), (unsigned long long)(n_l1i - i0), (unsigned long long)(n_l1d - d0));
    c0 = NOW(); sl0 = slept; l20 = n_l2; i0 = n_l1i; d0 = n_l1d;
    struct sym *z = malloc((size_t)(n_sym + 1) * sizeof *z);
    memcpy(z, Y, (size_t)n_sym * sizeof *z);
    for (uint32_t i = 0, k = 0; i < SIZE / 2; i++) {
        if (!P[i]) continue;
        while ((int)k + 1 < n_sym && z[k + 1].a <= BASE + i * 2) k++;
        z[k].c += P[i];
        P[i] = 0;
    }
    qsort(z, (size_t)n_sym, sizeof *z, by_c);
    for (int i = 0; i < 30 && i < n_sym; i++) printf("  %5.1f%% %9.2f M  %s\n", 100 * z[i].c / all, z[i].c / 1e6, z[i].s);
    free(z);
    fflush(stdout);
}

/* predictors: gshare for the branches, last target for JALR, a return stack */
static uint8_t bht[4096];
static uint32_t ght, btb[512], ras[8];
static int rp;

static inline uint8_t *at(uint32_t a, uint32_t n) { if (a - BASE > SIZE - n) { fprintf(stderr, "address %08x: ", a); die("bad access"); } return M + (a - BASE); }
#define R32(a) (*(uint32_t *)at(a, 4))

#define I_(im, rs, f3, rd, op) ((uint32_t)(im) << 20 | (uint32_t)(rs) << 15 | (f3) << 12 | (uint32_t)(rd) << 7 | (op))
#define S_(im, r2, r1, f3, op) (((uint32_t)(im) >> 5 & 127) << 25 | (uint32_t)(r2) << 20 | (uint32_t)(r1) << 15 | (f3) << 12 | ((uint32_t)(im) & 31) << 7 | (op))
#define R_(f7, r2, r1, f3, rd) ((uint32_t)(f7) << 25 | (uint32_t)(r2) << 20 | (uint32_t)(r1) << 15 | (f3) << 12 | (uint32_t)(rd) << 7 | 0x33)
static uint32_t jal_(int32_t i, int rd) { uint32_t u = (uint32_t)i; return (u >> 20 & 1) << 31 | (u >> 1 & 1023) << 21 | (u >> 11 & 1) << 20 | (u >> 12 & 255) << 12 | (uint32_t)rd << 7 | 0x6f; }
static uint32_t br_(int32_t i, int r1, int f3) { uint32_t u = (uint32_t)i; return (u >> 12 & 1) << 31 | (u >> 5 & 63) << 25 | (uint32_t)r1 << 15 | (uint32_t)f3 << 12 | (u >> 1 & 15) << 8 | (u >> 11 & 1) << 7 | 0x63; }

static uint32_t expand(uint32_t c)
{
    int rd = c >> 7 & 31, r2 = c >> 2 & 31, d_ = 8 + (c >> 2 & 7), s_ = 8 + (c >> 7 & 7);
    int32_t im = (int32_t)((c >> 12 & 1) << 5 | (c >> 2 & 31));
    if (im & 32) im -= 64;
    uint32_t lw = (c >> 10 & 7) << 3 | (c >> 6 & 1) << 2 | (c >> 5 & 1) << 6;
    int32_t j = (int32_t)((c >> 12 & 1) << 11 | (c >> 11 & 1) << 4 | (c >> 9 & 3) << 8 | (c >> 8 & 1) << 10 | (c >> 7 & 1) << 6 | (c >> 6 & 1) << 7 | (c >> 3 & 7) << 1 | (c >> 2 & 1) << 5);
    if (j & 0x800) j -= 0x1000;
    int32_t b = (int32_t)((c >> 12 & 1) << 8 | (c >> 10 & 3) << 3 | (c >> 5 & 3) << 6 | (c >> 3 & 3) << 1 | (c >> 2 & 1) << 5);
    if (b & 0x100) b -= 0x200;
    uint32_t sp = (c >> 12 & 1) << 5 | (c >> 4 & 7) << 2 | (c >> 2 & 3) << 6, ss = (c >> 9 & 15) << 2 | (c >> 7 & 3) << 6;
    switch ((c & 3) << 3 | (c >> 13 & 7)) {
    case 0: { uint32_t i = (c >> 11 & 3) << 4 | (c >> 7 & 15) << 6 | (c >> 6 & 1) << 2 | (c >> 5 & 1) << 3; if (!i) break; return I_(i, 2, 0, d_, 0x13); }
    case 2: return I_(lw, s_, 2, d_, 0x03);
    case 3: return I_(lw, s_, 2, d_, 0x07);
    case 6: return S_(lw, d_, s_, 2, 0x23);
    case 7: return S_(lw, d_, s_, 2, 0x27);
    case 8: return I_(im & 0xfff, rd, 0, rd, 0x13);
    case 9: return jal_(j, 1);
    case 10: return I_(im & 0xfff, 0, 0, rd, 0x13);
    case 11:
        if (rd == 2) {
            int32_t i = (int32_t)((c >> 12 & 1) << 9 | (c >> 6 & 1) << 4 | (c >> 5 & 1) << 6 | (c >> 3 & 3) << 7 | (c >> 2 & 1) << 5);
            if (i & 0x200) i -= 0x400;
            return I_(i & 0xfff, 2, 0, 2, 0x13);
        }
        return (uint32_t)im << 12 | (uint32_t)rd << 7 | 0x37;
    case 12:
        switch (c >> 10 & 3) {
        case 0: return I_(im & 31, s_, 5, s_, 0x13);
        case 1: return I_((im & 31) | 0x400, s_, 5, s_, 0x13);
        case 2: return I_(im & 0xfff, s_, 7, s_, 0x13);
        default:
            switch (c >> 5 & 3) {
            case 0: return R_(0x20, d_, s_, 0, s_);
            case 1: return R_(0, d_, s_, 4, s_);
            case 2: return R_(0, d_, s_, 6, s_);
            default: return R_(0, d_, s_, 7, s_);
            }
        }
    case 13: return jal_(j, 0);
    case 14: return br_(b, s_, 0);
    case 15: return br_(b, s_, 1);
    case 16: return I_(im & 31, rd, 1, rd, 0x13);
    case 18: return I_(sp, 2, 2, rd, 0x03);
    case 19: return I_(sp, 2, 2, rd, 0x07);
    case 20:
        if (!(c >> 12 & 1)) return r2 ? R_(0, r2, 0, 0, rd) : I_(0, rd, 0, 0, 0x67);
        if (!r2) return rd ? I_(0, rd, 0, 1, 0x67) : 0x00100073;
        return R_(0, r2, rd, 0, rd);
    case 22: return S_(ss, r2, 2, 2, 0x23);
    case 23: return S_(ss, r2, 2, 2, 0x27);
    default: break;
    }
    die("unknown compressed instruction");
    return 0;
}

static uint32_t to_int(float v, int sg)
{
    if (isnan(v)) return sg ? 0x7fffffff : 0xffffffffu;
    if (sg) return v >= 2147483648.f ? 0x7fffffff : v < -2147483648.f ? 0x80000000u : (uint32_t)(int32_t)v;
    return v >= 4294967296.f ? 0xffffffffu : v <= -1 ? 0 : (uint32_t)v;
}
static float rnd(float v, int rm) { return rm == 1 ? truncf(v) : rm == 2 ? floorf(v) : rm == 3 ? ceilf(v) : rm == 4 ? roundf(v) : rintf(v); }

static void run(void)
{
    uint32_t last_rd = 0, last_k = 0;
    double at_ = 0;
    for (;;) {
        uint32_t k = (pc - BASE) >> 1;
        if (k >= SIZE / 2) die("jump outside");
        uint32_t i = D[k];
        fetch(pc);
        if (!i) {
            uint32_t w = *(uint32_t *)(M + (pc - BASE));
            if ((w & 3) == 3) { i = w; L[k] = 4; } else { i = expand(w & 0xffff); L[k] = 2; }
            D[k] = i;
        }
        uint32_t nx = pc + L[k], rd = i >> 7 & 31, f3 = i >> 12 & 7, a = x[i >> 15 & 31], b = x[i >> 20 & 31], v;
        int32_t im = (int32_t)i >> 20;
        { double c = NOW(); P[last_k] += (float)(c - at_); at_ = c; last_k = k; }
        n_ins++;
        if (last_rd) {                  /* the result of a load, used by the next one */
            uint32_t op = i & 0x7f;
            if ((i >> 15 & 31) == last_rd || ((op == 0x33 || op == 0x63 || op == 0x23) && (i >> 20 & 31) == last_rd)) n_use++;
            last_rd = 0;
        }
        switch (i >> 2 & 31) {
        case 0x00: {                    /* loads */
            uint32_t ad = a + (uint32_t)im;
            data(ad);
            n_load++;
            uint8_t *p = at(ad, 4);
            v = f3 == 0 ? (uint32_t)(int8_t)*p : f3 == 1 ? (uint32_t)*(int16_t *)p : f3 == 2 ? *(uint32_t *)p : f3 == 4 ? *p : *(uint16_t *)p;
            last_rd = rd;
            break;
        }
        case 0x08: {
            uint32_t ad = a + (((uint32_t)((int32_t)i >> 25) << 5) | rd);
            data(ad);
            uint8_t *p = at(ad, 4);
            if (f3 == 0) *p = (uint8_t)b; else if (f3 == 1) *(uint16_t *)p = (uint16_t)b; else *(uint32_t *)p = b;
            pc = nx;
            continue;
        }
        case 0x01: data(a + (uint32_t)im); f[rd].u = R32(a + (uint32_t)im); pc = nx; continue;
        case 0x09: { uint32_t ad = a + (((uint32_t)((int32_t)i >> 25) << 5) | rd); data(ad); R32(ad) = f[i >> 20 & 31].u; pc = nx; continue; }
        case 0x03: pc = nx; continue;   /* FENCE */
        case 0x04:
            switch (f3) {
            case 0: v = a + (uint32_t)im; break;
            case 1: v = a << (im & 31); break;
            case 2: v = (int32_t)a < im; break;
            case 3: v = a < (uint32_t)im; break;
            case 4: v = a ^ (uint32_t)im; break;
            case 5: v = i >> 30 & 1 ? (uint32_t)((int32_t)a >> (im & 31)) : a >> (im & 31); break;
            case 6: v = a | (uint32_t)im; break;
            default: v = a & (uint32_t)im; break;
            }
            break;
        case 0x0c:
            if (i >> 25 == 1) {
                switch (f3) {
                case 0: v = a * b; break;
                case 1: v = (uint32_t)((int64_t)(int32_t)a * (int32_t)b >> 32); break;
                case 2: v = (uint32_t)((int64_t)(int32_t)a * (int64_t)(uint64_t)b >> 32); break;
                case 3: v = (uint32_t)((uint64_t)a * b >> 32); break;
                case 4: v = !b ? ~0u : a == 0x80000000u && b == ~0u ? a : (uint32_t)((int32_t)a / (int32_t)b); extra += 20; break;
                case 5: v = !b ? ~0u : a / b; extra += 20; break;
                case 6: v = !b ? a : a == 0x80000000u && b == ~0u ? 0 : (uint32_t)((int32_t)a % (int32_t)b); extra += 20; break;
                default: v = !b ? a : a % b; extra += 20; break;
                }
                break;
            }
            switch (f3) {
            case 0: v = i >> 30 & 1 ? a - b : a + b; break;
            case 1: v = a << (b & 31); break;
            case 2: v = (int32_t)a < (int32_t)b; break;
            case 3: v = a < b; break;
            case 4: v = a ^ b; break;
            case 5: v = i >> 30 & 1 ? (uint32_t)((int32_t)a >> (b & 31)) : a >> (b & 31); break;
            case 6: v = a | b; break;
            default: v = a & b; break;
            }
            break;
        case 0x0d: v = i & 0xfffff000u; break;
        case 0x05: v = pc + (i & 0xfffff000u); break;
        case 0x18: {
            int t = f3 == 0 ? a == b : f3 == 1 ? a != b : f3 == 4 ? (int32_t)a < (int32_t)b : f3 == 5 ? (int32_t)a >= (int32_t)b : f3 == 6 ? a < b : a >= b;
            uint8_t *h = &bht[(pc >> 1 ^ ght) & 4095];
            n_br++;
            if ((*h >= 2) != t) { n_bad++; extra += C_MISS; } else if (t) extra += C_JUMP;
            if (t) { if (*h < 3) ++*h; } else if (*h) --*h;
            ght = ght << 1 | (uint32_t)t;
            if (t) nx = pc + ((uint32_t)((int32_t)i >> 31) << 12 | (i >> 7 & 1) << 11 | (i >> 25 & 63) << 5 | (i >> 8 & 15) << 1);
            pc = nx;
            continue;
        }
        case 0x1b:
            v = nx;
            nx = pc + ((uint32_t)((int32_t)i >> 31) << 20 | (i & 0xff000) | (i >> 20 & 1) << 11 | (i >> 21 & 1023) << 1);
            if (rd == 1) ras[rp++ & 7] = v;
            extra += C_JUMP;
            break;
        case 0x19: {
            v = nx;
            nx = (a + (uint32_t)im) & ~1u;
            uint32_t g = (i >> 15 & 31) == 1 && !rd ? ras[--rp & 7] : btb[pc >> 1 & 511];
            n_br++;
            if (g != nx) { n_bad++; extra += C_MISS; } else extra += C_JUMP;
            btb[pc >> 1 & 511] = nx;
            if (rd == 1) ras[rp++ & 7] = v;
            break;
        }
        case 0x0b: {                    /* atomics, with one core */
            uint32_t o = i >> 27, m = R32(a);
            data(a);
            if (o == 3) { R32(a) = b; v = 0; break; }
            v = m;
            if (o == 2) break;
            R32(a) = o == 0 ? m + b : o == 1 ? b : o == 4 ? m ^ b : o == 8 ? m | b : o == 12 ? m & b : o == 16 ? ((int32_t)m < (int32_t)b ? m : b) : o == 20 ? ((int32_t)m > (int32_t)b ? m : b) : o == 24 ? (m < b ? m : b) : (m > b ? m : b);
            break;
        }
        case 0x10: case 0x11: case 0x12: case 0x13: {
            float p = f[i >> 15 & 31].f, q = f[i >> 20 & 31].f, r = f[i >> 27].f;
            int o = i >> 2 & 3;
            f[rd].f = o == 0 ? fmaf(p, q, r) : o == 1 ? fmaf(p, q, -r) : o == 2 ? fmaf(-p, q, r) : fmaf(-p, q, -r);
            pc = nx;
            continue;
        }
        case 0x14: {
            float p = f[i >> 15 & 31].f, q = f[i >> 20 & 31].f;
            uint32_t pu = f[i >> 15 & 31].u, qu = f[i >> 20 & 31].u;
            switch (i >> 25) {
            case 0x00: f[rd].f = p + q; pc = nx; continue;
            case 0x04: f[rd].f = p - q; pc = nx; continue;
            case 0x08: f[rd].f = p * q; pc = nx; continue;
            case 0x0c: f[rd].f = p / q; extra += 15; pc = nx; continue;
            case 0x2c: f[rd].f = sqrtf(p); extra += 15; pc = nx; continue;
            case 0x10: f[rd].u = (pu & 0x7fffffff) | ((f3 == 0 ? qu : f3 == 1 ? ~qu : pu ^ qu) & 0x80000000u); pc = nx; continue;
            case 0x14: f[rd].f = f3 ? fmaxf(p, q) : fminf(p, q); pc = nx; continue;
            case 0x50: v = f3 == 0 ? p <= q : f3 == 1 ? p < q : p == q; break;
            case 0x60: v = to_int(rnd(p, (int)f3), !(i >> 20 & 1)); break;
            case 0x68: f[rd].f = i >> 20 & 1 ? (float)a : (float)(int32_t)a; pc = nx; continue;
            case 0x70: if (f3) die("FCLASS"); v = pu; break;
            case 0x78: f[rd].u = a; pc = nx; continue;
            default: die("unknown FP instruction"); v = 0;
            }
            break;
        }
        case 0x1c:
            v = 0;
            if (f3) { if (rd == 0) { pc = nx; continue; } break; }
            if (i != 0x73) die("EBREAK");
            switch (x[17]) {
            case 1: fwrite(at(x[10], x[11]), 1, x[11], stdout); fflush(stdout); break;
            case 2: return;
            case 3: x[10] = (uint32_t)n_ins; x[11] = (uint32_t)(n_ins >> 32); break;
            case 4: { uint64_t c = n_ins + n_use + (uint64_t)extra + slept; x[10] = (uint32_t)c; x[11] = (uint32_t)(c >> 32); break; }
            case 5: x[10] = (uint32_t)open((char *)at(x[10], 1), x[11] ? O_RDWR : O_RDONLY); break;
            case 6: x[10] = (uint32_t)read((int)x[10], at(x[11], x[12]), x[12]); break;
            case 7: x[10] = (uint32_t)lseek((int)x[10], (int32_t)x[11], (int)x[12]); break;
            case 8: x[10] = (uint32_t)close((int)x[10]); break;
            case 9: x[10] = (uint32_t)write((int)x[10], at(x[11], x[12]), x[12]); break;
            case 10: slept += (uint64_t)x[10] * 360; break;
            case 12: report((char *)at(x[10], 1)); break;
            default: die("unknown ECALL");
            }
            pc = nx;
            continue;
        default: die("unknown instruction"); v = 0;
        }
        if (rd) x[rd] = v;
        pc = nx;
    }
}

int main(int argc, char **argv)
{
    static uint8_t h[1 << 16];
    int fd = argc > 1 ? open(argv[1], O_RDONLY) : -1;
    if (fd < 0 || pread(fd, h, sizeof h, 0) < 52) { fprintf(stderr, "rv32 <elf> [arguments]\n"); return 1; }
    M = calloc(1, SIZE + 16);
    D = calloc(SIZE / 2, 4);
    L = calloc(SIZE / 2, 1);
    P = calloc(SIZE / 2, sizeof *P);
    symbols(fd, *(uint32_t *)(h + 32), *(uint16_t *)(h + 48));
    uint32_t po = *(uint32_t *)(h + 28), n = *(uint16_t *)(h + 44);
    for (uint32_t i = 0; i < n; i++) {
        uint32_t *p = (uint32_t *)(h + po + i * 32);
        if (p[0] == 1) pread(fd, at(p[2], p[5]), p[4], p[1]);
    }
    close(fd);
    pc = *(uint32_t *)(h + 24);
    /* the arguments, on top of the stack */
    uint32_t sp = BASE + SIZE - 4096, s = sp;
    for (int i = 1; i < argc; i++) {
        R32(sp + (uint32_t)(i - 1) * 4) = s + 1024;
        strcpy((char *)at(s + 1024, 1), argv[i]);
        s += (uint32_t)strlen(argv[i]) + 1;
    }
    x[10] = (uint32_t)argc - 1;
    x[11] = sp;
    x[2] = sp - 64;
    run();
    double c = (double)n_ins + (double)n_use + extra;
    printf("rv32: %.1f M instructions, %.1f M cycles estimated; per 1000: %.1f L1 code, %.1f L1 data, %.2f PSRAM; "
           "%.1f%% of the jumps missed\n", (double)n_ins / 1e6, c / 1e6, 1e3 * (double)n_l1i / (double)n_ins,
           1e3 * (double)n_l1d / (double)n_ins, 1e3 * (double)n_l2 / (double)n_ins, 100.0 * (double)n_bad / (double)n_br);
    return (int)x[10];
}
