/*
 * aos_snd.c on the Mac: the system's thread keeps the speaker's queue full
 * from the app's fill(), whatever the app's frames do; close() and a module
 * unloaded stop the calls. The speaker is faked: a queue drained at the
 * real rate by the clock.
 *
 *   tests/snd_host/run.sh
 */
#include "aos_hal.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static uint64_t now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}

/* ---- the fake speaker: 'played' grows with the clock; what was written
 * and not yet played is the queue; a moment with nothing to play is a gap */
static pthread_mutex_t s_spk = PTHREAD_MUTEX_INITIALIZER;
static bool     s_open;
static uint32_t s_rate;
static double   s_written, s_played;
static uint64_t s_t;
static int      s_gaps;
static void drain(void)
{
    uint64_t t = now_us();
    double due = (double)(t - s_t) * s_rate / 1e6;
    s_t = t;
    if (due > s_written - s_played) {
        if (s_open && s_written > 0) s_gaps++;
        s_played = s_written;
    } else {
        s_played += due;
    }
}
bool aos_hal_spk_open(uint32_t rate)
{
    pthread_mutex_lock(&s_spk);
    s_open = true; s_rate = rate; s_written = s_played = 0; s_t = now_us(); s_gaps = 0;
    pthread_mutex_unlock(&s_spk);
    return true;
}
void aos_hal_spk_close(void) { pthread_mutex_lock(&s_spk); s_open = false; pthread_mutex_unlock(&s_spk); }
int aos_hal_spk_queued(void)
{
    pthread_mutex_lock(&s_spk);
    drain();
    int q = (int)(s_written - s_played);
    pthread_mutex_unlock(&s_spk);
    return q;
}
int aos_hal_spk_write(const int16_t *pcm, int n)
{
    (void)pcm;
    pthread_mutex_lock(&s_spk);
    drain();
    s_written += n;
    pthread_mutex_unlock(&s_spk);
    return n;
}

/* ---- the rest of the HAL it uses */
typedef struct { void (*fn)(void *); void *arg; } th_t;
static void *th_main(void *a) { th_t t = *(th_t *)a; free(a); t.fn(t.arg); return NULL; }
bool aos_hal_thread_start(const char *name, void (*fn)(void *), void *arg, uint32_t stack, int prio)
{
    (void)name; (void)stack; (void)prio;
    th_t *t = malloc(sizeof *t);
    t->fn = fn; t->arg = arg;
    pthread_t p;
    if (pthread_create(&p, NULL, th_main, t)) return false;
    pthread_detach(p);
    return true;
}
void aos_hal_sleep_ms(uint32_t ms) { usleep(ms * 1000); }
void *aos_hal_mutex_create(void)
{
    pthread_mutexattr_t a;
    pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_t *m = malloc(sizeof *m);
    pthread_mutex_init(m, &a);
    return m;
}
void aos_hal_mutex_lock(void *m) { pthread_mutex_lock(m); }
void aos_hal_mutex_unlock(void *m) { pthread_mutex_unlock(m); }
void aos_hal_log(const char *tag, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    printf("     [%s] ", tag);
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
}

/* ---- the app */
static volatile long s_asked;
static void fill(int16_t *out, int n, void *arg)
{
    (void)arg;
    memset(out, 0, (size_t)n * sizeof *out);
    s_asked += n;
}

static int s_fail;
static void check(const char *what, bool ok)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) s_fail++;
}

int main(void)
{
    check("open", aos_hal_snd_open(16000, 50, fill, NULL));
    /* the app's frames are slow: 250 ms each, five of them, and nothing of
     * its sound depends on them any more */
    for (int f = 0; f < 5; f++) usleep(250 * 1000);
    long asked = s_asked;
    printf("     1.25 s of slow frames: %ld samples asked, %d gaps\n", asked, s_gaps);
    check("the queue kept full through slow frames", s_gaps == 0);
    check("about the samples the time needed", asked > 16000 * 1.2 && asked < 16000 * 1.5);
    aos_hal_snd_close();
    long after = s_asked;
    usleep(200 * 1000);
    check("closed: no more calls", s_asked == after);
    check("and the speaker closed", !s_open);

    /* a module unloaded with its sound open */
    check("open again", aos_hal_snd_open(16000, 50, fill, NULL));
    usleep(100 * 1000);
    uintptr_t f = (uintptr_t)fill;
    aos_hal_snd_forget_code(f - 16, f + 16);
    after = s_asked;
    usleep(150 * 1000);
    check("its module gone: no more calls", s_asked == after && !aos_hal_snd_is_open());
    aos_hal_snd_forget_code(0, 16);     /* nothing open: nothing happens */

    printf(s_fail ? "%d FAILED\n" : "all good\n", s_fail);
    return s_fail ? 1 : 0;
}
