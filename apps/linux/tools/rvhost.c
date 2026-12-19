/*
 * P4OS - Linux: the machine on the Mac, without the simulator, to try the
 * core and measure it (as apps/dos/tools/xthost.c does for the PC).
 *
 *   cc -O2 -o rvhost tools/rvhost.c core/rv32_*.c     (tools/rvhost.sh)
 *   rvhost -k Image [-i initrd] [-d disk.img] [-m MB] [-a "bootargs"]
 *          [-w "text"] [-s "keys"] [-n Minstr] [-q]
 *
 * The console is this terminal (raw). -w ends the run when the guest
 * writes that text (a prompt) and prints how long it took and how many
 * instructions; -s types those keys after it (\n for Enter) and waits
 * again, as many times as there are ^-separated pieces. -w can be a list
 * too (^-separated): one text a step, the last one for the rest.
 * Every 5 s (with -v) a line with the instructions a second, as the app's
 * log has it. -l M runs it no faster than M million instructions a second
 * (the board's 7.5, say), so what waits on the clock shows as on the board.
 *
 * The network card is there, as in the app, with only ARP and DHCP
 * answered (the guest gets 10.0.2.15 and boots without waiting for it):
 * nothing goes out.
 */
#include "../core/rv32.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

static FILE *s_disk;
static struct rv32 *s_m;

/* keys to the virtio console when Linux has it open, else to the UART */
static size_t keys_in(rv32_t *m, const uint8_t *d, size_t n)
{
    if (rv32_con_ready(m)) return rv32_con_in(m, d, n);
    return rv32_uart_in(m, d, n);
}
static const char *s_waits;
static char s_wait[128];
static char s_tail[256];
static int s_hits;
static bool s_quiet, s_raw;
static struct termios s_tio;

static uint64_t now_us(void *u)
{
    (void)u;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

static uint32_t unix_time(void *u)
{
    (void)u;
    return (uint32_t)time(NULL);
}

static bool disk_read(void *u, uint32_t lba, void *buf, uint32_t n)
{
    (void)u;
    if (fseeko(s_disk, (off_t)lba * 512, SEEK_SET)) return false;
    return fread(buf, 512, n, s_disk) == n;
}

static bool disk_write(void *u, uint32_t lba, const void *buf, uint32_t n)
{
    (void)u;
    if (!n) return fflush(s_disk) == 0;
    if (fseeko(s_disk, (off_t)lba * 512, SEEK_SET)) return false;
    return fwrite(buf, 512, n, s_disk) == n;
}

static void uart_out(void *u, const uint8_t *d, size_t n)
{
    (void)u;
    if (!s_quiet) {
        fwrite(d, 1, n, stdout);
        fflush(stdout);
    }
    for (size_t i = 0; i < n; i++) {
        size_t l = strlen(s_tail);
        if (l + 1 >= sizeof s_tail) {
            memmove(s_tail, s_tail + 128, l - 128 + 1);
            l -= 128;
        }
        s_tail[l] = (char)d[i];
        s_tail[l + 1] = 0;
        /* the terminal's answer to where the cursor is (resize asks it),
         * as the app's terminal gives it: a screen of 40 x 80 */
        size_t tl = strlen(s_tail);
        if (tl >= 4 && !memcmp(s_tail + tl - 4, "\x1b[6n", 4) && s_m) {
            static const char ans[] = "\x1b[40;80R";
            keys_in(s_m, (const uint8_t *)ans, sizeof ans - 1);
        }
        if (s_wait[0] && strstr(s_tail, s_wait)) {
            s_hits++;
            s_tail[0] = 0;
        }
    }
}

/* ---- the network: ARP and DHCP only ---- */

static uint8_t s_reply[600];

static size_t s_reply_n;

static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static uint16_t ck(const uint8_t *p, size_t n, uint32_t s)
{
    for (size_t i = 0; i + 1 < n; i += 2) s += (uint32_t)(p[i] << 8 | p[i + 1]);
    if (n & 1) s += (uint32_t)p[n - 1] << 8;
    while (s >> 16) s = (s & 0xFFFF) + (s >> 16);
    return (uint16_t)~s;
}

static void net_tx(void *u, const uint8_t *f, size_t n)
{
    (void)u;
    static const uint8_t gw[6] = { 0x52, 0x55, 0x0A, 0x00, 0x02, 0x02 };
    uint8_t *o = s_reply;
    if (n >= 42 && f[12] == 0x08 && f[13] == 0x06 && f[21] == 1 && f[38] == 10 && f[41] != 15) {
        memcpy(o, f + 6, 6);
        memcpy(o + 6, gw, 6);
        memcpy(o + 12, f + 12, 8);
        o[21] = 2;
        memcpy(o + 22, gw, 6);
        memcpy(o + 28, f + 38, 4);
        memcpy(o + 32, f + 22, 10);
        s_reply_n = 42;
        return;
    }
    if (n < 282 || f[12] != 0x08 || f[13] != 0 || f[23] != 17 || f[36] != 0 || f[37] != 67) return;
    const uint8_t *b = f + 42;
    int type = 0;
    for (size_t i = 240; i + 2 < n - 42 && b[i] != 255; i += b[i] ? 2 + b[i + 1] : 1)
        if (b[i] == 53) type = b[i + 2];
    if (type != 1 && type != 3) return;
    memset(o, 0, sizeof s_reply);
    memcpy(o, f + 6, 6);
    memcpy(o + 6, gw, 6);
    o[12] = 0x08;
    uint8_t *ip = o + 14, *udp = ip + 20, *r = udp + 8;
    r[0] = 2; r[1] = 1; r[2] = 6;
    memcpy(r + 4, b + 4, 4);
    r[16] = 10; r[18] = 2; r[19] = 15;
    memcpy(r + 28, b + 28, 16);
    r[236] = 0x63; r[237] = 0x82; r[238] = 0x53; r[239] = 0x63;
    uint8_t *p = r + 240;
    *p++ = 53; *p++ = 1; *p++ = type == 1 ? 2 : 5;
    *p++ = 54; *p++ = 4; *p++ = 10; *p++ = 0; *p++ = 2; *p++ = 2;
    *p++ = 51; *p++ = 4; *p++ = 0; *p++ = 1; *p++ = 0x51; *p++ = 0x80;
    *p++ = 1; *p++ = 4; *p++ = 255; *p++ = 255; *p++ = 255; *p++ = 0;
    *p++ = 3; *p++ = 4; *p++ = 10; *p++ = 0; *p++ = 2; *p++ = 2;
    *p++ = 255;
    uint16_t rn = (uint16_t)(p - r);
    ip[0] = 0x45; put16(ip + 2, (uint16_t)(28 + rn)); ip[8] = 64; ip[9] = 17;
    ip[12] = 10; ip[15] = 2; ip[16] = 10; ip[19] = 15; ip[14] = 2;
    put16(ip + 10, ck(ip, 20, 0));
    put16(udp, 67); put16(udp + 2, 68); put16(udp + 4, (uint16_t)(8 + rn));
    s_reply_n = (size_t)(42 + rn);
}

static void raw_off(void)
{
    if (s_raw) tcsetattr(0, TCSANOW, &s_tio);
}

static uint8_t *load(const char *path, uint32_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "rvhost: %s: %s\n", path, strerror(errno));
        exit(1);
    }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc((size_t)n);
    if (!b || fread(b, 1, (size_t)n, f) != (size_t)n) exit(1);
    fclose(f);
    *len = (uint32_t)n;
    return b;
}

int main(int argc, char **argv)
{
    const char *kernel = NULL, *initrd = NULL, *disk = NULL;
    const char *args = "earlycon console=ttyS0 root=/dev/vda rw";
    const char *keys = NULL;
    uint32_t mb = 64;
    double max_m = 0, limit_m = 0;
    bool verbose = false;
    int o;
    while ((o = getopt(argc, argv, "k:i:d:m:a:w:s:n:l:qv")) != -1) {
        switch (o) {
        case 'k': kernel = optarg; break;
        case 'i': initrd = optarg; break;
        case 'd': disk = optarg; break;
        case 'm': mb = (uint32_t)atoi(optarg); break;
        case 'a': args = optarg; break;
        case 'w': s_waits = optarg; break;
        case 's': keys = optarg; break;
        case 'n': max_m = atof(optarg); break;
        case 'l': limit_m = atof(optarg); break;
        case 'q': s_quiet = true; break;
        case 'v': verbose = true; break;
        default:
            fprintf(stderr, "usage: rvhost -k Image [-i initrd] [-d disk] [-m MB] [-a args] [-w text] [-s keys] [-n Minstr] [-q] [-v]\n");
            return 2;
        }
    }
    if (!kernel) return 2;

    uint32_t ram_size = mb << 20;
    uint8_t *ram = calloc(1, ram_size);
    /* the RAM as the app has it, in 1 MB pieces: here one after another
     * but taken in the opposite order, so a piece's end is never the next
     * one's start (the board's are wherever PSRAM had room) */
    static uint8_t *chunks[RV_CHUNKS_MAX];
    if (!ram || mb > RV_CHUNKS_MAX) return 1;
    for (uint32_t i = 0; i < mb; i++) chunks[i] = ram + (size_t)(mb - 1 - i) * RV_CHUNK;
    uint32_t klen, ilen = 0, iat = 0;
    uint8_t *k = load(kernel, &klen);
    if (klen > ram_size / 2) {
        fprintf(stderr, "rvhost: the kernel does not fit\n");
        return 1;
    }
    static rv32_t m;
    rv32_host_t host = { disk_read, disk_write, uart_out, net_tx, now_us, unix_time, NULL };
    rv32_init(&m, chunks, ram_size, &host, RV32_FDT_AT(ram_size));
    rv32_ram_write(&m, 0, k, klen);
    free(k);
    if (initrd) {
        uint8_t *in = load(initrd, &ilen);
        iat = (ram_size - RV32_FDT_CAP - ilen) & ~0xFFFu;
        rv32_ram_write(&m, iat, in, ilen);
        free(in);
    }
    bool with_disk = false;
    if (disk) {
        s_disk = fopen(disk, "r+b");
        if (!s_disk) {
            fprintf(stderr, "rvhost: %s: %s\n", disk, strerror(errno));
            return 1;
        }
        with_disk = true;
    }
    static uint8_t fdt[RV32_FDT_CAP];
    uint8_t seed[64];
    arc4random_buf(seed, sizeof seed);
    uint32_t fdt_n = rv32_fdt_make(fdt, ram_size, args, iat, ilen, true, seed, sizeof seed);
    if (!fdt_n) return 1;
    rv32_ram_write(&m, RV32_FDT_AT(ram_size), fdt, fdt_n);

    m.net.up = 1;
    m.con.up = 1;
    rv32_con_size(&m, 80, 40);              /* what resize's answer says too */
    s_m = &m;
    if (with_disk) {
        struct stat st;
        fstat(fileno(s_disk), &st);
        rv32_blk_set(&m, (uint32_t)(st.st_size / 512), false);
    }

    const char *wp = s_waits;
    if (wp) {
        const char *bar = strchr(wp, '^');
        size_t len = bar ? (size_t)(bar - wp) : strlen(wp);
        if (len >= sizeof s_wait) len = sizeof s_wait - 1;
        memcpy(s_wait, wp, len);
        s_wait[len] = 0;
        wp = bar ? bar + 1 : NULL;
    }
    if (isatty(0) && !s_waits) {
        tcgetattr(0, &s_tio);
        struct termios t = s_tio;
        t.c_lflag &= ~(ICANON | ECHO | ISIG);
        t.c_iflag &= ~(ICRNL);
        tcsetattr(0, TCSANOW, &t);
        s_raw = true;
        atexit(raw_off);
    }

    uint64_t t0 = now_us(NULL), tlast = t0, ilast = 0, idle_us = 0, idle_last = 0;
    int step = 0;
    char keybuf[256];
    const char *kp = keys;
    for (;;) {
        if (limit_m > 0) {
            /* not ahead of the board: the instructions so far at limit_m a
             * second, against the clock (the idle time counted too) */
            static uint64_t lim0, ins0;
            if (!lim0) lim0 = now_us(NULL);
            uint64_t due = lim0 + (uint64_t)((double)(m.instret - ins0) / limit_m);
            uint64_t t = now_us(NULL);
            if (due > t + 1000) usleep((useconds_t)(due - t));
            if (t > due + 100000) {                 /* it waited (WFI): start again from here */
                lim0 = t;
                ins0 = m.instret;
            }
        }
        int r = rv32_run(&m, 4096);
        rv32_service(&m);
        if (s_reply_n && rv32_net_rx(&m, s_reply, s_reply_n)) s_reply_n = 0;
        if (r == RV_RUN_STOP || r == RV_RUN_HALT) break;
        if (r == RV_RUN_WFI && !rv32_irq_pending(&m)) {
            uint32_t w = rv32_timer_wait_us(&m);
            if (w > 10000) w = 10000;
            uint64_t a = now_us(NULL);
            struct pollfd p = { 0, POLLIN, 0 };
            if (w) poll(&p, s_raw ? 1 : 0, (int)((w + 999) / 1000));
            idle_us += now_us(NULL) - a;
        }
        if (s_raw) {
            struct pollfd p = { 0, POLLIN, 0 };
            if (poll(&p, 1, 0) > 0) {
                uint8_t c[64];
                ssize_t n = read(0, c, sizeof c);
                for (ssize_t i = 0; i < n; i++) {
                    if (c[i] == 0x1D) exit(0);              /* Ctrl-] */
                    if (c[i] == '\r') c[i] = '\r';
                }
                if (n > 0) keys_in(&m, c, (size_t)n);
            }
        }
        if (s_wait[0] && s_hits > step) {
            uint64_t t = now_us(NULL);
            fprintf(stderr, "\n[rvhost] '%s' #%d after %.3f s, %.1f M instructions, %.1f M/s (busy), idle %.2f s\n",
                    s_wait, s_hits, (t - t0) / 1e6, m.instret / 1e6,
                    m.instret / ((double)(t - t0 - idle_us) + 1), idle_us / 1e6);
            step = s_hits;
            if (!kp || !*kp) break;
            const char *bar = strchr(kp, '^');
            size_t len = bar ? (size_t)(bar - kp) : strlen(kp);
            size_t n = 0;
            for (size_t i = 0; i < len && n < sizeof keybuf; i++) {
                if (kp[i] == '\\' && i + 1 < len && kp[i + 1] == 'n') {
                    keybuf[n++] = '\r';
                    i++;
                } else keybuf[n++] = kp[i];
            }
            keys_in(&m, (const uint8_t *)keybuf, n);
            kp = bar ? bar + 1 : kp + len;
            if (wp) {
                const char *b2 = strchr(wp, '^');
                size_t l2 = b2 ? (size_t)(b2 - wp) : strlen(wp);
                if (l2 >= sizeof s_wait) l2 = sizeof s_wait - 1;
                memcpy(s_wait, wp, l2);
                s_wait[l2] = 0;
                wp = b2 ? b2 + 1 : NULL;
            }
            t0 = t;
            m.instret = 0;
            idle_us = 0;
        }
        if (max_m > 0 && m.instret >= max_m * 1e6) break;
        uint64_t t = now_us(NULL);
        if (verbose && t - tlast >= 5000000) {
            double busy = (double)(t - tlast - (idle_us - idle_last));
            fprintf(stderr, "\n[rvhost] %.2f M instructions/s busy, %.0f%% busy, traps %u, irqs %u, tlb misses %u, mmio %u\n",
                    (m.instret - ilast) / busy, 100.0 * busy / (t - tlast), m.n_traps, m.n_irqs,
                    m.n_tlbmiss, m.n_mmio);
            tlast = t;
            ilast = m.instret;
            idle_last = idle_us;
        }
    }
    uint64_t t = now_us(NULL);
    fprintf(stderr, "\n[rvhost] end: %.1f M instructions in %.3f s (%.1f M/s busy), pc %08x, traps %u, irqs %u, tlb misses %u\n",
            m.instret / 1e6, (t - t0) / 1e6, m.instret / ((double)(t - t0 - idle_us) + 1), m.pc,
            m.n_traps, m.n_irqs, m.n_tlbmiss);
    return 0;
}
