/*
 * P4OS - ScummVM: the C library functions ScummVM calls that the
 * firmware's table (components/aos_dynapp/aos_symbols.c) does not lend
 * (board only). Local to each module, as everything in it but
 * svm_module_api.
 *
 * The double-precision maths: the table has libgcc's double arithmetic and
 * the float functions, not libm's double ones. What must be exact (floor,
 * ceil, round, trunc, fmod, modf, sqrt) is done in double here; the
 * transcendental ones go through their float versions, which is what the
 * engines need them for (the OPL synthesizers' tables, a sound's curve, an
 * actor's direction): ScummVM does not ask them for more than float gives.
 */
#ifndef AOS_SIM

#include <ctype.h>
#include <limits.h>
#include <stdbool.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ScummVM's exits (usage(), a few engines): back to the start of the game's
 * thread (p4os_module.cpp), never out of the firmware */
void svm_exit(int code) __attribute__((noreturn));
void exit(int code)
{
    svm_exit(code);
}

/* ---- memory: PSRAM ----
 * The firmware's malloc keeps blocks under 1 KB in internal RAM
 * (CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL), which is scarce and the system's,
 * and ScummVM makes thousands of them (strings, lists, an engine's small
 * objects). Inside a module malloc, calloc and realloc are these, which ask
 * PSRAM first; free() is the firmware's, which frees from any heap. */

void *heap_caps_malloc(size_t size, uint32_t caps);
void *heap_caps_realloc(void *p, size_t size, uint32_t caps);
void free(void *p);
#define SVM_CAP_SPIRAM   (1u << 10)    /* MALLOC_CAP_SPIRAM  */
#define SVM_CAP_8BIT     (1u << 2)     /* MALLOC_CAP_8BIT    */
#define SVM_CAP_INTERNAL (1u << 11)    /* MALLOC_CAP_INTERNAL */

void *malloc(size_t n)
{
    if (!n) n = 1;
    void *p = heap_caps_malloc(n, SVM_CAP_SPIRAM | SVM_CAP_8BIT);
    /* PSRAM full: a small block may still come from internal RAM */
    if (!p && n <= 4096) p = heap_caps_malloc(n, SVM_CAP_INTERNAL | SVM_CAP_8BIT);
    return p;
}

void *calloc(size_t n, size_t size)
{
    size_t t = n * size;
    if (size && t / size != n) return NULL;
    void *p = malloc(t);
    if (p) memset(p, 0, t);
    return p;
}

void *realloc(void *old, size_t n)
{
    if (!old) return malloc(n);
    if (!n) {
        free(old);
        return NULL;
    }
    void *p = heap_caps_realloc(old, n, SVM_CAP_SPIRAM | SVM_CAP_8BIT);
    if (!p && n <= 4096) p = heap_caps_realloc(old, n, SVM_CAP_INTERNAL | SVM_CAP_8BIT);
    return p;
}

/* ---- libgcc ---- */

uint32_t __bswapsi2(uint32_t x)
{
    return (x >> 24) | ((x >> 8) & 0xFF00u) | ((x << 8) & 0xFF0000u) | (x << 24);
}

/* ---- ctype, ASCII (ScummVM's own code is ASCII; its Unicode is its own) ---- */

#undef isalnum
#undef isalpha
#undef islower
#undef isupper
#undef isprint
#undef isspace
#undef tolower
#undef toupper
int isupper(int c) { return c >= 'A' && c <= 'Z'; }
int islower(int c) { return c >= 'a' && c <= 'z'; }
int isalpha(int c) { return isupper(c) || islower(c); }
int isalnum(int c) { return isalpha(c) || (c >= '0' && c <= '9'); }
int isprint(int c) { return c >= 32 && c < 127; }
int isspace(int c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
int tolower(int c) { return isupper(c) ? c + 32 : c; }
int toupper(int c) { return islower(c) ? c - 32 : c; }

/* ---- strings and numbers ---- */

char *strncat(char *dst, const char *src, size_t n)
{
    char *d = dst + strlen(dst);
    while (n-- && *src) *d++ = *src++;
    *d = 0;
    return dst;
}

char *strtok(char *s, const char *delim)
{
    static char *last;
    if (!s) s = last;
    if (!s) return NULL;
    s += strspn(s, delim);
    if (!*s) {
        last = NULL;
        return NULL;
    }
    char *e = s + strcspn(s, delim);
    if (*e) {
        *e = 0;
        last = e + 1;
    } else {
        last = NULL;
    }
    return s;
}

long long strtoll(const char *s, char **end, int base)
{
    const char *p = s;
    while (isspace((unsigned char)*p)) p++;
    bool neg = false;
    if (*p == '+' || *p == '-') neg = *p++ == '-';
    if ((base == 0 || base == 16) && p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        p += 2;
        base = 16;
    } else if (base == 0) {
        base = p[0] == '0' ? 8 : 10;
    }
    unsigned long long v = 0;
    const char *start = p;
    for (;; p++) {
        int d;
        if (*p >= '0' && *p <= '9') d = *p - '0';
        else if (*p >= 'a' && *p <= 'z') d = *p - 'a' + 10;
        else if (*p >= 'A' && *p <= 'Z') d = *p - 'A' + 10;
        else break;
        if (d >= base) break;
        v = v * (unsigned)base + (unsigned)d;
    }
    if (end) *end = (char *)(p == start ? s : p);
    return neg ? -(long long)v : (long long)v;
}

double atof(const char *s)
{
    return strtod(s, NULL);
}

void *bsearch(const void *key, const void *base, size_t n, size_t size, int (*cmp)(const void *, const void *))
{
    const char *b = base;
    while (n) {
        size_t half = n / 2;
        const char *m = b + half * size;
        int c = cmp(key, m);
        if (!c) return (void *)m;
        if (c > 0) {
            b = m + size;
            n -= half + 1;
        } else {
            n = half;
        }
    }
    return NULL;
}

/* newlib's FILE: the error and end-of-file flags */
#undef clearerr
void clearerr(FILE *f)
{
    if (f) f->_flags &= (short)~(__SERR | __SEOF);
}

/* ---- maths ---- */

#define TWO52 4503599627370496.0

double trunc(double x)
{
    if (!(x > -TWO52 && x < TWO52)) return x;     /* already whole, or NaN */
    return (double)(int64_t)x;
}

double floor(double x)
{
    double t = trunc(x);
    return t > x ? t - 1.0 : t;
}

double ceil(double x)
{
    double t = trunc(x);
    return t < x ? t + 1.0 : t;
}

double round(double x)
{
    return x < 0 ? -floor(-x + 0.5) : floor(x + 0.5);
}

double modf(double x, double *ip)
{
    double t = trunc(x);
    if (ip) *ip = t;
    return x - t;
}

double fmod(double x, double y)
{
    if (y == 0.0) return NAN;
    return x - trunc(x / y) * y;
}

double sqrt(double x)
{
    if (!(x > 0.0)) return x == 0.0 ? x : NAN;
    double y = (double)sqrtf((float)x);
    y = 0.5 * (y + x / y);
    return 0.5 * (y + x / y);
}

double sin(double x) { return (double)sinf((float)fmod(x, 6.283185307179586)); }
double cos(double x) { return (double)cosf((float)fmod(x, 6.283185307179586)); }
double tan(double x) { return (double)tanf((float)fmod(x, 3.141592653589793)); }
double atan2(double y, double x) { return (double)atan2f((float)y, (float)x); }
float atanf(float x) { return atan2f(x, 1.0f); }
double log(double x) { return (double)logf((float)x); }
double log10(double x) { return (double)log10f((float)x); }
double pow(double x, double y)
{
    /* whole powers exactly: the engines' tables of 2^n and 10^n */
    if (y == trunc(y) && y >= -64 && y <= 64) {
        double r = 1.0, b = x;
        int n = (int)(y < 0 ? -y : y);
        while (n) {
            if (n & 1) r *= b;
            b *= b;
            n >>= 1;
        }
        return y < 0 ? 1.0 / r : r;
    }
    return (double)powf((float)x, (float)y);
}

#endif /* AOS_SIM */
