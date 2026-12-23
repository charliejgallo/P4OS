/*
 * What rv32's estimated cycles are worth: the DOS app's 8086 in the 22-byte
 * loop it was measured with on the board (62 cycles an instruction), here.
 */
#include "../../../dos/main/xt.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint64_t rv_instr(void), rv_cycles(void);
uint8_t xt_mem_rd(xt_t *m, uint32_t a) { return m->mem[a & 0xFFFFF]; }
void xt_mem_wr(xt_t *m, uint32_t a, uint8_t v) { m->mem[a & 0xFFFFF] = v; }
uint8_t xt_in(xt_t *m, uint16_t port) { (void)m; (void)port; return 0xFF; }
void xt_out(xt_t *m, uint16_t port, uint8_t v) { (void)m; (void)port; (void)v; }
int xt_pic_ack(xt_t *m) { (void)m; return -1; }
void xt_bios_hle(xt_t *m, uint8_t id) { (void)m; (void)id; }
void xt_cpu_reset_request(xt_t *m) { (void)m; }
void xt_set_a20(xt_t *m, bool on) { (void)m; (void)on; }

int main(void)
{
    static const uint8_t code[] = { 0x03, 0x1e, 0x02, 0x90,     /* add bx,[9002] */
        0xa3, 0x00, 0x90,               /* mov [9000],ax */
        0x01, 0xd8,                     /* add ax,bx */
        0x46,                           /* inc si */
        0x89, 0xf0,                     /* mov ax,si */
        0xf7, 0xe3,                     /* mul bx */
        0xd1, 0xe0,                     /* shl ax,1 */
        0x01, 0xc7,                     /* add di,ax */
        0xe2, 0xec,                     /* loop */
        0xeb, 0xea };                   /* jmp */
    static xt_t M;
    xt_t *m = &M;
    m->mem = calloc(1, XT_MEM_SIZE);
    for (int i = 0; i < 16; i++) m->rd[i] = m->wr[i] = m->mem + i * 0x10000;
    m->cscale = 256;
    m->amask = 0xFFFFF;
    m->mem_size = XT_MEM_SIZE;
    xt_cpu_reset(m);
    memcpy(m->mem + 0x10100, code, sizeof code);
    for (int s = 0; s < 4; s++) xt_cpu_setseg(m, s, 0x1000);
    m->ip = 0x100;
    uint64_t i0 = rv_instr(), c0 = rv_cycles();
    uint32_t n0 = m->icount;
    while (m->icount - n0 < 3000000) { m->cyc = 20000; xt_cpu_run(m); }
    double n = m->icount - n0;
    printf("DOS's 8086: %.1f RV32 instructions and %.1f estimated cycles an instruction\n", (double)(rv_instr() - i0) / n,
           (double)(rv_cycles() - c0) / n);
    return 0;
}
