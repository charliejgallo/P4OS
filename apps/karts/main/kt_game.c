/*
 * KARTS - the race (see kt_game.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "kt_game.h"
#include "kt_tex.h"
#include "kt_world.h"

#include <math.h>
#include <string.h>

#define VMAX     27.5f          /* metres a second on the road */
#define VSAND    15.0f
#define VWATER   8.0f
#define VBOOST   37.0f
#define GRAVITY  22.0f
#define RADIUS   0.78f          /* a kart to the others */
#define YARN_R   0.42f

static float rnd(kg_t *g)
{
    g->seed = g->seed * 1664525u + 1013904223u;
    return (float)(g->seed >> 16) * (1.0f / 65536.0f);
}

/* --------------------------------------------------------------------------
 * Dust, smoke, splashes
 * -------------------------------------------------------------------------- */
static kg_bit_t *bit(kg_t *g, float x, float y, float z, float vx, float vy, float vz, float life, float r, uint32_t rgb, int alpha)
{
    int i = g->nbit;
    if (i >= KG_BITS) {
        /* the oldest place is used again */
        i = 0;
        for (int k = 1; k < KG_BITS; k++)
            if (g->bit[k].life - g->bit[k].t < g->bit[i].life - g->bit[i].t) i = k;
    } else {
        g->nbit++;
    }
    kg_bit_t *b = &g->bit[i];
    *b = (kg_bit_t){ .p = { x, y, z }, .v = { vx, vy, vz }, .life = life, .r = r, .grow = 1.2f, .col = ktr_565(rgb), .alpha = (uint8_t)alpha, .soft = 1 };
    return b;
}

static void bits_step(kg_t *g)
{
    for (int i = 0; i < g->nbit;) {
        kg_bit_t *b = &g->bit[i];
        b->t += KG_DT;
        if (b->t >= b->life) {
            *b = g->bit[--g->nbit];
            continue;
        }
        if (b->fall) b->v[2] -= 12.0f * KG_DT;
        for (int k = 0; k < 3; k++) b->p[k] += b->v[k] * KG_DT;
        b->r += b->grow * KG_DT;
        i++;
    }
}

/* --------------------------------------------------------------------------
 * The ground under a kart
 * -------------------------------------------------------------------------- */
typedef struct {
    float z;
    bool  road, sand, bridge;
} under_t;

static void under(const kg_kart_t *k, under_t *u)
{
    const kt_on_t *o = &k->on;
    float g = kt_ground(k->x, k->y), l = o->lat < 0 ? -o->lat : o->lat;
    u->road = u->bridge = false;
    u->z = g;
    if (!(o->flags & TF_GAP)) {
        bool br = (o->flags & TF_BRIDGE) != 0;
        if (l < o->hw + (br ? 0.5f : 0.0f)) {
            if (!br || k->z > o->z - 1.4f) {
                u->z = o->z + (br ? 0 : 0.05f * (1 - l / o->hw));
                u->road = true;
                u->bridge = br;
            }
        } else if (!br && l < o->hw + 4.2f) {
            /* the slope from the road's edge down to the ground, as it is drawn */
            float e = (o->flags & TF_KERB) ? 1.0f : 0.0f;
            float z = l < o->hw + e ? o->z + 0.08f : o->z + 0.08f * e - 1.25f * (l - o->hw - e) / (4.2f - e);
            if (z > g) u->z = z;
            if (l < o->hw + e) u->road = true;
        }
    }
    u->sand = !u->road;
}

int kg_heat(const kg_kart_t *k)
{
    return k->heat > 2.3f ? KG_WHITE : k->heat > 1.35f ? KG_HOT : k->heat > 0.55f ? KG_WARM : KG_COLD;
}

static void put_back(kg_kart_t *k)
{
    kt_on_t o;
    float s = k->best_s;
    kt_track_at(s, 0, &o, &k->x, &k->y);
    k->on = o;
    k->z = o.z + 0.6f;
    k->yaw = atan2f(o.ty, o.tx);
    k->vx = k->vy = k->vz = k->v = 0;
    k->spin = k->tangle = k->sunk = k->heat = k->boost = 0;
    k->slide = 0;
    k->ghost = 1.6f;
    k->nx = k->ny = 0;
    k->nz = 1;
    k->mark_d = 0;
}

/* --------------------------------------------------------------------------
 * A kart's step
 * -------------------------------------------------------------------------- */
static void mark(kg_kart_t *k, bool on)
{
    float c = ktr_cos(k->yaw + k->slip), s = ktr_sin(k->yaw + k->slip);
    const kc_model_t *m = &kc_model[k->who];
    int i = k->nmark++ % KG_TRAIL;
    for (int w = 0; w < 2; w++) {
        float a = m->wx[1], b = w ? m->wy[1] : -m->wy[1];
        kg_mark_t *q = &k->mark[w][i];
        q->x = k->x + a * c - b * s;
        q->y = k->y + a * s + b * c;
        q->z = k->z + 0.05f;
        q->heat = on ? 0.4f + (float)kg_heat(k) : -1;
    }
}

static void kart_step(kg_t *g, kg_kart_t *k, const kg_input_t *in)
{
    float c = ktr_cos(k->yaw), s = ktr_sin(k->yaw);
    float vf = k->vx * c + k->vy * s, vl = -k->vx * s + k->vy * c;
    float gas = in->gas, brake = in->brake, st = kt_clamp(in->steer, -1, 1);
    under_t u;
    under(k, &u);
    bool held = k->tangle > 0;
    if (held) {
        k->tangle -= KG_DT;
        gas *= 0.25f;
        st *= 0.3f;
        k->slide = 0;
        k->heat = 0;
    }
    k->steer += (st - k->steer) * (st * k->steer < 0 ? 0.24f : 0.16f);

    /* the slide: it begins with a little hop, turning, and holds while the
     * button does; the tyres heat, and letting go gives back what they got */
    if (!k->slide && in->slide && !k->air && !held && vf > 11 && (st > 0.30f || st < -0.30f)) {
        k->slide = st > 0 ? 1 : -1;
        k->heat = 0;
        k->vz = 2.4f;
        k->z += 0.02f;
        k->air = true;
    }
    if (k->slide && (!in->slide || vf < 8.5f)) {
        int h = kg_heat(k);
        static const float PUSH[4] = { 0, 0.55f, 1.05f, 1.75f };
        if (!in->slide && h) {
            if (PUSH[h] > k->boost) k->boost = PUSH[h];
            k->ev |= KG_EV_BOOST;
        }
        k->slide = 0;
        k->heat = 0;
    }

    float top = VMAX * k->skill, acc = 13.5f, grip = 9.0f;
    k->sand = u.sand && !k->air;
    k->wet = u.z < -0.15f && k->z < 0.1f;
    if (k->boost > 0) {
        k->boost -= KG_DT;
        top = VBOOST * k->skill;
        acc = 34;
        gas = 1;
    } else if (k->wet) {
        top = VWATER;
    } else if (k->sand) {
        top = VSAND;
    }
    if (k->air) {
        /* in the air it only keeps going, and turns a little */
        k->yaw += k->steer * 0.7f * KG_DT;
        k->air_t += KG_DT;
        grip = 0.4f;
    } else {
        k->air_t = 0;
        if (gas > 0) {
            float a = acc * gas * (1.0f - vf / top);
            if (a < -11) a = -11;
            vf += a * KG_DT;
        } else {
            vf -= vf * 0.55f * KG_DT;
        }
        if (vf > top) vf -= (vf - top) * 1.6f * KG_DT;
        if (brake > 0) vf -= (vf > 0 ? 25.0f : 9.0f) * brake * KG_DT * (vf < -6 ? 0 : 1);
        float sp = vf < 0 ? -vf : vf, rate = kt_clamp(sp / 7.0f, 0, 1) * (1.55f - 0.016f * sp);
        if (vf < 0) rate = -rate;
        if (k->slide) {
            /* the wheel opens and closes the slide, it does not undo it */
            float w = 0.62f + 0.48f * k->steer * (float)k->slide;
            k->yaw += (float)k->slide * w * 1.50f * KG_DT;
            grip = 3.4f;
            k->heat += KG_DT * (0.72f + 0.5f * kt_clamp(k->steer * (float)k->slide, 0, 1));
        } else {
            k->yaw += k->steer * rate * KG_DT;
            /* a hard turn costs */
            vf -= vf * 0.10f * (k->steer < 0 ? -k->steer : k->steer) * KG_DT;
        }
        if (k->sand) grip *= 0.65f;
    }
    /* sideways it is lost little by little; a slide gives most of it back ahead */
    float keep = 1.0f - grip * KG_DT, lost = vl * (1 - keep);
    if (keep < 0) keep = 0;
    vl *= keep;
    if (vf > 4 && !k->air) vf += (lost < 0 ? -lost : lost) * (k->slide ? 0.52f : 0.22f) * ((vl < 0 ? -vl : vl) / (vf + 1));
    c = ktr_cos(k->yaw);
    s = ktr_sin(k->yaw);
    k->vx = vf * c - vl * s;
    k->vy = vf * s + vl * c;
    if (!k->air) {
        /* the slope pulls */
        k->vx += k->nx * 13.0f * KG_DT;
        k->vy += k->ny * 13.0f * KG_DT;
    }
    k->x += k->vx * KG_DT;
    k->y += k->vy * KG_DT;
    k->v = vf;

    /* where on the circuit: near where it was */
    kt_on_t was = k->on;
    kt_track_find(k->x, k->y, was.seg, 9, &k->on);
    float la = k->on.lat < 0 ? -k->on.lat : k->on.lat;
    if (la > k->on.hw + 6 && was.s > kt_cut_a0 && was.s < kt_cut_b0 + 200) {
        /* over the sand: the other end of the cut may be nearer already */
        kt_on_t o;
        kt_track_find(k->x, k->y, kt_seg_wrap((int)((kt_cut_b0 + kt_trk.len + kt_cut_b1) * 0.5f / kt_trk.step)), 50, &o);
        float lb = o.lat < 0 ? -o.lat : o.lat;
        if (lb < la - 1 && kt_s_diff(o.s, was.s) > 0) k->on = o;
    }
    float ds = kt_s_diff(k->on.s, was.s);
    if (ds < 260 && ds > -40) k->dist += ds;

    /* the rails of the bridges and the walls of the tunnel */
    float wall = 0;
    if ((k->on.flags & TF_BRIDGE) && !(k->on.flags & TF_RAMP) && k->z > k->on.z - 1.2f) wall = k->on.hw - 0.45f;
    else if (k->on.flags & TF_TUNNEL) wall = k->on.hw + 0.7f;
    if (wall > 0 && la > wall && la < wall + 3) {
        float side = k->on.lat < 0 ? -1.0f : 1.0f, over = la - wall;
        float nx = -k->on.ty * side, ny = k->on.tx * side;
        k->x -= nx * over;
        k->y -= ny * over;
        float into = k->vx * nx + k->vy * ny;
        if (into > 0) {
            k->vx -= nx * into * 1.35f;
            k->vy -= ny * into * 1.35f;
            if (into > 3) {
                k->vx *= 0.94f;
                k->vy *= 0.94f;
                for (int i = 0; i < 3; i++) {
                    kg_bit_t *b = bit(g, k->x + nx * 0.7f, k->y + ny * 0.7f, k->z + 0.3f, k->vx * 0.6f + (rnd(g) - 0.5f) * 5, k->vy * 0.6f + (rnd(g) - 0.5f) * 5, 1 + rnd(g) * 3, 0.35f, 0.05f, 0xFFE08A, 30);
                    b->grow = 0;
                    b->fall = 1;
                    b->soft = 0;
                }
            }
        }
        k->on.lat = side * wall;
    }

    /* the ground's height, and leaving it */
    under(k, &u);
    float step = u.z - k->z;
    if (k->air || step < -0.22f) {
        if (!k->air) k->air = true;
        k->vz -= GRAVITY * KG_DT;
        k->z += k->vz * KG_DT;
        if (k->z <= u.z) {
            float hit = -k->vz;
            k->z = u.z;
            k->air = false;
            k->vz = 0;
            if (hit > 3) {
                k->squash = kt_clamp(hit * 0.032f, 0, 0.30f);
                k->ev |= KG_EV_LAND;
                for (int i = 0; i < 6; i++)
                    bit(g, k->x + (rnd(g) - 0.5f) * 1.6f, k->y + (rnd(g) - 0.5f) * 1.6f, k->z + 0.15f, k->vx * 0.4f + (rnd(g) - 0.5f) * 4, k->vy * 0.4f + (rnd(g) - 0.5f) * 4, 0.8f, 0.5f, 0.22f, u.sand ? 0xF0D9A4 : 0xD8D6DE, 14);
            }
        }
    } else {
        k->vz = kt_clamp(step / KG_DT, -12, 12);
        k->z = u.z;
    }
    /* how the ground leans, for the body and for the slope's pull */
    float n[3];
    if (u.road) {
        n[0] = -k->on.slope * k->on.tx;
        n[1] = -k->on.slope * k->on.ty;
        n[2] = 1;
    } else {
        kt_ground_n(k->x, k->y, n);
    }
    float r = k->air ? 0.02f : 0.18f;
    k->nx += (n[0] - k->nx) * r;
    k->ny += (n[1] - k->ny) * r;
    k->nz += (n[2] - k->nz) * r;

    /* deep water, or lost */
    if (k->wet && u.z < -0.9f) {
        if (k->sunk == 0) {
            k->ev |= KG_EV_SPLASH;
            for (int i = 0; i < 22; i++) {
                float a = rnd(g) * 6.283f, q = 1.5f + rnd(g) * 3.5f;
                kg_bit_t *b = bit(g, k->x, k->y, 0.1f, ktr_cos(a) * q, ktr_sin(a) * q, 3 + rnd(g) * 5, 0.9f, 0.16f, 0xF2FFFF, 26);
                b->fall = 1;
                b->grow = 0.3f;
            }
        }
        k->sunk += KG_DT;
    } else if (k->sunk > 0) {
        k->sunk -= KG_DT * 0.5f;
        if (k->sunk < 0) k->sunk = 0;
    }
    if (k->sunk > 0.75f || k->z < -6 || la > 75) put_back(k);
    if (u.road && !k->air && !(k->on.flags & (TF_GAP | TF_RAMP)) && la < k->on.hw - 1) k->best_s = k->on.s;
    /* the jump is taken again from before its strip */
    if (k->best_s > 950 && k->best_s < 1012) k->best_s = 950;

    /* what the picture needs */
    float want = k->slide ? (float)k->slide * (0.34f + 0.12f * k->steer * (float)k->slide) : 0;
    k->slip += (want - k->slip) * 0.14f;
    k->squash -= k->squash * 7 * KG_DT;
    k->roll += ((k->slide ? (float)k->slide * 0.09f : k->steer * 0.05f * kt_clamp(vf / 20, 0, 1)) - k->roll) * 0.12f;
    k->pitch += (kt_clamp((k->air ? -k->vz * 0.018f : 0) + (k->boost > 0 ? 0.06f : 0) - brake * 0.04f, -0.25f, 0.25f) - k->pitch) * 0.12f;
    k->wheel += vf * KG_DT;
    if (k->wheel > 6283.1853f) k->wheel -= 6283.1853f;
    if (k->spin > 0) k->spin = k->spin > KG_DT * 9 ? k->spin - KG_DT * 9 : 0;
    if (k->ghost > 0) k->ghost -= KG_DT;

    /* the marks: glowing by how hot the tyre is */
    bool burn = k->slide && !k->air;
    k->mark_d += (vf < 0 ? -vf : vf) * KG_DT;
    if (k->mark_d > 0.55f) {
        k->mark_d = 0;
        int last = (k->nmark + KG_TRAIL - 1) % KG_TRAIL;
        if (burn || (k->nmark && k->mark[0][last].heat >= 0)) mark(k, burn);
        else if (k->nmark) mark(k, false);
    }
    /* dust behind */
    float sp = vf < 0 ? -vf : vf;
    if (!k->air && sp > 5 && rnd(g) < (k->wet ? 0.8f : k->sand ? 0.5f : k->slide ? 0.45f : 0.0f)) {
        float b = rnd(g) < 0.5f ? -0.62f : 0.62f, bx = k->x - c * 0.8f - s * b, by = k->y - s * 0.8f + c * b;
        if (k->wet) {
            kg_bit_t *q = bit(g, bx, by, 0.1f, k->vx * 0.3f + (rnd(g) - 0.5f) * 3, k->vy * 0.3f + (rnd(g) - 0.5f) * 3, 2.5f + rnd(g) * 2, 0.5f, 0.10f, 0xF2FFFF, 24);
            q->fall = 1;
        } else if (k->sand) {
            bit(g, bx, by, k->z + 0.12f, k->vx * 0.25f, k->vy * 0.25f, 0.9f + rnd(g), 0.6f, 0.20f, 0xEFD8A2, 13);
        } else {
            static const uint32_t HC[4] = { 0xE6E4EA, 0xFFC27A, 0xFF7A3C, 0xBFF4FF };
            bit(g, bx, by, k->z + 0.10f, k->vx * 0.35f, k->vy * 0.35f, 0.7f, 0.45f, 0.15f, HC[kg_heat(k)], kg_heat(k) ? 16 : 11);
        }
    }
    if (k->boost > 0 && rnd(g) < 0.75f) {
        const kc_model_t *m = &kc_model[k->who];
        const float *p = m->pipe[rnd(g) < 0.5f ? 0 : 1];
        kg_bit_t *q = bit(g, k->x + p[0] * c - p[1] * s, k->y + p[0] * s + p[1] * c, k->z + p[2], k->vx * 0.72f, k->vy * 0.72f, 0.5f, 0.22f, 0.13f, rnd(g) < 0.5f ? 0xFFE27A : 0xFF8A3C, 26);
        q->grow = -0.3f;
    }
}

/* --------------------------------------------------------------------------
 * The board's drivers
 * -------------------------------------------------------------------------- */
static void drive(kg_t *g, kg_kart_t *k, kg_input_t *in)
{
    memset(in, 0, sizeof *in);
    float v = k->v < 0 ? 0 : k->v;
    const kt_tp_t *P = kt_trk.p;
    /* where it wants to be across the road: the good line, moved to pass who is ahead */
    k->think -= KG_DT;
    if (k->think <= 0) {
        k->think = 0.35f + rnd(g) * 0.3f;
        k->lat = (float)((k->who * 5) % 7 - 3) * 0.55f;
        for (int i = 0; i < KG_KARTS; i++) {
            const kg_kart_t *o = &g->k[i];
            float d = o->dist - k->dist;
            if (o == k || d < 0.5f || d > 11 || o->v > v + 1.5f) continue;
            float e = o->on.lat - k->on.lat;
            if (e < 2.0f && e > -2.0f) k->lat = (e > 0 ? -2.8f : 2.8f) + o->on.lat - P[k->on.seg].line * 0.7f;
        }
        /* a capsule ahead is worth it with nothing in hand */
        if (!k->item)
            for (int i = 0; i < kt_ncapsules; i++) {
                float d = kt_s_diff(kt_capsules[i].s, k->on.s);
                if (d > 4 && d < 34 && g->cap_t[i] <= 0 && ((i + k->who) & 1)) k->lat = kt_capsules[i].lat - P[k->on.seg].line * 0.7f;
            }
    }
    float look = 5.5f + 0.46f * v;
    int a = kt_seg_wrap(k->on.seg + (int)(look / kt_trk.step));
    const kt_tp_t *t = &P[a];
    float lat = kt_clamp(t->line * 0.7f + k->lat, -t->hw + 1.6f, t->hw - 1.6f);
    if (t->flags & (TF_RAMP | TF_GAP)) lat *= 0.4f;
    float tx = t->x - t->ty * lat, ty = t->y + t->tx * lat;
    float e = kt_ang(atan2f(ty - k->y, tx - k->x) - k->yaw);
    in->steer = kt_clamp(e * 2.6f, -1, 1);
    /* the bends to come say how fast */
    float lim = 99, c_at = 0;
    for (int i = 0; i < 16; i++) {
        const kt_tp_t *p = &P[kt_seg_wrap(k->on.seg + i)];
        float can = p->vmax + (float)i * 0.75f;
        if (can < lim) lim = can;
        if (i < 6 && fabsf(p->curve) > fabsf(c_at)) c_at = p->curve;
    }
    in->gas = v < lim ? 1 : 0.2f;
    if (v > lim + 3) in->brake = 0.6f;
    if (e > 0.9f || e < -0.9f) in->gas = 0.45f;
    /* a slide where the bend is long enough */
    /* how much road is left at each side of it, with a kart's half: a slide
     * turns more than a wide bend does, and is let go before the grass */
    float room = k->on.hw - fabsf(k->on.lat);
    if (k->slide) in->slide = c_at * (float)k->slide > 0.0075f && room > 1.5f && k->heat < 1.5f + 1.1f * (k->skill - 0.93f) * 10;
    else in->slide = fabsf(c_at) > 0.0165f && v > 17 && e * c_at > 0 && fabsf(e) > 0.10f && room > 3.0f;
    if (in->slide && !k->slide) in->steer = c_at > 0 ? 0.6f : -0.6f;
    /* the yarn: some time after, with somebody ahead to give it to */
    if (k->item) {
        k->item_t += KG_DT;
        if (k->item_t > 1.5f + 2.0f * (float)((k->who * 3) % 4) && k->place > 1) in->item = true;
        if (k->item_t > 9) in->item = in->back = true;
    }
}

/* --------------------------------------------------------------------------
 * The capsules and the yarn
 * -------------------------------------------------------------------------- */
static void capsule_at(int i, float p[3])
{
    kt_on_t o;
    kt_track_at(kt_capsules[i].s, kt_capsules[i].lat, &o, &p[0], &p[1]);
    p[2] = o.z + 0.95f;
}

static void throw_yarn(kg_t *g, int who, bool back)
{
    kg_kart_t *k = &g->k[who];
    for (int i = 0; i < KG_YARNS; i++) {
        kg_yarn_t *y = &g->yarn[i];
        if (y->on) continue;
        memset(y, 0, sizeof *y);
        y->on = true;
        y->from = who;
        y->to = -1;
        y->s = k->on.s + (back ? -2.4f : 2.4f);
        y->lat = k->on.lat;
        y->v = back ? -7 : (k->v > 0 ? k->v : 0) + 13;
        y->x = k->x;
        y->y = k->y;
        y->z = k->z + 0.6f;
        if (!back) {
            float best = 120;
            for (int j = 0; j < KG_KARTS; j++) {
                float d = g->k[j].dist - k->dist;
                if (j != who && d > 0 && d < best && !g->k[j].done) {
                    best = d;
                    y->to = j;
                }
            }
        }
        k->item--;
        k->item_t = 0;
        return;
    }
}

static void yarn_step(kg_t *g, kg_yarn_t *y)
{
    y->t += KG_DT;
    if (y->t > 7) {
        y->on = false;
        return;
    }
    y->s += y->v * KG_DT;
    if (y->v < 0) y->v += 5 * KG_DT;           /* thrown behind it stops and waits */
    kt_on_t o;
    float x, yy;
    if (y->to >= 0) {
        float d = kt_s_diff(g->k[y->to].on.s, y->s), w = g->k[y->to].on.lat - y->lat;
        float turn = d < 30 && d > -4 ? 7.5f : 2.0f;
        y->lat += kt_clamp(w, -turn * KG_DT, turn * KG_DT);
        if (d < -3) y->to = -1;
    }
    kt_track_at(y->s, y->lat, &o, &x, &yy);
    float hw = o.hw - 0.4f;
    if (y->lat > hw) y->lat = hw;
    if (y->lat < -hw) y->lat = -hw;
    float dx = x - y->x, dy = yy - y->y;
    y->roll += sqrtf(dx * dx + dy * dy) / YARN_R;
    y->x = x;
    y->y = yy;
    float bump = ktr_sin(y->t * 11);
    y->z = o.z + YARN_R + 0.22f * (bump < 0 ? -bump : bump);
    y->th_d += sqrtf(dx * dx + dy * dy);
    if (y->nth == 0 || y->th_d > 0.7f) {
        y->th_d = 0;
        memmove(&y->th[1], &y->th[0], sizeof y->th[0] * (KG_THREAD - 1));
        y->th[0][0] = x;
        y->th[0][1] = yy;
        y->th[0][2] = o.z + 0.12f;
        if (y->nth < KG_THREAD) y->nth++;
    }
    for (int i = 0; i < KG_KARTS; i++) {
        kg_kart_t *k = &g->k[i];
        if ((i == y->from && y->t < 0.8f) || k->ghost > 0) continue;
        float ex = k->x - x, ey = k->y - yy, ez = k->z + 0.3f - y->z;
        if (ex * ex + ey * ey > 1.25f * 1.25f || ez > 1.6f || ez < -1.6f) continue;
        k->tangle = 1.5f;
        k->spin = 6.2831853f * 2;
        k->boost = 0;
        k->vx *= 0.35f;
        k->vy *= 0.35f;
        k->ev |= KG_EV_HIT;
        for (int j = 0; j < 16; j++) {
            float a = rnd(g) * 6.283f;
            kg_bit_t *b = bit(g, k->x, k->y, k->z + 0.6f, k->vx + ktr_cos(a) * 3.4f, k->vy + ktr_sin(a) * 3.4f, 2 + rnd(g) * 4, 0.7f, 0.09f, j & 1 ? 0xFF5E9C : 0xFFB6D2, 30);
            b->fall = 1;
            b->grow = 0;
            b->soft = 0;
        }
        y->on = false;
        return;
    }
}

/* --------------------------------------------------------------------------
 * One against the other, and against what stands
 * -------------------------------------------------------------------------- */
static void bumps(kg_t *g)
{
    for (int i = 0; i < KG_KARTS; i++)
        for (int j = i + 1; j < KG_KARTS; j++) {
            kg_kart_t *a = &g->k[i], *b = &g->k[j];
            float dx = b->x - a->x, dy = b->y - a->y, d2 = dx * dx + dy * dy, r = 2 * RADIUS;
            float dz = a->z - b->z;
            if (d2 >= r * r || d2 < 1e-6f || dz > 1.2f || dz < -1.2f || a->ghost > 0 || b->ghost > 0) continue;
            float d = sqrtf(d2), o = (r - d) * 0.5f;
            dx /= d;
            dy /= d;
            a->x -= dx * o;
            a->y -= dy * o;
            b->x += dx * o;
            b->y += dy * o;
            float rel = (a->vx - b->vx) * dx + (a->vy - b->vy) * dy;
            if (rel > 0) {
                float k = rel * 0.62f;
                a->vx -= dx * k;
                a->vy -= dy * k;
                b->vx += dx * k;
                b->vy += dy * k;
            }
        }
    for (int i = 0; i < KG_KARTS; i++) {
        kg_kart_t *k = &g->k[i];
        float l = k->on.lat < 0 ? -k->on.lat : k->on.lat;
        if (l < k->on.hw + 1.2f) continue;         /* nothing solid stands on the road */
        for (int p = 0; p < kw_nprop; p++) {
            const kw_prop_t *q = &kw_prop[p];
            if (q->solid <= 0) continue;
            float dx = k->x - q->x, dy = k->y - q->y, r = q->solid + 0.6f, d2 = dx * dx + dy * dy;
            if (d2 >= r * r || d2 < 1e-6f || k->z > q->z + q->size) continue;
            float d = sqrtf(d2);
            dx /= d;
            dy /= d;
            k->x += dx * (r - d);
            k->y += dy * (r - d);
            float into = -(k->vx * dx + k->vy * dy);
            if (into > 0) {
                k->vx += dx * into * 1.4f;
                k->vy += dy * into * 1.4f;
                if (into > 4) k->squash = 0.1f;
            }
        }
    }
}

/* --------------------------------------------------------------------------
 * The race
 * -------------------------------------------------------------------------- */
void kg_start(kg_t *g, int players, bool auto_all)
{
    memset(g, 0, sizeof *g);
    g->seed = 77;
    g->players = players;
    g->laps = KG_LAPS;
    /* who drives comes last on the grid: there is somebody to pass */
    static const int GRID1[KG_KARTS] = { 3, 0, 1, 2 }, GRID2[KG_KARTS] = { 2, 3, 0, 1 };
    for (int i = 0; i < KG_KARTS; i++) {
        kg_kart_t *k = &g->k[i];
        int at = (players > 1 ? GRID2 : GRID1)[i];
        k->who = i;
        k->human = !auto_all && i < players;
        kt_on_t o;
        float s = KG_START - 5.0f - 4.2f * (float)at;
        kt_track_at(s, at & 1 ? -2.6f : 2.6f, &o, &k->x, &k->y);
        k->on = o;
        k->z = o.z;
        k->yaw = atan2f(o.ty, o.tx);
        k->nz = 1;
        k->dist = s - KG_START;
        k->best_s = s;
        static const float SKILL[KG_KARTS] = { 1.0f, 0.985f, 0.965f, 0.95f };
        k->skill = k->human ? 1.0f : SKILL[i];
        k->place = at + 1;
        for (int w = 0; w < 2; w++)
            for (int m = 0; m < KG_TRAIL; m++) k->mark[w][m].heat = -1;
    }
    g->cam[0].fresh = g->cam[1].fresh = true;
}

void kg_step(kg_t *g, const kg_input_t *in)
{
    g->t += KG_DT;
    kg_input_t none = { 0 };
    if (g->state == KG_COUNT && g->t >= 3.0f) {
        g->state = KG_RACE;
        g->t = 0;
    }
    if (g->state != KG_COUNT) g->clock += KG_DT;
    /* the board keeps near who plays: a little faster behind, slower ahead */
    float lead = -1e9f;
    for (int i = 0; i < g->players; i++)
        if (g->k[i].dist > lead) lead = g->k[i].dist;
    for (int i = 0; i < KG_KARTS; i++) {
        kg_kart_t *k = &g->k[i];
        kg_input_t a;
        k->ev = 0;
        if (k->human && !k->done) {
            a = in[i];
        } else {
            drive(g, k, &a);
            if (!k->human) {
                static const float SKILL[KG_KARTS] = { 1.0f, 0.985f, 0.965f, 0.95f };
                k->skill = SKILL[i] + kt_clamp((lead - k->dist) * 0.0011f, -0.06f, 0.07f);
            }
        }
        if (g->state == KG_COUNT) a = none;
        if (a.item && k->item > 0 && k->tangle <= 0) throw_yarn(g, i, a.back);
        int seg = k->on.seg;
        kart_step(g, k, &a);
        (void)seg;
        /* the strips that push */
        for (int p = 0; p < kt_npads; p++) {
            float d = kt_s_diff(k->on.s, kt_pads[p].s), l = k->on.lat - kt_pads[p].lat;
            if (d < kt_pads[p].len * 0.5f && d > -kt_pads[p].len * 0.5f && l < kt_pads[p].hw + 0.4f && l > -kt_pads[p].hw - 0.4f && !k->air) {
                if (k->boost < 0.8f) k->ev |= KG_EV_BOOST;
                k->boost = 1.0f;
            }
        }
        /* laps */
        int lap = k->dist < 0 ? 0 : (int)(k->dist / kt_trk.len) + 1;
        if (!k->done && lap > k->lap) {
            if (k->lap > 0) {
                float t = g->clock - k->t_lap;
                if (k->t_best == 0 || t < k->t_best) k->t_best = t;
                k->ev |= KG_EV_LAP;
            }
            k->t_lap = g->clock;
            k->lap = lap;
            if (lap > g->laps) {
                k->lap = g->laps;
                k->done = true;
                k->t_end = g->clock;
            }
        }
    }
    bumps(g);
    for (int i = 0; i < kt_ncapsules; i++) {
        if (g->cap_t[i] > 0) {
            g->cap_t[i] -= KG_DT;
            continue;
        }
        float p[3];
        bool near = false;
        for (int j = 0; j < KG_KARTS && !near; j++) {
            float d = kt_s_diff(kt_capsules[i].s, g->k[j].on.s);
            near = d < 4 && d > -4;
        }
        if (!near) continue;
        capsule_at(i, p);
        for (int j = 0; j < KG_KARTS; j++) {
            kg_kart_t *k = &g->k[j];
            float dx = k->x - p[0], dy = k->y - p[1], dz = k->z - p[2] + 0.5f;
            if (dx * dx + dy * dy > 1.35f * 1.35f || dz > 1.7f || dz < -1.7f) continue;
            g->cap_t[i] = 5;
            if (k->item < 1) {
                k->item = 1;
                k->item_t = 0;
            }
            k->ev |= KG_EV_PICK;
            for (int q = 0; q < 14; q++) {
                float a = rnd(g) * 6.283f;
                kg_bit_t *b = bit(g, p[0], p[1], p[2], k->vx * 0.6f + ktr_cos(a) * 3, k->vy * 0.6f + ktr_sin(a) * 3, 1 + rnd(g) * 3, 0.5f, 0.08f, q % 3 ? (q & 1 ? 0xFF8A2A : 0xFFFFFF) : 0x35D3EE, 30);
                b->fall = 1;
                b->grow = 0;
                b->soft = 0;
            }
            break;
        }
    }
    for (int i = 0; i < KG_YARNS; i++)
        if (g->yarn[i].on) yarn_step(g, &g->yarn[i]);
    bits_step(g);
    /* the places */
    for (int i = 0; i < KG_KARTS; i++) {
        int p = 1;
        for (int j = 0; j < KG_KARTS; j++) {
            const kg_kart_t *a = &g->k[j], *b = &g->k[i];
            if (j == i) continue;
            if (a->done && b->done ? a->t_end < b->t_end : a->done || (!b->done && a->dist > b->dist)) p++;
        }
        g->k[i].place = p;
    }
    bool all = true;
    for (int i = 0; i < g->players; i++)
        if (!g->k[i].done) all = false;
    if (g->state == KG_RACE && all) {
        g->state = KG_OVER;
        g->t = 0;
    }
    /* the eyes: behind and over, late to turn */
    for (int i = 0; i < g->players; i++) {
        const kg_kart_t *k = &g->k[i];
        float yaw = k->yaw + k->slip * 0.35f;
        if (g->cam[i].fresh) g->cam[i].yaw = yaw;
        g->cam[i].yaw = kt_ang(g->cam[i].yaw + kt_ang(yaw - g->cam[i].yaw) * (k->tangle > 0 ? 0.02f : 0.085f));
        float w = k->boost > 0 ? 1.0f : 0.0f;
        g->cam[i].wide += (w - g->cam[i].wide) * 0.06f;
        float back = 5.0f + 0.6f * g->cam[i].wide, a = g->cam[i].yaw;
        float x = k->x - ktr_cos(a) * back, y = k->y - ktr_sin(a) * back, z = k->z + 2.35f;
        float gr = kt_ground(x, y) + 0.9f;
        /* the ground behind is the road's when it is over it */
        if (z < gr && !(k->on.flags & TF_BRIDGE)) z = gr;
        if (z < 0.8f) z = 0.8f;
        kt_cam_t *c = &g->cam[i].c;
        c->z = g->cam[i].fresh ? z : c->z + (z - c->z) * 0.16f;
        c->x = x;
        c->y = y;
        c->yaw = a;
        g->cam[i].seg = k->on.seg;
        g->cam[i].fresh = false;
    }
}

/* --------------------------------------------------------------------------
 * Into the picture
 * -------------------------------------------------------------------------- */
static kt_item_t *put(kt_scene_t *s, const kt_mesh_t *m, const float o[3], const float X[3], const float Y[3], const float Z[3], float dim)
{
    if (!m->nt || s->nitem >= KT_ITEMS) return NULL;
    kt_item_t *it = &s->item[s->nitem++];
    it->w = NULL;
    it->m = m;
    memcpy(it->o, o, sizeof it->o);
    memcpy(it->ax, X, sizeof it->ax);
    memcpy(it->ay, Y, sizeof it->ay);
    memcpy(it->az, Z, sizeof it->az);
    it->dim = dim;
    return it;
}

/* a place in a frame of three axes */
static void in_frame(float r[3], const float o[3], const float X[3], const float Y[3], const float Z[3], float a, float b, float c)
{
    for (int i = 0; i < 3; i++) r[i] = o[i] + X[i] * a + Y[i] * b + Z[i] * c;
}

/* two axes turned one towards the other */
static void turn(float A[3], float B[3], float a)
{
    float c = ktr_cos(a), s = ktr_sin(a);
    for (int i = 0; i < 3; i++) {
        float p = A[i], q = B[i];
        A[i] = p * c + q * s;
        B[i] = q * c - p * s;
    }
}

/* near: up to how many metres it has all its detail */
static void put_kart(kg_t *g, const kg_kart_t *k, kt_scene_t *s, bool own, float near)
{
    const kt_view_t *v = &s->v;
    if (k->ghost > 0 && ((int)(k->ghost * 14) & 1)) return;
    if (!ktr_sees(v, k->x, k->y, 1.6f)) return;
    float dx = k->x - v->cx, dy = k->y - v->cy, d = sqrtf(dx * dx + dy * dy);
    if (d > 240) return;
    float yaw = k->yaw + k->slip + k->spin;
    float X[3] = { ktr_cos(yaw), ktr_sin(yaw), 0 }, Y[3], Z[3];
    /* standing on the ground as it leans */
    float l = 1.0f / sqrtf(k->nx * k->nx + k->ny * k->ny + k->nz * k->nz + 1e-6f);
    Z[0] = k->nx * l;
    Z[1] = k->ny * l;
    Z[2] = k->nz * l;
    l = X[0] * Z[0] + X[1] * Z[1];
    for (int i = 0; i < 3; i++) X[i] -= Z[i] * l;
    l = 1.0f / sqrtf(X[0] * X[0] + X[1] * X[1] + X[2] * X[2]);
    for (int i = 0; i < 3; i++) X[i] *= l;
    Y[0] = Z[1] * X[2] - Z[2] * X[1];
    Y[1] = Z[2] * X[0] - Z[0] * X[2];
    Y[2] = Z[0] * X[1] - Z[1] * X[0];
    float o[3] = { k->x, k->y, k->z };
    const kc_model_t *m = &kc_model[k->who];
    float dim = 1;
    if (k->on.flags & TF_TUNNEL) dim = 0.35f;
    /* the shadow, on the ground below it */
    under_t u;
    under(k, &u);
    float h = k->z - u.z;
    int al = (int)(13.0f - h * 1.6f);
    if (al > 2 && u.z > -0.1f && d < 90) {
        float p[8][3], w = 1.0f + h * 0.04f;
        static const float S[8][2] = { { 1.12f, 0.35f }, { 0.75f, 0.80f }, { -0.75f, 0.86f }, { -1.10f, 0.45f }, { -1.10f, -0.45f }, { -0.75f, -0.86f }, { 0.75f, -0.80f }, { 1.12f, -0.35f } };
        for (int i = 0; i < 8; i++) {
            float a = S[i][0] * w, b = S[i][1] * w;
            in_frame(p[i], o, X, Y, Z, a, b, 0);
            p[i][2] += u.z - k->z + 0.02f;
        }
        for (int i = 2; i < 8; i++) ktr_flat(s, p[0], p[i - 1], p[i], 0x0843, al, 1.012f);
    }
    /* the body leans and gives over the wheels */
    float BX[3], BY[3], BZ[3], bo[3], sq = k->squash;
    memcpy(BX, X, sizeof X);
    memcpy(BY, Y, sizeof Y);
    memcpy(BZ, Z, sizeof Z);
    turn(BX, BZ, k->pitch);
    turn(BY, BZ, -k->roll);
    float shake = k->air ? 0 : 0.010f * ktr_sin(k->wheel * 3.1f + (float)k->who) + (k->v < 2 ? 0.006f * ktr_sin(g->clock * 60 + g->t * 60) : 0);
    in_frame(bo, o, X, Y, Z, 0, 0, shake - sq * 0.30f);
    bool lod = (ktr_mode & KTR_LOD) != 0;
    if (lod && d > 0.06f * v->f) {
        put(s, &m->far, bo, BX, BY, BZ, dim);
        return;
    }
    const kc_parts_t *q = &m->part[lod && d > near ? 1 : 0];
    float SZ[3];
    for (int i = 0; i < 3; i++) SZ[i] = BZ[i] * (1 - sq * 0.7f);
    put(s, &q->body, bo, BX, BY, BZ, dim);
    float p[3];
    in_frame(p, bo, BX, BY, BZ, m->seat[0], m->seat[1], m->seat[2]);
    put(s, &q->driver, p, BX, BY, SZ, dim);
    /* the head looks where it goes, and nods late */
    in_frame(p, bo, BX, BY, SZ, m->neck[0], m->neck[1], m->neck[2]);
    float HX[3], HY[3], HZ[3];
    memcpy(HX, BX, sizeof HX);
    memcpy(HY, BY, sizeof HY);
    memcpy(HZ, BZ, sizeof HZ);
    turn(HX, HY, k->steer * 0.42f + (k->slide ? (float)k->slide * 0.22f : 0));
    turn(HY, HZ, k->steer * 0.10f);
    if (k->tangle > 0) turn(HY, HZ, 0.35f * ktr_sin(g->clock * 14));
    put(s, &q->head, p, HX, HY, HZ, dim);
    if (q->extra.nt) {
        in_frame(p, bo, BX, BY, BZ, m->tail[0], m->tail[1], m->tail[2]);
        memcpy(HX, BX, sizeof HX);
        memcpy(HY, BY, sizeof HY);
        turn(HX, HY, 0.28f * ktr_sin(g->clock * 5.0f + (float)k->who) - k->steer * 0.3f);
        put(s, &q->extra, p, HX, HY, BZ, dim);
    }
    for (int i = 0; i < 4; i++) {
        int r = i >> 1;
        float y = (i & 1) ? m->wy[r] : -m->wy[r];
        in_frame(p, o, X, Y, Z, m->wx[r], y, m->wr[r]);
        float WX[3], WY[3], WZ[3];
        memcpy(WX, X, sizeof WX);
        memcpy(WY, Y, sizeof WY);
        memcpy(WZ, Z, sizeof WZ);
        if (!r) turn(WX, WY, k->steer * 0.42f - k->slip * 0.6f);
        turn(WX, WZ, -k->wheel / m->wr[r]);
        put(s, &q->wheel[r], p, WX, WY, WZ, dim);
    }
    /* hot tyres shine */
    if (k->slide && kg_heat(k)) {
        static const uint32_t C[4] = { 0, 0xFFA040, 0xFF5A20, 0xBFF6FF };
        for (int i = 0; i < 2; i++) {
            in_frame(p, o, X, Y, Z, m->wx[1] - 0.25f, i ? m->wy[1] : -m->wy[1], 0.10f);
            ktr_disc(s, p, 0.36f + 0.05f * (float)kg_heat(k), ktr_565(C[kg_heat(k)]), 20, true, 1);
        }
    }
    /* tied up: turns of yarn round it */
    if (k->tangle > 0)
        for (int r = 0; r < 4; r++) {
            float a0 = g->clock * 5 + (float)r, q[3], w[3];
            for (int i = 0; i <= 10; i++) {
                float a = 6.2831853f * (float)i / 10;
                in_frame(w, bo, BX, BY, BZ, -0.15f + 0.62f * ktr_cos(a), 0.52f * ktr_sin(a), 0.42f + 0.18f * (float)r + 0.14f * ktr_sin(a + a0));
                if (i) ktr_line(s, q, w, 0.028f, r & 1 ? ktr_565(0xFF5E9C) : ktr_565(0xFF9CC4), 32);
                memcpy(q, w, sizeof q);
            }
        }
    if (k->item && !own) {
        /* the rivals carry it behind: one can see it coming */
        in_frame(p, bo, BX, BY, BZ, -1.15f, 0, 0.95f);
        for (int i = 0; i < 3; i++) {
            HX[i] = BX[i] * 0.42f;
            HY[i] = BY[i] * 0.42f;
            HZ[i] = BZ[i] * 0.42f;
        }
        put(s, &kc_yarn[lod ? 1 : 0], p, HX, HY, HZ, dim);
    }
}

static void put_marks(const kg_kart_t *k, kt_scene_t *s)
{
    static const uint32_t C[4] = { 0x3A3844, 0xE86A28, 0xFF4A18, 0xD8FAFF };
    int n = k->nmark < KG_TRAIL ? k->nmark : KG_TRAIL;
    for (int w = 0; w < 2; w++)
        for (int i = 1; i < n; i++) {
            const kg_mark_t *a = &k->mark[w][(k->nmark - i + KG_TRAIL * 2) % KG_TRAIL], *b = &k->mark[w][(k->nmark - i - 1 + KG_TRAIL * 2) % KG_TRAIL];
            if (a->heat < 0 || b->heat < 0) continue;
            float dx = a->x - b->x, dy = a->y - b->y, l2 = dx * dx + dy * dy;
            if (l2 > 9 || l2 < 1e-4f || !ktr_sees(&s->v, a->x, a->y, 1)) continue;
            float l = 0.13f / sqrtf(l2), nx = -dy * l, ny = dx * l;
            float q[4][3] = { { a->x + nx, a->y + ny, a->z }, { b->x + nx, b->y + ny, b->z }, { b->x - nx, b->y - ny, b->z }, { a->x - nx, a->y - ny, a->z } };
            int h = (int)a->heat, al = 22 - i * 22 / KG_TRAIL;
            ktr_flat(s, q[0], q[1], q[2], ktr_565(C[h > 3 ? 3 : h]), al, 1.012f);
            ktr_flat(s, q[0], q[2], q[3], ktr_565(C[h > 3 ? 3 : h]), al, 1.012f);
        }
}

/* the shadows of what stands near */
static void put_shadows(kt_scene_t *s)
{
    const kt_view_t *v = &s->v;
    for (int i = 0; i < kw_nprop; i++) {
        const kw_prop_t *p = &kw_prop[i];
        float dx = p->x - v->cx, dy = p->y - v->cy;
        if (dx * dx + dy * dy > 42 * 42 || p->kind == KP_BOAT || p->kind == KP_BUOY || !ktr_sees(v, p->x, p->y, p->size)) continue;
        bool palm = p->kind == KP_PALM || p->kind == KP_PALM2;
        /* the sun is to the north east: the crown's falls the other way */
        float r = p->size * (palm ? 0.40f : 0.8f), ox = palm ? -p->size * 0.36f : -0.2f * p->size, oy = palm ? -p->size * 0.33f : -0.2f * p->size;
        float lean = p->kind == KP_PALM2 ? 0.34f : palm ? 0.10f : 0;
        ox += lean * p->size * ktr_cos(p->yaw);
        oy += lean * p->size * ktr_sin(p->yaw);
        float q[9][3];
        for (int k = 0; k < 9; k++) {
            float a = (float)k * 0.6981317f + p->yaw, w = palm && (k & 1) ? r * 0.62f : r;
            q[k][0] = p->x + ox + ktr_cos(a) * w;
            q[k][1] = p->y + oy + ktr_sin(a) * w;
            q[k][2] = kt_ground(q[k][0], q[k][1]) + 0.08f;
            if (q[k][2] < 0.05f) q[k][2] = 0.05f;
        }
        for (int k = 2; k < 9; k++) ktr_flat(s, q[0], q[k - 1], q[k], 0x0843, 8, 1.02f);
    }
}

void kg_scene(kg_t *g, int view, kt_scene_t *s, int x0, int y0, int w, int h)
{
    kt_cam_t c = g->cam[view].c;
    bool half = h < w * 2 / 5;
    c.tanfov = (half ? 0.98f : 0.80f) + 0.10f * g->cam[view].wide;
    c.pitch = half ? -0.17f : -0.15f;
    if (half) {
        /* a low window: further back, so the whole kart is in it */
        c.x -= 1.3f * ktr_cos(c.yaw);
        c.y -= 1.3f * ktr_sin(c.yaw);
        c.tanfov += 0.10f;
    }
    ktr_view(&c, x0, y0, w, h, &s->v);
    s->nitem = s->nflat = s->ndisc = 0;
    /* the one of the view is the nearest, and then by their distance */
    int ord[KG_KARTS];
    float key[KG_KARTS];
    for (int i = 0; i < KG_KARTS; i++) {
        float dx = g->k[i].x - c.x, dy = g->k[i].y - c.y, d = dx * dx + dy * dy;
        int j = i;
        while (j > 0 && key[j - 1] > d) {
            key[j] = key[j - 1];
            ord[j] = ord[j - 1];
            j--;
        }
        key[j] = d;
        ord[j] = i;
    }
    put_shadows(s);
    for (int i = 0; i < KG_KARTS; i++) put_marks(&g->k[ord[i]], s);
    for (int i = 0; i < KG_KARTS; i++) put_kart(g, &g->k[ord[i]], s, ord[i] == view, half ? 0 : ord[i] == view ? 99.0f : 0.02f * s->v.f);    /* the split screen's own is small as well */
    /* the capsules turn and bob */
    float t = g->clock + g->t * (g->state == KG_COUNT ? 1.0f : 0.0f);
    for (int i = 0; i < kt_ncapsules; i++) {
        if (g->cap_t[i] > 0.4f) continue;
        float p[3];
        capsule_at(i, p);
        if (!ktr_sees(&s->v, p[0], p[1], 1)) continue;
        float dx = p[0] - c.x, dy = p[1] - c.y;
        if (dx * dx + dy * dy > 150 * 150) continue;
        float k = 1.15f * (g->cap_t[i] > 0 ? 1 - g->cap_t[i] / 0.4f : 1), a = t * 2.2f + (float)i, co = ktr_cos(a) * k, si = ktr_sin(a) * k;
        float gz = p[2] - 0.93f;
        float q[5][3];
        for (int j = 0; j < 5; j++) {
            q[j][0] = p[0] + 0.55f * ktr_cos((float)j * 1.2566f);
            q[j][1] = p[1] + 0.55f * ktr_sin((float)j * 1.2566f);
            q[j][2] = gz;
        }
        for (int j = 2; j < 5; j++) ktr_flat(s, q[0], q[j - 1], q[j], 0x0843, 9, 1.012f);
        p[2] += 0.12f * ktr_sin(t * 3 + (float)i * 1.7f);
        const float X[3] = { co, si, 0 }, Y[3] = { -si, co, 0 }, Z[3] = { 0, 0, k };
        put(s, &kc_capsule[(ktr_mode & KTR_LOD) && dx * dx + dy * dy > 100 ? 1 : 0], p, X, Y, Z, 1);
    }
    for (int i = 0; i < KG_YARNS; i++) {
        const kg_yarn_t *y = &g->yarn[i];
        if (!y->on || !ktr_sees(&s->v, y->x, y->y, 20)) continue;
        kt_on_t o;
        float a, b;
        kt_track_at(y->s, y->lat, &o, &a, &b);
        float k = YARN_R * 2;
        float X[3] = { o.tx * k, o.ty * k, 0 }, Y[3] = { -o.ty * k, o.tx * k, 0 }, Z[3] = { 0, 0, k }, p[3] = { y->x, y->y, y->z };
        turn(X, Z, -y->roll);
        put(s, &kc_yarn[ktr_mode & KTR_LOD ? 1 : 0], p, X, Y, Z, 1);
        float up[3] = { y->x, y->y, y->z };
        const float *q = up;
        for (int j = 0; j < y->nth; j++) {
            ktr_line(s, q, y->th[j], 0.035f, ktr_565(0xFF7FB2), 32 - j);
            q = y->th[j];
        }
    }
    /* the lamps of the tunnel */
    for (int i = 0; i < kt_trk.n; i += 5) {
        const kt_tp_t *p = &kt_trk.p[i];
        if (!(p->flags & TF_TUNNEL) || !ktr_sees(&s->v, p->x, p->y, 6)) continue;
        float q[3] = { p->x, p->y, p->z + 6.0f };
        ktr_disc(s, q, 0.9f, ktr_565(0xFFC060), 12, true, 1);
        ktr_disc(s, q, 0.24f, ktr_565(0xFFF4C8), 31, false, 1);
    }
    for (int i = 0; i < g->nbit; i++) {
        const kg_bit_t *b = &g->bit[i];
        if (b->r <= 0) continue;
        float f = 1 - b->t / b->life;
        ktr_disc(s, b->p, b->r, b->col, (int)((float)b->alpha * (b->soft ? f : 1)), b->soft, 0.6f);
    }
    ktr_scene_finish(s);
    /* the island: by the stretch's list if the eye is over the road */
    kt_on_t o;
    kt_track_find(c.x, c.y, g->cam[view].seg, 10, &o);
    float l = o.lat < 0 ? -o.lat : o.lat, up = c.z - o.z;
    kt_world_view(s, o.seg, l < o.hw + 1.5f && up > -0.5f && up < 6.2f);
}
