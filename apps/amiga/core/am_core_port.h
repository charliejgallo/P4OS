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

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void *am_core_alloc(size_t n);
void *am_core_calloc(size_t n, size_t size);
void *am_core_realloc(void *p, size_t n);
void am_core_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#define malloc(n)       am_core_alloc(n)
#define calloc(n, s)    am_core_calloc((n), (s))
#define realloc(p, n)   am_core_realloc((p), (n))
