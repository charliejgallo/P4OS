/*
 * P4OS - Atari ST: forced into every file of the core (esp32ste's machine,
 * esp32emu's FAT reader and Musashi) by the build (core/sources.cmake),
 * board and simulator alike, as the Amiga's am_core_port.h.
 *
 * The core's memory goes to the PSRAM: inside an app the firmware's malloc
 * keeps small blocks in the internal RAM, which is scarce, so malloc,
 * calloc and realloc are the app's own (main/ats_port.c). Its log lines go
 * to the app's log. The few C library calls the firmware does not lend an
 * app (tools/build_apps.sh refuses them) are made here of others.
 */
#pragma once

/* Every system header the core uses, before the visibility below: what
 * they declare is the firmware's, reached through the PLT at load time. */
#include <assert.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

void *ats_core_alloc(size_t n);
void *ats_core_calloc(size_t n, size_t size);
void *ats_core_realloc(void *p, size_t n);
void ats_core_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
/* the card's size for GEMDOS's Dfree: the app's (st_host_disk_free in the
 * core, under a name that is not one of the core's st_* exports) */
bool ats_core_disk_free(const char *path, uint64_t *total, uint64_t *free_bytes);
#define st_host_disk_free ats_core_disk_free

#define malloc(n)       ats_core_alloc(n)
#define calloc(n, s)    ats_core_calloc((n), (s))
#define realloc(p, n)   ats_core_realloc((p), (n))

/* the time for the IKBD's clock and the MSA writer's log: the app's
 * microsecond clock (clock_gettime is not in the firmware's table) */
int ats_core_clock_gettime(int clock, struct timespec *ts);

/* Not in the firmware's table: ctype's case changes (newlib's are
 * functions), strdup, rmdir (FatFS's unlink takes an empty folder too),
 * fileno (its only use, fsync(fileno(f)), becomes a flush), fgetc,
 * fseeko and ftello (the ACSI images past 2 GB, which the app does not
 * offer), chmod (GEMDOS's Fattrib: the card's files keep theirs), and
 * clock_gettime (the app's clock) */
static inline int st_p4_toupper(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
static inline int st_p4_tolower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static inline char *st_p4_strdup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *d = (char *)ats_core_alloc(n);
    if (d) memcpy(d, s, n);
    return d;
}
#undef toupper
#undef tolower
#define toupper(c)      st_p4_toupper(c)
#define tolower(c)      st_p4_tolower(c)
#define strdup(s)       st_p4_strdup(s)
#define rmdir(p)        remove(p)
#define fsync(fd)       ((void)(fd), 0)
#define fileno(f)       (fflush(f), 0)
static inline int st_p4_fgetc(FILE *f)
{
    unsigned char c;
    return fread(&c, 1, 1, f) == 1 ? c : EOF;
}
#define fgetc(f)        st_p4_fgetc(f)
#define fseeko(f, o, w) fseek((f), (long)(o), (w))
#define ftello(f)       ((off_t)ftell(f))
#define chmod(p, m)     ((void)(p), (void)(m), 0)
#define clock_gettime(c, t) ats_core_clock_gettime((int)(c), (t))

/* The core's own symbols hidden, its extern declarations too: in a shared
 * object a default-visibility global is reached through the GOT, a load
 * more on every access (Musashi's handlers reach the 68000's state on every
 * instruction), and the board runs the app's code and data from PSRAM.
 * Hidden, they are PC-relative. The core is linked into atarist.so whole,
 * so nothing of it need be preemptible. (The functions above stay default:
 * ats_core_* are the app's.) */
#if defined(__GNUC__) && !defined(__APPLE__)
#pragma GCC visibility push(hidden)
#endif
