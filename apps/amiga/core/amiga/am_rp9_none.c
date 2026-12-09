/*
 * P4OS - Amiga: in place of esp32ami's rp9.c. Amiga Forever's RP9
 * packages are not offered by the app (the disks it plays are .adf, .adz
 * and zips of them, unpacked by the app itself), so nothing is a package
 * here and nothing needs zlib or miniz inside the core.
 */
#include "amiga_internal.h"
#include "rp9.h"

bool rp9_read(const char *path, rp9_t *rp9)
{
    (void)path;
    (void)rp9;
    return false;
}

bool rp9_member(const char *path, const char *name, uint8_t *dst, uint32_t max, uint32_t *size)
{
    (void)path;
    (void)name;
    (void)dst;
    (void)max;
    (void)size;
    return false;
}

bool rp9_extract(const char *path, const char *name, const char *out_path)
{
    (void)path;
    (void)name;
    (void)out_path;
    return false;
}

bool amiga_rp9_machine(const char *path, amiga_rp9_machine_t *m)
{
    (void)path;
    (void)m;
    return false;
}
