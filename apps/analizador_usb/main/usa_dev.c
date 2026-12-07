/*
 * P4OS - USB analyser: one device. The bar (back, name, reread, save),
 * a line of state, the tabs, and the first two of them: the descriptor
 * tree and the strings. HID, control and the bulk test are usa_tools.c.
 *
 * The tree is a row per descriptor, indented by where it hangs; tapping a
 * row opens it and its fields come in one recoloured label (the name, its
 * value, and below what it means in words), then the descriptor's bytes.
 * One label per open node keeps a webcam's sixty descriptors light.
 */
#include "usa.h"

#include "aos_i18n.h"
#include "aos_mono.h"
#include "aos_sys_glyphs.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <stdio.h>
#include <string.h>

#define NODES_MAX 160

void usa_detail_free(usa_detail_t *d);

static const char *const TAB_NAME[USA_TAB_COUNT] = { N_("Árbol"), N_("Textos"), N_("HID"), N_("Control"), N_("Prueba") };

static void drop_detail(void)
{
    usa_detail_free(usa_ui.det);
    usa_ui.det = NULL;
    usa_free(usa_ui.nodes);
    usa_ui.nodes = NULL;
    usa_ui.nnodes = 0;
    usa_free(usa_ui.expanded);
    usa_ui.expanded = NULL;
    usa_free(usa_ui.hp);
    usa_ui.hp = NULL;
}

void usa_dev_free(void)
{
    drop_detail();
    usa_ui.content = NULL;
    usa_ui.dev_status = NULL;
    usa_ui.hid_live = usa_ui.ctl_resp = usa_ui.ctl_hist = usa_ui.bulk_res = NULL;
}

bool usa_dev_tab_ok(int tab)
{
    if (tab == USA_TAB_HID) return usa_ui.det && usa_ui.det->nhid > 0;
    return true;
}

/* the list's entry for the device on screen */
static bool dev_info(usa_dev_t *out)
{
    bool ok = false;
    usa_lock();
    for (int i = 0; i < usa_sh.ndevs; i++)
        if (usa_sh.devs[i].key == usa_ui.sel_key) {
            *out = usa_sh.devs[i];
            ok = true;
        }
    usa_unlock();
    if (!ok && usa_ui.det) {
        *out = usa_ui.det->info;
        ok = true;
    }
    return ok;
}

/* ---- the bar ---- */

static void back_cb(lv_event_t *e) { (void)e; usa_show_list(); }

static void reload_cb(lv_event_t *e)
{
    (void)e;
    /* asking the device itself this time, also one the system holds */
    usa_io_reread();
    drop_detail();
    usa_dev_set_tab(usa_dev_tab_ok(usa_ui.tab) ? usa_ui.tab : USA_TAB_DESC);
    usa_dev_refresh(true);
}

static void save_do(lv_event_t *e)
{
    int what = (int)(intptr_t)lv_event_get_user_data(e);
    usa_sheet_close();
    if (!usa_ui.det) return;
    if (!aos_hal_path_sd_root()) {
        aos_ui_toast(_("No hay tarjeta"), 2000);
        return;
    }
    char path[160], msg[220];
    if (usa_report_save(usa_ui.det, what != 1, what != 0, path, sizeof path)) {
        snprintf(msg, sizeof msg, _("Guardado en %s"), path);
        aos_ui_toast(msg, 3500);
    } else aos_ui_toast(_("No se pudo escribir en la tarjeta"), 2500);
}

static void save_cb(lv_event_t *e)
{
    (void)e;
    if (!usa_ui.det) {
        aos_ui_toast(_("Todavía se está leyendo"), 1500);
        return;
    }
    lv_obj_t *b = usa_sheet_open(_("Guardar un informe"));
    char t[200];
    snprintf(t, sizeof t, _("Va a la tarjeta, carpeta %s. La página del portal \"Analizador USB\" los muestra."), "analizador_usb");
    usa_text(b, t, aos_font_small, AOS_C_DIM);
    lv_obj_t *x = usa_btn(b, AOS_SYM_FILE_DOCUMENT_OUTLINE, _("Texto (.txt)"), save_do, (void *)0);
    lv_obj_set_width(x, LV_PCT(100));
    x = usa_btn(b, AOS_SYM_FILE_CODE_OUTLINE, _("JSON (.json)"), save_do, (void *)1);
    lv_obj_set_width(x, LV_PCT(100));
    x = usa_btn(b, AOS_SYM_CONTENT_COPY, _("Los dos"), save_do, (void *)2);
    lv_obj_set_width(x, LV_PCT(100));
    lv_obj_set_style_bg_color(x, AOS_C_ACCENT, 0);
}

static void tab_cb(lv_event_t *e)
{
    int t = (int)(intptr_t)lv_event_get_user_data(e);
    if (!usa_dev_tab_ok(t)) {
        aos_ui_toast(_("Este dispositivo no tiene interfaces HID"), 1800);
        return;
    }
    usa_dev_set_tab(t);
}

void usa_dev_build(lv_obj_t *root)
{
    const int32_t pad = 16;
    lv_obj_t *bar = lv_obj_create(root);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, usa_ui.W - 2 * pad, 72);
    lv_obj_set_pos(bar, pad, 8);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *bk = usa_btn(bar, AOS_SYM_CHEVRON_LEFT, NULL, back_cb, NULL);
    lv_obj_set_width(bk, 80);
    lv_obj_align(bk, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t *sv = usa_btn(bar, AOS_SYM_DOWNLOAD, NULL, save_cb, NULL);
    lv_obj_set_width(sv, 80);
    lv_obj_align(sv, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_t *rl = usa_btn(bar, AOS_SYM_RESTART, NULL, reload_cb, NULL);
    lv_obj_set_width(rl, 80);
    lv_obj_align(rl, LV_ALIGN_RIGHT_MID, -92, 0);
    usa_ui.dev_title = aos_label(bar, "", aos_font_body, AOS_C_TEXT);
    lv_obj_set_size(usa_ui.dev_title, usa_ui.W - 2 * pad - 80 - 2 * 92 - 16, lv_font_get_line_height(aos_font_body));
    lv_label_set_long_mode(usa_ui.dev_title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(usa_ui.dev_title, LV_ALIGN_LEFT_MID, 96, 0);

    int32_t lh = lv_font_get_line_height(aos_font_caption);
    usa_ui.dev_sub = aos_label(root, "", aos_font_caption, AOS_C_ACCENT);
    lv_obj_set_size(usa_ui.dev_sub, usa_ui.W - 2 * pad, lh);
    lv_label_set_long_mode(usa_ui.dev_sub, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(usa_ui.dev_sub, pad, 88);
    usa_ui.dev_status = aos_label(root, "", aos_font_caption, AOS_C_DIM);
    lv_obj_set_size(usa_ui.dev_status, usa_ui.W - 2 * pad, lh);
    lv_label_set_long_mode(usa_ui.dev_status, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(usa_ui.dev_status, pad, 88 + lh + 4);
    int32_t y = 88 + 2 * lh + 16;

    int32_t tw = (usa_ui.W - 2 * pad - (USA_TAB_COUNT - 1) * 8) / USA_TAB_COUNT;
    for (int i = 0; i < USA_TAB_COUNT; i++) {
        lv_obj_t *t = lv_obj_create(root);
        lv_obj_remove_style_all(t);
        lv_obj_set_size(t, tw, 60);
        lv_obj_set_pos(t, pad + i * (tw + 8), y);
        lv_obj_set_style_radius(t, 16, 0);
        lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
        lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(t, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(t, tab_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *l = aos_label(t, _(TAB_NAME[i]), aos_font_small, AOS_C_TEXT);
        lv_obj_center(l);
        aos_make_decorative(l);
        usa_ui.tab_btn[i] = t;
    }
    y += 60 + 12;
    usa_ui.content = lv_obj_create(root);
    lv_obj_remove_style_all(usa_ui.content);
    lv_obj_set_pos(usa_ui.content, pad, y);
    lv_obj_set_size(usa_ui.content, usa_ui.W - 2 * pad, usa_ui.H - y - 8);
    lv_obj_remove_flag(usa_ui.content, LV_OBJ_FLAG_SCROLLABLE);
    usa_ui.det_state_shown = -1;
    if (!usa_dev_tab_ok(usa_ui.tab)) usa_ui.tab = USA_TAB_DESC;
    usa_dev_set_tab(usa_ui.tab);
    usa_dev_refresh(true);
}

/* ---- the summary and the tree ---- */

static lv_obj_t *s_tree;

static void summary(lv_obj_t *col)
{
    usa_dev_t v;
    if (!dev_info(&v)) return;
    if (usa_ui.det) {
        /* what the whole read found beats what the list knew */
        const usa_detail_t *d = usa_ui.det;
        v.max_ma = v.max_ma;
        if (d->ncfg) {
            for (int i = 0; i < d->ncfg; i++)
                if (d->cfg[i][5] == d->active || i == 0) {
                    v.max_ma = (uint16_t)(d->cfg[i][8] * 2);
                    v.self_powered = d->cfg[i][7] & 0x40;
                    v.has_power = true;
                }
        }
    }
    lv_obj_t *c = usa_card(col);
    char buf[640], a[96], b[96], s[96];
    usa_safe(a, sizeof a, v.vendor[0] ? v.vendor : v.d.vendor);
    usa_safe(b, sizeof b, v.product[0] ? v.product : v.d.product);
    usa_safe(s, sizeof s, v.serial);
    int n = snprintf(buf, sizeof buf, _("Fabricante: %s\nProducto: %s\nN.º de serie: %s\nVID:PID %04X:%04X · %s"), a[0] ? a : "-",
                     b[0] ? b : "-", s[0] ? s : _("no tiene"), v.d.vid, v.d.pid, usa_speed_name(v.d.speed));
    if (v.d.hub_port)
        n += snprintf(buf + n, sizeof buf - (size_t)n, _("\nPuerto %d del hub en los %s · dirección %d"), v.d.hub_port,
                      usa_port_name(v.d.port), v.d.addr);
    if (v.d.hub_port && v.hub_addr) {
        char hn[64];
        usa_safe(hn, sizeof hn, v.hub_product[0] ? v.hub_product : "-");
        const char *pw = v.hub_power == 1 ? _("con fuente propia") : v.hub_power == 0 ? _("alimentado por el USB")
                                                                                     : _("no se sabe de dónde se alimenta");
        if (v.hub_ports)
            n += snprintf(buf + n, sizeof buf - (size_t)n, _("\nEl hub: «%s», %04X:%04X, %d puertos, %s"), hn, v.hub_vid, v.hub_pid,
                          v.hub_ports, pw);
        else n += snprintf(buf + n, sizeof buf - (size_t)n, _("\nEl hub: «%s», %04X:%04X, %s"), hn, v.hub_vid, v.hub_pid, pw);
    }
    if (!v.d.hub_port) n += snprintf(buf + n, sizeof buf - (size_t)n, _("\nDirecto en los %s · dirección %d"), usa_port_name(v.d.port), v.d.addr);
    if (usa_ui.det && usa_ui.det->qual_len >= 10 && v.d.speed == 2)
        n += snprintf(buf + n, sizeof buf - (size_t)n, "%s", _("\nTambién anda a Full Speed (tiene calificador)"));
    else if (usa_ui.det && usa_ui.det->dev_len && v.d.speed == 1 && usa_ui.det->qual_len >= 10)
        n += snprintf(buf + n, sizeof buf - (size_t)n, "%s", _("\nTambién anda a High Speed, con un puerto que lo dé"));
    usa_text(c, buf, aos_font_small, AOS_C_TEXT);
    lv_color_t pc;
    usa_power_text(&v, buf, sizeof buf, &pc);
    usa_text(c, buf, aos_font_caption, pc);
    if (v.d.cls == 0x09) {
        const char *pw = v.own_power == 1 ? _("con fuente propia: da 500 mA por puerto")
                       : v.own_power == 0 ? _("alimentado por el USB: da 100 mA por puerto")
                                          : _("todavía no se sabe de dónde se alimenta");
        if (v.own_ports) snprintf(buf, sizeof buf, _("Hub de %d puertos, %s"), v.own_ports, pw);
        else snprintf(buf, sizeof buf, _("Hub, %s"), pw);
        usa_text(c, buf, aos_font_caption, v.own_power == 0 ? AOS_C_ORANGE : AOS_C_TEXT);
    }
    if (v.system) {
        usa_uses_text(v.uses, a, sizeof a);
        if (usa_ui.det && usa_ui.det->light)
            snprintf(buf, sizeof buf, _("Lo usa el sistema (%s): se muestra lo que leyó el host al conectarlo, sin pedirle nada. Releer "
                                        "(arriba) se lo pregunta a él, sólo para leer; nada se reclama ni se escribe."), a);
        else
            snprintf(buf, sizeof buf, _("Lo usa el sistema (%s): se lee, no se toca. Nada se reclama ni se escribe, y los pedidos a mano son "
                                        "sólo de lectura."), a);
        usa_text(c, buf, aos_font_caption, AOS_C_ORANGE);
    } else usa_text(c, _("Libre: se puede reclamar, mandarle pedidos y probarlo."), aos_font_caption, AOS_C_GREEN);
}

/* a field into the node's label: name and value, and what it means below */
typedef struct {
    char *buf;
    int n, cap;
} fbuf_t;

static void put_clean(fbuf_t *f, const char *s)
{
    /* '#' starts a colour in a recoloured label */
    for (; *s && f->n < f->cap - 1; s++) f->buf[f->n++] = *s == '#' ? ' ' : *s;
    f->buf[f->n] = 0;
}

static void field_cb(void *ud, const usa_field_t *fl)
{
    fbuf_t *f = ud;
    if (f->n >= f->cap - 64) return;
    /* only the short name and value are coloured: LVGL loses a colour
     * that wraps onto another line (its closing # then opens a new one and
     * eats what follows), so the meaning, which wraps, takes the label's own
     * dim colour */
    f->n += snprintf(f->buf + f->n, (size_t)(f->cap - f->n), "%s#5AC8FA %s# #FFFFFF ", f->n ? "\n" : "", fl->name);
    put_clean(f, fl->value);
    if (f->n < f->cap - 2) f->n += snprintf(f->buf + f->n, (size_t)(f->cap - f->n), "#");
    if (fl->meaning[0] && f->n < f->cap - 32) {
        f->n += snprintf(f->buf + f->n, (size_t)(f->cap - f->n), "\n    ");
        put_clean(f, fl->meaning);
    }
}

static void node_cb(lv_event_t *e);
void usa_tree_async(void *arg);

static void tree_fill(void)
{
    if (!s_tree || !usa_ui.det) return;
    int32_t sy = lv_obj_get_scroll_y(s_tree);
    lv_obj_clean(s_tree);
    summary(s_tree);
    const usa_detail_t *d = usa_ui.det;
    if (d->error[0]) usa_text(s_tree, d->error, aos_font_caption, AOS_C_RED);
    char title[200];
    for (int i = 0; i < usa_ui.nnodes; i++) {
        const usa_node_t *n = &usa_ui.nodes[i];
        /* hidden while an ancestor is closed */
        bool hidden = false;
        for (int k = i - 1, dep = n->depth; k >= 0 && dep > 0; k--)
            if (usa_ui.nodes[k].depth < dep) {
                if (!usa_ui.expanded[k]) {
                    hidden = true;
                    break;
                }
                dep = usa_ui.nodes[k].depth;
            }
        if (hidden) continue;
        lv_obj_t *row = lv_obj_create(s_tree);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_style_pad_left(row, 6 + n->depth * 26, 0);
        lv_obj_set_style_pad_ver(row, 12, 0);
        lv_obj_set_style_pad_right(row, 10, 0);
        lv_obj_set_style_radius(row, 14, 0);
        lv_obj_set_style_bg_color(row, n->depth <= 1 ? AOS_C_CARD2 : AOS_C_CARD, 0);
        lv_obj_set_style_bg_color(row, lv_color_hex(0x3A3A3C), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(row, 8, 0);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(row, node_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        usa_node_title(d, n, title, sizeof title);
        char t2[260];
        usa_safe(t2, sizeof t2, title);
        lv_obj_t *head = lv_obj_create(row);
        lv_obj_remove_style_all(head);
        lv_obj_set_size(head, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(head, 8, 0);
        lv_obj_t *g = aos_label(head, usa_ui.expanded[i] ? AOS_SYM_CHEVRON_DOWN : AOS_SYM_CHEVRON_RIGHT, &aos_sym_28, AOS_C_DIM);
        (void)g;
        lv_obj_t *tl = aos_label(head, t2, aos_font_small, n->kind == USA_N_CONFIG || n->kind == USA_N_DEVICE ? AOS_C_ACCENT
                                                       : n->kind == USA_N_INTERFACE || n->kind == USA_N_IAD ? AOS_C_TEXT
                                                       : lv_color_hex(0xD0D0D5));
        lv_obj_set_flex_grow(tl, 1);
        lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_WRAP);
        if (usa_ui.expanded[i]) {
            fbuf_t f = { usa_ui.txt, 0, 16 * 1024 };
            usa_ui.txt[0] = 0;
            usa_node_fields(d, n, field_cb, &f);
            const uint8_t *p = usa_node_bytes(d, n);
            int len = n->len > 64 ? 64 : n->len;
            if (f.n < f.cap - 300) {
                f.n += snprintf(f.buf + f.n, (size_t)(f.cap - f.n), "\n");
                for (int k = 0; k < len; k++) f.n += snprintf(f.buf + f.n, (size_t)(f.cap - f.n), "%02X ", p[k]);
                f.n += snprintf(f.buf + f.n, (size_t)(f.cap - f.n), "%s", n->len > 64 ? "..." : "");
            }
            lv_obj_t *fl = lv_label_create(row);
            lv_label_set_recolor(fl, true);
            lv_obj_set_width(fl, LV_PCT(100));
            lv_label_set_long_mode(fl, LV_LABEL_LONG_MODE_WRAP);
            lv_obj_set_style_text_font(fl, aos_font_caption, 0);
            lv_obj_set_style_text_color(fl, lv_color_hex(0x8E8E93), 0);
            lv_obj_set_style_text_line_space(fl, 2, 0);
            lv_label_set_text(fl, usa_ui.txt);
        }
        aos_make_decorative(row);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    }
    lv_obj_update_layout(s_tree);
    lv_obj_scroll_to_y(s_tree, sy, LV_ANIM_OFF);
}

static void node_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= usa_ui.nnodes || !usa_ui.expanded) return;
    usa_ui.expanded[i] = !usa_ui.expanded[i];
    lv_async_call(usa_tree_async, NULL);
}

void usa_tree_async(void *arg)
{
    (void)arg;
    tree_fill();
}

static void all_cb(lv_event_t *e)
{
    bool open = lv_event_get_user_data(e) != NULL;
    if (!usa_ui.expanded) return;
    for (int i = 0; i < usa_ui.nnodes; i++) usa_ui.expanded[i] = open || usa_ui.nodes[i].depth == 0;
    tree_fill();
}

static void desc_build(lv_obj_t *c)
{
    int32_t w = lv_obj_get_width(c), h = lv_obj_get_height(c);
    lv_obj_t *bar = lv_obj_create(c);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, w, 64);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(bar, 10, 0);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
    usa_pill(bar, _("Abrir todo"), false, all_cb, (void *)1);
    usa_pill(bar, _("Cerrar todo"), false, all_cb, NULL);
    s_tree = usa_column(c, w, h - 76);
    lv_obj_set_pos(s_tree, 0, 76);
    lv_obj_set_style_pad_row(s_tree, 8, 0);
    if (!usa_ui.det) {
        summary(s_tree);
        usa_text(s_tree, _("Leyendo los descriptores..."), aos_font_small, AOS_C_DIM);
        return;
    }
    tree_fill();
}

/* ---- the strings ---- */

static void str_build(lv_obj_t *c)
{
    lv_obj_t *col = usa_column(c, lv_obj_get_width(c), lv_obj_get_height(c));
    if (!usa_ui.det) {
        usa_text(col, _("Leyendo los descriptores..."), aos_font_small, AOS_C_DIM);
        return;
    }
    const usa_detail_t *d = usa_ui.det;
    char buf[400], t[200];
    lv_obj_t *card = usa_card(col);
    if (!d->nlangs && d->light && d->nstr)
        usa_text(card, _("Los textos que leyó el host al conectarlo, en el idioma que eligió. Releer (arriba) le pide al dispositivo todos "
                         "sus idiomas."),
                 aos_font_small, AOS_C_TEXT);
    else if (!d->nlangs) {
        usa_text(card, d->light ? _("El host no guardó textos de él. Releer (arriba) se los pide.") : _("No tiene textos: sólo números."),
                 aos_font_small, AOS_C_TEXT);
        return;
    }
    if (d->nlangs) {
    int n = snprintf(buf, sizeof buf, d->nlangs == 1 ? _("Sus textos vienen en %d idioma:") : _("Sus textos vienen en %d idiomas:"),
                     d->nlangs);
    for (int i = 0; i < d->nlangs; i++)
        n += snprintf(buf + n, sizeof buf - (size_t)n, "\n%s (0x%04X)", usa_lang_name(d->langs[i]), d->langs[i]);
    usa_text(card, buf, aos_font_small, AOS_C_TEXT);
    usa_text(card, _("El texto 0 es la lista de idiomas; cada descriptor nombra los suyos por número, y el host los pide en el idioma "
                     "que quiere."),
             aos_font_caption, AOS_C_DIM);
    }
    uint8_t idx[USA_STR_MAX];
    int ni = 0;
    for (int i = 0; i < d->nstr; i++) {
        bool seen = false;
        for (int k = 0; k < ni; k++) seen |= idx[k] == d->str[i].index;
        if (!seen && ni < USA_STR_MAX) idx[ni++] = d->str[i].index;
    }
    for (int k = 0; k < ni; k++) {
        lv_obj_t *cc = usa_card(col);
        snprintf(buf, sizeof buf, _("Texto %u"), idx[k]);
        usa_text(cc, buf, aos_font_small, AOS_C_ACCENT);
        for (int i = 0; i < d->nstr; i++) {
            if (d->str[i].index != idx[k]) continue;
            usa_safe(t, sizeof t, d->str[i].text);
            snprintf(buf, sizeof buf, "%s: «%s»", usa_lang_name(d->str[i].lang), t);
            usa_text(cc, buf, aos_font_small, AOS_C_TEXT);
        }
    }
    int want = usa_desc_string_refs(d, idx, USA_STR_MAX);
    int missing = 0;
    for (int k = 0; k < want; k++)
        if (!usa_string(d, idx[k])) missing++;
    if (missing && !d->light) {
        snprintf(buf, sizeof buf, _("%d textos que nombran los descriptores no se pudieron leer."), missing);
        usa_text(col, buf, aos_font_caption, AOS_C_ORANGE);
    }
}

/* ---- tabs and refresh ---- */

void usa_dev_set_tab(int tab)
{
    if (usa_ui.tab == USA_TAB_HID && tab != USA_TAB_HID) usa_io_hid(NULL);
    if (usa_ui.tab == USA_TAB_BULK && tab != USA_TAB_BULK) usa_io_bulk(false, 0, 0, 0, 0, 0, 0, 0);
    usa_ui.tab = tab;
    for (int i = 0; i < USA_TAB_COUNT; i++) {
        if (!usa_ui.tab_btn[i]) continue;
        bool ok = usa_dev_tab_ok(i);
        lv_obj_set_style_bg_color(usa_ui.tab_btn[i], i == tab ? AOS_C_ACCENT : AOS_C_CARD, 0);
        lv_obj_set_style_text_color(lv_obj_get_child(usa_ui.tab_btn[i], 0), i == tab ? lv_color_white() : ok ? AOS_C_TEXT : lv_color_hex(0x48484A), 0);
    }
    if (!usa_ui.content) return;
    lv_obj_clean(usa_ui.content);
    s_tree = NULL;
    usa_ui.hid_live = usa_ui.ctl_resp = usa_ui.ctl_hist = usa_ui.bulk_res = NULL;
    lv_obj_update_layout(usa_ui.content);
    switch (tab) {
    case USA_TAB_DESC: desc_build(usa_ui.content); break;
    case USA_TAB_STR:  str_build(usa_ui.content); break;
    case USA_TAB_HID:  usa_hid_build(usa_ui.content); break;
    case USA_TAB_CTL:  usa_ctl_build(usa_ui.content); break;
    default:           usa_bulk_build(usa_ui.content); break;
    }
}

static int s_tab_next;

void usa_tab_async(void *arg)
{
    (void)arg;
    if (usa_ui.in_dev && usa_ui.content) usa_dev_set_tab(s_tab_next);
}

void usa_dev_set_tab_later(int tab)
{
    s_tab_next = tab;
    lv_async_call(usa_tab_async, NULL);
}

static void take_detail(usa_detail_t *d)
{
    usa_detail_free(usa_ui.det);
    usa_free(usa_ui.nodes);
    usa_free(usa_ui.expanded);
    usa_free(usa_ui.hp);
    usa_ui.hp = NULL;
    usa_ui.det = d;
    usa_ui.nodes = usa_alloc(sizeof(usa_node_t) * NODES_MAX);
    usa_ui.expanded = usa_alloc(NODES_MAX);
    usa_ui.nnodes = usa_ui.nodes && usa_ui.expanded ? usa_desc_nodes(d, usa_ui.nodes, NODES_MAX) : 0;
    /* the device and its configurations open, the rest closed */
    for (int i = 0; i < usa_ui.nnodes; i++) usa_ui.expanded[i] = usa_ui.nodes[i].depth == 0 || usa_ui.nodes[i].kind == USA_N_CONFIG;
    usa_ui.hid_sel = 0;
}

void usa_dev_refresh(bool force)
{
    if (!usa_ui.in_dev || !usa_ui.dev_status) return;
    usa_lock();
    int st = usa_sh.det_state;
    usa_detail_t *take = usa_sh.det_new;
    usa_sh.det_new = NULL;
    usa_unlock();
    if (take) {
        take_detail(take);
        usa_dev_set_tab(usa_dev_tab_ok(usa_ui.tab) ? usa_ui.tab : USA_TAB_DESC);
    }
    if (force || st != usa_ui.det_state_shown || take) {
        usa_ui.det_state_shown = st;
        usa_dev_t v;
        bool have = dev_info(&v);
        char buf[200], a[96];
        if (have) {
            usa_safe(a, sizeof a, v.product[0] ? v.product : v.d.product[0] ? v.d.product : "");
            if (!a[0]) snprintf(a, sizeof a, "%04x:%04x", v.d.vid, v.d.pid);
            lv_label_set_text(usa_ui.dev_title, a);
            char cls[96];
            usa_class_text(v.dclass && v.dclass != 0xEF ? v.dclass : v.d.cls, v.dclass && v.dclass != 0xEF ? v.dsub : v.d.sub,
                           v.dclass && v.dclass != 0xEF ? v.dproto : 0, cls, sizeof cls);
            snprintf(buf, sizeof buf, "%04X:%04X · %s · %s", v.d.vid, v.d.pid, usa_speed_name(v.d.speed), cls);
            lv_label_set_text(usa_ui.dev_sub, buf);
        }
        lv_color_t col = AOS_C_DIM;
        switch (st) {
        case USA_DET_OPENING: snprintf(buf, sizeof buf, "%s", _("Abriendo...")); break;
        case USA_DET_READING: snprintf(buf, sizeof buf, "%s", _("Leyendo los descriptores...")); break;
        case USA_DET_OPEN_FAILED:
            snprintf(buf, sizeof buf, "%s", _("No se pudo abrir: otra app lo tiene abierto, o se desenchufó. Tocá releer."));
            col = AOS_C_RED;
            break;
        case USA_DET_GONE:
            snprintf(buf, sizeof buf, "%s", usa_ui.det ? _("Se desenchufó. Queda lo que se leyó.") : _("Se desenchufó."));
            col = AOS_C_ORANGE;
            break;
        case USA_DET_NOMEM: snprintf(buf, sizeof buf, "%s", _("No hay memoria")); col = AOS_C_RED; break;
        default:
            if (have && v.system) {
                usa_uses_text(v.uses, a, sizeof a);
                if (usa_ui.det && usa_ui.det->light) snprintf(buf, sizeof buf, _("Lo usa el sistema (%s): visto sin abrirlo"), a);
                else snprintf(buf, sizeof buf, _("Sólo lectura: lo usa el sistema (%s)"), a);
                col = AOS_C_ORANGE;
            } else if (usa_ui.det && usa_ui.det->light) {
                snprintf(buf, sizeof buf, "%s", _("Otra app lo tiene abierto: se ve lo que leyó el host"));
                col = AOS_C_YELLOW;
            } else {
                snprintf(buf, sizeof buf, "%s", _("Libre: abierto para la app"));
                col = AOS_C_GREEN;
            }
            break;
        }
        lv_label_set_text(usa_ui.dev_status, buf);
        lv_obj_set_style_text_color(usa_ui.dev_status, col, 0);
    }
    switch (usa_ui.tab) {
    case USA_TAB_HID:  usa_hid_refresh(force); break;
    case USA_TAB_CTL:  usa_ctl_refresh(force); break;
    case USA_TAB_BULK: usa_bulk_refresh(force); break;
    default: break;
    }
}
