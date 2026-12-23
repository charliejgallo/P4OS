/*
 * P4OS - GitHub client: memory and text (gh.h).
 */
#include "gh.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN) && !defined(GH_HOST_TEST)
#include "esp_heap_caps.h"
#define GH_ON_BOARD 1
#endif

void *gh_try(size_t n)
{
    if (!n) n = 1;
#ifdef GH_ON_BOARD
    return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return malloc(n);
#endif
}

void *gh_alloc(size_t n)
{
    void *p = gh_try(n);
    if (p) memset(p, 0, n ? n : 1);
    return p;
}

void *gh_realloc(void *p, size_t n)
{
    if (!n) n = 1;
#ifdef GH_ON_BOARD
    return heap_caps_realloc(p, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return realloc(p, n);
#endif
}

void gh_free(void *p)
{
#ifdef GH_ON_BOARD
    heap_caps_free(p);
#else
    free(p);
#endif
}

char *gh_strndup(const char *s, size_t n)
{
    char *p = gh_alloc(n + 1);
    if (p && n) memcpy(p, s, n);
    return p;
}

char *gh_strdup(const char *s)
{
    return gh_strndup(s ? s : "", s ? strlen(s) : 0);
}

void gh_ncopy(char *dst, size_t n, const char *src, size_t len)
{
    if (!n) return;
    if (len >= n) {
        len = n - 1;
        while (len && ((unsigned char)src[len] & 0xC0) == 0x80) len--;
    }
    if (len) memmove(dst, src, len);
    dst[len] = '\0';
}

void gh_copy(char *dst, size_t n, const char *src)
{
    gh_ncopy(dst, n, src ? src : "", src ? strlen(src) : 0);
}

static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

bool gh_istarts(const char *s, const char *p)
{
    while (*p) if (lower((unsigned char)*s++) != lower((unsigned char)*p++)) return false;
    return true;
}

const char *gh_imem(const char *h, size_t n, const char *needle)
{
    size_t k = strlen(needle);
    if (!k || !h) return NULL;
    for (size_t i = 0; i + k <= n; i++) {
        size_t j = 0;
        while (j < k && lower((unsigned char)h[i + j]) == lower((unsigned char)needle[j])) j++;
        if (j == k) return h + i;
    }
    return NULL;
}

void gh_buf_add(gh_buf_t *b, const void *d, size_t n)
{
    if (b->oom) return;
    if (b->n + n + 1 > b->cap) {
        size_t c = b->cap ? b->cap : 256;
        while (c < b->n + n + 1) c *= 2;
        char *p = gh_realloc(b->p, c);
        if (!p) {
            b->oom = true;
            return;
        }
        b->p = p;
        b->cap = c;
    }
    if (n) memcpy(b->p + b->n, d, n);
    b->n += n;
    b->p[b->n] = '\0';
}

void gh_buf_str(gh_buf_t *b, const char *s)
{
    gh_buf_add(b, s, strlen(s));
}

void gh_buf_printf(gh_buf_t *b, const char *fmt, ...)
{
    char tmp[600];
    va_list ap;
    va_start(ap, fmt);
    int k = vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    if (k < 0) return;
    if ((size_t)k < sizeof tmp) {
        gh_buf_add(b, tmp, (size_t)k);
        return;
    }
    char *big = gh_alloc((size_t)k + 1);
    if (!big) {
        b->oom = true;
        return;
    }
    va_start(ap, fmt);
    vsnprintf(big, (size_t)k + 1, fmt, ap);
    va_end(ap);
    gh_buf_add(b, big, (size_t)k);
    gh_free(big);
}

void gh_buf_json(gh_buf_t *b, const char *s)
{
    gh_buf_add(b, "\"", 1);
    for (const char *p = s ? s : ""; *p; p++) {
        unsigned char c = (unsigned char)*p;
        char e[8];
        if (c == '"' || c == '\\') {
            e[0] = '\\';
            e[1] = (char)c;
            gh_buf_add(b, e, 2);
        } else if (c == '\n') {
            gh_buf_add(b, "\\n", 2);
        } else if (c < 0x20) {
            snprintf(e, sizeof e, "\\u%04x", c);
            gh_buf_add(b, e, 6);
        } else {
            gh_buf_add(b, p, 1);
        }
    }
    gh_buf_add(b, "\"", 1);
}

void gh_buf_url(gh_buf_t *b, const char *s, bool keep_slash)
{
    static const char H[] = "0123456789ABCDEF";
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-' ||
            *p == '_' || *p == '.' || *p == '~' || (keep_slash && *p == '/')) {
            gh_buf_add(b, p, 1);
        } else {
            char e[3] = { '%', H[*p >> 4], H[*p & 15] };
            gh_buf_add(b, e, 3);
        }
    }
}

void gh_buf_free(gh_buf_t *b)
{
    gh_free(b->p);
    memset(b, 0, sizeof *b);
}

char *gh_buf_take(gh_buf_t *b)
{
    if (b->oom) {
        gh_buf_free(b);
        return NULL;
    }
    if (!b->p) gh_buf_add(b, "", 0);
    char *p = b->p;
    memset(b, 0, sizeof *b);
    return p;
}

uint32_t gh_hash(const char *s)
{
    uint32_t h = 2166136261u;
    for (; *s; s++) h = (h ^ (unsigned char)*s) * 16777619u;
    return h;
}

static int two(const char *p)
{
    return p[0] >= '0' && p[0] <= '9' && p[1] >= '0' && p[1] <= '9' ? (p[0] - '0') * 10 + p[1] - '0' : -1;
}

uint32_t gh_time_parse(const char *s)
{
    if (!s || strlen(s) < 19 || s[4] != '-' || s[7] != '-' || s[10] != 'T' || s[13] != ':' || s[16] != ':') return 0;
    int c = two(s), y2 = two(s + 2), mo = two(s + 5), d = two(s + 8), h = two(s + 11), mi = two(s + 14),
        se = two(s + 17);
    if (c < 0 || y2 < 0 || mo < 1 || mo > 12 || d < 1 || d > 31 || h < 0 || h > 23 || mi < 0 || mi > 59 || se < 0) {
        return 0;
    }
    int y = c * 100 + y2;
    if (y < 1970 || y > 2105) return 0;
    /* the days since 1970 of a civil date, counting years from March */
    int yy = mo <= 2 ? y - 1 : y;
    int era = yy / 400;
    int yoe = yy - era * 400;
    int doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    uint32_t days = (uint32_t)(era * 146097 + doe - 719468);
    return days * 86400u + (uint32_t)(h * 3600 + mi * 60 + se);
}
