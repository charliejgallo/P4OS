/*
 * P4OS - Linux: the guest's network, through the board's.
 *
 * Linux sees an Ethernet card (virtio-net) on a little network of its own,
 * 10.0.2.0/24, as QEMU's user networking gives one: the gateway is
 * 10.0.2.2, the name server 10.0.2.3, and the guest gets 10.0.2.15 by
 * DHCP. Nothing of it goes out as Ethernet: what the guest sends is taken
 * apart here and done with the board's own sockets (aos_hal_tcp_*,
 * aos_hal_udp_*, aos_hal_ping), and the answers are made into frames for
 * the guest. So the guest reaches whatever the board reaches, and nobody
 * reaches the guest (no ports open towards it).
 *
 *   ARP       answered for every 10.0.2.x but the guest's own address
 *   DHCP      a server for one: the lease is 10.0.2.15
 *   DNS       10.0.2.3:53, passed to the board's name server
 *   UDP       other datagrams, a socket for each of the guest's ports
 *   ICMP      echo: the gateway answers itself; anyone else is pinged by
 *             the board, and the answer made up from its result
 *   TCP       a connection of the board's for each of the guest's (to
 *             10.0.2.2: the board itself, its portal): the
 *             guest's segments are acknowledged here and their bytes sent
 *             on; what comes back goes to the guest in segments that fit
 *             its window. The link to the guest loses nothing (its
 *             buffers are waited for), so nothing is sent twice.
 *
 * Two threads: the worker (the machine's) takes the guest's frames and
 * hands it the ones waiting; a thread of this file's does what blocks (to
 * connect, send, receive, ping). A mutex keeps the tables.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lnx.h"
#include "../core/rv32.h"
#include "lnx_net.h"

#define IP(a, b, c, d) ((uint32_t)(a) << 24 | (uint32_t)(b) << 16 | (uint32_t)(c) << 8 | (uint32_t)(d))
#define NET_GW    IP(10, 0, 2, 2)
#define NET_DNS   IP(10, 0, 2, 3)
#define NET_GUEST IP(10, 0, 2, 15)
#define NET_MASK  IP(255, 255, 255, 0)

#define FRAME_MAX 1514
#define QFRAMES   48                /* frames waiting for the guest */
#define NTCP      6
#define NUDP      3
#define NDNS      16
#define NPING     4
#define TCP_TXB   (8 * 1024)        /* guest -> world, per connection */
#define TCP_RXB   (16 * 1024)       /* world -> guest */
#define MSS       1400

static const uint8_t GW_MAC[6] = { 0x52, 0x55, 0x0A, 0x00, 0x02, 0x02 };

enum { T_FREE = 0, T_CONNECTING, T_OPEN, T_CLOSING, T_DONE };

typedef struct {
    int      state;
    int      handle;
    uint32_t rip;               /* the far end */
    uint16_t rport, gport;      /* its port, the guest's */
    uint32_t g_next;            /* the guest's next byte's sequence number */
    uint32_t my_seq;            /* the next one of ours */
    uint32_t my_acked;          /* what the guest acknowledged of ours */
    uint32_t g_win;
    uint8_t *tx;                /* the guest's bytes not yet sent on */
    uint32_t tx_h, tx_t;
    uint8_t *rx;                /* the world's bytes not yet given the guest */
    uint32_t rx_h, rx_t;
    bool     g_fin;             /* the guest closed its side */
    bool     w_fin;             /* the world closed its side */
    bool     fin_sent;
    bool     syn_ack_due, rst_due;
} tcp_t;

typedef struct {
    bool     used;
    int      handle;
    uint16_t gport;
    uint32_t last_ms;
} udp_t;

typedef struct {
    bool     used;
    uint16_t id, gport;
} dns_t;

typedef struct {
    bool     used, done;
    uint32_t ip;
    int      ms;
    uint16_t len;
    uint8_t  pkt[128];          /* the guest's ICMP message (echo request) */
} ping_t;

static struct {
    bool     on;
    volatile bool stop, running;
    void    *mx;
    uint8_t  guest_mac[6];
    bool     guest_mac_known;
    /* frames for the guest */
    uint8_t *q;                 /* QFRAMES x FRAME_MAX */
    uint16_t qlen[QFRAMES];
    uint32_t qh, qt;
    tcp_t    tcp[NTCP];
    udp_t    udp[NUDP];
    int      dns_handle;
    dns_t    dns[NDNS];
    uint16_t ip_id;
    ping_t   ping[NPING];
    char     dns_server[16];
    uint32_t n_in, n_out;
} N;

static void lock(void) { aos_hal_mutex_lock(N.mx); }
static void unlock(void) { aos_hal_mutex_unlock(N.mx); }

/* ---- bytes ---- */

static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }

static uint32_t sum16(const uint8_t *p, size_t n, uint32_t s)
{
    for (size_t i = 0; i + 1 < n; i += 2) s += (uint32_t)(p[i] << 8 | p[i + 1]);
    if (n & 1) s += (uint32_t)p[n - 1] << 8;
    return s;
}

static uint16_t fold(uint32_t s)
{
    while (s >> 16) s = (s & 0xFFFF) + (s >> 16);
    return (uint16_t)~s;
}

static void ip_str(uint32_t ip, char *out, size_t n)
{
    snprintf(out, n, "%u.%u.%u.%u", (unsigned)(ip >> 24), (unsigned)(ip >> 16 & 255), (unsigned)(ip >> 8 & 255),
             (unsigned)(ip & 255));
}

static uint32_t parse_ip(const char *s)
{
    unsigned a, b, c, d;
    if (sscanf(s, "%u.%u.%u.%u", &a, &b, &c, &d) != 4) return 0;
    return IP(a, b, c, d);
}

/* ---- frames to the guest ---- */

/* A frame's room in the queue, its Ethernet header written; NULL if full.
 * Under the lock; push() puts it in. */
static uint8_t *frame_new(uint16_t type)
{
    if (N.qh - N.qt >= QFRAMES) return NULL;
    uint8_t *f = N.q + (size_t)(N.qh % QFRAMES) * FRAME_MAX;
    memcpy(f, N.guest_mac_known ? N.guest_mac : (const uint8_t *)"\xff\xff\xff\xff\xff\xff", 6);
    memcpy(f + 6, GW_MAC, 6);
    put16(f + 12, type);
    return f;
}

static void push(uint16_t len)
{
    N.qlen[N.qh % QFRAMES] = len;
    N.qh++;
}

/* an IPv4 header at f+14 for 'plen' bytes of 'proto'; the payload's start */
static uint8_t *ip_hdr(uint8_t *f, uint32_t src, uint32_t dst, uint8_t proto, uint16_t plen)
{
    uint8_t *h = f + 14;
    memset(h, 0, 20);
    h[0] = 0x45;
    put16(h + 2, (uint16_t)(20 + plen));
    put16(h + 4, N.ip_id++);
    h[8] = 64;
    h[9] = proto;
    put32(h + 12, src);
    put32(h + 16, dst);
    put16(h + 10, fold(sum16(h, 20, 0)));
    return h + 20;
}

static uint16_t l4_sum(uint32_t src, uint32_t dst, uint8_t proto, const uint8_t *p, uint16_t n)
{
    uint8_t ph[12];
    put32(ph, src);
    put32(ph + 4, dst);
    ph[8] = 0;
    ph[9] = proto;
    put16(ph + 10, n);
    return fold(sum16(p, n, sum16(ph, 12, 0)));
}

static bool udp_out(uint32_t src, uint16_t sport, uint16_t dport, const uint8_t *d, uint16_t n)
{
    if (n > FRAME_MAX - 42) return false;
    uint8_t *f = frame_new(0x0800);
    if (!f) return false;
    uint8_t *u = ip_hdr(f, src, NET_GUEST, 17, (uint16_t)(8 + n));
    put16(u, sport);
    put16(u + 2, dport);
    put16(u + 4, (uint16_t)(8 + n));
    put16(u + 6, 0);
    memcpy(u + 8, d, n);
    uint16_t cs = l4_sum(src, NET_GUEST, 17, u, (uint16_t)(8 + n));
    put16(u + 6, cs ? cs : 0xFFFF);
    push((uint16_t)(42 + n));
    return true;
}

static bool tcp_out(tcp_t *c, uint8_t flags, const uint8_t *d, uint16_t n)
{
    uint8_t *f = frame_new(0x0800);
    if (!f) return false;
    uint8_t *t = ip_hdr(f, c->rip, NET_GUEST, 6, (uint16_t)(20 + n));
    put16(t, c->rport);
    put16(t + 2, c->gport);
    put32(t + 4, c->my_seq);
    put32(t + 8, c->g_next);
    t[12] = 5 << 4;
    t[13] = flags;
    uint32_t room = TCP_TXB - (c->tx_h - c->tx_t);
    put16(t + 14, (uint16_t)(room > 0xFFFF ? 0xFFFF : room));
    put16(t + 16, 0);
    put16(t + 18, 0);
    if (n) memcpy(t + 20, d, n);
    put16(t + 16, l4_sum(c->rip, NET_GUEST, 6, t, (uint16_t)(20 + n)));
    push((uint16_t)(54 + n));
    return true;
}

/* ---- what the guest sends ---- */

static void arp_in(const uint8_t *f, size_t n)
{
    if (n < 42 || be16(f + 20) != 1) return;                /* a request */
    uint32_t tip = be32(f + 38);
    if ((tip & NET_MASK) != (NET_GW & NET_MASK) || tip == NET_GUEST) return;
    uint8_t *o = frame_new(0x0806);
    if (!o) return;
    memcpy(o, f + 6, 6);
    memcpy(o + 14, f + 14, 6);                                  /* htype, ptype, sizes */
    put16(o + 20, 2);
    memcpy(o + 22, GW_MAC, 6);
    put32(o + 28, tip);
    memcpy(o + 32, f + 22, 10);                                 /* the asker's MAC and IP */
    push(42);
}

static void dhcp_in(const uint8_t *b, size_t n)
{
    if (n < 240 || b[0] != 1 || be32(b + 236) != 0x63825363) return;
    int type = 0;
    for (size_t i = 240; i + 1 < n && b[i] != 255;) {
        if (b[i] == 0) { i++; continue; }
        if (b[i] == 53 && i + 2 < n) type = b[i + 2];
        i += 2 + b[i + 1];
    }
    if (type != 1 && type != 3) return;                         /* DISCOVER, REQUEST */
    uint8_t r[300];
    memset(r, 0, sizeof r);
    r[0] = 2;
    r[1] = 1;
    r[2] = 6;
    memcpy(r + 4, b + 4, 4);                                    /* xid */
    put32(r + 16, NET_GUEST);                                   /* yiaddr */
    put32(r + 20, NET_GW);                                      /* siaddr */
    memcpy(r + 28, b + 28, 16);                                 /* chaddr */
    put32(r + 236, 0x63825363);
    uint8_t *o = r + 240;
    *o++ = 53; *o++ = 1; *o++ = type == 1 ? 2 : 5;             /* OFFER, ACK */
    *o++ = 54; *o++ = 4; put32(o, NET_GW); o += 4;
    *o++ = 51; *o++ = 4; put32(o, 86400); o += 4;
    *o++ = 1; *o++ = 4; put32(o, NET_MASK); o += 4;
    *o++ = 3; *o++ = 4; put32(o, NET_GW); o += 4;
    *o++ = 6; *o++ = 4; put32(o, NET_DNS); o += 4;
    *o++ = 255;
    udp_out(NET_GW, 67, 68, r, (uint16_t)(o - r));
    aos_hal_log(LX_TAG, "net: DHCP %s for 10.0.2.15", type == 1 ? "offer" : "ack");
}

static void udp_in(uint32_t sip, uint32_t dip, const uint8_t *u, size_t n)
{
    if (n < 8) return;
    uint16_t sport = be16(u), dport = be16(u + 2), len = be16(u + 4);
    if (len < 8 || len > n) return;
    const uint8_t *d = u + 8;
    size_t dn = len - 8;
    (void)sip;
    if (dport == 67) {
        dhcp_in(d, dn);
        return;
    }
    if (dip == NET_DNS && dport == 53 && dn >= 12) {
        uint16_t id = be16(d);
        dns_t *slot = NULL;
        for (int i = 0; i < NDNS; i++)
            if (!N.dns[i].used) { slot = &N.dns[i]; break; }
        if (!slot) slot = &N.dns[id % NDNS];
        slot->used = true;
        slot->id = id;
        slot->gport = sport;
        if (N.dns_handle > 0 && N.dns_server[0])
            aos_hal_udp_send(N.dns_handle, N.dns_server, 53, d, (int)dn);
        return;
    }
    if ((dip & NET_MASK) == (NET_GW & NET_MASK)) return;        /* nobody else on this network */
    udp_t *s = NULL;
    for (int i = 0; i < NUDP; i++)
        if (N.udp[i].used && N.udp[i].gport == sport) s = &N.udp[i];
    if (!s) {
        for (int i = 0; i < NUDP && !s; i++)
            if (!N.udp[i].used) s = &N.udp[i];
        if (!s) return;
        s->handle = aos_hal_udp_open(0, NULL);
        if (s->handle <= 0) return;
        s->used = true;
        s->gport = sport;
    }
    s->last_ms = (uint32_t)aos_hal_uptime_ms();
    char host[16];
    ip_str(dip, host, sizeof host);
    aos_hal_udp_send(s->handle, host, dport, d, (int)dn);
}

static void icmp_in(uint32_t sip, uint32_t dip, const uint8_t *p, size_t n)
{
    (void)sip;
    if (n < 8 || p[0] != 8) return;                             /* echo requests only */
    if (dip == NET_GW || dip == NET_DNS) {
        uint8_t *f = frame_new(0x0800);
        if (!f || n > FRAME_MAX - 34) return;
        uint8_t *o = ip_hdr(f, dip, NET_GUEST, 1, (uint16_t)n);
        memcpy(o, p, n);
        o[0] = 0;
        put16(o + 2, 0);
        put16(o + 2, fold(sum16(o, n, 0)));
        push((uint16_t)(34 + n));
        return;
    }
    for (int i = 0; i < NPING; i++) {
        ping_t *g = &N.ping[i];
        if (g->used || n > sizeof g->pkt) continue;
        g->used = true;
        g->done = false;
        g->ip = dip;
        g->len = (uint16_t)n;
        memcpy(g->pkt, p, n);
        return;
    }
}

static tcp_t *tcp_find(uint32_t rip, uint16_t rport, uint16_t gport)
{
    for (int i = 0; i < NTCP; i++) {
        tcp_t *c = &N.tcp[i];
        if (c->state != T_FREE && c->rip == rip && c->rport == rport && c->gport == gport) return c;
    }
    return NULL;
}

static void tcp_rst_to(uint32_t rip, uint16_t rport, uint16_t gport, uint32_t seq, uint32_t ack)
{
    tcp_t t;
    memset(&t, 0, sizeof t);
    t.rip = rip;
    t.rport = rport;
    t.gport = gport;
    t.my_seq = seq;
    t.g_next = ack;
    tcp_out(&t, 0x14, NULL, 0);                                 /* RST, ACK */
}

static void tcp_in(uint32_t sip, uint32_t dip, const uint8_t *t, size_t n)
{
    (void)sip;
    if (n < 20) return;
    uint16_t gport = be16(t), rport = be16(t + 2);
    uint32_t seq = be32(t + 4), ack = be32(t + 8);
    size_t off = (size_t)(t[12] >> 4) * 4;
    uint8_t fl = t[13];
    uint16_t win = be16(t + 14);
    if (off < 20 || off > n) return;
    const uint8_t *d = t + off;
    uint32_t dn = (uint32_t)(n - off);
    tcp_t *c = tcp_find(dip, rport, gport);

    if (fl & 0x04) {                                            /* RST */
        if (c) c->state = T_CLOSING;
        return;
    }
    if ((fl & 0x02) && !(fl & 0x10)) {                          /* SYN */
        if (c) return;                                          /* again: still connecting */
        if ((dip & NET_MASK) == (NET_GW & NET_MASK) && dip != NET_GW) {
            tcp_rst_to(dip, rport, gport, 0, seq + 1);
            return;
        }
        for (int i = 0; i < NTCP && !c; i++)
            if (N.tcp[i].state == T_FREE && N.tcp[i].tx) c = &N.tcp[i];
        if (!c) {
            tcp_rst_to(dip, rport, gport, 0, seq + 1);
            return;
        }
        c->state = T_CONNECTING;
        c->handle = 0;
        c->rip = dip;
        c->rport = rport;
        c->gport = gport;
        c->g_next = seq + 1;
        c->my_seq = (uint32_t)aos_hal_uptime_us() * 2654435761u;
        c->my_acked = c->my_seq;
        c->g_win = win;
        c->tx_h = c->tx_t = c->rx_h = c->rx_t = 0;
        c->g_fin = c->w_fin = c->fin_sent = c->syn_ack_due = c->rst_due = false;
        return;
    }
    if (!c) {
        if (!(fl & 0x04)) tcp_rst_to(dip, rport, gport, ack, seq + dn + ((fl & 1) ? 1 : 0));
        return;
    }
    if (fl & 0x10) {                                            /* ACK */
        if ((int32_t)(ack - c->my_acked) > 0 && (int32_t)(ack - c->my_seq) <= 0) c->my_acked = ack;
        c->g_win = win;
    }
    if (c->state != T_OPEN && c->state != T_CLOSING) return;
    bool ack_now = false;
    if (dn) {
        if (seq == c->g_next && dn <= TCP_TXB - (c->tx_h - c->tx_t) && !c->g_fin) {
            for (uint32_t i = 0; i < dn; i++) c->tx[(c->tx_h + i) % TCP_TXB] = d[i];
            c->tx_h += dn;
            c->g_next += dn;
        }
        ack_now = true;                                         /* new, again, or no room: say where we are */
    }
    if ((fl & 0x01) && seq + dn == c->g_next && !c->g_fin) {    /* FIN */
        c->g_fin = true;
        c->g_next++;
        ack_now = true;
    }
    if (ack_now) tcp_out(c, 0x10, NULL, 0);
}

static void ip_in(const uint8_t *f, size_t n)
{
    const uint8_t *h = f + 14;
    if (n < 34 || (h[0] >> 4) != 4) return;
    size_t hl = (size_t)(h[0] & 15) * 4, tl = be16(h + 2);
    if (hl < 20 || tl < hl || 14 + tl > n) return;
    if ((be16(h + 6) & 0x3FFF) != 0) return;                    /* fragments: no */
    uint32_t sip = be32(h + 12), dip = be32(h + 16);
    const uint8_t *p = h + hl;
    size_t pn = tl - hl;
    switch (h[9]) {
    case 1: icmp_in(sip, dip, p, pn); break;
    case 6: tcp_in(sip, dip, p, pn); break;
    case 17: udp_in(sip, dip, p, pn); break;
    }
}

/* a frame from the guest (the worker) */
static void from_guest(void *user, const uint8_t *f, size_t n)
{
    (void)user;
    if (!N.on || n < 14) return;
    lock();
    N.n_out++;
    if (!N.guest_mac_known) {
        memcpy(N.guest_mac, f + 6, 6);
        N.guest_mac_known = true;
    }
    uint16_t type = be16(f + 12);
    if (type == 0x0806) arp_in(f, n);
    else if (type == 0x0800) ip_in(f, n);
    unlock();
}

/* ---- the worker's side: the guest's frames, and its TCP bytes ---- */

static void tcp_pump(tcp_t *c)
{
    if (c->syn_ack_due) {
        if (!tcp_out(c, 0x12, NULL, 0)) return;                 /* SYN, ACK */
        c->syn_ack_due = false;
        c->my_seq++;
    }
    if (c->rst_due) {
        if (tcp_out(c, 0x14, NULL, 0)) {
            c->rst_due = false;
            c->state = T_DONE;
        }
        return;
    }
    if (c->state != T_OPEN && c->state != T_CLOSING) return;
    for (;;) {
        uint32_t avail = c->rx_h - c->rx_t;
        uint32_t inflight = c->my_seq - c->my_acked;
        if (!avail || inflight >= c->g_win) break;
        uint32_t k = avail < MSS ? avail : MSS;
        if (k > c->g_win - inflight) k = c->g_win - inflight;
        uint8_t seg[MSS];
        for (uint32_t i = 0; i < k; i++) seg[i] = c->rx[(c->rx_t + i) % TCP_RXB];
        if (!tcp_out(c, avail == k ? 0x18 : 0x10, seg, (uint16_t)k)) break;
        c->rx_t += k;
        c->my_seq += k;
    }
    if (c->w_fin && !c->fin_sent && c->rx_h == c->rx_t) {
        if (tcp_out(c, 0x11, NULL, 0)) {                        /* FIN, ACK */
            c->fin_sent = true;
            c->my_seq++;
        }
    }
    if (c->fin_sent && c->g_fin && c->my_acked == c->my_seq) c->state = T_CLOSING;
}

void lnx_net_poll(rv32_t *m)
{
    if (!N.on) return;
    lock();
    for (int i = 0; i < NTCP; i++) tcp_pump(&N.tcp[i]);
    unlock();
    while (N.qt != N.qh && rv32_net_ready(m)) {
        uint8_t *f = N.q + (size_t)(N.qt % QFRAMES) * FRAME_MAX;
        if (!rv32_net_rx(m, f, N.qlen[N.qt % QFRAMES])) break;
        N.qt++;
        N.n_in++;
    }
}

/* ---- the thread: what blocks ---- */

static void thread(void *arg)
{
    (void)arg;
    static uint8_t buf[2048];
    N.running = true;
    while (!N.stop) {
        bool busy = false;
        /* TCP */
        for (int i = 0; i < NTCP; i++) {
            tcp_t *c = &N.tcp[i];
            if (c->state == T_CONNECTING && !c->handle) {
                char host[16];
                /* the gateway is the board itself (its portal, say), as
                 * QEMU's is the computer it runs on */
                if (c->rip == NET_GW) lnx_copy(host, sizeof host, "127.0.0.1");
                else ip_str(c->rip, host, sizeof host);
                int h = aos_hal_tcp_connect(host, c->rport, 6000);
                lock();
                if (h > 0) {
                    c->handle = h;
                    c->state = T_OPEN;
                    c->syn_ack_due = true;
                } else {
                    c->rst_due = true;
                    c->handle = -1;
                }
                unlock();
                aos_hal_log(LX_TAG, "net: TCP to %s:%u %s", host, (unsigned)c->rport, h > 0 ? "open" : "refused");
                busy = true;
                continue;
            }
            if (c->state == T_OPEN || (c->state == T_CLOSING && c->handle > 0)) {
                /* the guest's bytes on */
                lock();
                uint32_t n = c->tx_h - c->tx_t;
                if (n > sizeof buf) n = sizeof buf;
                for (uint32_t k = 0; k < n; k++) buf[k] = c->tx[(c->tx_t + k) % TCP_TXB];
                unlock();
                if (n && c->handle > 0) {
                    int r = aos_hal_tcp_send(c->handle, buf, (int)n, 3000);
                    lock();
                    if (r > 0) c->tx_t += (uint32_t)r;
                    else c->w_fin = true;
                    unlock();
                    busy = true;
                }
                /* the world's back */
                lock();
                uint32_t room = TCP_RXB - (c->rx_h - c->rx_t);
                unlock();
                if (room >= sizeof buf && c->handle > 0 && !c->w_fin) {
                    int r = aos_hal_tcp_recv(c->handle, buf, sizeof buf, 2);
                    lock();
                    if (r > 0) {
                        for (int k = 0; k < r; k++) c->rx[(c->rx_h + (uint32_t)k) % TCP_RXB] = buf[k];
                        c->rx_h += (uint32_t)r;
                        busy = true;
                    } else if (r < 0) c->w_fin = true;
                    unlock();
                }
            }
            lock();
            bool drained = c->tx_h == c->tx_t;
            if (c->state == T_OPEN && c->g_fin && drained && c->handle > 0) {
                /* the guest is done sending: the world's side ends when it says so */
            }
            if ((c->state == T_CLOSING || c->state == T_DONE) && drained) {
                int h = c->handle;
                c->handle = 0;
                c->state = T_FREE;
                unlock();
                if (h > 0) aos_hal_tcp_close(h);
                continue;
            }
            unlock();
        }
        /* DNS answers */
        if (N.dns_handle > 0) {
            int r = aos_hal_udp_recv(N.dns_handle, buf, sizeof buf, 1, NULL, 0);
            if (r >= 12) {
                uint16_t id = be16(buf);
                lock();
                for (int i = 0; i < NDNS; i++)
                    if (N.dns[i].used && N.dns[i].id == id) {
                        udp_out(NET_DNS, 53, N.dns[i].gport, buf, (uint16_t)r);
                        N.dns[i].used = false;
                        break;
                    }
                unlock();
                busy = true;
            }
        }
        /* other datagrams */
        for (int i = 0; i < NUDP; i++) {
            udp_t *s = &N.udp[i];
            if (!s->used) continue;
            char from[24];
            int r = aos_hal_udp_recv(s->handle, buf, sizeof buf, 1, from, sizeof from);
            if (r > 0) {
                char *colon = strchr(from, ':');
                uint16_t port = colon ? (uint16_t)atoi(colon + 1) : 0;
                if (colon) *colon = 0;
                lock();
                udp_out(parse_ip(from), port, s->gport, buf, (uint16_t)r);
                unlock();
                busy = true;
            } else if ((uint32_t)aos_hal_uptime_ms() - s->last_ms > 60000) {
                aos_hal_tcp_close(s->handle);
                s->used = false;
            }
        }
        /* pings */
        for (int i = 0; i < NPING; i++) {
            ping_t *g = &N.ping[i];
            if (!g->used) continue;
            char host[16];
            ip_str(g->ip, host, sizeof host);
            int ms = aos_hal_ping(host, 2000);
            lock();
            if (ms >= 0) {
                uint8_t *f = frame_new(0x0800);
                if (f) {
                    uint8_t *o = ip_hdr(f, g->ip, NET_GUEST, 1, g->len);
                    memcpy(o, g->pkt, g->len);
                    o[0] = 0;
                    put16(o + 2, 0);
                    put16(o + 2, fold(sum16(o, g->len, 0)));
                    push((uint16_t)(34 + g->len));
                }
            }
            g->used = false;
            unlock();
            busy = true;
        }
        if (!busy) aos_hal_sleep_ms(3);
    }
    for (int i = 0; i < NTCP; i++)
        if (N.tcp[i].handle > 0) aos_hal_tcp_close(N.tcp[i].handle);
    for (int i = 0; i < NUDP; i++)
        if (N.udp[i].used) aos_hal_tcp_close(N.udp[i].handle);
    if (N.dns_handle > 0) aos_hal_tcp_close(N.dns_handle);
    N.running = false;
}

/* ---- on and off ---- */

bool lnx_net_start(rv32_host_t *host)
{
    if (N.on) return true;
    void *mx = N.mx;
    memset(&N, 0, sizeof N);
    N.mx = mx ? mx : aos_hal_mutex_create();
    N.q = lnx_psram_raw((size_t)QFRAMES * FRAME_MAX);
    bool ok = N.mx && N.q;
    for (int i = 0; ok && i < NTCP; i++) {
        N.tcp[i].tx = lnx_psram_raw(TCP_TXB);
        N.tcp[i].rx = lnx_psram_raw(TCP_RXB);
        ok = N.tcp[i].tx && N.tcp[i].rx;
    }
    aos_sys_info_t si;
    if (aos_hal_sys_info(&si) && si.net_dns[0]) lnx_copy(N.dns_server, sizeof N.dns_server, si.net_dns);
    else lnx_copy(N.dns_server, sizeof N.dns_server, si.net_gw[0] ? si.net_gw : "");
    N.dns_handle = ok ? aos_hal_udp_open(0, NULL) : 0;
    if (ok) {
        N.on = true;
        ok = aos_hal_thread_start("linux-net", thread, NULL, 6 * 1024, 4);
    }
    if (!ok) {
        lnx_net_stop();
        return false;
    }
    host->net_tx = from_guest;
    aos_hal_log(LX_TAG, "net: on, the name server %s", N.dns_server[0] ? N.dns_server : "(none)");
    return true;
}

void lnx_net_stop(void)
{
    if (N.running) {
        N.stop = true;
        for (int i = 0; i < 400 && N.running; i++) aos_hal_sleep_ms(10);
    }
    N.on = false;
    for (int i = 0; i < NTCP; i++) {
        free(N.tcp[i].tx);
        free(N.tcp[i].rx);
        N.tcp[i].tx = N.tcp[i].rx = NULL;
    }
    free(N.q);
    N.q = NULL;
    /* the mutex stays: the HAL has no way to free one */
}

void lnx_net_stats(uint32_t *in, uint32_t *out)
{
    *in = N.n_in;
    *out = N.n_out;
    N.n_in = N.n_out = 0;
}
