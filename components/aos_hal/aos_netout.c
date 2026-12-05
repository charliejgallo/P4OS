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
 * The ring: the mixer's mono samples at 48 kHz (aos_netout_feed, from the
 * output task: a copy, no waiting), four seconds of them, in PSRAM, made on
 * the first session. Its reader (netout_read, from a session's thread)
 * keeps to real time on its own: what is in the ring goes out as it is;
 * when the ring is dry for longer than a block (nothing plays, the output
 * task closed the amplifier), silence takes its place at the rate the clock
 * says. So a receiver always gets a stream that neither stops nor runs
 * ahead, and a song that starts is heard where it belongs.
 *
 * The volume is applied here, on the samples, as the USB sound card's is:
 * the receiver's own stays where its owner left it.
 */
#include "aos_netout.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RING_S          (4 * NETOUT_RATE)       /* four seconds, mono */
#define LEAD_MS         40                      /* silence once the ring is this late */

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

/* the ring */
static int16_t          *s_ring;
static volatile uint32_t s_w, s_r;               /* monotonic */
static uint64_t          s_rt_start_us;          /* the reader's clock */
static uint64_t          s_rt_out;               /* samples it handed out */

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
    s_started = aos_hal_thread_start("netout", manager_main, NULL, 8192, 4);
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

bool netout_read(int16_t *out, int n)
{
    int got = 0;
    int32_t g = gain_q15();
    while (got < n) {
        if (s_stop) return false;
        uint32_t w = s_w, r = s_r;
        uint32_t avail = w - r;
        if (avail > RING_S) {               /* the reader fell four seconds behind: start from now */
            r = w - NETOUT_RATE / 2;
            avail = w - r;
        }
        uint64_t now = aos_hal_uptime_us();
        uint64_t due = (now - s_rt_start_us) * NETOUT_RATE / 1000000u;
        if (avail) {
            uint32_t k = avail < (uint32_t)(n - got) ? avail : (uint32_t)(n - got);
            for (uint32_t i = 0; i < k; i++) out[got + (int)i] = (int16_t)((s_ring[(r + i) % RING_S] * g) >> 15);
            s_r = r + k;
            got += (int)k;
            s_rt_out += k;
            /* a burst after a quiet spell put the clock behind: catch it up */
            if (s_rt_out < due) s_rt_out = due;
            continue;
        }
        /* dry: silence, as much as the clock says is missing */
        if (due > s_rt_out + (uint64_t)NETOUT_RATE * LEAD_MS / 1000) {
            uint64_t k = due - s_rt_out;
            if (k > (uint64_t)(n - got)) k = (uint64_t)(n - got);
            memset(out + got, 0, (size_t)k * sizeof(int16_t));
            got += (int)k;
            s_rt_out += k;
            continue;
        }
        aos_hal_sleep_ms(5);
    }
    return true;
}

/* ---- for the mixer ------------------------------------------------------------ */

bool aos_netout_active(void)
{
    aos_netout_state_t st = s_st.state;
    return st == AOS_NETOUT_CONNECTING || st == AOS_NETOUT_PLAYING;
}

void aos_netout_feed(const int16_t *stereo, int frames)
{
    if (!s_ring || !aos_netout_active()) return;
    uint32_t w = s_w;
    for (int i = 0; i < frames; i++) s_ring[(w + (uint32_t)i) % RING_S] = stereo[2 * i];
    s_w = w + (uint32_t)frames;
}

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
    put_le32(w + 24, NETOUT_RATE); put_le32(w + 28, NETOUT_RATE * 4);
    put_le16(w + 32, 4); put_le16(w + 34, 16);
    memcpy(w + 36, "data", 4); put_le32(w + 40, 0xFFFFFFCCu);
    if (!send_all(h, w, sizeof w)) return;
    aos_hal_log("netout", "the stream goes to %s", peer);
    s_fetched = true;

    enum { BLK = 960 };                     /* 20 ms */
    int16_t mono[BLK];
    int16_t st[BLK * 2];
    while (s_serve && netout_read(mono, BLK)) {
        for (int i = 0; i < BLK; i++) st[2 * i] = st[2 * i + 1] = mono[i];     /* little-endian on both */
        if (!send_all(h, st, (int)sizeof st)) break;
        s_st.seconds = (uint32_t)(s_rt_out / NETOUT_RATE);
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
        if (!s_ring) {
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
