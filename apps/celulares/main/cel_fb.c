/*
 * P4OS - Celulares: fastboot, the bootloader's protocol (cel.h).
 *
 * A command is a line of ASCII; the answer is one or more packets of at
 * most 64 bytes, each starting with four letters: INFO (a line to show,
 * then more), TEXT (the same, newer bootloaders), DATA (send me this many
 * bytes), OKAY or FAIL (the end, with a text). Over USB each is one bulk
 * transfer; over TCP (port 5554, "fastboot -s tcp:") both sides say "FB01"
 * first and every packet goes with its length in front, 8 bytes big-endian.
 *
 * Synchronous: only the service thread calls these.
 */
#include "cel.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct {
    cel_tr_t tr;
    cel_fb_info_t info;
} FB;

static int fb_send(const void *data, int len, int timeout_ms)
{
    if (FB.tr.kind == CEL_TR_TCP) {
        uint8_t h[8] = { 0, 0, 0, 0 };
        h[4] = (uint8_t)(len >> 24);
        h[5] = (uint8_t)(len >> 16);
        h[6] = (uint8_t)(len >> 8);
        h[7] = (uint8_t)len;
        if (cel_tr_send(&FB.tr, h, 8, timeout_ms) != 8) return -1;
    }
    return cel_tr_send(&FB.tr, data, len, timeout_ms);
}

static bool tcp_full(void *buf, int len, int timeout_ms)
{
    uint8_t *p = buf;
    uint32_t t0 = cel_now_ms();
    while (len > 0) {
        int r = cel_tr_recv(&FB.tr, p, len, 200);
        if (r < 0) return false;
        if (r == 0 && (int)(cel_now_ms() - t0) > timeout_ms) return false;
        p += r;
        len -= r;
    }
    return true;
}

/* one packet: its length, 0 on timeout, -1 gone */
static int fb_recv(char *buf, int max, int timeout_ms)
{
    if (FB.tr.kind == CEL_TR_TCP) {
        uint8_t h[8];
        int r = cel_tr_recv(&FB.tr, h, 1, timeout_ms);
        if (r <= 0) return r;
        if (!tcp_full(h + 1, 7, 5000)) return -1;
        uint32_t len = (uint32_t)h[4] << 24 | (uint32_t)h[5] << 16 | (uint32_t)h[6] << 8 | h[7];
        if (h[0] | h[1] | h[2] | h[3] || len > 4096) return -1;
        int keep = (int)len < max ? (int)len : max;
        if (!tcp_full(buf, keep, 5000)) return -1;
        for (uint32_t i = keep; i < len; i++) {
            char c;
            if (!tcp_full(&c, 1, 5000)) return -1;
        }
        return keep;
    }
    return cel_tr_recv(&FB.tr, buf, max, timeout_ms);
}

static void gone(const char *why)
{
    snprintf(FB.info.why, sizeof FB.info.why, "%s", why);
    FB.info.state = CEL_FAILED;
}

bool cel_fb_connect_tcp(const char *host, int port, char *why, int wlen)
{
    cel_fb_disconnect();
    memset(&FB.info, 0, sizeof FB.info);
    FB.info.state = CEL_CONNECTING;
    if (port <= 0) port = CEL_FB_PORT;
    if (port == CEL_FB_PORT) snprintf(FB.info.where, sizeof FB.info.where, "%.60s", host);
    else snprintf(FB.info.where, sizeof FB.info.where, "%.50s:%d", host, port);
    if (!cel_tr_tcp(&FB.tr, host, port, why, wlen)) {
        gone(why);
        return false;
    }
    char hs[4];
    if (cel_tr_send(&FB.tr, "FB01", 4, 3000) != 4 || !tcp_full(hs, 4, 3000) || memcmp(hs, "FB", 2)) {
        snprintf(why, wlen, "noanswer");
        cel_tr_close(&FB.tr);
        gone(why);
        return false;
    }
    FB.info.state = CEL_ONLINE;
    return true;
}

bool cel_fb_connect_usb(const cel_usbdev_t *d, char *why, int wlen)
{
    cel_fb_disconnect();
    memset(&FB.info, 0, sizeof FB.info);
    FB.info.state = CEL_CONNECTING;
    FB.info.usb = true;
    FB.info.usb_addr = d->addr;
    snprintf(FB.info.where, sizeof FB.info.where, "USB");
    if (!cel_tr_usb(&FB.tr, d, why, wlen)) {
        gone(why);
        return false;
    }
    FB.info.state = CEL_ONLINE;
    return true;
}

void cel_fb_disconnect(void)
{
    cel_tr_close(&FB.tr);
    if (FB.info.state != CEL_FAILED) FB.info.state = CEL_OFF;
}

void cel_fb_info(cel_fb_info_t *out) { *out = FB.info; }
int cel_fb_state(void) { return FB.info.state; }

/* answers until OKAY, FAIL or DATA; 1 OKAY, 0 FAIL, 2 DATA (*data_len), -1 lost */
static int fb_wait(char *resp, int rlen, uint32_t *data_len, void (*info_cb)(const char *, void *), void *ud,
                   int timeout_ms)
{
    uint32_t t0 = cel_now_ms();
    for (;;) {
        char pkt[257];
        int r = fb_recv(pkt, sizeof pkt - 1, 500);
        if (r < 0) {
            gone("gone");
            return -1;
        }
        if (r == 0) {
            if ((int)(cel_now_ms() - t0) > timeout_ms) {
                if (resp) snprintf(resp, rlen, "timeout");
                return -1;
            }
            continue;
        }
        pkt[r] = 0;
        if (r < 4) continue;
        const char *txt = pkt + 4;
        if (!memcmp(pkt, "INFO", 4) || !memcmp(pkt, "TEXT", 4)) {
            if (info_cb) info_cb(txt, ud);
            t0 = cel_now_ms();          /* it is alive: a long flash says so */
        } else if (!memcmp(pkt, "OKAY", 4)) {
            if (resp) snprintf(resp, rlen, "%s", txt);
            return 1;
        } else if (!memcmp(pkt, "FAIL", 4)) {
            if (resp) snprintf(resp, rlen, "%s", txt);
            return 0;
        } else if (!memcmp(pkt, "DATA", 4)) {
            if (data_len) *data_len = (uint32_t)strtoul(txt, NULL, 16);
            return 2;
        }
    }
}

bool cel_fb_cmd(const char *cmd, char *resp, int rlen, void (*info_cb)(const char *line, void *ud), void *ud,
                int timeout_ms)
{
    if (resp && rlen) resp[0] = 0;
    if (FB.info.state != CEL_ONLINE) return false;
    int n = (int)strlen(cmd);
    if (fb_send(cmd, n, 3000) != n) {
        gone("gone");
        if (resp) snprintf(resp, rlen, "gone");
        return false;
    }
    aos_hal_log("celulares", "fastboot %s", cmd);
    return fb_wait(resp, rlen, NULL, info_cb, ud, timeout_ms) == 1;
}

bool cel_fb_flash(const char *part, const char *path, cel_progress_t prog, volatile bool *cancel, char *why,
                  int wlen)
{
    if (FB.info.state != CEL_ONLINE) {
        snprintf(why, wlen, "offline");
        return false;
    }
    FILE *f = fopen(path, "rb");
    if (!f) {
        snprintf(why, wlen, "card");
        return false;
    }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    char resp[128];
    /* what the bootloader takes in one go; bigger images would have to go
     * as sparse pieces */
    uint32_t maxdl = 0;
    if (cel_fb_cmd("getvar:max-download-size", resp, sizeof resp, NULL, NULL, 5000))
        maxdl = (uint32_t)strtoul(resp, NULL, 0);
    if (size <= 0 || (maxdl && (uint32_t)size > maxdl)) {
        fclose(f);
        snprintf(why, wlen, size <= 0 ? "empty" : "toobig");
        return false;
    }
    char cmd[64];
    snprintf(cmd, sizeof cmd, "download:%08x", (unsigned)size);
    int n = (int)strlen(cmd);
    uint32_t dlen = 0;
    if (fb_send(cmd, n, 3000) != n || fb_wait(resp, sizeof resp, &dlen, NULL, NULL, 5000) != 2 ||
        dlen != (uint32_t)size) {
        fclose(f);
        snprintf(why, wlen, "%s", resp[0] ? resp : "refused");
        return false;
    }
    uint8_t *buf = heap_caps_malloc(64 * 1024, MALLOC_CAP_SPIRAM);
    bool ok = buf != NULL;
    uint32_t sent = 0;
    while (ok && sent < (uint32_t)size) {
        if (cancel && *cancel) {
            /* half an image is not flashed: the bootloader waits for the
             * rest, so the connection has to go */
            snprintf(why, wlen, "cancel");
            ok = false;
            cel_fb_disconnect();
            break;
        }
        size_t k = fread(buf, 1, 64 * 1024, f);
        if (k == 0) {
            snprintf(why, wlen, "card");
            ok = false;
            break;
        }
        if (fb_send(buf, (int)k, 10000) != (int)k) {
            gone("gone");
            snprintf(why, wlen, "gone");
            ok = false;
            break;
        }
        sent += (uint32_t)k;
        if (prog) prog(sent, (uint32_t)size);
    }
    free(buf);
    fclose(f);
    if (!ok) return false;
    if (fb_wait(resp, sizeof resp, NULL, NULL, NULL, 30000) != 1) {
        snprintf(why, wlen, "%s", resp[0] ? resp : "download");
        return false;
    }
    snprintf(cmd, sizeof cmd, "flash:%.50s", part);
    if (!cel_fb_cmd(cmd, resp, sizeof resp, NULL, NULL, 180000)) {
        snprintf(why, wlen, "%s", resp[0] ? resp : "flash");
        return false;
    }
    return true;
}
