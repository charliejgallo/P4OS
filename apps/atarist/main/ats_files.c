/*
 * P4OS - Atari ST: the card.
 *
 *   /sdcard/atarist/
 *       *.st *.msa *.stx *.zip the disks (also one folder down: a folder per
 *                              game, with its disks and a picture beside them)
 *       tos/                   the user's own TOS images (any names: they are
 *                              told apart by their headers); without one,
 *                              EmuTOS from the Store's pack (ats_pack.c)
 *       c/                     drive C: (GEMDOS: its files as they are)
 *       ajustes.txt            the settings for everything
 *       recientes.txt          the order they were last played in
 *       .cfg/<key>.txt         a disk's own settings
 *       .save/<key>.st         the disk the ST reads and writes: a copy of
 *                              the card's own (or of what its zip holds),
 *                              made the first time; the original is never
 *                              written (.msa and .stx keep their kind: the
 *                              core keeps an .msa's tracks unpacked beside
 *                              it, and an .stx's written sectors apart)
 *
 * A zip may hold several disks (a game's disk 1, 2): the first goes in A:,
 * the others are offered by the menu for A: and B:.
 */
#include "ats.h"
#include "../core/st/include/st.h"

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

const char *ats_root(void)
{
    if (!s_root[0]) {
        const char *sd = aos_hal_path_sd_root();
        snprintf(s_root, sizeof s_root, "%s/atarist", sd ? sd : ".");
    }
    return s_root;
}

static void mk(const char *sub)
{
    char p[ATS_PATH_MAX];
    snprintf(p, sizeof p, "%s%s%s", ats_root(), sub ? "/" : "", sub ? sub : "");
    if (mkdir(p, 0775) != 0 && errno != EEXIST) aos_hal_log(ATS_TAG, "cannot make %s", p);
}

void ats_folders_make(void)
{
    mk(NULL);
    mk("tos");
    mk("c");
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

uint8_t *ats_read_file(const char *path, uint32_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *p = n >= 0 ? ats_psram((size_t)n + 1) : NULL;
    if (p && fread(p, 1, (size_t)n, f) != (size_t)n) {
        free(p);
        p = NULL;
    }
    fclose(f);
    if (p) *len = (uint32_t)n;
    return p;
}

bool ats_write_file(const char *path, const void *data, size_t n)
{
    char tmp[ATS_PATH_MAX + 8];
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
    char tmp[ATS_PATH_MAX + 8];
    snprintf(tmp, sizeof tmp, "%s.tmp", to);
    FILE *o = fopen(tmp, "wb");
    uint8_t *buf = ats_psram(32 * 1024);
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

ats_kind_t ats_kind_of(const char *name)
{
    if (ends_with(name, ".st")) return ATS_M_ST;
    if (ends_with(name, ".msa")) return ATS_M_MSA;
    if (ends_with(name, ".stx")) return ATS_M_STX;
    return ATS_M_NONE;
}

static const char *kind_ext(int k)
{
    return k == ATS_M_MSA ? "msa" : k == ATS_M_STX ? "stx" : "st";
}

void ats_hd_path(char *out, size_t n)
{
    snprintf(out, n, "%s/c", ats_root());
}

/* ---------------------------------------------------------------------------
 * The list
 * ------------------------------------------------------------------------ */

typedef struct { char key[ATS_NAME_MAX]; uint32_t n; } recent_t;

static int recent_load(recent_t *r, int max, uint32_t *top)
{
    char p[ATS_PATH_MAX];
    snprintf(p, sizeof p, "%s/recientes.txt", ats_root());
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

void ats_recent_touch(const ats_media_t *md)
{
    recent_t *r = ats_psram(sizeof(recent_t) * ATS_MEDIA_MAX);
    if (!r) return;
    uint32_t top;
    int n = recent_load(r, ATS_MEDIA_MAX, &top);
    int i;
    for (i = 0; i < n; i++)
        if (!strcmp(r[i].key, md->key)) break;
    if (i == n && n < ATS_MEDIA_MAX) {
        snprintf(r[n].key, sizeof r[n].key, "%.63s", md->key);
        n++;
    }
    if (i < n) r[i].n = top + 1;
    char p[ATS_PATH_MAX];
    snprintf(p, sizeof p, "%s/recientes.txt", ats_root());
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
        char p[ATS_PATH_MAX + 16];
        snprintf(p, sizeof p, "%.*s/%.*s%s", 150, dir, 120, base, EXT[i]);
        struct stat st;
        if (stat(p, &st) == 0 && strlen(p) < n) {
            snprintf(out, n, "%s", p);
            return;
        }
    }
}

/* One file: a disk, or a zip with disks in it (the first by name goes in). */
static bool add_file(ats_media_t *md, const char *dir, const char *name, const char *rel)
{
    memset(md, 0, sizeof *md);
    snprintf(md->path, sizeof md->path, "%.*s/%.*s", 150, dir, 160, name);
    struct stat st;
    if (stat(md->path, &st) != 0) return false;
    md->size = (uint32_t)st.st_size;
    ats_kind_t k = ats_kind_of(name);
    if (ends_with(name, ".zip")) {
        ats_zent_t *ents = ats_psram(sizeof(ats_zent_t) * 32);
        if (!ents) return false;
        int n = ats_zip_list(md->path, ents, 32), best = -1, disks = 0;
        for (int i = 0; i < n; i++) {
            if (ats_kind_of(ents[i].name) == ATS_M_NONE) continue;
            disks++;
            if (best < 0 || strcasecmp(ents[i].name, ents[best].name) < 0) best = i;
        }
        if (best >= 0) {
            k = ats_kind_of(ents[best].name);
            snprintf(md->entry, sizeof md->entry, "%s", ents[best].name);
            md->size = ents[best].usize;
            md->disks = (uint8_t)(disks > 255 ? 255 : disks);
        }
        free(ents);
        if (best < 0) return false;
    }
    if (k == ATS_M_NONE) return false;
    md->kind = (uint8_t)k;
    make_key(rel, md->key, sizeof md->key);
    base_title(name, md->title, sizeof md->title);
    char base[ATS_NAME_MAX];
    base_title(name, base, sizeof base);
    image_beside(dir, base, md->image, sizeof md->image);
    return true;
}

static bool is_disk_name(const char *n)
{
    return ats_kind_of(n) != ATS_M_NONE || ends_with(n, ".zip");
}

static bool skip_dir(const char *n)
{
    return n[0] == '.' || !strcasecmp(n, "tos") || !strcasecmp(n, "c");
}

int ats_scan(ats_media_t *out, int max)
{
    int n = 0;
    /* the machine with no disk in, always first */
    if (n < max) {
        memset(&out[n], 0, sizeof out[n]);
        out[n].kind = ATS_M_SYSTEM;
        snprintf(out[n].key, sizeof out[n].key, "_sin_disco");
        snprintf(out[n].title, sizeof out[n].title, "%s", _("Sin disco"));
        n++;
    }
    DIR *d = opendir(ats_root());
    if (!d) return n;
    struct dirent *e;
    char sub[ATS_PATH_MAX];
    while (n < max && (e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        if (is_disk_name(e->d_name)) {
            if (add_file(&out[n], ats_root(), e->d_name, e->d_name)) n++;
            continue;
        }
        if (skip_dir(e->d_name)) continue;
        snprintf(sub, sizeof sub, "%.150s/%.160s", ats_root(), e->d_name);
        DIR *d2 = opendir(sub);
        if (!d2) continue;
        /* a folder per game: its first disk by name stands for it */
        char first[ATS_NAME_MAX * 2] = "";
        int count = 0;
        struct dirent *f;
        while ((f = readdir(d2))) {
            if (f->d_name[0] == '.' || !is_disk_name(f->d_name)) continue;
            count++;
            if (!first[0] || strcasecmp(f->d_name, first) < 0) snprintf(first, sizeof first, "%.127s", f->d_name);
        }
        closedir(d2);
        if (!first[0]) continue;
        char rel[ATS_PATH_MAX];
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
    recent_t *r = ats_psram(sizeof(recent_t) * ATS_MEDIA_MAX);
    uint32_t top = 0;
    int nr = r ? recent_load(r, ATS_MEDIA_MAX, &top) : 0;
    uint32_t *rank = ats_psram(sizeof(uint32_t) * (size_t)(n ? n : 1));
    for (int i = 0; i < n && rank; i++) {
        rank[i] = 0;
        for (int k = 0; k < nr; k++)
            if (!strcmp(r[k].key, out[i].key)) rank[i] = r[k].n;
    }
    ats_media_t tmp;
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

int ats_media_siblings(const ats_media_t *md, ats_media_t *out, int max)
{
    int n = 0;
    if (md->kind == ATS_M_SYSTEM) return 0;
    if (md->entry[0]) {
        ats_zent_t *ents = ats_psram(sizeof(ats_zent_t) * 32);
        if (!ents) return 0;
        int ne = ats_zip_list(md->path, ents, 32);
        for (int i = 0; i < ne && n < max; i++) {
            int k = ats_kind_of(ents[i].name);
            if (k == ATS_M_NONE) continue;
            out[n] = *md;
            snprintf(out[n].entry, sizeof out[n].entry, "%s", ents[i].name);
            out[n].kind = (uint8_t)k;
            out[n].disks = 0;
            base_title(ents[i].name, out[n].title, sizeof out[n].title);
            char k2[ATS_NAME_MAX * 2];
            snprintf(k2, sizeof k2, "%.40s_%.60s", md->key, out[n].title);
            make_key(k2, out[n].key, sizeof out[n].key);
            n++;
        }
        free(ents);
    } else {
        /* the disks in the same folder (not the card's top: that is the list) */
        char dir[ATS_PATH_MAX];
        snprintf(dir, sizeof dir, "%s", md->path);
        char *sl = strrchr(dir, '/');
        if (!sl) return 0;
        *sl = 0;
        if (!strcmp(dir, ats_root())) {
            out[0] = *md;
            return 1;
        }
        const char *folder = strrchr(dir, '/');
        folder = folder ? folder + 1 : dir;
        DIR *d = opendir(dir);
        if (!d) return 0;
        struct dirent *e;
        while (n < max && (e = readdir(d))) {
            if (e->d_name[0] == '.' || ats_kind_of(e->d_name) == ATS_M_NONE) continue;
            char rel[ATS_PATH_MAX];
            snprintf(rel, sizeof rel, "%.100s_%.150s", folder, e->d_name);
            if (add_file(&out[n], dir, e->d_name, rel)) n++;
        }
        closedir(d);
    }
    /* by name: disk 1, 2, 3 */
    for (int i = 1; i < n; i++)
        for (int j = i; j > 0 && strcasecmp(out[j].title, out[j - 1].title) < 0; j--) {
            ats_media_t t = out[j];
            out[j] = out[j - 1];
            out[j - 1] = t;
        }
    return n;
}

void ats_save_path(const char *key, const char *ext, char *out, size_t n)
{
    snprintf(out, n, "%s/.save/%.60s.%s", ats_root(), key, ext);
}

/* an image the core takes: an .st of a single or double sided disk (any
 * number of tracks and sectors: the core reads its boot sector), an MSA
 * ("\x0E\x0F") or a Pasti one ("RSY\0") */
static bool image_ok(const char *path, int kind)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    uint8_t head[4] = { 0 };
    size_t got = fread(head, 1, 4, f);
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fclose(f);
    if (got != 4) return false;
    if (kind == ATS_M_MSA) return head[0] == 0x0E && head[1] == 0x0F;
    if (kind == ATS_M_STX) return !memcmp(head, "RSY", 4);
    return size >= 9 * 512 * 40 && size <= 2 * 86 * 11 * 512 && size % 512 == 0;
}

bool ats_media_image(const ats_media_t *md, char *out, size_t n, char *err, size_t errn)
{
    char p[ATS_PATH_MAX];
    ats_save_path(md->key, kind_ext(md->kind), p, sizeof p);
    snprintf(out, n, "%s", p);
    struct stat st;
    if (stat(p, &st) == 0 && image_ok(p, md->kind)) return true;
    bool ok;
    if (md->entry[0]) {
        ats_zent_t *ents = ats_psram(sizeof(ats_zent_t) * 32);
        int ne = ents ? ats_zip_list(md->path, ents, 32) : 0;
        ok = false;
        for (int i = 0; i < ne; i++) {
            if (strcmp(ents[i].name, md->entry)) continue;
            ok = ats_unpack_to(md->path, &ents[i], p);
            break;
        }
        free(ents);
    } else {
        ok = copy_file(md->path, p);
    }
    if (ok && !image_ok(p, md->kind)) {
        remove(p);
        snprintf(err, errn, "%s", _("No es un disquete de Atari ST (.st, .msa o .stx)"));
        return false;
    }
    if (!ok) snprintf(err, errn, "%s", _("No se pudo leer el disco"));
    return ok;
}

void ats_media_forget(const ats_media_t *md)
{
    char p[ATS_PATH_MAX], side[ATS_PATH_MAX + 16];
    ats_save_path(md->key, kind_ext(md->kind), p, sizeof p);
    /* the core's own beside it: an .msa's unpacked tracks, an .stx's
     * written sectors */
    st_floppy_unpacked_path(p, side, sizeof side);
    remove(side);
    snprintf(side, sizeof side, "%s.wr", p);
    remove(side);
    remove(p);
}

/* ---------------------------------------------------------------------------
 * The TOS images
 * ------------------------------------------------------------------------ */

/* The countries of a TOS header's os_conf (bits 1-7) */
static const char *country_name(int c)
{
    static const char *const N[] = { "US", "DE", "FR", "UK", "ES", "IT", "SE", "SF", "SG", "TR", "FI", "NO", "DK",
                                     "SA", "NL", "CZ", "HU", "PL", "LT", "RU", "EE", "BY", "UA", "SK", "RO",
                                     "BG", "SI", "HR", "RS", "ME", "MK", "GR", "LV", "IL", "ZA", "PT", "BE",
                                     "JP", "CN", "KR", "VN", "IN", "IR", "MN", "NP", "LA", "KH", "ID", "BD" };
    return c >= 0 && c < (int)(sizeof N / sizeof N[0]) ? N[c] : "?";
}

/* A TOS image's header: a BRA at 0, its version at 2, os_conf at $1C (its
 * country in bits 1-7); EmuTOS says "ETOS" at $2C. 192 KB (at $FC0000)
 * or 256 KB (at $E00000) */
static bool tos_header(const uint8_t *b, uint32_t size, ats_tos_t *t)
{
    if (size != 192 * 1024 && size != 256 * 1024) return false;
    if (b[0] != 0x60) return false;
    uint16_t ver = (uint16_t)(b[2] << 8 | b[3]);
    if (ver < 0x0100 || ver > 0x0306) return false;
    t->version = ver;
    t->country = b[0x1D] >> 1;
    t->size = size;
    t->emutos = !memcmp(b + 0x2C, "ETOS", 4);
    t->ste = ver == 0x0106 || ver == 0x0162;
    if (t->emutos) {
        snprintf(t->name, sizeof t->name, "EmuTOS (%s)", country_name(t->country));
    } else {
        snprintf(t->name, sizeof t->name, "TOS %x.%02x (%s)", ver >> 8, ver & 0xFF, country_name(t->country));
    }
    return true;
}

int ats_tos_find(ats_tos_t *out, int max)
{
    int n = 0;
    uint8_t *buf = ats_psram(64);
    if (!buf) return 0;
    char dir[ATS_PATH_MAX];
    snprintf(dir, sizeof dir, "%s/tos", ats_root());
    DIR *d = opendir(dir);
    struct dirent *e;
    while (d && n < max && (e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char p[ATS_PATH_MAX];
        snprintf(p, sizeof p, "%.150s/%.160s", dir, e->d_name);
        struct stat st;
        if (stat(p, &st) != 0) continue;
        FILE *f = fopen(p, "rb");
        if (!f) continue;
        size_t got = fread(buf, 1, 64, f);
        fclose(f);
        ats_tos_t *t = &out[n];
        memset(t, 0, sizeof *t);
        if (got != 64 || !tos_header(buf, (uint32_t)st.st_size, t)) continue;
        snprintf(t->path, sizeof t->path, "%s", p);
        n++;
    }
    if (d) closedir(d);
    /* the user's by version, then the pack's EmuTOS images */
    for (int i = 1; i < n; i++)
        for (int j = i; j > 0 && out[j].version < out[j - 1].version; j--) {
            ats_tos_t t = out[j];
            out[j] = out[j - 1];
            out[j - 1] = t;
        }
    char names[12][32];
    uint32_t sizes[12];
    int np = ats_pack_list(names, sizes, 12);
    for (int i = 0; i < np && n < max; i++) {
        uint32_t len = 0;
        uint8_t *img = ats_pack_read(names[i], &len);
        ats_tos_t *t = &out[n];
        memset(t, 0, sizeof *t);
        if (img && tos_header(img, len, t)) {
            snprintf(t->entry, sizeof t->entry, "%s", names[i]);
            /* the release, as the pack's VERSION says it */
            char ver[12] = "";
            uint32_t vl = 0;
            uint8_t *vt = ats_pack_read("VERSION", &vl);
            for (uint32_t c = 0; vt && c < vl && c < 11 && vt[c] > ' '; c++) {
                ver[c] = (char)vt[c];
                ver[c + 1] = 0;
            }
            free(vt);
            snprintf(t->name, sizeof t->name, "EmuTOS%s%s (%s)", ver[0] ? " " : "", ver, country_name(t->country));
            n++;
        }
        free(img);
    }
    free(buf);
    return n;
}

const ats_tos_t *ats_tos_pick(const ats_tos_t *t, int n, int setting)
{
    if (setting > 0 && setting <= n) return &t[setting - 1];
    /* the user's own first: the newest an ST runs (1.04, else 2.06...) */
    const ats_tos_t *best = NULL;
    for (int i = 0; i < n; i++) {
        if (t[i].entry[0] || t[i].ste) continue;
        if (!best || (t[i].version <= 0x0104) > (best->version <= 0x0104) ||
            ((t[i].version <= 0x0104) == (best->version <= 0x0104) && t[i].version > best->version))
            best = &t[i];
    }
    if (best) return best;
    for (int i = 0; i < n; i++)
        if (!t[i].entry[0]) return &t[i];
    /* EmuTOS in the system's language (its country codes: the header's) */
    static const struct { const char *lang; int country; } L[] = {
        { "en", 0 }, { "de", 1 }, { "fr", 2 }, { "es", 4 }, { "it", 5 }, { "pt", 0 },
    };
    const char *lang = aos_i18n_current();
    int want = 0;
    for (unsigned i = 0; lang && i < sizeof L / sizeof L[0]; i++)
        if (!strncmp(lang, L[i].lang, 2)) want = L[i].country;
    for (int i = 0; i < n; i++)
        if (t[i].entry[0] && t[i].country == want) return &t[i];
    for (int i = 0; i < n; i++)
        if (t[i].entry[0]) return &t[i];
    return NULL;
}

uint8_t *ats_tos_read(const ats_tos_t *t, uint32_t *len)
{
    if (t->entry[0]) return ats_pack_read(t->entry, len);
    return ats_read_file(t->path, len);
}

/* ---------------------------------------------------------------------------
 * Settings
 * ------------------------------------------------------------------------ */

void ats_cfg_default(ats_cfg_t *c)
{
    memset(c, 0, sizeof *c);
    c->over = ATS_OVER_NORMAL;
    c->scan = 0;
    c->crt = 0;
    c->scale = ATS_SCALE_FIT;
    c->skip = 1;
    c->tos = 0;
    c->mem = ATS_MEM_1M;
    c->model = ATS_MODEL_ST;
    c->mono = 0;
    c->hz60 = 0;
    c->floppy = ATS_FLOPPY_AUTO;
    c->hd = 1;
    c->volume = 3;
    c->kbd = ATS_KBD_AUTO;
    c->panel = ATS_PANEL_MOUSE;
    c->speed = 2;
    c->btn[ATS_BTN_B] = STK_SPACE;
    c->btn[ATS_BTN_L] = STK_ESC;
    c->btn[ATS_BTN_R] = STK_RETURN;
    c->size = 1;
}

const char *ats_mem_name(int m)
{
    static const char *const N[ATS_MEM_N] = {
        N_("512 KB (520 ST)"), N_("1 MB (1040 ST)"), N_("2 MB"), N_("4 MB"),
    };
    return m >= 0 && m < ATS_MEM_N ? N[m] : "";
}

uint32_t ats_mem_bytes(int m)
{
    static const uint32_t KB[ATS_MEM_N] = { 512, 1024, 2048, 4096 };
    return (m >= 0 && m < ATS_MEM_N ? KB[m] : 1024) * 1024u;
}

static void cfg_path(const char *key, char *out, size_t n)
{
    if (key) snprintf(out, n, "%s/.cfg/%.60s.txt", ats_root(), key);
    else snprintf(out, n, "%s/ajustes.txt", ats_root());
}

static uint8_t clampv(long v, long lo, long hi) { return (uint8_t)(v < lo ? lo : v > hi ? hi : v); }

static bool cfg_read(const char *path, ats_cfg_t *c)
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
        if (!strcmp(k, "over")) c->over = clampv(v, 0, 1);
        else if (!strcmp(k, "scan")) c->scan = clampv(v, 0, 2);
        else if (!strcmp(k, "crt")) c->crt = clampv(v, 0, 1);
        else if (!strcmp(k, "scale")) c->scale = clampv(v, 0, 1);
        else if (!strcmp(k, "skip")) c->skip = clampv(v, 0, 2);
        else if (!strcmp(k, "tos")) c->tos = clampv(v, 0, ATS_TOS_MAX);
        else if (!strcmp(k, "mem")) c->mem = clampv(v, 0, ATS_MEM_N - 1);
        else if (!strcmp(k, "model")) c->model = clampv(v, 0, ATS_MODEL_N - 1);
        else if (!strcmp(k, "mono")) c->mono = clampv(v, 0, 1);
        else if (!strcmp(k, "hz60")) c->hz60 = clampv(v, 0, 1);
        else if (!strcmp(k, "floppy")) c->floppy = clampv(v, 0, 2);
        else if (!strcmp(k, "hd")) c->hd = clampv(v, 0, 1);
        else if (!strcmp(k, "volume")) c->volume = clampv(v, 0, 4);
        else if (!strcmp(k, "kbd")) c->kbd = clampv(v, 0, 2);
        else if (!strcmp(k, "panel")) c->panel = clampv(v, 0, 3);
        else if (!strcmp(k, "speed")) c->speed = clampv(v, 1, 4);
        else if (!strcmp(k, "btn_b")) c->btn[ATS_BTN_B] = (uint8_t)v;
        else if (!strcmp(k, "btn_l")) c->btn[ATS_BTN_L] = (uint8_t)v;
        else if (!strcmp(k, "btn_r")) c->btn[ATS_BTN_R] = (uint8_t)v;
        else if (!strcmp(k, "size")) c->size = clampv(v, 0, 2);
    }
    fclose(f);
    return true;
}

bool ats_cfg_load(const char *key, ats_cfg_t *c)
{
    char p[ATS_PATH_MAX];
    ats_cfg_default(c);
    cfg_path(NULL, p, sizeof p);
    cfg_read(p, c);
    if (!key) return false;
    cfg_path(key, p, sizeof p);
    return cfg_read(p, c);
}

void ats_cfg_save(const char *key, const ats_cfg_t *c, bool own)
{
    char p[ATS_PATH_MAX];
    if (!own && key) {
        cfg_path(key, p, sizeof p);
        remove(p);
    }
    cfg_path(own ? key : NULL, p, sizeof p);
    FILE *f = fopen(p, "w");
    if (!f) {
        aos_hal_log(ATS_TAG, "cannot write %s", p);
        return;
    }
    fprintf(f, "over=%d\nscan=%d\ncrt=%d\nscale=%d\nskip=%d\n", c->over, c->scan, c->crt, c->scale, c->skip);
    fprintf(f, "tos=%d\nmem=%d\nmodel=%d\nmono=%d\nhz60=%d\nfloppy=%d\nhd=%d\nvolume=%d\n", c->tos, c->mem,
            c->model, c->mono, c->hz60, c->floppy, c->hd, c->volume);
    fprintf(f, "kbd=%d\npanel=%d\nspeed=%d\nbtn_b=%d\nbtn_l=%d\nbtn_r=%d\nsize=%d\n", c->kbd, c->panel, c->speed,
            c->btn[ATS_BTN_B], c->btn[ATS_BTN_L], c->btn[ATS_BTN_R], c->size);
    fclose(f);
}
