/*
 * P4OS - TI-99/4A: TI's disk controller card.
 *
 * The card in the Peripheral Expansion Box: its DSR ROM at >4000 (TI's,
 * which the user brings, bios/), its CRU bits at >1100 and a Western
 * Digital FD1771 at >5FF0->5FFF, with up to three single-density drives
 * (DSK1-DSK3). The CRU bits, written: 0 the ROM on, 1 the motor's
 * one-shot, 2 the wait states, 3 the head, 4-6 the drive, 7 the side;
 * read: 0 the head loaded, 1-3 the drive chosen, 4 the motor, 6 always
 * one, 7 the side.
 *
 * The FD1771: commands of type I (restore, seek, step: the head over a
 * track), II (read or write a sector), III (read an ID, read or write a
 * whole track: formatting) and IV (stop). Everything happens at once:
 * the data a command reads is there to take byte by byte as the DSR asks
 * for it, so the card's wait-state logic, which holds the CPU until the
 * controller has a byte, has nothing to wait for.
 *
 * The disks are V9T9 sector dumps (.dsk): 40 tracks of nine 256-byte
 * sectors a side, 90K single sided and 180K double. Sectors 0-359 are on
 * side 0, track 0 out; 360-719 on side 1, from track 39 back to 0, as TI's
 * DSR numbers them. Formatting (writing whole tracks) puts the sectors it
 * finds in the stream into the image.
 */
#include "ti_mach.h"

#include <stdlib.h>
#include <string.h>

#define SPT         9
#define SEC         256
#define FULL_LEN    (2 * 40 * SPT * SEC)        /* 184320: double sided */
#define TRACK_BYTES 3125                        /* a single-density track */

/* the status register's bits */
#define S_BUSY      0x01
#define S_DRQ       0x02                        /* type I: the index pulse */
#define S_INDEX     0x02
#define S_TRACK0    0x04
#define S_LOST      0x04
#define S_CRC       0x08
#define S_SEEK      0x10
#define S_RNF       0x10
#define S_HEAD      0x20
#define S_WP        0x40
#define S_NOTREADY  0x80

enum { M_IDLE, M_READ, M_WRITE, M_WTRACK };

typedef struct {
    uint8_t *img;
    size_t   len;
    int      sides, tracks;
    bool     dirty;
} drive_t;

/* what the state keeps: everything but the disks */
typedef struct {
    uint8_t status, track, sector, data, cmd;
    uint8_t cru;                                /* bits 1-7 as written     */
    uint8_t type1;                              /* the last command was of type I */
    uint8_t mode;
    int16_t head[3];
    int8_t  dir;
    uint16_t pos, len;
    uint16_t idx;
    uint8_t  rot;                               /* the sector under the head, for read address */
    int16_t  motor;                             /* frames the one-shot has left */
    /* writing a track */
    uint8_t  wt_state, wt_n;
    uint8_t  wt_id[4];
    bool     wt_have_id;
    uint16_t wt_count;
    uint8_t  buf[SEC + 8];
} regs_t;

struct ti_fdc {
    drive_t d[3];
    regs_t  r;
    int     light, light_frames;
};

/* ---------------------------------------------------------------------------
 * The images
 * ------------------------------------------------------------------------ */

static bool geometry(drive_t *d)
{
    d->sides = 0;
    if (d->len == 40 * SPT * SEC) d->sides = 1, d->tracks = 40;
    else if (d->len == FULL_LEN) d->sides = 2, d->tracks = 40;
    else if (d->len == 35 * SPT * SEC) d->sides = 1, d->tracks = 35;
    else if (d->len == 2 * 35 * SPT * SEC) d->sides = 2, d->tracks = 35;
    if (!d->sides) return false;
    /* the volume information block says how it was formatted */
    const uint8_t *v = d->img;
    if (!memcmp(v + 13, "DSK", 3) && v[12] && v[12] != SPT) return false;     /* double density */
    return true;
}

static long offset(const drive_t *d, int side, int track, int sec)
{
    if (!d->img || side >= d->sides || track < 0 || track >= d->tracks || sec < 0 || sec >= SPT) return -1;
    long lsn = side == 0 ? track * SPT + sec : d->tracks * SPT + (d->tracks - 1 - track) * SPT + sec;
    return lsn * SEC;
}

ti_fdc_t *ti_fdc_new(void)
{
    ti_fdc_t *f = calloc(1, sizeof *f);
    if (f) ti_fdc_reset(f);
    return f;
}

void ti_fdc_free(ti_fdc_t *f)
{
    if (!f) return;
    for (int i = 0; i < 3; i++) free(f->d[i].img);
    free(f);
}

void ti_fdc_reset(ti_fdc_t *f)
{
    memset(&f->r, 0, sizeof f->r);
    f->r.dir = 1;
    f->r.type1 = 1;
}

bool ti_fdc_insert(ti_fdc_t *f, int drive, uint8_t *img, size_t len)
{
    if (drive < 0 || drive > 2) {
        free(img);
        return false;
    }
    drive_t *d = &f->d[drive];
    free(d->img);
    memset(d, 0, sizeof *d);
    if (!img) return true;
    d->img = img;
    d->len = len;
    if (!geometry(d)) {
        free(d->img);
        memset(d, 0, sizeof *d);
        return false;
    }
    return true;
}

bool ti_fdc_has_disk(const ti_fdc_t *f, int drive)
{
    return f && drive >= 0 && drive < 3 && f->d[drive].img;
}

const uint8_t *ti_fdc_image(const ti_fdc_t *f, int drive, size_t *len)
{
    if (!ti_fdc_has_disk(f, drive)) return NULL;
    *len = f->d[drive].len;
    return f->d[drive].img;
}

bool ti_fdc_dirty(const ti_fdc_t *f, int drive)
{
    return ti_fdc_has_disk(f, drive) && f->d[drive].dirty;
}

void ti_fdc_clean(ti_fdc_t *f, int drive)
{
    if (ti_fdc_has_disk(f, drive)) f->d[drive].dirty = false;
}

uint8_t *ti_fdc_blank(const char *name, size_t *len, void *(*alloc)(size_t))
{
    uint8_t *p = alloc(FULL_LEN);
    if (!p) return NULL;
    memset(p, 0xE5, FULL_LEN);
    memset(p, 0, 2 * SEC);
    memset(p, ' ', 10);
    for (int i = 0; i < 10 && name && name[i]; i++) p[i] = (uint8_t)name[i];
    p[10] = (720 >> 8) & 0xFF;
    p[11] = 720 & 0xFF;
    p[12] = SPT;
    memcpy(p + 13, "DSK", 3);
    p[16] = ' ';
    p[17] = 40;
    p[18] = 2;
    p[19] = 1;
    /* the allocation bitmap: a bit a sector, sectors 0 and 1 taken, the
     * bits past the disk's 720 sectors set */
    p[56] = 0x03;
    memset(p + 56 + 720 / 8, 0xFF, SEC - 56 - 720 / 8);
    *len = FULL_LEN;
    return p;
}

/* ---------------------------------------------------------------------------
 * The controller
 * ------------------------------------------------------------------------ */

static int selected(const ti_fdc_t *f)
{
    if (f->r.cru & 0x10) return 0;
    if (f->r.cru & 0x20) return 1;
    if (f->r.cru & 0x40) return 2;
    return -1;
}

static int side(const ti_fdc_t *f)
{
    return (f->r.cru & 0x80) ? 1 : 0;
}

static drive_t *cur(ti_fdc_t *f)
{
    int s = selected(f);
    if (s < 0) return NULL;
    f->light = s;
    f->light_frames = 50;
    return f->d[s].img ? &f->d[s] : NULL;
}

static uint8_t status_type1(ti_fdc_t *f)
{
    regs_t *r = &f->r;
    int s = selected(f);
    drive_t *d = s >= 0 && f->d[s].img ? &f->d[s] : NULL;
    uint8_t st = r->status & (S_SEEK | S_CRC | S_HEAD | S_BUSY);
    if (!d) st |= S_NOTREADY;
    if (s >= 0 && r->head[s] == 0) st |= S_TRACK0;
    if (d && (++r->idx & 15) == 0) st |= S_INDEX;
    return st;
}

static void type1(ti_fdc_t *f, uint8_t c)
{
    regs_t *r = &f->r;
    int s = selected(f);
    drive_t *d = cur(f);
    int head = s >= 0 ? r->head[s] : 0;
    switch (c >> 5) {
    case 0:
        if (!(c & 0x10)) {                                  /* restore */
            head = 0;
            r->track = 0;
        } else {                                            /* seek */
            head += (int)r->data - (int)r->track;
            r->dir = r->data > r->track ? 1 : -1;
            r->track = r->data;
        }
        break;
    case 1:                                                 /* step */
        head += r->dir;
        if (c & 0x10) r->track = (uint8_t)(r->track + r->dir);
        break;
    case 2:                                                 /* step in */
        r->dir = 1;
        head++;
        if (c & 0x10) r->track++;
        break;
    default:                                                /* step out */
        r->dir = -1;
        head--;
        if (c & 0x10) r->track--;
        break;
    }
    if (head < 0) head = 0;
    if (head > 79) head = 79;
    if (s >= 0) r->head[s] = (int16_t)head;
    r->status = 0;
    if (c & 0x08) r->status |= S_HEAD;
    if ((c & 0x04) && (!d || head >= d->tracks || r->track != head)) r->status |= S_SEEK;
    r->type1 = 1;
    r->mode = M_IDLE;
}

static void type2(ti_fdc_t *f, uint8_t c)
{
    regs_t *r = &f->r;
    int s = selected(f);
    drive_t *d = cur(f);
    r->type1 = 0;
    r->mode = M_IDLE;
    if (!d) {
        r->status = S_NOTREADY;
        return;
    }
    int head = r->head[s];
    long o = r->track == head ? offset(d, side(f), head, r->sector) : -1;
    if (o < 0) {
        r->status = S_RNF;
        return;
    }
    if (c & 0x20) {                                         /* write sector */
        r->mode = M_WRITE;
        r->pos = 0;
        r->len = SEC;
        r->status = S_BUSY | S_DRQ;
        return;
    }
    memcpy(r->buf, d->img + o, SEC);
    r->mode = M_READ;
    r->pos = 0;
    r->len = SEC;
    r->status = S_BUSY | S_DRQ;
}

static void type3(ti_fdc_t *f, uint8_t c)
{
    regs_t *r = &f->r;
    int s = selected(f);
    drive_t *d = cur(f);
    r->type1 = 0;
    r->mode = M_IDLE;
    if (!d) {
        r->status = S_NOTREADY;
        return;
    }
    int head = r->head[s];
    switch (c & 0xF0) {
    case 0xC0:                                              /* read address */
        if (head >= d->tracks || side(f) >= d->sides) {
            r->status = S_RNF;
            return;
        }
        r->rot = (uint8_t)((r->rot + 1) % SPT);
        r->buf[0] = (uint8_t)head;
        r->buf[1] = (uint8_t)side(f);
        r->buf[2] = r->rot;
        r->buf[3] = 1;
        r->buf[4] = r->buf[5] = 0;
        r->sector = (uint8_t)head;                          /* the 1771 copies the track there */
        r->mode = M_READ;
        r->pos = 0;
        r->len = 6;
        r->status = S_BUSY | S_DRQ;
        return;
    case 0xF0:                                              /* write track */
        r->mode = M_WTRACK;
        r->wt_state = 0;
        r->wt_count = 0;
        r->wt_have_id = false;
        r->status = S_BUSY | S_DRQ;
        return;
    default:                                                /* read track: not kept */
        r->status = 0;
        return;
    }
}

uint8_t ti_fdc_read(ti_fdc_t *f, int reg)
{
    regs_t *r = &f->r;
    switch (reg) {
    case 0:
        if (r->type1 && !(r->status & S_BUSY)) return status_type1(f);
        return r->status;
    case 1: return r->track;
    case 2: return r->sector;
    default:
        if (r->mode == M_READ && r->pos < r->len) {
            r->data = r->buf[r->pos++];
            if (r->pos >= r->len) {
                r->mode = M_IDLE;
                r->status &= (uint8_t)~(S_BUSY | S_DRQ);
            }
        }
        return r->data;
    }
}

/* a byte of a track being written: the sectors in it go into the image */
static void wtrack_byte(ti_fdc_t *f, uint8_t v)
{
    regs_t *r = &f->r;
    int s = selected(f);
    drive_t *d = s >= 0 ? &f->d[s] : NULL;
    if (r->wt_state == 1) {                                 /* an ID's four bytes */
        r->wt_id[r->wt_n++] = v;
        if (r->wt_n == 4) {
            r->wt_state = 0;
            r->wt_have_id = true;
        }
    } else if (r->wt_state == 2) {                          /* a sector's data */
        r->buf[r->wt_n++] = v;
        if (r->wt_n == 0) {                                 /* 256 bytes: wrapped */
            r->wt_state = 0;
            r->wt_have_id = false;
            int sd = side(f), head = r->head[s];
            if (d && d->img && sd == 1 && d->sides == 1 && d->tracks == 40) {
                memset(d->img + d->len, 0xE5, FULL_LEN - d->len);  /* formatting the second side */
                d->len = FULL_LEN;
                d->sides = 2;
            }
            long o = d ? offset(d, sd, head, r->wt_id[2]) : -1;
            if (o >= 0) {
                memcpy(d->img + o, r->buf, SEC);
                d->dirty = true;
            }
        }
    } else if (v == 0xFE) {
        r->wt_state = 1;
        r->wt_n = 0;
    } else if (v >= 0xF8 && v <= 0xFB && r->wt_have_id) {
        r->wt_state = 2;
        r->wt_n = 0;
    }
    if (++r->wt_count >= TRACK_BYTES) {
        r->mode = M_IDLE;
        r->status &= (uint8_t)~(S_BUSY | S_DRQ);
    }
}

void ti_fdc_write(ti_fdc_t *f, int reg, uint8_t v)
{
    regs_t *r = &f->r;
    switch (reg) {
    case 0:
        if ((v & 0xF0) == 0xD0) {                           /* force interrupt */
            r->mode = M_IDLE;
            r->status &= (uint8_t)~(S_BUSY | S_DRQ);
            r->type1 = 1;
            return;
        }
        r->cmd = v;
        if (v < 0x80) type1(f, v);
        else if (v < 0xC0) type2(f, v);
        else type3(f, v);
        return;
    case 1: r->track = v; return;
    case 2: r->sector = v; return;
    default:
        r->data = v;
        if (r->mode == M_WRITE && r->pos < r->len) {
            r->buf[r->pos++] = v;
            if (r->pos >= r->len) {
                int s = selected(f);
                drive_t *d = cur(f);
                long o = d ? offset(d, side(f), r->head[s], r->sector) : -1;
                if (o >= 0) {
                    memcpy(d->img + o, r->buf, SEC);
                    d->dirty = true;
                }
                r->mode = M_IDLE;
                r->status &= (uint8_t)~(S_BUSY | S_DRQ);
                if (o < 0) r->status |= S_RNF;
            }
        } else if (r->mode == M_WTRACK) {
            wtrack_byte(f, v);
        }
        return;
    }
}

int ti_fdc_cru_read(ti_fdc_t *f, int bit)
{
    regs_t *r = &f->r;
    switch (bit) {
    case 0: return (r->cru & 0x08) != 0;                    /* the head */
    case 1: return (r->cru & 0x10) != 0;
    case 2: return (r->cru & 0x20) != 0;
    case 3: return (r->cru & 0x40) != 0;
    case 4: return r->motor > 0;
    case 5: return 0;
    case 6: return 1;
    default: return (r->cru & 0x80) != 0;
    }
}

void ti_fdc_cru_write(ti_fdc_t *f, int bit, int v)
{
    regs_t *r = &f->r;
    uint8_t b = (uint8_t)(1u << bit);
    if (bit == 1 && v && !(r->cru & b)) r->motor = 254;    /* the one-shot: four seconds or so */
    r->cru = v ? (uint8_t)(r->cru | b) : (uint8_t)(r->cru & ~b);
}

void ti_fdc_frame(ti_fdc_t *f)
{
    if (f->r.motor > 0) f->r.motor--;
    if (f->light_frames > 0) f->light_frames--;
}

int ti_fdc_busy_drive(const ti_fdc_t *f)
{
    return f && f->light_frames > 0 ? f->light : -1;
}

size_t ti_fdc_state_size(void)
{
    return sizeof(regs_t);
}

void ti_fdc_state_save(const ti_fdc_t *f, uint8_t *out)
{
    memcpy(out, &f->r, sizeof f->r);
}

void ti_fdc_state_load(ti_fdc_t *f, const uint8_t *in)
{
    memcpy(&f->r, in, sizeof f->r);
}
