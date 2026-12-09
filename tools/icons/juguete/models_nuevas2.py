"""'juguete' models: Malla, Mensajes, Correo, Cielo and Bot (a, b, c each).

Mensajes and Bot talk to Telegram, but nothing of Telegram's mark (its API's
terms ask that of unofficial clients) and no paper plane anywhere: bubbles,
robots, envelopes.
"""

import math

from lib import (ball, blob, capsule, circle, cyl, glass, glossy, glow, group, matte, metal, plastic, rbox,
                 rounded_poly, rrect, slab, star, text, tile, tube, waves)

R90 = math.radians(90)


def _bubble(cx, cy, w, h, m, z=0.04, tail=-1, depth=0.1):
    """A speech bubble: a rounded box with a tail at a bottom corner (tail
    -1 left, 1 right)."""
    x0, x1, y0, y1 = cx - w / 2, cx + w / 2, cy - h / 2, cy + h / 2
    tx = x0 + w * 0.22 if tail < 0 else x1 - w * 0.22
    pts = [(x0, y0), (tx - 0.04 * tail, y0), (tx - 0.02 * tail + (-0.08 if tail < 0 else 0.08), y0 - 0.1),
           (tx + 0.06 * tail, y0), (x1, y0), (x1, y1), (x0, y1)]
    r = min(w, h) * 0.32
    return slab([rounded_poly(pts, [r, 0.01, 0.012, 0.01, r, r, r])], depth, 0.03, m, z=z)


def _dots(cx, cy, z, s, m, n=3):
    return [ball((cx + (i - (n - 1) / 2) * 0.09 * s, cy, z), 0.032 * s, m, scale=(1, 1, 0.6)) for i in range(n)]


# -- Malla (Meshtastic: a LoRa mesh) ---------------------------------------

MA_TOP, MA_BOT = "#50D88E", "#0B6B44"


def _node(x, y, z, s, body, mini):
    parts = [rbox((x, y, z), (0.2 * s, 0.26 * s, 0.1 * s), 0.04 * s, body),
             capsule((x + 0.06 * s, y + 0.13 * s, z + 0.03 * s), (x + 0.06 * s, y + 0.3 * s, z + 0.04 * s), 0.018 * s,
                     plastic("#2C2F36")),
             ball((x - 0.04 * s, y + 0.06 * s, z + 0.055 * s), 0.02 * s, glow("#5CFF9A", 2.5))]
    if not mini:
        parts.append(rbox((x, y - 0.05 * s, z + 0.055 * s), (0.13 * s, 0.07 * s, 0.01), 0.01, glossy("#1C2A22")))
    return parts


def malla_a(mini):
    """Three radio nodes linked into a mesh."""
    tile(MA_TOP, MA_BOT)
    pts = [(-0.24, 0.16), (0.24, 0.2), (0.0, -0.24)]
    parts = []
    for i in range(3):
        a, b = pts[i], pts[(i + 1) % 3]
        parts.append(tube([(a[0], a[1], 0.05), (b[0], b[1], 0.05)], 0.018, plastic("#E9FFF0", 0.4), order=2))
    for x, y in pts:
        parts += _node(x, y, 0.08, 0.85 if not mini else 1.0, glossy("#FFFFFF"), mini)
    group(parts, loc=(0, 0, 0.04), rot=(-16, 10, 0), scale=1.0)


def malla_b(mini):
    """A handheld LoRa node, its stubby antenna sending waves."""
    tile(MA_TOP, MA_BOT)
    parts = _node(-0.06, -0.06, 0.1, 1.6, glossy("#FFFFFF"), mini)
    parts += waves(0.04, 0.42, glossy("#FFFFFF"), 2 if not mini else 1, 0.1, 0.09, 0.045, -30, 60, z=0.12)
    group(parts, loc=(0, -0.02, 0.02), rot=(-16, 10, 0), scale=1.0)


def malla_c(mini):
    """A speech bubble over a little mesh of nodes: messages through the mesh."""
    tile(MA_TOP, MA_BOT)
    parts = [_bubble(0.02, 0.14, 0.62, 0.38, glossy("#FFFFFF"), z=0.1)]
    parts += _dots(0.02, 0.14, 0.21, 1.4 if not mini else 1.7, glossy("#2EB86A"))
    nodes = [(-0.28, -0.28), (0.0, -0.34), (0.28, -0.26)]
    for i in range(2):
        a, b = nodes[i], nodes[i + 1]
        parts.append(tube([(a[0], a[1], 0.05), (b[0], b[1], 0.05)], 0.018, plastic("#E9FFF0", 0.4), order=2))
    parts += [ball((x, y, 0.06), 0.055, glossy("#FFFFFF")) for x, y in nodes]
    group(parts, loc=(0, 0, 0.04), rot=(-16, 10, 0), scale=1.0)


# -- Mensajes (a Telegram client: no Telegram mark, no paper plane) -------

ME_TOP, ME_BOT = "#5AB4FF", "#1A5FB4"


def mensajes_a(mini):
    """Two chubby speech bubbles, one answering the other."""
    tile(ME_TOP, ME_BOT)
    parts = [_bubble(-0.1, 0.14, 0.56, 0.36, glossy("#FFFFFF"), z=0.04, tail=-1),
             _bubble(0.12, -0.16, 0.5, 0.32, glossy("#2F7BEA"), z=0.14, tail=1)]
    if not mini:
        parts += [rbox((-0.14, 0.18, 0.15), (0.32, 0.04, 0.01), 0.015, plastic("#BFD8F5")),
                  rbox((-0.18, 0.09, 0.15), (0.24, 0.04, 0.01), 0.015, plastic("#BFD8F5"))]
        parts += _dots(0.12, -0.15, 0.25, 1.0, glossy("#FFFFFF"))
    group(parts, loc=(0, 0, 0.04), rot=(-16, 10, 0), scale=1.0)


def mensajes_b(mini):
    """A chat window: a rounded screen with bubbles in it."""
    tile(ME_TOP, ME_BOT)
    parts = [rbox((0, 0, 0.05), (0.56, 0.78, 0.08), 0.1, glossy("#FFFFFF")),
             rbox((0, 0.31, 0.095), (0.56, 0.1, 0.01), 0.04, plastic("#2F7BEA"))]
    rows = ((-0.08, 0.14, 0.3, "#E3EEFB"), (0.08, 0.0, 0.3, "#2F7BEA"), (-0.06, -0.14, 0.34, "#E3EEFB"),
            (0.08, -0.27, 0.26, "#2F7BEA"))
    for x, y, w, c in (rows if not mini else rows[:3]):
        parts.append(rbox((x, y, 0.1), (w, 0.09, 0.03), 0.04, glossy(c)))
    group(parts, loc=(0, 0, 0.04), rot=(-16, 10, 0), scale=1.0)


def mensajes_c(mini):
    """One big bubble, someone typing in it."""
    tile(ME_TOP, ME_BOT)
    parts = [_bubble(0.0, 0.04, 0.74, 0.54, glossy("#FFFFFF"), z=0.04, tail=-1, depth=0.12)]
    parts += _dots(0.0, 0.04, 0.17, 1.8, glossy("#2F7BEA"))
    group(parts, loc=(0, 0.02, 0.04), rot=(-16, 10, 0), scale=1.0)


# -- Correo ----------------------------------------------------------------

CO_TOP, CO_BOT = "#5AB0FF", "#0A4FB8"


def _envelope(m_body, m_flap, s=1.0):
    parts = [rbox((0, 0, 0.05), (0.7 * s, 0.48 * s, 0.08), 0.04, m_body)]
    parts.append(slab([rounded_poly([(-0.35 * s, 0.24 * s), (0.35 * s, 0.24 * s), (0, -0.04 * s)], 0.03)], 0.03, 0.012,
                      m_flap, z=0.09))
    return parts


def correo_a(mini):
    """A closed envelope with a red seal."""
    tile(CO_TOP, CO_BOT)
    parts = _envelope(glossy("#FFFFFF"), plastic("#E3EEFB", 0.4), 1.1)
    parts.append(cyl((0, -0.03, 0.13), 0.07, 0.03, glossy("#E33030"), bevel=0.012))
    group(parts, loc=(0, 0, 0.04), rot=(-16, 10, 0), scale=1.0)


def correo_b(mini):
    """An open envelope, a letter coming out of it."""
    tile(CO_TOP, CO_BOT)
    parts = [rbox((0, 0.12, 0.04), (0.54, 0.5, 0.03), 0.02, plastic("#FFFFFF", 0.45))]
    if not mini:
        for i, w in enumerate((0.38, 0.38, 0.24)):
            parts.append(rbox((-0.19 + w / 2, 0.28 - i * 0.08, 0.06), (w, 0.03, 0.01), 0.01, plastic("#C3C8D1")))
    env = [rbox((0, -0.14, 0.09), (0.7, 0.4, 0.1), 0.04, glossy("#FFD860")),
           slab([rounded_poly([(-0.35, -0.34), (0.35, -0.34), (0.0, -0.08)], 0.03)], 0.03, 0.012, glossy("#F2B830"), z=0.14)]
    group(parts + env, loc=(0, 0.02, 0.04), rot=(-16, 10, 0), scale=1.0)


def correo_c(mini):
    """A mailbox on its post, the red flag up."""
    tile(CO_TOP, CO_BOT)
    body = slab([rounded_poly([(-0.26, -0.12), (0.26, -0.12), (0.26, 0.14), (0.0, 0.3), (-0.26, 0.14)],
                              [0.03, 0.03, 0.12, 0.2, 0.12])], 0.3, 0.06, glossy("#F4F5F8"), z=0.04)
    parts = [body, rbox((0, -0.3, 0.06), (0.1, 0.2, 0.08), 0.03, plastic("#7A5A3C")),
             rbox((0.3, 0.12, 0.26), (0.04, 0.26, 0.04), 0.015, glossy("#E33030")),
             rbox((0.36, 0.22, 0.26), (0.12, 0.08, 0.04), 0.015, glossy("#E33030")),
             rbox((-0.1, 0.0, 0.35), (0.16, 0.04, 0.02), 0.015, plastic("#2C2F36"))]
    group(parts, loc=(-0.04, 0.02, 0.02), rot=(-16, 10, 0), scale=1.0)


# -- Cielo -----------------------------------------------------------------

CI_TOP, CI_BOT = "#2E4A8A", "#070D1C"


def _stars(pts, s=1.0, k=2.0):
    return [slab([rounded_poly(star(x, y, r * s, r * 0.42 * s), 0.006)], 0.03, 0.008, glow("#FFF2B0", k), z=0.02)
            for x, y, r in pts]


def cielo_a(mini):
    """A telescope on its tripod, stars over it."""
    tile(CI_TOP, CI_BOT)
    white = glossy("#F4F5F8")
    tub = [cyl((0, 0, 0), 0.08, 0.5, white, rot=(0, R90, 0), bevel=0.02),
           cyl((0.27, 0, 0), 0.1, 0.06, glossy("#2C2F36"), rot=(0, R90, 0), bevel=0.015),
           cyl((-0.26, 0, 0), 0.04, 0.06, glossy("#2C2F36"), rot=(0, R90, 0))]
    parts = [group(tub, loc=(0.0, 0.04, 0.24), rot=(0, 0, 30), name="tube")]
    for dx in (-0.16, 0.0, 0.16):
        parts.append(capsule((0.0, 0.0, 0.2), (dx, -0.36, 0.04), 0.018, plastic("#8E939C")))
    stars = ((-0.3, 0.3, 0.06), (0.3, 0.34, 0.05), (-0.36, -0.06, 0.04)) if not mini else ((-0.28, 0.28, 0.08),)
    group(parts + _stars(stars), loc=(0, 0, 0.04), rot=(-14, 8, 0), scale=1.0)


def cielo_b(mini):
    """A ringed planet among stars."""
    tile(CI_TOP, CI_BOT)
    parts = [ball((0, 0, 0.18), 0.22, glossy("#FFB04A"))]
    ring = slab([circle(0, 0, 0.38), circle(0, 0, 0.29)], 0.02, 0.008, glossy("#FFE2A8"))
    ring.location = (0, 0, 0.18)
    ring.rotation_euler = (math.radians(70), math.radians(-20), 0)
    parts.append(ring)
    if not mini:
        parts += [ball((-0.08, 0.06, 0.38), 0.04, matte("#E08A2A"), scale=(1.6, 1, 0.3))]
    stars = ((-0.32, 0.3, 0.06), (0.3, -0.32, 0.05), (0.34, 0.3, 0.04)) if not mini else ((-0.3, 0.3, 0.08),)
    group(parts + _stars(stars), loc=(0, 0, 0.0), rot=(-10, 6, 0), scale=1.0)


def cielo_c(mini):
    """The Moon and a space station passing by."""
    tile(CI_TOP, CI_BOT)
    parts = [ball((-0.14, 0.12, 0.14), 0.2, glossy("#F2EEDC")),
             ball((-0.2, 0.18, 0.31), 0.04, matte("#C8C2A8"), scale=(1, 1, 0.3)),
             ball((-0.06, 0.06, 0.32), 0.03, matte("#C8C2A8"), scale=(1, 1, 0.3))]
    st = [rbox((0, 0, 0), (0.08, 0.08, 0.06), 0.02, metal("#D7DBE2")),
          rbox((0, 0, 0), (0.42, 0.02, 0.02), 0.008, metal("#B0B6C0"))]
    for x in (-0.18, 0.18):
        st.append(rbox((x, 0, 0.01), (0.1, 0.2, 0.01), 0.008, glossy("#2D5BD8")))
    parts.append(group(st, loc=(0.18, -0.2, 0.2), rot=(0, 0, -25), scale=1.0 if not mini else 1.3, name="station"))
    if not mini:
        parts += _stars(((0.3, 0.32, 0.05), (-0.36, -0.3, 0.04)))
    group(parts, loc=(0, 0, 0.02), rot=(-12, 8, 0), scale=1.0)


# -- Bot (the board's Telegram bot: no Telegram mark) ----------------------

BO_TOP, BO_BOT = "#6ED2FF", "#1C7ED6"


def _robot(x, y, z, s, mini, face="#1C2A44"):
    white = glossy("#F4F5F8")
    parts = [rbox((x, y, z), (0.5 * s, 0.4 * s, 0.24 * s), 0.1 * s, white),
             rbox((x, y - 0.01 * s, z + 0.1 * s), (0.38 * s, 0.24 * s, 0.06 * s), 0.05 * s, glossy(face))]
    for e in (-1, 1):
        parts.append(ball((x + e * 0.08 * s, y + 0.0, z + 0.14 * s), 0.04 * s, glow("#7FE3FF", 2.0), scale=(1, 1.2, 0.6)))
    parts += [capsule((x, y + 0.2 * s, z), (x, y + 0.3 * s, z + 0.02 * s), 0.016 * s, metal()),
              ball((x, y + 0.32 * s, z + 0.02 * s), 0.04 * s, glossy("#FFD60A"))]
    if not mini:
        for e in (-1, 1):
            parts.append(cyl((x + e * 0.26 * s, y, z), 0.05 * s, 0.05 * s, glossy("#5AC8FA"), rot=(0, R90, 0),
                             bevel=0.012))
    return parts


def bot_a(mini):
    """A robot's head, its antenna up."""
    tile(BO_TOP, BO_BOT)
    group(_robot(0, -0.04, 0.12, 1.25, mini), loc=(0, 0, 0), rot=(-14, 10, 0), scale=1.0)


def bot_b(mini):
    """A robot's head with a speech bubble: the bot that answers."""
    tile(BO_TOP, BO_BOT)
    parts = _robot(-0.1, -0.12, 0.12, 0.95, True)
    parts.append(_bubble(0.2, 0.26, 0.34, 0.24, glossy("#FFFFFF"), z=0.16, tail=-1, depth=0.08))
    parts += _dots(0.2, 0.26, 0.25, 0.75, glossy("#1C7ED6"))
    group(parts, loc=(0, 0, 0), rot=(-14, 10, 0), scale=1.0)


def bot_c(mini):
    """A robot's head with a gear beside it: the rules it follows."""
    tile(BO_TOP, BO_BOT)
    from lib import gear_loop
    parts = _robot(-0.08, 0.04, 0.12, 1.0, True)
    g = slab([gear_loop(0.15, 0.11, 8, 0.5, (0.018, 0.024)), circle(0, 0, 0.05)], 0.08, 0.02, glossy("#FFD60A"))
    g.location.x, g.location.y = 0.24, -0.26
    parts.append(g)
    group(parts, loc=(0, 0, 0), rot=(-14, 10, 0), scale=1.0)


MODELS = {
    "aos.malla": {"a": malla_a, "b": malla_b, "c": malla_c},
    "aos.mensajes": {"a": mensajes_a, "b": mensajes_b, "c": mensajes_c},
    "aos.correo": {"a": correo_a, "b": correo_b, "c": correo_c},
    "aos.cielo": {"a": cielo_a, "b": cielo_b, "c": cielo_c},
    "aos.bot": {"a": bot_a, "b": bot_b, "c": bot_c},
}


# -- Grabador (a webcam as a security camera that records on motion) -------

GR_TOP, GR_BOT = "#7C8CA3", "#1E293B"


def _rec_dot(x, y, z, r):
    return [ball((x, y, z), r, glow("#FF3B30", 2.5)),
            ball((x - r * 0.3, y + r * 0.3, z + r * 0.8), r * 0.3, glow("#FFFFFF", 0.8), scale=(1, 1, 0.4))]


def grabador_a(mini):
    """A dark security camera on its arm, a big red recording light on it
    (white is Cámaras' camera; this one is black and records)."""
    tile(GR_TOP, GR_BOT)
    body = glossy("#2C2F36")
    parts = [rbox((0.04, 0.08, 0.18), (0.6, 0.28, 0.24), 0.1, body),
             cyl((-0.27, 0.08, 0.18), 0.12, 0.06, plastic("#16161A"), rot=(0, R90, 0), bevel=0.02),
             cyl((-0.3, 0.08, 0.18), 0.08, 0.04, glass("#6FA8FF"), rot=(0, R90, 0)),
             rbox((0.18, -0.14, 0.08), (0.08, 0.2, 0.08), 0.03, body),
             rbox((0.2, -0.28, 0.04), (0.26, 0.12, 0.06), 0.04, body)]
    parts += _rec_dot(0.12, 0.1, 0.33, 0.08 if not mini else 0.1)
    group(parts, loc=(0.02, 0.02, 0.0), rot=(-28, 0, -24), scale=1.05 if mini else 1.0)


def grabador_b(mini):
    """A round webcam watching, a red REC badge beside it."""
    tile(GR_TOP, GR_BOT)
    dark = plastic("#2C2F36", 0.35)
    parts = [ball((-0.06, 0.06, 0.16), 0.2, glossy("#F4F5F8"), scale=(1.15, 1, 0.8)),
             cyl((-0.06, 0.06, 0.28), 0.12, 0.04, dark, bevel=0.015, verts=64),
             cyl((-0.06, 0.06, 0.3), 0.08, 0.02, glass("#6FA8FF"), verts=64),
             rbox((-0.06, -0.2, 0.08), (0.06, 0.12, 0.06), 0.02, dark),
             rbox((-0.06, -0.27, 0.05), (0.3, 0.06, 0.06), 0.03, dark),
             rbox((0.24, 0.3, 0.1), (0.26, 0.13, 0.06), 0.06, glossy("#FFFFFF"))]
    parts += _rec_dot(0.17, 0.3, 0.15, 0.035 if not mini else 0.05)
    if not mini:
        parts.append(rbox((0.28, 0.3, 0.135), (0.1, 0.035, 0.01), 0.015, plastic("#2C2F36")))
    group(parts, loc=(0, 0, 0.04), rot=(-16, 10, 0), scale=1.0)


def grabador_c(mini):
    """A screen showing someone walking by, boxed by the motion detector,
    and the red dot: recording."""
    tile(GR_TOP, GR_BOT)
    parts = [rbox((0, 0.02, 0.05), (0.78, 0.6, 0.1), 0.06, plastic("#2C2F36", 0.35)),
             rbox((0, 0.02, 0.1), (0.68, 0.5, 0.02), 0.04, glossy("#1C2A44"))]
    person = [ball((0.02, 0.11, 0.13), 0.065, glossy("#E9EEF5"), scale=(1, 1, 0.5)),
              rbox((0.02, -0.05, 0.12), (0.16, 0.2, 0.03), 0.07, glossy("#E9EEF5"))]
    w = 0.02 if not mini else 0.03
    box = [rbox((0.02, 0.18, 0.12), (0.24, w, 0.01), 0.008, glow("#5CFF9A", 1.5)),
           rbox((0.02, -0.14, 0.12), (0.24, w, 0.01), 0.008, glow("#5CFF9A", 1.5)),
           rbox((-0.1, 0.02, 0.12), (w, 0.34, 0.01), 0.008, glow("#5CFF9A", 1.5)),
           rbox((0.14, 0.02, 0.12), (w, 0.34, 0.01), 0.008, glow("#5CFF9A", 1.5))]
    parts += person + box + _rec_dot(-0.25, 0.18, 0.13, 0.04 if not mini else 0.06)
    group(parts, loc=(0, 0, 0.06), rot=(-16, 10, 0), scale=1.0)


MODELS["aos.grabador"] = {"a": grabador_a, "b": grabador_b, "c": grabador_c}


# -- Botonera (big buttons that fire sounds) -------------------------------

BT_TOP, BT_BOT = "#7E7CFF", "#2A1F7A"


def _arcade(x, y, z, r, c, lit=False):
    return [cyl((x, y, z), r * 1.15, 0.05, plastic("#1C1C24", 0.4), bevel=0.015, verts=48),
            ball((x, y, z + 0.03), r, glow(c, 1.2) if lit else glossy(c), scale=(1, 1, 0.55))]


def botonera_a(mini):
    """A grid of big round arcade buttons, one of them lit."""
    tile(BT_TOP, BT_BOT)
    parts = [rbox((0, 0, 0.04), (0.78, 0.78, 0.08), 0.1, plastic("#2C2F36", 0.4))]
    cols = ("#FF3B30", "#FFD60A", "#34C759", "#5EE7FF", "#FF9F0A", "#BF5AF2", "#FF6BC2", "#2D7BF0", "#FFFFFF")
    n = 3 if not mini else 2
    k = 0.24 if not mini else 0.34
    for r in range(n):
        for c in range(n):
            i = r * n + c
            parts += _arcade((c - (n - 1) / 2) * k, ((n - 1) / 2 - r) * k, 0.09, 0.085 if not mini else 0.12,
                             cols[i], lit=(i == (4 if not mini else 1)))
    group(parts, loc=(0, 0, 0.04), rot=(-16, 10, 0), scale=1.0)


def botonera_b(mini):
    """One big red button, sound coming out of it."""
    tile(BT_TOP, BT_BOT)
    parts = _arcade(-0.06, -0.06, 0.08, 0.24, "#FF3B30")
    parts += waves(-0.06, -0.06, glossy("#FFFFFF"), 2 if not mini else 1, 0.33, 0.09, 0.045, 10, 80, z=0.06)
    group(parts, loc=(0, 0, 0.04), rot=(-16, 10, 0), scale=1.0)


def botonera_c(mini):
    """Four pads, a music note over them."""
    tile(BT_TOP, BT_BOT)
    parts = []
    for i, c in enumerate(("#FF6BC2", "#5EE7FF", "#FFD60A", "#34C759")):
        x, y = (-0.17 if i % 2 == 0 else 0.17), (-0.02 if i < 2 else -0.3)
        parts.append(rbox((x, y, 0.06), (0.28, 0.24, 0.1), 0.06, glow(c, 0.9) if i == 1 else glossy(c)))
    w = glossy("#FFFFFF")
    parts += [ball((-0.08, 0.24, 0.12), 0.07, w, scale=(1.25, 0.95, 0.8)), ball((0.18, 0.28, 0.12), 0.07, w, scale=(1.25, 0.95, 0.8)),
              rbox((-0.0, 0.33, 0.12), (0.03, 0.18, 0.04), 0.012, w), rbox((0.26, 0.37, 0.12), (0.03, 0.18, 0.04), 0.012, w),
              rbox((0.13, 0.44, 0.12), (0.3, 0.05, 0.04), 0.02, w)]
    group(parts, loc=(0, 0, 0.04), rot=(-16, 10, 0), scale=1.0)


# -- Marcador (scorekeepers) -----------------------------------------------

MK_TOP, MK_BOT = "#3E9E5E", "#12361F"


def _match(x, y, rz, s=1.0):
    parts = [rbox((0, 0, 0), (0.035 * s, 0.34 * s, 0.03), 0.012, plastic("#F2D9A8", 0.5)),
             ball((0, 0.17 * s, 0.0), 0.03 * s, glossy("#D9261C"), scale=(1, 1.3, 0.9))]
    return group(parts, loc=(x, y, 0.03), rot=(0, 0, rz), name="match")


def marcador_a(mini):
    """Truco's matches on the green cloth: a square of four and the fifth across."""
    tile("#3A9A52", "#14502A", stripes=0)
    s = 1.3 if not mini else 1.6
    h = 0.17 * s
    parts = [_match(-h, 0, 0, s), _match(h, 0, 180, s), _match(0, h, 90, s), _match(0, -h, -90, s),
             _match(0, 0, 45, s * 1.35)]
    group(parts, loc=(0, 0, 0.04), rot=(-16, 10, 0), scale=1.0)


def marcador_b(mini):
    """A mechanical tally counter: the steel body, its digits, the button."""
    tile(MK_TOP, MK_BOT)
    steel = metal("#D7DBE2", 0.22)
    parts = [cyl((0, -0.06, 0.1), 0.28, 0.16, steel, bevel=0.05, verts=96),
             rbox((0, -0.04, 0.19), (0.34, 0.12, 0.03), 0.02, glossy("#1C1C1E")),
             rbox((0, 0.28, 0.14), (0.14, 0.12, 0.12), 0.04, steel),
             cyl((0, 0.36, 0.16), 0.08, 0.06, steel, rot=(math.radians(90), 0, 0), bevel=0.02)]
    if not mini:
        parts.append(text("0042", plastic("#FFFFFF", 0.4), size=0.09, depth=0.01, bevel=0.002, c=(0, -0.045, 0.205)))
        parts.append(slab([circle(0, 0, 0.1), circle(0, 0, 0.075)], 0.03, 0.01, steel, z=0.0))
        parts[-1].location = (-0.22, -0.3, 0.06)
    else:
        parts.append(rbox((0, -0.04, 0.21), (0.24, 0.05, 0.01), 0.01, plastic("#FFFFFF")))
    group(parts, loc=(0, 0, 0.04), rot=(-16, 10, 0), scale=1.0)


def marcador_c(mini):
    """A stadium scoreboard: two scores in orange lights."""
    tile(MK_TOP, MK_BOT)
    parts = [rbox((0, 0.04, 0.08), (0.8, 0.54, 0.12), 0.06, plastic("#1C1C24", 0.4)),
             rbox((0, -0.34, 0.06), (0.08, 0.2, 0.08), 0.03, metal("#8E939C"))]
    for x, d in ((-0.19, "2"), (0.19, "1")):
        parts.append(rbox((x, 0.02, 0.15), (0.28, 0.36, 0.02), 0.03, glossy("#0E0E12")))
        parts.append(text(d, glow("#FF9F0A", 2.0), size=0.3 if not mini else 0.36, depth=0.02, bevel=0.004, c=(x, 0.0, 0.16)))
    if not mini:
        parts.append(rbox((0, 0.26, 0.15), (0.3, 0.05, 0.01), 0.01, glow("#FFFFFF", 0.6)))
    group(parts, loc=(0, 0, 0.04), rot=(-16, 10, 0), scale=1.0)


MODELS["aos.botonera"] = {"a": botonera_a, "b": botonera_b, "c": botonera_c}
MODELS["aos.marcador"] = {"a": marcador_a, "b": marcador_b, "c": marcador_c}


# -- Parejas (memory: pairs of cards that turn over) -----------------------

PA_TOP, PA_BOT = "#FF7E9A", "#7B2CBF"


def _pcard(x, y, rz, face, z=0.04, s=1.0, mini=False):
    """A card: face down (navy, a gold emblem) or face up (a little flag)."""
    w, h = 0.3 * s, 0.4 * s
    if face is None:
        parts = [rbox((0, 0, 0), (w, h, 0.03), 0.035 * s, glossy("#1E3A8A")),
                 cyl((0, 0, 0.018), 0.07 * s, 0.01, metal("#F2C14E", 0.25), verts=48)]
        if not mini:
            parts.append(slab([circle(0, 0, 0.11 * s), circle(0, 0, 0.095 * s)], 0.006, 0.0, metal("#F2C14E"), z=0.016))
    else:
        parts = [rbox((0, 0, 0), (w, h, 0.03), 0.035 * s, glossy("#FAF6EC"))]
        c1, c2 = face
        parts += [rbox((0, 0.04 * s, 0.018), (w * 0.72, 0.09 * s, 0.006), 0.01, glossy(c1)),
                  rbox((0, -0.05 * s, 0.018), (w * 0.72, 0.09 * s, 0.006), 0.01, glossy(c2))]
    return group(parts, loc=(x, y, z), rot=(0, 0, rz), name="card")


def parejas_a(mini):
    """One card face down, its pair turned over beside it."""
    tile(PA_TOP, PA_BOT)
    group([_pcard(-0.13, 0.02, 10, None, 0.04, 1.3, mini), _pcard(0.14, -0.02, -10, ("#FF6B8B", "#5EC8FF"), 0.08, 1.3, mini)],
          loc=(0, 0, 0.02), rot=(-16, 10, 0), scale=1.0)


def parejas_b(mini):
    """Four cards: a matched pair face up, two still down."""
    tile(PA_TOP, PA_BOT)
    faces = [None, ("#FF6B8B", "#5EC8FF"), ("#FF6B8B", "#5EC8FF"), None]
    parts = [_pcard((-0.17 if i % 2 == 0 else 0.17), (0.2 if i < 2 else -0.2), 0, f, 0.04, 1.0, mini)
             for i, f in enumerate(faces)]
    group(parts, loc=(0, 0, 0.04), rot=(-16, 10, 0), scale=1.0)


def parejas_c(mini):
    """A card in the middle of turning over."""
    tile(PA_TOP, PA_BOT)
    c = _pcard(0, 0, 0, ("#FFD60A", "#FF6B8B"), 0.0, 1.6, mini)
    root = group([c], loc=(0, 0, 0.2))
    from lib import turn
    turn(root, ("Y", 55), ("X", -14), ("Z", -8))


# -- Lumbre (a turn-based roguelike: dungeons lit by torches) --------------

LU_TOP, LU_BOT = "#E8783A", "#2A1420"


def _flame(x, y, z, s):
    return [ball((x, y, z), 0.09 * s, glow("#FF7A1A", 2.5), scale=(1, 1.6, 0.8)),
            ball((x, y - 0.02 * s, z + 0.02 * s), 0.05 * s, glow("#FFE07A", 3.0), scale=(1, 1.5, 0.8))]


def lumbre_a(mini):
    """A torch on a stone wall."""
    tile(LU_TOP, LU_BOT)
    stone = plastic("#5A4A48", 0.6)
    parts = []
    if not mini:
        for r in range(3):
            for c in range(3):
                x = -0.26 + c * 0.26 + (0.13 if r % 2 else 0)
                if -0.4 < x < 0.4:
                    parts.append(rbox((x, 0.26 - r * 0.24, 0.03), (0.22, 0.2, 0.06), 0.03, stone))
    parts += [rbox((0, -0.1, 0.12), (0.08, 0.36, 0.08), 0.03, plastic("#7A4A28", 0.5)),
              cyl((0, 0.1, 0.12), 0.08, 0.08, metal("#5A5E66", 0.4), rot=(R90, 0, 0), r2=0.06)]
    parts += _flame(0, 0.24, 0.16, 1.3 if not mini else 1.5)
    group(parts, loc=(0, 0, 0.04), rot=(-16, 10, 0), scale=1.0)


def lumbre_b(mini):
    """A sword and a shield, crossed."""
    tile(LU_TOP, LU_BOT)
    shield = slab([rounded_poly([(-0.2, 0.22), (0.2, 0.22), (0.2, 0.0), (0, -0.26), (-0.2, 0.0)], [0.04, 0.04, 0.1, 0.04, 0.1])],
                  0.1, 0.035, glossy("#8A2A1A"))
    shield.location.x, shield.location.y = -0.08, -0.02
    sw = [rbox((0, 0.1, 0), (0.06, 0.5, 0.03), 0.02, metal("#E3E7EC", 0.2)),
          rbox((0, -0.17, 0), (0.22, 0.05, 0.05), 0.02, metal("#F2C14E", 0.25)),
          rbox((0, -0.27, 0), (0.05, 0.14, 0.05), 0.02, plastic("#5A3A1E")),
          ball((0, -0.35, 0), 0.04, metal("#F2C14E", 0.25))]
    sword = group(sw, loc=(0.1, 0.04, 0.2), rot=(0, 0, -35), name="sword")
    parts = [shield, sword]
    if not mini:
        parts.append(slab([rounded_poly([(-0.08, 0.12), (0.0, 0.18), (0.08, 0.12), (0.0, -0.1)], 0.02)], 0.03, 0.01,
                          metal("#F2C14E"), z=0.1))
        parts[-1].location.x, parts[-1].location.y = -0.08, -0.02
    group(parts, loc=(0, 0, 0.04), rot=(-16, 10, 0), scale=1.0)


def lumbre_c(mini):
    """A stone archway, warm light inside, a torch beside it."""
    tile(LU_TOP, LU_BOT)
    pts = [(-0.3, -0.32), (-0.3, 0.08)]
    pts += [(0.3 * math.cos(math.radians(a)), 0.08 + 0.3 * math.sin(math.radians(a))) for a in range(165, 0, -15)]
    pts += [(0.3, 0.08), (0.3, -0.32), (0.18, -0.32), (0.18, 0.08)]
    pts += [(0.18 * math.cos(math.radians(a)), 0.08 + 0.18 * math.sin(math.radians(a))) for a in range(15, 180, 15)]
    pts += [(-0.18, 0.08), (-0.18, -0.32)]
    arch = slab([pts], 0.12, 0.02, plastic("#6A5A56", 0.6))
    parts = [arch, rbox((0, -0.08, 0.02), (0.34, 0.48, 0.02), 0.1, glow("#FF9A3A", 1.2))]
    if not mini:
        parts += _flame(0.38, 0.14, 0.12, 0.8)
    group(parts, loc=(-0.02, 0.02, 0.04), rot=(-16, 10, 0), scale=1.0)


# -- Billar (3D pool and carom) --------------------------------------------

BI_TOP, BI_BOT = "#2FA45A", "#145A2C"


def _pool_ball(x, y, r, c, num=None, stripe=False, mini=False):
    parts = [ball((x, y, r), r, glossy(c))]
    if num and not mini:
        parts.append(ball((x, y, r * 1.92), r * 0.46, glossy("#FFFFFF"), scale=(1, 1, 0.3)))
        parts.append(text(num, plastic("#1C1C1E", 0.4), size=r * 0.62, depth=0.012, bevel=0.002, c=(x, y - r * 0.01, r * 2.02)))
    elif num:
        parts.append(ball((x, y, r * 1.9), r * 0.42, glossy("#FFFFFF"), scale=(1, 1, 0.25)))
    return parts


def billar_a(mini):
    """The black 8."""
    tile(BI_TOP, BI_BOT)
    group(_pool_ball(0, 0, 0.3, "#16161A", "8", mini=mini), loc=(0, 0, 0), rot=(-14, 10, 0), scale=1.0)


def billar_b(mini):
    """The balls racked in their triangle."""
    tile(BI_TOP, BI_BOT)
    cols = ("#FFD60A", "#2D5BD8", "#FF3B30", "#16161A", "#7A3AE0", "#FF8A1A")
    parts = []
    r = 0.085 if not mini else 0.1
    k = 0
    rows = 3
    for row in range(rows):
        for i in range(row + 1):
            x = (i - row / 2) * 2.05 * r
            y = 0.18 - row * 1.8 * r
            parts += _pool_ball(x, y, r, cols[k % 6])
            k += 1
    tri = slab([rounded_poly([(0, 0.34), (0.34, -0.26), (-0.34, -0.26)], 0.05),
                rounded_poly([(0, 0.27), (0.27, -0.21), (-0.27, -0.21)], 0.03)[::-1]], 0.06, 0.015, plastic("#8A5A30", 0.4))
    tri.location.y = -0.04
    parts.append(tri)
    group(parts, loc=(0, 0.02, 0.0), rot=(-14, 10, 0), scale=1.0)


def billar_c(mini):
    """The cue ball and the cue about to strike."""
    tile(BI_TOP, BI_BOT)
    parts = _pool_ball(-0.12, 0.12, 0.14, "#FAF6EC")
    cue = [cyl((0, 0, 0), 0.025, 0.7, plastic("#E8D3A8", 0.4), rot=(0, R90, 0), r2=0.04),
           cyl((-0.36, 0, 0), 0.026, 0.03, plastic("#2D7BF0"), rot=(0, R90, 0))]
    parts.append(group(cue, loc=(0.2, -0.16, 0.12), rot=(0, -6, 35), name="cue"))
    if not mini:
        parts += _pool_ball(0.26, 0.3, 0.08, "#FF3B30")
    group(parts, loc=(0, 0, 0.0), rot=(-14, 10, 0), scale=1.0)


# -- Corsario (a pirate ship among islands) --------------------------------

CS_TOP, CS_BOT = "#4FA0D8", "#14507A"


def _ship(s=1.0, mini=False):
    hull = slab([rounded_poly([(-0.32 * s, 0.0), (0.36 * s, 0.0), (0.26 * s, -0.16 * s), (-0.26 * s, -0.16 * s)], 0.03)],
                0.16, 0.04, glossy("#8A4A28"))
    parts = [hull, rbox((0, -0.02 * s, 0.17), (0.6 * s, 0.03 * s, 0.03), 0.01, glossy("#C8742E")),
             rbox((-0.02 * s, 0.24 * s, 0.1), (0.025, 0.5 * s, 0.025), 0.01, plastic("#5A3A1E"))]
    for y, w in ((0.32, 0.36), (0.14, 0.42)):
        sail = rbox((-0.02 * s, y * s, 0.14), (w * s, 0.16 * s, 0.03), 0.04, plastic("#F6F1E4", 0.5))
        parts.append(sail)
    parts.append(slab([[(0, 0.5 * s), (0.14 * s, 0.46 * s), (0, 0.42 * s)]], 0.02, 0.0, glossy("#E33030"), z=0.14))
    parts[-1].location.x = -0.02 * s
    return parts


def corsario_a(mini):
    """The ship under sail, on the waves."""
    tile(CS_TOP, CS_BOT)
    parts = _ship(1.0, mini)
    for p in parts:
        p.location.y += 0.04
    if not mini:
        for i, x in enumerate((-0.3, 0.0, 0.3)):
            parts.append(capsule((x - 0.12, -0.34, 0.04), (x + 0.12, -0.34, 0.04), 0.03, glossy("#DFF2FF")))
    group(parts, loc=(0, 0.0, 0.04), rot=(-14, 10, 0), scale=1.0)


def corsario_b(mini):
    """A cannon on its carriage."""
    tile("#F0A050", "#8A3A14")
    wood = glossy("#8A4A28")
    iron = metal("#3A3E46", 0.35)
    parts = [rbox((0, -0.08, 0.08), (0.4, 0.3, 0.12), 0.04, wood),
             cyl((0.0, 0.08, 0.2), 0.11, 0.56, iron, rot=(math.radians(-70), 0, 0), r2=0.08, bevel=0.02),
             ball((0.0, -0.16, 0.18), 0.08, iron)]
    for x in (-0.22, 0.22):
        parts.append(cyl((x, -0.12, 0.08), 0.1, 0.05, wood, rot=(0, R90, 0), bevel=0.012))
    if not mini:
        parts += [ball((0.3, -0.32, 0.06), 0.06, iron), ball((0.36, -0.22, 0.06), 0.06, iron)]
    group(parts, loc=(0, 0.02, 0.0), rot=(-16, 10, 0), scale=1.0)


def corsario_c(mini):
    """An island with a palm tree, the ship sailing past."""
    tile(CS_TOP, CS_BOT)
    parts = [ball((-0.14, 0.12, 0.02), 0.22, plastic("#F2D49A", 0.5), scale=(1.2, 0.8, 0.35)),
             tube([(-0.16, 0.12, 0.08), (-0.12, 0.2, 0.2), (-0.2, 0.3, 0.3)], 0.02, plastic("#7A5A3A"))]
    for a in (0, 70, 140, 210, 280):
        r = math.radians(a)
        parts.append(ball((-0.2 + 0.1 * math.cos(r), 0.3 + 0.1 * math.sin(r), 0.31), 0.06, glossy("#2EA84A"),
                          scale=(1.6, 0.6, 0.3)))
    ship = group(_ship(0.55, True), loc=(0.18, -0.2, 0.0), name="ship")
    parts.append(ship)
    group(parts, loc=(0, 0, 0.04), rot=(-14, 10, 0), scale=1.0)


MODELS["demo.memotest"] = {"a": parejas_a, "b": parejas_b, "c": parejas_c}
MODELS["demo.lumbre"] = {"a": lumbre_a, "b": lumbre_b, "c": lumbre_c}
MODELS["demo.billar"] = {"a": billar_a, "b": billar_b, "c": billar_c}
MODELS["demo.piratas"] = {"a": corsario_a, "b": corsario_b, "c": corsario_c}


# -- Ruedas, Gecko, Cauce, Puentes -----------------------------------------

def ruedas_a(mini):
    """Two metal wheels that cross, coloured beads round them, on wood."""
    tile("#B8763E", "#3A2010")
    steel = metal("#C9CED6", 0.25)
    cols = ("#2D5BD8", "#E33030", "#34C759", "#FFD60A", "#FAF6EC")
    parts = []
    for k, (cx, cy) in enumerate(((-0.13, 0.08), (0.15, -0.1))):
        parts += [slab([circle(cx, cy, 0.24), circle(cx, cy, 0.17)], 0.06, 0.02, steel, z=0.02 + k * 0.02),
                  cyl((cx, cy, 0.06 + k * 0.02), 0.07, 0.05, steel, bevel=0.015),
                  ball((cx, cy, 0.1 + k * 0.02), 0.035, glossy(cols[k + 1]))]
        n = 8 if not mini else 5
        for i in range(n):
            a = 2 * math.pi * i / n + k * 0.3
            parts.append(ball((cx + 0.205 * math.cos(a), cy + 0.205 * math.sin(a), 0.09 + k * 0.02),
                              0.045 if not mini else 0.06, glossy(cols[(i + k) % 5])))
    group(parts, loc=(0, 0, 0.04), rot=(-16, 10, 0), scale=1.0)


def gecko_a(mini):
    """A yellow spotted gecko, running."""
    tile("#5AB83E", "#123A20")
    yel = glossy("#F2C230")
    body = [(-0.02, 0.22, 0.1, 0.12), (0.0, 0.08, 0.1, 0.12), (0.02, -0.06, 0.1, 0.11)]
    parts = [blob(body, yel, scale=(1, 1, 0.6)),
             ball((-0.04, 0.33, 0.1), 0.1, yel, scale=(1, 1.1, 0.6)),
             tube([(0.02, -0.14, 0.08), (0.08, -0.3, 0.06), (-0.04, -0.4, 0.05), (-0.16, -0.36, 0.04)], 0.035, yel)]
    for (x0, y0, x1, y1) in ((-0.08, 0.2, -0.24, 0.28), (0.06, 0.18, 0.22, 0.1), (-0.06, -0.04, -0.22, -0.12),
                             (0.08, -0.06, 0.22, 0.02)):
        parts.append(capsule((x0, y0, 0.08), (x1, y1, 0.06), 0.03, yel))
        parts.append(ball((x1, y1, 0.06), 0.035, yel))
    for e in (-1, 1):
        parts.append(ball((-0.04 + e * 0.05, 0.38, 0.14), 0.025, plastic("#1C1C1E")))
    if not mini:
        for x, y in ((0.0, 0.14), (-0.03, 0.02), (0.03, -0.06), (0.04, 0.24), (0.05, -0.2)):
            parts.append(ball((x, y, 0.14), 0.025, plastic("#5A3A10"), scale=(1, 1, 0.3)))
    group(parts, loc=(0, 0, 0.02), rot=(-14, 8, -20), scale=1.05)


def cauce_a(mini):
    """A wooden block with a groove carved in it, the steel ball rolling."""
    tile("#D8A060", "#5A3418")
    wood = plastic("#C98B4E", 0.55)
    parts = [rbox((0, 0, 0.06), (0.74, 0.74, 0.12), 0.06, wood)]
    groove = [(-0.37, 0.14, 0.125), (-0.12, 0.14, 0.125), (0.08, 0.08, 0.125), (0.12, -0.12, 0.125), (0.12, -0.37, 0.125)]
    parts.append(tube(groove, 0.06 if not mini else 0.075, plastic("#6A4020", 0.6), order=3))
    parts.append(ball((0.0, 0.13, 0.17), 0.07 if not mini else 0.09, metal("#E3E7EC", 0.1)))
    if not mini:
        parts.append(cyl((0.12, -0.3, 0.12), 0.07, 0.02, plastic("#16161A")))
    group(parts, loc=(0, 0, 0.04), rot=(-16, 10, 0), scale=1.0)


def puentes_a(mini):
    """A truss bridge over a gorge, a little truck crossing it."""
    tile("#F2A33A", "#2F6FB8")
    rock = plastic("#B8643A", 0.6)
    beam = metal("#D7DBE2", 0.3)
    parts = [rbox((-0.36, -0.2, 0.08), (0.2, 0.5, 0.16), 0.04, rock), rbox((0.36, -0.2, 0.08), (0.2, 0.5, 0.16), 0.04, rock),
             rbox((0, 0.0, 0.17), (0.86, 0.06, 0.04), 0.015, beam)]
    xs = [-0.36, -0.18, 0.0, 0.18, 0.36]
    for i in range(len(xs) - 1):
        a, b = xs[i], xs[i + 1]
        top = 0.2
        parts.append(capsule((a, 0.0, 0.19), ((a + b) / 2, top, 0.19), 0.014, beam))
        parts.append(capsule(((a + b) / 2, top, 0.19), (b, 0.0, 0.19), 0.014, beam))
        if i < len(xs) - 2:
            parts.append(capsule(((a + b) / 2, top, 0.19), ((b + xs[i + 2]) / 2, top, 0.19), 0.014, beam))
    truck = [rbox((0, 0, 0), (0.18, 0.1, 0.06), 0.02, glossy("#FFFFFF")),
             rbox((0.12, -0.01, 0), (0.07, 0.08, 0.06), 0.02, glossy("#E33030"))]
    if not mini:
        truck += [cyl((-0.05, -0.06, -0.01), 0.025, 0.02, plastic("#1C1C1E"), rot=(R90, 0, 0)),
                  cyl((0.12, -0.06, -0.01), 0.025, 0.02, plastic("#1C1C1E"), rot=(R90, 0, 0))]
    parts.append(group(truck, loc=(-0.1, 0.08, 0.23), name="truck"))
    group(parts, loc=(0, 0.04, 0.02), rot=(-16, 10, 0), scale=1.0)


MODELS["demo.ruedas"] = {"a": ruedas_a}
MODELS["demo.gecko"] = {"a": gecko_a}
MODELS["demo.cauce"] = {"a": cauce_a}
MODELS["demo.puentes"] = {"a": puentes_a}


# -- Golfito (colourful mini golf) -----------------------------------------

def golfito_a(mini):
    """A windmill seen from the front on a mini-golf green, the white ball and
    the hole in front of it."""
    tile("#5AD4F5", "#1060B0")
    rim = slab([rounded_poly([(-0.4, -0.42), (0.4, -0.42), (0.4, -0.04), (-0.4, -0.04)], 0.08)], 0.07, 0.02,
               glossy("#FF4D7A"))
    green = slab([rounded_poly([(-0.35, -0.38), (0.35, -0.38), (0.35, -0.08), (-0.35, -0.08)], 0.06)], 0.08, 0.02,
                 plastic("#3CC85A", 0.45))
    tower = slab([rounded_poly([(-0.13, -0.12), (0.13, -0.12), (0.09, 0.2), (-0.09, 0.2)], 0.02)], 0.1, 0.03,
                 glossy("#FFFFFF"), z=0.06)
    roof = slab([rounded_poly([(-0.13, 0.18), (0.13, 0.18), (0.0, 0.34)], 0.02)], 0.1, 0.03, glossy("#E33030"), z=0.07)
    door = rbox((0, -0.06, 0.17), (0.08, 0.11, 0.02), 0.03, plastic("#8A5A3C"))
    blades = []
    for a in (25, 115):
        bl = rbox((0, 0.18, 0.2), (0.62, 0.07, 0.025), 0.025, plastic("#F2D9A8", 0.45))
        bl.rotation_euler.z = math.radians(a)
        blades.append(bl)
    hub = cyl((0, 0.18, 0.22), 0.04, 0.04, plastic("#5A3A1E"), bevel=0.01)
    parts = [rim, green, tower, roof, door] + blades + [hub,
             ball((-0.2, -0.27, 0.12), 0.05 if not mini else 0.065, glossy("#FFFFFF")),
             cyl((0.22, -0.26, 0.085), 0.045, 0.01, plastic("#16161A"))]
    group(parts, loc=(0, 0.04, 0.02), rot=(-16, 10, 0), scale=1.0)


MODELS["demo.golfito"] = {"a": golfito_a}


# -- ADB, Analizador USB, Central MQTT -------------------------------------
# No Android robot and no USB trident: both are marks.

def _phone(x, y, z, s, screen, mini, rz=0):
    parts = [rbox((0, 0, 0), (0.34 * s, 0.62 * s, 0.06), 0.06 * s, glossy("#2C2F36")),
             rbox((0, 0.01 * s, 0.032), (0.29 * s, 0.5 * s, 0.01), 0.04 * s, glossy(screen))]
    if not mini:
        parts.append(cyl((0, 0.28 * s, 0.035), 0.012 * s, 0.01, plastic("#5A5E66")))
    return group(parts, loc=(x, y, z), rot=(0, 0, rz), name="phone")


def adb_a(mini):
    """A phone with a console on its screen, its USB cable plugged in."""
    tile("#6A7AF0", "#1E2466")
    ph = _phone(-0.06, 0.06, 0.06, 1.0, "#0E1A14", mini, rz=-8)
    parts = [ph,
             text(">_", glow("#5CFF9A", 1.6), size=0.14 if not mini else 0.18, depth=0.012, bevel=0.003, c=(-0.08, 0.12, 0.1)),
             tube([(-0.02, -0.26, 0.06), (0.04, -0.36, 0.05), (0.2, -0.36, 0.04), (0.3, -0.22, 0.04)], 0.025,
                  plastic("#F4F5F8")),
             rbox((0.3, -0.16, 0.05), (0.08, 0.12, 0.06), 0.02, metal("#D7DBE2"))]
    if not mini:
        for i, w in enumerate((0.16, 0.2, 0.12)):
            parts.append(rbox((-0.14 + w / 2, -0.02 - i * 0.06, 0.1), (w, 0.02, 0.01), 0.008, glow("#5CFF9A", 0.8)))
    group(parts, loc=(0, 0.02, 0.02), rot=(-16, 10, 0), scale=1.0)


def adb_b(mini):
    """A tablet and a phone, a cable down to a little board."""
    tile("#6A7AF0", "#1E2466")
    tab = group([rbox((0, 0, 0), (0.5, 0.38, 0.05), 0.05, glossy("#2C2F36")),
                 rbox((0, 0, 0.027), (0.44, 0.32, 0.01), 0.035, glossy("#4F86FF"))], loc=(-0.1, 0.14, 0.04), name="tab")
    ph = _phone(0.22, 0.02, 0.1, 0.6, "#5CFF9A", mini)
    board = [rbox((0, -0.3, 0.03), (0.3, 0.14, 0.04), 0.02, plastic("#1F9D55", 0.4)),
             rbox((0.0, -0.3, 0.06), (0.1, 0.08, 0.03), 0.015, plastic("#1C1C1E"))]
    parts = [tab, ph] + board + [tube([(0.22, -0.16, 0.06), (0.2, -0.22, 0.05), (0.1, -0.24, 0.05)], 0.02, plastic("#F4F5F8"))]
    group(parts, loc=(0, 0.02, 0.02), rot=(-16, 10, 0), scale=1.0)


def _usb_plug(s=1.0):
    return [rbox((0, -0.1 * s, 0), (0.22 * s, 0.3 * s, 0.12 * s), 0.05 * s, glossy("#F4F5F8")),
            rbox((0, 0.12 * s, 0), (0.18 * s, 0.18 * s, 0.07 * s), 0.01, metal("#D7DBE2", 0.25)),
            rbox((-0.04 * s, 0.16 * s, 0.036 * s), (0.04 * s, 0.04 * s, 0.01), 0.005, plastic("#2C2F36")),
            rbox((0.04 * s, 0.16 * s, 0.036 * s), (0.04 * s, 0.04 * s, 0.01), 0.005, plastic("#2C2F36"))]


def analizador_a(mini):
    """A USB plug under a magnifying glass."""
    tile("#5A8BF0", "#162E66")
    plug = group(_usb_plug(1.2) + [tube([(0, -0.28, 0), (0.02, -0.4, -0.02)], 0.035, plastic("#2C2F36"))],
                 loc=(-0.1, 0.0, 0.1), rot=(0, 0, 20), name="plug")
    lens = [slab([circle(0, 0, 0.16), circle(0, 0, 0.12)], 0.06, 0.02, glossy("#FFD60A")),
            cyl((0, 0, 0.02), 0.12, 0.01, glass("#CFE6FF"), verts=64),
            capsule((0.12, -0.12, 0.03), (0.26, -0.26, 0.03), 0.035, glossy("#FFD60A"))]
    parts = [plug, group(lens, loc=(0.1, 0.1, 0.2), name="lens")]
    group(parts, loc=(0, 0, 0.02), rot=(-16, 10, 0), scale=1.0)


def analizador_b(mini):
    """A USB plug and the signal it carries, on a little screen."""
    tile("#5A8BF0", "#162E66")
    scr = [rbox((0, 0.14, 0.06), (0.7, 0.36, 0.08), 0.05, plastic("#1C2A44", 0.35))]
    pts = [(-0.28, 0.08), (-0.18, 0.08), (-0.18, 0.2), (-0.06, 0.2), (-0.06, 0.08), (0.06, 0.08), (0.06, 0.2), (0.16, 0.2),
           (0.16, 0.08), (0.28, 0.08)]
    scr.append(tube([(x, y, 0.11) for x, y in pts], 0.014 if not mini else 0.022, glow("#5CFF9A", 1.8), order=2))
    plug = group(_usb_plug(0.9), loc=(0, -0.26, 0.08), rot=(0, 0, 0), name="plug")
    group(scr + [plug, tube([(0, -0.12, 0.1), (0, 0.0, 0.08)], 0.025, plastic("#2C2F36"))], loc=(0, 0, 0.02),
          rot=(-16, 10, 0), scale=1.0)


def mqttx_a(mini):
    """A central hub and the house's things around it, all linked."""
    tile("#B89EFF", "#5B21B6")
    hub = [cyl((0, 0, 0.08), 0.16, 0.14, glossy("#FFFFFF"), bevel=0.05, verts=64),
           cyl((0, 0, 0.15), 0.06, 0.02, glow("#C9A2FF", 1.8))]
    sats = [(0.3, 0.22, "#FFD60A"), (-0.3, 0.2, "#5EE7FF"), (0.28, -0.24, "#FF6BC2"), (-0.26, -0.26, "#34C759")]
    if mini:
        sats = sats[:3]
    parts = hub[:]
    for x, y, c in sats:
        parts.append(tube([(0, 0, 0.06), (x, y, 0.06)], 0.018, plastic("#F0E8FF", 0.4), order=2))
        parts.append(ball((x, y, 0.08), 0.08, glossy(c)))
    group(parts, loc=(0, 0, 0.04), rot=(-16, 10, 0), scale=1.0)


def mqttx_b(mini):
    """A broker box, messages coming in and going out through a bridge."""
    tile("#B89EFF", "#5B21B6")
    parts = [rbox((0, 0.02, 0.1), (0.36, 0.44, 0.2), 0.06, glossy("#FFFFFF")),
             ball((-0.08, 0.14, 0.21), 0.025, glow("#34C759", 2.5)),
             ball((0.0, 0.14, 0.21), 0.025, glow("#C9A2FF", 2.5))]
    for k, y in enumerate((0.12, -0.08)):
        for s in (-1, 1):
            parts.append(rbox((s * 0.33, y, 0.08), (0.16, 0.08, 0.08), 0.03, glossy("#FFD60A" if s < 0 else "#5EE7FF")))
            if not mini:
                parts.append(slab([[(s * 0.23, y + 0.04), (s * 0.23 + s * 0.06 * (1 if k == 0 else -1), y), (s * 0.23, y - 0.04)]],
                                  0.03, 0.008, plastic("#FFFFFF"), z=0.08))
    group(parts, loc=(0, 0, 0.02), rot=(-16, 10, 0), scale=1.0)


MODELS["aos.adb"] = {"a": adb_a, "b": adb_b}
MODELS["aos.analizador_usb"] = {"a": analizador_a, "b": analizador_b}
MODELS["aos.mqttx"] = {"a": mqttx_a, "b": mqttx_b}


# -- Explorador (an armed off-roader on unknown planets) -------------------

RV_TOP, RV_BOT = "#5A3E9E", "#E87A40"


def _jeep(mini, s=1.0):
    """The off-roader seen from the side: orange body, blue stripe, the cab,
    the turret and its cyan gun, fat black wheels (faces to the camera)."""
    orange = glossy("#F2A030")
    body = slab([rounded_poly([(-0.34, -0.06), (0.34, -0.06), (0.36, 0.06), (0.14, 0.08), (0.06, 0.2), (-0.22, 0.2),
                               (-0.28, 0.08), (-0.36, 0.06)], 0.04)], 0.16, 0.04, orange)
    parts = [body,
             rbox((0, -0.005, 0.17), (0.66, 0.035, 0.01), 0.01, glossy("#2D5BD8")),
             slab([rounded_poly([(-0.2, 0.1), (0.04, 0.1), (-0.02, 0.18), (-0.18, 0.18)], 0.015)], 0.02, 0.006,
                  glossy("#5EC8FF"), z=0.16),
             rbox((0.18, 0.13, 0.12), (0.12, 0.06, 0.08), 0.02, plastic("#5C5E66")),
             capsule((0.18, 0.15, 0.15), (0.4, 0.24, 0.15), 0.022, glossy("#26282C"))]
    for x in (-0.22, 0.22):
        parts += [cyl((x, -0.1, 0.08), 0.11, 0.12, plastic("#1C1C20", 0.6), bevel=0.03, verts=48),
                  cyl((x, -0.1, 0.15), 0.05, 0.02, metal("#B0B6C0"), verts=32)]
    if not mini:
        parts.append(ball((0.42, 0.25, 0.16), 0.03, glow("#5EE7FF", 3.0)))
    return group(parts, scale=s, name="jeep")


def rover_a(mini):
    """The off-roader with its turret, a ringed planet in the sky."""
    tile(RV_TOP, RV_BOT)
    jeep = _jeep(mini, 1.0)
    jeep.location = (-0.04, -0.12, 0.04)
    planet = [ball((0.22, 0.28, 0.06), 0.11, glossy("#E8C090"))]
    ring = slab([circle(0, 0, 0.2), circle(0, 0, 0.15)], 0.012, 0.004, plastic("#F4E4D0", 0.4))
    ring.location = (0.22, 0.28, 0.06)
    ring.rotation_euler = (math.radians(72), math.radians(-18), 0)
    group([jeep] + planet + [ring], loc=(0, 0, 0.02), rot=(-14, 8, 0), scale=1.0)


def rover_b(mini):
    """The off-roader firing at a flying saucer."""
    tile(RV_TOP, RV_BOT)
    jeep = _jeep(mini, 0.85)
    jeep.location = (-0.08, -0.2, 0.04)
    ufo = [cyl((0, 0, 0), 0.18, 0.05, metal("#C9CED6", 0.25), bevel=0.02, verts=64),
           ball((0, 0, 0.03), 0.08, glow("#9CFF5A", 0.8), scale=(1, 1, 0.7))]
    if not mini:
        for i in range(5):
            a = 2 * math.pi * i / 5
            ufo.append(ball((0.15 * math.cos(a), 0.15 * math.sin(a), 0.0), 0.02, glow("#FFD60A", 2.0)))
    parts = [jeep, group(ufo, loc=(0.16, 0.26, 0.24), rot=(-58, 0, -8), scale=1.2, name="ufo"),
             capsule((0.3, 0.03, 0.16), (0.16, 0.18, 0.18), 0.018, glow("#5EE7FF", 2.5))]
    group(parts, loc=(0, 0, 0.02), rot=(-14, 8, 0), scale=1.0)


MODELS["demo.rover"] = {"a": rover_a, "b": rover_b}


# -- AI Chat (aos.charla): chat with language models, by voice too ---------
# Not Mensajes' two bubbles nor Bot's robot; no provider's mark.

CH_TOP, CH_BOT = "#9A7DFF", "#3A1F9E"


def _sparkle(x, y, z, r, m):
    pts = []
    for i in range(8):
        rr = r if i % 2 == 0 else r * 0.28
        a = math.radians(90 + i * 45)
        pts.append((x + rr * math.cos(a), y + rr * math.sin(a)))
    return slab([rounded_poly(pts, [r * 0.05 if i % 2 == 0 else r * 0.12 for i in range(8)])], 0.05, 0.015, m, z=z)


def charla_a(mini):
    """A speech bubble with sparkles: a chat with an AI."""
    tile(CH_TOP, CH_BOT)
    parts = [_bubble(-0.04, -0.04, 0.66, 0.48, glossy("#FFFFFF"), z=0.04, tail=-1, depth=0.12),
             _sparkle(-0.06, -0.02, 0.16, 0.16 if not mini else 0.19, glossy("#7D5BF6"))]
    if not mini:
        parts += [_sparkle(0.12, 0.09, 0.16, 0.07, glossy("#B89EFF")), _sparkle(0.27, 0.3, 0.06, 0.08, glow("#FFE07A", 1.5))]
    group(parts, loc=(0, 0.02, 0.04), rot=(-16, 10, 0), scale=1.0)


def charla_b(mini):
    """A speech bubble and a microphone in front of it: talk to the AI."""
    tile(CH_TOP, CH_BOT)
    parts = [_bubble(0.08, 0.12, 0.6, 0.44, glossy("#FFFFFF"), z=0.04, tail=1, depth=0.1),
             _sparkle(0.08, 0.14, 0.15, 0.13 if not mini else 0.16, glossy("#7D5BF6"))]
    mic = [capsule((0, 0.08, 0.0), (0, -0.04, 0.0), 0.1, glossy("#2C2F36")),
           tube([(-0.13, 0.0, 0.0), (-0.13, -0.15, 0.0), (0.13, -0.15, 0.0), (0.13, 0.0, 0.0)], 0.018, metal(), order=2),
           capsule((0, -0.14, 0.0), (0, -0.24, 0.0), 0.018, metal()),
           rbox((0, -0.25, 0.0), (0.16, 0.03, 0.03), 0.012, metal())]
    if not mini:
        mic.append(ball((0, 0.1, 0.08), 0.02, glow("#FF6BC2", 2.0)))
    parts.append(group(mic, loc=(-0.2, -0.12, 0.18), name="mic"))
    group(parts, loc=(0, 0, 0.04), rot=(-16, 10, 0), scale=1.0)


MODELS["aos.charla"] = {"a": charla_a, "b": charla_b}
