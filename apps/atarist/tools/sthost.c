/*
 * P4OS - Atari ST: the machine on the Mac, with the app's own core and
 * flags (core/sources.cmake): the speed test, pictures and sound.
 *
 *   sthost <tos.img> <frames> [out.ppm]
 *
 * Environment:
 *   ST_RAM_KB=512|1024|2048|4096   the memory (1024)
 *   ST_MODEL=st|ste                the machine (st)
 *   ST_MONO=1                      the SM124 (high resolution)
 *   ST_60HZ=1                      60 Hz from power-on (else 50)
 *   ST_A=<image>, ST_B=<image>     floppies in A: and B: (.st, .msa, .stx)
 *   ST_C=<folder>                  a folder as drive C: (GEMDOS)
 *   ST_WAV=<file>                  the sound, 16-bit stereo
 *   ST_SCRIPT="<frame> <cmd> ...; ..."  at a frame: "m dx dy" (mouse),
 *       "l 1|0" (left button), "r 1|0" (right), "k <hex> 1|0" (a key),
 *       "t <text>" (typed), "j <bits>" (joystick 1), "shot <file.ppm>"
 *   ST_REAL=1                      the floppy turns as a real one
 *
 * Prints the time each frame took (the process's CPU time), so the
 * emulation's cost on this Mac can be compared with the board's.
 */
#include "st.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

/* what the core asks of the app (main/ats_port.c on the board) */
void *ats_core_alloc(size_t n) { return malloc(n); }
void *ats_core_calloc(size_t n, size_t s) { return calloc(n, s); }
void *ats_core_realloc(void *p, size_t n) { return realloc(p, n); }
void ats_core_log(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "st: ");
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}
int ats_core_clock_gettime(int clock, struct timespec *ts)
{
    (void)clock;
    return clock_gettime(CLOCK_MONOTONIC, ts);
}
bool ats_core_disk_free(const char *path, uint64_t *total, uint64_t *free_bytes)
{
    (void)path;
    *total = 1u << 30;
    *free_bytes = 1u << 29;
    return true;
}

static uint8_t *read_file(const char *p, uint32_t *len)
{
    FILE *f = fopen(p, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc(n);
    if (b && fread(b, 1, n, f) != (size_t)n) {
        free(b);
        b = NULL;
    }
    fclose(f);
    *len = (uint32_t)n;
    return b;
}

static void shot(const char *path)
{
    st_screen_mode_t m;
    st_get_screen_mode(&m);
    uint16_t *line = malloc(sizeof(uint16_t) * (m.width + 64));
    FILE *f = fopen(path, "wb");
    if (!f || !line) return;
    fprintf(f, "P6\n%d %d\n255\n", m.width, m.height);
    for (int y = 0; y < m.height; y++) {
        st_render_line_rgb565(y, line);
        for (int x = 0; x < m.width; x++) {
            uint16_t c = line[x];
            uint8_t rgb[3] = { (uint8_t)((c >> 11) << 3), (uint8_t)(((c >> 5) & 63) << 2), (uint8_t)((c & 31) << 3) };
            fwrite(rgb, 1, 3, f);
        }
    }
    fclose(f);
    free(line);
    fprintf(stderr, "shot %s: %dx%d, %d planes, %d Hz\n", path, m.width, m.height, m.planes, m.hz);
}

static void wav_header(FILE *f, uint32_t frames)
{
    uint32_t data = frames * 4, rate = ST_AUDIO_HZ, byte_rate = rate * 4;
    fwrite("RIFF", 1, 4, f);
    uint32_t v = 36 + data;
    fwrite(&v, 4, 1, f);
    fwrite("WAVEfmt ", 1, 8, f);
    v = 16;
    fwrite(&v, 4, 1, f);
    uint16_t h[2] = { 1, 2 };
    fwrite(h, 2, 2, f);
    fwrite(&rate, 4, 1, f);
    fwrite(&byte_rate, 4, 1, f);
    uint16_t a[2] = { 4, 16 };
    fwrite(a, 2, 2, f);
    fwrite("data", 1, 4, f);
    fwrite(&data, 4, 1, f);
}

/* the script's commands due at this frame */
static void script(const char *s, int frame)
{
    if (!s) return;
    char buf[4096];
    snprintf(buf, sizeof buf, "%s", s);
    static int left, right;
    for (char *save = NULL, *c = strtok_r(buf, ";", &save); c; c = strtok_r(NULL, ";", &save)) {
        while (*c == ' ') c++;
        int at = atoi(c);
        if (at != frame) continue;
        char *cmd = strchr(c, ' ');
        if (!cmd) continue;
        cmd++;
        if (cmd[0] == 'm' && cmd[1] == ' ') {
            int dx = 0, dy = 0;
            sscanf(cmd + 2, "%d %d", &dx, &dy);
            st_ikbd_mouse(dx, dy, left, right);
        } else if (cmd[0] == 'l' && cmd[1] == ' ') {
            left = atoi(cmd + 2);
            st_ikbd_mouse(0, 0, left, right);
        } else if (cmd[0] == 'r' && cmd[1] == ' ') {
            right = atoi(cmd + 2);
            st_ikbd_mouse(0, 0, left, right);
        } else if (cmd[0] == 'k' && cmd[1] == ' ') {
            unsigned k = 0;
            int d = 1;
            sscanf(cmd + 2, "%x %d", &k, &d);
            st_ikbd_key((uint8_t)k, d != 0);
        } else if (cmd[0] == 't' && cmd[1] == ' ') {
            char text[256];
            int n = 0;
            for (const char *p = cmd + 2; *p && n < 254; p++) {
                if (p[0] == '\\' && p[1] == 'n') {
                    text[n++] = '\n';
                    p++;
                } else {
                    text[n++] = *p;
                }
            }
            text[n] = 0;
            st_type(text);
        } else if (cmd[0] == 'j' && cmd[1] == ' ') {
            st_ikbd_joystick(1, (uint8_t)strtoul(cmd + 2, NULL, 0));
        } else if (!strncmp(cmd, "shot ", 5)) {
            shot(cmd + 5);
        }
    }
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: %s <tos.img> <frames> [out.ppm]\n", argv[0]);
        return 2;
    }
    uint32_t tos_len = 0;
    uint8_t *tos = read_file(argv[1], &tos_len);
    if (!tos) {
        fprintf(stderr, "no %s\n", argv[1]);
        return 1;
    }
    int frames = atoi(argv[2]);
    uint32_t ram_kb = getenv("ST_RAM_KB") ? (uint32_t)atoi(getenv("ST_RAM_KB")) : 1024;
    st_config_t c = { 0 };
    c.ram_size = ram_kb * 1024;
    c.ram = malloc(c.ram_size);
    c.tos = tos;
    c.tos_size = tos_len;
    c.rom = malloc(tos_len);
    c.monitor = getenv("ST_MONO") ? ST_MONITOR_MONO : ST_MONITOR_COLOR;
    c.any_resolution = true;
    c.start_resolution = -1;
    c.start_hz = getenv("ST_60HZ") ? ST_START_60HZ : ST_START_50HZ;
    c.model = getenv("ST_MODEL") && !strcmp(getenv("ST_MODEL"), "ste") ? ST_MODEL_STE : ST_MODEL_ST;
    c.opcode_tables = malloc(ST_OPCODE_TABLES_SIZE);
    c.hd_path = getenv("ST_C");
    c.hd_boot = false;
    FILE *wav = getenv("ST_WAV") ? fopen(getenv("ST_WAV"), "wb") : NULL;
    st_audio_enable(true);
    if (!st_init(&c)) {
        fprintf(stderr, "st_init refused the TOS\n");
        return 1;
    }
    st_set_floppy_timing(getenv("ST_REAL") ? ST_FLOPPY_REAL : ST_FLOPPY_AUTO);
    if (getenv("ST_A") && !st_floppy_insert(0, getenv("ST_A"))) fprintf(stderr, "A: refused\n");
    if (getenv("ST_B") && !st_floppy_insert(1, getenv("ST_B"))) fprintf(stderr, "B: refused\n");
    uint32_t audio_frames = 0;
    if (wav) wav_header(wav, 0);
    static int16_t pcm[2 * 8192];
    clock_t t0 = clock();
    for (int f = 0; f < frames; f++) {
        script(getenv("ST_SCRIPT"), f);
        st_run_frame();
        int n;
        while ((n = st_audio_render(pcm, 8192)) > 0) {
            if (wav) fwrite(pcm, 4, n, wav);
            audio_frames += n;
        }
    }
    double secs = (double)(clock() - t0) / CLOCKS_PER_SEC;
    st_status_t s;
    st_get_status(&s);
    fprintf(stderr, "%d frames in %.3f s: %.3f ms a frame; pc %06x, %u bus errors%s; %u sound frames\n", frames,
            secs, secs * 1000.0 / frames, (unsigned)s.pc, (unsigned)s.bus_errors, s.halted ? ", halted" : "",
            (unsigned)audio_frames);
    if (wav) {
        fseek(wav, 0, SEEK_SET);
        wav_header(wav, audio_frames);
        fclose(wav);
    }
    st_floppy_flush(0);
    st_floppy_flush(1);
    shot(argc > 3 ? argv[3] : "screen.ppm");
    return 0;
}
