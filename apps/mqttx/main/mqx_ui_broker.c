/*
 * P4OS - Central MQTT: Broker. The board's broker (on or off, where it
 * listens, its clients, the messages a second) and the bridge (where to, its
 * state, what went each way, its rules). Settings and rules open as sheets.
 */
#include "mqx.h"

#define CL_SHOWN 32

static struct {
    lv_obj_t *sw, *dot, *state, *stats, *chart, *br_sw, *br_dot, *br_state, *br_err, *br_stats, *clients;
    lv_chart_series_t *ser;
    char      ids[CL_SHOWN][MQX_CID];
    int       nids;
    lv_obj_t *cl_line[CL_SHOWN];
    uint32_t  t;
    int32_t   w;
} K;

/* the rule being edited */
static struct {
    int       i;                /* -1 a new one */
    int       dir, qos;
    lv_obj_t *pat, *lpre, *rpre, *dirs[3], *qoss[2];
} R;

static struct {
    lv_obj_t *port, *max, *user, *pass, *to[2];
    bool      system;
} S;

static void rules_open(void);

/* ---- broker settings ----------------------------------------------------------------------- */

static void bk_save_cb(lv_event_t *e)
{
    (void)e;
    mqx_cfg_t *c = &mqx.cfg;
    int p = atoi(lv_textarea_get_text(S.port)), m = atoi(lv_textarea_get_text(S.max));
    if (p > 0 && p < 65536) c->bk_port = p;
    c->bk_max = m < 1 ? 1 : m > 32 ? 32 : m;
    mqx_copy(c->bk_user, sizeof c->bk_user, lv_textarea_get_text(S.user));
    const char *pw = lv_textarea_get_text(S.pass);
    if (strcmp(pw, c->bk_pass)) {
        mqx_copy(c->bk_pass, sizeof c->bk_pass, pw);
        mqx_secret_set("mqx_bk_pass", pw);
    }
    mqx_cfg_commit();
    mqx_sheet_close();
    mqx_ui_build();
}

static void bk_settings_cb(lv_event_t *e)
{
    (void)e;
    lv_obj_t *col = mqx_sheet_open(_("Ajustes del broker"), NULL);
    int32_t w = mqx.W - 2 * AOS_UI_PAD;
    char num[16];
    snprintf(num, sizeof num, "%d", mqx.cfg.bk_port);
    S.port = mqx_field_ta(mqx_field(col, _("Puerto"), num, "1883", w, true, true, false));
    snprintf(num, sizeof num, "%d", mqx.cfg.bk_max);
    S.max = mqx_field_ta(mqx_field(col, _("Clientes a la vez"), num, "8", w, true, true, false));
    mqx_wrap(col, _("Cada aparato conectado usa una de las 10 conexiones TCP que la placa comparte entre todas las "
                    "apps; el broker usa otra para escuchar."), aos_font_caption, AOS_C_DIM, w);
    S.user = mqx_field_ta(mqx_field(col, _("Usuario"), mqx.cfg.bk_user, _("(cualquiera puede conectarse)"), w, true,
                                    false, false));
    S.pass = mqx_field_ta(mqx_field(col, _("Contraseña"), mqx.cfg.bk_pass, _("(ninguna)"), w, true, false, true));
    mqx_pill(col, AOS_SYM_CHECK, _("Guardar"), lv_color_hex(0x6D28D9), bk_save_cb, NULL);
}

/* ---- the bridge's other broker -------------------------------------------------------------- */

static void to_build(void);

static void to_cb(lv_event_t *e)
{
    bool sys = lv_event_get_user_data(e) != NULL;
    if (sys == S.system) return;
    if (!S.system) mqx_server_form_read(&mqx.cfg.br);
    S.system = sys;
    to_build();
}

static void to_save_cb(lv_event_t *e)
{
    (void)e;
    if (!S.system) mqx_server_form_read(&mqx.cfg.br);
    mqx.cfg.br_system = S.system;
    mqx_cfg_commit();
    mqx_sheet_close();
    mqx_ui_build();
}

static void to_build(void)
{
    lv_obj_t *col = mqx_sheet_open(_("Puente: el otro broker"), NULL);
    int32_t w = mqx.W - 2 * AOS_UI_PAD;
    lv_obj_t *r = mqx_box(col, w, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(r, 10, 0);
    lv_obj_set_style_pad_column(r, 10, 0);
    S.to[0] = mqx_chip(r, _("El MQTT del sistema"), S.system, to_cb, (void *)1);
    S.to[1] = mqx_chip(r, _("Otro broker"), !S.system, to_cb, NULL);
    if (S.system) {
        mqx_server_t s;
        char line[200];
        if (mqx_br_server(&mqx.cfg, &s))
            snprintf(line, sizeof line, _("%s, puerto %d, con el usuario de la app MQTT. Suele ser el de Home Assistant."),
                     s.host, s.port);
        else mqx_copy(line, sizeof line, _("La placa no tiene un broker MQTT configurado: se pone en la app MQTT."));
        mqx_wrap(col, line, aos_font_body, AOS_C_TEXT, w);
    } else {
        mqx_server_form(col, &mqx.cfg.br, "mqx_br_pass", w);
    }
    mqx_pill(col, AOS_SYM_CHECK, _("Guardar"), lv_color_hex(0x6D28D9), to_save_cb, NULL);
}

static void br_to_cb(lv_event_t *e)
{
    (void)e;
    S.system = mqx.cfg.br_system;
    to_build();
}

/* ---- the rules ------------------------------------------------------------------------------ */

static const char *dir_text(int d)
{
    return d == MQX_DIR_OUT ? _("Sale") : d == MQX_DIR_IN ? _("Entra") : _("Los dos");
}

static void rule_paint(void)
{
    for (int i = 0; i < 3; i++) mqx_chip_paint(R.dirs[i], R.dir == i);
    for (int i = 0; i < 2; i++) mqx_chip_paint(R.qoss[i], R.qos == i);
}

static void rule_dir_cb(lv_event_t *e)
{
    R.dir = (int)(intptr_t)lv_event_get_user_data(e);
    rule_paint();
}

static void rule_qos_cb(lv_event_t *e)
{
    R.qos = (int)(intptr_t)lv_event_get_user_data(e);
    rule_paint();
}

static void reopen_rules(void *p)
{
    (void)p;
    rules_open();
}

static void rule_closed(void)
{
    lv_async_call(reopen_rules, NULL);
}

static void rule_save_cb(lv_event_t *e)
{
    (void)e;
    mqx_rule_t r;
    memset(&r, 0, sizeof r);
    mqx_copy(r.pat, sizeof r.pat, lv_textarea_get_text(R.pat));
    mqx_copy(r.lpre, sizeof r.lpre, lv_textarea_get_text(R.lpre));
    mqx_copy(r.rpre, sizeof r.rpre, lv_textarea_get_text(R.rpre));
    r.dir = (uint8_t)R.dir;
    r.qos = (uint8_t)R.qos;
    if (strchr(r.lpre, '+') || strchr(r.lpre, '#') || strchr(r.rpre, '+') || strchr(r.rpre, '#') ||
        (r.pat[0] && !mqx_filter_ok(r.pat)) || (!r.pat[0] && !r.lpre[0] && !r.rpre[0])) {
        aos_ui_toast(_("Esa regla no sirve: el patrón es un filtro MQTT y los prefijos no llevan comodines"), 2500);
        return;
    }
    mqx_cfg_t *c = &mqx.cfg;
    if (R.i < 0) {
        if (c->nrules >= MQX_RULES) return;
        c->rules[c->nrules++] = r;
    } else {
        c->rules[R.i] = r;
    }
    mqx_cfg_commit();
    mqx_sheet_close();
}

static void rule_del_cb(lv_event_t *e)
{
    (void)e;
    mqx_cfg_t *c = &mqx.cfg;
    if (R.i >= 0 && R.i < c->nrules) {
        memmove(&c->rules[R.i], &c->rules[R.i + 1], sizeof(mqx_rule_t) * (size_t)(c->nrules - R.i - 1));
        c->nrules--;
        mqx_cfg_commit();
    }
    mqx_sheet_close();
}

static void rule_edit(int i)
{
    mqx_rule_t blank = { .dir = MQX_DIR_BOTH };
    const mqx_rule_t *r = i >= 0 ? &mqx.cfg.rules[i] : &blank;
    memset(&R, 0, sizeof R);
    R.i = i;
    R.dir = r->dir;
    R.qos = r->qos;
    lv_obj_t *col = mqx_sheet_open(i >= 0 ? _("Regla") : _("Regla nueva"), rule_closed);
    int32_t w = mqx.W - 2 * AOS_UI_PAD;
    R.pat = mqx_field_ta(mqx_field(col, _("Tópicos (un filtro MQTT)"), r->pat, "zigbee2mqtt/#", w, true, false, false));
    mqx_text(col, _("Dirección"), aos_font_caption, AOS_C_DIM, w);
    lv_obj_t *dr = mqx_row(col, w, 72);
    R.dirs[MQX_DIR_OUT] = mqx_chip(dr, _("Sale"), false, rule_dir_cb, (void *)MQX_DIR_OUT);
    R.dirs[MQX_DIR_IN] = mqx_chip(dr, _("Entra"), false, rule_dir_cb, (void *)MQX_DIR_IN);
    R.dirs[MQX_DIR_BOTH] = mqx_chip(dr, _("Los dos"), false, rule_dir_cb, (void *)MQX_DIR_BOTH);
    mqx_text(col, "QoS", aos_font_caption, AOS_C_DIM, w);
    lv_obj_t *qr = mqx_row(col, w, 72);
    R.qoss[0] = mqx_chip(qr, "0", false, rule_qos_cb, (void *)0);
    R.qoss[1] = mqx_chip(qr, "1", false, rule_qos_cb, (void *)1);
    lv_obj_set_width(R.qoss[0], 96);
    lv_obj_set_width(R.qoss[1], 96);
    R.lpre = mqx_field_ta(mqx_field(col, _("Prefijo acá"), r->lpre, _("(ninguno)"), w, true, false, false));
    R.rpre = mqx_field_ta(mqx_field(col, _("Prefijo en el otro broker"), r->rpre, _("(ninguno)"), w, true, false, false));
    mqx_wrap(col, _("Sale: lo que se publica acá en prefijo-acá + tópico va al otro broker como "
                    "prefijo-allá + tópico. Entra: al revés. Como el puente de mosquitto."),
             aos_font_caption, AOS_C_DIM, w);
    lv_obj_t *br = mqx_box(col, w, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(br, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(br, 12, 0);
    lv_obj_set_style_pad_row(br, 12, 0);
    mqx_pill(br, AOS_SYM_CHECK, _("Guardar"), lv_color_hex(0x6D28D9), rule_save_cb, NULL);
    if (i >= 0) mqx_pill(br, AOS_SYM_DELETE, _("Borrar"), lv_color_hex(0x8E1C17), rule_del_cb, NULL);
    rule_paint();
}

static void rule_cb(lv_event_t *e)
{
    rule_edit((int)(intptr_t)lv_event_get_user_data(e));
}

static void rule_new_cb(lv_event_t *e)
{
    (void)e;
    if (mqx.cfg.nrules >= MQX_RULES) {
        aos_ui_toast(_("Ya hay demasiadas reglas"), 1500);
        return;
    }
    rule_edit(-1);
}

static void rules_open(void)
{
    lv_obj_t *col = mqx_sheet_open(_("Reglas del puente"), NULL);
    int32_t w = mqx.W - 2 * AOS_UI_PAD;
    if (!mqx.cfg.nrules)
        mqx_wrap(col, _("Sin reglas el puente no pasa nada."), aos_font_body, AOS_C_DIM, w);
    for (int i = 0; i < mqx.cfg.nrules; i++) {
        const mqx_rule_t *r = &mqx.cfg.rules[i];
        lv_obj_t *row = mqx_box(col, w, 104);
        lv_obj_set_style_radius(row, 18, 0);
        lv_obj_set_style_bg_color(row, AOS_C_CARD, 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(row, AOS_C_CARD2, LV_STATE_PRESSED);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(row, rule_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        char a[MQX_TOPIC + 8], b[300];
        snprintf(a, sizeof a, "%s", r->pat[0] ? r->pat : "\"\"");
        lv_obj_t *l = mqx_text(row, a, &aos_mono_22, AOS_C_TEXT, w - 40);
        lv_obj_set_pos(l, 20, 14);
        snprintf(b, sizeof b, "%s · QoS %d%s%s%s%s", dir_text(r->dir), r->qos, r->lpre[0] ? _(" · acá ") : "",
                 r->lpre, r->rpre[0] ? _(" · allá ") : "", r->rpre);
        l = mqx_text(row, b, aos_font_caption, AOS_C_DIM, w - 40);
        lv_obj_set_pos(l, 20, 60);
    }
    mqx_pill(col, AOS_SYM_PLUS, _("Agregar una regla"), AOS_C_CARD2, rule_new_cb, NULL);
}

static void rules_cb(lv_event_t *e)
{
    (void)e;
    rules_open();
}

/* ---- the tab -------------------------------------------------------------------------------- */

static void bk_sw_cb(lv_event_t *e)
{
    mqx.cfg.bk_on = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    mqx_cfg_commit();
    mqx_broker_tick();
}

static void br_sw_cb(lv_event_t *e)
{
    mqx.cfg.br_on = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    mqx_cfg_commit();
    mqx_broker_tick();
}

static lv_obj_t *card_head(lv_obj_t *card, const char *title, bool on, lv_event_cb_t cb)
{
    lv_obj_t *r = mqx_row(card, K.w - 44, 60);
    mqx_text(r, title, aos_font_title, AOS_C_TEXT, K.w - 44 - 120);
    return mqx_switch(r, on, cb, NULL);
}

static void clients_fill(void)
{
    mqx_bk_client_t *v = mqx_alloc(sizeof(mqx_bk_client_t) * CL_SHOWN);
    if (!v) return;
    int n = mqx_broker_clients(v, CL_SHOWN);
    bool same = n == K.nids;
    for (int i = 0; same && i < n; i++)
        if (strcmp(K.ids[i], v[i].id)) same = false;
    uint32_t now = mqx_now();
    int32_t w = K.w;
    if (!same) {
        lv_obj_clean(K.clients);
        K.nids = n;
        if (!n) mqx_wrap(K.clients, mqx_broker_running() ? _("Nadie conectado todavía.") : _("El broker está apagado."),
                         aos_font_caption, AOS_C_DIM, w);
    }
    for (int i = 0; i < n; i++) {
        char line[200], up[40];
        mqx_fmt_dur(up, sizeof up, (now - v[i].since_ms) / 1000);
        snprintf(line, sizeof line, _("%s · hace %s · %u recibidos · %u enviados"), v[i].peer, up,
                 (unsigned)v[i].rx, (unsigned)v[i].tx);
        if (same) {
            mqx_set_text(K.cl_line[i], line);
            continue;
        }
        mqx_copy(K.ids[i], sizeof K.ids[i], v[i].id);
        lv_obj_t *c = mqx_card(K.clients, w);
        lv_obj_set_style_pad_row(c, 6, 0);
        char id[MQX_CID * 2 + 40];
        char safe[MQX_CID * 2];
        aos_text_safe(safe, sizeof safe, v[i].id);
        snprintf(id, sizeof id, "%s%s%s", safe, v[i].user[0] ? " · " : "", v[i].user);
        mqx_text(c, id, aos_font_body, AOS_C_TEXT, w - 44);
        K.cl_line[i] = mqx_wrap(c, line, aos_font_caption, AOS_C_DIM, w - 44);
        if (v[i].subs[0]) mqx_wrap(c, v[i].subs, &aos_mono_18, lv_color_hex(0xA78BFA), w - 44);
        if (v[i].will || v[i].persistent) {
            snprintf(line, sizeof line, "%s%s%s", v[i].will ? _("con testamento (last will)") : "",
                     v[i].will && v[i].persistent ? " · " : "", v[i].persistent ? _("sesión persistente") : "");
            mqx_text(c, line, aos_font_caption, AOS_C_DIM, w - 44);
        }
    }
    mqx_free(v);
}

void mqx_broker_tick(void)
{
    if (!K.state) return;
    uint32_t now = mqx_now();
    if (now - K.t < 900) return;
    K.t = now;
    if (mqx_finger_down()) return;
    mqx_bk_info_t bi;
    mqx_broker_info(&bi);
    char line[300], a[24], b[24];
    const char *ip = aos_hal_net_ip();
    if (!bi.on) {
        lv_obj_set_style_bg_color(K.dot, AOS_C_DIM, 0);
        mqx_copy(line, sizeof line, _("Apagado"));
    } else if (!bi.listening) {
        lv_obj_set_style_bg_color(K.dot, AOS_C_RED, 0);
        snprintf(line, sizeof line, bi.ecode == 2 ? _("No hay sockets libres para escuchar en el puerto %d")
                                                  : _("El puerto %d está ocupado"), bi.port);
    } else {
        lv_obj_set_style_bg_color(K.dot, AOS_C_GREEN, 0);
        snprintf(line, sizeof line, _("Escuchando en %s:%d"), ip && ip[0] ? ip : "0.0.0.0", bi.port);
    }
    mqx_set_text(K.state, line);
    mqx_fmt_rate(a, sizeof a, bi.rx_s);
    mqx_fmt_rate(b, sizeof b, bi.tx_s);
    snprintf(line, sizeof line, _("%d de %d clientes · %d retenidos · %s msg/s entran · %s salen"), bi.nclients,
             bi.max ? bi.max : mqx.cfg.bk_max, bi.retained, a, b);
    if (bi.refused) {
        size_t o = strlen(line);
        snprintf(line + o, sizeof line - o, _(" · %u rechazados"), (unsigned)bi.refused);
    }
    mqx_set_text(K.stats, line);
    if (K.chart) {
        float hi = 1;
        for (int i = 0; i < MQX_RATE_N; i++)
            if (bi.rate[i] > hi) hi = bi.rate[i];
        lv_chart_set_axis_range(K.chart, LV_CHART_AXIS_PRIMARY_Y, 0, (int32_t)(hi * 10.0f * 1.15f) + 1);
        for (int i = 0; i < MQX_RATE_N; i++)
            lv_chart_set_series_value_by_id(K.chart, K.ser, (uint32_t)i, (int32_t)(bi.rate[i] * 10.0f));
        lv_chart_refresh(K.chart);
    }
    /* the bridge */
    if (!mqx.cfg.br_on || !bi.on) {
        lv_obj_set_style_bg_color(K.br_dot, AOS_C_DIM, 0);
        mqx_set_text(K.br_state, !mqx.cfg.br_on ? _("Apagado") : _("Espera al broker"));
        mqx_set_text(K.br_err, "");
    } else {
        lv_obj_set_style_bg_color(K.br_dot, mqx_state_color(bi.br.state), 0);
        snprintf(line, sizeof line, "%s · %s", mqx_link_state_text(bi.br.state), bi.br_host);
        mqx_set_text(K.br_state, line);
        mqx_link_err_text(&bi.br, line, sizeof line);
        mqx_set_text(K.br_err, line);
    }
    snprintf(line, sizeof line, _("%u salieron · %u entraron · %u ecos descartados"),
             (unsigned)bi.br_out, (unsigned)bi.br_in, (unsigned)bi.br_echo);
    mqx_set_text(K.br_stats, line);
    clients_fill();
}

void mqx_broker_build(lv_obj_t *page)
{
    memset(&K, 0, sizeof K);
    int32_t W = lv_obj_get_width(page), H = lv_obj_get_height(page);
    lv_obj_t *col = mqx_col(page, W, H);
    lv_obj_set_style_pad_top(col, 16, 0);
    bool two = mqx.land;
    int32_t w = W - 2 * AOS_UI_PAD;
    int32_t cw = two ? w / 2 - 10 : w;
    K.w = cw;

    lv_obj_t *top = mqx_box(col, w, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(top, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(top, 16, 0);
    lv_obj_set_style_pad_column(top, 20, 0);

    /* the broker */
    lv_obj_t *c = mqx_card(top, cw);
    K.sw = card_head(c, _("Broker en la placa"), mqx.cfg.bk_on, bk_sw_cb);
    lv_obj_t *r = mqx_row(c, cw - 44, 40);
    K.dot = mqx_dot(r, 16, AOS_C_DIM);
    K.state = mqx_text(r, "", aos_font_body, AOS_C_TEXT, cw - 44 - 36);
    K.stats = mqx_wrap(c, "", aos_font_caption, AOS_C_DIM, cw - 44);
    K.chart = lv_chart_create(c);
    lv_obj_set_size(K.chart, cw - 44, 110);
    lv_obj_set_style_bg_opa(K.chart, 0, 0);
    lv_obj_set_style_border_width(K.chart, 0, 0);
    lv_obj_set_style_pad_all(K.chart, 4, 0);
    lv_obj_set_style_line_color(K.chart, AOS_C_CARD2, LV_PART_MAIN);
    lv_obj_set_style_line_width(K.chart, 3, LV_PART_ITEMS);
    lv_obj_set_style_size(K.chart, 0, 0, LV_PART_INDICATOR);
    lv_chart_set_type(K.chart, LV_CHART_TYPE_LINE);
    lv_chart_set_div_line_count(K.chart, 2, 0);
    lv_chart_set_point_count(K.chart, MQX_RATE_N);
    K.ser = lv_chart_add_series(K.chart, lv_color_hex(0xA78BFA), LV_CHART_AXIS_PRIMARY_Y);
    aos_make_decorative(K.chart);
    mqx_pill(c, AOS_SYM_COG, _("Ajustes"), AOS_C_CARD2, bk_settings_cb, NULL);

    /* the bridge */
    c = mqx_card(top, cw);
    K.br_sw = card_head(c, _("Puente"), mqx.cfg.br_on, br_sw_cb);
    r = mqx_row(c, cw - 44, 40);
    K.br_dot = mqx_dot(r, 16, AOS_C_DIM);
    K.br_state = mqx_text(r, "", aos_font_body, AOS_C_TEXT, cw - 44 - 36);
    K.br_err = mqx_wrap(c, "", aos_font_caption, AOS_C_RED, cw - 44);
    K.br_stats = mqx_wrap(c, "", aos_font_caption, AOS_C_DIM, cw - 44);
    lv_obj_t *bb = mqx_box(c, cw - 44, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(bb, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(bb, 12, 0);
    lv_obj_set_style_pad_column(bb, 12, 0);
    char rl[48];
    snprintf(rl, sizeof rl, "%s (%d)", _("Reglas"), mqx.cfg.nrules);
    mqx_pill(bb, AOS_SYM_SWAP_HORIZONTAL, rl, AOS_C_CARD2, rules_cb, NULL);
    mqx_pill(bb, AOS_SYM_LAN_CONNECT, _("Destino"), AOS_C_CARD2, br_to_cb, NULL);

    /* the clients */
    mqx_text(col, _("Clientes conectados"), aos_font_small, AOS_C_DIM, w);
    K.clients = mqx_box(col, w, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(K.clients, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(K.clients, 14, 0);
    lv_obj_set_style_pad_column(K.clients, 20, 0);
    K.nids = -1;
    mqx_broker_tick();
}
