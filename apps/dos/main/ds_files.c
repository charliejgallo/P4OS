/*
 * P4OS - DOS: the card.
 *
 *   /sdcard/dos/
 *       c/                 the folder that is C: (FreeDOS goes here the first
 *                          time: KERNEL.SYS, COMMAND.COM, FREEDOS\BIN...);
 *                          games are copied into it from a computer
 *       *.img *.ima ...    floppy images (up to 2.88 MB) and hard disk
 *                          images (.hdd, .vhd, or an .img bigger than a
 *                          floppy), also one folder down
 *       <folder>/          any other folder can be D: (or C:)
 *       ajustes.txt        the settings
 *
 * The settings live in a file and not in the board's preferences, whose
 * keys stop at 15 characters and which the portal cannot read.
 */
#include "ds.h"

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

void *ds_psram(size_t n)
{
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
    return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return malloc(n);
#endif
}

/* The PC's state (xt_t: its registers, the lazy flags, the segments'
 * windows, ~8.5 KB) in internal RAM when there is room to spare: every
 * emulated instruction reads it and writes it several times, and the
 * board's interpreter is real time (docs/MEMORY.md). Its memory (1 MB),
 * disks and the rest stay in PSRAM. */
void *ds_mach_alloc(size_t n, bool want_internal, bool *internal)
{
    *internal = false;
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
    if (want_internal) {
        uint32_t hi = 0, hp = 0;
        aos_hal_heap_info(&hi, &hp);
        if (hi > n + 96 * 1024) {                      /* and the system keeps its room */
            void *p = heap_caps_malloc(n, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
            if (p) {
                *internal = true;
                return p;
            }
        }
    }
#else
    (void)want_internal;
#endif
    return ds_psram(n);
}

/* the PC's own memory, its disks' and folders': PSRAM */
void *xt_alloc(size_t n)
{
    return ds_psram(n ? n : 1);
}

void *xt_realloc(void *p, size_t n)
{
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
    return heap_caps_realloc(p, n ? n : 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return realloc(p, n ? n : 1);
#endif
}

void xt_free_buf(void *p)
{
    free(p);
}

static char s_root[96];

const char *ds_root(void)
{
    if (!s_root[0]) {
        const char *sd = aos_hal_path_sd_root();
        snprintf(s_root, sizeof s_root, "%s/dos", sd ? sd : ".");
    }
    return s_root;
}

static void mk(const char *p)
{
    if (mkdir(p, 0775) != 0 && errno != EEXIST) aos_hal_log(DS_TAG, "cannot make %s", p);
}

void ds_folders_make(void)
{
    char p[DS_PATH_MAX];
    mk(ds_root());
    snprintf(p, sizeof p, "%s/c", ds_root());
    mk(p);
}

void ds_media_path(const char *name, char *out, size_t n)
{
    snprintf(out, n, "%s/%s", ds_root(), name);
}

/* ---------------------------------------------------------------------------
 * FreeDOS
 * ------------------------------------------------------------------------ */

typedef struct { const char *path; const unsigned char *data; size_t len; } ds_fd_file_t;
extern const ds_fd_file_t ds_freedos[];
extern const int ds_freedos_n;

static const char FDCONFIG[] =
    "FILES=40\r\n"
    "BUFFERS=20\r\n"
    "LASTDRIVE=Z\r\n"
    "SHELL=C:\\COMMAND.COM C:\\ /E:1024 /P\r\n";

static const char AUTOEXEC[] =
    "@ECHO OFF\r\n"
    "SET PATH=C:\\FREEDOS\\BIN;C:\\\r\n"
    "SET DIRCMD=/O:GN\r\n"
    "SET BLASTER=A220 I7 D1 T3\r\n"
    "PROMPT $P$G\r\n"
    "REM El mouse esta en COM1: CuteMouse lo encuentra solo\r\n"
    "CTMOUSE > NUL\r\n"
    "REM Para el teclado latinoamericano: KEYB LA\r\n";

static bool write_file(const char *path, const void *data, size_t len)
{
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    bool ok = fwrite(data, 1, len, f) == len;
    fclose(f);
    return ok;
}

static bool exists(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0;
}

/* the two text files DOS reads at the start, when they are not there (without
 * AUTOEXEC.BAT DOS asks for the date and the time) */
static bool startup_files(const char *base)
{
    char p[DS_PATH_MAX];
    bool ok = true;
    snprintf(p, sizeof p, "%.200s/FDCONFIG.SYS", base);
    if (!exists(p)) ok &= write_file(p, FDCONFIG, sizeof FDCONFIG - 1);
    snprintf(p, sizeof p, "%.200s/AUTOEXEC.BAT", base);
    if (!exists(p)) ok &= write_file(p, AUTOEXEC, sizeof AUTOEXEC - 1);
    return ok;
}

bool ds_freedos_install(bool force)
{
    char base[DS_PATH_MAX], p[DS_PATH_MAX];
    snprintf(base, sizeof base, "%s/c", ds_root());
    snprintf(p, sizeof p, "%.200s/KERNEL.SYS", base);
    if (!force && exists(p)) return startup_files(base);
    mk(base);
    bool ok = true;
    for (int i = 0; i < ds_freedos_n; i++) {
        const ds_fd_file_t *f = &ds_freedos[i];
        /* the folders on the way */
        snprintf(p, sizeof p, "%.200s/%.100s", base, f->path);
        for (char *s = p + strlen(base) + 1; *s; s++) {
            if (*s != '/') continue;
            *s = 0;
            mk(p);
            *s = '/';
        }
        if (!write_file(p, f->data, f->len)) ok = false;
    }
    ok &= startup_files(base);
    aos_hal_log(DS_TAG, "FreeDOS %s in %s (%d files)", ok ? "installed" : "NOT installed", base, ds_freedos_n);
    return ok;
}

/* ---------------------------------------------------------------------------
 * The disks
 * ------------------------------------------------------------------------ */

static bool ends_with(const char *s, const char *ext)
{
    size_t n = strlen(s), e = strlen(ext);
    return n > e && !strcasecmp(s + n - e, ext);
}

static int kind_of(const char *name, uint32_t kb)
{
    if (ends_with(name, ".hdd") || ends_with(name, ".vhd")) return DS_M_HD;
    if (ends_with(name, ".img") || ends_with(name, ".ima") || ends_with(name, ".vfd") || ends_with(name, ".flp") ||
        ends_with(name, ".dsk") || ends_with(name, ".144") || ends_with(name, ".720"))
        return kb <= 2880 ? DS_M_FLOPPY : DS_M_HD;
    return -1;
}

static int scan_dir(const char *dir, const char *prefix, ds_media_t *out, int n, int max, int depth)
{
    DIR *d = opendir(dir);
    if (!d) return n;
    struct dirent *de;
    while ((de = readdir(d)) != NULL && n < max) {
        if (de->d_name[0] == '.') continue;
        char p[DS_PATH_MAX];
        int pl = snprintf(p, sizeof p, "%s/%s", dir, de->d_name);
        if (pl >= (int)sizeof p - 1) continue;
        struct stat st;
        if (stat(p, &st) != 0) continue;
        char name[DS_NAME_MAX * 2];
        int nl = snprintf(name, sizeof name, "%s%s", prefix, de->d_name);
        if (nl >= (int)sizeof name - 1) continue;
        if (S_ISDIR(st.st_mode)) {
            ds_media_t *m = &out[n++];
            memcpy(m->name, name, (size_t)nl + 1);
            m->kind = DS_M_FOLDER;
            m->kb = 0;
            if (depth == 0 && n < max) {
                char pre[DS_NAME_MAX * 2];
                snprintf(pre, sizeof pre, "%.100s/", name);
                n = scan_dir(p, pre, out, n, max, 1);
            }
            continue;
        }
        uint32_t kb = (uint32_t)(st.st_size / 1024);
        int k = kind_of(de->d_name, kb);
        if (k < 0) continue;
        ds_media_t *m = &out[n++];
        memcpy(m->name, name, (size_t)nl + 1);
        m->kind = (uint8_t)k;
        m->kb = kb;
    }
    closedir(d);
    return n;
}

static int media_cmp(const void *a, const void *b)
{
    const ds_media_t *x = a, *y = b;
    if (x->kind != y->kind) return x->kind - y->kind;
    return strcasecmp(x->name, y->name);
}

int ds_media_scan(ds_media_t *out, int max)
{
    int n = scan_dir(ds_root(), "", out, 0, max, 0);
    qsort(out, (size_t)n, sizeof *out, media_cmp);
    return n;
}

/* ---------------------------------------------------------------------------
 * Settings
 * ------------------------------------------------------------------------ */

static const struct { uint16_t khz8088, khz286; const char *name; } SPEEDS[DS_SPEED_N] = {
    { 4772, 4772, "4,77 MHz" }, { 8000, 8000, "8 MHz" }, { 10000, 10000, "10 MHz" },
    { 12000, 12000, "12 MHz" }, { 20000, 20000, "20 MHz" }, { 0, 0, "" },
};

uint32_t ds_speed_khz(int speed, int cpu)
{
    if (speed < 0 || speed >= DS_SPEED_N) speed = DS_SPEED_XT;
    return cpu == XT_CPU_286 ? SPEEDS[speed].khz286 : SPEEDS[speed].khz8088;
}

const char *ds_speed_name(int speed)
{
    return speed >= 0 && speed < DS_SPEED_N ? SPEEDS[speed].name : "";
}

void ds_cfg_default(ds_cfg_t *c)
{
    memset(c, 0, sizeof *c);
    c->cpu = XT_CPU_286;
    c->speed = DS_SPEED_AT12;
    c->video = XT_VID_VGA;
    c->adlib = 1;
    c->sb = 1;
    c->mouse = 1;
    c->mem_kb = 640;
    snprintf(c->drive[2], sizeof c->drive[2], "c");
    c->palette = DS_PAL_COLOR;
    c->scan = 1;
    c->mask = 0;
    c->bright = 100;
    c->osk = DS_OSK_NO_HW;
    c->pad = DS_PAD_KEYS;
    c->padkey[DS_PADKEY_A] = 0x1D;              /* Ctrl  */
    c->padkey[DS_PADKEY_B] = 0x38;              /* Alt   */
    c->padkey[DS_PADKEY_L] = 0x39;              /* Space */
    c->padkey[DS_PADKEY_R] = 0x1C;              /* Enter */
    c->touch_speed = 2;
    c->volume = 3;
    c->iram = 1;
}

static void cfg_path(char *out, size_t n)
{
    snprintf(out, n, "%s/ajustes.txt", ds_root());
}

void ds_cfg_load(ds_cfg_t *c)
{
    ds_cfg_default(c);
    char p[DS_PATH_MAX];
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
        if (!strcmp(line, "cpu")) c->cpu = n == XT_CPU_286 ? XT_CPU_286 : XT_CPU_8088;
        else if (!strcmp(line, "speed") && n >= 0 && n < DS_SPEED_N) c->speed = (uint8_t)n;
        else if (!strcmp(line, "video") && n >= 0 && n <= XT_VID_HGC) c->video = (uint8_t)n;
        else if (!strcmp(line, "adlib")) c->adlib = n != 0;
        else if (!strcmp(line, "sb")) c->sb = n != 0;
        else if (!strcmp(line, "mouse")) c->mouse = n != 0;
        else if (!strcmp(line, "boot_a")) c->boot_a = n != 0;
        else if (!strcmp(line, "mem") && n >= 256 && n <= 640) c->mem_kb = (uint16_t)n;
        else if (!strcmp(line, "palette") && n >= 0 && n < DS_PAL_N) c->palette = (uint8_t)n;
        else if (!strcmp(line, "scan") && n >= 0 && n <= 2) c->scan = (uint8_t)n;
        else if (!strcmp(line, "mask") && n >= 0 && n <= 2) c->mask = (uint8_t)n;
        else if (!strcmp(line, "bright") && n >= 60 && n <= 140) c->bright = (uint8_t)n;
        else if (!strcmp(line, "fill")) c->fill = n != 0;
        else if (!strcmp(line, "osk") && n >= 0 && n <= DS_OSK_NO_HW) c->osk = (uint8_t)n;
        else if (!strcmp(line, "pad")) c->pad = n == DS_PAD_GAMEPORT ? DS_PAD_GAMEPORT : DS_PAD_KEYS;
        else if (!strcmp(line, "touch") && n >= 1 && n <= 4) c->touch_speed = (uint8_t)n;
        else if (!strcmp(line, "volume") && n >= 0 && n <= 4) c->volume = (uint8_t)n;
        else if (!strcmp(line, "iram")) c->iram = n != 0;
        else if (!strncmp(line, "padkey", 6) && line[6] >= '0' && line[6] < '0' + DS_PADKEY_N)
            c->padkey[line[6] - '0'] = (uint16_t)strtol(v, NULL, 16);
        else if (!strncmp(line, "drive", 5) && line[5] >= '0' && line[5] < '0' + XT_DRIVES)
            snprintf(c->drive[line[5] - '0'], sizeof c->drive[0], "%s", v);
    }
    fclose(f);
}

void ds_cfg_save(const ds_cfg_t *c)
{
    char p[DS_PATH_MAX], tmp[DS_PATH_MAX];
    cfg_path(p, sizeof p);
    snprintf(tmp, sizeof tmp, "%.300s.new", p);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "cpu=%d\nspeed=%d\nvideo=%d\nadlib=%d\nsb=%d\nmouse=%d\nboot_a=%d\nmem=%d\n", c->cpu, c->speed,
            c->video, c->adlib, c->sb, c->mouse, c->boot_a, c->mem_kb);
    fprintf(f, "palette=%d\nscan=%d\nmask=%d\nbright=%d\nfill=%d\n", c->palette, c->scan, c->mask, c->bright, c->fill);
    fprintf(f, "osk=%d\npad=%d\ntouch=%d\nvolume=%d\niram=%d\n", c->osk, c->pad, c->touch_speed, c->volume, c->iram);
    for (int i = 0; i < DS_PADKEY_N; i++) fprintf(f, "padkey%d=%x\n", i, c->padkey[i]);
    for (int i = 0; i < XT_DRIVES; i++) fprintf(f, "drive%d=%s\n", i, c->drive[i]);
    fclose(f);
    remove(p);
    rename(tmp, p);
}
