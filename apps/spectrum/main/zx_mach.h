/*
 * P4OS - ZX Spectrum: the machine.
 *
 *   zx_z80.c    the Z80, an instruction at a time, with the Spectrum's
 *               memory contention in every access
 *   zx_mach.c   memory and paging, the ULA (picture, border, keyboard,
 *               beeper, floating bus), the ports, a frame of the machine
 *   zx_ay.c     the AY-3-8912 of the 128K and later
 *   zx_tape.c   .tap and .tzx as pulses on the EAR input, and the ROM
 *               loader's trap for the fast load
 *   zx_fdc.c    the +3's disk controller (a uPD765) and its .dsk images
 *   zx_snap.c   .z80 and .sna snapshots, and the app's own saved state
 *
 * Nothing here knows of LVGL, the HAL or files: the machine is handed
 * memory and bytes, runs a frame when asked, and leaves a picture (one
 * byte a pixel, the Spectrum's 16 colours) and the frame's sound behind.
 * tools/zxhost.c builds the same files on the Mac to test them.
 *
 * Timing is by T-states, the CPU's clock, counted from the frame's
 * interrupt. The CPU runs an instruction at a time; each memory and port
 * access adds the ULA's contention delay of the moment, as the real
 * machine stretches the CPU's clock while it reads the screen. The
 * picture is drawn a character cell (8 pixels, 4 T-states) at a time, as
 * far as the CPU's clock has got whenever something it shows changes (a
 * write to the screen, the border, the screen's bank): so the border
 * stripes of a loader and the games that change the colours while the
 * beam is passing come out as on the real thing.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* the picture: the 256x192 paper and 48 pixels of border around it */
#define ZX_BORDER       48
#define ZX_FB_W         (256 + 2 * ZX_BORDER)       /* 352 */
#define ZX_FB_H         (192 + 2 * ZX_BORDER)       /* 288 */
#define ZX_CELLS_X      (ZX_FB_W / 8)               /* 44  */

#define ZX_AUDIO_RATE   48000
#define ZX_AUDIO_MAX    1024                        /* samples a frame, at most */

typedef enum {
    ZX_48K = 0, ZX_128K, ZX_PLUS2, ZX_PLUS2A, ZX_PLUS3, ZX_MODEL_N
} zx_model_t;

/* joysticks: how a stick reaches the machine */
enum { ZX_JOY_KEMPSTON = 0, ZX_JOY_SINCLAIR1, ZX_JOY_SINCLAIR2, ZX_JOY_CURSOR, ZX_JOY_QAOP, ZX_JOY_N };
/* the stick's bits, as Kempston's port has them */
enum { ZX_J_RIGHT = 1, ZX_J_LEFT = 2, ZX_J_DOWN = 4, ZX_J_UP = 8, ZX_J_FIRE = 16 };

/* A key of the Spectrum: its half-row (0..7, as the port's high byte
 * selects them: CAPS..V, A..G, Q..T, 1..5, 0..6, P..Y, ENTER..H, SPACE..B)
 * times 8, plus its bit (0..4). */
#define ZX_KEY(row, bit) ((uint8_t)((row) * 8 + (bit)))
enum {
    ZXK_CAPS = ZX_KEY(0, 0), ZXK_Z = ZX_KEY(0, 1), ZXK_X = ZX_KEY(0, 2), ZXK_C = ZX_KEY(0, 3), ZXK_V = ZX_KEY(0, 4),
    ZXK_A = ZX_KEY(1, 0), ZXK_S = ZX_KEY(1, 1), ZXK_D = ZX_KEY(1, 2), ZXK_F = ZX_KEY(1, 3), ZXK_G = ZX_KEY(1, 4),
    ZXK_Q = ZX_KEY(2, 0), ZXK_W = ZX_KEY(2, 1), ZXK_E = ZX_KEY(2, 2), ZXK_R = ZX_KEY(2, 3), ZXK_T = ZX_KEY(2, 4),
    ZXK_1 = ZX_KEY(3, 0), ZXK_2 = ZX_KEY(3, 1), ZXK_3 = ZX_KEY(3, 2), ZXK_4 = ZX_KEY(3, 3), ZXK_5 = ZX_KEY(3, 4),
    ZXK_0 = ZX_KEY(4, 0), ZXK_9 = ZX_KEY(4, 1), ZXK_8 = ZX_KEY(4, 2), ZXK_7 = ZX_KEY(4, 3), ZXK_6 = ZX_KEY(4, 4),
    ZXK_P = ZX_KEY(5, 0), ZXK_O = ZX_KEY(5, 1), ZXK_I = ZX_KEY(5, 2), ZXK_U = ZX_KEY(5, 3), ZXK_Y = ZX_KEY(5, 4),
    ZXK_ENTER = ZX_KEY(6, 0), ZXK_L = ZX_KEY(6, 1), ZXK_K = ZX_KEY(6, 2), ZXK_J = ZX_KEY(6, 3), ZXK_H = ZX_KEY(6, 4),
    ZXK_SPACE = ZX_KEY(7, 0), ZXK_SYM = ZX_KEY(7, 1), ZXK_M = ZX_KEY(7, 2), ZXK_N = ZX_KEY(7, 3), ZXK_B = ZX_KEY(7, 4),
    ZXK_NONE = 0xFF,
};

/* ---------------------------------------------------------------------------
 * The CPU's registers
 * ------------------------------------------------------------------------ */
typedef union {
    uint16_t w;
    struct { uint8_t l, h; } b;         /* little-endian hosts: the P4 and the Mac */
} zx_pair_t;

typedef struct {
    zx_pair_t af, bc, de, hl;
    zx_pair_t af_, bc_, de_, hl_;
    zx_pair_t ix, iy, sp, pc, wz;       /* wz: MEMPTR, the hidden address latch */
    uint8_t   i, r, r7;                 /* r: the counting 7 bits; r7 its bit 7 */
    uint8_t   iff1, iff2, im;
    uint8_t   halted;
    uint8_t   ei;                       /* the last instruction was EI: no interrupt yet */
    uint8_t   q, q_prev;                /* the flags the last instruction set (SCF/CCF) */
} zx_cpu_t;

/* ---------------------------------------------------------------------------
 * The AY-3-8912
 * ------------------------------------------------------------------------ */
typedef struct {
    uint8_t  reg[16];
    uint8_t  sel;
    uint16_t tone_cnt[3];
    uint8_t  tone_out[3];
    uint16_t noise_cnt;
    uint32_t lfsr;
    uint32_t env_cnt;
    uint8_t  env_step, env_hold, env_alt, env_att, env_vol;
} zx_ay_t;

/* ---------------------------------------------------------------------------
 * The machine
 * ------------------------------------------------------------------------ */
typedef struct zx_tape zx_tape_t;
typedef struct zx_fdc zx_fdc_t;

typedef struct zx_mach {
    zx_cpu_t  cpu;
    uint32_t  t;                    /* T-states since the frame's interrupt  */

    /* the model's timing */
    zx_model_t model;
    uint32_t  frame_t;              /* T-states a frame                      */
    uint32_t  line_t;               /* T-states a line                       */
    uint32_t  int_len;              /* how long the interrupt is held        */
    uint32_t  cont_t;               /* the first contended T-state           */
    uint32_t  paper_t;              /* the paper's first cell                */
    uint32_t  clock;                /* T-states a second                     */
    bool      io_cont;              /* 48K/128K: ports and idle cycles contend */
    uint8_t  *ctab;                 /* the delay at each T-state of the frame */

    /* memory: 16K slots, read and write pointers, the contended ones */
    uint8_t  *rd[4];
    uint8_t  *wr[4];
    uint8_t   cont[4];
    uint8_t   scr[4];               /* the slot holds the bank on screen     */
    uint8_t  *ram;                  /* 8 banks of 16K                        */
    uint8_t  *junk;                 /* where writes to ROM go                */
    const uint8_t *rom[4];
    uint8_t   p7ffd, p1ffd;
    bool      paging_locked;
    uint8_t   rom_now;              /* the ROM bank paged at 0x0000          */

    /* the ULA */
    uint8_t   border;
    uint8_t   port_fe;              /* the last byte written to 0xFE         */
    uint8_t   keys[8];              /* the half-rows, a 0 bit pressed        */
    uint8_t   joy;                  /* ZX_J_* held                           */
    uint8_t   joy_type;             /* ZX_JOY_*                              */
    bool      issue2;

    /* the picture */
    uint8_t  *fb;                   /* ZX_FB_W x ZX_FB_H colour indices      */
    uint32_t  vid_t;                /* when the next cell is drawn           */
    int       vid_row, vid_col;
    uint8_t   flash;                /* 0 or 0xFF: the flashing cells swapped */
    uint32_t  frames;
    bool      screen_dirty;         /* something on screen changed this frame */

    /* the sound: the beeper's level and the AY, integrated per sample */
    zx_ay_t   ay;
    bool      has_ay;
    int16_t  *pcm;                  /* this frame's samples                  */
    int       pcm_n;
    uint32_t  snd_t;                /* T-state the samples have reached      */
    uint32_t  snd_start, snd_next;  /* the sample being summed: its T-states */
    uint32_t  snd_frac;             /* 16.16 T-states left over, Bresenham   */
    uint32_t  t_per_sample;         /* 16.16                                 */
    int32_t   snd_acc;              /* the sample's sum so far (level * T)   */
    int32_t   beep_level;
    int32_t   ay_level;             /* the AY's mean over the last sample    */
    uint8_t   ay_sub;               /* T-states into the AY's tick (16 each) */
    bool      tape_sound;           /* the tape's level is heard             */

    /* the tape and the disk */
    zx_tape_t *tape;
    bool      fast_load;            /* the ROM's loader is trapped           */
    uint32_t  tape_reads;           /* reads of the EAR this frame           */
    zx_fdc_t *fdc;

    /* counting */
    uint64_t  cycles;
    uint32_t  traps;
} zx_mach_t;

/* The ROMs a model needs: 16K banks, 1 (48K), 2 (128K, +2) or 4 (+2A, +3). */
int  zx_rom_banks(zx_model_t m);
const char *zx_model_name(zx_model_t m);

/* Sets the machine up for a model (it has its memory already: ram 128K,
 * junk 16K, fb, ctab and pcm, from zx_mach_alloc) and resets it. */
bool zx_mach_alloc(zx_mach_t *m);
void zx_mach_free(zx_mach_t *m);
void zx_mach_setup(zx_mach_t *m, zx_model_t model, const uint8_t *const *rom);
void zx_mach_reset(zx_mach_t *m);
/* One frame: runs until the next interrupt, finishes the picture and the
 * frame's sound (m->pcm, m->pcm_n samples). */
void zx_mach_frame(zx_mach_t *m);
/* The ports and paging, for the snapshots. */
void zx_mach_page(zx_mach_t *m);
void zx_mach_out(zx_mach_t *m, uint16_t port, uint8_t v);
/* the keyboard: a key down or up (ZXK_*) */
static inline void zx_key(zx_mach_t *m, uint8_t k, bool down)
{
    if (k == ZXK_NONE) return;
    uint8_t bit = (uint8_t)(1u << (k & 7));
    if (down) m->keys[k >> 3] &= (uint8_t)~bit;
    else m->keys[k >> 3] |= bit;
}
static inline void zx_keys_clear(zx_mach_t *m)
{
    for (int i = 0; i < 8; i++) m->keys[i] = 0x1F;
}

/* ---------------------------------------------------------------------------
 * What the CPU calls (zx_mach.c)
 * ------------------------------------------------------------------------ */
uint8_t zx_port_in(zx_mach_t *m, uint16_t port);
void    zx_port_out(zx_mach_t *m, uint16_t port, uint8_t v);
void    zx_vid_catchup(zx_mach_t *m, uint32_t t);
void    zx_snd_run(zx_mach_t *m, uint32_t t);
void    zx_beep_update(zx_mach_t *m);
/* the ROM's loader reached: the fast load's chance (zx_tape.c) */
bool    zx_tape_trap(zx_mach_t *m);

/* The CPU (zx_z80.c) */
void zx_cpu_reset(zx_cpu_t *c);
/* Runs instructions until m->t reaches 'until' (taking the frame's
 * interrupt when it is due). */
void zx_cpu_run(zx_mach_t *m, uint32_t until);

/* The tape (zx_tape.c): edges on the EAR input up to T-state t */
bool    zx_tape_playing(const zx_tape_t *tp);
void    zx_tape_advance(zx_mach_t *m, uint32_t t);
uint8_t zx_tape_level(const zx_tape_t *tp);
void    zx_tape_frame_end(zx_mach_t *m);

/* The +3's disk controller (zx_fdc.c) */
uint8_t zx_fdc_status(zx_fdc_t *f);
uint8_t zx_fdc_read(zx_fdc_t *f);
void    zx_fdc_write(zx_fdc_t *f, uint8_t v);
void    zx_fdc_motor(zx_fdc_t *f, bool on);

/* The AY (zx_ay.c) */
void    zx_ay_reset(zx_ay_t *ay);
void    zx_ay_write(zx_ay_t *ay, uint8_t reg, uint8_t v);
uint8_t zx_ay_read(const zx_ay_t *ay);
/* Advances the AY by 'n' of its ticks (CPU clock / 16), returns the sum of
 * its output over them (0..n*3*ZX_AY_MAX). */
int32_t zx_ay_ticks(zx_ay_t *ay, int n);
#define ZX_AY_MAX 4095
