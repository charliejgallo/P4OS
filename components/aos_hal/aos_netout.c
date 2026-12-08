/*
 * P4OS - network speakers: the core (aos_netout.h says what the files do;
 * aos_hal.h, "Network speakers", what an app sees).
 *
 * Three threads, made the first time they are needed and never ended:
 *
 *   the manager   runs one session at a time. select() only writes what is
 *                 wanted and raises a flag; the protocol's loop, which looks
 *                 at netout_should_stop() between every step, returns, and
 *                 the manager starts the next one (or none: the speaker).
 *   the server    the live WAV on port 8095 while a DLNA or Cast session
 *                 lives: one listener at a time, a new one when it drops.
 *   the search    one round of mDNS and SSDP when the picker asks.
 *
 * What goes out is always stereo at 44.1 kHz, the one rate AirPlay takes and
 * a WAV every receiver plays, made of two parts:
 *
 *   the music   the player's and the radio's, as the decoder gives it:
 *               stereo, at the file's own rate (aos_netout_music_put, from
 *               the decoder's task). A file at 44.1 kHz, nearly all of them,
 *               goes out untouched; another rate is brought to 44.1 kHz once.
 *               The decoder runs seconds ahead, so what it put is let out
 *               only as the mixer plays the same audio from the player's own
 *               ring (aos_netout_music_release): a pause, a seek or a skip on
 *               the board is one on the speaker too. A flush there is one
 *               here (aos_netout_music_flush).
 *   the rest    the mixer's other sources (an app's stream, the system's
 *               sounds), mono at 48 kHz (aos_netout_feed), brought to 44.1
 *               kHz and added to both channels.
 *
 * The reader (netout_read, a session's thread) keeps to the clock: it hands
 * out frames as the time goes, LEAD_MS behind the writers so a block that is
 * a moment late is still there, and where a part has nothing, that part is
 * silence. So a receiver always gets a stream that neither stops nor runs
 * ahead. Both rings are in PSRAM, made on the first session.
 *
 * The resamplers: windowed sinc, 16 taps and 128 phases, the taps' history
 * kept twice in a row so every output reads one straight window (no moving
 * of samples per input), the position in fixed point (the P4 has a float
 * unit for single precision only: a double here was done in software, 44100
 * times a second, and cost most of a core's 18 %), and a window of nothing
 * but silence costs nothing (the rest is silent nearly always).
 *
 * The volume is applied here, on the samples, as the USB sound card's is
 * (DLNA and Cast: the receiver's own stays where its owner left it); AirPlay
 * sets the receiver's instead (netout_sample_gain(false)).
 */
#include "aos_netout.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <math.h>

#define RING_S          (4 * NETOUT_RATE)       /* the rest: four seconds, mono, 48 kHz */
#define MRING_F         (10 * NETOUT_OUT_RATE)  /* the music: ten seconds of stereo frames */
#define LEAD_MS         60

static void    *s_mx;
static bool     s_started;

/* the devices found */
static netout_dev_t s_devs[NETOUT_MAX_DEVS];
static int          s_ndevs;
static volatile bool s_scanning;

/* the session */
static char          s_want[72];               /* what select() asked for, under s_mx */
static uint32_t      s_want_gen;
static volatile bool s_stop;
static netout_dev_t  s_cur;                     /* the one in play (or last tried) */
static aos_netout_status_t s_st;

/* the rest: the mixer's other sources, mono at 48 kHz */
static int16_t          *s_ring;
static volatile uint32_t s_w, s_r;               /* monotonic */
/* the music: stereo frames at 44.1 kHz */
static int16_t          *s_mring;
static volatile uint32_t s_mw, s_mrel, s_mr;     /* written, let out, read */
static uint32_t          s_rel_acc;              /* the mixer's 48 kHz count, as 44.1 kHz frames */
static uint32_t          s_mrate;                /* the music's rate as it comes */
static void             *s_mmx;                  /* the decoder, the mixer and a flush */
/* the reader's clock */
static uint64_t          s_rt_start_us;
static uint64_t          s_rt_out;               /* frames handed out */

/* ---- the resampler ------------------------------------------------------------ */

#define RS_TAPS   16
#define RS_PHASES 128

#define RS_ONE    (1u << 24)            /* the position's fixed point: Q24 */

typedef struct {
    float    coef[RS_PHASES + 1][RS_TAPS];
    float    buf[2 * RS_TAPS];          /* the history, twice: buf[at..at+15] is the window */
    int      at;
    int      zeros;                     /* silent inputs in a row: the window is all zero past RS_TAPS */
    uint32_t frac, step;                /* where the next output falls; inputs per output (Q24) */
} rs_t;

static rs_t *s_rest_rs, *s_mus_rs[2];

static void rs_setup(rs_t *r, uint32_t in, uint32_t out)
{
    double ratio = (double)out / in;
    double fc = 0.5 * (ratio < 1 ? ratio : 1.0) * 0.92;
    for (int p = 0; p <= RS_PHASES; p++) {
        double frac = (double)p / RS_PHASES, sum = 0;
        double c[RS_TAPS];
        for (int t = 0; t < RS_TAPS; t++) {
            double x = (t - (RS_TAPS / 2 - 1)) - frac;
            double sinc = fabs(x) < 1e-9 ? 2 * fc : sin(2 * M_PI * fc * x) / (M_PI * x);
            double n = (t - frac + 1) / (RS_TAPS + 1);
            double w = 0.42 - 0.5 * cos(2 * M_PI * n) + 0.08 * cos(4 * M_PI * n);      /* Blackman */
            c[t] = sinc * w;
            sum += c[t];
        }
        for (int t = 0; t < RS_TAPS; t++) r->coef[p][t] = (float)(c[t] / sum);
    }
    memset(r->buf, 0, sizeof r->buf);
    r->at = 0;
    r->zeros = RS_TAPS;
    r->frac = RS_ONE;
    r->step = (uint32_t)(((uint64_t)in << 24) / out);
}

static inline void rs_in(rs_t *r, float x)
{
    r->zeros = x == 0.f ? r->zeros + 1 : 0;
    r->buf[r->at] = x;
    r->buf[r->at + RS_TAPS] = x;
    r->at = (r->at + 1) % RS_TAPS;
}

static inline float rs_out(rs_t *r)
{
    uint32_t ph = ((r->frac & (RS_ONE - 1)) + (RS_ONE / RS_PHASES / 2)) >> (24 - 7);
    r->frac += r->step;
    if (r->zeros >= RS_TAPS) return 0.f;
    const float *c = r->coef[ph];
    const float *w = r->buf + r->at;
    float acc = 0;
    for (int t = 0; t < RS_TAPS; t++) acc += c[t] * w[t];
    return acc;
}

static inline int16_t sat(float v) { return (int16_t)(v > 32767.f ? 32767 : v < -32768.f ? -32768 : v); }

/* the server */
static volatile bool s_serve;                   /* a DLNA or Cast session wants the stream */
static volatile bool s_fetched;
static volatile bool s_listening;               /* the server holds its port */

static void manager_main(void *arg);
static void server_main(void *arg);

static void start(void)
{
    if (s_started) return;
    if (!s_mx) s_mx = aos_hal_mutex_create();
    s_started = aos_hal_thread_start("netout", manager_main, NULL, 16384, 4);   /* 16 KB: AirPlay's RSA (et=1) */
    if (s_started) aos_hal_thread_start("netout_http", server_main, NULL, 6144, 4);
}

/* ---- for the protocols ------------------------------------------------------ */

const char *netout_my_ip(void)
{
    const char *ip = aos_hal_net_ip();
    return ip ? ip : "";
}

void netout_stream_url(char *out, size_t n)
{
    snprintf(out, n, "http://%s:%d/live.wav", netout_my_ip(), NETOUT_HTTP_PORT);
}

bool netout_should_stop(void) { return s_stop; }

int netout_volume(void) { return aos_hal_volume_get(); }

bool netout_stream_fetched(void) { return s_fetched; }

void netout_set_why(const char *fmt, ...)
{
    char t[sizeof s_st.why];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(t, sizeof t, fmt, ap);
    va_end(ap);
    aos_hal_mutex_lock(s_mx);
    snprintf(s_st.why, sizeof s_st.why, "%s", t);
    aos_hal_mutex_unlock(s_mx);
    aos_hal_log("netout", "%s: %s", s_cur.pub.name, t);
}

void netout_playing(void)
{
    aos_hal_mutex_lock(s_mx);
    if (s_st.state == AOS_NETOUT_CONNECTING) {
        s_st.state = AOS_NETOUT_PLAYING;
        s_st.why[0] = 0;
    }
    aos_hal_mutex_unlock(s_mx);
    aos_hal_log("netout", "playing on %s", s_cur.pub.name);
}

static volatile bool s_gain_on = true;

void netout_sample_gain(bool on) { s_gain_on = on; }

/* the volume as a gain in Q15, the slider's square: 50 % is a quarter */
static int32_t gain_q15(void)
{
    if (!s_gain_on) return 32767;
    int v = netout_volume();
    if (v <= 0) return 0;
    if (v >= 100) return 32767;
    return (int32_t)(32767L * v * v / 10000);
}

/* one output of the rest, its inputs from the ring (silence where it is dry) */
static float rest_next(void)
{
    rs_t *r = s_rest_rs;
    while (r->frac >= RS_ONE) {
        float x = 0;
        if (s_r != s_w) x = s_ring[s_r++ % RING_S];
        rs_in(r, x);
        r->frac -= RS_ONE;
    }
    return rs_out(r);
}

bool netout_read(int16_t *out, int frames)
{
    int done = 0;
    int32_t g = gain_q15();
    const uint64_t lead = (uint64_t)NETOUT_OUT_RATE * LEAD_MS / 1000;
    while (done < frames) {
        if (s_stop) return false;
        uint64_t t = (aos_hal_uptime_us() - s_rt_start_us) * NETOUT_OUT_RATE / 1000000u;
        if (t < lead + s_rt_out + 1) {
            aos_hal_sleep_ms(2);
            continue;
        }
        uint64_t due = t - lead - s_rt_out;
        int k = frames - done;
        if ((uint64_t)k > due) k = (int)due;
        /* a writer far ahead of the clock (its clock runs a little faster,
         * or the reader stalled): back to a lead's distance */
        if (s_w - s_r > NETOUT_RATE / 2) s_r = s_w - NETOUT_RATE * LEAD_MS / 1000;
        if (s_mrel - s_mr > NETOUT_OUT_RATE * 3 / 2) s_mr = s_mrel - (uint32_t)lead;
        for (int i = 0; i < k; i++) {
            float rest = rest_next();
            float l = 0, r = 0;
            if (s_mr != s_mrel) {
                const int16_t *f = s_mring + (size_t)(s_mr % MRING_F) * 2;
                l = f[0];
                r = f[1];
                s_mr++;
            }
            int16_t *o = out + 2 * (done + i);
            o[0] = (int16_t)((sat(l + rest) * g) >> 15);
            o[1] = (int16_t)((sat(r + rest) * g) >> 15);
        }
        done += k;
        s_rt_out += (uint64_t)k;
    }
    return true;
}

/* ---- for the mixer and the decoder ------------------------------------------------ */

bool aos_netout_active(void)
{
    aos_netout_state_t st = s_st.state;
    return st == AOS_NETOUT_CONNECTING || st == AOS_NETOUT_PLAYING;
}

void aos_netout_feed(const int16_t *mono, int n)
{
    if (!s_ring || !aos_netout_active()) return;
    uint32_t w = s_w;
    for (int i = 0; i < n; i++) s_ring[(w + (uint32_t)i) % RING_S] = mono[i];
    s_w = w + (uint32_t)n;
}

void aos_netout_music_put(const int16_t *pcm, int frames, int channels, uint32_t rate)
{
    if (!s_mring || !aos_netout_active() || rate < 4000 || frames <= 0) return;
    aos_hal_mutex_lock(s_mmx);
    if (rate != s_mrate) {
        s_mrate = rate;
        if (rate != NETOUT_OUT_RATE)
            for (int c = 0; c < 2; c++) rs_setup(s_mus_rs[c], rate, NETOUT_OUT_RATE);
    }
    uint32_t w = s_mw;
    for (int i = 0; i < frames; i++) {
        int16_t l = pcm[i * channels], r = channels > 1 ? pcm[i * channels + 1] : l;
        if (rate == NETOUT_OUT_RATE) {
            if (w - s_mr >= MRING_F) break;         /* full: the reader stalled */
            int16_t *f = s_mring + (size_t)(w % MRING_F) * 2;
            f[0] = l;
            f[1] = r;
            w++;
            continue;
        }
        rs_t *rl = s_mus_rs[0], *rr = s_mus_rs[1];
        rs_in(rl, l);
        rs_in(rr, r);
        rl->frac -= RS_ONE;
        rr->frac -= RS_ONE;
        while (rl->frac < RS_ONE && w - s_mr < MRING_F) {
            int16_t *f = s_mring + (size_t)(w % MRING_F) * 2;
            f[0] = sat(rs_out(rl));
            f[1] = sat(rs_out(rr));
            w++;
        }
    }
    s_mw = w;
    aos_hal_mutex_unlock(s_mmx);
}

void aos_netout_music_release(int bus_samples)
{
    if (!s_mring || !aos_netout_active() || bus_samples <= 0) return;
    aos_hal_mutex_lock(s_mmx);
    s_rel_acc += (uint32_t)bus_samples * NETOUT_OUT_RATE;
    uint32_t k = s_rel_acc / NETOUT_RATE;
    s_rel_acc %= NETOUT_RATE;
    uint32_t rel = s_mrel + k;
    if ((int32_t)(rel - s_mw) > 0) rel = s_mw;      /* never past what was put */
    s_mrel = rel;
    aos_hal_mutex_unlock(s_mmx);
}

void aos_netout_music_flush(void)
{
    if (!s_mring) return;
    aos_hal_mutex_lock(s_mmx);
    s_mw = s_mrel;                                   /* what was put and not let out goes */
    s_rel_acc = 0;
    s_mrate = 0;                                     /* the resamplers start again */
    aos_hal_mutex_unlock(s_mmx);
}

/* the player's half (aos_audio_p4.c): a session that starts while a song
 * plays has the decoder seconds ahead of what is heard; it seeks back to
 * what is heard, so both rings fill from there. Nothing to do where no
 * player is (the simulator, the tests). */
__attribute__((weak)) void aos_netout_music_resync(void) { }

/* ---- the live WAV --------------------------------------------------------------- */

static bool send_all(int h, const void *p, int n)
{
    return aos_hal_tcp_send(h, p, n, 3000) == n;
}

static void put_le32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void put_le16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

/* one client, until it goes or the session ends */
static void serve_one(int h, const char *peer)
{
    char req[768];
    int n = 0;
    /* the request's head, up to its blank line */
    while (n < (int)sizeof req - 1) {
        int k = aos_hal_tcp_recv(h, req + n, (int)sizeof req - 1 - n, 3000);
        if (k <= 0) return;
        n += k;
        req[n] = 0;
        if (strstr(req, "\r\n\r\n")) break;
    }
    bool head = !strncmp(req, "HEAD ", 5);
    bool get = !strncmp(req, "GET ", 4);
    if ((!head && !get) || !strstr(req, "/live.wav")) {
        static const char nf[] = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
        send_all(h, nf, (int)sizeof nf - 1);
        return;
    }
    static const char hdr[] =
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: audio/wav\r\n"
        "Cache-Control: no-cache\r\n"
        "Connection: close\r\n"
        "transferMode.dlna.org: Streaming\r\n"
        "contentFeatures.dlna.org: DLNA.ORG_OP=00;DLNA.ORG_CI=0;DLNA.ORG_FLAGS=01700000000000000000000000000000\r\n"
        "Server: P4OS\r\n\r\n";
    if (!send_all(h, hdr, (int)sizeof hdr - 1) || head) return;

    /* a WAV that never ends: the sizes as large as they go */
    uint8_t w[44];
    memcpy(w, "RIFF", 4); put_le32(w + 4, 0xFFFFFFF0u);
    memcpy(w + 8, "WAVEfmt ", 8); put_le32(w + 16, 16);
    put_le16(w + 20, 1); put_le16(w + 22, 2);
    put_le32(w + 24, NETOUT_OUT_RATE); put_le32(w + 28, NETOUT_OUT_RATE * 4);
    put_le16(w + 32, 4); put_le16(w + 34, 16);
    memcpy(w + 36, "data", 4); put_le32(w + 40, 0xFFFFFFCCu);
    if (!send_all(h, w, sizeof w)) return;
    aos_hal_log("netout", "the stream goes to %s", peer);
    s_fetched = true;

    enum { BLK = 882 };                     /* 20 ms */
    int16_t st[BLK * 2];                    /* little-endian on both, as a WAV wants */
    while (s_serve && netout_read(st, BLK)) {
        if (!send_all(h, st, (int)sizeof st)) break;
        s_st.seconds = (uint32_t)(s_rt_out / NETOUT_OUT_RATE);
    }
    aos_hal_log("netout", "the stream to %s ended", peer);
}

static void server_main(void *arg)
{
    (void)arg;
    int ls = 0;
    for (;;) {
        if (!s_serve) {
            if (ls > 0) { aos_hal_tcp_close(ls); ls = 0; }
            s_listening = false;
            aos_hal_sleep_ms(100);
            continue;
        }
        if (ls <= 0) {
            ls = aos_hal_tcp_listen(NETOUT_HTTP_PORT);
            if (ls <= 0) {
                aos_hal_log("netout", "port %d: cannot listen (%d)", NETOUT_HTTP_PORT, ls);
                aos_hal_sleep_ms(1000);
                continue;
            }
            s_listening = true;
        }
        char peer[48] = "";
        int h = aos_hal_tcp_accept(ls, 200, peer, sizeof peer);
        if (h > 0) {
            serve_one(h, peer);
            aos_hal_tcp_close(h);
        }
    }
}

/* ---- the sessions ------------------------------------------------------------- */

static void set_state(aos_netout_state_t st)
{
    aos_hal_mutex_lock(s_mx);
    s_st.state = st;
    aos_hal_mutex_unlock(s_mx);
}

static bool find_dev(const char *id, netout_dev_t *out)
{
    bool ok = false;
    aos_hal_mutex_lock(s_mx);
    for (int i = 0; i < s_ndevs && !ok; i++)
        if (!strcmp(s_devs[i].pub.id, id)) { *out = s_devs[i]; ok = true; }
    aos_hal_mutex_unlock(s_mx);
    return ok;
}

static void manager_main(void *arg)
{
    (void)arg;
    uint32_t done_gen = 0;
    for (;;) {
        aos_hal_mutex_lock(s_mx);
        uint32_t gen = s_want_gen;
        char want[sizeof s_want];
        snprintf(want, sizeof want, "%s", s_want);
        aos_hal_mutex_unlock(s_mx);
        if (gen == done_gen) {
            aos_hal_sleep_ms(50);
            continue;
        }
        done_gen = gen;
        s_stop = false;
        if (!want[0]) {
            set_state(AOS_NETOUT_IDLE);
            continue;
        }
        netout_dev_t d;
        if (!find_dev(want, &d)) {
            set_state(AOS_NETOUT_FAILED);
            netout_set_why("%s", "gone");
            continue;
        }
        if (!s_ring) s_ring = calloc(RING_S, sizeof(int16_t));
        if (!s_mring) s_mring = calloc((size_t)MRING_F * 2, sizeof(int16_t));
        if (!s_rest_rs) s_rest_rs = malloc(sizeof *s_rest_rs);
        for (int c = 0; c < 2; c++) if (!s_mus_rs[c]) s_mus_rs[c] = malloc(sizeof *s_mus_rs[c]);
        if (!s_mmx) s_mmx = aos_hal_mutex_create();
        if (!s_ring || !s_mring || !s_rest_rs || !s_mus_rs[0] || !s_mus_rs[1] || !s_mmx) {
            set_state(AOS_NETOUT_FAILED);
            netout_set_why("%s", "no-memory");
            continue;
        }
        aos_hal_mutex_lock(s_mx);
        s_cur = d;
        s_st.dev = d.pub;
        s_st.why[0] = 0;
        s_st.seconds = 0;
        s_st.state = AOS_NETOUT_CONNECTING;
        aos_hal_mutex_unlock(s_mx);
        s_r = s_w;
        rs_setup(s_rest_rs, NETOUT_RATE, NETOUT_OUT_RATE);
        aos_hal_mutex_lock(s_mmx);
        s_mw = s_mrel = s_mr = 0;
        s_rel_acc = 0;
        s_mrate = 0;
        aos_hal_mutex_unlock(s_mmx);
        aos_netout_music_resync();      /* the player: from what is heard, into both rings */
        s_rt_start_us = aos_hal_uptime_us();
        s_rt_out = 0;
        s_fetched = false;
        s_gain_on = true;
        aos_hal_log("netout", "to %s (%s:%u)", d.pub.name, d.pub.host, (unsigned)d.pub.port);
        /* the receivers fetch the stream as soon as they are told: it has
         * to be listening first */
        if (d.pub.kind == AOS_NETOUT_DLNA || d.pub.kind == AOS_NETOUT_CAST) {
            s_serve = true;
            for (int i = 0; i < 40 && !s_listening; i++) aos_hal_sleep_ms(25);
        }
        int r;
        switch (d.pub.kind) {
        case AOS_NETOUT_DLNA:
            s_serve = true;
            r = netout_dlna_session(&d);
            break;
        case AOS_NETOUT_CAST:
            s_serve = true;
            r = netout_cast_session(&d);
            break;
        case AOS_NETOUT_AIRPLAY:
            r = netout_raop_session(&d);
            break;
        default:
            r = -1;
            netout_set_why("%s", "unknown");
        }
        s_serve = false;
        if (r < 0 && !s_stop) {
            set_state(AOS_NETOUT_FAILED);
            aos_hal_log("netout", "%s: the session failed, back to the speaker", d.pub.name);
        } else if (!s_stop) {
            set_state(AOS_NETOUT_IDLE);
        }
    }
}

/* ---- the search ----------------------------------------------------------------- */

static void found(const netout_dev_t *d)
{
    aos_hal_mutex_lock(s_mx);
    int i = 0;
    while (i < s_ndevs && strcmp(s_devs[i].pub.id, d->pub.id)) i++;
    if (i == s_ndevs && s_ndevs < NETOUT_MAX_DEVS) s_ndevs++;
    if (i < s_ndevs) {
        netout_dev_t keep = s_devs[i];
        s_devs[i] = *d;
        /* a DLNA one heard again keeps what its description said */
        if (d->pub.kind == AOS_NETOUT_DLNA && !d->control[0] && keep.control[0] &&
            !strcmp(keep.location, d->location)) {
            snprintf(s_devs[i].control, sizeof s_devs[i].control, "%s", keep.control);
            snprintf(s_devs[i].pub.name, sizeof s_devs[i].pub.name, "%s", keep.pub.name);
            s_devs[i].pub.usable = keep.pub.usable;
        }
    }
    aos_hal_mutex_unlock(s_mx);
}

static void scan_main(void *arg)
{
    (void)arg;
    netout_discover(found);
    /* the DLNA ones: their description says their name and where to send */
    for (int i = 0; i < NETOUT_MAX_DEVS; i++) {
        netout_dev_t d;
        aos_hal_mutex_lock(s_mx);
        bool todo = i < s_ndevs && s_devs[i].pub.kind == AOS_NETOUT_DLNA && !s_devs[i].control[0];
        if (todo) d = s_devs[i];
        aos_hal_mutex_unlock(s_mx);
        if (!todo) continue;
        bool ok = netout_dlna_describe(&d);
        aos_hal_mutex_lock(s_mx);
        if (i < s_ndevs && !strcmp(s_devs[i].pub.id, d.pub.id)) {
            if (ok) s_devs[i] = d;
            else {
                s_devs[i].pub.usable = false;
                snprintf(s_devs[i].pub.why, sizeof s_devs[i].pub.why, "%s", "no-avtransport");
            }
        }
        aos_hal_mutex_unlock(s_mx);
    }
    aos_hal_log("netout", "search: %d devices", s_ndevs);
    s_scanning = false;
}

/* ---- aos_hal.h ---------------------------------------------------------------- */

void aos_hal_netout_scan(void)
{
    start();
    if (!s_started || s_scanning) return;
    s_scanning = true;
    if (!aos_hal_thread_start("netout_scan", scan_main, NULL, 8192, 3)) s_scanning = false;
}

bool aos_hal_netout_scanning(void) { return s_scanning; }

int aos_hal_netout_devices(aos_netout_dev_t *out, int max)
{
    if (!s_mx) return 0;
    int n = 0;
    aos_hal_mutex_lock(s_mx);
    /* the chosen one first, then the rest in the order they were found */
    const char *cur = aos_netout_active() ? s_cur.pub.id : "";
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < s_ndevs && n < max; i++) {
            bool is_cur = cur[0] && !strcmp(s_devs[i].pub.id, cur);
            if (is_cur == (pass == 0)) out[n++] = s_devs[i].pub;
        }
    aos_hal_mutex_unlock(s_mx);
    return n;
}

bool aos_hal_netout_select(const char *id)
{
    start();
    if (!s_started) return false;
    aos_hal_mutex_lock(s_mx);
    snprintf(s_want, sizeof s_want, "%s", id ? id : "");
    s_want_gen++;
    s_stop = true;                  /* whatever runs ends; the manager starts what is wanted */
    if (!s_want[0]) s_st.state = AOS_NETOUT_IDLE;
    aos_hal_mutex_unlock(s_mx);
    return true;
}

void aos_hal_netout_status(aos_netout_status_t *out)
{
    if (!s_mx) {
        memset(out, 0, sizeof *out);
        return;
    }
    aos_hal_mutex_lock(s_mx);
    *out = s_st;
    aos_hal_mutex_unlock(s_mx);
}
