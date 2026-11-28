/*
 * CORSARIO - the game (see pr_game.h)
 */
#include "pr_game.h"
#include "pr_text.h"

#include "aos_hal.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define PI          3.14159265f
#define BALL_V      78.0f       /* a ball's speed out of the muzzle, m/s */
#define G           9.8f
#define COUNT_S     3.0f

static const int WORLD_NEEDS[PW_WORLDS] = { 0, 4, 9, 15, 22 };
static const int UP_COST[3] = { 150, 350, 700 };

int prm_mission_world(int mission)
{
    return mission < 0 ? 0 : (mission / PG_KINDS) % PW_WORLDS;
}

int prm_mission_kind(int mission)
{
    return mission < 0 ? PG_FREE : mission % PG_KINDS;
}

int prm_world_needs(int world)
{
    return WORLD_NEEDS[world % PW_WORLDS];
}

int prm_up_cost(int up, int level)
{
    (void)up;
    return level >= 0 && level < 3 ? UP_COST[level] : 0;
}

void prm_fmt_time(char *b, int n, float t)
{
    if (t < 0) t = 0;
    int ds = (int)(t * 10.0f + 0.5f);
    snprintf(b, (size_t)n, "%d:%02d.%d", ds / 600, (ds / 10) % 60, ds % 10);
}

/* --------------------------------------------------------------------------
 * Little helpers
 * -------------------------------------------------------------------------- */

static uint32_t s_rng = 1;

static float rnd(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return (float)(s_rng >> 8) * (1.0f / 16777216.0f);
}

static inline float clampf(float v, float a, float b)
{
    return v < a ? a : (v > b ? b : v);
}

static float dist2(float ax, float ay, float bx, float by)
{
    float dx = prw_d(bx - ax), dy = prw_d(by - ay);
    return dx * dx + dy * dy;
}

static bool deep_at(const pw_world_t *w, float x, float y, float d)
{
    return prw_depth(w, prw_wrap(x), prw_wrap(y)) > d;
}

/* open water all along from a to b */
static bool clear_path(const pw_world_t *w, float ax, float ay, float bx, float by, float d)
{
    float dx = prw_d(bx - ax), dy = prw_d(by - ay);
    float l = sqrtf(dx * dx + dy * dy);
    int n = (int)(l / 15.0f) + 1;
    for (int i = 0; i <= n; i++) {
        float t = (float)i / (float)n;
        if (!deep_at(w, ax + dx * t, ay + dy * t, d)) return false;
    }
    return true;
}

static void banner(pg_game_t *g, int word)
{
    g->banner = word;
    g->banner_t = 0;
}

/* --------------------------------------------------------------------------
 * The ships
 * -------------------------------------------------------------------------- */

static pg_ship_t *add_ship(pg_game_t *g, int role, int cls, float x, float y, float yaw)
{
    for (int i = 1; i < PG_SHIPS; i++) {
        pg_ship_t *s = &g->s[i];
        if (s->on) continue;
        memset(s, 0, sizeof *s);
        s->on = true;
        s->role = role;
        prv_init(&s->b, cls, x, y, yaw);
        s->b.in_sail = 1.0f;
        s->b.sail = 1.0f;
        s->b.v = 4.0f;
        prf_trail_reset(&s->trail);
        s->guns = cls == PB_SLOOP ? 2 : cls == PB_BRIG ? 4 : 6;
        s->reload_s = 8.5f - 0.4f * (float)g->world;
        s->dmg = 3.5f + 0.5f * (float)g->world;
        s->tx = x;
        s->ty = y;
        s->think = rnd() * 2.0f;
        switch (role) {
        case PG_NAVY:
        case PG_ESCORT:
            s->hull = 0x2A3A5E;
            s->paint = 0xE0B040;
            s->sail = 0xF4F2EA;
            s->hostile = role == PG_ESCORT;
            break;
        case PG_RIVAL:
            s->hull = 0x3A2C22;
            s->paint = i == 1 ? 0x2E7A3A : i == 2 ? 0x8A3A8E : 0xC07020;
            s->sail = i == 1 ? 0xE8E0C8 : 0xD8CDB0;
            break;
        default:
            s->hull = 0x6A5034;
            s->paint = 0x7A6A4A;
            s->sail = 0xE2D6B6;
            break;
        }
        /* in the fog, whoever is not racing is a ghost */
        if (g->world == PW_NIEBLA && role != PG_RIVAL && role != PG_TRADER) {
            s->ghost = true;
            s->hull = 0x2A2E2C;
            s->sail = 0xB8E8C8;
        }
        return s;
    }
    return NULL;
}

void prm_apply_upgrades(pg_ship_t *s, const int up[PG_UPS])
{
    pv_boat_t *b = &s->b;
    float frac = b->hp / b->hp_max;
    b->speed_k = 1.0f + 0.07f * (float)up[PG_UP_SAILS];
    b->turn_k = 1.0f + 0.05f * (float)up[PG_UP_SAILS];
    b->hp_max = 100.0f * (1.0f + 0.3f * (float)up[PG_UP_HULL]);
    b->hp = b->hp_max * frac;
    s->guns = 3 + up[PG_UP_GUNS];
    s->reload_s = 5.0f - 0.8f * (float)up[PG_UP_RELOAD];
    s->dmg = 12.0f;
}

static const pg_game_t *s_game;     /* the game being stepped, for the helmsmen */

/* The helmsman: a heading for (tx, ty), tacking when the wind is ahead,
 * clear of the other ships and off the land; then the rudder */
void prm_steer(pg_ship_t *s, const pw_world_t *w, float tx, float ty, float dt)
{
    pv_boat_t *b = &s->b;
    float dx = prw_d(tx - b->x), dy = prw_d(ty - b->y);
    float want = atan2f(dy, dx);
    s->give_way = false;
    if (s_game) {
        /* a ship close ahead: bear away from it, or if that puts the bow in
         * the wind, ease the sails and let it pass */
        for (int i = 0; i < PG_SHIPS; i++) {
            const pg_ship_t *o = &s_game->s[i];
            if (o == s || !o->on || o->b.sunk) continue;
            float ox = prw_d(o->b.x - b->x), oy = prw_d(o->b.y - b->y);
            float d2 = ox * ox + oy * oy, near = (b->len + o->b.len) * 1.1f;
            if (d2 > near * near) continue;
            float rel = prv_wrap(atan2f(oy, ox) - want);
            if (fabsf(rel) >= 1.0f) continue;
            float alt = want + (rel > 0 ? -0.6f : 0.6f);
            if (prv_polar(prv_wrap(b->wind_dir + PI - alt)) > 0.3f) want = alt;
            else if (i < (int)(s - s_game->s)) s->give_way = true;
        }
    }
    float from = b->wind_dir + PI;
    bool tacking = prv_polar(prv_wrap(from - want)) < 0.35f;
    if (tacking) {
        /* close hauled on a tack, kept a while: no zigzag every second */
        float t1 = prv_wrap(from + 1.15f), t2 = prv_wrap(from - 1.15f);
        if (s->think <= 0 || !s->tack) {
            s->tack = fabsf(prv_wrap(t1 - want)) < fabsf(prv_wrap(t2 - want)) ? 1 : -1;
            s->think = 12.0f;
        }
        want = s->tack > 0 ? t1 : t2;
    }
    /* off the land: the nearest heading whose way ahead is clear and that
     * the wind allows; none, and the other tack */
    float best = want;
    bool found = false;
    for (int pass = 0; pass < 2 && !found; pass++) {
        for (int k = 0; k <= 10; k++) {
            float h = want + (float)((k + 1) / 2) * 0.28f * ((k & 1) ? 1.0f : -1.0f);
            if (k > 0 && prv_polar(prv_wrap(from - h)) < 0.3f) continue;
            bool ok = true;
            for (int r = 25; r <= 125 && ok; r += 25) ok = deep_at(w, b->x + cosf(h) * (float)r, b->y + sinf(h) * (float)r, 2.0f);
            if (ok) {
                best = h;
                found = true;
                break;
            }
        }
        if (!found) {
            s->tack = -s->tack;
            s->think = 12.0f;
            want = tacking ? (s->tack > 0 ? prv_wrap(from + 1.15f) : prv_wrap(from - 1.15f)) : want + PI;
            best = want;
        }
    }
    float err = prv_wrap(best - b->yaw);
    b->in_rud = clampf(-err / 0.4f, -1, 1);
    s->think -= dt;
}

static float ship_dist2(const pg_ship_t *a, const pg_ship_t *b)
{
    return dist2(a->b.x, a->b.y, b->b.x, b->b.y);
}

/* --------------------------------------------------------------------------
 * The guns
 * -------------------------------------------------------------------------- */

/* the world point of a ship's gun port, side 0 port, 1 starboard */
static void gun_pos(const pg_ship_t *s, const pw_world_t *w, int side, int gun, float out[3])
{
    float pos[8][3];
    int n = prb_ports(s->b.cls, s->guns, pos);
    if (gun >= n) gun = n - 1;
    const pv_boat_t *b = &s->b;
    float y = pos[gun][1] * (side ? 1.0f : -1.0f);
    for (int k = 0; k < 3; k++) out[k] = b->f[k] * pos[gun][0] + b->r[k] * y + b->u[k] * pos[gun][2];
    out[0] += b->x;
    out[1] += b->y;
    out[2] += w->water + b->z;
}

/* the best enemy abeam on a side: its index, -1 none */
static int target_on(const pg_game_t *g, int ship, int side, float maxd)
{
    const pg_ship_t *s = &g->s[ship];
    int best = -1;
    float bd = maxd * maxd;
    for (int i = 0; i < PG_SHIPS; i++) {
        const pg_ship_t *o = &g->s[i];
        if (i == ship || !o->on || o->b.sunk) continue;
        /* the player aims at anyone but its rivals in a clean race; the others only at the player */
        if (ship != 0 && i != 0) continue;
        if (ship == 0 && o->role == PG_RIVAL && !o->hostile) continue;
        float dx = prw_d(o->b.x - s->b.x), dy = prw_d(o->b.y - s->b.y);
        float d2 = dx * dx + dy * dy;
        if (d2 > bd) continue;
        float rel = prv_wrap(atan2f(dy, dx) - s->b.yaw);    /* + to port */
        float beam = side ? -PI * 0.5f : PI * 0.5f;
        if (fabsf(prv_wrap(rel - beam)) > 0.62f) continue;
        bd = d2;
        best = i;
    }
    return best;
}

bool prm_fire(pg_game_t *g, int ship, int side, const ps_sea_t *sea, const pw_world_t *w)
{
    (void)sea;
    pg_ship_t *s = &g->s[ship];
    if (!s->on || s->b.sunk || s->reload[side] > 0 || g->state != PG_ST_SAIL) return false;
    s->reload[side] = s->reload_s;
    int tgt = target_on(g, ship, side, ship == 0 ? 280.0f : 240.0f);
    float side_yaw = s->b.yaw + (side ? -PI * 0.5f : PI * 0.5f);
    float aim_yaw = side_yaw, elev = 0.05f;
    if (tgt >= 0) {
        const pv_boat_t *o = &g->s[tgt].b;
        float dx = prw_d(o->x - s->b.x), dy = prw_d(o->y - s->b.y);
        float d = sqrtf(dx * dx + dy * dy);
        /* lead it by the flight's time */
        float T = d / BALL_V;
        dx += cosf(o->yaw) * o->v * T;
        dy += sinf(o->yaw) * o->v * T;
        d = sqrtf(dx * dx + dy * dy);
        float yaw = atan2f(dy, dx);
        float off = prv_wrap(yaw - side_yaw);
        aim_yaw = side_yaw + clampf(off, -0.45f, 0.45f);
        float sn = G * d / (BALL_V * BALL_V);
        elev = 0.5f * asinf(clampf(sn, 0, 0.98f)) - 0.01f;
    }
    float spread = ship == 0 ? 0.012f : 0.06f + 0.03f * rnd();
    int fired = 0;
    for (int gun = 0; gun < s->guns; gun++) {
        for (int i = 0; i < PG_BALLS; i++) {
            pg_ball_t *bl = &g->ball[i];
            if (bl->on) continue;
            bl->on = true;
            bl->owner = ship;
            float p[3];
            gun_pos(s, w, side, gun, p);
            float yaw = aim_yaw + (rnd() - 0.5f) * spread * 2.0f;
            float el = elev + (rnd() - 0.5f) * spread;
            memcpy(bl->p, p, sizeof bl->p);
            bl->v[0] = cosf(yaw) * cosf(el) * BALL_V + cosf(s->b.yaw) * s->b.v;
            bl->v[1] = sinf(yaw) * cosf(el) * BALL_V + sinf(s->b.yaw) * s->b.v;
            bl->v[2] = sinf(el) * BALL_V;
            /* each gun a moment after the last: a rolling broadside */
            bl->life = -0.07f * (float)gun - 0.02f * rnd();
            fired++;
            break;
        }
    }
    g->events |= ship == 0 ? PG_EV_FIRE : PG_EV_FAR_FIRE;
    /* the ship heels a little away from its guns */
    s->b.rv += side ? -0.12f : 0.12f;
    return fired > 0;
}

static void ball_launch_fx(pg_game_t *g, const pg_ball_t *bl, const pg_ship_t *s)
{
    float sp = sqrtf(bl->v[0] * bl->v[0] + bl->v[1] * bl->v[1]);
    float ux = bl->v[0] / sp, uy = bl->v[1] / sp;
    float q[3] = { bl->p[0] + ux * 1.2f, bl->p[1] + uy * 1.2f, bl->p[2] };
    float v0[3] = { ux * 3.0f, uy * 3.0f, 0.3f };
    prf_add(&g->parts, PF_FLASH, q, v0, 0.12f, 1.1f);
    for (int k = 0; k < 3; k++) {
        float v[3] = { ux * (2.5f + 3.0f * (float)k) + cosf(s->b.yaw) * s->b.v * 0.6f,
                       uy * (2.5f + 3.0f * (float)k) + sinf(s->b.yaw) * s->b.v * 0.6f, 0.4f + 0.3f * (float)k };
        prf_add(&g->parts, PF_SMOKE, q, v, 3.2f + 0.6f * (float)k, 1.3f + 0.5f * (float)k);
    }
}

static void hit_ship(pg_game_t *g, int i, int owner, const float p[3])
{
    pg_ship_t *s = &g->s[i];
    float before = s->b.hp;
    s->b.hp -= g->s[owner].dmg * (0.8f + 0.4f * rnd());
    s->b.rv += (rnd() - 0.5f) * 0.08f;
    prf_burst(&g->parts, PF_SPLINTER, p, 7, 1.0f, 7.0f, 1.4f, 0.22f);
    prf_burst(&g->parts, PF_SMOKE, p, 2, 1.0f, 1.0f, 2.0f, 1.2f);
    prf_burst(&g->parts, PF_FIRE, p, 2, 0.6f, 2.0f, 0.5f, 0.8f);
    if (i == 0) g->events |= PG_EV_HURT;
    else if (owner == 0) g->events |= PG_EV_HIT;
    if (before > 0 && s->b.hp <= 0) {
        s->b.hp = 0;
        s->b.sunk = true;
        if (i == 0) {
            g->events |= PG_EV_YOU_SUNK;
        } else {
            g->events |= PG_EV_SUNK;
            if (owner == 0) {
                if (s->role == PG_CONVOY) g->sunk++;
                g->gold += s->role == PG_CONVOY ? 80 : s->role == PG_TRADER ? 60 : 40;
                banner(g, PT_W_SUNK);
            }
        }
    }
    /* a ship that is shot at fights back */
    if (i != 0 && owner == 0 && s->role != PG_RIVAL) s->hostile = true;
}

static void balls_step(pg_game_t *g, const pw_world_t *w, const ps_sea_t *sea, float t, float dt)
{
    for (int i = 0; i < PG_BALLS; i++) {
        pg_ball_t *bl = &g->ball[i];
        if (!bl->on) continue;
        if (bl->life < 0) {
            /* waiting its turn in the broadside: carried along by its ship */
            const pg_ship_t *s = &g->s[bl->owner];
            bl->p[0] += cosf(s->b.yaw) * s->b.v * dt;
            bl->p[1] += sinf(s->b.yaw) * s->b.v * dt;
            bl->life += dt;
            if (bl->life >= 0) ball_launch_fx(g, bl, s);
            continue;
        }
        bl->life += dt;
        bl->v[2] -= G * dt;
        for (int k = 0; k < 3; k++) bl->p[k] += bl->v[k] * dt;
        bl->p[0] = prw_wrap(bl->p[0]);
        bl->p[1] = prw_wrap(bl->p[1]);
        /* a hull */
        bool done = false;
        for (int s = 0; s < PG_SHIPS && !done; s++) {
            pg_ship_t *sh = &g->s[s];
            if (!sh->on || s == bl->owner || sh->b.sunk) continue;
            const pv_boat_t *b = &sh->b;
            float d[3] = { prw_d(bl->p[0] - b->x), prw_d(bl->p[1] - b->y), bl->p[2] - (w->water + b->z) };
            if (d[0] * d[0] + d[1] * d[1] > b->len * b->len) continue;
            float lx = d[0] * b->f[0] + d[1] * b->f[1] + d[2] * b->f[2];
            float ly = d[0] * b->r[0] + d[1] * b->r[1] + d[2] * b->r[2];
            float lz = d[0] * b->u[0] + d[1] * b->u[1] + d[2] * b->u[2];
            float hl = b->len * 0.5f, k = lx / hl;
            float hw = b->beam * 0.5f * (1.0f - k * k * 0.6f) + 0.3f;
            if (fabsf(lx) < hl && fabsf(ly) < hw && lz > -0.8f && lz < 4.2f) {
                hit_ship(g, s, bl->owner, bl->p);
                done = true;
            }
        }
        if (done) {
            bl->on = false;
            continue;
        }
        float sea_h = w->water + prs_height(sea, bl->p[0], bl->p[1], t);
        float land = prw_height(w, bl->p[0], bl->p[1]);
        if (land > w->water && bl->p[2] < land) {
            prf_burst(&g->parts, PF_SMOKE, bl->p, 3, 1.5f, 2.0f, 1.6f, 1.4f);
            bl->on = false;
        } else if (bl->p[2] < sea_h) {
            float q[3] = { bl->p[0], bl->p[1], sea_h };
            prf_burst(&g->parts, PF_SPRAY, q, 9, 0.8f, 6.0f, 1.1f, 0.45f);
            if (bl->owner == 0) g->events |= PG_EV_SPLASH;
            bl->on = false;
        } else if (bl->life > 6.0f) {
            bl->on = false;
        }
    }
}

/* --------------------------------------------------------------------------
 * The courses
 * -------------------------------------------------------------------------- */

/* a point of open water about r from (x, y), the way clear, not too near
 * the points before */
static int s_relax;     /* 0 strict .. 2 lenient: tried in that order */

static bool next_point(const pw_world_t *w, float x, float y, float dir, float r, float *ox, float *oy,
                       const pg_pt_t *prev, int nprev)
{
    float upwind = w->wind_dir + PI;
    float corridor = s_relax == 0 ? 40.0f : s_relax == 1 ? 20.0f : 0.0f;
    int room_r = s_relax == 0 ? 60 : 30;
    for (int tries = 0; tries < 90; tries++) {
        float a = dir + (rnd() - 0.5f) * (tries < 40 ? 2.4f : 6.28f);
        /* not straight into the wind: a long beat between islands is no fun */
        if (s_relax < 2 && fabsf(prv_wrap(a - upwind)) < (tries < 70 ? 0.6f : 0.3f)) continue;
        float rr = r * (0.8f + 0.4f * rnd());
        float px = prw_wrap(x + cosf(a) * rr), py = prw_wrap(y + sinf(a) * rr);
        if (!deep_at(w, px, py, 5.0f)) continue;
        bool near = false;
        for (int k = 0; k < nprev - 1; k++)
            if (dist2(px, py, prev[k].x, prev[k].y) < 150.0f * 150.0f) near = true;
        if (near) continue;
        /* a corridor of open water along the leg, room to tack */
        float nx = -sinf(a) * corridor, ny = cosf(a) * corridor;
        if (!clear_path(w, x, y, px, py, 3.0f) || !clear_path(w, x + nx, y + ny, px + nx, py + ny, 2.5f) ||
            !clear_path(w, x - nx, y - ny, px - nx, py - ny, 2.5f))
            continue;
        /* and round the buoy */
        bool room = true;
        for (int k = 0; k < 12 && room; k++)
            for (int rad = 30; rad <= room_r && room; rad += 30)
                room = deep_at(w, px + cosf((float)k * 0.5236f) * (float)rad, py + sinf((float)k * 0.5236f) * (float)rad, 2.5f);
        if (!room) continue;
        *ox = px;
        *oy = py;
        return true;
    }
    return false;
}

static float course_len(const pg_game_t *g, float x, float y)
{
    float L = 0;
    for (int i = 0; i < g->npt; i++) {
        L += sqrtf(dist2(x, y, g->pt[i].x, g->pt[i].y));
        x = g->pt[i].x;
        y = g->pt[i].y;
    }
    return L;
}

static void make_course(pg_game_t *g, const pw_world_t *w, int n, float x, float y, float yaw)
{
    g->npt = 0;
    float dir = yaw;
    for (int i = 0; i < n; i++) {
        float nx = 0, ny = 0;
        bool ok = false;
        for (s_relax = 0; s_relax < 3 && !ok; s_relax++) ok = next_point(w, x, y, dir, 260.0f, &nx, &ny, g->pt, g->npt);
        s_relax = 0;
        if (!ok) break;
        g->pt[g->npt].x = nx;
        g->pt[g->npt].y = ny;
        g->npt++;
        dir = atan2f(prw_d(ny - y), prw_d(nx - x)) + (rnd() - 0.5f) * 1.6f;
        x = nx;
        y = ny;
    }
}

static int nearest_port(const pw_world_t *w, float x, float y)
{
    int best = -1;
    float bd = 1e18f;
    for (int i = 0; i < w->nport; i++) {
        float d = dist2(x, y, w->port[i].x, w->port[i].y);
        if (d < bd) {
            bd = d;
            best = i;
        }
    }
    return best;
}

/* --------------------------------------------------------------------------
 * Starting
 * -------------------------------------------------------------------------- */

void prm_start(pg_game_t *g, const pw_world_t *w, const ps_sea_t *sea, int mission, const int up[PG_UPS])
{
    (void)sea;
    memset(g, 0, sizeof *g);
    g->mission = mission;
    g->kind = prm_mission_kind(mission);
    g->world = w->kind;
    g->banner = -1;
    g->fail = -1;
    g->in_port = -1;
    memcpy(g->up, up, sizeof g->up);
    s_rng = w->seed * 7919u + (uint32_t)(mission + 3) * 104729u + 1u;
    prf_parts_reset(&g->parts);
    g->thunder_t = 5.0f;
    /* the player, off the first port */
    pg_ship_t *p = &g->s[0];
    p->on = true;
    p->role = PG_PLAYER;
    prv_init(&p->b, PB_BRIG, w->start[0], w->start[1], w->start_yaw);
    p->hull = 0x4A3424;
    p->paint = 0x8E1E1A;
    p->sail = 0xEDE4CE;
    prf_trail_reset(&p->trail);
    prm_apply_upgrades(p, up);
    p->b.hp = p->b.hp_max;
    float x = w->start[0], y = w->start[1], yaw = w->start_yaw;
    float fx = cosf(yaw), fy = sinf(yaw), rx = sinf(yaw), ry = -cosf(yaw);
    switch (g->kind) {
    case PG_BUOYS:
        make_course(g, w, 7, x, y, yaw);
        break;
    case PG_RACE: {
        make_course(g, w, 5, x, y, yaw);
        int nr = g->world >= 2 ? 3 : 2;
        for (int i = 0; i < nr; i++) {
            float side = (float)(i + 1) * 32.0f * ((i & 1) ? 1.0f : -1.0f);
            pg_ship_t *s = add_ship(g, PG_RIVAL, i == 2 ? PB_SLOOP : PB_BRIG, x + rx * side - fx * 6.0f,
                                    y + ry * side - fy * 6.0f, yaw);
            if (!s) break;
            s->b.speed_k = 0.86f + 0.035f * (float)g->world + 0.03f * (float)i;
            s->hostile = g->world >= 2;
            s->reload_s = 9.0f;
            s->dmg = 6.0f;
        }
        break;
    }
    case PG_SMUGGLE: {
        /* the cargo waits in a cove some way off; it goes to the farthest port */
        float cx, cy;
        if (!next_point(w, x, y, yaw, 380.0f, &cx, &cy, g->pt, 0)) {
            cx = x + fx * 300.0f;
            cy = y + fy * 300.0f;
        }
        g->pt[0].x = cx;
        g->pt[0].y = cy;
        /* the port nearest to 700 m from the cove */
        int far = 0;
        float fd = 1e18f;
        for (int i = 0; i < w->nport; i++) {
            float d = fabsf(sqrtf(dist2(cx, cy, w->port[i].x, w->port[i].y)) - 700.0f);
            if (d < fd) {
                fd = d;
                far = i;
            }
        }
        g->pt[1].x = w->nport ? w->port[far].x : prw_wrap(cx + 500.0f);
        g->pt[1].y = w->nport ? w->port[far].y : cy;
        g->npt = 2;
        /* the navy between the cove and the port */
        int nn = 2 + (g->world >= 2);
        for (int i = 0; i < nn; i++) {
            float t = 0.3f + 0.5f * (float)i / (float)nn;
            float mx = cx + prw_d(g->pt[1].x - cx) * t + (rnd() - 0.5f) * 160.0f;
            float my = cy + prw_d(g->pt[1].y - cy) * t + (rnd() - 0.5f) * 160.0f;
            for (int k = 0; k < 20 && !deep_at(w, mx, my, 6.0f); k++) {
                mx += (rnd() - 0.5f) * 80.0f;
                my += (rnd() - 0.5f) * 80.0f;
            }
            pg_ship_t *s = add_ship(g, PG_NAVY, i == 0 ? PB_BRIG : PB_SLOOP, mx, my, rnd() * 6.28f);
            if (s) {
                s->tx = prw_wrap(mx + (rnd() - 0.5f) * 300.0f);
                s->ty = prw_wrap(my + (rnd() - 0.5f) * 300.0f);
                s->b.speed_k = 0.9f + 0.03f * (float)g->world;
            }
        }
        break;
    }
    case PG_ATTACK: {
        /* a convoy crossing ahead, an escort with it */
        float cx = x + fx * 420.0f, cy = y + fy * 420.0f;
        for (int k = 0; k < 30 && !deep_at(w, cx, cy, 6.0f); k++) {
            cx += (rnd() - 0.5f) * 120.0f;
            cy += (rnd() - 0.5f) * 120.0f;
        }
        float cyaw = yaw + PI * 0.5f;
        int nc = 2 + (g->world >= 1) + (g->world >= 3);
        for (int i = 0; i < nc; i++) {
            pg_ship_t *s = add_ship(g, PG_CONVOY, i == 0 && g->world >= 2 ? PB_GALLEON : PB_BRIG,
                                    cx - cosf(cyaw) * 60.0f * (float)i + sinf(cyaw) * 20.0f * (float)(i & 1),
                                    cy - sinf(cyaw) * 60.0f * (float)i, cyaw);
            if (s) {
                s->b.speed_k = 0.62f;
                s->tx = prw_wrap(cx + cosf(cyaw) * 1500.0f);
                s->ty = prw_wrap(cy + sinf(cyaw) * 1500.0f);
                s->reload_s = 12.0f;
                s->dmg = 2.5f;
            }
        }
        g->targets = nc;
        int ne = 1 + (g->world >= 2);
        for (int i = 0; i < ne; i++) {
            pg_ship_t *s = add_ship(g, PG_ESCORT, i ? PB_SLOOP : PB_BRIG, cx - cosf(cyaw) * 40.0f + sinf(cyaw) * 70.0f,
                                    cy - sinf(cyaw) * 40.0f - cosf(cyaw) * 70.0f * (i ? -1.0f : 1.0f), cyaw);
            if (s) {
                s->b.speed_k = 0.85f + 0.04f * (float)g->world;
                s->dmg = 3.5f + 0.5f * (float)g->world;
                s->reload_s = 7.5f - 0.4f * (float)g->world;
            }
        }
        break;
    }
    default: {
        /* free: traders going from port to port */
        for (int i = 0; i < 3; i++) {
            float a = rnd() * 6.28f, r = 200.0f + 150.0f * rnd();
            float sx = x + cosf(a) * r, sy = y + sinf(a) * r;
            for (int k = 0; k < 20 && !deep_at(w, sx, sy, 6.0f); k++) {
                sx += (rnd() - 0.5f) * 100.0f;
                sy += (rnd() - 0.5f) * 100.0f;
            }
            pg_ship_t *s = add_ship(g, PG_TRADER, i == 1 ? PB_GALLEON : i == 2 ? PB_SLOOP : PB_BRIG, sx, sy, rnd() * 6.28f);
            if (s && w->nport) {
                int pi = (int)(rnd() * (float)w->nport) % w->nport;
                s->tx = w->port[pi].x;
                s->ty = w->port[pi].y;
                s->b.speed_k = 0.7f;
            }
        }
        break;
    }
    }
    /* the times */
    float L = course_len(g, x, y);
    float est = L / (p->b.vmax * 0.72f) + 10.0f;
    switch (g->kind) {
    case PG_SMUGGLE:
        g->limit = est * 1.9f + 40.0f;
        g->par[0] = g->limit;
        g->par[1] = est * 1.3f;
        g->par[2] = est * 1.08f;
        break;
    case PG_ATTACK:
        g->par[0] = 1e9f;
        g->par[1] = 240.0f + 30.0f * (float)g->targets;
        g->par[2] = 150.0f + 25.0f * (float)g->targets;
        break;
    default:
        g->par[0] = est * 1.6f;
        g->par[1] = est * 1.25f;
        g->par[2] = est * 1.05f;
        break;
    }
    if (g->kind == PG_FREE) {
        g->state = PG_ST_SAIL;
        g->t = 0;
    } else {
        g->state = PG_ST_COUNT;
        g->t = -COUNT_S;
    }
}

void prm_repair(pg_game_t *g)
{
    g->s[0].b.hp = g->s[0].b.hp_max;
    g->s[0].b.sunk = false;
    g->s[0].b.sink = 0;
}

/* --------------------------------------------------------------------------
 * A step
 * -------------------------------------------------------------------------- */

static void finish(pg_game_t *g, bool won, int fail)
{
    if (g->state == PG_ST_DONE) return;
    g->state = PG_ST_DONE;
    g->won = won;
    g->final_t = g->t;
    g->fail = fail;
    g->stars = 0;
    if (won) {
        g->stars = 1;
        if (g->kind == PG_RACE) {
            if (g->place == 1) g->stars = 2;
            if (g->place == 1 && g->t <= g->par[2]) g->stars = 3;
        } else {
            if (g->t <= g->par[1]) g->stars = 2;
            if (g->t <= g->par[2]) g->stars = 3;
        }
        g->gold += 60 + 40 * g->world + 30 * g->stars;
        g->events |= PG_EV_FINISH;
        banner(g, g->kind == PG_RACE ? (g->place == 1 ? PT_W_WIN : PT_W_FINISH) : PT_W_FINISH);
    } else {
        g->events |= PG_EV_LOST;
        banner(g, fail >= 0 ? fail : PT_W_LOST);
    }
}

/* a navy ship sees the player: nearer than the fog lets it be hidden */
static bool sees(const pw_world_t *w, const pg_ship_t *s, const pg_ship_t *p)
{
    float r = w->fog_far * 0.32f;
    if (r > 300.0f) r = 300.0f;
    return ship_dist2(s, p) < r * r;
}

static void ai_step(pg_game_t *g, int i, const pw_world_t *w, float dt)
{
    pg_ship_t *s = &g->s[i];
    pg_ship_t *p = &g->s[0];
    pv_boat_t *b = &s->b;
    if (b->sunk) return;
    s->reload[0] -= dt;
    s->reload[1] -= dt;
    bool fight = s->hostile && !p->b.sunk && g->state == PG_ST_SAIL;
    if (s->role == PG_NAVY) {
        if (sees(w, s, p) && !p->b.sunk) {
            if (s->seen < 0) s->seen = 0;
            s->seen += dt;
            if (!s->hostile && s->seen > 1.5f) {
                s->hostile = true;
                g->events |= PG_EV_SPOTTED;
                banner(g, PT_W_SPOTTED);
            }
        } else if (s->hostile && ship_dist2(s, p) > 480.0f * 480.0f) {
            /* out of sight a while: back to its patrol */
            if (s->seen > 0) s->seen = 0;
            s->seen -= dt;
            if (s->seen < -15.0f) s->hostile = false;
        }
    }
    if (s->role == PG_RIVAL) {
        /* round the course like the player */
        if (s->next < g->npt) {
            const pg_pt_t *c = &g->pt[s->next];
            prm_steer(s, w, c->x, c->y, dt);
            if (dist2(b->x, b->y, c->x, c->y) < PG_BUOY_R * PG_BUOY_R * 1.3f) s->next++;
        } else {
            b->in_sail = 0.3f;
        }
        b->in_sail = s->next < g->npt ? (s->give_way ? 0.3f : 1.0f) : 0.3f;
    } else if (fight && ship_dist2(s, p) < 500.0f * 500.0f) {
        /* to the player's beam, and a broadside when it bears */
        float dx = prw_d(b->x - p->b.x), dy = prw_d(b->y - p->b.y);
        float lat = dx * p->b.r[0] + dy * p->b.r[1];
        float side = lat >= 0 ? 1.0f : -1.0f;
        float tx = p->b.x + p->b.r[0] * side * 85.0f + cosf(p->b.yaw) * 15.0f;
        float ty = p->b.y + p->b.r[1] * side * 85.0f + sinf(p->b.yaw) * 15.0f;
        if (s->role == PG_CONVOY) {
            /* a merchant runs, its guns only when it can */
            tx = s->tx;
            ty = s->ty;
        }
        prm_steer(s, w, tx, ty, dt);
        b->in_sail = 1.0f;
        for (int side_ = 0; side_ < 2; side_++)
            if (s->reload[side_] <= 0 && target_on(g, i, side_, 180.0f) == 0 && rnd() < dt * 2.0f)
                prm_fire(g, i, side_, NULL, w);
    } else {
        /* about its business: a port, a patrol, the convoy's way */
        if (dist2(b->x, b->y, s->tx, s->ty) < 60.0f * 60.0f) {
            if (s->role == PG_TRADER && w->nport) {
                int pi = (int)(rnd() * (float)w->nport) % w->nport;
                s->tx = w->port[pi].x;
                s->ty = w->port[pi].y;
            } else {
                s->tx = prw_wrap(b->x + (rnd() - 0.5f) * 500.0f);
                s->ty = prw_wrap(b->y + (rnd() - 0.5f) * 500.0f);
            }
        }
        prm_steer(s, w, s->tx, s->ty, dt);
        b->in_sail = s->role == PG_NAVY ? 0.7f : 1.0f;
    }
}

/* Ships that touch: each hull three circles along its keel; they are
 * pushed apart, lose way, and a hard blow hurts both */
static void collide(pg_game_t *g, const pw_world_t *w)
{
    (void)w;
    for (int i = 0; i < PG_SHIPS; i++) {
        pg_ship_t *a = &g->s[i];
        if (!a->on || a->b.sunk) continue;
        for (int j = i + 1; j < PG_SHIPS; j++) {
            pg_ship_t *b = &g->s[j];
            if (!b->on || b->b.sunk) continue;
            float reach = (a->b.len + b->b.len) * 0.5f;
            if (dist2(a->b.x, a->b.y, b->b.x, b->b.y) > reach * reach) continue;
            float ra = a->b.beam * 0.5f, rb = b->b.beam * 0.5f;
            float best = 0, nx = 0, ny = 0;
            for (int u = -1; u <= 1; u++)
                for (int v = -1; v <= 1; v++) {
                    float ax = a->b.x + cosf(a->b.yaw) * (float)u * a->b.len * 0.32f;
                    float ay = a->b.y + sinf(a->b.yaw) * (float)u * a->b.len * 0.32f;
                    float bx = b->b.x + cosf(b->b.yaw) * (float)v * b->b.len * 0.32f;
                    float by = b->b.y + sinf(b->b.yaw) * (float)v * b->b.len * 0.32f;
                    float dx = prw_d(ax - bx), dy = prw_d(ay - by);
                    float d = sqrtf(dx * dx + dy * dy);
                    float pen = ra + rb - d;
                    if (pen > best && d > 0.01f) {
                        best = pen;
                        nx = dx / d;
                        ny = dy / d;
                    }
                }
            if (best <= 0) continue;
            /* apart, half each */
            a->b.x = prw_wrap(a->b.x + nx * best * 0.5f);
            a->b.y = prw_wrap(a->b.y + ny * best * 0.5f);
            b->b.x = prw_wrap(b->b.x - nx * best * 0.5f);
            b->b.y = prw_wrap(b->b.y - ny * best * 0.5f);
            /* the closing speed along the normal */
            float va = a->b.v * (cosf(a->b.yaw) * nx + sinf(a->b.yaw) * ny);
            float vb = b->b.v * (cosf(b->b.yaw) * nx + sinf(b->b.yaw) * ny);
            float closing = vb - va;
            if (closing > 3.0f && a->b.scrape_t <= 0) {
                float hurt = (closing - 3.0f) * 2.5f;
                a->b.hp -= hurt;
                b->b.hp -= hurt;
                a->b.scrape_t = b->b.scrape_t = 1.0f;
                float q[3] = { prw_wrap(b->b.x + nx * rb), prw_wrap(b->b.y + ny * rb), w->water + 1.5f };
                prf_burst(&g->parts, PF_SPLINTER, q, 8, 1.5f, 5.0f, 1.2f, 0.25f);
                if (i == 0 || j == 0) g->events |= PG_EV_HURT;
                if (a->b.hp <= 0) a->b.hp = 0.01f;
                if (b->b.hp <= 0) b->b.hp = 0.01f;
                a->b.v *= 0.6f;
                b->b.v *= 0.6f;
            }
        }
    }
}

void prm_step(pg_game_t *g, const pw_world_t *w, const ps_sea_t *sea, float t, float dt)
{
    pg_ship_t *p = &g->s[0];
    s_game = g;
    g->banner_t += dt;
    if (g->state == PG_ST_COUNT) {
        int before = (int)ceilf(-g->t);
        g->t += dt;
        int after = (int)ceilf(-g->t);
        if (after != before && after > 0) g->events |= PG_EV_COUNT;
        if (g->t >= 0) {
            g->state = PG_ST_SAIL;
            g->events |= PG_EV_GO;
            banner(g, PT_W_GO);
        }
    } else if (g->state == PG_ST_SAIL || g->kind == PG_FREE) {
        g->t += dt;
    }
    /* the ships */
    for (int i = 0; i < PG_SHIPS; i++) {
        pg_ship_t *s = &g->s[i];
        if (!s->on) continue;
        if (i > 0) ai_step(g, i, w, dt);
        else {
            s->reload[0] -= dt;
            s->reload[1] -= dt;
        }
        float ox = s->b.x, oy = s->b.y, oyaw = s->b.yaw;
        prv_step(&s->b, w, sea, t, dt);
        if (g->state == PG_ST_COUNT) {
            /* the start: held where they are, riding the waves */
            s->b.x = ox;
            s->b.y = oy;
            s->b.yaw = oyaw;
            s->b.yawrate = 0;
        }
        if (i == 0 && (s->b.events & PV_EV_AGROUND)) {
            g->events |= PG_EV_AGROUND;
            banner(g, PT_W_AGROUND);
        }
        prf_trail_step(&s->trail, prw_wrap(s->b.x - cosf(s->b.yaw) * s->b.len * 0.45f),
                       prw_wrap(s->b.y - sinf(s->b.yaw) * s->b.len * 0.45f), s->b.beam * 0.4f,
                       s->b.sunk ? 0 : s->b.v, dt);
        /* a hurt ship smokes, a badly hurt one burns */
        float hp = s->b.hp / s->b.hp_max;
        if (hp < 0.6f && !(s->b.sunk && s->b.sink > 4.0f)) {
            s->burn -= dt;
            if (s->burn <= 0) {
                s->burn = 0.18f + hp * 0.5f;
                float q[3] = { s->b.x + cosf(s->b.yaw) * (rnd() - 0.5f) * s->b.len * 0.6f,
                               s->b.y + sinf(s->b.yaw) * (rnd() - 0.5f) * s->b.len * 0.6f, w->water + s->b.z + 3.0f };
                float v[3] = { cosf(s->b.wind_dir) * 2.0f, sinf(s->b.wind_dir) * 2.0f, 1.5f };
                prf_add(&g->parts, PF_SMOKE, q, v, 3.0f, 1.0f);
                if (hp < 0.3f) prf_add(&g->parts, PF_FIRE, q, v, 0.6f, 0.9f);
            }
        }
        if (s->b.sunk) {
            s->sunk_t += dt;
            if (i > 0 && s->sunk_t > 9.0f) s->on = false;
        }
    }
    collide(g, w);
    balls_step(g, w, sea, t, dt);
    prf_parts_step(&g->parts, w->water, dt);
    /* the storm's lightning */
    if (w->lightning) {
        g->flash -= dt * 4.0f;
        if (g->flash < 0) g->flash = 0;
        g->thunder_t -= dt;
        if (g->thunder_t <= 0) {
            g->flash = 1.0f;
            g->thunder_t = 6.0f + rnd() * 9.0f;
            g->events |= PG_EV_THUNDER;
        }
    }
    /* where the nearest enemy is, for the gamepad's A */
    g->lean = 0;
    {
        int a = target_on(g, 0, 0, 280.0f), b = target_on(g, 0, 1, 280.0f);
        if (a >= 0 && b >= 0) g->lean = ship_dist2(&g->s[a], p) < ship_dist2(&g->s[b], p) ? -1.0f : 1.0f;
        else if (a >= 0) g->lean = -1.0f;
        else if (b >= 0) g->lean = 1.0f;
    }
    /* the player sunk */
    if (p->b.sunk && p->b.sink > 0 && !(g->events & PG_EV_YOU_SUNK)) {
        if (g->kind != PG_FREE) finish(g, false, PT_W_YOU_SUNK);
    }
    if (p->b.sunk && g->kind == PG_FREE && p->sunk_t > 5.0f) {
        /* free: back at the nearest port, mended */
        int pi = nearest_port(w, p->b.x, p->b.y);
        float yaw = pi >= 0 ? w->port[pi].yaw : p->b.yaw;
        float x = pi >= 0 ? w->port[pi].x + cosf(yaw) * 50.0f : w->start[0];
        float y = pi >= 0 ? w->port[pi].y + sinf(yaw) * 50.0f : w->start[1];
        int up[PG_UPS];
        memcpy(up, g->up, sizeof up);
        prv_init(&p->b, PB_BRIG, x, y, yaw);
        prm_apply_upgrades(p, up);
        p->b.hp = p->b.hp_max;
        p->sunk_t = 0;
        prf_trail_reset(&p->trail);
    }
    if (g->state != PG_ST_SAIL) return;
    /* the mission */
    switch (g->kind) {
    case PG_BUOYS:
    case PG_RACE:
        if (g->next < g->npt && dist2(p->b.x, p->b.y, g->pt[g->next].x, g->pt[g->next].y) < PG_BUOY_R * PG_BUOY_R) {
            g->next++;
            g->events |= PG_EV_BUOY;
            if (g->next == g->npt - 1) banner(g, PT_W_LAST);
        }
        if (g->kind == PG_RACE) {
            /* the place: how many rivals are further along */
            int ahead = 0;
            for (int i = 1; i < PG_SHIPS; i++) {
                const pg_ship_t *s = &g->s[i];
                if (!s->on || s->role != PG_RIVAL || s->b.sunk) continue;
                if (s->next > g->next) ahead++;
                else if (s->next == g->next && s->next < g->npt &&
                         dist2(s->b.x, s->b.y, g->pt[s->next].x, g->pt[s->next].y) <
                             dist2(p->b.x, p->b.y, g->pt[g->next].x, g->pt[g->next].y))
                    ahead++;
            }
            if (g->next >= g->npt) {
                /* home: behind those already home */
                ahead = 0;
                for (int i = 1; i < PG_SHIPS; i++)
                    if (g->s[i].on && g->s[i].role == PG_RIVAL && g->s[i].next >= g->npt) ahead++;
            }
            g->place = ahead + 1;
        }
        if (g->next >= g->npt) finish(g, true, -1);
        break;
    case PG_SMUGGLE:
        if (!g->carrying && dist2(p->b.x, p->b.y, g->pt[0].x, g->pt[0].y) < 30.0f * 30.0f && p->b.v < 5.0f) {
            g->carrying = true;
            g->next = 1;
            g->events |= PG_EV_LOAD;
            banner(g, PT_W_LOADED);
        }
        if (g->carrying && dist2(p->b.x, p->b.y, g->pt[1].x, g->pt[1].y) < PG_PORT_R * PG_PORT_R) {
            g->next = 2;
            g->events |= PG_EV_DELIVER;
            finish(g, true, -1);
        }
        if (g->limit > 0 && g->t > g->limit) finish(g, false, PT_W_TIMEUP);
        break;
    case PG_ATTACK: {
        int left = 0;
        for (int i = 1; i < PG_SHIPS; i++)
            if (g->s[i].on && g->s[i].role == PG_CONVOY && !g->s[i].b.sunk) left++;
        g->sunk = g->targets - left;
        if (left == 0) finish(g, true, -1);
        break;
    }
    default: {
        /* free: a port when the player comes in slowly */
        int pi = nearest_port(w, p->b.x, p->b.y);
        bool in = pi >= 0 && dist2(p->b.x, p->b.y, w->port[pi].x, w->port[pi].y) < PG_PORT_R * PG_PORT_R &&
                  p->b.v < 3.5f && !p->b.sunk;
        if (in && g->in_port < 0) {
            g->in_port = pi;
            g->events |= PG_EV_PORT;
        }
        if (!in && pi >= 0 && dist2(p->b.x, p->b.y, w->port[pi].x, w->port[pi].y) > (PG_PORT_R + 30.0f) * (PG_PORT_R + 30.0f))
            g->in_port = -1;
        break;
    }
    }
}

/* --------------------------------------------------------------------------
 * Records
 * -------------------------------------------------------------------------- */

void prm_load(pg_save_t *s)
{
    memset(s, 0, sizeof *s);
    char k[16];
    int32_t v;
    for (int m = 0; m < PG_MISSIONS; m++) {
        snprintf(k, sizeof k, "pi_s%d", m);
        if (aos_hal_pref_get_i32(k, &v) && v >= 0 && v <= 3) s->stars[m] = (uint8_t)v;
        snprintf(k, sizeof k, "pi_t%d", m);
        if (aos_hal_pref_get_i32(k, &v) && v > 0) s->best_ms[m] = (uint32_t)v;
    }
    if (aos_hal_pref_get_i32("pi_gold", &v) && v >= 0) s->gold = v;
    for (int u = 0; u < PG_UPS; u++) {
        snprintf(k, sizeof k, "pi_u%d", u);
        if (aos_hal_pref_get_i32(k, &v) && v >= 0 && v <= 3) s->up[u] = (uint8_t)v;
    }
}

void prm_store(const pg_save_t *s)
{
    char k[16];
    for (int m = 0; m < PG_MISSIONS; m++) {
        snprintf(k, sizeof k, "pi_s%d", m);
        aos_hal_pref_set_i32(k, s->stars[m]);
        snprintf(k, sizeof k, "pi_t%d", m);
        aos_hal_pref_set_i32(k, (int32_t)s->best_ms[m]);
    }
    aos_hal_pref_set_i32("pi_gold", s->gold);
    for (int u = 0; u < PG_UPS; u++) {
        snprintf(k, sizeof k, "pi_u%d", u);
        aos_hal_pref_set_i32(k, s->up[u]);
    }
}

int prm_total_stars(const pg_save_t *s)
{
    int n = 0;
    for (int m = 0; m < PG_MISSIONS; m++) n += s->stars[m];
    return n;
}
