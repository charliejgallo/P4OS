/*
 * P4OS - network speakers: Google Cast (aos_netout.h).
 *
 * CASTV2 over TLS to port 8009: every message is a 32-bit big-endian length
 * and a protobuf CastMessage (version, source, destination, namespace, a
 * JSON payload), written and read by hand here, five fields. The device's
 * certificate is its own, signed by nobody this board knows, so the TLS is
 * not verified (AOS_TLS_UNVERIFIED): the speaker is on the local network and
 * the audio is the board's own.
 *
 * The session: CONNECT to receiver-0, LAUNCH the default media receiver
 * (app CC1AD845), CONNECT to the transport it reports, LOAD the board's live
 * WAV as a LIVE stream; it fetches it from aos_netout.c's server. Pings both
 * ways every five seconds. A MEDIA_STATUS that goes IDLE (someone cast
 * something else, or pressed stop) or a RECEIVER_STATUS without our app
 * ends the session, and the sound comes back to the board. When the board
 * is the one that stops, STOP closes the app on the device.
 */
#include "aos_netout.h"
#include "aos_tls.h"
#include "cJSON.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NS_CONN   "urn:x-cast:com.google.cast.tp.connection"
#define NS_HEART  "urn:x-cast:com.google.cast.tp.heartbeat"
#define NS_RECV   "urn:x-cast:com.google.cast.receiver"
#define NS_MEDIA  "urn:x-cast:com.google.cast.media"
#define APP_ID    "CC1AD845"            /* the Default Media Receiver */
#define SENDER    "sender-p4os"
#define MAX_MSG   65536

/* ---- the protobuf --------------------------------------------------------- */

static int put_varint(uint8_t *p, uint32_t v)
{
    int n = 0;
    while (v >= 0x80) { p[n++] = (uint8_t)(v | 0x80); v >>= 7; }
    p[n++] = (uint8_t)v;
    return n;
}

static int put_str(uint8_t *p, int field, const char *s)
{
    int n = 0;
    uint32_t l = (uint32_t)strlen(s);
    p[n++] = (uint8_t)(field << 3 | 2);
    n += put_varint(p + n, l);
    memcpy(p + n, s, l);
    return n + (int)l;
}

static bool cast_send(aos_tls_t *c, const char *src, const char *dst, const char *ns, const char *json)
{
    size_t need = strlen(src) + strlen(dst) + strlen(ns) + strlen(json) + 32;
    uint8_t *m = malloc(need + 4);
    if (!m) return false;
    uint8_t *p = m + 4;
    int n = 0;
    p[n++] = 1 << 3; p[n++] = 0;            /* protocol_version CASTV2_1_0 */
    n += put_str(p + n, 2, src);
    n += put_str(p + n, 3, dst);
    n += put_str(p + n, 4, ns);
    p[n++] = 5 << 3; p[n++] = 0;            /* payload_type STRING */
    n += put_str(p + n, 6, json);
    m[0] = (uint8_t)(n >> 24); m[1] = (uint8_t)(n >> 16); m[2] = (uint8_t)(n >> 8); m[3] = (uint8_t)n;
    bool ok = aos_tls_send(c, m, n + 4, 3000);
    free(m);
    return ok;
}

typedef struct {
    char src[64], dst[64], ns[64];
    char *payload;                          /* into the message's buffer, NUL-ended */
} msg_t;

static bool get_varint(const uint8_t *p, int len, int *off, uint32_t *v)
{
    *v = 0;
    for (int sh = 0; *off < len && sh < 35; sh += 7) {
        uint8_t b = p[(*off)++];
        *v |= (uint32_t)(b & 0x7F) << sh;
        if (!(b & 0x80)) return true;
    }
    return false;
}

static bool parse(uint8_t *p, int len, msg_t *m)
{
    memset(m, 0, sizeof *m);
    int off = 0;
    while (off < len) {
        uint32_t key, v;
        if (!get_varint(p, len, &off, &key)) return false;
        int field = (int)(key >> 3), wt = (int)(key & 7);
        if (wt == 0) {
            if (!get_varint(p, len, &off, &v)) return false;
        } else if (wt == 2) {
            if (!get_varint(p, len, &off, &v) || off + (int)v > len) return false;
            char *s = (char *)p + off;
            char *dst = field == 2 ? m->src : field == 3 ? m->dst : field == 4 ? m->ns : NULL;
            if (dst) {
                size_t l = v < 63 ? v : 63;
                memcpy(dst, s, l);
                dst[l] = 0;
            } else if (field == 6) {
                /* the payload is the last field: its end is free to NUL */
                memmove(p + off - 1, s, v);
                p[off - 1 + v] = 0;
                m->payload = (char *)p + off - 1;
            }
            off += (int)v;
        } else {
            return false;
        }
    }
    return true;
}

/* ---- the connection -------------------------------------------------------- */

typedef struct {
    aos_tls_t *tls;
    uint8_t   *buf;                         /* what came in, MAX_MSG, PSRAM */
    uint8_t   *one;                         /* the message being read, MAX_MSG, PSRAM */
    int        have;
} conn_t;

/* one message within timeout_ms: 1 got one, 0 none yet, -1 the connection is gone */
static int cast_recv(conn_t *k, msg_t *m, int timeout_ms)
{
    for (;;) {
        if (k->have >= 4) {
            uint32_t n = (uint32_t)k->buf[0] << 24 | (uint32_t)k->buf[1] << 16 | (uint32_t)k->buf[2] << 8 | k->buf[3];
            if (n > MAX_MSG - 8) return -1;
            if (k->have >= (int)n + 4) {
                memcpy(k->one, k->buf + 4, n);
                k->one[n] = 0;
                memmove(k->buf, k->buf + 4 + n, (size_t)(k->have - 4 - (int)n));
                k->have -= 4 + (int)n;
                return parse(k->one, (int)n, m) ? 1 : 0;
            }
        }
        if (k->have >= MAX_MSG) return -1;
        int r = aos_tls_recv(k->tls, k->buf + k->have, MAX_MSG - k->have, timeout_ms);
        if (r == AOS_TLS_TIMEOUT || r == 0) return 0;
        if (r < 0) return -1;
        k->have += r;
        timeout_ms = 10;
    }
}

static const char *jstr(const cJSON *o, const char *k)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k);
    return cJSON_IsString(v) ? v->valuestring : "";
}

int netout_cast_session(const netout_dev_t *d)
{
    if (!netout_my_ip()[0]) {
        netout_set_why("%s", "no-network");
        return -1;
    }
    conn_t k = { 0 };
    k.tls = aos_tls_new();
    k.buf = malloc(MAX_MSG);
    k.one = malloc(MAX_MSG);
    int ret = -1;
    if (!k.tls || !k.buf || !k.one) {
        netout_set_why("%s", "no-memory");
        goto out;
    }
    char why[96];
    int rc = aos_tls_open(k.tls, d->pub.host, d->pub.port, AOS_TLS_ENCRYPT | AOS_TLS_UNVERIFIED | AOS_TLS_NODELAY,
                          6000, why, sizeof why);
    if (rc != 0) {
        netout_set_why("unreachable:%d", rc);
        goto out_free;
    }
    cast_send(k.tls, SENDER, "receiver-0", NS_CONN, "{\"type\":\"CONNECT\"}");
    cast_send(k.tls, SENDER, "receiver-0", NS_RECV, "{\"type\":\"LAUNCH\",\"appId\":\"" APP_ID "\",\"requestId\":1}");

    char transport[64] = "", session[80] = "";
    bool loaded = false, playing = false;
    int req = 10;
    uint64_t t_start = aos_hal_uptime_ms(), t_ping = t_start, t_heard = t_start;
    char url[96];
    netout_stream_url(url, sizeof url);

    while (!netout_should_stop()) {
        uint64_t now = aos_hal_uptime_ms();
        if (now - t_ping > 5000) {
            t_ping = now;
            cast_send(k.tls, SENDER, "receiver-0", NS_HEART, "{\"type\":\"PING\"}");
        }
        if (now - t_heard > 20000) {
            netout_set_why("%s", "silent");
            goto out_close;
        }
        if (!loaded && now - t_start > 15000) {
            netout_set_why("%s", "not-launched");
            goto out_close;
        }
        if (loaded && !playing && netout_stream_fetched()) {
            playing = true;
            netout_playing();
        }
        msg_t m;
        int got = cast_recv(&k, &m, 100);
        if (got < 0) {
            netout_set_why("%s", "closed");
            goto out_close;
        }
        if (!got || !m.payload) continue;
        t_heard = now;
        cJSON *j = cJSON_Parse(m.payload);
        if (!j) continue;
        const char *type = jstr(j, "type");
        if (!strcmp(type, "PING")) {
            cast_send(k.tls, SENDER, m.src[0] ? m.src : "receiver-0", NS_HEART, "{\"type\":\"PONG\"}");
        } else if (!strcmp(type, "RECEIVER_STATUS")) {
            const cJSON *apps = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(j, "status"), "applications");
            const cJSON *ours = NULL, *a;
            cJSON_ArrayForEach(a, apps) if (!strcmp(jstr(a, "appId"), APP_ID)) ours = a;
            if (ours && !transport[0]) {
                snprintf(transport, sizeof transport, "%s", jstr(ours, "transportId"));
                snprintf(session, sizeof session, "%s", jstr(ours, "sessionId"));
                cast_send(k.tls, SENDER, transport, NS_CONN, "{\"type\":\"CONNECT\"}");
                char *load = malloc(800);
                if (load) {
                    snprintf(load, 800,
                             "{\"type\":\"LOAD\",\"requestId\":%d,\"autoplay\":true,\"currentTime\":0,"
                             "\"media\":{\"contentId\":\"%s\",\"contentType\":\"audio/wav\",\"streamType\":\"LIVE\","
                             "\"metadata\":{\"metadataType\":0,\"title\":\"P4OS\"}}}",
                             req++, url);
                    cast_send(k.tls, SENDER, transport, NS_MEDIA, load);
                    free(load);
                }
                loaded = true;
                aos_hal_log("netout", "%s: launched, loading %s", d->pub.name, url);
            } else if (!ours && transport[0]) {
                netout_set_why("%s", "stopped");        /* another app took the device */
                goto out_close;
            }
        } else if (!strcmp(type, "MEDIA_STATUS")) {
            const cJSON *st = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(j, "status"), 0);
            const char *ps = st ? jstr(st, "playerState") : "";
            const char *idle = st ? jstr(st, "idleReason") : "";
            if (!strcmp(ps, "IDLE") && idle[0]) {
                netout_set_why("%s", !strcmp(idle, "ERROR") ? "media-error" : "stopped");
                cJSON_Delete(j);
                goto out_close;
            }
        } else if (!strcmp(type, "LOAD_FAILED") || !strcmp(type, "LAUNCH_ERROR") || !strcmp(type, "INVALID_REQUEST")) {
            netout_set_why("refused:%s", type);
            cJSON_Delete(j);
            goto out_close;
        }
        cJSON_Delete(j);
    }
    ret = 0;
    if (session[0]) {
        char stop[160];
        snprintf(stop, sizeof stop, "{\"type\":\"STOP\",\"sessionId\":\"%s\",\"requestId\":%d}", session, req++);
        cast_send(k.tls, SENDER, "receiver-0", NS_RECV, stop);
    }
out_close:
    cast_send(k.tls, SENDER, "receiver-0", NS_CONN, "{\"type\":\"CLOSE\"}");
    aos_tls_close(k.tls);
out_free:
out:
    free(k.buf);
    free(k.one);
    if (k.tls) aos_tls_free(k.tls);
    return ret;
}
