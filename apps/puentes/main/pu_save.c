/*
 * PUENTES - progress and the bridges, on the card
 *
 * <data>/puentes.sav holds the best cost and the stars of every level and
 * the settings; <data>/puentes/NN.br the last bridge built on level NN, so
 * it is there when the level is opened again.
 */
#include "pu_app.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>

#define SAVE_MAGIC  0x50554531u     /* "PUE1" */
#define DES_MAGIC   0x50554232u

static void path(char *out, size_t n, const char *name)
{
    snprintf(out, n, "%s/%s", aos_hal_path_data(), name);
}

void pus_load(pu_save_t *s)
{
    memset(s, 0, sizeof *s);
    s->magic = SAVE_MAGIC;
    s->sound = 1;
    s->stress = 1;
    char p[160];
    path(p, sizeof p, "puentes.sav");
    FILE *f = fopen(p, "rb");
    if (!f) return;
    pu_save_t t;
    if (fread(&t, 1, sizeof t, f) == sizeof t && t.magic == SAVE_MAGIC) *s = t;
    fclose(f);
}

void pus_store(const pu_save_t *s)
{
    char p[160], q[168];
    path(p, sizeof p, "puentes.sav");
    snprintf(q, sizeof q, "%s.tmp", p);
    FILE *f = fopen(q, "wb");
    if (!f) return;
    bool ok = fwrite(s, 1, sizeof *s, f) == sizeof *s;
    fclose(f);
    if (ok) {
        remove(p);
        rename(q, p);
    }
}

typedef struct {
    uint32_t magic;
    uint16_t nn, nb, nanch, pad;
} des_head_t;

bool pus_design_load(int level, pu_design_t *d, const pu_terrain_t *t)
{
    char p[176], name[32];
    snprintf(name, sizeof name, "puentes/%02d.br", level);
    path(p, sizeof p, name);
    FILE *f = fopen(p, "rb");
    if (!f) return false;
    des_head_t h;
    bool ok = fread(&h, 1, sizeof h, f) == sizeof h && h.magic == DES_MAGIC && h.nn <= PU_DES_NODES &&
              h.nb <= PU_DES_BEAMS && h.nanch == t->nanch;
    pu_design_t tmp;
    pu_design_init(&tmp, t);
    if (ok) {
        tmp.nn = h.nn;
        tmp.nb = h.nb;
        ok = fread(tmp.gx, sizeof(int16_t), h.nn, f) == h.nn && fread(tmp.gy, sizeof(int16_t), h.nn, f) == h.nn &&
             fread(tmp.ba, sizeof(uint16_t), h.nb, f) == h.nb && fread(tmp.bb, sizeof(uint16_t), h.nb, f) == h.nb &&
             fread(tmp.bm, 1, h.nb, f) == h.nb;
    }
    fclose(f);
    if (!ok) return false;
    /* the anchors must be the level's, the beams within the joints */
    for (int i = 0; i < t->nanch; i++) {
        if (tmp.gx[i] != t->ax[i] || tmp.gy[i] != t->ay[i]) return false;
    }
    for (int i = 0; i < tmp.nb; i++) {
        if (tmp.ba[i] >= tmp.nn || tmp.bb[i] >= tmp.nn || tmp.bm[i] >= PU_MATS) return false;
    }
    *d = tmp;
    return true;
}

void pus_design_store(int level, const pu_design_t *d)
{
    char dir[160], p[176], name[32];
    path(dir, sizeof dir, "puentes");
    mkdir(dir, 0777);
    snprintf(name, sizeof name, "puentes/%02d.br", level);
    path(p, sizeof p, name);
    FILE *f = fopen(p, "wb");
    if (!f) return;
    des_head_t h = { DES_MAGIC, (uint16_t)d->nn, (uint16_t)d->nb, (uint16_t)d->nanch, 0 };
    fwrite(&h, 1, sizeof h, f);
    fwrite(d->gx, sizeof(int16_t), (size_t)d->nn, f);
    fwrite(d->gy, sizeof(int16_t), (size_t)d->nn, f);
    fwrite(d->ba, sizeof(uint16_t), (size_t)d->nb, f);
    fwrite(d->bb, sizeof(uint16_t), (size_t)d->nb, f);
    fwrite(d->bm, 1, (size_t)d->nb, f);
    fclose(f);
}

bool pus_unlocked(const pu_save_t *s, int level)
{
#ifdef AOS_SIM_BUILTIN
    if (getenv("PU_ALL")) return true;
#endif
    if (level <= 0) return true;
    if (s->best[level - 1] > 0) return true;
    /* the first of a place opens with four of the one before */
    if (level % PU_PER_WORLD == 0) {
        int w = level / PU_PER_WORLD - 1, n = 0;
        for (int i = 0; i < PU_PER_WORLD; i++) n += s->best[w * PU_PER_WORLD + i] > 0;
        return n >= 4;
    }
    return false;
}
