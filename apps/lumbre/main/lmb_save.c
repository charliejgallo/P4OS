/*
 * LUMBRE - what is kept
 *
 * The run: the whole lmb_game_t, as it is, in <data>/lumbre_run.sav,
 * written when the app closes or goes to the title and when a floor
 * begins; deleted when the run ends (death is for good). A file of
 * another version is ignored.
 *
 * The camp (preferences, "lmb_*"): embers to spend, the heroes unlocked,
 * the three upgrades, the records and the daily run's best score.
 */
#include "lmb.h"

#include "aos_hal.h"

#include <stdio.h>
#include <string.h>

#define MAGIC 0x424D554Cu   /* "LUMB" */

static void run_path(char *p, size_t n)
{
    snprintf(p, n, "%s/lumbre_run.sav", aos_hal_path_data());
}

bool lmb_save_run(lmb_app_t *a)
{
    if (!a->g || a->g->state || a->screen != SCR_GAME) return false;
    char path[160];
    run_path(path, sizeof path);
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    uint32_t h[3] = { MAGIC, LMB_SAVE_VER, (uint32_t)sizeof(lmb_game_t) };
    bool ok = fwrite(h, sizeof h, 1, f) == 1 && fwrite(a->g, sizeof(lmb_game_t), 1, f) == 1;
    fclose(f);
    if (ok) a->have_run = true;
    return ok;
}

bool lmb_load_run(lmb_app_t *a)
{
    char path[160];
    run_path(path, sizeof path);
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    uint32_t h[3] = { 0 };
    bool ok = fread(h, sizeof h, 1, f) == 1 && h[0] == MAGIC && h[1] == LMB_SAVE_VER && h[2] == sizeof(lmb_game_t);
    if (ok) ok = fread(a->g, sizeof(lmb_game_t), 1, f) == 1;
    fclose(f);
    if (!ok) {
        a->have_run = false;
        return false;
    }
    a->g->ne = lmb_clampi(a->g->ne, 1, LMB_MAXENT);
    a->g->nfi = lmb_clampi(a->g->nfi, 0, LMB_MAXFI);
    return true;
}

void lmb_delete_run(void)
{
    char path[160];
    run_path(path, sizeof path);
    remove(path);
}

void lmb_meta_load(lmb_app_t *a)
{
    int32_t v = 0;
    a->shards = 0;
    a->unlocked = (1 << CL_GUARD) | (1 << CL_WITCH);
    a->sound = true;
    if (aos_hal_pref_get_i32("lmb_shards", &v)) a->shards = (uint16_t)lmb_clampi(v, 0, 60000);
    if (aos_hal_pref_get_i32("lmb_unlock", &v)) a->unlocked = (uint8_t)(v | (1 << CL_GUARD) | (1 << CL_WITCH));
    if (aos_hal_pref_get_i32("lmb_perks", &v)) {
        a->perk_hp = (uint8_t)lmb_clampi(v & 3, 0, 3);
        a->perk_em = (uint8_t)lmb_clampi((v >> 2) & 3, 0, 3);
        a->perk_bag = (uint8_t)lmb_clampi((v >> 4) & 3, 0, 3);
    }
    if (aos_hal_pref_get_i32("lmb_best", &v)) {
        a->best_depth = (uint8_t)(v & 255);
        a->wins = (uint8_t)((v >> 8) & 255);
        a->runs = (uint16_t)((uint32_t)v >> 16);
    }
    if (aos_hal_pref_get_i32("lmb_daily", &v)) a->daily_date = (uint32_t)v;
    if (aos_hal_pref_get_i32("lmb_dbest", &v)) a->daily_best = (uint32_t)v;
    if (aos_hal_pref_get_i32("lmb_snd", &v)) a->sound = v != 0;
    /* a run waiting on the card? */
    char path[160];
    run_path(path, sizeof path);
    FILE *f = fopen(path, "rb");
    a->have_run = f != NULL;
    if (f) fclose(f);
}

void lmb_meta_save(lmb_app_t *a)
{
    aos_hal_pref_set_i32("lmb_shards", a->shards);
    aos_hal_pref_set_i32("lmb_unlock", a->unlocked);
    aos_hal_pref_set_i32("lmb_perks", a->perk_hp | (a->perk_em << 2) | (a->perk_bag << 4));
    aos_hal_pref_set_i32("lmb_best", (int32_t)(a->best_depth | (a->wins << 8) | ((uint32_t)a->runs << 16)));
    aos_hal_pref_set_i32("lmb_daily", (int32_t)a->daily_date);
    aos_hal_pref_set_i32("lmb_dbest", (int32_t)a->daily_best);
    aos_hal_pref_set_i32("lmb_snd", a->sound ? 1 : 0);
}
