/*
 * P4OS - TI-99/4A: what goes into the machine.
 *
 * The system ROMs are Texas Instruments' and do not come with the app:
 * the user puts them in the card's ti99/bios/, loose or in the zip files
 * MAME keeps them in (ti99_4a.zip, ti99_fdc.zip), under any of the names
 * the emulators use:
 *
 *   the console's ROM    994arom.bin (8K), or 994a_rom_hb.u610 and
 *                        994a_rom_lb.u611 (its high and low bytes)
 *   the console's GROMs  994agrom.bin (24K), or 994a_grom0.u500,
 *                        994a_grom1.u501 and 994a_grom2.u502
 *   the disk card's DSR  disk.bin (8K), or fdc_dsr.u26 and fdc_dsr.u27;
 *                        without it there are no disks
 *
 * Cartridges come as MAME's .rpk (a zip with a layout.xml that says the
 * board and which file goes in which socket) or as the .bin files the
 * other emulators use, a letter before the extension saying what each is:
 * C the CPU ROM at >6000 (more than 8K: banks), D its second bank, G the
 * GROMs from >6000, 3 or 9 a ROM whose banks are numbered backwards (the
 * 74LS379 boards), 8 forwards.
 */
#include "ti.h"

#include "aos_hal.h"
#include "aos_i18n.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define CART_MAX (2 * 1024 * 1024)

static bool ends_with(const char *s, const char *ext)
{
    size_t n = strlen(s), e = strlen(ext);
    return n > e && !strcasecmp(s + n - e, ext);
}

static uint8_t *read_file(const char *path, size_t *len, size_t max)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *p = n > 0 && (size_t)n <= max ? ti_psram((size_t)n + 1) : NULL;
    if (p && fread(p, 1, (size_t)n, f) != (size_t)n) {
        free(p);
        p = NULL;
    }
    fclose(f);
    if (p) *len = (size_t)n;
    return p;
}

/* ---------------------------------------------------------------------------
 * bios/
 * ------------------------------------------------------------------------ */

/* a file of bios/ by its name, loose or in one of its zips */
static uint8_t *bios_file(const char *name, size_t *len, bool look_only)
{
    char dir[TI_PATH_MAX];
    snprintf(dir, sizeof dir, "%s/bios", ti_root());
    DIR *d = opendir(dir);
    if (!d) return NULL;
    struct dirent *e;
    uint8_t *p = NULL;
    char zips[8][128];
    int nz = 0;
    static uint8_t found_mark;
    while (!p && (e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char path[TI_PATH_MAX];
        snprintf(path, sizeof path, "%.190s/%.120s", dir, e->d_name);
        if (!strcasecmp(e->d_name, name)) {
            if (look_only) p = &found_mark;
            else p = read_file(path, len, 256 * 1024);
        } else if (ends_with(e->d_name, ".zip") && nz < 8) {
            snprintf(zips[nz++], sizeof zips[0], "%.127s", e->d_name);
        }
    }
    closedir(d);
    for (int i = 0; i < nz && !p; i++) {
        char path[TI_PATH_MAX];
        snprintf(path, sizeof path, "%.190s/%.120s", dir, zips[i]);
        if (look_only) {
            ti_zent_t ents[24];
            int n = ti_zip_list(path, ents, 24);
            for (int k = 0; k < n && !p; k++) {
                const char *b = strrchr(ents[k].name, '/');
                if (!strcasecmp(b ? b + 1 : ents[k].name, name)) p = &found_mark;
            }
        } else {
            p = ti_zip_get(path, name, len);
        }
    }
    return p;
}

/* a ROM of 'size' bytes: whole, or in two halves (bytes interleaved, or one
 * after the other) */
static uint8_t *rom_of(const char *whole, const char *a, const char *b, size_t size, bool interleaved)
{
    size_t n = 0;
    uint8_t *p = bios_file(whole, &n, false);
    if (p && n >= size) return p;
    free(p);
    size_t na = 0, nb = 0;
    uint8_t *pa = bios_file(a, &na, false), *pb = pa ? bios_file(b, &nb, false) : NULL;
    uint8_t *out = NULL;
    if (pa && pb && na >= size / 2 && nb >= size / 2 && (out = ti_psram(size))) {
        for (size_t i = 0; i < size / 2; i++) {
            if (interleaved) {
                out[i * 2] = pa[i];
                out[i * 2 + 1] = pb[i];
            } else {
                out[i] = pa[i];
                out[size / 2 + i] = pb[i];
            }
        }
    }
    free(pa);
    free(pb);
    return out;
}

static uint8_t *grom_of(void)
{
    size_t n = 0;
    uint8_t *p = bios_file("994agrom.bin", &n, false);
    if (p && n >= TI_GROM_SIZE) return p;
    free(p);
    static const char *const G[3] = { "994a_grom0.u500", "994a_grom1.u501", "994a_grom2.u502" };
    uint8_t *out = ti_psram(TI_GROM_SIZE);
    if (!out) return NULL;
    memset(out, 0, TI_GROM_SIZE);
    for (int i = 0; i < 3; i++) {
        uint8_t *g = bios_file(G[i], &n, false);
        if (!g) {
            free(out);
            return NULL;
        }
        memcpy(out + 8192 * i, g, n > 8192 ? 8192 : n);
        free(g);
    }
    return out;
}

const char *ti_bios_load(ti_bios_t *b)
{
    memset(b, 0, sizeof *b);
    b->rom = rom_of("994arom.bin", "994a_rom_hb.u610", "994a_rom_lb.u611", TI_ROM_SIZE, true);
    b->grom = grom_of();
    b->dsr = rom_of("disk.bin", "fdc_dsr.u26", "fdc_dsr.u27", TI_DSR_SIZE, false);
    if (!b->rom && !b->grom) return _("Faltan la ROM y las GROM de la consola");
    if (!b->rom) return _("Falta la ROM de la consola");
    if (!b->grom) return _("Faltan las GROM de la consola");
    return NULL;
}

void ti_bios_free(ti_bios_t *b)
{
    free(b->rom);
    free(b->grom);
    free(b->dsr);
    memset(b, 0, sizeof *b);
}

bool ti_bios_present(bool *disk)
{
    size_t n;
    bool rom = bios_file("994arom.bin", &n, true) || bios_file("994a_rom_hb.u610", &n, true);
    bool grom = bios_file("994agrom.bin", &n, true) || bios_file("994a_grom0.u500", &n, true);
    if (disk) *disk = bios_file("disk.bin", &n, true) || bios_file("fdc_dsr.u26", &n, true);
    return rom && grom;
}

/* ---------------------------------------------------------------------------
 * Cartridges
 * ------------------------------------------------------------------------ */

typedef struct {
    uint8_t *c, *d, *g, *inv, *fwd;     /* the files by kind */
    size_t   nc, nd, ng, ninv, nfwd;
    bool     minimem;
} parts_t;

static void parts_free(parts_t *p)
{
    free(p->c);
    free(p->d);
    free(p->g);
    free(p->inv);
    free(p->fwd);
    memset(p, 0, sizeof *p);
}

/* the kind letter of a .bin: C D G 3 8 9 (one without a letter is a C) */
static char letter(const char *name)
{
    size_t l = strlen(name);
    if (l < 5) return 'C';
    char c = name[l - 5];
    if (c >= 'a' && c <= 'z') c = (char)(c - 32);
    return strchr("CDG389", c) ? c : 'C';
}

static void take(parts_t *p, char kind, uint8_t *b, size_t n)
{
    uint8_t **slot;
    size_t *len;
    switch (kind) {
    case 'D': slot = &p->d; len = &p->nd; break;
    case 'G': slot = &p->g; len = &p->ng; break;
    case '3':
    case '9': slot = &p->inv; len = &p->ninv; break;
    case '8': slot = &p->fwd; len = &p->nfwd; break;
    default: slot = &p->c; len = &p->nc; break;
    }
    free(*slot);
    *slot = b;
    *len = n;
}

/* an attribute's value inside a tag: name="value" */
static bool attr(const char *tag, const char *end, const char *name, char *out, size_t n)
{
    size_t nl = strlen(name);
    for (const char *p = tag; p + nl + 2 < end; p++) {
        if (strncmp(p, name, nl) != 0 || p[nl] != '=' || (p[nl + 1] != '"' && p[nl + 1] != '\'')) continue;
        if (p > tag && p[-1] != ' ' && p[-1] != '\t' && p[-1] != '\n') continue;
        char q = p[nl + 1];
        const char *v = p + nl + 2, *ve = memchr(v, q, (size_t)(end - v));
        if (!ve) return false;
        size_t l = (size_t)(ve - v);
        if (l >= n) l = n - 1;
        memcpy(out, v, l);
        out[l] = 0;
        return true;
    }
    return false;
}

/* MAME's .rpk: layout.xml names the board (pcb type) and puts the ROM
 * files (resources) in its sockets */
static bool load_rpk(const char *path, parts_t *p, char *err, size_t errn)
{
    size_t xl = 0;
    char *xml = (char *)ti_zip_get(path, "layout.xml", &xl);
    if (!xml) {
        snprintf(err, errn, "%s", _("El cartucho no tiene layout.xml"));
        return false;
    }
    xml[xl] = 0;
    char pcb[32] = "standard";
    const char *t = strstr(xml, "<pcb");
    if (t) attr(t, strchr(t, '>') ? strchr(t, '>') : xml + xl, "type", pcb, sizeof pcb);
    bool inverted = !strcmp(pcb, "paged379i");
    p->minimem = !strcmp(pcb, "minimem");
    if (strcmp(pcb, "standard") && strcmp(pcb, "paged") && strcmp(pcb, "paged379i") && strcmp(pcb, "paged378") &&
        strcmp(pcb, "paged377") && !p->minimem)
        aos_hal_log(TI_TAG, "cartridge board '%s': taken as a standard one", pcb);
    /* every socket: its resource's file */
    for (const char *s = strstr(xml, "<socket"); s; s = strstr(s + 1, "<socket")) {
        const char *se = strchr(s, '>');
        if (!se) break;
        char sid[32], uses[64], file[128] = "";
        if (!attr(s, se, "id", sid, sizeof sid) || !attr(s, se, "uses", uses, sizeof uses)) continue;
        for (const char *r = strstr(xml, "<rom"); r; r = strstr(r + 1, "<rom")) {
            const char *re = strchr(r, '>');
            char rid[64];
            if (re && attr(r, re, "id", rid, sizeof rid) && !strcmp(rid, uses)) {
                attr(r, re, "file", file, sizeof file);
                break;
            }
        }
        if (!file[0]) continue;
        size_t n = 0;
        uint8_t *b = ti_zip_get(path, file, &n);
        if (!b) continue;
        if (!strcmp(sid, "grom_socket")) take(p, 'G', b, n);
        else if (!strcmp(sid, "rom2_socket")) take(p, 'D', b, n);
        else if (!strcmp(sid, "rom_socket")) take(p, inverted ? '3' : strcmp(pcb, "standard") ? '8' : 'C', b, n);
        else free(b);
    }
    free(xml);
    return true;
}

static void load_zip_bins(const char *path, parts_t *p)
{
    ti_zent_t *ents = ti_psram(sizeof(ti_zent_t) * 64);
    if (!ents) return;
    int n = ti_zip_list(path, ents, 64);
    for (int i = 0; i < n; i++) {
        if (!ends_with(ents[i].name, ".bin") || ents[i].usize > CART_MAX) continue;
        uint8_t *b = ti_zip_read(path, &ents[i]);
        if (b) take(p, letter(ents[i].name), b, ents[i].usize);
    }
    free(ents);
}

/* the loose files of a set: the folder's .bin files named as the set */
static void load_bins(const char *base_path, parts_t *p)
{
    char dir[TI_PATH_MAX];
    snprintf(dir, sizeof dir, "%s", base_path);
    char *slash = strrchr(dir, '/');
    if (!slash) return;
    *slash = 0;
    const char *base = slash + 1;
    size_t bl = strlen(base);
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        size_t l = strlen(e->d_name);
        if (!ends_with(e->d_name, ".bin") || strncasecmp(e->d_name, base, bl) != 0) continue;
        if (l != bl + 4 && l != bl + 5) continue;               /* the base, maybe a letter, .bin */
        char f[TI_PATH_MAX];
        snprintf(f, sizeof f, "%.190s/%.120s", dir, e->d_name);
        size_t n = 0;
        uint8_t *b = read_file(f, &n, CART_MAX);
        if (b) take(p, l == bl + 4 ? 'C' : letter(e->d_name), b, n);
    }
    closedir(d);
}

/* banks of 8K, as many as a power of two needs */
static uint8_t *banked(const uint8_t *a, size_t na, const uint8_t *b, size_t nb, uint32_t *len)
{
    size_t total = na + nb, banks = 1;
    while (banks * 8192 < total) banks <<= 1;
    uint8_t *out = ti_psram(banks * 8192);
    if (!out) return NULL;
    memset(out, 0, banks * 8192);
    if (a) memcpy(out, a, na);
    if (b) memcpy(out + (na + 8191) / 8192 * 8192, b, nb);
    *len = (uint32_t)(banks * 8192);
    return out;
}

bool ti_media_cart(ti_mach_t *m, const ti_game_t *g, char *err, size_t errn)
{
    parts_t p = { 0 };
    if (g->form == TI_F_RPK) {
        if (!load_rpk(g->path, &p, err, errn)) return false;
    } else if (g->form == TI_F_ZIPBINS) {
        load_zip_bins(g->path, &p);
    } else {
        load_bins(g->path, &p);
    }
    uint8_t *rom = NULL, *grom = NULL;
    uint32_t rom_len = 0, grom_len = 0;
    bool inverted = false;
    if (p.inv) {
        rom = banked(p.inv, p.ninv, NULL, 0, &rom_len);
        inverted = true;
    } else if (p.fwd) {
        rom = banked(p.fwd, p.nfwd, NULL, 0, &rom_len);
    } else if (p.c || p.d) {
        rom = p.minimem ? banked(p.c, p.nc > 4096 ? 4096 : p.nc, NULL, 0, &rom_len)
                        : banked(p.c, p.nc, p.d, p.nd, &rom_len);
    }
    if (p.g && (grom = ti_psram(p.ng))) {
        memcpy(grom, p.g, p.ng);
        grom_len = (uint32_t)p.ng;
    }
    bool minimem = p.minimem;
    parts_free(&p);
    if (!rom && !grom) {
        snprintf(err, errn, "%s", _("El cartucho no tiene ROM ni GROM"));
        return false;
    }
    if (!ti_cart_insert(m, rom, rom_len, inverted, grom, grom_len, minimem)) {
        snprintf(err, errn, "%s", _("Falta memoria"));
        return false;
    }
    aos_hal_log(TI_TAG, "cartridge %s: ROM %u K (%u banks%s), GROM %u K%s", g->title, (unsigned)(rom_len / 1024),
                (unsigned)m->cart.banks, inverted ? ", backwards" : "", (unsigned)(grom_len / 1024),
                m->cart.type == TI_CART_MINIMEM ? ", MiniMemory" : "");
    return true;
}

/* ---------------------------------------------------------------------------
 * Disks
 * ------------------------------------------------------------------------ */

/* in a buffer a double-sided disk fits in, as the controller wants it
 * (formatting a single-sided disk's second side makes it one) */
uint8_t *ti_media_disk(const ti_game_t *g, size_t *len)
{
    char p[TI_PATH_MAX];
    ti_save_path(g->key, "dsk", p, sizeof p);
    uint8_t *b = read_file(p, len, 400 * 1024);
    if (!b && g->inner[0]) b = ti_zip_get(g->path, g->inner, len);
    if (!b) b = read_file(g->path, len, 400 * 1024);
    if (!b || *len >= TI_DSK_CAP) return b;
    uint8_t *w = ti_psram(TI_DSK_CAP);
    if (w) memcpy(w, b, *len);
    free(b);
    return w;
}
