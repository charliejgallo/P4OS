/*
 * P4OS - Central MQTT: the settings. They live in mqttx.txt in the app's data
 * folder, a file of "key = value" lines that the portal's page edits too
 * (the app notices by its date and size):
 *
 *     src = board                  explorer: board | system | custom
 *     ex_host = 10.0.0.5           its own broker (custom)
 *     ex_port = 8883
 *     ex_tls = 1
 *     ex_ver = 5                   4 is 3.1.1
 *     ex_user = me
 *     ex_client =                  "" = central-<id>
 *     ex_ka = 30
 *     ex_ca = /sdcard/ca.pem       trust this PEM instead of the bundle
 *     ex_sub = #                   the filters, comma-separated
 *     broker = 1                   the board's broker on
 *     broker_port = 1883
 *     broker_max = 8               clients at once
 *     broker_user =                "" = anybody may connect
 *     bridge = 1
 *     bridge_to = system           system (the board's MQTT settings) | custom
 *     br_host = ... br_port, br_tls, br_ver, br_user, br_client, br_ka, br_ca
 *     rule = zigbee2mqtt/# both 0 "" ""      as in mosquitto's bridge "topic"
 *     pub = 1 0 home/light/set<TAB>{"state":"ON"}     saved publications
 *     id = 1a2b
 *
 * The passwords are never in the file: they are preferences whose names say
 * so (mqx_ex_pass, mqx_br_pass, mqx_bk_pass), which the backup without a
 * passphrase leaves out.
 */
#include "mqx.h"

#include <sys/stat.h>

#define K_EX_PASS "mqx_ex_pass"
#define K_BR_PASS "mqx_br_pass"
#define K_BK_PASS "mqx_bk_pass"

void mqx_cfg_path(char *out, size_t n)
{
    snprintf(out, n, "%s/mqttx.txt", aos_hal_path_data());
}

uint32_t mqx_cfg_stamp(void)
{
    char path[160];
    mqx_cfg_path(path, sizeof path);
    struct stat st;
    if (stat(path, &st) != 0) return 0;
    return (uint32_t)st.st_size * 2654435761u ^ (uint32_t)st.st_mtime;
}

static void server_defaults(mqx_server_t *s)
{
    memset(s, 0, sizeof *s);
    s->port = 1883;
    s->ver = 4;
    s->keepalive = 30;
}

void mqx_cfg_defaults(mqx_cfg_t *c)
{
    memset(c, 0, sizeof *c);
    c->src = MQX_SRC_BOARD;
    server_defaults(&c->ex);
    server_defaults(&c->br);
    mqx_copy(c->ex_sub, sizeof c->ex_sub, "#");
    c->bk_port = 1883;
    c->bk_max = 8;
    c->br_system = true;
    /* everything both ways, as a bridge to Home Assistant's broker usually is */
    mqx_rule_parse("# both 0", &c->rules[0]);
    c->nrules = 1;
}

static char *trim(char *s)
{
    while (*s == ' ' || *s == '\t') s++;
    char *e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = 0;
    return s;
}

/* one token: a word, or "a quoted one" ("" is empty) */
static char *token(char **pp, char *out, size_t n)
{
    char *p = *pp;
    while (*p == ' ' || *p == '\t') p++;
    if (!*p) return NULL;
    size_t o = 0;
    if (*p == '"') {
        p++;
        while (*p && *p != '"') {
            if (o + 1 < n) out[o++] = *p;
            p++;
        }
        if (*p == '"') p++;
    } else {
        while (*p && *p != ' ' && *p != '\t') {
            if (o + 1 < n) out[o++] = *p;
            p++;
        }
    }
    out[o] = 0;
    *pp = p;
    return out;
}

int mqx_rule_parse(const char *line, mqx_rule_t *r)
{
    char buf[MQX_TOPIC + 2 * MQX_PREFIX + 32], tok[MQX_TOPIC];
    mqx_copy(buf, sizeof buf, line);
    char *p = buf;
    memset(r, 0, sizeof *r);
    r->dir = MQX_DIR_BOTH;
    if (!token(&p, tok, sizeof tok)) return 0;
    mqx_copy(r->pat, sizeof r->pat, tok);
    if (token(&p, tok, sizeof tok)) {
        if (!strcmp(tok, "out")) r->dir = MQX_DIR_OUT;
        else if (!strcmp(tok, "in")) r->dir = MQX_DIR_IN;
        else if (!strcmp(tok, "both")) r->dir = MQX_DIR_BOTH;
        else return 0;
        if (token(&p, tok, sizeof tok)) {
            r->qos = tok[0] == '1' ? 1 : 0;
            if (token(&p, tok, sizeof tok)) {
                mqx_copy(r->lpre, sizeof r->lpre, tok);
                if (token(&p, tok, sizeof tok)) mqx_copy(r->rpre, sizeof r->rpre, tok);
            }
        }
    }
    if (r->pat[0] && !mqx_filter_ok(r->pat)) return 0;
    if (!r->pat[0] && !r->lpre[0] && !r->rpre[0]) return 0;
    return 1;
}

void mqx_rule_text(const mqx_rule_t *r, char *out, size_t n)
{
    static const char *const dir[] = { "out", "in", "both" };
    snprintf(out, n, "%s %s %d \"%s\" \"%s\"", r->pat[0] ? r->pat : "\"\"", dir[r->dir % 3], r->qos, r->lpre,
             r->rpre);
}

/* the saved payloads keep their line breaks as \n */
static void unescape(char *s)
{
    char *o = s;
    for (char *p = s; *p; p++) {
        if (*p == '\\' && p[1]) {
            p++;
            *o++ = *p == 'n' ? '\n' : *p == 't' ? '\t' : *p;
        } else {
            *o++ = *p;
        }
    }
    *o = 0;
}

static void escape_to(FILE *f, const char *s)
{
    char b[2 * MQX_SAVED_PAY + 4];
    size_t o = 0;
    for (; *s && o + 3 < sizeof b; s++) {
        if (*s == '\n') b[o++] = '\\', b[o++] = 'n';
        else if (*s == '\t') b[o++] = '\\', b[o++] = 't';
        else if (*s == '\\') b[o++] = '\\', b[o++] = '\\';
        else if (*s != '\r') b[o++] = *s;
    }
    b[o] = 0;
    fputs(b, f);
}

static bool server_key(mqx_server_t *s, const char *k, const char *v)
{
    if (!strcmp(k, "host")) mqx_copy(s->host, sizeof s->host, v);
    else if (!strcmp(k, "port")) s->port = atoi(v) > 0 && atoi(v) < 65536 ? atoi(v) : s->port;
    else if (!strcmp(k, "tls")) s->tls = atoi(v) != 0;
    else if (!strcmp(k, "ver")) s->ver = atoi(v) == 5 ? 5 : 4;
    else if (!strcmp(k, "user")) mqx_copy(s->user, sizeof s->user, v);
    else if (!strcmp(k, "client")) mqx_copy(s->cid, sizeof s->cid, v);
    else if (!strcmp(k, "ka")) s->keepalive = atoi(v) >= 0 && atoi(v) <= 3600 ? atoi(v) : 30;
    else if (!strcmp(k, "ca")) mqx_copy(s->ca, sizeof s->ca, v);
    else return false;
    return true;
}

void mqx_cfg_load(mqx_cfg_t *c)
{
    mqx_cfg_defaults(c);
    char path[160];
    mqx_cfg_path(path, sizeof path);
    FILE *f = fopen(path, "r");
    bool rules_seen = false;
    if (f) {
        char *line = mqx_alloc(2 * MQX_SAVED_PAY + MQX_TOPIC + 64);
        while (line && fgets(line, 2 * MQX_SAVED_PAY + MQX_TOPIC + 64, f)) {
            char *s = trim(line);
            if (!*s || *s == '#') continue;
            char *eq = strchr(s, '=');
            if (!eq) continue;
            *eq = 0;
            char *k = trim(s), *v = trim(eq + 1);
            if (!strcmp(k, "src")) {
                c->src = !strcmp(v, "system") ? MQX_SRC_SYSTEM : !strcmp(v, "custom") ? MQX_SRC_CUSTOM : MQX_SRC_BOARD;
            } else if (!strncmp(k, "ex_", 3) && strcmp(k, "ex_sub")) {
                server_key(&c->ex, k + 3, v);
            } else if (!strcmp(k, "ex_sub")) {
                mqx_copy(c->ex_sub, sizeof c->ex_sub, v);
            } else if (!strcmp(k, "broker")) {
                c->bk_on = atoi(v) != 0;
            } else if (!strcmp(k, "broker_port")) {
                if (atoi(v) > 0 && atoi(v) < 65536) c->bk_port = atoi(v);
            } else if (!strcmp(k, "broker_max")) {
                int m = atoi(v);
                c->bk_max = m < 1 ? 1 : m > 32 ? 32 : m;
            } else if (!strcmp(k, "broker_user")) {
                mqx_copy(c->bk_user, sizeof c->bk_user, v);
            } else if (!strcmp(k, "bridge")) {
                c->br_on = atoi(v) != 0;
            } else if (!strcmp(k, "bridge_to")) {
                c->br_system = strcmp(v, "custom") != 0;
            } else if (!strncmp(k, "br_", 3)) {
                server_key(&c->br, k + 3, v);
            } else if (!strcmp(k, "rule")) {
                if (!rules_seen) {
                    c->nrules = 0;
                    rules_seen = true;
                }
                if (c->nrules < MQX_RULES && mqx_rule_parse(v, &c->rules[c->nrules])) c->nrules++;
            } else if (!strcmp(k, "norules")) {
                c->nrules = 0;
                rules_seen = true;
            } else if (!strcmp(k, "pub") && c->nsaved < MQX_SAVED) {
                /* "qos retain topic<TAB>payload" */
                mqx_saved_t *p = &c->saved[c->nsaved];
                char *tab = strchr(v, '\t');
                if (!tab || strlen(v) < 5) continue;
                *tab = 0;
                p->qos = (uint8_t)(v[0] == '2' ? 2 : v[0] == '1' ? 1 : 0);
                p->retain = v[2] == '1';
                mqx_copy(p->topic, sizeof p->topic, trim(v + 4));
                unescape(tab + 1);
                mqx_copy(p->pay, sizeof p->pay, tab + 1);
                if (p->topic[0]) c->nsaved++;
            } else if (!strcmp(k, "id")) {
                mqx_copy(c->idtag, sizeof c->idtag, v);
            }
        }
        mqx_free(line);
        fclose(f);
    }
    if (!c->idtag[0]) {
        uint8_t r[2];
        aos_hal_random(r, 2);
        snprintf(c->idtag, sizeof c->idtag, "%02x%02x", r[0], r[1]);
    }
    aos_hal_pref_get_str(K_EX_PASS, c->ex.pass, sizeof c->ex.pass);
    aos_hal_pref_get_str(K_BR_PASS, c->br.pass, sizeof c->br.pass);
    aos_hal_pref_get_str(K_BK_PASS, c->bk_pass, sizeof c->bk_pass);
}

static void server_save(FILE *f, const char *pre, const mqx_server_t *s)
{
    fprintf(f, "%shost = %s\n%sport = %d\n%stls = %d\n%sver = %d\n%suser = %s\n%sclient = %s\n%ska = %d\n%sca = %s\n",
            pre, s->host, pre, s->port, pre, s->tls ? 1 : 0, pre, s->ver, pre, s->user, pre, s->cid, pre,
            s->keepalive, pre, s->ca);
}

bool mqx_cfg_save(const mqx_cfg_t *c)
{
    char path[160], tmp[168];
    mqx_cfg_path(path, sizeof path);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f) {
        aos_hal_log(MQX_TAG, "cannot write %s", tmp);
        return false;
    }
    static const char *const src[] = { "board", "system", "custom" };
    fputs("# Central MQTT (P4OS). The portal's page edits this file too.\n"
          "# The passwords are not here: they stay in the board's preferences.\n", f);
    fprintf(f, "src = %s\n", src[c->src % 3]);
    server_save(f, "ex_", &c->ex);
    fprintf(f, "ex_sub = %s\n", c->ex_sub);
    fprintf(f, "broker = %d\nbroker_port = %d\nbroker_max = %d\nbroker_user = %s\n", c->bk_on ? 1 : 0, c->bk_port,
            c->bk_max, c->bk_user);
    fprintf(f, "bridge = %d\nbridge_to = %s\n", c->br_on ? 1 : 0, c->br_system ? "system" : "custom");
    server_save(f, "br_", &c->br);
    if (!c->nrules) fputs("norules = 1\n", f);
    for (int i = 0; i < c->nrules; i++) {
        char r[MQX_TOPIC + 2 * MQX_PREFIX + 32];
        mqx_rule_text(&c->rules[i], r, sizeof r);
        fprintf(f, "rule = %s\n", r);
    }
    for (int i = 0; i < c->nsaved; i++) {
        fprintf(f, "pub = %d %d %s\t", c->saved[i].qos, c->saved[i].retain ? 1 : 0, c->saved[i].topic);
        escape_to(f, c->saved[i].pay);
        fputs("\n", f);
    }
    fprintf(f, "id = %s\n", c->idtag);
    bool ok = fclose(f) == 0;
    if (ok) {
        remove(path);
        ok = rename(tmp, path) == 0;
    }
    return ok;
}

void mqx_secret_set(const char *key, const char *v)
{
    if (v && v[0]) aos_hal_pref_set_str(key, v);
    else aos_hal_pref_erase(key);
}

void mqx_system_server(mqx_server_t *s)
{
    server_defaults(s);
    int32_t v;
    aos_hal_pref_get_str("mqtt_host", s->host, sizeof s->host);
    if (aos_hal_pref_get_i32("mqtt_port", &v) && v > 0 && v < 65536) s->port = (int)v;
    aos_hal_pref_get_str("mqtt_user", s->user, sizeof s->user);
    aos_hal_pref_get_str("mqtt_pass", s->pass, sizeof s->pass);
}

bool mqx_ex_server(const mqx_cfg_t *c, mqx_server_t *s)
{
    if (c->src == MQX_SRC_SYSTEM) mqx_system_server(s);
    else *s = c->ex;
    if (!s->cid[0]) snprintf(s->cid, sizeof s->cid, "central-%s", c->idtag);
    return s->host[0] != 0;
}

bool mqx_br_server(const mqx_cfg_t *c, mqx_server_t *s)
{
    if (c->br_system) mqx_system_server(s);
    else *s = c->br;
    if (!s->cid[0]) snprintf(s->cid, sizeof s->cid, "central-bridge-%s", c->idtag);
    return s->host[0] != 0;
}
