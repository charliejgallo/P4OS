/*
 * P4OS - PC 386: the double functions the firmware's symbol table has not
 * (it exports the float ones): for the maths coprocessor and for the
 * AdLib's tables. Good to about 1e-15 relative, not to the last bit.
 */
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#if defined(__GNUC__) && !defined(__APPLE__)
#pragma GCC visibility push(hidden)
#endif

typedef union { double d; uint64_t u; } du_t;
#define HUGE_EXP 1023

double p3c_trunc(double x)
{
    du_t v = { x };
    int e = (int)(v.u >> 52 & 0x7ff) - 1023;
    if (e < 0) { v.u &= 1ull << 63; return v.d; }
    if (e >= 52) return x;
    v.u &= ~((1ull << (52 - e)) - 1);
    return v.d;
}
double p3c_floor(double x) { double t = p3c_trunc(x); return t > x ? t - 1 : t; }
double p3c_ceil(double x) { double t = p3c_trunc(x); return t < x ? t + 1 : t; }
double p3c_nearbyint(double x)          /* to nearest, ties to even */
{
    const double big = 4503599627370496.0;
    du_t v = { x };
    if ((int)(v.u >> 52 & 0x7ff) >= 1023 + 52) return x;
    volatile double t;
    if (v.u >> 63) { t = x - big; t += big; return t == 0 ? -0.0 : t; }
    t = x + big;
    t -= big;
    return t;
}
double p3c_frexp(double x, int *e)
{
    du_t v = { x };
    int k = (int)(v.u >> 52 & 0x7ff);
    *e = 0;
    if (k == 0x7ff || x == 0) return x;
    if (!k) { v.d *= 18014398509481984.0; k = (int)(v.u >> 52 & 0x7ff) - 54; }
    *e = k - 1022;
    v.u = (v.u & ~(0x7ffull << 52)) | 1022ull << 52;
    return v.d;
}
static double scale2(double x, int n)
{
    du_t v;
    while (n > 1000) { v.u = (uint64_t)(1023 + 1000) << 52; x *= v.d; n -= 1000; }
    while (n < -1000) { v.u = (uint64_t)(1023 - 1000) << 52; x *= v.d; n += 1000; }
    v.u = (uint64_t)(1023 + n) << 52;
    return x * v.d;
}
double p3c_sqrt(double x)
{
    if (!(x > 0) || x > 1.7976931348623157e308) return x == 0 || x > 0 ? x : (x - x) / (x - x);
    int e;
    double m = p3c_frexp(x, &e);
    if (e & 1) { m *= 2; e--; }
    double r = (double)sqrtf((float)m);
    r = 0.5 * (r + m / r);
    r = 0.5 * (r + m / r);
    return scale2(r, e / 2);
}

/* x = n * pi/2 + the result, for |x| up to some 2^30 and less exactly beyond */
static double red(double x, int *q)
{
    double n = p3c_nearbyint(x * 0.63661977236758134308);
    double r = x - n * 1.57079632673412561417e+00;
    double w = n * 6.07710050630396597660e-11;
    double y = r - w;
    y -= n * 2.02226624879595063154e-21 - ((r - y) - w);
    double m = n - 4 * p3c_floor(n / 4);
    *q = (int)m & 3;
    return y;
}
static double ksin(double x)
{
    double z = x * x;
    return x + x * z * (-1.66666666666666324348e-01 + z * (8.33333333332248946124e-03 + z * (-1.98412698298579493134e-04 +
           z * (2.75573137070700676789e-06 + z * (-2.50507602534068634195e-08 + z * 1.58969099521155010221e-10)))));
}
static double kcos(double x)
{
    double z = x * x;
    return 1 - (0.5 * z - z * z * (4.16666666666666019037e-02 + z * (-1.38888888888741095749e-03 +
           z * (2.48015872894767294178e-05 + z * (-2.75573143513906633035e-07 + z * (2.08757232129817482790e-09 +
           z * -1.13596475577881948265e-11))))));
}
double p3c_sin(double x)
{
    if (x - x != 0) return x - x;
    int q;
    double r = red(x, &q);
    double v = q & 1 ? kcos(r) : ksin(r);
    return q & 2 ? -v : v;
}
double p3c_cos(double x)
{
    if (x - x != 0) return x - x;
    int q;
    double r = red(x, &q);
    double v = q & 1 ? ksin(r) : kcos(r);
    return q == 1 || q == 2 ? -v : v;
}
double p3c_tan(double x) { return p3c_sin(x) / p3c_cos(x); }

static double atan1(double x)           /* 0 <= x */
{
    /* down to |t| < 1/8 or so with atan x = c + atan((x - a) / (1 + a x)) */
    static const double A[4] = { 0.25, 0.75, 1.5, 4.0 };
    static const double C[4] = { 0.24497866312686415417, 0.64350110879328438680, 0.98279372324732906799, 1.32581766366803246506 };
    double c = 0;
    if (x > 16) return 1.57079632679489661923 - atan1(1 / x);
    for (int k = 0; k < 2; k++) {
        if (x < 0.125 && x > -0.125) break;
        double ax = x < 0 ? -x : x;
        int i = ax < 0.45 ? 0 : ax < 1.05 ? 1 : ax < 2.4 ? 2 : 3;
        double t = (ax - A[i]) / (1 + A[i] * ax);
        c += x < 0 ? -C[i] : C[i];
        x = x < 0 ? -t : t;
    }
    double z = x * x, s = 0;
    for (int k = 27; k >= 1; k -= 2) s = 1.0 / k - z * s;
    return c + x * s;
}
double p3c_atan2(double y, double x)
{
    const double pi = 3.14159265358979323846;
    if (x != x || y != y) return x + y;
    bool ny = __builtin_signbit(y), nx = __builtin_signbit(x);
    double ay = __builtin_fabs(y), ax = __builtin_fabs(x), r;
    if (ay == 0) r = 0;
    else if (ax == 0) r = pi / 2;
    else if (ay > 1.7976931348623157e308) r = ax > 1.7976931348623157e308 ? pi / 4 : pi / 2;
    else if (ax > 1.7976931348623157e308) r = 0;
    else r = atan1(ay / ax);
    if (nx) r = pi - r;
    return ny ? -r : r;
}
double p3c_log2(double x)
{
    if (x != x || x > 1.7976931348623157e308) return x;
    if (x == 0) return -INFINITY;
    if (x < 0) return NAN;
    int e;
    double m = p3c_frexp(x, &e);
    if (m < 0.70710678118654752440) { m *= 2; e--; }
    /* log m = 2 atanh((m - 1) / (m + 1)) */
    double t = (m - 1) / (m + 1), z = t * t, s = 0;
    for (int k = 23; k >= 1; k -= 2) s = 1.0 / k + z * s;
    return e + 2.88539008177792681472 * t * s;
}
static double exp2_(double x)
{
    if (x != x) return x;
    if (x > 1025) return INFINITY;
    if (x < -1080) return 0;
    double n = p3c_nearbyint(x), r = (x - n) * 0.69314718055994530942, s = 1;
    for (int k = 14; k >= 1; k--) s = 1 + s * r / k;
    return scale2(s, (int)n);
}
double p3c_pow(double x, double y)
{
    if (y == 0 || x == 1) return 1;
    if (x == 2) return exp2_(y);
    double yt = p3c_trunc(y);
    if (yt == y && y > -64 && y < 64) {
        double r = 1, b = x;
        int n = (int)(y < 0 ? -y : y);
        for (; n; n >>= 1, b *= b) if (n & 1) r *= b;
        return y < 0 ? 1 / r : r;
    }
    if (x < 0) return NAN;
    return exp2_(y * p3c_log2(x));
}
void p3c_sincos(double x, double *s, double *c) { *s = p3c_sin(x); *c = p3c_cos(x); }
double p3c_log10(double x) { return p3c_log2(x) * 0.30102999566398119521; }
int p3c_rand(void)
{
    static uint32_t r = 2463534242u;
    r ^= r << 13;
    r ^= r >> 17;
    r ^= r << 5;
    return (int)(r >> 1);
}

#if defined(__riscv)
/* what GCC calls for __builtin_clzll() and __builtin_ffsll(), and the table
 * has not either */
int __clzdi2(uint64_t v) { uint32_t h = (uint32_t)(v >> 32); return h ? __builtin_clz(h) : 32 + __builtin_clz((uint32_t)v); }
int __ffsdi2(int64_t v)
{
    uint32_t l = (uint32_t)v, h = (uint32_t)((uint64_t)v >> 32);
    return l ? __builtin_ctz(l) + 1 : h ? 33 + __builtin_ctz(h) : 0;
}
#endif
