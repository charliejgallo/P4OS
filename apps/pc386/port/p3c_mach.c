/*
 * P4OS - PC 386: the PC put together and run a slice at a time (p3c.h).
 */
#include "p3c_port.h"
#include "../core/pc.h"
#include "p3c.h"
#include "p3c_int.h"

static PC *s_pc;
static p3c_config_t C;
static uint32_t s_ram_kb, s_vram_kb;
static uint64_t s_instr;
static long s_cyc;
static bool s_idle, s_shut;
static uint32_t s_steps, s_wakes, s_looks, s_kept, s_left;
static uint64_t s_dev_us, s_cpu_us;
uint32_t p3c_pit_due(PITState *s);
uint32_t p3c_pit_period(PITState *s);
extern uint32_t p3c_irq0_due, p3c_irq0_given, p3c_irq0_lost;
uint32_t p3c_rtc_due(CMOS *s);
uint32_t p3c_kbd_due(void *s);
bool p3c_sb16_quiet(SB16State *s);
bool p3c_cpu_waits(CPUI386 *cpu);
static bool s_cd;
size_t p3c_pd_size;

#define GUARD(bad) do { if (setjmp(p3c_jmp)) { p3c_jmp_set = false; bad; } p3c_jmp_set = true; } while (0)
#define UNGUARD() (p3c_jmp_set = false)

const char *p3c_error(void) { return p3c_err; }

int load_rom(void *mem, const char *file, uword addr, int backward)
{
    const uint8_t *d = file[0] == 'v' ? C.vgabios : C.bios;
    size_t n = file[0] == 'v' ? C.vgabios_n : C.bios_n;
    memcpy((char *)mem + addr - (backward ? n : 0), d, n);
    return (int)n;
}

static void redraw(void *o, int x, int y, int w, int h) { (void)o; (void)x; (void)y; (void)w; (void)h; }

/* the RAM asked for, or the most there is in one piece */
static uint32_t ram_there_is(uint32_t kb)
{
    for (; kb >= 2048; kb -= kb > 4096 ? 1024 : 512) {
        void *p = p3c_hook_alloc((size_t)kb * 1024 + 64);
        if (!p) continue;
        p3c_hook_free(p);
        return kb;
    }
    return 0;
}

bool p3c_on(const p3c_config_t *c)
{
    static PCConfig pc;
    p3c_off();
    C = *c;
    p3c_err[0] = 0;
    p3c_clock_zero();
    p3c_disk_rd = p3c_disk_wr = p3c_disk_us = 0;
    s_instr = 0;
    s_cyc = 0;
    s_idle = s_shut = false;
    s_steps = s_wakes = s_looks = s_kept = s_left = 0;
    s_dev_us = s_cpu_us = 0;
    p3c_vga_touched = 1;
    p3c_adlib_on = c->adlib;
    p3c_pd_size = (size_t)(c->blocks_kb ? c->blocks_kb : 2048) * 1024;
    s_vram_kb = c->vram_kb ? c->vram_kb : 1024;
    s_ram_kb = ram_there_is(c->ram_kb);
    if (!s_ram_kb) {
        snprintf(p3c_err, sizeof p3c_err, "no memory");
        return false;
    }
    memset(&pc, 0, sizeof pc);
    pc.mem_size = (long)s_ram_kb * 1024;
    pc.vga_mem_size = (long)s_vram_kb * 1024;
    pc.cpu_gen = c->gen;
    pc.fpu = c->fpu;
    pc.fill_cmos = 1;
    /* no picture yet: p3c_draw() brings its memory */
    pc.width = pc.height = 0;
    pc.bios = c->test ? "" : "bios";
    pc.vga_bios = c->test ? "" : "vgabios";
    pc.disks[0] = c->hd[0];
    pc.disks[1] = c->hd[1];
    pc.disks[2] = c->cd;
    pc.iscd[2] = 1;
    s_cd = c->cd != NULL;
    GUARD(p3c_off(); return false);
    s_pc = pc_new(redraw, NULL, NULL, &pc);
    for (int i = 0; i < 2; i++)
        if (c->floppy[i] && emulink_attach_floppy(s_pc->emulink, i, c->floppy[i]) != 0)
            p3c_say("floppy %c: %s can't be used\n", 'A' + i, c->floppy[i]);
    /* SeaBIOS reads the order here as in QEMU: 1 floppy, 2 hard disk, 3 CD */
    static const uint8_t ORDER[3][2] = { { 0x32, 0x10 }, { 0x21, 0x30 }, { 0x23, 0x10 } };
    cmos_set(s_pc->cmos, 0x3d, ORDER[c->boot > 2 ? 0 : c->boot][0]);
    cmos_set(s_pc->cmos, 0x38, ORDER[c->boot > 2 ? 0 : c->boot][1] | 1);     /* 1: any floppy boots */
    /* The memory where every PC has said it since the AT: 640 KB, and what is
     * over 1 MB. SeaBIOS reads another place; Windows 95's installer reads
     * this one, found "0 bytes of memory (RAM)" and gave up. */
    uint32_t ext = s_ram_kb > 1024 ? s_ram_kb - 1024 : 0;
    cmos_set(s_pc->cmos, 0x15, 640 & 255);
    cmos_set(s_pc->cmos, 0x16, 640 >> 8);
    cmos_set(s_pc->cmos, 0x17, (uint8_t)ext);
    cmos_set(s_pc->cmos, 0x18, (uint8_t)(ext >> 8));
    s_pc->boot_start_time = 0;
    load_bios_and_reset(s_pc);
    if (c->test) p3c_guest_load(s_pc->phys_mem);
    if (c->test) cpui386_reset_pm(s_pc->cpu, 0x10000);
    s_cyc = cpui386_get_cycle(s_pc->cpu);
    UNGUARD();
    return true;
}

void p3c_off(void)
{
    s_pc = NULL;
    p3c_files_close();
    p3c_mem_all_free();
    p3c_fast_reset();
    p3c_opl_reset();
}

/* as pc_step(), less what isn't here */
bool p3c_step(void)
{
    PC *pc = s_pc;
    if (!pc || p3c_err[0]) return false;
    GUARD(return false);
    uint64_t t0 = p3c_hook_us();
    if (pc->reset_request) {
        pc->reset_request = 0;
        p3c_vga_touched = 1;
        load_bios_and_reset(pc);
    }
    i8254_update_irq(pc->pit);
    cmos_update_irq(pc->cmos);
    kbd_step(pc->i8042);
    i8257_dma_run(pc->isa_dma);
    i8257_dma_run(pc->isa_hdma);
    vga_step(pc->vga);
    bool was = p3c_cpu_waits(pc->cpu);
    if (!was) {
        uint64_t t1 = p3c_hook_us();
        /* Windows playing MIDI wants the timer every 0.86 ms, less than a
         * whole turn takes on the board (what is late all the same is
         * given afterwards: i8254_update_irq()) */
        cpui386_step(pc->cpu, p3c_pit_period(pc->pit) < 4000 ? P3C_STEP_FAST : P3C_STEP);
        uint64_t t2 = p3c_hook_us();
        s_dev_us += t1 - t0;
        s_cpu_us += t2 - t1;
    } else {
        s_dev_us += p3c_hook_us() - t0;
    }
    long c = cpui386_get_cycle(pc->cpu);
    s_steps++;
    s_wakes += s_idle && c != s_cyc;
    s_idle = c == s_cyc;
    s_instr += (uint64_t)(uint32_t)((uint32_t)c - (uint32_t)s_cyc);
    s_cyc = c;
    if (pc->shutdown_state == 8) s_shut = true;
    UNGUARD();
    return !s_shut;
}

bool p3c_idle(void) { return s_idle; }
int p3c_guest_waits(void) { return s_pc && p3c_cpu_waits(s_pc->cpu); }    /* for the timer */
uint32_t p3c_rest_us(uint32_t most)
{
    PC *pc = s_pc;
    if (!pc || !p3c_cpu_waits(pc->cpu) || pc->reset_request) return 0;
    uint32_t d[3] = { p3c_pit_due(pc->pit), p3c_rtc_due(pc->cmos), p3c_kbd_due(pc->i8042) };
    for (int i = 0; i < 3; i++)
        if (d[i] < most) most = d[i];
    return most;
}
bool p3c_was_shut(void) { return s_shut; }
void p3c_reset(void) { if (s_pc) s_pc->reset_request = 1; }
void p3c_pause(bool on) { p3c_clock_pause(on); }

void p3c_get_stats(p3c_stats_t *s)
{
    s->ram_kb = s_ram_kb;
    s->vram_kb = s_vram_kb;
    s->blocks_kb = (uint32_t)(p3c_pd_size / 1024);
    s->instr = s_instr;
    if (s_pc && p3c_jmp_set) s->instr += (uint32_t)((uint32_t)cpui386_get_cycle(s_pc->cpu) - (uint32_t)s_cyc);
    s->disk_rd = p3c_disk_rd;
    s->disk_wr = p3c_disk_wr;
    s->disk_us = p3c_disk_us;
    s->mem = p3c_mem_used();
    s->irq0_due = p3c_irq0_due;
    s->irq0_given = p3c_irq0_given;
    s->irq0_lost = p3c_irq0_lost;
    s->steps = s_steps;
    s->wakes = s_wakes;
    s->dev_us = s_dev_us;
    s->cpu_us = s_cpu_us;
    s->looks = s_looks;
    s->looks_kept = s_kept;
}

/* ---- keys: the core takes Linux's codes, which are set 1's scancodes up
 * to 58h; the gray ones have their own */
void p3c_key(uint16_t sc, bool down)
{
    static const struct { uint8_t e0, code; } GRAY[] = {
        { 0x1c, 96 }, { 0x1d, 97 }, { 0x35, 98 }, { 0x37, 99 }, { 0x38, 100 }, { 0x47, 102 }, { 0x48, 103 },
        { 0x49, 104 }, { 0x4b, 105 }, { 0x4d, 106 }, { 0x4f, 107 }, { 0x50, 108 }, { 0x51, 109 }, { 0x52, 110 },
        { 0x53, 111 }, { 0x5b, 125 }, { 0x5c, 126 }, { 0x5d, 127 },
    };
    if (!s_pc) return;
    if (sc < 0x59) {
        ps2_put_keycode(s_pc->kbd, down, sc);
        return;
    }
    for (size_t i = 0; i < sizeof GRAY / sizeof GRAY[0]; i++)
        if ((sc >> 8) == 0xe0 && GRAY[i].e0 == (sc & 0xff)) ps2_put_keycode(s_pc->kbd, down, GRAY[i].code);
}
void p3c_mouse(int dx, int dy, int dz, int b) { if (s_pc) ps2_mouse_event(s_pc->mouse, dx, dy, dz, b); }

int p3c_floppy(int drive, const char *path)
{
    if (!s_pc || drive < 0 || drive > 1) return -1;
    int r = 0;
    GUARD(return -1);
    r = emulink_attach_floppy(s_pc->emulink, drive, path);
    UNGUARD();
    return path ? r : 0;
}
void p3c_cd(const char *path)
{
    if (!s_pc || !s_cd || !path) return;
    GUARD(return);
    ide_change_cd(s_pc->ide2, 0, path);
    UNGUARD();
}
void p3c_flush(void) { p3c_files_flush(); }
bool p3c_flush_idle(uint32_t ms)
{
    uint32_t since;
    if (!p3c_files_dirty(&since)) return false;
    if (since < ms) return true;
    p3c_files_flush();
    return false;
}

int p3c_sound(int16_t *pcm, int n)
{
    int16_t st[2 * 256];
    int loud = 0;
    if (!s_pc) return 0;
    GUARD(return 0);
    if (!pcspk_get_active_out(s_pc->pcspk) && p3c_sb16_quiet(s_pc->sb16) && p3c_adlib_quiet(s_pc->adlib, n)) {
        UNGUARD();
        return -1;
    }
    for (int o = 0; o < n;) {
        int k = n - o < 256 ? n - o : 256;
        memset(st, 0, (size_t)k * 4);
        mixer_callback(s_pc, (uint8_t *)st, k * 4);
        for (int i = 0; i < k; i++) {
            pcm[o + i] = (int16_t)((st[2 * i] + st[2 * i + 1]) / 2);
            loud += pcm[o + i] != 0;
        }
        o += k;
    }
    UNGUARD();
    return loud;
}

/* ---- the picture */
void p3c_draw_size(int *w, int *h)
{
    *w = 640;
    *h = 400;
    PC *pc = s_pc;
    if (pc) p3c_vga_size(pc->vga, w, h);
}
bool p3c_draw(uint16_t *fb, int w, int h, bool whole)
{
    PC *pc = s_pc;
    if (!pc || !p3c_vga_sane(pc->vga)) return false;
    p3c_vga_fb(pc->vga, (uint8_t *)fb, w, h);
    s_looks++;
    /* graphics nobody has written to since the last look are where they
     * were: going through them is 300 KB of memory for nothing. One look in
     * 32 goes all the same */
    bool touched = __atomic_exchange_n(&p3c_vga_touched, 0, __ATOMIC_ACQ_REL);
    p3c_vga_all = whole || ++s_left >= 32;
    if (p3c_vga_all) {
        s_left = 0;
    } else if (!touched && p3c_vga_graphics(pc->vga)) {
        s_kept++;
        return false;
    }
    vga_refresh(pc->vga, redraw, NULL, whole);
    return p3c_vga_drew();
}
void p3c_text_put(int row, int col, uint8_t attr, const char *s)
{
    if (!s_pc || row < 0 || row > 24) return;
    uint8_t *m = (uint8_t *)s_pc->vga_mem + (row * 80 + col) * 4;
    for (; *s && col < 80; s++, col++, m += 4) {
        m[0] = (uint8_t)*s;
        m[1] = attr;
    }
}
int p3c_text(char *out, int n)
{
    if (!s_pc) return 0;
    const uint8_t *m = (uint8_t *)s_pc->vga_mem;
    int o = 0;
    for (int y = 0; y < 25; y++) {
        int l = o;
        for (int x = 0; x < 80 && o < n - 2; x++) {
            uint8_t c = m[(y * 80 + x) * 4];
            out[o++] = c >= 32 && c < 127 ? (char)c : ' ';
        }
        while (o > l && out[o - 1] == ' ') o--;
        out[o++] = '\n';
    }
    out[o] = 0;
    return o;
}
