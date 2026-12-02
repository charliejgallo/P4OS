/*
 * P4OS - Central MQTT: the small things everybody uses. Memory in PSRAM,
 * MQTT's topic filters and wire format, a queue of messages between
 * threads, and what a payload looks like on the screen (a number, JSON put
 * in lines, one line of text).
 */
#include "mqx.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>

#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
#include "esp_heap_caps.h"
#endif

void *mqx_alloc(size_t n)
{
    void *p = NULL;
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
    p = heap_caps_malloc(n ? n : 1, MALLOC_CAP_SPIRAM);
#endif
    if (!p) p = malloc(n ? n : 1);
    if (p) memset(p, 0, n);
    return p;
}

void mqx_free(void *p)
{
    free(p);        /* heap_caps memory is freed by free() too */
}

char *mqx_strdup(const char *s)
{
    size_t n = strlen(s);
    char *d = mqx_alloc(n + 1);
    if (d) memcpy(d, s, n + 1);
    return d;
}

void mqx_copy(char *dst, size_t n, const char *src)
{
    if (!n) return;
    size_t k = src ? strlen(src) : 0;
    if (k >= n) k = n - 1;
    if (k) memcpy(dst, src, k);
    dst[k] = 0;
}

/* a + b + c into dst, cut at n (snprintf("%s%s") trips the board's -Wformat-truncation) */
void mqx_cat(char *dst, size_t n, const char *a, const char *b, const char *c)
{
    size_t o = 0;
    const char *parts[3] = { a, b, c };
    for (int i = 0; i < 3; i++)
        for (const char *p = parts[i]; p && *p && o + 1 < n; p++) dst[o++] = *p;
    if (n) dst[o] = 0;
}

uint32_t mqx_now(void)
{
    return (uint32_t)aos_hal_uptime_ms();
}

uint32_t mqx_hash(const void *p, size_t n)
{
    const uint8_t *b = p;
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
    return h;
}

/* ---- topics and filters -------------------------------------------------------------------- */

bool mqx_match(const char *f, const char *t)
{
    /* a leading wildcard does not reach the $ topics ($SYS) */
    if (t[0] == '$' && (f[0] == '#' || f[0] == '+')) return false;
    while (*f) {
        if (f[0] == '#') return true;
        if (f[0] == '+') {
            while (*t && *t != '/') t++;
            f++;
        } else {
            while (*f && *f != '/') {
                if (*f != *t) return false;
                f++;
                t++;
            }
            if (*t && *t != '/') return false;
        }
        if (!*f) return !*t;
        /* f is on a '/' */
        if (*t != '/') {
            /* "a/#" matches "a" too */
            return !*t && f[1] == '#' && !f[2];
        }
        f++;
        t++;
        if (!*f) return !*t;
    }
    return !*t;
}

bool mqx_filter_ok(const char *f)
{
    if (!f || !f[0] || strlen(f) >= MQX_TOPIC) return false;
    for (const char *p = f; *p; p++) {
        if (*p == '#' && (p[1] || (p > f && p[-1] != '/'))) return false;
        if (*p == '+' && ((p > f && p[-1] != '/') || (p[1] && p[1] != '/'))) return false;
    }
    return true;
}

bool mqx_topic_ok(const char *t)
{
    if (!t || !t[0] || strlen(t) >= MQX_TOPIC) return false;
    return !strchr(t, '#') && !strchr(t, '+');
}

int mqx_split_filters(const char *csv, char out[][MQX_TOPIC], int max)
{
    int n = 0;
    const char *p = csv;
    while (p && *p && n < max) {
        while (*p == ' ' || *p == ',') p++;
        const char *e = p;
        while (*e && *e != ',') e++;
        const char *t = e;
        while (t > p && t[-1] == ' ') t--;
        size_t k = (size_t)(t - p);
        if (k && k < MQX_TOPIC) {
            memcpy(out[n], p, k);
            out[n][k] = 0;
            if (mqx_filter_ok(out[n])) n++;
        }
        p = e;
    }
    return n;
}

/* ---- payloads ----------------------------------------------------------------------------- */

bool mqx_is_number(const char *p, size_t n, float *out)
{
    char b[40];
    while (n && isspace((unsigned char)*p)) p++, n--;
    while (n && isspace((unsigned char)p[n - 1])) n--;
    if (!n || n >= sizeof b) return false;
    memcpy(b, p, n);
    b[n] = 0;
    if (!strcmp(b, "true") || !strcmp(b, "false")) return false;
    char *end = NULL;
    float v = strtof(b, &end);
    if (!end || *end || end == b) return false;
    /* "inf", "nan" and hex are not what a sensor sends */
    for (size_t i = 0; i < n; i++)
        if (!(isdigit((unsigned char)b[i]) || strchr("+-.eE", b[i]))) return false;
    if (out) *out = v;
    return true;
}

bool mqx_is_text(const uint8_t *p, size_t n)
{
    size_t i = 0;
    while (i < n) {
        uint8_t c = p[i];
        if (c < 0x80) {
            if (c < 0x20 && c != '\n' && c != '\r' && c != '\t') return false;
            i++;
            continue;
        }
        int k = (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : -1;
        if (k < 0) return false;
        for (int j = 1; j <= k; j++)
            if (i + (size_t)j >= n || (p[i + j] & 0xC0) != 0x80) return false;
        i += (size_t)k + 1;
    }
    return true;
}

static void put_c(char *out, size_t n, size_t *o, char c)
{
    if (*o + 1 < n) out[(*o)++] = c;
}

static void put_ind(char *out, size_t n, size_t *o, int depth)
{
    put_c(out, n, o, '\n');
    for (int i = 0; i < depth * 2; i++) put_c(out, n, o, ' ');
}

void mqx_pretty(const char *in, size_t len, char *out, size_t n)
{
    size_t o = 0, i = 0;
    while (i < len && isspace((unsigned char)in[i])) i++;
    if (!n) return;
    if (i >= len || (in[i] != '{' && in[i] != '[')) {
        size_t k = len < n - 1 ? len : n - 1;
        memcpy(out, in, k);
        out[k] = 0;
        return;
    }
    int depth = 0;
    bool str = false, esc = false;
    for (; i < len && o + 1 < n; i++) {
        char c = in[i];
        if (str) {
            put_c(out, n, &o, c);
            if (esc) esc = false;
            else if (c == '\\') esc = true;
            else if (c == '"') str = false;
            continue;
        }
        if (isspace((unsigned char)c)) continue;
        switch (c) {
        case '"':
            str = true;
            put_c(out, n, &o, c);
            break;
        case '{':
        case '[': {
            put_c(out, n, &o, c);
            /* an empty one stays on its line */
            size_t j = i + 1;
            while (j < len && isspace((unsigned char)in[j])) j++;
            if (j < len && (in[j] == '}' || in[j] == ']')) {
                put_c(out, n, &o, in[j]);
                i = j;
                break;
            }
            depth++;
            put_ind(out, n, &o, depth);
            break;
        }
        case '}':
        case ']':
            if (depth > 0) depth--;
            put_ind(out, n, &o, depth);
            put_c(out, n, &o, c);
            break;
        case ',':
            put_c(out, n, &o, c);
            put_ind(out, n, &o, depth);
            break;
        case ':':
            put_c(out, n, &o, ':');
            put_c(out, n, &o, ' ');
            break;
        default:
            put_c(out, n, &o, c);
        }
    }
    out[o] = 0;
}

/* A small walker of JSON objects that records the numbers (and booleans, as
 * 0 and 1) down to the second level, with their paths. No tree, no heap. */
typedef struct {
    const char *p, *e;
    char (*names)[32];
    float *vals;
    int n, max;
} jw_t;

static void jw_ws(jw_t *w)
{
    while (w->p < w->e && isspace((unsigned char)*w->p)) w->p++;
}

static bool jw_str(jw_t *w, char *out, size_t on)
{
    size_t o = 0;
    if (w->p >= w->e || *w->p != '"') return false;
    w->p++;
    while (w->p < w->e && *w->p != '"') {
        if (*w->p == '\\' && w->p + 1 < w->e) w->p++;
        if (out && o + 1 < on) out[o++] = *w->p;
        w->p++;
    }
    if (out) out[o] = 0;
    if (w->p >= w->e) return false;
    w->p++;
    return true;
}

static bool jw_value(jw_t *w, const char *path, int depth);

static bool jw_object(jw_t *w, const char *path, int depth)
{
    w->p++;     /* '{' */
    jw_ws(w);
    if (w->p < w->e && *w->p == '}') {
        w->p++;
        return true;
    }
    while (w->p < w->e) {
        char key[32], full[32];
        jw_ws(w);
        if (!jw_str(w, key, sizeof key)) return false;
        jw_ws(w);
        if (w->p >= w->e || *w->p != ':') return false;
        w->p++;
        jw_ws(w);
        if (path[0]) snprintf(full, sizeof full, "%.15s.%.15s", path, key);
        else mqx_copy(full, sizeof full, key);
        if (!jw_value(w, full, depth + 1)) return false;
        jw_ws(w);
        if (w->p < w->e && *w->p == ',') {
            w->p++;
            continue;
        }
        if (w->p < w->e && *w->p == '}') {
            w->p++;
            return true;
        }
        return false;
    }
    return false;
}

static bool jw_skip_array(jw_t *w)
{
    int d = 0;
    bool s = false, esc = false;
    for (; w->p < w->e; w->p++) {
        char c = *w->p;
        if (s) {
            if (esc) esc = false;
            else if (c == '\\') esc = true;
            else if (c == '"') s = false;
        } else if (c == '"') s = true;
        else if (c == '[' || c == '{') d++;
        else if (c == ']' || c == '}') {
            if (--d == 0) {
                w->p++;
                return true;
            }
        }
    }
    return false;
}

static void jw_add(jw_t *w, const char *path, float v)
{
    if (w->n >= w->max) return;
    mqx_copy(w->names[w->n], 32, path);
    w->vals[w->n++] = v;
}

static bool jw_value(jw_t *w, const char *path, int depth)
{
    if (w->p >= w->e) return false;
    char c = *w->p;
    if (c == '{') {
        if (depth > 2) return jw_skip_array(w);
        return jw_object(w, path, depth);
    }
    if (c == '[') return jw_skip_array(w);
    if (c == '"') return jw_str(w, NULL, 0);
    if (!strncmp(w->p, "true", 4) || !strncmp(w->p, "false", 5)) {
        bool t = c == 't';
        jw_add(w, path, t ? 1.0f : 0.0f);
        w->p += t ? 4 : 5;
        return true;
    }
    if (!strncmp(w->p, "null", 4)) {
        w->p += 4;
        return true;
    }
    const char *s = w->p;
    while (w->p < w->e && (isdigit((unsigned char)*w->p) || strchr("+-.eE", *w->p))) w->p++;
    if (w->p == s) return false;
    float v;
    if (mqx_is_number(s, (size_t)(w->p - s), &v)) jw_add(w, path, v);
    return true;
}

int mqx_json_numbers(const char *p, size_t n, char names[][32], float *vals, int max)
{
    jw_t w = { .p = p, .e = p + n, .names = names, .vals = vals, .max = max };
    jw_ws(&w);
    if (w.p >= w.e || *w.p != '{') return 0;
    jw_object(&w, "", 1);
    return w.n;
}

void mqx_preview(char *out, size_t n, const uint8_t *p, uint32_t len, int max_chars)
{
    char b[200];
    if (!len) {
        mqx_copy(out, n, "");
        return;
    }
    if (!mqx_is_text(p, len)) {
        /* the first bytes in hex */
        size_t o = 0;
        for (uint32_t i = 0; i < len && i < 24 && o + 4 < sizeof b; i++)
            o += (size_t)snprintf(b + o, sizeof b - o, "%02x ", p[i]);
        b[o ? o - 1 : 0] = 0;
        mqx_copy(out, n, b);
        return;
    }
    size_t o = 0;
    int chars = 0;
    bool sp = false;
    for (uint32_t i = 0; i < len && o + 5 < sizeof b && chars < max_chars; i++) {
        uint8_t c = p[i];
        if (c == '\n' || c == '\r' || c == '\t' || c == ' ') {
            if (!sp && o) b[o++] = ' ';
            sp = true;
            continue;
        }
        sp = false;
        b[o++] = (char)c;
        if ((c & 0xC0) != 0x80) chars++;
    }
    /* never end in the middle of a character */
    while (o && (b[o - 1] & 0xC0) == 0x80) o--;
    if (o && (uint8_t)b[o - 1] >= 0xC0) o--;
    b[o] = 0;
    aos_text_safe(out, n, b);
}

void mqx_fmt_dur(char *out, size_t n, uint32_t s)
{
    int d = (int)(s / 86400), h = (int)(s % 86400 / 3600), m = (int)(s % 3600 / 60);
    if (d) snprintf(out, n, _("%d d %d h"), d, h);
    else if (h) snprintf(out, n, _("%d h %d min"), h, m);
    else if (m) snprintf(out, n, _("%d min"), m);
    else snprintf(out, n, _("%d s"), (int)s);
}

void mqx_fmt_ago(char *out, size_t n, uint32_t ms)
{
    char d[40];
    if (ms < 1000) {
        mqx_copy(out, n, _("recién"));
        return;
    }
    mqx_fmt_dur(d, sizeof d, ms / 1000);
    snprintf(out, n, _("hace %s"), d);
}

void mqx_fmt_bytes(char *out, size_t n, uint32_t b)
{
    if (b < 1024) snprintf(out, n, "%u B", (unsigned)b);
    else if (b < 1024 * 1024) snprintf(out, n, "%u.%u KB", (unsigned)(b / 1024), (unsigned)(b % 1024 * 10 / 1024));
    else snprintf(out, n, "%u.%u MB", (unsigned)(b >> 20), (unsigned)((b & 0xFFFFF) * 10 >> 20));
}

void mqx_fmt_rate(char *out, size_t n, float v)
{
    int t = (int)(v * 10.0f + 0.5f);
    snprintf(out, n, "%d.%d", t / 10, t % 10);
}

void mqx_fmt_num(char *out, size_t n, float v)
{
    float a = v < 0 ? -v : v;
    if (a >= 10000.0f || a == (float)(int32_t)a) {
        snprintf(out, n, "%ld", (long)(int32_t)roundf(v));
        return;
    }
    snprintf(out, n, a >= 100.0f ? "%.1f" : "%.2f", (double)v);
    /* 21.60 is 21.6 */
    size_t k = strlen(out);
    while (k && out[k - 1] == '0') out[--k] = 0;
    if (k && out[k - 1] == '.') out[--k] = 0;
}

/* ---- JSON out ------------------------------------------------------------------------------ */

void mqx_js_str(char *out, size_t n, size_t *o, const char *s, size_t len)
{
    put_c(out, n, o, '"');
    for (size_t i = 0; i < len && *o + 8 < n; i++) {
        uint8_t c = (uint8_t)s[i];
        if (c == '"' || c == '\\') {
            put_c(out, n, o, '\\');
            put_c(out, n, o, (char)c);
        } else if (c == '\n') {
            put_c(out, n, o, '\\');
            put_c(out, n, o, 'n');
        } else if (c < 0x20) {
            *o += (size_t)snprintf(out + *o, n - *o, "\\u%04x", c);
        } else {
            put_c(out, n, o, (char)c);
        }
    }
    put_c(out, n, o, '"');
    if (*o < n) out[*o] = 0;
}

void mqx_js_raw(char *out, size_t n, size_t *o, const char *fmt, ...)
{
    if (*o >= n) return;
    va_list ap;
    va_start(ap, fmt);
    int k = vsnprintf(out + *o, n - *o, fmt, ap);
    va_end(ap);
    if (k > 0) *o = *o + (size_t)k < n ? *o + (size_t)k : n - 1;
}

/* ---- the wire ------------------------------------------------------------------------------ */

int mqx_put_len(uint8_t *b, uint32_t n)
{
    int k = 0;
    do {
        uint8_t d = n % 128;
        n /= 128;
        if (n) d |= 0x80;
        b[k++] = d;
    } while (n && k < 4);
    return k;
}

int mqx_get_len(const uint8_t *b, uint32_t avail, uint32_t *n)
{
    uint32_t v = 0, mul = 1;
    for (uint32_t i = 0; i < 4; i++) {
        if (i >= avail) return 0;
        v += (uint32_t)(b[i] & 0x7F) * mul;
        if (!(b[i] & 0x80)) {
            *n = v;
            return (int)i + 1;
        }
        mul *= 128;
    }
    return -1;
}

uint8_t *mqx_put_str(uint8_t *b, const char *s, uint16_t n)
{
    b[0] = (uint8_t)(n >> 8);
    b[1] = (uint8_t)n;
    if (n) memcpy(b + 2, s, n);
    return b + 2 + n;
}

/* ---- the queue ----------------------------------------------------------------------------- */

mqx_msg_t *mqx_msg_new(const char *topic, const void *p, uint32_t n, int qos, bool retain, int from)
{
    size_t tl = strlen(topic);
    mqx_msg_t *m = mqx_alloc(sizeof *m + tl + 1 + n);
    if (!m) return NULL;
    m->topic = (char *)(m + 1);
    memcpy(m->topic, topic, tl + 1);
    m->pay = (uint8_t *)m->topic + tl + 1;
    if (n) memcpy(m->pay, p, n);
    m->plen = n;
    m->qos = (uint8_t)qos;
    m->retain = retain;
    m->from = (uint8_t)from;
    return m;
}

void mqx_queue_init(mqx_queue_t *q, int max)
{
    if (!q->mx) q->mx = aos_hal_mutex_create();
    q->max = max;
}

bool mqx_queue_put(mqx_queue_t *q, mqx_msg_t *m)
{
    if (!m) return false;
    aos_hal_mutex_lock(q->mx);
    if (q->n >= q->max) {
        q->dropped++;
        aos_hal_mutex_unlock(q->mx);
        mqx_free(m);
        return false;
    }
    m->next = NULL;
    if (q->tail) q->tail->next = m;
    else q->head = m;
    q->tail = m;
    q->n++;
    aos_hal_mutex_unlock(q->mx);
    return true;
}

mqx_msg_t *mqx_queue_get(mqx_queue_t *q)
{
    if (!q->head) return NULL;      /* a cheap look first: the broker polls this */
    aos_hal_mutex_lock(q->mx);
    mqx_msg_t *m = q->head;
    if (m) {
        q->head = m->next;
        if (!q->head) q->tail = NULL;
        q->n--;
    }
    aos_hal_mutex_unlock(q->mx);
    return m;
}

void mqx_queue_clear(mqx_queue_t *q)
{
    if (!q->mx) return;
    mqx_msg_t *m;
    while ((m = mqx_queue_get(q))) mqx_free(m);
}
