"""'juguete' models for Mila Kart (demo.karts, not in main yet: its own
commit until the user says it goes into 0.42).

a: Mila at the wheel of her pink kart, the one with cat ears on its nose.
b: a steering wheel with cat ears and the chequered flag behind.
"""

import math

from lib import (ball, capsule, circle, cyl, glossy, glow, group, matte, metal, plastic, rbox,
                 rounded_poly, slab, tile)

R90 = math.radians(90)
KA_TOP, KA_BOT = "#5ED0F2", "#16689A"


def _wheel(x, y, r, w, mini):
    tyre, hub = glossy("#1E1E24"), glossy("#FFC45A")
    parts = [cyl((x, y, r), r, w, tyre, rot=(0, R90, 0), bevel=0.02)]
    side = 1 if x > 0 else -1
    parts.append(cyl((x + side * (w / 2), y, r), r * 0.5, 0.02, hub, rot=(0, R90, 0), bevel=0.006))
    return parts


def _mila_head(x, y, z, s, mini):
    """Her head facing the camera (which looks down), the ears to the back."""
    fur = glossy("#25252B")
    parts = [ball((x, y, z), 0.16 * s, fur, scale=(1.1, 1.0, 0.85))]
    for e in (-1, 1):
        parts.append(cyl((x + e * 0.1 * s, y + 0.13 * s, z + 0.02 * s), 0.06 * s, 0.12 * s, fur, r2=0.008,
                         rot=(-0.6, e * 0.4, 0)))
        parts.append(ball((x + e * 0.065 * s, y - 0.01 * s, z + 0.12 * s), 0.042 * s, glossy("#FFC21A"),
                          scale=(1, 1.2, 0.5)))
        parts.append(ball((x + e * 0.065 * s, y - 0.01 * s, z + 0.135 * s), 0.018 * s, plastic("#101014"),
                          scale=(0.7, 1.4, 0.5)))
    if not mini:
        bow = glossy("#FF7EB0")
        parts += [ball((x + 0.1 * s, y + 0.1 * s, z + 0.1 * s), 0.045 * s, bow, scale=(1.3, 0.8, 0.6)),
                  ball((x + 0.17 * s, y + 0.07 * s, z + 0.08 * s), 0.045 * s, bow, scale=(1.3, 0.8, 0.6)),
                  ball((x, y - 0.07 * s, z + 0.12 * s), 0.016 * s, glossy("#FF8FB0"), scale=(1.3, 1, 0.6))]
    return parts


def karts_a(mini):
    """Mila at the wheel of her pink kart, coming at you."""
    tile(KA_TOP, KA_BOT)
    pink, white = glossy("#FF8CC0"), plastic("#F4F4F6", 0.4)
    parts = [rbox((0, 0.04, 0.12), (0.34, 0.5, 0.12), 0.05, pink),
             ball((0, -0.22, 0.14), 0.15, pink, scale=(1.25, 0.9, 0.7)),
             rbox((0, 0.22, 0.22), (0.3, 0.06, 0.2), 0.03, white),
             rbox((0, -0.33, 0.07), (0.5, 0.05, 0.03), 0.015, metal("#D7DBE2"))]
    for e in (-1, 1):               # the cat ears on the nose
        parts.append(cyl((e * 0.09, -0.18, 0.24), 0.045, 0.09, pink, r2=0.008, rot=(-0.3, e * 0.3, 0)))
        if not mini:
            parts.append(ball((e * 0.07, -0.33, 0.17), 0.022, glossy("#7FE6F0"), scale=(1.2, 0.6, 1)))
    for x, y, r in ((-0.27, -0.22, 0.11), (0.27, -0.22, 0.11), (-0.28, 0.24, 0.13), (0.28, 0.24, 0.13)):
        parts += _wheel(x, y, r, 0.12, mini)
    parts += _mila_head(0, 0.1, 0.36, 1.0, mini)
    group(parts, loc=(0, 0.02, 0.0), rot=(-18, 8, 0), scale=0.95)


def karts_b(mini):
    """A steering wheel with cat ears, the chequered flag behind."""
    tile(KA_TOP, KA_BOT)
    parts = []
    if not mini:
        n, k = 4, 0.08
        for r in range(3):
            for c in range(n):
                m = plastic("#1C1C20") if (r + c) % 2 else plastic("#F6F6F8", 0.4)
                parts.append(rbox((-0.36 + c * k + k / 2, 0.38 - r * k - k / 2, 0.03), (k, k, 0.03), 0.004, m))
        parts.append(capsule((-0.37, 0.4, 0.03), (-0.37, -0.02, 0.03), 0.014, metal()))
    rim = glossy("#2A2A32")
    parts.append(slab([circle(0.04, -0.04, 0.3), circle(0.04, -0.04, 0.215)], 0.08, 0.03, rim, z=0.04))
    for a in (90, 210, 330):        # three spokes to the hub
        t = math.radians(a)
        parts.append(capsule((0.04, -0.04, 0.08), (0.04 + 0.22 * math.cos(t), -0.04 + 0.22 * math.sin(t), 0.08),
                             0.03, plastic("#5A5A64")))
    parts.append(cyl((0.04, -0.04, 0.1), 0.1, 0.06, glossy("#FF8CC0"), bevel=0.02))
    if not mini:
        parts.append(ball((0.04, -0.06, 0.135), 0.022, glossy("#FFC45A"), scale=(1.2, 1, 0.5)))
    for e in (-1, 1):               # the ears on the rim
        t = math.radians(90 + e * 40)
        x, y = 0.04 + 0.27 * math.cos(t), -0.04 + 0.27 * math.sin(t)
        ear = [(x - 0.1, y - 0.04), (x + 0.1, y - 0.04), (x + e * -0.02, y + 0.16)]
        ear = [(px + e * 0.0, py) for px, py in ear]
        parts.append(slab([rounded_poly(ear, 0.025)], 0.08, 0.028, rim, z=0.04))
        if not mini:
            inner = [(x - 0.05, y + 0.0), (x + 0.05, y + 0.0), (x + e * -0.01, y + 0.1)]
            parts.append(slab([rounded_poly(inner, 0.012)], 0.02, 0.006, glossy("#FF8CC0"), z=0.115))
    group(parts, loc=(0, 0, 0.02), rot=(-16, 10, 0), scale=1.0)


MODELS = {"demo.karts": {"a": karts_a, "b": karts_b}}
