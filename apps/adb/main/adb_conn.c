/*
 * P4OS - ADB: the ADB connection (adb.h).
 *
 * ADB's messages are a 24-byte header (command, two arguments, the
 * payload's length and sum, the command's complement) and a payload. The
 * host says CNXN with the most it takes in one payload; the phone answers
 * CNXN, or AUTH with a token to sign. The first token gets our signature;
 * if the phone does not know the key it sends another, and then gets the
 * public key and asks its user. Streams: OPEN "service" from us, OKAY with
 * the phone's id back; WRTE both ways, each answered by an OKAY before the
 * next one may go (that is the flow control: we hold the OKAY back while
 * the stream's ring has no room for another payload); CLSE ends it.
 *
 * One I/O thread does every send and receive, so the transport is never
 * used from two threads (lwIP sockets and the raw USB interface both
 * prefer that). The others meet it in the streams' rings, under one lock.
 */
#include "adb.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define A_SYNC 0x434e5953
#define A_CNXN 0x4e584e43
#define A_OPEN 0x4e45504f
#define A_OKAY 0x59414b4f
#define A_CLSE 0x45534c43
#define A_WRTE 0x45545257
#define A_AUTH 0x48545541
#define A_STLS 0x534c5453

#define AUTH_TOKEN        1
#define AUTH_SIGNATURE    2
#define AUTH_RSAPUBLICKEY 3

#define A_VERSION  0x01000001
#define OUR_MAXDATA (64 * 1024)
#define QMAX 32

enum { S_FREE, S_OPENING, S_OPEN, S_CLOSED };

typedef struct {
    int st;
    uint32_t lid, rid;
    bool want_close;            /* the user let go of it: CLSE and free */
    bool opened;                /* the phone took the OPEN (it may have closed since) */
    bool tx_ready;              /* the phone acknowledged our last WRTE */
    bool okay_owed;             /* we hold back the OKAY of its last WRTE */
    uint8_t *rx, *tx;
    int rx_cap, rx_head, rx_len;
    int tx_cap, tx_head, tx_len;
    int tx_inflight;            /* bytes sent and not yet acknowledged */
} stream_t;

typedef struct {
    uint32_t cmd, a0, a1;
    uint8_t *data;
    int len;
} qmsg_t;

static struct {
    void *mx;
    adb_tr_t tr;
    volatile bool stop;
    volatile bool alive;        /* the I/O thread runs */
    adb_conn_info_t info;
    bool sent_sig, sent_pub;
    stream_t s[ADB_STREAMS];
    uint32_t gen;
    qmsg_t q[QMAX];
    int qh, qn;
    uint8_t *rxb;
    int rxn;
    char host[64];
    int port;
    adb_usbdev_t dev;
} CA;

static adb_rsa_t s_key;
static volatile bool s_key_ok;

static void lk(void)
{
    if (!CA.mx) CA.mx = aos_hal_mutex_create();
    aos_hal_mutex_lock(CA.mx);
}
static void ul(void) { aos_hal_mutex_unlock(CA.mx); }

static void *psram(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); }

static void put32(uint8_t *b, uint32_t v)
{
    b[0] = (uint8_t)v;
    b[1] = (uint8_t)(v >> 8);
    b[2] = (uint8_t)(v >> 16);
    b[3] = (uint8_t)(v >> 24);
}
static uint32_t get32(const uint8_t *b) { return b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24; }

static void copy(char *dst, int cap, const char *src)
{
    int n = 0;
    while (src && src[n] && n < cap - 1) {
        dst[n] = src[n];
        n++;
    }
    dst[n] = 0;
}

/* ======================================================================
 * The transport
 * ==================================================================== */

bool adb_tr_tcp(adb_tr_t *t, const char *host, int port, char *why, int wlen)
{
    memset(t, 0, sizeof *t);
    int h = aos_hal_tcp_connect(host, port, 6000);
    if (h <= 0) {
        snprintf(why, wlen, "%s",
                 h == AOS_TCP_ERR_DNS     ? "dns" :
                 h == AOS_TCP_ERR_SLOTS   ? "slots" :
                 h == AOS_TCP_ERR_TIMEOUT ? "timeout" : "refused");
        return false;
    }
    t->kind = ADB_TR_TCP;
    t->tcp = h;
    return true;
}

bool adb_tr_usb(adb_tr_t *t, const adb_usbdev_t *d, char *why, int wlen)
{
    memset(t, 0, sizeof *t);
    t->usb = aos_hal_usb_raw_open(d->addr, "ADB");
    if (!t->usb) {
        snprintf(why, wlen, "busy");
        return false;
    }
    if (!aos_hal_usb_raw_claim(t->usb, d->intf, 0)) {
        aos_hal_usb_raw_close(t->usb);
        t->usb = NULL;
        snprintf(why, wlen, "claim");
        return false;
    }
    t->kind = ADB_TR_USB;
    t->ep_in = d->ep_in;
    t->ep_out = d->ep_out;
    t->mps = d->mps ? d->mps : 512;
    return true;
}

/* ADB reads with a stream of transfers kept in flight (the I/O thread
 * never blocks the OUT pipe waiting on IN); fastboot asks for each answer */
static bool tr_stream(adb_tr_t *t)
{
    if (t->kind != ADB_TR_USB || t->streaming) return true;
    t->streaming = aos_hal_usb_raw_stream_start(t->usb, t->ep_in, 8 * 1024, 4, 512 * 1024);
    return t->streaming;
}

int adb_tr_send(adb_tr_t *t, const void *data, int len, int timeout_ms)
{
    if (t->kind == ADB_TR_TCP) return aos_hal_tcp_send(t->tcp, data, len, timeout_ms) == len ? len : -1;
    if (t->kind != ADB_TR_USB) return -1;
    const uint8_t *p = data;
    int left = len;
    while (left > 0) {
        int n = left > 16 * 1024 ? 16 * 1024 : left;
        int r = aos_hal_usb_raw_transfer(t->usb, t->ep_out, (void *)p, n, timeout_ms);
        if (r != n) return -1;
        p += n;
        left -= n;
    }
    /* a payload of whole packets ends with an empty one, or the phone's
     * read of a bigger buffer never completes */
    if (len > 0 && len % t->mps == 0) aos_hal_usb_raw_transfer(t->usb, t->ep_out, NULL, 0, timeout_ms);
    return len;
}

int adb_tr_recv(adb_tr_t *t, void *buf, int max, int timeout_ms)
{
    if (t->kind == ADB_TR_TCP) {
        int r = aos_hal_tcp_recv(t->tcp, buf, max, timeout_ms);
        return r == AOS_TCP_ERR_TIMEOUT ? 0 : r < 0 ? -1 : r;
    }
    if (t->kind != ADB_TR_USB) return -1;
    if (t->streaming) {
        int r = aos_hal_usb_raw_stream_read(t->usb, buf, max, timeout_ms);
        return r == AOS_USB_RAW_GONE || r == AOS_USB_RAW_ERROR ? -1 : r < 0 ? 0 : r;
    }
    int r = aos_hal_usb_raw_transfer(t->usb, t->ep_in, buf, max, timeout_ms);
    return r == AOS_USB_RAW_TIMEOUT ? 0 : r < 0 ? -1 : r;
}

void adb_tr_close(adb_tr_t *t)
{
    if (t->kind == ADB_TR_TCP && t->tcp > 0) aos_hal_tcp_close(t->tcp);
    if (t->kind == ADB_TR_USB && t->usb) {
        if (t->streaming) aos_hal_usb_raw_stream_stop(t->usb);
        aos_hal_usb_raw_close(t->usb);
    }
    memset(t, 0, sizeof *t);
}

/* ======================================================================
 * The key
 * ==================================================================== */

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool key_save(void)
{
    uint8_t p[128], q[128];
    adb_rsa_export(&s_key, p, q);
    char *hex = malloc(513);
    if (!hex) return false;
    for (int i = 0; i < 256; i++) snprintf(hex + 2 * i, 3, "%02x", i < 128 ? p[i] : q[i - 128]);
    /* "priv" in the name: a backup without a passphrase leaves it out */
    bool ok = aos_hal_pref_set_str("adb_priv", hex);
    memset(hex, 0, 513);
    free(hex);
    return ok;
}

bool adb_key_ready(void) { return s_key_ok; }
const adb_rsa_t *adb_key(void) { return s_key_ok ? &s_key : NULL; }

bool adb_key_load_or_make(volatile bool *cancel)
{
    if (s_key_ok) return true;
    char *hex = malloc(520);
    /* the app was called Celulares at first (one board, 2026-12): its
     * preferences move to the new names, so a phone that already allowed
     * the key is not asked again */
    bool moved = false;
    if (hex && !aos_hal_pref_get_str("adb_priv", hex, 520) && aos_hal_pref_get_str("cel_priv", hex, 520)) {
        moved = aos_hal_pref_set_str("adb_priv", hex);
        if (moved) aos_hal_pref_erase("cel_priv");
        char v[80];
        if (aos_hal_pref_get_str("cel_host", v, sizeof v)) aos_hal_pref_set_str("adb_host", v);
        if (aos_hal_pref_get_str("cel_fbhost", v, sizeof v)) aos_hal_pref_set_str("adb_fbhost", v);
        aos_hal_pref_erase("cel_host");
        aos_hal_pref_erase("cel_fbhost");
        aos_hal_pref_erase("cel_tab");
        if (moved) aos_hal_log("adb", "the key of Celulares, kept as adb_priv");
    }
    if (hex && aos_hal_pref_get_str("adb_priv", hex, 520) && strlen(hex) == 512) {
        uint8_t b[256];
        bool good = true;
        for (int i = 0; i < 256 && good; i++) {
            int h = hexval(hex[2 * i]), l = hexval(hex[2 * i + 1]);
            if (h < 0 || l < 0) good = false;
            else b[i] = (uint8_t)(h << 4 | l);
        }
        if (good && adb_rsa_import(&s_key, b, b + 128)) s_key_ok = true;
        memset(b, 0, sizeof b);
        if (!s_key_ok) aos_hal_log("adb", "the saved key does not check out: a new one");
    }
    if (hex) {
        memset(hex, 0, 520);
        free(hex);
    }
    if (s_key_ok) return true;
    return adb_key_new(cancel);
}

bool adb_key_new(volatile bool *cancel)
{
    adb_rsa_t *k = malloc(sizeof *k);
    if (!k) return false;
    uint32_t t0 = adb_now_ms();
    bool ok = adb_rsa_generate(k, cancel);
    if (ok) {
        s_key_ok = false;
        s_key = *k;
        s_key_ok = true;
        key_save();
        aos_hal_log("adb", "a new RSA 2048 key in %u ms", (unsigned)(adb_now_ms() - t0));
    }
    memset(k, 0, sizeof *k);
    free(k);
    return ok;
}

void adb_key_fingerprint(char *out, int cap)
{
    if (!s_key_ok) {
        if (cap) out[0] = 0;
        return;
    }
    adb_rsa_fingerprint(&s_key, out, cap);
}

/* ======================================================================
 * Messages
 * ==================================================================== */

/* under the lock; the payload is copied */
static bool q_push(uint32_t cmd, uint32_t a0, uint32_t a1, const void *data, int len)
{
    if (CA.qn >= QMAX) return false;
    qmsg_t *m = &CA.q[(CA.qh + CA.qn) % QMAX];
    m->cmd = cmd;
    m->a0 = a0;
    m->a1 = a1;
    m->len = len;
    m->data = NULL;
    if (len) {
        m->data = psram(len);
        if (!m->data) return false;
        memcpy(m->data, data, len);
    }
    CA.qn++;
    return true;
}

static bool send_msg(uint32_t cmd, uint32_t a0, uint32_t a1, const uint8_t *data, int len)
{
    uint8_t h[24];
    uint32_t sum = 0;
    for (int i = 0; i < len; i++) sum += data[i];
    put32(h, cmd);
    put32(h + 4, a0);
    put32(h + 8, a1);
    put32(h + 12, (uint32_t)len);
    put32(h + 16, sum);
    put32(h + 20, cmd ^ 0xFFFFFFFFu);
    if (adb_tr_send(&CA.tr, h, 24, 3000) != 24) return false;
    if (len && adb_tr_send(&CA.tr, data, len, 5000) != len) return false;
    return true;
}

static stream_t *find(uint32_t lid)
{
    for (int i = 0; i < ADB_STREAMS; i++)
        if (CA.s[i].st != S_FREE && CA.s[i].lid == lid) return &CA.s[i];
    return NULL;
}

static void stream_free(stream_t *s)
{
    free(s->rx);
    free(s->tx);
    memset(s, 0, sizeof *s);
}

static void set_failed(const char *why)
{
    lk();
    if (CA.info.state != ADB_FAILED) copy(CA.info.why, sizeof CA.info.why, why);
    CA.info.state = ADB_FAILED;
    ul();
}

/* "device::ro.product.name=x;ro.product.model=y;ro.product.device=z;features=a,b" */
static void parse_banner(const char *b, int len)
{
    char tmp[512];
    int n = len < (int)sizeof tmp - 1 ? len : (int)sizeof tmp - 1;
    memcpy(tmp, b, n);
    tmp[n] = 0;
    char *p = strstr(tmp, "::");
    p = p ? p + 2 : tmp;
    while (p && *p) {
        char *e = strchr(p, ';');
        if (e) *e = 0;
        char *eq = strchr(p, '=');
        if (eq) {
            *eq = 0;
            const char *v = eq + 1;
            if (!strcmp(p, "ro.product.model")) copy(CA.info.model, sizeof CA.info.model, v);
            else if (!strcmp(p, "ro.product.device")) copy(CA.info.device, sizeof CA.info.device, v);
            else if (!strcmp(p, "ro.product.name")) copy(CA.info.product, sizeof CA.info.product, v);
            else if (!strcmp(p, "features")) copy(CA.info.features, sizeof CA.info.features, v);
        }
        p = e ? e + 1 : NULL;
    }
}

/* one whole message in; under the lock */
static void handle(uint32_t cmd, uint32_t a0, uint32_t a1, const uint8_t *data, int len)
{
    switch (cmd) {
    case A_CNXN:
        CA.info.version = a0;
        CA.info.maxdata = a1 < OUR_MAXDATA ? a1 : OUR_MAXDATA;
        if (CA.info.maxdata < 256) CA.info.maxdata = 4096;
        parse_banner((const char *)data, len);
        CA.info.state = ADB_ONLINE;
        CA.info.t_conn = adb_now_ms();
        aos_hal_log("adb", "online: %s %s, version %08x, %u bytes a message", CA.info.model, CA.info.where,
                    (unsigned)a0, (unsigned)CA.info.maxdata);
        break;
    case A_AUTH:
        if (a0 != AUTH_TOKEN) break;
        if (!s_key_ok) {
            copy(CA.info.why, sizeof CA.info.why, "nokey");
            CA.info.state = ADB_FAILED;
        } else if (!CA.sent_sig && len == 20) {
            uint8_t sig[ADB_RSA_BYTES];
            if (adb_rsa_sign_token(&s_key, data, len, sig)) q_push(A_AUTH, AUTH_SIGNATURE, 0, sig, sizeof sig);
            CA.sent_sig = true;
        } else if (!CA.sent_pub) {
            char *pub = malloc(1024);
            if (pub) {
                int n = adb_rsa_pubkey_adb(&s_key, "p4os@adb", pub, 1024);
                if (n) q_push(A_AUTH, AUTH_RSAPUBLICKEY, 0, pub, n);
                free(pub);
            }
            CA.sent_pub = true;
            CA.info.state = ADB_AUTH;
            aos_hal_log("adb", "the phone does not know the key: asking its user");
        }
        break;
    case A_STLS:
        copy(CA.info.why, sizeof CA.info.why, "tls");
        CA.info.state = ADB_FAILED;
        break;
    case A_OKAY: {
        stream_t *s = find(a1);
        if (!s) break;
        if (s->st == S_OPENING) {
            s->rid = a0;
            s->st = S_OPEN;
            s->opened = true;
        }
        if (s->st == S_OPEN) {
            s->tx_ready = true;
            /* what that WRTE carried is gone from the ring */
            s->tx_head = (s->tx_head + s->tx_inflight) % (s->tx_cap ? s->tx_cap : 1);
            s->tx_len -= s->tx_inflight;
            s->tx_inflight = 0;
        }
        break;
    }
    case A_WRTE: {
        stream_t *s = find(a1);
        if (!s || s->st != S_OPEN) {
            /* a stream we forgot: tell the phone */
            if (!s) q_push(A_CLSE, 0, a0, NULL, 0);
            break;
        }
        int room = s->rx_cap - s->rx_len;
        int n = len <= room ? len : room;   /* flow control keeps it from overflowing */
        for (int i = 0; i < n; i++) s->rx[(s->rx_head + s->rx_len + i) % s->rx_cap] = data[i];
        s->rx_len += n;
        if (s->rx_cap - s->rx_len >= (int)CA.info.maxdata) q_push(A_OKAY, s->lid, s->rid, NULL, 0);
        else s->okay_owed = true;
        break;
    }
    case A_CLSE: {
        stream_t *s = find(a1);
        if (!s) break;
        if (s->want_close) stream_free(s);
        else s->st = S_CLOSED;
        break;
    }
    default:
        break;
    }
}

/* what the streams have to send, and their owed OKAYs; under the lock */
static void streams_work(void)
{
    for (int i = 0; i < ADB_STREAMS; i++) {
        stream_t *s = &CA.s[i];
        if (s->st == S_FREE) continue;
        if (s->want_close) {
            if (s->st == S_OPEN && q_push(A_CLSE, s->lid, s->rid, NULL, 0)) stream_free(s);
            else if (s->st == S_CLOSED) stream_free(s);
            /* an OPENING one waits for its OKAY or CLSE */
            continue;
        }
        if (s->st != S_OPEN) continue;
        if (s->okay_owed && s->rx_cap - s->rx_len >= (int)CA.info.maxdata && q_push(A_OKAY, s->lid, s->rid, NULL, 0))
            s->okay_owed = false;
        if (s->tx_ready && s->tx_len > 0 && CA.qn < QMAX - 2) {
            int n = s->tx_len;
            if (n > (int)CA.info.maxdata) n = (int)CA.info.maxdata;
            /* a WRTE of whole USB packets would want an empty one after it */
            if (n > 1 && n % 64 == 0) n--;
            uint8_t *buf = psram(n);
            if (!buf) continue;
            for (int k = 0; k < n; k++) buf[k] = s->tx[(s->tx_head + k) % s->tx_cap];
            qmsg_t *m = &CA.q[(CA.qh + CA.qn) % QMAX];
            m->cmd = A_WRTE;
            m->a0 = s->lid;
            m->a1 = s->rid;
            m->data = buf;
            m->len = n;
            CA.qn++;
            s->tx_ready = false;
            s->tx_inflight = n;
        }
    }
}

static void io_main(void *arg)
{
    (void)arg;
    char why[32] = "";
    bool ok = CA.dev.addr ? adb_tr_usb(&CA.tr, &CA.dev, why, sizeof why)
                          : adb_tr_tcp(&CA.tr, CA.host, CA.port, why, sizeof why);
    if (ok && !tr_stream(&CA.tr)) {
        adb_tr_close(&CA.tr);
        snprintf(why, sizeof why, "stream");
        ok = false;
    }
    if (!ok) {
        set_failed(why);
        CA.alive = false;
        return;
    }
    static const char BANNER[] = "host::\0";
    bool good = send_msg(A_CNXN, A_VERSION, OUR_MAXDATA, (const uint8_t *)BANNER, sizeof BANNER - 1);
    uint32_t t_start = adb_now_ms();
    while (good && !CA.stop) {
        /* out: everything queued */
        for (;;) {
            lk();
            streams_work();
            qmsg_t m = { 0 };
            bool have = CA.qn > 0;
            if (have) {
                m = CA.q[CA.qh];
                CA.qh = (CA.qh + 1) % QMAX;
                CA.qn--;
            }
            ul();
            if (!have) break;
            bool sent = send_msg(m.cmd, m.a0, m.a1, m.data, m.len);
            free(m.data);
            if (!sent) {
                good = false;
                break;
            }
        }
        if (!good) break;
        /* in: as much as there is */
        int cap = 24 + OUR_MAXDATA;
        int r = adb_tr_recv(&CA.tr, CA.rxb + CA.rxn, cap - CA.rxn, 15);
        if (r < 0) {
            good = false;
            break;
        }
        CA.rxn += r;
        while (CA.rxn >= 24) {
            uint32_t cmd = get32(CA.rxb), len = get32(CA.rxb + 12);
            if ((cmd ^ 0xFFFFFFFFu) != get32(CA.rxb + 20) || len > OUR_MAXDATA) {
                set_failed("garbled");
                good = false;
                break;
            }
            if (CA.rxn < 24 + (int)len) break;
            lk();
            handle(cmd, get32(CA.rxb + 4), get32(CA.rxb + 8), CA.rxb + 24, (int)len);
            bool failed = CA.info.state == ADB_FAILED;
            ul();
            memmove(CA.rxb, CA.rxb + 24 + len, CA.rxn - 24 - len);
            CA.rxn -= 24 + len;
            if (failed) good = false;
        }
        /* no answer at all to CNXN: not an ADB on the other side */
        lk();
        int st = CA.info.state;
        ul();
        if (st == ADB_CONNECTING && adb_now_ms() - t_start > 10000) {
            set_failed("noanswer");
            good = false;
        }
    }
    lk();
    if (!CA.stop && CA.info.state != ADB_FAILED) {
        copy(CA.info.why, sizeof CA.info.why, "gone");
        CA.info.state = ADB_FAILED;
    }
    for (int i = 0; i < ADB_STREAMS; i++)
        if (CA.s[i].st != S_FREE) {
            if (CA.s[i].want_close) stream_free(&CA.s[i]);
            else CA.s[i].st = S_CLOSED;
        }
    while (CA.qn) {
        free(CA.q[CA.qh].data);
        CA.qh = (CA.qh + 1) % QMAX;
        CA.qn--;
    }
    ul();
    adb_tr_close(&CA.tr);
    CA.alive = false;
}

static bool start(void)
{
    if (CA.alive) return false;
    lk();
    for (int i = 0; i < ADB_STREAMS; i++)
        if (CA.s[i].st != S_FREE) stream_free(&CA.s[i]);
    CA.qh = CA.qn = 0;
    memset(&CA.info, 0, sizeof CA.info);
    CA.info.state = ADB_CONNECTING;
    CA.info.maxdata = 4096;
    CA.info.usb = CA.dev.addr != 0;
    CA.info.usb_addr = CA.dev.addr;
    if (CA.dev.addr) snprintf(CA.info.where, sizeof CA.info.where, "USB");
    else if (CA.port == ADB_PORT) copy(CA.info.where, sizeof CA.info.where, CA.host);
    else snprintf(CA.info.where, sizeof CA.info.where, "%.40s:%d", CA.host, CA.port);
    CA.sent_sig = CA.sent_pub = false;
    CA.stop = false;
    ul();
    if (!CA.rxb) CA.rxb = psram(24 + OUR_MAXDATA);
    if (!CA.rxb) return false;
    CA.rxn = 0;
    CA.alive = true;
    if (!aos_hal_thread_start("adb_io", io_main, NULL, 6144, 4)) {
        CA.alive = false;
        lk();
        CA.info.state = ADB_FAILED;
        copy(CA.info.why, sizeof CA.info.why, "thread");
        ul();
        return false;
    }
    return true;
}

bool adb_conn_connect_tcp(const char *host, int port)
{
    if (CA.alive || !s_key_ok) return false;
    memset(&CA.dev, 0, sizeof CA.dev);
    copy(CA.host, sizeof CA.host, host);
    CA.port = port > 0 ? port : ADB_PORT;
    return start();
}

bool adb_conn_connect_usb(const adb_usbdev_t *d)
{
    if (CA.alive || !s_key_ok) return false;
    CA.dev = *d;
    return start();
}

void adb_conn_disconnect(void)
{
    CA.stop = true;
    for (int i = 0; i < 400 && CA.alive; i++) aos_hal_sleep_ms(10);
    lk();
    for (int i = 0; i < ADB_STREAMS; i++)
        if (CA.s[i].st != S_FREE && CA.s[i].want_close) stream_free(&CA.s[i]);
        else if (CA.s[i].st != S_FREE) CA.s[i].st = S_CLOSED;
    CA.info.state = ADB_OFF;
    ul();
    free(CA.rxb);
    CA.rxb = NULL;
}

void adb_conn_info(adb_conn_info_t *out)
{
    lk();
    *out = CA.info;
    ul();
}

int adb_conn_state(void) { return CA.info.state; }

bool adb_conn_has_feature(const char *f)
{
    lk();
    const char *p = CA.info.features;
    size_t n = strlen(f);
    bool has = false;
    while (*p) {
        const char *e = strchr(p, ',');
        size_t l = e ? (size_t)(e - p) : strlen(p);
        if (l == n && !strncmp(p, f, n)) has = true;
        p = e ? e + 1 : p + l;
    }
    ul();
    return has;
}

/* ======================================================================
 * Streams
 * ==================================================================== */

int adb_open(const char *service, int rx_bytes, int tx_bytes)
{
    if (rx_bytes <= 0) rx_bytes = 128 * 1024;
    if (tx_bytes <= 0) tx_bytes = 16 * 1024;
    lk();
    if (CA.info.state != ADB_ONLINE) {
        ul();
        return -1;
    }
    /* the ring must take a whole payload past what it keeps */
    if (rx_bytes < 2 * (int)CA.info.maxdata) rx_bytes = 2 * (int)CA.info.maxdata;
    stream_t *s = NULL;
    for (int i = 0; i < ADB_STREAMS && !s; i++)
        if (CA.s[i].st == S_FREE) s = &CA.s[i];
    if (!s) {
        ul();
        return -1;
    }
    memset(s, 0, sizeof *s);
    s->rx = psram(rx_bytes);
    s->tx = psram(tx_bytes);
    if (!s->rx || !s->tx) {
        stream_free(s);
        ul();
        return -1;
    }
    s->rx_cap = rx_bytes;
    s->tx_cap = tx_bytes;
    CA.gen = (CA.gen + 1) & 0xFFFF;
    s->lid = (CA.gen << 8) | (uint32_t)(s - CA.s + 1);
    s->st = S_OPENING;
    int n = (int)strlen(service) + 1;
    if (!q_push(A_OPEN, s->lid, 0, service, n)) {
        stream_free(s);
        ul();
        return -1;
    }
    int id = (int)s->lid;
    ul();
    return id;
}

int adb_open_state(int id)
{
    lk();
    stream_t *s = find((uint32_t)id);
    /* a short command opens, writes and closes in one breath: still a yes */
    int r = !s ? -1 : s->opened ? 1 : s->st == S_CLOSED ? -1 : 0;
    ul();
    return r;
}

bool adb_is_closed(int id)
{
    lk();
    stream_t *s = find((uint32_t)id);
    bool c = !s || s->st == S_CLOSED;
    ul();
    return c;
}

int adb_wait_open(int id, int timeout_ms)
{
    uint32_t t0 = adb_now_ms();
    for (;;) {
        int st = adb_open_state(id);
        if (st) return st;
        if ((int)(adb_now_ms() - t0) > timeout_ms) return -1;
        aos_hal_sleep_ms(5);
    }
}

int adb_read(int id, void *buf, int max, int timeout_ms)
{
    uint32_t t0 = adb_now_ms();
    for (;;) {
        lk();
        stream_t *s = find((uint32_t)id);
        if (!s) {
            ul();
            return -1;
        }
        if (s->rx_len > 0) {
            int n = s->rx_len < max ? s->rx_len : max;
            uint8_t *d = buf;
            int first = s->rx_cap - s->rx_head;
            if (first > n) first = n;
            memcpy(d, s->rx + s->rx_head, first);
            memcpy(d + first, s->rx, n - first);
            s->rx_head = (s->rx_head + n) % s->rx_cap;
            s->rx_len -= n;
            ul();
            return n;
        }
        bool closed = s->st == S_CLOSED;
        ul();
        if (closed) return -1;
        if ((int)(adb_now_ms() - t0) >= timeout_ms) return 0;
        aos_hal_sleep_ms(timeout_ms > 50 ? 5 : 2);
    }
}

bool adb_read_full(int id, void *buf, int len, int timeout_ms)
{
    uint8_t *p = buf;
    while (len > 0) {
        int r = adb_read(id, p, len, timeout_ms);
        if (r <= 0) return false;
        p += r;
        len -= r;
    }
    return true;
}

int adb_write(int id, const void *buf, int len, int timeout_ms)
{
    const uint8_t *p = buf;
    int left = len;
    uint32_t t0 = adb_now_ms();
    while (left > 0) {
        lk();
        stream_t *s = find((uint32_t)id);
        if (!s || s->st == S_CLOSED) {
            ul();
            return -1;
        }
        int room = s->tx_cap - s->tx_len;
        int n = left < room ? left : room;
        for (int i = 0; i < n; i++) s->tx[(s->tx_head + s->tx_len + i) % s->tx_cap] = p[i];
        s->tx_len += n;
        ul();
        p += n;
        left -= n;
        if (left > 0) {
            if ((int)(adb_now_ms() - t0) > timeout_ms) return -1;
            aos_hal_sleep_ms(3);
        }
    }
    return len;
}

int adb_rx_avail(int id)
{
    lk();
    stream_t *s = find((uint32_t)id);
    int n = s ? s->rx_len : 0;
    ul();
    return n;
}

bool adb_tx_busy(int id)
{
    lk();
    stream_t *s = find((uint32_t)id);
    bool b = s && s->st == S_OPEN && (s->tx_len > 0);
    ul();
    return b;
}

void adb_close(int id)
{
    lk();
    stream_t *s = find((uint32_t)id);
    if (s) {
        s->want_close = true;
        if (s->st == S_CLOSED || !CA.alive) stream_free(s);
    }
    ul();
}

int adb_service(const char *service, char *out, int cap, int timeout_ms)
{
    int id = adb_open(service, 0, 0);
    if (id < 0) return -1;
    if (adb_wait_open(id, 8000) != 1) {
        adb_close(id);
        return -1;
    }
    int n = 0;
    uint32_t t0 = adb_now_ms();
    char tmp[2048];
    for (;;) {
        int r = adb_read(id, tmp, sizeof tmp, 200);
        if (r < 0) break;
        for (int i = 0; i < r; i++) {
            /* an old phone's shell runs on a pty and ends lines in \r\n */
            if (tmp[i] == '\r') continue;
            if (n < cap - 1) out[n++] = tmp[i];
        }
        if ((int)(adb_now_ms() - t0) > timeout_ms) break;
    }
    if (cap > 0) out[n] = 0;
    adb_close(id);
    return n;
}

int adb_shell(const char *cmd, char *out, int cap, int timeout_ms)
{
    char *svc = malloc(strlen(cmd) + 8);
    if (!svc) return -1;
    strcpy(svc, "shell:");
    strcat(svc, cmd);
    int n = adb_service(svc, out, cap, timeout_ms);
    free(svc);
    return n;
}
