/*
 * BILLAR - the physics (bi_phys.h explains the model)
 */
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN) && !defined(BI_HOST)
#pragma GCC optimize("O2")
#endif
#include "bi_phys.h"

#include <string.h>

#define SLIP_EPS  0.004f    /* m/s: below this the contact point is taken to roll */
#define REST_V    0.0025f
#define REST_W    0.6f      /* rad/s of side spin left on a ball that stopped */
#define FALL_TIME 0.32f

/* ---- the tables ------------------------------------------------------------------------------------- */

static void add_seg(bi_table_t *t, float x0, float y0, float x1, float y1, int cush)
{
    if (t->nseg >= BI_MAXSEG) return;
    bi_seg_t *s = &t->seg[t->nseg];
    s->x0 = x0;
    s->y0 = y0;
    s->x1 = x1;
    s->y1 = y1;
    t->seg_cush[t->nseg] = cush;
    t->nseg++;
}

/* a cushion: its nose from (ax, ay) to (bx, by), and jaws at each end going
 * back to the rail along (j0x, j0y) and (j1x, j1y), 'len' long each */
static void add_cush(bi_table_t *t, float ax, float ay, float bx, float by, float j0x, float j0y, float l0, float j1x,
                     float j1y, float l1)
{
    int c = t->ncush++;
    float *k = t->cush[c];
    k[0] = ax + j0x * l0;
    k[1] = ay + j0y * l0;
    k[2] = ax;
    k[3] = ay;
    k[4] = bx;
    k[5] = by;
    k[6] = bx + j1x * l1;
    k[7] = by + j1y * l1;
    add_seg(t, k[0], k[1], k[2], k[3], c);
    add_seg(t, k[2], k[3], k[4], k[5], c);
    add_seg(t, k[4], k[5], k[6], k[7], c);
}

static void common(bi_table_t *t)
{
    t->nseg = 0;
    t->npk = 0;
    t->ncush = 0;
}

void bi_table_pool(bi_table_t *t)
{
    memset(t, 0, sizeof *t);
    common(t);
    t->kind = BI_POOL;
    t->L = 2.54f;
    t->W = 1.27f;
    t->R = 0.028575f;
    t->nose_h = 0.0365f;
    t->cush_w = 0.048f;
    t->rail_w = 0.125f;
    t->mu_s = 0.20f;
    t->mu_r = 0.011f;
    t->mu_sp = 0.010f;
    t->e_b = 0.95f;
    t->mu_b = 0.05f;
    t->e_c = 0.76f;
    t->mu_c = 0.18f;
    t->vmax = 8.0f;
    float hw = t->W / 2, hl = t->L / 2, cw = t->cush_w;
    const float c = 0.082f;     /* a corner's nose end from the corner, along the rail */
    const float s = 0.066f;     /* a side pocket's half mouth */
    /* the jaws: a corner's at 142 degrees to the nose, a side's at 104 */
    const float ca = 0.6157f, cb = 0.7880f;
    const float sa = 0.9703f, sb = 0.2419f;
    float lc = cw / ca, ls = cw / sa;
    /* the long rails, each in two (x = +hw on the right, -hw on the left) */
    for (int side = -1; side <= 1; side += 2) {
        float x = hw * (float)side, ox = (float)side;
        /* lower half: from the head corner to the side pocket */
        add_cush(t, x, -hl + c, x, -s, ox * ca, -cb, lc, ox * sa, sb, ls);
        add_cush(t, x, s, x, hl - c, ox * sa, -sb, ls, ox * ca, cb, lc);
    }
    /* the short rails */
    for (int end = -1; end <= 1; end += 2) {
        float y = hl * (float)end, oy = (float)end;
        add_cush(t, -hw + c, y, hw - c, y, -cb, oy * ca, lc, cb, oy * ca, lc);
    }
    /* the pockets */
    for (int i = 0; i < 6; i++) {
        bi_pocket_t *p = &t->pk[i];
        if (i < 4) {
            float sx = (i & 1) ? 1.0f : -1.0f, sy = (i & 2) ? 1.0f : -1.0f;
            const float d = 0.7071f;
            p->dx = sx * d;
            p->dy = sy * d;
            p->x = sx * hw + p->dx * 0.036f;
            p->y = sy * hl + p->dy * 0.036f;
            p->r = 0.062f;
            p->hole = 0.072f;
            p->ax = sx * hw - p->dx * 0.004f;
            p->ay = sy * hl - p->dy * 0.004f;
            p->side = false;
        } else {
            float sx = i == 4 ? -1.0f : 1.0f;
            p->dx = sx;
            p->dy = 0;
            p->x = sx * (hw + 0.058f);
            p->y = 0;
            p->r = 0.056f;
            p->hole = 0.066f;
            p->ax = sx * (hw + 0.012f);
            p->ay = 0;
            p->side = true;
        }
    }
    t->npk = 6;
}

void bi_table_carom(bi_table_t *t)
{
    memset(t, 0, sizeof *t);
    common(t);
    t->kind = BI_CAROM;
    t->L = 2.84f;
    t->W = 1.42f;
    t->R = 0.03075f;
    t->nose_h = 0.0385f;
    t->cush_w = 0.050f;
    t->rail_w = 0.135f;
    t->mu_s = 0.20f;
    t->mu_r = 0.0085f;
    t->mu_sp = 0.009f;
    t->e_b = 0.94f;
    t->mu_b = 0.05f;
    t->e_c = 0.84f;
    t->mu_c = 0.16f;
    t->vmax = 7.0f;
    float hw = t->W / 2, hl = t->L / 2, cw = t->cush_w;
    /* four cushions meeting in the corners: the jaws are the corners' backs */
    add_cush(t, hw, -hl, hw, hl, 1, -1, cw, 1, 1, cw);
    add_cush(t, -hw, hl, -hw, -hl, -1, 1, cw, -1, -1, cw);
    add_cush(t, -hw, -hl, hw, -hl, -1, -1, cw, 1, -1, cw);
    add_cush(t, hw, hl, -hw, hl, 1, 1, cw, -1, 1, cw);
    t->npk = 0;
}

/* ---- the balls ------------------------------------------------------------------------------------------ */

void bi_sim_init(bi_sim_t *s, const bi_table_t *t, int n)
{
    memset(s, 0, sizeof *s);
    s->t = t;
    s->n = n;
    for (int i = 0; i < BI_MAXB; i++) {
        s->b[i].q = q_ident();
        s->b[i].st = i < n ? BS_REST : BS_OFF;
        s->b[i].pocket = -1;
    }
    s->shot.first_hit = s->shot.second_hit = -1;
    s->dt = BI_DT;
}

static void event(bi_sim_t *s, int type, int a, int b, float speed)
{
    if (s->quiet || s->nev >= (int)(sizeof s->ev / sizeof s->ev[0])) return;
    bi_event_t *e = &s->ev[s->nev++];
    e->type = (uint8_t)type;
    e->a = (uint8_t)a;
    e->b = (uint8_t)b;
    e->speed = speed;
}

float bi_power_speed(const bi_table_t *t, float p)
{
    p = bi_clampf(p, 0, 1);
    return 0.15f + (t->vmax - 0.15f) * powf(p, 1.7f);
}

float bi_speed_power(const bi_table_t *t, float v)
{
    if (v <= 0.15f) return 0;
    float p = powf((v - 0.15f) / (t->vmax - 0.15f), 1.0f / 1.7f);
    return bi_clampf(p, 0, 1);
}

float bi_roll_speed(const bi_table_t *t, float dist)
{
    /* rolling all the way, decelerating at mu_r g (the slide at the start
     * costs about a seventh more) */
    float v2 = 2.0f * t->mu_r * BI_G * dist;
    return sqrtf(v2) * 1.08f;
}

void bi_sim_strike(bi_sim_t *s, int cue, float dx, float dy, float speed, float a, float b)
{
    bi_ball_t *c = &s->b[cue];
    float l = sqrtf(dx * dx + dy * dy);
    if (l < 1e-6f) return;
    dx /= l;
    dy /= l;
    float r2 = a * a + b * b;
    if (r2 > 0.25f) {
        float k = 0.5f / sqrtf(r2);
        a *= k;
        b *= k;
    }
    /* squirt: side spin pushes the ball a little off the cue's line */
    float sq = -a * 0.035f;
    float cs = cosf(sq), sn = sinf(sq);
    float ndx = dx * cs - dy * sn, ndy = dx * sn + dy * cs;
    dx = ndx;
    dy = ndy;
    float R = s->t->R;
    c->vx = dx * speed;
    c->vy = dy * speed;
    float k = 5.0f * speed / (2.0f * R);
    c->wz = k * a;
    c->wx = k * b * -dy;
    c->wy = k * b * dx;
    c->st = BS_MOVE;
    s->cue = cue;
    memset(&s->shot, 0, sizeof s->shot);
    s->shot.first_hit = s->shot.second_hit = -1;
    s->time = 0;
    event(s, EV_STRIKE, cue, 0, speed);
}

bool bi_sim_moving(const bi_sim_t *s)
{
    for (int i = 0; i < s->n; i++) {
        if (s->b[i].st == BS_MOVE || s->b[i].st == BS_FALL) return true;
    }
    return false;
}

static void spin_orient(bi_ball_t *b, float dt)
{
    float w2 = b->wx * b->wx + b->wy * b->wy + b->wz * b->wz;
    if (w2 < 1e-6f) return;
    float w = sqrtf(w2);
    bi_q d = q_axis(b->wx / w, b->wy / w, b->wz / w, w * dt);
    b->q = q_norm(q_mul(d, b->q));
}

static void move_ball(const bi_table_t *t, bi_ball_t *b, float dt)
{
    const float R = t->R;
    float ux = b->vx - R * b->wy, uy = b->vy + R * b->wx;
    float u = sqrtf(ux * ux + uy * uy);
    if (u > SLIP_EPS) {
        float dec = t->mu_s * BI_G;
        if (u <= 3.5f * dec * dt) {
            /* the slip ends within the step: rolling from here */
            b->vx -= ux * (2.0f / 7.0f);
            b->vy -= uy * (2.0f / 7.0f);
            b->wx = -b->vy / R;
            b->wy = b->vx / R;
        } else {
            float ax = -dec * ux / u, ay = -dec * uy / u;
            b->vx += ax * dt;
            b->vy += ay * dt;
            float k = 5.0f / (2.0f * R) * dt;
            b->wx += k * ay;
            b->wy -= k * ax;
        }
    } else {
        float v = sqrtf(b->vx * b->vx + b->vy * b->vy);
        float dv = t->mu_r * BI_G * dt;
        if (v <= dv) {
            b->vx = b->vy = 0;
        } else {
            float k = (v - dv) / v;
            b->vx *= k;
            b->vy *= k;
        }
        b->wx = -b->vy / R;
        b->wy = b->vx / R;
    }
    /* side spin */
    float dw = 5.0f * t->mu_sp * BI_G / (2.0f * R) * dt;
    if (b->wz > dw) b->wz -= dw;
    else if (b->wz < -dw) b->wz += dw;
    else b->wz = 0;
    spin_orient(b, dt);
    b->x += b->vx * dt;
    b->y += b->vy * dt;
    if (fabsf(b->vx) < REST_V && fabsf(b->vy) < REST_V && u <= SLIP_EPS * 2 && fabsf(b->wz) < REST_W) {
        float v = sqrtf(b->vx * b->vx + b->vy * b->vy);
        if (v < REST_V) {
            b->vx = b->vy = b->wx = b->wy = b->wz = 0;
            b->st = BS_REST;
        }
    }
}

static void hit_note(bi_sim_t *s, int i, int j)
{
    bi_shot_t *h = &s->shot;
    int cue = s->cue;
    if (i != cue && j != cue) return;
    int o = i == cue ? j : i;
    h->cue_hits++;
    if (h->first_hit < 0) {
        h->first_hit = o;
    } else if (h->second_hit < 0 && o != h->first_hit) {
        h->second_hit = o;
        h->cush_before_second = h->cue_cush;
    }
}

static void collide_balls(bi_sim_t *s, int i, int j)
{
    const bi_table_t *t = s->t;
    bi_ball_t *A = &s->b[i], *B = &s->b[j];
    float dx = B->x - A->x, dy = B->y - A->y;
    float d2 = dx * dx + dy * dy, D = 2.0f * t->R;
    if (d2 >= D * D || d2 < 1e-12f) return;
    float d = sqrtf(d2);
    float nx = dx / d, ny = dy / d;
    float vn = (A->vx - B->vx) * nx + (A->vy - B->vy) * ny;
    /* push them apart, both ways */
    float pen = (D - d) * 0.5f + 1e-6f;
    A->x -= nx * pen;
    A->y -= ny * pen;
    B->x += nx * pen;
    B->y += ny * pen;
    if (vn <= 0) return;
    float jn = (1.0f + t->e_b) * 0.5f * vn;
    A->vx -= jn * nx;
    A->vy -= jn * ny;
    B->vx += jn * nx;
    B->vy += jn * ny;
    /* friction at the contact: throw, and spin handed across */
    const float R = t->R;
    bi_v3 n = v3(nx, ny, 0);
    bi_v3 wa = v3(A->wx, A->wy, A->wz), wb = v3(B->wx, B->wy, B->wz);
    bi_v3 ca = v3_add(v3(A->vx, A->vy, 0), v3_cross(wa, v3_mul(n, R)));
    bi_v3 cb = v3_add(v3(B->vx, B->vy, 0), v3_cross(wb, v3_mul(n, -R)));
    bi_v3 rel = v3_sub(ca, cb);
    bi_v3 rt = v3_sub(rel, v3_mul(n, v3_dot(rel, n)));
    float lt = v3_len(rt);
    if (lt > 1e-6f) {
        float jt = bi_minf(t->mu_b * jn, lt / 7.0f);
        bi_v3 tt = v3_mul(rt, -jt / lt);       /* the impulse on A */
        A->vx += tt.x;
        A->vy += tt.y;
        B->vx -= tt.x;
        B->vy -= tt.y;
        float inv = 1.0f / (0.4f * R * R);
        bi_v3 da = v3_mul(v3_cross(v3_mul(n, R), tt), inv);
        bi_v3 db = v3_mul(v3_cross(v3_mul(n, -R), v3_mul(tt, -1)), inv);
        A->wx += da.x;
        A->wy += da.y;
        A->wz += da.z;
        B->wx += db.x;
        B->wy += db.y;
        B->wz += db.z;
    }
    A->st = BS_MOVE;
    B->st = BS_MOVE;
    hit_note(s, i, j);
    event(s, EV_BALL, i, j, vn);
}

static void collide_seg(bi_sim_t *s, int i, const bi_seg_t *g)
{
    const bi_table_t *t = s->t;
    bi_ball_t *b = &s->b[i];
    float ex = g->x1 - g->x0, ey = g->y1 - g->y0;
    float l2 = ex * ex + ey * ey;
    float k = l2 > 0 ? ((b->x - g->x0) * ex + (b->y - g->y0) * ey) / l2 : 0;
    k = bi_clampf(k, 0, 1);
    float cx = g->x0 + ex * k, cy = g->y0 + ey * k;
    float dx = b->x - cx, dy = b->y - cy;
    float d2 = dx * dx + dy * dy;
    const float R = t->R;
    if (d2 >= R * R || d2 < 1e-12f) return;
    float d = sqrtf(d2);
    float nx = dx / d, ny = dy / d;     /* from the cushion to the ball */
    b->x += nx * (R - d);
    b->y += ny * (R - d);
    float vn = b->vx * nx + b->vy * ny;
    if (vn >= 0) return;
    float jn = -(1.0f + t->e_c) * vn;
    /* the contact is at the nose's height, above the ball's centre */
    float dz = bi_clampf(t->nose_h - R, -0.5f * R, 0.5f * R);
    float hr = sqrtf(R * R - dz * dz);
    bi_v3 r = v3(-nx * hr, -ny * hr, dz);
    bi_v3 n = v3(nx, ny, 0);
    bi_v3 J = v3_mul(n, jn);
    float inv = 1.0f / (0.4f * R * R);
    b->vx += J.x;
    b->vy += J.y;
    bi_v3 w = v3(b->wx, b->wy, b->wz);
    w = v3_add(w, v3_mul(v3_cross(r, J), inv));
    /* friction in the cushion's plane */
    bi_v3 vc = v3_add(v3(b->vx, b->vy, 0), v3_cross(w, r));
    bi_v3 vt = v3_sub(vc, v3_mul(n, v3_dot(vc, n)));
    float lt = v3_len(vt);
    if (lt > 1e-6f) {
        float jt = bi_minf(t->mu_c * jn, lt / 3.5f);
        bi_v3 F = v3_mul(vt, -jt / lt);
        b->vx += F.x;
        b->vy += F.y;
        w = v3_add(w, v3_mul(v3_cross(r, F), inv));
    }
    b->wx = w.x;
    b->wy = w.y;
    b->wz = w.z;
    b->st = BS_MOVE;
    bi_shot_t *h = &s->shot;
    if (i == s->cue) h->cue_cush++;
    if (h->first_hit >= 0) h->rail_after_hit = true;
    event(s, EV_CUSH, i, 0, -vn);
}

static void pocket_check(bi_sim_t *s, int i)
{
    const bi_table_t *t = s->t;
    bi_ball_t *b = &s->b[i];
    for (int k = 0; k < t->npk; k++) {
        const bi_pocket_t *p = &t->pk[k];
        float dx = b->x - p->x, dy = b->y - p->y;
        if (dx * dx + dy * dy < p->r * p->r) {
            b->st = BS_FALL;
            b->pocket = (int8_t)k;
            b->fall_t = 0;
            bi_shot_t *h = &s->shot;
            if (h->npot < BI_MAXB) {
                h->pot[h->npot] = (uint8_t)i;
                h->pot_pk[h->npot] = (int8_t)k;
                h->npot++;
            }
            event(s, EV_POCKET, i, k, sqrtf(b->vx * b->vx + b->vy * b->vy));
            return;
        }
    }
    /* a ball that got past the noses anyway (never seen): into the nearest pocket */
    float hw = t->W / 2 + t->cush_w, hl = t->L / 2 + t->cush_w;
    if (fabsf(b->x) > hw || fabsf(b->y) > hl) {
        if (t->npk == 0) {
            b->x = bi_clampf(b->x, -t->W / 2 + t->R, t->W / 2 - t->R);
            b->y = bi_clampf(b->y, -t->L / 2 + t->R, t->L / 2 - t->R);
            b->vx = b->vy = 0;
            return;
        }
        int best = 0;
        float bd = 1e9f;
        for (int k = 0; k < t->npk; k++) {
            float dx = b->x - t->pk[k].x, dy = b->y - t->pk[k].y;
            if (dx * dx + dy * dy < bd) {
                bd = dx * dx + dy * dy;
                best = k;
            }
        }
        b->x = t->pk[best].x;
        b->y = t->pk[best].y;
        pocket_check(s, i);
    }
}

static void fall_ball(const bi_table_t *t, bi_ball_t *b, float dt)
{
    const bi_pocket_t *p = &t->pk[b->pocket];
    b->fall_t += dt;
    /* towards the hole's middle, and down */
    float k = bi_minf(1.0f, dt * 14.0f);
    b->x += (p->x + p->dx * 0.02f - b->x) * k;
    b->y += (p->y + p->dy * 0.02f - b->y) * k;
    b->z = -0.5f * BI_G * b->fall_t * b->fall_t;
    spin_orient(b, dt);
    if (b->fall_t >= FALL_TIME) {
        b->st = BS_GONE;
        b->vx = b->vy = b->wx = b->wy = b->wz = 0;
    }
}

void bi_sim_step(bi_sim_t *s)
{
    const bi_table_t *t = s->t;
    const float dt = s->dt > 0 ? s->dt : BI_DT;
    for (int i = 0; i < s->n; i++) {
        bi_ball_t *b = &s->b[i];
        if (b->st == BS_MOVE) move_ball(t, b, dt);
        else if (b->st == BS_FALL) fall_ball(t, b, dt);
    }
    for (int i = 0; i < s->n; i++) {
        bi_ball_t *a = &s->b[i];
        if (a->st != BS_MOVE && a->st != BS_REST) continue;
        for (int j = i + 1; j < s->n; j++) {
            bi_ball_t *b = &s->b[j];
            if (b->st != BS_MOVE && b->st != BS_REST) continue;
            if (a->st == BS_REST && b->st == BS_REST) continue;
            float dx = b->x - a->x, dy = b->y - a->y, D = 2.0f * t->R;
            if (dx * dx + dy * dy < D * D) collide_balls(s, i, j);
        }
    }
    for (int i = 0; i < s->n; i++) {
        bi_ball_t *b = &s->b[i];
        if (b->st != BS_MOVE) continue;
        /* only the cushions near it */
        float lim = t->R + 0.002f;
        if (fabsf(b->x) < t->W / 2 - lim && fabsf(b->y) < t->L / 2 - lim) continue;
        for (int k = 0; k < t->nseg; k++) collide_seg(s, i, &t->seg[k]);
        pocket_check(s, i);
    }
    s->time += dt;
}

bool bi_sim_run(bi_sim_t *s, float secs)
{
    int n = (int)(secs / (s->dt > 0 ? s->dt : BI_DT) + 0.5f);
    for (int k = 0; k < n; k++) {
        if (!bi_sim_moving(s)) return false;
        bi_sim_step(s);
    }
    return bi_sim_moving(s);
}

bool bi_sim_free(const bi_sim_t *s, float x, float y, int skip)
{
    const bi_table_t *t = s->t;
    float R = t->R;
    if (fabsf(x) > t->W / 2 - R || fabsf(y) > t->L / 2 - R) return false;
    for (int k = 0; k < t->npk; k++) {
        float dx = x - t->pk[k].x, dy = y - t->pk[k].y;
        float r = t->pk[k].r + R;
        if (dx * dx + dy * dy < r * r) return false;
    }
    for (int i = 0; i < s->n; i++) {
        if (i == skip) continue;
        const bi_ball_t *b = &s->b[i];
        if (b->st != BS_REST && b->st != BS_MOVE) continue;
        float dx = x - b->x, dy = y - b->y;
        if (dx * dx + dy * dy < 4.0f * R * R * 1.002f) return false;
    }
    return true;
}
