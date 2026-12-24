/*
 * P4OS - Linux: virtio over MMIO (version 2), the disk, the network and
 * the console.
 * After semu's virtio-blk.c and virtio-net.c (MIT): split queues, the
 * descriptors read straight from the guest's RAM.
 */
#include "rv32_priv.h"

#define VIRTIO_MAGIC 0x74726976u
#define F_VERSION_1  (1u << 0)      /* bit 32: the high word */

#define DESC_NEXT  1
#define DESC_WRITE 2

typedef struct {
    uint32_t addr_lo, addr_hi;
    uint32_t len;
    uint16_t flags, next;
} vdesc_t;

/* ---- the common part ---- */

static bool vio_common_read(rv32_vio_t *d, uint32_t off, uint32_t dev_id, const uint32_t feat[2],
                            int nq, uint32_t qmax, uint32_t *v)
{
    rv32_vq_t *q = d->queue_sel < (uint32_t)nq ? &d->q[d->queue_sel] : NULL;
    switch (off) {
    case 0x000: *v = VIRTIO_MAGIC; return true;
    case 0x004: *v = 2; return true;
    case 0x008: *v = dev_id; return true;
    case 0x00C: *v = 0x34503450; return true;           /* "P4P4" */
    case 0x010: *v = d->dev_feat_sel < 2 ? feat[d->dev_feat_sel] : 0; return true;
    case 0x034: *v = q ? qmax : 0; return true;
    case 0x044: *v = q ? q->ready : 0; return true;
    case 0x060: *v = d->isr; return true;
    case 0x070: *v = d->status; return true;
    case 0x0FC: *v = 0; return true;
    }
    *v = 0;
    return off < 0x100;
}

static void vio_reset(rv32_vio_t *d)
{
    memset(d, 0, sizeof *d);
}

/* writes common to both; true if it was one of them */
static bool vio_common_write(rv32_vio_t *d, uint32_t off, uint32_t v, int nq, uint32_t qmax)
{
    rv32_vq_t *q = d->queue_sel < (uint32_t)nq ? &d->q[d->queue_sel] : NULL;
    switch (off) {
    case 0x014: d->dev_feat_sel = v; return true;
    case 0x020: if (d->drv_feat_sel < 2) d->drv_feat[d->drv_feat_sel] = v; return true;
    case 0x024: d->drv_feat_sel = v; return true;
    case 0x030: d->queue_sel = v; return true;
    case 0x038: if (q && v <= qmax && v && !(v & (v - 1))) q->num = v; return true;
    case 0x044: if (q) q->ready = v & 1; return true;
    case 0x064: d->isr &= ~v; return true;
    case 0x070:
        if (v == 0) vio_reset(d);
        else d->status = v;
        return true;
    case 0x080: if (q) q->desc = v; return true;
    case 0x090: if (q) q->avail = v; return true;
    case 0x0A0: if (q) q->used = v; return true;
    case 0x084: case 0x094: case 0x0A4: return true;    /* high words: RAM is below 4 GB */
    }
    return false;
}

static vdesc_t *desc_at(rv32_t *m, rv32_vq_t *q, uint32_t i)
{
    if (i >= q->num) return NULL;
    return (vdesc_t *)rv32_phys(m, q->desc + 16 * i, 16);
}

/* The rings a field at a time: each is aligned and in one of the RAM's
 * pieces, the ring as a whole may not be. */
static uint16_t *ring16(rv32_t *m, uint32_t pa) { return (uint16_t *)rv32_phys(m, pa, 2); }

/* the next request's head, or -1 */
static int vq_pop(rv32_t *m, rv32_vq_t *q)
{
    if (!q->ready || !q->num) return -1;
    uint16_t *idx = ring16(m, q->avail + 2);
    if (!idx || q->last_avail == *idx) return -1;
    uint16_t *e = ring16(m, q->avail + 4 + 2 * (q->last_avail % q->num));
    if (!e) return -1;
    q->last_avail++;
    return *e;
}

static bool vq_has(rv32_t *m, rv32_vq_t *q)
{
    if (!q->ready || !q->num) return false;
    uint16_t *idx = ring16(m, q->avail + 2);
    return idx && q->last_avail != *idx;
}

static void vq_push(rv32_t *m, rv32_vq_t *q, uint32_t head, uint32_t len)
{
    uint16_t *idx = ring16(m, q->used + 2);
    if (!idx) return;
    uint16_t i = *idx;
    uint32_t *e = (uint32_t *)rv32_phys(m, q->used + 4 + 8 * (i % q->num), 8);
    if (!e) return;
    e[0] = head;
    e[1] = len;
    __atomic_thread_fence(__ATOMIC_RELEASE);
    *idx = (uint16_t)(i + 1);
}

/* a disk request's data across the RAM's pieces: straight when it is in
 * one, through this buffer when it is not */
static uint8_t s_bounce[16 * 1024];

/* ---- the disk ---- */

#define BLK_F_RO     (1u << 5)
#define BLK_QMAX     128

static void blk_irq(rv32_t *m)
{
    rv32_plic_set(m, IRQ_BLK, m->blk.vio.isr != 0);
}

static void blk_do(rv32_t *m)
{
    rv32_blk_t *b = &m->blk;
    rv32_vq_t *q = &b->vio.q[0];
    int head;
    bool any = false;
    while ((head = vq_pop(m, q)) >= 0) {
        vdesc_t *d = desc_at(m, q, (uint32_t)head);
        uint32_t written = 0;
        uint8_t st = 0;
        uint8_t *status = NULL;
        if (!d || d->len < 16) {
            vq_push(m, q, (uint32_t)head, 0);
            any = true;
            continue;
        }
        uint32_t hdr[4];
        bool hok = rv32_ram_read(m, d->addr_lo, hdr, 16);
        uint32_t type = hok ? hdr[0] : 0xFF;
        uint32_t lba = hok ? hdr[2] : 0;
        if (hok && hdr[3]) st = 1;                  /* past 2 TB */
        /* the data, then the status byte */
        for (int guard = 0; (d->flags & DESC_NEXT) && guard < BLK_QMAX; guard++) {
            d = desc_at(m, q, d->next);
            if (!d) {
                st = 1;
                break;
            }
            if (!(d->flags & DESC_NEXT)) {
                status = rv32_phys(m, d->addr_lo, 1);
                break;
            }
            uint8_t *buf = rv32_phys(m, d->addr_lo, d->len);
            uint32_t ns = d->len / 512;
            if (d->addr_lo >= m->ram_size || d->len > m->ram_size - d->addr_lo || (d->len & 511)) {
                st = 1;
                continue;
            }
            if (st) continue;
            if (type == 0) {                        /* read */
                if (lba + ns > b->sectors || !m->host.disk_read) st = 1;
                else if (buf) {
                    if (!m->host.disk_read(m->host.user, lba, buf, ns)) st = 1;
                } else {
                    for (uint32_t k = 0; k < ns && !st; k += sizeof s_bounce / 512) {
                        uint32_t n = ns - k < sizeof s_bounce / 512 ? ns - k : sizeof s_bounce / 512;
                        if (!m->host.disk_read(m->host.user, lba + k, s_bounce, n) ||
                            !rv32_ram_write(m, d->addr_lo + k * 512, s_bounce, n * 512)) st = 1;
                    }
                }
                if (!st) written += d->len;
            } else if (type == 1) {                 /* write */
                if (b->ro || lba + ns > b->sectors || !m->host.disk_write) st = 1;
                else if (buf) {
                    if (!m->host.disk_write(m->host.user, lba, buf, ns)) st = 1;
                } else {
                    for (uint32_t k = 0; k < ns && !st; k += sizeof s_bounce / 512) {
                        uint32_t n = ns - k < sizeof s_bounce / 512 ? ns - k : sizeof s_bounce / 512;
                        if (!rv32_ram_read(m, d->addr_lo + k * 512, s_bounce, n * 512) ||
                            !m->host.disk_write(m->host.user, lba + k, s_bounce, n)) st = 1;
                    }
                }
            } else if (type == 8) {                 /* get id */
                char id[20] = "p4os-linux";
                uint32_t n = d->len < sizeof id ? d->len : sizeof id;
                rv32_ram_write(m, d->addr_lo, id, n);
                written += d->len;
            } else if (type != 4) st = 2;           /* not supported (4: flush) */
            lba += ns;
        }
        if (type == 4 && !st && m->host.disk_write) m->host.disk_write(m->host.user, 0, NULL, 0);
        if (status) *status = st;
        vq_push(m, q, (uint32_t)head, written + 1);
        any = true;
    }
    if (any) {
        b->vio.isr |= 1;
        blk_irq(m);
    }
}

bool rv32_blk_read(rv32_t *m, uint32_t off, uint32_t *v)
{
    rv32_blk_t *b = &m->blk;
    uint32_t feat[2] = { b->ro ? BLK_F_RO : 0, F_VERSION_1 };
    if (!b->sectors) {                              /* no disk: an empty slot */
        *v = off == 0 ? VIRTIO_MAGIC : off == 4 ? 2 : 0;
        return true;
    }
    if (off >= 0x100) {
        switch (off) {
        case 0x100: *v = b->sectors; break;         /* capacity, low */
        case 0x104: *v = 0; break;
        default: *v = 0;
        }
        return true;
    }
    return vio_common_read(&b->vio, off, 2, feat, 1, BLK_QMAX, v);
}

bool rv32_blk_write(rv32_t *m, uint32_t off, uint32_t v)
{
    rv32_blk_t *b = &m->blk;
    if (!b->sectors) return true;
    if (off == 0x050) {                             /* queue notify */
        if (v == 0) blk_do(m);
        return true;
    }
    if (off >= 0x100) return true;
    vio_common_write(&b->vio, off, v, 1, BLK_QMAX);
    blk_irq(m);
    return true;
}

/* ---- the network ---- */

#define NET_F_MAC    (1u << 5)
#define NET_F_STATUS (1u << 16)
#define NET_QMAX     64
#define NET_HDR      12

static void net_irq(rv32_t *m)
{
    rv32_plic_set(m, IRQ_NET, m->net.vio.isr != 0);
}

static void net_tx(rv32_t *m)
{
    rv32_net_t *nt = &m->net;
    rv32_vq_t *q = &nt->vio.q[1];
    static uint8_t buf[NET_HDR + 1600];
    int head;
    bool any = false;
    while ((head = vq_pop(m, q)) >= 0) {
        vdesc_t *d = desc_at(m, q, (uint32_t)head);
        uint32_t n = 0;                             /* the header and the frame, as they come */
        for (int guard = 0; d && guard < NET_QMAX; guard++) {
            uint32_t len = d->len;
            if (len > sizeof buf - n) len = (uint32_t)(sizeof buf - n);
            if (len && rv32_ram_read(m, d->addr_lo, buf + n, len)) n += len;
            if (!(d->flags & DESC_NEXT)) break;
            d = desc_at(m, q, d->next);
        }
        if (n > NET_HDR && m->host.net_tx) m->host.net_tx(m->host.user, buf + NET_HDR, n - NET_HDR);
        vq_push(m, q, (uint32_t)head, 0);
        any = true;
    }
    if (any) {
        nt->vio.isr |= 1;
        net_irq(m);
    }
}

bool rv32_net_ready(const rv32_t *m)
{
    return m->net.up && vq_has((rv32_t *)m, (rv32_vq_t *)&m->net.vio.q[0]);
}

bool rv32_net_rx(rv32_t *m, const uint8_t *frame, size_t n)
{
    rv32_net_t *nt = &m->net;
    rv32_vq_t *q = &nt->vio.q[0];
    if (!nt->up || !(nt->vio.status & 4)) return false;
    int head = vq_pop(m, q);
    if (head < 0) return false;
    vdesc_t *d = desc_at(m, q, (uint32_t)head);
    uint8_t hdr[NET_HDR] = { 0 };
    hdr[10] = 1;                                    /* num_buffers */
    size_t done = 0, total = NET_HDR + n;
    for (int guard = 0; d && guard < NET_QMAX && done < total; guard++) {
        if (!(d->flags & DESC_WRITE) || d->addr_lo >= m->ram_size || d->len > m->ram_size - d->addr_lo) break;
        uint32_t room = d->len, k = 0;
        while (k < room && done < total) {
            size_t take;
            if (done < NET_HDR) {
                take = NET_HDR - done;
                if (take > room - k) take = room - k;
                rv32_ram_write(m, d->addr_lo + k, hdr + done, (uint32_t)take);
            } else {
                take = total - done;
                if (take > room - k) take = room - k;
                rv32_ram_write(m, d->addr_lo + k, frame + (done - NET_HDR), (uint32_t)take);
            }
            k += (uint32_t)take;
            done += take;
        }
        if (!(d->flags & DESC_NEXT)) break;
        d = desc_at(m, q, d->next);
    }
    vq_push(m, q, (uint32_t)head, (uint32_t)done);
    nt->vio.isr |= 1;
    net_irq(m);
    return true;
}

bool rv32_net_read(rv32_t *m, uint32_t off, uint32_t *v)
{
    rv32_net_t *nt = &m->net;
    uint32_t feat[2] = { NET_F_MAC | NET_F_STATUS, F_VERSION_1 };
    if (!nt->up) {
        *v = off == 0 ? VIRTIO_MAGIC : off == 4 ? 2 : 0;
        return true;
    }
    if (off >= 0x100) {
        uint8_t cfg[8] = { nt->mac[0], nt->mac[1], nt->mac[2], nt->mac[3], nt->mac[4], nt->mac[5], 1, 0 };
        uint32_t o = off - 0x100;
        *v = 0;
        for (int i = 0; i < 4 && o + i < sizeof cfg; i++) *v |= (uint32_t)cfg[o + i] << (8 * i);
        return true;
    }
    return vio_common_read(&nt->vio, off, 1, feat, 2, NET_QMAX, v);
}

bool rv32_net_write(rv32_t *m, uint32_t off, uint32_t v)
{
    rv32_net_t *nt = &m->net;
    if (!nt->up) return true;
    if (off == 0x050) {
        if (v == 1) net_tx(m);
        return true;
    }
    if (off >= 0x100) return true;
    vio_common_write(&nt->vio, off, v, 2, NET_QMAX);
    net_irq(m);
    return true;
}

/* ---- the console ---- */

#define CON_F_SIZE (1u << 0)
#define CON_QMAX   64

static void con_irq(rv32_t *m)
{
    rv32_plic_set(m, IRQ_CON, m->con.vio.isr != 0);
}

static bool con_open(const rv32_t *m)
{
    return m->con.up && (m->con.vio.status & 4);    /* DRIVER_OK */
}

/* what the guest wrote: out as the UART's output, after what is queued there */
static void con_tx(rv32_t *m)
{
    rv32_vq_t *q = &m->con.vio.q[1];
    static uint8_t buf[512];
    int head;
    bool any = false;
    rv32_uart_flush(m);
    while ((head = vq_pop(m, q)) >= 0) {
        vdesc_t *d = desc_at(m, q, (uint32_t)head);
        for (int guard = 0; d && guard < CON_QMAX; guard++) {
            uint32_t at = d->addr_lo, left = d->len;
            while (left) {
                uint32_t k = left < sizeof buf ? left : (uint32_t)sizeof buf;
                if (!rv32_ram_read(m, at, buf, k)) break;
                if (m->host.uart_out) m->host.uart_out(m->host.user, buf, k);
                at += k;
                left -= k;
            }
            if (!(d->flags & DESC_NEXT)) break;
            d = desc_at(m, q, d->next);
        }
        vq_push(m, q, (uint32_t)head, 0);
        any = true;
    }
    if (any) {
        m->con.used = 1;
        m->con.vio.isr |= 1;
        con_irq(m);
    }
}

bool rv32_con_ready(const rv32_t *m)
{
    return m->con.used && con_open(m) && vq_has((rv32_t *)m, (rv32_vq_t *)&m->con.vio.q[0]);
}

size_t rv32_con_in(rv32_t *m, const uint8_t *d, size_t n)
{
    rv32_vq_t *q = &m->con.vio.q[0];
    size_t done = 0;
    while (done < n && rv32_con_ready(m)) {
        int head = vq_pop(m, q);
        if (head < 0) break;
        vdesc_t *e = desc_at(m, q, (uint32_t)head);
        uint32_t put = 0;
        if (e && (e->flags & DESC_WRITE)) {
            put = e->len < n - done ? e->len : (uint32_t)(n - done);
            if (!rv32_ram_write(m, e->addr_lo, d + done, put)) put = 0;
        }
        vq_push(m, q, (uint32_t)head, put);
        done += put;
        if (!put) break;
    }
    if (done) {
        m->con.vio.isr |= 1;
        con_irq(m);
    }
    return done;
}

void rv32_con_size(rv32_t *m, int cols, int rows)
{
    rv32_con_t *c = &m->con;
    if (cols < 1 || rows < 1 || (c->cols == cols && c->rows == rows)) return;
    c->cols = (uint16_t)cols;
    c->rows = (uint16_t)rows;
    c->gen++;
    if (con_open(m)) {
        c->vio.isr |= 2;                            /* the config changed */
        con_irq(m);
    }
}

bool rv32_con_read(rv32_t *m, uint32_t off, uint32_t *v)
{
    rv32_con_t *c = &m->con;
    uint32_t feat[2] = { CON_F_SIZE, F_VERSION_1 };
    if (!c->up) {
        *v = off == 0 ? VIRTIO_MAGIC : off == 4 ? 2 : 0;
        return true;
    }
    if (off >= 0x100) {
        switch (off) {
        case 0x100: *v = c->cols | (uint32_t)c->rows << 16; break;
        case 0x104: *v = 1; break;                  /* max_nr_ports */
        default: *v = 0;
        }
        return true;
    }
    if (off == 0x0FC) {
        *v = c->gen;
        return true;
    }
    return vio_common_read(&c->vio, off, 3, feat, 2, CON_QMAX, v);
}

bool rv32_con_write(rv32_t *m, uint32_t off, uint32_t v)
{
    rv32_con_t *c = &m->con;
    if (!c->up) return true;
    if (off == 0x050) {
        if (v == 1) con_tx(m);
        return true;
    }
    if (off >= 0x100) return true;
    bool was_open = con_open(m);
    vio_common_write(&c->vio, off, v, 2, CON_QMAX);
    if (!con_open(m)) c->used = 0;
    /* just opened: tell it the size it has */
    if (!was_open && con_open(m) && c->cols) c->vio.isr |= 2;
    con_irq(m);
    return true;
}
