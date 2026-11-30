# libwebp 1.5.0, the decoder only

From the release tarball `libwebp-1.5.0.tar.gz` of
storage.googleapis.com/downloads.webmproject.org (SHA-256
`7d6fab70cf844bf6769077bd5d7a74893f8ffd4dfb42861745750c63c2a5c92c`),
BSD-3-Clause ([COPYING](COPYING), with Google's [PATENTS](PATENTS) grant,
both kept next to it). Mensajes draws Telegram's stickers with it
(`../mj_webp.c`, `../mj_img.c`).

**What is here,** in the tarball's layout (the sources include each other
as `"src/..."`, from this folder):

- `src/dec/`: the whole decoder: VP8 (lossy), VP8L (lossless), the alpha
  channel, the extended format (VP8X); the incremental decoder comes along;
- `src/dsp/`: the plain-C decoding half: `alpha_processing.c`, `cpu.c`,
  `dec.c`, `dec_clip_tables.c`, `filters.c`, `lossless.c`, `rescaler.c`,
  `upsampling.c`, `yuv.c`;
- `src/utils/`: what the decoder calls (bit reader, colour cache, filters,
  Huffman, palette, quant levels, rescaler, random, threads, utils);
- `src/webp/`: `decode.h`, `types.h`, `format_constants.h`, `mux_types.h`
  and `encode.h` (included by `utils.c` and `palette.c`); `src/enc/` keeps
  two headers `lossless.h` includes, no encoder source.

Left out: the encoder, mux and demux (animations are not decoded: an
animated WebP falls back to the sticker's emoji), the SSE2, SSE4.1, NEON,
MIPS and MSA files, the tools, the examples and the build files. The headers
no source includes were removed.

**How it is built:** on the board with `main/webp` as an include folder
and nothing else (`../../CMakeLists.txt`): on RV32 `cpu.h` takes no SIMD
by itself, and without `WEBP_USE_THREAD` there are no threads. In the
simulator and the tests (`../../sim.cmake`, `../../tests/Makefile`) with
`HAVE_CONFIG_H` and `src/webp/config.h`, a file of P4OS's, nearly empty,
so that `cpu.h` does not take NEON on the Mac's arm64 either.

**No changes** to libwebp's own files; `src/webp/config.h` is new.

To move to another release: the same files from the new tarball, and
`make -C apps/mensajes/tests webp` (it compares the decoding of three test
stickers, lossy with alpha, lossless and opaque, with Pillow's).
