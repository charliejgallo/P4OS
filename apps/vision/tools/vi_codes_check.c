/*
 * P4OS - Vision: the code readers (main/vi_codes.c, quirc) on pictures, on
 * the Mac.
 *
 *   tools/vi_codes_check.sh a.ppm b.ppm ...
 *
 * Each picture (binary PPM, ffmpeg -i x.jpg x.ppm) goes in as RGB565, as the
 * camera's decoded frames do, and what was read is printed with the time.
 */
#include "../main/vision.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

int main(int argc, char **argv)
{
    int bad = 0;
    for (int a = 1; a < argc; a++) {
        FILE *f = fopen(argv[a], "rb");
        int w, h, mx;
        if (!f || fscanf(f, "P6 %d %d %d", &w, &h, &mx) != 3) {
            printf("%s: not a PPM\n", argv[a]);
            bad++;
            continue;
        }
        fgetc(f);
        uint8_t *rgb = malloc((size_t)w * h * 3);
        uint16_t *px = malloc((size_t)w * h * 2);
        if (fread(rgb, 3, (size_t)w * h, f) != (size_t)w * h) return 2;
        fclose(f);
        for (int i = 0; i < w * h; i++)
            px[i] = (uint16_t)(((rgb[3 * i] & 0xf8) << 8) | ((rgb[3 * i + 1] & 0xfc) << 3) | (rgb[3 * i + 2] >> 3));
        vi_code_t c[VI_MAX_CODES];
        clock_t t0 = clock();
        int n = vi_codes_scan(px, w, h, c, VI_MAX_CODES);
        double ms = (clock() - t0) * 1000.0 / CLOCKS_PER_SEC;
        printf("%-28s %d code(s), %.1f ms", strrchr(argv[a], '/') ? strrchr(argv[a], '/') + 1 : argv[a], n, ms);
        for (int i = 0; i < n; i++) printf("  [%d] %s", c[i].kind, c[i].text);
        vi_codes_stats_t st;
        vi_codes_stats(&st, true);
        printf("   (QR grids %d, read %d, at half %d; %s)\n", st.grids, st.decoded, st.decoded_half,
               st.last_error ? st.last_error : "-");
        if (!n) bad++;
        free(rgb);
        free(px);
    }
    return bad ? 1 : 0;
}
