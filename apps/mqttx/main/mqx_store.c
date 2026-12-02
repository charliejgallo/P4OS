/*
 * P4OS - Central MQTT: the explorer's table of topics.
 *
 * Every topic heard, up to MQX_TOPICS (the one heard from least recently
 * goes when a new one does not fit): its last payload (the first MQX_KEEP
 * bytes, and its real length), how many messages, when, with which QoS and
 * whether it came retained. From its second message on, a history: the last
 * MQX_HIST values as text, and up to MQX_SER numeric series of MQX_SER_N
 * points (the payload itself when it is a number, or the first numeric
 * fields of a JSON object), for the chart.
 *
 * Most topics on a home broker are retained configurations heard once
 * (Home Assistant's discovery), so the history is allocated only for the
 * ones that change. All of it is PSRAM.
 *
 * Writers are the broker's thread or the explorer's link; LVGL's task and
 * the portal's JSON read under the same lock.
 */
#include "mqx.h"

#include <math.h>

#define RATE_WIN 5

static struct {
    void        *mx;
    mqx_topic_t *t;             /* MQX_TOPICS */
    int          n;             /* in use */
    uint32_t     version, msgs;
    uint32_t     rate_t[RATE_WIN], rate_c[RATE_WIN];
    int          rate_i;
    uint32_t     rate_sec;
} S;

void mqx_store_init(void)
{
    if (!S.mx) S.mx = aos_hal_mutex_create();
    if (!S.t) S.t = mqx_alloc(sizeof(mqx_topic_t) * MQX_TOPICS);
}

static void drop(mqx_topic_t *t)
{
    mqx_free(t->topic);
    mqx_free(t->pay);
    mqx_free(t->h);
    memset(t, 0, sizeof *t);
}

void mqx_store_clear(void)
{
    if (!S.t) return;
    aos_hal_mutex_lock(S.mx);
    for (int i = 0; i < MQX_TOPICS; i++) drop(&S.t[i]);
    S.n = 0;
    S.msgs = 0;
    memset(S.rate_c, 0, sizeof S.rate_c);
    S.version++;
    aos_hal_mutex_unlock(S.mx);
}

void mqx_store_free(void)
{
    mqx_store_clear();
    mqx_free(S.t);
    S.t = NULL;
}

void mqx_store_lock(void)   { aos_hal_mutex_lock(S.mx); }
void mqx_store_unlock(void) { aos_hal_mutex_unlock(S.mx); }
uint32_t mqx_store_version(void) { return S.version; }
int mqx_store_count(void) { return S.n; }
uint32_t mqx_store_msgs(void) { return S.msgs; }

mqx_topic_t *mqx_store_at(int i)
{
    if (!S.t || i < 0 || i >= MQX_TOPICS || !S.t[i].topic) return NULL;
    return &S.t[i];
}

int mqx_store_find(const char *topic)
{
    if (!S.t) return -1;
    for (int i = 0; i < MQX_TOPICS; i++)
        if (S.t[i].topic && !strcmp(S.t[i].topic, topic)) return i;
    return -1;
}

float mqx_store_rate(void)
{
    uint32_t now = mqx_now() / 1000, sum = 0, secs = 0;
    for (int i = 0; i < RATE_WIN; i++) {
        if (S.rate_t[i] && now - S.rate_t[i] <= RATE_WIN && S.rate_t[i] != now) {
            sum += S.rate_c[i];
            secs++;
        }
    }
    return secs ? (float)sum / (float)secs : 0.0f;
}

static void count_rate(void)
{
    uint32_t sec = mqx_now() / 1000;
    if (sec != S.rate_sec) {
        S.rate_sec = sec;
        S.rate_i = (S.rate_i + 1) % RATE_WIN;
        S.rate_t[S.rate_i] = sec;
        S.rate_c[S.rate_i] = 0;
    }
    S.rate_c[S.rate_i]++;
}

static int kind_of(const uint8_t *p, uint32_t n)
{
    if (!n) return MQX_K_EMPTY;
    if (!mqx_is_text(p, n > MQX_KEEP ? MQX_KEEP : n)) return MQX_K_BINARY;
    if (mqx_is_number((const char *)p, n, NULL)) return MQX_K_NUMBER;
    uint32_t i = 0;
    while (i < n && (p[i] == ' ' || p[i] == '\n' || p[i] == '\r' || p[i] == '\t')) i++;
    if (i < n && (p[i] == '{' || p[i] == '[')) return MQX_K_JSON;
    return MQX_K_TEXT;
}

static void hist_add(mqx_topic_t *t, const uint8_t *p, uint32_t n, uint32_t now)
{
    mqx_hist_t *h = t->h;
    /* the text */
    h->head = (uint8_t)((h->head + 1) % MQX_HIST);
    if (h->n < MQX_HIST) h->n++;
    h->ms[h->head] = now;
    h->len[h->head] = n;
    if (t->kind == MQX_K_BINARY) {
        size_t o = 0;
        for (uint32_t i = 0; i < n && i < 16 && o + 4 < MQX_HIST_TXT; i++)
            o += (size_t)snprintf(h->txt[h->head] + o, MQX_HIST_TXT - o, "%02x ", p[i]);
    } else {
        uint32_t k = n < MQX_HIST_TXT - 1 ? n : MQX_HIST_TXT - 1;
        while (k && k < n && (p[k] & 0xC0) == 0x80) k--;    /* whole characters */
        memcpy(h->txt[h->head], p, k);
        h->txt[h->head][k] = 0;
        for (uint32_t i = 0; i < k; i++)
            if (h->txt[h->head][i] == '\n' || h->txt[h->head][i] == '\r' || h->txt[h->head][i] == '\t')
                h->txt[h->head][i] = ' ';
    }
    /* the numbers */
    float vals[8];
    char names[8][32];
    int nv = 0;
    if (t->kind == MQX_K_NUMBER) {
        if (mqx_is_number((const char *)p, n, &vals[0])) {
            names[0][0] = 0;
            nv = 1;
        }
    } else if (t->kind == MQX_K_JSON) {
        nv = mqx_json_numbers((const char *)p, n > MQX_KEEP ? MQX_KEEP : n, names, vals, 8);
    }
    if (!nv) return;
    /* series follow their names; the first ones seen keep their places */
    if (!h->ns) {
        for (int i = 0; i < nv && h->ns < MQX_SER; i++) mqx_copy(h->sname[h->ns++], 32, names[i]);
    }
    h->shead = (uint8_t)((h->shead + 1) % MQX_SER_N);
    if (h->sn < MQX_SER_N) h->sn++;
    h->sms[h->shead] = now;
    for (int s = 0; s < h->ns; s++) {
        float v = NAN;
        for (int i = 0; i < nv; i++)
            if (!strcmp(names[i], h->sname[s])) v = vals[i];
        h->sv[s][h->shead] = v;
    }
}

void mqx_store_ingest(const char *topic, const uint8_t *p, uint32_t n, int qos, bool retain)
{
    if (!S.t || !topic[0]) return;
    if (!mqx_store_wanted(topic)) return;
    uint32_t now = mqx_now();
    aos_hal_mutex_lock(S.mx);
    S.msgs++;
    count_rate();
    int i = mqx_store_find(topic);
    if (i < 0) {
        int free_i = -1, old = -1;
        for (int k = 0; k < MQX_TOPICS; k++) {
            if (!S.t[k].topic) {
                free_i = k;
                break;
            }
            if (old < 0 || (int32_t)(S.t[k].last_ms - S.t[old].last_ms) < 0) old = k;
        }
        if (free_i < 0) {
            drop(&S.t[old]);
            S.n--;
            free_i = old;
        }
        mqx_topic_t *t = &S.t[free_i];
        t->topic = mqx_strdup(topic);
        if (!t->topic) {
            aos_hal_mutex_unlock(S.mx);
            return;
        }
        t->first_ms = now;
        S.n++;
        i = free_i;
    }
    mqx_topic_t *t = &S.t[i];
    /* a second message: the history starts with the first one */
    if (t->count && !t->h) {
        t->h = mqx_alloc(sizeof(mqx_hist_t));
        if (t->h && t->pay) hist_add(t, t->pay, t->plen, t->last_ms);
    }
    uint32_t keep = n > MQX_KEEP ? MQX_KEEP : n;
    if (keep + 1 > t->cap) {
        uint32_t cap = keep + 1 < 64 ? 64 : keep + 1;
        uint8_t *b = mqx_alloc(cap);
        if (b) {
            mqx_free(t->pay);
            t->pay = b;
            t->cap = cap;
        } else {
            keep = t->cap ? t->cap - 1 : 0;
        }
    }
    if (keep) memcpy(t->pay, p, keep);
    if (t->pay) t->pay[keep] = 0;
    t->plen = keep;
    t->real_len = n;
    t->count++;
    t->last_ms = now;
    t->qos = (uint8_t)qos;
    t->retained = retain;
    t->kind = (uint8_t)kind_of(p, n);
    if (t->h) hist_add(t, p, n, now);
    t->seq = ++S.version;
    aos_hal_mutex_unlock(S.mx);
}

/* ---- the subscription filters, also on the board's broker ----------------------------------- */

static char s_filt[MQX_SUBS][MQX_TOPIC];
static int  s_nfilt;

void mqx_store_filters(const char *csv)
{
    aos_hal_mutex_lock(S.mx);
    s_nfilt = mqx_split_filters(csv, s_filt, MQX_SUBS);
    aos_hal_mutex_unlock(S.mx);
}

bool mqx_store_wanted(const char *topic)
{
    if (!s_nfilt) return true;
    for (int i = 0; i < s_nfilt; i++)
        if (mqx_match(s_filt[i], topic)) return true;
    return false;
}

/* ---- one level of the tree ------------------------------------------------------------------ */

static bool ci_has(const char *hay, const char *needle)
{
    size_t n = strlen(needle);
    if (!n) return true;
    for (; *hay; hay++) {
        size_t i = 0;
        while (i < n && hay[i]) {
            char a = hay[i], b = needle[i];
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
            if (a != b) break;
            i++;
        }
        if (i == n) return true;
    }
    return false;
}

bool mqx_view_pass(const mqx_topic_t *t, const mqx_view_t *v)
{
    if (v->retained && !t->retained) return false;
    if (v->kinds && !(v->kinds & (1u << t->kind))) return false;
    if (v->hide_sys && t->topic[0] == '$') return false;
    if (v->find[0] && !ci_has(t->topic, v->find)) return false;
    return true;
}

static int node_cmp(const void *a, const void *b)
{
    const mqx_node_t *x = a, *y = b;
    int c = strcmp(x->name, y->name);
    if (c) return c;
    return (int)y->folder - (int)x->folder;
}

int mqx_store_level(const char *path, const mqx_view_t *v, mqx_node_t *out, int max, int *total)
{
    size_t pl = strlen(path);
    int n = 0, all = 0;
    for (int i = 0; i < MQX_TOPICS; i++) {
        mqx_topic_t *t = &S.t[i];
        if (!t->topic || !mqx_view_pass(t, v)) continue;
        const char *rest;
        if (v->find[0]) {
            rest = NULL;    /* a search is flat: every topic, whole */
        } else {
            if (pl && (strncmp(t->topic, path, pl) || t->topic[pl] != '/')) continue;
            rest = t->topic + (pl ? pl + 1 : 0);
        }
        const char *slash = rest ? strchr(rest, '/') : NULL;
        bool folder = slash != NULL;
        char name[MQX_TOPIC];
        if (!rest) mqx_copy(name, sizeof name, t->topic);
        else if (folder) {
            size_t k = (size_t)(slash - rest);
            if (k >= sizeof name) k = sizeof name - 1;
            memcpy(name, rest, k);
            name[k] = 0;
        } else {
            mqx_copy(name, sizeof name, rest);
        }
        all++;
        int j = -1;
        if (folder)
            for (int k = 0; k < n; k++)
                if (out[k].folder && !strcmp(out[k].name, name)) {
                    j = k;
                    break;
                }
        if (j < 0) {
            if (n >= max) continue;
            j = n++;
            memset(&out[j], 0, sizeof out[j]);
            mqx_copy(out[j].name, sizeof out[j].name, name);
            out[j].folder = folder;
            out[j].idx = folder ? -1 : i;
        }
        mqx_node_t *o = &out[j];
        o->topics++;
        o->msgs += t->count;
        if (!o->last_ms || (int32_t)(t->last_ms - o->last_ms) > 0) o->last_ms = t->last_ms;
        if (t->seq > o->seq) o->seq = t->seq;
        if (!folder) o->kind = t->kind;
    }
    qsort(out, (size_t)n, sizeof *out, node_cmp);
    if (total) *total = all;
    return n;
}
