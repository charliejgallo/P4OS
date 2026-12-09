#!/usr/bin/env python3
"""
P4OS - TI-99/4A: the app's own cartridges, to test the machine and for
the screenshots: no one else's software in them, so they can be shown.

    python3 tools/mkdemo.py <folder>

writes:

    p4osC.bin     "P4OS DEMO": graphics mode I, a title in block letters,
                  the colour bars, six bouncing sprites, a ship that
                  joystick 1 moves (fire plays a note), a tune on the
                  sound chip
    mandelC.bin   "MANDELBROT": bitmap mode (graphics II), a Mandelbrot set
                  worked out here and drawn within the TMS9918A's two
                  colours a row of eight; 16K in two banks (the bitmap's
                  patterns in one, its colours in the other), so it tests
                  the bank switching too
    mandel.rpk    the same as MAME's .rpk (layout.xml, pcb paged378)

Assembled with tools/tiasm.py.
"""
import os
import sys
import zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from tiasm import Asm  # noqa: E402

# A 5x7 font of our own, for what the demo says.
FONT = {
    ' ': ['.....'] * 7,
    'A': ['.###.', '#...#', '#...#', '#####', '#...#', '#...#', '#...#'],
    'B': ['####.', '#...#', '#...#', '####.', '#...#', '#...#', '####.'],
    'C': ['.###.', '#...#', '#....', '#....', '#....', '#...#', '.###.'],
    'D': ['####.', '#...#', '#...#', '#...#', '#...#', '#...#', '####.'],
    'E': ['#####', '#....', '#....', '####.', '#....', '#....', '#####'],
    'F': ['#####', '#....', '#....', '####.', '#....', '#....', '#....'],
    'G': ['.###.', '#...#', '#....', '#.###', '#...#', '#...#', '.####'],
    'H': ['#...#', '#...#', '#...#', '#####', '#...#', '#...#', '#...#'],
    'I': ['.###.', '..#..', '..#..', '..#..', '..#..', '..#..', '.###.'],
    'J': ['..###', '...#.', '...#.', '...#.', '#..#.', '#..#.', '.##..'],
    'K': ['#...#', '#..#.', '#.#..', '##...', '#.#..', '#..#.', '#...#'],
    'L': ['#....', '#....', '#....', '#....', '#....', '#....', '#####'],
    'M': ['#...#', '##.##', '#.#.#', '#.#.#', '#...#', '#...#', '#...#'],
    'N': ['#...#', '##..#', '#.#.#', '#..##', '#...#', '#...#', '#...#'],
    'O': ['.###.', '#...#', '#...#', '#...#', '#...#', '#...#', '.###.'],
    'P': ['####.', '#...#', '#...#', '####.', '#....', '#....', '#....'],
    'Q': ['.###.', '#...#', '#...#', '#...#', '#.#.#', '#..#.', '.##.#'],
    'R': ['####.', '#...#', '#...#', '####.', '#.#..', '#..#.', '#...#'],
    'S': ['.####', '#....', '#....', '.###.', '....#', '....#', '####.'],
    'T': ['#####', '..#..', '..#..', '..#..', '..#..', '..#..', '..#..'],
    'U': ['#...#', '#...#', '#...#', '#...#', '#...#', '#...#', '.###.'],
    'V': ['#...#', '#...#', '#...#', '#...#', '#...#', '.#.#.', '..#..'],
    'W': ['#...#', '#...#', '#...#', '#.#.#', '#.#.#', '#.#.#', '.#.#.'],
    'X': ['#...#', '#...#', '.#.#.', '..#..', '.#.#.', '#...#', '#...#'],
    'Y': ['#...#', '#...#', '.#.#.', '..#..', '..#..', '..#..', '..#..'],
    'Z': ['#####', '....#', '...#.', '..#..', '.#...', '#....', '#####'],
    '0': ['.###.', '#...#', '#..##', '#.#.#', '##..#', '#...#', '.###.'],
    '1': ['..#..', '.##..', '..#..', '..#..', '..#..', '..#..', '.###.'],
    '2': ['.###.', '#...#', '....#', '...#.', '..#..', '.#...', '#####'],
    '3': ['####.', '....#', '....#', '.###.', '....#', '....#', '####.'],
    '4': ['...#.', '..##.', '.#.#.', '#..#.', '#####', '...#.', '...#.'],
    '5': ['#####', '#....', '####.', '....#', '....#', '#...#', '.###.'],
    '6': ['.###.', '#....', '#....', '####.', '#...#', '#...#', '.###.'],
    '7': ['#####', '....#', '...#.', '..#..', '.#...', '.#...', '.#...'],
    '8': ['.###.', '#...#', '#...#', '.###.', '#...#', '#...#', '.###.'],
    '9': ['.###.', '#...#', '#...#', '.####', '....#', '....#', '.###.'],
    '-': ['.....', '.....', '.....', '.###.', '.....', '.....', '.....'],
    '/': ['....#', '....#', '...#.', '..#..', '.#...', '#....', '#....'],
    ':': ['.....', '..#..', '..#..', '.....', '..#..', '..#..', '.....'],
    '.': ['.....', '.....', '.....', '.....', '.....', '..#..', '..#..'],
    '!': ['..#..', '..#..', '..#..', '..#..', '..#..', '.....', '..#..'],
}


def glyph(ch):
    rows = FONT[ch]
    out = []
    for r in rows:
        v = 0
        for i, c in enumerate(r):
            if c == '#':
                v |= 0x40 >> i                      # columns 1-5 of 8
        out.append(v)
    return out + [0]


def data_lines(label, data):
    lines = [label]
    for i in range(0, len(data), 16):
        lines.append('       BYTE ' + ','.join('>%02X' % b for b in data[i:i + 16]))
    lines.append('       EVEN')
    return lines


COMMON = r'''
VDPWA  EQU >8C02
VDPWD  EQU >8C00
VDPST  EQU >8802
SOUND  EQU >8400

* the VDP's address to write, R0
VWADDR ORI  R0,>4000
       SWPB R0
       MOVB R0,@VDPWA
       SWPB R0
       MOVB R0,@VDPWA
       ANDI R0,>3FFF
       RT
* a VDP register: R0 = >8r00 + value
VWTR   SWPB R0
       MOVB R0,@VDPWA
       SWPB R0
       MOVB R0,@VDPWA
       RT
* R2 bytes from R1 to the VDP at R0
VMBW   MOV  R11,R10
       BL   @VWADDR
VMBW1  MOVB *R1+,@VDPWD
       DEC  R2
       JNE  VMBW1
       B    *R10
* R2 bytes of R1's high byte at the VDP's R0
VFILL  MOV  R11,R10
       BL   @VWADDR
VF1    MOVB R1,@VDPWD
       DEC  R2
       JNE  VF1
       B    *R10
* the registers from the list at R1 (words >8r00+value), 8 of them
REGS   MOV  R11,R9
       LI   R2,8
REGS1  MOV  *R1+,R0
       BL   @VWTR
       DEC  R2
       JNE  REGS1
       B    *R9
* waits for the VDP's frame (its status flag)
VSYNC  MOVB @VDPST,R0
       ANDI R0,>8000
       JEQ  VSYNC
       RT
'''


def header(name):
    return r'''
       AORG >6000
       BYTE >AA,>01,>01,>00
       DATA 0,PROGS,0,0,0,0
PROGS  DATA 0,START
       BYTE %d
       TEXT '%s'
       EVEN
''' % (len(name), name)


# ---------------------------------------------------------------------------
# P4OS DEMO
# ---------------------------------------------------------------------------

def demo():
    names = [0x20] * 768                                    # spaces
    colors = [0x11] * 32
    pats = [0] * 2048

    # the font: chars 32-95, white on black (groups 4-11)
    for ch, _ in FONT.items():
        code = ord(ch)
        pats[code * 8:code * 8 + 8] = glyph(ch)
    for g in range(4, 12):
        colors[g] = 0xF1
    # solid blocks in sixteen colours: char 128 + 8k is colour k
    for k in range(16):
        pats[(128 + 8 * k) * 8:(128 + 8 * k) * 8 + 8] = [0xFF] * 8
        # a checker of the colour over black, for the floor
        pats[(129 + 8 * k) * 8:(129 + 8 * k) * 8 + 8] = [0xF0, 0xF0, 0xF0, 0xF0, 0x0F, 0x0F, 0x0F, 0x0F]
        colors[16 + k] = (k << 4) | 1
    # some text in amber: chars 96-127 as copies of the capitals (group 12-15)
    for i in range(32):
        src = 64 + i
        pats[(96 + i) * 8:(96 + i) * 8 + 8] = pats[src * 8:src * 8 + 8]
    for g in range(12, 16):
        colors[g] = 0xB1

    def put(row, col, text, amber=False):
        for i, ch in enumerate(text):
            c = ord(ch)
            if amber and 64 <= c < 96:
                c += 32
            names[row * 32 + col + i] = c

    def block(k):
        return 128 + 8 * k

    # the bars, as the TI's title screen has them
    bars = [6, 3, 1, 11, 2, 13, 15, 4, 12, 9, 14, 5, 8, 10, 7, 6]
    for i in range(16):
        names[0 * 32 + i * 2] = names[0 * 32 + i * 2 + 1] = block(bars[i])
        names[23 * 32 + i * 2] = names[23 * 32 + i * 2 + 1] = block(bars[15 - i])
    # P4OS in block letters, a colour each
    title = 'P4OS'
    tcol = [8, 10, 3, 5]
    x0 = (32 - (len(title) * 6 - 1)) // 2
    for li, ch in enumerate(title):
        for r, line in enumerate(FONT[ch]):
            for c, px in enumerate(line):
                if px == '#':
                    names[(3 + r) * 32 + x0 + li * 6 + c] = block(tcol[li])
    put(12, 8, 'TI-99/4A ON P4OS')
    put(14, 5, 'TMS9900  TMS9918A  TMS9919', True)
    put(16, 6, 'JOYSTICK 1 MOVES THE SHIP')
    put(17, 7, 'FIRE PLAYS A NOTE', True)
    # the floor
    for r in range(19, 23):
        for c in range(32):
            names[r * 32 + c] = 129 + 8 * (4 if (r + c) % 2 else 5)

    # sprites: a ball and the ship, 16x16
    ball = ['......####......', '....########....', '...##########...', '..############..',
            '.######..######.', '.#####....#####.', '#######..#######', '################',
            '################', '################', '.##############.', '.##############.',
            '..############..', '...##########...', '....########....', '......####......']
    ship = ['.......##.......', '.......##.......', '......####......', '......####......',
            '.....######.....', '.....##..##.....', '....###..###....', '....########....',
            '...##########...', '..############..', '.######..######.', '#######..#######',
            '######....######', '#####......#####', '###..........###', '##............##']

    def sprite(rows):
        q = [[0] * 8 for _ in range(4)]
        for y, line in enumerate(rows):
            for x, c in enumerate(line):
                if c == '#':
                    quad = (0 if y < 8 else 1) + (0 if x < 8 else 2)
                    q[quad][y % 8] |= 0x80 >> (x % 8)
        return q[0] + q[1] + q[2] + q[3]
    spats = sprite(ball) + sprite(ship)

    # the tune: tone dividers (111861 / Hz), a note every 12 frames
    notes_hz = [262, 330, 392, 523, 392, 330, 294, 349, 440, 587, 440, 349, 262, 330, 392, 659]
    tune = [round(111861 / f) for f in notes_hz]

    src = header('P4OS DEMO') + COMMON + r'''
START  LIMI 0
       LWPI >8300
       LI   R1,REGTAB
       BL   @REGS
       LI   R0,>0000
       LI   R1,NAMES
       LI   R2,768
       BL   @VMBW
       LI   R0,>0380
       LI   R1,COLTAB
       LI   R2,32
       BL   @VMBW
       LI   R0,>0800
       LI   R1,PATS
       LI   R2,2048
       BL   @VMBW
       LI   R0,>1000
       LI   R1,SPATS
       LI   R2,64
       BL   @VMBW
* the sprites' state in RAM at >8320: 7 x (y, x, dy, dx)
       LI   R1,INIT
       LI   R2,>8320
       LI   R3,28
CP1    MOV  *R1+,*R2+
       DEC  R3
       JNE  CP1
       CLR  @>8360             ; frame counter
       CLR  @>8362             ; the note
       LI   R0,>15
       MOV  R0,@>8364          ; the fire's volume (15: silent)
       LI   R0,>81E2           ; the screen on, the interrupt flag, 16x16 sprites
       BL   @VWTR
* sound: all quiet, channel 1 the tune at volume 4
       LI   R0,>9F00
       MOVB R0,@SOUND
       LI   R0,>BF00
       MOVB R0,@SOUND
       LI   R0,>DF00
       MOVB R0,@SOUND
       LI   R0,>FF00
       MOVB R0,@SOUND

LOOP   BL   @VSYNC
* the balls: move, bounce
       LI   R4,>8320
       LI   R5,6
BALL   MOV  *R4,R6             ; y
       A    @4(R4),R6
       CI   R6,8
       JGT  BY1
       NEG  @4(R4)
BY1    CI   R6,136
       JLT  BY2
       NEG  @4(R4)
BY2    MOV  R6,*R4
       MOV  @2(R4),R6          ; x
       A    @6(R4),R6
       CI   R6,0
       JGT  BX1
       NEG  @6(R4)
BX1    CI   R6,238
       JLT  BX2
       NEG  @6(R4)
BX2    MOV  R6,@2(R4)
       AI   R4,8
       DEC  R5
       JNE  BALL
* the ship: joystick 1 (column 6)
       LI   R12,>0024
       LI   R1,>0600
       LDCR R1,3
       LI   R12,>0006
       CLR  R2
       STCR R2,5
       INV  R2
       MOV  @>8350,R6          ; the ship's y and x (the 7th entry)
       MOV  @>8352,R7
       COC  @JUP,R2
       JNE  NU
       AI   R6,-2
NU     COC  @JDN,R2
       JNE  ND
       AI   R6,2
ND     COC  @JLF,R2
       JNE  NL
       AI   R7,-2
NL     COC  @JRT,R2
       JNE  NR
       AI   R7,2
NR     CI   R6,8
       JGT  SY1
       LI   R6,8
SY1    CI   R6,136
       JLT  SY2
       LI   R6,136
SY2    CI   R7,0
       JGT  SX1
       CLR  R7
SX1    CI   R7,238
       JLT  SX2
       LI   R7,238
SX2    MOV  R6,@>8350
       MOV  R7,@>8352
* fire: a note on channel 0 that fades
       COC  @JFI,R2
       JNE  NF
       LI   R0,>8D00           ; channel 0, divider >04D (1450 Hz)
       MOVB R0,@SOUND
       LI   R0,>0400
       MOVB R0,@SOUND
       CLR  @>8364
NF     MOV  @>8364,R0
       CI   R0,15
       JHE  NF2
       INC  @>8364
NF2    SLA  R0,8
       ORI  R0,>9000
       MOVB R0,@SOUND
* the attribute table: 7 sprites and the end
       LI   R0,>0300
       BL   @VWADDR
       LI   R4,>8320
       LI   R5,7
       LI   R8,SCOLS
SATT   MOV  *R4,R0
       SWPB R0
       MOVB R0,@VDPWD
       MOV  @2(R4),R0
       SWPB R0
       MOVB R0,@VDPWD
       LI   R0,>0000
       CI   R5,1
       JNE  SA1
       LI   R0,>0400           ; the ship's pattern (4)
SA1    MOVB R0,@VDPWD
       MOVB *R8+,@VDPWD
       AI   R4,8
       DEC  R5
       JNE  SATT
       LI   R0,>D000
       MOVB R0,@VDPWD
* the tune: a note every 12 frames on channel 1
       INC  @>8360
       MOV  @>8360,R0
       CI   R0,12
       JHE  NOTE
       B    @LOOP
NOTE   CLR  @>8360
       MOV  @>8362,R1
       INCT @>8362
       ANDI R1,>001E
       MOV  @TUNE(R1),R0
       MOV  R0,R3
       ANDI R0,>000F
       ORI  R0,>00A0
       SWPB R0
       MOVB R0,@SOUND
       SRL  R3,4
       SWPB R3
       MOVB R3,@SOUND
       LI   R0,>B300
       MOVB R0,@SOUND
       B    @LOOP

JUP    DATA >1000
JDN    DATA >0800
JLF    DATA >0200
JRT    DATA >0400
JFI    DATA >0100
REGTAB DATA >8000,>81A2,>8200,>830E,>8401,>8506,>8602,>8711
SCOLS  BYTE >08,>0A,>03,>05,>0D,>07,>0F
       EVEN
INIT   DATA 20,30,2,3
       DATA 60,100,-3,2
       DATA 100,180,2,-2
       DATA 40,220,3,-3
       DATA 120,60,-2,-3
       DATA 80,140,3,2
       DATA 120,120,0,0
TUNE   DATA ''' + ','.join(str(t) for t in tune) + '\n'
    lines = src.splitlines()
    lines += data_lines('COLTAB', colors)
    lines += data_lines('NAMES', names)
    lines += data_lines('PATS', pats)
    lines += data_lines('SPATS', spats)
    a = Asm()
    a.source('\n'.join(lines))
    rom = a.assemble()
    assert len(rom) <= 8192, len(rom)
    return rom + bytes(8192 - len(rom))


# ---------------------------------------------------------------------------
# MANDELBROT
# ---------------------------------------------------------------------------

def mandel_bitmap():
    W, H = 256, 192
    ramp = [4, 5, 7, 3, 2, 12, 10, 11, 9, 8, 6, 13, 5, 4]
    px = [[1] * W for _ in range(H)]
    for y in range(H):
        for x in range(W):
            cr = -2.25 + x * 3.1 / W
            ci = -1.2 + y * 2.4 / H
            zr = zi = 0.0
            n = 0
            while n < 48 and zr * zr + zi * zi < 4:
                zr, zi = zr * zr - zi * zi + cr, 2 * zr * zi + ci
                n += 1
            px[y][x] = 1 if n >= 48 else ramp[n % len(ramp)]
    pats = bytearray(6144)
    cols = bytearray(6144)
    for y in range(H):
        for cx in range(32):
            seg = px[y][cx * 8:cx * 8 + 8]
            count = {}
            for c in seg:
                count[c] = count.get(c, 0) + 1
            order = sorted(count, key=lambda c: -count[c])
            fg = order[0]
            bg = order[1] if len(order) > 1 else (1 if fg != 1 else 4)
            bits = 0
            for i, c in enumerate(seg):
                # each pixel the nearer of the two: its own, or else by its rank
                if c == fg or (c != bg and order.index(c) % 2 == 0):
                    bits |= 0x80 >> i
            off = (y // 64) * 2048 + (cx * 8) + ((y % 64) // 8) * 256 + (y % 8)
            pats[off] = bits
            cols[off] = (fg << 4) | bg
    return bytes(pats), bytes(cols)


def mandel():
    pats, cols = mandel_bitmap()
    src = header('MANDELBROT') + COMMON + r'''
START  LIMI 0
       LWPI >8300
       CLR  @>6000             ; bank 0: the patterns
       LI   R1,REGTAB
       BL   @REGS
       LI   R0,>1800           ; the names: 0-255 three times
       BL   @VWADDR
       CLR  R1
       LI   R2,768
NM     MOVB R1,@VDPWD
       AI   R1,>0100
       DEC  R2
       JNE  NM
       LI   R0,>1B00           ; no sprites
       LI   R1,>D000
       LI   R2,1
       BL   @VFILL
       LI   R0,>0000
       LI   R1,DATA
       LI   R2,6144
       BL   @VMBW
       CLR  @>6002             ; bank 1: the colours (the same code is here)
       LI   R0,>2000
       LI   R1,DATA
       LI   R2,6144
       BL   @VMBW
       LI   R0,>81C2           ; the screen on
       BL   @VWTR
* a chord, then quiet
       LI   R1,CHORD
       LI   R2,9
SND    MOVB *R1+,@SOUND
       DEC  R2
       JNE  SND
       LI   R3,90
HOLD   BL   @VSYNC
       DEC  R3
       JNE  HOLD
       LI   R0,>9F00
       MOVB R0,@SOUND
       LI   R0,>BF00
       MOVB R0,@SOUND
       LI   R0,>DF00
       MOVB R0,@SOUND
FOREVR BL   @VSYNC
       JMP  FOREVR
REGTAB DATA >8002,>81A2,>8206,>83FF,>8403,>8536,>8607,>8701
* C, E, G: dividers 427, 339, 285
CHORD  BYTE >8B,>1A,>93,>A3,>15,>B3,>CD,>11,>D3
       EVEN
DATA   EQU  $
'''
    a = Asm()
    a.source(src)
    code = a.assemble()
    assert len(code) + 6144 <= 8192, len(code)
    bank0 = code + pats
    bank1 = code + cols
    return bank0 + bytes(8192 - len(bank0)) + bank1 + bytes(8192 - len(bank1))


LAYOUT = '''<?xml version="1.0" encoding="utf-8"?>
<romset version="1.0">
   <resources>
      <rom id="romimage" file="mandelc.bin"/>
   </resources>
   <configuration>
      <pcb type="paged378">
         <socket id="rom_socket" uses="romimage"/>
      </pcb>
   </configuration>
</romset>
'''


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else '.'
    os.makedirs(out, exist_ok=True)
    d = demo()
    open(os.path.join(out, 'p4osC.bin'), 'wb').write(d)
    m = mandel()
    open(os.path.join(out, 'mandelC.bin'), 'wb').write(m)
    with zipfile.ZipFile(os.path.join(out, 'mandel.rpk'), 'w', zipfile.ZIP_DEFLATED) as z:
        z.writestr('layout.xml', LAYOUT)
        z.writestr('mandelc.bin', m)
    print('p4osC.bin %d bytes, mandelC.bin %d bytes, mandel.rpk' % (len(d), len(m)))


if __name__ == '__main__':
    main()
