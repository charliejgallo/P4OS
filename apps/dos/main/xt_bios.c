/*
 * P4OS - DOS: the BIOS, in C.
 *
 * The ROM (F0000-FFFFF) holds what programs look at: the reset vector,
 * the date and the model byte at the end, the 8x8 font at FA6E, the
 * diskette's and the hard disk's parameter tables, the configuration
 * table of INT 15h C0h. Each of the BIOS's interrupts is a stub of a few
 * bytes there, built by bios_init(): the F1 opcode and a number trap into
 * xt_bios_hle(), which does the work on the registers and memory, and the
 * stub goes on (an IRET, the EOI of an IRQ, the INT 1Ch of the clock, the
 * INT 1Bh of Ctrl+Break).
 *
 * An interrupt that has to wait (INT 16h for a key, INT 15h's 86h) puts
 * IP back on its F1 with interrupts on: the CPU halts until the next IRQ
 * and asks again.
 *
 * The boot (INT 19h): from A: or C: as set. A disk's own boot sector at
 * 0:7C00 if it has one; the folder of the card (xt_vfat.c) has none of
 * its own: its KERNEL.SYS goes straight to 0060:0000 with the drive in
 * BL, as FreeDOS's boot sector would leave it.
 */
#include "xt.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* where things are in the ROM (offsets in F000) */
#define ROM_STUBS    0x1000
#define ROM_POST     0xE05B
#define ROM_CFGTAB   0xE6F5
#define ROM_HDTAB    0xE401
#define ROM_DPT      0xEFC7
#define ROM_VIDPAR   0xF0A4
#define ROM_FONT8    XT_ROM_FONT8
#define ROM_RESET    0xFFF0

/* the numbers after F1 */
enum {
    H_POST = 0x00, H_UNEXPECTED = 0x0F, H_INT08 = 0x08, H_INT09 = 0x09, H_INT10 = 0x10, H_INT11 = 0x11,
    H_INT12 = 0x12, H_INT13 = 0x13, H_INT14 = 0x14, H_INT15 = 0x15, H_INT16 = 0x16, H_INT17 = 0x17,
    H_INT18 = 0x18, H_INT19 = 0x19, H_INT1A = 0x1A,
};

#define BDA(o) (0x400u + (o))

/* keyboard polls closer than this many instructions, with no port read or
 * written, no video memory written and no other BIOS call between them,
 * this many times in a row: the program is only waiting (see int16).
 * FreeDOS's prompt asks every 200-700 instructions, Sudoku86 at rest every
 * 260 or 1000; a delay loop of FreeDOS's kernel that asks every 1314 must
 * not be taken for waiting (it counts turns, not time). */
#define IDLE_GAP     1200
#define IDLE_POLLS   6

#define AX (m->r.w[XR_AX])
#define BX (m->r.w[XR_BX])
#define CX (m->r.w[XR_CX])
#define DX (m->r.w[XR_DX])
#define SI (m->r.w[XR_SI])
#define DI (m->r.w[XR_DI])
#define AL (m->r.b[0])
#define AH (m->r.b[1])
#define BL (m->r.b[6])
#define BH (m->r.b[7])
#define CL (m->r.b[2])
#define CH (m->r.b[3])
#define DL (m->r.b[4])
#define DH (m->r.b[5])

static inline uint8_t rd8(xt_t *m, uint32_t a) { return xt_rb(m, a); }
static inline uint16_t rd16(xt_t *m, uint32_t a) { return xt_rw(m, a); }
static inline void wr8(xt_t *m, uint32_t a, uint8_t v) { m->mem[a & 0xFFFFF] = v; }
static inline void wr16(xt_t *m, uint32_t a, uint16_t v) { wr8(m, a, (uint8_t)v); wr8(m, a + 1, (uint8_t)(v >> 8)); }

void xt_bios_set_cf(xt_t *m, bool cf)
{
    uint32_t a = XT_SEGOFF(m->s[XS_SS], (uint16_t)(m->r.w[XR_SP] + 4));
    uint8_t f = rd8(m, a);
    wr8(m, a, (uint8_t)(cf ? f | 1 : f & ~1));
}

void xt_bios_set_zf(xt_t *m, bool zf)
{
    uint32_t a = XT_SEGOFF(m->s[XS_SS], (uint16_t)(m->r.w[XR_SP] + 4));
    uint8_t f = rd8(m, a);
    wr8(m, a, (uint8_t)(zf ? f | 0x40 : f & ~0x40));
}

/* the interrupt waits: back to its F1, interrupts on, halted until one comes */
static void wait_again(xt_t *m)
{
    m->ip = (uint16_t)(m->ip - 2);
    m->fl |= XF_IF;
    m->halted = true;
}

/* ---------------------------------------------------------------------------
 * The ROM
 * ------------------------------------------------------------------------ */

static uint16_t emit_at;

static uint16_t emit(xt_t *m, const uint8_t *b, int n)
{
    uint16_t at = emit_at;
    memcpy(m->rom + at, b, (size_t)n);
    emit_at = (uint16_t)(emit_at + n);
    return at;
}

static void vec(xt_t *m, int n, uint16_t off)
{
    wr16(m, (uint32_t)n * 4, off);
    wr16(m, (uint32_t)n * 4 + 2, 0xF000);
}

static void rom_build(xt_t *m)
{
    memset(m->rom, 0, 0x10000);
    emit_at = ROM_STUBS;
    static const uint8_t IRET[] = { 0xCF };
    static const uint8_t I08[] = { 0x50, 0x1E, 0xF1, H_INT08, 0xCD, 0x1C, 0xB0, 0x20, 0xE6, 0x20, 0x1F, 0x58, 0xCF };
    static const uint8_t I09[] = { 0x50, 0xF1, H_INT09, 0x3C, 0x01, 0x75, 0x02, 0xCD, 0x1B, 0x3C, 0x02, 0x75, 0x02,
                                   0xCD, 0x05, 0xB0, 0x20, 0xE6, 0x20, 0x58, 0xCF };
    static const uint8_t UNX[] = { 0x50, 0xF1, H_UNEXPECTED, 0x58, 0xCF };
    static const uint8_t I18[] = { 0xF1, H_INT18, 0xFB, 0xF4, 0xEB, 0xFD };
    static const uint8_t I19[] = { 0xF1, H_INT19 };
    uint16_t iret = emit(m, IRET, 1);
    for (int i = 0; i < 0x20; i++) vec(m, i, iret);
    vec(m, 0x08, emit(m, I08, sizeof I08));
    vec(m, 0x09, emit(m, I09, sizeof I09));
    uint16_t unx = emit(m, UNX, sizeof UNX);
    for (int i = 0x0A; i <= 0x0F; i++) vec(m, i, unx);
    for (int i = 0x70; i <= 0x77; i++) vec(m, i, unx);
    static const uint8_t SIMPLE[] = { H_INT10, H_INT11, H_INT12, H_INT13, H_INT14, H_INT17, H_INT1A };
    for (unsigned k = 0; k < sizeof SIMPLE; k++) {
        uint8_t s[3] = { 0xF1, SIMPLE[k], 0xCF };
        vec(m, SIMPLE[k], emit(m, s, 3));
    }
    static const uint8_t I15[] = { 0xFB, 0xF1, H_INT15, 0xCF };
    static const uint8_t I16[] = { 0xFB, 0xF1, H_INT16, 0xCF };
    vec(m, 0x15, emit(m, I15, sizeof I15));
    vec(m, 0x16, emit(m, I16, sizeof I16));
    vec(m, 0x18, emit(m, I18, sizeof I18));
    vec(m, 0x19, emit(m, I19, sizeof I19));
    vec(m, 0x1D, ROM_VIDPAR);
    vec(m, 0x1E, ROM_DPT);
    vec(m, 0x1F, XT_ROM_FONT8HI);
    vec(m, 0x41, ROM_HDTAB);
    vec(m, 0x46, ROM_HDTAB);
    /* INT 43h: the font of the graphics modes (EGA/VGA) */
    vec(m, 0x43, ROM_FONT8);

    /* the POST and the reset vector */
    m->rom[ROM_POST] = 0xF1;
    m->rom[ROM_POST + 1] = H_POST;
    static const uint8_t RST[] = { 0xEA, ROM_POST & 0xFF, ROM_POST >> 8, 0x00, 0xF0 };
    memcpy(m->rom + ROM_RESET, RST, sizeof RST);
    memcpy(m->rom + 0xFFF5, "01/15/88", 8);
    m->rom[0xFFFE] = m->cfg.cpu == XT_CPU_286 ? 0xFC : 0xFE;

    /* the 8x8 font: the first half where IBM's is, the upper one for INT 1Fh */
    memcpy(m->rom + ROM_FONT8, xt_font8, 128 * 8);
    memcpy(m->rom + XT_ROM_FONT8HI, xt_font8 + 128 * 8, 128 * 8);
    memcpy(m->rom + XT_ROM_FONT14, xt_font14, 256 * 14);
    memcpy(m->rom + XT_ROM_FONT16, xt_font16, 256 * 16);
    /* the diskette's parameters (1.44 MB) */
    static const uint8_t DPT[11] = { 0xAF, 0x02, 0x25, 0x02, 18, 0x1B, 0xFF, 0x6C, 0xF6, 0x0F, 0x08 };
    memcpy(m->rom + ROM_DPT, DPT, sizeof DPT);
    /* the configuration table */
    static const uint8_t CFG[10] = { 8, 0, 0xFC, 0x00, 0x01, 0x70, 0x00, 0x00, 0x00, 0x00 };
    memcpy(m->rom + ROM_CFGTAB, CFG, sizeof CFG);
    m->rom[ROM_CFGTAB + 2] = m->rom[0xFFFE];
    /* the video parameter table's place, for INT 1Dh (contents unused) */
    m->rom[ROM_VIDPAR] = 0x38;
    /* a copyright line where the IBM one was: some programs look for "IBM" */
    memcpy(m->rom + 0xE000, "P4OS DOS BIOS (c) 2026 P4OS authors, Apache-2.0", 47);
}

/* ---------------------------------------------------------------------------
 * The BIOS's data
 * ------------------------------------------------------------------------ */

static uint32_t ticks_now(void)
{
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    uint32_t s = (uint32_t)(tm.tm_hour * 3600 + tm.tm_min * 60 + tm.tm_sec);
    return (uint32_t)((uint64_t)s * 1573040 / 86400);
}

static int hd_count(xt_t *m)
{
    return (m->disk[2] ? 1 : 0) + (m->disk[3] ? 1 : 0);
}

static void bda_init(xt_t *m)
{
    memset(m->mem + 0x400, 0, 0x100);
    if (m->cfg.mouse) wr16(m, BDA(0x00), 0x3F8);
    uint16_t eq = 0x0001 | (1 << 6);            /* two floppy drives */
    if (m->v.card == XT_VID_CGA) eq |= 2 << 4;
    else if (m->v.card == XT_VID_HGC) eq |= 3 << 4;
    if (m->cfg.mouse) eq |= 1 << 9;
    if (m->cfg.joy) eq |= 1 << 12;
    wr16(m, BDA(0x10), eq);
    wr16(m, BDA(0x13), (uint16_t)m->cfg.mem_kb);
    wr16(m, BDA(0x1A), 0x1E);
    wr16(m, BDA(0x1C), 0x1E);
    wr16(m, BDA(0x80), 0x1E);
    wr16(m, BDA(0x82), 0x3E);
    wr16(m, BDA(0x6C), (uint16_t)ticks_now());
    wr16(m, BDA(0x6E), (uint16_t)(ticks_now() >> 16));
    wr8(m, BDA(0x75), (uint8_t)hd_count(m));
    wr8(m, BDA(0x96), 0x10);                    /* a 101-key keyboard */
    wr16(m, BDA(0x72), 0x0000);
}

void xt_bios_init(xt_t *m)
{
    memset(m->mem, 0, 0x500);
    rom_build(m);
    bda_init(m);
    m->ip = 0xFFF0;
    xt_cpu_setseg(m, XS_CS, 0xF000);
    m->boot_failed = false;
}

/* ---------------------------------------------------------------------------
 * The disks (INT 13h)
 * ------------------------------------------------------------------------ */

static xt_disk_t *drive(xt_t *m, uint8_t dl, int *slot)
{
    if (dl < 2) {
        *slot = dl;
        return m->disk[dl];
    }
    if (dl & 0x80) {
        int k = dl & 0x7F, seen = 0;
        for (int i = 2; i < XT_DRIVES; i++) {
            if (!m->disk[i]) continue;
            if (seen++ == k) {
                *slot = i;
                return m->disk[i];
            }
        }
    }
    *slot = -1;
    return NULL;
}

static void disk_done(xt_t *m, int slot, uint8_t status)
{
    AH = status;
    if (slot >= 0) m->disk_status[slot] = status;
    if (slot >= 2) wr8(m, BDA(0x74), status);
    else wr8(m, BDA(0x41), status);
    xt_bios_set_cf(m, status != 0);
}

static bool xfer(xt_t *m, xt_disk_t *d, uint32_t lba, int n, uint32_t buf, bool write)
{
    uint8_t sec[512];
    for (int i = 0; i < n; i++) {
        if (write) {
            for (int k = 0; k < 512; k++) sec[k] = rd8(m, buf + (uint32_t)i * 512 + k);
            if (!xt_disk_write(d, lba + (uint32_t)i, sec, 1)) return false;
        } else {
            if (!xt_disk_read(d, lba + (uint32_t)i, sec, 1)) return false;
            for (int k = 0; k < 512; k++) xt_wb(m, buf + (uint32_t)i * 512 + k, sec[k]);
        }
    }
    return true;
}

static void int13(xt_t *m)
{
    int slot;
    xt_disk_t *d = drive(m, DL, &slot);
    uint8_t fn = AH;
    bool hd = (DL & 0x80) != 0;
    if (fn == 0x00 || fn == 0x0D) {
        disk_done(m, slot, 0);
        return;
    }
    if (fn == 0x01) {
        uint8_t s = slot >= 0 ? m->disk_status[slot] : 0;
        AL = s;
        disk_done(m, slot, 0);
        return;
    }
    if (fn == 0x08) {
        if (!hd && DL < 2) {
            /* the drive is there even without a disk */
            uint32_t cyl = d ? d->cyl : 80, heads = d ? d->heads : 2, spt = d ? d->spt : 18;
            AX = 0;
            BL = d ? d->ftype : 4;
            CH = (uint8_t)(cyl - 1);
            CL = (uint8_t)(spt | (((cyl - 1) >> 2) & 0xC0));
            DH = (uint8_t)(heads - 1);
            DL = 2;
            xt_cpu_setseg(m, XS_ES, 0xF000);
            DI = ROM_DPT;
            disk_done(m, slot, 0);
            return;
        }
        if (!d) {
            disk_done(m, slot, 0x07);
            return;
        }
        uint32_t cyl = d->cyl > 1024 ? 1024 : d->cyl;
        CH = (uint8_t)(cyl - 1);
        CL = (uint8_t)(d->spt | (((cyl - 1) >> 2) & 0xC0));
        DH = (uint8_t)(d->heads - 1);
        DL = (uint8_t)hd_count(m);
        AL = 0;
        disk_done(m, slot, 0);
        return;
    }
    if (fn == 0x15) {
        if (!hd) {
            AH = DL < 2 ? 0x02 : 0x00;
            xt_bios_set_cf(m, false);
            return;
        }
        if (!d) {
            AH = 0;
            xt_bios_set_cf(m, false);
            return;
        }
        AH = 0x03;
        CX = (uint16_t)(d->total >> 16);
        DX = (uint16_t)d->total;
        xt_bios_set_cf(m, false);
        return;
    }
    if (fn == 0x16) {
        if (DL < 2 && m->changed[DL]) {
            m->changed[DL] = false;
            disk_done(m, slot, 0x06);
            return;
        }
        disk_done(m, slot, d ? 0 : 0x80);
        return;
    }
    if (fn == 0x17 || fn == 0x18) {
        if (fn == 0x18 && d) {
            xt_cpu_setseg(m, XS_ES, 0xF000);
            DI = ROM_DPT;
        }
        disk_done(m, slot, d ? 0 : 0x80);
        return;
    }
    if (!d) {
        disk_done(m, slot, hd ? 0x01 : 0x80);
        return;
    }
    switch (fn) {
    case 0x02: case 0x03: case 0x04: case 0x05: {
        uint32_t c = CH | ((uint32_t)(CL & 0xC0) << 2), h = DH, s = CL & 0x3F;
        int n = AL;
        if (fn == 0x05) {
            s = 1;
            n = (int)d->spt;
        }
        if (!s || s > d->spt || h >= d->heads || c >= d->cyl) {
            AL = 0;
            disk_done(m, slot, 0x04);
            return;
        }
        uint32_t lba = (c * d->heads + h) * d->spt + s - 1;
        if (lba + (uint32_t)n > d->total) n = (int)(d->total - lba);
        bool ok = true;
        if (fn == 0x02) ok = xfer(m, d, lba, n, XT_SEGOFF(m->s[XS_ES], BX), false);
        else if (fn == 0x03) ok = !d->ro && xfer(m, d, lba, n, XT_SEGOFF(m->s[XS_ES], BX), true);
        else if (fn == 0x05) {
            if (d->ro) ok = false;
            else {
                uint8_t sec[512];
                memset(sec, 0xF6, sizeof sec);
                for (int i = 0; i < n && ok; i++) ok = xt_disk_write(d, lba + (uint32_t)i, sec, 1);
            }
        }
        if (fn != 0x05) AL = ok ? (uint8_t)n : 0;
        disk_done(m, slot, ok ? 0 : (d->ro ? 0x03 : 0x04));
        return;
    }
    case 0x0C: case 0x10: case 0x11: case 0x14:
        disk_done(m, slot, 0);
        return;
    case 0x41:
        if (!hd || BX != 0x55AA) {
            disk_done(m, slot, 0x01);
            return;
        }
        BX = 0xAA55;
        CX = 0x0001;
        AH = 0x21;
        xt_bios_set_cf(m, false);
        return;
    case 0x42: case 0x43: case 0x44: case 0x47: {
        uint32_t p = XT_SEGOFF(m->s[XS_DS], SI);
        int n = rd16(m, p + 2);
        uint32_t buf = XT_SEGOFF(rd16(m, p + 6), rd16(m, p + 4));
        uint32_t lba = rd16(m, p + 8) | (uint32_t)rd16(m, p + 10) << 16;
        if (rd16(m, p + 12) || rd16(m, p + 14) || lba >= d->total) {
            disk_done(m, slot, 0x04);
            return;
        }
        if (lba + (uint32_t)n > d->total) n = (int)(d->total - lba);
        bool ok = true;
        if (fn == 0x42) ok = xfer(m, d, lba, n, buf, false);
        else if (fn == 0x43) ok = !d->ro && xfer(m, d, lba, n, buf, true);
        wr16(m, p + 2, ok ? (uint16_t)n : 0);
        disk_done(m, slot, ok ? 0 : 0x04);
        return;
    }
    case 0x48: {
        uint32_t p = XT_SEGOFF(m->s[XS_DS], SI);
        wr16(m, p, 0x1A);
        wr16(m, p + 2, 0x0002);
        wr16(m, p + 4, (uint16_t)d->cyl); wr16(m, p + 6, (uint16_t)(d->cyl >> 16));
        wr16(m, p + 8, (uint16_t)d->heads); wr16(m, p + 10, 0);
        wr16(m, p + 12, (uint16_t)d->spt); wr16(m, p + 14, 0);
        wr16(m, p + 16, (uint16_t)d->total); wr16(m, p + 18, (uint16_t)(d->total >> 16));
        wr16(m, p + 20, 0); wr16(m, p + 22, 0);
        wr16(m, p + 24, 512);
        disk_done(m, slot, 0);
        return;
    }
    default:
        disk_done(m, slot, 0x01);
        return;
    }
}

/* ---------------------------------------------------------------------------
 * The keyboard (INT 9 and INT 16h)
 * ------------------------------------------------------------------------ */

/* scancode -> normal, shift, ctrl, alt (scan << 8 | ASCII) */
static const uint16_t KEYS[0x59][4] = {
    { 0, 0, 0, 0 },
    { 0x011B, 0x011B, 0x011B, 0x0100 },
    { 0x0231, 0x0221, 0x0000, 0x7800 }, { 0x0332, 0x0340, 0x0300, 0x7900 }, { 0x0433, 0x0423, 0x0000, 0x7A00 },
    { 0x0534, 0x0524, 0x0000, 0x7B00 }, { 0x0635, 0x0625, 0x0000, 0x7C00 }, { 0x0736, 0x075E, 0x071E, 0x7D00 },
    { 0x0837, 0x0826, 0x0000, 0x7E00 }, { 0x0938, 0x092A, 0x0000, 0x7F00 }, { 0x0A39, 0x0A28, 0x0000, 0x8000 },
    { 0x0B30, 0x0B29, 0x0000, 0x8100 }, { 0x0C2D, 0x0C5F, 0x0C1F, 0x8200 }, { 0x0D3D, 0x0D2B, 0x0000, 0x8300 },
    { 0x0E08, 0x0E08, 0x0E7F, 0x0E00 }, { 0x0F09, 0x0F00, 0x9400, 0xA500 },
    { 0x1071, 0x1051, 0x1011, 0x1000 }, { 0x1177, 0x1157, 0x1117, 0x1100 }, { 0x1265, 0x1245, 0x1205, 0x1200 },
    { 0x1372, 0x1352, 0x1312, 0x1300 }, { 0x1474, 0x1454, 0x1414, 0x1400 }, { 0x1579, 0x1559, 0x1519, 0x1500 },
    { 0x1675, 0x1655, 0x1615, 0x1600 }, { 0x1769, 0x1749, 0x1709, 0x1700 }, { 0x186F, 0x184F, 0x180F, 0x1800 },
    { 0x1970, 0x1950, 0x1910, 0x1900 }, { 0x1A5B, 0x1A7B, 0x1A1B, 0x1A00 }, { 0x1B5D, 0x1B7D, 0x1B1D, 0x1B00 },
    { 0x1C0D, 0x1C0D, 0x1C0A, 0x1C00 }, { 0, 0, 0, 0 },
    { 0x1E61, 0x1E41, 0x1E01, 0x1E00 }, { 0x1F73, 0x1F53, 0x1F13, 0x1F00 }, { 0x2064, 0x2044, 0x2004, 0x2000 },
    { 0x2166, 0x2146, 0x2106, 0x2100 }, { 0x2267, 0x2247, 0x2207, 0x2200 }, { 0x2368, 0x2348, 0x2308, 0x2300 },
    { 0x246A, 0x244A, 0x240A, 0x2400 }, { 0x256B, 0x254B, 0x250B, 0x2500 }, { 0x266C, 0x264C, 0x260C, 0x2600 },
    { 0x273B, 0x273A, 0x0000, 0x2700 }, { 0x2827, 0x2822, 0x0000, 0x2800 }, { 0x2960, 0x297E, 0x0000, 0x2900 },
    { 0, 0, 0, 0 }, { 0x2B5C, 0x2B7C, 0x2B1C, 0x2B00 },
    { 0x2C7A, 0x2C5A, 0x2C1A, 0x2C00 }, { 0x2D78, 0x2D58, 0x2D18, 0x2D00 }, { 0x2E63, 0x2E43, 0x2E03, 0x2E00 },
    { 0x2F76, 0x2F56, 0x2F16, 0x2F00 }, { 0x3062, 0x3042, 0x3002, 0x3000 }, { 0x316E, 0x314E, 0x310E, 0x3100 },
    { 0x326D, 0x324D, 0x320D, 0x3200 }, { 0x332C, 0x333C, 0x0000, 0x3300 }, { 0x342E, 0x343E, 0x0000, 0x3400 },
    { 0x352F, 0x353F, 0x0000, 0x3500 }, { 0, 0, 0, 0 }, { 0x372A, 0x372A, 0x9600, 0x3700 }, { 0, 0, 0, 0 },
    { 0x3920, 0x3920, 0x3920, 0x3920 }, { 0, 0, 0, 0 },
    { 0x3B00, 0x5400, 0x5E00, 0x6800 }, { 0x3C00, 0x5500, 0x5F00, 0x6900 }, { 0x3D00, 0x5600, 0x6000, 0x6A00 },
    { 0x3E00, 0x5700, 0x6100, 0x6B00 }, { 0x3F00, 0x5800, 0x6200, 0x6C00 }, { 0x4000, 0x5900, 0x6300, 0x6D00 },
    { 0x4100, 0x5A00, 0x6400, 0x6E00 }, { 0x4200, 0x5B00, 0x6500, 0x6F00 }, { 0x4300, 0x5C00, 0x6600, 0x7000 },
    { 0x4400, 0x5D00, 0x6700, 0x7100 }, { 0, 0, 0, 0 }, { 0, 0, 0, 0 },
    { 0x4700, 0x4737, 0x7700, 0x0000 }, { 0x4800, 0x4838, 0x8D00, 0x0000 }, { 0x4900, 0x4939, 0x8400, 0x0000 },
    { 0x4A2D, 0x4A2D, 0x8E00, 0x4A00 }, { 0x4B00, 0x4B34, 0x7300, 0x0000 }, { 0x4C00, 0x4C35, 0x8F00, 0x0000 },
    { 0x4D00, 0x4D36, 0x7400, 0x0000 }, { 0x4E2B, 0x4E2B, 0x9000, 0x4E00 }, { 0x4F00, 0x4F31, 0x7500, 0x0000 },
    { 0x5000, 0x5032, 0x9100, 0x0000 }, { 0x5100, 0x5133, 0x7600, 0x0000 }, { 0x5200, 0x5230, 0x9200, 0x0000 },
    { 0x5300, 0x532E, 0x9300, 0x0000 }, { 0, 0, 0, 0 }, { 0, 0, 0, 0 }, { 0x565C, 0x567C, 0x0000, 0x0000 },
    { 0x8500, 0x8700, 0x8900, 0x8B00 }, { 0x8600, 0x8800, 0x8A00, 0x8C00 },
};

static bool kb_put(xt_t *m, uint16_t key)
{
    uint16_t head = rd16(m, BDA(0x1A)), tail = rd16(m, BDA(0x1C));
    uint16_t start = rd16(m, BDA(0x80)), end = rd16(m, BDA(0x82));
    if (start < 0x1E || end > 0x3E || start >= end) start = 0x1E, end = 0x3E;
    uint16_t nt = (uint16_t)(tail + 2);
    if (nt >= end) nt = start;
    if (nt == head) return false;
    wr16(m, 0x400u + tail, key);
    wr16(m, BDA(0x1C), nt);
    return true;
}

/* INT 9's work: returns 1 for Ctrl+Break, 2 for Print Screen, 0 else */
static int int09(xt_t *m)
{
    uint8_t sc = xt_in(m, 0x60);
    uint8_t f1 = rd8(m, BDA(0x17)), f2 = rd8(m, BDA(0x18)), f3 = rd8(m, BDA(0x96));
    if (sc == 0xE0) {
        wr8(m, BDA(0x96), (uint8_t)(f3 | 0x02));
        return 0;
    }
    if (sc == 0xE1) {
        wr8(m, BDA(0x96), (uint8_t)(f3 | 0x01));
        return 0;
    }
    if (sc == 0xFA || sc == 0xFE || sc == 0x00 || sc == 0xFF) return 0;      /* ACK, resend, overrun */
    bool e0 = f3 & 0x02, e1 = f3 & 0x01;
    f3 &= (uint8_t)~0x03;
    wr8(m, BDA(0x96), f3);
    if (e1) {
        if ((sc & 0x7F) == 0x45 && !(sc & 0x80)) wr8(m, BDA(0x18), (uint8_t)(f2 | 0x08));   /* Pause */
        return 0;
    }
    bool up = sc & 0x80;
    uint8_t k = sc & 0x7F;
    int ret = 0;

    /* the shifts */
    switch (k) {
    case 0x2A: case 0x36:
        if (e0) return 0;                       /* the fake shifts around the gray keys */
        if (up) f1 &= (uint8_t)~(k == 0x2A ? 0x02 : 0x01);
        else f1 |= (uint8_t)(k == 0x2A ? 0x02 : 0x01);
        wr8(m, BDA(0x17), f1);
        return 0;
    case 0x1D:
        if (e0) f3 = (uint8_t)(up ? f3 & ~0x04 : f3 | 0x04);
        else f2 = (uint8_t)(up ? f2 & ~0x01 : f2 | 0x01);
        f1 = (uint8_t)(((f2 & 0x01) || (f3 & 0x04)) ? f1 | 0x04 : f1 & ~0x04);
        wr8(m, BDA(0x17), f1);
        wr8(m, BDA(0x18), f2);
        wr8(m, BDA(0x96), f3);
        return 0;
    case 0x38:
        if (e0) f3 = (uint8_t)(up ? f3 & ~0x08 : f3 | 0x08);
        else f2 = (uint8_t)(up ? f2 & ~0x02 : f2 | 0x02);
        f1 = (uint8_t)(((f2 & 0x02) || (f3 & 0x08)) ? f1 | 0x08 : f1 & ~0x08);
        wr8(m, BDA(0x17), f1);
        wr8(m, BDA(0x18), f2);
        wr8(m, BDA(0x96), f3);
        if (up && !(f1 & 0x08)) {
            uint8_t acc = rd8(m, BDA(0x19));
            if (acc) kb_put(m, acc);
            wr8(m, BDA(0x19), 0);
        }
        return 0;
    case 0x3A: case 0x45: case 0x46: {
        uint8_t bit = k == 0x3A ? 0x40 : k == 0x45 ? 0x20 : 0x10;
        if (k == 0x46 && (f1 & 0x04) && !up) {   /* Ctrl+Break */
            wr16(m, BDA(0x1A), rd16(m, BDA(0x80)));
            wr16(m, BDA(0x1C), rd16(m, BDA(0x80)));
            wr8(m, BDA(0x71), 0x80);
            kb_put(m, 0x0000);
            return 1;
        }
        if (k == 0x45 && (f1 & 0x04) && !up) {   /* Ctrl+NumLock: pause */
            wr8(m, BDA(0x18), (uint8_t)(f2 | 0x08));
            return 0;
        }
        if (up) f2 &= (uint8_t)~bit;
        else if (!(f2 & bit)) {
            f2 |= bit;
            f1 ^= bit;
        }
        wr8(m, BDA(0x17), f1);
        wr8(m, BDA(0x18), f2);
        return 0;
    }
    default: break;
    }
    if (up) {
        if (k == 0x52) wr8(m, BDA(0x18), (uint8_t)(f2 & ~0x80));
        return 0;
    }
    /* a key: the pause ends */
    if (f2 & 0x08) {
        wr8(m, BDA(0x18), (uint8_t)(f2 & ~0x08));
        return 0;
    }
    bool shift = f1 & 0x03, ctrl = f1 & 0x04, alt = f1 & 0x08;
    if (k == 0x53 && ctrl && alt) {
        wr16(m, BDA(0x72), 0x1234);
        m->reboot = true;
        return 0;
    }
    if (k == 0x37 && e0) {                       /* Print Screen */
        return ctrl ? 0 : 2;
    }
    if (k == 0x52 && (e0 || ((f1 & 0x20) != 0) == shift)) {
        if (!(f2 & 0x80)) f1 ^= 0x80;
        f2 |= 0x80;
        wr8(m, BDA(0x17), f1);
        wr8(m, BDA(0x18), f2);
    }
    if (k >= 0x59) return 0;
    uint16_t key;
    bool pad = k >= 0x47 && k <= 0x53 && k != 0x4A && k != 0x4E;
    if (e0) {
        /* the gray keys: their own codes */
        if (k == 0x1C) key = alt ? 0xA600 : ctrl ? 0xE00A : 0xE00D;
        else if (k == 0x35) key = alt ? 0xA400 : ctrl ? 0x9500 : 0xE02F;
        else if (pad) {
            static const uint8_t ALT[13] = { 0x97, 0x98, 0x99, 0, 0x9B, 0, 0x9D, 0, 0x9F, 0xA0, 0xA1, 0xA2, 0xA3 };
            if (alt) key = (uint16_t)(ALT[k - 0x47] << 8);
            else if (ctrl) key = (uint16_t)((KEYS[k][2] & 0xFF00) | 0xE0);
            else key = (uint16_t)(k << 8 | 0xE0);
        } else {
            key = KEYS[k][alt ? 3 : ctrl ? 2 : shift ? 1 : 0];
        }
    } else if (alt && pad) {
        /* Alt and the number pad's digits: a character by its number */
        static const int8_t DIG[13] = { 7, 8, 9, -1, 4, 5, 6, -1, 1, 2, 3, 0, -1 };
        int dgt = DIG[k - 0x47];
        if (dgt >= 0) wr8(m, BDA(0x19), (uint8_t)(rd8(m, BDA(0x19)) * 10 + dgt));
        return 0;
    } else if (alt) {
        key = KEYS[k][3];
    } else if (ctrl) {
        key = KEYS[k][2];
    } else {
        bool letter = (KEYS[k][0] & 0xFF) >= 'a' && (KEYS[k][0] & 0xFF) <= 'z';
        bool use_shift = shift;
        if (letter && (f1 & 0x40)) use_shift = !use_shift;
        if (pad && (f1 & 0x20)) use_shift = !use_shift;
        key = KEYS[k][use_shift ? 1 : 0];
    }
    if (key) kb_put(m, key);
    return ret;
}

static void int16(xt_t *m)
{
    uint8_t fn = AH;
    uint16_t head = rd16(m, BDA(0x1A)), tail = rd16(m, BDA(0x1C));
    uint16_t start = rd16(m, BDA(0x80)), end = rd16(m, BDA(0x82));
    if (start < 0x1E || end > 0x3E || start >= end) start = 0x1E, end = 0x3E;
    switch (fn) {
    case 0x00: case 0x10: {
        for (;;) {
            if (head == tail) {
                wait_again(m);
                return;
            }
            uint16_t key = rd16(m, 0x400u + head);
            head = (uint16_t)(head + 2);
            if (head >= end) head = start;
            wr16(m, BDA(0x1A), head);
            if (fn == 0x00) {
                if ((key & 0xFF) == 0xE0 && (key >> 8)) key &= 0xFF00;
                else if (key >> 8 >= 0x85 && !(key & 0xFF)) continue;     /* F11, F12... */
            } else if ((key & 0xFF) == 0xE0 && !(key >> 8)) {
                key = 0x00E0;
            }
            AX = key;
            return;
        }
    }
    case 0x01: case 0x11: {
        while (head != tail) {
            uint16_t key = rd16(m, 0x400u + head);
            if (fn == 0x01) {
                if ((key & 0xFF) == 0xE0 && (key >> 8)) key &= 0xFF00;
                else if (key >> 8 >= 0x85 && !(key & 0xFF)) {
                    head = (uint16_t)(head + 2);
                    if (head >= end) head = start;
                    wr16(m, BDA(0x1A), head);
                    continue;
                }
            }
            AX = key;
            xt_bios_set_zf(m, false);
            return;
        }
        xt_bios_set_zf(m, true);
        /* Nothing waiting. A program that asks again and again with little
         * else in between (DOS at its prompt, a "press a key" loop) is idle:
         * the CPU sleeps until the next interrupt - the timer's, a key's,
         * the mouse's - instead of spinning through the same few
         * instructions. A game that draws, sounds or talks to a port between
         * two looks is never taken for idle, nor one that thinks for long
         * (a chess program looking at the keyboard now and then), nor a
         * delay loop that counts its turns. */
#ifdef XT_TRACE
        if (getenv("XT_POLL")) fprintf(stderr, "poll gap %u\n", (unsigned)(m->icount - m->poll_icount));
#endif
        if (m->icount - m->poll_icount < IDLE_GAP && m->activity == m->poll_activity) {
            /* never from inside an interrupt still in service: nothing of its
             * priority or below could come to wake it */
            if (++m->poll_n >= IDLE_POLLS && !m->pic[0].isr && !m->pic[1].isr && (m->fl & XF_IF)) {
                m->poll_n = 0;
                m->halted = true;
                m->idle_halts++;
            }
        } else {
            m->poll_n = 0;
        }
        m->poll_icount = m->icount;
        m->poll_activity = m->activity;
        return;
    }
    case 0x02: AL = rd8(m, BDA(0x17)); return;
    case 0x12: {
        uint8_t f2 = rd8(m, BDA(0x18)), f3 = rd8(m, BDA(0x96));
        AL = rd8(m, BDA(0x17));
        AH = (uint8_t)((f2 & 0x73) | ((f3 & 0x04) ? 0x04 : 0) | ((f3 & 0x08) ? 0x08 : 0) | ((f2 & 0x01) ? 0x01 : 0) |
                       ((f2 & 0x02) ? 0x02 : 0));
        return;
    }
    case 0x05:
        AL = kb_put(m, CX) ? 0 : 1;
        return;
    case 0x03: case 0x04: case 0x09: case 0x0A:
        return;
    default:
        return;
    }
}

/* ---------------------------------------------------------------------------
 * The rest of the interrupts
 * ------------------------------------------------------------------------ */

static uint8_t bcd(int v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }

static void int1a(xt_t *m)
{
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    switch (AH) {
    case 0x00:
        CX = rd16(m, BDA(0x6E));
        DX = rd16(m, BDA(0x6C));
        AL = rd8(m, BDA(0x70));
        wr8(m, BDA(0x70), 0);
        return;
    case 0x01:
        wr16(m, BDA(0x6E), CX);
        wr16(m, BDA(0x6C), DX);
        wr8(m, BDA(0x70), 0);
        return;
    case 0x02:
        CH = bcd(tm.tm_hour);
        CL = bcd(tm.tm_min);
        DH = bcd(tm.tm_sec);
        DL = 0;
        xt_bios_set_cf(m, false);
        return;
    case 0x04:
        CH = bcd((tm.tm_year + 1900) / 100);
        CL = bcd(tm.tm_year % 100);
        DH = bcd(tm.tm_mon + 1);
        DL = bcd(tm.tm_mday);
        xt_bios_set_cf(m, false);
        return;
    case 0x03: case 0x05: case 0x06: case 0x07:
        xt_bios_set_cf(m, false);
        return;
    default:
        xt_bios_set_cf(m, true);
        return;
    }
}

static void int15(xt_t *m)
{
    static uint64_t wait_until;
    static bool waiting;
    switch (AH) {
    case 0x4F:
        xt_bios_set_cf(m, true);
        return;
    case 0x86: {
        uint64_t now = xt_now(m);
        if (!waiting) {
            uint32_t us = (uint32_t)CX << 16 | DX;
            wait_until = now + (uint64_t)us * XT_PIT_HZ / 1000000u;
            waiting = true;
        }
        if (now < wait_until) {
            m->ip = (uint16_t)(m->ip - 2);      /* again, burning the time */
            m->cyc -= 400;
            return;
        }
        waiting = false;
        xt_bios_set_cf(m, false);
        AH = 0;
        return;
    }
    case 0x87: {                                /* move a block, above 1 MB too (a 286) */
        if (m->cfg.cpu != XT_CPU_286) break;
        /* ES:SI: a GDT; the source's descriptor at 10h, the target's at 18h */
        uint32_t g = XT_SEGOFF(m->s[XS_ES], m->r.w[XR_SI]);
        uint32_t src = rd16(m, g + 0x12) | (uint32_t)rd8(m, g + 0x14) << 16;
        uint32_t dst = rd16(m, g + 0x1A) | (uint32_t)rd8(m, g + 0x1C) << 16;
        uint32_t n = (uint32_t)m->r.w[XR_CX] * 2;
        if (n > 0x10000) {
            AH = 0x03;                          /* bad count: as a 286's BIOS, a GDT error */
            xt_bios_set_cf(m, true);
            return;
        }
        bool a20 = m->a20;
        xt_set_a20(m, true);                    /* in protected mode the 24 bits */
        for (uint32_t i = 0; i < n; i++) xt_wb(m, dst + i, xt_rb(m, src + i));
        xt_set_a20(m, a20);
        m->cyc -= (int32_t)(n * 2);             /* the 286 copies a word in some 4 cycles */
        AH = 0;
        xt_bios_set_cf(m, false);
        return;
    }
    case 0x89:                                  /* into protected mode (ES:SI a GDT) */
        if (m->cfg.cpu != XT_CPU_286) break;
        xt_pm_bios_enter(m, XT_SEGOFF(m->s[XS_ES], m->r.w[XR_SI]), BH, BL);
        return;                                 /* a bad GDT: its fault waits */
    case 0x88:                                  /* the extended memory, KB */
        AX = m->cfg.cpu == XT_CPU_286 ? (uint16_t)m->cfg.ext_kb : 0;
        xt_bios_set_cf(m, m->cfg.cpu != XT_CPU_286);
        return;
    case 0x24:                                  /* A20 (PS/2 and later BIOSes) */
        if (m->cfg.cpu != XT_CPU_286) break;
        switch (AL) {
        case 0x00: xt_set_a20(m, false); AH = 0; break;
        case 0x01: xt_set_a20(m, true); AH = 0; break;
        case 0x02: AH = 0; AL = m->a20 ? 1 : 0; m->r.w[XR_CX] = 0; break;
        case 0x03: AH = 0; m->r.w[XR_BX] = 3; break;    /* the 8042 and port 92h */
        default: AH = 0x86; xt_bios_set_cf(m, true); return;
        }
        xt_bios_set_cf(m, false);
        return;
    case 0xC0:
        xt_cpu_setseg(m, XS_ES, 0xF000);
        BX = ROM_CFGTAB;
        AH = 0;
        xt_bios_set_cf(m, false);
        return;
    case 0x90: case 0x91:
        AH = 0;
        xt_bios_set_cf(m, false);
        return;
    default:
        break;
    }
    AH = 0x86;                                  /* not here (an XT's 87h, 88h, 24h) */
    xt_bios_set_cf(m, true);
}

/* An AT's CPU reset with the memory kept: what the shutdown byte (CMOS
 * 0Fh) asks for. 05h: the PICs' EOI and a far jump through 40:67; 0Ah:
 * the jump without the EOI; 0Bh, 0Ch: SS:SP from 40:67 and an IRET, a
 * RETF; 09h: a block move's return (below). Anything else is a power on. The way DOS extenders, HIMEM and
 * Windows's DOSX come back from protected mode on a 286. */
void xt_bios_warm_reset(xt_t *m)
{
    uint8_t why = m->cmos[0x0F];
#ifdef XT_HOST
    if (getenv("XT_PMLOG"))
        fprintf(stderr, "cpu reset: shutdown byte %02X, from %04X:%04X pm %d, to %04X:%04X\n", why, m->s[XS_CS], m->ip,
                m->pm, xt_rw(m, 0x469), xt_rw(m, 0x467));
#endif
    m->cmos[0x0F] = 0;
    m->cpu_reset = false;
    xt_cpu_reset(m);
    uint16_t off = rd16(m, BDA(0x67)), seg = rd16(m, BDA(0x69));
    switch (why) {
    case 0x05:
        xt_out(m, 0xA0, 0x20);
        xt_out(m, 0x20, 0x20);
        /* fall through */
    case 0x0A:
        xt_cpu_setseg(m, XS_CS, seg);
        m->ip = off;
        break;
    case 0x09:
        /* the end of an AT BIOS's own block move (INT 15h 87h): SS:SP from
         * 40:67, then what it saved there: DS, ES, the eight registers
         * (POPA's order) and the INT's frame. DOS extenders (Windows's
         * DOSX) come back to real mode by it, the frame their own. */
        xt_cpu_setseg(m, XS_SS, seg);
        m->r.w[XR_SP] = off;
        xt_cpu_setseg(m, XS_DS, xt_cpu_pop(m));
        xt_cpu_setseg(m, XS_ES, xt_cpu_pop(m));
        {
            static const int POPA[8] = { XR_DI, XR_SI, XR_BP, XR_SP, XR_BX, XR_DX, XR_CX, XR_AX };
            for (int i = 0; i < 8; i++) {
                uint16_t v = xt_cpu_pop(m);
                if (POPA[i] != XR_SP) m->r.w[POPA[i]] = v;
            }
        }
        m->ip = xt_cpu_pop(m);
        xt_cpu_setseg(m, XS_CS, xt_cpu_pop(m));
        m->fl = (uint16_t)(xt_cpu_pop(m) & 0x0FD5);
        break;
    case 0x0B: case 0x0C:
        xt_cpu_setseg(m, XS_SS, seg);
        m->r.w[XR_SP] = off;
        m->ip = xt_cpu_pop(m);
        xt_cpu_setseg(m, XS_CS, xt_cpu_pop(m));
        if (why == 0x0B) m->fl = (uint16_t)(xt_cpu_pop(m) & 0x0FD5);
        break;
    default:
        m->reboot = true;                       /* a power on: the app's, the host's */
        break;
    }
}

/* an IRQ nobody handles: masked, so it stops */
static void unexpected(xt_t *m)
{
    for (int k = 1; k >= 0; k--) {
        uint8_t isr;
        xt_out(m, k ? 0xA0 : 0x20, 0x0B);
        isr = xt_in(m, k ? 0xA0 : 0x20);
        xt_out(m, k ? 0xA0 : 0x20, 0x0A);
        for (int i = 0; i < 8; i++) {
            if (!(isr & (1 << i))) continue;
            if (k == 0 && i == 2) continue;
            uint16_t port = k ? 0xA1 : 0x21;
            xt_out(m, port, (uint8_t)(xt_in(m, port) | (1 << i)));
            xt_out(m, k ? 0xA0 : 0x20, 0x20);
            if (k) xt_out(m, 0x20, 0x20);
            return;
        }
    }
}

/* ---------------------------------------------------------------------------
 * The boot
 * ------------------------------------------------------------------------ */

static bool boot_from(xt_t *m, int slot)
{
    xt_disk_t *d = m->disk[slot];
    if (!d) return false;
    uint8_t dl = slot < 2 ? (uint8_t)slot : 0x80;
    if (d->vfat) {
        size_t len = 0;
        uint8_t *k = xt_vfat_file(d->vfat, "KERNEL.SYS", &len);
        if (!k) return false;
        if (len > 0x9000 * 16) len = 0x9000 * 16;
        for (size_t i = 0; i < len; i++) wr8(m, 0x600 + (uint32_t)i, k[i]);
        xt_free_buf(k);
        /* where FreeDOS's boot sector leaves itself and its stack: above
         * the kernel, at 1FE0:7C00 (the kernel sits from 0600 up) */
        uint8_t vbr[512];
        if (xt_disk_read(d, 32, vbr, 1))
            for (int i = 0; i < 512; i++) wr8(m, 0x27A00 + (uint32_t)i, vbr[i]);
        xt_cpu_setseg(m, XS_CS, 0x0060);
        m->ip = 0;
        xt_cpu_setseg(m, XS_DS, 0x1FE0);
        xt_cpu_setseg(m, XS_ES, 0);
        xt_cpu_setseg(m, XS_SS, 0x1FE0);
        m->r.w[XR_SP] = 0x7BF0;
        BX = dl;
        DX = dl;
        return true;
    }
    uint8_t sec[512];
    uint32_t lba = d->lba_mbr ? d->lba_off : 0;
    if (!xt_disk_read(d, lba, sec, 1)) return false;
    if (slot >= 2 && (sec[510] != 0x55 || sec[511] != 0xAA)) return false;
    if (slot < 2 && sec[0] == 0 && sec[1] == 0) return false;
    for (int i = 0; i < 512; i++) wr8(m, 0x7C00 + (uint32_t)i, sec[i]);
    xt_cpu_setseg(m, XS_CS, 0);
    m->ip = 0x7C00;
    xt_cpu_setseg(m, XS_DS, 0);
    xt_cpu_setseg(m, XS_ES, 0);
    xt_cpu_setseg(m, XS_SS, 0);
    m->r.w[XR_SP] = 0x7C00;
    DX = dl;
    return true;
}

static void boot(xt_t *m)
{
    int first = m->cfg.boot >= 2 ? 2 : 0, second = first ? 0 : 2;
    int order[4] = { first, second, first == 2 ? 3 : 1, -1 };
    m->fl |= XF_IF;
    for (int i = 0; i < 3; i++) {
        int s = order[i];
        if (s < 0) continue;
        if (boot_from(m, s)) return;
        if (s == 2 && boot_from(m, 3)) return;
    }
    m->boot_failed = true;
    xt_cpu_int(m, 0x18);
}

static void post(xt_t *m)
{
    bda_init(m);
    xt_video_set_mode(m, m->v.card == XT_VID_HGC ? 7 : 3, true);
    /* the PIC as the BIOS leaves it: IRQ 0, 1 and the cascade unmasked */
    xt_out(m, 0x20, 0x11);
    xt_out(m, 0x21, 0x08);
    xt_out(m, 0x21, 0x04);
    xt_out(m, 0x21, 0x01);
    xt_out(m, 0x21, 0xB8);
    if (m->cfg.cpu == XT_CPU_286) {
        xt_out(m, 0xA0, 0x11);
        xt_out(m, 0xA1, 0x70);
        xt_out(m, 0xA1, 0x02);
        xt_out(m, 0xA1, 0x01);
        xt_out(m, 0xA1, 0xFF);
    }
    /* the timer: 18.2 a second */
    xt_out(m, 0x43, 0x36);
    xt_out(m, 0x40, 0x00);
    xt_out(m, 0x40, 0x00);
    xt_out(m, 0x43, 0xB6);
    xt_cpu_setseg(m, XS_SS, 0x0030);
    m->r.w[XR_SP] = 0x0100;
    xt_cpu_int(m, 0x19);
}

/* ---------------------------------------------------------------------------
 * The trap
 * ------------------------------------------------------------------------ */

void xt_bios_hle(xt_t *m, uint8_t id)
{
#ifdef XT_TRACE
    if (getenv("XT_HLE")) {
        uint32_t sp = XT_SEGOFF(m->s[XS_SS], m->r.w[XR_SP]);
        fprintf(stderr, "hle %02X AX=%04X BX=%04X CX=%04X DX=%04X from %04X:%04X\n", id, AX, BX, CX, DX,
                xt_rw(m, sp + 2), xt_rw(m, sp));
    }
#endif
    /* the disks, the screen, anything but the keyboard, the clock and the
     * timer: the program is doing something (see int16's idle) */
    if (id != H_INT16 && id != H_INT08 && id != H_INT1A && id != H_INT09) m->activity++;
    switch (id) {
    case H_POST: post(m); break;
    case H_INT08: {
        uint32_t t = rd16(m, BDA(0x6C)) | (uint32_t)rd16(m, BDA(0x6E)) << 16;
        if (++t >= 0x1800B0) {
            t = 0;
            wr8(m, BDA(0x70), 1);
        }
        wr16(m, BDA(0x6C), (uint16_t)t);
        wr16(m, BDA(0x6E), (uint16_t)(t >> 16));
        uint8_t mt = rd8(m, BDA(0x40));
        if (mt) wr8(m, BDA(0x40), (uint8_t)(mt - 1));
        break;
    }
    case H_INT09: AL = (uint8_t)int09(m); break;
    case H_UNEXPECTED: unexpected(m); break;
    case H_INT10: xt_video_int10(m); break;
    case H_INT11: AX = rd16(m, BDA(0x10)); break;
    case H_INT12: AX = rd16(m, BDA(0x13)); break;
    case H_INT13: int13(m); break;
    case H_INT14: AX = 0x6030; break;
    case H_INT15: int15(m); break;
    case H_INT16: int16(m); break;
    case H_INT17: AH = 0x08; break;
    case H_INT18:
        m->boot_failed = true;              /* the app says it, in its language */
        break;
    case H_INT19: boot(m); break;
    case H_INT1A: int1a(m); break;
    default: break;
    }
}
