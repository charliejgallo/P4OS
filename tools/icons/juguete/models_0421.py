"""'juguete' models for 0.42.1: PC 386, a, b and c.

A PC of the nineties, apart from DOS (the flat beige case and its prompt):
the grey tower beside a round-glassed monitor, the tower on its own with the
CD tray out, or the chip. No logo or mark of anyone's: no flag, no badge,
only the number the app is named after.
"""

from lib import ball, cyl, glossy, glow, group, metal, plastic, rbox, slab, circle, text, tile

PC_TOP, PC_BOT = "#6FA2B6", "#16242C"
GREY, DARK = "#D4D6D2", "#6E7470"


def _screen(x, y, z, w, h, mini):
    """The curved glass with a teal desktop, a window and the task bar."""
    parts = [rbox((x, y, z - 0.01), (w, h, 0.05), min(w, h) * 0.16, glossy("#0E8C8A"))]
    zz = z + 0.02
    parts += [rbox((x - w * 0.08, y + h * 0.06, zz), (w * 0.5, h * 0.42, 0.008), 0.006, plastic("#ECEEEA", 0.4)),
              rbox((x - w * 0.08, y + h * 0.235, zz + 0.004), (w * 0.5, h * 0.08, 0.008), 0.004, plastic("#1B2F8C"))]
    if not mini:
        parts.append(rbox((x, y - h * 0.36, zz - 0.004), (w * 0.86, h * 0.07, 0.008), 0.003, plastic("#C4C8C4", 0.4)))
    return parts


def _bays(x, y, z, w, n, m):
    out = []
    for i in range(n):
        out += [rbox((x, y - i * 0.09, z), (w, 0.07, 0.02), 0.01, m),
                rbox((x, y - i * 0.09, z + 0.012), (w * 0.7, 0.012, 0.006), 0.003, plastic("#2C2C30"))]
    return out


def pc386_a(mini):
    """The grey tower beside the monitor, the desktop teal on its round glass."""
    tile(PC_TOP, PC_BOT)
    grey, dark = plastic(GREY, 0.45), plastic(DARK, 0.45)
    parts = [rbox((-0.13, 0.06, 0.08), (0.58, 0.52, 0.16), 0.06, grey),
             rbox((-0.13, -0.26, 0.05), (0.3, 0.08, 0.1), 0.03, grey)]
    parts += _screen(-0.13, 0.08, 0.16, 0.46, 0.38, mini)
    parts += [rbox((0.32, 0.0, 0.1), (0.24, 0.74, 0.2), 0.04, grey)]
    parts += _bays(0.32, 0.25, 0.2, 0.18, 2 if mini else 3, plastic("#C4C6C0", 0.45))
    if not mini:
        parts += [rbox((0.32, -0.06, 0.205), (0.12, 0.03, 0.02), 0.008, dark),
                  ball((0.27, -0.28, 0.21), 0.014, glow("#3FE08A", 2.4)),
                  ball((0.31, -0.28, 0.21), 0.014, glow("#FFB340", 2.0))]
    parts.append(rbox((0.32, -0.28 if mini else -0.18, 0.21), (0.08, 0.05, 0.03), 0.015, dark))
    group(parts, loc=(-0.01, 0.02, 0.02), rot=(-16, 10, 0), scale=0.98)


def pc386_b(mini):
    """The tower on its own: the speed in red, the turbo button, the CD tray out."""
    tile(PC_TOP, PC_BOT)
    grey, dark, bay = plastic(GREY, 0.45), plastic(DARK, 0.45), plastic("#C4C6C0", 0.45)
    parts = [rbox((0, 0, 0.1), (0.46, 0.8, 0.2), 0.05, grey)]
    parts += [rbox((0, 0.28, 0.2), (0.36, 0.09, 0.02), 0.01, bay),
              rbox((0, 0.25, 0.24), (0.3, 0.16, 0.025), 0.01, plastic("#2C2C30")),
              slab([circle(0, 0.22, 0.13), circle(0, 0.22, 0.025)], 0.012, 0.004, metal("#E8ECF4", 0.12), z=0.255)]
    parts += _bays(0, 0.12, 0.2, 0.36, 1, bay)
    parts += [rbox((0.07, 0.02, 0.2), (0.16, 0.06, 0.02), 0.01, bay),
              rbox((0.07, 0.02, 0.212), (0.11, 0.01, 0.006), 0.003, plastic("#2C2C30"))]
    parts.append(rbox((-0.07, -0.12, 0.205), (0.17, 0.1, 0.02), 0.012, glossy("#1A0E0E")))
    if not mini:
        parts.append(text("66", glow("#FF3B30", 2.2), size=0.08, depth=0.008, bevel=0.0015, c=(-0.07, -0.12, 0.218)))
        parts += [ball((0.06, -0.1, 0.212), 0.013, glow("#3FE08A", 2.4)),
                  ball((0.11, -0.1, 0.212), 0.013, glow("#FFB340", 2.0))]
    else:
        parts.append(rbox((-0.07, -0.12, 0.218), (0.1, 0.035, 0.006), 0.004, glow("#FF3B30", 2.2)))
    parts += [rbox((0.1, -0.17, 0.21), (0.08, 0.05, 0.03), 0.015, dark),
              cyl((0, -0.31, 0.21), 0.05, 0.03, dark, bevel=0.01)]
    group(parts, loc=(0, 0, 0.02), rot=(-16, 10, -6), scale=1.0)


def pc386_c(mini):
    """The chip: a flat package with its legs all round and its number."""
    tile(PC_TOP, PC_BOT)
    gold = metal("#E9C46A", 0.25)
    parts = [rbox((0, 0, 0.05), (0.5, 0.5, 0.07), 0.03, glossy("#24262C"))]
    n = 6 if mini else 10
    for i in range(n):
        t = -0.21 + 0.42 * i / (n - 1)
        L, W = 0.09, 0.022 if not mini else 0.03
        parts += [rbox((t, 0.29, 0.03), (W, L, 0.02), 0.006, gold), rbox((t, -0.29, 0.03), (W, L, 0.02), 0.006, gold),
                  rbox((0.29, t, 0.03), (L, W, 0.02), 0.006, gold), rbox((-0.29, t, 0.03), (L, W, 0.02), 0.006, gold)]
    parts.append(text("386", plastic("#F2F3F5", 0.4), size=0.16 if not mini else 0.2, depth=0.01, bevel=0.003,
                      c=(0, 0.0, 0.09)))
    if not mini:
        parts.append(cyl((-0.17, 0.17, 0.088), 0.025, 0.008, plastic("#3A3C44")))
    group(parts, loc=(0, 0, 0.02), rot=(-16, 10, 12), scale=1.0)


MODELS = {"demo.pc386": {"a": pc386_a, "b": pc386_b, "c": pc386_c}}
