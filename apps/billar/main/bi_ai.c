/*
 * BILLAR - the board plays.
 *
 * Pool: every legal ball into every pocket is a candidate if the cue
 * ball's way to the ghost ball and the object ball's way to the pocket
 * are clear and the cut is not too thin; it is rated by the cut and the
 * distances, and given the speed that sends the object ball a little past
 * the pocket. The easy board takes the best rated as it is. The others
 * try the best few on a copy of the game with the same physics, each with
 * stun, follow and draw and two speeds, and keep the one whose result is
 * best: the game won, the turn kept with an easy next shot, or failing
 * that the hardest next shot left for the other player (a safety).
 * Ball in hand: the cue ball goes straight behind a ghost ball. With
 * nothing clear, it plays at a legal ball off a cushion (kick), tried.
 *
 * Carom: shots that hit each other ball first, across its width, with
 * three sides and three speeds, tried until each one's point is known;
 * the chosen one has the most points among its neighbours, so a small
 * error still scores.
 *
 * Then the level's hand: an error in the aim, the speed and the tip.
 */
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN) && !defined(BI_HOST)
#pragma GCC optimize("O2")
#endif
#include "bi_ai.h"

#include <stdlib.h>
#include <string.h>

enum { PH_PLAN, PH_EVAL, PH_CAROM, PH_DONE };

static const float AIM_ERR[4] = { 0.022f, 0.009f, 0.0038f, 0.0012f };
static const float SPEED_ERR[4] = { 0.12f, 0.07f, 0.04f, 0.02f };
static const float TIP_ERR[4] = { 0.10f, 0.06f, 0.03f, 0.01f };
static const int   TOPK[4] = { 0, 3, 5, 9 };
static const int   VARS[4] = { 1, 2, 4, 6 };
static const int   CAROM_A[4] = { 9, 13, 18, 24 };      /* angles per object ball */
/* carom is far less forgiving: a degree off is a miss three cushions later */
static const float CAROM_AIM_ERR[4] = { 0.016f, 0.008f, 0.0045f, 0.0022f };

static uint32_t rnd(bi_ai_t *ai)
{
    uint32_t x = ai->rnd ? ai->rnd : 0x1234567u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    ai->rnd = x;
    return x;
}

static float frand(bi_ai_t *ai)
{
    return (float)(rnd(ai) & 0xFFFFFF) / 16777216.0f;
}

/* about a normal deviate */
static float gauss(bi_ai_t *ai)
{
    return (frand(ai) + frand(ai) + frand(ai) + frand(ai) - 2.0f) * 1.732f;
}

/* nothing on table but 'skip_a' and 'skip_b' comes within 2R of the segment */
static bool clear(const bi_sim_t *s, float x0, float y0, float x1, float y1, int skip_a, int skip_b)
{
    const float R = s->t->R, D2 = 4.0f * R * R * 0.98f;
    float ex = x1 - x0, ey = y1 - y0, l2 = ex * ex + ey * ey;
    if (l2 < 1e-9f) return true;
    for (int i = 0; i < s->n; i++) {
        if (i == skip_a || i == skip_b) continue;
        const bi_ball_t *b = &s->b[i];
        if (b->st != BS_REST && b->st != BS_MOVE) continue;
        float k = ((b->x - x0) * ex + (b->y - y0) * ey) / l2;
        k = bi_clampf(k, 0, 1);
        float dx = x0 + ex * k - b->x, dy = y0 + ey * k - b->y;
        if (dx * dx + dy * dy < D2) return false;
    }
    return true;
}

/* the speed for an object ball to go 'd2' to the pocket and a little more,
 * after a cue ball that goes 'd1' and cuts it at cos 'c' */
static float pot_speed(const bi_table_t *t, float d1, float d2, float c)
{
    float vo = bi_roll_speed(t, d2 + 0.35f) + 0.25f;
    float vc = vo / (bi_maxf(c, 0.2f) * (1.0f + t->e_b) * 0.5f);
    vc = sqrtf(vc * vc + 2.0f * t->mu_r * BI_G * d1 * 1.6f) * 1.06f;
    return bi_clampf(vc, 0.7f, t->vmax * 0.85f);
}

/* the candidates of the player to move, from where the cue ball is; their
 * best rating (0..1) */
static float plan_pool(bi_ai_t *ai, const bi_game_t *g, bool keep)
{
    const bi_sim_t *s = &g->sim;
    const bi_table_t *t = &g->tab;
    const float R = t->R;
    const bi_ball_t *c = &s->b[0];
    float best = 0;
    for (int o = 1; o < s->n; o++) {
        if (!bi_ball_on(g, o) || !bi_game_legal_first(g, o)) continue;
        const bi_ball_t *b = &s->b[o];
        for (int k = 0; k < t->npk; k++) {
            const bi_pocket_t *p = &t->pk[k];
            float ux = p->ax - b->x, uy = p->ay - b->y, d2 = sqrtf(ux * ux + uy * uy);
            if (d2 < 1e-4f) continue;
            ux /= d2;
            uy /= d2;
            /* a side pocket takes balls coming at it, not along the rail */
            float into = ux * p->dx + uy * p->dy;
            if (into < (p->side ? 0.45f : 0.30f)) continue;
            float gx = b->x - ux * 2 * R, gy = b->y - uy * 2 * R;
            float vx = gx - c->x, vy = gy - c->y, d1 = sqrtf(vx * vx + vy * vy);
            if (d1 < 1e-4f) continue;
            float dx = vx / d1, dy = vy / d1;
            float cut = dx * ux + dy * uy;
            if (cut < 0.22f) continue;
            if (!clear(s, b->x, b->y, p->ax, p->ay, o, 0)) continue;
            if (!clear(s, c->x, c->y, gx, gy, o, 0)) continue;
            float ease = cut * cut * cut / (1.0f + d1 * 0.5f + d2 * 1.1f);
            if (p->side) ease *= 0.8f + 0.2f * into;
            if (ease > best) best = ease;
            if (!keep || ai->n >= BI_AI_MAXC) continue;
            bi_aicand_t *q = &ai->c[ai->n++];
            q->aim = atan2f(dy, dx);
            q->speed = pot_speed(t, d1, d2, cut);
            q->a = 0;
            q->b = -0.1f;
            q->score = ease;
            q->obj = o;
            q->pocket = k;
        }
    }
    return best;
}

static int cmp_cand(const void *a, const void *b)
{
    float x = ((const bi_aicand_t *)a)->score, y = ((const bi_aicand_t *)b)->score;
    return x < y ? 1 : x > y ? -1 : 0;
}

/* ball in hand: straight behind the ghost ball of the best pot */
static bool choose_place(bi_ai_t *ai, const bi_game_t *g)
{
    const bi_sim_t *s = &g->sim;
    const bi_table_t *t = &g->tab;
    const float R = t->R;
    float best = -1;
    for (int o = 1; o < s->n; o++) {
        if (!bi_ball_on(g, o) || !bi_game_legal_first(g, o)) continue;
        const bi_ball_t *b = &s->b[o];
        for (int k = 0; k < t->npk; k++) {
            const bi_pocket_t *p = &t->pk[k];
            float ux = p->ax - b->x, uy = p->ay - b->y, d2 = sqrtf(ux * ux + uy * uy);
            ux /= d2;
            uy /= d2;
            if (ux * p->dx + uy * p->dy < (p->side ? 0.5f : 0.3f)) continue;
            if (!clear(s, b->x, b->y, p->ax, p->ay, o, 0)) continue;
            float gx = b->x - ux * 2 * R, gy = b->y - uy * 2 * R;
            static const float BACK[3] = { 0.28f, 0.42f, 0.60f };
            static const float CUT[5] = { 0, 0.15f, -0.15f, 0.35f, -0.35f };
            for (int j = 0; j < 5; j++) {
                float cs = cosf(CUT[j]), sn = sinf(CUT[j]);
                float dx = ux * cs - uy * sn, dy = ux * sn + uy * cs;
                for (int m = 0; m < 3; m++) {
                    float x = gx - dx * BACK[m], y = gy - dy * BACK[m];
                    if (!bi_game_can_place(g, x, y)) continue;
                    if (!clear(s, x, y, gx, gy, o, 0)) continue;
                    float e = cs * cs / (1.0f + BACK[m] * 0.5f + d2 * 1.1f) * (1.0f + 0.15f * (float)j * 0.0f);
                    /* a slight angle leaves a better next shot: worth a little */
                    if (j > 0) e *= 0.97f;
                    if (e > best) {
                        best = e;
                        ai->px = x;
                        ai->py = y;
                    }
                }
            }
        }
    }
    if (best < 0) {
        /* somewhere free, at least */
        for (int k = 0; k < 200; k++) {
            float x = (frand(ai) - 0.5f) * (t->W - 4 * R), y = (frand(ai) - 0.5f) * (t->L - 4 * R);
            if (g->kitchen) y = -t->L / 2 + 2 * R + frand(ai) * (t->L / 4 - 3 * R);
            if (bi_game_can_place(g, x, y)) {
                ai->px = x;
                ai->py = y;
                return true;
            }
        }
        return false;
    }
    return true;
}

static void safeties(bi_ai_t *ai, const bi_game_t *g)
{
    const bi_sim_t *s = &g->sim;
    const bi_ball_t *c = &s->b[0];
    for (int o = 1; o < s->n && ai->n < BI_AI_MAXC; o++) {
        if (!bi_ball_on(g, o) || !bi_game_legal_first(g, o)) continue;
        const bi_ball_t *b = &s->b[o];
        if (!clear(s, c->x, c->y, b->x, b->y, o, 0)) continue;
        float dx = b->x - c->x, dy = b->y - c->y, d = sqrtf(dx * dx + dy * dy);
        for (int v = 0; v < 2 && ai->n < BI_AI_MAXC; v++) {
            bi_aicand_t *q = &ai->c[ai->n++];
            q->aim = atan2f(dy, dx) + (v ? 0.02f : -0.02f);
            q->speed = bi_clampf(bi_roll_speed(&g->tab, d + 0.9f), 0.8f, 3.0f);
            q->a = 0;
            q->b = 0;
            q->score = 0.01f;
            q->obj = o;
            q->pocket = -1;
        }
    }
    /* kicks: round the compass */
    for (int k = 0; ai->n < BI_AI_MAXC && k < 36; k++) {
        bi_aicand_t *q = &ai->c[ai->n++];
        q->aim = (float)k * (2 * BI_PI / 36.0f);
        q->speed = 2.6f;
        q->a = q->b = 0;
        q->score = 0.001f;
        q->obj = -1;
        q->pocket = -1;
    }
}

static void carom_plan(bi_ai_t *ai, const bi_game_t *g)
{
    const bi_sim_t *s = &g->sim;
    const float R = g->tab.R;
    int cue = bi_game_cue(g);
    const bi_ball_t *c = &s->b[cue];
    int lv = g->level < 0 ? 0 : g->level > 3 ? 3 : g->level;
    ai->na = CAROM_A[lv];
    ai->ns = lv < 2 ? 2 : 3;
    ai->nv = lv < 2 ? 2 : 3;
    ai->n = 0;
    /* angles across each other ball's width */
    for (int o = 0; o < 3; o++) {
        if (o == cue) continue;
        const bi_ball_t *b = &s->b[o];
        float dx = b->x - c->x, dy = b->y - c->y, d = sqrtf(dx * dx + dy * dy);
        float mid = atan2f(dy, dx);
        float half = asinf(bi_minf(0.999f, 2 * R / d)) * 0.97f;
        for (int k = 0; k < ai->na && ai->n < BI_AI_MAXC; k++) {
            bi_aicand_t *q = &ai->c[ai->n++];
            q->aim = mid - half + 2 * half * ((float)k + 0.5f) / (float)ai->na;
            q->obj = o;
            q->score = 0;
        }
    }
    memset(ai->hit, 0, sizeof ai->hit);
    ai->next = 0;
}

static const float CAROM_SPIN3[3] = { -0.38f, 0.0f, 0.38f };
static const float CAROM_SPIN2[2] = { -0.35f, 0.35f };
static const float CAROM_SPEED3[3] = { 2.4f, 3.4f, 4.6f };
static const float CAROM_SPEED2[2] = { 2.8f, 4.2f };

static float carom_spin(const bi_ai_t *ai, int i) { return ai->ns == 3 ? CAROM_SPIN3[i] : CAROM_SPIN2[i]; }
static float carom_speed(const bi_ai_t *ai, int i) { return ai->nv == 3 ? CAROM_SPEED3[i] : CAROM_SPEED2[i]; }

static bool carom_try(bi_ai_t *ai, const bi_game_t *g, int idx)
{
    int ci = idx / (ai->ns * ai->nv), r = idx % (ai->ns * ai->nv);
    int si = r / ai->nv, vi = r % ai->nv;
    bi_game_t *w = ai->work;
    memcpy(w, g, sizeof *w);
    w->sim.t = &w->tab;
    w->sim.quiet = true;
    w->sim.dt = 3 * BI_DT;
    w->aim = ai->c[ci].aim;
    w->spin_a = carom_spin(ai, si);
    w->spin_b = 0.2f;
    bi_game_shoot(w, carom_speed(ai, vi));
    int cue = w->sim.cue;
    int guard = 0;
    const bi_ball_t *cb = &w->sim.b[cue];
    while (guard++ < 4000) {
        bi_sim_step(&w->sim);
        const bi_shot_t *h = &w->sim.shot;
        if (h->second_hit >= 0 || cb->st == BS_REST) break;
        /* these shots aim at a ball: one not touched by now never will be */
        if (h->first_hit < 0 && w->sim.time > 1.0f) break;
        /* a slow cue ball far from the other ball will not get there with its cushions */
        if (w->sim.time > 1.5f) {
            float v2 = cb->vx * cb->vx + cb->vy * cb->vy;
            if (v2 < 0.04f) break;
        }
    }
    ai->sims++;
    const bi_shot_t *h = &w->sim.shot;
    return h->first_hit >= 0 && h->second_hit >= 0 && h->cush_before_second >= 3;
}

static float pool_score(bi_ai_t *ai, const bi_game_t *g, int me)
{
    bi_game_t *w = ai->work;
    if (w->winner == me) return 10000;
    if (w->winner >= 0) return -10000;
    if (w->foul) return -600;
    if (w->cur == me) {
        int n = ai->n;
        float q = plan_pool(ai, w, false);
        ai->n = n;
        return 1000 + 600 * q + (w->in_hand ? 0 : 0);
    }
    int n = ai->n;
    float q = plan_pool(ai, w, false);
    ai->n = n;
    (void)g;
    return -100 - 400 * q;
}

static void pool_try(bi_ai_t *ai, const bi_game_t *g, int idx)
{
    static const float VB[6] = { -0.1f, 0.32f, -0.42f, -0.1f, 0.32f, -0.42f };
    static const float VS[6] = { 1.0f, 1.0f, 1.0f, 1.3f, 1.3f, 1.3f };
    int lv = g->level < 0 ? 0 : g->level > 3 ? 3 : g->level;
    int nv = ai->safety ? 1 : VARS[lv];
    int ci = idx / nv, vi = idx % nv;
    /* the variants: level 1 stun and follow, 2 adds draw and a harder stun */
    static const int ORDER[6] = { 0, 1, 2, 3, 4, 5 };
    int v = ORDER[vi];
    bi_aicand_t *q = &ai->c[ci];
    bi_game_t *w = ai->work;
    memcpy(w, g, sizeof *w);
    w->sim.t = &w->tab;
    w->sim.quiet = true;
    w->sim.dt = 2 * BI_DT;
    if (ai->place) bi_game_place(w, ai->px, ai->py);
    w->aim = q->aim;
    w->spin_a = q->a;
    w->spin_b = VB[v];
    float sp = bi_clampf(q->speed * VS[v], 0.5f, g->tab.vmax);
    bi_game_shoot(w, sp);
    bi_sim_run(&w->sim, 14);
    bi_game_shot_end(w);
    ai->sims++;
    float sc = pool_score(ai, g, g->cur) + q->score * 50;
    if (sc > ai->best_score) {
        ai->best_score = sc;
        ai->aim = q->aim;
        ai->speed = sp;
        ai->a = q->a;
        ai->b = VB[v];
        ai->best = ci;
    }
}

void bi_ai_begin(bi_ai_t *ai, const bi_game_t *g, bi_game_t *work, uint32_t seed)
{
    memset(ai, 0, sizeof *ai);
    ai->work = work;
    ai->rnd = seed | 1u;
    ai->phase = PH_PLAN;
    ai->best = -1;
    ai->best_score = -1e9f;
    (void)g;
}

static void finish(bi_ai_t *ai, const bi_game_t *g)
{
    int lv = g->level < 0 ? 0 : g->level > 3 ? 3 : g->level;
    ai->aim += gauss(ai) * (g->mode == GM_CAROM ? CAROM_AIM_ERR[lv] : AIM_ERR[lv]);
    ai->speed *= 1.0f + gauss(ai) * SPEED_ERR[lv] * 0.5f;
    ai->speed = bi_clampf(ai->speed, 0.3f, g->tab.vmax);
    ai->a = bi_clampf(ai->a + gauss(ai) * TIP_ERR[lv] * 0.5f, -0.45f, 0.45f);
    ai->b = bi_clampf(ai->b + gauss(ai) * TIP_ERR[lv] * 0.5f, -0.45f, 0.45f);
    ai->phase = PH_DONE;
    ai->ready = true;
}

bool bi_ai_step(bi_ai_t *ai, const bi_game_t *g, int sims)
{
    if (ai->ready) return true;
    int lv = g->level < 0 ? 0 : g->level > 3 ? 3 : g->level;
    if (ai->phase == PH_PLAN) {
        if (g->mode == GM_CAROM) {
            carom_plan(ai, g);
            ai->phase = PH_CAROM;
            return false;
        }
        const bi_table_t *t = &g->tab;
        if (g->breakshot) {
            /* the break: from the kitchen, hard at the head ball */
            ai->place = g->in_hand;
            ai->px = (frand(ai) - 0.5f) * 0.35f;
            ai->py = -t->L / 4 - 0.05f;
            int head = -1;
            float bd = 1e9f;
            for (int i = 1; i < g->sim.n; i++) {
                if (!bi_ball_on(g, i)) continue;
                float d = g->sim.b[i].y;
                if (d < bd) {
                    bd = d;
                    head = i;
                }
            }
            float cx = ai->place ? ai->px : g->sim.b[0].x, cy = ai->place ? ai->py : g->sim.b[0].y;
            ai->aim = head >= 0 ? atan2f(g->sim.b[head].y - cy, g->sim.b[head].x - cx) : BI_PI / 2;
            ai->speed = t->vmax * (0.82f + 0.05f * (float)lv);
            ai->a = 0;
            ai->b = -0.08f;
            finish(ai, g);
            return true;
        }
        if (g->in_hand) ai->place = choose_place(ai, g);
        /* plan from where the cue ball will be */
        bi_game_t *w = ai->work;
        memcpy(w, g, sizeof *w);
        w->sim.t = &w->tab;
        if (ai->place) bi_game_place(w, ai->px, ai->py);
        ai->n = 0;
        plan_pool(ai, w, true);
        qsort(ai->c, (size_t)ai->n, sizeof ai->c[0], cmp_cand);
        if (ai->n == 0) {
            safeties(ai, w);
            ai->safety = true;
            if (lv == 0) {
                /* no trying: the nearest legal ball, straight */
                ai->aim = ai->c[0].aim;
                ai->speed = ai->c[0].speed;
                ai->a = ai->b = 0;
                finish(ai, g);
                return true;
            }
            ai->next = 0;
            ai->phase = PH_EVAL;
            return false;
        }
        if (lv == 0) {
            ai->aim = ai->c[0].aim;
            ai->speed = ai->c[0].speed;
            ai->a = 0;
            ai->b = -0.1f;
            finish(ai, g);
            return true;
        }
        if (ai->n > TOPK[lv]) ai->n = TOPK[lv];
        ai->next = 0;
        ai->phase = PH_EVAL;
        return false;
    }
    if (ai->phase == PH_EVAL) {
        /* safeties and kicks: one variant each */
        int nv = ai->safety ? 1 : VARS[lv];
        int total = ai->n * nv;
        for (int k = 0; k < sims && ai->next < total; k++) pool_try(ai, g, ai->next++);
        if (ai->next >= total) {
            if (ai->best < 0) {
                ai->aim = ai->c[0].aim;
                ai->speed = ai->c[0].speed;
                ai->a = ai->b = 0;
            }
            finish(ai, g);
            return true;
        }
        return false;
    }
    if (ai->phase == PH_CAROM) {
        int per = ai->ns * ai->nv, total = ai->n * per;
        for (int k = 0; k < sims && ai->next < total; k++) {
            int idx = ai->next++;
            if (idx < (int)sizeof ai->hit && carom_try(ai, g, idx)) ai->hit[idx] = 1;
        }
        if (ai->next < total) return false;
        /* the most robust point: hits among the neighbours in angle */
        int best = -1, bscore = -1;
        for (int idx = 0; idx < total && idx < (int)sizeof ai->hit; idx++) {
            if (!ai->hit[idx]) continue;
            int ci = idx / per, r = idx % per;
            int sc = 0;
            for (int d = -2; d <= 2; d++) {
                int cj = ci + d;
                if (d == 0 || cj < 0 || cj >= ai->n || ai->c[cj].obj != ai->c[ci].obj) continue;
                int j = cj * per + r;
                if (j < (int)sizeof ai->hit && ai->hit[j]) sc += 3 - (d < 0 ? -d : d);
            }
            /* softer is surer */
            sc = sc * 4 + (2 - r % ai->nv);
            if (sc > bscore) {
                bscore = sc;
                best = idx;
            }
        }
        if (best >= 0) {
            int ci = best / per, r = best % per;
            ai->aim = ai->c[ci].aim;
            ai->a = carom_spin(ai, r / ai->nv);
            ai->b = 0.2f;
            ai->speed = carom_speed(ai, r % ai->nv);
        } else {
            /* nothing found: a full ball on the nearer one */
            int cue = bi_game_cue(g);
            int o = cue == 2 ? 0 : 2;
            const bi_ball_t *c = &g->sim.b[cue], *b = &g->sim.b[o];
            ai->aim = atan2f(b->y - c->y, b->x - c->x) + 0.15f;
            ai->a = 0.3f;
            ai->b = 0.2f;
            ai->speed = 3.4f;
        }
        finish(ai, g);
        return true;
    }
    return ai->ready;
}
