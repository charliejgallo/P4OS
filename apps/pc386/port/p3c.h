/*
 * P4OS - PC 386: the PC, for whoever runs it (the app, or tools/pchost.c).
 *
 * One PC at a time. Everything from one thread, but p3c_draw(), which may
 * be called from another while the PC runs: it reads the video memory and
 * the card's registers as a monitor would, in the middle of a change or
 * not.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if defined(__GNUC__) && !defined(__APPLE__)
#pragma GCC visibility push(hidden)
#endif

#define P3C_RATE 44100                  /* the sound's, mono */
#define P3C_MAX_W 800                   /* the biggest picture drawn */
#define P3C_MAX_H 600

enum { P3C_BOOT_HD, P3C_BOOT_FLOPPY, P3C_BOOT_CD };

typedef struct {
    uint32_t    ram_kb, vram_kb;        /* asked for; less is taken if there isn't */
    uint32_t    blocks_kb;              /* the decoded blocks' memory (0: 2 MB) */
    uint8_t     gen;                    /* 3, 4 or 5 */
    bool        fpu;
    bool        adlib;
    uint8_t     boot;
    const char *floppy[2], *hd[2], *cd; /* paths, or NULL */
    /* the BIOS and the VGA's, whole files */
    const uint8_t *bios, *vgabios;
    size_t      bios_n, vgabios_n;
    bool        test;                   /* no disks and no BIOS: the 32-bit test (tools/guest32) */
} p3c_config_t;

typedef struct {
    uint32_t ram_kb, vram_kb, blocks_kb;
    uint64_t instr;                     /* run so far */
    uint64_t disk_rd, disk_wr;          /* bytes */
    uint64_t disk_us;                   /* waiting for the card */
    uint32_t mem;                       /* all it has allocated */
    uint32_t steps, wakes;              /* p3c_step()s; and those that found it halted and set it going */
    uint32_t irq0_due, irq0_given, irq0_lost;   /* the timer's interrupts: its periods, those the guest was given, and
                                         * those given up; the rest are owed */
    uint64_t dev_us, cpu_us;            /* in p3c_step(): the devices, the CPU */
    uint32_t looks, looks_kept;         /* p3c_draw()s, and those with nothing to go through */
} p3c_stats_t;

/* what the app gives (a tool, its own) */
void    *p3c_hook_alloc(size_t n);      /* PSRAM */
void     p3c_hook_free(void *p);
uint64_t p3c_hook_us(void);
void     p3c_hook_log(const char *line);
void     p3c_hook_debug(int c);         /* port 402h, a character at a time */

bool p3c_on(const p3c_config_t *c);     /* false: p3c_error() says why */
void p3c_off(void);                     /* the disks written, all the memory back */
const char *p3c_error(void);
/* one slice: some 2,000 instructions and the devices. false: the PC
 * stopped for good (p3c_error()) or was switched off by its system */
bool p3c_step(void);
bool p3c_idle(void);                    /* the CPU was halted all of the last slice */
/* after a slice: how long, in microseconds, until something happens that
 * the PC doesn't do itself. 0: it has things to do; at most `most`. What
 * comes from outside (keys, the mouse, p3c_sound()) isn't in it */
uint32_t p3c_rest_us(uint32_t most);
bool p3c_was_shut(void);                /* it switched itself off (APM) */
void p3c_reset(void);                   /* the reset button */
void p3c_pause(bool on);                /* its clock stops */
void p3c_get_stats(p3c_stats_t *s);

void p3c_key(uint16_t sc, bool down);   /* a set-1 scancode, E0xx the gray ones */
void p3c_mouse(int dx, int dy, int dz, int buttons);
int  p3c_floppy(int drive, const char *path);  /* another disk, NULL none; 0 fine */
void p3c_cd(const char *path);          /* another CD in the drive there was */
void p3c_flush(void);                   /* the writes gathered, to the card */
bool p3c_flush_idle(uint32_t ms);       /* the same if nothing was written for ms; are there any? */

int  p3c_sound(int16_t *pcm, int n);    /* n samples, mono; how many weren't silence; -1, nothing plays: pcm untouched */

/* the picture: its size now; and drawn into fb (w x h pixels, no gap),
 * whole or only what changed since the last time (P3C_MAX_W x P3C_MAX_H at
 * most). */
void p3c_draw_size(int *w, int *h);
bool p3c_draw(uint16_t *fb, int w, int h, bool whole);         /* did anything change? */
int  p3c_text(char *out, int n);        /* the text screen, as text (tools); 0 in graphics */

/* the test's words come through p3c_hook_debug(); this gathers them: true
 * when out has a line, a measure with its instructions and time in it */
bool p3c_test_line(int c, char *out, size_t n);
bool p3c_test_done(void);

/* the disks' own */
const char *p3c_make_disk(const char *path, uint32_t kb);     /* an empty one; NULL, or what failed */
bool p3c_floppy_size(uint64_t bytes);   /* is it a floppy's? */

#if defined(__GNUC__) && !defined(__APPLE__)
#pragma GCC visibility pop
#endif
