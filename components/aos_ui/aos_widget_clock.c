/*
 * P4OS - the home screen's clock widget, in several faces (2026-12-05).
 *
 * The widget's arg says which face: "" (or "digital") the time and the date
 * as before, "analog" a dial with hands, "cards" a digit on each card as a
 * split-flap clock, "seconds" the time with its seconds, "calendar" a
 * calendar's sheet beside the time. Each fits the four sizes the edit sheet
 * offers it: 4x1 (a strip), 2x2, 4x2 and 4x4.
 *
 * aos_clock_widget_tick() runs once a second for every clock on the page
 * (aos_home.c). It changes an object only when what it shows changed: the
 * seconds face every second, the others once a minute, so an idle home
 * screen redraws nothing (a label set to its own text every second still
 * invalidates its area).
 *
 * The state is a calloc kept in the card's user data, freed by the home
 * screen when the card goes (PSRAM on the board, as every malloc there).
 */
#include "aos_internal.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_fonts.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum { F_DIGITAL, F_ANALOG, F_CARDS, F_SECONDS, F_CALENDAR } face_t;

typedef struct {
    face_t    face;
    int       last_min, last_sec, last_day;     /* -1: not shown yet */
    lv_obj_t *time, *date, *sec;
    lv_obj_t *hour, *minute;                    /* analog */
    lv_obj_t *digit[4];                         /* cards */
    lv_obj_t *cal_head, *cal_day;               /* calendar */
} clk_t;

static const struct { const char *value, *label, *detail; face_t face; } FACES[] = {
    { "analog",   N_("Analógico"),     N_("Con agujas"),                  F_ANALOG },
    { "cards",    N_("Tarjetas"),      N_("Cada número en su tarjeta"),   F_CARDS },
    { "seconds",  N_("Con segundos"),  N_("La hora y sus segundos"),      F_SECONDS },
    { "calendar", N_("Calendario"),    N_("La hoja del día y la hora"),   F_CALENDAR },
};
#define NFACES ((int)(sizeof FACES / sizeof FACES[0]))

int aos_clock_faces(aos_widget_choice_t *out, int max)
{
    int n = 0;
    for (int i = 0; i < NFACES && n < max; i++, n++) {
        memset(&out[n], 0, sizeof out[n]);
        snprintf(out[n].value, sizeof out[n].value, "%s", FACES[i].value);
        snprintf(out[n].label, sizeof out[n].label, "%s", _(FACES[i].label));
        snprintf(out[n].detail, sizeof out[n].detail, "%s", _(FACES[i].detail));
    }
    return n;
}

static face_t face_of(const char *arg)
{
    for (int i = 0; arg && i < NFACES; i++)
        if (!strcmp(arg, FACES[i].value)) return FACES[i].face;
    return F_DIGITAL;
}

static int32_t text_w(const lv_font_t *f, const char *s)
{
    int32_t w = 0;
    for (; *s; s++) w += lv_font_get_glyph_width(f, (uint32_t)(unsigned char)*s, 0);
    return w;
}

/* the biggest of the numeral fonts whose 'sample' fits in h x w pixels */
static const lv_font_t *fit(int32_t h, int32_t w, const char *sample)
{
    const lv_font_t *fs[] = { &aos_inter_num_144, &aos_inter_num_96, aos_font_huge, aos_font_title };
    for (int i = 0; i < 4; i++)
        if (lv_font_get_line_height(fs[i]) <= h && text_w(fs[i], sample) <= w) return fs[i];
    return aos_font_body;
}

static const lv_font_t *num_font(int32_t h) { return fit(h, INT32_MAX / 2, "0"); }

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_label_set_text(l, "");
    return l;
}

static lv_obj_t *box(lv_obj_t *parent, int32_t w, int32_t h)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, w, h);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    return b;
}

#define C_SOFT lv_color_hex(0xDDE6F0)

/* ---- faces ---------------------------------------------------------------- */

static void make_digital(clk_t *c, lv_obj_t *card, int32_t iw, int32_t ih)
{
    if (ih < 160) {         /* the strip: the time on the left, the date on the right */
        c->time = label(card, num_font(ih), lv_color_white());
        lv_obj_align(c->time, LV_ALIGN_LEFT_MID, 0, 0);
        c->date = label(card, aos_font_title, C_SOFT);
        lv_obj_align(c->date, LV_ALIGN_RIGHT_MID, 0, 0);
        return;
    }
    const lv_font_t *fd = ih >= 400 ? aos_font_title : aos_font_body;
    c->time = label(card, fit(ih - lv_font_get_line_height(fd) - 8, iw, "00:00"), lv_color_white());
    lv_obj_align(c->time, LV_ALIGN_TOP_LEFT, 0, -4);
    c->date = label(card, fd, C_SOFT);
    lv_obj_align(c->date, LV_ALIGN_BOTTOM_LEFT, 0, 0);
}

static void make_analog(clk_t *c, lv_obj_t *card, int32_t iw, int32_t ih)
{
    int32_t d = iw < ih ? iw : ih;
    bool side = iw - d >= 180;              /* room for the date beside the dial */
    lv_obj_t *dial = box(card, d, d);
    lv_obj_set_style_radius(dial, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(dial, lv_color_hex(0x1C1C1E), 0);
    lv_obj_set_style_bg_opa(dial, LV_OPA_80, 0);
    lv_obj_set_style_border_color(dial, lv_color_white(), 0);
    lv_obj_set_style_border_opa(dial, LV_OPA_20, 0);
    lv_obj_set_style_border_width(dial, d >= 200 ? 3 : 2, 0);
    lv_obj_align(dial, side ? LV_ALIGN_LEFT_MID : LV_ALIGN_CENTER, 0, 0);
    /* the twelve marks, the quarters longer */
    for (int i = 0; i < 12; i++) {
        bool q = i % 3 == 0;
        int32_t len = d * (q ? 10 : 6) / 100, wid = d >= 200 ? (q ? 6 : 3) : (q ? 4 : 2);
        int32_t r = d / 2 - d * 5 / 100 - len / 2;
        int32_t a = i * 30;
        lv_obj_t *m = box(dial, wid, len);
        lv_obj_set_style_bg_color(m, q ? lv_color_white() : C_SOFT, 0);
        lv_obj_set_style_bg_opa(m, q ? LV_OPA_COVER : LV_OPA_60, 0);
        lv_obj_set_style_radius(m, wid / 2, 0);
        lv_obj_align(m, LV_ALIGN_CENTER, (int32_t)lv_trigo_sin((int16_t)a) * r / LV_TRIGO_SIN_MAX,
                     -(int32_t)lv_trigo_cos((int16_t)a) * r / LV_TRIGO_SIN_MAX);
        lv_obj_set_style_transform_pivot_x(m, wid / 2, 0);
        lv_obj_set_style_transform_pivot_y(m, len / 2, 0);
        lv_obj_set_style_transform_rotation(m, a * 10, 0);
    }
    c->hour = aos_hand_create(dial, d >= 200 ? 10 : 6, d * 26 / 100, lv_color_white());
    c->minute = aos_hand_create(dial, d >= 200 ? 6 : 4, d * 38 / 100, lv_color_white());
    lv_obj_t *hub = box(dial, d / 14, d / 14);
    lv_obj_set_style_radius(hub, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(hub, AOS_C_ACCENT, 0);
    lv_obj_set_style_bg_opa(hub, LV_OPA_COVER, 0);
    lv_obj_center(hub);
    if (side) {
        lv_obj_t *col = box(card, iw - d - 24, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(col, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
        lv_obj_align(col, LV_ALIGN_RIGHT_MID, 0, 0);
        c->time = label(col, ih < 160 ? aos_font_title : aos_font_huge, lv_color_white());
        c->date = label(col, ih < 160 ? aos_font_body : aos_font_title, C_SOFT);
    }
}

static lv_obj_t *flip_card(lv_obj_t *parent, int32_t w, int32_t h, lv_obj_t **digit)
{
    lv_obj_t *b = box(parent, w, h);
    lv_obj_set_style_radius(b, w / 7, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x2C2C2E), 0);
    lv_obj_set_style_bg_grad_color(b, lv_color_hex(0x1A1A1C), 0);
    lv_obj_set_style_bg_grad_dir(b, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    *digit = label(b, num_font(h * 92 / 100), lv_color_white());
    lv_obj_center(*digit);
    lv_obj_t *cut = box(b, w, h >= 120 ? 3 : 2);    /* the flap's split */
    lv_obj_set_style_bg_color(cut, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(cut, LV_OPA_70, 0);
    lv_obj_center(cut);
    return b;
}

static void make_cards(clk_t *c, lv_obj_t *card, int32_t iw, int32_t ih)
{
    int32_t gap = iw >= 400 ? 12 : 10;
    if (iw < 400 || ih >= 400) {    /* 2x2 and 4x4: the hours above, the minutes below */
        const lv_font_t *fd = aos_font_title;
        int32_t date_h = ih >= 400 ? lv_font_get_line_height(fd) + 10 : 0;
        int32_t cw = (iw - gap) / 2, ch = (ih - date_h - gap) / 2;
        for (int i = 0; i < 4; i++) {
            lv_obj_t *b = flip_card(card, cw, ch, &c->digit[i]);
            lv_obj_align(b, LV_ALIGN_TOP_LEFT, (i % 2) * (cw + gap), (i / 2) * (ch + gap));
        }
        if (date_h) {
            c->date = label(card, fd, C_SOFT);
            lv_obj_align(c->date, LV_ALIGN_BOTTOM_LEFT, 0, 0);
        }
        return;
    }
    bool strip = ih < 160;
    int32_t date_h = strip ? 0 : lv_font_get_line_height(ih >= 400 ? aos_font_title : aos_font_body) + 10;
    int32_t colon = iw / 14;
    int32_t cw = (iw - colon - 3 * gap) / 4, ch = ih - date_h;
    if (ch > cw * 3 / 2) ch = cw * 3 / 2;
    lv_obj_t *row = box(card, iw, ch);
    lv_obj_align(row, strip ? LV_ALIGN_LEFT_MID : LV_ALIGN_TOP_LEFT, 0, 0);
    for (int i = 0; i < 4; i++) {
        lv_obj_t *b = flip_card(row, cw, ch, &c->digit[i]);
        lv_obj_align(b, LV_ALIGN_LEFT_MID, i * (cw + gap) + (i >= 2 ? colon + gap : 0), 0);
    }
    lv_obj_t *dots = label(row, num_font(ch * 7 / 10), C_SOFT);
    lv_label_set_text(dots, ":");
    lv_obj_set_width(dots, colon + gap);
    lv_obj_set_style_text_align(dots, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(dots, LV_ALIGN_LEFT_MID, 2 * cw + gap, -ch / 20);
    if (!strip) {
        c->date = label(card, ih >= 400 ? aos_font_title : aos_font_body, C_SOFT);
        lv_obj_align(c->date, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    }
}

static void make_seconds(clk_t *c, lv_obj_t *card, int32_t iw, int32_t ih)
{
    bool strip = ih < 160;
    const lv_font_t *fd = ih >= 400 ? aos_font_title : aos_font_body;
    const lv_font_t *f = strip ? num_font(ih)
                       : fit(ih - lv_font_get_line_height(fd) - 8, iw * (iw < 400 ? 66 : 78) / 100, "00:00");
    lv_obj_t *row = box(card, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_column(row, 6, 0);
    lv_obj_align(row, strip ? LV_ALIGN_LEFT_MID : LV_ALIGN_TOP_LEFT, 0, 0);
    c->time = label(row, f, lv_color_white());
    /* the seconds a size down, in the accent, sitting on the same line */
    const lv_font_t *fs = f == &aos_inter_num_144 ? &aos_inter_num_96 : f == &aos_inter_num_96 ? aos_font_huge : aos_font_title;
    c->sec = label(row, fs, AOS_C_ACCENT);
    lv_obj_set_style_pad_bottom(c->sec, lv_font_get_line_height(f) / 14, 0);
    c->date = label(card, strip ? aos_font_title : fd, C_SOFT);
    lv_obj_align(c->date, strip ? LV_ALIGN_RIGHT_MID : LV_ALIGN_BOTTOM_LEFT, 0, 0);
}

static void make_calendar(clk_t *c, lv_obj_t *card, int32_t iw, int32_t ih)
{
    bool strip = ih < 160, stack = !strip && (iw < 400 || ih >= 400);  /* 2x2, 4x4: the time under the sheet */
    int32_t sh = stack ? ih * 64 / 100 : ih;
    int32_t sw = sh * 88 / 100;
    if (sw > iw) sw = iw;
    lv_obj_t *sheet = box(card, sw, sh);
    lv_obj_set_style_radius(sheet, sw / 7, 0);
    lv_obj_set_style_bg_color(sheet, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(sheet, LV_OPA_COVER, 0);
    lv_obj_set_style_clip_corner(sheet, true, 0);
    lv_obj_align(sheet, stack ? LV_ALIGN_TOP_MID : LV_ALIGN_LEFT_MID, 0, 0);
    int32_t hh = sh * 24 / 100;
    lv_obj_t *head = box(sheet, sw, hh);
    lv_obj_set_style_bg_color(head, AOS_C_RED, 0);
    lv_obj_set_style_bg_opa(head, LV_OPA_COVER, 0);
    lv_obj_align(head, LV_ALIGN_TOP_MID, 0, 0);
    c->cal_head = label(head, hh >= 40 ? aos_font_title : hh >= 28 ? aos_font_body : aos_font_small, lv_color_white());
    lv_obj_center(c->cal_head);
    c->cal_day = label(sheet, num_font((sh - hh) * 90 / 100), lv_color_hex(0x1C1C1E));
    lv_obj_align(c->cal_day, LV_ALIGN_CENTER, 0, hh / 2);
    if (stack) {
        int32_t room = ih - sh - 8;
        if (iw >= 400) {        /* 4x4: the time and the date side by side under the sheet */
            c->time = label(card, fit(room, iw * 55 / 100, "00:00"), lv_color_white());
            lv_obj_align(c->time, LV_ALIGN_BOTTOM_LEFT, 0, 0);
            c->date = label(card, aos_font_title, C_SOFT);
            lv_obj_align(c->date, LV_ALIGN_BOTTOM_RIGHT, 0, -8);
        } else {
            c->time = label(card, fit(room, iw, "00:00"), lv_color_white());
            lv_obj_align(c->time, LV_ALIGN_BOTTOM_MID, 0, 0);
        }
        return;
    }
    lv_obj_t *col = box(card, iw - sw - 24, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(col, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_align(col, LV_ALIGN_RIGHT_MID, 0, 0);
    c->time = label(col, fit(strip ? ih * 70 / 100 : ih * 60 / 100, iw - sw - 24, "00:00"), lv_color_white());
    c->date = label(col, strip ? aos_font_body : aos_font_title, C_SOFT);
}

/* ---- the widget ------------------------------------------------------------ */

void aos_clock_widget_create(lv_obj_t *card, int32_t w, int32_t h, const char *arg)
{
    clk_t *c = calloc(1, sizeof *c);
    if (!c) return;
    lv_obj_set_user_data(card, c);
    c->face = face_of(arg);
    c->last_min = c->last_sec = c->last_day = -1;
    int32_t pad = lv_obj_get_style_pad_left(card, 0);
    int32_t iw = w - 2 * pad, ih = h - 2 * pad;
    switch (c->face) {
    case F_ANALOG:   make_analog(c, card, iw, ih); break;
    case F_CARDS:    make_cards(c, card, iw, ih); break;
    case F_SECONDS:  make_seconds(c, card, iw, ih); break;
    case F_CALENDAR: make_calendar(c, card, iw, ih); break;
    default:         make_digital(c, card, iw, ih); break;
    }
    aos_make_decorative(card);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);       /* the card itself still takes the touch */
    aos_clock_widget_tick(card);
}

void aos_clock_widget_tick(lv_obj_t *card)
{
    clk_t *c = lv_obj_get_user_data(card);
    if (!c) return;
    struct tm t;
    aos_hal_time_now(&t);
    bool valid = aos_hal_time_is_valid();
    int min = valid ? t.tm_hour * 60 + t.tm_min : -2;
    if (c->sec && valid && t.tm_sec != c->last_sec) {
        c->last_sec = t.tm_sec;
        lv_label_set_text_fmt(c->sec, ":%02d", t.tm_sec);
    }
    if (min == c->last_min && t.tm_yday == c->last_day) return;
    c->last_min = min;
    c->last_day = t.tm_yday;

    char hm[8];
    if (valid) snprintf(hm, sizeof hm, "%d:%02d", t.tm_hour, t.tm_min);
    else snprintf(hm, sizeof hm, "--:--");
    if (c->time) lv_label_set_text(c->time, hm);
    if (c->sec && !valid) lv_label_set_text(c->sec, "");
    if (c->date) lv_label_set_text_fmt(c->date, "%s %d %s", aos_day_name(t.tm_wday), t.tm_mday, aos_month_name(t.tm_mon));
    if (c->hour) {
        int h12 = valid ? t.tm_hour % 12 : 10, m = valid ? t.tm_min : 10;
        aos_hand_set_angle(c->hour, (h12 * 300) + m * 5);        /* tenths of a degree */
        aos_hand_set_angle(c->minute, m * 60);
    }
    if (c->digit[0]) {
        char d[5];
        if (valid) snprintf(d, sizeof d, "%02d%02d", t.tm_hour, t.tm_min);
        else snprintf(d, sizeof d, "----");
        for (int i = 0; i < 4; i++) {
            char s[2] = { d[i], 0 };
            lv_label_set_text(c->digit[i], s);
        }
    }
    if (c->cal_day) {
        lv_label_set_text(c->cal_head, aos_day_name(t.tm_wday));
        lv_label_set_text_fmt(c->cal_day, "%d", t.tm_mday);
    }
}
