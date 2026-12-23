/*
 * P4OS - PC 386: port/p3c_math.c against the Mac's libm.
 *
 *   cc -O2 -w tools/test_math.c port/p3c_math.c -lm -o t && ./t
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

double p3c_trunc(double), p3c_floor(double), p3c_ceil(double), p3c_nearbyint(double);
double p3c_sqrt(double), p3c_sin(double), p3c_cos(double), p3c_tan(double), p3c_atan2(double, double);
double p3c_log2(double), p3c_log10(double), p3c_pow(double, double), p3c_frexp(double, int *);
void p3c_sincos(double, double *, double *);

static int bad;
static double worst[8];
/* relative, or absolute under 1 (a sine near a zero) */
static void near(int k, const char *w, double x, double got, double want, double tol)
{
    double e = fabs(got - want) / fmax(1, fabs(want));
    if (e > worst[k]) worst[k] = e;
    if (!(e <= tol) && bad++ < 20) printf("FAIL %s(%.17g): %.17g, not %.17g\n", w, x, got, want);
}
static void same(const char *w, double x, double got, double want)
{
    if (got != want && bad++ < 20) printf("FAIL %s(%.17g): %.17g, not %.17g\n", w, x, got, want);
}
static double rnd(double m) { return (drand48() * 2 - 1) * m; }

int main(void)
{
    srand48(7);
    for (int i = 0; i < 2000000; i++) {
        double x = rnd(i & 1 ? 10 : 1000), y = rnd(100), p = fabs(x) + 1e-9, s, c;
        int e1, e2;
        near(0, "sin", x, p3c_sin(x), sin(x), 1e-14);
        near(1, "cos", x, p3c_cos(x), cos(x), 1e-14);
        p3c_sincos(x, &s, &c);
        near(0, "sincos", x, s, sin(x), 1e-14);
        near(1, "sincos", x, c, cos(x), 1e-14);
        near(2, "atan2", x, p3c_atan2(y, x), atan2(y, x), 1e-14);
        near(3, "log2", p, p3c_log2(p), log2(p), 1e-14);
        near(4, "log10", p, p3c_log10(p), log10(p), 1e-14);
        near(5, "pow", p, p3c_pow(2, x / 100), pow(2, x / 100), 1e-13);
        near(6, "sqrt", p, p3c_sqrt(p), sqrt(p), 1e-15);
        double r = i & 2 ? x : floor(x) + 0.5;
        same("trunc", r, p3c_trunc(r), trunc(r));
        same("floor", r, p3c_floor(r), floor(r));
        same("ceil", r, p3c_ceil(r), ceil(r));
        same("nearbyint", r, p3c_nearbyint(r), nearbyint(r));
        same("frexp", x, p3c_frexp(x, &e1), frexp(x, &e2));
        if (e1 != e2) bad++;
    }
    printf("%s: worst sin %.1e cos %.1e atan2 %.1e log2 %.1e log10 %.1e pow %.1e sqrt %.1e\n", bad ? "FAIL" : "ok",
           worst[0], worst[1], worst[2], worst[3], worst[4], worst[5], worst[6]);
    return bad != 0;
}
