# Network speakers: AirPlay, Google Cast and DLNA

Since 2026-12-06 the board's sound can come out of a speaker on the network
instead of its own, like the iPhone's AirPlay picker: Control Centre, the
button at the top right of the now-playing tile, **Salida de audio**. The
whole mix goes: the player, the radio, an app's stream, the system's sounds.

| Kind | Found by | How the audio gets there | Works with |
|---|---|---|---|
| **AirPlay** ("AirPlay 1", RAOP) | mDNS `_raop._tcp` | the board sends it: RTSP, then RTP over UDP with uncompressed ALAC, 44.1 kHz | receivers that take it unencrypted (`et=0` in their TXT: most AirPlay 2 speakers, shairport-sync) and, since 2026-12-08, those that ask for the RSA kind of encryption (`et=1`: the AirPort Express and receivers of its time). Not those that ask only for FairPlay (`et=3`, `5`) or MFi (`et=4`), which are Apple's own: listed, greyed, "Pide cifrado"; nor a HomePod, which wants AirPlay 2's pairing |
| **Google Cast** | mDNS `_googlecast._tcp` | the device fetches it: CASTV2 over TLS (8009) launches the Default Media Receiver and LOADs the board's live stream | Nest speakers, Chromecast with audio, Cast TVs and soundbars |
| **DLNA** / UPnP AV | SSDP, `MediaRenderer:1` | the device fetches it: SOAP `SetAVTransportURI` + `Play` with the board's live stream | Sonos, Denon/HEOS, Yamaha MusicCast, Bose, network amplifiers, many TVs |

Bluetooth speakers are not possible: the C6, the board's radio, has only
Bluetooth Low Energy, and audio needs Classic.

## What to expect

- **One to two seconds late.** Every receiver buffers. Fine for music and
  the radio, not for a game.
- **Stereo, the music untouched.** What goes out is always stereo at 44.1
  kHz. The player's music and the radio go straight from the decoder, before
  the board mixes them to mono for its own speaker: a file at 44.1 kHz
  (nearly all) reaches the speaker sample for sample, one at another rate is
  converted once. The rest of the mix (an app's sound, the system's) is
  mono at 48 kHz, converted and added to both channels.
- **The board's controls still rule.** The decoder runs seconds ahead, so
  its music is let out only as the board's mixer plays the same audio:
  pause, seek and skip happen on the speaker too. A session that starts in
  the middle of a song makes the player seek to what is heard, so both
  start from there.
- **The volume.** For DLNA and Cast the board's slider scales the samples,
  and the receiver's own volume stays where its owner left it. For AirPlay
  the slider sets the receiver's volume (SET_PARAMETER, -30 to 0 dB, the
  slider's square), as the iPhone does, and the samples go untouched.
- **When it fails** (the speaker is switched off, someone casts something
  else to it, it refuses) the sound comes back to the board's speaker and
  the picker says why. Nothing is remembered: after a restart the sound is
  the board's.

## How it is built

`components/aos_hal`, both HALs (the simulator too):

| File | What |
|---|---|
| `aos_netout.c` | the core: the device list, the session's thread, two rings (the music, stereo at 44.1 kHz, filled by the decoder and let out by the mixer; the rest, mono at 48 kHz, from the mixer; PSRAM, made on the first use), the resamplers (windowed sinc, 16 taps, the history kept twice so each output reads one straight window), the live WAV on port **8095** (`/live.wav`, 44.1 kHz 16-bit stereo, endless) for DLNA and Cast |
| `aos_netout_disc.c` | mDNS by hand (one legacy-unicast query from a port of its own, so it needs neither 5353 nor a browse API) and SSDP |
| `aos_netout_dlna.c` | the description (name, AVTransport's control URL), the SOAP actions, `GetTransportInfo` every 5 s |
| `aos_netout_cast.c` | CASTV2: protobuf by hand, five fields; TLS without a certificate check (`AOS_TLS_UNVERIFIED`, `aos_tls.h`: the device's certificate is self-signed; for this client only, its sessions cached apart) |
| `aos_netout_raop.c` | RTSP, uncompressed ALAC (written a byte at a time through a 64-bit accumulator), sync once a second, answers to timing requests on UDP 6002, resends from the last 256 packets (control on UDP 6001). For `et=1`: an AES-128 key and IV made per session, the key in the ANNOUNCE under RSA-OAEP with the AirPort Express's public key (`a=rsaaeskey`, `a=aesiv`), and each packet's whole 16-byte blocks in AES-128-CBC from that IV, the rest clear, as iTunes did |

In `aos_audio_p4.c`, while a session is up: the decoder's chunks go to
`aos_netout_music_put()` before they are made mono; the mixer (`aout_task`)
calls `aos_netout_music_release()` with what it took from the player's ring
and hands the rest of its mix to `aos_netout_feed()`, and mutes the codec as
it does for a USB sound card; every flush of the player's ring (a seek, a
skip, another station) calls `aos_netout_music_flush()`. The reader keeps to
the clock, 60 ms behind the writers: what is there goes out, and where a
part has nothing (the amplifier closed after five seconds of silence), that
part is silence, so a receiver never runs dry or ahead.

The picker is `components/aos_ui/aos_audio_out.c`; the API is in
`aos_hal.h` ("Network speakers"): `aos_hal_netout_scan`, `_devices`,
`_select`, `_status`.

## Trying it without speakers

`tools/fake_netaudio.py --dlna | --cast | --airplay | --airplay-rsa` is one of each (the last asks
for `et=1` and decrypts with the private key the free receivers publish; it needs pycryptodome), on the
loopback and the Mac's own Bonjour (`dns-sd -R`); each measures what it
receives (seconds, rate against the clock, gaps, the tone's frequency).

```bash
tests/netout_host/run.sh dlna cast airplay
```

builds the core and the three protocols on the Mac (`airplay-rsa` too) and checks each fake
receives, at real time and 44.1 kHz, the player's path in stereo (440 Hz
left, 660 Hz right, half a second ahead and let out 10 ms at a time).
`airplay:rest` tries the mixer's mono path instead, `airplay:music48` a file
at 48 kHz through the stereo resampler. With
`P4_SIM_NETOUT_LOCAL=1` (the test sets it; the simulator takes it too) the
search asks only 127.0.0.1 and keeps only devices named "Fake…": nothing
reaches the network's real speakers. The simulator's mixer does not feed
the ring, so there it sends silence; the picker and the sessions are the
same.
