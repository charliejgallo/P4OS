/*
 * STE blitter ($FF8A00-$FF8A3D).
 *
 * A blit's data is done as soon as BUSY is set; its time is charged to the
 * CPU, 4 cycles a bus access the blitter makes. In HOG mode all at once. In
 * the shared mode the blitter and the 68000 take turns on the bus, 64
 * accesses each (Hatari's, measured with tools/blitprobe.py: the 68000's
 * turn ends after 64 of its own accesses, however long it takes for them):
 * BUSY stays set while the time runs, the 68000's turns in between; its
 * write of BUSY (TOS's VDI waits with TAS: NOP: BMI) hands the bus straight
 * back to the blitter.
 *
 *   $00-$1F  halftone RAM, 16 words      $2E  destination X increment
 *   $20      source X increment          $30  destination Y increment
 *   $22      source Y increment          $32  destination address (long)
 *   $24      source address (long)       $36  X count (words per line)
 *   $28-$2C  end masks 1, 2, 3           $38  Y count (lines)
 *   $3A      HOP (halftone op)           $3B  OP (logic op)
 *   $3C      BUSY, HOG, SMUDGE, line number
 *   $3D      FXSR, NFSR, skew
 */
#include <string.h>
#include "m68k.h"
#include "st_internal.h"

#define CTRL_BUSY       0x80
#define CTRL_HOG        0x40
#define CTRL_SMUDGE     0x20
#define SKEW_FXSR       0x80
#define SKEW_NFSR       0x40

#define ACCESS_CYCLES   4
#define TURN_ACCESSES   64          /* shared mode: a turn on the bus, each */

static uint8_t regs[0x40];
static uint32_t s_left;             /* shared mode: the blit's accesses still to come */
static int s_cpu_left;              /* the 68000's accesses left in its turn */
static int s_idle;                  /* line ends since the 68000's last access */
static uint32_t s_fetch;            /* the 68000's last instruction word read */
bool st_debug_blitter;
bool st_blit_generic;                       /* (host/blit_test.c: no fast loops) */

static uint16_t reg16(int off)
{
    return (regs[off] << 8) | regs[off + 1];
}

static void set_reg16(int off, uint16_t v)
{
    regs[off] = v >> 8;
    regs[off + 1] = v;
}

static uint32_t reg_addr(int off)
{
    return (((uint32_t)regs[off + 1] << 16) | (regs[off + 2] << 8) | regs[off + 3]) & 0xFFFFFE;
}

static void set_reg_addr(int off, uint32_t a)
{
    regs[off] = 0;
    regs[off + 1] = a >> 16;
    regs[off + 2] = a >> 8;
    regs[off + 3] = a;
}

/* The blitter is a bus master: plain RAM/ROM access, no protection */
static inline uint16_t bus_read(uint32_t a)
{
    a &= 0xFFFFFE;
    if (a < st.ram_size) {
        return *(const uint16_t *)(st.ram + a);
    }
    return st_peek16(a);
}

static inline void bus_write(uint32_t a, uint16_t v)
{
    a &= 0xFFFFFE;
    if (a < st.ram_size) {
        *(uint16_t *)(st.ram + a) = v;
        video_wrote(a);
    }
}

static inline uint16_t logic_op(int op, uint16_t s, uint16_t d)
{
    switch (op) {
    case 0:  return 0;
    case 1:  return s & d;
    case 2:  return s & ~d;
    case 3:  return s;
    case 4:  return ~s & d;
    case 5:  return d;
    case 6:  return s ^ d;
    case 7:  return s | d;
    case 8:  return ~s & ~d;
    case 9:  return ~s ^ d;
    case 10: return ~d;
    case 11: return s | ~d;
    case 12: return ~s;
    case 13: return ~s | d;
    case 14: return ~s | ~d;
    default: return 0xFFFF;
    }
}

/* The blitter's time is done: BUSY off, the done line (MFP GPIP 3) up */
static void finish(void)
{
    s_left = 0;
    st_count_accesses(false);
    regs[0x3C] &= ~CTRL_BUSY;
    mfp_set_gpip(MFP_GPIP_BLITTER, true);
}

/* The blitter's turn on the bus: 64 accesses, all that are left in HOG
 * mode; the 68000's turn after it. (In bus time: a faster CPU waits longer)
 */
static void turn(bool hog)
{
    uint32_t n = hog || s_left < TURN_ACCESSES ? s_left : TURN_ACCESSES;
    for (uint32_t c = n; c; ) {         /* (a huge blit's cycles past an int) */
        uint32_t part = c < 0x100000 ? c : 0x100000;
#ifdef ST_TT
        /* (the Falcon's blitter at 16 MHz, as TOS 4 sets its bus control: an access half the STE's) */
        st_cpu_wait((int)(ST_FALCON() && falcon_blitter_fast() ? part * (uint32_t)st_tt_timing[TT_BLIT] / 2 :
                                                                 part * ACCESS_CYCLES));
#else
        st_cpu_wait((int)(part * ACCESS_CYCLES));
#endif
        c -= part;
    }
    s_left -= n;
    if (s_left == 0) {
        finish();
        return;
    }
    s_cpu_left = TURN_ACCESSES;
    s_idle = 0;
    st_count_accesses(true);
}

/* Each of the 68000's bus accesses while it has its turn (mem.c). Musashi
 * reads an instruction's words once each, as the 68000's prefetch does in
 * a row; after a jump the 68000 refills both words (a taken branch: 2 reads,
 * Musashi 1), so a word fetched not after the last one (Musashi has the PC
 * past it already) counts one more
 */
void blitter_cpu_access(uint32_t a, bool word_read)
{
    s_idle = 0;
    if (word_read && a == ((m68k_get_reg(NULL, M68K_REG_PC) - 2) & 0xFFFFFF)) {
        if (a != s_fetch + 2) {
            s_cpu_left--;
        }
        s_fetch = a;
    }
    if (--s_cpu_left <= 0) {
        turn(false);
    }
}

/* At each line's end: a 68000 that took the bus not once in a whole line
 * (two line ends since its last access: STOP) gives it back, as it
 * wouldn't otherwise
 */
void blitter_line_end(void)
{
    if (s_left && ++s_idle >= 2) {
        turn(false);
    }
}

static void blit(void)
{
    int16_t src_xinc = reg16(0x20) & ~1, src_yinc = reg16(0x22) & ~1;
    int16_t dst_xinc = reg16(0x2E) & ~1, dst_yinc = reg16(0x30) & ~1;
    uint32_t src = reg_addr(0x24), dst = reg_addr(0x32);
    uint16_t em1 = reg16(0x28), em2 = reg16(0x2A), em3 = reg16(0x2C);
    uint32_t xcount = reg16(0x36) ? reg16(0x36) : 65536;
    uint32_t ycount = reg16(0x38);
    int hop = regs[0x3A] & 3, op = regs[0x3B] & 15;
    uint8_t ctrl = regs[0x3C], skew_reg = regs[0x3D];
    int line = ctrl & 15, skew = skew_reg & 15;
    bool smudge = ctrl & CTRL_SMUDGE;
    bool fxsr = skew_reg & SKEW_FXSR, nfsr = skew_reg & SKEW_NFSR;

    /* The source is read (and its address moves on) only when the logic op
     * uses it, as Hatari has it: a clear (op 0) with HOP 2 reads nothing.
     * Grotesque unpacks pictures by runs with the source address running on
     * from blit to blit: copy n words (op 3), clear m (op 0), copy the next;
     * with a source read for each cleared word its text came out as streaks
     * (2026-12-01)
     */
    bool use_src = !(op == 0 || op == 5 || op == 10 || op == 15) &&
                   ((hop & 2) || (hop == 1 && smudge));
    bool use_dst = !(op == 0 || op == 3 || op == 12 || op == 15);
    bool backwards = src_xinc < 0;
    uint32_t accesses = 0;
    uint32_t buffer = 0;
    uint16_t bus_word = 0;          /* last word on the bus */

    /* The source buffer holds two words; going backwards it shifts the
     * other way and new words enter at the top.
     */
    #define SRC_SHIFT() (buffer = backwards ? buffer >> 16 : buffer << 16)
    #define SRC_ENTER(w) (buffer |= backwards ? (uint32_t)(w) << 16 : (w))

    if (st_debug_blitter) {
        ST_LOGI("BLIT hop %d op %d skew %d%s%s x %lu y %lu sxi %d syi %d dxi %d dyi %d "
                "src %06lx dst %06lx em %04x %04x %04x ctrl %02x",
                hop, op, skew, fxsr ? " FXSR" : "", nfsr ? " NFSR" : "",
                (unsigned long)xcount, (unsigned long)ycount, src_xinc, src_yinc,
                dst_xinc, dst_yinc, (unsigned long)src, (unsigned long)dst, em1, em2, em3, ctrl);
    }
    mfp_set_gpip(MFP_GPIP_BLITTER, false);

    /* Without smudge or NFSR (most blits: GEM's, games' clears and sprites)
     * a loop for each logic op: the halftone word is the line's, the HOP a
     * mask, and no word leans on the bus's last one. The same reads, writes
     * and accesses as the loop below (host/blit_test.c compares them).
     */
    if (!smudge && !nfsr && !st_blit_generic) {
        uint16_t hmask = (hop & 2) ? 0 : 0xFFFF;    /* HOP 0, 1: no source */
        bool halftone = hop & 1;
        #define FAST(EXPR)                                                          \
            for (; ycount; ycount--) {                                              \
                uint16_t ht = halftone ? reg16(line * 2) : 0xFFFF;                  \
                if (use_src && fxsr) {                                              \
                    SRC_SHIFT();                                                    \
                    SRC_ENTER(bus_read(src));                                       \
                    src += src_xinc;                                                \
                    accesses++;                                                     \
                }                                                                   \
                for (uint32_t x = xcount; x; x--) {                                 \
                    bool last = x == 1;                                             \
                    if (use_src) {                                                  \
                        SRC_SHIFT();                                                \
                        SRC_ENTER(bus_read(src));                                   \
                        src += last ? src_yinc : src_xinc;                          \
                        accesses++;                                                 \
                    }                                                               \
                    uint16_t mask = x == xcount ? em1 : last ? em3 : em2;           \
                    uint16_t h = ((uint16_t)(buffer >> skew) | hmask) & ht;         \
                    uint16_t d = 0;                                                 \
                    if (use_dst || mask != 0xFFFF) {                                \
                        d = bus_read(dst);                                          \
                        accesses++;                                                 \
                    }                                                               \
                    uint16_t r = (EXPR);                                            \
                    (void)h;                        /* (ops 0, 5, 10, 15) */        \
                    bus_write(dst, (r & mask) | (d & ~mask));                       \
                    accesses++;                                                     \
                    dst += last ? dst_yinc : dst_xinc;                              \
                }                                                                   \
                line = (line + (dst_yinc < 0 ? -1 : 1)) & 15;                       \
            }
        switch (op) {
        case 0:  FAST(0); break;
        case 1:  FAST(h & d); break;
        case 2:  FAST(h & ~d); break;
        case 3:  FAST(h); break;
        case 4:  FAST(~h & d); break;
        case 5:  FAST(d); break;
        case 6:  FAST(h ^ d); break;
        case 7:  FAST(h | d); break;
        case 8:  FAST(~h & ~d); break;
        case 9:  FAST(~h ^ d); break;
        case 10: FAST(~d); break;
        case 11: FAST(h | ~d); break;
        case 12: FAST(~h); break;
        case 13: FAST(~h | d); break;
        case 14: FAST(~h | ~d); break;
        default: FAST(0xFFFF); break;
        }
        #undef FAST
    }
    for (; ycount; ycount--) {
        bool skip_final = false;    /* NFSR: no read for the last word */
        if (use_src && fxsr) {
            SRC_SHIFT();
            bus_word = bus_read(src);
            SRC_ENTER(bus_word);
            src += src_xinc;
            accesses++;
        }
        for (uint32_t x = xcount; x; x--) {
            bool first = x == xcount, last = x == 1;
            bool fetched = false;
            if (use_src && !skip_final) {
                SRC_SHIFT();
                bus_word = bus_read(src);
                SRC_ENTER(bus_word);
                fetched = true;
                accesses++;
            }

            uint16_t mask = first ? em1 : last ? em3 : em2;
            uint16_t d = 0;
            if (use_dst || mask != 0xFFFF) {
                d = bus_read(dst);
                bus_word = d;
                accesses++;
            }
            if (nfsr && last) {
                /* The last word takes what is on the bus instead */
                SRC_SHIFT();
                SRC_ENTER(bus_word);
            }

            uint16_t s = buffer >> skew;
            uint16_t ht = reg16((smudge ? (s & 15) : line) * 2);
            uint16_t h;
            switch (hop) {
            case 0:  h = 0xFFFF; break;
            case 1:  h = ht; break;
            case 2:  h = s; break;
            default: h = s & ht; break;
            }
            uint16_t r = logic_op(op, h, d);
            bus_word = (r & mask) | (d & ~mask);
            bus_write(dst, bus_word);
            accesses++;
            if (nfsr && last) {
                SRC_SHIFT();
                SRC_ENTER(bus_word);
            }

            /* Second-to-last word: the final source read will be skipped */
            if (x == 2 && nfsr) {
                skip_final = true;
            }
            if (fetched) {
                src += (last || skip_final) ? src_yinc : src_xinc;
            }
            dst += last ? dst_yinc : dst_xinc;
        }
        line = (line + (dst_yinc < 0 ? -1 : 1)) & 15;
    }
    #undef SRC_SHIFT
    #undef SRC_ENTER

    set_reg_addr(0x24, src & 0xFFFFFE);
    set_reg_addr(0x32, dst & 0xFFFFFE);
    set_reg16(0x38, 0);
    regs[0x3C] = (ctrl & ~15) | line;   /* (BUSY until its time has passed) */
    s_left = accesses;
    turn(ctrl & CTRL_HOG);
}

void blitter_reset(void)
{
    memset(regs, 0, sizeof(regs));
    s_left = 0;
    st_count_accesses(false);
}

uint8_t blitter_read(uint32_t a)
{
    if (a >= 0xFF8A3E) {
        return 0xFF;                        /* (past the registers: as Hatari's STE) */
    }
    return regs[(a - 0xFF8A00) & 0x3F];
}

static void check_start(int off)
{
    if (off == 0x3C && s_left) {
        /* A shared blit's time still running: BUSY written (TAS) takes the
         * bus back at once, all of it with HOG; BUSY cleared stops it. A Y
         * count written meanwhile is a new blit on the registers as they
         * are now (the blitter would go on with them): the old one's time
         * left out
         */
        if ((regs[0x3C] & CTRL_BUSY) && reg16(0x38)) {
            s_left = 0;
            blit();
        } else if (regs[0x3C] & CTRL_BUSY) {
            turn(regs[0x3C] & CTRL_HOG);
        } else {
            finish();
        }
        return;
    }
    if (off == 0x3C && (regs[0x3C] & CTRL_BUSY)) {
        /* Setting BUSY with lines left starts (or restarts) the blit */
        if (reg16(0x38)) {
            blit();
        } else {
            regs[0x3C] &= ~CTRL_BUSY;
        }
    }
}

void blitter_write(uint32_t a, uint8_t v)
{
    int off = (a - 0xFF8A00) & 0x3F;
    regs[off] = v;
    check_start(off);
}

/* Word writes land as a whole: control and skew are often set together */
void blitter_write16(uint32_t a, uint16_t v)
{
    int off = (a - 0xFF8A00) & 0x3E;
    regs[off] = v >> 8;
    regs[off + 1] = v;
    check_start(off);
}
