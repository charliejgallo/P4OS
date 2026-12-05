/*
 * CORSARIO - the sea's waves (see pr_sea.h)
 */
#include "pr_sea.h"

#include <math.h>
#include <string.h>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

#define TWO_PI 6.2831853f

/* how much of each train each distance keeps: the near tables have all,
 * the far ones only the swell */
static const float SET_K[PS_SETS][PS_COMP] = {
    { 1.0f, 1.0f, 1.0f, 1.0f },
    { 1.0f, 1.0f, 0.55f, 0.45f },
    { 0.85f, 0.85f, 0.0f, 0.0f },
    { 0.55f, 0.55f, 0.0f, 0.0f },
};

/* sin over a cycle in 1024 steps, read between them: libm's sinf costs
 * hundreds of cycles on the board, and the sea asked for thousands a frame */
static float s_sin[1025];
static bool  s_sin_ok;

static void sin_make(void)
{
    if (s_sin_ok) return;
    for (int i = 0; i <= 1024; i++) s_sin[i] = sinf((float)i * (TWO_PI / 1024.0f));
    s_sin_ok = true;
}

/* sin of c cycles */
static inline float sin_c(float c)
{
    int ic = (int)c;
    c -= (float)ic;
    if (c < 0) c += 1.0f;
    float f = c * 1024.0f;
    int i = (int)f;
    if (i > 1023) i = 1023;
    float t = f - (float)i;
    return s_sin[i] + (s_sin[i + 1] - s_sin[i]) * t;
}

static void comp(ps_sea_t *s, int i, float dir, float len, float amp, float ph)
{
    float n = PW_SIZE / len;
    int nx = (int)roundf(n * cosf(dir)), ny = (int)roundf(n * sinf(dir));
    if (nx == 0 && ny == 0) nx = 1;
    s->nx[i] = nx;
    s->ny[i] = ny;
    s->kx[i] = TWO_PI * (float)nx / PW_SIZE;
    s->ky[i] = TWO_PI * (float)ny / PW_SIZE;
    float k = sqrtf(s->kx[i] * s->kx[i] + s->ky[i] * s->ky[i]);
    s->omega[i] = sqrtf(9.81f * k);
    s->amp[i] = amp;
    s->ph0[i] = ph;
}

void prs_setup(ps_sea_t *s, const pw_world_t *w)
{
    sin_make();
    memset(s, 0, sizeof *s);
    float d = w->wind_dir, L = w->wave_len, A = w->wave_amp;
    float chop = A * 0.14f + 0.05f;
    comp(s, 0, d + 0.12f, L, A * 0.55f, 0.0f);
    comp(s, 1, d - 0.21f, L * 0.77f, A * 0.42f, 0.37f);
    comp(s, 2, d + 0.75f, L * 0.31f, chop, 0.61f);
    comp(s, 3, d - 0.62f, L * 0.23f, chop * 0.8f, 0.13f);
}

/* the shape: 0.5 (1 + sin)^2 - 0.75, from -0.75 to 1.25 with a mean of 0 */
static inline float shape(float s)
{
    return 0.5f * (1.0f + s) * (1.0f + s) - 0.75f;
}

float prs_height(const ps_sea_t *s, float x, float y, float t)
{
    float h = 0;
    for (int i = 0; i < PS_COMP; i++) {
        float c = (s->kx[i] * x + s->ky[i] * y - s->omega[i] * t) * (1.0f / TWO_PI) + s->ph0[i];
        h += s->amp[i] * shape(sin_c(c));
    }
    return h;
}

void prs_frame(ps_sea_t *s, float t, float fx, float fy)
{
    sin_make();
    s->t = t;
    for (int i = 0; i < PS_COMP; i++) {
        float kf = s->kx[i] * fx + s->ky[i] * fy;
        for (int j = 0; j < PS_LUT; j++) {
            float sn = s_sin[j * (1024 / PS_LUT)], cs = s_sin[(j * (1024 / PS_LUT) + 256) & 1023];
            float h = s->amp[i] * shape(sn);
            float sl = s->amp[i] * (1.0f + sn) * cs * kf;
            for (int k = 0; k < PS_SETS; k++) {
                float a = SET_K[k][i];
                int hq = (int)(h * a * PW_HU + (h >= 0 ? 0.5f : -0.5f)) + PS_HBIAS;
                int sq = (int)(sl * a * 256.0f) + PS_SBIAS;
                if (sq < 0) sq = 0;
                if (sq > 2047) sq = 2047;
                s->lut[k][i * PS_LUT + j] = (uint32_t)hq | ((uint32_t)sq << 16);
            }
        }
    }
}

void prs_line(const ps_sea_t *s, float x, float y, float dx, float dy, uint32_t ph[PS_COMP], int32_t dph[PS_COMP])
{
    for (int i = 0; i < PS_COMP; i++) {
        /* cycles: whole ones across the world, so x and y may be anywhere */
        float c = ((float)s->nx[i] * x + (float)s->ny[i] * y) * (1.0f / PW_SIZE) - s->omega[i] * s->t * (1.0f / TWO_PI) +
                  s->ph0[i];
        c -= floorf(c);
        ph[i] = (uint32_t)(c * 4294967040.0f);
        float st = ((float)s->nx[i] * dx + (float)s->ny[i] * dy) * (1.0f / PW_SIZE);
        st -= roundf(st);           /* a step of whole cycles is no step: keeps the cast in range */
        dph[i] = (int32_t)(st * 4294967296.0f);
    }
}

void prs_wind(const pw_world_t *w, float t, float *dir, float *speed)
{
    float g = w->gust;
    float k = 1.0f + g * (0.55f * sinf(t * 0.37f) * sinf(t * 0.13f + 1.0f) + 0.25f * sinf(t * 1.1f + 2.0f));
    *speed = w->wind * k;
    *dir = w->wind_dir + 0.16f * sinf(t * 0.021f) + g * 0.12f * sinf(t * 0.29f + 0.5f);
}
