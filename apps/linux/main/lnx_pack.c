/*
 * P4OS - Linux: the Store's pack into linux/ on the card.
 *
 * The pack (apps/linux_p4.pak and its parts, made by tools/mkpak.py) holds
 * a system's files: the kernel, its disk, its name and command line. The
 * first time it is put in linux/<folder>/; a newer pack (another stamp)
 * replaces the kernel and the rest but keeps the disk that is there, which
 * is the user's (and drops a snapshot, which was of the old kernel).
 *
 * It runs in the worker (Linux is not running then): a disk is 32 MB to
 * write, a few seconds. The list shows the progress.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "lnx.h"

#define PACK_NAME "linux_p4.pak"
#define BLOCK     4096

/* ---- the parts, read as one ---- */

typedef struct {
    char  base[LX_PATH_MAX];
    FILE *f;
    int   part;
} preader_t;

static bool pr_open(preader_t *r)
{
    const char *apps = aos_hal_path_apps();
    snprintf(r->base, sizeof r->base, "%s/%s", apps ? apps : ".", PACK_NAME);
    r->part = 0;
    r->f = fopen(r->base, "rb");
    return r->f != NULL;
}

static bool pr_read(preader_t *r, void *buf, size_t n)
{
    uint8_t *p = buf;
    while (n) {
        if (!r->f) return false;
        size_t k = fread(p, 1, n, r->f);
        p += k;
        n -= k;
        if (n) {
            fclose(r->f);
            char path[LX_PATH_MAX + 8];
            snprintf(path, sizeof path, "%s.%d", r->base, ++r->part);
            r->f = fopen(path, "rb");
        }
    }
    return true;
}

static void pr_close(preader_t *r)
{
    if (r->f) fclose(r->f);
    r->f = NULL;
}

/* ---- the state ---- */

static struct {
    volatile int state;         /* 0 nothing, 1 to do, 2 doing, 3 done, -1 failed */
    volatile uint8_t progress;
    char folder[LX_NAME_MAX];
    uint32_t stamp;
    uint32_t total, done;       /* KB, for the progress */
} P;

static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static bool read_stamp(const char *folder, uint32_t *stamp)
{
    char p[LX_PATH_MAX];
    snprintf(p, sizeof p, "%s/%s/.stamp", lnx_root(), folder);
    FILE *f = fopen(p, "r");
    if (!f) return false;
    char t[16];
    bool ok = fgets(t, sizeof t, f) != NULL;
    fclose(f);
    *stamp = ok ? (uint32_t)strtoul(t, NULL, 16) : 0;
    return ok;
}

/* Is there a pack to put on the card? Looks at its header only. */
bool lnx_pack_pending(void)
{
    if (P.state == 2) return true;
    preader_t r;
    if (!pr_open(&r)) return false;
    uint8_t h[16], e[56];
    bool ok = pr_read(&r, h, 16) && !memcmp(h, "P4LNXPK1", 8) && pr_read(&r, e, 56);
    pr_close(&r);
    if (!ok) return false;
    char folder[LX_NAME_MAX];
    const char *slash = memchr(e, '/', 48);
    if (!slash) return false;
    size_t n = (size_t)(slash - (const char *)e);
    if (n == 0 || n >= sizeof folder) return false;
    memcpy(folder, e, n);
    folder[n] = 0;
    uint32_t have;
    P.stamp = rd32(h + 12);
    lnx_copy(P.folder, sizeof P.folder, folder);
    return !read_stamp(folder, &have) || have != P.stamp;
}

static bool write_file(preader_t *r, const char *dest, uint32_t size, bool sparse)
{
    char tmp[LX_PATH_MAX + 8];
    snprintf(tmp, sizeof tmp, "%s.part", dest);
    FILE *f = dest[0] ? fopen(tmp, "wb") : NULL;
    uint32_t nblocks = (size + BLOCK - 1) / BLOCK;
    uint8_t *bits = sparse ? lnx_psram((nblocks + 7) / 8) : NULL;
    uint8_t *buf = lnx_psram(BLOCK);
    static const uint8_t zero[BLOCK];
    bool ok = buf && (!sparse || bits) && (!dest[0] || f);
    if (ok && sparse) ok = pr_read(r, bits, (nblocks + 7) / 8);
    for (uint32_t i = 0; ok && i < nblocks; i++) {
        uint32_t n = i + 1 == nblocks ? size - i * BLOCK : BLOCK;
        const uint8_t *src = zero;
        if (!sparse || (bits[i >> 3] & (1u << (i & 7)))) {
            ok = pr_read(r, buf, n);
            src = buf;
        }
        if (ok && f) ok = fwrite(src, 1, n, f) == n;
        P.done += n / 1024;
        P.progress = (uint8_t)(P.total ? (uint64_t)P.done * 100 / P.total : 0);
    }
    free(bits);
    free(buf);
    if (f && fclose(f)) ok = false;
    if (f && ok) {
        remove(dest);
        ok = rename(tmp, dest) == 0;
    }
    if (f && !ok) remove(tmp);
    return ok;
}

static void install(void *arg)
{
    (void)arg;
    P.state = 2;
    preader_t r;
    uint8_t h[16];
    bool ok = pr_open(&r) && pr_read(&r, h, 16) && !memcmp(h, "P4LNXPK1", 8);
    uint32_t count = ok ? rd32(h + 8) : 0;
    char dir[LX_PATH_MAX];
    snprintf(dir, sizeof dir, "%s/%s", lnx_root(), P.folder);
    mkdir(dir, 0775);
    uint32_t had;
    bool update = read_stamp(P.folder, &had);
    P.total = 40 * 1024;                            /* a guess, for the bar */
    P.done = 0;
    aos_hal_log(LX_TAG, "putting the pack's %s on the card (%s)", P.folder, update ? "an update" : "new");
    for (uint32_t i = 0; ok && i < count; i++) {
        uint8_t e[56];
        if (!pr_read(&r, e, 56)) {
            ok = false;
            break;
        }
        char name[49];
        memcpy(name, e, 48);
        name[48] = 0;
        uint32_t size = rd32(e + 48);
        bool sparse = rd32(e + 52) != 0;
        const char *base = strchr(name, '/');
        char dest[LX_PATH_MAX];
        dest[0] = 0;
        if (base && !strchr(base + 1, '/') && base[1] != '.') {
            snprintf(dest, sizeof dest, "%s/%s", dir, base + 1);
            struct stat st;
            /* the disk is the user's once it is there */
            if (update && (!strncmp(base + 1, "rootfs.", 7) || !strcmp(base + 1, "disk.img")) &&
                stat(dest, &st) == 0)
                dest[0] = 0;
        }
        ok = write_file(&r, dest, size, sparse);
        if (dest[0]) aos_hal_log(LX_TAG, "  %s: %u KB%s", base + 1, (unsigned)(size / 1024), ok ? "" : " FAILED");
    }
    pr_close(&r);
    if (ok) {
        char p[LX_PATH_MAX];
        snprintf(p, sizeof p, "%s/state.bin", dir);
        if (update) remove(p);                      /* a snapshot of the old kernel */
        snprintf(p, sizeof p, "%s/.stamp", dir);
        FILE *f = fopen(p, "w");
        if (f) {
            fprintf(f, "%08x\n", (unsigned)P.stamp);
            fclose(f);
        }
    }
    P.progress = 100;
    P.state = ok ? 3 : -1;
}

bool lnx_pack_start(void)
{
    if (P.state == 2) return true;
    if (!lnx_pack_pending()) return false;
    aos_hal_worker_stop();
    P.progress = 0;
    P.state = 2;
    if (!aos_hal_worker_start_on("linux-pack", install, NULL, 8 * 1024, 0, 3)) {
        P.state = -1;
        return false;
    }
    return true;
}

/* 0 none, 1 working (progress in *pct), 2 done, -1 failed; done and
 * failed are said once */
int lnx_pack_poll(uint8_t *pct)
{
    if (pct) *pct = P.progress;
    if (P.state == 2) return 1;
    if (P.state == 3 || P.state == -1) {
        int r = P.state == 3 ? 2 : -1;
        P.state = 0;
        aos_hal_worker_stop();
        return r;
    }
    return 0;
}
