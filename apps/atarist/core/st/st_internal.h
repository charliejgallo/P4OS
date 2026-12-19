/*
 * Shared state of the STE machine. Not part of the public API.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <time.h>
#include "diskspace.h"
#include "st.h"

bool ahdi_partition_space(const diskspace_disk_t *disk, uint64_t base, uint64_t bytes, diskspace_t *out);

#if defined(ST_P4OS)
/* (P4OS) A card app: its code runs from PSRAM (no IRAM), its memory is the
 * app's PSRAM (st_core_port.h), its log the app's */
#define ST_HOT
#define ST_PSRAM_CALLOC(n)  calloc(1, (n))
#define ST_PSRAM_REALLOC(p, n) realloc((p), (n))
#define ST_LOGI(...)        ats_core_log(__VA_ARGS__)
#define ST_LOGW(...)        ats_core_log(__VA_ARGS__)
#elif defined(ESP_PLATFORM)
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#define ST_HOT              IRAM_ATTR
/* Tables that needn't be in the (MaTouch's tight) internal RAM */
#define ST_PSRAM_CALLOC(n)  heap_caps_calloc(1, (n), MALLOC_CAP_SPIRAM)
#define ST_PSRAM_REALLOC(p, n) heap_caps_realloc((p), (n), MALLOC_CAP_SPIRAM)
#define ST_LOGI(...)        ESP_LOGI("st", __VA_ARGS__)
#define ST_LOGW(...)        ESP_LOGW("st", __VA_ARGS__)
#else
#include <stdio.h>
#include <stdlib.h>
#define ST_HOT
#define ST_PSRAM_CALLOC(n)  calloc(1, (n))
#define ST_PSRAM_REALLOC(p, n) realloc((p), (n))
#define ST_LOGI(fmt, ...)   printf("I st: " fmt "\n", ##__VA_ARGS__)
#define ST_LOGW(fmt, ...)   printf("W st: " fmt "\n", ##__VA_ARGS__)
#endif

#define ST_CPU_HZ           8021247     /* 32.084988 MHz / 4: a PAL STE (until 2026-11-30 8010613, an NTSC ST's) */
#define ST_MFP_HZ           2457600
#define ST_OP_SYNC_CLOCK    0x000F      /* native call from the TOS timer */

/* Interrupt levels from the GLUE */
#define ST_IRQ_HBL          2
#define ST_IRQ_VBL          4
#define ST_IRQ_MFP          6

/* MFP interrupt channels */
#define MFP_INT_GPIP0       0
#define MFP_INT_TIMER_D     4
#define MFP_INT_TIMER_C     5
#define MFP_INT_ACIA        6           /* GPIP4 */
#define MFP_INT_FDC         7           /* GPIP5 */
#define MFP_INT_TIMER_B     8
#define MFP_INT_TIMER_A     13

/* MFP GPIP input lines */
#define MFP_GPIP_BLITTER    3           /* low while the blitter runs */
#define MFP_GPIP_ACIA       4           /* active low */
#define MFP_GPIP_FDC        5           /* active low */
#define MFP_GPIP_MONO       7           /* 0 = monochrome monitor */

enum { MFP_TIMER_A, MFP_TIMER_B, MFP_TIMER_C, MFP_TIMER_D };

/* The exception frame a trap leaves under its arguments: the 68000's 6
 * bytes (SR, PC), the 68030's 8 (and the format word): an ST_TT build's
 * CPU is always the 68030
 */
#ifdef ST_TT
#define ST_EXC_FRAME        8
#define TT_RAM_START        0x01000000u
#else
#define ST_EXC_FRAME        6
#endif

typedef struct {
    /* Memory. RAM and ROM are stored with each 16-bit word in host order,
     * so a word read is a plain load and byte n lives at index n ^ 1.
     */
    uint8_t *ram;
    uint32_t ram_size;
    uint32_t fast_span;             /* the RAM the fast paths take, past low memory (mem.c) */
    uint32_t fast_span32;           /* (the same for a long: 2 less) */
    uint32_t rom_span, rom_span32;  /* the ROM the fast paths read (0 while counting) */
    bool counting;                  /* the 68000's accesses counted: a shared blit (blitter.c) */
    uint8_t *rom;
    uint32_t rom_base;
    uint32_t rom_size;
    uint8_t *cart;                  /* cartridge at $FA0000, same word order */
#ifdef ST_TT
    uint8_t *tt_ram;                /* the TT's TT-RAM at $01000000, same word order */
    uint32_t tt_ram_size;
    st_falcon_monitor_t falcon_monitor;
    st_fpu_t fpu;                   /* (the TT's never ST_FPU_NONE) */
#endif
    uint32_t cart_size;
    uint16_t tos_version;           /* $0162, $0206 */
    bool hd_folder;                 /* a host folder as a GEMDOS drive */
    uint8_t mmu_config;             /* $FF8001 */
    st_monitor_t monitor;
    st_monitor_t boot_monitor;
    bool any_resolution;
    bool blitter;
    st_model_t model;
    uint8_t megaste_ctrl;           /* the Mega STE's $FF8E21: bit 1 16 MHz, bit 0 the cache */
    uint8_t scu[8];                 /* the Mega STE's SCU, $FF8E01-$FF8E0F (odd bytes) */
    int start_resolution;
    uint32_t rez_report_pc;         /* native calls in the patched AES routine */
    uint32_t rez_adjust_pc;
    uint32_t clock_sync_pc;         /* native call in the patched GEMDOS timer */
    uint32_t clock_decode_pc, clock_encode_pc; /* native year conversion in XBIOS */
    uint32_t clock_date, clock_time; /* GEMDOS time-of-day words in guest RAM */
    bool first_gem_start;
    bool reset_pending;             /* a cold reset after this frame (TOS 1.0x changing to or from high resolution) */
    int desktop_resolution;
    void (*resolution_changed)(int resolution);

    /* GLUE interrupts */
    bool hbl_pending;
    bool hbl_acked_next;    /* the next line's HBL request cleared by this one's acknowledge */
    bool vbl_pending;
    int irq_level;

    /* Frame timing */
    int line;                       /* current scanline */
    int line_cycles;                /* bus (8 MHz) cycles per scanline */
    unsigned cpu_speed;             /* CPU cycles per bus cycle x 256 */
    unsigned cpu_speed_want;        /* from the next line (the Mega STE's $FF8E21) */
    unsigned cpu_speed_max;         /* 0: no limit */
    int cpu_line_cycles;            /* CPU cycles per scanline at that speed */
    int lines_per_frame;
    int first_visible_line;
    int visible_lines;
    int cycle_in_line;              /* CPU cycles run in the current line */
    uint64_t line_bus;              /* bus cycles since power-on as the current line began */
    uint64_t slice_end_bus;         /* the bus time the running 68000 slice is to end at */
    int e_phase;                    /* bus cycles since the E clock's last edge as the line began */
    bool cpu_running;               /* inside m68k_execute() */
    uint32_t frames;
    uint32_t bus_errors;
    bool halted;                    /* double bus fault: stopped until reset */
    uint32_t mpb;                   /* GEMDOS memory parameter block, 0 = not yet */
} st_machine_t;

extern st_machine_t st;

/* st.c */
void st_update_irq(void);
void st_bus_error(uint32_t address, bool write);
int st_bus_cycle_in_line(void);     /* where the current line is, in bus cycles */
int st_access_cycle_in_line(void);  /* the same for the bus cycle the CPU's access is in */
int st_write_cycle_in_line(uint32_t a, bool need);  /* its write of the word at a (the palette) */
bool st_cpu_reads_first(void);      /* the instruction's write a 68000 reads first (CLR, Scc) */
bool st_cpu_in_ram(void);           /* the instruction is a program's in RAM */
uint64_t st_bus_now(void);          /* bus cycles since power-on: the CPU's instruction */
uint64_t st_access_now(void);       /* the same for its access */
void st_cpu_wait(int bus_cycles);   /* the 68000 waits (I/O, interrupt acknowledge) */
void st_line_length(int bus_cycles); /* the current line's length (the GLUE's decision) */
void st_want_cpu_speed(unsigned speed); /* from the next line (the Mega STE's $FF8E21) */
void st_timer_b_due(void);          /* an MFP read: this line's Timer B step first if it came */
int st_e_wait(int fixed);           /* a 6800-style access's wait: fixed, then to E's edge */
bool st_supervisor(void);

/* mem.c: ST memory access for the emulator itself (no side effects; writes
 * go to RAM only)
 */
uint8_t st_peek8(uint32_t address);
uint32_t st_peek32(uint32_t address);
bool st_ram_range(uint32_t address, uint32_t len);
void st_poke8(uint32_t address, uint8_t value);
void st_poke16(uint32_t address, uint16_t value);
void st_poke32(uint32_t address, uint32_t value);
void st_ram_write(uint32_t address, const uint8_t *src, uint32_t len);
void st_ram_read(uint32_t address, uint8_t *dst, uint32_t len);

/* gemdos.c: SD card / host folder as drive C: (or after the hard disk's) */
void gemdos_init(const char *root, bool boot);
void gemdos_reset(void);
void gemdos_clock_set(void);
int m68k_host_illegal(int opcode);

/* GEM (re)started in this resolution */
void st_desktop_resolution(int rez);

/* Switch the attached monitor (TOS notices through MFP GPIP 7) */
void st_set_monitor(st_monitor_t monitor);
void st_update_gpip7(void);

/* tos_patch.c: at st_init(); the hard disk scan's and wait's at each reset
 * (images come and go)
 */
void tos_patch_apply(uint16_t version, bool any_resolution);
void tos_patch_hd(uint16_t version, bool no_scan, bool no_wait);
void tos_patch_start_hz(st_start_hz_t hz);   /* os_conf's PAL bit */

/* io.c: $FF8000-$FFFFFF, byte accesses (words are split high byte first) */
uint8_t st_io_read8(uint32_t address);
void st_io_write8(uint32_t address, uint8_t value);
void st_io_write16(uint32_t address, uint16_t value);
void st_io_reset(void);
void st_megaste_reset(void);        /* the SCU and $FF8E21 as at power-on */
void st_io_wait(uint32_t address);  /* the wait states of an access there */
bool st_io_byte_read_faults(uint32_t address);  /* a byte read there a bus error (a word's not) */
void st_count_accesses(bool on);    /* mem.c: every 68000 access through blitter_cpu_access() */

/* mfp.c */
void mfp_reset(void);
uint8_t mfp_read(uint32_t address);
void mfp_write(uint32_t address, uint8_t value);
void mfp_set_gpip(int line, bool level);
void mfp_sync(uint64_t now);            /* the timers counted to bus time `now` */
uint64_t mfp_next_event(void);          /* the next interrupt's underflow (bus time), or ~0 */
void mfp_timer_event(int timer);
bool mfp_irq(void);
int mfp_ack(void);
#ifdef ST_TT
void mfp_usart_hook(void (*out)(uint8_t byte));    /* the USART's bytes out (TT: Modem 1) */
bool mfp_usart_receive(uint8_t byte);   /* one in; false: its queue full */
#endif

/* video.c */
void video_reset(void);
void video_release(void);            /* (P4OS) */
void video_start_frame(void);
bool video_hline_end(void);             /* every line's end: its fetch and colours; fetched? */
bool video_line_fetches(void);          /* this line is in the display vertically (for Timer B) */
int video_de_end(void);                 /* its display enable's end as decided by now, -1 none */
int video_line_length(void);
void video_frame_lines(int cycle);       /* the frame's lines by the frequency at line 0's cycle */            /* its length in bus cycles as decided by now */

/* Writes into the screen memory the frame shows, counted per 512 bytes for
 * the presenter's line keys: video_wrote() after every store to RAM
 */
#define VIDEO_PIECE_SHIFT   9
#ifdef ST_TT
#define VIDEO_PIECES        2048        /* 1 MB: the Falcon's true colour with overscan */
#else
#define VIDEO_PIECES        512         /* 256 KB: 400 lines of the widest stride */
#endif
typedef struct {
    uint32_t lo, len;                   /* the displayed frame's screen memory */
    uint32_t total;
    uint32_t written[VIDEO_PIECES];
} video_window_t;
extern video_window_t video_window;

static inline void video_wrote(uint32_t a)
{
    uint32_t off = a - video_window.lo;
    if (off < video_window.len) {
        __atomic_signal_fence(__ATOMIC_RELEASE);    /* (the store first) */
        video_window.written[off >> VIDEO_PIECE_SHIFT]++;
        video_window.total++;
    }
}
void video_wrote_range(uint32_t a, uint32_t len);
uint8_t video_read(uint32_t address);
void video_write(uint32_t address, uint8_t value);
void video_palette_write16(uint32_t address, uint16_t value);  /* $FF8240-$FF825F, a word */

/* fdc.c: the DMA chip and the floppy controller */
void fdc_reset(void);
void fdc_release(void);              /* (P4OS) */
uint8_t fdc_read(uint32_t address);
void fdc_write(uint32_t address, uint8_t value);
void fdc_advance(int cpu_cycles);
void fdc_disk_changed(int drive);
/* The DMA, for the ACSI bus too: false once its sector count has run out */
bool fdc_dma_to_ram(const uint8_t *src, int len);
bool fdc_dma_from_ram(uint8_t *dst, int len);
void fdc_set_hdc_irq(bool active);      /* the ACSI side of GPIP 5 */

/* acsi.c: hard disk images on the ACSI bus */
void acsi_reset(void);
void acsi_command_byte(uint8_t byte, bool first);   /* written with the HDC selected */
uint8_t acsi_status(void);                          /* read with the HDC selected */
void acsi_advance(int cpu_cycles);
bool acsi_present(void);                /* any image attached */
int acsi_boot_partitions(void);         /* -1: none boots; else partitions its driver mounts */

/* floppy.c: disk images in drives 0 (A:) and 1 (B:) */
bool floppy_present(int drive);
bool floppy_write_protected(int drive);
bool floppy_real_timing(int drive);     /* only read right at a real drive's speed (STX) */
bool floppy_write_sector(int drive, int track, int side, int sector, const uint8_t *buf);

/* A track as the controller meets it: its ID fields in the order they pass
 * the head after the index, and what follows each
 */
#define FLOPPY_MAX_SECTORS  72
#define FLOPPY_ID_CRC       0x01    /* the ID's CRC is wrong */
#define FLOPPY_NO_DATA      0x02    /* no data field after it */
#define FLOPPY_DATA_CRC     0x04    /* its data field's CRC is wrong */
#define FLOPPY_DELETED      0x08    /* a deleted data mark ($F8) */
#define FLOPPY_BIT_WIDTH    0x10    /* its bytes come at uneven times */

typedef struct {
    uint8_t id[6];          /* track, side, sector, size code, CRC (as on the disk) */
    uint8_t flags;          /* FLOPPY_* */
    uint16_t bit;           /* bits from the index to the ID's address mark ($FE) */
    uint16_t read_time;     /* us reading its data field, 0: 32 a byte */
} floppy_sector_t;

typedef struct {
    int count;
    int length;             /* bytes a turn */
    floppy_sector_t sector[FLOPPY_MAX_SECTORS];
} floppy_track_t;

/* The track under a drive's head (NULL: no disk; count 0: unformatted) */
const floppy_track_t *floppy_track(int drive, int track, int side);
/* Of the last floppy_track() of that drive: a sector's data field (fuzzy
 * bits drawn again each time) and its size, 0 if it has none; the time each
 * 16 bytes take in 4 us steps (128 nominal), their number, 0 if even; the
 * track as read track returns it from the index, its length, 0 if the image
 * has none (the controller makes it from the IDs)
 */
int floppy_sector_data(int drive, int index, uint8_t *buf);
int floppy_sector_timing(int drive, int index, uint16_t *times, int max);
int floppy_track_image(int drive, uint8_t *buf, int max);
/* Write a sector of the last floppy_track() (a Pasti image's go to its side
 * file): its size, 0 if refused
 */
int floppy_write_data(int drive, int index, const uint8_t *buf, bool deleted);
/* A write track's bytes on a Pasti image (into its side file): the sectors
 * with data it made, 0 if refused; -1 for another image (the controller
 * stores those sectors by number)
 */
int floppy_format_track(int drive, int track, int side, const uint8_t *raw, int len);

/* psg.c */
void psg_render(int32_t *out, int count, int sample_rate);
void psg_synth_write(uint8_t reg, uint8_t value);
void psg_reset(void);
uint8_t psg_read(uint32_t address);
void psg_write(uint32_t address, uint8_t value);
uint8_t psg_port_a(void);       /* bit 0 side, bit 1 drive A, bit 2 drive B (active low) */
void psg_sound_registers(uint8_t reg[14]);  /* registers 0-13 as the CPU wrote them */

/* audio.c: DMA sound, Microwire, mixing ($FF8900-$FF893F) */
void audio_init(void);
void audio_release(void);            /* (P4OS) */
void audio_reset(void);
void psg_sound_write(uint8_t reg, uint8_t value);
void audio_sync(void);
void audio_frame_end(void);
uint8_t audio_read(uint32_t address);
void audio_write(uint32_t address, uint8_t value);
bool audio_dma_active(void);

/* blitter.c */
void blitter_reset(void);
uint8_t blitter_read(uint32_t address);
void blitter_write(uint32_t address, uint8_t value);
void blitter_write16(uint32_t address, uint16_t value);
void blitter_cpu_access(uint32_t address, bool word_read);  /* a 68000 access in its turn */
void blitter_line_end(void);

/* acia.c */
void acia_reset(void);
time_t ikbd_clock_now(void);
uint8_t acia_read(uint32_t address);
void acia_write(uint32_t address, uint8_t value);
void acia_advance(int cpu_cycles);
void acia_frame(void);                  /* once a frame: typing */

#ifdef ST_TT
/* tt.c: the TT's own hardware (ST_TT builds) */
void tt_reset(void);
bool tt_io_read8(uint32_t address, uint8_t *value);    /* true: the TT answered */
bool tt_io_write8(uint32_t address, uint8_t value);
void tt_get_screen_mode(st_screen_mode_t *mode);
void tt_render_line_rgb565(int y, uint16_t *dst);
void tt_render_rgb565(uint16_t *dst, int stride);
uint32_t tt_screen_signature(void);
uint32_t tt_line_key(int y);
#endif

#ifdef ST_TT
/* mem.c: the TT's memory timing and the 68030's caches; the extra CPU
 * clocks an access (ST-RAM a word or a long, TT-RAM a long, a line burst
 * into a cache from TT-RAM, the ROM a long; an instruction fetch from the
 * ROM more)
 */
enum { TT_ST_WORD, TT_ST_LONG, TT_TT, TT_TT_BURST, TT_ROM, TT_FETCH, TT_BLIT, TT_VIDEL, TT_TIMING_N };  /* (TT_BLIT:
                                               the Falcon's blitter access in half bus cycles; TT_VIDEL: the Videl's
                                               bus clocks a screen word, in sixteenths) */
extern int st_tt_timing[TT_TIMING_N];
extern int st_videl_load;                   /* the line's: ST-RAM's accesses' extra time x 256 (falcon.c's) */
extern bool st_tt_no_cache;
void tt_cache_slice(void);                  /* each slice's start: CACR */
void tt_timing_defaults(void);              /* st_init(): the model's costs */
#endif

#ifdef ST_TT
/* tt_mfp.c: the TT-MFP (mfp.c again, at $FFFA81) */
void ttmfp_reset(void);
uint8_t ttmfp_read(uint32_t address);
void ttmfp_write(uint32_t address, uint8_t value);
void ttmfp_sync(uint64_t now);
uint64_t ttmfp_next_event(void);
bool ttmfp_irq(void);
int ttmfp_ack(void);
void ttmfp_usart_hook(void (*out)(uint8_t byte));  /* Serial 1 */
bool ttmfp_usart_receive(uint8_t byte);
#endif

#ifdef ST_TT
/* tt_scsi.c: the TT's NCR 5380 and SCSI DMA controller */
#include <stdio.h>
void tt_scsi_reset(void);
bool tt_scsi_read8(uint32_t address, uint8_t *value);
bool tt_scsi_write8(uint32_t address, uint8_t value);
bool tt_scsi_present(void);                 /* any image attached */
FILE *tt_scsi_file(int id, uint32_t *sectors);   /* an image's file (the boot drive's count), or NULL */
void ttmfp_set_gpip(int line, bool level);
#endif

#ifdef ST_TT
/* tt_rtc.c: the TT's MC146818 */
uint8_t tt_rtc_read(uint32_t address);
void tt_rtc_write(uint32_t address, uint8_t value);
void tt_rtc_line(uint64_t bus_now);         /* each line: its interrupts */
void tt_rtc_reset(void);
time_t tt_rtc_now(void);                    /* the clock's time: the TT's wall clock */
#endif

#ifdef ST_TT
/* tt.c's SCC (esp32emu's Z8530): level 5 */
#define ST_IRQ_SCC          5
void tt_scc_reset(void);
void tt_scc_line(uint64_t bus_now);
bool tt_scc_irq(void);
int tt_scc_ack(void);                       /* the vector, -1: the autovector */
bool tt_scu_vme_mask(int level);            /* the SCU's VME interrupt mask ($FF8E0D) lets the level through */
/* tt_vme.c: the VME bus and its LAN card ($FE000000-$FEFFFFFF; false:
 * a bus error) */
void tt_vme_reset(void);
void tt_vme_line(uint64_t bus_now);
bool tt_vme_irq(void);
int tt_vme_ack(void);
bool tt_vme_read8(uint32_t a, uint8_t *v);
bool tt_vme_read16(uint32_t a, uint16_t *v);
bool tt_vme_write8(uint32_t a, uint8_t v);
bool tt_vme_write16(uint32_t a, uint16_t v);
#endif

#ifdef ST_TT
/* The 68030 machines (the TT and the Falcon): their own frames and
 * pictures (tt.c's, which hand the Falcon's to falcon.c)
 */
#define ST_030()        (st.model >= ST_MODEL_TT)
#define ST_FALCON()     (st.model == ST_MODEL_FALCON)

/* falcon.c: the Falcon030's own hardware */
void falcon_reset(void);                    /* a reset (the RESET instruction's too) */
void falcon_power_on(void);                 /* st_reset(): a cold start */
void falcon_set_monitor(st_falcon_monitor_t monitor);
bool falcon_io_read8(uint32_t address, uint8_t *value);    /* true: the Falcon answered */
bool falcon_io_write8(uint32_t address, uint8_t value);
bool falcon_io_write16(uint32_t address, uint16_t value);  /* true: taken as a word */
bool falcon_blitter_fast(void);             /* $FF8007 bit 2: the blitter at 16 MHz */
void falcon_frame_start(void);
int falcon_frame_lines(void);
int falcon_line_cycles(void);
int falcon_line_de_end(int line);
int falcon_videl_load(int line);
void falcon_line_start(int line);           /* each line: the colours changed during the frame */            /* the Videl's share of ST-RAM's bus on a line (st_videl_load) */
void falcon_get_screen_mode(st_screen_mode_t *mode);
void falcon_render_line_rgb565(int y, uint16_t *dst);
void falcon_render_rgb565(uint16_t *dst, int stride);
uint32_t falcon_screen_signature(void);
uint32_t falcon_line_key(int y);

/* falcon_dsp.c: the DSP56001 (esp32emu's dsp56k), its host interface */
void falcon_dsp_power_on(void);
void falcon_dsp_port_a(uint8_t value);      /* the YM's port A: bit 4 its RESET */
void falcon_dsp_run(uint64_t bus);          /* run to then: falcon_snd_advance()'s */
uint32_t falcon_dsp_ssi(uint32_t rx, bool rx_valid, bool first, bool *valid);   /* a matrix slot */
uint8_t falcon_dsp_read(uint32_t address);  /* $FFA200-$FFA207 */
void falcon_dsp_write(uint32_t address, uint8_t value);
bool falcon_dsp_irq(void);                  /* HREQ: level 6 */
int falcon_dsp_vector(void);                /* IVR */
void falcon_dsp_ssi_receive(uint32_t rx);   /* the matrix's DMA handshake: a word to RX alone */
void falcon_snd_dsp_request(void);          /* PC4 high: the DSP asks for DMA play's next word */
void falcon_snd_ym_write(uint8_t reg, uint8_t v);  /* a YM register write: the ADC's YM (falcon_snd.c) */
extern bool st_debug_dsp;                   /* the host's ST_DSPLOG: each host interface access */
void falcon_dsp_debug_summary(int dis);      /* the host's: the DSP's state at a run's end */

/* falcon_snd.c: the sound matrix, DMA play and record, the codec */
void falcon_snd_reset(void);
void falcon_snd_advance(uint64_t bus);      /* slots, the DSP and the DAC up to then */
uint8_t falcon_snd_read(uint32_t address);  /* $FF8900-$FF8943 */
void falcon_snd_write(uint32_t address, uint8_t value);
bool falcon_snd_sndint(void);               /* GPIP 7 */
void falcon_snd_sample(uint64_t k, int32_t *left, int32_t *right);    /* the render side's */
/* falcon_ide.c: the IDE port ($F00000-$F0003F, while an image is in) */
bool falcon_ide_present(void);
void falcon_ide_reset(void);
void falcon_ide_line(void);                 /* each line: a command's steps */
uint8_t falcon_ide_read8(uint32_t address);
uint16_t falcon_ide_read16(uint32_t address);
void falcon_ide_write8(uint32_t address, uint8_t value);
void falcon_ide_write16(uint32_t address, uint16_t value);
FILE *falcon_ide_file(int n, uint32_t *sectors);    /* an image (boot, free space), or NULL */
void fdc_set_ide_irq(bool active);          /* GPIP 5 with the floppy's */
void fdc_set_scsi_irq(bool active);         /* the Falcon's 5380 on GPIP 5 too */
uint16_t fdc_dma_mode(void);                /* the DMA chip's mode ($FF8606) */
int fdc_dma_sectors(void);                  /* its sector count */
uint8_t falcon_scsi_read(int reg);          /* tt_scsi.c: the Falcon's 5380 through the DMA chip */
void falcon_scsi_write(int reg, uint8_t value);
void falcon_scsi_dma_mode(void);            /* the DMA chip's mode written */
/* audio.c: the codec's adder and the ADC's inputs and gain (the YM's way in) */
void audio_falcon_codec(uint8_t codec_in, uint8_t adc_in, uint8_t gain);
#endif

#ifdef ST_TT
/* tt.c: the TT's video timing (st.c's TT frame loop) */
void tt_frame_start(void);
int tt_frame_lines(void);
int tt_line_cycles(void);
int tt_line_de_end(int line);               /* display enable's end in the line, -1 none shown */
#endif
