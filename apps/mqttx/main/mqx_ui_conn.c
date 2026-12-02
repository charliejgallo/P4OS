/*
 * P4OS - Central MQTT: Conexión. Where the explorer's topics come from: the
 * board's own broker, the broker the board's MQTT settings name (usually
 * Home Assistant's), or any other one with its own address, TLS, MQTT 3.1.1
 * or 5, user, password and client id; and what it subscribes to.
 *
 * The server form here is also the bridge's (mqx_ui_broker.c).
 */
#include "mqx.h"

static struct {
    lv_obj_t *host, *port, *user, *pass, *cid, *ka, *ca, *tls, *ver[2];
    int       v;
    char      pass_key[16];
} F;

static struct {
    lv_obj_t *src[3], *sub, *dot, *state, *err, *stats;
    int       src_sel;
    mqx_server_t ex;
} C;

/* ---- the server form ----------------------------------------------------------------------- */

static void ver_cb(lv_event_t *e)
{
    F.v = (int)(intptr_t)lv_event_get_user_data(e);
    mqx_chip_paint(F.ver[0], F.v == 4);
    mqx_chip_paint(F.ver[1], F.v == 5);
}

static void tls_cb(lv_event_t *e)
{
    /* the usual ports follow the switch while they are the usual ones */
    bool on = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    const char *p = lv_textarea_get_text(F.port);
    if (on && !strcmp(p, "1883")) lv_textarea_set_text(F.port, "8883");
    if (!on && !strcmp(p, "8883")) lv_textarea_set_text(F.port, "1883");
}

void mqx_server_form(lv_obj_t *col, mqx_server_t *s, const char *pass_key, int32_t w)
{
    memset(&F, 0, sizeof F);
    mqx_copy(F.pass_key, sizeof F.pass_key, pass_key);
    F.v = s->ver == 5 ? 5 : 4;
    char num[16];
    bool two = mqx.land;
    int32_t hw = two ? w / 2 - 10 : w;
    lv_obj_t *grid = mqx_box(col, w, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(grid, 14, 0);
    lv_obj_set_style_pad_column(grid, 20, 0);
    F.host = mqx_field_ta(mqx_field(grid, _("Servidor"), s->host, "broker.local", two ? hw : w * 64 / 100, true,
                                    false, false));
    snprintf(num, sizeof num, "%d", s->port);
    F.port = mqx_field_ta(mqx_field(grid, _("Puerto"), num, "1883", two ? hw / 2 : w * 36 / 100 - 20, true, true,
                                    false));
    lv_obj_t *tr = mqx_row(grid, two ? hw / 2 - 20 : w, 100);
    lv_obj_set_style_pad_top(tr, 24, 0);
    mqx_text(tr, "TLS", aos_font_body, AOS_C_TEXT, 70);
    F.tls = mqx_switch(tr, s->tls, tls_cb, NULL);
    F.user = mqx_field_ta(mqx_field(grid, _("Usuario"), s->user, _("(ninguno)"), hw, true, false, false));
    F.pass = mqx_field_ta(mqx_field(grid, _("Contraseña"), s->pass, _("(ninguna)"), hw, true, false, true));
    F.cid = mqx_field_ta(mqx_field(grid, _("ID de cliente"), s->cid, _("(uno propio)"), hw, true, false, false));
    snprintf(num, sizeof num, "%d", s->keepalive);
    F.ka = mqx_field_ta(mqx_field(grid, _("Keepalive (s)"), num, "30", two ? hw / 2 - 10 : w, true, true, false));
    F.ca = mqx_field_ta(mqx_field(grid, _("Certificado propio (PEM en la tarjeta)"), s->ca, "/sdcard/ca.pem", w,
                                  true, false, false));
    mqx_text(col, _("Versión de MQTT"), aos_font_caption, AOS_C_DIM, w);
    lv_obj_t *vr = mqx_row(col, w, 72);
    F.ver[0] = mqx_chip(vr, "3.1.1", F.v == 4, ver_cb, (void *)4);
    F.ver[1] = mqx_chip(vr, "5", F.v == 5, ver_cb, (void *)5);
    lv_obj_set_width(F.ver[1], 96);
}

void mqx_server_form_read(mqx_server_t *s)
{
    if (!F.host) return;
    mqx_copy(s->host, sizeof s->host, lv_textarea_get_text(F.host));
    int p = atoi(lv_textarea_get_text(F.port));
    s->port = p > 0 && p < 65536 ? p : (lv_obj_has_state(F.tls, LV_STATE_CHECKED) ? 8883 : 1883);
    s->tls = lv_obj_has_state(F.tls, LV_STATE_CHECKED);
    s->ver = F.v;
    mqx_copy(s->user, sizeof s->user, lv_textarea_get_text(F.user));
    const char *pw = lv_textarea_get_text(F.pass);
    if (strcmp(pw, s->pass)) {
        mqx_copy(s->pass, sizeof s->pass, pw);
        mqx_secret_set(F.pass_key, pw);
    }
    mqx_copy(s->cid, sizeof s->cid, lv_textarea_get_text(F.cid));
    int ka = atoi(lv_textarea_get_text(F.ka));
    s->keepalive = ka >= 0 && ka <= 3600 ? ka : 30;
    mqx_copy(s->ca, sizeof s->ca, lv_textarea_get_text(F.ca));
    /* leading and trailing spaces typed by accident */
    char *h = s->host;
    while (*h == ' ') memmove(h, h + 1, strlen(h));
    size_t n = strlen(h);
    while (n && h[n - 1] == ' ') h[--n] = 0;
}

/* ---- the tab ------------------------------------------------------------------------------- */

static void src_cb(lv_event_t *e)
{
    int s = (int)(intptr_t)lv_event_get_user_data(e);
    if (s == mqx.cfg.src) return;
    /* what was typed in the form is kept for when it comes back */
    if (mqx.cfg.src == MQX_SRC_CUSTOM) mqx_server_form_read(&mqx.cfg.ex);
    if (C.sub) mqx_copy(mqx.cfg.ex_sub, sizeof mqx.cfg.ex_sub, lv_textarea_get_text(C.sub));
    mqx.cfg.src = s;
    mqx_cfg_commit();
    mqx_ui_build();
}

static void save_cb(lv_event_t *e)
{
    (void)e;
    mqx_kb_hide();
    if (mqx.cfg.src == MQX_SRC_CUSTOM) mqx_server_form_read(&mqx.cfg.ex);
    const char *sub = lv_textarea_get_text(C.sub);
    char f[MQX_SUBS][MQX_TOPIC];
    if (sub[0] && !mqx_split_filters(sub, f, MQX_SUBS)) {
        aos_ui_toast(_("Ese filtro no sirve: los comodines van solos entre barras"), 2500);
        return;
    }
    mqx_copy(mqx.cfg.ex_sub, sizeof mqx.cfg.ex_sub, sub[0] ? sub : "#");
    /* the connection is made again even if nothing changed: "try again" */
    mqx_cfg_commit();
    mqx_feed_restart();
    aos_ui_toast(_("Conectando…"), 1200);
}

static void clear_cb(lv_event_t *e)
{
    (void)e;
    mqx_feed_restart();
    mqx_tree_reset();
    aos_ui_toast(_("Tabla vaciada"), 1200);
}

void mqx_conn_tick(void)
{
    if (!C.state) return;
    int st;
    char err[160], where[120], line[200];
    mqx_feed_info(&st, err, sizeof err, where, sizeof where);
    lv_obj_set_style_bg_color(C.dot, mqx_state_color(st), 0);
    snprintf(line, sizeof line, "%s · %s", mqx_link_state_text(st), where);
    mqx_set_text(C.state, line);
    mqx_set_text(C.err, err);
    if (mqx.cfg.src != MQX_SRC_BOARD) {
        mqx_link_info_t li;
        mqx_link_info(mqx.ex, &li);
        char up[48] = "", ping[32] = "";
        if (li.state == MQX_L_UP) mqx_fmt_dur(up, sizeof up, (mqx_now() - li.since_ms) / 1000);
        if (li.ping_ms >= 0) snprintf(ping, sizeof ping, " · ping %d ms", (int)li.ping_ms);
        snprintf(line, sizeof line, _("%u recibidos · %u enviados"), (unsigned)li.rx, (unsigned)li.tx);
        size_t o = strlen(line);
        if (li.connects > 1) snprintf(line + o, sizeof line - o, _(" · %u conexiones"), (unsigned)li.connects);
        o = strlen(line);
        if (up[0]) snprintf(line + o, sizeof line - o, " · %s%s", up, ping);
        if (li.subs_refused) {
            size_t o = strlen(line);
            snprintf(line + o, sizeof line - o, _(" · %u filtros rechazados"), (unsigned)li.subs_refused);
        }
    } else {
        mqx_store_lock();
        snprintf(line, sizeof line, _("%u mensajes vistos"), (unsigned)mqx_store_msgs());
        mqx_store_unlock();
    }
    mqx_set_text(C.stats, line);
}

void mqx_conn_build(lv_obj_t *page)
{
    memset(&C, 0, sizeof C);
    memset(&F, 0, sizeof F);
    int32_t W = lv_obj_get_width(page), H = lv_obj_get_height(page);
    lv_obj_t *col = mqx_col(page, W, H);
    lv_obj_set_style_pad_top(col, 16, 0);
    int32_t w = W - 2 * AOS_UI_PAD;

    /* the state */
    lv_obj_t *card = mqx_card(col, w);
    lv_obj_t *r = mqx_row(card, w - 44, 40);
    C.dot = mqx_dot(r, 18, AOS_C_DIM);
    C.state = mqx_text(r, "", aos_font_body, AOS_C_TEXT, w - 44 - 40);
    C.err = mqx_wrap(card, "", aos_font_caption, AOS_C_RED, w - 44);
    C.stats = mqx_wrap(card, "", aos_font_caption, AOS_C_DIM, w - 44);

    mqx_text(col, _("Ver los tópicos de"), aos_font_caption, AOS_C_DIM, w);
    lv_obj_t *sr = mqx_box(col, w, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(sr, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(sr, 10, 0);
    lv_obj_set_style_pad_column(sr, 10, 0);
    C.src[0] = mqx_chip(sr, _("El broker de la placa"), mqx.cfg.src == MQX_SRC_BOARD, src_cb, (void *)0);
    C.src[1] = mqx_chip(sr, _("El MQTT del sistema"), mqx.cfg.src == MQX_SRC_SYSTEM, src_cb, (void *)1);
    C.src[2] = mqx_chip(sr, _("Otro broker"), mqx.cfg.src == MQX_SRC_CUSTOM, src_cb, (void *)2);

    if (mqx.cfg.src == MQX_SRC_BOARD) {
        mqx_wrap(col, _("Los aparatos que se conectan a la placa y lo que trae el puente. El broker se prende en la "
                        "pestaña Broker."), aos_font_caption, AOS_C_DIM, w);
    } else if (mqx.cfg.src == MQX_SRC_SYSTEM) {
        mqx_server_t s;
        char line[200];
        if (mqx_ex_server(&mqx.cfg, &s)) snprintf(line, sizeof line, _("%s, puerto %d, con su usuario. Se cambia en la app MQTT."), s.host, s.port);
        else mqx_copy(line, sizeof line, _("La placa no tiene un broker MQTT configurado: se pone en la app MQTT."));
        mqx_wrap(col, line, aos_font_caption, AOS_C_DIM, w);
        mqx_wrap(col, _("Una conexión aparte, con su propio ID: la del sistema sigue como está."), aos_font_caption,
                 AOS_C_DIM, w);
    } else {
        mqx_server_form(col, &mqx.cfg.ex, "mqx_ex_pass", w);
    }

    C.sub = mqx_field_ta(mqx_field(col, _("Suscribirse a (filtros separados por comas)"), mqx.cfg.ex_sub, "#", w,
                                   true, false, false));
    lv_obj_t *br = mqx_box(col, w, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(br, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(br, 12, 0);
    lv_obj_set_style_pad_column(br, 12, 0);
    mqx_pill(br, AOS_SYM_CHECK, _("Guardar y conectar"), lv_color_hex(0x6D28D9), save_cb, NULL);
    mqx_pill(br, AOS_SYM_DELETE, _("Vaciar la tabla"), AOS_C_CARD2, clear_cb, NULL);
    mqx_kb_attach(page, col);
    mqx_conn_tick();
}
