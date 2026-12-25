/*
 * P4OS - PC 386: CDCOPY.COM, a folder of the CD to the hard disk, for a CD
 * that doesn't boot by itself: there is no CD driver in it nor needed, the
 * sectors come from the BIOS (INT 13h, function 42h, drive E0h).
 *
 *   CDCOPY <folder>     the files of \<folder> of the CD to C:\<folder>
 *
 * The folders inside it are left out. A file that is there with its size is
 * not copied again, so that a copy cut short goes on from there. Errorlevel
 * 0: all there. Built by mkcom.sh.
 */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

__asm__(".code16gcc\n.section .text.start,\"ax\"\n.globl _start\n_start:\n"
        "  cld\n  movw $0xfffe, %sp\n  movzwl %sp, %esp\n  xorl %eax, %eax\n"
        "  movw $___bss_start__, %di\n  movw $___bss_end__, %cx\n  subw %di, %cx\n  rep stosb\n"
        "  calll _run\n  movb $0x4c, %ah\n  int $0x21\n.text\n");

#define SECS 15
static u8 buf[SECS * 2048], dir[2048];
static u8 drive;

/* DOS. The carry comes back as a number of 0x10000 or more */
static u32 dos(u32 a, u32 b, u32 c, u32 d)
{
    u32 cf;
    __asm__ volatile("int $0x21\n  sbbl %1, %1" : "+a"(a), "=S"(cf), "+b"(b), "+c"(c), "+d"(d) : : "cc", "memory", "edi");
    return (a & 0xffff) | (cf & 0x10000);
}
#define BAD 0x10000
static u32 at(const void *p) { return (u32)p & 0xffff; }
static void put(char c) { dos(0x0200, 0, 0, (u8)c); }
static void say(const char *s) { while (*s) { if (*s == '\n') put('\r'); put(*s++); } }
static void num(u32 v) { if (v > 9) num(v / 10); put('0' + v % 10); }

static int cd(u32 sector, u32 n, void *to)
{
    static struct { u8 size, z; u16 n, off, seg; u32 at, high; } r;
    for (int i = 0; i < 4; i++) {
        u16 ds, a = 0x4200;
        __asm__("movw %%ds, %0" : "=r"(ds));
        r.size = 16; r.z = 0; r.n = n; r.off = at(to); r.seg = ds; r.at = sector; r.high = 0;
        u32 cf;
        __asm__ volatile("int $0x13\n  sbbl %0, %0" : "=b"(cf), "+a"(a) : "d"((u32)drive), "S"(&r) : "cc", "memory", "ecx", "edi");
        if (!cf) return 1;
    }
    return 0;
}

static u32 le(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static char up(char c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }

/* a record's name, without the version; 0 for the folder itself and the one above */
static int name(const u8 *r, char *to)
{
    int n = r[32], k = 0;
    if (n == 1 && r[33] < 2) return 0;
    while (k < n && k < 12 && r[33 + k] != ';') { to[k] = up(r[33 + k]); k++; }
    if (k && to[k - 1] == '.') k--;
    to[k] = 0;
    return k;
}

static int same(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }

static char want[16], path[40];

/* one file; 0 if it failed */
static int file(u32 from, u32 size)
{
    u32 h = dos(0x3d00, 0, 0, at(path));
    if (!(h & BAD)) {
        u32 hi, lo = 0x4202;
        __asm__ volatile("int $0x21" : "+a"(lo), "=d"(hi) : "b"(h), "c"(0), "d"(0) : "cc", "memory");
        dos(0x3e00, h, 0, 0);
        if (((lo & 0xffff) | hi << 16) == size) return 1;
    }
    h = dos(0x3c00, 0, 0, at(path));
    if (h & BAD) { say("\nIt could not be written: is C: formatted?\n"); return 0; }
    while (size) {
        u32 n = size < sizeof buf ? size : sizeof buf, w;
        if (!cd(from, (n + 2047) / 2048, buf)) { say("\nThe CD could not be read.\n"); return 0; }
        w = dos(0x4000, h, n, at(buf));
        if (w != n) { say("\nThere is no room left on the hard disk.\n"); dos(0x3e00, h, 0, 0); return 0; }
        from += SECS;
        size -= n;
    }
    return !(dos(0x3e00, h, 0, 0) & BAD);
}

/* through a folder: what = 0 looks for want and leaves it in *from and *size;
 * 1 counts its files; 2 copies them */
static int folder(u32 *from, u32 *size, int what, int all)
{
    u32 s = *from, left = *size;
    int done = 0;
    for (; left; s++, left -= left < 2048 ? left : 2048) {
        if (!cd(s, 1, dir)) return -1;
        for (u32 i = 0; i + 33 < 2048 && dir[i]; i += dir[i]) {
            char n[16];
            const u8 *r = dir + i;
            if (!name(r, n)) continue;
            int isdir = r[25] & 2;
            if (what == 0 && isdir && same(n, want)) { *from = le(r + 2); *size = le(r + 10); return 1; }
            if (what == 0 || isdir) continue;
            done++;
            if (what == 1) continue;
            char *p = path + 3;
            for (const char *q = want; *q;) *p++ = *q++;
            *p++ = '\\';
            for (const char *q = n; (*p++ = *q++) != 0;) ;
            say("\r"); num(done); say(" of "); num(all); say("  "); say(n); say("             ");
            if (!file(le(r + 2), le(r + 10))) return -1;
        }
    }
    return done;
}

int run(void)
{
    const char *a = (const char *)0x81;
    int n = 0;
    while (*a == ' ') a++;
    while (*a > ' ' && n < 8) want[n++] = up(*a++);
    if (!n) { say("CDCOPY <folder of the CD>\n"); return 2; }
    for (drive = 0xe0; drive < 0xe4; drive++)
        if (cd(16, 1, dir) && dir[1] == 'C' && dir[2] == 'D' && dir[3] == '0') break;
    if (drive == 0xe4) { say("There is no CD in the drive.\n"); return 1; }
    u32 from = le(dir + 158), size = le(dir + 166);
    if (folder(&from, &size, 0, 0) != 1) { say("The CD has no folder "); say(want); say(".\n"); return 1; }
    path[0] = 'C'; path[1] = ':'; path[2] = '\\';
    for (n = 0; want[n]; n++) path[3 + n] = want[n];
    dos(0x3900, 0, 0, at(path));
    int all = folder(&from, &size, 1, 0);
    say("Copying "); say(want); say(" from the CD to C:\n");
    if (all < 0 || folder(&from, &size, 2, all) != all) return 1;
    say("\nDone.\n");
    return 0;
}
