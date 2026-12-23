/*
 * KARTS - memory: everything big goes to PSRAM, and is counted so the log
 * can say what the game holds.
 */
#pragma once

#include <stddef.h>

void  *kt_malloc(size_t n);
void  *kt_calloc(size_t n);
void   kt_free(void *p);
size_t kt_mem_used(void);
size_t kt_mem_peak(void);
