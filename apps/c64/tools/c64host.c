/*
 * P4OS - Commodore 64: the machine on the Mac, to test and to measure it.
 *
 *   cc -O2 -I apps/c64/main -o c64host apps/c64/tools/c64host.c apps/c64/main/c64_*.c
 *   ./c64host -r <rom dir> [-d disk.d64 | -p prog.prg | -c cart.crt | -T tape.tap | -6 tape.t64]
 *             [-a] [-x] [-n] [-8] [-f frames] [-k "TEXT"] [-o shot.png] [-w sound.wav]
 *             [-s every:prefix] [-j port:frame:bits]...
 *
 * The ROM directory holds kernal, basic, chargen and (for -x) 1541, under
 * those names or VICE's (kernal, basic, chargen, dos1541). -a autostarts
 * the medium, -x uses the exact drive, -n is NTSC, -8 the 8580 SID, -k types
 * text once BASIC is up ("\n" is RETURN). It prints the time per frame.
 */
#include "c64.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const uint32_t PEPTO[16] = {
    0x000000, 0xFFFFFF, 0x68372B, 0x70A4B2, 0x6F3D86, 0x588D43, 0x352879, 0xB8C76F,
    0x6F4F25, 0x433900, 0x9A6759, 0x444444, 0x6C6C6C, 0x9AD284, 0x6C5EB5, 0x959595,
};

static const uint32_t RGBI[16] = {
    0x000000, 0x555555, 0x0000AA, 0x5555FF, 0x00AA00, 0x55FF55, 0x00AAAA, 0x55FFFF,
    0xAA0000, 0xFF5555, 0xAA00AA, 0xFF55FF, 0xAA5500, 0xFFFF55, 0xAAAAAA, 0xFFFFFF,
};

/* Typing through the keyboard matrix (for what does not read the KERNAL's
 * buffer, as CP/M): a key every 6 frames, held 3. */
static int key_of(char c, bool *shift)
{
    static const char *const L = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    static const uint8_t LK[26] = { C64K_A, C64K_B, C64K_C, C64K_D, C64K_E, C64K_F, C64K_G, C64K_H, C64K_I, C64K_J,
                                    C64K_K, C64K_L, C64K_M, C64K_N, C64K_O, C64K_P, C64K_Q, C64K_R, C64K_S, C64K_T,
                                    C64K_U, C64K_V, C64K_W, C64K_X, C64K_Y, C64K_Z };
    static const uint8_t DK[10] = { C64K_0, C64K_1, C64K_2, C64K_3, C64K_4, C64K_5, C64K_6, C64K_7, C64K_8, C64K_9 };
    *shift = false;
    if (c >= 'a' && c <= 'z') c = (char)(c - 32);
    const char *p = strchr(L, c);
    if (c && p) return LK[p - L];
    if (c >= '0' && c <= '9') return DK[c - '0'];
    switch (c) {
    case ' ': case '_': return C64K_SPACE;
    case '\n': return C64K_RETURN;
    case ':': return C64K_COLON;
    case '.': return C64K_PERIOD;
    case ',': return C64K_COMMA;
    case '*': return C64K_ASTERISK;
    case '"': *shift = true; return C64K_2;
    case '$': *shift = true; return C64K_4;
    case '#': return C64K_RUNSTOP;          /* for the tests */
    default: return -1;
    }
}

static uint8_t *slurp(const char *path, uint32_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc(n ? (size_t)n : 1);
    if (fread(b, 1, (size_t)n, f) != (size_t)n) n = 0;
    fclose(f);
    *len = (uint32_t)n;
    return b;
}

static uint8_t *rom(const char *dir, const char *a, const char *b, uint32_t want)
{
    char p[1024];
    uint32_t len = 0;
    snprintf(p, sizeof p, "%s/%s", dir, a);
    uint8_t *d = slurp(p, &len);
    if (!d && b) {
        snprintf(p, sizeof p, "%s/%s", dir, b);
        d = slurp(p, &len);
    }
    if (d && len != want) {
        free(d);
        return NULL;
    }
    return d;
}

/* ---- a PNG without zlib: stored deflate blocks ---- */
static uint32_t crc_tab[256];
static uint32_t crc(uint32_t c, const uint8_t *b, size_t n)
{
    if (!crc_tab[1])
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t v = i;
            for (int k = 0; k < 8; k++) v = v & 1 ? 0xEDB88320 ^ (v >> 1) : v >> 1;
            crc_tab[i] = v;
        }
    c = ~c;
    while (n--) c = crc_tab[(c ^ *b++) & 0xFF] ^ (c >> 8);
    return ~c;
}
static void be32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static void chunk(FILE *f, const char *type, const uint8_t *d, uint32_t n)
{
    uint8_t h[8];
    be32(h, n);
    memcpy(h + 4, type, 4);
    fwrite(h, 1, 8, f);
    fwrite(d, 1, n, f);
    uint32_t c = crc(0, h + 4, 4);
    c = crc(c, d, n);
    be32(h, c);
    fwrite(h, 1, 4, f);
}
static void png_px(const char *path, const uint8_t *px, int w, int h, const uint32_t *pal);

static void png(const char *path, const c64_t *m)
{
    png_px(path, m->fb, C64_FB_W, m->fb_h, PEPTO);
}

static void png_px(const char *path, const uint8_t *px, int w, int h, const uint32_t *pal)
{
    size_t raw_n = (size_t)h * (1 + w * 3);
    uint8_t *raw = malloc(raw_n);
    for (int y = 0; y < h; y++) {
        uint8_t *r = raw + y * (1 + w * 3);
        r[0] = 0;
        for (int x = 0; x < w; x++) {
            uint32_t c = pal[px[y * w + x] & 15];
            r[1 + x * 3] = c >> 16;
            r[2 + x * 3] = c >> 8;
            r[3 + x * 3] = c;
        }
    }
    size_t blocks = (raw_n + 65534) / 65535;
    uint8_t *z = malloc(raw_n + blocks * 5 + 6);
    size_t zn = 0;
    z[zn++] = 0x78;
    z[zn++] = 0x01;
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < raw_n; i++) {
        a = (a + raw[i]) % 65521;
        b = (b + a) % 65521;
    }
    for (size_t off = 0; off < raw_n; off += 65535) {
        size_t n = raw_n - off > 65535 ? 65535 : raw_n - off;
        z[zn++] = off + n >= raw_n;
        z[zn++] = n & 0xFF;
        z[zn++] = n >> 8;
        z[zn++] = ~n & 0xFF;
        z[zn++] = (~n >> 8) & 0xFF;
        memcpy(z + zn, raw + off, n);
        zn += n;
    }
    be32(z + zn, (b << 16) | a);
    zn += 4;
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    uint8_t ih[13];
    be32(ih, w);
    be32(ih + 4, h);
    ih[8] = 8;
    ih[9] = 2;
    ih[10] = ih[11] = ih[12] = 0;
    chunk(f, "IHDR", ih, 13);
    chunk(f, "IDAT", z, (uint32_t)zn);
    chunk(f, "IEND", NULL, 0);
    fclose(f);
    free(raw);
    free(z);
}

static void wav_header(FILE *f, uint32_t rate, uint32_t samples)
{
    uint8_t h[44];
    uint32_t bytes = samples * 2;
    memcpy(h, "RIFF", 4);
    uint32_t v = 36 + bytes;
    memcpy(h + 4, &v, 4);
    memcpy(h + 8, "WAVEfmt ", 8);
    v = 16;
    memcpy(h + 16, &v, 4);
    uint16_t s = 1;
    memcpy(h + 20, &s, 2);
    memcpy(h + 22, &s, 2);
    memcpy(h + 24, &rate, 4);
    v = rate * 2;
    memcpy(h + 28, &v, 4);
    s = 2;
    memcpy(h + 32, &s, 2);
    s = 16;
    memcpy(h + 34, &s, 2);
    memcpy(h + 36, "data", 4);
    memcpy(h + 40, &bytes, 4);
    fseek(f, 0, SEEK_SET);
    fwrite(h, 1, 44, f);
}

static double now_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

int main(int argc, char **argv)
{
    const char *romdir128 = NULL, *vdcout = NULL;
    const char *romdir = NULL, *disk = NULL, *prg = NULL, *crt = NULL, *tap = NULL, *t64 = NULL;
    const char *out = NULL, *wav = NULL, *keys = NULL, *shots = NULL;
    const char *mkeys_l[8];
    int mkeys_from_l[8], nmk = 0;
    const char *disk_out = NULL;
    int eighty = 0, mfrom = 0, defer = 0, sw_at[8], nsw = 0;
    double mtime = 0, ptime = 0;
    int frames = 300, ntsc = 0, sid8580 = 0, exact = 0, autostart = 0, every = 0;
    struct { int port, frame, bits, until; } joys[16];
    int njoy = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "-r") && v) romdir = argv[++i];
        else if (!strcmp(a, "-R") && v) romdir128 = argv[++i];
        else if (!strcmp(a, "-O") && v) vdcout = argv[++i];
        else if (!strcmp(a, "-d") && v) disk = argv[++i];
        else if (!strcmp(a, "-p") && v) prg = argv[++i];
        else if (!strcmp(a, "-c") && v) crt = argv[++i];
        else if (!strcmp(a, "-T") && v) tap = argv[++i];
        else if (!strcmp(a, "-6") && v) t64 = argv[++i];
        else if (!strcmp(a, "-o") && v) out = argv[++i];
        else if (!strcmp(a, "-w") && v) wav = argv[++i];
        else if (!strcmp(a, "-k") && v) keys = argv[++i];
        else if (!strcmp(a, "-K") && v && nmk < 8) {
            /* frame:text, several times */
            mkeys_from_l[nmk] = atoi(argv[++i]);
            const char *c = strchr(argv[i], ':');
            mkeys_l[nmk++] = c ? c + 1 : "";
        }
        else if (!strcmp(a, "-f") && v) frames = atoi(argv[++i]);
        else if (!strcmp(a, "-s") && v) {
            every = atoi(argv[++i]);
            const char *c = strchr(argv[i], ':');
            shots = c ? c + 1 : "shot";
        } else if (!strcmp(a, "-j") && v && njoy < 16) {
            /* port:frame:bits:frames */
            sscanf(argv[++i], "%d:%d:%d:%d", &joys[njoy].port, &joys[njoy].frame, &joys[njoy].bits,
                   &joys[njoy].until);
            njoy++;
        } else if (!strcmp(a, "-E")) eighty = 1;
        else if (!strcmp(a, "-m") && v) mfrom = atoi(argv[++i]);
        else if (!strcmp(a, "-D")) defer = 1;
        else if (!strcmp(a, "-W") && v) disk_out = argv[++i];
        else if (!strcmp(a, "-X") && v && nsw < 8) sw_at[nsw++] = atoi(argv[++i]);
        else if (!strcmp(a, "-n")) ntsc = 1;
        else if (!strcmp(a, "-8")) sid8580 = 1;
        else if (!strcmp(a, "-x")) exact = 1;
        else if (!strcmp(a, "-a")) autostart = 1;
        else {
            fprintf(stderr, "unknown argument %s\n", a);
            return 2;
        }
    }
    if (!romdir) {
        fprintf(stderr, "-r <rom dir> needed\n");
        return 2;
    }
    uint8_t *kernal = rom(romdir, "kernal", "kernal.rom", 8192);
    uint8_t *basic = rom(romdir, "basic", "basic.rom", 8192);
    uint8_t *chargen = rom(romdir, "chargen", "chargen.rom", 4096);
    uint8_t *d1541 = rom(romdir, "1541", "dos1541", 16384);
    if (!d1541) {
        char p[1024];
        snprintf(p, sizeof p, "%s/../DRIVES", romdir);
        d1541 = rom(p, "dos1541", NULL, 16384);
    }
    if (!kernal || !basic || !chargen) {
        fprintf(stderr, "missing ROMs in %s\n", romdir);
        return 1;
    }
    c64_t *m = malloc(sizeof *m);
    c64_init(m, basic, kernal, chargen, d1541, 44100);
    c64_set_model(m, ntsc ? C64_NTSC : C64_PAL, sid8580 ? C64_SID_8580 : C64_SID_6581);
    if (romdir128) {
        uint8_t *lo = rom(romdir128, "basiclo", NULL, 16384), *hi = rom(romdir128, "basichi", NULL, 16384);
        uint8_t *k = rom(romdir128, "kernal", NULL, 16384), *ch = rom(romdir128, "chargen", NULL, 8192);
        if (!c64_set_128_roms(m, lo, hi, k, ch)) {
            fprintf(stderr, "missing C128 ROMs in %s\n", romdir128);
            return 1;
        }
        c64_set_machine(m, true);
        if (eighty) {
            c64_key(m, C128K_4080, true);
            m->vic_hidden = true;
        }
    }
    if (exact && !c64_true_drive(m, true)) fprintf(stderr, "no 1541 ROM: fast drive\n");
    c64_reset(m);
    printf("traps %s, machine %zu bytes, state %zu bytes\n", m->traps ? "on" : "off", sizeof *m,
           c64_state_size());

    uint32_t len;
    uint8_t *d;
    char err[64] = "";
    if (disk && (d = slurp(disk, &len))) {
        if (!c64_attach_d64(m, d, len)) fprintf(stderr, "bad d64\n");
        else if (autostart) c64_autostart_disk(m);
        char names[144][17];
        int n = c64_d64_dir(m->disk, m->disk_len, names, 144);
        printf("disk: %d files, first \"%s\"\n", n, n ? names[0] : "");
    }
    if (crt && (d = slurp(crt, &len))) {
        if (!c64_attach_crt(m, d, len, err, sizeof err)) fprintf(stderr, "crt: %s\n", err);
        c64_reset(m);
    }
    if (tap && (d = slurp(tap, &len))) {
        if (!c64_attach_tap(m, d, len)) fprintf(stderr, "bad tap\n");
        else if (autostart) c64_autostart_tape(m);
    }
    if (t64 && (d = slurp(t64, &len))) {
        if (!c64_attach_t64(m, d, len)) fprintf(stderr, "bad t64\n");
        else if (autostart) c64_autostart_tape(m);
    }
    if (prg && (d = slurp(prg, &len))) {
        uint32_t off = 0;
        if (len > 26 && !memcmp(d, "C64File", 7)) off = 26;     /* .p00 */
        c64_load_prg(m, d + off, len - off, true);
    }
    if (keys) {
        char buf[96];
        int n = 0;
        for (const char *k = keys; *k && n < 95; k++) {
            if (k[0] == '\\' && k[1] == 'n') {
                buf[n++] = '\r';
                k++;
            } else {
                buf[n++] = *k;
            }
        }
        buf[n] = 0;
        c64_type(m, buf, 0);
    }

    FILE *wf = wav ? fopen(wav, "wb") : NULL;
    if (wf) fseek(wf, 44, SEEK_SET);
    uint32_t samples = 0;
    double t0 = now_s(), worst = 0;
    for (int f = 0; f < frames; f++) {
        for (int j = 0; j < njoy; j++) {
            if (f == joys[j].frame) c64_joy(m, joys[j].port, (uint8_t)joys[j].bits);
            if (f == joys[j].frame + joys[j].until) c64_joy(m, joys[j].port, 0);
        }
        const char *mkeys = NULL;
        int mkeys_from = 0;
        for (int q = 0; q < nmk; q++)
            if (f >= mkeys_from_l[q]) {
                mkeys = mkeys_l[q];
                mkeys_from = mkeys_from_l[q];
            }
        if (mkeys) {
            int k = (f - mkeys_from) / 6, ph = (f - mkeys_from) % 6;
            const char *t = mkeys;
            int n = 0, idx = 0;
            char ch = 0;
            for (int q = 0; t[q]; q++) {
                char c = t[q];
                if (c == '\\' && t[q + 1] == 'n') {
                    c = '\n';
                    q++;
                }
                if (n++ == k) {
                    ch = c;
                    idx = 1;
                    break;
                }
            }
            c64_keys_clear(m);
            if (idx && ph < 3) {
                bool sh;
                int key = key_of(ch, &sh);
                if (key >= 0) {
                    c64_key(m, key, true);
                    if (sh) c64_key(m, C64K_LSHIFT, true);
                }
            }
        }
        double a = now_s();
#ifdef C64_SIDLOG_MAX
        if (defer && !m->slog[0]) {
            static c64_sidw_t l0[C64_SIDLOG_MAX], l1[C64_SIDLOG_MAX];
            c64_sid_defer(m, l0, l1);
        }
#endif
        for (int q = 0; q < nsw; q++)
            if (f == sw_at[q] && m->c128_hw) {
                /* the app's 40/80 button */
                eighty = !eighty;
                c64_key(m, C128K_4080, eighty);
                m->vic_hidden = eighty;
                m->vdc.dirty = 1;
                if (m->c128 && !m->cpm) c64_type(m, "\x1b" "X", 0);
            }
        c64_run_frame(m);
#ifdef C64_SIDLOG_MAX
        if (defer) {
            /* as the app does it, but the sound of this frame at once */
            c64_sid_frame_end(m);
            double ps = now_s();
            c64_sid_play(m);
            if (f >= mfrom) ptime += now_s() - ps;
        }
#endif
        double dt = now_s() - a;
        if (dt > worst) worst = dt;
        if (f >= mfrom) mtime += dt;
        if (wf) {
            fwrite(m->audio, 2, (size_t)m->audio_n, wf);
            samples += (uint32_t)m->audio_n;
        }
        if (every && f % every == every - 1) {
            char p[256];
            snprintf(p, sizeof p, "%s%05d.png", shots, f + 1);
            png(p, m);
            if (m->c128_hw) {
                snprintf(p, sizeof p, "%s%05d_80.png", shots, f + 1);
                png_px(p, m->vdc_fb, C128_VDC_W, C128_VDC_H, RGBI);
                printf("frame %d: pc %04X z80 %s pc %04X mcr %02X cr %02X drive track %d\n", f + 1, m->cpu.pc,
                       m->z80_on ? "on " : "off", m->z80.pc, m->mmu[5], m->mmu[0], m->drv.halftrack / 2);
            }
        }
    }
    double el = now_s() - t0;
    if (disk_out && m->disk) {
        /* the disk as the machine left it */
        uint32_t dl;
        const uint8_t *dd = c64_disk_image(m, &dl);
        FILE *df = fopen(disk_out, "wb");
        if (df) {
            fwrite(dd, 1, dl, df);
            fclose(df);
        }
    }
    if (mfrom) printf("frames %d-%d: %.1f us a frame\n", mfrom, frames, mtime * 1e6 / (frames - mfrom));
    if (mfrom && defer) printf("of which the sound (the other core's): %.1f us\n", ptime * 1e6 / (frames - mfrom));
    printf("%d frames in %.3f s: %.1f us a frame (worst %.1f), %.1fx real time; pc %04X%s; drive pc %04X track %d\n",
           frames, el, el * 1e6 / frames, worst * 1e6, frames / el / c64_frame_hz(m), m->cpu.pc,
           m->cpu.jam ? " JAMMED" : "", m->drv.cpu.pc, m->drv.halftrack / 2);
    if (wf) {
        wav_header(wf, 44100, samples);
        fclose(wf);
    }
    if (getenv("C64_DBG")) {
        printf("port ddr %02X out %02X read %02X  d018 %02X d011 %02X dd00 %02X  mmu", m->port_ddr, m->port_out,
               m->ram[1], m->vic.reg[0x18], m->vic.reg[0x11], m->cia2.pra);
        for (int i = 0; i < 12; i++) printf(" %02X", m->mmu[i]);
        printf("\n  vdc");
        for (int i = 0; i < 38; i++) printf(" %02X", m->vdc.reg[i]);
        printf("\n  $1C01:");
        for (int i = 0; i < 48; i++) printf(" %02X", m->ram[0x1C01 + i]);
        printf("\n  screen $0400:");
        for (int i = 0; i < 16; i++) printf(" %02X", m->ram[0x400 + i]);
        printf("\n");
    }
    if (getenv("C64_DRV")) {
        printf("drive ram:");
        for (int i = 0; i < 0x30; i++) printf("%s%02X", i % 16 ? " " : "\n  ", m->drv.ram[i]);
        printf("\n  via2 pcr %02X prb %02X ddrb %02X ier %02X; via1 prb %02X ddrb %02X ier %02X ifr %02X\n",
               m->drv.via2.pcr, m->drv.via2.prb, m->drv.via2.ddrb, m->drv.via2.ier, m->drv.via1.prb,
               m->drv.via1.ddrb, m->drv.via1.ier, m->drv.via1.ifr);
    }
    if (out) png(out, m);
    if (vdcout) png_px(vdcout, m->vdc_fb, C128_VDC_W, C128_VDC_H, RGBI);
    return 0;
}
