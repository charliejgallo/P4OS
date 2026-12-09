#!/usr/bin/env python3
"""The project page's preview picture (site/og.png, 1200x630): what a link to
it shows on Reddit, Hackaday, a chat or a search result.

    python3 tools/site_og.py            # writes site/og.png

Three screens of docs/img in phone frames beside the name. Run it again when
those captures change; the PNG is committed, the page does not make it.
"""
import os
from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
IMG = os.path.join(ROOT, "docs", "img")
FONT = os.path.join(ROOT, "apps", "hockey", "tools", "fonts", "Rubik-Medium.ttf")
OUT = os.path.join(ROOT, "site", "og.png")

W, H = 1200, 630
SHOTS = ["app-store.png", "sim-home.png", "app-monsterhop.jpg"]


def phone(path, h):
    """A capture with rounded corners and a thin dark bezel, h pixels tall."""
    shot = Image.open(os.path.join(IMG, path)).convert("RGB")
    w = round(h * shot.width / shot.height)
    shot = shot.resize((w, h), Image.LANCZOS)
    b = 10
    frame = Image.new("RGBA", (w + 2 * b, h + 2 * b), (0, 0, 0, 0))
    d = ImageDraw.Draw(frame)
    d.rounded_rectangle((0, 0, w + 2 * b - 1, h + 2 * b - 1), 34, fill=(18, 18, 24, 255),
                        outline=(70, 72, 86, 255), width=2)
    mask = Image.new("L", (w, h), 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, w - 1, h - 1), 26, fill=255)
    frame.paste(shot, (b, b), mask)
    return frame


def main():
    bg = Image.new("RGB", (W, H))
    top, bot = (28, 24, 58), (10, 10, 16)
    d = ImageDraw.Draw(bg)
    for y in range(H):
        t = y / (H - 1)
        d.line([(0, y), (W, y)], fill=tuple(round(a + (b - a) * t) for a, b in zip(top, bot)))
    # a soft glow behind the phones
    glow = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    ImageDraw.Draw(glow).ellipse((640, 60, 1180, 600), fill=(120, 90, 255, 70))
    bg.paste(glow.filter(ImageFilter.GaussianBlur(90)), (0, 0), glow.filter(ImageFilter.GaussianBlur(90)))

    # three phones, the middle one in front
    ph = [phone(SHOTS[0], 420), phone(SHOTS[1], 490), phone(SHOTS[2], 420)]
    xs = [640, 785, 925]
    ys = [125, 70, 125]
    for i in (0, 2, 1):
        # the shadow is the frame's own shape, blurred
        a = ph[i].split()[3].point(lambda v: v * 160 // 255)
        pad = 30
        m = Image.new("L", (a.width + 2 * pad, a.height + 2 * pad), 0)
        m.paste(a, (pad, pad))
        bg.paste((0, 0, 0), (xs[i] - pad + 6, ys[i] - pad + 14), m.filter(ImageFilter.GaussianBlur(14)))
        bg.paste(ph[i], (xs[i], ys[i]), ph[i])

    d = ImageDraw.Draw(bg)
    big = ImageFont.truetype(FONT, 132)
    mid = ImageFont.truetype(FONT, 40)
    small = ImageFont.truetype(FONT, 27)
    d.text((70, 120), "P4OS", font=big, fill=(255, 255, 255))
    d.text((74, 290), "An iPhone-style operating", font=mid, fill=(236, 234, 250))
    d.text((74, 340), "system for the ESP32-P4", font=mid, fill=(236, 234, 250))
    d.text((74, 430), "Waveshare ESP32-P4-WIFI6-Touch-LCD-5", font=small, fill=(170, 166, 205))
    d.text((74, 472), "80+ apps and games · open source · MIT", font=small, fill=(170, 166, 205))
    bg.save(OUT, optimize=True)
    print(OUT)


if __name__ == "__main__":
    main()
