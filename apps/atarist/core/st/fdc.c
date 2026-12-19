/*
 * DMA chip + WD1772 floppy controller ($FF8604-$FF860D), drives A: and B:
 * (disk images in floppy.c).
 *
 * Commands take time. Fast: a sector 2 ms wherever it is, no spin-up.
 * Real (st_set_floppy_timing(); Auto, the default: for commands from RAM,
 * a program's own loader, TOS's fast): the disk turns, sectors lie
 * where TOS formats them, the motor spins up and the WD1772 gives up after
 * 5 index pulses, as Hatari has it (tools/fdcprobe.py compares them). Steps
 * take their programmed rate in both. Data moves through the DMA a whole
 * sector at a time when the sector is done.
 *
 * A track is its ID fields where they lie (floppy.c: an .ST's where TOS
 * formats them, a Pasti image's as recorded); the search takes them in the
 * order they pass the head, by the WD1772's datasheet: the track and sector
 * registers compared, an ID with a wrong CRC sets CRC and the search goes
 * on, as it does past an ID whose data mark doesn't follow; a data field's
 * CRC error ends even a multiple-sector read; its mark's type into status
 * bit 5. A Pasti image is always read at a real drive's speed.
 *
 * A disk change briefly blocks the write-protect sensor, which is how TOS
 * notices it. With the HDC selected the bytes go to the ACSI bus (acsi.c),
 * which shares the DMA and the interrupt line.
 */
#include <string.h>
#include "m68k.h"
#include "st_internal.h"

#define MODE_A0             0x0002
#define MODE_A1             0x0004
#define MODE_HDC            0x0008
#define MODE_SECTOR_COUNT   0x0010
#define MODE_WRITE          0x0100

/* Status register: type I / type II+III meanings */
#define ST_MOTOR_ON         0x80
#define ST_WRITE_PROT       0x40
#define ST_SPUN_UP          0x20    /* type I */
#define ST_RECORD_TYPE      0x20    /* type II/III: a deleted data mark */
#define ST_RNF              0x10    /* record not found / seek error */
#define ST_CRC              0x08
#define ST_TRACK0           0x04    /* type I */
#define ST_LOST_DATA        0x04    /* type II/III */
#define ST_INDEX            0x02    /* type I */
#define ST_BUSY             0x01

#define PSG_SIDE_0          0x01    /* port A: 1 = side 0 */
#define PSG_DRIVE_A         0x02    /* active low */
#define PSG_DRIVE_B         0x04

#define SECTOR              512
#define TRACK_BYTES         6250    /* raw MFM track at 250 kbit/s */
#ifdef ST_TT
#define TRACK_MAX           12800   /* read track's longest (a high-density track: 12500) */
#else
#define TRACK_MAX           10240   /* read track's longest (Pasti's track images: 9216) */
#endif
#define SECTOR_MAX          1024

/* Times in CPU cycles */
#define MS                  (ST_CPU_HZ / 1000)
#define REVOLUTION          (200 * MS)      /* 300 rpm */
#define INDEX_PULSE         (2 * MS)
#define SECTOR_TIME         (2 * MS)
#define TRACK_TIME          (20 * MS)       /* read/write track */
#define COMMAND_TIME        (MS / 4)        /* minimum */
#define NOT_FOUND_TIME      REVOLUTION      /* real: 5 revolutions */
#define MOTOR_OFF_TIME      (9 * REVOLUTION)
#define DISK_CHANGE_TIME    (500 * MS)
#define SETTLE_TIME         (15 * MS)       /* E (type II/III) and verify (type I) */

/* A sector from its sync bytes (12 x $00, 3 x $A1): the ID's $FE mark 15
 * bytes in, its CRC read by 22, the data field's first byte at 60 (after a
 * gap of 22, syncs and its mark), then the data and its CRC
 */
#define ID_MARK             15
#define ID_END              22
#define DATA_START          60
#define SYNC_ZEROS          12

static const int step_rates[4] = { 6 * MS, 12 * MS, 2 * MS, 3 * MS };

static struct {
    /* DMA */
    uint16_t mode;
    uint32_t dma_address;
    uint16_t sector_count;

    /* WD1772 registers */
    uint8_t command, status, track, sector, data;
    bool type1_status;          /* status shows the type I bits */
    int step_dir;

    /* Running command */
    int busy;                   /* cycles to the command's next event, 0 = idle */
    bool refused;               /* write to a protected disk: just ends */
    int drive;                  /* -1 = none selected */
    int side;
    int motor;                  /* cycles until the motor stops, 0 = off */
    uint32_t rotation;          /* cycles into the revolution */
    int id_sector;              /* next sector ID under the head */
    int spin_end;               /* busy's value as the command's spin-up ends, -1: none */
    int found;                  /* the track's sector the command found, -1: none */
    bool id_crc;                /* the search met a matching ID with a wrong CRC */
    int data_cycles;            /* a Pasti sector being read: its data field's cycles to the event, 0: none */
    int blocks;                 /* its 16-byte blocks, each done this long into the field */
    int block_end[SECTOR_MAX / 16];
    int blocks_done;            /* those in RAM */
    int size;                   /* its data's bytes (in the buffer) */
    int track_bytes;            /* a read track's instead: its bytes a turn, coming evenly */
    int dma_bytes;              /* bytes moved 16 at a time since the sector count's last step */

    int head[2];                /* head position of each drive */
    int changing[2];            /* cycles left of a disk change */

    bool real;                  /* this command in real time (see st_set_floppy_timing()) */
    int late;                   /* cycles since the event that runs (fdc_advance()'s overshoot) */
} fdc;

static st_floppy_timing_t s_timing = ST_FLOPPY_AUTO;

bool st_debug_fdc;                      /* log each command (the host build's ST_FDCLOG) */

/* Sectors moved, for status displays (survive resets) */
static uint32_t sectors_read[2], sectors_written[2];

/* A track (TRACK_MAX), then a sector's data field while a track is made */
static uint8_t *buffer;

/* GPIP 5: the floppy controller's INTRQ and the ACSI bus's IRQ, wired together */
static bool fdc_irq, hdc_irq;

#ifdef ST_TT
static bool ide_irq;                /* (the Falcon's IDE drive's INTRQ on the same line: falcon_ide.c) */
static bool scsi_irq;               /* (and its 5380's: tt_scsi.c) */
#define GPIP5_IRQ   (fdc_irq || hdc_irq || ide_irq || scsi_irq)

/* The TT's and the Falcon's density register ($FF860E: bits 1-0 3 HD, 0
 * DD), read back as written (Hatari's; AHDI's Falcon SCSI code waits for
 * its bit 3 clear). Their drives read a track at its own density only: a
 * high-density one (floppy.c's, 12500 bytes a turn) with 3, a double-
 * density one with 0, as Hatari has it; else the WD1772 finds no ID there
 * and TOS tries the other density
 */
static uint16_t s_density;
static floppy_track_t s_wrong_density;  /* (no IDs: what such a track reads as) */

static bool density_matches(const floppy_track_t *t)
{
    bool hd = t->length > TRACK_BYTES * 3 / 2;
    return !ST_030() || (s_density & 3) == (hd ? 3 : 0);
}
#else
#define GPIP5_IRQ   (fdc_irq || hdc_irq)
#endif

static void set_intrq(bool active)
{
    fdc_irq = active;
    mfp_set_gpip(MFP_GPIP_FDC, !GPIP5_IRQ);
}

void fdc_set_hdc_irq(bool active)
{
    hdc_irq = active;
    mfp_set_gpip(MFP_GPIP_FDC, !GPIP5_IRQ);
}

#ifdef ST_TT
void fdc_set_ide_irq(bool active)
{
    ide_irq = active;
    mfp_set_gpip(MFP_GPIP_FDC, !GPIP5_IRQ);
}

void fdc_set_scsi_irq(bool active)
{
    scsi_irq = active;
    mfp_set_gpip(MFP_GPIP_FDC, !GPIP5_IRQ);
}
#endif

void fdc_reset(void)
{
    if (buffer == NULL) {
        buffer = ST_PSRAM_CALLOC(TRACK_MAX + SECTOR_MAX + 8);
    }
    acsi_reset();
    int changing[2] = { fdc.changing[0], fdc.changing[1] };
    memset(&fdc, 0, sizeof(fdc));
    fdc.changing[0] = changing[0];
    fdc.changing[1] = changing[1];
    fdc.sector = 1;
    fdc.step_dir = 1;
    fdc.drive = -1;
    fdc.type1_status = true;
    fdc.found = -1;
    fdc.spin_end = -1;
    set_intrq(false);
}

void fdc_disk_changed(int drive)
{
    fdc.changing[drive] = DISK_CHANGE_TIME;
}

void st_set_floppy_timing(st_floppy_timing_t timing)
{
    s_timing = timing;
}

/* ---- real timing: where things are on the turning disk ----------------- */

/* A track's bits and bytes in cycles: its length a turn */
static int bit_time(const floppy_track_t *t, int bits)
{
    return (int)((int64_t)bits * REVOLUTION / (t->length * 8));
}

static int byte_time(const floppy_track_t *t, int bytes)
{
    return bit_time(t, bytes * 8);
}

/* Where the head is `after` cycles from now, in cycles past the index */
static int position(int after)
{
    int64_t p = ((int64_t)fdc.rotation - fdc.late + after) % REVOLUTION;
    return (int)(p < 0 ? p + REVOLUTION : p);
}

/* From `after`: until the next index pulse */
static int to_index(int after)
{
    int p = position(after);
    return p == 0 ? 0 : REVOLUTION - p;
}

/* From `after`: until sector i's sync bytes pass the head again */
static int to_sector(const floppy_track_t *t, int i, int after)
{
    int at = bit_time(t, t->sector[i].bit - ID_MARK * 8) - position(after);
    at %= REVOLUTION;
    at = at < 0 ? at + REVOLUTION : at;
    /* The WD1772 finds an ID by its $A1 syncs: a search that begins in the
     * 12 zeros before them still gets it (negative: the zeros began that
     * long ago). TOS reads Kick Off 2's sectors, 584 bytes apart, one by
     * one so, as on Hatari; it waited a turn for each.
     */
    if (at > REVOLUTION - byte_time(t, SYNC_ZEROS)) {
        at -= REVOLUTION;
    }
    return at;
}

/* Sector i's data bytes read: in their recorded time (its bytes 16 at a
 * time, each block's in 4 us steps; or the field's as a whole), or at 32
 * us a byte
 */
static int data_bytes_time(const floppy_track_t *t, int i)
{
    const floppy_sector_t *s = &t->sector[i];
    int size = 128 << (s->id[3] & 3);
    if (s->flags & FLOPPY_BIT_WIDTH) {
        uint16_t times[SECTOR_MAX / 16];
        int n = floppy_sector_timing(fdc.drive, i, times, SECTOR_MAX / 16), us = 0;
        for (int k = 0; k < n; k++) {
            us += times[k] * 4;
        }
        if (n > 0) {
            return (int)((int64_t)us * MS / 1000);
        }
    }
    if (s->read_time != 0) {
        return (int)((int64_t)s->read_time * MS / 1000);
    }
    return byte_time(t, size);
}

/* Sector i's data field read, from its sync bytes on */
static int data_time(const floppy_track_t *t, int i)
{
    const floppy_sector_t *s = &t->sector[i];
    if (s->read_time == 0 && !(s->flags & FLOPPY_BIT_WIDTH)) {
        return byte_time(t, DATA_START + (128 << (s->id[3] & 3)) + 2);
    }
    return byte_time(t, DATA_START) + data_bytes_time(t, i) + byte_time(t, 2);
}

/* A Pasti sector's read: its data (fuzzy bits drawn now), when each 16
 * bytes of it reach the DMA and RAM (its address moves on by them:
 * Macrodos/Speedlock time that; loaders stop a read by Force Interrupt
 * once it reaches where they want)
 */
static void plan_dma(const floppy_track_t *t, int i)
{
    const floppy_sector_t *s = &t->sector[i];
    int size = 128 << (s->id[3] & 3), n = size / 16;
    int bytes = data_bytes_time(t, i);
    fdc.size = floppy_sector_data(fdc.drive, i, buffer);
    fdc.blocks_done = 0;
    fdc.track_bytes = 0;
    uint16_t times[SECTOR_MAX / 16];
    int timed = (s->flags & FLOPPY_BIT_WIDTH) ? floppy_sector_timing(fdc.drive, i, times, n) : 0;
    int64_t us = 0;
    for (int k = 0; k < n; k++) {
        if (timed == n) {
            us += times[k] * 4;
            fdc.block_end[k] = (int)(us * MS / 1000);
        } else {
            fdc.block_end[k] = (int)((int64_t)bytes * (k + 1) / n);
        }
    }
    fdc.blocks = n;
    fdc.data_cycles = bytes + byte_time(t, 2);
}

/* A Pasti sector's blocks into RAM up to block `upto`, while the DMA's
 * sector count lasts (one step a 512 bytes)
 */
static void dma_blocks(int upto)
{
    while (fdc.blocks_done < upto && fdc.sector_count > 0) {
        int n = fdc.size - 16 * fdc.blocks_done < 16 ? fdc.size - 16 * fdc.blocks_done : 16;
        const uint8_t *p = buffer + 16 * fdc.blocks_done++;
        if (st_ram_range(fdc.dma_address, n)) {
            st_ram_write(fdc.dma_address, p, n);
        }
        fdc.dma_address = (fdc.dma_address + n) & 0xFFFFFF;
        fdc.dma_bytes += n;
        if (fdc.dma_bytes >= SECTOR) {
            fdc.dma_bytes = 0;
            fdc.sector_count--;
        }
    }
}

/* ... and those that have come by now (the line's cycles since the
 * controller's time last moved on)
 */
static void dma_catch_up(void)
{
    if (fdc.busy <= 0 || fdc.data_cycles <= 0) {
        return;
    }
    int into = fdc.data_cycles - fdc.busy + st_bus_cycle_in_line();
    int k = fdc.blocks_done;
    if (fdc.track_bytes > 0) {
        k = into <= 0 ? 0 : (int)((int64_t)into * fdc.track_bytes / ((int64_t)16 * REVOLUTION));
        k = k > fdc.blocks ? fdc.blocks : k;
    } else {
        while (k < fdc.blocks && fdc.block_end[k] <= into) {
            k++;
        }
    }
    dma_blocks(k);
}

static uint32_t dma_address_now(void)
{
    dma_catch_up();
    return fdc.dma_address;
}

/* Time from now until the 5th index pulse of a search that begins `after`
 * from now (the WD1772 gives up)
 */
static int not_found_time(int after)
{
    return after + to_index(after) + 4 * REVOLUTION;
}

/* The first of the track's IDs to pass the head from `after` on with the
 * track register's number (and the sector register's: sector) and a right
 * CRC (and a data field after it: data): its index in fdc.found (-1: none),
 * the time until its sync bytes in *when; none found but a matching ID with
 * a wrong CRC: fdc.id_crc (the WD1772 clears CRC again at a right one)
 */
static bool find_id(const floppy_track_t *t, int after, bool sector, bool data, int *when)
{
    int best = -1, best_t = 0, crc_t = -1;
    for (int i = 0; t != NULL && i < t->count; i++) {
        const floppy_sector_t *s = &t->sector[i];
        if (s->id[0] != fdc.track || (sector && s->id[2] != fdc.sector)) {
            continue;
        }
        int d = to_sector(t, i, after);
        if (s->flags & FLOPPY_ID_CRC) {
            crc_t = crc_t < 0 || d < crc_t ? d : crc_t;
        } else if (!(data && (s->flags & FLOPPY_NO_DATA)) && (best < 0 || d < best_t)) {
            best = i;
            best_t = d;
        }
    }
    fdc.found = best;
    fdc.id_crc = crc_t >= 0 && best < 0;
    *when = best_t;
    return best >= 0;
}

/* The next ID to pass the head from `after` on, whatever it says */
static bool next_id(const floppy_track_t *t, int after, int *when)
{
    int best = -1, best_t = 0;
    for (int i = 0; t != NULL && i < t->count; i++) {
        int d = to_sector(t, i, after);
        if (best < 0 || d < best_t) {
            best = i;
            best_t = d;
        }
    }
    fdc.found = best;
    *when = best_t;
    return best >= 0;
}

/* The 6th index pulse after the motor starts */
static int spin_up_time(void)
{
    return to_index(0) + 5 * REVOLUTION;
}

static bool command_from_rom(void)
{
    uint32_t pc = m68k_get_reg(NULL, M68K_REG_PPC) & 0xFFFFFF;
    return pc >= st.rom_base && pc < st.rom_base + st.rom_size;
}

static int selected_drive(void)
{
    uint8_t a = psg_port_a();
    return !(a & PSG_DRIVE_A) ? 0 : !(a & PSG_DRIVE_B) ? 1 : -1;
}

static bool write_protected(int drive)
{
    return fdc.changing[drive] > 0 || (floppy_present(drive) && floppy_write_protected(drive));
}

/* ---- DMA ---------------------------------------------------------------- */

/* The DMA moves data while its sector count is non-zero */
bool fdc_dma_to_ram(const uint8_t *src, int len)
{
    if (fdc.sector_count == 0) {
        return false;
    }
    if (st_ram_range(fdc.dma_address, len)) {
        st_ram_write(fdc.dma_address, src, len);
    }
    fdc.dma_address = (fdc.dma_address + len) & 0xFFFFFF;
    fdc.sector_count -= (len + SECTOR - 1) / SECTOR;
    return true;
}

bool fdc_dma_from_ram(uint8_t *dst, int len)
{
    if (fdc.sector_count == 0) {
        return false;
    }
    if (st_ram_range(fdc.dma_address, len)) {
        st_ram_read(fdc.dma_address, dst, len);
    } else {
        memset(dst, 0, len);
    }
    fdc.dma_address = (fdc.dma_address + len) & 0xFFFFFF;
    fdc.sector_count -= (len + SECTOR - 1) / SECTOR;
    return true;
}

/* ---- commands ----------------------------------------------------------- */

static void finish(void)
{
    fdc.busy = 0;
    fdc.status &= ~ST_BUSY;
    fdc.motor = MOTOR_OFF_TIME;
    set_intrq(true);
    if (st_debug_fdc) {
        ST_LOGI("FDC $%02X done: status $%02X, track %d sector %d, found %d, DMA $%06X count %d",
                fdc.command, fdc.status, fdc.track, fdc.sector, fdc.found,
                (unsigned)fdc.dma_address, fdc.sector_count);
    }
}

/* The track under the head of the command's drive, NULL without a disk */
static const floppy_track_t *head_track(void)
{
    if (fdc.drive < 0 || !floppy_present(fdc.drive)) {
        return NULL;
    }
#ifdef ST_TT
    const floppy_track_t *t = floppy_track(fdc.drive, fdc.head[fdc.drive], fdc.side);
    if (t != NULL && !density_matches(t)) {
        s_wrong_density.length = t->length;
        return &s_wrong_density;
    }
    return t;
#else
    return floppy_track(fdc.drive, fdc.head[fdc.drive], fdc.side);
#endif
}

#ifdef ST_TT
/* The image's own picture of the track under the head, 0 if none (or read
 * at the other density: then one made from no IDs, gap bytes)
 */
static int track_image(const floppy_track_t *t)
{
    return t == &s_wrong_density ? 0 : floppy_track_image(fdc.drive, buffer, TRACK_MAX);
}
#endif

/* Read or write sector from `after`: the time to the command's event, the
 * sector's data field gone by (fdc.found) or the WD1772 giving up
 */
static int sector_search(int after)
{
    const floppy_track_t *t = head_track();
    int when;
    bool reading = fdc.command < 0xA0;     /* (a write puts the data field there) */
    bool found = find_id(t, after, true, reading, &when);
    fdc.data_cycles = 0;
    if (!fdc.real) {
        return found ? SECTOR_TIME : NOT_FOUND_TIME;
    }
    if (found && reading && floppy_real_timing(fdc.drive)) {
        plan_dma(t, fdc.found);
    }
    return found ? after + when + data_time(t, fdc.found) : not_found_time(after);
}

/* Through the DMA 512 bytes at a time (its sector count's step) */
static bool dma_to_ram(const uint8_t *src, int len)
{
    bool ok = true;
    for (int i = 0; i < len; i += SECTOR) {
        ok = fdc_dma_to_ram(src + i, len - i < SECTOR ? len - i : SECTOR) && ok;
    }
    return ok;
}

static uint16_t crc16(uint16_t crc, const uint8_t *p, int len)
{
    while (len--) {
        crc ^= *p++ << 8;
        for (int i = 0; i < 8; i++) {
            crc = (crc & 0x8000) ? (crc << 1) ^ 0x1021 : crc << 1;
        }
    }
    return crc;
}

/* Restore, seek, step, step in, step out: start (lead: real timing's spin-up) */
static void type1_start(uint8_t cmd, int lead)
{
    /* The datasheet's type I flow: restore and seek step until the track
     * register equals the data register (restore: $FF to TR, 0 to DR); a
     * step out with the head at track 0 (TR00) sets TR to 0 and steps no
     * more. TOS seeking from where it last left the head (TR 79) to 2,
     * with a program's own commands having put the head at 2, stops at
     * track 0 with TR 0 and its verify passes (Time Bandit), as on Hatari
     */
    int steps = 0;
    int head = fdc.drive >= 0 ? fdc.head[fdc.drive] : -1;   /* (-1: no drive, no TR00) */
    if ((cmd >> 4) <= 0x1) {
        if ((cmd >> 4) == 0x0) {
            fdc.track = 0xFF;
            fdc.data = 0;
        }
        while (fdc.track != fdc.data) {
            fdc.step_dir = fdc.data > fdc.track ? 1 : -1;
            fdc.track = (fdc.track + fdc.step_dir) & 0xFF;
            if (fdc.step_dir < 0 && head == 0) {
                fdc.track = 0;
                break;
            }
            steps++;
            if (head >= 0) {
                head += fdc.step_dir;
                head = head > 85 ? 85 : head;   /* (the end stop) */
            }
        }
    } else {
        if ((cmd >> 5) == 2) {
            fdc.step_dir = 1;   /* step in */
        } else if ((cmd >> 5) == 3) {
            fdc.step_dir = -1;  /* step out */
        }
        if (cmd & 0x10) {       /* update the track register */
            fdc.track = (fdc.track + fdc.step_dir) & 0xFF;
        }
        if (fdc.step_dir < 0 && head == 0) {
            fdc.track = 0;
        } else {
            steps = 1;
            if (head >= 0) {
                head += fdc.step_dir;
                head = head > 85 ? 85 : head;
            }
        }
    }
    if (fdc.drive >= 0) {
        fdc.head[fdc.drive] = head;
    }
    fdc.busy = lead + COMMAND_TIME + steps * step_rates[cmd & 3];
    if (fdc.real && (cmd & 0x04) && fdc.drive >= 0 && floppy_present(fdc.drive)) {
        /* Verify: the head settles, then an ID with the register's track */
        const floppy_track_t *t = head_track();
        int after = fdc.busy + SETTLE_TIME, when;
        fdc.busy = find_id(t, after, false, false, &when) ? after + when + byte_time(t, ID_END)
                                                         : not_found_time(after);
    }
}

static void type1_end(void)
{
    uint8_t cmd = fdc.command;
    fdc.status &= ~(ST_RNF | ST_CRC);
    if (fdc.drive < 0 && (cmd >> 4) == 0x0) {
        fdc.status |= ST_RNF;       /* no drive: track 0 never comes */
    } else if (cmd & 0x04) {
        /* Verify: an ID with the track register's track must come by */
        int when;
        if (!find_id(head_track(), 0, false, false, &when)) {
            fdc.status |= ST_RNF | (fdc.id_crc ? ST_CRC : 0);
        }
    }
    fdc.status |= ST_SPUN_UP;
    finish();
}

/* The sector the command found, on the track under the head now */
static const floppy_sector_t *found_sector(void)
{
    const floppy_track_t *t = head_track();
    return t != NULL && fdc.found >= 0 && fdc.found < t->count ? &t->sector[fdc.found] : NULL;
}

static void read_sector_event(void)
{
    const floppy_sector_t *s = found_sector();
    bool blocks = fdc.data_cycles > 0;      /* (a Pasti sector: its blocks already on their way) */
    fdc.data_cycles = 0;
    int size = s == NULL ? 0 : blocks ? fdc.size : floppy_sector_data(fdc.drive, fdc.found, buffer);
    if (size == 0) {
        fdc.status |= ST_RNF | (fdc.id_crc ? ST_CRC : 0);
        finish();
        return;
    }
    fdc.status = (fdc.status & ~ST_RECORD_TYPE) | (s->flags & FLOPPY_DELETED ? ST_RECORD_TYPE : 0);
    /* With its sector count run out the DMA still takes the controller's
     * bytes (they just don't reach RAM): no Lost Data for the WD1772, as
     * Hatari has it (Super Hang-On reads one sector by a multiple read
     * and checks the status after stopping it)
     */
    if (blocks) {
        dma_blocks(fdc.blocks);
    } else {
        dma_to_ram(buffer, size);
    }
    sectors_read[fdc.drive]++;
    if (s->flags & FLOPPY_DATA_CRC) {
        fdc.status |= ST_CRC;       /* the command ends, even a multiple one */
    } else if (fdc.command & 0x10) {
        fdc.sector++;               /* multiple sectors: on to the next */
        fdc.busy = sector_search(0);
        return;
    }
    finish();
}

static void write_sector_event(void)
{
    const floppy_sector_t *s = found_sector();
    if (s == NULL) {
        fdc.status |= ST_RNF | (fdc.id_crc ? ST_CRC : 0);
        finish();
        return;
    }
    int size = 128 << (s->id[3] & 3);
    for (int i = 0; i < size; i += SECTOR) {
        int n = size - i < SECTOR ? size - i : SECTOR;
        if (!fdc_dma_from_ram(buffer + i, n)) {
            fdc.status |= ST_LOST_DATA;
            memset(buffer + i, 0, n);
        }
    }
    if (floppy_write_data(fdc.drive, fdc.found, buffer, fdc.command & 1) == 0) {
        fdc.status |= ST_RNF;
        finish();
        return;
    }
    sectors_written[fdc.drive]++;
    if (fdc.command & 0x10) {
        fdc.sector++;
        fdc.busy = sector_search(0);
        return;
    }
    finish();
}

static void read_address_event(void)
{
    const floppy_track_t *t = head_track();
    if (t == NULL || t->count == 0) {
        fdc.status |= ST_RNF;
        finish();
        return;
    }
    if (!fdc.real) {
        /* (the IDs one after the other) */
        fdc.id_sector = fdc.id_sector % t->count + 1;
        fdc.found = fdc.id_sector - 1;
    }
    const floppy_sector_t *s = found_sector();
    if (s == NULL) {
        fdc.status |= ST_RNF;
        finish();
        return;
    }
    fdc.id_sector = fdc.found + 1;
    if (s->flags & FLOPPY_ID_CRC) {
        fdc.status |= ST_CRC;
    }
    fdc_dma_to_ram(s->id, 6);
    fdc.sector = s->id[0];          /* the WD1772 puts the track there */
    finish();
}

/* A track as the WD1772 reads it back from the index (gaps, IDs, data,
 * CRCs) when the image has no picture of it: each sector from its sync
 * bytes, a later one over an earlier one's end
 */
static int build_track(const floppy_track_t *t)
{
    int len = t->length < TRACK_MAX ? t->length : TRACK_MAX;
    uint8_t *field = buffer + TRACK_MAX;    /* syncs, mark, data, CRC */
    memset(buffer, 0x4E, len);
    for (int i = 0; i < t->count; i++) {
        const floppy_sector_t *s = &t->sector[i];
        int n = s->bit / 8 - ID_MARK, size = 0;
        static const uint8_t sync[] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xA1, 0xA1, 0xA1 };
        uint8_t id[22];
        memcpy(id, sync, 15);
        id[15] = 0xFE;
        memcpy(id + 16, s->id, 6);
        for (int k = 0; k < 22; k++, n++) {
            if (n >= 0 && n < len) {
                buffer[n] = id[k];
            }
        }
        if (s->flags & FLOPPY_NO_DATA) {
            continue;
        }
        n += 22;
        size = floppy_sector_data(fdc.drive, i, field + 4);
        if (size == 0) {
            size = 128 << (s->id[3] & 3);
            memset(field + 4, 0xE5, size);
        }
        memcpy(field, sync + 12, 3);
        field[3] = s->flags & FLOPPY_DELETED ? 0xF8 : 0xFB;
        uint16_t crc = crc16(0xFFFF, field, size + 4) ^ (s->flags & FLOPPY_DATA_CRC ? 0xFFFF : 0);
        field[size + 4] = crc >> 8;
        field[size + 5] = crc;
        for (int k = 0; k < 12; k++, n++) {
            if (n >= 0 && n < len) {
                buffer[n] = 0;
            }
        }
        for (int k = 0; k < size + 6; k++, n++) {
            if (n >= 0 && n < len) {
                buffer[n] = field[k];
            }
        }
    }
    return len;
}

/* A Pasti track read: from the index, its bytes reach the DMA and RAM 16
 * at a time as they come (Copylock stops it a few blocks in)
 */
static void plan_track_dma(const floppy_track_t *t)
{
#ifdef ST_TT
    int len = track_image(t);
#else
    int len = floppy_track_image(fdc.drive, buffer, TRACK_MAX);
#endif
    fdc.size = len > 0 ? len : build_track(t);
    fdc.blocks = (fdc.size + 15) / 16;
    fdc.blocks_done = 0;
    fdc.track_bytes = t->length;
    fdc.data_cycles = REVOLUTION;
}

static void read_track_event(void)
{
    const floppy_track_t *t = head_track();
    if (fdc.data_cycles > 0) {
        fdc.data_cycles = 0;
        dma_blocks(fdc.blocks);
        finish();
        return;
    }
    if (t == NULL) {
        fdc.status |= ST_RNF;
        finish();
        return;
    }
#ifdef ST_TT
    int len = track_image(t);
#else
    int len = floppy_track_image(fdc.drive, buffer, TRACK_MAX);
#endif
    if (len == 0) {
        len = build_track(t);
    }
    for (int i = 0; i < len; i += SECTOR) {
        int chunk = len - i < SECTOR ? len - i : SECTOR;
        if (!fdc_dma_to_ram(buffer + i, chunk)) {
            break;
        }
    }
    finish();
}

/* Formatting: a Pasti image takes the track as written (floppy.c); a raw
 * image, the sectors found in it ($F5 = sync byte, $FE = ID mark, $FB =
 * data mark, $F7 = CRC), their data stored by number.
 */
static void write_track_event(void)
{
    if (fdc.drive < 0 || !floppy_present(fdc.drive)) {
        fdc.status |= ST_RNF;
        finish();
        return;
    }
    int len = 0;
#ifdef ST_TT
    /* (a high-density track, written with $FF860E's HD bits: twice the bytes) */
    int track_bytes = ST_030() && (s_density & 3) == 3 ? 2 * TRACK_BYTES : TRACK_BYTES;
    while (len < track_bytes) {
        int chunk = track_bytes - len < SECTOR ? track_bytes - len : SECTOR;
#else
    while (len < TRACK_BYTES) {
        int chunk = TRACK_BYTES - len < SECTOR ? TRACK_BYTES - len : SECTOR;
#endif
        if (!fdc_dma_from_ram(buffer + len, chunk)) {
            break;
        }
        len += chunk;
    }
    int formatted = floppy_format_track(fdc.drive, fdc.head[fdc.drive], fdc.side, buffer, len);
    if (formatted >= 0) {
        sectors_written[fdc.drive] += formatted;
        if (st_debug_fdc) {
            ST_LOGI("FDC write track: drive %d track %d side %d, %d sectors", fdc.drive,
                    fdc.head[fdc.drive], fdc.side, formatted);
        }
        finish();
        return;
    }
    int sector = -1;
    for (int i = 1; i < len; i++) {
        if (buffer[i - 1] != 0xF5) {
            continue;
        }
        if (buffer[i] == 0xFE && i + 4 < len) {
            sector = buffer[i + 3];
            i += 4;
        } else if (buffer[i] == 0xFB && sector >= 0 && i + SECTOR < len) {
            if (floppy_write_sector(fdc.drive, fdc.head[fdc.drive], fdc.side, sector, buffer + i + 1)) {
                sectors_written[fdc.drive]++;
            }
            sector = -1;
            i += SECTOR;
        }
    }
    finish();
}

static void command_event(void)
{
    uint8_t cmd = fdc.command;
    if (cmd < 0x80) {
        type1_end();
    } else if (cmd < 0xA0) {
        read_sector_event();
    } else if (cmd < 0xC0) {
        write_sector_event();
    } else if (cmd < 0xD0) {
        read_address_event();
    } else if (cmd < 0xF0) {
        read_track_event();
    } else {
        write_track_event();
    }
}

static void fdc_command(uint8_t cmd)
{
    if ((cmd & 0xF0) == 0xD0) {
        /* Force interrupt: stop the command (what a read brought so far
         * stays); $D8 interrupts at once
         */
        set_intrq(false);
        dma_catch_up();
        fdc.data_cycles = 0;
        if (st_debug_fdc) {
            ST_LOGI("FDC $%02X: stops $%02X, DMA $%06X count %d", cmd, fdc.command,
                    (unsigned)fdc.dma_address, fdc.sector_count);
        }
        if (fdc.busy) {
            fdc.busy = 0;
            fdc.refused = false;
            fdc.status &= ~ST_BUSY;
        } else {
            fdc.type1_status = true;
            fdc.status = 0;
        }
        fdc.motor = MOTOR_OFF_TIME;
        if (cmd & 0x0C) {
            set_intrq(true);
        }
        return;
    }
    if (fdc.busy && !(fdc.spin_end >= 0 && fdc.busy > fdc.spin_end)) {
        return;                     /* the WD1772 ignores commands while busy */
    }
    /* ... but one written while the motor spins up replaces the command
     * there, and starts at once (the motor's on: Hatari's "replaced" in
     * prepare+spinup; Oids checks its disk so before TOS seeks)
     */
    if (fdc.busy && st_debug_fdc) {
        ST_LOGI("FDC $%02X replaces $%02X in its spin-up", cmd, fdc.command);
    }
    fdc.busy = 0;
    fdc.refused = false;
    set_intrq(false);
    bool motor_was_off = fdc.motor == 0;
    fdc.command = cmd;
    fdc.drive = selected_drive();
    fdc.side = (psg_port_a() & PSG_SIDE_0) ? 0 : 1;
    fdc.motor = MOTOR_OFF_TIME + 1;  /* on while busy */
    fdc.status = ST_BUSY;
    fdc.late = 0;
    fdc.found = -1;
    fdc.id_crc = false;
    /* Real timing needs a turning disk (no index pulses without one); a
     * Pasti image always has it
     */
    fdc.real = (s_timing == ST_FLOPPY_REAL || (s_timing == ST_FLOPPY_AUTO && !command_from_rom()) ||
                (fdc.drive >= 0 && floppy_real_timing(fdc.drive))) &&
               fdc.drive >= 0 && floppy_present(fdc.drive);
    /* Real timing: a motor that was off spins up first (h clear), the head
     * settles (E, type II/III)
     */
    int spin = fdc.real && motor_was_off && !(cmd & 0x08) ? spin_up_time() : 0;
    int lead = spin;
    if (fdc.real && cmd >= 0x80 && (cmd & 0x04)) {
        lead += SETTLE_TIME;
    }
    fdc.spin_end = -1;
    /* A drive without a disk gives no index pulses: a spin-up there never
     * ends (until Force Interrupt or another command replaces it). A
     * program's own commands only (real timing's): Projectyle restores
     * drive B and takes its time-out as "no drive B", as on Hatari; TOS's
     * keep failing at once
     */
    if (motor_was_off && !(cmd & 0x08) && fdc.drive >= 0 && !floppy_present(fdc.drive) &&
        (s_timing == ST_FLOPPY_REAL || (s_timing == ST_FLOPPY_AUTO && !command_from_rom()))) {
        if (st_debug_fdc) {
            ST_LOGI("FDC $%02X: drive %d has no disk: its spin-up never ends", cmd, fdc.drive);
        }
        fdc.command = cmd;
        fdc.type1_status = cmd < 0x80;
        fdc.busy = 0x7FFFFFFF;
        fdc.spin_end = 0;
        return;
    }

    if (st_debug_fdc) {
        ST_LOGI("FDC $%02X: drive %d side %d head %d, track %d sector %d data %d, DMA $%06X count %d%s, "
                "frame %u PC $%06X", cmd, fdc.drive, fdc.side, fdc.drive >= 0 ? fdc.head[fdc.drive] : -1,
                fdc.track, fdc.sector, fdc.data, (unsigned)fdc.dma_address, fdc.sector_count,
                fdc.real ? ", real" : "", (unsigned)st.frames,
                (unsigned)(m68k_get_reg(NULL, M68K_REG_PPC) & 0xFFFFFF));
    }
    if (cmd < 0x80) {
        fdc.type1_status = true;
        type1_start(cmd, lead);
        fdc.spin_end = spin ? fdc.busy - spin : -1;
        return;
    }
    fdc.type1_status = false;
    switch (cmd >> 4) {
    case 0x8: case 0x9:             /* read sector(s) */
        fdc.busy = sector_search(lead);
        break;
    case 0xA: case 0xB:             /* write sector(s) */
    case 0xF:                       /* write track */
        if (fdc.drive >= 0 && write_protected(fdc.drive)) {
            fdc.status |= ST_WRITE_PROT;
            fdc.busy = COMMAND_TIME;
            fdc.refused = true;
            break;
        }
        if ((cmd >> 4) == 0xF) {    /* (write track: from index to index) */
            fdc.busy = fdc.real ? lead + to_index(lead) + REVOLUTION : TRACK_TIME;
        } else {
            fdc.busy = sector_search(lead);
        }
        break;
    case 0xC:                       /* read address */
        if (fdc.real) {
            const floppy_track_t *t = head_track();
            int when;
            fdc.busy = next_id(t, lead, &when) ? lead + when + byte_time(t, ID_END) : not_found_time(lead);
        } else {
            const floppy_track_t *t = head_track();
            fdc.busy = t != NULL && t->count > 0 ? MS : NOT_FOUND_TIME;
        }
        break;
    default:                        /* read track: from index to index */
        fdc.busy = fdc.real ? lead + to_index(lead) + REVOLUTION : TRACK_TIME;
        if (fdc.real && floppy_real_timing(fdc.drive) && head_track() != NULL) {
            /* (a Pasti image's from the index after the spin-up's 6th:
             * the datasheet's wait for one, Hatari's 7th)
             */
            int from = spin ? lead + 1 : lead;
            fdc.busy = from + to_index(from) + REVOLUTION;
            plan_track_dma(head_track());
        }
        break;
    }
    fdc.spin_end = spin && !fdc.refused ? fdc.busy - spin : -1;
}

void st_floppy_status(st_floppy_status_t *s)
{
    int d = selected_drive();
    s->light = d >= 0 && fdc.motor > 0 ? d : -1;
    for (int i = 0; i < 2; i++) {
        s->track[i] = fdc.head[i];
        s->reads[i] = sectors_read[i];
        s->writes[i] = sectors_written[i];
    }
}

void fdc_advance(int cycles)
{
    acsi_advance(cycles);
    fdc.rotation = (fdc.rotation + cycles) % REVOLUTION;
    for (int d = 0; d < 2; d++) {
        if (fdc.changing[d] > 0) {
            fdc.changing[d] -= cycles;
        }
    }
    if (fdc.busy > 0) {
        fdc.busy -= cycles;
        if (fdc.busy <= 0) {
            fdc.late = -fdc.busy;   /* (the event was that long ago) */
            fdc.busy = 0;
            if (fdc.refused) {
                fdc.refused = false;
                finish();
            } else {
                command_event();
            }
        }
    } else if (fdc.motor > 0) {
        fdc.motor -= cycles;
        if (fdc.motor < 0) {
            fdc.motor = 0;
        }
    }
}

static uint8_t read_status(void)
{
    set_intrq(false);
    uint8_t s = fdc.status & ~ST_MOTOR_ON;
    if (fdc.motor > 0) {
        s |= ST_MOTOR_ON;
    }
    if (fdc.type1_status) {
        /* Live sensor bits of the selected drive */
        s &= ~(ST_WRITE_PROT | ST_TRACK0 | ST_INDEX);
        int d = selected_drive();
        if (d >= 0) {
            if (write_protected(d)) {
                s |= ST_WRITE_PROT;
            }
            if (fdc.head[d] == 0) {
                s |= ST_TRACK0;
            }
            if (fdc.motor > 0 && floppy_present(d) && fdc.rotation < INDEX_PULSE) {
                s |= ST_INDEX;
            }
        }
    }
    return s;
}

static uint8_t fdc_register_read(void)
{
    switch ((fdc.mode & (MODE_A0 | MODE_A1)) >> 1) {
    case 0:  return read_status();
    case 1:  return fdc.track;
    case 2:  return fdc.sector;
    default: return fdc.data;
    }
}

static void fdc_register_write(uint8_t v)
{
    switch ((fdc.mode & (MODE_A0 | MODE_A1)) >> 1) {
    case 0:  fdc_command(v); break;
    case 1:  if (!fdc.busy) fdc.track = v; break;
    case 2:  if (!fdc.busy) fdc.sector = v; break;
    default: fdc.data = v; break;
    }
}

#ifdef ST_TT
/* The DMA chip's mode and sectors left, for the Falcon's 5380 (tt_scsi.c) */
uint16_t fdc_dma_mode(void)
{
    return fdc.mode;
}

int fdc_dma_sectors(void)
{
    return fdc.sector_count;
}

#endif

uint8_t fdc_read(uint32_t a)
{
#ifdef ST_TT
    if (ST_030() && (a == 0xFF860E || a == 0xFF860F)) {
        return a & 1 ? (uint8_t)s_density : (uint8_t)(s_density >> 8);
    }
#endif
    switch (a) {
    case 0xFF8605:
        if (fdc.mode & MODE_SECTOR_COUNT) {
            return fdc.sector_count;
        }
        if (fdc.mode & MODE_HDC) {
#ifdef ST_TT
            if (ST_FALCON()) {
                return falcon_scsi_read(fdc.mode & 7);      /* (the Falcon's 5380: tt_scsi.c) */
            }
#endif
            return acsi_status();
        }
        return fdc_register_read();
    case 0xFF8607:
        /* DMA status: bit 0 no error, bit 1 sector count non-zero */
        dma_catch_up();
        return 0x01 | (fdc.sector_count ? 0x02 : 0);
    case 0xFF8609: return dma_address_now() >> 16;
    case 0xFF860B: return dma_address_now() >> 8;
    case 0xFF860D: return dma_address_now();
    case 0xFF8604:
    case 0xFF8606:
        return 0x00;
    }
    return 0xFF;
}

void fdc_write(uint32_t a, uint8_t v)
{
#ifdef ST_TT
    if (ST_030() && (a == 0xFF860E || a == 0xFF860F)) {
        s_density = a & 1 ? (uint16_t)((s_density & 0xFF00) | v) : (uint16_t)((s_density & 0x00FF) | (v << 8));
        if (st_debug_fdc) {
            ST_LOGI("FDC density $%04X, frame %u PC $%06X", s_density, (unsigned)st.frames,
                    (unsigned)(m68k_get_reg(NULL, M68K_REG_PPC) & 0xFFFFFF));
        }
        return;
    }
#endif
    switch (a) {
    case 0xFF8605:
        if (fdc.mode & MODE_SECTOR_COUNT) {
            fdc.sector_count = v;
            fdc.dma_bytes = 0;
        } else if (fdc.mode & MODE_HDC) {
#ifdef ST_TT
            if (ST_FALCON()) {
                falcon_scsi_write(fdc.mode & 7, v);
                break;
            }
#endif
            acsi_command_byte(v, !(fdc.mode & MODE_A0));    /* A0 low: a command's first byte */
        } else {
            fdc_register_write(v);
        }
        break;
    case 0xFF8606:
        if ((fdc.mode ^ (v << 8)) & MODE_WRITE) {
            fdc.sector_count = 0;   /* toggling the direction resets the DMA */
            fdc.dma_bytes = 0;
        }
        fdc.mode = (fdc.mode & 0x00FF) | (v << 8);
        break;
    case 0xFF8607:
        fdc.mode = (fdc.mode & 0xFF00) | v;
#ifdef ST_TT
        if (ST_FALCON()) {
            falcon_scsi_dma_mode();         /* (the Falcon's 5380 DMA may go now: tt_scsi.c) */
        }
#endif
        break;
    case 0xFF8609:
#ifdef ST_TT
        if (ST_030()) {
            /* (the 68030 machines' DMA reaches all of their ST-RAM: 10 and 14 MB) */
            fdc.dma_address = (fdc.dma_address & 0x00FFFF) | ((uint32_t)v << 16);
            break;
        }
#endif
        fdc.dma_address = (fdc.dma_address & 0x00FFFF) | ((v & 0x3F) << 16);
        break;
    case 0xFF860B:
        fdc.dma_address = (fdc.dma_address & 0xFF00FF) | (v << 8);
        break;
    case 0xFF860D:
        fdc.dma_address = (fdc.dma_address & 0xFFFF00) | (v & 0xFE);
        break;
    }
}

/* (P4OS) Its track buffer back: the app closes and may be unloaded */
void fdc_release(void)
{
    free(buffer);
    buffer = NULL;
}
