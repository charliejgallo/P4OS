/*
 * P4OS - Agenda: memory, text and dates (agd.h).
 */
#include "agd.h"

#include <stdio.h>
#include <stdlib.h>

#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN) && !defined(AGD_HOST)
#include "esp_heap_caps.h"
#define ON_BOARD 1
#endif

void *agd_alloc(size_t n)
{
    if (!n) n = 1;
#ifdef ON_BOARD
    void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    void *p = malloc(n);
#endif
    if (p) memset(p, 0, n);
    return p;
}

void *agd_realloc(void *p, size_t n)
{
    if (!n) n = 1;
#ifdef ON_BOARD
    return heap_caps_realloc(p, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return realloc(p, n);
#endif
}

void agd_free(void *p)
{
#ifdef ON_BOARD
    heap_caps_free(p);
#else
    free(p);
#endif
}

char *agd_strdup(const char *s)
{
    size_t n = s ? strlen(s) : 0;
    char *p = agd_alloc(n + 1);
    if (p && n) memcpy(p, s, n);
    return p;
}

/* ---- buffers ------------------------------------------------------------------------------------ */

static bool room(agd_buf_t *b, size_t more)
{
    if (b->oom) return false;
    if (b->n + more + 1 <= b->cap) return true;
    size_t cap = b->cap ? b->cap : 256;
    while (cap < b->n + more + 1) cap = cap < 65536 ? cap * 2 : cap + cap / 2;
    char *p = agd_realloc(b->p, cap);
    if (!p) {
        b->oom = true;
        return false;
    }
    b->p = p;
    b->cap = cap;
    return true;
}

void agd_buf_add(agd_buf_t *b, const void *s, size_t n)
{
    if (!room(b, n)) return;
    if (n) memcpy(b->p + b->n, s, n);
    b->n += n;
    b->p[b->n] = 0;
}

void agd_buf_str(agd_buf_t *b, const char *s) { agd_buf_add(b, s ? s : "", s ? strlen(s) : 0); }
void agd_buf_ch(agd_buf_t *b, char c) { agd_buf_add(b, &c, 1); }

void agd_buf_printf(agd_buf_t *b, const char *fmt, ...)
{
    char t[256];
    va_list ap;
    va_start(ap, fmt);
    int k = vsnprintf(t, sizeof t, fmt, ap);
    va_end(ap);
    if (k < 0) return;
    if ((size_t)k < sizeof t) {
        agd_buf_add(b, t, (size_t)k);
        return;
    }
    if (!room(b, (size_t)k)) return;
    va_start(ap, fmt);
    vsnprintf(b->p + b->n, (size_t)k + 1, fmt, ap);
    va_end(ap);
    b->n += (size_t)k;
}

void agd_buf_json(agd_buf_t *b, const char *s)
{
    agd_buf_ch(b, '"');
    for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; p++) {
        if (*p == '"' || *p == '\\') {
            agd_buf_ch(b, '\\');
            agd_buf_ch(b, (char)*p);
        } else if (*p == '\n')
            agd_buf_str(b, "\\n");
        else if (*p < 0x20)
            agd_buf_printf(b, "\\u%04x", *p);
        else
            agd_buf_ch(b, (char)*p);
    }
    agd_buf_ch(b, '"');
}

void agd_buf_free(agd_buf_t *b)
{
    agd_free(b->p);
    memset(b, 0, sizeof *b);
}

/* ---- text --------------------------------------------------------------------------------------- */

void agd_copy(char *dst, size_t n, const char *src)
{
    if (!n) return;
    size_t l = src ? strlen(src) : 0;
    if (l >= n) {
        l = n - 1;
        while (l && ((unsigned char)src[l] & 0xC0) == 0x80) l--;
    }
    if (l) memmove(dst, src, l);
    dst[l] = 0;
}

static char low(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

bool agd_ieq(const char *a, const char *b)
{
    while (*a && *b && low(*a) == low(*b)) a++, b++;
    return !*a && !*b;
}

bool agd_istarts(const char *s, const char *head)
{
    while (*head && low(*s) == low(*head)) s++, head++;
    return !*head;
}

/* The next letter, folded: "Á" and "a" are the same to somebody searching. */
static uint32_t fold(const char **p)
{
    unsigned char c = (unsigned char)**p;
    (*p)++;
    if (c == 0xC3 && ((unsigned char)**p & 0xC0) == 0x80) {
        unsigned char d = (unsigned char)**p;
        (*p)++;
        if (d < 0xA0) d += 0x20;
        if (d >= 0xA0 && d <= 0xA5) return 'a';
        if (d == 0xA7) return 'c';
        if (d >= 0xA8 && d <= 0xAB) return 'e';
        if (d >= 0xAC && d <= 0xAF) return 'i';
        if (d == 0xB1) return 'n';
        if (d >= 0xB2 && d <= 0xB6) return 'o';
        if (d >= 0xB9 && d <= 0xBC) return 'u';
        return 0xC300u + d;
    }
    return (unsigned char)low((char)c);
}

bool agd_ihas(const char *s, const char *what)
{
    if (!*what) return true;
    for (; *s; s++) {
        if (((unsigned char)*s & 0xC0) == 0x80) continue;
        const char *a = s, *b = what;
        while (*b && *a) {
            const char *a0 = a;
            if (fold(&a) != fold(&b)) { a = a0; break; }
            if (!*b) return true;
        }
    }
    return false;
}

static bool blank(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

char *agd_trim(char *s)
{
    while (blank(*s)) s++;
    size_t n = strlen(s);
    while (n && blank(s[n - 1])) s[--n] = 0;
    return s;
}

bool agd_utf8_ok(const char *s)
{
    for (const unsigned char *p = (const unsigned char *)s; *p;) {
        int k = *p < 0x80 ? 0 : *p >= 0xC2 && *p < 0xE0 ? 1 : (*p & 0xF0) == 0xE0 ? 2 : *p >= 0xF0 && *p < 0xF5 ? 3 : -1;
        if (k < 0) return false;
        p++;
        while (k--)
            if ((*p++ & 0xC0) != 0x80) return false;
    }
    return true;
}

char *agd_to_utf8(const char *s)
{
    if (agd_utf8_ok(s)) return agd_strdup(s);
    char *o = agd_alloc(strlen(s) * 2 + 1), *w = o;
    if (!o) return NULL;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (*p < 0x80) *w++ = (char)*p;
        else {
            *w++ = (char)(0xC0 | *p >> 6);
            *w++ = (char)(0x80 | (*p & 0x3F));
        }
    }
    return o;
}

uint32_t agd_hash_more(uint32_t h, const void *p, size_t n)
{
    const uint8_t *b = p;
    while (n--) h = (h ^ *b++) * 16777619u;
    return h;
}

uint32_t agd_hash(const char *s) { return agd_hash_more(2166136261u, s, strlen(s)); }

int agd_cmp_i64(const void *a, const void *b)
{
    int64_t x = *(const int64_t *)a, y = *(const int64_t *)b;
    return x < y ? -1 : x > y;
}

/* ---- dates -------------------------------------------------------------------------------------- */

bool agd_leap(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }

int agd_dim(int y, int m)
{
    static const uint8_t len[13] = { 0, 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (m < 1 || m > 12) return 30;
    return m == 2 && agd_leap(y) ? 29 : len[m];
}

/* Howard Hinnant's days_from_civil and back */
int32_t agd_days(int y, int m, int d)
{
    y -= m <= 2;
    int era = (y >= 0 ? y : y - 399) / 400;
    int yoe = y - era * 400;
    int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

void agd_civil(int32_t z, int *y, int *m, int *d)
{
    z += 719468;
    int era = (z >= 0 ? z : z - 146096) / 146097;
    int doe = z - era * 146097;
    int yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int mp = (5 * doy + 2) / 153;
    if (d) *d = doy - (153 * mp + 2) / 5 + 1;
    int mm = mp < 10 ? mp + 3 : mp - 9;
    if (m) *m = mm;
    if (y) *y = yoe + era * 400 + (mm <= 2);
}

int agd_wday(int32_t days)
{
    int w = (days + 3) % 7;
    return w < 0 ? w + 7 : w;
}

int agd_iso_week(int32_t day)
{
    int32_t thu = day - agd_wday(day) + 3;
    int y;
    agd_civil(thu, &y, NULL, NULL);
    return (thu - agd_days(y, 1, 1)) / 7 + 1;
}

int32_t agd_day_of(int64_t wall)
{
    int64_t q = wall / AGD_DAY;
    if (q * AGD_DAY > wall) q--;
    return (int32_t)q;
}

int32_t agd_sec_of(int64_t wall) { return (int32_t)(wall - (int64_t)agd_day_of(wall) * AGD_DAY); }

/* atoll(): the firmware does not give it to the apps */
long long agd_ll(const char *s)
{
    long long v = 0;
    return sscanf(s, "%lld", &v) == 1 ? v : 0;
}
