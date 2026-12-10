/*
 * P4OS - Amiga: the card.
 *
 *   /sdcard/amiga/
 *       *.adf *.adz *.zip      the disks (also one folder down: a folder per
 *                              game, with its disks and a picture beside them)
 *       bios/                  the Kickstarts, which the user brings (any
 *                              names: they are told apart by what is in
 *                              them), or AROS's two free halves
 *       ajustes.txt            the settings for everything
 *       recientes.txt          the order they were last played in
 *       .cfg/<key>.txt         a disk's own settings
 *       .save/<key>.adf        the disk the Amiga reads and writes: a copy
 *                              of the card's own (or of what its zip or .adz
 *                              holds), made the first time; the original is
 *                              never written
 *       .save/<key>.st         where it was left (the machine's state)
 *
 * A zip may hold several disks (a game's disk 1, 2, 3): the first goes in
 * DF0:, the others are offered by the menu for DF0: and DF1:.
 */
#include "am.h"
#include "../core/amiga/include/amiga.h"

#include "aos_hal.h"
#include "aos_i18n.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

static char s_root[96];

const char *am_root(void)
{
    if (!s_root[0]) {
        const char *sd = aos_hal_path_sd_root();
        snprintf(s_root, sizeof s_root, "%s/amiga", sd ? sd : ".");
    }
    return s_root;
}

static void mk(const char *sub)
{
    char p[AM_PATH_MAX];
    snprintf(p, sizeof p, "%s%s%s", am_root(), sub ? "/" : "", sub ? sub : "");
    if (mkdir(p, 0775) != 0 && errno != EEXIST) aos_hal_log(AM_TAG, "cannot make %s", p);
}

void am_folders_make(void)
{
    mk(NULL);
    mk("bios");
    mk(".cfg");
    mk(".save");
}

/* ---------------------------------------------------------------------------
 * Small helpers
 * ------------------------------------------------------------------------ */

static bool ends_with(const char *s, const char *ext)
{
    size_t n = strlen(s), e = strlen(ext);
    return n > e && !strcasecmp(s + n - e, ext);
}

static void make_key(const char *rel, char *out, size_t n)
{
    size_t j = 0;
    const char *dot = strrchr(rel, '.');
    for (const char *p = rel; *p && (!dot || p < dot) && j + 1 < n; p++) {
        char c = *p;
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
        out[j++] = ok ? c : '_';
    }
    out[j] = 0;
}

static void base_title(const char *name, char *out, size_t n)
{
    const char *b = strrchr(name, '/');
    b = b ? b + 1 : name;
    size_t l = strlen(b);
    if (l >= n) l = n - 1;
    memcpy(out, b, l);
    out[l] = 0;
    char *dot = strrchr(out, '.');
    if (dot && dot != out) *dot = 0;
}

uint8_t *am_read_file(const char *path, uint32_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *p = n >= 0 ? am_psram((size_t)n + 1) : NULL;
    if (p && fread(p, 1, (size_t)n, f) != (size_t)n) {
        free(p);
        p = NULL;
    }
    fclose(f);
    if (p) *len = (uint32_t)n;
    return p;
}

bool am_write_file(const char *path, const void *data, size_t n)
{
    char tmp[AM_PATH_MAX + 8];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return false;
    bool ok = fwrite(data, 1, n, f) == n;
    ok &= fclose(f) == 0;
    if (!ok) {
        remove(tmp);
        return false;
    }
    remove(path);
    return rename(tmp, path) == 0;
}

static bool copy_file(const char *from, const char *to)
{
    FILE *f = fopen(from, "rb");
    if (!f) return false;
    char tmp[AM_PATH_MAX + 8];
    snprintf(tmp, sizeof tmp, "%s.tmp", to);
    FILE *o = fopen(tmp, "wb");
    uint8_t *buf = am_psram(32 * 1024);
    bool ok = o && buf;
    while (ok) {
        size_t n = fread(buf, 1, 32 * 1024, f);
        if (!n) break;
        ok = fwrite(buf, 1, n, o) == n;
    }
    free(buf);
    fclose(f);
    if (o) ok &= fclose(o) == 0;
    if (ok) {
        remove(to);
        ok = rename(tmp, to) == 0;
    }
    if (!ok) remove(tmp);
    return ok;
}

am_kind_t am_kind_of(const char *name)
{
    if (ends_with(name, ".adf")) return AM_M_ADF;
    if (ends_with(name, ".adz") || ends_with(name, ".adf.gz")) return AM_M_ADZ;
    return AM_M_NONE;
}

/* ---------------------------------------------------------------------------
 * The list
 * ------------------------------------------------------------------------ */

typedef struct { char key[AM_NAME_MAX]; uint32_t n; } recent_t;

static int recent_load(recent_t *r, int max, uint32_t *top)
{
    char p[AM_PATH_MAX];
    snprintf(p, sizeof p, "%s/recientes.txt", am_root());
    FILE *f = fopen(p, "r");
    int n = 0;
    *top = 0;
    if (!f) return 0;
    char line[160];
    while (n < max && fgets(line, sizeof line, f)) {
        char *eq = strrchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        snprintf(r[n].key, sizeof r[n].key, "%.63s", line);
        r[n].n = (uint32_t)strtoul(eq + 1, NULL, 10);
        if (r[n].n > *top) *top = r[n].n;
        n++;
    }
    fclose(f);
    return n;
}

void am_recent_touch(const am_media_t *md)
{
    recent_t *r = am_psram(sizeof(recent_t) * AM_MEDIA_MAX);
    if (!r) return;
    uint32_t top;
    int n = recent_load(r, AM_MEDIA_MAX, &top);
    int i;
    for (i = 0; i < n; i++)
        if (!strcmp(r[i].key, md->key)) break;
    if (i == n && n < AM_MEDIA_MAX) {
        snprintf(r[n].key, sizeof r[n].key, "%.63s", md->key);
        n++;
    }
    if (i < n) r[i].n = top + 1;
    char p[AM_PATH_MAX];
    snprintf(p, sizeof p, "%s/recientes.txt", am_root());
    FILE *f = fopen(p, "w");
    if (f) {
        for (int k = 0; k < n; k++) fprintf(f, "%s=%u\n", r[k].key, (unsigned)r[k].n);
        fclose(f);
    }
    free(r);
}

static void image_beside(const char *dir, const char *base, char *out, size_t n)
{
    static const char *const EXT[] = { ".png", ".jpg", ".jpeg" };
    out[0] = 0;
    for (unsigned i = 0; i < 3; i++) {
        char p[AM_PATH_MAX + 16];
        snprintf(p, sizeof p, "%.*s/%.*s%s", 150, dir, 120, base, EXT[i]);
        struct stat st;
        if (stat(p, &st) == 0 && strlen(p) < n) {
            snprintf(out, n, "%s", p);
            return;
        }
    }
}

/* One file: a disk, or a zip with disks in it (the first by name goes in). */
static bool add_file(am_media_t *md, const char *dir, const char *name, const char *rel)
{
    memset(md, 0, sizeof *md);
    snprintf(md->path, sizeof md->path, "%.*s/%.*s", 150, dir, 160, name);
    struct stat st;
    if (stat(md->path, &st) != 0) return false;
    md->size = (uint32_t)st.st_size;
    am_kind_t k = am_kind_of(name);
    if (ends_with(name, ".zip")) {
        am_zent_t *ents = am_psram(sizeof(am_zent_t) * 32);
        if (!ents) return false;
        int n = am_zip_list(md->path, ents, 32), best = -1, disks = 0;
        for (int i = 0; i < n; i++) {
            if (am_kind_of(ents[i].name) == AM_M_NONE) continue;
            disks++;
            if (best < 0 || strcasecmp(ents[i].name, ents[best].name) < 0) best = i;
        }
        if (best >= 0) {
            k = am_kind_of(ents[best].name);
            snprintf(md->entry, sizeof md->entry, "%s", ents[best].name);
            md->size = ents[best].usize;
            md->disks = (uint8_t)(disks > 255 ? 255 : disks);
        }
        free(ents);
        if (best < 0) return false;
    }
    if (k == AM_M_NONE) return false;
    md->kind = (uint8_t)k;
    make_key(rel, md->key, sizeof md->key);
    base_title(name, md->title, sizeof md->title);
    if (ends_with(md->title, ".adf")) md->title[strlen(md->title) - 4] = 0;   /* .adf.gz */
    char base[AM_NAME_MAX];
    base_title(name, base, sizeof base);
    image_beside(dir, base, md->image, sizeof md->image);
    return true;
}

static bool is_disk_name(const char *n)
{
    return am_kind_of(n) != AM_M_NONE || ends_with(n, ".zip");
}

static bool skip_dir(const char *n)
{
    return n[0] == '.' || !strcasecmp(n, "bios");
}

int am_scan(am_media_t *out, int max)
{
    int n = 0;
    /* the machine with no disk in, always first */
    if (n < max) {
        memset(&out[n], 0, sizeof out[n]);
        out[n].kind = AM_M_SYSTEM;
        snprintf(out[n].key, sizeof out[n].key, "_sin_disco");
        snprintf(out[n].title, sizeof out[n].title, "%s", _("Sin disco"));
        n++;
    }
    DIR *d = opendir(am_root());
    if (!d) return n;
    struct dirent *e;
    char sub[AM_PATH_MAX];
    while (n < max && (e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        if (is_disk_name(e->d_name)) {
            if (add_file(&out[n], am_root(), e->d_name, e->d_name)) n++;
            continue;
        }
        if (skip_dir(e->d_name)) continue;
        snprintf(sub, sizeof sub, "%.150s/%.160s", am_root(), e->d_name);
        DIR *d2 = opendir(sub);
        if (!d2) continue;
        /* a folder per game: its first disk by name stands for it */
        char first[AM_NAME_MAX * 2] = "";
        int count = 0;
        struct dirent *f;
        while ((f = readdir(d2))) {
            if (f->d_name[0] == '.' || !is_disk_name(f->d_name)) continue;
            count++;
            if (!first[0] || strcasecmp(f->d_name, first) < 0) snprintf(first, sizeof first, "%.127s", f->d_name);
        }
        closedir(d2);
        if (!first[0]) continue;
        char rel[AM_PATH_MAX];
        snprintf(rel, sizeof rel, "%.100s_%.150s", e->d_name, first);
        if (add_file(&out[n], sub, first, rel)) {
            if (count > 1) {
                snprintf(out[n].title, sizeof out[n].title, "%.63s", e->d_name);
                if (out[n].disks < count) out[n].disks = (uint8_t)(count > 255 ? 255 : count);
            }
            if (!out[n].image[0]) image_beside(sub, e->d_name, out[n].image, sizeof out[n].image);
            if (!out[n].image[0]) image_beside(sub, "cover", out[n].image, sizeof out[n].image);
            n++;
        }
    }
    closedir(d);

    /* the last played first, then by name */
    recent_t *r = am_psram(sizeof(recent_t) * AM_MEDIA_MAX);
    uint32_t top = 0;
    int nr = r ? recent_load(r, AM_MEDIA_MAX, &top) : 0;
    uint32_t *rank = am_psram(sizeof(uint32_t) * (size_t)(n ? n : 1));
    for (int i = 0; i < n && rank; i++) {
        rank[i] = 0;
        for (int k = 0; k < nr; k++)
            if (!strcmp(r[k].key, out[i].key)) rank[i] = r[k].n;
    }
    am_media_t tmp;
    for (int i = 2; i < n && rank; i++) {
        for (int j = i; j > 1; j--) {
            bool before = rank[j] > rank[j - 1] ||
                          (rank[j] == rank[j - 1] && strcasecmp(out[j].title, out[j - 1].title) < 0);
            if (!before) break;
            tmp = out[j];
            out[j] = out[j - 1];
            out[j - 1] = tmp;
            uint32_t t = rank[j];
            rank[j] = rank[j - 1];
            rank[j - 1] = t;
        }
    }
    free(rank);
    free(r);
    return n;
}

int am_media_siblings(const am_media_t *md, am_media_t *out, int max)
{
    int n = 0;
    if (md->kind == AM_M_SYSTEM) return 0;
    if (md->entry[0]) {
        am_zent_t *ents = am_psram(sizeof(am_zent_t) * 32);
        if (!ents) return 0;
        int ne = am_zip_list(md->path, ents, 32);
        for (int i = 0; i < ne && n < max; i++) {
            int k = am_kind_of(ents[i].name);
            if (k == AM_M_NONE) continue;
            out[n] = *md;
            snprintf(out[n].entry, sizeof out[n].entry, "%s", ents[i].name);
            out[n].kind = (uint8_t)k;
            out[n].disks = 0;
            base_title(ents[i].name, out[n].title, sizeof out[n].title);
            char k2[AM_NAME_MAX * 2];
            snprintf(k2, sizeof k2, "%.40s_%.60s", md->key, out[n].title);
            make_key(k2, out[n].key, sizeof out[n].key);
            n++;
        }
        free(ents);
    } else {
        /* the disks in the same folder (not the card's top: that is the list) */
        char dir[AM_PATH_MAX];
        snprintf(dir, sizeof dir, "%s", md->path);
        char *sl = strrchr(dir, '/');
        if (!sl) return 0;
        *sl = 0;
        if (!strcmp(dir, am_root())) {
            out[0] = *md;
            return 1;
        }
        const char *folder = strrchr(dir, '/');
        folder = folder ? folder + 1 : dir;
        DIR *d = opendir(dir);
        if (!d) return 0;
        struct dirent *e;
        while (n < max && (e = readdir(d))) {
            if (e->d_name[0] == '.' || am_kind_of(e->d_name) == AM_M_NONE) continue;
            char rel[AM_PATH_MAX];
            snprintf(rel, sizeof rel, "%.100s_%.150s", folder, e->d_name);
            if (add_file(&out[n], dir, e->d_name, rel)) n++;
        }
        closedir(d);
    }
    /* by name: disk 1, 2, 3 */
    for (int i = 1; i < n; i++)
        for (int j = i; j > 0 && strcasecmp(out[j].title, out[j - 1].title) < 0; j--) {
            am_media_t t = out[j];
            out[j] = out[j - 1];
            out[j - 1] = t;
        }
    return n;
}

void am_save_path(const char *key, const char *ext, char *out, size_t n)
{
    snprintf(out, n, "%s/.save/%.60s.%s", am_root(), key, ext);
}

/* an image the core takes: an ADF of a double or high density disk, or
 * UAE's extended ADF */
static bool adf_ok(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    char head[8] = { 0 };
    size_t got = fread(head, 1, 8, f);
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fclose(f);
    if (got == 8 && (!memcmp(head, "UAE-1ADF", 8) || !memcmp(head, "UAE--ADF", 8))) return true;
    return size == 901120 || size == 1802240 || (size > 800000 && size <= 2000000);
}

bool am_media_adf(const am_media_t *md, char *out, size_t n, char *err, size_t errn)
{
    char p[AM_PATH_MAX];
    am_save_path(md->key, "adf", p, sizeof p);
    snprintf(out, n, "%s", p);
    struct stat st;
    if (stat(p, &st) == 0 && adf_ok(p)) return true;
    bool ok;
    if (md->entry[0]) {
        am_zent_t *ents = am_psram(sizeof(am_zent_t) * 32);
        int ne = ents ? am_zip_list(md->path, ents, 32) : 0;
        ok = false;
        for (int i = 0; i < ne; i++) {
            if (strcmp(ents[i].name, md->entry)) continue;
            if (md->kind == AM_M_ADZ) {
                char z[AM_PATH_MAX + 4];
                snprintf(z, sizeof z, "%s.adz", p);
                ok = am_unpack_to(md->path, &ents[i], z) && am_unpack_to(z, NULL, p);
                remove(z);
            } else {
                ok = am_unpack_to(md->path, &ents[i], p);
            }
            break;
        }
        free(ents);
    } else if (md->kind == AM_M_ADZ) {
        ok = am_unpack_to(md->path, NULL, p);
    } else {
        ok = copy_file(md->path, p);
    }
    if (ok && !adf_ok(p)) {
        remove(p);
        snprintf(err, errn, "%s", _("No es un disco de Amiga (.adf)"));
        return false;
    }
    if (!ok) snprintf(err, errn, "%s", _("No se pudo leer el disco"));
    return ok;
}

bool am_adf_is_aros(const char *adf)
{
    FILE *f = fopen(adf, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    /* the root block in the middle: 880 on a double density disk, 1760 high */
    long root = size >= 1802240 ? 1760 : 880;
    uint8_t b[512];
    bool ok = fseek(f, root * 512, SEEK_SET) == 0 && fread(b, 1, sizeof b, f) == sizeof b;
    fclose(f);
    /* a root block: type 2 (T_HEADER), secondary type 1 (ST_ROOT) */
    if (!ok || b[3] != 2 || b[511] != 1) return false;
    int n = b[432] > 30 ? 30 : b[432];
    for (int i = 0; i + 4 <= n; i++)
        if (!strncasecmp((const char *)b + 433 + i, "AROS", 4)) return true;
    return false;
}

void am_media_forget(const am_media_t *md)
{
    char p[AM_PATH_MAX];
    am_save_path(md->key, "adf", p, sizeof p);
    remove(p);
}

/* ---------------------------------------------------------------------------
 * The Kickstarts
 * ------------------------------------------------------------------------ */

int am_kicks_find(am_kick_t *out, int max)
{
    char dir[AM_PATH_MAX];
    snprintf(dir, sizeof dir, "%s/bios", am_root());
    DIR *d = opendir(dir);
    if (!d) return 0;
    int n = 0;
    char ext[AM_PATH_MAX] = "";
    struct dirent *e;
    uint8_t *buf = am_psram(512 * 1024);
    if (!buf) {
        closedir(d);
        return 0;
    }
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char p[AM_PATH_MAX];
        snprintf(p, sizeof p, "%.150s/%.160s", dir, e->d_name);
        struct stat st;
        if (stat(p, &st) != 0 || (st.st_size != 262144 && st.st_size != 524288)) continue;
        FILE *f = fopen(p, "rb");
        if (!f) continue;
        size_t got = fread(buf, 1, (size_t)st.st_size, f);
        fclose(f);
        if (got != (size_t)st.st_size) continue;
        if (!memcmp(buf + 0x18, "AROS EXT", 8)) {
            snprintf(ext, sizeof ext, "%s", p);
            continue;
        }
        int major = 0, minor = 0;
        bool aros = !memcmp(buf + 0x18, "AROS ROM", 8);
        if (!amiga_kickstart_version(buf, (uint32_t)st.st_size, &major, &minor) && !aros) continue;
        if (n >= max) continue;
        am_kick_t *k = &out[n++];
        memset(k, 0, sizeof *k);
        snprintf(k->path, sizeof k->path, "%s", p);
        k->major = (uint16_t)major;
        k->minor = (uint16_t)minor;
        k->size = (uint32_t)st.st_size;
        k->aros = aros;
        /* the A1200's, A4000's and CD32's start a 68020 */
        k->needs_020 = !aros && (major == 39 || (major == 40 && minor != 63));
        if (aros) {
            snprintf(k->name, sizeof k->name, "AROS");
        } else {
            static const struct { int major; const char *name; } V[] = {
                { 33, "1.2" }, { 34, "1.3" }, { 36, "2.0" }, { 37, "2.04" }, { 39, "3.0" }, { 40, "3.1" },
                { 45, "3.9" }, { 46, "3.1.4" }, { 47, "3.2" },
            };
            const char *v = "?";
            for (unsigned i = 0; i < sizeof V / sizeof V[0]; i++)
                if (V[i].major == major) v = V[i].name;
            if (major == 37 && minor >= 299) v = "2.05";
            snprintf(k->name, sizeof k->name, "Kickstart %s (%d.%d)", v, major, minor);
        }
    }
    closedir(d);
    free(buf);
    for (int i = 0; i < n; i++)
        if (out[i].aros) snprintf(out[i].ext, sizeof out[i].ext, "%s", ext);
    /* by version: 1.2, 1.3, 2.x, 3.1, then AROS */
    for (int i = 1; i < n; i++)
        for (int j = i; j > 0; j--) {
            int a = out[j].aros ? 999 : out[j].major, b = out[j - 1].aros ? 999 : out[j - 1].major;
            if (a > b || (a == b && out[j].minor >= out[j - 1].minor)) break;
            am_kick_t t = out[j];
            out[j] = out[j - 1];
            out[j - 1] = t;
        }
    return n;
}

const am_kick_t *am_kick_pick(const am_kick_t *k, int n, int setting)
{
    if (setting > 0 && setting <= n && !k[setting - 1].needs_020) return &k[setting - 1];
    /* the best for an A500: 1.3, then the others a 68000 runs, then AROS */
    const am_kick_t *best = NULL;
    for (int i = 0; i < n; i++)
        if (!k[i].aros && !k[i].needs_020 && k[i].major == 34) return &k[i];
    for (int i = 0; i < n; i++) {
        if (k[i].aros || k[i].needs_020) continue;
        if (!best || k[i].major > best->major) best = &k[i];
    }
    if (best) return best;
    for (int i = 0; i < n; i++)
        if (k[i].aros && k[i].ext[0]) return &k[i];
    return NULL;
}

/* ---------------------------------------------------------------------------
 * Settings
 * ------------------------------------------------------------------------ */

void am_cfg_default(am_cfg_t *c)
{
    memset(c, 0, sizeof *c);
    c->over = AM_OVER_NORMAL;
    c->scan = 0;
    c->crt = 0;
    c->mono = 0;
    c->scale = AM_SCALE_FIT;
    c->kick = 0;
    c->mem = AM_MEM_512_512;
    c->ntsc = 0;
    c->turbo = 1;
    c->volume = 3;
    c->skip = 1;
    c->kbd = AM_KBD_AUTO;
    c->panel = AM_PANEL_MOUSE;
    c->speed = 2;
    c->btn[AM_BTN_B] = AM_ACT_FIRE2;
    c->btn[AM_BTN_L] = AMK_SPACE;
    c->btn[AM_BTN_R] = AMK_RETURN;
    c->size = 1;
}

const char *am_mem_name(int m)
{
    static const char *const N[AM_MEM_N] = {
        N_("512 KB chip + 512 KB slow (A500)"), N_("1 MB chip (A500 Plus)"), N_("1 MB chip + 512 KB slow"),
        N_("512 KB + 512 KB + 2 MB fast"),
    };
    return m >= 0 && m < AM_MEM_N ? N[m] : "";
}

void am_mem_sizes(int m, uint32_t *chip, uint32_t *slow, uint32_t *fast)
{
    *chip = 512 * 1024;
    *slow = 512 * 1024;
    *fast = 0;
    switch (m) {
    case AM_MEM_1M: *chip = 1024 * 1024; *slow = 0; break;
    case AM_MEM_1M_512: *chip = 1024 * 1024; break;
    case AM_MEM_FAST2: *fast = 2048 * 1024; break;
    default: break;
    }
}

static void cfg_path(const char *key, char *out, size_t n)
{
    if (key) snprintf(out, n, "%s/.cfg/%.60s.txt", am_root(), key);
    else snprintf(out, n, "%s/ajustes.txt", am_root());
}

static uint8_t clampv(long v, long lo, long hi) { return (uint8_t)(v < lo ? lo : v > hi ? hi : v); }

static bool cfg_read(const char *path, am_cfg_t *c)
{
    FILE *f = fopen(path, "r");
    if (!f) return false;
    char line[96];
    while (fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        const char *k = line;
        long v = strtol(eq + 1, NULL, 0);
        if (!strcmp(k, "over")) c->over = clampv(v, 0, 2);
        else if (!strcmp(k, "scan")) c->scan = clampv(v, 0, 2);
        else if (!strcmp(k, "crt")) c->crt = clampv(v, 0, 1);
        else if (!strcmp(k, "mono")) c->mono = clampv(v, 0, 1);
        else if (!strcmp(k, "scale")) c->scale = clampv(v, 0, 1);
        else if (!strcmp(k, "kick")) c->kick = clampv(v, 0, AM_KICKS_MAX);
        else if (!strcmp(k, "mem")) c->mem = clampv(v, 0, AM_MEM_N - 1);
        else if (!strcmp(k, "ntsc")) c->ntsc = clampv(v, 0, 1);
        else if (!strcmp(k, "turbo")) c->turbo = clampv(v, 0, 1);
        else if (!strcmp(k, "volume")) c->volume = clampv(v, 0, 4);
        else if (!strcmp(k, "skip")) c->skip = clampv(v, 0, 2);
        else if (!strcmp(k, "kbd")) c->kbd = clampv(v, 0, 2);
        else if (!strcmp(k, "panel")) c->panel = clampv(v, 0, 3);
        else if (!strcmp(k, "speed")) c->speed = clampv(v, 1, 4);
        else if (!strcmp(k, "btn_b")) c->btn[AM_BTN_B] = (uint8_t)v;
        else if (!strcmp(k, "btn_l")) c->btn[AM_BTN_L] = (uint8_t)v;
        else if (!strcmp(k, "btn_r")) c->btn[AM_BTN_R] = (uint8_t)v;
        else if (!strcmp(k, "size")) c->size = clampv(v, 0, 2);
    }
    fclose(f);
    return true;
}

bool am_cfg_load(const char *key, am_cfg_t *c)
{
    char p[AM_PATH_MAX];
    am_cfg_default(c);
    cfg_path(NULL, p, sizeof p);
    cfg_read(p, c);
    if (!key) return false;
    cfg_path(key, p, sizeof p);
    return cfg_read(p, c);
}

void am_cfg_save(const char *key, const am_cfg_t *c, bool own)
{
    char p[AM_PATH_MAX];
    if (!own && key) {
        cfg_path(key, p, sizeof p);
        remove(p);
    }
    cfg_path(own ? key : NULL, p, sizeof p);
    FILE *f = fopen(p, "w");
    if (!f) {
        aos_hal_log(AM_TAG, "cannot write %s", p);
        return;
    }
    fprintf(f, "over=%d\nscan=%d\ncrt=%d\nmono=%d\nscale=%d\n", c->over, c->scan, c->crt, c->mono, c->scale);
    fprintf(f, "kick=%d\nmem=%d\nntsc=%d\nturbo=%d\nvolume=%d\nskip=%d\n", c->kick, c->mem, c->ntsc, c->turbo,
            c->volume, c->skip);
    fprintf(f, "kbd=%d\npanel=%d\nspeed=%d\nbtn_b=%d\nbtn_l=%d\nbtn_r=%d\nsize=%d\n", c->kbd, c->panel, c->speed,
            c->btn[AM_BTN_B], c->btn[AM_BTN_L], c->btn[AM_BTN_R], c->size);
    fclose(f);
}
