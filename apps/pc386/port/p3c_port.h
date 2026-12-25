/*
 * P4OS - PC 386: what Tiny386 stands on here.
 *
 * Every file of core/ is compiled through a file of this folder that
 * includes this header first, so that the core stays as it is upstream:
 *
 *   - its global names get a prefix (p3c_names.h): the simulator links
 *     every app into one program;
 *   - they are hidden: inside the .so a call goes straight and not through
 *     the PLT, a global is reached from the PC and not through the GOT;
 *   - malloc and the rest are the PC's own (p3c_plat.c): PSRAM, and all of
 *     it goes when the PC is switched off, which upstream never does;
 *   - FILE and the f* calls are p3c_file_t: read() and write() by blocks,
 *     with reading ahead and writes gathered, since the card gives a tenth
 *     of its speed to small ones;
 *   - printing goes to the log (a few lines), exit(), abort() and assert()
 *     switch the PC off and say why, instead of taking the board down;
 *   - the clock stops while the PC is paused.
 */
#pragma once

#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#if defined(__clang__)
#pragma clang diagnostic ignored "-Weverything"
#endif

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <math.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#if defined(__GNUC__) && !defined(__APPLE__)
#pragma GCC visibility push(hidden)
#endif

#include "p3c_names.h"

/* ---- memory */
void *p3c_malloc(size_t n);
void *p3c_calloc(size_t n, size_t s);
void *p3c_realloc(void *p, size_t n);
void  p3c_free(void *p);
char *p3c_strdup(const char *s);
#undef malloc
#undef calloc
#undef realloc
#undef free
#undef strdup
#define malloc  p3c_malloc
#define calloc  p3c_calloc
#define realloc p3c_realloc
#define free    p3c_free
#define strdup  p3c_strdup

/* ---- files */
typedef struct p3c_file p3c_file_t;
p3c_file_t *p3c_fopen(const char *path, const char *mode);
int     p3c_fclose(p3c_file_t *f);
size_t  p3c_fread(void *b, size_t s, size_t n, p3c_file_t *f);
size_t  p3c_fwrite(const void *b, size_t s, size_t n, p3c_file_t *f);
int     p3c_fseek(p3c_file_t *f, int64_t o, int wh);
int64_t p3c_ftell(p3c_file_t *f);
#undef FILE
#undef fopen
#undef fclose
#undef fread
#undef fwrite
#undef fseek
#undef fseeko
#undef ftell
#undef ftello
#define FILE   p3c_file_t
#define fopen  p3c_fopen
#define fclose p3c_fclose
#define fread  p3c_fread
#define fwrite p3c_fwrite
#define fseek  p3c_fseek
#define fseeko p3c_fseek
#define ftell  p3c_ftell
#define ftello p3c_ftell

/* ---- words */
void p3c_say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void p3c_die(const char *fmt, ...) __attribute__((format(printf, 1, 2), noreturn));
int  p3c_putchar(int c);
#undef printf
#undef fprintf
#undef perror
#undef putchar
#undef abort
#undef exit
#define printf(...)      p3c_say(__VA_ARGS__)
#define fprintf(f, ...)  p3c_say(__VA_ARGS__)
#define perror(s)        p3c_say("%s: %s\n", (s), strerror(errno))
#define putchar(c)       p3c_putchar(c)
#define abort()          p3c_die("abort at %s:%d", __FILE_NAME__, __LINE__)
#define exit(n)          p3c_die("exit(%d) at %s:%d", (n), __FILE_NAME__, __LINE__)
/* the core's files include <assert.h> again, which declares and defines all
 * of it again: what assert() calls is ours, by another name */
#undef __assert
#define __assert_func p3c_assert_func   /* newlib  */
#define __assert_rtn  p3c_assert_rtn    /* the Mac */
void p3c_assert_func(const char *file, int line, const char *fn, const char *e) __attribute__((noreturn));
void p3c_assert_rtn(const char *fn, const char *file, int line, const char *e) __attribute__((noreturn));

/* ---- time */
uint64_t p3c_now_us(void);
int p3c_clock_gettime(int id, struct timespec *t);
#undef clock_gettime
#undef gmtime_r
#undef usleep
#define clock_gettime(id, t) p3c_clock_gettime(0, (t))
#define gmtime_r(t, tm)      localtime_r((t), (tm))     /* the PC's clock tells the local time */
#define usleep(n)            ((void)0)

/* ---- what the firmware's table lacks of libm (p3c_math.c), in double */
double p3c_sin(double x);
double p3c_cos(double x);
double p3c_tan(double x);
double p3c_atan2(double y, double x);
double p3c_log2(double x);
double p3c_pow(double x, double y);
double p3c_sqrt(double x);
double p3c_floor(double x);
double p3c_ceil(double x);
double p3c_trunc(double x);
double p3c_nearbyint(double x);
double p3c_frexp(double x, int *e);
void   p3c_sincos(double x, double *s, double *c);
double p3c_log10(double x);
int    p3c_rand(void);
#undef sin
#undef sincos
#undef log10
#undef rand
#undef cos
#undef tan
#undef atan2
#undef log2
#undef pow
#undef sqrt
#undef floor
#undef ceil
#undef trunc
#undef nearbyint
#undef frexp
#undef fabs
#undef copysign
#define sin       p3c_sin
#define cos       p3c_cos
#define tan       p3c_tan
#define atan2     p3c_atan2
#define log2      p3c_log2
#define pow       p3c_pow
#define sqrt      p3c_sqrt
#define sincos    p3c_sincos
#define log10     p3c_log10
#define rand      p3c_rand
#define floor     p3c_floor
#define ceil      p3c_ceil
#define trunc     p3c_trunc
#define nearbyint p3c_nearbyint
#define frexp     p3c_frexp
#define fabs      __builtin_fabs
#define copysign  __builtin_copysign

/* ---- how the core is built */
#define BPP 16                          /* RGB565, the panel's */
extern volatile uint8_t p3c_vga_touched;        /* p3c_draw(): is it worth looking? */
#define VGA_TOUCHED() __atomic_store_n(&p3c_vga_touched, 1, __ATOMIC_RELEASE)
/* the 4 KB pieces of the video memory written since they were last drawn:
 * set after the write, asked for before the drawing */
#define VGA_DIRTY_N 256
extern volatile uint8_t p3c_vga_dirty[VGA_DIRTY_N];
#define VGA_DIRTY(a) __atomic_store_n(&p3c_vga_dirty[(a) >> 12 & (VGA_DIRTY_N - 1)], 1, __ATOMIC_RELEASE)
bool p3c_vga_dirty_take(uint8_t *to);           /* false: all of it, whatever they say */
#define VGA_DIRTY_TAKE(to) p3c_vga_dirty_take(to)
#define VGA_STORE_CHANGED               /* the 16-colour modes: only what changed is stored */
#define I386_ENABLE_FPU
#define USE_FMOPL
#define USE_FAST                        /* the quicker interpreter (core/fast) */
#define FAST_PD                         /* and its decoded blocks */
extern size_t p3c_pd_size;              /* their memory, set before the PC goes on */
#define FAST_PD_SIZE p3c_pd_size
#ifndef PC_STEP_COUNT
#define P3C_STEP 2048
#endif
#ifndef P3C_STEP_FAST
#define P3C_STEP_FAST 512              /* while the guest's timer is a quick one */
#endif
