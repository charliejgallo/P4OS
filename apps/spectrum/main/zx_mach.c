/*
 * P4OS - ZX Spectrum: memory, the ULA, the ports, a frame.
 *
 * The models, as the machine sees them:
 *
 *            frame    line  int  contended from  pattern   ROMs  RAM  AY  disk
 *   48K      69888    224   32   14335           6543210 0  1     48K  -   -
 *   128K/+2  70908    228   36   14361           6543210 0  2     128K yes -
 *   +2A/+3   70908    228   32   14365           1076543 2  4     128K yes +3
 *
 * (T-states.) The 128K and +2 page through port 0x7FFD (a RAM bank at
 * 0xC000, the screen in bank 5 or 7, the ROM, the lock); the +2A and +3
 * also through 0x1FFD (a second ROM bit, the all-RAM modes, the disk's
 * motor). The odd banks contend on the 128K, banks 4 to 7 on the +2A/+3;
 * the +2A/+3 contend neither the ports nor the idle cycles.
 *
 * The picture: 44 cells of 8 pixels by 288 lines, each drawn at the
 * T-state its pixels go out (zx_vid_catchup); the border's colour at
 * that moment, or the screen's bitmap and attribute bytes.
 *
 * The sound: the beeper (port 0xFE's EAR and MIC bits, and the tape's
 * level when it is heard) summed over each sample's T-states, plus the
 * AY's mean over the same span: a box filter, so a beeper toggled faster
 * than the samples still comes out at its true loudness.
 */
#pragma GCC optimize("O2")

#include "zx_mach.h"

#include <stdlib.h>
#include <string.h>

#define BEEP_EAR   7000
#define BEEP_MIC   700
#define BEEP_TAPE  2400

static const char *const MODEL_NAMES[ZX_MODEL_N] = { "48K", "128K", "+2", "+2A", "+3" };

const char *zx_model_name(zx_model_t m)
{
    return m < ZX_MODEL_N ? MODEL_NAMES[m] : "?";
}

int zx_rom_banks(zx_model_t m)
{
    return m == ZX_48K ? 1 : m <= ZX_PLUS2 ? 2 : 4;
}

static void *psram(size_t n);

bool zx_mach_alloc(zx_mach_t *m)
{
    memset(m, 0, sizeof *m);
    m->ram = psram(8 * 16384);
    m->junk = psram(16384);
    m->fb = psram(ZX_FB_W * ZX_FB_H);
    m->ctab = psram(70908 + 512);
    m->pcm = psram(ZX_AUDIO_MAX * sizeof(int16_t));
    return m->ram && m->junk && m->fb && m->ctab && m->pcm;
}

void zx_mach_free(zx_mach_t *m)
{
    free(m->ram);
    free(m->junk);
    free(m->fb);
    free(m->ctab);
    free(m->pcm);
    m->ram = m->junk = m->fb = m->ctab = NULL;
    m->pcm = NULL;
}

/* ---------------------------------------------------------------------------
 * Paging
 * ------------------------------------------------------------------------ */

static uint8_t *bank(zx_mach_t *m, int b)
{
    return m->ram + (size_t)(b & 7) * 16384;
}

static bool bank_contended(zx_mach_t *m, int b)
{
    if (m->model == ZX_48K) return b == 5;
    if (m->model >= ZX_PLUS2A) return b >= 4;
    return (b & 1) != 0;
}

void zx_mach_page(zx_mach_t *m)
{
    int banks[4] = { -1, 5, 2, 0 };
    int rom = 0;
    if (m->model == ZX_48K) {
        rom = 0;
    } else if (m->model <= ZX_PLUS2) {
        rom = (m->p7ffd >> 4) & 1;
        banks[3] = m->p7ffd & 7;
    } else if (m->p1ffd & 1) {
        static const int SPECIAL[4][4] = { { 0, 1, 2, 3 }, { 4, 5, 6, 7 }, { 4, 5, 6, 3 }, { 4, 7, 6, 3 } };
        const int *s = SPECIAL[(m->p1ffd >> 1) & 3];
        for (int i = 0; i < 4; i++) banks[i] = s[i];
    } else {
        rom = ((m->p1ffd >> 1) & 2) | ((m->p7ffd >> 4) & 1);
        banks[3] = m->p7ffd & 7;
    }
    int screen = m->model != ZX_48K && (m->p7ffd & 8) ? 7 : 5;
    for (int s = 0; s < 4; s++) {
        if (banks[s] < 0) {
            m->rd[s] = (uint8_t *)m->rom[rom];
            m->wr[s] = m->junk;
            m->cont[s] = 0;
            m->scr[s] = 0;
        } else {
            m->rd[s] = m->wr[s] = bank(m, banks[s]);
            m->cont[s] = bank_contended(m, banks[s]);
            m->scr[s] = banks[s] == screen;
        }
    }
    m->rom_now = (uint8_t)(banks[0] < 0 ? rom : 0xFF);
}

static uint8_t *screen_ptr(zx_mach_t *m)
{
    return bank(m, m->model != ZX_48K && (m->p7ffd & 8) ? 7 : 5);
}

/* ---------------------------------------------------------------------------
 * The picture
 * ------------------------------------------------------------------------ */

static uint32_t first_cell_t(const zx_mach_t *m)
{
    return m->paper_t - ZX_BORDER * m->line_t - (ZX_BORDER / 8) * 4;
}

static void vid_restart(zx_mach_t *m)
{
    m->vid_row = 0;
    m->vid_col = 0;
    m->vid_t = first_cell_t(m);
}

void zx_vid_catchup(zx_mach_t *m, uint32_t t)
{
    if (m->vid_row >= ZX_FB_H || m->vid_t > t) return;
    const uint8_t *scr = screen_ptr(m);
    uint8_t border = m->border;
    bool dirty = false;
    while (m->vid_row < ZX_FB_H && m->vid_t <= t) {
        int row = m->vid_row, col = m->vid_col;
        uint8_t *d = m->fb + (size_t)row * ZX_FB_W + col * 8;
        uint8_t px[8];
        int y = row - ZX_BORDER, x = col - ZX_BORDER / 8;
        if ((unsigned)y >= 192 || (unsigned)x >= 32) {
            memset(px, border, 8);
        } else {
            uint8_t bm = scr[((y & 0xC0) << 5) | ((y & 7) << 8) | ((y & 0x38) << 2) | x];
            uint8_t at = scr[0x1800 + (y >> 3) * 32 + x];
            uint8_t br = (uint8_t)((at & 0x40) >> 3);
            uint8_t ink = (uint8_t)((at & 7) | br), pap = (uint8_t)(((at >> 3) & 7) | br);
            if ((at & 0x80) && m->flash) bm = (uint8_t)~bm;
            for (int i = 0; i < 8; i++) px[i] = (bm & (0x80 >> i)) ? ink : pap;
        }
        if (memcmp(d, px, 8) != 0) {
            memcpy(d, px, 8);
            dirty = true;
        }
        if (++m->vid_col == ZX_CELLS_X) {
            m->vid_col = 0;
            m->vid_row++;
            m->vid_t += m->line_t - (ZX_CELLS_X - 1) * 4;
        } else {
            m->vid_t += 4;
        }
    }
    if (dirty) m->screen_dirty = true;
}

/* the byte the ULA is reading now, which an unattached port returns */
static uint8_t floating_bus(zx_mach_t *m)
{
    uint32_t t = m->t;
    if (t < m->cont_t) return 0xFF;
    uint32_t rel = t - m->cont_t;
    uint32_t line = rel / m->line_t;
    if (line >= 192) return 0xFF;
    uint32_t pos = rel - line * m->line_t;
    if (pos >= 128) return 0xFF;
    const uint8_t *scr = screen_ptr(m);
    int col = (int)(pos >> 3) * 2, y = (int)line;
    int bm = ((y & 0xC0) << 5) | ((y & 7) << 8) | ((y & 0x38) << 2);
    int at = 0x1800 + (y >> 3) * 32;
    switch (pos & 7) {
    case 3: return scr[bm + col];
    case 4: return scr[at + col];
    case 5: return scr[bm + col + 1];
    case 6: return scr[at + col + 1];
    default: return 0xFF;
    }
}

/* ---------------------------------------------------------------------------
 * The sound
 * ------------------------------------------------------------------------ */

void zx_beep_update(zx_mach_t *m)
{
    int32_t l = 0;
    if (m->port_fe & 0x10) l += BEEP_EAR;
    if (m->port_fe & 0x08) l += BEEP_MIC;
    if (m->tape_sound && m->tape && zx_tape_playing(m->tape) && zx_tape_level(m->tape)) l += BEEP_TAPE;
    m->beep_level = l;
}

void zx_snd_run(zx_mach_t *m, uint32_t t)
{
    while (m->snd_t < t) {
        uint32_t end = t < m->snd_next ? t : m->snd_next;
        m->snd_acc += m->beep_level * (int32_t)(end - m->snd_t);
        m->snd_t = end;
        if (end != m->snd_next) break;
        /* a sample: the beeper's mean, and the AY's over its ticks */
        uint32_t len = m->snd_next - m->snd_start;
        int32_t v = len ? m->snd_acc / (int32_t)len : 0;
        if (m->has_ay) {
            uint32_t sub = m->ay_sub + len;
            int n = (int)(sub >> 4);
            m->ay_sub = (uint8_t)(sub & 15);
            if (n > 0) m->ay_level = zx_ay_ticks(&m->ay, n) / n;
            v += m->ay_level * 3 / 4;
        }
        if (v > 32767) v = 32767;
        if (m->pcm_n < ZX_AUDIO_MAX) m->pcm[m->pcm_n++] = (int16_t)v;
        m->snd_acc = 0;
        m->snd_start = m->snd_next;
        m->snd_frac += m->t_per_sample;
        m->snd_next += m->snd_frac >> 16;
        m->snd_frac &= 0xFFFF;
    }
}

/* the sound and the tape up to now */
static void catch_sound(zx_mach_t *m)
{
    if (m->tape && zx_tape_playing(m->tape)) zx_tape_advance(m, m->t);
    zx_snd_run(m, m->t);
}

/* ---------------------------------------------------------------------------
 * Ports
 * ------------------------------------------------------------------------ */

/* the stick on the keyboard's rows, for the joysticks that are keys */
static void joy_keys(const zx_mach_t *m, uint8_t rows[8])
{
    memcpy(rows, m->keys, 8);
    uint8_t j = m->joy;
    if (!j || m->joy_type == ZX_JOY_KEMPSTON) return;
    static const uint8_t MAP[ZX_JOY_N][5] = {
        /*            right   left    down    up      fire   */
        [ZX_JOY_SINCLAIR1] = { ZXK_7, ZXK_6, ZXK_8, ZXK_9, ZXK_0 },
        [ZX_JOY_SINCLAIR2] = { ZXK_2, ZXK_1, ZXK_3, ZXK_4, ZXK_5 },
        [ZX_JOY_CURSOR]    = { ZXK_8, ZXK_5, ZXK_6, ZXK_7, ZXK_0 },
        [ZX_JOY_QAOP]      = { ZXK_P, ZXK_O, ZXK_A, ZXK_Q, ZXK_SPACE },
    };
    for (int i = 0; i < 5; i++) {
        if (j & (1u << i)) {
            uint8_t k = MAP[m->joy_type][i];
            rows[k >> 3] &= (uint8_t)~(1u << (k & 7));
        }
    }
}

uint8_t zx_port_in(zx_mach_t *m, uint16_t port)
{
    if (!(port & 1)) {
        uint8_t rows[8];
        joy_keys(m, rows);
        uint8_t v = 0x1F;
        for (int r = 0; r < 8; r++)
            if (!(port & (0x100u << r))) v &= rows[r];
        bool ear;
        m->tape_reads++;
        if (m->tape && zx_tape_playing(m->tape)) {
            zx_tape_advance(m, m->t);
            ear = zx_tape_level(m->tape) != 0;
        } else if (m->model >= ZX_PLUS2A) {
            ear = false;
        } else {
            ear = m->issue2 ? (m->port_fe & 0x18) != 0 : (m->port_fe & 0x10) != 0;
        }
        return (uint8_t)(v | 0xA0 | (ear ? 0x40 : 0));
    }
    if (m->joy_type == ZX_JOY_KEMPSTON && !(port & 0x20)) return m->joy & 0x1F;
    if (m->has_ay && (port & 0xC002) == 0xC000) return zx_ay_read(&m->ay);
    if (m->model == ZX_PLUS3 && m->fdc) {
        if ((port & 0xF002) == 0x2000) return zx_fdc_status(m->fdc);
        if ((port & 0xF002) == 0x3000) return zx_fdc_read(m->fdc);
    }
    if (m->model >= ZX_PLUS2A) return 0xFF;
    return floating_bus(m);
}

void zx_mach_out(zx_mach_t *m, uint16_t port, uint8_t v)
{
    zx_port_out(m, port, v);
}

void zx_port_out(zx_mach_t *m, uint16_t port, uint8_t v)
{
    if (!(port & 1)) {
        if ((v & 7) != m->border) {
            zx_vid_catchup(m, m->t);
            m->border = v & 7;
        }
        if ((v ^ m->port_fe) & 0x18) {
            catch_sound(m);
            m->port_fe = v;
            zx_beep_update(m);
        }
        m->port_fe = v;
    }
    if (m->model == ZX_128K || m->model == ZX_PLUS2) {
        if (!(port & 0x8002) && !m->paging_locked) {
            if ((v ^ m->p7ffd) & 8) zx_vid_catchup(m, m->t);
            m->p7ffd = v;
            m->paging_locked = (v & 0x20) != 0;
            zx_mach_page(m);
        }
    } else if (m->model >= ZX_PLUS2A) {
        if ((port & 0xC002) == 0x4000 && !m->paging_locked) {
            if ((v ^ m->p7ffd) & 8) zx_vid_catchup(m, m->t);
            m->p7ffd = v;
            m->paging_locked = (v & 0x20) != 0;
            zx_mach_page(m);
        } else if ((port & 0xF002) == 0x1000 && !m->paging_locked) {
            m->p1ffd = v;
            zx_mach_page(m);
            if (m->fdc) zx_fdc_motor(m->fdc, (v & 8) != 0);
        } else if ((port & 0xF002) == 0x3000 && m->fdc && m->model == ZX_PLUS3) {
            zx_fdc_write(m->fdc, v);
        }
    }
    if (m->has_ay) {
        if ((port & 0xC002) == 0xC000) {
            m->ay.sel = v & 15;
        } else if ((port & 0xC002) == 0x8000) {
            catch_sound(m);
            zx_ay_write(&m->ay, m->ay.sel, v);
        }
    }
}

/* ---------------------------------------------------------------------------
 * The machine
 * ------------------------------------------------------------------------ */

void zx_mach_setup(zx_mach_t *m, zx_model_t model, const uint8_t *const *rom)
{
    m->model = model;
    for (int i = 0; i < 4; i++) m->rom[i] = rom[i < zx_rom_banks(model) ? i : 0];
    static const uint8_t PAT_48[8] = { 6, 5, 4, 3, 2, 1, 0, 0 };
    static const uint8_t PAT_P3[8] = { 1, 0, 7, 6, 5, 4, 3, 2 };
    const uint8_t *pat = PAT_48;
    if (model == ZX_48K) {
        m->frame_t = 69888;
        m->line_t = 224;
        m->int_len = 32;
        m->cont_t = 14335;
        m->clock = 3500000;
        m->io_cont = true;
    } else if (model <= ZX_PLUS2) {
        m->frame_t = 70908;
        m->line_t = 228;
        m->int_len = 36;
        m->cont_t = 14361;
        m->clock = 3546900;
        m->io_cont = true;
    } else {
        m->frame_t = 70908;
        m->line_t = 228;
        m->int_len = 32;
        m->cont_t = 14365;
        m->clock = 3546900;
        m->io_cont = false;
        pat = PAT_P3;
    }
    m->paper_t = model >= ZX_PLUS2A ? m->cont_t - 1 : m->cont_t + 1;
    memset(m->ctab, 0, 70908 + 512);
    for (uint32_t line = 0; line < 192; line++) {
        uint32_t t0 = m->cont_t + line * m->line_t;
        for (uint32_t i = 0; i < 128; i++) m->ctab[t0 + i] = pat[i & 7];
    }
    m->has_ay = model != ZX_48K;
    m->t_per_sample = (m->clock / ZX_AUDIO_RATE) << 16 | ((m->clock % ZX_AUDIO_RATE) << 16) / ZX_AUDIO_RATE;
    zx_mach_reset(m);
}

void zx_mach_reset(zx_mach_t *m)
{
    zx_cpu_reset(&m->cpu);
    m->p7ffd = m->p1ffd = 0;
    m->paging_locked = false;
    zx_mach_page(m);
    m->border = 7;
    m->port_fe = 0;
    zx_keys_clear(m);
    zx_ay_reset(&m->ay);
    m->t = 0;
    vid_restart(m);
    m->snd_t = m->snd_start = 0;
    m->snd_frac = 0;
    m->snd_next = m->t_per_sample >> 16;
    m->snd_acc = 0;
    m->ay_level = 0;
    m->ay_sub = 0;
    zx_beep_update(m);
    m->pcm_n = 0;
    m->flash = 0;
    m->screen_dirty = true;
    if (m->fdc) zx_fdc_motor(m->fdc, false);
}

void zx_mach_frame(zx_mach_t *m)
{
    m->pcm_n = 0;
    m->tape_reads = 0;
    zx_cpu_run(m, m->frame_t);
    zx_vid_catchup(m, m->frame_t);
    uint32_t keep = m->t;
    m->t = m->frame_t;
    catch_sound(m);
    m->t = keep;
    zx_beep_update(m);

    m->t -= m->frame_t;
    m->snd_t -= m->frame_t;
    m->snd_start -= m->frame_t;
    m->snd_next -= m->frame_t;
    if (m->tape) zx_tape_frame_end(m);
    vid_restart(m);
    m->cycles += m->frame_t;
    if ((++m->frames & 15) == 0) {
        m->flash ^= 0xFF;
        m->screen_dirty = true;
    }
}

/* PSRAM on the board; the plain heap in the simulator and on the Mac */
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
#include "esp_heap_caps.h"
static void *psram(size_t n)
{
    return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}
#else
static void *psram(size_t n)
{
    return malloc(n);
}
#endif
