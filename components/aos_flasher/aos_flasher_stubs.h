/* The flasher stubs, deflated (tools/gen_flasher_stubs.py writes the .c). */
#pragma once

#include <stdint.h>

typedef struct {
    const char *chip;                                   /* as in the library's esp_stub_<chip> */
    uint32_t entry;
    struct { uint32_t addr, off, size; } seg[2];        /* off: into the inflated blob */
} aos_flasher_stub_t;

extern const aos_flasher_stub_t aos_flasher_stubs[];    /* ends with chip NULL */
extern const uint8_t aos_flasher_stubs_z[];
extern const uint32_t aos_flasher_stubs_len, aos_flasher_stubs_zlen;
