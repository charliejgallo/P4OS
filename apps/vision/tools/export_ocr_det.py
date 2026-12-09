#!/usr/bin/env python3
"""Vision: PP-OCRv6's text detector exported for the P4 at the camera's size.

Espressif's pp_ocr_v6_det_s8.espdl takes 736 x 736: the camera's 640 x 480
is enlarged 1.15 times and a quarter of the input is padding, and its
activations want 12.4 MB of PSRAM in one block, which the board does not
have under Vision (docs/MEMORY.md). This makes the same model, PaddlePaddle's
PP-OCRv6_tiny_det (Apache-2.0, the ONNX on Hugging Face), take 640 x 480:
the activations go with the pixels.

    python export_ocr_det.py OUT.espdl [--w 640 --h 480] [--calib N]

It wants Python 3.11 or 3.12 with torch, esp-ppq 1.3.15 (the esp-dl 3.3.15
the engine vendors), onnx, onnxruntime, huggingface_hub and Pillow; the
packages are not the repo's: a venv of its own (docs/plan/IA-LOCAL.md).

The calibration pictures are drawn here, not downloaded: lines of text in
the Mac's fonts, at many sizes and colours, on paper, gradients, noise and
cluttered backgrounds, slightly turned, blurred and JPEG'd as a webcam does,
plus pictures with no text. They only set the activations' ranges; the
quality is checked apart, against Espressif's model (docs/plan/IA-LOCAL.md).

The input is normalised as the engine does (ve_engine.cpp, esp-dl's
pp_ocr_v6.cpp): BGR, ImageNet's mean and std, letterboxed at the top left.
"""
import argparse, glob, io, os, random, sys

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

MEAN = np.array([123.675, 116.28, 103.53], np.float32)     # applied to B, G, R (PaddleOCR reads BGR)
STD = np.array([58.395, 57.12, 57.375], np.float32)
REPO_ID = 'PaddlePaddle/PP-OCRv6_tiny_det_onnx'

WORDS = ('el la de que y en un una los las por con para como pero sus mas este esta todo hay sin sobre '
         'entre cuando muy hasta desde donde quien porque cada mismo otro tiempo casa calle precio salida '
         'entrada abierto cerrado oferta lunes martes sabado domingo farmacia panaderia kiosco ferreteria '
         'the and for you with this that from have open closed exit sale price street coffee menu today '
         'Buenos Aires Rosario Cordoba ESP32 P4OS 2026 15:30 $ 1.250,00 Av. Corrientes 1234 Tel. 011-4555-0000 '
         'www.ejemplo.com.ar info@correo.com IVA 21% No pasar Peligro Silencio Bienvenidos Precio final').split()


def fonts():
    found = []
    for d in ('/System/Library/Fonts/Supplemental', '/System/Library/Fonts', '/Library/Fonts'):
        found += glob.glob(os.path.join(d, '*.ttf')) + glob.glob(os.path.join(d, '*.otf'))
    keep = [f for f in found if not any(k in os.path.basename(f) for k in
            ('Emoji', 'Symbol', 'Webdings', 'Wingdings', 'Bodoni Ornaments', 'Zapfino', 'LastResort', 'Apple Braille'))]
    if not keep:
        sys.exit('no fonts found')
    return sorted(keep)


def background(rnd, w, h):
    kind = rnd.random()
    if kind < 0.3:                                   # paper
        c = rnd.randint(170, 255)
        a = np.full((h, w, 3), c, np.float32) + np.array([rnd.uniform(-15, 15) for _ in range(3)], np.float32)
    elif kind < 0.55:                                # gradient
        c0, c1 = np.array([rnd.randint(0, 255) for _ in range(3)]), np.array([rnd.randint(0, 255) for _ in range(3)])
        t = np.linspace(0, 1, w if rnd.random() < .5 else h)[:, None]
        g = c0 * (1 - t) + c1 * t
        a = np.broadcast_to(g[None, :, :] if len(g) == w else g[:, None, :], (h, w, 3)).astype(np.float32)
    elif kind < 0.8:                                 # clutter: rectangles and ellipses
        im = Image.new('RGB', (w, h), tuple(rnd.randint(0, 255) for _ in range(3)))
        d = ImageDraw.Draw(im)
        for _ in range(rnd.randint(5, 40)):
            x0, y0 = rnd.randint(-50, w), rnd.randint(-50, h)
            x1, y1 = x0 + rnd.randint(10, 300), y0 + rnd.randint(10, 300)
            (d.rectangle if rnd.random() < .5 else d.ellipse)((x0, y0, x1, y1), fill=tuple(rnd.randint(0, 255) for _ in range(3)))
        a = np.asarray(im, np.float32)
    else:                                            # noise
        a = np.random.default_rng(rnd.randint(0, 1 << 30)).uniform(0, 255, (h, w, 3)).astype(np.float32)
        a = np.asarray(Image.fromarray(a.astype(np.uint8)).filter(ImageFilter.GaussianBlur(rnd.uniform(1, 6))), np.float32)
    return Image.fromarray(np.clip(a, 0, 255).astype(np.uint8))


def draw_text(rnd, im, font_files, lines):
    w, h = im.size
    d = ImageDraw.Draw(im)
    mean = np.asarray(im).mean()
    y = rnd.randint(0, h // 4)
    for _ in range(lines):
        size = int(np.exp(rnd.uniform(np.log(9), np.log(90))))
        try:
            font = ImageFont.truetype(rnd.choice(font_files), size)
        except OSError:
            continue
        text = ' '.join(rnd.choice(WORDS) for _ in range(rnd.randint(1, 8)))
        if rnd.random() < .2:
            text = text.upper()
        dark = mean > 128 if rnd.random() < .85 else mean <= 128
        col = tuple(rnd.randint(0, 80) for _ in range(3)) if dark else tuple(rnd.randint(175, 255) for _ in range(3))
        x = rnd.randint(-20, max(0, w // 2))
        d.text((x, y), text, font=font, fill=col)
        y += int(size * rnd.uniform(1.1, 2.2))
        if y > h:
            break


def picture(rnd, font_files, w, h):
    im = background(rnd, w, h)
    if rnd.random() < 0.9:
        draw_text(rnd, im, font_files, rnd.randint(1, 14))
    if rnd.random() < 0.7:
        im = im.rotate(rnd.uniform(-6, 6), resample=Image.BILINEAR, expand=False, fillcolor=(114, 114, 114))
    if rnd.random() < 0.6:
        im = im.filter(ImageFilter.GaussianBlur(rnd.uniform(0.3, 1.4)))
    a = np.asarray(im, np.float32) * rnd.uniform(0.6, 1.25) + rnd.uniform(-30, 30)
    im = Image.fromarray(np.clip(a, 0, 255).astype(np.uint8))
    buf = io.BytesIO()                               # the webcam sends MJPEG
    im.save(buf, 'JPEG', quality=rnd.randint(40, 90))
    return Image.open(buf).convert('RGB')


def prepare_onnx(src, dst, w, h):
    """The float model as esp-dl wants it: a fixed input, and GELU as one
    node. PaddlePaddle's export writes it out as x * (1 + erf(x / sqrt 2)),
    Div - Erf - Add - Mul, with GELU's 0.5 folded into the next convolution:
    twice GELU. esp-dl has no Erf, and esp-ppq fuses only the textbook
    pattern and only when asked (GraphFormatter.fuse_gelu), so it is done
    here: a Gelu, and the 2 folded into the next convolution's weights, as
    Espressif's own .espdl has it (13 Gelu, no Mul for them)."""
    import numpy as np
    import onnx
    from onnx import helper, numpy_helper
    m = onnx.load(src)
    g = m.graph
    d = g.input[0].type.tensor_type.shape.dim
    for i, v in enumerate((1, 3, h, w)):
        d[i].ClearField('dim_param')
        d[i].dim_value = v
    consts = {t.name: numpy_helper.to_array(t) for t in g.initializer}
    for n in g.node:
        if n.op_type == 'Constant':
            consts[n.output[0]] = numpy_helper.to_array(n.attribute[0].t)
    users = {}
    for n in g.node:
        for i in n.input:
            users.setdefault(i, []).append(n)
    two = 'p4os_gelu_two'
    g.initializer.append(numpy_helper.from_array(np.array(2.0, np.float32), two))
    inits = {t.name: t for t in g.initializer}
    drop, rep, folded = set(), {}, 0
    for k, erf in enumerate([n for n in g.node if n.op_type == 'Erf']):
        div = next(n for n in g.node if erf.input[0] in n.output)
        plus = users[erf.output[0]][0]
        mul = users[plus.output[0]][0]
        x = div.input[0]
        assert (div.op_type, plus.op_type, mul.op_type) == ('Div', 'Add', 'Mul'), erf.name
        assert abs(float(consts[div.input[1]]) - 2 ** .5) < 1e-5 and abs(float(consts[plus.input[1]]) - 1) < 1e-6
        assert x in mul.input and len(users[erf.output[0]]) == 1 and len(users[plus.output[0]]) == 1
        drop |= {id(div), id(erf), id(plus)}
        # the 2 goes into the convolution that follows, when only it reads
        # the result and only it uses its weights: one Mul less a block
        nxt = users.get(mul.output[0], [])
        if len(nxt) == 1 and nxt[0].op_type == 'Conv' and nxt[0].input[0] == mul.output[0] \
                and len(users[nxt[0].input[1]]) == 1 and nxt[0].input[1] in inits:
            t = inits[nxt[0].input[1]]
            t.CopyFrom(numpy_helper.from_array(numpy_helper.to_array(t) * np.float32(2), t.name))
            rep[id(mul)] = [helper.make_node('Gelu', [x], [mul.output[0]], name='p4os_Gelu_%d' % k)]
            folded += 1
            continue
        mid = 'p4os_gelu_%d' % k
        rep[id(mul)] = [helper.make_node('Gelu', [x], [mid], name='p4os_Gelu_%d' % k),
                        helper.make_node('Mul', [mid, two], [mul.output[0]], name='p4os_Gelu2_%d' % k)]
    nodes = []
    for n in g.node:
        if id(n) in rep:
            nodes += rep[id(n)]
        elif id(n) not in drop:
            nodes.append(n)
    del g.node[:]
    g.node.extend(nodes)
    # The opset stays 14: Gelu is ONNX's from 20, but 18 changed ReduceMean
    # (axes an input), and esp-ppq reads the node by its type anyway; the
    # simplifier skips the model ("No Op registered for Gelu"), which is fine.
    onnx.save(m, dst)
    print('GELU fused: %d, its 2 folded into the next convolution in %d' % (len(rep), folded))


def to_input(im, w, h):
    """The engine's preprocessing: letterbox at the top left (grey 114 is
    what the box is cleared to; with a 640 x 480 frame there is none), BGR,
    ImageNet's normalisation, NCHW."""
    s = min(w / im.width, h / im.height)
    rw, rh = max(1, round(im.width * s)), max(1, round(im.height * s))
    canvas = Image.new('RGB', (w, h), (114, 114, 114))
    canvas.paste(im.resize((rw, rh), Image.BILINEAR), (0, 0))
    a = np.asarray(canvas, np.float32)[:, :, ::-1]   # RGB -> BGR
    a = (a - MEAN) / STD
    return a.transpose(2, 0, 1).copy()


def main():
    # esp-ppq's exporter walks dicts keyed by strings: with Python's hash
    # randomised the .espdl comes out in another order every run. Fixed, the
    # same file every time (mkpack.py checks its SHA-256).
    if os.environ.get('PYTHONHASHSEED') != '0':
        os.environ['PYTHONHASHSEED'] = '0'
        os.execv(sys.executable, [sys.executable] + sys.argv)
    ap = argparse.ArgumentParser()
    ap.add_argument('out')
    ap.add_argument('--w', type=int, default=640)
    ap.add_argument('--h', type=int, default=480)
    ap.add_argument('--calib', type=int, default=256, help='calibration pictures')
    ap.add_argument('--seed', type=int, default=4)
    ap.add_argument('--onnx', help='the float model; downloaded from %s when not given' % REPO_ID)
    ap.add_argument('--save-calib', help='a folder to keep the calibration pictures in, to look at them')
    ap.add_argument('--no-report', action='store_true', help="skip esp-ppq's error report (minutes)")
    a = ap.parse_args()

    import torch
    from esp_ppq.api import espdl_quantize_onnx

    src = a.onnx
    if not src:
        from huggingface_hub import hf_hub_download
        src = hf_hub_download(REPO_ID, 'inference.onnx')
    fixed = os.path.splitext(a.out)[0] + '_float.onnx'
    prepare_onnx(src, fixed, a.w, a.h)
    src = fixed
    rnd = random.Random(a.seed)
    ff = fonts()
    data = []
    for i in range(a.calib):
        im = picture(rnd, ff, a.w, a.h)
        if a.save_calib:
            os.makedirs(a.save_calib, exist_ok=True)
            im.save(os.path.join(a.save_calib, '%03d.jpg' % i))
        data.append(torch.from_numpy(to_input(im, a.w, a.h)))
    print('%d calibration pictures, %d fonts' % (len(data), len(ff)))
    loader = torch.utils.data.DataLoader(data, batch_size=1, shuffle=False)
    espdl_quantize_onnx(
        onnx_import_file=src,
        espdl_export_file=a.out,
        calib_dataloader=loader,
        calib_steps=len(data),
        input_shape=[1, 3, a.h, a.w],
        target='esp32p4',
        num_of_bits=8,
        collate_fn=lambda x: x.to('cpu'),
        device='cpu',
        error_report=not a.no_report,
        skip_export=False,
        export_test_values=False,
        verbose=0,
    )
    print('wrote', a.out, os.path.getsize(a.out), 'bytes')


if __name__ == '__main__':
    main()
