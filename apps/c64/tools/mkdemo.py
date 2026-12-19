#!/usr/bin/env python3
"""
P4OS - Commodore 64: two little programs of the app's own, free to share
(Apache-2.0, like the app), to try the machine and to take its pictures
without anybody's copyright:

  laberinto.prg   BASIC: the famous one-line maze, in colour
  demo.prg        machine code: raster bars in the border, a bouncing
                  sprite, a few lines of text and a tune on the SID

and p4os-demo.d64, a disk with both, to try the drive (LOAD"$",8 lists it),
c128.prg, BASIC 7 for the C128 in 80 columns, demo.tap, the demo on tape
as the KERNAL saves it, to try the datasette, and p4os-1571.d71, a
double-sided disk for the C128's 1571: a boot sector, a program on each
side, a sequential file on the second and a big one across both.

    python3 apps/c64/tools/mkdemo.py <out dir>

The 6502 assembler is the few lines below: enough for these programs.
"""
import os
import struct
import sys

# ---------------------------------------------------------------------------
# A small 6502 assembler: one instruction or directive a line, labels
# ending in ':', expressions with + - < > and numbers in $hex or decimal.
# ---------------------------------------------------------------------------

OPS = {
    'adc': {'imm': 0x69, 'zp': 0x65, 'zpx': 0x75, 'abs': 0x6D, 'abx': 0x7D, 'aby': 0x79, 'izy': 0x71},
    'and': {'imm': 0x29, 'zp': 0x25, 'abs': 0x2D, 'abx': 0x3D, 'aby': 0x39, 'izy': 0x31},
    'asl': {'imp': 0x0A, 'zp': 0x06, 'abs': 0x0E},
    'bcc': {'rel': 0x90}, 'bcs': {'rel': 0xB0}, 'beq': {'rel': 0xF0}, 'bmi': {'rel': 0x30},
    'bne': {'rel': 0xD0}, 'bpl': {'rel': 0x10}, 'bvc': {'rel': 0x50}, 'bvs': {'rel': 0x70},
    'bit': {'zp': 0x24, 'abs': 0x2C},
    'clc': {'imp': 0x18}, 'cld': {'imp': 0xD8}, 'cli': {'imp': 0x58}, 'sec': {'imp': 0x38}, 'sei': {'imp': 0x78},
    'cmp': {'imm': 0xC9, 'zp': 0xC5, 'abs': 0xCD, 'abx': 0xDD, 'aby': 0xD9},
    'cpx': {'imm': 0xE0, 'zp': 0xE4, 'abs': 0xEC}, 'cpy': {'imm': 0xC0, 'zp': 0xC4, 'abs': 0xCC},
    'dec': {'zp': 0xC6, 'abs': 0xCE, 'abx': 0xDE}, 'inc': {'zp': 0xE6, 'abs': 0xEE, 'abx': 0xFE},
    'dex': {'imp': 0xCA}, 'dey': {'imp': 0x88}, 'inx': {'imp': 0xE8}, 'iny': {'imp': 0xC8},
    'eor': {'imm': 0x49, 'zp': 0x45, 'abs': 0x4D, 'abx': 0x5D},
    'jmp': {'abs': 0x4C}, 'jsr': {'abs': 0x20}, 'rts': {'imp': 0x60}, 'rti': {'imp': 0x40},
    'lda': {'imm': 0xA9, 'zp': 0xA5, 'zpx': 0xB5, 'abs': 0xAD, 'abx': 0xBD, 'aby': 0xB9, 'izy': 0xB1},
    'ldx': {'imm': 0xA2, 'zp': 0xA6, 'abs': 0xAE, 'aby': 0xBE},
    'ldy': {'imm': 0xA0, 'zp': 0xA4, 'abs': 0xAC, 'abx': 0xBC},
    'lsr': {'imp': 0x4A, 'zp': 0x46, 'abs': 0x4E}, 'rol': {'imp': 0x2A}, 'ror': {'imp': 0x6A},
    'nop': {'imp': 0xEA}, 'ora': {'imm': 0x09, 'zp': 0x05, 'abs': 0x0D, 'abx': 0x1D},
    'pha': {'imp': 0x48}, 'pla': {'imp': 0x68},
    'sbc': {'imm': 0xE9, 'zp': 0xE5, 'abs': 0xED},
    'sta': {'zp': 0x85, 'zpx': 0x95, 'abs': 0x8D, 'abx': 0x9D, 'aby': 0x99, 'izy': 0x91},
    'stx': {'zp': 0x86, 'abs': 0x8E}, 'sty': {'zp': 0x84, 'abs': 0x8C},
    'tax': {'imp': 0xAA}, 'tay': {'imp': 0xA8}, 'txa': {'imp': 0x8A}, 'tya': {'imp': 0x98},
}
SIZE = {'imp': 1, 'imm': 2, 'zp': 2, 'zpx': 2, 'izy': 2, 'rel': 2, 'abs': 3, 'abx': 3, 'aby': 3}


def value(expr, labels, pc):
    expr = expr.strip()
    if expr.startswith('<'):
        return value(expr[1:], labels, pc) & 0xFF
    if expr.startswith('>'):
        return (value(expr[1:], labels, pc) >> 8) & 0xFF
    total, sign, tok = 0, 1, ''
    for ch in expr + '+':
        if ch in '+-' and tok:
            t = tok.strip()
            if t == '*':
                v = pc
            elif t.startswith('$'):
                v = int(t[1:], 16)
            elif t[0].isdigit():
                v = int(t)
            else:
                v = labels.get(t)
                if v is None:
                    raise KeyError(t)
            total += sign * v
            sign = 1 if ch == '+' else -1
            tok = ''
        elif ch in '+-':
            sign = -1 if ch == '-' else 1
        else:
            tok += ch
    return total


def assemble(src, org):
    lines = []
    for raw in src.splitlines():
        line = raw.split(';')[0].strip()
        if not line:
            continue
        while ':' in line.split()[0] if line.split() else False:
            lab, line = line.split(':', 1)
            lines.append(('label', lab.strip()))
            line = line.strip()
            if not line:
                break
        if line:
            lines.append(('op', line))
    labels = {}
    for npass in (0, 1):
        pc, out = org, bytearray()
        for kind, text in lines:
            if kind == 'label':
                labels[text] = pc
                continue
            parts = text.split(None, 1)
            mn, arg = parts[0].lower(), (parts[1].strip() if len(parts) > 1 else '')
            if mn == '.byte':
                for a in split_args(arg):
                    if a.startswith('"'):
                        for c in a.strip('"'):
                            out.append(ord(c))
                            pc += 1
                    else:
                        out.append(value(a, labels, pc) & 0xFF if npass else 0)
                        pc += 1
                continue
            if mn == '.word':
                for a in split_args(arg):
                    v = value(a, labels, pc) if npass else 0
                    out += struct.pack('<H', v & 0xFFFF)
                    pc += 2
                continue
            if mn == '.scr':           # screen codes: letters 1..26
                for c in arg.strip('"'):
                    o = ord(c.upper())
                    out.append(o - 64 if 65 <= o <= 90 else o)
                    pc += 1
                continue
            modes = OPS[mn]
            mode, a = mode_of(arg, modes, labels, pc, npass)
            out.append(modes[mode])
            if mode == 'rel':
                v = (a - (pc + 2)) if npass else 0
                if npass and not -128 <= v <= 127:
                    raise ValueError('branch too far: ' + text)
                out.append(v & 0xFF)
            elif SIZE[mode] == 2:
                out.append(a & 0xFF)
            elif SIZE[mode] == 3:
                out += struct.pack('<H', a & 0xFFFF)
            pc += SIZE[mode]
    return bytes(out), labels


def split_args(arg):
    out, cur, q = [], '', False
    for ch in arg:
        if ch == '"':
            q = not q
        if ch == ',' and not q:
            out.append(cur.strip())
            cur = ''
        else:
            cur += ch
    if cur.strip():
        out.append(cur.strip())
    return out


def mode_of(arg, modes, labels, pc, npass):
    def val(e):
        try:
            return value(e, labels, pc)
        except KeyError:
            if npass:
                raise
            return 0x1234                   # unknown yet: assume absolute
    if not arg:
        return 'imp', 0
    if 'rel' in modes:
        return 'rel', val(arg)
    if arg.startswith('#'):
        return 'imm', val(arg[1:])
    if arg.startswith('(') and arg.lower().endswith('),y'):
        return 'izy', val(arg[1:-3])
    low = arg.lower()
    for suf, zm, am in ((',x', 'zpx', 'abx'), (',y', None, 'aby')):
        if low.endswith(suf):
            v = val(arg[:-2])
            if zm and v < 256 and zm in modes:
                return zm, v
            return am, v
    v = val(arg)
    if v < 256 and 'zp' in modes:
        return 'zp', v
    return 'abs', v


# ---------------------------------------------------------------------------
# BASIC
# ---------------------------------------------------------------------------

TOKENS = {'PRINT': 0x99, 'GOTO': 0x89, 'POKE': 0x97, 'CHR$': 0xC7, 'RND': 0xBB, 'SYS': 0x9E, '+': 0xAA,
          'FOR': 0x81, 'NEXT': 0x82, 'TAB(': 0xA3, 'TO': 0xA4, '*': 0xAC, '=': 0xB2, '-': 0xAB}
TOKENS7 = dict(TOKENS, COLOR=0xE7)                 # BASIC 7.0's
# for the 1571's disk: the longer words first (PRINT# before PRINT)
TOKENS71 = dict([('PRINT#', 0x98), ('INPUT#', 0x84), ('OPEN', 0x9F), ('CLOSE', 0xA0), ('IF', 0x8B),
                 ('THEN', 0xA7), ('RUN', 0x8A)], **TOKENS)


def basic(lines, org=0x0801, tokens=TOKENS):
    out = bytearray(struct.pack('<H', org))
    addr = org
    body = bytearray()
    for num, text in lines:
        tok = bytearray()
        i, quote = 0, False
        while i < len(text):
            if text[i] == '"':
                quote = not quote
            if not quote:
                for word, code in tokens.items():
                    if text.startswith(word, i):
                        tok.append(code)
                        i += len(word)
                        break
                else:
                    tok.append(ord(text[i]))
                    i += 1
            else:
                tok.append(ord(text[i]))
                i += 1
        nxt = addr + 4 + len(tok) + 1
        body += struct.pack('<HH', nxt, num) + tok + b'\0'
        addr = nxt
    return bytes(out + body + b'\0\0')


def c128():
    """BASIC 7 for the C128, in 80 columns: lines in the VDC's colours."""
    return basic([
        (10, 'PRINTCHR$(147)'),
        (20, 'FORI=0TO14:COLOR5,I+2:PRINTTAB(I*3)"COMMODORE 128 EN P4OS":NEXT'),
        (30, 'COLOR5,6:PRINT:PRINT"BASIC 7.0, EL VDC DE 80 COLUMNAS Y LA 8502"'),
    ], org=0x1C01, tokens=TOKENS7)


def maze():
    return basic([
        (10, 'POKE53280,0:POKE53281,0:PRINTCHR$(147);CHR$(154)'),
        (20, 'PRINTCHR$(205.5+RND(1));:GOTO20'),
    ])


# ---------------------------------------------------------------------------
# The demo
# ---------------------------------------------------------------------------

DEMO = r'''
; BASIC: 10 SYS2064
        .byte $0B, $08, $0A, $00, $9E, "2064", $00, $00, $00
        .byte 0, 0, 0
start:  sei
        lda #0
        sta $D020
        sta $D021
        ldx #0
clr:    lda #$20
        sta $0400,x
        sta $0500,x
        sta $0600,x
        sta $06E8,x
        lda #1
        sta $D800,x
        sta $D900,x
        sta $DA00,x
        sta $DAE8,x
        inx
        bne clr
        ldx #0
txt1:   lda line1,x
        sta $0571,x
        lda #7
        sta $D971,x
        lda line2,x
        sta $05E7,x
        lda #14
        sta $D9E7,x
        lda line3,x
        sta $0660,x
        lda #3
        sta $DA60,x
        inx
        cpx #26
        bne txt1
; the sprite: a ball in block 13 ($0340)
        ldx #0
spr:    lda ball,x
        sta $0340,x
        inx
        cpx #63
        bne spr
        lda #13
        sta $07F8
        lda #1
        sta $D015
        lda #7
        sta $D027
        lda #100
        sta sx
        lda #80
        sta sy
        lda #1
        sta dx
        sta dy
; the SID
        ldx #0
        lda #0
sidc:   sta $D400,x
        inx
        cpx #25
        bne sidc
        lda #$0F
        sta $D418
        lda #$09
        sta $D405
        lda #$A8
        sta $D406
        lda #$08
        sta $D403
        lda #$22
        sta $D40C
        lda #$C6
        sta $D40D
        lda #0
        sta tick
        sta note
        sta shift
; every frame
frame:  lda $D011                ; past line 255...
        bpl frame
frm2:   lda $D011                ; ...and back to the top
        bmi frm2
wait0:  lda $D012
        cmp #20
        bne wait0
        jsr music
        jsr move
; the bars: a colour each raster line from 40 to 250, moving
        ldy #40
line:   cpy $D012
        bne line
        tya
        clc
        adc shift
        lsr
        and #31
        tax
        lda bars,x
        sta $D020
        iny
        cpy #250
        bne line
        lda #0
        sta $D020
        inc shift
        jmp frame

move:   lda sx
        clc
        adc dx
        sta sx
        cmp #250
        bcc mx1
        lda #$FF
        sta dx
mx1:    lda sx
        cmp #30
        bcs mx2
        lda #1
        sta dx
mx2:    lda sy
        clc
        adc dy
        sta sy
        cmp #220
        bcc my1
        lda #$FF
        sta dy
my1:    lda sy
        cmp #56
        bcs my2
        lda #1
        sta dy
my2:    lda sx
        sta $D000
        lda sy
        sta $D001
        rts

music:  inc tick
        lda tick
        and #7
        bne mus2
        inc note
        lda note
        and #15
        tax
        lda lead_lo,x
        sta $D400
        lda lead_hi,x
        sta $D401
        lda #$40
        sta $D404
        lda #$41
        sta $D404
        lda note
        and #31
        lsr
        lsr
        lsr
        tax
        lda bass_lo,x
        sta $D407
        lda bass_hi,x
        sta $D408
        lda note
        and #1
        bne mus2
        lda #$20
        sta $D40B
        lda #$21
        sta $D40B
mus2:   rts

tick:   .byte 0
note:   .byte 0
shift:  .byte 0
sx:     .byte 0
sy:     .byte 0
dx:     .byte 0
dy:     .byte 0
line1:  .scr "COMMODORE 64  EN  P4OS   "
        .byte $20
line2:  .scr "UN DEMO PROPIO, LIBRE   "
        .byte $20, $20
line3:  .scr "RASTER  SPRITE  SID      "
        .byte $20
@TABLES@
bars:   .byte 6,6,14,14,3,3,1,1,3,3,14,14,6,6,0,0
        .byte 2,2,8,8,7,7,1,1,7,7,8,8,2,2,0,0
ball:   .byte $00,$7E,$00,$03,$FF,$C0,$07,$FF,$E0,$1F,$FF,$F8,$1F,$FF,$F8,$3F,$FF,$FC
        .byte $7F,$FF,$FE,$7F,$FF,$FE,$FF,$FF,$FF,$FF,$FF,$FF,$FF,$FF,$FF,$FF,$FF,$FF
        .byte $FF,$FF,$FF,$7F,$FF,$FE,$7F,$FF,$FE,$3F,$FF,$FC,$1F,$FF,$F8,$1F,$FF,$F8
        .byte $07,$FF,$E0,$03,$FF,$C0,$00,$7E,$00
'''


def freq(name):
    """A note's SID frequency at the PAL clock: 'A4', 'C#5'..."""
    names = {'C': -9, 'D': -7, 'E': -5, 'F': -4, 'G': -2, 'A': 0, 'B': 2}
    n = names[name[0]] + (1 if '#' in name else 0)
    octave = int(name[-1])
    hz = 440.0 * 2 ** ((n + 12 * (octave - 4)) / 12.0)
    return round(hz * 16777216 / 985248)


def tables():
    lead = 'A4 C5 E5 A5 G5 E5 D5 E5 A4 C5 E5 A5 B5 E5 C5 A5'.split()
    bass = 'A2 A2 F2 F2 G2 G2 E2 E2'.split()
    t = []
    for name, notes in (('lead', lead), ('bass', bass)):
        f = [freq(x) for x in notes]
        t.append('%s_lo: .byte %s' % (name, ','.join('$%02X' % (v & 0xFF) for v in f)))
        t.append('%s_hi: .byte %s' % (name, ','.join('$%02X' % (v >> 8) for v in f)))
    return '; A minor, the lead a bar of sixteenths, the bass under it\n' + '\n'.join(t)


def demo():
    code, labels = assemble(DEMO.replace('@TABLES@', tables()), 0x0801)
    assert labels['start'] == 0x0810, hex(labels['start'])
    return struct.pack('<H', 0x0801) + code


# ---------------------------------------------------------------------------
# A .d64
# ---------------------------------------------------------------------------

def spt(t):
    return 21 if t <= 17 else 19 if t <= 24 else 18 if t <= 30 else 17


def offset(t, s):
    return (sum(spt(i) for i in range(1, t)) + s) * 256


def d64(name, files):
    img = bytearray(174848)
    bam = bytearray(256)
    bam[0:4] = bytes([18, 1, 0x41, 0])
    free = {t: set(range(spt(t))) for t in range(1, 36)}
    free[18] -= {0, 1}
    pad = lambda s, n: (s.upper().encode() + b'\xA0' * n)[:n]
    bam[0x90:0xA0] = pad(name, 16)
    bam[0xA0:0xAB] = b'\xA0\xA0P4\xA02A\xA0\xA0\xA0\xA0'
    dirsec = bytearray(256)
    dirsec[1] = 0xFF
    t_order = [17, 16, 15, 19, 20, 21]
    for i, (fname, data) in enumerate(files):
        blocks = [data[k:k + 254] for k in range(0, len(data), 254)]
        chain = []
        for _ in blocks:
            for t in t_order:
                if free[t]:
                    s = min(free[t])
                    free[t].remove(s)
                    chain.append((t, s))
                    break
        for k, (blk, (t, s)) in enumerate(zip(blocks, chain)):
            sec = bytearray(256)
            if k + 1 < len(chain):
                sec[0], sec[1] = chain[k + 1]
            else:
                sec[0], sec[1] = 0, len(blk) + 1
            sec[2:2 + len(blk)] = blk
            img[offset(t, s):offset(t, s) + 256] = sec
        e = i * 32
        dirsec[e + 2] = 0x82
        dirsec[e + 3], dirsec[e + 4] = chain[0]
        dirsec[e + 5:e + 21] = pad(fname, 16)
        dirsec[e + 30] = len(blocks)
    for t in range(1, 36):
        bits = 0
        for s in free[t]:
            bits |= 1 << s
        bam[4 * t:4 * t + 4] = bytes([len(free[t]), bits & 0xFF, (bits >> 8) & 0xFF, (bits >> 16) & 0xFF])
    img[offset(18, 0):offset(18, 0) + 256] = bam
    img[offset(18, 1):offset(18, 1) + 256] = dirsec
    return bytes(img)


# ---------------------------------------------------------------------------
# A .d71: the 1571's two sides, 70 tracks. The BAM of the first side in
# 18/0 as on a .d64 (with $80 at byte 3: double-sided), the free counts of
# the second at $DD of 18/0 and its bitmaps, three bytes a track, in 53/0.
# ---------------------------------------------------------------------------

def spt71(t):
    return spt(t - 35 if t > 35 else t)


def offset71(t, s):
    return (sum(spt71(i) for i in range(1, t)) + s) * 256


SIDE1 = [17, 16, 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 19, 20, 21, 22, 23, 24, 25, 26, 27,
         28, 29, 30, 31, 32, 33, 34, 35]
SIDE2 = [t for t in range(36, 71) if t != 53]


def d71(name, files, boot=None):
    """files: (name, data, type, side) - side 1, 2 or 0 (the first, then
    the second). boot: the 256 bytes of a C128 boot sector, at 1/0."""
    img = bytearray(349696)
    bam, bam2 = bytearray(256), bytearray(256)
    bam[0:4] = bytes([18, 1, 0x41, 0x80])
    free = {t: set(range(spt71(t))) for t in range(1, 71)}
    free[18] -= {0, 1}
    free[53] = set()                                  # the second BAM's track
    if boot:
        free[1].discard(0)
        img[offset71(1, 0):offset71(1, 0) + 256] = boot
    pad = lambda s, n: (s.upper().encode() + b'\xA0' * n)[:n]
    bam[0x90:0xA0] = pad(name, 16)
    bam[0xA0:0xAB] = b'\xA0\xA0P4\xA02A\xA0\xA0\xA0\xA0'
    dirsec = bytearray(256)
    dirsec[1] = 0xFF
    for i, (fname, data, ftype, side) in enumerate(files):
        blocks = [data[k:k + 254] for k in range(0, len(data), 254)] or [b'']
        order = SIDE1 if side == 1 else SIDE2 if side == 2 else SIDE1 + SIDE2
        chain = []
        for _ in blocks:
            for t in order:
                if free[t]:
                    s = min(free[t])
                    free[t].remove(s)
                    chain.append((t, s))
                    break
        for k, (blk, (t, s)) in enumerate(zip(blocks, chain)):
            sec = bytearray(256)
            if k + 1 < len(chain):
                sec[0], sec[1] = chain[k + 1]
            else:
                sec[0], sec[1] = 0, len(blk) + 1
            sec[2:2 + len(blk)] = blk
            img[offset71(t, s):offset71(t, s) + 256] = sec
        e = i * 32
        dirsec[e + 2] = 0x80 | ftype
        dirsec[e + 3], dirsec[e + 4] = chain[0]
        dirsec[e + 5:e + 21] = pad(fname, 16)
        dirsec[e + 30] = len(blocks) & 0xFF
        dirsec[e + 31] = len(blocks) >> 8
    for t in range(1, 71):
        bits = 0
        for s in free[t]:
            bits |= 1 << s
        if t <= 35:
            bam[4 * t:4 * t + 4] = bytes([len(free[t]), bits & 0xFF, (bits >> 8) & 0xFF, (bits >> 16) & 0xFF])
        else:
            bam[0xDD + t - 36] = len(free[t])
            bam2[(t - 36) * 3:(t - 36) * 3 + 3] = bytes([bits & 0xFF, (bits >> 8) & 0xFF, (bits >> 16) & 0xFF])
    img[offset71(18, 0):offset71(18, 0) + 256] = bam
    img[offset71(18, 1):offset71(18, 1) + 256] = dirsec
    img[offset71(53, 0):offset71(53, 0) + 256] = bam2
    return bytes(img)


def boot128(message, code_src):
    """A C128 boot sector: CBM, no blocks to load, the message, no file,
    then the code (at $0B00 + where it lands)."""
    head = bytearray(b'CBM') + bytes([0, 0, 0, 0]) + message.upper().encode() + b'\0' + b'\0'
    code, _labels = assemble(code_src, 0x0B00 + len(head))
    sec = head + code
    return bytes(sec + bytes(256 - len(sec)))


def disk1571():
    lado1 = basic([
        (10, 'PRINT"LADO 1 DE LA 1571: OK"'),
    ], org=0x1C01, tokens=TOKENS71)
    lado2 = basic([
        (10, 'PRINT"LADO 2 DE LA 1571: OK"'),
        (20, 'OPEN2,8,2,"DATOS,S,R"'),
        (30, 'FORI=1TO3:INPUT#2,A$:PRINTA$:NEXT'),
        (40, 'CLOSE2'),
    ], org=0x1C01, tokens=TOKENS71)
    datos = b'UNO\rDOS\rTRES DESDE LA CARA 2\r'
    grande = bytes((i * 7 + (i >> 8)) & 0xFF for i in range(662 * 254 - 2))   # the first side, full
    boot = boot128('P4OS 1571', '''
        ldx #0
    copy:
        lda text,x
        sta $034a,x
        inx
        cpx #10
        bne copy
        stx $d0
        rts
    text:
        .byte $52,$55,$4e,$22,$4c,$41,$44,$4f,$32,$0d
    ''')
    return d71('P4OS 1571', [('LADO1', lado1, 2, 1), ('GRANDE', b'\x00\x40' + grande, 2, 1),
                             ('LADO2', lado2, 2, 2), ('DATOS', datos, 1, 2)], boot)


# ---------------------------------------------------------------------------
# A .tap: the program as the KERNAL saves it to tape, pulse by pulse
# ---------------------------------------------------------------------------

SHORT, MEDIUM, LONG = 0x30, 0x42, 0x56


def tap_byte(out, b):
    out += bytes([LONG, MEDIUM])                    # the byte's marker
    ones = 0
    for i in range(8):
        bit = (b >> i) & 1
        ones += bit
        out += bytes([MEDIUM, SHORT] if bit else [SHORT, MEDIUM])
    par = 1 if ones % 2 == 0 else 0                 # an odd number of ones
    out += bytes([MEDIUM, SHORT] if par else [SHORT, MEDIUM])


def tap_block(out, data, leader):
    for copy in (0, 1):
        out += bytes([SHORT]) * (leader if copy == 0 else 79)
        for c in range(9, 0, -1):
            tap_byte(out, c | (0x80 if copy == 0 else 0))
        chk = 0
        for b in data:
            tap_byte(out, b)
            chk ^= b
        tap_byte(out, chk)
        out += bytes([LONG, SHORT])                 # the end of the data
    out += bytes([SHORT]) * 78


def tap(name, prg):
    start = prg[0] | prg[1] << 8
    body = prg[2:]
    end = start + len(body)
    hdr = bytearray([1, start & 0xFF, start >> 8, end & 0xFF, end >> 8])
    hdr += (name.upper().encode() + b' ' * 16)[:16]
    hdr += b' ' * (192 - len(hdr))
    out = bytearray()
    tap_block(out, hdr, 0x6A00)
    out += bytes([0]) + bytes([0x00, 0x40, 0x00])   # a short silence (v1 long pulse)
    tap_block(out, body, 0x1A00)
    head = b'C64-TAPE-RAW' + bytes([1, 0, 0, 0]) + struct.pack('<I', len(out))
    return head + bytes(out)


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else '.'
    os.makedirs(out, exist_ok=True)
    m, d = maze(), demo()
    with open(os.path.join(out, 'laberinto.prg'), 'wb') as f:
        f.write(m)
    with open(os.path.join(out, 'demo.prg'), 'wb') as f:
        f.write(d)
    with open(os.path.join(out, 'p4os-demo.d64'), 'wb') as f:
        f.write(d64('P4OS DEMO', [('DEMO', d), ('LABERINTO', m)]))
    with open(os.path.join(out, 'c128.prg'), 'wb') as f:
        f.write(c128())
    with open(os.path.join(out, 'demo.tap'), 'wb') as f:
        f.write(tap('DEMO', d))
    with open(os.path.join(out, 'p4os-1571.d71'), 'wb') as f:
        f.write(disk1571())
    print('laberinto.prg %d bytes, demo.prg %d bytes, p4os-demo.d64' % (len(m), len(d)))


if __name__ == '__main__':
    main()
