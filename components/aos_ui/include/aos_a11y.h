/*
 * P4OS - accessibility (aos_a11y.c; Settings, Accessibility).
 *
 *   Larger text       the type roles one or two sizes up (aos_theme_init
 *                     reads it: it takes effect at the next start)
 *   More contrast     secondary text lighter, the shell's glass nearly solid
 *   Reduce motion     no zoom opening an app, no wiggle in edit mode, no
 *                     sliding panels: they appear
 *   Flash alerts      the screen flashes when a notification or an alarm
 *                     comes, for whoever does not hear it
 *   Floating button   a button that stays over everything, dragged anywhere,
 *                     with Home, Back, the control centre, notifications, a
 *                     screenshot and Lock: no gestures needed
 *
 * The shell asks these as it draws; apps built against an older header keep
 * their own colours.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t text;               /* 0 normal, 1 large, 2 larger */
    bool    contrast;
    bool    motion;             /* reduce motion */
    bool    flash;
    bool    button;             /* the floating button */
} aos_a11y_t;

void aos_a11y_get(aos_a11y_t *out);
void aos_a11y_set(const aos_a11y_t *a);     /* saves; the button and the rest at once, the text at the next start */

int        aos_a11y_text(void);
bool       aos_a11y_contrast(void);
bool       aos_a11y_reduce_motion(void);
/* an animation's length, 0 with reduce motion */
uint32_t   aos_a11y_ms(uint32_t ms);
/* a glass layer's opacity: the one asked, or nearly solid with more contrast */
lv_opa_t   aos_a11y_glass(lv_opa_t normal);
/* the screen flashes (with flash alerts on): a notification, an alarm */
void       aos_a11y_alert(void);
/* aos_ui_init, after the layers: the floating button if it is on */
void       aos_a11y_start(void);

#ifdef __cplusplus
}
#endif
