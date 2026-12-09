"""'linea' models: Malla, Mensajes, Correo, Cielo and Bot.

VARIANTS holds the options shown to the user; ART holds the chosen one for
each app (what build.py renders into the pack). Nothing of Telegram's mark,
no paper plane.
"""

import math

from lib import KO, C, L, P, R, arc, poly, star, waves

PAIRS = {
    "aos.malla": ("#9CFFB0", "#22C55E"),
    "aos.mensajes": ("#9ED8FF", "#2F7BEA"),
    "aos.correo": ("#FFE36A", "#3AA0FF"),
    "aos.cielo": ("#FFF2B0", "#7A8CFF"),
    "aos.bot": ("#9EF0FF", "#1C9BE0"),
}


def _bubble(x0, y0, x1, y1, tail_left=True, extra=""):
    r = 10
    tx = x0 + 18 if tail_left else x1 - 18
    t = (f"L{tx + 6},{y1} L{tx - 6},{y1 + 12} L{tx - 2},{y1}" if tail_left
         else f"L{tx + 2},{y1} L{tx + 6},{y1 + 12} L{tx - 6},{y1}")
    return P(f"M{x0 + r},{y0} H{x1 - r} Q{x1},{y0} {x1},{y0 + r} V{y1 - r} Q{x1},{y1} {x1 - r},{y1} "
             f"H{tx + 6 if not tail_left else tx + 6} {t} H{x0 + r} Q{x0},{y1} {x0},{y1 - r} V{y0 + r} "
             f"Q{x0},{y0} {x0 + r},{y0} Z", extra)


def malla_a(m):
    """Three nodes linked into a mesh, one sending."""
    pts = [(30, 36), (90, 42), (58, 92)]
    lines = "".join(L(*pts[i], *pts[(i + 1) % 3]) for i in range(3))
    lines += waves(90, 42, 2 if not m.mini else 1, 12, 10, -20, 70)
    return lines, "".join(C(x, y, 9 if not m.mini else 11) for x, y in pts)


def malla_b(m):
    """A handheld node, its antenna sending."""
    lines = R(34, 48, 40, 54, 8) + L(64, 48, 64, 24) + waves(64, 22, 2 if not m.mini else 1, 12, 11, -40, 60)
    return lines, C(46, 62, 4) + ("" if m.mini else R(42, 76, 24, 12, 3))


def mensajes_a(m):
    """Two bubbles, one answering the other."""
    a = _bubble(14, 18, 74, 58)
    b = _bubble(46, 56, 106, 94, tail_left=False, extra=KO)
    fills = "" if m.mini else "".join(C(64 + i * 12, 75, 3.5) for i in range(3))
    return a + b, fills


def mensajes_b(m):
    """One bubble, someone typing."""
    return _bubble(16, 24, 104, 86), "".join(C(42 + i * 18, 55, 6 if not m.mini else 7) for i in range(3))


def correo_a(m):
    """An envelope."""
    return R(16, 30, 88, 62, 8) + P("M18,34 L60,66 L102,34"), ""


def correo_b(m):
    """An @ sign."""
    lines = C(60, 60, 14) + P("M74,48 V66 Q74,78 86,74 Q100,68 100,58 C100,34 82,18 60,18 C36,18 18,36 18,60 "
                              "C18,84 36,102 60,102 C72,102 82,98 90,92")
    return lines, ""


def cielo_a(m):
    """The Moon and stars."""
    moon = P("M70,22 C48,24 32,40 32,62 C32,84 50,100 72,100 C84,100 94,94 100,86 C78,88 58,72 58,50 "
             "C58,38 62,28 70,22 Z")
    return moon, star(86, 38, 11, 4.5) + ("" if m.mini else star(100, 60, 6, 2.5) + star(22, 30, 5, 2))


def cielo_b(m):
    """A telescope on its tripod, a star."""
    g = '<g transform="rotate(-28 56 50)">'
    lines = g + R(26, 40, 62, 18, 7) + R(84, 36, 10, 26, 3) + "</g>"
    lines += L(56, 58, 40, 100) + L(56, 58, 72, 100) + L(56, 58, 56, 98)
    return lines, star(92, 22, 10, 4)


def bot_a(m):
    """A robot's head, its antenna up."""
    lines = R(22, 36, 76, 58, 16) + L(60, 36, 60, 22)
    if not m.mini:
        lines += L(48, 80, 72, 80) + R(14, 56, 8, 18, 4) + R(98, 56, 8, 18, 4)
    return lines, C(60, 18, 5) + C(45, 62, 7) + C(75, 62, 7)


def bot_b(m):
    """A robot's head in a speech bubble: the bot that answers."""
    lines = _bubble(14, 22, 106, 90) + R(36, 38, 48, 36, 10) + L(60, 38, 60, 30)
    return lines, C(50, 56, 5) + C(70, 56, 5) + C(60, 28, 4)


VARIANTS = {
    "aos.malla": {"a": malla_a, "b": malla_b},
    "aos.mensajes": {"a": mensajes_a, "b": mensajes_b},
    "aos.correo": {"a": correo_a, "b": correo_b},
    "aos.cielo": {"a": cielo_a, "b": cielo_b},
    "aos.bot": {"a": bot_a, "b": bot_b},
}

# The chosen one per app: set once the user picks (build.py renders only the
# apps in elegidos.json).
ART = {"aos.malla": malla_a, "aos.mensajes": mensajes_a, "aos.correo": correo_a, "aos.cielo": cielo_a,
       "aos.bot": bot_b}


def grabador_a(m):
    """The security camera on its arm, the recording dot."""
    body = '<g transform="rotate(-20 56 50)">' + R(22, 36, 64, 30, 10) + "</g>"
    lines = body + C(30, 58, 8, KO) + P("M74,66 L80,86 M64,92 L96,92")
    return lines, C(94, 26, 8 if not m.mini else 10)


def grabador_b(m):
    """A screen, a figure boxed by the motion detector, the recording dot."""
    lines = R(14, 22, 92, 70, 10) + L(60, 92, 60, 102) + L(42, 104, 78, 104)
    lines += P("M50,40 H74 V78 H50 Z") if not m.mini else P("M48,38 H76 V80 H48 Z")
    fills = C(62, 50, 5) + R(56, 58, 12, 16, 4) + C(28, 36, 6 if not m.mini else 8)
    return lines, fills


VARIANTS["aos.grabador"] = {"a": grabador_a, "b": grabador_b}
PAIRS["aos.grabador"] = ("#C8D6E8", "#FF3B30")

ART["aos.grabador"] = grabador_a


def botonera_a(m):
    """A grid of big buttons, one pressed."""
    n = 3 if not m.mini else 2
    k = 84 / n
    lines, fills = "", ""
    for r in range(n):
        for c in range(n):
            x, y = 18 + c * k + k / 2, 18 + r * k + k / 2
            if (r, c) == ((1, 1) if not m.mini else (0, 1)):
                fills += C(x, y, k * 0.36)
            else:
                lines += C(x, y, k * 0.32)
    return lines, fills


def botonera_b(m):
    """One big button, sound coming out of it."""
    lines = C(48, 68, 26) + waves(48, 68, 2 if not m.mini else 1, 36, 13, 10, 80)
    return lines, C(48, 68, 13)


def marcador_a(m):
    """Truco's matches: a square of four and the fifth across."""
    lines = L(28, 30, 28, 90) + L(92, 30, 92, 90) + L(34, 24, 86, 24) + L(34, 96, 86, 96) + L(30, 92, 90, 28)
    heads = C(28, 30, 5) + C(92, 90, 5) + C(86, 24, 5) + C(34, 96, 5) + C(90, 28, 5)
    return lines, heads if not m.mini else ""


def marcador_b(m):
    """A stadium scoreboard, two to one."""
    T = lambda x, y, s, t: (f'<text x="{x}" y="{y}" font-family="Helvetica" font-weight="bold" font-size="{s}" '
                            f'text-anchor="middle">{t}</text>')
    lines = R(14, 26, 92, 62, 10) + L(60, 88, 60, 104) + L(60, 34, 60, 80)
    return lines, T(37, 72, 34, "2") + T(83, 72, 34, "1")


VARIANTS["aos.botonera"] = {"a": botonera_a, "b": botonera_b}
VARIANTS["aos.marcador"] = {"a": marcador_a, "b": marcador_b}
PAIRS["aos.botonera"] = ("#C8B6FF", "#7A5CFF")
PAIRS["aos.marcador"] = ("#B6FF6A", "#22A85A")
ART["aos.botonera"] = botonera_b
ART["aos.marcador"] = marcador_b


def parejas_a(m):
    """One card face down, its pair face up."""
    a = '<g transform="rotate(-10 42 60)">' + R(20, 28, 44, 62, 7) + C(42, 59, 10) + "</g>"
    b = '<g transform="rotate(10 78 60)">' + R(56, 28, 44, 62, 7, KO) + "</g>"
    fills = '<g transform="rotate(10 78 60)">' + R(64, 46, 28, 10, 2) + R(64, 62, 28, 10, 2) + "</g>"
    return a + b, fills if not m.mini else '<g transform="rotate(10 78 60)">' + C(78, 59, 8) + "</g>"


def parejas_b(m):
    """Four cards, a pair turned over."""
    lines = R(18, 16, 38, 42, 6) + R(64, 62, 38, 42, 6)
    fills = R(64, 16, 38, 42, 6) + R(18, 62, 38, 42, 6)
    return lines + ("" if m.mini else C(37, 37, 7) + C(83, 83, 7)), fills


def lumbre_a(m):
    """A torch: its handle, its cup, the flame."""
    lines = P("M52,62 L56,104 H64 L68,62 Z") + L(46, 62, 74, 62)
    flame = P("M60,56 C44,46 50,30 58,16 C62,28 74,32 72,46 C70,54 66,56 60,56 Z")
    return lines + flame, "" if m.mini else C(60, 46, 4)


def lumbre_b(m):
    """A stone archway, the light inside."""
    lines = P("M24,102 V54 A36,36 0 0 1 96,54 V102") + P("M40,102 V56 A20,20 0 0 1 80,56 V102") + L(14, 102, 106, 102)
    return lines, P("M46,100 V58 A14,14 0 0 1 74,58 V100 Z", 'opacity="0.55"')


def billar_a(m):
    """The 8 ball."""
    T = (f'<text x="60" y="71" font-family="Helvetica" font-weight="bold" font-size="28" text-anchor="middle">8</text>')
    return C(60, 60, 40) + C(60, 61, 17), T


def billar_b(m):
    """The balls racked in the triangle."""
    lines = poly([(60, 16), (104, 96), (16, 96)])
    fills = ""
    r = 9
    for row in range(3 if not m.mini else 2):
        for i in range(row + 1):
            fills += C(60 + (i - row / 2) * 20, 50 + row * 17, r)
    return lines, fills


def corsario_a(m):
    """The ship under sail, the waves."""
    lines = P("M18,72 H102 L92,88 H28 Z") + L(58, 72, 58, 16) + P("M62,22 L62,64 L92,64 Z") + P("M54,28 L54,64 L30,64 Z")
    if not m.mini:
        lines += P("M14,100 Q24,94 34,100 T54,100 T74,100 T94,100 T106,100")
    return lines, poly([(58, 16), (44, 21), (58, 26)])


def corsario_b(m):
    """A ship's wheel."""
    lines = C(60, 60, 28) + C(60, 60, 8)
    for i in range(8):
        a = math.radians(i * 45)
        lines += L(60 + 8 * math.cos(a), 60 + 8 * math.sin(a), 60 + 42 * math.cos(a), 60 + 42 * math.sin(a))
    return lines, ""


VARIANTS["demo.memotest"] = {"a": parejas_a, "b": parejas_b}
VARIANTS["demo.lumbre"] = {"a": lumbre_a, "b": lumbre_b}
VARIANTS["demo.billar"] = {"a": billar_a, "b": billar_b}
VARIANTS["demo.piratas"] = {"a": corsario_a, "b": corsario_b}
PAIRS.update({"demo.memotest": ("#FFB0C4", "#9B4DFF"), "demo.lumbre": ("#FFE07A", "#FF5A1A"),
              "demo.billar": ("#B6FF6A", "#22A85A"), "demo.piratas": ("#9ED8FF", "#F0A050")})
ART["demo.memotest"] = parejas_b
ART["demo.lumbre"] = lumbre_a
ART["demo.billar"] = billar_a
ART["demo.piratas"] = corsario_a


def ruedas_a(m):
    """Two wheels that cross, their beads."""
    lines = C(46, 50, 28) + C(76, 72, 28) + C(46, 50, 7) + C(76, 72, 7)
    fills = ""
    n = 8 if not m.mini else 5
    for k, (cx, cy) in enumerate(((46, 50), (76, 72))):
        for i in range(n):
            a = 2 * math.pi * i / n + k * 0.3
            fills += C(cx + 28 * math.cos(a), cy + 28 * math.sin(a), 4.5 if not m.mini else 6)
    return lines, fills


def gecko_a(m):
    """A gecko, running."""
    body = P("M58,18 C68,20 70,34 64,46 C60,58 62,70 58,80 C54,92 66,102 80,100")
    legs = P("M62,38 L80,28 M60,40 L42,30 M60,66 L78,74 M58,66 L40,76")
    lines = body + legs
    return lines, C(58, 20, 8) + ("" if m.mini else C(55, 18, 2.2, 'fill="#16181E"'))


def cauce_a(m):
    """A block with its carved groove and the steel ball."""
    lines = R(16, 16, 88, 88, 12) + P("M16,48 H40 C60,48 70,54 70,74 V104")
    return lines, C(46, 48, 8) + ("" if m.mini else C(70, 92, 5))


def puentes_a(m):
    """A truss bridge over a gorge."""
    lines = L(10, 70, 110, 70) + P("M10,70 V102 M110,70 V102")
    xs = [16, 36, 56, 76, 96]
    tr = ""
    for i in range(len(xs) - 1):
        a, b = xs[i], xs[i + 1]
        tr += f"M{a},70 L{(a + b) / 2},46 L{b},70 "
    lines += P(tr + "M26,46 H86")
    return lines, R(40, 56, 22, 12, 3) + ("" if m.mini else C(46, 70, 3) + C(58, 70, 3))


ART.update({"demo.ruedas": ruedas_a, "demo.gecko": gecko_a, "demo.cauce": cauce_a, "demo.puentes": puentes_a})
PAIRS.update({"demo.ruedas": ("#FFD9A8", "#C8742E"), "demo.gecko": ("#FFE36A", "#4CC83A"),
              "demo.cauce": ("#FFE0B0", "#C98B4E"), "demo.puentes": ("#FFC870", "#3F8FE0")})


def golfito_a(m):
    """A windmill on the green (its tower in front of its sails), the ball."""
    blades = ""
    for a in (30, 120):
        r = math.radians(a)
        blades += L(60 - 30 * math.cos(r), 40 - 30 * math.sin(r), 60 + 30 * math.cos(r), 40 + 30 * math.sin(r))
    tower = P("M48,90 L52,52 L60,44 L68,52 L72,90 Z", KO)
    lines = blades + tower + L(12, 90, 108, 90)
    fills = C(60, 40, 5) + C(28, 83, 6 if not m.mini else 7)
    if not m.mini:
        lines += P("M56,90 V78 A4,4 0 0 1 64,78 V90")
    return lines, fills


ART["demo.golfito"] = golfito_a
PAIRS["demo.golfito"] = ("#9EF0FF", "#FF4D9A")


def golfito_b(m):
    """The app's own icon in line: an oval green, the hole, the flag on its
    pole, the white ball."""
    lines = '<ellipse cx="60" cy="78" rx="42" ry="22"/>' + L(66, 76, 66, 22)
    fills = poly([(66, 22), (92, 30), (66, 40)]) + '<ellipse cx="66" cy="78" rx="8" ry="4"/>' + C(38, 80, 8)
    return lines, fills


VARIANTS["demo.golfito"] = {"a": golfito_a, "b": golfito_b}

ART["demo.golfito"] = golfito_b          # the user's choice: like the app's own icon
PAIRS["demo.golfito"] = ("#9EF0FF", "#2FD58C")


def adb_a(m):
    """A phone with a console, its cable."""
    lines = R(32, 14, 44, 80, 9) + P("M40,36 L48,42 L40,48") + L(52, 50, 62, 50) + P("M54,94 V104 Q54,110 62,110 H90")
    return lines, "" if m.mini else C(54, 86, 3)


def adb_b(m):
    """A tablet and a phone side by side."""
    lines = R(14, 28, 62, 46, 7) + R(80, 34, 26, 48, 6) + P("M44,74 V92 H92 V82")
    return lines, "" if m.mini else C(93, 76, 2.5)


def analizador_a(m):
    """A USB plug under a magnifying glass."""
    lines = R(26, 50, 26, 34, 5) + R(29, 30, 20, 20, 2) + L(39, 84, 39, 104)
    lines += C(76, 44, 18, KO) + L(89, 57, 102, 70)
    return lines, "" if m.mini else R(32, 36, 5, 5, 1) + R(41, 36, 5, 5, 1)


def analizador_b(m):
    """A screen with the signal, the plug below."""
    lines = R(14, 18, 92, 50, 8) + P("M22,52 H34 V34 H50 V52 H66 V34 H82 V52 H98")
    lines += R(48, 78, 24, 22, 4) + L(60, 68, 60, 78)
    return lines, ""


def mqttx_a(m):
    """A central hub, the things around it."""
    sats = [(90, 30), (28, 30), (90, 90), (30, 90)] if not m.mini else [(90, 30), (28, 30), (60, 98)]
    lines = "".join(L(60, 60, x, y) for x, y in sats) + C(60, 60, 14, KO)
    return lines, "".join(C(x, y, 8) for x, y in sats) + C(60, 60, 5)


def mqttx_b(m):
    """A broker box, arrows in and out."""
    lines = R(42, 30, 36, 60, 8) + P("M14,46 H34 M28,40 L34,46 L28,52") + P("M86,74 H106 M100,68 L106,74 L100,80")
    return lines, C(54, 42, 3.5) + C(66, 42, 3.5)


VARIANTS["aos.adb"] = {"a": adb_a, "b": adb_b}
VARIANTS["aos.analizador_usb"] = {"a": analizador_a, "b": analizador_b}
VARIANTS["aos.mqttx"] = {"a": mqttx_a, "b": mqttx_b}
PAIRS.update({"aos.adb": ("#B6FFB0", "#5A6CFF"), "aos.analizador_usb": ("#9ED8FF", "#3A6FD8"),
              "aos.mqttx": ("#E0D0FF", "#8B5CF6")})

ART.update({"aos.adb": adb_a, "aos.analizador_usb": analizador_a, "aos.mqttx": mqttx_a})


def _jeep_line(m, dx=0, dy=0):
    body = P(f"M{14 + dx},{82 + dy} V{70 + dy} L{24 + dx},{66 + dy} L{34 + dx},{52 + dy} H{62 + dx} L{70 + dx},{66 + dy} "
             f"H{102 + dx} V{82 + dy} Z")
    turret = P(f"M{70 + dx},{60 + dy} L{96 + dx},{48 + dy}")
    wheels = C(32 + dx, 84 + dy, 9, KO) + C(84 + dx, 84 + dy, 9, KO)
    return body + turret + wheels


def rover_a(m):
    """The off-roader with its turret, a ringed planet."""
    lines = C(84, 30, 11) + '<ellipse cx="84" cy="30" rx="22" ry="6" transform="rotate(-14 84 30)"/>'
    return lines + _jeep_line(m, 0, 6), "" if m.mini else C(97, 54, 3)


def rover_b(m):
    """The off-roader firing at a saucer."""
    lines = '<ellipse cx="78" cy="30" rx="24" ry="8"/>' + P("M66,26 A12,10 0 0 1 90,26") + _jeep_line(m, -6, 10)
    lines += L(92, 56, 80, 40)
    return lines, ""


VARIANTS["demo.rover"] = {"a": rover_a, "b": rover_b}
PAIRS["demo.rover"] = ("#FFC870", "#9B6BFF")

ART["demo.rover"] = rover_a


def _spark(x, y, r):
    pts = []
    for i in range(8):
        rr = r if i % 2 == 0 else r * 0.3
        a = math.radians(-90 + i * 45)
        pts.append((x + rr * math.cos(a), y + rr * math.sin(a)))
    return poly(pts)


def charla_a(m):
    """A speech bubble with sparkles."""
    lines = _bubble(14, 22, 106, 86)
    fills = _spark(56, 54, 18 if not m.mini else 21)
    if not m.mini:
        fills += _spark(80, 40, 8)
    return lines, fills


def charla_b(m):
    """A bubble, a microphone in front."""
    lines = _bubble(40, 14, 108, 66, tail_left=False) + R(14, 48, 22, 34, 11, KO) + P("M10,70 Q10,92 25,92 Q40,92 40,70")
    lines += L(25, 92, 25, 104) + L(16, 104, 34, 104)
    return lines, _spark(74, 40, 12 if not m.mini else 15)


VARIANTS["aos.charla"] = {"a": charla_a, "b": charla_b}
PAIRS["aos.charla"] = ("#D8C8FF", "#7D5BF6")

ART["aos.charla"] = charla_a
