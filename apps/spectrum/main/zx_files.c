/*
 * P4OS - ZX Spectrum: the card.
 *
 *   /sdcard/spectrum/
 *       *.tap *.tzx            tapes
 *       *.z80 *.sna            snapshots
 *       *.dsk                  +3 disks
 *       *.zip                  any of those inside (each one it holds)
 *                              (also one folder down: a folder per game)
 *       ajustes.txt            the settings
 *       recientes.txt          the order they were last played in
 *       .cfg/<game>.txt        a program's own settings, when it has them
 *       .save/<game>.st        where it was left (the machine's state)
 *       .save/<game>.dsk       a disk as the program left it (what it wrote)
 *       .cache/<game>.scr      its picture: the SCREEN$ the tape loads, or
 *                              the screen of the snapshot (.no: it has none)
 *
 * The settings live in files and not in the board's preferences, whose
 * keys stop at 15 characters and which the portal cannot read.
 */
#include "zx.h"
#include "zx_tape.h"
#include "zx_snap.h"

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

void *zx_psram(size_t n)
{
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
    return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return malloc(n);
#endif
}

static char s_root[96];

const char *zx_root(void)
{
    if (!s_root[0]) {
        const char *sd = aos_hal_path_sd_root();
        snprintf(s_root, sizeof s_root, "%s/spectrum", sd ? sd : ".");
    }
    return s_root;
}

static void mk(const char *sub)
{
    char p[ZX_PATH_MAX];
    snprintf(p, sizeof p, "%s%s%s", zx_root(), sub ? "/" : "", sub ? sub : "");
    if (mkdir(p, 0775) != 0 && errno != EEXIST) aos_hal_log(ZX_TAG, "cannot make %s", p);
}

void zx_folders_make(void)
{
    mk(NULL);
    mk(".cfg");
    mk(".save");
    mk(".cache");
}

/* ---------------------------------------------------------------------------
 * The ROMs
 * ------------------------------------------------------------------------ */

extern const unsigned char zx_rom_48[16384], zx_rom_128_0[16384], zx_rom_128_1[16384];
extern const unsigned char zx_rom_plus2_0[16384], zx_rom_plus2_1[16384];
extern const unsigned char zx_rom_plus3_0[16384], zx_rom_plus3_1[16384], zx_rom_plus3_2[16384],
    zx_rom_plus3_3[16384];

void zx_roms(zx_model_t m, const uint8_t *rom[4])
{
    switch (m) {
    case ZX_48K: rom[0] = rom[1] = rom[2] = rom[3] = zx_rom_48; break;
    case ZX_128K: rom[0] = zx_rom_128_0; rom[1] = zx_rom_128_1; rom[2] = rom[0]; rom[3] = rom[1]; break;
    case ZX_PLUS2: rom[0] = zx_rom_plus2_0; rom[1] = zx_rom_plus2_1; rom[2] = rom[0]; rom[3] = rom[1]; break;
    default:
        rom[0] = zx_rom_plus3_0;
        rom[1] = zx_rom_plus3_1;
        rom[2] = zx_rom_plus3_2;
        rom[3] = zx_rom_plus3_3;
        break;
    }
}

/* ---------------------------------------------------------------------------
 * Small helpers
 * ------------------------------------------------------------------------ */

static bool ends_with(const char *s, const char *ext)
{
    size_t n = strlen(s), e = strlen(ext);
    return n > e && !strcasecmp(s + n - e, ext);
}

static int kind_of(const char *name)
{
    if (ends_with(name, ".tap")) return ZX_K_TAP;
    if (ends_with(name, ".tzx")) return ZX_K_TZX;
    if (ends_with(name, ".z80")) return ZX_K_Z80;
    if (ends_with(name, ".sna")) return ZX_K_SNA;
    if (ends_with(name, ".dsk")) return ZX_K_DSK;
    return ZX_K_NONE;
}

const char *zx_kind_name(int kind)
{
    static const char *const N[] = { "", "TAP", "TZX", "Z80", "SNA", "DSK" };
    return kind >= 0 && kind <= ZX_K_DSK ? N[kind] : "";
}

/* a name for files: letters, digits, '-' and '_' */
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

/* the title from a file's name: no extension, '_' as spaces */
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
    for (char *p = out; *p; p++)
        if (*p == '_') *p = ' ';
}

static long file_size(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 ? (long)st.st_size : -1;
}

static uint8_t *read_file(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *p = n > 0 && n < 8 * 1024 * 1024 ? zx_psram((size_t)n + 1) : NULL;
    if (p && fread(p, 1, (size_t)n, f) != (size_t)n) {
        free(p);
        p = NULL;
    }
    fclose(f);
    if (p) *len = (size_t)n;
    return p;
}

uint8_t *zx_game_read(const zx_game_t *g, size_t *len)
{
    if (!g->inner[0]) return read_file(g->path, len);
    zx_zent_t ents[32];
    int n = zx_zip_list(g->path, ents, 32);
    for (int i = 0; i < n; i++) {
        if (strcmp(ents[i].name, g->inner) != 0) continue;
        uint8_t *p = zx_zip_read(g->path, &ents[i]);
        if (p) *len = ents[i].usize;
        return p;
    }
    return NULL;
}

void zx_save_path(const zx_game_t *g, const char *ext, char *out, size_t n)
{
    snprintf(out, n, "%s/.save/%.60s.%s", zx_root(), g->key, ext);
}

void zx_basic_game(zx_game_t *g, zx_model_t m)
{
    static const char *const KEYS[ZX_MODEL_N] = { "_basic_48", "_basic_128", "_basic_plus2", "_basic_plus2a",
                                                  "_basic_plus3" };
    memset(g, 0, sizeof *g);
    g->basic = (int8_t)m;
    snprintf(g->key, sizeof g->key, "%s", KEYS[m]);
    snprintf(g->title, sizeof g->title, "ZX Spectrum %s", zx_model_name(m));
}

/* ---------------------------------------------------------------------------
 * The pictures
 * ------------------------------------------------------------------------ */

static void shot_path(const zx_game_t *g, const char *ext, char *out, size_t n)
{
    snprintf(out, n, "%s/.cache/%.60s.%s", zx_root(), g->key, ext);
}

bool zx_shot_read(const zx_game_t *g, uint8_t *scr)
{
    char p[ZX_PATH_MAX];
    shot_path(g, "scr", p, sizeof p);
    FILE *f = fopen(p, "rb");
    if (!f) return false;
    bool ok = fread(scr, 1, 6912, f) == 6912;
    fclose(f);
    return ok;
}

/* looks for the program's picture once and leaves it (or that there is
 * none) in the cache */
static void shot_find(zx_game_t *g)
{
    char p[ZX_PATH_MAX], no[ZX_PATH_MAX];
    shot_path(g, "scr", p, sizeof p);
    shot_path(g, "no", no, sizeof no);
    if (file_size(p) == 6912) {
        g->shot = true;
        return;
    }
    if (file_size(no) >= 0 || g->kind == ZX_K_DSK) return;
    size_t n = 0;
    uint8_t *d = zx_game_read(g, &n);
    uint8_t *scr = zx_psram(6912);
    bool ok = false;
    if (d && scr) {
        if (g->kind == ZX_K_TAP || g->kind == ZX_K_TZX) ok = zx_tape_find_screen(d, n, g->kind == ZX_K_TZX, scr);
        else ok = zx_snap_screen(d, n, g->kind == ZX_K_SNA, scr);
    }
    FILE *f = fopen(ok ? p : no, "wb");
    if (f) {
        if (ok) fwrite(scr, 1, 6912, f);
        fclose(f);
    }
    g->shot = ok;
    free(d);
    free(scr);
}

/* ---------------------------------------------------------------------------
 * The list
 * ------------------------------------------------------------------------ */

typedef struct { char key[ZX_NAME_MAX]; uint32_t n; } recent_t;

static int recent_load(recent_t *r, int max, uint32_t *top)
{
    char p[ZX_PATH_MAX];
    snprintf(p, sizeof p, "%s/recientes.txt", zx_root());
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

void zx_recent_touch(const zx_game_t *g)
{
    if (g->basic >= 0) return;
    recent_t *r = zx_psram(sizeof(recent_t) * ZX_GAMES_MAX);
    if (!r) return;
    uint32_t top;
    int n = recent_load(r, ZX_GAMES_MAX, &top);
    int i;
    for (i = 0; i < n; i++)
        if (!strcmp(r[i].key, g->key)) break;
    if (i == n && n < ZX_GAMES_MAX) {
        snprintf(r[n].key, sizeof r[n].key, "%.63s", g->key);
        n++;
    }
    if (i < n) r[i].n = top + 1;
    char p[ZX_PATH_MAX];
    snprintf(p, sizeof p, "%s/recientes.txt", zx_root());
    FILE *f = fopen(p, "w");
    if (f) {
        for (int k = 0; k < n; k++) fprintf(f, "%s=%u\n", r[k].key, (unsigned)r[k].n);
        fclose(f);
    }
    free(r);
}

static int add_zip(zx_game_t *out, int n, int max, const char *path, const char *rel)
{
    zx_zent_t ents[32];
    int ne = zx_zip_list(path, ents, 32);
    int found = 0;
    for (int i = 0; i < ne && n < max && found < 8; i++) {
        int k = kind_of(ents[i].name);
        if (!k || ents[i].usize > 4 * 1024 * 1024) continue;
        const char *b = strrchr(ents[i].name, '/');
        b = b ? b + 1 : ents[i].name;
        if (b[0] == '.') continue;
        zx_game_t *g = &out[n];
        memset(g, 0, sizeof *g);
        g->basic = -1;
        g->kind = (uint8_t)k;
        snprintf(g->path, sizeof g->path, "%.300s", path);
        snprintf(g->inner, sizeof g->inner, "%.127s", ents[i].name);
        char r[ZX_PATH_MAX];
        snprintf(r, sizeof r, "%.150s_%.120s", rel, b);
        make_key(r, g->key, sizeof g->key);
        base_title(found ? b : rel, g->title, sizeof g->title);
        if (found == 1) base_title(out[n - 1].inner, out[n - 1].title, sizeof out[n - 1].title);
        n++;
        found++;
    }
    return n;
}

static int add_dir(zx_game_t *out, int n, int max, const char *dir, const char *rel, int depth)
{
    DIR *d = opendir(dir);
    if (!d) return n;
    struct dirent *e;
    while (n < max && (e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char p[ZX_PATH_MAX];
        snprintf(p, sizeof p, "%.190s/%.120s", dir, e->d_name);
        char r[ZX_PATH_MAX];
        if (rel[0]) snprintf(r, sizeof r, "%.120s/%.120s", rel, e->d_name);
        else snprintf(r, sizeof r, "%.200s", e->d_name);
        struct stat st;
        if (stat(p, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (depth == 0) n = add_dir(out, n, max, p, r, 1);
            continue;
        }
        if (ends_with(e->d_name, ".zip")) {
            n = add_zip(out, n, max, p, r);
            continue;
        }
        int k = kind_of(e->d_name);
        if (!k) continue;
        zx_game_t *g = &out[n];
        memset(g, 0, sizeof *g);
        g->basic = -1;
        g->kind = (uint8_t)k;
        snprintf(g->path, sizeof g->path, "%.300s", p);
        make_key(r, g->key, sizeof g->key);
        base_title(e->d_name, g->title, sizeof g->title);
        n++;
    }
    closedir(d);
    return n;
}

static int cmp_games(const void *a, const void *b)
{
    const zx_game_t *x = a, *y = b;
    if (x->played != y->played) return x->played > y->played ? -1 : 1;
    return strcasecmp(x->title, y->title);
}

int zx_scan(zx_game_t *out, int max)
{
    int n = add_dir(out, 0, max, zx_root(), "", 0);
    recent_t *r = zx_psram(sizeof(recent_t) * ZX_GAMES_MAX);
    if (r) {
        uint32_t top;
        int nr = recent_load(r, ZX_GAMES_MAX, &top);
        for (int i = 0; i < n; i++) {
            for (int k = 0; k < nr; k++) {
                if (!strcmp(r[k].key, out[i].key)) {
                    out[i].played = r[k].n;
                    break;
                }
            }
        }
        free(r);
    }
    qsort(out, (size_t)n, sizeof out[0], cmp_games);
    for (int i = 0; i < n; i++) shot_find(&out[i]);
    return n;
}

/* ---------------------------------------------------------------------------
 * Settings
 * ------------------------------------------------------------------------ */

void zx_cfg_default(zx_cfg_t *c)
{
    memset(c, 0, sizeof *c);
    c->palette = ZX_PAL_NORMAL;
    c->scan = 0;
    c->mask = 0;
    c->bright = 100;
    c->border = ZX_BRD_NORMAL;
    c->scale = ZX_SCALE_FILL;
    c->model = ZX_MODEL_AUTO;
    c->joy = ZX_JOY_KEMPSTON;
    c->key_b = ZXK_SPACE;
    c->key_l = ZXK_NONE;
    c->key_r = ZXK_ENTER;
    c->fast = 1;
    c->tape_snd = 1;
    c->volume = 3;
    c->osk = ZX_OSK_NO_HW;
    c->touch_joy = 1;
}

static const struct {
    const char *name;
    uint32_t c[16];
} PALETTES[ZX_PAL_N] = {
    [ZX_PAL_NORMAL] = { N_("Normal"), {
        0x000000, 0x0000D7, 0xD70000, 0xD700D7, 0x00D700, 0x00D7D7, 0xD7D700, 0xD7D7D7,
        0x000000, 0x0000FF, 0xFF0000, 0xFF00FF, 0x00FF00, 0x00FFFF, 0xFFFF00, 0xFFFFFF } },
    [ZX_PAL_VIVID] = { N_("Viva"), {
        0x000000, 0x1D22E0, 0xE21F24, 0xE226E8, 0x22D62A, 0x24D7DC, 0xDCD82A, 0xD8D8D8,
        0x000000, 0x2C30FF, 0xFF2C30, 0xFF34FF, 0x34FF3C, 0x3CFFFF, 0xFFFF3C, 0xFFFFFF } },
    [ZX_PAL_SOFT] = { N_("Televisor"), {
        0x101018, 0x2A2EA8, 0xA83A34, 0xA03CA0, 0x3A9C3E, 0x3A9EA4, 0xA6A23E, 0xB4B0A8,
        0x101018, 0x4448E0, 0xE05248, 0xD856D8, 0x52D458, 0x56D6DC, 0xE0DA58, 0xF0EDE4 } },
    [ZX_PAL_GREY] = { N_("Grises"), {
        0x000000, 0x1E1E1E, 0x3F3F3F, 0x5A5A5A, 0x7A7A7A, 0x959595, 0xB4B4B4, 0xCDCDCD,
        0x000000, 0x242424, 0x4C4C4C, 0x6D6D6D, 0x939393, 0xB4B4B4, 0xDADADA, 0xFFFFFF } },
    [ZX_PAL_GREEN] = { N_("Fósforo verde"), {
        0x001200, 0x05300A, 0x0C5014, 0x12681C, 0x1A8826, 0x20A02E, 0x28C038, 0x30D840,
        0x001200, 0x063A0C, 0x0E5E18, 0x168022, 0x20A82E, 0x28C638, 0x32EC46, 0x46FF5A } },
    [ZX_PAL_AMBER] = { N_("Ámbar"), {
        0x140800, 0x3A1E00, 0x5E3200, 0x7A4200, 0x9E5600, 0xBA6600, 0xDC7A00, 0xF08A00,
        0x140800, 0x482600, 0x703C00, 0x925000, 0xBC6800, 0xDC7A00, 0xFF9200, 0xFFB030 } },
};

const char *zx_palette_name(int p)
{
    return p >= 0 && p < ZX_PAL_N ? PALETTES[p].name : "";
}

void zx_palette(int p, uint32_t out[16])
{
    if (p < 0 || p >= ZX_PAL_N) p = 0;
    memcpy(out, PALETTES[p].c, sizeof PALETTES[p].c);
}

static void cfg_path(const char *game_key, char *out, size_t n)
{
    if (game_key) snprintf(out, n, "%s/.cfg/%.60s.txt", zx_root(), game_key);
    else snprintf(out, n, "%s/ajustes.txt", zx_root());
}

static uint8_t clamp(long v, long lo, long hi)
{
    return (uint8_t)(v < lo ? lo : v > hi ? hi : v);
}

static bool cfg_read(const char *path, zx_cfg_t *c)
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
        if (!strcmp(k, "palette")) c->palette = clamp(v, 0, ZX_PAL_N - 1);
        else if (!strcmp(k, "scan")) c->scan = clamp(v, 0, 2);
        else if (!strcmp(k, "mask")) c->mask = clamp(v, 0, 2);
        else if (!strcmp(k, "bright")) c->bright = clamp(v, 60, 140);
        else if (!strcmp(k, "border")) c->border = clamp(v, 0, ZX_BRD_N - 1);
        else if (!strcmp(k, "scale")) c->scale = v ? ZX_SCALE_FILL : ZX_SCALE_INT;
        else if (!strcmp(k, "model")) c->model = v >= 0 && v < ZX_MODEL_N ? (uint8_t)v : ZX_MODEL_AUTO;
        else if (!strcmp(k, "joy")) c->joy = clamp(v, 0, ZX_JOY_N - 1);
        else if (!strcmp(k, "key_b")) c->key_b = clamp(v, 0, 255);
        else if (!strcmp(k, "key_l")) c->key_l = clamp(v, 0, 255);
        else if (!strcmp(k, "key_r")) c->key_r = clamp(v, 0, 255);
        else if (!strcmp(k, "fast")) c->fast = v != 0;
        else if (!strcmp(k, "tape_snd")) c->tape_snd = v != 0;
        else if (!strcmp(k, "volume")) c->volume = clamp(v, 0, 4);
        else if (!strcmp(k, "osk")) c->osk = clamp(v, 0, 2);
        else if (!strcmp(k, "touch_joy")) c->touch_joy = v != 0;
    }
    fclose(f);
    return true;
}

bool zx_cfg_load(const char *game_key, zx_cfg_t *c)
{
    char p[ZX_PATH_MAX];
    zx_cfg_default(c);
    cfg_path(NULL, p, sizeof p);
    cfg_read(p, c);
    if (!game_key) return false;
    cfg_path(game_key, p, sizeof p);
    return cfg_read(p, c);
}

void zx_cfg_save(const char *game_key, const zx_cfg_t *c, bool own)
{
    char p[ZX_PATH_MAX];
    if (!own && game_key) {
        cfg_path(game_key, p, sizeof p);
        remove(p);
    }
    cfg_path(own ? game_key : NULL, p, sizeof p);
    FILE *f = fopen(p, "w");
    if (!f) {
        aos_hal_log(ZX_TAG, "cannot write %s", p);
        return;
    }
    fprintf(f, "palette=%d\nscan=%d\nmask=%d\nbright=%d\nborder=%d\nscale=%d\n", c->palette, c->scan, c->mask,
            c->bright, c->border, c->scale);
    fprintf(f, "model=%d\njoy=%d\nkey_b=%d\nkey_l=%d\nkey_r=%d\nfast=%d\ntape_snd=%d\nvolume=%d\n",
            c->model == ZX_MODEL_AUTO ? -1 : c->model, c->joy, c->key_b, c->key_l, c->key_r, c->fast, c->tape_snd,
            c->volume);
    fprintf(f, "osk=%d\ntouch_joy=%d\n", c->osk, c->touch_joy);
    fclose(f);
}
