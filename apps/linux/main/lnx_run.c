/*
 * P4OS - Linux: the machine, running in the worker.
 *
 * The worker (core 0, beside Wi-Fi; LVGL is on core 1) loads the kernel
 * into the machine's RAM (PSRAM, as much as the settings say or as there
 * is room for), makes the device tree, opens the disk and runs the hart in
 * slices of instructions. Between slices: the console's bytes in and out,
 * the timer, the devices' interrupts. When Linux has nothing to do it
 * waits for an interrupt (WFI) and the worker sleeps until the timer is
 * due or a key comes: an idle Linux leaves the core alone.
 *
 * Nothing here touches LVGL. The screen talks to this file through two
 * rings (keys in, the console's bytes out) and a few volatile fields.
 *
 * Where it was: on closing, the machine (the hart, the devices: rv32_t) and
 * its RAM go to the system's folder as state.bin, the RAM's pages that are
 * all zero left out. The next time it opens from there and the file is
 * deleted (the disk goes on from where it was, so an old snapshot would
 * no longer match it). The guest's clock stops while it is on the card.
 *
 * Every 5 s a line in the log: instructions a second, the core's load and
 * how far the boot is. Until the prompt the kernel's own lines go to the
 * log too.
 */

#include "aos_hal.h"
#include "aos_i18n.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "lnx.h"
#include "../core/rv32.h"
#include "lnx_net.h"

#define STACK_BYTES  (12 * 1024)        /* PSRAM */
#define INQ          2048
#define OUTQ         (64 * 1024)
#define SLICE        20000              /* instructions between looks around */
#define STATS_MS     5000
#define YIELD_MS     50                 /* a guest that never halts still leaves core 0 a tick this often:
                                     * mDNS, MQTT and other apps' notices run there at a lower priority */
/* How long leaving waits for the machine to be saved: 7 MB took 3 s on the
 * board, and the wait of aos_hal_worker_stop() with it (a crash, 2026-12-24).
 * Under the 30 s of a hung screen (aos_hal's watchdog). */
#define QUIT_WAIT_MS 25000
#define LOG_LINES    400                /* the kernel's lines to the log */
#define RAM_MIN_MB   8
#define RAM_MAX_MB   48
#define RAM_AUTO_MAX 16                 /* "automatic" takes no more than this */
#define RAM_SPARE_KB 3072               /* left to the rest when it is "automatic" */

#define SNAP_MAGIC   "P4LXSNP1"
#define HIST         (16 * 1024)        /* the console's last bytes, kept with a snapshot */

typedef struct {
    char     magic[8];
    uint32_t snap_bytes;                /* sizeof the saved part of rv32_t */
    uint32_t ram_size;
    uint32_t disk_sectors;
    uint32_t pages;                     /* written after the bitmap */
    uint32_t hist;                      /* the console's bytes, after the pages */
    uint32_t reserved[3];
} snap_hdr_t;

static struct {
    lnx_sys_t sys;
    lnx_cfg_t cfg;
    bool     resume;
    volatile lnx_run_state_t state;
    char     err[160];

    rv32_t    *m;
    uint8_t *chunk[RV_CHUNKS_MAX];      /* the guest's RAM, 1 MB pieces in PSRAM */
    uint32_t ram_size;
    int      disk;                      /* a file descriptor, -1 none */
    uint32_t disk_sectors;
    bool     disk_ro;
    uint32_t disk_pos;                  /* the file's position, in sectors (UINT32_MAX unknown) */
    uint32_t st_disk_us, st_rd_kb, st_wr_kb, st_reqs, st_seeks;     /* for the 5 s line */

    volatile uint32_t want_size;        /* the terminal's cols << 16 | rows, from the screen */
    uint32_t have_size;                 /* what the machine was told */
    uint8_t  inq[INQ];
    volatile uint32_t in_h, in_t;
    uint8_t *outq;
    volatile uint32_t out_h, out_t;
    uint8_t *hist;                      /* a ring of the console's last HIST bytes */
    uint32_t hist_n;                    /* bytes ever written to it */

    volatile bool paused, reset_req, finish_req, finish_save;

    volatile float mips, load;
    volatile uint32_t boot_ms, user_ms, prompt_ms;
    volatile uint8_t progress;
    bool     resumed;
    uint64_t t_on;
    char     tail[8];
    char     line[160];
    int      line_n, lines_logged;
} R;

/* ---- what the machine asks of the board ---- */

static uint64_t h_now_us(void *u)
{
    (void)u;
    return aos_hal_uptime_us();
}

static uint32_t h_unix(void *u)
{
    (void)u;
    return aos_hal_time_is_valid() ? (uint32_t)time(NULL) : 0;
}

/* The disk's file is on FAT: a seek backwards walks its chain of clusters
 * from the start, so a request that follows the last one does not seek.
 * Each request's time goes to the log (the 5 s line's "disk"). */
static bool disk_seek(uint32_t lba)
{
    if (R.disk_pos == lba) return true;
    R.disk_pos = UINT32_MAX;
    if (lseek(R.disk, (off_t)lba * 512, SEEK_SET) < 0) return false;
    R.disk_pos = lba;
    R.st_seeks++;
    return true;
}

static bool h_disk_read(void *u, uint32_t lba, void *buf, uint32_t n)
{
    (void)u;
    if (R.disk < 0) return false;
    uint64_t t = aos_hal_uptime_us();
    bool ok = disk_seek(lba) && read(R.disk, buf, (size_t)n * 512) == (ssize_t)n * 512;
    R.disk_pos = ok ? lba + n : UINT32_MAX;
    R.st_disk_us += (uint32_t)(aos_hal_uptime_us() - t);
    R.st_rd_kb += n / 2;
    R.st_reqs++;
    return ok;
}

static bool h_disk_write(void *u, uint32_t lba, const void *buf, uint32_t n)
{
    (void)u;
    if (R.disk < 0) return false;
    uint64_t t = aos_hal_uptime_us();
    bool ok;
    if (!n) ok = fsync(R.disk) == 0;            /* a flush */
    else {
        ok = disk_seek(lba) && write(R.disk, buf, (size_t)n * 512) == (ssize_t)n * 512;
        R.disk_pos = ok ? lba + n : UINT32_MAX;
        R.st_wr_kb += n / 2;
    }
    R.st_disk_us += (uint32_t)(aos_hal_uptime_us() - t);
    R.st_reqs++;
    return ok;
}

static void log_byte(uint8_t c)
{
    if (R.lines_logged >= LOG_LINES || R.prompt_ms) return;
    if (c == '\n' || R.line_n >= (int)sizeof R.line - 1) {
        R.line[R.line_n] = 0;
        if (R.line_n) aos_hal_log(LX_TAG, "| %s", R.line);
        R.line_n = 0;
        R.lines_logged++;
        return;
    }
    if (c >= 0x20 && c < 0x7F) R.line[R.line_n++] = (char)c;
}

static void h_uart_out(void *u, const uint8_t *d, size_t n)
{
    (void)u;
    for (size_t i = 0; i < n; i++) {
        /* the screen is behind: wait for it (a few ms; the guest's clock
         * goes on, as a real serial line's would) */
        for (int tries = 0; R.out_h - R.out_t >= OUTQ && tries < 200; tries++) {
            if (aos_hal_worker_should_stop() || R.finish_req) return;   /* leaving: nobody reads it */
            aos_hal_worker_sleep(1);
        }
        if (R.out_h - R.out_t >= OUTQ) return;
        R.outq[R.out_h % OUTQ] = d[i];
        __atomic_store_n(&R.out_h, R.out_h + 1, __ATOMIC_RELEASE);
        if (R.hist) R.hist[R.hist_n++ % HIST] = d[i];
        log_byte(d[i]);
        /* the prompt, once in user mode: "# " (root), "$ " or "login: " */
        memmove(R.tail, R.tail + 1, sizeof R.tail - 1);
        R.tail[sizeof R.tail - 1] = (char)d[i];
        const char *t = R.tail + sizeof R.tail;
        if (!R.prompt_ms && R.user_ms && t[-1] == ' ' &&
            (t[-2] == '#' || t[-2] == '$' || !memcmp(t - 7, "login: ", 7))) {
            R.prompt_ms = (uint32_t)((aos_hal_uptime_us() - R.t_on) / 1000);
            aos_hal_log(LX_TAG, "the prompt after %u.%u s", (unsigned)(R.prompt_ms / 1000),
                        (unsigned)(R.prompt_ms % 1000 / 100));
        }
    }
}

static rv32_host_t s_host = {
    .disk_read = h_disk_read,
    .disk_write = h_disk_write,
    .uart_out = h_uart_out,
    .now_us = h_now_us,
    .unix_time = h_unix,
};

/* ---- power ---- */

/* How much RAM to ask for: the setting, or (automatic) what PSRAM has
 * free less RAM_SPARE_KB, in whole MB, RAM_AUTO_MAX at most. Free in all,
 * not in one block: the RAM is taken a MB at a time. */
static uint32_t ram_wanted_mb(void)
{
    if (R.cfg.ram_mb) return R.cfg.ram_mb;
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    uint32_t mb = hp > RAM_SPARE_KB * 1024u ? (hp - RAM_SPARE_KB * 1024u) >> 20 : 0;
    if (mb > RAM_AUTO_MAX) mb = RAM_AUTO_MAX;
    if (mb < RAM_MIN_MB) mb = RAM_MIN_MB;
    return mb;
}

static void ram_free(void)
{
    for (int i = 0; i < RV_CHUNKS_MAX; i++) {
        free(R.chunk[i]);
        R.chunk[i] = NULL;
    }
    R.ram_size = 0;
}

/* mb MB in 1 MB pieces, each zeroed; fewer if PSRAM runs out first, but
 * not under RAM_MIN_MB (false then) */
static bool ram_alloc(uint32_t mb)
{
    ram_free();
    if (mb > RV_CHUNKS_MAX) mb = RV_CHUNKS_MAX;
    uint32_t got = 0;
    while (got < mb) {
        uint8_t *c = lnx_psram_raw(RV_CHUNK);
        if (!c) break;
        memset(c, 0, RV_CHUNK);
        R.chunk[got++] = c;
    }
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log(LX_TAG, "memory: %u MB of %u asked for, in 1 MB pieces (PSRAM left %u KB)", (unsigned)got,
                (unsigned)mb, (unsigned)(hp / 1024));
    if (got < RAM_MIN_MB) {
        ram_free();
        return false;
    }
    R.ram_size = got << RV_CHUNK_SHIFT;
    return true;
}

static void ram_zero(void)
{
    for (uint32_t i = 0; i < R.ram_size >> RV_CHUNK_SHIFT; i++) memset(R.chunk[i], 0, RV_CHUNK);
}

/* a page of the guest's RAM */
static uint8_t *ram_page(uint32_t pa)
{
    return R.chunk[pa >> RV_CHUNK_SHIFT] + (pa & (RV_CHUNK - 1));
}

static void set_err(const char *e)
{
    lnx_copy(R.err, sizeof R.err, e);
}

static bool open_disk(void)
{
    char p[LX_PATH_MAX];
    lnx_sys_disk(&R.sys, p, sizeof p);
    R.disk_sectors = 0;
    if (!p[0]) return true;                     /* a kernel alone: fine */
    R.disk = open(p, O_RDWR);
    bool ro = false;
    if (R.disk < 0) {
        R.disk = open(p, O_RDONLY);
        ro = true;
    }
    if (R.disk < 0) {
        set_err(_("No se pudo abrir el disco"));
        return false;
    }
    struct stat st;
    R.disk_sectors = fstat(R.disk, &st) == 0 && st.st_size > 0 ? (uint32_t)(st.st_size / 512) : 0;
    R.disk_ro = ro;
    R.disk_pos = 0;
    aos_hal_log(LX_TAG, "disk %s: %u MB%s", p, (unsigned)(R.disk_sectors / 2048), ro ? ", read only" : "");
    return true;
}

static void close_disk(void)
{
    if (R.disk >= 0) {
        fsync(R.disk);
        close(R.disk);
    }
    R.disk = -1;
}

static void free_machine(void)
{
    lnx_net_stop();
    close_disk();
    ram_free();
    free(R.m);
    R.m = NULL;
}

/* the kernel into RAM, the device tree, the hart */
static bool cold_boot(void)
{
    char p[LX_PATH_MAX];
    lnx_sys_path(&R.sys, "Image", p, sizeof p);
    int fd = open(p, O_RDONLY);
    if (fd < 0) {
        set_err(_("No está el kernel (Image)"));
        return false;
    }
    struct stat kst;
    long klen = fstat(fd, &kst) == 0 ? (long)kst.st_size : 0;
    if (!R.ram_size) {
        close(fd);
        set_err(_("Falta memoria"));
        return false;
    }
    if (klen <= 64 || (uint32_t)klen + (3u << 20) > R.ram_size) {
        close(fd);
        set_err(_("El kernel no entra en la memoria"));
        return false;
    }
    ram_zero();
    rv32_init(R.m, R.chunk, R.ram_size, &s_host, RV32_FDT_AT(R.ram_size));
    /* straight into the RAM's pieces, 256 KB a read: no copy, few calls */
    uint64_t t0 = aos_hal_uptime_us();
    size_t got = 0;
    while (got < (size_t)klen) {
        size_t want = (size_t)klen - got;
        size_t room = RV_CHUNK - (got & (RV_CHUNK - 1));
        if (want > room) want = room;
        if (want > 256 * 1024) want = 256 * 1024;
        ssize_t k = read(fd, rv32_page(R.m, (uint32_t)got), want);
        if (k <= 0) break;
        got += (size_t)k;
        R.progress = (uint8_t)(got * 100 / (size_t)klen);
    }
    close(fd);
    aos_hal_log(LX_TAG, "the kernel read in %u ms", (unsigned)((aos_hal_uptime_us() - t0) / 1000));
    if (got != (size_t)klen) {
        set_err(_("No se pudo leer el kernel"));
        return false;
    }

    char args[256] = "earlycon console=ttyS0 root=/dev/vda rw rootwait";
    lnx_sys_path(&R.sys, "cmdline.txt", p, sizeof p);
    FILE *f = fopen(p, "r");
    if (f) {
        char t[256];
        if (fgets(t, sizeof t, f)) {
            t[strcspn(t, "\r\n")] = 0;
            if (t[0]) lnx_copy(args, sizeof args, t);
        }
        fclose(f);
    }
    uint8_t *fdt = lnx_psram(RV32_FDT_CAP);
    uint8_t seed[64];
    aos_hal_random(seed, sizeof seed);
    uint32_t fdt_n = fdt ? rv32_fdt_make(fdt, R.ram_size, args, 0, 0, true, seed, sizeof seed) : 0;
    if (fdt_n) rv32_ram_write(R.m, RV32_FDT_AT(R.ram_size), fdt, fdt_n);
    free(fdt);
    if (!fdt_n) {
        set_err(_("No se pudo armar el árbol de dispositivos"));
        return false;
    }
    rv32_blk_set(R.m, R.disk_sectors, R.disk_ro);
    R.m->net.up = s_host.net_tx != NULL;
    R.m->con.up = 1;
    R.have_size = 0;                            /* the size again, to the new machine */
    aos_hal_log(LX_TAG, "on: %s, kernel %u KB, %u MB of RAM, \"%s\"", R.sys.dir, (unsigned)(klen / 1024),
                (unsigned)(R.ram_size >> 20), args);
    return true;
}

/* ---- where it was ---- */

static void snap_path(char *out, size_t n, bool tmp)
{
    lnx_sys_path(&R.sys, tmp ? "state.tmp" : "state.bin", out, n);
}

static bool page_zero(const uint8_t *p)
{
    const uint32_t *w = (const uint32_t *)p;
    for (int i = 0; i < 1024; i += 4)
        if (w[i] | w[i + 1] | w[i + 2] | w[i + 3]) return false;
    return true;
}

static bool snap_save(void)
{
    rv32_t *m = R.m;
    char tmp[LX_PATH_MAX], fin[LX_PATH_MAX];
    snap_path(tmp, sizeof tmp, true);
    snap_path(fin, sizeof fin, false);
    uint64_t t0 = aos_hal_uptime_us();
    rv32_clock_hold(m, true);
    if (R.disk >= 0) fsync(R.disk);
    uint32_t npages = R.ram_size >> 12;
    uint8_t *bits = lnx_psram((npages + 7) / 8);
    if (!bits) return false;
    uint32_t used = 0;
    for (uint32_t i = 0; i < npages; i++)
        if (!page_zero(ram_page(i << 12))) {
            bits[i >> 3] |= (uint8_t)(1u << (i & 7));
            used++;
        }
    FILE *f = fopen(tmp, "wb");
    bool ok = f != NULL;
    uint32_t hn = R.hist ? (R.hist_n < HIST ? R.hist_n : HIST) : 0;
    if (ok) {
        snap_hdr_t h;
        memset(&h, 0, sizeof h);
        memcpy(h.magic, SNAP_MAGIC, 8);
        h.snap_bytes = (uint32_t)RV_SNAP_BYTES;
        h.ram_size = R.ram_size;
        h.disk_sectors = R.disk_sectors;
        h.pages = used;
        h.hist = hn;
        ok = fwrite(&h, sizeof h, 1, f) == 1 && fwrite(m, RV_SNAP_BYTES, 1, f) == 1 &&
             fwrite(bits, (npages + 7) / 8, 1, f) == 1;
        uint32_t done = 0;
        for (uint32_t i = 0; ok && i < npages; i++) {
            if (!(bits[i >> 3] & (1u << (i & 7)))) continue;
            ok = fwrite(ram_page(i << 12), 4096, 1, f) == 1;
            R.progress = (uint8_t)(++done * 100 / (used ? used : 1));
        }
        /* the console's last bytes, oldest first */
        for (uint32_t k = 0; ok && k < hn; k++) ok = fputc(R.hist[(R.hist_n - hn + k) % HIST], f) != EOF;
        if (fclose(f)) ok = false;
    }
    free(bits);
    if (ok) {
        remove(fin);
        ok = rename(tmp, fin) == 0;
    }
    if (!ok) remove(tmp);
    aos_hal_log(LX_TAG, "%s: %u of %u pages, %u ms", ok ? "saved" : "save failed", (unsigned)used,
                (unsigned)npages, (unsigned)((aos_hal_uptime_us() - t0) / 1000));
    return ok;
}

/* the snapshot back: false (and nothing changed on the card) if there is
 * none or it does not fit this machine */
static bool snap_load(void)
{
    char fin[LX_PATH_MAX];
    snap_path(fin, sizeof fin, false);
    FILE *f = fopen(fin, "rb");
    if (!f) return false;
    snap_hdr_t h;
    bool ok = fread(&h, sizeof h, 1, f) == 1 && !memcmp(h.magic, SNAP_MAGIC, 8) &&
              h.snap_bytes == (uint32_t)RV_SNAP_BYTES && h.disk_sectors == R.disk_sectors &&
              h.ram_size >= (RAM_MIN_MB << 20) && h.ram_size <= (RAM_MAX_MB << 20);
    if (!ok) {
        fclose(f);
        aos_hal_log(LX_TAG, "state.bin does not fit this machine: a cold boot");
        remove(fin);
        return false;
    }
    if (h.ram_size != R.ram_size) {
        /* the snapshot's own size; if PSRAM has not as much, a cold boot
         * with what the settings say (the snapshot stays for later) */
        ram_alloc(h.ram_size >> RV_CHUNK_SHIFT);
        if (R.ram_size != h.ram_size) {
            fclose(f);
            aos_hal_log(LX_TAG, "not enough memory for state.bin's %u MB: a cold boot", (unsigned)(h.ram_size >> 20));
            ram_alloc(ram_wanted_mb());
            return false;
        }
    }
    ram_zero();
    uint32_t npages = R.ram_size >> 12;
    uint8_t *bits = lnx_psram((npages + 7) / 8);
    ok = bits && fread(R.m, RV_SNAP_BYTES, 1, f) == 1 && fread(bits, (npages + 7) / 8, 1, f) == 1;
    uint32_t done = 0;
    for (uint32_t i = 0; ok && i < npages; i++) {
        if (!(bits[i >> 3] & (1u << (i & 7)))) continue;
        ok = fread(ram_page(i << 12), 4096, 1, f) == 1;
        R.progress = (uint8_t)(++done * 100 / (h.pages ? h.pages : 1));
    }
    free(bits);
    /* the console as it was: through the terminal again */
    if (ok && h.hist && h.hist <= HIST && R.hist) {
        uint8_t *tmp = lnx_psram_raw(h.hist);
        if (tmp && fread(tmp, 1, h.hist, f) == h.hist) {
            R.hist_n = 0;
            for (uint32_t k = 0; k < h.hist; k++) {
                R.outq[R.out_h % OUTQ] = tmp[k];
                R.out_h++;
                R.hist[R.hist_n++ % HIST] = tmp[k];
            }
        }
        free(tmp);
    }
    fclose(f);
    if (!ok) {
        aos_hal_log(LX_TAG, "state.bin is short: a cold boot");
        remove(fin);
        return false;
    }
    rv32_resume(R.m, R.chunk, &s_host);
    R.have_size = 0;                            /* the screen may be another size now */
    remove(fin);
    aos_hal_log(LX_TAG, "back where it was: %u MB of RAM, %u pages", (unsigned)(R.ram_size >> 20),
                (unsigned)h.pages);
    return true;
}

static bool power_on(void)
{
    /* the RAM first, while the most is free */
    R.m = lnx_psram(sizeof(rv32_t));
    if (!R.m || !ram_alloc(ram_wanted_mb())) {
        set_err(_("Falta memoria"));
        return false;
    }
    if (!open_disk()) return false;
    s_host.net_tx = NULL;
    if (!lnx_net_start(&s_host)) aos_hal_log(LX_TAG, "net: no memory for it: Linux without a network");
    R.resumed = R.resume && snap_load();
    if (!R.resumed && !cold_boot()) return false;
    rv32_clock_hold(R.m, false);
    return true;
}

/* ---- the worker ---- */

/* the core's cycle counter (the board's, M mode); 0 elsewhere */
static inline uint32_t cycles(void)
{
#if defined(__riscv)
    uint32_t c;
    __asm__ volatile("csrr %0, mcycle" : "=r"(c));
    return c;
#else
    return 0;
#endif
}

/* The keys: to the virtio console once Linux has it open (the shell is
 * there, hvc0), to the UART before (the kernel's own console). And the
 * terminal's size, when the screen changed it. */
static void feed_input(rv32_t *m)
{
    uint32_t sz = R.want_size;
    if (sz != R.have_size) {
        R.have_size = sz;
        rv32_con_size(m, (int)(sz >> 16), (int)(sz & 0xFFFF));
    }
    if (rv32_con_ready(m)) {
        uint8_t buf[64];
        size_t n = 0;
        while (R.in_t + n != R.in_h && n < sizeof buf) {
            buf[n] = R.inq[(R.in_t + n) % INQ];
            n++;
        }
        size_t k = n ? rv32_con_in(m, buf, n) : 0;
        __atomic_store_n(&R.in_t, R.in_t + (uint32_t)k, __ATOMIC_RELEASE);
        return;
    }
    while (R.in_t != R.in_h) {
        if (!rv32_uart_in_space(m)) break;
        uint8_t c = R.inq[R.in_t % INQ];
        rv32_uart_in(m, &c, 1);
        __atomic_store_n(&R.in_t, R.in_t + 1, __ATOMIC_RELEASE);
    }
}

static void stats(uint32_t dt_ms, uint64_t instr, uint64_t busy_us, uint64_t loop_cycles)
{
    rv32_t *m = R.m;
    R.mips = (float)(uint32_t)instr / (dt_ms * 1000.0f);
    R.load = (float)(uint32_t)busy_us / (dt_ms * 10.0f);
    float busy_mips = busy_us ? (float)(uint32_t)instr / (float)(uint32_t)busy_us : 0;
    /* and without the time the disk took (inside the loop: a virtio request is read then) */
    uint32_t cpu_us = busy_us > R.st_disk_us ? (uint32_t)busy_us - R.st_disk_us : 0;
    float cpu_mips = cpu_us ? (float)(uint32_t)instr / (float)cpu_us : 0;
    char boot[96];
    uint32_t now = (uint32_t)((aos_hal_uptime_us() - R.t_on) / 1000);
    if (R.prompt_ms)
        snprintf(boot, sizeof boot, "prompt at %u.%u s (user mode at %u.%u s)", (unsigned)(R.prompt_ms / 1000),
                 (unsigned)(R.prompt_ms % 1000 / 100), (unsigned)(R.user_ms / 1000),
                 (unsigned)(R.user_ms % 1000 / 100));
    else if (R.user_ms)
        snprintf(boot, sizeof boot, "booting %u.%u s, user mode at %u.%u s", (unsigned)(now / 1000),
                 (unsigned)(now % 1000 / 100), (unsigned)(R.user_ms / 1000), (unsigned)(R.user_ms % 1000 / 100));
    else snprintf(boot, sizeof boot, "booting %u.%u s, the kernel", (unsigned)(now / 1000), (unsigned)(now % 1000 / 100));
    /* in 32 bits: 5 s of the core's cycles fit, and 64-bit divisions are
     * libgcc's, which the apps' table may not have */
    uint32_t cpi10 = instr ? (uint32_t)((float)(uint32_t)loop_cycles * 10.0f / (float)(uint32_t)instr) : 0;
    uint32_t nin = 0, nout = 0;
    lnx_net_stats(&nin, &nout);
    aos_hal_log(LX_TAG, "%.2f M instructions/s, cpu %.0f%% (%.2f M/s busy, %.2f M/s without the disk, %u.%u cycles an instruction in the loop), %s; "
                "traps %u, irqs %u, tlb misses %u, mmio %u, wfi %u, frames %u in %u out; "
                "disk %u ms (%u requests, %u seeks, %u KB read, %u KB written)",
                (double)R.mips, (double)R.load, (double)busy_mips, (double)cpu_mips, (unsigned)(cpi10 / 10), (unsigned)(cpi10 % 10),
                R.resumed ? "resumed" : boot, (unsigned)m->n_traps, (unsigned)m->n_irqs, (unsigned)m->n_tlbmiss,
                (unsigned)m->n_mmio, (unsigned)m->n_wfi, (unsigned)nin, (unsigned)nout,
                (unsigned)(R.st_disk_us / 1000), (unsigned)R.st_reqs, (unsigned)R.st_seeks,
                (unsigned)R.st_rd_kb, (unsigned)R.st_wr_kb);
    R.st_disk_us = R.st_rd_kb = R.st_wr_kb = R.st_reqs = R.st_seeks = 0;
    m->n_traps = m->n_irqs = m->n_tlbmiss = m->n_mmio = m->n_wfi = 0;
}

static void worker(void *arg)
{
    (void)arg;
    R.t_on = aos_hal_uptime_us();
    if (!power_on()) {
        aos_hal_log(LX_TAG, "power on failed: %s", R.err);
        free_machine();
        R.state = LX_RUN_ERROR;
        return;
    }
    aos_hal_log(LX_TAG, "ready in %u ms", (unsigned)((aos_hal_uptime_us() - R.t_on) / 1000));
    rv32_t *m = R.m;
    R.state = LX_RUN_RUNNING;
    uint32_t stats_ms = (uint32_t)aos_hal_uptime_ms(), last_yield = stats_ms;
    uint64_t ins0 = m->instret, busy_us = 0, loop_cyc = 0;
    bool held = false;

    while (!aos_hal_worker_should_stop() && !R.finish_req) {
        uint32_t now_ms = (uint32_t)aos_hal_uptime_ms();
        if (R.paused) {
            if (!held) rv32_clock_hold(m, true);
            held = true;
            aos_hal_worker_sleep(20);
            last_yield = now_ms;
            continue;
        }
        if (held) rv32_clock_hold(m, false);
        held = false;
        if (R.reset_req) {
            R.reset_req = false;
            R.user_ms = R.prompt_ms = 0;
            R.lines_logged = 0;
            R.resumed = false;
            R.t_on = aos_hal_uptime_us();
            if (!cold_boot()) {
                R.state = LX_RUN_ERROR;
                break;
            }
            ins0 = m->instret;
        }
        feed_input(m);
        lnx_net_poll(m);
        uint64_t t = aos_hal_uptime_us();
        uint32_t c0 = cycles();
        int r = rv32_run(m, SLICE);
        loop_cyc += cycles() - c0;
        rv32_service(m);
        busy_us += aos_hal_uptime_us() - t;
        if (!R.user_ms && m->priv == 0 && !R.resumed) {
            R.user_ms = (uint32_t)((aos_hal_uptime_us() - R.t_on) / 1000);
            aos_hal_log(LX_TAG, "user mode after %u.%u s, %u M instructions", (unsigned)(R.user_ms / 1000),
                        (unsigned)(R.user_ms % 1000 / 100), (unsigned)(m->instret / 1000000u));
        }
        if (r == RV_RUN_STOP || r == RV_RUN_HALT) {
            if (m->reboot) {
                m->stop = 0;
                m->reboot = 0;
                R.reset_req = true;
                continue;
            }
            aos_hal_log(LX_TAG, "Linux is off");
            R.state = LX_RUN_OFF;
            free_machine();
            return;
        }
        if (r == RV_RUN_WFI && !rv32_irq_pending(m) && R.in_t == R.in_h) {
            /* the timer's next tick, in whole milliseconds (the board's
             * sleep): one under a millisecond comes a little late rather
             * than the hart going round its WFI until then */
            uint32_t w = rv32_timer_wait_us(m);
            if (w >= 200) {
                uint32_t ms = (w + 999) / 1000;
                aos_hal_worker_sleep(ms > 10 ? 10 : ms);
                last_yield = now_ms;
            }
        }
        if (now_ms - last_yield >= YIELD_MS) {
            last_yield = now_ms;
            aos_hal_worker_sleep(1);            /* the others' turn */
        }
        if (now_ms - stats_ms >= STATS_MS) {
            stats(now_ms - stats_ms, m->instret - ins0, busy_us, loop_cyc);
            R.boot_ms = R.prompt_ms ? R.prompt_ms : (uint32_t)((aos_hal_uptime_us() - R.t_on) / 1000);
            stats_ms = now_ms;
            ins0 = m->instret;
            busy_us = 0;
            loop_cyc = 0;
        }
    }
    if (R.finish_save && R.m) {
        R.state = LX_RUN_SAVING;
        R.progress = 0;
        snap_save();
    }
    free_machine();
    R.state = LX_RUN_IDLE;
}

/* ---- from the screen ---- */

bool lnx_run_start(const lnx_sys_t *s, const lnx_cfg_t *c, bool resume)
{
    if (R.state == LX_RUN_LOADING || R.state == LX_RUN_RUNNING || R.state == LX_RUN_SAVING) return false;
    aos_hal_worker_stop();
    if (!R.outq) R.outq = lnx_psram(OUTQ);
    if (!R.hist) R.hist = lnx_psram(HIST);
    R.hist_n = 0;
    if (!R.outq || !R.hist) {
        set_err(_("Falta memoria"));
        R.state = LX_RUN_ERROR;
        return false;
    }
    R.sys = *s;
    R.cfg = *c;
    R.disk = -1;
    R.resume = resume;
    R.err[0] = 0;
    R.paused = R.reset_req = R.finish_req = R.finish_save = false;
    R.in_h = R.in_t = R.out_h = R.out_t = 0;
    R.mips = R.load = 0;
    R.boot_ms = R.user_ms = R.prompt_ms = 0;
    R.progress = 0;
    R.resumed = false;
    R.line_n = R.lines_logged = 0;
    memset(R.tail, 0, sizeof R.tail);
    R.state = LX_RUN_LOADING;
    if (!aos_hal_worker_start_on("linux", worker, NULL, STACK_BYTES, 0, 3)) {
        set_err(_("Otra app está usando el procesador"));
        R.state = LX_RUN_ERROR;
        return false;
    }
    return true;
}

/* asks the worker to end (saving first, if so) without waiting for it */
void lnx_run_finish(bool save)
{
    R.finish_save = save;
    R.finish_req = true;
    R.paused = false;
}

static bool at_work(void)
{
    return R.state == LX_RUN_LOADING || R.state == LX_RUN_RUNNING || R.state == LX_RUN_SAVING;
}

void lnx_run_stop(bool save)
{
    if (R.state == LX_RUN_RUNNING || R.state == LX_RUN_LOADING) {
        R.finish_save = save;
        R.finish_req = true;
        R.paused = false;
    }
    /* It ends by itself, also when it was already saving. The worker's own
     * stop gives up on it after 3 s, and what follows frees the machine it is
     * still writing. */
    for (int ms = 0; ms < QUIT_WAIT_MS && at_work(); ms += 10) aos_hal_sleep_ms(10);
    aos_hal_worker_stop();
    if (R.m) free_machine();
    if (R.state != LX_RUN_ERROR) R.state = LX_RUN_IDLE;
    free(R.outq);
    free(R.hist);
    R.outq = NULL;
    R.hist = NULL;
}

lnx_run_state_t lnx_run_state(void) { return R.state; }
const char *lnx_run_error(void) { return R.err; }
const char *lnx_run_system(void) { return R.sys.dir; }
void lnx_run_pause(bool paused) { R.paused = paused; }
void lnx_run_size(int cols, int rows) { R.want_size = (uint32_t)cols << 16 | (uint32_t)(rows & 0xFFFF); }
void lnx_run_reset(void) { R.reset_req = true; }

void lnx_run_status(lnx_status_t *st)
{
    memset(st, 0, sizeof *st);
    st->mips = R.mips;
    st->load = R.load;
    st->user_ms = R.user_ms;
    st->prompt_ms = R.prompt_ms;
    st->boot_ms = R.prompt_ms ? R.prompt_ms
                  : (R.state == LX_RUN_RUNNING ? (uint32_t)((aos_hal_uptime_us() - R.t_on) / 1000) : 0);
    st->ram_mb = R.ram_size >> 20;
    st->resumed = R.resumed;
    st->progress = R.progress;
}

void lnx_run_send(const void *d, size_t n)
{
    const uint8_t *p = d;
    for (size_t i = 0; i < n; i++) {
        if (R.in_h - R.in_t >= INQ) return;
        R.inq[R.in_h % INQ] = p[i];
        __atomic_store_n(&R.in_h, R.in_h + 1, __ATOMIC_RELEASE);
    }
}

size_t lnx_run_take(uint8_t *out, size_t cap)
{
    if (!R.outq) return 0;
    uint32_t h = __atomic_load_n(&R.out_h, __ATOMIC_ACQUIRE);
    size_t n = 0;
    while (R.out_t != h && n < cap) {
        out[n++] = R.outq[R.out_t % OUTQ];
        R.out_t++;
    }
    return n;
}
