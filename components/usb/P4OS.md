# P4OS's copy of ESP-IDF's USB host component

This is `components/usb` of ESP-IDF release/v5.5 (c94f345e), copied into the
project so it takes precedence over ESP-IDF's own (the first commit that
adds it is the copy unchanged; `git log -- components/usb` shows what P4OS
changed since). The license is ESP-IDF's, Apache-2.0, as each file says.

**Not brought up to ESP-IDF v5.5.7 (2026-12-16).** Upstream's changes to
`components/usb` between c94f345e and v5.5.7 (the data toggle reset after an
endpoint halt, the byte count of a scatter-gather interrupt IN ending on a
short packet, the FIFO sizing for periodic OUT, the PHY's clock in low
power) merged clean with `git apply -3`, but with them a CP2102 on the
board read some 400 KB/s of a repeated pattern before its ESP32 was reset
(1.26 MB in 3 s at 115200 baud), with the DMA buffers in internal RAM; with
this copy as it was, on the same IDF, the port reads nothing until the reset
and then the ESP32's boot log, clean. So the copy stays at c94f345e until
someone finds which of the four does it with the two root ports.

## Why

ESP-IDF's host library drives one root port. The ESP32-P4 has two USB
controllers (High Speed and Full Speed), and P4OS uses both at once: a
keyboard on one and a pendrive on the other (docs/USB.md, "The pendrive
host").

## What changed

- `hub.c`: one root port per USB-OTG peripheral in `port_map`, each with its
  own state and requests. A device on a root port has `parent_dev_hdl` NULL
  and `parent_port_num` = the root port's index (the peripheral's number);
  the checks for "a root port" look at `parent_dev_hdl`, no longer at
  `parent_port_num == 0`. A device behind an external hub uses its parent's
  root port.
- Only one device can sit at address 0 (USBH and the enumeration look it up
  by address), so a connection on a root port while another device is at
  address 0 waits: `hub_root_enum_done()` (called by `usb_host.c` when an
  enumeration completes or is canceled) and every pass of `hub_process()`
  take it up once address 0 is free.
- A device on a root port whose enumeration fails (a bouncing plug, a slow
  device) is dropped as if it had gone, which frees address 0 (ESP-IDF
  kept it there until it was unplugged), and while it stays connected it
  is tried again, up to three times (`hub_root_enum_done(..., false)`,
  `root_port_recycle` taking a port that is already disabled).
- `usbh.c`: `usbh_dev_get_port_hdl()` (a child's root port) and
  `usbh_devs_addr_in_use()` (address 0 taken, in any state: a device being
  enumerated is locked, and `usbh_devs_open()` answers "not allowed").
- `ext_hub.c`: the hub's change bitmap took byte i shifted by i bits, not
  8 x i, which mixed up the ports of a hub with more than 7.
- `ext_hub.c`: a hub that goes away while its last request is being
  handled (2026-12-06: a hub plugged into 25/27 dropped off right after its
  configuration) had its release asked twice: `ext_hub_process()` took
  EP0_COMPLETE and RELEASE together, the terminal stage asked RELEASE again
  as `waiting_release` was set, the first release cleared it, and the
  second came to `device_release()`'s assert, a panic. A second release now
  only logs "Release asked again", and `device_error()` does not queue a hub
  whose release is asked or done (it could put back on the pending list a
  hub the same pass then frees).
- The PHYs: `usb_host_install()` still sets up only one; with both
  controllers P4OS passes `skip_phy_setup` and sets up the two itself
  (`components/aos_hal/aos_usb_p4.c`).
- `ext_hub.c`: a hub's interrupt transfer that fails (status ERROR or STALL)
  is tried again, up to three in a row, after the pipe is cleared
  (`handle_ep1_clear`), instead of giving the hub up at once until it is
  unplugged: on 2026-12-07 both chips of a 7-port hub failed together, a
  glitch, and the hub and all it had were gone.
- `enum.c`: a control transfer that completes for an enumeration already
  canceled (its context cleared by `stage_cancel`, or another device's)
  is dropped with a warning instead of failing
  `enum_control_transfer_complete`'s asserts: a panic at boot with a hub,
  a pendrive and a webcam plugged in, which rolled a new firmware back
  (2026-12-07). The enumeration in between could not submit its own
  ("Control transfer submit error (0x103)": the one URB still in flight)
  and was canceled, as before. And `enum_process()` with no enumeration
  under way (`ENUM_STAGE_IDLE`: a processing request left over from one
  just canceled) returns instead of reaching its default's `abort()`,
  which was the next panic of the same boot.
- `enum.c`: `get_next_free_dev_addr()` closes only a device it opened.
  `usbh_devs_open()` answering NOT_ALLOWED or INVALID_STATE (a device at
  that address being enumerated or going) left `dev_hdl` unset, and its
  close failed an `ESP_ERROR_CHECK`: the third panic of that boot, with a
  keyboard on 21/23 and a hub on 25/27 enumerating at once. Such an
  address counts as taken.
- `enum.c`, `hub.c`: one enumeration at a time, for hubs' ports too. There
  is one enumerator, and `usb_host.c` calls `enum_start()` on every
  connection: a second one took over the one under way. Root ports already
  waited while address 0 was in use; now "busy" is also an enumeration
  under way (`enum_busy()`: after SET_ADDRESS address 0 is free, but the
  enumerator still has the device), and a connection on a hub's port waits
  the same way (`ext_pending`, taken up in `hub_process()` when the
  enumerator is free, dropped if it is unplugged first). Without it a
  keyboard on 21/23 and a hub with a pendrive and a webcam on 25/27, all
  there at boot, panicked three different ways (2026-12-07); the three
  fixes above stay as a second line.
- `hub.c`: a low- or full-speed device behind a high-speed hub (it needs a
  transaction translator, which this host does not do) is told to the
  firmware through `aos_p4_usb_hub_refused()` (weak here, the firmware's in
  `components/aos_hal/aos_usb_devs_p4.c`) before it is refused, so Settings
  and the apps can say why it is not there; and the refusal sits under
  `P4OS_USB_TT`, 0 until the host does split transactions
  (`docs/plan/USB-TT.md`).

## Updating

To move to a newer ESP-IDF: copy its `components/usb` over this one (without
`test_apps`, `host_test` and `maintainers.md`), commit that alone, and
re-apply the changes above (`git show` of the commits after the copy).
