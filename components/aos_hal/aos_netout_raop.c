/*
 * P4OS - network speakers: AirPlay 1, RAOP (aos_netout.h).
 *
 * The sender's half of the protocol the iTunes of 2008 spoke, which AirPlay
 * receivers still take: RTSP over TCP to the port the device announces
 * (ANNOUNCE with the stream's SDP, SETUP with our control and timing ports,
 * RECORD, SET_PARAMETER for the volume, TEARDOWN), and the audio over UDP.
 *
 * The audio: 44.1 kHz stereo in packets of 352 frames, each an RTP packet
 * (version 2, payload type 96, the first with the marker) carrying one ALAC
 * frame in its "not compressed" form: a 23-bit header, the 16-bit samples
 * big-endian, an end tag. No codec. The core hands it stereo at 44.1 kHz
 * already (aos_netout.c).
 *
 * Encryption (2026-12-08): a receiver that takes it in the clear (et=0 in
 * its TXT) gets it so. One that asks for the RSA kind (et=1: AirPort
 * Express and the receivers of its time) gets an AES-128 key and IV made
 * for the session, the key sent in the ANNOUNCE encrypted with RSA-OAEP
 * (SHA-1) under the public key every such receiver holds the private half
 * of (the AirPort Express's, published with the free receivers, as
 * shairport-sync), and each packet's ALAC in AES-128-CBC from that IV,
 * the last bytes short of a block left clear, as iTunes did. FairPlay
 * (et=3, 5) and MFi (et=4) are Apple's own and not done: those receivers
 * stay unusable (aos_netout_disc.c).
 *
 * The clock: an NTP-format time of our own (the uptime, from 1900 plus an
 * offset). Once a second a sync packet to the device's control port says
 * which RTP timestamp is due at which of our NTP times, latency included;
 * the device asks our timing port what our clock says and we answer with
 * the three times. A packet it missed it asks for again (0xd5), and it goes
 * back from the last 256 kept (~2 s).
 *
 * The volume is the receiver's (SET_PARAMETER, in dB from -30 to 0, -144
 * silent), set from the board's slider whenever it moves; the samples go
 * as the mixer made them (netout_sample_gain(false)).
 */
#include "aos_netout.h"

#include "mbedtls/aes.h"
#include "mbedtls/base64.h"
#include "mbedtls/rsa.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FRAMES      352                 /* per packet */
#define OUT_RATE    44100
#define LATENCY     88200               /* 2 s, the protocol's usual; plus what the device adds */
#define HISTORY     256                 /* packets kept for resends */
#define ALAC_BYTES  1412                /* 23 bits + 352 * 32 + 3, rounded up */
#define PKT_BYTES   (12 + ALAC_BYTES)
#define CTL_PORT    6001                /* ours, for sync and resends */
#define TIM_PORT    6002                /* ours, for the timing answers */
#define NTP_EPOCH   0x83AA7E80u         /* 1900 -> 1970, so the times look like times */

/* ---- the RSA kind of encryption (et=1) ---------------------------------------------- */

/* The receivers' public key: the AirPort Express's 2048-bit modulus, e = 65537 */
static const uint8_t AIRPORT_N[256] = {
    0xe7, 0xd7, 0x44, 0xf2, 0xa2, 0xe2, 0x78, 0x8b, 0x6c, 0x1f, 0x55, 0xa0, 0x8e, 0xb7, 0x05, 0x44,
    0xa8, 0xfa, 0x79, 0x45, 0xaa, 0x8b, 0xe6, 0xc6, 0x2c, 0xe5, 0xf5, 0x1c, 0xbd, 0xd4, 0xdc, 0x68,
    0x42, 0xfe, 0x3d, 0x10, 0x83, 0xdd, 0x2e, 0xde, 0xc1, 0xbf, 0xd4, 0x25, 0x2d, 0xc0, 0x2e, 0x6f,
    0x39, 0x8b, 0xdf, 0x0e, 0x61, 0x48, 0xea, 0x84, 0x85, 0x5e, 0x2e, 0x44, 0x2d, 0xa6, 0xd6, 0x26,
    0x64, 0xf6, 0x74, 0xa1, 0xf3, 0x04, 0x92, 0x9a, 0xde, 0x4f, 0x68, 0x93, 0xef, 0x2d, 0xf6, 0xe7,
    0x11, 0xa8, 0xc7, 0x7a, 0x0d, 0x91, 0xc9, 0xd9, 0x80, 0x82, 0x2e, 0x50, 0xd1, 0x29, 0x22, 0xaf,
    0xea, 0x40, 0xea, 0x9f, 0x0e, 0x14, 0xc0, 0xf7, 0x69, 0x38, 0xc5, 0xf3, 0x88, 0x2f, 0xc0, 0x32,
    0x3d, 0xd9, 0xfe, 0x55, 0x15, 0x5f, 0x51, 0xbb, 0x59, 0x21, 0xc2, 0x01, 0x62, 0x9f, 0xd7, 0x33,
    0x52, 0xd5, 0xe2, 0xef, 0xaa, 0xbf, 0x9b, 0xa0, 0x48, 0xd7, 0xb8, 0x13, 0xa2, 0xb6, 0x76, 0x7f,
    0x6c, 0x3c, 0xcf, 0x1e, 0xb4, 0xce, 0x67, 0x3d, 0x03, 0x7b, 0x0d, 0x2e, 0xa3, 0x0c, 0x5f, 0xff,
    0xeb, 0x06, 0xf8, 0xd0, 0x8a, 0xdd, 0xe4, 0x09, 0x57, 0x1a, 0x9c, 0x68, 0x9f, 0xef, 0x10, 0x72,
    0x88, 0x55, 0xdd, 0x8c, 0xfb, 0x9a, 0x8b, 0xef, 0x5c, 0x89, 0x43, 0xef, 0x3b, 0x5f, 0xaa, 0x15,
    0xdd, 0xe6, 0x98, 0xbe, 0xdd, 0xf3, 0x59, 0x96, 0x03, 0xeb, 0x3e, 0x6f, 0x61, 0x37, 0x2b, 0xb6,
    0x28, 0xf6, 0x55, 0x9f, 0x59, 0x9a, 0x78, 0xbf, 0x50, 0x06, 0x87, 0xaa, 0x7f, 0x49, 0x76, 0xc0,
    0x56, 0x2d, 0x41, 0x29, 0x56, 0xf8, 0x98, 0x9e, 0x18, 0xa6, 0x35, 0x5b, 0xd8, 0x15, 0x97, 0x82,
    0x5e, 0x0f, 0xc8, 0x75, 0x34, 0x3e, 0xc7, 0x82, 0x11, 0x76, 0x25, 0xcd, 0xbf, 0x98, 0x44, 0x7b,
};
static const uint8_t AIRPORT_E[3] = { 0x01, 0x00, 0x01 };

static int rng(void *ctx, unsigned char *out, size_t n)
{
    (void)ctx;
    aos_hal_random(out, n);
    return 0;
}

/* the session's key under the receivers' public key, and the IV, in base64
 * for the SDP (no padding, as iTunes sent them) */
static bool rsa_key_sdp(const uint8_t key[16], const uint8_t iv[16], char *out, size_t n)
{
    mbedtls_rsa_context rsa;
    mbedtls_rsa_init(&rsa);
    uint8_t enc[256];
    bool ok = mbedtls_rsa_set_padding(&rsa, MBEDTLS_RSA_PKCS_V21, MBEDTLS_MD_SHA1) == 0 &&
              mbedtls_rsa_import_raw(&rsa, AIRPORT_N, sizeof AIRPORT_N, NULL, 0, NULL, 0, NULL, 0, AIRPORT_E,
                                     sizeof AIRPORT_E) == 0 &&
              mbedtls_rsa_complete(&rsa) == 0 &&
              mbedtls_rsa_rsaes_oaep_encrypt(&rsa, rng, NULL, NULL, 0, 16, key, enc) == 0;
    mbedtls_rsa_free(&rsa);
    if (!ok) return false;
    char k64[360], iv64[32];
    size_t kl = 0, il = 0;
    if (mbedtls_base64_encode((unsigned char *)k64, sizeof k64, &kl, enc, sizeof enc) ||
        mbedtls_base64_encode((unsigned char *)iv64, sizeof iv64, &il, iv, 16))
        return false;
    while (kl && k64[kl - 1] == '=') k64[--kl] = 0;
    while (il && iv64[il - 1] == '=') iv64[--il] = 0;
    return snprintf(out, n, "a=rsaaeskey:%s\r\na=aesiv:%s\r\n", k64, iv64) < (int)n;
}

/* ---- ALAC, not compressed -------------------------------------------------------- */

/* bits, most significant first, through a 64-bit accumulator: whole bytes
 * out as they fill (the header is 23 bits, so every sample after it is
 * seven bits off the bytes) */
typedef struct { uint8_t *p; uint64_t acc; int n; } bw_t;

static inline void bits(bw_t *w, uint32_t v, int n)
{
    w->acc = (w->acc << n) | (v & ((1u << n) - 1u));
    w->n += n;
    while (w->n >= 8) {
        w->n -= 8;
        *w->p++ = (uint8_t)(w->acc >> w->n);
    }
}

static int alac_frame(uint8_t *out, const int16_t *stereo, int frames)
{
    bw_t w = { out, 0, 0 };
    bits(&w, 1, 3);                     /* two channels */
    bits(&w, 0, 4);
    bits(&w, 0, 8);
    bits(&w, 0, 4);
    bits(&w, 0, 1);                     /* no sample count: a whole frame */
    bits(&w, 0, 2);
    bits(&w, 1, 1);                     /* not compressed */
    for (int i = 0; i < frames * 2; i++) bits(&w, (uint16_t)stereo[i], 16);
    bits(&w, 7, 3);                     /* the end */
    if (w.n) *w.p++ = (uint8_t)(w.acc << (8 - w.n));
    return (int)(w.p - out);
}

/* ---- RTSP -------------------------------------------------------------------- */

typedef struct {
    int      tcp;
    int      cseq;
    char     url[96];
    char     session[64];
    char     ci[20];                    /* Client-Instance / DACP-ID */
    uint32_t active_remote;
} rtsp_t;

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

/* one request; the status (200 good, < 0 the connection), its head in 'resp' */
static int rtsp(rtsp_t *r, const char *method, const char *uri, const char *extra, const char *ctype,
                const char *body, char *resp, size_t resp_n)
{
    char *req = malloc(2048);
    if (!req) return -1;
    int n = snprintf(req, 2048,
                     "%s %s RTSP/1.0\r\nCSeq: %d\r\nUser-Agent: iTunes/7.6.2 (Windows; N;)\r\n"
                     "Client-Instance: %s\r\nDACP-ID: %s\r\nActive-Remote: %u\r\n%s%s%s",
                     method, uri, ++r->cseq, r->ci, r->ci, (unsigned)r->active_remote,
                     r->session[0] ? "Session: " : "", r->session, r->session[0] ? "\r\n" : "");
    if (extra) n += snprintf(req + n, 2048 - (size_t)n, "%s", extra);
    if (body) n += snprintf(req + n, 2048 - (size_t)n, "Content-Type: %s\r\nContent-Length: %d\r\n\r\n%s",
                            ctype, (int)strlen(body), body);
    else n += snprintf(req + n, 2048 - (size_t)n, "\r\n");
    int sent = aos_hal_tcp_send(r->tcp, req, n, 4000);
    free(req);
    if (sent != n) return -1;
    size_t got = 0;
    resp[0] = 0;
    uint64_t t0 = aos_hal_uptime_ms();
    while (!strstr(resp, "\r\n\r\n")) {
        if (got + 1 >= resp_n || aos_hal_uptime_ms() - t0 > 6000) return -1;
        int k = aos_hal_tcp_recv(r->tcp, resp + got, (int)(resp_n - 1 - got), 500);
        if (k < 0) return -1;
        got += (size_t)k;
        resp[got] = 0;
    }
    /* a body, if any, read and dropped */
    char cl[16];
    header_get(resp, "Content-Length", cl, sizeof cl);
    int want = atoi(cl) - (int)(got - (size_t)(strstr(resp, "\r\n\r\n") + 4 - resp));
    char sink[256];
    while (want > 0) {
        int k = aos_hal_tcp_recv(r->tcp, sink, want < (int)sizeof sink ? want : (int)sizeof sink, 1000);
        if (k <= 0) break;
        want -= k;
    }
    int code = 0;
    if (sscanf(resp, "RTSP/1.0 %d", &code) != 1) return -1;
    return code;
}

/* ---- times --------------------------------------------------------------------- */

static uint64_t ntp_now(void)
{
    uint64_t us = aos_hal_uptime_us();
    uint64_t sec = us / 1000000u + NTP_EPOCH;
    uint64_t frac = ((us % 1000000u) << 32) / 1000000u;
    return sec << 32 | frac;
}

static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static void put64(uint8_t *p, uint64_t v) { put32(p, (uint32_t)(v >> 32)); put32(p + 4, (uint32_t)v); }

/* the board's slider as the receiver's dB: its square, so 50 % is -12 dB */
static float volume_db(int v)
{
    if (v <= 0) return -144.0f;
    float g = (float)v / 100.0f;
    float db = 20.0f * log10f(g * g);
    return db < -30.0f ? -30.0f : db;
}

/* ---- the session ---------------------------------------------------------------- */

typedef struct {
    rtsp_t   r;
    int      audio, ctl, tim;           /* our UDP handles */
    int      dev_audio, dev_ctl, dev_tim;
    uint16_t seq;
    uint32_t ts;
    uint32_t ssrc;
    uint32_t latency;
    uint8_t *hist;                      /* HISTORY packets, PSRAM */
    uint16_t hist_len[HISTORY];
    bool     rsa;                       /* et=1: each packet's ALAC in AES-128-CBC */
    uint8_t  key[16], iv[16];
    mbedtls_aes_context aes;
} raop_t;

static void answer_timing(raop_t *a, const char *host)
{
    uint8_t q[64];
    char from[48];
    int n;
    while ((n = aos_hal_udp_recv(a->tim, q, sizeof q, 0, from, sizeof from)) >= 32) {
        if (q[1] != 0xd2) continue;
        uint64_t rx = ntp_now();
        uint8_t r[32] = { 0x80, 0xd3, 0x00, 0x07 };
        memcpy(r + 8, q + 24, 8);       /* their send time is our reference */
        put64(r + 16, rx);
        put64(r + 24, ntp_now());
        int port = atoi(strchr(from, ':') ? strchr(from, ':') + 1 : "0");
        aos_hal_udp_send(a->tim, host, port ? port : a->dev_tim, r, 32);
    }
}

static void answer_resends(raop_t *a, const char *host)
{
    uint8_t q[64];
    char from[48];
    int n;
    while ((n = aos_hal_udp_recv(a->ctl, q, sizeof q, 0, from, sizeof from)) >= 8) {
        if ((q[1] & 0x7F) != 0x55) continue;        /* 0xd5: please send these again */
        uint16_t first = (uint16_t)(q[4] << 8 | q[5]), count = (uint16_t)(q[6] << 8 | q[7]);
        for (uint16_t i = 0; i < count && i < 64; i++) {
            uint16_t s = (uint16_t)(first + i);
            int slot = s % HISTORY;
            const uint8_t *pkt = a->hist + (size_t)slot * PKT_BYTES;
            if (!a->hist_len[slot] || ((pkt[2] << 8) | pkt[3]) != s) continue;
            uint8_t out[4 + PKT_BYTES];
            out[0] = 0x80; out[1] = 0xd6; out[2] = 0x00; out[3] = 0x01;
            memcpy(out + 4, pkt, a->hist_len[slot]);
            aos_hal_udp_send(a->ctl, host, a->dev_ctl, out, 4 + a->hist_len[slot]);
        }
    }
}

static void send_sync(raop_t *a, const char *host, bool first)
{
    uint8_t p[20] = { first ? 0x90 : 0x80, 0xd4, 0x00, 0x07 };
    put32(p + 4, a->ts - a->latency);   /* what plays now */
    put64(p + 8, ntp_now());
    put32(p + 16, a->ts);               /* what is being sent now */
    aos_hal_udp_send(a->ctl, host, a->dev_ctl, p, sizeof p);
}

static int port_of(const char *transport, const char *key)
{
    const char *p = strstr(transport, key);
    return p ? atoi(p + strlen(key)) : 0;
}

int netout_raop_session(const netout_dev_t *d)
{
    const char *host = d->pub.host;
    raop_t *a = calloc(1, sizeof *a);
    int ret = -1;
    char *resp = malloc(2048);
    if (!a || !resp) {
        netout_set_why("%s", "no-memory");
        free(a);
        free(resp);
        return -1;
    }
    a->hist = malloc((size_t)HISTORY * PKT_BYTES);
    if (!a->hist) {
        netout_set_why("%s", "no-memory");
        goto out;
    }
    netout_sample_gain(false);

    uint32_t rnd = (uint32_t)aos_hal_uptime_us() * 2654435761u;
    snprintf(a->r.ci, sizeof a->r.ci, "%08X%08X", (unsigned)rnd, (unsigned)(rnd ^ 0x5A5A1234u));
    a->r.active_remote = rnd & 0x7FFFFFFF;
    a->ssrc = rnd;
    a->seq = (uint16_t)(rnd >> 7);
    a->ts = rnd ^ 0x12345;
    a->latency = LATENCY;
    snprintf(a->r.url, sizeof a->r.url, "rtsp://%s/%u", netout_my_ip(), (unsigned)(rnd >> 1));

    a->r.tcp = aos_hal_tcp_connect(host, d->pub.port, 5000);
    if (a->r.tcp <= 0) {
        netout_set_why("unreachable:%d", a->r.tcp);
        a->r.tcp = 0;
        goto out;
    }
    a->ctl = aos_hal_udp_open(CTL_PORT, NULL);
    a->tim = aos_hal_udp_open(TIM_PORT, NULL);
    a->audio = aos_hal_udp_open(0, NULL);
    if (a->ctl <= 0 || a->tim <= 0 || a->audio <= 0) {
        netout_set_why("%s", "no-ports");
        goto out;
    }

    int st = rtsp(&a->r, "OPTIONS", "*", NULL, NULL, NULL, resp, 2048);
    if (st < 0) {
        netout_set_why("%s", "closed");
        goto out;
    }
    /* in the clear when the receiver takes it so, the RSA kind when only that */
    char et[32];
    netout_txt_get(d->txt, "et", et, sizeof et);
    a->rsa = et[0] && !strchr(et, '0') && strchr(et, '1');
    char keys[420] = "";
    if (a->rsa) {
        aos_hal_random(a->key, sizeof a->key);
        aos_hal_random(a->iv, sizeof a->iv);
        mbedtls_aes_init(&a->aes);
        if (mbedtls_aes_setkey_enc(&a->aes, a->key, 128) != 0 || !rsa_key_sdp(a->key, a->iv, keys, sizeof keys)) {
            netout_set_why("%s", "encryption");
            goto out;
        }
    }
    char sdp[1024];
    snprintf(sdp, sizeof sdp,
             "v=0\r\no=iTunes %u 0 IN IP4 %s\r\ns=iTunes\r\nc=IN IP4 %s\r\nt=0 0\r\n"
             "m=audio 0 RTP/AVP 96\r\na=rtpmap:96 AppleLossless\r\n"
             "a=fmtp:96 %d 0 16 40 10 14 2 255 0 0 %d\r\n%s",
             (unsigned)(rnd >> 1), netout_my_ip(), host, FRAMES, OUT_RATE, keys);
    st = rtsp(&a->r, "ANNOUNCE", a->r.url, NULL, "application/sdp", sdp, resp, 2048);
    if (st != 200) {
        netout_set_why("refused:%d", st);
        goto out;
    }
    char tr[200];
    snprintf(tr, sizeof tr, "Transport: RTP/AVP/UDP;unicast;interleaved=0-1;mode=record;control_port=%d;timing_port=%d\r\n",
             CTL_PORT, TIM_PORT);
    st = rtsp(&a->r, "SETUP", a->r.url, tr, NULL, NULL, resp, 2048);
    if (st != 200) {
        netout_set_why("refused:%d", st);
        goto out;
    }
    char transport[256];
    header_get(resp, "Session", a->r.session, sizeof a->r.session);
    header_get(resp, "Transport", transport, sizeof transport);
    a->dev_audio = port_of(transport, "server_port=");
    a->dev_ctl = port_of(transport, "control_port=");
    a->dev_tim = port_of(transport, "timing_port=");
    if (!a->dev_audio) {
        netout_set_why("%s", "no-server-port");
        goto out;
    }
    char rec[96];
    snprintf(rec, sizeof rec, "Range: npt=0-\r\nRTP-Info: seq=%u;rtptime=%u\r\n", (unsigned)a->seq, (unsigned)a->ts);
    st = rtsp(&a->r, "RECORD", a->r.url, rec, NULL, NULL, resp, 2048);
    if (st != 200) {
        netout_set_why("refused:%d", st);
        goto out;
    }
    char lat[16];
    header_get(resp, "Audio-Latency", lat, sizeof lat);
    if (atoi(lat) > 0) a->latency = LATENCY + (uint32_t)atoi(lat);
    int vol_sent = -1;
    aos_hal_log("netout", "%s: RTSP up, audio to :%d, control :%d, timing :%d, latency %u%s",
                d->pub.name, a->dev_audio, a->dev_ctl, a->dev_tim, (unsigned)a->latency,
                a->rsa ? ", encrypted (RSA + AES)" : "");

    /* the audio, at the pace netout_read keeps */
    int16_t pcm[FRAMES * 2];
    bool first = true;
    uint64_t t_sync = 0, t_alive = aos_hal_uptime_ms();
    while (!netout_should_stop()) {
        int v = netout_volume();
        if (v != vol_sent) {
            char body[48];
            snprintf(body, sizeof body, "volume: %.6f\r\n", (double)volume_db(v));
            if (rtsp(&a->r, "SET_PARAMETER", a->r.url, NULL, "text/parameters", body, resp, 2048) < 0) {
                netout_set_why("%s", "closed");
                goto out;
            }
            vol_sent = v;
        }
        if (!netout_read(pcm, FRAMES)) break;
        int slot = a->seq % HISTORY;
        uint8_t *pkt = a->hist + (size_t)slot * PKT_BYTES;
        pkt[0] = 0x80;
        pkt[1] = first ? 0xE0 : 0x60;
        pkt[2] = (uint8_t)(a->seq >> 8); pkt[3] = (uint8_t)a->seq;
        put32(pkt + 4, a->ts);
        put32(pkt + 8, a->ssrc);
        int len = 12 + alac_frame(pkt + 12, pcm, FRAMES);
        if (a->rsa) {
            /* the whole blocks, from the session's IV every packet; kept so,
             * a resend goes as it went */
            int blocks = (len - 12) & ~15;
            uint8_t iv[16];
            memcpy(iv, a->iv, sizeof iv);
            if (blocks) mbedtls_aes_crypt_cbc(&a->aes, MBEDTLS_AES_ENCRYPT, (size_t)blocks, iv, pkt + 12, pkt + 12);
        }
        a->hist_len[slot] = (uint16_t)len;
        uint64_t now = aos_hal_uptime_ms();
        if (first || now - t_sync >= 1000) {
            send_sync(a, host, first);
            t_sync = now;
        }
        if (aos_hal_udp_send(a->audio, host, a->dev_audio, pkt, len) != len) {
            netout_set_why("%s", "send");
            goto out;
        }
        if (first) netout_playing();
        first = false;
        a->seq++;
        a->ts += FRAMES;
        answer_timing(a, host);
        answer_resends(a, host);
        /* the RTSP connection kept alive, and watched */
        if (now - t_alive > 15000) {
            t_alive = now;
            if (rtsp(&a->r, "OPTIONS", "*", NULL, NULL, NULL, resp, 2048) < 0) {
                netout_set_why("%s", "closed");
                goto out;
            }
        }
    }
    ret = 0;
    rtsp(&a->r, "TEARDOWN", a->r.url, NULL, NULL, NULL, resp, 2048);
out:
    if (a->r.tcp > 0) aos_hal_tcp_close(a->r.tcp);
    if (a->ctl > 0) aos_hal_tcp_close(a->ctl);
    if (a->tim > 0) aos_hal_tcp_close(a->tim);
    if (a->audio > 0) aos_hal_tcp_close(a->audio);
    netout_sample_gain(true);
    if (a->rsa) mbedtls_aes_free(&a->aes);
    free(a->hist);
    free(a);
    free(resp);
    return ret;
}
