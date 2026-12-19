/*
 * P4OS - Atari ST: the Store's pack (apps/atarist_p4.pak, made by
 * tools/mkpak.py): EmuTOS's 192 KB images in the languages P4OS speaks,
 * its version, licence and readme. Read in place: a TOS image is 192 KB,
 * read once each time the machine starts.
 *
 *   "P4STPAK1", u32 count, count x { char name[32]; u32 offset, size }, data
 */
#include "ats.h"

#include "aos_hal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PACK_NAME   "atarist_p4.pak"
#define PACK_MAX    32

static FILE *pack_open(uint32_t *count)
{
    const char *apps = aos_hal_path_apps();
    char p[ATS_PATH_MAX];
    snprintf(p, sizeof p, "%s/%s", apps ? apps : ".", PACK_NAME);
    FILE *f = fopen(p, "rb");
    if (!f) return NULL;
    uint8_t head[12];
    if (fread(head, 1, 12, f) != 12 || memcmp(head, "P4STPAK1", 8)) {
        fclose(f);
        return NULL;
    }
    *count = (uint32_t)head[8] | (uint32_t)head[9] << 8 | (uint32_t)head[10] << 16 | (uint32_t)head[11] << 24;
    if (*count > PACK_MAX) *count = PACK_MAX;
    return f;
}

static uint32_t le32(const uint8_t *b)
{
    return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
}

bool ats_pack_present(void)
{
    uint32_t n = 0;
    FILE *f = pack_open(&n);
    if (f) fclose(f);
    return f != NULL && n > 0;
}

int ats_pack_list(char names[][32], uint32_t *sizes, int max)
{
    uint32_t count = 0;
    FILE *f = pack_open(&count);
    if (!f) return 0;
    int n = 0;
    uint8_t e[40];
    for (uint32_t i = 0; i < count && n < max; i++) {
        if (fread(e, 1, 40, f) != 40) break;
        memcpy(names[n], e, 31);
        names[n][31] = 0;
        sizes[n] = le32(e + 36);
        n++;
    }
    fclose(f);
    return n;
}

uint8_t *ats_pack_read(const char *name, uint32_t *len)
{
    uint32_t count = 0;
    FILE *f = pack_open(&count);
    if (!f) return NULL;
    uint8_t e[40];
    uint8_t *out = NULL;
    for (uint32_t i = 0; i < count; i++) {
        if (fread(e, 1, 40, f) != 40) break;
        e[31] = 0;
        if (strcmp((const char *)e, name)) continue;
        uint32_t off = le32(e + 32), size = le32(e + 36);
        if (size > 1024 * 1024) break;
        out = ats_psram(size + 1);
        if (!out || fseek(f, (long)off, SEEK_SET) != 0 || fread(out, 1, size, f) != size) {
            free(out);
            out = NULL;
            break;
        }
        out[size] = 0;
        *len = size;
        break;
    }
    fclose(f);
    return out;
}
