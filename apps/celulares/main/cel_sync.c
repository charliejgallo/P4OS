/*
 * P4OS - Celulares: files on the phone, ADB's "sync:" service (cel.h).
 *
 * Requests are four letters, a 32-bit little-endian length and that many
 * bytes (a path). STAT answers mode, size and time; LIST a DENT per entry
 * and DONE; RECV the file in DATA pieces and DONE, or FAIL with the
 * reason; SEND takes "path,mode", the file in DATA pieces of 64 KB at most
 * and DONE with the time, and answers OKAY or FAIL. The first version of
 * each: every phone since Android 1 speaks it (files past 4 GB do not fit
 * its sizes, which a phone's own files rarely need).
 */
#include "cel.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define SYNC_MAX (64 * 1024)
#define SYNC_TIMEOUT 15000

static void put32(uint8_t *b, uint32_t v)
{
    b[0] = (uint8_t)v;
    b[1] = (uint8_t)(v >> 8);
    b[2] = (uint8_t)(v >> 16);
    b[3] = (uint8_t)(v >> 24);
}
static uint32_t get32(const uint8_t *b) { return b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24; }

static bool req(int s, const char *id, const char *arg)
{
    int n = (int)strlen(arg);
    uint8_t h[8];
    memcpy(h, id, 4);
    put32(h + 4, (uint32_t)n);
    return cel_write(s, h, 8, SYNC_TIMEOUT) == 8 && cel_write(s, arg, n, SYNC_TIMEOUT) == n;
}

/* a FAIL's text into why */
static void fail_text(int s, uint32_t len, char *why, int wlen)
{
    char msg[200];
    int n = len < sizeof msg - 1 ? (int)len : (int)sizeof msg - 1;
    if (!cel_read_full(s, msg, n, SYNC_TIMEOUT)) n = 0;
    msg[n] = 0;
    for (uint32_t i = n; i < len; i++) {        /* the rest, if long */
        char c;
        if (!cel_read_full(s, &c, 1, SYNC_TIMEOUT)) break;
    }
    if (why) snprintf(why, wlen, "%s", msg);
}

int cel_sync_open(void)
{
    int s = cel_open("sync:", 256 * 1024, 2 * SYNC_MAX + 64);
    if (s < 0) return -1;
    if (cel_wait_open(s, 8000) != 1) {
        cel_close(s);
        return -1;
    }
    return s;
}

void cel_sync_close(int s)
{
    if (s < 0) return;
    uint8_t q[8] = { 'Q', 'U', 'I', 'T', 0, 0, 0, 0 };
    cel_write(s, q, 8, 1000);
    for (int i = 0; i < 100 && cel_tx_busy(s); i++) aos_hal_sleep_ms(5);
    cel_close(s);
}

bool cel_sync_stat(int s, const char *path, uint32_t *mode, uint32_t *size, uint32_t *mtime)
{
    uint8_t r[16];
    if (!req(s, "STAT", path) || !cel_read_full(s, r, 16, SYNC_TIMEOUT) || memcmp(r, "STAT", 4)) return false;
    if (mode) *mode = get32(r + 4);
    if (size) *size = get32(r + 8);
    if (mtime) *mtime = get32(r + 12);
    return get32(r + 4) != 0;      /* a mode of 0: not there */
}

static int dent_cmp(const void *a, const void *b)
{
    const cel_dent_t *x = a, *y = b;
    bool dx = CEL_S_ISDIR(x->mode) || CEL_S_ISLNK(x->mode), dy = CEL_S_ISDIR(y->mode) || CEL_S_ISLNK(y->mode);
    if (dx != dy) return dx ? -1 : 1;
    return strcasecmp(x->name, y->name);
}

int cel_sync_list(int s, const char *path, cel_dent_t *out, int max)
{
    if (!req(s, "LIST", path)) return -1;
    int n = 0;
    for (;;) {
        uint8_t h[20];
        if (!cel_read_full(s, h, 20, SYNC_TIMEOUT)) return -1;
        if (!memcmp(h, "DONE", 4)) break;
        if (memcmp(h, "DENT", 4)) return -1;
        uint32_t nl = get32(h + 16);
        char name[256];
        uint32_t keep = nl < sizeof name - 1 ? nl : sizeof name - 1;
        if (!cel_read_full(s, name, (int)keep, SYNC_TIMEOUT)) return -1;
        for (uint32_t i = keep; i < nl; i++) {
            char c;
            if (!cel_read_full(s, &c, 1, SYNC_TIMEOUT)) return -1;
        }
        name[keep] = 0;
        if (!strcmp(name, ".") || !strcmp(name, "..")) continue;
        if (n < max) {
            snprintf(out[n].name, sizeof out[n].name, "%.127s", name);
            out[n].mode = get32(h + 4);
            out[n].size = get32(h + 8);
            out[n].mtime = get32(h + 12);
            n++;
        }
    }
    qsort(out, n, sizeof *out, dent_cmp);
    return n;
}

bool cel_sync_recv(int s, const char *remote, const char *local, uint32_t size, cel_progress_t prog,
                   volatile bool *cancel, char *why, int wlen)
{
    if (!req(s, "RECV", remote)) {
        snprintf(why, wlen, "link");
        return false;
    }
    char part[300];
    snprintf(part, sizeof part, "%s.part", local);
    FILE *f = fopen(part, "wb");
    if (!f) {
        snprintf(why, wlen, "card");
        /* the phone sends the file anyway: the stream is closed by the caller */
        return false;
    }
    uint8_t *buf = heap_caps_malloc(SYNC_MAX, MALLOC_CAP_SPIRAM);
    bool ok = buf != NULL, done = false;
    uint32_t got = 0;
    while (ok && !done) {
        uint8_t h[8];
        if (cancel && *cancel) {
            snprintf(why, wlen, "cancel");
            ok = false;
            break;
        }
        if (!cel_read_full(s, h, 8, SYNC_TIMEOUT)) {
            snprintf(why, wlen, "link");
            ok = false;
            break;
        }
        uint32_t len = get32(h + 4);
        if (!memcmp(h, "DONE", 4)) {
            done = true;
        } else if (!memcmp(h, "FAIL", 4)) {
            fail_text(s, len, why, wlen);
            ok = false;
        } else if (!memcmp(h, "DATA", 4) && len <= SYNC_MAX) {
            if (!cel_read_full(s, buf, (int)len, SYNC_TIMEOUT)) {
                snprintf(why, wlen, "link");
                ok = false;
            } else if (fwrite(buf, 1, len, f) != len) {
                snprintf(why, wlen, "card");
                ok = false;
            }
            got += len;
            if (prog) prog(got, size);
        } else {
            snprintf(why, wlen, "garbled");
            ok = false;
        }
    }
    free(buf);
    fclose(f);
    if (ok) {
        remove(local);
        ok = rename(part, local) == 0;
        if (!ok) snprintf(why, wlen, "card");
    }
    if (!ok) remove(part);
    return ok;
}

bool cel_sync_send(int s, const char *local, const char *remote, uint32_t mode, cel_progress_t prog,
                   volatile bool *cancel, char *why, int wlen)
{
    FILE *f = fopen(local, "rb");
    if (!f) {
        snprintf(why, wlen, "card");
        return false;
    }
    fseek(f, 0, SEEK_END);
    long total = ftell(f);
    fseek(f, 0, SEEK_SET);
    char arg[320];
    snprintf(arg, sizeof arg, "%s,%u", remote, (unsigned)(mode ? mode : 0100644));
    uint8_t *buf = heap_caps_malloc(SYNC_MAX + 8, MALLOC_CAP_SPIRAM);
    bool ok = buf && req(s, "SEND", arg);
    uint32_t sent = 0;
    while (ok) {
        if (cancel && *cancel) {
            snprintf(why, wlen, "cancel");
            ok = false;
            break;
        }
        /* a little under 64 KB: never a payload of whole USB packets */
        size_t n = fread(buf + 8, 1, SYNC_MAX - 1000, f);
        if (n == 0) break;
        memcpy(buf, "DATA", 4);
        put32(buf + 4, (uint32_t)n);
        if (cel_write(s, buf, (int)n + 8, SYNC_TIMEOUT) != (int)n + 8) {
            snprintf(why, wlen, "link");
            ok = false;
        }
        sent += (uint32_t)n;
        /* the progress of what the phone took, not of what is queued */
        while (ok && cel_tx_busy(s) && cel_rx_avail(s) == 0) {
            if (cancel && *cancel) break;
            aos_hal_sleep_ms(5);
            if (cel_is_closed(s)) {
                ok = false;
                snprintf(why, wlen, "link");
            }
        }
        if (prog) prog(sent, (uint32_t)total);
        if (cel_rx_avail(s) > 0) break;        /* an early FAIL */
    }
    fclose(f);
    if (ok) {
        uint8_t d[8];
        memcpy(d, "DONE", 4);
        put32(d + 4, (uint32_t)time(NULL));
        ok = cel_write(s, d, 8, SYNC_TIMEOUT) == 8;
    }
    if (buf) {
        uint8_t h[8];
        if (cel_read_full(s, h, 8, 60000)) {
            if (!memcmp(h, "FAIL", 4)) {
                fail_text(s, get32(h + 4), why, wlen);
                ok = false;
            } else if (memcmp(h, "OKAY", 4)) {
                snprintf(why, wlen, "garbled");
                ok = false;
            }
        } else if (ok) {
            snprintf(why, wlen, "link");
            ok = false;
        }
    }
    free(buf);
    return ok;
}
