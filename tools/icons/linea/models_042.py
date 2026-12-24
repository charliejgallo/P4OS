"""'linea' models for 0.42: Atari ST, Ramas and Agenda. VARIANTS holds the
options shown to the user, ART the chosen one per app. No logo or
registered mark (not Atari's badge, not GitHub's cat or mark)."""

from lib import KO, C, L, P, R, poly


def _arrow(x, y, s=1.0):
    pts = [(0, 0), (0, 24), (6, 18.5), (10, 27), (14, 25), (9.5, 16.5), (17, 16.5)]
    return poly([(x + px * s, y + py * s) for px, py in pts], extra=KO)


def atarist_a(m):
    """The ST from the front: the slanted function keys, the keyboard and keypad."""
    lines = R(10, 34, 100, 54, 8)
    n = 5 if m.mini else 8
    fw = 70 / n
    fills = "".join(poly([(18 + i * fw, 50), (18 + i * fw + fw - 4, 50),
                          (18 + i * fw + fw - 1, 43), (18 + i * fw + 3, 43)]) for i in range(n))
    if m.mini:
        return lines + L(22, 68, 98, 68), fills
    lines += L(20, 62, 76, 62) + L(20, 72, 76, 72) + L(32, 80, 66, 80) + R(84, 58, 16, 22, 3)
    return lines, fills


def atarist_b(m):
    """The green desktop: a window with two icons and the pointer."""
    lines = R(12, 16, 96, 76, 9) + L(12, 30, 108, 30) + L(44, 92, 40, 104) + L(76, 92, 80, 104) + L(34, 104, 86, 104)
    lines += R(24, 40, 54, 40, 4) + L(24, 50, 78, 50)
    fills = ""
    if not m.mini:
        fills = R(32, 57, 10, 12, 2) + R(56, 57, 10, 12, 2) + R(88, 40, 10, 8, 2) + R(88, 56, 10, 8, 2)
    return lines + _arrow(70, 60, 1.15 if m.mini else 1.0), fills


def ramas_a(m):
    """The branch graph: the main line, a branch, the commits."""
    lines = L(40, 34, 40, 86) + P("M40,70 Q40,58 56,58 H66 Q82,58 82,44 V40")
    lines += C(40, 26, 9, KO) + C(40, 94, 9, KO) + C(82, 30, 10, KO)
    return lines, C(82, 30, 4) if not m.mini else ""


def ramas_b(m):
    """A branch that leaves and comes back: the merge."""
    lines = L(42, 18, 42, 102) + P("M42,36 Q84,36 84,60 Q84,84 42,84")
    lines += C(42, 22, 8, KO) + C(84, 60, 9, KO) + C(42, 98, 8, KO)
    if not m.mini:
        lines += C(42, 60, 7, KO)
    return lines, C(84, 60, 3.5) if not m.mini else ""


def agenda_a(m):
    """A ring-bound planner with its elastic band and a tick."""
    lines = R(30, 14, 72, 92, 9) + L(88, 14, 88, 106) + P("M44,60 L56,72 L76,46")
    ys = (30, 60, 90) if m.mini else (26, 42, 58, 74, 90)
    lines += "".join(L(20, y, 38, y) for y in ys)
    return lines, ""


def agenda_b(m):
    """The app's card: a list with coloured dots and the red badge."""
    lines = R(16, 22, 82, 82, 12) + L(16, 42, 98, 42)
    rows = (60, 80) if m.mini else (58, 72, 86)
    widths = (34, 26, 30)
    fills = "".join(C(30, y, 4.5 if not m.mini else 6) for y in rows)
    lines += "".join(L(42, y, 42 + widths[i], y) for i, y in enumerate(rows))
    lines += C(96, 24, 11, KO)
    return lines, fills + (C(96, 24, 4) if not m.mini else "")


VARIANTS = {
    "demo.atarist": {"a": atarist_a, "b": atarist_b},
    "aos.github": {"a": ramas_a, "b": ramas_b},
    "aos.agenda": {"a": agenda_a, "b": agenda_b},
}

PAIRS = {
    "demo.atarist": ("#C2FFB8", "#18C04A"),
    "aos.github": ("#DCCFFF", "#8A6CF0"),
    "aos.agenda": ("#A8FFF0", "#1FB4C4"),
}

ART = {}

# The user's choice (2026-12-23): a for all three.
ART.update({app: v["a"] for app, v in VARIANTS.items()})
