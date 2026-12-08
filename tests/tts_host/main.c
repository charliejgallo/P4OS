/* PicoTTS on the Mac, with P4OS's copy (components/picotts) and the voices
 * loaded into memory as the board does: text in, a 16 kHz WAV out.
 *
 *   tests/tts_host/run.sh <dir with the voices> es-ES "Hola, soy la placa." out.wav
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <glob.h>
#include "picoapi.h"
#include "picoapid.h"
#include "esp_picorsrc.h"

static void *slurp(const char *pat, long *n)
{
    glob_t g;
    if (glob(pat, 0, NULL, &g) || !g.gl_pathc) { fprintf(stderr, "no %s\n", pat); exit(1); }
    FILE *f = fopen(g.gl_pathv[0], "rb");
    fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET);
    void *b = aligned_alloc(16, (*n + 15) & ~15L);
    fread(b, 1, *n, f); fclose(f); globfree(&g);
    return b;
}

int main(int argc, char **argv)
{
    if (argc < 5) { fprintf(stderr, "usage: dir lang text out.wav\n"); return 2; }
    char pat[512]; long n;
    snprintf(pat, sizeof pat, "%s/%s_ta.bin", argv[1], argv[2]); void *ta = slurp(pat, &n);
    snprintf(pat, sizeof pat, "%s/%s_*_sg.bin", argv[1], argv[2]); void *sg = slurp(pat, &n);
    size_t memsz = 1100000; void *mem = malloc(memsz);
    pico_System sys; pico_Resource rta, rsg; pico_Engine eng;
    int r = pico_initialize(mem, memsz, &sys); if (r) { printf("init %d\n", r); return 1; }
    if ((r = esp_pico_loadResource(sys, ta, &rta))) { printf("ta %d\n", r); return 1; }
    if ((r = esp_pico_loadResource(sys, sg, &rsg))) { printf("sg %d\n", r); return 1; }
    pico_Char ta_name[PICO_MAX_RESOURCE_NAME_SIZE], sg_name[PICO_MAX_RESOURCE_NAME_SIZE];
    pico_getResourceName(sys, rta, (char *)ta_name); pico_getResourceName(sys, rsg, (char *)sg_name);
    const pico_Char *voice = (const pico_Char *)"V";
    if ((r = pico_createVoiceDefinition(sys, voice)) || (r = pico_addResourceToVoiceDefinition(sys, voice, ta_name)) ||
        (r = pico_addResourceToVoiceDefinition(sys, voice, sg_name)) || (r = pico_newEngine(sys, voice, &eng))) {
        printf("voice %d\n", r); return 1;
    }
    FILE *o = fopen(argv[4], "wb"); unsigned char hdr[44] = {0}; fwrite(hdr, 1, 44, o);
    long samples = 0;
    const char *t = argv[3]; int len = strlen(t) + 1;   /* with its NUL: the end of the text */
    while (len > 0) {
        pico_Int16 done = 0;
        pico_putTextUtf8(eng, (const pico_Char *)t, len, &done);
        t += done; len -= done;
        int st;
        do {
            short buf[256]; pico_Int16 bytes = 0, type = 0;
            st = pico_getData(eng, buf, sizeof buf, &bytes, &type);
            if (bytes > 0) { fwrite(buf, 1, bytes, o); samples += bytes / 2; }
        } while (st == PICO_STEP_BUSY);
    }
    /* the header */
    long dl = samples * 2; int rate = 16000;
    memcpy(hdr, "RIFF", 4); *(int *)(hdr + 4) = 36 + dl; memcpy(hdr + 8, "WAVEfmt ", 8);
    *(int *)(hdr + 16) = 16; *(short *)(hdr + 20) = 1; *(short *)(hdr + 22) = 1; *(int *)(hdr + 24) = rate;
    *(int *)(hdr + 28) = rate * 2; *(short *)(hdr + 32) = 2; *(short *)(hdr + 34) = 16; memcpy(hdr + 36, "data", 4);
    *(int *)(hdr + 40) = dl; fseek(o, 0, SEEK_SET); fwrite(hdr, 1, 44, o); fclose(o);
    printf("%s: %.2f s of speech\n", argv[4], samples / 16000.0);
    return 0;
}
