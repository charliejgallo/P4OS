/*
 * P4OS - USB analyser: the HID, control and bulk test tabs.
 *
 *   HID      one HID interface at a time: its reports live, decoded with
 *            its report descriptor (from the interrupt endpoint when the
 *            interface is free, by GET_REPORT on the control pipe when the
 *            system holds it), the fields, and the items one by one.
 *   Control  a request by hand: the three parts of bmRequestType as
 *            choices, bRequest, wValue, wIndex and wLength on a hex pad,
 *            the data for one that goes out, presets for the usual ones;
 *            the answer in hex and ASCII and the last requests.
 *   Prueba   the speed of a bulk OUT/IN pair, for a loopback test device
 *            (Gadget Zero, an FX2 with bulkloop): writing, reading, or
 *            both with every byte checked. Never on a device the system
 *            holds; on one it does not know as a test device, only after
 *            the user says it is one.
 */
#include "usa.h"

#include "aos_i18n.h"
#include "aos_mono.h"
#include "aos_sys_glyphs.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool dev_system(void)
{
    bool sys = usa_ui.det && usa_ui.det->info.system;
    usa_lock();
    for (int i = 0; i < usa_sh.ndevs; i++)
        if (usa_sh.devs[i].key == usa_ui.sel_key) sys = usa_sh.devs[i].system;
    usa_unlock();
    return sys;
}

static bool dev_ready(void)
{
    usa_lock();
    bool ok = usa_sh.det_state == USA_DET_READY;
    usa_unlock();
    return ok && usa_ui.det;
}

/* the configuration in use, or the first */
static int active_cfg(const usa_detail_t *d)
{
    for (int i = 0; i < d->ncfg; i++)
        if (d->cfg[i][5] == d->active) return i;
    return d->ncfg ? 0 : -1;
}

/* ================================================================ HID */

static lv_obj_t *s_hid_raw;
static int s_hp_for = -1;

static void hid_pick_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    usa_io_hid(NULL);
    usa_ui.hid_sel = i;
    s_hp_for = -1;
    usa_dev_set_tab_later(USA_TAB_HID);
}

static void hid_request(usa_hidreq_t *q)
{
    const usa_hidif_t *h = &usa_ui.det->hid[usa_ui.hid_sel];
    memset(q, 0, sizeof *q);
    q->intf = h->intf;
    q->ep_in = h->ep_in;
    q->in_mps = h->in_mps;
    q->addr = usa_ui.det->addr;
    q->by_control = dev_system() || !h->ep_in;
    if (usa_ui.hp) {
        for (int id = 0; id < 256 && q->nids < 16; id++)
            if (usa_ui.hp->bytes[0][id]) {
                q->ids[q->nids] = (uint8_t)id;
                q->lens[q->nids] = (uint8_t)(usa_ui.hp->bytes[0][id] + (usa_ui.hp->ids ? 1 : 0));
                q->nids++;
            }
    }
}

static void hid_toggle_cb(lv_event_t *e)
{
    (void)e;
    usa_lock();
    bool on = usa_sh.hid_on;
    usa_unlock();
    if (on) usa_io_hid(NULL);
    else if (!dev_ready()) aos_ui_toast(_("El dispositivo no está abierto"), 1800);
    else {
        usa_hidreq_t q;
        hid_request(&q);
        usa_io_hid(&q);
    }
    usa_hid_refresh(true);
}

void usa_hid_build(lv_obj_t *c)
{
    lv_obj_t *col = usa_column(c, lv_obj_get_width(c), lv_obj_get_height(c));
    usa_ui.hid_live = usa_ui.hid_stat = usa_ui.hid_btn_lbl = NULL;
    s_hid_raw = NULL;
    if (!usa_ui.det) {
        usa_text(col, _("Leyendo los descriptores..."), aos_font_small, AOS_C_DIM);
        return;
    }
    const usa_detail_t *d = usa_ui.det;
    if (!d->nhid) {
        usa_text(col, _("Este dispositivo no tiene interfaces HID."), aos_font_small, AOS_C_DIM);
        return;
    }
    if (usa_ui.hid_sel >= d->nhid) usa_ui.hid_sel = 0;
    const usa_hidif_t *h = &d->hid[usa_ui.hid_sel];
    char buf[300], un[48];
    if (d->nhid > 1) {
        lv_obj_t *row = lv_obj_create(col);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_gap(row, 10, 0);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        for (int i = 0; i < d->nhid; i++) {
            uint32_t app = d->hid[i].rd ? usa_hid_app_usage(d->hid[i].rd, d->hid[i].rd_len) : 0;
            if (app) usa_hid_usage_name(app, un, sizeof un);
            else snprintf(un, sizeof un, "HID");
            snprintf(buf, sizeof buf, _("Interfaz %d · %s"), d->hid[i].intf, un);
            usa_pill(row, buf, i == usa_ui.hid_sel, hid_pick_cb, (void *)(intptr_t)i);
        }
    }
    if (!h->rd) {
        if (d->light)
            snprintf(buf, sizeof buf, _("El driver del sistema no leyó el descriptor de reporte de la interfaz %d. Releer (arriba) se lo pide "
                                        "al dispositivo."), h->intf);
        else
            snprintf(buf, sizeof buf, _("No se pudo leer el descriptor de reporte de la interfaz %d (%s)."), h->intf,
                     usa_result_text(h->rd_err));
        usa_text(col, buf, aos_font_small, AOS_C_ORANGE);
        return;
    }
    if (s_hp_for != usa_ui.hid_sel || !usa_ui.hp) {
        if (!usa_ui.hp) usa_ui.hp = usa_alloc(sizeof(usa_hparse_t));
        if (!usa_ui.hp) return;
        usa_hid_parse(h->rd, h->rd_len, usa_ui.hp);
        s_hp_for = usa_ui.hid_sel;
    }

    /* live */
    lv_obj_t *card = usa_card(col);
    lv_obj_t *top = lv_obj_create(card);
    lv_obj_remove_style_all(top);
    lv_obj_set_size(top, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(top, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(top, LV_OBJ_FLAG_SCROLLABLE);
    aos_label(top, _("Reportes en vivo"), aos_font_body, AOS_C_TEXT);
    lv_obj_t *b = usa_btn(top, AOS_SYM_PLAY, _("Leer"), hid_toggle_cb, NULL);
    lv_obj_set_style_bg_color(b, AOS_C_GREEN, 0);
    usa_ui.hid_btn_lbl = lv_obj_get_child(b, 1);
    usa_ui.hid_stat = usa_text(card, "", aos_font_caption, AOS_C_DIM);
    usa_ui.hid_live = usa_text(card, "", aos_font_small, AOS_C_TEXT);
    s_hid_raw = usa_text(card, "", &aos_mono_18, AOS_C_DIM);

    /* the fields */
    card = usa_card(col);
    uint32_t app = usa_hid_app_usage(h->rd, h->rd_len);
    usa_hid_usage_name(app, un, sizeof un);
    snprintf(buf, sizeof buf, _("Campos · %s"), app ? un : "HID");
    usa_text(card, buf, aos_font_body, AOS_C_TEXT);
    if (h->ep_in) {
        bool hs = d->info.d.speed == 2;
        unsigned ms = hs ? (h->in_interval >= 1 && h->in_interval <= 16 ? (1u << (h->in_interval - 1)) / 8 : 0) : h->in_interval;
        snprintf(buf, sizeof buf, _("Interfaz %d · endpoint 0x%02X de %d bytes, cada %u ms"), h->intf, h->ep_in, h->in_mps,
                 ms ? ms : 1);
    } else snprintf(buf, sizeof buf, _("Interfaz %d · sin endpoint de entrada: sólo por el control"), h->intf);
    usa_text(card, buf, aos_font_caption, AOS_C_DIM);
    usa_hid_fields_text(usa_ui.hp, usa_ui.txt, 16 * 1024);
    usa_text(card, usa_ui.txt, aos_font_caption, AOS_C_TEXT);
    if (usa_ui.hp->error[0]) usa_text(card, usa_ui.hp->error, aos_font_caption, AOS_C_ORANGE);

    /* the items */
    card = usa_card(col);
    snprintf(buf, sizeof buf, _("Descriptor de reporte · %d bytes"), h->rd_len);
    usa_text(card, buf, aos_font_body, AOS_C_TEXT);
    usa_hid_listing(h->rd, h->rd_len, usa_ui.txt, 32 * 1024);
    usa_text(card, usa_ui.txt, &aos_mono_18, lv_color_hex(0xD0D0D5));
    usa_ui.hid_gen_shown = 0;
    usa_hid_refresh(true);
}

void usa_hid_refresh(bool force)
{
    if (!usa_ui.hid_live || !usa_ui.hp) return;
    usa_lock();
    uint32_t gen = usa_sh.hid_gen;
    if (!force && gen == usa_ui.hid_gen_shown) {
        usa_unlock();
        return;
    }
    usa_ui.hid_gen_shown = gen;
    bool on = usa_sh.hid_on;
    int st = usa_sh.hid_state, n = usa_sh.nhlog;
    uint32_t reports = usa_sh.hid_reports, errors = usa_sh.hid_errors, t0 = usa_sh.hid_t0, lost = usa_sh.hid_dropped;
    static uint8_t log[USA_HLOG][USA_RPT_MAX];
    static uint8_t loglen[USA_HLOG];
    static uint32_t logms[USA_HLOG];
    memcpy(log, usa_sh.hlog, sizeof log);
    memcpy(loglen, usa_sh.hlog_len, sizeof loglen);
    memcpy(logms, usa_sh.hlog_ms, sizeof logms);
    usa_unlock();

    lv_label_set_text(usa_ui.hid_btn_lbl, on ? _("Parar") : _("Leer"));
    lv_obj_set_style_bg_color(lv_obj_get_parent(usa_ui.hid_btn_lbl), on ? AOS_C_RED : AOS_C_GREEN, 0);
    lv_label_set_text(lv_obj_get_child(lv_obj_get_parent(usa_ui.hid_btn_lbl), 0), on ? AOS_SYM_STOP : AOS_SYM_PLAY);
    char buf[300];
    const usa_hidif_t *h = &usa_ui.det->hid[usa_ui.hid_sel];
    int w = 0;
    switch (st) {
    case USA_HID_INTR:
        w = snprintf(buf, sizeof buf, _("Del endpoint 0x%02X, con la interfaz %d reclamada."), h->ep_in, h->intf);
        break;
    case USA_HID_CTRL:
        w = snprintf(buf, sizeof buf, "%s", dev_system() ? _("Por GET_REPORT en el control: el sistema tiene la interfaz y no se le quita.")
                                                          : _("Por GET_REPORT en el control."));
        break;
    case USA_HID_CTRL_CLAIM_FAILED:
        w = snprintf(buf, sizeof buf, "%s", _("No se pudo reclamar la interfaz: se lee por GET_REPORT en el control."));
        break;
    case USA_HID_WATCH:
        w = snprintf(buf, sizeof buf, "%s", _("Una copia de lo que recibe el driver del sistema: al dispositivo no se le pide nada."));
        break;
    case USA_HID_GONE: w = snprintf(buf, sizeof buf, "%s", _("Se desenchufó.")); break;
    case USA_HID_NOHANDLE: w = snprintf(buf, sizeof buf, "%s", _("El dispositivo no está abierto.")); break;
    default:
        w = snprintf(buf, sizeof buf, "%s", dev_system() ? _("Tocá Leer. El sistema usa esta interfaz: se copian los reportes que recibe su driver, sin pedirle nada al dispositivo.")
                                                          : _("Tocá Leer: se reclama la interfaz y se lee su endpoint."));
        break;
    }
    if (on || reports) {
        uint32_t el = usa_ms() - t0;
        float rate = el ? (float)reports * 1000.0f / (float)el : 0.0f;
        w += snprintf(buf + w, sizeof buf - (size_t)w, _("\n%u reportes · %u errores · %.1f por segundo"), (unsigned)reports,
                      (unsigned)errors, (double)rate);
        if (lost && w < (int)sizeof buf)
            snprintf(buf + w, sizeof buf - (size_t)w, _(" · %u perdidos"), (unsigned)lost);
    }
    lv_label_set_text(usa_ui.hid_stat, buf);
    if (!n) {
        lv_label_set_text(usa_ui.hid_live, on ? _("Esperando un reporte... (un teclado manda sólo cuando cambia algo)") : "");
        lv_label_set_text(s_hid_raw, "");
        return;
    }
    usa_hid_decode(usa_ui.hp, log[0], loglen[0], usa_ui.txt, 4096);
    lv_label_set_text(usa_ui.hid_live, usa_ui.txt);
    int o = 0, per = usa_ui.land ? 24 : 16;
    for (int i = 0; i < n && o < 4000; i++) {
        uint32_t ago = logms[0] - logms[i];
        o += snprintf(usa_ui.txt + o, (size_t)(4096 - o), "%s-%u.%02us ", i ? "\n" : "", (unsigned)(ago / 1000),
                      (unsigned)(ago % 1000 / 10));
        for (int k = 0; k < loglen[i] && k < per && o < 4000; k++) o += snprintf(usa_ui.txt + o, (size_t)(4096 - o), "%02X ", log[i][k]);
        if (loglen[i] > per) o += snprintf(usa_ui.txt + o, (size_t)(4096 - o), "...");
    }
    lv_label_set_text(s_hid_raw, usa_ui.txt);
}

/* ================================================================ control */

static lv_obj_t *s_ctl_rows[7];

static const char *std_req_name(uint8_t r)
{
    static const char *const N[] = { "GET_STATUS", "CLEAR_FEATURE", NULL, "SET_FEATURE", NULL, "SET_ADDRESS", "GET_DESCRIPTOR",
                                     "SET_DESCRIPTOR", "GET_CONFIGURATION", "SET_CONFIGURATION", "GET_INTERFACE", "SET_INTERFACE",
                                     "SYNCH_FRAME" };
    return r < sizeof N / sizeof N[0] ? N[r] : NULL;
}

/* the class of the interface wIndex names, in the configuration in use */
static uint8_t intf_class(uint8_t intf, uint8_t *sub)
{
    *sub = 0;
    if (!usa_ui.det) return 0;
    int ci = active_cfg(usa_ui.det);
    if (ci < 0) return 0;
    const uint8_t *c = usa_ui.det->cfg[ci];
    int len = usa_ui.det->cfg_len[ci];
    for (int o = c[0]; o + 2 <= len && c[o] >= 2 && o + c[o] <= len; o += c[o])
        if (c[o + 1] == 4 && c[o] >= 9 && c[o + 2] == intf) {
            *sub = c[o + 6];
            return c[o + 5];
        }
    return 0;
}

static const char *req_name(const usa_setup_t *s, char *tmp, size_t cap)
{
    uint8_t type = (s->type >> 5) & 3;
    if (type == 0) {
        const char *n = std_req_name(s->req);
        return n ? n : _("desconocido");
    }
    if (type == 2) return _("del fabricante: lo define cada aparato");
    uint8_t sub, cls = (s->type & 0x1F) == 1 ? intf_class((uint8_t)s->index, &sub) : 0;
    const char *n = NULL;
    if (cls == 0x03) {
        static const char *const H[] = { NULL, "GET_REPORT", "GET_IDLE", "GET_PROTOCOL", NULL, NULL, NULL, NULL, NULL, "SET_REPORT",
                                         "SET_IDLE", "SET_PROTOCOL" };
        n = s->req < 12 ? H[s->req] : NULL;
    } else if (cls == 0x02) {
        n = s->req == 0x20 ? "SET_LINE_CODING" : s->req == 0x21 ? "GET_LINE_CODING" : s->req == 0x22 ? "SET_CONTROL_LINE_STATE"
          : s->req == 0x23 ? "SEND_BREAK" : NULL;
    } else if (cls == 0x08) {
        n = s->req == 0xFE ? "GET_MAX_LUN" : s->req == 0xFF ? "Bulk-Only Mass Storage Reset" : NULL;
    } else if (cls == 0x01 || cls == 0x0E) {
        n = s->req == 0x01 ? "SET_CUR" : s->req == 0x81 ? "GET_CUR" : s->req == 0x82 ? "GET_MIN" : s->req == 0x83 ? "GET_MAX"
          : s->req == 0x84 ? "GET_RES" : s->req == 0x85 ? "GET_LEN" : s->req == 0x86 ? "GET_INFO" : s->req == 0x87 ? "GET_DEF" : NULL;
    }
    if (n) return n;
    snprintf(tmp, cap, "%s", _("de la clase"));
    return tmp;
}

static const char *ctl_refuse(const usa_setup_t *s)
{
    bool std = ((s->type >> 5) & 3) == 0, in = s->type & 0x80;
    if (std && s->req == 0x05) return _("SET_ADDRESS es del host: cambiar la dirección deja al dispositivo afuera.");
    if (std && s->req == 0x09) return _("SET_CONFIGURATION es del host: lo hizo al enumerarlo.");
    if (dev_system() && !in) return _("Lo usa el sistema: sólo pedidos de entrada, que leen.");
    if (dev_system() && ((s->type >> 5) & 3) == 2) return _("Lo usa el sistema: nada de pedidos del fabricante.");
    if (s->length > 4096) return _("wLength: hasta 4096 bytes.");
    if (!dev_ready()) return _("El dispositivo no está abierto.");
    return NULL;
}

static void ctl_preset(usa_setup_t *s, int p)
{
    uint8_t sub;
    memset(s, 0, sizeof *s);
    switch (p) {
    case 0: s->type = 0x80; s->req = 0x00; s->length = 2; break;                               /* GET_STATUS */
    case 1: s->type = 0x80; s->req = 0x06; s->value = 0x0100; s->length = 18; break;           /* device */
    case 2: s->type = 0x80; s->req = 0x06; s->value = 0x0200; s->length = 255; break;          /* configuration */
    case 3: s->type = 0x80; s->req = 0x06; s->value = 0x0300; s->length = 255; break;          /* languages */
    case 4: s->type = 0x80; s->req = 0x08; s->length = 1; break;                               /* GET_CONFIGURATION */
    case 5:                                                                                    /* HID GET_REPORT */
        s->type = 0xA1;
        s->req = 0x01;
        if (usa_ui.det && usa_ui.det->nhid) {
            const usa_hidif_t *h = &usa_ui.det->hid[usa_ui.hid_sel < usa_ui.det->nhid ? usa_ui.hid_sel : 0];
            s->index = h->intf;
            uint8_t id = 0;
            usa_hparse_t *hp = usa_ui.hp;
            if (hp && s_hp_for >= 0)
                for (int i = 0; i < 256; i++)
                    if (hp->bytes[0][i]) {
                        id = (uint8_t)i;
                        break;
                    }
            s->value = (uint16_t)(0x0100 | id);
            s->length = 64;
        }
        break;
    case 6:                                                                                    /* HID report descriptor */
        s->type = 0x81;
        s->req = 0x06;
        s->value = 0x2200;
        s->index = usa_ui.det && usa_ui.det->nhid ? usa_ui.det->hid[0].intf : 0;
        s->length = 255;
        break;
    case 7:                                                                                    /* CDC GET_LINE_CODING */
        s->type = 0xA1;
        s->req = 0x21;
        s->length = 7;
        for (int i = 0; i < 8; i++)
            if (intf_class((uint8_t)i, &sub) == 0x02) {
                s->index = (uint16_t)i;
                break;
            }
        break;
    case 8:                                                                                    /* MSC GET_MAX_LUN */
        s->type = 0xA1;
        s->req = 0xFE;
        s->length = 1;
        for (int i = 0; i < 8; i++)
            if (intf_class((uint8_t)i, &sub) == 0x08) {
                s->index = (uint16_t)i;
                break;
            }
        break;
    }
}

static void ctl_rows_update(void);

static void dir_cb(lv_event_t *e)
{
    int v = (int)(intptr_t)lv_event_get_user_data(e);
    if (v < 2) usa_ui.form.type = (uint8_t)((usa_ui.form.type & 0x7F) | (v ? 0x80 : 0));
    else if (v < 5) usa_ui.form.type = (uint8_t)((usa_ui.form.type & 0x9F) | (v - 2) << 5);
    else usa_ui.form.type = (uint8_t)((usa_ui.form.type & 0xE0) | (v - 5));
    usa_dev_set_tab_later(USA_TAB_CTL);
}

static void preset_cb(lv_event_t *e)
{
    ctl_preset(&usa_ui.form, (int)(intptr_t)lv_event_get_user_data(e));
    usa_dev_set_tab_later(USA_TAB_CTL);
}

static void hex_done(uint32_t v, void *ud)
{
    int f = (int)(intptr_t)ud;
    switch (f) {
    case 0: usa_ui.form.type = (uint8_t)v; break;
    case 1: usa_ui.form.req = (uint8_t)v; break;
    case 2: usa_ui.form.value = (uint16_t)v; break;
    case 3: usa_ui.form.index = (uint16_t)v; break;
    case 4: usa_ui.form.length = (uint16_t)v; break;
    }
    usa_dev_set_tab(USA_TAB_CTL);
}

static void data_done(const char *t)
{
    usa_ui.form.out_len = 0;
    while (*t && usa_ui.form.out_len < (int)sizeof usa_ui.form.out) {
        while (*t == ' ' || *t == ',') t++;
        if (!*t) break;
        char *end;
        unsigned long v = strtoul(t, &end, 16);
        if (end == t) break;
        usa_ui.form.out[usa_ui.form.out_len++] = (uint8_t)v;
        t = end;
    }
    if (!(usa_ui.form.type & 0x80)) usa_ui.form.length = (uint16_t)usa_ui.form.out_len;
    usa_dev_set_tab(USA_TAB_CTL);
}

static void field_cb(lv_event_t *e)
{
    int f = (int)(intptr_t)lv_event_get_user_data(e);
    static const char *const N[] = { "bmRequestType", "bRequest", "wValue", "wIndex", "wLength" };
    if (f == 5) {
        char t[200];
        int o = 0;
        t[0] = 0;
        for (int i = 0; i < usa_ui.form.out_len && o < (int)sizeof t - 4; i++) o += snprintf(t + o, sizeof t - (size_t)o, "%02X ", usa_ui.form.out[i]);
        usa_text_entry(_("Datos que salen"), t, data_done);
        return;
    }
    uint32_t v = f == 0 ? usa_ui.form.type : f == 1 ? usa_ui.form.req : f == 2 ? usa_ui.form.value : f == 3 ? usa_ui.form.index : usa_ui.form.length;
    usa_hexpad(N[f], v, f < 2 ? 2 : 4, hex_done, (void *)(intptr_t)f);
}

static void send_cb(lv_event_t *e)
{
    (void)e;
    const char *why = ctl_refuse(&usa_ui.form);
    if (why) {
        aos_ui_toast(why, 2600);
        return;
    }
    usa_io_control(&usa_ui.form);
    usa_ui.hist_sel = 0;
}

static void hist_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    usa_lock();
    if (i < usa_sh.nhist) usa_ui.form = usa_sh.hist[i].s;
    usa_unlock();
    usa_ui.hist_sel = i;
    usa_dev_set_tab_later(USA_TAB_CTL);
}

static void clear_cb(lv_event_t *e)
{
    (void)e;
    usa_io_clear_history();
}

static lv_obj_t *form_row(lv_obj_t *parent, int f)
{
    lv_obj_t *r = lv_obj_create(parent);
    lv_obj_remove_style_all(r);
    lv_obj_set_size(r, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(r, 12, 0);
    lv_obj_set_style_radius(r, 14, 0);
    lv_obj_set_style_bg_color(r, AOS_C_CARD2, 0);
    lv_obj_set_style_bg_color(r, lv_color_hex(0x3A3A3C), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r, field_cb, LV_EVENT_CLICKED, (void *)(intptr_t)f);
    lv_obj_t *l = lv_label_create(r);
    lv_label_set_recolor(l, true);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_font(l, aos_font_small, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(0x8E8E93), 0);
    aos_make_decorative(l);
    return l;
}

static void ctl_rows_update(void)
{
    const usa_setup_t *s = &usa_ui.form;
    char b[300], tmp[64];
    static const char *const T[] = { N_("estándar"), N_("de la clase"), N_("del fabricante"), N_("reservado") };
    static const char *const R[] = { N_("al dispositivo"), N_("a una interfaz"), N_("a un endpoint"), N_("a otro") };
    uint8_t rcp = s->type & 0x1F;
    snprintf(b, sizeof b, "#5AC8FA bmRequestType# #FFFFFF 0x%02X#\n%s, %s, %s", s->type,
             (s->type & 0x80) ? _("de entrada (lee)") : _("de salida (escribe)"), _(T[(s->type >> 5) & 3]), rcp < 4 ? _(R[rcp]) : _(R[3]));
    lv_label_set_text(s_ctl_rows[0], b);
    snprintf(b, sizeof b, "#5AC8FA bRequest# #FFFFFF 0x%02X#\n%s", s->req, req_name(s, tmp, sizeof tmp));
    lv_label_set_text(s_ctl_rows[1], b);
    const char *vm = "";
    char vbuf[120] = "";
    if (((s->type >> 5) & 3) == 0 && (s->req == 0x06 || s->req == 0x07)) {
        uint8_t dt = (uint8_t)(s->value >> 8);
        const char *tn = dt == 1 ? _("dispositivo") : dt == 2 ? _("configuración") : dt == 3 ? _("texto") : dt == 6 ? _("calificador")
                       : dt == 7 ? _("configuración a la otra velocidad") : dt == 0x0F ? "BOS" : dt == 0x22 ? _("reporte HID")
                       : dt == 0x21 ? "HID" : _("otro");
        snprintf(vbuf, sizeof vbuf, _("descriptor de %s, número %u"), tn, s->value & 0xFF);
        vm = vbuf;
    } else if (s->req == 0x01 && (s->type & 0x7F) == 0x21) {
        uint8_t t = (uint8_t)(s->value >> 8);
        snprintf(vbuf, sizeof vbuf, _("reporte de %s, número %u"), t == 1 ? _("entrada") : t == 2 ? _("salida") : _("característica"),
                 s->value & 0xFF);
        vm = vbuf;
    }
    snprintf(b, sizeof b, "#5AC8FA wValue# #FFFFFF 0x%04X#%s%s", s->value, vm[0] ? "\n" : "", vm);
    lv_label_set_text(s_ctl_rows[2], b);
    const char *im = "";
    char ibuf[120] = "";
    if (((s->type >> 5) & 3) == 0 && s->req == 0x06 && (s->value >> 8) == 3 && s->index) {
        snprintf(ibuf, sizeof ibuf, _("el idioma: %s"), usa_lang_name(s->index));
        im = ibuf;
    } else if (rcp == 1) {
        uint8_t sub, cls = intf_class((uint8_t)s->index, &sub);
        snprintf(ibuf, sizeof ibuf, _("la interfaz %u (%s)"), s->index & 0xFF, usa_class_name(cls));
        im = ibuf;
    } else if (rcp == 2) {
        snprintf(ibuf, sizeof ibuf, _("el endpoint 0x%02X"), s->index & 0xFF);
        im = ibuf;
    }
    snprintf(b, sizeof b, "#5AC8FA wIndex# #FFFFFF 0x%04X#%s%s", s->index, im[0] ? "\n" : "", im);
    lv_label_set_text(s_ctl_rows[3], b);
    snprintf(b, sizeof b, "#5AC8FA wLength# #FFFFFF 0x%04X#\n%s", s->length,
             (s->type & 0x80) ? _("cuántos bytes se esperan, como mucho") : _("cuántos bytes salen"));
    lv_label_set_text(s_ctl_rows[4], b);
    if (s_ctl_rows[5]) {
        int o = snprintf(b, sizeof b, "#5AC8FA %s# #FFFFFF ", _("Datos"));
        for (int i = 0; i < s->out_len && o < (int)sizeof b - 4; i++) o += snprintf(b + o, sizeof b - (size_t)o, "%02X ", s->out[i]);
        if (s->out_len) snprintf(b + o, sizeof b - (size_t)o, "#");
        else snprintf(b + o, sizeof b - (size_t)o, "#%s", _("ninguno: tocá para escribirlos"));
        lv_label_set_text(s_ctl_rows[5], b);
    }
}

static lv_obj_t *pill_row(lv_obj_t *parent)
{
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_gap(row, 8, 0);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    return row;
}

void usa_ctl_build(lv_obj_t *c)
{
    lv_obj_t *col = usa_column(c, lv_obj_get_width(c), lv_obj_get_height(c));
    if (!usa_ui.form.type && !usa_ui.form.req && !usa_ui.form.length) ctl_preset(&usa_ui.form, 1);
    memset(s_ctl_rows, 0, sizeof s_ctl_rows);
    bool sys = dev_system();

    lv_obj_t *card = usa_card(col);
    usa_text(card, _("Pedido de control"), aos_font_body, AOS_C_TEXT);
    lv_obj_t *row = pill_row(card);
    usa_pill(row, _("Entrada (IN)"), usa_ui.form.type & 0x80, dir_cb, (void *)1);
    usa_pill(row, _("Salida (OUT)"), !(usa_ui.form.type & 0x80), dir_cb, (void *)0);
    row = pill_row(card);
    static const char *const T[] = { N_("Estándar"), N_("Clase"), N_("Del fabricante") };
    for (int i = 0; i < 3; i++) usa_pill(row, _(T[i]), ((usa_ui.form.type >> 5) & 3) == i, dir_cb, (void *)(intptr_t)(2 + i));
    row = pill_row(card);
    static const char *const R[] = { N_("Dispositivo"), N_("Interfaz"), N_("Endpoint"), N_("Otro") };
    for (int i = 0; i < 4; i++) usa_pill(row, _(R[i]), (usa_ui.form.type & 0x1F) == i, dir_cb, (void *)(intptr_t)(5 + i));
    for (int i = 0; i < 5; i++) s_ctl_rows[i] = form_row(card, i);
    if (!(usa_ui.form.type & 0x80)) s_ctl_rows[5] = form_row(card, 5);
    ctl_rows_update();
    lv_obj_t *send = usa_btn(card, AOS_SYM_SEND, _("Mandar"), send_cb, NULL);
    lv_obj_set_width(send, LV_PCT(100));
    lv_obj_set_style_bg_color(send, AOS_C_GREEN, 0);
    const char *why = ctl_refuse(&usa_ui.form);
    if (why) usa_text(card, why, aos_font_caption, AOS_C_ORANGE);
    else if (((usa_ui.form.type >> 5) & 3) == 2)
        usa_text(card, _("Ojo: un pedido del fabricante que el aparato no conoce puede colgarlo hasta desenchufarlo."), aos_font_caption,
                 AOS_C_ORANGE);
    if (sys) usa_text(card, _("El sistema usa este dispositivo: sólo se mandan pedidos que leen."), aos_font_caption, AOS_C_DIM);

    card = usa_card(col);
    usa_text(card, _("Atajos"), aos_font_small, AOS_C_DIM);
    row = pill_row(card);
    usa_pill(row, "GET_STATUS", false, preset_cb, (void *)0);
    usa_pill(row, _("Dispositivo"), false, preset_cb, (void *)1);
    usa_pill(row, _("Configuración"), false, preset_cb, (void *)2);
    usa_pill(row, _("Idiomas"), false, preset_cb, (void *)3);
    usa_pill(row, "GET_CONFIGURATION", false, preset_cb, (void *)4);
    uint8_t sub;
    bool cdc = false, msc = false;
    for (int i = 0; i < 8; i++) {
        uint8_t k = intf_class((uint8_t)i, &sub);
        cdc |= k == 0x02;
        msc |= k == 0x08;
    }
    if (usa_ui.det && usa_ui.det->nhid) {
        usa_pill(row, "HID GET_REPORT", false, preset_cb, (void *)5);
        usa_pill(row, _("Reporte HID"), false, preset_cb, (void *)6);
    }
    if (cdc) usa_pill(row, "GET_LINE_CODING", false, preset_cb, (void *)7);
    if (msc) usa_pill(row, "GET_MAX_LUN", false, preset_cb, (void *)8);

    card = usa_card(col);
    usa_text(card, _("Respuesta"), aos_font_body, AOS_C_TEXT);
    usa_ui.ctl_resp = usa_text(card, "", &aos_mono_18, AOS_C_TEXT);

    card = usa_card(col);
    row = lv_obj_create(card);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    aos_label(row, _("Historial"), aos_font_body, AOS_C_TEXT);
    usa_pill(row, _("Borrar"), false, clear_cb, NULL);
    usa_ui.ctl_hist = lv_obj_create(card);
    lv_obj_remove_style_all(usa_ui.ctl_hist);
    lv_obj_set_size(usa_ui.ctl_hist, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(usa_ui.ctl_hist, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(usa_ui.ctl_hist, 6, 0);
    lv_obj_remove_flag(usa_ui.ctl_hist, LV_OBJ_FLAG_SCROLLABLE);
    usa_ui.hist_gen_shown = 0;
    usa_ctl_refresh(true);
}

const char *usa_result_text(int r)
{
    switch (r) {
    case AOS_USB_RAW_STALL:   return _("STALL: el dispositivo no lo acepta");
    case AOS_USB_RAW_TIMEOUT: return _("no contestó a tiempo");
    case AOS_USB_RAW_GONE:    return _("se desenchufó, o no está abierto");
    default:                  return _("error del host");
    }
}

static void dump(const uint8_t *p, int n, char *out, int cap)
{
    int per = usa_ui.land ? 16 : 8, o = 0;
    out[0] = 0;
    for (int i = 0; i < n && o < cap - 120; i += per) {
        o += snprintf(out + o, (size_t)(cap - o), "%s%04X  ", i ? "\n" : "", i);
        for (int k = 0; k < per; k++) {
            if (i + k < n) o += snprintf(out + o, (size_t)(cap - o), "%02X ", p[i + k]);
            else o += snprintf(out + o, (size_t)(cap - o), "   ");
        }
        o += snprintf(out + o, (size_t)(cap - o), " ");
        for (int k = 0; k < per && i + k < n; k++) out[o++] = p[i + k] >= 32 && p[i + k] < 127 ? (char)p[i + k] : '.';
        out[o] = 0;
    }
}

void usa_ctl_refresh(bool force)
{
    if (!usa_ui.ctl_hist || !usa_ui.ctl_resp) return;
    usa_lock();
    uint32_t gen = usa_sh.hist_gen;
    bool busy = usa_sh.ctl_busy || usa_sh.ctl_pending;
    if (!force && gen == usa_ui.hist_gen_shown) {
        usa_unlock();
        return;
    }
    usa_ui.hist_gen_shown = gen;
    int n = usa_sh.nhist;
    static usa_ctlrec_t h[USA_HIST_MAX];
    memcpy(h, usa_sh.hist, sizeof(usa_ctlrec_t) * (size_t)n);
    /* the shown answer's bytes, copied while the thread cannot free them */
    static uint8_t data[4096];
    int sel = usa_ui.hist_sel < n ? usa_ui.hist_sel : 0;
    int dl = n && h[sel].result > 0 && h[sel].data ? h[sel].result : 0;
    if (dl > (int)sizeof data) dl = sizeof data;
    if (dl) memcpy(data, h[sel].data, (size_t)dl);
    usa_unlock();

    char *t = usa_ui.txt;
    if (!n) lv_label_set_text(usa_ui.ctl_resp, busy ? _("Mandando...") : _("Todavía nada. Elegí un pedido y tocá Mandar."));
    else {
        const usa_ctlrec_t *r = &h[sel];
        int o;
        if (r->result >= 0) {
            o = snprintf(t, 8192, _("%d bytes en %u µs"), r->result, (unsigned)r->took_us);
            if (dl) {
                t[o++] = '\n';
                dump(data, dl, t + o, 8192 - o);
            } else if (!(r->s.type & 0x80)) snprintf(t + o, (size_t)(8192 - o), "%s", _("\nAceptado."));
        } else snprintf(t, 8192, "%s", usa_result_text(r->result));
        lv_label_set_text(usa_ui.ctl_resp, t);
        lv_obj_set_style_text_color(usa_ui.ctl_resp, r->result >= 0 ? AOS_C_TEXT : AOS_C_ORANGE, 0);
    }
    if (usa_finger_down() && !force) return;
    lv_obj_clean(usa_ui.ctl_hist);
    if (!n) {
        usa_text(usa_ui.ctl_hist, _("Vacío"), aos_font_caption, AOS_C_DIM);
        return;
    }
    for (int i = 0; i < n; i++) {
        const usa_ctlrec_t *r = &h[i];
        char tmp[64], b[200], res[64];
        if (r->result >= 0) snprintf(res, sizeof res, _("%d bytes"), r->result);
        else snprintf(res, sizeof res, "%s", r->result == AOS_USB_RAW_STALL ? "STALL" : r->result == AOS_USB_RAW_TIMEOUT ? "timeout" : _("error"));
        snprintf(b, sizeof b, "%02X %02X %04X %04X %04X  %s  -> %s", r->s.type, r->s.req, r->s.value, r->s.index, r->s.length,
                 req_name(&r->s, tmp, sizeof tmp), res);
        lv_obj_t *row = lv_obj_create(usa_ui.ctl_hist);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_style_pad_all(row, 10, 0);
        lv_obj_set_style_radius(row, 12, 0);
        lv_obj_set_style_bg_color(row, i == sel ? lv_color_hex(0x1F3A5F) : AOS_C_CARD2, 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(row, hist_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *l = usa_text(row, b, &aos_mono_18, r->result >= 0 ? AOS_C_TEXT : AOS_C_ORANGE);
        aos_make_decorative(l);
    }
}

/* ================================================================ bulk */

int usa_bulk_pairs(const usa_detail_t *d, usa_bulkpair_t *out, int max)
{
    int ci = active_cfg(d), n = 0;
    if (ci < 0) return 0;
    const uint8_t *c = d->cfg[ci];
    int len = d->cfg_len[ci];
    usa_bulkpair_t cur = { 0 };
    bool in_if = false;
    for (int o = c[0]; o + 2 <= len && c[o] >= 2 && o + c[o] <= len; o += c[o]) {
        const uint8_t *p = c + o;
        if (p[1] == 4 && p[0] >= 9) {
            if (in_if && cur.in && cur.out && n < max) out[n++] = cur;
            memset(&cur, 0, sizeof cur);
            cur.intf = p[2];
            cur.alt = p[3];
            in_if = true;
        } else if (in_if && p[1] == 5 && p[0] >= 7 && (p[3] & 3) == 2) {
            uint16_t mps = (uint16_t)((p[4] | p[5] << 8) & 0x7FF);
            if ((p[2] & 0x80) && !cur.in) cur.in = p[2];
            if (!(p[2] & 0x80) && !cur.out) {
                cur.out = p[2];
                cur.mps = mps;
            }
        }
    }
    if (in_if && cur.in && cur.out && n < max) out[n++] = cur;
    return n;
}

static const int BULK_SIZES[] = { 512, 4096, 16384 };
#define BULK_SECS 5

static void bulk_pick_cb(lv_event_t *e)
{
    int v = (int)(intptr_t)lv_event_get_user_data(e);
    if (v < 3) usa_ui.bulk_mode = v;
    else if (v < 6) usa_ui.bulk_size = v - 3;
    else if (v == 6) usa_ui.bulk_ok_unknown = !usa_ui.bulk_ok_unknown;
    else usa_ui.bulk_pair = v - 10;
    usa_dev_set_tab_later(USA_TAB_BULK);
}

static void bulk_go_cb(lv_event_t *e)
{
    (void)e;
    usa_lock();
    bool on = usa_sh.bulk_on;
    usa_unlock();
    if (on) {
        usa_io_bulk(false, 0, 0, 0, 0, 0, 0, 0);
        return;
    }
    usa_bulkpair_t pr[8];
    int np = usa_ui.det ? usa_bulk_pairs(usa_ui.det, pr, 8) : 0;
    if (!np || dev_system() || !dev_ready()) return;
    bool known = usa_known_loopback(usa_ui.det->info.d.vid, usa_ui.det->info.d.pid);
    if (!known && !usa_ui.bulk_ok_unknown) {
        aos_ui_toast(_("Primero marcá que es un dispositivo de prueba"), 2200);
        return;
    }
    const usa_bulkpair_t *p = &pr[usa_ui.bulk_pair < np ? usa_ui.bulk_pair : 0];
    usa_io_bulk(true, usa_ui.bulk_mode, BULK_SIZES[usa_ui.bulk_size], BULK_SECS, p->intf, p->alt, p->out, p->in);
}

void usa_bulk_build(lv_obj_t *c)
{
    lv_obj_t *col = usa_column(c, lv_obj_get_width(c), lv_obj_get_height(c));
    usa_ui.bulk_res = usa_ui.bulk_btn_lbl = NULL;
    if (!usa_ui.det) {
        usa_text(col, _("Leyendo los descriptores..."), aos_font_small, AOS_C_DIM);
        return;
    }
    usa_bulkpair_t pr[8];
    int np = usa_bulk_pairs(usa_ui.det, pr, 8);
    lv_obj_t *card = usa_card(col);
    usa_text(card, _("Velocidad de un endpoint bulk"), aos_font_body, AOS_C_TEXT);
    if (!np) {
        usa_text(card, _("No tiene una interfaz con endpoints bulk de entrada y de salida: no hay prueba de velocidad para él."),
                 aos_font_small, AOS_C_DIM);
        return;
    }
    if (dev_system()) {
        usa_text(card, _("Lo usa el sistema: no se le mandan datos de prueba. La prueba es para un dispositivo libre que devuelve lo "
                         "que recibe (loopback), como Gadget Zero o un FX2 con bulkloop."),
                 aos_font_small, AOS_C_ORANGE);
        return;
    }
    char buf[200];
    if (usa_ui.bulk_pair >= np) usa_ui.bulk_pair = 0;
    if (np > 1) {
        lv_obj_t *row = pill_row(card);
        for (int i = 0; i < np && i < 6; i++) {
            snprintf(buf, sizeof buf, _("Interfaz %d/%d: 0x%02X y 0x%02X"), pr[i].intf, pr[i].alt, pr[i].out, pr[i].in);
            usa_pill(row, buf, i == usa_ui.bulk_pair, bulk_pick_cb, (void *)(intptr_t)(10 + i));
        }
    }
    const usa_bulkpair_t *p = &pr[usa_ui.bulk_pair];
    snprintf(buf, sizeof buf, _("Escribe en 0x%02X y lee de 0x%02X (interfaz %d, alternativa %d), paquetes de %d bytes, durante %d s."),
             p->out, p->in, p->intf, p->alt, p->mps, BULK_SECS);
    usa_text(card, buf, aos_font_caption, AOS_C_DIM);
    bool known = usa_known_loopback(usa_ui.det->info.d.vid, usa_ui.det->info.d.pid);
    if (known) usa_text(card, _("Es un dispositivo de prueba conocido: devuelve lo que recibe."), aos_font_caption, AOS_C_GREEN);
    else {
        usa_text(card, _("No es un dispositivo de prueba conocido. Mandarle datos al azar a un aparato de verdad puede confundirlo: "
                         "hacelo sólo si sabés que es un loopback."),
                 aos_font_caption, AOS_C_ORANGE);
        lv_obj_t *row = pill_row(card);
        usa_pill(row, usa_ui.bulk_ok_unknown ? _("Sí, es de prueba") : _("Es de prueba (tocá para confirmar)"), usa_ui.bulk_ok_unknown,
                 bulk_pick_cb, (void *)6);
    }
    lv_obj_t *row = pill_row(card);
    static const char *const M[] = { N_("Ida y vuelta"), N_("Sólo escribir"), N_("Sólo leer") };
    for (int i = 0; i < 3; i++) usa_pill(row, _(M[i]), usa_ui.bulk_mode == i, bulk_pick_cb, (void *)(intptr_t)i);
    row = pill_row(card);
    static const char *const S[] = { "512 B", "4 KB", "16 KB" };
    for (int i = 0; i < 3; i++) usa_pill(row, S[i], usa_ui.bulk_size == i, bulk_pick_cb, (void *)(intptr_t)(3 + i));
    lv_obj_t *go = usa_btn(card, AOS_SYM_SPEEDOMETER, _("Medir"), bulk_go_cb, NULL);
    lv_obj_set_width(go, LV_PCT(100));
    lv_obj_set_style_bg_color(go, AOS_C_GREEN, 0);
    usa_ui.bulk_btn_lbl = lv_obj_get_child(go, 1);

    card = usa_card(col);
    usa_text(card, _("Resultado"), aos_font_body, AOS_C_TEXT);
    usa_ui.bulk_res = usa_text(card, "", aos_font_small, AOS_C_TEXT);
    usa_ui.bulk_gen_shown = 0;
    usa_bulk_refresh(true);
}

static void rate(uint64_t bytes, uint32_t ms, char *out, size_t cap)
{
    uint32_t kb = (uint32_t)(bytes / 1024);
    float mbs = ms ? (float)kb / 1024.0f * 1000.0f / (float)ms : 0.0f;
    snprintf(out, cap, mbs >= 1.0f ? _("%.2f MB/s") : _("%.0f KB/s"), (double)(mbs >= 1.0f ? mbs : mbs * 1024.0f));
}

void usa_bulk_refresh(bool force)
{
    if (!usa_ui.bulk_res) return;
    usa_lock();
    uint32_t gen = usa_sh.bulk_gen;
    if (!force && gen == usa_ui.bulk_gen_shown) {
        usa_unlock();
        return;
    }
    usa_ui.bulk_gen_shown = gen;
    bool on = usa_sh.bulk_on;
    int st = usa_sh.bulk_state, mode = usa_sh.bulk_mode;
    uint64_t tx = usa_sh.bulk_tx, rx = usa_sh.bulk_rx;
    uint32_t ms = usa_sh.bulk_ms, err = usa_sh.bulk_errors, bad = usa_sh.bulk_mismatch, tmo = usa_sh.bulk_timeouts;
    usa_unlock();
    if (usa_ui.bulk_btn_lbl) {
        lv_label_set_text(usa_ui.bulk_btn_lbl, on ? _("Parar") : _("Medir"));
        lv_obj_set_style_bg_color(lv_obj_get_parent(usa_ui.bulk_btn_lbl), on ? AOS_C_RED : AOS_C_GREEN, 0);
    }
    char b[400], r1[32], r2[32];
    switch (st) {
    case USA_BULK_IDLE:
        lv_label_set_text(usa_ui.bulk_res, on ? _("Empezando...") : _("Elegí cómo y tocá Medir."));
        return;
    case USA_BULK_CLAIM_FAILED: lv_label_set_text(usa_ui.bulk_res, _("No se pudo reclamar la interfaz.")); return;
    case USA_BULK_NOMEM: lv_label_set_text(usa_ui.bulk_res, _("No hay memoria")); return;
    case USA_BULK_NOHANDLE: lv_label_set_text(usa_ui.bulk_res, _("El dispositivo no está abierto.")); return;
    default: break;
    }
    rate(tx, ms, r1, sizeof r1);
    rate(rx, ms, r2, sizeof r2);
    int o = snprintf(b, sizeof b, "%s%s\n", st == USA_BULK_RUNNING ? _("Midiendo") : st == USA_BULK_GONE ? _("Se desenchufó")
                                           : st == USA_BULK_STOPPED ? _("Parada") : _("Terminada"),
                     st == USA_BULK_RUNNING ? "..." : "");
    o += snprintf(b + o, sizeof b - (size_t)o, _("%u.%01u s"), (unsigned)(ms / 1000), (unsigned)(ms % 1000 / 100));
    if (mode != USA_BULK_READ)
        o += snprintf(b + o, sizeof b - (size_t)o, _("\nEscritura: %s (%u KB)"), r1, (unsigned)(tx / 1024));
    if (mode != USA_BULK_WRITE)
        o += snprintf(b + o, sizeof b - (size_t)o, _("\nLectura: %s (%u KB)"), r2, (unsigned)(rx / 1024));
    if (mode == USA_BULK_LOOP)
        o += snprintf(b + o, sizeof b - (size_t)o, bad ? _("\n%u bloques volvieron distintos") : _("\nTodo volvió igual"), (unsigned)bad);
    if (err || tmo) snprintf(b + o, sizeof b - (size_t)o, _("\n%u errores, %u sin respuesta"), (unsigned)err, (unsigned)tmo);
    else if (mode == USA_BULK_READ && !rx && st != USA_BULK_RUNNING)
        snprintf(b + o, sizeof b - (size_t)o, "%s", _("\nNo mandó nada: un loopback sólo devuelve lo que se le escribe."));
    lv_label_set_text(usa_ui.bulk_res, b);
    lv_obj_set_style_text_color(usa_ui.bulk_res, bad || err ? AOS_C_ORANGE : AOS_C_TEXT, 0);
}
