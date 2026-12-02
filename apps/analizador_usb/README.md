# Analizador USB

A USB analyser for P4OS, for whoever builds or debugs USB devices, on the
board's USB host. Id `aos.analizador_usb`. Everything goes through the
firmware's raw access (`aos_hal_usb_raw_*` and `aos_hal_usb_devices` in
`components/aos_hal/include/aos_hal.h`, `docs/USB.md`, "Raw devices").

- **The list:** every device on the host, grouped by the port it hangs from
  (21/23 Full Speed, 25/27 High Speed) and behind a hub or not: VID:PID,
  manufacturer, product, serial number, speed, class, the current its first
  configuration asks for against what the port gives (500 mA on a root port;
  500 or 100 mA behind a hub, as it has a supply or not), and what the
  system does with it. Hubs themselves are not announced to the host's
  clients, so they are not listed, only what hangs from them.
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
  free; by GET_REPORT on the control pipe when the system holds it.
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
MIDI device is shown all the same, read-only: nothing is claimed, the
control requests by hand are IN only (standard or class, never vendor),
there is no bulk test, and HID reports come by GET_REPORT, which the
driver does not use. SET_ADDRESS and SET_CONFIGURATION are never sent to
any device: they are the host's.

## The thread

All USB goes through one thread (`usa_io.c`), with short timeouts, so
`destroy()` can wait for it before the `.so` is unloaded. It follows the
host's list every 700 ms and reads a little of each new device (its device
descriptor, its first configuration's header, three strings); opens the
device on screen and reads it whole; and runs a control request, a step of
the HID reader or a step of the bulk test, one at a time. It never calls
`_()`; the screens say its states.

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

## What it would like from the firmware

- `aos_hal_usb_raw_open` adds its owner to the device's `uses` for good,
  and `uses` is 40 bytes: a read-only open that does not mark it, or the
  mark taken off on close.
- The descriptors the host library already keeps, without opening the
  device; and a copy of the HID reports the board's driver receives, to see
  a system-held keyboard or mouse live without GET_REPORT.
- Whether a hub has its own supply. The real current of a port cannot be
  measured on this board.
