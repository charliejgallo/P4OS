/*
 * P4OS - Linux: the machine, an RV32IMA hart with Sv32 and its devices.
 *
 * The machine is semu's (sysprog21/semu, MIT; core/LICENSE.semu): the hart
 * runs in supervisor and user mode only, and the SBI the kernel calls is
 * answered here in C, as semu does, instead of firmware in machine mode.
 * RAM at physical 0, the devices from 0xF0000000:
 *
 *   0xF0000000  PLIC (32 sources, one context: the hart's S mode)
 *   0xF4000000  UART, an 8250/16550 (source 1)
 *   0xF4100000  virtio-net over MMIO (source 2)
 *   0xF4200000  virtio-blk over MMIO (source 3)
 *   0xF4300000  a Goldfish RTC (the date)
 *   0xF4400000  virtio-console over MMIO (source 5): the shell's console,
 *               with its size (Linux's hvc0)
 *
 * The interpreter (rv32_cpu.c) and the devices (rv32_dev.c, rv32_virtio.c) are
 * this app's own; the device tree is made here too (rv32_fdt.c). Everything
 * the machine has is in one rv32_t but its RAM, so a snapshot is the struct
 * and the RAM (rv32_snap.c).
 *
 * The functions here are the app's; the rest of the core is hidden
 * (rv32_port.h).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* hidden: the app reaches the machine without the PLT, the machine its
 * state without the GOT (apps/amiga/core/am_core_port.h measured it) */
#if defined(__GNUC__) && !defined(__APPLE__)
#pragma GCC visibility push(hidden)
#endif

#ifndef RV_TLB_N
#define RV_TLB_N     512         /* loads and stores: entries a set */
#endif
#ifndef RV_TLBX_N
#define RV_TLBX_N    256         /* fetch: 64 missed ten times as often (a shell loop's code) */
#endif
#define RV_MMIO_BASE 0xF0000000u

/* The RAM in pieces of 1 MB, each wherever the host found room for it:
 * the board's PSRAM is seldom free in one 8 MB block once an app is open
 * (it was 6.6 MB, measured), but 1 MB pieces there are. A page is always
 * within one piece, so the TLBs (a page's host address) do not notice. */
#define RV_CHUNK_SHIFT 20
#define RV_CHUNK       (1u << RV_CHUNK_SHIFT)
#define RV_CHUNKS_MAX  64

/* A TLB entry: a tag is the page's virtual address (low 12 bits zero), or
 * RV_TLB_NONE; add + va is the byte in the host's memory. A load or a
 * store compares the address with its low bits kept for its size, so a
 * misaligned access misses and takes the slow way. Reading and writing
 * share an entry (the same page, so the same add): rtag says it may be
 * read, wtag written (its dirty bit is set). 16 bytes on the board. */
#define RV_TLB_NONE 0xFFFFFFFFu
typedef struct {
    uint32_t  rtag, wtag;
    uintptr_t add;
#if UINTPTR_MAX == 0xFFFFFFFFu
    uint32_t  pad;
#endif
} rv32_tlbe_t;

typedef struct {
    uint32_t  tag;
    uintptr_t add;
} rv32_tlbx_t;

/* Three sets: user mode, supervisor with SUM clear, supervisor with SUM
 * set (the kernel reaching user pages): switching mode or SUM changes the
 * set, not its entries. */
typedef struct {
    rv32_tlbe_t d[RV_TLB_N];
    rv32_tlbx_t x[RV_TLBX_N];
} rv32_tlbset_t;

/* ---- devices ---- */

typedef struct {
    uint32_t level;             /* the sources' lines */
    uint32_t pending;
    uint32_t claimed;           /* in service: not pending again till done */
    uint32_t enable;
    uint32_t threshold;
    uint8_t  prio[32];
} rv32_plic_t;

#define RV_UART_IN 512
typedef struct {
    uint8_t  dll, dlm, lcr, mcr, ier, scr, fcr;
    uint8_t  thre_ip;           /* the transmitter-empty interrupt is due */
    uint16_t in_r, in_w;
    uint8_t  in[RV_UART_IN];
} rv32_uart_t;

/* virtio over MMIO, version 2: one device's common part */
#define RV_VQ_MAX 2
typedef struct {
    uint32_t num, ready;
    uint32_t desc, avail, used;     /* guest physical */
    uint16_t last_avail;
} rv32_vq_t;

typedef struct {
    uint32_t dev_feat_sel, drv_feat_sel;
    uint32_t drv_feat[2];
    uint32_t queue_sel;
    uint32_t status;
    uint32_t isr;
    rv32_vq_t  q[RV_VQ_MAX];
} rv32_vio_t;

typedef struct {
    rv32_vio_t vio;
    uint32_t sectors;
    uint8_t  ro;
} rv32_blk_t;

typedef struct {
    rv32_vio_t vio;
    uint8_t  mac[6];
    uint8_t  up;
} rv32_net_t;

/* The console: one port (no multiport), its size in the config space.
 * A change of size is a config interrupt: the guest's hvc driver sets the
 * terminal's window size and sends SIGWINCH, as a terminal emulator does. */
typedef struct {
    rv32_vio_t vio;
    uint16_t cols, rows;
    uint32_t gen;               /* the config's generation: one more a change */
    uint8_t  up;
    uint8_t  used;              /* the guest wrote to it: its shell is here (in what
                                 * was padding: a snapshot's layout is the same) */
} rv32_con_t;

typedef struct rv32 rv32_t;

/* What the app gives the machine. */
typedef struct {
    /* the disk: read or write 'n' 512-byte sectors at 'lba'; false: an
     * error the guest sees as one */
    bool (*disk_read)(void *user, uint32_t lba, void *buf, uint32_t n);
    bool (*disk_write)(void *user, uint32_t lba, const void *buf, uint32_t n);
    /* the console's output, as it comes */
    void (*uart_out)(void *user, const uint8_t *d, size_t n);
    /* the network: a frame out; frames in come with rv32_net_rx() */
    void (*net_tx)(void *user, const uint8_t *frame, size_t n);
    /* the host's clock in microseconds (monotonic) and the date (seconds
     * since 1970, 0: unknown) */
    uint64_t (*now_us)(void *user);
    uint32_t (*unix_time)(void *user);
    void *user;
} rv32_host_t;

/* Why rv32_run came back. */
enum {
    RV_RUN_BUDGET = 0,          /* ran its instructions */
    RV_RUN_WFI,                 /* waiting for an interrupt */
    RV_RUN_STOP,                /* the guest asked to power off or reboot */
    RV_RUN_HALT,                /* the hart cannot go on (a fault it can't take) */
};

struct rv32 {
    /* the hart: hot first */
    uint32_t x[32];
    uint32_t pc;
    uint8_t  priv;              /* 0 user, 1 supervisor */
    uint8_t  stop;              /* RV_RUN_STOP or HALT pending */
    uint8_t  reboot;            /* the stop was a reboot */
    uint8_t  pad0;
    uint32_t sstatus;           /* SIE 1, SPIE 5, SPP 8, SUM 18, MXR 19 */
    uint32_t sie, sip;
    uint32_t stvec, sscratch, sepc, scause, stval, satp, scounteren;
    uint32_t resv;              /* LR's reservation: virtual address | 1 */
    uint64_t instret;
    uint64_t timecmp;           /* SBI set_timer */
    uint64_t time_base;         /* the guest's time at time_host_us */
    uint64_t time_host_us;
    uint32_t ram_size;
    uint32_t pad1;

    rv32_plic_t plic;
    rv32_uart_t uart;
    rv32_blk_t  blk;
    rv32_net_t  net;
    rv32_con_t  con;
    uint32_t rtc_hi;            /* the RTC's high word, latched */

    /* below: not saved (the app's snapshot) */
    uint8_t  *chunk[RV_CHUNKS_MAX];     /* the RAM's pieces */
    uint16_t uout_n;            /* the console's output, given out by rv32_service */
    uint8_t  uout[254];
    rv32_host_t host;
    rv32_tlbset_t *ts;            /* the set in use */
    rv32_tlbset_t tlb[3];
    /* counters for the app's log: since rv32_init */
    uint32_t n_traps, n_irqs, n_tlbmiss, n_mmio, n_wfi;
};

#define RV_SNAP_BYTES offsetof(rv32_t, chunk)

/* a guest physical address in RAM (pa < ram_size), as the host's: what
 * follows it is contiguous up to the end of its piece (1 MB) */
static inline uint8_t *rv32_page(const rv32_t *m, uint32_t pa)
{
    return m->chunk[pa >> RV_CHUNK_SHIFT] + (pa & (RV_CHUNK - 1));
}

/* the device tree's place: the top 16 KB of RAM */
#define RV32_FDT_CAP 0x4000u
#define RV32_FDT_AT(ram_size) ((ram_size) - RV32_FDT_CAP)

/* The time base: ticks a second (the device tree's timebase-frequency). */
#define RV_TIMEBASE 10000000u

/* Makes the machine with its RAM in ram_size / RV_CHUNK pieces (ram_size
 * a whole number of MB), the kernel to be put at its start (rv32_ram_write)
 * and the device tree at dtb_at. */
void     rv32_init(rv32_t *m, uint8_t *const *chunks, uint32_t ram_size, const rv32_host_t *host,
                   uint32_t dtb_at);
/* bytes into or out of the guest's RAM, across its pieces; false past it */
bool     rv32_ram_write(rv32_t *m, uint32_t pa, const void *src, uint32_t n);
bool     rv32_ram_read(rv32_t *m, uint32_t pa, void *dst, uint32_t n);
/* Runs about 'budget' instructions; RV_RUN_*. */
int      rv32_run(rv32_t *m, int budget);
/* What the outer loop does between runs: the time, the timer's interrupt,
 * the devices' lines; and takes an interrupt that is due. */
void     rv32_service(rv32_t *m);
/* true if an interrupt is pending and enabled (what ends WFI) */
bool     rv32_irq_pending(const rv32_t *m);
/* microseconds until the timer fires (0: now, UINT32_MAX: never) */
uint32_t rv32_timer_wait_us(rv32_t *m);
uint64_t rv32_time(rv32_t *m);
/* The guest's clock stops while 'hold' (the app in the background, a
 * snapshot on the card) and goes on from where it was. */
void     rv32_clock_hold(rv32_t *m, bool hold);
/* the console's input */
size_t   rv32_uart_in(rv32_t *m, const uint8_t *d, size_t n);
size_t   rv32_uart_in_space(const rv32_t *m);
/* a frame from the network; false if the guest has no buffer for it */
bool     rv32_net_rx(rv32_t *m, const uint8_t *frame, size_t n);
bool     rv32_net_ready(const rv32_t *m);
/* the console (virtio): its size (a change tells the guest), whether the
 * guest's shell is on it, for input, and the bytes typed into it. A kernel
 * with the driver has it ready even on a disk whose shell is on the UART
 * (the packs before 0.42): keys belong here once something was written to it */
void     rv32_con_size(rv32_t *m, int cols, int rows);
bool     rv32_con_ready(const rv32_t *m);
size_t   rv32_con_in(rv32_t *m, const uint8_t *d, size_t n);
/* After a snapshot is read back into m (its first RV_SNAP_BYTES): the
 * pointers and the TLBs. */
void     rv32_resume(rv32_t *m, uint8_t *const *chunks, const rv32_host_t *host);
/* The disk: its size in sectors; read-only or not. Before the guest boots. */
void     rv32_blk_set(rv32_t *m, uint32_t sectors, bool ro);

/* The device tree for this machine into out (RV32_FDT_CAP bytes): its
 * size, or 0 if it did not fit. It goes at RV32_FDT_AT(ram_size). seed:
 * random bytes from the host for the kernel's entropy (/chosen/rng-seed,
 * which Linux credits): without them the first getrandom() waits while
 * the kernel makes entropy from the timer's jitter, 31 M instructions of
 * the boot (udhcpc's, measured). */
uint32_t rv32_fdt_make(uint8_t *out, uint32_t ram_size, const char *bootargs,
                       uint32_t initrd_at, uint32_t initrd_len, bool with_net,
                       const uint8_t *seed, uint32_t seed_len);
