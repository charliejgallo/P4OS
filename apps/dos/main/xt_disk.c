/*
 * P4OS - DOS: the disks.
 *
 *   floppies     .img/.ima of 160 KB to 2.88 MB, whole in memory, written
 *                back to the card when they change (on a pause, on eject,
 *                at the end)
 *   hard disks   .img/.hdd/.vhd, read and written on the card a sector at
 *                a time; one without a partition table (a FAT volume
 *                alone) gets one made up in front of it, so DOS finds it
 *   a folder     xt_vfat.c
 */
#include "xt.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SYNC_PAUSE_MS 1500

static const struct { uint32_t kb, cyl, heads, spt; uint8_t type; } FLOPPY[] = {
    { 160, 40, 1, 8, 1 },   { 180, 40, 1, 9, 1 },   { 320, 40, 2, 8, 1 },   { 360, 40, 2, 9, 1 },
    { 720, 80, 2, 9, 3 },   { 1200, 80, 2, 15, 2 }, { 1440, 80, 2, 18, 4 }, { 1680, 80, 2, 21, 4 },
    { 1722, 82, 2, 21, 4 }, { 2880, 80, 2, 36, 6 },
};

static bool bpb_ok(const uint8_t *b, uint32_t *heads, uint32_t *spt)
{
    if (b[0] != 0xEB && b[0] != 0xE9) return false;
    if ((b[11] | b[12] << 8) != 512) return false;
    uint32_t h = (uint32_t)(b[26] | b[27] << 8), s = (uint32_t)(b[24] | b[25] << 8);
    if (!h || h > 255 || !s || s > 63) return false;
    *heads = h;
    *spt = s;
    return true;
}

xt_disk_t *xt_disk_open(const char *path, bool floppy)
{
    FILE *fp = fopen(path, floppy ? "rb" : "r+b");
    bool ro = false;
    if (!fp && !floppy) {
        fp = fopen(path, "rb");
        ro = true;
    }
    if (!fp) return NULL;
    fseek(fp, 0, SEEK_END);
    long len = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (len < 512 * 8) {
        fclose(fp);
        return NULL;
    }
    xt_disk_t *d = xt_alloc(sizeof *d);
    if (!d) {
        fclose(fp);
        return NULL;
    }
    memset(d, 0, sizeof *d);
    snprintf(d->path, sizeof d->path, "%s", path);
    d->ro = ro;
    uint8_t s0[512];
    if (fread(s0, 1, 512, fp) != 512) memset(s0, 0, 512);

    if (floppy) {
        d->kind = XT_DISK_FLOPPY;
        d->img_len = (size_t)len;
        d->img = xt_alloc(d->img_len);
        if (!d->img) {
            fclose(fp);
            free(d);
            return NULL;
        }
        fseek(fp, 0, SEEK_SET);
        if (fread(d->img, 1, d->img_len, fp) != d->img_len) {
            fclose(fp);
            free(d->img);
            free(d);
            return NULL;
        }
        fclose(fp);
        uint32_t kb = (uint32_t)(len / 1024);
        d->cyl = 80;
        d->heads = 2;
        d->spt = 18;
        d->ftype = 4;
        bool found = false;
        for (unsigned i = 0; i < sizeof FLOPPY / sizeof FLOPPY[0]; i++) {
            if (FLOPPY[i].kb == kb) {
                d->cyl = FLOPPY[i].cyl;
                d->heads = FLOPPY[i].heads;
                d->spt = FLOPPY[i].spt;
                d->ftype = FLOPPY[i].type;
                found = true;
                break;
            }
        }
        uint32_t h, s;
        if (!found && bpb_ok(s0, &h, &s)) {
            d->heads = h;
            d->spt = s;
            d->cyl = (uint32_t)(len / 512) / (h * s);
        }
        d->total = d->cyl * d->heads * d->spt;
        if (d->total > (uint32_t)(len / 512)) d->total = (uint32_t)(len / 512);
        return d;
    }

    d->kind = XT_DISK_HD;
    d->file = fp;
    uint32_t secs = (uint32_t)(len / 512);
    /* a fixed VHD carries a 512-byte footer */
    if (secs > 1) {
        uint8_t foot[8];
        fseek(fp, (long)(secs - 1) * 512, SEEK_SET);
        if (fread(foot, 1, 8, fp) == 8 && !memcmp(foot, "conectix", 8)) secs--;
    }
    d->heads = 16;
    d->spt = 63;
    uint32_t h, s;
    bool mbr = s0[510] == 0x55 && s0[511] == 0xAA && !bpb_ok(s0, &h, &s);
    if (mbr) {
        /* the first partition's boot sector says the geometry its DOS used */
        uint32_t start = (uint32_t)(s0[0x1C6] | s0[0x1C7] << 8 | s0[0x1C8] << 16 | (uint32_t)s0[0x1C9] << 24);
        uint8_t vbr[512];
        if (start && start < secs && !fseek(fp, (long)start * 512, SEEK_SET) && fread(vbr, 1, 512, fp) == 512 &&
            bpb_ok(vbr, &h, &s)) {
            d->heads = h;
            d->spt = s;
        }
    } else if (bpb_ok(s0, &h, &s)) {
        d->heads = h;
        d->spt = s;
        d->lba_mbr = true;
        d->lba_off = s;                         /* a track in front: the partition starts at a track */
    }
    d->total = secs + d->lba_off;
    d->cyl = d->total / (d->heads * d->spt);
    if (!d->cyl) d->cyl = 1;
    return d;
}

xt_disk_t *xt_disk_folder(const char *dir, uint32_t mb)
{
    struct xt_vfat *f = xt_vfat_open(dir, mb);
    if (!f) return NULL;
    xt_disk_t *d = xt_alloc(sizeof *d);
    if (!d) {
        xt_vfat_close(f);
        return NULL;
    }
    memset(d, 0, sizeof *d);
    snprintf(d->path, sizeof d->path, "%s", dir);
    d->kind = XT_DISK_HD;
    d->vfat = f;
    d->heads = 64;
    d->spt = 32;
    d->total = xt_vfat_sectors(f);
    d->cyl = d->total / (64 * 32);
    return d;
}

bool xt_disk_flush(xt_disk_t *d)
{
    if (!d) return true;
    if (d->vfat) {
        xt_vfat_sync(d->vfat);
        return true;
    }
    if (d->kind == XT_DISK_FLOPPY && d->dirty && !d->ro) {
        FILE *fp = fopen(d->path, "r+b");
        if (!fp) return false;
        bool ok = fwrite(d->img, 1, d->img_len, fp) == d->img_len;
        fclose(fp);
        if (ok) d->dirty = false;
        return ok;
    }
    if (d->file) fflush((FILE *)d->file);
    return true;
}

void xt_disk_close(xt_disk_t *d)
{
    if (!d) return;
    xt_disk_flush(d);
    if (d->vfat) xt_vfat_close(d->vfat);
    if (d->file) fclose((FILE *)d->file);
    free(d->rc);
    free(d->img);
    free(d);
}

/* A hard disk's file, a sector at offset off: from the 32 KB read ahead
 * (one read of the card for 64 sectors, not one each) */
#define RC_BYTES (32 * 1024)

static bool hd_read(xt_disk_t *d, uint32_t off, uint8_t *buf)
{
    FILE *fp = d->file;
    if (!d->rc) d->rc = xt_alloc(RC_BYTES);
    if (!d->rc) return !fseek(fp, (long)off, SEEK_SET) && fread(buf, 1, 512, fp) == 512;
    if (off < d->rc_off || off + 512 > d->rc_off + d->rc_len) {
        d->rc_off = off & ~(uint32_t)(RC_BYTES - 1);
        d->rc_len = 0;
        if (fseek(fp, (long)d->rc_off, SEEK_SET)) return false;
        d->rc_len = (uint32_t)fread(d->rc, 1, RC_BYTES, fp);
        if (off + 512 > d->rc_off + d->rc_len) return false;
    }
    memcpy(buf, d->rc + (off - d->rc_off), 512);
    return true;
}

static void synth_mbr(const xt_disk_t *d, uint8_t *b)
{
    memset(b, 0, 512);
    uint8_t *p = b + 0x1BE;
    uint32_t start = d->lba_off, n = d->total - d->lba_off;
    uint32_t end = d->total - 1;
    uint32_t ec = end / (d->heads * d->spt), eh = (end / d->spt) % d->heads, es = end % d->spt + 1;
    if (ec > 1023) ec = 1023;
    p[0] = 0x80;
    p[1] = 1; p[2] = 1; p[3] = 0;
    p[4] = n < 32680 ? 0x01 : n < 65536 ? 0x04 : 0x06;
    p[5] = (uint8_t)eh;
    p[6] = (uint8_t)(es | ((ec >> 2) & 0xC0));
    p[7] = (uint8_t)ec;
    for (int i = 0; i < 4; i++) {
        p[8 + i] = (uint8_t)(start >> (8 * i));
        p[12 + i] = (uint8_t)(n >> (8 * i));
    }
    b[510] = 0x55;
    b[511] = 0xAA;
}

bool xt_disk_read(xt_disk_t *d, uint32_t lba, uint8_t *buf, int n)
{
    for (int i = 0; i < n; i++, lba++, buf += 512) {
        if (lba >= d->total) return false;
        if (d->vfat) {
            if (!xt_vfat_read(d->vfat, lba, buf)) return false;
            continue;
        }
        if (d->kind == XT_DISK_FLOPPY) {
            if ((size_t)(lba + 1) * 512 > d->img_len) return false;
            memcpy(buf, d->img + (size_t)lba * 512, 512);
            continue;
        }
        if (lba < d->lba_off) {
            if (lba == 0) synth_mbr(d, buf);
            else memset(buf, 0, 512);
            continue;
        }
        if (!hd_read(d, (lba - d->lba_off) * 512, buf)) return false;
        if (lba == d->lba_off && d->lba_mbr) {
            /* the volume's boot sector, told where it now starts */
            buf[28] = (uint8_t)d->lba_off;
            buf[29] = (uint8_t)(d->lba_off >> 8);
            buf[30] = buf[31] = 0;
        }
    }
    return true;
}

bool xt_disk_write(xt_disk_t *d, uint32_t lba, const uint8_t *buf, int n)
{
    if (d->ro) return false;
    for (int i = 0; i < n; i++, lba++, buf += 512) {
        if (lba >= d->total) return false;
        if (d->vfat) {
            if (!xt_vfat_write(d->vfat, lba, buf)) return false;
            continue;
        }
        if (d->kind == XT_DISK_FLOPPY) {
            if ((size_t)(lba + 1) * 512 > d->img_len) return false;
            memcpy(d->img + (size_t)lba * 512, buf, 512);
            d->dirty = true;
            continue;
        }
        if (lba < d->lba_off) continue;
        FILE *fp = d->file;
        uint32_t off = (lba - d->lba_off) * 512;
        if (fseek(fp, (long)off, SEEK_SET) || fwrite(buf, 1, 512, fp) != 512) return false;
        if (d->rc && off >= d->rc_off && off + 512 <= d->rc_off + d->rc_len)
            memcpy(d->rc + (off - d->rc_off), buf, 512);      /* the read ahead kept true */
        d->dirty = true;
    }
    return true;
}

void xt_disk_sync(xt_disk_t *d)
{
    xt_disk_flush(d);
}

bool xt_disk_busy(const xt_disk_t *d)
{
    if (!d) return false;
    if (d->vfat) return xt_vfat_pending(d->vfat);
    return d->dirty;
}

/* after a pause in the writing, to the card */
void xt_disk_idle(xt_disk_t *d, uint32_t now_ms)
{
    if (!d || !xt_disk_busy(d)) return;
    static struct { const xt_disk_t *d; uint32_t seq, at; } W[XT_DRIVES];
    int k = -1;
    for (int i = 0; i < XT_DRIVES; i++)
        if (W[i].d == d) k = i;
    if (k < 0) {
        for (int i = 0; i < XT_DRIVES; i++)
            if (!W[i].d) {
                k = i;
                break;
            }
        if (k < 0) k = 0;
        W[k].d = d;
        W[k].seq = UINT32_MAX;
    }
    uint32_t seq = d->vfat ? xt_vfat_last_write(d->vfat) : (uint32_t)d->dirty;
    if (seq != W[k].seq) {
        W[k].seq = seq;
        W[k].at = now_ms;
        return;
    }
    if (now_ms - W[k].at < SYNC_PAUSE_MS) return;
    xt_disk_flush(d);
    if (d->file) d->dirty = false;
    W[k].d = NULL;
}
