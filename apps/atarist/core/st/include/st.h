/*
 * Atari STE machine: 68000 (Musashi), memory map, MFP 68901, GLUE/MMU,
 * shifter, WD1772 + DMA with two floppy drives, ACSI hard disks, YM2149,
 * ACIAs, blitter, DMA sound.
 *
 * Platform independent: the caller provides all memory and drives the
 * emulation one video frame at a time.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    ST_MONITOR_COLOR,       /* SC1224: low/medium resolution */
    ST_MONITOR_MONO,        /* SM124: high resolution */
} st_monitor_t;

#define ST_OPCODE_TABLES_SIZE   (0x10000 * sizeof(void *) + 0x10000)

/* The machine (2026-12-16). The STE is the reference; the others differ in
 * their I/O, as Hatari's machine types have it:
 *  ST:       no blitter, DMA sound, Microwire or joypad ports (bus errors);
 *            the STE's video registers $FF820D, $FF820F and $FF8262-$FF827F
 *            read $FF and take no writes (no fine scroll, line offset or
 *            video base low byte), the video counter takes no writes; the
 *            palette 3 bits a colour (0x777: its unused bits read 0), shown
 *            as an ST shows them (7 the full level)
 *  Mega STE: the STE's, and the SCU ($FF8E01-$FF8E0F: TOS 2.0x finds the
 *            Mega STE by its general purpose register 1) and the cache and
 *            CPU speed register $FF8E21 (bit 1 16 MHz, bit 0 the cache, only
 *            at 16 MHz): 16 MHz with the cache from power-on (TOS 2.05 and
 *            2.06 never write it), 8 MHz once a program clears bit 1. Not
 *            there: the SCC, the RTC, VME, an FPU (bus errors; TOS falls
 *            back to the IKBD's clock), the cache's own timing (16 MHz as
 *            ST_CPU_SPEED_8MHZ x 2: the CPU's cycles halved, the bus's not),
 *            the SCU's interrupt masks
 * The STE is 0: a zeroed config is the machine it always was
 */
typedef enum {
    ST_MODEL_STE,
    ST_MODEL_ST,
    ST_MODEL_MEGA_STE,
#ifdef ST_TT
    /* The TT030 (sdltt only: an ST_TT build, Musashi's M68K_68030): a
     * 68030 at 32 MHz, TOS 3.06 at $E00000 (512 KB), TT-RAM at $01000000,
     * the TT shifter, a second MFP, the SCC, the MC146818, SCSI (tt.c); no
     * blitter or joypad ports
     */
    ST_MODEL_TT,
    /* The Falcon030 (sdltt, the same build): a 68030 at 16 MHz on a 16-bit
     * bus with 24 address lines (the 16 MB space repeats up to 4 GB), no
     * FPU, TOS 4.02 or 4.04 at $E00000 (512 KB), up to 14 MB of ST-RAM,
     * the Videl (1, 2, 4, 8 planes and 16-bit true colour), the DSP56001,
     * the sound matrix, the blitter, the SCC, the RTC, IDE and SCSI
     * (falcon.c)
     */
    ST_MODEL_FALCON,
#endif
} st_model_t;

#ifdef ST_TT
/* The Falcon's monitor (its $FF8006 bits 7-6 say which; TOS 4 offers the
 * modes that monitor can show)
 */
typedef enum {
    ST_FALCON_VGA,          /* 31 kHz: 640 x 480 and its halves, lines doubled for ST modes */
    ST_FALCON_RGB,          /* 15 kHz (an SC1224, a TV's RGB): 640 x 400 interlaced, overscan */
    ST_FALCON_TV,           /* the TV modulator: RGB's modes */
    ST_FALCON_MONO,         /* SM124: 640 x 400, one plane */
} st_falcon_monitor_t;

/* The 68030's coprocessor (st_config_t.fpu; the numbers Musashi's
 * m68k_set_fpu() takes) */
typedef enum { ST_FPU_NONE, ST_FPU_68881, ST_FPU_68882 } st_fpu_t;
#endif

typedef enum {
    ST_START_AS_TOS,        /* as the image's os_conf says */
    ST_START_50HZ,          /* a European STE's (os_conf PAL) */
    ST_START_60HZ,          /* a US STE's */
} st_start_hz_t;

typedef struct {
    uint8_t *ram;           /* ram_size bytes */
    uint32_t ram_size;      /* 512 KB, 1, 2, 2.5 or 4 MB */
    const uint8_t *tos;     /* TOS image as dumped (big-endian) */
    uint32_t tos_size;      /* 192 KB (at $FC0000) or 256 KB (at $E00000); the TT's 512 KB */
    uint8_t *rom;           /* tos_size bytes: working copy of the ROM */
    st_monitor_t monitor;   /* monitor at power-on */

    /* Offer Low, Medium and High resolution whatever the monitor: the
     * desktop's Set Preferences enables all three (TOS patch), and the
     * monitor follows the mode TOS sets, like a multisync monitor.
     */
    bool any_resolution;

    /* Host folder shown to the ST as drive C: (GEMDOS level, no disk image
     * or driver needed), NULL for none. With hd_boot, C: is the boot drive:
     * AUTO folder and DESKTOP.INF come from there, unless a disk is in
     * drive A: or a hard disk image boots (then the folder is the drive
     * after its partitions, st_hd_drive()).
     */
    const char *hd_path;
    bool hd_boot;

    bool no_blitter;        /* leave out the blitter (TOS then draws in software) */

    /* ST_OPCODE_TABLES_SIZE bytes for copies of the CPU core's opcode tables
     * (ESP32 with read-only data in flash: this in PSRAM, faster to read),
     * or NULL: st_init() allocates them. The ST's cycle counts go into the
     * copy (st.c, slot_gaps())
     */
    void *opcode_tables;

    /* With any_resolution: 0 Low, 1 Medium, 2 High to start the desktop in
     * (a DESKTOP.INF still overrides it), -1 for TOS's default. GEM reports
     * the resolution it (re)starts in through resolution_changed, called
     * from the emulation task, so it can be remembered.
     */
    int start_resolution;
    void (*resolution_changed)(int resolution);

    /* The frequency TOS starts at: its header's os_conf says PAL (bit 0:
     * TOS writes 50 Hz as it starts) or not, set in the working copy.
     * Both images the boards flash are US ones (60 Hz); most demos and
     * many games are European and expect 50 Hz from power-on
     */
    st_start_hz_t start_hz;

    st_model_t model;

    /* The fastest the 68000 may run, in st_set_cpu_speed()'s units (the
     * Mega STE's 16 MHz on a host that can't keep up: the MaTouch), 0 for
     * no limit
     */
    unsigned max_cpu_speed;

#ifdef ST_TT
    /* The TT's TT-RAM (fast RAM at $01000000), tt_ram_size bytes (a
     * multiple of 1 MB), or none (NULL, 0)
     */
    uint8_t *tt_ram;
    uint32_t tt_ram_size;

    /* The Falcon's monitor (ST_MODEL_FALCON), and the 68030's floating
     * point coprocessor: the TT's a 68881 or a 68882 (ST_FPU_NONE: its
     * 68882), the Falcon's socket empty (a stock one's) or either chip at
     * the 68030's clock
     */
    st_falcon_monitor_t falcon_monitor;
    st_fpu_t fpu;
#endif
} st_config_t;

typedef struct {
    int width;              /* 320, 640 */
    int height;             /* 200, 400 */
    int planes;             /* 4, 2, 1 */
    int hz;                 /* 50, 60, 71 */
} st_screen_mode_t;

typedef struct {
    uint32_t frames;        /* video frames emulated */
    uint32_t pc;
    uint16_t sr;
    uint32_t hz_200;        /* TOS _hz_200 counter */
    uint32_t vbclock;       /* TOS _vbclock counter */
    uint32_t bus_errors;
    bool halted;            /* CPU stopped by a double bus fault until a reset */
    uint8_t mmu_config;     /* $FF8001: bank 0 in bits 3-2, bank 1 in 1-0 */
    uint32_t rom_base;      /* TOS: $FC0000 (192 KB) or $E00000 (256 KB) */
    uint32_t rom_size;
} st_status_t;

/* Set up the machine and cold-reset it. False if the TOS image is unusable. */
bool st_init(const st_config_t *config);

/* (P4OS) What the machine took for itself given back (disks out, drive
 * C:'s files closed, its buffers freed); st_init() takes them again */
void st_release(void);

/* Cold reset: clears RAM, as power-on */
void st_reset(void);

/* Emulate one video frame (VBL to VBL) */
void st_run_frame(void);

/* The 68000's speed in 1/256 of the STE's 8 MHz: 256 is an STE (the
 * default after st_init()), 512 16 MHz. Only the CPU goes faster, like an
 * accelerator board: video, timers, sound, the blitter and the floppy keep
 * the STE's timing. Between frames. The Mega STE sets it itself (its
 * $FF8E21: 16 MHz from power-on, up to the config's max_cpu_speed), from
 * the next line on.
 */
#define ST_CPU_SPEED_8MHZ   256
void st_set_cpu_speed(unsigned speed);
unsigned st_cpu_speed(void);

/* The floppy's timing (fdc.c). Fast: every sector 2 ms wherever it is, no
 * spin-up (TOS's loads 5-10 times faster than a real drive). Real: the disk
 * turns (300 rpm, the ST's track layout), the WD1772 spins the motor up (6
 * index pulses), settles the head (15 ms), waits for a sector's ID to come
 * round and gives up after 5 index pulses, as Hatari measures it. Auto: real
 * for commands from RAM (a program's own loader), fast for TOS's (ROM): the
 * default. Steps take their programmed rate in all three. Any time.
 */
typedef enum { ST_FLOPPY_FAST, ST_FLOPPY_REAL, ST_FLOPPY_AUTO } st_floppy_timing_t;
void st_set_floppy_timing(st_floppy_timing_t timing);

/* Every colour frame shown with its borders (416 x 276, as Hatari shows
 * them), not only those that open one: the host build's ST_BORDERS, for
 * comparing pictures
 */
void st_show_borders(bool always);

void st_get_status(st_status_t *status);

/* ---- The chips' state, for a status page ----
 *
 * Plain values copied from the emulation, safe to call from another task
 * (they may be a frame old); no side effects.
 */
typedef struct {
    uint8_t mode;           /* $FF8260 as this frame shows it: 0 low, 1 medium, 2 high */
    uint8_t hz;             /* 50, 60, 71 */
    uint32_t base;          /* this frame's video base address */
    uint8_t line_offset;    /* $FF820F: words skipped after each line */
    uint8_t hscroll;        /* $FF8265: pixels scrolled */
    uint16_t palette[16];   /* $FF8240-$FF825E: $0RGB, each nibble's bit 3 its lowest bit */
} st_video_status_t;

void st_get_video_status(st_video_status_t *status);

typedef struct {
    uint8_t ym[14];         /* the YM2149's sound registers as the 68000 wrote them */
    uint8_t dma_control;    /* $FF8901: bit 0 playing, bit 1 repeat */
    uint8_t dma_mode;       /* $FF8921: bits 0-1 rate (6258 Hz x 2^n), bit 7 mono */
    uint32_t dma_start, dma_end;
    /* The LMC1992 as the Microwire set it: master 0 to -80 dB, left and
     * right 0 to -40 dB; mix 0 the YM at -12 dB, 1 mixed, 2 no YM
     */
    int8_t master_db, left_db, right_db;
    uint8_t mix;
} st_sound_status_t;

void st_get_sound_status(st_sound_status_t *status);

typedef struct {
    uint16_t enabled;       /* MFP channels enabled and unmasked, bit n channel n */
    uint8_t timer_mode[4];  /* A-D: 0 stopped, 1-7 delay (prescaler 4 .. 200), 8 event count */
    uint8_t timer_data[4];  /* reload values, 0 = 256 */
} st_mfp_status_t;

void st_get_mfp_status(st_mfp_status_t *status);

typedef struct {
    uint8_t mouse_mode;     /* 0 relative, 1 absolute, 2 keycodes, 3 off */
    uint8_t joystick_mode;  /* 0 events, 1 interrogated, 2 off */
    bool paused;            /* output paused ($13) */
    uint8_t buttons;        /* bit 1 left, bit 0 right */
    int64_t clock;          /* the IKBD's clock now: the host's time_t plus the ST's offset */
} st_ikbd_status_t;

void st_get_ikbd_status(st_ikbd_status_t *status);

/* Free ST RAM as GEMDOS sees it (Malloc(-1) gives the largest block), in
 * bytes; false before GEMDOS is up. Safe to call from another task.
 */
bool st_ram_free(uint32_t *total, uint32_t *largest);

/* Current shifter mode */
void st_get_screen_mode(st_screen_mode_t *mode);

/* Render the visible screen (as latched at the last VBL) to RGB565,
 * mode->width x mode->height pixels, `stride` pixels per destination row.
 */
void st_render_rgb565(uint16_t *dst, int stride);

/* Render screen line y (0 .. mode->height - 1), mode->width pixels */
void st_render_line_rgb565(int y, uint16_t *dst);

/* Changes when the picture does: the screen memory's writes, the lines'
 * colours, the frame's base, mode, line offset and fine scroll
 */
uint32_t st_screen_signature(void);

/* A key for screen line y that changes whenever the line's picture does
 * (esp32emu's line_key): its screen memory's writes, its colours, the
 * frame's geometry; changed after what it describes
 */
uint32_t st_line_key(int y);

/* Read ST memory without side effects (RAM and ROM only, else 0) */
uint16_t st_peek16(uint32_t address);

/* Provided by the platform: size and free space of the file system holding
 * `path` (the C: folder). False if unknown.
 */
bool st_host_disk_free(const char *path, uint64_t *total, uint64_t *free_bytes);

/* ---- Sound: 16-bit stereo at ST_AUDIO_HZ ----
 *
 * The emulation only records sound register writes; the samples are made
 * by st_audio_render(), meant to run in another task (the audio output).
 */

#ifdef ST_TT
#define ST_AUDIO_HZ     50066       /* the STE's highest DMA sound rate (the Falcon's DAC to 49170 Hz and more) */
#else
#define ST_AUDIO_HZ     25033       /* 4 x the lowest STE DMA sound rate */
#endif

/* Turn sound rendering on before st_init() if anything will call
 * st_audio_render(); otherwise sound costs (almost) nothing.
 */
void st_audio_enable(bool enable);

/* Render up to `frames` stereo frames (L, R interleaved), never past the
 * emulated time; returns the number rendered. Call from one task only.
 */
int st_audio_render(int16_t *dst, int frames);

/* Emulated sound not yet rendered, in frames: the emulation's lead */
int st_audio_pending(void);

/* ---- Floppy drives: 0 = A:, 1 = B: ----
 *
 * Disk images: .ST (raw sectors, written back as the ST writes), .MSA
 * (written into its unpacked copy, packed again by st_floppy_flush()) and
 * .STX (Pasti: originals with their copy protection; written sectors in a
 * side file). Not while st_run_frame() runs; the ST notices the change
 * like a real disk swap. Disks stay in through st_reset() and st_init().
 */
bool st_floppy_insert(int drive, const char *path);
void st_floppy_eject(int drive);            /* (flushes first) */

/* An .MSA image packed again from its copy if the ST wrote to it since
 * (call once the drive's writes have stopped a while: the whole image is
 * rewritten). True when there was nothing to do or it's done. Not while
 * st_run_frame() runs.
 */
bool st_floppy_flush(int drive);
const char *st_floppy_path(int drive);     /* NULL when empty */
bool st_floppy_write_protected(int drive);

/* The unpacked copy an .MSA image gets on first use: ".<name>.st" in the
 * same folder (delete it along with the image)
 */
void st_floppy_unpacked_path(const char *path, char *out, size_t len);

/* Write a blank formatted 720 KB .ST image (80 tracks, 9 sectors, 2 sides) */
bool st_floppy_create(const char *path);

/* The disk's free space and size in bytes as its FAT counts them (the data
 * area), read from the image now: not while st_run_frame() runs on another
 * task. False when empty or not a FAT disk.
 */
bool st_floppy_space(int drive, uint64_t *free_bytes, uint64_t *size);

/* Drive activity, safe to read from another task (values may be a frame old) */
typedef struct {
    int light;              /* drive whose light is on (selected, motor running), -1 none */
    int track[2];           /* head position of A: and B: */
    uint32_t reads[2];      /* sectors read and written since power-on */
    uint32_t writes[2];
} st_floppy_status_t;

void st_floppy_status(st_floppy_status_t *status);

/* ---- ACSI hard disks: devices 0 and 1 on the hard disk port ----
 *
 * Raw images of a whole disk, 512-byte sectors (.IMG, .HD, as Hatari's and
 * the MiSTer's), read and written straight through to the file
 * (write-protected if it's read-only). With a hard disk driver in an
 * image's root sector (AHDI, HDDRIVER, ICD, PPDriver) TOS boots from it,
 * and the driver mounts the partitions from C: on; the host folder's drive
 * (hd_path) then comes after them. Not while st_run_frame() runs; the bus
 * has them at once, TOS and its driver look for them at a reset. They stay
 * in through st_reset() and st_init().
 */
#define ST_ACSI_DEVICES     2
bool st_acsi_insert(int device, const char *path);
void st_acsi_eject(int device);
const char *st_acsi_path(int device);      /* NULL when empty */
bool st_acsi_write_protected(int device);
uint64_t st_acsi_size(int device);          /* bytes, 0 when empty */
/* Count the supported FAT partitions. Call while the emulation is paused
 * or from the emulation task between frames. */
bool st_acsi_space(int device, uint64_t *free_bytes, uint64_t *size);

/* Activity, safe to read from another task (values may be a frame old) */
typedef struct {
    int light;              /* device that ran a command lately, -1 none */
    uint32_t reads[ST_ACSI_DEVICES];        /* sectors read and written since power-on */
    uint32_t writes[ST_ACSI_DEVICES];
} st_acsi_status_t;

void st_acsi_status(st_acsi_status_t *status);

/* Bootable FAT16 disks. On ESP, use the AHDI flash partition first and
 * fall back to the supplied image path. The host uses the image path. */
bool st_ahdi_template(const char *path);
bool st_ahdi_create(const char *path, const char *source_path, uint32_t bytes);
#ifndef ESP_PLATFORM
/* Copy the AHDI boot code and driver into a 512 KiB flash template. */
bool st_ahdi_prepare_template(const char *path, const char *source_path);
#endif

/* The host folder's drive letter: 'C', or after the partitions of a hard
 * disk image TOS boots (known once the ST has started)
 */
char st_hd_drive(void);

/* The last file the ST opened, created or started on the host folder's
 * drive, as "C:\GAMES\X.PRG". Returns "opened", "created", "started", or
 * NULL (path "") for none yet. Safe to call from another task.
 */
const char *st_hd_last_file(char *path, size_t len);

/* ---- IKBD input: safe to call from another task ---- */

/* ST keyboard scancode (make code, $01-$72) */
void st_ikbd_key(uint8_t scancode, bool pressed);

/* Type text, a key every 4 frames, after what's still being typed (1024
 * characters waiting at most: the rest left out): the keys TOS's tables
 * give each character, with Shift where needed; '\n' Return, '\b'
 * Backspace, '\t' Tab
 */
void st_type(const char *text);
/* Whether a key of typed text is still to come or still down */
bool st_typing(void);

/* Relative mouse motion and button state */
void st_ikbd_mouse(int dx, int dy, bool left, bool right);

/* Joystick port 0 or 1: bit 0 up, 1 down, 2 left, 3 right, 7 fire */
void st_ikbd_joystick(int port, uint8_t state);

/* The IKBD time-of-day clock (TOS reads it, an STE has no RTC) follows the
 * host's local time: set the system clock and TZ and the ST has the time.
 */

#ifdef ST_TT
/* ---- The TT's SCSI disks: IDs 0-6 (the TT is 7) ----
 *
 * Images of whole disks (.IMG, .HD: an Atari root sector and partitions,
 * TOS 3 boots one whose root sector sums to $1234), read and written
 * through; not while st_run_frame() runs; they stay in through st_reset()
 * and st_init(), as the ACSI ones (tt_scsi.c)
 */
#define ST_SCSI_DEVICES 7
bool st_scsi_insert(int id, const char *path);
void st_scsi_eject(int id);
const char *st_scsi_path(int id);           /* NULL when empty */
bool st_scsi_write_protected(int id);
uint64_t st_scsi_size(int id);              /* bytes, 0 when empty */
/* Its free space and size in bytes as its partitions' FATs count them */
bool st_scsi_space(int id, uint64_t *free_bytes, uint64_t *size);

/* Activity, safe to read from another task (values may be a frame old) */
typedef struct {
    int light;                              /* the ID busy now, -1 none */
    uint32_t reads[ST_SCSI_DEVICES], writes[ST_SCSI_DEVICES];   /* commands since power-on */
} st_scsi_status_t;
void st_scsi_status(st_scsi_status_t *status);
#endif

#ifdef ST_TT
/* ---- The Falcon's IDE drives: 0 the master, 1 the slave ----
 *
 * Images of whole disks, the same as ACSI and SCSI ones (TOS sees their
 * bytes in order; TOS 4 boots one whose root sector sums to $1234), read
 * and written through; not while st_run_frame() runs; they stay in through
 * st_reset() and st_init() (falcon_ide.c). The port is there while one is
 * in
 */
#define ST_IDE_DEVICES 2
bool st_ide_insert(int n, const char *path);
void st_ide_eject(int n);
const char *st_ide_path(int n);             /* NULL when empty */
bool st_ide_write_protected(int n);
uint64_t st_ide_size(int n);                /* bytes, 0 when empty */
bool st_ide_space(int n, uint64_t *free_bytes, uint64_t *size);
typedef struct {
    int light;                              /* the drive busy now, -1 none */
    uint32_t reads[ST_IDE_DEVICES], writes[ST_IDE_DEVICES];     /* sectors since power-on */
} st_ide_status_t;
void st_ide_status(st_ide_status_t *status);
#endif

#ifdef ST_TT
/* ---- The TT's MC146818 across runs (tt_rtc.c) ----
 *
 * Its NVRAM (registers 14-63: TOS 3's settings, bytes 62-63 their checksum)
 * and how far its clock is from the host's, in seconds (moved when the TT
 * sets the time): read them to keep, set them after st_init() before the
 * first frame
 */
#define ST_TT_NVRAM_SIZE 50
void st_tt_nvram_get(uint8_t nvram[ST_TT_NVRAM_SIZE]);
void st_tt_nvram_set(const uint8_t nvram[ST_TT_NVRAM_SIZE]);
int64_t st_tt_clock_offset(void);
void st_tt_set_clock_offset(int64_t seconds);
#endif

#ifdef ST_TT
/* ---- The TT's SCC lines (channel 0 A: Serial 2 / LAN, 1 B: Modem 2) ----
 *
 * Characters the TT sends come out through tx (on the emulation task, as
 * their last bit goes); st_tt_scc_receive() queues one for a channel's
 * receiver (it lands at the line's rate): call it between frames. False if
 * the queue is full.
 */
void st_tt_scc_tx(void (*tx)(int channel, uint8_t byte));
bool st_tt_scc_receive(int channel, uint8_t byte);
#endif

#ifdef ST_TT
/* ---- The TT's MFP lines (0: Modem 1, the ST-MFP's USART; 1: Serial 1,
 * the TT-MFP's) ----
 *
 * As the SCC's: bytes out through tx as their last bit goes, in through
 * st_tt_mfp_receive() (false: its queue is full; they land at the line's
 * rate). st_tt_modem1_carrier() sets Modem 1's DCD and CTS inputs (GPIP 1
 * and 2): on while something is connected (Serial 1 has no such lines).
 */
void st_tt_mfp_tx(void (*tx)(int line, uint8_t byte));
bool st_tt_mfp_receive(int line, uint8_t byte);
void st_tt_modem1_carrier(bool on);
/* MIDI (the ACIA at $FFFC04, 31250 baud: a byte each 320 us either way):
 * st_tt_midi_tx() gives what the machine sends (each byte as its last bit
 * goes), st_tt_midi_receive() queues one for it (false: its queue is full;
 * MIDI has no flow control, so the machine misses bytes it doesn't read in
 * time: OVRN). The TT and the Falcon; the ST builds keep their MIDI ACIA
 * as it was (no line)
 */
void st_tt_midi_tx(void (*tx)(uint8_t byte));
bool st_tt_midi_receive(uint8_t byte);

/* The TT's VME LAN card (Riebl's, an Am7990 LANCE: tt_vme.c): the cable.
 * st_tt_lan_tx() gives each frame the machine sends (destination first, no
 * CRC; none set: no transceiver, so no carrier); st_tt_lan_receive() offers
 * one from the cable: taken, dropped (as a real cable loses it: the
 * receiver off, the address filter's), or busy (no buffer of the
 * machine's free yet: offer it again later)
 */
enum { ST_LAN_TAKEN, ST_LAN_DROPPED, ST_LAN_BUSY };
void st_tt_lan_tx(void (*tx)(const uint8_t *frame, int len));
int st_tt_lan_receive(const uint8_t *frame, int len);
typedef struct {
    uint8_t mac[6];                         /* the card's Ethernet address */
    bool running;                           /* its LANCE's receiver or transmitter on */
} st_tt_lan_status_t;
void st_tt_lan_status(st_tt_lan_status_t *s);
#endif

#ifdef ST_TT
/* The TT's colours as its mode shows them ($0RGB, 4 bits a gun: TT Low's
 * 256, the bank's 16 or 4, the monochrome modes' paper and ink); how many
 */
int st_tt_palette(uint16_t rgb[256]);
#endif

#ifdef ST_TT
/* The Falcon's colours as its mode shows them, $RRGGBB (the Videl's 6 bits
 * a gun, scaled to 8; the ST modes' 4): the 256, 16, 4 or 2 of a bitplane
 * mode; 0 in true colour (its pixels are their own colours)
 */
int st_falcon_palette(uint32_t rgb[256]);

/* The Falcon's sound matrix as it is now, for a status page */
typedef struct {
    bool play, record, play_loop;
    bool bits16, mono;
    int tracks;                 /* stereo tracks played */
    uint32_t rate, dsp_rate;    /* Hz: DMA play's clock, the DSP's */
    int dac_source;             /* 0 DMA play, 1 the DSP, 2 external, 3 the ADC */
    bool dsp_connected;         /* the DSP's SSI in the matrix */
    uint8_t codec_in, adc_in;   /* $FF8937 (bit 0 the ADC, 1 the matrix), $FF8938 (1: the YM) */
} st_falcon_sound_t;
void st_falcon_sound_status(st_falcon_sound_t *status);
#endif
