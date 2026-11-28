/*
 * BILLAR - small vector and quaternion helpers, in float (the P4 has a
 * single precision FPU; double is soft-float there).
 */
#pragma once

#include <math.h>

typedef struct {
    float x, y, z;
} bi_v3;

typedef struct {
    float w, x, y, z;
} bi_q;

static inline bi_v3 v3(float x, float y, float z)
{
    bi_v3 r = { x, y, z };
    return r;
}
static inline bi_v3 v3_add(bi_v3 a, bi_v3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline bi_v3 v3_sub(bi_v3 a, bi_v3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline bi_v3 v3_mul(bi_v3 a, float k) { return v3(a.x * k, a.y * k, a.z * k); }
static inline float v3_dot(bi_v3 a, bi_v3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline bi_v3 v3_cross(bi_v3 a, bi_v3 b)
{
    return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
static inline float v3_len(bi_v3 a) { return sqrtf(v3_dot(a, a)); }
static inline bi_v3 v3_norm(bi_v3 a)
{
    float l = v3_len(a);
    return l > 1e-12f ? v3_mul(a, 1.0f / l) : v3(0, 0, 0);
}

static inline bi_q q_ident(void)
{
    bi_q q = { 1, 0, 0, 0 };
    return q;
}
static inline bi_q q_mul(bi_q a, bi_q b)
{
    bi_q r = {
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
    };
    return r;
}
static inline bi_q q_norm(bi_q q)
{
    float l = sqrtf(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
    if (l < 1e-9f) return q_ident();
    l = 1.0f / l;
    q.w *= l;
    q.x *= l;
    q.y *= l;
    q.z *= l;
    return q;
}
static inline bi_q q_axis(float ax, float ay, float az, float ang)
{
    float s = sinf(ang * 0.5f);
    bi_q q = { cosf(ang * 0.5f), ax * s, ay * s, az * s };
    return q;
}
/* the rotation matrix of q, rows: m[0..2] row 0 ... (local -> world) */
static inline void q_mat(bi_q q, float m[9])
{
    float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
    float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
    float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
    m[0] = 1 - 2 * (yy + zz);
    m[1] = 2 * (xy - wz);
    m[2] = 2 * (xz + wy);
    m[3] = 2 * (xy + wz);
    m[4] = 1 - 2 * (xx + zz);
    m[5] = 2 * (yz - wx);
    m[6] = 2 * (xz - wy);
    m[7] = 2 * (yz + wx);
    m[8] = 1 - 2 * (xx + yy);
}

static inline float bi_clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
static inline float bi_minf(float a, float b) { return a < b ? a : b; }
static inline float bi_maxf(float a, float b) { return a > b ? a : b; }

#define BI_PI 3.14159265f
