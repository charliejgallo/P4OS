/*
 * P4OS - ScummVM: the card.
 *
 *   /sdcard/scummvm/<game>/        a folder per game, as it came
 *   /sdcard/scummvm/.juegos.txt    what ScummVM named each folder, so the
 *                                  list shows without opening ScummVM
 *   /sdcard/scummvm/.paks.txt      the Store's packs already unpacked
 *   /sdcard/scummvm/sky.cpt...     the engines' data files, for games
 *                                  the person brought (sky.cpt...)
 *   /sdcard/data/scummvm/scummvm.ini   ScummVM's configuration: a target
 *                                  per game and its options
 *   /sdcard/data/scummvm/partidas/ the saved games
 *
 * The free games come from the Store as packs (apps/scummvm_<x>_p4.pak, in
 * parts past 8 MB): a zip without compression whose files are under the
 * game's folder. They are unpacked here once into /sdcard/scummvm, and the
 * pack stays where the Store left it (it knows it by its size).
 */
#include "svm.h"

#include "aos_hal.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
#include "esp_heap_caps.h"
#endif

void *svm_psram(size_t n)
{
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
    return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return malloc(n);
#endif
}

/* ---------------------------------------------------------------------------
 * Paths
 * ------------------------------------------------------------------------ */

static char s_root[SVM_PATH];
static char s_ini[SVM_PATH];

static void paths(void)
{
    if (s_root[0]) return;
    const char *sd = aos_hal_path_sd_root();
    const char *data = aos_hal_path_data();
#if defined(AOS_SIM) || defined(AOS_SIM_BUILTIN)
    /* ScummVM keeps the paths it is handed in its configuration: absolute
     * ones, so the simulator's working folder does not matter */
    char abs_sd[256], abs_data[256];
    if (sd && realpath(sd, abs_sd)) sd = abs_sd;
    if (data && realpath(data, abs_data)) data = abs_data;
#endif
    snprintf(s_root, sizeof s_root, "%s/scummvm", sd ? sd : "/sdcard");
    snprintf(s_ini, sizeof s_ini, "%s/scummvm/scummvm.ini", data ? data : "/sdcard/data");
}

const char *svm_root(void)
{
    paths();
    return s_root;
}

const char *svm_ini(void)
{
    paths();
    return s_ini;
}

static void mkdir_p(const char *path)
{
    char p[SVM_PATH];
    snprintf(p, sizeof p, "%s", path);
    for (char *s = p + 1; *s; s++) {
        if (*s == '/') {
            *s = 0;
            mkdir(p, 0755);
            *s = '/';
        }
    }
    mkdir(p, 0755);
}

void svm_folders_make(void)
{
    mkdir_p(svm_root());
    char d[SVM_PATH];
    snprintf(d, sizeof d, "%s", svm_ini());
    char *s = strrchr(d, '/');
    if (s) *s = 0;
    mkdir_p(d);
    char p[SVM_PATH + 16];
    snprintf(p, sizeof p, "%s/partidas", d);
    mkdir(p, 0755);

    /* a note for whoever opens the card on a computer */
    snprintf(p, sizeof p, "%s/LEEME.txt", svm_root());
    struct stat st;
    if (stat(p, &st) != 0) {
        FILE *f = fopen(p, "w");
        if (f) {
            fputs("ScummVM en P4OS\n\n"
                  "Cada juego va en una carpeta propia, con sus archivos tal como vienen:\n"
                  "  scummvm/monkey/   scummvm/sky/   scummvm/kq1/ ...\n\n"
                  "ScummVM reconoce el juego solo. Los archivos de datos de los motores\n"
                  "(sky.cpt, queen.tbl, lure.dat, drascula.dat) van en esta misma carpeta\n"
                  "o en la del juego. Los juegos libres se bajan de la Tienda.\n", f);
            fclose(f);
        }
    }
}

/* ---------------------------------------------------------------------------
 * The games: the folders and what ScummVM said of each
 * ------------------------------------------------------------------------ */

uint32_t svm_folder_stamp(const char *folder)
{
    char d[SVM_PATH];
    snprintf(d, sizeof d, "%s/%s", svm_root(), folder);
    DIR *dir = opendir(d);
    if (!dir) return 0;
    uint32_t h = 2166136261u, n = 0;
    struct dirent *e;
    while ((e = readdir(dir)) != NULL) {
        if (e->d_name[0] == '.') continue;
        char p[SVM_PATH + 260];
        snprintf(p, sizeof p, "%s/%s", d, e->d_name);
        struct stat st;
        uint32_t sz = stat(p, &st) == 0 ? (uint32_t)st.st_size : 0;
        /* the order readdir gives may change: a sum, not a chain */
        uint32_t x = 2166136261u;
        for (const char *c = e->d_name; *c; c++) x = (x ^ (uint8_t)(*c | 0x20)) * 16777619u;
        h += x ^ (sz * 2654435761u);
        n++;
    }
    closedir(dir);
    return n ? (h ^ (n << 24)) | 1 : 0;
}

static void games_add(svm_games_t *g, const svm_game_t *x)
{
    if (g->n == g->cap) {
        int cap = g->cap ? g->cap * 2 : 32;
        svm_game_t *v = realloc(g->v, sizeof *v * (size_t)cap);
        if (!v) return;
        g->v = v;
        g->cap = cap;
    }
    g->v[g->n++] = *x;
}

static void cache_path(char *out, size_t n)
{
    snprintf(out, n, "%s/.juegos.txt", svm_root());
}

/* one line a game: folder|stamp|target|engine|lang|last|description */
static void cache_read(svm_games_t *c)
{
    char p[SVM_PATH];
    cache_path(p, sizeof p);
    FILE *f = fopen(p, "r");
    if (!f) return;
    char line[400];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        char *fld[7] = { 0 };
        int k = 0;
        char *s = line;
        fld[k++] = s;
        while (*s && k < 7) {
            if (*s == '|') {
                *s = 0;
                fld[k++] = s + 1;
            }
            s++;
        }
        if (k < 7) continue;
        svm_game_t x;
        memset(&x, 0, sizeof x);
        snprintf(x.folder, sizeof x.folder, "%s", fld[0]);
        x.stamp = (uint32_t)strtoul(fld[1], NULL, 10);
        snprintf(x.target, sizeof x.target, "%s", fld[2]);
        snprintf(x.engine, sizeof x.engine, "%s", fld[3]);
        snprintf(x.lang, sizeof x.lang, "%s", fld[4]);
        x.last = (uint32_t)strtoul(fld[5], NULL, 10);
        snprintf(x.desc, sizeof x.desc, "%s", fld[6]);
        games_add(c, &x);
    }
    fclose(f);
}

void svm_games_save(const svm_games_t *g)
{
    char p[SVM_PATH], tmp[SVM_PATH + 8];
    cache_path(p, sizeof p);
    snprintf(tmp, sizeof tmp, "%s.tmp", p);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    for (int i = 0; i < g->n; i++) {
        const svm_game_t *x = &g->v[i];
        fprintf(f, "%s|%u|%s|%s|%s|%u|%s\n", x->folder, (unsigned)x->stamp, x->target, x->engine,
                x->lang, (unsigned)x->last, x->desc);
    }
    fclose(f);
    remove(p);
    rename(tmp, p);
}

void svm_games_scan(svm_games_t *g)
{
    svm_games_t cache = { 0 };
    cache_read(&cache);
    g->n = 0;
    DIR *dir = opendir(svm_root());
    if (dir) {
        struct dirent *e;
        while ((e = readdir(dir)) != NULL) {
            if (e->d_name[0] == '.') continue;
            if (strlen(e->d_name) >= sizeof g->v[0].folder) continue;
            char p[SVM_PATH + 260];
            snprintf(p, sizeof p, "%s/%s", svm_root(), e->d_name);
            struct stat st;
            if (stat(p, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
            svm_game_t x;
            memset(&x, 0, sizeof x);
            snprintf(x.folder, sizeof x.folder, "%.63s", e->d_name);
            x.stamp = svm_folder_stamp(x.folder);
            for (int i = 0; i < cache.n; i++) {
                if (strcmp(cache.v[i].folder, x.folder)) continue;
                x.last = cache.v[i].last;
                if (cache.v[i].stamp == x.stamp) x = cache.v[i];
                break;
            }
            if (!x.desc[0]) snprintf(x.desc, sizeof x.desc, "%s", x.folder);
            games_add(g, &x);
        }
        closedir(dir);
    }
    svm_games_free(&cache);
}

void svm_games_free(svm_games_t *g)
{
    free(g->v);
    g->v = NULL;
    g->n = g->cap = 0;
}

/* ---------------------------------------------------------------------------
 * Settings
 * ------------------------------------------------------------------------ */

svm_settings_t svm_set;

static int pref(const char *k, int def)
{
    int32_t v;
    return aos_hal_pref_get_i32(k, &v) ? (int)v : def;
}

void svm_settings_load(void)
{
    svm_set.kb = pref("svm_kb", SVM_KB_ASK);
    svm_set.ptr = pref("svm_ptr", SVM_PTR_DIRECT);
    svm_set.scale = pref("svm_scale", SVM_SCALE_FILL);
    svm_set.smooth = pref("svm_smooth", 0) != 0;
    svm_set.aspect = pref("svm_aspect", 1) != 0;
    svm_set.subs = pref("svm_subs", 1) != 0;
    svm_set.speech = pref("svm_speech", 1) != 0;
    svm_set.music = pref("svm_music", 0);
    svm_set.volume = pref("svm_vol", 8);
    svm_set.speed = pref("svm_speed", 5);
}

void svm_settings_save(void)
{
    aos_hal_pref_set_i32("svm_kb", svm_set.kb);
    aos_hal_pref_set_i32("svm_ptr", svm_set.ptr);
    aos_hal_pref_set_i32("svm_scale", svm_set.scale);
    aos_hal_pref_set_i32("svm_smooth", svm_set.smooth);
    aos_hal_pref_set_i32("svm_aspect", svm_set.aspect);
    aos_hal_pref_set_i32("svm_subs", svm_set.subs);
    aos_hal_pref_set_i32("svm_speech", svm_set.speech);
    aos_hal_pref_set_i32("svm_music", svm_set.music);
    aos_hal_pref_set_i32("svm_vol", svm_set.volume);
    aos_hal_pref_set_i32("svm_speed", svm_set.speed);
}

/* ---------------------------------------------------------------------------
 * The Store's packs
 * ------------------------------------------------------------------------ */

#define PAK_PREFIX "scummvm_"
#define PAK_SUFFIX "_p4.pak"
#define PAK_PARTS  32

/* A pack and its parts read as one file */
typedef struct {
    FILE    *f[PAK_PARTS];
    uint32_t start[PAK_PARTS + 1];
    int      n;
    int      cur;
} pak_t;

static void pak_close(pak_t *p)
{
    for (int i = 0; i < p->n; i++)
        if (p->f[i]) fclose(p->f[i]);
    p->n = 0;
}

static bool pak_open(pak_t *p, const char *name)
{
    memset(p, 0, sizeof *p);
    uint32_t total = 0;
    for (int i = 0; i < PAK_PARTS; i++) {
        char path[SVM_PATH];
        if (i == 0) snprintf(path, sizeof path, "%s/%s", aos_hal_path_apps(), name);
        else snprintf(path, sizeof path, "%s/%s.%d", aos_hal_path_apps(), name, i);
        FILE *f = fopen(path, "rb");
        if (!f) break;
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        p->f[p->n] = f;
        p->start[p->n] = total;
        total += (uint32_t)sz;
        p->n++;
    }
    p->start[p->n] = total;
    return p->n > 0;
}

static uint32_t pak_size(const pak_t *p)
{
    return p->start[p->n];
}

static bool pak_read(pak_t *p, uint32_t off, void *buf, uint32_t len)
{
    uint8_t *d = buf;
    while (len) {
        int i = 0;
        while (i < p->n - 1 && off >= p->start[i + 1]) i++;
        if (off >= p->start[p->n]) return false;
        uint32_t in = off - p->start[i];
        uint32_t avail = p->start[i + 1] - off;
        uint32_t k = len < avail ? len : avail;
        if (fseek(p->f[i], (long)in, SEEK_SET) != 0) return false;
        if (fread(d, 1, k, p->f[i]) != k) return false;
        d += k;
        off += k;
        len -= k;
    }
    return true;
}

static uint16_t rd16(const uint8_t *b) { return (uint16_t)(b[0] | b[1] << 8); }
static uint32_t rd32(const uint8_t *b) { return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24; }

static void paks_done_path(char *out, size_t n)
{
    snprintf(out, n, "%s/.paks.txt", svm_root());
}

static bool pak_is_done(const char *name, uint32_t size)
{
    char p[SVM_PATH];
    paks_done_path(p, sizeof p);
    FILE *f = fopen(p, "r");
    if (!f) return false;
    char line[160];
    bool done = false;
    while (!done && fgets(line, sizeof line, f)) {
        char n[120];
        unsigned s = 0;
        if (sscanf(line, "%119s %u", n, &s) == 2 && !strcmp(n, name) && s == size) done = true;
    }
    fclose(f);
    return done;
}

static void pak_mark_done(const char *name, uint32_t size)
{
    char p[SVM_PATH];
    paks_done_path(p, sizeof p);
    FILE *f = fopen(p, "a");
    if (!f) return;
    fprintf(f, "%s %u\n", name, (unsigned)size);
    fclose(f);
}

bool svm_pak_next(char *name, size_t len)
{
    DIR *dir = opendir(aos_hal_path_apps());
    if (!dir) return false;
    bool found = false;
    struct dirent *e;
    size_t pl = strlen(PAK_PREFIX), sl = strlen(PAK_SUFFIX);
    while (!found && (e = readdir(dir)) != NULL) {
        size_t l = strlen(e->d_name);
        if (l <= pl + sl || strncmp(e->d_name, PAK_PREFIX, pl) || strcmp(e->d_name + l - sl, PAK_SUFFIX)) continue;
        pak_t p;
        if (!pak_open(&p, e->d_name)) continue;
        uint32_t size = pak_size(&p);
        pak_close(&p);
        if (pak_is_done(e->d_name, size)) continue;
        snprintf(name, len, "%s", e->d_name);
        found = true;
    }
    closedir(dir);
    return found;
}

volatile int svm_pak_progress;     /* 0..100 while unpacking */

bool svm_pak_unpack(const char *name, char *err, size_t errlen)
{
    pak_t p;
    svm_pak_progress = 0;
    if (!pak_open(&p, name)) {
        snprintf(err, errlen, "no se pudo abrir %s", name);
        return false;
    }
    uint32_t size = pak_size(&p);
    bool ok = false;
    uint8_t *buf = svm_psram(64 * 1024);
    /* the end of central directory: in the last 64 KB + 22 bytes */
    uint32_t tail = size < 65557 ? size : 65557;
    uint32_t cd = 0, cd_n = 0;
    if (!buf || !pak_read(&p, size - tail, buf, tail)) {
        snprintf(err, errlen, "%s: no se pudo leer", name);
        goto out;
    }
    for (int i = (int)tail - 22; i >= 0; i--) {
        if (rd32(buf + i) == 0x06054b50) {
            cd_n = rd16(buf + i + 10);
            cd = rd32(buf + i + 16);
            break;
        }
    }
    if (!cd_n) {
        snprintf(err, errlen, "%s: no es un zip", name);
        goto out;
    }
    uint32_t total = 0, done = 0;
    for (int pass = 0; pass < 2; pass++) {
        uint32_t off = cd;
        for (uint32_t k = 0; k < cd_n; k++) {
            uint8_t h[46];
            if (!pak_read(&p, off, h, 46) || rd32(h) != 0x02014b50) {
                snprintf(err, errlen, "%s: directorio roto", name);
                goto out;
            }
            uint16_t method = rd16(h + 10);
            uint32_t csize = rd32(h + 20);
            uint16_t nlen = rd16(h + 28), xlen = rd16(h + 30), clen = rd16(h + 32);
            uint32_t loc = rd32(h + 42);
            char fname[200];
            uint16_t nl = nlen < sizeof fname - 1 ? nlen : (uint16_t)(sizeof fname - 1);
            if (!pak_read(&p, off + 46, fname, nl)) goto out;
            fname[nl] = 0;
            off += 46u + nlen + xlen + clen;
            if (pass == 0) {
                total += csize;
                continue;
            }
            /* nothing outside the games' folder */
            if (strstr(fname, "..") || fname[0] == '/') continue;
            char path[SVM_PATH + 200];
            snprintf(path, sizeof path, "%s/%s", svm_root(), fname);
            size_t pl = strlen(path);
            if (pl && path[pl - 1] == '/') {
                mkdir_p(path);
                continue;
            }
            if (method != 0) {
                snprintf(err, errlen, "%s: %s viene comprimido", name, fname);
                goto out;
            }
            char *sl = strrchr(path, '/');
            if (sl) {
                *sl = 0;
                mkdir_p(path);
                *sl = '/';
            }
            uint8_t lh[30];
            if (!pak_read(&p, loc, lh, 30) || rd32(lh) != 0x04034b50) {
                snprintf(err, errlen, "%s: %s roto", name, fname);
                goto out;
            }
            uint32_t data = loc + 30 + rd16(lh + 26) + rd16(lh + 28);
            FILE *f = fopen(path, "wb");
            if (!f) {
                snprintf(err, errlen, "no se pudo escribir %s", fname);
                goto out;
            }
            uint32_t left = csize;
            while (left) {
                uint32_t k2 = left < 65536 ? left : 65536;
                if (!pak_read(&p, data, buf, k2) || fwrite(buf, 1, k2, f) != k2) {
                    fclose(f);
                    snprintf(err, errlen, "%s: falló la copia de %s", name, fname);
                    goto out;
                }
                data += k2;
                left -= k2;
                done += k2;
                if (total) svm_pak_progress = (int)((uint64_t)done * 100 / total);
            }
            fclose(f);
        }
    }
    pak_mark_done(name, size);
    ok = true;
    aos_hal_log(SVM_TAG, "unpacked %s: %u files, %u bytes", name, (unsigned)cd_n, (unsigned)total);
out:
    free(buf);
    pak_close(&p);
    svm_pak_progress = 100;
    return ok;
}
