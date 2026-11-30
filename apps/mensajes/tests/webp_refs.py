#!/usr/bin/env python3
"""
P4OS - Mensajes: WebP test files and their references for test_webp.c.

    python3 webp_refs.py <dir>

Draws a sticker of our own (a smiling face on a transparent background,
with a half-transparent dot) and saves it lossy with alpha at 512 px,
lossless at 320 px, and opaque and lossy at 128 px; for each, the reference
is Pillow's own decoding as raw B, G, R, A bytes. Prints the arguments for
test_webp.
"""
import os
import sys

from PIL import Image, ImageDraw


def face(size):
    im = Image.new('RGBA', (size, size), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    s = size
    d.ellipse([s * .08, s * .08, s * .92, s * .92], fill=(255, 196, 60, 255), outline=(120, 70, 0, 255),
              width=max(2, s // 40))
    d.ellipse([s * .3, s * .32, s * .4, s * .46], fill=(40, 30, 20, 255))
    d.ellipse([s * .6, s * .32, s * .7, s * .46], fill=(40, 30, 20, 255))
    d.arc([s * .28, s * .4, s * .72, s * .76], 20, 160, fill=(120, 40, 20, 255), width=max(3, s // 30))
    d.ellipse([s * .7, s * .05, s * .95, s * .3], fill=(230, 60, 90, 180))
    return im


def main():
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    args = []
    for name, size, kw in (('lossy_alpha', 512, dict(quality=80)), ('lossless', 320, dict(lossless=True)),
                           ('opaque', 128, dict(quality=70))):
        im = face(size)
        if name == 'opaque':
            im = Image.alpha_composite(Image.new('RGBA', im.size, (30, 60, 110, 255)), im).convert('RGB')
        p = os.path.join(out, name + '.webp')
        im.save(p, 'WEBP', **kw)
        dec = Image.open(p).convert('RGBA')
        r, g, b, a = dec.split()
        rp = os.path.join(out, name + '.bgra')
        with open(rp, 'wb') as f:
            f.write(Image.merge('RGBA', (b, g, r, a)).tobytes())
        args += [p, rp, str(dec.width), str(dec.height)]
    print(' '.join(args))


if __name__ == '__main__':
    main()
