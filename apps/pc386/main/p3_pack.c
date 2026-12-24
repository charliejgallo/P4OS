/*
 * P4OS - PC 386: the free disks, from the Store's pack to the card.
 *
 * The pack (apps/pc386_p4.pak, made by tools/mkdisks.py, which has its
 * format) goes into pc386/p4os/ the first time, and again when a newer one
 * comes. The folder is the app's: what was changed in those disks is put
 * back then, and one that was deleted is not, until a newer pack.
 *
 * It runs in the worker, before the PC goes on: 8 MB to write.
 */
#include "p3.h"

#include "aos_hal.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define PACK   "pc386_p4.pak"
#define FOLDER "p4os"
#define BLOCK  4096

static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

/* a name of the pack's own: letters, digits, one dot */
static bool plain(const char *n)
{
    if (!n[0] || n[0] == '.') return false;
    for (; *n; n++)
        if (!((*n | 32) >= 'a' && (*n | 32) <= 'z') && !(*n >= '0' && *n <= '9') && *n != '.') return false;
    return true;
}

static bool one(FILE *f, const char *dir, uint8_t *buf)
{
    uint8_t h[28], bits[128];
    if (fread(h, 1, sizeof h, f) != sizeof h) return false;
    char name[25], to[P3_PATH_MAX + 32], tmp[P3_PATH_MAX + 40];
    memcpy(name, h, 24);
    name[24] = 0;
    uint32_t size = rd32(h + 24), n = (size + BLOCK - 1) / BLOCK;
    if (!plain(name) || (n + 7) / 8 > sizeof bits || fread(bits, 1, (n + 7) / 8, f) != (n + 7) / 8) return false;
    snprintf(to, sizeof to, "%s/%s", dir, name);
    snprintf(tmp, sizeof tmp, "%s.part", to);
    FILE *o = fopen(tmp, "wb");
    if (!o) return false;
    bool ok = true;
    for (uint32_t i = 0; ok && i < n; i++) {
        size_t k = i + 1 == n ? size - i * BLOCK : BLOCK;
        if (bits[i >> 3] >> (i & 7) & 1) ok = fread(buf, 1, k, f) == k;
        else memset(buf, 0, k);
        if (ok) ok = fwrite(buf, 1, k, o) == k;
    }
    if (fclose(o) != 0) ok = false;
    if (ok) {
        remove(to);
        ok = rename(tmp, to) == 0;
    }
    if (!ok) remove(tmp);
    return ok;
}

void p3_pack_install(void)
{
    char p[P3_PATH_MAX], dir[P3_PATH_MAX], mark[P3_PATH_MAX + 16];
    const char *apps = aos_hal_path_apps();
    snprintf(p, sizeof p, "%s/%s", apps ? apps : ".", PACK);
    FILE *f = fopen(p, "rb");
    if (!f) return;
    uint8_t h[16];
    if (fread(h, 1, sizeof h, f) != sizeof h || memcmp(h, "P4PC3PK1", 8)) {
        fclose(f);
        return;
    }
    p3_media_path(FOLDER, dir, sizeof dir);
    snprintf(mark, sizeof mark, "%s/.stamp", dir);
    char want[12], have[12] = "";
    snprintf(want, sizeof want, "%08x", (unsigned)rd32(h + 12));
    FILE *m = fopen(mark, "r");
    if (m) {
        if (!fgets(have, sizeof have, m)) have[0] = 0;
        fclose(m);
    }
    if (strcmp(want, have)) {
        uint32_t t0 = (uint32_t)aos_hal_uptime_ms(), n = rd32(h + 8), i = 0;
        uint8_t *buf = p3_psram(BLOCK);
        bool ok = buf && (mkdir(dir, 0775) == 0 || errno == EEXIST);
        for (; ok && i < n; i++) ok = one(f, dir, buf);
        free(buf);
        if (ok && (m = fopen(mark, "w")) != NULL) {
            fputs(want, m);
            fclose(m);
        }
        aos_hal_log(P3_TAG, "the pack's disks: %u of %u in %s, %u ms", (unsigned)(ok ? n : i ? i - 1 : 0), (unsigned)n, dir,
                    (unsigned)((uint32_t)aos_hal_uptime_ms() - t0));
    }
    fclose(f);
}
