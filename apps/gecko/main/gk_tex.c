/*
 * GECKO - the worlds from the pack (see gk_tex.h). P4OS: the watch made a
 * prototype's worlds in code when the pack was missing; here the pack is
 * required (the Store installs it with the app), so only the sky, the fog
 * and the haze of each world are written below.
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "gk_tex.h"
#include "gk_pak.h"

#include <stdio.h>

#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint32_t ramp[4][3];
    uint32_t sky_top, sky_hor, hill_far, hill_near;
    float    fog0, fog1, gfog0, gfog1;
} theme_def_t;

static const theme_def_t s_def[TH_N] = {
    [TH_JUNGLE] = {
        { { 0x231E14, 0x6E6450, 0xC4B898 }, { 0x1A2014, 0x56603E, 0xA0A878 },
          { 0x06180A, 0x285E24, 0x86BC4C }, { 0x183A10, 0x4C8C2A, 0xB8E070 } },
        0x2E6CB8, 0xB4D4C4, 0x7FA898, 0x4E7A5C, 24.0f, 92.0f, 16.0f, 110.0f },
    [TH_TEMPLE] = {
        { { 0x24222A, 0x726A78, 0xCCC4CE }, { 0x1A1820, 0x58506A, 0xA098B0 },
          { 0x030408, 0x141A30, 0x46567C }, { 0x3A1610, 0xAA5430, 0xF6BE80 } },
        0x160E2C, 0x86688E, 0x6A5478, 0x3E3050, 20.0f, 80.0f, 10.0f, 90.0f },
    [TH_DESERT] = {
        { { 0x46301C, 0xAA8456, 0xEED4A4 }, { 0x362414, 0x8E643C, 0xD4AA7C },
          { 0x553616, 0xC28C46, 0xF6D494 }, { 0x1C2C3C, 0x36749C, 0x9CDCEE } },
        0x2464B8, 0xECD6AE, 0xD0A878, 0xA87850, 28.0f, 100.0f, 20.0f, 120.0f },
    [TH_GLACIER] = {
        { { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 } },
        0x2C5EA8, 0xD4E4F0, 0xB8CCE0, 0x8AA4BC, 24.0f, 96.0f, 16.0f, 115.0f },
};

static uint32_t mix(uint32_t a, uint32_t b, int k)   /* k 0..256 */
{
    int ar = (int)(a >> 16) & 255, ag = (int)(a >> 8) & 255, ab = (int)a & 255;
    int br = (int)(b >> 16) & 255, bg = (int)(b >> 8) & 255, bb = (int)b & 255;
    return (uint32_t)(((ar + ((br - ar) * k >> 8)) << 16) | ((ag + ((bg - ag) * k >> 8)) << 8) | (ab + ((bb - ab) * k >> 8)));
}

/* the palette through the fog's steps, and darker for the walls going down */
static void make_pal_base(gk_theme_t *t, const theme_def_t *d, const uint32_t *base)
{
    static const int dark[GK_SHADES] = { 0, 70, 120, 160, 196 };
    for (int sh = 0; sh < GK_SHADES; sh++) {
        for (int f = 0; f < GK_FOG; f++) {
            int k = f * 256 / (GK_FOG - 1);
            for (int i = 0; i < 256; i++) {
                uint32_t c = mix(base[i], 0x000000, dark[sh]);
                c = mix(c, d->sky_hor, k);
                t->pal[(sh * GK_FOG + f) * 256 + i] = gk_hex(c);
            }
        }
    }
}

/* ---------------------------------------------------------------------------
 * The worlds from gecko.pak (tools/pack_assets.py)
 * ------------------------------------------------------------------------- */

static const char *const s_theme_key[TH_N] = { "jungle", "temple", "desert", "glacier" };

static void *load_named(const char *name, uint16_t *w, uint16_t *h, const gk_pak_entry_t **out)
{
    const gk_pak_entry_t *e = gk_pak_find(name);
    if (out) *out = e;
    if (!e) return NULL;
    if (w) *w = e->w;
    if (h) *h = e->h;
    return gk_pak_load(e);
}

/* a sprite entry (RGB565 little-endian + alpha) into mips, panel order */
static bool load_sprite_mip(gk_mip_t *m, const char *name)
{
    const gk_pak_entry_t *e;
    uint16_t w, h;
    uint8_t *raw = (uint8_t *)load_named(name, &w, &h, &e);
    if (!raw) return false;
    gk_sprite_t s;
    memset(&s, 0, sizeof s);
    s.px = (uint16_t *)gk_malloc((size_t)w * h * 2);
    s.a = (uint8_t *)gk_malloc((size_t)w * h);
    if (!s.px || !s.a) {
        free(s.px);
        free(s.a);
        free(raw);
        return false;
    }
    for (int i = 0; i < w * h; i++) {
        uint16_t c = (uint16_t)(raw[i * 3] | (raw[i * 3 + 1] << 8));
        s.px[i] = gk_swap(c);
        s.a[i] = raw[i * 3 + 2];
    }
    free(raw);
    s.w = (int16_t)w;
    s.h = (int16_t)h;
    s.ox = e->ax;
    s.oy = e->ay;
    bool ok = gk_mip_build(m, &s);
    m->ppm = (float)(e->extra ? e->extra : 64);
    return ok;
}

static bool tex_load(gk_theme_t *t, int th);

bool gk_tex_load(gk_theme_t *t, int th)
{
    if (tex_load(t, th)) return true;
    gk_tex_free(t);
    return false;
}

static bool tex_load(gk_theme_t *t, int th)
{
    memset(t, 0, sizeof *t);
    char nm[32];
    snprintf(nm, sizeof nm, "%s_pal", s_theme_key[th]);
    uint8_t *pal = (uint8_t *)load_named(nm, NULL, NULL, NULL);
    if (!pal) return false;
    memset(t, 0, sizeof *t);
    const theme_def_t *d = &s_def[th];
    t->sky_top = d->sky_top;
    t->sky_hor = d->sky_hor;
    t->hill_far = d->hill_far;
    t->hill_near = d->hill_near;
    t->fog0 = d->fog0;
    t->fog1 = d->fog1;
    /* P4OS: the taller frame sees further down onto the ground below; the
     * watch's fog ended in a flat band under the horizon */
    t->gfog0 = d->gfog0 * 1.5f;
    t->gfog1 = d->gfog1 * 1.9f;
    uint32_t base[256];
    for (int i = 0; i < 256; i++) base[i] = ((uint32_t)pal[i * 3] << 16) | ((uint32_t)pal[i * 3 + 1] << 8) | pal[i * 3 + 2];
    free(pal);
    t->pal = (uint16_t *)gk_malloc(GK_SHADES * GK_FOG * 256 * 2);
    if (!t->pal) return false;
    make_pal_base(t, d, base);
    static const char *const key[CL_N] = { NULL, "t1", "t2", "t3", "t4" };
    for (int c = 1; c < CL_N; c++) {
        for (int m = 0; m < GK_MIPS; m++) {
            snprintf(nm, sizeof nm, "%s_%s_%d", s_theme_key[th], key[c], m);
            if (!(t->tex[c][m] = (uint8_t *)load_named(nm, NULL, NULL, NULL))) return false;
        }
    }
    for (int m = 0; m < GK_MIPS; m++) {
        snprintf(nm, sizeof nm, "%s_face_%d", s_theme_key[th], m);
        if (!(t->face[m] = (uint8_t *)load_named(nm, NULL, NULL, NULL))) return false;
        snprintf(nm, sizeof nm, "%s_ground_%d", s_theme_key[th], m);
        if (!(t->ground[m] = (uint8_t *)load_named(nm, NULL, NULL, NULL))) return false;
    }
    uint16_t pw = 0, ph = 0;
    snprintf(nm, sizeof nm, "%s_pano", s_theme_key[th]);
    t->pano = (uint8_t *)load_named(nm, &pw, &ph, NULL);
    snprintf(nm, sizeof nm, "%s_ppal", s_theme_key[th]);
    uint8_t *pp = (uint8_t *)load_named(nm, NULL, NULL, NULL);
    if (t->pano && pp) {
        t->pano_w = (int16_t)pw;
        t->pano_h = (int16_t)ph;
        for (int i = 0; i < 256; i++) {
            /* the horizon goes a little into the haze, like the rest */
            uint32_t c = ((uint32_t)pp[i * 3] << 16) | ((uint32_t)pp[i * 3 + 1] << 8) | pp[i * 3 + 2];
            t->pano_pal[i] = gk_hex(mix(c, d->sky_hor, 40));
        }
    } else {
        free(t->pano);
        t->pano = NULL;
    }
    free(pp);
    static const char *const scen[GK_SCENERY] = { "scen0", "scen1", "scen2" };
    for (int k = 0; k < GK_SCENERY; k++) {
        snprintf(nm, sizeof nm, "%s_%s", s_theme_key[th], scen[k]);
        if (!load_sprite_mip(&t->scenery[k], nm)) return false;
        t->scen_h[k] = (float)t->scenery[k].lv[0].h / t->scenery[k].ppm;
    }
    static const char *const ob[GK_OBST] = { "ob_log", "ob_rock", "ob_beam", "ob_block" };
    for (int k = 0; k < GK_OBST; k++) {
        snprintf(nm, sizeof nm, "%s_%s", s_theme_key[th], ob[k]);
        load_sprite_mip(&t->ob[k], nm);         /* missing: drawn as boxes */
    }
    t->from_pak = true;
    t->ok = true;
    return true;
}

bool gk_coins_load(gk_coins_t *c)
{
    memset(c, 0, sizeof *c);
    for (int i = 0; i < 8; i++) {
        char nm[16];
        snprintf(nm, sizeof nm, "coin%d", i);
        if (!load_sprite_mip(&c->f[i], nm)) {
            gk_coins_free(c);
            return false;
        }
    }
    c->ok = true;
    return true;
}

void gk_coins_free(gk_coins_t *c)
{
    for (int i = 0; i < 8; i++) gk_mip_free(&c->f[i]);
    memset(c, 0, sizeof *c);
}

void gk_tex_free(gk_theme_t *t)
{
    free(t->pano);
    for (int k = 0; k < GK_OBST; k++) gk_mip_free(&t->ob[k]);
    for (int c = 0; c < CL_N; c++)
        for (int m = 0; m < GK_MIPS; m++) free(t->tex[c][m]);
    for (int m = 0; m < GK_MIPS; m++) {
        free(t->face[m]);
        free(t->ground[m]);
    }
    for (int k = 0; k < GK_SCENERY; k++) gk_mip_free(&t->scenery[k]);
    free(t->pal);
    free(t->hills);
    memset(t, 0, sizeof *t);
}
