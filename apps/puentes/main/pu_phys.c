/*
 * PUENTES - the design and the physics (pu_phys.h explains the model)
 */
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN) && !defined(PU_HOST)
#pragma GCC optimize("O2")
#endif
#include "pu_phys.h"

#include <math.h>
#include <string.h>
#ifdef PU_HOST
#include <stdio.h>
#include <stdlib.h>
#endif

#define G        9.81f
#define DT       (1.0f / PU_HZ)
#define H        (DT / PU_SUB)
#define NODE_R   0.12f
#define TOP_R    0.18f
#define SMOOTH   0.12f      /* the force a break looks at, per substep */
#define HYD_MIN  0.55f      /* a hydraulic's shortest, x its own length */

/*                     kg/m  $/m    stiffness  pulled  pushed  m     drawn  colour */
const pu_mat_t PU_MAT[PU_MATS] = {
    [PU_ROAD]  = { 140.0f, 220.0f, 8.0e6f,  60e3f,  55e3f,  2.30f, 0.32f, 0x4A4F57 },
    [PU_WOOD]  = { 40.0f,  110.0f, 4.0e6f,  48e3f,  38e3f,  2.90f, 0.22f, 0xC08A4E },
    [PU_STEEL] = { 85.0f,  320.0f, 1.6e7f, 160e3f, 140e3f,  4.30f, 0.22f, 0x8FA6BC },
    [PU_CABLE] = { 12.0f,  140.0f, 1.2e7f, 130e3f,   0.0f, 16.0f, 0.08f, 0x2C2C30 },
    [PU_HYD]   = { 110.0f, 600.0f, 2.4e7f, 300e3f, 300e3f,  8.50f, 0.30f, 0xE0A020 },
};

/*                    length wheel  top   kg     m/s   m/s2 */
const pu_vkind_t PU_VKIND[PU_V_KINDS] = {
    [PU_V_CAR]   = { 3.1f, 0.36f, 1.45f, 1200, 5.0f, 2.6f },
    [PU_V_TRUCK] = { 5.4f, 0.50f, 3.05f, 6000, 3.2f, 1.3f },
    [PU_V_BUS]   = { 6.6f, 0.48f, 2.95f, 4500, 3.8f, 1.5f },
    [PU_V_LOCO]  = { 4.6f, 0.42f, 3.00f, 5000, 3.5f, 1.4f },
    [PU_V_WAGON] = { 4.4f, 0.42f, 2.40f, 2500, 3.5f, 1.4f },
};

/* ==========================================================================
 * The design
 * ========================================================================== */

void pu_design_init(pu_design_t *d, const pu_terrain_t *t)
{
    memset(d, 0, sizeof *d);
    for (int i = 0; i < t->nanch && i < PU_DES_NODES; i++) {
        d->gx[i] = t->ax[i];
        d->gy[i] = t->ay[i];
    }
    d->nn = d->nanch = t->nanch;
}

int pu_design_node_at(const pu_design_t *d, int gx, int gy)
{
    for (int i = 0; i < d->nn; i++) {
        if (d->gx[i] == gx && d->gy[i] == gy) return i;
    }
    return -1;
}

static bool in_area(const pu_level_t *L, int gx, int gy)
{
    return gx >= -8 && gx <= (L->span + 4) * 2 && gy >= L->ymin * 2 && gy <= L->ymax * 2;
}

static bool node_ok(const pu_level_t *L, const pu_terrain_t *t, int gx, int gy)
{
    if (!in_area(L, gx, gy)) return false;
    return !pu_terrain_inside(t, gx * 0.5f, gy * 0.5f, 0.05f);
}

int pu_design_add(pu_design_t *d, const pu_level_t *L, const pu_terrain_t *t, int gx0, int gy0, int gx1, int gy1,
                  int mat)
{
    if (gx0 == gx1 && gy0 == gy1) return PU_ADD_SAME;
    float len = 0.5f * sqrtf((float)((gx1 - gx0) * (gx1 - gx0) + (gy1 - gy0) * (gy1 - gy0)));
    if (len > PU_MAT[mat].maxlen + 1e-3f) return PU_ADD_LONG;
    int a = pu_design_node_at(d, gx0, gy0), b = pu_design_node_at(d, gx1, gy1);
    if ((a < 0 && !node_ok(L, t, gx0, gy0)) || (b < 0 && !node_ok(L, t, gx1, gy1))) {
        if ((a < 0 && !in_area(L, gx0, gy0)) || (b < 0 && !in_area(L, gx1, gy1))) return PU_ADD_OUT;
        return PU_ADD_GROUND;
    }
    if (a >= 0 && b >= 0) {
        /* one beam between two joints; a road may have a beam beside it */
        for (int i = 0; i < d->nb; i++) {
            if ((d->ba[i] == a && d->bb[i] == b) || (d->ba[i] == b && d->bb[i] == a)) {
                if (d->bm[i] == mat || (d->bm[i] != PU_ROAD && mat != PU_ROAD)) return PU_ADD_DUP;
            }
        }
    }
    if (d->nb >= PU_DES_BEAMS || d->nn + (a < 0) + (b < 0) > PU_DES_NODES) return PU_ADD_FULL;
    if (a < 0) {
        a = d->nn++;
        d->gx[a] = (int16_t)gx0;
        d->gy[a] = (int16_t)gy0;
    }
    if (b < 0) {
        b = d->nn++;
        d->gx[b] = (int16_t)gx1;
        d->gy[b] = (int16_t)gy1;
    }
    d->ba[d->nb] = (uint16_t)a;
    d->bb[d->nb] = (uint16_t)b;
    d->bm[d->nb] = (uint8_t)mat;
    d->nb++;
    return PU_ADD_OK;
}

static void drop_orphans(pu_design_t *d)
{
    for (int n = d->nn - 1; n >= d->nanch; n--) {
        bool used = false;
        for (int i = 0; i < d->nb && !used; i++) used = d->ba[i] == n || d->bb[i] == n;
        if (used) continue;
        for (int k = n; k < d->nn - 1; k++) {
            d->gx[k] = d->gx[k + 1];
            d->gy[k] = d->gy[k + 1];
        }
        d->nn--;
        for (int i = 0; i < d->nb; i++) {
            if (d->ba[i] > n) d->ba[i]--;
            if (d->bb[i] > n) d->bb[i]--;
        }
    }
}

void pu_design_del_beam(pu_design_t *d, int i)
{
    if (i < 0 || i >= d->nb) return;
    for (int k = i; k < d->nb - 1; k++) {
        d->ba[k] = d->ba[k + 1];
        d->bb[k] = d->bb[k + 1];
        d->bm[k] = d->bm[k + 1];
    }
    d->nb--;
    drop_orphans(d);
}

void pu_design_del_node(pu_design_t *d, int n)
{
    if (n < 0 || n >= d->nn) return;
    for (int i = d->nb - 1; i >= 0; i--) {
        if (d->ba[i] == n || d->bb[i] == n) {
            for (int k = i; k < d->nb - 1; k++) {
                d->ba[k] = d->ba[k + 1];
                d->bb[k] = d->bb[k + 1];
                d->bm[k] = d->bm[k + 1];
            }
            d->nb--;
        }
    }
    drop_orphans(d);
}

float pu_beam_len(const pu_design_t *d, int i)
{
    float dx = d->gx[d->bb[i]] - d->gx[d->ba[i]], dy = d->gy[d->bb[i]] - d->gy[d->ba[i]];
    return 0.5f * sqrtf(dx * dx + dy * dy);
}

int32_t pu_design_cost(const pu_design_t *d)
{
    float c = (float)((d->nn - d->nanch) * PU_JOINT_COST);
    for (int i = 0; i < d->nb; i++) c += pu_beam_len(d, i) * PU_MAT[d->bm[i]].cost_m;
    return (int32_t)(c / 10.0f + 0.5f) * 10;
}

void pu_design_reach(const pu_level_t *L, const pu_terrain_t *t, int mat, int step, int gx0, int gy0, float fx,
                     float fy, int *gx, int *gy)
{
    float max = PU_MAT[mat].maxlen * 2.0f;  /* in half metres */
    float dx = fx - gx0, dy = fy - gy0, l = sqrtf(dx * dx + dy * dy);
    if (l > max) {
        fx = gx0 + dx * max / l;
        fy = gy0 + dy * max / l;
    }
    int cx = (int)floorf(fx / step + 0.5f) * step, cy = (int)floorf(fy / step + 0.5f) * step;
    int bx = gx0, by = gy0;
    float best = 1e9f;
    for (int j = -3; j <= 3; j++) {
        for (int i = -3; i <= 3; i++) {
            int x = cx + i * step, y = cy + j * step;
            float ex = x - gx0, ey = y - gy0;
            float len2 = ex * ex + ey * ey;
            if (len2 < 0.5f || len2 > max * max + 0.01f) continue;
            if (!in_area(L, x, y)) continue;
            if (pu_terrain_inside(t, x * 0.5f, y * 0.5f, 0.05f)) {
                /* an anchor inside the rock's outline is still a place to end */
                bool anch = false;
                for (int k = 0; k < t->nanch; k++) anch |= t->ax[k] == x && t->ay[k] == y;
                if (!anch) continue;
            }
            float ox = x - fx, oy = y - fy, e = ox * ox + oy * oy;
            if (e < best) {
                best = e;
                bx = x;
                by = y;
            }
        }
    }
    *gx = bx;
    *gy = by;
}

/* ==========================================================================
 * Building the test
 * ========================================================================== */

/* A particle against a segment's capsule (radius rr), the segment's ends
 * being particles a, b (or fixed if a < 0). Returns the depth corrected. */
typedef struct {
    int   a, b;     /* -1: ground */
    float t, nx, ny, d;
} contact_t;

static bool ground_contact(pu_sim_t *s, pu_pt_t *P, float rr, contact_t *c);

static uint32_t rnd(pu_sim_t *s)
{
    s->rng ^= s->rng << 13;
    s->rng ^= s->rng >> 17;
    s->rng ^= s->rng << 5;
    return s->rng;
}

static float frand(pu_sim_t *s, float a, float b)
{
    return a + (b - a) * (float)(rnd(s) & 0xFFFF) / 65535.0f;
}

static int add_pt(pu_sim_t *s, float x, float y, float m, uint8_t flags)
{
    if (s->np >= PU_MAX_PTS) return -1;
    pu_pt_t *p = &s->pt[s->np];
    memset(p, 0, sizeof *p);
    p->x = p->px = x;
    p->y = p->py = y;
    p->m = m;
    p->w = (flags & PU_PF_FIXED) || m <= 0 ? 0.0f : 1.0f / m;
    p->flags = flags;
    return s->np++;
}

static int add_beam(pu_sim_t *s, int a, int b, int mat, uint8_t flags, float k)
{
    if (s->nb >= PU_MAX_BEAMS || a < 0 || b < 0) return -1;
    pu_beam_t *e = &s->bm[s->nb];
    memset(e, 0, sizeof *e);
    e->a = (uint16_t)a;
    e->b = (uint16_t)b;
    e->mat = (uint8_t)mat;
    e->flags = flags;
    float dx = s->pt[b].x - s->pt[a].x, dy = s->pt[b].y - s->pt[a].y;
    e->rest = e->rest0 = sqrtf(dx * dx + dy * dy);
    e->alpha = k > 0 ? e->rest / k : 0.0f;
    e->des = 0xFFFF;
    return s->nb++;
}

static void add_vehicle(pu_sim_t *s, int kind, int dir, float xc, float yroad)
{
    if (s->nveh >= PU_MAX_VEH) return;
    const pu_vkind_t *K = &PU_VKIND[kind];
    pu_veh_t *v = &s->veh[s->nveh];
    memset(v, 0, sizeof *v);
    v->kind = (uint8_t)kind;
    v->dir = (int8_t)dir;
    v->r = K->wheel_r;
    v->speed = K->speed;
    v->acc = K->acc;
    float mass = K->mass;
    if (kind == PU_V_WAGON && (s->L->flags & PU_LF_HEAVY)) mass *= 1.7f;
    float wb = K->len * 0.36f, tl = K->len * 0.44f;
    float wy = yroad + K->wheel_r, ty = yroad + K->top - 0.12f;
    /* rear and front in the direction it goes */
    v->p[0] = (uint16_t)add_pt(s, xc - dir * wb, wy, mass * 0.22f, PU_PF_VEH);
    v->p[1] = (uint16_t)add_pt(s, xc + dir * wb, wy, mass * 0.22f, PU_PF_VEH);
    v->p[2] = (uint16_t)add_pt(s, xc - dir * tl, ty, mass * 0.28f, PU_PF_VEH);
    v->p[3] = (uint16_t)add_pt(s, xc + dir * tl, ty, mass * 0.28f, PU_PF_VEH);
    const float KF = 4e8f, KS = 6e7f;
    add_beam(s, v->p[0], v->p[1], 0, PU_BF_VEH, KF);
    add_beam(s, v->p[2], v->p[3], 0, PU_BF_VEH, KF);
    add_beam(s, v->p[0], v->p[2], 0, PU_BF_VEH, KS);
    add_beam(s, v->p[1], v->p[3], 0, PU_BF_VEH, KS);
    add_beam(s, v->p[0], v->p[3], 0, PU_BF_VEH, KF);
    add_beam(s, v->p[1], v->p[2], 0, PU_BF_VEH, KF);
    v->best = -1e9f;
    v->goal = dir > 0 ? s->L->span + 2.5f : -2.5f;
    s->nveh++;
}

void pu_sim_build(pu_sim_t *s, const pu_level_t *L, const pu_design_t *d)
{
    memset(s, 0, sizeof *s);
    s->L = L;
    s->rng = 0x2545F491u;
    pu_terrain_build(L, &s->ter);
    s->mu = L->snow ? 0.38f : 0.9f;
    /* the joints, with half of every beam they hold */
    float m[PU_DES_NODES];
    memset(m, 0, sizeof m);
    for (int i = 0; i < d->nb; i++) {
        float kg = PU_MAT[d->bm[i]].kg_m;
        if (d->bm[i] == PU_ROAD && L->snow) kg += 90.0f;
        float half = 0.5f * kg * pu_beam_len(d, i);
        m[d->ba[i]] += half;
        m[d->bb[i]] += half;
    }
    for (int n = 0; n < d->nn; n++) {
        add_pt(s, d->gx[n] * 0.5f, d->gy[n] * 0.5f, m[n] > 1 ? m[n] : 1.0f, n < d->nanch ? PU_PF_FIXED : 0);
    }
    s->nnodes = d->nn;
    /* a joint drawn on the rock starts resting on it, not inside it */
    for (int n = d->nanch; n < d->nn; n++) {
        pu_pt_t *p = &s->pt[n];
        contact_t ct;
        for (int k = 0; k < 3; k++) ground_contact(s, p, NODE_R, &ct);
        p->px = p->x;
        p->py = p->y;
    }
    for (int i = 0; i < d->nb; i++) {
        int mat = d->bm[i];
        int k = add_beam(s, d->ba[i], d->bb[i], mat, mat == PU_ROAD ? PU_BF_ROAD : 0, PU_MAT[mat].k);
        if (k >= 0) s->bm[k].des = (uint16_t)i;
    }
    s->nbdes = s->nb;
    /* the vehicles: one after the other on the left bank, the second
     * from the right if the level says so */
    float xl = -4.0f, xr = L->span + 4.0f;
    int prev = -1;
    for (int i = 0; i < 4 && L->veh[i]; i++) {
        int kind = L->veh[i];
        bool back = (L->flags & PU_LF_BACK) && i == 1;
        float len = PU_VKIND[kind].len;
        if (back) {
            add_vehicle(s, kind, -1, xr + len * 0.5f, L->yr);
            xr += len + 3.0f;
            prev = -1;
        } else {
            bool coupled = kind == PU_V_WAGON && prev >= 0;
            float gap = coupled ? 0.9f : 3.5f;
            if (i > 0 && !coupled) xl -= gap;
            else if (coupled) xl -= gap;
            add_vehicle(s, kind, 1, xl - len * 0.5f, 0.0f);
            if (coupled) {
                /* the coupling: the front of this to the back of the one before */
                pu_veh_t *a = &s->veh[prev], *b = &s->veh[s->nveh - 1];
                add_beam(s, a->p[0], b->p[1], 0, PU_BF_VEH, 2e8f);
            }
            xl -= len;
            prev = s->nveh - 1;
        }
    }
    s->boat = L->mast > 0;
    s->boat_z = -30.0f;
    s->hyd = 1.0f;
    s->crossing = false;
}

/* ==========================================================================
 * Stepping
 * ========================================================================== */

static void fx_add(pu_sim_t *s, int kind, float x, float y, float vx, float vy, float life, float size)
{
    if (s->nfx >= PU_MAX_FX) return;
    pu_fx_t *f = &s->fx[s->nfx++];
    f->kind = (uint8_t)kind;
    f->x = x;
    f->y = y;
    f->vx = vx;
    f->vy = vy;
    f->life = life;
    f->size = size;
}

static void break_beam(pu_sim_t *s, int i)
{
    pu_beam_t *e = &s->bm[i];
    if (s->np + 2 > PU_MAX_PTS || s->nb + 1 > PU_MAX_BEAMS) return;
    pu_pt_t *A = &s->pt[e->a], *B = &s->pt[e->b];
#ifdef PU_HOST
    if (getenv("PU_BREAKS"))
        printf("    break t=%.2f mat %d (%.2f,%.2f)-(%.2f,%.2f) f=%.0f\n", s->t, e->mat, A->x, A->y, B->x, B->y, e->fs);
#endif
    float kg = PU_MAT[e->mat].kg_m * e->rest0;
    float q = kg * 0.25f;
    if (!(A->flags & PU_PF_FIXED) && A->m > q * 1.2f) {
        A->m -= q;
        A->w = 1.0f / A->m;
    }
    if (!(B->flags & PU_PF_FIXED) && B->m > q * 1.2f) {
        B->m -= q;
        B->w = 1.0f / B->m;
    }
    float mx = (A->x + B->x) * 0.5f, my = (A->y + B->y) * 0.5f;
    float vx = (A->vx + B->vx) * 0.5f, vy = (A->vy + B->vy) * 0.5f;
    float ex = B->x - A->x, ey = B->y - A->y;
    int pa = add_pt(s, A->x + ex * 0.47f, A->y + ey * 0.47f, q, PU_PF_DEBRIS);
    int pb = add_pt(s, A->x + ex * 0.53f, A->y + ey * 0.53f, q, PU_PF_DEBRIS);
    s->pt[pa].vx = vx;
    s->pt[pa].vy = vy;
    s->pt[pb].vx = vx;
    s->pt[pb].vy = vy;
    s->pt[pa].px = s->pt[pa].x - vx * H;
    s->pt[pa].py = s->pt[pa].y - vy * H;
    s->pt[pb].px = s->pt[pb].x - vx * H;
    s->pt[pb].py = s->pt[pb].y - vy * H;
    int mat = e->mat;
    uint8_t road = e->flags & PU_BF_ROAD;
    uint16_t des = e->des;
    int b = e->b;
    /* this beam becomes the first half, a new one the second */
    e->b = (uint16_t)pa;
    e->flags = (uint8_t)(PU_BF_HALF | road);
    e->rest = e->rest0 = e->rest0 * 0.47f;
    e->alpha = e->rest / (PU_MAT[mat].k * 2.0f);
    e->fs = e->f = e->ratio = 0;
    int k = add_beam(s, pb, b, mat, (uint8_t)(PU_BF_HALF | road), PU_MAT[mat].k * 2.0f);
    if (k >= 0) s->bm[k].des = des;
    s->breaks[mat]++;
    int kind = mat == PU_WOOD ? PU_FX_SPLINTER : mat == PU_ROAD ? PU_FX_DUST : PU_FX_SPARK;
    int n = mat == PU_CABLE ? 6 : 12;
    for (int j = 0; j < n; j++) {
        fx_add(s, kind, mx, my, vx + frand(s, -3, 3), vy + frand(s, -1, 4), frand(s, 0.5f, 1.2f),
               frand(s, 0.05f, 0.14f));
    }
}

static bool seg_contact(pu_pt_t *P, pu_pt_t *A, pu_pt_t *B, float rr, bool surface, contact_t *c)
{
    float ax = A->x, ay = A->y, bx = B->x, by = B->y, wa = A->w, wb = B->w;
    float ex = bx - ax, ey = by - ay;
    float l2 = ex * ex + ey * ey;
    float t = l2 > 1e-8f ? ((P->x - ax) * ex + (P->y - ay) * ey) / l2 : 0.0f;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    float cx = ax + ex * t, cy = ay + ey * t;
    float dx = P->x - cx, dy = P->y - cy;
    float d2 = dx * dx + dy * dy;
    if (d2 >= rr * rr) return false;
    float d = sqrtf(d2);
    float nx, ny;
    if (d > 1e-6f) {
        nx = dx / d;
        ny = dy / d;
    } else {
        nx = -ey;
        ny = ex;
        float l = sqrtf(nx * nx + ny * ny) + 1e-9f;
        nx /= l;
        ny /= l;
        if (ny < 0) {
            nx = -nx;
            ny = -ny;
        }
    }
    /* a wheel comes from above: a road is a surface, not a pipe */
    if (surface && ny < 0.0f && P->py > cy) {
        nx = -nx;
        ny = -ny;
        d = -d;
    }
    float pen = rr - d;
    float ga = wa * (1 - t) * (1 - t), gb = wb * t * t;
    float W = P->w + ga + gb;
    if (W <= 0) return false;
    float lam = pen / W;
    P->x += P->w * lam * nx;
    P->y += P->w * lam * ny;
    A->x -= wa * (1 - t) * lam * nx;
    A->y -= wa * (1 - t) * lam * ny;
    B->x -= wb * t * lam * nx;
    B->y -= wb * t * lam * ny;
    c->t = t;
    c->nx = nx;
    c->ny = ny;
    c->d = pen;
    return true;
}

/* A particle out of the ground; true and the contact if it touched */
static bool ground_contact(pu_sim_t *s, pu_pt_t *P, float rr, contact_t *c)
{
    bool hit = false;
    for (int k = 0; k < s->ter.npoly; k++) {
        const pu_poly_t *p = &s->ter.poly[k];
        if (P->x < p->x0 - rr || P->x > p->x1 + rr || P->y < p->y0 - rr || P->y > p->y1 + rr) continue;
        /* the nearest edge, and whether we are inside */
        bool in = false;
        float best = 1e9f, bx = 0, by = 0, enx = 0, eny = 1;
        for (int i = 0, j = p->n - 1; i < p->n; j = i++) {
            float x0 = p->x[j], y0 = p->y[j], x1 = p->x[i], y1 = p->y[i];
            if ((y1 > P->y) != (y0 > P->y)) {
                float xc = x0 + (P->y - y0) * (x1 - x0) / (y1 - y0);
                if (P->x < xc) in = !in;
            }
            float ex = x1 - x0, ey = y1 - y0, l2 = ex * ex + ey * ey;
            float u = l2 > 0 ? ((P->x - x0) * ex + (P->y - y0) * ey) / l2 : 0;
            if (u < 0) u = 0;
            if (u > 1) u = 1;
            float cx = x0 + u * ex, cy = y0 + u * ey;
            float d = (P->x - cx) * (P->x - cx) + (P->y - cy) * (P->y - cy);
            if (d < best) {
                best = d;
                bx = cx;
                by = cy;
                float l = sqrtf(l2) + 1e-9f;
                enx = ey / l;       /* counter-clockwise: the outside is on the right */
                eny = -ex / l;
            }
        }
        float d = sqrtf(best);
        float nx, ny, pen;
        if (in) {
            nx = d > 1e-4f ? (bx - P->x) / d : enx;
            ny = d > 1e-4f ? (by - P->y) / d : eny;
            pen = rr + d;
        } else {
            if (d >= rr) continue;
            nx = d > 1e-4f ? (P->x - bx) / d : enx;
            ny = d > 1e-4f ? (P->y - by) / d : eny;
            pen = rr - d;
        }
        P->x += nx * pen;
        P->y += ny * pen;
        /* deep in (it started there, or a fast fall): out without a kick */
        if (pen > 0.012f) {
            P->px += nx * (pen - 0.012f);
            P->py += ny * (pen - 0.012f);
        }
        c->a = c->b = -1;
        c->t = 0;
        c->nx = nx;
        c->ny = ny;
        c->d = pen;
        hit = true;
    }
    return hit;
}

/* The tangential impulse of a contact: the motor's push (target speed
 * along the surface) or plain friction, within mu times the normal. */
static void friction(pu_sim_t *s, pu_pt_t *P, const contact_t *c, float target, float acc, float mu)
{
    pu_pt_t *A = c->a >= 0 ? &s->pt[c->a] : NULL, *B = c->b >= 0 ? &s->pt[c->b] : NULL;
    float tx = c->ny, ty = -c->nx;      /* along the surface, to the right when it is a floor */
    float svx = 0, svy = 0, wa = 0, wb = 0;
    if (A) {
        svx = A->vx * (1 - c->t) + B->vx * c->t;
        svy = A->vy * (1 - c->t) + B->vy * c->t;
        wa = A->w;
        wb = B->w;
    }
    float vt = (P->vx - svx) * tx + (P->vy - svy) * ty;
    float dv = target - vt;
    float lim = mu * c->d / H;
    if (acc > 0) {
        /* what the engine can do: its pick-up on the flat, and a slope of ~25 degrees
         * besides (the wheels are under half the mass) */
        float a = (acc + 4.2f) * H * 2.3f;
        if (lim > a && fabsf(target) > 0.01f) lim = a;
    }
    if (dv > lim) dv = lim;
    if (dv < -lim) dv = -lim;
    float W = P->w + wa * (1 - c->t) * (1 - c->t) + wb * c->t * c->t;
    if (W <= 0) return;
    float j = dv / W;
    P->vx += P->w * j * tx;
    P->vy += P->w * j * ty;
    if (A) {
        A->vx -= wa * (1 - c->t) * j * tx;
        A->vy -= wa * (1 - c->t) * j * ty;
        B->vx -= wb * c->t * j * tx;
        B->vy -= wb * c->t * j * ty;
    }
}

static void gather(pu_sim_t *s)
{
    /* beams near each vehicle */
    for (int k = 0; k < s->nveh; k++) {
        pu_veh_t *v = &s->veh[k];
        float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
        for (int i = 0; i < 4; i++) {
            const pu_pt_t *p = &s->pt[v->p[i]];
            if (p->x < x0) x0 = p->x;
            if (p->x > x1) x1 = p->x;
            if (p->y < y0) y0 = p->y;
            if (p->y > y1) y1 = p->y;
        }
        x0 -= 1.2f;
        x1 += 1.2f;
        y0 -= 1.2f;
        y1 += 1.2f;
        v->ncand = 0;
        for (int i = 0; i < s->nb && v->ncand < PU_CAND; i++) {
            const pu_beam_t *e = &s->bm[i];
            if (e->flags & PU_BF_VEH) continue;
            const pu_pt_t *a = &s->pt[e->a], *b = &s->pt[e->b];
            if ((a->x < x0 && b->x < x0) || (a->x > x1 && b->x > x1) || (a->y < y0 && b->y < y0) ||
                (a->y > y1 && b->y > y1))
                continue;
            v->cand[v->ncand++] = (uint16_t)i;
        }
    }
    /* joints near the ground */
    s->nnearg = 0;
    for (int i = 0; i < s->np; i++) {
        pu_pt_t *p = &s->pt[i];
        if (p->flags & (PU_PF_FIXED | PU_PF_VEH)) continue;
        bool near = false;
        for (int k = 0; k < s->ter.npoly && !near; k++) {
            const pu_poly_t *q = &s->ter.poly[k];
            near = p->x > q->x0 - 1.0f && p->x < q->x1 + 1.0f && p->y > q->y0 - 1.0f && p->y < q->y1 + 1.0f;
        }
        if (near) s->nearg[s->nnearg++] = (uint16_t)i;
    }
}

static bool seg_hits_box(float ax, float ay, float bx, float by, float x0, float y0, float x1, float y1)
{
    /* Liang-Barsky */
    float t0 = 0, t1 = 1, dx = bx - ax, dy = by - ay;
    float p[4] = { -dx, dx, -dy, dy }, q[4] = { ax - x0, x1 - ax, ay - y0, y1 - ay };
    for (int i = 0; i < 4; i++) {
        if (p[i] == 0) {
            if (q[i] < 0) return false;
        } else {
            float r = q[i] / p[i];
            if (p[i] < 0) {
                if (r > t1) return false;
                if (r > t0) t0 = r;
            } else {
                if (r < t0) return false;
                if (r < t1) t1 = r;
            }
        }
    }
    return true;
}

static void boat_step(pu_sim_t *s)
{
    if (!s->boat) return;
    const pu_level_t *L = s->L;
    bool has_hyd = false;
    for (int i = 0; i < s->nb && !has_hyd; i++) has_hyd = s->bm[i].mat == PU_HYD && !(s->bm[i].flags & PU_BF_VEH);
    bool passed = s->boat_z > 6.0f;
    if (s->boat_hit_t <= 0 && s->t > 0.6f) s->boat_z += 7.0f * DT;
    /* the hydraulics pull in while it comes, let go once it passed */
    if (has_hyd) {
        /* eased in and out: a leaf of tonnes is not yanked */
        if (!passed) {
            if (s->t > 0.8f) s->hyd_p += DT / 2.4f;
        } else {
            s->hyd_p -= DT / 2.4f;
        }
        if (s->hyd_p < 0) s->hyd_p = 0;
        if (s->hyd_p > 1) s->hyd_p = 1;
        float p = s->hyd_p;
        s->hyd = 1.0f - (1.0f - HYD_MIN) * p * p * (3 - 2 * p);
        if (passed && p <= 0) s->hyd = 1;
    }
    if (!s->crossing && passed && s->hyd >= 1.0f && s->state == PU_RUN) {
        s->crossing = true;
        s->cross_t = s->t;
    }
    /* in the bridge's plane: the hull and the mast against every beam */
    if (s->boat_hit_t > 0 || s->boat_z < -4.5f || s->boat_z > 4.5f) return;
    float wl = L->water, x = L->chan;
    float mast = wl + L->mast * 0.5f;
    for (int i = 0; i < s->nb; i++) {
        const pu_beam_t *e = &s->bm[i];
        if (e->flags & PU_BF_VEH) continue;
        const pu_pt_t *a = &s->pt[e->a], *b = &s->pt[e->b];
        if (seg_hits_box(a->x, a->y, b->x, b->y, x - PU_BOAT_HW, wl - 0.2f, x + PU_BOAT_HW, wl + 1.4f) ||
            seg_hits_box(a->x, a->y, b->x, b->y, x - 0.6f, wl, x + 0.6f, mast)) {
            s->boat_hit_t = s->t;
            if (s->state == PU_RUN) {
                s->state = PU_LOST;
                s->why = PU_WHY_BOAT;
                s->end_t = s->t;
            }
            for (int j = 0; j < 10; j++) {
                fx_add(s, PU_FX_SPARK, x, (a->y + b->y) * 0.5f, frand(s, -3, 3), frand(s, 0, 4), 0.8f, 0.1f);
            }
            return;
        }
    }
}

static void wind_step(pu_sim_t *s)
{
    if (!s->L->wind) {
        s->wind = 0;
        return;
    }
    static const float BASE[4] = { 0, 140, 280, 430 };
    float t = s->t;
    float gust = 0.55f + 0.30f * sinf(t * 0.9f) + 0.25f * sinf(t * 2.3f + 1.0f) + 0.15f * sinf(t * 5.1f);
    if (gust < 0) gust = 0;
    s->wind = -BASE[s->L->wind] * gust;     /* from the right */
}

void pu_sim_step(pu_sim_t *s)
{
    const pu_level_t *L = s->L;
    if (!s->boat && !s->crossing && s->t >= 0.8f) {
        s->crossing = true;
        s->cross_t = s->t;
    }
    wind_step(s);
    boat_step(s);
    gather(s);
    float grav = s->t < 0.4f ? G * s->t / 0.4f : G;
    float wl = L->water > -90 ? (float)L->water : -1000.0f;
    /* the windage of every free joint: half of each beam it holds */
    static float wa[PU_MAX_PTS];
    if (s->wind != 0) {
        memset(wa, 0, sizeof(float) * (size_t)s->np);
        for (int i = 0; i < s->nb; i++) {
            const pu_beam_t *e = &s->bm[i];
            if (e->flags & PU_BF_VEH) continue;
            float k = e->rest * (e->mat == PU_CABLE ? 0.4f : 1.0f) * 0.5f;
            wa[e->a] += k;
            wa[e->b] += k;
        }
        for (int k = 0; k < s->nveh; k++) {
            float area = PU_VKIND[s->veh[k].kind].len * PU_VKIND[s->veh[k].kind].top * 0.25f;
            wa[s->veh[k].p[2]] += area;
            wa[s->veh[k].p[3]] += area;
        }
    }
    contact_t wc[PU_MAX_VEH][4][3];
    int nwc[PU_MAX_VEH][4];
    contact_t gc[PU_MAX_PTS > 512 ? 512 : PU_MAX_PTS];
    int16_t gci[PU_MAX_PTS > 512 ? 512 : PU_MAX_PTS];
    int brk[16];
    float maxr = 0;
    int onb = 0;

    for (int sub = 0; sub < PU_SUB; sub++) {
        /* 1. integrate */
        for (int i = 0; i < s->np; i++) {
            pu_pt_t *p = &s->pt[i];
            if (p->w == 0) continue;
            p->vy -= grav * H;
            if (s->wind != 0 && wa[i] > 0) {
                p->vx += s->wind * wa[i] * p->w * H;
                p->vy += s->wind * -0.18f * wa[i] * p->w * H * sinf(s->t * 1.7f + i);
            }
            if (p->y < wl) {
                /* the river: drag, and wood floats a little */
                float k = 1.0f - 4.0f * H;
                p->vx *= k;
                p->vy *= k;
                if (p->flags & (PU_PF_DEBRIS)) p->vy += grav * 0.7f * H;
                if (!(p->flags & PU_PF_WET)) {
                    p->flags |= PU_PF_WET;
                    if (p->vy < -2.0f) {
                        s->splashes++;
                        for (int j = 0; j < 6; j++) {
                            fx_add(s, PU_FX_SPLASH, p->x, wl, frand(s, -2, 2), frand(s, 2, 5), frand(s, 0.5f, 0.9f),
                                   frand(s, 0.08f, 0.2f));
                        }
                    }
                }
            }
            p->px = p->x;
            p->py = p->y;
            p->x += p->vx * H;
            p->y += p->vy * H;
        }
        /* 2. the beams */
        int nbrk = 0;
        float h2 = H * H;
        bool rev = sub & 1;
        for (int q = 0; q < s->nb; q++) {
            int i = rev ? s->nb - 1 - q : q;
            pu_beam_t *e = &s->bm[i];
            pu_pt_t *A = &s->pt[e->a], *B = &s->pt[e->b];
            float W = A->w + B->w;
            if (W == 0) continue;
            float dx = B->x - A->x, dy = B->y - A->y;
            float d = sqrtf(dx * dx + dy * dy);
            if (d < 1e-6f) continue;
            float rest = e->mat == PU_HYD && !(e->flags & PU_BF_VEH) ? e->rest0 * s->hyd : e->rest;
            float C = d - rest;
            if (e->mat == PU_CABLE && !(e->flags & PU_BF_VEH) && C < 0) {
                e->flags |= PU_BF_SLACK;
                e->f = 0;
                e->fs += (0 - e->fs) * SMOOTH;
                continue;
            }
            e->flags &= (uint8_t)~PU_BF_SLACK;
            float at = e->alpha / h2;
            float lam = -C / (W + at);
            float nx = dx / d, ny = dy / d;
            A->x -= A->w * lam * nx;
            A->y -= A->w * lam * ny;
            B->x += B->w * lam * nx;
            B->y += B->w * lam * ny;
            if (e->flags & PU_BF_VEH) continue;
            e->f = -lam / h2;
            e->fs += (e->f - e->fs) * SMOOTH;
            if (e->flags & PU_BF_HALF) continue;
            const pu_mat_t *M = &PU_MAT[e->mat];
            float lim = e->fs >= 0 ? M->tmax : M->cmax;
            float r = lim > 0 ? e->fs / lim : 0;
            if (fabsf(r) >= 1.0f && nbrk < 16) brk[nbrk++] = i;
        }
        /* 3. the vehicles against the road, the banks and low beams */
        for (int k = 0; k < s->nveh; k++) {
            pu_veh_t *v = &s->veh[k];
            for (int w = 0; w < 4; w++) {
                nwc[k][w] = 0;
                pu_pt_t *P = &s->pt[v->p[w]];
                float rr = w < 2 ? v->r : TOP_R;
                for (int c = 0; c < v->ncand; c++) {
                    pu_beam_t *e = &s->bm[v->cand[c]];
                    /* the trusses stand beside the road: only the road carries, and only the wheels */
                    if (w >= 2 || !(e->flags & PU_BF_ROAD)) continue;
                    pu_pt_t *A = &s->pt[e->a], *B = &s->pt[e->b];
                    contact_t ct;
                    ct.a = e->a;
                    ct.b = e->b;
                    /* the road's surface is the line of its joints (it is drawn under them) */
                    if (seg_contact(P, A, B, rr, w < 2, &ct) && nwc[k][w] < 3) wc[k][w][nwc[k][w]++] = ct;
                }
                contact_t ct;
                if (ground_contact(s, P, rr, &ct) && nwc[k][w] < 3) wc[k][w][nwc[k][w]++] = ct;
            }
        }
        /* the joints and the pieces against the ground */
        int ngc = 0;
        for (int q = 0; q < s->nnearg; q++) {
            pu_pt_t *P = &s->pt[s->nearg[q]];
            contact_t ct;
            if (ground_contact(s, P, NODE_R, &ct) && ngc < (int)(sizeof gc / sizeof gc[0])) {
                gc[ngc] = ct;
                gci[ngc] = (int16_t)s->nearg[q];
                ngc++;
            }
        }
        /* 4. velocities */
        float inv = 1.0f / H;
        for (int i = 0; i < s->np; i++) {
            pu_pt_t *p = &s->pt[i];
            if (p->w == 0) {
                p->vx = p->vy = 0;
                continue;
            }
            p->vx = (p->x - p->px) * inv;
            p->vy = (p->y - p->py) * inv;
        }
        /* 5. the motors and friction */
        onb = 0;
        for (int k = 0; k < s->nveh; k++) {
            pu_veh_t *v = &s->veh[k];
            bool go = s->crossing && !v->fell;
            bool on_road = false;
            for (int w = 0; w < 4; w++) {
                pu_pt_t *P = &s->pt[v->p[w]];
                for (int c = 0; c < nwc[k][w]; c++) {
                    contact_t *ct = &wc[k][w][c];
                    if (w < 2 && ct->ny > 0.25f) {
                        friction(s, P, ct, go ? v->speed * v->dir : 0.0f, v->acc, s->mu);
                        if (ct->a >= 0) on_road = true;
                    } else {
                        friction(s, P, ct, 0, 0, 0.3f);
                    }
                }
                if (w < 2) v->on[w] = nwc[k][w] > 0;
            }
            if (on_road) onb++;
        }
        for (int q = 0; q < ngc; q++) friction(s, &s->pt[gci[q]], &gc[q], 0, 0, 0.6f);
        /* 6. a little damping along every beam */
        for (int i = 0; i < s->nb; i++) {
            pu_beam_t *e = &s->bm[i];
            pu_pt_t *A = &s->pt[e->a], *B = &s->pt[e->b];
            float W = A->w + B->w;
            if (W == 0 || (e->flags & PU_BF_SLACK)) continue;
            float dx = B->x - A->x, dy = B->y - A->y;
            float d = sqrtf(dx * dx + dy * dy);
            if (d < 1e-6f) continue;
            float nx = dx / d, ny = dy / d;
            float rv = (B->vx - A->vx) * nx + (B->vy - A->vy) * ny;
            float k = (e->flags & PU_BF_VEH) ? 0.25f : 0.04f;
            float j = -rv * k / W;
            A->vx -= A->w * j * nx;
            A->vy -= A->w * j * ny;
            B->vx += B->w * j * nx;
            B->vy += B->w * j * ny;
        }
        /* 7. what broke */
        for (int q = 0; q < nbrk; q++) break_beam(s, brk[q]);
    }
    /* the ratios for the picture and the creaks */
    for (int i = 0; i < s->nb; i++) {
        pu_beam_t *e = &s->bm[i];
        if (e->flags & PU_BF_VEH) continue;
        if (e->flags & PU_BF_HALF) {
            e->ratio = 0;
            continue;
        }
        const pu_mat_t *M = &PU_MAT[e->mat];
        float lim = e->fs >= 0 ? M->tmax : M->cmax;
        e->ratio = lim > 0 ? e->fs / lim : 0;
        if (e->ratio < -1) e->ratio = -1;
        if (e->ratio > 1) e->ratio = 1;
        if (fabsf(e->ratio) > maxr) maxr = fabsf(e->ratio);
    }
    s->max_ratio = maxr;
    s->on_bridge = onb;
    /* the wheels turn */
    for (int k = 0; k < s->nveh; k++) {
        pu_veh_t *v = &s->veh[k];
        for (int w = 0; w < 2; w++) {
            const pu_pt_t *p = &s->pt[v->p[w]];
            float ex = s->pt[v->p[1]].x - s->pt[v->p[0]].x, ey = s->pt[v->p[1]].y - s->pt[v->p[0]].y;
            float l = sqrtf(ex * ex + ey * ey) + 1e-6f;
            float vt = (p->vx * ex + p->vy * ey) / l;
            v->ang[w] -= vt / v->r * DT * (float)v->dir;
        }
    }
    /* the effects */
    for (int i = 0; i < s->nfx;) {
        pu_fx_t *f = &s->fx[i];
        f->life -= DT;
        if (f->life <= 0 || f->y < -60) {
            s->fx[i] = s->fx[--s->nfx];
            continue;
        }
        f->vy -= (f->kind == PU_FX_DUST ? 2.0f : G) * DT;
        if (f->kind == PU_FX_SNOW) f->vy = -1.0f;
        f->x += f->vx * DT;
        f->y += f->vy * DT;
        i++;
    }
    s->t += DT;
    /* 8. the verdict */
    if (s->state == PU_RUN && s->crossing) {
        bool all = true;
        float low = (float)L->ymin - 0.5f;
        for (int k = 0; k < s->nveh; k++) {
            pu_veh_t *v = &s->veh[k];
            const pu_pt_t *r = &s->pt[v->p[0]];
            if (!v->done && (v->dir > 0 ? r->x > v->goal : r->x < v->goal)) v->done = true;
            bool wet = false;
            for (int w = 0; w < 4; w++) wet |= (s->pt[v->p[w]].flags & PU_PF_WET) != 0;
            if (!v->done && (r->y < low || wet)) {
                v->fell = true;
                s->state = PU_LOST;
                s->why = PU_WHY_FELL;
                s->end_t = s->t;
            }
            float prog = r->x * v->dir;
            if (prog > v->best + 0.25f) {
                v->best = prog;
                v->best_t = s->t;
            }
            if (!v->done && s->state == PU_RUN && s->t - v->best_t > 6.0f && s->t - s->cross_t > 6.0f) {
                s->state = PU_LOST;
                s->why = PU_WHY_STUCK;
                s->end_t = s->t;
            }
            all &= v->done;
        }
        if (s->state == PU_RUN && all) {
            s->state = PU_WON;
            s->end_t = s->t;
        }
        if (s->state == PU_RUN && s->t - s->cross_t > 70.0f) {
            s->state = PU_LOST;
            s->why = PU_WHY_TIME;
            s->end_t = s->t;
        }
    }
}

void pu_veh_pose(const pu_sim_t *s, const pu_veh_t *v, float *x, float *y, float *ang)
{
    const pu_pt_t *a = &s->pt[v->p[0]], *b = &s->pt[v->p[1]];
    *x = (a->x + b->x) * 0.5f;
    *y = (a->y + b->y) * 0.5f;
    *ang = atan2f((b->y - a->y) * v->dir, (b->x - a->x) * v->dir);
}
