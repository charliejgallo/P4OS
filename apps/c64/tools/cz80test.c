/*
 * P4OS - Commodore 64: the Z80 (main/cz80.c) against a CP/M program on the
 * Mac, with the two BDOS calls the Z80 exercisers use (2: a character, 9:
 * a string). For Frank Cringle's ZEXDOC and ZEXALL, which are not in the
 * repository:
 *
 *   cc -O2 -I apps/c64/main -o cz80test apps/c64/tools/cz80test.c apps/c64/main/cz80.c
 *   ./cz80test zexdoc.com
 */
#include "cz80.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static uint8_t mem[65536];

static uint8_t rd(void *c, uint16_t a) { (void)c; return mem[a]; }
static void wr(void *c, uint16_t a, uint8_t v) { (void)c; mem[a] = v; }
static uint8_t in(void *c, uint16_t p) { (void)c; (void)p; return 0xFF; }
static void out(void *c, uint16_t p, uint8_t v) { (void)c; (void)p; (void)v; }

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s program.com\n", argv[0]);
        return 2;
    }
    FILE *f = fopen(argv[1], "rb");
    if (!f) return 1;
    size_t n = fread(mem + 0x100, 1, 0xFE00, f);
    fclose(f);
    (void)n;
    mem[0] = 0x76;                              /* the warm boot: HALT here */
    mem[5] = 0xC9;                              /* the BDOS: RET, caught below */
    mem[6] = 0x00;
    mem[7] = 0xF0;                              /* the top of the TPA */
    cz80_t z;
    cz80_reset(&z);
    z.pc = 0x100;
    z.sp = 0xF000;
    cz80_bus_t bus = { NULL, rd, wr, in, out };
    unsigned long long t = 0;
    clock_t c0 = clock();
    for (;;) {
        if (z.pc == 0x0000) break;
        if (z.pc == 0x0005) {
            if (z.c == 2) putchar(z.e);
            else if (z.c == 9)
                for (uint16_t a = (uint16_t)(z.d << 8 | z.e); mem[a] != '$'; a++) putchar(mem[a]);
            fflush(stdout);
        }
        t += (unsigned)cz80_step(&z, &bus, false, false);
    }
    double s = (double)(clock() - c0) / CLOCKS_PER_SEC;
    printf("\n%llu T-states in %.1f s (%.0f MHz)\n", t, s, t / s / 1e6);
    return 0;
}
