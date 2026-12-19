/*
 * P4OS - Atari ST: what the core (core/, esp32ste and Musashi) asks of the
 * app. core/st_core_port.h sends its malloc, calloc and realloc here, so
 * its memory (the lines' colour records, a disk's tracks, the sound's
 * buffers) comes from the PSRAM; and its log lines to the app's log. And
 * the size of the card, for GEMDOS's drive C:.
 */
#include "ats.h"

#include "aos_hal.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
#include "esp_heap_caps.h"
#endif

void *ats_psram(size_t n)
{
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
    return heap_caps_malloc(n ? n : 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return malloc(n ? n : 1);
#endif
}

void *ats_core_alloc(size_t n)
{
    return ats_psram(n);
}

void *ats_core_calloc(size_t n, size_t size)
{
    size_t t = n * size;
    if (size && t / size != n) return NULL;
    void *p = ats_psram(t);
    if (p) memset(p, 0, t ? t : 1);
    return p;
}

void *ats_core_realloc(void *p, size_t n)
{
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
    return heap_caps_realloc(p, n ? n : 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return realloc(p, n ? n : 1);
#endif
}

void ats_core_log(const char *fmt, ...)
{
    char line[200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    aos_hal_log(ATS_TAG, "%s", line);
}

#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
/* libgcc's bit counting, which the core's __builtin_ctz and
 * __builtin_popcount become on a RISC-V without the bit instructions: the
 * firmware's table does not lend them, so the app has its own */
int __clzsi2(unsigned int a);
int __ctzsi2(unsigned int a);
int __popcountsi2(unsigned int a);
int __popcountdi2(unsigned long long a);

int __clzsi2(unsigned int a)
{
    int n = 0;
    if (!a) return 32;
    while (!(a & 0x80000000u)) {
        a <<= 1;
        n++;
    }
    return n;
}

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

/* The core's clock_gettime (core/st_core_port.h): the microsecond clock,
 * since the board started (the IKBD's own clock reads time() for the
 * date; this times the floppy's writes) */
int ats_core_clock_gettime(int clock, struct timespec *ts);
int ats_core_clock_gettime(int clock, struct timespec *ts)
{
    (void)clock;
    uint64_t us = aos_hal_uptime_us();
    ts->tv_sec = (time_t)(uint32_t)(us / 1000000u);
    ts->tv_nsec = (long)(us % 1000000u) * 1000;
    return 0;
}

/* The card's size and free space, for drive C: (GEMDOS's Dfree; the
 * core's st_host_disk_free, core/st_core_port.h) */
bool ats_core_disk_free(const char *path, uint64_t *total, uint64_t *free_bytes);
bool ats_core_disk_free(const char *path, uint64_t *total, uint64_t *free_bytes)
{
    (void)path;
    return aos_hal_sd_usage(total, free_bytes);
}
