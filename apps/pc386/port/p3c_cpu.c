/*
 * The CPU: core/fast (which includes core/i386.c). The interpreter's loop
 * asks for -O3 and for the options that keep each handler its own jump;
 * the project's -Os would share their ends (5.5 M instructions a second at
 * -Os, 5.8 so, 6.1 with -O3 for the whole file: tools/rv32).
 */
#include "p3c_port.h"
#include "p3c_int.h"
#ifndef P3C_NO_PRAGMA
#pragma GCC optimize("O3", "no-crossjumping", "no-tree-tail-merge")
#endif
#include "../core/fast/fast.c"

/* the PC went off and its memory with it: what the interpreter keeps of
 * one PC for the next would point there */
void p3c_fast_reset(void)
{
    ftlb_cpu = NULL;
    ftlb_mem = NULL;
    ftlb_cr0 = -1;
    ftlb_used[0] = ftlb_used[1] = ~0u;
#ifdef FAST_PD
    pd_arena = pd_free = NULL;
    pd_hash = NULL;
    pd_codeln = NULL;
    pd_lnblk = NULL;
    pd_cur = NULL;
    pd_failed = false;
#endif
}

/* halted, and no interrupt it would take */
bool p3c_cpu_waits(CPUI386 *cpu) { return cpu->halt && !(cpu->intr && (cpu->flags & IF)); }
