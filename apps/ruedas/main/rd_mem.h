/*
 * RUEDAS - big buffers go to PSRAM on the board, to plain malloc in the
 * simulator (which has no heap_caps).
 */
#pragma once

#include <stdlib.h>

#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
#include "esp_heap_caps.h"
#define PS_MALLOC(n) heap_caps_malloc((n), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define PS_FREE(p)   heap_caps_free(p)
#else
#define PS_MALLOC(n) malloc(n)
#define PS_FREE(p)   free(p)
#endif
