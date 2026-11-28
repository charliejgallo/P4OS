/*
 * BILLAR - the hands: fingers and gamepads.
 *
 * A finger on the table aims: the shot goes from the cue ball towards
 * the cloth under the finger, and follows it while it moves. The slot on
 * the right is the cue: a finger in it pulls the cue back as far as it
 * goes down, and letting go shoots with that strength (back up to the top
 * and let go, and nothing happens). The wheel on the left turns the aim a
 * little at a time; the ball on the bottom left is where the tip hits
 * (top is follow, bottom draw, the sides side spin; a double tap centres
 * it). With the ball in hand, a finger on the cue ball carries it. Two
 * fingers turn the camera round the table (sideways), tilt it (up and
 * down) and bring it nearer (pinch). During a shot a tap hurries the
 * balls.
 *
 * A gamepad (aos_pad.h, any of them, the phone too): left and right or
 * the stick turn the aim, up and down a little; A held pulls the cue
 * back and letting go shoots; B held with the directions moves the tip;
 * L and R turn the camera, both at once switch to the view from above;
 * with the ball in hand the directions carry it and A sets it down;
 * START pauses; during a shot A hurries the balls.
 *
 * Everything goes to bi_in_t, under in_mx; the worker takes it.
 */
#include "bi_app.h"

#include "aos_gesture.h"
#include "aos_hal.h"

#include <math.h>
#include <string.h>

enum { R_NONE, R_PAUSE, R_SPIN, R_POWER, R_FINE, R_VIEW, R_BEHIND, R_AIM, R_PLACE, R_CAM, R_FAST };

static float s_cam_cx, s_cam_cy, s_cam_d;
static bool  s_cam_on;
static float s_place_ox, s_place_oy;
static float s_power;
static float s_aim_before;
static bool  s_aim_saved;
static bool  s_pad_place;
static float s_pad_power;
static bool  s_pad_pulling, s_b_used, s_lr_both;
static uint32_t s_pad_t;

void bi_input_reset(bi_app_t *a)
{
    memset(a->fing, 0, sizeof a->fing);
    s_cam_on = false;
    s_power = 0;
    s_pad_pulling = false;
    s_pad_power = 0;
    s_pad_place = true;
    s_b_used = s_lr_both = false;
    aos_hal_mutex_lock(a->in_mx);
    a->in.power_on = false;
    a->in.power = 0;
    a->in.turn = 0;
    aos_hal_mutex_unlock(a->in_mx);
}

static bool in_rect(float x, float y, int x0, int y0, int w, int h, int pad)
{
    return x >= (float)(x0 - pad) && x < (float)(x0 + w + pad) && y >= (float)(y0 - pad) && y < (float)(y0 + h + pad);
}

static bool near(float x, float y, float cx, float cy, float r)
{
    return (x - cx) * (x - cx) + (y - cy) * (y - cy) < r * r;
}

static void spin_from(bi_app_t *a, float x, float y)
{
    float sa = (x - (float)HUD_SPIN_X) / (2.0f * HUD_SPIN_R), sb = -(y - (float)HUD_SPIN_Y) / (2.0f * HUD_SPIN_R);
    float l = sqrtf(sa * sa + sb * sb);
    if (l > 0.5f) {
        sa *= 0.5f / l;
        sb *= 0.5f / l;
    }
    a->in.spin_set = true;
    a->in.spin_a = sa;
    a->in.spin_b = sb;
}

static float power_at(float y)
{
    return bi_clampf((y - (float)(HUD_POW_Y + 10)) / (float)(HUD_POW_H - 20), 0, 1);
}

static int classify(bi_app_t *a, float x, float y, bool aiming, int on_table)
{
    const bi_game_t *g = a->game;
    if (near(x, y, HUD_PAUSE_X, HUD_PAUSE_Y, HUD_PAUSE_R)) return R_PAUSE;
    if (in_rect(x, y, HUD_VIEW_X, HUD_BTN_Y, HUD_BTN_W, HUD_BTN_H, 6)) return R_VIEW;
    if (in_rect(x, y, HUD_BEH_X, HUD_BTN_Y, HUD_BTN_W, HUD_BTN_H, 6)) return R_BEHIND;
    if (aiming) {
        if (near(x, y, HUD_SPIN_X, HUD_SPIN_Y, HUD_SPIN_R + 18)) return R_SPIN;
        if (in_rect(x, y, HUD_POW_X, HUD_POW_Y, HUD_POW_W, HUD_POW_H, 14)) return R_POWER;
        if (in_rect(x, y, HUD_FINE_X, HUD_FINE_Y, HUD_FINE_W, HUD_FINE_H, 14)) return R_FINE;
    }
    if (on_table > 0) return R_CAM;
    if (g->state == GS_SHOT) return R_FAST;
    if (aiming && g->in_hand) {
        float r = bi_maxf(a->cue_sr * 2.4f, 64.0f);
        if (near(x, y, a->cue_sx, a->cue_sy, r)) return R_PLACE;
    }
    if (aiming) return R_AIM;
    return R_NONE;
}

void bi_input_touch(bi_app_t *a)
{
    aos_touch_point_t pts[AOS_TOUCH_MAX];
    aos_touch_points_n(pts, AOS_TOUCH_MAX);
    const bi_game_t *g = a->game;
    bool aiming = g->state == GS_AIM && !g->ai[g->cur];
    uint32_t now = lv_tick_get();
    aos_hal_mutex_lock(a->in_mx);
    bi_in_t *in = &a->in;
    int on_table = 0;
    for (int i = 0; i < 5; i++) {
        int r = a->fing[i].role;
        if (a->fing[i].id && (r == R_AIM || r == R_PLACE || r == R_CAM || r == R_NONE || r == R_FAST)) on_table++;
    }
    for (int i = 0; i < AOS_TOUCH_MAX && i < 5; i++) {
        bi_finger_t *f = &a->fing[i];
        const aos_touch_point_t *p = &pts[i];
        float x = (float)p->x, y = (float)p->y;
        if (p->down) {
            if (!f->id || f->id != p->id) {
                memset(f, 0, sizeof *f);
                f->id = p->id ? p->id : 0xFF;
                f->x0 = x;
                f->y0 = y;
                f->t0 = now;
                f->role = classify(a, x, y, aiming, on_table);
                if (f->role == R_AIM || f->role == R_PLACE || f->role == R_CAM || f->role == R_NONE || f->role == R_FAST)
                    on_table++;
                if (f->role == R_AIM && on_table == 1) {
                    /* if a second finger follows, this was the camera, not the aim */
                    s_aim_before = g->aim;
                    s_aim_saved = true;
                }
                if (f->role == R_CAM) {
                    if (s_aim_saved) {
                        in->aim_pt = false;
                        in->aim_set = true;
                        in->aim_abs = s_aim_before;
                        s_aim_saved = false;
                    }
                    /* the finger already down joins the camera */
                    for (int j = 0; j < 5; j++) {
                        if (j != i && a->fing[j].id &&
                            (a->fing[j].role == R_AIM || a->fing[j].role == R_PLACE || a->fing[j].role == R_NONE ||
                             a->fing[j].role == R_FAST))
                            a->fing[j].role = R_CAM;
                    }
                    s_cam_on = false;
                }
                if (f->role == R_PLACE) {
                    s_place_ox = a->cue_sx - x;
                    s_place_oy = a->cue_sy - y;
                }
                if (f->role == R_SPIN) {
                    if (now - a->spin_tap_t < 320) {
                        in->spin_set = true;
                        in->spin_a = in->spin_b = 0;
                        f->role = R_NONE;
                    } else {
                        spin_from(a, x, y);
                    }
                }
                if (f->role == R_POWER) {
                    s_power = power_at(y);
                    in->power_on = true;
                    in->power = s_power;
                }
                if (f->role == R_AIM) {
                    in->aim_pt = true;
                    in->aim_sx = x;
                    in->aim_sy = y;
                }
                f->x = x;
                f->y = y;
                continue;
            }
            float px = f->x, py = f->y;
            f->x = x;
            f->y = y;
            if (!aiming && (f->role == R_SPIN || f->role == R_POWER || f->role == R_FINE || f->role == R_AIM ||
                            f->role == R_PLACE)) {
                f->role = R_NONE;
                in->power_on = false;
                continue;
            }
            switch (f->role) {
            case R_SPIN: spin_from(a, x, y); break;
            case R_POWER:
                s_power = power_at(y);
                in->power_on = true;
                in->power = s_power;
                break;
            case R_FINE: in->aim_delta += (y - py) * 0.00045f; break;
            case R_AIM:
                if (fabsf(x - px) + fabsf(y - py) > 0.5f) {
                    in->aim_pt = true;
                    in->aim_sx = x;
                    in->aim_sy = y;
                }
                break;
            case R_PLACE:
                in->place = true;
                in->place_sx = x + s_place_ox;
                in->place_sy = y + s_place_oy;
                break;
            default: break;
            }
        } else if (f->id) {
            switch (f->role) {
            case R_PAUSE:
                if (near(f->x, f->y, HUD_PAUSE_X, HUD_PAUSE_Y, HUD_PAUSE_R * 1.4f)) a->button_pause = true;
                break;
            case R_VIEW:
                if (in_rect(f->x, f->y, HUD_VIEW_X, HUD_BTN_Y, HUD_BTN_W, HUD_BTN_H, 20)) in->view_cmd = 1;
                break;
            case R_BEHIND:
                if (in_rect(f->x, f->y, HUD_BEH_X, HUD_BTN_Y, HUD_BTN_W, HUD_BTN_H, 20)) in->view_cmd = 2;
                break;
            case R_POWER:
                in->power_on = false;
                in->power = 0;
                if (s_power > 0.015f && aiming) {
                    in->shoot = true;
                    in->shoot_power = s_power;
                }
                s_power = 0;
                break;
            case R_SPIN:
                if (fabsf(f->x - f->x0) + fabsf(f->y - f->y0) < 12) a->spin_tap_t = now;
                break;
            case R_FAST:
                if (fabsf(f->x - f->x0) + fabsf(f->y - f->y0) < 30) in->fast = true;
                break;
            default: break;
            }
            memset(f, 0, sizeof *f);
        }
    }
    bool any = false;
    for (int i = 0; i < 5; i++) any |= a->fing[i].id != 0;
    if (!any) s_aim_saved = false;
    /* two fingers: the camera */
    int c0 = -1, c1 = -1;
    for (int i = 0; i < 5; i++) {
        if (!a->fing[i].id || a->fing[i].role != R_CAM) continue;
        if (c0 < 0) c0 = i;
        else if (c1 < 0) c1 = i;
    }
    if (c0 >= 0 && c1 >= 0) {
        const bi_finger_t *p = &a->fing[c0], *q = &a->fing[c1];
        float cx = (p->x + q->x) * 0.5f, cy = (p->y + q->y) * 0.5f;
        float d = sqrtf((p->x - q->x) * (p->x - q->x) + (p->y - q->y) * (p->y - q->y));
        if (s_cam_on && d > 10 && s_cam_d > 10) {
            in->cam_dyaw += (cx - s_cam_cx) * 0.0055f;
            in->cam_dpitch += (cy - s_cam_cy) * 0.0035f;
            in->cam_zoom += logf(d / s_cam_d);
        }
        s_cam_cx = cx;
        s_cam_cy = cy;
        s_cam_d = d;
        s_cam_on = true;
    } else {
        s_cam_on = false;
    }
    aos_hal_mutex_unlock(a->in_mx);
}

void bi_input_pad(bi_app_t *a)
{
    aos_pad_t *pad = &a->pad;
    if (!pad->connected) return;
    const bi_game_t *g = a->game;
    uint32_t now = lv_tick_get();
    float dt = s_pad_t ? (float)(now - s_pad_t) / 1000.0f : 0.014f;
    s_pad_t = now;
    if (dt > 0.1f) dt = 0.1f;
    if (aos_pad_pressed(pad, AOS_PAD_START)) {
        a->button_pause = true;
        return;
    }
    bool aiming = g->state == GS_AIM && !g->ai[g->cur];
    aos_hal_mutex_lock(a->in_mx);
    bi_in_t *in = &a->in;
    /* the camera: L and R turn it; both together, the view from above */
    bool l = (pad->held & AOS_PAD_L) != 0, r = (pad->held & AOS_PAD_R) != 0;
    if (l && r) {
        if (!s_lr_both) in->view_cmd = 1;
        s_lr_both = true;
    } else {
        if (!l && !r) s_lr_both = false;
        if (!s_lr_both) {
            if (l) in->cam_dyaw -= 1.4f * dt;
            if (r) in->cam_dyaw += 1.4f * dt;
        }
    }
    if (!aiming) {
        if (g->state == GS_SHOT && aos_pad_pressed(pad, AOS_PAD_A)) in->fast = true;
        in->turn = 0;
        s_pad_pulling = false;
        aos_hal_mutex_unlock(a->in_mx);
        return;
    }
    if (!g->in_hand) s_pad_place = true;
    bool placing = g->in_hand && s_pad_place;
    float sx = (float)pad->x / 32767.0f, sy = (float)pad->y / 32767.0f;
    if (fabsf(sx) < 0.15f) sx = 0;
    if (fabsf(sy) < 0.15f) sy = 0;
    if (placing) {
        float step = 0.01f;
        float mx = sx * 0.6f * dt, my = -sy * 0.6f * dt;
        if (pad->repeat & AOS_PAD_LEFT) mx -= step;
        if (pad->repeat & AOS_PAD_RIGHT) mx += step;
        if (pad->repeat & AOS_PAD_UP) my += step;
        if (pad->repeat & AOS_PAD_DOWN) my -= step;
        /* the directions as the camera sees the table */
        float cy = cosf(a->cam.yaw), sn = sinf(a->cam.yaw);
        in->place_dx += mx * cy + my * sn;
        in->place_dy += -mx * sn + my * cy;
        if (aos_pad_pressed(pad, AOS_PAD_A)) s_pad_place = false;
        in->turn = 0;
        aos_hal_mutex_unlock(a->in_mx);
        return;
    }
    if (pad->held & AOS_PAD_B) {
        /* B held: the directions move the tip */
        float da = 0, db = 0;
        if (pad->repeat & AOS_PAD_LEFT) da -= 0.05f;
        if (pad->repeat & AOS_PAD_RIGHT) da += 0.05f;
        if (pad->repeat & AOS_PAD_UP) db += 0.05f;
        if (pad->repeat & AOS_PAD_DOWN) db -= 0.05f;
        da += sx * dt * 0.8f;
        db -= sy * dt * 0.8f;
        if (da != 0 || db != 0) {
            s_b_used = true;
            in->spin_set = true;
            in->spin_a = g->spin_a + da;
            in->spin_b = g->spin_b + db;
        }
        if (s_pad_pulling) {
            s_pad_pulling = false;
            s_pad_power = 0;
            in->power_on = false;
            in->power = 0;
            s_b_used = true;
        }
        in->turn = 0;
    } else {
        if (pad->released & AOS_PAD_B) {
            if (!s_b_used && g->in_hand) s_pad_place = true;
            s_b_used = false;
        }
        /* aim: the stick by speed, the d-pad by quarter degrees (whole ones when held long) */
        in->turn = -sx * 1.1f;
        if (pad->repeat & AOS_PAD_LEFT) in->aim_delta += (pad->pressed & AOS_PAD_LEFT) ? 0.0044f : 0.0175f;
        if (pad->repeat & AOS_PAD_RIGHT) in->aim_delta -= (pad->pressed & AOS_PAD_RIGHT) ? 0.0044f : 0.0175f;
        if (pad->repeat & AOS_PAD_UP) in->aim_delta += 0.0009f;
        if (pad->repeat & AOS_PAD_DOWN) in->aim_delta -= 0.0009f;
    }
    /* A: pull back while held, shoot on letting go */
    if (pad->held & AOS_PAD_A) {
        if (!s_pad_pulling && (pad->pressed & AOS_PAD_A)) {
            s_pad_pulling = true;
            s_pad_power = 0;
        }
        if (s_pad_pulling) {
            s_pad_power = bi_minf(1.0f, s_pad_power + dt / 1.6f);
            in->power_on = true;
            in->power = s_pad_power;
        }
    } else if (s_pad_pulling) {
        s_pad_pulling = false;
        in->power_on = false;
        in->power = 0;
        if (s_pad_power > 0.015f) {
            in->shoot = true;
            in->shoot_power = s_pad_power;
        }
        s_pad_power = 0;
    }
    aos_hal_mutex_unlock(a->in_mx);
}
