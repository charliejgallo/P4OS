/*
 * P4OS - network speakers: finding them (aos_netout.h).
 *
 * mDNS, by hand: one query for _googlecast._tcp.local and _raop._tcp.local
 * sent to 224.0.0.251:5353 from a port of our own. A query that does not
 * come from 5353 is a "legacy unicast" one (RFC 6762, 6.7): every responder
 * answers it straight to that port, with the SRV, TXT and A records in the
 * same packet. So it works beside the board's own mDNS (which holds 5353),
 * in the simulator too, and needs no browse API. A responder that leaves the
 * SRV or the address out of its answer is asked again by name.
 *
 * SSDP: an M-SEARCH for urn:schemas-upnp-org:device:MediaRenderer:1 to
 * 239.255.255.250:1900, also from a port of our own; the answers come back
 * there with the LOCATION of each one's description, which aos_netout.c then
 * reads (netout_dlna_describe).
 */
#include "aos_netout.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MDNS_ADDR   "224.0.0.251"
#define SSDP_ADDR   "239.255.255.250"
#define LISTEN_MS   2600

void netout_txt_get(const char *txt, const char *key, char *out, size_t n)
{
    out[0] = 0;
    size_t kl = strlen(key);
    const char *p = txt;
    while (p && *p) {
        if (!strncmp(p, key, kl) && p[kl] == '=') {
            p += kl + 1;
            size_t i = 0;
            while (p[i] && p[i] != ';' && i + 1 < n) { out[i] = p[i]; i++; }
            out[i] = 0;
            return;
        }
        p = strchr(p, ';');
        if (p) p++;
    }
}

/* ---- mDNS ------------------------------------------------------------------- */

static int put_name(uint8_t *p, const char *name)
{
    int n = 0;
    while (*name) {
        const char *dot = strchr(name, '.');
        int l = dot ? (int)(dot - name) : (int)strlen(name);
        p[n++] = (uint8_t)l;
        memcpy(p + n, name, (size_t)l);
        n += l;
        name += l;
        if (*name == '.') name++;
    }
    p[n++] = 0;
    return n;
}

/* a name at 'off', compression followed; its length in the record, or -1 */
static int get_name(const uint8_t *m, int len, int off, char *out, int n)
{
    int o = 0, used = -1, hops = 0;
    out[0] = 0;
    while (off < len) {
        uint8_t l = m[off];
        if ((l & 0xC0) == 0xC0) {
            if (off + 1 >= len || ++hops > 16) return -1;
            if (used < 0) used = off + 2;
            off = ((l & 0x3F) << 8) | m[off + 1];
            continue;
        }
        if (l == 0) {
            if (used < 0) used = off + 1;
            if (o > 0 && out[o - 1] == '.') out[o - 1] = 0;
            return used;
        }
        if (off + 1 + l > len) return -1;
        for (int i = 0; i < l && o < n - 2; i++) out[o++] = (char)m[off + 1 + i];
        if (o < n - 1) out[o++] = '.';
        out[o] = 0;
        off += 1 + l;
    }
    return -1;
}

typedef struct {
    char inst[128];     /* "AABB..@Living._raop._tcp.local" */
    char target[96];
    uint16_t port;
    char txt[200];
    int kind;
} svc_t;

typedef struct { char host[96]; char ip[16]; } arec_t;

static svc_t  s_svc[NETOUT_MAX_DEVS];
static int    s_nsvc;
static arec_t s_a[NETOUT_MAX_DEVS];
static int    s_na;

static svc_t *svc_get(const char *inst)
{
    for (int i = 0; i < s_nsvc; i++) if (!strcasecmp(s_svc[i].inst, inst)) return &s_svc[i];
    if (s_nsvc == NETOUT_MAX_DEVS) return NULL;
    svc_t *s = &s_svc[s_nsvc++];
    memset(s, 0, sizeof *s);
    snprintf(s->inst, sizeof s->inst, "%s", inst);
    s->kind = strstr(inst, "._googlecast._tcp") ? AOS_NETOUT_CAST : AOS_NETOUT_AIRPLAY;
    return s;
}

static void mdns_parse(const uint8_t *m, int len)
{
    if (len < 12) return;
    int qd = (m[4] << 8) | m[5];
    int rr = ((m[6] << 8) | m[7]) + ((m[8] << 8) | m[9]) + ((m[10] << 8) | m[11]);
    int off = 12;
    char name[128], tmp[128];
    for (int i = 0; i < qd; i++) {
        off = get_name(m, len, off, name, sizeof name);
        if (off < 0 || off + 4 > len) return;
        off += 4;
    }
    for (int i = 0; i < rr; i++) {
        off = get_name(m, len, off, name, sizeof name);
        if (off < 0 || off + 10 > len) return;
        int type = (m[off] << 8) | m[off + 1];
        int rdlen = (m[off + 8] << 8) | m[off + 9];
        int rd = off + 10;
        if (rd + rdlen > len) return;
        if (type == 12) {                               /* PTR: the service -> an instance */
            if (strstr(name, "_googlecast._tcp") || strstr(name, "_raop._tcp"))
                if (get_name(m, len, rd, tmp, sizeof tmp) > 0) svc_get(tmp);
        } else if (type == 33 && rdlen > 6) {           /* SRV */
            svc_t *s = (strstr(name, "_googlecast._tcp") || strstr(name, "_raop._tcp")) ? svc_get(name) : NULL;
            if (s) {
                s->port = (uint16_t)((m[rd + 4] << 8) | m[rd + 5]);
                get_name(m, len, rd + 6, s->target, sizeof s->target);
            }
        } else if (type == 16) {                        /* TXT */
            svc_t *s = (strstr(name, "_googlecast._tcp") || strstr(name, "_raop._tcp")) ? svc_get(name) : NULL;
            if (s) {
                int o = 0, p = rd;
                s->txt[0] = 0;
                while (p < rd + rdlen) {
                    int l = m[p++];
                    if (p + l > rd + rdlen) break;
                    if (o && o < (int)sizeof s->txt - 1) s->txt[o++] = ';';
                    for (int k = 0; k < l && o < (int)sizeof s->txt - 1; k++) s->txt[o++] = (char)m[p + k] == ';' ? ',' : (char)m[p + k];
                    s->txt[o] = 0;
                    p += l;
                }
            }
        } else if (type == 1 && rdlen == 4 && s_na < NETOUT_MAX_DEVS) {     /* A */
            int k = 0;
            while (k < s_na && strcasecmp(s_a[k].host, name)) k++;
            if (k == s_na) s_na++;
            aos_fmt_cut(s_a[k].host, sizeof s_a[k].host, "%s", name);
            snprintf(s_a[k].ip, sizeof s_a[k].ip, "%u.%u.%u.%u", m[rd], m[rd + 1], m[rd + 2], m[rd + 3]);
        }
        off = rd + rdlen;
    }
}

static int mdns_query(uint8_t *q, const char *const *names, const int *types, int n)
{
    memset(q, 0, 12);
    q[1] = 0x2A;                    /* an id: echoed in a legacy unicast answer */
    q[5] = (uint8_t)n;
    int off = 12;
    for (int i = 0; i < n; i++) {
        off += put_name(q + off, names[i]);
        q[off++] = 0; q[off++] = (uint8_t)types[i];
        q[off++] = 0; q[off++] = 1;
    }
    return off;
}

/* ---- SSDP -------------------------------------------------------------------- */

typedef struct { char usn[96]; char location[160]; char from[24]; } ssdp_t;
static ssdp_t s_ssdp[NETOUT_MAX_DEVS];
static int    s_nssdp;

static void header_get(const char *msg, const char *name, char *out, size_t n)
{
    out[0] = 0;
    size_t nl = strlen(name);
    for (const char *p = msg; p && *p; p = strchr(p, '\n') ? strchr(p, '\n') + 1 : NULL) {
        if (!strncasecmp(p, name, nl) && p[nl] == ':') {
            p += nl + 1;
            while (*p == ' ') p++;
            size_t i = 0;
            while (p[i] && p[i] != '\r' && p[i] != '\n' && i + 1 < n) { out[i] = p[i]; i++; }
            out[i] = 0;
            return;
        }
    }
}

static void ssdp_parse(const char *msg, const char *from)
{
    char loc[160], usn[160];
    header_get(msg, "LOCATION", loc, sizeof loc);
    header_get(msg, "USN", usn, sizeof usn);
    if (!loc[0] || !usn[0] || !strstr(msg, "MediaRenderer")) return;
    char *cc = strstr(usn, "::");
    if (cc) *cc = 0;
    for (int i = 0; i < s_nssdp; i++) if (!strcmp(s_ssdp[i].usn, usn)) return;
    if (s_nssdp == NETOUT_MAX_DEVS) return;
    ssdp_t *s = &s_ssdp[s_nssdp++];
    aos_fmt_cut(s->usn, sizeof s->usn, "%s", usn);
    snprintf(s->location, sizeof s->location, "%s", loc);
    aos_fmt_cut(s->from, sizeof s->from, "%s", from);
}

/* ---- one round ---------------------------------------------------------------- */

static void host_of_url(const char *url, char *host, size_t n, uint16_t *port)
{
    host[0] = 0;
    *port = 80;
    const char *p = strstr(url, "://");
    p = p ? p + 3 : url;
    size_t i = 0;
    while (p[i] && p[i] != ':' && p[i] != '/' && i + 1 < n) { host[i] = p[i]; i++; }
    host[i] = 0;
    if (p[i] == ':') *port = (uint16_t)atoi(p + i + 1);
}

/* The simulator's tests (P4_SIM_NETOUT_LOCAL=1): the queries go to
 * 127.0.0.1 only, where tools/fake_*.py answer, and only a device whose
 * name starts with "Fake" is kept. Nothing reaches the network's real
 * speakers, televisions or amplifiers. */
static bool local_only(void)
{
#ifdef AOS_SIM
    const char *e = getenv("P4_SIM_NETOUT_LOCAL");
    return e && e[0] == '1';
#else
    return false;
#endif
}

static void report(void (*found)(const netout_dev_t *d), const netout_dev_t *d)
{
    /* a DLNA one is named by its description, read later: by its address */
    if (local_only() && strncmp(d->pub.name, "Fake", 4) &&
        !(d->pub.kind == AOS_NETOUT_DLNA && !strcmp(d->pub.host, "127.0.0.1")))
        return;
    found(d);
}

void netout_discover(void (*found)(const netout_dev_t *d))
{
    s_nsvc = s_na = s_nssdp = 0;
    const char *mdns_to = local_only() ? "127.0.0.1" : MDNS_ADDR;
    const char *ssdp_to = local_only() ? "127.0.0.1" : SSDP_ADDR;
    int mu = aos_hal_udp_open(0, NULL), su = aos_hal_udp_open(0, NULL);
    uint8_t *buf = malloc(1500);
    if (!buf || mu <= 0 || su <= 0) {
        aos_hal_log("netout", "search: no socket (%d, %d)", mu, su);
        goto out;
    }
    static const char *const names[] = { "_googlecast._tcp.local", "_raop._tcp.local" };
    static const int types[] = { 12, 12 };
    int ql = mdns_query(buf, names, types, 2);
    aos_hal_udp_send(mu, mdns_to, 5353, buf, ql);
    static const char ms[] =
        "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 2\r\n"
        "ST: urn:schemas-upnp-org:device:MediaRenderer:1\r\n\r\n";
    aos_hal_udp_send(su, ssdp_to, 1900, ms, (int)sizeof ms - 1);

    uint64_t t0 = aos_hal_uptime_ms();
    bool again = false;
    while (aos_hal_uptime_ms() - t0 < LISTEN_MS) {
        char from[48];
        int n = aos_hal_udp_recv(mu, buf, 1500, 40, from, sizeof from);
        if (n > 0) mdns_parse(buf, n);
        n = aos_hal_udp_recv(su, buf, 1499, 40, from, sizeof from);
        if (n > 0) {
            buf[n] = 0;
            ssdp_parse((const char *)buf, from);
        }
        /* halfway: the queries again (a packet lost on Wi-Fi), and the
         * instances still without their SRV asked by name */
        if (!again && aos_hal_uptime_ms() - t0 > LISTEN_MS / 2) {
            again = true;
            aos_hal_udp_send(mu, mdns_to, 5353, buf, mdns_query(buf, names, types, 2));
            aos_hal_udp_send(su, ssdp_to, 1900, ms, (int)sizeof ms - 1);
            for (int i = 0; i < s_nsvc; i++) {
                if (s_svc[i].port && s_svc[i].txt[0]) continue;
                const char *nm[2] = { s_svc[i].inst, s_svc[i].inst };
                const int ty[2] = { 33, 16 };
                aos_hal_udp_send(mu, mdns_to, 5353, buf, mdns_query(buf, nm, ty, 2));
            }
        }
    }

    /* the mDNS ones */
    for (int i = 0; i < s_nsvc; i++) {
        svc_t *s = &s_svc[i];
        const char *ip = "";
        for (int k = 0; k < s_na; k++) if (!strcasecmp(s_a[k].host, s->target)) ip = s_a[k].ip;
        if (!s->port || !ip[0]) continue;
        netout_dev_t d;
        memset(&d, 0, sizeof d);
        d.pub.kind = (uint8_t)s->kind;
        snprintf(d.pub.host, sizeof d.pub.host, "%s", ip);
        d.pub.port = s->port;
        snprintf(d.txt, sizeof d.txt, "%s", s->txt);
        d.pub.usable = true;
        char label[96];
        aos_fmt_cut(label, sizeof label, "%s", s->inst);
        char *svc = strstr(label, "._");
        if (svc) *svc = 0;
        if (s->kind == AOS_NETOUT_CAST) {
            char fn[64], id[48];
            netout_txt_get(s->txt, "fn", fn, sizeof fn);
            netout_txt_get(s->txt, "id", id, sizeof id);
            aos_fmt_cut(d.pub.name, sizeof d.pub.name, "%s", fn[0] ? fn : label);
            aos_fmt_cut(d.pub.id, sizeof d.pub.id, "cast:%s", id[0] ? id : label);
        } else {
            char *at = strchr(label, '@');
            aos_fmt_cut(d.pub.name, sizeof d.pub.name, "%s", at ? at + 1 : label);
            if (at) *at = 0;
            aos_fmt_cut(d.pub.id, sizeof d.pub.id, "airplay:%s", label);
            /* what this sender can do: in the clear (et=0) or the RSA kind of
             * encryption (et=1, aos_netout_raop.c), UDP, ALAC (cn=1); FairPlay
             * (3, 5) and MFi (4) are Apple's own */
            char et[32], tp[32], cn[32];
            netout_txt_get(s->txt, "et", et, sizeof et);
            netout_txt_get(s->txt, "tp", tp, sizeof tp);
            netout_txt_get(s->txt, "cn", cn, sizeof cn);
            if (et[0] && !strchr(et, '0') && !strchr(et, '1')) {
                d.pub.usable = false;
                snprintf(d.pub.why, sizeof d.pub.why, "%s", "encrypted");
            } else if (tp[0] && !strstr(tp, "UDP")) {
                d.pub.usable = false;
                snprintf(d.pub.why, sizeof d.pub.why, "%s", "no-udp");
            } else if (cn[0] && !strchr(cn, '1')) {
                d.pub.usable = false;
                snprintf(d.pub.why, sizeof d.pub.why, "%s", "no-alac");
            }
        }
        report(found, &d);
    }
    /* the SSDP ones: named and made usable once their description is read */
    for (int i = 0; i < s_nssdp; i++) {
        netout_dev_t d;
        memset(&d, 0, sizeof d);
        d.pub.kind = AOS_NETOUT_DLNA;
        aos_fmt_cut(d.pub.id, sizeof d.pub.id, "dlna:%s", s_ssdp[i].usn + (strncmp(s_ssdp[i].usn, "uuid:", 5) ? 0 : 5));
        snprintf(d.location, sizeof d.location, "%s", s_ssdp[i].location);
        host_of_url(d.location, d.pub.host, sizeof d.pub.host, &d.pub.port);
        snprintf(d.pub.name, sizeof d.pub.name, "%s", d.pub.host);
        d.pub.usable = true;
        report(found, &d);
    }
out:
    free(buf);
    if (mu > 0) aos_hal_tcp_close(mu);
    if (su > 0) aos_hal_tcp_close(su);
}
