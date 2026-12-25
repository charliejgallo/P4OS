/* between the files of port/ */
#pragma once
#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>

#if defined(__GNUC__) && !defined(__APPLE__)
#pragma GCC visibility push(hidden)
#endif
extern jmp_buf p3c_jmp;                 /* where p3c_die() goes */
extern bool    p3c_jmp_set;
extern char    p3c_err[160];
extern uint64_t p3c_disk_rd, p3c_disk_wr, p3c_disk_us;
void     p3c_mem_all_free(void);
uint32_t p3c_mem_used(void);
void     p3c_files_flush(void);
bool     p3c_files_dirty(uint32_t *since_ms);
void     p3c_files_close(void);
void     p3c_clock_pause(bool on);
void     p3c_clock_zero(void);
void     p3c_fast_reset(void);          /* p3c_cpu.c */
void     p3c_opl_reset(void);           /* p3c_fmopl.c */
extern bool p3c_adlib_on;               /* p3c_adlib.c */
void     p3c_text_put(int row, int col, uint8_t attr, const char *s);
void     p3c_guest_load(char *mem);     /* p3c_guest.c */
bool     p3c_adlib_quiet(void *s, int n);
struct fm_opl_f;
bool     p3c_opl_quiet(struct fm_opl_f *o, int n);
struct VGAState;
extern bool p3c_vga_all;                /* the next look goes through all the picture */
bool     p3c_vga_graphics(struct VGAState *s);
bool     p3c_vga_size(struct VGAState *s, int *w, int *h);
void     p3c_vga_fb(struct VGAState *s, uint8_t *data, int w, int h);
bool     p3c_vga_drew(void);
bool     p3c_vga_sane(struct VGAState *s);
#if defined(__GNUC__) && !defined(__APPLE__)
#pragma GCC visibility pop
#endif
