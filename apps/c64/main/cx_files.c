/*
 * P4OS - Commodore 64: the card.
 *
 *   /sdcard/c64/
 *       *.d64 *.d71 *.t64 *.tap *.prg *.p00 *.crt *.zip   the programs (also one
 *                              folder down: a folder per game, with its
 *                              disks and a picture beside them)
 *       bios/                  the ROMs, which the user brings: kernal,
 *                              basic, chargen and the 1541's (any names
 *                              that say which; MEGA65's Open ROMs too)
 *       ajustes.txt            the settings for everything
 *       recientes.txt          the order they were last played in
 *       .cfg/<key>.txt         a program's own settings
 *       .save/<key>.st         where it was left (the machine's state)
 *       .save/<key>.d64        a disk as the program left it (written to;
 *                              a .d71 too, under the same name):
 *                              the original stays as it came
 *
 * A zip may hold a disk, a tape, a cartridge or a program, or several
 * disks (a game's sides): the first is played, the others are offered by
 * the menu's disk change.
 */
#include "cx.h"

#include "aos_hal.h"
#include "aos_i18n.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
#include "esp_heap_caps.h"
#endif

void *cx_psram(size_t n)
{
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
    return heap_caps_malloc(n ? n : 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return malloc(n ? n : 1);
#endif
}

static char s_root[96];

const char *cx_root(void)
{
    if (!s_root[0]) {
        const char *sd = aos_hal_path_sd_root();
        snprintf(s_root, sizeof s_root, "%s/c64", sd ? sd : ".");
    }
    return s_root;
}

static void mk(const char *sub)
{
    char p[CX_PATH_MAX];
    snprintf(p, sizeof p, "%s%s%s", cx_root(), sub ? "/" : "", sub ? sub : "");
    if (mkdir(p, 0775) != 0 && errno != EEXIST) aos_hal_log(CX_TAG, "cannot make %s", p);
}

void cx_folders_make(void)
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

static bool contains_ci(const char *s, const char *w)
{
    size_t n = strlen(w);
    for (; *s; s++)
        if (!strncasecmp(s, w, n)) return true;
    return false;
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

static uint8_t *read_file(const char *path, uint32_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *p = n >= 0 ? cx_psram((size_t)n + 1) : NULL;
    if (p && fread(p, 1, (size_t)n, f) != (size_t)n) {
        free(p);
        p = NULL;
    }
    fclose(f);
    if (p) *len = (uint32_t)n;
    return p;
}

cx_kind_t cx_kind_of(const char *name)
{
    if (ends_with(name, ".d64") || ends_with(name, ".d71")) return CX_M_DISK;
    if (ends_with(name, ".t64")) return CX_M_T64;
    if (ends_with(name, ".tap")) return CX_M_TAPE;
    if (ends_with(name, ".prg") || ends_with(name, ".p00")) return CX_M_PRG;
    if (ends_with(name, ".crt")) return CX_M_CART;
    return CX_M_NONE;
}

/* which of a zip's kinds is played: a cartridge, then a disk, a tape, a program */
static int kind_rank(int k)
{
    switch (k) {
    case CX_M_CART: return 5;
    case CX_M_DISK: return 4;
    case CX_M_T64: return 3;
    case CX_M_TAPE: return 2;
    case CX_M_PRG: return 1;
    default: return 0;
    }
}

/* ---------------------------------------------------------------------------
 * The list
 * ------------------------------------------------------------------------ */

typedef struct { char key[CX_NAME_MAX]; uint32_t n; } recent_t;

static int recent_load(recent_t *r, int max, uint32_t *top)
{
    char p[CX_PATH_MAX];
    snprintf(p, sizeof p, "%s/recientes.txt", cx_root());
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

void cx_recent_touch(const cx_media_t *md)
{
    recent_t *r = cx_psram(sizeof(recent_t) * CX_MEDIA_MAX);
    if (!r) return;
    uint32_t top;
    int n = recent_load(r, CX_MEDIA_MAX, &top);
    int i;
    for (i = 0; i < n; i++)
        if (!strcmp(r[i].key, md->key)) break;
    if (i == n && n < CX_MEDIA_MAX) {
        snprintf(r[n].key, sizeof r[n].key, "%.63s", md->key);
        n++;
    }
    if (i < n) r[i].n = top + 1;
    char p[CX_PATH_MAX];
    snprintf(p, sizeof p, "%s/recientes.txt", cx_root());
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
        char p[CX_PATH_MAX + 16];
        snprintf(p, sizeof p, "%.*s/%.*s%s", 150, dir, 120, base, EXT[i]);
        struct stat st;
        if (stat(p, &st) == 0 && strlen(p) < n) {
            snprintf(out, n, "%s", p);
            return;
        }
    }
}

/* One file: a medium, or a zip with media in it. */
static bool add_file(cx_media_t *md, const char *dir, const char *name, const char *rel)
{
    memset(md, 0, sizeof *md);
    snprintf(md->path, sizeof md->path, "%.*s/%.*s", 150, dir, 160, name);
    struct stat st;
    if (stat(md->path, &st) != 0) return false;
    md->size = (uint32_t)st.st_size;
    cx_kind_t k = cx_kind_of(name);
    if (ends_with(name, ".zip")) {
        cx_zent_t *ents = cx_psram(sizeof(cx_zent_t) * 32);
        if (!ents) return false;
        int n = cx_zip_list(md->path, ents, 32), best = -1, disks = 0;
        for (int i = 0; i < n; i++) {
            int kk = cx_kind_of(ents[i].name);
            if (kk == CX_M_DISK) disks++;
            if (kind_rank(kk) > (best < 0 ? 0 : kind_rank(cx_kind_of(ents[best].name)))) best = i;
            else if (best >= 0 && kk == CX_M_DISK && cx_kind_of(ents[best].name) == CX_M_DISK &&
                     strcasecmp(ents[i].name, ents[best].name) < 0)
                best = i;                               /* disk 1 before disk 2 */
        }
        if (best >= 0) {
            k = cx_kind_of(ents[best].name);
            snprintf(md->entry, sizeof md->entry, "%s", ents[best].name);
            md->size = ents[best].usize;
            md->disks = (uint8_t)(disks > 255 ? 255 : disks);
        }
        free(ents);
        if (best < 0) return false;
    }
    if (k == CX_M_NONE) return false;
    md->kind = (uint8_t)k;
    make_key(rel, md->key, sizeof md->key);
    base_title(name, md->title, sizeof md->title);
    char base[CX_NAME_MAX];
    base_title(name, base, sizeof base);
    image_beside(dir, base, md->image, sizeof md->image);
    return true;
}

static bool skip_dir(const char *n)
{
    return n[0] == '.' || !strcasecmp(n, "bios");
}

int cx_scan(cx_media_t *out, int max)
{
    int n = 0;
    /* the machine with nothing in it, always first */
    if (n < max) {
        memset(&out[n], 0, sizeof out[n]);
        out[n].kind = CX_M_BASIC;
        snprintf(out[n].key, sizeof out[n].key, "_basic");
        snprintf(out[n].title, sizeof out[n].title, "BASIC");
        n++;
    }
    if (n < max) {
        memset(&out[n], 0, sizeof out[n]);
        out[n].kind = CX_M_BASIC128;
        snprintf(out[n].key, sizeof out[n].key, "_basic128");
        snprintf(out[n].title, sizeof out[n].title, "BASIC 7.0 (C128)");
        n++;
    }
    DIR *d = opendir(cx_root());
    if (!d) return n;
    struct dirent *e;
    char sub[CX_PATH_MAX];
    while (n < max && (e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        if (cx_kind_of(e->d_name) != CX_M_NONE || ends_with(e->d_name, ".zip")) {
            if (add_file(&out[n], cx_root(), e->d_name, e->d_name)) n++;
            continue;
        }
        if (skip_dir(e->d_name)) continue;
        snprintf(sub, sizeof sub, "%.150s/%.160s", cx_root(), e->d_name);
        DIR *d2 = opendir(sub);
        if (!d2) continue;
        struct dirent *f;
        while (n < max && (f = readdir(d2))) {
            if (f->d_name[0] == '.') continue;
            if (cx_kind_of(f->d_name) == CX_M_NONE && !ends_with(f->d_name, ".zip")) continue;
            char rel[CX_PATH_MAX];
            snprintf(rel, sizeof rel, "%.100s_%.150s", e->d_name, f->d_name);
            if (add_file(&out[n], sub, f->d_name, rel)) {
                /* a folder per game: the picture may be the folder's */
                if (!out[n].image[0]) image_beside(sub, e->d_name, out[n].image, sizeof out[n].image);
                if (!out[n].image[0]) image_beside(sub, "cover", out[n].image, sizeof out[n].image);
                n++;
            }
        }
        closedir(d2);
    }
    closedir(d);

    /* the last played first, then by name */
    recent_t *r = cx_psram(sizeof(recent_t) * CX_MEDIA_MAX);
    uint32_t top = 0;
    int nr = r ? recent_load(r, CX_MEDIA_MAX, &top) : 0;
    uint32_t *rank = cx_psram(sizeof(uint32_t) * (size_t)(n ? n : 1));
    for (int i = 0; i < n && rank; i++) {
        rank[i] = 0;
        for (int k = 0; k < nr; k++)
            if (!strcmp(r[k].key, out[i].key)) rank[i] = r[k].n;
    }
    cx_media_t tmp;
    for (int i = 3; i < n && rank; i++) {
        for (int j = i; j > 2; j--) {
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

uint8_t *cx_media_read(const cx_media_t *md, uint32_t *len)
{
    if (!md->entry[0]) return read_file(md->path, len);
    cx_zent_t *ents = cx_psram(sizeof(cx_zent_t) * 32);
    if (!ents) return NULL;
    int n = cx_zip_list(md->path, ents, 32);
    uint8_t *p = NULL;
    for (int i = 0; i < n; i++) {
        if (strcmp(ents[i].name, md->entry)) continue;
        p = cx_zip_read(md->path, &ents[i]);
        if (p) *len = ents[i].usize;
        break;
    }
    free(ents);
    return p;
}

int cx_media_siblings(const cx_media_t *md, cx_media_t *out, int max)
{
    int n = 0;
    if (md->entry[0]) {
        cx_zent_t *ents = cx_psram(sizeof(cx_zent_t) * 32);
        if (!ents) return 0;
        int ne = cx_zip_list(md->path, ents, 32);
        for (int i = 0; i < ne && n < max; i++) {
            int k = cx_kind_of(ents[i].name);
            if (k != CX_M_DISK && k != CX_M_TAPE && k != CX_M_T64) continue;
            out[n] = *md;
            snprintf(out[n].entry, sizeof out[n].entry, "%s", ents[i].name);
            out[n].kind = (uint8_t)k;
            base_title(ents[i].name, out[n].title, sizeof out[n].title);
            char k2[CX_NAME_MAX * 2];
            snprintf(k2, sizeof k2, "%.40s_%.60s", md->key, out[n].title);
            make_key(k2, out[n].key, sizeof out[n].key);
            n++;
        }
        free(ents);
        return n;
    }
    /* the disks in the same folder */
    char dir[CX_PATH_MAX];
    snprintf(dir, sizeof dir, "%s", md->path);
    char *sl = strrchr(dir, '/');
    if (!sl) return 0;
    *sl = 0;
    DIR *d = opendir(dir);
    if (!d) return 0;
    struct dirent *e;
    while (n < max && (e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        int k = cx_kind_of(e->d_name);
        if (k != CX_M_DISK && k != CX_M_TAPE && k != CX_M_T64) continue;
        char rel[CX_PATH_MAX];
        snprintf(rel, sizeof rel, "%.150s", e->d_name);
        if (add_file(&out[n], dir, e->d_name, rel)) n++;
    }
    closedir(d);
    return n;
}

void cx_save_path(const char *key, const char *ext, char *out, size_t n)
{
    snprintf(out, n, "%s/.save/%.60s.%s", cx_root(), key, ext);
}

/* ---------------------------------------------------------------------------
 * The ROMs
 * ------------------------------------------------------------------------ */

enum { R_KERNAL, R_BASIC, R_CHARGEN, R_1541, R_BASICLO, R_BASICHI, R_KERNAL128, R_CHAR128, R_N };
static const uint32_t ROM_SIZE[R_N] = { 8192, 8192, 4096, 16384, 16384, 16384, 16384, 8192 };

static int rom_kind(const char *name, long size)
{
    /* by name, and the size tells the C64's from the C128's */
    if (contains_ci(name, "1541") || contains_ci(name, "dos15") || contains_ci(name, "drive"))
        return size == 16384 || size == 32768 ? R_1541 : -1;
    if (contains_ci(name, "basiclo") || contains_ci(name, "318018")) return size == 16384 ? R_BASICLO : -1;
    if (contains_ci(name, "basichi") || contains_ci(name, "318019")) return size == 16384 ? R_BASICHI : -1;
    if (contains_ci(name, "kernal") || contains_ci(name, "kernel") || contains_ci(name, "901227") ||
        contains_ci(name, "318020") || contains_ci(name, "318023"))
        return size == 8192 ? R_KERNAL : size == 16384 ? R_KERNAL128 : -1;
    if (contains_ci(name, "basic") || contains_ci(name, "901226")) return size == 8192 ? R_BASIC : -1;
    if (contains_ci(name, "char") || contains_ci(name, "901225") || contains_ci(name, "390059"))
        return size == 4096 ? R_CHARGEN : size == 8192 ? R_CHAR128 : -1;
    return -1;
}

static void rom_scan(char paths[R_N][CX_PATH_MAX], bool *open)
{
    for (int i = 0; i < R_N; i++) paths[i][0] = 0;
    *open = false;
    char dir[CX_PATH_MAX];
    snprintf(dir, sizeof dir, "%s/bios", cx_root());
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char p[CX_PATH_MAX];
        snprintf(p, sizeof p, "%.150s/%.160s", dir, e->d_name);
        struct stat st;
        if (stat(p, &st) != 0) continue;
        int k = rom_kind(e->d_name, (long)st.st_size);
        if (k < 0) continue;
        bool is_open = contains_ci(e->d_name, "open") || contains_ci(e->d_name, "generic") ||
                       contains_ci(e->d_name, "mega65");
        /* the original ROMs win over the Open ROMs when both are there */
        if (paths[k][0] && is_open) continue;
        snprintf(paths[k], CX_PATH_MAX, "%s", p);
        if (k == R_KERNAL) *open = is_open;
    }
    closedir(d);
}

void cx_roms_check128(char *missing, size_t n)
{
    char paths[R_N][CX_PATH_MAX];
    bool open;
    rom_scan(paths, &open);
    static const char *const NAMES[4] = { "BASIC LO", "BASIC HI", "KERNAL 128", "CHARGEN 128" };
    missing[0] = 0;
    for (int i = 0; i < 4; i++) {
        if (paths[R_BASICLO + i][0]) continue;
        size_t l = strlen(missing);
        snprintf(missing + l, n - l, "%s%s", l ? ", " : "", NAMES[i]);
    }
}

void cx_roms_check(char *missing, size_t n, bool *have_1541, bool *open_roms)
{
    char paths[R_N][CX_PATH_MAX];
    bool open;
    rom_scan(paths, &open);
    static const char *const NAMES[3] = { "KERNAL", "BASIC", "CHARGEN" };
    missing[0] = 0;
    for (int i = 0; i < 3; i++) {
        if (paths[i][0]) continue;
        size_t l = strlen(missing);
        snprintf(missing + l, n - l, "%s%s", l ? ", " : "", NAMES[i]);
    }
    if (have_1541) *have_1541 = paths[R_1541][0] != 0;
    if (open_roms) *open_roms = open;
}

bool cx_roms_load(cx_roms_t *r, bool c128)
{
    memset(r, 0, sizeof *r);
    char paths[R_N][CX_PATH_MAX];
    rom_scan(paths, &r->open);
    uint8_t **dst[R_N] = { &r->kernal, &r->basic, &r->chargen, &r->d1541,
                           &r->basiclo, &r->basichi, &r->kernal128, &r->chargen128 };
    for (int i = 0; i < R_N; i++) {
        if (!paths[i][0] || (i >= R_BASICLO && !c128)) continue;
        uint32_t len = 0;
        uint8_t *b = read_file(paths[i], &len);
        if (b && len == 32768 && i == R_1541) {
            /* a 1541-II style 32 KB image: the ROM is its second half */
            memmove(b, b + 16384, 16384);
            len = 16384;
        }
        if (!b || len != ROM_SIZE[i]) {
            free(b);
            aos_hal_log(CX_TAG, "ROM %s: wrong size", paths[i]);
            continue;
        }
        *dst[i] = b;
    }
    cx_roms_check(r->missing, sizeof r->missing, NULL, NULL);
    cx_roms_check128(r->missing128, sizeof r->missing128);
    if (c128) return r->basiclo && r->basichi && r->kernal128 && r->chargen128;
    return r->kernal && r->basic && r->chargen;
}

void cx_roms_free(cx_roms_t *r)
{
    free(r->kernal);
    free(r->basic);
    free(r->chargen);
    free(r->d1541);
    free(r->basiclo);
    free(r->basichi);
    free(r->kernal128);
    free(r->chargen128);
    memset(r, 0, sizeof *r);
}

/* ---------------------------------------------------------------------------
 * Settings
 * ------------------------------------------------------------------------ */

void cx_cfg_default(cx_cfg_t *c)
{
    memset(c, 0, sizeof *c);
    c->palette = CX_PAL_PEPTO;
    c->border = CX_BORDER_SMALL;
    c->scan = 0;
    c->crt = 0;
    c->blur = 0;
    c->bright = 100;
    c->sat = 100;
    c->scale = CX_SCALE_FIT;
    c->ntsc = 0;
    c->sid8580 = 0;
    c->drive = CX_DRIVE_FAST;
    c->warp = 1;
    c->volume = 3;
    c->port = 2;
    c->kbd = CX_KBD_AUTO;
    c->btn[CX_BTN_B] = C64K_SPACE;
    c->btn[CX_BTN_L] = C64K_F1;
    c->btn[CX_BTN_R] = C64K_RUNSTOP;
    c->size = 1;
}

static const struct {
    const char *name;
    uint32_t c[16];
} PALETTES[CX_PAL_N] = {
    [CX_PAL_PEPTO] = { N_("Pepto (PAL)"),
        { 0x000000, 0xFFFFFF, 0x68372B, 0x70A4B2, 0x6F3D86, 0x588D43, 0x352879, 0xB8C76F,
          0x6F4F25, 0x433900, 0x9A6759, 0x444444, 0x6C6C6C, 0x9AD284, 0x6C5EB5, 0x959595 } },
    [CX_PAL_COLODORE] = { N_("Colodore"),
        { 0x000000, 0xFFFFFF, 0x813338, 0x75CEC8, 0x8E3C97, 0x56AC4D, 0x2E2C9B, 0xEDF171,
          0x8E5029, 0x553800, 0xC46C71, 0x4A4A4A, 0x7B7B7B, 0xA9FF9F, 0x706DEB, 0xB2B2B2 } },
    [CX_PAL_COMMUNITY] = { N_("Colores de la comunidad"),
        { 0x000000, 0xFFFFFF, 0xAF2A29, 0x62D8CC, 0xB03FB6, 0x4AC64A, 0x3739C4, 0xE4ED4E,
          0xB6591C, 0x683808, 0xEA746C, 0x4D4D4D, 0x848484, 0xA6FA9E, 0x707CE6, 0xB6B6B5 } },
    [CX_PAL_NTSC] = { N_("Pepto (NTSC)"),
        { 0x000000, 0xFFFFFF, 0x67372B, 0x70A3B1, 0x6F3D86, 0x588C42, 0x342879, 0xB7C66E,
          0x6F4E25, 0x423800, 0x996659, 0x434343, 0x6B6B6B, 0x9AD183, 0x6B5EB5, 0x959595 } },
    [CX_PAL_GREEN] = { N_("Monitor verde"), { 0 } },
    [CX_PAL_AMBER] = { N_("Monitor ámbar"), { 0 } },
    [CX_PAL_GREY] = { N_("Blanco y negro"), { 0 } },
};

const char *cx_palette_name(int p)
{
    return p >= 0 && p < CX_PAL_N ? PALETTES[p].name : "";
}

const uint32_t *cx_palette(int p)
{
    static uint32_t mono[16];
    if (p < 0 || p >= CX_PAL_N) p = 0;
    if (p < CX_PAL_GREEN) return PALETTES[p].c;
    /* a monochrome monitor: Pepto's colours' brightness, in its phosphor */
    uint32_t tint = p == CX_PAL_GREEN ? 0x40FF70 : p == CX_PAL_AMBER ? 0xFFB020 : 0xFFFFFF;
    for (int i = 0; i < 16; i++) {
        uint32_t c = PALETTES[CX_PAL_PEPTO].c[i];
        int y = (int)((c >> 16) * 30 + ((c >> 8) & 255) * 59 + (c & 255) * 11) / 100;
        mono[i] = (uint32_t)(((tint >> 16) * y / 255) << 16 | (((tint >> 8) & 255) * y / 255) << 8 |
                             ((tint & 255) * y / 255));
    }
    return mono;
}

static void cfg_path(const char *key, char *out, size_t n)
{
    if (key) snprintf(out, n, "%s/.cfg/%.60s.txt", cx_root(), key);
    else snprintf(out, n, "%s/ajustes.txt", cx_root());
}

static uint8_t clampv(long v, long lo, long hi) { return (uint8_t)(v < lo ? lo : v > hi ? hi : v); }

static bool cfg_read(const char *path, cx_cfg_t *c)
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
        if (!strcmp(k, "palette")) c->palette = clampv(v, 0, CX_PAL_N - 1);
        else if (!strcmp(k, "border")) c->border = clampv(v, 0, 2);
        else if (!strcmp(k, "scan")) c->scan = clampv(v, 0, 2);
        else if (!strcmp(k, "crt")) c->crt = clampv(v, 0, 1);
        else if (!strcmp(k, "blur")) c->blur = clampv(v, 0, 1);
        else if (!strcmp(k, "bright")) c->bright = clampv(v, 60, 140);
        else if (!strcmp(k, "sat")) c->sat = clampv(v, 0, 150);
        else if (!strcmp(k, "scale")) c->scale = clampv(v, 0, 1);
        else if (!strcmp(k, "ntsc")) c->ntsc = clampv(v, 0, 1);
        else if (!strcmp(k, "sid8580")) c->sid8580 = clampv(v, 0, 1);
        else if (!strcmp(k, "drive")) c->drive = clampv(v, 0, 1);
        else if (!strcmp(k, "warp")) c->warp = clampv(v, 0, 1);
        else if (!strcmp(k, "volume")) c->volume = clampv(v, 0, 4);
        else if (!strcmp(k, "port")) c->port = clampv(v, 1, 2);
        else if (!strcmp(k, "kbd")) c->kbd = clampv(v, 0, 2);
        else if (!strcmp(k, "btn_b")) c->btn[CX_BTN_B] = (uint8_t)v;
        else if (!strcmp(k, "btn_l")) c->btn[CX_BTN_L] = (uint8_t)v;
        else if (!strcmp(k, "btn_r")) c->btn[CX_BTN_R] = (uint8_t)v;
        else if (!strcmp(k, "size")) c->size = clampv(v, 0, CX_SIZE_HIDDEN);
        else if (!strcmp(k, "c128")) c->c128 = clampv(v, 0, 1);
        else if (!strcmp(k, "eighty")) c->eighty = clampv(v, 0, 1);
    }
    fclose(f);
    return true;
}

bool cx_cfg_load(const char *key, cx_cfg_t *c)
{
    char p[CX_PATH_MAX];
    cx_cfg_default(c);
    cfg_path(NULL, p, sizeof p);
    cfg_read(p, c);
    if (!key) return false;
    cfg_path(key, p, sizeof p);
    return cfg_read(p, c);
}

void cx_cfg_save(const char *key, const cx_cfg_t *c, bool own)
{
    char p[CX_PATH_MAX];
    if (!own && key) {
        cfg_path(key, p, sizeof p);
        remove(p);
    }
    cfg_path(own ? key : NULL, p, sizeof p);
    FILE *f = fopen(p, "w");
    if (!f) {
        aos_hal_log(CX_TAG, "cannot write %s", p);
        return;
    }
    fprintf(f, "palette=%d\nborder=%d\nscan=%d\ncrt=%d\nblur=%d\nbright=%d\nsat=%d\nscale=%d\n", c->palette,
            c->border, c->scan, c->crt, c->blur, c->bright, c->sat, c->scale);
    fprintf(f, "ntsc=%d\nsid8580=%d\ndrive=%d\nwarp=%d\nvolume=%d\nport=%d\nkbd=%d\n", c->ntsc, c->sid8580,
            c->drive, c->warp, c->volume, c->port, c->kbd);
    fprintf(f, "btn_b=%d\nbtn_l=%d\nbtn_r=%d\nsize=%d\nc128=%d\neighty=%d\n", c->btn[CX_BTN_B], c->btn[CX_BTN_L],
            c->btn[CX_BTN_R], c->size, c->c128, c->eighty);
    fclose(f);
}
