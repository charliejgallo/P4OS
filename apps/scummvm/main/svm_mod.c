/*
 * P4OS - ScummVM: the modules.
 *
 * On the board ScummVM is in the card's apps/scummvm/: detect.so names the
 * games (every engine's detection, a megabyte), and each engine is a module
 * of its own with ScummVM's common code inside (scumm.so, sci.so, sky.so...)
 * since a module resolves its symbols against the firmware's table only.
 * One is open at a time: a game costs the memory of its engine only.
 *
 * In the simulator ScummVM is linked into the app (sim.cmake) and the one
 * table runs every engine.
 *
 * The app lends the modules its locks: the firmware cannot free one, so
 * the locks ScummVM lets go come back to a pool here and serve the next
 * game.
 */
#include "svm.h"

#include "aos_hal.h"
#include "aos_i18n.h"

#include <stdio.h>
#include <string.h>

#if defined(AOS_SIM) || defined(AOS_SIM_BUILTIN)
const svm_api_t *svm_module_api(void);
#endif

/* ---- what the app lends ---- */

#define POOL_MAX 256
static void *s_pool[POOL_MAX];
static int s_npool;

static void *host_mutex_get(void)
{
    if (s_npool) return s_pool[--s_npool];
    return aos_hal_mutex_create();
}

static void host_mutex_put(void *m)
{
    if (m && s_npool < POOL_MAX) s_pool[s_npool++] = m;
}

static void host_log(const char *line)
{
    aos_hal_log(SVM_TAG, "%s", line);
}

static const svm_host_t HOST = { host_mutex_get, host_mutex_put, host_log };

const svm_host_t *svm_mod_host(void)
{
    return &HOST;
}

void svm_mod_pool_free(void)
{
    /* the firmware has no way to free a lock: they stay for the next time
     * the app opens (the pool is the app's, and so is the leak) */
}

/* ---- opening ---- */

static const svm_api_t *s_api;
static char s_name[24];
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
static aos_module_t *s_mod;
#endif

void svm_mod_close(void)
{
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
    if (s_mod) aos_hal_module_close(s_mod);
    s_mod = NULL;
#endif
    s_api = NULL;
    s_name[0] = 0;
}

const svm_api_t *svm_mod_open(const char *engine, char *err, size_t errlen)
{
    if (err && errlen) err[0] = 0;
    if (s_api && !strcmp(s_name, engine)) return s_api;
    svm_mod_close();
#if defined(AOS_SIM) || defined(AOS_SIM_BUILTIN)
    s_api = svm_module_api();
#else
    char path[SVM_PATH];
    snprintf(path, sizeof path, "%s/scummvm/%s.so", aos_hal_path_apps(), engine);
    uint32_t t0 = (uint32_t)aos_hal_uptime_ms();
    s_mod = aos_hal_module_open(path, err, errlen);
    if (!s_mod) return NULL;
    svm_module_api_fn fn = (svm_module_api_fn)aos_hal_module_sym(s_mod, "svm_module_api");
    s_api = fn ? fn() : NULL;
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log(SVM_TAG, "module %s open in %u ms | internal %u B, psram %u B", engine,
                (unsigned)((uint32_t)aos_hal_uptime_ms() - t0), (unsigned)hi, (unsigned)hp);
#endif
    if (!s_api || s_api->abi != SVM_ABI) {
        if (err) snprintf(err, errlen, "%s.so: %s", engine, s_api ? "otra versión" : "sin svm_module_api");
        svm_mod_close();
        return NULL;
    }
    snprintf(s_name, sizeof s_name, "%s", engine);
    s_api->init(&HOST);
    return s_api;
}

bool svm_mod_detect(const char *folder, svm_game_t *g)
{
    char err[160];
    const svm_api_t *api = svm_mod_open("detect", err, sizeof err);
    if (!api) {
        aos_hal_log(SVM_TAG, "no detection: %s", err);
        return false;
    }
    char dir[SVM_PATH];
    snprintf(dir, sizeof dir, "%s/%s", svm_root(), folder);
    svm_found_t f;
    uint32_t t0 = (uint32_t)aos_hal_uptime_ms();
    int n = api->detect(svm_ini(), dir, aos_i18n_current(), &f, 1);
    aos_hal_log(SVM_TAG, "detect %s: %d (%u ms)%s%s", folder, n, (unsigned)((uint32_t)aos_hal_uptime_ms() - t0),
                n ? " " : "", n ? f.desc : "");
    api->shutdown(0);
    if (n <= 0) return false;
    snprintf(g->target, sizeof g->target, "%s", f.target);
    snprintf(g->engine, sizeof g->engine, "%s", f.engine);
    snprintf(g->desc, sizeof g->desc, "%s", f.desc);
    snprintf(g->lang, sizeof g->lang, "%s", f.lang);
    return true;
}
