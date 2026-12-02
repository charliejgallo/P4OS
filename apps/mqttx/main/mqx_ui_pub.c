/*
 * P4OS - Central MQTT: Publicar. The topic, the message, QoS and retain, to
 * the broker the explorer is on; and the saved publications, to send again
 * with one tap (they are in mqttx.txt, so the portal sees them too).
 */
#include "mqx.h"

static struct {
    lv_obj_t *topic, *pay, *qos[3], *retain, *where, *dot;
    uint32_t  t;
} P;

void mqx_pub_tick(void)
{
    if (!P.dot || mqx_now() - P.t < 1000) return;
    P.t = mqx_now();
    int st;
    char where[120], line[200];
    mqx_feed_info(&st, NULL, 0, where, sizeof where);
    lv_obj_set_style_bg_color(P.dot, mqx_state_color(st), 0);
    snprintf(line, sizeof line, _("Publica en: %s"), where);
    mqx_set_text(P.where, line);
}

void mqx_pub_fill(const char *topic, const char *pay, int qos, bool retain)
{
    mqx_copy(mqx.pub_topic, sizeof mqx.pub_topic, topic);
    mqx_copy(mqx.pub_pay, sizeof mqx.pub_pay, pay);
    mqx.pub_qos = (uint8_t)(qos < 0 ? 0 : qos > 2 ? 2 : qos);
    mqx.pub_retain = retain;
}

static void read_form(void)
{
    if (!P.topic) return;
    mqx_copy(mqx.pub_topic, sizeof mqx.pub_topic, lv_textarea_get_text(P.topic));
    mqx_copy(mqx.pub_pay, sizeof mqx.pub_pay, lv_textarea_get_text(P.pay));
    mqx.pub_retain = lv_obj_has_state(P.retain, LV_STATE_CHECKED);
}

static bool publish(const char *topic, const char *pay, int qos, bool retain)
{
    if (!mqx_topic_ok(topic)) {
        aos_ui_toast(_("El tópico no puede estar vacío ni llevar + o #"), 2000);
        return false;
    }
    if (!mqx_feed_publish(topic, pay, (uint32_t)strlen(pay), qos, retain)) {
        aos_ui_toast(_("No se pudo publicar: no hay conexión"), 2000);
        return false;
    }
    aos_ui_toast(_("Publicado"), 1000);
    return true;
}

static void pub_cb(lv_event_t *e)
{
    (void)e;
    read_form();
    mqx_kb_hide();
    publish(mqx.pub_topic, mqx.pub_pay, mqx.pub_qos, mqx.pub_retain);
}

static void save_cb(lv_event_t *e)
{
    (void)e;
    read_form();
    if (!mqx_topic_ok(mqx.pub_topic)) {
        aos_ui_toast(_("El tópico no puede estar vacío ni llevar + o #"), 2000);
        return;
    }
    mqx_cfg_t *c = &mqx.cfg;
    if (c->nsaved >= MQX_SAVED) {
        aos_ui_toast(_("Ya hay demasiadas guardadas"), 2000);
        return;
    }
    mqx_saved_t *s = &c->saved[c->nsaved++];
    memset(s, 0, sizeof *s);
    mqx_copy(s->topic, sizeof s->topic, mqx.pub_topic);
    mqx_copy(s->pay, sizeof s->pay, mqx.pub_pay);
    s->qos = mqx.pub_qos;
    s->retain = mqx.pub_retain;
    mqx_cfg_commit();
    mqx_ui_build();
}

static void qos_cb(lv_event_t *e)
{
    mqx.pub_qos = (uint8_t)(intptr_t)lv_event_get_user_data(e);
    for (int i = 0; i < 3; i++) mqx_chip_paint(P.qos[i], i == mqx.pub_qos);
}

static void saved_use_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= mqx.cfg.nsaved) return;
    const mqx_saved_t *s = &mqx.cfg.saved[i];
    mqx_pub_fill(s->topic, s->pay, s->qos, s->retain);
    mqx_ui_build();
}

static void saved_send_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= mqx.cfg.nsaved) return;
    const mqx_saved_t *s = &mqx.cfg.saved[i];
    publish(s->topic, s->pay, s->qos, s->retain);
}

static void saved_del_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    mqx_cfg_t *c = &mqx.cfg;
    if (i < 0 || i >= c->nsaved) return;
    read_form();
    memmove(&c->saved[i], &c->saved[i + 1], sizeof(mqx_saved_t) * (size_t)(c->nsaved - i - 1));
    c->nsaved--;
    mqx_cfg_commit();
    mqx_ui_build();
}

static void retain_cb(lv_event_t *e)
{
    mqx.pub_retain = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
}

void mqx_pub_build(lv_obj_t *page)
{
    memset(&P, 0, sizeof P);
    int32_t W = lv_obj_get_width(page), H = lv_obj_get_height(page);
    lv_obj_t *col = mqx_col(page, W, H);
    lv_obj_set_style_pad_top(col, 16, 0);
    int32_t w = W - 2 * AOS_UI_PAD;
    int32_t fw = mqx.land ? w / 2 - 12 : w;

    int st;
    char where[120], line[200];
    mqx_feed_info(&st, NULL, 0, where, sizeof where);
    lv_obj_t *sr = mqx_row(col, w, 44);
    P.dot = mqx_dot(sr, 16, mqx_state_color(st));
    snprintf(line, sizeof line, _("Publica en: %s"), where);
    P.where = mqx_text(sr, line, aos_font_caption, AOS_C_DIM, w - 40);

    lv_obj_t *form = mqx_box(col, w, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(form, mqx.land ? LV_FLEX_FLOW_ROW_WRAP : LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(form, 14, 0);
    lv_obj_set_style_pad_column(form, 24, 0);

    lv_obj_t *left = mqx_box(form, fw, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(left, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(left, 14, 0);
    P.topic = mqx_field_ta(mqx_field(left, _("Tópico"), mqx.pub_topic, "home/light/set", fw, true, false, false));
    P.pay = mqx_field_ta(mqx_field(left, _("Mensaje"), mqx.pub_pay, "{\"state\":\"ON\"}", fw, false, false, false));

    lv_obj_t *right = mqx_box(form, fw, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(right, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(right, 14, 0);
    mqx_text(right, "QoS", aos_font_caption, AOS_C_DIM, fw);
    lv_obj_t *qr = mqx_row(right, fw, 72);
    for (int i = 0; i < 3; i++) {
        char q[4];
        snprintf(q, sizeof q, "%d", i);
        P.qos[i] = mqx_chip(qr, q, i == mqx.pub_qos, qos_cb, (void *)(intptr_t)i);
        lv_obj_set_width(P.qos[i], 96);
    }
    lv_obj_t *rr = mqx_row(right, fw, 72);
    mqx_text(rr, _("Retener (retain)"), aos_font_body, AOS_C_TEXT, fw - 130);
    P.retain = mqx_switch(rr, mqx.pub_retain, retain_cb, NULL);
    if (mqx.cfg.src == MQX_SRC_BOARD)
        mqx_wrap(right, _("El broker de la placa entrega QoS 2 como 1."), aos_font_caption, AOS_C_DIM, fw);
    lv_obj_t *br = mqx_box(right, fw, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(br, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(br, 12, 0);
    lv_obj_set_style_pad_column(br, 12, 0);
    mqx_pill(br, AOS_SYM_SEND, _("Publicar"), lv_color_hex(0x6D28D9), pub_cb, NULL);
    mqx_pill(br, AOS_SYM_STAR_OUTLINE, _("Guardar"), AOS_C_CARD2, save_cb, NULL);

    /* the saved ones */
    mqx_text(col, _("Guardadas"), aos_font_small, AOS_C_DIM, w);
    if (!mqx.cfg.nsaved)
        mqx_wrap(col, _("Las publicaciones guardadas quedan acá para mandarlas de nuevo con un toque."),
                 aos_font_caption, AOS_C_DIM, w);
    for (int i = 0; i < mqx.cfg.nsaved; i++) {
        const mqx_saved_t *s = &mqx.cfg.saved[i];
        lv_obj_t *r = mqx_box(col, w, 104);
        lv_obj_set_style_radius(r, 18, 0);
        lv_obj_set_style_bg_color(r, AOS_C_CARD, 0);
        lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(r, AOS_C_CARD2, LV_STATE_PRESSED);
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(r, saved_use_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        int32_t tw = w - 40 - 2 * 84;
        char t[MQX_TOPIC * 2], pv[200], meta[64];
        aos_text_safe(t, sizeof t, s->topic);
        lv_obj_t *l = mqx_text(r, t, aos_font_body, AOS_C_TEXT, tw);
        lv_obj_set_pos(l, 20, 12);
        mqx_preview(pv, sizeof pv, (const uint8_t *)s->pay, (uint32_t)strlen(s->pay), 60);
        snprintf(meta, sizeof meta, "QoS %d%s · ", s->qos, s->retain ? " · retain" : "");
        char sub[280];
        snprintf(sub, sizeof sub, "%s%s", meta, pv[0] ? pv : _("(vacío)"));
        l = mqx_text(r, sub, aos_font_caption, AOS_C_DIM, tw);
        lv_obj_set_pos(l, 20, 58);
        lv_obj_t *send = mqx_round(r, AOS_SYM_SEND, saved_send_cb, (void *)(intptr_t)i);
        lv_obj_align(send, LV_ALIGN_RIGHT_MID, -100, 0);
        lv_obj_set_style_bg_color(send, lv_color_hex(0x6D28D9), 0);
        lv_obj_t *del = mqx_round(r, AOS_SYM_DELETE, saved_del_cb, (void *)(intptr_t)i);
        lv_obj_align(del, LV_ALIGN_RIGHT_MID, -14, 0);
    }
    mqx_kb_attach(page, col);
}
