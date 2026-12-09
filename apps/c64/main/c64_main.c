/*
 * P4OS - Commodore 64: the machine as a whole.
 *
 * The 6510 runs instruction after instruction until the clock reaches the
 * next event: the end of a raster line or a badline's stall (the VIC), a
 * CIA timer's underflow, the next pulse of a tape. The event is handled,
 * the next one found, and the CPU goes on. A frame is the 312 (or 263)
 * lines of the VIC; the sound is made up to the frame's end after it.
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2", "jump-tables", "tree-switch-conversion")
#endif

#include "c64.h"

#include <stdlib.h>
#include <string.h>

void *(*c64_alloc)(size_t n) = malloc;

/* ---------------------------------------------------------------------------
 * The 6510
 * ------------------------------------------------------------------------ */

static inline uint8_t rd(c64_t *m, uint16_t a)
{
    const uint8_t *p = m->rmap[a >> 8];
    return p ? p[a & 0xFF] : c64_io_read(m, a);
}

static inline void wr(c64_t *m, uint16_t a, uint8_t v)
{
    uint8_t *p = m->wmap[a >> 8];
    if (p) p[a & 0xFF] = v;
    else c64_io_write(m, a, v);
}

static inline void wrz(c64_t *m, uint8_t a, uint8_t v)
{
    if (a < 2) c64_io_write(m, a, v);
    else m->zp[a] = v;
}

#define CPU_FN       cpu_exec
#define CPU_T        c64_t
#define CPU_S(m)     (&(m)->cpu)
#define CPU_CLK(m)   ((m)->clk)
#define CPU_DONE(m)  (c64_after((m)->clk, (m)->next_ev) || (m)->z80_on)
#define CPU_RD(m, a) rd((m), (a))
#define CPU_WR(m, a, v) wr((m), (a), (v))
#define CPU_RDZ(m, a) ((m)->zp[(uint8_t)(a)])
#define CPU_WRZ(m, a, v) wrz((m), (uint8_t)(a), (v))
#define CPU_STK(m)   ((m)->stkp)
#define CPU_IRQ(m)   ((m)->irq)
#define CPU_NMI(m)   ((m)->nmi)
#define CPU_JAM(m)   c64_trap((m), (m)->cpu.pc)
#define CPU_SO(m)    ((void)0)
/* the C128's 2 MHz: two of the 8502's cycles to one of the VIC's */
#define CPU_TICK(m, n) do { if ((m)->fast) { (m)->half += (n); (m)->clk += (m)->half >> 1; (m)->half &= 1; } \
                            else (m)->clk += (n); } while (0)
#include "c64_cpu.h"

void c64_cpu_run(c64_t *m) { cpu_exec(m); }

/* ---------------------------------------------------------------------------
 * Events
 * ------------------------------------------------------------------------ */

void c64_sched(c64_t *m)
{
    uint32_t t = m->vic_ev;
    uint32_t a = c64_cia_next(m, 0), b = c64_cia_next(m, 1);
    if (c64_after(t, a)) t = a;
    if (c64_after(t, b)) t = b;
    if (m->tape && m->tape_play && m->tape_motor && c64_after(t, m->tape_next)) t = m->tape_next;
    m->next_ev = t;
}

static void events(c64_t *m)
{
    if (c64_after(m->clk, m->vic_ev)) c64_vic_event(m);
    if (c64_after(m->clk, c64_cia_next(m, 0))) c64_cia_event(m, 0);
    if (c64_after(m->clk, c64_cia_next(m, 1))) c64_cia_event(m, 1);
    if (m->tape && m->tape_play && m->tape_motor && c64_after(m->clk, m->tape_next)) c64_tape_event(m);
}

void c64_run_frame(c64_t *m)
{
    if (!m->slog[0]) m->audio_n = 0;            /* else the other core's */
    m->vic.frame_done = 0;
    c64_feed_frame(m);
    while (!m->vic.frame_done) {
        c64_sched(m);
        if (c64_after(m->clk, m->next_ev)) events(m);
        else if (m->z80_on) c128_z80_run(m);
        else cpu_exec(m);
    }
    c64_sid_catch_up(m);
    if (m->c128_hw) c128_vdc_render(m);
    c64_cia_tod_tick(m, 0);
    c64_cia_tod_tick(m, 1);
    m->led = m->drv_on ? m->drv.led : (m->vd_talk || m->vd_listen);
    m->loading = (m->drv_on && m->drv.motor) || (m->tape_play && m->tape_motor);
    m->frames++;
}

uint32_t c64_frame_cycles(const c64_t *m)
{
    return (uint32_t)m->vic.line_cycles * m->vic.lines;
}

float c64_frame_hz(const c64_t *m)
{
    uint32_t clock = m->model == C64_NTSC ? C64_NTSC_CLOCK : C64_PAL_CLOCK;
    return (float)clock / (float)c64_frame_cycles(m);
}

/* ---------------------------------------------------------------------------
 * Setting up
 * ------------------------------------------------------------------------ */

void c64_set_model(c64_t *m, int video, int sid)
{
    m->model = (uint8_t)video;
    m->sid_model = (uint8_t)sid;
    if (video == C64_NTSC) {
        m->vic.line_cycles = 65;
        m->vic.lines = 263;
        m->first_line = 28;
        m->fb_h = C64_FB_H_NTSC;
    } else {
        m->vic.line_cycles = 63;
        m->vic.lines = 312;
        m->first_line = 16;
        m->fb_h = C64_FB_H;
    }
    m->last_line = (uint16_t)(m->first_line + m->fb_h - 1);
    m->sid.model = (uint8_t)sid;
    c64_sid_rate(m);
    m->drv.frac = (uint32_t)((1000000ull << 16) / (video == C64_NTSC ? C64_NTSC_CLOCK : C64_PAL_CLOCK));
}

bool c64_set_128_roms(c64_t *m, const uint8_t *basiclo, const uint8_t *basichi, const uint8_t *kernal,
                      const uint8_t *chargen)
{
    if (!basiclo || !basichi || !kernal || !chargen) return false;
    memcpy(m->basiclo, basiclo, sizeof m->basiclo);
    memcpy(m->basichi, basichi, sizeof m->basichi);
    memcpy(m->kernal128_orig, kernal, sizeof m->kernal128_orig);
    memcpy(m->kernal128, kernal, sizeof m->kernal128);
    memcpy(m->chargen128, chargen, sizeof m->chargen128);
    m->have_128 = true;
    return true;
}

void c64_set_machine(c64_t *m, bool c128)
{
    m->c128_hw = c128 && m->have_128;
}

void c64_init(c64_t *m, const uint8_t *basic, const uint8_t *kernal, const uint8_t *chargen,
              const uint8_t *d1541, uint32_t audio_rate)
{
    memset(m, 0, sizeof *m);
    m->rmap = m->map_r;
    m->wmap = m->map_w;
    m->fb = m->fb_own;
    m->audio_rate = audio_rate ? audio_rate : 44100;
    if (basic) memcpy(m->basic, basic, 8192);
    if (kernal) memcpy(m->kernal_orig, kernal, 8192);
    if (chargen) memcpy(m->chargen, chargen, 4096);
    if (d1541) memcpy(m->d1541, d1541, 16384);
    m->have_basic = basic != NULL;
    m->have_kernal = kernal != NULL;
    m->have_chargen = chargen != NULL;
    m->have_1541 = d1541 != NULL;
    memcpy(m->kernal, m->kernal_orig, 8192);
    memset(m->dummy, 0xFF, sizeof m->dummy);
    m->cart_game = m->cart_exrom = 1;
    m->disk_wp = false;
    c64_set_model(m, C64_PAL, C64_SID_6581);
    c64_reset(m);
}

void c64_reset(c64_t *m)
{
    /* the RAM as it powers up: 64 bytes of 0, 64 of $FF */
    for (int i = 0; i < 65536; i++) m->ram[i] = (i & 64) ? 0xFF : 0x00;
    memset(m->cram, 0, sizeof m->cram);
    m->snap_magic = 0x43363401;
    m->port_ddr = 0;
    m->port_out = 0;
    m->ram[0] = 0;
    m->ram[1] = 0x17;
    m->irq = m->nmi = 0;
    m->restore = 0;
    memset(m->kbd, 0, sizeof m->kbd);
    m->iec_atn = m->iec_clk = m->iec_data = 0;
    m->c128 = m->c128_hw;
    m->fast = m->half = 0;
    m->z80_on = 0;
    m->zp = m->ram;
    m->stkp = m->ram + 0x100;
    m->kext = 0xFF;
    memset(m->kbd_ext, 0, sizeof m->kbd_ext);
    if (m->c128_hw) {
        for (int i = 0; i < 65536; i++) m->ram1[i] = (i & 64) ? 0xFF : 0x00;
        c128_reset(m);
    }

    c64_cia_reset(&m->cia1);
    c64_cia_reset(&m->cia2);
    m->cia1.tclk = m->cia2.tclk = m->clk;
    c64_sid_flush(m);
    c64_sid_reset(&m->sid, m->sid_model);
    m->sid.clk = m->clk;
    c64_sid_rate(m);
    c64_vic_reset(m);
    c64_cart_reset(m);
    c64_mem_remap(m);
    c64_drive_reset(m);
    c64_vdrive_reset(m);
    c64_traps_apply(m);
    m->tape_motor = 0;

    memset(&m->cpu, 0, sizeof m->cpu);
    m->cpu.s = 0xFD;
    m->cpu.i = 1;
    m->cpu.pc = (uint16_t)(m->rmap[0xFF][0xFC] | (m->rmap[0xFF][0xFD] << 8));
    m->feed[0] = 0;
    m->feed_pos = 0;
    m->feed_wait = 0;
    c64_sched(m);
}

/* ---------------------------------------------------------------------------
 * Keys and joysticks
 * ------------------------------------------------------------------------ */

void c64_key(c64_t *m, int key, bool down)
{
    if (key == C64K_RESTORE) {
        m->restore = down;
        c64_nmi_set(m, C64_NMI_RESTORE, down);
        return;
    }
    if (key >= C128K_HELP && key <= C128K_NOSCROLL) {
        int k = key - C128K_HELP;
        if (down) m->kbd_ext[k >> 3] |= (uint8_t)(1 << (k & 7));
        else m->kbd_ext[k >> 3] &= (uint8_t)~(1 << (k & 7));
        return;
    }
    if (key == C128K_CAPSLOCK) {
        m->caps = down;
        m->ram[1] = (uint8_t)((m->ram[1] & ~0x40) | ((m->port_ddr & 0x40) ? (m->port_out & 0x40) : (down ? 0 : 0x40)));
        return;
    }
    if (key == C128K_4080) {
        m->key4080 = down;
        return;
    }
    if (key < 0 || key >= 64) return;
    if (down) m->kbd[key >> 3] |= (uint8_t)(1 << (key & 7));
    else m->kbd[key >> 3] &= (uint8_t)~(1 << (key & 7));
}

void c64_keys_clear(c64_t *m)
{
    memset(m->kbd, 0, sizeof m->kbd);
    memset(m->kbd_ext, 0, sizeof m->kbd_ext);
    if (m->restore) c64_key(m, C64K_RESTORE, false);
}

void c64_joy(c64_t *m, int port, uint8_t bits)
{
    if (port >= 0 && port < 2) m->joy[port] = bits & 0x1F;
}

/* ---------------------------------------------------------------------------
 * Typing for the user, and programs put in memory
 * ------------------------------------------------------------------------ */

void c64_type(c64_t *m, const char *text, uint32_t wait_frames)
{
    size_t have = strlen(m->feed + m->feed_pos);
    memmove(m->feed, m->feed + m->feed_pos, have + 1);
    m->feed_pos = 0;
    size_t add = strlen(text);
    if (have + add >= sizeof m->feed) add = sizeof m->feed - 1 - have;
    memcpy(m->feed + have, text, add);
    m->feed[have + add] = 0;
    if (wait_frames > m->feed_wait) m->feed_wait = wait_frames;
}

/* BASIC waits for a key at READY: the KERNAL's loop at $E5CD..$E5D6 */
static bool at_ready(const c64_t *m)
{
    return m->cpu.pc >= 0xE5CD && m->cpu.pc <= 0xE5D6 && m->rmap[0xE5] == m->kernal + 0x500;
}

void c64_feed_frame(c64_t *m)
{
    if (m->feed_wait) {
        m->feed_wait--;
        return;
    }
    if (m->prg_inject) {
        if (m->c128 ? m->frames < 150 : (!at_ready(m) && m->frames < 400)) return;
        uint16_t load = (uint16_t)(m->prg_inject[0] | (m->prg_inject[1] << 8));
        uint32_t n = m->prg_len - 2;
        if (load + n > 0x10000) n = 0x10000 - load;
        memcpy(m->ram + load, m->prg_inject + 2, n);
        uint16_t end = (uint16_t)(load + n);
        if (load == 0x0801 && !m->c128) {
            m->ram[0x2D] = m->ram[0x2F] = m->ram[0x31] = (uint8_t)end;
            m->ram[0x2E] = m->ram[0x30] = m->ram[0x32] = (uint8_t)(end >> 8);
        }
        if (load == 0x1C01 && m->c128) {
            /* BASIC 7's end of the program */
            m->ram[0x1210] = (uint8_t)end;
            m->ram[0x1211] = (uint8_t)(end >> 8);
        }
        m->ram[0xAE] = (uint8_t)end;
        m->ram[0xAF] = (uint8_t)(end >> 8);
        free(m->prg_inject);
        m->prg_inject = NULL;
        if (m->prg_run) {
            if (load == 0x0801 || (m->c128 && load == 0x1C01)) c64_type(m, "RUN\r", 0);
            else {
                char buf[16];
                static const char hex[] = "0123456789";
                int i = 0;
                buf[i++] = 'S'; buf[i++] = 'Y'; buf[i++] = 'S';
                char d[6];
                int k = 0;
                unsigned v = load;
                do { d[k++] = hex[v % 10]; v /= 10; } while (v);
                while (k) buf[i++] = d[--k];
                buf[i++] = '\r';
                buf[i] = 0;
                c64_type(m, buf, 0);
            }
        }
        return;
    }
    if (!m->feed[m->feed_pos]) return;
    if (m->feed_pos == 0 && m->frames < 400 && !at_ready(m) && !m->vd_talk) {
        /* the first keys wait for BASIC to be up */
        if (m->frames < 150) return;
    }
    /* the keyboard buffer: the C64's at $0277 counted in $C6, the C128's
     * at $034A counted in $D0 */
    uint16_t buf = m->c128 ? 0x34A : 0x277, cnt = m->c128 ? 0xD0 : 0xC6;
    if (m->ram[cnt] != 0) return;                   /* the buffer is not empty yet */
    int n = 0;
    while (n < 10 && m->feed[m->feed_pos]) {
        char ch = m->feed[m->feed_pos++];
        if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
        m->ram[buf + n++] = (uint8_t)ch;
    }
    m->ram[cnt] = (uint8_t)n;
}

bool c64_load_prg(c64_t *m, const uint8_t *data, uint32_t len, bool run)
{
    if (len < 3) return false;
    uint8_t *p = c64_alloc(len);
    if (!p) return false;
    memcpy(p, data, len);
    free(m->prg_inject);
    m->prg_inject = p;
    m->prg_len = len;
    m->prg_run = run;
    return true;
}

/* ---------------------------------------------------------------------------
 * Snapshots
 * ------------------------------------------------------------------------ */

size_t c64_state_size(void)
{
    return offsetof(c64_t, snap_end) - offsetof(c64_t, snap_magic) + 4;
}

void c64_state_save(const c64_t *m, uint8_t *out)
{
    memcpy(out, &m->snap_magic, c64_state_size());
}

bool c64_state_load(c64_t *m, const uint8_t *in, size_t len)
{
    if (len != c64_state_size()) return false;
    uint32_t magic;
    memcpy(&magic, in, 4);
    if (magic != 0x43363401) return false;
    uint8_t drv_on = m->drv_on;
    c64_sid_flush(m);                           /* the notes are of before */
    memcpy(&m->snap_magic, in, len);
    m->drv_on = drv_on && m->have_1541;
    c64_set_model(m, m->model, m->sid_model);
    if (m->cart_on && m->cart) {
        uint8_t b = m->cart_bank;
        m->roml = m->cart + (b % (m->cart_banks ? m->cart_banks : 1)) * 16384u;
        m->romh = m->roml + 8192;
    } else {
        m->cart_on = false;
        m->roml = m->romh = NULL;
    }
    c64_mem_remap(m);
    c64_vic_remap(m);
    c64_traps_apply(m);
    m->vic.spr_on = 0;
    for (int i = 0; i < 8; i++)
        if (m->vic.spr[i].disp) m->vic.spr_on |= (uint8_t)(1 << i);
    m->vic.spr_lo = -1000;
    m->vic.spr_hi = 1000;
    c64_drive_reset_maps(m);
    c64_vic_sched(m);
    c64_sched(m);
    return true;
}
