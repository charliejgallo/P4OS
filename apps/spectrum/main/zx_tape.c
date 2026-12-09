/*
 * P4OS - ZX Spectrum: the tape.
 *
 * A .tap (blocks of bytes, each with its length) or a .tzx (the format
 * that also keeps turbo loaders, pure tones, pulse sequences, direct
 * recordings, the generalized data of the newer dumps, pauses, loops and
 * jumps) becomes what a cassette player puts on the EAR input: edges at
 * T-states. The machine asks for them up to the moment it reads the port
 * (zx_tape_advance), so the loaders see every edge where it belongs.
 *
 * Two ways to load:
 *
 *   fast   the ROM's LD-BYTES (0x0556) is trapped at 0x056B, where the
 *          flag and the load/verify choice already sit in AF': a standard
 *          block is copied straight to memory, the registers left as the
 *          ROM leaves them, and the CPU sent to the ROM's own RET. A block
 *          that is not standard (a turbo loader's) plays instead, and the
 *          app runs the machine as fast as it can while it does;
 *   real   the tape plays from the first LD-BYTES on, at its speed, and
 *          is heard (the 48K's speaker carried the EAR input too).
 *
 * The app also starts the tape when a program polls the EAR as loaders
 * do, and stops it when nobody listens any more (zx_run.c).
 */
#pragma GCC optimize("O2")

#include "zx_tape.h"

#include <stdlib.h>
#include <string.h>

enum {
    ST_BLOCK = 0, ST_PILOT, ST_SYNC1, ST_SYNC2, ST_DATA, ST_PULSES, ST_DIRECT,
    ST_GPILOT, ST_GDATA, ST_PAUSE, ST_PAUSE2, ST_NEXT, ST_END,
};

struct zx_tape {
    uint8_t  *data;
    size_t    len;
    bool      tzx;
    uint32_t *blk;              /* each block's offset: its id (TZX) or its length (TAP) */
    int       nblk;
    int       cur;
    bool      playing;
    uint8_t   level;
    int32_t   edge_t;           /* when the pending change happens (this frame's T) */
    int8_t    pend;             /* what it is: -1 a toggle, 0/1 the level */
    int       state;

    /* the block being played */
    uint32_t  pilot_len, pilot_left, sync1, sync2, zero, one;
    const uint8_t *bytes;
    uint32_t  nbytes, byte_i;
    uint8_t   last_bits, bit_i, half;
    uint32_t  pause_ms;
    const uint8_t *pulses;
    uint32_t  npulses, pulse_i;
    uint32_t  direct_t;

    /* generalized data (0x19) */
    const uint8_t *g_pdef, *g_pstream, *g_ddef, *g_dstream;
    uint32_t  g_totp, g_totd, g_i, g_rep;
    uint8_t   g_npp, g_npd, g_asp, g_nb, g_pulse;
    uint16_t  g_sym;
    uint32_t  g_sym_i;

    int       loop_start, loop_left;
    bool      is48;
    uint32_t  ms;               /* T-states a millisecond */
};

static inline uint32_t le16(const uint8_t *p) { return (uint32_t)(p[0] | p[1] << 8); }
static inline uint32_t le24(const uint8_t *p) { return (uint32_t)(p[0] | p[1] << 8 | p[2] << 16); }
static inline uint32_t le32(const uint8_t *p) { return le24(p) | (uint32_t)p[3] << 24; }

/* the length of a TZX block's body (after its id), 0 if it runs past the end */
static uint32_t tzx_body(const uint8_t *p, size_t left)
{
    uint8_t id = p[0];
    const uint8_t *b = p + 1;
    size_t have = left - 1;
#define NEED(n) do { if (have < (size_t)(n)) return 0; } while (0)
    switch (id) {
    case 0x10: NEED(4); return 4 + le16(b + 2);
    case 0x11: NEED(0x12); return 0x12 + le24(b + 0x0F);
    case 0x12: return 4;
    case 0x13: NEED(1); return 1 + b[0] * 2u;
    case 0x14: NEED(0x0A); return 0x0A + le24(b + 7);
    case 0x15: NEED(8); return 8 + le24(b + 5);
    case 0x20: case 0x23: case 0x24: return 2;
    case 0x21: case 0x30: NEED(1); return 1 + b[0];
    case 0x22: case 0x25: case 0x27: return 0;
    case 0x26: NEED(2); return 2 + le16(b) * 2;
    case 0x28: case 0x32: NEED(2); return 2 + le16(b);
    case 0x2A: return 4;
    case 0x2B: return 5;
    case 0x31: NEED(2); return 2 + b[1];
    case 0x33: NEED(1); return 1 + b[0] * 3u;
    case 0x34: return 8;
    case 0x35: NEED(0x14); return 0x14 + le32(b + 0x10);
    case 0x40: NEED(4); return 4 + le24(b + 1);
    case 0x5A: return 9;
    default: NEED(4); return 4 + le32(b);           /* 0x16-0x19 and newer: a length first */
    }
#undef NEED
}

zx_tape_t *zx_tape_load(uint8_t *data, size_t len, bool tzx)
{
    zx_tape_t *tp = calloc(1, sizeof *tp);
    if (!tp) return NULL;
    tp->data = data;
    tp->len = len;
    tp->tzx = tzx;
    tp->ms = 3500;
    int cap = 64;
    tp->blk = malloc(cap * sizeof(uint32_t));
    size_t off = 0;
    if (tzx) {
        if (len < 10 || memcmp(data, "ZXTape!\x1A", 8) != 0) goto bad;
        off = 10;
    }
    while (tp->blk && off < len) {
        uint32_t size;
        if (tzx) {
            uint32_t body = tzx_body(data + off, len - off);
            size = 1 + body;
            if (off + size > len) break;
        } else {
            if (off + 2 > len) break;
            size = 2 + le16(data + off);
            if (off + size > len) size = (uint32_t)(len - off);
        }
        if (tp->nblk == cap) {
            cap *= 2;
            uint32_t *nb = realloc(tp->blk, cap * sizeof(uint32_t));
            if (!nb) break;
            tp->blk = nb;
        }
        tp->blk[tp->nblk++] = (uint32_t)off;
        off += size;
        if (size == 0) break;
    }
    if (!tp->blk || !tp->nblk) goto bad;
    tp->state = ST_BLOCK;
    return tp;
bad:
    free(tp->blk);
    free(tp);
    return NULL;
}

void zx_tape_free(zx_tape_t *tp)
{
    if (!tp) return;
    free(tp->blk);
    free(tp->data);
    free(tp);
}

/* ---------------------------------------------------------------------------
 * The pulses
 * ------------------------------------------------------------------------ */

static void data_setup(zx_tape_t *tp, const uint8_t *bytes, uint32_t n, uint8_t last_bits)
{
    tp->bytes = bytes;
    tp->nbytes = n;
    tp->byte_i = 0;
    tp->bit_i = 0;
    tp->half = 0;
    tp->last_bits = last_bits ? last_bits : 8;
}

static void rom_timing(zx_tape_t *tp, const uint8_t *bytes, uint32_t n)
{
    tp->pilot_len = 2168;
    tp->pilot_left = n && bytes[0] < 128 ? 8063 : 3223;
    tp->sync1 = 667;
    tp->sync2 = 735;
    tp->zero = 855;
    tp->one = 1710;
    data_setup(tp, bytes, n, 8);
}

/* sets up the block 'cur' and its first state; false: it makes no pulses
 * (information, control), and tp->cur has moved on */
static bool block_start(zx_tape_t *tp)
{
    const uint8_t *p = tp->data + tp->blk[tp->cur];
    if (!tp->tzx) {
        uint32_t n = le16(p);
        if (tp->blk[tp->cur] + 2 + n > tp->len) n = (uint32_t)(tp->len - tp->blk[tp->cur] - 2);
        rom_timing(tp, p + 2, n);
        tp->pause_ms = 1000;
        tp->state = ST_PILOT;
        return true;
    }
    const uint8_t *b = p + 1;
    switch (p[0]) {
    case 0x10:
        rom_timing(tp, b + 4, le16(b + 2));
        tp->pause_ms = le16(b);
        tp->state = ST_PILOT;
        return true;
    case 0x11:
        tp->pilot_len = le16(b);
        tp->sync1 = le16(b + 2);
        tp->sync2 = le16(b + 4);
        tp->zero = le16(b + 6);
        tp->one = le16(b + 8);
        tp->pilot_left = le16(b + 10);
        data_setup(tp, b + 0x12, le24(b + 0x0F), b[12]);
        tp->pause_ms = le16(b + 13);
        tp->state = tp->pilot_left ? ST_PILOT : ST_SYNC1;
        return true;
    case 0x12:
        tp->pilot_len = le16(b);
        tp->pilot_left = le16(b + 2);
        tp->nbytes = 0;
        tp->sync1 = tp->sync2 = 0;
        tp->pause_ms = 0;
        tp->state = ST_PILOT;
        return tp->pilot_left > 0;
    case 0x13:
        tp->pulses = b + 1;
        tp->npulses = b[0];
        tp->pulse_i = 0;
        tp->pause_ms = 0;
        tp->state = ST_PULSES;
        return tp->npulses > 0;
    case 0x14:
        tp->zero = le16(b);
        tp->one = le16(b + 2);
        data_setup(tp, b + 0x0A, le24(b + 7), b[4]);
        tp->pause_ms = le16(b + 5);
        tp->state = ST_DATA;
        return true;
    case 0x15:
        tp->direct_t = le16(b);
        data_setup(tp, b + 8, le24(b + 5), b[4]);
        tp->pause_ms = le16(b + 2);
        tp->state = ST_DIRECT;
        return true;
    case 0x19: {
        uint32_t blen = le32(b);
        const uint8_t *g = b + 4, *end = b + 4 + blen;
        tp->pause_ms = le16(g);
        tp->g_totp = le32(g + 2);
        tp->g_npp = g[6];
        tp->g_asp = g[7];
        tp->g_totd = le32(g + 8);
        tp->g_npd = g[12];
        uint32_t asp = g[7] ? g[7] : 256, asd = g[13] ? g[13] : 256;
        const uint8_t *q = g + 14;
        tp->g_pdef = q;
        q += tp->g_totp ? asp * (1 + 2u * tp->g_npp) : 0;
        tp->g_pstream = q;
        q += tp->g_totp * 3;
        tp->g_ddef = q;
        q += tp->g_totd ? asd * (1 + 2u * tp->g_npd) : 0;
        tp->g_dstream = q;
        uint8_t nb = 0;
        while ((1u << nb) < asd) nb++;
        tp->g_nb = nb ? nb : 1;
        if (q > end) break;
        tp->g_i = 0;
        tp->g_rep = 0;
        tp->g_pulse = 0;
        tp->g_sym_i = 0;
        tp->state = tp->g_totp ? ST_GPILOT : ST_GDATA;
        return true;
    }
    case 0x20:
        if (le16(b) == 0) {
            tp->playing = false;            /* "stop the tape" */
            tp->cur++;
            return false;
        }
        tp->pause_ms = le16(b);
        tp->state = ST_PAUSE;
        return true;
    case 0x23: {
        int16_t rel = (int16_t)le16(b);
        tp->cur += rel ? rel : 1;
        return false;
    }
    case 0x24:
        tp->loop_start = tp->cur + 1;
        tp->loop_left = (int)le16(b);
        break;
    case 0x25:
        if (--tp->loop_left > 0) {
            tp->cur = tp->loop_start;
            return false;
        }
        break;
    case 0x2A:
        if (tp->is48) {
            tp->playing = false;
            tp->cur++;
            return false;
        }
        break;
    case 0x2B:
        tp->level = b[4] & 1;
        break;
    default:
        break;
    }
    tp->cur++;
    return false;
}

/* the next change: after *dur T-states, the level toggles (-1) or is set
 * (0/1). false: the tape has nothing more to play (or stopped itself). */
static bool next_pulse(zx_tape_t *tp, uint32_t *dur, int8_t *lvl)
{
    for (int guard = 0; guard < 4096; guard++) {
        switch (tp->state) {
        case ST_BLOCK:
            if (tp->cur < 0) tp->cur = 0;
            if (tp->cur >= tp->nblk) {
                tp->state = ST_END;
                return false;
            }
            if (!block_start(tp)) {
                if (!tp->playing) return false;
                continue;
            }
            continue;
        case ST_PILOT:
            if (!tp->pilot_left) {
                tp->state = tp->sync1 ? ST_SYNC1 : tp->nbytes ? ST_DATA : ST_PAUSE;
                continue;
            }
            tp->pilot_left--;
            *dur = tp->pilot_len;
            *lvl = -1;
            return true;
        case ST_SYNC1:
            tp->state = ST_SYNC2;
            *dur = tp->sync1;
            *lvl = -1;
            return true;
        case ST_SYNC2:
            tp->state = tp->nbytes ? ST_DATA : ST_PAUSE;
            *dur = tp->sync2;
            *lvl = -1;
            return true;
        case ST_DATA: {
            if (tp->byte_i >= tp->nbytes) {
                tp->state = ST_PAUSE;
                continue;
            }
            uint8_t bit = (tp->bytes[tp->byte_i] >> (7 - tp->bit_i)) & 1;
            *dur = bit ? tp->one : tp->zero;
            *lvl = -1;
            if (++tp->half == 2) {
                tp->half = 0;
                bool last = tp->byte_i == tp->nbytes - 1;
                if (++tp->bit_i >= (last ? tp->last_bits : 8)) {
                    tp->bit_i = 0;
                    tp->byte_i++;
                }
            }
            return true;
        }
        case ST_PULSES:
            if (tp->pulse_i >= tp->npulses) {
                tp->state = ST_NEXT;
                continue;
            }
            *dur = le16(tp->pulses + 2 * tp->pulse_i++);
            *lvl = -1;
            return true;
        case ST_DIRECT: {
            if (tp->byte_i >= tp->nbytes) {
                tp->state = ST_PAUSE;
                continue;
            }
            uint8_t bit = (tp->bytes[tp->byte_i] >> (7 - tp->bit_i)) & 1;
            bool last = tp->byte_i == tp->nbytes - 1;
            if (++tp->bit_i >= (last ? tp->last_bits : 8)) {
                tp->bit_i = 0;
                tp->byte_i++;
            }
            *dur = tp->direct_t;
            *lvl = (int8_t)bit;
            return true;
        }
        case ST_GPILOT: case ST_GDATA: {
            bool pilot = tp->state == ST_GPILOT;
            const uint8_t *def;
            uint8_t np = pilot ? tp->g_npp : tp->g_npd;
            if (tp->g_pulse == 0) {
                /* a new symbol: which, and its first edge */
                if (pilot) {
                    if (tp->g_i >= tp->g_totp) {
                        tp->state = ST_GDATA;
                        tp->g_i = 0;
                        continue;
                    }
                    const uint8_t *e = tp->g_pstream + tp->g_i * 3;
                    tp->g_sym = e[0];
                    if (++tp->g_rep >= le16(e + 1)) {
                        tp->g_rep = 0;
                        tp->g_i++;
                    }
                } else {
                    if (tp->g_i >= tp->g_totd) {
                        tp->state = ST_PAUSE;
                        continue;
                    }
                    uint32_t bitpos = tp->g_i * tp->g_nb;
                    uint16_t s = 0;
                    for (int k = 0; k < tp->g_nb; k++, bitpos++)
                        s = (uint16_t)(s << 1 | ((tp->g_dstream[bitpos >> 3] >> (7 - (bitpos & 7))) & 1));
                    tp->g_sym = s;
                    tp->g_i++;
                }
                def = (pilot ? tp->g_pdef : tp->g_ddef) + tp->g_sym * (1 + 2u * np);
                uint8_t fl = def[0] & 3;
                tp->g_pulse = 1;
                uint32_t d = np ? le16(def + 1) : 0;
                if (!d) {
                    tp->g_pulse = 0;
                    continue;
                }
                *dur = d;
                *lvl = fl == 0 ? -1 : fl == 1 ? (int8_t)tp->level : fl == 2 ? 0 : 1;
                if (fl == 1) *lvl = (int8_t)tp->level;
                return true;
            }
            def = (pilot ? tp->g_pdef : tp->g_ddef) + tp->g_sym * (1 + 2u * np);
            if (tp->g_pulse >= np || !le16(def + 1 + 2 * tp->g_pulse)) {
                tp->g_pulse = 0;
                continue;
            }
            *dur = le16(def + 1 + 2 * tp->g_pulse);
            tp->g_pulse++;
            *lvl = -1;
            return true;
        }
        case ST_PAUSE:
            if (!tp->pause_ms) {
                tp->state = ST_NEXT;
                continue;
            }
            /* a millisecond more of the level, then low for the rest */
            tp->state = ST_PAUSE2;
            *dur = tp->ms;
            *lvl = 0;
            return true;
        case ST_PAUSE2:
            tp->state = ST_NEXT;
            *dur = tp->ms * (tp->pause_ms > 1 ? tp->pause_ms - 1 : 1);
            *lvl = 0;
            return true;
        case ST_NEXT:
            tp->cur++;
            tp->state = ST_BLOCK;
            continue;
        default:
            return false;
        }
    }
    return false;
}

static void schedule(zx_tape_t *tp, int32_t from)
{
    uint32_t dur = 0;
    int8_t lvl = -1;
    if (!next_pulse(tp, &dur, &lvl)) {
        tp->playing = false;
        return;
    }
    tp->edge_t = from + (int32_t)dur;
    tp->pend = lvl;
}

void zx_tape_advance(zx_mach_t *m, uint32_t t)
{
    zx_tape_t *tp = m->tape;
    while (tp->playing && (int32_t)t - tp->edge_t >= 0) {
        if (m->tape_sound) zx_snd_run(m, (uint32_t)(tp->edge_t > 0 ? tp->edge_t : 0));
        tp->level = tp->pend < 0 ? tp->level ^ 1 : (uint8_t)tp->pend;
        if (m->tape_sound) zx_beep_update(m);
        schedule(tp, tp->edge_t);
    }
}

void zx_tape_frame_end(zx_mach_t *m)
{
    zx_tape_t *tp = m->tape;
    if (tp->playing) tp->edge_t -= (int32_t)m->frame_t;
}

bool zx_tape_playing(const zx_tape_t *tp) { return tp && tp->playing; }
uint8_t zx_tape_level(const zx_tape_t *tp) { return tp->level; }

void zx_tape_play(zx_mach_t *m, bool on)
{
    zx_tape_t *tp = m->tape;
    if (!tp || on == tp->playing) return;
    if (!on) {
        tp->playing = false;
        return;
    }
    if (tp->state == ST_END || tp->cur >= tp->nblk) return;
    tp->ms = m->clock / 1000;
    tp->is48 = m->model == ZX_48K;
    tp->playing = true;
    schedule(tp, (int32_t)m->t);
}

void zx_tape_rewind(zx_tape_t *tp)
{
    if (!tp) return;
    tp->playing = false;
    tp->cur = 0;
    tp->state = ST_BLOCK;
    tp->level = 0;
}

void zx_tape_seek(zx_tape_t *tp, int block)
{
    if (!tp) return;
    tp->playing = false;
    tp->cur = block < 0 ? 0 : block > tp->nblk ? tp->nblk : block;
    tp->state = tp->cur >= tp->nblk ? ST_END : ST_BLOCK;
}

int  zx_tape_block(const zx_tape_t *tp) { return tp ? tp->cur : 0; }
int  zx_tape_blocks(const zx_tape_t *tp) { return tp ? tp->nblk : 0; }
bool zx_tape_ended(const zx_tape_t *tp) { return !tp || tp->state == ST_END || tp->cur >= tp->nblk; }

/* how far through it is, by bytes: 0..1000 */
int zx_tape_permille(const zx_tape_t *tp)
{
    if (!tp || !tp->len) return 0;
    if (tp->cur >= tp->nblk) return 1000;
    uint32_t off = tp->blk[tp->cur];
    if (tp->state == ST_DATA && tp->bytes) off = (uint32_t)(tp->bytes - tp->data) + tp->byte_i;
    return (int)((uint64_t)off * 1000 / tp->len);
}

/* ---------------------------------------------------------------------------
 * The fast load
 * ------------------------------------------------------------------------ */

/* the block 'cur' as a standard ROM block: its bytes; false if it is not one */
static bool standard_block(zx_tape_t *tp, int i, const uint8_t **bytes, uint32_t *n)
{
    if (i >= tp->nblk) return false;
    const uint8_t *p = tp->data + tp->blk[i];
    if (!tp->tzx) {
        *n = le16(p);
        if (tp->blk[i] + 2 + *n > tp->len) *n = (uint32_t)(tp->len - tp->blk[i] - 2);
        *bytes = p + 2;
        return true;
    }
    if (p[0] == 0x10) {
        *n = le16(p + 3);
        *bytes = p + 5;
        return true;
    }
    return false;
}

/* blocks that make no sound (texts, groups, archive info) are passed by */
static bool silent_block(const zx_tape_t *tp, int i)
{
    if (!tp->tzx || i >= tp->nblk) return false;
    uint8_t id = tp->data[tp->blk[i]];
    return id == 0x21 || id == 0x22 || id == 0x30 || id == 0x31 || id == 0x32 || id == 0x33 || id == 0x35 ||
           id == 0x5A;
}

#define FC 0x01

bool zx_tape_trap(zx_mach_t *m)
{
    zx_tape_t *tp = m->tape;
    /* the 48 BASIC ROM's loader, and the tape not in the middle of a block */
    int basic = m->model == ZX_48K ? 0 : m->model <= ZX_PLUS2 ? 1 : 3;
    if (m->rom_now != basic) return false;
    if (tp->playing || tp->state != ST_BLOCK) {
        return false;
    }
    while (silent_block(tp, tp->cur)) tp->cur++;
    if (tp->cur >= tp->nblk) {
        tp->state = ST_END;
        return false;
    }
    const uint8_t *b;
    uint32_t n;
    if (!m->fast_load || !standard_block(tp, tp->cur, &b, &n)) {
        zx_tape_play(m, true);              /* a turbo block, or the real thing: play it */
        return false;
    }

    zx_cpu_t *c = &m->cpu;
    uint8_t want = c->af_.b.h;
    bool load = (c->af_.b.l & FC) != 0;
    uint16_t de = c->de.w, ix = c->ix.w;
    bool ok = false;
    uint8_t parity = 0, last = 0;
    if (n > 0 && b[0] == want) {
        parity = b[0];
        uint32_t i = 1;
        ok = true;
        while (de && i < n) {
            last = b[i++];
            parity ^= last;
            unsigned s = ix >> 14;
            if (load) {
                if (m->scr[s] && (ix & 0x3FFF) < 0x1B00) m->screen_dirty = true;
                m->wr[s][ix & 0x3FFF] = last;
            } else if (m->rd[s][ix & 0x3FFF] != last) {
                ok = false;
                break;
            }
            ix++;
            de--;
        }
        if (ok) {
            if (de || i >= n) ok = false;           /* the block was short */
            else parity ^= b[i];                    /* the checksum */
        }
        if (ok && parity) ok = false;
    }
    c->ix.w = ix;
    c->de.w = de;
    c->hl.b.h = parity;
    c->hl.b.l = last;
    c->af.b.h = 0;
    c->af.b.l = (uint8_t)((c->af.b.l & ~FC) | (ok ? FC : 0));
    c->pc.w = 0x05E2;                       /* the ROM's RET back to SA/LD-RET */
    m->t += 1000;                           /* it took a moment */
    m->traps++;
    tp->cur++;
    tp->state = ST_BLOCK;
    m->screen_dirty = true;
    /* a block the ROM cannot load comes next: the loader just read will
     * want it played */
    while (silent_block(tp, tp->cur)) tp->cur++;
    const uint8_t *nb;
    uint32_t nn;
    if (tp->cur < tp->nblk && !standard_block(tp, tp->cur, &nb, &nn)) zx_tape_play(m, true);
    return true;
}

/* ---------------------------------------------------------------------------
 * The tape's picture, for the list: the first block of exactly a screen's
 * bytes (6912, with its flag and checksum 6914), as a loading screen is
 * ------------------------------------------------------------------------ */

bool zx_tape_find_screen(const uint8_t *d, size_t n, bool tzx, uint8_t *out)
{
    size_t off = 0;
    if (tzx) {
        if (n < 10 || memcmp(d, "ZXTape!\x1A", 8) != 0) return false;
        off = 10;
    }
    while (off < n) {
        const uint8_t *b = NULL;
        uint32_t len = 0;
        size_t size;
        if (tzx) {
            uint32_t body = tzx_body(d + off, n - off);
            size = 1 + (size_t)body;
            if (d[off] == 0x10 && off + 5 <= n) {
                len = le16(d + off + 3);
                b = d + off + 5;
            } else if (d[off] == 0x11 && off + 0x13 <= n) {
                len = le24(d + off + 0x10);
                b = d + off + 0x13;
            }
        } else {
            if (off + 2 > n) break;
            len = le16(d + off);
            b = d + off + 2;
            size = 2 + (size_t)len;
        }
        if (b && len == 6914 && b + len <= d + n && b[0] == 0xFF) {
            memcpy(out, b + 1, 6912);
            return true;
        }
        if (!size || off + size > n) break;
        off += size;
    }
    return false;
}
