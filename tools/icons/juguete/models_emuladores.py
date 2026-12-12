"""'juguete' models: the emulators (Arduboy, ZX Spectrum, Commodore 64,
ScummVM, DOS, TI-99/4A, Amiga 500), a and b each.

No logo or registered mark of Commodore, Sinclair, Texas Instruments, Amiga
or LucasArts: the machine's recognisable shape (the console, the computer
with its keys, the disk, the tape), never its name or badge.
"""

import math

from lib import (ball, capsule, circle, cyl, glass, glossy, glow, group, matte, metal, plastic, rbox,
                 rounded_poly, slab, text, tile, tube)

R90 = math.radians(90)


def _wedge(body, key, w=0.8, h=0.44, rows=4, cols=10, key_w=None, mini=False, side=None):
    """A home computer with its keyboard, seen from above and in front."""
    parts = [rbox((0, 0, 0.06), (w, h, 0.12), 0.05, body)]
    if mini:
        rows, cols = 2, 5
    kw = key_w or (w * 0.84) / cols
    kh = (h * 0.62) / rows
    for r in range(rows):
        for c in range(cols):
            x = -w * 0.42 + kw * (c + 0.5) + (kw * 0.25 if r % 2 else 0)
            if x > w * 0.44:
                continue
            parts.append(rbox((x, h * 0.2 - r * kh, 0.13), (kw * 0.8, kh * 0.78, 0.03), min(kw, kh) * 0.25, key))
    if not mini:
        parts.append(rbox((0, -h * 0.36, 0.13), (w * 0.45, kh * 0.7, 0.03), kh * 0.25, key))
    return parts


def _floppy35(m_body, m_shutter, s=1.0):
    return [rbox((0, 0, 0.03), (0.6 * s, 0.6 * s, 0.05), 0.03, m_body),
            rbox((0.0, 0.18 * s, 0.06), (0.3 * s, 0.22 * s, 0.01), 0.01, m_shutter),
            rbox((0.06 * s, 0.2 * s, 0.067), (0.06 * s, 0.14 * s, 0.006), 0.004, plastic("#2C2C2E")),
            rbox((0.0, -0.14 * s, 0.06), (0.42 * s, 0.26 * s, 0.01), 0.015, plastic("#F4F5F8", 0.5))]


# -- Arduboy ---------------------------------------------------------------

AB_TOP, AB_BOT = "#4CD8C0", "#1A4C7A"


def _arduboy(mini, sprite=False):
    body = glossy("#E9EEF5")
    parts = [rbox((0, 0, 0.04), (0.5, 0.76, 0.06), 0.06, body),
             rbox((0, 0.15, 0.08), (0.4, 0.26, 0.02), 0.03, glossy("#0E1A14"))]
    # the d-pad and two round buttons
    for dx, dy in ((0, 0.05), (0, -0.05), (0.05, 0), (-0.05, 0)) if not mini else ():
        parts.append(rbox((-0.12 + dx, -0.17 + dy, 0.08), (0.05, 0.05, 0.03), 0.012, plastic("#2C2F36")))
    if mini:
        parts.append(rbox((-0.12, -0.17, 0.08), (0.14, 0.05, 0.03), 0.015, plastic("#2C2F36")))
        parts.append(rbox((-0.12, -0.17, 0.08), (0.05, 0.14, 0.03), 0.015, plastic("#2C2F36")))
    for x, y in ((0.1, -0.2), (0.18, -0.13)):
        parts.append(cyl((x, y, 0.085), 0.04, 0.03, glossy("#FF3B30"), bevel=0.01))
    pix = ["0110110", "1111111", "1011101", "0111110"] if sprite else ["1100", "0110", "0011"]
    k = 0.04 if sprite else 0.05
    for r, row in enumerate(pix):
        for c, ch in enumerate(row):
            if ch == "1":
                parts.append(rbox((-(len(row) - 1) / 2 * k + c * k, 0.2 - r * k + (0.02 if sprite else -0.01), 0.095),
                                  (k * 0.85, k * 0.85, 0.01), 0.004, glow("#F4F5F8", 1.2)))
    return parts


def arduboy_a(mini):
    """The little console: its screen, the cross and two buttons."""
    tile(AB_TOP, AB_BOT)
    group(_arduboy(mini), loc=(0, 0, 0.02), rot=(-16, 10, -6), scale=1.0)


def arduboy_b(mini):
    """The console with a little pixel creature on its screen."""
    tile(AB_TOP, AB_BOT)
    group(_arduboy(mini, sprite=True), loc=(0, 0, 0.02), rot=(-16, -10, 8), scale=1.0)


# -- ZX Spectrum -----------------------------------------------------------

SP_TOP, SP_BOT = "#5A5A66", "#101014"


def spectrum_a(mini):
    """The black computer with rubber keys, colour stripes in its corner."""
    tile(SP_TOP, SP_BOT)
    parts = _wedge(glossy("#1C1C20"), plastic("#8E939C", 0.6), mini=mini)
    for i, c in enumerate(("#E33030", "#FFD60A", "#34C759", "#2DA8FF")):
        st = rbox((0.3 + i * 0.03, -0.17, 0.125), (0.025, 0.16, 0.01), 0.006, glossy(c))
        st.rotation_euler.z = math.radians(30)
        parts.append(st)
    group(parts, loc=(0, 0, 0.04), rot=(-18, 10, 0), scale=1.0)


def spectrum_b(mini):
    """A cassette tape, the way its programs came."""
    tile(SP_TOP, SP_BOT)
    parts = [rbox((0, 0, 0.05), (0.78, 0.5, 0.08), 0.05, glossy("#2C2C30")),
             rbox((0, 0.06, 0.095), (0.64, 0.26, 0.01), 0.03, plastic("#F4F5F8", 0.5)),
             rbox((0, 0.04, 0.105), (0.36, 0.12, 0.01), 0.04, glossy("#1C1C20"))]
    for x in (-0.11, 0.11):
        parts.append(cyl((x, 0.04, 0.115), 0.045, 0.02, plastic("#FFFFFF"), verts=6))
    if not mini:
        for i, c in enumerate(("#E33030", "#FFD60A", "#34C759", "#2DA8FF")):
            parts.append(rbox((-0.24 + i * 0.03, 0.15, 0.102), (0.02, 0.06, 0.005), 0.004, glossy(c)))
        parts.append(rbox((0, -0.18, 0.1), (0.42, 0.08, 0.02), 0.02, plastic("#5A5A62")))
    group(parts, loc=(0, 0, 0.04), rot=(-16, 10, 0), scale=1.0)


# -- Commodore 64 ----------------------------------------------------------

C6_TOP, C6_BOT = "#8C80EA", "#352879"


def c64_a(mini):
    """The light-brown home computer with its dark keys and the orange
    function keys at the side."""
    tile(C6_TOP, C6_BOT)
    parts = _wedge(plastic("#C9B48E", 0.45), plastic("#5A3E2A", 0.4), w=0.76, cols=9, mini=mini)
    if not mini:
        for i in range(4):
            parts.append(rbox((0.34, 0.12 - i * 0.07, 0.13), (0.06, 0.05, 0.03), 0.012, glossy("#E8A030")))
    group(parts, loc=(-0.02, 0, 0.04), rot=(-18, 10, 0), scale=1.0)


def c64_b(mini):
    """A screen with the blue border and the blinking cursor."""
    tile(C6_TOP, C6_BOT)
    parts = [rbox((0, 0.04, 0.08), (0.78, 0.62, 0.16), 0.08, plastic("#D9D2C0", 0.45)),
             rbox((0, 0.06, 0.165), (0.62, 0.46, 0.02), 0.05, glossy("#8C80EA")),
             rbox((0, 0.06, 0.18), (0.5, 0.34, 0.01), 0.03, glow("#4636A8", 0.4)),
             rbox((-0.16, 0.0, 0.19), (0.06, 0.06, 0.01), 0.005, glow("#B0A8FF", 2.0))]
    if not mini:
        for i, w in enumerate((0.36, 0.26)):
            parts.append(rbox((-0.19 + w / 2, 0.16 - i * 0.07, 0.19), (w, 0.03, 0.005), 0.005, glow("#B0A8FF", 1.0)))
        parts.append(cyl((0.28, -0.24, 0.16), 0.03, 0.03, glow("#FF3B30", 1.5)))
    group(parts, loc=(0, 0, 0.02), rot=(-16, 10, 0), scale=1.0)


# -- ScummVM (graphic adventures) ------------------------------------------

SC_TOP, SC_BOT = "#7E7CFF", "#FF8A3D"


def scummvm_a(mini):
    """A treasure map, and the crosshair cursor that points at things."""
    tile(SC_TOP, SC_BOT)
    paper = plastic("#F2DCA8", 0.6)
    parts = [slab([rounded_poly([(-0.36, -0.28), (0.34, -0.32), (0.36, 0.3), (-0.34, 0.32)], 0.04)], 0.04, 0.012, paper),
             tube([(-0.26, -0.18, 0.05), (-0.1, -0.02, 0.05), (0.04, -0.1, 0.05), (0.16, 0.06, 0.05)], 0.012,
                  plastic("#A0603A"), order=3)]
    for a in (45, 135):
        x = rbox((0.18, 0.1, 0.06), (0.14, 0.035, 0.02), 0.012, glossy("#E33030"))
        x.rotation_euler.z = math.radians(a)
        parts.append(x)
    cur = [slab([circle(0, 0, 0.13), circle(0, 0, 0.1)], 0.04, 0.012, glossy("#FFFFFF"))]
    for dx, dy in ((0.18, 0), (-0.18, 0), (0, 0.18), (0, -0.18)):
        cur.append(rbox((dx * 0.8, dy * 0.8, 0.02), (0.1 if dy == 0 else 0.03, 0.03 if dy == 0 else 0.1, 0.03), 0.01,
                        glossy("#FFFFFF")))
    parts.append(group(cur, loc=(-0.12, 0.12, 0.14), name="cursor"))
    group(parts, loc=(0, 0, 0.04), rot=(-16, 10, 0), scale=1.0)


def scummvm_b(mini):
    """A magnifying glass over an old key: look at, pick up."""
    tile(SC_TOP, SC_BOT)
    gold = metal("#F2C14E", 0.22)
    key = [slab([circle(-0.2, 0.0, 0.11), circle(-0.2, 0.0, 0.05)], 0.05, 0.02, gold),
           rbox((0.06, 0.0, 0.025), (0.42, 0.05, 0.04), 0.02, gold),
           rbox((0.22, -0.05, 0.025), (0.04, 0.08, 0.04), 0.015, gold),
           rbox((0.14, -0.05, 0.025), (0.04, 0.06, 0.04), 0.015, gold)]
    parts = [group(key, loc=(0.0, -0.08, 0.04), rot=(0, 0, 20), name="key")]
    lens = [slab([circle(0, 0, 0.15), circle(0, 0, 0.115)], 0.06, 0.02, glossy("#5A3A1E")),
            cyl((0, 0, 0.02), 0.115, 0.01, glass("#CFE6FF"), verts=64),
            capsule((-0.11, -0.11, 0.03), (-0.26, -0.26, 0.03), 0.035, glossy("#5A3A1E"))]
    parts.append(group(lens, loc=(0.12, 0.12, 0.18), name="lens"))
    group(parts, loc=(0, 0, 0.02), rot=(-16, 10, 0), scale=1.0)


# -- DOS (a PC of the eighties) --------------------------------------------

DO_TOP, DO_BOT = "#3E6AA8", "#0E1A2C"


def dos_a(mini):
    """The beige PC and its monitor, the prompt waiting."""
    tile(DO_TOP, DO_BOT)
    beige = plastic("#E2D8C0", 0.45)
    parts = [rbox((0, -0.24, 0.06), (0.78, 0.22, 0.12), 0.03, beige),
             rbox((0.18, -0.22, 0.125), (0.28, 0.03, 0.01), 0.005, plastic("#2C2C2E")),
             rbox((0, 0.12, 0.1), (0.6, 0.48, 0.2), 0.05, beige),
             rbox((0, 0.14, 0.205), (0.48, 0.36, 0.02), 0.03, glossy("#0E0E12")),
             text("C:\\>", glow("#C8C8C8", 1.2), size=0.1 if not mini else 0.13, depth=0.01, bevel=0.002, c=(-0.08, 0.18, 0.215)),
             rbox((0.1, 0.17, 0.22), (0.04, 0.012, 0.005), 0.003, glow("#C8C8C8", 2.0))]
    if not mini:
        parts.append(ball((0.3, -0.24, 0.13), 0.015, glow("#34C759", 2.5)))
    group(parts, loc=(0, 0.02, 0.02), rot=(-16, 10, 0), scale=1.0)


def dos_b(mini):
    """A big floppy disk, the black square with the round hole."""
    tile(DO_TOP, DO_BOT)
    parts = [rbox((0, 0, 0.03), (0.7, 0.7, 0.04), 0.02, glossy("#1C1C20")),
             slab([circle(0, 0, 0.11), circle(0, 0, 0.06)], 0.02, 0.005, plastic("#8E939C"), z=0.05),
             rbox((0, -0.22, 0.055), (0.08, 0.2, 0.01), 0.03, plastic("#5A5A62")),
             rbox((0, 0.24, 0.055), (0.5, 0.14, 0.01), 0.01, plastic("#F4F5F8", 0.5))]
    if not mini:
        for i in range(2):
            parts.append(rbox((-0.06, 0.26 - i * 0.05, 0.062), (0.3, 0.015, 0.003), 0.003, plastic("#2D5BD8")))
    group(parts, loc=(0, 0, 0.04), rot=(-16, 10, -8), scale=1.0)


# -- TI-99/4A --------------------------------------------------------------

TI_TOP, TI_BOT = "#B4B4BC", "#2A2A30"


def ti99_a(mini):
    """The silver and black computer, a cartridge in its slot at the side."""
    tile(TI_TOP, TI_BOT)
    parts = [rbox((0, 0, 0.06), (0.82, 0.46, 0.12), 0.04, metal("#C9CED6", 0.35)),
             rbox((-0.1, -0.02, 0.125), (0.56, 0.34, 0.01), 0.02, glossy("#1C1C20"))]
    parts += [p for p in _wedge(glossy("#1C1C20"), plastic("#3A3A40", 0.5), w=0.54, h=0.32, rows=3, cols=8, mini=mini)[1:]]
    for p in parts[2:]:
        p.location.x -= 0.1
        p.location.y -= 0.02
    parts += [rbox((0.31, 0.02, 0.15), (0.14, 0.3, 0.06), 0.03, plastic("#2C2C30")),
              rbox((0.31, 0.08, 0.19), (0.1, 0.16, 0.04), 0.02, plastic("#E2D8C0", 0.45))]
    group(parts, loc=(0, 0, 0.04), rot=(-18, 10, 0), scale=1.0)


def ti99_b(mini):
    """A game cartridge."""
    tile(TI_TOP, TI_BOT)
    parts = [rbox((0, 0.02, 0.05), (0.5, 0.66, 0.1), 0.04, plastic("#E2D8C0", 0.45)),
             rbox((0, 0.1, 0.105), (0.38, 0.32, 0.01), 0.02, glossy("#2D5BD8")),
             rbox((0, -0.3, 0.06), (0.36, 0.1, 0.08), 0.02, plastic("#2C2C30"))]
    if not mini:
        for i in range(3):
            parts.append(rbox((0, 0.18 - i * 0.07, 0.112), (0.28, 0.025, 0.004), 0.004, plastic("#FFFFFF")))
        for i in range(8):
            parts.append(rbox((-0.14 + i * 0.04, -0.34, 0.1), (0.02, 0.04, 0.005), 0.003, metal("#F2C14E")))
    group(parts, loc=(0, 0, 0.04), rot=(-16, 10, -10), scale=1.0)


# -- Amiga 500 -------------------------------------------------------------

AM_TOP, AM_BOT = "#FFA040", "#0055AA"


def amiga_a(mini):
    """The off-white computer with its keyboard and the floppy drive at the side."""
    tile(AM_TOP, AM_BOT)
    parts = _wedge(plastic("#ECE6D8", 0.45), plastic("#D2CAB8", 0.45), w=0.84, cols=11, mini=mini)
    parts += [rbox((0.41, 0.02, 0.07), (0.02, 0.2, 0.06), 0.008, plastic("#3A3A40")),
              rbox((0.405, -0.1, 0.09), (0.02, 0.04, 0.02), 0.006, glossy("#FF3B30"))]
    group(parts, loc=(-0.02, 0, 0.04), rot=(-18, 10, 0), scale=1.0)


def amiga_b(mini):
    """A 3.5-inch floppy disk."""
    tile(AM_TOP, AM_BOT)
    group(_floppy35(glossy("#2D5BD8"), metal("#D7DBE2", 0.25), 1.1), loc=(0, 0, 0.04), rot=(-16, 10, -8), scale=1.0)


MODELS = {
    "demo.arduboy": {"a": arduboy_a, "b": arduboy_b},
    "demo.spectrum": {"a": spectrum_a, "b": spectrum_b},
    "demo.c64": {"a": c64_a, "b": c64_b},
    "demo.scummvm": {"a": scummvm_a, "b": scummvm_b},
    "demo.dos": {"a": dos_a, "b": dos_b},
    "demo.ti99": {"a": ti99_a, "b": ti99_b},
    "demo.amiga": {"a": amiga_a, "b": amiga_b},
}


# -- Linux (a RISC-V machine that boots Linux) -----------------------------
# Our own chubby penguin, in the spirit of the app's icon: not Larry Ewing's
# Tux drawing.

LX_TOP, LX_BOT = "#6A7AA0", "#161B26"


def linux_a(mini):
    """A chubby penguin: black body, white belly, yellow beak and feet."""
    tile(LX_TOP, LX_BOT)
    black, white, yel = glossy("#1C1D22"), glossy("#F4F2EA"), glossy("#F5B728")
    parts = [ball((0, -0.08, 0.16), 0.27, black, scale=(1.0, 1.15, 0.75)),
             ball((0, 0.2, 0.2), 0.17, black, scale=(1, 0.95, 0.85)),
             ball((0, -0.12, 0.3), 0.19, white, scale=(1, 1.2, 0.35))]
    for e in (-1, 1):
        parts += [ball((e * 0.065, 0.24, 0.32), 0.05, white, scale=(1, 1.3, 0.45)),
                  ball((e * 0.06, 0.235, 0.345), 0.022, plastic("#16161A"))]
        parts.append(ball((e * 0.12, -0.42, 0.06), 0.09, yel, scale=(1.4, 0.7, 0.45)))
        if not mini:
            parts.append(ball((e * 0.27, -0.06, 0.16), 0.08, black, scale=(0.6, 1.5, 0.7)))
    parts.append(ball((0, 0.15, 0.34), 0.06, yel, scale=(1.5, 0.75, 0.5)))
    group(parts, loc=(0, 0.04, 0.0), rot=(-12, 8, 0), scale=1.0)


def linux_b(mini):
    """A terminal waiting at its prompt: $_."""
    tile(LX_TOP, LX_BOT)
    parts = [rbox((0, 0.02, 0.06), (0.8, 0.62, 0.12), 0.06, plastic("#2C2F36", 0.35)),
             rbox((0, 0.24, 0.125), (0.8, 0.1, 0.01), 0.04, plastic("#4A5060", 0.4)),
             rbox((0, -0.04, 0.125), (0.7, 0.42, 0.01), 0.03, glossy("#0E1014")),
             text("$", glow("#5CFF9A", 1.6), size=0.24 if not mini else 0.3, depth=0.02, bevel=0.004, c=(-0.18, -0.04, 0.13)),
             rbox((0.0, -0.13, 0.14), (0.14, 0.035, 0.01), 0.008, glow("#5CFF9A", 2.0))]
    if not mini:
        for i, c in enumerate(("#FF5F57", "#FFBD2E", "#28C840")):
            parts.append(cyl((-0.32 + i * 0.07, 0.24, 0.135), 0.022, 0.01, glossy(c)))
    group(parts, loc=(0, 0, 0.02), rot=(-16, 10, 0), scale=1.0)


MODELS["demo.linux"] = {"a": linux_a, "b": linux_b}
