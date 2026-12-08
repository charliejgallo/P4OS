/*
 * P4OS - Charla: talking to it (the microphone button).
 *
 * The microphone at 16 kHz until a pause: the level of each 20 ms is
 * compared with the room's (the quietest of the first 300 ms, times three);
 * once there was 300 ms of voice, 1.2 s of quiet ends it, and 30 s do in
 * any case. 6 s without a voice gives up. The recording goes as a WAV to
 * the speech-to-text service chosen in the settings, any that speaks
 * OpenAI's POST <url>/audio/transcriptions (multipart: model, file): OpenAI,
 * Groq, or a whisper server on the LAN (speaches, faster-whisper-server,
 * LocalAI). Its text is sent as the next message, and the answer is read
 * out loud (aos_hal_say) whatever the switch says: who talks gets talked to.
 * The body is binary: aos_hal_http_request_bin() (firmware of 2026-12-08).
 */
#include "ch.h"

#define RATE        16000
#define FRAME       (RATE / 50)          /* 20 ms */
#define MAX_S       30
#define QUIET_END   60                   /* frames: 1.2 s */
#define VOICE_MIN   15                   /* frames: 0.3 s */
#define NOTHING_S   6

static void stop_mic(ch_t *c)
{
    (void)c;
    aos_hal_mic_close();
}

static void reset(ch_t *c)
{
    free(c->vbuf);
    c->vbuf = NULL;
    c->vn = 0;
    if (c->vreq) aos_hal_http_release(c->vreq);
    c->vreq = 0;
    c->vphase = 0;
    ch_voice_ui(c);
}

static void put_le(uint8_t *p, uint32_t v, int n)
{
    for (int i = 0; i < n; i++) p[i] = (uint8_t)(v >> (8 * i));
}

/* the recording to the service, as multipart with a WAV */
static bool upload(ch_t *c)
{
    ch_svc_t *s = ch_svc_by_id(c, c->stt);
    if (!s) return false;
    static const char B[] = "p4osCharlaVoz7f3a";
    char head[512], tail[64];
    int hl = snprintf(head, sizeof head,
                      "--%s\r\nContent-Disposition: form-data; name=\"model\"\r\n\r\n%s\r\n"
                      "--%s\r\nContent-Disposition: form-data; name=\"response_format\"\r\n\r\njson\r\n"
                      "--%s\r\nContent-Disposition: form-data; name=\"file\"; filename=\"voz.wav\"\r\n"
                      "Content-Type: audio/wav\r\n\r\n",
                      B, c->stt_model[0] ? c->stt_model : "whisper-1", B, B);
    int tl = snprintf(tail, sizeof tail, "\r\n--%s--\r\n", B);
    int pcm = c->vn * 2;
    int total = hl + 44 + pcm + tl;
    uint8_t *body = malloc(total);
    if (!body) return false;
    memcpy(body, head, hl);
    uint8_t *w = body + hl;
    memcpy(w, "RIFF", 4);
    put_le(w + 4, 36 + pcm, 4);
    memcpy(w + 8, "WAVEfmt ", 8);
    put_le(w + 16, 16, 4);
    put_le(w + 20, 1, 2);
    put_le(w + 22, 1, 2);
    put_le(w + 24, RATE, 4);
    put_le(w + 28, RATE * 2, 4);
    put_le(w + 32, 2, 2);
    put_le(w + 34, 16, 2);
    memcpy(w + 36, "data", 4);
    put_le(w + 40, pcm, 4);
    memcpy(w + 44, c->vbuf, pcm);
    memcpy(w + 44 + pcm, tail, tl);
    char key[400], hdr[480], url[260], ctype[80];
    hdr[0] = 0;
    if (ch_key_get(s->id, key, sizeof key)) snprintf(hdr, sizeof hdr, "Authorization: Bearer %s\r\n", key);
    memset(key, 0, sizeof key);
    snprintf(url, sizeof url, "%s/audio/transcriptions", s->url);
    snprintf(ctype, sizeof ctype, "multipart/form-data; boundary=%s", B);
    c->vreq = aos_hal_http_request_bin("POST", url, hdr[0] ? hdr : NULL, body, total, ctype, 64 * 1024, 60);
    memset(hdr, 0, sizeof hdr);
    free(body);
    if (c->vreq <= 0) {
        c->vreq = 0;
        return false;
    }
    aos_hal_log("charla", "voice: %.1f s to %s (%s)", c->vn / (float)RATE, s->name, c->stt_model);
    return true;
}

bool ch_voice_toggle(ch_t *c)
{
    if (c->vphase == 1) {                               /* a tap ends it now */
        stop_mic(c);
        c->vphase = 2;
        if (c->vvoice < VOICE_MIN || !upload(c)) {
            reset(c);
            aos_ui_toast(_("No te escuché"), 1500);
        }
        ch_voice_ui(c);
        return true;
    }
    if (c->vphase == 2) {                               /* a tap while it transcribes drops it */
        reset(c);
        return true;
    }
    if (c->rq.id) return false;
    if (!ch_svc_by_id(c, c->stt)) {
        aos_ui_toast(_("Elegí un servicio de voz a texto en Ajustes."), 2200);
        return false;
    }
    aos_hal_say_stop();
    c->vbuf = malloc(MAX_S * RATE * sizeof(int16_t));
    if (!c->vbuf || !aos_hal_mic_open(RATE)) {
        free(c->vbuf);
        c->vbuf = NULL;
        aos_ui_toast(_("No pude abrir el micrófono."), 1800);
        return false;
    }
    c->vn = 0;
    c->vframes = c->vvoice = c->vquiet = 0;
    c->vfloor = 0;
    c->vt0 = lv_tick_get();
    c->vphase = 1;
    ch_voice_ui(c);
    return true;
}

static void listen(ch_t *c)
{
    int16_t tmp[1024];
    int n;
    while ((n = aos_hal_mic_read(tmp, sizeof tmp / sizeof tmp[0])) > 0) {
        if (c->vn + n > MAX_S * RATE) n = MAX_S * RATE - c->vn;
        memcpy(c->vbuf + c->vn, tmp, n * sizeof(int16_t));
        int was = c->vn;
        c->vn += n;
        /* the 20 ms frames completed by this read */
        for (int f = was / FRAME; f < c->vn / FRAME; f++) {
            const int16_t *p = c->vbuf + f * FRAME;
            int64_t e = 0;
            for (int i = 0; i < FRAME; i++) e += (int32_t)p[i] * p[i];
            int64_t ms = e / FRAME;                     /* mean square: no square root needed */
            c->vframes++;
            if (c->vframes <= 15) {                     /* the room, the first 300 ms */
                if (!c->vfloor || ms < c->vfloor) c->vfloor = ms;
                continue;
            }
            /* three times the room's level, between 300 and 1200 RMS: whoever
             * talks at once would otherwise set the room's level with the voice */
            int64_t thr = c->vfloor * 9;
            if (thr < 300 * 300) thr = 300 * 300;
            if (thr > 1200 * 1200) thr = 1200 * 1200;
            if (ms > thr) {
                c->vvoice++;
                c->vquiet = 0;
            } else {
                c->vquiet++;
            }
        }
        if (c->vn >= MAX_S * RATE) break;
    }
    bool full = c->vn >= MAX_S * RATE;
    bool ended = c->vvoice >= VOICE_MIN && c->vquiet >= QUIET_END;
    bool nothing = c->vvoice < VOICE_MIN && lv_tick_get() - c->vt0 > NOTHING_S * 1000;
    if (nothing) {
        stop_mic(c);
        reset(c);
        aos_ui_toast(_("No te escuché"), 1500);
    } else if (full || ended) {
        ch_voice_toggle(c);
    }
}

void ch_voice_tick(ch_t *c)
{
    if (c->vphase == 1) {
        listen(c);
        return;
    }
    if (c->vphase != 2 || !c->vreq) return;
    aos_http_state_t st = aos_hal_http_state(c->vreq);
    if (st == AOS_HTTP_BUSY) return;
    const char *body = aos_hal_http_body(c->vreq);
    int len = aos_hal_http_len(c->vreq), status = aos_hal_http_status(c->vreq);
    char *text = NULL, msg[240] = "";
    if (body) {
        const char *end = body + len;
        text = malloc(len + 8);
        int k = text ? ch_json_str(ch_json_key(body, end, "text"), end, text, len + 8) : -1;
        if (k <= 0 || st != AOS_HTTP_DONE) {
            char m[160];
            if (ch_json_str(ch_json_key(body, end, "message"), end, m, sizeof m) > 0)
                snprintf(msg, sizeof msg, "%d: %s", status, m);
            free(text);
            text = NULL;
        }
    }
    if (!text && !msg[0]) {
        if (status >= 400) snprintf(msg, sizeof msg, _("El servicio de voz contestó %d."), status);
        else if (status < 0) snprintf(msg, sizeof msg, "%s", ch_net_err_text(status));
        else snprintf(msg, sizeof msg, "%s", _("No se entendió nada."));
    }
    reset(c);
    if (text) {
        char *t = text;
        while (*t == ' ' || *t == '\n') t++;
        if (*t) {
            c->voice_once = true;
            ch_send_text(c, t);
        } else {
            aos_ui_toast(_("No se entendió nada."), 1500);
        }
        free(text);
    } else {
        ch_view_error(c, msg);
        ch_view_bottom(c);
    }
}

void ch_voice_end(ch_t *c)
{
    if (c->vphase == 1) stop_mic(c);
    reset(c);
}

/* a model the service likely has, for a service just chosen */
const char *ch_voice_default_model(const ch_svc_t *s)
{
    if (strstr(s->url, "groq.com")) return "whisper-large-v3-turbo";
    if (strstr(s->url, "api.openai.com")) return "gpt-4o-mini-transcribe";
    return "whisper-1";
}
