/*
 * P4OS - Arduboy: the machine on the Mac, without the app.
 *
 * Runs a game headless for a number of frames, pressing buttons when told,
 * and writes what the screen showed (PGM) and what the speaker played
 * (WAV). It also says how fast the machine runs here, which tells the
 * interpreter's cost apart from the app's.
 *
 *   cc -O2 -o abhost tools/abhost.c main/ab_avr.c
 *   ./abhost game.hex -n 600 -p 120:A:10 -p 300:RIGHT:60 -s 200:a.pgm -s 590:b.pgm -w out.wav
 *
 * -p frame:BUTTONS:frames   hold UP DOWN LEFT RIGHT A B (joined with +)
 * -s frame:file.pgm         the screen after that frame
 * -w file.wav               the sound
 * -f fx.bin                 FX data (with its save area appended)
 */
#include "../main/ab_avr.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct { int frame, len; uint8_t btn; } press_t;
typedef struct { int frame; const char *path; } shot_t;

static uint8_t parse_btn(const char *s)
{
    uint8_t b = 0;
    if (strstr(s, "UP")) b |= AB_BTN_UP;
    if (strstr(s, "DOWN")) b |= AB_BTN_DOWN;
    if (strstr(s, "LEFT")) b |= AB_BTN_LEFT;
    if (strstr(s, "RIGHT")) b |= AB_BTN_RIGHT;
    if (strstr(s, "A")) {
        /* "A" alone, not the A of another word */
        const char *p = s;
        while ((p = strchr(p, 'A'))) {
            bool start = p == s || p[-1] == '+';
            bool end = p[1] == 0 || p[1] == '+';
            if (start && end) b |= AB_BTN_A;
            p++;
        }
    }
    const char *p = s;
    while ((p = strchr(p, 'B'))) {
        bool start = p == s || p[-1] == '+';
        bool end = p[1] == 0 || p[1] == '+';
        if (start && end) b |= AB_BTN_B;
        p++;
    }
    return b;
}

static void put32(FILE *f, uint32_t v) { fputc(v, f); fputc(v >> 8, f); fputc(v >> 16, f); fputc(v >> 24, f); }
static void put16(FILE *f, uint16_t v) { fputc(v, f); fputc(v >> 8, f); }

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: abhost game.hex [-n frames] [-p f:BTN:len] [-s f:file.pgm] [-w out.wav] [-f fx.bin]\n");
        return 2;
    }
    const char *hex = argv[1];
    int frames = 600;
    press_t press[64];
    int np = 0;
    shot_t shots[64];
    int ns = 0;
    const char *wav = NULL, *fxp = NULL;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "-n") && i + 1 < argc) frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-p") && i + 1 < argc && np < 64) {
            char buf[64];
            snprintf(buf, sizeof buf, "%s", argv[++i]);
            char *a = strtok(buf, ":"), *b = strtok(NULL, ":"), *c = strtok(NULL, ":");
            press[np++] = (press_t){ atoi(a), c ? atoi(c) : 5, parse_btn(b ? b : "") };
        } else if (!strcmp(argv[i], "-s") && i + 1 < argc && ns < 64) {
            char *a = argv[++i];
            char *colon = strchr(a, ':');
            if (!colon) continue;
            *colon = 0;
            shots[ns++] = (shot_t){ atoi(a), colon + 1 };
        } else if (!strcmp(argv[i], "-w") && i + 1 < argc) wav = argv[++i];
        else if (!strcmp(argv[i], "-f") && i + 1 < argc) fxp = argv[++i];
    }

    FILE *f = fopen(hex, "rb");
    if (!f) { perror(hex); return 1; }
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *text = malloc((size_t)len);
    if (fread(text, 1, (size_t)len, f) != (size_t)len) { fclose(f); return 1; }
    fclose(f);

    static ab_mach_t m;
    static uint8_t flash[AB_FLASH_BYTES];
    static ab_op_t dec[AB_FLASH_WORDS + 2];
    ab_init(&m, flash, dec);
    char err[96];
    if (!ab_load_hex(&m, text, (size_t)len, err, sizeof err)) { fprintf(stderr, "hex: %s\n", err); return 1; }
    uint8_t *fx = NULL;
    if (fxp) {
        FILE *g = fopen(fxp, "rb");
        if (!g) { perror(fxp); return 1; }
        fseek(g, 0, SEEK_END);
        long n = ftell(g);
        fseek(g, 0, SEEK_SET);
        fx = malloc((size_t)n);
        if (fread(fx, 1, (size_t)n, g) != (size_t)n) return 1;
        fclose(g);
        ab_set_fx(&m, fx, (uint32_t)n);
    }
    ab_reset(&m);

    FILE *w = NULL;
    uint32_t wav_n = 0;
    if (wav) {
        w = fopen(wav, "wb");
        fwrite("RIFF\0\0\0\0WAVEfmt ", 1, 16, w);
        put32(w, 16); put16(w, 1); put16(w, 1); put32(w, AB_AUDIO_RATE); put32(w, AB_AUDIO_RATE * 2);
        put16(w, 2); put16(w, 16);
        fwrite("data\0\0\0\0", 1, 8, w);
    }

    uint8_t px[AB_W * AB_H];
    int16_t snd[AB_AUDIO_MAX];
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    uint32_t total_frames_done = 0;
    for (int fr = 0; fr < frames; fr++) {
        uint8_t b = 0;
        for (int i = 0; i < np; i++)
            if (fr >= press[i].frame && fr < press[i].frame + press[i].len) b |= press[i].btn;
        ab_set_buttons(&m, b);
        ab_run(&m, AB_CLOCK / 60);
        total_frames_done += (uint32_t)ab_display_take(&m, px);
        int n = ab_audio_take(&m, snd, AB_AUDIO_MAX);
        if (w) { fwrite(snd, 2, (size_t)n, w); wav_n += (uint32_t)n; }
        for (int i = 0; i < ns; i++) {
            if (shots[i].frame != fr) continue;
            FILE *o = fopen(shots[i].path, "wb");
            fprintf(o, "P5\n%d %d\n255\n", AB_W, AB_H);
            fwrite(px, 1, sizeof px, o);
            fclose(o);
        }
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    double secs = (t1.tv_sec - t0.tv_sec) + (t1.tv_nsec - t0.tv_nsec) / 1e9;
    double emu = (double)m.cycle / AB_CLOCK;
    printf("%s: %d frames, %.2f s emulated in %.3f s (%.1fx), asleep %.0f%%, %u irqs, %u display frames, pc %04x\n",
           hex, frames, emu, secs, emu / secs, 100.0 * (double)m.sleep_cycles / (double)m.cycle, m.n_irq,
           total_frames_done, m.pc * 2);
    if (w) {
        fseek(w, 4, SEEK_SET); put32(w, 36 + wav_n * 2);
        fseek(w, 40, SEEK_SET); put32(w, wav_n * 2);
        fclose(w);
    }
    free(text);
    free(fx);
    return 0;
}
