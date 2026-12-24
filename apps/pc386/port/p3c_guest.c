/*
 * P4OS - PC 386: the 32-bit test (tools/guest32): a small system with
 * paging, ring 3, faults, virtual-8086 and two programs, that checks itself
 * and is measured in parts. It needs no disk and no BIOS.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "p3c.h"
#include "p3c_int.h"
#include "p3c_guest_bin.h"

static char s_line[100], s_part[24];
static int s_n, s_row;
static uint64_t s_i0, s_t0;
static bool s_done;

void p3c_guest_load(char *mem)
{
    memcpy(mem + 0x10000, GUEST32, sizeof GUEST32);
    s_n = s_row = 0;
    s_done = false;
}

bool p3c_test_done(void) { return s_done; }

bool p3c_test_line(int c, char *out, size_t n)
{
    if (c != '\n') {
        if (s_n < (int)sizeof s_line - 1) s_line[s_n++] = (char)c;
        return false;
    }
    s_line[s_n] = 0;
    s_n = 0;
    p3c_stats_t st;
    p3c_get_stats(&st);
    uint64_t t = p3c_hook_us();
    if (s_line[0] != '=') s_row++;
    if (s_line[0] == '@') {
        snprintf(s_part, sizeof s_part, "%.20s", s_line + 1);
        s_i0 = st.instr;
        s_t0 = t;
        return false;
    }
    if (s_line[0] == '=') {
        double us = (double)(t - s_t0), k = (double)(st.instr - s_i0);
        if (us < 1) us = 1;
        snprintf(out, n, "%7.2f M/s", k / us);          /* and on the PC's screen, by its name */
        p3c_text_put(s_row - 1, 12, 0x0a, out);
        snprintf(out, n, "%-9s %6.2f M instructions, %7.1f ms, %6.2f M/s  %s", s_part, k / 1e6, us / 1e3, k / us, s_line + 1);
        return true;
    }
    if (!strcmp(s_line, "done")) s_done = true;
    snprintf(out, n, "%s", s_line);
    return true;
}
