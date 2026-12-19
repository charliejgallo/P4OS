/*
 * P4OS - DOS: the PC itself, which knows nothing of the app around it.
 *
 *   xt_cpu.c     the 8088, or a 286 in real mode (the 80186's instructions
 *                and the 286's way with the flags)
 *   xt_mach.c    memory, the ports, the 8259 interrupt controllers, the
 *                8253 timer, the keyboard, the CMOS clock, the DMA's channel
 *                for the Sound Blaster, the game port, COM1 with a serial
 *                mouse on it; and the run loop, a video frame at a time
 *   xt_bios.c    the BIOS, written in C: each interrupt of the ROM is a
 *                small stub that traps into it (the F1 opcode, only from
 *                the ROM's segment); the boot
 *   xt_video.c   CGA, EGA, VGA and Hercules: their registers, memory and
 *                the picture each frame; the video BIOS (INT 10h)
 *   xt_disk.c    disks: floppy and hard disk images, and a folder of the
 *                card shown as a hard disk (xt_vfat.c)
 *   xt_sound.c   the speaker, the AdLib (an OPL2 of its own, xt_opl.c) and
 *                a Sound Blaster 2.0's DSP
 *
 * Time: the master clock counts the 8253's ticks (1,193,182 a second); the
 * CPU runs a budget of cycles between events, at the speed set.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Everything the PC declares is the app's own: hidden, so that in the .so
 * its calls are direct and its data PC-relative, not through the PLT and
 * the GOT (a load and an indirect jump more each time; xt_cpu_push, the
 * memory's slow path and the ports went that way). Only the app's entry
 * is exported, by AOS_APP_ENTRY. */
#if defined(__GNUC__) && !defined(__APPLE__)
#pragma GCC visibility push(hidden)
#endif

#define XT_MEM_SIZE     0x100000u       /* the first megabyte              */
#define XT_EXT_MAX_KB   4096            /* the 286's memory above it, at most */
#define XT_PIT_HZ       1193182u
#define XT_AUDIO_RATE   44100
#define XT_FB_W         720             /* the biggest picture: 720x400 text */
#define XT_FB_H         480             /* ... and 640x480 */
#define XT_DRIVES       4               /* A: B: and two hard disks (C: D:) */

enum { XT_CPU_8088, XT_CPU_286 };
enum { XT_VID_CGA, XT_VID_EGA, XT_VID_VGA, XT_VID_HGC };
enum { XT_VK_TEXT, XT_VK_CGA4, XT_VK_CGA2, XT_VK_PLANAR, XT_VK_VGA256, XT_VK_HGC };

/* flags */
#define XF_CF 0x0001
#define XF_PF 0x0004
#define XF_AF 0x0010
#define XF_ZF 0x0040
#define XF_SF 0x0080
#define XF_TF 0x0100
#define XF_IF 0x0200
#define XF_DF 0x0400
#define XF_OF 0x0800
#define XF_IOPL 0x3000              /* the 286's protected mode: I/O privilege */
#define XF_NT 0x4000                /* ... a nested task                     */

/* the 286's machine status word */
#define XMSW_PE 0x0001
#define XMSW_MP 0x0002
#define XMSW_EM 0x0004
#define XMSW_TS 0x0008

/* segment registers, in the order the instructions number them */
enum { XS_ES, XS_CS, XS_SS, XS_DS };
/* word registers */
enum { XR_AX, XR_CX, XR_DX, XR_BX, XR_SP, XR_BP, XR_SI, XR_DI };

typedef struct xt xt_t;

/* the platform's: memory for the machine (PSRAM on the board), freed with
 * free(); xt_free_buf() frees what the disks hand out */
void *xt_alloc(size_t n);
void *xt_realloc(void *p, size_t n);
void xt_free_buf(void *p);
typedef struct xt_disk xt_disk_t;
typedef struct xt_opl xt_opl_t;

/* ---------------------------------------------------------------------------
 * Devices
 * ------------------------------------------------------------------------ */
typedef struct {
    uint8_t irr, isr, imr;
    uint8_t vec;                /* ICW2: the vector of IRQ 0          */
    uint8_t icw_step, icw4;     /* initialisation in progress         */
    bool    read_isr;           /* OCW3: port reads the ISR           */
    bool    auto_eoi;
} xt_pic_t;

typedef struct {
    uint16_t reload;
    uint8_t  mode, rw;          /* rw: 1 LSB, 2 MSB, 3 LSB then MSB   */
    bool     wr_msb, rd_msb;    /* the next byte is the MSB           */
    bool     latched;
    uint16_t latch;
    uint8_t  status;            /* the 8254's read-back status        */
    bool     status_latched;
    bool     gate;
    bool     armed;             /* counting (after the reload)        */
    uint64_t start;             /* tick the count began               */
    uint16_t lsb;               /* the half of the reload written     */
} xt_pit_ch_t;

typedef struct {
    uint8_t  q[64];             /* scancodes waiting                  */
    int      qh, qn;
    uint8_t  latch;             /* port 60h                           */
    bool     full;              /* the latch holds one not yet read   */
    uint64_t next;              /* when the next one may be sent      */
    uint8_t  cmd;               /* an 8042 command awaiting its byte  */
    uint8_t  cmdbyte;           /* the 8042's command byte (20h/60h)  */
    bool     xt_ack;            /* XT: port 61h bit 7 held            */
} xt_kbd_t;

typedef struct {
    uint8_t  rbr, ier, lcr, mcr, lsr, scr, dll, dlm;
    uint8_t  q[32];             /* bytes the mouse sent, waiting      */
    int      qh, qn;
    uint64_t next;              /* the next byte's arrival            */
    bool     thre_irq;          /* the transmitter's empty interrupt  */
    int      dx, dy;            /* motion not sent yet                */
    uint8_t  btn, btn_sent;
} xt_uart_t;

typedef struct {
    uint16_t addr[4], count[4], base_addr[4], base_count[4];
    uint8_t  page[4], mode[4];
    uint8_t  mask;              /* bit n: channel n masked            */
    uint8_t  status;
    bool     flip;
} xt_dma_t;

/* the video card's state (xt_video.c) */
typedef struct {
    int      card;              /* XT_VID_*                          */
    int      mode;              /* the BIOS mode set last            */
    /* CGA / MDA / Hercules */
    uint8_t  crtc[32], crtc_idx;
    uint8_t  cga_mode, cga_color;   /* 3D8, 3D9                      */
    uint8_t  hgc_mode, hgc_cfg;     /* 3B8, 3BF                      */
    /* EGA / VGA */
    uint8_t  seq[8], seq_idx;
    uint8_t  gc[16], gc_idx;
    uint8_t  attr[32], attr_idx;
    bool     attr_flip;             /* 3C0: index (false) or data    */
    uint8_t  misc;
    uint8_t  dac[256][3];           /* 6 bits each                    */
    uint8_t  dac_rd, dac_wr, dac_sub, dac_state, dac_mask;
    uint32_t latch;                 /* the four planes' latches       */
    uint8_t  feature;
    /* the mode as the BIOS set it, and what drawing it needs */
    int      kind;                  /* XT_VK_*                        */
    int      gw, gh;                /* graphics: the picture's size   */
    uint8_t  font[256 * 16];        /* the text font in use (INT 10h 11h) */
    int      font_h;
    bool     font_user;             /* a program loaded its own       */
    uint8_t  last_blink;
    uint32_t spin_icount;           /* the last status read (a spin)   */
    int      spin_n;
    /* the frame */
    uint64_t frame_start;           /* tick                           */
    uint32_t frame_ticks, line_ticks, lines, vis_lines;
    bool     dirty;                 /* something changed: draw again  */
    int      blink;                 /* frames, for the cursor and blink */
} xt_video_t;

typedef struct {
    /* the speaker */
    uint8_t  port61;
    int32_t  hp_x, hp_y;            /* its DC filter                   */
    /* AdLib */
    xt_opl_t *opl;
    uint8_t  opl_idx, opl_status, opl_mask, opl_r2, opl_r3;
    uint64_t opl_t1, opl_t2;        /* the timers' expiries (ticks)   */
    /* Sound Blaster */
    uint8_t  sb_reset, sb_cmd, sb_need, sb_args[4], sb_nargs;
    uint8_t  sb_out[16], sb_last, sb_test;
    int      sb_on_n, sb_oh;
    uint8_t  sb_tc;                 /* time constant                  */
    uint16_t sb_block;
    bool     sb_auto, sb_exit_auto, sb_dma, sb_halt, sb_spk, sb_irq;
    int32_t  sb_left;               /* bytes left in the block        */
    uint32_t sb_silence;            /* samples of silence left        */
    uint32_t sb_pos;                /* 16.16, toward the next sample  */
    int16_t  sb_prev, sb_cur;
    uint8_t  sb_dac;                /* the last sample                 */
    uint32_t sb_rate;
    /* the AdLib on another core: its writes this frame, with the sample each
     * came at, are played a frame later (xt_sound_opl_play) */
    bool     opl_defer;
    struct xt_oplw *olog[2];
    int      olog_n[2], olog_cur;
    int      pend_n;                /* the log waiting to be played    */
    uint32_t pend_len;              /* its frame's samples             */
    uint64_t frame_s0;              /* the frame's first sample        */
    int16_t *oring;                 /* the AdLib's samples, made       */
    uint32_t or_head, or_tail;
    /* output */
    int16_t *pcm;
    int32_t *mix;
    int      pcm_n, pcm_max;
    uint64_t samples;               /* made since the start            */
} xt_sound_t;

typedef struct {
    uint8_t  pos[4];                /* 0..255 each axis, 128 centre   */
    uint8_t  btn;                   /* bit n: button n held            */
    uint64_t fired;                 /* tick of the last write to 201h */
    bool     on;
} xt_joy_t;

/* ---------------------------------------------------------------------------
 * The machine
 * ------------------------------------------------------------------------ */
typedef struct {
    int      cpu;                   /* XT_CPU_*                       */
    uint32_t khz;                   /* the CPU's clock, 0: as fast as it goes */
    int      video;                 /* XT_VID_*                       */
    int      mem_kb;                /* 256..640                       */
    int      ext_kb;                /* above 1 MB (a 286): 0, 1024, 2048, 4096 */
    bool     adlib, sb, mouse, joy;
    int      boot;                  /* drive: 0 A:, 2 C:              */
} xt_config_t;

struct xt {
    /* the CPU */
    union { uint16_t w[9]; uint8_t b[18]; } r;  /* w[8]: always 0, "no register" */
    uint16_t s[4];
    /* each segment register's hidden descriptor: in real mode the base is
     * s << 4 (the limit and rights stay as they are: LOADALL may set them) */
    uint32_t base[4];
    uint32_t slimit[4];             /* 0..0xFFFF                       */
    uint8_t  sar[4];                /* the access rights byte; 0 unusable (a null selector) */
    /* the window: a pointer to [base, base + limit] where it is plain
     * memory; a byte at off fits if off < *limb, a word if off < *lim
     * (0: no window, the slow way with its checks) */
    uint8_t *srd[4], *swr[4];
    uint32_t srlim[4], swlim[4];
    uint32_t srlimb[4], swlimb[4];
    const uint8_t *cwin;            /* CS's, to fetch from (no rights asked) */
    uint32_t cwlim;                 /* an instruction may start below it */
    uint16_t ip, fl;
    /* the arithmetic flags, lazily: the last operation that set them, its
     * operands and result; worked out when something reads them */
    uint8_t  lop;
    uint32_t lres, la, lb;
    uint32_t ip0;                   /* the instruction's start (16 bits) */
    int32_t  cyc;                   /* the budget left (8088 cycles)  */
    int      cscale;                /* 256: an 8088; less: a 286      */
    uint8_t  cyc_frac;              /* a 286's cycle, the 256ths left over */
    bool     halted;
    bool     irq_ready;             /* the PIC has one to give         */
    bool     no_irq;                /* after MOV SS / POP SS           */
    bool     is286;
    /* the 286's protected mode */
    bool     pm;                    /* msw's PE, here for the hot paths */
    uint8_t  cpl;
    uint16_t msw;
    uint32_t gdt_base, idt_base;
    uint16_t gdt_limit, idt_limit;
    uint16_t ldt_sel, tr_sel;
    uint32_t ldt_base, tr_base;
    uint16_t ldt_limit, tr_limit;
    uint8_t  ldt_ar, tr_ar;
    /* a protected-mode fault waiting: the loop delivers it (xt_pm.c) */
    bool     pmfault;
    uint8_t  pm_vec;
    uint16_t pm_err;
    uint32_t icount;                /* instructions, for the stats     */
    uint32_t poll_icount;           /* the last empty keyboard poll    */
    int      poll_n;                /* how many in a row, close together */
    uint32_t idle_halts;            /* the times it slept, for the log */
    bool     idle_woke;             /* an IRQ since Windows's last idle call */
    bool     slept;                 /* halted in a frame (cleared by the caller) */
    uint32_t activity;              /* video memory and port writes     */
    uint32_t poll_activity;

    /* memory: 64 KB pages over the 286's 16 MB; NULL goes through
     * xt_mem_rd/wr. mem: the first megabyte and the extended after it */
    uint8_t *mem;
    uint32_t mem_size;              /* 1 MB + the extended             */
    uint32_t amask;                 /* the address's bits: A20 off, 20 */
    bool     a20;
    uint8_t *rd[256];
    uint8_t *wr[256];
    uint8_t *vram;                  /* EGA/VGA: 4 planes x 64 KB      */
    uint8_t *rom;                   /* F0000-FFFFF                     */

    xt_config_t cfg;

    /* time */
    uint64_t ticks;                 /* the 8253's ticks so far         */
    uint64_t slice_end;
    int32_t  slice_cyc;             /* the budget the slice began with */
    uint32_t cpt;                   /* 8088 cycles a tick, 16.16       */
    uint64_t tpc;                   /* ticks a cycle, 2^48 / cpt       */
    uint32_t cfrac;

    xt_pic_t    pic[2];
    xt_pit_ch_t pit[3];
    uint64_t    pit0_next;          /* the next IRQ 0 (tick)          */
    xt_kbd_t    kbd;
    xt_uart_t   uart;
    xt_dma_t    dma;
    xt_joy_t    joy;
    xt_video_t  v;
    xt_sound_t  snd;
    uint8_t     cmos[128], cmos_idx;
    uint64_t    rtc_next, rtc_sec_next;     /* the RTC's next periodic IRQ, next second */
    uint8_t     sysctl;             /* port 92h                        */
    uint8_t     ppi_b;              /* XT: port 61h                    */

    /* disks */
    xt_disk_t  *disk[XT_DRIVES];
    uint8_t     disk_status[XT_DRIVES];
    bool        changed[2];         /* floppy changed since the last look */

    /* the picture: palette indices, and their colours */
    uint8_t    *fb;                 /* XT_FB_W * XT_FB_H              */
    int         fb_w, fb_h;
    int         fb_aspect;          /* 0: 4:3; 1: as the pixels are   */
    uint32_t    pal[256];           /* 0xRRGGBB                        */
    bool        mono;               /* MDA/Hercules: the monitor's phosphor */
    uint32_t    frame_seq;

    /* the BIOS's own */
    bool        reboot;             /* Ctrl+Alt+Del                    */
    bool        cpu_reset;          /* the 286's reset, memory kept (40:67) */
    int32_t     reset_cyc;          /* the slice's budget left at the reset */
    bool        boot_failed;
    char        msg[96];            /* something for the app to say    */
    uint32_t    hle_count[256];
    void       *user;               /* the app's                        */
};

/* ---------------------------------------------------------------------------
 * xt_mach.c
 * ------------------------------------------------------------------------ */
bool xt_init(xt_t *m, const xt_config_t *cfg);      /* allocates; false: no memory */
void xt_free(xt_t *m);
void xt_reset(xt_t *m);                             /* power on (cold)  */
void xt_set_speed(xt_t *m, int cpu, uint32_t khz);
/* runs a video frame's worth of time; the picture is in m->fb when it
 * returns true (it changed) */
bool xt_frame(xt_t *m);
void xt_frame_cpu(xt_t *m);                         /* the same without drawing */
uint64_t xt_now(xt_t *m);                           /* the tick now, mid-slice */
void xt_irq(xt_t *m, int n);                        /* raise an IRQ's line */
void xt_irq_lower(xt_t *m, int n);
int  xt_pic_ack(xt_t *m);                           /* the vector, -1 none */
uint8_t xt_in(xt_t *m, uint16_t port);
void xt_out(xt_t *m, uint16_t port, uint8_t v);
uint8_t xt_mem_rd(xt_t *m, uint32_t a);             /* the pages without a pointer */
void xt_set_a20(xt_t *m, bool on);                  /* the address line 20 */
void xt_cpu_reset_request(xt_t *m);                 /* the 8042's, port 92h's, a triple fault */
void xt_mem_wr(xt_t *m, uint32_t a, uint8_t v);
void xt_map(xt_t *m);                               /* the pages again, after a video mode */
int  xt_dma_read(xt_t *m, int ch);                  /* a byte on a DMA channel, -1 masked */

/* the keyboard: a key's set 1 scancode (with 0xE0 for the extended ones), down or up */
void xt_key(xt_t *m, uint16_t sc, bool down);
/* the mouse: motion and buttons (bit 0 left, 1 right) */
void xt_mouse(xt_t *m, int dx, int dy, uint8_t buttons);
/* the joystick: axes -32768..32767, buttons */
void xt_joystick(xt_t *m, int x, int y, int x2, int y2, uint8_t buttons);

/* memory helpers for the BIOS */
static inline uint8_t xt_rb(xt_t *m, uint32_t a)
{
    a &= m->amask;
    uint8_t *p = m->rd[a >> 16];
    return p ? p[a & 0xFFFF] : xt_mem_rd(m, a);
}
static inline void xt_wb(xt_t *m, uint32_t a, uint8_t v)
{
    a &= m->amask;
    uint8_t *p = m->wr[a >> 16];
    if (p) p[a & 0xFFFF] = v;
    else xt_mem_wr(m, a, v);
}
static inline uint16_t xt_rw(xt_t *m, uint32_t a) { return (uint16_t)(xt_rb(m, a) | xt_rb(m, a + 1) << 8); }
static inline void xt_ww(xt_t *m, uint32_t a, uint16_t v)
{
    xt_wb(m, a, (uint8_t)v);
    xt_wb(m, a + 1, (uint8_t)(v >> 8));
}
#define XT_SEGOFF(s, o) ((((uint32_t)(s) << 4) + (uint16_t)(o)) & 0xFFFFF)

/* ---------------------------------------------------------------------------
 * xt_cpu.c
 * ------------------------------------------------------------------------ */
void xt_cpu_reset(xt_t *m);
void xt_cpu_run(xt_t *m);                           /* until m->cyc runs out */
void xt_cpu_step(xt_t *m);                          /* one instruction (the tests) */
void xt_cpu_int(xt_t *m, uint8_t n);                /* an interrupt, now */
void xt_cpu_setseg(xt_t *m, int s, uint16_t v);
void xt_cpu_remap(xt_t *m);                         /* the pages changed */
void xt_cpu_push(xt_t *m, uint16_t v);
uint16_t xt_cpu_pop(xt_t *m);
uint16_t xt_cpu_flags(xt_t *m);                     /* as PUSHF pushes them */
/* a segment register's whole hidden part (protected mode, LOADALL) */
void xt_cpu_setcache(xt_t *m, int s, uint16_t sel, uint32_t base, uint16_t limit, uint8_t ar);

/* ---------------------------------------------------------------------------
 * xt_pm.c: the 286's protected mode
 * ------------------------------------------------------------------------ */
void xt_pm_raise(xt_t *m, int vec, uint16_t err);   /* a fault, waiting (the first one wins) */
void xt_pm_deliver(xt_t *m);                        /* the waiting fault, from m->ip */
void xt_pm_interrupt(xt_t *m, uint8_t vec);         /* an IRQ or a trap (TF): through the IDT */
bool xt_pm_int_soft(xt_t *m, uint8_t vec);          /* INT n, INT 3, INTO: the gate's DPL asked */
bool xt_pm_load_seg(xt_t *m, int s, uint16_t sel);  /* DS ES SS: MOV, POP, LDS, LES */
bool xt_pm_far(xt_t *m, uint16_t sel, uint16_t off, bool call);
bool xt_pm_retf(xt_t *m, uint16_t n);
bool xt_pm_iret(xt_t *m);
void xt_pm_popf(xt_t *m, uint16_t f);
bool xt_pm_lldt(xt_t *m, uint16_t sel);
bool xt_pm_ltr(xt_t *m, uint16_t sel);
bool xt_pm_probe(xt_t *m, uint16_t sel, int what, uint16_t *out);  /* LAR LSL VERR VERW: ZF */
void xt_pm_loadall(xt_t *m);
bool xt_pm_bios_enter(xt_t *m, uint32_t gdt, uint8_t irq0, uint8_t irq8);  /* INT 15h 89h */

/* The profile: while xt_prof_on, xt_cpu_run takes the time of each part of
 * the instructions; xt_cpu_profile() gives the sums (cycles on the board)
 * and the instructions they covered, and starts again. Given the plain
 * loop's time over the same span, the marks' cost is what makes up the
 * difference. */
enum {
    XT_PROF_DECODE,                 /* fetch, prefixes, ModR/M, immediates */
    XT_PROF_EXEC,                   /* the ALU and the rest: the opcode's own work */
    XT_PROF_MEM,                    /* the data's reads and writes, the stack */
    XT_PROF_FLAGS,                  /* the flags worked out from the lazy state */
    XT_PROF_IO,                     /* out: ports, INT, the BIOS, exceptions */
    XT_PROF_LOOP,                   /* between instructions: the count, the IRQs */
    XT_PROF_N
};
extern bool xt_prof_on;
typedef struct {
    uint64_t t[XT_PROF_N];          /* each part, the marks' cost taken off */
    uint64_t instr;                 /* the instructions profiled            */
    uint64_t raw, marks;            /* the profiled loop's whole time, its marks */
    uint64_t mark16;                /* what a mark was taken to cost, 16.16 */
} xt_prof_t;
void xt_cpu_profile(xt_prof_t *p, uint64_t plain_t, uint64_t plain_n);
/* xt_prof_ops: the profiled runs time each instruction, start to start,
 * and add it to its opcode's (the last byte of its prefixes) instead */
extern bool xt_prof_ops;
void xt_cpu_profile_ops(uint64_t t[256], uint32_t n[256], uint64_t *instr);
uint32_t xt_prof_hz(void);          /* the sums' unit: 0 the CPU's cycles, else a counter's Hz */
uint32_t xt_prof_now(void);         /* the counter */
/* the plain loop (not the profile's): its time since the last call, the
 * instructions it ran; for the whole frame's account */
void xt_cpu_loop_time(uint64_t *t, uint64_t *instr);

/* ---------------------------------------------------------------------------
 * xt_bios.c
 * ------------------------------------------------------------------------ */
void xt_bios_init(xt_t *m);                         /* the ROM, the vectors, the BDA */
void xt_bios_hle(xt_t *m, uint8_t id);              /* the F1 trap */
void xt_bios_warm_reset(xt_t *m);                   /* the CPU reset, the memory kept (CMOS 0Fh) */
/* the flags the interrupt will return (at SS:SP+4) */
void xt_bios_set_cf(xt_t *m, bool cf);
void xt_bios_set_zf(xt_t *m, bool zf);
/* the fonts in the ROM (offsets in F000) */
#define XT_ROM_FONT8    0xFA6E          /* the first 128, where IBM's are */
#define XT_ROM_FONT8HI  0xB800          /* the upper 128 (INT 1Fh)        */
#define XT_ROM_FONT14   0xD000
#define XT_ROM_FONT16   0xC000
extern const uint8_t xt_font8[256 * 8];
extern const uint8_t xt_font14[256 * 14];
extern const uint8_t xt_font16[256 * 16];

/* ---------------------------------------------------------------------------
 * xt_video.c
 * ------------------------------------------------------------------------ */
void xt_video_init(xt_t *m);
void xt_video_reset(xt_t *m);
uint8_t xt_video_in(xt_t *m, uint16_t port);
void xt_video_out(xt_t *m, uint16_t port, uint8_t v);
uint8_t xt_vga_rd(xt_t *m, uint32_t a);
void xt_vga_wr(xt_t *m, uint32_t a, uint8_t v);
bool xt_video_render(xt_t *m);                      /* into m->fb; false: nothing new */
void xt_video_int10(xt_t *m);
void xt_video_set_mode(xt_t *m, int mode, bool clear);
/* The picture apart from the PC: a snapshot of the card (its registers and
 * the memory it shows) taken in the PC's thread, drawn on another core. */
typedef struct {
    xt_video_t v;
    uint16_t   cols, rows;          /* the BIOS's, for EGA/VGA text     */
    uint8_t   *bmem;                /* B0000-BFFFF, 64 KB               */
    uint8_t   *vram;                /* the planes, 256 KB               */
} xt_vsnap_t;
typedef struct {
    uint8_t  *fb;                   /* XT_FB_W * XT_FB_H palette indices */
    uint32_t *pal;                  /* 256 colours, 0xRRGGBB            */
    int       w, h;
    bool      mono;
} xt_vout_t;
bool xt_video_pending(const xt_t *m);               /* something to snap */
bool xt_video_snap(xt_t *m, xt_vsnap_t *s);         /* false: nothing changed */
void xt_video_draw(const xt_vsnap_t *s, xt_vout_t *o);
bool xt_video_vretrace(xt_t *m);
void xt_video_frame_timing(xt_t *m);

/* ---------------------------------------------------------------------------
 * xt_sound.c
 * ------------------------------------------------------------------------ */
void xt_sound_init(xt_t *m);
void xt_sound_free(xt_t *m);
void xt_sound_reset(xt_t *m);
void xt_sound_spk(xt_t *m);                         /* the speaker's input changed */
void xt_sound_run(xt_t *m);                         /* samples up to now */
uint8_t xt_sound_in(xt_t *m, uint16_t port);
/* the AdLib apart: xt_sound_defer() once; each frame, opl_play() (on any
 * core, beside the frame) then frame_end() after both */
bool xt_sound_defer(xt_t *m);
bool xt_sound_opl_busy(const xt_t *m);              /* something to play */
void xt_sound_opl_play(xt_t *m);
void xt_sound_frame_end(xt_t *m);
void xt_sound_out(xt_t *m, uint16_t port, uint8_t v);
uint64_t xt_sound_next(xt_t *m);                    /* the next event (tick) */
void xt_sound_tick(xt_t *m);
/* the PIT channel 2's output now */
bool xt_pit2_out(xt_t *m, uint64_t t);

/* the OPL2 */
xt_opl_t *xt_opl_new(int rate);
void xt_opl_free(xt_opl_t *o);
void xt_opl_reset(xt_opl_t *o);
void xt_opl_write(xt_opl_t *o, uint8_t reg, uint8_t v);
void xt_opl_mix(xt_opl_t *o, int32_t *out, int n);  /* adds n samples */
bool xt_opl_quiet(const xt_opl_t *o);

/* ---------------------------------------------------------------------------
 * xt_disk.c
 * ------------------------------------------------------------------------ */
enum { XT_DISK_FLOPPY, XT_DISK_HD };
struct xt_disk {
    int      kind;                  /* XT_DISK_*                       */
    uint32_t cyl, heads, spt, total;
    uint8_t  ftype;                 /* floppy: the BIOS's drive type   */
    bool     ro;
    bool     dirty;
    bool     lba_mbr;               /* a partition without its MBR: one made up */
    uint32_t lba_off;               /* sectors in front of the image  */
    /* the image: in memory (floppies), or a file (hard disks), or a folder */
    uint8_t *img;
    size_t   img_len;
    void    *file;
    uint8_t *rc;                    /* a hard disk's file: 32 KB of it read ahead */
    uint32_t rc_off, rc_len;        /* (the file's offsets)            */
    struct xt_vfat *vfat;
    char     path[320];
};
xt_disk_t *xt_disk_open(const char *path, bool floppy);
xt_disk_t *xt_disk_folder(const char *dir, uint32_t mb);
void xt_disk_close(xt_disk_t *d);                   /* writes back what changed */
bool xt_disk_flush(xt_disk_t *d);
bool xt_disk_read(xt_disk_t *d, uint32_t lba, uint8_t *buf, int n);
bool xt_disk_write(xt_disk_t *d, uint32_t lba, const uint8_t *buf, int n);
/* the folder's files written back now (the app pauses, closes) */
void xt_disk_sync(xt_disk_t *d);
bool xt_disk_busy(const xt_disk_t *d);              /* writes waiting to go to the card */
void xt_disk_idle(xt_disk_t *d, uint32_t now_ms);   /* writes them after a pause */

/* the folder drive (xt_vfat.c) */
struct xt_vfat;
struct xt_vfat *xt_vfat_open(const char *dir, uint32_t mb);
void xt_vfat_close(struct xt_vfat *f);
uint32_t xt_vfat_sectors(const struct xt_vfat *f);
bool xt_vfat_read(struct xt_vfat *f, uint32_t lba, uint8_t *buf);
bool xt_vfat_write(struct xt_vfat *f, uint32_t lba, const uint8_t *buf);
int  xt_vfat_sync(struct xt_vfat *f);               /* files changed on the card */
bool xt_vfat_pending(const struct xt_vfat *f);
uint32_t xt_vfat_last_write(const struct xt_vfat *f);
/* the boot: KERNEL.SYS read straight from the folder */
uint8_t *xt_vfat_file(struct xt_vfat *f, const char *name, size_t *len);

#if defined(__GNUC__) && !defined(__APPLE__)
#pragma GCC visibility pop
#endif
