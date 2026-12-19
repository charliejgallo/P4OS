/*
 * P4OS - Commodore 64: the machine.
 *
 * A Commodore 64 written for the app, fast rather than exact to the cycle:
 *
 *   c64_cpu.h    the 6510 (and the 1541's 6502), one instruction at a time,
 *                every opcode, the undocumented ones too
 *   c64_mem.c    the memory map (the PLA), the I/O pages, the cartridges
 *   c64_vic.c    the VIC-II: a raster line at a time, drawn lazily up to
 *                the cycle a register changes (so splits and raster bars
 *                land where they should), badlines and sprite DMA stealing
 *                the CPU's cycles, sprites, collisions, the borders
 *   c64_cia.c    the two CIAs: timers by events, TOD, the keyboard and the
 *                joysticks, the serial bus lines
 *   c64_sid.c    the SID, a sample at a time: the three voices, the
 *                envelopes with their real rates, the filter, digis
 *   c64_drive.c  the 1541: its 6502, two VIAs and the disk turning under
 *                the head as GCR (the exact load, for the fast loaders);
 *                and a virtual drive behind the KERNAL (the fast load)
 *   c64_media.c  .d64 .t64 .prg .p00 .crt .tap, autostart, the datasette
 *   c64_main.c   the scheduler, a frame at a time, the snapshots
 *
 * Nothing here knows about P4OS: the app (and tools/c64host.c on the Mac)
 * give it the ROMs, call c64_run_frame() and take the picture (palette
 * indices) and the sound (16-bit mono).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "cz80.h"

/* The picture: the screen and the border around it, as a TV shows it. */
#define C64_FB_W        384
#define C64_FB_H        272             /* PAL; NTSC uses the first 235 lines */
#define C64_FB_H_NTSC   235

#define C64_AUDIO_MAX   2048            /* samples in a frame, at most        */

#define C64_PAL_CLOCK   985248
#define C64_NTSC_CLOCK  1022727

enum { C64_PAL = 0, C64_NTSC = 1 };
enum { C64_SID_6581 = 0, C64_SID_8580 = 1 };

/* ---------------------------------------------------------------------------
 * Keys: the matrix position, row * 8 + column (CIA1 port B bit, port A bit).
 * ------------------------------------------------------------------------ */
enum {
    C64K_DEL = 0x00, C64K_RETURN = 0x01, C64K_CRSR_RT = 0x02, C64K_F7 = 0x03,
    C64K_F1 = 0x04, C64K_F3 = 0x05, C64K_F5 = 0x06, C64K_CRSR_DN = 0x07,
    C64K_3 = 0x08, C64K_W = 0x09, C64K_A = 0x0A, C64K_4 = 0x0B,
    C64K_Z = 0x0C, C64K_S = 0x0D, C64K_E = 0x0E, C64K_LSHIFT = 0x0F,
    C64K_5 = 0x10, C64K_R = 0x11, C64K_D = 0x12, C64K_6 = 0x13,
    C64K_C = 0x14, C64K_F = 0x15, C64K_T = 0x16, C64K_X = 0x17,
    C64K_7 = 0x18, C64K_Y = 0x19, C64K_G = 0x1A, C64K_8 = 0x1B,
    C64K_B = 0x1C, C64K_H = 0x1D, C64K_U = 0x1E, C64K_V = 0x1F,
    C64K_9 = 0x20, C64K_I = 0x21, C64K_J = 0x22, C64K_0 = 0x23,
    C64K_M = 0x24, C64K_K = 0x25, C64K_O = 0x26, C64K_N = 0x27,
    C64K_PLUS = 0x28, C64K_P = 0x29, C64K_L = 0x2A, C64K_MINUS = 0x2B,
    C64K_PERIOD = 0x2C, C64K_COLON = 0x2D, C64K_AT = 0x2E, C64K_COMMA = 0x2F,
    C64K_POUND = 0x30, C64K_ASTERISK = 0x31, C64K_SEMICOLON = 0x32, C64K_HOME = 0x33,
    C64K_RSHIFT = 0x34, C64K_EQUAL = 0x35, C64K_UPARROW = 0x36, C64K_SLASH = 0x37,
    C64K_1 = 0x38, C64K_LEFTARROW = 0x39, C64K_CTRL = 0x3A, C64K_2 = 0x3B,
    C64K_SPACE = 0x3C, C64K_CBM = 0x3D, C64K_Q = 0x3E, C64K_RUNSTOP = 0x3F,
    C64K_RESTORE = 0x40,                /* not in the matrix: the NMI line     */
    /* the C128's: three more columns (VIC-IIe's $D02F), then two apart */
    C128K_HELP = 0x48, C128K_KP8, C128K_KP5, C128K_TAB, C128K_KP2, C128K_KP4, C128K_KP7, C128K_KP1,
    C128K_ESC = 0x50, C128K_KPPLUS, C128K_KPMINUS, C128K_LF, C128K_ENTER, C128K_KP6, C128K_KP9, C128K_KP3,
    C128K_ALT = 0x58, C128K_KP0, C128K_KPDOT, C128K_UP, C128K_DOWN, C128K_LEFT, C128K_RIGHT, C128K_NOSCROLL,
    C128K_CAPSLOCK = 0x60,              /* the 8502's port, bit 6              */
    C128K_4080 = 0x61,                  /* the MMU's mode register, bit 7      */
    C64K_N_KEYS = 0x62
};

/* Joystick bits, as the CIA reads them (active high here; inverted inside). */
enum { C64J_UP = 1, C64J_DOWN = 2, C64J_LEFT = 4, C64J_RIGHT = 8, C64J_FIRE = 16 };

/* ---------------------------------------------------------------------------
 * The parts
 * ------------------------------------------------------------------------ */

typedef struct {
    uint16_t pc;
    uint8_t  a, x, y, s;
    uint8_t  n, v, d, i, z, c;          /* flags, each 0 or 1 (z: 1 = zero)    */
    uint8_t  jam;                       /* a KIL opcode stopped it             */
    uint8_t  nmi_prev;                  /* the NMI line, for its edge          */
    uint8_t  nmi_pend;
} c64_cpu_t;

typedef struct {
    uint8_t  pra, prb, ddra, ddrb;
    uint16_t ta, tb;                    /* the counters as of 'tclk'           */
    uint16_t la, lb;                    /* the latches                         */
    uint8_t  cra, crb;
    uint8_t  icr, mask;                 /* data and mask                       */
    uint8_t  irq;                       /* the line is asserted                */
    uint8_t  sdr, sdr_bits;
    uint32_t tclk;                      /* when ta/tb were last brought up    */
    uint32_t next_a, next_b;            /* next underflow (valid if running)   */
    /* TOD: BCD, hours with PM in bit 7 */
    uint8_t  tod[4], alarm[4], latch[4];
    uint8_t  tod_latched, tod_stopped, tod_div;
} c64_cia_t;

typedef struct {
    uint32_t acc;                       /* 24-bit phase                        */
    uint32_t lfsr;                      /* 23-bit noise                        */
    uint16_t freq, pw;
    uint8_t  ctrl, ad, sr;
    uint8_t  env;                       /* 0..255                              */
    uint8_t  state;                     /* attack, decay/sustain, release      */
    uint8_t  hold_zero;
    uint16_t rate_cnt;
    uint8_t  exp_cnt, exp_period;
    uint8_t  msb_rose;                  /* the phase's top bit went up         */
    uint8_t  noise_out;
} c64_voice_t;

typedef struct {
    c64_voice_t v[3];
    uint8_t  reg[32];
    uint8_t  model;
    uint16_t fc;
    uint8_t  res_filt, mode_vol;
    uint8_t  bus;                       /* last value written: reads of WO regs */
    uint32_t clk;                       /* sound made up to here               */
    uint32_t frac;                      /* 16.16 cycles to the next sample     */
    float    lp, bp;                    /* the filter                          */
    float    dc_x, dc_y;
    float    w0, q;
} c64_sid_t;

/* A SID register written, noted for the other core (c64_sid_defer). */
typedef struct {
    uint32_t clk;
    uint8_t  reg, val;
} c64_sidw_t;

/* The most a frame can write: one every four cycles, at 2 MHz. */
#define C64_SIDLOG_MAX  12288

typedef struct {
    uint8_t  pra, prb, ddra, ddrb;      /* output registers                    */
    uint8_t  ira, irb;                  /* latched inputs                      */
    uint16_t t1c, t1l, t2c;
    uint8_t  t2l;
    uint8_t  sr, acr, pcr, ifr, ier;
    uint8_t  t1_run, t2_run;
    uint32_t t1_at, t2_at;              /* the drive's clock of the underflows */
    uint8_t  ca1, cb1;                  /* input pin levels                    */
} c64_via_t;

/* A sprite, as the VIC follows it down the screen. */
typedef struct {
    uint8_t  mc, mcbase;
    uint8_t  dma, disp, exp_ff;
    uint32_t data;                      /* the 24 bits of this line            */
} c64_spr_t;

typedef struct {
    uint8_t  reg[0x40];
    uint16_t line;                      /* raster line                         */
    uint16_t irq_line;                  /* compare value                       */
    uint32_t line_clk;                  /* the clock at cycle 0 of this line   */
    uint8_t  line_cycles;               /* 63 PAL, 65 NTSC                     */
    uint16_t lines;                     /* 312 PAL, 263 NTSC                   */
    uint8_t  irq_flags, irq_mask;
    uint8_t  den_latch;                 /* DEN was set in line $30             */
    uint8_t  badline, stalled;
    uint8_t  display;                   /* display state (not idle)            */
    uint16_t vc, vcbase;
    uint8_t  rc;
    uint8_t  vborder, mborder;          /* the border flip-flops               */
    uint8_t  rendered;                  /* cycles of this line drawn           */
    uint8_t  vmli;                      /* the column of the video matrix      */
    uint8_t  spr_on;                    /* sprites shown on this line          */
    int16_t  spr_lo, spr_hi;            /* the x span they cover               */
    uint8_t  vbuf[40], cbuf[40];        /* the c-accesses of the last badline  */
    uint8_t  ss_coll, sb_coll;          /* collisions since the last read      */
    uint16_t bank;                      /* 0x0000, 0x4000, 0x8000, 0xC000      */
    c64_spr_t spr[8];
    uint8_t  frame_done;
    uint32_t frame;
} c64_vic_t;

/* The C128's 8563 VDC: 80 columns on a screen of its own. */
#define C128_VDC_W      640
#define C128_VDC_H      200

typedef struct {
    uint8_t  reg[38];
    uint8_t  sel;                       /* the register $D600 chose            */
    uint16_t update;                    /* R18/R19, where R31 reads and writes */
    uint8_t  dirty;
    uint8_t  blink;                     /* frames, for the cursor and blinking */
    uint8_t  cursor_on;
} c64_vdc_t;

/* The 1541. */
#define C64_D64_TRACKS   42
#define C64_GCR_MAX      7928           /* bytes in the longest track          */

typedef struct {
    c64_cpu_t cpu;
    c64_via_t via1, via2;
    uint8_t   ram[2048];
    uint32_t  clk;                      /* the drive's own clock, 1 MHz         */
    uint32_t  frac;                     /* 16.16 drive cycles per C64 cycle    */
    uint32_t  frac_acc;
    uint32_t  until;                    /* run the drive up to here            */
    uint32_t  c64_clk;                  /* the C64's time it is up to          */
    uint8_t   halftrack;                /* 2..84                               */
    uint8_t   stepper;
    uint32_t  head;                     /* byte under the head on the track    */
    uint32_t  rot_clk;                  /* when 'head' was right               */
    uint8_t   byte_ready, sync;
    uint8_t   motor, led;
    uint8_t   idle;                     /* asleep: nothing to do until ATN    */
    uint32_t  idle_lines;
    uint8_t   last_byte;
} c64_drive_t;

/* The virtual drive behind the KERNAL: up to 16 channels on device 8. */
typedef struct {
    uint8_t  open;
    uint8_t  write;
    uint8_t *buf;                       /* the file (read) or what came (write) */
    uint32_t len, pos, cap;
    char     name[20];
    uint8_t  block;                     /* a "#" buffer: 256 bytes, U1/U2/B-P   */
} c64_vchan_t;

#define C64_D71_LEN     349696          /* a .d71: 70 tracks, both sides        */

typedef struct c64 c64_t;
struct c64 {
    /* ---- what is saved in a snapshot starts here ---- */
    uint32_t    snap_magic;
    uint8_t     ram[65536];
    uint8_t     cram[1024];             /* colour RAM, low nibbles            */
    c64_cpu_t   cpu;
    uint32_t    clk;
    uint8_t     port_ddr, port_out;     /* the 6510's port at $00/$01          */
    uint8_t     port_fade;              /* the unused inputs' floating value  */
    c64_vic_t   vic;
    c64_cia_t   cia1, cia2;
    c64_sid_t   sid;
    uint8_t     irq;                    /* sources holding IRQ low             */
    uint8_t     nmi;                    /* sources holding NMI low             */
    uint8_t     kbd[8];                 /* pressed keys: column -> rows        */
    uint8_t     joy[2];                 /* port 1, port 2: C64J_* bits         */
    uint8_t     restore;
    /* the serial bus: what the C64 drives */
    uint8_t     iec_atn, iec_clk, iec_data;
    /* the cartridge's state */
    uint8_t     cart_bank, cart_game, cart_exrom, cart_reg;
    uint8_t     cart_ram[256];          /* EasyFlash's RAM at $DF00            */
    /* the datasette */
    uint8_t     tape_play, tape_motor;
    uint32_t    tape_pos;
    uint32_t    tape_next;              /* clock of the next pulse              */
    /* the drive */
    c64_drive_t drv;
    uint8_t     drv_on;                 /* the real 1541 is emulated           */
    uint8_t     model, sid_model;
    /* the C128 (c128_hw: the machine is one; c128: it is in its 128 mode) */
    uint8_t     c128_hw, c128;
    uint8_t     mmu[12];                /* CR, PCR A-D, MCR, RCR, P0L/H, P1L/H, VR */
    uint8_t     p0h_latch, p1h_latch;
    uint8_t     fast, half;             /* 2 MHz ($D030), the odd half cycle   */
    uint8_t     kext;                   /* $D02F: the three extra key columns  */
    uint8_t     kbd_ext[3];
    uint8_t     caps, key4080;          /* CAPS LOCK and 40/80 held down       */
    c64_vdc_t   vdc;
    cz80_t      z80;                    /* the C128's other CPU, for CP/M      */
    uint8_t     z80_on;                 /* the Z80 has the bus (MCR bit 0 low) */
    uint8_t     cpm;                    /* the Z80 took the bus back: CP/M runs */
    uint8_t     z80_half;
    uint8_t     ram1[65536];            /* the second bank                     */
    uint8_t     vram[65536];            /* the VDC's                           */
    uint32_t    snap_end;
    /* ---- the snapshot ends here ---- */

    /* ROMs (the app's memory) */
    uint8_t     basic[8192], kernal[8192], chargen[4096];
    uint8_t     kernal_orig[8192];
    uint8_t     d1541[16384];
    bool        have_basic, have_kernal, have_chargen, have_1541;
    /* the C128's ROMs: BASIC 7 low and high, its KERNAL (with the editor,
     * the monitor and the Z80's BIOS), its character ROM (8 KB) */
    uint8_t     basiclo[16384], basichi[16384], kernal128[16384], kernal128_orig[16384], chargen128[8192];
    bool        have_128;
    uint8_t     page_ff[256];           /* page $FF as read, with the MMU in it */
    /* the C128's maps as each MMU configuration makes them, kept: BASIC 7
     * goes back and forth between a few of them hundreds of times a frame */
    struct {
        uint32_t       key;             /* CR, RCR, P0, P1; 0: empty        */
        const uint8_t *roml, *romh;
        const uint8_t *ff_src;          /* what page $FF shows under the MMU */
        uint8_t       *ff_ram;
        const uint8_t *r[256];
        uint8_t       *w[256];
    }           maps[8];
    int         maps_next;
    uint8_t    *pg_ram[2][256];         /* the pages of each bank, for remapping */
    uint8_t    *zp, *stkp;              /* pages 0 and 1, where the MMU puts them */
    uint8_t    *ff_ram;                 /* where writes to page $FF go         */
    uint8_t     vdc_fb[C128_VDC_W * C128_VDC_H] __attribute__((aligned(4)));
    uint32_t    vdc_seq;                /* the VDC's picture changed            */
    bool        vic_hidden;             /* only the VDC is shown: the VIC's pixels
                                         * are not drawn (its counters, IRQs and
                                         * sprite collisions with the border go on) */

    /* the memory map: a page table for reads and one for writes; NULL
     * means the I/O handlers (or the processor port, in page 0) */
    const uint8_t **rmap;               /* the map in use: map_r/map_w, or one */
    uint8_t     **wmap;                 /* of the C128's kept below            */
    const uint8_t *map_r[256];
    uint8_t     *map_w[256];
    uint8_t      dummy[256];            /* writes that go nowhere              */
    const uint8_t *vmap[64];            /* the VIC's 16 KB                     */
    const uint8_t *dmap[256];           /* the drive's reads                   */

    /* events */
    uint32_t    next_ev;
    uint32_t    vic_ev;

    /* the picture */
    uint8_t    *fb;                     /* where the VIC draws: fb_own, or the app's
                                         * (C64_FB_W x C64_FB_H, set between frames) */
    uint8_t     fb_own[C64_FB_W * C64_FB_H] __attribute__((aligned(4)));
    uint8_t     lbuf[520] __attribute__((aligned(4)));             /* a line: colours, x + 8              */
    uint8_t     lfg[520] __attribute__((aligned(4)));              /* foreground pixels (priority, coll.) */
    uint16_t    first_line, last_line;  /* the lines shown                     */
    uint16_t    fb_h;

    /* the sound */
    int16_t     audio[C64_AUDIO_MAX];
    int         audio_n;
    uint32_t    audio_rate;
    uint32_t    sample_cycles;          /* 16.16 C64 cycles per sample         */
    /* the sound made later (c64_sid_defer): the writes of the frame running
     * (slog[slog_cur]) and of the one before, still to play, up to its
     * last clock; the shadow answers the reads meanwhile */
    c64_sidw_t *slog[2];
    int         slog_n[2];
    uint32_t    slog_end[2];
    int         slog_cur;
    bool        slog_pending;
    c64_sid_t   sidsh;

    /* the media */
    uint8_t     *disk;                  /* a .d64, as it is now                */
    uint32_t     disk_len;
    bool         disk_dirty;
    bool         disk_wp;
    uint8_t     *gcr;                   /* the tracks as GCR, C64_D64_TRACKS * C64_GCR_MAX */
    uint16_t     gcr_len[C64_D64_TRACKS * 2 + 2];
    bool         gcr_dirty;
    uint8_t     *tape;                  /* a .tap                              */
    uint32_t     tape_len;
    uint8_t      tape_ver;
    uint8_t     *t64;                   /* a .t64, read like a disk            */
    uint32_t     t64_len;
    uint8_t     *cart;                  /* the cartridge's banks: 8 KB each    */
    uint32_t     cart_len;
    uint16_t     cart_type;
    uint8_t      cart_banks;
    bool         cart_on;
    const uint8_t *roml, *romh;         /* the banks mapped now                */

    /* the virtual drive (fast load) */
    c64_vchan_t  vch[16];
    uint8_t      vd_listen, vd_talk, vd_sa;
    uint8_t      vd_cmd[64];
    int          vd_cmd_len;
    char         vd_status[48];
    int          vd_status_pos;
    bool         traps;                 /* the KERNAL is patched               */
    bool         trap_jt;               /* only LOAD, at $FFD5 (another KERNAL) */
    bool         trap128;               /* the C128's KERNAL: LOAD at $FFD5     */
    uint16_t     trap128_ser[8];        /* and its serial routines (0: none)    */

    /* typing for the user (autostart): fed into the keyboard buffer */
    char         feed[96];
    int          feed_pos;
    uint32_t     feed_wait;             /* frames to wait first                */
    uint8_t     *prg_inject;            /* a program to put in memory at READY */
    uint32_t     prg_len;
    bool         prg_run;

    /* counters for the app */
    uint32_t     frames;
    uint8_t      led;                   /* the drive's LED                     */
    bool         loading;               /* the tape or the drive is busy       */
};

/* ---------------------------------------------------------------------------
 * The API
 * ------------------------------------------------------------------------ */

/* Sets the machine up: ROMs NULL are missing (the KERNAL, BASIC and the
 * character ROM are needed to run; the 1541's only for the exact load). */
void c64_init(c64_t *m, const uint8_t *basic, const uint8_t *kernal, const uint8_t *chargen,
              const uint8_t *d1541, uint32_t audio_rate);
void c64_set_model(c64_t *m, int video, int sid);
/* The C128's ROMs (all four, or nothing changes), and whether the machine
 * is a C128 from the next reset on. */
bool c64_set_128_roms(c64_t *m, const uint8_t *basiclo, const uint8_t *basichi, const uint8_t *kernal,
                      const uint8_t *chargen);
void c64_set_machine(c64_t *m, bool c128);
/* The VDC's picture (m->vdc_fb, C128_VDC_W x C128_VDC_H, RGBI indices) up
 * to date; true when it changed. */
bool c128_vdc_render(c64_t *m);
void c64_reset(c64_t *m);
/* One frame: 312 (PAL) or 263 (NTSC) lines. The picture is in m->fb
 * (m->fb_h lines of C64_FB_W palette indices), the sound in m->audio. */
void c64_run_frame(c64_t *m);
/* The cycles of a frame and frames a second, for pacing. */
uint32_t c64_frame_cycles(const c64_t *m);
float    c64_frame_hz(const c64_t *m);

void c64_key(c64_t *m, int key, bool down);
void c64_keys_clear(c64_t *m);
void c64_joy(c64_t *m, int port, uint8_t bits);     /* port 0 or 1 */

/* The exact load: the 1541's processor and disk. false without its ROM. */
bool c64_true_drive(c64_t *m, bool on);

/* Media. The data is copied into the machine's own memory (PSRAM through
 * c64_alloc, which the app sets). */
/* A .d64 (35 or 40 tracks) or a .d71 (the 1571's two sides, 70 tracks). */
bool c64_attach_d64(c64_t *m, const uint8_t *data, uint32_t len);
void c64_detach_disk(c64_t *m);
bool c64_attach_t64(c64_t *m, const uint8_t *data, uint32_t len);
bool c64_attach_tap(c64_t *m, const uint8_t *data, uint32_t len);
void c64_tape_play(c64_t *m, bool play);
bool c64_attach_crt(c64_t *m, const uint8_t *data, uint32_t len, char *err, size_t errlen);
void c64_detach_crt(c64_t *m);
/* Puts a program in memory at the next READY and types RUN. */
bool c64_load_prg(c64_t *m, const uint8_t *data, uint32_t len, bool run);
/* Types LOAD"*",8,1 and RUN (a disk), or LOAD and RUN (a tape). */
void c64_autostart_disk(c64_t *m);
void c64_autostart_tape(c64_t *m);
void c64_type(c64_t *m, const char *text, uint32_t wait_frames);
/* The disk as it is now (written by the C64), and whether it changed. */
const uint8_t *c64_disk_image(c64_t *m, uint32_t *len);

/* The disk's directory, for the app's list: up to max names (16 chars,
 * PETSCII as ASCII), returns how many. */
int  c64_d64_dir(const uint8_t *d64, uint32_t len, char names[][17], int max);
/* The disk boots by itself on a C128 (a "CBM" boot sector: CP/M's does). */
bool c64_d64_bootable(const uint8_t *d64, uint32_t len);

/* Snapshots: the whole machine (not the ROMs nor the media's data). */
size_t c64_state_size(void);
void   c64_state_save(const c64_t *m, uint8_t *out);
bool   c64_state_load(c64_t *m, const uint8_t *in, size_t len);

/* Memory for the media (PSRAM on the board); free() releases it. */
extern void *(*c64_alloc)(size_t n);

/* ---------------------------------------------------------------------------
 * Between the parts (not for the app)
 * ------------------------------------------------------------------------ */
uint8_t c64_io_read(c64_t *m, uint16_t a);
void    c64_io_write(c64_t *m, uint16_t a, uint8_t v);
void    c64_mem_remap(c64_t *m);
void    c64_vic_remap(c64_t *m);
void    c128_reset(c64_t *m);
void    c128_remap(c64_t *m);
uint8_t c128_io_read(c64_t *m, uint16_t a);
bool    c128_io_write(c64_t *m, uint16_t a, uint8_t v);
uint8_t c128_vdc_read(c64_t *m, uint8_t r);
void    c128_vdc_write(c64_t *m, uint8_t r, uint8_t v);
void    c128_vdc_reset(c64_t *m);
void    c128_z80_run(c64_t *m);
void    c64_cpu_run(c64_t *m);
void    c64_sched(c64_t *m);
bool    c64_trap(c64_t *m, uint16_t pc);

void    c64_vic_reset(c64_t *m);
void    c64_vic_sched(c64_t *m);
void    c64_vic_event(c64_t *m);
void    c64_vic_catch_up(c64_t *m);
uint8_t c64_vic_read(c64_t *m, uint8_t r);
void    c64_vic_write(c64_t *m, uint8_t r, uint8_t v);

void    c64_cia_reset(c64_cia_t *c);
uint8_t c64_cia_read(c64_t *m, int n, uint8_t r);
void    c64_cia_write(c64_t *m, int n, uint8_t r, uint8_t v);
void    c64_cia_event(c64_t *m, int n);
uint32_t c64_cia_next(c64_t *m, int n);
void    c64_cia_tod_tick(c64_t *m, int n);
void    c64_cia_flag(c64_t *m, int n);

void    c64_sid_reset(c64_sid_t *s, int model);
void    c64_sid_rate(c64_t *m);
uint8_t c64_sid_read(c64_t *m, uint8_t r);
void    c64_sid_write(c64_t *m, uint8_t r, uint8_t v);
void    c64_sid_catch_up(c64_t *m);
/* The sound made on another core: c64_sid_defer() with two logs of
 * C64_SIDLOG_MAX (NULL, NULL: made in the frame again). Then each frame,
 * c64_sid_play() - on the other core, while c64_run_frame() runs the next -
 * makes the previous frame's sound into m->audio, and c64_sid_frame_end(),
 * once both are done, hands the frame just run over. c64_sid_flush() brings
 * the SID up to the clock (a snapshot, a reset: the core does it itself
 * where it needs to; the app before c64_state_save). */
void    c64_sid_defer(c64_t *m, c64_sidw_t *log0, c64_sidw_t *log1);
void    c64_sid_play(c64_t *m);
void    c64_sid_frame_end(c64_t *m);
void    c64_sid_flush(c64_t *m);

void    c64_drive_reset(c64_t *m);
void    c64_drive_reset_maps(c64_t *m);
void    c64_drive_sync(c64_t *m);
void    c64_drive_gcr(c64_t *m);
void    c64_drive_flush(c64_t *m);
void    c64_iec_changed(c64_t *m);
uint8_t c64_iec_read(c64_t *m);

void    c64_vdrive_reset(c64_t *m);
void    c64_traps_apply(c64_t *m);

void    c64_tape_event(c64_t *m);
void    c64_tape_motor(c64_t *m);
void    c64_cart_reset(c64_t *m);
uint8_t c64_cart_io_read(c64_t *m, uint16_t a);
void    c64_cart_io_write(c64_t *m, uint16_t a, uint8_t v);
void    c64_feed_frame(c64_t *m);

/* IRQ / NMI sources */
enum { C64_IRQ_VIC = 1, C64_IRQ_CIA1 = 2, C64_IRQ_CART = 4 };
enum { C64_NMI_CIA2 = 1, C64_NMI_RESTORE = 2, C64_NMI_CART = 4 };

static inline void c64_irq_set(c64_t *m, uint8_t src, bool on)
{
    if (on) m->irq |= src;
    else m->irq &= (uint8_t)~src;
}

static inline void c64_nmi_set(c64_t *m, uint8_t src, bool on)
{
    if (on) m->nmi |= src;
    else m->nmi &= (uint8_t)~src;
}

/* "a is at or after b" on the wrapping clock */
static inline bool c64_after(uint32_t a, uint32_t b) { return (int32_t)(a - b) >= 0; }
