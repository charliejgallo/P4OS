/*
 * P4OS - ZX Spectrum: snapshots, and the app's own saved state.
 *
 *   .sna   27 bytes of registers and the 48K of RAM; the 128K's adds PC,
 *          port 0x7FFD and the other five banks. The 48K's PC is on the
 *          stack (the snapshot was taken inside an interrupt), so it is
 *          popped, as RETN would.
 *   .z80   version 1 (48K, maybe compressed: ED ED count byte) and
 *          versions 2 and 3 (a longer header saying the machine, then
 *          each 16K page on its own, compressed or not).
 *
 * The saved state is the machine as it is, in the app's own format:
 * its header and registers, then the 128K of RAM. Read back only by the
 * same model (the header says which).
 */
#include "zx_snap.h"

#include <string.h>

static inline uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

/* ---------------------------------------------------------------------------
 * .z80
 * ------------------------------------------------------------------------ */

static int z80_model(const uint8_t *d, size_t n)
{
    if (n < 30) return -1;
    if (le16(d + 6) != 0) return ZX_48K;                /* version 1 */
    if (n < 34) return -1;
    uint16_t ext = le16(d + 30);
    if (n < 32u + ext) return -1;
    uint8_t hw = d[34];
    bool mod = ext >= 6 && (d[37] & 0x80);
    if (ext == 23) {                                    /* version 2 */
        if (hw <= 2) return ZX_48K;
        if (hw == 3 || hw == 4) return mod ? ZX_PLUS2 : ZX_128K;
        return -1;
    }
    switch (hw) {
    case 0: case 1: case 2: case 3: return ZX_48K;
    case 4: case 5: case 6: return mod ? ZX_PLUS2 : ZX_128K;
    case 7: case 8: return mod ? ZX_PLUS2A : ZX_PLUS3;
    case 12: return ZX_PLUS2;
    case 13: return ZX_PLUS2A;
    default: return -1;
    }
}

/* ED ED nn bb: nn times bb; returns the bytes read from 'src' */
static size_t z80_unpack(const uint8_t *src, size_t n, uint8_t *dst, size_t want, bool v1)
{
    size_t i = 0, o = 0;
    while (i < n && o < want) {
        if (v1 && i + 3 < n && src[i] == 0 && src[i + 1] == 0xED && src[i + 2] == 0xED && src[i + 3] == 0) break;
        if (i + 3 < n && src[i] == 0xED && src[i + 1] == 0xED) {
            uint8_t cnt = src[i + 2], b = src[i + 3];
            for (int k = 0; k < cnt && o < want; k++) dst[o++] = b;
            i += 4;
        } else {
            dst[o++] = src[i++];
        }
    }
    return i;
}

static void regs_common(zx_mach_t *m, const uint8_t *d)
{
    zx_cpu_t *c = &m->cpu;
    c->af.b.h = d[0];
    c->af.b.l = d[1];
    c->bc.w = le16(d + 2);
    c->hl.w = le16(d + 4);
    c->sp.w = le16(d + 8);
    c->i = d[10];
    uint8_t f12 = d[12] == 0xFF ? 1 : d[12];
    c->r = d[11] & 0x7F;
    c->r7 = (uint8_t)((f12 & 1) << 7);
    m->border = (f12 >> 1) & 7;
    m->port_fe = m->border;
    c->de.w = le16(d + 13);
    c->bc_.w = le16(d + 15);
    c->de_.w = le16(d + 17);
    c->hl_.w = le16(d + 19);
    c->af_.b.h = d[21];
    c->af_.b.l = d[22];
    c->iy.w = le16(d + 23);
    c->ix.w = le16(d + 25);
    c->iff1 = d[27] ? 1 : 0;
    c->iff2 = d[28] ? 1 : 0;
    c->im = d[29] & 3;
    m->issue2 = (d[29] & 4) != 0;
}

static bool z80_load(zx_mach_t *m, const uint8_t *d, size_t n)
{
    regs_common(m, d);
    zx_cpu_t *c = &m->cpu;
    if (le16(d + 6) != 0) {
        c->pc.w = le16(d + 6);
        uint8_t f12 = d[12] == 0xFF ? 1 : d[12];
        static const int BANK[3] = { 5, 2, 0 };
        if (f12 & 0x20) {
            /* compressed, all 48K in one stream: unpack into the three banks */
            const uint8_t *src = d + 30;
            size_t left = n - 30;
            for (int b = 0; b < 3; b++) {
                size_t used = z80_unpack(src, left, m->ram + BANK[b] * 16384, 16384, true);
                src += used;
                left -= used;
            }
        } else {
            if (n < 30 + 49152) return false;
            for (int b = 0; b < 3; b++) memcpy(m->ram + BANK[b] * 16384, d + 30 + b * 16384, 16384);
        }
        zx_mach_page(m);
        return true;
    }
    uint16_t ext = le16(d + 30);
    c->pc.w = le16(d + 32);
    if (m->model != ZX_48K) {
        m->p7ffd = d[35];
        m->paging_locked = (d[35] & 0x20) != 0;
        if (m->model >= ZX_PLUS2A && ext >= 55) m->p1ffd = d[86];
        for (int r = 0; r < 16; r++) zx_ay_write(&m->ay, (uint8_t)r, d[39 + r]);
        m->ay.sel = d[38] & 15;
    }
    size_t off = 32u + ext;
    while (off + 3 <= n) {
        uint16_t len = le16(d + off);
        uint8_t page = d[off + 2];
        off += 3;
        int bnk = -1;
        if (m->model == ZX_48K) {
            if (page == 4) bnk = 2;
            else if (page == 5) bnk = 0;
            else if (page == 8) bnk = 5;
        } else if (page >= 3 && page <= 10) {
            bnk = page - 3;
        }
        size_t take = len == 0xFFFF ? 16384 : len;
        if (off + take > n) take = n - off;
        if (bnk >= 0) {
            if (len == 0xFFFF) memcpy(m->ram + bnk * 16384, d + off, take);
            else z80_unpack(d + off, take, m->ram + bnk * 16384, 16384, false);
        }
        off += take;
    }
    zx_mach_page(m);
    return true;
}

/* ---------------------------------------------------------------------------
 * .sna
 * ------------------------------------------------------------------------ */

static int sna_model(size_t n)
{
    if (n == 49179) return ZX_48K;
    if (n == 131103 || n == 147487) return ZX_128K;
    return -1;
}

static bool sna_load(zx_mach_t *m, const uint8_t *d, size_t n)
{
    zx_cpu_t *c = &m->cpu;
    c->i = d[0];
    c->hl_.w = le16(d + 1);
    c->de_.w = le16(d + 3);
    c->bc_.w = le16(d + 5);
    c->af_.w = le16(d + 7);
    c->hl.w = le16(d + 9);
    c->de.w = le16(d + 11);
    c->bc.w = le16(d + 13);
    c->iy.w = le16(d + 15);
    c->ix.w = le16(d + 17);
    c->iff1 = c->iff2 = (d[19] & 4) ? 1 : 0;
    c->r = d[20] & 0x7F;
    c->r7 = d[20] & 0x80;
    c->af.w = le16(d + 21);
    c->sp.w = le16(d + 23);
    c->im = d[25] & 3;
    m->border = d[26] & 7;
    m->port_fe = m->border;
    const uint8_t *ram = d + 27;
    if (m->model == ZX_48K) {
        memcpy(m->ram + 5 * 16384, ram, 16384);
        memcpy(m->ram + 2 * 16384, ram + 16384, 16384);
        memcpy(m->ram + 0 * 16384, ram + 32768, 16384);
        zx_mach_page(m);
        /* PC from the stack */
        uint16_t sp = c->sp.w;
        uint8_t lo = m->rd[sp >> 14][sp & 0x3FFF];
        sp++;
        uint8_t hi = m->rd[sp >> 14][sp & 0x3FFF];
        sp++;
        c->sp.w = sp;
        c->pc.w = (uint16_t)(lo | hi << 8);
        return true;
    }
    if (n < 49179 + 4) return false;
    const uint8_t *x = d + 49179;
    c->pc.w = le16(x);
    m->p7ffd = x[2];
    m->paging_locked = (x[2] & 0x20) != 0;
    int paged = x[2] & 7;
    memcpy(m->ram + 5 * 16384, ram, 16384);
    memcpy(m->ram + 2 * 16384, ram + 16384, 16384);
    memcpy(m->ram + paged * 16384, ram + 32768, 16384);
    const uint8_t *rest = x + 4;
    for (int b = 0; b < 8; b++) {
        if (b == 5 || b == 2 || b == paged) continue;
        if ((size_t)(rest - d) + 16384 > n) break;
        memcpy(m->ram + b * 16384, rest, 16384);
        rest += 16384;
    }
    zx_mach_page(m);
    return true;
}

int zx_snap_model(const uint8_t *d, size_t n, bool sna)
{
    return sna ? sna_model(n) : z80_model(d, n);
}

bool zx_snap_load(zx_mach_t *m, const uint8_t *d, size_t n, bool sna)
{
    if (sna ? n < 49179 : n < 30) return false;
    bool ok = sna ? sna_load(m, d, n) : z80_load(m, d, n);
    if (ok) {
        m->cpu.halted = 0;
        m->cpu.ei = 0;
        zx_mach_out(m, 0x00FE, m->port_fe);
        m->screen_dirty = true;
    }
    return ok;
}

/* ---------------------------------------------------------------------------
 * The saved state
 * ------------------------------------------------------------------------ */

#define ST_MAGIC   0x5A583450u          /* "P4XZ" */
#define ST_VERSION 2

typedef struct {
    uint32_t  magic, version, model, size;
    zx_cpu_t  cpu;
    uint32_t  t;
    uint8_t   p7ffd, p1ffd, locked, border, port_fe, issue2, flash, pad;
    zx_ay_t   ay;
    int32_t   tape_block;
} st_head_t;

size_t zx_state_size(void)
{
    return sizeof(st_head_t) + 8 * 16384;
}

size_t zx_state_save(const zx_mach_t *m, int tape_block, uint8_t *out)
{
    st_head_t h;
    memset(&h, 0, sizeof h);
    h.magic = ST_MAGIC;
    h.version = ST_VERSION;
    h.model = m->model;
    h.size = (uint32_t)zx_state_size();
    h.cpu = m->cpu;
    h.t = m->t;
    h.p7ffd = m->p7ffd;
    h.p1ffd = m->p1ffd;
    h.locked = m->paging_locked;
    h.border = m->border;
    h.port_fe = m->port_fe;
    h.issue2 = m->issue2;
    h.flash = m->flash;
    h.ay = m->ay;
    h.tape_block = tape_block;
    memcpy(out, &h, sizeof h);
    memcpy(out + sizeof h, m->ram, 8 * 16384);
    return zx_state_size();
}

int zx_state_model(const uint8_t *in, size_t n)
{
    if (n < sizeof(st_head_t)) return -1;
    st_head_t h;
    memcpy(&h, in, sizeof h);
    if (h.magic != ST_MAGIC || h.version != ST_VERSION || h.size != zx_state_size() || n < h.size) return -1;
    return h.model < ZX_MODEL_N ? (int)h.model : -1;
}

bool zx_state_load(zx_mach_t *m, const uint8_t *in, size_t n, int *tape_block)
{
    if (zx_state_model(in, n) != (int)m->model) return false;
    st_head_t h;
    memcpy(&h, in, sizeof h);
    m->cpu = h.cpu;
    m->t = h.t < m->frame_t ? h.t : 0;
    m->p7ffd = h.p7ffd;
    m->p1ffd = h.p1ffd;
    m->paging_locked = h.locked != 0;
    m->issue2 = h.issue2 != 0;
    m->flash = h.flash;
    m->ay = h.ay;
    memcpy(m->ram, in + sizeof h, 8 * 16384);
    zx_mach_page(m);
    m->border = h.border;
    m->port_fe = (uint8_t)(h.port_fe ^ 0x18);
    zx_mach_out(m, 0x00FE, h.port_fe);
    if (tape_block) *tape_block = h.tape_block;
    m->screen_dirty = true;
    return true;
}

/* ---------------------------------------------------------------------------
 * The snapshot's screen, for the list: bank 5's first 6912 bytes, or bank
 * 7's when the snapshot shows the 128K's second screen
 * ------------------------------------------------------------------------ */

bool zx_snap_screen(const uint8_t *d, size_t n, bool sna, uint8_t *out)
{
    if (sna) {
        if (n < 27 + 6912) return false;
        memcpy(out, d + 27, 6912);
        return true;
    }
    if (n < 30) return false;
    if (le16(d + 6) != 0) {                             /* version 1: 48K from 0x4000 */
        if (d[12] != 0xFF && (d[12] & 0x20)) z80_unpack(d + 30, n - 30, out, 6912, true);
        else if (n >= 30 + 6912) memcpy(out, d + 30, 6912);
        else return false;
        return true;
    }
    uint16_t ext = le16(d + 30);
    int model = z80_model(d, n);
    if (model < 0) return false;
    int want = 8;                                       /* bank 5, on both */
    if (model != ZX_48K && (d[35] & 8)) want = 10;      /* bank 7 */
    size_t off = 32u + ext;
    while (off + 3 <= n) {
        uint16_t len = le16(d + off);
        uint8_t page = d[off + 2];
        off += 3;
        size_t take = len == 0xFFFF ? 16384 : len;
        if (off + take > n) take = n - off;
        if (page == want) {
            if (len == 0xFFFF) {
                if (take < 6912) return false;
                memcpy(out, d + off, 6912);
            } else {
                z80_unpack(d + off, take, out, 6912, false);
            }
            return true;
        }
        off += take;
    }
    return false;
}
