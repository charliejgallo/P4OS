/*
 * BILLAR - pool and three-cushion billiards in 3D, upright
 *
 * Bola 8, bola 9 and tres bandas against the board (four levels) or two
 * on the same board, free practice and set-up shots. The table is a mesh
 * drawn with a depth buffer (bi_mesh.c, bi_render.c) from a camera that
 * turns round it and looks down from above; the balls are traced per
 * pixel; the physics (bi_phys.c) slides, rolls and spins them with
 * friction, off each other and the cushions and into the pockets.
 *
 * Threads: the app's worker (core 0) runs the game: the balls in real
 * time in steps of 0.5 ms, the board's thinking a slice a frame, the
 * camera, and the frame (the background again only when the camera
 * moved, then the tiles that changed), straight into the panel's free
 * buffer and flipped. LVGL's thread reads the fingers and the gamepads
 * into bi_in_t (bi_input.c), draws the HUD's sprites when what they say
 * changes (bi_hud.c), plays the sounds the worker asks for and owns the
 * menus (bi_menu.c) and the panels over a game. While something is over
 * the game the worker holds and LVGL shows its last frame from a canvas.
 */
#include "bi_app.h"

#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
#include "esp_heap_caps.h"
#endif

#define FRAME_MS     14
#define PERF_MS      5000
#define WORKER_STACK (32 * 1024)
#define ACCENT       0x2FA866

static void pause_show(bi_app_t *a);
static void over_show(bi_app_t *a);
static void panel_close(bi_app_t *a);

static lv_color_t C(uint32_t rgb)
{
    return lv_color_hex(rgb);
}

/* ---- memory: PSRAM, counted ---------------------------------------------------------------------- */

static size_t s_used;

void *bi_alloc(size_t n)
{
    size_t total = n + 16;
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
    uint32_t *b = (uint32_t *)heap_caps_malloc(total, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    uint32_t *b = (uint32_t *)malloc(total);
#endif
    if (!b) return NULL;
    b[0] = (uint32_t)n;
    b[1] = 0xB1B1A4A4u;
    s_used += n;
    memset(b + 4, 0, n);
    return (uint8_t *)b + 16;
}

void bi_free(void *p)
{
    if (!p) return;
    uint32_t *b = (uint32_t *)((uint8_t *)p - 16);
    if (b[1] == 0xB1B1A4A4u) {
        s_used -= b[0];
        b[1] = 0;
    }
    free(b);
}

size_t bi_mem_used(void)
{
    return s_used;
}

/* ---- the settings ------------------------------------------------------------------------------------ */

static void cfg_path(char *p, size_t n)
{
    const char *d = aos_hal_path_data();
    snprintf(p, n, "%.120s/billar_ajustes.txt", d ? d : ".");
}

static const struct {
    const char *k;
    size_t off;
} INTS[] = {
    { "madera", offsetof(bi_cfg_t, wood) }, { "pano", offsetof(bi_cfg_t, cloth) },
    { "sonido", offsetof(bi_cfg_t, sfx) },  { "guia", offsetof(bi_cfg_t, guide) },
    { "nivel", offsetof(bi_cfg_t, level) }, { "juego", offsetof(bi_cfg_t, game) },
    { "carreras", offsetof(bi_cfg_t, race) }, { "tiro", offsetof(bi_cfg_t, drill) },
};

static void cfg_load(bi_cfg_t *c)
{
    memset(c, 0, sizeof *c);
    c->sfx = 1;
    c->guide = 1;
    c->level = 1;
    c->game = GM_8BALL;
    c->race = 15;
    char p[160];
    cfg_path(p, sizeof p);
    FILE *f = fopen(p, "rb");
    if (f) {
        char line[96];
        while (fgets(line, sizeof line, f)) {
            char *eq = strchr(line, '=');
            if (!eq) continue;
            *eq = 0;
            for (size_t i = 0; i < sizeof INTS / sizeof INTS[0]; i++) {
                if (!strcmp(line, INTS[i].k)) *(int *)((char *)c + INTS[i].off) = atoi(eq + 1);
            }
        }
        fclose(f);
    }
    if (c->wood < 0 || c->wood >= BI_WOODS) c->wood = 0;
    if (c->cloth < 0 || c->cloth >= BI_CLOTHS) c->cloth = 0;
    if (c->guide < 0 || c->guide > 2) c->guide = 1;
    if (c->level < 0 || c->level > 3) c->level = 1;
    if (c->game != GM_8BALL && c->game != GM_9BALL && c->game != GM_CAROM) c->game = GM_8BALL;
    if (c->race != 10 && c->race != 15 && c->race != 25) c->race = 15;
    if (c->drill < 0 || c->drill >= BI_DRILLS) c->drill = 0;
}

void bi_cfg_save(const bi_cfg_t *c)
{
    char p[160];
    cfg_path(p, sizeof p);
    FILE *f = fopen(p, "wb");
    if (!f) return;
    char line[64];
    fputs("# Billar: los ajustes (la app lo reescribe)\n", f);
    for (size_t i = 0; i < sizeof INTS / sizeof INTS[0]; i++) {
        snprintf(line, sizeof line, "%s=%d\n", INTS[i].k, *(const int *)((const char *)c + INTS[i].off));
        fputs(line, f);
    }
    fclose(f);
}

const char *bi_player_name(const bi_app_t *a, int p, char *buf, size_t n)
{
    if (a->who == WHO_CPU) {
        if (p == 0) snprintf(buf, n, "%s", _("Vos"));
        else snprintf(buf, n, "%s", _("La placa"));
    } else if (a->who == WHO_TWO) {
        snprintf(buf, n, "%s", p == 0 ? _("Jugador 1") : _("Jugador 2"));
    } else {
        snprintf(buf, n, "%s", _("Práctica"));
    }
    return buf;
}

/* ---- sounds: queued by the worker, played by LVGL's thread ---------------------------------------- */

void bi_sound(bi_app_t *a, int snd, float level)
{
    uint32_t w = a->snd_w;
    if (w - a->snd_r >= 64) return;
    int v = (int)(level * 255.0f);
    a->snd[w & 63] = (uint8_t)snd;
    a->snd_vol[w & 63] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
    a->snd_w = w + 1;
}

static void events(bi_app_t *a)
{
    bi_sim_t *s = &a->game->sim;
    int clicks = 0;
    for (int i = 0; i < s->nev; i++) {
        const bi_event_t *e = &s->ev[i];
        switch (e->type) {
        case EV_BALL:
            if (clicks++ < 4) bi_sound(a, e->speed > 0.6f ? SND_CLICK : SND_CLICK_SOFT, bi_clampf(e->speed / 3.0f, 0.08f, 1));
            break;
        case EV_CUSH: bi_sound(a, SND_CUSH, bi_clampf(e->speed / 2.5f, 0.06f, 1)); break;
        case EV_POCKET: bi_sound(a, SND_POCKET, bi_clampf(0.5f + e->speed / 3.0f, 0.4f, 1)); break;
        case EV_STRIKE: bi_sound(a, SND_CUE, bi_clampf(0.25f + e->speed / 7.0f, 0.2f, 1)); break;
        }
    }
    s->nev = 0;
}

/* ---- the camera -------------------------------------------------------------------------------------- */

static float wrap_pi(float a)
{
    while (a > BI_PI) a -= 2 * BI_PI;
    while (a < -BI_PI) a += 2 * BI_PI;
    return a;
}

static void cam_goal(bi_app_t *a)
{
    const bi_game_t *g = a->game;
    const bi_table_t *t = &g->tab;
    float big = t->L + 2 * (t->cush_w + t->rail_w);
    bi_cam_t *c = &a->goal;
    c->fov = 1050;
    c->ofs_y = -40;
    switch (a->view) {
    case VIEW_3D:
        c->yaw = 0;
        c->pitch = 1.16f;
        c->dist = big * 1.0f;
        c->tx = 0;
        c->ty = -0.03f * big;
        c->tz = 0;
        break;
    case VIEW_TOP:
        c->yaw = 0;
        c->pitch = BI_PI / 2;
        c->dist = c->fov * (big + 0.06f) / 1010.0f;
        c->tx = 0;
        c->ty = 0;
        c->tz = 0;
        break;
    case VIEW_BEHIND: {
        /* behind the cue ball while aiming; still while the balls run */
        if (g->state != GS_AIM) break;
        const bi_ball_t *cb = &g->sim.b[bi_game_cue(g)];
        float dx = cosf(g->aim), dy = sinf(g->aim);
        c->yaw = a->cam.yaw + wrap_pi(atan2f(dx, dy) - a->cam.yaw);
        c->pitch = 0.36f;
        c->dist = 1.35f;
        c->tx = cb->x + dx * 0.55f;
        c->ty = cb->y + dy * 0.55f;
        c->tz = 0;
        break;
    }
    default: break;
    }
}

/* the camera eases to its goal; true while it moves */
static bool cam_step(bi_app_t *a, float dt)
{
    bi_cam_t *c = &a->cam, *g = &a->goal;
    float k = 1.0f - expf(-dt * 7.5f);
    float dyaw = wrap_pi(g->yaw - c->yaw);
    float d = fabsf(dyaw) + fabsf(g->pitch - c->pitch) + fabsf(g->dist - c->dist) * 0.6f + fabsf(g->tx - c->tx) +
              fabsf(g->ty - c->ty);
    c->fov = g->fov;
    c->ofs_y = g->ofs_y;
    if (d < 0.0015f) {
        *c = *g;
        c->yaw = wrap_pi(c->yaw);
        return false;
    }
    c->yaw = wrap_pi(c->yaw + dyaw * k);
    c->pitch += (g->pitch - c->pitch) * k;
    c->dist += (g->dist - c->dist) * k;
    c->tx += (g->tx - c->tx) * k;
    c->ty += (g->ty - c->ty) * k;
    c->tz += (g->tz - c->tz) * k;
    return true;
}

/* ---- the worker's frame ---------------------------------------------------------------------------------- */

static bi_pbuf_t *pbuf(bi_app_t *a, uint16_t *b)
{
    for (int i = 0; i < 3; i++) {
        if (a->pb[i].buf == b) return &a->pb[i];
    }
    for (int i = 0; i < 3; i++) {
        if (!a->pb[i].buf) {
            a->pb[i].buf = b;
            a->pb[i].flip = 0;
            return &a->pb[i];
        }
    }
    return NULL;
}

static void perf(bi_app_t *a)
{
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (!a->perf_t0) a->perf_t0 = now;
    if (now - a->perf_t0 < PERF_MS || !a->perf_frames) return;
    float s = (float)(now - a->perf_t0) / 1000.0f, n = (float)a->perf_frames;
    aos_hal_log("billar", "%.1f fps, a frame: sim %.2f ms, board %.2f ms, background %.1f ms x%u, draw %.2f ms, %u tiles, %u half-size frames, flip %d, %u KB held",
                (double)(n / s), (double)((float)a->perf_sim_us / 1000.0f / n), (double)((float)a->perf_ai_us / 1000.0f / n),
                (double)(a->perf_bg_n ? (float)a->perf_bg_us / 1000.0f / (float)a->perf_bg_n : 0.0f), (unsigned)a->perf_bg_n,
                (double)((float)a->perf_draw_us / 1000.0f / n), (unsigned)(a->perf_tiles / a->perf_frames),
                (unsigned)a->perf_lo, a->flip_ok, (unsigned)(bi_mem_used() / 1024));
    a->perf_frames = a->perf_tiles = a->perf_lo = 0;
    a->perf_sim_us = a->perf_bg_us = a->perf_draw_us = a->perf_ai_us = a->perf_bg_n = 0;
    a->perf_t0 = now;
}

static float smooth01(float x)
{
    x = bi_clampf(x, 0, 1);
    return x * x * (3 - 2 * x);
}

static void ai_frame(bi_app_t *a, float dt)
{
    bi_game_t *g = a->game;
    bi_ai_t *ai = a->ai;
    switch (a->ai_phase) {
    case 0:
        bi_ai_begin(ai, g, a->work, (uint32_t)aos_hal_uptime_us());
        a->ai_phase = 1;
        a->ai_t = 0;
        a->ai_t0 = (uint32_t)aos_hal_uptime_ms();
        break;
    case 1: {
        uint32_t t0 = (uint32_t)aos_hal_uptime_us();
        while (!ai->ready && (uint32_t)aos_hal_uptime_us() - t0 < 12000) bi_ai_step(ai, g, 1);
        a->perf_ai_us += (uint32_t)aos_hal_uptime_us() - t0;
        a->ai_t += dt;
        if (ai->ready && a->ai_t > 0.45f) {
            if (ai->place && !bi_game_place(g, ai->px, ai->py)) aos_hal_log("billar", "the board's ball in hand was refused");
            a->ai_aim0 = g->aim;
            a->ai_t = 0;
            a->ai_phase = 2;
            g->spin_a = ai->a;
            g->spin_b = ai->b;
            a->ai_power = bi_speed_power(&g->tab, ai->speed);
            aos_hal_log("billar", "the board (level %d) thought %u ms, %d tries: %.2f m/s, tip %.2f,%.2f", g->level,
                        (unsigned)(((uint32_t)aos_hal_uptime_ms() - a->ai_t0)), ai->sims, (double)ai->speed,
                        (double)ai->a, (double)ai->b);
        }
        break;
    }
    case 2: {
        a->ai_t += dt;
        float k = smooth01(a->ai_t / 0.75f);
        g->aim = a->ai_aim0 + wrap_pi(ai->aim - a->ai_aim0) * k;
        if (a->ai_t >= 0.85f) {
            g->aim = ai->aim;
            a->ai_t = 0;
            a->ai_phase = 3;
        }
        break;
    }
    case 3:
        a->ai_t += dt;
        a->power_show = a->ai_power * smooth01(a->ai_t / 0.6f);
        if (a->ai_t >= 0.8f) {
            bi_game_shoot(g, ai->speed);
            a->power_show = 0;
            a->follow_t = 0;
            a->ai_phase = 0;
        }
        break;
    }
}

static void take_input(bi_app_t *a, float dt)
{
    bi_game_t *g = a->game;
    bi_render_t *r = a->rd;
    bi_in_t in;
    aos_hal_mutex_lock(a->in_mx);
    in = a->in;
    a->in.aim_pt = a->in.spin_set = a->in.shoot = a->in.place = a->in.fast = a->in.aim_set = false;
    a->in.aim_delta = 0;
    a->in.cam_dyaw = a->in.cam_dpitch = 0;
    a->in.cam_zoom = 0;
    a->in.view_cmd = 0;
    a->in.place_dx = a->in.place_dy = 0;
    aos_hal_mutex_unlock(a->in_mx);

    if (in.cam_dyaw != 0 || in.cam_dpitch != 0 || in.cam_zoom != 0) {
        if (a->view != VIEW_FREE) {
            a->goal = a->cam;
            a->view = VIEW_FREE;
        }
        a->goal.yaw = wrap_pi(a->goal.yaw + in.cam_dyaw);
        a->goal.pitch = bi_clampf(a->goal.pitch + in.cam_dpitch, 0.18f, BI_PI / 2);
        a->goal.dist = bi_clampf(a->goal.dist * expf(-in.cam_zoom), 0.7f, 4.6f);
    }
    if (in.view_cmd == 1) a->view = a->view == VIEW_TOP ? VIEW_3D : VIEW_TOP;
    if (in.view_cmd == 2) a->view = a->view == VIEW_BEHIND ? VIEW_3D : VIEW_BEHIND;
    if (in.fast && g->state == GS_SHOT) a->fast = !a->fast;
#if defined(AOS_SIM) || defined(AOS_SIM_BUILTIN)
    /* BI_FAST=1: every shot at three times (scripts) */
    if (g->state == GS_SHOT && getenv("BI_FAST")) a->fast = true;
#endif

    bool human = g->state == GS_AIM && !g->ai[g->cur];
    if (!human) return;
    const bi_ball_t *cb = &g->sim.b[bi_game_cue(g)];
    const float R = g->tab.R;
    bi_cam_setup(r, &a->cam, 0);
    if (in.place && g->in_hand) {
        float x, y;
        if (bi_unproject(r, in.place_sx, in.place_sy, R, &x, &y)) {
            float hw = g->tab.W / 2 - R * 1.01f, hl = g->tab.L / 2 - R * 1.01f;
            x = bi_clampf(x, -hw, hw);
            y = bi_clampf(y, -hl, g->kitchen ? -g->tab.L / 4 : hl);
            if (!bi_game_place(g, x, y)) {
                /* towards it, as far as it goes */
                float ox = cb->x, oy = cb->y;
                for (int k = 1; k <= 16; k++) {
                    float f = (float)k / 16.0f;
                    if (!bi_game_can_place(g, ox + (x - ox) * f, oy + (y - oy) * f)) break;
                    bi_game_place(g, ox + (x - ox) * f, oy + (y - oy) * f);
                }
            }
        }
    }
    if ((in.place_dx != 0 || in.place_dy != 0) && g->in_hand) {
        float x = cb->x + in.place_dx, y = cb->y + in.place_dy;
        bi_game_place(g, x, y);
    }
    if (in.aim_set) g->aim = in.aim_abs;
    if (in.aim_pt) {
        float x, y;
        if (bi_unproject(r, in.aim_sx, in.aim_sy, R, &x, &y)) {
            float dx = x - cb->x, dy = y - cb->y;
            if (dx * dx + dy * dy > R * R * 0.6f) g->aim = atan2f(dy, dx);
        }
    }
    g->aim = wrap_pi(g->aim + in.aim_delta + in.turn * dt);
    if (in.spin_set) {
        g->spin_a = bi_clampf(in.spin_a, -0.5f, 0.5f);
        g->spin_b = bi_clampf(in.spin_b, -0.5f, 0.5f);
        float l = sqrtf(g->spin_a * g->spin_a + g->spin_b * g->spin_b);
        if (l > 0.5f) {
            g->spin_a *= 0.5f / l;
            g->spin_b *= 0.5f / l;
        }
    }
    a->power_show = in.power_on ? in.power : 0;
    if (in.shoot && in.shoot_power > 0.015f) {
        bi_game_shoot(g, bi_power_speed(&g->tab, in.shoot_power));
        a->power_show = 0;
        a->follow_t = 0;
        a->fast = false;
    }
}

static float s_strike_x, s_strike_y, s_strike_aim, s_strike_a, s_strike_b;

static void draw_scene(bi_app_t *a, bi_render_t *r, bool hud)
{
    bi_game_t *g = a->game;
    const bool carom = g->tab.kind == BI_CAROM;
    bi_render_balls(r, &g->sim, carom ? BI_BALLS_CAROM : BI_BALLS_POOL);
    int ci = bi_game_cue(g);
    const bi_ball_t *cb = &g->sim.b[ci];
    bool human = !g->ai[g->cur];
    if (g->state == GS_AIM) {
        float dx = cosf(g->aim), dy = sinf(g->aim);
        if (g->in_hand && human) bi_render_ghost(r, cb->x, cb->y, 0xFFD24A, 1.9f);
        if (a->cfg.guide && human && bi_ball_on(g, ci)) {
            bi_aimhit_t h;
            bi_predict(&g->sim, ci, dx, dy, &h);
            bi_render_line(r, cb->x, cb->y, h.gx, h.gy, 2.4f, 0xFFFFFF, 150);
            if (h.ball >= 0) {
                bool legal = bi_game_legal_first(g, h.ball);
                bi_render_ghost(r, h.gx, h.gy, legal ? 0xFFFFFF : 0xFF5A4A, 1.0f);
                const bi_ball_t *o = &g->sim.b[h.ball];
                float lo = a->cfg.guide == 2 ? 0.50f : 0.16f;
                float k = 0.25f + 0.75f * h.cut;
                bi_render_line(r, o->x, o->y, o->x + h.ox * lo * k, o->y + h.oy * lo * k, 2.4f, legal ? 0xFFE27A : 0xFF6A5A, 200);
                if (a->cfg.guide == 2 && h.cut < 0.995f) {
                    float lc = 0.30f * (1.0f - h.cut * 0.6f);
                    bi_render_line(r, h.gx, h.gy, h.gx + h.cx * lc, h.gy + h.cy * lc, 2.0f, 0x9ED8FF, 170);
                }
            } else {
                bi_render_ghost(r, h.gx, h.gy, 0xFFFFFF, 1.0f);
            }
        }
        if (bi_ball_on(g, ci)) {
            bi_render_cue(r, cb->x, cb->y, dx, dy, 0.02f + a->power_show * 0.30f, g->spin_a, g->spin_b, g->elev);
            s_strike_x = cb->x;
            s_strike_y = cb->y;
            s_strike_aim = g->aim;
            s_strike_a = g->spin_a;
            s_strike_b = g->spin_b;
        }
    } else if (g->state == GS_SHOT && a->follow_t < 0.7f) {
        /* the cue goes through, then away */
        float k = a->follow_t < 0.12f ? a->follow_t / 0.12f : 1.0f;
        float pull = 0.02f - 0.05f * k + (a->follow_t > 0.3f ? (a->follow_t - 0.3f) * 0.9f : 0);
        bi_render_cue(r, s_strike_x, s_strike_y, cosf(s_strike_aim), sinf(s_strike_aim), pull, s_strike_a, s_strike_b, g->elev);
    }
    if (hud) bi_hud_draw(a, r);
}

static void play_frame(bi_app_t *a)
{
    bi_game_t *g = a->game;
    bi_render_t *r = a->rd;
    uint32_t t0 = (uint32_t)aos_hal_uptime_us();
    float dt = a->clock_reset ? 0.016f : (float)(uint32_t)(t0 - a->last_us) / 1e6f;
    a->clock_reset = false;
    a->last_us = t0;
    if (dt > 0.05f) dt = 0.05f;

    take_input(a, dt);
    if (g->state == GS_AIM && g->ai[g->cur] && g->winner < 0) ai_frame(a, dt);
    if (g->state == GS_SHOT) {
        a->follow_t += dt;
        a->acc += dt * (a->fast ? 3.0f : 1.0f);
        int steps = 0;
        while (a->acc >= BI_DT && steps < 400) {
            bi_sim_step(&g->sim);
            a->acc -= BI_DT;
            steps++;
            if (!bi_sim_moving(&g->sim)) break;
        }
        if (a->acc > BI_DT * 40) a->acc = 0;
        events(a);
        if (!bi_sim_moving(&g->sim)) {
            bi_game_shot_end(g);
            g->sim.nev = 0;
            a->acc = 0;
            a->fast = false;
            a->ai_phase = 0;
            a->hud_gen++;
            if (g->state == GS_OVER) a->over_flag = true;
            if (a->view == VIEW_BEHIND) cam_goal(a);
        }
    } else if (g->state == GS_OVER && g->mode == GM_DRILL) {
        /* a drill: the result a moment, then the same shot again */
        a->drill_t += dt;
        if (a->drill_t > 1.8f) {
            bi_game_drill(g, g->drill);
            a->hud_gen++;
            a->drill_t = 0;
        }
    }
    if (g->msg_gen != a->msg_seen) {
        a->msg_seen = g->msg_gen;
        a->msg_t = 0;
    }
    a->msg_t += dt;
    uint32_t t1 = (uint32_t)aos_hal_uptime_us();

    cam_goal(a);
    bool moving = cam_step(a, dt);
    /* while the camera moves, a frame at half the pixels (a quarter if
     * half is still slow), then one whole when it stops */
    int lo = moving ? a->lo_level : 0;
    a->cam_full = lo == 0;
    bi_render_begin(r, &a->cam, lo);
    uint32_t tb = (uint32_t)aos_hal_uptime_us();
    if (bi_render_bg(r)) {
        a->perf_bg_us += (uint32_t)aos_hal_uptime_us() - tb;
        a->perf_bg_n++;
    }
    /* where the cue ball is on the screen, for the fingers */
    {
        const bi_ball_t *cb = &g->sim.b[bi_game_cue(g)];
        float sx, sy, s = (float)(1 << lo);
        if (bi_project(r, cb->x, cb->y, g->tab.R, &sx, &sy)) {
            float ex, ey;
            bi_project(r, cb->x + g->tab.R, cb->y, g->tab.R, &ex, &ey);
            a->cue_sx = sx * s;
            a->cue_sy = sy * s;
            a->cue_sr = sqrtf((ex - sx) * (ex - sx) + (ey - sy) * (ey - sy)) * s;
        }
    }
    draw_scene(a, r, true);
    uint32_t t2 = (uint32_t)aos_hal_uptime_us();
    int tiles = 0;
    uint16_t *b = a->flip_ok ? aos_hal_display_back() : NULL;
    const int lw = BI_SW >> lo, lh = BI_SH >> lo;
    if (b) {
        if (lo) {
            tiles = bi_render_end(r, NULL, 0, NULL, true);
            const uint16_t *src = r->bg_col[lo];
            if (!aos_hal_display_blit_into_fit(b, 0, 0, BI_SW, BI_SH, src, lw, lh, lw, false)) bi_upscale(src, lo, b, BI_SW);
            bi_render_hud_over(r, b, BI_SW);
            for (int i = 0; i < 3; i++) a->pb[i].flip = 0;
            a->perf_lo++;
            if (aos_hal_display_flip(b)) a->flips++;
        } else {
            bi_pbuf_t *p = pbuf(a, b);
            uint32_t since = 0;
            bool touched = true;
            bool known = p && p->flip && aos_hal_display_back_age(b, &since, &touched) && !touched && since != UINT32_MAX &&
                         since == a->flips - p->flip;
            tiles = bi_render_end(r, b, BI_SW, p ? p->hash : NULL, !known);
            if (aos_hal_display_flip(b)) {
                a->flips++;
                if (p) p->flip = a->flips;
            } else if (p) {
                p->flip = 0;
            }
        }
    } else {
        if (lo) {
            tiles = bi_render_end(r, NULL, 0, NULL, true);
            bi_upscale(r->bg_col[lo], lo, a->fb, BI_SW);
            bi_render_hud_over(r, a->fb, BI_SW);
            a->fb_full = true;
            a->perf_lo++;
        } else {
            tiles = bi_render_end(r, a->fb, BI_SW, a->fb_hash, a->fb_full);
            a->fb_full = false;
        }
        a->frame_gen++;
    }
    if (lo) {
        /* the cost of a moving frame decides the next one's size */
        float ms = (float)((uint32_t)aos_hal_uptime_us() - tb) / 1000.0f;
        a->lo_ms = a->lo_ms > 0 ? a->lo_ms * 0.8f + ms * 0.2f : ms;
        if (a->lo_level == 1 && a->lo_ms > 45.0f) {
            a->lo_level = 2;
            a->lo_ms = 0;
            aos_hal_log("billar", "the moving camera at a quarter of the pixels");
        } else if (a->lo_level == 2 && a->lo_ms < 11.0f && !a->lo_forced) {
            a->lo_level = 1;
            a->lo_ms = 0;
        }
    }
    uint32_t t3 = (uint32_t)aos_hal_uptime_us();
    a->perf_frames++;
    a->perf_tiles += (uint32_t)tiles;
    a->perf_sim_us += t1 - t0;
    a->perf_draw_us += t3 - t2;
    perf(a);
}

/* the menus' still: a rack, from low and to one side */
static void job_still(bi_app_t *a)
{
    bi_game_t *g = a->game;
    g->ai[0] = g->ai[1] = false;
    bi_game_new(g, a->cfg.game == GM_CAROM ? GM_CAROM : GM_8BALL, a->cfg.race, 0x5EED);
    bi_style_t st;
    bi_style(&st, a->cfg.wood, a->cfg.cloth);
    bi_mesh_build(a->rd, &g->tab, &st);
    if (g->mode != GM_CAROM) {
        g->sim.b[0].x = 0.18f;
        g->sim.b[0].y = -0.2f;
    }
    g->aim = atan2f(g->tab.L / 4 - g->sim.b[0].y, -g->sim.b[0].x);
    bi_cam_t c = { 0 };
    c.yaw = 0.55f;
    c.pitch = 0.42f;
    c.dist = 1.30f;
    c.tx = 0.0f;
    c.ty = g->tab.L / 4 - 0.12f;
    c.fov = 1050;
    c.ofs_y = -300;
    a->cam = a->goal = c;
    bi_render_t *r = a->rd;
    bi_render_begin(r, &c, 0);
    bi_render_bg(r);
    a->power_show = 0.10f;
    a->cfg.guide = a->cfg.guide;
    draw_scene(a, r, false);
    bi_render_end(r, a->fb, BI_SW, NULL, true);
    a->fb_full = true;
    a->frame_gen++;
}

static void do_job(bi_app_t *a)
{
    int j = a->job;
    if (!j) return;
    aos_hal_mutex_lock(a->mx);
    if (j == 2) job_still(a);
    aos_hal_mutex_unlock(a->mx);
    a->job = 0;
    a->job_done = 1;
}

static bool split_cb(void (*fn)(void *arg, int part), void *arg)
{
    return aos_hal_worker_split(fn, arg);
}

static void worker_fn(void *arg)
{
    bi_app_t *a = (bi_app_t *)arg;
    while (!aos_hal_worker_should_stop()) {
        if (a->job) {
            do_job(a);
            continue;
        }
        if (!a->run) {
            aos_hal_worker_sleep(8);
            continue;
        }
        uint32_t t0 = (uint32_t)aos_hal_uptime_us();
        aos_hal_mutex_lock(a->mx);
        if (a->run) play_frame(a);
        aos_hal_mutex_unlock(a->mx);
        uint32_t ms = ((uint32_t)aos_hal_uptime_us() - t0) / 1000;
        aos_hal_worker_sleep(ms < 15 ? 16 - ms : 1);
    }
}

/* the worker stops drawing, and the game's last frame goes to the canvas */
static void play_hold(bi_app_t *a)
{
    if (!a->run) return;
    a->run = false;
    aos_hal_mutex_lock(a->mx);
    bi_render_t *r = a->rd;
    bi_render_begin(r, &a->cam, 0);
    bi_render_bg(r);
    draw_scene(a, r, true);
    bi_render_end(r, a->fb, BI_SW, NULL, true);
    a->fb_full = true;
    a->cam_full = true;
    aos_hal_mutex_unlock(a->mx);
    if (a->canvas) lv_obj_invalidate(a->canvas);
}

static void play_resume(bi_app_t *a)
{
    if (a->run || a->state != ST_PLAY) return;
    for (int i = 0; i < 3; i++) a->pb[i].flip = 0;
    a->clock_reset = true;
    a->fb_full = true;
    a->run = true;
}

void bi_still(bi_app_t *a)
{
    a->job_done = 0;
    a->job = 2;
    if (!a->worker_on) do_job(a);
}

/* ---- panels over a game -------------------------------------------------------------------------------- */

static lv_obj_t *panel_open(bi_app_t *a, int kind, int w)
{
    panel_close(a);
    play_hold(a);
    lv_obj_t *dim = lv_obj_create(a->root);
    lv_obj_remove_style_all(dim);
    lv_obj_set_size(dim, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_color(dim, C(0x000000), 0);
    lv_obj_set_style_bg_opa(dim, LV_OPA_50, 0);
    lv_obj_add_flag(dim, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(dim, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *p = lv_obj_create(dim);
    lv_obj_set_size(p, w, LV_SIZE_CONTENT);
    lv_obj_center(p);
    lv_obj_set_style_radius(p, 28, 0);
    lv_obj_set_style_bg_color(p, C(0x18221C), 0);
    lv_obj_set_style_bg_grad_color(p, C(0x0A0E0B), 0);
    lv_obj_set_style_bg_grad_dir(p, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(p, 3, 0);
    lv_obj_set_style_border_color(p, C(ACCENT), 0);
    lv_obj_set_style_pad_all(p, 26, 0);
    lv_obj_set_style_pad_row(p, 14, 0);
    lv_obj_set_flex_flow(p, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(p, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    a->panel = dim;
    a->panel_kind = kind;
    bi_audio_pause(true);
    aos_pad_reset(&a->pad, lv_tick_get());
    return p;
}

static void panel_close(bi_app_t *a)
{
    if (!a->panel) return;
    aos_pad_menu_clear(&a->menu);
    lv_obj_delete(a->panel);
    a->panel = NULL;
    a->panel_kind = PN_NONE;
    bi_audio_pause(false);
    bi_input_reset(a);
    aos_pad_reset(&a->pad, lv_tick_get());
}

static void pad_menu_from(bi_app_t *a, lv_obj_t *p)
{
    lv_obj_t *items[16];
    int n = 0;
    uint32_t cnt = lv_obj_get_child_count(p);
    for (uint32_t i = 0; i < cnt && n < 16; i++) {
        lv_obj_t *c = lv_obj_get_child(p, (int32_t)i);
        if (lv_obj_check_type(c, &lv_button_class)) items[n++] = c;
    }
    aos_pad_menu_set(&a->menu, items, n, 0);
}

static void ev_resume(lv_event_t *e)
{
    panel_close((bi_app_t *)lv_event_get_user_data(e));
}

static void restart(bi_app_t *a)
{
    bi_game_t *g = a->game;
    int who = a->who, mode = g->mode, drill = g->drill;
    panel_close(a);
    bi_play_quit(a);
    bi_play_start(a, who, mode, drill);
}

static void ev_restart(lv_event_t *e)
{
    restart((bi_app_t *)lv_event_get_user_data(e));
}

static void ev_drill_step(lv_event_t *e, int step)
{
    bi_app_t *a = (bi_app_t *)lv_event_get_user_data(e);
    panel_close(a);
    aos_hal_mutex_lock(a->mx);
    int d = (a->game->drill + step + BI_DRILLS) % BI_DRILLS;
    a->cfg.drill = d;
    bool kind_changed = bi_drills[d].kind != a->game->tab.kind;
    aos_hal_mutex_unlock(a->mx);
    bi_cfg_save(&a->cfg);
    if (kind_changed) {
        bi_play_quit(a);
        bi_play_start(a, WHO_PRACTICE, GM_DRILL, d);
        return;
    }
    aos_hal_mutex_lock(a->mx);
    a->game->drill_made = a->game->drill_tries = 0;
    bi_game_drill(a->game, d);
    a->hud_gen++;
    aos_hal_mutex_unlock(a->mx);
}

static void ev_next(lv_event_t *e)
{
    ev_drill_step(e, 1);
}

static void ev_prev(lv_event_t *e)
{
    ev_drill_step(e, -1);
}

static void ev_menu(lv_event_t *e)
{
    bi_app_t *a = (bi_app_t *)lv_event_get_user_data(e);
    panel_close(a);
    bi_play_quit(a);
    bi_menu_show(a, a->who == WHO_PRACTICE ? SC_PRACTICE : SC_SETUP);
    bi_still(a);
}

static void ev_sfx(lv_event_t *e)
{
    bi_app_t *a = (bi_app_t *)lv_event_get_user_data(e);
    a->cfg.sfx = !a->cfg.sfx;
    bi_audio_set(a->cfg.sfx);
    bi_cfg_save(&a->cfg);
    lv_label_set_text(lv_obj_get_child(lv_event_get_target(e), 0), a->cfg.sfx ? _("Sonido: sí") : _("Sonido: no"));
}

static const char *guide_text(int g)
{
    return g == 0 ? _("Línea guía: no") : g == 1 ? _("Línea guía: corta") : _("Línea guía: larga");
}

static void ev_guide(lv_event_t *e)
{
    bi_app_t *a = (bi_app_t *)lv_event_get_user_data(e);
    a->cfg.guide = (a->cfg.guide + 1) % 3;
    bi_cfg_save(&a->cfg);
    lv_label_set_text(lv_obj_get_child(lv_event_get_target(e), 0), guide_text(a->cfg.guide));
}

static void pause_show(bi_app_t *a)
{
    if (a->state != ST_PLAY || a->panel) return;
    lv_obj_t *p = panel_open(a, PN_PAUSE, 580);
    bi_label(p, _("Pausa"), aos_font_title, ACCENT);
    bi_button(p, _("Seguir"), true, 480, 88, ev_resume, a);
    if (a->game->mode == GM_DRILL) {
        bi_button(p, _("Tiro siguiente"), false, 480, 76, ev_next, a);
        bi_button(p, _("Tiro anterior"), false, 480, 76, ev_prev, a);
    } else {
        bi_button(p, _("Empezar de nuevo"), false, 480, 76, ev_restart, a);
    }
    bi_button(p, guide_text(a->cfg.guide), false, 480, 76, ev_guide, a);
    bi_button(p, a->cfg.sfx ? _("Sonido: sí") : _("Sonido: no"), false, 480, 76, ev_sfx, a);
    bi_button(p, _("Salir al menú"), false, 480, 76, ev_menu, a);
    pad_menu_from(a, p);
}

static void over_show(bi_app_t *a)
{
    if (a->panel) return;
    bi_game_t *g = a->game;
    lv_obj_t *p = panel_open(a, PN_OVER, 600);
    char line[160], n0[40], n1[40];
    bi_player_name(a, 0, n0, sizeof n0);
    bi_player_name(a, 1, n1, sizeof n1);
    if (a->who == WHO_CPU) snprintf(line, sizeof line, "%s", g->winner == 0 ? _("¡Ganaste!") : _("Ganó la placa"));
    else snprintf(line, sizeof line, _("¡Ganó %s!"), g->winner == 0 ? n0 : n1);
    bi_label(p, line, aos_font_title, g->winner == 0 || a->who != WHO_CPU ? 0xFFE14A : 0xFF6050);
    if (g->msg) {
        char m[96];
        snprintf(m, sizeof m, _(g->msg), g->msg_ball);
        lv_obj_t *l = bi_label(p, m, aos_font_small, 0xC8D0CC);
        lv_obj_set_width(l, lv_pct(100));
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    }
    if (g->mode == GM_CAROM) {
        snprintf(line, sizeof line, "%s %d - %d %s", n0, g->score[0], g->score[1], n1);
        lv_obj_t *l = bi_label(p, line, aos_font_body, 0xFFFFFF);
        lv_obj_set_width(l, lv_pct(100));
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        snprintf(line, sizeof line, _("%d entradas, mejor serie %d"), g->innings, g->best_run);
        bi_label(p, line, aos_font_small, 0x9AA4A0);
    }
    bi_button(p, _("Revancha"), true, 480, 88, ev_restart, a);
    bi_button(p, _("Menú"), false, 480, 76, ev_menu, a);
    pad_menu_from(a, p);
    aos_hal_log("billar", "game over: mode %d, winner %d, %d-%d, who %d level %d", g->mode, g->winner, g->score[0], g->score[1],
                a->who, g->level);
}

/* ---- a game comes and goes ------------------------------------------------------------------------------ */

void bi_play_quit(bi_app_t *a)
{
    a->run = false;
    panel_close(a);
    aos_hal_display_refresh_request(0);
    for (int i = 0; i < 3; i++) a->pb[i].buf = NULL;
    a->state = ST_MENU;
    a->snd_r = a->snd_w;
    a->fb_full = true;
    a->over_flag = false;
}

void bi_play_start(bi_app_t *a, int who, int mode, int drill)
{
    bi_menu_free(a);
    aos_hal_mutex_lock(a->mx);
    bi_game_t *g = a->game;
    a->who = who;
    g->ai[0] = false;
    g->ai[1] = who == WHO_CPU;
    g->level = a->cfg.level;
    g->nplayers = who == WHO_PRACTICE ? 1 : 2;
#if defined(AOS_SIM) || defined(AOS_SIM_BUILTIN)
    /* BI_DEMO=1: the board plays both sides (screenshots) */
    if (getenv("BI_DEMO")) g->ai[0] = g->ai[1] = true;
#endif
    uint32_t seed = (uint32_t)aos_hal_uptime_us() | 1u;
    if (mode == GM_DRILL) {
        g->rnd = seed;
        g->drill = -1;
        bi_game_drill(g, drill);
    } else {
        bi_game_new(g, mode, a->cfg.race, seed);
    }
    bi_style_t st;
    bi_style(&st, a->cfg.wood, a->cfg.cloth);
    bi_mesh_build(a->rd, &g->tab, &st);
    a->view = VIEW_3D;
    cam_goal(a);
    a->cam = a->goal;
    a->cam_full = false;
    a->ai_phase = 0;
    a->ai_t = 0;
    a->power_show = 0;
    a->follow_t = 1;
    a->fast = false;
    a->over_flag = false;
    a->msg_seen = g->msg_gen;
    a->msg_t = 10;
    a->hud_gen++;
    memset(&a->in, 0, sizeof a->in);
    aos_hal_mutex_unlock(a->mx);
    bi_input_reset(a);
    a->flip_ok = aos_hal_display_get_rotation() == 0 && aos_hal_display_back() != NULL;
    a->flips = 0;
    for (int i = 0; i < 3; i++) {
        a->pb[i].buf = NULL;
        a->pb[i].flip = 0;
    }
    a->perf_t0 = 0;
    a->perf_frames = 0;
    a->fb_full = true;
    a->snd_r = a->snd_w;
    bi_hud_update(a, true);
    /* the first frame now, on this thread, for whatever opens over the game */
    aos_hal_mutex_lock(a->mx);
    bi_render_begin(a->rd, &a->cam, 0);
    bi_render_bg(a->rd);
    draw_scene(a, a->rd, true);
    bi_render_end(a->rd, a->fb, BI_SW, a->fb_hash, true);
    a->cam_full = true;
    aos_hal_mutex_unlock(a->mx);
    lv_obj_invalidate(a->canvas);
    aos_hal_display_refresh_request(60);
    a->state = ST_PLAY;
    a->clock_reset = true;
    a->run = true;
    aos_hal_log("billar", "a game: mode %d drill %d, who %d, level %d, %u KB held, %d triangles", mode, drill, who, a->cfg.level,
                (unsigned)(bi_mem_used() / 1024), a->rd->nt);
}

/* ---- LVGL's side --------------------------------------------------------------------------------------------- */

static void sounds_play(bi_app_t *a)
{
    while (a->snd_r != a->snd_w) {
        bi_audio_play(a->snd[a->snd_r & 63], a->snd_vol[a->snd_r & 63]);
        a->snd_r++;
    }
}

static void play_tick(bi_app_t *a)
{
    uint32_t over = aos_ui_overlay() & ~(uint32_t)AOS_UI_OVER_TOAST;
    if (over) {
        const uint32_t PAUSING = AOS_UI_OVER_PANEL | AOS_UI_OVER_SWITCHER | AOS_UI_OVER_GESTURE | AOS_UI_OVER_NOT_FRONT |
                                 AOS_UI_OVER_LOCK;
        if ((over & PAUSING) && !a->panel) pause_show(a);
        play_hold(a);
        return;
    }
    if (a->panel) {
        if (a->panel_kind == PN_PAUSE && aos_pad_pressed(&a->pad, AOS_PAD_B | AOS_PAD_START)) {
            panel_close(a);
            return;
        }
        aos_pad_menu_step(&a->menu, &a->pad);
        return;
    }
    if (!a->run) play_resume(a);
    bi_input_touch(a);
    bi_input_pad(a);
    if (a->button_pause) {
        a->button_pause = false;
        pause_show(a);
        return;
    }
    sounds_play(a);
    bi_hud_update(a, false);
    if (!a->worker_on) {
        aos_hal_mutex_lock(a->mx);
        play_frame(a);
        aos_hal_mutex_unlock(a->mx);
    }
    if (a->frame_seen != a->frame_gen) {
        a->frame_seen = a->frame_gen;
        if (a->canvas && !a->flip_ok) lv_obj_invalidate(a->canvas);
    }
    if (a->over_flag && a->game->mode != GM_DRILL && a->msg_t > 1.6f) {
        a->over_flag = false;
        over_show(a);
    }
}

static void timer_cb(lv_timer_t *tm)
{
    bi_app_t *a = (bi_app_t *)lv_timer_get_user_data(tm);
    aos_pad_update(&a->pad, lv_tick_get());
    if (a->state == ST_PLAY) {
        play_tick(a);
    } else {
        if (a->job_done) {
            a->job_done = 0;
            if (a->canvas) lv_obj_invalidate(a->canvas);
        }
        bi_menu_pad(a);
    }
    bi_audio_pump();
}

/* ---- life cycle ------------------------------------------------------------------------------------------- */

static void *billar_create(aos_app_t *self, lv_obj_t *root)
{
    bi_app_t *a = (bi_app_t *)bi_alloc(sizeof(bi_app_t));
    if (!a) return NULL;
    a->self = self;
    a->root = root;
    a->game = (bi_game_t *)bi_alloc(sizeof(bi_game_t));
    a->work = (bi_game_t *)bi_alloc(sizeof(bi_game_t));
    a->ai = (bi_ai_t *)bi_alloc(sizeof(bi_ai_t));
    a->rd = (bi_render_t *)bi_alloc(sizeof(bi_render_t));
    a->fb = (uint16_t *)bi_alloc((size_t)BI_SW * BI_SH * 2);
    a->fb_hash = (uint32_t *)bi_alloc(sizeof(uint32_t) * BI_NT);
    for (int i = 0; i < 3; i++) a->pb[i].hash = (uint32_t *)bi_alloc(sizeof(uint32_t) * BI_NT);
    a->mx = aos_hal_mutex_create();
    a->in_mx = aos_hal_mutex_create();
    bool ok = a->game && a->work && a->ai && a->rd && a->fb && a->fb_hash && a->pb[0].hash && a->pb[1].hash &&
              a->pb[2].hash && a->mx && a->in_mx && bi_render_init(a->rd);
    lv_obj_set_style_bg_color(root, C(0x0B0C0B), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    cfg_load(&a->cfg);
    if (ok) {
        a->rd->split = split_cb;
        a->canvas = lv_canvas_create(root);
        lv_canvas_set_buffer(a->canvas, a->fb, BI_SW, BI_SH, LV_COLOR_FORMAT_RGB565);
        lv_obj_set_pos(a->canvas, 0, 0);
        lv_obj_remove_flag(a->canvas, LV_OBJ_FLAG_CLICKABLE);
        ok = bi_hud_init(a);
        bi_hud_digits(a);
    }
    if (!ok) {
        aos_hal_log("billar", "out of memory");
        lv_obj_t *l = bi_label(root, _("No hay memoria para el billar"), aos_font_body, 0xFFFFFF);
        lv_obj_center(l);
        a->state = ST_MENU;
        return a;
    }
    bi_audio_set(a->cfg.sfx);
    bi_audio_open();
    a->lo_level = 1;
#if defined(AOS_SIM) || defined(AOS_SIM_BUILTIN)
    /* BI_LO=2: the moving camera always at a quarter (to see it) */
    if (getenv("BI_LO")) {
        a->lo_level = atoi(getenv("BI_LO")) == 2 ? 2 : 1;
        a->lo_forced = true;
    }
#endif
    a->worker_on = aos_hal_worker_start_on("billar", worker_fn, a, WORKER_STACK, 0, 3);
    if (!a->worker_on) {
        a->rd->split = NULL;
        aos_hal_log("billar", "no worker: everything on LVGL's thread, on one core");
    }
    a->state = ST_MENU;
    bi_still(a);
    bi_menu_show(a, SC_TITLE);
    a->timer = lv_timer_create(timer_cb, FRAME_MS, a);
#if defined(AOS_SIM) || defined(AOS_SIM_BUILTIN)
    /* BI_PLAY=<mode> starts a game straight away (scripts): 0 bola 8, 1
     * bola 9, 2 tres bandas, 3 a drill (BI_DRILL), 4 free practice */
    if (getenv("BI_LEVEL")) a->cfg.level = atoi(getenv("BI_LEVEL")) & 3;
    if (getenv("BI_WOOD")) a->cfg.wood = atoi(getenv("BI_WOOD")) % BI_WOODS;
    if (getenv("BI_CLOTH")) a->cfg.cloth = atoi(getenv("BI_CLOTH")) % BI_CLOTHS;
    if (getenv("BI_GUIDE")) a->cfg.guide = atoi(getenv("BI_GUIDE")) % 3;
    if (getenv("BI_PLAY")) {
        while (a->job) aos_hal_sleep_ms(5);
        int m = atoi(getenv("BI_PLAY"));
        int who = getenv("BI_WHO") ? atoi(getenv("BI_WHO")) : (m >= GM_DRILL ? WHO_PRACTICE : WHO_CPU);
        bi_play_start(a, who, m, getenv("BI_DRILL") ? atoi(getenv("BI_DRILL")) : 0);
        if (getenv("BI_VIEW")) a->view = atoi(getenv("BI_VIEW")) & 3;
        if (getenv("BI_POWER")) {
            /* BI_POWER=0.4: the cue pulled back, as if a finger held it (screenshots) */
            a->in.power_on = true;
            a->in.power = (float)atof(getenv("BI_POWER"));
        }
        if (getenv("BI_SPIN") && !getenv("BI_BREAK")) a->game->spin_b = (float)atof(getenv("BI_SPIN"));
        if (getenv("BI_BREAK") && m != GM_DRILL) {
            /* BI_BREAK=<seed>: the break played quietly, then it is player 1's
             * turn with the cue ball where it stopped (screenshots) */
            aos_hal_mutex_lock(a->mx);
            bi_game_t *g = a->game;
            g->rnd = (uint32_t)atoi(getenv("BI_BREAK")) | 1u;
            if (g->in_hand) bi_game_place(g, 0.12f, -g->tab.L / 4 - 0.05f);
            g->aim = atan2f(g->tab.L / 4 - g->sim.b[0].y, -0.01f - g->sim.b[0].x);
            g->sim.quiet = true;
            bi_game_shoot(g, g->tab.vmax * 0.9f);
            bi_sim_run(&g->sim, 40);
            g->sim.quiet = false;
            bi_game_shot_end(g);
            g->cur = 0;
            g->winner = -1;
            g->state = GS_AIM;
            if (!bi_ball_on(g, 0)) {
                g->sim.b[0].st = BS_REST;
                bi_game_place(g, 0, -g->tab.L / 4);
            }
            g->in_hand = false;
            g->msg = NULL;
            if (getenv("BI_AIM")) g->aim = (float)atof(getenv("BI_AIM")) * BI_PI / 180.0f;
            if (getenv("BI_SPIN")) g->spin_b = (float)atof(getenv("BI_SPIN"));
            a->hud_gen++;
            aos_hal_mutex_unlock(a->mx);
        }
    }
#endif
    return a;
}

static void billar_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    bi_app_t *a = (bi_app_t *)inst;
    if (!a) return;
    if (a->timer) lv_timer_delete(a->timer);
    a->timer = NULL;
    a->run = false;
    if (a->worker_on) aos_hal_worker_stop();
    a->worker_on = false;
    if (a->state == ST_PLAY) bi_play_quit(a);
    bi_menu_free(a);
    bi_audio_close();
    bi_hud_free(a);
    if (a->rd) bi_render_free(a->rd);
    for (int i = 0; i < 3; i++) bi_free(a->pb[i].hash);
    bi_free(a->fb_hash);
    bi_free(a->fb);
    bi_free(a->rd);
    bi_free(a->ai);
    bi_free(a->work);
    bi_free(a->game);
    bi_free(a);
    aos_hal_log("billar", "closed, %u KB of its own still held", (unsigned)(bi_mem_used() / 1024));
}

static void billar_show(aos_app_t *self, void *inst)
{
    (void)self;
    bi_app_t *a = (bi_app_t *)inst;
    if (!a) return;
    bi_audio_pause(a->panel != NULL);
    if (a->state == ST_PLAY) bi_hud_update(a, true);
}

static void billar_hide(aos_app_t *self, void *inst)
{
    (void)self;
    bi_app_t *a = (bi_app_t *)inst;
    if (!a) return;
    if (a->state == ST_PLAY) {
        if (!a->panel) pause_show(a);
        play_hold(a);
    }
    bi_audio_pause(true);
}

static bool billar_back(aos_app_t *self, void *inst)
{
    (void)self;
    bi_app_t *a = (bi_app_t *)inst;
    if (!a) return false;
    if (a->state == ST_PLAY) {
        if (a->panel_kind == PN_PAUSE) panel_close(a);
        else if (!a->panel) pause_show(a);
        return true;
    }
    return bi_menu_back(a);
}

static bool billar_button(aos_app_t *self, void *inst, int action)
{
    (void)self;
    bi_app_t *a = (bi_app_t *)inst;
    if (!a || a->state != ST_PLAY || action != AOS_BUTTON_CLICK) return false;
    a->button_pause = true;
    return true;
}

/* the table from above: the rails, the cloth, a pocket in each corner,
 * the cue ball and the 8 */
static const uint8_t BILLAR_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, 0, 0, 72, 104, 14, AIC_C_LIT(0x6B4428), 255),
    AIC_RECT(AIC_CENTER, 0, 0, 56, 88, 6, AIC_C_LIT(0x1F8A46), 255),
    AIC_GRAD(AIC_C_LIT(0x146234), AIC_GRAD_VER),
    AIC_RECT(AIC_CENTER, -27, -43, 13, 13, AIC_CIRCLE, AIC_C_LIT(0x050505), 255),
    AIC_RECT(AIC_CENTER, 27, -43, 13, 13, AIC_CIRCLE, AIC_C_LIT(0x050505), 255),
    AIC_RECT(AIC_CENTER, -27, 43, 13, 13, AIC_CIRCLE, AIC_C_LIT(0x050505), 255),
    AIC_RECT(AIC_CENTER, 27, 43, 13, 13, AIC_CIRCLE, AIC_C_LIT(0x050505), 255),
    AIC_RECT(AIC_CENTER, 6, -14, 17, 17, AIC_CIRCLE, AIC_C_LIT(0x151515), 255),
    AIC_RECT(AIC_CENTER, 6, -14, 8, 8, AIC_CIRCLE, AIC_C_LIT(0xF4F0E4), 255),
    AIC_RECT(AIC_CENTER, -6, 20, 17, 17, AIC_CIRCLE, AIC_C_LIT(0xF4F0E4), 255),
    AIC_END
};

static bool billar_init(aos_app_t *app)
{
    app->desc.id       = "demo.billar";
    app->desc.name     = "Billar";
    app->desc.icon     = LV_SYMBOL_PLAY;
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0x1F8A46;
    app->desc.color_b  = 0x3F2615;
    app->desc.order    = 163;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN | AOS_APP_FLAG_PORTRAIT |
                         AOS_APP_FLAG_NO_SWIPE | AOS_APP_FLAG_LONG_DRAG;
    aos_icon_set_ops(app, BILLAR_ICON, sizeof BILLAR_ICON);
    app->create  = billar_create;
    app->destroy = billar_destroy;
    app->show    = billar_show;
    app->hide    = billar_hide;
    app->back    = billar_back;
    app->button  = billar_button;
    return true;
}

AOS_APP_ENTRY(billar_init);
