# libopus 1.5.2, the decoder only

From the release tarball `opus-1.5.2.tar.gz` of downloads.xiph.org (SHA-256
`65c1d2f78b9f2fb20082c38cbe47c951ad5839345876e46941612ee87f9a7ce1`),
BSD-3-Clause ([COPYING](COPYING), kept next to it as the licence asks).
Mensajes plays Telegram's voice messages with it (`../mj_ogg.c`).

**What is here:** the files a fixed-point decoder needs and nothing else,
in the tarball's layout:

- `include/`: `opus.h`, `opus_defines.h`, `opus_types.h`, `opus_custom.h`;
- `src/`: `opus.c`, `opus_decoder.c`, `extensions.c` and their headers;
- `celt/`: the CELT layer without `celt_encoder.c` (the range coder's
  `entenc.c` stays: the shared code calls it);
- `silk/`: the SILK decoder and the common code it calls (no `silk/fixed/*.c`,
  no `silk/float/`: those are the encoder's); `silk/fixed/` keeps two
  headers the common code includes.

Left out: the encoder, the float API, multistream and projection, the DNN
parts (deep PLC, DRED, OSCE, LPCNet), the x86/ARM/MIPS optimisations, the
tests and the build files. The headers no source includes were removed.

**How it is built:** with `OPUS_BUILD FIXED_POINT DISABLE_FLOAT_API
VAR_ARRAYS`, no `config.h` (`../../CMakeLists.txt` for the board,
`../../sim.cmake` for the simulator, `../../tests/Makefile` on the computer).

**One change**, marked `P4OS:`: `celt/float_cast.h` does not `#warning` about
`lrint()` in a fixed-point build (the board's GCC would print it for every
file; the code that would use it is not compiled).

To move to another release: the same files from the new tarball, the
`P4OS:` change again, and `make -C apps/mensajes/tests voice` (it compares
the decoding with ffmpeg's libopus).
