/*
 * P4OS - PC 386: a small 32-bit system of our own, to try and measure the
 * emulated CPU without anybody else's software.
 *
 * It starts in protected mode at 10000h (as Tiny386 starts a kernel), sets
 * up its GDT, IDT, TSS and page tables, a 100 Hz timer through the PIC, and
 * runs programs in ring 3 under paging: system calls by INT 80h, memory
 * given on demand by the page fault, two address spaces taking turns,
 * virtual-8086 mode, 16-bit protected-mode segments (what Windows 95's
 * GDI and USER are made of). First the checks, then the measured loops.
 *
 * It talks by port 402h, a character at a time (Tiny386's debug port):
 * "ok <name>", "FAIL <name>", "@<name>" where a measured part begins,
 * "=<name> <hex>" its result, "done" at the end. tools/pchost.c (-g) and
 * tools/rvcount read them. Built by build.sh with the MinGW cross compiler:
 * no libraries.
 */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

static inline void outb(u16 p, u8 v) { __asm__ volatile("outb %0,%1" : : "a"(v), "Nd"(p)); }
static inline u8 inb(u16 p) { u8 v; __asm__ volatile("inb %1,%0" : "=a"(v) : "Nd"(p)); return v; }

/* printing works in ring 3 too: IOPL is 3 there, but for the test that
 * lowers it */
/* to port 402h, and on the text screen the VGA has before any BIOS (the
 * lines of the measures only go to the port, but for their names) */
static void putc_(char c)
{
    static int x, y;
    static char first;
    outb(0x402, (u8)c);
    if (!x) first = c;
    if (c == '\n' || y > 24) { x = 0; if (first != '=') y++; first = 0; return; }
    if (first != '=' && x < 80) ((volatile u16 *)0xb8000)[y * 80 + x] = (u16)((first == '@' ? 0x0e00 : 0x0700) | (u8)c);
    x++;
}
static void puts_(const char *s) { while (*s) putc_(*s++); }
static void hex(u32 v) { for (int i = 28; i >= 0; i -= 4) putc_("0123456789abcdef"[v >> i & 15]); }
static int fails;
static void check(const char *n, int ok) { puts_(ok ? "ok " : "FAIL "); puts_(n); puts_("\n"); if (!ok) fails++; }
static void begin(const char *n) { puts_("@"); puts_(n); puts_("\n"); }
static void end(const char *n, u32 r) { puts_("="); puts_(n); puts_(" "); hex(r); puts_("\n"); }

void *memset(void *d, int c, unsigned n) { u8 *p = d; while (n--) *p++ = (u8)c; return d; }
void *memcpy(void *d, const void *s, unsigned n) { u8 *p = d; const u8 *q = s; while (n--) *p++ = *q++; return d; }

/* ---- tables */
#define PD0   ((u32 *)0x200000)         /* the kernel's and program A's */
#define PD1   ((u32 *)0x201000)         /* program B's */
#define PT0   ((u32 *)0x202000)         /* 0-4 MB */
#define PT1   ((u32 *)0x203000)         /* 4-8 MB */
#define PTA   ((u32 *)0x204000)         /* 40000000h in A */
#define PTB   ((u32 *)0x205000)         /* 40000000h in B */
#define UBASE 0x40000000u
#define POOL  0x240000u                 /* pages given on demand */

static u32 gdt[2 * 12] __attribute__((aligned(16)));
static u32 idt[2 * 256] __attribute__((aligned(16)));
static u32 tss[26 + 2049] __attribute__((aligned(16)));    /* and an I/O map of ones */
static u8 kstack[8192] __attribute__((aligned(16)));
static u8 ustack[8192] __attribute__((aligned(16)));
static volatile u32 ticks, pfs, gps, des, syscalls, v86gps;
static volatile u32 last_err, last_cr2;
static u32 pool_n;

static void desc(int i, u32 base, u32 limit, u32 acc, u32 fl)
{
    gdt[i * 2] = (limit & 0xffff) | base << 16;
    gdt[i * 2 + 1] = (base >> 16 & 0xff) | acc << 8 | (limit & 0xf0000) | fl << 20 | (base & 0xff000000);
}

static void gate(int n, void (*f)(void), u32 dpl)
{
    u32 a = (u32)f;
    idt[n * 2] = (a & 0xffff) | 8 << 16;
    idt[n * 2 + 1] = (a & 0xffff0000) | 0x8e00 | dpl << 13;
}

struct frame { u32 edi, esi, ebp, esp, ebx, edx, ecx, eax, no, err, eip, cs, fl, uesp, uss, es, ds, fs, gs; };

/* IRQ 7 with nobody asking: what the 8259 gives when a request goes away
 * before the CPU takes it. No EOI for it. */
extern void t_spur(void);
__asm__(".globl _t_spur\n_t_spur: iret\n");
extern void t_de(void), t_gp(void), t_pf(void), t_ud(void), t_irq(void), t_sys(void);
extern void go_user(u32 eip, u32 esp, u32 fl), user_back(void);
extern void go_v86(void), v86_code(void), v86_end(void);
extern u32 seg16_run(u32 n);
static volatile u32 skip_len;           /* a fault that is a test: its instruction's length */

void trap(struct frame *f)
{
    if (f->no == 32) {
        ticks++;
        outb(0x20, 0x20);
        return;
    }
    if (f->no == 0x80) {
        syscalls++;
        if (f->eax == 1) {              /* the program ends: back to the kernel */
            f->eip = (u32)user_back;
            f->cs = 8;
            /* the return to the same ring pops no stack: user_back takes the kernel's own */
            return;
        }
        if (f->eax == 2) {              /* the other address space, and back */
            __asm__ volatile("mov %0,%%cr3" : : "r"(PD1));
            u32 v = *(volatile u32 *)UBASE;
            *(volatile u32 *)UBASE = v + 1;
            __asm__ volatile("mov %0,%%cr3" : : "r"(PD0));
            f->eax = v;
            return;
        }
        f->eax = f->ebx + 1;
        return;
    }
    if (f->no == 14) {
        u32 a;
        __asm__ volatile("mov %%cr2,%0" : "=r"(a));
        pfs++;
        last_err = f->err;
        last_cr2 = a;
        if (skip_len) { f->eip += skip_len; skip_len = 0; return; }
        if (a >= UBASE && a < UBASE + 0x400000 && !(f->err & 1)) {
            u32 cr3;
            __asm__ volatile("mov %%cr3,%0" : "=r"(cr3));
            u32 *pt = cr3 == (u32)PD1 ? PTB : PTA;
            u32 pa = POOL + pool_n++ * 4096;
            memset((void *)pa, 0, 4096);
            pt[(a - UBASE) >> 12] = pa | 7;
            return;
        }
    }
    if (f->no == 13) {
        gps++;
        if (f->fl & 0x20000) {          /* virtual-8086: INT 21h, or HLT, which ends it */
            u8 *p = (u8 *)((f->cs << 4) + f->eip);
            v86gps++;
            if (*p == 0xcd) { f->eip += 2; f->eax = (f->eax & 0xffff0000) | ((f->eax + 1) & 0xffff); return; }
            if (*p == 0xf4) { last_err = f->eax & 0xffff; f->eip = (u32)user_back; f->cs = 8; f->fl &= ~0x20000u; return; }
        }
        if (skip_len) { f->eip += skip_len; skip_len = 0; return; }
    }
    if (f->no == 0 && skip_len) { des++; f->eip += skip_len; skip_len = 0; return; }
    puts_("PANIC trap "); hex(f->no); puts_(" err "); hex(f->err); puts_(" eip "); hex(f->eip); puts_("\ndone\n");
    for (;;) __asm__ volatile("cli; hlt");
}

__asm__(
".text\n.globl _t_de, _t_gp, _t_pf, _t_ud, _t_irq, _t_sys, _go_user, _user_back, _go_v86, _seg16_run\n"
"_t_de: pushl $0; pushl $0; jmp 1f\n"
"_t_ud: pushl $0; pushl $6; jmp 1f\n"
"_t_gp: pushl $13; jmp 1f\n"
"_t_pf: pushl $14; jmp 1f\n"
"_t_irq: pushl $0; pushl $32; jmp 1f\n"
"_t_sys: pushl $0; pushl $128\n"
"1: pusha\n"
"   pushl %ds; pushl %es\n"
"   movl $0x10,%eax; movl %eax,%ds; movl %eax,%es\n"
"   leal 8(%esp),%eax; pushl %eax; call _trap; addl $4,%esp\n"
"   popl %es; popl %ds; popa; addl $8,%esp; iret\n"
/* into ring 3; user_back returns from here */
"_go_user:\n"
"   pushl %ebp; pushl %ebx; pushl %esi; pushl %edi\n"
"   movl 20(%esp),%eax; movl 24(%esp),%ecx; movl 28(%esp),%edx\n"
"   movl %esp,_ksp\n"
"   movl $0x23,%ebx; movl %ebx,%ds; movl %ebx,%es\n"
"   pushl $0x23; pushl %ecx; pushl %edx; pushl $0x1b; pushl %eax; iret\n"
"_user_back:\n"
"   movl $0x10,%eax; movl %eax,%ds; movl %eax,%es; movl %eax,%ss\n"
"   movl _ksp,%esp\n"
"   popl %edi; popl %esi; popl %ebx; popl %ebp; sti; ret\n"
/* virtual-8086 mode at 0900:0000, its stack at 0900:0ff0 */
"_go_v86:\n"
"   pushl %ebp; pushl %ebx; pushl %esi; pushl %edi\n"
"   movl %esp,_ksp\n"
"   xorl %eax,%eax; movl $200,%ecx\n"
"   pushl $0; pushl $0; pushl $0x900; pushl $0x900\n"
"   pushl $0x900; pushl $0xff0; pushl $0x20202; pushl $0x900; pushl $0; iret\n"
".globl _v86_code, _v86_end\n"
"_v86_code: .code16\n"
"2: pushw %cx; movw %ax,%bx; addw $3,%bx; movw %bx,%ds:0x200; int $0x21; popw %cx; loop 2b; hlt\n"
".code32\n_v86_end:\n"
/* 16-bit code: far calls between segments, LES and LDS from a far pointer,
 * string moves, as 16-bit Windows code does all day, and in ring 3 as there */
"_seg16_run:\n"
"   pushl %ebp; pushl %ebx; pushl %esi; pushl %edi\n"
"   movl 20(%esp),%ecx; movl %esp,_sp32\n"
"   movl $0x3b,%eax; movl %eax,%ds; movl %eax,%es; movl %eax,%ss; movl $0xfff0,%esp\n"
"   ljmp $0x33,$(_s16 - _s16base)\n"
"_s16base: .code16\n"
"_s16f: pushw %bp; movw %sp,%bp; subw $8,%sp; pushw %ds; pushw %si; pushw %di\n"
"   lesw 6(%bp),%di; ldsw 10(%bp),%si; movw %es:(%di),%ax; addw (%si),%ax; movw %ax,-2(%bp)\n"
"   movw %ax,%es:(%di); movw $8,%cx; cld; rep; movsw\n"
"   movw -2(%bp),%ax; popw %di; popw %si; popw %ds; movw %bp,%sp; popw %bp; lretw $8\n"
"_s16: movw $1,%dx\n"
"3: pushl %ecx; pushw %ds; pushw $0x100; pushw %es; pushw $0x400\n"
"   lcallw $0x33,$(_s16f - _s16base)\n"
"   addw %ax,%dx; xorw %bx,%bx; movb %dl,%bl; addw %dx,0x100(%bx); rolw $3,%dx\n"
"   movw $0x43,%ax; movw %ax,%es; movw $0x3b,%ax; movw %ax,%es\n"
"   popl %ecx; decl %ecx; jnz 3b\n"
"   ljmpl $0x1b,$4f\n"
".code32\n4: movl $0x23,%eax; movl %eax,%ds; movl %eax,%es; movl %eax,%ss; movl _sp32,%esp\n"
"   movzwl %dx,%eax; popl %edi; popl %esi; popl %ebx; popl %ebp; ret\n"
".globl _s16base\n"
);
extern void s16base(void);
u32 ksp, sp32;

static inline u32 sys(u32 n, u32 a) { u32 r; __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "b"(a) : "memory"); return r; }

/* ---- ring 3's checks */
static void user_checks(void)
{
    check("syscall", sys(3, 41) == 42);
    volatile u32 *p = (u32 *)(UBASE + 0x10000);
    u32 n = pfs;
    for (int i = 0; i < 16; i++) p[i * 1024] = i * 7;
    int ok = 1;
    for (int i = 0; i < 16; i++) ok &= p[i * 1024] == (u32)i * 7;
    check("pages on demand", ok && pfs == n + 16);
    *(volatile u32 *)UBASE = 5;
    u32 a = sys(2, 0), b = sys(2, 0);
    check("two address spaces", a == 0 && b == 1 && *(volatile u32 *)UBASE == 5);
    /* an access across two pages, the second absent */
    volatile u32 *q = (u32 *)(UBASE + 0x80ffe);
    *(volatile u8 *)(UBASE + 0x80000) = 1;
    n = pfs;
    *q = 0x12345678;
    check("across pages", *q == 0x12345678 && *(volatile u16 *)(UBASE + 0x81000) == 0x1234 && pfs == n + 1);
    sys(1, 0);
}

static void user_ro(void)               /* writing a supervisor page: err 7 */
{
    skip_len = 7;
    __asm__ volatile("movb $1,0x201000" : : : "memory");
    check("a supervisor's page", last_err == 7 && last_cr2 == 0x201000);
    sys(1, 0);
}

static void user_gp(void)               /* IOPL 0: CLI faults */
{
    u32 n = gps;
    skip_len = 1;
    __asm__ volatile("cli");
    *(volatile u32 *)(UBASE + 4) = gps - n;
    sys(1, 0);
}

/* ---- the measured loops */
static u32 rnd = 1;
static u32 rand_(void) { rnd = rnd * 1103515245 + 12345; return rnd >> 8; }

static u32 b_sort(int *a, int n)
{
    int st[64], sp = 0, lo = 0, hi = n - 1;
    for (;;) {
        while (lo < hi) {
            int p = a[(lo + hi) >> 1], i = lo, j = hi;
            while (i <= j) {
                while (a[i] < p) i++;
                while (a[j] > p) j--;
                if (i <= j) { int t = a[i]; a[i++] = a[j]; a[j--] = t; }
            }
            if (i < hi) { st[sp++] = i; st[sp++] = hi; }
            hi = j;
        }
        if (!sp) break;
        hi = st[--sp];
        lo = st[--sp];
    }
    u32 h = 0;
    for (int i = 0; i < n; i++) h = h * 31 + (u32)a[i];
    return h;
}

static u32 b_crc(const u8 *p, int n)
{
    u32 c = 0xffffffff;
    while (n--) {
        c ^= *p++;
        for (int k = 0; k < 8; k++) c = c >> 1 ^ (0xedb88320 & -(c & 1));
    }
    return ~c;
}

struct rec { struct rec *next; int kind, val; char name[20]; };
static __attribute__((noinline)) int cmp(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a - *b; }
static __attribute__((noinline)) void visit(struct rec *r, int d, int *acc)
{
    switch (r->kind) {
    case 0: *acc += r->val; break;
    case 1: *acc ^= r->val << (d & 7); break;
    case 2: if (r->next) *acc -= cmp(r->name, r->next->name); break;
    default: *acc = *acc * 3 + 1;
    }
    if (d && r->next) visit(r->next, d - 1, acc);
}
static u32 b_calls(struct rec *r, int n, int loops)   /* calls, structures, strings: what programs are */
{
    for (int i = 0; i < n; i++) {
        r[i].next = i + 1 < n ? &r[(i * 7 + 1) % n] : 0;
        r[i].kind = (int)(rand_() & 3);
        r[i].val = (int)rand_();
        for (int k = 0; k < 19; k++) r[i].name[k] = (char)('a' + (k < 12 ? k : (int)(rand_() % 26)));
        r[i].name[19] = 0;
    }
    int acc = 0;
    for (int i = 0; i < loops; i++) visit(&r[i % n], 20, &acc);
    return (u32)acc;
}

static u32 b_blit(u8 *d, const u8 *s, int loops)      /* spans, and REP MOVS and STOS */
{
    for (int i = 0; i < loops; i++) {
        u8 *p = d + (i * 37 & 0x3fff);
        const u8 *q = s + (i * 53 & 0x3fff);
        u32 n = 64 + (i & 63);
        __asm__ volatile("cld; rep; movsl" : "+D"(p), "+S"(q), "+c"(n) : : "memory");
        n = 32;
        __asm__ volatile("rep; stosl" : "+D"(p), "+c"(n) : "a"(i) : "memory");
        for (int k = 0; k < 64; k++) p[k] = (u8)(p[k] + q[k] + (q[k] >> 1));
    }
    return b_crc(d, 1024);
}

static u32 b_walk(u32 *m, int n)                      /* many pages: the TLB */
{
    u32 a = 0, h = 0;
    for (int i = 0; i < n; i++) {
        a = (a * 5 + 1021 + h) & (0x80000 - 1);       /* 2 MB */
        h += m[a]++ + a;
    }
    return h;
}

/* what _s16 has to give, in C: its segment is m */
static u32 model16(u8 *m, u32 n)
{
    u32 dx = 1;
    while (n--) {
        u32 a = (*(u16 *)(m + 0x400) + *(u16 *)(m + 0x100)) & 0xffff;
        *(u16 *)(m + 0x400) = (u16)a;
        memcpy(m + 0x400, m + 0x100, 16);
        dx = (dx + a) & 0xffff;
        u16 *p = (u16 *)(m + 0x100 + (dx & 0xff));
        *p = (u16)(*p + dx);
        dx = (dx << 3 | dx >> 13) & 0xffff;
    }
    return dx;
}
static void user_16(void)
{
    static u8 m[0x500];
    u32 w = model16(m, 1000), g = seg16_run(1000);
    check("16-bit segments", g == w);
    sys(1, 0);
}

static void user_bench(void)
{
    u8 *u = (u8 *)(UBASE + 0x100000);
    begin("sort"); { int *a = (int *)u; for (int i = 0; i < 16384; i++) a[i] = (int)rand_(); end("sort", b_sort(a, 16384)); }
    begin("crc"); end("crc", b_crc(u, 65536));
    begin("calls"); end("calls", b_calls((struct rec *)u, 512, 12000));
    begin("blit"); end("blit", b_blit(u, u + 0x10000, 4000));
    begin("walk"); end("walk", b_walk((u32 *)(UBASE + 0x180000), 300000));
    begin("syscalls"); { u32 r = 0; for (int i = 0; i < 20000; i++) r += sys(3, (u32)i); end("syscalls", r); }
    begin("seg16"); end("seg16", seg16_run(30000));
    begin("switches"); { u32 r = 0; for (int i = 0; i < 4000; i++) r += sys(2, 0); end("switches", r); }
    sys(1, 0);
}

__asm__(".section .start,\"x\"\n.globl _start\n_start: movl $_kboot,%esp; cld; call _kmain\n1: jmp 1b\n.text\n");
u8 kboot_[4096] __attribute__((aligned(16)));
__asm__(".globl _kboot\n.set _kboot, _kboot_ + 4096\n");

void kmain(void)
{
    puts_("guest32\n");
    desc(1, 0, 0xfffff, 0x9a, 0xc);
    desc(2, 0, 0xfffff, 0x92, 0xc);
    desc(3, 0, 0xfffff, 0xfa, 0xc);
    desc(4, 0, 0xfffff, 0xf2, 0xc);
    memset(tss, 0, sizeof tss);
    tss[1] = (u32)kstack + sizeof kstack;
    tss[2] = 0x10;
    tss[25] = 104 << 16;                /* the I/O map: all ports its own */
    tss[26 + 2048] = 0xff;
    desc(5, (u32)tss, sizeof tss - 1, 0x89, 0);
    desc(6, (u32)s16base, 0xffff, 0xfa, 0);
    desc(7, 0x90000, 0xffff, 0xf2, 0);
    desc(8, 0x80000, 0xffff, 0xf2, 0);
    struct __attribute__((packed)) { u16 l; u32 b; } gr = { sizeof gdt - 1, (u32)gdt }, ir = { sizeof idt - 1, (u32)idt };
    __asm__ volatile("lgdt %0; ljmp $8,$1f; 1: movl $0x10,%%eax; movl %%eax,%%ds; movl %%eax,%%es; movl %%eax,%%ss" : : "m"(gr) : "eax");
    for (int i = 0; i < 32; i++) gate(i, t_ud, 0);
    gate(0, t_de, 0); gate(13, t_gp, 0); gate(14, t_pf, 0); gate(32, t_irq, 0); gate(39, t_spur, 0); gate(0x80, t_sys, 3);
    __asm__ volatile("lidt %0; movw $0x28,%%ax; ltr %%ax" : : "m"(ir) : "eax");
    outb(0x20, 0x11); outb(0xa0, 0x11); outb(0x21, 32); outb(0xa1, 40); outb(0x21, 4); outb(0xa1, 2);
    outb(0x21, 1); outb(0xa1, 1); outb(0x21, 0xfe); outb(0xa1, 0xff);
    outb(0x43, 0x34); outb(0x40, 11932 & 0xff); outb(0x40, 11932 >> 8);

    /* the kernel's pages: the first megabyte is ring 3's too (this program) */
    for (u32 i = 0; i < 1024; i++) {
        PT0[i] = i << 12 | (i < 256 ? 7 : 3);
        PT1[i] = (i + 1024) << 12 | 3;
        PD0[i] = PD1[i] = PTA[i] = PTB[i] = 0;
    }
    PD0[0] = PD1[0] = (u32)PT0 | 7;
    PD0[1] = PD1[1] = (u32)PT1 | 3;
    PD0[UBASE >> 22] = (u32)PTA | 7;
    PD1[UBASE >> 22] = (u32)PTB | 7;
    __asm__ volatile("mov %0,%%cr3; mov %%cr0,%%eax; orl $0x80000000,%%eax; mov %%eax,%%cr0; jmp 1f; 1:" : : "r"(PD0) : "eax");
    check("paging on", *(volatile u32 *)PD0 == ((u32)PT0 | 7 | 0x20));
    __asm__ volatile("sti");
    u32 t = ticks;
    while (ticks < t + 3) __asm__ volatile("hlt");
    check("the timer's interrupt", 1);

    skip_len = 2;
    __asm__ volatile("xorl %%edx,%%edx; movl $1,%%eax; xorl %%ecx,%%ecx; divl %%ecx" : : : "eax", "ecx", "edx");
    check("divide error", des == 1);

    /* a page's present bit taken away, and INVLPG's or CR3's effect */
    volatile u32 *hp = (u32 *)0x300000;
    *hp = 77;
    PT0[0x300] = 0x301000 | 3;
    *(volatile u32 *)0x301000 = 88;
    __asm__ volatile("mov %%cr3,%%eax; mov %%eax,%%cr3" : : : "eax");
    check("a page moved", *hp == 88);
    PT0[0x300] = 0x300000 | 3;
    __asm__ volatile("mov %%cr3,%%eax; mov %%eax,%%cr3" : : : "eax");
    check("and back", *hp == 77);

    u32 top = (u32)ustack + sizeof ustack;
    PT0[0x1ff] = 0;                      /* 1ff000h absent, for the last of user_checks */
    __asm__ volatile("mov %%cr3,%%eax; mov %%eax,%%cr3" : : : "eax");
    go_user((u32)user_checks, top, 0x3202);
    check("ring 3 and back", 1);
    go_user((u32)user_ro, top, 0x3202);
    go_user((u32)user_gp, top, 0x0202);
    check("CLI in ring 3", *(volatile u32 *)(UBASE + 4) == 1);
    memcpy((void *)0x9000, (void *)v86_code, (u32)v86_end - (u32)v86_code);
    go_v86();
    check("virtual-8086 mode", v86gps == 201 && last_err == 200 && *(volatile u16 *)0x9200 == 199 + 3);
    memset((void *)0x90000, 0, 0x10000);
    go_user((u32)user_16, top, 0x3202);

    /* self-modifying code: an immediate changed under a loop */
    static u8 smc[8];
    smc[0] = 0xb8; smc[1] = 1; smc[2] = smc[3] = smc[4] = 0; smc[5] = 0xc3;
    u32 sum = 0;
    for (int i = 0; i < 100; i++) {
        smc[1] = (u8)i;
        sum += ((u32 (*)(void))smc)();
    }
    check("code that changes", sum == 4950);

    puts_(fails ? "checks: FAILED\n" : "checks: all ok\n");
    go_user((u32)user_bench, top, 0x3202);
    puts_("ticks "); hex(ticks); puts_("\ndone\n");
    for (;;) __asm__ volatile("hlt");
}
