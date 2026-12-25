/* the few calls newlib asks for, as tools/rv32/rv32.c's ECALLs */
#include <errno.h>
#include <reent.h>
#include <stdint.h>
#include <sys/stat.h>
#include <sys/time.h>

__asm__(".text\n.globl _start\n_start:\n.option push\n.option norelax\nla gp,__global_pointer$\n.option pop\n"
        "call main\nli a7,2\necall\n");

static inline uint32_t ec(uint32_t n, uint32_t a, uint32_t b, uint32_t c)
{
    register uint32_t a0 __asm__("a0") = a, a1 __asm__("a1") = b, a2 __asm__("a2") = c, a7 __asm__("a7") = n;
    __asm__ volatile("ecall" : "+r"(a0), "+r"(a1) : "r"(a2), "r"(a7) : "memory");
    return a0;
}
static uint64_t ec64(uint32_t n)
{
    register uint32_t a0 __asm__("a0"), a1 __asm__("a1"), a7 __asm__("a7") = n;
    __asm__ volatile("ecall" : "=r"(a0), "=r"(a1) : "r"(a7));
    return (uint64_t)a1 << 32 | a0;
}
uint64_t rv_instr(void) { return ec64(3); }
uint64_t rv_cycles(void) { return ec64(4); }

extern char _end[];
void *_sbrk_r(struct _reent *r, ptrdiff_t n) { static char *p; (void)r; if (!p) p = (char *)(((uintptr_t)_end + 63) & ~63u); char *o = p; p += n; return o; }
_ssize_t _write_r(struct _reent *r, int fd, const void *b, size_t n) { (void)r; if (fd < 3) { ec(1, (uint32_t)b, n, 0); return (int)n; } return (int)ec(9, (uint32_t)fd, (uint32_t)b, n); }
_ssize_t _read_r(struct _reent *r, int fd, void *b, size_t n) { (void)r; return (int)ec(6, (uint32_t)fd, (uint32_t)b, n); }
_off_t _lseek_r(struct _reent *r, int fd, _off_t o, int w) { (void)r; return (int)ec(7, (uint32_t)fd, (uint32_t)o, (uint32_t)w); }
int _open_r(struct _reent *r, const char *p, int fl, int m) { (void)r; (void)m; return (int)ec(5, (uint32_t)p, (uint32_t)(fl & 3), 0); }
int _close_r(struct _reent *r, int fd) { (void)r; return (int)ec(8, (uint32_t)fd, 0, 0); }
int _fstat_r(struct _reent *r, int fd, struct stat *s) { (void)r; s->st_mode = fd < 3 ? S_IFCHR : S_IFREG; s->st_blksize = 512;
    if (fd >= 3) { uint32_t o = ec(7, (uint32_t)fd, 0, 1); s->st_size = (int)ec(7, (uint32_t)fd, 0, 2); ec(7, (uint32_t)fd, o, 0); }
    return 0; }
int _isatty_r(struct _reent *r, int fd) { (void)r; return fd < 3; }
int _kill_r(struct _reent *r, int p, int s) { (void)r; (void)p; (void)s; return -1; }
int _getpid_r(struct _reent *r) { (void)r; return 1; }
int _gettimeofday_r(struct _reent *r, struct timeval *t, void *z) { (void)r; (void)z; uint64_t u = rv_cycles() / 360; t->tv_sec = (time_t)(u / 1000000); t->tv_usec = (suseconds_t)(u % 1000000); return 0; }
void _exit(int c) { ec(2, (uint32_t)c, 0, 0); for (;;) {} }
int clock_gettime(clockid_t c, struct timespec *t) { (void)c; uint64_t u = rv_cycles() / 360; t->tv_sec = (time_t)(u / 1000000); t->tv_nsec = (long)(u % 1000000) * 1000; return 0; }
clock_t clock(void) { return (clock_t)(rv_cycles() / 360 * CLOCKS_PER_SEC / 1000000); }
int nanosleep(const struct timespec *a, struct timespec *b) { (void)b; ec(10, (uint32_t)(a->tv_sec * 1000000 + a->tv_nsec / 1000), 0, 0); return 0; }
void rv_report(const char *name) { ec(12, (uint32_t)name, 0, 0); }
struct _reent *__getreent(void) { return _GLOBAL_REENT; }
int fsync(int fd) { (void)fd; return 0; }
