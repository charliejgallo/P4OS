/*
 * P4OS - Central MQTT (aos.mqttx): an MQTT explorer, and a broker of the
 * board's own bridged to another one.
 *
 * The explorer shows the topics of a broker as a live tree (how many
 * messages, when the last one came), a topic's detail (its value, JSON put
 * in lines, the last values, a chart when it is a number, retained, QoS),
 * publishes (and keeps the publications one wants to repeat), and filters
 * and searches. Its topics come from the board's broker, from the broker
 * the board's MQTT settings name, or from any other one, over its own
 * connection (3.1.1 or 5, with TLS and a client id of its own).
 *
 * The broker lets the devices at home connect to the board, and the bridge
 * takes what they say to the other broker (Home Assistant's, usually) and
 * brings back what they are told, like mosquitto's bridge.
 *
 * While the broker is on the app stays alive in the background: hide() sets
 * AOS_APP_FLAG_BACKGROUND only then, before the shell decides whether to
 * keep it, and the app asks to start with the board (aos_ui_boot_start_set)
 * for as long as the broker is left on.
 *
 * The portal's page (web/mqttx.js) reads the state, the tree and a topic
 * through the live channel and edits mqttx.txt, which the app follows by
 * its date.
 *
 * Development: MQX_TAB=<0..3> opens a tab, MQX_OPEN=<topic> a topic's
 * detail, MQX_PATH=<path> a folder of the tree.
 */
#include "mqx.h"
#include "aos_icon_ops.h"

#define TIMER_MS     250
#define CFG_POLL_MS  2000
#define LIVE_MS      1000
#define LIVE_TREE    400
#define LIVE_MAX     (60 * 1024)

/* Two arrows crossing a hub: messages going out to devices and back */
static const uint8_t MQX_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, 0, 0, 8, 58, 4, AIC_C_TEXT, 200),
    AIC_RECT(AIC_CENTER, 0, 0, 58, 8, 4, AIC_C_TEXT, 200),
    AIC_RECT(AIC_CENTER, 0, -29, 16, 16, AIC_CIRCLE, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, 0, 29, 16, 16, AIC_CIRCLE, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, -29, 0, 16, 16, AIC_CIRCLE, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, 29, 0, 16, 16, AIC_CIRCLE, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, 0, 0, 30, 30, AIC_CIRCLE, AIC_C_TEXT, 255),
    AIC_INTO,
    AIC_RECT(AIC_CENTER, 0, 0, 14, 14, AIC_CIRCLE, AIC_C_LIT(0x7C3AED), 255),
    AIC_OUT,
    AIC_END
};

mqx_app_t mqx;
#define A mqx

static struct {
    lv_timer_t *timer;
    uint32_t    cfg_poll, live_t;
    mqx_cfg_t   applied;
    bool        icon_on;
    int         boot_want;          /* what was asked of aos_ui_boot_start_set, -1 not yet */
    char        live_path[MQX_TOPIC];
    char        live_find[48];
    char        live_sel[MQX_TOPIC];
    bool        live_tree_due;
    uint32_t    live_tree_ver, live_sel_seq;
    char       *js;
    mqx_node_t *nodes;
} L;

/* ---- the explorer's feed --------------------------------------------------------------------- */

static void ex_rx(mqx_link_t *l, const char *topic, const uint8_t *p, uint32_t n, int qos, bool retain)
{
    (void)l;
    mqx_store_ingest(topic, p, n, qos, retain);
}

void mqx_feed_restart(void)
{
    mqx_broker_tap(false);
    if (A.ex && A.cfg.src == MQX_SRC_BOARD) mqx_link_stop(A.ex);
    mqx_store_clear();
    mqx_store_filters(A.cfg.ex_sub);
    if (A.cfg.src == MQX_SRC_BOARD) {
        mqx_broker_tap(true);
    } else {
        mqx_server_t s;
        mqx_ex_server(&A.cfg, &s);
        char (*f)[MQX_TOPIC] = mqx_alloc(sizeof(char[MQX_TOPIC]) * MQX_SUBS);
        uint8_t q[MQX_SUBS] = { 0 };
        if (!f) return;
        int nf = mqx_split_filters(A.cfg.ex_sub, f, MQX_SUBS);
        if (!nf) mqx_copy(f[nf++], MQX_TOPIC, "#");
        for (int i = 0; i < nf; i++) q[i] = 1;
        if (!A.ex) A.ex = mqx_link_new("mqx_explorer");
        mqx_link_start(A.ex, &s, (const char (*)[MQX_TOPIC])f, q, nf, ex_rx, NULL, NULL);
        mqx_free(f);
    }
}

bool mqx_feed_publish(const char *topic, const void *p, uint32_t n, int qos, bool retain)
{
    if (!mqx_topic_ok(topic)) return false;
    if (A.cfg.src == MQX_SRC_BOARD) return mqx_broker_publish(topic, p, n, qos, retain, MQX_FROM_APP);
    return mqx_link_publish(A.ex, topic, p, n, qos, retain);
}

/* the state for the screen: a MQX_L_* and the reason when it is not up */
void mqx_feed_info(int *state, char *err, size_t en, char *where, size_t wn)
{
    if (err && en) err[0] = 0;
    if (A.cfg.src == MQX_SRC_BOARD) {
        mqx_bk_info_t bi;
        mqx_broker_info(&bi);
        *state = bi.on && bi.listening ? MQX_L_UP : bi.on ? MQX_L_ERROR : MQX_L_OFF;
        if (err && !bi.on) mqx_copy(err, en, _("El broker de la placa está apagado"));
        else if (err && bi.ecode) mqx_copy(err, en, bi.ecode == 1 ? _("El puerto está ocupado") : _("Sin sockets libres"));
        if (where) snprintf(where, wn, _("Broker de la placa, puerto %d"), A.cfg.bk_port);
        return;
    }
    mqx_link_info_t li;
    mqx_link_info(A.ex, &li);
    *state = li.state;
    if (err) mqx_link_err_text(&li, err, en);
    if (where) {
        mqx_server_t s;
        if (mqx_ex_server(&A.cfg, &s)) snprintf(where, wn, "%s:%d%s%s", s.host, s.port, s.tls ? " TLS" : "",
                                                 s.ver == 5 ? " v5" : "");
        else mqx_copy(where, wn, A.cfg.src == MQX_SRC_SYSTEM ? _("La placa no tiene un broker MQTT configurado")
                                                            : _("Falta la dirección del servidor"));
    }
}

/* ---- the background ------------------------------------------------------------------------- */

void mqx_bg_sync(void)
{
    int want = A.cfg.bk_on;
    if (want != L.boot_want) {
        if (aos_ui_boot_start_get(MQX_APP_ID) != (bool)want) aos_ui_boot_start_set(MQX_APP_ID, want);
        L.boot_want = want;
    }
    bool run = mqx_broker_running();
    /* switched off from the portal while hidden: nothing left to run, the shell may close it */
    if (A.hidden && !run) A.self->desc.flags &= ~(uint32_t)AOS_APP_FLAG_BACKGROUND;
    if (run != L.icon_on) {
        aos_ui_status_icon_set(MQX_APP_ID, run ? AOS_SYM_SERVER_NETWORK : NULL, 0xA78BFA);
        L.icon_on = run;
    }
}

static bool server_same(const mqx_server_t *a, const mqx_server_t *b)
{
    return !strcmp(a->host, b->host) && a->port == b->port && a->tls == b->tls && a->ver == b->ver &&
           !strcmp(a->user, b->user) && !strcmp(a->pass, b->pass) && !strcmp(a->cid, b->cid) &&
           a->keepalive == b->keepalive && !strcmp(a->ca, b->ca);
}

static bool rules_same(const mqx_cfg_t *a, const mqx_cfg_t *b)
{
    if (a->nrules != b->nrules) return false;
    for (int i = 0; i < a->nrules; i++) {
        char x[400], y[400];
        mqx_rule_text(&a->rules[i], x, sizeof x);
        mqx_rule_text(&b->rules[i], y, sizeof y);
        if (strcmp(x, y)) return false;
    }
    return true;
}

/* what changed since the last time decides what restarts */
static void apply(bool force)
{
    const mqx_cfg_t *o = &L.applied, *c = &A.cfg;
    bool bk = force || o->bk_on != c->bk_on || o->bk_port != c->bk_port || o->bk_max != c->bk_max ||
              strcmp(o->bk_user, c->bk_user) || strcmp(o->bk_pass, c->bk_pass) || o->br_on != c->br_on ||
              o->br_system != c->br_system || !server_same(&o->br, &c->br) || !rules_same(o, c);
    bool ex = force || o->src != c->src || strcmp(o->ex_sub, c->ex_sub) ||
              (c->src == MQX_SRC_CUSTOM && !server_same(&o->ex, &c->ex));
    if (bk) {
        if (c->bk_on) mqx_broker_start(c);
        else mqx_broker_stop();
    }
    /* the explorer on the board's broker sees it come and go by itself */
    if (ex) mqx_feed_restart();
    L.applied = *c;
    mqx_bg_sync();
}

void mqx_cfg_commit(void)
{
    mqx_cfg_save(&A.cfg);
    A.cfg_stamp = mqx_cfg_stamp();
    apply(false);
}

static void cfg_check(void)
{
    uint32_t st = mqx_cfg_stamp();
    if (st == A.cfg_stamp) return;
    A.cfg_stamp = st;
    mqx_cfg_load(&A.cfg);
    aos_hal_log(MQX_TAG, "mqttx.txt changed: settings read again");
    apply(false);
    if (!A.hidden && !mqx_kb_shown() && !mqx_sheet_open_now()) mqx_ui_build();
}

/* ---- the portal's page ----------------------------------------------------------------------- */

static void live_state(void)
{
    char *js = L.js;
    size_t n = LIVE_MAX, o = 0;
    int st;
    char err[160], where[120];
    mqx_feed_info(&st, err, sizeof err, where, sizeof where);
    mqx_bk_info_t bi;
    mqx_broker_info(&bi);
    static const char *const SRC[] = { "board", "system", "custom" };
    mqx_js_raw(js, n, &o, "{\"v\":1,\"src\":\"%s\",\"state\":%d,\"err\":", SRC[A.cfg.src % 3], st);
    mqx_js_str(js, n, &o, err, strlen(err));
    mqx_js_raw(js, n, &o, ",\"where\":");
    mqx_js_str(js, n, &o, where, strlen(where));
    mqx_store_lock();
    mqx_js_raw(js, n, &o, ",\"topics\":%d,\"msgs\":%u,\"rate\":%.1f", mqx_store_count(),
               (unsigned)mqx_store_msgs(), (double)mqx_store_rate());
    mqx_store_unlock();
    mqx_js_raw(js, n, &o, ",\"broker\":{\"want\":%s,\"on\":%s,\"listening\":%s,\"ecode\":%d,\"port\":%d,"
               "\"max\":%d,\"clients\":%d,\"sessions\":%d,\"retained\":%d,\"retained_bytes\":%u,\"rx\":%u,"
               "\"tx\":%u,\"refused\":%u,\"rx_s\":%.1f,\"tx_s\":%.1f,\"user\":%s,\"ip\":",
               A.cfg.bk_on ? "true" : "false", bi.on ? "true" : "false", bi.listening ? "true" : "false",
               bi.ecode, A.cfg.bk_port, A.cfg.bk_max, bi.nclients, bi.sessions, bi.retained,
               (unsigned)bi.retained_bytes, (unsigned)bi.rx, (unsigned)bi.tx, (unsigned)bi.refused,
               (double)bi.rx_s, (double)bi.tx_s, A.cfg.bk_user[0] ? "true" : "false");
    const char *ip = aos_hal_net_ip();
    mqx_js_str(js, n, &o, ip ? ip : "", ip ? strlen(ip) : 0);
    mqx_js_raw(js, n, &o, ",\"rate\":[");
    for (int i = 0; i < MQX_RATE_N; i++) mqx_js_raw(js, n, &o, "%s%.1f", i ? "," : "", (double)bi.rate[i]);
    mqx_js_raw(js, n, &o, "],\"list\":[");
    mqx_bk_client_t *cl = mqx_alloc(sizeof(mqx_bk_client_t) * 32);
    int nc = cl ? mqx_broker_clients(cl, 32) : 0;
    uint32_t now = mqx_now();
    for (int i = 0; i < nc; i++) {
        mqx_js_raw(js, n, &o, "%s{\"id\":", i ? "," : "");
        mqx_js_str(js, n, &o, cl[i].id, strlen(cl[i].id));
        mqx_js_raw(js, n, &o, ",\"peer\":");
        mqx_js_str(js, n, &o, cl[i].peer, strlen(cl[i].peer));
        mqx_js_raw(js, n, &o, ",\"user\":");
        mqx_js_str(js, n, &o, cl[i].user, strlen(cl[i].user));
        mqx_js_raw(js, n, &o, ",\"up_s\":%u,\"ka\":%u,\"nsubs\":%u,\"rx\":%u,\"tx\":%u,\"will\":%s,\"persistent\":%s,"
                   "\"subs\":", (unsigned)((now - cl[i].since_ms) / 1000), cl[i].keepalive, cl[i].nsubs,
                   (unsigned)cl[i].rx, (unsigned)cl[i].tx, cl[i].will ? "true" : "false",
                   cl[i].persistent ? "true" : "false");
        mqx_js_str(js, n, &o, cl[i].subs, strlen(cl[i].subs));
        mqx_js_raw(js, n, &o, "}");
    }
    mqx_free(cl);
    char berr[160] = "";
    mqx_link_err_text(&bi.br, berr, sizeof berr);
    mqx_js_raw(js, n, &o, "]},\"bridge\":{\"want\":%s,\"to\":\"%s\",\"state\":%d,\"host\":",
               A.cfg.br_on ? "true" : "false", A.cfg.br_system ? "system" : "custom", bi.br_on ? bi.br.state : 0);
    mqx_js_str(js, n, &o, bi.br_host, strlen(bi.br_host));
    mqx_js_raw(js, n, &o, ",\"err\":");
    mqx_js_str(js, n, &o, berr, strlen(berr));
    mqx_js_raw(js, n, &o, ",\"out\":%u,\"in\":%u,\"echo\":%u,\"connects\":%u,\"drops\":%u,\"up_s\":%u,\"rules\":%d}",
               (unsigned)bi.br_out, (unsigned)bi.br_in, (unsigned)bi.br_echo, (unsigned)bi.br.connects,
               (unsigned)bi.br.drops,
               (unsigned)(bi.br.state == MQX_L_UP ? (now - bi.br.since_ms) / 1000 : 0), A.cfg.nrules);
    mqx_js_raw(js, n, &o, ",\"saved\":[");
    for (int i = 0; i < A.cfg.nsaved; i++) {
        const mqx_saved_t *s = &A.cfg.saved[i];
        mqx_js_raw(js, n, &o, "%s{\"topic\":", i ? "," : "");
        mqx_js_str(js, n, &o, s->topic, strlen(s->topic));
        mqx_js_raw(js, n, &o, ",\"pay\":");
        mqx_js_str(js, n, &o, s->pay, strlen(s->pay));
        mqx_js_raw(js, n, &o, ",\"qos\":%d,\"retain\":%s}", s->qos, s->retain ? "true" : "false");
    }
    mqx_js_raw(js, n, &o, "]}");
    aos_hal_live_put(MQX_APP_ID, "state", "application/json", js, o);
}

static const char *kind_name(int k)
{
    static const char *const K[] = { "empty", "text", "number", "json", "binary" };
    return K[k % 5];
}

static void live_tree(void)
{
    if (!L.nodes) L.nodes = mqx_alloc(sizeof(mqx_node_t) * LIVE_TREE);
    if (!L.nodes) return;
    char *js = L.js;
    size_t n = LIVE_MAX, o = 0;
    mqx_view_t v = { 0 };
    mqx_copy(v.find, sizeof v.find, L.live_find);
    uint32_t now = mqx_now();
    mqx_js_raw(js, n, &o, "{\"path\":");
    mqx_js_str(js, n, &o, L.live_path, strlen(L.live_path));
    mqx_js_raw(js, n, &o, ",\"find\":");
    mqx_js_str(js, n, &o, L.live_find, strlen(L.live_find));
    mqx_store_lock();
    int total = 0;
    int nn = mqx_store_level(L.live_path, &v, L.nodes, LIVE_TREE, &total);
    mqx_js_raw(js, n, &o, ",\"total\":%d,\"nodes\":[", total);
    for (int i = 0; i < nn && o + 600 < n; i++) {
        const mqx_node_t *d = &L.nodes[i];
        mqx_js_raw(js, n, &o, "%s{\"name\":", i ? "," : "");
        mqx_js_str(js, n, &o, d->name, strlen(d->name));
        mqx_js_raw(js, n, &o, ",\"folder\":%s,\"topics\":%u,\"msgs\":%u,\"age\":%u", d->folder ? "true" : "false",
                   (unsigned)d->topics, (unsigned)d->msgs, (unsigned)(now - d->last_ms));
        mqx_topic_t *t = d->folder ? NULL : mqx_store_at(d->idx);
        if (t) {
            char pv[160];
            mqx_preview(pv, sizeof pv, t->pay, t->plen, 60);
            mqx_js_raw(js, n, &o, ",\"kind\":\"%s\",\"retained\":%s,\"qos\":%d,\"len\":%u,\"topic\":",
                       kind_name(t->kind), t->retained ? "true" : "false", t->qos, (unsigned)t->real_len);
            mqx_js_str(js, n, &o, t->topic, strlen(t->topic));
            mqx_js_raw(js, n, &o, ",\"pv\":");
            mqx_js_str(js, n, &o, pv, strlen(pv));
        }
        mqx_js_raw(js, n, &o, "}");
    }
    L.live_tree_ver = mqx_store_version();
    mqx_store_unlock();
    mqx_js_raw(js, n, &o, "]}");
    aos_hal_live_put(MQX_APP_ID, "tree", "application/json", js, o);
}

static void live_topic(void)
{
    char *js = L.js;
    size_t n = LIVE_MAX, o = 0;
    uint32_t now = mqx_now();
    mqx_store_lock();
    int i = mqx_store_find(L.live_sel);
    mqx_topic_t *t = mqx_store_at(i);
    if (!t) {
        mqx_store_unlock();
        mqx_js_raw(js, n, &o, "{\"topic\":");
        mqx_js_str(js, n, &o, L.live_sel, strlen(L.live_sel));
        mqx_js_raw(js, n, &o, ",\"gone\":true}");
        aos_hal_live_put(MQX_APP_ID, "topic", "application/json", js, o);
        return;
    }
    L.live_sel_seq = t->seq;
    mqx_js_raw(js, n, &o, "{\"topic\":");
    mqx_js_str(js, n, &o, t->topic, strlen(t->topic));
    mqx_js_raw(js, n, &o, ",\"kind\":\"%s\",\"retained\":%s,\"qos\":%d,\"count\":%u,\"len\":%u,\"age\":%u,"
               "\"first\":%u,\"pay\":", kind_name(t->kind), t->retained ? "true" : "false", t->qos,
               (unsigned)t->count, (unsigned)t->real_len, (unsigned)(now - t->last_ms),
               (unsigned)(now - t->first_ms));
    if (t->kind == MQX_K_BINARY) {
        char hex[3 * 256 + 4];
        size_t h = 0;
        for (uint32_t k = 0; k < t->plen && k < 256; k++) h += (size_t)snprintf(hex + h, sizeof hex - h, "%02x ", t->pay[k]);
        mqx_js_str(js, n, &o, hex, h);
    } else {
        mqx_js_str(js, n, &o, (const char *)t->pay, t->plen);
    }
    mqx_js_raw(js, n, &o, ",\"hist\":[");
    if (t->h) {
        for (int k = 0; k < t->h->n; k++) {
            int j = (t->h->head - k + MQX_HIST) % MQX_HIST;
            mqx_js_raw(js, n, &o, "%s{\"age\":%u,\"len\":%u,\"v\":", k ? "," : "", (unsigned)(now - t->h->ms[j]),
                       (unsigned)t->h->len[j]);
            mqx_js_str(js, n, &o, t->h->txt[j], strlen(t->h->txt[j]));
            mqx_js_raw(js, n, &o, "}");
        }
    }
    mqx_js_raw(js, n, &o, "],\"series\":[");
    if (t->h) {
        mqx_hist_t *h = t->h;
        for (int s = 0; s < h->ns; s++) {
            mqx_js_raw(js, n, &o, "%s{\"name\":", s ? "," : "");
            mqx_js_str(js, n, &o, h->sname[s], strlen(h->sname[s]));
            mqx_js_raw(js, n, &o, ",\"pts\":[");
            for (int k = h->sn - 1; k >= 0; k--) {
                int j = (h->shead - k + MQX_SER_N) % MQX_SER_N;
                float v = h->sv[s][j];
                if (v != v) mqx_js_raw(js, n, &o, "%s[%u,null]", k == h->sn - 1 ? "" : ",", (unsigned)(now - h->sms[j]));
                else mqx_js_raw(js, n, &o, "%s[%u,%g]", k == h->sn - 1 ? "" : ",", (unsigned)(now - h->sms[j]), (double)v);
            }
            mqx_js_raw(js, n, &o, "]}");
        }
    }
    mqx_store_unlock();
    mqx_js_raw(js, n, &o, "]}");
    aos_hal_live_put(MQX_APP_ID, "topic", "application/json", js, o);
}

/* "pub 1 0 topic\npayload" */
static bool pub_line(const char *arg, mqx_saved_t *s)
{
    if (strlen(arg) < 5) return false;
    memset(s, 0, sizeof *s);
    s->qos = (uint8_t)(arg[0] == '2' ? 2 : arg[0] == '1' ? 1 : 0);
    s->retain = arg[2] == '1';
    const char *nl = strchr(arg + 4, '\n');
    size_t tl = nl ? (size_t)(nl - (arg + 4)) : strlen(arg + 4);
    if (!tl || tl >= sizeof s->topic) return false;
    memcpy(s->topic, arg + 4, tl);
    s->topic[tl] = 0;
    if (nl) mqx_copy(s->pay, sizeof s->pay, nl + 1);
    return true;
}

static void live_take(void)
{
    char msg[AOS_LIVE_MSG_MAX + 1];
    int len;
    bool cfg_changed = false;
    while ((len = aos_hal_live_take(MQX_APP_ID, msg, AOS_LIVE_MSG_MAX)) > 0) {
        msg[len] = 0;
        char *arg = strchr(msg, ' ');
        if (arg) *arg++ = 0;
        else arg = msg + len;
        mqx_saved_t s;
        if (!strcmp(msg, "ls")) {
            mqx_copy(L.live_path, sizeof L.live_path, arg);
            L.live_find[0] = 0;
            L.live_tree_due = true;
        } else if (!strcmp(msg, "find")) {
            mqx_copy(L.live_find, sizeof L.live_find, arg);
            L.live_tree_due = true;
        } else if (!strcmp(msg, "sel")) {
            mqx_copy(L.live_sel, sizeof L.live_sel, arg);
            L.live_sel_seq = 0;
            if (L.live_sel[0]) live_topic();
        } else if (!strcmp(msg, "pub") && pub_line(arg, &s)) {
            if (!mqx_feed_publish(s.topic, s.pay, (uint32_t)strlen(s.pay), s.qos, s.retain))
                aos_hal_log(MQX_TAG, "portal: could not publish to %s", s.topic);
        } else if (!strcmp(msg, "save") && pub_line(arg, &s) && A.cfg.nsaved < MQX_SAVED) {
            A.cfg.saved[A.cfg.nsaved++] = s;
            cfg_changed = true;
        } else if (!strcmp(msg, "unsave")) {
            int i = atoi(arg);
            if (i >= 0 && i < A.cfg.nsaved) {
                memmove(&A.cfg.saved[i], &A.cfg.saved[i + 1], sizeof(mqx_saved_t) * (size_t)(A.cfg.nsaved - i - 1));
                A.cfg.nsaved--;
                cfg_changed = true;
            }
        } else if (!strcmp(msg, "broker")) {
            A.cfg.bk_on = atoi(arg) != 0;
            cfg_changed = true;
        } else if (!strcmp(msg, "bridge")) {
            A.cfg.br_on = atoi(arg) != 0;
            cfg_changed = true;
        } else if (!strcmp(msg, "secret")) {
            /* "secret ex|br|bk value": a password typed in the portal goes straight to the preferences */
            char *v = strchr(arg, ' ');
            if (v) *v++ = 0;
            else v = arg + strlen(arg);
            if (!strcmp(arg, "ex")) mqx_copy(A.cfg.ex.pass, sizeof A.cfg.ex.pass, v), mqx_secret_set("mqx_ex_pass", v);
            else if (!strcmp(arg, "br")) mqx_copy(A.cfg.br.pass, sizeof A.cfg.br.pass, v), mqx_secret_set("mqx_br_pass", v);
            else if (!strcmp(arg, "bk")) mqx_copy(A.cfg.bk_pass, sizeof A.cfg.bk_pass, v), mqx_secret_set("mqx_bk_pass", v);
            cfg_changed = true;
        } else if (!strcmp(msg, "clear")) {
            mqx_feed_restart();
        } else if (!strcmp(msg, "reload")) {
            A.cfg_stamp = 0;
        }
    }
    if (cfg_changed) {
        mqx_cfg_commit();
        if (!A.hidden && !mqx_kb_shown() && !mqx_sheet_open_now()) mqx_ui_build();
    }
}

static void live(void)
{
    if (aos_hal_live_idle_ms(MQX_APP_ID) > 6000) return;
    if (!L.js) L.js = mqx_alloc(LIVE_MAX);
    if (!L.js) return;
    uint32_t now = mqx_now();
    live_take();
    if (L.live_tree_due || (now - L.live_t >= LIVE_MS && mqx_store_version() != L.live_tree_ver)) {
        L.live_tree_due = false;
        live_tree();
    }
    if (now - L.live_t >= LIVE_MS) {
        L.live_t = now;
        live_state();
        if (L.live_sel[0]) {
            mqx_store_lock();
            mqx_topic_t *t = mqx_store_at(mqx_store_find(L.live_sel));
            bool changed = t && t->seq != L.live_sel_seq;
            mqx_store_unlock();
            if (changed) live_topic();
        }
    }
}

/* ---- the life cycle ------------------------------------------------------------------------- */

static void timer_cb(lv_timer_t *t)
{
    (void)t;
    if (A.hidden) return;
    uint32_t now = mqx_now();
    if (now - L.cfg_poll >= CFG_POLL_MS) {
        L.cfg_poll = now;
        if (!mqx_kb_shown()) cfg_check();
    }
    mqx_ui_tick();
}

static void tick(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    live();
    mqx_bg_sync();
    if (A.hidden) {
        uint32_t now = mqx_now();
        if (now - L.cfg_poll >= CFG_POLL_MS * 5) {
            L.cfg_poll = now;
            cfg_check();
        }
    }
}

static bool back(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    return mqx_ui_back();
}

static void hide(aos_app_t *self, void *inst)
{
    (void)inst;
    A.hidden = true;
    mqx_kb_hide();
    /* the shell looks at this flag right after: alive while the broker runs, closed otherwise */
    if (mqx_broker_running()) self->desc.flags |= AOS_APP_FLAG_BACKGROUND;
    else self->desc.flags &= ~(uint32_t)AOS_APP_FLAG_BACKGROUND;
}

static void show(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    A.hidden = false;
    cfg_check();
    mqx_ui_build();
}

static bool resize(aos_app_t *self, void *inst, lv_obj_t *root)
{
    (void)self;
    (void)inst;
    A.root = root;
    mqx_ui_build();
    return true;
}

static void *create(aos_app_t *self, lv_obj_t *root)
{
    memset(&A, 0, sizeof A);
    memset(&L, 0, sizeof L);
    L.boot_want = -1;
    A.self = self;
    A.root = root;
    mqx_store_init();
    mqx_cfg_load(&A.cfg);
    A.cfg_stamp = mqx_cfg_stamp();
    if (!A.cfg_stamp) {
        mqx_cfg_save(&A.cfg);       /* the first time: the file for the portal, with the made-up id */
        A.cfg_stamp = mqx_cfg_stamp();
    }
    A.pub_qos = 0;
    apply(true);
    L.cfg_poll = mqx_now();
    const char *tab = getenv("MQX_TAB");
    A.tab = tab && tab[0] >= '0' && tab[0] <= '3' ? tab[0] - '0' : MQX_TAB_TREE;
    mqx_ui_build();
    L.timer = lv_timer_create(timer_cb, TIMER_MS, NULL);
    return &A;
}

static void destroy(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    if (L.timer) {
        lv_timer_delete(L.timer);
        L.timer = NULL;
    }
    mqx_kb_forget();
    mqx_sheet_close();
    lv_obj_clean(A.root);
    /* the loader unloads the .so on the next tick: no thread may be left in it */
    mqx_broker_tap(false);
    if (A.ex) {
        mqx_link_free(A.ex);
        A.ex = NULL;
    }
    mqx_broker_free();
    mqx_store_free();
    mqx_free(L.js);
    mqx_free(L.nodes);
    L.js = NULL;
    L.nodes = NULL;
    aos_hal_live_clear(MQX_APP_ID);
    aos_ui_status_icon_set(MQX_APP_ID, NULL, 0);
}

static bool mqx_init(aos_app_t *app)
{
    app->desc.id       = "aos.mqttx";       /* literal: gen_lang.py looks for it here */
    app->desc.name     = "Central MQTT";
    app->desc.icon     = AOS_SYM_SERVER_NETWORK;
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0xA78BFA;
    app->desc.color_b  = 0x5B21B6;
    app->desc.order    = 136;
    /* it starts with the board only while it has the broker on, and to start hidden it needs the flag */
    app->desc.flags    = aos_ui_boot_start_get("aos.mqttx") ? AOS_APP_FLAG_BACKGROUND : AOS_APP_FLAG_NONE;
    aos_icon_set_ops(app, MQX_ICON, sizeof MQX_ICON);
    app->create  = create;
    app->destroy = destroy;
    app->back    = back;
    app->show    = show;
    app->hide    = hide;
    app->tick    = tick;
    app->resize  = resize;
    return true;
}

AOS_APP_ENTRY(mqx_init);
