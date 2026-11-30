/*
 * PUENTES - fingers and the gamepad: drawing beams, deleting them, the
 * camera
 *
 * Building: a drag that starts on a joint (or an anchor) lays a beam of the
 * chosen material to the grid point nearest the finger within the
 * material's length; one that starts elsewhere moves the view; two
 * fingers bring it nearer. In delete mode, or with a long press, a touch
 * takes away the beam or the joint under it. With a gamepad a cursor walks
 * the grid: A starts a beam on a joint and lays it, again and again from
 * where it ended; B lets go (or undoes).
 */
#include "pu_app.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static const char *add_err(int r)
{
    switch (r) {
    case PU_ADD_LONG: return _("Demasiado larga para ese material");
    case PU_ADD_DUP: return _("Esa viga ya está");
    case PU_ADD_GROUND: return _("No se puede dentro de la roca");
    case PU_ADD_OUT: return _("Fuera de la zona de obra");
    case PU_ADD_FULL: return _("No entran más vigas");
    }
    return NULL;
}

void pin_undo_push(app_t *a)
{
    if (!a->undo) return;
    if (a->nundo == PU_UNDO) {
        memmove(&a->undo[0], &a->undo[1], sizeof(pu_design_t) * (PU_UNDO - 1));
        a->nundo--;
    }
    a->undo[a->nundo++] = a->des;
}

void pin_undo(app_t *a)
{
    if (a->nundo <= 0) {
        pu_snd_play(PU_SND_BAD, 0);
        return;
    }
    a->des = a->undo[--a->nundo];
    pu_snd_play(PU_SND_UNDO, 0);
    pui_edit_refresh(a);
    pua_redraw(a, false);
}

/* The joint nearest a screen point within r pixels, or -1 */
static int node_near(app_t *a, float sx, float sy, float r)
{
    int best = -1;
    float bd = r * r;
    for (int i = 0; i < a->des.nn; i++) {
        float dx = pu_sx(&a->cam, a->des.gx[i] * 0.5f) - sx, dy = pu_sy(&a->cam, a->des.gy[i] * 0.5f) - sy;
        float d = dx * dx + dy * dy;
        if (d < bd) {
            bd = d;
            best = i;
        }
    }
    return best;
}

static int beam_near(app_t *a, float sx, float sy, float r)
{
    int best = -1;
    float bd = r;
    for (int i = 0; i < a->des.nb; i++) {
        float x0 = pu_sx(&a->cam, a->des.gx[a->des.ba[i]] * 0.5f), y0 = pu_sy(&a->cam, a->des.gy[a->des.ba[i]] * 0.5f);
        float x1 = pu_sx(&a->cam, a->des.gx[a->des.bb[i]] * 0.5f), y1 = pu_sy(&a->cam, a->des.gy[a->des.bb[i]] * 0.5f);
        float ex = x1 - x0, ey = y1 - y0, l2 = ex * ex + ey * ey;
        float u = l2 > 0 ? ((sx - x0) * ex + (sy - y0) * ey) / l2 : 0;
        if (u < 0) u = 0;
        if (u > 1) u = 1;
        float dx = x0 + u * ex - sx, dy = y0 + u * ey - sy, d = sqrtf(dx * dx + dy * dy);
        /* a beam beside a road is picked by its own side */
        if (d < bd || (d <= bd + 1 && a->des.bm[i] != PU_ROAD && best >= 0 && a->des.bm[best] == PU_ROAD)) {
            bd = d;
            best = i;
        }
    }
    return best;
}

static float pick_r(app_t *a)
{
    float r = 0.55f * a->cam.s;
    return r < 30 ? 30 : r > 60 ? 60 : r;
}

/* Where the beam being drawn ends, and whether it may */
static void drag_update(app_t *a, float wx2, float wy2)
{
    int gx, gy;
    pu_design_reach(a->L, &a->ter, a->mat, a->save.fine ? 1 : 2, a->dgx0, a->dgy0, wx2, wy2, &gx, &gy);
    /* a joint near the finger wins over the grid, when in reach */
    int n = node_near(a, pu_sx(&a->cam, wx2 * 0.5f), pu_sy(&a->cam, wy2 * 0.5f), pick_r(a) * 0.7f);
    if (n >= 0) {
        float dx = a->des.gx[n] - a->dgx0, dy = a->des.gy[n] - a->dgy0;
        if (sqrtf(dx * dx + dy * dy) * 0.5f <= PU_MAT[a->mat].maxlen + 1e-3f) {
            gx = a->des.gx[n];
            gy = a->des.gy[n];
        }
    }
    a->dgx1 = gx;
    a->dgy1 = gy;
    pu_design_t *tmp = &a->undo[PU_UNDO - 1];
    pu_design_t keep = *tmp;
    *tmp = a->des;
    int r = pu_design_add(tmp, a->L, &a->ter, a->dgx0, a->dgy0, gx, gy, a->mat);
    *tmp = keep;
    a->dbad = r != PU_ADD_OK;
    if (a->l_len) {
        float len = 0.5f * sqrtf((float)((gx - a->dgx0) * (gx - a->dgx0) + (gy - a->dgy0) * (gy - a->dgy0)));
        int dm = (int)(len * 10 + 0.5f);
        char buf[48];
        snprintf(buf, sizeof buf, _("%d,%d m  $%d"), dm / 10, dm % 10, (int)(len * PU_MAT[a->mat].cost_m + 0.5f));
        lv_label_set_text(a->l_len, buf);
        lv_obj_set_style_text_color(a->l_len, lv_color_hex(a->dbad ? 0xFF7A6A : 0xFFFFFF), 0);
        float sx = pu_sx(&a->cam, gx * 0.5f), sy = pu_sy(&a->cam, gy * 0.5f);
        int lx = (int)sx - 70, ly = (int)sy - 110;
        if (ly < a->top_h + 6) ly = (int)sy + 60;
        if (lx < 6) lx = 6;
        if (lx > a->W - 240) lx = a->W - 240;
        lv_obj_set_pos(a->l_len, lx, ly);
        lv_obj_remove_flag(a->l_len, LV_OBJ_FLAG_HIDDEN);
    }
    pua_redraw(a, false);
}

static void drag_finish(app_t *a)
{
    a->dragging = false;
    if (a->l_len) lv_obj_add_flag(a->l_len, LV_OBJ_FLAG_HIDDEN);
    if (a->dgx1 == a->dgx0 && a->dgy1 == a->dgy0) {
        pua_redraw(a, false);
        return;
    }
    pu_design_t before = a->des;
    int r = pu_design_add(&a->des, a->L, &a->ter, a->dgx0, a->dgy0, a->dgx1, a->dgy1, a->mat);
    if (r == PU_ADD_OK) {
        pu_design_t now = a->des;
        a->des = before;
        pin_undo_push(a);
        a->des = now;
        pu_snd_play(PU_SND_PLACE, 0);
    } else {
        pu_snd_play(PU_SND_BAD, 0);
        const char *m = add_err(r);
        if (m && r != PU_ADD_DUP) aos_ui_toast(m, 1500);
    }
    pui_edit_refresh(a);
    pua_redraw(a, false);
}

static bool delete_at(app_t *a, float sx, float sy)
{
    int n = node_near(a, sx, sy, pick_r(a) * 0.6f);
    if (n >= a->des.nanch) {
        pin_undo_push(a);
        pu_design_del_node(&a->des, n);
    } else {
        int b = beam_near(a, sx, sy, pick_r(a) * 0.6f);
        if (b < 0) return false;
        pin_undo_push(a);
        pu_design_del_beam(&a->des, b);
    }
    pu_snd_play(PU_SND_DELETE, 0);
    a->hl_beam = a->hl_node = -1;
    pui_edit_refresh(a);
    pua_redraw(a, false);
    return true;
}

static void zoom_at(app_t *a, float k, float sx, float sy)
{
    float wx = pu_wx(&a->cam, sx), wy = pu_wy(&a->cam, sy);
    float s = a->cam.s * k;
    if (s < 10) s = 10;
    if (s > 160) s = 160;
    a->cam.s = s;
    a->cam.cx = wx - (sx - a->W * 0.5f) / s;
    a->cam.cy = wy + (sy - a->H * 0.5f) / s;
}

static void clamp_cam(app_t *a)
{
    const pu_level_t *L = a->L;
    if (!L) return;
    if (a->cam.cx < -12) a->cam.cx = -12;
    if (a->cam.cx > L->span + 12) a->cam.cx = L->span + 12.0f;
    if (a->cam.cy < L->floor - 4) a->cam.cy = L->floor - 4.0f;
    if (a->cam.cy > L->ymax + 8) a->cam.cy = L->ymax + 8.0f;
}

static void on_gesture(const aos_gesture_event_t *ev, void *user)
{
    app_t *a = (app_t *)user;
    if (a->closing) return;
    bool edit = a->screen == SC_EDIT, test = a->screen == SC_TEST;
    if (!edit && !test) return;
    if (a->panel) return;
    switch (ev->type) {
    case AOS_GESTURE_DRAG_BEGIN: {
        a->cursor_on = false;
        a->pad_drag = false;
        a->fx = ev->x;
        a->fy = ev->y;
        int n = edit && !a->del_mode ? node_near(a, ev->x, ev->y, pick_r(a)) : -1;
        if (n >= 0) {
            a->dragging = true;
            a->panning = false;
            a->dgx0 = a->dgx1 = a->des.gx[n];
            a->dgy0 = a->dgy1 = a->des.gy[n];
            a->dbad = false;
        } else {
            a->panning = true;
            a->follow = false;
        }
        break;
    }
    case AOS_GESTURE_DRAG:
        a->fx += ev->dx;
        a->fy += ev->dy;
        if (a->dragging) {
            drag_update(a, pu_wx(&a->cam, a->fx) * 2.0f, pu_wy(&a->cam, a->fy) * 2.0f);
        } else if (a->panning) {
            a->cam.cx -= ev->dx / a->cam.s;
            a->cam.cy += ev->dy / a->cam.s;
            clamp_cam(a);
            pua_redraw(a, true);
        }
        break;
    case AOS_GESTURE_DRAG_END:
        if (a->dragging) drag_finish(a);
        a->panning = false;
        break;
    case AOS_GESTURE_TAP:
        if (edit && a->del_mode) {
            if (!delete_at(a, ev->x, ev->y)) pu_snd_play(PU_SND_BAD, 0);
        }
        break;
    case AOS_GESTURE_LONG_PRESS:
        if (edit) delete_at(a, ev->x, ev->y);
        break;
    case AOS_GESTURE_PINCH_BEGIN:
        if (a->dragging) {
            a->dragging = false;
            if (a->l_len) lv_obj_add_flag(a->l_len, LV_OBJ_FLAG_HIDDEN);
        }
        a->panning = false;
        a->follow = false;
        break;
    case AOS_GESTURE_PINCH:
        zoom_at(a, ev->scale, ev->x, ev->y);
        a->cam.cx -= ev->dx / a->cam.s;
        a->cam.cy += ev->dy / a->cam.s;
        clamp_cam(a);
        pua_redraw(a, true);
        break;
    default:
        break;
    }
}

void pin_attach(app_t *a)
{
    a->touch = lv_obj_create(a->root);
    lv_obj_remove_style_all(a->touch);
    lv_obj_set_size(a->touch, a->W, a->H);
    lv_obj_set_pos(a->touch, 0, 0);
    lv_obj_add_flag(a->touch, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(a->touch, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    aos_gesture_attach(a->touch, AOS_GESTURE_FLAG_FAST_TAP, on_gesture, a);
}

/* --------------------------------------------------------------------------
 * The gamepad while building and testing
 * -------------------------------------------------------------------------- */

static void next_mat(app_t *a, int d)
{
    for (int k = 0; k < PU_MATS; k++) {
        a->mat = (a->mat + d + PU_MATS) % PU_MATS;
        if (a->L->mats & PU_M(a->mat)) break;
    }
    a->del_mode = false;
    pu_snd_play(PU_SND_CLICK, 0);
    pui_edit_refresh(a);
    if (a->pad_drag) drag_update(a, a->curx, a->cury);
}

/* keep the cursor on screen: move the view when it leaves the middle */
static void follow_cursor(app_t *a)
{
    float sx = pu_sx(&a->cam, a->curx * 0.5f), sy = pu_sy(&a->cam, a->cury * 0.5f);
    float m = 80;
    bool moved = false;
    if (sx < m) {
        a->cam.cx -= (m - sx) / a->cam.s;
        moved = true;
    }
    if (sx > a->W - m) {
        a->cam.cx += (sx - (a->W - m)) / a->cam.s;
        moved = true;
    }
    if (sy < a->top_h + m) {
        a->cam.cy += (a->top_h + m - sy) / a->cam.s;
        moved = true;
    }
    if (sy > a->H - a->bot_h - m) {
        a->cam.cy -= (sy - (a->H - a->bot_h - m)) / a->cam.s;
        moved = true;
    }
    if (moved) pua_redraw(a, true);
}

void pin_pad_game(app_t *a)
{
    aos_pad_t *p = &a->pad;
    if (!p->pressed && !p->held) return;
    if (a->screen == SC_TEST) {
        if (aos_pad_pressed(p, AOS_PAD_A | AOS_PAD_B | AOS_PAD_START)) {
            pua_test_stop(a);
            pui_screen(a, SC_EDIT);
            return;
        }
        if (aos_pad_pressed(p, AOS_PAD_L)) {
            a->speed = a->speed > 1.5f ? 0.25f : a->speed < 0.5f ? 1.0f : 2.0f;
            if (a->b_speed) lv_obj_send_event(a->b_speed, LV_EVENT_REFRESH, NULL);
            pui_screen(a, SC_TEST);
        }
        if (aos_pad_pressed(p, AOS_PAD_R)) {
            a->save.stress = !a->save.stress;
            pui_screen(a, SC_TEST);
        }
        float dx = 0, dy = 0;
        if (aos_pad_held(p, AOS_PAD_LEFT)) dx -= 8;
        if (aos_pad_held(p, AOS_PAD_RIGHT)) dx += 8;
        if (aos_pad_held(p, AOS_PAD_UP)) dy += 8;
        if (aos_pad_held(p, AOS_PAD_DOWN)) dy -= 8;
        if (dx || dy) {
            a->cam.cx += dx / a->cam.s;
            a->cam.cy += dy / a->cam.s;
            a->follow = false;
            clamp_cam(a);
            pua_redraw(a, true);
        }
        return;
    }
    if (a->screen != SC_EDIT) return;
    if (!a->cursor_on) {
        if (!p->pressed) return;
        /* the first press shows the cursor at the left anchor */
        a->cursor_on = true;
        a->curx = 0;
        a->cury = 0;
        pua_redraw(a, false);
        return;
    }
    int step = a->save.fine ? 1 : 2;
    bool moved = false;
    if (aos_pad_repeat(p, AOS_PAD_LEFT)) a->curx -= step, moved = true;
    if (aos_pad_repeat(p, AOS_PAD_RIGHT)) a->curx += step, moved = true;
    if (aos_pad_repeat(p, AOS_PAD_UP)) a->cury += step, moved = true;
    if (aos_pad_repeat(p, AOS_PAD_DOWN)) a->cury -= step, moved = true;
    if (moved) {
        a->curx = roundf(a->curx / step) * step;
        a->cury = roundf(a->cury / step) * step;
        if (a->curx < -8) a->curx = -8;
        if (a->curx > (a->L->span + 4) * 2) a->curx = (float)(a->L->span + 4) * 2;
        if (a->cury < a->L->ymin * 2) a->cury = (float)a->L->ymin * 2;
        if (a->cury > a->L->ymax * 2) a->cury = (float)a->L->ymax * 2;
        follow_cursor(a);
        if (a->pad_drag) {
            a->dragging = true;
            drag_update(a, a->curx, a->cury);
        }
        pua_redraw(a, false);
    }
    if (aos_pad_pressed(p, AOS_PAD_L)) next_mat(a, -1);
    if (aos_pad_pressed(p, AOS_PAD_R)) next_mat(a, 1);
    if (aos_pad_pressed(p, AOS_PAD_START)) {
        if (a->des.nb == 0) return;
        a->pad_drag = a->dragging = false;
        pua_test_start(a);
        pui_screen(a, SC_TEST);
        return;
    }
    int gx = (int)a->curx, gy = (int)a->cury;
    if (aos_pad_pressed(p, AOS_PAD_A)) {
        if (a->del_mode) {
            delete_at(a, pu_sx(&a->cam, gx * 0.5f), pu_sy(&a->cam, gy * 0.5f));
        } else if (a->pad_drag) {
            int ex = a->dgx1, ey = a->dgy1;
            drag_finish(a);
            /* go on from where it ended */
            a->dgx0 = a->dgx1 = ex;
            a->dgy0 = a->dgy1 = ey;
            a->dragging = true;
            drag_update(a, a->curx, a->cury);
        } else {
            int n = pu_design_node_at(&a->des, gx, gy);
            if (n < 0) {
                pu_snd_play(PU_SND_BAD, 0);
                aos_ui_toast(_("Empezá en un anclaje o un nudo"), 1500);
            } else {
                a->pad_drag = true;
                a->dragging = true;
                a->dgx0 = a->dgx1 = gx;
                a->dgy0 = a->dgy1 = gy;
                drag_update(a, a->curx, a->cury);
            }
        }
    }
    if (aos_pad_pressed(p, AOS_PAD_B)) {
        if (a->pad_drag) {
            a->pad_drag = a->dragging = false;
            if (a->l_len) lv_obj_add_flag(a->l_len, LV_OBJ_FLAG_HIDDEN);
            pua_redraw(a, false);
        } else {
            pin_undo(a);
        }
    }
}
