/*
 * P4OS - Arduboy: the card.
 *
 *   /sdcard/arduboy/
 *       *.hex, *.arduboy       the games (also one folder down: a folder
 *                              per game, with its pictures beside it)
 *       ajustes.txt            the picture's and the console's settings
 *       recientes.txt          the order they were last played in
 *       .cfg/<game>.txt        a game's own settings, when it has them
 *       .save/<game>.eep       its EEPROM (1 KB, as the Arduboy's)
 *       .save/<game>.fxs       its save area in the FX flash
 *       .save/<game>.st        where it was left (the machine's state)
 *       .cache/<game>.png      the picture taken out of a package
 *
 * An .arduboy package is a zip with an info.json (title, author, the
 * binaries with their FX data and save) beside the .hex and its pictures.
 * The settings live in files and not in the board's preferences, whose
 * keys stop at 15 characters and which the portal cannot read.
 */
#include "ab.h"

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

void *ab_psram(size_t n)
{
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
    return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return malloc(n);
#endif
}

static char s_root[96];

const char *ab_root(void)
{
    if (!s_root[0]) {
        const char *sd = aos_hal_path_sd_root();
        snprintf(s_root, sizeof s_root, "%s/arduboy", sd ? sd : ".");
    }
    return s_root;
}

static void mk(const char *sub)
{
    char p[AB_PATH_MAX];
    snprintf(p, sizeof p, "%s%s%s", ab_root(), sub ? "/" : "", sub ? sub : "");
    if (mkdir(p, 0775) != 0 && errno != EEXIST) aos_hal_log(AB_TAG, "cannot make %s", p);
}

void ab_folders_make(void)
{
    mk(NULL);
    mk(".cfg");
    mk(".save");
    mk(".cache");
}

/* ---------------------------------------------------------------------------
 * Small helpers
 * ------------------------------------------------------------------------ */

static bool ends_with(const char *s, const char *ext)
{
    size_t n = strlen(s), e = strlen(ext);
    return n > e && !strcasecmp(s + n - e, ext);
}

/* strcasestr is not in the firmware's table */
static bool contains_ci(const char *s, const char *w)
{
    size_t n = strlen(w);
    for (; *s; s++)
        if (!strncasecmp(s, w, n)) return true;
    return false;
}

static bool is_image(const char *n)
{
    return ends_with(n, ".png") || ends_with(n, ".jpg") || ends_with(n, ".jpeg") || ends_with(n, ".bmp");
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

static void base_title(const char *name, char *out, size_t n)
{
    size_t l = strlen(name);
    if (l >= n) l = n - 1;
    memcpy(out, name, l);
    out[l] = 0;
    char *dot = strrchr(out, '.');
    if (dot && dot != out) *dot = 0;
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
    uint8_t *p = n >= 0 ? ab_psram((size_t)n + 1) : NULL;
    if (p && fread(p, 1, (size_t)n, f) != (size_t)n) {
        free(p);
        p = NULL;
    }
    fclose(f);
    if (p) {
        p[n] = 0;
        *len = (size_t)n;
    }
    return p;
}

/* ---------------------------------------------------------------------------
 * info.json: a few strings, found by their depth (1 the package's own
 * fields, 3 those of the binaries' objects). Not a JSON parser: enough to
 * pick strings out of a well-formed file.
 * ------------------------------------------------------------------------ */

static const char *json_string(const char *p, char *out, size_t n)
{
    /* p at the opening quote */
    size_t j = 0;
    p++;
    while (*p && *p != '"') {
        char c = *p++;
        if (c == '\\' && *p) {
            c = *p++;
            if (c == 'n') c = ' ';
            else if (c == 't') c = ' ';
            else if (c == 'u') {
                /* \uXXXX: kept only when ASCII */
                unsigned v = 0;
                for (int i = 0; i < 4 && *p; i++, p++) {
                    char h = *p;
                    v = v * 16 + (unsigned)(h >= '0' && h <= '9' ? h - '0' : (h | 32) - 'a' + 10);
                }
                c = v < 128 ? (char)v : '?';
            }
        }
        if (j + 1 < n) out[j++] = c;
    }
    out[j] = 0;
    return *p ? p + 1 : p;
}

/* The first string value of 'key' at depth 'want' (1: the top object; 3: an
 * object inside the top object's array), inside the array named 'within'
 * when given. */
static bool json_get(const char *js, const char *key, int want, const char *within, char *out, size_t n)
{
    int depth = 0;
    bool inside = within == NULL;
    int within_depth = -1;
    const char *p = js;
    char tok[64];
    while (*p) {
        char c = *p;
        if (c == '"') {
            const char *after = json_string(p, tok, sizeof tok);
            const char *q = after;
            while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') q++;
            if (*q == ':') {
                q++;
                while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') q++;
                if (within && depth == 1 && !strcmp(tok, within)) {
                    inside = true;
                    within_depth = 1;
                }
                if (inside && depth == want && !strcmp(tok, key) && *q == '"') {
                    json_string(q, out, n);
                    return true;
                }
                p = q;
                continue;
            }
            p = after;
            continue;
        }
        if (c == '{' || c == '[') depth++;
        else if (c == '}' || c == ']') {
            depth--;
            if (within && inside && within_depth >= 0 && depth <= within_depth) inside = false;
        }
        p++;
    }
    return false;
}

/* ---------------------------------------------------------------------------
 * The list
 * ------------------------------------------------------------------------ */

typedef struct { char key[AB_NAME_MAX]; uint32_t n; } recent_t;

static int recent_load(recent_t *r, int max, uint32_t *top)
{
    char p[AB_PATH_MAX];
    snprintf(p, sizeof p, "%s/recientes.txt", ab_root());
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

void ab_recent_touch(const ab_game_t *g)
{
    static recent_t r[AB_GAMES_MAX];
    uint32_t top;
    int n = recent_load(r, AB_GAMES_MAX, &top);
    int i;
    for (i = 0; i < n; i++)
        if (!strcmp(r[i].key, g->key)) break;
    if (i == n && n < AB_GAMES_MAX) {
        snprintf(r[n].key, sizeof r[n].key, "%.63s", g->key);
        n++;
    }
    if (i < n) r[i].n = top + 1;
    char p[AB_PATH_MAX];
    snprintf(p, sizeof p, "%s/recientes.txt", ab_root());
    FILE *f = fopen(p, "w");
    if (!f) return;
    for (int k = 0; k < n; k++) fprintf(f, "%s=%u\n", r[k].key, (unsigned)r[k].n);
    fclose(f);
}

/* A package's fields, and its picture taken out to the cache once. */
static void read_package(ab_game_t *g)
{
    ab_zent_t ents[24];
    int n = ab_zip_list(g->path, ents, 24);
    if (n <= 0) return;
    char *js = NULL;
    for (int i = 0; i < n; i++) {
        const char *b = strrchr(ents[i].name, '/');
        b = b ? b + 1 : ents[i].name;
        if (!strcasecmp(b, "info.json") && ents[i].usize < 64 * 1024) {
            js = (char *)ab_zip_read(g->path, &ents[i]);
            break;
        }
    }
    char img[128] = "";
    if (js) {
        char v[AB_NAME_MAX];
        if (json_get(js, "title", 1, NULL, v, sizeof v) && v[0]) snprintf(g->title, sizeof g->title, "%.63s", v);
        if (json_get(js, "author", 1, NULL, v, sizeof v)) snprintf(g->author, sizeof g->author, "%.63s", v);
        char dev[32] = "";
        if (json_get(js, "device", 3, "binaries", dev, sizeof dev) && strstr(dev, "FX")) g->fx = true;
        if (json_get(js, "flashdata", 3, "binaries", v, sizeof v) && v[0]) g->fx = true;
        if (!json_get(js, "banner", 1, NULL, img, sizeof img) || !img[0]) {
            if (!json_get(js, "cartimage", 3, "binaries", img, sizeof img) || !img[0])
                json_get(js, "filename", 3, "screenshots", img, sizeof img);
        }
        free(js);
    }
    /* the picture: the one info.json names, or any in the package */
    int pick = -1;
    for (int i = 0; i < n; i++) {
        const char *b = strrchr(ents[i].name, '/');
        b = b ? b + 1 : ents[i].name;
        if (img[0] && !strcasecmp(b, img)) { pick = i; break; }
        if (pick < 0 && is_image(b)) pick = i;
    }
    if (pick < 0) return;
    const char *ext = strrchr(ents[pick].name, '.');
    char to[AB_PATH_MAX];
    snprintf(to, sizeof to, "%s/.cache/%.60s%.6s", ab_root(), g->key, ext ? ext : ".png");
    if (file_size(to) != (long)ents[pick].usize && !ab_zip_extract(g->path, &ents[pick], to)) return;
    snprintf(g->image, sizeof g->image, "%.300s", to);
}

/* The picture of a folder that holds a game: a banner first, then any. */
static void folder_image(const char *dir, char *out, size_t n)
{
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    char any[AB_NAME_MAX * 2] = "";
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.' || !is_image(e->d_name)) continue;
        if (contains_ci(e->d_name, "banner")) {
            snprintf(any, sizeof any, "%.120s", e->d_name);
            break;
        }
        if (!any[0]) snprintf(any, sizeof any, "%.120s", e->d_name);
    }
    closedir(d);
    if (any[0]) snprintf(out, n, "%.190s/%.120s", dir, any);
}

static int add_dir(ab_game_t *out, int n, int max, const char *dir, const char *rel, int depth)
{
    DIR *d = opendir(dir);
    if (!d) return n;
    struct dirent *e;
    int first = n;
    while (n < max && (e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char p[AB_PATH_MAX];
        snprintf(p, sizeof p, "%.190s/%.120s", dir, e->d_name);
        char r[AB_PATH_MAX];
        if (rel[0]) snprintf(r, sizeof r, "%.120s/%.120s", rel, e->d_name);
        else snprintf(r, sizeof r, "%.200s", e->d_name);
        struct stat st;
        if (stat(p, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (depth == 0) n = add_dir(out, n, max, p, r, 1);
            continue;
        }
        bool hex = ends_with(e->d_name, ".hex"), pkg = ends_with(e->d_name, ".arduboy");
        if (!hex && !pkg) continue;
        ab_game_t *g = &out[n];
        memset(g, 0, sizeof *g);
        snprintf(g->path, sizeof g->path, "%.300s", p);
        make_key(r, g->key, sizeof g->key);
        base_title(e->d_name, g->title, sizeof g->title);
        g->pkg = pkg;
        if (pkg) {
            read_package(g);
        } else {
            folder_image(dir, g->image, sizeof g->image);
            if (depth == 1) {
                /* a folder per game: the folder's name is the game's */
                const char *slash = strrchr(rel, '/');
                snprintf(g->title, sizeof g->title, "%.63s", slash ? slash + 1 : rel);
            }
        }
        n++;
    }
    closedir(d);
    /* a folder with several games: each by its own file's name, and no
     * shared picture (it would be the same on all) */
    if (depth == 1 && n - first > 1) {
        for (int i = first; i < n; i++) {
            if (out[i].pkg) continue;
            const char *b = strrchr(out[i].path, '/');
            base_title(b ? b + 1 : out[i].path, out[i].title, sizeof out[i].title);
        }
    }
    return n;
}

static int cmp_games(const void *a, const void *b)
{
    const ab_game_t *x = a, *y = b;
    if (x->played != y->played) return x->played > y->played ? -1 : 1;
    return strcasecmp(x->title, y->title);
}

int ab_scan(ab_game_t *out, int max)
{
    int n = add_dir(out, 0, max, ab_root(), "", 0);
    static recent_t r[AB_GAMES_MAX];
    uint32_t top;
    int nr = recent_load(r, AB_GAMES_MAX, &top);
    for (int i = 0; i < n; i++) {
        for (int k = 0; k < nr; k++) {
            if (!strcmp(r[k].key, out[i].key)) {
                out[i].played = r[k].n;
                break;
            }
        }
    }
    qsort(out, (size_t)n, sizeof out[0], cmp_games);
    return n;
}

/* ---------------------------------------------------------------------------
 * A game's files
 * ------------------------------------------------------------------------ */

void ab_save_path(const ab_game_t *g, const char *ext, char *out, size_t n)
{
    snprintf(out, n, "%s/.save/%.60s.%s", ab_root(), g->key, ext);
}

/* the FX data and save as the chip holds them: the data padded to a page
 * (256 bytes), the save to a sector (4 KB) */
static bool fx_build(uint8_t *data, size_t dlen, uint8_t *save, size_t slen, uint8_t **fx, uint32_t *fx_len,
                     uint32_t *save_off)
{
    size_t dpad = (dlen + 255) & ~(size_t)255;
    size_t spad = slen ? (slen + 4095) & ~(size_t)4095 : 0;
    uint8_t *b = ab_psram(dpad + spad);
    if (!b) return false;
    memset(b, 0xFF, dpad + spad);
    if (dlen) memcpy(b, data, dlen);
    if (slen) memcpy(b + dpad, save, slen);
    *fx = b;
    *fx_len = (uint32_t)(dpad + spad);
    *save_off = (uint32_t)dpad;
    return true;
}

bool ab_game_load(const ab_game_t *g, char **hex, size_t *hex_len, uint8_t **fx, uint32_t *fx_len,
                  uint32_t *fx_save_off, char *err, size_t errlen)
{
    *hex = NULL;
    *fx = NULL;
    *fx_len = 0;
    *fx_save_off = 0;
    uint8_t *data = NULL, *save = NULL;
    size_t dlen = 0, slen = 0;

    if (!g->pkg) {
        *hex = (char *)read_file(g->path, hex_len);
        if (!*hex) {
            snprintf(err, errlen, "cannot read");
            return false;
        }
        /* an FX game beside its data: <name>.bin, <name>-data.bin or fxdata.bin */
        char dir[AB_PATH_MAX], base[AB_NAME_MAX * 2];
        snprintf(dir, sizeof dir, "%.300s", g->path);
        char *slash = strrchr(dir, '/');
        if (slash) *slash = 0;
        base_title(slash ? slash + 1 : g->path, base, sizeof base);
        static const char *const DATA[] = { "%s/%s.bin", "%s/%s-data.bin", "%s/%sfxdata.bin" };
        static const char *const SAVE[] = { "%s/%s-save.bin", "%s/%sfxsave.bin" };
        char p[AB_PATH_MAX];
        for (int i = 0; i < 3 && !data; i++) {
            snprintf(p, sizeof p, DATA[i], dir, i == 2 ? "" : base);
            data = read_file(p, &dlen);
        }
        for (int i = 0; i < 2 && !save; i++) {
            snprintf(p, sizeof p, SAVE[i], dir, i == 1 ? "" : base);
            save = read_file(p, &slen);
        }
    } else {
        ab_zent_t ents[24];
        int n = ab_zip_list(g->path, ents, 24);
        if (n <= 0) {
            snprintf(err, errlen, "not a package");
            return false;
        }
        char *js = NULL;
        for (int i = 0; i < n && !js; i++) {
            const char *b = strrchr(ents[i].name, '/');
            b = b ? b + 1 : ents[i].name;
            if (!strcasecmp(b, "info.json") && ents[i].usize < 64 * 1024) js = (char *)ab_zip_read(g->path, &ents[i]);
        }
        char hname[128] = "", dname[128] = "", sname[128] = "";
        if (js) {
            json_get(js, "filename", 3, "binaries", hname, sizeof hname);
            json_get(js, "flashdata", 3, "binaries", dname, sizeof dname);
            json_get(js, "flashsave", 3, "binaries", sname, sizeof sname);
            free(js);
        }
        for (int i = 0; i < n; i++) {
            const char *b = strrchr(ents[i].name, '/');
            b = b ? b + 1 : ents[i].name;
            bool is_hex = hname[0] ? !strcasecmp(b, hname) : ends_with(b, ".hex");
            if (is_hex && !*hex) *hex = (char *)ab_zip_read(g->path, &ents[i]), *hex_len = ents[i].usize;
            else if (dname[0] && !strcasecmp(b, dname) && !data) data = ab_zip_read(g->path, &ents[i]), dlen = ents[i].usize;
            else if (sname[0] && !strcasecmp(b, sname) && !save) save = ab_zip_read(g->path, &ents[i]), slen = ents[i].usize;
        }
        if (!*hex) {
            snprintf(err, errlen, "no .hex in the package");
            free(data);
            free(save);
            return false;
        }
    }
    if (data || save) {
        /* the save the game wrote last time, over the package's empty one */
        char sp[AB_PATH_MAX];
        ab_save_path(g, "fxs", sp, sizeof sp);
        size_t ol = 0;
        uint8_t *old = read_file(sp, &ol);
        if (old) {
            free(save);
            save = old;
            slen = ol;
        }
        bool ok = fx_build(data, dlen, save, slen, fx, fx_len, fx_save_off);
        free(data);
        free(save);
        if (!ok) {
            snprintf(err, errlen, "no memory for the FX data");
            free(*hex);
            *hex = NULL;
            return false;
        }
    }
    return true;
}

/* ---------------------------------------------------------------------------
 * Settings
 * ------------------------------------------------------------------------ */

void ab_cfg_default(ab_cfg_t *c)
{
    memset(c, 0, sizeof *c);
    c->palette = AB_PAL_OLED;
    c->ink = 0xFFFFFF;
    c->paper = 0x000000;
    c->grid = 0;
    c->scan = 0;
    c->ghost = 1;
    c->bright = 100;
    c->scale = AB_SCALE_INT;
    c->body = 0x2E3138;
    c->keys = 0xE5484D;
    c->dpad = 0x0E0F11;
    c->size = AB_SIZE_M;
    c->pos_v = 0;
    c->pos_h = 0;
    c->swap = false;
    c->volume = 3;
}

static const struct {
    const char *name;
    uint32_t paper, ink;
} PALETTES[AB_PAL_N] = {
    [AB_PAL_OLED]   = { N_("OLED"),            0x000000, 0xEEF6FF },
    [AB_PAL_BW]     = { N_("Blanco y negro"),  0x000000, 0xFFFFFF },
    [AB_PAL_AMBER]  = { N_("Ámbar"),           0x140A00, 0xFFB000 },
    [AB_PAL_GREEN]  = { N_("Verde de monitor"), 0x001400, 0x33FF66 },
    [AB_PAL_GB]     = { N_("Game Boy"),        0x9BBC0F, 0x0F380F },
    [AB_PAL_BLUE]   = { N_("LCD azul"),        0x1838C8, 0xE6EEFF },
    [AB_PAL_PAPER]  = { N_("Papel"),           0xE8E2D0, 0x23211E },
    [AB_PAL_CUSTOM] = { N_("A medida"),        0x000000, 0xFFFFFF },
};

const char *ab_palette_name(int p)
{
    return p >= 0 && p < AB_PAL_N ? PALETTES[p].name : "";
}

void ab_cfg_colors(const ab_cfg_t *c, uint32_t *paper, uint32_t *ink)
{
    int p = c->palette < AB_PAL_N ? c->palette : AB_PAL_OLED;
    if (p == AB_PAL_CUSTOM) {
        *paper = c->paper;
        *ink = c->ink;
    } else {
        *paper = PALETTES[p].paper;
        *ink = PALETTES[p].ink;
    }
}

static void cfg_path(const char *game_key, char *out, size_t n)
{
    if (game_key) snprintf(out, n, "%s/.cfg/%.60s.txt", ab_root(), game_key);
    else snprintf(out, n, "%s/ajustes.txt", ab_root());
}

static bool cfg_read(const char *path, ab_cfg_t *c)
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
        if (!strcmp(k, "palette")) c->palette = (uint8_t)(v >= 0 && v < AB_PAL_N ? v : 0);
        else if (!strcmp(k, "ink")) c->ink = (uint32_t)v & 0xFFFFFF;
        else if (!strcmp(k, "paper")) c->paper = (uint32_t)v & 0xFFFFFF;
        else if (!strcmp(k, "grid")) c->grid = (uint8_t)(v < 0 ? 0 : v > 2 ? 2 : v);
        else if (!strcmp(k, "scan")) c->scan = (uint8_t)(v < 0 ? 0 : v > 2 ? 2 : v);
        else if (!strcmp(k, "ghost")) c->ghost = (uint8_t)(v < 0 ? 0 : v > 3 ? 3 : v);
        else if (!strcmp(k, "bright")) c->bright = (uint8_t)(v < 50 ? 50 : v > 150 ? 150 : v);
        else if (!strcmp(k, "scale")) c->scale = v ? AB_SCALE_FILL : AB_SCALE_INT;
        else if (!strcmp(k, "body")) c->body = (uint32_t)v & 0xFFFFFF;
        else if (!strcmp(k, "keys")) c->keys = (uint32_t)v & 0xFFFFFF;
        else if (!strcmp(k, "dpad")) c->dpad = (uint32_t)v & 0xFFFFFF;
        else if (!strcmp(k, "size")) c->size = (uint8_t)(v < 0 ? 0 : v > 2 ? 2 : v);
        else if (!strcmp(k, "pos_v")) c->pos_v = (int8_t)(v < -2 ? -2 : v > 2 ? 2 : v);
        else if (!strcmp(k, "pos_h")) c->pos_h = (int8_t)(v < -2 ? -2 : v > 2 ? 2 : v);
        else if (!strcmp(k, "swap")) c->swap = v != 0;
        else if (!strcmp(k, "volume")) c->volume = (uint8_t)(v < 0 ? 0 : v > 4 ? 4 : v);
    }
    fclose(f);
    return true;
}

bool ab_cfg_load(const char *game_key, ab_cfg_t *c)
{
    char p[AB_PATH_MAX];
    ab_cfg_default(c);
    cfg_path(NULL, p, sizeof p);
    cfg_read(p, c);
    if (!game_key) return false;
    cfg_path(game_key, p, sizeof p);
    return cfg_read(p, c);
}

void ab_cfg_save(const char *game_key, const ab_cfg_t *c, bool own)
{
    char p[AB_PATH_MAX];
    if (!own && game_key) {
        cfg_path(game_key, p, sizeof p);
        remove(p);
    }
    cfg_path(own ? game_key : NULL, p, sizeof p);
    FILE *f = fopen(p, "w");
    if (!f) {
        aos_hal_log(AB_TAG, "cannot write %s", p);
        return;
    }
    fprintf(f, "palette=%d\nink=0x%06X\npaper=0x%06X\ngrid=%d\nscan=%d\nghost=%d\nbright=%d\nscale=%d\n",
            c->palette, (unsigned)c->ink, (unsigned)c->paper, c->grid, c->scan, c->ghost, c->bright, c->scale);
    fprintf(f, "body=0x%06X\nkeys=0x%06X\ndpad=0x%06X\nsize=%d\npos_v=%d\npos_h=%d\nswap=%d\nvolume=%d\n",
            (unsigned)c->body, (unsigned)c->keys, (unsigned)c->dpad, c->size, c->pos_v, c->pos_h, c->swap ? 1 : 0,
            c->volume);
    fclose(f);
}
