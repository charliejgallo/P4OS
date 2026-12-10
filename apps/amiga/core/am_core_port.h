/*
 * P4OS - Amiga: forced into every file of the core (esp32ami and Musashi)
 * by the build (core/sources.cmake), board and simulator alike.
 *
 * The core's memory goes to the PSRAM: inside an app the firmware's malloc
 * keeps small blocks in the internal RAM, which is scarce, so malloc,
 * calloc and realloc are the app's own (main/am_port.c). Its log lines go
 * to the app's log.
 */
#pragma once

/* Every system header the core uses, before the visibility below: what
 * they declare is the firmware's, reached through the PLT at load time. */
#include <assert.h>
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
#include <time.h>
#include <unistd.h>

void *am_core_alloc(size_t n);
void *am_core_calloc(size_t n, size_t size);
void *am_core_realloc(void *p, size_t n);
void am_core_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#define malloc(n)       am_core_alloc(n)
#define calloc(n, s)    am_core_calloc((n), (s))
#define realloc(p, n)   am_core_realloc((p), (n))

/* The core's own symbols hidden, its extern declarations too: in a shared
 * object a default-visibility global is reached through the GOT, a load
 * more on every access (Musashi's handlers reach the 68000's state on every
 * instruction: 5152 such loads in cpu_unit.c), and the board runs the
 * app's code and data from PSRAM. Hidden, they are PC-relative. The core
 * is linked into amiga.so whole, so nothing of it need be preemptible.
 * (The functions above stay default: am_core_* are the app's.) */
#if defined(__GNUC__) && !defined(__APPLE__)
#pragma GCC visibility push(hidden)
#endif
