/*
 * STE memory map and the Musashi bus callbacks.
 *
 *   $000000-$000007  ROM (first 8 bytes: reset SSP and PC), writes bus error
 *   $000008-$0007FF  RAM, supervisor only
 *   $000800-RAM end  RAM
 *   RAM end-$3FFFFF  no memory: reads $FF, writes ignored
 *   $400000-$DFFFFF  bus error
 *   $E00000-$E3FFFF  TOS 2.x/1.62 (256 KB), or $FC0000-$FEFFFF for 192 KB TOS
 *   $FA0000-$FBFFFF  cartridge: the GEMDOS drive hook when enabled, else $FF
 *   $FF8000-$FFFFFF  I/O, supervisor only
 *
 * The TT (ST_TT builds: a 68030's 32-bit addresses): TT-RAM from
 * $01000000, the 24-bit space above again at $FF000000-$FFFFFFFF, bus
 * errors between (VME's $FE000000: tt_vme.c's LAN card); words and longs at odd
 * addresses, which the 68030 allows, a byte at a time
 */
#ifdef ST_TT
#include <string.h>
#endif
#include "m68k.h"
#include "st_internal.h"

#define LOW_MEM_END     0x800
#define RAM_SPACE_END   0x400000
#define CART_START      0xFA0000
#define CART_END        0xFC0000
#define IO_START        0xFF8000

static inline uint16_t rd16(const uint8_t *mem, uint32_t offset)
{
    return *(const uint16_t *)(mem + offset);
}

static inline void wr16(uint8_t *mem, uint32_t offset, uint16_t value)
{
    *(uint16_t *)(mem + offset) = value;
}

static inline bool in_rom(uint32_t a)
{
    return a - st.rom_base < st.rom_size;
}

static inline bool in_cart(uint32_t a)
{
    return a - CART_START < st.cart_size;
}

#ifdef ST_TT
#define ADDR_NEXT(a)    (a)             /* (a 68030's addresses: 32 bits) */

/* The callbacks below are the bus; the 68030's own (at the end, with the
 * TT's memory timing and the caches) call them
 */
#ifndef M68K_FETCH_CALLBACKS
#error "the TT's instruction cache needs Musashi's fetch callbacks: -DM68K_FETCH_CALLBACKS"
#endif
#define m68k_read_memory_8      bus_read8
#define m68k_read_memory_16     bus_read16
#define m68k_read_memory_32     bus_read32
#define m68k_write_memory_8     bus_write8
#define m68k_write_memory_16    bus_write16
#define m68k_write_memory_32    bus_write32

/* The Falcon's DSP host port is a byte port: a word or long access is two
 * or four bus cycles of ~4 68030 clocks each (2 bus cycles at 16 MHz; Hatari
 * adds 4 for each byte past the first to its own bus cycle's). Musashi's
 * 68030 times an instruction as if its data cost nothing, so each byte is
 * charged here. Programs stream words to and from the DSP without its
 * handshake, paced by that: Star Wars (Inter) lost a word sent and Eko
 * System read words before the DSP had sent them, both then waiting for the
 * other forever
 */
static inline void dsp_port_byte(uint32_t a)
{
    if (ST_FALCON() && (a & 0xFFFFFF) - 0xFFA200u < 8) {
        st_cpu_wait(2);
    }
}

/* A slow path's address past the 24-bit space: TT-RAM (*mem, the offset
 * returned), the mirror at $FF000000 (the 24-bit address returned, *mem
 * NULL), else a bus error (-1)
 */
static inline int64_t tt_address(uint32_t a, uint8_t **mem, bool write)
{
    *mem = NULL;
    if (a - TT_RAM_START < st.tt_ram_size) {
        *mem = st.tt_ram;
        return a - TT_RAM_START;
    }
    if (a >= 0xFF000000u || ST_FALCON()) {
        return a & 0xFFFFFF;                /* (the Falcon's 24 address lines: all of it) */
    }
    st_bus_error(a, write);
    return -1;
}
#else
#define ADDR_NEXT(a)    ((a) & 0xFFFFFF)
#endif

static uint8_t slow_read8(uint32_t a)
{
    if (st.counting) {
        blitter_cpu_access(a, false);
    }
#ifdef ST_TT
    if (a > 0xFFFFFF) {
        uint8_t vb;
        if (a - 0xFE000000u < 0x01000000u && st.model == ST_MODEL_TT) {
            if (!tt_vme_read8(a, &vb)) {
                st_bus_error(a, false);
                return 0xFF;
            }
            return vb;
        }
        uint8_t *mem;
        int64_t r = tt_address(a, &mem, false);
        if (r < 0) {
            return 0xFF;
        }
        if (mem != NULL) {
            return mem[r ^ 1];
        }
        a = (uint32_t)r;
    }
#endif
    if (a < LOW_MEM_END) {
        if (!st_supervisor()) {
            st_bus_error(a, false);
        }
        return a < 8 ? st.rom[a ^ 1] : st.ram[a ^ 1];
    }
    if (a < st.ram_size) {
        return st.ram[a ^ 1];
    }
    if (a < RAM_SPACE_END) {
        return 0xFF;
    }
    if (in_rom(a)) {
        return st.rom[(a - st.rom_base) ^ 1];
    }
    if (in_cart(a)) {
        /* The folder drive's cartridge (gemdos.c) answers TOS's scan and its
         * own code; a program in RAM finds the port empty, as with no
         * cartridge in (European Demos quit, taking it for a freezer)
         */
        return st_cpu_in_ram() ? 0xFF : st.cart[(a - CART_START) ^ 1];
    }
    if (a >= CART_START && a < CART_END) {
        return 0xFF;
    }
    if (a >= IO_START) {
        if (!st_supervisor()) {
            st_bus_error(a, false);
        }
        st_io_wait(a);
        if (st_io_byte_read_faults(a)) {
            st_bus_error(a, false);
            return 0xFF;
        }
#ifdef ST_TT
        dsp_port_byte(a);
#endif
        return st_io_read8(a);
    }
#ifdef ST_TT
    if (ST_FALCON() && a - 0xF00000u < 0x40 && falcon_ide_present()) {
        return falcon_ide_read8(a);         /* (the Falcon's IDE port: falcon_ide.c) */
    }
#endif
    st_bus_error(a, false);
    return 0xFF;
}

static uint16_t slow_read16(uint32_t a)
{
    if (st.counting) {
        blitter_cpu_access(a, true);
    }
#ifdef ST_TT
    if (a > 0xFFFFFF) {
        uint16_t vw;
        if (a - 0xFE000000u < 0x01000000u && st.model == ST_MODEL_TT) {
            if (!tt_vme_read16(a, &vw)) {
                st_bus_error(a, false);
                return 0xFFFF;
            }
            return vw;
        }
        uint8_t *mem;
        int64_t r = tt_address(a, &mem, false);
        if (r < 0) {
            return 0xFFFF;
        }
        if (mem != NULL) {
            return rd16(mem, (uint32_t)r);
        }
        a = (uint32_t)r;
    }
#endif
    if (a < LOW_MEM_END) {
        if (!st_supervisor()) {
            st_bus_error(a, false);
        }
        return a < 8 ? rd16(st.rom, a) : rd16(st.ram, a);
    }
    if (a < st.ram_size) {
        return rd16(st.ram, a);
    }
    if (a < RAM_SPACE_END) {
        return 0xFFFF;
    }
    if (in_rom(a)) {
        return rd16(st.rom, a - st.rom_base);
    }
    if (in_cart(a)) {
        return st_cpu_in_ram() ? 0xFFFF : rd16(st.cart, a - CART_START);   /* (above) */
    }
    if (a >= CART_START && a < CART_END) {
        return 0xFFFF;
    }
    if (a >= IO_START) {
        if (!st_supervisor()) {
            st_bus_error(a, false);
        }
        st_io_wait(a);
#ifdef ST_TT
        dsp_port_byte(a);
#endif
        uint16_t hi = st_io_read8(a);
#ifdef ST_TT
        dsp_port_byte(a);
#endif
        return (hi << 8) | st_io_read8(a + 1);
    }
#ifdef ST_TT
    if (ST_FALCON() && a - 0xF00000u < 0x40 && falcon_ide_present()) {
        return falcon_ide_read16(a);
    }
#endif
    st_bus_error(a, false);
    return 0xFFFF;
}

static void slow_write8(uint32_t a, uint8_t v)
{
    if (st.counting) {
        blitter_cpu_access(a, false);
    }
#ifdef ST_TT
    if (a > 0xFFFFFF) {
        if (a - 0xFE000000u < 0x01000000u && st.model == ST_MODEL_TT) {
            if (!tt_vme_write8(a, v)) {
                st_bus_error(a, true);
            }
            return;
        }
        uint8_t *mem;
        int64_t r = tt_address(a, &mem, true);
        if (r < 0) {
            return;
        }
        if (mem != NULL) {
            mem[r ^ 1] = v;
            return;
        }
        a = (uint32_t)r;
    }
#endif
    if (a < LOW_MEM_END) {
        if (a < 8 || !st_supervisor()) {
            st_bus_error(a, true);
        }
        st.ram[a ^ 1] = v;
        video_wrote(a);
        return;
    }
    if (a < st.ram_size) {
        st.ram[a ^ 1] = v;
        video_wrote(a);
        return;
    }
    if (a < RAM_SPACE_END) {
        return;
    }
    if (a >= IO_START) {
        if (!st_supervisor()) {
            st_bus_error(a, true);
        }
        if (st_cpu_reads_first()) {
            st_io_wait(a);                  /* (CLR's read: its wait, its side effects) */
            (void)st_io_read8(a);
        }
        st_io_wait(a);
#ifdef ST_TT
        dsp_port_byte(a);
#endif
        st_io_write8(a, v);
        return;
    }
#ifdef ST_TT
    if (ST_FALCON() && a - 0xF00000u < 0x40 && falcon_ide_present()) {
        falcon_ide_write8(a, v);
        return;
    }
#endif
    st_bus_error(a, true);
}

static void slow_write16(uint32_t a, uint16_t v)
{
    if (st.counting) {
        blitter_cpu_access(a, false);
    }
#ifdef ST_TT
    if (a > 0xFFFFFF) {
        if (a - 0xFE000000u < 0x01000000u && st.model == ST_MODEL_TT) {
            if (!tt_vme_write16(a, v)) {
                st_bus_error(a, true);
            }
            return;
        }
        uint8_t *mem;
        int64_t r = tt_address(a, &mem, true);
        if (r < 0) {
            return;
        }
        if (mem != NULL) {
            wr16(mem, (uint32_t)r, v);
            return;
        }
        a = (uint32_t)r;
    }
#endif
    if (a < LOW_MEM_END) {
        if (a < 8 || !st_supervisor()) {
            st_bus_error(a, true);
        }
        wr16(st.ram, a, v);
        video_wrote(a);
        return;
    }
    if (a < st.ram_size) {
        wr16(st.ram, a, v);
        video_wrote(a);
        return;
    }
    if (a < RAM_SPACE_END) {
        return;
    }
    if (a >= IO_START) {
        if (!st_supervisor()) {
            st_bus_error(a, true);
        }
        if (st_cpu_reads_first()) {
            /* CLR's read first (The Overscan Demos' clr.b $fffa1b took 20
             * cycles here, 24 on a 68000 and in Hatari: its full screen
             * synced 4 cycles early)
             */
            st_io_wait(a);
            (void)st_io_read8(a);
            (void)st_io_read8(a + 1);
        }
        st_io_wait(a);
#ifdef ST_TT
        dsp_port_byte(a);
        dsp_port_byte(a);
#endif
        st_io_write16(a, v);
        return;
    }
#ifdef ST_TT
    if (ST_FALCON() && a - 0xF00000u < 0x40 && falcon_ide_present()) {
        falcon_ide_write16(a, v);
        return;
    }
#endif
    st_bus_error(a, true);
}

/* The 68000's bus accesses counted (a shared blit: the blitter takes the
 * bus back after 64 of them, blitter.c): the fast paths below take none, so
 * each comes through the slow ones above. Off, the fast paths take all RAM
 * above the protected low memory, and the ROM's reads
 */
void st_count_accesses(bool on)
{
    st.counting = on;
    st.fast_span = on ? 0 : st.ram_size - LOW_MEM_END;
    st.fast_span32 = on ? 0 : st.ram_size - LOW_MEM_END - 2;
    st.rom_span = on ? 0 : st.rom_size;
    st.rom_span32 = on || st.rom_size < 2 ? 0 : st.rom_size - 2;
}

/* ---- Musashi callbacks: fast paths for plain RAM and the ROM ----
 *
 * The ROM's: TOS's code runs from there, every instruction word read
 * through these (the MaTouch's TOS 2.06 desktop spent 11% of core 1 in
 * slow_read16(), in flash, walking past low memory, RAM and the empty
 * space first, 2026-12-01)
 */

unsigned int ST_HOT m68k_read_memory_8(unsigned int a)
{
    if (a - LOW_MEM_END < st.fast_span) {
        return st.ram[a ^ 1];
    }
    if (a - st.rom_base < st.rom_span) {
        return st.rom[(a - st.rom_base) ^ 1];
    }
    return slow_read8(a);
}

unsigned int ST_HOT m68k_read_memory_16(unsigned int a)
{
#ifdef ST_TT
    if (a & 1) {
        return (m68k_read_memory_8(a) << 8) | m68k_read_memory_8(a + 1);
    }
#endif
    if (a - LOW_MEM_END < st.fast_span) {
        return rd16(st.ram, a);
    }
    if (a - st.rom_base < st.rom_span) {
        return rd16(st.rom, a - st.rom_base);
    }
    return slow_read16(a);
}

unsigned int ST_HOT m68k_read_memory_32(unsigned int a)
{
#ifdef ST_TT
    if (a & 1) {
        return ((uint32_t)m68k_read_memory_16(a) << 16) | m68k_read_memory_16(a + 2);
    }
#endif
    if (a - LOW_MEM_END < st.fast_span32) {
        return ((uint32_t)rd16(st.ram, a) << 16) | rd16(st.ram, a + 2);
    }
    if (a - st.rom_base < st.rom_span32) {
        uint32_t r = a - st.rom_base;
        return ((uint32_t)rd16(st.rom, r) << 16) | rd16(st.rom, r + 2);
    }
    uint32_t hi = slow_read16(a);
    return (hi << 16) | slow_read16(ADDR_NEXT(a + 2));
}

void ST_HOT m68k_write_memory_8(unsigned int a, unsigned int v)
{
    if (a - LOW_MEM_END < st.fast_span) {
        st.ram[a ^ 1] = v;
        video_wrote(a);
        return;
    }
    slow_write8(a, v);
}

void ST_HOT m68k_write_memory_16(unsigned int a, unsigned int v)
{
#ifdef ST_TT
    if (a & 1) {
        m68k_write_memory_8(a, (v >> 8) & 0xFF);
        m68k_write_memory_8(a + 1, v & 0xFF);
        return;
    }
#endif
    if (a - LOW_MEM_END < st.fast_span) {
        wr16(st.ram, a, v);
        video_wrote(a);
        return;
    }
    slow_write16(a, v);
}

void ST_HOT m68k_write_memory_32(unsigned int a, unsigned int v)
{
#ifdef ST_TT
    if (a & 1) {
        m68k_write_memory_16(a, v >> 16);
        m68k_write_memory_16(a + 2, v & 0xFFFF);
        return;
    }
#endif
    if (a - LOW_MEM_END < st.fast_span32) {
        wr16(st.ram, a, v >> 16);
        wr16(st.ram, a + 2, v & 0xFFFF);
        video_wrote(a);
        video_wrote(a + 2);
        return;
    }
    slow_write16(a, v >> 16);
    slow_write16(ADDR_NEXT(a + 2), v & 0xFFFF);
}

#ifdef ST_TT
#undef m68k_read_memory_8
#undef m68k_read_memory_16
#undef m68k_read_memory_32
#undef m68k_write_memory_8
#undef m68k_write_memory_16
#undef m68k_write_memory_32

/* ---- The TT's memory timing and the 68030's caches (2026-12-17) ----
 *
 * Musashi's 68030 times instructions as its cache case (every word from
 * the instruction cache, no wait): a real TT waits for ST-RAM (16 bits,
 * shared with the video), TT-RAM and the ROM (32 bits), and its 68030's
 * caches hide some of it. Each access the CPU makes is charged its
 * memory's extra clocks here (CPU clocks, ~32 MHz), unless a cache has it:
 * the instruction and data caches (16 lines of 4 longs each, direct
 * mapped by address bits 4-7) kept as tags only, timing alone (data always
 * comes from memory, so DMA never leaves them stale), as CACR says (read
 * at each slice's start, `tt_cache_slice()`: its clear bits act then and
 * read 0 after, as a 68030's do): enable, freeze, burst fill (TT-RAM's
 * nybble-mode DRAM alone bursts: a line in one go), the data cache written
 * through, a long write allocating with WA. I/O keeps its own waits
 * (`st_io_wait()`), uncached. With the caches off the 68030 still fetches
 * a long at a time: a fetch in the long before costs nothing. The costs
 * were fitted to GEMBench 6.31's two real TTs (its sets TT16MED: TOS 3.06,
 * both caches, from TT-RAM; TTNOCACH: no caches, from ST-RAM; the host's
 * ST_TT_TIMING overrides them, ST_TT_NOCACHE the caches): ST-RAM 10 a word
 * or a long (the fit wanted them the same), TT-RAM 5 a long and 12 a burst
 * line, the ROM 11 a long and 5 more for an instruction (the ROM's code
 * fitted apart from GEMBench's own ROM reads: VDI's tests). Every test
 * then within 0.88-1.12 of both machines' times, the geometric means 0.98
 * and 0.99 (0.42 before, everything at the cache case's speed); the two
 * machines differ from each other by that much (RAM Access 15.3 s cached
 * against 14.7 uncached).
 */
extern int m68ki_remaining_cycles;
int st_tt_timing[TT_TIMING_N] = {
    [TT_ST_WORD] = 10, [TT_ST_LONG] = 10, [TT_TT] = 5, [TT_TT_BURST] = 12, [TT_ROM] = 11, [TT_FETCH] = 5,
};
bool st_tt_no_cache;                        /* (the host's ST_TT_NOCACHE: the caches as if off) */

/* The Falcon's (st_init()): a 16-bit bus at 16 MHz against the cache
 * case's 2-clock 32-bit cycles; fitted (2026-12-17) to GEMBench 6.31's
 * FALCON30 set (a real Falcon: TOS 4.04, both caches, the blitter, from
 * ST-RAM, in ST Medium) run by script in tt_host: ST-RAM 2 a word and 5 a
 * long, the ROM 7 a long and 2 more for an instruction, the blitter at 16
 * MHz 3 bus cycles an access (TT_BLIT in halves: $FF8007 bit 2, as TOS 4
 * sets it); every test but Float Math within 0.93-1.09 of the real one, the
 * geometric mean 1.000 (1.10 with the bus's arithmetic alone and an 8 MHz
 * blitter's 4). The Videl's share of the bus (TT_VIDEL, falcon.c): 11
 * sixteenths of a bus clock a screen word, fitted to CoreMark 1.0's Atari
 * port on a real Falcon (its results page: 6.49 in ST High, 5.38 in true
 * colour; here on a VGA monitor 6.50 and 5.38); GEMBench's set then within
 * 0.96-1.10 (RAM Access 1.08 on VGA, 1.03 on RGB: the set's monitor not
 * said), the geometric mean 1.018 and 1.006
 */
static const int s_falcon_timing[TT_TIMING_N] = {
    [TT_ST_WORD] = 2, [TT_ST_LONG] = 5, [TT_TT] = 0, [TT_TT_BURST] = 0, [TT_ROM] = 7, [TT_FETCH] = 2, [TT_BLIT] = 6,
    [TT_VIDEL] = 11,
};
static const int s_tt_timing_default[TT_TIMING_N] = {
    [TT_ST_WORD] = 10, [TT_ST_LONG] = 10, [TT_TT] = 5, [TT_TT_BURST] = 12, [TT_ROM] = 11, [TT_FETCH] = 5,
};

void tt_timing_defaults(void)
{
    memcpy(st_tt_timing, ST_FALCON() ? s_falcon_timing : s_tt_timing_default, sizeof(st_tt_timing));
}

#define CACR_EI     0x0001
#define CACR_FI     0x0002
#define CACR_IBE    0x0010
#define CACR_ED     0x0100
#define CACR_FD     0x0200
#define CACR_DBE    0x1000
#define CACR_WA     0x2000
#define CACR_CLEARS 0x0C0C                  /* CI, CEI, CD, CED: they read 0 */

enum { R_ST, R_TT, R_ROM, R_IO };
static uint32_t s_icache[64], s_dcache[64]; /* a long's address | 1, by address bits 2-7 */
static uint32_t s_cacr, s_last_fetch;

void tt_cache_slice(void)
{
    uint32_t cacr = m68k_get_reg(NULL, M68K_REG_CACR);
    if (cacr & CACR_CLEARS) {
        if (cacr & 0x0008) {
            memset(s_icache, 0, sizeof(s_icache));
        }
        if (cacr & 0x0800) {
            memset(s_dcache, 0, sizeof(s_dcache));
        }
        cacr &= ~CACR_CLEARS;               /* (CEI and CED: an entry each, not followed) */
        m68k_set_reg(M68K_REG_CACR, cacr);
    }
    s_cacr = st_tt_no_cache ? 0 : cacr;
}

static inline int region(uint32_t a)
{
    if (a < st.ram_size) {
        return R_ST;
    }
    if (a - TT_RAM_START < st.tt_ram_size) {
        return R_TT;
    }
    a &= 0xFFFFFF;
    if (a - st.rom_base < st.rom_size) {
        return R_ROM;
    }
    return a >= IO_START ? R_IO : R_ST;     /* (the cartridge, empty space: the ST's bus) */
}

static inline void wait_clocks(int clocks)
{
    if (st.cpu_running) {
        m68ki_remaining_cycles -= clocks;
    }
}

/* An access's time, its memory's extra clocks; on a Falcon line the Videl
 * shows, an ST-RAM access waits for the bus the Videl leaves: its time
 * (its own bus cycles, bus clocks, and the extra) x st_videl_load / 256
 * more, the fractions carried
 */
int st_videl_load;
static unsigned s_videl_frac;

static inline void access_wait(int r, int clocks, int bus)
{
    if (r == R_ST && st_videl_load) {
        unsigned x = (unsigned)(clocks + bus) * (unsigned)st_videl_load + s_videl_frac;
        clocks += (int)(x >> 8);
        s_videl_frac = x & 255;
    }
    wait_clocks(clocks);
}

/* A long's (or a cache fill's) extra clocks from its memory */
static inline int long_cost(int r)
{
    return r == R_ST ? st_tt_timing[TT_ST_LONG] : r == R_TT ? st_tt_timing[TT_TT] :
           r == R_ROM ? st_tt_timing[TT_ROM] : 0;
}

/* Through a cache: false on a hit; on a miss the line or long filled
 * (unless frozen) and its time charged
 */
static inline void cache_miss(uint32_t *cache, uint32_t a, int r, uint32_t burst, uint32_t freeze, int extra)
{
    uint32_t lw = (a & ~3u) | 1;
    uint32_t *e = &cache[(a >> 2) & 63];
    if (*e == lw) {
        return;
    }
    if (!(s_cacr & freeze)) {
        if ((s_cacr & burst) && r == R_TT) {
            uint32_t *line = &cache[(a >> 2) & 60], base = (a & ~15u) | 1;
            for (int i = 0; i < 4; i++) {
                line[i] = base + 4 * i;
            }
            wait_clocks(st_tt_timing[TT_TT_BURST] + extra);
            return;
        }
        *e = lw;
    }
    access_wait(r, long_cost(r) + extra, 4);
}

/* An instruction word or PC-relative operand at a */
static inline void fetch_time(uint32_t a)
{
    int r = region(a);
    if (r == R_IO) {
        return;
    }
    if (s_cacr & CACR_EI) {
        cache_miss(s_icache, a, r, CACR_IBE, CACR_FI, r == R_ROM ? st_tt_timing[TT_FETCH] : 0);
        return;
    }
    uint32_t lw = (a & ~3u) | 1;
    if (lw != s_last_fetch) {
        s_last_fetch = lw;
        access_wait(r, long_cost(r) + (r == R_ROM ? st_tt_timing[TT_FETCH] : 0), 4);
    }
}

static inline void read_time(uint32_t a, int size)
{
    int r = region(a);
    if (r == R_IO) {
        return;
    }
    if (s_cacr & CACR_ED) {
        cache_miss(s_dcache, a, r, CACR_DBE, CACR_FD, 0);   /* (a fill reads the whole long) */
        return;
    }
    access_wait(r, r == R_ST && size < 4 ? st_tt_timing[TT_ST_WORD] : long_cost(r), size < 4 ? 2 : 4);
}

static inline void write_time(uint32_t a, int size)
{
    int r = region(a);
    if (r == R_IO) {
        return;
    }
    access_wait(r, r == R_ST && size < 4 ? st_tt_timing[TT_ST_WORD] : long_cost(r), size < 4 ? 2 : 4);
    if ((s_cacr & (CACR_ED | CACR_WA)) == (CACR_ED | CACR_WA) && size == 4 && !(a & 3)) {
        s_dcache[(a >> 2) & 63] = a | 1;    /* (written through; a hit just stays) */
    }
}

unsigned int ST_HOT m68k_read_memory_8(unsigned int a)
{
    read_time(a, 1);
    return bus_read8(a);
}

unsigned int ST_HOT m68k_read_memory_16(unsigned int a)
{
    read_time(a, 2);
    return bus_read16(a);
}

unsigned int ST_HOT m68k_read_memory_32(unsigned int a)
{
    read_time(a, 4);
    return bus_read32(a);
}

void ST_HOT m68k_write_memory_8(unsigned int a, unsigned int v)
{
    write_time(a, 1);
    bus_write8(a, v);
}

void ST_HOT m68k_write_memory_16(unsigned int a, unsigned int v)
{
    write_time(a, 2);
    bus_write16(a, v);
}

void ST_HOT m68k_write_memory_32(unsigned int a, unsigned int v)
{
    write_time(a, 4);
    bus_write32(a, v);
}

unsigned int ST_HOT m68k_fetch_memory_8(unsigned int a)
{
    fetch_time(a);
    return bus_read8(a);
}

unsigned int ST_HOT m68k_fetch_memory_16(unsigned int a)
{
    fetch_time(a);
    return bus_read16(a);
}

unsigned int ST_HOT m68k_fetch_memory_32(unsigned int a)
{
    fetch_time(a);
    fetch_time(a + 2);                      /* (the next long's, if it crosses) */
    return bus_read32(a);
}
#endif

uint16_t st_peek16(uint32_t a)
{
#ifdef ST_TT
    if (a - TT_RAM_START < st.tt_ram_size) {
        return rd16(st.tt_ram, (a - TT_RAM_START) & ~1u);
    }
    if (a > 0xFFFFFF && a < 0xFF000000u) {
        return 0;
    }
#endif
    a &= 0xFFFFFE;
    if (a < 8) {
        return rd16(st.rom, a);
    }
    if (a < st.ram_size) {
        return rd16(st.ram, a);
    }
    if (in_rom(a)) {
        return rd16(st.rom, a - st.rom_base);
    }
    if (in_cart(a)) {
        return rd16(st.cart, a - CART_START);
    }
    return 0;
}

uint8_t st_peek8(uint32_t a)
{
    uint16_t w = st_peek16(a & ~1u);
    return (a & 1) ? (w & 0xFF) : (w >> 8);
}

uint32_t st_peek32(uint32_t a)
{
    return ((uint32_t)st_peek16(a) << 16) | st_peek16(a + 2);
}

bool st_ram_range(uint32_t a, uint32_t len)
{
#ifdef ST_TT
    if (a - TT_RAM_START < st.tt_ram_size) {
        return len <= st.tt_ram_size - (a - TT_RAM_START);
    }
#endif
    return a < st.ram_size && len <= st.ram_size - a;
}

#ifdef ST_TT
/* A byte of RAM the emulator reaches: ST-RAM's or TT-RAM's, else NULL */
static uint8_t *ram_byte(uint32_t a)
{
    if (a < st.ram_size) {
        return &st.ram[a ^ 1];
    }
    if (a - TT_RAM_START < st.tt_ram_size) {
        return &st.tt_ram[(a - TT_RAM_START) ^ 1];
    }
    return NULL;
}
#endif

void st_poke8(uint32_t a, uint8_t v)
{
    if (a < st.ram_size) {
        st.ram[a ^ 1] = v;
        video_wrote(a);
    }
#ifdef ST_TT
    else if (a - TT_RAM_START < st.tt_ram_size) {
        st.tt_ram[(a - TT_RAM_START) ^ 1] = v;
    }
#endif
}

void st_poke16(uint32_t a, uint16_t v)
{
    if (a + 1 < st.ram_size) {
        wr16(st.ram, a & ~1u, v);
        video_wrote(a & ~1u);
    }
#ifdef ST_TT
    else if (a - TT_RAM_START + 1 < st.tt_ram_size) {
        wr16(st.tt_ram, (a - TT_RAM_START) & ~1u, v);
    }
#endif
}

void st_poke32(uint32_t a, uint32_t v)
{
    st_poke16(a, v >> 16);
    st_poke16(a + 2, v & 0xFFFF);
}

void st_ram_write(uint32_t a, const uint8_t *src, uint32_t len)
{
#ifdef ST_TT
    if (a >= st.ram_size) {
        for (uint32_t i = 0; i < len; i++) {
            uint8_t *p = ram_byte(a + i);
            if (p != NULL) {
                *p = src[i];
            }
        }
        return;
    }
#endif
    for (uint32_t i = 0; i < len; i++) {
        st.ram[(a + i) ^ 1] = src[i];
    }
    video_wrote_range(a, len);
}

void st_ram_read(uint32_t a, uint8_t *dst, uint32_t len)
{
#ifdef ST_TT
    if (a >= st.ram_size) {
        for (uint32_t i = 0; i < len; i++) {
            uint8_t *p = ram_byte(a + i);
            dst[i] = p != NULL ? *p : 0;
        }
        return;
    }
#endif
    for (uint32_t i = 0; i < len; i++) {
        dst[i] = st.ram[(a + i) ^ 1];
    }
}

unsigned int m68k_read_disassembler_16(unsigned int a)
{
    return st_peek16(a);
}

unsigned int m68k_read_disassembler_32(unsigned int a)
{
    return ((uint32_t)st_peek16(a) << 16) | st_peek16(a + 2);
}
