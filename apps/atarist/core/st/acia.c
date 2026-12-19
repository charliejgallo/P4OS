/*
 * MC6850 ACIAs ($FFFC00 keyboard, $FFFC04 MIDI) and the HD6301 IKBD
 * behind the keyboard ACIA: keyboard, mouse, joysticks and its clock.
 *
 * Host input arrives from other tasks (Bluetooth, USB, the Tab5 Keyboard,
 * the touchpad, the console) through a queue and is turned into IKBD
 * packets on the emulation side. IKBD bytes are delivered at the real
 * 7812.5 baud pace. The mouse's relative motion is summed and sent when the
 * line is free, as the 6301 does, not queued packet by packet.
 */
#include <string.h>
#include <time.h>
#include "st_internal.h"

#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
#define LOCK()      portENTER_CRITICAL(&s_lock)
#define UNLOCK()    portEXIT_CRITICAL(&s_lock)
#else
#define LOCK()
#define UNLOCK()
#endif

#define ACIA_RDRF           0x01
#define ACIA_TDRE           0x02
#define ACIA_OVRN           0x20
#define ACIA_IRQ            0x80
#define ACIA_CR_RX_IRQ      0x80
#define ACIA_CR_TX_MASK     0x60
#define ACIA_CR_TX_IRQ      0x20

/* 10 bits per byte at 7812.5 baud */
#define IKBD_BYTE_CYCLES    (ST_CPU_HZ / 781)

#define OUT_QUEUE_SIZE      256
#define EVENT_QUEUE_SIZE    64

typedef struct {
    uint8_t control;
    uint8_t status;
    uint8_t rx_data;
} acia_t;

enum { EV_KEY, EV_MOUSE, EV_JOYSTICK };

typedef struct {
    uint8_t type;
    uint8_t code;           /* key scancode, joystick port */
    uint8_t value;          /* key pressed, mouse buttons, joystick state */
    int16_t dx, dy;
} input_event_t;

enum { MOUSE_RELATIVE, MOUSE_ABSOLUTE, MOUSE_KEYCODE, MOUSE_OFF };
enum { JOY_EVENT, JOY_INTERROGATE, JOY_OFF };

static struct {
    acia_t kbd, midi;

    /* IKBD -> ACIA byte stream */
    uint8_t out[OUT_QUEUE_SIZE];
    uint16_t out_head, out_tail;
    int out_delay;

    /* ACIA -> IKBD command parser */
    uint8_t cmd[8];
    int cmd_len, cmd_need;

    int mouse_mode;
    int joy_mode;
    bool y_at_bottom;
    bool paused;
    uint8_t buttons;            /* bit 1 left, bit 0 right (IKBD order) */
    /* Relative mode: the motion not sent yet, and the buttons last sent.
     * The 6301 counts the mouse's steps and sends a packet when the line is
     * free, so a host mouse reporting more often than 7812.5 baud carries
     * (Windows' at 1000 Hz: 3000 bytes a second against 781) is summed.
     * Queued as packets, it filled the output queue, out_byte() dropped
     * bytes inside packets and TOS read the rest out of step: the pointer
     * jumped, menus opened (2026-12-18, sdltt and sdlste on Windows)
     */
    int rel_dx, rel_dy;
    uint8_t rel_buttons;
    int abs_x, abs_y, abs_max_x, abs_max_y;
    uint8_t joystick[2];

    time_t clock_epoch;          /* midnight local time on 1980-01-01 */
    time_t clock_offset;         /* guest-set time minus monotonic seconds, or 0 */
} ikbd;

/* Producers on several tasks (taking turns under the lock), one consumer
 * (the emulation)
 */
static input_event_t events[EVENT_QUEUE_SIZE];
static volatile uint32_t ev_head, ev_tail;

#ifdef ST_TT
/* MIDI (the TT's and the Falcon's line, st.h): the ACIA's transmit data
 * register and shift register, the receive queue (the front end's task
 * fills it, the emulation empties it), each byte 10 bits at 31250 baud
 */
#define MIDI_BYTE_CYCLES    (ST_CPU_HZ * 10 / 31250)
#define MIDI_QUEUE          256
static struct {
    void (*tx)(uint8_t byte);
    uint8_t tdr, shift;
    bool tdr_full, shifting;
    int tx_delay, rx_delay;
    uint8_t rx[MIDI_QUEUE];
    volatile uint32_t rx_head, rx_tail;
} midi;
#endif

static void push_event(const input_event_t *ev)
{
    LOCK();
    uint32_t head = __atomic_load_n(&ev_head, __ATOMIC_RELAXED);
    uint32_t tail = __atomic_load_n(&ev_tail, __ATOMIC_ACQUIRE);
    if (head - tail < EVENT_QUEUE_SIZE) {   /* full: dropped */
        events[head % EVENT_QUEUE_SIZE] = *ev;
        __atomic_store_n(&ev_head, head + 1, __ATOMIC_RELEASE);
    }
    UNLOCK();
}

void st_ikbd_key(uint8_t scancode, bool pressed)
{
    input_event_t ev = { .type = EV_KEY, .code = scancode & 0x7F, .value = pressed };
    push_event(&ev);
}

void st_ikbd_mouse(int dx, int dy, bool left, bool right)
{
    input_event_t ev = {
        .type = EV_MOUSE,
        .value = (left ? 2 : 0) | (right ? 1 : 0),
        .dx = dx, .dy = dy,
    };
    push_event(&ev);
}

void st_ikbd_joystick(int port, uint8_t state)
{
    input_event_t ev = { .type = EV_JOYSTICK, .code = port & 1, .value = state };
    push_event(&ev);
}

/* ---- ACIA ---- */

static void update_irq_line(void)
{
    acia_t *acias[2] = { &ikbd.kbd, &ikbd.midi };
    bool irq = false;
    for (int i = 0; i < 2; i++) {
        acia_t *a = acias[i];
        bool rx = (a->control & ACIA_CR_RX_IRQ) && (a->status & ACIA_RDRF);
        bool tx = (a->control & ACIA_CR_TX_MASK) == ACIA_CR_TX_IRQ && (a->status & ACIA_TDRE);
        if (rx || tx) {
            a->status |= ACIA_IRQ;
            irq = true;
        } else {
            a->status &= ~ACIA_IRQ;
        }
    }
    mfp_set_gpip(MFP_GPIP_ACIA, !irq);
}

static void acia_master_reset(acia_t *a)
{
    a->status = ACIA_TDRE;
    a->rx_data = 0;
}

/* ---- IKBD output ---- */

static void out_byte(uint8_t b)
{
    if ((uint16_t)(ikbd.out_head - ikbd.out_tail) < OUT_QUEUE_SIZE) {
        ikbd.out[ikbd.out_head++ % OUT_QUEUE_SIZE] = b;
    }
}

static int clamp8(int v)
{
    return v < -128 ? -128 : v > 127 ? 127 : v;
}

/* One relative packet: the buttons and what has moved since the last (at
 * most 127 each way, the rest in the next ones); whole packets only, so
 * with no room for one it waits
 */
static void send_rel_packet(void)
{
    if ((uint16_t)(ikbd.out_head - ikbd.out_tail) > OUT_QUEUE_SIZE - 3) {
        return;
    }
    int px = clamp8(ikbd.rel_dx), py = clamp8(ikbd.rel_dy);
    out_byte(0xF8 | ikbd.buttons);
    out_byte(px);
    out_byte(py);
    ikbd.rel_dx -= px;
    ikbd.rel_dy -= py;
    ikbd.rel_buttons = ikbd.buttons;
}

static uint8_t bcd(int v)
{
    return ((v / 10) << 4) | (v % 10);
}

static int from_bcd(uint8_t b)
{
    return (b >> 4) * 10 + (b & 0x0F);
}

static void send_abs_position(void)
{
    int y = ikbd.y_at_bottom ? ikbd.abs_max_y - ikbd.abs_y : ikbd.abs_y;
    out_byte(0xF7);
    out_byte(ikbd.buttons);
    out_byte(ikbd.abs_x >> 8);
    out_byte(ikbd.abs_x);
    out_byte(y >> 8);
    out_byte(y);
}

static void handle_event(const input_event_t *ev)
{
    switch (ev->type) {
    case EV_KEY:
        out_byte(ev->value ? ev->code : (ev->code | 0x80));
        break;

    case EV_MOUSE: {
        if (ikbd.mouse_mode == MOUSE_RELATIVE) {
            if (ev->value != ikbd.buttons && ikbd.buttons != ikbd.rel_buttons) {
                send_rel_packet();      /* the change before this one not sent yet: first */
            }
            ikbd.buttons = ev->value;
            ikbd.rel_dx += ev->dx;
            ikbd.rel_dy += ikbd.y_at_bottom ? -ev->dy : ev->dy;
            break;                      /* sent by acia_advance() when the line is free */
        }
        ikbd.buttons = ev->value;
        if (ikbd.mouse_mode == MOUSE_ABSOLUTE) {
            ikbd.abs_x += ev->dx;
            ikbd.abs_y += ev->dy;
            ikbd.abs_x = ikbd.abs_x < 0 ? 0 : ikbd.abs_x > ikbd.abs_max_x ? ikbd.abs_max_x : ikbd.abs_x;
            ikbd.abs_y = ikbd.abs_y < 0 ? 0 : ikbd.abs_y > ikbd.abs_max_y ? ikbd.abs_max_y : ikbd.abs_y;
        }
        break;
    }

    case EV_JOYSTICK:
        ikbd.joystick[ev->code] = ev->value;
        if (ikbd.joy_mode == JOY_EVENT) {
            out_byte(0xFE + ev->code);
            out_byte(ev->value);
        }
        break;
    }
}

/* Number of parameter bytes that follow each IKBD command */
static int command_params(uint8_t c)
{
    switch (c) {
    case 0x80: return 1;
    case 0x07: return 1;
    case 0x09: return 4;
    case 0x0A: return 2;
    case 0x0B: return 2;
    case 0x0C: return 2;
    case 0x0E: return 5;
    case 0x17: return 1;
    case 0x19: return 6;
    case 0x1B: return 6;
    case 0x20: return 3;
    case 0x21: return 2;
    case 0x22: return 2;
    default:   return 0;
    }
}

static void ikbd_reset(void)
{
    ikbd.mouse_mode = MOUSE_RELATIVE;
    ikbd.joy_mode = JOY_EVENT;
    ikbd.y_at_bottom = false;
    ikbd.paused = false;
    ikbd.buttons = 0;
    ikbd.rel_dx = ikbd.rel_dy = 0;
    ikbd.rel_buttons = 0;
    ikbd.abs_x = ikbd.abs_y = 0;
    ikbd.abs_max_x = 320;
    ikbd.abs_max_y = 200;
    ikbd.out_head = ikbd.out_tail = 0;
}

/* The host build's clock: from its start (ST_TIME, or the host's time) on
 * by emulated time, not the host's: the host runs far faster than real
 * time, and as fast as its load lets it (a program may time something by
 * the clock); -1 on the boards (their time is real time)
 */
time_t st_clock_base = -1;

static time_t emulated_seconds(void)
{
    return (time_t)(st.frames / 50);
}

static time_t monotonic_seconds(void)
{
    if (st_clock_base >= 0) {
        return emulated_seconds();
    }
    struct timespec now;
    return clock_gettime(CLOCK_MONOTONIC, &now) == 0 ? now.tv_sec : 0;
}

/* When the board clock is unset, show a running clock at the start of
 * TOS's date range. A guest-set clock advances independently of NTP. */
time_t ikbd_clock_now(void)
{
#ifdef ST_TT
    if (ST_030()) {
        return tt_rtc_now();                /* (the TT's and the Falcon's clock is the MC146818: tt_rtc.c) */
    }
#endif
    LOCK();
    time_t offset = ikbd.clock_offset;
    time_t epoch = ikbd.clock_epoch;
    UNLOCK();
    if (offset) {
        return offset + monotonic_seconds();
    }
    time_t now = st_clock_base >= 0 ? st_clock_base + emulated_seconds() : time(NULL);
    return now >= epoch ? now : epoch + monotonic_seconds();
}

void st_get_ikbd_status(st_ikbd_status_t *status)
{
    status->mouse_mode = ikbd.mouse_mode;
    status->joystick_mode = ikbd.joy_mode;
    status->paused = ikbd.paused;
    status->buttons = ikbd.buttons;
    status->clock = ikbd_clock_now();
}

static void clock_set(int year, int month, int day, int hour, int minute, int second)
{
    struct tm tm = {
        .tm_year = (year < 80 ? year + 100 : year), .tm_mon = month - 1, .tm_mday = day,
        .tm_hour = hour, .tm_min = minute, .tm_sec = second, .tm_isdst = -1,
    };
    time_t when = mktime(&tm);
    if (when != (time_t)-1) {
        time_t offset = when - monotonic_seconds();
        LOCK();
        ikbd.clock_offset = offset;
        UNLOCK();
        gemdos_clock_set();
    }
}

static void run_command(const uint8_t *c)
{
    switch (c[0]) {
    case 0x80:
        if (c[1] == 0x01) {
            ikbd_reset();
            out_byte(0xF1);     /* reset complete, firmware version */
        }
        break;
    case 0x08:
        ikbd.mouse_mode = MOUSE_RELATIVE;
        ikbd.rel_dx = ikbd.rel_dy = 0;      /* (nothing from before to send) */
        ikbd.rel_buttons = ikbd.buttons;
        break;
    case 0x09:
        ikbd.mouse_mode = MOUSE_ABSOLUTE;
        ikbd.abs_max_x = (c[1] << 8) | c[2];
        ikbd.abs_max_y = (c[3] << 8) | c[4];
        break;
    case 0x0A: ikbd.mouse_mode = MOUSE_KEYCODE; break;
    case 0x0D: send_abs_position(); break;
    case 0x0E:
        ikbd.abs_x = (c[2] << 8) | c[3];
        ikbd.abs_y = (c[4] << 8) | c[5];
        break;
    case 0x0F: ikbd.y_at_bottom = true; break;
    case 0x10: ikbd.y_at_bottom = false; break;
    case 0x11: ikbd.paused = false; break;
    case 0x12: ikbd.mouse_mode = MOUSE_OFF; break;
    case 0x13: ikbd.paused = true; break;
    case 0x14: ikbd.joy_mode = JOY_EVENT; break;
    case 0x15: ikbd.joy_mode = JOY_INTERROGATE; break;
    case 0x16:
        out_byte(0xFD);
        out_byte(ikbd.joystick[0]);
        out_byte(ikbd.joystick[1]);
        break;
    case 0x1A: ikbd.joy_mode = JOY_OFF; break;
    case 0x1B:
        clock_set(from_bcd(c[1]), from_bcd(c[2]), from_bcd(c[3]),
                  from_bcd(c[4]), from_bcd(c[5]), from_bcd(c[6]));
        break;
    case 0x1C: {
        time_t t = ikbd_clock_now();
        struct tm tm;
        localtime_r(&t, &tm);
        out_byte(0xFC);
        out_byte(bcd(tm.tm_year % 100));
        out_byte(bcd(tm.tm_mon + 1));
        out_byte(bcd(tm.tm_mday));
        out_byte(bcd(tm.tm_hour));
        out_byte(bcd(tm.tm_min));
        out_byte(bcd(tm.tm_sec));
        break;
    }
    default:
        break;      /* threshold, scale, keycode joystick, memory access: ignored */
    }
}

bool st_debug_ikbd;                     /* log commands and replies (the host build's ST_IKBDLOG) */

static void ikbd_receive(uint8_t b)
{
    if (st_debug_ikbd) {
        ST_LOGI("IKBD <- $%02X, frame %u line %d", b, (unsigned)st.frames, st.line);
    }
    if (ikbd.cmd_len == 0) {
        ikbd.cmd_need = 1 + command_params(b);
    }
    ikbd.cmd[ikbd.cmd_len++] = b;
    if (ikbd.cmd_len >= ikbd.cmd_need) {
        run_command(ikbd.cmd);
        ikbd.cmd_len = 0;
    }
}

#ifdef ST_TT
void st_tt_midi_tx(void (*tx)(uint8_t byte))
{
    midi.tx = tx;
}

bool st_tt_midi_receive(uint8_t byte)
{
    uint32_t head = midi.rx_head, tail = __atomic_load_n(&midi.rx_tail, __ATOMIC_ACQUIRE);
    if (head - tail >= MIDI_QUEUE) {
        return false;
    }
    midi.rx[head % MIDI_QUEUE] = byte;
    __atomic_store_n(&midi.rx_head, head + 1, __ATOMIC_RELEASE);
    return true;
}

/* A line's time on the MIDI ACIA: the byte shifting out, the next in */
static void midi_advance(int cycles)
{
    acia_t *a = &ikbd.midi;
    bool changed = false;
    if (midi.shifting && (midi.tx_delay -= cycles) <= 0) {
        if (midi.tx) {
            midi.tx(midi.shift);
        }
        if (midi.tdr_full) {
            midi.shift = midi.tdr;
            midi.tdr_full = false;
            midi.tx_delay += MIDI_BYTE_CYCLES;
            a->status |= ACIA_TDRE;
        } else {
            midi.shifting = false;
        }
        changed = true;
    }
    if (midi.rx_delay > 0) {
        midi.rx_delay -= cycles;
    }
    uint32_t tail = midi.rx_tail;
    if (midi.rx_delay <= 0 && tail != __atomic_load_n(&midi.rx_head, __ATOMIC_ACQUIRE)) {
        if (a->status & ACIA_RDRF) {
            a->status |= ACIA_OVRN;         /* (the one before not read in time) */
        }
        a->rx_data = midi.rx[tail % MIDI_QUEUE];
        a->status |= ACIA_RDRF;
        __atomic_store_n(&midi.rx_tail, tail + 1, __ATOMIC_RELEASE);
        midi.rx_delay = MIDI_BYTE_CYCLES;
        changed = true;
    }
    if (changed) {
        update_irq_line();
    }
}
#endif

/* Called once per scanline */
void acia_advance(int cpu_cycles)
{
#ifdef ST_TT
    if (st.model == ST_MODEL_TT || ST_FALCON()) {
        midi_advance(cpu_cycles);
    }
#endif
    uint32_t tail = ev_tail;
    uint32_t head = __atomic_load_n(&ev_head, __ATOMIC_ACQUIRE);
    while (tail != head) {
        handle_event(&events[tail % EVENT_QUEUE_SIZE]);
        tail++;
    }
    __atomic_store_n(&ev_tail, tail, __ATOMIC_RELEASE);
    if (ikbd.mouse_mode == MOUSE_RELATIVE && ikbd.out_head == ikbd.out_tail &&
        (ikbd.rel_dx || ikbd.rel_dy || ikbd.buttons != ikbd.rel_buttons)) {
        send_rel_packet();              /* the line free: what has moved since the last */
    }

    if (ikbd.out_delay > 0) {
        ikbd.out_delay -= cpu_cycles;
        return;
    }
    if (ikbd.paused || ikbd.out_head == ikbd.out_tail) {
        return;
    }
    acia_t *a = &ikbd.kbd;
    if (a->status & ACIA_RDRF) {
        a->status |= ACIA_OVRN;     /* previous byte not read in time */
    }
    a->rx_data = ikbd.out[ikbd.out_tail++ % OUT_QUEUE_SIZE];
    a->status |= ACIA_RDRF;
    if (st_debug_ikbd) {
        ST_LOGI("IKBD -> $%02X, frame %u line %d", a->rx_data, (unsigned)st.frames, st.line);
    }
    ikbd.out_delay = IKBD_BYTE_CYCLES;
    update_irq_line();
}

/* ---- Typing ----
 *
 * st_type() adds at type_in, the emulation types from type_out (counts that
 * run on): a character's key (with Left Shift if TOS's shifted table has it)
 * down for 2 frames, up for 2, its make and break codes as the IKBD sends
 * them. The keys come from TOS's own tables (Keytbl's unshifted one, the
 * shifted one 128 bytes on: the ROM's language), found in the ROM by their
 * Esc and digits; US ones if a ROM has none so.
 */
#define TYPE_MAX    1024            /* power of two */
#define KEY_LSHIFT  0x2A

static char type_text[TYPE_MAX];
static uint32_t type_in, type_out;
static int type_phase, type_code = -1;
static bool type_shift;
static int32_t keytab = -2;         /* the ROM's unshifted table (-1: none, -2: not looked yet) */

static const char us_plain[] =
    "\0\x1b" "1234567890-=\b\t" "qwertyuiop[]\r\0" "asdfghjkl;'`\0\\" "zxcvbnm,./\0\0\0 ";
static const char us_shifted[] =
    "\0\x1b" "!@#$%^&*()_+\b\t" "QWERTYUIOP{}\r\0" "ASDFGHJKL:\"~\0|" "ZXCVBNM<>?\0\0\0 ";

static uint8_t rom_byte(uint32_t i)
{
    return st.rom[i ^ 1];
}

static void find_keytab(void)
{
    static const char digits[] = "\x1b" "1234567890";
    keytab = -1;
    for (uint32_t i = 1; st.rom && i + sizeof(digits) + 256 < st.rom_size; i++) {
        uint32_t k = 0;
        while (k < sizeof(digits) - 1 && rom_byte(i + k) == (uint8_t)digits[k]) {
            k++;
        }
        if (k == sizeof(digits) - 1 && rom_byte(i - 1) == 0) {
            keytab = (int32_t)i - 1;
            return;
        }
    }
}

/* The scancode typing c, and whether with Shift; false if none */
static bool char_key(char c, int *code, bool *shift)
{
    if (keytab == -2) {
        find_keytab();
    }
    uint8_t want = c == '\n' ? '\r' : (uint8_t)c;
    /* (to $60, the ISO key left of Z: the UK TOS's \ and |, the German
     * one's < and >; the lower keys first, so the US ones as before)
     */
    int n = keytab >= 0 ? 0x61 : (int)sizeof(us_plain) - 1;
    for (int s = 0; s < 2; s++) {
        for (int k = 1; k < n; k++) {
            uint8_t got = keytab >= 0 ? rom_byte(keytab + s * 128 + k)
                                      : (uint8_t)(s ? us_shifted : us_plain)[k];
            if (got == want && want != 0) {
                *code = k;
                *shift = s;
                return true;
            }
        }
    }
    return false;
}

void st_type(const char *text)
{
    LOCK();
    uint32_t in = type_in;
    for (; *text && in - __atomic_load_n(&type_out, __ATOMIC_ACQUIRE) < TYPE_MAX; text++) {
        type_text[in++ % TYPE_MAX] = *text;
    }
    __atomic_store_n(&type_in, in, __ATOMIC_RELEASE);
    UNLOCK();
}

bool st_typing(void)
{
    return __atomic_load_n(&type_in, __ATOMIC_ACQUIRE) != __atomic_load_n(&type_out, __ATOMIC_ACQUIRE);
}

void acia_frame(void)
{
    uint32_t out = type_out;
    if (out == __atomic_load_n(&type_in, __ATOMIC_ACQUIRE)) {
        return;
    }
    if (type_phase == 0) {
        if (!char_key(type_text[out % TYPE_MAX], &type_code, &type_shift)) {
            __atomic_store_n(&type_out, out + 1, __ATOMIC_RELEASE);    /* no key types it */
            return;
        }
        if (type_shift) {
            out_byte(KEY_LSHIFT);
        }
        out_byte((uint8_t)type_code);
    } else if (type_phase == 2) {
        out_byte((uint8_t)type_code | 0x80);
        if (type_shift) {
            out_byte(KEY_LSHIFT | 0x80);
        }
    }
    if (++type_phase >= 4) {
        type_phase = 0;
        type_code = -1;
        __atomic_store_n(&type_out, out + 1, __ATOMIC_RELEASE);
    }
}

void acia_reset(void)
{
    struct tm boot_epoch = { .tm_year = 80, .tm_mday = 1, .tm_isdst = -1 };
    time_t epoch = mktime(&boot_epoch);
    LOCK();
    ikbd.clock_epoch = epoch;
    UNLOCK();
    acia_master_reset(&ikbd.kbd);
    acia_master_reset(&ikbd.midi);
    ikbd.kbd.control = ikbd.midi.control = 0;
#ifdef ST_TT
    midi.tdr_full = midi.shifting = false;
    midi.rx_delay = 0;
#endif
    ikbd.cmd_len = 0;
    ikbd.out_delay = 0;
    ikbd_reset();
    update_irq_line();
    __atomic_store_n(&type_out, __atomic_load_n(&type_in, __ATOMIC_ACQUIRE), __ATOMIC_RELEASE);
    type_phase = 0;
    type_code = -1;
    keytab = -2;                    /* (another TOS, after a restart) */
}

uint8_t acia_read(uint32_t address)
{
    acia_t *a = (address & 4) ? &ikbd.midi : &ikbd.kbd;
    if (address & 1) {
        return 0xFF;
    }
    if ((address & 2) == 0) {
        return a->status;
    }
    uint8_t data = a->rx_data;
    a->status &= ~(ACIA_RDRF | ACIA_OVRN);
    update_irq_line();
    return data;
}

void acia_write(uint32_t address, uint8_t value)
{
    acia_t *a = (address & 4) ? &ikbd.midi : &ikbd.kbd;
    if (address & 1) {
        return;
    }
    if ((address & 2) == 0) {
        if ((value & 0x03) == 0x03) {
            acia_master_reset(a);
#ifdef ST_TT
            if (a == &ikbd.midi) {
                midi.tdr_full = midi.shifting = false;  /* (its transmitter stopped too) */
            }
#endif
        }
        a->control = value;
    } else if (a == &ikbd.kbd) {
        ikbd_receive(value);
    }
#ifdef ST_TT
    else if (st.model == ST_MODEL_TT || ST_FALCON()) {
        midi.tdr = value;                   /* (a byte written over an unsent one replaces it) */
        midi.tdr_full = true;
        a->status &= ~ACIA_TDRE;
        if (!midi.shifting) {
            midi.shift = midi.tdr;
            midi.tdr_full = false;
            midi.shifting = true;
            midi.tx_delay = MIDI_BYTE_CYCLES;
            a->status |= ACIA_TDRE;
        }
    }
#endif
    update_irq_line();
}
