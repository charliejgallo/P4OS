"""A still of the game, composed in Python with the engine's light model.

It is the style sample: a crypt hall lit by its torches and candles and by
the hero's own light, with the fog of war, the mist and the HUD, at the
canvas's 360 x 640 shown x2 (720 x 1280). The engine (main/mz_render.c)
does the same steps per frame:

1. the level's albedo: tiles, wall faces and tops, props, contact shadows;
2. a light map from every light, stopped by walls, at a quarter of the
   resolution, smoothed up; the theme's dim ambient under it;
3. figures in depth order, lit by the same map;
4. halos round every flame, mist, and the fog of war on top.
"""
import math
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFont

import px
import tiles
import props
import heroes
import monsters
import rig

T = 32
MAP = [
    "############",
    "##T#A#WA#T##",
    "#..........#",
    "#.C..b...C.#",
    "#..........#",
    "#c..P..P..u#",
    "#..........#",
    "#..b...$...#",
    "#####D######",
    "#####.######",
    "##T##.##A###",
    "#..........#",
    "#.u......b.#",
    "#....>.....#",
    "#..........#",
    "############",
]
GW, GH = len(MAP[0]), len(MAP)
CW, CH = 360, 640
OX, OY = -12, 40          # the map's corner on the canvas

AMBIENT = np.array([0.045, 0.05, 0.09])
SEEN_TINT = np.array([0.20, 0.24, 0.40])


def wall(x, y):
    if 0 <= x < GW and 0 <= y < GH:
        return MAP[y][x] in '#TAWD'
    return True


def solid(x, y):
    if 0 <= x < GW and 0 <= y < GH:
        return MAP[y][x] in '#TAW'
    return True


def paste(dst, img, x, y, alpha=1.0):
    h, w = img.shape[:2]
    x0, y0 = max(0, x), max(0, y)
    x1, y1 = min(dst.shape[1], x + w), min(dst.shape[0], y + h)
    if x0 >= x1 or y0 >= y1:
        return
    src = img[y0 - y:y1 - y, x0 - x:x1 - x].astype(float)
    a = src[..., 3:4] / 255 * alpha
    dst[y0:y1, x0:x1, :3] = dst[y0:y1, x0:x1, :3] * (1 - a) + src[..., :3] * a


def los(x0, y0, x1, y1):
    """Walls stop light and sight; the target cell itself may be a wall."""
    dx, dy = x1 - x0, y1 - y0
    n = max(abs(dx), abs(dy)) * 2
    if n == 0:
        return True
    for i in range(1, n):
        x = x0 + dx * i / n
        y = y0 + dy * i / n
        cx, cy = int(round(x)), int(round(y))
        if (cx, cy) == (x1, y1):
            return True
        if solid(cx, cy) or (MAP[cy][cx] == 'D' and (cx, cy) != (x0, y0)):
            return False
    return True


def main(out_path, hero='witch', frame=2, ret=False):
    W = GW * T
    Hh = GH * T
    alb = np.zeros((Hh, W, 3))
    # floors under everything that is not a wall
    floors = [tiles.floor_tile(tiles.CRYPT, v) for v in range(6)]
    faces = [tiles.wall_face(tiles.CRYPT, v) for v in range(4)]
    tops = {}
    for y in range(GH):
        for x in range(GW):
            c = MAP[y][x]
            v = int(px.hash2(x, y, 7) * 6)
            if not wall(x, y) or c == 'D':
                paste(alb, floors[v], x * T, y * T)
            if wall(x, y) and c != 'D':
                if not wall(x, y + 1):
                    paste(alb, faces[v % 4], x * T, y * T)
                else:
                    m = 0
                    if not wall(x, y - 1): m |= 1
                    if not wall(x + 1, y): m |= 2
                    if not wall(x - 1, y): m |= 8
                    if (x, y, m) not in tops:
                        tops[(x, y, m)] = tiles.wall_top(tiles.CRYPT, m, v)
                    paste(alb, tops[(x, y, m)], x * T, y * T)
    # contact shadow on the floor under wall faces and beside walls
    shade = np.ones((Hh, W))
    for y in range(GH):
        for x in range(GW):
            if wall(x, y):
                continue
            ys = np.arange(T)[:, None]
            xs = np.arange(T)[None, :]
            s = np.ones((T, T))
            if wall(x, y - 1):
                s *= 1 - 0.55 * np.clip(1 - ys / 10, 0, 1)
            if wall(x - 1, y):
                s *= 1 - 0.35 * np.clip(1 - xs / 7, 0, 1)
            if wall(x + 1, y):
                s *= 1 - 0.35 * np.clip(1 - (T - 1 - xs) / 7, 0, 1)
            shade[y * T:(y + 1) * T, x * T:(x + 1) * T] *= s
    alb *= shade[..., None]

    # props, with their lights
    lights = []   # (x, y, radius px, rgb, strength)
    for y in range(GH):
        for x in range(GW):
            c = MAP[y][x]
            if c == 'T':
                sp = props.torch(frame)
                paste(alb, sp.render(), x * T, y * T)
                lights.append(((x + 0.5) * T, y * T + 12, 135, (255, 140, 60), 1.5, (x, y + 1)))
            elif c == 'A':
                paste(alb, props.skull_alcove().render(), x * T, y * T)
            elif c == 'W':
                paste(alb, props.cobweb(0), x * T, y * T)
            elif c == 'D':
                paste(alb, props.door(True).render(), x * T, y * T)
            elif c == 'c':
                paste(alb, props.candles(frame).render(), x * T, y * T)
                lights.append(((x + 0.5) * T, y * T + 18, 80, (255, 160, 80), 1.0, (x, y)))
            elif c == 'b':
                paste(alb, props.bones(x % 3).render(), x * T, y * T)
            elif c == '>':
                paste(alb, props.stairs_down().render(), x * T, y * T)
    # tall props and figures, in depth order (by their feet)
    figs = []
    for y in range(GH):
        for x in range(GW):
            c = MAP[y][x]
            if c == 'C':
                figs.append((y, props.coffin().render(), x * T, y * T - 8, 1.0))
            elif c == 'P':
                figs.append((y, props.pillar().render(), x * T, y * T - 32, 1.0))
            elif c == 'u':
                figs.append((y, props.urn(x % 2).render(), x * T, y * T, 1.0))
            elif c == '$':
                figs.append((y, props.chest().render(), x * T, y * T, 1.0))
    hx, hy = 5, 6
    hfn = heroes.CLASSES[hero]
    hs = hfn(rig.idle(frame))
    figs.append((hy + 0.1, hs.render(), hx * T + 16 - 25, hy * T + 32 - 53, 1.0))
    for gx, gy, r, col in hs.glow:
        lights.append((hx * T + 16 - 25 + gx * heroes.K, hy * T + 32 - 53 + gy * heroes.K,
                       150, col, 0.95, (hx, hy)))
    # the hero's own small light so a figure in the dark still reads
    lights.append(((hx + 0.5) * T, (hy + 0.3) * T, 70, (255, 220, 180), 0.5, (hx, hy)))
    sk = monsters.skeleton(rig.idle(frame % 4))
    ski = px.flip(sk.render())
    figs.append((4.1, ski, 8 * T + 16 - (56 - 25), 4 * T + 32 - 53, 1.0))
    rt = px.flip(monsters.rat(frame % 4, 'idle').render())
    figs.append((7.1, rt, 2 * T + 16 - (56 - 25), 7 * T + 32 - 53, 1.0))
    wr = monsters.wraith(2, 'idle')
    figs.append((12.1, px.flip(wr.render()), 7 * T + 16 - (56 - 25), 12 * T + 32 - 53, 0.7))
    lights.append(((7.5) * T - 6, 12 * T + 2, 60, (140, 230, 255), 0.7, (7, 12)))
    for x, y in ((8, 4), (2, 7), (hx, hy), (7, 12)):
        # a soft dark ellipse under every figure
        ys, xs = np.mgrid[0:T, 0:T]
        e = ((xs + 0.5 - 16) / 9) ** 2 + ((ys + 0.5 - 27) / 3.2) ** 2
        m = np.clip(1 - e, 0, 1) * 0.55
        alb[y * T:(y + 1) * T, x * T:(x + 1) * T] *= (1 - m)[..., None]
    figs.sort(key=lambda f: f[0])
    figl = np.zeros((Hh, W, 4))
    for _, img, x, y, a in figs:
        lay = np.zeros((Hh, W, 3))
        lay[:] = figl[..., :3]
        paste(lay, img, x, y, a)
        msk = np.zeros((Hh, W, 3))
        msk[..., 0] = figl[..., 3]
        one = img.copy(); one[..., :3] = 255
        paste(msk, one, x, y, a)
        figl[..., :3] = lay
        figl[..., 3] = msk[..., 0]

    # ---- light map at a quarter of the resolution ----------------------
    q = 4
    lw, lh = W // q, Hh // q
    lm = np.zeros((lh, lw, 3))
    ys, xs = np.mgrid[0:lh, 0:lw]
    X = (xs + 0.5) * q
    Y = (ys + 0.5) * q
    cellx = (X // T).astype(int)
    celly = (Y // T).astype(int)
    t_flick = frame * 0.9
    for (lx, ly, rad, col, st, cell) in lights:
        flick = 1.0 + 0.06 * math.sin(lx * 0.13 + t_flick * 9)
        d = np.sqrt((X - lx) ** 2 + ((Y - ly) * 1.0) ** 2)
        f = np.clip(1 - d / rad, 0, 1) ** 2.2 * st * flick
        # visibility per cell from the light's cell
        vis = np.zeros((GH, GW))
        for cy in range(GH):
            for cx in range(GW):
                if abs(cx - cell[0]) * T > rad + T or abs(cy - cell[1]) * T > rad + T:
                    continue
                vis[cy, cx] = 1.0 if los(cell[0], cell[1], cx, cy) else 0.0
        # smooth the visibility over cell borders: sample at the 4 nearest
        # cell centres, weighted
        fx = X / T - 0.5
        fy = Y / T - 0.5
        x0 = np.clip(np.floor(fx).astype(int), 0, GW - 1)
        y0 = np.clip(np.floor(fy).astype(int), 0, GH - 1)
        x1 = np.clip(x0 + 1, 0, GW - 1)
        y1 = np.clip(y0 + 1, 0, GH - 1)
        tx = np.clip(fx - np.floor(fx), 0, 1)
        ty = np.clip(fy - np.floor(fy), 0, 1)
        vv = (vis[y0, x0] * (1 - tx) + vis[y0, x1] * tx) * (1 - ty) + \
             (vis[y1, x0] * (1 - tx) + vis[y1, x1] * tx) * ty
        # a wall's face is lit if the cell in front of it is
        lm += (f * vv)[..., None] * (np.array(col) / 255)[None, None, :]
    lm += AMBIENT
    big = np.array(Image.fromarray((np.clip(lm, 0, 4) * 60).astype(np.uint8)).resize((W, Hh), Image.BILINEAR)) / 60.0
    lit = alb * big
    fa = (figl[..., 3:4] / 255)
    figlight = np.maximum(big, 0.30) * 0.85 + 0.12
    lit = lit * (1 - fa) + figl[..., :3] * figlight * fa
    # a soft knee so hot spots keep their colour instead of clipping white
    lit = 255 * (1 - np.exp(-lit / 255 * 1.35)) / (1 - math.exp(-1.35))

    # halos round flames: additive
    for (lx, ly, rad, col, st, cell) in lights:
        r = rad * 0.22
        d = np.sqrt((np.arange(W)[None, :] - lx) ** 2 + (np.arange(Hh)[:, None] - ly) ** 2)
        g = np.clip(1 - d / r, 0, 1) ** 2 * 70 * st
        lit += g[..., None] * (np.array(col) / 255)[None, None, :]

    # ---- the fog of war ----------------------------------------------
    vis = np.zeros((GH, GW))
    seen = np.zeros((GH, GW))
    for cy in range(GH):
        for cx in range(GW):
            if los(hx, hy, cx, cy) and math.hypot(cx - hx, cy - hy) < 9:
                vis[cy, cx] = 1
            if cy >= 8 and cy <= 14:
                seen[cy, cx] = 1          # the lower room was explored before
    # walls on the edge of what is seen count as seen
    v2 = vis.copy()
    for cy in range(GH):
        for cx in range(GW):
            if wall(cx, cy):
                for dx in (-1, 0, 1):
                    for dy in (-1, 0, 1):
                        if 0 <= cx + dx < GW and 0 <= cy + dy < GH and vis[cy + dy, cx + dx] and not wall(cx + dx, cy + dy):
                            v2[cy, cx] = 1
    vis = v2
    vb = np.array(Image.fromarray((vis * 255).astype(np.uint8)).resize((W, Hh), Image.BILINEAR)) / 255.0
    sb = np.array(Image.fromarray((np.maximum(seen, vis) * 255).astype(np.uint8)).resize((W, Hh), Image.BILINEAR)) / 255.0
    # remembered: the albedo, dim and blue, as a map drawn from memory
    lum = alb.mean(-1, keepdims=True)
    mem = lum * SEEN_TINT[None, None, :] * 1.0 + alb * 0.08
    out = lit * vb[..., None] + mem * (sb - vb).clip(0, 1)[..., None]

    # ---- mist: two layers of slow noise, brighter where there is light --
    n1 = px.vnoise(W, Hh, 40, 3)
    n2 = px.vnoise(W, Hh, 17, 9, ox=11)
    mist = np.clip((n1 * 0.7 + n2 * 0.3 - 0.5) * 1.6, 0, 1) * 0.6
    mist_col = np.array([120, 130, 160]) * 0.22 + big * 40
    out += (mist * vb)[..., None] * mist_col * 0.9

    out = np.clip(out, 0, 255).astype(np.uint8)
    canvas = np.zeros((CH, CW, 3), np.uint8)
    canvas[:] = (8, 7, 12)
    ys0, xs0 = max(0, OY), max(0, OX)
    sub = out[ys0 - OY:, xs0 - OX:]
    hgt = min(CH - ys0, sub.shape[0])
    wdt = min(CW - xs0, sub.shape[1])
    canvas[ys0:ys0 + hgt, xs0:xs0 + wdt] = sub[:hgt, :wdt]
    img = Image.fromarray(canvas).resize((CW * 2, CH * 2), Image.NEAREST)
    hud(img)
    if ret:
        return img
    img.save(out_path)


def font(size, bold=False):
    for f in ('/System/Library/Fonts/Supplemental/Arial Bold.ttf' if bold else
              '/System/Library/Fonts/Supplemental/Arial.ttf',
              '/System/Library/Fonts/Helvetica.ttc'):
        try:
            return ImageFont.truetype(f, size)
        except OSError:
            pass
    return ImageFont.load_default()


def panel(d, box, fill=(20, 16, 26, 230), edge=(150, 112, 60)):
    x0, y0, x1, y1 = box
    d.rectangle(box, fill=fill)
    d.rectangle((x0, y0, x1, y1), outline=(10, 8, 14), width=2)
    d.rectangle((x0 + 2, y0 + 2, x1 - 2, y1 - 2), outline=edge, width=2)
    d.rectangle((x0 + 4, y0 + 4, x1 - 4, y0 + 5), fill=(200, 160, 90))


def hud(img):
    """The HUD as the engine lays it out with LVGL over the canvas: here
    with the Mac's fonts standing in for the theme's."""
    d = ImageDraw.Draw(img, 'RGBA')
    W, H = img.size
    # top: life, light, depth
    d.rectangle((0, 0, W, 72), fill=(10, 8, 14, 235))
    d.line((0, 72, W, 72), fill=(120, 90, 50), width=2)
    # life bar
    d.rectangle((20, 18, 300, 42), fill=(40, 16, 22))
    d.rectangle((20, 18, 20 + int(280 * 0.72), 42), fill=(196, 48, 52))
    d.rectangle((20, 18, 20 + int(280 * 0.72), 24), fill=(236, 110, 96))
    d.rectangle((20, 18, 300, 42), outline=(10, 6, 10), width=2)
    d.text((28, 47), "18 / 25", font=font(20, True), fill=(236, 220, 200))
    # mana / ember bar
    d.rectangle((320, 18, 500, 42), fill=(24, 20, 40))
    d.rectangle((320, 18, 320 + int(180 * 0.55), 42), fill=(240, 150, 50))
    d.rectangle((320, 18, 320 + int(180 * 0.55), 24), fill=(255, 214, 130))
    d.rectangle((320, 18, 500, 42), outline=(10, 6, 10), width=2)
    d.text((326, 47), "Ember 6", font=font(20, True), fill=(255, 200, 120))
    d.text((W - 24, 16), "Crypt  2", font=font(26, True), fill=(220, 200, 170), anchor='ra')
    d.text((W - 24, 46), "37 gold", font=font(20, True), fill=(250, 210, 90), anchor='ra')
    # message log
    msgs = [("The skeleton rattles awake.", (210, 200, 190)),
            ("You hear something gnawing in the dark.", (170, 160, 160))]
    y = H - 230
    for t, c in msgs:
        d.text((24, y), t, font=font(22), fill=c, stroke_width=3, stroke_fill=(8, 6, 10))
        y += 30
    # bottom bar: two abilities, the quick potion, the bag, wait
    panel(d, (0, H - 160, W, H))
    labels = ["Firebolt", "Frost", "Potion", "Bag", "Wait"]
    cols = [(255, 130, 50), (120, 200, 255), (220, 60, 80), (200, 170, 110), (170, 170, 190)]
    bw = (W - 40) // 5
    for i, (lab, col) in enumerate(zip(labels, cols)):
        x0 = 20 + i * bw
        box = (x0 + 6, H - 140, x0 + bw - 6, H - 52)
        d.rectangle(box, fill=(30, 24, 38), outline=(90, 70, 50), width=2)
        cx, cy = (box[0] + box[2]) // 2, H - 108
        d.ellipse((cx - 22, cy - 22, cx + 22, cy + 22), fill=tuple(int(c * 0.35) for c in col),
                  outline=col, width=3)
        d.ellipse((cx - 8, cy - 8, cx + 8, cy + 8), fill=col)
        d.text((cx, H - 72), lab, font=font(18, True), fill=(220, 210, 200), anchor='ma')
    d.text((W // 2, H - 34), "", font=font(16), fill=(120, 110, 100), anchor='ma')


if __name__ == '__main__':
    main(sys.argv[1] if len(sys.argv) > 1 else '/tmp/mock.png',
         sys.argv[2] if len(sys.argv) > 2 else 'witch')
