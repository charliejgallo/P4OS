"""'linea' models: the emulators. VARIANTS holds the options shown to the
user, ART the chosen one per app. No logo or registered mark: the machine's
shape only."""

import math

from lib import KO, C, L, P, R, arc, poly, star


def _keys(x0, y0, w, h, rows, cols):
    out = ""
    kw, kh = w / cols, h / rows
    for r in range(rows):
        for c in range(cols):
            out += R(x0 + c * kw + 1, y0 + r * kh + 1, kw - 3, kh - 3, 1.5)
    return out


def _wedge(m, rows=3, cols=8):
    lines = P("M12,52 L24,34 H96 L108,52 V88 Q108,94 102,94 H18 Q12,94 12,88 Z")
    if m.mini:
        return lines + L(22, 66, 98, 66) + L(22, 80, 98, 80), ""
    return lines, _keys(22, 56, 76, 30, rows, cols)


def arduboy_a(m):
    lines = R(30, 12, 60, 96, 10) + R(38, 22, 44, 30, 4)
    fills = R(42, 70, 16, 5, 2) + R(47.5, 64.5, 5, 16, 2) + C(72, 76, 5) + C(80, 68, 5)
    return lines, fills


def arduboy_b(m):
    lines = R(30, 12, 60, 96, 10) + R(38, 22, 44, 30, 4)
    pix = ["01010", "11111", "10101"]
    fills = "".join(R(46 + c * 6, 28 + r * 6, 5, 5, 1) for r, row in enumerate(pix) for c, ch in enumerate(row) if ch == "1")
    return lines, fills + C(72, 76, 5) + C(80, 68, 5)


def spectrum_a(m):
    lines, fills = _wedge(m)
    for i in range(4):
        lines += L(80 + i * 5, 92, 100 + i * 5, 58) if not m.mini else ""
    return lines, fills


def spectrum_b(m):
    lines = R(14, 28, 92, 64, 8) + R(24, 36, 72, 30, 4) + C(44, 51, 7) + C(76, 51, 7) + P("M34,92 L40,78 H80 L86,92")
    return lines, ""


def c64_a(m):
    lines, fills = _wedge(m, 3, 9)
    if not m.mini:
        fills += R(100, 56, 4, 6, 1) + R(100, 66, 4, 6, 1)
    return lines, fills


def c64_b(m):
    lines = R(14, 18, 92, 70, 10) + R(24, 28, 72, 50, 4) + L(60, 88, 60, 100) + L(42, 102, 78, 102)
    fills = R(32, 52, 8, 9, 1) + ("" if m.mini else R(32, 36, 40, 4, 2) + R(32, 44, 28, 4, 2))
    return lines, fills


def scummvm_a(m):
    lines = P("M16,30 L48,22 L72,30 L104,22 V90 L72,98 L48,90 L16,98 Z") + P("M30,80 Q46,60 60,70 T88,48")
    lines += L(82, 42, 94, 54) + L(94, 42, 82, 54)
    return lines, ""


def scummvm_b(m):
    lines = C(70, 46, 22) + L(54, 62, 34, 82) + C(36, 86, 8) + L(44, 86, 96, 86) + L(84, 86, 84, 96) + L(94, 86, 94, 94)
    return lines, ""


def dos_a(m):
    lines = R(18, 14, 84, 62, 8) + R(26, 22, 68, 46, 4) + R(14, 82, 92, 22, 4)
    T = ('<text x="34" y="52" font-family="Courier" font-weight="bold" font-size="18">C:\\&gt;</text>')
    return lines, (T if not m.mini else R(34, 40, 30, 8, 2)) + R(70, 46, 10, 4, 1)


def dos_b(m):
    lines = R(18, 18, 84, 84, 6) + C(60, 60, 12) + R(54, 76, 12, 22, 5)
    return lines + ("" if m.mini else L(30, 30, 66, 30)), C(60, 60, 4)


def ti99_a(m):
    lines, fills = _wedge(m, 3, 6)
    lines += R(88, 40, 16, 22, 3, KO)
    return lines, fills


def ti99_b(m):
    lines = R(30, 14, 60, 74, 8) + R(38, 22, 44, 36, 4) + R(36, 88, 48, 16, 3)
    return lines, "" if m.mini else R(44, 30, 32, 4, 2) + R(44, 40, 24, 4, 2)


def amiga_a(m):
    lines, fills = _wedge(m, 3, 9)
    lines += L(108, 60, 108, 76)
    return lines, fills


def amiga_b(m):
    lines = P("M18,18 H92 L102,28 V102 H18 Z") + R(38, 18, 40, 28, 2) + R(30, 64, 60, 38, 3)
    return lines, R(60, 24, 10, 16, 1)


VARIANTS = {
    "demo.arduboy": {"a": arduboy_a, "b": arduboy_b},
    "demo.spectrum": {"a": spectrum_a, "b": spectrum_b},
    "demo.c64": {"a": c64_a, "b": c64_b},
    "demo.scummvm": {"a": scummvm_a, "b": scummvm_b},
    "demo.dos": {"a": dos_a, "b": dos_b},
    "demo.ti99": {"a": ti99_a, "b": ti99_b},
    "demo.amiga": {"a": amiga_a, "b": amiga_b},
}
PAIRS = {
    "demo.arduboy": ("#9EF8E0", "#2BB5A0"), "demo.spectrum": ("#FFD60A", "#2DA8FF"),
    "demo.c64": ("#C8C0FF", "#7C70DA"), "demo.scummvm": ("#C8B6FF", "#FF8A3D"),
    "demo.dos": ("#C8D6E8", "#3E8AE0"), "demo.ti99": ("#E6EAF2", "#8E939C"),
    "demo.amiga": ("#FFC870", "#2D7BF0"),
}
ART = {}

# The user's choice (2026-12-10): a for all seven.
ART.update({app: v["a"] for app, v in VARIANTS.items()})


def linux_a(m):
    """A chubby penguin."""
    body = P("M60,14 C42,14 36,32 38,48 C30,62 26,80 32,94 C38,104 82,104 88,94 C94,80 90,62 82,48 C84,32 78,14 60,14 Z")
    belly = P("M60,46 C48,48 44,66 46,82 C48,94 72,94 74,82 C76,66 72,48 60,46 Z")
    fills = C(52, 32, 3.5) + C(68, 32, 3.5) + poly([(54, 38), (66, 38), (60, 44)])
    if not m.mini:
        fills += P("M34,100 Q44,94 52,102 Z") + P("M86,100 Q76,94 68,102 Z")
    return body + belly, fills


def linux_b(m):
    """A terminal at its prompt."""
    T = ('<text x="34" y="76" font-family="Courier" font-weight="bold" font-size="34">$</text>')
    lines = R(12, 22, 96, 76, 10) + L(12, 38, 108, 38)
    return lines, T + R(58, 68, 20, 6, 2)


VARIANTS["demo.linux"] = {"a": linux_a, "b": linux_b}
PAIRS["demo.linux"] = ("#FFE08A", "#7A8CC8")

ART["demo.linux"] = linux_a          # the user's choice (2026-12-12)
