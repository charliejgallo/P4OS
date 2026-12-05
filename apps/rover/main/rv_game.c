/*
 * EXPLORADOR - the game (see rv_game.h)
 */
#include "rv_game.h"
#include "rv_text.h"

#include "aos_hal.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define WX 1.35f
#define WY 1.08f
#define WR 0.55f
#define COUNT_S 3.0f

/* each planet's five missions */
static const uint8_t MISSION_KIND[RW_WORLDS][RG_PER_WORLD] = {
    { RG_HUNT, RG_RECON, RG_ESCORT, RG_SURVIVE, RG_BOSS },      /* Óxido */
    { RG_DEFEND, RG_HUNT, RG_RESCUE, RG_COLLECT, RG_BOSS },     /* Escarcha */
    { RG_SURVIVE, RG_RESCUE, RG_ESCORT, RG_HUNT, RG_BOSS },     /* Espora */
    { RG_COLLECT, RG_DEFEND, RG_RECON, RG_ESCORT, RG_BOSS },    /* Brasa */
    { RG_RESCUE, RG_SURVIVE, RG_DEFEND, RG_HUNT, RG_BOSS },     /* Prisma */
};
static const int WORLD_NEEDS[RW_WORLDS] = { 0, 5, 11, 18, 26 };
static const int UP_COST[3] = { 150, 350, 700 };

int rvg_mission_world(int mission)
{
    return mission < 0 ? 0 : (mission / RG_PER_WORLD) % RW_WORLDS;
}

int rvg_mission_kind(int mission)
{
    return mission < 0 ? RG_FREE : MISSION_KIND[rvg_mission_world(mission)][mission % RG_PER_WORLD];
}

int rvg_world_needs(int world)
{
    return WORLD_NEEDS[world % RW_WORLDS];
}

int rvg_up_cost(int up, int level)
{
    (void)up;
    return level >= 0 && level < 3 ? UP_COST[level] : 0;
}

/* the looks: the first of each is the rover's own and free */
static const uint32_t LOOK[RC_KINDS][RC_OPTS] = {
    { 0xE8A030, 0xD83A2E, 0x3A7AD8, 0x48B848, 0xE8E8E0, 0x8A4AD8 },     /* paint */
    { 0x2C5E9E, 0xF0F0E8, 0x1E1E22, 0xE8C020, 0xE84A8A, 0x30D8C0 },     /* stripe */
    { 0xA8ACB4, 0xE8C060, 0x2A2A2E, 0xD84A3A, 0x60C8F0, 0xF0F0F0 },     /* rims */
    { 0x6CF0FF, 0x7CFF5A, 0xFF5A3A, 0xC070FF, 0xFFD040, 0xFFFFFF },     /* the guns' light */
    { 0xFF8A20, 0x2C5E9E, 0xD83A2E, 0x48B848, 0xF0F0E8, 0x1E1E22 },     /* pennant */
};

uint32_t rvg_look(int kind, int opt)
{
    return LOOK[kind % RC_KINDS][opt % RC_OPTS];
}

int rvg_look_cost(int kind, int opt)
{
    (void)kind;
    return opt == 0 ? 0 : 80 + opt * 20;
}

static uint8_t s_look[RC_KINDS];

void rvg_set_looks(const uint8_t sel[RC_KINDS])
{
    memcpy(s_look, sel, sizeof s_look);
}

void rvg_fmt_time(char *b, int n, float t)
{
    if (t < 0) t = 0;
    int ds = (int)(t * 10.0f + 0.5f);
    snprintf(b, (size_t)n, "%d:%02d.%d", ds / 600, (ds / 10) % 60, ds % 10);
}

/* --------------------------------------------------------------------------
 * Little helpers
 * -------------------------------------------------------------------------- */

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

static float d2(float ax, float ay, float bx, float by)
{
    float dx = rvw_d(ax - bx), dy = rvw_d(ay - by);
    return dx * dx + dy * dy;
}

static void banner(rg_game_t *g, int word)
{
    g->banner = word;
    g->banner_t = 0;
}

/* a dry spot near (x, y) + a heading and a distance, flat enough to drive to */
static bool place(const rw_world_t *w, float x, float y, float ang, float dist, float *ox, float *oy)
{
    /* first on the level it starts from (not up on a mesa, not down in a
     * canyon), then anywhere dry and flat */
    float h0 = rvw_height(w, rvw_wrap(x), rvw_wrap(y));
    for (int k = 0; k < 32; k++) {
        float a = ang + (float)(((k & 15) + 1) / 2) * 0.3f * ((k & 1) ? 1.0f : -1.0f);
        float px = rvw_wrap(x + rvr_cos(a) * dist), py = rvw_wrap(y + rvr_sin(a) * dist);
        if (rvw_liquid(w, px, py)) continue;
        float h = rvw_height(w, px, py), sl = 0;
        if (k < 16 && fabsf(h - h0) > 9.0f) continue;
        for (int q = 0; q < 4; q++)
            sl += fabsf(rvw_height(w, rvw_wrap(px + (q & 1 ? 4.0f : -4.0f)), rvw_wrap(py + (q & 2 ? 4.0f : -4.0f))) - h);
        if (sl > 5.0f) continue;
        *ox = px;
        *oy = py;
        return true;
    }
    *ox = rvw_wrap(x + rvr_cos(ang) * dist);
    *oy = rvw_wrap(y + rvr_sin(ang) * dist);
    return false;
}

/* --------------------------------------------------------------------------
 * The upgrades as numbers
 * -------------------------------------------------------------------------- */

void rvg_stats(rg_stats_t *st, const int up[RU_UPS])
{
    st->vmax = 21.0f + 1.8f * (float)up[RU_ENGINE];
    st->accel = 9.0f + 1.5f * (float)up[RU_ENGINE];
    st->wall = 1.6f + 0.45f * (float)up[RU_SUSP];
    st->steer = 1.0f + 0.15f * (float)up[RU_TIRES];
    st->armor_k = 1.0f / (1.0f + 0.35f * (float)up[RU_ARMOR]);
    st->reload = 0.13f - 0.017f * (float)up[RU_RATE];
    st->heat_k = 1.0f - 0.18f * (float)up[RU_COOL];
    st->dmg = 1.0f + 0.4f * (float)up[RU_POWER];
    st->splash = up[RU_POWER] >= 3 ? 4.0f : 0.0f;
    st->rocket_s = up[RU_ROCKETS] ? 7.0f - 1.5f * (float)up[RU_ROCKETS] : 0.0f;
    st->shield_max = up[RU_SHIELD] ? 0.25f + 0.15f * (float)up[RU_SHIELD] : 0.0f;
}

/* --------------------------------------------------------------------------
 * The creatures
 * -------------------------------------------------------------------------- */

static const float FOE_HP[RM_KINDS] = { 0, 2, 6, 4, 7 };
static const float FOE_R[RM_KINDS] = { 0, 1.4f, 2.0f, 2.8f, 3.2f };     /* how near a shot must pass (arcade: generous) */
static const float FOE_V[RM_KINDS] = { 0, 3.2f, 2.0f, 8.5f, 11.0f };

static float foe_height(const rg_foe_t *f)
{
    float s = f->scale > 0 ? f->scale : 1.0f;
    if (f->kind == RM_SAUCER) return 3.3f * s;
    if (f->kind == RM_WORM) return -3.0f + 8.0f * f->emerge;
    return rvm_height(f->kind) * 0.55f * s;
}

static float foe_radius(const rg_foe_t *f)
{
    if (f->kind == RM_WORM) return 4.5f;
    return FOE_R[f->kind] * (f->scale > 0 ? f->scale : 1.0f);
}

static float foe_vmax(const rg_foe_t *f)
{
    if (f->boss) {
        switch (f->kind) {
        case RM_WORM: return 14.0f;
        case RM_ROBOT: return 1.6f;
        case RM_SPIDER: return 7.0f;
        default: return 6.0f;
        }
    }
    if (f->kind == RM_SPIDER && f->var == RM_V_SMALL) return 11.0f;
    if (f->kind == RM_SAUCER && f->var == RM_V_SMALL) return 14.0f;
    return FOE_V[f->kind];
}

/* the planet's creatures, by how often they come: kind and variant */
static void pick(rg_game_t *g, int world, int *kind, int *var, float *scale)
{
    float r = rnd(g);
    *var = RM_V_PLAIN;
    *scale = 1.0f;
    switch (world) {
    case RW_ESCARCHA: *kind = r < 0.8f ? RM_ROBOT : RM_SAUCER; break;
    case RW_ESPORA: *kind = r < 0.65f ? RM_SPIDER : r < 0.85f ? RM_MARTIAN : RM_SAUCER; break;
    case RW_BRASA:
        *kind = r < 0.6f ? RM_ROBOT : r < 0.8f ? RM_SPIDER : RM_SAUCER;
        if (*kind == RM_ROBOT) *var = 2;
        break;
    case RW_PRISMA:
        if (r < 0.5f) {
            *kind = RM_SAUCER;
            *var = RM_V_SMALL;
            *scale = 0.45f;
        } else {
            *kind = r < 0.75f ? RM_SAUCER : RM_MARTIAN;
        }
        break;
    default: *kind = r < 0.85f ? RM_MARTIAN : RM_SAUCER; break;
    }
}

static int spawn_at(rg_game_t *g, const rw_world_t *w, int kind, int var, float scale, float x, float y)
{
    for (int i = 0; i < RG_FOES; i++) {
        rg_foe_t *f = &g->foe[i];
        if (f->on) continue;
        memset(f, 0, sizeof *f);
        f->on = true;
        f->kind = kind;
        f->var = var;
        f->scale = scale;
        f->x = x;
        f->y = y;
        f->z = rvw_height(w, x, y);
        f->yaw = atan2f(rvw_d(g->r.y - y), rvw_d(g->r.x - x));
        float hp = FOE_HP[kind] * (scale < 0.8f ? 0.5f : 1.0f);
        if (kind == RM_ROBOT && var == 2) hp += 1;
        f->hp = f->hp_max = hp * (1.0f + 0.15f * (float)g->diff);
        f->shot_t = 1.0f + rnd(g) * 2.0f;
        f->orbit = rnd(g) < 0.5f ? -1.0f : 1.0f;
        f->gait = rnd(g) * 6.28f;
        /* in an escort or a defence, many go for what is defended */
        if (g->kind == RG_ESCORT && g->truck.on && rnd(g) < 0.55f) f->goal = 1;
        if (g->kind == RG_DEFEND && g->ant.on && rnd(g) < 0.7f) f->goal = 2;
        return i;
    }
    return -1;
}

static int spawn(rg_game_t *g, const rw_world_t *w, float ang, float dist)
{
    int kind, var;
    float scale;
    pick(g, w->kind, &kind, &var, &scale);
    float x, y;
    if (kind == RM_SAUCER) {
        x = rvw_wrap(g->r.x + rvr_cos(ang) * dist);
        y = rvw_wrap(g->r.y + rvr_sin(ang) * dist);
    } else {
        place(w, g->r.x, g->r.y, ang, dist, &x, &y);
        if (rvw_liquid(w, x, y)) return -1;
    }
    return spawn_at(g, w, kind, var, scale, x, y);
}

static int alive(const rg_game_t *g)
{
    int n = 0;
    for (int i = 0; i < RG_FOES; i++) n += g->foe[i].on;
    return n;
}

/* the planet's boss, some way ahead */
static void spawn_boss(rg_game_t *g, const rw_world_t *w)
{
    int kind = RM_WORM, var = 0;
    float scale = 1.0f;
    switch (w->kind) {
    case RW_ESCARCHA: kind = RM_ROBOT, var = RM_V_BOSS, scale = 2.6f; break;
    case RW_ESPORA: kind = RM_SPIDER, var = RM_V_BOSS, scale = 2.2f; break;
    case RW_BRASA: kind = RM_WORM, var = 1; break;
    case RW_PRISMA: kind = RM_SAUCER, var = RM_V_BOSS, scale = 4.5f; break;
    default: break;
    }
    float x, y;
    place(w, g->r.x, g->r.y, g->r.yaw, 80.0f, &x, &y);
    int i = spawn_at(g, w, kind, var, scale, x, y);
    if (i < 0) return;
    rg_foe_t *f = &g->foe[i];
    f->boss = true;
    f->goal = 0;
    f->hp = f->hp_max = (kind == RM_SAUCER ? 30.0f : 50.0f) + (kind == RM_SAUCER ? 8.0f : 15.0f) * (float)g->diff;
    f->spawn_t = 6.0f;
    g->boss = i;
    banner(g, RT_W_BOSS);
    g->events |= RG_EV_BOSS;
}

/* --------------------------------------------------------------------------
 * Starting
 * -------------------------------------------------------------------------- */

static void item_add(rg_game_t *g, const rw_world_t *w, int kind, float x, float y)
{
    for (int i = 0; i < RG_ITEMS; i++) {
        rg_item_t *it = &g->item[i];
        if (it->on) continue;
        memset(it, 0, sizeof *it);
        it->on = true;
        it->kind = kind;
        it->x = x;
        it->y = y;
        it->z = rvw_height(w, x, y);
        it->t = (float)i;
        return;
    }
}

static void items_round(rg_game_t *g, const rw_world_t *w, int kind, int n, float r0, float r1)
{
    for (int k = 0; k < n; k++) {
        float a = (float)k * 2.39996f + rnd(g) * 0.6f, d = r0 + (r1 - r0) * rnd(g);
        float x, y;
        place(w, g->r.x, g->r.y, a, d, &x, &y);
        item_add(g, w, kind, x, y);
    }
}

static void lander_at(rg_game_t *g, const rw_world_t *w, float x, float y)
{
    g->lander = true;
    g->lx = x;
    g->ly = y;
    g->lz = rvw_height(w, x, y);
    g->lyaw = 0.6f;
}

void rvg_start(rg_game_t *g, const rw_world_t *w, int mission, const int up[RU_UPS])
{
    uint32_t keep = g->rng ? g->rng : 0x2545F491u;
    bool ap = g->autopilot;
    int st = g->staged;
    memset(g, 0, sizeof *g);
    g->rng = keep ^ (uint32_t)(mission + 77) * 2654435761u;
    g->autopilot = ap || st;
    g->staged = st;
    g->stage_yaw = w->start_yaw;
    g->mission = mission;
    g->kind = rvg_mission_kind(mission);
    g->world = w->kind;
    g->diff = mission < 0 ? w->kind : mission / RG_PER_WORLD;
    g->boss = -1;
    g->banner = -1;
    for (int i = 0; i < RU_UPS; i++) g->up[i] = up ? up[i] : 0;
    rvg_stats(&g->st, g->up);
    rvf_parts_reset(&g->parts);
    rg_rover_t *r = &g->r;
    r->x = w->start[0];
    r->y = w->start[1];
    r->yaw = w->start_yaw;
    r->z = rvw_height(w, r->x, r->y);
    r->armor = 1.0f;
    r->shield = g->st.shield_max;
    r->f[0] = rvr_cos(r->yaw);
    r->f[1] = rvr_sin(r->yaw);
    r->r[0] = r->f[1];
    r->r[1] = -r->f[0];
    r->u[2] = 1;
    r->rocket_t = 2.0f;
    g->state = g->kind == RG_FREE || st ? RG_ST_RUN : RG_ST_COUNT;
    g->t = g->state == RG_ST_COUNT ? -COUNT_S : 0;
    float d = (float)g->diff;
    g->alive_max = 5 + g->diff;
    switch (g->kind) {
    case RG_HUNT:
        g->goal = 10 + g->diff;
        g->par[2] = (float)g->goal * 7.0f + 15.0f;
        g->par[1] = g->par[2] * 1.6f;
        g->alive_max = 6 + g->diff;
        break;
    case RG_RECON: {
        /* beacons round a loop, the first ahead */
        g->npath = 6;
        float a = r->yaw, cx = r->x, cy = r->y;
        for (int k = 0; k < g->npath; k++) {
            place(w, cx, cy, a, 150.0f, &g->px[k], &g->py[k]);
            cx = g->px[k];
            cy = g->py[k];
            a += 1.05f + (rnd(g) - 0.5f) * 0.4f;
            item_add(g, w, RI_BEACON, g->px[k], g->py[k]);
        }
        g->goal = g->npath;
        g->limit = 170.0f - 8.0f * d;
        g->par[2] = g->limit * 0.55f;
        g->par[1] = g->limit * 0.75f;
        g->alive_max = 3 + g->diff;
        break;
    }
    case RG_ESCORT: {
        /* the road: points ahead, a little winding; the base at its end */
        g->npath = 8;
        float a = r->yaw, cx = r->x, cy = r->y;
        for (int k = 0; k < g->npath; k++) {
            a += (rnd(g) - 0.5f) * 0.6f;
            place(w, cx, cy, a, 75.0f, &g->px[k], &g->py[k]);
            cx = g->px[k];
            cy = g->py[k];
        }
        lander_at(g, w, g->px[g->npath - 1], g->py[g->npath - 1]);
        rg_truck_t *t = &g->truck;
        t->on = true;
        t->hp = 1.0f;
        t->x = rvw_wrap(r->x + r->f[0] * 12.0f + r->r[0] * 5.0f);
        t->y = rvw_wrap(r->y + r->f[1] * 12.0f + r->r[1] * 5.0f);
        t->yaw = r->yaw;
        t->f[0] = r->f[0];
        t->f[1] = r->f[1];
        t->r[0] = r->r[0];
        t->r[1] = r->r[1];
        t->u[2] = 1;
        t->z = rvw_height(w, t->x, t->y);
        g->alive_max = 6 + g->diff;
        g->wave_t = 8.0f;
        break;
    }
    case RG_SURVIVE:
        g->limit = 90.0f + 15.0f * d;
        g->alive_max = 5 + g->diff;
        break;
    case RG_DEFEND: {
        rg_antenna_t *an = &g->ant;
        float x, y;
        place(w, r->x, r->y, r->yaw, 22.0f, &x, &y);
        an->on = true;
        an->x = x;
        an->y = y;
        an->z = rvw_height(w, x, y);
        an->hp = 1.0f;
        g->limit = 100.0f + 10.0f * d;
        g->alive_max = 7 + g->diff;
        g->wave_t = 4.0f;
        break;
    }
    case RG_RESCUE:
        lander_at(g, w, rvw_wrap(r->x - r->f[0] * 14.0f + r->r[0] * 8.0f), rvw_wrap(r->y - r->f[1] * 14.0f + r->r[1] * 8.0f));
        g->goal = 5;
        items_round(g, w, RI_ASTRO, g->goal, 110.0f, 300.0f);
        g->limit = 300.0f - 10.0f * d;
        g->par[2] = g->limit * 0.55f;
        g->par[1] = g->limit * 0.75f;
        g->alive_max = 4 + g->diff;
        break;
    case RG_COLLECT:
        g->goal = 12;
        items_round(g, w, RI_CRYSTAL, g->goal, 40.0f, 260.0f);
        items_round(g, w, RI_REPAIR, 2, 80.0f, 200.0f);
        g->limit = 260.0f - 8.0f * d;
        g->par[2] = g->limit * 0.55f;
        g->par[1] = g->limit * 0.75f;
        g->alive_max = 4 + g->diff;
        break;
    case RG_BOSS:
        g->goal = 1;
        g->par[2] = 60.0f + 20.0f * d;
        g->par[1] = g->par[2] * 1.6f;
        g->alive_max = 3;
        break;
    default:
        /* the free drive: the base where it starts, crystals and boxes about */
        lander_at(g, w, rvw_wrap(r->x - r->f[0] * 16.0f + r->r[0] * 9.0f), rvw_wrap(r->y - r->f[1] * 16.0f + r->r[1] * 9.0f));
        items_round(g, w, RI_CRYSTAL, 16, 60.0f, 500.0f);
        items_round(g, w, RI_REPAIR, 4, 100.0f, 400.0f);
        g->alive_max = 6;
        break;
    }
    /* the first creatures: some ahead, in sight, the rest round about */
    if (g->kind != RG_BOSS) {
        int n0 = st ? 6 : g->alive_max / 2 + 1;
        if (g->kind == RG_HUNT && n0 > g->goal) n0 = g->goal;
        for (int k = 0; k < n0; k++)
            spawn(g, w, r->yaw + (rnd(g) - 0.5f) * (st ? 0.8f : 1.2f), (st ? 30.0f : 55.0f) + rnd(g) * (st ? 35.0f : 60.0f));
    }
    g->spawn_t = 3.0f;
}

/* --------------------------------------------------------------------------
 * Poses
 * -------------------------------------------------------------------------- */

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
    ps->paint = LOOK[RC_PAINT][s_look[RC_PAINT] % RC_OPTS];
    ps->trim = LOOK[RC_STRIPE][s_look[RC_STRIPE] % RC_OPTS];
    ps->rim = LOOK[RC_RIMS][s_look[RC_RIMS] % RC_OPTS];
    ps->glow = LOOK[RC_SHOTS][s_look[RC_SHOTS] % RC_OPTS];
    ps->flag = LOOK[RC_FLAG][s_look[RC_FLAG] % RC_OPTS];
    ps->lightbar = true;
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
    ps->var = f->var;
    ps->scale = f->scale;
    ps->emerge = f->emerge;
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
    float vm = foe_vmax(f);
    ps->stride = clampf(f->v / (vm > 0 ? vm : 1), 0, 1);
    ps->hurt = f->hurt;
    ps->muzzle = f->muzzle;
}

void rvg_truck_pose(const rg_game_t *g, rm_pose_t *ps)
{
    const rg_truck_t *t = &g->truck;
    memset(ps, 0, sizeof *ps);
    ps->kind = RM_TRUCK;
    ps->p[0] = t->x;
    ps->p[1] = t->y;
    ps->p[2] = t->z;
    memcpy(ps->f, t->f, sizeof ps->f);
    memcpy(ps->r, t->r, sizeof ps->r);
    memcpy(ps->u, t->u, sizeof ps->u);
    ps->roll = t->roll;
    ps->t = g->t;
    ps->hurt = t->hurt;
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

bool rvg_objective(const rg_game_t *g, float *x, float *y, float *z)
{
    const rg_rover_t *r = &g->r;
    switch (g->kind) {
    case RG_RECON:
        for (int i = 0; i < RG_ITEMS; i++)
            if (g->item[i].on && g->item[i].kind == RI_BEACON) {
                *x = g->item[i].x;
                *y = g->item[i].y;
                *z = g->item[i].z;
                return true;
            }
        return false;
    case RG_ESCORT:
        if (!g->truck.on) return false;
        *x = g->truck.x;
        *y = g->truck.y;
        *z = g->truck.z + 3.5f;
        return true;
    case RG_DEFEND:
        *x = g->ant.x;
        *y = g->ant.y;
        *z = g->ant.z + 9.5f;
        return g->ant.on;
    case RG_RESCUE:
    case RG_COLLECT: {
        if (g->kind == RG_RESCUE && g->aboard >= g->goal) {
            *x = g->lx;
            *y = g->ly;
            *z = g->lz + 9.0f;
            return true;
        }
        float bd = 1e18f;
        bool any = false;
        int want = g->kind == RG_RESCUE ? RI_ASTRO : RI_CRYSTAL;
        for (int i = 0; i < RG_ITEMS; i++) {
            const rg_item_t *it = &g->item[i];
            if (!it->on || it->kind != want) continue;
            float d = d2(it->x, it->y, r->x, r->y);
            if (d < bd) {
                bd = d;
                *x = it->x;
                *y = it->y;
                *z = it->z + 2.5f;
                any = true;
            }
        }
        return any;
    }
    case RG_BOSS:
        if (g->boss < 0 || !g->foe[g->boss].on) return false;
        *x = g->foe[g->boss].x;
        *y = g->foe[g->boss].y;
        *z = g->foe[g->boss].z + foe_height(&g->foe[g->boss]) + 4.0f;
        return true;
    case RG_FREE:
        if (!g->lander) return false;
        *x = g->lx;
        *y = g->ly;
        *z = g->lz + 9.0f;
        return true;
    default: return false;
    }
}

/* --------------------------------------------------------------------------
 * Shots, hits, blasts
 * -------------------------------------------------------------------------- */

static rg_shot_t *shoot(rg_game_t *g, const float p[3], const float v[3], bool mine, uint16_t col, float dmg)
{
    for (int i = 0; i < RG_SHOTS; i++) {
        rg_shot_t *s = &g->shot[i];
        if (s->on) continue;
        memset(s, 0, sizeof *s);
        s->on = true;
        s->mine = mine;
        memcpy(s->p, p, sizeof s->p);
        memcpy(s->v, v, sizeof s->v);
        s->life = mine ? 1.1f : 3.0f;
        s->col = col;
        s->dmg = dmg;
        s->home = -1;
        return s;
    }
    return NULL;
}

static void hurt_rover(rg_game_t *g, float amount)
{
    rg_rover_t *r = &g->r;
    if (r->wrecked || g->state != RG_ST_RUN) return;
    amount *= 1.0f + 0.1f * (float)g->diff;
    r->shield_t = 0;
    r->hurt = 1;
    r->damage += amount;
    if (r->shield > 0) {
        float take = amount < r->shield ? amount : r->shield;
        r->shield -= take;
        amount -= take;
        g->events |= RG_EV_SHIELD;
    }
    if (amount <= 0) return;
    r->armor -= amount * g->st.armor_k;
    g->events |= RG_EV_HURT;
    if (r->armor <= 0) {
        r->armor = 0;
        r->wrecked = true;
        r->wreck_t = 0;
        float c[3] = { r->x, r->y, r->z + 1.2f };
        rvf_burst(&g->parts, RF_FLASH, c, 1, 0.2f, 0, 0.5f, 7.0f, 0xFFF0);
        rvf_burst(&g->parts, RF_FIRE, c, 16, 1.5f, 7.0f, 1.2f, 1.6f, 0);
        rvf_burst(&g->parts, RF_SMOKE, c, 12, 2.0f, 3.0f, 3.0f, 2.0f, 0);
        rvf_burst(&g->parts, RF_DEBRIS, c, 14, 0.8f, 10.0f, 1.8f, 0.25f, rvr_565(LOOK[RC_PAINT][s_look[RC_PAINT] % RC_OPTS]));
        g->flash = 0.8f;
        g->events |= RG_EV_BIG_BLAST;
    }
}

static void blast(rg_game_t *g, rg_foe_t *f)
{
    float h = foe_height(f) + 0.6f;
    float s = f->scale > 0 ? f->scale : 1.0f;
    float c[3] = { f->x, f->y, f->z + h };
    rf_parts_t *ps = &g->parts;
    bool big = f->boss;
    rvf_burst(ps, RF_FLASH, c, 1, 0.2f, 0, 0.35f, (4.0f + h) * (big ? 2.0f : 1.0f), 0xFFF0);
    rvf_burst(ps, RF_FIRE, c, big ? 30 : 12, 1.2f * s, 6.0f * s, 0.9f, 1.4f * s, 0);
    rvf_burst(ps, RF_SMOKE, c, big ? 20 : 8, 1.5f * s, 2.5f, 2.2f, 1.6f * s, 0);
    rvf_burst(ps, RF_SPARK, c, 18, 0.5f, 16.0f, 0.8f, 0.12f, 0xFE60);
    uint16_t deb = f->kind == RM_MARTIAN ? rvr_565(0xC8CED8) : f->kind == RM_SPIDER ? rvr_565(0x2E2236)
                 : f->kind == RM_WORM ? rvr_565(0x9A7A58) : rvr_565(0x5E646E);
    rvf_burst(ps, RF_DEBRIS, c, big ? 24 : 10, 0.6f * s, 9.0f, 1.6f, 0.22f * s, deb);
    if (f->kind == RM_MARTIAN || f->kind == RM_SPIDER || f->kind == RM_WORM)
        rvf_burst(ps, RF_GOO, c, 10, 0.5f * s, 7.0f, 1.2f, 0.16f * s,
                  f->kind == RM_MARTIAN ? rvr_565(0x62D44A) : rvr_565(0x56F07A));
    if (d2(f->x, f->y, g->r.x, g->r.y) < 120.0f * 120.0f) g->flash = big ? 1.0f : 0.6f;
    f->on = false;
    g->kills++;
    g->credits += big ? 0 : 4;
    g->events |= big ? RG_EV_BIG_BLAST : RG_EV_BLAST;
}

static void hit_foe(rg_game_t *g, rg_foe_t *f, float dmg, const float q[3])
{
    rvf_burst(&g->parts, RF_SPARK, q, 8, 0.2f, 9.0f, 0.4f, 0.1f, 0xFFF0);
    /* the worm takes nothing while it is under */
    if (f->kind == RM_WORM && f->emerge < 0.5f) return;
    f->hp -= dmg;
    f->hurt = 1;
    g->events |= RG_EV_HIT;
    if (f->hp <= 0) blast(g, f);
}

static void step_shots(rg_game_t *g, const rw_world_t *w, float dt)
{
    rg_rover_t *r = &g->r;
    for (int i = 0; i < RG_SHOTS; i++) {
        rg_shot_t *s = &g->shot[i];
        if (!s->on) continue;
        /* a rocket turns towards its target */
        if (s->home >= 0 && !g->foe[s->home].on) s->home = -1;
        if (s->home >= 0 || s->home == -2) {
            float tx, ty, tz;
            if (s->home == -2) {
                tx = r->x, ty = r->y, tz = r->z + 1.2f;
            } else {
                const rg_foe_t *f = &g->foe[s->home];
                tx = f->x, ty = f->y, tz = f->z + foe_height(f);
            }
            float dx = rvw_d(tx - s->p[0]), dy = rvw_d(ty - s->p[1]), dz = tz - s->p[2];
            float l = sqrtf(dx * dx + dy * dy + dz * dz) + 1e-3f;
            float sp = sqrtf(s->v[0] * s->v[0] + s->v[1] * s->v[1] + s->v[2] * s->v[2]);
            float k = clampf(dt * (s->home == -2 ? 1.6f : 4.0f), 0, 1);
            s->v[0] += (dx / l * sp - s->v[0]) * k;
            s->v[1] += (dy / l * sp - s->v[1]) * k;
            s->v[2] += (dz / l * sp - s->v[2]) * k;
            if (rvf_rand(&g->parts) < dt * 30.0f) {
                float z0[3] = { 0, 0, 0.5f };
                rvf_add(&g->parts, RF_SMOKE, s->p, z0, 0.9f, 0.4f, 0);
            }
        }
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
                float c[3] = { o[0] + rvw_d(f->x - o[0]), o[1] + rvw_d(f->y - o[1]), f->z + foe_height(f) };
                float t = sl2 > 0 ? ((c[0] - o[0]) * seg[0] + (c[1] - o[1]) * seg[1] + (c[2] - o[2]) * seg[2]) / sl2 : 0;
                t = clampf(t, 0, 1);
                float d[3] = { o[0] + seg[0] * t - c[0], o[1] + seg[1] * t - c[1], o[2] + seg[2] * t - c[2] };
                float rr = foe_radius(f);
                if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > rr * rr) continue;
                float q[3] = { c[0] + d[0], c[1] + d[1], c[2] + d[2] };
                hit_foe(g, f, s->dmg, q);
                if (s->splash > 0) {
                    /* plasma and rockets: the ones round it take some too */
                    for (int k = 0; k < RG_FOES; k++) {
                        rg_foe_t *o2 = &g->foe[k];
                        if (!o2->on || o2 == f) continue;
                        if (d2(o2->x, o2->y, q[0], q[1]) < s->splash * s->splash) hit_foe(g, o2, s->dmg * 0.5f, q);
                    }
                    rvf_burst(&g->parts, RF_FLASH, q, 1, 0.1f, 0, 0.25f, 2.5f, s->col);
                }
                s->on = false;
                break;
            }
        } else {
            float dx = rvw_d(r->x - s->p[0]), dy = rvw_d(r->y - s->p[1]), dz = r->z + 1.1f - s->p[2];
            if (!r->wrecked && dx * dx + dy * dy + dz * dz < 2.2f * 2.2f) {
                rvf_burst(&g->parts, RF_SPARK, s->p, 10, 0.3f, 8.0f, 0.5f, 0.12f, s->col);
                hurt_rover(g, s->dmg);
                s->on = false;
                continue;
            }
            if (g->truck.on) {
                float tx = rvw_d(g->truck.x - s->p[0]), ty = rvw_d(g->truck.y - s->p[1]), tz = g->truck.z + 1.6f - s->p[2];
                if (tx * tx + ty * ty + tz * tz < 3.0f * 3.0f) {
                    rvf_burst(&g->parts, RF_SPARK, s->p, 10, 0.3f, 8.0f, 0.5f, 0.12f, s->col);
                    g->truck.hp -= s->dmg * 0.35f;
                    g->truck.hurt = 1;
                    s->on = false;
                    continue;
                }
            }
            if (g->ant.on) {
                float ax = rvw_d(g->ant.x - s->p[0]), ay = rvw_d(g->ant.y - s->p[1]), az = g->ant.z + 4.0f - s->p[2];
                if (ax * ax + ay * ay < 2.6f * 2.6f && fabsf(az) < 5.0f) {
                    rvf_burst(&g->parts, RF_SPARK, s->p, 10, 0.3f, 8.0f, 0.5f, 0.12f, s->col);
                    g->ant.hp -= s->dmg * 0.06f;
                    g->ant.hurt = 1;
                    s->on = false;
                }
            }
        }
    }
}

/* --------------------------------------------------------------------------
 * The creatures' minds
 * -------------------------------------------------------------------------- */

static void foe_fire(rg_game_t *g, rg_foe_t *f, float tx, float ty, float tz, float tvx, float tvy, int n, float spread)
{
    float s = f->scale > 0 ? f->scale : 1.0f;
    float hz = (f->kind == RM_ROBOT ? 2.3f : f->kind == RM_SAUCER ? 3.0f : 1.2f) * s;
    if (f->kind == RM_WORM) hz = foe_height(f) + 2.0f;
    float p[3] = { f->x + rvr_cos(f->yaw) * 0.8f * s, f->y + rvr_sin(f->yaw) * 0.8f * s, f->z + hz };
    float sp = f->kind == RM_ROBOT ? 48.0f : f->kind == RM_WORM ? 34.0f : 38.0f;
    float dx = rvw_d(tx - p[0]), dy = rvw_d(ty - p[1]);
    float dist = sqrtf(dx * dx + dy * dy);
    float t = dist / sp;
    float dmg = f->boss ? 0.03f : f->kind == RM_ROBOT ? (f->var == 2 ? 0.034f : 0.03f)
              : f->kind == RM_SAUCER ? (f->var == RM_V_SMALL ? 0.018f : 0.026f) : 0.022f;
    uint16_t col = f->kind == RM_ROBOT ? rvr_565(0xFF6A2A) : f->kind == RM_SAUCER ? rvr_565(0xFF50E0)
                 : f->kind == RM_WORM ? rvr_565(f->var ? 0xFFA030 : 0xC8A060) : rvr_565(0x8CFF4A);
    for (int k = 0; k < n; k++) {
        float off = ((float)k - (float)(n - 1) * 0.5f) * spread;
        /* arcade: they aim where the rover will be, give or take a few metres */
        float ex = (rnd(g) - 0.5f) * 5.0f, ey = (rnd(g) - 0.5f) * 5.0f;
        float aim[3] = { dx + tvx * t * 0.7f + rvr_cos(f->yaw + 1.57f) * off + ex,
                         dy + tvy * t * 0.7f + rvr_sin(f->yaw + 1.57f) * off + ey, tz - p[2] };
        float l = sqrtf(aim[0] * aim[0] + aim[1] * aim[1] + aim[2] * aim[2]) + 1e-3f;
        float v[3] = { aim[0] / l * sp, aim[1] / l * sp, aim[2] / l * sp };
        shoot(g, p, v, false, col, dmg);
    }
    f->muzzle = 1;
    g->events |= RG_EV_ZAP;
}

/* the boss's own ways */
static void boss_step(rg_game_t *g, const rw_world_t *w, rg_foe_t *f, float dt, float dx, float dy, float dist)
{
    rg_rover_t *r = &g->r;
    float to = atan2f(dy, dx);
    f->phase_t += dt;
    if (f->kind == RM_WORM) {
        /* under, towards a spot near the rover; up, spitting; down again */
        switch (f->phase) {
        case 0: {
            f->emerge += (0 - f->emerge) * clampf(dt * 3.0f, 0, 1);
            float head = dist > 16.0f ? to : to + 1.6f;
            f->v = 14.0f;
            float nx = rvw_wrap(f->x + rvr_cos(head) * f->v * dt), ny = rvw_wrap(f->y + rvr_sin(head) * f->v * dt);
            f->x = nx;
            f->y = ny;
            f->yaw = head;
            if (rvf_rand(&g->parts) < dt * 25.0f) {
                float q[3] = { f->x, f->y, rvw_height(w, f->x, f->y) + 0.3f };
                float v[3] = { 0, 0, 2.5f };
                if (f->var) rvf_add(&g->parts, RF_FIRE, q, v, 0.8f, 0.9f, 0);
                else rvf_add(&g->parts, RF_DUST, q, v, 1.4f, 1.6f, rvr_565(0xB07848));
            }
            if (f->phase_t > 3.5f && dist < 40.0f) f->phase = 1, f->phase_t = 0, f->yaw = to;
            break;
        }
        case 1:
            f->v = 0;
            f->emerge += (1.0f - f->emerge) * clampf(dt * 2.5f, 0, 1);
            f->yaw = to;
            if (f->phase_t < dt * 1.5f) {
                float q[3] = { f->x, f->y, f->z + 1.0f };
                rvf_burst(&g->parts, f->var ? RF_FIRE : RF_DUST, q, 16, 4.0f, 6.0f, 1.4f, 1.5f, rvr_565(0xB07848));
                g->events |= RG_EV_BOSS;
                if (dist < 9.0f) hurt_rover(g, 0.08f);
            }
            if (f->phase_t > 1.0f) f->phase = 2, f->phase_t = 0;
            break;
        case 2:
            f->yaw += wrap_pi(to - f->yaw) * clampf(dt * 2.0f, 0, 1);
            f->shot_t -= dt;
            if (f->shot_t <= 0) {
                foe_fire(g, f, r->x, r->y, r->z + 1.1f, r->f[0] * r->v, r->f[1] * r->v, 3, 3.0f);
                f->shot_t = 1.5f - 0.05f * (float)g->diff;
            }
            if (f->phase_t > 6.5f) f->phase = 3, f->phase_t = 0;
            break;
        default:
            f->emerge += (0 - f->emerge) * clampf(dt * 3.0f, 0, 1);
            if (f->phase_t > 1.0f) f->phase = 0, f->phase_t = 0;
            break;
        }
        f->z = rvw_height(w, f->x, f->y);
        return;
    }
    /* the others: their range, their salvos, their minions */
    float keep = f->kind == RM_SPIDER ? 3.0f : f->kind == RM_ROBOT ? 45.0f : 28.0f;
    float vmax = foe_vmax(f);
    float head = f->kind == RM_SAUCER ? (dist > keep * 1.3f ? to : to + f->orbit * 1.4f) : dist > keep ? to : to + f->orbit * 1.5f;
    f->v += (vmax - f->v) * clampf(dt, 0, 1);
    f->yaw += wrap_pi((f->kind == RM_SAUCER ? head : to) - f->yaw) * clampf(dt * 2.0f, 0, 1);
    float nx = rvw_wrap(f->x + rvr_cos(head) * f->v * dt), ny = rvw_wrap(f->y + rvr_sin(head) * f->v * dt);
    if (f->kind == RM_SAUCER || !rvw_liquid(w, nx, ny)) {
        f->x = nx;
        f->y = ny;
    }
    f->z += (rvw_height(w, f->x, f->y) - f->z) * clampf(dt * 8.0f, 0, 1);
    f->gait += f->v * dt * (f->kind == RM_ROBOT ? 0.9f : 0.8f);
    f->shot_t -= dt;
    if (f->kind != RM_SPIDER && f->shot_t <= 0 && dist < 120.0f) {
        foe_fire(g, f, r->x, r->y, r->z + 1.1f, r->f[0] * r->v, r->f[1] * r->v, f->kind == RM_SAUCER ? 4 : 3, 4.0f);
        f->shot_t = (f->kind == RM_SAUCER ? 2.4f : 2.6f) - 0.1f * (float)g->diff;
        if (f->kind == RM_ROBOT && (f->phase++ % 3) == 2) {
            /* the titan's missile, after the rover */
            float p[3] = { f->x, f->y, f->z + 8.0f };
            float v[3] = { 0, 0, 22.0f };
            rg_shot_t *s = shoot(g, p, v, false, rvr_565(0xFF4020), 0.1f);
            if (s) s->home = -2, s->life = 5.0f;
        }
    }
    if (f->kind == RM_SPIDER && dist < 7.0f) hurt_rover(g, 0.12f * dt);
    f->spawn_t -= dt;
    if (f->spawn_t <= 0 && alive(g) < 10) {
        /* minions: spiderlings, robots, drones */
        for (int k = 0; k < 3; k++) {
            float a = f->yaw + 2.0f + (float)k * 1.0f;
            float x = rvw_wrap(f->x + rvr_cos(a) * 6.0f), y = rvw_wrap(f->y + rvr_sin(a) * 6.0f);
            if (f->kind == RM_SPIDER) spawn_at(g, w, RM_SPIDER, RM_V_SMALL, 0.45f, x, y);
            else if (f->kind == RM_SAUCER) spawn_at(g, w, RM_SAUCER, RM_V_SMALL, 0.45f, x, y);
            else if (k < 2) spawn_at(g, w, RM_ROBOT, 0, 1.0f, x, y);
        }
        f->spawn_t = f->kind == RM_ROBOT ? 25.0f : f->kind == RM_SAUCER ? 14.0f : 10.0f;
    }
}

static void step_foes(rg_game_t *g, const rw_world_t *w, float dt)
{
    rg_rover_t *r = &g->r;
    for (int i = 0; i < RG_FOES; i++) {
        rg_foe_t *f = &g->foe[i];
        if (!f->on) continue;
        f->t += dt;
        f->hurt -= dt * 4.0f;
        if (f->hurt < 0) f->hurt = 0;
        f->muzzle -= dt * 6.0f;
        if (f->muzzle < 0) f->muzzle = 0;
        /* what it goes for */
        float gx = r->x, gy = r->y, gz = r->z + 1.1f, gvx = r->f[0] * r->v, gvy = r->f[1] * r->v;
        if (f->goal == 1 && g->truck.on) gx = g->truck.x, gy = g->truck.y, gz = g->truck.z + 1.6f, gvx = gvy = 0;
        if (f->goal == 2 && g->ant.on) gx = g->ant.x, gy = g->ant.y, gz = g->ant.z + 4.0f, gvx = gvy = 0;
        /* the rover near: it turns on the rover whatever its goal */
        float rdx = rvw_d(r->x - f->x), rdy = rvw_d(r->y - f->y);
        if (rdx * rdx + rdy * rdy < 18.0f * 18.0f)
            gx = r->x, gy = r->y, gz = r->z + 1.1f, gvx = r->f[0] * r->v, gvy = r->f[1] * r->v;
        float dx = rvw_d(gx - f->x), dy = rvw_d(gy - f->y);
        float dist = sqrtf(dx * dx + dy * dy) + 1e-3f;
        if (f->boss) {
            boss_step(g, w, f, dt, rdx, rdy, sqrtf(rdx * rdx + rdy * rdy) + 1e-3f);
            continue;
        }
        float to = atan2f(dy, dx);
        float keep = f->kind == RM_SPIDER ? 3.0f : f->kind == RM_MARTIAN ? 26.0f : f->kind == RM_ROBOT ? 36.0f : 30.0f;
        if (f->goal && f->kind != RM_SAUCER) keep *= 0.5f;
        float vmax = foe_vmax(f);
        float head, want;
        if (f->kind == RM_SAUCER) {
            /* a saucer circles; over the truck it hovers, taking it */
            head = to + f->orbit * (f->goal == 1 && dist < 30.0f ? 0.4f : 1.2f);
            want = f->goal == 1 && dist < 6.0f ? 1.0f : vmax;
        } else if (dist > keep * 1.25f) {
            head = to;
            want = vmax;
        } else if (dist < keep * 0.8f && f->kind != RM_SPIDER) {
            head = to + 3.14159f;
            want = vmax * 0.6f;
        } else {
            head = to + f->orbit * 1.45f;
            want = f->kind == RM_SPIDER ? vmax * 0.2f : vmax * 0.55f;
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
        float gz2 = rvw_height(w, f->x, f->y);
        f->z += (gz2 - f->z) * clampf(dt * 10.0f, 0, 1);
        static const float GAIT[RM_KINDS] = { 0, 4.8f, 2.4f, 1.6f, 0 };
        f->gait += f->v * dt * GAIT[f->kind] / (f->scale > 0 ? f->scale : 1.0f);
        /* shots: martians, robots and saucers from their range */
        f->shot_t -= dt;
        if (f->kind != RM_SPIDER && f->shot_t <= 0 && dist < 95.0f) {
            foe_fire(g, f, gx, gy, gz, gvx, gvy, 1, 0);
            f->shot_t = (f->kind == RM_ROBOT ? 1.3f : 2.0f) + rnd(g) * 1.6f - 0.12f * (float)g->diff;
            /* at what is defended they take their time */
            if (f->goal) f->shot_t *= 1.8f;
        }
        if (f->kind == RM_SPIDER && dist < 5.0f * (f->scale > 0 ? f->scale : 1.0f)) {
            if (f->goal == 1 && g->truck.on) g->truck.hp -= 0.025f * dt, g->truck.hurt = 0.5f;
            else if (f->goal == 2 && g->ant.on) g->ant.hp -= 0.012f * dt, g->ant.hurt = 0.5f;
            else hurt_rover(g, 0.08f * dt);
        }
        if (f->kind == RM_SAUCER && f->goal == 1 && dist < 7.0f && g->truck.on) {
            /* the beam: it takes the truck slowly */
            g->truck.hp -= 0.015f * dt;
            g->truck.hurt = 0.4f;
        }
    }
}

/* the creatures that keep coming, by the mission */
static void step_spawn(rg_game_t *g, const rw_world_t *w, float dt)
{
    int n = alive(g);
    g->spawn_t -= dt;
    switch (g->kind) {
    case RG_HUNT:
        /* no more than what is left to destroy */
        if (n < g->alive_max && n < g->goal - g->kills && g->spawn_t <= 0) {
            spawn(g, w, rnd(g) * 6.28f, 100.0f + rnd(g) * 50.0f);
            g->spawn_t = 2.0f;
        }
        return;
    case RG_SURVIVE:
        /* more as the time goes */
        if (n < g->alive_max + (int)(g->t / 15.0f) && g->spawn_t <= 0) {
            spawn(g, w, rnd(g) * 6.28f, 80.0f + rnd(g) * 40.0f);
            g->spawn_t = 2.6f - clampf(g->t / 60.0f, 0, 1.6f);
        }
        return;
    case RG_DEFEND:
    case RG_ESCORT: {
        /* waves, from one side */
        g->wave_t -= dt;
        if (g->wave_t <= 0 && n < 14) {
            float cx = g->kind == RG_DEFEND ? g->ant.x : g->truck.x, cy = g->kind == RG_DEFEND ? g->ant.y : g->truck.y;
            float a = rnd(g) * 6.28f;
            int k = 3 + g->diff / 2 + g->wave / 2;
            if (k > 7) k = 7;
            for (int i = 0; i < k; i++) {
                float x, y;
                place(w, cx, cy, a + (rnd(g) - 0.5f) * 0.8f, 90.0f + rnd(g) * 30.0f, &x, &y);
                int kind, var;
                float sc;
                pick(g, w->kind, &kind, &var, &sc);
                int j = spawn_at(g, w, kind, var, sc, x, y);
                if (j >= 0 && rnd(g) < 0.75f) g->foe[j].goal = g->kind == RG_DEFEND ? 2 : 1;
            }
            g->wave++;
            g->wave_t = g->kind == RG_DEFEND ? 22.0f - (float)g->diff : 16.0f;
            banner(g, RT_W_WAVE);
            g->events |= RG_EV_WAVE;
        }
        return;
    }
    case RG_BOSS:
        return;
    default:
        if (n < g->alive_max && g->spawn_t <= 0) {
            spawn(g, w, rnd(g) * 6.28f, 110.0f + rnd(g) * 50.0f);
            g->spawn_t = 3.0f;
        }
        return;
    }
}

/* --------------------------------------------------------------------------
 * The mission's things
 * -------------------------------------------------------------------------- */

static void finish(rg_game_t *g, bool won, int fail)
{
    if (g->state == RG_ST_DONE || g->kind == RG_FREE) return;
    g->state = RG_ST_DONE;
    g->won = won;
    g->fail = fail;
    g->final_t = g->t;
    int s = 0;
    if (won) {
        switch (g->kind) {
        case RG_SURVIVE: s = g->r.damage < 0.5f ? 3 : g->r.damage < 1.2f ? 2 : 1; break;
        case RG_DEFEND: s = g->ant.hp > 0.7f ? 3 : g->ant.hp > 0.35f ? 2 : 1; break;
        case RG_ESCORT: s = g->truck.hp > 0.7f ? 3 : g->truck.hp > 0.35f ? 2 : 1; break;
        default: s = g->t <= g->par[2] ? 3 : g->t <= g->par[1] ? 2 : 1; break;
        }
        g->credits += 80 + 30 * g->diff + 40 * s;
        if (g->kind != RG_SURVIVE) banner(g, RT_W_WIN);
        g->events |= RG_EV_WIN;
    } else {
        g->credits = g->credits / 2 + 10;
        static const int WORD[] = { RT_W_WRECKED, RT_W_WRECKED, RT_W_TIMEUP, RT_W_TRUCK_LOST, RT_W_ANT_LOST };
        banner(g, WORD[fail % 5]);
        g->events |= RG_EV_LOST;
    }
    g->stars = s;
}

static void step_items(rg_game_t *g, const rw_world_t *w, float dt)
{
    rg_rover_t *r = &g->r;
    for (int i = 0; i < RG_ITEMS; i++) {
        rg_item_t *it = &g->item[i];
        if (!it->on) continue;
        it->t += dt;
        float d = d2(it->x, it->y, r->x, r->y);
        switch (it->kind) {
        case RI_BEACON:
            /* only the next one counts */
            if (d < 13.0f * 13.0f) {
                bool first = true;
                for (int k = 0; k < i; k++)
                    if (g->item[k].on && g->item[k].kind == RI_BEACON) first = false;
                if (!first) break;
                it->on = false;
                g->got++;
                banner(g, RT_W_POINT);
                g->events |= RG_EV_POINT;
                if (g->got >= g->goal) finish(g, true, 0);
            }
            break;
        case RI_ASTRO:
            if (d < 9.0f * 9.0f && fabsf(r->v) < 14.0f) {
                it->on = false;
                g->aboard++;
                g->got++;
                banner(g, g->aboard >= g->goal ? RT_W_TO_SHIP : RT_W_RESCUED);
                g->events |= RG_EV_RESCUE;
            }
            break;
        case RI_CRYSTAL:
            if (d < 4.5f * 4.5f) {
                it->on = false;
                g->got++;
                g->found++;
                if (g->kind == RG_FREE) g->credits += 15;
                banner(g, RT_W_CRYSTAL);
                g->events |= RG_EV_PICK;
                float q[3] = { it->x, it->y, it->z + 1.0f };
                rvf_burst(&g->parts, RF_SPARK, q, 14, 0.3f, 6.0f, 0.6f, 0.1f, rvr_565(0x80F0FF));
                if (g->kind == RG_COLLECT && g->got >= g->goal) finish(g, true, 0);
                if (g->kind == RG_FREE) {
                    /* the free drive: another one somewhere else */
                    float x, y;
                    place(w, r->x, r->y, rnd(g) * 6.28f, 200.0f + rnd(g) * 300.0f, &x, &y);
                    item_add(g, w, RI_CRYSTAL, x, y);
                }
            }
            break;
        case RI_REPAIR:
            if (d < 3.5f * 3.5f) {
                it->on = false;
                r->armor = clampf(r->armor + 0.35f, 0, 1);
                banner(g, RT_W_REPAIRED);
                g->events |= RG_EV_REPAIR;
            }
            break;
        default: break;
        }
    }
    if (g->kind == RG_RESCUE && g->aboard >= g->goal && g->lander && d2(g->lx, g->ly, r->x, r->y) < 12.0f * 12.0f)
        finish(g, true, 0);
}

static void step_truck(rg_game_t *g, const rw_world_t *w, float dt)
{
    rg_truck_t *t = &g->truck;
    if (!t->on) return;
    t->hurt -= dt * 3.0f;
    if (t->hurt < 0) t->hurt = 0;
    if (t->hp <= 0) {
        float c[3] = { t->x, t->y, t->z + 1.5f };
        rvf_burst(&g->parts, RF_FIRE, c, 20, 2.0f, 6.0f, 1.2f, 1.8f, 0);
        rvf_burst(&g->parts, RF_SMOKE, c, 14, 2.0f, 3.0f, 3.0f, 2.2f, 0);
        t->on = false;
        g->events |= RG_EV_BIG_BLAST;
        finish(g, false, RG_FAIL_TRUCK);
        return;
    }
    /* along the road, waiting for the rover when it falls behind */
    float tx = t->next < g->npath ? g->px[t->next] : g->lx, ty = t->next < g->npath ? g->py[t->next] : g->ly;
    float dx = rvw_d(tx - t->x), dy = rvw_d(ty - t->y);
    float dist = sqrtf(dx * dx + dy * dy);
    if (dist < 8.0f && t->next < g->npath) t->next++;
    if (t->next >= g->npath - 1 && d2(g->lx, g->ly, t->x, t->y) < 14.0f * 14.0f) {
        if (g->state == RG_ST_RUN) finish(g, true, 0);
        t->v = 0;
        return;
    }
    float rd = sqrtf(d2(t->x, t->y, g->r.x, g->r.y));
    float want = g->state == RG_ST_RUN ? (rd > 70.0f ? 0.0f : 6.5f) : 0.0f;
    t->v += (want - t->v) * clampf(dt * 1.5f, 0, 1);
    float to = atan2f(dy, dx);
    t->yaw = wrap_pi(t->yaw + clampf(wrap_pi(to - t->yaw), -0.8f * dt, 0.8f * dt));
    float fx = rvr_cos(t->yaw), fy = rvr_sin(t->yaw);
    float nx = rvw_wrap(t->x + fx * t->v * dt), ny = rvw_wrap(t->y + fy * t->v * dt);
    if (!rvw_liquid(w, nx, ny)) {
        t->x = nx;
        t->y = ny;
    }
    t->roll += t->v * dt / 0.6f;
    float hF = rvw_height(w, rvw_wrap(t->x + fx * 2.0f), rvw_wrap(t->y + fy * 2.0f));
    float hB = rvw_height(w, rvw_wrap(t->x - fx * 2.0f), rvw_wrap(t->y - fy * 2.0f));
    t->z = (hF + hB) * 0.5f;
    float f[3] = { fx, fy, (hF - hB) / 4.0f }, l = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    for (int k = 0; k < 3; k++) t->f[k] = f[k] / l;
    t->r[0] = fy;
    t->r[1] = -fx;
    t->r[2] = 0;
    t->u[0] = t->r[1] * t->f[2] - t->r[2] * t->f[1];
    t->u[1] = t->r[2] * t->f[0] - t->r[0] * t->f[2];
    t->u[2] = t->r[0] * t->f[1] - t->r[1] * t->f[0];
}

/* --------------------------------------------------------------------------
 * The rover
 * -------------------------------------------------------------------------- */

static int nearest_foe(const rg_game_t *g, float maxd, float *bd2)
{
    int best = -1;
    float bd = maxd * maxd;
    for (int i = 0; i < RG_FOES; i++) {
        const rg_foe_t *f = &g->foe[i];
        if (!f->on || (f->kind == RM_WORM && f->emerge < 0.5f)) continue;
        float d = d2(f->x, f->y, g->r.x, g->r.y);
        if (d < bd) {
            bd = d;
            best = i;
        }
    }
    if (bd2) *bd2 = bd;
    return best;
}

/* development: drive to the objective, or about, and fire at the nearest */
static void autopilot(rg_game_t *g, const rw_world_t *w)
{
    rg_rover_t *r = &g->r;
    float bd;
    int best = nearest_foe(g, 1e4f, &bd);
    float head = r->yaw + 0.3f * rvr_sin(g->t * 0.2f);
    g->in_aim = false;
    g->in_fire = false;
    if (best >= 0) {
        const rg_foe_t *f = &g->foe[best];
        float rel = wrap_pi(atan2f(rvw_d(f->y - r->y), rvw_d(f->x - r->x)) - r->yaw);
        g->in_aim_x = -rvr_sin(rel);
        g->in_aim_y = rvr_cos(rel);
        g->in_aim = bd < (g->staged == 2 ? 14.0f * 14.0f : 110.0f * 110.0f);
    }
    if (g->staged) {
        g->in_steer = clampf(wrap_pi(g->stage_yaw + 0.12f * rvr_sin(g->t * 0.4f) - r->yaw) * 1.5f, -1, 1);
        g->in_throttle = g->staged == 2 ? 0.0f : 0.32f;
        return;
    }
    float ox, oy, oz;
    bool obj = rvg_objective(g, &ox, &oy, &oz);
    if (g->kind == RG_ESCORT && g->truck.on) {
        /* beside the truck, a little ahead */
        ox = g->truck.x + g->truck.f[0] * 14.0f + g->truck.r[0] * 8.0f;
        oy = g->truck.y + g->truck.f[1] * 14.0f + g->truck.r[1] * 8.0f;
    }
    float thr = 0.75f;
    if (obj && g->kind != RG_DEFEND && g->kind != RG_BOSS && g->kind != RG_FREE && g->kind != RG_SURVIVE) {
        head = atan2f(rvw_d(oy - r->y), rvw_d(ox - r->x));
        float od = sqrtf(d2(ox, oy, r->x, r->y));
        /* slow near it: astronauts are picked up below 50 km/h */
        if (od < 30.0f) thr = r->v > 9.0f ? -0.5f : 0.35f;
        if (g->kind == RG_ESCORT && od < 10.0f) thr = 0.2f;
    } else if (best >= 0) {
        const rg_foe_t *f = &g->foe[best];
        float to = atan2f(rvw_d(f->y - r->y), rvw_d(f->x - r->x));
        float d = sqrtf(bd);
        head = d > 45.0f ? to : to + 1.2f;
        if (g->kind == RG_DEFEND && d2(g->ant.x, g->ant.y, r->x, r->y) > 60.0f * 60.0f)
            head = atan2f(rvw_d(g->ant.y - r->y), rvw_d(g->ant.x - r->x));
    }
    /* away from the pools and the walls */
    float ax = rvw_wrap(r->x + rvr_cos(head) * 14.0f), ay = rvw_wrap(r->y + rvr_sin(head) * 14.0f);
    if (rvw_liquid(w, ax, ay) || rvw_height(w, ax, ay) > r->z + 6.0f) head += 1.4f;
    /* stuck against something: back out turning, then on */
    static float s_stuck, s_back;
    if (fabsf(r->v) < 1.0f && thr > 0.3f) s_stuck += 1.0f / 60.0f;
    else s_stuck = 0;
    if (s_stuck > 1.2f) {
        s_back = 1.6f;
        s_stuck = 0;
    }
    if (s_back > 0) {
        s_back -= 1.0f / 60.0f;
        g->in_steer = 1.0f;
        g->in_throttle = -0.8f;
        return;
    }
    g->in_steer = clampf(wrap_pi(head - r->yaw) * 1.5f, -1, 1);
    g->in_throttle = thr;
}

static void step_rover(rg_game_t *g, const rw_world_t *w, float dt)
{
    rg_rover_t *r = &g->r;
    const rg_stats_t *st = &g->st;
    bool run = g->state == RG_ST_RUN && !r->wrecked;
    float thr = run ? clampf(g->in_throttle, -1, 1) : 0;
    float fx = rvr_cos(r->yaw), fy = rvr_sin(r->yaw);
    if (!r->air) {
        /* the engine, the slope, the brakes */
        float hF = rvw_height(w, rvw_wrap(r->x + fx * 1.6f), rvw_wrap(r->y + fy * 1.6f));
        float hB = rvw_height(w, rvw_wrap(r->x - fx * 1.6f), rvw_wrap(r->y - fy * 1.6f));
        float slope = (hF - hB) / 3.2f;
        float acc = thr * (thr * r->v < 0 ? 18.0f : st->accel) - w->gravity * 0.55f * slope - r->v * 0.22f;
        if (fabsf(thr) < 0.05f) acc -= r->v * 1.4f;
        r->v = clampf(r->v + acc * dt, -7.0f, st->vmax);
        float sv = run ? clampf(g->in_steer, -1, 1) : 0.0f;
        float stg = sv * (0.55f - clampf(fabsf(r->v) / st->vmax, 0, 1) * 0.25f) * st->steer;
        r->steer += (stg - r->steer) * clampf(dt * 6.0f, 0, 1);
        r->yaw = wrap_pi(r->yaw + r->v * rvr_sin(r->steer) / rvr_cos(r->steer) / (2.0f * WX) * dt);
        fx = rvr_cos(r->yaw);
        fy = rvr_sin(r->yaw);
    }
    float nx = rvw_wrap(r->x + fx * r->v * dt), ny = rvw_wrap(r->y + fy * r->v * dt);
    /* a wall: the ground ahead (or behind) rising more than it can climb */
    float sg = r->v > 0 ? 1.0f : -1.0f;
    float hw = rvw_height(w, rvw_wrap(r->x + fx * 2.6f * sg), rvw_wrap(r->y + fy * 2.6f * sg));
    bool wall = hw - (r->air ? r->z : rvw_height(w, r->x, r->y)) > st->wall;
    if (wall) {
        r->v *= -0.25f;
    } else if (rvw_liquid(w, rvw_wrap(nx + fx * 2.0f * sg), rvw_wrap(ny + fy * 2.0f * sg))) {
        r->v *= -0.3f;
        /* lava and acid bite */
        if (w->liq_glow) hurt_rover(g, 0.3f * dt);
    } else {
        r->x = nx;
        r->y = ny;
    }
    r->roll += r->v * dt / WR;
    /* the four wheels' ground */
    float rx = fy, ry = -fx;
    float h[4];
    for (int i = 0; i < 4; i++) {
        float x = i < 2 ? WX : -WX, y = (i & 1) ? WY : -WY;
        h[i] = rvw_height(w, rvw_wrap(r->x + fx * x + rx * y), rvw_wrap(r->y + fy * x + ry * y));
    }
    float mean = (h[0] + h[1] + h[2] + h[3]) * 0.25f;
    float pz = ((h[0] + h[1]) - (h[2] + h[3])) / (4.0f * WX);
    float rz = ((h[1] + h[3]) - (h[0] + h[2])) / (4.0f * WY);
    /* off a crest it flies: the ground falls away faster than gravity
     * would bring it down */
    float grav = w->gravity;
    if (r->air) {
        r->air_t += dt;
        r->vz -= grav * dt;
        r->z += r->vz * dt;
        if (r->z <= mean) {
            if (r->air_t > 0.35f) g->events |= RG_EV_LAND;
            if (r->vz < -9.0f) hurt_rover(g, (-r->vz - 9.0f) * 0.004f);
            r->z = mean;
            r->air = false;
            r->vz = 0;
        }
        for (int i = 0; i < 4; i++) r->wheel_z[i] += (-0.25f - r->wheel_z[i]) * clampf(dt * 6.0f, 0, 1);
        return;
    }
    float zp = r->z + r->vz * dt - 0.5f * grav * dt * dt;
    if (mean < zp - 0.08f && r->v > 6.0f) {
        r->air = true;
        r->air_t = 0;
        r->vz -= grav * dt;
        r->z = zp;
        return;
    }
    float nvz = (mean - r->z) / (dt > 0 ? dt : 1);
    r->vz = clampf(nvz, -20.0f, 9.0f);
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
        static const uint32_t DUST[RW_WORLDS] = { 0xC8845A, 0xE8EEFF, 0x9A6AC8, 0x5A4A44, 0xF4ECFA };
        for (int s = 0; s < 2; s++) {
            float q[3] = { r->x - fx * WX + rx * (s ? WY : -WY), r->y - fy * WX + ry * (s ? WY : -WY), r->z + 0.3f };
            float v[3] = { -fx * r->v * 0.15f, -fy * r->v * 0.15f, 1.2f };
            rvf_add(&g->parts, RF_DUST, q, v, 1.1f, 0.45f, rvr_565(DUST[w->kind % RW_WORLDS]));
        }
    }
}

static void step_guns(rg_game_t *g, float dt)
{
    rg_rover_t *r = &g->r;
    const rg_stats_t *st = &g->st;
    bool run = g->state == RG_ST_RUN && !r->wrecked;
    /* the turret: towards the right cross, up to the nearest creature it faces */
    if (g->in_aim) {
        float want = atan2f(-g->in_aim_x, g->in_aim_y);
        float e = wrap_pi(want - r->aim_yaw);
        r->aim_yaw = wrap_pi(r->aim_yaw + clampf(e, -4.5f * dt, 4.5f * dt));
    }
    r->aim_yaw = wrap_pi(r->aim_yaw + g->in_turn * dt);
    {
        /* arcade: the guns lean to the creature nearest their line, led by
         * its speed, up or down to it */
        float gy = r->yaw + r->aim_yaw, best = 0.3f, pitch = 0.03f, lead = 0;
        bool any = false;
        for (int i = 0; i < RG_FOES; i++) {
            const rg_foe_t *fo = &g->foe[i];
            if (!fo->on || (fo->kind == RM_WORM && fo->emerge < 0.5f)) continue;
            float dx = rvw_d(fo->x - r->x), dy = rvw_d(fo->y - r->y);
            float d = sqrtf(dx * dx + dy * dy);
            if (d > 150.0f || d < 2.0f) continue;
            float t = d / 150.0f;
            float lx = dx + rvr_cos(fo->yaw) * fo->v * t, ly = dy + rvr_sin(fo->yaw) * fo->v * t;
            float off = wrap_pi(atan2f(ly, lx) - gy);
            if (fabsf(off) > best) continue;
            best = fabsf(off);
            lead = off;
            any = true;
            pitch = atan2f(fo->z + foe_height(fo) - (r->z + 1.9f), d);
        }
        if (any) r->aim_yaw = wrap_pi(r->aim_yaw + clampf(lead, -2.5f * dt, 2.5f * dt));
        pitch = clampf(pitch, -0.2f, 0.7f);
        r->aim_pitch += (pitch - r->aim_pitch) * clampf(dt * 6.0f, 0, 1);
    }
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
    if (run && want_fire && r->reload <= 0 && !r->hot) {
        rm_pose_t ps;
        rvg_rover_pose(g, &ps, false);
        float m[2][3], d[3];
        rvm_muzzle(&ps, m);
        gun_dir(r, d);
        const float *mm = m[r->barrel];
        float p[3];
        for (int k = 0; k < 3; k++) p[k] = (k == 0 ? r->x : k == 1 ? r->y : r->z) + r->f[k] * mm[0] + r->r[k] * mm[1] + r->u[k] * mm[2];
        float v[3] = { d[0] * 150.0f + r->f[0] * r->v, d[1] * 150.0f + r->f[1] * r->v, d[2] * 150.0f };
        rg_shot_t *s = shoot(g, p, v, true, rvr_565(ps.glow), st->dmg);
        if (s) s->splash = st->splash;
        r->barrel ^= 1;
        r->reload = st->reload;
        r->muzzle = 1;
        r->heat += 0.04f * st->heat_k;
        if (r->heat >= 1.0f) {
            r->heat = 1.0f;
            r->hot = true;
            g->events |= RG_EV_HOT;
        }
        g->events |= RG_EV_FIRE;
    }
    /* the rockets: by themselves, at the nearest */
    if (run && st->rocket_s > 0) {
        r->rocket_t -= dt;
        float bd;
        int t = nearest_foe(g, 120.0f, &bd);
        if (r->rocket_t <= 0 && t >= 0) {
            float p[3] = { r->x - r->f[0] * 0.4f, r->y - r->f[1] * 0.4f, r->z + 2.6f };
            float v[3] = { r->f[0] * 30.0f, r->f[1] * 30.0f, 16.0f };
            rg_shot_t *s = shoot(g, p, v, true, rvr_565(0xFFB040), 3.0f * st->dmg);
            if (s) {
                s->home = t;
                s->life = 4.0f;
                s->splash = 4.0f;
            }
            r->rocket_t = st->rocket_s;
            g->events |= RG_EV_ROCKET;
        }
    }
}

/* --------------------------------------------------------------------------
 * The step
 * -------------------------------------------------------------------------- */

void rvg_step(rg_game_t *g, const rw_world_t *w, float dt)
{
    rg_rover_t *r = &g->r;
    float t0 = g->t;
    g->t += dt;
    g->banner_t += dt;
    if (g->state == RG_ST_COUNT) {
        if ((int)floorf(t0) != (int)floorf(g->t)) g->events |= RG_EV_COUNT;
        if (g->t >= 0) {
            g->state = RG_ST_RUN;
            g->t = 0;
            g->events |= RG_EV_GO;
            banner(g, RT_W_GO);
            if (g->kind == RG_BOSS) spawn_boss(g, w);
        }
    }
    if (g->autopilot && g->state != RG_ST_DONE) autopilot(g, w);
    step_rover(g, w, dt);
    step_guns(g, dt);
    r->hurt -= dt * 3.0f;
    if (r->hurt < 0) r->hurt = 0;
    /* arcade: the armour mends itself, the shield comes back */
    if (!r->wrecked) {
        r->armor = clampf(r->armor + dt * 0.02f, 0, 1);
        r->shield_t += dt;
        if (r->shield_t > 3.0f) r->shield = clampf(r->shield + dt * 0.12f, 0, g->st.shield_max);
    } else {
        r->wreck_t += dt;
        if (rvf_rand(&g->parts) < dt * 12.0f) {
            float q[3] = { r->x, r->y, r->z + 1.4f }, v[3] = { 0, 0, 2.0f };
            rvf_add(&g->parts, RF_SMOKE, q, v, 2.5f, 1.0f, 0);
        }
        if (g->kind == RG_FREE && r->wreck_t > 2.5f) {
            /* the free drive: back at the base, mended */
            r->wrecked = false;
            r->armor = 1.0f;
            r->x = rvw_wrap(g->lx + 12.0f);
            r->y = g->ly;
            r->z = rvw_height(w, r->x, r->y);
            r->v = 0;
            g->credits = g->credits * 3 / 4;
        } else if (g->kind != RG_FREE && g->state == RG_ST_RUN) {
            finish(g, false, RG_FAIL_WRECKED);
        }
    }
    if (g->state != RG_ST_COUNT) {
        step_foes(g, w, dt);
        if (g->state == RG_ST_RUN) step_spawn(g, w, dt);
    }
    step_shots(g, w, dt);
    if (g->state == RG_ST_RUN) step_items(g, w, dt);
    step_truck(g, w, dt);
    if (g->ant.on) {
        g->ant.hurt -= dt * 3.0f;
        if (g->ant.hurt < 0) g->ant.hurt = 0;
        if (g->ant.hp <= 0 && g->state == RG_ST_RUN) {
            float c[3] = { g->ant.x, g->ant.y, g->ant.z + 5.0f };
            rvf_burst(&g->parts, RF_FIRE, c, 24, 3.0f, 6.0f, 1.2f, 1.8f, 0);
            rvf_burst(&g->parts, RF_SMOKE, c, 14, 3.0f, 3.0f, 3.0f, 2.2f, 0);
            g->ant.on = false;
            g->events |= RG_EV_BIG_BLAST;
            finish(g, false, RG_FAIL_ANTENNA);
        }
    }
    rvf_parts_step(&g->parts, w, dt);
    /* the planet's own: embers in Brasa's air */
    if (w->embers && rvf_rand(&g->parts) < dt * 10.0f) {
        float a = rvf_rand(&g->parts) * 6.28f, d = 6.0f + rvf_rand(&g->parts) * 40.0f;
        float q[3] = { r->x + rvr_cos(a) * d, r->y + rvr_sin(a) * d, r->z + rvf_rand(&g->parts) * 4.0f };
        float v[3] = { 0.5f, 0.3f, 1.5f + rvf_rand(&g->parts) * 2.0f };
        rvf_add(&g->parts, RF_SPARK, q, v, 2.5f, 0.07f, rvr_565(0xFF8030));
    }
    g->flash -= dt * 2.0f;
    if (g->flash < 0) g->flash = 0;
    if (g->state != RG_ST_RUN) return;
    /* the mission's ends */
    switch (g->kind) {
    case RG_HUNT:
        if (g->kills >= g->goal) finish(g, true, 0);
        break;
    case RG_SURVIVE:
    case RG_DEFEND:
        if (g->t >= g->limit) {
            if (g->kind == RG_SURVIVE) {
                lander_at(g, w, rvw_wrap(r->x + r->f[0] * 14.0f), rvw_wrap(r->y + r->f[1] * 14.0f));
                banner(g, RT_W_SHIP_COMING);
            }
            finish(g, true, 0);
        }
        break;
    case RG_BOSS:
        if (g->t > 2.0f && (g->boss < 0 || !g->foe[g->boss].on)) finish(g, true, 0);
        break;
    case RG_FREE: {
        /* the base: stopped on it, its panel; it must be left before it opens again */
        bool on = g->lander && d2(g->lx, g->ly, r->x, r->y) < 10.0f * 10.0f;
        if (!on) g->base_left = true;
        if (on && g->base_left && fabsf(r->v) < 3.0f) {
            g->at_base = true;
            g->base_left = false;
            g->events |= RG_EV_BASE;
        }
        break;
    }
    default: break;
    }
    if (g->limit > 0 && g->t >= g->limit && g->state == RG_ST_RUN) finish(g, false, RG_FAIL_TIME);
}

void rvg_repair(rg_game_t *g)
{
    g->r.armor = 1.0f;
    g->r.shield = g->st.shield_max;
}

void rvg_showcase(rg_game_t *g, const rw_world_t *w)
{
    rg_rover_t *r = &g->r;
    memset(g->foe, 0, sizeof g->foe);
    memset(g->shot, 0, sizeof g->shot);
    memset(g->item, 0, sizeof g->item);
    g->truck.on = false;
    g->ant.on = false;
    g->lander = false;
    g->state = RG_ST_RUN;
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
        f->scale = 1.0f;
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

/* --------------------------------------------------------------------------
 * What is kept
 * -------------------------------------------------------------------------- */

void rvg_load(rg_save_t *s)
{
    memset(s, 0, sizeof *s);
    char k[16];
    int32_t v;
    for (int m = 0; m < RG_MISSIONS; m++) {
        snprintf(k, sizeof k, "ex_s%d", m);
        if (aos_hal_pref_get_i32(k, &v) && v >= 0 && v <= 3) s->stars[m] = (uint8_t)v;
        snprintf(k, sizeof k, "ex_t%d", m);
        if (aos_hal_pref_get_i32(k, &v) && v > 0) s->best_ms[m] = (uint32_t)v;
    }
    if (aos_hal_pref_get_i32("ex_cr", &v) && v >= 0) s->credits = v;
    for (int u = 0; u < RU_UPS; u++) {
        snprintf(k, sizeof k, "ex_u%d", u);
        if (aos_hal_pref_get_i32(k, &v) && v >= 0 && v <= 3) s->up[u] = (uint8_t)v;
    }
    for (int c = 0; c < RC_KINDS; c++) {
        snprintf(k, sizeof k, "ex_o%d", c);
        if (aos_hal_pref_get_i32(k, &v)) s->own[c] = (uint8_t)v;
        s->own[c] |= 1;
        snprintf(k, sizeof k, "ex_l%d", c);
        if (aos_hal_pref_get_i32(k, &v) && v >= 0 && v < RC_OPTS && (s->own[c] >> v & 1)) s->sel[c] = (uint8_t)v;
    }
}

void rvg_store(const rg_save_t *s)
{
    char k[16];
    for (int m = 0; m < RG_MISSIONS; m++) {
        snprintf(k, sizeof k, "ex_s%d", m);
        aos_hal_pref_set_i32(k, s->stars[m]);
        snprintf(k, sizeof k, "ex_t%d", m);
        aos_hal_pref_set_i32(k, (int32_t)s->best_ms[m]);
    }
    aos_hal_pref_set_i32("ex_cr", s->credits);
    for (int u = 0; u < RU_UPS; u++) {
        snprintf(k, sizeof k, "ex_u%d", u);
        aos_hal_pref_set_i32(k, s->up[u]);
    }
    for (int c = 0; c < RC_KINDS; c++) {
        snprintf(k, sizeof k, "ex_o%d", c);
        aos_hal_pref_set_i32(k, s->own[c]);
        snprintf(k, sizeof k, "ex_l%d", c);
        aos_hal_pref_set_i32(k, s->sel[c]);
    }
}

int rvg_total_stars(const rg_save_t *s)
{
    int n = 0;
    for (int m = 0; m < RG_MISSIONS; m++) n += s->stars[m];
    return n;
}
