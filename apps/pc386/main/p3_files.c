/*
 * P4OS - PC 386: the card.
 *
 *   /sdcard/pc386/
 *       *.img *.ima *.vfd ...   floppies (their exact size: 1.44 MB and the
 *                               like) and hard disks (anything bigger, or
 *                               .hdd), raw images; also one folder down
 *       *.iso                   CDs
 *       bios.bin vgabios.bin    another BIOS than the app's
 *       ajustes.txt             the settings
 */
#include "p3.h"
#include "../port/p3c.h"

#include "aos_hal.h"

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

void *p3_psram(size_t n)
{
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
    return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return malloc(n);
#endif
}

/* The PC's RAM is one piece of up to 16 MB, and the board seldom has two that
 * big: it is taken before anything else of the app (measured: opened a second
 * time, asked for after the screen was built, there were 7 MB in a piece and
 * not 8), and kept while the app is open, the PC on or off. */
static struct { void *p; size_t n; bool used; } s_ram;
#define RAM_EDGE 128                    /* the block's header, and p3c_mach.c's margin */

static void *psram64(size_t n)
{
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
    return heap_caps_aligned_alloc(64, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return malloc(n);
#endif
}

/* another size gives the old one back first; 0: only that. With the PC off */
void p3_ram_reserve(int mb)
{
    size_t n = mb ? ((size_t)mb << 20) + RAM_EDGE : 0;
    if (s_ram.used || (s_ram.p && s_ram.n == n)) return;
    free(s_ram.p);
    s_ram.p = n ? psram64(n) : NULL;
    s_ram.n = s_ram.p ? n : 0;          /* none: p3c_on() takes the most there is */
}

/* the PC's own: PSRAM, whole lines of the cache */
void *p3c_hook_alloc(size_t n)
{
    if (s_ram.p && !s_ram.used && n <= s_ram.n && n > s_ram.n - RAM_EDGE) {
        s_ram.used = true;
        return s_ram.p;
    }
    return psram64(n);
}
void p3c_hook_free(void *p)
{
    if (p && p == s_ram.p) s_ram.used = false;
    else free(p);
}

static char s_root[96];

const char *p3_root(void)
{
    if (!s_root[0]) {
        const char *sd = aos_hal_path_sd_root();
        snprintf(s_root, sizeof s_root, "%s/pc386", sd ? sd : ".");
    }
    return s_root;
}

void p3_folders_make(void)
{
    if (mkdir(p3_root(), 0775) != 0 && errno != EEXIST) aos_hal_log(P3_TAG, "cannot make %s", p3_root());
}

void p3_media_path(const char *name, char *out, size_t n)
{
    snprintf(out, n, "%s/%s", p3_root(), name);
}

/* ---------------------------------------------------------------------------
 * The BIOS: SeaBIOS, in the app (bios/); a file on the card goes before it
 * ------------------------------------------------------------------------ */

extern const unsigned char p3_rom_bios[], p3_rom_vgabios[];
extern const size_t p3_rom_bios_n, p3_rom_vgabios_n;

static uint8_t *s_bios, *s_vga;
static size_t s_bios_n, s_vga_n;

static uint8_t *rom(const char *name, size_t *n)
{
    char p[P3_PATH_MAX];
    struct stat st;
    p3_media_path(name, p, sizeof p);
    if (stat(p, &st) != 0 || st.st_size < 1024 || st.st_size > 256 * 1024) return NULL;
    FILE *f = fopen(p, "rb");
    if (!f) return NULL;
    uint8_t *b = p3_psram((size_t)st.st_size);
    *n = b ? fread(b, 1, (size_t)st.st_size, f) : 0;
    fclose(f);
    if (b && *n == (size_t)st.st_size) return b;
    free(b);
    return NULL;
}

void p3_bios(const uint8_t **bios, size_t *bios_n, const uint8_t **vga, size_t *vga_n)
{
    free(s_bios);
    free(s_vga);
    s_bios = rom("bios.bin", &s_bios_n);
    s_vga = rom("vgabios.bin", &s_vga_n);
    *bios = s_bios ? s_bios : p3_rom_bios;
    *bios_n = s_bios ? s_bios_n : p3_rom_bios_n;
    *vga = s_vga ? s_vga : p3_rom_vgabios;
    *vga_n = s_vga ? s_vga_n : p3_rom_vgabios_n;
}

/* ---------------------------------------------------------------------------
 * The disks
 * ------------------------------------------------------------------------ */

static bool ends_with(const char *s, const char *ext)
{
    size_t n = strlen(s), e = strlen(ext);
    return n > e && !strcasecmp(s + n - e, ext);
}

static int kind_of(const char *name, uint64_t size)
{
    static const char *const IMG[] = { ".img", ".ima", ".vfd", ".flp", ".dsk", ".hdd", ".raw" };
    if (size >= 0x80000000ull || size < 160 * 1024) return -1;  /* past 2 GB the board's files don't go */
    if (ends_with(name, ".iso")) return P3_M_CD;
    for (size_t i = 0; i < sizeof IMG / sizeof IMG[0]; i++)
        if (ends_with(name, IMG[i])) return p3c_floppy_size(size) ? P3_M_FLOPPY : P3_M_HD;
    return -1;
}

static int scan_dir(const char *dir, const char *prefix, p3_media_t *out, int n, int max, int depth)
{
    DIR *d = opendir(dir);
    if (!d) return n;
    struct dirent *de;
    while ((de = readdir(d)) != NULL && n < max) {
        if (de->d_name[0] == '.') continue;
        char p[P3_PATH_MAX];
        int pl = snprintf(p, sizeof p, "%s/%s", dir, de->d_name);
        if (pl >= (int)sizeof p - 1) continue;
        struct stat st;
        if (stat(p, &st) != 0) continue;
        char name[P3_NAME_MAX * 2];
        int nl = snprintf(name, sizeof name, "%s%s", prefix, de->d_name);
        if (nl >= (int)sizeof name - 1) continue;
        if (S_ISDIR(st.st_mode)) {
            if (depth == 0 && nl < 100) {
                char pre[P3_NAME_MAX * 2];
                snprintf(pre, sizeof pre, "%.100s/", name);
                n = scan_dir(p, pre, out, n, max, 1);
            }
            continue;
        }
        int k = kind_of(de->d_name, (uint64_t)st.st_size);
        if (k < 0) continue;
        p3_media_t *m = &out[n++];
        memcpy(m->name, name, (size_t)nl + 1);
        m->kind = (uint8_t)k;
        m->kb = (uint32_t)((uint64_t)st.st_size / 1024);
    }
    closedir(d);
    return n;
}

static int media_cmp(const void *a, const void *b)
{
    const p3_media_t *x = a, *y = b;
    if (x->kind != y->kind) return x->kind - y->kind;
    return strcasecmp(x->name, y->name);
}

int p3_media_scan(p3_media_t *out, int max)
{
    int n = scan_dir(p3_root(), "", out, 0, max, 0);
    qsort(out, (size_t)n, sizeof *out, media_cmp);
    return n;
}

void p3_media_new_name(uint32_t kb, char *out, size_t n)
{
    char p[P3_PATH_MAX];
    struct stat st;
    for (int i = 1; i < 1000; i++) {
        snprintf(out, n, "%s%d.img", kb <= 2880 ? "disquete" : "disco", i);
        p3_media_path(out, p, sizeof p);
        if (stat(p, &st) != 0) return;
    }
}

/* ---------------------------------------------------------------------------
 * Settings
 * ------------------------------------------------------------------------ */

void p3_cfg_default(p3_cfg_t *c)
{
    memset(c, 0, sizeof *c);
    c->gen = 4;
    c->fpu = 0;
    c->adlib = 1;
    c->boot = P3C_BOOT_HD;
    c->mem_mb = 8;
    c->osk = P3_OSK_NO_HW;
    c->pad = P3_PAD_KEYS;
    c->padkey[P3_PADKEY_A] = 0x1D;              /* Ctrl  */
    c->padkey[P3_PADKEY_B] = 0x38;              /* Alt   */
    c->padkey[P3_PADKEY_L] = 0x39;              /* Space */
    c->padkey[P3_PADKEY_R] = 0x1C;              /* Enter */
    c->touch_speed = 2;
    c->volume = 3;
}

static void cfg_path(char *out, size_t n) { snprintf(out, n, "%s/ajustes.txt", p3_root()); }

void p3_cfg_load(p3_cfg_t *c)
{
    p3_cfg_default(c);
    char p[P3_PATH_MAX];
    cfg_path(p, sizeof p);
    FILE *f = fopen(p, "r");
    if (!f) return;
    char line[200];
    while (fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        char *v = eq + 1;
        v[strcspn(v, "\r\n")] = 0;
        int n = atoi(v);
        if (!strcmp(line, "cpu") && (n == 3 || n == 4)) c->gen = (uint8_t)n;
        else if (!strcmp(line, "fpu")) c->fpu = n != 0;
        else if (!strcmp(line, "adlib")) c->adlib = n != 0;
        else if (!strcmp(line, "boot") && n >= 0 && n <= P3C_BOOT_CD) c->boot = (uint8_t)n;
        else if (!strcmp(line, "mem") && n >= 2 && n <= 16) c->mem_mb = (uint8_t)n;
        else if (!strcmp(line, "fill")) c->fill = n != 0;
        else if (!strcmp(line, "osk") && n >= 0 && n <= P3_OSK_NO_HW) c->osk = (uint8_t)n;
        else if (!strcmp(line, "pad")) c->pad = n == P3_PAD_MOUSE ? P3_PAD_MOUSE : P3_PAD_KEYS;
        else if (!strcmp(line, "touch") && n >= 1 && n <= 4) c->touch_speed = (uint8_t)n;
        else if (!strcmp(line, "volume") && n >= 0 && n <= 4) c->volume = (uint8_t)n;
        else if (!strcmp(line, "test")) c->test = n != 0;   /* written by hand: the test when it opens */
        else if (!strncmp(line, "padkey", 6) && line[6] >= '0' && line[6] < '0' + P3_PADKEY_N)
            c->padkey[line[6] - '0'] = (uint16_t)strtol(v, NULL, 16);
        else if (!strncmp(line, "drive", 5) && line[5] >= '0' && line[5] < '0' + P3_D_N)
            snprintf(c->drive[line[5] - '0'], sizeof c->drive[0], "%s", v);
    }
    fclose(f);
}

void p3_cfg_save(const p3_cfg_t *c)
{
    char p[P3_PATH_MAX], tmp[P3_PATH_MAX];
    cfg_path(p, sizeof p);
    snprintf(tmp, sizeof tmp, "%.300s.new", p);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "cpu=%d\nfpu=%d\nadlib=%d\nboot=%d\nmem=%d\nfill=%d\n", c->gen, c->fpu, c->adlib, c->boot, c->mem_mb,
            c->fill);
    fprintf(f, "osk=%d\npad=%d\ntouch=%d\nvolume=%d\n", c->osk, c->pad, c->touch_speed, c->volume);
    for (int i = 0; i < P3_PADKEY_N; i++) fprintf(f, "padkey%d=%x\n", i, c->padkey[i]);
    for (int i = 0; i < P3_D_N; i++) fprintf(f, "drive%d=%s\n", i, c->drive[i]);
    fclose(f);
    remove(p);
    rename(tmp, p);
}
