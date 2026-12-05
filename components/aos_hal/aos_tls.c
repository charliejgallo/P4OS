/*
 * P4OS - The HAL's connection, plain or TLS (aos_tls.h). Shared between the
 * board and the simulator.
 *
 * It was born inside aos_http.c (2026-09-03, "TLS" in that file's header) as
 * conn_t, and moved out here on 2026-09-28 when the WebSocket client needed
 * wss:// for Home Assistant behind Nabu Casa or a reverse proxy. Moving it
 * was preferred to giving aos_ws.c a TLS of its own: the trust store, the
 * "no valid time" check, the error translation and the session cache are
 * exactly the same problem, and two copies would drift apart on the board.
 *
 * Why it can be one file for both platforms: mbedtls 3.x is the same API on
 * both sides (the IDF ships 3.6.x, Homebrew 3.4.1), so setup, handshake,
 * read, write and close are common code. The ONLY thing that differs is
 * where the trusted certificate store comes from -the IDF's compiled-in
 * bundle against the Mac's /etc/ssl/cert.pem- and that is ONE function,
 * trust_attach(). Nothing else here knows which platform it runs on, except
 * where the struct itself is allocated (aos_tls_new).
 *
 * What was measured and settles the design (aos_http.c's header and
 * docs/HANDOFF-HAL-RED-MIC.md, section 3.1):
 *
 *  - With CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC a handshake costs 3.5 KB of
 *    internal RAM instead of 34.6. The deepest stack point is verifying the
 *    chain: 4432 bytes in the worst case seen, so a task that opens a TLS
 *    connection needs ~7 KB of stack (aos_http.c's request task has 7168).
 *  - A full handshake is 1.6-1.8 s on the board and a resumed one 0.6, hence
 *    the session cache below.
 *  - With no valid time the certificate cannot be verified. That is checked
 *    BEFORE spending the handshake, and afterwards the BADCERT_FUTURE bit is
 *    translated, which is the only thing distinguishing "the board is in the
 *    past" from "I do not know that CA": both give the same return code.
 *
 * aos_tls_open_trust() (2026-10-25, for Impresoras 3D's Bambu Lab printers):
 * the same connection, verified against an authority and a name the caller
 * gives instead of the bundle and the host. A Bambu printer signs its
 * certificate with Bambu's own CA ("BBL CA", public) and issues it to its
 * serial number, not to its address; the bundle rejects it, and an app has
 * no mbedtls of its own. Still VERIFY_REQUIRED: a certificate that is not
 * from that CA, or not for that name, does not connect.
 *
 * A session ticket too big for the board's ClientHello (2026-10-26, seen
 * with Cartero against a test server): the server handed out a 5.5 KB
 * ticket, session_save() kept it, and the next ClientHello carrying it did
 * not fit the board's 4 KB output buffer (CONFIG_MBEDTLS_SSL_OUT_CONTENT_LEN
 * = 4096): -0x6a00, MBEDTLS_ERR_SSL_BUFFER_TOO_SMALL, from writing the
 * ticket extension. A failed handshake never replaced the session, so every
 * connection to that host failed until a restart. Two things now:
 *
 *  - A session whose ticket would not fit is not kept: the limit is the
 *    output buffer less TLS_HELLO_RESERVE for the rest of the ClientHello.
 *    Measured without a ticket (tools/fake_tls_tickets.c logs it): 329 bytes
 *    from the simulator's mbedtls with its default suites; the board's
 *    differs only in its suite list and the SNI (a host is 255 bytes at
 *    most), and a resumed one adds a 32-byte session id. 1 KB covers that
 *    with room to spare: on the board, tickets up to 3 KB are kept, a 5.5 KB
 *    one costs a full handshake each time instead of every connection.
 *    Making the buffer bigger instead would cost its size on every
 *    connection, for a server that rarely does this.
 *  - A handshake that fails after resuming a stored session, whatever the
 *    reason (a ticket the server no longer takes, one that did not fit),
 *    forgets the session and tries once more without it, with the whole
 *    timeout again: the first try may have used it up (a server that drops
 *    the connection only at its own timeout), and a full handshake takes
 *    1.6-1.8 s on the board. It happens once per broken session, since the
 *    session is gone afterwards.
 */
#include "aos_tls.h"
#include "aos_hal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <netinet/tcp.h>

#include "mbedtls/net_sockets.h"
#include "mbedtls/sha256.h"

#ifndef AOS_SIM
  #include "esp_heap_caps.h"
  #include "esp_crt_bundle.h"
#endif

/* How many hosts remember their TLS session. Two is enough: the real pattern
 * is one or two servers (the weather, Home Assistant) talked to again and
 * again, not a browser. */
#define TLS_SESSIONS    2

/* WANT_READ/WANT_WRITE on a BLOCKING socket does not mean "not yet, try again
 * right away": the socket has a timeout, so getting here means it has already
 * gone by without a byte. Retrying without a limit would be an infinite loop
 * against a server that has gone quiet. A write gets ONE more round in case
 * the expiry fell right on a split record, and then it gives up. (A read
 * reports AOS_TLS_TIMEOUT instead and the caller decides.) */
#define TLS_REINTENTOS  1

/* What the ClientHello needs besides the ticket: the measured 329 bytes,
 * the longest SNI, the session id, and room to spare (header). */
#define TLS_HELLO_RESERVE  1024

#define WHY(...) do { if (why && why_n) snprintf(why, why_n, __VA_ARGS__); } while (0)

/* ==========================================================================
 * The session cache. mbedtls_ssl_set_session() and mbedtls_ssl_get_session()
 * deep-copy, so the stored entry can be shared between tasks as long as
 * nobody frees it at the same time; that is what s_lock is for.
 *
 * The lock is created on first use by whichever thread gets there first (the
 * LVGL task for an HTTP request, Home Assistant's service thread for a
 * WebSocket), so the creation itself is a compare-and-swap. The loser's
 * mutex is leaked (the HAL has no call to delete one): at most once a boot.
 * ========================================================================== */
typedef struct {
    char                host[96];
    mbedtls_ssl_session sess;
    bool                valid;
} tls_cache_t;

static tls_cache_t s_sess[TLS_SESSIONS];
static void       *s_lock;

static void *cache_lock(void)
{
    void *m = __atomic_load_n(&s_lock, __ATOMIC_ACQUIRE);
    if (!m) {
        void *mine = aos_hal_mutex_create();
        void *none = NULL;
        if (__atomic_compare_exchange_n(&s_lock, &none, mine, false,
                                        __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            m = mine;
        } else {
            m = none;                   /* somebody else won; ours is leaked once */
        }
    }
    aos_hal_mutex_lock(m);
    return m;
}

/* Copies the host's stored session into the context, if there is one:
 * true if the handshake will try to resume it. */
static bool session_restore(aos_tls_t *c, const char *host)
{
    bool resumed = false;
    void *m = cache_lock();
    for (int i = 0; i < TLS_SESSIONS; i++) {
        if (s_sess[i].valid && strcmp(s_sess[i].host, host) == 0) {
            resumed = mbedtls_ssl_set_session(&c->ssl, &s_sess[i].sess) == 0;
            break;
        }
    }
    aos_hal_mutex_unlock(m);
    return resumed;
}

/* A stored session the server would not resume: gone, so the next
 * connection makes a fresh one (and stores that). */
static void session_forget(const char *host)
{
    void *m = cache_lock();
    for (int i = 0; i < TLS_SESSIONS; i++) {
        if (s_sess[i].valid && strcmp(s_sess[i].host, host) == 0) {
            mbedtls_ssl_session_free(&s_sess[i].sess);
            s_sess[i].valid = false;
        }
    }
    aos_hal_mutex_unlock(m);
}

/* The biggest ticket a ClientHello can carry here (header). The simulator's
 * mbedtls has 16 KB; P4_SIM_TLS_OUT=4096 makes it count with the board's,
 * to test this. */
static size_t ticket_max(void)
{
    size_t out = MBEDTLS_SSL_OUT_CONTENT_LEN;
#ifdef AOS_SIM
    const char *e = getenv("P4_SIM_TLS_OUT");
    if (e && atoi(e) > 0) {
        out = (size_t)atoi(e);
    }
#endif
    return out > TLS_HELLO_RESERVE ? out - TLS_HELLO_RESERVE : 0;
}

/* Stores the freshly negotiated session. If there is no free slot it
 * overwrites the first one: with two entries it is not worth tracking which
 * was used last. */
static void session_save(aos_tls_t *c, const char *host)
{
    mbedtls_ssl_session tmp;
    mbedtls_ssl_session_init(&tmp);
    if (mbedtls_ssl_get_session(&c->ssl, &tmp) != 0) {
        mbedtls_ssl_session_free(&tmp);
        return;
    }
    /* A ticket the next ClientHello could not carry: not kept (header). The
     * session id alone would not resume it either - the server handed out a
     * ticket, so it keeps no state - so nothing is lost. */
    if (tmp.MBEDTLS_PRIVATE(ticket_len) > ticket_max()) {
        aos_hal_log("tls", "%s: a %u-byte session ticket does not fit a ClientHello here; not kept", host,
                    (unsigned)tmp.MBEDTLS_PRIVATE(ticket_len));
        mbedtls_ssl_session_free(&tmp);
        session_forget(host);
        return;
    }

    void *m = cache_lock();
    int libre = -1;
    for (int i = 0; i < TLS_SESSIONS; i++) {
        if (s_sess[i].valid && strcmp(s_sess[i].host, host) == 0) { libre = i; break; }
        if (!s_sess[i].valid && libre < 0)                          libre = i;
    }
    if (libre < 0) {
        libre = 0;
    }
    if (s_sess[libre].valid) {
        mbedtls_ssl_session_free(&s_sess[libre].sess);
    }
    s_sess[libre].sess  = tmp;          /* ownership is transferred */
    s_sess[libre].valid = true;
    snprintf(s_sess[libre].host, sizeof(s_sess[libre].host), "%s", host);
    aos_hal_mutex_unlock(m);
}

/* --------------------------------------------------------------------------
 * THE ONLY DIFFERENCE BETWEEN THE TWO PLATFORMS, and that is why it sits alone
 * in a function of its own rather than scattered through the file: where the
 * list of trusted authorities comes from.
 *
 * On the board it is the bundle ESP-IDF compiles into the binary (CMN profile:
 * measured, it validates the same servers as FULL and takes 48 KB less). On
 * the Mac it is the system's file, which is already kept up to date without
 * anybody maintaining it, plus -simulator only- the PEM file named by
 * P4_SIM_EXTRA_CA, so a throwaway CA (tools/fake_ha.py --tls) can be trusted
 * for a local test without touching the system store.
 * -------------------------------------------------------------------------- */
static bool trust_attach(aos_tls_t *c, char *why, size_t why_n)
{
#ifdef AOS_SIM
    if (mbedtls_x509_crt_parse_file(&c->ca, "/etc/ssl/cert.pem") < 0) {
        WHY("cannot read /etc/ssl/cert.pem");
        return false;
    }
    const char *extra = getenv("P4_SIM_EXTRA_CA");
    if (extra && extra[0]) {
        int rc = mbedtls_x509_crt_parse_file(&c->ca, extra);
        if (rc != 0) {
            /* Loud, not fatal: the system store is still there. */
            aos_hal_log("tls", "P4_SIM_EXTRA_CA=%s: %s (-0x%04x)", extra,
                        rc < 0 ? "not a PEM certificate" : "some certificates skipped",
                        (unsigned)(rc < 0 ? -rc : rc));
        }
    }
    mbedtls_ssl_conf_ca_chain(&c->conf, &c->ca, NULL);
    return true;
#else
    if (esp_crt_bundle_attach(&c->conf) != 0) {
        WHY("cannot attach the certificate bundle");
        return false;
    }
    return true;
#endif
}

/* The caller's authority instead of the store: only the certificates in
 * 'pem'. mbedtls wants a PEM's terminating NUL counted in the length; a
 * caller that passes strlen() is forgiven with a copy. */
static bool trust_pem(aos_tls_t *c, const char *pem, size_t len, char *why, size_t why_n)
{
    int rc;
    if (len && pem[len - 1] == '\0') {
        rc = mbedtls_x509_crt_parse(&c->ca, (const unsigned char *)pem, len);
    } else {
        unsigned char *z = malloc(len + 1);
        if (!z) {
            WHY("no memory for the authority");
            return false;
        }
        memcpy(z, pem, len);
        z[len] = 0;
        rc = mbedtls_x509_crt_parse(&c->ca, z, len + 1);
        free(z);
    }
    if (rc < 0 || c->ca.version == 0) {
        WHY("the authority given is not a PEM certificate (-0x%04x)", (unsigned)(rc < 0 ? -rc : rc));
        return false;
    }
    mbedtls_ssl_conf_ca_chain(&c->conf, &c->ca, NULL);
    return true;
}

/* ==========================================================================
 * The socket
 * ========================================================================== */

/* Sets SO_RCVTIMEO or SO_SNDTIMEO only when it changes. Never 0: for a socket
 * 0 means "wait forever". */
static void set_timeout(aos_tls_t *c, bool rcv, int ms)
{
    if (ms < 1) {
        ms = 1;
    }
    int *cur = rcv ? &c->rcv_ms : &c->snd_ms;
    if (*cur == ms) {
        return;
    }
    struct timeval tv = { .tv_sec = ms / 1000, .tv_usec = (ms % 1000) * 1000 };
    setsockopt(c->fd, SOL_SOCKET, rcv ? SO_RCVTIMEO : SO_SNDTIMEO, &tv, sizeof(tv));
    *cur = ms;
}

/* Connects with a time limit. SO_RCVTIMEO does not cover connect, so it has
 * to be set non-blocking and waited on with select. */
static int sock_connect(const char *host, int port, int timeout_ms)
{
    char service[8];
    snprintf(service, sizeof(service), "%d", port);

    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family   = AF_INET;        /* the board does not always have IPv6 */
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, service, &hints, &res) != 0 || !res) {
        return AOS_HTTP_ERR_DNS;
    }

    int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0) {
        freeaddrinfo(res);
        return AOS_HTTP_ERR_CONNECT;
    }

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, res->ai_addr, res->ai_addrlen);
    freeaddrinfo(res);

    if (rc != 0) {
        if (errno != EINPROGRESS) {
            close(fd);
            return AOS_HTTP_ERR_CONNECT;
        }
        fd_set w;
        FD_ZERO(&w);
        FD_SET(fd, &w);
        struct timeval tv = { .tv_sec = timeout_ms / 1000, .tv_usec = (timeout_ms % 1000) * 1000 };
        if (select(fd + 1, NULL, &w, NULL, &tv) <= 0) {
            close(fd);
            return AOS_HTTP_ERR_CONNECT;
        }
        int err = 0;
        socklen_t elen = sizeof(err);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) != 0 || err != 0) {
            close(fd);
            return AOS_HTTP_ERR_CONNECT;
        }
    }

    fcntl(fd, F_SETFL, flags);          /* back to blocking, now with timeouts */
#ifdef SO_NOSIGPIPE
    /* macOS: a peer that closes while we write must be an error, not a
     * SIGPIPE that takes the whole simulator down. lwIP has no signals. */
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
    return fd;
}

/* mbedtls talks to the socket through these two. A timeout arrives as EAGAIN
 * and is translated to WANT_READ/WANT_WRITE: the handshake loop retries it
 * against its deadline, a read reports AOS_TLS_TIMEOUT. */
static int bio_send(void *ctx, const unsigned char *buf, size_t len)
{
    int n = send(*(int *)ctx, buf, len, 0);
    if (n < 0) {
        return (errno == EAGAIN || errno == EWOULDBLOCK) ? MBEDTLS_ERR_SSL_WANT_WRITE
                                                         : MBEDTLS_ERR_NET_SEND_FAILED;
    }
    return n;
}

static int bio_recv(void *ctx, unsigned char *buf, size_t len)
{
    int n = recv(*(int *)ctx, buf, len, 0);
    if (n < 0) {
        return (errno == EAGAIN || errno == EWOULDBLOCK) ? MBEDTLS_ERR_SSL_WANT_READ
                                                         : MBEDTLS_ERR_NET_RECV_FAILED;
    }
    return n;
}

/* The verification flags in words. The return code alone says nothing
 * ("-0x2700, verify failed" for all of them); these are what a person needs
 * to fix it. */
static void why_verify(uint32_t flags, const char *host, char *why, size_t why_n)
{
    if (flags & MBEDTLS_X509_BADCERT_CN_MISMATCH) {
        WHY("the certificate is not for %s", host);
    } else if (flags & MBEDTLS_X509_BADCERT_NOT_TRUSTED) {
        WHY("certificate for %s is not signed by a trusted authority", host);
    } else if (flags & MBEDTLS_X509_BADCERT_EXPIRED) {
        WHY("the certificate for %s has expired", host);
    } else if (flags & MBEDTLS_X509_BADCERT_REVOKED) {
        WHY("the certificate for %s is revoked", host);
    } else if (flags) {
        WHY("certificate for %s rejected (flags 0x%lx)", host, (unsigned long)flags);
    }
}

/* ==========================================================================
 * The four calls
 * ========================================================================== */

void aos_tls_close(aos_tls_t *c)
{
    if (c->tls) {
        mbedtls_ssl_close_notify(&c->ssl);
        mbedtls_ssl_free(&c->ssl);
        mbedtls_ssl_config_free(&c->conf);
        mbedtls_ctr_drbg_free(&c->drbg);
        mbedtls_entropy_free(&c->ent);
        c->tls = false;
    }
    mbedtls_x509_crt_free(&c->ca);
    if (c->fd >= 0) {
        close(c->fd);
        c->fd = -1;
    }
}

/* Both calls. With ca_pem, the chain is verified against it alone and the
 * certificate against 'name' (the host when NULL or empty). The session is
 * cached under "name@host#" and the authority's fingerprint then: a resumed
 * session is not verified again, so one verified against another authority
 * (or the bundle) must never be resumed by it - the first test did exactly
 * that, and connected with the wrong CA. */
/* One try: the connection, and its handshake with the stored session if
 * 'resume' (*resumed says whether there was one to resume). */
static int tls_handshake(aos_tls_t *c, const char *host, const char *ca_pem, size_t ca_len, const char *name,
                         const char *key, bool resume, bool *resumed, bool verify, int timeout_ms, char *why,
                         size_t why_n);

static int tls_attempt(aos_tls_t *c, const char *host, int port, unsigned flags,
                       const char *ca_pem, size_t ca_len, const char *name, const char *key,
                       bool resume, bool *resumed, int timeout_ms, char *why, size_t why_n)
{
    bool tls = (flags & AOS_TLS_ENCRYPT) != 0;
    memset(c, 0, sizeof(*c));
    c->fd = -1;
    mbedtls_x509_crt_init(&c->ca);
    WHY("%s", "");
    if (timeout_ms < 1) {
        timeout_ms = 1;
    }

    /* The time first, and BEFORE spending the handshake. A certificate is
     * verified against the clock: with no time there is no way to know whether
     * it is still valid, and the error coming out of the handshake does not
     * explain it (see below). */
    bool verify = !(flags & AOS_TLS_UNVERIFIED);
    if (tls && verify && !aos_hal_time_is_valid()) {
        WHY("no valid time yet: a certificate cannot be checked");
        return AOS_HTTP_ERR_SIN_HORA;
    }

    int fd = sock_connect(host, port, timeout_ms);
    if (fd < 0) {
        if (fd == AOS_HTTP_ERR_DNS) {
            WHY("cannot resolve %s", host);
        } else {
            WHY("cannot connect to %s:%d", host, port);
        }
        return fd;                     /* already an AOS_HTTP_ERR_* */
    }
    c->fd = fd;
    set_timeout(c, true, timeout_ms);
    set_timeout(c, false, timeout_ms);
    if (flags & AOS_TLS_NODELAY) {
        int one = 1;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    }
    if (!tls) {
        return 0;
    }
    return tls_handshake(c, host, ca_pem, ca_len, name, key, resume, resumed, verify, timeout_ms, why, why_n);
}

/* The TLS half, on c->fd already connected: aos_tls_open's, and
 * aos_tls_starttls's on a socket that spoke in the clear first. */
static int tls_handshake(aos_tls_t *c, const char *host, const char *ca_pem, size_t ca_len, const char *name,
                         const char *key, bool resume, bool *resumed, bool verify, int timeout_ms, char *why,
                         size_t why_n)
{
    mbedtls_ssl_init(&c->ssl);
    mbedtls_ssl_config_init(&c->conf);
    mbedtls_entropy_init(&c->ent);
    mbedtls_ctr_drbg_init(&c->drbg);
    c->tls = true;

    if (mbedtls_ctr_drbg_seed(&c->drbg, mbedtls_entropy_func, &c->ent,
                              (const unsigned char *)"aos", 3) != 0 ||
        mbedtls_ssl_config_defaults(&c->conf, MBEDTLS_SSL_IS_CLIENT,
                                    MBEDTLS_SSL_TRANSPORT_STREAM,
                                    MBEDTLS_SSL_PRESET_DEFAULT) != 0) {
        WHY("TLS setup failed");
        aos_tls_close(c);
        return AOS_HTTP_ERR_TLS;
    }

    /* VERIFY_REQUIRED and not OPTIONAL: if the chain cannot be verified, the
     * connection does not go out. A TLS that accepts any certificate gives the
     * same feeling of security with none of the properties. */
    mbedtls_ssl_conf_authmode(&c->conf, verify ? MBEDTLS_SSL_VERIFY_REQUIRED : MBEDTLS_SSL_VERIFY_NONE);
    mbedtls_ssl_conf_rng(&c->conf, mbedtls_ctr_drbg_random, &c->drbg);

    if (verify && (ca_pem ? !trust_pem(c, ca_pem, ca_len, why, why_n) : !trust_attach(c, why, why_n))) {
        aos_tls_close(c);
        return AOS_HTTP_ERR_TLS;
    }

    /* set_hostname is mandatory, and for two different reasons: it sends SNI
     * (without it, a server with several sites answers with the wrong
     * certificate) and it is against this name that the certificate's is
     * compared. An IP address is compared the same way, against the
     * certificate's names. With a name of the caller's, that name. */
    if (mbedtls_ssl_setup(&c->ssl, &c->conf) != 0 ||
        mbedtls_ssl_set_hostname(&c->ssl, name) != 0) {
        WHY("TLS setup failed");
        aos_tls_close(c);
        return AOS_HTTP_ERR_TLS;
    }

    if (resume && session_restore(c, key) && resumed) {
        *resumed = true;
    }
    mbedtls_ssl_set_bio(&c->ssl, &c->fd, bio_send, bio_recv, NULL);

    uint64_t limite = aos_hal_uptime_ms() + (uint64_t)timeout_ms;
    int rc;
    while ((rc = mbedtls_ssl_handshake(&c->ssl)) != 0) {
        if (rc != MBEDTLS_ERR_SSL_WANT_READ && rc != MBEDTLS_ERR_SSL_WANT_WRITE) {
            break;
        }
        if (aos_hal_uptime_ms() > limite) {
            WHY("TLS handshake with %s timed out", host);
            aos_tls_close(c);
            return AOS_HTTP_ERR_TLS;
        }
    }

    if (rc != 0) {
        /* The return code is not enough to know what happened: "the board is
         * in the past" and "I do not know that CA" are both -0x2700. What
         * separates them is in the verification flags, and with the clock
         * wrong BOTH come back set at once -if the board believes it is 2015,
         * the bundle's root is not valid yet either-, so BADCERT_FUTURE is
         * looked at first. */
        uint32_t vflags = mbedtls_ssl_get_verify_result(&c->ssl);
        aos_tls_close(c);
        if (vflags != (uint32_t)-1 && (vflags & MBEDTLS_X509_BADCERT_FUTURE)) {
            WHY("the clock is behind the certificate for %s", name);
            return AOS_HTTP_ERR_SIN_HORA;
        }
        if (vflags != (uint32_t)-1 && vflags) {
            why_verify(vflags, name, why, why_n);
        } else {
            WHY("TLS handshake with %s failed (-0x%04x)", host, (unsigned)-rc);
        }
        return AOS_HTTP_ERR_TLS;
    }

    session_save(c, key);
    return 0;
}

static int tls_open(aos_tls_t *c, const char *host, int port, unsigned flags,
                    const char *ca_pem, size_t ca_len, const char *name,
                    int timeout_ms, char *why, size_t why_n)
{
    if (!name || !name[0]) {
        name = host;
    }
    char key[96];
    if (ca_pem) {
        unsigned char h[32];
        mbedtls_sha256((const unsigned char *)ca_pem, ca_len && ca_pem[ca_len - 1] == '\0' ? ca_len - 1 : ca_len, h, 0);
        snprintf(key, sizeof(key), "%.48s@%.24s#%02x%02x%02x%02x%02x%02x%02x%02x", name, host,
                 h[0], h[1], h[2], h[3], h[4], h[5], h[6], h[7]);
    } else if (flags & AOS_TLS_UNVERIFIED) {
        /* never the same entry as a verified session to that host: a
         * resumed session is not verified again */
        snprintf(key, sizeof(key), "~unverified@%s", host);
    } else {
        snprintf(key, sizeof(key), "%s", host);
    }
    bool resumed = false;
    int rc = tls_attempt(c, host, port, flags, ca_pem, ca_len, name, key, true, &resumed, timeout_ms, why, why_n);
    if (rc == AOS_HTTP_ERR_TLS && resumed) {
        /* the stored session broke the handshake: forgotten, and once more
         * without it, with the whole timeout again (header) */
        aos_hal_log("tls", "%s: resuming the stored session failed (%s); again without it", host,
                    why && why_n ? why : "");
        session_forget(key);
        rc = tls_attempt(c, host, port, flags, ca_pem, ca_len, name, key, false, NULL, timeout_ms, why, why_n);
    }
    return rc;
}

int aos_tls_open(aos_tls_t *c, const char *host, int port, unsigned flags,
                 int timeout_ms, char *why, size_t why_n)
{
    return tls_open(c, host, port, flags, NULL, 0, NULL, timeout_ms, why, why_n);
}

int aos_tls_peer_cert(aos_tls_t *c, const uint8_t **der)
{
    if (der) *der = NULL;
    if (!c || !c->tls) {
        return 0;
    }
    const mbedtls_x509_crt *crt = mbedtls_ssl_get_peer_cert(&c->ssl);
    if (!crt || !crt->raw.p || !crt->raw.len) {
        return 0;               /* a resumed session keeps no certificate */
    }
    if (der) *der = crt->raw.p;
    return (int)crt->raw.len;
}

int64_t aos_tls_peer_not_after(aos_tls_t *c)
{
    if (!c || !c->tls) {
        return 0;
    }
    const mbedtls_x509_crt *crt = mbedtls_ssl_get_peer_cert(&c->ssl);
    if (!crt) {
        return 0;
    }
    const mbedtls_x509_time *t = &crt->valid_to;
    if (t->year < 1970 || t->mon < 1 || t->mon > 12) {
        return 0;
    }
    /* the certificate's time is UTC: a timegm of our own, there is none */
    int64_t days = 0;
    for (int y = 1970; y < t->year; y++) days += (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0)) ? 366 : 365;
    static const int cum[12] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
    days += cum[t->mon - 1] + t->day - 1;
    if (t->mon > 2 && (t->year % 4 == 0 && (t->year % 100 != 0 || t->year % 400 == 0))) days++;
    return days * 86400 + (int64_t)t->hour * 3600 + t->min * 60 + t->sec;
}

int aos_tls_starttls(aos_tls_t *c, const char *host, int timeout_ms, char *why, size_t why_n)
{
    if (!c || c->fd < 0 || c->tls || !host || !*host) {
        WHY("STARTTLS needs a connection open in the clear");
        return AOS_HTTP_ERR_TLS;
    }
    if (!aos_hal_time_is_valid()) {
        WHY("no valid time yet: a certificate cannot be checked");
        aos_tls_close(c);
        return AOS_HTTP_ERR_SIN_HORA;
    }
    if (timeout_ms < 1) {
        timeout_ms = 1;
    }
    /* no session resumed: the server's plain greeting came first, and a
     * resumed session saves too little to be worth a second try here */
    return tls_handshake(c, host, NULL, 0, host, host, false, NULL, true, timeout_ms, why, why_n);
}

int aos_tls_open_trust(aos_tls_t *c, const char *host, int port, unsigned flags,
                       const char *ca_pem, size_t ca_len, const char *name,
                       int timeout_ms, char *why, size_t why_n)
{
    if (!ca_pem || !ca_len) {
        memset(c, 0, sizeof(*c));
        c->fd = -1;
        if (why && why_n) snprintf(why, why_n, "no authority given");
        return AOS_HTTP_ERR_TLS;
    }
    return tls_open(c, host, port, flags | AOS_TLS_ENCRYPT, ca_pem, ca_len, name, timeout_ms, why, why_n);
}

bool aos_tls_send(aos_tls_t *c, const void *data, int len, int timeout_ms)
{
    const unsigned char *buf = data;
    if (c->fd < 0) {
        return false;
    }
    set_timeout(c, false, timeout_ms);
    int sent = 0;
    int reintentos = 0;
    while (sent < len) {
        if (!c->tls) {
            int w = send(c->fd, buf + sent, len - sent, 0);
            if (w <= 0) {
                return false;
            }
            sent += w;
            continue;
        }
        int w = mbedtls_ssl_write(&c->ssl, buf + sent, len - sent);
        if (w == MBEDTLS_ERR_SSL_WANT_READ || w == MBEDTLS_ERR_SSL_WANT_WRITE) {
            if (++reintentos > TLS_REINTENTOS) {
                return false;
            }
            continue;
        }
        if (w <= 0) {
            return false;
        }
        reintentos = 0;
        sent += w;
    }
    return true;
}

int aos_tls_recv(aos_tls_t *c, void *buf, int max, int timeout_ms)
{
    if (c->fd < 0) {
        return -1;
    }
    set_timeout(c, true, timeout_ms);
    if (!c->tls) {
        int n = recv(c->fd, buf, max, 0);
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            return AOS_TLS_TIMEOUT;
        }
        return n < 0 ? -1 : n;
    }
    /* A partial record left by a timeout stays inside mbedtls and the next
     * call resumes it: that is how mbedtls's non-blocking reads work. */
    int r = mbedtls_ssl_read(&c->ssl, (unsigned char *)buf, max);
    if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) {
        return AOS_TLS_TIMEOUT;
    }
    /* An announced close is a legitimate ending, just like the bare socket's
     * EOF: with HTTP/1.0 that is how every response ends. */
    if (r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) {
        return 0;
    }
    return r < 0 ? -1 : r;
}

aos_tls_t *aos_tls_new(void)
{
#ifdef AOS_SIM
    aos_tls_t *c = calloc(1, sizeof(*c));
#else
    /* PSRAM: ~2 KB of contexts with no reason to come out of internal RAM;
     * mbedtls's own buffers are there already (EXTERNAL_MEM_ALLOC). */
    aos_tls_t *c = heap_caps_calloc(1, sizeof(*c), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!c) {
        c = calloc(1, sizeof(*c));
    }
#endif
    if (c) {
        c->fd = -1;
    }
    return c;
}

void aos_tls_free(aos_tls_t *c)
{
    if (c) {
        aos_tls_close(c);
        free(c);
    }
}
