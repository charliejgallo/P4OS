/*
 * P4OS - Central MQTT: Explorar. The topics as a tree, one level at a time:
 * the folders say how many topics and messages they hold and when the last
 * one came, the topics show their last value; a row lights up when a
 * message lands in it. A search turns it into a flat list of every topic
 * with that text in its name, and the chips keep only the retained ones,
 * the numbers, JSON or text.
 *
 * A topic opens into its detail: the facts (QoS, retained, how many, when,
 * how big), a chart of its numbers (the payload itself, or the fields of a
 * JSON object, one at a time), the value with JSON put in lines, and its
 * last values. Standing, the detail is a sheet; lying down, it is the right
 * half of the page.
 *
 * The rows are made again only when the level's shape changes (a topic or
 * a folder more or less); otherwise their texts are updated in place, and
 * never while a finger is down (the row pressed would go away).
 */
#include "mqx.h"

#include <math.h>

#define ROWS_MAX    300
#define ROW_H       96
#define REFRESH_MS  500
#define FLASH_MS    900

typedef struct {
    lv_obj_t *obj, *name, *sub, *age, *dot;
    char      key[96];
    bool      folder;
    uint32_t  seq;
} row_t;

static struct {
    char        path[MQX_TOPIC];
    mqx_view_t  view;
    /* the page */
    lv_obj_t   *status_dot, *status, *path_row, *path_lbl, *list, *more, *empty;
    lv_obj_t   *find_ta, *chips[5];
    int32_t     list_w;
    row_t      *rows;
    int         nrows;
    mqx_node_t *nodes;
    uint32_t    ver, t_refresh;
    bool        dirty;
    /* the detail */
    char        sel[MQX_TOPIC];
    lv_obj_t   *det;                    /* its column: the sheet's or the right panel */
    lv_obj_t   *chart;
    lv_chart_series_t *ser;
    int         ser_i;
    uint32_t    det_seq;
    bool        det_side;
} T;

static void detail_fill(void);
static void list_refresh(bool force);

static void ensure_mem(void)
{
    if (!T.rows) T.rows = mqx_alloc(sizeof(row_t) * ROWS_MAX);
    if (!T.nodes) T.nodes = mqx_alloc(sizeof(mqx_node_t) * ROWS_MAX);
}

void mqx_tree_reset(void)
{
    T.path[0] = 0;
    T.sel[0] = 0;
    T.view.find[0] = 0;
}

/* ---- the detail ---------------------------------------------------------------------------- */

static const char *kind_text(int k)
{
    switch (k) {
    case MQX_K_NUMBER: return _("Número");
    case MQX_K_JSON:   return "JSON";
    case MQX_K_BINARY: return _("Binario");
    case MQX_K_EMPTY:  return _("Vacío");
    default:           return _("Texto");
    }
}

static lv_color_t kind_color(int k)
{
    switch (k) {
    case MQX_K_NUMBER: return AOS_C_PURPLE;
    case MQX_K_JSON:   return AOS_C_TEAL;
    case MQX_K_BINARY: return AOS_C_ORANGE;
    default:           return AOS_C_DIM;
    }
}

static void fact(lv_obj_t *parent, const char *t, lv_color_t bg)
{
    lv_obj_t *b = mqx_box(parent, LV_SIZE_CONTENT, 48);
    lv_obj_set_style_radius(b, 24, 0);
    lv_obj_set_style_pad_hor(b, 18, 0);
    lv_obj_set_style_bg_color(b, bg, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_t *l = aos_label(b, t, aos_font_caption, AOS_C_TEXT);
    lv_obj_center(l);
    aos_make_decorative(b);
}

static void det_pub_cb(lv_event_t *e)
{
    (void)e;
    char pay[MQX_SAVED_PAY] = "";
    int qos = 0;
    bool ret = false;
    mqx_store_lock();
    mqx_topic_t *t = mqx_store_at(mqx_store_find(T.sel));
    if (t) {
        if (t->kind != MQX_K_BINARY) mqx_copy(pay, sizeof pay, (const char *)t->pay);
        qos = t->qos > 1 ? 1 : t->qos;
        ret = t->retained;
    }
    mqx_store_unlock();
    mqx_pub_fill(T.sel, pay, qos, ret);
    mqx_ui_tab(MQX_TAB_PUB);
}

static void det_copy_cb(lv_event_t *e)
{
    (void)e;
    mqx_store_lock();
    mqx_topic_t *t = mqx_store_at(mqx_store_find(T.sel));
    if (t && t->kind != MQX_K_BINARY) aos_ui_clip_set((const char *)t->pay);
    mqx_store_unlock();
    aos_ui_toast(_("Copiado"), 1200);
}

static void det_clear_cb(lv_event_t *e)
{
    (void)e;
    /* an empty retained message deletes it on the broker */
    if (mqx_feed_publish(T.sel, "", 0, 1, true)) aos_ui_toast(_("Retenido borrado"), 1500);
    else aos_ui_toast(_("No se pudo publicar"), 1500);
}

static void det_ser_cb(lv_event_t *e)
{
    T.ser_i = (int)(intptr_t)lv_event_get_user_data(e);
    detail_fill();
}

static void chart_draw(lv_obj_t *col, const mqx_hist_t *h, int32_t w)
{
    if (T.ser_i >= h->ns) T.ser_i = 0;
    int s = T.ser_i;
    float lo = 0, hi = 0;
    bool any = false;
    for (int k = 0; k < h->sn; k++) {
        float v = h->sv[s][(h->shead - k + MQX_SER_N) % MQX_SER_N];
        if (v != v) continue;
        if (!any || v < lo) lo = v;
        if (!any || v > hi) hi = v;
        any = true;
    }
    if (!any) return;
    char a[32], b[32], line[96];
    mqx_fmt_num(a, sizeof a, lo);
    mqx_fmt_num(b, sizeof b, hi);
    snprintf(line, sizeof line, "%s %s  ·  %s %s", _("mín"), a, _("máx"), b);
    mqx_text(col, line, aos_font_caption, AOS_C_DIM, w);
    T.chart = lv_chart_create(col);
    lv_obj_set_size(T.chart, w, mqx.land ? 170 : 220);
    lv_obj_set_style_bg_color(T.chart, AOS_C_CARD, 0);
    lv_obj_set_style_bg_opa(T.chart, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(T.chart, 0, 0);
    lv_obj_set_style_radius(T.chart, 20, 0);
    lv_obj_set_style_pad_all(T.chart, 16, 0);
    lv_obj_set_style_line_color(T.chart, AOS_C_CARD2, LV_PART_MAIN);
    lv_obj_set_style_line_width(T.chart, 3, LV_PART_ITEMS);
    lv_obj_set_style_size(T.chart, h->sn < 12 ? 8 : 0, h->sn < 12 ? 8 : 0, LV_PART_INDICATOR);
    lv_chart_set_type(T.chart, LV_CHART_TYPE_LINE);
    lv_chart_set_div_line_count(T.chart, 3, 0);
    lv_chart_set_point_count(T.chart, (uint32_t)(h->sn > 1 ? h->sn : 2));
    /* integers: scaled so the range has a thousand steps */
    float span = hi - lo;
    if (span < 1e-6f) span = fabsf(hi) > 1e-6f ? fabsf(hi) * 0.1f : 1.0f;
    float scale = 1000.0f / span;
    lv_chart_set_axis_range(T.chart, LV_CHART_AXIS_PRIMARY_Y, (int32_t)roundf((lo - span * 0.08f) * scale),
                            (int32_t)roundf((hi + span * 0.08f) * scale));
    T.ser = lv_chart_add_series(T.chart, lv_color_hex(0xA78BFA), LV_CHART_AXIS_PRIMARY_Y);
    for (int k = 0; k < h->sn; k++) {
        int j = (h->shead - (h->sn - 1 - k) + MQX_SER_N) % MQX_SER_N;
        float v = h->sv[s][j];
        lv_chart_set_series_value_by_id(T.chart, T.ser, (uint32_t)k, v != v ? LV_CHART_POINT_NONE
                                                                           : (int32_t)roundf(v * scale));
    }
    if (h->sn == 1) lv_chart_set_series_value_by_id(T.chart, T.ser, 1, (int32_t)roundf(h->sv[s][h->shead] * scale));
    aos_make_decorative(T.chart);
}

static void detail_fill(void)
{
    if (!T.det) return;
    lv_obj_clean(T.det);
    T.chart = NULL;
    int32_t w = lv_obj_get_content_width(T.det);
    if (w <= 0) {
        lv_obj_update_layout(T.det);
        w = lv_obj_get_content_width(T.det);
    }
    char buf[160];
    mqx_store_lock();
    mqx_topic_t *t = mqx_store_at(mqx_store_find(T.sel));
    if (!t) {
        mqx_store_unlock();
        mqx_wrap(T.det, _("Ese tópico ya no está en la tabla."), aos_font_body, AOS_C_DIM, w);
        return;
    }
    T.det_seq = t->seq;
    char safe[MQX_TOPIC * 2];
    aos_text_safe(safe, sizeof safe, t->topic);
    mqx_wrap(T.det, safe, aos_font_body, AOS_C_TEXT, w);
    lv_obj_t *facts = mqx_box(T.det, w, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(facts, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(facts, 8, 0);
    lv_obj_set_style_pad_column(facts, 8, 0);
    fact(facts, kind_text(t->kind), kind_color(t->kind));
    snprintf(buf, sizeof buf, "QoS %d", t->qos);
    fact(facts, buf, AOS_C_CARD2);
    if (t->retained) fact(facts, _("Retenido"), lv_color_hex(0x5B21B6));
    snprintf(buf, sizeof buf, t->count == 1 ? _("%u mensaje") : _("%u mensajes"), (unsigned)t->count);
    fact(facts, buf, AOS_C_CARD2);
    mqx_fmt_ago(buf, sizeof buf, mqx_now() - t->last_ms);
    fact(facts, buf, AOS_C_CARD2);
    mqx_fmt_bytes(buf, sizeof buf, t->real_len);
    fact(facts, buf, AOS_C_CARD2);

    /* the numbers */
    if (t->h && t->h->ns && t->h->sn) {
        if (t->h->ns > 1 || t->h->sname[0][0]) {
            lv_obj_t *ch = mqx_box(T.det, w, LV_SIZE_CONTENT);
            lv_obj_set_flex_flow(ch, LV_FLEX_FLOW_ROW_WRAP);
            lv_obj_set_style_pad_row(ch, 8, 0);
            lv_obj_set_style_pad_column(ch, 8, 0);
            for (int s = 0; s < t->h->ns; s++)
                mqx_chip(ch, t->h->sname[s][0] ? t->h->sname[s] : _("valor"), s == T.ser_i, det_ser_cb,
                         (void *)(intptr_t)s);
        }
        chart_draw(T.det, t->h, w);
    }

    /* the value */
    lv_obj_t *card = mqx_card(T.det, w);
    size_t cap = t->plen * 2 + 256;
    char *pretty = mqx_alloc(cap);
    if (pretty) {
        if (t->kind == MQX_K_BINARY) {
            size_t o = 0;
            for (uint32_t i = 0; i < t->plen && i < 512 && o + 4 < cap; i++)
                o += (size_t)snprintf(pretty + o, cap - o, "%02x%s", t->pay[i], (i % 16) == 15 ? "\n" : " ");
        } else if (t->kind == MQX_K_JSON) {
            mqx_pretty((const char *)t->pay, t->plen, pretty, cap);
        } else {
            mqx_copy(pretty, cap, t->plen ? (const char *)t->pay : _("(vacío)"));
        }
        if (t->real_len > t->plen) {
            size_t o = strlen(pretty);
            snprintf(pretty + o, cap - o, "\n…");
        }
        lv_obj_t *l = aos_label(card, "", &aos_mono_22, AOS_C_TEXT);
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_width(l, w - 44);
        if (t->kind == MQX_K_BINARY) {
            lv_label_set_text(l, pretty);
        } else {
            char *safe2 = mqx_alloc(cap + 64);
            if (safe2) {
                aos_text_safe(safe2, cap + 64, pretty);
                lv_label_set_text(l, safe2);
                mqx_free(safe2);
            }
        }
        aos_make_decorative(l);
        mqx_free(pretty);
    }
    if (t->real_len > t->plen) {
        char sz[32];
        mqx_fmt_bytes(sz, sizeof sz, t->real_len);
        snprintf(buf, sizeof buf, _("Se guarda el principio: el mensaje tiene %s."), sz);
        mqx_wrap(T.det, buf, aos_font_caption, AOS_C_DIM, w);
    }

    /* the last values */
    if (t->h && t->h->n > 1) {
        mqx_text(T.det, _("Últimos valores"), aos_font_small, AOS_C_DIM, w);
        lv_obj_t *hc = mqx_card(T.det, w);
        lv_obj_set_style_pad_row(hc, 6, 0);
        uint32_t now = mqx_now();
        for (int k = 0; k < t->h->n; k++) {
            int j = (t->h->head - k + MQX_HIST) % MQX_HIST;
            lv_obj_t *r = mqx_row(hc, w - 44, LV_SIZE_CONTENT);
            char ago[48], val[MQX_HIST_TXT * 2];
            mqx_fmt_ago(ago, sizeof ago, now - t->h->ms[j]);
            mqx_text(r, ago, aos_font_caption, AOS_C_DIM, 170);
            aos_text_safe(val, sizeof val, t->h->txt[j]);
            mqx_text(r, val, &aos_mono_18, AOS_C_TEXT, w - 44 - 190);
        }
    }
    bool retained = t->retained && t->plen;
    bool binary = t->kind == MQX_K_BINARY;
    mqx_store_unlock();

    lv_obj_t *btns = mqx_box(T.det, w, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(btns, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(btns, 12, 0);
    lv_obj_set_style_pad_column(btns, 12, 0);
    mqx_pill(btns, AOS_SYM_SEND, _("Publicar acá"), lv_color_hex(0x6D28D9), det_pub_cb, NULL);
    if (!binary) mqx_pill(btns, NULL, _("Copiar"), AOS_C_CARD2, det_copy_cb, NULL);
    if (retained) mqx_pill(btns, AOS_SYM_DELETE, _("Borrar retenido"), lv_color_hex(0x8E1C17), det_clear_cb, NULL);
}

static void detail_closed(void)
{
    T.det = NULL;
    T.sel[0] = 0;
    T.chart = NULL;
}

static void detail_open(const char *topic)
{
    mqx_copy(T.sel, sizeof T.sel, topic);
    T.ser_i = 0;
    if (mqx.land && T.det_side && T.det) {
        detail_fill();
        list_refresh(true);
        return;
    }
    const char *slash = strrchr(topic, '/');
    T.det = mqx_sheet_open(slash ? slash + 1 : topic, detail_closed);
    detail_fill();
}

/* ---- the list -------------------------------------------------------------------------------- */

static void row_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= T.nrows) return;
    row_t *r = &T.rows[i];
    if (r->folder) {
        if (T.path[0]) {
            char np[MQX_TOPIC];
            mqx_cat(np, sizeof np, T.path, "/", r->key);
            mqx_copy(T.path, sizeof T.path, np);
        } else {
            mqx_copy(T.path, sizeof T.path, r->key);
        }
        list_refresh(true);
        lv_obj_scroll_to_y(T.list, 0, LV_ANIM_OFF);
        return;
    }
    /* a topic: its full name */
    char full[MQX_TOPIC];
    if (T.view.find[0] || !T.path[0]) mqx_copy(full, sizeof full, r->key);
    else mqx_cat(full, sizeof full, T.path, "/", r->key);
    detail_open(full);
}

static void flash_opa(void *o, int32_t v)
{
    lv_obj_set_style_bg_opa(o, (lv_opa_t)v, 0);
}

static void flash(lv_obj_t *o)
{
    lv_obj_set_style_bg_color(o, lv_color_hex(0x7C3AED), 0);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_values(&a, 140, 0);
    lv_anim_set_duration(&a, FLASH_MS);
    lv_anim_set_exec_cb(&a, flash_opa);
    lv_anim_start(&a);
}

static void row_texts(row_t *r, const mqx_node_t *d, uint32_t now)
{
    char sub[200], age[48];
    if (d->folder) {
        snprintf(sub, sizeof sub, d->topics == 1 ? _("%u tópico · %u mensajes") : _("%u tópicos · %u mensajes"),
                 (unsigned)d->topics, (unsigned)d->msgs);
    } else {
        mqx_topic_t *t = mqx_store_at(d->idx);
        if (t) mqx_preview(sub, sizeof sub, t->pay, t->plen, 70);
        else sub[0] = 0;
        if (!sub[0]) mqx_copy(sub, sizeof sub, _("(vacío)"));
    }
    mqx_fmt_ago(age, sizeof age, now - d->last_ms);
    mqx_set_text(r->sub, sub);
    mqx_set_text(r->age, age);
    if (r->dot && !d->folder) lv_obj_set_style_bg_color(r->dot, kind_color(d->kind), 0);
}

static void row_make(int i, const mqx_node_t *d, uint32_t now)
{
    row_t *r = &T.rows[i];
    memset(r, 0, sizeof *r);
    mqx_copy(r->key, sizeof r->key, d->name);
    r->folder = d->folder;
    r->seq = d->seq;
    lv_obj_t *o = mqx_box(T.list, T.list_w, ROW_H);
    lv_obj_set_style_radius(o, 18, 0);
    lv_obj_set_style_bg_color(o, AOS_C_CARD, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(o, AOS_C_CARD2, LV_STATE_PRESSED);
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(o, row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    r->obj = o;
    /* a lit layer over the card, for the flash */
    lv_obj_t *lit = mqx_box(o, T.list_w, ROW_H);
    lv_obj_set_style_radius(lit, 18, 0);
    lv_obj_set_style_bg_opa(lit, 0, 0);
    aos_make_decorative(lit);
    int32_t x = 20;
    if (d->folder) {
        lv_obj_t *g = aos_label(o, AOS_SYM_FOLDER, &aos_sym_28, lv_color_hex(0xA78BFA));
        lv_obj_align(g, LV_ALIGN_LEFT_MID, x, 0);
        aos_make_decorative(g);
    } else {
        r->dot = mqx_dot(o, 16, kind_color(d->kind));
        lv_obj_align(r->dot, LV_ALIGN_LEFT_MID, x + 6, 0);
    }
    x += 48;
    int32_t age_w = mqx.land ? 150 : 170;
    char name[192];
    aos_text_safe(name, sizeof name, d->name[0] ? d->name : "(/)");
    r->name = mqx_text(o, name, aos_font_body, AOS_C_TEXT, T.list_w - x - age_w - 20);
    lv_obj_set_pos(r->name, x, 10);
    r->sub = mqx_text(o, "", aos_font_caption, AOS_C_DIM, T.list_w - x - 24 - (d->folder ? 40 : 0));
    lv_obj_set_pos(r->sub, x, 56);
    r->age = aos_label(o, "", aos_font_caption, AOS_C_DIM);
    lv_obj_set_width(r->age, age_w);
    lv_obj_set_style_text_align(r->age, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(r->age, LV_ALIGN_TOP_RIGHT, -20, 16);
    aos_make_decorative(r->age);
    if (d->folder) {
        lv_obj_t *c = aos_label(o, AOS_SYM_CHEVRON_RIGHT, &aos_sym_28, AOS_C_DIM);
        lv_obj_align(c, LV_ALIGN_BOTTOM_RIGHT, -14, -10);
        aos_make_decorative(c);
    }
    row_texts(r, d, now);
}

static bool same_shape(int n)
{
    if (n != T.nrows) return false;
    for (int i = 0; i < n; i++)
        if (T.rows[i].folder != T.nodes[i].folder || strcmp(T.rows[i].key, T.nodes[i].name)) return false;
    return true;
}

static void path_paint(void)
{
    if (!T.path_row) return;
    bool show = T.path[0] && !T.view.find[0];
    if (show) {
        lv_obj_remove_flag(T.path_row, LV_OBJ_FLAG_HIDDEN);
        char safe[MQX_TOPIC * 2];
        aos_text_safe(safe, sizeof safe, T.path);
        mqx_set_text(T.path_lbl, safe);
    } else {
        lv_obj_add_flag(T.path_row, LV_OBJ_FLAG_HIDDEN);
    }
}

static void list_refresh(bool force)
{
    if (!T.list || !T.rows || !T.nodes) return;
    uint32_t now = mqx_now();
    int total = 0;
    mqx_store_lock();
    int n = mqx_store_level(T.path, &T.view, T.nodes, ROWS_MAX, &total);
    if (force || !same_shape(n)) {
        lv_obj_clean(T.list);
        T.more = NULL;
        for (int i = 0; i < n; i++) row_make(i, &T.nodes[i], now);
        T.nrows = n;
        if (total > 0 && n >= ROWS_MAX) {
            T.more = mqx_wrap(T.list, _("Hay más: buscá para achicar la lista"), aos_font_caption, AOS_C_DIM,
                              T.list_w);
        }
    } else {
        for (int i = 0; i < n; i++) {
            row_t *r = &T.rows[i];
            row_texts(r, &T.nodes[i], now);
            if (T.nodes[i].seq != r->seq) {
                r->seq = T.nodes[i].seq;
                flash(lv_obj_get_child(r->obj, 0));
            }
        }
    }
    int topics = mqx_store_count();
    mqx_store_unlock();
    T.ver = mqx_store_version();
    if (T.empty) {
        if (n) lv_obj_add_flag(T.empty, LV_OBJ_FLAG_HIDDEN);
        else {
            lv_obj_remove_flag(T.empty, LV_OBJ_FLAG_HIDDEN);
            mqx_set_text(T.empty, topics ? _("Nada con este filtro.") : _("Todavía no llegó ningún mensaje."));
        }
    }
    path_paint();
}

/* ---- the page ------------------------------------------------------------------------------- */

static void up_cb(lv_event_t *e)
{
    (void)e;
    mqx_tree_back();
}

static void find_cb(lv_event_t *e)
{
    lv_obj_t *ta = lv_event_get_target(e);
    mqx_copy(T.view.find, sizeof T.view.find, lv_textarea_get_text(ta));
    T.dirty = true;
}

/* chips: 0 retained, 1 numbers, 2 JSON, 3 text, 4 $SYS */
static void chips_paint(void)
{
    mqx_chip_paint(T.chips[0], T.view.retained);
    mqx_chip_paint(T.chips[1], T.view.kinds & (1u << MQX_K_NUMBER));
    mqx_chip_paint(T.chips[2], T.view.kinds & (1u << MQX_K_JSON));
    mqx_chip_paint(T.chips[3], T.view.kinds & (1u << MQX_K_TEXT));
    mqx_chip_paint(T.chips[4], T.view.hide_sys);
}

static void chip_cb(lv_event_t *e)
{
    int c = (int)(intptr_t)lv_event_get_user_data(e);
    if (c == 0) T.view.retained = !T.view.retained;
    else if (c == 1) T.view.kinds ^= 1u << MQX_K_NUMBER;
    else if (c == 2) T.view.kinds ^= 1u << MQX_K_JSON;
    else if (c == 3) T.view.kinds ^= 1u << MQX_K_TEXT;
    else T.view.hide_sys = !T.view.hide_sys;
    chips_paint();
    list_refresh(true);
}

static void status_paint(void)
{
    int st;
    char err[160], where[120], line[320];
    mqx_feed_info(&st, err, sizeof err, where, sizeof where);
    lv_obj_set_style_bg_color(T.status_dot, mqx_state_color(st), 0);
    mqx_store_lock();
    int n = mqx_store_count();
    float rate = mqx_store_rate();
    mqx_store_unlock();
    char r[24];
    mqx_fmt_rate(r, sizeof r, rate);
    if (st == MQX_L_UP || n)
        snprintf(line, sizeof line, _("%s · %d tópicos · %s msg/s"), st == MQX_L_UP ? where : mqx_link_state_text(st), n, r);
    else
        snprintf(line, sizeof line, "%s%s%s", mqx_link_state_text(st), err[0] ? ": " : "", err[0] ? err : where);
    mqx_set_text(T.status, line);
}

void mqx_tree_build(lv_obj_t *page)
{
    ensure_mem();
    T.det = NULL;
    T.chart = NULL;
    T.nrows = 0;
    int32_t W = lv_obj_get_width(page), H = lv_obj_get_height(page);
    T.det_side = mqx.land;
    int32_t lw = mqx.land ? W * 54 / 100 : W;
    T.list_w = lw - 2 * AOS_UI_PAD;

    lv_obj_t *left = mqx_box(page, lw, H);
    lv_obj_set_flex_flow(left, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(left, 10, 0);
    lv_obj_set_style_pad_top(left, 8, 0);

    /* the state */
    lv_obj_t *st = mqx_row(left, lw, 44);
    lv_obj_set_style_pad_hor(st, AOS_UI_PAD, 0);
    T.status_dot = mqx_dot(st, 16, AOS_C_DIM);
    T.status = mqx_text(st, "", aos_font_caption, AOS_C_DIM, lw - 2 * AOS_UI_PAD - 34);

    /* the search, and the chips in a row that scrolls sideways; lying down, both on one line */
    lv_obj_t *fr = mqx_row(left, lw, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_hor(fr, AOS_UI_PAD, 0);
    int32_t fw = mqx.land ? (lw - 2 * AOS_UI_PAD) * 40 / 100 : lw - 2 * AOS_UI_PAD;
    lv_obj_t *f = mqx_field(fr, NULL, T.view.find, _("Buscar un tópico"), fw, true, false, false);
    T.find_ta = mqx_field_ta(f);
    lv_obj_add_event_cb(T.find_ta, find_cb, LV_EVENT_VALUE_CHANGED, NULL);
    int32_t cw = mqx.land ? lw - 2 * AOS_UI_PAD - fw - 14 : lw;
    lv_obj_t *cr = mqx_row(mqx.land ? fr : left, cw, 72);
    if (!mqx.land) lv_obj_set_style_pad_hor(cr, AOS_UI_PAD, 0);
    lv_obj_add_flag(cr, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(cr, LV_DIR_HOR);
    lv_obj_set_scrollbar_mode(cr, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_pad_column(cr, 10, 0);
    T.chips[0] = mqx_chip(cr, _("Retenidos"), false, chip_cb, (void *)0);
    T.chips[1] = mqx_chip(cr, _("Números"), false, chip_cb, (void *)1);
    T.chips[2] = mqx_chip(cr, "JSON", false, chip_cb, (void *)2);
    T.chips[3] = mqx_chip(cr, _("Texto"), false, chip_cb, (void *)3);
    T.chips[4] = mqx_chip(cr, _("Sin $SYS"), false, chip_cb, (void *)4);
    chips_paint();

    /* where we are */
    T.path_row = mqx_row(left, lw, 72);
    lv_obj_set_style_pad_hor(T.path_row, AOS_UI_PAD, 0);
    mqx_round(T.path_row, AOS_SYM_CHEVRON_LEFT, up_cb, NULL);
    T.path_lbl = mqx_text(T.path_row, "", aos_font_body, lv_color_hex(0xA78BFA), lw - 2 * AOS_UI_PAD - 90);

    T.list = mqx_col(left, lw, 100);
    lv_obj_set_flex_grow(T.list, 1);
    lv_obj_set_style_pad_row(T.list, 10, 0);
    T.empty = mqx_wrap(left, "", aos_font_body, AOS_C_DIM, T.list_w);
    lv_obj_add_flag(T.empty, LV_OBJ_FLAG_FLOATING);
    lv_obj_align(T.empty, LV_ALIGN_CENTER, 0, 60);
    lv_obj_set_style_text_align(T.empty, LV_TEXT_ALIGN_CENTER, 0);

    if (mqx.land) {
        lv_obj_t *right = mqx_col(page, W - lw, H);
        lv_obj_set_pos(right, lw, 0);
        lv_obj_set_style_pad_top(right, 16, 0);
        lv_obj_set_style_bg_color(right, lv_color_hex(0x0B0B0D), 0);
        lv_obj_set_style_bg_opa(right, LV_OPA_COVER, 0);
        T.det = right;
        if (T.sel[0]) detail_fill();
        else mqx_wrap(right, _("Tocá un tópico para ver su valor, su historia y su gráfico."), aos_font_body,
                      AOS_C_DIM, W - lw - 2 * AOS_UI_PAD);
    }
    mqx_kb_attach(page, T.list);
    list_refresh(true);
    status_paint();

    const char *open = getenv("MQX_OPEN");
    const char *path = getenv("MQX_PATH");
    if (path && path[0] && !T.path[0]) {
        mqx_copy(T.path, sizeof T.path, path);
        list_refresh(true);
    }
    if (open && open[0] && !T.sel[0]) {
        static bool once;
        if (!once) {
            once = true;
            detail_open(open);
        }
    } else if (T.sel[0] && !mqx.land) {
        detail_open(T.sel);
    }
}

void mqx_tree_tick(void)
{
    if (!T.list) return;
    uint32_t now = mqx_now();
    if (now - T.t_refresh < REFRESH_MS && !T.dirty) return;
    if (mqx_finger_down() || lv_obj_is_scrolling(T.list)) return;
    T.t_refresh = now;
    status_paint();
    bool sheet = mqx_sheet_open_now();
    if (!sheet || mqx.land) list_refresh(T.dirty);
    T.dirty = false;
    if (T.det && T.sel[0]) {
        mqx_store_lock();
        mqx_topic_t *t = mqx_store_at(mqx_store_find(T.sel));
        bool changed = t && t->seq != T.det_seq;
        mqx_store_unlock();
        if (changed) {
            /* keep where it was scrolled */
            int32_t y = lv_obj_get_scroll_y(T.det);
            detail_fill();
            lv_obj_update_layout(T.det);
            lv_obj_scroll_to_y(T.det, y, LV_ANIM_OFF);
        }
    }
}

bool mqx_tree_back(void)
{
    if (T.view.find[0]) {
        T.view.find[0] = 0;
        if (T.find_ta) lv_textarea_set_text(T.find_ta, "");
        list_refresh(true);
        return true;
    }
    if (!T.path[0]) return false;
    char *s = strrchr(T.path, '/');
    if (s) *s = 0;
    else T.path[0] = 0;
    list_refresh(true);
    return true;
}
