/*
 * P4OS - Celulares: the Logcat tab (cel.h).
 *
 * "logcat -v threadtime -T 500" on a stream of its own: the last 500 lines
 * and then everything as it comes, while the phone is connected (also with
 * another tab in front: the timer drains it). Lines are parsed (time, level,
 * tag, message) into a ring of 3000 in PSRAM. The view is a fixed set of
 * rows, as many as fit, filled from the newest line that passes the filters
 * backwards: nothing is built per line. Dragging scrolls back; while it is
 * scrolled or paused the view stays on the same lines as new ones arrive.
 * Tapping a line shows it whole. Guardar writes the lines that pass the
 * filters to the card.
 */
#include "cel.h"

#include "aos_i18n.h"
#include "aos_mono.h"
#include "aos_sys_glyphs.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define LOG_N    3000
#define ROWS_MAX 64

typedef struct {
    uint32_t seq;
    char lvl;
    char time[13];
    char tag[32];
    char msg[160];
} lline_t;

static struct {
    lline_t *ring;          /* PSRAM, LOG_N */
    uint32_t head;          /* the next seq; lines head - LOG_N .. head - 1 */
    int stream;             /* -1 none */
    uint32_t t_start;
    int tries;
    char part[1024];
    int npart;
    bool ended;
    /* filters */
    int min_lvl;            /* index in LEVELS */
    char tag[40], text[40];
    /* the view */
    bool paused;
    int offset;             /* matching lines skipped from the newest */
    uint32_t last_seen;     /* head at the last refresh */
    lv_obj_t *area, *rows[ROWS_MAX], *count, *pause_btn, *pause_lbl, *chips[5], *tag_lbl, *text_lbl;
    int nrows;
    int32_t row_h;
    int32_t drag, drag_total;
    uint32_t shown[ROWS_MAX];   /* seq of each row, UINT32_MAX none */
} L = { .stream = -1, .min_lvl = 0 };

static const char LEVELS[] = "VDIWEF";

static lv_color_t lvl_color(char l)
{
    switch (l) {
    case 'V': return lv_color_hex(0x9AA0A6);
    case 'D': return lv_color_hex(0x6CB6FF);
    case 'I': return lv_color_hex(0x7EE787);
    case 'W': return lv_color_hex(0xF0B72F);
    case 'E': return lv_color_hex(0xFF7B72);
    case 'F': case 'A': return lv_color_hex(0xD2A8FF);
    default: return AOS_C_TEXT;
    }
}

static int lvl_index(char l)
{
    const char *p = strchr(LEVELS, l);
    return p ? (int)(p - LEVELS) : (l == 'A' ? 5 : 2);
}

/* ---- lines in ---- */

static void copy_trim(char *dst, int cap, const char *src, int n)
{
    while (n > 0 && src[0] == ' ') {
        src++;
        n--;
    }
    while (n > 0 && src[n - 1] == ' ') n--;
    if (n >= cap) n = cap - 1;
    if (n < 0) n = 0;
    memcpy(dst, src, n);
    dst[n] = 0;
}

static const char *skip_tok(const char *p)
{
    while (*p == ' ') p++;
    while (*p && *p != ' ') p++;
    return p;
}

/* "11-30 14:02:11.123  1234  1250 I Tag     : message" */
static void add_line(const char *s)
{
    if (!L.ring) return;
    if (!strncmp(s, "--------- ", 10)) return;
    lline_t *ln = &L.ring[L.head % LOG_N];
    memset(ln, 0, sizeof *ln);
    ln->seq = L.head;
    const char *p = s;
    while (*p == ' ') p++;
    const char *t = skip_tok(p);                /* date */
    while (*t == ' ') t++;
    const char *te = skip_tok(t);               /* time */
    const char *q = skip_tok(skip_tok(te));     /* pid, tid */
    while (*q == ' ') q++;
    const char *colon = q[0] && q[1] == ' ' ? strstr(q + 2, ": ") : NULL;
    if (te - t >= 8 && strchr("VDIWEFA", q[0]) && colon) {
        copy_trim(ln->time, sizeof ln->time, t, (int)(te - t));
        ln->lvl = q[0];
        copy_trim(ln->tag, sizeof ln->tag, q + 2, (int)(colon - (q + 2)));
        snprintf(ln->msg, sizeof ln->msg, "%s", colon + 2);
    } else {
        /* a line of something else (an error of logcat itself) */
        ln->lvl = 'I';
        snprintf(ln->msg, sizeof ln->msg, "%s", s);
    }
    L.head++;
}

bool cel_log_running(void) { return L.stream >= 0; }

static void start_with(const char *svc)
{
    if (!L.ring) L.ring = heap_caps_malloc(LOG_N * sizeof *L.ring, MALLOC_CAP_SPIRAM);
    if (!L.ring) return;
    L.stream = cel_open(svc, 256 * 1024, 1024);
    L.t_start = cel_now_ms();
    L.npart = 0;
    L.ended = false;
}

void cel_log_start(void)
{
    if (L.stream >= 0) return;
    L.tries = 0;
    start_with("shell:logcat -v threadtime -T 500");
}

void cel_log_stop(void)
{
    if (L.stream >= 0) cel_close(L.stream);
    L.stream = -1;
}

void cel_log_free(void)
{
    cel_log_stop();
    free(L.ring);
    L.ring = NULL;
    L.head = 0;
    L.offset = 0;
    L.paused = false;
    L.area = NULL;
}

void cel_log_pump(void)
{
    if (L.stream < 0) return;
    static char buf[16 * 1024];
    for (int round = 0; round < 6; round++) {
        int n = cel_read(L.stream, buf, sizeof buf, 0);
        if (n < 0) {
            cel_close(L.stream);
            L.stream = -1;
            /* an old logcat has no -T: once more without it */
            if (L.tries == 0 && cel_now_ms() - L.t_start < 3000 && cel_adb_state() == CEL_ONLINE) {
                L.tries = 1;
                start_with("shell:logcat -v threadtime");
            } else L.ended = true;
            return;
        }
        if (n == 0) return;
        for (int i = 0; i < n; i++) {
            char c = buf[i];
            if (c == '\r') continue;
            if (c == '\n') {
                L.part[L.npart] = 0;
                if (L.npart) add_line(L.part);
                L.npart = 0;
            } else if (L.npart < (int)sizeof L.part - 1) {
                L.part[L.npart++] = c;
            }
        }
    }
}

/* ---- filters ---- */

static bool has_ci(const char *hay, const char *needle)
{
    if (!needle[0]) return true;
    size_t n = strlen(needle);
    for (const char *p = hay; *p; p++) {
        size_t i = 0;
        while (i < n && p[i]) {
            char a = p[i], b = needle[i];
            if (a >= 'A' && a <= 'Z') a += 32;
            if (b >= 'A' && b <= 'Z') b += 32;
            if (a != b) break;
            i++;
        }
        if (i == n) return true;
    }
    return false;
}

static bool passes(const lline_t *ln)
{
    if (lvl_index(ln->lvl) < L.min_lvl) return false;
    if (L.tag[0] && !has_ci(ln->tag, L.tag)) return false;
    if (L.text[0] && !has_ci(ln->msg, L.text) && !has_ci(ln->tag, L.text)) return false;
    return true;
}

static uint32_t oldest(void) { return L.head > LOG_N ? L.head - LOG_N : 0; }

/* ---- the view ---- */

static void fill_rows(void)
{
    if (!L.area) return;
    char text[220];
    int skip = L.offset;
    int r = L.nrows - 1;
    uint32_t s = L.head;
    while (r >= 0 && s > oldest() && L.ring) {
        s--;
        const lline_t *ln = &L.ring[s % LOG_N];
        if (!passes(ln)) continue;
        if (skip > 0) {
            skip--;
            continue;
        }
        if (L.shown[r] != s) {
            /* the time without the date's month nor the milliseconds' tail */
            const char *tm = ln->time;
            snprintf(text, sizeof text, "%.8s %c %s: %s", tm, ln->lvl, ln->tag, ln->msg);
            lv_label_set_text(L.rows[r], text);
            lv_obj_set_style_text_color(L.rows[r], lvl_color(ln->lvl), 0);
            L.shown[r] = s;
        }
        r--;
    }
    for (; r >= 0; r--)
        if (L.shown[r] != UINT32_MAX) {
            lv_label_set_text(L.rows[r], "");
            L.shown[r] = UINT32_MAX;
        }
}

static void update_count(void)
{
    if (!L.count) return;
    char b[96];
    uint32_t have = L.head - oldest();
    if (!L.ring || (L.stream < 0 && !have)) snprintf(b, sizeof b, "%s", L.ended ? _("logcat terminó") : "");
    else if (L.offset) snprintf(b, sizeof b, _("%u líneas · %d más nuevas abajo"), (unsigned)have, L.offset);
    else snprintf(b, sizeof b, _("%u líneas"), (unsigned)have);
    lv_label_set_text(L.count, b);
}

static void refilter(void)
{
    L.offset = 0;
    for (int i = 0; i < L.nrows; i++) L.shown[i] = UINT32_MAX - 1;
    fill_rows();
    update_count();
}

void cel_log_refresh(void)
{
    if (!L.area) return;
    if (L.stream < 0 && !L.ended && cel_adb_state() == CEL_ONLINE && !L.paused) cel_log_start();
    /* scrolled back or paused: stay on the same lines */
    if ((L.offset > 0 || L.paused) && L.ring) {
        uint32_t from = L.last_seen > oldest() ? L.last_seen : oldest();
        for (uint32_t s = from; s < L.head; s++)
            if (passes(&L.ring[s % LOG_N])) L.offset++;
    }
    L.last_seen = L.head;
    fill_rows();
    update_count();
}

static void area_cb(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_PRESSED) {
        L.drag = L.drag_total = 0;
    } else if (c == LV_EVENT_PRESSING) {
        lv_point_t v;
        lv_indev_get_vect(lv_indev_active(), &v);
        L.drag += v.y;
        L.drag_total += v.y < 0 ? -v.y : v.y;
        int steps = L.drag / L.row_h;
        if (steps) {
            L.drag -= steps * L.row_h;
            L.offset += steps;
            if (L.offset < 0) L.offset = 0;
            L.last_seen = L.head;
            fill_rows();
            update_count();
        }
    } else if (c == LV_EVENT_CLICKED && L.drag_total < 12) {
        lv_point_t pt;
        lv_indev_get_point(lv_indev_active(), &pt);
        lv_area_t a;
        lv_obj_get_coords(L.area, &a);
        int r = (pt.y - a.y1 - 6) / L.row_h;
        if (r < 0 || r >= L.nrows || L.shown[r] >= UINT32_MAX - 1 || !L.ring) return;
        const lline_t *ln = &L.ring[L.shown[r] % LOG_N];
        if (ln->seq != L.shown[r]) return;
        char title[64], body[260];
        snprintf(title, sizeof title, "%c · %s", ln->lvl, ln->tag[0] ? ln->tag : "logcat");
        snprintf(body, sizeof body, "%s  %s: %s", ln->time, ln->tag, ln->msg);
        lv_obj_t *b = cel_sheet_open(title);
        lv_obj_t *l = aos_label(b, body, &aos_mono_22, lvl_color(ln->lvl));
        lv_obj_set_width(l, LV_PCT(100));
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
        aos_ui_clip_set(body);
        aos_label(b, _("Copiada al portapapeles."), aos_font_small, AOS_C_DIM);
    }
}

static void set_pause_look(void)
{
    if (!L.pause_btn) return;
    lv_label_set_text(L.pause_lbl, L.paused ? AOS_SYM_PLAY : AOS_SYM_PAUSE);
    if (L.paused) lv_obj_add_state(L.pause_btn, LV_STATE_CHECKED);
    else lv_obj_remove_state(L.pause_btn, LV_STATE_CHECKED);
}

static void pause_cb(lv_event_t *e)
{
    (void)e;
    L.paused = !L.paused;
    if (!L.paused) L.offset = 0;
    L.last_seen = L.head;
    set_pause_look();
    refilter();
}

static void clear_cb(lv_event_t *e)
{
    (void)e;
    /* forget what is here; the phone's own buffer stays */
    if (L.ring) L.head = L.last_seen = L.head + LOG_N;
    L.offset = 0;
    refilter();
}

static void stamp(char *out, int cap)
{
    time_t t = time(NULL);
    struct tm tm;
    if (aos_hal_time_is_valid() && localtime_r(&t, &tm))
        snprintf(out, cap, "%04d%02d%02d-%02d%02d%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour,
                 tm.tm_min, tm.tm_sec);
    else snprintf(out, cap, "t%u", (unsigned)(cel_now_ms() / 1000));
}

static void save_cb(lv_event_t *e)
{
    (void)e;
    const char *dir = cel_card_dir();
    if (!dir || !L.ring) {
        aos_ui_toast(_("No hay tarjeta"), 1800);
        return;
    }
    char st[24], path[200];
    stamp(st, sizeof st);
    snprintf(path, sizeof path, "%s/logcat-%s.txt", dir, st);
    FILE *f = fopen(path, "w");
    if (!f) {
        aos_ui_toast(_("No se pudo escribir en la tarjeta"), 1800);
        return;
    }
    int n = 0;
    for (uint32_t s = oldest(); s < L.head; s++) {
        const lline_t *ln = &L.ring[s % LOG_N];
        if (!passes(ln)) continue;
        fprintf(f, "%s %c %s: %s\n", ln->time, ln->lvl, ln->tag, ln->msg);
        n++;
    }
    fclose(f);
    char m[160];
    snprintf(m, sizeof m, _("%d líneas en /%s/logcat-%s.txt"), n, CEL_DIR, st);
    aos_ui_toast(m, 2500);
}

static void chip_look(void)
{
    for (int i = 0; i < 5; i++) {
        if (!L.chips[i]) continue;
        bool on = i == L.min_lvl;
        lv_obj_set_style_bg_color(L.chips[i], on ? lvl_color(LEVELS[i]) : AOS_C_CARD2, 0);
        lv_obj_set_style_text_color(lv_obj_get_child(L.chips[i], 0), on ? lv_color_black() : lvl_color(LEVELS[i]), 0);
    }
}

static void chip_cb(lv_event_t *e)
{
    L.min_lvl = (int)(intptr_t)lv_event_get_user_data(e);
    chip_look();
    refilter();
}

static void filter_look(void)
{
    if (L.tag_lbl) lv_label_set_text(L.tag_lbl, L.tag[0] ? L.tag : _("Etiqueta"));
    if (L.text_lbl) lv_label_set_text(L.text_lbl, L.text[0] ? L.text : _("Buscar"));
}

static void tag_done(const char *v)
{
    snprintf(L.tag, sizeof L.tag, "%s", v);
    cel_ui_set_tab(CEL_TAB_LOG);
}

static void text_done(const char *v)
{
    snprintf(L.text, sizeof L.text, "%s", v);
    cel_ui_set_tab(CEL_TAB_LOG);
}

static void tag_cb(lv_event_t *e)
{
    (void)e;
    cel_text_entry(_("Filtrar por etiqueta"), L.tag, "ActivityManager", LV_KEYBOARD_MODE_TEXT_LOWER, tag_done);
}

static void text_cb(lv_event_t *e)
{
    (void)e;
    cel_text_entry(_("Buscar en los mensajes"), L.text, "Exception", LV_KEYBOARD_MODE_TEXT_LOWER, text_done);
}

static lv_obj_t *pill(lv_obj_t *parent, const char *text, lv_event_cb_t cb, void *ud, lv_obj_t **lbl)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, LV_SIZE_CONTENT, 64);
    lv_obj_set_style_pad_hor(b, 18, 0);
    lv_obj_set_style_radius(b, 32, 0);
    lv_obj_set_style_bg_color(b, AOS_C_CARD2, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    lv_obj_t *l = aos_label(b, text, aos_font_small, AOS_C_TEXT);
    lv_obj_set_style_max_width(l, 220, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_center(l);
    if (lbl) *lbl = l;
    return b;
}

void cel_log_build(lv_obj_t *p)
{
    memset(L.chips, 0, sizeof L.chips);
    lv_obj_t *bar = lv_obj_create(p);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(bar, 8, 0);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
    for (int i = 0; i < 5; i++) {
        char t[2] = { LEVELS[i], 0 };
        L.chips[i] = pill(bar, t, chip_cb, (void *)(intptr_t)i, NULL);
        lv_obj_set_width(L.chips[i], 58);
        lv_obj_set_style_pad_hor(L.chips[i], 0, 0);
        lv_obj_set_style_text_font(lv_obj_get_child(L.chips[i], 0), &aos_mono_22, 0);
    }
    pill(bar, "", tag_cb, NULL, &L.tag_lbl);
    pill(bar, "", text_cb, NULL, &L.text_lbl);
    L.pause_btn = cel_btn(bar, AOS_SYM_PAUSE, NULL, pause_cb, NULL);
    L.pause_lbl = lv_obj_get_child(L.pause_btn, 0);
    lv_obj_set_style_bg_color(L.pause_btn, AOS_C_ORANGE, LV_STATE_CHECKED);
    lv_obj_set_height(L.pause_btn, 64);
    lv_obj_set_height(cel_btn(bar, AOS_SYM_DELETE, NULL, clear_cb, NULL), 64);
    lv_obj_set_height(cel_btn(bar, AOS_SYM_DOWNLOAD, NULL, save_cb, NULL), 64);
    cel_forget_on_delete(L.pause_btn, &L.pause_btn);
    /* how many there are, after the buttons (on their row, or one of its own) */
    L.count = aos_label(bar, "", aos_font_caption, AOS_C_DIM);
    lv_obj_set_flex_grow(L.count, 1);
    lv_obj_set_style_pad_left(L.count, 8, 0);
    cel_forget_on_delete(L.count, &L.count);
    chip_look();
    filter_look();
    set_pause_look();
    lv_obj_update_layout(bar);
    int32_t y = lv_obj_get_height(bar) + 10;

    L.area = lv_obj_create(p);
    lv_obj_remove_style_all(L.area);
    lv_obj_set_pos(L.area, 0, y);
    int32_t ah = CEL_UI.ch - y;
    lv_obj_set_size(L.area, LV_PCT(100), ah);
    lv_obj_set_style_bg_color(L.area, lv_color_hex(0x05070A), 0);
    lv_obj_set_style_bg_opa(L.area, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(L.area, 16, 0);
    lv_obj_set_style_clip_corner(L.area, true, 0);
    lv_obj_add_flag(L.area, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(L.area, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(L.area, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(L.area, area_cb, LV_EVENT_ALL, NULL);
    cel_forget_on_delete(L.area, &L.area);
    L.row_h = lv_font_get_line_height(&aos_mono_18) + 4;
    L.nrows = (ah - 12) / L.row_h;
    if (L.nrows > ROWS_MAX) L.nrows = ROWS_MAX;
    for (int i = 0; i < L.nrows; i++) {
        lv_obj_t *r = lv_label_create(L.area);
        lv_obj_set_style_text_font(r, &aos_mono_18, 0);
        lv_label_set_long_mode(r, LV_LABEL_LONG_MODE_CLIP);
        lv_obj_set_size(r, CEL_UI.cw - 20, L.row_h);
        lv_obj_set_pos(r, 10, 6 + i * L.row_h);
        lv_label_set_text(r, "");
        aos_make_decorative(r);
        L.rows[i] = r;
        L.shown[i] = UINT32_MAX;
    }
    L.last_seen = L.head;
    if (L.stream < 0 && cel_adb_state() == CEL_ONLINE) {
        L.ended = false;
        cel_log_start();
    }
    fill_rows();
    update_count();
}

/* the page: the last lines as "seq\tlevel\ttime\ttag\tmessage\n", the
 * newest last; it keeps what it has and adds what is newer */
void cel_log_web_text(char **out, int *len)
{
    *out = NULL;
    *len = 0;
    if (!L.ring) return;
    int cap = AOS_LIVE_BLOB_MAX - 256;
    char *b = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
    if (!b) return;
    uint32_t from = L.head > 300 ? L.head - 300 : 0;
    if (from < oldest()) from = oldest();
    int n = 0;
    for (uint32_t s = from; s < L.head && n < cap - 260; s++) {
        const lline_t *ln = &L.ring[s % LOG_N];
        n += snprintf(b + n, cap - n, "%u\t%c\t%s\t%s\t%s\n", (unsigned)s, ln->lvl ? ln->lvl : '?', ln->time, ln->tag,
                      ln->msg);
    }
    *out = b;
    *len = n;
}
