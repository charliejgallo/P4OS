/*
 * P4OS - Mensajes: a voice message decoded on the computer, against
 * ffmpeg's decoding of the same file, and how long it takes.
 *
 *     make -C apps/mensajes/tests OUT=<scratch>/t voice VOICE=<file.ogg> REF=<file.s16>
 *
 * REF is the same file decoded by ffmpeg's libopus to 16-bit mono at 48 kHz
 * (ffmpeg -c:a libopus -i v.ogg -f s16le -ac 1 -ar 48000 v.s16; without
 * -c:a libopus ffmpeg uses a decoder of its own, ~15 dB away): the vendored
 * decoder is libopus in fixed point and ffmpeg's in float, so they are not
 * equal sample for sample; the test asks for the same length and a
 * signal-to-noise ratio well above what an ear hears (77 dB measured).
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "mj_ogg.h"
#include "mj_port.h"

static double now_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: %s <voice.ogg> <rate> [reference.s16]\n", argv[0]);
        return 2;
    }
    int rate = atoi(argv[2]);
    const char *why = NULL;
    double t0 = now_s();
    mj_ogg_t *o = mj_ogg_open(argv[1], rate, &why);
    if (!o) {
        printf("FAIL: cannot open: %s\n", why);
        return 1;
    }
    size_t cap = 48000 * 600, n = 0;
    int16_t *pcm = (int16_t *)malloc(cap * 2);
    int16_t buf[960];
    int r;
    while ((r = mj_ogg_read(o, buf, 960)) > 0 && n + (size_t)r <= cap) {
        memcpy(pcm + n, buf, (size_t)r * 2);
        n += (size_t)r;
    }
    double t = now_s() - t0;
    double secs = (double)n / rate;
    printf("decoded %.2f s of audio at %d Hz in %.1f ms: %.2f ms per second of audio (duration from the pages %u ms, "
           "%u bytes of state)\n",
           secs, rate, t * 1000, t * 1000 / secs, (unsigned)mj_ogg_duration_ms(o), (unsigned)mj_ogg_bytes(o));
    int rc = r < 0 ? 1 : 0;
    if (r < 0) printf("FAIL: a broken packet\n");
    if (argc > 3) {
        FILE *f = fopen(argv[3], "rb");
        if (!f) {
            printf("FAIL: no reference\n");
            return 1;
        }
        fseek(f, 0, SEEK_END);
        size_t rn = (size_t)ftell(f) / 2;
        fseek(f, 0, SEEK_SET);
        int16_t *ref = (int16_t *)malloc(rn * 2);
        if (fread(ref, 2, rn, f) != rn) rn = 0;
        fclose(f);
        size_t m = n < rn ? n : rn;
        double sig = 0, err = 0;
        for (size_t i = 0; i < m; i++) {
            sig += (double)ref[i] * ref[i];
            double d = (double)ref[i] - pcm[i];
            err += d * d;
        }
        double snr = err > 0 ? 10 * log10(sig / err) : 99;
        long dn = (long)n - (long)rn;
        printf("against ffmpeg: %zu and %zu samples (%+ld), SNR %.1f dB\n", n, rn, dn, snr);
        if (labs(dn) > rate / 50 || snr < 25) {
            printf("FAIL\n");
            rc = 1;
        } else {
            printf("ok\n");
        }
    }
    mj_ogg_close(o);
    printf("memory left %u bytes, peak %u bytes\n", (unsigned)mj_mem_used(), (unsigned)mj_mem_peak());
    return rc;
}
