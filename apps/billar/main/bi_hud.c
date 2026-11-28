/*
 * BILLAR - the HUD over a game.
 *
 * Its pieces are sprites that LVGL draws, on its own thread, into ARGB
 * buffers of the app through a canvas that is never on the screen: the
 * top bar (the players, their groups or points, whose turn), the message
 * of the last shot, the hint, the spin ball, the cue's slot, the fine aim
 * wheel and the two camera buttons. Each is drawn again only when what it
 * says changes, into its other buffer, and then handed over; the worker
 * composes them over the table (bi_render.c) with what moves on them:
 * the tip's dot on the spin ball and the cue pulled back in its slot.
 *
 * The balls' numbers come from here too: the theme's font drawn once into
 * an atlas the ball shader reads.
 */
#include "bi_app.h"

#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_theme.h"

#include <stdio.h>
#include <string.h>

static lv_layer_t s_layer;

static const uint32_t BALL_RGB[8] = { 0xF4F0E4, 0xF2BE1E, 0x1D4FB8, 0xD42828, 0x5E2D91, 0xF0761C, 0x1C7A3E, 0x7C1C24 };

static bool spr_alloc(bi_spr_t *s, int w, int h)
{
    s->w = w;
    s->h = h;
    s->buf[0] = (uint32_t *)bi_alloc((size_t)w * h * 4);
    s->buf[1] = (uint32_t *)bi_alloc((size_t)w * h * 4);
    s->cur = 0;
    s->ok = false;
    s->s.px = NULL;
    s->s.w = w;
    s->s.h = h;
    return s->buf[0] && s->buf[1];
}

static void spr_begin(bi_app_t *a, bi_spr_t *s)
{
    uint32_t *buf = s->buf[s->cur ^ 1];
    lv_canvas_set_buffer(a->spr_canvas, buf, s->w, s->h, LV_COLOR_FORMAT_ARGB8888);
    lv_canvas_fill_bg(a->spr_canvas, lv_color_black(), LV_OPA_TRANSP);
    lv_canvas_init_layer(a->spr_canvas, &s_layer);
}

static void spr_end(bi_app_t *a, bi_spr_t *s)
{
    lv_canvas_finish_layer(a->spr_canvas, &s_layer);
    s->cur ^= 1;
    aos_hal_mutex_lock(a->in_mx);
    s->s.px = s->buf[s->cur];
    s->s.w = s->w;
    s->s.h = s->h;
    s->s.gen++;
    s->ok = true;
    aos_hal_mutex_unlock(a->in_mx);
}

static void rect(int x0, int y0, int x1, int y1, int rad, uint32_t col, int opa, int border, uint32_t bcol, int bopa)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = rad;
    d.bg_color = lv_color_hex(col);
    d.bg_opa = (lv_opa_t)opa;
    d.border_width = border;
    d.border_color = lv_color_hex(bcol);
    d.border_opa = (lv_opa_t)bopa;
    lv_area_t ar = { x0, y0, x1 - 1, y1 - 1 };
    lv_draw_rect(&s_layer, &d, &ar);
}

static void text(const char *s, const lv_font_t *f, uint32_t col, int x0, int y0, int x1, int y1, lv_text_align_t al)
{
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.font = f;
    d.color = lv_color_hex(col);
    d.text = s;
    d.text_local = 1;
    d.align = al;
    lv_area_t ar = { x0, y0, x1 - 1, y1 - 1 };
    lv_draw_label(&s_layer, &d, &ar);
}

static void line(int x0, int y0, int x1, int y1, int w, uint32_t col, int opa)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.p1.x = x0;
    d.p1.y = y0;
    d.p2.x = x1;
    d.p2.y = y1;
    d.width = w;
    d.color = lv_color_hex(col);
    d.opa = (lv_opa_t)opa;
    d.round_start = d.round_end = 1;
    lv_draw_line(&s_layer, &d);
}

/* a little ball in the top bar: solid filled, stripe as a ring; pocketed, hollow and dim */
static void mini_ball(int cx, int cy, int r, int n, bool gone)
{
    uint32_t c = n == 8 ? 0x161616 : BALL_RGB[n > 8 ? n - 8 : n];
    if (gone) {
        rect(cx - r, cy - r, cx + r + 1, cy + r + 1, LV_RADIUS_CIRCLE, 0x000000, 0, 2, 0x8A8F8C, 120);
        return;
    }
    if (n > 8) rect(cx - r, cy - r, cx + r + 1, cy + r + 1, LV_RADIUS_CIRCLE, 0xF4F0E4, 255, 4, c, 255);
    else rect(cx - r, cy - r, cx + r + 1, cy + r + 1, LV_RADIUS_CIRCLE, c, 255, n == 8 ? 2 : 0, 0xD0D0D0, 200);
}

/* ---- the pieces --------------------------------------------------------------------------------------- */

static void draw_top(bi_app_t *a)
{
    bi_spr_t *s = &a->spr[SPR_TOP];
    const bi_game_t *g = a->game;
    spr_begin(a, s);
    rect(8, 6, 712, 100, 24, 0x000000, 150, 0, 0, 0);
    /* the pause button */
    rect(HUD_PAUSE_X - 34, HUD_PAUSE_Y - 34, HUD_PAUSE_X + 35, HUD_PAUSE_Y + 35, LV_RADIUS_CIRCLE, 0xFFFFFF, 34, 0, 0, 0);
    rect(HUD_PAUSE_X - 11, HUD_PAUSE_Y - 13, HUD_PAUSE_X - 4, HUD_PAUSE_Y + 14, 2, 0xFFFFFF, 235, 0, 0, 0);
    rect(HUD_PAUSE_X + 4, HUD_PAUSE_Y - 13, HUD_PAUSE_X + 11, HUD_PAUSE_Y + 14, 2, 0xFFFFFF, 235, 0, 0, 0);
    char b[96], nm[40];
    const uint32_t acc = aos_theme_accent_rgb();
    if (g->nplayers == 1) {
        rect(100, 12, 706, 94, 18, 0xFFFFFF, 18, 0, 0, 0);
        if (g->mode == GM_DRILL) {
            text(_(bi_drills[g->drill].title), aos_font_body, 0xFFFFFF, 118, 16, 700, 52, LV_TEXT_ALIGN_LEFT);
            snprintf(b, sizeof b, _("Tiro %d de %d, bien %d de %d"), g->drill + 1, BI_DRILLS, g->drill_made, g->drill_tries);
            text(b, aos_font_small, 0xB8C4BE, 118, 56, 700, 90, LV_TEXT_ALIGN_LEFT);
        } else {
            int left = 0;
            for (int i = 1; i < g->sim.n; i++) left += bi_ball_on(g, i);
            text(_("Práctica libre"), aos_font_body, 0xFFFFFF, 118, 16, 700, 52, LV_TEXT_ALIGN_LEFT);
            snprintf(b, sizeof b, _("Quedan %d bolas"), left);
            text(b, aos_font_small, 0xB8C4BE, 118, 56, 700, 90, LV_TEXT_ALIGN_LEFT);
        }
        spr_end(a, s);
        return;
    }
    for (int p = 0; p < 2; p++) {
        int x0 = 100 + p * 306, x1 = x0 + 300;
        bool on = g->cur == p && g->winner < 0;
        if (on) rect(x0, 12, x1, 94, 18, acc, 70, 3, acc, 255);
        else rect(x0, 12, x1, 94, 18, 0xFFFFFF, 16, 0, 0, 0);
        bi_player_name(a, p, nm, sizeof nm);
        text(nm, aos_font_small, on ? 0xFFFFFF : 0xB0B8B4, x0 + 14, 18, x1 - 8, 48, LV_TEXT_ALIGN_LEFT);
        if (g->mode == GM_8BALL) {
            int grp = g->group[p];
            if (grp == GR_OPEN) {
                text(_("Mesa abierta"), aos_font_caption, 0x8E9692, x0 + 14, 56, x1 - 8, 86, LV_TEXT_ALIGN_LEFT);
            } else if (bi_game_left(g, grp) == 0) {
                mini_ball(x0 + 26, 70, 11, 8, !bi_ball_on(g, 8));
                text(_("A la 8"), aos_font_caption, 0xFFFFFF, x0 + 46, 56, x1 - 8, 86, LV_TEXT_ALIGN_LEFT);
            } else {
                for (int k = 0; k < 7; k++) {
                    int n = grp == GR_SOLIDS ? 1 + k : 9 + k;
                    mini_ball(x0 + 26 + k * 34, 70, 12, n, !bi_ball_on(g, n));
                }
            }
        } else if (g->mode == GM_9BALL) {
            if (g->fouls_row[p] > 0) {
                snprintf(b, sizeof b, _("Faltas seguidas: %d"), g->fouls_row[p]);
                text(b, aos_font_caption, 0xFF8A7A, x0 + 14, 56, x1 - 8, 86, LV_TEXT_ALIGN_LEFT);
            }
            if (on) {
                int low = bi_game_lowest(g);
                if (low > 0) {
                    mini_ball(x1 - 34, 52, 22, low, false);
                    snprintf(b, sizeof b, "%d", low);
                    text(b, aos_font_small, low == 8 || low >= 9 ? 0x101010 : 0xFFFFFF, x1 - 56, 38, x1 - 12, 68,
                         LV_TEXT_ALIGN_CENTER);
                }
            }
        } else if (g->mode == GM_CAROM) {
            snprintf(b, sizeof b, "%d", g->score[p]);
            text(b, aos_font_title, 0xFFFFFF, x1 - 110, 34, x1 - 14, 90, LV_TEXT_ALIGN_RIGHT);
            mini_ball(x0 + 26, 70, 12, p == 0 ? 0 : 1, false);
            if (p == 1) rect(x0 + 14, 58, x0 + 39, 83, LV_RADIUS_CIRCLE, 0xF4CC3A, 255, 0, 0, 0);
            snprintf(b, sizeof b, _("a %d"), g->race);
            text(b, aos_font_caption, 0x9AA4A0, x0 + 48, 58, x1 - 110, 86, LV_TEXT_ALIGN_LEFT);
        }
    }
    spr_end(a, s);
}

static int msg_tone(const char *m)
{
    if (!m) return 0;
    if (!strncmp(m, "Falta", 5) || !strncmp(m, "La 8 entró", 10) || !strncmp(m, "Tres faltas", 11) || !strncmp(m, "Casi", 4) ||
        !strncmp(m, "Faltaron", 8))
        return 1;
    if (m[0] == '\xc2' || !strncmp(m, "Lisas", 5) || !strncmp(m, "Rayadas", 7)) return 2;
    return 0;
}

static void draw_msg(bi_app_t *a)
{
    bi_spr_t *s = &a->spr[SPR_MSG];
    const bi_game_t *g = a->game;
    if (!g->msg) return;
    char b[128], nm[40];
    int p = g->cur;
    /* "Lisas para %s" names whoever got them: the shooter, who plays on */
    if (strstr(g->msg, "%s")) snprintf(b, sizeof b, _(g->msg), bi_player_name(a, p, nm, sizeof nm));
    else snprintf(b, sizeof b, _(g->msg), g->msg_ball);
    static const uint32_t TONE[3] = { 0x202826, 0x8A2018, 0x1C6E3E };
    spr_begin(a, s);
    rect(0, 0, s->w, s->h, 20, TONE[msg_tone(g->msg)], 225, 2, 0xFFFFFF, 40);
    text(b, aos_font_body, 0xFFFFFF, 8, 14, s->w - 8, s->h - 6, LV_TEXT_ALIGN_CENTER);
    spr_end(a, s);
}

static void draw_hint(bi_app_t *a)
{
    bi_spr_t *s = &a->spr[SPR_HINT];
    spr_begin(a, s);
    if (a->hint[0]) {
        /* one line, or two for a long one: the box follows the text */
        const lv_font_t *f = aos_font_small;
        int lh = lv_font_get_line_height(f), w = 0;
        for (const char *p = a->hint; *p; p++) w += lh / 2;
        int lines = w > s->w - 120 ? 2 : 1;
        int h = lines * lh + 14;
        rect(40, s->h - h, s->w - 40, s->h, 18, 0x000000, 130, 0, 0, 0);
        text(a->hint, f, 0xE8ECEA, 54, s->h - h + 7, s->w - 54, s->h, LV_TEXT_ALIGN_CENTER);
    }
    spr_end(a, s);
}

static void draw_spin(bi_app_t *a)
{
    bi_spr_t *s = &a->spr[SPR_SPIN];
    int c = s->w / 2, r = HUD_SPIN_R;
    spr_begin(a, s);
    rect(c - r - 6, c - r - 6, c + r + 7, c + r + 7, LV_RADIUS_CIRCLE, 0x000000, 110, 0, 0, 0);
    rect(c - r, c - r, c + r + 1, c + r + 1, LV_RADIUS_CIRCLE, 0xF2EFE6, 245, 2, 0x9A9890, 255);
    rect(c - r + 14, c - r + 10, c + r - 18, c + r - 22, LV_RADIUS_CIRCLE, 0xFFFFFF, 60, 0, 0, 0);
    line(c - r + 10, c, c + r - 10, c, 2, 0x9A9A94, 140);
    line(c, c - r + 10, c, c + r - 10, 2, 0x9A9A94, 140);
    rect(c - r / 2, c - r / 2, c + r / 2 + 1, c + r / 2 + 1, LV_RADIUS_CIRCLE, 0x000000, 0, 2, 0x9A9A94, 110);
    spr_end(a, s);
}

static void draw_power(bi_app_t *a)
{
    bi_spr_t *s = &a->spr[SPR_POWER];
    spr_begin(a, s);
    rect(0, 0, s->w, s->h, 30, 0x000000, 140, 2, 0xFFFFFF, 60);
    for (int k = 1; k < 10; k++) {
        int y = 10 + (s->h - 20) * k / 10;
        line(14, y, s->w - 14, y, 2, 0xFFFFFF, k == 5 ? 90 : 45);
    }
    spr_end(a, s);
}

static void draw_fine(bi_app_t *a)
{
    bi_spr_t *s = &a->spr[SPR_FINE];
    spr_begin(a, s);
    rect(0, 0, s->w, s->h, 22, 0x000000, 120, 2, 0xFFFFFF, 40);
    for (int y = 40; y < s->h - 40; y += 14) line(12, y, s->w - 12, y, 3, 0xFFFFFF, 30 + (y / 14 % 3) * 20);
    /* arrows */
    line(s->w / 2 - 10, 26, s->w / 2, 14, 3, 0xFFFFFF, 160);
    line(s->w / 2 + 10, 26, s->w / 2, 14, 3, 0xFFFFFF, 160);
    line(s->w / 2 - 10, s->h - 26, s->w / 2, s->h - 14, 3, 0xFFFFFF, 160);
    line(s->w / 2 + 10, s->h - 26, s->w / 2, s->h - 14, 3, 0xFFFFFF, 160);
    spr_end(a, s);
}

static void draw_button(bi_app_t *a, int which, const char *label, bool on)
{
    bi_spr_t *s = &a->spr[which];
    const uint32_t acc = aos_theme_accent_rgb();
    spr_begin(a, s);
    rect(0, 0, s->w, s->h, 22, on ? acc : 0x000000, on ? 200 : 140, 2, on ? acc : 0xFFFFFF, on ? 255 : 60);
    text(label, aos_font_small, 0xFFFFFF, 4, (s->h - 28) / 2, s->w - 4, s->h, LV_TEXT_ALIGN_CENTER);
    spr_end(a, s);
}

/* ---- life ---------------------------------------------------------------------------------------------- */

bool bi_hud_init(bi_app_t *a)
{
    a->spr_canvas = lv_canvas_create(a->root);
    lv_obj_add_flag(a->spr_canvas, LV_OBJ_FLAG_HIDDEN);
    static const int SZ[SPR_N][2] = {
        [SPR_TOP] = { 720, 104 },   [SPR_MSG] = { 640, 64 },  [SPR_HINT] = { 720, 80 },
        [SPR_SPIN] = { 156, 156 },  [SPR_POWER] = { HUD_POW_W, HUD_POW_H },
        [SPR_FINE] = { HUD_FINE_W, HUD_FINE_H }, [SPR_VIEW] = { HUD_BTN_W, HUD_BTN_H },
        [SPR_BEHIND] = { HUD_BTN_W, HUD_BTN_H },
    };
    for (int i = 0; i < SPR_N; i++) {
        if (!spr_alloc(&a->spr[i], SZ[i][0], SZ[i][1])) return false;
    }
    draw_spin(a);
    draw_power(a);
    draw_fine(a);
    a->view_shown = a->behind_shown = -1;
    a->hud_ready = true;
    return true;
}

void bi_hud_free(bi_app_t *a)
{
    for (int i = 0; i < SPR_N; i++) {
        bi_free(a->spr[i].buf[0]);
        bi_free(a->spr[i].buf[1]);
        memset(&a->spr[i], 0, sizeof a->spr[i]);
    }
    a->hud_ready = false;
}

void bi_hud_digits(bi_app_t *a)
{
    uint32_t *tmp = (uint32_t *)bi_alloc(BI_DG * BI_DG * 4);
    if (!tmp || !a->rd || !a->rd->digits) {
        bi_free(tmp);
        return;
    }
    char b[4];
    for (int n = 1; n <= 15; n++) {
        lv_canvas_set_buffer(a->spr_canvas, tmp, BI_DG, BI_DG, LV_COLOR_FORMAT_ARGB8888);
        lv_canvas_fill_bg(a->spr_canvas, lv_color_black(), LV_OPA_TRANSP);
        lv_canvas_init_layer(a->spr_canvas, &s_layer);
        snprintf(b, sizeof b, "%d", n);
        const lv_font_t *f = &aos_inter_28;
        int lh = lv_font_get_line_height(f);
        int y0 = (BI_DG - lh) / 2 + 1;
        /* twice, a pixel apart: a bolder figure */
        text(b, f, 0xFFFFFF, 0, y0, BI_DG, y0 + lh, LV_TEXT_ALIGN_CENTER);
        text(b, f, 0xFFFFFF, 1, y0, BI_DG + 1, y0 + lh, LV_TEXT_ALIGN_CENTER);
        lv_canvas_finish_layer(a->spr_canvas, &s_layer);
        uint8_t *d = a->rd->digits + n * BI_DG * BI_DG;
        for (int i = 0; i < BI_DG * BI_DG; i++) d[i] = (uint8_t)(tmp[i] >> 24);
    }
    bi_free(tmp);
}

/* the hint under the table: what to do now */
static void hint_text(bi_app_t *a, char *b, size_t n)
{
    const bi_game_t *g = a->game;
    char nm[40];
    b[0] = 0;
    if (g->state == GS_SHOT) {
        snprintf(b, n, "%s", a->fast ? _("Más rápido") : _("Tocá la mesa para apurar"));
    } else if (g->state == GS_AIM) {
        if (g->ai[g->cur]) {
            snprintf(b, n, "%s", a->ai_phase <= 1 ? _("La placa piensa...") : _("Tira la placa"));
        } else if (g->in_hand) {
            snprintf(b, n, "%s", g->kitchen ? _("Bola en mano detrás de la línea: arrastrá la blanca") : _("Bola en mano: arrastrá la blanca"));
        } else if (g->breakshot) {
            snprintf(b, n, "%s", _("Saque: tirá fuerte a la punta"));
        } else if (a->who == WHO_TWO) {
            snprintf(b, n, _("Tira %s"), bi_player_name(a, g->cur, nm, sizeof nm));
        } else if (g->mode == GM_DRILL) {
            snprintf(b, n, "%s", _(bi_drills[g->drill].hint));
        }
    }
}

void bi_hud_update(bi_app_t *a, bool force)
{
    if (!a->hud_ready) return;
    const bi_game_t *g = a->game;
    /* the top bar: whose turn, groups, balls left, points */
    uint32_t key = a->hud_gen * 2654435761u ^ (uint32_t)g->cur * 77u ^ (uint32_t)g->score[0] * 131u ^ (uint32_t)g->score[1] * 7919u;
    key ^= (uint32_t)g->group[0] << 20 ^ (uint32_t)g->group[1] << 22 ^ (uint32_t)g->turn_gen << 8 ^ (uint32_t)a->who << 28;
    for (int i = 0; i < g->sim.n; i++) key ^= (uint32_t)bi_ball_on(g, i) << (i + 4);
    key ^= (uint32_t)g->drill_tries << 12 ^ (uint32_t)g->drill * 3u;
    if (force || key != a->top_seen || !a->spr[SPR_TOP].ok) {
        a->top_seen = key;
        draw_top(a);
    }
    if (force || g->msg_gen != a->msg_seen_hud) {
        a->msg_seen_hud = g->msg_gen;
        draw_msg(a);
    }
    char h[96];
    hint_text(a, h, sizeof h);
    if (force || strcmp(h, a->hint) || !a->spr[SPR_HINT].ok) {
        snprintf(a->hint, sizeof a->hint, "%s", h);
        draw_hint(a);
    }
    int v = a->view == VIEW_TOP ? 1 : 0;
    if (force || v != a->view_shown) {
        a->view_shown = v;
        draw_button(a, SPR_VIEW, v ? _("3D") : _("Arriba"), false);
    }
    int bh = a->view == VIEW_BEHIND ? 1 : 0;
    if (force || bh != a->behind_shown) {
        a->behind_shown = bh;
        draw_button(a, SPR_BEHIND, _("Detrás"), bh != 0);
    }
}

/* ---- the worker: the HUD into the frame ---------------------------------------------------------------- */

static uint32_t mixc(uint32_t a, uint32_t b, float k)
{
    int r = (int)((float)((a >> 16) & 255) + ((float)((b >> 16) & 255) - (float)((a >> 16) & 255)) * k);
    int g = (int)((float)((a >> 8) & 255) + ((float)((b >> 8) & 255) - (float)((a >> 8) & 255)) * k);
    int bb = (int)((float)(a & 255) + ((float)(b & 255) - (float)(a & 255)) * k);
    return (uint32_t)((r << 16) | (g << 8) | bb);
}

void bi_hud_draw(bi_app_t *a, bi_render_t *r)
{
    if (!a->hud_ready) return;
    const bi_game_t *g = a->game;
    bi_spr_t *sp = a->spr;
    if (sp[SPR_TOP].ok) bi_render_sprite(r, &sp[SPR_TOP].s, 0, 0, 255);
    if (g->msg && sp[SPR_MSG].ok && a->msg_t < 3.4f) {
        float k = a->msg_t < 0.15f ? a->msg_t / 0.15f : a->msg_t > 2.8f ? (3.4f - a->msg_t) / 0.6f : 1.0f;
        bi_render_sprite(r, &sp[SPR_MSG].s, (BI_SW - sp[SPR_MSG].w) / 2, HUD_MSG_Y, (uint8_t)(bi_clampf(k, 0, 1) * 255));
    }
    if (a->hint[0] && sp[SPR_HINT].ok) bi_render_sprite(r, &sp[SPR_HINT].s, 0, HUD_HINT_Y - sp[SPR_HINT].h, 255);
    bool human = g->state == GS_AIM && !g->ai[g->cur];
    if (sp[SPR_VIEW].ok) bi_render_sprite(r, &sp[SPR_VIEW].s, HUD_VIEW_X, HUD_BTN_Y, 255);
    if (sp[SPR_BEHIND].ok) bi_render_sprite(r, &sp[SPR_BEHIND].s, HUD_BEH_X, HUD_BTN_Y, 255);
    if (g->state == GS_AIM) {
        int sx = HUD_SPIN_X - sp[SPR_SPIN].w / 2, sy = HUD_SPIN_Y - sp[SPR_SPIN].h / 2;
        if (sp[SPR_SPIN].ok) bi_render_sprite(r, &sp[SPR_SPIN].s, sx, sy, human ? 255 : 150);
        float dx = (float)HUD_SPIN_X + g->spin_a * 2.0f * (float)HUD_SPIN_R;
        float dy = (float)HUD_SPIN_Y - g->spin_b * 2.0f * (float)HUD_SPIN_R;
        bi_render_disc(r, dx, dy, 11, 0xD42020, 255);
        if (sp[SPR_POWER].ok) bi_render_sprite(r, &sp[SPR_POWER].s, HUD_POW_X, HUD_POW_Y, 255);
        float p = bi_clampf(a->power_show, 0, 1);
        if (p > 0.004f) {
            int y1 = HUD_POW_Y + 10 + (int)((float)(HUD_POW_H - 20) * p);
            uint32_t col = p < 0.5f ? mixc(0x3AD06A, 0xF2D23A, p * 2) : mixc(0xF2D23A, 0xE8443A, (p - 0.5f) * 2);
            bi_render_fill(r, HUD_POW_X + 10, HUD_POW_Y + 10, HUD_POW_X + HUD_POW_W - 10, y1, 20, col, 215);
        }
        int my = HUD_POW_Y + 10 + (int)((float)(HUD_POW_H - 20) * p);
        bi_render_fill(r, HUD_POW_X + 4, my - 5, HUD_POW_X + HUD_POW_W - 4, my + 5, 5, 0xFFFFFF, 235);
        if (human && sp[SPR_FINE].ok) bi_render_sprite(r, &sp[SPR_FINE].s, HUD_FINE_X, HUD_FINE_Y, 255);
    }
}
