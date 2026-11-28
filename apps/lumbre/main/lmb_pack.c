/*
 * LUMBRE - the art, read once from lumbre_p4.pak into PSRAM
 *
 * The pack is made by tools/pack.py (its header says the format): sets of
 * frames by name. The whole file is read into one PSRAM block (2.5 MB) and
 * the sets are used in place; a name is looked up once and cached by the
 * caller.
 */
#include "lmb.h"

#include "aos_hal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
#include "esp_heap_caps.h"
#endif

void *lmb_alloc(size_t n)
{
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
    void *p = heap_caps_malloc(n ? n : 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    void *p = malloc(n ? n : 1);
#endif
    if (p) memset(p, 0, n);
    return p;
}

void lmb_free(void *p)
{
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
    heap_caps_free(p);
#else
    free(p);
#endif
}

typedef struct {
    char name[24];
    uint32_t off, size;
} dir_t;

static struct {
    uint8_t *data;
    uint32_t size;
    int n;
    const dir_t *dir;
} P;

bool lmb_pack_ok(void)
{
    return P.data != NULL;
}

bool lmb_pack_load(void)
{
    if (P.data) return true;
    char path[160];
    snprintf(path, sizeof path, "%s/lumbre_p4.pak", aos_hal_path_apps());
    FILE *f = fopen(path, "rb");
    if (!f) {
        aos_hal_log(LMB_TAG, "no pack at %s", path);
        return false;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 16 || sz > 16 * 1024 * 1024) {
        fclose(f);
        return false;
    }
    uint8_t *d = (uint8_t *)lmb_alloc((size_t)sz);
    if (!d) {
        fclose(f);
        aos_hal_log(LMB_TAG, "no memory for the pack (%ld)", sz);
        return false;
    }
    size_t got = 0;
    while (got < (size_t)sz) {
        size_t k = fread(d + got, 1, (size_t)sz - got, f);
        if (!k) break;
        got += k;
    }
    fclose(f);
    if (got != (size_t)sz || memcmp(d, "LUMB", 4) != 0) {
        aos_hal_log(LMB_TAG, "bad pack");
        lmb_free(d);
        return false;
    }
    uint16_t ver, cnt;
    memcpy(&ver, d + 4, 2);
    memcpy(&cnt, d + 6, 2);
    if (ver != 1 || 8u + cnt * 32u > (uint32_t)sz) {
        aos_hal_log(LMB_TAG, "pack version %u not known", ver);
        lmb_free(d);
        return false;
    }
    P.data = d;
    P.size = (uint32_t)sz;
    P.n = cnt;
    P.dir = (const dir_t *)(d + 8);
    aos_hal_log(LMB_TAG, "pack: %d sets, %ld KB", cnt, sz / 1024);
    return true;
}

void lmb_pack_free(void)
{
    lmb_free(P.data);
    memset(&P, 0, sizeof P);
}

const lmb_set_t *lmb_set(const char *name)
{
    if (!P.data) return NULL;
    for (int i = 0; i < P.n; i++) {
        if (strncmp(P.dir[i].name, name, 24) == 0) {
            if (P.dir[i].off + P.dir[i].size > P.size) return NULL;
            return (const lmb_set_t *)(P.data + P.dir[i].off);
        }
    }
    return NULL;
}
