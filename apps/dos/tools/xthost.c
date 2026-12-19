/*
 * P4OS - DOS: the PC in the Mac, to try it without the app.
 *
 *   cc -O2 -I apps/dos/main apps/dos/tools/xthost.c apps/dos/main/xt_*.c -o xthost
 *   (with -DXT_HOST, XT_PMLOG=1 in the environment logs protected mode's
 *   exceptions and the CPU's resets, with the CMOS's shutdown byte)
 *   ./xthost [options] <commands>
 *
 * Options: -c <folder> (C:, a folder), -C <image> (C:, a hard disk image),
 * -a <image> (A:), -b <image> (B:), -v cga|ega|vga|hgc, -p 8088|286,
 * -k <kHz> (the clock; 0 as fast as it goes), -A (boot A:), -n (no
 * AdLib/SB), -x <KB> (a 286's extended memory), -w <wav> (the sound, into a file), -P (the CPU's profile
 * after each run: the share of each part, as the app logs it).
 *
 * Commands, in order: f<N> run N frames; t<text> type it (\n is Enter);
 * k<hex> a scancode pressed and let go (e0xx for the gray ones); s<file>
 * the screen into a BMP; m<dx>,<dy>,<buttons> the mouse; q sync the
 * folder; i print the CPU's state; v the text screen, as text; A<image>
 * A:'s floppy changed; K<sc>+<sc> keys held together. @<fifo>: the
 * commands from a pipe, a line each (exit: stop), the machine kept.
 *
 * It prints how long each run took in the Mac's CPU time, and the
 * emulated MHz that corresponds to.
 */
#include "xt.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

void *xt_alloc(size_t n) { return malloc(n); }
void *xt_realloc(void *p, size_t n) { return realloc(p, n); }
void xt_free_buf(void *p) { free(p); }

static FILE *wav;
/* -S: the picture as the app makes it, a snapshot each frame drawn apart */
static bool use_snap;
static bool use_defer;                  /* -D: the AdLib made apart, as the app does */
static bool use_prof;                   /* -P: the CPU's parts timed */
static xt_vsnap_t snap;
static bool snap_have;
static uint32_t wav_n;

static void wav_out(xt_t *m)
{
    if (wav && m->snd.pcm_n) {
        fwrite(m->snd.pcm, 2, (size_t)m->snd.pcm_n, wav);
        wav_n += (uint32_t)m->snd.pcm_n;
    }
    m->snd.pcm_n = 0;
}

static void wav_close(void)
{
    if (!wav) return;
    uint32_t data = wav_n * 2;
    uint8_t h[44] = "RIFF....WAVEfmt ";
    uint32_t v;
    fseek(wav, 0, SEEK_SET);
    memcpy(h, "RIFF", 4);
    v = 36 + data; memcpy(h + 4, &v, 4);
    memcpy(h + 8, "WAVEfmt ", 8);
    v = 16; memcpy(h + 16, &v, 4);
    uint16_t w = 1; memcpy(h + 20, &w, 2);
    w = 1; memcpy(h + 22, &w, 2);
    v = XT_AUDIO_RATE; memcpy(h + 24, &v, 4);
    v = XT_AUDIO_RATE * 2; memcpy(h + 28, &v, 4);
    w = 2; memcpy(h + 32, &w, 2);
    w = 16; memcpy(h + 34, &w, 2);
    memcpy(h + 36, "data", 4);
    memcpy(h + 40, &data, 4);
    fwrite(h, 1, 44, wav);
    fclose(wav);
}

static void shot(xt_t *m, const char *path)
{
    int w = m->fb_w, h = m->fb_h;
    /* 4:3 as a monitor shows it: rows repeated to the height that gives */
    int oh = h;
    if (w * 3 / 4 > h) oh = w * 3 / 4;
    FILE *f = fopen(path, "wb");
    if (!f) return;
    int row = (w * 3 + 3) & ~3;
    uint32_t size = 54 + (uint32_t)row * (uint32_t)oh;
    uint8_t hd[54] = { 'B', 'M' };
    memcpy(hd + 2, &size, 4);
    uint32_t v = 54; memcpy(hd + 10, &v, 4);
    v = 40; memcpy(hd + 14, &v, 4);
    memcpy(hd + 18, &w, 4);
    int32_t nh = -oh; memcpy(hd + 22, &nh, 4);
    uint16_t s = 1; memcpy(hd + 26, &s, 2);
    s = 24; memcpy(hd + 28, &s, 2);
    fwrite(hd, 1, 54, f);
    uint8_t *line = calloc(1, (size_t)row);
    for (int y = 0; y < oh; y++) {
        int sy = y * h / oh;
        for (int x = 0; x < w; x++) {
            uint32_t c = m->pal[m->fb[sy * w + x]];
            line[x * 3] = (uint8_t)c;
            line[x * 3 + 1] = (uint8_t)(c >> 8);
            line[x * 3 + 2] = (uint8_t)(c >> 16);
        }
        fwrite(line, 1, (size_t)row, f);
    }
    free(line);
    fclose(f);
}

/* ASCII to set-1 scancodes (US), with shift */
static int ascii_sc(char c, bool *shift)
{
    static const char *N = "1234567890-=";
    static const char *S = "!@#$%^&*()_+";
    static const uint8_t NC[12] = { 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13 };
    static const char *L = "qwertyuiop[]asdfghjkl;'`zxcvbnm,./\\";
    static const char *LS = "QWERTYUIOP{}ASDFGHJKL:\"~ZXCVBNM<>?|";
    static const uint8_t LC[35] = { 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B,
                                    0x1E, 0x1F, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29,
                                    0x2C, 0x2D, 0x2E, 0x2F, 0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x2B };
    *shift = false;
    if (c == '\n') return 0x1C;
    if (c == ' ') return 0x39;
    if (c == 27) return 0x01;
    if (c == '\b') return 0x0E;
    if (c == '\t') return 0x0F;
    for (int i = 0; i < 12; i++) {
        if (N[i] == c) return NC[i];
        if (S[i] == c) {
            *shift = true;
            return NC[i];
        }
    }
    for (int i = 0; i < 35; i++) {
        if (L[i] == c) return LC[i];
        if (LS[i] == c) {
            *shift = true;
            return LC[i];
        }
    }
    return -1;
}

static double cpu_s(void) { return (double)clock() / CLOCKS_PER_SEC; }

/* one frame, the picture as -S and -D ask */
static void frame(xt_t *m)
{
    if (use_snap || use_defer) {
        m->fb_w = 0;
        xt_frame_cpu(m);
        if (xt_sound_opl_busy(m)) xt_sound_opl_play(m);
        xt_sound_frame_end(m);
        if (use_snap) {
            if (xt_video_snap(m, &snap)) snap_have = true;
        } else {
            xt_video_render(m);
        }
    } else {
        xt_frame(m);
    }
    wav_out(m);
}

static void run(xt_t *m, int frames)
{
    double t0 = cpu_s();
    uint32_t i0 = m->icount;
    uint64_t k0 = m->ticks;
    for (int i = 0; i < frames; i++) {
        frame(m);
        if (m->reboot) {
            printf("reboot\n");
            xt_reset(m);
        }
        for (int d = 0; d < XT_DRIVES; d++) xt_disk_idle(m->disk[d], (uint32_t)(m->ticks * 1000 / XT_PIT_HZ));
    }
    double dt = cpu_s() - t0;
    double emu = (double)(m->ticks - k0) / XT_PIT_HZ;
    printf("%d frames: %.3f s of the Mac for %.3f s emulated (%.1f%%), %.2f M instructions/s\n", frames, dt, emu,
           emu > 0 ? dt * 100 / emu : 0, dt > 0 ? (m->icount - i0) / dt / 1e6 : 0);
    if (use_prof) {
        static const char *NAMES[XT_PROF_N] = { "fetch/decode", "execute", "memory", "flags", "I/O", "loop" };
        if (xt_prof_ops) {                  /* XT_PROF_OPS=1: the opcodes, the twelve that took the most */
            static uint64_t t[256];
            static uint32_t n[256];
            uint64_t instr, tot = 0;
            xt_cpu_profile_ops(t, n, &instr);
            for (int k = 0; k < 256; k++) tot += t[k];
            printf("opcodes, %llu instructions:", (unsigned long long)instr);
            for (int r = 0; r < 12 && tot; r++) {
                int b = -1;
                for (int k = 0; k < 256; k++)
                    if (n[k] && (b < 0 || t[k] > t[b])) b = k;
                if (b < 0) break;
                printf(" %02X %.1f%% (%u)", b, t[b] * 100.0 / tot, n[b]);
                n[b] = 0;
            }
            printf("\n");
            return;
        }
        xt_prof_t p;
        xt_cpu_profile(&p, 0, 0);           /* every frame profiled: the marks' cost as measured alone */
        uint64_t tot = 0;
        for (int k = 0; k < XT_PROF_N; k++) tot += p.t[k];
        if (tot && p.instr) {
            printf("profile, %llu instructions:", (unsigned long long)p.instr);
            for (int k = 0; k < XT_PROF_N; k++) printf(" %s %.1f%%", NAMES[k], p.t[k] * 100.0 / tot);
            printf("\n");
        }
    }
}

static void type(xt_t *m, const char *s)
{
    for (; *s; s++) {
        char c = *s;
        if (c == '\\' && s[1] == 'n') {
            c = '\n';
            s++;
        }
        bool sh;
        int sc = ascii_sc(c, &sh);
        if (sc < 0) continue;
        if (sh) xt_key(m, 0x2A, true);
        xt_key(m, (uint16_t)sc, true);
        xt_key(m, (uint16_t)sc, false);
        if (sh) xt_key(m, 0x2A, false);
        for (int i = 0; i < 3; i++) frame(m);
    }
}

/* one command (see the top); false: stop */
static bool command(xt_t *m, const char *s)
{
    switch (s[0]) {
    case 'A':                                   /* A:'s floppy changed (A alone: out) */
        if (m->disk[0]) xt_disk_close(m->disk[0]);
        m->disk[0] = s[1] ? xt_disk_open(s + 1, true) : NULL;
        m->changed[0] = true;
        if (s[1] && !m->disk[0]) printf("cannot open %s\n", s + 1);
        break;
    case 'K': {                                 /* keys held together: K38+3E is Alt+F4 */
        unsigned sc[8];
        int n = 0;
        const char *p = s + 1;
        while (*p && n < 8) {
            sc[n++] = (unsigned)strtoul(p, (char **)&p, 16);
            if (*p == '+') p++;
            else break;
        }
        for (int k = 0; k < n; k++) {
            xt_key(m, (uint16_t)sc[k], true);
            run(m, 2);
        }
        for (int k = n - 1; k >= 0; k--) {
            xt_key(m, (uint16_t)sc[k], false);
            run(m, 2);
        }
        break;
    }
    case 'f': run(m, atoi(s + 1)); break;
    case 't': type(m, s + 1); break;
    case 'k': {
        unsigned sc = (unsigned)strtoul(s + 1, NULL, 16);
        xt_key(m, (uint16_t)sc, true);
        run(m, 2);
        xt_key(m, (uint16_t)sc, false);
        run(m, 2);
        break;
    }
    case 's':
        if (use_snap) {
            if (snap_have) {
                xt_vout_t o = { m->fb, m->pal, 0, 0, false };
                xt_video_draw(&snap, &o);
                m->fb_w = o.w;
                m->fb_h = o.h;
                m->mono = o.mono;
            }
        } else {
            m->v.dirty = true;
            xt_video_render(m);
        }
        shot(m, s + 1);
        break;
    case 'm': {
        int dx = 0, dy = 0, bt = 0;
        sscanf(s + 1, "%d,%d,%d", &dx, &dy, &bt);
        xt_mouse(m, dx, dy, (uint8_t)bt);
        break;
    }
    case 'q':
        for (int d = 0; d < XT_DRIVES; d++)
            if (m->disk[d]) xt_disk_sync(m->disk[d]);
        break;
#ifdef XT_TRACE
    case 'T': {
        extern uint16_t xt_trace[1024][6];
        extern unsigned xt_trace_n;
        int n = atoi(s + 1);
        if (n <= 0 || n > 1024) n = 64;
        for (unsigned k = xt_trace_n - (unsigned)n; k != xt_trace_n; k++) {
            uint16_t *t = xt_trace[k & 1023];
            uint32_t a = XT_SEGOFF(t[0], t[1]);
            printf("%04X:%04X %02X %02X %02X %02X  AX=%04X BX=%04X DX=%04X SP=%04X\n", t[0], t[1], xt_rb(m, a),
                   xt_rb(m, a + 1), xt_rb(m, a + 2), xt_rb(m, a + 3), t[2], t[4], t[5], t[3]);
        }
        break;
    }
#endif
    case 'u':
        printf("uart mcr %02X ier %02X lcr %02X lsr %02X qn %d dx %d dy %d btn %d/%d | pic imr %02X irr %02X isr %02X\n",
               m->uart.mcr, m->uart.ier, m->uart.lcr, m->uart.lsr, m->uart.qn, m->uart.dx, m->uart.dy,
               m->uart.btn, m->uart.btn_sent, m->pic[0].imr, m->pic[0].irr, m->pic[0].isr);
        printf("ticks %llu pit0_next %llu mode %d reload %u armed %d start %llu\n", (unsigned long long)m->ticks,
               (unsigned long long)m->pit0_next, m->pit[0].mode, m->pit[0].reload, m->pit[0].armed,
               (unsigned long long)m->pit[0].start);
        break;
    case 'M': {                             /* M<hex>: 128 bytes of physical memory */
        uint32_t a = (uint32_t)strtoul(s + 1, NULL, 16);
        printf("mem %06X:", (unsigned)a);
        for (int k = 0; k < 128; k++) printf(" %02X", xt_rb(m, (a + k) & 0xFFFFFF));
        printf("\n");
        break;
    }
    case 'd': {                             /* the code at CS:IP: 32 bytes before, 64 from it, in hex */
        uint32_t b = m->base[XS_CS];
        printf("code pm %d cpl %d CS %04X base %06X limit %04X IP %04X:", m->pm, m->cpl, m->s[XS_CS], (unsigned)b,
               m->slimit[XS_CS], m->ip);
        for (int k = -32; k < 64; k++) printf(" %02X", xt_rb(m, (b + (uint16_t)(m->ip + k)) & 0xFFFFFF));
        printf("\n");
        static const char *const SN[4] = { "ES", "CS", "SS", "DS" };
        for (int g = 0; g < 4; g++)
            printf("  %s %04X base %06X limit %04X ar %02X window rd %s wr %s\n", SN[g], m->s[g],
                   (unsigned)m->base[g], m->slimit[g], m->sar[g], m->srd[g] ? "yes" : "no", m->swr[g] ? "yes" : "no");
        break;
    }
    case 'v': {                             /* the text screen (80x25 at B800), as text */
        uint16_t start = (uint16_t)(m->v.crtc[12] << 8 | m->v.crtc[13]);
        for (int y = 0; y < 25; y++) {
            char line[81];
            int n = 0;
            for (int x = 0; x < 80; x++) {
                uint8_t ch = m->mem[0xB8000 + (((uint32_t)start + (uint32_t)(y * 80 + x)) * 2 & 0x7FFF)];
                line[n++] = ch >= 32 && ch < 127 ? (char)ch : ' ';
            }
            while (n && line[n - 1] == ' ') n--;
            line[n] = 0;
            printf("|%s\n", line);
        }
        break;
    }
    case 'i':
        printf("CS:IP %04X:%04X SS:SP %04X:%04X AX %04X BX %04X CX %04X DX %04X FL %04X halted %d mode %02X, "
               "%u instructions\n",
               m->s[XS_CS], m->ip, m->s[XS_SS], m->r.w[XR_SP], m->r.w[0], m->r.w[3], m->r.w[1], m->r.w[2], m->fl,
               m->halted, m->v.mode, (unsigned)m->icount);
        break;
    default: break;
    }
    return true;
}

int main(int argc, char **argv)
{
    static xt_t M;
    xt_t *m = &M;
    xt_config_t cfg = { .cpu = XT_CPU_8088, .khz = 4772, .video = XT_VID_VGA, .mem_kb = 640,
                        .adlib = true, .sb = true, .mouse = true, .joy = true, .boot = 2 };
    const char *a = NULL, *b = NULL, *c = NULL, *cimg = NULL;
    int i = 1;
    for (; i < argc && argv[i][0] == '-'; i++) {
        const char *o = argv[i];
        if (!strcmp(o, "-c")) c = argv[++i];
        else if (!strcmp(o, "-C")) cimg = argv[++i];
        else if (!strcmp(o, "-a")) a = argv[++i];
        else if (!strcmp(o, "-b")) b = argv[++i];
        else if (!strcmp(o, "-A")) cfg.boot = 0;
        else if (!strcmp(o, "-n")) cfg.adlib = cfg.sb = false;
        else if (!strcmp(o, "-S")) use_snap = true;
        else if (!strcmp(o, "-D")) use_defer = true;
        else if (!strcmp(o, "-P")) {
            use_prof = xt_prof_on = true;
            xt_prof_ops = getenv("XT_PROF_OPS") != NULL;
        }
        else if (!strcmp(o, "-k")) cfg.khz = (uint32_t)atoi(argv[++i]);
        else if (!strcmp(o, "-x")) cfg.ext_kb = atoi(argv[++i]);
        else if (!strcmp(o, "-w")) {
            wav = fopen(argv[++i], "wb");
            if (wav) fseek(wav, 44, SEEK_SET);
        } else if (!strcmp(o, "-p")) cfg.cpu = !strcmp(argv[++i], "286") ? XT_CPU_286 : XT_CPU_8088;
        else if (!strcmp(o, "-v")) {
            const char *v = argv[++i];
            cfg.video = !strcmp(v, "cga") ? XT_VID_CGA : !strcmp(v, "ega") ? XT_VID_EGA : !strcmp(v, "hgc") ? XT_VID_HGC : XT_VID_VGA;
        }
    }
    bool fast = cfg.khz == 0;
    if (fast) cfg.khz = 400000;
    if (!xt_init(m, &cfg)) {
        fprintf(stderr, "no memory\n");
        return 1;
    }
    if (a) m->disk[0] = xt_disk_open(a, true);
    if (b) m->disk[1] = xt_disk_open(b, true);
    if (c) m->disk[2] = xt_disk_folder(c, 512);
    if (cimg) m->disk[c ? 3 : 2] = xt_disk_open(cimg, false);
    if (use_defer) xt_sound_defer(m);
    xt_reset(m);
    snap.bmem = calloc(1, 0x10000);
    snap.vram = calloc(1, 0x40000);
    for (; i < argc; i++) {
        const char *s = argv[i];
        if (s[0] == '@') {                      /* @fifo: commands a line at a time, the machine kept */
            FILE *in = fopen(s + 1, "r");
            char line[1024];
            while (in && fgets(line, sizeof line, in)) {
                line[strcspn(line, "\r\n")] = 0;
                if (!strcmp(line, "exit")) break;
                if (line[0]) command(m, line);
                printf("@done %s\n", line);
                fflush(stdout);
            }
            if (in) fclose(in);
            continue;
        }
        command(m, s);
    }
    wav_close();
    xt_free(m);
    return 0;
}
