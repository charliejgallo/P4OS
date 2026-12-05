# Network speakers: AirPlay, Google Cast and DLNA

Since 2026-12-06 the board's sound can come out of a speaker on the network
instead of its own, like the iPhone's AirPlay picker: Control Centre, the
button at the top right of the now-playing tile, **Salida de audio**. The
whole mix goes: the player, the radio, an app's stream, the system's sounds.

| Kind | Found by | How the audio gets there | Works with |
|---|---|---|---|
| **AirPlay** ("AirPlay 1", RAOP) | mDNS `_raop._tcp` | the board sends it: RTSP, then RTP over UDP with uncompressed ALAC, 44.1 kHz | receivers that take it unencrypted (`et=0` in their TXT): most AirPlay 2 speakers, shairport-sync. Not a HomePod or an old AirPort Express (they ask for encryption: listed, greyed, "Pide cifrado") |
| **Google Cast** | mDNS `_googlecast._tcp` | the device fetches it: CASTV2 over TLS (8009) launches the Default Media Receiver and LOADs the board's live stream | Nest speakers, Chromecast with audio, Cast TVs and soundbars |
| **DLNA** / UPnP AV | SSDP, `MediaRenderer:1` | the device fetches it: SOAP `SetAVTransportURI` + `Play` with the board's live stream | Sonos, Denon/HEOS, Yamaha MusicCast, Bose, network amplifiers, many TVs |

Bluetooth speakers are not possible: the C6, the board's radio, has only
Bluetooth Low Energy, and audio needs Classic.

## What to expect

- **One to two seconds late.** Every receiver buffers. Fine for music and
  the radio, not for a game.
- **Mono, as two channels.** The board's speaker is mono and the player
  mixes to mono as it decodes, so that is what the mix has. A stereo path
  through the mixer is possible later (it doubles the ring).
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
| `aos_netout.c` | the core: the device list, the session's thread, the ring the mixer fills (4 s at 48 kHz, PSRAM, made on the first use), the live WAV on port **8095** (`/live.wav`, 48 kHz 16-bit stereo, endless) for DLNA and Cast |
| `aos_netout_disc.c` | mDNS by hand (one legacy-unicast query from a port of its own, so it needs neither 5353 nor a browse API) and SSDP |
| `aos_netout_dlna.c` | the description (name, AVTransport's control URL), the SOAP actions, `GetTransportInfo` every 5 s |
| `aos_netout_cast.c` | CASTV2: protobuf by hand, five fields; TLS without a certificate check (`AOS_TLS_UNVERIFIED`, `aos_tls.h`: the device's certificate is self-signed; for this client only, its sessions cached apart) |
| `aos_netout_raop.c` | RTSP, uncompressed ALAC, a 16-tap windowed-sinc resampler 48 → 44.1 kHz, sync once a second, answers to timing requests on UDP 6002, resends from the last 256 packets (control on UDP 6001) |

The mixer (`aout_task` in `aos_audio_p4.c`) hands each block to
`aos_netout_feed()` while a session is up and mutes the codec, as it does
for a USB sound card. The ring's reader keeps real time on its own: what the
mixer gave goes out, and when nothing plays (the amplifier closed after five
seconds of silence) silence takes its place at the rate the clock says, so a
receiver never runs dry or ahead.

The picker is `components/aos_ui/aos_audio_out.c`; the API is in
`aos_hal.h` ("Network speakers"): `aos_hal_netout_scan`, `_devices`,
`_select`, `_status`.

## Trying it without speakers

`tools/fake_netaudio.py --dlna | --cast | --airplay` is one of each, on the
loopback and the Mac's own Bonjour (`dns-sd -R`); each measures what it
receives (seconds, rate against the clock, gaps, the tone's frequency).

```bash
tests/netout_host/run.sh dlna cast airplay
```

builds the core and the three protocols on the Mac, plays a 440 Hz tone at
real time into each fake and checks it arrived whole. With
`P4_SIM_NETOUT_LOCAL=1` (the test sets it; the simulator takes it too) the
search asks only 127.0.0.1 and keeps only devices named "Fake…": nothing
reaches the network's real speakers. The simulator's mixer does not feed
the ring, so there it sends silence; the picker and the sessions are the
same.
