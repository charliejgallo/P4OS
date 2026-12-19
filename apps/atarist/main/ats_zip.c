/*
 * P4OS - Atari ST: zip files (and gzip, which the list does not offer).
 *
 * Only what an archive of disks holds: stored or deflated entries, read
 * through the central directory, and a gzip file's one member. The Amiga
 * app's, as it is. Both are unpacked straight into a file, a buffer at a
 * time: the core reads its disks from files. Inflating is miniz's tinfl
 * (MIT, third/tinfl.c), under a name of the app's own (ats_tinfl.c).
 */
#include "ats.h"

#include "aos_hal.h"

#define tinfl_decompress ats_tinfl_decompress
#include "../third/tinfl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ZIP_MAX_OUT (4u * 1024 * 1024)         /* an HD floppy is 1.76 MB */
#define ZIP_IN_BUF  (16 * 1024)

static uint32_t rd16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t rd32(const uint8_t *p) { return rd16(p) | rd16(p + 2) << 16; }

int ats_zip_list(const char *path, ats_zent_t *out, int max)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    uint8_t tail[1024];
    int n = -1;
    if (fseek(f, 0, SEEK_END) != 0) goto done;
    long size = ftell(f);
    if (size < 22) goto done;
    long from = size > (long)sizeof tail ? size - (long)sizeof tail : 0;
    if (fseek(f, from, SEEK_SET) != 0) goto done;
    size_t got = fread(tail, 1, sizeof tail, f);
    long eocd = -1;
    for (long i = (long)got - 22; i >= 0; i--) {
        if (rd32(tail + i) == 0x06054b50u) {
            eocd = i;
            break;
        }
    }
    if (eocd < 0) goto done;
    uint32_t count = rd16(tail + eocd + 10);
    uint32_t cd = rd32(tail + eocd + 16);
    if (fseek(f, (long)cd, SEEK_SET) != 0) goto done;
    n = 0;
    for (uint32_t i = 0; i < count && n < max; i++) {
        uint8_t h[46];
        if (fread(h, 1, 46, f) != 46 || rd32(h) != 0x02014b50u) break;
        uint32_t nl = rd16(h + 28), xl = rd16(h + 30), cl = rd16(h + 32);
        ats_zent_t e = { .method = rd16(h + 10), .csize = rd32(h + 20), .usize = rd32(h + 24),
                        .local = rd32(h + 42) };
        char name[256];
        uint32_t keep = nl < sizeof name - 1 ? nl : (uint32_t)sizeof name - 1;
        if (fread(name, 1, keep, f) != keep) break;
        name[keep] = 0;
        if (fseek(f, (long)(nl - keep + xl + cl), SEEK_CUR) != 0) break;
        size_t len = strlen(name);
        if (!len || name[len - 1] == '/') continue;
        if (!strncmp(name, "__MACOSX/", 9)) continue;
        const char *base = strrchr(name, '/');
        base = base ? base + 1 : name;
        if (base[0] == '.') continue;
        if ((e.method != 0 && e.method != 8) || e.usize > ZIP_MAX_OUT) continue;
        snprintf(e.name, sizeof e.name, "%.127s", name);
        out[n++] = e;
    }
done:
    fclose(f);
    return n;
}

/* past an entry's local header, to its data */
static bool seek_data(FILE *f, const ats_zent_t *e)
{
    uint8_t h[30];
    return fseek(f, (long)e->local, SEEK_SET) == 0 && fread(h, 1, 30, f) == 30 && rd32(h) == 0x04034b50u &&
           fseek(f, (long)(rd16(h + 26) + rd16(h + 28)), SEEK_CUR) == 0;
}

/* past a gzip file's header, to its deflated data (RFC 1952) */
static bool seek_gzip(FILE *f, uint32_t *csize)
{
    uint8_t h[10];
    if (fseek(f, 0, SEEK_END) != 0) return false;
    long size = ftell(f);
    if (size < 18 || fseek(f, 0, SEEK_SET) != 0 || fread(h, 1, 10, f) != 10) return false;
    if (h[0] != 0x1F || h[1] != 0x8B || h[2] != 8) return false;
    uint8_t flg = h[3];
    if (flg & 4) {                                  /* FEXTRA */
        uint8_t x[2];
        if (fread(x, 1, 2, f) != 2 || fseek(f, (long)rd16(x), SEEK_CUR) != 0) return false;
    }
    for (int z = 0; z < 2; z++) {                   /* FNAME, FCOMMENT: zero-ended */
        if (!(flg & (z ? 16 : 8))) continue;
        uint8_t c = 1;
        while (c && fread(&c, 1, 1, f) == 1) {
        }
        if (c) return false;
    }
    if ((flg & 2) && fseek(f, 2, SEEK_CUR) != 0) return false;  /* FHCRC */
    long at = ftell(f);
    if (at < 0 || size - 8 < at) return false;
    *csize = (uint32_t)(size - 8 - at);
    return true;
}

/* Inflates (or copies) csize bytes from where f is, into out; usize, when
 * known (not 0), is checked. */
static bool inflate_to(FILE *f, int method, uint32_t csize, uint32_t usize, FILE *out)
{
    uint8_t *ibuf = ats_psram(ZIP_IN_BUF);
    bool ok = false;
    if (!ibuf) return false;
    if (method == 0) {
        uint32_t left = csize;
        ok = true;
        while (left && ok) {
            size_t n = left < ZIP_IN_BUF ? left : ZIP_IN_BUF;
            ok = fread(ibuf, 1, n, f) == n && fwrite(ibuf, 1, n, out) == n;
            left -= (uint32_t)n;
        }
        free(ibuf);
        return ok;
    }
    uint8_t *dict = ats_psram(TINFL_LZ_DICT_SIZE);
    tinfl_decompressor *d = ats_psram(sizeof *d);
    if (!dict || !d) goto done;
    tinfl_init(d);
    uint32_t cleft = csize, written = 0;
    size_t ihave = 0, ipos = 0, opos = 0;
    for (;;) {
        if (ipos == ihave && cleft) {
            ihave = cleft < ZIP_IN_BUF ? cleft : ZIP_IN_BUF;
            if (fread(ibuf, 1, ihave, f) != ihave) goto done;
            cleft -= (uint32_t)ihave;
            ipos = 0;
        }
        size_t in_n = ihave - ipos, out_n = TINFL_LZ_DICT_SIZE - opos;
        tinfl_status st = tinfl_decompress(d, ibuf + ipos, &in_n, dict, dict + opos, &out_n,
                                           cleft ? TINFL_FLAG_HAS_MORE_INPUT : 0);
        ipos += in_n;
        if (out_n && fwrite(dict + opos, 1, out_n, out) != out_n) goto done;
        written += (uint32_t)out_n;
        opos = (opos + out_n) & (TINFL_LZ_DICT_SIZE - 1);
        if (st == TINFL_STATUS_DONE) {
            ok = !usize || written == usize;
            break;
        }
        if (st < 0 || written > ZIP_MAX_OUT) break;
    }
done:
    free(ibuf);
    free(dict);
    free(d);
    return ok;
}

bool ats_unpack_to(const char *path, const ats_zent_t *e, const char *out_path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    uint32_t csize = 0;
    bool ok = e ? seek_data(f, e) : seek_gzip(f, &csize);
    if (!ok) {
        fclose(f);
        return false;
    }
    char tmp[ATS_PATH_MAX + 8];
    snprintf(tmp, sizeof tmp, "%s.tmp", out_path);
    FILE *o = fopen(tmp, "wb");
    if (!o) {
        fclose(f);
        return false;
    }
    ok = e ? inflate_to(f, (int)e->method, e->csize, e->usize, o) : inflate_to(f, 8, csize, 0, o);
    ok &= fclose(o) == 0;
    fclose(f);
    if (ok) {
        remove(out_path);
        ok = rename(tmp, out_path) == 0;
    }
    if (!ok) remove(tmp);
    return ok;
}
