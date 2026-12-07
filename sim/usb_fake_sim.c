/*
 * P4OS simulator - made-up USB devices for the raw access (aos_hal_usb_raw_*,
 * aos_hal_usb_devices), so an app that looks at USB devices (the USB
 * analyser) runs with something on the host and without touching the Mac's
 * own devices.
 *
 * Only with P4_SIM_USB=fake. The host reads as on, and these hang from it,
 * as the board would list them:
 *
 *   21/23 (Full Speed), behind a hub of 4 ports
 *     1  a keyboard with media keys (low speed, HID, two interfaces)  keyboard, media keys
 *     2  a serial port (CDC-ACM, like a Pico)                         serial
 *     3  a MIDI keyboard (USB MIDI 1.0)                               MIDI
 *     4  a knob (HID, a multi-axis controller nothing on the board takes)
 *     (the hub itself: address 8, on the bus)
 *   25/27 (High Speed), behind a hub of 4 ports
 *     1  a webcam (UVC 1.1, MJPEG) with a microphone (UAC 1)         camera, microphone
 *     2  a loopback test device (Linux's Gadget Zero, two configurations)
 *     3  a pendrive (bulk-only mass storage, SCSI)                    /usb
 *     4  a mouse, refused (low speed behind a high-speed hub: aos_hal_usb_refused)
 *     (the hub itself: address 9, with a supply of its own)
 *
 * Every device answers the standard requests from its descriptors (device,
 * configuration, strings in each of its languages, the device qualifier on
 * the High-Speed ones), and its class's harmless ones: HID's GET_REPORT,
 * GET_IDLE and GET_PROTOCOL, CDC's GET_LINE_CODING, mass storage's
 * GET_MAX_LUN. The knob sends a report every 10 ms on its interrupt
 * endpoint and the keyboard "types" in its GET_REPORT; Gadget Zero gives back
 * on 0x81 what it took on 0x01, at about High Speed's pace.
 *
 * As on the board, the interfaces a system driver holds cannot be claimed,
 * and opening a device adds its owner to the device's "uses" for good
 * (aos_usb_raw_p4.c does that through aos_p4_usb_dev_use).
 *
 * usb_raw_sim.c sends every call here while P4_SIM_USB=fake; without
 * libusb (no usb_raw_sim.c) this file is the HAL's raw access itself.
 */
#include "aos_hal.h"

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define W(x) (uint8_t)((x) & 0xFF), (uint8_t)(((x) >> 8) & 0xFF)
#define DW(x) (uint8_t)((x) & 0xFF), (uint8_t)(((x) >> 8) & 0xFF), (uint8_t)(((x) >> 16) & 0xFF), (uint8_t)(((x) >> 24) & 0xFF)
#define T0 0                    /* a wTotalLength filled in at start */

/* ---- the keyboard: boot keyboard + media and system keys ---- */

static const uint8_t KBD_REPORT[] = {
    0x05, 0x01, 0x09, 0x06, 0xA1, 0x01,             /* Generic Desktop, Keyboard, Application */
    0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
    0x95, 0x01, 0x75, 0x08, 0x81, 0x01,             /* reserved byte */
    0x95, 0x05, 0x75, 0x01, 0x05, 0x08, 0x19, 0x01, 0x29, 0x05, 0x91, 0x02,      /* LEDs */
    0x95, 0x01, 0x75, 0x03, 0x91, 0x01,
    0x95, 0x06, 0x75, 0x08, 0x15, 0x00, 0x25, 0x65, 0x05, 0x07, 0x19, 0x00, 0x29, 0x65, 0x81, 0x00,
    0xC0,
};
static const uint8_t KBD_MEDIA_REPORT[] = {
    0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, 0x85, 0x01,  /* Consumer Control, report 1 */
    0x15, 0x00, 0x26, 0xFF, 0x03, 0x19, 0x00, 0x2A, 0xFF, 0x03, 0x75, 0x10, 0x95, 0x01, 0x81, 0x00,
    0xC0,
    0x05, 0x01, 0x09, 0x80, 0xA1, 0x01, 0x85, 0x02,  /* System Control, report 2 */
    0x19, 0x81, 0x29, 0x83, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x03, 0x81, 0x02,
    0x95, 0x05, 0x81, 0x01,
    0xC0,
};
static const uint8_t KBD_DEV[] = { 18, 1, W(0x0110), 0, 0, 0, 8, W(0x1209), W(0x0001), W(0x0102), 1, 2, 3, 1 };
static uint8_t KBD_CFG[] = {
    9, 2, W(T0), 2, 1, 0, 0xA0, 50,
    9, 4, 0, 0, 1, 0x03, 0x01, 0x01, 0,
    9, 0x21, W(0x0111), 0, 1, 0x22, W(sizeof KBD_REPORT),
    7, 5, 0x81, 0x03, W(8), 10,
    9, 4, 1, 0, 1, 0x03, 0x00, 0x00, 4,
    9, 0x21, W(0x0111), 0, 1, 0x22, W(sizeof KBD_MEDIA_REPORT),
    7, 5, 0x82, 0x03, W(8), 10,
};

/* ---- the serial port: CDC-ACM with its IAD ---- */

static const uint8_t CDC_DEV[] = { 18, 1, W(0x0200), 0xEF, 0x02, 0x01, 64, W(0x1209), W(0x000A), W(0x0100), 1, 2, 3, 1 };
static uint8_t CDC_CFG[] = {
    9, 2, W(T0), 2, 1, 0, 0x80, 125,
    8, 0x0B, 0, 2, 0x02, 0x02, 0x00, 0,
    9, 4, 0, 0, 1, 0x02, 0x02, 0x00, 4,
    5, 0x24, 0x00, W(0x0110),                       /* header */
    5, 0x24, 0x01, 0x00, 1,                         /* call management */
    4, 0x24, 0x02, 0x02,                            /* ACM: line coding and serial state */
    5, 0x24, 0x06, 0, 1,                            /* union */
    7, 5, 0x83, 0x03, W(8), 16,
    9, 4, 1, 0, 2, 0x0A, 0x00, 0x00, 5,
    7, 5, 0x02, 0x02, W(64), 0,
    7, 5, 0x84, 0x02, W(64), 0,
};

/* ---- the webcam: UVC 1.1 (MJPEG, two sizes) and a UAC 1 microphone ---- */

static const uint8_t CAM_DEV[] = { 18, 1, W(0x0200), 0xEF, 0x02, 0x01, 64, W(0x1209), W(0x0C4D), W(0x0100), 1, 2, 0, 1 };
static uint8_t CAM_CFG[] = {
    9, 2, W(T0), 4, 1, 0, 0x80, 250,
    /* video */
    8, 0x0B, 0, 2, 0x0E, 0x03, 0x00, 5,
    9, 4, 0, 0, 1, 0x0E, 0x01, 0x00, 5,
    13, 0x24, 0x01, W(0x0110), W(13 + 18 + 12 + 9), DW(48000000), 1, 1,
    18, 0x24, 0x02, 1, W(0x0201), 0, 0, W(0), W(0), W(0), 3, 0x2A, 0x00, 0x02,
    12, 0x24, 0x05, 2, 1, W(0), 2, 0x7B, 0x17, 0, 0,
    9, 0x24, 0x03, 3, W(0x0101), 0, 2, 0,
    7, 5, 0x87, 0x03, W(16), 6,
    5, 0x25, 0x03, W(16),
    9, 4, 1, 0, 0, 0x0E, 0x02, 0x00, 0,
    14, 0x24, 0x01, 1, W(14 + 11 + 38 + 34 + 6), 0x81, 0, 3, 0, 0, 0, 1, 0,
    11, 0x24, 0x06, 1, 2, 0x01, 1, 0, 0, 0, 0,
    38, 0x24, 0x07, 1, 0, W(640), W(480), DW(24576000), DW(147456000), DW(614400), DW(333333), 3,
        DW(333333), DW(666666), DW(2000000),
    34, 0x24, 0x07, 2, 0, W(1280), W(720), DW(73728000), DW(442368000), DW(1843200), DW(333333), 2,
        DW(333333), DW(666666),
    6, 0x24, 0x0D, 1, 1, 4,
    9, 4, 1, 1, 1, 0x0E, 0x02, 0x00, 0,
    7, 5, 0x81, 0x05, W(0x0400), 1,
    9, 4, 1, 2, 1, 0x0E, 0x02, 0x00, 0,
    7, 5, 0x81, 0x05, W(0x0B00), 1,
    9, 4, 1, 3, 1, 0x0E, 0x02, 0x00, 0,
    7, 5, 0x81, 0x05, W(0x1400), 1,
    /* audio */
    8, 0x0B, 2, 2, 0x01, 0x01, 0x00, 6,
    9, 4, 2, 0, 0, 0x01, 0x01, 0x00, 0,
    9, 0x24, 0x01, W(0x0100), W(9 + 12 + 9 + 9), 1, 3,
    12, 0x24, 0x02, 1, W(0x0201), 0, 1, W(0), 0, 0,
    9, 0x24, 0x06, 2, 1, 1, 0x03, 0x00, 0,
    9, 0x24, 0x03, 3, W(0x0101), 0, 2, 0,
    9, 4, 3, 0, 0, 0x01, 0x02, 0x00, 0,
    9, 4, 3, 1, 1, 0x01, 0x02, 0x00, 0,
    7, 0x24, 0x01, 3, 1, W(0x0001),
    14, 0x24, 0x02, 1, 1, 2, 16, 2, 0x80, 0x3E, 0x00, 0x80, 0xBB, 0x00,
    9, 5, 0x86, 0x05, W(96), 4, 0, 0,
    7, 0x25, 0x01, 0x01, 0, W(0),
};

/* ---- Gadget Zero: loopback (configuration 1) and source/sink (2) ---- */

static const uint8_t GZ_DEV[] = { 18, 1, W(0x0200), 0xFF, 0, 0, 64, W(0x0525), W(0xA4A0), W(0x0610), 1, 2, 3, 2 };
static uint8_t GZ_CFG1[] = {
    9, 2, W(T0), 1, 1, 4, 0xC0, 1,
    9, 4, 0, 0, 2, 0xFF, 0, 0, 6,
    7, 5, 0x81, 0x02, W(512), 0,
    7, 5, 0x01, 0x02, W(512), 0,
};
static uint8_t GZ_CFG2[] = {
    9, 2, W(T0), 1, 2, 5, 0xC0, 1,
    9, 4, 0, 0, 2, 0xFF, 0, 0, 7,
    7, 5, 0x81, 0x02, W(512), 0,
    7, 5, 0x01, 0x02, W(512), 0,
    9, 4, 0, 1, 4, 0xFF, 0, 0, 7,
    7, 5, 0x81, 0x02, W(512), 0,
    7, 5, 0x01, 0x02, W(512), 0,
    7, 5, 0x82, 0x01, W(1024), 4,
    7, 5, 0x02, 0x01, W(1024), 4,
};

/* ---- the pendrive ---- */

static const uint8_t MSC_DEV[] = { 18, 1, W(0x0200), 0, 0, 0, 64, W(0x1209), W(0xD15C), W(0x0100), 1, 2, 3, 1 };
static uint8_t MSC_CFG[] = {
    9, 2, W(T0), 1, 1, 0, 0x80, 100,
    9, 4, 0, 0, 2, 0x08, 0x06, 0x50, 0,
    7, 5, 0x81, 0x02, W(512), 0,
    7, 5, 0x02, 0x02, W(512), 0,
};

/* ---- the MIDI keyboard ---- */

static const uint8_t MIDI_DEV[] = { 18, 1, W(0x0110), 0, 0, 0, 64, W(0x1209), W(0x4D4B), W(0x0100), 1, 2, 0, 1 };
static uint8_t MIDI_CFG[] = {
    9, 2, W(T0), 2, 1, 0, 0x80, 50,
    9, 4, 0, 0, 0, 0x01, 0x01, 0x00, 0,
    9, 0x24, 0x01, W(0x0100), W(9), 1, 1,
    9, 4, 1, 0, 2, 0x01, 0x03, 0x00, 0,
    7, 0x24, 0x01, W(0x0100), W(7 + 6 + 6 + 9 + 9 + 9 + 5 + 9 + 5),
    6, 0x24, 0x02, 0x01, 1, 0,
    6, 0x24, 0x02, 0x02, 2, 5,
    9, 0x24, 0x03, 0x01, 3, 1, 2, 1, 0,
    9, 0x24, 0x03, 0x02, 4, 1, 1, 1, 4,
    9, 5, 0x01, 0x02, W(64), 0, 0, 0,
    5, 0x25, 0x01, 1, 1,
    9, 5, 0x81, 0x02, W(64), 0, 0, 0,
    5, 0x25, 0x01, 1, 3,
};

/* ---- the knob: a HID nothing on the board takes ---- */

static const uint8_t KNOB_REPORT[] = {
    0x05, 0x01, 0x09, 0x08, 0xA1, 0x01,             /* Generic Desktop, Multi-axis Controller, Application */
    0x85, 0x01,
    0x09, 0x01, 0xA1, 0x00,                         /* Pointer, Physical */
    0x09, 0x30, 0x09, 0x31, 0x15, 0x00, 0x26, 0xFF, 0x0F, 0x75, 0x10, 0x95, 0x02, 0x81, 0x02,
    0xC0,
    0x09, 0x37, 0x15, 0x81, 0x25, 0x7F, 0x75, 0x08, 0x95, 0x01, 0x81, 0x06,      /* Dial, relative */
    0x05, 0x09, 0x19, 0x01, 0x29, 0x03, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x03, 0x81, 0x02,
    0x95, 0x05, 0x81, 0x03,
    0x85, 0x02, 0x06, 0x00, 0xFF, 0x09, 0x02, 0x15, 0x00, 0x26, 0xFF, 0x00, 0x75, 0x08, 0x95, 0x01, 0x91, 0x02,
    0x85, 0x03, 0x06, 0x00, 0xFF, 0x09, 0x03, 0x15, 0x00, 0x26, 0xFF, 0x00, 0x75, 0x08, 0x95, 0x04, 0xB1, 0x02,
    0xC0,
};
static const uint8_t KNOB_DEV[] = { 18, 1, W(0x0200), 0, 0, 0, 64, W(0x1209), W(0x4B4E), W(0x0100), 1, 2, 3, 1 };
static uint8_t KNOB_CFG[] = {
    9, 2, W(T0), 1, 1, 0, 0xA0, 50,
    9, 4, 0, 0, 2, 0x03, 0x00, 0x00, 0,
    9, 0x21, W(0x0111), 0, 1, 0x22, W(sizeof KNOB_REPORT),
    7, 5, 0x81, 0x03, W(16), 10,
    7, 5, 0x01, 0x03, W(16), 10,
};

/* the two hubs: Full Speed on 21/23 and on the bus, High Speed (one TT) on
 * 25/27 with a supply of its own */
static const uint8_t HUBF_DEV[] = { 18, 1, W(0x0110), 0x09, 0, 0, 64, W(0x1209), W(0x4801), W(0x0100), 1, 2, 0, 1 };
static uint8_t HUBF_CFG[] = {
    9, 2, W(T0), 1, 1, 0, 0xA0, 50,
    9, 4, 0, 0, 1, 0x09, 0x00, 0x00, 0,
    7, 5, 0x81, 0x03, W(1), 255,
};
static const uint8_t HUBH_DEV[] = { 18, 1, W(0x0200), 0x09, 0, 1, 64, W(0x1209), W(0x4802), W(0x0100), 1, 2, 0, 1 };
static uint8_t HUBH_CFG[] = {
    9, 2, W(T0), 1, 1, 0, 0xE0, 0,
    9, 4, 0, 0, 1, 0x09, 0x00, 0x00, 0,
    7, 5, 0x81, 0x03, W(1), 12,
};

/* ---- the table ---- */

typedef struct {
    uint16_t lang;
    uint8_t  index;
    const char *text;
} fstr_t;

typedef struct {
    uint8_t addr, port, hub_port, speed;
    const char *vendor, *product, *uses;
    const uint8_t *dev;
    uint8_t *cfg[2];
    size_t cfg_len[2];
    const uint8_t *hid[2];      /* report descriptors by interface */
    size_t hid_len[2];
    const fstr_t *str;
} fdev_t;

static const fstr_t KBD_STR[] = {
    { 0x0409, 1, "P4OS Test" }, { 0x0C0A, 1, "P4OS Pruebas" },
    { 0x0409, 2, "Test Keyboard" }, { 0x0C0A, 2, "Teclado de prueba" },
    { 0x0409, 3, "KB-20261202" }, { 0x0C0A, 3, "KB-20261202" },
    { 0x0409, 4, "Media keys" }, { 0x0C0A, 4, "Teclas multimedia" },
    { 0 },
};
static const fstr_t CDC_STR[] = {
    { 0x0409, 1, "P4OS Test" }, { 0x0409, 2, "Test Serial" }, { 0x0409, 3, "E6614103E7A2" },
    { 0x0409, 4, "CDC control" }, { 0x0409, 5, "CDC data" }, { 0 },
};
static const fstr_t CAM_STR[] = {
    { 0x0409, 1, "P4OS Test" }, { 0x0409, 2, "Test Camera" }, { 0x0409, 5, "Test Camera" },
    { 0x0409, 6, "Test Microphone" }, { 0 },
};
static const fstr_t GZ_STR[] = {
    { 0x0409, 1, "P4OS Test" }, { 0x0409, 2, "Gadget Zero" }, { 0x0409, 3, "GZ-0001" },
    { 0x0409, 4, "loopback" }, { 0x0409, 5, "source/sink" }, { 0x0409, 6, "loop input to output" },
    { 0x0409, 7, "source and sink data" }, { 0 },
};
static const fstr_t MSC_STR[] = {
    { 0x0409, 1, "P4OS Test" }, { 0x0409, 2, "Test Flash Drive" }, { 0x0409, 3, "070B2C4E19A3F512" }, { 0 },
};
static const fstr_t MIDI_STR[] = {
    { 0x0409, 1, "P4OS Test" }, { 0x0409, 2, "Test MIDI Keys" }, { 0x0409, 4, "MIDI Out" }, { 0x0409, 5, "MIDI In" }, { 0 },
};
static const fstr_t HUBF_STR[] = { { 0x0409, 1, "P4OS Test" }, { 0x0409, 2, "Test Hub" }, { 0 } };
static const fstr_t HUBH_STR[] = { { 0x0409, 1, "P4OS Test" }, { 0x0409, 2, "Test Hub (powered)" }, { 0 } };
static const fstr_t KNOB_STR[] = {
    { 0x0409, 1, "P4OS Test" }, { 0x0409, 2, "Test Knob" }, { 0x0409, 3, "KN-77" }, { 0 },
};

#define CFG1(a) { a, NULL }, { sizeof a, 0 }

static fdev_t F[] = {
    { 1, AOS_HAL_USB_HOST_HEADER, 1, 0, "P4OS Test", "Test Keyboard", "keyboard, media keys, system keys", KBD_DEV,
      CFG1(KBD_CFG), { KBD_REPORT, KBD_MEDIA_REPORT }, { sizeof KBD_REPORT, sizeof KBD_MEDIA_REPORT }, KBD_STR },
    { 2, AOS_HAL_USB_HOST_HEADER, 2, 1, "P4OS Test", "Test Serial", "serial", CDC_DEV, CFG1(CDC_CFG), { 0 }, { 0 },
      CDC_STR },
    { 3, AOS_HAL_USB_HOST_OTG, 1, 2, "P4OS Test", "Test Camera", "camera, microphone", CAM_DEV, CFG1(CAM_CFG), { 0 },
      { 0 }, CAM_STR },
    { 4, AOS_HAL_USB_HOST_OTG, 2, 2, "P4OS Test", "Gadget Zero", "", GZ_DEV, { GZ_CFG1, GZ_CFG2 },
      { sizeof GZ_CFG1, sizeof GZ_CFG2 }, { 0 }, { 0 }, GZ_STR },
    { 5, AOS_HAL_USB_HOST_OTG, 3, 2, "P4OS Test", "Test Flash Drive", "/usb", MSC_DEV, CFG1(MSC_CFG), { 0 }, { 0 },
      MSC_STR },
    { 6, AOS_HAL_USB_HOST_HEADER, 3, 1, "P4OS Test", "Test MIDI Keys", "MIDI", MIDI_DEV, CFG1(MIDI_CFG), { 0 }, { 0 },
      MIDI_STR },
    { 7, AOS_HAL_USB_HOST_HEADER, 4, 1, "P4OS Test", "Test Knob", "", KNOB_DEV, CFG1(KNOB_CFG), { KNOB_REPORT },
      { sizeof KNOB_REPORT }, KNOB_STR },
    { 8, AOS_HAL_USB_HOST_HEADER, 0, 1, "P4OS Test", "Test Hub", "hub", HUBF_DEV, CFG1(HUBF_CFG), { 0 }, { 0 },
      HUBF_STR },
    { 9, AOS_HAL_USB_HOST_OTG, 0, 2, "P4OS Test", "Test Hub (powered)", "hub", HUBH_DEV, CFG1(HUBH_CFG), { 0 }, { 0 },
      HUBH_STR },
};
#define NF ((int)(sizeof F / sizeof F[0]))

/* what the board adds to "uses" as apps open devices, for good */
static char s_uses[NF][40];

/* ---- the handles ---- */

#define FH_MAX 4
typedef struct {
    bool used, gone;
    int dev;                    /* index in F */
    int claimed;                /* bit per interface */
} fh_t;

static fh_t H[FH_MAX];
static pthread_mutex_t s_mx = PTHREAD_MUTEX_INITIALIZER;

/* Gadget Zero's loopback: what went out on 0x01 and has not come back */
#define GZ_FIFO (64 * 1024)
static uint8_t s_gz[GZ_FIFO];
static size_t s_gz_fill;

static int s_on = -1;

bool sim_usbfake_on(void)
{
    if (s_on < 0) {
        const char *e = getenv("P4_SIM_USB");
        s_on = e && !strcmp(e, "fake");
        if (s_on) {
            /* the configurations' wTotalLength */
            for (int i = 0; i < NF; i++)
                for (int c = 0; c < 2; c++)
                    if (F[i].cfg[c]) {
                        F[i].cfg[c][2] = (uint8_t)F[i].cfg_len[c];
                        F[i].cfg[c][3] = (uint8_t)(F[i].cfg_len[c] >> 8);
                    }
            for (int i = 0; i < NF; i++) snprintf(s_uses[i], sizeof s_uses[i], "%s", F[i].uses);
            printf("[usb] P4_SIM_USB=fake: %d made-up devices on the host\n", NF);
        }
    }
    return s_on;
}

bool sim_usbfake_owns(const void *u)
{
    return u >= (const void *)&H[0] && u < (const void *)&H[FH_MAX];
}

static uint64_t now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}

int sim_usbfake_devices(aos_usb_dev_t *out, int max)
{
    int n = 0;
    pthread_mutex_lock(&s_mx);
    for (int i = 0; i < NF && n < max; i++) {
        aos_usb_dev_t d = { 0 };
        const fdev_t *f = &F[i];
        d.addr = f->addr;
        d.port = f->port;
        d.hub_port = f->hub_port;
        d.speed = f->speed;
        d.vid = (uint16_t)(f->dev[8] | f->dev[9] << 8);
        d.pid = (uint16_t)(f->dev[10] | f->dev[11] << 8);
        d.cls = f->dev[4];
        if (d.cls == 0 || d.cls == 0xEF) {
            /* the first interface's, as aos_usb_devs_p4.c does (MIDI wins over audio control) */
            const uint8_t *c = f->cfg[0];
            d.cls = 0;
            for (size_t o = 0; o + 1 < f->cfg_len[0] && c[o]; o += c[o])
                if (c[o + 1] == 4) {
                    if (!d.cls || (d.cls == 1 && c[o + 5] == 1 && c[o + 6] == 3)) {
                        d.cls = c[o + 5];
                        d.sub = c[o + 6];
                    }
                    if (d.cls && d.cls != 1) break;
                }
        }
        snprintf(d.vendor, sizeof d.vendor, "%s", f->vendor);
        snprintf(d.product, sizeof d.product, "%s", f->product);
        snprintf(d.uses, sizeof d.uses, "%s", s_uses[i]);
        out[n++] = d;
    }
    pthread_mutex_unlock(&s_mx);
    return n;
}

void *sim_usbfake_open(uint8_t addr, const char *owner)
{
    int dev = -1;
    for (int i = 0; i < NF; i++)
        if (F[i].addr == addr) dev = i;
    if (dev < 0) return NULL;
    pthread_mutex_lock(&s_mx);
    fh_t *h = NULL;
    for (int i = 0; i < FH_MAX; i++) {
        if (H[i].used && H[i].dev == dev) {
            pthread_mutex_unlock(&s_mx);
            printf("[usb] raw: device %u is already open\n", addr);
            return NULL;
        }
        if (!H[i].used && !h) h = &H[i];
    }
    if (h) {
        memset(h, 0, sizeof *h);
        h->used = true;
        h->dev = dev;
        const char *what = owner && *owner ? owner : "app";
        char *u = s_uses[dev];
        size_t n = strlen(u);
        if (!strstr(u, what)) snprintf(u + n, sizeof s_uses[dev] - n, "%s%s", n ? ", " : "", what);
    }
    pthread_mutex_unlock(&s_mx);
    if (h) printf("[usb] raw: device %u open for %s (made up)\n", addr, owner ? owner : "app");
    return h;
}

bool sim_usbfake_gone(void *p)
{
    fh_t *h = p;
    return !h || !h->used || h->gone;
}

bool sim_usbfake_claim(void *p, int intf, int alt)
{
    fh_t *h = p;
    if (sim_usbfake_gone(h) || intf < 0 || intf > 7) return false;
    if (F[h->dev].uses[0]) {
        /* a system driver holds every interface of it */
        printf("[usb] raw: device %u interface %d: ESP_ERR_NOT_SUPPORTED (held by %s)\n", F[h->dev].addr, intf,
               F[h->dev].uses);
        return false;
    }
    (void)alt;
    h->claimed |= 1 << intf;
    return true;
}

/* the active configuration's bytes */
static const uint8_t *cfg_of(const fdev_t *f, size_t *len)
{
    *len = f->cfg_len[0];
    return f->cfg[0];
}

static int put(void *data, uint16_t len, const void *src, size_t n)
{
    if (n > len) n = len;
    memcpy(data, src, n);
    return (int)n;
}

static int string_desc(const fdev_t *f, uint8_t index, uint16_t lang, void *data, uint16_t len)
{
    uint8_t b[256];
    if (index == 0) {
        int n = 2;
        uint16_t seen[4];
        int ns = 0;
        for (const fstr_t *s = f->str; s->lang && n < 254; s++) {
            bool dup = false;
            for (int k = 0; k < ns; k++) dup |= seen[k] == s->lang;
            if (dup || ns == 4) continue;
            seen[ns++] = s->lang;
            b[n++] = (uint8_t)s->lang;
            b[n++] = (uint8_t)(s->lang >> 8);
        }
        b[0] = (uint8_t)n;
        b[1] = 3;
        return put(data, len, b, (size_t)n);
    }
    for (const fstr_t *s = f->str; s->lang; s++)
        if (s->index == index && s->lang == lang) {
            /* UTF-8 to UTF-16LE: these are all in the BMP */
            int n = 2;
            for (const unsigned char *c = (const unsigned char *)s->text; *c && n < 254;) {
                uint32_t cp = *c++;
                if (cp >= 0xC0 && (*c & 0xC0) == 0x80) {
                    if (cp < 0xE0) cp = (cp & 0x1F) << 6 | (*c++ & 0x3F);
                    else {
                        cp = (cp & 0x0F) << 12 | (uint32_t)(*c++ & 0x3F) << 6;
                        if (*c) cp |= *c++ & 0x3F;
                    }
                }
                b[n++] = (uint8_t)cp;
                b[n++] = (uint8_t)(cp >> 8);
            }
            b[0] = (uint8_t)n;
            b[1] = 3;
            return put(data, len, b, (size_t)n);
        }
    return AOS_USB_RAW_STALL;
}

/* the keyboard types "hola usb " over and over, a key every 250 ms */
static void kbd_report_at(uint8_t r[8], uint64_t us)
{
    static const uint8_t K[] = { 0x0B, 0x12, 0x0F, 0x04, 0x2C, 0x18, 0x16, 0x05, 0x2C };
    uint64_t t = us / 125000;           /* 125 ms halves: down, up */
    memset(r, 0, 8);
    if (t & 1) return;
    int k = (int)((t / 2) % (sizeof K + 3));
    if (k < (int)sizeof K) r[2] = K[k];
    if (k == 0) r[0] = 0x02;            /* left shift on the first one */
}

static void kbd_report(uint8_t r[8]) { kbd_report_at(r, now_us()); }

/* the knob: X and Y go round, the dial ticks, the buttons take turns */
static int knob_report_at(uint8_t *r, uint64_t ms)
{
    float a = (float)(ms % 4000) / 4000.0f * 6.2831853f;
    int x = 2048 + (int)(1500.0f * cosf(a)), y = 2048 + (int)(1500.0f * sinf(a));
    r[0] = 1;
    r[1] = (uint8_t)x;
    r[2] = (uint8_t)(x >> 8);
    r[3] = (uint8_t)y;
    r[4] = (uint8_t)(y >> 8);
    r[5] = (uint8_t)(int8_t)((ms / 500) % 3 == 0 ? 3 : (ms / 500) % 3 == 1 ? -2 : 0);
    r[6] = (uint8_t)(1 << ((ms / 1000) % 4)) & 0x07;
    return 7;
}

static int knob_report(uint8_t *r) { return knob_report_at(r, now_us() / 1000); }

int sim_usbfake_control(void *p, uint8_t type, uint8_t req, uint16_t value, uint16_t index, void *data, uint16_t len,
                        int timeout_ms)
{
    (void)timeout_ms;
    fh_t *h = p;
    if (sim_usbfake_gone(h)) return AOS_USB_RAW_GONE;
    const fdev_t *f = &F[h->dev];
    usleep(300);                        /* a control transfer takes a frame or so */
    uint8_t dt = (uint8_t)(value >> 8), di = (uint8_t)value;
    if (!(type & 0x80)) {
        /* host to device: the standard ones and the knob's reports are taken,
         * vendor requests are not */
        if ((type & 0x60) == 0x40) return AOS_USB_RAW_STALL;
        return len;
    }
    switch (type) {
    case 0x80:
        if (req == 0x06) {
            if (dt == 1) return put(data, len, f->dev, 18);
            if (dt == 2) {
                int n = f->dev[17];
                if (di >= n || !f->cfg[di]) return AOS_USB_RAW_STALL;
                return put(data, len, f->cfg[di], f->cfg_len[di]);
            }
            if (dt == 3) return string_desc(f, di, index, data, len);
            if (dt == 6 && f->speed == 2) {
                uint8_t q[10] = { 10, 6, f->dev[2], f->dev[3], f->dev[4], f->dev[5], f->dev[6], 64, f->dev[17], 0 };
                return put(data, len, q, sizeof q);
            }
            if (dt == 7 && f->speed == 2) {
                /* the other speed's configuration: the same, at Full Speed sizes */
                size_t n;
                const uint8_t *c = cfg_of(f, &n);
                uint8_t b[512];
                if (n > sizeof b) n = sizeof b;
                memcpy(b, c, n);
                b[1] = 7;
                for (size_t o = 0; o + 6 < n && b[o]; o += b[o])
                    if (b[o + 1] == 5 && (b[o + 3] & 3) == 2) b[o + 4] = 64, b[o + 5] = 0;
                return put(data, len, b, n);
            }
            return AOS_USB_RAW_STALL;
        }
        if (req == 0x00) {
            size_t n;
            const uint8_t *c = cfg_of(f, &n);
            uint8_t st[2] = { (uint8_t)((c[7] & 0x40) ? 1 : 0), 0 };
            return put(data, len, st, 2);
        }
        if (req == 0x08) {
            size_t n;
            uint8_t v = cfg_of(f, &n)[5];
            return put(data, len, &v, 1);
        }
        return AOS_USB_RAW_STALL;
    case 0x81:
        if (req == 0x06 && (dt == 0x22 || dt == 0x21)) {
            int i = index & 0xFF;
            if (i > 1 || !f->hid[i]) return AOS_USB_RAW_STALL;
            if (dt == 0x22) return put(data, len, f->hid[i], f->hid_len[i]);
            uint8_t d[9] = { 9, 0x21, 0x11, 0x01, 0, 1, 0x22, (uint8_t)f->hid_len[i], (uint8_t)(f->hid_len[i] >> 8) };
            return put(data, len, d, 9);
        }
        if (req == 0x00) {
            uint8_t st[2] = { 0, 0 };
            return put(data, len, st, 2);
        }
        if (req == 0x0A) {
            uint8_t v = 0;
            return put(data, len, &v, 1);
        }
        return AOS_USB_RAW_STALL;
    case 0x82:
        if (req == 0x00) {
            uint8_t st[2] = { 0, 0 };
            return put(data, len, st, 2);
        }
        return AOS_USB_RAW_STALL;
    case 0xA1: {
        int i = index & 0xFF;
        if (f->hid[0] && i <= 1 && f->hid[i]) {
            if (req == 0x01 && (value >> 8) == 1) {
                uint8_t r[16] = { 0 };
                if (f->addr == 1 && i == 0) {
                    kbd_report(r);
                    return put(data, len, r, 8);
                }
                if (f->addr == 1) {           /* media keys: nothing held */
                    r[0] = di ? di : 1;
                    return put(data, len, r, di == 2 ? 2 : 3);
                }
                return put(data, len, r, (size_t)knob_report(r));
            }
            if (req == 0x01 && (value >> 8) == 3 && di == 3) {
                uint8_t r[5] = { 3, 0x10, 0x20, 0x00, 0x7F };
                return put(data, len, r, 5);
            }
            if (req == 0x02) {
                uint8_t v = 0;
                return put(data, len, &v, 1);
            }
            if (req == 0x03) {
                uint8_t v = 1;
                return put(data, len, &v, 1);
            }
        }
        if (req == 0x21 && f->addr == 2) {    /* CDC GET_LINE_CODING: 115200 8N1 */
            uint8_t lc[7] = { 0x00, 0xC2, 0x01, 0x00, 0, 0, 8 };
            return put(data, len, lc, 7);
        }
        if (req == 0xFE && f->addr == 5) {    /* mass storage GET_MAX_LUN */
            uint8_t v = 0;
            return put(data, len, &v, 1);
        }
        return AOS_USB_RAW_STALL;
    }
    default:
        return AOS_USB_RAW_STALL;
    }
}

int sim_usbfake_transfer(void *p, uint8_t ep, void *data, int len, int timeout_ms)
{
    fh_t *h = p;
    if (sim_usbfake_gone(h)) return AOS_USB_RAW_GONE;
    const fdev_t *f = &F[h->dev];
    if (timeout_ms <= 0) timeout_ms = 1000;
    if (!h->claimed) return AOS_USB_RAW_ERROR;
    if (f->addr == 7) {                 /* the knob */
        if (!(ep & 0x80)) return ep == 0x01 ? len : AOS_USB_RAW_ERROR;
        if (ep != 0x81) return AOS_USB_RAW_ERROR;
        uint64_t t = now_us();
        uint64_t next = (t / 10000 + 1) * 10000;
        usleep((useconds_t)(next - t));
        uint8_t r[16];
        int n = knob_report(r);
        if (n > len) n = len;
        memcpy(data, r, (size_t)n);
        return n;
    }
    if (f->addr == 4) {                 /* Gadget Zero: about 38 MB/s each way */
        if (ep == 0x01) {
            pthread_mutex_lock(&s_mx);
            size_t room = GZ_FIFO - s_gz_fill, n = (size_t)len < room ? (size_t)len : room;
            memcpy(s_gz + s_gz_fill, data, n);
            s_gz_fill += n;
            pthread_mutex_unlock(&s_mx);
            if (!n) {
                usleep((useconds_t)timeout_ms * 1000);
                return AOS_USB_RAW_TIMEOUT;
            }
            usleep((useconds_t)(n / 38 + 20));
            return (int)n;
        }
        if (ep == 0x81) {
            uint64_t until = now_us() + (uint64_t)timeout_ms * 1000;
            for (;;) {
                pthread_mutex_lock(&s_mx);
                size_t n = s_gz_fill < (size_t)len ? s_gz_fill : (size_t)len;
                if (n) {
                    memcpy(data, s_gz, n);
                    memmove(s_gz, s_gz + n, s_gz_fill - n);
                    s_gz_fill -= n;
                }
                pthread_mutex_unlock(&s_mx);
                if (n) {
                    usleep((useconds_t)(n / 38 + 20));
                    return (int)n;
                }
                if (now_us() >= until) return AOS_USB_RAW_TIMEOUT;
                usleep(1000);
            }
        }
        return AOS_USB_RAW_ERROR;
    }
    usleep((useconds_t)timeout_ms * 1000);
    return AOS_USB_RAW_TIMEOUT;
}

void sim_usbfake_close(void *p)
{
    fh_t *h = p;
    if (!h || !h->used) return;
    printf("[usb] raw: device %u closed (made up)\n", F[h->dev].addr);
    pthread_mutex_lock(&s_mx);
    if (F[h->dev].addr == 4) s_gz_fill = 0;
    memset(h, 0, sizeof *h);
    pthread_mutex_unlock(&s_mx);
}

/* ---- without opening: descriptors, the detail, the HID driver's copy ---- */

static const fdev_t *fdev(uint8_t addr)
{
    for (int i = 0; i < NF; i++) if (F[i].addr == addr) return &F[i];
    return NULL;
}

int aos_hal_usb_descriptors(uint8_t addr, void *out, int max)
{
    const fdev_t *f = sim_usbfake_on() ? fdev(addr) : NULL;
    if (!f || !out || max <= 0) return 0;
    int n = max < 18 ? max : 18;
    memcpy(out, f->dev, n);
    if (n == 18) {
        int k = (int)f->cfg_len[0] < max - n ? (int)f->cfg_len[0] : max - n;
        memcpy((uint8_t *)out + n, f->cfg[0], k);
        n += k;
    }
    return n;
}

bool aos_hal_usb_device_detail(uint8_t addr, aos_usb_dev_detail_t *out)
{
    if (!out) return false;
    memset(out, 0, sizeof *out);
    out->hub_power = -1;
    const fdev_t *f = sim_usbfake_on() ? fdev(addr) : NULL;
    if (!f) return false;
    for (const fstr_t *s = f->str; s->index; s++)
        if (s->index == f->dev[16] && f->dev[16] && s->lang == 0x0409) snprintf(out->serial, sizeof out->serial, "%s", s->text);
    out->self_powered = f->cfg[0][7] & 0x40;
    out->max_power_ma = (uint16_t)(f->cfg[0][8] * 2);
    out->power = -1;
    if (f->dev[4] == 0x09) {
        out->ports = 4;                         /* a hub itself, on a root port */
        out->power = f->port == AOS_HAL_USB_HOST_OTG ? 1 : 0;
        return true;
    }
    /* the two made-up hubs: the Full-Speed one on the bus, the High-Speed
     * one with a supply of its own */
    bool hs = f->port == AOS_HAL_USB_HOST_OTG;
    out->hub_addr = hs ? 9 : 8;
    out->hub_ports = 4;
    out->hub_power = hs ? 1 : 0;
    out->hub_vid = 0x1209;
    out->hub_pid = hs ? 0x4802 : 0x4801;
    snprintf(out->hub_product, sizeof out->hub_product, "%s", hs ? "Test Hub (powered)" : "Test Hub");
    return true;
}

/* a mouse on port 4 of the High-Speed hub, refused as the board refuses a
 * low-speed device behind a high-speed hub (no transaction translator) */
int aos_hal_usb_refused(aos_usb_refused_t *out, int max)
{
    if (!sim_usbfake_on() || !out || max < 1) return 0;
    memset(out, 0, sizeof *out);
    out->port = AOS_HAL_USB_HOST_OTG;
    out->hub_addr = 9;
    out->hub_port = 4;
    out->speed = 0;
    out->reason = AOS_USB_REFUSED_TT;
    return 1;
}

/* the driver's copy: the keyboard's two interfaces and the knob, made up at
 * read time from where each was since the last read (the keyboard changes
 * every 125 ms, the knob sends every 10 ms) */
static uint8_t s_watch;
static uint64_t s_watch_ms;
static uint32_t s_watch_drop;

bool aos_hal_usb_hid_watch(uint8_t addr)
{
    if (!addr) {
        s_watch = 0;
        return true;
    }
    if (!sim_usbfake_on() || (addr != 1 && addr != 7)) return false;
    s_watch = addr;
    s_watch_ms = now_us() / 1000;
    s_watch_drop = 0;
    return true;
}

int aos_hal_usb_hid_watch_read(aos_usb_hid_report_t *out, int max)
{
    if (!s_watch || max <= 0) return 0;
    uint64_t now = now_us() / 1000, step = s_watch == 1 ? 125 : 10;
    /* the driver's queue holds 128: what came before that was lost */
    if ((now - s_watch_ms) / step > 128) {
        s_watch_drop += (uint32_t)((now - s_watch_ms) / step - 128);
        s_watch_ms = now - 128 * step;
    }
    int n = 0;
    while (n < max && s_watch_ms + step <= now) {
        s_watch_ms += step;
        aos_usb_hid_report_t *r = &out[n++];
        memset(r, 0, sizeof *r);
        r->ms = (uint32_t)s_watch_ms;
        if (s_watch == 1) {
            kbd_report_at(r->data, s_watch_ms * 1000);
            r->len = r->full = 8;
        } else {
            r->len = r->full = (uint8_t)knob_report_at(r->data, s_watch_ms);
        }
    }
    return n;
}

uint32_t aos_hal_usb_hid_watch_dropped(void) { return s_watch_drop; }

int aos_hal_usb_hid_report_desc(uint8_t addr, uint8_t intf, void *out, int max)
{
    const fdev_t *f = sim_usbfake_on() ? fdev(addr) : NULL;
    if (!f || intf > 1 || !f->hid[intf] || !out || max <= 0) return 0;
    int n = (int)f->hid_len[intf] < max ? (int)f->hid_len[intf] : max;
    memcpy(out, f->hid[intf], n);
    return n;
}

#ifndef SIM_HAVE_LIBUSB
/* no libusb, no usb_raw_sim.c: these are the HAL's */
bool aos_hal_usb_host_on(void) { return sim_usbfake_on(); }
int aos_hal_usb_devices(aos_usb_dev_t *out, int max) { return sim_usbfake_on() ? sim_usbfake_devices(out, max) : 0; }
aos_usb_raw_t *aos_hal_usb_raw_open(uint8_t addr, const char *owner)
{
    return sim_usbfake_on() ? sim_usbfake_open(addr, owner) : NULL;
}
bool aos_hal_usb_raw_claim(aos_usb_raw_t *u, int intf, int alt) { return sim_usbfake_claim(u, intf, alt); }
int aos_hal_usb_raw_control(aos_usb_raw_t *u, uint8_t type, uint8_t req, uint16_t value, uint16_t index, void *data,
                            uint16_t len, int timeout_ms)
{
    return sim_usbfake_control(u, type, req, value, index, data, len, timeout_ms);
}
int aos_hal_usb_raw_transfer(aos_usb_raw_t *u, uint8_t ep, void *data, int len, int timeout_ms)
{
    return sim_usbfake_transfer(u, ep, data, len, timeout_ms);
}
bool aos_hal_usb_raw_stream_start(aos_usb_raw_t *u, uint8_t ep, int xfer_bytes, int xfers, int ring_bytes)
{
    (void)u, (void)ep, (void)xfer_bytes, (void)xfers, (void)ring_bytes;
    return false;
}
int aos_hal_usb_raw_stream_read(aos_usb_raw_t *u, void *buf, int len, int timeout_ms)
{
    (void)u, (void)buf, (void)len, (void)timeout_ms;
    return AOS_USB_RAW_ERROR;
}
void aos_hal_usb_raw_stream_stats(aos_usb_raw_t *u, uint64_t *bytes, uint32_t *dropped, uint32_t *errors)
{
    (void)u;
    if (bytes) *bytes = 0;
    if (dropped) *dropped = 0;
    if (errors) *errors = 0;
}
void aos_hal_usb_raw_stream_stop(aos_usb_raw_t *u) { (void)u; }
bool aos_hal_usb_raw_gone(aos_usb_raw_t *u) { return sim_usbfake_gone(u); }
void aos_hal_usb_raw_close(aos_usb_raw_t *u) { sim_usbfake_close(u); }
#endif
