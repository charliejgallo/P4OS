/*
 * P4OS - PC 386: the disks' files (port/p3c_plat.c) against a copy in
 * memory: reads and writes of all sizes, in order and at random, with the
 * gathered writes flushed at odd moments; then what is on the disk. And
 * the empty disks of the menu, that they are well formatted.
 *
 *   cc -O2 -w tools/test_files.c port/p3c_plat.c -o t && ./t <a scratch file>
 */
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "../port/p3c.h"
#include "../port/p3c_int.h"
typedef struct p3c_file p3c_file_t;
p3c_file_t *p3c_fopen(const char *, const char *);
int p3c_fclose(p3c_file_t *);
size_t p3c_fread(void *, size_t, size_t, p3c_file_t *);
size_t p3c_fwrite(const void *, size_t, size_t, p3c_file_t *);
int p3c_fseek(p3c_file_t *, int64_t, int);
int64_t p3c_ftell(p3c_file_t *);

void *p3c_hook_alloc(size_t n) { return malloc(n); }
void p3c_hook_free(void *p) { free(p); }
uint64_t p3c_hook_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000ull + t.tv_nsec / 1000; }
void p3c_hook_log(const char *l) { puts(l); }
void p3c_hook_debug(int c) { (void)c; }

#define KB 8192
static uint8_t ref[KB * 1024], buf[300 * 1024], back[KB * 1024];
static int bad(const char *w, int i) { printf("FAIL %s (step %d)\n", w, i); return 1; }

static uint32_t get(const uint8_t *b, int n) { uint32_t v = 0; while (n--) v = v << 8 | b[n]; return v; }

/* the disks of the menu come formatted: a partition inside the disk, a FAT
 * that has room for every cluster, and nothing in FATs and root */
static int formatted(const char *p, uint32_t kb)
{
    uint8_t *b = back;
    unlink(p);
    if (p3c_make_disk(p, kb)) return bad("making a disk of these KB", (int)kb);
    int fd = open(p, O_RDONLY);
    size_t got = (size_t)read(fd, b, sizeof back);
    bool size = lseek(fd, 0, SEEK_END) == (off_t)kb * 1024;
    close(fd);
    unlink(p);
    if (!size || got < 1440 * 1024) return bad("the size of a disk", (int)kb);
    uint32_t n = kb * 2;
    if (kb != 1440) {
        uint8_t *e = b + 446;
        n = get(e + 12, 4);
        if (get(b + 510, 2) != 0xaa55 || e[0] != 0x80 || get(e + 8, 4) != 63 || 63 + n > kb * 2 || n < kb * 2 - 63 - 1008 ||
            e[4] != (n + 63 > 1024 * 1008 ? 0x0e : n < 65536 ? 4 : 6)) return bad("the partition", (int)kb);
        b += 63 * 512;
    }
    uint32_t fs = get(b + 22, 2), root = get(b + 17, 2) / 16, first = 1 + 2 * fs + root;
    uint32_t cl = (n - first) / b[13], all = get(b + 19, 2) ? get(b + 19, 2) : get(b + 32, 4);
    bool f12 = kb == 1440;
    if (get(b + 510, 2) != 0xaa55 || get(b + 11, 2) != 512 || all != n || (f12 ? cl >= 4085 : cl < 4085 || cl >= 65525) ||
        fs * 512 < (f12 ? (cl + 2) * 3 / 2 : (cl + 2) * 2)) return bad("the volume", (int)kb);
    for (uint32_t i = 512; i < first * 512; i++) {
        uint32_t k = (i - 512) % (fs * 512);
        if (i < (1 + 2 * fs) * 512 && k < 4 ? b[i] != (k == 0 ? b[21] : k == 3 && f12 ? 0 : 0xff) : b[i] != 0) return bad("an empty FAT", (int)kb);
    }
    return 0;
}

int main(int argc, char **argv)
{
    const char *p = argc > 1 ? argv[1] : "t.img";
    static const uint32_t MADE[] = { 1440, 50 * 1024, 120 * 1024, 250 * 1024, 500 * 1024, 1000 * 1024, 1024 * 1024 };
    for (size_t i = 0; i < sizeof MADE / sizeof MADE[0]; i++) if (formatted(p, MADE[i])) return 1;
    unlink(p);
    const char *e = p3c_make_disk(p, KB);
    if (e) { printf("FAIL make: %s\n", e); return 1; }
    if (!p3c_make_disk(p, KB)) return bad("made over another", 0);
    p3c_file_t *f = p3c_fopen(p, "rb+");
    if (!f) return bad("open", 0);
    p3c_fseek(f, 0, SEEK_END);
    if (p3c_ftell(f) != sizeof ref) return bad("size", 0);
    srand(5);
    int64_t pos = 0;
    for (int i = 0; i < 200000; i++) {
        int n = (rand() % 8 == 0 ? 1 + rand() % 256 : 1 + rand() % 8) * 512;
        if (rand() % 500 == 0) n = 200 * 1024;
        if (rand() % 50 == 0) n = 1 + rand() % 5000;
        if (rand() % 3 == 0) pos = (int64_t)(rand() % (KB * 2)) * 512;
        if (pos + n > (int64_t)sizeof ref) pos = 0;
        p3c_fseek(f, pos, SEEK_SET);
        if (rand() & 1) {
            for (int k = 0; k < n; k += 97) buf[k] = (uint8_t)rand();
            if (p3c_fwrite(buf, 1, (size_t)n, f) != (size_t)n) return bad("write", i);
            memcpy(ref + pos, buf, (size_t)n);
        } else {
            if (p3c_fread(buf, 1, (size_t)n, f) != (size_t)n) return bad("read", i);
            if (memcmp(buf, ref + pos, (size_t)n)) return bad("what was read", i);
        }
        pos += n;
        if (rand() % 1000 == 0) p3c_files_flush();
    }
    p3c_fseek(f, sizeof ref - 100, SEEK_SET);
    if (p3c_fread(buf, 1, 512, f) != 100) return bad("the end", 0);
    p3c_fseek(f, sizeof ref - 100, SEEK_SET);
    if (p3c_fwrite(buf, 1, 512, f) != 0) return bad("a disk that grows", 0);
    p3c_fclose(f);
    int fd = open(p, O_RDONLY);
    if (read(fd, back, sizeof back) != sizeof back || memcmp(back, ref, sizeof ref)) return bad("the disk after closing", 0);
    close(fd);
    unlink(p);
    p3c_mem_all_free();
    if (p3c_mem_used()) return bad("memory", 0);
    printf("ok: 200000 reads and writes; %.1f MB read and %.1f written of the card\n", p3c_disk_rd / 1048576.0, p3c_disk_wr / 1048576.0);
    return 0;
}
