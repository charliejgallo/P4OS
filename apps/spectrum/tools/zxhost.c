/*
 * P4OS - ZX Spectrum: the machine on the Mac, without the app.
 *
 * To test the emulation where it is quick to look: it builds main/zx_*.c
 * as they are, loads a tape, snapshot or disk, types LOAD "" itself (or
 * what -type says), runs a number of frames as fast as the Mac can, and
 * writes the last picture as a PNG-ready PPM and the sound as a WAV.
 *
 *   cc -O2 -I main -o zxhost tools/zxhost.c main/zx_z80.c main/zx_mach.c \
 *      main/zx_ay.c main/zx_tape.c main/zx_snap.c main/zx_type.c main/zx_fdc.c
 *   ./zxhost -m 48 -roms roms -f 3000 -ppm out.ppm z80full.tap
 *
 * The test suites run this way: Patrik Rak's z80test (z80full.tap,
 * z80memptr.tap, z80ccf.tap: each instruction against a real Spectrum's
 * Zilog Z80) prints its results on the Spectrum's screen.
 *
 *   -m 48|128|plus2|plus2a|plus3   the model (by default the file's, or 48)
 *   -f N        frames to run (50 a second)
 *   -slow       the tape at its speed (no fast load), heard in the WAV
 *   -type S     keys to press after the boot instead of LOAD "": letters,
 *               digits, '_' SPACE, '^' ENTER, '<' CAPS SHIFT, '>' SYMBOL SHIFT
 *               (a shift and the next key together), '|' a second's wait
 *   -ppm F, -wav F   the last picture, the sound
 *   -every N    also writes the picture every N frames (F with the number)
 *   -enter N    taps ENTER every N frames (to answer "scroll?")
 */
#include "zx_mach.h"
#include "zx_tape.h"
#include "zx_snap.h"
#include "zx_type.h"
#include "zx_fdc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

static const uint32_t PAL[16] = {
    0x000000, 0x0000D7, 0xD70000, 0xD700D7, 0x00D700, 0x00D7D7, 0xD7D700, 0xD7D7D7,
    0x000000, 0x0000FF, 0xFF0000, 0xFF00FF, 0x00FF00, 0x00FFFF, 0xFFFF00, 0xFFFFFF,
};

static uint8_t *slurp(const char *p, size_t *n)
{
    FILE *f = fopen(p, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long l = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc((size_t)l + 1);
    if (fread(b, 1, (size_t)l, f) != (size_t)l) {
        fclose(f);
        free(b);
        return NULL;
    }
    fclose(f);
    *n = (size_t)l;
    return b;
}

static void ppm(const zx_mach_t *m, const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", ZX_FB_W, ZX_FB_H);
    for (int i = 0; i < ZX_FB_W * ZX_FB_H; i++) {
        uint32_t c = PAL[m->fb[i] & 15];
        uint8_t px[3] = { (uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c };
        fwrite(px, 1, 3, f);
    }
    fclose(f);
}

static uint8_t key_of(char ch)
{
    static const char *ROWS[8] = { "<zxcv", "asdfg", "qwert", "12345", "09876", "poiuy", "^lkjh", "_>mnb" };
    for (int r = 0; r < 8; r++)
        for (int b = 0; b < 5; b++)
            if (ROWS[r][b] == ch) return ZX_KEY(r, b);
    return ZXK_NONE;
}

static int model_of(const char *s)
{
    if (!strcmp(s, "48")) return ZX_48K;
    if (!strcmp(s, "128")) return ZX_128K;
    if (!strcasecmp(s, "plus2")) return ZX_PLUS2;
    if (!strcasecmp(s, "plus2a")) return ZX_PLUS2A;
    if (!strcasecmp(s, "plus3")) return ZX_PLUS3;
    return -1;
}

int main(int argc, char **argv)
{
    int model = -1, frames = 500, every = 0, enter = 0;
    const char *roms = "roms", *file = NULL, *out = NULL, *wav = NULL, *type = NULL;
    bool slow = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-m") && i + 1 < argc) model = model_of(argv[++i]);
        else if (!strcmp(argv[i], "-f") && i + 1 < argc) frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-roms") && i + 1 < argc) roms = argv[++i];
        else if (!strcmp(argv[i], "-ppm") && i + 1 < argc) out = argv[++i];
        else if (!strcmp(argv[i], "-wav") && i + 1 < argc) wav = argv[++i];
        else if (!strcmp(argv[i], "-type") && i + 1 < argc) type = argv[++i];
        else if (!strcmp(argv[i], "-every") && i + 1 < argc) every = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-enter") && i + 1 < argc) enter = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-slow")) slow = true;
        else file = argv[i];
    }

    uint8_t *data = NULL;
    size_t len = 0;
    const char *ext = file ? strrchr(file, '.') : NULL;
    if (file && !(data = slurp(file, &len))) {
        fprintf(stderr, "cannot read %s\n", file);
        return 1;
    }
    bool is_tap = ext && !strcasecmp(ext, ".tap"), is_tzx = ext && !strcasecmp(ext, ".tzx");
    bool is_z80 = ext && !strcasecmp(ext, ".z80"), is_sna = ext && !strcasecmp(ext, ".sna");
    bool is_dsk = ext && !strcasecmp(ext, ".dsk");
    if (model < 0) {
        if (is_z80 || is_sna) model = zx_snap_model(data, len, is_sna);
        else if (is_dsk) model = ZX_PLUS3;
        if (model < 0) model = ZX_48K;
    }

    static const char *const NAMES[ZX_MODEL_N][4] = {
        { "48.rom" }, { "128-0.rom", "128-1.rom" }, { "plus2-0.rom", "plus2-1.rom" },
        { "plus3-0.rom", "plus3-1.rom", "plus3-2.rom", "plus3-3.rom" },
        { "plus3-0.rom", "plus3-1.rom", "plus3-2.rom", "plus3-3.rom" },
    };
    const uint8_t *rom[4] = { 0 };
    for (int i = 0; i < zx_rom_banks((zx_model_t)model); i++) {
        char p[512];
        snprintf(p, sizeof p, "%s/%s", roms, NAMES[model][i]);
        size_t n;
        rom[i] = slurp(p, &n);
        if (!rom[i] || n != 16384) {
            fprintf(stderr, "ROM %s missing\n", p);
            return 1;
        }
    }

    static zx_mach_t mach;
    zx_mach_t *m = &mach;
    if (!zx_mach_alloc(m)) return 1;
    zx_fdc_t *fdc = NULL;
    if (model == ZX_PLUS3) {
        fdc = zx_fdc_new();
        m->fdc = fdc;
    }
    zx_mach_setup(m, (zx_model_t)model, rom);
    m->fast_load = !slow;
    m->tape_sound = slow;

    zx_typer_t ty;
    memset(&ty, 0, sizeof ty);
    if (is_tap || is_tzx) {
        m->tape = zx_tape_load(data, len, is_tzx);
        if (!m->tape) {
            fprintf(stderr, "not a tape\n");
            return 1;
        }
        zx_type_load(&ty, (zx_model_t)model);
    } else if (is_z80 || is_sna) {
        if (!zx_snap_load(m, data, len, is_sna)) {
            fprintf(stderr, "snapshot refused\n");
            return 1;
        }
    } else if (is_dsk) {
        if (!zx_fdc_insert(fdc, data, len)) {
            fprintf(stderr, "not a disk\n");
            return 1;
        }
        zx_type_load(&ty, (zx_model_t)model);
    }
    if (type) {
        uint16_t seq[ZX_TYPE_MAX];
        int n = 0;
        for (const char *s = type; *s && n < ZX_TYPE_MAX; s++) {
            if (*s == '|') {
                seq[n++] = ZX_TYPE_WAIT;
            } else if ((*s == '<' || *s == '>') && s[1]) {
                seq[n++] = ZX_TYPE2(key_of(s[1]), key_of(*s));
                s++;
            } else {
                seq[n++] = ZX_TYPE1(key_of(*s));
            }
        }
        zx_type_start(&ty, seq, n, model == ZX_48K ? 110 : 75);
    }

    FILE *wf = NULL;
    if (wav) {
        wf = fopen(wav, "wb");
        if (wf) fwrite("RIFF\0\0\0\0WAVEfmt \x10\0\0\0\x01\0\x01\0\x80\xbb\0\0\0\x77\x01\0\x02\0\x10\0data\0\0\0\0", 1, 44, wf);
    }
    clock_t c0 = clock();
    uint32_t samples = 0;
    for (int f = 0; f < frames; f++) {
        zx_type_frame(&ty, m);
        if (enter && !ty.active) zx_key(m, ZXK_ENTER, f % enter < 3);
        zx_mach_frame(m);
        if (wf) {
            fwrite(m->pcm, 2, (size_t)m->pcm_n, wf);
            samples += (uint32_t)m->pcm_n;
        }
        if (every && out && f % every == every - 1) {
            char p[512];
            snprintf(p, sizeof p, "%s.%05d.ppm", out, f + 1);
            ppm(m, p);
        }
    }
    double secs = (double)(clock() - c0) / CLOCKS_PER_SEC;
    printf("%s: %d frames in %.2f s (%.0f frames/s, %.0fx real time), %u traps, PC %04X, tape block %d/%d%s\n",
           zx_model_name((zx_model_t)model), frames, secs, frames / secs, frames / secs / 50.0, m->traps,
           m->cpu.pc.w, zx_tape_block(m->tape), zx_tape_blocks(m->tape), zx_tape_playing(m->tape) ? " playing" : "");
    if (out) ppm(m, out);
    if (fdc && zx_fdc_dirty(fdc) && out) {
        char p[512];
        snprintf(p, sizeof p, "%s.dsk", out);
        size_t n;
        const uint8_t *img = zx_fdc_image(fdc, &n);
        FILE *df = fopen(p, "wb");
        if (df) {
            fwrite(img, 1, n, df);
            fclose(df);
            printf("the disk was written to: %s\n", p);
        }
    }
    if (wf) {
        uint32_t bytes = samples * 2, riff = bytes + 36;
        fseek(wf, 4, SEEK_SET);
        fwrite(&riff, 4, 1, wf);
        fseek(wf, 40, SEEK_SET);
        fwrite(&bytes, 4, 1, wf);
        fclose(wf);
    }
    return 0;
}
