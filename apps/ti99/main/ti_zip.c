/*
 * P4OS - TI-99/4A: files inside zip files.
 *
 * Only what such a zip holds: stored or deflated entries, read through the
 * central directory. A cartridge in MAME's format (.rpk) is a zip too: its
 * layout.xml and its ROMs. Inflating is miniz's tinfl (MIT, third/tinfl.c),
 * under a name of the app's own (ti_tinfl.c).
 */
#include "ti.h"

#include "aos_hal.h"

#define tinfl_decompress ti_tinfl_decompress
#include "../third/tinfl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define ZIP_MAX_OUT (16u * 1024 * 1024)        /* no image is bigger */
#define ZIP_IN_BUF  (16 * 1024)

static uint32_t rd16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t rd32(const uint8_t *p) { return rd16(p) | rd16(p + 2) << 16; }

int ti_zip_list(const char *path, ti_zent_t *out, int max)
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
        ti_zent_t e = { .method = rd16(h + 10), .csize = rd32(h + 20), .usize = rd32(h + 24),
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
static bool seek_data(FILE *f, const ti_zent_t *e)
{
    uint8_t h[30];
    return fseek(f, (long)e->local, SEEK_SET) == 0 && fread(h, 1, 30, f) == 30 && rd32(h) == 0x04034b50u &&
           fseek(f, (long)(rd16(h + 26) + rd16(h + 28)), SEEK_CUR) == 0;
}

/* Inflates (or copies) the entry, handing the bytes to 'sink'. */
static bool inflate_entry(FILE *f, const ti_zent_t *e, bool (*sink)(void *ctx, const uint8_t *p, size_t n), void *ctx)
{
    if (!seek_data(f, e)) return false;
    uint8_t *ibuf = ti_psram(ZIP_IN_BUF);
    bool ok = false;
    if (!ibuf) return false;
    if (e->method == 0) {
        uint32_t left = e->usize;
        ok = true;
        while (left && ok) {
            size_t n = left < ZIP_IN_BUF ? left : ZIP_IN_BUF;
            ok = fread(ibuf, 1, n, f) == n && sink(ctx, ibuf, n);
            left -= (uint32_t)n;
        }
        free(ibuf);
        return ok;
    }
    uint8_t *dict = ti_psram(TINFL_LZ_DICT_SIZE);
    tinfl_decompressor *d = ti_psram(sizeof *d);
    if (!dict || !d) goto done;
    tinfl_init(d);
    uint32_t cleft = e->csize, written = 0;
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
        if (out_n && !sink(ctx, dict + opos, out_n)) goto done;
        written += (uint32_t)out_n;
        opos = (opos + out_n) & (TINFL_LZ_DICT_SIZE - 1);
        if (st == TINFL_STATUS_DONE) {
            ok = written == e->usize;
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

typedef struct { uint8_t *p; size_t n, cap; } mem_t;

static bool to_mem(void *ctx, const uint8_t *p, size_t n)
{
    mem_t *m = ctx;
    if (m->n + n > m->cap) return false;
    memcpy(m->p + m->n, p, n);
    m->n += n;
    return true;
}

uint8_t *ti_zip_read(const char *path, const ti_zent_t *e)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    mem_t m = { ti_psram(e->usize + 1), 0, e->usize };
    bool ok = m.p && inflate_entry(f, e, to_mem, &m) && m.n == e->usize;
    fclose(f);
    if (!ok) {
        free(m.p);
        return NULL;
    }
    m.p[m.n] = 0;
    return m.p;
}

/* an entry by its name, case aside; a name without a folder also finds
 * it in one */
uint8_t *ti_zip_get(const char *path, const char *name, size_t *len)
{
    ti_zent_t *ents = ti_psram(sizeof(ti_zent_t) * 64);
    if (!ents) return NULL;
    int n = ti_zip_list(path, ents, 64);
    uint8_t *p = NULL;
    for (int i = 0; i < n && !p; i++) {
        const char *b = strrchr(ents[i].name, '/');
        b = b ? b + 1 : ents[i].name;
        if (strcasecmp(ents[i].name, name) != 0 && strcasecmp(b, name) != 0) continue;
        p = ti_zip_read(path, &ents[i]);
        if (p) *len = ents[i].usize;
    }
    free(ents);
    return p;
}
