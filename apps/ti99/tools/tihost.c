/*
 * P4OS - TI-99/4A: the machine on the Mac, without the app.
 *
 * To test the emulation where it is quick to look: it builds main/ti_*.c
 * as they are, takes the system ROMs from a folder, a cartridge and
 * disks, types what it is told, runs a number of frames as fast as the
 * Mac can, and writes the last picture as a PPM and the sound as a WAV.
 *
 *   cc -O2 -I main -o tihost tools/tihost.c main/ti_cpu.c main/ti_mach.c \
 *      main/ti_vdp.c main/ti_snd.c main/ti_fdc.c main/ti_state.c main/ti_type.c
 *   ./tihost -bios <dir> -f 600 -type "\x01 1" -ppm out.ppm
 *
 *   -bios D        994arom.bin, 994agrom.bin and disk.bin (the disk card's
 *                  DSR, optional) in D
 *   -cart F        a cartridge's CPU ROM (C), padded to a power of two
 *   -inv           its banks numbered backwards
 *   -grom F        a cartridge's GROM (G), from GROM >6000
 *   -dsk1/2/3 F    disks (.dsk); -out1 F writes DSK1 back if it changed;
 *                  -blank1 a blank, formatted disk in DSK1
 *   -f N           frames to run (60 a second)
 *   -type S        keys to press (C escapes: \n ENTER, \x01 a second)
 *   -ppm F, -wav F the last picture, the sound
 *   -every N       also the picture every N frames (F with the number)
 *   -state F       saves the state at the end and loads it back into a
 *                  second machine, which runs 60 more frames (a check)
 */
#include "ti_mach.h"
#include "ti_type.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const uint32_t PAL[16] = {
    0x000000, 0x000000, 0x21C842, 0x5EDC78, 0x5455ED, 0x7D76FC, 0xD4524D, 0x42EBF5,
    0xFC5554, 0xFF7978, 0xD4C154, 0xE6CE80, 0x21B03B, 0xC95BBA, 0xCCCCCC, 0xFFFFFF,
};

static uint8_t *slurp(const char *p, size_t *n, size_t pad_to)
{
    FILE *f = fopen(p, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long l = ftell(f);
    fseek(f, 0, SEEK_SET);
    size_t cap = (size_t)l > pad_to ? (size_t)l : pad_to;
    uint8_t *b = calloc(1, cap + 1);
    if (fread(b, 1, (size_t)l, f) != (size_t)l) {
        fclose(f);
        free(b);
        return NULL;
    }
    fclose(f);
    *n = (size_t)l;
    return b;
}

static void ppm(const ti_mach_t *m, const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", TI_FB_W, TI_FB_H);
    for (int i = 0; i < TI_FB_W * TI_FB_H; i++) {
        uint32_t c = PAL[m->fb[i] & 15];
        uint8_t px[3] = { (uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c };
        fwrite(px, 1, 3, f);
    }
    fclose(f);
}

static void wav_header(FILE *f, uint32_t samples)
{
    uint32_t bytes = samples * 2;
    uint8_t h[44] = { 'R', 'I', 'F', 'F' };
    uint32_t v = 36 + bytes;
    memcpy(h + 4, &v, 4);
    memcpy(h + 8, "WAVEfmt ", 8);
    v = 16;
    memcpy(h + 16, &v, 4);
    uint16_t s = 1;
    memcpy(h + 20, &s, 2);
    memcpy(h + 22, &s, 2);
    v = TI_AUDIO_RATE;
    memcpy(h + 24, &v, 4);
    v = TI_AUDIO_RATE * 2;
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

/* C escapes in -type: \n and \xNN */
static void unescape(const char *in, char *out, size_t n)
{
    size_t j = 0;
    for (size_t i = 0; in[i] && j + 1 < n; i++) {
        if (in[i] == '\\' && in[i + 1] == 'n') {
            out[j++] = '\n';
            i++;
        } else if (in[i] == '\\' && in[i + 1] == 'x' && in[i + 2] && in[i + 3]) {
            char h[3] = { in[i + 2], in[i + 3], 0 };
            out[j++] = (char)strtol(h, NULL, 16);
            i += 3;
        } else {
            out[j++] = in[i];
        }
    }
    out[j] = 0;
}

int main(int argc, char **argv)
{
    const char *bios = ".", *cart = NULL, *grom = NULL, *dsk[3] = { 0 }, *out1 = NULL;
    const char *type = NULL, *ppm_path = NULL, *wav_path = NULL, *state_path = NULL;
    int frames = 300, every = 0;
    bool inv = false, blank1 = false;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "-bios") && v) bios = v, i++;
        else if (!strcmp(a, "-cart") && v) cart = v, i++;
        else if (!strcmp(a, "-grom") && v) grom = v, i++;
        else if (!strcmp(a, "-inv")) inv = true;
        else if (!strcmp(a, "-blank1")) blank1 = true;
        else if (!strncmp(a, "-dsk", 4) && v && a[4] >= '1' && a[4] <= '3') dsk[a[4] - '1'] = v, i++;
        else if (!strcmp(a, "-out1") && v) out1 = v, i++;
        else if (!strcmp(a, "-f") && v) frames = atoi(v), i++;
        else if (!strcmp(a, "-type") && v) type = v, i++;
        else if (!strcmp(a, "-ppm") && v) ppm_path = v, i++;
        else if (!strcmp(a, "-wav") && v) wav_path = v, i++;
        else if (!strcmp(a, "-every") && v) every = atoi(v), i++;
        else if (!strcmp(a, "-state") && v) state_path = v, i++;
        else {
            fprintf(stderr, "unknown option %s\n", a);
            return 2;
        }
    }
    char p[600];
    size_t n;
    snprintf(p, sizeof p, "%s/994arom.bin", bios);
    uint8_t *rom = slurp(p, &n, TI_ROM_SIZE);
    snprintf(p, sizeof p, "%s/994agrom.bin", bios);
    uint8_t *gr = slurp(p, &n, TI_GROM_SIZE);
    snprintf(p, sizeof p, "%s/disk.bin", bios);
    uint8_t *dsr = slurp(p, &n, TI_DSR_SIZE);
    if (!rom || !gr) {
        fprintf(stderr, "no 994arom.bin / 994agrom.bin in %s\n", bios);
        return 1;
    }
    static ti_mach_t m;
    uint8_t *fb = calloc(1, TI_FB_W * TI_FB_H);
    ti_mach_alloc(&m, fb);
    if (dsr) m.fdc = ti_fdc_new();
    ti_mach_setup(&m, rom, gr, dsr, true);
    for (int i = 0; i < 3; i++) {
        if (!dsk[i]) continue;
        uint8_t *d = slurp(dsk[i], &n, TI_DSK_CAP);
        if (!d || !m.fdc || !ti_fdc_insert(m.fdc, i, d, n)) fprintf(stderr, "DSK%d: not a disk: %s\n", i + 1, dsk[i]);
    }
    if (blank1 && m.fdc) {
        uint8_t *d = ti_fdc_blank("BLANCO", &n, malloc);
        ti_fdc_insert(m.fdc, 0, d, n);
    }
    if (cart || grom) {
        size_t cl = 0, gl = 0;
        uint8_t *c = NULL, *g = NULL;
        if (cart) {
            c = slurp(cart, &cl, 8192);
            size_t pw = 8192;
            while (pw < cl) pw <<= 1;
            uint8_t *cc = calloc(1, pw);
            memcpy(cc, c, cl);
            free(c);
            c = cc;
            cl = pw;
        }
        if (grom) g = slurp(grom, &gl, 0);
        ti_cart_insert(&m, c, (uint32_t)cl, inv, g, (uint32_t)gl, false);
        ti_mach_reset(&m);
    }
    ti_typer_t ty = { 0 };
    if (type) {
        char t[256];
        unescape(type, t, sizeof t);
        ti_type_start(&ty, t, 90);
    }
    FILE *wav = wav_path ? fopen(wav_path, "wb") : NULL;
    uint32_t samples = 0;
    if (wav) wav_header(wav, 0);

    clock_t t0 = clock();
    for (int f = 0; f < frames; f++) {
        memset(m.keys, 0, sizeof m.keys);
        ti_type_frame(&ty, &m);
        ti_mach_frame(&m);
        if (wav) {
            fwrite(m.pcm, 2, (size_t)m.pcm_n, wav);
            samples += (uint32_t)m.pcm_n;
        }
        if (every && ppm_path && (f + 1) % every == 0) {
            char q[600];
            snprintf(q, sizeof q, "%s.%05d.ppm", ppm_path, f + 1);
            ppm(&m, q);
        }
    }
    double secs = (double)(clock() - t0) / CLOCKS_PER_SEC;
    printf("%d frames in %.3f s: %.3f ms a frame (%.0fx real time); PC %04X WP %04X ST %04X\n", frames, secs,
           secs * 1000 / frames, frames / 59.94 / secs, m.cpu.pc, m.cpu.wp, m.cpu.st);
    printf("VDP regs %02X %02X %02X %02X %02X %02X %02X %02X status %02X | GROM %04X | 9901 mask %04X\n", m.vdp.reg[0],
           m.vdp.reg[1], m.vdp.reg[2], m.vdp.reg[3], m.vdp.reg[4], m.vdp.reg[5], m.vdp.reg[6], m.vdp.reg[7], m.vdp.status,
           m.gr.addr, m.t9901.mask);
    if (ppm_path) ppm(&m, ppm_path);
    if (wav) {
        wav_header(wav, samples);
        fclose(wav);
    }
    if (out1 && m.fdc && ti_fdc_dirty(m.fdc, 0)) {
        size_t l;
        const uint8_t *img = ti_fdc_image(m.fdc, 0, &l);
        FILE *o = fopen(out1, "wb");
        if (o) {
            fwrite(img, 1, l, o);
            fclose(o);
            printf("DSK1 written to %s\n", out1);
        }
    }
    if (state_path) {
        size_t sz = ti_state_size();
        uint8_t *st = malloc(sz);
        ti_state_save(&m, st);
        FILE *o = fopen(state_path, "wb");
        if (o) {
            fwrite(st, 1, sz, o);
            fclose(o);
        }
        static ti_mach_t m2;
        uint8_t *fb2 = calloc(1, TI_FB_W * TI_FB_H);
        ti_mach_alloc(&m2, fb2);
        ti_mach_setup(&m2, rom, gr, dsr, true);
        bool ok = ti_state_load(&m2, st, sz);
        for (int f = 0; f < 60; f++) ti_mach_frame(&m2);
        printf("state %zu bytes, loaded %s, PC %04X after 60 frames\n", sz, ok ? "ok" : "NOT", m2.cpu.pc);
        char q[600];
        snprintf(q, sizeof q, "%s.ppm", state_path);
        ppm(&m2, q);
    }
    return 0;
}
