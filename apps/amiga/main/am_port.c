/*
 * P4OS - Amiga: what the core (core/, esp32ami and Musashi) asks of the
 * app. core/am_core_port.h sends its malloc, calloc and realloc here, so
 * its memory (the chip and slow RAM, the ROMs' working copies, Musashi's
 * tables, the picture's line records, a disk's image) comes from the
 * PSRAM; and its log lines to the app's log.
 */
#include "am.h"

#include "aos_hal.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
#include "esp_heap_caps.h"
#endif

void *am_psram(size_t n)
{
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
    return heap_caps_malloc(n ? n : 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return malloc(n ? n : 1);
#endif
}

void *am_core_alloc(size_t n)
{
    return am_psram(n);
}

void *am_core_calloc(size_t n, size_t size)
{
    size_t t = n * size;
    if (size && t / size != n) return NULL;
    void *p = am_psram(t);
    if (p) memset(p, 0, t ? t : 1);
    return p;
}

void *am_core_realloc(void *p, size_t n)
{
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
    return heap_caps_realloc(p, n ? n : 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return realloc(p, n ? n : 1);
#endif
}

void am_core_log(const char *fmt, ...)
{
    char line[200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    aos_hal_log(AM_TAG, "%s", line);
}

#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
/* libgcc's bit counting, which the core's __builtin_ctz and
 * __builtin_popcount become on a RISC-V without the bit instructions: the
 * firmware's table does not lend them, so the app has its own */
int __ctzsi2(unsigned int a);
int __popcountsi2(unsigned int a);
int __popcountdi2(unsigned long long a);

int __ctzsi2(unsigned int a)
{
    int n = 0;
    if (!a) return 32;
    while (!(a & 1)) {
        a >>= 1;
        n++;
    }
    return n;
}

int __popcountsi2(unsigned int a)
{
    a = a - ((a >> 1) & 0x55555555u);
    a = (a & 0x33333333u) + ((a >> 2) & 0x33333333u);
    return (int)((((a + (a >> 4)) & 0x0F0F0F0Fu) * 0x01010101u) >> 24);
}

int __popcountdi2(unsigned long long a)
{
    return __popcountsi2((unsigned int)a) + __popcountsi2((unsigned int)(a >> 32));
}
#endif

#if defined(AOS_SIM) || defined(AOS_SIM_BUILTIN)
/* the core's host build stops on a watched write (its AMI_WATCH, a
 * debugging aid of esp32ami's desktop build); here it is never asked */
void ami_host_watch_hit(uint32_t addr, int bytes, uint32_t value);
void ami_host_watch_hit(uint32_t addr, int bytes, uint32_t value)
{
    (void)addr;
    (void)bytes;
    (void)value;
}
#endif
