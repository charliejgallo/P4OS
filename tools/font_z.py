#!/usr/bin/env python3
"""
A generated LVGL font (lv_font_conv's .c) with its bitmaps deflated.

    tools/font_z.py components/aos_fonts/aos_inter_36.c ...   in place
    tools/font_z.py --check FILE...                           sizes only

The glyphs of the firmware's fonts were 1.55 MB of its flash and deflate to
half (2026-12-21). The firmware's constants are copied to PSRAM at boot
anyway (docs/MEMORY.md), so an inflated font costs no more memory to draw
from than before; components/aos_fonts/aos_font_z.c inflates each one the
first time a glyph of it is measured. What measuring text needs (the glyphs'
descriptors, the kerning) stays as it was: it is read all the time.

gen_fonts.py, gen_mono_font.py, gen_sys_glyphs.py and gen_folder_glyphs.py
call pack() on what they write; a file already packed is left alone.
"""
import re
import sys
import zlib

ARRAY = re.compile(r"(/\*Store the image of the glyphs\*/\s*)?"
                   r"static LV_ATTRIBUTE_LARGE_CONST const uint8_t glyph_bitmap\[\] = \{(.*?)\n\};\n", re.S)


def once(src, old, new, path):
    if src.count(old) != 1:
        sys.exit("font_z: %s: %d times %r (lv_font_conv changed?)" % (path, src.count(old), old))
    return src.replace(old, new)


def pack(path, write=True):
    """Deflates one font file in place. Returns (before, after) in bytes, or None if it was packed already."""
    src = open(path, encoding="utf-8").read()
    if "glyph_bitmap_z[]" in src:
        return None
    m = ARRAY.search(src)
    if not m:
        sys.exit("font_z: no glyph_bitmap[] in %s" % path)
    body = re.sub(r"/\*.*?\*/", "", m.group(2), flags=re.S)
    raw = bytes(int(t, 0) for t in re.findall(r"0x[0-9a-fA-F]+|\d+", body))
    z = zlib.compress(raw, 9)
    assert zlib.decompress(z) == raw
    lines = ["    " + ", ".join("0x%02x" % b for b in z[i:i + 16]) + "," for i in range(0, len(z), 16)]
    blob = ("/* The glyphs' bitmaps, deflated by tools/font_z.py: %d bytes in %d */\n"
            "static LV_ATTRIBUTE_LARGE_CONST const uint8_t glyph_bitmap_z[] = {\n%s\n};\n\n"
            "static aos_font_live_t font_live;\n"
            "static const aos_font_z_t font_z = { glyph_bitmap_z, sizeof glyph_bitmap_z, %d, &font_live };\n"
            % (len(raw), len(z), "\n".join(lines), len(raw)))
    src = src[:m.start()] + blob + src[m.end():]
    # what gen_fonts.py and gen_sys_glyphs.py used to write in, in files from before
    src = re.sub(r"(/\* compressed: one glyph at a time[^\n]*\*/\n)?const void \*aos_font_bitmap_locked\([^\n]*\);\n\n?",
                 "", src)
    src = src.replace("aos_font_bitmap_locked,", "lv_font_get_bitmap_fmt_txt,")
    src = once(src, '#include "lvgl.h"\n', '#include "lvgl.h"\n#include "aos_font_z.h"\n', path)
    src = once(src, ".glyph_bitmap = glyph_bitmap,", ".glyph_bitmap = NULL,     /* aos_font_z.c has it */", path)
    src = once(src, ".get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,", ".get_glyph_bitmap = aos_font_z_bitmap,", path)
    src = once(src, ".get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt,", ".get_glyph_dsc = aos_font_z_dsc,", path)
    src = once(src, ".user_data = NULL,", ".user_data = (void *)&font_z,", path)
    if write:
        open(path, "w", encoding="utf-8").write(src)
    return len(raw), len(z)


def main():
    check = "--check" in sys.argv
    a = b = 0
    for path in [x for x in sys.argv[1:] if x != "--check"]:
        r = pack(path, not check)
        if not r:
            print("  %-45s packed already" % path)
            continue
        a, b = a + r[0], b + r[1]
        print("  %-45s %7d -> %7d" % (path, *r))
    print("  %-45s %7d -> %7d" % ("total", a, b))


if __name__ == "__main__":
    main()
