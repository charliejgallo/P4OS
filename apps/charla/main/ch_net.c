/*
 * P4OS - Charla: the requests.
 *
 * OpenAI's protocol: POST <url>/chat/completions with
 *   {"model","stream":true,"messages":[{"role":"system"|"user"|"assistant","content"}]}
 * and "Authorization: Bearer <key>" (left out with no key: a server on the
 * LAN usually wants none). The stream is "data: {...}" lines whose
 * choices[0].delta.content is the next piece, then "data: [DONE]".
 *
 * Anthropic's: POST <url>/messages with
 *   {"model","max_tokens","stream":true,"system","messages":[...]}
 * and "x-api-key" plus "anthropic-version: 2026-10-21" (no temperature: that
 * version refuses it). The stream's events that matter: content_block_delta
 * with a text_delta (the next piece; thinking deltas are not shown),
 * message_delta (its stop_reason), message_stop and error.
 *
 * An error answer (a wrong key, a model that does not exist, no credit) is
 * one JSON with a "message" somewhere in it in both, and a status >= 400.
 * A server that ignores "stream" answers one JSON: its text is taken from
 * there.
 */
#include "ch.h"

#define CH_BODY_MAX   (4 * 1024 * 1024)   /* the stream, kept whole by the firmware: ~16k tokens of events */
#define CH_WAIT_S     120                 /* a model on a computer may load for a minute */
#define CH_MAX_TOKENS 16000
#define CH_CTX_BYTES  (48 * 1024)          /* the conversation sent: its last messages up to this */
#define CH_CTX_MSGS   60

const char *ch_net_err_text(int status)
{
    switch (status) {
    case AOS_HTTP_ERR_DNS: return _("No encontré el servidor (¿la dirección está bien?).");
    case AOS_HTTP_ERR_CONNECT: return _("No pude conectarme al servidor.");
    case AOS_HTTP_ERR_SEND: return _("No pude mandar el pedido.");
    case AOS_HTTP_ERR_RECV: return _("El servidor no contestó a tiempo.");
    case AOS_HTTP_ERR_PROTO: return _("La respuesta no se entiende.");
    case AOS_HTTP_ERR_MEM: return _("No hay memoria para la respuesta.");
    case AOS_HTTP_ERR_SIN_HORA: return _("La placa todavía no tiene la hora: probá en unos segundos.");
    case AOS_HTTP_ERR_TLS: return _("No pude verificar el certificado del servidor.");
    default: return _("Falló la conexión.");
    }
}

static void out_add(ch_req_t *r, const char *s, int n)
{
    if (n <= 0) return;
    if (r->olen + n + 1 > r->ocap) {
        int cap = r->ocap ? r->ocap : 4096;
        while (cap < r->olen + n + 1) cap *= 2;
        char *b = realloc(r->out, cap);
        if (!b) return;
        r->out = b;
        r->ocap = cap;
    }
    memcpy(r->out + r->olen, s, n);
    r->olen += n;
    r->out[r->olen] = 0;
}

/* The message's text into 'r->err', from an error JSON. */
static void err_from_json(ch_req_t *r, const char *js, const char *end, int status)
{
    const char *m = ch_json_key(js, end, "message");
    char msg[200];
    if (m && ch_json_str(m, end, msg, sizeof msg) > 0) {
        size_t ml = strlen(msg);
        bool stop = ml && (msg[ml - 1] == '.' || msg[ml - 1] == '!' || msg[ml - 1] == '?');
        if (status > 0) snprintf(r->err, sizeof r->err, "%d: %s%s", status, msg, stop ? "" : ".");
        else snprintf(r->err, sizeof r->err, "%s%s", msg, stop ? "" : ".");
    } else if (status > 0) {
        snprintf(r->err, sizeof r->err, _("El servidor contestó %d."), status);
    }
}

/* One "data:" payload of the stream. */
static void sse_data(ch_req_t *r, const char *d, int n)
{
    const char *end = d + n;
    r->saw_data = true;
    if (n >= 6 && !memcmp(d, "[DONE]", 6)) {
        r->done = true;
        return;
    }
    char *piece = malloc(n + 8);
    if (!piece) return;
    if (r->kind == CH_KIND_ANTHROPIC) {
        char type[40] = "";
        const char *t = ch_json_key(d, end, "type");
        ch_json_str(t, end, type, sizeof type);
        if (!strcmp(type, "content_block_delta")) {
            const char *dl = ch_json_key(d, end, "delta");
            char dt[24] = "";
            if (dl) ch_json_str(ch_json_key(dl, end, "type"), end, dt, sizeof dt);
            if (!strcmp(dt, "text_delta")) {
                int k = ch_json_str(ch_json_key(dl, end, "text"), end, piece, n + 8);
                out_add(r, piece, k);
            }
        } else if (!strcmp(type, "message_delta")) {
            char sr[32] = "";
            ch_json_str(ch_json_key(d, end, "stop_reason"), end, sr, sizeof sr);
            if (!strcmp(sr, "max_tokens")) snprintf(r->note, sizeof r->note, "%s", _("(se cortó: llegó al largo máximo)"));
            else if (!strcmp(sr, "refusal")) snprintf(r->note, sizeof r->note, "%s", _("(el modelo no quiso seguir con esto)"));
        } else if (!strcmp(type, "message_stop")) {
            r->done = true;
        } else if (!strcmp(type, "error")) {
            err_from_json(r, d, end, 0);
            r->done = true;
        }
    } else {
        const char *dl = ch_json_key(d, end, "delta");
        if (dl) {
            int k = ch_json_str(ch_json_key(dl, end, "content"), end, piece, n + 8);
            if (k > 0) out_add(r, piece, k);
            char fr[24] = "";
            ch_json_str(ch_json_key(d, end, "finish_reason"), end, fr, sizeof fr);
            if (!strcmp(fr, "length")) snprintf(r->note, sizeof r->note, "%s", _("(se cortó: llegó al largo máximo)"));
            else if (!strcmp(fr, "content_filter")) snprintf(r->note, sizeof r->note, "%s", _("(el servicio cortó la respuesta)"));
        } else if (ch_json_key(d, end, "error")) {
            err_from_json(r, d, end, 0);
            r->done = true;
        }
    }
    free(piece);
}

static void sse_feed(ch_req_t *r, const char *s, int n)
{
    for (int i = 0; i < n; i++) {
        char ch = s[i];
        if (ch == '\n') {
            int l = r->llen;
            while (l && r->line[l - 1] == '\r') l--;
            if (l >= 5 && !memcmp(r->line, "data:", 5)) {
                int o = 5;
                if (o < l && r->line[o] == ' ') o++;
                sse_data(r, r->line + o, l - o);
            }
            r->llen = 0;
            continue;
        }
        if (r->llen + 2 > r->lcap) {
            int cap = r->lcap ? r->lcap * 2 : 2048;
            char *b = realloc(r->line, cap);
            if (!b) return;
            r->line = b;
            r->lcap = cap;
        }
        r->line[r->llen++] = ch;
        r->line[r->llen] = 0;
    }
}

static void req_free(ch_req_t *r)
{
    if (r->id) aos_hal_http_release(r->id);
    free(r->line);
    free(r->out);
    memset(r, 0, sizeof *r);
}

static void auth_headers(const ch_svc_t *s, char *h, size_t n)
{
    char key[400];
    bool has = ch_key_get(s->id, key, sizeof key);
    if (s->kind == CH_KIND_ANTHROPIC)
        snprintf(h, n, "%s%s%santhropic-version: 2026-10-21\r\n", has ? "x-api-key: " : "", has ? key : "",
                 has ? "\r\n" : "");
    else if (has)
        snprintf(h, n, "Authorization: Bearer %s\r\n", key);
    else
        h[0] = 0;
    memset(key, 0, sizeof key);
}

bool ch_net_send(ch_t *c)
{
    ch_svc_t *s = ch_svc_by_id(c, c->active);
    req_free(&c->rq);
    ch_req_t *r = &c->rq;
    if (!s) {
        snprintf(r->err, sizeof r->err, "%s", _("Elegí un servicio en Ajustes."));
        return false;
    }
    if (!s->model[0]) {
        snprintf(r->err, sizeof r->err, "%s", _("Falta el modelo del servicio (Ajustes)."));
        return false;
    }
    /* the window: the last messages that fit, starting with the person's */
    int first = c->nmsg, bytes = 0;
    while (first > 0 && c->nmsg - first < CH_CTX_MSGS) {
        int l = (int)strlen(c->msgs[first - 1].text);
        if (bytes + l > CH_CTX_BYTES && first < c->nmsg) break;
        bytes += l;
        first--;
    }
    while (first < c->nmsg && c->msgs[first].role != 'u') first++;
    if (first >= c->nmsg) {
        snprintf(r->err, sizeof r->err, "%s", _("No hay nada para mandar."));
        return false;
    }
    size_t need = 256 + strlen(s->model) + ch_json_esc_len(c->system, (int)strlen(c->system));
    for (int i = first; i < c->nmsg; i++)
        need += 48 + ch_json_esc_len(c->msgs[i].text, (int)strlen(c->msgs[i].text));
    char *body = malloc(need);
    if (!body) {
        snprintf(r->err, sizeof r->err, "%s", _("No hay memoria para el pedido."));
        return false;
    }
    size_t o = 0;
    bool anth = s->kind == CH_KIND_ANTHROPIC;
    o += sprintf(body + o, "{\"model\":\"");
    o += ch_json_esc(body + o, s->model, (int)strlen(s->model));
    o += sprintf(body + o, "\",\"stream\":true,");
    if (anth) {
        o += sprintf(body + o, "\"max_tokens\":%d,", CH_MAX_TOKENS);
        if (c->system[0]) {
            o += sprintf(body + o, "\"system\":\"");
            o += ch_json_esc(body + o, c->system, (int)strlen(c->system));
            o += sprintf(body + o, "\",");
        }
    }
    o += sprintf(body + o, "\"messages\":[");
    bool any = false;
    if (!anth && c->system[0]) {
        o += sprintf(body + o, "{\"role\":\"system\",\"content\":\"");
        o += ch_json_esc(body + o, c->system, (int)strlen(c->system));
        o += sprintf(body + o, "\"}");
        any = true;
    }
    /* two in a row from the same side (an answer that failed) go as one */
    for (int i = first; i < c->nmsg; i++) {
        bool cont = i > first && c->msgs[i].role == c->msgs[i - 1].role;
        if (cont) {
            o -= 2;                                     /* reopen the last one: drop its "} */
            o += sprintf(body + o, "\\n\\n");
        } else {
            o += sprintf(body + o, "%s{\"role\":\"%s\",\"content\":\"", any ? "," : "",
                         c->msgs[i].role == 'u' ? "user" : "assistant");
        }
        o += ch_json_esc(body + o, c->msgs[i].text, (int)strlen(c->msgs[i].text));
        o += sprintf(body + o, "\"}");
        any = true;
    }
    o += sprintf(body + o, "]}");
    body[o] = 0;

    char url[260], hdr[600];
    snprintf(url, sizeof url, "%s%s", s->url, anth ? "/messages" : "/chat/completions");
    auth_headers(s, hdr, sizeof hdr);
    r->kind = s->kind;
    r->t0 = lv_tick_get();
    r->id = aos_hal_http_request_stream("POST", url, hdr[0] ? hdr : NULL, body, "application/json", CH_BODY_MAX,
                                        CH_WAIT_S);
    memset(hdr, 0, sizeof hdr);
    free(body);
    if (r->id <= 0) {
        int e = r->id;
        r->id = 0;
        snprintf(r->err, sizeof r->err, "%s",
                 e == -1 ? _("La dirección del servicio no es válida (http:// o https://).")
                 : e == -2 ? _("La red está ocupada: probá en un momento.")
                           : _("No pude empezar el pedido."));
        return false;
    }
    aos_hal_log("charla", "asked %s (%s), %d message(s) from %d", s->name, s->model, c->nmsg - first, first);
    return true;
}

/* The final word on a request that ended: an error, or the text of a
 * server that answered without a stream. */
static void finish(ch_req_t *r)
{
    int st = aos_hal_http_status(r->id);
    const char *body = aos_hal_http_body(r->id);
    int blen = aos_hal_http_len(r->id);
    const char *end = body ? body + blen : NULL;
    if (r->llen) sse_feed(r, "\n", 1);                  /* a last line with no line break */
    if (st < 0) {
        if (!r->olen) snprintf(r->err, sizeof r->err, "%s", ch_net_err_text(st));
        else snprintf(r->note, sizeof r->note, "%s", _("(se cortó la conexión)"));
    } else if (st >= 400) {
        r->err[0] = 0;
        if (body) err_from_json(r, body, end, st);
        if (!r->err[0]) snprintf(r->err, sizeof r->err, _("El servidor contestó %d."), st);
        if (st == 401 || st == 403) {
            size_t l = strlen(r->err);
            snprintf(r->err + l, sizeof r->err - l, "%s", _(" Revisá la clave en Ajustes."));
        }
    } else if (!r->saw_data && body && blen) {
        /* one JSON instead of a stream */
        int cap = blen + 8;
        char *t = malloc(cap);
        if (t) {
            const char *v = NULL;
            if (r->kind == CH_KIND_ANTHROPIC) v = ch_json_key(body, end, "text");
            else {
                const char *m = ch_json_key(body, end, "message");
                if (m) v = ch_json_key(m, end, "content");
            }
            int k = ch_json_str(v, end, t, cap);
            if (k > 0) out_add(r, t, k);
            else if (ch_json_key(body, end, "error")) err_from_json(r, body, end, 0);
            free(t);
        }
    }
    if (!r->err[0] && !r->olen) snprintf(r->err, sizeof r->err, "%s", _("El modelo no contestó nada."));
    aos_hal_log("charla", "answer: status %d, %d bytes in %lu ms%s%s", st, r->olen,
                (unsigned long)(lv_tick_get() - r->t0), r->err[0] ? ", error: " : "", r->err);
    aos_hal_http_release(r->id);
    r->id = 0;
}

bool ch_net_poll(ch_t *c)
{
    ch_req_t *r = &c->rq;
    if (!r->id) return false;
    char buf[2048];
    int n;
    while ((n = aos_hal_http_read(r->id, r->pos, buf, sizeof buf)) > 0) {
        r->pos += n;
        sse_feed(r, buf, n);
    }
    aos_http_state_t st = aos_hal_http_state(r->id);
    if (st == AOS_HTTP_BUSY && !r->done) return true;
    if (st == AOS_HTTP_BUSY) {                      /* the stream said it ended: no need to wait for the close */
        int status = aos_hal_http_status(r->id);
        if (status >= 200 && status < 400) {
            aos_hal_log("charla", "answer: %d bytes in %lu ms", r->olen, (unsigned long)(lv_tick_get() - r->t0));
            aos_hal_http_release(r->id);
            r->id = 0;
            return false;
        }
        return true;
    }
    finish(r);
    return false;
}

/* Stops what is being written; 'keep' leaves what came so far for the caller. */
void ch_net_stop(ch_t *c, bool keep)
{
    ch_req_t *r = &c->rq;
    if (r->id) aos_hal_http_release(r->id);
    r->id = 0;
    if (!keep) req_free(r);
}

int ch_models_start(ch_t *c, const ch_svc_t *s)
{
    (void)c;
    char url[260], hdr[600];
    snprintf(url, sizeof url, "%s/models", s->url);
    auth_headers(s, hdr, sizeof hdr);
    int id = aos_hal_http_request("GET", url, hdr[0] ? hdr : NULL, NULL, NULL, 512 * 1024);
    memset(hdr, 0, sizeof hdr);
    return id;
}

/* every "id" of the list, in its order */
int ch_models_parse(const char *body, char (*ids)[120], int max)
{
    int n = 0;
    const char *end = body + strlen(body);
    const char *p = body;
    while (n < max && (p = ch_json_key(p, end, "id"))) {
        if (ch_json_str(p, end, ids[n], 120) > 0) {
            bool dup = false;
            for (int i = 0; i < n && !dup; i++) dup = !strcmp(ids[i], ids[n]);
            if (!dup) n++;
        }
        p++;
    }
    return n;
}
