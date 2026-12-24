"""'linea' models for Mila Kart (demo.karts), its own commit until the user
says it goes into 0.42. VARIANTS holds the options, ART the chosen one."""

import math

from lib import KO, C, L, P, R, poly


def _ears(cx, cy, r, half=26, h=16, w=9):
    """Two cat ears standing on a circle of radius r."""
    out = ""
    for e in (-1, 1):
        t = math.radians(90 + e * half)
        bx, by = cx + r * math.cos(t), cy - r * math.sin(t)
        tx, ty = cx + (r + h) * math.cos(t), cy - (r + h) * math.sin(t)
        nx, ny = math.sin(t), math.cos(t)          # along the circle
        out += poly([(bx - nx * w, by - ny * w), (tx, ty), (bx + nx * w, by + ny * w)], extra=KO)
    return out


def karts_a(m):
    """Mila in her kart, from the side."""
    head = "" if m.mini else L(42, 72, 46, 58) + L(36, 57, 54, 59)    # the steering wheel
    head += _ears(66, 50, 15, half=34, h=12, w=7) + C(66, 50, 15, KO)
    body = P("M12,90 V82 Q12,74 22,74 H44 L50,68 H84 L94,74 H102 Q108,74 108,82 V90 Z", KO)
    wheels = C(30, 90, 13, KO) + C(90, 90, 13, KO)
    fills = "" if m.mini else C(30, 90, 4) + C(90, 90, 4)
    return head + body + wheels, fills


def karts_b(m):
    """A steering wheel with cat ears."""
    lines = _ears(60, 64, 36) + C(60, 64, 36, KO) + C(60, 64, 10)
    for a in (90, 210, 330):
        t = math.radians(a)
        lines += L(60 + 10 * math.cos(t), 64 + 10 * math.sin(t), 60 + 36 * math.cos(t), 64 + 36 * math.sin(t))
    return lines, C(60, 64, 3.5) if not m.mini else ""


VARIANTS = {"demo.karts": {"a": karts_a, "b": karts_b}}
PAIRS = {"demo.karts": ("#9EEBFF", "#FF8CC0")}
ART = {}

ART["demo.karts"] = karts_a          # the user's choice (2026-12-23)
