/*
 * P4OS - an app's sound, pulled by the system (aos_hal_snd_*, aos_hal.h).
 *
 * The games made their sound in their frame timer: each frame topped the
 * speaker's queue up to 80 or 100 ms. A frame that took longer than that
 * (Ruedas' results, redrawn whole: 190 ms a frame on the board) left the
 * queue dry, and the fanfare came out in pieces. Here a thread of the
 * system's, above LVGL's priority and on the other core, keeps the queue
 * full and asks the app for the samples, whatever its frames are doing.
 *
 * The app's fill() runs in that thread, under this file's lock: what it
 * reads (its voices) the app guards itself, and it must not close the
 * stream while holding that guard. A module unloaded with its stream open
 * loses it first (aos_hal_snd_forget_code, from aos_dynapp), so the thread
 * never calls into code that is gone.
 *
 * Both HALs: the same file over aos_hal_spk_* on the board and in the
 * simulator.
 */
#include "aos_hal.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define CHUNK       256             /* samples asked of the app at a time */
#define PERIOD_MS   5               /* how often the queue is looked at   */

static void            *s_lock;
static aos_hal_snd_fill_t s_fill;
static void            *s_arg;
static int              s_target;   /* samples kept queued */
static bool             s_thread;
static int16_t         *s_buf;

static void snd_main(void *arg)
{
    (void)arg;
    for (;;) {
        aos_hal_mutex_lock(s_lock);
        if (s_fill) {
            int need = s_target - aos_hal_spk_queued();
            while (need > 0 && s_fill) {
                int n = need < CHUNK ? need : CHUNK;
                s_fill(s_buf, n, s_arg);
                aos_hal_spk_write(s_buf, n);
                need -= n;
            }
        }
        bool open = s_fill != NULL;
        aos_hal_mutex_unlock(s_lock);
        aos_hal_sleep_ms(open ? PERIOD_MS : 50);
    }
}

bool aos_hal_snd_open(uint32_t rate, int queue_ms, aos_hal_snd_fill_t fill, void *arg)
{
    if (!fill || rate < 4000) {
        return false;
    }
    if (!s_lock) {
        s_lock = aos_hal_mutex_create();
        s_buf = malloc(CHUNK * sizeof(int16_t));
        if (!s_lock || !s_buf) return false;
    }
    aos_hal_mutex_lock(s_lock);
    bool ok = aos_hal_spk_open(rate);
    if (ok) {
        if (queue_ms < 20) queue_ms = 20;
        if (queue_ms > 500) queue_ms = 500;
        s_target = (int)(rate * (uint32_t)queue_ms / 1000);
        s_arg = arg;
        s_fill = fill;
    }
    aos_hal_mutex_unlock(s_lock);
    if (ok && !s_thread) {
        /* above LVGL (the frames), below the audio output's own task */
        s_thread = aos_hal_thread_start("aos_snd", snd_main, NULL, 4096, 8);
        if (!s_thread) {
            aos_hal_snd_close();
            return false;
        }
    }
    return ok;
}

void aos_hal_snd_close(void)
{
    if (!s_lock) {
        return;
    }
    aos_hal_mutex_lock(s_lock);
    bool was = s_fill != NULL;
    s_fill = NULL;
    s_arg = NULL;
    if (was) aos_hal_spk_close();
    aos_hal_mutex_unlock(s_lock);
}

bool aos_hal_snd_is_open(void)
{
    return s_fill != NULL;
}

void aos_hal_snd_forget_code(uintptr_t lo, uintptr_t hi)
{
    if (!s_lock || !s_fill) {
        return;
    }
    uintptr_t f = (uintptr_t)s_fill;
    if (f >= lo && f < hi) {
        aos_hal_log("snd", "the app's module goes with its sound open: closed");
        aos_hal_snd_close();
    }
}
