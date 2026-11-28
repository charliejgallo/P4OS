/*
 * CORSARIO - a ship under sail (see pr_boat.h)
 */
#include "pr_boat.h"

#include <math.h>
#include <string.h>

#define PI 3.14159265f

/* each class's best speed (m/s) and turn (rad/s at speed) */
static const float VMAX[PB_CLASSES] = { 11.0f, 10.0f, 8.2f };
static const float TURN[PB_CLASSES] = { 0.40f, 0.30f, 0.21f };
static const float HP[PB_CLASSES] = { 60.0f, 100.0f, 170.0f };

float prv_wrap(float a)
{
    while (a > PI) a -= 2 * PI;
    while (a < -PI) a += 2 * PI;
    return a;
}

static inline float clampf(float v, float a, float b)
{
    return v < a ? a : (v > b ? b : v);
}

static inline float smooth01(float t)
{
    t = clampf(t, 0, 1);
    return t * t * (3 - 2 * t);
}

void prv_init(pv_boat_t *b, int cls, float x, float y, float yaw)
{
    memset(b, 0, sizeof *b);
    b->cls = cls % PB_CLASSES;
    b->len = prb_length(b->cls);
    b->beam = prb_beam(b->cls);
    b->x = prw_wrap(x);
    b->y = prw_wrap(y);
    b->yaw = yaw;
    b->in_sail = 0.6f;
    b->sail = 0.6f;
    b->speed_k = b->turn_k = 1.0f;
    b->vmax = VMAX[b->cls];
    b->hp = b->hp_max = HP[b->cls];
    b->v = 2.0f;
    prv_axes(b);
}

float prv_polar(float a)
{
    a = fabsf(a);
    if (a < 0.72f) return 0;                                    /* in irons: under 41 degrees */
    if (a < 1.13f) return 0.65f * smooth01((a - 0.72f) / 0.41f); /* close hauled */
    if (a < 1.92f) return 0.65f + 0.35f * smooth01((a - 1.13f) / 0.79f);
    if (a < 2.62f) return 1.0f;                                 /* a broad reach */
    return 1.0f - 0.18f * smooth01((a - 2.62f) / (PI - 2.62f)); /* running before it */
}

void prv_axes(pv_boat_t *b)
{
    float cy = cosf(b->yaw), sy = sinf(b->yaw);
    float cp = cosf(b->pitch), sp = sinf(b->pitch);
    float roll = b->roll + b->heel + b->list;
    float cr = cosf(roll), sr = sinf(roll);
    float f0[3] = { cy, sy, 0 }, r0[3] = { sy, -cy, 0 }, u0[3] = { 0, 0, 1 };
    float u1[3];
    for (int k = 0; k < 3; k++) {
        b->f[k] = f0[k] * cp + u0[k] * sp;
        u1[k] = u0[k] * cp - f0[k] * sp;
    }
    for (int k = 0; k < 3; k++) {
        b->r[k] = r0[k] * cr - u1[k] * sr;
        b->u[k] = u1[k] * cr + r0[k] * sr;
    }
}

/* the sea under a point of the ship, x forward and y right of its middle */
static float sea_at(const pv_boat_t *b, const ps_sea_t *sea, float x, float y, float t)
{
    float cy = cosf(b->yaw), sy = sinf(b->yaw);
    float px = b->x + cy * x + sy * y, py = b->y + sy * x - cy * y;
    return prs_height(sea, px, py, t);
}

/* whether a point of the ship is over water deep enough */
static bool deep(const pv_boat_t *b, const pw_world_t *w, float x, float y)
{
    float cy = cosf(b->yaw), sy = sinf(b->yaw);
    float px = prw_wrap(b->x + cy * x + sy * y), py = prw_wrap(b->y + sy * x - cy * y);
    return prw_depth(w, px, py) > 1.1f;
}

void prv_step(pv_boat_t *b, const pw_world_t *w, const ps_sea_t *sea, float t, float dt)
{
    b->events = 0;
    prs_wind(w, t, &b->wind_dir, &b->wind);
    if (b->sunk) {
        b->v *= 1.0f - dt * 0.8f;
        b->sink += dt * 0.9f;
        b->pitch += (0.25f - b->pitch) * dt * 0.3f;
        b->list += (0.5f - b->list) * dt * 0.3f;
        prv_axes(b);
        return;
    }
    /* the hands, eased */
    float ds = b->in_sail - b->sail;
    float rate = 0.45f * dt;
    b->sail += ds > rate ? rate : ds < -rate ? -rate : ds;
    b->rud += (b->in_rud - b->rud) * clampf(dt * 5.0f, 0, 1);
    /* the wind off the bow: + when it comes from port */
    b->awa = prv_wrap(b->wind_dir + PI - b->yaw);
    b->eff = prv_polar(b->awa);
    float hpk = 0.55f + 0.45f * (b->hp / b->hp_max);
    float wk = sqrtf(b->wind / 8.0f);
    float target = b->vmax * b->eff * b->sail * wk * b->speed_k * hpk;
    /* the rudder hard over drags */
    target *= 1.0f - 0.12f * fabsf(b->rud);
    float acc = target > b->v ? 0.20f : 0.32f;
    if (b->eff == 0 && b->sail > 0.1f) acc = 0.45f;              /* the sails aback stop her */
    b->v += (target - b->v) * clampf(acc * dt, 0, 1);
    /* turning: the rudder bites with the way she has on */
    float bite = clampf(b->v / 3.5f, 0.3f, 1.0f);
    float want = -b->rud * TURN[b->cls] * b->turn_k * bite;
    /* stopped head to wind, the wind pushes the bow off to one side (the
     * side the rudder asks, or away from where it comes from) */
    if (b->eff < 0.25f && b->v < 2.5f && b->sail > 0.1f) {
        float side = fabsf(b->rud) > 0.2f ? -b->rud : (b->awa > 0 ? -1.0f : 1.0f);
        want += side * 0.16f;
    }
    b->yawrate += (want - b->yawrate) * clampf(dt * 1.6f, 0, 1);
    b->yaw = prv_wrap(b->yaw + b->yawrate * dt);
    /* where she goes: ahead, and a little to leeward */
    float cy = cosf(b->yaw), sy = sinf(b->yaw);
    float lee = b->wind * 0.018f * b->sail * sinf(b->awa);
    float nx = b->x + (cy * b->v + sy * lee) * dt, ny = b->y + (sy * b->v - cy * lee) * dt;
    float ox = b->x, oy = b->y;
    b->x = prw_wrap(nx);
    b->y = prw_wrap(ny);
    /* the ground: the bow or a side over the shallows */
    float hl = b->len * 0.46f, hb = b->beam * 0.4f;
    bool hit = !deep(b, w, hl, 0) || !deep(b, w, hl * 0.5f, hb) || !deep(b, w, hl * 0.5f, -hb) ||
               !deep(b, w, -hl * 0.8f, 0);
    if (hit) {
        float sp = fabsf(b->v);
        b->x = ox;
        b->y = oy;
        if (b->scrape_t <= 0) {
            b->events |= sp > 2.0f ? PV_EV_AGROUND : PV_EV_SCRAPE;
            if (sp > 2.0f) b->hp -= (sp - 2.0f) * 2.2f;
            b->scrape_t = 0.8f;
        }
        b->v = -0.25f * b->v - 0.4f;
        if (!deep(b, w, hl, 0)) b->yawrate += (b->rud >= 0 ? -0.08f : 0.08f);
    }
    if (b->scrape_t > 0) b->scrape_t -= dt;
    /* the heel: away from the wind with the sails' push, out of the turns */
    float want_heel = sinf(b->awa) * b->eff * b->sail * 0.13f * wk - b->yawrate * b->v * 0.05f;
    b->heel += (clampf(want_heel, -0.3f, 0.3f) - b->heel) * clampf(dt * 1.2f, 0, 1);
    b->list = (1.0f - b->hp / b->hp_max) * 0.12f;
    /* riding the waves: springs to the sea under her */
    float sb = sea_at(b, sea, hl * 0.85f, 0, t), ss = sea_at(b, sea, -hl * 0.85f, 0, t);
    float sp_ = sea_at(b, sea, 0, -b->beam * 0.5f, t), sst = sea_at(b, sea, 0, b->beam * 0.5f, t);
    float sm = sea_at(b, sea, 0, 0, t);
    float zt = (sb + ss + sp_ + sst + sm * 2.0f) / 6.0f - (1.0f - b->hp / b->hp_max) * 0.5f;
    float pt = atan2f(sb - ss, hl * 1.7f), rt = atan2f(sp_ - sst, b->beam);
    b->zv += ((zt - b->z) * 9.0f - b->zv * 4.5f) * dt;
    b->z += b->zv * dt;
    b->pv += ((pt - b->pitch) * 7.0f - b->pv * 3.6f) * dt;
    b->pitch += b->pv * dt;
    b->rv += ((rt - b->roll) * 5.0f - b->rv * 2.4f) * dt;
    b->roll += b->rv * dt;
    /* the rig: the yards braced to the wind, the sails full or flapping */
    float aa = fabsf(b->awa);
    float brace = clampf((PI - aa) * 0.55f, 0, 0.72f);
    b->trim += ((b->awa > 0 ? brace : -brace) - b->trim) * clampf(dt * 1.5f, 0, 1);
    float fill = b->eff > 0 ? clampf(0.25f + b->eff * wk, 0.2f, 1.1f) : 0.05f;
    b->fill += (fill - b->fill) * clampf(dt * 2.0f, 0, 1);
    float fl = clampf(1.0f - b->eff / 0.25f, 0, 1);
    b->flutter += (fl - b->flutter) * clampf(dt * 2.0f, 0, 1);
    b->flag_a = prv_wrap(b->wind_dir - b->yaw);
    if (b->hp <= 0) {
        b->hp = 0;
        b->sunk = true;
    }
    prv_axes(b);
}

void prv_pose(const pv_boat_t *b, pb_pose_t *ps, float t, float wl)
{
    ps->p[0] = b->x;
    ps->p[1] = b->y;
    ps->p[2] = wl + b->z - b->sink;
    for (int k = 0; k < 3; k++) {
        ps->f[k] = b->f[k];
        ps->r[k] = b->r[k];
        ps->u[k] = b->u[k];
    }
    ps->cls = b->cls;
    ps->sail_set = b->sail;
    ps->trim = b->trim;
    ps->fill = b->fill;
    ps->flutter = b->flutter * (b->sail > 0.06f ? 1.0f : 0.0f);
    ps->flag_a = b->flag_a;
    ps->t = t;
    ps->damage = 1.0f - b->hp / b->hp_max;
}

void prv_camera(pv_boat_t *b, const pw_world_t *w, float dt, float t, pr_cam_t *cam)
{
    cam->time = t;
    cam->tanfov = 0.80f;
    cam->flash = 0;
    float k = clampf(dt * 1.8f, 0, 1);
    if (!b->cam_ok) {
        b->cam_yaw = b->yaw;
        b->cam_ok = true;
        k = 1;
    }
    b->cam_yaw = prv_wrap(b->cam_yaw + prv_wrap(b->yaw - b->cam_yaw) * k);
    float wl = w->water;
    float cy = cosf(b->cam_yaw), sy = sinf(b->cam_yaw);
    float back, up, ahead, look_z;
    switch (b->view) {
    case PV_FAR: back = b->len * 2.7f + 20.0f, up = 26.0f, ahead = 30.0f, look_z = 3.0f; break;
    case PV_DECK: {
        /* on the quarterdeck, behind the wheel */
        float eye[3] = { -b->len * 0.40f, 0, 5.6f + b->len * 0.03f };
        float ex = b->x, ey = b->y, ez = wl + b->z - b->sink;
        ex += b->f[0] * eye[0] + b->u[0] * eye[2];
        ey += b->f[1] * eye[0] + b->u[1] * eye[2];
        ez += b->f[2] * eye[0] + b->u[2] * eye[2];
        cam->x = prw_wrap(ex);
        cam->y = prw_wrap(ey);
        cam->z = ez;
        cam->yaw = b->yaw;
        cam->pitch = -0.06f + b->pitch * 0.6f;
        cam->tanfov = 0.92f;
        return;
    }
    default: back = b->len * 1.45f + 10.0f, up = 12.5f, ahead = 26.0f, look_z = 4.0f; break;
    }
    float ex = b->x - cy * back, ey = b->y - sy * back;
    float ez = wl + up + b->z * 0.25f;
    /* never under the land behind */
    float g = prw_height(w, prw_wrap(ex), prw_wrap(ey)) + 3.0f;
    if (ez < g) ez = g;
    float tx = b->x + cy * ahead, ty = b->y + sy * ahead, tz = wl + look_z;
    float dx = tx - ex, dy = ty - ey, dz = tz - ez;
    cam->x = prw_wrap(ex);
    cam->y = prw_wrap(ey);
    cam->z = ez;
    cam->yaw = atan2f(dy, dx);
    cam->pitch = atan2f(dz, sqrtf(dx * dx + dy * dy));
}
