/*
 * P4OS - The HAL's connection: a bare TCP socket or a TLS tunnel over it,
 * behind one type. Internal to the HAL, the same file on the board and in the
 * simulator (aos_tls.c).
 *
 * Users: aos_http.c (requests and aos_http_stream_*, the radio) and aos_ws.c
 * (Home Assistant over ws:// and wss://). Most apps use aos_hal_http_* and
 * aos_hal_tcp_*; the calls are in the symbol table for the ones that speak a
 * protocol of their own over TLS (Impresoras 3D: MQTT to Bambu Lab), which
 * declare them without including this header (it pulls in mbedtls's).
 *
 * Every call takes its own timeout, so one connection can do a 10 s HTTP
 * request, a 1 s radio read or a 100 ms WebSocket poll without anybody
 * touching the socket underneath.
 *
 * The struct is public so a caller can put it where it wants: on its stack
 * (aos_http.c's request task, as before) or in PSRAM (aos_tls_new()). An
 * mbedtls context is ~2 KB; its record buffers are allocated by mbedtls
 * itself and, on the board, land in PSRAM (CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "mbedtls/ssl.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/x509_crt.h"

/* aos_tls_open() flags */
#define AOS_TLS_ENCRYPT  0x01u   /* negotiate TLS; without it, a bare socket */
#define AOS_TLS_NODELAY  0x02u   /* TCP_NODELAY: small messages that each wait for an answer */
/* No certificate check: for an appliance on the local network whose TLS is
 * a self-signed certificate of its own and nothing to check it against (a
 * Google Cast device on 8009). The system's Cast client only (aos_netout_cast.c),
 * never for anything that crosses the internet. Its sessions are cached
 * apart from verified ones. New on 2026-12-06. */
#define AOS_TLS_UNVERIFIED 0x04u

/* aos_tls_recv(): nothing arrived within the timeout. Not an error. */
#define AOS_TLS_TIMEOUT  (-2)

typedef struct {
    int                      fd;
    bool                     tls;
    int                      rcv_ms;    /* what SO_RCVTIMEO / SO_SNDTIMEO are set to now */
    int                      snd_ms;
    mbedtls_ssl_context      ssl;
    mbedtls_ssl_config       conf;
    mbedtls_entropy_context  ent;
    mbedtls_ctr_drbg_context drbg;
    mbedtls_x509_crt         ca;        /* the simulator's store, or aos_tls_open_trust's authority */
} aos_tls_t;

/* Connects (and with AOS_TLS_ENCRYPT verifies and negotiates) within
 * timeout_ms for the TCP connect and again for the handshake. 0, or one of
 * the AOS_HTTP_ERR_* of aos_hal.h: DNS, CONNECT, SIN_HORA (no valid time, or
 * the certificate is from the future, which is the same thing), TLS.
 * 'why', if not NULL, gets one line a person can read ("certificate for
 * 127.0.0.1 is not signed by a trusted authority"). On failure nothing is
 * left open. */
int  aos_tls_open(aos_tls_t *c, const char *host, int port, unsigned flags,
                  int timeout_ms, char *why, size_t why_n);

/* aos_tls_open() against an authority and a name the caller gives, for a
 * device that signs its own certificates: the chain is verified against the
 * certificates in ca_pem ONLY (ca_len bytes; the terminating NUL may be
 * counted or not), not the bundle, and the server's certificate is checked
 * against 'name' instead of 'host' (also sent as SNI; NULL or "" is the
 * host). A Bambu Lab printer: its "BBL CA" and its serial number. Still
 * VERIFY_REQUIRED, never "any certificate": one not from that authority or
 * not for that name does not connect, and 'why' says which. Always TLS
 * (AOS_TLS_ENCRYPT is implied); the same return codes as aos_tls_open().
 * New after 0.22.0 (2026-10-25). */
int  aos_tls_open_trust(aos_tls_t *c, const char *host, int port, unsigned flags,
                        const char *ca_pem, size_t ca_len, const char *name,
                        int timeout_ms, char *why, size_t why_n);

/* STARTTLS: the TLS handshake on a connection opened in the clear
 * (aos_tls_open without AOS_TLS_ENCRYPT) that already said STARTTLS to the
 * server (IMAP on 143, SMTP on 587, POP3, XMPP). The same verification as
 * aos_tls_open, against 'host'; the same return codes. On failure the
 * connection is closed: never go on in the clear after asking for TLS.
 * New after 0.36.0 (2026-11-29; Correo asked for it). */
int  aos_tls_starttls(aos_tls_t *c, const char *host, int timeout_ms, char *why, size_t why_n);

/* The server's certificate of a TLS connection, DER: its length and *der
 * pointing into the connection (valid until aos_tls_close), or 0 when there
 * is none to give (not TLS, or a resumed session, which keeps none). And
 * when it stops being valid, as seconds since 1970 UTC (0: unknown), for
 * whoever watches certificates expire (Estado de la casa, which read it
 * with a ClientHello of its own that a TLS 1.3-only server refuses).
 * New after 0.36.0 (2026-11-29). */
int     aos_tls_peer_cert(aos_tls_t *c, const uint8_t **der);
int64_t aos_tls_peer_not_after(aos_tls_t *c);

/* Everything or nothing: true if all 'len' bytes went out. Gives up once a
 * write has waited timeout_ms (plus one grace round on TLS). */
bool aos_tls_send(aos_tls_t *c, const void *buf, int len, int timeout_ms);

/* >0 bytes, 0 the other side closed cleanly (EOF or close_notify),
 * AOS_TLS_TIMEOUT nothing within timeout_ms, -1 broken. Bytes mbedtls has
 * already decrypted come back without waiting. */
int  aos_tls_recv(aos_tls_t *c, void *buf, int max, int timeout_ms);

/* Sends close_notify if it was TLS, frees everything, closes the socket.
 * Safe on a connection that failed to open or was already closed. */
void aos_tls_close(aos_tls_t *c);

/* A zeroed aos_tls_t in PSRAM on the board (plain calloc in the simulator),
 * for connections that outlive a function. aos_tls_free() closes it too. */
aos_tls_t *aos_tls_new(void);
void       aos_tls_free(aos_tls_t *c);
