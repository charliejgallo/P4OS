/*
 * GOLFITO - the ball (see gt_phys.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

#include "gt_phys.h"

#include <math.h>
#include <string.h>

#define PI_F      3.14159265f
#define G_SLOPE   2400.0f       /* units/s^2 per unit of grade */
#define DRAG      0.22f         /* linear, 1/s */
#define E_WALL    0.70f
#define E_MOVER   0.78f
#define E_BUMPER  0.95f
#define KICK      300.0f        /* a bumper's push, units/s */
#define BOOST_A   2600.0f
#define PORTAL_R  17.0f
#define REST_V    6.0f
#define REST_T    0.22f

static float mu_of(int m)
{
    switch (m & 15) {
    case GT_M_SAND:   return 1750.0f;
    case GT_M_ICE:    return 60.0f;
    case GT_M_BOOST:  return 220.0f;
    case GT_M_BRIDGE: return 340.0f;
    default:          return 310.0f;
    }
}

void gt_ball_place(gt_ball_t *b, const gt_world_t *w, float x, float y)
{
    memset(b, 0, sizeof *b);
    b->x = b->last_x = x;
    b->y = b->last_y = y;
    b->z = gt_world_height(w, x, y);
    b->state = GT_B_REST;
    b->rest_t = 1.0f;
    b->mat = (uint8_t)gt_world_mat(w, x, y);
}

void gt_ball_shoot(gt_ball_t *b, float ang, float power)
{
    if (power < 0) power = 0;
    if (power > 1) power = 1;
    float v = power * GT_VMAX;
    b->vx = cosf(ang) * v;
    b->vy = sinf(ang) * v;
    b->last_x = b->x;
    b->last_y = b->y;
    b->state = GT_B_ROLL;
    b->rest_t = 0;
    b->portal_lock = 0;
}

bool gt_ball_done(const gt_ball_t *b)
{
    return b->state == GT_B_CUP || b->state == GT_B_SPLASH || (b->state == GT_B_REST && b->rest_t >= REST_T);
}

/* pushes the ball out along n by pen and bounces what is left of its speed
 * relative to a surface moving at (svx, svy). Returns the speed it hit with. */
static float resolve(gt_ball_t *b, float nx, float ny, float pen, float svx, float svy, float e, float kick)
{
    b->x += nx * pen;
    b->y += ny * pen;
    float rvx = b->vx - svx, rvy = b->vy - svy;
    float vn = rvx * nx + rvy * ny;
    if (vn >= 0) {
        /* already leaving; a moving surface still carries it */
        if (svx * nx + svy * ny > 0 && vn < 1) {
            b->vx += nx * 1.0f;
            b->vy += ny * 1.0f;
        }
        return 0;
    }
    float tx = rvx - vn * nx, ty = rvy - vn * ny;
    tx *= 0.96f;
    ty *= 0.96f;
    float vo = -vn * e + kick;
    b->vx = svx + tx + nx * vo;
    b->vy = svy + ty + ny * vo;
    return -vn;
}

static void ev_add(gt_events_t *ev, uint32_t bit, float v, int obj, float x, float y)
{
    if (!ev) return;
    ev->bits |= bit;
    if (v > ev->wall_v) {
        ev->wall_v = v;
        ev->x = x;
        ev->y = y;
    }
    if (obj >= 0) ev->obj = obj;
}

static void collide_seg(gt_ball_t *b, float ax, float ay, float bx, float by, float rad, float cx, float cy, float omega,
                        gt_events_t *ev, int oi)
{
    float dx = bx - ax, dy = by - ay;
    float l2 = dx * dx + dy * dy;
    float t = l2 > 0 ? ((b->x - ax) * dx + (b->y - ay) * dy) / l2 : 0;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    float qx = ax + dx * t, qy = ay + dy * t;
    float ex = b->x - qx, ey = b->y - qy;
    float d2 = ex * ex + ey * ey, R = GT_BALL_R + rad;
    if (d2 >= R * R) return;
    float d = sqrtf(d2);
    float nx, ny;
    if (d > 1e-4f) {
        nx = ex / d;
        ny = ey / d;
    } else {
        nx = -dy;
        ny = dx;
        float l = sqrtf(nx * nx + ny * ny);
        nx /= l;
        ny /= l;
        d = 0;
    }
    float svx = -omega * (qy - cy), svy = omega * (qx - cx);
    float hit = resolve(b, nx, ny, R - d, svx, svy, E_MOVER, 0);
    if (hit > 30) ev_add(ev, GT_E_MOVER, hit, oi, qx, qy);
    if (b->state == GT_B_REST && (svx != 0 || svy != 0)) {
        b->state = GT_B_ROLL;
        b->rest_t = 0;
    }
}

static void collide_circle(gt_ball_t *b, float cx, float cy, float r, float svx, float svy, float e, float kick,
                           gt_events_t *ev, uint32_t bit, int oi)
{
    float ex = b->x - cx, ey = b->y - cy;
    float d2 = ex * ex + ey * ey, R = GT_BALL_R + r;
    if (d2 >= R * R) return;
    float d = sqrtf(d2);
    float nx = d > 1e-4f ? ex / d : 0, ny = d > 1e-4f ? ey / d : 1;
    float hit = resolve(b, nx, ny, R - d, svx, svy, e, kick);
    if (hit > 20 || bit == GT_E_BUMPER) ev_add(ev, bit, hit + kick, oi, cx + nx * r, cy + ny * r);
    if (b->state == GT_B_REST) {
        b->state = GT_B_ROLL;
        b->rest_t = 0;
    }
}

static void collide_box(gt_ball_t *b, float cx, float cy, float hw, float hh, float svx, float svy, gt_events_t *ev, int oi)
{
    float lx = b->x - cx, ly = b->y - cy;
    float qx = lx < -hw ? -hw : (lx > hw ? hw : lx);
    float qy = ly < -hh ? -hh : (ly > hh ? hh : ly);
    float ex = lx - qx, ey = ly - qy;
    float d2 = ex * ex + ey * ey;
    float nx, ny, pen;
    if (d2 > 1e-8f) {
        if (d2 >= GT_BALL_R * GT_BALL_R) return;
        float d = sqrtf(d2);
        nx = ex / d;
        ny = ey / d;
        pen = GT_BALL_R - d;
    } else {
        /* the centre inside: out by the nearest face */
        float px = hw - fabsf(lx), py = hh - fabsf(ly);
        if (px < py) {
            nx = lx < 0 ? -1.0f : 1.0f;
            ny = 0;
            pen = px + GT_BALL_R;
        } else {
            nx = 0;
            ny = ly < 0 ? -1.0f : 1.0f;
            pen = py + GT_BALL_R;
        }
    }
    float hit = resolve(b, nx, ny, pen, svx, svy, E_MOVER, 0);
    if (hit > 30) ev_add(ev, GT_E_MOVER, hit, oi, b->x - nx * GT_BALL_R, b->y - ny * GT_BALL_R);
    if (b->state == GT_B_REST && (svx != 0 || svy != 0)) {
        b->state = GT_B_ROLL;
        b->rest_t = 0;
    }
}

static void movers(gt_world_t *w, gt_ball_t *b, gt_events_t *ev, float *ax, float *ay, bool *pulled)
{
    const gt_hole_t *h = w->h;
    for (int i = 0; i < h->nobj; i++) {
        const gt_obj_t *o = &h->obj[i];
        gt_mover_t m;
        switch (o->kind) {
        case GT_O_TURNSTILE: {
            float dx = b->x - o->a[0], dy = b->y - o->a[1];
            float reach = o->a[2] + GT_BALL_R + o->a[5];
            if (dx * dx + dy * dy > reach * reach) break;
            gt_mover_at(o, w->t, &m);
            int n = (int)o->a[3];
            for (int k = 0; k < n; k++) {
                float a = m.ang + (float)k * 2.0f * PI_F / (float)n;
                float tx = o->a[0] + cosf(a) * o->a[2], ty = o->a[1] + sinf(a) * o->a[2];
                collide_seg(b, o->a[0], o->a[1], tx, ty, o->a[5], o->a[0], o->a[1], o->a[4], ev, i);
            }
            break;
        }
        case GT_O_WINDMILL:
            if (fabsf(b->y - o->a[1]) > 40 || fabsf(b->x - o->a[0]) > o->a[2] + 20) break;
            gt_mover_at(o, w->t, &m);
            if (m.shut) {
                collide_seg(b, o->a[0] - o->a[2] - 6, o->a[1] + 30, o->a[0] + o->a[2] + 6, o->a[1] + 30, 4.0f, 0, 0, 0, ev, i);
            }
            break;
        case GT_O_PENDULUM:
            gt_mover_at(o, w->t, &m);
            if (m.z < o->a[4] + 14.0f) {
                collide_circle(b, m.x, m.y, o->a[4], m.vx, m.vy, E_MOVER, 0, ev, GT_E_MOVER, i);
            }
            break;
        case GT_O_SLIDER:
            gt_mover_at(o, w->t, &m);
            collide_box(b, m.x, m.y, o->a[4], o->a[5], m.vx, m.vy, ev, i);
            break;
        case GT_O_BUMPER: {
            float ex = b->x - o->a[0], ey = b->y - o->a[1];
            float R = GT_BALL_R + o->a[2];
            if (ex * ex + ey * ey < R * R) {
                collide_circle(b, o->a[0], o->a[1], o->a[2], 0, 0, E_BUMPER, KICK, ev, GT_E_BUMPER, i);
                w->bump_hit[i] = 1;
            }
            break;
        }
        case GT_O_MAGNET: {
            float ex = o->a[0] - b->x, ey = o->a[1] - b->y;
            float d2 = ex * ex + ey * ey;
            if (d2 < o->a[2] * o->a[2] && d2 > 1.0f) {
                float d = sqrtf(d2);
                float f = o->a[3] * sinf(PI_F * d / o->a[2]);
                *ax += ex / d * f;
                *ay += ey / d * f;
                *pulled = true;
                if (ev) ev->bits |= GT_E_MAGNET;
            }
            break;
        }
        case GT_O_PORTAL: {
            if (b->portal_lock == i + 1) {
                float ex = b->x - o->a[2], ey = b->y - o->a[3];
                if (ex * ex + ey * ey > (PORTAL_R + 14) * (PORTAL_R + 14)) b->portal_lock = 0;
                break;
            }
            float ex = b->x - o->a[0], ey = b->y - o->a[1];
            if (ex * ex + ey * ey < PORTAL_R * PORTAL_R && b->state == GT_B_ROLL) {
                float c = cosf(o->a[4]), s = sinf(o->a[4]);
                float vx = b->vx * c - b->vy * s, vy = b->vx * s + b->vy * c;
                b->x = o->a[2];
                b->y = o->a[3];
                b->vx = vx;
                b->vy = vy;
                b->portal_lock = (uint8_t)(i + 1);
                ev_add(ev, GT_E_PORTAL, 1, i, o->a[2], o->a[3]);
            }
            break;
        }
        }
    }
}

void gt_step(gt_world_t *w, gt_ball_t *b, gt_events_t *ev)
{
    const float dt = GT_DT;
    w->t += dt;
    if (b->state == GT_B_CUP) {
        b->cup_t += dt;
        return;
    }
    if (b->state == GT_B_SPLASH) return;

    int mat = gt_world_mat(w, b->x, b->y);
    float gx, gy;
    gt_world_grad(w, b->x, b->y, &gx, &gy);
    float ax = -G_SLOPE * gx, ay = -G_SLOPE * gy;
    bool pulled = false;   /* a pad or a magnet acts on it */
    if ((mat & 15) == GT_M_BOOST) {
        int k = (mat >> 4) & 3;
        const float *d = w->h->boost_dir[k];
        float along = b->vx * d[0] + b->vy * d[1];
        if (along < 1000.0f) {
            ax += d[0] * BOOST_A;
            ay += d[1] * BOOST_A;
        }
        pulled = true;
        if (ev) ev->bits |= GT_E_BOOST;
    }
    movers(w, b, ev, &ax, &ay, &pulled);
    (void)pulled;

    /* the cup: a slow ball drops, a fast one is tugged as it crosses */
    {
        float ex = w->h->cup_x - b->x, ey = w->h->cup_y - b->y;
        float d2 = ex * ex + ey * ey;
        if (d2 < GT_CUP_R * GT_CUP_R) {
            float d = sqrtf(d2);
            float sp = sqrtf(b->vx * b->vx + b->vy * b->vy);
            float cap = 520.0f - 260.0f * (d / GT_CUP_R);
            if (d < GT_CUP_R - 3.0f && sp < cap) {
                b->state = GT_B_CUP;
                b->x = w->h->cup_x;
                b->y = w->h->cup_y;
                b->vx = b->vy = 0;
                b->cup_t = 0;
                ev_add(ev, GT_E_CUP, sp, -1, b->x, b->y);
                return;
            }
            if (d > 0.5f) {
                ax += ex / d * 1400.0f;
                ay += ey / d * 1400.0f;
            }
            if (ev && !(ev->bits & GT_E_LIP) && sp > cap) ev->bits |= GT_E_LIP;
        }
    }

    /* against a wall, the wall holds what pushes into it */
    {
        float d = gt_world_sdf(w, b->x, b->y);
        if (d < GT_BALL_R + 0.75f) {
            float nx = gt_world_sdf(w, b->x + 1, b->y) - gt_world_sdf(w, b->x - 1, b->y);
            float ny = gt_world_sdf(w, b->x, b->y + 1) - gt_world_sdf(w, b->x, b->y - 1);
            float l = sqrtf(nx * nx + ny * ny);
            if (l > 1e-5f) {
                nx /= l;
                ny /= l;
                float an = ax * nx + ay * ny;
                if (an < 0) {
                    ax -= an * nx;
                    ay -= an * ny;
                }
            }
        }
    }
    float sp = sqrtf(b->vx * b->vx + b->vy * b->vy);
    float mu = mu_of(mat);
    float acc = sqrtf(ax * ax + ay * ay);
    if (b->state == GT_B_REST) {
        if (acc <= mu * 1.05f) {
            b->vx = b->vy = 0;
            b->rest_t += dt;
            return;
        }
        b->state = GT_B_ROLL;
        b->rest_t = 0;
    }
    b->vx += ax * dt;
    b->vy += ay * dt;
    sp = sqrtf(b->vx * b->vx + b->vy * b->vy);
    if (sp > 0) {
        float dec = mu * dt + sp * DRAG * dt;
        float k = sp > dec ? (sp - dec) / sp : 0;
        b->vx *= k;
        b->vy *= k;
        sp *= k;
    }
    b->x += b->vx * dt;
    b->y += b->vy * dt;
    b->roll += sp * dt;

    /* the walls */
    for (int it = 0; it < 2; it++) {
        float d = gt_world_sdf(w, b->x, b->y);
        if (d >= GT_BALL_R) break;
        const float e = 1.0f;
        float nx = gt_world_sdf(w, b->x + e, b->y) - gt_world_sdf(w, b->x - e, b->y);
        float ny = gt_world_sdf(w, b->x, b->y + e) - gt_world_sdf(w, b->x, b->y - e);
        float l = sqrtf(nx * nx + ny * ny);
        if (l < 1e-5f) break;
        nx /= l;
        ny /= l;
        float hit = resolve(b, nx, ny, GT_BALL_R - d, 0, 0, E_WALL, 0);
        if (hit > 35) ev_add(ev, GT_E_WALL, hit, -1, b->x - nx * GT_BALL_R, b->y - ny * GT_BALL_R);
    }
    if (gt_world_sdf(w, b->x, b->y) < 0) {
        /* squeezed into a wall by something moving: back where it was hit from */
        b->x = b->last_x;
        b->y = b->last_y;
        b->vx = b->vy = 0;
    }

    int nm = gt_world_mat(w, b->x, b->y);
    if ((nm & 15) == GT_M_SAND && (b->mat & 15) != GT_M_SAND && sp > 60) ev_add(ev, GT_E_SAND, sp, -1, b->x, b->y);
    b->mat = (uint8_t)nm;
    b->z = gt_world_height(w, b->x, b->y);
    if ((nm & 15) == GT_M_WATER) {
        b->state = GT_B_SPLASH;
        ev_add(ev, GT_E_SPLASH, sp, -1, b->x, b->y);
        return;
    }
    sp = sqrtf(b->vx * b->vx + b->vy * b->vy);
    if (sp < REST_V && acc <= mu_of(nm) * 1.05f) {
        {
            b->vx = b->vy = 0;
            b->state = GT_B_REST;
            b->rest_t = dt;
            if (ev) ev->bits |= GT_E_STOP;
        }
    }
}

int gt_guide(const gt_world_t *w, float x, float y, float ang, float len, float after, float *pts)
{
    float dx = cosf(ang), dy = sinf(ang);
    pts[0] = x;
    pts[1] = y;
    float px = x, py = y, gone = 0;
    const float step = 3.0f;
    while (gone < len) {
        float nx = px + dx * step, ny = py + dy * step;
        if (gt_world_sdf(w, nx, ny) < GT_BALL_R) {
            pts[2] = px;
            pts[3] = py;
            float gxx = gt_world_sdf(w, px + 1, py) - gt_world_sdf(w, px - 1, py);
            float gyy = gt_world_sdf(w, px, py + 1) - gt_world_sdf(w, px, py - 1);
            float l = sqrtf(gxx * gxx + gyy * gyy);
            if (l < 1e-5f) return 2;
            gxx /= l;
            gyy /= l;
            float dn = dx * gxx + dy * gyy;
            float rx = dx - 2 * dn * gxx, ry = dy - 2 * dn * gyy;
            float qx = px, qy = py, g2 = 0;
            while (g2 < after) {
                float sx = qx + rx * step, sy = qy + ry * step;
                if (gt_world_sdf(w, sx, sy) < GT_BALL_R) break;
                qx = sx;
                qy = sy;
                g2 += step;
            }
            pts[4] = qx;
            pts[5] = qy;
            return 3;
        }
        px = nx;
        py = ny;
        gone += step;
    }
    pts[2] = px;
    pts[3] = py;
    return 2;
}

int gt_play_shot(gt_world_t *w, gt_ball_t *b, float ang, float power, float max_s)
{
    gt_ball_shoot(b, ang, power);
    int steps = (int)(max_s / GT_DT);
    for (int i = 0; i < steps; i++) {
        gt_step(w, b, NULL);
        if (gt_ball_done(b)) break;
    }
    return b->state;
}
