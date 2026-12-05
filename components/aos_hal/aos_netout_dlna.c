/*
 * P4OS - network speakers: DLNA / UPnP AV (aos_netout.h).
 *
 * A MediaRenderer is told what to fetch, not sent the audio: SetAVTransportURI
 * with the board's live WAV (aos_netout.c serves it) and its DIDL-Lite
 * description, then Play. It connects to the board and pulls. Every few
 * seconds GetTransportInfo says whether it still plays: a renderer someone
 * stopped from its own buttons, or that another app took over, ends the
 * session and the sound comes back to the board.
 *
 * Its description (the LOCATION its SSDP answer gave) has its name and the
 * AVTransport service's control URL, relative to URLBase or to the
 * description's own address.
 */
#include "aos_netout.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AVT "urn:schemas-upnp-org:service:AVTransport:1"

/* one request, waited for; the body (malloc'd, NUL-ended) or NULL */
static char *fetch(const char *method, const char *url, const char *headers, const char *body,
                   const char *ctype, int *status, int timeout_ms)
{
    *status = 0;
    int id = aos_hal_http_request(method, url, headers, body, ctype, 32768);
    if (id <= 0) {
        *status = id;
        return NULL;
    }
    uint64_t t0 = aos_hal_uptime_ms();
    while (aos_hal_http_state(id) == AOS_HTTP_BUSY) {
        if (aos_hal_uptime_ms() - t0 > (uint64_t)timeout_ms) break;
        aos_hal_sleep_ms(30);
    }
    char *out = NULL;
    if (aos_hal_http_state(id) == AOS_HTTP_DONE) {
        *status = aos_hal_http_status(id);
        const char *b = aos_hal_http_body(id);
        if (b) {
            size_t n = strlen(b);
            out = malloc(n + 1);
            if (out) memcpy(out, b, n + 1);
        }
    } else {
        *status = aos_hal_http_state(id) == AOS_HTTP_FAILED ? aos_hal_http_status(id) : AOS_HTTP_ERR_RECV;
    }
    aos_hal_http_release(id);
    return out;
}

/* the text of the first <tag>...</tag> after 'from', entities decoded */
static bool tag_text(const char *from, const char *tag, char *out, size_t n)
{
    char open[48], close[48];
    snprintf(open, sizeof open, "<%s>", tag);
    snprintf(close, sizeof close, "</%s>", tag);
    const char *a = strstr(from, open);
    if (!a) return false;
    a += strlen(open);
    const char *b = strstr(a, close);
    if (!b) return false;
    size_t o = 0;
    while (a < b && o + 1 < n) {
        if (*a == '&') {
            static const struct { const char *e; char c; } E[] = { { "&amp;", '&' }, { "&lt;", '<' }, { "&gt;", '>' },
                                                                 { "&quot;", '"' }, { "&apos;", '\'' } };
            bool hit = false;
            for (int i = 0; i < 5 && !hit; i++)
                if (!strncmp(a, E[i].e, strlen(E[i].e))) { out[o++] = E[i].c; a += strlen(E[i].e); hit = true; }
            if (hit) continue;
        }
        out[o++] = *a++;
    }
    out[o] = 0;
    return true;
}

bool netout_dlna_describe(netout_dev_t *d)
{
    int st;
    char *xml = fetch("GET", d->location, NULL, NULL, NULL, &st, 4000);
    if (!xml || st != 200) {
        free(xml);
        return false;
    }
    char name[64];
    if (tag_text(xml, "friendlyName", name, sizeof name) && name[0]) snprintf(d->pub.name, sizeof d->pub.name, "%s", name);
    /* the AVTransport service's controlURL */
    char ctl[160] = "";
    for (const char *p = strstr(xml, "<service>"); p; p = strstr(p + 1, "<service>")) {
        const char *end = strstr(p, "</service>");
        char type[96];
        if (!end || !tag_text(p, "serviceType", type, sizeof type)) break;
        if (strstr(type, ":AVTransport:") && tag_text(p, "controlURL", ctl, sizeof ctl)) break;
        ctl[0] = 0;
    }
    char base[160] = "";
    if (!tag_text(xml, "URLBase", base, sizeof base) || !base[0]) {
        /* scheme://host:port of the description's own address */
        const char *p = strstr(d->location, "://");
        const char *slash = p ? strchr(p + 3, '/') : NULL;
        size_t n = slash ? (size_t)(slash - d->location) : strlen(d->location);
        if (n >= sizeof base) n = sizeof base - 1;
        memcpy(base, d->location, n);
        base[n] = 0;
    }
    free(xml);
    if (!ctl[0]) return false;
    size_t bl = strlen(base);
    while (bl && base[bl - 1] == '/') base[--bl] = 0;
    if (!strncmp(ctl, "http://", 7)) snprintf(d->control, sizeof d->control, "%s", ctl);
    else snprintf(d->control, sizeof d->control, "%s%s%s", base, ctl[0] == '/' ? "" : "/", ctl);
    d->pub.usable = true;
    return true;
}

/* XML-escaped into 'out' */
static void xml_escape(const char *in, char *out, size_t n)
{
    size_t o = 0;
    for (; *in && o + 7 < n; in++) {
        const char *r = *in == '&' ? "&amp;" : *in == '<' ? "&lt;" : *in == '>' ? "&gt;" : *in == '"' ? "&quot;" : NULL;
        if (r) {
            size_t l = strlen(r);
            memcpy(out + o, r, l);
            o += l;
        } else {
            out[o++] = *in;
        }
    }
    out[o] = 0;
}

/* an AVTransport action; its HTTP status (200 good), and the answer if 'answer' */
static int soap(const netout_dev_t *d, const char *action, const char *args, char **answer)
{
    size_t bl = strlen(args) + 512;
    char *body = malloc(bl);
    if (!body) return -1;
    snprintf(body, bl,
             "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
             "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
             "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body>"
             "<u:%s xmlns:u=\"" AVT "\"><InstanceID>0</InstanceID>%s</u:%s>"
             "</s:Body></s:Envelope>",
             action, args, action);
    char hdr[160];
    snprintf(hdr, sizeof hdr, "SOAPACTION: \"" AVT "#%s\"\r\n", action);
    int st;
    char *r = fetch("POST", d->control, hdr, body, "text/xml; charset=\"utf-8\"", &st, 5000);
    free(body);
    if (answer) *answer = r;
    else free(r);
    return st;
}

int netout_dlna_session(const netout_dev_t *d)
{
    if (!d->control[0]) {
        netout_set_why("%s", "no-avtransport");
        return -1;
    }
    if (!netout_my_ip()[0]) {
        netout_set_why("%s", "no-network");
        return -1;
    }
    char url[96];
    netout_stream_url(url, sizeof url);
    /* the DIDL-Lite, escaped once for itself and once more inside the SOAP */
    char didl[700], meta[1200], args[1600];
    snprintf(didl, sizeof didl,
             "<DIDL-Lite xmlns=\"urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/\" "
             "xmlns:dc=\"http://purl.org/dc/elements/1.1/\" xmlns:upnp=\"urn:schemas-upnp-org:metadata-1-0/upnp/\">"
             "<item id=\"1\" parentID=\"0\" restricted=\"1\"><dc:title>P4OS</dc:title>"
             "<upnp:class>object.item.audioItem.musicTrack</upnp:class>"
             "<res protocolInfo=\"http-get:*:audio/wav:*\">%s</res></item></DIDL-Lite>",
             url);
    xml_escape(didl, meta, sizeof meta);
    snprintf(args, sizeof args, "<CurrentURI>%s</CurrentURI><CurrentURIMetaData>%s</CurrentURIMetaData>", url, meta);

    soap(d, "Stop", "", NULL);                  /* some want it stopped before a new URI */
    int st = soap(d, "SetAVTransportURI", args, NULL);
    if (st != 200) {
        netout_set_why("refused:%d", st);
        return -1;
    }
    st = soap(d, "Play", "<Speed>1</Speed>", NULL);
    if (st != 200) {
        netout_set_why("refused:%d", st);
        return -1;
    }
    /* it has to come for the stream */
    uint64_t t0 = aos_hal_uptime_ms();
    while (!netout_stream_fetched()) {
        if (netout_should_stop()) goto stop;
        if (aos_hal_uptime_ms() - t0 > 12000) {
            netout_set_why("%s", "not-fetched");
            soap(d, "Stop", "", NULL);
            return -1;
        }
        aos_hal_sleep_ms(100);
    }
    netout_playing();
    /* while it plays: its state every five seconds */
    int stopped = 0;
    for (;;) {
        for (int i = 0; i < 50; i++) {
            if (netout_should_stop()) goto stop;
            aos_hal_sleep_ms(100);
        }
        char *ans = NULL;
        st = soap(d, "GetTransportInfo", "", &ans);
        char state[32] = "";
        if (ans) tag_text(ans, "CurrentTransportState", state, sizeof state);
        free(ans);
        if (st == 200 && (!strcmp(state, "STOPPED") || !strcmp(state, "NO_MEDIA_PRESENT"))) {
            if (++stopped >= 2) {
                netout_set_why("%s", "stopped");
                return -1;
            }
        } else {
            stopped = 0;
        }
    }
stop:
    soap(d, "Stop", "", NULL);
    return 0;
}
