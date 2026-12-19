/*
 * STE machine: reset, frame loop and the GLUE interrupt logic.
 */
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "m68k.h"
#include "st_internal.h"
#include "emudbg.h"

/* TOS system variables */
#define SV_MEMVALID     0x420
#define SV_MEMCNTLR     0x424
#define SV_PHYSTOP      0x42E
#define SV_MEMVAL2      0x43A
#define SV_VBCLOCK      0x462
#define SV_HZ_200       0x4BA
#define SV_MEMVAL3      0x51A
#ifdef ST_TT
#define SV_RAMTOP       0x5A4           /* the TT-RAM's end (TOS 3), valid with... */
#define SV_RAMVALID     0x5A8           /* ...$1357BD13 here */
#endif

#define BUS_ERROR_ADDRESSES     24      /* distinct addresses logged */
#define BUS_ERROR_REPORT_FRAMES 250     /* summary at most every ~5 s */

st_machine_t st;

static void write_long(uint32_t a, uint32_t v)
{
    *(uint16_t *)(st.ram + a) = v >> 16;
    *(uint16_t *)(st.ram + a + 2) = v & 0xFFFF;
}

static uint32_t read_long(uint32_t a)
{
    return ((uint32_t)st_peek16(a) << 16) | st_peek16(a + 2);
}

/* MMU bank configuration for the RAM size: bank 0 in bits 3-2, bank 1 in
 * bits 1-0, each %00 = 128 KB, %01 = 512 KB, %10 = 2 MB.
 */
static uint8_t memory_controller_byte(uint32_t ram_size)
{
    switch (ram_size) {
    case 512 * 1024:        return 0x04;
    case 1024 * 1024:       return 0x05;
    case 2048 * 1024:       return 0x08;
    case 2560 * 1024:       return 0x09;
    default:                return 0x0A;    /* 4 MB */
    }
}

bool st_supervisor(void)
{
#ifdef ST_TT
    if (m68k_mmu_walking()) {
        return true;                        /* (the 68030's table walk: supervisor data; TOS 3.06's tables at $700) */
    }
#endif
    return (m68k_get_reg(NULL, M68K_REG_SR) & 0x2000) != 0;
}

/* Bus errors: each new address once (up to BUS_ERROR_ADDRESSES), then a
 * summary of the rest now and then, so a program probing for hardware in a
 * loop doesn't flood the log but every kind of access shows up.
 */
static struct {
    uint32_t seen[BUS_ERROR_ADDRESSES];
    int seen_count;
    uint32_t reported;              /* bus_errors at the last summary */
    uint32_t report_frame;
} berr;

void st_bus_error(uint32_t address, bool write)
{
    st.bus_errors++;
#ifdef ST_TT
    uint32_t pc = m68k_get_reg(NULL, M68K_REG_PPC);     /* (a 68030's 32 bits) */
    uint32_t key = (address & ~1u) | write;
#else
    uint32_t pc = m68k_get_reg(NULL, M68K_REG_PPC) & 0xFFFFFF;
    uint32_t key = (address & 0xFFFFFE) | write;
#endif
    bool fresh = true;
    for (int i = 0; i < berr.seen_count; i++) {
        if (berr.seen[i] == key) {
            fresh = false;
            break;
        }
    }
    if (fresh && berr.seen_count < BUS_ERROR_ADDRESSES) {
        berr.seen[berr.seen_count++] = key;
        ST_LOGW("bus error: %s $%06lx at PC $%06lx, SSP $%06lx", write ? "write" : "read",
                (unsigned long)address, (unsigned long)pc,
                (unsigned long)m68k_get_reg(NULL, M68K_REG_ISP));
        berr.reported = st.bus_errors;
        berr.report_frame = st.frames;
    } else if (st.frames - berr.report_frame >= BUS_ERROR_REPORT_FRAMES) {
        ST_LOGW("%lu more bus errors, last: %s $%06lx at PC $%06lx",
                (unsigned long)(st.bus_errors - berr.reported), write ? "write" : "read",
                (unsigned long)address, (unsigned long)pc);
        berr.reported = st.bus_errors;
        berr.report_frame = st.frames;
    }
    m68k_bus_error(address, write);
}

/* GEMDOS asks the BIOS for its memory parameter block once at boot
 * (Getmpb, trap #13 function 0): remember where it is, to read the free
 * memory list from it
 */
void m68k_host_exception(unsigned int vector)
{
    if (vector != 45 || st.mpb != 0) {
        return;
    }
    uint32_t sp = m68k_get_reg(NULL, M68K_REG_A7);
    uint32_t args = (st_peek16(sp) & 0x2000) ? sp + ST_EXC_FRAME : m68k_get_reg(NULL, M68K_REG_USP);
    if (st_peek16(args) == 0) {
        st.mpb = st_peek32(args + 2);
    }
}

bool st_ram_free(uint32_t *total, uint32_t *largest)
{
    *total = *largest = 0;
    if (st.mpb == 0) {
        return false;
    }
    /* Memory descriptors: link, start, length, owner */
    uint32_t md = st_peek32(st.mpb);
    for (int n = 0; md != 0 && n < 1000; n++) {
        if (!st_ram_range(md, 16)) {
            return false;
        }
        uint32_t len = st_peek32(md + 8);
        *total += len;
        if (len > *largest) {
            *largest = len;
        }
        md = st_peek32(md);
    }
    return true;
}

/* Double bus fault: the 68000 stops until the next reset */
void m68k_host_halted(void)
{
    if (st.halted) {
        return;
    }
    st.halted = true;
    ST_LOGW("CPU halted (double bus fault): PC $%06lx, SR $%04x, SSP $%06lx, USP $%06lx, "
            "A0 $%08lx, D0 $%08lx, %lu bus errors",
            (unsigned long)(m68k_get_reg(NULL, M68K_REG_PPC) & 0xFFFFFF),
            m68k_get_reg(NULL, M68K_REG_SR), (unsigned long)m68k_get_reg(NULL, M68K_REG_ISP),
            (unsigned long)m68k_get_reg(NULL, M68K_REG_USP),
            (unsigned long)m68k_get_reg(NULL, M68K_REG_A0),
            (unsigned long)m68k_get_reg(NULL, M68K_REG_D0), (unsigned long)st.bus_errors);
}

void st_update_irq(void)
{
#ifdef ST_TT
    bool tt = st.model == ST_MODEL_TT;
    bool mfp_level = mfp_irq() || (tt && ttmfp_irq()) ||   /* (both MFPs at 6) */
                     (ST_FALCON() && falcon_dsp_irq());   /* (the Falcon's DSP at 6 too) */
    int level = mfp_level ? ST_IRQ_MFP :
                ST_030() && (tt_scc_irq() || (tt && tt_vme_irq())) ? ST_IRQ_SCC :   /* (the SCC at 5; the TT's
                                                                    VME card's IRQ 5) */
#else
    int level = mfp_irq() ? ST_IRQ_MFP :
#endif
                st.vbl_pending ? ST_IRQ_VBL :
                st.hbl_pending ? ST_IRQ_HBL : 0;
    if (level != st.irq_level) {
        bool raised = level > st.irq_level;
        st.irq_level = level;
        m68k_set_irq(level);
        /* Musashi only samples the IRQ lines when a timeslice starts */
        if (raised) {
            m68k_end_timeslice();
        }
    }
}

/* The 68000's waits, in bus cycles: taken from Musashi's remaining cycles,
 * in its own at its speed
 */
void st_cpu_wait(int bus)
{
    extern int m68ki_remaining_cycles;
    if (st.cpu_line_cycles != st.line_cycles && st.cpu_line_cycles != 0) {
        bus = bus * st.cpu_line_cycles / st.line_cycles;
    }
    if (st.cpu_running) {
        m68ki_remaining_cycles -= bus;
    } else {
        st.cycle_in_line += bus;        /* (between slices: the next one shorter) */
    }
}

/* A 6800-style access (VPA: the ACIAs, HBL's and VBL's acknowledge) waits
 * for the E clock (the bus clock / 10): `fixed` bus cycles, then to E's
 * next edge
 */
int st_e_wait(int fixed)
{
    int now = st.e_phase + st_bus_cycle_in_line();
    return fixed + (10 - now % 10) % 10;
}

/* The ST's 68000 pads each internal gap of 2 cycles to a bus slot (4).
 * Rounding an instruction's time up (M68K_BUS_SLOTS) covers one gap; one
 * with two loses 4 more: LEA and PEA with an index ((d8,An,Xn),
 * (d8,PC,Xn): LEA 16, not 12) and MOVE with an index on both sides
 * (MOVE.W 28, not 24), as Hatari's cycle-exact 68000 has them
 * (tools/cpuprobe.py). An index's one gap comes before the operand's
 * access: padded in the table too, the same alone, but a wait there (the
 * YM's 1) adds to the padded time: move.l (d8,An,Xn),(An) to the YM 32,
 * not 28 (ULM's music players). Not where the table's time isn't the
 * instruction's start (MULU/DIVU's add theirs) or the low bits no address
 * (branches, MOVEQ, register shifts, lines A and F).
 *
 * An instruction that starts with such a gap (an index or predecrement
 * operand read first, JMP and JSR through a displacement: Musashi's
 * m68k_slot_lead()) has its wait in the table whatever its time, MULU and
 * DIVU too: one that ends with one as well then rounds up as it ends
 * (add.l -(a0),d1 20, not 16), and only an instruction that ends with
 * internal steps ends at mid-slot, where the next one's starting gap fits
 * (pairing, Musashi's M68K_BUS_SLOTS: exg + bra 16, not 20)
 */
#ifndef ST_TT
static void slot_gaps(uint8_t *cycles)
{
    for (int op = 0; op < 0x10000; op++) {
        int mode = (op >> 3) & 7, reg = op & 7, top = op >> 12;
        bool index = mode == 6 || (mode == 7 && reg == 3);
        bool lea = (op & 0xF1C0) == 0x41C0;
        bool pea = (op & 0xFFC0) == 0x4840;
        bool move_to_index = (op & 0xC000) == 0 && (op & 0x3000) != 0 && ((op >> 6) & 7) == 6;
        if (index && (lea || pea || move_to_index)) {
            cycles[op] += 4;
            continue;
        }
        bool lead = m68k_slot_lead(op) == 1;
        if (lead && m68k_slot_tail_end(op)) {
            cycles[op] += 2;
            continue;
        }
        bool address = !(top == 0x6 || top == 0x7 || top == 0xA || top == 0xF ||
                         (top == 0xE && (op & 0xC0) != 0xC0) || (op & 0xB0C0) == 0x80C0);
        if (((address && index) || move_to_index || lead) && (cycles[op] & 3) == 2) {
            cycles[op] += 2;
        }
    }
}
#endif

#define HBL_ACK 20      /* (bus cycles into an interrupt's exception) */

/* An autovector's acknowledge: 10 cycles, then E's next edge, and the
 * exception's next access on the bus's 4-cycle grid (Hatari's 56, 60 or
 * 64 an interrupt)
 */
static int vpa_ack_wait(void)
{
    return (st_e_wait(10) + 3) & ~3;
}

static int int_ack(int level)
{
    int vector = M68K_INT_ACK_AUTOVECTOR;

    /* The acknowledge's own time (Hatari's, tools/cpuprobe.py): the MFP
     * puts its vector on the bus 12 cycles late (56 an interrupt);
     * HBL and VBL are autovectored through VPA, so E-clock synced
     * (56, 60 or 64)
     */
    switch (level) {
    case ST_IRQ_MFP:
#ifdef ST_TT
        /* (the ST's MFP first, then the TT-MFP) */
        if (ST_FALCON() && falcon_dsp_irq()) {
            vector = falcon_dsp_vector();   /* (the DSP first, its IVR: Hatari's) */
            st_update_irq();
            return vector;
        }
        vector = st.model == ST_MODEL_TT && !mfp_irq() && ttmfp_irq() ? ttmfp_ack() : mfp_ack();
#else
        vector = mfp_ack();
#endif
        st_cpu_wait(12);
        break;
    case ST_IRQ_VBL:
        st.vbl_pending = false;
        st_cpu_wait(vpa_ack_wait());
        break;
    case ST_IRQ_HBL:
        st.hbl_pending = false;
        /* The GLUE clears its request in the acknowledge cycle, 20 cycles
         * into the exception: one begun in a line's last 20 cycles clears
         * the next line's request too (tools/lenprobe.py hblwin50s, as
         * Hatari has it: a STOP from cycle 488 wakes on its line's HBL and
         * a second STOP after the handler waits for the line after next.
         * Sleepwalker's two STOPs at line 31's end: its top border opened
         * at line 32 instead of 33, kept shut, in 1 frame of 5)
         */
        if (st_bus_cycle_in_line() + HBL_ACK >= st.line_cycles) {
            st.hbl_acked_next = true;
        }
        st_cpu_wait(vpa_ack_wait());
        break;
#ifdef ST_TT
    case ST_IRQ_SCC: {
        int v = tt_scc_irq() || st.model != ST_MODEL_TT ? tt_scc_ack() : tt_vme_ack();  /* (the SCC first) */
        vector = v >= 0 ? v : (int)M68K_INT_ACK_AUTOVECTOR;
        break;
    }
#endif
    default:
        vector = M68K_INT_ACK_SPURIOUS;
        break;
    }
    st_update_irq();
    return vector;
}

/* RESET instruction: resets the peripherals, not the CPU */
static void reset_instruction(void)
{
    st_io_reset();
}

/* ---- The debugger (emudbg.h) ---- */

static uint8_t dbg_peek(void *ctx, uint32_t a)
{
    (void)ctx;
    return st_peek8(a);
}

static void dbg_poke(void *ctx, uint32_t a, uint8_t v)
{
    (void)ctx;
    st_poke8(a, v);
}

#if EMUDBG_ENABLED     /* (P4OS: the 68000's description only with the debugger) */
static emudbg_cpu_t s_dbg_cpus[] = {
    { .name = "68000", .arch = &emudbg_arch_68000, .peek = dbg_peek, .poke = dbg_poke },
};

static void dbg_where(char *buf, size_t len)
{
    snprintf(buf, len, "frame %lu, line %d", (unsigned long)st.frames, st.line);
}

static void dbg_screen(int *width, int *height)
{
    st_screen_mode_t m;
    st_get_screen_mode(&m);
    *width = m.width;
    *height = m.height;
}

static emudbg_machine_t s_dbg = {
    .name = "Atari STE",
    .cpus = s_dbg_cpus,
    .cpu_count = 1,
    .where = dbg_where,
    .reset = st_reset,
    .screen = dbg_screen,
    .render_line = st_render_line_rgb565,
};
#endif

bool st_init(const st_config_t *config)
{
    const uint8_t *tos = config->tos;
    uint32_t base = ((uint32_t)tos[8] << 24) | (tos[9] << 16) | (tos[10] << 8) | tos[11];

#ifdef ST_TT
    bool tos_size_ok = config->tos_size == 192 * 1024 || config->tos_size == 256 * 1024;
    if (config->model == ST_MODEL_TT || config->model == ST_MODEL_FALCON) {
        tos_size_ok = config->tos_size == 512 * 1024 && base == 0xE00000;   /* (TOS 3.06, 4.0x) */
    }
    if (tos[0] != 0x60 || (base != 0xE00000 && base != 0xFC0000) || !tos_size_ok) {
#else
    if (tos[0] != 0x60 || (base != 0xE00000 && base != 0xFC0000) ||
        (config->tos_size != 192 * 1024 && config->tos_size != 256 * 1024)) {
#endif
        ST_LOGW("unsupported TOS image (base $%06lx, %lu bytes)",
                (unsigned long)base, (unsigned long)config->tos_size);
        return false;
    }

    memset(&st, 0, sizeof(st));
    /* The E clock's phase at power-on, as Hatari's: tools/acprobe.py's
     * interrupts over an ACIA poll (20 frames, five phases) all Hatari's
     * with 8, none of its phases' pattern with 0 (The Overscan Demos'
     * main loop: 28% of its frames sheared, Hatari 8%)
     */
    st.e_phase = 8;
    st.ram = config->ram;
    st.ram_size = config->ram_size;
    st.rom = config->rom;
    st.rom_base = base;
    st.rom_size = config->tos_size;
    st_count_accesses(false);           /* (after the sizes: the fast paths' spans) */
    st.boot_monitor = config->monitor;
    st.any_resolution = config->any_resolution;
    st.model = config->model;
    st.blitter = !config->no_blitter && st.model != ST_MODEL_ST;     /* (an ST has none) */
#ifdef ST_TT
    st.tt_ram = config->tt_ram;
    st.tt_ram_size = config->tt_ram != NULL ? config->tt_ram_size : 0;
    if (st.model == ST_MODEL_TT) {
        st.blitter = false;             /* (the TT has none) */
    }
    if (st.model == ST_MODEL_FALCON) {
        st.tt_ram_size = 0;             /* (no TT-RAM: its 24 address lines) */
        st.falcon_monitor = config->falcon_monitor;
    }
    st.fpu = st.model == ST_MODEL_FALCON ? config->fpu :
             st.model == ST_MODEL_TT ? (config->fpu == ST_FPU_68881 ? ST_FPU_68881 : ST_FPU_68882) : ST_FPU_NONE;
#endif
    st.start_resolution = config->start_resolution;
    st.resolution_changed = config->resolution_changed;
    st.desktop_resolution = -1;
    st.cpu_speed = st.cpu_speed_want = ST_CPU_SPEED_8MHZ;
    st.cpu_speed_max = config->max_cpu_speed;
#ifdef ST_TT
    if (st.model == ST_MODEL_TT) {
        st.cpu_speed = st.cpu_speed_want = 4 * ST_CPU_SPEED_8MHZ;   /* (32 MHz) */
    }
    if (st.model == ST_MODEL_FALCON) {
        st.cpu_speed = st.cpu_speed_want = 2 * ST_CPU_SPEED_8MHZ;   /* (16 MHz) */
    }
    tt_timing_defaults();
#endif

    /* Word-swapped working copy of the ROM */
    for (uint32_t i = 0; i < st.rom_size; i += 2) {
        *(uint16_t *)(st.rom + i) = (tos[i] << 8) | tos[i + 1];
    }

    st.tos_version = (tos[2] << 8) | tos[3];
    st.hd_folder = config->hd_path != NULL;
    tos_patch_apply(st.tos_version, st.any_resolution);
    tos_patch_start_hz(config->start_hz);
    audio_init();
    gemdos_init(config->hd_path, config->hd_boot);

    m68k_init();
#ifdef ST_TT
    /* The TT's 68030 with its MMU, and the 68881 or 68882 beside it */
    m68k_set_cpu_type(M68K_CPU_TYPE_68030);
    /* (1 a 68881, 2 a 68882: their FSAVE frames and times; the Falcon's
     * socket empty unless asked: a 68030 alone takes line 1111 for FPU
     * instructions, esp32emu's Musashi since 2026-12-17) */
    m68k_set_fpu(st.fpu);
#else
    m68k_set_cpu_type(M68K_CPU_TYPE_68000);
#endif
    static void *own_tables;
    void *tables = config->opcode_tables;
    if (tables == NULL) {
        if (own_tables == NULL) {
            own_tables = malloc(ST_OPCODE_TABLES_SIZE);
        }
        tables = own_tables;
    }
    if (tables != NULL) {
        m68k_use_table_copies(tables);
#ifndef ST_TT
        slot_gaps((uint8_t *)tables + 0x10000 * sizeof(void *));
#endif
        m68k_cycles_changed();          /* (Musashi's packed table, the S3's: these cycles) */
        ST_LOGI("68000 tables copied%s", m68k_packed_dispatch() ? ", packed (a handler and its cycles a word)" : "");
    }
    m68k_set_int_ack_callback(int_ack);
    m68k_set_reset_instr_callback(reset_instruction);

#ifdef ST_TT
    const char *model_name = st.model == ST_MODEL_ST ? "ST" : st.model == ST_MODEL_MEGA_STE ? "Mega STE" : "STE";
    if (st.model == ST_MODEL_TT) {
        model_name = "TT030";
        ST_LOGI("TT030: 68030 at 32 MHz with a %s, %lu KB TT-RAM", st.fpu == ST_FPU_68881 ? "68881" : "68882",
                (unsigned long)(st.tt_ram_size / 1024));
    }
    if (st.model == ST_MODEL_FALCON) {
        model_name = "Falcon030";
        ST_LOGI("Falcon030: 68030 at 16 MHz%s, %s monitor",
                st.fpu == ST_FPU_68882 ? " with a 68882" : st.fpu == ST_FPU_68881 ? " with a 68881" : "",
                st.falcon_monitor == ST_FALCON_RGB ? "RGB" : st.falcon_monitor == ST_FALCON_TV ? "TV" :
                st.falcon_monitor == ST_FALCON_MONO ? "SM124" : "VGA");
    }
    /* (each branch a whole call: a directive inside a macro's arguments is
     * undefined, and MSVC's preprocessor doesn't take it)
     */
    ST_LOGI("%s, TOS %x.%02x at $%06lx, %lu KB RAM, %s monitor%s",
            model_name, tos[2], tos[3],
            (unsigned long)base, (unsigned long)(st.ram_size / 1024),
            st.boot_monitor == ST_MONITOR_MONO ? "mono" : "color",
            st.any_resolution ? ", any resolution" : "");
#else
    ST_LOGI("%s, TOS %x.%02x at $%06lx, %lu KB RAM, %s monitor%s",
            st.model == ST_MODEL_ST ? "ST" : st.model == ST_MODEL_MEGA_STE ? "Mega STE" : "STE", tos[2], tos[3],
            (unsigned long)base, (unsigned long)(st.ram_size / 1024),
            st.boot_monitor == ST_MONITOR_MONO ? "mono" : "color",
            st.any_resolution ? ", any resolution" : "");
#endif

    st_reset();
#if EMUDBG_ENABLED
    emudbg_set_machine(&s_dbg);
#endif
    return true;
}

/* STE: GPIP 7 is "monochrome monitor" (0 = mono) XOR "DMA sound active".
 * TOS reads the DMA sound state along with it and undoes the XOR.
 */
void st_update_gpip7(void)
{
#ifdef ST_TT
    if (ST_FALCON()) {
        /* The Falcon's GPIP 7 is the sound matrix's SNDINT alone (low
         * while a channel $FF8900 picks runs): its monitor is in $FF8006
         * (Hatari's)
         */
        mfp_set_gpip(MFP_GPIP_MONO, falcon_snd_sndint());
        return;
    }
#endif
    mfp_set_gpip(MFP_GPIP_MONO, (st.monitor != ST_MONITOR_MONO) ^ audio_dma_active());
}

void st_desktop_resolution(int rez)
{
    if (rez != st.desktop_resolution) {
        st.desktop_resolution = rez;
#ifdef ST_TT
        /* (TOS 3.06's: Getrez's TT modes too) */
        ST_LOGI("desktop resolution %s", rez == 0 ? "low" : rez == 1 ? "medium" : rez == 2 ? "high" :
                rez == 4 ? "TT medium" : rez == 6 ? "TT high" : "TT low");
#else
        ST_LOGI("desktop resolution %s", rez == 0 ? "low" : rez == 1 ? "medium" : "high");
#endif
        if (st.resolution_changed) {
            st.resolution_changed(rez);
        }
    }
}

void st_set_monitor(st_monitor_t monitor)
{
    if (monitor != st.monitor) {
        st.monitor = monitor;
        st_update_gpip7();
    }
}

void st_reset(void)
{
    memset(st.ram, 0, st.ram_size);
    st.first_gem_start = true;
    st.monitor = st.boot_monitor;

    /* TOS skips its memory sizing when these are valid, as after a warm
     * reset, so the MMU bank mirroring need not be emulated.
     */
    st.mmu_config = memory_controller_byte(st.ram_size);
    write_long(SV_MEMVALID, 0x752019F3);
    write_long(SV_MEMVAL2, 0x237698AA);
    write_long(SV_MEMVAL3, 0x5555AAAA);
    st.ram[SV_MEMCNTLR ^ 1] = st.mmu_config;
    write_long(SV_PHYSTOP, st.ram_size);
#ifdef ST_TT
    /* The TT-RAM as after a warm reset too: TOS 3.06 takes ramtop when
     * ramvalid says so, without probing for the RAM's end
     */
    if (st.model == ST_MODEL_TT) {
        if (st.tt_ram_size) {
            memset(st.tt_ram, 0, st.tt_ram_size);
            write_long(SV_RAMTOP, TT_RAM_START + st.tt_ram_size);
            write_long(SV_RAMVALID, 0x1357BD13);
        }
        tt_reset();
    }
    if (st.model == ST_MODEL_FALCON) {
        falcon_power_on();
        falcon_set_monitor(st.falcon_monitor);
        falcon_dsp_power_on();
    }
#endif

    st.hbl_pending = false;
    st.hbl_acked_next = false;
    st.vbl_pending = false;
    st.irq_level = 0;
    st.frames = 0;
    st.bus_errors = 0;
    st.halted = false;
    st.mpb = 0;
    memset(&berr, 0, sizeof(berr));
#ifdef ST_TT
    bool images = acsi_present() || (ST_030() && tt_scsi_present()) || (ST_FALCON() && falcon_ide_present());
    tos_patch_hd(st.tos_version, st.hd_folder && !images, st.hd_folder || images);
#else
    tos_patch_hd(st.tos_version, st.hd_folder && !acsi_present(), st.hd_folder || acsi_present());
#endif
    gemdos_reset();
    st_io_reset();
    st_megaste_reset();
    m68k_set_irq(0);
    m68k_pulse_reset();
}

void st_set_cpu_speed(unsigned speed)
{
    st.cpu_speed = st.cpu_speed_want = speed < ST_CPU_SPEED_8MHZ / 4 ? ST_CPU_SPEED_8MHZ / 4 : speed;
}

/* A speed the machine sets itself (the Mega STE's $FF8E21), from the next
 * line: the running line's cycles stay counted at the old one
 */
void st_want_cpu_speed(unsigned speed)
{
    if (st.cpu_speed_max != 0 && speed > st.cpu_speed_max) {
        speed = st.cpu_speed_max;
    }
    st.cpu_speed_want = speed;
}

unsigned st_cpu_speed(void)
{
    return st.cpu_speed;
}

/* Run the 68000 to bus cycle `bus` of the line (cycle_in_line carries the
 * overshoot of the previous line, and keeps this run's), stopping at each
 * MFP timer's underflow whose interrupt is enabled: the MFP brought up to
 * then requests it, and the 68000 takes it after the instruction it was
 * in (Musashi samples the interrupt lines as a slice starts). LINE_END:
 * the line's end as it is when each slice starts (a $FF820A write early in
 * the line changes the line's length: st_line_length())
 */
#define LINE_END    0x7FFFFFFF

static void run_to(int bus)
{
    if (st.halted) {
        /* A halted 68000 does nothing, not even take interrupts, until a
         * reset (Musashi would keep faulting on them)
         */
        st.cycle_in_line = 0;
        return;
    }
    for (;;) {
        /* (32 bits: a line's cycles times its CPU cycles fit; the P4
         * divides 64 bits in software)
         */
        int cycles = bus >= st.line_cycles ? st.cpu_line_cycles :
                     (int)((uint32_t)bus * (uint32_t)st.cpu_line_cycles / (uint32_t)st.line_cycles);
        if (st.cycle_in_line >= cycles) {
            break;
        }
        uint64_t now = st_bus_now();
        uint64_t event = mfp_next_event();
        if (event <= now) {
            mfp_sync(now);
            event = mfp_next_event();
        }
#ifdef ST_TT
        if (st.model == ST_MODEL_TT) {
            uint64_t tt_event = ttmfp_next_event();
            if (tt_event <= now) {
                ttmfp_sync(now);
                tt_event = ttmfp_next_event();
            }
            event = tt_event < event ? tt_event : event;
        }
#endif
        int limit = cycles;
        if (event - st.line_bus < (uint64_t)st.line_cycles) {
            /* (on the 4-cycle grid: Musashi rounds the slice's remaining
             * cycles, so a slice that ends off it moves every instruction
             * after it off the line's bus slots)
             */
            int at = (int)(event - st.line_bus);
            int cpu = (int)(((uint32_t)at * (uint32_t)st.cpu_line_cycles + st.line_cycles - 1) /
                            (uint32_t)st.line_cycles + 3) & ~3;
            limit = cpu < limit ? cpu : limit;
            limit = limit > st.cycle_in_line ? limit : st.cycle_in_line + 1;
        }
        st.slice_end_bus = st.line_bus + (uint32_t)limit * (uint32_t)st.line_cycles / (uint32_t)st.cpu_line_cycles;
#ifdef ST_TT
        tt_cache_slice();                   /* (CACR as the slice begins: mem.c) */
#endif
        st.cpu_running = true;
        int used = m68k_execute(limit - st.cycle_in_line);
        st.cpu_running = false;
        st.cycle_in_line += used;
    }
}

/* Timer B's event: 24 bus cycles after display enable falls (tools/tbprobe.py:
 * a handler from cycle 456 of a 50 Hz line, as Hatari has it; 20 until
 * 2026-11-30, when the probe measured a frame begun at 60 Hz, display
 * enable from 52, as a 50 Hz one). Display enable ends at 372, 376 or 464
 * (the right border open) and is decided by then; one that ended earlier
 * (164: high resolution in mid-line) gets its event at 400, late; the
 * bottom border's last lines theirs at 400 (video_line_fetches())
 */
#define TIMER_B_DELAY   24

static void timer_b(void)
{
    mfp_timer_event(MFP_TIMER_B);
}

/* This line's Timer B event taken (run_line(), or an MFP read before it) */
static bool s_tb_fired;
static const int s_de_ends[] = { 372, 376, 464 };

/* The 68000 takes an MFP read's data at its bus cycle's end: 8 cycles from
 * the access's start, 4 and the MFP's 4 waits (tools/tbprobe.py poll, as
 * Hatari has it; the access's time here has the waits already: 4 more). An instruction begun before the line's Timer B event
 * whose read comes at or after it sees the count stepped: the event then,
 * not after the instruction (The Overscan Demos' `cmp.b (a0),d0` poll on
 * Timer B's data left a pass late for 2 of its 6 phases, TODO 13). The
 * interrupt still comes after the instruction, as before.
 */
#define MFP_READ_DATA   4

void st_timer_b_due(void)
{
#ifdef ST_TT
    if (ST_030()) {                         /* (the TT's and the Falcon's lines: tt.c's timing) */
        int end = tt_line_de_end(st.line);
        if (!s_tb_fired && st.cpu_running && end >= 0 && st_access_cycle_in_line() >= end) {
            timer_b();
            s_tb_fired = true;
        }
        return;
    }
#endif
    if (s_tb_fired || !st.cpu_running || st.monitor == ST_MONITOR_MONO || !video_line_fetches()) {
        return;
    }
    int end = video_de_end();
    if (end < 0) {
        return;
    }
    for (int k = 0; k < 3; k++) {
        if (end <= s_de_ends[k]) {
            if (st_access_cycle_in_line() + MFP_READ_DATA >= s_de_ends[k] + TIMER_B_DELAY) {
                timer_b();
                s_tb_fired = true;
            }
            return;
        }
    }
}

/* The VBL interrupt comes 64 cycles into line 0 (tools/vblprobe.py: the
 * 68000 stopped, its handler from cycle 124 as Hatari's; HBL's at a line's
 * start, from 56-60). Until 2026-11-30 at line 0's start: Phaleon's VBL
 * handler opened the top border 64 cycles early, missed it, and ran into
 * the next frame for good
 */
#define VBL_DELAY   64

/* The line's length in bus cycles (video_line_length(): the GLUE's, from
 * the frequency at its cycles 44 and 48), set as the line begins and again
 * by a $FF820A write up to cycle 48; the 68000's slice then ends, its
 * planned end the old one
 */
void st_line_length(int n)
{
    if (n == st.line_cycles) {
        return;
    }
    st.line_cycles = n;
    st.cpu_line_cycles = (int)(((uint64_t)n * st.cpu_speed + ST_CPU_SPEED_8MHZ / 2) / ST_CPU_SPEED_8MHZ);
    if (st.cpu_running) {
        m68k_end_timeslice();
    }
}

#ifdef ST_TT
/* A TT line (tt.c's timing: its length fixed for the frame): the VBL 64
 * cycles into line 0, Timer B's event at display enable's end on the lines
 * shown, in every mode
 */
static void run_line_tt(void)
{
    if (st.line == 0) {
        run_to(VBL_DELAY);
        st.vbl_pending = true;
        st_update_irq();
    }
    s_tb_fired = false;
    if (ST_FALCON()) {
        st_videl_load = falcon_videl_load(st.line);
        falcon_line_start(st.line);
    }
    int end = tt_line_de_end(st.line);
    if (end >= 0) {
        run_to(end);
        if (!s_tb_fired) {
            timer_b();
            s_tb_fired = true;
        }
    }
    run_to(LINE_END);
    st.cycle_in_line = st.halted ? 0 : st.cycle_in_line - st.cpu_line_cycles;
    st.line_bus += st.line_cycles;
}
#endif

static void run_line(void)
{
#ifdef ST_TT
    if (ST_030()) {
        run_line_tt();
        return;
    }
#endif
    st_line_length(video_line_length());
    if (st.line == 0) {
        run_to(VBL_DELAY);
        video_frame_lines(VBL_DELAY);
        if (st.monitor != ST_MONITOR_MONO) {
            /* (line 0's length goes with the frame's: 508 when it's 60 Hz
             * at cycle 64, Hatari's; tools/lenprobe.py pulse50)
             */
            st_line_length(st.lines_per_frame > 300 ? 512 : 508);
        }
        st.vbl_pending = true;
        st_update_irq();
    }
    s_tb_fired = false;
    if (video_line_fetches() && st.monitor != ST_MONITOR_MONO) {
        for (int k = 0; k < 3 && !s_tb_fired; k++) {
            run_to(s_de_ends[k] + TIMER_B_DELAY);
            if (s_tb_fired) {
                break;                      /* (an MFP read took it) */
            }
            int end = video_de_end();
            if (end < 0) {
                break;
            }
            if (end <= s_de_ends[k]) {
                timer_b();
                s_tb_fired = true;
            }
        }
    }
    run_to(LINE_END);
    st.cycle_in_line = st.halted ? 0 : st.cycle_in_line - st.cpu_line_cycles;
    st.line_bus += st.line_cycles;          /* (the overshoot is the next line's) */
    bool fetched = video_hline_end();
    if (!s_tb_fired && fetched && st.monitor == ST_MONITOR_MONO) {
        timer_b();                          /* (monochrome lines: at the line's end) */
    }
}

void st_run_frame(void)
{
    acia_frame();
#ifdef ST_TT
    if (ST_030()) {
        tt_frame_start();                   /* (the TT's own timing, the Falcon's Videl's) */
        st.lines_per_frame = tt_frame_lines();
        st.line_cycles = tt_line_cycles();
    } else {
        video_start_frame();
    }
#else
    video_start_frame();
#endif
    st.cpu_line_cycles = (int)(((uint64_t)st.line_cycles * st.cpu_speed + ST_CPU_SPEED_8MHZ / 2) /
                               ST_CPU_SPEED_8MHZ);

    for (st.line = 0; st.line < st.lines_per_frame; st.line++) {
        if (st.cpu_speed != st.cpu_speed_want) {
            st.cpu_speed = st.cpu_speed_want;
            st.cpu_line_cycles = (int)(((uint64_t)st.line_cycles * st.cpu_speed + ST_CPU_SPEED_8MHZ / 2) /
                                       ST_CPU_SPEED_8MHZ);
        }
        st.hbl_pending = !st.hbl_acked_next;
        st.hbl_acked_next = false;
        st_update_irq();

        run_line();
        st.e_phase = (st.e_phase + st.line_cycles) % 10;
        blitter_line_end();
        mfp_sync(st.line_bus);              /* (the line's end: the next one's start) */
#ifdef ST_TT
        if (st.model == ST_MODEL_TT) {
            ttmfp_sync(st.line_bus);
        }
        if (ST_030()) {
            tt_rtc_line(st.line_bus);
            tt_scc_line(st.line_bus);
        }
        if (st.model == ST_MODEL_TT) {
            tt_vme_line(st.line_bus);
        }
        if (ST_FALCON()) {
            falcon_snd_advance(st.line_bus);    /* (the sound matrix's slots, the DSP) */
            falcon_ide_line();
        }
#endif
        acia_advance(st.line_cycles);
        fdc_advance(st.line_cycles);
        audio_sync();
    }
    audio_frame_end();
    st.frames++;
    if (st.reset_pending) {
        st.reset_pending = false;           /* (TOS 1.0x into or out of high resolution: gemdos.c) */
        st_reset();
    }
}

void st_get_status(st_status_t *status)
{
    status->frames = st.frames;
    status->pc = m68k_get_reg(NULL, M68K_REG_PC);
    status->sr = m68k_get_reg(NULL, M68K_REG_SR);
    status->hz_200 = read_long(SV_HZ_200);
    status->vbclock = read_long(SV_VBCLOCK);
    status->bus_errors = st.bus_errors;
    status->halted = st.halted;
    status->mmu_config = st.mmu_config;
    status->rom_base = st.rom_base;
    status->rom_size = st.rom_size;
}

/* (P4OS) What the machine took for itself, given back: the disks out (an
 * .msa packed again first), the files of drive C: closed, the buffers
 * freed. st_init() takes them again. The app closes and may be unloaded:
 * what stayed would be lost. */
void st_release(void)
{
    for (int d = 0; d < 2; d++) {
        st_floppy_eject(d);
    }
    for (int d = 0; d < ST_ACSI_DEVICES; d++) {
        st_acsi_eject(d);
    }
    gemdos_reset();
    fdc_release();
    audio_release();
    video_release();
}
