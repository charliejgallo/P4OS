/*
 * P4OS - Linux: the card and the settings.
 *
 * linux/ on the card holds the systems, a folder each:
 *
 *   linux/p4os/Image          the kernel (RV32, Linux's "Image" format)
 *   linux/p4os/rootfs.ext4    its disk (or rootfs.ext2, disk.img), the root
 *   linux/p4os/cmdline.txt    the kernel's command line (optional)
 *   linux/p4os/name           what the list calls it (optional)
 *   linux/p4os/state.bin      where it was left (the app writes it)
 *
 * The settings are preferences (lnx_*).
 */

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

#include "lnx.h"

void *lnx_psram_raw(size_t n)
{
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
    return heap_caps_malloc(n ? n : 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return malloc(n ? n : 1);
#endif
}

void *lnx_psram(size_t n)
{
    void *p = lnx_psram_raw(n);
    if (!p) p = malloc(n ? n : 1);
    if (p) memset(p, 0, n);
    return p;
}

/* ---- settings ---- */

void lnx_cfg_load(lnx_cfg_t *c)
{
    memset(c, 0, sizeof *c);
    c->save = 1;
    int32_t v;
    if (aos_hal_pref_get_i32("lnx_ram", &v) && v >= 0 && v <= 64) c->ram_mb = (uint8_t)v;
    if (aos_hal_pref_get_i32("lnx_osk", &v) && v >= 0 && v <= LX_OSK_NEVER) c->osk = (uint8_t)v;
    if (aos_hal_pref_get_i32("lnx_big", &v)) c->big = v != 0;
    if (aos_hal_pref_get_i32("lnx_save", &v)) c->save = v != 0;
    if (!aos_hal_pref_get_str("lnx_last", c->last, sizeof c->last)) c->last[0] = 0;
}

void lnx_cfg_save(const lnx_cfg_t *c)
{
    aos_hal_pref_set_i32("lnx_ram", c->ram_mb);
    aos_hal_pref_set_i32("lnx_osk", c->osk);
    aos_hal_pref_set_i32("lnx_big", c->big);
    aos_hal_pref_set_i32("lnx_save", c->save);
    aos_hal_pref_set_str("lnx_last", c->last);
}

/* ---- the card ---- */

static char s_root[96];

const char *lnx_root(void)
{
    if (!s_root[0]) {
        const char *sd = aos_hal_path_sd_root();
        snprintf(s_root, sizeof s_root, "%s/linux", sd ? sd : ".");
    }
    return s_root;
}

void lnx_folders_make(void)
{
    if (mkdir(lnx_root(), 0775) != 0 && errno != EEXIST) aos_hal_log(LX_TAG, "cannot make %s", lnx_root());
}

void lnx_sys_path(const lnx_sys_t *s, const char *file, char *out, size_t n)
{
    snprintf(out, n, "%s/%s/%s", lnx_root(), s->dir, file);
}

static bool file_size(const char *path, uint32_t *kb)
{
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) return false;
    if (kb) *kb = (uint32_t)(st.st_size / 1024);
    return true;
}

void lnx_sys_disk(const lnx_sys_t *s, char *out, size_t n)
{
    static const char *const names[] = { "rootfs.ext4", "rootfs.ext2", "disk.img" };
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        lnx_sys_path(s, names[i], out, n);
        if (file_size(out, NULL)) return;
    }
    out[0] = 0;
}

int lnx_sys_scan(lnx_sys_t *out, int max)
{
    int n = 0;
    DIR *d = opendir(lnx_root());
    if (!d) return 0;
    struct dirent *e;
    char p[LX_PATH_MAX];
    while ((e = readdir(d)) && n < max) {
        if (e->d_name[0] == '.' || strlen(e->d_name) >= LX_NAME_MAX) continue;
        lnx_sys_t *s = &out[n];
        memset(s, 0, sizeof *s);
        lnx_copy(s->dir, sizeof s->dir, e->d_name);
        lnx_sys_path(s, "Image", p, sizeof p);
        if (!file_size(p, &s->kernel_kb)) continue;
        lnx_sys_disk(s, p, sizeof p);
        uint32_t kb = 0;
        s->has_disk = p[0] && file_size(p, &kb);
        s->disk_mb = kb / 1024;
        lnx_sys_path(s, "state.bin", p, sizeof p);
        s->has_state = file_size(p, NULL);
        lnx_copy(s->title, sizeof s->title, s->dir);
        lnx_sys_path(s, "name", p, sizeof p);
        FILE *f = fopen(p, "r");
        if (f) {
            char t[LX_NAME_MAX];
            if (fgets(t, sizeof t, f)) {
                t[strcspn(t, "\r\n")] = 0;
                if (t[0]) lnx_copy(s->title, sizeof s->title, t);
            }
            fclose(f);
        }
        n++;
    }
    closedir(d);
    /* by name */
    for (int i = 1; i < n; i++)
        for (int j = i; j > 0 && strcmp(out[j - 1].title, out[j].title) > 0; j--) {
            lnx_sys_t t = out[j];
            out[j] = out[j - 1];
            out[j - 1] = t;
        }
    return n;
}
