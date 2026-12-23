/*
 * P4OS - PC 386: the PC in the Mac, to try it and measure it without the
 * app. tools/pchost.sh builds it (three CPUs: -DUSE_FAST, -DFAST_PD, or
 * neither).
 *
 *   pchost [options] <commands>
 *
 * Options: -g <guest32.bin> (our own 32-bit guest instead of a BIOS; it
 * runs to its "done" and the measured parts are printed), -B <dir> (where
 * bios.bin and vgabios.bin are), -a <img> (A:), -c <img> (the first hard
 * disk), -d <img> (the second), -C <iso> (the CD, on the second channel),
 * -m <MB>, -p 3|4|5 (386, 486, 586), -f (with an x87), -r <M> (the clock
 * runs with the instructions, M million a second, as on a board that
 * fast: the same every time; 0, the default, is the Mac's own clock).
 *
 * Commands, in order: f<ms> run that long; t<text> type (\n Enter); k<hex>
 * a key (Linux codes, as ps2_put_keycode); K<hex>+<hex> together; s<bmp>
 * the screen; v the text screen as text; m<dx>,<dy>,<buttons> the mouse;
 * w<text> run until the text is on the screen (60 s of the PC at most);
 * A<img> another floppy; i the instructions so far and their rate.
 */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "pc.h"

static double s_rate;                   /* M instructions a second; 0: the Mac's clock */
static uint64_t s_idle_us;              /* time given to a halted CPU */
static PC *s_pc;
static uint64_t s_instr;
static long s_last;

static double mono(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + ts.tv_nsec * 1e-9;
}
static double cpu_s(void) { return (double)clock() / CLOCKS_PER_SEC; }

static uint64_t now_us(void)
{
    if (s_rate <= 0) return (uint64_t)(mono() * 1e6);
    return (uint64_t)((double)s_instr / s_rate) + s_idle_us;
}
uint32_t get_uticks(void) { return (uint32_t)now_us(); }

void *bigmalloc(size_t n) { return calloc(1, n); }

int load_rom(void *phys_mem, const char *file, uword addr, int backward)
{
    FILE *f = fopen(file, "rb");
    if (!f) { fprintf(stderr, "cannot open %s\n", file); exit(1); }
    fseek(f, 0, SEEK_END);
    int len = (int)ftell(f);
    rewind(f);
    if (fread((char *)phys_mem + addr - (backward ? len : 0), 1, (size_t)len, f) != (size_t)len) exit(1);
    fclose(f);
    return len;
}

/* ---- guest32's port 402h: pc.c's putchar */
static char s_part[32];
static uint64_t s_pi0;
static double s_pt0;
static bool s_done, s_guest;
int host_putchar(int c)
{
    static char line[128];
    static int n;
    if (!s_guest) return c;             /* SeaBIOS's debug output */
    if (c != '\n') {
        if (n < 127) line[n++] = (char)c;
        return c;
    }
    line[n] = 0;
    n = 0;
    /* the count moves at the end of a slice: near enough for parts of millions */
    uint64_t i = s_instr + (uint64_t)(cpui386_get_cycle(s_pc->cpu) - s_last);
    if (line[0] == '@') {
        snprintf(s_part, sizeof s_part, "%s", line + 1);
        s_pi0 = i;
        s_pt0 = cpu_s();
    } else if (line[0] == '=') {
        double dt = cpu_s() - s_pt0;
        printf("%-10s %7.2f M instructions %7.1f ms %7.1f M/s   %s\n", s_part, (i - s_pi0) / 1e6, dt * 1e3,
               (i - s_pi0) / dt / 1e6, line + 1);
    } else {
        printf("%s\n", line);
        if (!strcmp(line, "done")) s_done = true;
    }
    fflush(stdout);
    return c;
}

static void step(void)
{
    pc_step(s_pc);
    long c = cpui386_get_cycle(s_pc->cpu);
    if (c == s_last) s_idle_us += 20;   /* halted */
    s_instr += (uint64_t)(c - s_last);
    s_last = c;
}

static int s_w, s_h;
static uint8_t *s_fb;
static void redraw(void *o, int x, int y, int w, int h) { (void)o; (void)x; (void)y; (void)w; (void)h; }

static void run_us(uint64_t us)
{
    uint64_t t = now_us() + us;
    while (now_us() < t && s_pc->shutdown_state != 8) step();
}

static void shot(const char *path)
{
    s_pc->full_update = 1;
    for (int i = 0; i < 3; i++) vga_refresh(s_pc->vga, redraw, NULL, 1);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    int row = s_w * 3;
    uint32_t size = 54 + (uint32_t)(row * s_h), v;
    uint8_t hd[54] = { 'B', 'M' };
    memcpy(hd + 2, &size, 4);
    v = 54; memcpy(hd + 10, &v, 4);
    v = 40; memcpy(hd + 14, &v, 4);
    v = (uint32_t)s_w; memcpy(hd + 18, &v, 4);
    v = (uint32_t)-s_h; memcpy(hd + 22, &v, 4);
    hd[26] = 1; hd[28] = 24;
    fwrite(hd, 1, 54, f);
    for (int i = 0; i < s_w * s_h; i++) fwrite((uint32_t *)s_fb + i, 1, 3, f);
    fclose(f);
}

static void text_screen(char *out, bool print)
{
    /* text modes keep a character in plane 0 and its attribute in plane 1 */
    const uint8_t *m = (uint8_t *)s_pc->vga_mem;
    char *o = out;
    for (int y = 0; y < 25; y++) {
        char *l = o;
        for (int x = 0; x < 80; x++) {
            uint8_t c = m[(y * 80 + x) * 4 * 1];
            *o++ = c >= 32 && c < 127 ? (char)c : ' ';
        }
        while (o > l && o[-1] == ' ') o--;
        if (print) printf("|%.*s\n", (int)(o - l), l);
        *o++ = '\n';
    }
    *o = 0;
}

/* a US keyboard, as Linux key codes */
static int key_of(char c, bool *sh)
{
    static const char *N = "\x1b" "1234567890-=\b\tqwertyuiop[]\n\0asdfghjkl;'`\0\\zxcvbnm,./";
    static const char *S = "\x1b" "!@#$%^&*()_+\b\tQWERTYUIOP{}\n\0ASDFGHJKL:\"~\0|ZXCVBNM<>?";
    *sh = false;
    if (c == ' ') return 57;
    for (int i = 0; i < 53; i++) {
        if (N[i] == c) return i + 1;
        if (S[i] == c) { *sh = true; return i + 1; }
    }
    return 0;
}
static void key(int k, bool down) { ps2_put_keycode(s_pc->kbd, down, k); run_us(15000); }

int main(int argc, char **argv)
{
    static PCConfig cf;
    const char *guest = NULL, *bdir = ".";
    char b1[512], b2[512];
    setvbuf(stdout, NULL, _IOLBF, 0);
    cf.mem_size = 8 << 20;
    cf.vga_mem_size = 1 << 20;
    cf.cpu_gen = 4;
    cf.fill_cmos = 1;
    cf.width = s_w = 800;
    cf.height = s_h = 600;
    int i = 1;
    for (; i < argc && argv[i][0] == '-'; i++) {
        switch (argv[i][1]) {
        case 'g': guest = argv[++i]; break;
        case 'B': bdir = argv[++i]; break;
        case 'a': cf.fdd[0] = argv[++i]; break;
        case 'c': cf.disks[0] = argv[++i]; break;
        case 'd': cf.disks[1] = argv[++i]; break;
        case 'C': cf.disks[2] = argv[++i]; cf.iscd[2] = 1; break;
        case 'm': cf.mem_size = atoi(argv[++i]) << 20; break;
        case 'p': cf.cpu_gen = atoi(argv[++i]); break;
        case 'f': cf.fpu = 1; break;
        case 'r': s_rate = atof(argv[++i]); break;
        default: fprintf(stderr, "?%s\n", argv[i]); return 1;
        }
    }
    snprintf(b1, sizeof b1, "%s/bios.bin", bdir);
    snprintf(b2, sizeof b2, "%s/vgabios.bin", bdir);
    cf.bios = guest ? "" : b1;
    cf.vga_bios = guest ? "" : b2;
    s_fb = calloc((size_t)(s_w * s_h), 4);
    s_pc = pc_new(redraw, NULL, s_fb, &cf);
    load_bios_and_reset(s_pc);
    if (guest) {
        s_guest = true;
        load_rom(s_pc->phys_mem, guest, 0x10000, 0);
        cpui386_reset_pm(s_pc->cpu, 0x10000);
        double t0 = cpu_s();
        while (!s_done) step();
        printf("all: %.2f M instructions, %.1f M/s\n", s_instr / 1e6, s_instr / 1e6 / (cpu_s() - t0));
        return 0;
    }
    static char scr[4096];
    double t0 = cpu_s();
    for (; i < argc; i++) {
        const char *s = argv[i];
        switch (s[0]) {
        case 'f': run_us((uint64_t)atoi(s + 1) * 1000); break;
        case 't':
            for (s++; *s; s++) {
                char c = *s;
                if (c == '\\' && s[1] == 'n') { c = '\n'; s++; }
                bool sh;
                int k = key_of(c, &sh);
                if (!k) continue;
                if (sh) key(42, true);
                key(k, true);
                key(k, false);
                if (sh) key(42, false);
            }
            break;
        case 'k': key((int)strtol(s + 1, NULL, 16), true); key((int)strtol(s + 1, NULL, 16), false); break;
        case 'K': {
            int ks[4], n = 0;
            for (char *p = (char *)s; n < 4 && (*p == 'K' || *p == '+');) ks[n++] = (int)strtol(p + 1, &p, 16);
            for (int k = 0; k < n; k++) key(ks[k], true);
            for (int k = n; k--;) key(ks[k], false);
            break;
        }
        case 's': shot(s + 1); break;
        case 'v': text_screen(scr, true); break;
        case 'm': {
            int x = 0, y = 0, b = 0;
            sscanf(s + 1, "%d,%d,%d", &x, &y, &b);
            ps2_mouse_event(s_pc->mouse, x, y, 0, b);
            run_us(30000);
            break;
        }
        case 'w': {
            uint64_t e = now_us() + 60000000;
            bool ok = false;
            while (!ok && now_us() < e) {
                run_us(20000);
                text_screen(scr, false);
                ok = strstr(scr, s + 1) != NULL;
            }
            printf("%s \"%s\" at %.2f s of the PC, %.1f M instructions\n", ok ? "saw" : "NOT SEEN:", s + 1,
                   now_us() / 1e6 - (s_rate > 0 ? 0 : s_pc->boot_start_time / 1e6), s_instr / 1e6);
            break;
        }
        case 'i':
            printf("%.1f M instructions, %.1f M/s of the Mac, %.2f s of the PC's clock\n", s_instr / 1e6,
                   s_instr / 1e6 / (cpu_s() - t0), now_us() / 1e6);
            break;
        default: break;
        }
    }
    return 0;
}
