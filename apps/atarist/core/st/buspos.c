/*
 * Where in the line the 68000 is, in bus cycles: its instruction, its
 * access, its write (the video counter, the GLUE, the palette, the
 * Microwire). Musashi's state read directly: a palette write comes here
 * for every word (a raster title: 17000 a frame), and m68k_get_reg()'s
 * calls were most of its cost.
 */
#include "st_internal.h"

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#include "m68kcpu.h"
#pragma GCC diagnostic pop

extern int m68ki_initial_cycles;            /* (m68kcpu.c's, not in its header) */

static inline int cycles_run(void)          /* m68k_cycles_run() */
{
    return m68ki_initial_cycles - GET_CYCLES();
}

/* CPU cycles to bus cycles (the CPU runs cpu_line_cycles to the line's
 * line_cycles; not set before the first frame: the CPU hasn't run yet)
 */
static inline int to_bus(int c)
{
    if (st.cpu_line_cycles == st.line_cycles || st.cpu_line_cycles == 0) {
        return c;
    }
    return (int)((uint32_t)c * (uint32_t)st.line_cycles / (uint32_t)st.cpu_line_cycles);  /* (c >= 0, small) */
}

int st_bus_cycle_in_line(void)
{
    return to_bus(st.cycle_in_line + (st.cpu_running ? cycles_run() : 0));
}

/* The instruction writes memory that a 68000 reads first and Musashi
 * doesn't: CLR, Scc, MOVE from SR (their time in the table has the read;
 * the I/O's wait states for it and its side effects not)
 */
bool st_cpu_reads_first(void)
{
    unsigned ir = REG_IR;
    return (ir & 0xFF00) == 0x4200 || (ir & 0xFFC0) == 0x40C0 ||
           ((ir & 0xF0C0) == 0x50C0 && (ir & 0x38) != 0x08);
}

/* The 68000's instruction is a program's in RAM (not TOS's in ROM, nor the
 * folder drive's cartridge's own)
 */
bool st_cpu_in_ram(void)
{
    return st.cpu_running && (REG_PPC & 0xFFFFFF) < st.ram_size;
}

uint64_t st_bus_now(void)
{
    return st.line_bus + st_bus_cycle_in_line();
}

uint64_t st_access_now(void)
{
    return st.line_bus + st_access_cycle_in_line();
}

/* Where in the line the CPU's current access is. Musashi charges an
 * instruction's cycles after its handler, so st_bus_cycle_in_line() is
 * the instruction's start; an operand comes after the extension words
 * fetched before it, 4 cycles each (cmpi.b #n,(a1): +4; move.b (a1),d0:
 * +0; btst #n,abs.w: +8), and the PC has moved past them by then
 */
int st_access_cycle_in_line(void)
{
    int c = st.cycle_in_line;
    if (st.cpu_running) {
        uint32_t words = ((REG_PC - REG_PPC) & 0xFFFFFF) / 2;
        c += cycles_run() + (words >= 1 && words <= 5 ? (words - 1) * 4 : 0);
    }
    return to_bus(c);
}

/* Where in the line the CPU's write of the word at `a` is (palette writes:
 * tools/palprobe.py, as Hatari has them): after the instruction's
 * extension words, its source's reads for a MOVE (two for a long), the
 * operand's read and a prefetch for a read-modify-write (CLR, ADD, ...;
 * two reads for a long), none more for MOVEM; a MOVE to -(An) its
 * prefetch before its writes (np nw nW: to (An) they come first); each
 * further word the same instruction writes 4 cycles later (move.l: the
 * high word, then the low; to -(An) the low, then the high: Musashi's
 * order; movem: in its order). Every word written must come here, so the next
 * one knows its place (a Spectrum 512 viewer's move.l whose high word
 * changed nothing: its low word's change 4 pixels early); `need` false:
 * only that
 */
int st_write_cycle_in_line(uint32_t a, bool need)
{
    static uint32_t last_ppc, last_word, last_line;
    static int last_start = -1, words_before;
    int c = st.cycle_in_line;
    if (st.cpu_running) {
        uint32_t ppc = REG_PPC;
        uint32_t line = st.frames * 1024 + st.line;     /* (a loop a line long: the same start) */
        int start = c + cycles_run();
        if (ppc != last_ppc || start != last_start || line != last_line) {
            last_ppc = ppc;
            last_start = start;
            last_line = line;
            last_word = a & ~1u;
            words_before = 0;
        } else if ((a & ~1u) != last_word) {
            last_word = a & ~1u;
            words_before++;
        }
        if (!need) {
            return 0;
        }
        uint32_t words = ((REG_PC - ppc) & 0xFFFFFF) / 2;
        unsigned ir = REG_IR;
        int before = words >= 1 && words <= 5 ? words - 1 : 0;
        if (ir >= 0x1000 && ir < 0x4000) {
            unsigned mode = (ir >> 3) & 7, reg = ir & 7;
            if ((mode >= 2 && mode <= 6) || (mode == 7 && reg <= 3)) {
                before += (ir >> 12) == 2 ? 2 : 1;          /* MOVE: the source's reads */
            }
            if (((ir >> 6) & 7) == 4) {
                before++;                                   /* to -(An): the prefetch first */
            }
        } else if ((ir & 0xFB80) != 0x4880) {
            before += ((ir >> 6) & 3) == 2 ? 3 : 2;         /* read-modify-write: reads, prefetch */
        }
        c = start + (before + words_before) * 4;
    }
    return to_bus(c);
}
