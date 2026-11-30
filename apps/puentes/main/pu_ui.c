/*
 * PUENTES - the screens: the title, the levels, the builder's and the
 * test's bars, the verdict. LVGL widgets over the canvas.
 */
#include "pu_app.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const MAT_NAME[PU_MATS] = {
    N_("Calzada"), N_("Madera"), N_("Acero"), N_("Tirante"), N_("Hidráulico"),
};

/* --------------------------------------------------------------------------
 * Small things
 * -------------------------------------------------------------------------- */

static void money(char *out, size_t n, int32_t v)
{
    char d[16];
    snprintf(d, sizeof d, "%ld", (long)(v < 0 ? -v : v));
    int len = (int)strlen(d), o = 0;
    if (o < (int)n - 1) out[o++] = '$';
    if (o < (int)n - 1) out[o++] = ' ';
    for (int i = 0; i < len && o < (int)n - 1; i++) {
        out[o++] = d[i];
        int left = len - 1 - i;
        if (left > 0 && left % 3 == 0 && o < (int)n - 1) out[o++] = ' ';
    }
    out[o] = 0;
}

static lv_obj_t *label(lv_obj_t *parent, const char *txt, const lv_font_t *f, uint32_t rgb)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(rgb), 0);
    return l;
}

static lv_obj_t *panel(lv_obj_t *parent, int x, int y, int w, int h, int r, int opa)
{
    lv_obj_t *p = lv_obj_create(parent);
    lv_obj_remove_style_all(p);
    lv_obj_set_pos(p, x, y);
    lv_obj_set_size(p, w, h);
    lv_obj_set_style_bg_color(p, lv_color_hex(0x121A24), 0);
    lv_obj_set_style_bg_opa(p, (lv_opa_t)opa, 0);
    lv_obj_set_style_radius(p, r, 0);
    lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return p;
}

static void click_snd(lv_event_t *e)
{
    (void)e;
    pu_snd_play(PU_SND_CLICK, 0);
}

lv_obj_t *pui_button(lv_obj_t *parent, const char *txt, uint32_t rgb, int w, int h, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_bg_color(b, lv_color_hex(rgb), 0);
    lv_obj_set_style_bg_grad_color(b, lv_color_hex(pu_shade(rgb, 0.72f)), 0);
    lv_obj_set_style_bg_grad_dir(b, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(b, h / 2 < 22 ? h / 2 : 22, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_border_width(b, 0, 0);
    lv_obj_set_style_pad_all(b, 4, 0);
    lv_obj_t *l = label(b, txt, aos_font_body, 0xFFFFFF);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(l, w - 12);
    lv_obj_center(l);
    lv_obj_add_event_cb(b, click_snd, LV_EVENT_CLICKED, NULL);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    return b;
}

static void btn_text(lv_obj_t *b, const char *txt)
{
    if (b) lv_label_set_text(lv_obj_get_child(b, 0), txt);
}

static void btn_on(lv_obj_t *b, bool on)
{
    if (!b) return;
    lv_obj_set_style_border_width(b, on ? 4 : 0, 0);
}

static void menu_set(app_t *a, lv_obj_t **items, int n, int sel)
{
    if (n > AOS_PAD_MENU_MAX) n = AOS_PAD_MENU_MAX;
    for (int i = 0; i < n; i++) a->menu_items[i] = items[i];
    a->n_menu = n;
    aos_pad_menu_set(&a->pmenu, items, n, sel);
}

/* --------------------------------------------------------------------------
 * The stars, drawn here into two pictures of each kind
 * -------------------------------------------------------------------------- */

static lv_image_dsc_t s_star[2][2];     /* [small, big][off, on] */
static uint32_t *s_star_px[2][2];

static bool in_star(float x, float y, float r)
{
    float xy[20];
    for (int i = 0; i < 10; i++) {
        float ang = -1.5707963f + i * 0.6283185f;
        float rr = (i & 1) ? r * 0.46f : r;
        xy[2 * i] = cosf(ang) * rr;
        xy[2 * i + 1] = sinf(ang) * rr;
    }
    bool in = false;
    for (int i = 0, j = 9; i < 10; j = i++) {
        if ((xy[2 * i + 1] > y) != (xy[2 * j + 1] > y)) {
            float xc = xy[2 * j] + (y - xy[2 * j + 1]) * (xy[2 * i] - xy[2 * j]) / (xy[2 * i + 1] - xy[2 * j + 1]);
            if (x < xc) in = !in;
        }
    }
    return in;
}

void pui_stars_init(void)
{
    if (s_star_px[0][0]) return;
    static const int SZ[2] = { 40, 84 };
    for (int s = 0; s < 2; s++) {
        int n = SZ[s];
        for (int on = 0; on < 2; on++) {
            uint32_t *px = (uint32_t *)pu_alloc((size_t)n * n * 4);
            if (!px) return;
            float r = n * 0.47f, c = n * 0.5f;
            for (int y = 0; y < n; y++) {
                for (int x = 0; x < n; x++) {
                    int cov = 0, inner = 0;
                    for (int sy = 0; sy < 4; sy++) {
                        for (int sx = 0; sx < 4; sx++) {
                            float fx = x + (sx + 0.5f) / 4 - c, fy = y + (sy + 0.5f) / 4 - c;
                            cov += in_star(fx, fy, r);
                            inner += in_star(fx, fy + r * 0.03f, r * 0.8f);
                        }
                    }
                    uint32_t col;
                    if (on) {
                        float k = 1.0f - (float)y / n * 0.35f;
                        col = inner > 8 ? pu_shade(0xFFD23A, k) : pu_shade(0xD88A10, k);
                    } else {
                        col = inner > 8 ? 0x3A3F4A : 0x22262E;
                    }
                    int alpha = cov * 255 / 16;
                    if (!on) alpha = alpha * 200 / 255;
                    px[y * n + x] = (uint32_t)alpha << 24 | col;
                }
            }
            lv_image_dsc_t *d = &s_star[s][on];
            memset(d, 0, sizeof *d);
            d->header.magic = LV_IMAGE_HEADER_MAGIC;
            d->header.cf = LV_COLOR_FORMAT_ARGB8888;
            d->header.w = (uint32_t)n;
            d->header.h = (uint32_t)n;
            d->header.stride = (uint32_t)n * 4;
            d->data = (const uint8_t *)px;
            d->data_size = (uint32_t)n * n * 4;
            s_star_px[s][on] = px;
        }
    }
}

void pui_free(void)
{
    for (int s = 0; s < 2; s++) {
        for (int on = 0; on < 2; on++) {
            pu_free(s_star_px[s][on]);
            s_star_px[s][on] = NULL;
        }
    }
}

static void stars_row(lv_obj_t *parent, int n, bool big, int x, int y, int gap)
{
    if (!s_star_px[0][0]) return;
    int sz = big ? 84 : 40;
    for (int i = 0; i < 3; i++) {
        lv_obj_t *im = lv_image_create(parent);
        lv_image_set_src(im, &s_star[big][i < n]);
        lv_obj_set_pos(im, x + i * (sz + gap), y);
    }
}

/* --------------------------------------------------------------------------
 * The bars and the screens
 * -------------------------------------------------------------------------- */

static lv_obj_t *new_ui(app_t *a)
{
    if (a->ui) lv_obj_delete(a->ui);
    a->ui = lv_obj_create(a->root);
    lv_obj_remove_style_all(a->ui);
    lv_obj_set_size(a->ui, a->W, a->H);
    lv_obj_remove_flag(a->ui, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    a->panel = NULL;
    a->l_cost = a->l_title = a->l_status = a->l_len = a->l_speed = a->l_legend = NULL;
    for (int i = 0; i < PU_MATS; i++) a->b_mat[i] = NULL;
    a->b_del = a->b_grid = a->b_test = a->b_undo = a->b_speed = a->b_stress = a->b_follow = a->b_edit = NULL;
    a->n_menu = 0;
    aos_pad_menu_clear(&a->pmenu);
    return a->ui;
}

/* ---- the title ---- */

static void play_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    pui_screen(a, SC_LEVELS);
}

static void sound_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    a->save.sound = !a->save.sound;
    pu_snd_enable(a->save.sound);
    btn_text(lv_event_get_target_obj(e), a->save.sound ? _("Sonido: sí") : _("Sonido: no"));
    pus_store(&a->save);
}

static void help_close_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    pui_screen(a, SC_TITLE);
}

static void help_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    lv_obj_t *ui = new_ui(a);
    int w = a->W - 60, h = a->H > a->W ? a->H - 260 : a->H - 80;
    lv_obj_t *p = panel(ui, 30, (a->H - h) / 2, w, h, 28, 235);
    lv_obj_t *t = label(p, _("Cómo se juega"), aos_font_title, 0xFFD23A);
    lv_obj_set_pos(t, 30, 24);
    lv_obj_t *l = label(p,
                        _("Arrastrá desde un anclaje o un nudo para tender una viga y soltá en un punto de la grilla, "
                          "dentro del largo que permite el material.\n\n"
                          "La calzada es por donde ruedan los vehículos. Madera y acero arman los triángulos "
                          "que la sostienen; el tirante, un cable, sólo tira, y el hidráulico se acorta mientras pasa un barco.\n\n"
                          "Con Probar cruzan los vehículos. En la vista de fuerzas, lo estirado va de amarillo a "
                          "rojo y lo comprimido de celeste a azul: lo que llega al límite se rompe.\n\n"
                          "Gastá poco para ganar estrellas. Dos dedos acercan y mueven la vista."),
                        aos_font_small, 0xE8ECF0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(l, w - 60);
    lv_obj_set_pos(l, 30, 90);
    lv_obj_t *b = pui_button(p, _("Entendido"), 0x2F8F4E, 280, 76, help_close_cb, a);
    lv_obj_align(b, LV_ALIGN_BOTTOM_MID, 0, -24);
    lv_obj_t *it[] = { b };
    menu_set(a, it, 1, 0);
}

static void title(app_t *a)
{
    lv_obj_t *ui = new_ui(a);
    bool land = a->W > a->H;
    int ty = land ? 40 : 120;
    lv_obj_t *back = panel(ui, 0, 0, land ? 640 : a->W - 80, 190, 36, 120);
    lv_obj_align(back, LV_ALIGN_TOP_MID, 0, ty - 16);
    lv_obj_t *sh = label(ui, _("Puentes"), aos_font_huge, 0x10202C);
    lv_obj_t *t = label(ui, _("Puentes"), aos_font_huge, 0xFFFFFF);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, ty);
    lv_obj_align(sh, LV_ALIGN_TOP_MID, 4, ty + 4);
    lv_obj_t *s = label(ui, _("Armá el puente. Que pasen todos."), aos_font_body, 0xFFFFFF);
    lv_obj_align(s, LV_ALIGN_TOP_MID, 0, ty + 92);
    int nstars = 0;
    for (int i = 0; i < PU_LEVELS; i++) nstars += a->save.stars[i];
    char buf[64];
    snprintf(buf, sizeof buf, _("%d de %d estrellas"), nstars, PU_LEVELS * 3);
    lv_obj_t *st = label(ui, buf, aos_font_small, 0xFFE9A0);
    lv_obj_align(st, LV_ALIGN_TOP_MID, 0, ty + 136);
    int bw = land ? 300 : 420, bh = land ? 76 : 92;
    lv_obj_t *b1 = pui_button(ui, _("Jugar"), 0xE8792A, bw, bh, play_cb, a);
    lv_obj_t *b2 = pui_button(ui, _("Cómo se juega"), 0x2E4A66, bw, bh - 10, help_cb, a);
    lv_obj_t *b3 = pui_button(ui, a->save.sound ? _("Sonido: sí") : _("Sonido: no"), 0x2E4A66, bw, bh - 10, sound_cb, a);
    if (land) {
        lv_obj_align(b1, LV_ALIGN_BOTTOM_MID, -bw - 20, -30);
        lv_obj_align(b2, LV_ALIGN_BOTTOM_MID, 0, -35);
        lv_obj_align(b3, LV_ALIGN_BOTTOM_MID, bw + 20, -35);
    } else {
        lv_obj_align(b1, LV_ALIGN_BOTTOM_MID, 0, -250);
        lv_obj_align(b2, LV_ALIGN_BOTTOM_MID, 0, -150);
        lv_obj_align(b3, LV_ALIGN_BOTTOM_MID, 0, -60);
    }
    lv_obj_t *it[] = { b1, b2, b3 };
    menu_set(a, it, 3, 0);
}

/* ---- the levels ---- */

static void world_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    intptr_t d = (intptr_t)lv_obj_get_user_data(lv_event_get_target_obj(e));
    a->save.world = (uint8_t)((a->save.world + PU_WORLDS + d) % PU_WORLDS);
    pui_screen(a, SC_LEVELS);
}

static void back_title_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    pui_screen(a, SC_TITLE);
}

static void level_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    int lv = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_target_obj(e));
    if (!pus_unlocked(&a->save, lv)) {
        pu_snd_play(PU_SND_BAD, 0);
        aos_ui_toast(lv % PU_PER_WORLD == 0 ? _("Pasá cuatro niveles del lugar anterior") : _("Pasá el nivel anterior"),
                     1800);
        return;
    }
    pua_test_stop(a);
    pua_level_open(a, lv);
    pua_cam_fit(a);
    pui_screen(a, SC_EDIT);
}

static void levels(app_t *a)
{
    lv_obj_t *ui = new_ui(a);
    bool land = a->W > a->H;
    int w = a->save.world % PU_WORLDS;
    /* the place behind: its first level, empty */
    pua_test_stop(a);
    pua_level_open(a, w * PU_PER_WORLD);
    pu_design_init(&a->des, &a->ter);
    pua_sim_lock(a);
    pu_sim_build(a->sim, a->L, &a->des);
    a->sim->nveh = 0;
    pua_sim_unlock(a);
    a->demo = false;
    pua_cam_fit(a);
    lv_obj_t *bar = panel(ui, 0, 0, a->W, a->top_h, 0, 190);
    lv_obj_t *back = pui_button(bar, LV_SYMBOL_LEFT, 0x2E4A66, 84, 72, back_title_cb, a);
    lv_obj_align(back, LV_ALIGN_LEFT_MID, 16, 0);
    lv_obj_t *prev = pui_button(bar, LV_SYMBOL_PREV, 0x2E4A66, 84, 72, world_cb, a);
    lv_obj_set_user_data(prev, (void *)(intptr_t)-1);
    lv_obj_t *next = pui_button(bar, LV_SYMBOL_NEXT, 0x2E4A66, 84, 72, world_cb, a);
    lv_obj_set_user_data(next, (void *)(intptr_t)1);
    lv_obj_align(next, LV_ALIGN_RIGHT_MID, -16, 0);
    lv_obj_align(prev, LV_ALIGN_RIGHT_MID, -112, 0);
    char buf[64];
    snprintf(buf, sizeof buf, "%d. %s", w + 1, _(PU_WORLD_NAME[w]));
    lv_obj_t *t = label(bar, buf, aos_font_title, 0xFFFFFF);
    lv_obj_align(t, LV_ALIGN_LEFT_MID, 118, 0);
    int cols = land ? 3 : 2, rows = PU_PER_WORLD / cols;
    int gap = 22;
    int y0 = a->top_h + (land ? 18 : 40);
    int cw = (a->W - gap * (cols + 1)) / cols;
    int avail = a->H - y0 - (land ? 20 : 120);
    int ch = (avail - gap * (rows - 1)) / rows;
    if (ch > 260) ch = 260;
    lv_obj_t *items[PU_PER_WORLD + 3];
    int n = 0;
    for (int i = 0; i < PU_PER_WORLD; i++) {
        int lv = w * PU_PER_WORLD + i;
        const pu_level_t *L = &PU_LEVEL[lv];
        bool open = pus_unlocked(&a->save, lv);
        int cx = gap + (i % cols) * (cw + gap), cy = y0 + (i / cols) * (ch + gap);
        lv_obj_t *c = lv_button_create(ui);
        lv_obj_set_pos(c, cx, cy);
        lv_obj_set_size(c, cw, ch);
        lv_obj_set_style_radius(c, 24, 0);
        lv_obj_set_style_bg_color(c, lv_color_hex(0x121A24), 0);
        lv_obj_set_style_bg_opa(c, open ? 215 : 150, 0);
        lv_obj_set_style_shadow_width(c, 0, 0);
        lv_obj_set_style_border_color(c, lv_color_hex(pu_world_rgb(w)), 0);
        lv_obj_set_style_border_width(c, a->save.best[lv] > 0 ? 3 : 0, 0);
        lv_obj_set_style_pad_all(c, 0, 0);
        lv_obj_set_user_data(c, (void *)(intptr_t)lv);
        lv_obj_add_event_cb(c, click_snd, LV_EVENT_CLICKED, NULL);
        lv_obj_add_event_cb(c, level_cb, LV_EVENT_CLICKED, a);
        snprintf(buf, sizeof buf, "%d-%d", w + 1, i + 1);
        lv_obj_t *num = label(c, buf, aos_font_title, open ? 0xFFD23A : 0x7A808A);
        lv_obj_set_pos(num, 22, 16);
        lv_obj_t *nm = label(c, _(L->name), aos_font_body, open ? 0xFFFFFF : 0x8A909A);
        lv_label_set_long_mode(nm, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_size(nm, cw - 40, lv_font_get_line_height(aos_font_body));
        lv_obj_set_pos(nm, 22, 66);
        if (open) {
            stars_row(c, a->save.stars[lv], false, 20, ch - 100, 6);
            if (a->save.best[lv] > 0) {
                char m[24];
                money(m, sizeof m, a->save.best[lv]);
                lv_obj_t *b = label(c, m, aos_font_small, 0xB8E8B0);
                lv_obj_set_pos(b, 22, ch - 48);
            } else {
                char m[24], s[48];
                money(m, sizeof m, L->budget);
                snprintf(s, sizeof s, _("Presupuesto %s"), m);
                lv_obj_t *b = label(c, s, aos_font_small, 0xC8CCD4);
                lv_obj_set_pos(b, 22, ch - 48);
            }
        } else {
            lv_obj_t *lk = label(c, LV_SYMBOL_EYE_CLOSE, aos_font_title, 0x7A808A);
            lv_obj_set_pos(lk, 22, ch - 70);
        }
        items[n++] = c;
    }
    items[n++] = back;
    items[n++] = prev;
    items[n++] = next;
    int sel = 0;
    for (int i = 0; i < PU_PER_WORLD; i++) {
        if (pus_unlocked(&a->save, w * PU_PER_WORLD + i)) sel = i;
    }
    menu_set(a, items, n, sel);
}

/* ---- the builder ---- */

static void mat_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    a->mat = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_target_obj(e));
    a->del_mode = false;
    pui_edit_refresh(a);
}

static void del_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    a->del_mode = !a->del_mode;
    pui_edit_refresh(a);
}

static void grid_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    a->save.fine = !a->save.fine;
    pui_edit_refresh(a);
    pua_redraw(a, true);
}

static void undo_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    pin_undo(a);
}

static void test_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    if (a->des.nb == 0) {
        pu_snd_play(PU_SND_BAD, 0);
        aos_ui_toast(_("Primero armá un puente"), 1500);
        return;
    }
    pua_test_start(a);
    pui_screen(a, SC_TEST);
}

static void to_levels_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    pus_design_store(a->level, &a->des);
    pui_screen(a, SC_LEVELS);
}

static void clear_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    if (a->des.nb == 0) return;
    pin_undo_push(a);
    pu_design_init(&a->des, &a->ter);
    pu_snd_play(PU_SND_DELETE, 0);
    pui_edit_refresh(a);
    pua_redraw(a, false);
}

static lv_obj_t *top_bar(app_t *a, lv_obj_t *ui, lv_event_cb_t back_cb, const char *back_txt)
{
    lv_obj_t *bar = panel(ui, 0, 0, a->W, a->top_h, 0, 185);
    lv_obj_add_flag(bar, LV_OBJ_FLAG_CLICKABLE);    /* no beams under the bar */
    lv_obj_t *back = pui_button(bar, back_txt, 0x2E4A66, back_txt[0] == (char)0xEF ? 84 : 170, 72, back_cb, a);
    lv_obj_align(back, LV_ALIGN_LEFT_MID, 14, 0);
    lv_obj_set_user_data(bar, back);
    return bar;
}

static void edit(app_t *a)
{
    lv_obj_t *ui = new_ui(a);
    bool land = a->W > a->H;
    const pu_level_t *L = a->L;
    lv_obj_t *bar = top_bar(a, ui, to_levels_cb, LV_SYMBOL_LEFT);
    lv_obj_t *back = (lv_obj_t *)lv_obj_get_user_data(bar);
    char buf[80];
    snprintf(buf, sizeof buf, "%d-%d  %s", a->level / PU_PER_WORLD + 1, a->level % PU_PER_WORLD + 1, _(L->name));
    a->l_title = label(bar, buf, aos_font_body, 0xFFFFFF);
    lv_label_set_long_mode(a->l_title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_size(a->l_title, a->W - 360, lv_font_get_line_height(aos_font_body));
    lv_obj_set_pos(a->l_title, 116, land ? 10 : 14);
    a->l_cost = label(bar, "", aos_font_body, 0xFFFFFF);
    lv_obj_set_pos(a->l_cost, 116, land ? 50 : 58);
    a->b_undo = pui_button(bar, LV_SYMBOL_REFRESH, 0x2E4A66, 84, 72, undo_cb, a);
    lv_obj_align(a->b_undo, LV_ALIGN_RIGHT_MID, -14, 0);
    lv_obj_t *clr = pui_button(bar, LV_SYMBOL_TRASH, 0x6A2A2A, 84, 72, clear_cb, a);
    lv_obj_align(clr, LV_ALIGN_RIGHT_MID, -110, 0);
    /* the bottom: the materials, then delete, the grid and the test */
    lv_obj_t *bot = panel(ui, 0, a->H - a->bot_h, a->W, a->bot_h, 0, 185);
    lv_obj_add_flag(bot, LV_OBJ_FLAG_CLICKABLE);
    int nm = 0;
    for (int m = 0; m < PU_MATS; m++) nm += (L->mats & PU_M(m)) != 0;
    int gap = 10;
    int mw, mh = 92, x = gap, y = 10;
    if (land) {
        mw = (a->W - 3 * 150 - gap * (nm + 4)) / nm;
        if (mw > 170) mw = 170;
    } else {
        mw = (a->W - gap * (nm + 1)) / nm;
    }
    lv_obj_t *items[16];
    int n = 0;
    for (int m = 0; m < PU_MATS; m++) {
        if (!(L->mats & PU_M(m))) continue;
        lv_obj_t *b = lv_button_create(bot);
        lv_obj_set_size(b, mw, mh);
        lv_obj_set_pos(b, x, y);
        lv_obj_set_style_radius(b, 18, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(0x26303C), 0);
        lv_obj_set_style_shadow_width(b, 0, 0);
        lv_obj_set_style_border_color(b, lv_color_hex(0xFFFFFF), 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_set_user_data(b, (void *)(intptr_t)m);
        lv_obj_add_event_cb(b, click_snd, LV_EVENT_CLICKED, NULL);
        lv_obj_add_event_cb(b, mat_cb, LV_EVENT_CLICKED, a);
        lv_obj_t *sw = lv_obj_create(b);
        lv_obj_remove_style_all(sw);
        lv_obj_set_size(sw, mw - 28, 12);
        lv_obj_set_pos(sw, 14, 12);
        lv_obj_set_style_radius(sw, 6, 0);
        lv_obj_set_style_bg_color(sw, lv_color_hex(m == PU_CABLE ? 0x9098A4 : PU_MAT[m].rgb), 0);
        lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, 0);
        lv_obj_t *nl = label(b, _(MAT_NAME[m]), aos_font_small, 0xFFFFFF);
        lv_label_set_long_mode(nl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_size(nl, mw - 12, lv_font_get_line_height(aos_font_small));
        lv_obj_set_style_text_align(nl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(nl, 6, 28);
        snprintf(buf, sizeof buf, _("$%d/m"), (int)PU_MAT[m].cost_m);
        lv_obj_t *cl = label(b, buf, aos_font_caption, 0xB8C0CC);
        lv_obj_set_width(cl, mw - 12);
        lv_obj_set_style_text_align(cl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(cl, 6, 60);
        a->b_mat[m] = b;
        items[n++] = b;
        x += mw + gap;
    }
    int aw, ah;
    if (land) {
        aw = (a->W - x - gap * 3) / 3;
        if (aw > 260) aw = 260;
        ah = mh;
    } else {
        x = gap;
        y = 10 + mh + 14;
        aw = (a->W - gap * 4) / 3;
        ah = a->bot_h - y - 12;
    }
    a->b_del = pui_button(bot, _("Borrar"), 0x8A3030, aw, ah, del_cb, a);
    lv_obj_set_pos(a->b_del, x, y);
    x += aw + gap;
    a->b_grid = pui_button(bot, "", 0x2E4A66, aw, ah, grid_cb, a);
    lv_obj_set_pos(a->b_grid, x, y);
    x += aw + gap;
    a->b_test = pui_button(bot, LV_SYMBOL_PLAY "  " , 0x2F9A4E, aw, ah, test_cb, a);
    btn_text(a->b_test, _("Probar"));
    lv_obj_set_pos(a->b_test, x, y);
    items[n++] = a->b_del;
    items[n++] = a->b_grid;
    items[n++] = a->b_test;
    items[n++] = back;
    items[n++] = clr;
    items[n++] = a->b_undo;
    /* the beam's length while it is drawn */
    a->l_len = label(ui, "", aos_font_body, 0xFFFFFF);
    lv_obj_set_style_bg_color(a->l_len, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(a->l_len, 150, 0);
    lv_obj_set_style_pad_hor(a->l_len, 10, 0);
    lv_obj_set_style_pad_ver(a->l_len, 4, 0);
    lv_obj_set_style_radius(a->l_len, 10, 0);
    lv_obj_add_flag(a->l_len, LV_OBJ_FLAG_HIDDEN);
    menu_set(a, items, n, n - 6 >= 0 ? n - 4 : 0);
    pui_edit_refresh(a);
    if (!a->save.hint) {
        a->save.hint = 1;
        aos_ui_toast(_("Arrastrá desde un anclaje para tender una viga"), 3500);
    }
}

void pui_edit_refresh(app_t *a)
{
    if (a->screen != SC_EDIT || !a->l_cost) return;
    char m1[24], m2[24], buf[96];
    int32_t c = pu_design_cost(&a->des);
    money(m1, sizeof m1, c);
    money(m2, sizeof m2, a->L->budget);
    snprintf(buf, sizeof buf, "%s / %s", m1, m2);
    lv_label_set_text(a->l_cost, buf);
    uint32_t col = c > a->L->budget ? 0xFF6A5A : c <= a->L->star3 ? 0xFFD23A : c <= a->L->star2 ? 0xB8E8B0 : 0xFFFFFF;
    lv_obj_set_style_text_color(a->l_cost, lv_color_hex(col), 0);
    for (int m = 0; m < PU_MATS; m++) btn_on(a->b_mat[m], !a->del_mode && a->mat == m);
    btn_on(a->b_del, a->del_mode);
    btn_text(a->b_grid, a->save.fine ? _("Grilla fina") : _("Grilla 1 m"));
    if (a->b_undo) {
        if (a->nundo > 0) lv_obj_remove_state(a->b_undo, LV_STATE_DISABLED);
        else lv_obj_add_state(a->b_undo, LV_STATE_DISABLED);
    }
}

/* ---- the test ---- */

static void edit_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    pua_test_stop(a);
    pui_screen(a, SC_EDIT);
}

static void speed_txt(app_t *a)
{
    btn_text(a->b_speed, a->speed > 1.5f ? "x2" : a->speed < 0.5f ? "x1/4" : "x1");
}

static void speed_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    a->speed = a->speed > 1.5f ? 0.25f : a->speed < 0.5f ? 1.0f : 2.0f;
    speed_txt(a);
}

static void stress_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    a->save.stress = !a->save.stress;
    btn_on(a->b_stress, a->save.stress);
    if (a->l_legend) {
        if (a->save.stress) lv_obj_remove_flag(a->l_legend, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(a->l_legend, LV_OBJ_FLAG_HIDDEN);
    }
}

static void follow_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    a->follow = !a->follow;
    btn_on(a->b_follow, a->follow);
    if (!a->follow) pua_cam_fit(a);
}

static void test(app_t *a)
{
    lv_obj_t *ui = new_ui(a);
    bool land = a->W > a->H;
    lv_obj_t *bar = top_bar(a, ui, edit_cb, LV_SYMBOL_EDIT);
    a->b_edit = (lv_obj_t *)lv_obj_get_user_data(bar);
    btn_text(a->b_edit, LV_SYMBOL_LEFT);
    int bw = land ? 150 : 132;
    a->b_follow = pui_button(bar, _("Seguir"), 0x2E4A66, bw, 72, follow_cb, a);
    lv_obj_align(a->b_follow, LV_ALIGN_RIGHT_MID, -14, 0);
    a->b_stress = pui_button(bar, _("Fuerzas"), 0x2E4A66, bw, 72, stress_cb, a);
    lv_obj_align(a->b_stress, LV_ALIGN_RIGHT_MID, -14 - (bw + 10), 0);
    a->b_speed = pui_button(bar, "x1", 0x2E4A66, land ? 120 : 104, 72, speed_cb, a);
    lv_obj_align(a->b_speed, LV_ALIGN_RIGHT_MID, -14 - 2 * (bw + 10), 0);
    speed_txt(a);
    btn_on(a->b_stress, a->save.stress);
    btn_on(a->b_follow, a->follow);
    /* what is happening, in a pill at the bottom */
    a->l_status = label(ui, "", aos_font_body, 0xFFFFFF);
    lv_obj_set_style_bg_color(a->l_status, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(a->l_status, 130, 0);
    lv_obj_set_style_pad_hor(a->l_status, 24, 0);
    lv_obj_set_style_pad_ver(a->l_status, 8, 0);
    lv_obj_set_style_radius(a->l_status, 24, 0);
    lv_obj_align(a->l_status, LV_ALIGN_BOTTOM_MID, 0, land ? -24 : -60);
    /* the colours of the forces */
    a->l_legend = lv_obj_create(ui);
    lv_obj_remove_style_all(a->l_legend);
    lv_obj_set_size(a->l_legend, 460, 44);
    lv_obj_align(a->l_legend, LV_ALIGN_TOP_MID, 0, a->top_h + 10);
    lv_obj_set_style_bg_color(a->l_legend, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(a->l_legend, 110, 0);
    lv_obj_set_style_radius(a->l_legend, 22, 0);
    lv_obj_remove_flag(a->l_legend, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *l1 = label(a->l_legend, _("Tracción"), aos_font_small, 0xFFB03A);
    lv_obj_align(l1, LV_ALIGN_LEFT_MID, 24, 0);
    lv_obj_t *l2 = label(a->l_legend, _("Compresión"), aos_font_small, 0x6AC8FF);
    lv_obj_align(l2, LV_ALIGN_RIGHT_MID, -24, 0);
    if (!a->save.stress) lv_obj_add_flag(a->l_legend, LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *it[] = { a->b_edit, a->b_speed, a->b_stress, a->b_follow };
    menu_set(a, it, 4, 0);
}

/* ---- the verdict ---- */

static void again_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    pua_test_start(a);
    pui_screen(a, SC_TEST);
}

static void next_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    pua_test_stop(a);
    int n = a->level + 1;
    if (n >= PU_LEVELS || !pus_unlocked(&a->save, n)) {
        pui_screen(a, SC_LEVELS);
        return;
    }
    pua_level_open(a, n);
    pua_cam_fit(a);
    pui_screen(a, SC_EDIT);
}

void pui_result(app_t *a, int state, int why)
{
    if (a->panel) return;
    lv_obj_t *ui = a->ui;
    bool land = a->W > a->H;
    bool won = state == PU_WON;
    int32_t cost = pu_design_cost(&a->des);
    const pu_level_t *L = a->L;
    int stars = 0;
    bool within = cost <= L->budget;
    if (won && within) stars = 1 + (cost <= L->star2) + (cost <= L->star3);
    bool record = false;
    if (won && within) {
        if (!a->save.best[a->level] || cost < a->save.best[a->level]) {
            record = a->save.best[a->level] != 0;
            a->save.best[a->level] = cost;
        }
        if (stars > a->save.stars[a->level]) a->save.stars[a->level] = (uint8_t)stars;
        pus_store(&a->save);
    }
    int pw = land ? 640 : a->W - 70, ph = land ? 480 : 500;
    lv_obj_t *p = panel(ui, (a->W - pw) / 2, (a->H - ph) / 2 + (land ? 30 : 0), pw, ph, 32, 230);
    lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE);
    a->panel = p;
    const char *ttl = won ? (within ? _("¡El puente aguantó!") : _("Cruzaron, pero te pasaste")) : _("¡Se vino abajo!");
    lv_obj_t *t = label(p, ttl, aos_font_title, won ? (within ? 0xFFD23A : 0xFFB070) : 0xFF6A5A);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 26);
    const char *sub = "";
    if (!won) {
        switch (why) {
        case PU_WHY_FELL: sub = _("Un vehículo se cayó."); break;
        case PU_WHY_STUCK: sub = _("Un vehículo no pudo seguir."); break;
        case PU_WHY_BOAT: sub = _("El barco chocó contra el puente."); break;
        default: sub = _("Se acabó el tiempo."); break;
        }
    } else if (!within) {
        sub = _("Hacelo más barato para ganar estrellas.");
    } else {
        sub = record ? _("¡Nuevo récord!") : _("Todos llegaron al otro lado.");
    }
    lv_obj_t *s = label(p, sub, aos_font_body, 0xE8ECF0);
    lv_label_set_long_mode(s, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(s, pw - 60);
    lv_obj_set_style_text_align(s, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s, LV_ALIGN_TOP_MID, 0, 86);
    stars_row(p, stars, true, (pw - 3 * 84 - 2 * 16) / 2, 150, 16);
    char m1[24], m2[24], m3[24], buf[160];
    money(m1, sizeof m1, cost);
    money(m2, sizeof m2, L->star2);
    money(m3, sizeof m3, L->star3);
    snprintf(buf, sizeof buf, _("Costó %s"), m1);
    lv_obj_t *c1 = label(p, buf, aos_font_body, 0xFFFFFF);
    lv_obj_align(c1, LV_ALIGN_TOP_MID, 0, 256);
    snprintf(buf, sizeof buf, _("Dos estrellas: %s  ·  tres: %s"), m2, m3);
    lv_obj_t *c2 = label(p, buf, aos_font_small, 0xB8C0CC);
    lv_obj_align(c2, LV_ALIGN_TOP_MID, 0, 300);
    int bw = (pw - 4 * 20) / 3, bh = 84;
    lv_obj_t *b1 = pui_button(p, _("Editar"), 0x2E4A66, bw, bh, edit_cb, a);
    lv_obj_t *b2 = pui_button(p, won ? _("Otra vez") : _("Probar otra vez"), 0x2E4A66, bw, bh, again_cb, a);
    lv_obj_t *b3 = NULL;
    bool three = won && within;
    if (!three) {
        bw = (pw - 3 * 20) / 2;
        lv_obj_set_width(b1, bw);
        lv_obj_set_width(b2, bw);
        lv_obj_set_width(lv_obj_get_child(b1, 0), bw - 12);
        lv_obj_set_width(lv_obj_get_child(b2, 0), bw - 12);
    }
    lv_obj_align(b1, LV_ALIGN_BOTTOM_LEFT, 20, -28);
    lv_obj_align(b2, three ? LV_ALIGN_BOTTOM_MID : LV_ALIGN_BOTTOM_RIGHT, three ? 0 : -20, -28);
    if (won && within && a->level + 1 < PU_LEVELS) {
        b3 = pui_button(p, _("Siguiente"), 0xE8792A, bw, bh, next_cb, a);
        lv_obj_align(b3, LV_ALIGN_BOTTOM_RIGHT, -20, -28);
    } else if (won && within) {
        b3 = pui_button(p, _("Niveles"), 0xE8792A, bw, bh, to_levels_cb, a);
        lv_obj_align(b3, LV_ALIGN_BOTTOM_RIGHT, -20, -28);
    }
    lv_obj_t *it[] = { b1, b2, b3 };
    menu_set(a, it, b3 ? 3 : 2, b3 ? 2 : 0);
    pu_snd_play(won && within ? PU_SND_WIN : PU_SND_LOSE, 0);
    for (int i = 0; i < stars; i++) pu_snd_play(PU_SND_STAR, i);
}

/* --------------------------------------------------------------------------
 * Each frame of the test: the status line, the sounds, the verdict
 * -------------------------------------------------------------------------- */

void pui_test_tick(app_t *a)
{
    pu_sim_t *s = a->sim;
    pua_sim_lock(a);
    int state = s->state, why = s->why;
    float t = s->t, end_t = s->end_t, maxr = s->max_ratio;
    bool crossing = s->crossing, boat = s->boat;
    float bz = s->boat_z;
    uint32_t br[PU_MATS];
    memcpy(br, s->breaks, sizeof br);
    uint32_t spl = s->splashes;
    int onb = s->on_bridge;
    float vx = 0, sx = 0;
    int nv = 0;
    float wood = 0, steel = 0;
    for (int i = 0; i < s->nbdes; i++) {
        const pu_beam_t *e = &s->bm[i];
        float r = e->ratio < 0 ? -e->ratio : e->ratio;
        if (e->mat == PU_WOOD || e->mat == PU_ROAD) wood = r > wood ? r : wood;
        else if (e->mat == PU_STEEL || e->mat == PU_HYD) steel = r > steel ? r : steel;
    }
    for (int k = 0; k < s->nveh; k++) {
        const pu_veh_t *v = &s->veh[k];
        if (v->done || v->fell) continue;
        const pu_pt_t *p = &s->pt[v->p[0]];
        vx += p->vx < 0 ? -p->vx : p->vx;
        sx += (p->x + s->pt[v->p[1]].x) * 0.5f;
        nv++;
    }
    pua_sim_unlock(a);
    (void)maxr;
    /* the sounds */
    uint32_t tot = 0;
    for (int m = 0; m < PU_MATS; m++) tot += br[m];
    if (tot > a->seen_breaks) {
        static uint32_t seen[PU_MATS];
        if (a->seen_breaks == 0) memset(seen, 0, sizeof seen);
        for (int m = 0; m < PU_MATS; m++) {
            if (br[m] > seen[m]) {
                pu_snd_play(m == PU_WOOD ? PU_SND_BREAK_WOOD : m == PU_CABLE ? PU_SND_BREAK_CABLE
                            : m == PU_ROAD ? PU_SND_BREAK_ROAD : PU_SND_BREAK_STEEL, (int)br[m]);
                seen[m] = br[m];
            }
        }
        a->seen_breaks = tot;
    }
    if (spl > a->seen_splash) {
        pu_snd_play(PU_SND_SPLASH, 0);
        a->seen_splash = spl;
    }
    int kind = 0;
    if (crossing && nv) {
        int k0 = a->L->veh[0];
        kind = k0 == PU_V_LOCO ? 3 : (k0 == PU_V_TRUCK || k0 == PU_V_BUS) ? 2 : 1;
    }
    pu_snd_engine(kind, onb ? 1.0f : 0.4f, nv ? vx / nv / 5.0f : 0);
    pu_snd_strain(wood > 0.55f ? (wood - 0.55f) / 0.45f : 0, steel > 0.6f ? (steel - 0.6f) / 0.4f : 0);
    /* the line on top */
    if (a->l_status) {
        const char *st;
        if (state == PU_WON) st = _("¡Llegaron!");
        else if (state == PU_LOST) st = _("¡Cuidado!");
        else if (boat && !crossing && bz < 6) st = _("Pasa un barco...");
        else if (!crossing) st = _("La carga se asienta...");
        else st = _("Cruzando...");
        if (strcmp(lv_label_get_text(a->l_status), st)) lv_label_set_text(a->l_status, st);
    }
    /* the camera follows the vehicles if asked */
    if (a->follow && nv) {
        float tx = sx / nv;
        float d = tx - a->cam.cx;
        if (d > 0.05f || d < -0.05f) {
            a->cam.cx += d * 0.08f;
            pua_redraw(a, true);
        }
    }
    /* the verdict, after a moment to watch */
    if (state != PU_RUN && !a->panel && t - end_t > (state == PU_WON ? 1.2f : 2.4f)) {
        pu_snd_engine(0, 0, 0);
        pu_snd_strain(0, 0);
        pui_result(a, state, why);
    }
}

/* --------------------------------------------------------------------------
 * Switching screens; the gamepad on the panels
 * -------------------------------------------------------------------------- */

void pui_screen(app_t *a, int screen)
{
    int was = a->screen;
    a->screen = screen;
    a->dragging = false;
    a->panning = false;
    switch (screen) {
    case SC_TITLE:
        if (was != SC_TITLE || !a->demo) {
            pua_demo(a);
            pua_cam_fit(a);
        }
        title(a);
        break;
    case SC_LEVELS:
        pus_store(&a->save);
        levels(a);
        break;
    case SC_EDIT:
        pua_test_stop(a);
        edit(a);
        pua_redraw(a, true);
        break;
    case SC_TEST:
        test(a);
        pua_redraw(a, true);
        break;
    }
    aos_pad_reset(&a->pad, lv_tick_get());
}

void pui_pad(app_t *a)
{
    aos_pad_update(&a->pad, lv_tick_get());
    if (!a->pad.connected && !a->pad.held && !a->pad.pressed) {
        if (a->screen == SC_EDIT || a->screen == SC_TEST) pin_pad_game(a);
        return;
    }
    bool panel = a->panel || a->screen == SC_TITLE || a->screen == SC_LEVELS;
    if (panel) {
        if (a->screen == SC_LEVELS) {
            if (aos_pad_pressed(&a->pad, AOS_PAD_L) || aos_pad_pressed(&a->pad, AOS_PAD_R)) {
                a->save.world = (uint8_t)((a->save.world + (aos_pad_pressed(&a->pad, AOS_PAD_R) ? 1 : PU_WORLDS - 1)) % PU_WORLDS);
                pui_screen(a, SC_LEVELS);
                return;
            }
            if (aos_pad_pressed(&a->pad, AOS_PAD_B)) {
                pui_screen(a, SC_TITLE);
                return;
            }
        }
        if (a->panel && aos_pad_pressed(&a->pad, AOS_PAD_B)) {
            pua_test_stop(a);
            pui_screen(a, SC_EDIT);
            return;
        }
        aos_pad_menu_step(&a->pmenu, &a->pad);
        return;
    }
    pin_pad_game(a);
}
