/*
 * P4OS - Central MQTT: the broker on the board, and its bridge.
 *
 * MQTT 3.1.1 (and 3.1's MQIsdp) on one port, on every interface: CONNECT
 * with an optional user and password, clean and persistent sessions (a
 * persistent one keeps its subscriptions for a day after its client goes;
 * messages are not queued for it meanwhile), SUBSCRIBE and UNSUBSCRIBE
 * with + and #, QoS 0 and 1 both ways (a QoS 2 publish is taken and
 * answered as QoS 2 and delivered as 1), retained messages (an empty one
 * deletes; they are kept on the card across restarts), wills, keepalive
 * enforced at one and a half times, and a client id taken over by a new
 * connection. The $ topics are out of reach of a leading wildcard.
 *
 * One thread does it all, polling: the listening socket and every client
 * with no wait, then the messages handed in by the app and the bridge, and
 * a nap of a few ms when nothing happened. Each client is one of the HAL's
 * TCP slots (aos_hal_tcp_*, ten for the whole system, the listener takes
 * one), which is what limits how many devices can connect.
 *
 * The bridge is mosquitto's: a client of the other broker (mqx_link.c) and
 * rules "pattern direction qos local-prefix remote-prefix". Out: a message
 * here on local-prefix + something matching the pattern goes there as
 * remote-prefix + the same something; in: the other way. What came in
 * through the bridge never goes back out, and what went out and comes back
 * (a "both" rule echoes everything) is recognised by its topic and payload
 * for a few seconds and dropped. When the bridge connects, the retained
 * messages here that its out rules take are published there, retained.
 */
#include "mqx.h"

#define CL_MAX        32
#define SESS_MAX      32
#define SESS_KEEP_MS  (24u * 3600u * 1000u)
#define RET_MAX       2048
#define RET_BYTES     (2u * 1024u * 1024u)
#define INF_MAX       16
#define RESEND_MS     10000
#define HELLO_MS      10000         /* a connection has this long to say CONNECT */
#define SEND_MS       300           /* a client that cannot take a packet this fast is dropped */
#define ECHO_N        512
#define ECHO_MS       8000
#define STACK         (10 * 1024)
#define RET_FILE      "mqttx_retained.bin"
#define RET_SAVE_MS   (5u * 60u * 1000u)

typedef struct {
    char   *f;
    uint8_t q;
} sub_t;

typedef struct {
    uint16_t pid;
    uint32_t sent, len;
    uint8_t *pkt;
} cinf_t;

typedef struct {
    bool      used, connected, clean, has_will, will_retain;
    int       h;
    char      id[MQX_CID], peer[24], user[24];
    uint16_t  ka, pid;
    uint32_t  last_rx, since;
    uint8_t  *rb;
    uint32_t  rlen, rcap;
    sub_t    *subs;
    int       nsubs, scap;
    char     *wt;
    uint8_t  *wp;
    uint32_t  wn;
    uint8_t   wq;
    cinf_t    inf[INF_MAX];
    uint32_t  rx, tx;
} cl_t;

typedef struct {
    bool     used;
    char     id[MQX_CID];
    sub_t   *subs;
    int      nsubs, scap;
    uint32_t gone_ms;
} sess_t;

typedef struct {
    char    *topic;
    uint8_t *p;
    uint32_t n;
    uint8_t  q;
    bool     bridged;           /* came from the other broker: never republished there */
} ret_t;

typedef struct {
    void         *mx;
    volatile bool run, alive;
    /* settings, a copy */
    int           port, max;
    char          user[MQX_USER], pass[MQX_PASS];
    bool          br_on;
    mqx_server_t  br_srv;
    mqx_rule_t    rules[MQX_RULES];
    int           nrules;
    /* the thread's */
    int           lh;
    uint32_t      listen_retry;
    cl_t          cl[CL_MAX];
    sess_t        ss[SESS_MAX];
    ret_t         ret[RET_MAX];
    int           nret;
    uint32_t      ret_bytes;
    bool          ret_dirty;
    uint32_t      ret_saved;
    mqx_queue_t   in;
    uint8_t      *tb;
    uint32_t      tcap;
    uint32_t      auto_id;
    /* the bridge */
    mqx_link_t   *br;
    volatile bool br_up;
    uint32_t      echo_h[ECHO_N], echo_t[ECHO_N];
    int           echo_i;
    /* what the screen reads, under mx */
    mqx_bk_info_t info;
    mqx_bk_client_t view[CL_MAX];
    int           nview;
    uint32_t      rx_prev, tx_prev, sec_t, view_t;
} bk_t;

static bk_t *B;
static volatile bool s_tap, s_tap_dump;

/* ---- small things ---------------------------------------------------------------------------- */

static bool tx_room(uint32_t n)
{
    if (n <= B->tcap) return true;
    uint32_t cap = n < 2048 ? 2048 : n + 512;
    uint8_t *b = mqx_alloc(cap);
    if (!b) return false;
    mqx_free(B->tb);
    B->tb = b;
    B->tcap = cap;
    return true;
}

static void subs_free(sub_t *s, int n)
{
    for (int i = 0; i < n; i++) mqx_free(s[i].f);
    mqx_free(s);
}

static bool sub_add(sub_t **subs, int *n, int *cap, const char *f, uint8_t q)
{
    for (int i = 0; i < *n; i++) {
        if (!strcmp((*subs)[i].f, f)) {
            (*subs)[i].q = q;
            return true;
        }
    }
    if (*n >= 256) return false;
    if (*n == *cap) {
        int nc = *cap ? *cap * 2 : 8;
        sub_t *ns = mqx_alloc(sizeof(sub_t) * (size_t)nc);
        if (!ns) return false;
        if (*n) memcpy(ns, *subs, sizeof(sub_t) * (size_t)*n);
        mqx_free(*subs);
        *subs = ns;
        *cap = nc;
    }
    (*subs)[*n].f = mqx_strdup(f);
    if (!(*subs)[*n].f) return false;
    (*subs)[*n].q = q;
    (*n)++;
    return true;
}

static void sub_del(sub_t *subs, int *n, const char *f)
{
    for (int i = 0; i < *n; i++) {
        if (!strcmp(subs[i].f, f)) {
            mqx_free(subs[i].f);
            subs[i] = subs[--(*n)];
            return;
        }
    }
}

static int connected_count(void)
{
    int n = 0;
    for (int i = 0; i < CL_MAX; i++) n += B->cl[i].used;
    return n;
}

/* ---- sending ------------------------------------------------------------------------------- */

static bool cl_send(cl_t *c, const void *p, uint32_t n)
{
    if (aos_hal_tcp_send(c->h, p, (int)n, SEND_MS) != (int)n) {
        c->connected = false;   /* closed by the loop, with its will */
        return false;
    }
    return true;
}

static uint32_t build_publish(uint8_t *b, const char *topic, uint16_t tl, const uint8_t *p, uint32_t n, int qos,
                              bool retain, uint16_t pid)
{
    uint8_t *o = b;
    uint32_t body = 2u + tl + (qos ? 2u : 0u) + n;
    *o++ = (uint8_t)(0x30 | (qos << 1) | (retain ? 1 : 0));
    o += mqx_put_len(o, body);
    o = mqx_put_str(o, topic, tl);
    if (qos) {
        *o++ = (uint8_t)(pid >> 8);
        *o++ = (uint8_t)pid;
    }
    if (n) memcpy(o, p, n);
    return (uint32_t)(o - b) + n;
}

static void deliver(cl_t *c, const char *topic, const uint8_t *p, uint32_t n, int qos, bool retain)
{
    uint16_t tl = (uint16_t)strlen(topic);
    uint32_t need = 8u + tl + n;
    int slot = -1;
    if (qos) {
        for (int i = 0; i < INF_MAX && slot < 0; i++)
            if (!c->inf[i].pkt) slot = i;
        if (slot < 0) qos = 0;  /* too many unacknowledged: this one goes as QoS 0 */
    }
    uint16_t pid = 0;
    if (qos) {
        do c->pid = (uint16_t)(c->pid + 1); while (!c->pid);
        pid = c->pid;
    }
    if (slot >= 0) {
        uint8_t *pk = mqx_alloc(need);
        if (!pk) return;
        uint32_t len = build_publish(pk, topic, tl, p, n, qos, retain, pid);
        c->inf[slot] = (cinf_t){ .pid = pid, .sent = mqx_now(), .len = len, .pkt = pk };
        if (cl_send(c, pk, len)) c->tx++, B->info.tx++;
        return;
    }
    if (!tx_room(need)) return;
    uint32_t len = build_publish(B->tb, topic, tl, p, n, qos, retain, 0);
    if (cl_send(c, B->tb, len)) c->tx++, B->info.tx++;
}

/* ---- retained ----------------------------------------------------------------------------- */

static void ret_del(int i)
{
    B->ret_bytes -= B->ret[i].n + (uint32_t)strlen(B->ret[i].topic);
    mqx_free(B->ret[i].topic);
    mqx_free(B->ret[i].p);
    B->ret[i] = B->ret[--B->nret];
}

static void ret_put(const char *topic, const uint8_t *p, uint32_t n, int qos, bool bridged)
{
    int i;
    for (i = 0; i < B->nret; i++)
        if (!strcmp(B->ret[i].topic, topic)) break;
    if (i < B->nret) ret_del(i);
    B->ret_dirty = true;
    if (!n) return;
    uint32_t cost = n + (uint32_t)strlen(topic);
    if (B->nret >= RET_MAX || B->ret_bytes + cost > RET_BYTES) {
        aos_hal_log(MQX_TAG, "broker: no room for the retained %s", topic);
        return;
    }
    ret_t *r = &B->ret[B->nret];
    r->topic = mqx_strdup(topic);
    r->p = mqx_alloc(n);
    if (!r->topic || !r->p) {
        mqx_free(r->topic);
        mqx_free(r->p);
        return;
    }
    memcpy(r->p, p, n);
    r->n = n;
    r->q = (uint8_t)(qos > 1 ? 1 : qos);
    r->bridged = bridged;
    B->ret_bytes += cost;
    B->nret++;
}

static void ret_path(char *out, size_t n)
{
    snprintf(out, n, "%s/%s", aos_hal_path_data(), RET_FILE);
}

static void ret_save(void)
{
    char path[160], tmp[168];
    ret_path(path, sizeof path);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return;
    fwrite("MQXR1", 1, 5, f);
    for (int i = 0; i < B->nret; i++) {
        ret_t *r = &B->ret[i];
        uint16_t tl = (uint16_t)strlen(r->topic);
        uint8_t h[7] = { (uint8_t)(tl >> 8), (uint8_t)tl, (uint8_t)(r->n >> 24), (uint8_t)(r->n >> 16),
                         (uint8_t)(r->n >> 8), (uint8_t)r->n, (uint8_t)(r->q | (r->bridged ? 0x80 : 0)) };
        fwrite(h, 1, 7, f);
        fwrite(r->topic, 1, tl, f);
        fwrite(r->p, 1, r->n, f);
    }
    if (fclose(f) == 0) {
        remove(path);
        rename(tmp, path);
    }
    B->ret_dirty = false;
    B->ret_saved = mqx_now();
}

static void ret_load(void)
{
    char path[160];
    ret_path(path, sizeof path);
    FILE *f = fopen(path, "rb");
    if (!f) return;
    char magic[5];
    char *topic = mqx_alloc(MQX_TOPIC);
    if (fread(magic, 1, 5, f) == 5 && !memcmp(magic, "MQXR1", 5) && topic) {
        uint8_t h[7];
        while (fread(h, 1, 7, f) == 7) {
            uint16_t tl = (uint16_t)(h[0] << 8 | h[1]);
            uint32_t n = (uint32_t)h[2] << 24 | (uint32_t)h[3] << 16 | (uint32_t)h[4] << 8 | h[5];
            if (tl >= MQX_TOPIC || n > MQX_PKT_MAX) break;
            uint8_t *p = mqx_alloc(n ? n : 1);
            if (!p || fread(topic, 1, tl, f) != tl || fread(p, 1, n, f) != n) {
                mqx_free(p);
                break;
            }
            topic[tl] = 0;
            ret_put(topic, p, n, h[6] & 3, (h[6] & 0x80) != 0);
            mqx_free(p);
        }
    }
    mqx_free(topic);
    fclose(f);
    B->ret_dirty = false;
    aos_hal_log(MQX_TAG, "broker: %d retained messages from the card", B->nret);
}

/* ---- the bridge's rules ------------------------------------------------------------------ */

/* rest of 'topic' after 'pre', or NULL */
static const char *after(const char *topic, const char *pre)
{
    size_t n = strlen(pre);
    return strncmp(topic, pre, n) ? NULL : topic + n;
}

static bool rule_map(const mqx_rule_t *r, const char *topic, bool out, char *to, size_t tn)
{
    const char *rest = after(topic, out ? r->lpre : r->rpre);
    if (!rest) return false;
    if (r->pat[0] ? !mqx_match(r->pat, rest) : rest[0] != 0) return false;
    mqx_cat(to, tn, out ? r->rpre : r->lpre, rest, NULL);
    return true;
}

static uint32_t echo_key(const char *topic, const uint8_t *p, uint32_t n)
{
    return mqx_hash(topic, strlen(topic)) * 31u ^ mqx_hash(p, n);
}

static void bridge_out(const char *topic, const uint8_t *p, uint32_t n, int qos, bool retain)
{
    if (!B->br || !B->br_on) return;
    mqx_link_info_t li;
    mqx_link_info(B->br, &li);
    if (li.state != MQX_L_UP) return;     /* the retained ones go when it connects */
    char remote[MQX_TOPIC + MQX_PREFIX];
    aos_hal_mutex_lock(B->mx);
    for (int i = 0; i < B->nrules; i++) {
        const mqx_rule_t *r = &B->rules[i];
        if (r->dir == MQX_DIR_IN || !rule_map(r, topic, true, remote, sizeof remote)) continue;
        if (strlen(remote) >= MQX_TOPIC) continue;
        B->echo_i = (B->echo_i + 1) % ECHO_N;
        B->echo_h[B->echo_i] = echo_key(remote, p, n);
        B->echo_t[B->echo_i] = mqx_now();
        aos_hal_mutex_unlock(B->mx);
        if (mqx_link_publish(B->br, remote, p, n, qos < r->qos ? qos : r->qos, retain)) B->info.br_out++;
        aos_hal_mutex_lock(B->mx);
        break;      /* one rule per message, as mosquitto */
    }
    aos_hal_mutex_unlock(B->mx);
}

/* the link's thread: a message from the other broker */
static void bridge_rx(mqx_link_t *l, const char *topic, const uint8_t *p, uint32_t n, int qos, bool retain)
{
    (void)l;
    if (!B) return;
    char local[MQX_TOPIC + MQX_PREFIX];
    bool echo = false, ok = false;
    int rq = 0;
    uint32_t k = echo_key(topic, p, n), now = mqx_now();
    aos_hal_mutex_lock(B->mx);
    for (int i = 0; i < ECHO_N; i++) {
        if (B->echo_h[i] == k && B->echo_t[i] && (int32_t)(now - B->echo_t[i]) < ECHO_MS) {
            B->echo_t[i] = 0;
            echo = true;
            break;
        }
    }
    if (echo) {
        B->info.br_echo++;
    } else {
        for (int i = 0; i < B->nrules && !ok; i++) {
            const mqx_rule_t *r = &B->rules[i];
            if (r->dir == MQX_DIR_OUT) continue;
            ok = rule_map(r, topic, false, local, sizeof local);
            rq = r->qos;
        }
    }
    aos_hal_mutex_unlock(B->mx);
    if (echo || !ok || strlen(local) >= MQX_TOPIC) return;
    if (mqx_broker_publish(local, p, n, qos < rq ? qos : rq, retain, MQX_FROM_BRIDGE)) B->info.br_in++;
}

static void bridge_up(mqx_link_t *l)
{
    (void)l;
    if (B) B->br_up = true;     /* the broker's thread republishes the retained */
}

static void bridge_republish(void)
{
    int n = 0;
    for (int i = 0; i < B->nret; i++) {
        if (B->ret[i].bridged) continue;
        uint32_t before = B->info.br_out;
        bridge_out(B->ret[i].topic, B->ret[i].p, B->ret[i].n, B->ret[i].q, true);
        n += B->info.br_out != before;
    }
    if (n) aos_hal_log(MQX_TAG, "bridge: %d retained messages published on the other broker", n);
}

static void bridge_start(void)
{
    if (!B->br_on) return;
    if (!B->br) B->br = mqx_link_new("mqx_bridge");
    if (!B->br) return;
    char (*f)[MQX_TOPIC] = mqx_alloc(sizeof(char[MQX_TOPIC]) * MQX_RULES);
    uint8_t q[MQX_RULES];
    int nf = 0;
    if (!f) return;
    for (int i = 0; i < B->nrules; i++) {
        const mqx_rule_t *r = &B->rules[i];
        if (r->dir == MQX_DIR_OUT) continue;
        mqx_cat(f[nf], MQX_TOPIC, r->rpre, r->pat, NULL);
        q[nf++] = r->qos;
    }
    mqx_link_start(B->br, &B->br_srv, (const char (*)[MQX_TOPIC])f, q, nf, bridge_rx, bridge_up, NULL);
    mqx_free(f);
    snprintf(B->info.br_host, sizeof B->info.br_host, "%s:%d", B->br_srv.host, B->br_srv.port);
}

/* ---- routing ------------------------------------------------------------------------------- */

static void route(const char *topic, const uint8_t *p, uint32_t n, int qos, bool retain, int from)
{
    if (retain) ret_put(topic, p, n, qos, from == MQX_FROM_BRIDGE);
    B->info.rx++;
    for (int i = 0; i < CL_MAX; i++) {
        cl_t *c = &B->cl[i];
        if (!c->used || !c->connected) continue;
        int best = -1;
        for (int k = 0; k < c->nsubs; k++)
            if (c->subs[k].q > best && mqx_match(c->subs[k].f, topic)) best = c->subs[k].q;
        if (best >= 0) deliver(c, topic, p, n, qos < best ? qos : best, false);
    }
    if (s_tap) mqx_store_ingest(topic, p, n, qos, retain);
    if (from != MQX_FROM_BRIDGE) bridge_out(topic, p, n, qos, retain);
}

/* ---- clients ------------------------------------------------------------------------------ */

static void sess_save(cl_t *c)
{
    int slot = -1, old = -1;
    for (int i = 0; i < SESS_MAX; i++) {
        if (B->ss[i].used && !strcmp(B->ss[i].id, c->id)) {
            slot = i;
            break;
        }
        if (!B->ss[i].used && slot < 0) slot = i;
        if (B->ss[i].used && (old < 0 || (int32_t)(B->ss[i].gone_ms - B->ss[old].gone_ms) < 0)) old = i;
    }
    if (slot < 0) slot = old;
    sess_t *s = &B->ss[slot];
    if (s->used) subs_free(s->subs, s->nsubs);
    s->used = true;
    mqx_copy(s->id, sizeof s->id, c->id);
    s->subs = c->subs;
    s->nsubs = c->nsubs;
    s->scap = c->scap;
    s->gone_ms = mqx_now();
    c->subs = NULL;
    c->nsubs = c->scap = 0;
}

static void sess_drop(int i)
{
    subs_free(B->ss[i].subs, B->ss[i].nsubs);
    memset(&B->ss[i], 0, sizeof B->ss[i]);
}

static void cl_close(cl_t *c, bool will)
{
    if (!c->used) return;
    if (c->h > 0) aos_hal_tcp_close(c->h);
    c->h = 0;
    bool was = c->connected || c->id[0];
    c->connected = false;
    if (was && c->id[0]) aos_hal_log(MQX_TAG, "broker: %s (%s) gone%s", c->id, c->peer, will && c->has_will ? ", will" : "");
    char *wt = c->wt;
    uint8_t *wp = c->wp;
    uint32_t wn = c->wn;
    uint8_t wq = c->wq;
    /* a will is only for a session that was accepted */
    bool wr = c->will_retain, hw = c->has_will && will && c->since;
    c->wt = NULL;
    c->wp = NULL;
    if (c->id[0] && !c->clean && c->since) sess_save(c);
    subs_free(c->subs, c->nsubs);
    for (int i = 0; i < INF_MAX; i++) mqx_free(c->inf[i].pkt);
    mqx_free(c->rb);
    memset(c, 0, sizeof *c);
    if (hw && wt) route(wt, wp, wn, wq, wr, MQX_FROM_CLIENT);
    mqx_free(wt);
    mqx_free(wp);
}

static uint16_t rd16(const uint8_t *b)
{
    return (uint16_t)(b[0] << 8 | b[1]);
}

/* a string of the packet at *i, into out; false when it does not fit the packet */
static bool rd_str(const uint8_t *b, uint32_t n, uint32_t *i, char *out, size_t on, uint32_t *len)
{
    if (*i + 2 > n) return false;
    uint32_t l = rd16(b + *i);
    if (*i + 2 + l > n) return false;
    if (out) {
        uint32_t k = l < on - 1 ? l : (uint32_t)on - 1;
        memcpy(out, b + *i + 2, k);
        out[k] = 0;
    }
    if (len) *len = l;
    *i += 2 + l;
    return true;
}

static bool connack(cl_t *c, int sp, int rc)
{
    uint8_t b[4] = { 0x20, 2, (uint8_t)sp, (uint8_t)rc };
    return cl_send(c, b, 4);
}

static bool on_connect(cl_t *c, const uint8_t *b, uint32_t n)
{
    char proto[8];
    uint32_t i = 0;
    if (c->since) return false;     /* a second CONNECT */
    if (!rd_str(b, n, &i, proto, sizeof proto, NULL) || i + 4 > n) return false;
    uint8_t level = b[i], fl = b[i + 1];
    uint16_t ka = rd16(b + i + 2);
    i += 4;
    if (!((!strcmp(proto, "MQTT") && level == 4) || (!strcmp(proto, "MQIsdp") && level == 3))) {
        connack(c, 0, 1);
        return false;
    }
    if (fl & 1) return false;
    char id[MQX_CID], user[MQX_USER] = "", pass[MQX_PASS] = "";
    if (!rd_str(b, n, &i, id, sizeof id, NULL)) return false;
    bool clean = fl & 0x02;
    if (fl & 0x04) {
        char wt[MQX_TOPIC];
        uint32_t at, wl;
        if (!rd_str(b, n, &i, wt, sizeof wt, NULL)) return false;
        at = i;
        if (!rd_str(b, n, &i, NULL, 0, &wl)) return false;
        if (mqx_topic_ok(wt)) {
            c->wt = mqx_strdup(wt);
            c->wp = mqx_alloc(wl ? wl : 1);
            if (c->wt && c->wp) {
                memcpy(c->wp, b + at + 2, wl);
                c->wn = wl;
                c->wq = (uint8_t)((fl >> 3) & 3);
                if (c->wq > 1) c->wq = 1;
                c->will_retain = fl & 0x20;
                c->has_will = true;
            }
        }
    }
    if ((fl & 0x80) && !rd_str(b, n, &i, user, sizeof user, NULL)) return false;
    if ((fl & 0x40) && !rd_str(b, n, &i, pass, sizeof pass, NULL)) return false;
    if (!id[0]) {
        if (!clean) {
            connack(c, 0, 2);
            return false;
        }
        snprintf(id, sizeof id, "auto-%04x", (unsigned)(++B->auto_id & 0xFFFF));
    }
    if (B->user[0] && (strcmp(user, B->user) || strcmp(pass, B->pass))) {
        aos_hal_log(MQX_TAG, "broker: %s (%s) refused: user or password", id, c->peer);
        connack(c, 0, 4);
        B->info.refused++;
        return false;
    }
    /* the same id: the old connection goes */
    for (int k = 0; k < CL_MAX; k++) {
        cl_t *o = &B->cl[k];
        if (o != c && o->used && o->since && !strcmp(o->id, id)) {
            aos_hal_log(MQX_TAG, "broker: %s taken over by a new connection", id);
            cl_close(o, true);
        }
    }
    mqx_copy(c->id, sizeof c->id, id);
    mqx_copy(c->user, sizeof c->user, user);
    c->clean = clean;
    c->ka = ka;
    c->since = mqx_now();
    int sp = 0;
    for (int k = 0; k < SESS_MAX; k++) {
        if (!B->ss[k].used || strcmp(B->ss[k].id, id)) continue;
        if (!clean) {
            c->subs = B->ss[k].subs;
            c->nsubs = B->ss[k].nsubs;
            c->scap = B->ss[k].scap;
            B->ss[k].subs = NULL;
            B->ss[k].nsubs = 0;
            sp = 1;
        }
        sess_drop(k);
    }
    c->connected = true;
    aos_hal_log(MQX_TAG, "broker: %s connected from %s%s%s", id, c->peer, user[0] ? " as " : "", user);
    return connack(c, sp, 0);
}

static bool on_publish(cl_t *c, uint8_t h, const uint8_t *b, uint32_t n)
{
    int qos = (h >> 1) & 3;
    if (qos == 3) return false;
    char topic[MQX_TOPIC];
    uint32_t i = 0, tl;
    if (!rd_str(b, n, &i, topic, sizeof topic, &tl)) return false;
    if (tl >= MQX_TOPIC || !mqx_topic_ok(topic)) return false;
    uint16_t pid = 0;
    if (qos) {
        if (i + 2 > n) return false;
        pid = rd16(b + i);
        i += 2;
    }
    c->rx++;
    if (qos == 1) {
        uint8_t a[4] = { 0x40, 2, (uint8_t)(pid >> 8), (uint8_t)pid };
        if (!cl_send(c, a, 4)) return false;
    } else if (qos == 2) {
        uint8_t a[4] = { 0x50, 2, (uint8_t)(pid >> 8), (uint8_t)pid };
        if (!cl_send(c, a, 4)) return false;
        if (h & 0x08) return true;  /* a DUP of a QoS 2 we already have */
    }
    route(topic, b + i, n - i, qos > 1 ? 1 : qos, h & 1, MQX_FROM_CLIENT);
    return true;
}

static bool on_subscribe(cl_t *c, const uint8_t *b, uint32_t n)
{
    if (n < 2) return false;
    uint8_t a[4 + 64];
    int na = 0, idx[64], nidx = 0;
    uint32_t i = 2;
    while (i < n && na < 64) {
        char f[MQX_TOPIC];
        uint32_t fl;
        if (!rd_str(b, n, &i, f, sizeof f, &fl) || i >= n) return false;
        uint8_t q = b[i++] & 3;
        if (fl >= MQX_TOPIC || !mqx_filter_ok(f) || q == 3 ||
            !sub_add(&c->subs, &c->nsubs, &c->scap, f, q > 1 ? 1 : q)) {
            a[4 + na++] = 0x80;
            continue;
        }
        a[4 + na++] = q > 1 ? 1 : q;
        /* where it landed: subscribing only adds or updates in place */
        for (int k = 0; k < c->nsubs; k++)
            if (!strcmp(c->subs[k].f, f)) idx[nidx++] = k;
    }
    if (!na) return false;
    a[0] = 0x90;
    a[1] = (uint8_t)(2 + na);
    a[2] = b[0];
    a[3] = b[1];
    if (!cl_send(c, a, 4u + (uint32_t)na)) return false;
    /* the retained messages for what was just subscribed */
    for (int r = 0; r < B->nret && c->connected; r++) {
        int best = -1;
        for (int k = 0; k < nidx; k++) {
            const sub_t *s = &c->subs[idx[k]];
            if (s->q > best && mqx_match(s->f, B->ret[r].topic)) best = s->q;
        }
        if (best >= 0) deliver(c, B->ret[r].topic, B->ret[r].p, B->ret[r].n, B->ret[r].q < best ? B->ret[r].q : best, true);
    }
    return c->connected;
}

static bool on_unsubscribe(cl_t *c, const uint8_t *b, uint32_t n)
{
    if (n < 2) return false;
    uint32_t i = 2;
    while (i < n) {
        char f[MQX_TOPIC];
        if (!rd_str(b, n, &i, f, sizeof f, NULL)) return false;
        sub_del(c->subs, &c->nsubs, f);
    }
    uint8_t a[4] = { 0xB0, 2, b[0], b[1] };
    return cl_send(c, a, 4);
}

/* one packet; false: drop the client (with its will) */
static bool on_packet(cl_t *c, uint8_t h, const uint8_t *b, uint32_t n, bool *bye)
{
    uint8_t t = h >> 4;
    if (t != 1 && !c->since) return false;     /* nothing before CONNECT */
    switch (t) {
    case 1:  return on_connect(c, b, n);
    case 3:  return on_publish(c, h, b, n);
    case 4:  /* PUBACK */
        if (n >= 2) {
            uint16_t pid = rd16(b);
            for (int i = 0; i < INF_MAX; i++)
                if (c->inf[i].pkt && c->inf[i].pid == pid) {
                    mqx_free(c->inf[i].pkt);
                    memset(&c->inf[i], 0, sizeof c->inf[i]);
                }
        }
        return true;
    case 5:  /* PUBREC, PUBCOMP: we never send QoS 2 */
    case 7:
        return true;
    case 6: {   /* PUBREL */
        uint8_t a[4] = { 0x70, 2, n >= 2 ? b[0] : 0, n >= 2 ? b[1] : 0 };
        return cl_send(c, a, 4);
    }
    case 8:  return (h & 0x0F) == 2 && on_subscribe(c, b, n);
    case 10: return (h & 0x0F) == 2 && on_unsubscribe(c, b, n);
    case 12: {
        uint8_t a[2] = { 0xD0, 0 };
        return cl_send(c, a, 2);
    }
    case 14:
        c->has_will = false;
        *bye = true;
        return false;
    default:
        return false;
    }
}

/* reads what the client sent; true if anything came */
static bool cl_poll(cl_t *c)
{
    if (c->rcap - c->rlen < 1024) {
        uint32_t cap = c->rcap ? c->rcap * 2 : 2048;
        if (cap > MQX_PKT_MAX + 16) cap = MQX_PKT_MAX + 16;
        if (cap <= c->rcap) {
            aos_hal_log(MQX_TAG, "broker: %s sent a packet too big", c->id);
            cl_close(c, true);
            return true;
        }
        uint8_t *nb = mqx_alloc(cap);
        if (!nb) return false;
        if (c->rlen) memcpy(nb, c->rb, c->rlen);
        mqx_free(c->rb);
        c->rb = nb;
        c->rcap = cap;
    }
    uint32_t room = c->rcap - c->rlen;
    int r = aos_hal_tcp_recv(c->h, c->rb + c->rlen, (int)(room > 8192 ? 8192 : room), 0);
    if (r == 0) return false;
    if (r < 0) {
        cl_close(c, true);
        return true;
    }
    c->rlen += (uint32_t)r;
    c->last_rx = mqx_now();
    uint32_t off = 0;
    bool bye = false;
    while (c->used && c->rlen - off >= 2) {
        uint32_t rem;
        int k = mqx_get_len(c->rb + off + 1, c->rlen - off - 1, &rem);
        if (k < 0 || 1u + (uint32_t)k + rem > MQX_PKT_MAX) {
            cl_close(c, true);
            return true;
        }
        if (!k || c->rlen - off < 1u + (uint32_t)k + rem) break;
        if (!on_packet(c, c->rb[off], c->rb + off + 1 + k, rem, &bye) || (!c->connected && c->since)) {
            cl_close(c, !bye);
            return true;
        }
        off += 1u + (uint32_t)k + rem;
    }
    if (c->used && off) {
        memmove(c->rb, c->rb + off, c->rlen - off);
        c->rlen -= off;
    }
    return true;
}

static void accept_new(void)
{
    char peer[24];
    int h = aos_hal_tcp_accept(B->lh, 0, peer, sizeof peer);
    if (h == AOS_TCP_ERR_SLOTS) {
        B->info.refused++;
        aos_hal_log(MQX_TAG, "broker: a connection turned away: no free sockets");
        return;
    }
    if (h <= 0) return;
    cl_t *c = NULL;
    for (int i = 0; i < CL_MAX && !c; i++)
        if (!B->cl[i].used) c = &B->cl[i];
    if (!c || connected_count() >= B->max) {
        /* "server unavailable", the polite way to say full */
        uint8_t b[4] = { 0x20, 2, 0, 3 };
        aos_hal_tcp_send(h, b, 4, 200);
        aos_hal_tcp_close(h);
        B->info.refused++;
        aos_hal_log(MQX_TAG, "broker: %s turned away: %d clients already", peer, B->max);
        return;
    }
    memset(c, 0, sizeof *c);
    c->used = true;
    c->h = h;
    mqx_copy(c->peer, sizeof c->peer, peer);
    c->last_rx = mqx_now();
}

static void timers(uint32_t now)
{
    for (int i = 0; i < CL_MAX; i++) {
        cl_t *c = &B->cl[i];
        if (!c->used) continue;
        if (!c->since) {
            if ((int32_t)(now - c->last_rx) > HELLO_MS) cl_close(c, false);
            continue;
        }
        if (c->ka && (int32_t)(now - c->last_rx) > (int32_t)c->ka * 1500) {
            aos_hal_log(MQX_TAG, "broker: %s kept silent past its keepalive", c->id);
            cl_close(c, true);
            continue;
        }
        for (int k = 0; k < INF_MAX && c->connected; k++) {
            cinf_t *f = &c->inf[k];
            if (f->pkt && (int32_t)(now - f->sent) > RESEND_MS) {
                f->pkt[0] |= 0x08;
                f->sent = now;
                cl_send(c, f->pkt, f->len);
            }
        }
        if (!c->connected) cl_close(c, true);
    }
    for (int i = 0; i < SESS_MAX; i++)
        if (B->ss[i].used && (int32_t)(now - B->ss[i].gone_ms) > (int32_t)SESS_KEEP_MS) sess_drop(i);
}

static void stats(uint32_t now)
{
    if (now - B->sec_t >= 1000) {
        uint32_t dt = now - B->sec_t;
        B->sec_t = now;
        aos_hal_mutex_lock(B->mx);
        B->info.rx_s = (float)(B->info.rx - B->rx_prev) * 1000.0f / (float)dt;
        B->info.tx_s = (float)(B->info.tx - B->tx_prev) * 1000.0f / (float)dt;
        B->rx_prev = B->info.rx;
        B->tx_prev = B->info.tx;
        memmove(B->info.rate, B->info.rate + 1, sizeof(float) * (MQX_RATE_N - 1));
        B->info.rate[MQX_RATE_N - 1] = B->info.rx_s;
        aos_hal_mutex_unlock(B->mx);
    }
    if (now - B->view_t < 500) return;
    B->view_t = now;
    aos_hal_mutex_lock(B->mx);
    int n = 0, ns = 0;
    for (int i = 0; i < CL_MAX; i++) {
        cl_t *c = &B->cl[i];
        if (!c->used || !c->since) continue;
        mqx_bk_client_t *v = &B->view[n++];
        mqx_copy(v->id, sizeof v->id, c->id);
        mqx_copy(v->peer, sizeof v->peer, c->peer);
        mqx_copy(v->user, sizeof v->user, c->user);
        v->since_ms = c->since;
        v->keepalive = c->ka;
        v->nsubs = (uint16_t)c->nsubs;
        v->rx = c->rx;
        v->tx = c->tx;
        v->will = c->has_will;
        v->persistent = !c->clean;
        size_t o = 0;
        v->subs[0] = 0;
        for (int k = 0; k < c->nsubs && o + 8 < sizeof v->subs; k++)
            o += (size_t)snprintf(v->subs + o, sizeof v->subs - o, "%s%s", k ? ", " : "", c->subs[k].f);
    }
    for (int i = 0; i < SESS_MAX; i++) ns += B->ss[i].used;
    B->nview = n;
    B->info.nclients = n;
    B->info.sessions = ns;
    B->info.retained = B->nret;
    B->info.retained_bytes = B->ret_bytes;
    B->info.listening = B->lh > 0;
    if (B->br) mqx_link_info(B->br, &B->info.br);
    aos_hal_mutex_unlock(B->mx);
}

static void broker_main(void *arg)
{
    (void)arg;
    B->lh = 0;
    B->listen_retry = 0;
    B->sec_t = B->view_t = mqx_now();
    while (B->run) {
        uint32_t now = mqx_now();
        bool busy = false;
        if (B->lh <= 0 && now - B->listen_retry >= 5000) {
            B->listen_retry = now;
            B->lh = aos_hal_tcp_listen(B->port);
            if (B->lh > 0) {
                B->info.ecode = 0;
                aos_hal_log(MQX_TAG, "broker: listening on port %d", B->port);
            } else {
                B->info.ecode = B->lh == AOS_TCP_ERR_SLOTS ? 2 : 1;
                aos_hal_log(MQX_TAG, "broker: cannot listen on port %d (%d)", B->port, B->lh);
            }
        }
        if (B->lh > 0) accept_new();
        for (int i = 0; i < CL_MAX; i++)
            if (B->cl[i].used && cl_poll(&B->cl[i])) busy = true;
        for (int k = 0; k < 64; k++) {
            mqx_msg_t *m = mqx_queue_get(&B->in);
            if (!m) break;
            busy = true;
            route(m->topic, m->pay, m->plen, m->qos, m->retain, m->from);
            mqx_free(m);
        }
        if (B->br_up) {
            B->br_up = false;
            bridge_republish();
        }
        if (s_tap_dump) {
            s_tap_dump = false;
            for (int i = 0; i < B->nret; i++)
                mqx_store_ingest(B->ret[i].topic, B->ret[i].p, B->ret[i].n, B->ret[i].q, true);
        }
        now = mqx_now();
        timers(now);
        stats(now);
        if (B->ret_dirty && now - B->ret_saved > RET_SAVE_MS) ret_save();
        if (!busy) aos_hal_sleep_ms(5);
    }
    for (int i = 0; i < CL_MAX; i++) cl_close(&B->cl[i], false);
    if (B->lh > 0) aos_hal_tcp_close(B->lh);
    B->lh = 0;
    if (B->ret_dirty) ret_save();
    aos_hal_log(MQX_TAG, "broker: stopped");
    B->alive = false;
}

/* ---- the app's side ------------------------------------------------------------------------- */

static void take_cfg(const mqx_cfg_t *c)
{
    aos_hal_mutex_lock(B->mx);
    B->port = c->bk_port;
    B->max = c->bk_max;
    mqx_copy(B->user, sizeof B->user, c->bk_user);
    mqx_copy(B->pass, sizeof B->pass, c->bk_pass);
    B->br_on = c->br_on;
    mqx_br_server(c, &B->br_srv);
    memcpy(B->rules, c->rules, sizeof B->rules);
    B->nrules = c->nrules;
    B->info.port = c->bk_port;
    B->info.max = c->bk_max;
    B->info.br_on = c->br_on;
    aos_hal_mutex_unlock(B->mx);
}

static void thread_stop(void)
{
    if (!B || !B->alive) return;
    B->run = false;
    for (int i = 0; i < 200 && B->alive; i++) aos_hal_sleep_ms(30);
}

bool mqx_broker_start(const mqx_cfg_t *c)
{
    if (!B) {
        B = mqx_alloc(sizeof *B);
        if (!B) return false;
        B->mx = aos_hal_mutex_create();
        mqx_queue_init(&B->in, 2048);
        ret_load();
    }
    bool core_same = B->alive && B->port == c->bk_port && B->max == c->bk_max && !strcmp(B->user, c->bk_user) &&
                     !strcmp(B->pass, c->bk_pass);
    if (!core_same) thread_stop();
    take_cfg(c);
    if (!core_same) {
        B->run = true;
        B->alive = true;
        B->info.up_ms = mqx_now();
        if (!aos_hal_thread_start("mqx_broker", broker_main, NULL, STACK, 4)) {
            B->run = B->alive = false;
            return false;
        }
    }
    /* the bridge starts over on any change (its rules are its subscriptions), in its own thread */
    if (B->br_on) bridge_start();
    else {
        if (B->br) mqx_link_stop(B->br);
        B->info.br_host[0] = 0;
    }
    return true;
}

void mqx_broker_stop(void)
{
    if (!B) return;
    if (B->br) {
        mqx_link_free(B->br);
        B->br = NULL;
    }
    thread_stop();
    mqx_queue_clear(&B->in);
    B->info.on = false;
    B->info.listening = false;
    B->info.nclients = 0;
    B->nview = 0;
    memset(&B->info.br, 0, sizeof B->info.br);
}

bool mqx_broker_running(void)
{
    return B && B->alive;
}

bool mqx_broker_publish(const char *topic, const void *p, uint32_t n, int qos, bool retain, int from)
{
    if (!B || !B->alive || !mqx_topic_ok(topic)) return false;
    return mqx_queue_put(&B->in, mqx_msg_new(topic, p, n, qos > 1 ? 1 : qos, retain, from));
}

void mqx_broker_info(mqx_bk_info_t *out)
{
    if (!B) {
        memset(out, 0, sizeof *out);
        return;
    }
    aos_hal_mutex_lock(B->mx);
    *out = B->info;
    aos_hal_mutex_unlock(B->mx);
    out->on = B->alive;
    if (!out->on) out->listening = false;
}

int mqx_broker_clients(mqx_bk_client_t *out, int max)
{
    if (!B || !B->alive) return 0;
    aos_hal_mutex_lock(B->mx);
    int n = B->nview < max ? B->nview : max;
    memcpy(out, B->view, sizeof(mqx_bk_client_t) * (size_t)n);
    aos_hal_mutex_unlock(B->mx);
    return n;
}

void mqx_broker_free(void)
{
    if (!B) return;
    mqx_broker_stop();
    if (B->alive) return;       /* a thread that did not stop still reads it */
    for (int i = 0; i < SESS_MAX; i++)
        if (B->ss[i].used) sess_drop(i);
    while (B->nret) ret_del(B->nret - 1);
    mqx_free(B->tb);
    mqx_free(B);
    B = NULL;
}

void mqx_broker_tap(bool on)
{
    if (on && !s_tap) s_tap_dump = true;
    s_tap = on;
}
