/*
 * P4OS - Celulares: the board's own RSA 2048 key, the one a phone asks
 * about once ("Allow USB debugging?") and then remembers.
 *
 * ADB signs a 20-byte token from the phone as if it were a SHA-1 digest
 * (PKCS#1 v1.5) and sends its public key in Android's own layout
 * (RSAPublicKey: the modulus, -1/n[0] mod 2^32 and R^2 mod n, as words),
 * base64 with a name after it. The firmware lends no RSA to the apps, so
 * this is a small one of its own: Montgomery arithmetic on 32-bit words,
 * keys made with Miller-Rabin, signatures with the CRT. Kept as p and q;
 * the rest is worked out again when it is loaded.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define CEL_RSA_WORDS  64               /* 2048 bits */
#define CEL_RSA_HALF   32
#define CEL_RSA_BYTES  256

typedef struct {
    uint32_t n[CEL_RSA_WORDS];
    uint32_t p[CEL_RSA_HALF], q[CEL_RSA_HALF];
    uint32_t dp[CEL_RSA_HALF], dq[CEL_RSA_HALF], qinv[CEL_RSA_HALF];
    uint32_t n0inv;                     /* -1/n[0] mod 2^32 */
    uint32_t rr[CEL_RSA_WORDS];         /* 2^4096 mod n */
    bool ok;
} cel_rsa_t;

/* A new key: several seconds on the board, from a thread. *cancel, when it
 * turns true, gives up (false). */
bool cel_rsa_generate(cel_rsa_t *k, volatile bool *cancel);
/* p and q big-endian, 128 bytes each, as cel_rsa_export wrote them; checked
 * by signing and verifying once */
bool cel_rsa_import(cel_rsa_t *k, const uint8_t p[128], const uint8_t q[128]);
void cel_rsa_export(const cel_rsa_t *k, uint8_t p[128], uint8_t q[128]);
/* ADB's AUTH signature over the phone's token */
bool cel_rsa_sign_token(const cel_rsa_t *k, const uint8_t *token, int len, uint8_t sig[CEL_RSA_BYTES]);
/* The public key as ADB sends it: base64 of RSAPublicKey, a space and the
 * name, NUL-terminated. The length with the NUL, or 0 if cap is short. */
int  cel_rsa_pubkey_adb(const cel_rsa_t *k, const char *name, char *out, int cap);
/* A short fingerprint to show (the first bytes of SHA-256 of that blob) */
void cel_rsa_fingerprint(const cel_rsa_t *k, char *out, int cap);
