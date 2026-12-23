/*
 * P4OS - PC 386: the disks' files (port/p3c_plat.c) against a copy in
 * memory: reads and writes of all sizes, in order and at random, with the
 * gathered writes flushed at odd moments; then what is on the disk.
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

int main(int argc, char **argv)
{
    const char *p = argc > 1 ? argv[1] : "t.img";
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
