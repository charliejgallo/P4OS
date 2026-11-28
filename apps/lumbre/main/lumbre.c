/*
 * P4OS - LUMBRE
 *
 * A turn-based roguelike in high-resolution pixel art. Under a ruined
 * village a well goes down twelve floors to the Ascua, the ember that kept
 * the sun alight, and it is going out. Four heroes go down with the only
 * thing they have: light. What the hero sees is what is lit, by the hero's
 * own light or by the torches, candles, mushrooms and lava of the floor.
 *
 *   - floors made from the run's seed: a crypt, caves of glowing
 *     mushrooms, flooded ruins and a forge, three floors each, and a
 *     guardian at the end of each;
 *   - four heroes with two skills each, fourteen monsters with minds of
 *     their own, four bosses; potions and scrolls unknown until used,
 *     weapons, armour, rings, a bag of twelve;
 *   - death for good, but the embers of the Ascua found on the way are
 *     kept and buy heroes and upgrades at the camp;
 *   - the daily run: the same well for everyone that day.
 *
 * Drawn on the retro canvas at 360x640 (or 640x360) shown x2: every pixel
 * comes from lumbre_p4.pak, made by tools/pack.py from code (nothing
 * painted by hand, nothing borrowed). Words are LVGL over it. The files
 * are listed in lmb.h.
 */
#include "lmb.h"

#include "aos_app.h"
#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* An ember over its coals, on dark iron. */
static const uint8_t LUMBRE_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, 0, 0, 84, 84, 24, AIC_C_LIT(0x1A1214), 255),
    AIC_RECT(AIC_CENTER, 0, 24, 46, 10, 5, AIC_C_LIT(0x5A2418), 255),
    AIC_RECT(AIC_CENTER, 0, 2, 34, 34, 9, AIC_C_LIT(0xE8582A), 255),
    AIC_ROT(450),
    AIC_GRAD(AIC_C_LIT(0xFFB040), AIC_GRAD_VER),
    AIC_RECT(AIC_CENTER, 0, -16, 14, 22, 7, AIC_C_LIT(0xF27A30), 255),
    AIC_RECT(AIC_CENTER, 0, 8, 18, 18, 5, AIC_C_LIT(0xFFE6A0), 255),
    AIC_ROT(450),
    AIC_RECT(AIC_CENTER, 0, 10, 6, 6, 3, AIC_C_LIT(0xFFFFF0), 255),
    AIC_END
};

lmb_app_t *lmb_A;

void lmb_prefs_save(lmb_app_t *a)
{
    lmb_meta_save(a);
}

uint32_t lmb_today(void)
{
    if (!aos_hal_time_is_valid()) return 0;
    struct tm t;
    aos_hal_time_now(&t);
    return (uint32_t)((t.tm_year + 1900) * 10000 + (t.tm_mon + 1) * 100 + t.tm_mday);
}

/* ---- runs and floors ------------------------------------------------------------ */

static void shuffle(uint8_t *v, int n, uint32_t *rs)
{
    for (int i = 0; i < n; i++) v[i] = (uint8_t)i;
    for (int i = n - 1; i > 0; i--) {
        int j = lmb_rnd(rs, i + 1);
        uint8_t t = v[i];
        v[i] = v[j];
        v[j] = t;
    }
}

static int give(lmb_game_t *g, lmb_item_t it)
{
    for (int s = 0; s < LMB_INV; s++)
        if (!g->inv[s].kind) {
            g->inv[s] = it;
            return s;
        }
    return -1;
}

static int potion_of(lmb_game_t *g, int kind)
{
    for (int c = 0; c < PO_N; c++)
        if (g->po_map[c] == kind) return c;
    return 0;
}

void lmb_new_run(lmb_app_t *a, int cls, bool daily)
{
    lmb_game_t *g = a->g;
    memset(g, 0, sizeof *g);
    uint32_t seed;
    if (daily) {
        uint32_t d = lmb_today();
        seed = d * 2654435761u ^ 0xA5C3E1F7u;
        lmb_rng(&seed);
        cls = (int)(seed % CL_N);
        g->daily = 1;
    } else {
        seed = (uint32_t)aos_hal_uptime_us() * 2654435761u ^ 0x13579BDFu;
        lmb_rng(&seed);
    }
#ifdef AOS_SIM_BUILTIN
    if (getenv("LMB_SEED")) seed = (uint32_t)strtoul(getenv("LMB_SEED"), NULL, 0);
#endif
    g->seed = seed;
    g->cls = (uint8_t)cls;
    g->depth = 1;
    g->level = 1;
    const lmb_classdef_t *cd = &lmb_classes[cls];
    bool perks = !daily;
    g->perk_hp = perks ? a->perk_hp : 0;
    g->perk_em = perks ? a->perk_em : 0;
    g->perk_bag = perks ? a->perk_bag : 0;
    g->hpmax0 = (int16_t)(cd->hp + g->perk_hp * 4);
    g->embermax0 = (int16_t)(cd->ember + g->perk_em);
    g->light0 = cd->light;
    g->eq_w = g->eq_a = g->eq_r = -1;
    uint32_t rs = seed ^ 0x9E3779B9u;
    shuffle(g->po_map, PO_N, &rs);
    shuffle(g->sc_map, SC_N, &rs);
    lmb_item_t w = { IK_WEAPON, cd->weapon, 0, 1 }, ar = { IK_ARMOR, cd->armor, 0, 1 };
    g->eq_w = (int8_t)give(g, w);
    g->eq_a = (int8_t)give(g, ar);
    /* a potion of healing, known: the one thing everyone carries down */
    g->po_known[PO_HEAL] = 1;
    lmb_item_t heal = { IK_POTION, (uint8_t)potion_of(g, PO_HEAL), 0, (uint8_t)(1 + (g->perk_bag >= 1)) };
    give(g, heal);
    if (g->perk_bag >= 2) {
        g->sc_known[SC_MAP] = 1;
        uint8_t c = 0;
        for (int k = 0; k < SC_N; k++) if (g->sc_map[k] == SC_MAP) c = (uint8_t)k;
        lmb_item_t sc = { IK_SCROLL, c, 0, 1 };
        give(g, sc);
    }
    if (g->perk_bag >= 3) {
        lmb_item_t rg = { IK_RING, (uint8_t)lmb_rnd(&rs, RG_N), 1, 1 };
        g->eq_r = (int8_t)give(g, rg);
    }
    g->e[0].type = M_HERO;
    g->e[0].alive = 1;
    g->ne = 1;
    g->e[0].hp = g->e[0].hpmax = (int16_t)lmb_hero_hpmax(g);
    g->ember = (int16_t)lmb_hero_embermax(g);
    a->screen = SCR_GAME;
    a->ended = false;
    memset(a->log, 0, sizeof a->log);
    lmb_enter_floor(a);
    lmb_msg(a, 0xFFD080, _("Bajás al pozo. Que no se apague tu luz."));
}

void lmb_show_floor(lmb_app_t *a)
{
    lmb_game_t *g = a->g;
    a->screen = SCR_GAME;
    lmb_panel_close(a);
    memset(a->vis, 0, sizeof a->vis);
    memset(a->fx, 0, sizeof a->fx);
    a->npart = 0;
    a->aiming = 0;
    lmb_path_stop(a);
    a->seq_t = a->anim_until = a->now;
    lmb_build_albedo(a);
    lmb_lights_rebuild(a);
    lmb_update_sight(a);
    lmb_vis_reset(a);
    lmb_ui_build(a);
    lmb_cam_snap(a);
    char sub[64];
    snprintf(sub, sizeof sub, _("Piso %d de %d"), g->depth, LMB_FLOORS);
    lmb_banner(a, _(lmb_theme_names[g->theme]), sub);
    lmb_input_reset(a);
    if (a->g->depth > a->best_depth) {
        a->best_depth = a->g->depth;
        lmb_meta_save(a);
    }
}

void lmb_enter_floor(lmb_app_t *a)
{
    lmb_game_t *g = a->g;
    int hp = g->e[0].hp;
    lmb_ent_t hero = g->e[0];
    lmb_gen_floor(g);
    int8_t x = g->e[0].x, y = g->e[0].y;
    g->e[0] = hero;
    g->e[0].x = x;
    g->e[0].y = y;
    g->e[0].hp = (int16_t)hp;
    g->e[0].poison = g->e[0].burn = 0;
#ifdef AOS_SIM_BUILTIN
    if (getenv("LMB_REVEAL"))
        for (int yy = 0; yy < g->h; yy++)
            for (int xx = 0; xx < g->w; xx++) g->map[yy][xx].fl |= F_SEEN;
#endif
    lmb_show_floor(a);
    lmb_save_run(a);
}

void lmb_to_title(lmb_app_t *a)
{
    lmb_panel_close(a);
    a->screen = SCR_TITLE;
    a->npart = 0;
    if (a->banner) {
        lv_obj_delete(a->banner);
        a->banner = NULL;
    }
    lmb_meta_load(a);
    lmb_ui_build(a);
}

/* the run is over: the camp keeps its embers and records */
static void run_ended(lmb_app_t *a)
{
    lmb_game_t *g = a->g;
    a->ended = true;
    a->shards = (uint16_t)(a->shards + g->shards + g->depth / 2);
    a->runs++;
    if (g->state == 2) a->wins++;
    if (g->depth > a->best_depth) a->best_depth = g->depth;
    if (g->state == 2) {
        /* the last two heroes come to the camp with the winner */
        a->unlocked = 0x0F;
    }
    if (g->daily) {
        uint32_t d = lmb_today();
        uint32_t sc = (uint32_t)lmb_score(g);
        if (a->daily_date != d) {
            a->daily_date = d;
            a->daily_best = sc;
        } else if (sc > a->daily_best) {
            a->daily_best = sc;
        }
    }
    lmb_meta_save(a);
    lmb_delete_run();
    a->have_run = false;
    aos_hal_log(LMB_TAG, "run over | %s | class %d depth %d level %d score %d", g->state == 2 ? "won" : "dead", g->cls,
                g->depth, g->level, lmb_score(g));
}

/* ---- the frame ------------------------------------------------------------------- */

static void step(void *user)
{
    lmb_app_t *a = (lmb_app_t *)user;
    if (a->hidden) return;
    lmb_snd_pump();
    uint32_t over = aos_ui_overlay() & ~(uint32_t)AOS_UI_OVER_TOAST;
    if (over) return;
    a->step_acc += 1000;
    a->now += a->step_acc / LMB_FPS;
    a->step_acc %= LMB_FPS;
    lmb_input_frame(a);
    if (a->screen == SCR_GAME && a->g) {
        lmb_ui_frame(a);
        if (a->g->state && !a->ended) run_ended(a);
    }
    if (a->want_exit) {
        a->want_exit = false;
        aos_ui_back();
    }
}

static void draw(void *user)
{
    lmb_app_t *a = (lmb_app_t *)user;
    if (a->hidden || (aos_ui_overlay() & ~(uint32_t)AOS_UI_OVER_TOAST)) return;
    if (a->screen == SCR_GAME) lmb_frame(a);
    else lmb_title_frame(a);
    a->frames++;
    uint32_t now = lv_tick_get();
    if (now - a->fps_t0 >= 5000) {
        aos_retro_stats_t st;
        aos_retro_stats(&st);
        aos_hal_log(LMB_TAG, "%u.%u fps | draw %u us avg, %u max | refresh %u us | lights %d parts %d",
                    (unsigned)(st.fps10 / 10), (unsigned)(st.fps10 % 10),
                    (unsigned)(a->draw_us / (a->frames ? a->frames : 1)), (unsigned)a->draw_max,
                    (unsigned)st.refresh_us_avg, a->nlights, a->npart);
        a->frames = 0;
        a->draw_us = a->draw_max = 0;
        a->fps_t0 = now;
    }
}

/* ---- life cycle -------------------------------------------------------------------- */

static bool begin_canvas(lmb_app_t *a, lv_obj_t *root)
{
    lv_obj_update_layout(root);
    int w = lv_obj_get_width(root), h = lv_obj_get_height(root);
    a->land = w > h;
    a->cw = w / 2;
    a->ch = h / 2;
    a->r = aos_retro_begin(root, a->cw, a->ch, 2, AOS_RETRO_CENTER);
    if (!a->r) return false;
    aos_retro_set_border(0x000000);
    a->root = root;
    return true;
}

static bool key_cb(uint32_t key, uint8_t mods)
{
    return lmb_input_key(key, mods);
}

static void no_pack(lv_obj_t *root)
{
    lv_obj_t *l = lv_label_create(root);
    lv_label_set_text(l, _("Falta el arte de Lumbre (lumbre_p4.pak). Instalalo desde la Tienda junto con el juego."));
    lv_obj_set_width(l, lv_pct(80));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_font(l, aos_font_body, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(0xF2E8D8), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(l);
}

static void *lmb_create(aos_app_t *self, lv_obj_t *root)
{
    (void)self;
    if (!lmb_pack_load()) {
        no_pack(root);
        return NULL;
    }
    lmb_app_t *a = (lmb_app_t *)lmb_alloc(sizeof *a);
    if (!a) return NULL;
    lmb_A = a;
    a->g = (lmb_game_t *)lmb_alloc(sizeof(lmb_game_t));
    if (!a->g || !begin_canvas(a, root) || !lmb_render_init(a)) {
        aos_hal_log(LMB_TAG, "out of memory");
        aos_retro_end();
        lmb_render_free(a);
        lmb_free(a->g);
        lmb_free(a);
        lmb_A = NULL;
        return NULL;
    }
    a->seed_fx = 0x2468ACE1u;
    a->title_sel = CL_GUARD;
    lmb_meta_load(a);
    lmb_snd_enable(a->sound);
    lmb_snd_open();
    aos_ui_hwkbd_handler(key_cb);
    a->screen = SCR_TITLE;
    lmb_ui_build(a);

#ifdef AOS_SIM_BUILTIN
    /* Shortcuts for the simulator (pictures, tests):
     *   LMB_CLASS=n      starts a run with that hero at once (LMB_DAILY=1: the daily run)
     *   LMB_DEPTH=n      ... on that floor
     *   LMB_SEED=n       ... with that seed
     *   LMB_REVEAL=1     every floor already seen
     *   LMB_BOSS=1       the hero next to the floor's guardian, awake
     *   LMB_SHARDS=n     embers to spend at the camp; LMB_UNLOCK=1 all heroes */
    if (getenv("LMB_SHARDS")) a->shards = (uint16_t)atoi(getenv("LMB_SHARDS"));
    if (getenv("LMB_UNLOCK")) a->unlocked = 0x0F;
    if (getenv("LMB_TITLE")) a->title_sel = atoi(getenv("LMB_TITLE")) % CL_N;
    if (getenv("LMB_CLASS") || getenv("LMB_DAILY")) {
        int cls = getenv("LMB_CLASS") ? atoi(getenv("LMB_CLASS")) % CL_N : 0;
        lmb_new_run(a, cls, getenv("LMB_DAILY") != NULL);
        if (getenv("LMB_DEPTH")) {
            a->g->depth = (uint8_t)lmb_clampi(atoi(getenv("LMB_DEPTH")), 1, LMB_FLOORS);
            a->g->level = (uint8_t)(1 + a->g->depth / 2);
            a->g->hpmax0 = (int16_t)(a->g->hpmax0 + a->g->depth * 4);
            a->g->e[0].hp = (int16_t)lmb_hero_hpmax(a->g);
            lmb_enter_floor(a);
        }
        if (getenv("LMB_NEAR")) {
            /* the hero a few steps from the n-th monster of the floor, in a room */
            lmb_game_t *g = a->g;
            int want = atoi(getenv("LMB_NEAR")), seen = 0;
            for (int i = 1; i < g->ne; i++) {
                lmb_ent_t *e = &g->e[i];
                if (!e->alive || (lmb_mons[e->type].flags & MF_BOSS) || ++seen < want) continue;
                bool done = false;
                for (int r = 3; r >= 2 && !done; r--)
                    for (int dy = -r; dy <= r && !done; dy++)
                        for (int dx = -r; dx <= r && !done; dx++) {
                            int x = e->x + dx, y = e->y + dy;
                            if (lmb_dist(x, y, e->x, e->y) != r || !lmb_walkable(g, x, y, false) || lmb_ent_at(g, x, y) >= 0) continue;
                            if (!(g->map[y][x].fl & F_ROOM) || !lmb_los(g, x, y, e->x, e->y)) continue;
                            g->e[0].x = (int8_t)x;
                            g->e[0].y = (int8_t)y;
                            done = true;
                        }
                if (done) {
                    e->sleep = 0;
                    e->awake = 1;
                    break;
                }
            }
            lmb_show_floor(a);
        }
        if (getenv("LMB_BOSS")) {
            lmb_game_t *g = a->g;
            for (int i = 1; i < g->ne; i++)
                if (lmb_mons[g->e[i].type].flags & MF_BOSS) {
                    for (int r = 2; r < 6; r++) {
                        int x = g->e[i].x - r, y = g->e[i].y + 1;
                        if (lmb_walkable(g, x, y, false) && lmb_ent_at(g, x, y) < 0) {
                            g->e[0].x = (int8_t)x;
                            g->e[0].y = (int8_t)y;
                            break;
                        }
                    }
                    g->e[i].awake = 1;
                    break;
                }
            lmb_show_floor(a);
        }
    }
#endif

    a->fps_t0 = lv_tick_get();
    aos_retro_run(LMB_FPS, step, draw, a);
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log(LMB_TAG, "ready | canvas %dx%d x%d | internal %u, psram %u", a->cw, a->ch, a->r->scale, (unsigned)hi,
                (unsigned)hp);
    return a;
}

static bool lmb_resize(aos_app_t *self, void *inst, lv_obj_t *root)
{
    (void)self;
    lmb_app_t *a = (lmb_app_t *)inst;
    if (!a) return false;
    int kind = a->panel_kind;
    lmb_panel_close(a);
    aos_retro_stop();
    /* the HUD lives on the root: it goes with the canvas and comes back */
    a->touch = a->hud_top = a->hud_bot = a->title_box = a->banner = NULL;
    memset(a->log_lbl, 0, sizeof a->log_lbl);
    aos_retro_end();
    lv_obj_clean(root);
    a->r = NULL;
    if (!begin_canvas(a, root) || !lmb_render_init(a)) return false;
    lmb_ui_build(a);
    if (a->screen == SCR_GAME) {
        lmb_cam_snap(a);
        if (a->g && !a->g->state) lmb_panel_pause(a);
        else if (a->g && a->g->state && kind == PANEL_END) lmb_panel_end(a);
    }
    lmb_input_reset(a);
    aos_retro_run(LMB_FPS, step, draw, a);
    return true;
}

static void lmb_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    lmb_app_t *a = (lmb_app_t *)inst;
    if (!a) {
        lmb_pack_free();
        return;
    }
    aos_retro_stop();
    lmb_save_run(a);
    lmb_meta_save(a);
    aos_ui_hwkbd_handler(NULL);
    aos_retro_end();
    lmb_snd_free();
    lmb_ui_icons_free(a);
    lmb_render_free(a);
    lmb_free(a->g);
    lmb_free(a);
    lmb_A = NULL;
    lmb_pack_free();
}

static void lmb_hide(aos_app_t *self, void *inst)
{
    (void)self;
    lmb_app_t *a = (lmb_app_t *)inst;
    if (!a) return;
    if (a->screen == SCR_GAME && a->g && !a->g->state && !a->panel) lmb_panel_pause(a);
    lmb_save_run(a);
    a->hidden = true;
    lmb_snd_close();
}

static void lmb_show(aos_app_t *self, void *inst)
{
    (void)self;
    lmb_app_t *a = (lmb_app_t *)inst;
    if (!a) return;
    a->hidden = false;
    lmb_snd_open();
    aos_ui_hwkbd_handler(key_cb);
    lmb_input_reset(a);
}

static bool lmb_back(aos_app_t *self, void *inst)
{
    (void)self;
    lmb_app_t *a = (lmb_app_t *)inst;
    if (!a) return false;
    if (a->panel) {
        int kind = a->panel_kind;
        if (kind == PANEL_PAUSE) return false;    /* back again from the pause: leave (the run is kept) */
        lmb_panel_close(a);
        if (kind == PANEL_CAMP || (kind == PANEL_HELP && a->screen != SCR_GAME)) lmb_title_ui(a);
        else if (kind == PANEL_HELP) lmb_panel_pause(a);
        else if (kind == PANEL_END) lmb_to_title(a);
        return true;
    }
    if (a->screen == SCR_GAME) {
        if (a->aiming) {
            lmb_aim_cancel(a);
            return true;
        }
        if (a->g && a->g->state) {
            lmb_to_title(a);
            return true;
        }
        lmb_panel_pause(a);
        return true;
    }
    return false;
}

static bool lmb_init_app(aos_app_t *app)
{
    app->desc.id = "demo.lumbre";
    app->desc.name = "Lumbre";
    app->desc.icon = "L";
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a = 0xE8582A;
    app->desc.color_b = 0x2A1420;
    app->desc.order = 165;
    app->desc.flags = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN;
    aos_icon_set_ops(app, LUMBRE_ICON, sizeof LUMBRE_ICON);
    app->create = lmb_create;
    app->destroy = lmb_destroy;
    app->show = lmb_show;
    app->hide = lmb_hide;
    app->back = lmb_back;
    app->resize = lmb_resize;
    return true;
}

AOS_APP_ENTRY(lmb_init_app);
