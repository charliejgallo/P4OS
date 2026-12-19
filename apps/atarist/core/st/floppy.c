/*
 * Floppy disk images for drives A: and B:.
 *
 *   .ST   raw sectors, track by track (side 0, side 1, ...). Kept open and
 *         read and written sector by sector; write-protected if the file is
 *         read-only.
 *   .MSA  Magic Shadow Archiver: run-length coded tracks. Unpacked once
 *         into a hidden raw copy next to it (".NAME.MSA.st") and used from
 *         there; what the ST writes goes into the copy, and the MSA is
 *         packed again from it once the drive has been still a while
 *         (st_floppy_flush()) and at eject. Write-protected if the MSA is
 *         read-only.
 *   .STX  Pasti: each track as the WD1772 read it from an original disk,
 *         copy protection and all (its ID fields where they lie, their
 *         flags, data, fuzzy bits, read times, the raw track). A track's
 *         record is read from the file as the head reaches it. The image
 *         itself is never written: what the ST writes, sectors and
 *         formatted tracks, goes into a side file beside it.
 *
 * The controller sees a track (floppy_track()): its ID fields in order
 * around it. A raw image's are where TOS formats them.
 */
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#ifndef ST_P4OS
#include <utime.h>
#endif
#include <sys/stat.h>
#include "diskspace.h"
#include "st_internal.h"

#define SECTOR          512
#define MAX_TRACKS      86
#define MAX_SPT         22      /* up to HD geometry */

/* A track as TOS formats it: 60 bytes of gap, then each sector 614 bytes
 * from its sync bytes (12 x $00, 3 x $A1, then the $FE mark); eleven or
 * more don't fit at that spacing: closer together
 */
#define TRACK_BYTES     6250
#define TRACK_GAP       60
#define SECTOR_SPACING  614
#define ID_MARK         15      /* the $FE mark, from a sector's sync bytes */

/* Pasti's track flags, and its sectors' (the WD1772's status bits and more) */
#define STX_SECT        0x01    /* sector descriptors */
#define STX_IMAGE       0x40    /* a track image */
#define STX_SYNC        0x80    /* the image's header has the first sync's offset */
#define STX_BIT_WIDTH   0x01
#define STX_CRC         0x08
#define STX_RNF         0x10
#define STX_DELETED     0x20
#define STX_FUZZY       0x80

/* Where a track's sector has its data, fuzzy mask, timing values in its
 * record (STX), or what the ST wrote over it
 */
typedef struct {
    int data, size, fuzzy, timing;      /* offsets, -1: none */
    int written;                        /* its entry in stx_t's written, -1: none */
} where_t;

/* What the ST wrote on a Pasti disk: kept in a side file next to the image
 * (".<name>.STX.st", as an MSA's copy is named), "STXW" then records in
 * the order they were written, each with an 8-byte header:
 *
 *   a sector:  track, side, sector, size code, its position's bit (2 bytes,
 *              little-endian), flags (bit 0: a deleted data mark), 0; data
 *   a track a write track formatted: track, side, its IDs' count, 0, its
 *              length (2 bytes, little-endian), 0, 1; then each ID's 12
 *              bytes (the 6 as on the disk, its $FE's bit, 2 bytes, flags:
 *              $01 the ID's CRC wrong, $02 no data field, $04 the data's
 *              CRC wrong, $08 deleted; 3 x 0), then the data fields of
 *              those with one, one after the other
 *
 * A formatted track takes the place of the image's for good: the sectors
 * written there before it no longer count, those written after do.
 */
#define WRITTEN_MAX     2048
#define WRITTEN_HEADER  8
#define FORMAT_ID       12
#define KIND_TRACK      1               /* (the header's last byte; 0: a sector) */

#define WRITTEN_DELETED     0x01
#define WRITTEN_DATA_CRC    0x02        /* (a formatted track's only) */
#define WRITTEN_IN_TRACK    0x80        /* its data in a formatted track's record */

typedef struct {
    uint8_t track, side, sector, size;
    uint16_t bit;
    uint8_t flags;                      /* WRITTEN_* */
    uint32_t offset;                    /* its data in the side file */
} written_t;

typedef struct {
    uint32_t pos[MAX_TRACKS][2];        /* each track record's offset in the file, 0: none */
    uint8_t revision;
    uint8_t *record;                    /* the cached track's record */
    uint32_t record_max;                /* its buffer's size */
    uint32_t record_size;
    int image, image_size;              /* the track image in it, -1: none */
    char side_path[208];                /* the side file with the ST's writes */
    FILE *side;                         /* (opened at the first write, or found) */
    written_t *written;                 /* the sectors that count, in the order written */
    int written_count, written_space;   /* (grown as needed: 24 KB for WRITTEN_MAX, the MaTouch's PSRAM) */
    uint32_t formatted[MAX_TRACKS][2];  /* a formatted track's record in the side file, 0: none */
} stx_t;

typedef struct {
    int key;                            /* (track * 2 + side) + 1, 0: none */
    floppy_track_t t;
    where_t at[FLOPPY_MAX_SECTORS];
} track_cache_t;

typedef struct {
    char path[200];
    FILE *file;                 /* .ST, .STX */
    uint8_t *data;              /* .MSA, unpacked */
    stx_t *stx;                 /* .STX */
    track_cache_t *cache;       /* the track floppy_track() gave last */
    bool write_protected;
    bool msa;                   /* .MSA: the file is its unpacked copy */
    bool msa_dirty;             /* written since the MSA was last packed */
    uint8_t msa_written[(MAX_TRACKS * 2 + 7) / 8];  /* which tracks (track * 2 + side) */
    time_t msa_time;            /* the MSA's time as last seen (changed: not ours to copy from) */
    int tracks, sides, spt;
} disk_t;

static disk_t disks[2];

static uint32_t s_fuzzy = 0x2545F491;   /* fuzzy bits' generator */

static uint32_t le32(const uint8_t *p)
{
    return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t le16(const uint8_t *p)
{
    return p[0] | (p[1] << 8);
}

static uint16_t be16(const uint8_t *p)
{
    return (p[0] << 8) | p[1];
}

static bool has_extension(const char *path, const char *ext)
{
    size_t len = strlen(path), elen = strlen(ext);
    if (len < elen) {
        return false;
    }
    for (size_t i = 0; i < elen; i++) {
        if (tolower((unsigned char)path[len - elen + i]) != ext[i]) {
            return false;
        }
    }
    return true;
}

/* Geometry of a raw image: the boot sector's BPB if it fits the file size,
 * else the usual formats by size.
 */
static bool st_geometry(const uint8_t *boot, long size, disk_t *d)
{
    int spt = le16(boot + 0x18), sides = le16(boot + 0x1A);
    if (spt >= 8 && spt <= MAX_SPT && sides >= 1 && sides <= 2 &&
        size % (SECTOR * spt * sides) == 0) {
        int tracks = size / (SECTOR * spt * sides);
        if (tracks >= 1 && tracks <= MAX_TRACKS) {
            d->spt = spt;
            d->sides = sides;
            d->tracks = tracks;
            return true;
        }
    }
    static const int spts[] = { 9, 10, 11, 18, 8 };
    for (sides = 2; sides >= 1; sides--) {
        for (size_t i = 0; i < sizeof(spts) / sizeof(spts[0]); i++) {
            long track_bytes = (long)SECTOR * spts[i] * sides;
            if (size % track_bytes == 0 && size / track_bytes >= 78 &&
                size / track_bytes <= MAX_TRACKS) {
                d->spt = spts[i];
                d->sides = sides;
                d->tracks = size / track_bytes;
                return true;
            }
        }
    }
    return false;
}

static bool open_st(disk_t *d, const char *path)
{
    d->file = fopen(path, "r+b");
    if (d->file == NULL) {
        d->file = fopen(path, "rb");
        d->write_protected = true;
    }
    if (d->file == NULL) {
        return false;
    }
    uint8_t boot[SECTOR];
    fseek(d->file, 0, SEEK_END);
    long size = ftell(d->file);
    fseek(d->file, 0, SEEK_SET);
    if (size < SECTOR || fread(boot, 1, SECTOR, d->file) != SECTOR || !st_geometry(boot, size, d)) {
        ST_LOGW("%s: not a floppy image (%ld bytes)", path, size);
        fclose(d->file);
        d->file = NULL;
        return false;
    }
    return true;
}

/* Where an MSA image's unpacked copy goes: ".<name>.st" next to it (hidden
 * from the disk lists and from C:)
 */
static void hidden_path(const char *path, const char *ext, char *out, size_t len)
{
    const char *slash = strrchr(path, '/');
    int dir = slash ? (int)(slash - path) + 1 : 0;
    snprintf(out, len, "%.*s.%s.%s", dir, path, path + dir, ext);
}

void st_floppy_unpacked_path(const char *path, char *out, size_t len)
{
    hidden_path(path, "st", out, len);
}

/* Unpack one track: $E5 <byte> <count.w> repeats a byte, anything else is
 * literal; a track of full length is stored as is
 */
static void msa_unpack(const uint8_t *packed, int len, uint8_t *out, int track_bytes)
{
    if (len == track_bytes) {
        memcpy(out, packed, track_bytes);
        return;
    }
    int o = 0;
    for (int i = 0; i < len && o < track_bytes;) {
        if (packed[i] == 0xE5 && i + 3 < len) {
            int n = be16(packed + i + 2);
            while (n-- > 0 && o < track_bytes) {
                out[o++] = packed[i + 1];
            }
            i += 4;
        } else {
            out[o++] = packed[i++];
        }
    }
    memset(out + o, 0, track_bytes - o);
}

/* Pack one track as msa_unpack() reads it: a run of 4 or more bytes, and
 * any $E5 (the marker itself), as $E5 <byte> <count.w>, the rest literal.
 * The packed length, or 0 if it wouldn't be shorter (the track is then
 * stored as is: a length of track_bytes means unpacked)
 */
static int msa_pack(const uint8_t *in, int track_bytes, uint8_t *out)
{
    int o = 0;
    for (int i = 0; i < track_bytes;) {
        int run = 1;
        while (i + run < track_bytes && in[i + run] == in[i]) {
            run++;
        }
        if (run >= 4 || in[i] == 0xE5) {
            if (o + 4 >= track_bytes) {
                return 0;
            }
            out[o++] = 0xE5;
            out[o++] = in[i];
            out[o++] = run >> 8;
            out[o++] = run;
            i += run;
        } else {
            if (o + 1 >= track_bytes) {
                return 0;
            }
            out[o++] = in[i++];
        }
    }
    return o;
}

/* MSA: unpacked once into a raw copy on the same card and used from there
 * (an unpacked disk would take up to 900 KB of memory); in memory only if
 * that copy can't be written (then write-protected). A copy newer than the
 * MSA (written, the MSA not packed again: the power went) is packed at
 * insert.
 */
static bool open_msa(disk_t *d, const char *path)
{
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        return false;
    }
    uint8_t hdr[10];
    bool ok = fread(hdr, 1, sizeof(hdr), f) == sizeof(hdr) && be16(hdr) == 0x0E0F;
    int spt = be16(hdr + 2), sides = be16(hdr + 4) + 1;
    int first = be16(hdr + 6), last = be16(hdr + 8);
    ok = ok && spt >= 1 && spt <= MAX_SPT && sides <= 2 && first <= last && last < MAX_TRACKS;
    if (!ok) {
        ST_LOGW("%s: not an MSA image", path);
        fclose(f);
        return false;
    }
    d->spt = spt;
    d->sides = sides;
    d->tracks = last + 1;
    d->msa = true;
    FILE *w = fopen(path, "r+b");
    d->write_protected = w == NULL;
    if (w != NULL) {
        fclose(w);
    }
    int track_bytes = spt * SECTOR;
    long size = (long)d->tracks * sides * track_bytes;

    char copy[sizeof(d->path) + 8];
    st_floppy_unpacked_path(path, copy, sizeof(copy));
    struct stat ms, cs;
    d->msa_time = stat(path, &ms) == 0 ? ms.st_mtime : 0;
    if (d->msa_time != 0 && stat(copy, &cs) == 0 && cs.st_size == size &&
        cs.st_mtime >= ms.st_mtime) {
        fclose(f);
        d->file = d->write_protected ? NULL : fopen(copy, "r+b");
        if (d->file == NULL) {
            d->file = fopen(copy, "rb");
            d->write_protected = true;
        }
        /* (FAT's times step by 2 s) */
        d->msa_dirty = !d->write_protected && cs.st_mtime > ms.st_mtime + 2;
        if (d->msa_dirty) {
            memset(d->msa_written, 0xFF, sizeof(d->msa_written));   /* (which, not known) */
        }
        return d->file != NULL;
    }

    FILE *out = fopen(copy, "wb");
    if (out == NULL) {
        d->data = calloc(d->tracks * sides, track_bytes);
        d->write_protected = true;
    }
    uint8_t *packed = malloc(track_bytes);
    uint8_t *track = malloc(track_bytes);
    ok = (out != NULL || d->data != NULL) && packed != NULL && track != NULL;

    for (int t = 0; ok && t <= last; t++) {
        for (int s = 0; ok && s < sides; s++) {
            memset(track, 0, track_bytes);
            if (t >= first) {
                uint8_t lenb[2];
                int len = fread(lenb, 1, 2, f) == 2 ? be16(lenb) : -1;
                if (len <= 0 || len > track_bytes || (int)fread(packed, 1, len, f) != len) {
                    ok = false;
                    break;
                }
                msa_unpack(packed, len, track, track_bytes);
            }
            if (out != NULL) {
                ok = fwrite(track, 1, track_bytes, out) == (size_t)track_bytes;
            } else {
                memcpy(d->data + (t * sides + s) * track_bytes, track, track_bytes);
            }
        }
    }
    free(packed);
    free(track);
    fclose(f);
    if (out != NULL) {
        ok = fclose(out) == 0 && ok;
        if (ok) {
            d->file = d->write_protected ? NULL : fopen(copy, "r+b");
            if (d->file == NULL) {
                d->file = fopen(copy, "rb");
                d->write_protected = true;
            }
            ok = d->file != NULL;
        } else {
            remove(copy);
        }
    }
    if (!ok) {
        ST_LOGW("%s: damaged MSA image", path);
        free(d->data);
        d->data = NULL;
        return false;
    }
    return true;
}

/* STX: the track records found (their offsets by track and side), the
 * buffer for the biggest
 */
/* Room for n more written sectors */
static bool written_room(stx_t *x, int n)
{
    if (x->written_count + n <= x->written_space) {
        return true;
    }
    int room = x->written_space ? x->written_space : 32;
    while (room < x->written_count + n) {
        room *= 2;
    }
    room = room > WRITTEN_MAX ? WRITTEN_MAX : room;
    written_t *w = room >= x->written_count + n ? ST_PSRAM_REALLOC(x->written, room * sizeof(written_t)) : NULL;
    if (w == NULL) {
        return false;
    }
    x->written = w;
    x->written_space = room;
    return true;
}

/* A written sector that counts now: in place of one at the same ID and
 * position, else added; its index, -1 when there's no room
 */
static int add_written(stx_t *x, written_t w)
{
    for (int k = 0; k < x->written_count; k++) {
        written_t *o = &x->written[k];
        if (o->track == w.track && o->side == w.side && o->sector == w.sector && o->bit == w.bit) {
            *o = w;
            return k;
        }
    }
    if (!written_room(x, 1)) {
        return -1;
    }
    x->written[x->written_count] = w;
    return x->written_count++;
}

/* A track formatted again: what was written there before is gone */
static void forget_track(stx_t *x, int track, int side)
{
    int n = 0;
    for (int k = 0; k < x->written_count; k++) {
        if (x->written[k].track != track || x->written[k].side != side) {
            x->written[n++] = x->written[k];
        }
    }
    x->written_count = n;
}

/* A formatted track's record at `pos` in the side file (its header read):
 * its sectors with data counted as written; false if it's damaged
 */
static bool load_formatted(stx_t *x, uint32_t pos, const uint8_t *h)
{
    int track = h[0], side = h[1], count = h[2];
    if (track >= MAX_TRACKS || side > 1 || count > FLOPPY_MAX_SECTORS) {
        return false;
    }
    forget_track(x, track, side);
    x->formatted[track][side] = pos;
    uint32_t data = pos + WRITTEN_HEADER + count * FORMAT_ID;
    for (int i = 0; i < count; i++) {
        uint8_t p[FORMAT_ID];
        if (fread(p, 1, FORMAT_ID, x->side) != FORMAT_ID) {
            return false;
        }
        if (p[8] & FLOPPY_NO_DATA) {
            continue;
        }
        uint8_t flags = WRITTEN_IN_TRACK | ((p[8] & FLOPPY_DELETED) ? WRITTEN_DELETED : 0) |
                        ((p[8] & FLOPPY_DATA_CRC) ? WRITTEN_DATA_CRC : 0);
        add_written(x, (written_t){ track, side, p[2], p[3] & 3, le16(p + 6), flags, data });
        data += 128 << (p[3] & 3);
    }
    return fseek(x->side, data, SEEK_SET) == 0;
}

static bool open_stx(disk_t *d, const char *path)
{
    d->file = fopen(path, "rb");
    if (d->file == NULL) {
        return false;
    }
    d->write_protected = true;
    uint8_t hdr[16];
    bool ok = fread(hdr, 1, sizeof(hdr), d->file) == sizeof(hdr) && memcmp(hdr, "RSY", 4) == 0 &&
              le16(hdr + 4) == 3;
    d->stx = ok ? ST_PSRAM_CALLOC(sizeof(stx_t)) : NULL;
    d->cache = ok ? ST_PSRAM_CALLOC(sizeof(track_cache_t)) : NULL;
    ok = ok && d->stx != NULL && d->cache != NULL;
    if (ok) {
        fseek(d->file, 0, SEEK_END);
        long size = ftell(d->file);
        stx_t *x = d->stx;
        x->revision = hdr[11];
        uint32_t pos = 16;
        for (int n = hdr[10]; ok && n > 0; n--) {
            uint8_t t[16];
            ok = fseek(d->file, pos, SEEK_SET) == 0 && fread(t, 1, sizeof(t), d->file) == sizeof(t);
            uint32_t len = ok ? le32(t) : 0;
            ok = ok && len >= 16 && pos + len <= (uint32_t)size;
            int track = t[14] & 0x7F, side = t[14] >> 7;
            if (ok && track < MAX_TRACKS) {
                x->pos[track][side] = pos;
                d->tracks = track + 1 > d->tracks ? track + 1 : d->tracks;
                d->sides = side + 1 > d->sides ? side + 1 : d->sides;
                x->record_max = len > x->record_max ? len : x->record_max;
            }
            pos += len;
        }
        x->record = ok ? ST_PSRAM_CALLOC(x->record_max) : NULL;
        ok = ok && x->record != NULL;
    }
    if (ok) {
        /* The ST's writes: kept in the side file (written to as they come;
         * a disk is writable where its image is)
         */
        stx_t *x = d->stx;
        st_floppy_unpacked_path(path, x->side_path, sizeof(x->side_path));
        FILE *probe = fopen(path, "r+b");
        d->write_protected = probe == NULL;
        if (probe) {
            fclose(probe);
        }
        x->side = fopen(x->side_path, d->write_protected ? "rb" : "r+b");
        uint8_t h[WRITTEN_HEADER];
        if (x->side && (fread(h, 1, 4, x->side) != 4 || memcmp(h, "STXW", 4) != 0)) {
            fclose(x->side);            /* (not ours: a new one replaces it at the first write) */
            x->side = NULL;
        }
        uint32_t at = 4;
        while (x->side && fread(h, 1, WRITTEN_HEADER, x->side) == WRITTEN_HEADER) {
            if (h[7] == KIND_TRACK) {
                if (!load_formatted(x, at, h)) {
                    ST_LOGW("%s: a formatted track's record damaged, the rest ignored", x->side_path);
                    break;
                }
            } else {
                written_t w = { h[0], h[1], h[2], h[3] & 3, le16(h + 4), h[6] & WRITTEN_DELETED,
                                at + WRITTEN_HEADER };
                add_written(x, w);
                fseek(x->side, 128 << w.size, SEEK_CUR);
            }
            at = (uint32_t)ftell(x->side);
        }
    }
    if (!ok) {
        ST_LOGW("%s: not a Pasti image", path);
        if (d->stx) {
            free(d->stx->record);
            free(d->stx->written);
        }
        free(d->stx);
        free(d->cache);
        fclose(d->file);
        d->file = NULL;
        d->stx = NULL;
        d->cache = NULL;
    }
    return ok;
}

void st_floppy_eject(int drive)
{
    if (drive < 0 || drive > 1) {
        return;
    }
    disk_t *d = &disks[drive];
    bool had = d->file != NULL || d->data != NULL;
    st_floppy_flush(drive);
    if (d->file) {
        fclose(d->file);
    }
    free(d->data);
    if (d->stx) {
        if (d->stx->side) {
            fclose(d->stx->side);
        }
        free(d->stx->record);
        free(d->stx->written);
    }
    free(d->stx);
    free(d->cache);
    memset(d, 0, sizeof(*d));
    if (had) {
        fdc_disk_changed(drive);
    }
}

bool st_floppy_insert(int drive, const char *path)
{
    if (drive < 0 || drive > 1) {
        return false;
    }
    st_floppy_eject(drive);
    disk_t *d = &disks[drive];
    bool ok = has_extension(path, ".msa") ? open_msa(d, path) :
              has_extension(path, ".stx") ? open_stx(d, path) : open_st(d, path);
    if (ok && d->cache == NULL) {
        d->cache = ST_PSRAM_CALLOC(sizeof(track_cache_t));
        ok = d->cache != NULL;
    }
    if (!ok) {
        if (d->file) {
            fclose(d->file);
        }
        free(d->data);
        memset(d, 0, sizeof(*d));
        return false;
    }
    snprintf(d->path, sizeof(d->path), "%s", path);
    if (d->msa_dirty) {
        st_floppy_flush(drive);
    }
    if (d->stx) {
        int formatted = 0;
        for (int t = 0; t < MAX_TRACKS; t++) {
            formatted += (d->stx->formatted[t][0] != 0) + (d->stx->formatted[t][1] != 0);
        }
        ST_LOGI("drive %c: %s, Pasti, %d tracks, %d side(s)%s; written: %d sectors, %d tracks formatted",
                'A' + drive, path, d->tracks, d->sides, d->write_protected ? ", write-protected" : "",
                d->stx->written_count, formatted);
    } else {
        ST_LOGI("drive %c: %s, %d tracks, %d side(s), %d sectors%s", 'A' + drive, path,
                d->tracks, d->sides, d->spt, d->write_protected ? ", write-protected" : "");
    }
    fdc_disk_changed(drive);
    return true;
}

const char *st_floppy_path(int drive)
{
    if (drive < 0 || drive > 1 || disks[drive].path[0] == 0) {
        return NULL;
    }
    return disks[drive].path;
}

bool st_floppy_write_protected(int drive)
{
    return drive >= 0 && drive <= 1 && floppy_present(drive) && disks[drive].write_protected;
}

/* ---- for the controller ------------------------------------------------- */

bool floppy_present(int drive)
{
    return disks[drive].file != NULL || disks[drive].data != NULL;
}

bool floppy_write_protected(int drive)
{
    return disks[drive].write_protected;
}

bool floppy_real_timing(int drive)
{
    return disks[drive].stx != NULL;
}

static long sector_offset(const disk_t *d, int track, int side, int sector)
{
    if (d->stx || track < 0 || track >= d->tracks || side >= d->sides || sector < 1 || sector > d->spt) {
        return -1;
    }
    return ((long)(track * d->sides + side) * d->spt + sector - 1) * SECTOR;
}

static uint16_t crc16(uint16_t crc, const uint8_t *p, int len)
{
    while (len--) {
        crc ^= *p++ << 8;
        for (int i = 0; i < 8; i++) {
            crc = (crc & 0x8000) ? (crc << 1) ^ 0x1021 : crc << 1;
        }
    }
    return crc;
}

/* An ID field with its CRC (the $A1 syncs and the $FE mark count) */
static void make_id(uint8_t *id, int track, int side, int sector, int size)
{
    static const uint8_t mark[] = { 0xA1, 0xA1, 0xA1, 0xFE };
    id[0] = track;
    id[1] = side;
    id[2] = sector;
    id[3] = size;
    uint16_t crc = crc16(crc16(0xFFFF, mark, 4), id, 4);
    id[4] = crc >> 8;
    id[5] = crc;
}

/* Sectors 1..count as TOS formats a track */
static void standard_track(track_cache_t *c, int track, int side, int count)
{
#ifdef ST_TT
    /* 12 sectors or more don't fit a double-density track: a high-density
     * one, twice the bytes a turn (500 kbit/s), as a 1.44 MB disk's 18 (the
     * TT's and the Falcon's drives; fdc.c reads it at that density only)
     */
    int length = count >= 12 ? 2 * TRACK_BYTES : TRACK_BYTES;
    int spacing = count <= 10 ? SECTOR_SPACING : (length - TRACK_GAP) / count;
    c->t.count = count;
    c->t.length = length;
#else
    int spacing = count <= 10 ? SECTOR_SPACING : (TRACK_BYTES - TRACK_GAP) / count;
    c->t.count = count;
    c->t.length = TRACK_BYTES;
#endif
    for (int i = 0; i < count; i++) {
        floppy_sector_t *s = &c->t.sector[i];
        make_id(s->id, track, side, i + 1, 2);
        s->flags = 0;
        s->bit = (TRACK_GAP + i * spacing + ID_MARK) * 8;
        s->read_time = 0;
        c->at[i] = (where_t){ -1, SECTOR, -1, -1, -1 };
    }
}

/* An STX track record into the cache: its IDs sorted by where they lie,
 * where each sector's data, fuzzy mask and timing values are
 */
static bool stx_track(disk_t *d, int track, int side)
{
    stx_t *x = d->stx;
    track_cache_t *c = d->cache;
    c->t.count = 0;
    c->t.length = TRACK_BYTES;
    x->image = -1;
    x->record_size = 0;
    uint32_t pos = track < MAX_TRACKS ? x->pos[track][side] : 0;
    if (pos == 0) {
        return true;                    /* not in the image: unformatted */
    }
    uint8_t *r = x->record;
    if (fseek(d->file, pos, SEEK_SET) != 0 || fread(r, 1, 16, d->file) != 16) {
        return false;
    }
    uint32_t len = le32(r);
    if (len > x->record_max || fread(r + 16, 1, len - 16, d->file) != len - 16) {
        return false;
    }
    x->record_size = len;
    int count = le16(r + 8), flags = le16(r + 10), length = le16(r + 12);
    if (!(flags & STX_SECT)) {
        /* Standard sectors, their data one after the other */
        count = count > FLOPPY_MAX_SECTORS ? FLOPPY_MAX_SECTORS : count;
        standard_track(c, track, side, count);
        for (int i = 0; i < count; i++) {
            c->at[i].data = 16 + i * SECTOR;
        }
        return true;
    }
    if (length >= 4000 && length <= 12000) {
        c->t.length = length;
    }
    int fuzzy = 16 + count * 16;
    int data = fuzzy + (int)le32(r + 4);
    if (count > FLOPPY_MAX_SECTORS || data > (int)len) {
        return false;
    }
    /* The track image, then the sectors' own data, then (revision 2) the
     * timing record, from the word after the last of them
     */
    int last = data;
    if (flags & STX_IMAGE) {
        int hdr = flags & STX_SYNC ? 4 : 2;
        x->image = data + hdr;
        x->image_size = le16(r + data + hdr - 2);
        last = x->image + x->image_size;
    }
    int fz = fuzzy;
    bool timed = false;
    for (int i = 0; i < count; i++) {
        const uint8_t *p = r + 16 + i * 16;
        floppy_sector_t *s = &c->t.sector[i];
        where_t *w = &c->at[i];
        memcpy(s->id, p + 8, 6);
        int f = p[14];
        s->flags = (f & STX_RNF) ? ((f & STX_CRC) ? FLOPPY_ID_CRC : 0) | FLOPPY_NO_DATA :
                   (f & STX_CRC) ? FLOPPY_DATA_CRC : 0;
        s->flags |= (f & STX_DELETED) ? FLOPPY_DELETED : 0;
        s->flags |= (f & STX_BIT_WIDTH) ? FLOPPY_BIT_WIDTH : 0;
        s->bit = le16(p + 4);
        s->read_time = le16(p + 6);
        w->size = 128 << (s->id[3] & 3);
        w->data = (f & STX_RNF) ? -1 : data + (int)le32(p);
        if (w->data >= 0 && w->data + w->size > last) {
            last = w->data + w->size;
        }
        w->fuzzy = -1;
        if (f & STX_FUZZY) {
            w->fuzzy = fz;
            fz += w->size;
        }
        timed |= (f & STX_BIT_WIDTH) != 0;
        w->timing = -1;
    }
    if (timed && x->revision == 2) {
        int t = (last + 1) & ~1;
        int end = t + 4 <= (int)len ? t + le16(r + t + 2) : 0;
        for (int i = 0, at = t + 4; i < count; i++) {
            if (c->t.sector[i].flags & FLOPPY_BIT_WIDTH) {
                c->at[i].timing = at + c->at[i].size / 8 <= end ? at : -1;
                at += c->at[i].size / 8;
            }
        }
    }
    c->t.count = count;
    /* In the order they pass the head (a few tracks list them otherwise) */
    for (int i = 1; i < count; i++) {
        for (int j = i; j > 0 && c->t.sector[j - 1].bit > c->t.sector[j].bit; j--) {
            floppy_sector_t s = c->t.sector[j];
            c->t.sector[j] = c->t.sector[j - 1];
            c->t.sector[j - 1] = s;
            where_t w = c->at[j];
            c->at[j] = c->at[j - 1];
            c->at[j - 1] = w;
        }
    }
    return true;
}

/* A track a write track formatted, from its record in the side file */
static bool formatted_track(disk_t *d, int track, int side)
{
    stx_t *x = d->stx;
    track_cache_t *c = d->cache;
    x->image = -1;
    x->record_size = 0;
    uint8_t h[WRITTEN_HEADER];
    if (x->side == NULL || fseek(x->side, x->formatted[track][side], SEEK_SET) != 0 ||
        fread(h, 1, WRITTEN_HEADER, x->side) != WRITTEN_HEADER || h[2] > FLOPPY_MAX_SECTORS) {
        return false;
    }
    c->t.count = h[2];
    c->t.length = le16(h + 4);
    for (int i = 0; i < c->t.count; i++) {
        uint8_t p[FORMAT_ID];
        if (fread(p, 1, FORMAT_ID, x->side) != FORMAT_ID) {
            c->t.count = i;
            return false;
        }
        floppy_sector_t *s = &c->t.sector[i];
        memcpy(s->id, p, 6);
        s->bit = le16(p + 6);
        s->flags = p[8] & (FLOPPY_ID_CRC | FLOPPY_NO_DATA | FLOPPY_DATA_CRC | FLOPPY_DELETED);
        s->read_time = 0;
        c->at[i] = (where_t){ -1, 128 << (p[3] & 3), -1, -1, -1 };
    }
    return true;
}

/* A sector the ST wrote: its data from the side file, a plain one now */
static void written_over(track_cache_t *c, int i, int k, const written_t *w)
{
    floppy_sector_t *s = &c->t.sector[i];
    c->at[i].written = k;
    c->at[i].size = 128 << w->size;
    c->at[i].fuzzy = -1;
    s->flags = (s->flags & FLOPPY_ID_CRC) | ((w->flags & WRITTEN_DELETED) ? FLOPPY_DELETED : 0) |
               ((w->flags & WRITTEN_DATA_CRC) ? FLOPPY_DATA_CRC : 0);
    s->read_time = 0;
}

const floppy_track_t *floppy_track(int drive, int track, int side)
{
    disk_t *d = &disks[drive];
    if (!floppy_present(drive) || d->cache == NULL) {
        return NULL;
    }
    track_cache_t *c = d->cache;
    int key = (track * 2 + side) + 1;
    if (c->key != key) {
        c->key = key;
        if (d->stx) {
            stx_t *x = d->stx;
            bool formatted = track < MAX_TRACKS && x->formatted[track][side];
            if (!(formatted ? formatted_track(d, track, side) : stx_track(d, track, side))) {
                ST_LOGW("%s: track %d side %d unreadable", d->path, track, side);
                c->t.count = 0;
            }
            for (int i = 0; i < c->t.count; i++) {
                c->at[i].written = -1;
                for (int k = 0; k < x->written_count; k++) {
                    const written_t *w = &x->written[k];
                    if (w->track == track && w->side == side && w->sector == c->t.sector[i].id[2] &&
                        w->bit == c->t.sector[i].bit) {
                        written_over(c, i, k, w);
                    }
                }
            }
        } else {
            standard_track(c, track, side, track < d->tracks && side < d->sides ? d->spt : 0);
        }
    }
    return &c->t;
}

static bool read_sector(int drive, int track, int side, int sector, uint8_t *buf);

int floppy_sector_data(int drive, int index, uint8_t *buf)
{
    disk_t *d = &disks[drive];
    track_cache_t *c = d->cache;
    if (!floppy_present(drive) || c == NULL || c->key == 0 || index < 0 || index >= c->t.count) {
        return 0;
    }
    const floppy_sector_t *s = &c->t.sector[index];
    const where_t *w = &c->at[index];
    if (s->flags & FLOPPY_NO_DATA) {
        return 0;
    }
    if (d->stx == NULL) {
        int track = (c->key - 1) >> 1, side = (c->key - 1) & 1;
        return read_sector(drive, track, side, s->id[2], buf) ? SECTOR : 0;
    }
    if (w->written >= 0) {
        FILE *f = d->stx->side;
        if (f == NULL || fseek(f, d->stx->written[w->written].offset, SEEK_SET) != 0 ||
            fread(buf, 1, w->size, f) != (size_t)w->size) {
            memset(buf, 0, w->size);
        }
        return w->size;
    }
    const uint8_t *r = d->stx->record;
    int size = d->stx->record_size;
    for (int i = 0; i < w->size; i++) {
        buf[i] = w->data + i < size ? r[w->data + i] : 0;
    }
    if (w->fuzzy >= 0) {
        /* A mask's 0 bits read as they please */
        for (int i = 0; i < w->size && w->fuzzy + i < size; i++) {
            s_fuzzy ^= s_fuzzy << 13;
            s_fuzzy ^= s_fuzzy >> 17;
            s_fuzzy ^= s_fuzzy << 5;
            uint8_t m = r[w->fuzzy + i];
            buf[i] = (buf[i] & m) | (s_fuzzy & ~m);
        }
    }
    return w->size;
}

int floppy_sector_timing(int drive, int index, uint16_t *times, int max)
{
    disk_t *d = &disks[drive];
    track_cache_t *c = d->cache;
    if (d->stx == NULL || c == NULL || index < 0 || index >= c->t.count ||
        !(c->t.sector[index].flags & FLOPPY_BIT_WIDTH)) {
        return 0;
    }
    const where_t *w = &c->at[index];
    int n = w->size / 16 < max ? w->size / 16 : max;
    for (int i = 0; i < n; i++) {
        if (w->timing >= 0) {
            const uint8_t *p = d->stx->record + w->timing + 2 * i;
            times[i] = be16(p);
        } else {
            /* Revision 0's Macrodos/Speedlock: a quarter of the sector at
             * each of these (Pasti's documentation)
             */
            static const uint16_t quarters[4] = { 127, 133, 121, 127 };
            times[i] = quarters[i * 4 / n];
        }
    }
    return n;
}

int floppy_track_image(int drive, uint8_t *buf, int max)
{
    disk_t *d = &disks[drive];
    if (d->stx == NULL || d->cache == NULL || d->cache->key == 0 || d->stx->image < 0) {
        return 0;
    }
    stx_t *x = d->stx;
    int n = x->image_size < max ? x->image_size : max;
    n = x->image + n <= (int)x->record_size ? n : (int)x->record_size - x->image;
    memcpy(buf, x->record + x->image, n > 0 ? n : 0);
    return n > 0 ? n : 0;
}

static bool read_sector(int drive, int track, int side, int sector, uint8_t *buf)
{
    disk_t *d = &disks[drive];
    long off = floppy_present(drive) ? sector_offset(d, track, side, sector) : -1;
    if (off < 0) {
        return false;
    }
    if (d->data) {
        memcpy(buf, d->data + off, SECTOR);
        return true;
    }
    return fseek(d->file, off, SEEK_SET) == 0 && fread(buf, 1, SECTOR, d->file) == SECTOR;
}

bool floppy_write_sector(int drive, int track, int side, int sector, const uint8_t *buf)
{
    disk_t *d = &disks[drive];
    long off = floppy_present(drive) ? sector_offset(d, track, side, sector) : -1;
    if (off < 0 || d->write_protected) {
        return false;
    }
    if (d->data) {
        memcpy(d->data + off, buf, SECTOR);
        return true;
    }
    if (d->msa) {
        d->msa_dirty = true;
        d->msa_written[(track * 2 + side) >> 3] |= 1 << ((track * 2 + side) & 7);
    }
    bool ok = fseek(d->file, off, SEEK_SET) == 0 && fwrite(buf, 1, SECTOR, d->file) == SECTOR;
    fflush(d->file);
    fsync(fileno(d->file));
    return ok;
}

/* The side file, made at the first write */
static bool open_side(stx_t *x)
{
    if (x->side == NULL) {
        x->side = fopen(x->side_path, "w+b");
        if (x->side == NULL || fwrite("STXW", 1, 4, x->side) != 4) {
            ST_LOGW("%s: can't write", x->side_path);
            if (x->side) {
                fclose(x->side);
                x->side = NULL;
            }
            return false;
        }
    }
    return true;
}

int floppy_write_data(int drive, int index, const uint8_t *buf, bool deleted)
{
    disk_t *d = &disks[drive];
    track_cache_t *c = d->cache;
    if (!floppy_present(drive) || c == NULL || c->key == 0 || index < 0 || index >= c->t.count ||
        d->write_protected) {
        return 0;
    }
    int track = (c->key - 1) >> 1, side = (c->key - 1) & 1;
    floppy_sector_t *s = &c->t.sector[index];
    if (d->stx == NULL) {
        return floppy_write_sector(drive, track, side, s->id[2], buf) ? SECTOR : 0;
    }
    /* Pasti: into the side file, a sector's record once and then in place
     * (one in a formatted track's record: a sector's record after it)
     */
    stx_t *x = d->stx;
    int code = s->id[3] & 3, size = 128 << code, k = c->at[index].written;
    if (!open_side(x)) {
        return 0;
    }
    bool ok;
    if (k < 0 || (x->written[k].flags & WRITTEN_IN_TRACK)) {
        if (k < 0 && !written_room(x, 1)) {
            return 0;
        }
        uint8_t h[WRITTEN_HEADER] = { track, side, s->id[2], code, s->bit & 0xFF, s->bit >> 8, deleted, 0 };
        ok = fseek(x->side, 0, SEEK_END) == 0 && fwrite(h, 1, sizeof(h), x->side) == sizeof(h);
        k = add_written(x, (written_t){ track, side, s->id[2], code, s->bit, deleted, (uint32_t)ftell(x->side) });
    } else {
        x->written[k].flags = deleted;
        ok = fseek(x->side, x->written[k].offset - 2, SEEK_SET) == 0 && fputc(deleted, x->side) != EOF;
        ok = ok && fseek(x->side, x->written[k].offset, SEEK_SET) == 0;
    }
    ok = ok && fwrite(buf, 1, size, x->side) == (size_t)size;
    fflush(x->side);
    fsync(fileno(x->side));
    written_over(c, index, k, &x->written[k]);
    return ok ? size : 0;
}

/* What a write track puts on the disk, a byte at a time from the index
 * for a turn: $F5 an $A1 sync (the first of a run presets the CRC, so the
 * three before a mark make it as a read checks it), $F6 a $C2, $F7 the
 * CRC's two bytes, the rest as written. A copy of the state reads ahead
 */
#define AT_SYNC     0x01                /* an $A1 sync */
#define AT_CRC      0x02                /* the first of an $F7's two */

typedef struct {
    int16_t i, pos;                     /* the next written byte; the next disk byte's place */
    int16_t crc_lo;                     /* an $F7's second byte still to come, -1: none */
    uint16_t crc;
    uint8_t at;                         /* the last byte's AT_* */
} stream_t;

static bool next_byte(const uint8_t *raw, int len, stream_t *s, uint8_t *b)
{
    if (s->pos >= TRACK_BYTES) {
        return false;
    }
    if (s->crc_lo >= 0) {
        *b = s->crc_lo;
        s->crc_lo = -1;
        s->at = 0;
        s->pos++;
        return true;
    }
    if (s->i >= len) {
        return false;
    }
    uint8_t r = raw[s->i++];
    if (r == 0xF7) {
        *b = s->crc >> 8;
        s->crc_lo = s->crc & 0xFF;
        s->at = AT_CRC;
        s->pos++;
        return true;
    }
    if (r == 0xF5 && (s->i == 1 || raw[s->i - 2] != 0xF5)) {
        s->crc = 0xFFFF;
    }
    *b = r == 0xF5 ? 0xA1 : r == 0xF6 ? 0xC2 : r;
    s->at = r == 0xF5 ? AT_SYNC : 0;
    s->crc = crc16(s->crc, b, 1);
    s->pos++;
    return true;
}

/* An ID as a read finds it: an $FE after a sync; its CRC right when the
 * program asked for it right after (and so a data field's after its
 * bytes); its data mark ($FB, $F8 deleted) after a sync within 43 bytes
 * of the ID's CRC, the datasheet's window
 */
typedef struct {
    uint8_t id[6];                      /* as on the disk */
    uint16_t bit;
    uint8_t flags;                      /* FLOPPY_ID_CRC, _NO_DATA, _DATA_CRC, _DELETED */
    stream_t data;                      /* at its data field's first byte */
} found_t;

static bool next_id(const uint8_t *raw, int len, stream_t *s, found_t *f)
{
    uint8_t b, at = s->at;
    while (next_byte(raw, len, s, &b)) {
        bool after_sync = at & AT_SYNC;
        at = s->at;
        if (!after_sync || b != 0xFE) {
            continue;
        }
        memset(f, 0, sizeof(*f));
        f->bit = (s->pos - 1) * 8;
        stream_t r = *s;
        uint8_t crc_at = 0;
        for (int k = 0; k < 6; k++) {
            if (!next_byte(raw, len, &r, &f->id[k])) {
                return false;           /* (cut off by the index) */
            }
            crc_at = k == 4 ? r.at : crc_at;
        }
        if (crc_at & AT_CRC) {
            make_id(f->id, f->id[0], f->id[1], f->id[2], f->id[3]);
        } else {
            f->flags |= FLOPPY_ID_CRC;
        }
        *s = r;                         /* (the next ID may lie anywhere after, a data field's bytes too) */
        f->flags |= FLOPPY_NO_DATA;
        uint8_t m = r.at;
        for (int k = 0; k < 43 && next_byte(raw, len, &r, &b); k++) {
            bool sync = m & AT_SYNC;
            m = r.at;
            if (sync && b == 0xFE) {
                break;                  /* (the next ID: this one has no data) */
            }
            if (sync && (b == 0xFB || b == 0xF8)) {
                f->flags &= ~FLOPPY_NO_DATA;
                f->flags |= b == 0xF8 ? FLOPPY_DELETED : 0;
                f->data = r;
                int size = 128 << (f->id[3] & 3), n = 0;
                while (n < size && next_byte(raw, len, &r, &b)) {
                    n++;
                }
                f->flags |= n == size && next_byte(raw, len, &r, &b) && (r.at & AT_CRC) ? 0 : FLOPPY_DATA_CRC;
                break;
            }
        }
        return true;
    }
    return false;
}

int floppy_format_track(int drive, int track, int side, const uint8_t *raw, int len)
{
    disk_t *d = &disks[drive];
    if (!floppy_present(drive) || d->stx == NULL) {
        return -1;
    }
    stx_t *x = d->stx;
    if (d->write_protected || track >= MAX_TRACKS || side > 1 || !open_side(x)) {
        return 0;
    }
    const stream_t from_index = { 0, 0, -1, 0xFFFF, 0 };
    stream_t s = from_index;
    found_t f;
    int count = 0;
    while (count < FLOPPY_MAX_SECTORS && next_id(raw, len, &s, &f)) {
        count++;
    }
    if (!written_room(x, count)) {
        ST_LOGW("%s: no room for a formatted track's sectors", x->side_path);
        return 0;
    }

    /* Its record at the side file's end: the header, the IDs, the data
     * fields (what counts from now on)
     */
    uint8_t h[WRITTEN_HEADER] = { track, side, count, 0, TRACK_BYTES & 0xFF, TRACK_BYTES >> 8, 0, KIND_TRACK };
    bool ok = fseek(x->side, 0, SEEK_END) == 0;
    uint32_t pos = ok ? (uint32_t)ftell(x->side) : 0;
    ok = ok && fwrite(h, 1, sizeof(h), x->side) == sizeof(h);
    s = from_index;
    for (int i = 0; ok && i < count && next_id(raw, len, &s, &f); i++) {
        uint8_t q[FORMAT_ID] = { 0 };
        memcpy(q, f.id, 6);
        q[6] = f.bit & 0xFF;
        q[7] = f.bit >> 8;
        q[8] = f.flags;
        ok = fwrite(q, 1, sizeof(q), x->side) == sizeof(q);
    }
    forget_track(x, track, side);
    x->formatted[track][side] = pos;
    uint32_t data = pos + WRITTEN_HEADER + count * FORMAT_ID;
    int sectors = 0;
    s = from_index;
    for (int i = 0; ok && i < count && next_id(raw, len, &s, &f); i++) {
        if (f.flags & FLOPPY_NO_DATA) {
            continue;
        }
        int size = 128 << (f.id[3] & 3);
        stream_t r = f.data;
        uint8_t b;
        for (int k = 0; ok && k < size; k++) {
            ok = fputc(next_byte(raw, len, &r, &b) ? b : 0x4E, x->side) != EOF;    /* (past the turn: gap) */
        }
        uint8_t flags = WRITTEN_IN_TRACK | ((f.flags & FLOPPY_DELETED) ? WRITTEN_DELETED : 0) |
                        ((f.flags & FLOPPY_DATA_CRC) ? WRITTEN_DATA_CRC : 0);
        add_written(x, (written_t){ track, side, f.id[2], f.id[3] & 3, f.bit, flags, data });
        data += size;
        sectors++;
    }
    fflush(x->side);
    fsync(fileno(x->side));
    if (!ok) {
        ST_LOGW("%s: can't write", x->side_path);
        return 0;
    }
    d->tracks = track + 1 > d->tracks ? track + 1 : d->tracks;
    d->sides = side + 1 > d->sides ? side + 1 : d->sides;
    d->cache->key = 0;
    return sectors;
}

/* ---- free space --------------------------------------------------------- */

static bool image_read(void *ctx, uint64_t offset, void *buf, uint32_t len)
{
    const disk_t *d = ctx;
    uint64_t size = (uint64_t)d->tracks * d->sides * d->spt * SECTOR;
    if (offset > size || len > size - offset) {
        return false;
    }
    if (d->data) {
        memcpy(buf, d->data + offset, len);
        return true;
    }
    return fseek(d->file, (long)offset, SEEK_SET) == 0 && fread(buf, 1, len, d->file) == len;
}

/* ---- .MSA written back ------------------------------------------------- */

#define MSA_WRITE_BUFFER    32768   /* (stdio's: the card written in pieces this big) */

/* Pack the MSA again: the tracks written since from its copy, the others'
 * bytes as the old MSA has them (reading the whole copy took the MaTouch
 * 0.86 s, the emulation stopped meanwhile); into a hidden ".<name>.new"
 * beside it, which then takes its place (the old one removed first:
 * FAT's rename doesn't replace a file). The copy touched after, so the
 * next insert takes it as up to date.
 */
bool st_floppy_flush(int drive)
{
    if (drive < 0 || drive > 1 || !disks[drive].msa_dirty) {
        return true;
    }
    disk_t *d = &disks[drive];
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    int track_bytes = d->spt * SECTOR;
    char tmp[sizeof(d->path) + 8];
    hidden_path(d->path, "new", tmp, sizeof(tmp));
    FILE *f = fopen(tmp, "wb");
    uint8_t *track = malloc(track_bytes), *packed = malloc(track_bytes);
    char *vbuf = ST_PSRAM_CALLOC(MSA_WRITE_BUFFER);
    bool ok = f != NULL && track != NULL && packed != NULL;
    if (ok && vbuf != NULL) {
        setvbuf(f, vbuf, _IOFBF, MSA_WRITE_BUFFER);
    }
    int last = d->tracks - 1;
    uint8_t hdr[10] = { 0x0E, 0x0F, d->spt >> 8, d->spt, 0, d->sides - 1, 0, 0, last >> 8, last };
    ok = ok && fwrite(hdr, 1, sizeof(hdr), f) == sizeof(hdr);

    /* the old MSA, if it's the one last seen and has this layout (all
     * tracks from 0); one whose track can't be read is left from there
     */
    struct stat ms;
    FILE *old = ok && stat(d->path, &ms) == 0 && ms.st_mtime == d->msa_time ? fopen(d->path, "rb") : NULL;
    uint8_t oh[10];
    bool use_old = old != NULL && fread(oh, 1, sizeof(oh), old) == sizeof(oh) &&
                   be16(oh) == 0x0E0F && be16(oh + 2) == d->spt && be16(oh + 4) == d->sides - 1 &&
                   be16(oh + 6) == 0 && be16(oh + 8) == last;
    long out = sizeof(hdr);
    int packed_again = 0;
    for (int t = 0; ok && t <= last; t++) {
        for (int s = 0; ok && s < d->sides; s++) {
            int k = t * 2 + s, n = 0;
            uint8_t len[2];
            if (use_old) {
                n = fread(len, 1, 2, old) == 2 ? be16(len) : 0;
                use_old = n > 0 && n <= track_bytes;
            }
            const uint8_t *src = packed;
            bool copied = use_old && !(d->msa_written[k >> 3] & (1 << (k & 7)));
            if (copied && fread(packed, 1, n, old) != (size_t)n) {
                copied = use_old = false;
            }
            if (!copied) {
                if (use_old) {
                    use_old = fseek(old, n, SEEK_CUR) == 0;
                }
                ok = image_read(d, ((uint64_t)t * d->sides + s) * track_bytes, track, track_bytes);
                n = ok ? msa_pack(track, track_bytes, packed) : 0;
                src = n > 0 ? packed : track;
                n = n > 0 ? n : track_bytes;
                packed_again++;
            }
            len[0] = n >> 8;
            len[1] = n;
            ok = ok && fwrite(len, 1, 2, f) == 2 && fwrite(src, 1, n, f) == (size_t)n;
            out += 2 + n;
        }
    }
    if (old != NULL) {
        fclose(old);
    }
    if (f != NULL) {
        ok = fclose(f) == 0 && ok;
    }
    free(vbuf);
    free(track);
    free(packed);
    if (!ok) {
        ST_LOGW("%s: can't write %s", d->path, tmp);
        remove(tmp);
        return false;
    }
    if ((remove(d->path) != 0 && errno != ENOENT) || rename(tmp, d->path) != 0) {
        ST_LOGW("%s: can't replace it with %s", d->path, tmp);
        return false;
    }
    char copy[sizeof(d->path) + 8];
    st_floppy_unpacked_path(d->path, copy, sizeof(copy));
#ifdef ST_P4OS
    /* (P4OS) no utime(): the copy made newer than the image by a byte
     * written back in place */
    {
        FILE *cf = fopen(copy, "r+b");
        if (cf != NULL) {
            uint8_t c;
            if (fread(&c, 1, 1, cf) == 1 && fseek(cf, 0, SEEK_SET) == 0) {
                fwrite(&c, 1, 1, cf);
            }
            fclose(cf);
        }
    }
#else
    utime(copy, NULL);
#endif
    d->msa_time = stat(d->path, &ms) == 0 ? ms.st_mtime : 0;
    d->msa_dirty = false;
    memset(d->msa_written, 0, sizeof(d->msa_written));
    clock_gettime(CLOCK_MONOTONIC, &t1);
    ST_LOGI("%s: written back (%ld bytes, %d tracks packed again, %ld ms)", d->path, out, packed_again,
            (long)((t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000));
    return true;
}

/* The disk's FAT counted now (the floppy code seeks before each sector) */
bool st_floppy_space(int drive, uint64_t *free_bytes, uint64_t *size)
{
    if (drive < 0 || drive > 1 || !floppy_present(drive)) {
        return false;
    }
    disk_t *d = &disks[drive];
    diskspace_disk_t disk = { image_read, d, (uint64_t)d->tracks * d->sides * d->spt * SECTOR };
    diskspace_t s;
    if (!diskspace_fat(&disk, 0, &s)) {
        return false;
    }
    *free_bytes = s.free;
    *size = s.size;
    return true;
}

/* ---- blank disks -------------------------------------------------------- */

/* 720 KB: 80 tracks, 2 sides, 9 sectors, as the TOS desktop formats it */
bool st_floppy_create(const char *path)
{
    FILE *f = fopen(path, "wb");
    if (f == NULL) {
        ST_LOGW("%s: can't create", path);
        return false;
    }
    static bool seeded;
    if (!seeded) {
        srand((unsigned)time(NULL) ^ (unsigned)clock());
        seeded = true;
    }

    uint8_t s[SECTOR];
    bool ok = true;
    for (int n = 0; n < 1440 && ok; n++) {
        memset(s, 0, sizeof(s));
        if (n == 0) {
            static const uint8_t bpb[] = {
                0x00, 0x02,     /* 0b bytes per sector */
                0x02,           /* 0d sectors per cluster */
                0x01, 0x00,     /* 0e reserved sectors */
                0x02,           /* 10 FATs */
                0x70, 0x00,     /* 11 root directory entries: 112 */
                0xA0, 0x05,     /* 13 sectors: 1440 */
                0xF9,           /* 15 media */
                0x05, 0x00,     /* 16 sectors per FAT */
                0x09, 0x00,     /* 18 sectors per track */
                0x02, 0x00,     /* 1a sides */
                0x00, 0x00,     /* 1c hidden sectors */
            };
            s[0] = 0xE9;        /* not a 68000 BRA: not executable */
            memcpy(s + 2, "ESP32 ", 6);
            int serial = rand();
            s[8] = serial;
            s[9] = serial >> 8;
            s[10] = serial >> 16;
            memcpy(s + 0x0B, bpb, sizeof(bpb));
            /* TOS runs a boot sector whose words sum to $1234: avoid that */
            uint16_t sum = 0;
            for (int i = 0; i < SECTOR; i += 2) {
                sum += be16(s + i);
            }
            if (sum == 0x1234) {
                s[0x1E] ^= 1;
            }
        } else if (n == 1 || n == 6) {
            s[0] = 0xF9;        /* FAT 1 and 2: media byte, cluster 1 reserved */
            s[1] = 0xFF;
            s[2] = 0xFF;
        }
        ok = fwrite(s, 1, SECTOR, f) == SECTOR;
    }
    ok = fclose(f) == 0 && ok;
    if (!ok) {
        ST_LOGW("%s: write failed", path);
        remove(path);
    }
    return ok;
}
