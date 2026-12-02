/*
 * P4OS - Central MQTT: an MQTT client in a thread of its own. The explorer
 * has one for a broker of its choice and the bridge has one for the broker
 * on the other side; neither is the system's client (aos_mqtt.c), which
 * keeps its own connection and its own client id.
 *
 * It speaks 3.1.1 or 5 over the HAL's connection (aos_tls.c: a bare socket,
 * or TLS against the certificate bundle or a PEM from the card). Those
 * sockets are not among aos_hal_tcp_*'s ten slots, which the broker needs
 * for its clients.
 *
 * The thread's life: wait for the network, connect, CONNECT, wait for the
 * CONNACK, SUBSCRIBE to every filter in one packet, tell the owner (the
 * bridge republishes its retained messages then), and loop:
 *
 *     read what came (50 ms at most), cut it into packets, answer them
 *     send what is queued; QoS 1 and 2 wait for one of 8 slots in flight
 *     resend what was not acknowledged in 10 s, with DUP
 *     PINGREQ after half a keepalive of silence on our side; no PINGRESP
 *     within a keepalive (10 s at least) and the session is dead
 *
 * Anything wrong closes the connection and it starts over after 1, 2, 5,
 * 10 and then 30 s, except a refused user or client id, which waits until
 * it is started again with other settings.
 *
 * A packet bigger than MQX_PKT_MAX is skipped as it arrives, and counted.
 */
#include "mqx.h"

/* from the HAL's aos_tls.h, which is not included: it pulls in mbedtls's
 * headers. The struct is the HAL's; here it is only a pointer. */
typedef struct mqx_tls_s mqx_tls_t;
mqx_tls_t *aos_tls_new(void);
void aos_tls_free(mqx_tls_t *c);
int  aos_tls_open(mqx_tls_t *c, const char *host, int port, unsigned flags, int timeout_ms, char *why, size_t why_n);
int  aos_tls_open_trust(mqx_tls_t *c, const char *host, int port, unsigned flags, const char *ca_pem, size_t ca_len,
                        const char *name, int timeout_ms, char *why, size_t why_n);
bool aos_tls_send(mqx_tls_t *c, const void *buf, int len, int timeout_ms);
int  aos_tls_recv(mqx_tls_t *c, void *buf, int max, int timeout_ms);
#define TLS_ENCRYPT  0x01u
#define TLS_NODELAY  0x02u
#define TLS_TIMEOUT  (-2)

#define NF_MAX       (MQX_RULES + MQX_SUBS)
#define INFLIGHT     8
#define RESEND_MS    10000
#define CONNECT_MS   6000
#define STACK        (12 * 1024)    /* TLS's certificate check wants ~7 KB */

typedef struct {
    bool      used;
    uint8_t   qos, stage;           /* QoS 2: 0 waiting for PUBREC, 1 for PUBCOMP */
    uint16_t  pid;
    uint32_t  sent;
    uint8_t  *pkt;
    uint32_t  len;
} inflight_t;

struct mqx_link_s {
    char          name[12];
    void         *mx;
    mqx_server_t  s;
    char          f[NF_MAX][MQX_TOPIC];
    uint8_t       fq[NF_MAX];
    int           nf;
    mqx_link_rx_t rx;
    mqx_link_up_t up;
    void         *user;
    volatile bool run, alive;
    /* new settings for a thread that is running: it takes them between sessions */
    volatile bool restart;
    mqx_server_t  ns;
    char          nf_f[NF_MAX][MQX_TOPIC];
    uint8_t       nf_q[NF_MAX];
    int           nnf;
    mqx_link_rx_t nrx;
    mqx_link_up_t nup;
    void         *nuser;
    mqx_queue_t   q;
    mqx_msg_t    *held;             /* taken from the queue, waiting for a slot */
    mqx_link_info_t info;           /* under mx */
    /* the thread's own */
    mqx_tls_t    *c;
    uint8_t      *rb;
    uint32_t      rlen, rcap, skip;
    uint8_t      *tb;
    uint32_t      tcap;
    uint16_t      pid;
    inflight_t    inf[INFLIGHT];
    uint32_t      last_tx, last_rx, ping_at;
    bool          connack;
    int           connack_rc;
};

/* going on with this session: neither stopped nor told to start over */
#define GO(l) ((l)->run && !(l)->restart)

/* ---- the state the screen reads ------------------------------------------------------------- */

static void set_state(mqx_link_t *l, int st, int ecode, int earg, const char *detail)
{
    aos_hal_mutex_lock(l->mx);
    l->info.state = st;
    if (ecode >= 0) {
        l->info.ecode = ecode;
        l->info.earg = earg;
        mqx_copy(l->info.detail, sizeof l->info.detail, detail ? detail : "");
    }
    aos_hal_mutex_unlock(l->mx);
}

void mqx_link_info(mqx_link_t *l, mqx_link_info_t *out)
{
    if (!l) {
        memset(out, 0, sizeof *out);
        return;
    }
    aos_hal_mutex_lock(l->mx);
    *out = l->info;
    out->pending = (uint32_t)l->q.n;
    for (int i = 0; i < INFLIGHT; i++) out->pending += l->inf[i].used;
    aos_hal_mutex_unlock(l->mx);
}

void *mqx_link_user(mqx_link_t *l)
{
    return l->user;
}

/* ---- the wire ------------------------------------------------------------------------------- */

static bool tx_room(mqx_link_t *l, uint32_t n)
{
    if (n <= l->tcap) return true;
    uint32_t cap = n < 1024 ? 1024 : n + 256;
    uint8_t *b = mqx_alloc(cap);
    if (!b) return false;
    mqx_free(l->tb);
    l->tb = b;
    l->tcap = cap;
    return true;
}

static bool send_raw(mqx_link_t *l, const void *p, uint32_t n)
{
    if (!l->c || !aos_tls_send(l->c, p, (int)n, 5000)) return false;
    l->last_tx = mqx_now();
    return true;
}

/* header + remaining length in front of a body built at tb + 5 */
static bool send_pkt(mqx_link_t *l, uint8_t type, uint32_t body)
{
    uint8_t h[5];
    h[0] = type;
    int k = mqx_put_len(h + 1, body);
    uint8_t *start = l->tb + 5 - 1 - k;
    memcpy(start, h, (size_t)k + 1);
    return send_raw(l, start, body + 1 + (uint32_t)k);
}

static bool send_short(mqx_link_t *l, uint8_t type, uint16_t pid)
{
    uint8_t b[4] = { type, 2, (uint8_t)(pid >> 8), (uint8_t)pid };
    return send_raw(l, b, 4);
}

static uint16_t next_pid(mqx_link_t *l)
{
    for (;;) {
        l->pid = (uint16_t)(l->pid + 1);
        if (!l->pid) continue;
        bool used = false;
        for (int i = 0; i < INFLIGHT; i++)
            if (l->inf[i].used && l->inf[i].pid == l->pid) used = true;
        if (!used) return l->pid;
    }
}

static bool send_connect(mqx_link_t *l)
{
    const mqx_server_t *s = &l->s;
    uint16_t cl = (uint16_t)strlen(s->cid), ul = (uint16_t)strlen(s->user), pl = (uint16_t)strlen(s->pass);
    bool v5 = s->ver == 5;
    if (!tx_room(l, 64u + cl + ul + pl)) return false;
    uint8_t *b = l->tb + 5, *p = b;
    p = mqx_put_str(p, "MQTT", 4);
    *p++ = v5 ? 5 : 4;
    uint8_t fl = 0x02;                          /* clean session / clean start */
    if (ul) fl |= 0x80;
    if (ul && pl) fl |= 0x40;
    *p++ = fl;
    *p++ = (uint8_t)(s->keepalive >> 8);
    *p++ = (uint8_t)s->keepalive;
    if (v5) *p++ = 0;                           /* no properties */
    p = mqx_put_str(p, s->cid, cl);
    if (ul) p = mqx_put_str(p, s->user, ul);
    if (ul && pl) p = mqx_put_str(p, s->pass, pl);
    return send_pkt(l, 0x10, (uint32_t)(p - b));
}

static bool send_subscribe(mqx_link_t *l)
{
    if (!l->nf) return true;
    bool v5 = l->s.ver == 5;
    uint32_t n = 8;
    for (int i = 0; i < l->nf; i++) n += 3u + (uint32_t)strlen(l->f[i]);
    if (!tx_room(l, n)) return false;
    uint8_t *b = l->tb + 5, *p = b;
    uint16_t pid = next_pid(l);
    *p++ = (uint8_t)(pid >> 8);
    *p++ = (uint8_t)pid;
    if (v5) *p++ = 0;
    for (int i = 0; i < l->nf; i++) {
        p = mqx_put_str(p, l->f[i], (uint16_t)strlen(l->f[i]));
        *p++ = l->fq[i] > 1 ? 1 : l->fq[i];
    }
    return send_pkt(l, 0x82, (uint32_t)(p - b));
}

/* a PUBLISH, into its own block (it may wait for its acknowledgement) */
static uint8_t *build_publish(mqx_link_t *l, const mqx_msg_t *m, uint16_t pid, uint32_t *len)
{
    uint16_t tl = (uint16_t)strlen(m->topic);
    uint32_t body = 2u + tl + (m->qos ? 2u : 0u) + (l->s.ver == 5 ? 1u : 0u) + m->plen;
    uint8_t *pk = mqx_alloc(body + 5);
    if (!pk) return NULL;
    uint8_t *p = pk;
    *p++ = (uint8_t)(0x30 | (m->qos << 1) | (m->retain ? 1 : 0));
    p += mqx_put_len(p, body);
    p = mqx_put_str(p, m->topic, tl);
    if (m->qos) {
        *p++ = (uint8_t)(pid >> 8);
        *p++ = (uint8_t)pid;
    }
    if (l->s.ver == 5) *p++ = 0;
    if (m->plen) memcpy(p, m->pay, m->plen);
    p += m->plen;
    *len = (uint32_t)(p - pk);
    return pk;
}

/* ---- what comes in --------------------------------------------------------------------------- */

static void inflight_done(mqx_link_t *l, uint16_t pid)
{
    for (int i = 0; i < INFLIGHT; i++) {
        if (l->inf[i].used && l->inf[i].pid == pid) {
            mqx_free(l->inf[i].pkt);
            memset(&l->inf[i], 0, sizeof l->inf[i]);
        }
    }
}

/* v5 properties: their length and, when asked, a string one (the reason) */
static int props(const uint8_t *p, uint32_t avail, uint32_t *plen)
{
    int k = mqx_get_len(p, avail, plen);
    if (k <= 0 || *plen > avail - (uint32_t)k) return -1;
    return k;
}

static void reason_string(const uint8_t *p, uint32_t n, char *out, size_t on)
{
    /* walk the properties looking for 0x1F, the reason string */
    uint32_t i = 0;
    while (i < n) {
        uint8_t id = p[i++];
        uint32_t len = 0;
        switch (id) {
        case 0x01: case 0x17: case 0x19: case 0x24: case 0x25: case 0x28: case 0x29: case 0x2A:
            len = 1; break;
        case 0x13: case 0x21: case 0x22: case 0x23:
            len = 2; break;
        case 0x02: case 0x11: case 0x18: case 0x27:
            len = 4; break;
        case 0x0B: {
            uint32_t v;
            int k = mqx_get_len(p + i, n - i, &v);
            len = k > 0 ? (uint32_t)k : n;
            break;
        }
        case 0x26:      /* user property: two strings */
            if (i + 2 > n) return;
            len = 2u + ((uint32_t)p[i] << 8 | p[i + 1]);
            if (i + len + 2 > n) return;
            len += 2u + ((uint32_t)p[i + len] << 8 | p[i + len + 1]);
            break;
        case 0x16: case 0x09:   /* binary */
        default:        /* the strings: 0x03 0x08 0x12 0x15 0x1A 0x1C 0x1F */
            if (i + 2 > n) return;
            len = 2u + ((uint32_t)p[i] << 8 | p[i + 1]);
            if (id == 0x1F && i + len <= n) {
                uint32_t sl = len - 2;
                if (sl >= on) sl = (uint32_t)on - 1;
                memcpy(out, p + i + 2, sl);
                out[sl] = 0;
            }
            break;
        }
        i += len;
    }
}

static void on_publish(mqx_link_t *l, uint8_t h, uint8_t *b, uint32_t n)
{
    int qos = (h >> 1) & 3;
    if (n < 2) return;
    uint32_t tl = (uint32_t)b[0] << 8 | b[1];
    uint32_t i = 2 + tl;
    uint16_t pid = 0;
    if (i > n) return;
    if (qos) {
        if (i + 2 > n) return;
        pid = (uint16_t)(b[i] << 8 | b[i + 1]);
        i += 2;
    }
    if (l->s.ver == 5) {
        uint32_t pl;
        int k = props(b + i, n - i, &pl);
        if (k < 0) return;
        i += (uint32_t)k + pl;
    }
    char topic[MQX_TOPIC];
    uint32_t keep = tl < MQX_TOPIC - 1 ? tl : MQX_TOPIC - 1;
    memcpy(topic, b + 2, keep);
    topic[keep] = 0;
    if (qos == 1) send_short(l, 0x40, pid);
    else if (qos == 2) send_short(l, 0x50, pid);
    aos_hal_mutex_lock(l->mx);
    l->info.rx++;
    aos_hal_mutex_unlock(l->mx);
    if (l->rx && topic[0]) l->rx(l, topic, b + i, n - i, qos, (h & 1) != 0);
}

/* one packet; false: the session is over */
static bool on_packet(mqx_link_t *l, uint8_t h, uint8_t *b, uint32_t n)
{
    uint8_t t = h >> 4;
    uint16_t pid = n >= 2 ? (uint16_t)(b[0] << 8 | b[1]) : 0;
    switch (t) {
    case 2:     /* CONNACK */
        if (n < 2) return false;
        l->connack = true;
        l->connack_rc = b[1];
        if (l->s.ver == 5 && n > 2) {
            uint32_t pl;
            int k = props(b + 2, n - 2, &pl);
            if (k > 0) {
                char why[96] = "";
                reason_string(b + 2 + k, pl, why, sizeof why);
                if (why[0]) set_state(l, l->info.state, l->info.ecode, l->info.earg, why);
            }
        }
        return true;
    case 3:
        on_publish(l, h, b, n);
        return true;
    case 4:     /* PUBACK */
    case 7:     /* PUBCOMP */
        inflight_done(l, pid);
        return true;
    case 5:     /* PUBREC: on to PUBREL */
        for (int i = 0; i < INFLIGHT; i++)
            if (l->inf[i].used && l->inf[i].pid == pid) {
                l->inf[i].stage = 1;
                l->inf[i].sent = mqx_now();
            }
        return send_short(l, 0x62, pid);
    case 6:     /* PUBREL of a QoS 2 that came in */
        return send_short(l, 0x70, pid);
    case 9: {   /* SUBACK */
        uint32_t i = 2;
        if (l->s.ver == 5 && n > 2) {
            uint32_t pl;
            int k = props(b + 2, n - 2, &pl);
            if (k < 0) return true;
            i += (uint32_t)k + pl;
        }
        uint32_t bad = 0;
        for (; i < n; i++)
            if (b[i] >= 0x80) bad++;
        aos_hal_mutex_lock(l->mx);
        l->info.subs_refused = bad;
        aos_hal_mutex_unlock(l->mx);
        return true;
    }
    case 11:    /* UNSUBACK */
        return true;
    case 13:    /* PINGRESP */
        if (l->ping_at) {
            aos_hal_mutex_lock(l->mx);
            l->info.ping_ms = (int32_t)(mqx_now() - l->ping_at);
            aos_hal_mutex_unlock(l->mx);
        }
        l->ping_at = 0;
        return true;
    case 14: {  /* DISCONNECT, from a v5 server */
        char why[96] = "";
        int rc = n ? b[0] : 0;
        if (n > 1) {
            uint32_t pl;
            int k = props(b + 1, n - 1, &pl);
            if (k > 0) reason_string(b + 1 + k, pl, why, sizeof why);
        }
        set_state(l, l->info.state, MQX_E_SERVER, rc, why);
        return false;
    }
    default:
        set_state(l, l->info.state, MQX_E_PROTO, t, "");
        return false;
    }
}

/* reads for up to ms and handles every whole packet; false: the session is over */
static bool pump(mqx_link_t *l, int ms)
{
    if (l->rcap - l->rlen < 2048) {
        uint32_t cap = l->rcap ? l->rcap * 2 : 8192;
        if (cap > MQX_PKT_MAX + 16) cap = MQX_PKT_MAX + 16;
        if (cap > l->rcap) {
            uint8_t *nb = mqx_alloc(cap);
            if (!nb) return false;
            if (l->rlen) memcpy(nb, l->rb, l->rlen);
            mqx_free(l->rb);
            l->rb = nb;
            l->rcap = cap;
        }
    }
    uint32_t room = l->rcap - l->rlen;
    if (!room) return false;
    int r = aos_tls_recv(l->c, l->rb + l->rlen, (int)(room > 16384 ? 16384 : room), ms);
    if (r == TLS_TIMEOUT) return true;
    if (r <= 0) {
        set_state(l, l->info.state, MQX_E_CLOSED, 0, "");
        return false;
    }
    l->last_rx = mqx_now();
    uint32_t got = (uint32_t)r;
    if (l->skip) {
        uint32_t k = got < l->skip ? got : l->skip;
        l->skip -= k;
        memmove(l->rb + l->rlen, l->rb + l->rlen + k, got - k);
        got -= k;
    }
    l->rlen += got;
    uint32_t off = 0;
    while (l->rlen - off >= 2) {
        uint32_t rem;
        int k = mqx_get_len(l->rb + off + 1, l->rlen - off - 1, &rem);
        if (k < 0) {
            set_state(l, l->info.state, MQX_E_PROTO, 0, "");
            return false;
        }
        if (!k) break;
        uint32_t whole = 1u + (uint32_t)k + rem;
        if (whole > MQX_PKT_MAX) {
            /* too big to keep: skip it as it comes */
            uint32_t have = l->rlen - off;
            l->skip = whole - have;
            off = l->rlen;
            break;
        }
        if (l->rlen - off < whole) break;
        if (!on_packet(l, l->rb[off], l->rb + off + 1 + k, rem)) return false;
        off += whole;
    }
    if (off) {
        memmove(l->rb, l->rb + off, l->rlen - off);
        l->rlen -= off;
    }
    return true;
}

/* ---- what goes out ------------------------------------------------------------------------- */

static bool send_queued(mqx_link_t *l)
{
    for (int budget = 32; budget > 0; budget--) {
        mqx_msg_t *m = l->held ? l->held : mqx_queue_get(&l->q);
        l->held = NULL;
        if (!m) return true;
        int slot = -1;
        if (m->qos) {
            for (int i = 0; i < INFLIGHT && slot < 0; i++)
                if (!l->inf[i].used) slot = i;
            if (slot < 0) {
                l->held = m;
                return true;
            }
        }
        uint16_t pid = m->qos ? next_pid(l) : 0;
        uint32_t len;
        uint8_t *pk = build_publish(l, m, pid, &len);
        mqx_free(m);
        if (!pk) continue;
        bool ok = send_raw(l, pk, len);
        if (ok) {
            aos_hal_mutex_lock(l->mx);
            l->info.tx++;
            aos_hal_mutex_unlock(l->mx);
        }
        if (slot >= 0) {
            inflight_t *f = &l->inf[slot];
            f->used = true;
            f->qos = (uint8_t)(pk[0] >> 1 & 3);
            f->stage = 0;
            f->pid = pid;
            f->sent = mqx_now();
            f->pkt = pk;
            f->len = len;
        } else {
            mqx_free(pk);
        }
        if (!ok) {
            set_state(l, l->info.state, MQX_E_CLOSED, 0, "");
            return false;
        }
    }
    return true;
}

static bool resend(mqx_link_t *l, bool all)
{
    uint32_t now = mqx_now();
    for (int i = 0; i < INFLIGHT; i++) {
        inflight_t *f = &l->inf[i];
        if (!f->used || (!all && now - f->sent < RESEND_MS)) continue;
        f->sent = now;
        if (f->stage) {
            if (!send_short(l, 0x62, f->pid)) return false;
        } else {
            f->pkt[0] |= 0x08;      /* DUP */
            if (!send_raw(l, f->pkt, f->len)) return false;
        }
    }
    return true;
}

/* ---- the session ---------------------------------------------------------------------------- */

static bool sleep_run(mqx_link_t *l, uint32_t ms)
{
    for (uint32_t t = 0; t < ms && GO(l); t += 100) aos_hal_sleep_ms(100);
    return GO(l);
}

static char *read_ca(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    char *b = mqx_alloc(64 * 1024);
    size_t n = b ? fread(b, 1, 64 * 1024 - 1, f) : 0;
    fclose(f);
    if (!n) {
        mqx_free(b);
        return NULL;
    }
    b[n] = 0;
    *len = n + 1;
    return b;
}

static void closeconn(mqx_link_t *l)
{
    if (l->c) aos_tls_free(l->c);
    l->c = NULL;
    l->rlen = 0;
    l->skip = 0;
}

enum { S_DROPPED, S_REFUSED, S_STOPPED };

static int session(mqx_link_t *l)
{
    const mqx_server_t *s = &l->s;
    char why[112] = "";
    l->c = aos_tls_new();
    if (!l->c) return S_DROPPED;
    unsigned flags = (s->tls ? TLS_ENCRYPT : 0) | TLS_NODELAY;
    int rc;
    if (s->tls && s->ca[0]) {
        size_t cl = 0;
        char *ca = read_ca(s->ca, &cl);
        if (!ca) {
            set_state(l, MQX_L_ERROR, MQX_E_CA, 0, s->ca);
            closeconn(l);
            return S_DROPPED;
        }
        rc = aos_tls_open_trust(l->c, s->host, s->port, flags, ca, cl, NULL, CONNECT_MS, why, sizeof why);
        mqx_free(ca);
    } else {
        rc = aos_tls_open(l->c, s->host, s->port, flags, CONNECT_MS, why, sizeof why);
    }
    if (rc != 0) {
        int e = rc == AOS_HTTP_ERR_DNS ? MQX_E_DNS : rc == AOS_HTTP_ERR_SIN_HORA ? MQX_E_NOTIME
              : rc == AOS_HTTP_ERR_TLS ? MQX_E_TLS : MQX_E_CONNECT;
        set_state(l, MQX_L_ERROR, e, rc, why);
        aos_tls_free(l->c);
        l->c = NULL;
        return S_DROPPED;
    }
    l->connack = false;
    if (!send_connect(l)) {
        set_state(l, MQX_L_ERROR, MQX_E_CLOSED, 0, "");
        closeconn(l);
        return S_DROPPED;
    }
    uint32_t t0 = mqx_now();
    while (!l->connack && GO(l)) {
        if (!pump(l, 100)) {
            closeconn(l);
            return S_DROPPED;
        }
        if (mqx_now() - t0 > CONNECT_MS) {
            set_state(l, MQX_L_ERROR, MQX_E_TIMEOUT, 0, "");
            closeconn(l);
            return S_DROPPED;
        }
    }
    if (!GO(l)) {
        closeconn(l);
        return S_STOPPED;
    }
    if (l->connack_rc) {
        int r = l->connack_rc, e;
        /* 3.1.1's codes, then 5's */
        if (r == 4 || r == 5 || r == 0x86 || r == 0x87 || r == 0x8C) e = MQX_E_AUTH;
        else if (r == 2 || r == 0x85) e = MQX_E_ID;
        else if (r == 1 || r == 0x84) e = MQX_E_VERSION;
        else e = MQX_E_REFUSED;
        aos_hal_mutex_lock(l->mx);
        char keep[112];
        mqx_copy(keep, sizeof keep, l->info.detail);
        aos_hal_mutex_unlock(l->mx);
        set_state(l, e == MQX_E_AUTH || e == MQX_E_ID ? MQX_L_REFUSED : MQX_L_ERROR, e, r, keep);
        closeconn(l);
        return e == MQX_E_AUTH || e == MQX_E_ID ? S_REFUSED : S_DROPPED;
    }
    aos_hal_mutex_lock(l->mx);
    l->info.state = MQX_L_UP;
    l->info.ecode = MQX_E_NONE;
    l->info.detail[0] = 0;
    l->info.since_ms = mqx_now();
    l->info.connects++;
    l->info.v5 = s->ver == 5;
    l->info.ping_ms = -1;
    aos_hal_mutex_unlock(l->mx);
    aos_hal_log(MQX_TAG, "%s: connected to %s:%d%s%s", l->name, s->host, s->port, s->tls ? " (TLS)" : "",
                s->ver == 5 ? " v5" : "");
    if (!send_subscribe(l) || !resend(l, true)) {
        closeconn(l);
        return S_DROPPED;
    }
    if (l->up) l->up(l);
    l->ping_at = 0;
    l->last_rx = mqx_now();
    uint32_t ka = (uint32_t)s->keepalive * 1000u;
    while (GO(l)) {
        if (!pump(l, 50) || !send_queued(l) || !resend(l, false)) {
            closeconn(l);
            return S_DROPPED;
        }
        uint32_t now = mqx_now();
        if (ka) {
            if (!l->ping_at && now - l->last_tx >= ka / 2) {
                uint8_t ping[2] = { 0xC0, 0 };
                if (!send_raw(l, ping, 2)) {
                    closeconn(l);
                    return S_DROPPED;
                }
                l->ping_at = now;
            }
            if (l->ping_at && now - l->ping_at > (ka > 10000 ? ka : 10000)) {
                set_state(l, MQX_L_ERROR, MQX_E_PING, 0, "");
                closeconn(l);
                return S_DROPPED;
            }
        }
    }
    uint8_t bye[2] = { 0xE0, 0 };
    send_raw(l, bye, 2);
    closeconn(l);
    return S_STOPPED;
}

static bool host_is_local(const char *h)
{
    return !strcmp(h, "127.0.0.1") || !strcmp(h, "localhost");
}

/* the settings mqx_link_start() left, into the ones in use */
static void take_next(mqx_link_t *l)
{
    aos_hal_mutex_lock(l->mx);
    l->s = l->ns;
    memcpy(l->f, l->nf_f, sizeof l->f);
    memcpy(l->fq, l->nf_q, sizeof l->fq);
    l->nf = l->nnf;
    l->rx = l->nrx;
    l->up = l->nup;
    l->user = l->nuser;
    l->restart = false;
    aos_hal_mutex_unlock(l->mx);
}

static void link_main(void *arg)
{
    mqx_link_t *l = arg;
    static const uint16_t BACKOFF[] = { 1, 2, 5, 10, 30 };
    int bi = 0;
    while (l->run) {
        if (l->restart) {
            take_next(l);
            bi = 0;
        }
        if (!l->s.host[0]) {
            set_state(l, MQX_L_ERROR, MQX_E_NOHOST, 0, "");
            sleep_run(l, 500);
            continue;
        }
        if (aos_hal_net_state() != AOS_NET_CONNECTED && !host_is_local(l->s.host)) {
            set_state(l, MQX_L_NONET, -1, 0, NULL);
            sleep_run(l, 500);
            continue;
        }
        set_state(l, MQX_L_CONNECTING, -1, 0, NULL);
        uint32_t t0 = mqx_now();
        int r = session(l);
        if (!l->run) break;
        if (r == S_STOPPED) continue;       /* other settings: start over at once */
        bool was_up = l->info.connects && l->info.state == MQX_L_UP;
        if (was_up) {
            aos_hal_mutex_lock(l->mx);
            l->info.drops++;
            l->info.state = MQX_L_ERROR;
            aos_hal_mutex_unlock(l->mx);
            aos_hal_log(MQX_TAG, "%s: connection lost (%d)", l->name, l->info.ecode);
        }
        if (r == S_REFUSED) {
            aos_hal_log(MQX_TAG, "%s: refused (%d), waiting for other settings", l->name, l->info.earg);
            while (GO(l)) aos_hal_sleep_ms(100);
            continue;
        }
        if (mqx_now() - t0 > 30000) bi = 0;
        sleep_run(l, BACKOFF[bi] * 1000u);
        if (bi < 4) bi++;
    }
    closeconn(l);
    for (int i = 0; i < INFLIGHT; i++) {
        mqx_free(l->inf[i].pkt);
        memset(&l->inf[i], 0, sizeof l->inf[i]);
    }
    mqx_free(l->held);
    l->held = NULL;
    set_state(l, MQX_L_OFF, -1, 0, NULL);
    l->alive = false;
}

/* ---- the owner's side ----------------------------------------------------------------------- */

mqx_link_t *mqx_link_new(const char *name)
{
    mqx_link_t *l = mqx_alloc(sizeof *l);
    if (!l) return NULL;
    mqx_copy(l->name, sizeof l->name, name);
    l->mx = aos_hal_mutex_create();
    mqx_queue_init(&l->q, 256);
    return l;
}

void mqx_link_stop(mqx_link_t *l)
{
    if (!l) return;
    l->run = false;
    /* a connect and a TLS handshake (6 s each) cannot be cut short; the
     * loader unloads the .so after destroy(), so this waits them out */
    for (int i = 0; i < 280 && l->alive; i++) aos_hal_sleep_ms(50);
    if (l->alive) aos_hal_log(MQX_TAG, "%s: the thread did not stop in time", l->name);
    mqx_queue_clear(&l->q);
}

bool mqx_link_start(mqx_link_t *l, const mqx_server_t *s, const char filters[][MQX_TOPIC], const uint8_t *qos,
                    int nf, mqx_link_rx_t rx, mqx_link_up_t up, void *user)
{
    if (!l) return false;
    aos_hal_mutex_lock(l->mx);
    l->ns = *s;
    l->nnf = 0;
    for (int i = 0; i < nf && l->nnf < NF_MAX; i++) {
        if (!mqx_filter_ok(filters[i])) continue;
        bool dup = false;
        for (int j = 0; j < l->nnf; j++)
            if (!strcmp(l->nf_f[j], filters[i])) {
                dup = true;
                if (qos && qos[i] > l->nf_q[j]) l->nf_q[j] = qos[i];
            }
        if (dup) continue;
        mqx_copy(l->nf_f[l->nnf], MQX_TOPIC, filters[i]);
        l->nf_q[l->nnf++] = qos ? qos[i] : 0;
    }
    l->nrx = rx;
    l->nup = up;
    l->nuser = user;
    memset(&l->info, 0, sizeof l->info);
    l->info.state = MQX_L_CONNECTING;
    l->info.ping_ms = -1;
    aos_hal_mutex_unlock(l->mx);
    if (l->alive && l->run) {
        /* the thread is there (maybe in the middle of a connect): it starts over with these */
        l->restart = true;
        return true;
    }
    if (l->alive) return false;     /* stopping and not gone yet */
    take_next(l);
    l->run = true;
    l->alive = true;
    if (!aos_hal_thread_start(l->name, link_main, l, STACK, 3)) {
        l->run = l->alive = false;
        return false;
    }
    return true;
}

bool mqx_link_running(mqx_link_t *l)
{
    return l && l->alive;
}

void mqx_link_free(mqx_link_t *l)
{
    if (!l) return;
    mqx_link_stop(l);
    if (l->alive) return;   /* leak it rather than free memory a thread still reads */
    mqx_free(l->rb);
    mqx_free(l->tb);
    mqx_free(l);
}

bool mqx_link_publish(mqx_link_t *l, const char *topic, const void *p, uint32_t n, int qos, bool retain)
{
    if (!l || !l->alive) return false;
    return mqx_queue_put(&l->q, mqx_msg_new(topic, p, n, qos, retain, MQX_FROM_APP));
}

const char *mqx_link_state_text(int st)
{
    switch (st) {
    case MQX_L_NONET:      return _("Esperando la red");
    case MQX_L_CONNECTING: return _("Conectando");
    case MQX_L_UP:         return _("Conectado");
    case MQX_L_REFUSED:    return _("Rechazado");
    case MQX_L_ERROR:      return _("Sin conexión");
    default:               return _("Apagado");
    }
}

void mqx_link_err_text(const mqx_link_info_t *i, char *out, size_t n)
{
    const char *d = i->detail;
    switch (i->ecode) {
    case MQX_E_NONE:    mqx_copy(out, n, ""); break;
    case MQX_E_DNS:     snprintf(out, n, "%s", _("No se encontró el servidor")); break;
    case MQX_E_CONNECT: snprintf(out, n, "%s", _("El servidor no contesta en ese puerto")); break;
    case MQX_E_TLS:     snprintf(out, n, "%s: %s", _("Falló el TLS"), d); break;
    case MQX_E_NOTIME:  snprintf(out, n, "%s", _("Sin hora todavía: el certificado no se puede revisar")); break;
    case MQX_E_CA:      snprintf(out, n, "%s: %s", _("No se pudo leer el certificado"), d); break;
    case MQX_E_PROTO:   snprintf(out, n, "%s", _("El servidor no habla MQTT")); break;
    case MQX_E_TIMEOUT: snprintf(out, n, "%s", _("El servidor no contestó el CONNECT")); break;
    case MQX_E_CLOSED:  snprintf(out, n, "%s", _("El servidor cortó la conexión")); break;
    case MQX_E_AUTH:    snprintf(out, n, "%s", _("Usuario o contraseña rechazados")); break;
    case MQX_E_ID:      snprintf(out, n, "%s", _("El servidor rechazó el ID de cliente")); break;
    case MQX_E_VERSION: snprintf(out, n, "%s", _("El servidor no acepta esa versión de MQTT")); break;
    case MQX_E_REFUSED: snprintf(out, n, _("El servidor rechazó la conexión (%d)"), i->earg); break;
    case MQX_E_SERVER:
        if (d[0]) snprintf(out, n, "%s: %s", _("El servidor desconectó"), d);
        else snprintf(out, n, _("El servidor desconectó (%d)"), i->earg);
        break;
    case MQX_E_NOHOST:  snprintf(out, n, "%s", _("Falta la dirección del servidor")); break;
    case MQX_E_PING:    snprintf(out, n, "%s", _("El servidor dejó de contestar")); break;
    default:            mqx_copy(out, n, "?");
    }
}
