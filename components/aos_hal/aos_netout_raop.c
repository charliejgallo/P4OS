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
 * big-endian, an end tag. No codec and no encryption: only receivers whose
 * TXT says et=0 (aos_netout_disc.c leaves the others unusable). The mixer's
 * 48 kHz becomes 44.1 kHz through a windowed-sinc resampler (16 taps, 128
 * phases).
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

/* ---- 48 kHz -> 44.1 kHz ------------------------------------------------------ */

#define RS_TAPS   16
#define RS_PHASES 128

typedef struct {
    float  coef[RS_PHASES + 1][RS_TAPS];
    float  hist[RS_TAPS];               /* the last input samples, oldest first */
    double pos;                         /* where the next output falls between hist[7] and hist[8] */
    int16_t in[480];                    /* what netout_read gave, 10 ms at a time */
    int     in_n, in_i;
} rs_t;

static void rs_init(rs_t *r)
{
    const double ratio = (double)OUT_RATE / NETOUT_RATE;    /* the cutoff, below the new Nyquist */
    const double fc = 0.5 * ratio * 0.92;
    for (int p = 0; p <= RS_PHASES; p++) {
        double frac = (double)p / RS_PHASES;
        double sum = 0;
        for (int t = 0; t < RS_TAPS; t++) {
            double x = (t - (RS_TAPS / 2 - 1)) - frac;          /* taps around the point */
            double sinc = fabs(x) < 1e-9 ? 2 * fc : sin(2 * M_PI * fc * x) / (M_PI * x);
            double w = 0.42 - 0.5 * cos(2 * M_PI * (t - frac + 1) / (RS_TAPS + 1)) +
                       0.08 * cos(4 * M_PI * (t - frac + 1) / (RS_TAPS + 1));        /* Blackman */
            r->coef[p][t] = (float)(sinc * w);
            sum += sinc * w;
        }
        for (int t = 0; t < RS_TAPS; t++) r->coef[p][t] /= (float)sum;
    }
    memset(r->hist, 0, sizeof r->hist);
    r->pos = 0;
    r->in_n = r->in_i = 0;
}

/* n outputs from the 48 kHz stream; false when the session stops */
static bool rs_run(rs_t *r, int16_t *out, int n)
{
    const double step = (double)NETOUT_RATE / OUT_RATE;
    for (int i = 0; i < n; i++) {
        while (r->pos >= 1.0) {
            if (r->in_i == r->in_n) {
                if (!netout_read(r->in, (int)(sizeof r->in / sizeof r->in[0]))) return false;
                r->in_n = (int)(sizeof r->in / sizeof r->in[0]);
                r->in_i = 0;
            }
            memmove(r->hist, r->hist + 1, (RS_TAPS - 1) * sizeof(float));
            r->hist[RS_TAPS - 1] = r->in[r->in_i++];
            r->pos -= 1.0;
        }
        int ph = (int)(r->pos * RS_PHASES + 0.5);
        const float *c = r->coef[ph];
        float acc = 0;
        for (int t = 0; t < RS_TAPS; t++) acc += c[t] * r->hist[t];
        out[i] = (int16_t)(acc > 32767 ? 32767 : acc < -32768 ? -32768 : acc);
        r->pos += step;
    }
    return true;
}

/* ---- ALAC, not compressed -------------------------------------------------------- */

typedef struct { uint8_t *p; int bit; } bw_t;

static void bits(bw_t *w, uint32_t v, int n)
{
    while (n--) {
        if ((v >> n) & 1) w->p[w->bit >> 3] |= (uint8_t)(0x80 >> (w->bit & 7));
        w->bit++;
    }
}

static int alac_frame(uint8_t *out, const int16_t *mono, int frames)
{
    memset(out, 0, ALAC_BYTES);
    bw_t w = { out, 0 };
    bits(&w, 1, 3);                     /* two channels */
    bits(&w, 0, 4);
    bits(&w, 0, 8);
    bits(&w, 0, 4);
    bits(&w, 0, 1);                     /* no sample count: a whole frame */
    bits(&w, 0, 2);
    bits(&w, 1, 1);                     /* not compressed */
    for (int i = 0; i < frames; i++) {
        bits(&w, (uint16_t)mono[i], 16);
        bits(&w, (uint16_t)mono[i], 16);
    }
    bits(&w, 7, 3);                     /* the end */
    return (w.bit + 7) / 8;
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
    rs_t    *rs;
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
    a->rs = malloc(sizeof *a->rs);
    if (!a->hist || !a->rs) {
        netout_set_why("%s", "no-memory");
        goto out;
    }
    rs_init(a->rs);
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
    char sdp[512];
    snprintf(sdp, sizeof sdp,
             "v=0\r\no=iTunes %u 0 IN IP4 %s\r\ns=iTunes\r\nc=IN IP4 %s\r\nt=0 0\r\n"
             "m=audio 0 RTP/AVP 96\r\na=rtpmap:96 AppleLossless\r\n"
             "a=fmtp:96 %d 0 16 40 10 14 2 255 0 0 %d\r\n",
             (unsigned)(rnd >> 1), netout_my_ip(), host, FRAMES, OUT_RATE);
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
    aos_hal_log("netout", "%s: RTSP up, audio to :%d, control :%d, timing :%d, latency %u",
                d->pub.name, a->dev_audio, a->dev_ctl, a->dev_tim, (unsigned)a->latency);

    /* the audio, at the pace netout_read keeps */
    int16_t pcm[FRAMES];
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
        if (!rs_run(a->rs, pcm, FRAMES)) break;
        int slot = a->seq % HISTORY;
        uint8_t *pkt = a->hist + (size_t)slot * PKT_BYTES;
        pkt[0] = 0x80;
        pkt[1] = first ? 0xE0 : 0x60;
        pkt[2] = (uint8_t)(a->seq >> 8); pkt[3] = (uint8_t)a->seq;
        put32(pkt + 4, a->ts);
        put32(pkt + 8, a->ssrc);
        int len = 12 + alac_frame(pkt + 12, pcm, FRAMES);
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
    free(a->hist);
    free(a->rs);
    free(a);
    free(resp);
    return ret;
}
