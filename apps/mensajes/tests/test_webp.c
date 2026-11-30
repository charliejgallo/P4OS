/*
 * P4OS - Mensajes: WebP decoded on the computer against Pillow's decoding
 * of the same files (its own libwebp), and how long it takes.
 *
 *     test_webp <file.webp> <reference.bgra> <w> <h> [<file.webp> ...]
 *
 * The reference is the picture as raw B, G, R, A bytes at its own size
 * (tests/webp_refs.py makes the test files and their references).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "mj_port.h"
#include "mj_webp.h"

int main(int argc, char **argv)
{
    int rc = 0;
    for (int a = 1; a + 3 < argc; a += 4) {
        const char *path = argv[a], *refp = argv[a + 1];
        int rw = atoi(argv[a + 2]), rh = atoi(argv[a + 3]);
        struct timespec t0, t1;
        clock_gettime(CLOCK_MONOTONIC, &t0);
        int w = 0, h = 0;
        uint8_t *px = mj_webp_decode(path, 4096, 4096, &w, &h);
        clock_gettime(CLOCK_MONOTONIC, &t1);
        double ms = (t1.tv_sec - t0.tv_sec) * 1e3 + (t1.tv_nsec - t0.tv_nsec) / 1e6;
        if (!px || w != rw || h != rh) {
            printf("FAIL %s: %dx%d, wanted %dx%d\n", path, w, h, rw, rh);
            rc = 1;
            mj_free(px);
            continue;
        }
        FILE *f = fopen(refp, "rb");
        size_t n = (size_t)w * h * 4;
        uint8_t *ref = (uint8_t *)malloc(n);
        if (!f || fread(ref, 1, n, f) != n) {
            printf("FAIL %s: no reference\n", path);
            rc = 1;
        } else {
            int maxd = 0;
            for (size_t i = 0; i < n; i++) {
                int d = abs((int)px[i] - ref[i]);
                if (d > maxd) maxd = d;
            }
            printf("%s %s: %dx%d in %.2f ms, the largest difference with Pillow %d\n", maxd <= 2 ? "ok  " : "FAIL",
                   path, w, h, ms, maxd);
            if (maxd > 2) rc = 1;
        }
        if (f) fclose(f);
        free(ref);
        /* and scaled down, as a bubble asks */
        int sw = 0, sh = 0;
        uint8_t *s = mj_webp_decode(path, 200, 200, &sw, &sh);
        printf("      scaled to fit 200x200: %dx%d%s\n", sw, sh, s ? "" : " FAIL");
        if (!s) rc = 1;
        mj_free(s);
        mj_free(px);
    }
    printf("memory left %u bytes\n", (unsigned)mj_mem_used());
    return rc;
}
