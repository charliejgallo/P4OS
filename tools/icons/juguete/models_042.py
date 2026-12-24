"""'juguete' models for 0.42: Atari ST, Ramas (the GitHub client) and Agenda,
a and b each.

No logo or registered mark: not Atari's badge, not GitHub's cat or mark. The
ST is its grey case with the slanted function keys, or the green desktop;
Ramas is a branch graph, or a little tree whose branches end in commits;
Agenda is a planner, or the app's own list card.
"""

import math

from lib import (ball, capsule, circle, cyl, glossy, glow, group, matte, metal, plastic, rbox,
                 rounded_poly, slab, tile, tube)


def _check(x, y, z, s, m, r=0.032):
    """A tick made of two rods: the short stroke, then the long one."""
    a = (x - 0.11 * s, y + 0.01 * s, z)
    b = (x - 0.035 * s, y - 0.07 * s, z)
    c = (x + 0.13 * s, y + 0.11 * s, z)
    return [capsule(a, b, r * s, m), capsule(b, c, r * s, m)]


def _arrow(x, y, z, s, m):
    """The pointer: a plain arrow, tip at (x, y)."""
    pts = [(0, 0), (0, -0.24), (0.055, -0.185), (0.1, -0.27), (0.14, -0.25), (0.095, -0.165), (0.17, -0.165)]
    pts = [(x + px * s, y + py * s) for px, py in pts]
    return slab([rounded_poly(pts, 0.008 * s)], 0.035 * s, 0.008 * s, m, z=z)


# -- Atari ST --------------------------------------------------------------

ST_TOP, ST_BOT = "#3ACB5E", "#0C4A1C"


def atarist_a(mini):
    """The grey ST: its keys, the slanted function keys and the boxy mouse."""
    tile(ST_TOP, ST_BOT)
    case, key, fkey = plastic("#C9C7BE", 0.45), plastic("#EEEBE2", 0.45), plastic("#9C9A92", 0.45)
    w, h = 0.84, 0.5
    parts = [rbox((0, 0, 0.06), (w, h, 0.12), 0.04, case)]
    # the function keys: a row of slanted keys along the back
    n = 5 if mini else 10
    fw = (0.62 if mini else 0.6) / n
    for i in range(n):
        x = -0.36 + fw * (i + 0.5)
        y = 0.18
        k = fw * 0.36
        pts = [(x - k, y - 0.03), (x + k * 0.6, y - 0.03), (x + k * 1.2, y + 0.03), (x - k * 0.4, y + 0.03)]
        parts.append(slab([rounded_poly(pts, 0.006)], 0.03, 0.006, fkey, z=0.115))
    # the keyboard and the keypad at the right
    rows, cols = (2, 5) if mini else (4, 11)
    kw, kh = 0.6 / cols, 0.27 / rows
    for r in range(rows):
        for c in range(cols):
            x = -0.36 + kw * (c + 0.5) + (kw * 0.25 if r % 2 else 0)
            if x > 0.24:
                continue
            parts.append(rbox((x, 0.09 - r * kh, 0.13), (kw * 0.8, kh * 0.78, 0.03), min(kw, kh) * 0.25, key))
    if not mini:
        parts.append(rbox((-0.07, -0.19, 0.13), (0.3, kh * 0.7, 0.03), kh * 0.25, key))
        for r in range(4):
            for c in range(3):
                parts.append(rbox((0.29 + c * 0.04, 0.09 - r * kh, 0.13), (0.033, kh * 0.78, 0.03), 0.008, key))
    else:
        parts.append(rbox((0.32, 0.0, 0.13), (0.12, 0.18, 0.03), 0.02, key))
    # the mouse, in front at the right, with its two buttons
    mouse = [rbox((0, 0, 0.05), (0.16, 0.22, 0.1), 0.04, case),
             rbox((-0.037, 0.06, 0.1), (0.07, 0.08, 0.02), 0.012, fkey),
             rbox((0.037, 0.06, 0.1), (0.07, 0.08, 0.02), 0.012, fkey)]
    parts.append(group(mouse, loc=(0.3, -0.36, 0.0), rot=(0, 0, -12), name="mouse"))
    if not mini:
        parts.append(tube([(0.29, -0.25, 0.04), (0.27, -0.2, 0.03), (0.24, -0.26, 0.02)], 0.012, plastic("#8E8C86")))
    group(parts, loc=(-0.02, 0.06, 0.04), rot=(-18, 10, 0), scale=0.95)


def atarist_b(mini):
    """The monitor with the green desktop: a window, its icons and the pointer."""
    tile(ST_TOP, ST_BOT)
    case, white, black = plastic("#D8D5CC", 0.45), plastic("#FAFAF7", 0.4), plastic("#1C1C20")
    parts = [rbox((0, 0.02, 0.1), (0.76, 0.64, 0.2), 0.06, case),
             rbox((0, 0.04, 0.205), (0.62, 0.48, 0.02), 0.03, glossy("#22B046")),
             rbox((0, -0.28, 0.12), (0.5, 0.06, 0.16), 0.02, case)]
    # the menu bar and a window with its title bar
    parts += [rbox((0, 0.255, 0.216), (0.58, 0.05, 0.006), 0.004, white),
              rbox((-0.04, 0.03, 0.218), (0.36, 0.28, 0.008), 0.01, white),
              rbox((-0.04, 0.155, 0.224), (0.36, 0.04, 0.006), 0.004, black)]
    if not mini:
        for x in (-0.13, 0.03):
            parts += [rbox((x, 0.02, 0.226), (0.07, 0.09, 0.006), 0.008, black),
                      rbox((x, 0.02, 0.229), (0.05, 0.07, 0.006), 0.006, white),
                      rbox((x, -0.07, 0.226), (0.09, 0.012, 0.004), 0.003, black)]
        for i in range(2):          # the two drives at the left of the desktop
            parts += [rbox((0.23, 0.14 - i * 0.12, 0.222), (0.08, 0.07, 0.008), 0.01, white),
                      rbox((0.23, 0.13 - i * 0.12, 0.228), (0.05, 0.015, 0.004), 0.003, black)]
    parts.append(_arrow(0.06, -0.02, 0.23, 1.1 if mini else 0.95, plastic("#F4F4F0", 0.35)))
    group(parts, loc=(0, 0.02, 0.02), rot=(-16, 10, 0), scale=0.98)


# -- Ramas -----------------------------------------------------------------

RA_TOP, RA_BOT = "#9B80F5", "#33248A"


def ramas_a(mini):
    """A branch graph: the main line, a branch leaving it, the commits as beads."""
    tile(RA_TOP, RA_BOT)
    line, bead = plastic("#F2EEFF", 0.35), glossy("#F8F6FF")
    r = 0.05 if mini else 0.042
    parts = [capsule((-0.16, -0.27, 0.08), (-0.16, 0.27, 0.08), r, line),
             tube([(-0.16, -0.12, 0.08), (-0.16, 0.0, 0.08), (0.04, 0.0, 0.08), (0.16, 0.02, 0.08),
                   (0.16, 0.16, 0.08)], r, line),
             ball((-0.16, -0.29, 0.1), 0.11, bead, scale=(1, 1, 0.7)),
             ball((-0.16, 0.29, 0.1), 0.11, bead, scale=(1, 1, 0.7)),
             ball((0.16, 0.24, 0.12), 0.13, glossy("#FFD23F"), scale=(1, 1, 0.75))]
    group(parts, loc=(0, 0, 0.02), rot=(-14, 10, 0), scale=1.0)


def ramas_b(mini):
    """A little tree whose branches end in commits."""
    tile(RA_TOP, RA_BOT)
    bark = plastic("#8A5A3C", 0.5)
    pot = plastic("#E9804F", 0.45)
    # the pot, seen from the side and lying on the tile like the rest
    parts = [slab([rounded_poly([(-0.12, -0.42), (0.12, -0.42), (0.15, -0.26), (-0.15, -0.26)], 0.02)],
                  0.1, 0.02, pot, z=0.02),
             rbox((0, -0.24, 0.08), (0.36, 0.07, 0.1), 0.025, pot),
             tube([(0, -0.24, 0.1), (0, -0.12, 0.09), (0, 0.06, 0.1), (0.0, 0.3, 0.1)], 0.045, bark),
             tube([(0, -0.1, 0.08), (-0.12, -0.02, 0.1), (-0.22, 0.12, 0.1)], 0.035, bark),
             tube([(0, 0.0, 0.09), (0.14, 0.06, 0.1), (0.22, 0.18, 0.1)], 0.035, bark)]
    commits = [((0.0, 0.32), "#FFD23F", 0.1), ((-0.23, 0.14), "#F8F6FF", 0.085), ((0.23, 0.2), "#FF7AB6", 0.085)]
    for (x, y), c, rr in commits:
        parts.append(ball((x, y, 0.13), rr, glossy(c), scale=(1, 1, 0.8)))
    if not mini:
        leaf = glossy("#4CD98A")
        for x, y, a in ((-0.1, 0.0, 40), (0.11, -0.06, -30), (-0.08, 0.2, 20), (0.1, 0.12, -50)):
            lf = ball((x, y, 0.12), 0.06, leaf, scale=(1.6, 0.7, 0.4))
            lf.rotation_euler.z = math.radians(a)
            parts.append(lf)
    group(parts, loc=(0, 0.02, 0.02), rot=(-16, 10, 0), scale=1.0)


# -- Agenda ----------------------------------------------------------------

AG_TOP, AG_BOT = "#4FD8C9", "#0B6E7A"


def agenda_a(mini):
    """A ring-bound planner with its elastic band and a tick on the cover."""
    tile(AG_TOP, AG_BOT)
    cover = glossy("#13A3A0")
    parts = [rbox((0.03, -0.01, 0.05), (0.56, 0.7, 0.08), 0.03, plastic("#FAF8F2", 0.5)),
             rbox((0.02, 0.0, 0.11), (0.58, 0.72, 0.05), 0.04, cover),
             rbox((0.2, 0.0, 0.14), (0.05, 0.74, 0.03), 0.012, plastic("#1E2A3A")),
             rbox((-0.1, -0.4, 0.09), (0.06, 0.14, 0.01), 0.005, glossy("#FF453A"))]
    n = 4 if mini else 6
    for i in range(n):
        y = -0.29 + i * 0.58 / (n - 1)
        parts.append(tube([(-0.27, y, 0.04), (-0.33, y, 0.08), (-0.3, y, 0.15), (-0.22, y, 0.15)],
                          0.018 if not mini else 0.025, metal()))
    parts.append(cyl((-0.03, 0.04, 0.14), 0.17, 0.02, plastic("#FFFFFF", 0.4), bevel=0.008))
    parts += _check(-0.03, 0.04, 0.165, 1.05, glossy("#13A3A0"), r=0.03)
    group(parts, loc=(0, 0, 0.02), rot=(-16, 10, -6), scale=1.0)


def agenda_b(mini):
    """The app's own card: a list with coloured dots and a red badge."""
    tile(AG_TOP, AG_BOT)
    parts = [rbox((0, -0.02, 0.05), (0.62, 0.66, 0.1), 0.06, plastic("#FFFFFF", 0.4)),
             rbox((0, 0.24, 0.085), (0.62, 0.16, 0.1), 0.05, glossy("#0B7A75"))]
    rows = ((0.07, "#FF9F0A", 0.3), (-0.07, "#0A84FF", 0.22), (-0.21, "#AEAEB2", 0.27))
    for y, c, w in (rows[:2] if mini else rows):
        parts.append(cyl((-0.2, y, 0.105), 0.042 if not mini else 0.055, 0.02, glossy(c), bevel=0.006))
        parts.append(rbox((-0.12 + w / 2, y, 0.105), (w, 0.05 if not mini else 0.065, 0.02), 0.02,
                          plastic("#3A3A3C" if c != "#AEAEB2" else "#AEAEB2")))
    parts.append(cyl((0.29, 0.3, 0.16), 0.1, 0.06, glossy("#FF3B30"), bevel=0.02))
    group(parts, loc=(0, 0, 0.02), rot=(-16, 10, 0), scale=1.0)


MODELS = {
    "demo.atarist": {"a": atarist_a, "b": atarist_b},
    "aos.github": {"a": ramas_a, "b": ramas_b},
    "aos.agenda": {"a": agenda_a, "b": agenda_b},
}
