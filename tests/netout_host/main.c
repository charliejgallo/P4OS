/*
 * Network speakers (components/aos_hal/aos_netout*.c) against the fake ones
 * of tools/fake_netaudio.py, on the Mac: search, choose the one of the kind
 * asked for, feed a 440 Hz tone at real time as the board's mixer would,
 * and check the session plays. The fake measures what it received.
 *
 *   t <dlna|cast|airplay> [seconds]
 */
#include "aos_hal.h"
#include "aos_netout.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <unistd.h>

static int fails;
#define CHECK(c, ...) do { if (c) printf("ok   " __VA_ARGS__); else { printf("FAIL " __VA_ARGS__); fails++; } printf("\n"); } while (0)

/* what aos_netout.c asks of the HAL beyond tests/fetch_host/fakes.c */
int aos_hal_volume_get(void) { return 100; }
const char *aos_hal_net_ip(void) { return "127.0.0.1"; }
uint64_t aos_hal_uptime_us(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (uint64_t)tv.tv_sec * 1000000 + (uint64_t)tv.tv_usec;
}

int main(int argc, char **argv)
{
    const char *kind = argc > 1 ? argv[1] : "dlna";
    int seconds = argc > 2 ? atoi(argv[2]) : 8;
    int want = !strcmp(kind, "cast") ? AOS_NETOUT_CAST : !strcmp(kind, "airplay") ? AOS_NETOUT_AIRPLAY : AOS_NETOUT_DLNA;
    setenv("P4_SIM_NETOUT_LOCAL", "1", 1);

    aos_hal_netout_scan();
    usleep(200000);
    while (aos_hal_netout_scanning()) usleep(100000);
    aos_netout_dev_t devs[NETOUT_MAX_DEVS];
    int n = aos_hal_netout_devices(devs, NETOUT_MAX_DEVS);
    const aos_netout_dev_t *d = NULL;
    for (int i = 0; i < n; i++) {
        printf("  found %s \"%s\" %s:%u%s%s\n", devs[i].id, devs[i].name, devs[i].host, devs[i].port,
               devs[i].usable ? "" : " not usable: ", devs[i].why);
        if (devs[i].kind == want && !d) d = &devs[i];
    }
    CHECK(d != NULL, "the fake %s was found", kind);
    if (!d) return 1;
    CHECK(d->usable, "and it is usable");
    aos_hal_netout_select(d->id);

    /* the mixer: 10 ms blocks of a 440 Hz tone, at real time */
    int16_t st[480 * 2];
    double ph = 0;
    uint64_t t0 = aos_hal_uptime_us();
    int playing_at = -1;
    for (int blk = 0; blk < seconds * 100; blk++) {
        for (int i = 0; i < 480; i++) {
            int16_t v = (int16_t)(12000 * sin(ph));
            ph += 2 * M_PI * 440 / 48000;
            st[2 * i] = st[2 * i + 1] = v;
        }
        if (aos_netout_active()) aos_netout_feed(st, 480);
        aos_netout_status_t s;
        aos_hal_netout_status(&s);
        if (playing_at < 0 && s.state == AOS_NETOUT_PLAYING) playing_at = blk;
        if (s.state == AOS_NETOUT_FAILED) {
            printf("  failed: %s\n", s.why);
            break;
        }
        int64_t due = (int64_t)t0 + (int64_t)(blk + 1) * 10000 - (int64_t)aos_hal_uptime_us();
        if (due > 0) usleep((useconds_t)due);
    }
    CHECK(playing_at >= 0, "playing after %d ms", playing_at * 10);
    aos_netout_status_t s;
    aos_hal_netout_status(&s);
    CHECK(s.state == AOS_NETOUT_PLAYING, "still playing at the end (%d)", s.state);
    aos_hal_netout_select(NULL);
    usleep(1500000);
    aos_hal_netout_status(&s);
    CHECK(s.state == AOS_NETOUT_IDLE, "back to the speaker");
    printf(fails ? "%d FAILED\n" : "all good\n", fails);
    return fails ? 1 : 0;
}
