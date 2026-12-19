#!/usr/bin/env python3
"""UAE's extended ADFs, for trying the app's floppy drive with them.

    mkext.py ext1 <in.adf> <out.adf> [raw]   an ADF as "UAE-1ADF": its tracks
                                             as AmigaDOS sectors, or with
                                             'raw' as the raw MFM of a turn
    mkext.py ext0 <in.adf> <out.adf> [raw]   the same as "UAE--ADF", the older
                                             one (with 'raw': each track's
                                             MFM after its first $4489, that
                                             word as the track's sync)
    mkext.py protect <out-dir>               proteccion.adf (UAE-1ADF),
                                             proteccion-old.adf (UAE--ADF)
                                             and proteccion-plain.adf (an
                                             ordinary ADF, where it fails)

proteccion's bootblock reads track 2 (cylinder 1, side 0) through the
disk DMA itself, with the sync word $8914 instead of AmigaDOS's $4489, as
a copy protection does, and checks the 16 words after it: the screen goes
green when they are right, red when they are not, blue when the read never
ends. Only an extended ADF can hold that track; on the ordinary ADF the
drive finds no $8914 and the screen goes blue.

The formats (WinUAE's disk.cpp): "UAE-1ADF", 2 bytes reserved, the number
of tracks (2 bytes), then 12 bytes a track: 2 reserved (the second one the
revolutions - 1), the type (2 bytes: 0 AmigaDOS, 1 raw MFM), the bytes
kept (4), the track's length in bits (4); the tracks' data after the
table. "UAE--ADF": 160 entries of 4 bytes, the sync word (0: an AmigaDOS
track of 11 sectors) and the bytes kept; a raw track is its sync word and
then those bytes.

Our own code (the repository's MIT licence); m68kasm.py assembles the
bootblock.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from m68kasm import Asm  # noqa: E402
from mkdemo import bootblock  # noqa: E402

TRACKS = 160
SECTORS = 11
TRACK_WORDS = 6334          # a turn at 300 rpm, 2 us cells (what the core makes)
GAP_WORDS = TRACK_WORDS - SECTORS * 544


class Mfm:
    """MFM words with their clock bits (a 1 bit's neighbours get none)."""

    def __init__(self):
        self.words = []
        self.last = 0       # the last data bit written

    def raw(self, w):
        self.words.append(w & 0xFFFF)
        self.last = w & 1

    def long(self, v):
        """A long of AmigaDOS's split (its data in the bits 0x55555555):
        the clock bits put in between, 32 bits of MFM."""
        v &= 0x55555555
        out = v
        for i in range(15, -1, -1):
            b = (v >> (2 * i)) & 1
            if b == 0 and self.last == 0:
                out |= 1 << (2 * i + 1)
            self.last = b
        self.words.append(out >> 16)
        self.words.append(out & 0xFFFF)


def odd_even(longs):
    """AmigaDOS's split: the odd bits of every long, then the even ones."""
    return [(v >> 1) & 0x55555555 for v in longs] + [v & 0x55555555 for v in longs]


def checksum(longs):
    s = 0
    for v in longs:
        s ^= v
    return s & 0x55555555


def dos_track(track, data):
    """A track's 11 sectors as AmigaDOS writes them, the gap first."""
    m = Mfm()
    for _ in range(GAP_WORDS):
        m.raw(0xAAAA)
    for s in range(SECTORS):
        m.raw(0xAAAA)
        m.raw(0xAAAA)
        m.raw(0x4489)
        m.raw(0x4489)
        m.last = 1
        info = (0xFF << 24) | (track << 16) | (s << 8) | (SECTORS - s)
        label = [0, 0, 0, 0]
        sec = data[s * 512:(s + 1) * 512]
        body = [int.from_bytes(sec[i:i + 4], 'big') for i in range(0, 512, 4)]
        hdr = odd_even([info]) + odd_even(label)
        for v in hdr:
            m.long(v)
        for v in odd_even([checksum(hdr)]):
            m.long(v)
        enc = odd_even(body)
        for v in odd_even([checksum(enc)]):
            m.long(v)
        for v in enc:
            m.long(v)
    assert len(m.words) == TRACK_WORDS, len(m.words)
    return b''.join(w.to_bytes(2, 'big') for w in m.words)


def ext1(adf, raw, special=None):
    """An ADF as UAE-1ADF; special: {track: raw MFM bytes} kept as they are."""
    special = special or {}
    entries, blobs = [], []
    for t in range(TRACKS):
        sectors = adf[t * SECTORS * 512:(t + 1) * SECTORS * 512]
        if t in special:
            blob = special[t]
            entries.append((1, len(blob), len(blob) * 8))
        elif raw:
            blob = dos_track(t, sectors)
            entries.append((1, len(blob), len(blob) * 8))
        else:
            blob = sectors
            entries.append((0, len(blob), len(blob) * 8))
        blobs.append(blob)
    out = bytearray(b'UAE-1ADF' + b'\0\0' + TRACKS.to_bytes(2, 'big'))
    for typ, n, bits in entries:
        out += b'\0\0' + typ.to_bytes(2, 'big') + n.to_bytes(4, 'big') + bits.to_bytes(4, 'big')
    for b in blobs:
        out += b
    return bytes(out)


def ext0(adf, raw, special=None):
    """An ADF as UAE--ADF; special: {track: (sync, bytes after it)}."""
    special = special or {}
    entries, blobs = [], []
    for t in range(TRACKS):
        sectors = adf[t * SECTORS * 512:(t + 1) * SECTORS * 512]
        if t in special:
            sync, blob = special[t]
        elif raw:
            mfm = dos_track(t, sectors)
            at = mfm.index(b'\x44\x89')
            sync, blob = 0x4489, mfm[at + 2:] + mfm[:at]
        else:
            sync, blob = 0, sectors
        entries.append((sync, len(blob)))
        blobs.append(blob)
    out = bytearray(b'UAE--ADF')
    for sync, n in entries:
        out += sync.to_bytes(2, 'big') + n.to_bytes(2, 'big')
    for b in blobs:
        out += b
    return bytes(out)


# The bootblock: track 2 read through the DMA with sync $8914, its first 16
# words compared with PATTERN; COLOR00 says how it went.
PATTERN = [0x5124, 0x2A49, 0x4A52, 0x9249, 0x2492, 0x4925, 0x5292, 0x2A54,
           0x1249, 0x4892, 0x2925, 0x5249, 0x2252, 0x4A49, 0x2A92, 0x5125]
WORDS = 64

SRC = r"""
start:
    move.l  #1024,d0
    move.l  #$10002,d1              ; MEMF_CHIP | MEMF_CLEAR
    jsr     -198(a6)                ; AllocMem
    tst.l   d0
    bne.s   .got
    moveq   #-1,d0
    rts
.got:
    move.l  d0,a5                   ; the buffer
    lea     $dff000,a4
    move.w  #$7fff,$9a(a4)          ; no interrupts: the machine is ours
    move.w  #$0180,$96(a4)          ; no bitplanes, no copper: COLOR00 alone
    move.w  #$8210,$96(a4)          ; DMA on, the disk's on
    move.w  #$0888,$180(a4)         ; grey while it works

    ; DF0: the motor on, selected; side 0 (bit 2 high), outward
    move.b  #$ff,$bfd100
    move.b  #$7f,$bfd100
    move.b  #$77,$bfd100
    move.l  #200000,d2
.rdy:
    btst    #5,$bfe001              ; DSKRDY low: up to speed
    beq.s   .ready
    subq.l  #1,d2
    bne.s   .rdy
.ready:
    ; to cylinder 0 first (TK0 low), then one step in: cylinder 1
    move.w  #100,d3
.out:
    btst    #4,$bfe001
    beq.s   .at0
    move.b  #$76,$bfd100            ; outward, step low
    move.b  #$77,$bfd100
    bsr     wait
    dbf     d3,.out
.at0:
    move.b  #$75,$bfd100            ; inward
    move.b  #$74,$bfd100            ; step
    move.b  #$75,$bfd100
    bsr     wait
    bsr     wait
    bsr     wait

    ; the read: sync $8914, MFM precomp off, word sync, 2 us cells
    move.w  #$8914,$7e(a4)
    move.w  #$7f00,$9e(a4)
    move.w  #$9500,$9e(a4)
    move.l  a5,$20(a4)
    move.w  #$0002,$9c(a4)          ; DSKBLK cleared
    move.w  #$4000,$24(a4)
    move.w  #$8000+WORDS,$24(a4)
    move.w  #$8000+WORDS,$24(a4)
    move.l  #2000000,d2
.blk:
    move.w  $1e(a4),d0
    btst    #1,d0
    bne.s   .done
    subq.l  #1,d2
    bne.s   .blk
    move.w  #$000f,d7               ; blue: never ended
    bra.s   .show
.done:
    move.w  #$4000,$24(a4)
    lea     pattern(pc),a0
    move.l  a5,a1
    moveq   #15,d3
    move.w  #$00f0,d7               ; green unless a word differs
.cmp:
    move.w  (a0)+,d0
    cmp.w   (a1)+,d0
    beq.s   .same
    move.w  #$0f00,d7               ; red
.same:
    dbf     d3,.cmp
.show:
    move.w  d7,$180(a4)
    bra.s   .show

wait:                               ; some 3 ms
    move.w  #2500,d0
.w:
    dbf     d0,.w
    rts

pattern:
"""


def protect(out):
    src = 'WORDS equ %d\n' % WORDS + SRC + '    dc.w ' + ','.join('$%04x' % w for w in PATTERN) + '\n'
    code = Asm(0).assemble(src)
    adf = bytearray(bootblock(code) + bytes(901120 - 1024))
    # track 2: a gap, the sync, the pattern, then filler, a turn long
    words = [0xAAAA] * 200 + [0x8914] + PATTERN
    words += [0xAAAA] * (TRACK_WORDS - len(words))
    track2 = b''.join(w.to_bytes(2, 'big') for w in words)
    after = b''.join(w.to_bytes(2, 'big') for w in words[201:] + words[:200])
    os.makedirs(out, exist_ok=True)
    for name, data in (('proteccion.adf', ext1(adf, False, {2: track2})),
                       ('proteccion-old.adf', ext0(adf, False, {2: (0x8914, after)})),
                       ('proteccion-plain.adf', bytes(adf))):
        with open(os.path.join(out, name), 'wb') as f:
            f.write(data)
        print('%s: %d bytes' % (name, len(data)))
    print('bootblock: %d bytes of code' % len(code))


def main():
    a = sys.argv[1:]
    if len(a) >= 2 and a[0] == 'protect':
        protect(a[1])
        return
    if len(a) >= 3 and a[0] in ('ext1', 'ext0'):
        adf = open(a[1], 'rb').read()
        if len(adf) != 901120:
            raise SystemExit('%s: %d bytes is not a double density ADF' % (a[1], len(adf)))
        raw = len(a) > 3 and a[3] == 'raw'
        data = (ext1 if a[0] == 'ext1' else ext0)(adf, raw)
        with open(a[2], 'wb') as f:
            f.write(data)
        print('%s: %d bytes' % (a[2], len(data)))
        return
    raise SystemExit(__doc__)


if __name__ == '__main__':
    main()
