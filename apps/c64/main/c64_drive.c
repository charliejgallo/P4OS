/*
 * P4OS - Commodore 64: the 1541 disk drive, two ways.
 *
 * The exact one: the drive's own 6502 runs its own ROM (c64_cpu.h again),
 * with its two VIAs: VIA1 on the serial bus, VIA2 on the head, the motor,
 * the stepper and the byte-ready line that sets the CPU's V flag. The disk
 * is turned into GCR once, track by track, as the real disk has it (syncs,
 * headers, gaps, data blocks), and turns under the head at the speed of
 * its density zone, a byte at a time; writes go back into the GCR and are
 * decoded into the .d64 when it is saved. The drive runs behind the C64:
 * up to the C64's clock at every raster line and whenever the C64 touches
 * the bus (CIA2), which is close enough for the fast loaders. With nothing
 * to do (motor off, the bus quiet for two seconds) it sleeps until the C64
 * moves a line.
 *
 * The fast one: no drive at all. The KERNAL's serial routines (TALK,
 * LISTEN, SECOND, TKSA, CIOUT, ACPTR, UNTLK, UNLSN) are replaced by traps
 * (a KIL opcode the CPU hands to c64_trap) that talk to a little DOS here,
 * which reads and writes the .d64 itself: files, the directory as BASIC
 * shows it, the command channel, the "#" buffers with U1, U2 and B-P (the
 * C128 reads its boot sector that way). LOAD from the drive skips even
 * that and puts the whole file in memory at once. Programs that bring
 * their own loader need the exact drive.
 *
 * On a C128 the fast drive is a 1571: the same traps in the C128's KERNAL
 * (found through its jump table), its power-on message, and .d71 disks,
 * both sides (tracks 36-70, their BAM in 18/0 at $DD and in 53/0). Its
 * burst mode is not there: the traps are faster than it, and nothing of
 * the drive runs. The exact drive is always a 1541, as on a C64: with a
 * .d71 it reads the first side, as a 1541 does.
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2", "jump-tables", "tree-switch-conversion")
#endif

#include "c64.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------------------
 * The .d64 layout
 * ------------------------------------------------------------------------ */

static int sectors_of(int t)
{
    return t <= 17 ? 21 : t <= 24 ? 19 : t <= 30 ? 18 : 17;
}

static int track_bytes(int t)
{
    return t <= 17 ? 7692 : t <= 24 ? 7142 : t <= 30 ? 6666 : 6250;
}

static bool is_d71(uint32_t len) { return len >= C64_D71_LEN; }

static int d64_tracks(uint32_t len)
{
    return is_d71(len) ? 70 : len >= 196608 ? 40 : 35;
}

/* The tracks the exact 1541 sees: a .d71's first side. */
static int gcr_tracks(uint32_t len)
{
    return is_d71(len) ? 35 : d64_tracks(len);
}

/* Sectors in a track of the image: a .d71's second side repeats the first. */
static int spt(uint32_t len, int t)
{
    return (t > 35 && is_d71(len)) ? sectors_of(t - 35) : sectors_of(t);
}

static int32_t ts_offset(uint32_t len, int t, int s)
{
    if (t < 1 || t > d64_tracks(len) || s < 0 || s >= spt(len, t)) return -1;
    int32_t off = 0;
    for (int i = 1; i < t; i++) off += spt(len, i);
    off = (off + s) * 256;
    return (uint32_t)off + 256 <= len ? off : -1;
}

static const uint8_t *sector(const uint8_t *d, uint32_t len, int t, int s)
{
    int32_t o = ts_offset(len, t, s);
    return o < 0 ? NULL : d + o;
}

static void petscii_name(const uint8_t *src, char *out, int n)
{
    int i;
    for (i = 0; i < n && src[i] != 0xA0; i++) {
        uint8_t c = src[i];
        if (c >= 0xC1 && c <= 0xDA) c = (uint8_t)(c - 0x80);
        out[i] = (c >= 0x20 && c < 0x7F) ? (char)c : '?';
    }
    out[i] = 0;
}

int c64_d64_dir(const uint8_t *d, uint32_t len, char names[][17], int max)
{
    int n = 0, t = 18, s = 1, guard = 0;
    while (t && n < max && guard++ < 40) {
        const uint8_t *b = sector(d, len, t, s);
        if (!b) break;
        for (int e = 0; e < 8 && n < max; e++) {
            const uint8_t *de = b + e * 32;
            if ((de[2] & 7) == 0 || !(de[2] & 0x80)) continue;
            petscii_name(de + 5, names[n], 16);
            n++;
        }
        t = b[0];
        s = b[1];
    }
    return n;
}

bool c64_d64_bootable(const uint8_t *d, uint32_t len)
{
    const uint8_t *b = sector(d, len, 1, 0);
    return b && b[0] == 'C' && b[1] == 'B' && b[2] == 'M';
}

/* Does a name match a pattern with * and ? (the DOS's rules)? */
static bool name_match(const uint8_t *pat, int plen, const uint8_t *name16)
{
    int nlen = 0;
    while (nlen < 16 && name16[nlen] != 0xA0) nlen++;
    int i;
    for (i = 0; i < plen; i++) {
        if (pat[i] == '*') return true;
        if (i >= nlen) return false;
        if (pat[i] != '?' && pat[i] != name16[i]) return false;
    }
    return i == nlen;
}

/* Finds a file: its directory entry (copied) and where it is. */
static bool find_file(const uint8_t *d, uint32_t len, const uint8_t *pat, int plen, uint8_t *ent,
                      int *dt, int *ds, int *de)
{
    int t = 18, s = 1, guard = 0;
    while (t && guard++ < 40) {
        const uint8_t *b = sector(d, len, t, s);
        if (!b) return false;
        for (int e = 0; e < 8; e++) {
            const uint8_t *x = b + e * 32;
            if (!(x[2] & 0x80) || (x[2] & 7) == 0) continue;
            if (plen == 0 || name_match(pat, plen, x + 5)) {
                if (ent) memcpy(ent, x, 32);
                if (dt) *dt = t;
                if (ds) *ds = s;
                if (de) *de = e;
                return true;
            }
        }
        t = b[0];
        s = b[1];
    }
    return false;
}

/* A file's bytes, following its chain; allocated, NULL if broken. */
static uint8_t *read_chain(const uint8_t *d, uint32_t len, int t, int s, uint32_t *out_len)
{
    uint32_t cap = 0, n = 0;
    int guard = 0;
    for (int tt = t, ss = s; tt && guard < 1400; guard++) {
        const uint8_t *b = sector(d, len, tt, ss);
        if (!b) break;
        cap += 254;
        tt = b[0];
        ss = b[1];
    }
    uint8_t *buf = c64_alloc(cap ? cap : 1);
    if (!buf) return NULL;
    guard = 0;
    while (t && guard++ < 1400) {
        const uint8_t *b = sector(d, len, t, s);
        if (!b) break;
        int used = b[0] ? 254 : (b[1] >= 1 ? b[1] - 1 : 0);
        if (n + (uint32_t)used > cap) used = (int)(cap - n);
        memcpy(buf + n, b + 2, (size_t)used);
        n += (uint32_t)used;
        t = b[0];
        s = b[1];
    }
    *out_len = n;
    return buf;
}

/* ---------------------------------------------------------------------------
 * Writing files to the .d64 (the fast drive's SAVE)
 * ------------------------------------------------------------------------ */

static uint8_t *bam(c64_t *m) { return m->disk + ts_offset(m->disk_len, 18, 0); }

/* A track's free count and bitmap: in 18/0 for the first side, and for a
 * .d71's second the counts at $DD of 18/0 and the bitmaps (three bytes a
 * track) in 53/0. NULL: no such track. */
static uint8_t *bam_track(c64_t *m, int t, uint8_t **bits)
{
    uint8_t *b = bam(m);
    if (t >= 1 && t <= 35) {
        *bits = b + 4 * t + 1;
        return b + 4 * t;
    }
    if (t >= 36 && t <= 70 && is_d71(m->disk_len)) {
        *bits = m->disk + ts_offset(m->disk_len, 53, 0) + (t - 36) * 3;
        return b + 0xDD + (t - 36);
    }
    return NULL;
}

/* The blocks free, as the directory says it: all but tracks 18 and 53. */
static unsigned blocks_free(c64_t *m)
{
    unsigned n = 0;
    int last = is_d71(m->disk_len) ? 70 : 35;
    for (int t = 1; t <= last; t++) {
        uint8_t *bits;
        uint8_t *c = bam_track(m, t, &bits);
        if (c && t != 18 && t != 53) n += *c;
    }
    return n;
}

static bool alloc_sector(c64_t *m, int near_t, int *ot, int *os)
{
    /* from the directory out, on the first side, then on the second */
    static const int order[] = { 17, 19, 16, 20, 15, 21, 14, 22, 13, 23, 12, 24, 11, 25, 10, 26, 9, 27, 8,
                                 28, 7, 29, 6, 30, 5, 31, 4, 32, 3, 33, 2, 34, 1, 35,
                                 52, 54, 51, 55, 50, 56, 49, 57, 48, 58, 47, 59, 46, 60, 45, 61, 44, 62,
                                 43, 63, 42, 64, 41, 65, 40, 66, 39, 67, 38, 68, 37, 69, 36, 70 };
    (void)near_t;
    for (unsigned k = 0; k < sizeof order / sizeof order[0]; k++) {
        int t = order[k];
        uint8_t *bits;
        uint8_t *cnt = bam_track(m, t, &bits);
        if (!cnt || !*cnt) continue;
        for (int s = 0; s < spt(m->disk_len, t); s++) {
            if (bits[s / 8] & (1 << (s % 8))) {
                bits[s / 8] &= (uint8_t)~(1 << (s % 8));
                (*cnt)--;
                *ot = t;
                *os = s;
                return true;
            }
        }
    }
    return false;
}

static void free_chain(c64_t *m, int t, int s)
{
    int guard = 0;
    while (t && guard++ < 1400) {
        uint8_t *sec = (uint8_t *)sector(m->disk, m->disk_len, t, s);
        uint8_t *bits;
        uint8_t *cnt = sec ? bam_track(m, t, &bits) : NULL;
        if (!cnt) break;
        if (!(bits[s / 8] & (1 << (s % 8)))) {
            bits[s / 8] |= (uint8_t)(1 << (s % 8));
            (*cnt)++;
        }
        t = sec[0];
        s = sec[1];
    }
}

static bool write_file(c64_t *m, const char *name, const uint8_t *data, uint32_t len, uint8_t type)
{
    if (!m->disk || m->disk_wp) return false;
    uint8_t pat[16];
    int plen = 0;
    bool replace = false;
    const char *p = name;
    if (p[0] == '@') {
        replace = true;
        p++;
    }
    const char *colon = strchr(p, ':');
    if (colon) p = colon + 1;
    while (*p && *p != ',' && plen < 16) pat[plen++] = (uint8_t)*p++;
    if (!plen) return false;
    uint8_t ent[32];
    int dt, ds, de;
    if (find_file(m->disk, m->disk_len, pat, plen, ent, &dt, &ds, &de)) {
        if (!replace) return false;
        free_chain(m, ent[3], ent[4]);
        uint8_t *dsec = (uint8_t *)sector(m->disk, m->disk_len, dt, ds);
        dsec[de * 32 + 2] = 0;
    }
    /* the data */
    int first_t = 0, first_s = 0, pt = 0, ps = 0, blocks = 0;
    uint32_t pos = 0;
    do {
        int t, s;
        if (!alloc_sector(m, 17, &t, &s)) return false;
        uint8_t *sec = (uint8_t *)sector(m->disk, m->disk_len, t, s);
        if (!first_t) {
            first_t = t;
            first_s = s;
        } else {
            uint8_t *prev = (uint8_t *)sector(m->disk, m->disk_len, pt, ps);
            prev[0] = (uint8_t)t;
            prev[1] = (uint8_t)s;
        }
        uint32_t n = len - pos > 254 ? 254 : len - pos;
        memset(sec, 0, 256);
        memcpy(sec + 2, data + pos, n);
        sec[0] = 0;
        sec[1] = (uint8_t)(n + 1);
        pos += n;
        pt = t;
        ps = s;
        blocks++;
    } while (pos < len);
    /* the entry */
    int t = 18, s = 1, guard = 0;
    while (guard++ < 40) {
        uint8_t *b = (uint8_t *)sector(m->disk, m->disk_len, t, s);
        if (!b) return false;
        for (int e = 0; e < 8; e++) {
            uint8_t *x = b + e * 32;
            if (x[2] & 0x80) continue;
            memset(x + 2, 0, 30);
            x[2] = (uint8_t)(0x80 | type);
            x[3] = (uint8_t)first_t;
            x[4] = (uint8_t)first_s;
            memset(x + 5, 0xA0, 16);
            memcpy(x + 5, pat, (size_t)plen);
            x[30] = (uint8_t)blocks;
            x[31] = (uint8_t)(blocks >> 8);
            m->disk_dirty = true;
            m->gcr_dirty = false;
            if (m->gcr) c64_drive_gcr(m);
            return true;
        }
        if (!b[0]) {
            /* a new directory sector on track 18 */
            uint8_t *bm = bam(m) + 4 * 18;
            int ns = -1;
            for (int k = 1; k < 19; k++)
                if (bm[1 + k / 8] & (1 << (k % 8))) {
                    ns = k;
                    break;
                }
            if (ns < 0) return false;
            bm[1 + ns / 8] &= (uint8_t)~(1 << (ns % 8));
            bm[0]--;
            b[0] = 18;
            b[1] = (uint8_t)ns;
            uint8_t *nb = (uint8_t *)sector(m->disk, m->disk_len, 18, ns);
            memset(nb, 0, 256);
            nb[1] = 0xFF;
        }
        t = b[0];
        s = b[1];
    }
    return false;
}

/* ---------------------------------------------------------------------------
 * GCR
 * ------------------------------------------------------------------------ */

static const uint8_t GCR[16] = { 0x0A, 0x0B, 0x12, 0x13, 0x0E, 0x0F, 0x16, 0x17,
                                 0x09, 0x19, 0x1A, 0x1B, 0x0D, 0x1D, 0x1E, 0x15 };

static void gcr4(const uint8_t *in, uint8_t *out)
{
    uint64_t v = 0;
    for (int i = 0; i < 4; i++) v = (v << 10) | ((uint64_t)GCR[in[i] >> 4] << 5) | GCR[in[i] & 15];
    for (int i = 4; i >= 0; i--) {
        out[i] = (uint8_t)(v & 0xFF);
        v = (v >> 8);
    }
}

static int ungcr5(const uint8_t *in, uint8_t *out)
{
    static int8_t inv[32];
    static bool ready;
    if (!ready) {
        memset(inv, -1, sizeof inv);
        for (int i = 0; i < 16; i++) inv[GCR[i]] = (int8_t)i;
        ready = true;
    }
    uint32_t hi = (uint32_t)in[0] << 12 | (uint32_t)in[1] << 4 | in[2] >> 4;    /* 20 bits */
    uint32_t lo = (uint32_t)(in[2] & 15) << 16 | (uint32_t)in[3] << 8 | in[4]; /* 20 bits */
    uint32_t parts[2] = { hi, lo };
    for (int k = 0; k < 2; k++) {
        uint32_t p = parts[k];
        int a = inv[(p >> 15) & 31], b = inv[(p >> 10) & 31], c = inv[(p >> 5) & 31], d = inv[p & 31];
        if (a < 0 || b < 0 || c < 0 || d < 0) return -1;
        out[k * 2] = (uint8_t)(a << 4 | b);
        out[k * 2 + 1] = (uint8_t)(c << 4 | d);
    }
    return 0;
}

static uint8_t *gcr_track(c64_t *m, int halftrack)
{
    int t = halftrack / 2;
    if (t < 1 || t > C64_D64_TRACKS) return NULL;
    return m->gcr + (t - 1) * C64_GCR_MAX;
}

void c64_drive_gcr(c64_t *m)
{
    if (!m->disk) return;
    if (!m->gcr) m->gcr = c64_alloc(C64_D64_TRACKS * C64_GCR_MAX);
    if (!m->gcr) return;
    memset(m->gcr_len, 0, sizeof m->gcr_len);
    int tracks = gcr_tracks(m->disk_len);
    const uint8_t *b0 = sector(m->disk, m->disk_len, 18, 0);
    uint8_t id1 = b0 ? b0[0xA2] : '0', id2 = b0 ? b0[0xA3] : '0';
    for (int t = 1; t <= C64_D64_TRACKS; t++) {
        uint8_t *g = m->gcr + (t - 1) * C64_GCR_MAX;
        int tl = track_bytes(t);
        memset(g, 0x55, (size_t)tl);
        m->gcr_len[t] = (uint16_t)tl;
        if (t > tracks) continue;
        int ns = sectors_of(t);
        int per = tl / ns;
        uint8_t *p = g;
        for (int s = 0; s < ns; s++) {
            uint8_t *start = p;
            const uint8_t *sec = sector(m->disk, m->disk_len, t, s);
            memset(p, 0xFF, 5);
            p += 5;
            uint8_t hdr[8] = { 0x08, (uint8_t)(s ^ t ^ id2 ^ id1), (uint8_t)s, (uint8_t)t, id2, id1, 0x0F, 0x0F };
            gcr4(hdr, p);
            gcr4(hdr + 4, p + 5);
            p += 10;
            memset(p, 0x55, 9);
            p += 9;
            memset(p, 0xFF, 5);
            p += 5;
            uint8_t blk[260];
            blk[0] = 0x07;
            uint8_t cs = 0;
            for (int i = 0; i < 256; i++) {
                blk[1 + i] = sec ? sec[i] : 0;
                cs ^= blk[1 + i];
            }
            blk[257] = cs;
            blk[258] = blk[259] = 0;
            for (int i = 0; i < 260; i += 4) {
                gcr4(blk + i, p);
                p += 5;
            }
            p = start + per;
        }
    }
    m->gcr_dirty = false;
}

/* The GCR back into the .d64: every sector whose header and data decode. */
void c64_drive_flush(c64_t *m)
{
    if (!m->gcr || !m->gcr_dirty || !m->disk) return;
    int tracks = gcr_tracks(m->disk_len);
    for (int t = 1; t <= tracks; t++) {
        const uint8_t *g = m->gcr + (t - 1) * C64_GCR_MAX;
        int tl = m->gcr_len[t];
        if (!tl) continue;
        int i = 0, last_sector = -1;
        /* go around one and a bit times, so a block across the end is read */
        int limit = tl + 400;
        while (i < limit) {
            if (g[i % tl] == 0xFF && g[(i + 1) % tl] != 0xFF && i > 0 && g[(i - 1) % tl] == 0xFF) {
                uint8_t raw[330];
                int j = i + 1;
                for (int k = 0; k < 5; k++) raw[k] = g[(j + k) % tl];
                uint8_t dec[4];
                if (!ungcr5(raw, dec)) {
                    if (dec[0] == 0x08) {
                        uint8_t more[5];
                        for (int k = 0; k < 5; k++) more[k] = g[(j + 5 + k) % tl];
                        last_sector = dec[2];
                        (void)more;
                    } else if (dec[0] == 0x07 && last_sector >= 0) {
                        for (int k = 0; k < 325; k++) raw[k] = g[(j + k) % tl];
                        uint8_t blk[260];
                        bool ok = true;
                        for (int k = 0; k < 65 && ok; k++) ok = !ungcr5(raw + k * 5, blk + k * 4);
                        int32_t off = ts_offset(m->disk_len, t, last_sector);
                        if (ok && off >= 0) {
                            if (memcmp(m->disk + off, blk + 1, 256)) {
                                memcpy(m->disk + off, blk + 1, 256);
                                m->disk_dirty = true;
                            }
                        }
                        last_sector = -1;
                    }
                }
                i = j;
            } else {
                i++;
            }
        }
    }
    m->gcr_dirty = false;
}

const uint8_t *c64_disk_image(c64_t *m, uint32_t *len)
{
    c64_drive_flush(m);
    if (len) *len = m->disk_len;
    return m->disk;
}

bool c64_attach_d64(c64_t *m, const uint8_t *data, uint32_t len)
{
    if (len < 174848) return false;
    if (len >= C64_D71_LEN) len = C64_D71_LEN;      /* a .d71 (its error bytes left out) */
    else if (len > 197376) len = 197376;
    uint8_t *d = c64_alloc(len);
    if (!d) return false;
    memcpy(d, data, len);
    free(m->disk);
    m->disk = d;
    m->disk_len = len;
    m->disk_dirty = false;
    c64_drive_gcr(m);
    /* the drive notices a disk change by the write-protect sensor's flicker;
     * the head's position stays */
    m->drv.head = 0;
    return true;
}

void c64_detach_disk(c64_t *m)
{
    free(m->disk);
    m->disk = NULL;
    m->disk_len = 0;
    m->disk_dirty = false;
    if (m->gcr) memset(m->gcr, 0x00, C64_D64_TRACKS * C64_GCR_MAX);
}

/* ---------------------------------------------------------------------------
 * The VIAs
 * ------------------------------------------------------------------------ */

static void via_timers(c64_via_t *v, uint32_t now)
{
    if (v->t1_run && c64_after(now, v->t1_at)) {
        v->ifr |= 0x40;
        if (v->acr & 0x40) {
            uint32_t period = (uint32_t)v->t1l + 2;
            uint32_t behind = now - v->t1_at;
            v->t1_at += period * (behind / period + 1);
        } else {
            v->t1_run = 0;
        }
    }
    if (v->t2_run && c64_after(now, v->t2_at)) {
        v->ifr |= 0x20;
        v->t2_run = 0;
    }
}

static inline bool via_irq(c64_via_t *v, uint32_t now)
{
    via_timers(v, now);
    return (v->ifr & v->ier & 0x7F) != 0;
}

static uint8_t via_read_common(c64_via_t *v, uint8_t r, uint32_t now)
{
    via_timers(v, now);
    switch (r) {
    case 0x2: return v->ddrb;
    case 0x3: return v->ddra;
    case 0x4:
        v->ifr &= (uint8_t)~0x40;
        return (uint8_t)(v->t1_at - now - 1);
    case 0x5: return (uint8_t)((v->t1_at - now - 1) >> 8);
    case 0x6: return (uint8_t)v->t1l;
    case 0x7: return (uint8_t)(v->t1l >> 8);
    case 0x8:
        v->ifr &= (uint8_t)~0x20;
        return (uint8_t)(v->t2_at - now - 1);
    case 0x9: return (uint8_t)((v->t2_at - now - 1) >> 8);
    case 0xA: return v->sr;
    case 0xB: return v->acr;
    case 0xC: return v->pcr;
    case 0xD: return (uint8_t)(v->ifr | ((v->ifr & v->ier & 0x7F) ? 0x80 : 0));
    case 0xE: return v->ier | 0x80;
    default: return 0xFF;
    }
}

static void via_write_common(c64_via_t *v, uint8_t r, uint8_t val, uint32_t now)
{
    via_timers(v, now);
    switch (r) {
    case 0x2: v->ddrb = val; break;
    case 0x3: v->ddra = val; break;
    case 0x4: case 0x6: v->t1l = (uint16_t)((v->t1l & 0xFF00) | val); break;
    case 0x5:
        v->t1l = (uint16_t)((v->t1l & 0xFF) | (val << 8));
        v->t1_at = now + v->t1l + 1;
        v->t1_run = 1;
        v->ifr &= (uint8_t)~0x40;
        break;
    case 0x7:
        v->t1l = (uint16_t)((v->t1l & 0xFF) | (val << 8));
        v->ifr &= (uint8_t)~0x40;
        break;
    case 0x8: v->t2l = val; break;
    case 0x9:
        v->t2_at = now + (uint32_t)((val << 8) | v->t2l) + 1;
        v->t2_run = 1;
        v->ifr &= (uint8_t)~0x20;
        break;
    case 0xA: v->sr = val; break;
    case 0xB: v->acr = val; break;
    case 0xC: v->pcr = val; break;
    case 0xD: v->ifr &= (uint8_t)~(val & 0x7F); break;
    case 0xE:
        if (val & 0x80) v->ier |= val & 0x7F;
        else v->ier &= (uint8_t)~(val & 0x7F);
        break;
    default: break;
    }
}

/* ---------------------------------------------------------------------------
 * The bus
 * ------------------------------------------------------------------------ */

static inline uint8_t drv_pb_out(const c64_t *m)
{
    return m->drv.via1.prb & m->drv.via1.ddrb;
}

uint8_t c64_iec_read(c64_t *m)
{
    bool clk = m->iec_clk, data = m->iec_data;
    if (m->drv_on) {
        uint8_t o = drv_pb_out(m);
        clk |= (o >> 3) & 1;
        data |= (o >> 1) & 1;
        data |= (m->iec_atn ^ ((o >> 4) & 1)) & 1;
    }
    return (uint8_t)((clk ? 0 : 0x40) | (data ? 0 : 0x80));
}

static uint8_t drv_bus_in(const c64_t *m)
{
    uint8_t o = drv_pb_out(m);
    bool clk = m->iec_clk || ((o >> 3) & 1);
    bool data = m->iec_data || ((o >> 1) & 1) || ((m->iec_atn ^ ((o >> 4) & 1)) & 1);
    return (uint8_t)((data ? 0x01 : 0) | (clk ? 0x04 : 0) | (m->iec_atn ? 0x80 : 0));
}

void c64_iec_changed(c64_t *m)
{
    c64_drive_t *d = &m->drv;
    d->idle_lines = 0;
    if (d->idle) {
        d->idle = 0;
        d->rot_clk = d->clk;
    }
    if (!m->drv_on) return;
    /* ATN asserted: VIA1's CA1 */
    if (m->iec_atn && !d->via1.ca1) d->via1.ifr |= 0x02;
    d->via1.ca1 = m->iec_atn;
}

/* ---------------------------------------------------------------------------
 * The disk turning
 * ------------------------------------------------------------------------ */

static void rotate(c64_t *m)
{
    c64_drive_t *d = &m->drv;
    uint32_t now = d->clk;
    if (!d->motor || !m->gcr) {
        d->rot_clk = now;
        return;
    }
    static const uint8_t CPB[4] = { 32, 30, 28, 26 };
    uint32_t cpb = CPB[(d->via2.prb >> 5) & 3];
    uint32_t el = now - d->rot_clk;
    if (el < cpb) return;
    uint32_t bytes = el / cpb;
    d->rot_clk += bytes * cpb;
    uint8_t *g = gcr_track(m, d->halftrack);
    int tl = m->gcr_len[d->halftrack / 2];
    if (!g || !tl || (d->halftrack & 1)) {
        d->byte_ready = 0;
        d->sync = 0;
        return;
    }
    bool writing = (d->via2.pcr & 0xE0) == 0xC0;
    if (bytes > (uint32_t)tl) bytes = (uint32_t)tl + bytes % (uint32_t)tl;
    while (bytes--) {
        uint32_t prev = d->head;
        d->head = (d->head + 1) % (uint32_t)tl;
        if (writing) {
            if (!m->disk_wp) {
                g[d->head] = d->via2.pra & d->via2.ddra;
                m->gcr_dirty = true;
            }
            d->sync = 0;
            d->byte_ready = 1;
        } else {
            uint8_t b = g[d->head];
            if (b == 0xFF && g[prev] == 0xFF) {
                d->sync = 1;
            } else {
                d->sync = 0;
                d->last_byte = b;
                d->byte_ready = 1;
            }
        }
    }
}

static void step_head(c64_t *m, uint8_t newpb)
{
    c64_drive_t *d = &m->drv;
    uint8_t nst = newpb & 3;
    int diff = (nst - d->stepper) & 3;
    int oldt = d->halftrack / 2;
    if (diff == 1 && d->halftrack < 84) d->halftrack++;
    else if (diff == 3 && d->halftrack > 2) d->halftrack--;
    d->stepper = nst;
    int newt = d->halftrack / 2;
    if (newt != oldt && newt >= 1 && newt <= C64_D64_TRACKS && oldt >= 1 && oldt <= C64_D64_TRACKS) {
        uint32_t ol = m->gcr_len[oldt], nl = m->gcr_len[newt];
        if (ol && nl) d->head = d->head * nl / ol;
    }
}

/* ---------------------------------------------------------------------------
 * The drive's memory
 * ------------------------------------------------------------------------ */

static uint8_t drive_io_read(c64_t *m, uint16_t a)
{
    c64_drive_t *d = &m->drv;
    if ((a & 0xFC00) == 0x1800) {
        uint8_t r = a & 0x0F;
        c64_via_t *v = &d->via1;
        switch (r) {
        case 0x0: {
            uint8_t in = (uint8_t)(drv_bus_in(m) | 0x00);   /* device 8: PB5/PB6 low */
            v->ifr &= (uint8_t)~0x18;
            return (uint8_t)((v->prb & v->ddrb) | (in & ~v->ddrb));
        }
        case 0x1:
            v->ifr &= (uint8_t)~0x02;
            /* fall through */
        case 0xF:
            return (uint8_t)((v->pra & v->ddra) | (0xFF & ~v->ddra));
        default:
            return via_read_common(v, r, d->clk);
        }
    }
    if ((a & 0xFC00) == 0x1C00) {
        uint8_t r = a & 0x0F;
        c64_via_t *v = &d->via2;
        switch (r) {
        case 0x0: {
            rotate(m);
            uint8_t in = (uint8_t)((d->sync ? 0 : 0x80) | (m->disk_wp || !m->disk ? 0 : 0x10));
            return (uint8_t)((v->prb & v->ddrb) | (in & ~v->ddrb));
        }
        case 0x1: case 0xF:
            rotate(m);
            v->ifr &= (uint8_t)~0x02;
            return (uint8_t)((v->pra & v->ddra) | (d->last_byte & ~v->ddra));
        default:
            return via_read_common(v, r, d->clk);
        }
    }
    return (uint8_t)(a >> 8);
}

static void drive_io_write(c64_t *m, uint16_t a, uint8_t val)
{
    c64_drive_t *d = &m->drv;
    if (a < 0x1000) {
        d->ram[a & 0x7FF] = val;
        return;
    }
    if ((a & 0xFC00) == 0x1800) {
        uint8_t r = a & 0x0F;
        c64_via_t *v = &d->via1;
        if (r == 0x0) {
            v->prb = val;
        } else if (r == 0x1 || r == 0xF) {
            v->pra = val;
        } else {
            via_write_common(v, r, val, d->clk);
        }
        return;
    }
    if ((a & 0xFC00) == 0x1C00) {
        uint8_t r = a & 0x0F;
        c64_via_t *v = &d->via2;
        rotate(m);
        if (r == 0x0) {
            uint8_t out = (uint8_t)((val & v->ddrb) | (v->prb & ~v->ddrb));
            if ((out ^ d->stepper) & 3) step_head(m, out);
            v->prb = val;
            d->motor = (out >> 2) & 1;
            d->led = (out >> 3) & 1;
        } else if (r == 0x1 || r == 0xF) {
            v->pra = val;
        } else {
            via_write_common(v, r, val, d->clk);
        }
        return;
    }
}

static inline uint8_t drd(c64_t *m, uint16_t a)
{
    const uint8_t *p = m->dmap[a >> 8];
    return p ? p[a & 0xFF] : drive_io_read(m, a);
}

static inline void dwr(c64_t *m, uint16_t a, uint8_t v)
{
    if (a < 0x0800) m->drv.ram[a] = v;
    else drive_io_write(m, a, v);
}

static inline bool drv_irq(c64_t *m)
{
    uint32_t now = m->drv.clk;
    bool a = via_irq(&m->drv.via1, now);
    bool b = via_irq(&m->drv.via2, now);
    return a || b;
}

/* Byte ready reaches the CPU's SO pin when VIA2's CA2 (SOE) is high. */
static inline bool drv_so(c64_t *m)
{
    rotate(m);
    if (!m->drv.byte_ready) return false;
    m->drv.byte_ready = 0;
    m->drv.via2.ifr |= 0x02;
    return (m->drv.via2.pcr & 0x0E) == 0x0E;
}

#define CPU_FN       drv_exec
#define CPU_T        c64_t
#define CPU_S(m)     (&(m)->drv.cpu)
#define CPU_CLK(m)   ((m)->drv.clk)
#define CPU_DONE(m)  c64_after((m)->drv.clk, (m)->drv.until)
#define CPU_RD(m, a) drd((m), (a))
#define CPU_WR(m, a, v) dwr((m), (a), (v))
#define CPU_RDZ(m, a) ((m)->drv.ram[(uint8_t)(a)])
#define CPU_WRZ(m, a, v) ((m)->drv.ram[(uint8_t)(a)] = (v))
#define CPU_STK(m)   ((m)->drv.ram + 0x100)
#define CPU_IRQ(m)   drv_irq(m)
#define CPU_NMI(m)   0
#define CPU_JAM(m)   false
#define CPU_SO(m)    do { if (drv_so(m)) fv = 1; } while (0)
#include "c64_cpu.h"

void c64_drive_reset_maps(c64_t *m)
{
    for (int p = 0; p < 256; p++) {
        if (p < 0x10) m->dmap[p] = m->drv.ram + (p & 7) * 256;
        else if (p >= 0x80) m->dmap[p] = m->d1541 + ((p & 0x3F) << 8);
        else m->dmap[p] = NULL;
    }
}

void c64_drive_reset(c64_t *m)
{
    c64_drive_t *d = &m->drv;
    uint32_t frac = d->frac;
    memset(d, 0, sizeof *d);
    d->frac = frac;
    d->halftrack = 36;                              /* track 18 */
    d->c64_clk = m->clk;
    d->via1.ifr = d->via2.ifr = 0;
    c64_drive_reset_maps(m);
    if (m->have_1541) {
        d->cpu.s = 0xFF;
        d->cpu.i = 1;
        d->cpu.pc = (uint16_t)(m->d1541[0x3FFC] | (m->d1541[0x3FFD] << 8));
    }
}

void c64_drive_sync(c64_t *m)
{
    c64_drive_t *d = &m->drv;
    uint32_t dc = m->clk - d->c64_clk;
    if ((int32_t)dc <= 0) return;
    d->c64_clk = m->clk;
    if (!m->drv_on) return;
    if (dc > 60000) dc = 60000;
    uint32_t acc = d->frac_acc + dc * d->frac;
    uint32_t cycles = acc >> 16;
    d->frac_acc = acc & 0xFFFF;
    if (d->idle) {
        d->clk += cycles;
        d->rot_clk = d->clk;
        return;
    }
    d->until = d->clk + cycles;
    drv_exec(m);
    if (!d->motor) {
        d->idle_lines += dc;
        if (d->idle_lines > 2 * 1000000u) d->idle = 1;
    } else {
        d->idle_lines = 0;
    }
}

bool c64_true_drive(c64_t *m, bool on)
{
    if (on && !m->have_1541) return false;
    if (on == (bool)m->drv_on) return true;
    if (!on) c64_drive_flush(m);
    m->drv_on = on;
    c64_drive_reset(m);
    c64_vdrive_reset(m);
    c64_traps_apply(m);
    return true;
}

/* ---------------------------------------------------------------------------
 * The fast drive: the KERNAL's traps
 * ------------------------------------------------------------------------ */

enum { T_TALK, T_LISTEN, T_SECOND, T_TKSA, T_CIOUT, T_ACPTR, T_UNTLK, T_UNLSN, T_LOAD, T_N, T_LOAD_JT = T_N };
static const struct {
    uint16_t addr;
    uint8_t  orig[2];
} TRAPS[T_N] = {
    [T_TALK]   = { 0xED09, { 0x09, 0x40 } },
    [T_LISTEN] = { 0xED0C, { 0x09, 0x20 } },
    [T_SECOND] = { 0xEDB9, { 0x85, 0x95 } },
    [T_TKSA]   = { 0xEDC7, { 0x85, 0x95 } },
    [T_CIOUT]  = { 0xEDDD, { 0x24, 0x94 } },
    [T_ACPTR]  = { 0xEE13, { 0x78, 0xA9 } },
    [T_UNTLK]  = { 0xEDEF, { 0x78, 0x20 } },
    [T_UNLSN]  = { 0xEDFE, { 0xA9, 0x3F } },
    [T_LOAD]   = { 0xF4A5, { 0x85, 0x93 } },
};

static void traps_apply64(c64_t *m);

void c64_traps_apply(c64_t *m)
{
    traps_apply64(m);
    /* the C128's KERNAL: LOAD at its jump table */
    memcpy(m->kernal128, m->kernal128_orig, sizeof m->kernal128);
    m->trap128 = false;
    memset(m->trap128_ser, 0, sizeof m->trap128_ser);
    if (m->have_128 && !m->drv_on && m->kernal128_orig[0x3FD5] == 0x4C) {
        m->kernal128[0x3FD5] = 0x02;
        m->trap128 = true;
        /* the serial routines where its jump table sends them (in the same
         * order as TRAPS); all of them or none */
        static const uint16_t JT[8] = { 0xFFB4, 0xFFB1, 0xFF93, 0xFF96, 0xFFA8, 0xFFA5, 0xFFAB, 0xFFAE };
        uint16_t at[8];
        bool ok = true;
        for (int i = 0; i < 8 && ok; i++) {
            const uint8_t *j = m->kernal128_orig + (JT[i] - 0xC000);
            at[i] = (uint16_t)(j[1] | j[2] << 8);
            ok = j[0] == 0x4C && at[i] >= 0xC000 && at[i] < 0xFF00;
        }
        if (ok) {
            for (int i = 0; i < 8; i++) {
                m->trap128_ser[i] = at[i];
                m->kernal128[at[i] - 0xC000] = 0x02;
            }
        }
    }
    if (m->c128) c64_mem_remap(m);                  /* page $FF is a copy */
}

static void traps_apply64(c64_t *m)
{
    memcpy(m->kernal, m->kernal_orig, sizeof m->kernal);
    m->traps = false;
    if (m->drv_on || !m->have_kernal) return;
    m->trap_jt = false;
    for (int i = 0; i < T_N; i++) {
        const uint8_t *k = m->kernal_orig + (TRAPS[i].addr - 0xE000);
        if (k[0] != TRAPS[i].orig[0] || k[1] != TRAPS[i].orig[1]) {
            /* another KERNAL (the Open ROMs): only LOAD, at its jump table's
             * entry, which every KERNAL keeps at $FFD5 */
            if (m->kernal_orig[0x1FD5] == 0x4C) {
                m->kernal[0x1FD5] = 0x02;
                m->traps = m->trap_jt = true;
            }
            return;
        }
    }
    for (int i = 0; i < T_N; i++) m->kernal[TRAPS[i].addr - 0xE000] = 0x02;
    m->traps = true;
}

static void vch_close(c64_vchan_t *c)
{
    free(c->buf);
    memset(c, 0, sizeof *c);
}

void c64_vdrive_reset(c64_t *m)
{
    for (int i = 0; i < 16; i++) vch_close(&m->vch[i]);
    m->vd_listen = m->vd_talk = 0;
    m->vd_sa = 0;
    m->vd_cmd_len = 0;
    snprintf(m->vd_status, sizeof m->vd_status,
             m->c128_hw ? "73,U0:CBM DOS V3.0 1571,00,00\r" : "73,CBM DOS V2.6 1541,00,00\r");
    m->vd_status_pos = 0;
}

static void set_status(c64_t *m, int code, const char *msg, int t, int s)
{
    snprintf(m->vd_status, sizeof m->vd_status, "%02d,%s,%02d,%02d\r", code, msg, t, s);
    m->vd_status_pos = 0;
}

/* The directory as BASIC LOADs it: a program at $0401. */
static uint8_t *dir_listing(c64_t *m, uint32_t *out_len)
{
    uint8_t *b = c64_alloc(8192);
    if (!b) return NULL;
    uint32_t n = 0;
    uint16_t addr = 0x0401;
    b[n++] = 0x01;
    b[n++] = 0x04;
    const uint8_t *h = sector(m->disk, m->disk_len, 18, 0);
#define LINE_START(num) do { addr = (uint16_t)(addr); b[n++] = 1; b[n++] = 1;                      \
        b[n++] = (uint8_t)(num); b[n++] = (uint8_t)((num) >> 8); } while (0)
    LINE_START(0);
    b[n++] = 0x12;
    b[n++] = '"';
    for (int i = 0; i < 16; i++) {
        uint8_t c = h[0x90 + i];
        b[n++] = c == 0xA0 ? ' ' : c;
    }
    b[n++] = '"';
    b[n++] = ' ';
    b[n++] = h[0xA2];
    b[n++] = h[0xA3];
    b[n++] = ' ';
    b[n++] = h[0xA5];
    b[n++] = h[0xA6];
    b[n++] = 0;
    int t = 18, s = 1, guard = 0;
    static const char *types[] = { "DEL", "SEQ", "PRG", "USR", "REL", "???", "???", "???" };
    while (t && guard++ < 40 && n < 8000) {
        const uint8_t *sec = sector(m->disk, m->disk_len, t, s);
        if (!sec) break;
        for (int e = 0; e < 8 && n < 8000; e++) {
            const uint8_t *x = sec + e * 32;
            if (!x[2]) continue;
            unsigned blocks = x[30] | (x[31] << 8);
            LINE_START(blocks);
            int pad = blocks < 10 ? 3 : blocks < 100 ? 2 : 1;
            while (pad--) b[n++] = ' ';
            b[n++] = '"';
            int k = 0;
            while (k < 16 && x[5 + k] != 0xA0) b[n++] = x[5 + k++];
            b[n++] = '"';
            for (int q = k; q < 16; q++) b[n++] = ' ';
            b[n++] = (x[2] & 0x80) ? ' ' : '*';
            const char *ty = types[x[2] & 7];
            b[n++] = (uint8_t)ty[0];
            b[n++] = (uint8_t)ty[1];
            b[n++] = (uint8_t)ty[2];
            b[n++] = (x[2] & 0x40) ? '<' : ' ';
            b[n++] = 0;
        }
        t = sec[0];
        s = sec[1];
    }
    unsigned free_b = blocks_free(m);
    LINE_START(free_b);
    const char *bf = "BLOCKS FREE.";
    while (*bf) b[n++] = (uint8_t)*bf++;
    b[n++] = 0;
    b[n++] = 0;
    b[n++] = 0;
#undef LINE_START
    *out_len = n;
    return b;
}

static void open_channel(c64_t *m, int sa, const uint8_t *name, int len)
{
    c64_vchan_t *c = &m->vch[sa & 15];
    vch_close(c);
    if (sa == 15) {
        /* a command with the open */
        if (len) {
            memcpy(m->vd_cmd, name, (size_t)(len > 63 ? 63 : len));
            m->vd_cmd_len = len > 63 ? 63 : len;
        }
        return;
    }
    if (!m->disk) {
        set_status(m, 74, "DRIVE NOT READY", 0, 0);
        return;
    }
    char nm[24];
    int nl = len > 23 ? 23 : len;
    memcpy(nm, name, (size_t)nl);
    nm[nl] = 0;
    if (nm[0] == '#') {
        /* a buffer of the drive's, for the block commands */
        c->buf = c64_alloc(256);
        if (!c->buf) {
            set_status(m, 70, "NO CHANNEL", 0, 0);
            return;
        }
        memset(c->buf, 0, 256);
        c->open = c->block = 1;
        c->len = 256;
        set_status(m, 0, " OK", 0, 0);
        return;
    }
    bool write = sa == 1 || strstr(nm, ",W") || strstr(nm, ",w");
    if (nm[0] == '$' && !write) {
        c->buf = dir_listing(m, &c->len);
        c->open = c->buf != NULL;
        set_status(m, 0, " OK", 0, 0);
        return;
    }
    if (write) {
        c->open = 1;
        c->write = 1;
        c->cap = 4096;
        c->buf = c64_alloc(c->cap);
        size_t k = 0;
        while (nm[k] && k + 1 < sizeof c->name) {
            c->name[k] = nm[k];
            k++;
        }
        c->name[k] = 0;
        char *comma = strchr(c->name, ',');
        if (comma) *comma = 0;
        if (!c->buf) c->open = 0;
        return;
    }
    const uint8_t *pat = name;
    int plen = 0;
    const char *colon = memchr(name, ':', (size_t)len);
    if (colon) {
        pat = (const uint8_t *)colon + 1;
        len -= (int)(pat - name);
    }
    while (plen < len && pat[plen] != ',') plen++;
    if (plen == 0) {
        pat = (const uint8_t *)"*";
        plen = 1;
    }
    uint8_t ent[32];
    if (!find_file(m->disk, m->disk_len, pat, plen, ent, NULL, NULL, NULL)) {
        set_status(m, 62, "FILE NOT FOUND", 0, 0);
        return;
    }
    c->buf = read_chain(m->disk, m->disk_len, ent[3], ent[4], &c->len);
    c->open = c->buf != NULL;
    set_status(m, 0, " OK", 0, 0);
}

static void close_channel(c64_t *m, int sa)
{
    c64_vchan_t *c = &m->vch[sa & 15];
    if (c->open && c->write) {
        if (!write_file(m, c->name, c->buf, c->len, 2)) set_status(m, 72, "DISK FULL", 0, 0);
        else set_status(m, 0, " OK", 0, 0);
    }
    vch_close(c);
}

static void run_command(c64_t *m)
{
    int n = m->vd_cmd_len;
    while (n && (m->vd_cmd[n - 1] == '\r' || m->vd_cmd[n - 1] == ' ')) n--;
    m->vd_cmd_len = 0;
    if (!n) return;
    uint8_t c0 = m->vd_cmd[0];
    uint8_t c1 = n >= 2 ? m->vd_cmd[1] : 0, c2 = n >= 3 ? m->vd_cmd[2] : 0;
    bool u1 = c0 == 'U' && (c1 == '1' || c1 == 'A'), u2 = c0 == 'U' && (c1 == '2' || c1 == 'B');
    bool br = c0 == 'B' && c1 == '-' && c2 == 'R', bw = c0 == 'B' && c1 == '-' && c2 == 'W';
    bool bp = c0 == 'B' && c1 == '-' && c2 == 'P';
    if (u1 || u2 || br || bw || bp) {
        /* the numbers after it: channel, drive, track, sector (B-P:
         * channel, position) */
        int v[4] = { 0, 0, 0, 0 }, nv = 0;
        int i = c0 == 'U' ? 2 : 3;
        while (i < n && nv < 4) {
            while (i < n && (m->vd_cmd[i] < '0' || m->vd_cmd[i] > '9')) i++;
            if (i >= n) break;
            int x = 0;
            while (i < n && m->vd_cmd[i] >= '0' && m->vd_cmd[i] <= '9') x = x * 10 + (m->vd_cmd[i++] - '0');
            v[nv++] = x;
        }
        c64_vchan_t *ch = &m->vch[v[0] & 15];
        if (!ch->open || !ch->block) {
            set_status(m, 70, "NO CHANNEL", 0, 0);
            return;
        }
        if (bp) {
            ch->pos = (uint32_t)(v[1] & 255);
            set_status(m, 0, " OK", 0, 0);
            return;
        }
        int t = v[2], sct = v[3];
        int32_t off = m->disk ? ts_offset(m->disk_len, t, sct) : -1;
        if (!m->disk) {
            set_status(m, 74, "DRIVE NOT READY", 0, 0);
        } else if (off < 0) {
            set_status(m, 66, "ILLEGAL TRACK OR SECTOR", t, sct);
        } else if (u1 || br) {
            memcpy(ch->buf, m->disk + off, 256);
            ch->pos = br ? 1 : 0;
            ch->len = br ? (ch->buf[0] ? (uint32_t)ch->buf[0] + 1 : 256) : 256;
            set_status(m, 0, " OK", 0, 0);
        } else if (m->disk_wp) {
            set_status(m, 26, "WRITE PROTECT ON", t, sct);
        } else {
            if (bw) ch->buf[0] = (uint8_t)(ch->pos ? ch->pos - 1 : 0);
            memcpy(m->disk + off, ch->buf, 256);
            m->disk_dirty = true;
            if (m->gcr) c64_drive_gcr(m);
            set_status(m, 0, " OK", 0, 0);
        }
        return;
    }
    if (c0 == 'U' && c1 == '0') {
        set_status(m, 0, " OK", 0, 0);                /* the 1571's own: its mode, its side */
    } else if (c0 == 'I' || c0 == 'V') {
        set_status(m, 0, " OK", 0, 0);
    } else if (c0 == 'U' && n >= 2 && (m->vd_cmd[1] == 'J' || m->vd_cmd[1] == ':' || m->vd_cmd[1] == '9')) {
        c64_vdrive_reset(m);
    } else if (c0 == 'S' && m->disk && !m->disk_wp) {
        const uint8_t *p = memchr(m->vd_cmd, ':', (size_t)n);
        int files = 0;
        if (p) {
            p++;
            int plen = (int)(n - (p - m->vd_cmd));
            uint8_t ent[32];
            int dt, ds, de;
            while (find_file(m->disk, m->disk_len, p, plen, ent, &dt, &ds, &de)) {
                free_chain(m, ent[3], ent[4]);
                uint8_t *dsec = (uint8_t *)sector(m->disk, m->disk_len, dt, ds);
                dsec[de * 32 + 2] = 0;
                files++;
                m->disk_dirty = true;
            }
            if (m->gcr && files) c64_drive_gcr(m);
        }
        set_status(m, 1, "FILES SCRATCHED", files, 0);
    } else {
        set_status(m, 31, "SYNTAX ERROR", 0, 0);
    }
}

static void rts(c64_t *m)
{
    c64_cpu_t *c = &m->cpu;
    uint8_t lo = m->stkp[(uint8_t)(c->s + 1)];
    uint8_t hi = m->stkp[(uint8_t)(c->s + 2)];
    c->s = (uint8_t)(c->s + 2);
    c->pc = (uint16_t)(((hi << 8) | lo) + 1);
}

static void st_set(c64_t *m, uint8_t bits) { m->ram[0x90] |= bits; }

/* LOAD from device 8 (or the tape, from a .t64), all at once. */
static bool fast_load(c64_t *m)
{
    c64_cpu_t *c = &m->cpu;
    uint8_t dev = m->ram[0xBA];
    if (c->a != 0) return false;                    /* VERIFY: the slow way */
    if (dev != 8 && !(dev == 1 && m->t64 && !m->tape)) return false;
    int len = m->ram[0xB7];
    uint16_t np = (uint16_t)(m->ram[0xBB] | (m->ram[0xBC] << 8));
    uint8_t name[32];
    /* the C128 keeps the name in the bank of $C7 and loads into that of $C6 */
    const uint8_t *nram = (m->c128 && (m->ram[0xC7] & 1)) ? m->ram1 : m->ram;
    uint8_t *dram = (m->c128 && (m->ram[0xC6] & 1)) ? m->ram1 : m->ram;
    for (int i = 0; i < len && i < 32; i++) name[i] = nram[(uint16_t)(np + i)];
    if (len > 32) len = 32;
    uint8_t *data = NULL;
    uint32_t dlen = 0;
    m->ram[0x90] = 0;
    if (dev == 8) {
        if (!m->disk) return false;
        if (len == 0) {
            c->a = 8;                                /* MISSING FILE NAME */
            c->c = 1;
            rts(m);
            return true;
        }
        c64_vchan_t tmp;
        memset(&tmp, 0, sizeof tmp);
        c64_vchan_t save = m->vch[0];
        m->vch[0] = tmp;
        open_channel(m, 0, name, len);
        if (!m->vch[0].open) {
            m->vch[0] = save;
            m->ram[0x90] = 0x42;
            c->a = 4;                                /* FILE NOT FOUND */
            c->c = 1;
            rts(m);
            return true;
        }
        data = m->vch[0].buf;
        dlen = m->vch[0].len;
        m->vch[0].buf = NULL;
        m->vch[0] = save;
    } else {
        /* the .t64: entries at $40, 32 bytes each */
        const uint8_t *t = m->t64;
        unsigned entries = t[0x22] | (t[0x23] << 8);
        if (!entries) entries = 1;
        for (unsigned e = 0; e < entries && 0x40 + e * 32 + 32 <= m->t64_len; e++) {
            const uint8_t *x = t + 0x40 + e * 32;
            if (!x[0]) continue;
            uint8_t n16[16];
            for (int i = 0; i < 16; i++) n16[i] = x[16 + i] == 0x20 ? 0xA0 : x[16 + i];
            /* trailing spaces are padding */
            for (int i = 15; i >= 0 && n16[i] == 0xA0; i--) ;
            if (len && !name_match(name, len, n16)) continue;
            uint16_t start = (uint16_t)(x[2] | (x[3] << 8)), end = (uint16_t)(x[4] | (x[5] << 8));
            uint32_t off = (uint32_t)x[8] | x[9] << 8 | x[10] << 16 | (uint32_t)x[11] << 24;
            uint32_t n = (uint16_t)(end - start);
            if (off >= m->t64_len) continue;
            if (off + n > m->t64_len || n == 0) n = m->t64_len - off;
            data = c64_alloc(n + 2);
            if (!data) break;
            data[0] = (uint8_t)start;
            data[1] = (uint8_t)(start >> 8);
            memcpy(data + 2, t + off, n);
            dlen = n + 2;
            break;
        }
        if (!data) {
            m->ram[0x90] = 0x42;
            c->a = 4;
            c->c = 1;
            rts(m);
            return true;
        }
    }
    if (dlen < 2) {
        free(data);
        m->ram[0x90] = 0x42;
        c->a = 4;
        c->c = 1;
        rts(m);
        return true;
    }
    uint16_t addr = (m->ram[0xB9] == 0) ? (uint16_t)(m->ram[0xC3] | (m->ram[0xC4] << 8))
                                        : (uint16_t)(data[0] | (data[1] << 8));
    uint32_t n = dlen - 2;
    if (addr + n > 0x10000) n = 0x10000 - addr;
    memcpy(dram + addr, data + 2, n);
    free(data);
    uint16_t end = (uint16_t)(addr + n);
    m->ram[0xAE] = (uint8_t)end;
    m->ram[0xAF] = (uint8_t)(end >> 8);
    m->ram[0x90] = 0x40;
    c->x = (uint8_t)end;
    c->y = (uint8_t)(end >> 8);
    c->a = 0;
    c->c = 0;
    rts(m);
    return true;
}

static bool serial_trap(c64_t *m, int which);

bool c64_trap(c64_t *m, uint16_t pc)
{
    if (m->c128) {
        if (!m->trap128 || ((m->mmu[0] >> 4) & 3) != 0) return false;   /* the KERNAL not in the map */
        c64_cpu_t *c = &m->cpu;
        if (pc == 0xFFD5) {
            /* LOAD */
            m->ram[0xC3] = c->x;
            m->ram[0xC4] = c->y;
            if (fast_load(m)) return true;
            c->pc = (uint16_t)(m->kernal128_orig[0x3FD6] | (m->kernal128_orig[0x3FD7] << 8));
            return true;
        }
        for (int i = 0; i < 8; i++)
            if (m->trap128_ser[i] && m->trap128_ser[i] == pc) return serial_trap(m, i);
        return false;
    }
    if (!m->traps || pc < 0xE000 || m->rmap[pc >> 8] != m->kernal + (pc & 0xFF00) - 0xE000) return false;
    int which = -1;
    if (m->trap_jt) {
        if (pc == 0xFFD5) which = T_LOAD_JT;
    } else {
        for (int i = 0; i < T_N; i++)
            if (TRAPS[i].addr == pc) which = i;
    }
    if (which < 0) return false;
    c64_cpu_t *c = &m->cpu;
    if (which == T_LOAD_JT) {
        /* LOAD with the KERNAL's registers: A verify, X/Y the address */
        m->ram[0xC3] = c->x;
        m->ram[0xC4] = c->y;
        if (fast_load(m)) return true;
        c->pc = (uint16_t)(m->kernal_orig[0x1FD6] | (m->kernal_orig[0x1FD7] << 8));
        return true;
    }
    if (which == T_LOAD) {
        if (fast_load(m)) return true;
        /* not ours: what the KERNAL had there, STA $93 */
        m->ram[0x93] = c->a;
        c->pc = (uint16_t)(pc + 2);
        return true;
    }
    return serial_trap(m, which);
}

/* TALK .. UNLSN, for the virtual drive: then back to the caller. */
static bool serial_trap(c64_t *m, int which)
{
    c64_cpu_t *c = &m->cpu;
    switch (which) {
    case T_TALK:
    case T_LISTEN:
        if (c->a == 8) {
            if (which == T_TALK) m->vd_talk = 1;
            else m->vd_listen = 1;
            m->vd_sa = 0xFF;
        } else {
            st_set(m, 0x80);                        /* DEVICE NOT PRESENT */
        }
        break;
    case T_SECOND: {
        uint8_t sa = c->a;
        if (m->vd_listen) {
            m->vd_sa = sa;
            if ((sa & 0xF0) == 0xE0) close_channel(m, sa & 15);
            else if ((sa & 0xF0) == 0xF0) m->vd_cmd_len = 0;    /* a name follows */
        }
        m->ram[0x95] = sa;
        break;
    }
    case T_TKSA:
        if (m->vd_talk) m->vd_sa = c->a;
        break;
    case T_CIOUT:
        if (m->vd_listen) {
            uint8_t sa = m->vd_sa;
            if ((sa & 0xF0) == 0xF0 || (sa & 0x0F) == 15) {
                if (m->vd_cmd_len < 63) m->vd_cmd[m->vd_cmd_len++] = c->a;
            } else if ((sa & 0xF0) == 0x60) {
                c64_vchan_t *ch = &m->vch[sa & 15];
                if (ch->open && ch->block) {
                    if (ch->pos < 256) ch->buf[ch->pos++] = c->a;
                } else if (ch->open && ch->write) {
                    if (ch->len >= ch->cap) {
                        uint8_t *nb = c64_alloc(ch->cap * 2);
                        if (nb) {
                            memcpy(nb, ch->buf, ch->len);
                            free(ch->buf);
                            ch->buf = nb;
                            ch->cap *= 2;
                        }
                    }
                    if (ch->len < ch->cap) ch->buf[ch->len++] = c->a;
                }
            }
        } else {
            st_set(m, 0x80);
        }
        break;
    case T_ACPTR: {
        uint8_t v = 0x0D;
        if (m->vd_talk) {
            int ch = m->vd_sa & 15;
            if (ch == 15) {
                int len = (int)strlen(m->vd_status);
                v = (uint8_t)m->vd_status[m->vd_status_pos];
                if (++m->vd_status_pos >= len) {
                    st_set(m, 0x40);
                    set_status(m, 0, " OK", 0, 0);
                }
            } else {
                c64_vchan_t *cc = &m->vch[ch];
                if (cc->open && !cc->write && cc->pos < cc->len) {
                    v = cc->buf[cc->pos++];
                    if (cc->pos >= cc->len) st_set(m, 0x40);
                } else {
                    st_set(m, 0x42);
                }
            }
        } else {
            st_set(m, 0x02);
        }
        c->a = v;
        c->n = (v & 0x80) != 0;
        c->z = v == 0;
        break;
    }
    case T_UNTLK:
        m->vd_talk = 0;
        break;
    case T_UNLSN:
        if (m->vd_listen) {
            uint8_t sa = m->vd_sa;
            if ((sa & 0xF0) == 0xF0) {
                int ch = sa & 15;
                if (ch == 15) {
                    run_command(m);
                } else {
                    uint8_t nm[64];
                    int nl = m->vd_cmd_len;
                    memcpy(nm, m->vd_cmd, (size_t)nl);
                    m->vd_cmd_len = 0;
                    open_channel(m, ch, nm, nl);
                }
            } else if ((sa & 0x0F) == 15 && m->vd_cmd_len) {
                run_command(m);
            }
        }
        m->vd_listen = 0;
        break;
    }
    c->c = 0;
    rts(m);
    return true;
}
