/*
 * P4OS - DOS: the 286's protected mode.
 *
 * What the 80286 does once PE is set in its machine status word, as
 * Intel's 80286 Programmer's Reference Manual describes it: selectors and
 * the descriptor tables (GDT, LDT, IDT), each segment register's hidden
 * descriptor (xt_cpu_setcache), the four rings, call, interrupt, trap and
 * task gates, the task state segment (44 bytes, the 286's) and the task
 * switch, the exceptions with their error codes, the double fault and the
 * shutdown (on an AT, a reset of the CPU: xt_cpu_reset_request), and
 * LOADALL.
 *
 * The loop (xt_exec.inc) stays as it is in real mode; in protected mode
 * the instructions that load a segment, change the privilege or reach for
 * a table come here. Nothing is changed until every check has passed: a
 * failed one leaves the fault waiting (xt_pm_raise) and returns false, and
 * the loop delivers it from the instruction's start (xt_pm_deliver).
 */
#include "xt.h"

#include <string.h>

#define AX (m->r.w[XR_AX])
#define CX (m->r.w[XR_CX])
#define DX (m->r.w[XR_DX])
#define BX (m->r.w[XR_BX])
#define SP (m->r.w[XR_SP])
#define BP (m->r.w[XR_BP])
#define SI (m->r.w[XR_SI])
#define DI (m->r.w[XR_DI])
#define FL (m->fl)

/* the access rights byte */
#define AR_P(a)      (((a) & 0x80) != 0)
#define AR_DPL(a)    (((a) >> 5) & 3)
#define AR_SEG(a)    (((a) & 0x10) != 0)        /* code or data, not system */
#define AR_CODE(a)   (((a) & 0x18) == 0x18)
#define AR_DATA(a)   (((a) & 0x18) == 0x10)
#define AR_CONF(a)   (AR_CODE(a) && ((a) & 4))
#define AR_READ(a)   (AR_DATA(a) || (AR_CODE(a) && ((a) & 2)))
#define AR_WRITE(a)  (AR_DATA(a) && ((a) & 2))
#define AR_EXPDN(a)  (AR_DATA(a) && ((a) & 4))
#define AR_TYPE(a)   ((a) & 0x1F)                /* with S: 01 TSS, 02 LDT, 03 busy TSS, 04-07 gates */

enum { T_TSS = 1, T_LDT = 2, T_TSS_BUSY = 3, T_CALLGATE = 4, T_TASKGATE = 5, T_INTGATE = 6, T_TRAPGATE = 7 };
enum { EX_DE = 0, EX_DF = 8, EX_TS = 10, EX_NP = 11, EX_SS = 12, EX_GP = 13 };

#define IOPL ((FL >> 12) & 3)

void xt_pm_raise(xt_t *m, int vec, uint16_t err)
{
    if (m->pmfault) return;                         /* the first one */
    m->pmfault = true;
    m->pm_vec = (uint8_t)vec;
    m->pm_err = err;
}

#define FAIL(v, e) do { xt_pm_raise(m, v, (uint16_t)(e)); return false; } while (0)

/* ---------------------------------------------------------------------------
 * Physical memory, descriptors
 * ------------------------------------------------------------------------ */

static uint16_t prw(xt_t *m, uint32_t a) { return xt_rw(m, a & 0xFFFFFF); }
static void pww(xt_t *m, uint32_t a, uint16_t v) { xt_ww(m, a & 0xFFFFFF, v); }

typedef struct {
    uint16_t w0, w1;                /* limit, base 0-15 / a gate's offset, selector */
    uint8_t  b4, ar;                /* base 16-23 / a gate's word count; access rights */
    uint32_t addr;                  /* where it is (the accessed and busy bits) */
} desc_t;

static uint32_t d_base(const desc_t *d) { return d->w1 | (uint32_t)d->b4 << 16; }

/* the descriptor a selector names; false: beyond its table */
static bool desc_get(xt_t *m, uint16_t sel, desc_t *d)
{
    uint32_t tb, tl;
    if (sel & 4) {
        if (!(m->ldt_ar & 0x80) || !(m->ldt_sel & ~3)) return false;
        tb = m->ldt_base;
        tl = m->ldt_limit;
    } else {
        tb = m->gdt_base;
        tl = m->gdt_limit;
    }
    uint32_t i = sel & ~7u;
    if (i + 7 > tl) return false;
    d->addr = tb + i;
    uint32_t a = d->addr & m->amask;
    const uint8_t *p = m->rd[a >> 16];
    if (p && (a & 0xFFFF) <= 0xFFF8) {             /* in RAM: one look */
        p += a & 0xFFFF;
        d->w0 = (uint16_t)(p[0] | p[1] << 8);
        d->w1 = (uint16_t)(p[2] | p[3] << 8);
        d->b4 = p[4];
        d->ar = p[5];
        return true;
    }
    d->w0 = prw(m, d->addr);
    d->w1 = prw(m, d->addr + 2);
    d->b4 = xt_rb(m, (d->addr + 4) & 0xFFFFFF);
    d->ar = xt_rb(m, (d->addr + 5) & 0xFFFFFF);
    return true;
}

/* a code or data segment, now used: its accessed bit */
static void touch(xt_t *m, desc_t *d)
{
    if (AR_SEG(d->ar) && !(d->ar & 1)) {
        d->ar |= 1;
        xt_wb(m, (d->addr + 5) & 0xFFFFFF, d->ar);
    }
}

static void load(xt_t *m, int s, uint16_t sel, desc_t *d)
{
    touch(m, d);
    uint32_t b = d_base(d);
    if (m->base[s] == b && m->slimit[s] == d->w0 && m->sar[s] == d->ar) {
        m->s[s] = sel;                              /* the same segment again: its windows stand */
        return;
    }
    xt_cpu_setcache(m, s, sel, b, d->w0, d->ar);
}

static void load_null(xt_t *m, int s, uint16_t sel)
{
    xt_cpu_setcache(m, s, sel, 0, 0, 0);            /* unusable: any use faults */
}

/* offsets lo .. lo + n - 1 of a segment, all inside it */
static bool fits(uint8_t ar, uint32_t lim, uint32_t lo, uint32_t n)
{
    uint32_t last = lo + n - 1;
    if (last > 0xFFFF) return false;
    if (AR_EXPDN(ar)) return lo > lim;
    return last <= lim;
}

/* ---------------------------------------------------------------------------
 * Segment registers
 * ------------------------------------------------------------------------ */

/* SS for a privilege level: its checks, as a load and a stack switch ask */
static bool check_ss(xt_t *m, uint16_t sel, int rpl_want, desc_t *d, int vec_np, int ext)
{
    if (!(sel & ~3)) FAIL(vec_np == EX_SS ? EX_GP : EX_TS, ext);
    if (!desc_get(m, sel, d)) FAIL(vec_np == EX_SS ? EX_GP : EX_TS, (sel & ~3) | ext);
    if ((sel & 3) != rpl_want || AR_DPL(d->ar) != rpl_want || !AR_WRITE(d->ar))
        FAIL(vec_np == EX_SS ? EX_GP : EX_TS, (sel & ~3) | ext);
    if (!AR_P(d->ar)) FAIL(EX_SS, (sel & ~3) | ext);
    return true;
}

bool xt_pm_load_seg(xt_t *m, int s, uint16_t sel)
{
    desc_t d;
    if (s == XS_SS) {
        if (!check_ss(m, sel, m->cpl, &d, EX_SS, 0)) return false;
        load(m, s, sel, &d);
        return true;
    }
    if (!(sel & ~3)) {                              /* DS, ES: a null selector loads */
        load_null(m, s, sel);
        return true;
    }
    if (!desc_get(m, sel, &d)) FAIL(EX_GP, sel & ~3);
    if (!AR_READ(d.ar)) FAIL(EX_GP, sel & ~3);
    if (!AR_CONF(d.ar)) {
        int need = m->cpl > (sel & 3) ? m->cpl : (sel & 3);
        if (AR_DPL(d.ar) < need) FAIL(EX_GP, sel & ~3);
    }
    if (!AR_P(d.ar)) FAIL(EX_NP, sel & ~3);
    load(m, s, sel, &d);
    return true;
}

/* a code segment for CS at a privilege level */
static void load_cs(xt_t *m, uint16_t sel, desc_t *d, int cpl)
{
    touch(m, d);
    m->cpl = (uint8_t)cpl;
    xt_cpu_setcache(m, XS_CS, (uint16_t)((sel & ~3) | cpl), d_base(d), d->w0, d->ar);
}

/* the stack of a more privileged level, from the TSS */
static bool tss_stack(xt_t *m, int cpl, uint16_t *ss, uint16_t *sp, int ext)
{
    uint32_t o = 2 + (uint32_t)cpl * 4;
    if (o + 3 > m->tr_limit) FAIL(EX_TS, (m->tr_sel & ~3) | ext);
    *sp = prw(m, m->tr_base + o);
    *ss = prw(m, m->tr_base + o + 2);
    return true;
}

/* DS and ES after a return to an outer level: what the new level may not see goes null */
static void outer_data(xt_t *m)
{
    for (int s = 0; s < 4; s += 3) {                /* ES (0), DS (3) */
        uint8_t ar = m->sar[s];
        if (!(ar & 0x80)) continue;
        if ((AR_DATA(ar) || !AR_CONF(ar)) && AR_DPL(ar) < m->cpl) load_null(m, s, 0);
    }
}

/* ---------------------------------------------------------------------------
 * Tasks
 * ------------------------------------------------------------------------ */

enum { TS_JMP, TS_CALL, TS_IRET };

/* a segment register of the new task; its faults are #TS */
static bool task_seg(xt_t *m, int s, uint16_t sel)
{
    desc_t d;
    if (s == XS_CS) {
        if (!(sel & ~3) || !desc_get(m, sel, &d) || !AR_CODE(d.ar)) FAIL(EX_TS, sel & ~3);
        if (AR_CONF(d.ar) ? AR_DPL(d.ar) > (sel & 3) : AR_DPL(d.ar) != (sel & 3)) FAIL(EX_TS, sel & ~3);
        if (!AR_P(d.ar)) FAIL(EX_NP, sel & ~3);
        load_cs(m, sel, &d, sel & 3);
        return true;
    }
    if (s == XS_SS) {
        if (!check_ss(m, sel, m->cpl, &d, EX_TS, 0)) return false;
        load(m, s, sel, &d);
        return true;
    }
    if (!(sel & ~3)) {
        load_null(m, s, sel);
        return true;
    }
    if (!desc_get(m, sel, &d) || !AR_READ(d.ar)) FAIL(EX_TS, sel & ~3);
    if (!AR_CONF(d.ar) && AR_DPL(d.ar) < (m->cpl > (sel & 3) ? m->cpl : (sel & 3))) FAIL(EX_TS, sel & ~3);
    if (!AR_P(d.ar)) FAIL(EX_NP, sel & ~3);
    load(m, s, sel, &d);
    return true;
}

static bool task_switch(xt_t *m, uint16_t nsel, desc_t *nd, int how)
{
    int want = how == TS_IRET ? T_TSS_BUSY : T_TSS;
    if ((nsel & 4) || AR_TYPE(nd->ar) != want) FAIL(EX_GP, nsel & ~3);
    if (nd->w0 < 43) FAIL(EX_TS, nsel & ~3);
    if (!AR_P(nd->ar)) FAIL(EX_NP, nsel & ~3);
    if (m->tr_limit < 43) FAIL(EX_TS, m->tr_sel & ~3);

    /* the old task: its state into its TSS */
    uint32_t ob = m->tr_base;
    uint16_t f = xt_cpu_flags(m);
    if (how == TS_IRET) f &= (uint16_t)~XF_NT;
    pww(m, ob + 0x0E, m->ip);
    pww(m, ob + 0x10, f);
    for (int i = 0; i < 8; i++) pww(m, ob + 0x12 + (uint32_t)i * 2, m->r.w[i]);
    for (int s = 0; s < 4; s++) pww(m, ob + 0x22 + (uint32_t)s * 2, m->s[s]);
    if (how != TS_CALL) {                           /* JMP, IRET: the old one no longer busy */
        desc_t od;
        if (desc_get(m, m->tr_sel, &od)) xt_wb(m, (od.addr + 5) & 0xFFFFFF, (uint8_t)(od.ar & ~2));
    }
    uint32_t nb = d_base(nd);
    if (how == TS_CALL) pww(m, nb, m->tr_sel);      /* the back link */
    if (how != TS_IRET) {
        nd->ar |= 2;                                /* busy */
        xt_wb(m, (nd->addr + 5) & 0xFFFFFF, nd->ar);
    }
    m->tr_sel = nsel;
    m->tr_base = nb;
    m->tr_limit = nd->w0;
    m->tr_ar = nd->ar;

    /* the new task's state */
    m->ip = prw(m, nb + 0x0E);
    uint16_t nf = prw(m, nb + 0x10);
    if (how == TS_CALL) nf |= XF_NT;
    m->fl = (uint16_t)(nf & 0x7FD5);
    m->lop = 0;
    for (int i = 0; i < 8; i++) m->r.w[i] = prw(m, nb + 0x12 + (uint32_t)i * 2);
    m->msw |= XMSW_TS;

    uint16_t ldt = prw(m, nb + 0x2A);
    if (ldt & ~3) {
        desc_t ld;
        if ((ldt & 4) || !desc_get(m, ldt, &ld) || AR_TYPE(ld.ar) != T_LDT) FAIL(EX_TS, ldt & ~3);
        if (!AR_P(ld.ar)) FAIL(EX_TS, ldt & ~3);
        m->ldt_sel = ldt;
        m->ldt_base = d_base(&ld);
        m->ldt_limit = ld.w0;
        m->ldt_ar = ld.ar;
    } else {
        m->ldt_sel = ldt;
        m->ldt_ar = 0;
    }
    uint16_t es = prw(m, nb + 0x22), cs = prw(m, nb + 0x24), ss = prw(m, nb + 0x26), ds = prw(m, nb + 0x28);
    /* the selectors first (a fault in the new task shows them), then the descriptors */
    m->s[XS_ES] = es;
    m->s[XS_CS] = cs;
    m->s[XS_SS] = ss;
    m->s[XS_DS] = ds;
    m->cpl = (uint8_t)(cs & 3);
    if (!task_seg(m, XS_CS, cs) || !task_seg(m, XS_SS, ss) || !task_seg(m, XS_ES, es) || !task_seg(m, XS_DS, ds))
        return false;
    return true;
}

/* ---------------------------------------------------------------------------
 * Far jumps and calls, returns
 * ------------------------------------------------------------------------ */

bool xt_pm_far(xt_t *m, uint16_t sel, uint16_t off, bool call)
{
    desc_t d;
    if (!(sel & ~3)) FAIL(EX_GP, 0);
    if (!desc_get(m, sel, &d)) FAIL(EX_GP, sel & ~3);
    int rpl = sel & 3, cpl = m->cpl;

    if (AR_CODE(d.ar)) {
        if (AR_CONF(d.ar) ? AR_DPL(d.ar) > cpl : (rpl > cpl || AR_DPL(d.ar) != cpl)) FAIL(EX_GP, sel & ~3);
        if (!AR_P(d.ar)) FAIL(EX_NP, sel & ~3);
        if (off > d.w0) FAIL(EX_GP, 0);
        if (call) {
            uint16_t nsp = (uint16_t)(SP - 4);
            if (!fits(m->sar[XS_SS], m->slimit[XS_SS], nsp, 4)) FAIL(EX_SS, 0);
            pww(m, m->base[XS_SS] + nsp + 2, m->s[XS_CS]);
            pww(m, m->base[XS_SS] + nsp, m->ip);
            SP = nsp;
        }
        load_cs(m, sel, &d, cpl);
        m->ip = off;
        return true;
    }
    if (AR_SEG(d.ar)) FAIL(EX_GP, sel & ~3);        /* data */

    switch (AR_TYPE(d.ar)) {
    case T_TSS:
        if (AR_DPL(d.ar) < (cpl > rpl ? cpl : rpl)) FAIL(EX_GP, sel & ~3);
        return task_switch(m, sel, &d, call ? TS_CALL : TS_JMP);
    case T_TASKGATE: {
        if (AR_DPL(d.ar) < (cpl > rpl ? cpl : rpl)) FAIL(EX_GP, sel & ~3);
        if (!AR_P(d.ar)) FAIL(EX_NP, sel & ~3);
        desc_t t;
        uint16_t ts = d.w1;
        if ((ts & 4) || !desc_get(m, ts, &t)) FAIL(EX_GP, ts & ~3);
        return task_switch(m, ts, &t, call ? TS_CALL : TS_JMP);
    }
    case T_CALLGATE: {
        if (AR_DPL(d.ar) < (cpl > rpl ? cpl : rpl)) FAIL(EX_GP, sel & ~3);
        if (!AR_P(d.ar)) FAIL(EX_NP, sel & ~3);
        uint16_t csel = d.w1, goff = d.w0;
        int count = d.b4 & 31;
        desc_t c;
        if (!(csel & ~3)) FAIL(EX_GP, 0);
        if (!desc_get(m, csel, &c) || !AR_CODE(c.ar) || AR_DPL(c.ar) > cpl) FAIL(EX_GP, csel & ~3);
        if (!AR_P(c.ar)) FAIL(EX_NP, csel & ~3);
        if (goff > c.w0) FAIL(EX_GP, 0);
        int dpl = AR_DPL(c.ar);
        if (!call) {                                /* a jump: no change of level */
            if (!AR_CONF(c.ar) && dpl != cpl) FAIL(EX_GP, csel & ~3);
            load_cs(m, csel, &c, cpl);
            m->ip = goff;
            return true;
        }
        if (!AR_CONF(c.ar) && dpl < cpl) {
            /* inward: the new level's stack from the TSS, the parameters copied */
            uint16_t nss, nsp;
            desc_t sd;
            if (!tss_stack(m, dpl, &nss, &nsp, 0)) return false;
            if (!check_ss(m, nss, dpl, &sd, EX_TS, 0)) return false;
            uint32_t need = 8 + (uint32_t)count * 2;
            uint16_t top = (uint16_t)(nsp - need);
            if (!fits(sd.ar, sd.w0, top, need)) FAIL(EX_SS, nss & ~3);
            if (count && !fits(m->sar[XS_SS], m->slimit[XS_SS], SP, (uint32_t)count * 2)) FAIL(EX_SS, 0);
            uint32_t nb = d_base(&sd), ob = m->base[XS_SS];
            uint16_t p = (uint16_t)(nsp - 2);
            pww(m, nb + p, m->s[XS_SS]);
            p = (uint16_t)(p - 2);
            pww(m, nb + p, SP);
            for (int i = count - 1; i >= 0; i--) {  /* the same order as on the caller's stack */
                p = (uint16_t)(p - 2);
                pww(m, nb + p, prw(m, ob + (uint16_t)(SP + i * 2)));
            }
            p = (uint16_t)(p - 2);
            pww(m, nb + p, m->s[XS_CS]);
            p = (uint16_t)(p - 2);
            pww(m, nb + p, m->ip);
            touch(m, &sd);
            m->cpl = (uint8_t)dpl;
            xt_cpu_setcache(m, XS_SS, nss, nb, sd.w0, sd.ar);
            SP = p;
            load_cs(m, csel, &c, dpl);
            m->ip = goff;
            return true;
        }
        uint16_t nsp = (uint16_t)(SP - 4);          /* the same level */
        if (!fits(m->sar[XS_SS], m->slimit[XS_SS], nsp, 4)) FAIL(EX_SS, 0);
        pww(m, m->base[XS_SS] + nsp + 2, m->s[XS_CS]);
        pww(m, m->base[XS_SS] + nsp, m->ip);
        SP = nsp;
        load_cs(m, csel, &c, cpl);
        m->ip = goff;
        return true;
    }
    default:
        FAIL(EX_GP, sel & ~3);
    }
}

/* RETF n and IRET's common part: CS:IP (and FLAGS) at SS:SP, maybe SS:SP
 * of an outer level after them */
static bool far_return(xt_t *m, uint16_t n, bool iret)
{
    uint32_t words = iret ? 3 : 2;
    if (!fits(m->sar[XS_SS], m->slimit[XS_SS], SP, words * 2)) FAIL(EX_SS, 0);
    uint32_t sb = m->base[XS_SS];
    uint16_t nip = prw(m, sb + SP), ncs = prw(m, sb + (uint16_t)(SP + 2));
    uint16_t nfl = iret ? prw(m, sb + (uint16_t)(SP + 4)) : 0;
    desc_t c;
    int rpl = ncs & 3;
    if (!(ncs & ~3)) FAIL(EX_GP, 0);
    if (!desc_get(m, ncs, &c) || !AR_CODE(c.ar) || rpl < m->cpl) FAIL(EX_GP, ncs & ~3);
    if (AR_CONF(c.ar) ? AR_DPL(c.ar) > rpl : AR_DPL(c.ar) != rpl) FAIL(EX_GP, ncs & ~3);
    if (!AR_P(c.ar)) FAIL(EX_NP, ncs & ~3);
    if (nip > c.w0) FAIL(EX_GP, 0);
    int old_cpl = m->cpl;
    uint16_t after = (uint16_t)(SP + words * 2 + n);
    if (rpl == old_cpl) {
        load_cs(m, ncs, &c, rpl);
        m->ip = nip;
        SP = after;
    } else {
        /* outward: the outer level's SS:SP follows */
        if (!fits(m->sar[XS_SS], m->slimit[XS_SS], after, 4)) FAIL(EX_SS, 0);
        uint16_t nsp = prw(m, sb + after), nss = prw(m, sb + (uint16_t)(after + 2));
        desc_t sd;
        if (!check_ss(m, nss, rpl, &sd, EX_SS, 0)) return false;
        load_cs(m, ncs, &c, rpl);
        m->ip = nip;
        touch(m, &sd);
        xt_cpu_setcache(m, XS_SS, nss, d_base(&sd), sd.w0, sd.ar);
        SP = (uint16_t)(nsp + n);
        outer_data(m);
    }
    if (iret) {
        /* IOPL only at level 0, IF where the level may (the old level's) */
        uint16_t keep = 0;
        if (old_cpl > 0) keep |= XF_IOPL;
        if (old_cpl > IOPL) keep |= XF_IF;
        m->fl = (uint16_t)(((nfl & 0x7FD5) & ~keep) | (m->fl & keep));
        m->lop = 0;
    }
    return true;
}

bool xt_pm_retf(xt_t *m, uint16_t n)
{
    return far_return(m, n, false);
}

bool xt_pm_iret(xt_t *m)
{
    if (FL & XF_NT) {                               /* back to the task that called */
        uint16_t back = prw(m, m->tr_base);
        desc_t d;
        if ((back & 4) || !desc_get(m, back, &d)) FAIL(EX_TS, back & ~3);
        return task_switch(m, back, &d, TS_IRET);
    }
    return far_return(m, 0, true);
}

void xt_pm_popf(xt_t *m, uint16_t f)
{
    uint16_t keep = 0;
    if (m->cpl > 0) keep |= XF_IOPL;
    if (m->cpl > IOPL) keep |= XF_IF;
    xt_cpu_flags(m);                                /* the lazy ones settled */
    m->fl = (uint16_t)(((f & 0x7FD5) & ~keep) | (m->fl & keep));
    m->lop = 0;
}

/* ---------------------------------------------------------------------------
 * Interrupts and exceptions
 * ------------------------------------------------------------------------ */

/* src: 0 INT n (the gate's DPL asked), 1 an IRQ, a trap or an exception */
static bool pm_int(xt_t *m, uint8_t vec, int src, bool has_err, uint16_t err)
{
    int ext = src ? 1 : 0;
    uint32_t i = (uint32_t)vec * 8;
    uint16_t gerr = (uint16_t)(i + 2 + ext);
    if (i + 7 > m->idt_limit) FAIL(EX_GP, gerr);
    uint32_t g = m->idt_base + i;
    uint16_t goff = prw(m, g), gsel = prw(m, g + 2);
    uint8_t gar = xt_rb(m, (g + 5) & 0xFFFFFF);
    int type = AR_TYPE(gar);
    if (type != T_TASKGATE && type != T_INTGATE && type != T_TRAPGATE) FAIL(EX_GP, gerr);
    if (src == 0 && AR_DPL(gar) < m->cpl) FAIL(EX_GP, gerr);
    if (!AR_P(gar)) FAIL(EX_NP, gerr);

    if (type == T_TASKGATE) {
        desc_t t;
        if ((gsel & 4) || !desc_get(m, gsel, &t)) FAIL(EX_TS, (gsel & ~3) | ext);
        if (!task_switch(m, gsel, &t, TS_CALL)) return false;
        if (has_err) {
            uint16_t nsp = (uint16_t)(SP - 2);
            if (!fits(m->sar[XS_SS], m->slimit[XS_SS], nsp, 2)) FAIL(EX_SS, ext);
            pww(m, m->base[XS_SS] + nsp, err);
            SP = nsp;
        }
        return true;
    }

    desc_t c;
    if (!(gsel & ~3)) FAIL(EX_GP, ext);
    if (!desc_get(m, gsel, &c) || !AR_CODE(c.ar) || AR_DPL(c.ar) > m->cpl) FAIL(EX_GP, (gsel & ~3) | ext);
    if (!AR_P(c.ar)) FAIL(EX_NP, (gsel & ~3) | ext);
    if (goff > c.w0) FAIL(EX_GP, ext);
    uint16_t f = xt_cpu_flags(m);
    uint32_t n = has_err ? 8 : 6;
    int dpl = AR_DPL(c.ar);
    if (!AR_CONF(c.ar) && dpl < m->cpl) {
        uint16_t nss, nsp;
        desc_t sd;
        if (!tss_stack(m, dpl, &nss, &nsp, ext)) return false;
        if (!check_ss(m, nss, dpl, &sd, EX_TS, ext)) return false;
        uint16_t top = (uint16_t)(nsp - n - 4);
        if (!fits(sd.ar, sd.w0, top, n + 4)) FAIL(EX_SS, (nss & ~3) | ext);
        uint32_t nb = d_base(&sd);
        uint16_t p = nsp;
        p = (uint16_t)(p - 2); pww(m, nb + p, m->s[XS_SS]);
        p = (uint16_t)(p - 2); pww(m, nb + p, SP);
        p = (uint16_t)(p - 2); pww(m, nb + p, f);
        p = (uint16_t)(p - 2); pww(m, nb + p, m->s[XS_CS]);
        p = (uint16_t)(p - 2); pww(m, nb + p, m->ip);
        if (has_err) { p = (uint16_t)(p - 2); pww(m, nb + p, err); }
        touch(m, &sd);
        m->cpl = (uint8_t)dpl;
        xt_cpu_setcache(m, XS_SS, nss, nb, sd.w0, sd.ar);
        SP = p;
        load_cs(m, gsel, &c, dpl);
    } else {
        uint16_t top = (uint16_t)(SP - n);
        if (!fits(m->sar[XS_SS], m->slimit[XS_SS], top, n)) FAIL(EX_SS, ext);
        uint32_t sb = m->base[XS_SS];
        uint16_t p = SP;
        p = (uint16_t)(p - 2); pww(m, sb + p, f);
        p = (uint16_t)(p - 2); pww(m, sb + p, m->s[XS_CS]);
        p = (uint16_t)(p - 2); pww(m, sb + p, m->ip);
        if (has_err) { p = (uint16_t)(p - 2); pww(m, sb + p, err); }
        SP = p;
        load_cs(m, gsel, &c, m->cpl);
    }
    m->ip = goff;
    m->fl &= (uint16_t)~(XF_TF | XF_NT);
    if (type == T_INTGATE) m->fl &= (uint16_t)~XF_IF;
    return true;
}

bool xt_pm_int_soft(xt_t *m, uint8_t vec)
{

    return pm_int(m, vec, 0, false, 0);
}

void xt_pm_interrupt(xt_t *m, uint8_t vec)
{
    pm_int(m, vec, 1, false, 0);                    /* a failure waits, as any fault */
}

static bool contributory(int v) { return v == EX_DE || (v >= EX_TS && v <= EX_GP); }

/* The waiting fault, delivered from m->ip (the instruction's start); one
 * that comes while delivering it makes a double fault, and a third the
 * shutdown: an AT's motherboard resets the CPU. */
#ifdef XT_HOST
#include <stdio.h>
#include <stdlib.h>
#define PMLOG(...) do { if (getenv("XT_PMLOG")) fprintf(stderr, __VA_ARGS__); } while (0)
#else
#define PMLOG(...) do { } while (0)
#endif

void xt_pm_deliver(xt_t *m)
{
    int vec = m->pm_vec;
    uint16_t err = m->pm_err;
    PMLOG("pm: exception %02X err %04X at %04X:%04X cpl %d\n", vec, err, m->s[XS_CS], m->ip, m->cpl);
    m->pmfault = false;
    for (int round = 0; round < 3; round++) {
        bool has_err = vec == EX_DF || (vec >= EX_TS && vec <= EX_GP);
        if (pm_int(m, (uint8_t)vec, 1, has_err, err)) return;
        int v2 = m->pm_vec;
        uint16_t e2 = m->pm_err;
        m->pmfault = false;
        if (vec == EX_DF) break;
        if (contributory(vec) && contributory(v2)) {
            vec = EX_DF;
            err = 0;
        } else {
            vec = v2;
            err = e2;
        }
    }
    m->pmfault = false;
    PMLOG("pm: shutdown\n");
    xt_cpu_reset_request(m);                        /* shutdown */
}

/* ---------------------------------------------------------------------------
 * The system instructions (0F 00, 0F 02, 0F 03, ARPL's partners)
 * ------------------------------------------------------------------------ */

bool xt_pm_lldt(xt_t *m, uint16_t sel)
{
    if (!(sel & ~3)) {
        m->ldt_sel = sel;
        m->ldt_ar = 0;
        return true;
    }
    desc_t d;
    if ((sel & 4) || !desc_get(m, sel, &d) || AR_TYPE(d.ar) != T_LDT) FAIL(EX_GP, sel & ~3);
    if (!AR_P(d.ar)) FAIL(EX_NP, sel & ~3);
    m->ldt_sel = sel;
    m->ldt_base = d_base(&d);
    m->ldt_limit = d.w0;
    m->ldt_ar = d.ar;
    return true;
}

bool xt_pm_ltr(xt_t *m, uint16_t sel)
{
    desc_t d;
    if (!(sel & ~3)) FAIL(EX_GP, 0);
    if ((sel & 4) || !desc_get(m, sel, &d) || AR_TYPE(d.ar) != T_TSS) FAIL(EX_GP, sel & ~3);
    if (!AR_P(d.ar)) FAIL(EX_NP, sel & ~3);
    d.ar |= 2;                                      /* busy */
    xt_wb(m, (d.addr + 5) & 0xFFFFFF, d.ar);
    m->tr_sel = sel;
    m->tr_base = d_base(&d);
    m->tr_limit = d.w0;
    m->tr_ar = d.ar;
    return true;
}

/* LAR, LSL, VERR, VERW: may this level see the descriptor? (no faults) */
static bool visible(xt_t *m, uint16_t sel, desc_t *d)
{
    if (!(sel & ~3) || !desc_get(m, sel, d)) return false;
    if (AR_CONF(d->ar)) return true;
    int need = m->cpl > (sel & 3) ? m->cpl : (sel & 3);
    return AR_DPL(d->ar) >= need;
}

/* what: 0 LAR, 1 LSL, 2 VERR, 3 VERW; false: ZF clear */
bool xt_pm_probe(xt_t *m, uint16_t sel, int what, uint16_t *out)
{
    desc_t d;
    if (!visible(m, sel, &d)) return false;
    int t = AR_TYPE(d.ar);
    switch (what) {
    case 0:                                         /* LAR: segments, TSS, LDT, gates */
        if (!AR_SEG(d.ar) && (t < 1 || t > 7)) return false;
        *out = (uint16_t)(d.ar << 8);
        return true;
    case 1:                                         /* LSL: segments, TSS, LDT */
        if (!AR_SEG(d.ar) && t != T_TSS && t != T_LDT && t != T_TSS_BUSY) return false;
        *out = d.w0;
        return true;
    case 2: return AR_READ(d.ar);
    default: return AR_WRITE(d.ar);
    }
}

/* ---------------------------------------------------------------------------
 * INT 15h AH=89h: into protected mode by the BIOS
 * ------------------------------------------------------------------------ */

/* The caller's GDT at gdt (linear): 08h itself, 10h the IDT, 18h DS, 20h
 * ES, 28h SS, 30h CS, 38h the BIOS's own. The PICs' vectors moved to irq0
 * and irq8, A20 on, PE set, the segments loaded, and back to the caller
 * with CS 30h at its own IP, interrupts off: the INT's frame is taken off
 * the real-mode stack here (the ROM's IRET after it never runs). */
bool xt_pm_bios_enter(xt_t *m, uint32_t gdt, uint8_t irq0, uint8_t irq8)
{
    uint32_t sb = m->base[XS_SS];
    uint16_t ip = prw(m, sb + SP), fl = prw(m, sb + (uint16_t)(SP + 4));
    m->gdt_limit = prw(m, gdt + 0x08);
    m->gdt_base = prw(m, gdt + 0x0A) | (uint32_t)xt_rb(m, (gdt + 0x0C) & 0xFFFFFF) << 16;
    m->idt_limit = prw(m, gdt + 0x10);
    m->idt_base = prw(m, gdt + 0x12) | (uint32_t)xt_rb(m, (gdt + 0x14) & 0xFFFFFF) << 16;
    /* the PICs from their new vectors, the masks kept */
    uint8_t mask0 = xt_in(m, 0x21), mask1 = xt_in(m, 0xA1);
    xt_out(m, 0x20, 0x11); xt_out(m, 0x21, irq0); xt_out(m, 0x21, 0x04); xt_out(m, 0x21, 0x01);
    xt_out(m, 0xA0, 0x11); xt_out(m, 0xA1, irq8); xt_out(m, 0xA1, 0x02); xt_out(m, 0xA1, 0x01);
    xt_out(m, 0x21, mask0);
    xt_out(m, 0xA1, mask1);
    xt_set_a20(m, true);
    SP = (uint16_t)(SP + 6);
    m->msw |= XMSW_PE;
    m->pm = true;
    m->cpl = 0;
    xt_cpu_flags(m);                                /* the lazy flags settled */
    m->fl = (uint16_t)((fl & 0x7FD5 & ~(XF_IF | XF_CF)));
    m->r.b[1] = 0;                                  /* AH: done */
    desc_t c;
    if (!desc_get(m, 0x30, &c) || !AR_CODE(c.ar)) FAIL(EX_GP, 0x30);
    if (!xt_pm_load_seg(m, XS_DS, 0x18) || !xt_pm_load_seg(m, XS_ES, 0x20) || !xt_pm_load_seg(m, XS_SS, 0x28))
        return false;
    load_cs(m, 0x30, &c, 0);
    m->ip = ip;
    return true;
}

/* ---------------------------------------------------------------------------
 * LOADALL (0F 05): the whole CPU from 800h, the descriptors' hidden parts
 * included. HIMEM.SYS and RAMDRIVE.SYS reach the extended memory with it
 * on a 286, from real mode.
 * ------------------------------------------------------------------------ */

static void la_cache(xt_t *m, uint32_t a, uint32_t *base, uint16_t *limit, uint8_t *ar)
{
    *base = xt_rb(m, a) | (uint32_t)xt_rb(m, a + 1) << 8 | (uint32_t)xt_rb(m, a + 2) << 16;
    *ar = xt_rb(m, a + 3);
    *limit = prw(m, a + 4);
}

void xt_pm_loadall(xt_t *m)
{
    uint16_t msw = prw(m, 0x806);
    m->msw = (uint16_t)((m->msw & XMSW_PE) | (msw & 0x0F));
    m->pm = (m->msw & XMSW_PE) != 0;
    m->tr_sel = prw(m, 0x816);
    m->fl = (uint16_t)(prw(m, 0x818) & (m->pm ? 0x7FD5 : 0x0FD5));
    m->lop = 0;
    m->ip = prw(m, 0x81A);
    m->ldt_sel = prw(m, 0x81C);
    static const uint16_t SEG_AT[4] = { 0x824, 0x822, 0x820, 0x81E };     /* ES CS SS DS */
    static const uint16_t CACHE_AT[4] = { 0x836, 0x83C, 0x842, 0x848 };
    static const int REG_AT[8] = { 0x834, 0x832, 0x830, 0x82E, 0x82C, 0x82A, 0x828, 0x826 };
    for (int i = 0; i < 8; i++) m->r.w[i] = prw(m, (uint32_t)REG_AT[i]);
    for (int s = 0; s < 4; s++) {
        uint32_t b;
        uint16_t l;
        uint8_t ar;
        la_cache(m, CACHE_AT[s], &b, &l, &ar);
        xt_cpu_setcache(m, s, prw(m, SEG_AT[s]), b, l, ar);
    }
    uint8_t ar;
    la_cache(m, 0x84E, &m->gdt_base, &m->gdt_limit, &ar);
    la_cache(m, 0x854, &m->ldt_base, &m->ldt_limit, &m->ldt_ar);
    la_cache(m, 0x85A, &m->idt_base, &m->idt_limit, &ar);
    la_cache(m, 0x860, &m->tr_base, &m->tr_limit, &m->tr_ar);
    m->cpl = (uint8_t)(m->pm ? (m->sar[XS_SS] >> 5) & 3 : 0);
}
