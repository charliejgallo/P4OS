/* the VGA, and what p3c_draw() has to know of it */
#include "p3c_port.h"
#undef abort
#define abort() ((void)0)               /* it draws in another thread: an odd depth is no picture */
#pragma GCC optimize("O2")
#include "p3c.h"
volatile uint8_t p3c_vga_touched, p3c_vga_dirty[VGA_DIRTY_N];
bool p3c_vga_all;
bool p3c_vga_dirty_take(uint8_t *to)
{
    for (int i = 0; i < VGA_DIRTY_N; i++) {
        to[i] = p3c_vga_dirty[i];
        if (to[i]) p3c_vga_dirty[i] = 0;
    }
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    return !p3c_vga_all;
}
#define VGA_CAPS_W P3C_MAX_W            /* what the BIOS's VESA modes are cut to */
#define VGA_CAPS_H P3C_MAX_H
#include "../core/vga.c"
#include "p3c.h"
#include "p3c_int.h"

/* the picture's size, in the pixels vga_refresh() draws */
bool p3c_vga_size(VGAState *s, int *w, int *h)
{
    int W = s->cr[0x01] + 1;
    int H = (s->cr[0x12] | (s->cr[0x07] & 0x02) << 7 | (s->cr[0x07] & 0x40) << 3) + 1;
    if (!(s->ar_index & 0x20)) return false;            /* blank: the one before */
    if (s->gr[0x06] & 1) {
        W *= 8;
        int sh = s->gr[0x05] >> 5 & 3;
        if (sh < 2 && (s->sr[0x01] & 8)) W *= 2;
    } else {
        W *= !s->force_8dm && !(s->sr[1] & 1) ? 9 : 8;
        if (s->sr[1] & 8) W *= 2;
    }
    if (W < 160 || H < 100) return false;
    *w = W > P3C_MAX_W ? P3C_MAX_W : W;
    *h = H > P3C_MAX_H ? P3C_MAX_H : H;
    return true;
}
/* graphics out of the memory at A0000h: nothing on it moves by itself, as
 * the text's cursor does */
bool p3c_vga_graphics(VGAState *s) { return (s->ar_index & 0x20) && (s->gr[0x06] & 1); }
/* where to draw, and how big: another size is all drawn again */
void p3c_vga_fb(VGAState *s, uint8_t *data, int w, int h)
{
    FBDevice *f = s->fb_dev;
    if (f->fb_data == data && f->width == w && f->height == h) return;
    f->fb_data = data;
    f->width = w;
    f->height = h;
    f->stride = w * (BPP / 8);
    s->last_gw = 0;
    s->last_text_w1 = 0;
    p3c_vga_touched = 1;
    vga_clear_screen(s);
}
bool p3c_vga_sane(VGAState *s)
{
    if (!(s->vbe_regs[VBE_DISPI_INDEX_ENABLE] & VBE_DISPI_ENABLED)) return true;
    int b = s->vbe_regs[VBE_DISPI_INDEX_BPP];
    return b == 4 || b == 8 || b == 15 || b == 16 || b == 24 || b == 32;
}
/* did it draw anything since the last time this was asked? */
bool p3c_vga_drew(void)
{
    bool d = vga_drew;
    vga_drew = 0;
    return d;
}
