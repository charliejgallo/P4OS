/*
 * P4OS - PC 386: the PC's memory, files, words and clock (p3c_port.h).
 */
#include "p3c_port.h"
#include "p3c.h"
#include "p3c_int.h"

#include <sys/stat.h>

/* ---------------------------------------------------------------------------
 * Memory: a list, so that all of it goes with the PC. The picture is drawn
 * from another thread and may ask for some: the list has a lock.
 * ------------------------------------------------------------------------ */

typedef struct mem {
    struct mem *next, *prev;
    size_t      n;
#if UINTPTR_MAX == 0xffffffff
    uint32_t    pad;
#endif
} mem_t;                                /* 16 bytes on the board, 24 + 8 here */
#define HD ((sizeof(mem_t) + 15) & ~(size_t)15)

static mem_t s_mem = { &s_mem, &s_mem, 0 };
static uint32_t s_used;
static volatile char s_lock;

static void lock(void) { while (__atomic_test_and_set(&s_lock, __ATOMIC_ACQUIRE)) {} }
static void unlock(void) { __atomic_clear(&s_lock, __ATOMIC_RELEASE); }

void *p3c_malloc(size_t n)
{
    mem_t *m = p3c_hook_alloc(n + HD);
    if (!m) return NULL;
    m->n = n;
    lock();
    m->next = s_mem.next;
    m->prev = &s_mem;
    s_mem.next->prev = m;
    s_mem.next = m;
    s_used += (uint32_t)(n + HD);
    unlock();
    return (char *)m + HD;
}
void *p3c_calloc(size_t n, size_t s)
{
    void *p = p3c_malloc(n * s);
    if (p) memset(p, 0, n * s);
    return p;
}
void p3c_free(void *p)
{
    if (!p) return;
    mem_t *m = (mem_t *)((char *)p - HD);
    lock();
    m->next->prev = m->prev;
    m->prev->next = m->next;
    s_used -= (uint32_t)(m->n + HD);
    unlock();
    p3c_hook_free(m);
}
void *p3c_realloc(void *p, size_t n)
{
    void *q = p3c_malloc(n);
    if (q && p) {
        size_t o = ((mem_t *)((char *)p - HD))->n;
        memcpy(q, p, o < n ? o : n);
        p3c_free(p);
    }
    return q;
}
char *p3c_strdup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *p = p3c_malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}
void *bigmalloc(size_t n) { return p3c_malloc(n); }
void p3c_mem_all_free(void) { while (s_mem.next != &s_mem) p3c_free((char *)s_mem.next + HD); }
uint32_t p3c_mem_used(void) { return s_used; }

/* ---------------------------------------------------------------------------
 * Files
 * ------------------------------------------------------------------------ */

#define RB (32 * 1024)                  /* read at once, when it goes in order */
#define RS (4 * 1024)                   /* and when it doesn't                 */
#define WB (64 * 1024)                  /* writes gathered                     */

struct p3c_file {
    int      fd;
    bool     used;
    int64_t  pos, size;
    uint8_t *r;                         /* what was read last: [ra, ra + rn)   */
    int64_t  ra, next;                  /* next: where the last one ended      */
    int      rn;
    uint8_t *w;                         /* what is to be written: [wa, wa + wn) */
    int64_t  wa;
    int      wn;
    uint32_t w_ms;
    bool     unsynced;
};
static p3c_file_t s_f[8];
uint64_t p3c_disk_rd, p3c_disk_wr, p3c_disk_us;

static uint32_t ms_now(void) { return (uint32_t)(p3c_hook_us() / 1000); }

static int raw(p3c_file_t *f, bool wr, int64_t at, void *b, int n)
{
    uint64_t t = p3c_hook_us();
    int done = 0;
    if (lseek(f->fd, (off_t)at, SEEK_SET) == (off_t)at) {
        while (done < n) {
            int k = wr ? (int)write(f->fd, (char *)b + done, (size_t)(n - done))
                       : (int)read(f->fd, (char *)b + done, (size_t)(n - done));
            if (k <= 0) break;
            done += k;
        }
    }
    if (wr) p3c_disk_wr += (uint64_t)done;
    else p3c_disk_rd += (uint64_t)done;
    p3c_disk_us += p3c_hook_us() - t;
    return done;
}

static bool wflush(p3c_file_t *f)
{
    if (!f->wn) return true;
    int n = f->wn;
    f->wn = 0;
    f->unsynced = true;
    if (raw(f, true, f->wa, f->w, n) == n) return true;
    p3c_say("the card refused %d bytes at %ld KB\n", n, (long)(f->wa >> 10));
    return false;
}

p3c_file_t *p3c_fopen(const char *path, const char *mode)
{
    p3c_file_t *f = NULL;
    for (int i = 0; i < 8 && !f; i++) if (!s_f[i].used) f = &s_f[i];
    if (!f) return NULL;
    memset(f, 0, sizeof *f);
    bool rw = strchr(mode, '+') != NULL;
    f->fd = open(path, rw ? O_RDWR : O_RDONLY);
    if (f->fd < 0) return NULL;
    off_t e = lseek(f->fd, 0, SEEK_END);
    f->r = p3c_malloc(RB);
    if (rw) f->w = p3c_malloc(WB);
    if (e < 0 || !f->r || (rw && !f->w)) {
        close(f->fd);
        p3c_free(f->r);
        p3c_free(f->w);
        return NULL;
    }
    f->size = e;
    f->next = -1;
    f->used = true;
    return f;
}
int p3c_fclose(p3c_file_t *f)
{
    if (!f || !f->used) return -1;
    bool ok = wflush(f);
    if (f->unsynced) fsync(f->fd);
    close(f->fd);
    p3c_free(f->r);
    p3c_free(f->w);
    memset(f, 0, sizeof *f);
    return ok ? 0 : -1;
}
int p3c_fseek(p3c_file_t *f, int64_t o, int wh)
{
    int64_t p = wh == SEEK_SET ? o : wh == SEEK_CUR ? f->pos + o : f->size + o;
    if (p < 0) return -1;
    f->pos = p;
    return 0;
}
int64_t p3c_ftell(p3c_file_t *f) { return f->pos; }

size_t p3c_fread(void *b, size_t s, size_t cnt, p3c_file_t *f)
{
    int64_t n = (int64_t)(s * cnt);
    if (f->pos >= f->size) return 0;
    if (n > f->size - f->pos) n = f->size - f->pos;
    /* what waits to be written, first, if any of it is asked for */
    if (f->wn && f->pos < f->wa + f->wn && f->pos + n > f->wa) wflush(f);
    uint8_t *d = b;
    int64_t left = n;
    while (left > 0) {
        if (f->pos >= f->ra && f->pos < f->ra + f->rn) {
            int64_t k = f->ra + f->rn - f->pos;
            if (k > left) k = left;
            memcpy(d, f->r + (f->pos - f->ra), (size_t)k);
            d += k;
            f->pos += k;
            left -= k;
            continue;
        }
        bool seq = f->pos == f->next;
        if (left >= RB) {
            int k = raw(f, false, f->pos, d, (int)(left & ~511));
            if (k <= 0) break;
            d += k;
            f->pos += k;
            left -= k;
            f->next = f->pos;
            continue;
        }
        /* the sectors before it are the file's, aligned: a read of whole
         * ones goes straight to the card */
        int64_t at = f->pos & ~511ll;
        int64_t want = f->pos - at + left;
        want = seq ? RB : want < RS ? RS : (want + 511) & ~511ll;
        if (want > RB) want = RB;
        if (want > f->size - at) want = f->size - at;
        if (f->wn && at < f->wa + f->wn && at + want > f->wa) wflush(f);
        f->ra = at;
        f->rn = 0;
        int k = raw(f, false, at, f->r, (int)want);
        if (k <= f->pos - at) break;
        f->rn = k;
        f->next = at + k;
    }
    return (size_t)(n - left) / s;
}

size_t p3c_fwrite(const void *b, size_t s, size_t cnt, p3c_file_t *f)
{
    int64_t n = (int64_t)(s * cnt);
    if (!f->w) return 0;
    /* the disks don't grow */
    if (f->pos + n > f->size) return 0;
    if (f->rn && f->pos < f->ra + f->rn && f->pos + n > f->ra) f->rn = 0;
    if (f->wn && (f->pos < f->wa || f->pos > f->wa + f->wn || f->pos - f->wa + n > WB)) {
        if (!wflush(f)) return 0;
    }
    if (n > WB) {
        f->unsynced = true;
        if (raw(f, true, f->pos, (void *)b, (int)n) != n) return 0;
    } else {
        if (!f->wn) f->wa = f->pos;
        int o = (int)(f->pos - f->wa);
        memcpy(f->w + o, b, (size_t)n);
        if (o + (int)n > f->wn) f->wn = o + (int)n;
    }
    f->w_ms = ms_now();
    f->pos += n;
    return cnt;
}

void p3c_files_flush(void)
{
    for (int i = 0; i < 8; i++) {
        if (!s_f[i].used) continue;
        wflush(&s_f[i]);
        if (s_f[i].unsynced) fsync(s_f[i].fd);
        s_f[i].unsynced = false;
    }
}
bool p3c_files_dirty(uint32_t *since)
{
    bool d = false;
    uint32_t now = ms_now(), least = UINT32_MAX;
    for (int i = 0; i < 8; i++) {
        if (!s_f[i].used || (!s_f[i].wn && !s_f[i].unsynced)) continue;
        d = true;
        if (now - s_f[i].w_ms < least) least = now - s_f[i].w_ms;
    }
    *since = least;
    return d;
}
void p3c_files_close(void) { for (int i = 0; i < 8; i++) if (s_f[i].used) p3c_fclose(&s_f[i]); }

/* ---------------------------------------------------------------------------
 * Words
 * ------------------------------------------------------------------------ */

jmp_buf p3c_jmp;
bool    p3c_jmp_set;
char    p3c_err[160];
static uint32_t s_said;

void p3c_say(const char *fmt, ...)
{
    if (s_said >= 40) return;           /* a port nobody has, asked a thousand times a second */
    char t[200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(t, sizeof t, fmt, ap);
    va_end(ap);
    size_t n = strlen(t);
    while (n && t[n - 1] == '\n') t[--n] = 0;
    if (!n) return;
    s_said++;
    p3c_hook_log(t);
    if (s_said == 40) p3c_hook_log("(and no more of these)");
}
void p3c_die(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(p3c_err, sizeof p3c_err, fmt, ap);
    va_end(ap);
    p3c_hook_log(p3c_err);
    if (p3c_jmp_set) longjmp(p3c_jmp, 1);
    for (;;) {}                         /* not reached: the core only runs inside p3c_on() and p3c_step() */
}
static const char *base(const char *f) { const char *s = strrchr(f, '/'); return s ? s + 1 : f; }
void p3c_assert_func(const char *f, int l, const char *fn, const char *e) { (void)fn; p3c_die("%s:%d: %s", base(f), l, e); }
void p3c_assert_rtn(const char *fn, const char *f, int l, const char *e) { (void)fn; p3c_die("%s:%d: %s", base(f), l, e); }
int p3c_putchar(int c) { p3c_hook_debug(c); return c; }

/* ---------------------------------------------------------------------------
 * The clock
 * ------------------------------------------------------------------------ */

static uint64_t s_off, s_at;
static bool s_paused;
uint64_t p3c_now_us(void) { return (s_paused ? s_at : p3c_hook_us()) - s_off; }
void p3c_clock_zero(void) { s_paused = false; s_off = p3c_hook_us(); s_said = 0; }
void p3c_clock_pause(bool on)
{
    if (on == s_paused) return;
    uint64_t t = p3c_hook_us();
    if (on) s_at = t;
    else s_off += t - s_at;
    s_paused = on;
}
uint32_t get_uticks(void) { return (uint32_t)p3c_now_us(); }
int p3c_clock_gettime(int id, struct timespec *t)
{
    (void)id;
    uint64_t u = p3c_now_us();
    t->tv_sec = (time_t)(u / 1000000);
    t->tv_nsec = (long)(u % 1000000) * 1000;
    return 0;
}

/* ---------------------------------------------------------------------------
 * An empty disk
 * ------------------------------------------------------------------------ */

#include "p3c_mbr.h"

static void put(uint8_t *p, uint32_t v, int n) { while (n--) *p++ = (uint8_t)v, v >>= 8; }

/* A FAT volume with nothing in it: its first sector, and how many sectors
 * each FAT takes. With no system on it, it gives the turn to the next thing
 * the BIOS boots (INT 18h): the installer's CD. 0 if FAT16 can't be it. */
static uint32_t volume(uint8_t *b, uint32_t first, uint32_t n, uint32_t heads, bool floppy)
{
    uint32_t spc = floppy ? 1 : 4, root = floppy ? 14 : 32, fs = floppy ? 9 : 1;
    while (n / spc >= 65500) spc *= 2;
    if (!floppy) {
        if (spc > 64 || n / spc < 4400) return 0;
        while (((n - 1 - root - 2 * fs) / spc + 2) * 2 > fs * 512) fs++;
    }
    memset(b, 0, 512);
    memcpy(b, "\xeb\x3c\x90P4OS    ", 11);
    put(b + 11, 512, 2);
    b[13] = (uint8_t)spc;
    b[14] = 1;                                  /* itself; then two FATs */
    b[16] = 2;
    put(b + 17, root * 16, 2);
    if (n < 65536) put(b + 19, n, 2);
    else put(b + 32, n, 4);
    b[21] = floppy ? 0xf0 : 0xf8;
    put(b + 22, fs, 2);
    put(b + 24, floppy ? 18 : 63, 2);
    put(b + 26, heads, 2);
    put(b + 28, first, 4);
    b[36] = floppy ? 0 : 0x80;
    b[38] = 0x29;
    put(b + 39, (uint32_t)time(NULL), 4);
    memcpy(b + 43, floppy ? "NO NAME    FAT12   " : "NO NAME    FAT16   ", 19);
    memcpy(b + 62, "\xcd\x18\xeb\xfe", 4);     /* int 18h; and stay */
    put(b + 510, 0xaa55, 2);
    return fs;
}

/* One partition and an empty volume in it, as FDISK and FORMAT leave them,
 * so that nobody has to go through them. The BIOS tells the core's drive as
 * it is (16 heads, 63 sectors), so what is past cylinder 1023 is for LBA:
 * type 0Eh, ending where Windows's own FDISK says. */
static bool format(int fd, uint32_t kb)
{
    uint8_t m[512], b[512], fat[4] = { 0xf8, 0xff, 0xff, 0xff };
    uint32_t first = 0, n = kb * 2, fs;
    bool floppy = kb == 1440;
    if (floppy) {
        fat[0] = 0xf0;
        fat[3] = 0;
        fs = volume(b, 0, n, 2, true);
    } else {
        uint32_t c = n / 1008;
        bool lba = c > 1024;
        first = 63;
        n = c * 1008 - 63;
        if (c < 2 || !(fs = volume(b, first, n, 16, false))) return true;     /* left empty */
        memset(m, 0, sizeof m);
        memcpy(m, MBR, sizeof MBR);
        uint8_t *e = m + 446;
        c = lba ? 1022 : c - 1;
        e[0] = 0x80;
        e[1] = 1;
        e[2] = 1;
        e[4] = lba ? 0x0e : n < 65536 ? 4 : 6;
        e[5] = 15;
        e[6] = (uint8_t)(63 | (c >> 8) << 6);
        e[7] = (uint8_t)c;
        put(e + 8, first, 4);
        put(e + 12, n, 4);
        put(m + 510, 0xaa55, 2);
        if (lseek(fd, 0, SEEK_SET) != 0 || write(fd, m, 512) != 512) return false;
    }
    if (lseek(fd, (off_t)first * 512, SEEK_SET) < 0 || write(fd, b, 512) != 512) return false;
    for (uint32_t i = 0; i < 2; i++)
        if (lseek(fd, (off_t)(first + 1 + i * fs) * 512, SEEK_SET) < 0 || write(fd, fat, 4) != 4) return false;
    return true;
}

const char *p3c_make_disk(const char *path, uint32_t kb)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0664);
    if (fd < 0) return strerror(errno);
    const char *bad = NULL;
    /* the card gives the space at once: the end is written, and FAT chains
     * the clusters on the way. What they hold is whatever was there, so the
     * start (partitions, boot sector, FATs, root) is zeroed. */
    static const uint8_t z[1024];
    if (lseek(fd, (off_t)kb * 1024 - 1, SEEK_SET) < 0 || write(fd, z, 1) != 1) bad = strerror(errno);
    if (!bad && lseek(fd, 0, SEEK_SET) == 0) {
        uint32_t head = kb < 1024 ? kb : 1024;
        for (uint32_t i = 0; i < head && !bad; i++)
            if (write(fd, z, sizeof z) != (ssize_t)sizeof z) bad = strerror(errno);
    }
    if (!bad && !format(fd, kb)) bad = strerror(errno);
    if (fsync(fd) != 0 && !bad) bad = strerror(errno);
    close(fd);
    if (bad) unlink(path);
    return bad;
}

bool p3c_floppy_size(uint64_t b)
{
    static const uint16_t KB[] = { 160, 180, 320, 360, 720, 1200, 1440, 1600, 1680, 1722, 1743, 2880 };
    for (size_t i = 0; i < sizeof KB / sizeof KB[0]; i++) if (b == (uint64_t)KB[i] * 1024) return true;
    return false;
}
