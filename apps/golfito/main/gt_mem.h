/*
 * GOLFITO - big buffers go to PSRAM on the board, to plain malloc in the
 * simulator and in the tools/ harness (which have no heap_caps).
 */
#pragma once

#include <stdlib.h>

#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN) && !defined(GT_HOST)
#include "esp_heap_caps.h"
#define GT_MALLOC(n) heap_caps_malloc((n), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define GT_FREE(p)   heap_caps_free(p)
#else
#define GT_MALLOC(n) malloc(n)
#define GT_FREE(p)   free(p)
#endif
