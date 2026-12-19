/* xt_ipprof.c: xthost built with -DXT_IPPROF and this file samples every
 * 1024th instruction's CS:IP (and its first bytes); XT_IPPROF=<file> writes
 * them at the end, most frequent first. For finding the guest's hot code:
 *   cc -O2 -DXT_IPPROF -I apps/dos/main apps/dos/tools/xthost.c apps/dos/main/xt_*.c apps/dos/tools/xt_ipprof.c
 */
#include "xt.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define N 65536
static struct { uint32_t key, n; uint8_t pm, op, b1, b2; } H[N];
static int on;
void xt_ipprof(xt_t *m, uint32_t ip)
{
    if (!on) { on = getenv("XT_IPPROF") ? 1 : -1; }
    if (on < 0) return;
    uint32_t key = (uint32_t)m->s[XS_CS] << 16 | (ip & 0xFFFF);
    uint32_t h = (key * 2654435761u) >> 16;
    while (H[h].n && H[h].key != key) h = (h + 1) & (N - 1);
    H[h].key = key; H[h].n++; H[h].pm = m->pm;
    uint32_t a = m->base[XS_CS] + (ip & 0xFFFF); H[h].op = xt_rb(m, a & 0xFFFFFF); H[h].b1 = xt_rb(m, (a+1) & 0xFFFFFF); H[h].b2 = xt_rb(m, (a+2) & 0xFFFFFF);
}
static int cmp(const void *a, const void *b) { return (int)(((const typeof(H[0]) *)b)->n) - (int)(((const typeof(H[0]) *)a)->n); }
__attribute__((destructor)) static void dump(void)
{
    if (on <= 0) return;
    qsort(H, N, sizeof H[0], cmp);
    uint64_t t = 0; for (int i = 0; i < N; i++) t += H[i].n;
    FILE *f = fopen(getenv("XT_IPPROF"), "w");
    for (int i = 0; i < N && H[i].n; i++) fprintf(f, "%u %s %04X:%04X %02X %02X %02X\n", H[i].n, H[i].pm ? "pm" : "rm", H[i].key >> 16, H[i].key & 0xFFFF, H[i].op, H[i].b1, H[i].b2);
    fclose(f);
    fprintf(stderr, "ipprof: %llu samples\n", (unsigned long long)t);
}
