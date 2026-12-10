/*
 * P4OS - TI-99/4A: the machine.
 *
 *   ti_cpu.c    the TMS9900, an instruction at a time, with the console's
 *               wait states on every access outside its 16-bit memory
 *   ti_mach.c   the memory map, the GROMs, the cartridge's banks (a ROM's
 *               banks, GROMs, a MiniMemory's RAM), the CRU and the TMS9901
 *               (keyboard, joysticks, interrupts, timer), the 32K
 *               expansion, a frame of the machine
 *   ti_vdp.c    the TMS9918A: its four modes and sprites, a line at a time
 *   ti_snd.c    the TMS9919 (an SN76489): three tones and the noise
 *   ti_fdc.c    TI's disk controller card: its FD1771 and three drives of
 *               .dsk images (sector dumps)
 *   ti_state.c  the whole machine kept and brought back
 *   ti_type.c   typing by itself (the console's menu, a cartridge's)
 *
 * Nothing here knows of LVGL, the HAL or files: the machine is handed the
 * system ROMs, a cartridge and disks as bytes, runs a frame when asked,
 * and leaves a picture (one byte a pixel, the VDP's 16 colours) and the
 * frame's sound behind. tools/tihost.c builds the same files on the Mac.
 *
 * Timing is by the CPU's clock (3 MHz), counted from the frame's start.
 * Each instruction costs its cycles from the TMS9900's data manual, and
 * each memory access outside the console ROM and the scratchpad RAM four
 * more (the 8-bit multiplexer's wait states); GROM accesses cost what the
 * slow GROMs make the CPU wait. A frame is 262 lines of 191 cycles; the
 * VDP draws each line as the CPU's clock passes it, and raises its
 * interrupt as line 192 begins.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* the picture: the 256x192 screen and a border around it */
#define TI_BORDER_X     24
#define TI_BORDER_Y     24
#define TI_FB_W         (256 + 2 * TI_BORDER_X)    /* 304 */
#define TI_FB_H         (192 + 2 * TI_BORDER_Y)    /* 240 */

#define TI_CLOCK        3000000
#define TI_LINE_CYC     191
#define TI_LINES        262
#define TI_FRAME_CYC    (TI_LINE_CYC * TI_LINES)   /* 50042: 59.95 frames a second */

#define TI_AUDIO_RATE   48000
#define TI_AUDIO_MAX    1024                       /* samples a frame, at most (801) */

/* the sizes of the system ROMs */
#define TI_ROM_SIZE     8192                       /* the console's CPU ROM        */
#define TI_GROM_SIZE    24576                      /* GROMs 0-2, 8K slots           */
#define TI_DSR_SIZE     8192                       /* the disk controller's DSR     */
#define TI_SPEECH_SIZE  32768                      /* the speech synthesizer's ROM  */

/* ---------------------------------------------------------------------------
 * The keyboard: eight columns (as the 9901's P2-P4 select them) of eight
 * rows (the 9901's INT3-INT10). Columns 6 and 7 are the two joysticks.
 * A key is its column times 8 plus its row.
 * ------------------------------------------------------------------------ */
#define TI_KEY(col, row) ((uint8_t)((col) * 8 + (row)))
enum {
    TIK_EQUALS = TI_KEY(0, 0), TIK_SPACE = TI_KEY(0, 1), TIK_ENTER = TI_KEY(0, 2),
    TIK_FCTN = TI_KEY(0, 4), TIK_SHIFT = TI_KEY(0, 5), TIK_CTRL = TI_KEY(0, 6),
    TIK_PERIOD = TI_KEY(1, 0), TIK_L = TI_KEY(1, 1), TIK_O = TI_KEY(1, 2), TIK_9 = TI_KEY(1, 3),
    TIK_2 = TI_KEY(1, 4), TIK_S = TI_KEY(1, 5), TIK_W = TI_KEY(1, 6), TIK_X = TI_KEY(1, 7),
    TIK_COMMA = TI_KEY(2, 0), TIK_K = TI_KEY(2, 1), TIK_I = TI_KEY(2, 2), TIK_8 = TI_KEY(2, 3),
    TIK_3 = TI_KEY(2, 4), TIK_D = TI_KEY(2, 5), TIK_E = TI_KEY(2, 6), TIK_C = TI_KEY(2, 7),
    TIK_M = TI_KEY(3, 0), TIK_J = TI_KEY(3, 1), TIK_U = TI_KEY(3, 2), TIK_7 = TI_KEY(3, 3),
    TIK_4 = TI_KEY(3, 4), TIK_F = TI_KEY(3, 5), TIK_R = TI_KEY(3, 6), TIK_V = TI_KEY(3, 7),
    TIK_N = TI_KEY(4, 0), TIK_H = TI_KEY(4, 1), TIK_Y = TI_KEY(4, 2), TIK_6 = TI_KEY(4, 3),
    TIK_5 = TI_KEY(4, 4), TIK_G = TI_KEY(4, 5), TIK_T = TI_KEY(4, 6), TIK_B = TI_KEY(4, 7),
    TIK_SLASH = TI_KEY(5, 0), TIK_SEMI = TI_KEY(5, 1), TIK_P = TI_KEY(5, 2), TIK_0 = TI_KEY(5, 3),
    TIK_1 = TI_KEY(5, 4), TIK_A = TI_KEY(5, 5), TIK_Q = TI_KEY(5, 6), TIK_Z = TI_KEY(5, 7),
    TIK_ALPHA = 0xFE,               /* ALPHA LOCK: not in the matrix, a latch of its own */
    TIK_NONE = 0xFF,
};
/* a joystick's rows (columns 6 and 7) */
enum { TI_J_FIRE = 1, TI_J_LEFT = 2, TI_J_RIGHT = 4, TI_J_DOWN = 8, TI_J_UP = 16 };

/* ---------------------------------------------------------------------------
 * The parts
 * ------------------------------------------------------------------------ */
typedef struct {
    uint16_t pc, wp, st;
    uint8_t  idle;                  /* IDLE: waiting for an interrupt          */
    uint8_t  no_int;                /* the last instruction leaves no room for one */
} ti_cpu_t;

typedef struct {
    uint8_t  vram[16384];
    uint8_t  reg[8];
    uint8_t  status;
    uint8_t  latch;                 /* the first byte written to the address port */
    uint8_t  ff;                    /* it is waiting for the second              */
    uint8_t  buf;                   /* the read-ahead byte                       */
    uint16_t addr;
} ti_vdp_t;

typedef struct {
    uint16_t period[4];             /* the three tones' and the noise's        */
    uint16_t cnt[4];
    uint8_t  vol[4];                /* attenuation, 0 loud .. 15 off            */
    uint8_t  out[4];
    uint8_t  latch;                 /* the register the last first byte chose   */
    uint8_t  noise;                 /* the noise's control: white (4) and rate  */
    uint16_t lfsr;
    uint32_t frac;                  /* chip counts owed, fixed point            */
} ti_snd_t;

typedef struct {
    uint16_t addr;                  /* the next byte's address                  */
    uint8_t  buf;                   /* the byte prefetched                      */
    uint8_t  ff;                    /* the address's second byte is next        */
} ti_grom_t;

typedef struct {
    uint8_t  clock_mode;
    uint16_t mask;                  /* the interrupts enabled (bits 1-15)       */
    uint16_t clock;                 /* the clock register (14 bits)             */
    uint16_t decr;                  /* the decrementer                          */
    uint16_t read_latch;            /* what clock mode reads back               */
    uint8_t  timer_int;
    uint16_t pout;                  /* P0-P15 as written                        */
    int32_t  acc;                   /* cycles toward the next decrement         */
    int32_t  at;                    /* the CPU's clock it has been brought up to */
} ti_9901_t;

/* cartridges: how a write into >6000->7FFF chooses the ROM's bank */
enum {
    TI_CART_NONE = 0,
    TI_CART_ROM,                    /* banks chosen by the address written: >6000 + 2n is bank n */
    TI_CART_ROM_INV,                /* the same, numbered backwards (the 74LS379 boards) */
    TI_CART_MINIMEM,                /* 4K of ROM and 4K of RAM at >7000          */
};

typedef struct {
    uint8_t  type;                  /* TI_CART_*                                 */
    uint8_t *rom;                   /* the CPU ROM: banks of 8K                  */
    uint32_t banks;                 /* a power of two                            */
    uint32_t bank;
    uint8_t *grom;                  /* GROMs 3-7: the bytes from GROM >6000      */
    uint32_t grom_len;
    uint8_t *ram;                   /* MiniMemory: 4K at >7000                   */
    bool     ram_dirty;
} ti_cart_t;

typedef struct ti_fdc ti_fdc_t;

/* ---------------------------------------------------------------------------
 * The machine
 * ------------------------------------------------------------------------ */
typedef struct ti_mach {
    ti_cpu_t   cpu;
    int32_t    clk;                 /* CPU cycles since the frame began          */

    /* memory: 8K pages, direct pointers where the page is plain memory */
    const uint8_t *rdp[8];
    uint8_t   *wrp[8];
    uint8_t    wait[8];
    uint8_t    scratch[256];
    uint8_t   *ram32;               /* the 32K expansion: 8K low, then 24K high  */
    bool       has_32k;
    const uint8_t *rom;             /* the console's 8K                          */
    const uint8_t *grom;            /* GROMs 0-2                                 */
    ti_cart_t  cart;
    uint8_t    open_bus[8192];      /* an empty page reads 0                     */

    ti_vdp_t   vdp;
    ti_snd_t   snd;
    ti_grom_t  gr;
    ti_9901_t  t9901;
    bool       intreq;              /* the 9901's line to the CPU                */
    bool       vdp_int;             /* the VDP's line to the 9901                */

    /* the keyboard and joysticks, from outside */
    uint8_t    keys[8];             /* a column's rows held (bit = row)          */
    uint8_t    joy[2];              /* TI_J_*                                    */
    bool       alpha_lock;          /* ALPHA LOCK down                           */

    /* the disk controller card */
    const uint8_t *dsr_disk;        /* its ROM (NULL: no card)                   */
    bool       dsr_on;              /* CRU >1100 bit 0: its ROM at >4000          */
    ti_fdc_t  *fdc;

    /* the picture */
    uint8_t   *fb;                  /* TI_FB_W x TI_FB_H colour indices          */
    int        line;                /* the VDP's line now                        */
    uint32_t   frames;
    uint8_t    lbuf[256 + 64];      /* a line's pixels while drawn               */

    /* the sound */
    int16_t    pcm[TI_AUDIO_MAX];
    int        pcm_n;
    int64_t    snd_half;            /* half-cycles of sound done this frame       */
    int        snd_vol[16];

    /* the keyboard's columns the program has read (a bit each), for
     * typing by itself: a key is let go once it has been seen */
    uint8_t    cols_read;
} ti_mach_t;

/* the machine's memory and picture, in PSRAM by the caller */
bool ti_mach_alloc(ti_mach_t *m, uint8_t *fb);
void ti_mach_free(ti_mach_t *m);
/* the console's ROMs (kept by the caller while the machine runs); the
 * disk card's DSR (NULL: no card) */
void ti_mach_setup(ti_mach_t *m, const uint8_t *rom, const uint8_t *grom, const uint8_t *dsr_disk, bool has_32k);
/* power on again: memory as a cold machine leaves it, the CPU at its reset vector */
void ti_mach_reset(ti_mach_t *m);
/* one frame: 262 lines */
void ti_mach_frame(ti_mach_t *m);
/* the key's state (TIK_*) */
void ti_key_set(ti_mach_t *m, uint8_t key, bool down);

/* the CPU (ti_cpu.c) */
void ti_cpu_reset(ti_mach_t *m);
void ti_cpu_run(ti_mach_t *m, int32_t until);

/* the VDP (ti_vdp.c) */
void    ti_vdp_reset(ti_vdp_t *v);
uint8_t ti_vdp_read(ti_mach_t *m, bool status);
void    ti_vdp_write(ti_mach_t *m, bool ctrl, uint8_t v);
void    ti_vdp_line(ti_mach_t *m, int line);
/* the mode on the screen */
int     ti_vdp_mode(const ti_vdp_t *v);     /* 0 graphics I, 1 text, 2 multicolour, 3 bitmap */

/* the sound (ti_snd.c) */
void ti_snd_reset(ti_snd_t *s);
void ti_snd_write(ti_mach_t *m, uint8_t v);
/* brings the sound up to the CPU's clock */
void ti_snd_sync(ti_mach_t *m);
/* the frame's samples are done: what is left goes to the next */
void ti_snd_frame_end(ti_mach_t *m);

/* the GROMs and the memory-mapped ports (ti_mach.c) */
uint16_t ti_rd16_slow(ti_mach_t *m, uint16_t a);
void     ti_wr16_slow(ti_mach_t *m, uint16_t a, uint16_t v);
int      ti_cru_read(ti_mach_t *m, uint16_t bit);
void     ti_cru_write(ti_mach_t *m, uint16_t bit, int v);
void     ti_int_update(ti_mach_t *m);
/* the pages' pointers again, after a bank or the DSR changed */
void     ti_map(ti_mach_t *m);

/* cartridges (ti_mach.c): the files of one, as bytes; they become the
 * machine's (freed with it). rom: the CPU ROM (C, and D for a second bank),
 * inverted: its banks numbered backwards; grom: from GROM >6000. */
bool ti_cart_insert(ti_mach_t *m, uint8_t *rom, uint32_t rom_len, bool inverted, uint8_t *grom, uint32_t grom_len,
                    bool minimem);
void ti_cart_remove(ti_mach_t *m);

/* the state (ti_state.c): the machine's, its cartridge's RAM and banks,
 * the disk controller's (not the disks: they are files of their own) */
size_t ti_state_size(void);
void   ti_state_save(const ti_mach_t *m, uint8_t *out);
bool   ti_state_load(ti_mach_t *m, const uint8_t *in, size_t len);

/* the disk controller (ti_fdc.c) */
ti_fdc_t *ti_fdc_new(void);
void      ti_fdc_free(ti_fdc_t *f);
void      ti_fdc_reset(ti_fdc_t *f);
/* a .dsk image into a drive (0..2): it becomes the controller's, and its
 * buffer must hold TI_DSK_CAP bytes (formatting can make a single-sided
 * disk double); NULL empties the drive */
#define TI_DSK_CAP (2 * 40 * 9 * 256)
bool      ti_fdc_insert(ti_fdc_t *f, int drive, uint8_t *img, size_t len);
bool      ti_fdc_has_disk(const ti_fdc_t *f, int drive);
/* the image as it is now, and whether the machine wrote to it */
const uint8_t *ti_fdc_image(const ti_fdc_t *f, int drive, size_t *len);
bool      ti_fdc_dirty(const ti_fdc_t *f, int drive);
void      ti_fdc_clean(ti_fdc_t *f, int drive);
/* a blank, formatted disk (double sided, 360 sectors a side) with a name */
uint8_t  *ti_fdc_blank(const char *name, size_t *len, void *(*alloc)(size_t));
/* the drive's light: it was used in the last second */
int       ti_fdc_busy_drive(const ti_fdc_t *f);
uint8_t   ti_fdc_read(ti_fdc_t *f, int reg);
void      ti_fdc_write(ti_fdc_t *f, int reg, uint8_t v);
int       ti_fdc_cru_read(ti_fdc_t *f, int bit);
void      ti_fdc_cru_write(ti_fdc_t *f, int bit, int v);
void      ti_fdc_frame(ti_fdc_t *f);
size_t    ti_fdc_state_size(void);
void      ti_fdc_state_save(const ti_fdc_t *f, uint8_t *out);
void      ti_fdc_state_load(ti_fdc_t *f, const uint8_t *in);
