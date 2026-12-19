/*
 * P4OS - Linux: the device tree the kernel gets, made here (no dtc): the
 * hart, the RAM, the PLIC, the UART, the disk, the network and the RTC,
 * as rv32.h places them.
 */
#include "rv32_priv.h"

#define FDT_MAGIC      0xD00DFEEDu
#define FDT_BEGIN_NODE 1
#define FDT_END_NODE   2
#define FDT_PROP       3
#define FDT_END        9

#define FDT_CAP     RV32_FDT_CAP
#define FDT_STR_CAP 1024

typedef struct {
    uint8_t *s;                 /* the structure block */
    uint32_t n, cap;
    char     str[FDT_STR_CAP];  /* the strings block */
    uint32_t sn;
    bool     bad;
} fdt_t;

static void be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static void put32(fdt_t *f, uint32_t v)
{
    if (f->n + 4 > f->cap) {
        f->bad = true;
        return;
    }
    be32(f->s + f->n, v);
    f->n += 4;
}

static void put_bytes(fdt_t *f, const void *d, uint32_t len)
{
    uint32_t padded = (len + 3) & ~3u;
    if (f->n + padded > f->cap) {
        f->bad = true;
        return;
    }
    memcpy(f->s + f->n, d, len);
    memset(f->s + f->n + len, 0, padded - len);
    f->n += padded;
}

static uint32_t str_off(fdt_t *f, const char *name)
{
    for (uint32_t i = 0; i < f->sn;) {
        if (!strcmp(f->str + i, name)) return i;
        i += (uint32_t)strlen(f->str + i) + 1;
    }
    uint32_t len = (uint32_t)strlen(name) + 1, at = f->sn;
    if (at + len > FDT_STR_CAP) {
        f->bad = true;
        return 0;
    }
    memcpy(f->str + at, name, len);
    f->sn += len;
    return at;
}

static void node(fdt_t *f, const char *name)
{
    put32(f, FDT_BEGIN_NODE);
    put_bytes(f, name, (uint32_t)strlen(name) + 1);
}

static void end(fdt_t *f) { put32(f, FDT_END_NODE); }

static void prop(fdt_t *f, const char *name, const void *d, uint32_t len)
{
    put32(f, FDT_PROP);
    put32(f, len);
    put32(f, str_off(f, name));
    put_bytes(f, d, len);
}

static void prop_str(fdt_t *f, const char *name, const char *v)
{
    prop(f, name, v, (uint32_t)strlen(v) + 1);
}

/* a list of strings, each with its zero, given as one with '|' between */
static void prop_strs(fdt_t *f, const char *name, const char *list)
{
    char buf[128];
    uint32_t n = 0;
    for (const char *p = list; *p && n < sizeof buf - 1; p++) buf[n++] = *p == '|' ? 0 : *p;
    buf[n++] = 0;
    prop(f, name, buf, n);
}

static void prop_u32s(fdt_t *f, const char *name, const uint32_t *v, int count)
{
    uint8_t b[32];
    for (int i = 0; i < count && i < 8; i++) be32(b + 4 * i, v[i]);
    prop(f, name, b, (uint32_t)(4 * count));
}

static void prop_u32(fdt_t *f, const char *name, uint32_t v) { prop_u32s(f, name, &v, 1); }
static void prop_empty(fdt_t *f, const char *name) { prop(f, name, NULL, 0); }

#define PH_INTC 1
#define PH_PLIC 2

static void dev(fdt_t *f, const char *name, const char *compat, uint32_t addr, uint32_t size, int irq)
{
    char n[48];
    static const char hex[] = "0123456789abcdef";
    size_t k = strlen(name);
    memcpy(n, name, k);
    n[k++] = '@';
    for (int sh = 28; sh >= 0; sh -= 4) n[k++] = hex[(addr >> sh) & 15];
    n[k] = 0;
    node(f, n);
    prop_strs(f, "compatible", compat);
    uint32_t reg[2] = { addr, size };
    prop_u32s(f, "reg", reg, 2);
    if (irq > 0) {
        prop_u32(f, "interrupts", (uint32_t)irq);
        prop_u32(f, "interrupt-parent", PH_PLIC);
    }
}

uint32_t rv32_fdt_make(uint8_t *out, uint32_t ram_size, const char *bootargs,
                       uint32_t initrd_at, uint32_t initrd_len, bool with_net,
                       const uint8_t *seed, uint32_t seed_len)
{
    static uint8_t sblock[FDT_CAP];
    static fdt_t f;
    memset(&f, 0, sizeof f);
    f.s = sblock;
    f.cap = sizeof sblock;

    node(&f, "");
    prop_u32(&f, "#address-cells", 1);
    prop_u32(&f, "#size-cells", 1);
    prop_str(&f, "model", "P4OS RISC-V");
    prop_str(&f, "compatible", "p4os,rv32");

    node(&f, "chosen");
    prop_str(&f, "bootargs", bootargs);
    prop_str(&f, "stdout-path", "/soc/serial@f4000000");
    if (seed && seed_len) prop(&f, "rng-seed", seed, seed_len);
    if (initrd_len) {
        prop_u32(&f, "linux,initrd-start", initrd_at);
        prop_u32(&f, "linux,initrd-end", initrd_at + initrd_len);
    }
    end(&f);

    node(&f, "aliases");
    prop_str(&f, "serial0", "/soc/serial@f4000000");
    end(&f);

    node(&f, "cpus");
    prop_u32(&f, "#address-cells", 1);
    prop_u32(&f, "#size-cells", 0);
    prop_u32(&f, "timebase-frequency", RV_TIMEBASE);
    node(&f, "cpu@0");
    prop_str(&f, "device_type", "cpu");
    prop_u32(&f, "reg", 0);
    prop_str(&f, "status", "okay");
    prop_str(&f, "compatible", "riscv");
    prop_str(&f, "riscv,isa", "rv32ima");
    prop_str(&f, "riscv,isa-base", "rv32i");
    prop_strs(&f, "riscv,isa-extensions", "i|m|a|zicsr|zifencei");
    prop_str(&f, "mmu-type", "riscv,sv32");
    node(&f, "interrupt-controller");
    prop_u32(&f, "#interrupt-cells", 1);
    prop_empty(&f, "interrupt-controller");
    prop_str(&f, "compatible", "riscv,cpu-intc");
    prop_u32(&f, "phandle", PH_INTC);
    end(&f);
    end(&f);
    end(&f);

    node(&f, "memory@0");
    prop_str(&f, "device_type", "memory");
    uint32_t mem[2] = { 0, ram_size };
    prop_u32s(&f, "reg", mem, 2);
    end(&f);

    node(&f, "soc");
    prop_u32(&f, "#address-cells", 1);
    prop_u32(&f, "#size-cells", 1);
    prop_str(&f, "compatible", "simple-bus");
    prop_empty(&f, "ranges");

    dev(&f, "interrupt-controller", "sifive,plic-1.0.0|riscv,plic0", 0xF0000000u, 0x4000000u, 0);
    prop_u32(&f, "#interrupt-cells", 1);
    prop_u32(&f, "#address-cells", 0);
    prop_empty(&f, "interrupt-controller");
    uint32_t ie[2] = { PH_INTC, 9 };
    prop_u32s(&f, "interrupts-extended", ie, 2);
    prop_u32(&f, "riscv,ndev", 31);
    prop_u32(&f, "phandle", PH_PLIC);
    end(&f);

    dev(&f, "serial", "ns16550a", 0xF4000000u, 0x100, IRQ_UART);
    prop_u32(&f, "clock-frequency", 3686400);
    prop_u32(&f, "current-speed", 115200);
    prop_empty(&f, "no-loopback-test");
    end(&f);

    if (with_net) {
        dev(&f, "virtio", "virtio,mmio", 0xF4100000u, 0x1000, IRQ_NET);
        end(&f);
    }
    dev(&f, "virtio", "virtio,mmio", 0xF4200000u, 0x1000, IRQ_BLK);
    end(&f);
    dev(&f, "virtio", "virtio,mmio", 0xF4400000u, 0x1000, IRQ_CON);
    end(&f);
    dev(&f, "rtc", "google,goldfish-rtc", 0xF4300000u, 0x1000, 4);
    end(&f);

    end(&f);                                    /* soc */
    end(&f);                                    /* / */
    put32(&f, FDT_END);
    if (f.bad) return 0;

    /* header, reserved map (empty), structure, strings */
    uint32_t off_rsv = 40, off_struct = off_rsv + 16, off_str = off_struct + f.n;
    uint32_t total = (off_str + f.sn + 7) & ~7u;
    if (total > FDT_CAP || ram_size < FDT_CAP * 2) return 0;
    uint8_t *p = out;
    memset(p, 0, total);
    be32(p + 0, FDT_MAGIC);
    be32(p + 4, total);
    be32(p + 8, off_struct);
    be32(p + 12, off_str);
    be32(p + 16, off_rsv);
    be32(p + 20, 17);
    be32(p + 24, 16);
    be32(p + 28, 0);
    be32(p + 32, f.sn);
    be32(p + 36, f.n);
    memcpy(p + off_struct, f.s, f.n);
    memcpy(p + off_str, f.str, f.sn);
    return total;
}
