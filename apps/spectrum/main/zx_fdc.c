/*
 * P4OS - ZX Spectrum: the +3's disk drive.
 *
 * The +3 talks to a uPD765 floppy controller through two ports: its main
 * status register (0x2FFD) and its data register (0x3FFD), byte by byte
 * and without DMA: a command's bytes go in, the sector's bytes come out
 * (or go in) one at a time, and the result's bytes come out. This is
 * that controller, enough of it for +3DOS and the games that load
 * through it: SPECIFY, SENSE DRIVE STATUS, RECALIBRATE, SEEK, SENSE
 * INTERRUPT STATUS, READ ID, READ DATA (and deleted), WRITE DATA, FORMAT
 * TRACK and READ TRACK. One drive (A:); B: answers that it is not there.
 *
 * The +3 does not wire the controller's terminal count, so a read always
 * runs to the end of the cylinder and ends "abnormally" (ST0 0x40, ST1
 * 0x80): +3DOS expects exactly that, and so does this.
 *
 * Disks are .dsk images (the CPC's format, which the +3 shares), plain or
 * extended. They are read in place; what the Spectrum writes goes into
 * the image in memory, and the app keeps it in its saves (zx_run.c).
 * Copy-protection tricks (weak sectors, sectors bigger than their room)
 * are not emulated.
 */
#include "zx_fdc.h"

#include <stdlib.h>
#include <string.h>

#define TRACKS_MAX 84
#define SECS_MAX   29

enum { PH_CMD = 0, PH_READ, PH_WRITE, PH_FORMAT, PH_RESULT };

typedef struct {
    uint8_t  *hdr;                      /* "Track-Info", NULL: no track     */
    int       nsec;
    uint8_t  *sec[SECS_MAX];            /* each sector's data                */
    uint16_t  len[SECS_MAX];
} trk_t;

struct zx_fdc {
    uint8_t  *img;
    size_t    len;
    int       tracks, sides;
    trk_t     trk[TRACKS_MAX][2];
    bool      dirty;

    int       phase;
    uint8_t   cmd[9];
    int       cmd_n, cmd_len;
    uint8_t   res[7];
    int       res_n, res_i;
    uint8_t   pcn;
    bool      int_pending;
    uint8_t   int_st0;
    bool      motor;
    uint8_t  *buf;
    int       buf_i, buf_n;
    uint8_t   C, H, R, N, EOT, head, us;
    int       fmt_left, fmt_i;
    uint8_t   st1, st2;
    int       rid;
};

zx_fdc_t *zx_fdc_new(void)
{
    return calloc(1, sizeof(zx_fdc_t));
}

void zx_fdc_free(zx_fdc_t *f)
{
    if (!f) return;
    free(f->img);
    free(f);
}

static inline uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

bool zx_fdc_insert(zx_fdc_t *f, uint8_t *img, size_t len)
{
    free(f->img);
    f->img = NULL;
    f->len = 0;
    memset(f->trk, 0, sizeof f->trk);
    f->dirty = false;
    if (!img) return true;
    bool ext;
    if (len >= 256 && !memcmp(img, "MV - CPC", 8)) ext = false;
    else if (len >= 256 && !memcmp(img, "EXTENDED", 8)) ext = true;
    else {
        free(img);
        return false;
    }
    int tracks = img[0x30], sides = img[0x31];
    if (tracks > TRACKS_MAX) tracks = TRACKS_MAX;
    if (sides < 1) sides = 1;
    if (sides > 2) sides = 2;
    size_t off = 256;
    uint32_t tsize = le16(img + 0x32);
    for (int t = 0; t < tracks; t++) {
        for (int s = 0; s < sides; s++) {
            uint32_t size = ext ? (uint32_t)img[0x34 + t * sides + s] * 256 : tsize;
            if (!size) continue;
            if (off + 256 > len) goto done;
            uint8_t *h = img + off;
            if (memcmp(h, "Track-Info", 10) != 0) goto done;
            trk_t *tr = &f->trk[t][s];
            tr->hdr = h;
            int n = h[0x15];
            if (n > SECS_MAX) n = SECS_MAX;
            size_t d = off + 256;
            for (int i = 0; i < n; i++) {
                const uint8_t *si = h + 0x18 + i * 8;
                uint32_t l = ext ? le16(si + 6) : (128u << (h[0x14] & 7));
                if (d + l > len) l = d < len ? (uint32_t)(len - d) : 0;
                tr->sec[i] = img + d;
                tr->len[i] = (uint16_t)l;
                d += l;
            }
            tr->nsec = n;
            off += size;
        }
    }
done:
    f->img = img;
    f->len = len;
    f->tracks = tracks;
    f->sides = sides;
    return true;
}

bool zx_fdc_has_disk(const zx_fdc_t *f) { return f && f->img; }
bool zx_fdc_dirty(const zx_fdc_t *f) { return f && f->dirty; }
const uint8_t *zx_fdc_image(const zx_fdc_t *f, size_t *len)
{
    if (len) *len = f ? f->len : 0;
    return f ? f->img : NULL;
}
void zx_fdc_clean(zx_fdc_t *f) { if (f) f->dirty = false; }

void zx_fdc_motor(zx_fdc_t *f, bool on) { f->motor = on; }

void zx_fdc_reset(zx_fdc_t *f)
{
    f->phase = PH_CMD;
    f->cmd_n = 0;
    f->int_pending = false;
    f->pcn = 0;
}

/* ---------------------------------------------------------------------------
 * The controller
 * ------------------------------------------------------------------------ */

static bool ready(const zx_fdc_t *f)
{
    return f->us == 0 && f->img;
}

static trk_t *track(zx_fdc_t *f)
{
    if (!ready(f) || f->pcn >= TRACKS_MAX || f->head >= 2) return NULL;
    trk_t *t = &f->trk[f->pcn][f->head];
    return t->hdr ? t : NULL;
}

static void result7(zx_fdc_t *f, uint8_t st0)
{
    f->res[0] = (uint8_t)(st0 | f->us | (f->head << 2));
    f->res[1] = f->st1;
    f->res[2] = f->st2;
    f->res[3] = f->C;
    f->res[4] = f->H;
    f->res[5] = f->R;
    f->res[6] = f->N;
    f->res_n = 7;
    f->res_i = 0;
    f->phase = PH_RESULT;
}

/* the sector with ID R on the track under the head; false: none */
static bool find_sector(zx_fdc_t *f)
{
    trk_t *t = track(f);
    if (!t) return false;
    for (int i = 0; i < t->nsec; i++) {
        const uint8_t *si = t->hdr + 0x18 + i * 8;
        if (si[2] == f->R && si[0] == f->C) {
            f->buf = t->sec[i];
            f->buf_n = t->len[i];
            f->buf_i = 0;
            f->st1 = si[4] & 0x25;          /* the image's errors on it (CRC, missing mark) */
            f->st2 = si[5] & 0x61;
            if (!f->buf_n) return false;
            return true;
        }
    }
    return false;
}

static void rw_start(zx_fdc_t *f, bool write)
{
    f->st1 = f->st2 = 0;
    if (!ready(f)) {
        result7(f, 0x48);                   /* abnormal, not ready */
        return;
    }
    if (!find_sector(f)) {
        f->st1 = 0x04;                      /* no data */
        result7(f, 0x40);
        return;
    }
    f->phase = write ? PH_WRITE : PH_READ;
}

/* a sector done: the next, or the end of the cylinder (no TC on the +3) */
static void rw_next(zx_fdc_t *f, bool write)
{
    if (f->st1 & 0x20) {                    /* a data CRC error: stop there */
        result7(f, 0x40);
        return;
    }
    if (f->R == f->EOT) {
        f->st1 |= 0x80;                     /* end of cylinder */
        result7(f, 0x40);
        return;
    }
    f->R++;
    rw_start(f, write);
}

static void command(zx_fdc_t *f)
{
    uint8_t op = f->cmd[0] & 0x1F;
    f->us = f->cmd[1] & 3;
    f->head = (f->cmd[1] >> 2) & 1;
    switch (op) {
    case 0x03:                              /* SPECIFY */
        f->phase = PH_CMD;
        break;
    case 0x04: {                            /* SENSE DRIVE STATUS */
        uint8_t st3 = (uint8_t)(f->us | (f->head << 2));
        if (ready(f)) st3 |= 0x20 | (f->pcn == 0 ? 0x10 : 0) | (f->sides > 1 ? 0x08 : 0);
        f->res[0] = st3;
        f->res_n = 1;
        f->res_i = 0;
        f->phase = PH_RESULT;
        break;
    }
    case 0x07:                              /* RECALIBRATE */
    case 0x0F:                              /* SEEK */
        if (ready(f)) f->pcn = op == 0x07 ? 0 : f->cmd[2];
        f->int_pending = true;
        f->int_st0 = (uint8_t)(0x20 | f->us | (ready(f) ? 0 : 0x48));
        f->phase = PH_CMD;
        break;
    case 0x08:                              /* SENSE INTERRUPT STATUS */
        if (f->int_pending) {
            f->res[0] = f->int_st0;
            f->res[1] = f->pcn;
            f->res_n = 2;
            f->int_pending = false;
        } else {
            f->res[0] = 0x80;
            f->res_n = 1;
        }
        f->res_i = 0;
        f->phase = PH_RESULT;
        break;
    case 0x0A: {                            /* READ ID */
        f->st1 = f->st2 = 0;
        trk_t *t = track(f);
        if (!t || !t->nsec) {
            f->st1 = 0x01;                  /* missing address mark */
            result7(f, ready(f) ? 0x40 : 0x48);
            break;
        }
        const uint8_t *si = t->hdr + 0x18 + (f->rid++ % t->nsec) * 8;
        f->C = si[0];
        f->H = si[1];
        f->R = si[2];
        f->N = si[3];
        result7(f, 0x00);
        break;
    }
    case 0x06: case 0x0C:                   /* READ DATA, READ DELETED DATA */
    case 0x05: case 0x09:                   /* WRITE DATA, WRITE DELETED DATA */
        f->C = f->cmd[2];
        f->H = f->cmd[3];
        f->R = f->cmd[4];
        f->N = f->cmd[5];
        f->EOT = f->cmd[6];
        rw_start(f, op == 0x05 || op == 0x09);
        break;
    case 0x02: {                            /* READ TRACK: from the first sector */
        trk_t *t = track(f);
        f->C = f->cmd[2];
        f->H = f->cmd[3];
        f->N = f->cmd[5];
        f->EOT = f->cmd[6];
        f->st1 = f->st2 = 0;
        if (!t || !t->nsec) {
            f->st1 = 0x01;
            result7(f, ready(f) ? 0x40 : 0x48);
            break;
        }
        f->R = t->hdr[0x18 + 2];
        rw_start(f, false);
        break;
    }
    case 0x0D:                              /* FORMAT TRACK: the IDs go in, the layout stays */
        f->N = f->cmd[2];
        f->fmt_left = f->cmd[3] * 4;
        f->fmt_i = 0;
        f->st1 = f->st2 = 0;
        if (!ready(f)) {
            result7(f, 0x48);
            break;
        }
        f->phase = f->fmt_left ? PH_FORMAT : PH_CMD;
        if (!f->fmt_left) result7(f, 0);
        break;
    default:                                /* invalid */
        f->res[0] = 0x80;
        f->res_n = 1;
        f->res_i = 0;
        f->phase = PH_RESULT;
        break;
    }
}

static int cmd_length(uint8_t b)
{
    switch (b & 0x1F) {
    case 0x03: return 3;
    case 0x04: case 0x07: case 0x0A: return 2;
    case 0x08: return 1;
    case 0x0F: return 3;
    case 0x0D: return 6;
    case 0x02: case 0x05: case 0x06: case 0x09: case 0x0C: case 0x11: case 0x19: case 0x1D: return 9;
    default: return 1;
    }
}

uint8_t zx_fdc_status(zx_fdc_t *f)
{
    uint8_t busy = f->int_pending ? 0 : 0;
    switch (f->phase) {
    case PH_READ: return 0xF0 | busy;
    case PH_WRITE: case PH_FORMAT: return 0xB0 | busy;
    case PH_RESULT: return 0xD0 | busy;
    default: return (uint8_t)(f->cmd_n ? 0x90 : 0x80);
    }
}

uint8_t zx_fdc_read(zx_fdc_t *f)
{
    if (f->phase == PH_READ) {
        uint8_t v = f->buf[f->buf_i++];
        if (f->buf_i >= f->buf_n) rw_next(f, false);
        return v;
    }
    if (f->phase == PH_RESULT) {
        uint8_t v = f->res[f->res_i++];
        if (f->res_i >= f->res_n) {
            f->phase = PH_CMD;
            f->cmd_n = 0;
        }
        return v;
    }
    return 0xFF;
}

void zx_fdc_write(zx_fdc_t *f, uint8_t v)
{
    switch (f->phase) {
    case PH_CMD:
        if (f->cmd_n == 0) f->cmd_len = cmd_length(v);
        f->cmd[f->cmd_n++] = v;
        if (f->cmd_n >= f->cmd_len) {
            f->cmd_n = 0;
            command(f);
        }
        break;
    case PH_WRITE:
        if (f->buf[f->buf_i] != v) f->dirty = true;
        f->buf[f->buf_i++] = v;
        if (f->buf_i >= f->buf_n) rw_next(f, true);
        break;
    case PH_FORMAT:
        if (++f->fmt_i >= f->fmt_left) {
            /* the sectors are filled with the filler byte the command gave */
            trk_t *t = track(f);
            if (t) {
                for (int i = 0; i < t->nsec; i++) memset(t->sec[i], f->cmd[5], t->len[i]);
                f->dirty = true;
            }
            result7(f, 0);
        }
        break;
    default:
        break;
    }
}
