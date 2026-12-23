/*
 * P4OS - HID devices that do not come by USB (aos_usb_hid_p4.c).
 *
 * Whoever has a device's report descriptor and its reports by another way
 * hands them here, and it is one more keyboard, mouse or gamepad: the same
 * key layout and repeat, the same pointer, the same calls for the apps
 * (aos_hal_usb_kbd_*, aos_hal_hid_*). Only the board's Bluetooth does today
 * (components/aos_ble/aos_ble_input.c), from one thread of its own.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* The two queues the readers wait on; aos_hal_init() calls it. */
void aos_p4_hid_init(void);

/* A device in: its slot, or -1 (no room, no memory). caps, which may be
 * NULL, lights its Caps Lock when any keyboard's changes. */
int  aos_p4_hid_ext_open(const char *name, const uint8_t *desc, int len, void (*caps)(void *arg, bool on), void *arg);
/* One input report, without its ID (0 when the descriptor has none). */
void aos_p4_hid_ext_report(int slot, uint8_t id, const uint8_t *r, int len);
void aos_p4_hid_ext_close(int slot);
/* Every 20 ms while it answers true: a key is held and repeats. */
bool aos_p4_hid_ext_tick(void);
