"""'linea' models for 0.42.1: PC 386. VARIANTS holds the options shown to
the user, ART the chosen one. No logo or mark of anyone's."""

from lib import KO, C, L, R


def pc386_a(m):
    """The tower beside the monitor with a window on its screen."""
    lines = R(8, 22, 68, 58, 9) + R(16, 30, 52, 40, 5) + L(36, 80, 34, 90) + L(48, 80, 50, 90) + L(26, 92, 58, 92)
    lines += R(84, 14, 28, 84, 6)
    if m.mini:
        return lines + L(91, 30, 105, 30), ""
    lines += R(24, 38, 28, 20, 2) + L(24, 44, 52, 44) + L(91, 28, 105, 28) + L(91, 40, 105, 40)
    return lines, C(98, 84, 3.5) + R(93, 52, 10, 5, 2)


def pc386_b(m):
    """The tower on its own: the drives, the speed and the turbo button."""
    lines = R(32, 8, 56, 104, 9) + R(41, 20, 38, 11, 3) + L(48, 25.5, 72, 25.5)
    if m.mini:
        return lines + R(42, 58, 20, 14, 3), C(60, 92, 5)
    lines += R(41, 38, 38, 9, 3) + L(54, 54, 76, 54) + R(42, 62, 22, 14, 3) + C(60, 94, 6)
    T = ('<text x="44.5" y="74" font-family="Courier" font-weight="bold" font-size="13">66</text>')
    return lines, T + R(70, 64, 9, 5, 2) + C(72, 74, 2.6)


def pc386_c(m):
    """The chip with its legs all round and its number."""
    lines = R(30, 30, 60, 60, 7)
    n = 4 if m.mini else 6
    for i in range(n):
        t = 38 + 44 * i / (n - 1)
        lines += L(t, 18, t, 26) + L(t, 94, t, 102) + L(18, t, 26, t) + L(94, t, 102, t)
    if m.mini:
        return lines, C(60, 60, 8)
    T = ('<text x="60" y="68" text-anchor="middle" font-family="Helvetica" font-weight="bold" '
         'font-size="22">386</text>')
    return lines, T + C(40, 40, 3)


VARIANTS = {"demo.pc386": {"a": pc386_a, "b": pc386_b, "c": pc386_c}}
PAIRS = {"demo.pc386": ("#E2EEF2", "#3CC4C0")}
ART = {}

ART["demo.pc386"] = pc386_a          # the user's choice (2026-12-24)
