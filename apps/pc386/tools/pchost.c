/*
 * P4OS - PC 386: the PC in the Mac, to try it and measure it without the
 * app: port/ and core/ as the app has them. tools/Makefile builds it.
 *
 *   pchost [options] <commands>
 *
 * Options: -g (our own 32-bit guest instead of a BIOS; it
 * runs to its "done" and the measured parts are printed), -B <dir> (where
 * bios.bin and vgabios.bin are), -a <img> (A:), -c <img> (the first hard
 * disk), -d <img> (the second), -C <iso> (the CD, on the second channel),
 * -b hd|fd|cd (what it boots), -m <MB>, -v <KB> (the video memory), -k <KB>
 * (the decoded blocks'), -p 3|4|5 (386, 486, 586), -f (with an x87), -A
 * (with the AdLib), -w <wav> (the sound, into a file), -r <M> (the clock
 * runs with the instructions, M million a second, as on a board that
 * fast: the same every time; 0, the default, is the Mac's own clock), -e
 * (with -r: also the time the board loses beside them: 1.45 ms each 10 for
 * the AdLib while it plays, 15 us a turn, and sleeps that last to the next
 * millisecond), -u <us> (the picture brought up to date that often, as the
 * app does).
 *
 * Commands, in order: f<ms> run that long; t<text> type (\n Enter); k<hex>
 * a key (Linux codes, as ps2_put_keycode); K<hex>+<hex> together; s<bmp>
 * the screen; c the picture kept up to date (see -u) against one drawn
 * whole; v the text screen as text; m<dx>,<dy>,<buttons> the mouse;
 * w<text> run until the text is on the screen (60 s of the PC at most);
 * A<img> another floppy; D<iso> another CD; R the reset button; o off and on
 * again; i the instructions so far, their rate and the disks' bytes;
 * p<name> (RISC-V) where its cycles went since the last one, by function;
 * L<fifo> commands from a FIFO, a line each, until a q; P there keeps the
 * PC as it is, disk included, to go back to: see picture(). H there: the PC
 * runs only what the commands ask, not in between (to time things); again,
 * and it runs all the while.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __APPLE__
#include <sys/clonefile.h>
#include <sys/wait.h>
#endif
#include <time.h>
#include <unistd.h>
#include "../port/p3c.h"

static double s_rate;                   /* M instructions a second; 0: the Mac's clock */
static bool s_board;                    /* with -r: and the time the board loses beside them */
static uint64_t s_idle_us;              /* time given to a halted CPU */
static bool s_test;
static FILE *s_wav;
static uint32_t s_wav_n;
static p3c_config_t s_cf;
static double t0;                       /* the Mac's CPU time when it went on */
static int s_ret;

static uint64_t instr(void) { p3c_stats_t s; p3c_get_stats(&s); return s.instr; }
static double cpu_s(void) { return (double)clock() / CLOCKS_PER_SEC; }

/* ---- the port's hooks */
void *p3c_hook_alloc(size_t n) { return malloc(n); }
void  p3c_hook_free(void *p) { free(p); }
uint64_t p3c_hook_us(void)
{
    if (s_rate > 0) return (uint64_t)((double)instr() / s_rate) + s_idle_us;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000 + (uint64_t)ts.tv_nsec / 1000;
}
void p3c_hook_log(const char *l) { fprintf(stderr, "[pc] %s\n", l); }

void p3c_hook_debug(int c)
{
    char l[160];
    if (s_test && p3c_test_line(c, l, sizeof l)) printf("%s\n", l);
}

static uint64_t s_upd;
/* the picture kept up to date, as the app keeps it */
static uint16_t s_kept[P3C_MAX_W * P3C_MAX_H];
static int s_kw, s_kh;
static void update(void)
{
    int w = s_kw, h = s_kh;
    p3c_draw_size(&w, &h);
    p3c_draw(s_kept, w, h, w != s_kw || h != s_kh);
    s_kw = w;
    s_kh = h;
}

static bool step(void)
{
    static uint64_t snd;
    if (!p3c_step()) return false;
    static uint64_t yield;
    uint32_t z = p3c_rest_us(10000);
    if (s_board) s_idle_us += 15;               /* what goes round each turn */
    if (s_board && !z && p3c_hook_us() - yield >= 50000) z = 1;     /* the others' turn */
    if (z) {
        uint64_t s = p3c_hook_us() - snd;       /* the sound's next turn */
        if (s + z > 10000) z = s < 10000 ? (uint32_t)(10000 - s) : 0;
        if (s_board && z) {                     /* it sleeps to one of FreeRTOS's milliseconds */
            uint64_t t = p3c_hook_us();
            s_idle_us += (t / 1000 + (z + 999) / 1000) * 1000 - t;
            yield = p3c_hook_us();
        } else if (s_rate > 0) s_idle_us += z;
        else if (z) usleep(z);
    }
    uint64_t t = p3c_hook_us();
    if (t - snd >= 10000) {
        static int16_t b[441];
        snd = t - snd > 100000 ? t : snd + 10000;
        if (p3c_sound(b, 441) < 0) memset(b, 0, sizeof b);
        else if (s_board) s_idle_us += 1450;    /* the AdLib's turn, measured on it */
        if (s_wav) { fwrite(b, 2, 441, s_wav); s_wav_n += 882; }
        p3c_flush_idle(500);
    }
    static uint64_t upd;
    if (s_upd && t - upd >= s_upd) {
        upd = t;
        update();
    }
    return true;
}

static bool run_us(uint64_t us)
{
    uint64_t t = p3c_hook_us() + us;
    while (p3c_hook_us() < t)
        if (!step()) {
            printf("the PC stopped: %s\n", p3c_was_shut() ? "it switched itself off" : p3c_error());
            return false;
        }
    return true;
}

static uint16_t s_fb[P3C_MAX_W * P3C_MAX_H];
static void shot(const char *path)
{
    int w, h;
    p3c_draw_size(&w, &h);
    p3c_draw(s_fb, w, h, true);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    int row = (w * 3 + 3) & ~3;
    uint32_t v[13] = { (uint32_t)(54 + row * h), 0, 54, 40, (uint32_t)w, (uint32_t)-h, 1 | 24 << 16 };
    fwrite("BM", 1, 2, f);
    fwrite(v, 4, 13, f);
    for (int y = 0; y < h; y++) {
        uint8_t l[P3C_MAX_W * 3 + 4] = { 0 };
        for (int x = 0; x < w; x++) {
            uint16_t p = s_fb[y * w + x];
            l[x * 3] = (uint8_t)((p & 31) * 255 / 31);
            l[x * 3 + 1] = (uint8_t)((p >> 5 & 63) * 255 / 63);
            l[x * 3 + 2] = (uint8_t)((p >> 11) * 255 / 31);
        }
        fwrite(l, 1, (size_t)row, f);
    }
    fclose(f);
    printf("%s: %d x %d\n", path, w, h);
}

/* and against the same drawn whole */
static void compare(void)
{
    int bad = 0;
    update();
    memcpy(s_fb, s_kept, sizeof s_fb);
    p3c_draw(s_kept, s_kw, s_kh, true);
    for (int i = 0; i < s_kw * s_kh; i++) bad += s_fb[i] != s_kept[i];
    printf("compared %dx%d: %d pixels wrong\n", s_kw, s_kh, bad);
    if (bad) s_ret = 1;
}

/* a US keyboard, as set 1's scancodes */
static int key_of(char c, bool *sh)
{
    static const char N[] = "\x1b" "1234567890-=\b\tqwertyuiop[]\n\1asdfghjkl;'`\1\\zxcvbnm,./";
    static const char S[] = "\x1b" "!@#$%^&*()_+\b\tQWERTYUIOP{}\n\1ASDFGHJKL:\"~\1|ZXCVBNM<>?";
    *sh = false;
    if (c == ' ') return 57;
    for (int i = 0; i < 53; i++) {
        if (N[i] == c) return i + 1;
        if (S[i] == c) { *sh = true; return i + 1; }
    }
    return 0;
}
static void key(int k, bool down) { p3c_key((uint16_t)k, down); run_us(15000); }

static uint8_t *load(const char *dir, const char *name, size_t *n)
{
    char p[600];
    snprintf(p, sizeof p, "%s/%s", dir, name);
    FILE *f = fopen(p, "rb");
    if (!f) { fprintf(stderr, "cannot open %s\n", p); exit(1); }
    fseek(f, 0, SEEK_END);
    *n = (size_t)ftell(f);
    rewind(f);
    uint8_t *b = malloc(*n);
    if (fread(b, 1, *n, f) != *n) exit(1);
    fclose(f);
    return b;
}

static void wav_end(void)
{
    if (!s_wav) return;
    uint32_t h[11] = { 0x46464952, 36 + s_wav_n, 0x45564157, 0x20746d66, 16, 1 | 1 << 16, P3C_RATE, P3C_RATE * 2, 2 | 16 << 16, 0x61746164, s_wav_n };
    fseek(s_wav, 0, SEEK_SET);
    fwrite(h, 4, 11, s_wav);
    fclose(s_wav);
}

/* one of the commands above */
static void command(const char *s)
{
    static char scr[4096];
    p3c_stats_t st;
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
    case 'c': compare(); break;
    case 'v': p3c_text(scr, sizeof scr); printf("%s", scr); break;
    case 'm': {
        int x = 0, y = 0, b = 0;
        sscanf(s + 1, "%d,%d,%d", &x, &y, &b);
        p3c_mouse(x, y, 0, b);
        run_us(30000);
        break;
    }
    case 'A': printf("floppy: %d\n", p3c_floppy(0, s[1] ? s + 1 : NULL)); break;
    case 'D': p3c_cd(s + 1); break;
    case 'R': p3c_reset(); break;
    case 'o': p3c_off(); p3c_get_stats(&st); printf("off: %u bytes still held\n", (unsigned)st.mem); s_idle_us = 0; p3c_on(&s_cf); break;
    case 'w': {
        uint64_t e = p3c_hook_us() + 60000000;
        bool ok = false;
        while (!ok && p3c_hook_us() < e && run_us(20000)) {
            p3c_text(scr, sizeof scr);
            ok = strstr(scr, s + 1) != NULL;
        }
        printf("%s \"%s\" at %.1f M instructions\n", ok ? "saw" : "NOT SEEN:", s + 1, (double)instr() / 1e6);
        if (!ok) s_ret = 1;
        break;
    }
#ifdef __riscv
    case 'p': { void rv_report(const char *); rv_report(s + 1); break; }
#endif
    case 'i':
        p3c_get_stats(&st);
        printf("%.1f M instructions, %.1f M/s of the Mac; read %llu KB, wrote %llu KB; %u KB of memory; %.0f s of the PC; "
               "timer %u due, %u given, %u lost; %u turns\n",
               (double)st.instr / 1e6, (double)st.instr / 1e6 / (cpu_s() - t0), (unsigned long long)(st.disk_rd / 1024),
               (unsigned long long)(st.disk_wr / 1024), (unsigned)(st.mem / 1024), (double)p3c_hook_us() / 1e6,
               (unsigned)st.irq0_due, (unsigned)st.irq0_given, (unsigned)st.irq0_lost, (unsigned)st.steps);
        break;
    default: break;
    }
}

/* The PC as it is now, to go back to as many times as wanted: this process
 * stays behind with it and a copy of the first disk, and a child goes on.
 * When the child ends (q, or killed) the disk is put back, and with the next
 * line of the FIFO another child goes on from here; a q ends it all. With -r
 * they all do the same, instruction by instruction, until told otherwise. */
#ifdef __APPLE__
static bool picture(int fifo)
{
    char keep[1024];
    p3c_flush();
    if (s_cf.hd[0]) {
        snprintf(keep, sizeof keep, "%s.keep", s_cf.hd[0]);
        unlink(keep);
        if (clonefile(s_cf.hd[0], keep, 0)) { printf("no copy of the disk: nothing kept\n"); return true; }
    }
    for (;;) {
        fflush(stdout);
        pid_t p = fork();
        if (p < 0) { printf("no fork: nothing kept\n"); return true; }
        if (!p) { printf("going on from the picture, pid %d\n", (int)getpid()); return true; }
        int st;
        while (waitpid(p, &st, 0) < 0 && errno == EINTR) {}     /* a debugger's coming and going wakes it */
        if (s_cf.hd[0]) {
            static uint8_t a[1 << 16], b[1 << 16];
            int f = open(s_cf.hd[0], O_RDWR), k = open(keep, O_RDONLY);
            ssize_t n;
            for (off_t at = 0; (n = pread(k, a, sizeof a, at)) > 0; at += n)
                if (pread(f, b, (size_t)n, at) != n || memcmp(a, b, (size_t)n)) pwrite(f, a, (size_t)n, at);
            close(f);
            close(k);
        }
        printf("back at the picture\n");
        char c, first = 0;
        for (;;) {
            if (read(fifo, &c, 1) != 1) { usleep(50000); continue; }
            if (c == '\n') break;
            if (!first) first = c;
        }
        if (first == 'q') return false;
    }
}
#else
static bool picture(int fifo) { (void)fifo; return true; }
#endif

/* The commands of a FIFO, a line each, the PC running all the while: to use
 * a system by hand, or by a script that looks at each screen. 'q' ends it.
 * What is typed is never printed: it may be somebody's key. */
static void live(const char *fifo)
{
    int fd = open(fifo, O_RDWR | O_NONBLOCK);
    if (fd < 0) { printf("cannot open %s\n", fifo); s_ret = 1; return; }
    char l[1024];
    size_t n = 0;
    bool hold = false;
    for (;;) {
        char c;
        while (read(fd, &c, 1) == 1) {
            if (c != '\n') {
                if (n < sizeof l - 1) l[n++] = c;
                continue;
            }
            l[n] = 0;
            n = 0;
            if (l[0] == 'q' || (l[0] == 'P' && !picture(fd))) { close(fd); return; }
            if (l[0] == 'H') hold = !hold;
            else command(l);
            memset(l, 0, sizeof l);
        }
        if (hold) usleep(2000);
        else if (!run_us(5000)) { close(fd); return; }
    }
}

int main(int argc, char **argv)
{
    p3c_config_t cf = { .ram_kb = 8192, .vram_kb = 1024, .gen = 4 };
    const char *bdir = ".";
    setvbuf(stdout, NULL, _IOLBF, 0);
    int i = 1;
    for (; i < argc && argv[i][0] == '-'; i++) {
        switch (argv[i][1]) {
        case 'g': cf.test = true; break;
        case 'B': bdir = argv[++i]; break;
        case 'a': cf.floppy[0] = argv[++i]; break;
        case 'c': cf.hd[0] = argv[++i]; break;
        case 'd': cf.hd[1] = argv[++i]; break;
        case 'C': cf.cd = argv[++i]; break;
        case 'b': i++; cf.boot = argv[i][0] == 'f' ? P3C_BOOT_FLOPPY : argv[i][0] == 'c' ? P3C_BOOT_CD : P3C_BOOT_HD; break;
        case 'm': cf.ram_kb = (uint32_t)atoi(argv[++i]) * 1024; break;
        case 'v': cf.vram_kb = (uint32_t)atoi(argv[++i]); break;
        case 'k': cf.blocks_kb = (uint32_t)atoi(argv[++i]); break;
        case 'p': cf.gen = (uint8_t)atoi(argv[++i]); break;
        case 'f': cf.fpu = true; break;
        case 'A': cf.adlib = true; break;
        case 'w': s_wav = fopen(argv[++i], "wb"); if (s_wav) fseek(s_wav, 44, SEEK_SET); break;
        case 'r': s_rate = atof(argv[++i]); break;
        case 'e': s_board = true; break;
        case 'u': s_upd = (uint64_t)atoi(argv[++i]); break;
        default: fprintf(stderr, "?%s\n", argv[i]); return 1;
        }
    }
    s_test = cf.test;
    if (!s_test) {
        cf.bios = load(bdir, "bios.bin", &cf.bios_n);
        cf.vgabios = load(bdir, "vgabios.bin", &cf.vgabios_n);
    }
    s_cf = cf;
    if (!p3c_on(&s_cf)) { printf("it doesn't go on: %s\n", p3c_error()); return 1; }
    t0 = cpu_s();
    p3c_stats_t st;
    if (s_test) {
        while (!p3c_test_done() && step()) {}
        p3c_get_stats(&st);
        printf("all: %.2f M instructions, %.1f M/s; %u KB of memory\n", (double)st.instr / 1e6,
               (double)st.instr / 1e6 / (cpu_s() - t0), (unsigned)(st.mem / 1024));
        p3c_off();
        p3c_get_stats(&st);
        return p3c_test_done() && !st.mem ? 0 : 1;
    }
    for (; i < argc; i++) {
        if (argv[i][0] == 'L') live(argv[i] + 1);
        else command(argv[i]);
    }
    int ret = s_ret;
    wav_end();
    p3c_off();
    p3c_get_stats(&st);
    if (st.mem) { printf("%u bytes not given back\n", (unsigned)st.mem); ret = 1; }
    return ret;
}
