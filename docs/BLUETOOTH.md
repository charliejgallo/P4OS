# Bluetooth

The P4 has no radio. NimBLE's host runs on the P4 and its HCI goes to the
ESP32-C6's controller through esp_hosted, over the same SDIO link as the
Wi-Fi (`esp_hosted_bt_host_stack_setup`, `components/aos_ble/aos_ble.c`).
The C6 needs esp_hosted's BT feature: the factory firmware has it, and so
does `c6/` (docs/C6.md).

The stack came from AmoledOS, the smartwatch this project descends from:
advertising, pairing, the iPhone's notifications (ANCS) and music (AMS),
its battery and its time. What is new here is the base, the C6, and the
keyboard mode.

It is off by default, like the watch's. Settings, Bluetooth switches it on;
so does `POST /api/bt {"on": true}`.

## The phone

- **Pairing** is by numeric comparison: the iPhone and the board show the
  same six digits, and the board's code comes up over everything, the lock
  screen included (`aos_pair_ui.c`), until it is answered. The keys are kept
  in NVS, and the phone comes back by itself.
- **Showing up in the iPhone's list.** iOS lists in Settings, Bluetooth only
  accessories of the kinds it handles there. A plain BLE peripheral is found
  by apps such as LightBlue and never by Settings, which is what happened to
  the watch. The board advertises the HID service UUID (0x1812) next to the
  ANCS solicitation, as Espressif's own ANCS example does, and iOS lists it.
  The 31-byte packet holds flags, the HID UUID, a name of up to 4 characters
  and the solicitation; the whole name and the appearance (a watch) go in the
  scan response.
- **Notifications** arrive through ANCS into the same store the simulator
  uses (`aos_notif.c`): banners, the notification centre and the lock
  screen, with colour emoji (docs/EMOJI.md).
- **The phone's battery and time** come from the Battery and Current Time
  services the iPhone publishes. The time is applied from the main loop,
  never from NimBLE's task.
- **Music (AMS)** is off by default, as on the watch: Settings, Bluetooth,
  "Música del iPhone", or `POST /api/bt {"music": true}`. With it on, the
  control centre and the lock screen show what the phone plays ("Artist ·
  Spotify") and their buttons drive it. One row, two sources
  (`aos_nowplaying.c`): the board's own player when it is playing, since it
  is what the speaker says; else the phone with a track, playing or paused;
  else the board, paused. The buttons go to the one shown, chosen again at
  the tap.
- **The notifications' actions** are the phone's own, and only the ones it
  declared get a button (`can_positive` and `can_negative` are independent:
  a call brings both, a WhatsApp message only the negative one). In the
  notification centre a card says "Rechazar" / "Atender" for a call and
  "Borrar en el teléfono" for the rest. The phone answers by withdrawing the
  notification, which takes the card away; if it could not, it says so and
  a toast tells (`aos_notif_act`).
- **An incoming call** takes the whole screen, over the lock screen too:
  the caller, Reject and Answer, a beep every two seconds if it sounds, and
  the screen kept on. It closes when the phone withdraws the call (answered
  on either side, rejected, or given up) and after 90 s at most.

## The keyboard mode

With "Bluetooth keyboard" on (Settings, Bluetooth, or
`POST /api/bt {"keyboard": true}`), the board is a computer's keyboard,
mouse and media keys: HID over GATT (`aos_ble_hid.c`), with the Device
Information (PnP ID) and Battery services HOGP asks for. The reports are the
USB KEYS mode's: a keyboard (id 1), the consumer control (id 2, the media
keys) and a mouse (id 3). The services are registered only with the mode on,
before the stack starts, so switching it restarts Bluetooth.

- **Pairing** from the Mac's or the PC's own Bluetooth settings, with the
  same numeric comparison.
- **Two connections at once,** the phone and the computer. A connection is
  the phone if it has ANCS and the computer if it has not; until that is
  known it waits in the phone's place, and the two are swapped if the phone
  came second. A third is closed.
- **The phone is refused the HID characteristics.** An iPhone that takes the
  board for a keyboard hides its own on-screen one. It is recognised by ANCS
  on its connection, and by its identity address on the next one.
- **The same API as the cable.** `aos_hal_usb_key`, `_type`, `_mouse`,
  `_click` and `_mouse_hold` go over Bluetooth when no computer has the USB
  port in KEYS mode (the cable wins when there are both). The Macro pad, the
  portal and the apps send keys without knowing which way they go, and the
  Macro pad's chip says BLE with a blue dot. The gamepad and MIDI stay on the
  cable.
- **Full queues.** A text is two notifications a character, faster than one
  connection interval carries them. When NimBLE runs out of buffers a report
  waits for room and tries again (releases too, or a key would stay down).
- **The computer's name** is read after an MTU exchange: before it a read
  carried 19 bytes, and a Mac ended the long read one byte short.

Tested with an iPhone 15 Pro Max and a MacBook Air at once: a 72-character
text, volume up, the Macro pad's trackpad, and both coming back by
themselves after the board restarts.

## Keyboards and mice for the board

Since 0.42.0. Settings, Bluetooth, "Teclados y mouse": up to three
Bluetooth LE keyboards, mice or gamepads for the board to use, as it uses
those on USB (docs/USB.md): the pointer, the wheel, the key layouts, the
emulators and the games cannot tell one from the other. The code is
`components/aos_ble/aos_ble_input.c` (HID over GATT, the host's side); it
hands each device's report map and its reports to the USB reader's parser
(`aos_p4_hid_ext.h`, `aos_usb_hid_p4.c`).

- **Bluetooth LE only.** The C6's radio has no classic Bluetooth: a mouse
  or a keyboard of Bluetooth 2 or 3 never shows in the list. One sold as
  4.0 or newer usually is LE, but some keep classic for one of their
  buttons (channels), and a USB receiver of its own is not Bluetooth.
- **Adding one**: it is put in pairing mode (usually a button held until
  its light blinks fast) and chosen from the list, which shows what
  announces the HID service or an input device's appearance. A keyboard may
  ask for a number: Settings shows it, to be typed there and Enter.
- **Coming back**: they sleep after a while. The board waits for all of
  them with one connection left open on the controller's accept list,
  listening 20 ms of every 100 (the antenna is the Wi-Fi's too), and what
  the device's table says is kept while the board is on, so one that wakes
  is ready as soon as its link is encrypted.
- **Links**: the C6 holds three at once. The phone, a computer (the
  keyboard mode), an app's device and these share them; an app that scans
  or connects goes first, and the wait goes on when it is done.
- **What is trusted**: reports are read only from an encrypted link with a
  device added by hand. One that comes back without its keys (it was paired
  with something else) is not paired again by itself: Settings says so and
  it has to be added again. "Forget the phone" does not touch these.
- **For apps**: `aos_hal_bt_input_*` in `aos_hal.h`. The simulator has
  three made-up ones: a mouse, a keyboard with a number, and one that fails.

## The apps' scanner and GATT client

Since the BLE app (`apps/ble`, 2026-10-07): `aos_hal_ble_*` in `aos_hal.h`,
`components/aos_ble/aos_ble_scan.c`. Raw on purpose: the HAL hands over the
bytes as they came, and the meaning is the app's.

- **Scanning:** `aos_hal_ble_scan_start(active, duty_pct)`, every packet
  kept (no duplicate filter: the RSSI over time is the point) in a ring of
  1024 reports in PSRAM that the app drains with `aos_hal_ble_scan_read`;
  what overflows is counted (`_scan_lost`). The interval is 100 ms and the
  window the duty asked for: the C6 has one radio for Wi-Fi and Bluetooth,
  and 100 % slows the Wi-Fi.
- **A GATT client** for one device at a time: `_gatt_connect` stops the scan
  (NimBLE starts no connection while discovering; it comes back by itself),
  exchanges the MTU, discovers every service, characteristic and
  descriptor, and leaves them as a table (`_gatt_attrs`). Reads (long
  reads, up to 512 bytes), writes with and without response, and
  subscriptions (the CCCD written for the app) are queued and run one at a
  time; their answers, the notifications and the indications come back
  through `_gatt_events`. The RSSI of the link is measured once a second.
  Pairing is asked apart (below).
- **Pairing with a device** (since 0.35, 2026-11-27, for Meshtastic
  nodes): `aos_hal_ble_gatt_pair()` once READY. A device bonded before only
  encrypts again; a new one pairs, and when it shows a PIN the app gets
  `AOS_BLE_EV_PASSKEY` (`data[0]` 0: type the PIN the device shows; 1: the
  board chose one, in `data[1..4]`, to type on the device; 2: compare the
  number in `data[1..4]`) and answers with `aos_hal_ble_gatt_passkey()` (the
  PIN, or 1/0 for the comparison). `AOS_BLE_EV_SECURITY` closes it: status
  0 and `data[0]`/`data[1]` authenticated/bonded, or NimBLE's code. A
  device that lost its keys (reflashed: "PIN or key missing") is paired
  again once by itself; `aos_hal_ble_gatt_forget()` drops a device's keys.
  - **The PIN needs a keyboard:** the board's I/O capability went from
    DISPLAY_YESNO to KEYBOARD_DISPLAY. With a node that only displays,
    DISPLAY_YESNO meant Just Works, an unauthenticated link, and Meshtastic
    keeps its characteristics behind MITM. With the phone and the computer
    (secure connections) it is still numeric comparison; legacy pairing is
    still cut.
  - **One store, two lists:** NimBLE keeps every bond together, so the
    devices bonded through the client are listed apart (pref `blec_bonds`,
    their identity addresses). Settings' "is there a pairing" and "forget"
    are about the phone and the computer only: forgetting them leaves the
    devices' keys.
  - **Six bonds** (`CONFIG_BT_NIMBLE_MAX_BONDS`, it was 3): with three, a
    fourth bond pushed out the oldest, which could be the phone's. NimBLE's
    store keeps them in its own static arrays in internal RAM, ~170 bytes
    each (~0.5 KB more); not ours to move to PSRAM.
  - The simulator's devices pair too: a new one "shows" the PIN 123456 in
    the log, a bonded one only encrypts; the bonds last while it runs.
- **At 15-30 ms** (2026-10-10): the connection asks for an interval of
  12-24 × 1.25 ms, latency 0 and a 2 s supervision timeout, not NimBLE's
  default 30-50 ms. At the default a stock Xiaomi thermometer let the
  discovery hang until the ATT timeout: 4 tries out of 6 failed with
  reason 13 after 35-43 s, and the 2 that went through took 16-17 s. At
  15-30 ms, 10 out of 10 went through in 7-15 s (the discovery itself
  ~6-7 s). A peripheral that wants a slower interval asks for it after
  connecting and is given it as asked; the request and the update are
  logged (`update asked`, `updated`). The Xiaomi asked for none.
- **Its own connection:** NimBLE delivers a connection's events to the
  callback that made it, so the app's never reach `aos_ble.c`'s gap_event
  (whose "a third connection is closed" is about the phone and the
  computer). `CONFIG_BT_NIMBLE_MAX_CONNECTIONS` went from 2 to 3 for it; the
  C6's controller already allowed 3.
- **No waiting on LVGL's thread:** starting a scan or a connection is an
  HCI command that waits for the C6 over SDIO, so the calls only queue a
  command and post an event to NimBLE's queue; the host task does the rest.
  Everything shared is in PSRAM (~170 KB, the first time an app asks), under
  one mutex.
- **The crypto for a pairing protocol** (since 0.13.5): `aos_hal_random`,
  `_sha256`, `_hmac_sha256`, `_hkdf_sha256`, `_p256_keypair` and
  `_p256_ecdh` in `components/aos_hal/aos_crypto.c`, on the mbedTLS the
  firmware already carries for HTTPS (and the simulator links). Generic;
  the BLE app's Xiaomi activation is the first to use them. Nothing stays
  between calls, and a peer's point off the curve is refused.
- **The simulator** (`sim/ble_sim.c`) makes up a neighbourhood with a
  device of every format the app decodes and two that take a connection.

## The portal

    GET  /api/bt                          state, phone, battery, keyboard, computer,
                                          music, and what the phone plays
    POST /api/bt {"on": true|false}
    POST /api/bt {"keyboard": true|false}
    POST /api/bt {"forget": true}         wipes the phone's keys
    POST /api/bt {"key": "volup"}         through the keyboard, cable or Bluetooth
    POST /api/bt {"type": "some text"}
    POST /api/bt {"input_scan": true|false}      looks for keyboards and mice, for a minute:
                                          GET then has "found"
    POST /api/bt {"input_add": "aa:bb:cc:dd:ee:ff"}      one of "found"
    POST /api/bt {"input_forget": "aa:bb:cc:dd:ee:ff"}   one of "inputs"
    POST /api/bt {"music": true|false}    the iPhone's music (AMS)
    POST /api/bt {"media": "play"}        play/pause, "next", "prev" on the phone

## Memory

6 KB of internal RAM in the firmware (4.5 KB of IRAM, the rest .bss), and
7 KB more with Bluetooth on, 5 of them the stack of NimBLE's host task. That
stack stays internal: the task writes the phone's keys to NVS, and a PSRAM
stack cannot be used while the flash is written. NimBLE's own memory is in
PSRAM (`BT_NIMBLE_MEM_ALLOC_MODE_EXTERNAL`).
