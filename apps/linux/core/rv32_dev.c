/*
 * P4OS - Linux: the machine around the hart. The SBI the kernel calls, the
 * timer, the PLIC, the UART, the RTC and where each device's registers
 * are. Modelled on semu's (main.c, plic.c, uart.c; MIT), with a 16550A's
 * FIFO instead of a plain 8250 (the kernel then writes sixteen characters
 * an interrupt, not one).
 */
#include "rv32_priv.h"

/* ---- the clock ---- */

static uint64_t host_us(rv32_t *m) { return m->host.now_us(m->host.user); }

uint64_t rv32_time(rv32_t *m)
{
    if (m->time_host_us == UINT64_MAX) return m->time_base;        /* held */
    return m->time_base + (host_us(m) - m->time_host_us) * (RV_TIMEBASE / 1000000u);
}

void rv32_clock_hold(rv32_t *m, bool hold)
{
    if (hold) {
        if (m->time_host_us == UINT64_MAX) return;
        m->time_base = rv32_time(m);
        m->time_host_us = UINT64_MAX;
    } else if (m->time_host_us == UINT64_MAX) {
        m->time_host_us = host_us(m);
    }
}

uint32_t rv32_timer_wait_us(rv32_t *m)
{
    uint64_t t = rv32_time(m);
    if (t >= m->timecmp) return 0;
    uint64_t d = (m->timecmp - t) / (RV_TIMEBASE / 1000000u);
    return d > 0xFFFFFFF0u ? UINT32_MAX : (uint32_t)d + 1;
}

/* ---- the PLIC ---- */

void rv32_plic_update(rv32_t *m)
{
    rv32_plic_t *p = &m->plic;
    p->pending |= p->level & ~p->claimed;
    uint32_t act = p->pending & p->enable;
    bool on = false;
    while (act) {
        int s = rv32_ctz(act);
        act &= act - 1;
        if (p->prio[s] > p->threshold) {
            on = true;
            break;
        }
    }
    if (on) m->sip |= IP_SEI;
    else m->sip &= ~IP_SEI;
}

void rv32_plic_set(rv32_t *m, int src, bool level)
{
    uint32_t b = 1u << src;
    if (level == !!(m->plic.level & b)) return;
    if (level) m->plic.level |= b;
    else m->plic.level &= ~b;
    rv32_plic_update(m);
}

static uint32_t plic_claim(rv32_t *m)
{
    rv32_plic_t *p = &m->plic;
    uint32_t act = p->pending & p->enable;
    int best = 0, bp = (int)p->threshold;
    while (act) {
        int s = rv32_ctz(act);
        act &= act - 1;
        if (p->prio[s] > bp) {
            best = s;
            bp = p->prio[s];
        }
    }
    if (best) {
        p->pending &= ~(1u << best);
        p->claimed |= 1u << best;
    }
    rv32_plic_update(m);
    return (uint32_t)best;
}

static bool plic_read(rv32_t *m, uint32_t off, uint32_t *v)
{
    rv32_plic_t *p = &m->plic;
    if (off < 0x80) *v = p->prio[off >> 2];
    else if (off == 0x1000) *v = p->pending;
    else if (off == 0x2000) *v = p->enable;
    else if (off == 0x200000) *v = p->threshold;
    else if (off == 0x200004) *v = plic_claim(m);
    else if (off < 0x4000000) *v = 0;
    else return false;
    return true;
}

static bool plic_write(rv32_t *m, uint32_t off, uint32_t v)
{
    rv32_plic_t *p = &m->plic;
    if (off < 0x80) p->prio[off >> 2] = (off >> 2) ? (uint8_t)(v & 7) : 0;
    else if (off == 0x2000) p->enable = v & ~1u;
    else if (off == 0x200000) p->threshold = v & 7;
    else if (off == 0x200004) {
        if (v < 32) p->claimed &= ~(1u << v);
    } else if (off >= 0x4000000) return false;
    rv32_plic_update(m);
    return true;
}

/* ---- the UART: a 16550A whose characters leave at once ---- */

void rv32_uart_flush(rv32_t *m)
{
    if (m->uout_n && m->host.uart_out) m->host.uart_out(m->host.user, m->uout, m->uout_n);
    m->uout_n = 0;
}

static void uart_update(rv32_t *m)
{
    rv32_uart_t *u = &m->uart;
    bool rx = u->in_r != u->in_w && (u->ier & 1);
    bool tx = u->thre_ip && (u->ier & 2);
    rv32_plic_set(m, IRQ_UART, rx || tx);
}

size_t rv32_uart_in_space(const rv32_t *m)
{
    const rv32_uart_t *u = &m->uart;
    return (size_t)(RV_UART_IN - 1 - (uint16_t)(u->in_w - u->in_r) % RV_UART_IN);
}

size_t rv32_uart_in(rv32_t *m, const uint8_t *d, size_t n)
{
    rv32_uart_t *u = &m->uart;
    size_t k = 0;
    while (k < n && rv32_uart_in_space(m)) {
        u->in[u->in_w % RV_UART_IN] = d[k++];
        u->in_w = (uint16_t)((u->in_w + 1) % RV_UART_IN);
    }
    uart_update(m);
    return k;
}

static uint32_t uart_read(rv32_t *m, uint32_t off)
{
    rv32_uart_t *u = &m->uart;
    bool dlab = u->lcr & 0x80;
    uint32_t v = 0;
    switch (off) {
    case 0:
        if (dlab) v = u->dll;
        else if (u->in_r != u->in_w) {
            v = u->in[u->in_r];
            u->in_r = (uint16_t)((u->in_r + 1) % RV_UART_IN);
        }
        break;
    case 1: v = dlab ? u->dlm : u->ier; break;
    case 2: {
        bool rx = u->in_r != u->in_w && (u->ier & 1);
        if (rx) v = 0x04;
        else if (u->thre_ip && (u->ier & 2)) {
            v = 0x02;
            u->thre_ip = 0;
        } else v = 0x01;
        if (u->fcr & 1) v |= 0xC0;
        break;
    }
    case 3: v = u->lcr; break;
    case 4: v = u->mcr; break;
    case 5: v = 0x60 | (u->in_r != u->in_w ? 1 : 0); break;
    case 6: v = 0xB0; break;
    case 7: v = u->scr; break;
    }
    uart_update(m);
    return v;
}

static void uart_write(rv32_t *m, uint32_t off, uint8_t v)
{
    rv32_uart_t *u = &m->uart;
    bool dlab = u->lcr & 0x80;
    switch (off) {
    case 0:
        if (dlab) u->dll = v;
        else {
            if (m->uout_n >= sizeof m->uout) rv32_uart_flush(m);
            m->uout[m->uout_n++] = v;
            u->thre_ip = 1;
        }
        break;
    case 1:
        if (dlab) u->dlm = v;
        else {
            /* the transmitter is always empty: enabling its interrupt
             * raises it, as a 16550 does */
            if ((v & 2) && !(u->ier & 2)) u->thre_ip = 1;
            u->ier = v & 0x0F;
        }
        break;
    case 2:
        u->fcr = v;
        if (v & 2) u->in_r = u->in_w;               /* clear the receiver */
        break;
    case 3: u->lcr = v; break;
    case 4: u->mcr = v; break;
    case 7: u->scr = v; break;
    }
    uart_update(m);
}

/* ---- the RTC (Goldfish's): nanoseconds since 1970 ---- */

static uint64_t rtc_ns(rv32_t *m)
{
    uint32_t s = m->host.unix_time ? m->host.unix_time(m->host.user) : 0;
    uint64_t us = host_us(m) % 1000000u;
    return (uint64_t)s * 1000000000u + us * 1000u;
}

/* ---- where the registers are ---- */

bool rv32_mmio_read(rv32_t *m, uint32_t pa, int size, uint32_t *v)
{
    if (pa < RV_MMIO_BASE) return false;
    uint32_t off = pa - RV_MMIO_BASE;
    switch (off >> 20) {
    case 0x00: case 0x01: case 0x02: case 0x03:
        if (size != 4) return false;
        return plic_read(m, off, v);
    case 0x40:
        *v = uart_read(m, off & 0xFFFFF);
        return true;
    case 0x41:
    case 0x42:
    case 0x44: {
        /* registers are words; the config space is read in any size */
        uint32_t r = off & 0xFFFFF, w;
        if (size != 4 && r < 0x100) return false;
        uint32_t dev = off >> 20;
        bool ok = dev == 0x41 ? rv32_net_read(m, r & ~3u, &w)
                  : dev == 0x42 ? rv32_blk_read(m, r & ~3u, &w) : rv32_con_read(m, r & ~3u, &w);
        if (!ok) return false;
        w >>= 8 * (r & 3);
        *v = size == 4 ? w : size == 2 ? (w & 0xFFFF) : (w & 0xFF);
        return true;
    }
    case 0x43: {
        if (size != 4) return false;
        uint32_t r = off & 0xFFFFF;
        if (r == 0x00) {
            uint64_t ns = rtc_ns(m);
            m->rtc_hi = (uint32_t)(ns >> 32);
            *v = (uint32_t)ns;
        } else if (r == 0x04) *v = m->rtc_hi;
        else *v = 0;
        return true;
    }
    }
    return false;
}

bool rv32_mmio_write(rv32_t *m, uint32_t pa, int size, uint32_t v)
{
    if (pa < RV_MMIO_BASE) return false;
    uint32_t off = pa - RV_MMIO_BASE;
    switch (off >> 20) {
    case 0x00: case 0x01: case 0x02: case 0x03:
        if (size != 4) return false;
        return plic_write(m, off, v);
    case 0x40:
        uart_write(m, off & 0xFFFFF, (uint8_t)v);
        return true;
    case 0x41:
    case 0x42:
    case 0x44: {
        uint32_t r = off & 0xFFFFF, dev = off >> 20;
        if (size != 4) return r >= 0x100;
        return dev == 0x41 ? rv32_net_write(m, r, v) : dev == 0x42 ? rv32_blk_write(m, r, v) : rv32_con_write(m, r, v);
    }
    case 0x43:
        return true;                                /* no alarms */
    }
    return false;
}

/* ---- the SBI ---- */

enum {
    SBI_OK = 0, SBI_ERR_FAILED = -1, SBI_ERR_NOT_SUPPORTED = -2, SBI_ERR_INVALID_PARAM = -3,
};
#define EID_BASE   0x10
#define EID_TIME   0x54494D45
#define EID_IPI    0x735049
#define EID_RFENCE 0x52464E43
#define EID_HSM    0x48534D
#define EID_SRST   0x53525354

static void set_timer(rv32_t *m, uint32_t lo, uint32_t hi)
{
    m->timecmp = ((uint64_t)hi << 32) | lo;
    m->sip &= ~IP_STI;
}

void rv32_sbi(rv32_t *m)
{
    uint32_t *x = m->x;
    uint32_t eid = x[17], fid = x[16], a0 = x[10], a1 = x[11];
    int32_t err = SBI_OK;
    uint32_t val = 0;
    switch (eid) {
    case 0x00:                                      /* legacy set_timer */
        set_timer(m, a0, a1);
        x[10] = 0;
        return;
    case 0x01: {                                    /* legacy console_putchar */
        if (m->uout_n >= sizeof m->uout) rv32_uart_flush(m);
        m->uout[m->uout_n++] = (uint8_t)a0;
        x[10] = 0;
        return;
    }
    case 0x02:                                      /* legacy console_getchar */
        x[10] = (uint32_t)-1;
        return;
    case 0x08:                                      /* legacy shutdown */
        m->stop = RV_RUN_STOP;
        return;
    case EID_BASE:
        switch (fid) {
        case 0: val = 0x02000000; break;            /* SBI 2.0 */
        case 1: val = 0x999; break;                 /* semu's implementation id */
        case 2: val = 1; break;
        case 3:
            val = a0 == EID_BASE || a0 == EID_TIME || a0 == EID_IPI || a0 == EID_RFENCE ||
                  a0 == EID_HSM || a0 == EID_SRST;
            break;
        case 4: case 5: case 6: val = 0; break;
        default: err = SBI_ERR_NOT_SUPPORTED;
        }
        break;
    case EID_TIME:
        if (fid == 0) set_timer(m, a0, a1);
        else err = SBI_ERR_NOT_SUPPORTED;
        break;
    case EID_IPI:
        break;                                      /* one hart: nobody to tell */
    case EID_RFENCE:
        if (fid <= 2) rv32_tlb_flush(m);
        break;
    case EID_HSM:
        if (fid == 2) {                             /* hart_get_status */
            if (a0 == 0) val = 0;                   /* started */
            else err = SBI_ERR_INVALID_PARAM;
        } else if (fid == 0) err = SBI_ERR_INVALID_PARAM;   /* no other harts */
        else err = SBI_ERR_NOT_SUPPORTED;
        break;
    case EID_SRST:
        if (fid == 0) {
            m->reboot = a0 != 0;
            m->stop = RV_RUN_STOP;
        } else err = SBI_ERR_NOT_SUPPORTED;
        break;
    default:
        err = SBI_ERR_NOT_SUPPORTED;
    }
    x[10] = (uint32_t)err;
    x[11] = val;
}

/* ---- between runs ---- */

void rv32_service(rv32_t *m)
{
    rv32_uart_flush(m);
    if (rv32_time(m) >= m->timecmp) m->sip |= IP_STI;
    else m->sip &= ~IP_STI;
    uart_update(m);
    rv32_plic_update(m);
    rv32_irq_take(m);
}

bool rv32_ram_write(rv32_t *m, uint32_t pa, const void *src, uint32_t n)
{
    const uint8_t *s = src;
    if (pa > m->ram_size || n > m->ram_size - pa) return false;
    while (n) {
        uint32_t k = RV_CHUNK - (pa & (RV_CHUNK - 1));
        if (k > n) k = n;
        memcpy(rv32_page(m, pa), s, k);
        pa += k;
        s += k;
        n -= k;
    }
    return true;
}

bool rv32_ram_read(rv32_t *m, uint32_t pa, void *dst, uint32_t n)
{
    uint8_t *d = dst;
    if (pa > m->ram_size || n > m->ram_size - pa) return false;
    while (n) {
        uint32_t k = RV_CHUNK - (pa & (RV_CHUNK - 1));
        if (k > n) k = n;
        memcpy(d, rv32_page(m, pa), k);
        pa += k;
        d += k;
        n -= k;
    }
    return true;
}

void rv32_init(rv32_t *m, uint8_t *const *chunks, uint32_t ram_size, const rv32_host_t *host, uint32_t dtb_at)
{
    memset(m, 0, sizeof *m);
    for (uint32_t i = 0; i < ram_size >> RV_CHUNK_SHIFT && i < RV_CHUNKS_MAX; i++) m->chunk[i] = chunks[i];
    m->ram_size = ram_size;
    m->host = *host;
    m->priv = 1;
    m->pc = 0;
    m->x[10] = 0;                                   /* the hart's id */
    m->x[11] = dtb_at;
    m->timecmp = UINT64_MAX;
    m->time_base = 0;
    m->time_host_us = host_us(m);
    m->uart.thre_ip = 0;
    for (int i = 1; i < 32; i++) m->plic.prio[i] = 0;
    m->net.mac[0] = 0x02;
    m->net.mac[1] = 0x50;
    m->net.mac[2] = 0x34;
    m->net.mac[3] = 0x4C;
    m->net.mac[4] = 0x58;
    m->net.mac[5] = 0x01;
    rv32_tlb_flush(m);
    rv32_set_tlbset(m);
}

void rv32_resume(rv32_t *m, uint8_t *const *chunks, const rv32_host_t *host)
{
    for (uint32_t i = 0; i < m->ram_size >> RV_CHUNK_SHIFT && i < RV_CHUNKS_MAX; i++) m->chunk[i] = chunks[i];
    m->host = *host;
    m->uout_n = 0;
    m->resv = 0;                                    /* a reservation does not outlive the app */
    if (m->con.vio.q[1].last_avail) m->con.used = 1;    /* a snapshot from before 'used' */
    m->time_host_us = UINT64_MAX;                   /* held until rv32_clock_hold(false) */
    rv32_tlb_flush(m);
    rv32_set_tlbset(m);
}

void rv32_blk_set(rv32_t *m, uint32_t sectors, bool ro)
{
    m->blk.sectors = sectors;
    m->blk.ro = ro;
}
