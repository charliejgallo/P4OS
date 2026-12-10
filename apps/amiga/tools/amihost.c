/*
 * P4OS - Amiga: the machine on the Mac (the speed test, and pictures of
 * what it runs). The same core as the app (../core), built as the app's
 * build does: the 68000 alone, the port's header forced in.
 *
 *   cc -O2 -o amihost amihost.c (see the build line in ../README.md)
 *   amihost <kick.rom> <frames> [df0.adf] [out.ppm] [ext.rom]
 *
 * Environment:
 *   DRAW=n     convert the picture every nth frame (1)
 *   LORES=1    convert lores frames at 360 pixels a line (the app's way)
 *   DIRECT=1   convert through amiga_render_line_rgb565_direct()
 *   CHIP=1024  chip RAM in KB (512); SLOW=0 no slow RAM (512)
 *   INPUT=f:dx:dy:b;...   the mouse at frame f (b: bit 0 left, 1 right)
 *   KEYS=f:code:1|0;...   a key (raw code, hex) down or up at frame f
 *   WAV=file   the sound, 44.1 kHz stereo
 *   DISKLOG=1  each disk DMA (length, sync word, ADKCON, cylinder, side,
 *              where to) and each exception but the interrupts, with the PC
 *   HASH=1     a hash of every picture converted (all of each frame's
 *              lines, full width), to check that a change to the core
 *              leaves the output as it was
 *
 * It prints the emulation's time a frame (the 68000 and the chips) and the
 * picture's (the core's line records to RGB565), in the process's CPU
 * time, and every 250 frames the window's figure.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "amiga.h"

/* what the core asks of the app (main/am_port.c on the board) */
void *am_core_alloc(size_t n) { return malloc(n ? n : 1); }
void *am_core_calloc(size_t n, size_t s) { return calloc(n ? n : 1, s ? s : 1); }
void *am_core_realloc(void *p, size_t n) { return realloc(p, n ? n : 1); }
void am_core_log(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}
void ami_host_watch_hit(uint32_t addr, int bytes, uint32_t value);
void ami_host_watch_hit(uint32_t addr, int bytes, uint32_t value)
{
    (void)addr;
    (void)bytes;
    (void)value;
}

static uint32_t s_frame;

static void disk_log(uint16_t dsklen, uint16_t sync, uint16_t adkcon, int cyl, int side, uint32_t pt)
{
    amiga_status_t st;
    amiga_get_status(&st);
    fprintf(stderr, "[%5u] disk DMA %s %u words, sync %04x (%s), cyl %d side %d -> %06x, pc %06x\n", s_frame,
            (dsklen & 0x4000) ? "write" : "read", dsklen & 0x3FFF, sync, (adkcon & 0x0400) ? "WORDSYNC" : "no sync",
            cyl, side, (unsigned)pt, (unsigned)st.pc);
}

static void exc_log(unsigned int vector)
{
    if (vector >= 24 && vector < 32) return;            /* the interrupts */
    amiga_status_t st;
    amiga_get_status(&st);
    fprintf(stderr, "[%5u] exception %u at pc %06x\n", s_frame, vector, (unsigned)st.pc);
}

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

static uint8_t *load(const char *p, uint32_t *size)
{
    FILE *f = fopen(p, "rb");
    if (!f) {
        perror(p);
        exit(1);
    }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc((size_t)n);
    if (fread(b, 1, (size_t)n, f) != (size_t)n) exit(1);
    fclose(f);
    *size = (uint32_t)n;
    return b;
}

static int env(const char *name, int def)
{
    const char *e = getenv(name);
    return e ? atoi(e) : def;
}

static void events(const char *spec, int frame, int kind)
{
    for (const char *p = spec; p && *p;) {
        int f, a, b, c;
        if (kind == 0 && sscanf(p, "%d:%d:%d:%d", &f, &a, &b, &c) == 4 && f == frame) amiga_mouse(a, b, (uint8_t)c);
        if (kind == 1 && sscanf(p, "%d:%x:%d", &f, &a, &b) == 3 && f == frame) amiga_key((uint8_t)a, b != 0);
        p = strchr(p, ';');
        if (p) p++;
    }
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: amihost kick.rom frames [df0.adf] [out.ppm] [ext.rom]\n");
        return 1;
    }
    int frames = atoi(argv[2]);
    int draw = env("DRAW", 1);
    amiga_config_t cfg = { 0 };
    cfg.model = AMIGA_A500;
    cfg.chip_size = (uint32_t)env("CHIP", 512) * 1024;
    cfg.ecs = cfg.chip_size > 512 * 1024;
    cfg.chip = calloc(1, cfg.chip_size);
    cfg.slow_size = (uint32_t)env("SLOW", 512) * 1024;
    cfg.slow = cfg.slow_size ? calloc(1, cfg.slow_size) : NULL;
    cfg.kickstart = load(argv[1], &cfg.kickstart_size);
    cfg.rom = malloc(cfg.kickstart_size);
    cfg.opcode_tables = malloc(AMIGA_OPCODE_TABLES_SIZE);
    cfg.picture = calloc(1, amiga_picture_size());
    if (argc > 5) {
        uint32_t n;
        cfg.extension = load(argv[5], &n);
        cfg.ext_rom = malloc(512 * 1024);
    }
    if (!amiga_init(&cfg)) {
        fprintf(stderr, "init failed\n");
        return 1;
    }
    if (argc > 3 && argv[3][0]) amiga_floppy_insert(0, argv[3]);
    if (getenv("DISKLOG")) {
        amiga_disk_hook = disk_log;
        amiga_exception_hook = exc_log;
    }
    amiga_audio_enable(true);

    static uint16_t fb[AMIGA_SCREEN_HEIGHT][AMIGA_SCREEN_WIDTH * 2];
    static int16_t snd[4096 * 2];
    FILE *wav = getenv("WAV") ? fopen(getenv("WAV"), "wb") : NULL;
    if (wav) fseek(wav, 44, SEEK_SET);
    uint32_t wav_frames = 0;
    double t_emu = 0, t_draw = 0, worst = 0, win = 0;
    uint32_t hash = 0x811C9DC5u;
    bool hashing = getenv("HASH") != NULL;
    int win_n = 0;
    for (int f = 0; f < frames; f++) {
        s_frame = (uint32_t)f;
        events(getenv("INPUT"), f, 0);
        events(getenv("KEYS"), f, 1);
        double t0 = now();
        amiga_run_frame();
        double t1 = now();
        int n = amiga_audio_pending();
        if (n > 4096) n = 4096;
        amiga_audio_render(snd, n);
        if (wav) {
            fwrite(snd, 4, (size_t)n, wav);
            wav_frames += (uint32_t)n;
        }
        t_emu += t1 - t0;
        if (t1 - t0 > worst && f > 50) worst = t1 - t0;
        win += t1 - t0;
        if (++win_n == 250) {
            fprintf(stderr, "  frames %4d-%4d: %.3f ms a frame\n", f - 249, f, win / win_n * 1e3);
            win = 0;
            win_n = 0;
        }
        if (f % draw == 0) {
            double t2 = now();
            amiga_screen_signature();
            int h = amiga_screen_height();
            bool direct = getenv("DIRECT") != NULL;
            if (getenv("LORES") && amiga_screen_lores())
                for (int y = 0; y < h; y += 2) {
                    if (direct) amiga_render_line_rgb565_direct(y, fb[y], true);
                    else amiga_render_line_rgb565_lores(y, fb[y]);
                }
            else
                for (int y = 0; y < h; y++) {
                    if (direct) amiga_render_line_rgb565_direct(y, fb[y], false);
                    else amiga_render_line_rgb565(y, fb[y]);
                }
            t_draw += now() - t2;
            if (hashing) {
                /* the lines as converted: lores ones 360 wide, every other */
                bool lo = getenv("LORES") && amiga_screen_lores();
                int w = lo ? AMIGA_SCREEN_WIDTH / 2 : amiga_screen_width();
                for (int y = 0; y < h; y += lo ? 2 : 1)
                    for (int x = 0; x < w; x++) hash = (hash ^ fb[y][x]) * 0x01000193u;
            }
        }
    }
    int drawn = (frames + draw - 1) / draw;
    printf("%d frames: emulation %.3f ms a frame (worst %.3f), picture %.3f ms a frame drawn\n", frames,
           t_emu / frames * 1e3, worst * 1e3, t_draw / drawn * 1e3);
    {
        uint64_t pr[AMIGA_PROF_N], tot = 0;
        amiga_profile(pr);
        for (int i = 0; i < AMIGA_PROF_N; i++) tot += pr[i];
        if (tot)
            printf("split: 68000 %.1f%%, fetch %.1f%%, copper %.1f%%, blitter %.1f%%, line end %.1f%%, line start %.1f%%, "
                   "Paula %.1f%%, rest %.1f%%\n", pr[AMIGA_PROF_CPU] * 100.0 / tot, pr[AMIGA_PROF_FETCH] * 100.0 / tot,
                   pr[AMIGA_PROF_COPPER] * 100.0 / tot, pr[AMIGA_PROF_BLITTER] * 100.0 / tot,
                   pr[AMIGA_PROF_DENISE] * 100.0 / tot, pr[AMIGA_PROF_LINE_START] * 100.0 / tot,
                   pr[AMIGA_PROF_PAULA] * 100.0 / tot, (pr[AMIGA_PROF_OTHER] + pr[AMIGA_PROF_FRAME_END]) * 100.0 / tot);
    }
    if (hashing) printf("pictures' hash %08x (picture records %lu KB)\n", hash, (unsigned long)(amiga_picture_size() / 1024));
    if (wav) {
        uint32_t bytes = wav_frames * 4;
        uint8_t h[44];
        memcpy(h, "RIFF....WAVEfmt \x10\0\0\0\x01\0\x02\0....\0\0\0\0\x04\0\x10\0data....", 44);
        uint32_t v[5] = { 36 + bytes, AMIGA_AUDIO_HZ, AMIGA_AUDIO_HZ * 4, bytes, 0 };
        memcpy(h + 4, &v[0], 4);
        memcpy(h + 24, &v[1], 4);
        memcpy(h + 28, &v[2], 4);
        memcpy(h + 40, &v[3], 4);
        fseek(wav, 0, SEEK_SET);
        fwrite(h, 1, 44, wav);
        fclose(wav);
    }
    if (argc > 4 && argv[4][0]) {
        amiga_screen_signature();
        int w = amiga_screen_width(), h = amiga_screen_height();
        for (int y = 0; y < h; y++) amiga_render_line_rgb565(y, fb[y]);
        FILE *o = fopen(argv[4], "wb");
        fprintf(o, "P6 %d %d 255\n", w, h);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                uint16_t c = fb[y][x];
                uint8_t px[3] = { (uint8_t)((c >> 11) << 3), (uint8_t)(((c >> 5) & 63) << 2), (uint8_t)((c & 31) << 3) };
                fwrite(px, 1, 3, o);
            }
        fclose(o);
    }
    amiga_release();
    return 0;
}
