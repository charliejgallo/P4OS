/*
 * STE I/O area $FF8000-$FFFFFF. Unmapped addresses raise a bus error, which
 * TOS relies on to detect what hardware is present (Mega STE cache/VME,
 * RTC, ...). The ST and the Mega STE (st.h's st_model_t) as Hatari's
 * machine types have them: the ST without the STE's blitter, DMA sound and
 * joypad ports, the Mega STE with its SCU and cache/speed register.
 */
#include <string.h>
#include "st_internal.h"

static bool in_range(uint32_t a, uint32_t start, uint32_t end)
{
    return a >= start && a <= end;
}

/* ---- The Mega STE's SCU and cache/speed register ----
 *
 * $FF8E01 system interrupt mask, $FF8E03 system interrupt state (read
 * only), $FF8E05 system interrupter, $FF8E07 VME interrupter, $FF8E09 and
 * $FF8E0B general purpose registers 1 and 2, $FF8E0D VME interrupt mask,
 * $FF8E0F VME interrupt state (read only): kept, their masks not applied
 * (TOS 2.0x enables what it uses: $14 HBL and VBL, $60 the MFP and the
 * SCC). TOS 2.0x tells a Mega STE by $FF8E09 answering, and crashes unless
 * it reads 1 (Hatari's SCU_Reset). $FF8E20, $FF8E22 and $FF8E23 answer
 * without a register; the rest of $FF8E00-$FF8E3F faults
 */
void st_megaste_reset(void)
{
    memset(st.scu, 0, sizeof(st.scu));
    st.scu[(0xFF8E09 - 0xFF8E01) >> 1] = 0x01;
    st.megaste_ctrl = 0;
    if (st.model == ST_MODEL_MEGA_STE) {
        /* 16 MHz and the cache from power-on: TOS 2.05 and 2.06 never
         * write the register (the user's call, 2026-12-16: a Mega STE runs
         * at 16 MHz; Hatari starts it at 8 MHz)
         */
        st.megaste_ctrl = 0x03;
        st_want_cpu_speed(2 * ST_CPU_SPEED_8MHZ);
    }
}

/* $FF8E21: bit 1 16 MHz, bit 0 the cache (cleared at 8 MHz: $FD reads
 * back $FC), the other bits kept as written (Hatari's)
 */
static void megaste_ctrl_write(uint8_t v)
{
    if (!(v & 0x02)) {
        v &= ~0x01;
    }
    st.megaste_ctrl = v;
    st_want_cpu_speed(v & 0x02 ? 2 * ST_CPU_SPEED_8MHZ : ST_CPU_SPEED_8MHZ);
}

/* The Mega STE's $FF8E00-$FF8E3F: true if a register answers there */
static bool megaste_read(uint32_t a, uint8_t *v)
{
    if (a == 0xFF8E21) {
        *v = st.megaste_ctrl;
        return true;
    }
    if ((a & 1) && a <= 0xFF8E0F) {
        *v = a == 0xFF8E03 || a == 0xFF8E0F ? 0x00 : st.scu[(a - 0xFF8E01) >> 1];
        return true;
    }
    if (a == 0xFF8E20 || a == 0xFF8E22 || a == 0xFF8E23) {
        *v = 0xFF;
        return true;
    }
    return false;
}

static bool megaste_write(uint32_t a, uint8_t v)
{
    if (a == 0xFF8E21) {
        megaste_ctrl_write(v);
        return true;
    }
    if ((a & 1) && a <= 0xFF8E0F) {
        if (a != 0xFF8E03 && a != 0xFF8E0F) {
            st.scu[(a - 0xFF8E01) >> 1] = v;
        }
        return true;
    }
    return a == 0xFF8E20 || a == 0xFF8E22 || a == 0xFF8E23;
}

void st_io_reset(void)
{
    mfp_reset();
#ifdef ST_TT
    if (st.model == ST_MODEL_TT) {
        ttmfp_reset();
        tt_scsi_reset();
        tt_rtc_reset();
        tt_scc_reset();
        tt_vme_reset();
    }
    if (ST_FALCON()) {
        falcon_reset();
        falcon_snd_reset();
        falcon_ide_reset();
        tt_scsi_reset();                    /* (the 5380 behind its DMA chip) */
        tt_rtc_reset();
        tt_scc_reset();
    }
#endif
    audio_reset();
    blitter_reset();
    video_reset();
    fdc_reset();
    psg_reset();
    acia_reset();
    st_update_irq();
}

/* The 68000's wait states in the I/O area, an access (a word one included):
 * the MFP and the DMA chip's floppy/hard disk register 4 more cycles; the
 * YM2149 1, the instruction then rounded to whole bus slots, so 4 more an
 * instruction up to four accesses (move.l 16, movep.l 28: ULM's music
 * players fit their line so; until 2026-11-30 4 an access, and Dark Side
 * of the Spoon's overscan lines ran 16 cycles long); the ACIAs, 6800-style,
 * 6 and then to the E clock's next edge (6-15). The video, palette, DMA
 * sound and blitter registers none. Hatari's, measured with
 * tools/cpuprobe.py
 */
void st_io_wait(uint32_t a)
{
    if (!st.cpu_running) {
        return;
    }
    if (in_range(a, 0xFFFC00, 0xFFFC07)) {
        st_cpu_wait(st_e_wait(6));
    } else if (in_range(a, 0xFF8800, 0xFF88FF)) {
        st_cpu_wait(1);
    } else if (in_range(a, 0xFFFA00, 0xFFFA3F) || in_range(a, 0xFF8604, 0xFF8605)) {
        st_cpu_wait(4);
    }
}

uint8_t st_io_read8(uint32_t a)
{
#ifdef ST_TT
    uint8_t tv;
    if (st.model == ST_MODEL_TT && tt_io_read8(a, &tv)) {
        return tv;                          /* (the TT's own: tt.c) */
    }
    if (ST_FALCON()) {
        if (falcon_io_read8(a, &tv)) {
            return tv;                      /* (the Falcon's own: falcon.c) */
        }
        if (in_range(a, 0xFF8000, 0xFF800F)) {
            return a == 0xFF8001 ? st.mmu_config : 0xFF;
        }
    }
#endif
    /* The MMU's block answers in full, $ff without a register (as Hatari's
     * STE: tools/ioprobe.py; Utopos reads $ff8007, the Falcon's, and stopped
     * on the bus error)
     */
    if (in_range(a, 0xFF8000, 0xFF800F)) {
        return a == 0xFF8001 ? st.mmu_config : 0xFF;
    }
    if (in_range(a, 0xFF8200, 0xFF82FF)) {
        if (in_range(a, 0xFF8210, 0xFF823F) || a >= 0xFF8280) {
            st_bus_error(a, false);         /* (no register there: as Hatari's STE) */
            return 0xFF;
        }
        return video_read(a);
    }
    if (in_range(a, 0xFF8600, 0xFF860F)) {
        return fdc_read(a);
    }
    if (in_range(a, 0xFF8800, 0xFF88FF)) {
        return psg_read(a);
    }
    if (in_range(a, 0xFF8900, 0xFF893F) && st.model != ST_MODEL_ST) {
        return audio_read(a);
    }
    if (st.blitter && in_range(a, 0xFF8A00, 0xFF8A3F)) {
        return blitter_read(a);
    }
    if (st.model == ST_MODEL_MEGA_STE && in_range(a, 0xFF8E00, 0xFF8E3F)) {
        uint8_t v;
        if (megaste_read(a, &v)) {
            return v;
        }
        st_bus_error(a, false);
        return 0xFF;
    }
    if (in_range(a, 0xFF9000, 0xFF9001)) {
        return 0xFF;
    }
    if (in_range(a, 0xFF9200, 0xFF923F) && st.model != ST_MODEL_ST) {
        /* joypads (buttons, directions), paddles (odd bytes): nothing
         * pressed; the rest (the light pen's too) a bus error, as Hatari's
         */
        if (a <= 0xFF9203 || ((a & 1) && in_range(a, 0xFF9211, 0xFF9217))) {
            return 0xFF;
        }
        st_bus_error(a, false);
        return 0xFF;
    }
    if (in_range(a, 0xFFFA00, 0xFFFA3F)) {
        return mfp_read(a);
    }
    if (in_range(a, 0xFFFC00, 0xFFFC07)) {
        return acia_read(a);
    }
    if (in_range(a, 0xFFFC08, 0xFFFDFF)) {
        return 0xFF;                        /* (no bus error: as Hatari's STE) */
    }
    st_bus_error(a, false);
    return 0xFF;
}

/* A byte read that faults where a word read doesn't (the registers on one
 * byte lane or word-wide, as Hatari's STE: tools/ioprobe.py's sweep): the
 * DMA chip's, the joypads' buttons, the MFP's even addresses
 */
bool st_io_byte_read_faults(uint32_t a)
{
#ifdef ST_TT
    if (st.model == ST_MODEL_TT && ((a >= 0xFF8200 && a <= 0xFF85FF) || (a >= 0xFFFA80 && a <= 0xFFFABF))) {
        return false;                       /* (tt.c's: the TT-MFP's even bytes fault there) */
    }
    if (ST_FALCON() && (a == 0xFF9200 || (a >= 0xFF8200 && a <= 0xFF82FF))) {
        return false;                       /* (the switches' byte; the Videl's bytes) */
    }
#endif
    return in_range(a, 0xFF8600, 0xFF8607) || a == 0xFF9200 ||
           (in_range(a, 0xFFFA00, 0xFFFA3F) && !(a & 1));
}

void st_io_write16(uint32_t a, uint16_t v)
{
#ifdef ST_TT
    if (st.model == ST_MODEL_TT) {
        st_io_write8(a, v >> 8);            /* (the TT's palettes a byte at a time: tt.c) */
        st_io_write8(a + 1, v & 0xFF);
        return;
    }
    if (ST_FALCON()) {
        if (falcon_io_write16(a, v)) {
            return;                         /* (the Videl's words: falcon.c) */
        }
        if (!(st.blitter && in_range(a, 0xFF8A00, 0xFF8A3F))) {
            st_io_write8(a, v >> 8);
            st_io_write8(a + 1, v & 0xFF);
            return;
        }
    }
#endif
    if (st.blitter && in_range(a, 0xFF8A00, 0xFF8A3F)) {
        blitter_write16(a, v);
        return;
    }
    if (in_range(a, 0xFF8240, 0xFF825F)) {
        video_palette_write16(a, v);
        return;
    }
    st_io_write8(a, v >> 8);
    st_io_write8(a + 1, v & 0xFF);
}

void st_io_write8(uint32_t a, uint8_t v)
{
#ifdef ST_TT
    if (st.model == ST_MODEL_TT && tt_io_write8(a, v)) {
        return;
    }
    if (ST_FALCON()) {
        if (falcon_io_write8(a, v)) {
            return;
        }
    }
#endif
    if (in_range(a, 0xFF8000, 0xFF800F)) {
        if (a == 0xFF8001) {
            st.mmu_config = v;
        }
        return;
    }
    if (in_range(a, 0xFF8200, 0xFF82FF)) {
        video_write(a, v);
        return;
    }
    if (in_range(a, 0xFF8600, 0xFF860F)) {
        fdc_write(a, v);
        return;
    }
    if (in_range(a, 0xFF8800, 0xFF88FF)) {
        psg_write(a, v);
        return;
    }
    if (in_range(a, 0xFF8900, 0xFF893F) && st.model != ST_MODEL_ST) {
        audio_write(a, v);
        return;
    }
    if (st.blitter && in_range(a, 0xFF8A00, 0xFF8A3F)) {
        blitter_write(a, v);
        return;
    }
    if (st.model == ST_MODEL_MEGA_STE && in_range(a, 0xFF8E00, 0xFF8E3F) && megaste_write(a, v)) {
        return;
    }
    if (in_range(a, 0xFF9200, 0xFF923F) && st.model != ST_MODEL_ST) {
        return;
    }
    if (in_range(a, 0xFFFA00, 0xFFFA3F)) {
        mfp_write(a, v);
        return;
    }
    if (in_range(a, 0xFFFC00, 0xFFFC07)) {
        acia_write(a, v);
        return;
    }
    if (in_range(a, 0xFFFC20, 0xFFFC3F)) {
        /* A Mega ST's RTC, on none of ours: its writes go nowhere (they read
         * $FF), as on Hatari's ST and STE. Mega ST TOS 1.02 writes there to
         * look for it and bombed on the bus error (2026-12-16); TOS 2.06
         * finds no clock either way
         */
        return;
    }
    st_bus_error(a, true);
}
