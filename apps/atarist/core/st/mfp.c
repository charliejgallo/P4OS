/*
 * MC68901 MFP at $FFFA01-$FFFA2F (odd bytes): GPIP, interrupt controller,
 * timers A-D. The timers count in bus time: brought up to the access's
 * cycle before every register access, to each line's end, and to the next
 * underflow whose interrupt is enabled (the frame loop stops the 68000
 * there: mfp_next_event()). Until 2026-11-30 they counted at line ends
 * only: a data register read mid-line was up to a line stale and an
 * interrupt up to a line late (The Overscan Demos' calibration read
 * Timer B 11 counts off and its full screen never synced). The USART is
 * a stub that is always ready to send, except in ST_TT builds: there both
 * MFPs' USARTs work (the ST-MFP's is the TT's Modem 1, the TT-MFP's its
 * Serial 1), clocked by their Timer D's output as on the board (TDO into
 * TC and RC: its underflow rate / 2, / 16 with UCR's bit 7), a character's
 * bits by UCR. A byte goes out through mfp_usart_hook()'s callback as its
 * last bit goes; mfp_usart_receive()'s bytes land one a character time
 * apart while the receiver is on and its buffer empty (held, never an
 * overrun). Both step at every sync: a register access, a line's end.
 */
#include <string.h>
#include "m68k.h"
#include "st_internal.h"

enum {
    REG_GPIP, REG_AER, REG_DDR, REG_IERA, REG_IERB, REG_IPRA, REG_IPRB,
    REG_ISRA, REG_ISRB, REG_IMRA, REG_IMRB, REG_VR, REG_TACR, REG_TBCR,
    REG_TCDCR, REG_TADR, REG_TBDR, REG_TCDR, REG_TDDR, REG_SCR, REG_UCR,
    REG_RSR, REG_TSR, REG_UDR,
};

#define VR_SOFTWARE_EOI     0x08
#define TSR_BUFFER_EMPTY    0x80
#ifdef ST_TT
#define TSR_END             0x10
#define TSR_TX_ENABLE       0x01
#define RSR_BUFFER_FULL     0x80
#define RSR_RX_ENABLE       0x01
#define MFP_INT_TX_EMPTY    10
#define MFP_INT_RX_FULL     12
#define USART_RXQ           32
#endif
#define TIMER_EVENT_MODE    8

static const uint16_t prescale[8] = { 0, 4, 10, 16, 50, 64, 100, 200 };
static const uint8_t timer_channel[4] = {
    MFP_INT_TIMER_A, MFP_INT_TIMER_B, MFP_INT_TIMER_C, MFP_INT_TIMER_D,
};
/* GPIP line -> interrupt channel */
static const uint8_t gpip_channel[8] = { 0, 1, 2, 3, 6, 7, 14, 15 };

typedef struct {
    uint8_t mode;           /* control register value, 0 = stopped */
    uint8_t reload;         /* data register (0 means 256) */
    uint8_t counter;
    uint32_t prescale_acc;  /* MFP clocks towards the next count */
    uint32_t clock_frac;    /* bus-to-MFP clock conversion remainder (< ST_CPU_HZ), from its start */
} mfp_timer_t;

static struct {
    uint8_t gpip_in;        /* external input lines */
    uint8_t gpip_out;       /* output latch for DDR output bits */
    uint8_t aer, ddr, vr;
    uint16_t ier, ipr, isr, imr;    /* bit n = channel n */
    mfp_timer_t timer[4];
    uint8_t scr, ucr, rsr, tsr;
#ifdef ST_TT
    uint8_t tx_buffer, tx_shift, rx_buffer;     /* (tsr's buffer empty bit clear: tx_buffer waits) */
    bool tx_shifting;                       /* tx_shift going out, its last bit at tx_done */
    uint64_t tx_done, tx_written, rx_next;  /* (rx_next: when the next received byte may land) */
    uint8_t rxq[USART_RXQ], rxq_head, rxq_n;
#endif
    uint64_t time;          /* the bus time the timers are counted to */
    uint64_t next;          /* mfp_next_event()'s answer, while next_stale is false */
    bool next_stale;        /* (an underflow, a timer or IER/IMR written since) */
} mfp;

/* Highest pending, unmasked channel allowed through by the in-service bits */
static int pending_channel(void)
{
    uint16_t active = mfp.ipr & mfp.imr;
    if (active == 0) {
        return -1;
    }
    int ch = 31 - __builtin_clz(active);
    if ((mfp.vr & VR_SOFTWARE_EOI) && mfp.isr >= (1u << ch)) {
        return -1;
    }
    return ch;
}

bool mfp_irq(void)
{
    return pending_channel() >= 0;
}

int mfp_ack(void)
{
    int ch = pending_channel();
    if (ch < 0) {
        return 24;          /* spurious interrupt */
    }
    mfp.ipr &= ~(1u << ch);
    if (mfp.vr & VR_SOFTWARE_EOI) {
        mfp.isr |= 1u << ch;
    }
    return (mfp.vr & 0xF0) | ch;
}

static void request(int ch)
{
    if (mfp.ier & (1u << ch)) {
        mfp.ipr |= 1u << ch;
        st_update_irq();
    }
}

#ifdef ST_TT
static void (*usart_out)(uint8_t byte);

void mfp_usart_hook(void (*out)(uint8_t byte))
{
    usart_out = out;
}

/* A character's time in bus cycles: its bits (start, data, parity, stop:
 * counted in halves for 1.5 stop bits) at Timer D's output (a stopped
 * Timer D, no clock: 9600 baud's, TOS's default, rather than a line that
 * never sends)
 */
static uint32_t usart_char_bus(void)
{
    static const uint8_t framing_halves[4] = { 0, 4, 5, 6 };   /* sync; 1 start + 1, 1.5 or 2 stop */
    const mfp_timer_t *d = &mfp.timer[MFP_TIMER_D];
    uint32_t div = d->mode ? prescale[d->mode & 7] : 4;
    uint32_t period = d->mode ? (d->reload ? d->reload : 256) : 2;
    uint32_t halves = 2 * (8 - ((mfp.ucr >> 5) & 3) + ((mfp.ucr >> 2) & 1)) + framing_halves[(mfp.ucr >> 3) & 3];
    /* a bit: 2 underflows of div x period MFP clocks, x 16 */
    uint64_t clocks = (uint64_t)halves * div * period * ((mfp.ucr & 0x80) ? 16 : 1);
    return (uint32_t)((clocks * ST_CPU_HZ + ST_MFP_HZ - 1) / ST_MFP_HZ);
}

/* The USART up to mfp.time: a character finished, the waiting one started
 * (the buffer empty again: its interrupt), a received byte landed
 */
static void usart_step(void)
{
    for (;;) {
        if (mfp.tx_shifting && mfp.time >= mfp.tx_done) {
            mfp.tx_shifting = false;
            if (usart_out) {
                usart_out(mfp.tx_shift);
            }
        }
        if (mfp.tx_shifting || (mfp.tsr & TSR_BUFFER_EMPTY) || !(mfp.tsr & TSR_TX_ENABLE)) {
            break;
        }
        uint64_t start = mfp.tx_written > mfp.tx_done ? mfp.tx_written : mfp.tx_done;
        mfp.tx_shift = mfp.tx_buffer;
        mfp.tx_shifting = true;
        mfp.tx_done = start + usart_char_bus();
        mfp.tsr |= TSR_BUFFER_EMPTY;
        request(MFP_INT_TX_EMPTY);
    }
    if (mfp.rxq_n && (mfp.rsr & RSR_RX_ENABLE) && !(mfp.rsr & RSR_BUFFER_FULL) && mfp.time >= mfp.rx_next) {
        uint8_t mask = 0xFF >> ((mfp.ucr >> 5) & 3);
        mfp.rx_buffer = mfp.rxq[mfp.rxq_head] & mask;
        mfp.rxq_head = (mfp.rxq_head + 1) % USART_RXQ;
        mfp.rxq_n--;
        mfp.rsr |= RSR_BUFFER_FULL;
        mfp.rx_next = mfp.time + usart_char_bus();
        request(MFP_INT_RX_FULL);
    }
}

/* A byte for the receiver (between frames); false if its queue is full */
bool mfp_usart_receive(uint8_t byte)
{
    if (mfp.rxq_n >= USART_RXQ) {
        return false;
    }
    mfp.rxq[(mfp.rxq_head + mfp.rxq_n) % USART_RXQ] = byte;
    mfp.rxq_n++;
    return true;
}
#endif

/* Inputs go through XOR with AER; a 1 -> 0 transition of the result
 * requests an interrupt.
 */
static void detect_edges(uint8_t old_in, uint8_t old_aer)
{
    uint8_t before = old_in ^ old_aer;
    uint8_t after = mfp.gpip_in ^ mfp.aer;
    uint8_t edges = before & ~after & ~mfp.ddr;
    for (int line = 0; edges; line++, edges >>= 1) {
        if (edges & 1) {
            request(gpip_channel[line]);
        }
    }
}

void mfp_set_gpip(int line, bool level)
{
    uint8_t old_in = mfp.gpip_in;
    if (level) {
        mfp.gpip_in |= 1u << line;
    } else {
        mfp.gpip_in &= ~(1u << line);
    }
    if (mfp.gpip_in != old_in) {
        detect_edges(old_in, mfp.aer);
    }
}

void mfp_reset(void)
{
    uint8_t lines = 0xFF;
    if (st.monitor == ST_MONITOR_MONO) {
        lines &= ~(1u << MFP_GPIP_MONO);
    }
    memset(&mfp, 0, sizeof(mfp));
    mfp.time = st_bus_now();
    mfp.next_stale = true;
    mfp.gpip_in = lines;
    mfp.tsr = TSR_BUFFER_EMPTY;
}

void st_get_mfp_status(st_mfp_status_t *status)
{
    status->enabled = mfp.ier & mfp.imr;
    for (int t = 0; t < 4; t++) {
        status->timer_mode[t] = mfp.timer[t].mode;
        status->timer_data[t] = mfp.timer[t].reload;
    }
}

static uint8_t timer_read(int t)
{
    return mfp.timer[t].counter;
}

static void timer_set_mode(int t, uint8_t mode)
{
    mfp_timer_t *tm = &mfp.timer[t];
    if (tm->mode == 0 && mode != 0) {
        /* its MFP clocks from the start, the first counted with it: the
         * first count a prescaler period less one clock after the write
         * (tools/mfpprobe.py's reads, as Hatari has them: the MFP clock's
         * own phase, and a whole period, made them up to 2 clocks later)
         */
        tm->prescale_acc = 1;
        tm->clock_frac = 0;
    }
    tm->mode = mode;
    mfp.next_stale = true;
}

static void timer_write_data(int t, uint8_t value)
{
    mfp_timer_t *tm = &mfp.timer[t];
    tm->reload = value;
    if (tm->mode == 0) {
        tm->counter = value;
    }
    mfp.next_stale = true;
}

/* Count `counts` decrements; on reaching zero reload and interrupt */
static void timer_count(int t, uint32_t counts)
{
    mfp_timer_t *tm = &mfp.timer[t];
    uint32_t counter = tm->counter ? tm->counter : 256;
    if (counts < counter) {
        tm->counter = counter - counts;
        return;
    }
    uint32_t period = tm->reload ? tm->reload : 256;
    counts -= counter;
    tm->counter = (uint8_t)(period - counts % period);
    mfp.next_stale = true;
    request(timer_channel[t]);
}

void mfp_timer_event(int t)
{
    if (mfp.timer[t].mode == TIMER_EVENT_MODE) {
        timer_count(t, 1);
    }
}

/* (Between syncs a line passes at most, so the MFP clocks are counted in 32
 * bits, the division by the bus clock a multiplication: the P4 divides 64
 * bits in software; a longer gap the slow way)
 */
void mfp_sync(uint64_t now)
{
    if (now <= mfp.time) {
        return;
    }
    uint64_t bus = now - mfp.time;
    mfp.time = now;
    for (int t = 0; t < 4; t++) {
        mfp_timer_t *tm = &mfp.timer[t];
        if (tm->mode == 0 || tm->mode == TIMER_EVENT_MODE) {
            continue;
        }
        /* Delay mode (1-7) and pulse width mode (9-15, treated as delay) */
        uint32_t ticks;
        if (bus < 1700) {
            uint32_t f = tm->clock_frac + (uint32_t)bus * ST_MFP_HZ;
            ticks = f / ST_CPU_HZ;
            tm->clock_frac = f - ticks * ST_CPU_HZ;
        } else {
            uint64_t f = tm->clock_frac + bus * ST_MFP_HZ;
            ticks = (uint32_t)(f / ST_CPU_HZ);
            tm->clock_frac = (uint32_t)(f % ST_CPU_HZ);
        }
        uint32_t div = prescale[tm->mode & 7];
        uint32_t acc = tm->prescale_acc + ticks;
        if (acc < div) {
            tm->prescale_acc = acc;
        } else {
            tm->prescale_acc = acc % div;
            timer_count(t, acc / div);
        }
    }
#ifdef ST_TT
    usart_step();
#endif
}

/* When the 68000 takes the next timer interrupt (IER and IMR enabled), in
 * bus time: the frame loop stops it at the first bus slot from there, and
 * the instruction it falls in finishes first. Hatari's MFP raises its
 * interrupt as the count runs out and the 68000 sees it 4 cycles later,
 * taken after the first instruction ending then or after; our count runs
 * out an MFP clock (3.3 cycles) sooner (timer_set_mode()'s first count):
 * 7 in all. tools/mfpprobe.py's handlers as Hatari's from 5 to 8,
 * tools/acprobe.py's from 6 (16 of 20 with 4), tools/tbprobe.py acia's
 * (Timer B over a keyboard ACIA poll: The Overscan Demos' main loop) to 7
 * (36 of 60 with 8: its write on line 34 came 4 cycles late for 2 of the
 * E clock's 5 phases, its frames sheared 11% against Hatari's 9-9.5%,
 * TODO 13). A read of IPR in between sees the bit at once
 */
#define IRQ_DELAY   7

uint64_t mfp_next_event(void)
{
    if (!mfp.next_stale) {
        return mfp.next;
    }
    mfp.next_stale = false;
    uint64_t next = ~(uint64_t)0;
    for (int t = 0; t < 4; t++) {
        mfp_timer_t *tm = &mfp.timer[t];
        if (tm->mode == 0 || tm->mode == TIMER_EVENT_MODE ||
            !(mfp.ier & mfp.imr & (1u << timer_channel[t]))) {
            continue;
        }
        uint32_t div = prescale[tm->mode & 7];
        uint32_t counter = tm->counter ? tm->counter : 256;
        uint64_t ticks = (div - tm->prescale_acc) + (uint64_t)(counter - 1) * div;
        /* the first bus cycle by which clock_frac has made that many ticks */
        uint64_t bus = (ticks * ST_CPU_HZ - tm->clock_frac + ST_MFP_HZ - 1) / ST_MFP_HZ;
        if (mfp.time + bus + IRQ_DELAY < next) {
            next = mfp.time + bus + IRQ_DELAY;
        }
    }
    mfp.next = next;
    return next;
}

uint8_t mfp_read(uint32_t a)
{
    if ((a & 1) == 0 || (a & 0x3F) > 0x2F) {
        return 0xFF;
    }
    mfp_sync(st_access_now());
    st_timer_b_due();                       /* (Timer B's step, if the read comes after it) */
    switch ((a & 0x3F) >> 1) {
    case REG_GPIP:  return (mfp.gpip_in & ~mfp.ddr) | (mfp.gpip_out & mfp.ddr);
    case REG_AER:   return mfp.aer;
    case REG_DDR:   return mfp.ddr;
    case REG_IERA:  return mfp.ier >> 8;
    case REG_IERB:  return mfp.ier & 0xFF;
    case REG_IPRA:  return mfp.ipr >> 8;
    case REG_IPRB:  return mfp.ipr & 0xFF;
    case REG_ISRA:  return mfp.isr >> 8;
    case REG_ISRB:  return mfp.isr & 0xFF;
    case REG_IMRA:  return mfp.imr >> 8;
    case REG_IMRB:  return mfp.imr & 0xFF;
    case REG_VR:    return mfp.vr;
    case REG_TACR:  return mfp.timer[MFP_TIMER_A].mode;
    case REG_TBCR:  return mfp.timer[MFP_TIMER_B].mode;
    case REG_TCDCR: return (mfp.timer[MFP_TIMER_C].mode << 4) | mfp.timer[MFP_TIMER_D].mode;
    case REG_TADR:  return timer_read(MFP_TIMER_A);
    case REG_TBDR:  return timer_read(MFP_TIMER_B);
    case REG_TCDR:  return timer_read(MFP_TIMER_C);
    case REG_TDDR:  return timer_read(MFP_TIMER_D);
    case REG_SCR:   return mfp.scr;
    case REG_UCR:   return mfp.ucr;
#ifdef ST_TT
    case REG_RSR:   return mfp.rsr;
    case REG_TSR:   return mfp.tsr | (!(mfp.tsr & TSR_TX_ENABLE) && !mfp.tx_shifting ? TSR_END : 0);
    case REG_UDR:
        mfp.rsr &= ~RSR_BUFFER_FULL;
        return mfp.rx_buffer;
#else
    case REG_RSR:   return mfp.rsr;
    case REG_TSR:   return mfp.tsr;
    case REG_UDR:   return 0;
#endif
    }
    return 0xFF;
}

void mfp_write(uint32_t a, uint8_t v)
{
    if ((a & 1) == 0 || (a & 0x3F) > 0x2F) {
        return;
    }
    mfp_sync(st_access_now());
    int reg = (a & 0x3F) >> 1;
    switch (reg) {
    case REG_GPIP:
        mfp.gpip_out = v;
        break;
    case REG_AER: {
        uint8_t old_aer = mfp.aer;
        mfp.aer = v;
        detect_edges(mfp.gpip_in, old_aer);
        break;
    }
    case REG_DDR:
        mfp.ddr = v;
        break;
    case REG_IERA:
        mfp.next_stale = true;
        mfp.ier = (mfp.ier & 0x00FF) | (v << 8);
        mfp.ipr &= mfp.ier;
        break;
    case REG_IERB:
        mfp.next_stale = true;
        mfp.ier = (mfp.ier & 0xFF00) | v;
        mfp.ipr &= mfp.ier;
        break;
    case REG_IPRA:
        mfp.ipr &= (v << 8) | 0x00FF;
        break;
    case REG_IPRB:
        mfp.ipr &= 0xFF00 | v;
        break;
    case REG_ISRA:
        mfp.isr &= (v << 8) | 0x00FF;
        break;
    case REG_ISRB:
        mfp.isr &= 0xFF00 | v;
        break;
    case REG_IMRA:
        mfp.next_stale = true;
        mfp.imr = (mfp.imr & 0x00FF) | (v << 8);
        break;
    case REG_IMRB:
        mfp.next_stale = true;
        mfp.imr = (mfp.imr & 0xFF00) | v;
        break;
    case REG_VR:
        mfp.vr = v;
        if (!(v & VR_SOFTWARE_EOI)) {
            mfp.isr = 0;
        }
        break;
    case REG_TACR:
        timer_set_mode(MFP_TIMER_A, v & 0x0F);
        break;
    case REG_TBCR:
        timer_set_mode(MFP_TIMER_B, v & 0x0F);
        break;
    case REG_TCDCR:
        timer_set_mode(MFP_TIMER_C, (v >> 4) & 7);
        timer_set_mode(MFP_TIMER_D, v & 7);
        break;
    case REG_TADR:  timer_write_data(MFP_TIMER_A, v); break;
    case REG_TBDR:  timer_write_data(MFP_TIMER_B, v); break;
    case REG_TCDR:  timer_write_data(MFP_TIMER_C, v); break;
    case REG_TDDR:  timer_write_data(MFP_TIMER_D, v); break;
    case REG_SCR:   mfp.scr = v; break;
    case REG_UCR:   mfp.ucr = v; break;
#ifdef ST_TT
    case REG_RSR:
        /* (the receiver off: its status and buffer cleared) */
        mfp.rsr = (v & RSR_RX_ENABLE) ? (mfp.rsr & 0xF0) | (v & 0x0F) : (v & 0x0F);
        usart_step();
        break;
    case REG_TSR:
        if ((v & TSR_TX_ENABLE) && !(mfp.tsr & TSR_TX_ENABLE)) {
            mfp.tx_written = mfp.time;      /* (a waiting byte starts now) */
        }
        mfp.tsr = (mfp.tsr & TSR_BUFFER_EMPTY) | (v & 0x2F);
        usart_step();
        break;
    case REG_UDR:
        mfp.tx_buffer = v;
        mfp.tx_written = mfp.time;
        mfp.tsr &= ~TSR_BUFFER_EMPTY;
        usart_step();
        break;
#else
    case REG_RSR:   mfp.rsr = v; break;
    case REG_TSR:   mfp.tsr = (v & 0x0F) | TSR_BUFFER_EMPTY; break;
    case REG_UDR:   break;
#endif
    }
    st_update_irq();
    /* A timer started or changed, an interrupt enabled: the next event may
     * now come before the end the frame loop planned the 68000's slice to
     * (only then: a raster handler writes Timer B three times a line)
     */
    if (st.cpu_running && (reg == REG_IERA || reg == REG_IERB || reg == REG_IMRA || reg == REG_IMRB ||
                           (reg >= REG_TACR && reg <= REG_TDDR)) &&
        mfp_next_event() < st.slice_end_bus) {
        m68k_end_timeslice();
    }
}
