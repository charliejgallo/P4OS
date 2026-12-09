#!/usr/bin/env python3
"""Vision: two text detectors side by side, on the engine the simulator runs
(ve_check.sh --detect text), with the same recogniser.

    python3 ocr_det_compare.py DIR det_a.espdl det_b.espdl rec.espdl [extra.jpg ...]

It draws pages of known text as the webcam would see them (640 x 480, a
sheet a little turned, blurred and JPEG'd, letters from 11 to 40 pixels
high), with a seed of its own: none of export_ocr_det.py's calibration
pictures. Extra pictures are fitted into 640 x 480 and read without a
truth. For each page and detector: the lines found, and how much of the
truth was read (difflib's ratio of each true line against the best line
read, averaged).
"""
import difflib, glob, io, os, random, subprocess, sys

from PIL import Image, ImageDraw, ImageFilter, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
LINES = [
    'Farmacia de turno', 'Abierto de 9 a 21 hs', 'Precio final $ 12.500', 'Av. Corrientes 1234',
    'Tel. 011 4555 0000', 'No estacionar', 'Salida de emergencia', 'Ofertas de la semana',
    'Kiosco Las Flores', 'Cerrado por vacaciones', 'Lunes a viernes', 'Bienvenidos', 'Ferreteria Central',
    'Pan casero y facturas', 'Cafe con leche', 'Entrada por la otra puerta', 'Prohibido fumar',
    'Hecho en Argentina', 'Peso neto 500 g', 'Vence 12/2027', 'Open from 8 am', 'Push to open', 'Fresh bread',
    'ESP32-P4 board', 'Temperatura 23 C', 'Mantener refrigerado', 'Silencio por favor', 'Precio por kilo',
]


def fonts():
    found = []
    for d in ('/System/Library/Fonts/Supplemental', '/Library/Fonts'):
        found += glob.glob(os.path.join(d, '*.ttf'))
    keep = [f for f in found if any(k in os.path.basename(f) for k in
            ('Arial', 'Verdana', 'Georgia', 'Times', 'Tahoma', 'Trebuchet', 'Courier'))]
    return sorted(keep)


def page(rnd, ff):
    w, h = 640, 480
    paper = tuple(rnd.randint(200, 255) for _ in range(3))
    sheet = Image.new('RGB', (w, h), paper)
    d = ImageDraw.Draw(sheet)
    truth, y = [], rnd.randint(10, 40)
    while True:
        size = rnd.choice((11, 13, 15, 18, 22, 26, 32, 40))
        font = ImageFont.truetype(rnd.choice(ff), size)
        text = rnd.choice(LINES)
        if y + size * 1.4 > h - 10:
            break
        col = tuple(rnd.randint(0, 70) for _ in range(3))
        d.text((rnd.randint(10, 60), y), text, font=font, fill=col)
        truth.append(text)
        y += int(size * rnd.uniform(1.5, 2.4))
    # the camera: the sheet on a darker table, turned a little, blurred, MJPEG
    table = Image.new('RGB', (w, h), tuple(rnd.randint(40, 120) for _ in range(3)))
    s = rnd.uniform(0.85, 1.0)
    sheet = sheet.resize((int(w * s), int(h * s)), Image.BILINEAR).rotate(rnd.uniform(-4, 4), Image.BILINEAR,
                                                                         expand=True, fillcolor=table.getpixel((0, 0)))
    table.paste(sheet, ((w - sheet.width) // 2, (h - sheet.height) // 2))
    im = table.filter(ImageFilter.GaussianBlur(rnd.uniform(0.3, 0.9)))
    buf = io.BytesIO()
    im.save(buf, 'JPEG', quality=rnd.randint(60, 85))
    return Image.open(buf).convert('RGB'), truth


def fit(im):
    s = min(640 / im.width, 480 / im.height)
    out = Image.new('RGB', (640, 480), (0, 0, 0))
    r = im.resize((round(im.width * s), round(im.height * s)), Image.BILINEAR)
    out.paste(r, ((640 - r.width) // 2, (480 - r.height) // 2))
    return out


def run(ppm, det, rec):
    out = subprocess.run([os.path.join(HERE, 've_check.sh'), '--detect', 'text', ppm, ppm + '.out.ppm', det, rec],
                         capture_output=True, text=True)
    texts = [l.strip()[1:-1] for l in out.stdout.splitlines() if l.strip().startswith('"')]
    first = out.stdout.splitlines()[0] if out.stdout else out.stderr.strip()[:120]
    return texts, first


def score(truth, texts):
    if not truth:
        return None
    return sum(max((difflib.SequenceMatcher(None, t.lower(), x.lower()).ratio() for x in texts), default=0)
               for t in truth) / len(truth)


def main():
    if len(sys.argv) < 5:
        sys.exit(__doc__)
    out, det_a, det_b, rec = sys.argv[1:5]
    os.makedirs(out, exist_ok=True)
    rnd = random.Random(2026)
    ff = fonts()
    cases = []
    for i in range(20):
        im, truth = page(rnd, ff)
        cases.append(('page%02d' % i, im, truth))
    for p in sys.argv[5:]:
        cases.append((os.path.splitext(os.path.basename(p))[0], fit(Image.open(p).convert('RGB')), []))
    tot = {det_a: [], det_b: []}
    for name, im, truth in cases:
        ppm = os.path.join(out, name + '.ppm')
        im.save(ppm)
        row = [name.ljust(12), ('%2d lines' % len(truth)) if truth else '  --    ']
        for det in (det_a, det_b):
            texts, first = run(ppm, det, rec)
            sc = score(truth, texts)
            if sc is not None:
                tot[det].append(sc)
            row.append('%2d read %s' % (len(texts), '%5.1f%%' % (100 * sc) if sc is not None else '  -   '))
            with open(ppm + '.' + os.path.basename(det) + '.txt', 'w') as f:
                f.write(first + '\n' + '\n'.join(texts) + '\n')
        print('  '.join(row), flush=True)
    for det in (det_a, det_b):
        v = tot[det]
        print('%-40s %5.1f%% of the true lines read, over %d pages' % (os.path.basename(det), 100 * sum(v) / len(v), len(v)))


if __name__ == '__main__':
    main()
