/*
 * P4OS - DOS: the CPU against SingleStepTests' 8088 suite, in the Mac.
 *
 * The suite (MIT, github.com/SingleStepTests/8088, v2) comes as JSON; a
 * short script turns each opcode's file into a binary one (the first few
 * hundred tests, the undefined flags masked per metadata.json):
 *
 *   python3 apps/dos/tools/sst_conv.py <suite's v2> <out> 400
 *   cc -O2 -I apps/dos/main apps/dos/tools/xtcpu_test.c apps/dos/main/xt_cpu.c apps/dos/main/xt_pm.c -o xtcpu_test
 *   ./xtcpu_test <out>/<files>.bin
 *   XT_PROF=1 ./xtcpu_test ...      (the same through the profile's loop)
 *
 * Each test: the registers and the memory it touches, one instruction,
 * the registers and memory after. Prints the failures, a line a file.
 */
#include "xt.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint8_t xt_mem_rd(xt_t *m, uint32_t a) { return m->mem[a & 0xFFFFF]; }
void xt_mem_wr(xt_t *m, uint32_t a, uint8_t v) { m->mem[a & 0xFFFFF] = v; }
uint8_t xt_in(xt_t *m, uint16_t port) { (void)m; (void)port; return 0xFF; }
void xt_out(xt_t *m, uint16_t port, uint8_t v) { (void)m; (void)port; (void)v; }
int xt_pic_ack(xt_t *m) { (void)m; return -1; }
void xt_bios_hle(xt_t *m, uint8_t id) { (void)m; (void)id; }
void xt_cpu_reset_request(xt_t *m) { (void)m; }
void xt_set_a20(xt_t *m, bool on) { (void)m; (void)on; }

static uint16_t u16(const uint8_t **p) { uint16_t v = (uint16_t)((*p)[0] | (*p)[1] << 8); *p += 2; return v; }
static uint32_t u32(const uint8_t **p) { uint32_t v = (uint32_t)((*p)[0] | (*p)[1] << 8 | (*p)[2] << 16 | (uint32_t)(*p)[3] << 24); *p += 4; return v; }

static const char *NAMES[14] = { "ax", "cx", "dx", "bx", "sp", "bp", "si", "di", "es", "cs", "ss", "ds", "ip", "flags" };

int main(int argc, char **argv)
{
    static xt_t M;
    xt_t *m = &M;
    m->mem = calloc(1, XT_MEM_SIZE);
    for (int i = 0; i < 16; i++) m->rd[i] = m->wr[i] = m->mem + i * 0x10000;
    m->cscale = 256;
    m->amask = 0xFFFFF;
    m->mem_size = XT_MEM_SIZE;
    xt_prof_on = getenv("XT_PROF") != NULL;     /* the profile's loop instead */
    int total = 0, bad_files = 0;
    for (int f = 1; f < argc; f++) {
        FILE *fp = fopen(argv[f], "rb");
        if (!fp) continue;
        fseek(fp, 0, SEEK_END);
        long n = ftell(fp);
        fseek(fp, 0, SEEK_SET);
        uint8_t *buf = malloc((size_t)n);
        fread(buf, 1, (size_t)n, fp);
        fclose(fp);
        const uint8_t *p = buf;
        uint32_t cnt = u32(&p);
        int fails = 0;
        char first[400] = "";
        for (uint32_t t = 0; t < cnt; t++) {
            uint16_t mask = u16(&p);
            uint16_t ini[14], fin[14];
            for (int i = 0; i < 14; i++) ini[i] = u16(&p);
            int nr = u16(&p);
            xt_cpu_reset(m);
            for (int i = 0; i < nr; i++) {
                uint32_t a = u32(&p);
                m->mem[a & 0xFFFFF] = *p++;
            }
            for (int i = 0; i < 14; i++) fin[i] = u16(&p);
            int nf = u16(&p);
            const uint8_t *fr = p;
            p += nf * 5;
            int nl = *p++;
            char name[64];
            memcpy(name, p, (size_t)nl);
            name[nl] = 0;
            p += nl;

            for (int i = 0; i < 8; i++) m->r.w[i] = ini[i];
            for (int s = 0; s < 4; s++) xt_cpu_setseg(m, s, ini[8 + s]);
            m->ip = ini[12];
            m->fl = (uint16_t)(ini[13] & 0x0FD5);
            m->cyc = 1000000;
            xt_cpu_step(m);
            uint16_t got[14];
            for (int i = 0; i < 8; i++) got[i] = m->r.w[i];
            for (int s = 0; s < 4; s++) got[8 + s] = m->s[s];
            got[12] = m->ip;
            got[13] = xt_cpu_flags(m);
            char why[300] = "";
            for (int i = 0; i < 14; i++) {
                uint16_t a = got[i], b = fin[i];
                if (i == 13) {
                    a &= mask;
                    b &= mask;
                }
                if (a != b) {
                    size_t l = strlen(why);
                    snprintf(why + l, sizeof why - l, " %s=%04X want %04X", NAMES[i], got[i], fin[i]);
                }
            }
            for (int i = 0; i < nf; i++) {
                const uint8_t *q = fr + i * 5;
                uint32_t a = (uint32_t)(q[0] | q[1] << 8 | q[2] << 16 | (uint32_t)q[3] << 24);
                if (m->mem[a & 0xFFFFF] != q[4]) {
                    size_t l = strlen(why);
                    snprintf(why + l, sizeof why - l, " [%05X]=%02X want %02X", a, m->mem[a & 0xFFFFF], q[4]);
                    break;
                }
            }
            if (why[0]) {
                if (!fails) snprintf(first, sizeof first, "%s:%s (flags in %04X)", name, why, ini[13]);
                fails++;
            }
            /* clean the memory it touched */
            for (int i = 0; i < nf; i++) {
                const uint8_t *q = fr + i * 5;
                m->mem[(q[0] | q[1] << 8 | q[2] << 16) & 0xFFFFF] = 0;
            }
        }
        memset(m->mem, 0, XT_MEM_SIZE);
        total += (int)cnt;
        if (fails) {
            bad_files++;
            const char *b = strrchr(argv[f], '/');
            printf("%-10s %4d/%-4u %s\n", b ? b + 1 : argv[f], fails, cnt, first);
        }
        free(buf);
    }
    printf("%d tests, %d files with failures\n", total, bad_files);
    return 0;
}
