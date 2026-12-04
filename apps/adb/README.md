# ADB

Android phones and tablets from the board, over ADB and fastboot. Id
`aos.adb`; "ADB" in every language. It was called Celulares until
2026-12-03, before any release: its preferences (`cel_priv`, the key) move to
the new names the first time it opens, so a device that already allowed the
key is not asked again.

<p align="center">
  <img src="../../docs/img/photo-adb-tablet.jpg" width="320" alt="The board under an Android tablet joined to it by a USB cable: ADB's Ficha shows a Rockchip RK3566 with Android 11, its battery, storage, screen, processor and build, and a screenshot of the tablet just saved to the card">
</p>

## Connecting

- **USB:** the board's USB host (`aos_hal_usb_raw_*`). The service thread
  looks at the host every 1.5 s; a device whose configuration has the ADB
  interface (vendor class, subclass 0x42, protocol 1) or fastboot's
  (protocol 3) is connected to on its own. ADB reads through a stream of
  four 8 KB IN transfers into a ring in PSRAM, so the OUT pipe never waits
  on a read; a payload of whole packets gets its zero-length packet.
- **Wi-Fi:** TCP to port 5555, after `adb tcpip 5555` or the app's own
  "Pasar a Wi-Fi" (it sends `tcpip:5555` and connects to the address the
  phone reported). Android 11's wireless debugging with a pairing code
  (TLS and SPAKE2) is not there: a phone that answers STLS gets a message
  saying so.
- **Fastboot over the network:** port 5554, the `FB01` framing of
  `fastboot -s tcp:` (fastbootd and a few bootloaders speak it).

## The board's key

The firmware lends no RSA to the apps (mbedTLS is in the firmware but not in
`aos_symbols.c`), so `adb_rsa.c` has its own: Montgomery arithmetic on
32-bit words, Miller-Rabin for the primes, signatures by the CRT, MD5 only
for the fingerprint the phone shows in its dialog. The key is made once
(well under a second in the simulator; seconds on the board) and kept in the
preference `adb_priv` as p and q in hex: the name says it is a secret, so a
backup without a passphrase leaves it out. "Hacer otra clave" in the
connection sheet makes a new one.

## Screens

Ficha (getprop, dumpsys battery, df, ip, wm, uptime in one shell command),
Logcat (a ring of 3000 parsed lines and a fixed set of rows filled from it;
filters by level, tag and text; pause; saved to `/adb` on the card),
Consola (`shell:` on a pty, a small terminal that drops escape sequences;
by line from the screen's keyboard, key by key from a USB one), Archivos
(sync: STAT, LIST, RECV, SEND), Apps (`pm list packages`, install by sync to
`/data/local/tmp` and `pm install -r`, `monkey` to open, `am force-stop`,
`pm uninstall`), Pantalla (`exec:screencap -p` saved to the card and shown;
touches and drags go back as `input tap` and `input swipe`, the keys as
`input keyevent`; "En vivo" captures one after another), and fastboot
(`getvar:all`, download and flash, `flashing unlock`/`lock` with `oem` as
the fallback, the reboots). Every destructive step asks first.

The portal page (`web/adb.js`) shows logcat and the console on the
live channel.

## Trying it without a phone

    python3 tools/fake_adb.py --keys /tmp/keys.txt

is a made-up phone ("Lince 5") on ports 5555 (ADB) and 5554 (fastboot): real
AUTH (it checks the signature, and the public key's layout, and "the user"
allows it after three seconds), a small shell, logcat, sync over a
temporary folder, screencap, pm, reboot and tcpip; and a bootloader that
refuses to flash until it is unlocked. In the simulator, connection sheet,
"ADB por Wi-Fi", 127.0.0.1. `.apk` and `.img` files go in
`sim/sim_fs/adb`.

Not done: the screen mirror (scrcpy), which needs its server on the phone
and an H.264 stream; the pairing of Android 11's wireless debugging; images
bigger than the bootloader's max-download-size (they would go as sparse
pieces).
