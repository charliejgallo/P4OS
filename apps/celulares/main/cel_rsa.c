/*
 * P4OS - Celulares: RSA 2048 for ADB's authentication (cel_rsa.h).
 *
 * Numbers are arrays of 32-bit words, least significant first. Products
 * go through uint64_t (mul + mulhu on the P4); nothing here divides or
 * shifts a 64-bit value by a variable, so no libgcc helper the firmware
 * does not lend is pulled in.
 */
#include "cel_rsa.h"

#include <stdlib.h>
#include <string.h>

#ifndef CEL_RSA_HOST_TEST
#include "aos_hal.h"
#define rnd_bytes(b, n) aos_hal_random(b, n)
#else
void rnd_bytes(void *b, size_t n);
#endif

#define E_PUB 65537u
#define MAXW  CEL_RSA_WORDS

/* ---- plain arithmetic ---- */

static int bn_cmp(const uint32_t *a, const uint32_t *b, int n)
{
    for (int i = n - 1; i >= 0; i--)
        if (a[i] != b[i]) return a[i] > b[i] ? 1 : -1;
    return 0;
}

static uint32_t bn_sub(uint32_t *r, const uint32_t *a, const uint32_t *b, int n)
{
    uint32_t borrow = 0;
    for (int i = 0; i < n; i++) {
        uint64_t d = (uint64_t)a[i] - b[i] - borrow;
        r[i] = (uint32_t)d;
        borrow = (uint32_t)(d >> 32) & 1;
    }
    return borrow;
}

static uint32_t bn_add(uint32_t *r, const uint32_t *a, const uint32_t *b, int n)
{
    uint32_t c = 0;
    for (int i = 0; i < n; i++) {
        uint64_t s = (uint64_t)a[i] + b[i] + c;
        r[i] = (uint32_t)s;
        c = (uint32_t)(s >> 32);
    }
    return c;
}

static bool bn_is_zero(const uint32_t *a, int n)
{
    for (int i = 0; i < n; i++)
        if (a[i]) return false;
    return true;
}

/* x = 2x mod m, for x < m */
static void bn_dbl_mod(uint32_t *x, const uint32_t *m, int n)
{
    uint32_t top = x[n - 1] >> 31;
    for (int i = n - 1; i > 0; i--) x[i] = (x[i] << 1) | (x[i - 1] >> 31);
    x[0] <<= 1;
    if (top || bn_cmp(x, m, n) >= 0) bn_sub(x, x, m, n);
}

/* r = a mod m, a of na words, m of n words (top word not 0), bit by bit */
static void bn_mod(uint32_t *r, const uint32_t *a, int na, const uint32_t *m, int n)
{
    memset(r, 0, n * sizeof *r);
    for (int i = na - 1; i >= 0; i--)
        for (int b = 31; b >= 0; b--) {
            bn_dbl_mod(r, m, n);
            if ((a[i] >> b) & 1) {
                /* r < m, so r + 1 <= m and it fits */
                for (int k = 0; k < n && ++r[k] == 0; k++) {}
                if (bn_cmp(r, m, n) >= 0) bn_sub(r, r, m, n);
            }
        }
}

/* r (na + nb words) = a * b */
static void bn_mul(uint32_t *r, const uint32_t *a, int na, const uint32_t *b, int nb)
{
    memset(r, 0, (na + nb) * sizeof *r);
    for (int i = 0; i < nb; i++) {
        uint32_t c = 0;
        for (int j = 0; j < na; j++) {
            uint64_t t = (uint64_t)a[j] * b[i] + r[i + j] + c;
            r[i + j] = (uint32_t)t;
            c = (uint32_t)(t >> 32);
        }
        r[i + na] = c;
    }
}

/* a mod d for a small d (< 2^32) */
static uint32_t bn_mod_small(const uint32_t *a, int n, uint32_t d)
{
    uint64_t r = 0;
    for (int i = n - 1; i >= 0; i--) r = ((r << 32) | a[i]) % d;
    return (uint32_t)r;
}

/* ---- Montgomery ---- */

typedef struct {
    const uint32_t *m;
    int n;
    uint32_t minv;                  /* -1/m[0] mod 2^32 */
    uint32_t rr[MAXW];              /* R^2 mod m */
} mont_t;

static uint32_t neg_inv32(uint32_t m0)
{
    uint32_t x = 1;
    for (int i = 0; i < 5; i++) x *= 2 - m0 * x;  /* Newton: 1, 2, 4... 32 bits */
    return (uint32_t)0 - x;
}

static void mont_init(mont_t *c, const uint32_t *m, int n)
{
    c->m = m;
    c->n = n;
    c->minv = neg_inv32(m[0]);
    memset(c->rr, 0, sizeof c->rr);
    c->rr[0] = 1;
    for (int i = 0; i < 64 * n; i++) bn_dbl_mod(c->rr, m, n);
}

/* r = a * b / R mod m (CIOS); r may be a or b */
static void mont_mul(const mont_t *c, uint32_t *r, const uint32_t *a, const uint32_t *b)
{
    int n = c->n;
    const uint32_t *m = c->m;
    uint32_t t[MAXW + 2];
    memset(t, 0, (n + 2) * sizeof *t);
    for (int i = 0; i < n; i++) {
        uint64_t s;
        uint32_t carry = 0, bi = b[i];
        for (int j = 0; j < n; j++) {
            s = (uint64_t)a[j] * bi + t[j] + carry;
            t[j] = (uint32_t)s;
            carry = (uint32_t)(s >> 32);
        }
        s = (uint64_t)t[n] + carry;
        t[n] = (uint32_t)s;
        t[n + 1] = (uint32_t)(s >> 32);
        uint32_t q = t[0] * c->minv;
        s = (uint64_t)q * m[0] + t[0];
        carry = (uint32_t)(s >> 32);
        for (int j = 1; j < n; j++) {
            s = (uint64_t)q * m[j] + t[j] + carry;
            t[j - 1] = (uint32_t)s;
            carry = (uint32_t)(s >> 32);
        }
        s = (uint64_t)t[n] + carry;
        t[n - 1] = (uint32_t)s;
        t[n] = t[n + 1] + (uint32_t)(s >> 32);
    }
    if (t[n] || bn_cmp(t, m, n) >= 0) bn_sub(t, t, m, n);
    memcpy(r, t, n * sizeof *r);
}

/* r = base^exp mod m (base < m), exp of ne words; a 4-bit window. Normal
 * form in and out. False only when out of memory. */
static bool mont_pow(const mont_t *c, uint32_t *r, const uint32_t *base, const uint32_t *exp, int ne)
{
    int n = c->n;
    uint32_t *tab = malloc(16 * MAXW * sizeof *tab);
    if (!tab) return false;
    uint32_t one[MAXW] = { 1 };
    mont_mul(c, tab, one, c->rr);                       /* R mod m: 1 */
    mont_mul(c, tab + MAXW, base, c->rr);               /* base */
    for (int i = 2; i < 16; i++) mont_mul(c, tab + i * MAXW, tab + (i - 1) * MAXW, tab + MAXW);
    uint32_t acc[MAXW];
    memcpy(acc, tab, n * sizeof *acc);
    bool started = false;
    for (int i = ne - 1; i >= 0; i--)
        for (int sh = 28; sh >= 0; sh -= 4) {
            unsigned w = (exp[i] >> sh) & 15;
            if (started)
                for (int k = 0; k < 4; k++) mont_mul(c, acc, acc, acc);
            if (w) {
                mont_mul(c, acc, acc, tab + w * MAXW);
                started = true;
            }
        }
    mont_mul(c, r, acc, one);
    free(tab);
    return true;
}

/* ---- primes ---- */

static uint16_t s_primes[600];
static int s_nprimes;

static void small_primes(void)
{
    if (s_nprimes) return;
    for (uint32_t v = 3; s_nprimes < (int)(sizeof s_primes / sizeof s_primes[0]); v += 2) {
        bool p = true;
        for (int i = 0; i < s_nprimes && (uint32_t)s_primes[i] * s_primes[i] <= v; i++)
            if (v % s_primes[i] == 0) {
                p = false;
                break;
            }
        if (p) s_primes[s_nprimes++] = (uint16_t)v;
    }
}

/* Miller-Rabin with the given number of random bases (2 first) */
static bool probably_prime(const uint32_t *w, int n, int rounds, volatile bool *cancel)
{
    mont_t *c = malloc(sizeof *c);
    if (!c) return false;
    mont_init(c, w, n);
    uint32_t wm1[MAXW], d[MAXW], one_m[MAXW], neg_m[MAXW], x[MAXW], a[MAXW];
    uint32_t one[MAXW] = { 1 };
    bn_sub(wm1, w, one, n);
    memcpy(d, wm1, n * sizeof *d);
    int s = 0;
    while (!(d[0] & 1)) {
        for (int i = 0; i < n - 1; i++) d[i] = (d[i] >> 1) | (d[i + 1] << 31);
        d[n - 1] >>= 1;
        s++;
    }
    mont_mul(c, one_m, one, c->rr);
    bn_sub(neg_m, w, one_m, n);
    bool prime = true;
    for (int r = 0; r < rounds && prime; r++) {
        if (cancel && *cancel) {
            prime = false;
            break;
        }
        memset(a, 0, sizeof a);
        if (r == 0) a[0] = 2;
        else {
            rnd_bytes(a, (n - 1) * 4);
            if (bn_is_zero(a, n - 1)) a[0] = 3;
        }
        if (!mont_pow(c, x, a, d, n)) {
            prime = false;
            break;
        }
        mont_mul(c, x, x, c->rr);                       /* to Montgomery form */
        if (!bn_cmp(x, one_m, n) || !bn_cmp(x, neg_m, n)) continue;
        bool found = false;
        for (int i = 1; i < s; i++) {
            mont_mul(c, x, x, x);
            if (!bn_cmp(x, neg_m, n)) {
                found = true;
                break;
            }
            if (!bn_cmp(x, one_m, n)) break;
        }
        if (!found) prime = false;
    }
    free(c);
    return prime;
}

/* a 1024-bit prime with its two top bits set, p - 1 prime to e */
static bool gen_prime(uint32_t *p, volatile bool *cancel)
{
    small_primes();
    uint16_t res[sizeof s_primes / sizeof s_primes[0]];
    for (;;) {
        if (cancel && *cancel) return false;
        rnd_bytes(p, CEL_RSA_HALF * 4);
        p[CEL_RSA_HALF - 1] |= 0xC0000000u;
        p[0] |= 1;
        for (int i = 0; i < s_nprimes; i++) res[i] = (uint16_t)bn_mod_small(p, CEL_RSA_HALF, s_primes[i]);
        uint32_t re = bn_mod_small(p, CEL_RSA_HALF, E_PUB);
        for (uint32_t delta = 0; delta < 1 << 14; delta += 2) {
            bool ok = (re + delta) % E_PUB != 1;
            for (int i = 0; ok && i < s_nprimes; i++)
                if ((res[i] + delta) % s_primes[i] == 0) ok = false;
            if (!ok) continue;
            uint32_t cand[CEL_RSA_HALF], dl[CEL_RSA_HALF] = { delta };
            if (bn_add(cand, p, dl, CEL_RSA_HALF)) break;
            if (probably_prime(cand, CEL_RSA_HALF, 1, cancel) && probably_prime(cand, CEL_RSA_HALF, 6, cancel)) {
                memcpy(p, cand, sizeof cand);
                return true;
            }
            if (cancel && *cancel) return false;
        }
    }
}

/* inverse of a mod m for small numbers (m prime to a), extended Euclid */
static uint32_t inv_small(uint32_t a, uint32_t m)
{
    int64_t t = 0, nt = 1, r = m, nr = a % m;
    while (nr) {
        int64_t q = r / nr, tmp;
        tmp = t - q * nt; t = nt; nt = tmp;
        tmp = r - q * nr; r = nr; nr = tmp;
    }
    if (t < 0) t += m;
    return (uint32_t)t;
}

/* d = e^-1 mod (p - 1) = (1 + k (p - 1)) / e with k = -(p - 1)^-1 mod e */
static void crt_exp(uint32_t *d, const uint32_t *p)
{
    uint32_t pm1[CEL_RSA_HALF], one[CEL_RSA_HALF] = { 1 };
    bn_sub(pm1, p, one, CEL_RSA_HALF);
    uint32_t mm = bn_mod_small(pm1, CEL_RSA_HALF, E_PUB);
    uint32_t k = (E_PUB - inv_small(mm, E_PUB)) % E_PUB;
    uint32_t t[CEL_RSA_HALF + 1], kk[1] = { k };
    bn_mul(t, pm1, CEL_RSA_HALF, kk, 1);
    uint32_t one2[CEL_RSA_HALF + 1] = { 1 };
    bn_add(t, t, one2, CEL_RSA_HALF + 1);
    uint64_t r = 0;                                     /* divide by e */
    for (int i = CEL_RSA_HALF; i >= 0; i--) {
        uint64_t cur = (r << 32) | t[i];
        t[i] = (uint32_t)(cur / E_PUB);
        r = cur % E_PUB;
    }
    memcpy(d, t, CEL_RSA_HALF * 4);
}

static bool verify_raw(const cel_rsa_t *k, const uint32_t *sig, const uint32_t *msg);
static bool sign_raw(const cel_rsa_t *k, const uint32_t *m, uint32_t *s);

/* everything else from p and q */
static bool complete(cel_rsa_t *k)
{
    k->ok = false;
    if (bn_cmp(k->p, k->q, CEL_RSA_HALF) < 0) {
        uint32_t t[CEL_RSA_HALF];
        memcpy(t, k->p, sizeof t);
        memcpy(k->p, k->q, sizeof t);
        memcpy(k->q, t, sizeof t);
    }
    if (!(k->p[0] & 1) || !(k->q[0] & 1) || !bn_cmp(k->p, k->q, CEL_RSA_HALF)) return false;
    bn_mul(k->n, k->p, CEL_RSA_HALF, k->q, CEL_RSA_HALF);
    if (!(k->n[CEL_RSA_WORDS - 1] >> 31)) return false;
    crt_exp(k->dp, k->p);
    crt_exp(k->dq, k->q);
    /* qinv = q^(p - 2) mod p */
    mont_t *c = malloc(sizeof *c);
    if (!c) return false;
    mont_init(c, k->p, CEL_RSA_HALF);
    uint32_t pm2[CEL_RSA_HALF], two[CEL_RSA_HALF] = { 2 };
    bn_sub(pm2, k->p, two, CEL_RSA_HALF);
    bool ok = mont_pow(c, k->qinv, k->q, pm2, CEL_RSA_HALF);
    free(c);
    if (!ok) return false;
    k->n0inv = neg_inv32(k->n[0]);
    memset(k->rr, 0, sizeof k->rr);
    k->rr[0] = 1;
    for (int i = 0; i < 64 * CEL_RSA_WORDS; i++) bn_dbl_mod(k->rr, k->n, CEL_RSA_WORDS);
    k->ok = true;
    /* a round trip proves the parts fit */
    uint32_t m[CEL_RSA_WORDS], s[CEL_RSA_WORDS];
    rnd_bytes(m, sizeof m);
    m[CEL_RSA_WORDS - 1] &= 0x3FFFFFFF;
    k->ok = sign_raw(k, m, s) && verify_raw(k, s, m);
    return k->ok;
}

bool cel_rsa_generate(cel_rsa_t *k, volatile bool *cancel)
{
    memset(k, 0, sizeof *k);
    for (int tries = 0; tries < 4; tries++) {
        if (!gen_prime(k->p, cancel) || !gen_prime(k->q, cancel)) return false;
        if (complete(k)) return true;
    }
    return false;
}

static void from_be(uint32_t *w, int nw, const uint8_t *b)
{
    for (int i = 0; i < nw; i++) {
        const uint8_t *s = b + (nw - 1 - i) * 4;
        w[i] = (uint32_t)s[0] << 24 | (uint32_t)s[1] << 16 | (uint32_t)s[2] << 8 | s[3];
    }
}

static void to_be(uint8_t *b, const uint32_t *w, int nw)
{
    for (int i = 0; i < nw; i++) {
        uint8_t *d = b + (nw - 1 - i) * 4;
        d[0] = (uint8_t)(w[i] >> 24);
        d[1] = (uint8_t)(w[i] >> 16);
        d[2] = (uint8_t)(w[i] >> 8);
        d[3] = (uint8_t)w[i];
    }
}

bool cel_rsa_import(cel_rsa_t *k, const uint8_t p[128], const uint8_t q[128])
{
    memset(k, 0, sizeof *k);
    from_be(k->p, CEL_RSA_HALF, p);
    from_be(k->q, CEL_RSA_HALF, q);
    return complete(k);
}

void cel_rsa_export(const cel_rsa_t *k, uint8_t p[128], uint8_t q[128])
{
    to_be(p, k->p, CEL_RSA_HALF);
    to_be(q, k->q, CEL_RSA_HALF);
}

/* s = m^d mod n by the CRT */
static bool sign_raw(const cel_rsa_t *k, const uint32_t *m, uint32_t *s)
{
    if (!k->ok) return false;
    mont_t *c = malloc(sizeof *c);
    if (!c) return false;
    uint32_t mp[CEL_RSA_HALF], m1[CEL_RSA_HALF], m2[CEL_RSA_HALF], h[CEL_RSA_HALF];
    bool ok = true;
    mont_init(c, k->q, CEL_RSA_HALF);
    bn_mod(mp, m, CEL_RSA_WORDS, k->q, CEL_RSA_HALF);
    ok = ok && mont_pow(c, m2, mp, k->dq, CEL_RSA_HALF);
    mont_init(c, k->p, CEL_RSA_HALF);
    bn_mod(mp, m, CEL_RSA_WORDS, k->p, CEL_RSA_HALF);
    ok = ok && mont_pow(c, m1, mp, k->dp, CEL_RSA_HALF);
    if (ok) {
        /* h = qinv (m1 - m2) mod p; m2 < q < p */
        if (bn_sub(h, m1, m2, CEL_RSA_HALF)) bn_add(h, h, k->p, CEL_RSA_HALF);
        mont_mul(c, h, h, k->qinv);
        mont_mul(c, h, h, c->rr);
        uint32_t t[CEL_RSA_WORDS], m2w[CEL_RSA_WORDS] = { 0 };
        bn_mul(t, h, CEL_RSA_HALF, k->q, CEL_RSA_HALF);
        memcpy(m2w, m2, sizeof m2);
        bn_add(s, t, m2w, CEL_RSA_WORDS);
    }
    free(c);
    return ok;
}

static bool verify_raw(const cel_rsa_t *k, const uint32_t *sig, const uint32_t *msg)
{
    mont_t *c = malloc(sizeof *c);
    if (!c) return false;
    mont_init(c, k->n, CEL_RSA_WORDS);
    uint32_t r[CEL_RSA_WORDS], e[1] = { E_PUB };
    bool ok = mont_pow(c, r, sig, e, 1) && !bn_cmp(r, msg, CEL_RSA_WORDS);
    free(c);
    return ok;
}

/* EMSA-PKCS1-v1_5 with SHA-1's DigestInfo: what adbd's RSA_verify expects */
static const uint8_t SHA1_INFO[] = { 0x30, 0x21, 0x30, 0x09, 0x06, 0x05, 0x2b, 0x0e,
                                     0x03, 0x02, 0x1a, 0x05, 0x00, 0x04, 0x14 };

bool cel_rsa_sign_token(const cel_rsa_t *k, const uint8_t *token, int len, uint8_t sig[CEL_RSA_BYTES])
{
    if (!k->ok || len != 20) return false;
    uint8_t em[CEL_RSA_BYTES];
    int pad = CEL_RSA_BYTES - 3 - (int)sizeof SHA1_INFO - len;
    em[0] = 0;
    em[1] = 1;
    memset(em + 2, 0xFF, pad);
    em[2 + pad] = 0;
    memcpy(em + 3 + pad, SHA1_INFO, sizeof SHA1_INFO);
    memcpy(em + 3 + pad + sizeof SHA1_INFO, token, len);
    uint32_t m[CEL_RSA_WORDS], s[CEL_RSA_WORDS];
    from_be(m, CEL_RSA_WORDS, em);
    if (!sign_raw(k, m, s)) return false;
    to_be(sig, s, CEL_RSA_WORDS);
    return true;
}

/* RSAPublicKey of Android's libcrypto_utils: little-endian words */
#define BLOB_LEN (4 + 4 + CEL_RSA_BYTES * 2 + 4)

static void put32(uint8_t *b, uint32_t v)
{
    b[0] = (uint8_t)v;
    b[1] = (uint8_t)(v >> 8);
    b[2] = (uint8_t)(v >> 16);
    b[3] = (uint8_t)(v >> 24);
}

static void pub_blob(const cel_rsa_t *k, uint8_t *b)
{
    put32(b, CEL_RSA_WORDS);
    put32(b + 4, k->n0inv);
    for (int i = 0; i < CEL_RSA_WORDS; i++) put32(b + 8 + 4 * i, k->n[i]);
    for (int i = 0; i < CEL_RSA_WORDS; i++) put32(b + 8 + CEL_RSA_BYTES + 4 * i, k->rr[i]);
    put32(b + 8 + 2 * CEL_RSA_BYTES, E_PUB);
}

int cel_rsa_pubkey_adb(const cel_rsa_t *k, const char *name, char *out, int cap)
{
    static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    uint8_t b[BLOB_LEN];
    pub_blob(k, b);
    int need = (BLOB_LEN + 2) / 3 * 4 + 1 + (int)strlen(name) + 1;
    if (cap < need) return 0;
    int o = 0;
    for (int i = 0; i < BLOB_LEN; i += 3) {
        uint32_t v = (uint32_t)b[i] << 16;
        if (i + 1 < BLOB_LEN) v |= (uint32_t)b[i + 1] << 8;
        if (i + 2 < BLOB_LEN) v |= b[i + 2];
        out[o++] = B64[(v >> 18) & 63];
        out[o++] = B64[(v >> 12) & 63];
        out[o++] = i + 1 < BLOB_LEN ? B64[(v >> 6) & 63] : '=';
        out[o++] = i + 2 < BLOB_LEN ? B64[v & 63] : '=';
    }
    out[o++] = ' ';
    strcpy(out + o, name);
    return o + (int)strlen(name) + 1;
}

/* ---- MD5, for the fingerprint the phone shows in its dialog ---- */

static uint32_t rol(uint32_t x, int c) { return (x << c) | (x >> (32 - c)); }

static void md5(const uint8_t *msg, size_t len, uint8_t out[16])
{
    static const uint8_t R[64] = { 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
                                   5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20,
                                   4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
                                   6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21 };
    static const uint32_t K[64] = {
        0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
        0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
        0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
        0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
        0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
        0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
        0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
        0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391 };
    uint32_t h[4] = { 0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476 };
    size_t total = (len + 8) / 64 * 64 + 64;
    uint8_t *m = calloc(1, total);
    if (!m) {
        memset(out, 0, 16);
        return;
    }
    memcpy(m, msg, len);
    m[len] = 0x80;
    uint32_t bits = (uint32_t)len * 8;
    put32(m + total - 8, bits);
    for (size_t off = 0; off < total; off += 64) {
        uint32_t w[16];
        for (int i = 0; i < 16; i++)
            w[i] = m[off + 4 * i] | m[off + 4 * i + 1] << 8 | m[off + 4 * i + 2] << 16 | (uint32_t)m[off + 4 * i + 3] << 24;
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
        for (int i = 0; i < 64; i++) {
            uint32_t f;
            int g;
            if (i < 16) { f = (b & c) | (~b & d); g = i; }
            else if (i < 32) { f = (d & b) | (~d & c); g = (5 * i + 1) & 15; }
            else if (i < 48) { f = b ^ c ^ d; g = (3 * i + 5) & 15; }
            else { f = c ^ (b | ~d); g = (7 * i) & 15; }
            uint32_t t = d;
            d = c;
            c = b;
            b = b + rol(a + f + K[i] + w[g], R[i]);
            a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
    }
    free(m);
    for (int i = 0; i < 4; i++) put32(out + 4 * i, h[i]);
}

void cel_rsa_fingerprint(const cel_rsa_t *k, char *out, int cap)
{
    uint8_t b[BLOB_LEN], d[16];
    pub_blob(k, b);
    md5(b, sizeof b, d);
    int o = 0;
    for (int i = 0; i < 16 && o + 4 <= cap; i++) {
        static const char HX[] = "0123456789ABCDEF";
        if (i) out[o++] = ':';
        out[o++] = HX[d[i] >> 4];
        out[o++] = HX[d[i] & 15];
    }
    out[o < cap ? o : cap - 1] = 0;
}
