# Analizador USB

A USB analyser for P4OS, for whoever builds or debugs USB devices, on the
board's USB host. Id `aos.analizador_usb`. Everything goes through the
firmware's raw access (`aos_hal_usb_raw_*` and `aos_hal_usb_devices` in
`components/aos_hal/include/aos_hal.h`, `docs/USB.md`, "Raw devices").

- **The list:** every device on the host, grouped by the port it hangs from
  (21/23 Full Speed, 25/27 High Speed) and behind a hub or not: VID:PID,
  manufacturer, product, serial number, speed, class, the current its active
  configuration asks for against what the port gives (500 mA on a root port;
  behind a hub, 500 mA if the hub says it has its own supply and 100 mA if
  it runs on the bus), the hub's name, and what the system does with it.
  Each hub comes first in its group with a card of its own: its ports, its
  supply (its own, 500 mA a port, or the bus, 100 mA) and how many of its
  ports have something, "empty" when none; what hangs from it goes under
  it. All of it comes from what the host read
  when the device came (`aos_hal_usb_descriptors`,
  `aos_hal_usb_device_detail`): no device is opened for the list.
  A device a hub has and the host could not take (a low- or full-speed one
  behind a high-speed hub on 25/27, which needs a transaction translator
  the board does not have, `aos_hal_usb_refused`) gets an orange card of
  its own under its controller, with what to do about it (the hub on 21/23,
  or the device plugged straight in), and is counted at the top; the
  portal's page shows them too.
- **Tree:** the device descriptor, the device qualifier, BOS and its
  capabilities, every configuration (also the ones not in use), interface
  associations, interfaces with their alternates, endpoints, and each
  class's descriptors: HID; CDC (header, call management, ACM, union,
  Ethernet); USB Audio 1 and 2 (header, terminals, feature unit, clock
  source, streaming, format, endpoint); USB MIDI (jacks, endpoints); USB
  Video (header, camera terminal, processing and extension units, output
  terminal, input header, MJPEG and uncompressed formats and frames, color
  matching). Every field with its value and what it means in words, and the
  descriptor's bytes. Mass storage has no class descriptors: its subclass
  and protocol say it all.
- **Strings:** the languages the device has and every string the
  descriptors name, in each of them.
- **HID:** the report descriptor item by item, the fields it defines
  (report ID, bits, usages, logical range, unit, flags), and the reports
  live, decoded with it. From the interrupt endpoint when the interface is
  free; from the system's HID driver (a copy of what it receives) when the
  system holds it; by GET_REPORT on the control pipe only when neither can.
- **Control:** a request by hand: the three parts of bmRequestType,
  bRequest, wValue, wIndex and wLength on a hex pad, the data for an OUT
  request, shortcuts for the usual ones (GET_STATUS, descriptors, the
  languages, GET_CONFIGURATION, HID GET_REPORT and its report descriptor,
  CDC GET_LINE_CODING, mass storage GET_MAX_LUN); the answer in hex and
  ASCII, the time it took, and the last 24 requests.
- **Test:** the speed of a bulk OUT/IN pair: write, read, or a round trip
  with every byte checked, 512 B to 16 KB a transfer, five seconds. Only on
  a free device, and on one that is not a known loopback (Linux's Gadget
  Zero, the FX2 bulkloop example, TinyUSB's) only after the user says it is
  one.
- **Report:** the save button writes `<card>/analizador_usb/<vid>-<pid>_<serial>.txt`
  and/or `.json` with all of the above; the portal's page shows them.

## Devices the system holds

A keyboard, mouse, gamepad, pendrive, webcam, sound card, serial port or
MIDI device is shown all the same, without opening it and without a single
request reaching it: its tree is the active configuration as the host read
it (`aos_hal_usb_descriptors`), its strings the ones the host kept, its HID
report descriptors the ones the system's driver read
(`aos_hal_usb_hid_report_desc`), and its live reports a copy of what that
driver receives (`aos_hal_usb_hid_watch`). It is opened only when the user
asks for what only the device can answer: the reread button (every
configuration, the qualifier, BOS, the strings in every language) or a
control request by hand; and then read-only: nothing is claimed, requests
are IN only (standard or class, never vendor), and there is no bulk test.
SET_ADDRESS and SET_CONFIGURATION are never sent to any device: they are
the host's. A free device another app has open is shown the same way.

## The thread

All USB goes through one thread (`usa_io.c`), with short timeouts, so
`destroy()` can wait for it before the `.so` is unloaded. It follows the
host's list every 700 ms and takes what the host knows of each new device
(and asks its hub for its supply, which is why that is the thread's job);
reads the device on screen (from the host for one the system holds, whole
and opened for a free one); and runs a control request, a step of the HID
reader or a step of the bulk test, one at a time. It never calls `_()`; the
screens say its states.

## The portal page

`web/analizador_usb.js`: what is on the host now (`/api/usb`), and the saved
reports, each one with its summary, its descriptor tree, its strings and
its HID interfaces, to download or delete.

## In the simulator

`P4_SIM_USB=fake` puts seven made-up devices on the host
(`sim/usb_fake_sim.c`): a low-speed keyboard with media keys, a CDC-ACM
serial port, a MIDI keyboard and a HID knob nothing on the board takes,
behind a hub on 21/23; a webcam with a microphone (UVC 1.1 + UAC 1), Gadget
Zero with its two configurations and a working loopback, and a pendrive,
behind a hub on 25/27. The system's drivers "hold" the keyboard, the serial
port, the MIDI keyboard, the webcam and the pendrive, as on the board.

```
cd sim && cmake -B build-analizador_usb -DP4OS_SIM_APPS="hello_app;analizador_usb" && cmake --build build-analizador_usb -j8
P4_SIM_USB=fake P4_SIM_PREFS=/tmp/usa_prefs.txt ./build-analizador_usb/p4os_sim
```

## From the firmware

What it asked for is there since 2026-12-06 (`docs/USB.md`, "Looking
without opening"): the descriptors and the hub's supply without opening a
device, the HID driver's copy of a device's reports, and the raw access
taking its mark off the device's `uses` when it closes. The current a port
actually gives cannot be measured on this board: there is no sensor on
VBUS.
