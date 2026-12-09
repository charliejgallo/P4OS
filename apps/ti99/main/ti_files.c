/*
 * P4OS - TI-99/4A: the card.
 *
 *   /sdcard/ti99/
 *       bios/                  the console's ROMs, which the user brings
 *                              (ti_media.c says which)
 *       *.rpk                  cartridges in MAME's format
 *       *C.bin *G.bin ...      cartridges as loose files: C the CPU ROM, D
 *                              its second bank, G the GROMs, 3 or 9 a ROM
 *                              banked backwards, 8 forwards; one entry for
 *                              the files that share a name
 *       *.dsk                  disks (V9T9 sector dumps)
 *       *.zip                  any of those inside: an .rpk's contents, a
 *                              cartridge's .bin files, disks
 *                              (also one folder down: a folder per game)
 *       ajustes.txt            the settings
 *       cartucho-discos.txt    the cartridge disks go with (Extended BASIC...)
 *       recientes.txt          the order they were last played in
 *       .cfg/<key>.txt         a program's own settings, when it has them
 *       .cfg/<key>.media       its cartridge and disks, when chosen
 *       .save/<key>.st         where it was left (the machine's state)
 *       .save/<key>.dsk        a disk as the machine left it (what it wrote)
 *       .save/<key>.ram        a MiniMemory's RAM
 *       .cache/<key>.px        its picture: the last screen, small
 *
 * The settings live in files and not in the board's preferences, whose
 * keys stop at 15 characters and which the portal cannot read.
 */
#include "ti.h"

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

void *ti_psram(size_t n)
{
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
    return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return malloc(n);
#endif
}

static char s_root[96];

const char *ti_root(void)
{
    if (!s_root[0]) {
        const char *sd = aos_hal_path_sd_root();
        snprintf(s_root, sizeof s_root, "%s/ti99", sd ? sd : ".");
    }
    return s_root;
}

static void mk(const char *sub)
{
    char p[TI_PATH_MAX];
    snprintf(p, sizeof p, "%s%s%s", ti_root(), sub ? "/" : "", sub ? sub : "");
    if (mkdir(p, 0775) != 0 && errno != EEXIST) aos_hal_log(TI_TAG, "cannot make %s", p);
}

void ti_folders_make(void)
{
    mk(NULL);
    mk("bios");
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

const char *ti_kind_name(int kind)
{
    return kind == TI_K_CART ? _("Cartucho") : kind == TI_K_DSK ? _("Disco") : "";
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

/* the title from a file's name: no folder, no extension, '_' as spaces */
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
    l = strlen(out);
    while (l > 1 && (out[l - 1] == ' ' || out[l - 1] == '-' || out[l - 1] == '(')) out[--l] = 0;
}

static long file_size(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 ? (long)st.st_size : -1;
}

void ti_save_path(const char *key, const char *ext, char *out, size_t n)
{
    snprintf(out, n, "%s/.save/%.60s.%s", ti_root(), key, ext);
}

void ti_console_game(ti_game_t *g)
{
    memset(g, 0, sizeof *g);
    g->kind = TI_K_CONSOLE;
    snprintf(g->key, sizeof g->key, "%s", "_consola");
    snprintf(g->title, sizeof g->title, "%s", "TI-99/4A");
}

const ti_game_t *ti_find(const ti_game_t *list, int n, const char *key)
{
    if (!key || !key[0]) return NULL;
    for (int i = 0; i < n; i++)
        if (!strcmp(list[i].key, key)) return &list[i];
    return NULL;
}

/* ---------------------------------------------------------------------------
 * The pictures: the last screen, a quarter of the TI's 256x192
 * ------------------------------------------------------------------------ */

static void shot_path(const char *key, char *out, size_t n)
{
    snprintf(out, n, "%s/.cache/%.60s.px", ti_root(), key);
}

bool ti_shot_read(const ti_game_t *g, uint8_t *px)
{
    char p[TI_PATH_MAX];
    shot_path(g->key, p, sizeof p);
    FILE *f = fopen(p, "rb");
    if (!f) return false;
    bool ok = fread(px, 1, TI_SHOT_W * TI_SHOT_H, f) == TI_SHOT_W * TI_SHOT_H;
    fclose(f);
    return ok;
}

void ti_shot_write(const char *key, const uint8_t *fb)
{
    uint8_t *px = ti_psram(TI_SHOT_W * TI_SHOT_H);
    if (!px) return;
    for (int y = 0; y < TI_SHOT_H; y++) {
        const uint8_t *s = fb + (size_t)(TI_BORDER_Y + y * 2) * TI_FB_W + TI_BORDER_X;
        for (int x = 0; x < TI_SHOT_W; x++) px[y * TI_SHOT_W + x] = s[x * 2];
    }
    char p[TI_PATH_MAX];
    shot_path(key, p, sizeof p);
    FILE *f = fopen(p, "wb");
    if (f) {
        fwrite(px, 1, TI_SHOT_W * TI_SHOT_H, f);
        fclose(f);
    }
    free(px);
}

/* ---------------------------------------------------------------------------
 * The list
 * ------------------------------------------------------------------------ */

typedef struct { char key[TI_NAME_MAX]; uint32_t n; } recent_t;

static int recent_load(recent_t *r, int max, uint32_t *top)
{
    char p[TI_PATH_MAX];
    snprintf(p, sizeof p, "%s/recientes.txt", ti_root());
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

void ti_recent_touch(const ti_game_t *g)
{
    if (g->kind == TI_K_CONSOLE) return;
    recent_t *r = ti_psram(sizeof(recent_t) * TI_GAMES_MAX);
    if (!r) return;
    uint32_t top;
    int n = recent_load(r, TI_GAMES_MAX, &top);
    int i;
    for (i = 0; i < n; i++)
        if (!strcmp(r[i].key, g->key)) break;
    if (i == n && n < TI_GAMES_MAX) {
        snprintf(r[n].key, sizeof r[n].key, "%.63s", g->key);
        n++;
    }
    if (i < n) r[i].n = top + 1;
    char p[TI_PATH_MAX];
    snprintf(p, sizeof p, "%s/recientes.txt", ti_root());
    FILE *f = fopen(p, "w");
    if (f) {
        for (int k = 0; k < n; k++) fprintf(f, "%s=%u\n", r[k].key, (unsigned)r[k].n);
        fclose(f);
    }
    free(r);
}

static ti_game_t *add(ti_game_t *out, int *n, int max, int kind, int form, const char *path, const char *inner,
                      const char *rel, const char *title_from)
{
    if (*n >= max) return NULL;
    ti_game_t *g = &out[*n];
    memset(g, 0, sizeof *g);
    g->kind = (uint8_t)kind;
    g->form = (uint8_t)form;
    snprintf(g->path, sizeof g->path, "%.300s", path);
    if (inner) snprintf(g->inner, sizeof g->inner, "%.127s", inner);
    make_key(rel, g->key, sizeof g->key);
    base_title(title_from, g->title, sizeof g->title);
    for (int i = 0; i < *n; i++) {                          /* two files with one name: tell them apart */
        if (strcmp(out[i].key, g->key) != 0) continue;
        size_t l = strlen(g->key);
        snprintf(g->key + (l < TI_NAME_MAX - 3 ? l : TI_NAME_MAX - 3), 3, "_%c", kind == TI_K_DSK ? 'd' : 'c');
        break;
    }
    (*n)++;
    return g;
}

/* the kind letter of a cartridge's .bin (C D G 3 8 9), 0 none */
static char bin_letter(const char *name)
{
    size_t l = strlen(name);
    if (l < 6 || !ends_with(name, ".bin")) return 0;
    char c = name[l - 5];
    if (c >= 'a' && c <= 'z') c = (char)(c - 32);
    return strchr("CDG389", c) ? c : 0;
}

static void add_zip(ti_game_t *out, int *n, int max, const char *path, const char *rel)
{
    ti_zent_t *ents = ti_psram(sizeof(ti_zent_t) * 64);
    if (!ents) return;
    int ne = ti_zip_list(path, ents, 64);
    bool layout = false, bins = false;
    for (int i = 0; i < ne; i++) {
        if (ends_with(ents[i].name, "layout.xml")) layout = true;
        else if (ends_with(ents[i].name, ".bin")) bins = true;
    }
    if (layout) add(out, n, max, TI_K_CART, TI_F_RPK, path, NULL, rel, rel);
    else if (bins) add(out, n, max, TI_K_CART, TI_F_ZIPBINS, path, NULL, rel, rel);
    for (int i = 0; i < ne; i++) {
        if (!ends_with(ents[i].name, ".dsk") || ents[i].usize > 400 * 1024) continue;
        const char *b = strrchr(ents[i].name, '/');
        b = b ? b + 1 : ents[i].name;
        char r[TI_PATH_MAX];
        snprintf(r, sizeof r, "%.150s_%.120s", rel, b);
        add(out, n, max, TI_K_DSK, 0, path, ents[i].name, r, layout || bins || ne > 1 ? b : rel);
    }
    free(ents);
}

static void add_dir(ti_game_t *out, int *n, int max, const char *dir, const char *rel, int depth)
{
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    char seen[24][96];                                      /* the .bin sets met in this folder */
    int nseen = 0;
    while (*n < max && (e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        if (depth == 0 && !strcasecmp(e->d_name, "bios")) continue;
        char p[TI_PATH_MAX];
        snprintf(p, sizeof p, "%.190s/%.120s", dir, e->d_name);
        char r[TI_PATH_MAX];
        if (rel[0]) snprintf(r, sizeof r, "%.120s/%.120s", rel, e->d_name);
        else snprintf(r, sizeof r, "%.200s", e->d_name);
        struct stat st;
        if (stat(p, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (depth == 0) add_dir(out, n, max, p, r, 1);
            continue;
        }
        if (ends_with(e->d_name, ".rpk")) {
            add(out, n, max, TI_K_CART, TI_F_RPK, p, NULL, r, e->d_name);
        } else if (ends_with(e->d_name, ".zip")) {
            add_zip(out, n, max, p, r);
        } else if (ends_with(e->d_name, ".dsk")) {
            if (st.st_size <= 400 * 1024) add(out, n, max, TI_K_DSK, 0, p, NULL, r, e->d_name);
        } else if (ends_with(e->d_name, ".bin")) {
            /* the set's common start: the name without its letter */
            char base[96];
            size_t l = strlen(e->d_name);
            size_t keep = l - 4 - (bin_letter(e->d_name) ? 1 : 0);
            if (keep >= sizeof base) keep = sizeof base - 1;
            memcpy(base, e->d_name, keep);
            base[keep] = 0;
            bool dup = false;
            for (int i = 0; i < nseen && !dup; i++) dup = !strcasecmp(seen[i], base);
            if (dup) continue;
            if (nseen < 24) snprintf(seen[nseen++], sizeof seen[0], "%s", base);
            char bp[TI_PATH_MAX], br[TI_PATH_MAX];
            snprintf(bp, sizeof bp, "%.190s/%.100s", dir, base);
            if (rel[0]) snprintf(br, sizeof br, "%.120s/%.90s.bin", rel, base);
            else snprintf(br, sizeof br, "%.90s.bin", base);
            add(out, n, max, TI_K_CART, TI_F_BINS, bp, NULL, br, br);
        }
    }
    closedir(d);
}

static int cmp_games(const void *a, const void *b)
{
    const ti_game_t *x = a, *y = b;
    if (x->played != y->played) return x->played > y->played ? -1 : 1;
    if (x->kind != y->kind) return x->kind < y->kind ? -1 : 1;
    return strcasecmp(x->title, y->title);
}

int ti_scan(ti_game_t *out, int max)
{
    int n = 0;
    add_dir(out, &n, max, ti_root(), "", 0);
    recent_t *r = ti_psram(sizeof(recent_t) * TI_GAMES_MAX);
    if (r) {
        uint32_t top;
        int nr = recent_load(r, TI_GAMES_MAX, &top);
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
    for (int i = 0; i < n; i++) {
        char p[TI_PATH_MAX];
        shot_path(out[i].key, p, sizeof p);
        out[i].shot = file_size(p) == TI_SHOT_W * TI_SHOT_H;
    }
    return n;
}

/* ---------------------------------------------------------------------------
 * A program's cartridge and disks
 * ------------------------------------------------------------------------ */

static void small_file(const char *name, char *out, size_t n, bool write, const char *text)
{
    char p[TI_PATH_MAX];
    snprintf(p, sizeof p, "%s/%s", ti_root(), name);
    if (write) {
        FILE *f = fopen(p, "w");
        if (f) {
            fprintf(f, "%s\n", text);
            fclose(f);
        }
        return;
    }
    out[0] = 0;
    FILE *f = fopen(p, "r");
    if (!f) return;
    if (fgets(out, (int)n, f)) out[strcspn(out, "\r\n")] = 0;
    fclose(f);
}

void ti_disk_cart_get(char *key, size_t n)
{
    small_file("cartucho-discos.txt", key, n, false, NULL);
}

void ti_disk_cart_set(const char *key)
{
    small_file("cartucho-discos.txt", NULL, 0, true, key ? key : "");
}

void ti_slots_load(const ti_game_t *g, ti_slots_t *s)
{
    memset(s, 0, sizeof *s);
    if (g->kind == TI_K_CART) {
        snprintf(s->cart, sizeof s->cart, "%s", g->key);
    } else if (g->kind == TI_K_DSK) {
        snprintf(s->dsk[0], sizeof s->dsk[0], "%s", g->key);
        ti_disk_cart_get(s->cart, sizeof s->cart);
    }
    char p[TI_PATH_MAX];
    snprintf(p, sizeof p, "%s/.cfg/%.60s.media", ti_root(), g->key);
    FILE *f = fopen(p, "r");
    if (!f) return;
    char line[160];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        const char *v = eq + 1;
        if (!strcmp(line, "cart")) snprintf(s->cart, sizeof s->cart, "%.63s", v);
        else if (!strcmp(line, "dsk1")) snprintf(s->dsk[0], sizeof s->dsk[0], "%.63s", v);
        else if (!strcmp(line, "dsk2")) snprintf(s->dsk[1], sizeof s->dsk[1], "%.63s", v);
        else if (!strcmp(line, "dsk3")) snprintf(s->dsk[2], sizeof s->dsk[2], "%.63s", v);
    }
    fclose(f);
}

void ti_slots_save(const ti_game_t *g, const ti_slots_t *s)
{
    char p[TI_PATH_MAX];
    snprintf(p, sizeof p, "%s/.cfg/%.60s.media", ti_root(), g->key);
    FILE *f = fopen(p, "w");
    if (!f) return;
    fprintf(f, "cart=%s\ndsk1=%s\ndsk2=%s\ndsk3=%s\n", s->cart, s->dsk[0], s->dsk[1], s->dsk[2]);
    fclose(f);
}

bool ti_disk_new(ti_game_t *g)
{
    for (int i = 1; i < 100; i++) {
        char name[40], path[TI_PATH_MAX];
        snprintf(name, sizeof name, "%s %d.dsk", _("Disco"), i);
        snprintf(path, sizeof path, "%s/%s", ti_root(), name);
        if (file_size(path) >= 0) continue;
        char label[12];
        snprintf(label, sizeof label, "DISCO%d", i);
        size_t len = 0;
        uint8_t *img = ti_fdc_blank(label, &len, ti_psram);
        if (!img) return false;
        FILE *f = fopen(path, "wb");
        bool ok = f && fwrite(img, 1, len, f) == len;
        if (f) fclose(f);
        free(img);
        if (!ok) return false;
        int n = 0;
        return add(g, &n, 1, TI_K_DSK, 0, path, NULL, name, name) != NULL;
    }
    return false;
}

/* ---------------------------------------------------------------------------
 * Settings
 * ------------------------------------------------------------------------ */

void ti_cfg_default(ti_cfg_t *c)
{
    memset(c, 0, sizeof *c);
    c->palette = TI_PAL_NORMAL;
    c->bright = 100;
    c->border = TI_BRD_NORMAL;
    c->scale = TI_SCALE_FILL;
    c->mem32k = 1;
    c->disk = 1;
    c->autostart = 1;
    c->alpha = 1;
    c->volume = 3;
    c->osk = TI_OSK_NO_HW;
    c->touch_joy = 1;
    c->arrows = TI_ARROWS_CURSOR;
    c->pad_joy = 0;
    c->key_b = TIK_ENTER;
    c->key_l = TIK_NONE;
    c->key_r = TIK_SPACE;
}

/* the TMS9918A's colours (0 is transparent: black where it shows) */
static const uint32_t PAL_NORMAL[16] = {
    0x000000, 0x000000, 0x21C842, 0x5EDC78, 0x5455ED, 0x7D76FC, 0xD4524D, 0x42EBF5,
    0xFC5554, 0xFF7978, 0xD4C154, 0xE6CE80, 0x21B03B, 0xC95BBA, 0xCCCCCC, 0xFFFFFF,
};
static const uint32_t PAL_VIVID[16] = {
    0x000000, 0x000000, 0x0AD03A, 0x50F070, 0x3A3AFF, 0x6A6AFF, 0xE83A30, 0x20F8FF,
    0xFF3A3A, 0xFF7070, 0xE8D030, 0xF8E070, 0x0AB028, 0xE040D0, 0xD8D8D8, 0xFFFFFF,
};
/* as a television showed it through the RF modulator: softer, warmer */
static const uint32_t PAL_SOFT[16] = {
    0x101014, 0x101014, 0x3AA85A, 0x6CC484, 0x5A5CC0, 0x7E7AD8, 0xB05A50, 0x5AC8D0,
    0xD06A60, 0xD88A80, 0xB8A860, 0xC8B888, 0x3A9450, 0xA866A0, 0xB4B4B0, 0xEAEAE4,
};

static const char *const PAL_NAME[TI_PAL_N] = {
    N_("Normal"), N_("Viva"), N_("Televisor"), N_("Grises"), N_("Fósforo verde"), N_("Ámbar"),
};

const char *ti_palette_name(int p)
{
    return p >= 0 && p < TI_PAL_N ? PAL_NAME[p] : "";
}

void ti_palette(int p, uint32_t out[16])
{
    if (p == TI_PAL_VIVID) memcpy(out, PAL_VIVID, sizeof PAL_VIVID);
    else if (p == TI_PAL_SOFT) memcpy(out, PAL_SOFT, sizeof PAL_SOFT);
    else memcpy(out, PAL_NORMAL, sizeof PAL_NORMAL);
    if (p < TI_PAL_GREY || p >= TI_PAL_N) return;
    /* a monochrome monitor: the colour's light, in its phosphor's tint */
    static const uint32_t TINT[3] = { 0xFFFFFF, 0x46FF5A, 0xFFB030 };
    uint32_t t = TINT[p - TI_PAL_GREY];
    for (int i = 0; i < 16; i++) {
        uint32_t c = out[i];
        int y = (int)(((c >> 16) & 255) * 30 + ((c >> 8) & 255) * 59 + (c & 255) * 11) / 100;
        int r = (int)((t >> 16) & 255) * y / 255, g = (int)((t >> 8) & 255) * y / 255, b = (int)(t & 255) * y / 255;
        if (p != TI_PAL_GREY) {                             /* the phosphor glows a little even in black */
            r += (int)((t >> 16) & 255) / 20;
            g += (int)((t >> 8) & 255) / 20;
            b += (int)(t & 255) / 20;
        }
        out[i] = (uint32_t)((r > 255 ? 255 : r) << 16 | (g > 255 ? 255 : g) << 8 | (b > 255 ? 255 : b));
    }
}

static void cfg_path(const char *game_key, char *out, size_t n)
{
    if (game_key) snprintf(out, n, "%s/.cfg/%.60s.txt", ti_root(), game_key);
    else snprintf(out, n, "%s/ajustes.txt", ti_root());
}

static uint8_t clamp(long v, long lo, long hi)
{
    return (uint8_t)(v < lo ? lo : v > hi ? hi : v);
}

static bool cfg_read(const char *path, ti_cfg_t *c)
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
        if (!strcmp(k, "palette")) c->palette = clamp(v, 0, TI_PAL_N - 1);
        else if (!strcmp(k, "scan")) c->scan = clamp(v, 0, 2);
        else if (!strcmp(k, "mask")) c->mask = clamp(v, 0, 2);
        else if (!strcmp(k, "bright")) c->bright = clamp(v, 60, 140);
        else if (!strcmp(k, "border")) c->border = clamp(v, 0, TI_BRD_N - 1);
        else if (!strcmp(k, "scale")) c->scale = v ? TI_SCALE_FILL : TI_SCALE_INT;
        else if (!strcmp(k, "mem32k")) c->mem32k = v != 0;
        else if (!strcmp(k, "disk")) c->disk = v != 0;
        else if (!strcmp(k, "autostart")) c->autostart = v != 0;
        else if (!strcmp(k, "alpha")) c->alpha = v != 0;
        else if (!strcmp(k, "volume")) c->volume = clamp(v, 0, 4);
        else if (!strcmp(k, "osk")) c->osk = clamp(v, 0, 2);
        else if (!strcmp(k, "touch_joy")) c->touch_joy = v != 0;
        else if (!strcmp(k, "arrows")) c->arrows = clamp(v, 0, 1);
        else if (!strcmp(k, "pad_joy")) c->pad_joy = clamp(v, 0, 1);
        else if (!strcmp(k, "key_b")) c->key_b = clamp(v, 0, 255);
        else if (!strcmp(k, "key_l")) c->key_l = clamp(v, 0, 255);
        else if (!strcmp(k, "key_r")) c->key_r = clamp(v, 0, 255);
    }
    fclose(f);
    return true;
}

bool ti_cfg_load(const char *game_key, ti_cfg_t *c)
{
    char p[TI_PATH_MAX];
    ti_cfg_default(c);
    cfg_path(NULL, p, sizeof p);
    cfg_read(p, c);
    if (!game_key) return false;
    cfg_path(game_key, p, sizeof p);
    return cfg_read(p, c);
}

void ti_cfg_save(const char *game_key, const ti_cfg_t *c, bool own)
{
    char p[TI_PATH_MAX];
    if (!own && game_key) {
        cfg_path(game_key, p, sizeof p);
        remove(p);
    }
    cfg_path(own ? game_key : NULL, p, sizeof p);
    FILE *f = fopen(p, "w");
    if (!f) {
        aos_hal_log(TI_TAG, "cannot write %s", p);
        return;
    }
    fprintf(f, "palette=%d\nscan=%d\nmask=%d\nbright=%d\nborder=%d\nscale=%d\n", c->palette, c->scan, c->mask,
            c->bright, c->border, c->scale);
    fprintf(f, "mem32k=%d\ndisk=%d\nautostart=%d\nalpha=%d\nvolume=%d\n", c->mem32k, c->disk, c->autostart, c->alpha,
            c->volume);
    fprintf(f, "osk=%d\ntouch_joy=%d\narrows=%d\npad_joy=%d\nkey_b=%d\nkey_l=%d\nkey_r=%d\n", c->osk, c->touch_joy,
            c->arrows, c->pad_joy, c->key_b, c->key_l, c->key_r);
    fclose(f);
}
