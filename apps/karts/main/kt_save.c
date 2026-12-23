/*
 * KARTS - what is kept (see kt_save.h)
 */
#include "kt_save.h"

#include "aos_hal.h"

#include <stdio.h>
#include <string.h>

#define MAGIC 0x314B4C4Du           /* "MLK1" */

typedef struct {
    uint32_t magic, size, sum;
} head_t;

static uint32_t sum_of(const void *p, size_t n)
{
    const uint8_t *b = p;
    uint32_t h = 2166136261u;
    while (n--) h = (h ^ *b++) * 16777619u;
    return h;
}

static bool get(const char *name, void *p, size_t n)
{
    char path[160];
    head_t h;
    snprintf(path, sizeof path, "%s/%s", aos_hal_path_data(), name);
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    bool ok = fread(&h, sizeof h, 1, f) == 1 && h.magic == MAGIC && h.size == n && fread(p, n, 1, f) == 1 && h.sum == sum_of(p, n);
    fclose(f);
    if (!ok) aos_hal_log("karts", "%s is not good: not used", name);
    return ok;
}

/* beside the old one and then in its place: a cut leaves one or the other */
static bool put(const char *name, const void *p, size_t n)
{
    char path[160], tmp[168];
    head_t h = { MAGIC, (uint32_t)n, sum_of(p, n) };
    snprintf(path, sizeof path, "%s/%s", aos_hal_path_data(), name);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    bool ok = f && fwrite(&h, sizeof h, 1, f) == 1 && fwrite(p, n, 1, f) == 1;
    if (f && fclose(f)) ok = false;
    if (ok && rename(tmp, path)) {
        /* where a file cannot take another's place */
        remove(path);
        ok = rename(tmp, path) == 0;
    }
    if (!ok) {
        remove(tmp);
        aos_hal_log("karts", "%s could not be written", name);
    }
    return ok;
}

static bool time_ok(float t)
{
    return t >= 0 && t < 36000;         /* false for what is not a number, too */
}

void kts_load(kt_save_t *s)
{
    if (!get("karts.sav", s, sizeof *s)) memset(s, 0, sizeof *s), s->diff = KD_NORMAL, s->who[1] = KC_TOMMY;
    for (int i = 0; i < KW_WORLDS; i++) {
        if (!time_ok(s->lap[i])) s->lap[i] = 0;
        if (!time_ok(s->total[i])) s->total[i] = 0;
        if (s->lap_who[i] >= KC_COUNT) s->lap_who[i] = 0;
        if (s->total_who[i] >= KC_COUNT) s->total_who[i] = 0;
    }
    for (int i = 0; i < KD_COUNT; i++)
        if (s->cup[i] > KS_GOLD) s->cup[i] = 0;
    for (int i = 0; i < 2; i++)
        if (s->who[i] >= KC_COUNT) s->who[i] = 0;
    if (s->diff >= KD_COUNT) s->diff = KD_NORMAL;
    if (s->world >= KW_WORLDS) s->world = 0;
}

bool kts_store(const kt_save_t *s)
{
    return put("karts.sav", s, sizeof *s);
}

static void ghost_name(char *b, size_t n, int world)
{
    snprintf(b, n, "karts_run%d.bin", world);
}

bool kts_ghost_load(int world, kg_ghost_t *g)
{
    char b[32];
    ghost_name(b, sizeof b, world);
    if (get(b, g, sizeof *g) && g->n > 1 && g->n < KG_GHOST && g->who >= 0 && g->who < KC_COUNT && time_ok(g->total)) return true;
    g->n = 0;
    return false;
}

bool kts_ghost_store(int world, const kg_ghost_t *g)
{
    char b[32];
    ghost_name(b, sizeof b, world);
    return put(b, g, sizeof *g);
}
