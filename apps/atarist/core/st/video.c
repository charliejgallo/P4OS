/*
 * STE shifter + video timing ($FF8200-$FF82FF) and screen rendering.
 */
#include <string.h>
#include "m68k.h"
#include "st_internal.h"

static struct {
    uint8_t base_hi, base_mid, base_lo;     /* $FF8201, $FF8203, $FF820D */
    uint8_t sync;                           /* $FF820A: bit 1 = 50 Hz */
    uint8_t shift_mode;                     /* $FF8260: 0 low, 1 medium, 2 high */
    uint8_t line_offset;                    /* $FF820F: extra words per line */
    uint8_t hscroll;                        /* $FF8265 */
    uint16_t palette[16];                   /* $FF8240-$FF825F */

    /* Latched at the start of the frame */
    uint32_t frame_base;
    uint8_t frame_mode;
    uint8_t frame_line_offset;
    uint8_t frame_hscroll;
    int hz;

    uint32_t pal_version;                   /* bumped by a palette write that changes it */
} vid;

/* Each visible line's colours as it was shown: the palette as its picture
 * begins and the writes within it, each at the cycle its change shows
 * (raster colours change them between lines, Spectrum 512 pictures and
 * colour bars within them; colour rows only, 145 KB: PSRAM on the boards),
 * and how often a line's record changed
 */
#define MAX_LINES   400
#define CHG_ROWS    276                     /* (BORDERED_H: monochrome rows have none) */
#define MAX_CHG     128                     /* (a word every 4 cycles of a line's 512) */
static struct lines {
    uint16_t pal[MAX_LINES][16];
    uint32_t ver[MAX_LINES];                /* the palette version of pal, ~0: none */
    uint32_t changes[MAX_LINES];            /* (its colours' or its fetch's) */
    uint32_t addr[MAX_LINES];               /* the line's first fetch */
    int16_t de_start[MAX_LINES], de_end[MAX_LINES];     /* its display enable (bus cycles) */
    uint8_t nchg[CHG_ROWS];
    uint32_t chg[CHG_ROWS][MAX_CHG];        /* (cycle + 64) << 16 | index << 12 | colour */
} *s_lines;
static uint32_t s_pal_changes;              /* all lines' */

/* A palette write's change shows from cycle (its bus cycle - 19) of the
 * line, in the borders and the display alike: a picture's pixel x (cycle
 * x + 8 with the borders, x + 56 without at 50 Hz) from a write 27 cycles
 * later (tools/palprobe.py's sweeps, as Hatari has them). The current
 * line's writes, until its end records them
 */
#define PAL_DELAY       19
#define PAL_SHOWN_END   424                 /* (the bordered picture's last cycle + 1) */
static struct {
    uint16_t pal0[16];                      /* the palette as the line began */
    uint32_t ver0;
    int n;
    uint32_t chg[MAX_CHG];
} cur;

/* Rows: a line's fetch and colours, from line 34 (ROW0: the first a 50 Hz
 * frame shows with its top border open, a 60 Hz or monochrome frame's
 * first); a normal 50 Hz picture's first line, 63, is row 29. A frame that
 * opened a border is shown with them (s_bordered): 48 pixels left and
 * right (cycles 8 to 424 in low resolution) and lines 34 to 309, 416 x 276
 * as Hatari shows it, its next frame decides again
 */
#define ROW0            34
#define BORDER_LEFT     48
#define BORDERED_W      416
#define BORDERED_H      276
static bool s_bordered;
static bool s_always_bordered;     /* (st_show_borders()) */

void st_show_borders(bool always)
{
    s_always_bordered = always;
}

/* The frame's base, mode, line offset, fine scroll and memory: changes */
static uint32_t s_geometry;
static uint32_t s_last_geometry[4];

video_window_t video_window;

static void glue_reset(void);

void video_reset(void)
{
    memset(&vid, 0, sizeof(vid));
    if (s_lines == NULL) {
        s_lines = ST_PSRAM_CALLOC(sizeof(*s_lines));
    }
    if (s_lines != NULL) {
        memset(s_lines->ver, 0xFF, sizeof(s_lines->ver));      /* (copied at the next frame) */
    }
    memset(&cur, 0, sizeof(cur));
    vid.shift_mode = st.monitor == ST_MONITOR_MONO ? 2 : 0;
    glue_reset();
    /* A reset (the RESET instruction's too) leaves the GLUE at 60 Hz: a
     * PAL TOS writes 50 Hz itself (os_conf's bit 0), a US one doesn't, as
     * Hatari has it (until 2026-11-30 50 Hz here: a US TOS stayed there)
     */
    vid.sync = 0x00;
    video_start_frame();
}

static void update_window(void);

static int bytes_per_line(uint8_t mode)
{
    return mode == 2 ? 80 : 160;
}

/* The bytes from one line's start to the next's. With fine scroll the
 * shifter reads one 16-pixel group more (a word a plane: 8 bytes in low
 * resolution, 4 in medium, 2 in high); the line offset (words) skips the rest
 * of a wider picture, so programs take those words off it.
 */
static int line_stride(void)
{
    int extra = vid.frame_hscroll ? (vid.frame_mode == 0 ? 8 : vid.frame_mode == 1 ? 4 : 2) : 0;
    return bytes_per_line(vid.frame_mode) + extra + vid.frame_line_offset * 2;
}

/* ---- The GLUE: display enable line by line ------------------------------- */

/* Its decisions, at bus cycles from a line's start, from the sync and mode
 * registers as written up to then (a write counts from the cycle its
 * access is in; tools/ovprobe.py's sweeps, as Hatari has them):
 *   -20 (the line before's)  high resolution: the line stays blank
 *   -8, -4, 0                high resolution: the left border opens (-4
 *                            and 0: from cycle 4, 26 bytes more; -4 alone:
 *                            8, 24; -8 alone: 16, 20; 0 alone: 52, 2)
 *   20                       high resolution: blank
 *   28                       60 Hz: from 52 (2 bytes more)
 *   32                       50 Hz (low or medium): from 56; else blank
 *   156                      high resolution: ends at 164
 *   364                      60 Hz: ends at 372 (2 bytes fewer)
 *   368                      50 Hz: ends at 376; else at 464 (the right
 *                            border open: 44 bytes more)
 * So a demo's fullscreen line (high resolution over cycles -4 to 4, 60 Hz
 * over 368) fetches 230 bytes. Monochrome lines: 0 to 160.
 */
#define MAX_WRITES  16
#define BOTTOM_LAST     308         /* (the vertical display, below) */
#define BOTTOM_LAST_60  258
#define BOTTOM_CUT      312
static struct {
    struct {
        int16_t cycle;
        uint8_t sync, mode;
    } w[MAX_WRITES];                        /* this line's writes to $FF820A and $FF8260 */
    int n;
    uint8_t sync0, mode0;                   /* the two as the line began */
    bool hi_m20, hi_m8, hi_m4;              /* high resolution at the line before's -20, -8, -4 */
    uint32_t addr;                          /* the line's first fetch (the counter between lines) */
    bool vde;                               /* vertical display enable: the line fetches */
    uint8_t vstate;                         /* 0 before the frame's display, 1 in it, 2 after */
    uint8_t mid_mode;                       /* the mode in the last line's middle (cycle 200) */
    uint8_t shown_mode;                     /* in the last display line's that wasn't high */
    int shown, shown_hi;                    /* this frame's display lines, those high there */
    bool wide, tall;                        /* this frame opened the left/right, top/bottom border */
    bool tb_tail;                           /* line 309 after an open bottom border: Timer B counts it */
} glue;

static void glue_reset(void)
{
    memset(&glue, 0, sizeof(glue));
    glue.mid_mode = glue.mode0 = vid.shift_mode;
    glue.sync0 = vid.sync;
}

typedef struct {
    int start, end;                         /* bus cycles: no fetch unless start < end */
} de_t;

static void regs_at(int c, uint8_t *sync, uint8_t *mode)
{
    *sync = glue.sync0;
    *mode = glue.mode0;
    for (int i = 0; i < glue.n && glue.w[i].cycle <= c; i++) {
        *sync = glue.w[i].sync;
        *mode = glue.w[i].mode;
    }
}

static bool hi_at(int c)
{
    uint8_t sync, mode;
    regs_at(c, &sync, &mode);
    return mode == 2;
}

static bool hz60_at(int c)
{
    uint8_t sync, mode;
    regs_at(c, &sync, &mode);
    return !(sync & 0x02);
}

/* The line's display enable as decided up to cycle `upto` (a decision
 * comes at least 8 cycles before its effect, so a read at `upto` sees the
 * fetch as it is then)
 */
static de_t line_de(int upto)
{
    if (st.monitor == ST_MONITOR_MONO) {
        return (de_t){ 0, 160 };
    }
    de_t d = { 56, 376 };
    if (glue.hi_m20) {
        return (de_t){ 0, 0 };
    }
    if (glue.hi_m4) {
        d.start = hi_at(0) ? 4 : 8;
    } else if (glue.hi_m8) {
        d.start = 16;
    } else if (hi_at(0)) {
        d.start = 52;
    } else if (upto >= 20 && hi_at(20)) {
        return (de_t){ 0, 0 };
    } else if (upto >= 28 && !hi_at(28) && hz60_at(28)) {
        d.start = 52;
        /* In a 60 Hz frame, a line begun at 60 Hz and switched to 50 Hz by
         * its cycle 364 (the end's decision): Hatari counts it from 56, its counter 2 bytes
         * less from the write on and its fetch 160 bytes (tools/vcprobe.py
         * KIND=w50c: writes at 36-364 here, Hatari's 40-368). Not in a 50 Hz frame: a line begun
         * at 60 Hz there and back at 50 Hz by 32-44 stays at 52 (vbprobe's
         * step), as does a 50 Hz line's 60 Hz from 28 (ovprobe's start60).
         * Turrican II's crack intro syncs to the counter after such a write
         * in its first frame (60 Hz, a US TOS's)
         */
        if (st.lines_per_frame < 300 && hz60_at(0) && !hz60_at(upto < 364 ? upto : 364)) {
            d.start = 56;
        }
    } else if (upto >= 32 && (hi_at(32) || hz60_at(32))) {
        return (de_t){ 0, 0 };
    }
    if (st.line == (st.lines_per_frame > 300 ? BOTTOM_LAST : BOTTOM_LAST_60)) {
        d.end = BOTTOM_CUT;                 /* (the bottom border's last line, cut) */
    } else if (upto >= 156 && hi_at(156)) {
        d.end = 164;
    } else if (upto >= 364 && !hi_at(364) && hz60_at(364)) {
        d.end = 372;
    } else if (upto >= 368 && (hi_at(368) || hz60_at(368))) {
        d.end = 464;
    }
    return d;
}

/* The bytes the shifter reads ahead with fine scroll: a 16-pixel group */
static int scroll_extra(void)
{
    return vid.frame_hscroll ? (vid.frame_mode == 0 ? 8 : vid.frame_mode == 1 ? 4 : 2) : 0;
}

/* The display vertically (tools/vbprobe.py's sweeps, as Hatari has it):
 * decided at cycle 488 of a line for the next, by the frequency then.
 * It begins at line 34 when it's 60 Hz at line 33's decision (in a 50 Hz
 * frame: the top border open), else at 63: in a 60 Hz frame whatever the
 * frequency at 62, in a 50 Hz frame only if it's 50 Hz there (else no
 * display that frame). It ends after line 233 when it's 60 Hz at its
 * decision (a 50 Hz frame's too), else after 262 (a 50 Hz frame's, if 50
 * Hz then); else (the bottom border open) after 308, or 258 in a 60 Hz
 * frame, whose fetch stops at cycle 312. The counter takes the screen's
 * base again at line 310, 260 in a 60 Hz frame. A 60 Hz frame held at 50
 * Hz from line 233 has lines of 512 cycles in Hatari: not modelled (a
 * frame's lines here are one length).
 */
#define VDE_DECISION    488
#define START_60        33          /* (the decisions' lines, the display from the next) */
#define START_50        62
#define END_60          233
#define END_50          262
#define RELOAD_LINE     310
#define RELOAD_LINE_60  260

static void vertical(int line)
{
    if (st.monitor == ST_MONITOR_MONO) {
        int next = line + 1;
        glue.vde = next >= st.first_visible_line && next < st.first_visible_line + st.visible_lines;
        return;
    }
    bool hz50 = st.lines_per_frame > 300;
    bool at60 = hz60_at(VDE_DECISION);
    glue.tb_tail = false;
    if (glue.vstate == 0) {
        if ((line == START_60 && at60) || (line == START_50 && !(hz50 && at60))) {
            glue.vstate = 1;
        }
    } else if (glue.vstate == 1) {
        if ((line == END_60 && at60) || (hz50 && line == END_50 && !at60)) {
            glue.vstate = 2;
        } else if (line == (hz50 ? BOTTOM_LAST : BOTTOM_LAST_60)) {
            glue.vstate = 2;
            glue.tb_tail = hz50;
        }
    }
    glue.vde = glue.vstate == 1;
    if (line + 1 == (hz50 ? RELOAD_LINE : RELOAD_LINE_60)) {
        glue.addr = ((uint32_t)vid.base_hi << 16) | (vid.base_mid << 8) | (vid.base_lo & 0xFE);
    }
}

/* The picture's first cycle in a line (low resolution: a pixel a cycle) */
static int picture_left(void)
{
    return s_bordered ? 56 - BORDER_LEFT : vid.hz == 60 ? 52 : 56;
}

/* A palette write: the colour set, its change recorded with the write's
 * cycle. Every write comes through st_write_cycle_in_line(), the cycle
 * worked out only for a change (an unchanged word still takes its place in
 * the instruction's writes)
 */
static void pal_write(uint32_t a, int index, uint16_t colour)
{
    bool changed = vid.palette[index] != colour;
    bool record = changed && s_lines != NULL && st.monitor != ST_MONITOR_MONO;
    int cycle = st.monitor != ST_MONITOR_MONO ? st_write_cycle_in_line(a, record) : 0;
    if (!changed) {
        return;
    }
    vid.palette[index] = colour;
    vid.pal_version++;
    if (s_lines == NULL) {
        s_geometry++;                       /* (no lines' colours: every line drawn again) */
    }
    int at = cycle - PAL_DELAY;
    if (!record || at >= PAL_SHOWN_END) {
        return;                             /* (at the end: the next line's first colours) */
    }
    uint32_t e = (uint32_t)(at + 64) << 16 | (uint32_t)index << 12 | colour;
    if (cur.n > 0 && cur.chg[cur.n - 1] >> 12 == e >> 12) {
        cur.chg[cur.n - 1] = e;             /* (move.b to a colour's two bytes: one place) */
    } else if (cur.n < MAX_CHG) {
        cur.chg[cur.n++] = e;
    }
}

/* An ST's colours have 3 bits each (0x777: the STE's extra bit, bit 3 of
 * each, reads 0; Hatari's ST reads it at random)
 */
static uint16_t colour_mask(void)
{
    return st.model == ST_MODEL_ST ? 0x0777 : 0x0FFF;
}

void video_palette_write16(uint32_t a, uint16_t v)
{
    pal_write(a, (a - 0xFF8240) >> 1, v & colour_mask());
}

/* The line's colours recorded in its row: the palette as the picture's
 * line begins (the writes before it in), the writes within it; then the
 * next line's start
 */
static void colours_end(int row)
{
    if (s_lines != NULL && row >= 0 && row < MAX_LINES) {
        uint16_t pal0[16];
        memcpy(pal0, cur.pal0, sizeof(pal0));
        int n = 0;
        if (row < CHG_ROWS) {
            int left = picture_left(), right = left + (s_bordered ? BORDERED_W : 320);
            for (int i = 0; i < cur.n; i++) {
                int at = (int)(cur.chg[i] >> 16) - 64;
                if (at <= left) {
                    pal0[(cur.chg[i] >> 12) & 15] = cur.chg[i] & 0xFFF;
                } else if (at < right) {
                    cur.chg[n++] = cur.chg[i];
                }
            }
        }
        uint32_t ver = cur.n == 0 ? cur.ver0 : ~0u;
        bool same = ver != ~0u && s_lines->ver[row] == ver && (row >= CHG_ROWS || s_lines->nchg[row] == 0);
        if (!same) {
            int had = row < CHG_ROWS ? s_lines->nchg[row] : 0;
            if (memcmp(s_lines->pal[row], pal0, sizeof(pal0)) != 0 || had != n ||
                (n > 0 && memcmp(s_lines->chg[row], cur.chg, n * sizeof(cur.chg[0])) != 0)) {
                memcpy(s_lines->pal[row], pal0, sizeof(pal0));
                if (row < CHG_ROWS) {
                    memcpy(s_lines->chg[row], cur.chg, n * sizeof(cur.chg[0]));
                    s_lines->nchg[row] = (uint8_t)n;
                }
                __atomic_signal_fence(__ATOMIC_RELEASE);
                s_lines->changes[row]++;
                s_pal_changes++;
            }
            s_lines->ver[row] = ver;
        }
    }
    memcpy(cur.pal0, vid.palette, sizeof(cur.pal0));
    cur.ver0 = vid.pal_version;
    cur.n = 0;
}

/* A line's end: its fetch done (the next line's address) and its colours,
 * recorded for the picture; the registers' writes past the end go to the
 * next line. Says whether the line fetched (Timer B counts those lines)
 */
bool video_hline_end(void)
{
    int lc = st.line_cycles;
    bool fetched = glue.vde;
    de_t d = { 0, 0 };
    uint32_t addr = glue.addr;              /* the line's first fetch */
    if (glue.vde) {
        d = line_de(lc);
        int bytes = d.end > d.start ? (d.end - d.start) / 2 + scroll_extra() : 0;
        if (bytes) {
            glue.addr += bytes + vid.frame_line_offset * 2;
            if (st.monitor != ST_MONITOR_MONO) {
                glue.wide |= d.start < 52 || d.end > 376;
                glue.tall |= st.line < 63 || st.line > 262;
            }
        } else {
            d.start = d.end = 0;
        }
    }
    int row = st.line - ROW0;
    if (s_lines != NULL && row >= 0 && row < MAX_LINES &&
        (s_lines->addr[row] != addr || s_lines->de_start[row] != d.start || s_lines->de_end[row] != d.end)) {
        s_lines->addr[row] = addr;
        s_lines->de_start[row] = d.start;
        s_lines->de_end[row] = d.end;
        __atomic_signal_fence(__ATOMIC_RELEASE);
        s_lines->changes[row]++;
        s_pal_changes++;
    }
    colours_end(row);
    vertical(st.line);
    glue.hi_m20 = hi_at(lc - 20);
    glue.hi_m8 = hi_at(lc - 8);
    glue.hi_m4 = hi_at(lc - 4);
    uint8_t sync0, mode0;
    regs_at(200, &sync0, &glue.mid_mode);
    if (glue.vde) {
        glue.shown++;
        if (glue.mid_mode == 2) {
            glue.shown_hi++;
        } else {
            glue.shown_mode = glue.mid_mode;
        }
    }
    int n = 0;
    regs_at(lc - 1, &sync0, &mode0);
    for (int i = 0; i < glue.n; i++) {
        if (glue.w[i].cycle >= lc) {
            glue.w[n] = glue.w[i];
            glue.w[n++].cycle -= lc;
        }
    }
    glue.n = n;
    glue.sync0 = sync0;
    glue.mode0 = mode0;
    return fetched;
}

/* The line has a display enable for Timer B: it fetches, or it's line 309
 * of a 50 Hz frame whose bottom border is open. Hatari counts 263 to 309
 * there, the last two at their usual time though their fetch is cut (308
 * at cycle 312) or blank (309): Mindbomb's menu waits for line 309's event
 * to open the next frame's top border, and without it waited to line 63
 */
bool video_line_fetches(void)
{
    return glue.vde || glue.tb_tail;
}

/* This line's display enable's end for Timer B as decided by now (bus
 * cycles); -1: none
 */
int video_de_end(void)
{
    if (glue.tb_tail || (glue.vde && st.lines_per_frame > 300 && st.line == BOTTOM_LAST)) {
        return 376;
    }
    if (!glue.vde) {
        return -1;
    }
    de_t d = line_de(st_bus_cycle_in_line());
    return d.end > d.start ? d.end : -1;
}

/* A line's length (tools/lenprobe.py's sweeps, as Hatari has it): 508
 * cycles when it's 60 Hz at both cycle 44 and 48, else 512. A 50 Hz frame
 * switched to 60 Hz has lines of 508 from there on, a 60 Hz frame switched
 * to 50 Hz lines of 512 (Syntax Terror's loader times its key so), the
 * frame's count of lines staying as it began; 60 Hz for 8 cycles changes
 * no line (`vbprobe.py len`). Monochrome lines: 224
 */
#define LEN_LAST    48

int video_line_length(void)
{
    if (st.monitor == ST_MONITOR_MONO) {
        return st.line_cycles;
    }
    return hz60_at(LEN_LAST - 4) && hz60_at(LEN_LAST) ? 508 : 512;
}

static void glue_write(void)
{
    if (glue.n < MAX_WRITES) {
        int cycle = st_access_cycle_in_line();
        glue.w[glue.n].cycle = (int16_t)cycle;
        glue.w[glue.n].sync = vid.sync;
        glue.w[glue.n].mode = vid.shift_mode;
        glue.n++;
        if (cycle <= LEN_LAST) {
            st_line_length(video_line_length());
        }
    }
}

void video_start_frame(void)
{
    /* The frame's mode: as most of the last frame's display lines had it in
     * their middle (cycle 200), away from the few cycles of high
     * resolution a demo's borders take around a line's start and end
     * (which a frame may well begin in); without display lines the last
     * line's. Multisync: the monitor follows it.
     */
    uint8_t mode = glue.shown == 0 ? glue.mid_mode :
                   glue.shown_hi * 2 > glue.shown ? 2 : glue.shown_mode;
    glue.shown = glue.shown_hi = 0;
    bool bordered = (glue.wide || glue.tall || s_always_bordered) && st.monitor != ST_MONITOR_MONO &&
                    mode != 2 && st.lines_per_frame > 300;
    if (bordered != s_bordered) {
        s_bordered = bordered;
        s_geometry++;
    }
    glue.wide = glue.tall = false;
#ifdef ST_TT
    if (st.any_resolution && !ST_030()) {    /* (the TT's monitor follows its own shifter: tt.c) */
#else
    if (st.any_resolution) {
#endif
        st_set_monitor(mode == 2 ? ST_MONITOR_MONO : ST_MONITOR_COLOR);
    }
    vid.frame_base = ((uint32_t)vid.base_hi << 16) | (vid.base_mid << 8) | (vid.base_lo & 0xFE);
    vid.frame_mode = mode & 3;
    vid.frame_line_offset = vid.line_offset;
    vid.frame_hscroll = vid.hscroll;
    glue.addr = vid.frame_base;
    glue.vde = false;
    glue.vstate = 0;
    update_window();
    video_frame_lines(0);
}

/* The frame's lines: by the frequency at line 0's cycle `cycle`, a write
 * there included. As the frame begins, then again where the VBL comes
 * (cycle 64): Hatari's (tools/lenprobe.py pulse50, 60 Hz across the
 * frame's start for a few cycles: 313 lines unless it lasts to cycle 64).
 * Turrican II's crack intro opens the right border on every line, 60 Hz
 * from cycle 504 to the next line's 4, its last line's too; decided at
 * cycle 0 its next frame had 263 lines, its VBL handler ran into the next
 * frame and never caught up (its text black, its borders shut)
 */
void video_frame_lines(int cycle)
{
    int line;
    if (st.monitor == ST_MONITOR_MONO) {
        /* SM124: 71.2 Hz, 400 lines */
        line = 224;
        st.lines_per_frame = 501;
        st.first_visible_line = 34;
        st.visible_lines = 400;
        vid.hz = 71;
    } else if (!hz60_at(cycle)) {
        line = 512;
        st.lines_per_frame = 313;
        st.first_visible_line = 63;
        st.visible_lines = 200;
        vid.hz = 50;
    } else {
        line = 508;
        st.lines_per_frame = 263;
        st.first_visible_line = 34;
        st.visible_lines = 200;
        vid.hz = 60;
    }
    if (cycle == 0) {
        st.line_cycles = line;              /* (later the line's own: video_line_length()) */
    }
}

/* Video address counter: where the shifter is reading right now. While
 * display enable is on (the GLUE's, above) the MMU fetches a word every 4
 * cycles (a colour line's 160 bytes in 320 cycles, a monochrome one's 80
 * in 160); with fine scroll one 16-pixel group more, fetched before (16
 * cycles earlier in low resolution). Outside it the counter stands: at
 * the line's start before, at the next line's (the line offset added)
 * after; at the frame's base in the top border, past the last line in the
 * bottom one. Demos sync to it and loaders decode with it
 * (tools/vcprobe.py: as Hatari's)
 */
static uint32_t video_counter(void)
{
    if (!glue.vde) {
        return glue.addr;
    }
    int c = st_access_cycle_in_line();
    de_t d = line_de(c);
    if (d.end <= d.start) {
        return glue.addr;
    }
    int extra = scroll_extra();
    int start = d.start - extra * 2;
    int bytes = (d.end - d.start) / 2 + extra;
    int fetched = c < start ? 0 : (c - start) / 4 * 2;     /* (none in its first 4 cycles) */
    return fetched >= bytes ? glue.addr + bytes + vid.frame_line_offset * 2 : glue.addr + fetched;
}

uint8_t video_read(uint32_t a)
{
    if (a >= 0xFF8240 && a < 0xFF8260) {
        uint16_t c = vid.palette[(a - 0xFF8240) >> 1];
        return (a & 1) ? (c & 0xFF) : (c >> 8);
    }
    if (st.model == ST_MODEL_ST && (a == 0xFF820D || a == 0xFF820F || a >= 0xFF8262)) {
        return 0xFF;    /* (an ST: nothing there, no bus error: Hatari's ST) */
    }
    switch (a) {
    case 0xFF8201: return vid.base_hi;
    case 0xFF8203: return vid.base_mid;
    case 0xFF820D: return vid.base_lo;
    case 0xFF8205: return video_counter() >> 16;
    case 0xFF8207: return video_counter() >> 8;
    case 0xFF8209: return video_counter();
    case 0xFF820A: return vid.sync | 0xFC;
    case 0xFF820F: return vid.line_offset;
    case 0xFF8260: return vid.shift_mode;   /* (its other bits 0, as Hatari has them) */
    case 0xFF8265: return vid.hscroll;
    }
    if (a == 0xFF820B || (a >= 0xFF8261 && a <= 0xFF827F)) {
        return 0x00;                        /* (as Hatari's STE: tools/ioprobe.py) */
    }
    return 0xFF;
}

void video_write(uint32_t a, uint8_t v)
{
    if (a >= 0xFF8240 && a < 0xFF8260) {
        int index = (a - 0xFF8240) >> 1;
        uint16_t c = vid.palette[index];
        pal_write(a, index, ((a & 1) ? (uint16_t)((c & 0xFF00) | v) : (uint16_t)((c & 0x00FF) | ((v & 0x0F) << 8))) &
                                colour_mask());
        return;
    }
    if (st.model == ST_MODEL_ST &&
        (a == 0xFF820D || a == 0xFF820F || a == 0xFF8205 || a == 0xFF8207 || a == 0xFF8209 || a >= 0xFF8262)) {
        return;     /* (an ST: no video base low byte, line offset or fine scroll; the counter read only) */
    }
    switch (a) {
    case 0xFF8201:
        vid.base_hi = v & 0x3F;
        vid.base_lo = 0;        /* STE: writing the high/mid byte clears the low byte */
        break;
    case 0xFF8203:
        vid.base_mid = v;
        vid.base_lo = 0;
        break;
    case 0xFF820D:
        vid.base_lo = v & 0xFE;
        break;
    case 0xFF8205:
    case 0xFF8207:
    case 0xFF8209: {
        /* STE: the video counter is writable, the next fetch comes from
         * there (Just Musix 2 sets it in its VBL handler, not the base).
         * The line's first fetch moves by as much, so its fetch goes on
         * from there and the next line follows (a write in mid-fetch
         * shows the whole line from the new place)
         */
        int shift = a == 0xFF8205 ? 16 : a == 0xFF8207 ? 8 : 0;
        uint32_t now = video_counter();
        uint32_t c = ((now & ~(0xFFu << shift)) | ((uint32_t)v << shift)) & 0x3FFFFE;
        glue.addr += c - now;
        break;
    }
    case 0xFF820A:
        vid.sync = v & 0x03;
        glue_write();
        break;
    case 0xFF820F:
        vid.line_offset = v;
        break;
    case 0xFF8260: {
        uint8_t mode = (v & 3) == 3 ? 0 : (v & 3);
        /* (multisync: the monitor follows at the next frame) */
        if (st.any_resolution || st.monitor != ST_MONITOR_MONO) {
            vid.shift_mode = mode;
            glue_write();
        }
        break;
    }
    case 0xFF8265:
        vid.hscroll = v & 0x0F;
        break;
    }
}

void st_get_screen_mode(st_screen_mode_t *mode)
{
#ifdef ST_TT
    if (ST_030()) {
        tt_get_screen_mode(mode);           /* (the TT shifter's: tt.c) */
        return;
    }
#endif
    if (s_bordered && vid.frame_mode != 2) {
        int planes = vid.frame_mode == 0 ? 4 : 2;
        *mode = (st_screen_mode_t){ BORDERED_W * (planes == 4 ? 1 : 2), BORDERED_H, planes, vid.hz };
        return;
    }
    switch (vid.frame_mode) {
    case 0:
        *mode = (st_screen_mode_t){ 320, 200, 4, vid.hz };
        break;
    case 1:
        *mode = (st_screen_mode_t){ 640, 200, 2, vid.hz };
        break;
    default:
        *mode = (st_screen_mode_t){ 640, 400, 1, vid.hz };
        break;
    }
}

/* The screen memory the frame shows (the line keys count writes there) and
 * whether its geometry changed
 */
static void update_window(void)
{
    st_screen_mode_t mode;
    st_get_screen_mode(&mode);
    uint32_t lo = vid.frame_base, len = 0;
    if (lo < st.ram_size) {
        /* (lines of up to 230 bytes with the borders open; the last line's
         * group read ahead for fine scroll included)
         */
        int stride = line_stride() + (mode.planes == 1 ? 0 : 70);
        len = mode.height * stride + 8;
        len = len > st.ram_size - lo ? st.ram_size - lo : len;
        len = len > (VIDEO_PIECES << VIDEO_PIECE_SHIFT) ? VIDEO_PIECES << VIDEO_PIECE_SHIFT : len;
    }
    uint32_t g[4] = { lo, len, vid.frame_mode | vid.frame_hscroll << 8 | vid.frame_line_offset << 16,
                      (uint32_t)st.visible_lines };
    if (memcmp(g, s_last_geometry, sizeof(g)) != 0) {
        memcpy(s_last_geometry, g, sizeof(g));
        video_window.lo = lo;
        video_window.len = len;
        __atomic_signal_fence(__ATOMIC_RELEASE);
        s_geometry++;
    }
}

void video_wrote_range(uint32_t a, uint32_t len)
{
    for (uint32_t i = 0; i < len; i += 1 << VIDEO_PIECE_SHIFT) {
        video_wrote(a + i);
    }
    if (len) {
        video_wrote(a + len - 1);
    }
}

void st_get_video_status(st_video_status_t *status)
{
    status->mode = vid.frame_mode;
    status->hz = vid.hz;
    status->base = vid.frame_base;
    status->line_offset = vid.frame_line_offset;
    status->hscroll = vid.hscroll;
    memcpy(status->palette, vid.palette, sizeof(status->palette));
}

/* STE colour nibble: bit 3 is the least significant bit of a 4-bit level.
 * An ST's 3 bits make the level's top 3 (7 the full level: bit 2 copied
 * into the bottom one, as an ST's 0-7 spread over its range)
 */
static uint16_t ste_to_rgb565(uint16_t c)
{
    if (st.model == ST_MODEL_ST) {
        c = (c & 0x777) | ((c & 0x444) << 1);
    }
    unsigned r = ((c >> 7) & 0x0E) | ((c >> 11) & 1);
    unsigned g = ((c >> 3) & 0x0E) | ((c >> 7) & 1);
    unsigned b = ((c << 1) & 0x0E) | ((c >> 3) & 1);
    return ((r << 1 | r >> 3) << 11) | ((g << 2 | g >> 2) << 5) | (b << 1 | b >> 3);
}

static inline uint16_t screen_word(uint32_t a)
{
    return a < st.ram_size ? *(const uint16_t *)(st.ram + a) : 0;
}

/* A line's palette as RGB565 for the current mode */
static void line_colors(uint16_t colors[16], int planes, const uint16_t *palette)
{
    if (planes == 1) {
        /* Mono: palette 0 bit 0 selects normal (white paper) or inverted */
        bool white_paper = palette[0] & 1;
        colors[0] = white_paper ? 0xFFFF : 0x0000;
        colors[1] = white_paper ? 0x0000 : 0xFFFF;
    } else {
        for (int i = 0; i < 16; i++) {
            colors[i] = ste_to_rgb565(palette[i]);
        }
    }
}

/* Four consecutive pixels, one palette index per nibble. */
static const uint16_t spread[16] = {
    0x0000, 0x1000, 0x0100, 0x1100,
    0x0010, 0x1010, 0x0110, 0x1110,
    0x0001, 0x1001, 0x0101, 0x1101,
    0x0011, 0x1011, 0x0111, 0x1111,
};

/* A plane's word for the 16 pixels from group's: with fine scroll the
 * word moved left by hs pixels, the next group's word filling in
 */
static inline uint16_t plane_word(uint32_t group, int plane, int group_bytes, int hs)
{
    uint16_t w = screen_word(group + plane * 2);
    if (hs) {
        w = (uint16_t)(w << hs) | (screen_word(group + group_bytes + plane * 2) >> (16 - hs));
    }
    return w;
}

/* The rows' index of the picture's row y */
static int row_of(int y)
{
    return s_bordered || st.monitor == ST_MONITOR_MONO ? y : y + st.first_visible_line - ROW0;
}

/* Row y's fetch: its first address, display enable */
static void row_fetch(int y, uint32_t *addr, int *start, int *end)
{
    int r = row_of(y);
    if (s_lines != NULL && r >= 0 && r < MAX_LINES) {
        *addr = s_lines->addr[r];
        *start = s_lines->de_start[r];
        *end = s_lines->de_end[r];
    } else {
        *addr = vid.frame_base + y * line_stride();
        *start = st.monitor == ST_MONITOR_MONO ? 0 : vid.hz == 60 ? 52 : 56;
        *end = *start + 320;
    }
}

static void render_fetch(uint32_t addr, int hs, uint16_t *out, const uint16_t colors[16],
                         const st_screen_mode_t *mode);

/* The picture's window (the 320 or 640 pixels of a normal line) from the
 * row's fetch: a line that began early (the left border open) shows its
 * later pixels, the cycles outside display enable the border's colour
 */
static void render_line(int y, uint16_t *out, const uint16_t colors[16], const st_screen_mode_t *mode)
{
    uint32_t addr;
    int start, end;
    row_fetch(y, &addr, &start, &end);
    if (mode->planes == 1) {
        render_fetch(addr, vid.frame_hscroll, out, colors, mode);
        return;
    }
    int window = picture_left();
    int ppc = mode->planes == 4 ? 1 : 2;    /* pixels a cycle */
    int width = mode->width;
    if (end <= start) {
        for (int x = 0; x < width; x++) {
            out[x] = colors[0];
        }
        return;
    }
    int skip = (window - start) * ppc;      /* the line's pixels before the window's first */
    int lead = 0;
    if (skip < 0) {
        lead = -skip > width ? width : -skip;
        skip = 0;
    }
    int group_bytes = mode->planes * 2;
    int hs = skip % 16 + vid.frame_hscroll;
    uint32_t from = addr + (uint32_t)(skip / 16 + hs / 16) * group_bytes;
    render_fetch(from, hs % 16, out, colors, mode);
    if (lead) {
        memmove(out + lead, out, (width - lead) * sizeof(*out));
        for (int x = 0; x < lead; x++) {
            out[x] = colors[0];
        }
    }
    int tail = (end - window) * ppc;
    for (int x = tail < 0 ? 0 : tail; x < width; x++) {
        out[x] = colors[0];
    }
}

static void render_fetch(uint32_t addr, int hs, uint16_t *out, const uint16_t colors[16],
                         const st_screen_mode_t *mode)
{
    int planes = mode->planes;

    if (planes == 4) {
        for (int x = 0; x < mode->width; x += 16) {
            uint32_t group = addr + (x / 16) * 8;
            uint16_t p[4];
            for (int i = 0; i < 4; i++) {
                p[i] = plane_word(group, i, 8, hs);
            }
            for (int shift = 12; shift >= 0; shift -= 4) {
                unsigned indexes = spread[(p[0] >> shift) & 15] |
                                   (spread[(p[1] >> shift) & 15] << 1) |
                                   (spread[(p[2] >> shift) & 15] << 2) |
                                   (spread[(p[3] >> shift) & 15] << 3);
                *out++ = colors[indexes & 15];
                *out++ = colors[(indexes >> 4) & 15];
                *out++ = colors[(indexes >> 8) & 15];
                *out++ = colors[indexes >> 12];
            }
        }
        return;
    }

    if (planes == 2) {
        for (int x = 0; x < mode->width; x += 16) {
            uint32_t group = addr + (x / 16) * 4;
            uint16_t p0 = plane_word(group, 0, 4, hs);
            uint16_t p1 = plane_word(group, 1, 4, hs);
            for (int shift = 12; shift >= 0; shift -= 4) {
                unsigned indexes = spread[(p0 >> shift) & 15] |
                                   (spread[(p1 >> shift) & 15] << 1);
                *out++ = colors[indexes & 15];
                *out++ = colors[(indexes >> 4) & 15];
                *out++ = colors[(indexes >> 8) & 15];
                *out++ = colors[indexes >> 12];
            }
        }
        return;
    }

    for (int x = 0; x < mode->width; x += 16) {
        uint16_t word = plane_word(addr + (x / 16) * 2, 0, 2, hs);
        for (int bit = 15; bit >= 0; bit--) {
            *out++ = colors[(word >> bit) & 1];
        }
    }
}

/* Line y's colours: as it was shown (the palette now without the tables) */
static const uint16_t *line_palette(int y)
{
    int r = row_of(y);
    return s_lines != NULL && r >= 0 && r < MAX_LINES ? s_lines->pal[r] : vid.palette;
}

/* Row y drawn: with one palette, or (colours written within it) as palette
 * indexes first, then each pixel's colour as the palette was at it
 */
static void draw_row(int y, uint16_t *dst, const st_screen_mode_t *mode)
{
    uint16_t colors[16];
    int r = row_of(y);
    int n = s_lines != NULL && mode->planes != 1 && r >= 0 && r < CHG_ROWS ? s_lines->nchg[r] : 0;
    if (n == 0) {
        line_colors(colors, mode->planes, line_palette(y));
        render_line(y, dst, colors, mode);
        return;
    }
    for (int i = 0; i < 16; i++) {
        colors[i] = (uint16_t)i;
    }
    render_line(y, dst, colors, mode);
    line_colors(colors, mode->planes, s_lines->pal[r]);
    const uint32_t *chg = s_lines->chg[r];
    int left = picture_left(), ppc = mode->planes == 4 ? 1 : 2, width = mode->width, x = 0;
    n = n > MAX_CHG ? MAX_CHG : n;
    for (int k = 0; k <= n; k++) {
        int to = width;
        if (k < n) {
            to = ((int)(chg[k] >> 16) - 64 - left) * ppc;
            to = to < 0 ? 0 : to > width ? width : to;
        }
        for (; x < to; x++) {
            dst[x] = colors[dst[x] & 15];
        }
        if (k < n) {
            colors[(chg[k] >> 12) & 15] = ste_to_rgb565(chg[k] & 0xFFF);
        }
    }
}

void st_render_line_rgb565(int y, uint16_t *dst)
{
#ifdef ST_TT
    if (ST_030()) {
        tt_render_line_rgb565(y, dst);
        return;
    }
#endif
    st_screen_mode_t mode;
    st_get_screen_mode(&mode);
    draw_row(y, dst, &mode);
}

void st_render_rgb565(uint16_t *dst, int stride)
{
#ifdef ST_TT
    if (ST_030()) {
        tt_render_rgb565(dst, stride);
        return;
    }
#endif
    st_screen_mode_t mode;
    st_get_screen_mode(&mode);
    for (int y = 0; y < mode.height; y++, dst += stride) {
        draw_row(y, dst, &mode);
    }
}

/* Every term only grows: a change anywhere gives another value */
uint32_t st_screen_signature(void)
{
#ifdef ST_TT
    if (ST_030()) {
        return tt_screen_signature();
    }
#endif
    return s_geometry + s_pal_changes + video_window.total;
}

uint32_t st_line_key(int y)
{
#ifdef ST_TT
    if (ST_030()) {
        return tt_line_key(y);
    }
#endif
    st_screen_mode_t mode;
    st_get_screen_mode(&mode);
    uint32_t key = s_geometry;
    if (y < 0 || y >= mode.height) {
        return key;
    }
    int r = row_of(y);
    key += s_lines != NULL && r >= 0 && r < MAX_LINES ? s_lines->changes[r] : 0;
    uint32_t addr;
    int de_start, de_end;
    row_fetch(y, &addr, &de_start, &de_end);
    int bytes = de_end > de_start ? (de_end - de_start) / 2 + scroll_extra() : 0;
    if (addr < video_window.lo) {
        return key;
    }
    uint32_t start = addr - video_window.lo, end = start + bytes;
    uint32_t len = video_window.len;
    end = end > len ? len : end;
    for (uint32_t p = start >> VIDEO_PIECE_SHIFT; start < end && p <= (end - 1) >> VIDEO_PIECE_SHIFT; p++) {
        key += video_window.written[p];
    }
    return key;
}

/* (P4OS) The lines' records back: the app closes and may be unloaded */
void video_release(void)
{
    free(s_lines);
    s_lines = NULL;
}
