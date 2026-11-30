/*
 * P4OS - Mensajes: three of libgcc's helpers the firmware does not lend.
 *
 * libopus's fixed-point decoder (opus/) makes the board's GCC call
 * __ashrdi3 (a 64-bit arithmetic shift right by a variable: SILK's
 * silk_RSHIFT64) and __clzsi2 (count leading zeros: the range coder's
 * EC_ILOG; the P4's core has no Zbb instruction for it). Neither is in
 * aos_symbols.c, and tools/build_apps.sh refuses a .so that needs a symbol
 * outside the table. libwebp's decoder (webp/) adds __bswapsi2 (its
 * __builtin_bswap32, the byte order of its bit reader). So they are here,
 * written in 32-bit operations only
 * (a 64-bit shift here would call itself). The simulator links the
 * compiler's own.
 */
#if defined(__riscv) && !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN) && !defined(MJ_HOST)

#include <stdint.h>

long long __ashrdi3(long long a, int b);
int __clzsi2(unsigned int a);
uint32_t __bswapsi2(uint32_t a);

uint32_t __bswapsi2(uint32_t a)
{
    return (a >> 24) | ((a >> 8) & 0xFF00u) | ((a << 8) & 0xFF0000u) | (a << 24);
}

long long __ashrdi3(long long a, int b)
{
    uint32_t lo = (uint32_t)(unsigned long long)a, hi = (uint32_t)((unsigned long long)a >> 32);
    int32_t shi = (int32_t)hi;
    b &= 63;
    if (b == 0) return a;
    if (b >= 32) {
        lo = (uint32_t)(shi >> (b - 32));
        hi = (uint32_t)(shi >> 31);
    } else {
        lo = (lo >> b) | (hi << (32 - b));
        hi = (uint32_t)(shi >> b);
    }
    return (long long)(((unsigned long long)hi << 32) | lo);
}

int __clzsi2(unsigned int a)
{
    int n = 0;
    if (!a) return 32;
    if (!(a & 0xFFFF0000u)) { n += 16; a <<= 16; }
    if (!(a & 0xFF000000u)) { n += 8; a <<= 8; }
    if (!(a & 0xF0000000u)) { n += 4; a <<= 4; }
    if (!(a & 0xC0000000u)) { n += 2; a <<= 2; }
    if (!(a & 0x80000000u)) { n += 1; }
    return n;
}

#endif
