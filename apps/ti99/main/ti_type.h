/*
 * P4OS - TI-99/4A: typing by itself (ti_type.c).
 */
#pragma once

#include "ti_mach.h"

#define TI_TYPE_WAIT '\x01'                 /* a second with nothing pressed */

typedef struct {
    char text[256];
    int  i, phase, wait;
    int  state, ready;              /* 0 waiting for a scan, 1 down, 2 up */
    bool active;
} ti_typer_t;

void ti_type_start(ti_typer_t *t, const char *text, int wait_frames);
void ti_type_stop(ti_typer_t *t);
/* presses this frame's keys into the machine's (after the user's) */
void ti_type_frame(ti_typer_t *t, ti_mach_t *m);
/* the key (and SHIFT or FCTN) a character is typed with */
bool ti_type_key(char ch, uint8_t *key, uint8_t *mod);
