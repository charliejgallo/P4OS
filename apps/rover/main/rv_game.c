/*
 * EXPLORADOR - the drive (see rv_game.h)
 */
#include "rv_game.h"

#include <math.h>
#include <string.h>

#define WX 1.35f
#define WY 1.08f
#define WR 0.55f

static float rnd(rg_game_t *g)
{
    g->rng ^= g->rng << 13;
    g->rng ^= g->rng >> 17;
    g->rng ^= g->rng << 5;
    return (float)(g->rng & 0xFFFFFF) * (1.0f / 16777216.0f);
}

static float wrap_pi(float a)
{
    while (a > 3.14159265f) a -= 6.2831853f;
    while (a < -3.14159265f) a += 6.2831853f;
    return a;
}

static float clampf(float v, float a, float b)
{
    return v < a ? a : v > b ? b : v;
}

static const float FOE_HP[RM_KINDS] = { 0, 2, 6, 4, 7 };
static const float FOE_R[RM_KINDS] = { 0, 0.8f, 1.3f, 2.2f, 2.8f };     /* how near a shot must pass */
static const float FOE_V[RM_KINDS] = { 0, 3.2f, 2.0f, 8.5f, 11.0f };

/* the planet's creatures, by how often they come */
static int pick_kind(rg_game_t *g, int world)
{
    float r = rnd(g);
    switch (world) {
    case RW_ESCARCHA: return r < 0.82f ? RM_ROBOT : RM_SAUCER;
    case RW_ESPORA: return r < 0.7f ? RM_SPIDER : r < 0.88f ? RM_MARTIAN : RM_SAUCER;
    default: return r < 0.85f ? RM_MARTIAN : RM_SAUCER;
    }
}

static void spawn(rg_game_t *g, const rw_world_t *w, int kind, float ang, float dist)
{
    for (int i = 0; i < RG_FOES; i++) {
        rg_foe_t *f = &g->foe[i];
        if (f->on) continue;
        for (int tries = 0; tries < 12; tries++) {
            float x = rvw_wrap(g->r.x + rvr_cos(ang) * dist), y = rvw_wrap(g->r.y + rvr_sin(ang) * dist);
            if (rvw_liquid(w, x, y)) {
                ang += 0.5f;
                continue;
            }
            memset(f, 0, sizeof *f);
            f->on = true;
            f->kind = kind;
            f->x = x;
            f->y = y;
            f->z = rvw_height(w, x, y);
            f->yaw = ang + 3.14159f;
            f->hp = FOE_HP[kind];
            f->shot_t = 1.0f + rnd(g) * 2.0f;
            f->orbit = rnd(g) < 0.5f ? -1.0f : 1.0f;
            f->gait = rnd(g) * 6.28f;
            return;
        }
        return;
    }
}

void rvg_start(rg_game_t *g, const rw_world_t *w)
{
    uint32_t keep = g->rng ? g->rng : 0x2545F491u;
    bool ap = g->autopilot;
    int st = g->staged;
    memset(g, 0, sizeof *g);
    g->rng = keep;
    g->autopilot = ap || st;
    g->staged = st;
    g->stage_yaw = w->start_yaw;
    rvf_parts_reset(&g->parts);
    rg_rover_t *r = &g->r;
    r->x = w->start[0];
    r->y = w->start[1];
    r->yaw = w->start_yaw;
    r->z = rvw_height(w, r->x, r->y);
    r->armor = 1.0f;
    r->f[0] = rvr_cos(r->yaw);
    r->f[1] = rvr_sin(r->yaw);
    r->r[0] = r->f[1];
    r->r[1] = -r->f[0];
    r->u[2] = 1;
    g->total = RG_HUNT;
    /* a few ahead, in sight from the start; the rest round about */
    for (int k = 0; k < (st ? 6 : 4); k++)
        spawn(g, w, pick_kind(g, w->kind), r->yaw + (rnd(g) - 0.5f) * (st ? 0.8f : 1.0f), (st ? 30.0f : 45.0f) + rnd(g) * (st ? 35.0f : 50.0f));
    for (int k = 0; k < 3; k++) spawn(g, w, pick_kind(g, w->kind), rnd(g) * 6.28f, 90.0f + rnd(g) * 60.0f);
}

void rvg_rover_pose(const rg_game_t *g, rm_pose_t *ps, bool night)
{
    const rg_rover_t *r = &g->r;
    memset(ps, 0, sizeof *ps);
    ps->kind = RM_ROVER;
    ps->p[0] = r->x;
    ps->p[1] = r->y;
    ps->p[2] = r->z;
    memcpy(ps->f, r->f, sizeof ps->f);
    memcpy(ps->r, r->r, sizeof ps->r);
    memcpy(ps->u, r->u, sizeof ps->u);
    ps->t = g->t;
    ps->paint = 0xE8A030;
    ps->trim = 0x2C5E9E;
    ps->aim_yaw = r->aim_yaw;
    ps->aim_pitch = r->aim_pitch;
    ps->steer = r->steer;
    ps->roll = r->roll;
    memcpy(ps->wheel_z, r->wheel_z, sizeof ps->wheel_z);
    ps->muzzle = r->muzzle;
    ps->hurt = r->hurt;
    ps->lights = night;
}

void rvg_foe_pose(const rg_game_t *g, int i, rm_pose_t *ps)
{
    const rg_foe_t *f = &g->foe[i];
    memset(ps, 0, sizeof *ps);
    ps->kind = f->kind;
    ps->p[0] = f->x;
    ps->p[1] = f->y;
    ps->p[2] = f->z;
    ps->f[0] = rvr_cos(f->yaw);
    ps->f[1] = rvr_sin(f->yaw);
    ps->r[0] = ps->f[1];
    ps->r[1] = -ps->f[0];
    ps->u[2] = 1;
    ps->t = f->t;
    ps->gait = f->gait;
    ps->stride = clampf(f->v / (FOE_V[f->kind] > 0 ? FOE_V[f->kind] : 1), 0, 1);
    ps->hurt = f->hurt;
    ps->muzzle = f->muzzle;
}

/* the turret's way in the world */
static void gun_dir(const rg_rover_t *r, float d[3])
{
    float ca = rvr_cos(r->aim_yaw), sa = rvr_sin(r->aim_yaw), cp = rvr_cos(r->aim_pitch), sp = rvr_sin(r->aim_pitch);
    for (int k = 0; k < 3; k++) d[k] = (r->f[k] * ca - r->r[k] * sa) * cp + r->u[k] * sp;
}

void rvg_aim_point(const rg_game_t *g, float out[3])
{
    const rg_rover_t *r = &g->r;
    float d[3];
    gun_dir(r, d);
    float o[3] = { r->x - r->f[0] * 1.15f, r->y - r->f[1] * 1.15f, r->z + 1.9f };
    for (int k = 0; k < 3; k++) out[k] = o[k] + d[k] * 45.0f;
}

static void shoot(rg_game_t *g, const float p[3], const float v[3], bool mine, uint16_t col)
{
    for (int i = 0; i < RG_SHOTS; i++) {
        rg_shot_t *s = &g->shot[i];
        if (s->on) continue;
        s->on = true;
        s->mine = mine;
        memcpy(s->p, p, sizeof s->p);
        memcpy(s->v, v, sizeof s->v);
        s->life = mine ? 1.1f : 3.0f;
        s->col = col;
        return;
    }
}

static void blast(rg_game_t *g, rg_foe_t *f)
{
    float h = rvm_height(f->kind);
    float c[3] = { f->x, f->y, f->z + h * 0.6f };
    rf_parts_t *ps = &g->parts;
    rvf_burst(ps, RF_FLASH, c, 1, 0.2f, 0, 0.35f, 4.0f + h, 0xFFF0);
    rvf_burst(ps, RF_FIRE, c, 12, 1.2f, 6.0f, 0.9f, 1.4f, 0);
    rvf_burst(ps, RF_SMOKE, c, 8, 1.5f, 2.5f, 2.2f, 1.6f, 0);
    rvf_burst(ps, RF_SPARK, c, 18, 0.5f, 16.0f, 0.8f, 0.12f, 0xFE60);
    uint16_t deb = f->kind == RM_MARTIAN ? rvr_565(0xC8CED8) : f->kind == RM_SPIDER ? rvr_565(0x2E2236) : rvr_565(0x5E646E);
    rvf_burst(ps, RF_DEBRIS, c, 10, 0.6f, 9.0f, 1.6f, 0.22f, deb);
    if (f->kind == RM_MARTIAN || f->kind == RM_SPIDER)
        rvf_burst(ps, RF_GOO, c, 10, 0.5f, 7.0f, 1.2f, 0.16f, f->kind == RM_MARTIAN ? rvr_565(0x62D44A) : rvr_565(0x56F07A));
    float dx = rvw_d(f->x - g->r.x), dy = rvw_d(f->y - g->r.y);
    if (dx * dx + dy * dy < 120.0f * 120.0f) g->flash = 0.6f;
    f->on = false;
    g->kills++;
    g->events |= RG_EV_BLAST;
}

static void step_shots(rg_game_t *g, const rw_world_t *w, float dt)
{
    rg_rover_t *r = &g->r;
    for (int i = 0; i < RG_SHOTS; i++) {
        rg_shot_t *s = &g->shot[i];
        if (!s->on) continue;
        float o[3] = { s->p[0], s->p[1], s->p[2] };
        for (int k = 0; k < 3; k++) s->p[k] += s->v[k] * dt;
        s->life -= dt;
        if (s->life <= 0) {
            s->on = false;
            continue;
        }
        float gz = rvw_height(w, rvw_wrap(s->p[0]), rvw_wrap(s->p[1]));
        if (s->p[2] < gz) {
            float q[3] = { s->p[0], s->p[1], gz + 0.2f };
            rvf_burst(&g->parts, RF_SPARK, q, 6, 0.3f, 7.0f, 0.4f, 0.1f, s->col);
            rvf_burst(&g->parts, RF_DUST, q, 2, 0.5f, 1.5f, 0.9f, 0.8f, rvr_565(0x8A7A6A));
            s->on = false;
            continue;
        }
        float seg[3] = { s->p[0] - o[0], s->p[1] - o[1], s->p[2] - o[2] };
        float sl2 = seg[0] * seg[0] + seg[1] * seg[1] + seg[2] * seg[2];
        if (s->mine) {
            for (int j = 0; j < RG_FOES; j++) {
                rg_foe_t *f = &g->foe[j];
                if (!f->on) continue;
                float hz = f->kind == RM_SAUCER ? 3.3f : rvm_height(f->kind) * 0.55f;
                float c[3] = { o[0] + rvw_d(f->x - o[0]), o[1] + rvw_d(f->y - o[1]), f->z + hz };
                float t = sl2 > 0 ? ((c[0] - o[0]) * seg[0] + (c[1] - o[1]) * seg[1] + (c[2] - o[2]) * seg[2]) / sl2 : 0;
                t = clampf(t, 0, 1);
                float d[3] = { o[0] + seg[0] * t - c[0], o[1] + seg[1] * t - c[1], o[2] + seg[2] * t - c[2] };
                float rr = FOE_R[f->kind];
                if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > rr * rr) continue;
                float q[3] = { c[0] + d[0], c[1] + d[1], c[2] + d[2] };
                rvf_burst(&g->parts, RF_SPARK, q, 8, 0.2f, 9.0f, 0.4f, 0.1f, 0xFFF0);
                f->hp -= 1;
                f->hurt = 1;
                s->on = false;
                g->events |= RG_EV_HIT;
                if (f->hp <= 0) blast(g, f);
                break;
            }
        } else {
            float dx = rvw_d(r->x - s->p[0]), dy = rvw_d(r->y - s->p[1]), dz = r->z + 1.1f - s->p[2];
            if (dx * dx + dy * dy + dz * dz < 2.2f * 2.2f) {
                rvf_burst(&g->parts, RF_SPARK, s->p, 10, 0.3f, 8.0f, 0.5f, 0.12f, s->col);
                r->armor -= 0.035f;
                r->hurt = 1;
                s->on = false;
                g->events |= RG_EV_HURT;
            }
        }
    }
}

static void step_foes(rg_game_t *g, const rw_world_t *w, float dt)
{
    rg_rover_t *r = &g->r;
    int alive = 0;
    for (int i = 0; i < RG_FOES; i++) {
        rg_foe_t *f = &g->foe[i];
        if (!f->on) continue;
        alive++;
        f->t += dt;
        f->hurt -= dt * 4.0f;
        if (f->hurt < 0) f->hurt = 0;
        f->muzzle -= dt * 6.0f;
        if (f->muzzle < 0) f->muzzle = 0;
        float dx = rvw_d(r->x - f->x), dy = rvw_d(r->y - f->y);
        float dist = sqrtf(dx * dx + dy * dy) + 1e-3f;
        float to = atan2f(dy, dx);
        /* where it wants to be: the spider at the rover, the others at
         * their range, circling */
        float keep = f->kind == RM_SPIDER ? 3.0f : f->kind == RM_MARTIAN ? 28.0f : f->kind == RM_ROBOT ? 40.0f : 34.0f;
        float vmax = FOE_V[f->kind];
        float head, want;
        if (dist > keep * 1.25f) {
            head = to;
            want = vmax;
        } else if (dist < keep * 0.8f && f->kind != RM_SPIDER) {
            head = to + 3.14159f;
            want = vmax * 0.6f;
        } else {
            head = to + f->orbit * 1.45f;
            want = f->kind == RM_SPIDER ? vmax * 0.2f : vmax * 0.55f;
        }
        if (f->kind == RM_SAUCER) {
            head = to + f->orbit * 1.2f;
            want = vmax;
        }
        float face = f->kind == RM_SAUCER ? head : (dist < keep * 1.6f ? to : head);
        float turn = wrap_pi(face - f->yaw);
        float rate = f->kind == RM_SPIDER ? 3.5f : 2.0f;
        f->yaw = wrap_pi(f->yaw + clampf(turn, -rate * dt, rate * dt));
        f->v += (want - f->v) * clampf(dt * 2.5f, 0, 1);
        float nx = rvw_wrap(f->x + rvr_cos(head) * f->v * dt), ny = rvw_wrap(f->y + rvr_sin(head) * f->v * dt);
        if (f->kind != RM_SAUCER && rvw_liquid(w, nx, ny)) {
            f->orbit = -f->orbit;
            f->v *= 0.3f;
        } else {
            f->x = nx;
            f->y = ny;
        }
        float gz = rvw_height(w, f->x, f->y);
        f->z += (gz - f->z) * clampf(dt * 10.0f, 0, 1);
        static const float GAIT[RM_KINDS] = { 0, 4.8f, 2.4f, 1.6f, 0 };
        f->gait += f->v * dt * GAIT[f->kind];
        /* shots: martians, robots and saucers from their range */
        f->shot_t -= dt;
        if (f->kind != RM_SPIDER && f->shot_t <= 0 && dist < 95.0f) {
            float hz = f->kind == RM_ROBOT ? 2.3f : f->kind == RM_SAUCER ? 3.0f : 1.2f;
            float p[3] = { f->x + rvr_cos(f->yaw) * 0.8f, f->y + rvr_sin(f->yaw) * 0.8f, f->z + hz };
            float sp = f->kind == RM_ROBOT ? 48.0f : 38.0f;
            float tz = r->z + 1.1f - p[2];
            float t = dist / sp;
            float aim[3] = { dx + r->f[0] * r->v * t, dy + r->f[1] * r->v * t, tz };
            float l = sqrtf(aim[0] * aim[0] + aim[1] * aim[1] + aim[2] * aim[2]);
            float v[3] = { aim[0] / l * sp, aim[1] / l * sp, aim[2] / l * sp };
            uint16_t col = f->kind == RM_ROBOT ? rvr_565(0xFF6A2A) : f->kind == RM_SAUCER ? rvr_565(0xFF50E0) : rvr_565(0x8CFF4A);
            shoot(g, p, v, false, col);
            f->muzzle = 1;
            f->shot_t = (f->kind == RM_ROBOT ? 1.3f : 2.0f) + rnd(g) * 1.6f;
            g->events |= RG_EV_ZAP;
        }
        if (f->kind == RM_SPIDER && dist < 5.0f) {
            r->armor -= 0.08f * dt;
            r->hurt = 0.5f;
        }
    }
    /* more come while the hunt lasts */
    g->respawn -= dt;
    if (alive < 7 && g->respawn <= 0) {
        spawn(g, w, pick_kind(g, w->kind), rnd(g) * 6.28f, 110.0f + rnd(g) * 50.0f);
        g->respawn = 2.5f;
    }
}

/* development: drive about, keep the nearest creature at range, fire at it */
static void autopilot(rg_game_t *g, const rw_world_t *w)
{
    rg_rover_t *r = &g->r;
    int best = -1;
    float bd = 1e9f;
    for (int i = 0; i < RG_FOES; i++) {
        const rg_foe_t *f = &g->foe[i];
        if (!f->on) continue;
        float dx = rvw_d(f->x - r->x), dy = rvw_d(f->y - r->y);
        float d = dx * dx + dy * dy;
        if (d < bd) {
            bd = d;
            best = i;
        }
    }
    float head = r->yaw + 0.3f * rvr_sin(g->t * 0.2f);
    g->in_aim = false;
    g->in_fire = false;
    if (g->staged) {
        /* the way the planet's sky was set for, slowly, firing at what is near */
        if (best >= 0) {
            const rg_foe_t *f = &g->foe[best];
            float rel = wrap_pi(atan2f(rvw_d(f->y - r->y), rvw_d(f->x - r->x)) - r->yaw);
            g->in_aim_x = -rvr_sin(rel);
            g->in_aim_y = rvr_cos(rel);
            /* standing, it lets them come close first */
            g->in_aim = bd < (g->staged == 2 ? 14.0f * 14.0f : 110.0f * 110.0f);
        }
        g->in_steer = clampf(wrap_pi(g->stage_yaw + 0.12f * rvr_sin(g->t * 0.4f) - r->yaw) * 1.5f, -1, 1);
        g->in_throttle = g->staged == 2 ? 0.0f : 0.32f;
        return;
    }
    if (best >= 0) {
        const rg_foe_t *f = &g->foe[best];
        float dx = rvw_d(f->x - r->x), dy = rvw_d(f->y - r->y);
        float to = atan2f(dy, dx);
        float d = sqrtf(bd);
        head = d > 45.0f ? to : to + 1.2f;
        float rel = wrap_pi(to - r->yaw);
        g->in_aim_x = -rvr_sin(rel);
        g->in_aim_y = rvr_cos(rel);
        g->in_aim = d < 120.0f;
    }
    /* away from the pools */
    float ax = rvw_wrap(r->x + rvr_cos(head) * 14.0f), ay = rvw_wrap(r->y + rvr_sin(head) * 14.0f);
    if (rvw_liquid(w, ax, ay) || rvw_height(w, ax, ay) > r->z + 6.0f) head += 1.4f;
    float e = wrap_pi(head - r->yaw);
    g->in_steer = clampf(e * 1.5f, -1, 1);
    g->in_throttle = 0.75f;
}

void rvg_step(rg_game_t *g, const rw_world_t *w, float dt)
{
    rg_rover_t *r = &g->r;
    g->t += dt;
    if (g->autopilot) autopilot(g, w);
    /* the engine, the slope, the brakes */
    float thr = clampf(g->in_throttle, -1, 1);
    float hF = rvw_height(w, rvw_wrap(r->x + r->f[0] * 1.6f), rvw_wrap(r->y + r->f[1] * 1.6f));
    float hB = rvw_height(w, rvw_wrap(r->x - r->f[0] * 1.6f), rvw_wrap(r->y - r->f[1] * 1.6f));
    float slope = (hF - hB) / 3.2f;
    float acc = thr * (thr * r->v < 0 ? 18.0f : 9.0f) - 9.8f * 0.55f * slope - r->v * 0.22f;
    if (fabsf(thr) < 0.05f) acc -= r->v * 1.4f;
    r->v = clampf(r->v + acc * dt, -7.0f, 21.0f);
    float st = clampf(g->in_steer, -1, 1) * (0.55f - clampf(fabsf(r->v) / 21.0f, 0, 1) * 0.25f);
    r->steer += (st - r->steer) * clampf(dt * 6.0f, 0, 1);
    r->yaw = wrap_pi(r->yaw + r->v * rvr_sin(r->steer) / rvr_cos(r->steer) / (2.0f * WX) * dt);
    float fx = rvr_cos(r->yaw), fy = rvr_sin(r->yaw);
    float nx = rvw_wrap(r->x + fx * r->v * dt), ny = rvw_wrap(r->y + fy * r->v * dt);
    /* a wall: the ground two metres ahead (or behind) rising more than it can climb */
    float sg = r->v > 0 ? 1.0f : -1.0f;
    float hw = rvw_height(w, rvw_wrap(r->x + fx * 2.6f * sg), rvw_wrap(r->y + fy * 2.6f * sg));
    bool wall = hw - rvw_height(w, r->x, r->y) > 1.6f;
    if (wall) {
        r->v *= -0.25f;
    } else if (rvw_liquid(w, rvw_wrap(nx + fx * 2.0f * sg), rvw_wrap(ny + fy * 2.0f * sg))) {
        r->v *= -0.3f;
    } else {
        r->x = nx;
        r->y = ny;
    }
    r->roll += r->v * dt / WR;
    /* the body on the four wheels' ground */
    float rx = fy, ry = -fx;
    float h[4];
    for (int i = 0; i < 4; i++) {
        float x = i < 2 ? WX : -WX, y = (i & 1) ? WY : -WY;
        h[i] = rvw_height(w, rvw_wrap(r->x + fx * x + rx * y), rvw_wrap(r->y + fy * x + ry * y));
    }
    float mean = (h[0] + h[1] + h[2] + h[3]) * 0.25f;
    float pz = ((h[0] + h[1]) - (h[2] + h[3])) / (4.0f * WX);
    float rz = ((h[1] + h[3]) - (h[0] + h[2])) / (4.0f * WY);
    r->z += (mean - r->z) * clampf(dt * 14.0f, 0, 1);
    float f[3] = { fx, fy, pz }, rr[3] = { rx, ry, rz };
    float lf = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]), lr = sqrtf(rr[0] * rr[0] + rr[1] * rr[1] + rr[2] * rr[2]);
    for (int k = 0; k < 3; k++) {
        f[k] /= lf;
        rr[k] /= lr;
    }
    float u[3] = { rr[1] * f[2] - rr[2] * f[1], rr[2] * f[0] - rr[0] * f[2], rr[0] * f[1] - rr[1] * f[0] };
    float lu = sqrtf(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
    for (int k = 0; k < 3; k++) {
        u[k] /= lu;
        float a = clampf(dt * 8.0f, 0, 1);
        r->f[k] += (f[k] - r->f[k]) * a;
        r->u[k] += (u[k] - r->u[k]) * a;
    }
    /* r again from f and u, so the frame stays square */
    r->r[0] = r->f[1] * r->u[2] - r->f[2] * r->u[1];
    r->r[1] = r->f[2] * r->u[0] - r->f[0] * r->u[2];
    r->r[2] = r->f[0] * r->u[1] - r->f[1] * r->u[0];
    for (int i = 0; i < 4; i++) {
        float x = i < 2 ? WX : -WX, y = (i & 1) ? WY : -WY;
        float plane = mean + pz * x + rz * y;
        r->wheel_z[i] = clampf(h[i] - plane, -0.3f, 0.3f);
    }
    /* dust behind the back wheels */
    if (fabsf(r->v) > 3.0f && rvf_rand(&g->parts) < fabsf(r->v) * dt * 3.0f) {
        static const uint32_t DUST[RW_WORLDS] = { 0xC8845A, 0xE8EEFF, 0x9A6AC8 };
        for (int s = 0; s < 2; s++) {
            float q[3] = { r->x - fx * WX + rx * (s ? WY : -WY), r->y - fy * WX + ry * (s ? WY : -WY), r->z + 0.3f };
            float v[3] = { -fx * r->v * 0.15f, -fy * r->v * 0.15f, 1.2f };
            rvf_add(&g->parts, RF_DUST, q, v, 1.1f, 0.45f, rvr_565(DUST[w->kind % RW_WORLDS]));
        }
    }
    /* the turret: towards the right cross, up to the nearest creature it faces */
    if (g->in_aim) {
        float want = atan2f(-g->in_aim_x, g->in_aim_y);
        float e = wrap_pi(want - r->aim_yaw);
        r->aim_yaw = wrap_pi(r->aim_yaw + clampf(e, -4.5f * dt, 4.5f * dt));
    }
    r->aim_yaw = wrap_pi(r->aim_yaw + g->in_turn * dt);
    {
        float gy = r->yaw + r->aim_yaw, best = 0.35f, pitch = 0.03f;
        for (int i = 0; i < RG_FOES; i++) {
            const rg_foe_t *fo = &g->foe[i];
            if (!fo->on) continue;
            float dx = rvw_d(fo->x - r->x), dy = rvw_d(fo->y - r->y);
            float d = sqrtf(dx * dx + dy * dy);
            if (d > 150.0f || d < 2.0f) continue;
            float off = fabsf(wrap_pi(atan2f(dy, dx) - gy));
            if (off > best) continue;
            best = off;
            float hz = fo->kind == RM_SAUCER ? 3.3f : rvm_height(fo->kind) * 0.55f;
            pitch = atan2f(fo->z + hz - (r->z + 1.9f), d);
        }
        pitch = clampf(pitch, -0.2f, 0.6f);
        r->aim_pitch += (pitch - r->aim_pitch) * clampf(dt * 6.0f, 0, 1);
    }
    /* the guns: fire while the cross is held (when the turret is round),
     * or by the button; they heat */
    r->reload -= dt;
    r->muzzle -= dt * 8.0f;
    if (r->muzzle < 0) r->muzzle = 0;
    r->heat -= dt * 0.28f;
    if (r->heat < 0) r->heat = 0;
    if (r->hot && r->heat < 0.45f) r->hot = false;
    bool want_fire = g->in_fire;
    if (g->in_aim) {
        float want = atan2f(-g->in_aim_x, g->in_aim_y);
        if (fabsf(wrap_pi(want - r->aim_yaw)) < 0.3f) want_fire = true;
    }
    if (want_fire && r->reload <= 0 && !r->hot) {
        rm_pose_t ps;
        rvg_rover_pose(g, &ps, false);
        float m[2][3], d[3];
        rvm_muzzle(&ps, m);
        gun_dir(r, d);
        const float *mm = m[r->barrel];
        float p[3];
        for (int k = 0; k < 3; k++) p[k] = (k == 0 ? r->x : k == 1 ? r->y : r->z) + r->f[k] * mm[0] + r->r[k] * mm[1] + r->u[k] * mm[2];
        float v[3] = { d[0] * 150.0f + r->f[0] * r->v, d[1] * 150.0f + r->f[1] * r->v, d[2] * 150.0f };
        shoot(g, p, v, true, rvr_565(0x7CF4FF));
        r->barrel ^= 1;
        r->reload = 0.13f;
        r->muzzle = 1;
        r->heat += 0.04f;
        if (r->heat >= 1.0f) {
            r->heat = 1.0f;
            r->hot = true;
        }
        g->events |= RG_EV_FIRE;
    }
    r->hurt -= dt * 3.0f;
    if (r->hurt < 0) r->hurt = 0;
    /* the sample's armour mends itself */
    r->armor = clampf(r->armor + dt * 0.015f, 0.15f, 1.0f);
    step_foes(g, w, dt);
    step_shots(g, w, dt);
    rvf_parts_step(&g->parts, w, dt);
    g->flash -= dt * 2.0f;
    if (g->flash < 0) g->flash = 0;
}

void rvg_showcase(rg_game_t *g, const rw_world_t *w)
{
    rg_rover_t *r = &g->r;
    memset(g->foe, 0, sizeof g->foe);
    memset(g->shot, 0, sizeof g->shot);
    r->v = 0;
    r->aim_yaw = 0.55f;
    r->aim_pitch = 0.12f;
    r->steer = 0.25f;
    float fx = rvr_cos(r->yaw), fy = rvr_sin(r->yaw), rx = fy, ry = -fx;
    static const int K[4] = { RM_MARTIAN, RM_ROBOT, RM_SPIDER, RM_SAUCER };
    static const float AHEAD[4] = { 1.5f, -3.5f, -1.0f, -9.0f }, SIDE[4] = { -3.6f, -7.6f, 5.8f, -1.5f };
    for (int i = 0; i < 4; i++) {
        rg_foe_t *f = &g->foe[i];
        f->on = true;
        f->kind = K[i];
        f->x = rvw_wrap(r->x + fx * AHEAD[i] + rx * SIDE[i]);
        f->y = rvw_wrap(r->y + fy * AHEAD[i] + ry * SIDE[i]);
        f->z = rvw_height(w, f->x, f->y);
        /* towards the camera of the showcase (ahead and to the left) */
        float cx = r->x + fx * 13.0f + rx * -5.0f, cy = r->y + fy * 13.0f + ry * -5.0f;
        f->yaw = atan2f(rvw_d(cy - f->y), rvw_d(cx - f->x)) + (i == 2 ? 0.35f : 0.0f);
        f->hp = 9;
        f->t = (float)i;
        f->gait = 0.8f;
        f->v = 0;
    }
}
