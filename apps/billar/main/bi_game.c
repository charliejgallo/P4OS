/*
 * BILLAR - the rules of each mode, the racks and the drills.
 *
 * Bola 8: the table is open after the break; the first ball pocketed
 * legally after it gives the shooter its group (lisas 1-7, rayadas 9-15).
 * A foul is the cue ball in a pocket, no ball touched, touching first a
 * ball that is not one's own (with the table open, the 8 first), or no
 * ball reaching a cushion after the contact with none pocketed. A foul
 * gives the other player the ball in hand anywhere. The 8 is the last:
 * pocketed legally once one's group is cleared it wins; pocketed before,
 * or with a foul, it loses. On the break it goes back to its spot.
 *
 * Bola 9: the lowest ball first, always; whatever falls on a legal shot
 * counts, and the 9 legally pocketed wins (also on the break or in a
 * combination). On a foul the 9 goes back to its spot; three fouls in a
 * row lose.
 *
 * Tres bandas: each player has their own cue ball (white and yellow) and
 * the red; a point is the cue ball touching both other balls, with three
 * cushions or more before it touches the second. A point plays again.
 * First to the race wins.
 */
#include "bi_game.h"

#include <string.h>

#ifdef BI_HOST
#define N_(s) (s)
#else
#include "aos_i18n.h"
#endif

/* ---- the drills --------------------------------------------------------------------------------------- */

const bi_drill_t bi_drills[BI_DRILLS] = {
    { BI_POOL, N_("Recta a la esquina"), N_("Tiro recto: la 1 a la tronera de la esquina."), DC_POT, 1, 3 },
    { BI_POOL, N_("Corte a 30 grados"), N_("Pegale de costado a la 1 para que vaya a la esquina."), DC_POT, 1, 3 },
    { BI_POOL, N_("Corte fino"), N_("Un corte de 60 grados: apenas rozá la 1."), DC_POT, 1, 3 },
    { BI_POOL, N_("Golpe seco"), N_("Metela y que la blanca quede donde estaba la 1."), DC_STOP, 1, 3 },
    { BI_POOL, N_("Retroceso"), N_("Pegale abajo a la blanca: que vuelva después del golpe."), DC_DRAW, 1, 3 },
    { BI_POOL, N_("Corrido"), N_("Pegale arriba a la blanca: que siga detrás de la 1."), DC_FOLLOW, 1, 3 },
    { BI_POOL, N_("Por la banda"), N_("La 1 a la tronera del medio de enfrente, de rebote."), DC_POT, 1, 4 },
    { BI_POOL, N_("Combinación"), N_("La blanca a la 1, la 1 a la 2, la 2 a la esquina."), DC_POT, 2, 3 },
    { BI_POOL, N_("Bola tapada"), N_("La 2 tapa el camino: tocá la 1 primero, por la banda."), DC_HIT, 1, -1 },
    { BI_CAROM, N_("Tres bandas: el paraguas"), N_("La blanca a la roja, tres bandas y a la amarilla."), DC_POINT, -1, -1 },
    { BI_CAROM, N_("Tres bandas: la vuelta"), N_("Pegale fino a la roja y dale la vuelta a la mesa con efecto."), DC_POINT, -1, -1 },
};

/* ---- helpers ------------------------------------------------------------------------------------------- */

static uint32_t rnd(bi_game_t *g)
{
    uint32_t x = g->rnd ? g->rnd : 0x9E3779B9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g->rnd = x;
    return x;
}

bool bi_ball_on(const bi_game_t *g, int i)
{
    uint8_t st = g->sim.b[i].st;
    return st == BS_REST || st == BS_MOVE;
}

static void put(bi_game_t *g, int i, float x, float y)
{
    bi_ball_t *b = &g->sim.b[i];
    b->x = x;
    b->y = y;
    b->vx = b->vy = b->wx = b->wy = b->wz = 0;
    b->z = 0;
    b->st = BS_REST;
    b->pocket = -1;
}

static void say(bi_game_t *g, const char *msg, int ball)
{
    g->msg = msg;
    g->msg_ball = ball;
    g->msg_gen++;
}

int bi_game_cue(const bi_game_t *g)
{
    return g->mode == GM_CAROM ? g->cur : 0;
}

int bi_game_left(const bi_game_t *g, int group)
{
    int n = 0;
    for (int i = 1; i < g->sim.n; i++) {
        if (!bi_ball_on(g, i)) continue;
        if (group == GR_SOLIDS && i >= 1 && i <= 7) n++;
        if (group == GR_STRIPES && i >= 9 && i <= 15) n++;
    }
    return n;
}

int bi_game_lowest(const bi_game_t *g)
{
    for (int i = 1; i < g->sim.n; i++) {
        if (bi_ball_on(g, i)) return i;
    }
    return -1;
}

bool bi_game_on_eight(const bi_game_t *g, int p)
{
    return g->mode == GM_8BALL && g->group[p] != GR_OPEN && bi_game_left(g, g->group[p]) == 0;
}

static int group_of(int ball)
{
    if (ball >= 1 && ball <= 7) return GR_SOLIDS;
    if (ball >= 9 && ball <= 15) return GR_STRIPES;
    return GR_OPEN;
}

bool bi_game_legal_first(const bi_game_t *g, int ball)
{
    switch (g->mode) {
    case GM_8BALL:
        if (g->breakshot) return ball > 0;
        if (g->group[g->cur] == GR_OPEN) return ball > 0 && ball != 8;
        if (bi_game_on_eight(g, g->cur)) return ball == 8;
        return group_of(ball) == g->group[g->cur];
    case GM_9BALL:
        return ball == bi_game_lowest(g);
    case GM_CAROM:
        return ball != g->cur;
    default:
        return ball > 0;
    }
}

/* a free spot on the long axis from (0, y) towards the foot, then the head */
static void spot(bi_game_t *g, int i, float y)
{
    const float R = g->tab.R;
    for (int k = 0; k < 60; k++) {
        float yy = y + (float)k * 2.05f * R;
        if (yy < g->tab.L / 2 - R && bi_sim_free(&g->sim, 0, yy, i)) {
            put(g, i, 0, yy);
            return;
        }
    }
    for (int k = 1; k < 60; k++) {
        float yy = y - (float)k * 2.05f * R;
        if (bi_sim_free(&g->sim, 0, yy, i)) {
            put(g, i, 0, yy);
            return;
        }
    }
}

/* ---- racks ------------------------------------------------------------------------------------------- */

static void rack_pool(bi_game_t *g, const int *order, const int *rows, int nrows)
{
    const float R = g->tab.R, D = 2.0f * R + 0.0003f;
    int k = 0;
    int w = 0;
    for (int r = 0; r < nrows; r++) w = rows[r] > w ? rows[r] : w;
    for (int r = 0; r < nrows; r++) {
        for (int j = 0; j < rows[r]; j++) {
            int ball = order[k++];
            float x = ((float)j - (float)(rows[r] - 1) * 0.5f) * D;
            float y = g->tab.L / 4 + (float)r * D * 0.8660254f;
            put(g, ball, x, y);
            /* a little life: never two racks quite alike */
            g->sim.b[ball].q = q_norm(q_axis(0.6f, 0.8f, 0.0f, (float)(rnd(g) % 6283) / 1000.0f));
        }
    }
}

static void shuffle(bi_game_t *g, int *v, int n)
{
    for (int i = n - 1; i > 0; i--) {
        int j = (int)(rnd(g) % (uint32_t)(i + 1));
        int t = v[i];
        v[i] = v[j];
        v[j] = t;
    }
}

static void rack_8(bi_game_t *g)
{
    int order[15];
    int rest[12], nr = 0;
    /* the back corners: one solid, one stripe; the 8 in the middle */
    int solid = 1 + (int)(rnd(g) % 7), stripe = 9 + (int)(rnd(g) % 7);
    for (int b = 1; b <= 15; b++) {
        if (b != 8 && b != solid && b != stripe) rest[nr++] = b;
    }
    shuffle(g, rest, nr);
    int k = 0;
    for (int i = 0; i < 15; i++) {
        if (i == 4) order[i] = 8;
        else if (i == 10) order[i] = (rnd(g) & 1) ? solid : stripe;
        else if (i == 14) order[i] = order[10] == solid ? stripe : solid;
        else order[i] = rest[k++];
    }
    static const int ROWS[5] = { 1, 2, 3, 4, 5 };
    rack_pool(g, order, ROWS, 5);
}

static void rack_9(bi_game_t *g)
{
    int rest[7] = { 2, 3, 4, 5, 6, 7, 8 };
    shuffle(g, rest, 7);
    int order[9];
    int k = 0;
    for (int i = 0; i < 9; i++) {
        if (i == 0) order[i] = 1;
        else if (i == 4) order[i] = 9;
        else order[i] = rest[k++];
    }
    static const int ROWS[5] = { 1, 2, 3, 2, 1 };
    rack_pool(g, order, ROWS, 5);
}

static void cue_home(bi_game_t *g)
{
    float y = -g->tab.L / 4 - 0.06f;
    float x = 0;
    for (int k = 0; k < 40 && !bi_sim_free(&g->sim, x, y, 0); k++) x = (k & 1 ? -1.0f : 1.0f) * (float)(k / 2 + 1) * 0.07f;
    put(g, 0, x, y);
}

void bi_game_new(bi_game_t *g, int mode, int race, uint32_t seed)
{
    int ai0 = g->ai[0], ai1 = g->ai[1], level = g->level, np = g->nplayers;
    memset(g, 0, sizeof *g);
    g->ai[0] = ai0;
    g->ai[1] = ai1;
    g->level = level;
    g->nplayers = np ? np : 2;
    g->rnd = seed | 1u;
    g->mode = mode;
    g->winner = -1;
    g->drill_ok = -1;
    g->race = race > 0 ? race : 15;
    g->elev = 0.07f;
    if (mode == GM_CAROM) bi_table_carom(&g->tab);
    else bi_table_pool(&g->tab);
    int n = mode == GM_CAROM ? 3 : mode == GM_9BALL ? 10 : 16;
    bi_sim_init(&g->sim, &g->tab, n);
    g->aim = BI_PI / 2;
    if (mode == GM_8BALL || mode == GM_FREE) {
        rack_8(g);
        cue_home(g);
        g->in_hand = g->kitchen = true;
        g->breakshot = mode == GM_8BALL;
    } else if (mode == GM_9BALL) {
        rack_9(g);
        cue_home(g);
        g->in_hand = g->kitchen = true;
        g->breakshot = true;
    } else if (mode == GM_CAROM) {
        put(g, 2, 0, g->tab.L / 4);
        put(g, 1, 0, -g->tab.L / 4);
        put(g, 0, 0.1825f, -g->tab.L / 4);
        g->aim = atan2f(g->tab.L / 2, -0.1825f);
    }
    g->state = GS_AIM;
    g->turn_gen = 1;
}

/* ---- drills -------------------------------------------------------------------------------------------- */

static void aim_at(bi_game_t *g, float tx, float ty)
{
    const bi_ball_t *c = &g->sim.b[bi_game_cue(g)];
    g->aim = atan2f(ty - c->y, tx - c->x);
}

/* the cue ball 'back' metres behind the ghost ball for 'obj' into pocket
 * aim (px, py), coming in at 'cut' radians off the line */
static void line_up(bi_game_t *g, int obj, float px, float py, float cut, float back)
{
    const float R = g->tab.R;
    bi_ball_t *o = &g->sim.b[obj];
    float ux = px - o->x, uy = py - o->y, l = sqrtf(ux * ux + uy * uy);
    ux /= l;
    uy /= l;
    float gx = o->x - ux * 2 * R, gy = o->y - uy * 2 * R;
    float c = cosf(cut), s = sinf(cut);
    float dx = ux * c - uy * s, dy = ux * s + uy * c;
    put(g, 0, gx - dx * back, gy - dy * back);
    aim_at(g, gx, gy);
}

void bi_game_drill(bi_game_t *g, int d)
{
    if (d < 0 || d >= BI_DRILLS) d = 0;
    const bi_drill_t *dr = &bi_drills[d];
    int made = g->drill == d ? g->drill_made : 0, tries = g->drill == d ? g->drill_tries : 0;
    bi_game_new(g, dr->kind == BI_CAROM ? GM_CAROM : GM_FREE, 1, g->rnd ? g->rnd : 77);
    g->mode = GM_DRILL;
    g->drill = d;
    g->drill_made = made;
    g->drill_tries = tries;
    g->nplayers = 1;
    g->ai[0] = g->ai[1] = false;
    g->in_hand = g->kitchen = g->breakshot = false;
    bi_sim_t *s = &g->sim;
    const float R = g->tab.R, hw = g->tab.W / 2, hl = g->tab.L / 2;
    if (dr->kind == BI_POOL) {
        for (int i = 1; i < s->n; i++) s->b[i].st = BS_OFF;
        const bi_pocket_t *p = &g->tab.pk[3];
        s->b[1].st = BS_REST;
        switch (d) {
        case 0:
            put(g, 1, 0.22f, 0.62f);
            line_up(g, 1, p->ax, p->ay, 0, 0.75f);
            break;
        case 1:
            put(g, 1, 0.30f, 0.70f);
            line_up(g, 1, p->ax, p->ay, 0.5236f, 0.65f);
            break;
        case 2:
            put(g, 1, 0.42f, 0.86f);
            line_up(g, 1, p->ax, p->ay, -1.047f, 0.55f);
            break;
        case 3:
        case 4:
        case 5:
            put(g, 1, 0.16f, 0.52f);
            line_up(g, 1, p->ax, p->ay, 0, 0.60f);
            break;
        case 6: {
            /* off the right rail into the left side pocket: aim the object
             * ball at the pocket's image across the rail */
            put(g, 1, 0.38f, 0.30f);
            const bi_pocket_t *q = &g->tab.pk[4];
            float mx = 2.0f * (hw - R) - q->ax, my = q->ay;
            line_up(g, 1, mx, my, 0, 0.55f);
            break;
        }
        case 7: {
            s->b[2].st = BS_REST;
            put(g, 2, 0.34f, 0.80f);
            float ux = p->ax - 0.34f, uy = p->ay - 0.80f, l = sqrtf(ux * ux + uy * uy);
            ux /= l;
            uy /= l;
            put(g, 1, 0.34f - ux * 0.30f, 0.80f - uy * 0.30f);
            line_up(g, 1, 0.34f - ux * 2 * R, 0.80f - uy * 2 * R, 0, 0.5f);
            break;
        }
        case 8:
        default:
            s->b[2].st = BS_REST;
            put(g, 1, -0.10f, 0.55f);
            put(g, 2, -0.05f, 0.05f);
            put(g, 0, 0.0f, -0.45f);
            aim_at(g, hw, 0.12f);
            break;
        }
    } else {
        /* three balls: white 0, yellow 1, red 2 */
        if (d == 9) {
            put(g, 2, 0.15f, 0.35f);
            put(g, 0, 0.32f, -0.15f);
            put(g, 1, -0.45f, 0.95f);
            aim_at(g, 0.15f - 0.4f * R, 0.35f + 2 * R);
            /* the middle of the shots that score (tools: tried on the Mac) */
            g->aim += 0.072f;
            g->spin_a = -0.15f;
        } else {
            put(g, 2, 0.45f, -0.95f);
            put(g, 0, 0.20f, -0.60f);
            put(g, 1, 0.40f, 1.05f);
            aim_at(g, 0.45f + 1.6f * R, -0.95f + 0.2f * R);
            g->aim += 0.058f;
            g->spin_a = 0.45f;
        }
        (void)hl;
    }
    g->drill_cx = s->b[0].x;
    g->drill_cy = s->b[0].y;
    if (dr->target >= 0) {
        g->drill_ox = s->b[dr->target].x;
        g->drill_oy = s->b[dr->target].y;
    }
    g->drill_ok = -1;
    g->state = GS_AIM;
    g->turn_gen++;
}

static void drill_end(bi_game_t *g)
{
    const bi_drill_t *dr = &bi_drills[g->drill];
    const bi_shot_t *h = &g->sim.shot;
    bool pot = false, cue_pot = false;
    for (int i = 0; i < h->npot; i++) {
        if (h->pot[i] == dr->target && (dr->pocket < 0 || h->pot_pk[i] == dr->pocket)) pot = true;
        if (h->pot[i] == 0) cue_pot = true;
    }
    const bi_ball_t *c = &g->sim.b[0];
    bool ok = false;
    float ux = g->drill_ox - g->drill_cx, uy = g->drill_oy - g->drill_cy, l = sqrtf(ux * ux + uy * uy);
    ux /= l;
    uy /= l;
    /* how far the cue ball went along the line, past where the object ball was */
    float along = (c->x - g->drill_ox) * ux + (c->y - g->drill_oy) * uy;
    switch (dr->check) {
    case DC_POT: ok = pot && !cue_pot; break;
    case DC_STOP: ok = pot && !cue_pot && fabsf(along + 2 * g->tab.R) < 0.12f; break;
    case DC_DRAW: ok = pot && !cue_pot && along < -0.30f; break;
    case DC_FOLLOW: ok = pot && !cue_pot && along > 0.20f; break;
    case DC_HIT: ok = h->first_hit == dr->target && !cue_pot; break;
    case DC_POINT: ok = h->first_hit >= 0 && h->second_hit >= 0 && h->cush_before_second >= 3; break;
    }
    g->drill_tries++;
    if (ok) g->drill_made++;
    g->drill_ok = ok ? 1 : 0;
    say(g, ok ? N_("¡Bien hecho!") : N_("Casi: otra vez"), -1);
    g->state = GS_OVER;
}

/* ---- the shot ------------------------------------------------------------------------------------------- */

void bi_game_shoot(bi_game_t *g, float speed)
{
    int c = bi_game_cue(g);
    bi_sim_strike(&g->sim, c, cosf(g->aim), sinf(g->aim), speed, g->spin_a, g->spin_b);
    g->state = GS_SHOT;
    g->in_hand = false;
}

static void next_turn(bi_game_t *g, bool keep)
{
    if (!keep && g->nplayers > 1) g->cur ^= 1;
    g->turn_gen++;
}

static void cue_back(bi_game_t *g, bool kitchen)
{
    if (bi_ball_on(g, 0)) return;
    g->sim.b[0].st = BS_REST;
    cue_home(g);
    g->in_hand = true;
    g->kitchen = kitchen;
}

static void end_8(bi_game_t *g)
{
    const bi_shot_t *h = &g->sim.shot;
    int p = g->cur, o = p ^ 1;
    bool was_on_eight = bi_game_on_eight(g, p);
    /* on_eight above already reads the table after the shot: work out the
     * group's balls before it from what fell */
    int grp = g->group[p];
    if (grp != GR_OPEN) {
        int fell = 0;
        for (int i = 0; i < h->npot; i++) fell += group_of(h->pot[i]) == grp;
        was_on_eight = bi_game_left(g, grp) + fell == 0;
    }
    bool cue_pot = false, eight = false;
    int first_obj = -1;
    for (int i = 0; i < h->npot; i++) {
        if (h->pot[i] == 0) cue_pot = true;
        else if (h->pot[i] == 8) eight = true;
        else if (first_obj < 0) first_obj = h->pot[i];
    }
    const char *foul = NULL;
    int fb = -1;
    if (h->first_hit < 0) foul = N_("Falta: no tocaste ninguna bola");
    else if (!g->breakshot) {
        if (grp == GR_OPEN && h->first_hit == 8) foul = N_("Falta: con la mesa abierta no se toca primero la 8");
        else if (grp != GR_OPEN && was_on_eight && h->first_hit != 8) foul = N_("Falta: primero tenías que tocar la 8");
        else if (grp != GR_OPEN && !was_on_eight && group_of(h->first_hit) != grp)
            foul = grp == GR_SOLIDS ? N_("Falta: primero tenías que tocar una lisa") : N_("Falta: primero tenías que tocar una rayada");
    }
    if (!foul && cue_pot) foul = N_("Falta: la blanca entró");
    if (!foul && !g->breakshot && h->npot == 0 && !h->rail_after_hit) foul = N_("Falta: ninguna bola tocó una banda");
    g->foul = foul != NULL;
    if (eight) {
        if (g->breakshot) {
            spot(g, 8, g->tab.L / 4);
            say(g, N_("La 8 vuelve a su lugar"), 8);
        } else if (was_on_eight && !foul) {
            g->winner = p;
            g->state = GS_OVER;
            say(g, N_("¡La 8 adentro!"), 8);
            return;
        } else {
            g->winner = o;
            g->state = GS_OVER;
            say(g, foul ? N_("La 8 entró con falta") : N_("La 8 entró antes de tiempo"), 8);
            return;
        }
    }
    bool keep = false;
    if (!foul) {
        if (g->breakshot) {
            keep = first_obj >= 0;
        } else if (grp == GR_OPEN) {
            if (first_obj >= 0) {
                g->group[p] = group_of(first_obj);
                g->group[o] = g->group[p] == GR_SOLIDS ? GR_STRIPES : GR_SOLIDS;
                say(g, g->group[p] == GR_SOLIDS ? N_("Lisas para %s") : N_("Rayadas para %s"), -1);
                keep = true;
            }
        } else {
            for (int i = 0; i < h->npot; i++) keep |= group_of(h->pot[i]) == grp;
        }
    }
    for (int s = 0; s < 2; s++) g->score[s] = g->group[s] == GR_OPEN ? 0 : 7 - bi_game_left(g, g->group[s]);
    g->breakshot = false;
    if (foul) {
        say(g, foul, fb);
        cue_back(g, false);
        g->in_hand = true;
        g->kitchen = false;
    }
    g->state = GS_AIM;
    next_turn(g, keep);
}

static void end_9(bi_game_t *g)
{
    const bi_shot_t *h = &g->sim.shot;
    int p = g->cur;
    /* the lowest before the shot: the lowest on the table now or among the fallen */
    int low = 99;
    for (int i = 0; i < h->npot; i++) {
        if (h->pot[i] > 0 && h->pot[i] < low) low = h->pot[i];
    }
    int on = bi_game_lowest(g);
    if (on > 0 && on < low) low = on;
    bool cue_pot = false, nine = false;
    int pots = 0;
    for (int i = 0; i < h->npot; i++) {
        if (h->pot[i] == 0) cue_pot = true;
        else {
            pots++;
            if (h->pot[i] == 9) nine = true;
        }
    }
    const char *foul = NULL;
    if (h->first_hit < 0) foul = N_("Falta: no tocaste ninguna bola");
    else if (h->first_hit != low) foul = N_("Falta: primero tenías que tocar la %d");
    else if (cue_pot) foul = N_("Falta: la blanca entró");
    else if (!g->breakshot && pots == 0 && !h->rail_after_hit) foul = N_("Falta: ninguna bola tocó una banda");
    if (cue_pot && !foul) foul = N_("Falta: la blanca entró");
    g->foul = foul != NULL;
    g->breakshot = false;
    if (nine && !foul) {
        g->winner = p;
        g->state = GS_OVER;
        say(g, N_("¡La 9 adentro!"), 9);
        return;
    }
    if (nine) spot(g, 9, g->tab.L / 4);
    if (foul) {
        g->fouls_row[p]++;
        if (g->fouls_row[p] >= 3 && g->nplayers > 1) {
            g->winner = p ^ 1;
            g->state = GS_OVER;
            say(g, N_("Tres faltas seguidas"), -1);
            return;
        }
        say(g, foul, low);
        cue_back(g, false);
        g->in_hand = true;
        g->kitchen = false;
    } else {
        g->fouls_row[p] = 0;
        if (nine) say(g, N_("La 9 vuelve a su lugar"), 9);
    }
    g->state = GS_AIM;
    next_turn(g, !foul && pots > 0);
}

static void end_carom(bi_game_t *g)
{
    const bi_shot_t *h = &g->sim.shot;
    int p = g->cur;
    bool point = h->first_hit >= 0 && h->second_hit >= 0 && h->cush_before_second >= 3;
    if (point) {
        g->score[p]++;
        g->run++;
        if (g->run > g->best_run) g->best_run = g->run;
        say(g, N_("¡Carambola!"), -1);
        if (g->score[p] >= g->race) {
            g->winner = p;
            g->state = GS_OVER;
            return;
        }
    } else {
        g->run = 0;
        if (p == 1 || g->nplayers == 1) g->innings++;
        if (h->first_hit >= 0 && h->second_hit >= 0) say(g, N_("Faltaron bandas"), -1);
    }
    g->state = GS_AIM;
    next_turn(g, point);
}

static void end_free(bi_game_t *g)
{
    const bi_shot_t *h = &g->sim.shot;
    bool cue_pot = false;
    for (int i = 0; i < h->npot; i++) cue_pot |= h->pot[i] == 0;
    if (cue_pot) {
        cue_back(g, false);
        g->in_hand = true;
        g->kitchen = false;
    }
    g->breakshot = false;
    if (bi_game_lowest(g) < 0) {
        /* all in: a new rack */
        uint32_t r = g->rnd;
        bi_game_new(g, GM_FREE, 0, r);
        g->breakshot = false;
        say(g, N_("Mesa limpia: otra vez"), -1);
        return;
    }
    g->state = GS_AIM;
    next_turn(g, true);
}

void bi_game_shot_end(bi_game_t *g)
{
    for (int i = 0; i < g->sim.n; i++) {
        bi_ball_t *b = &g->sim.b[i];
        if (b->st == BS_MOVE) b->st = BS_REST;
        b->vx = b->vy = b->wx = b->wy = b->wz = 0;
    }
    switch (g->mode) {
    case GM_8BALL: end_8(g); break;
    case GM_9BALL: end_9(g); break;
    case GM_CAROM: end_carom(g); break;
    case GM_DRILL: drill_end(g); break;
    default: end_free(g); break;
    }
    /* aim at something sensible for the next shot */
    if (g->state == GS_AIM) {
        int c = bi_game_cue(g);
        int best = -1;
        float bd = 1e9f;
        for (int i = 0; i < g->sim.n; i++) {
            if (i == c || !bi_ball_on(g, i) || !bi_game_legal_first(g, i)) continue;
            float dx = g->sim.b[i].x - g->sim.b[c].x, dy = g->sim.b[i].y - g->sim.b[c].y;
            float d = dx * dx + dy * dy;
            if (d < bd) {
                bd = d;
                best = i;
            }
        }
        if (best >= 0) aim_at(g, g->sim.b[best].x, g->sim.b[best].y);
        g->spin_a = g->spin_b = 0;
    }
}

bool bi_game_can_place(const bi_game_t *g, float x, float y)
{
    if (!g->in_hand) return false;
    if (g->kitchen && y > -g->tab.L / 4) return false;
    return bi_sim_free(&g->sim, x, y, 0);
}

bool bi_game_place(bi_game_t *g, float x, float y)
{
    if (!bi_game_can_place(g, x, y)) return false;
    put(g, 0, x, y);
    return true;
}

/* ---- the guide ------------------------------------------------------------------------------------------- */

void bi_predict(const bi_sim_t *s, int cue, float dx, float dy, bi_aimhit_t *h)
{
    const bi_table_t *t = s->t;
    const float R = t->R;
    const bi_ball_t *c = &s->b[cue];
    float l = sqrtf(dx * dx + dy * dy);
    dx /= l;
    dy /= l;
    float best = 1e9f;
    h->ball = -2;
    for (int i = 0; i < s->n; i++) {
        if (i == cue) continue;
        const bi_ball_t *b = &s->b[i];
        if (b->st != BS_REST && b->st != BS_MOVE) continue;
        float ox = b->x - c->x, oy = b->y - c->y;
        float along = ox * dx + oy * dy;
        if (along <= 0) continue;
        float perp2 = ox * ox + oy * oy - along * along;
        float D2 = 4.0f * R * R;
        if (perp2 >= D2) continue;
        float tt = along - sqrtf(D2 - perp2);
        if (tt < best) {
            best = tt;
            h->ball = i;
        }
    }
    /* the cushions, as the rectangle the centre cannot leave */
    float hw = t->W / 2 - R, hl = t->L / 2 - R;
    float tc = 1e9f;
    if (dx > 1e-6f) tc = bi_minf(tc, (hw - c->x) / dx);
    if (dx < -1e-6f) tc = bi_minf(tc, (-hw - c->x) / dx);
    if (dy > 1e-6f) tc = bi_minf(tc, (hl - c->y) / dy);
    if (dy < -1e-6f) tc = bi_minf(tc, (-hl - c->y) / dy);
    if (tc < 0) tc = 0;
    if (tc < best) {
        best = tc;
        h->ball = -1;
    }
    h->gx = c->x + dx * best;
    h->gy = c->y + dy * best;
    h->ox = h->oy = h->cx = h->cy = 0;
    h->cut = 0;
    if (h->ball >= 0) {
        const bi_ball_t *b = &s->b[h->ball];
        float nx = b->x - h->gx, ny = b->y - h->gy, nl = sqrtf(nx * nx + ny * ny);
        nx /= nl;
        ny /= nl;
        h->ox = nx;
        h->oy = ny;
        h->cut = dx * nx + dy * ny;
        float tx = dx - nx * h->cut, ty = dy - ny * h->cut, tl = sqrtf(tx * tx + ty * ty);
        if (tl > 1e-4f) {
            h->cx = tx / tl;
            h->cy = ty / tl;
        }
    }
}
