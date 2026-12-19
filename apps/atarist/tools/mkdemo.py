#!/usr/bin/env python3
"""The app's own test disk: an Atari ST floppy with a program of ours.

    mkdemo.py <out-dir>

Writes demo.st, a 720 KB double-sided disk (80 tracks, 9 sectors, FAT12)
that TOS and EmuTOS read, with:

  MUSICA.PRG   colour bars in low resolution (its own palette) and a tune
               on two of the YM2149's three channels, until a key is
               pressed; in medium or high resolution, the text alone. For
               trying the disk, the keyboard and the sound, and for the
               screenshots.
  LEEME.TXT    what the disk is (the desktop's Show shows it).

Our own code (the repository's MIT licence), made with m68kasm.py; no Atari
software is needed to build it.
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from m68kasm import Asm  # noqa: E402

TRAP1, TRAP13, TRAP14 = "dc.w $4E41", "dc.w $4E4D", "dc.w $4E4E"


def period(note):
    """A note (MIDI number) as the YM2149's tone period at 2 MHz."""
    f = 440.0 * 2 ** ((note - 69) / 12.0)
    return int(round(125000.0 / f))


def tune():
    """An arpeggio of our own over a bass line: (melody, bass, frames)."""
    C3, A2, F2, G2 = 48, 45, 41, 43
    bars = [
        (C3, [72, 76, 79, 84, 83, 79, 76, 79]),
        (A2, [69, 72, 76, 81, 79, 76, 72, 76]),
        (F2, [65, 69, 72, 77, 76, 72, 69, 72]),
        (G2, [67, 71, 74, 79, 77, 74, 71, 74]),
    ]
    out = []
    for bass, notes in bars * 2:
        for n in notes:
            out.append((period(n), period(bass), 9))
    return out


SRC = r"""
start:
        ; the palette as it was, kept
        lea     oldpal(pc),a3
        moveq   #0,d3
.sv:    move.w  #-1,-(sp)
        move.w  d3,-(sp)
        move.w  #7,-(sp)            ; Setcolor(n, -1)
        TRAP14
        addq.l  #6,sp
        move.w  d0,(a3)+
        addq.w  #1,d3
        cmp.w   #16,d3
        bne.s   .sv
        pea     cls(pc)             ; the screen cleared, no cursor
        move.w  #9,-(sp)            ; Cconws
        TRAP1
        addq.l  #6,sp
        move.w  #4,-(sp)            ; Getrez
        TRAP14
        addq.l  #2,sp
        tst.w   d0
        bne     words
        ; low resolution: our palette, then 16 bars of 10 lines under the title
        pea     pal(pc)
        move.w  #6,-(sp)            ; Setpalette
        TRAP14
        addq.l  #6,sp
        move.w  #3,-(sp)            ; Logbase
        TRAP14
        addq.l  #2,sp
        move.l  d0,a0
        adda.l  #6400,a0            ; line 40
        moveq   #0,d1
.bar:   moveq   #9,d2
.line:  moveq   #19,d3
.grp:   moveq   #0,d4
.pl:    btst    d4,d1
        beq.s   .z
        move.w  #-1,(a0)+
        bra.s   .n
.z:     clr.w   (a0)+
.n:     addq.w  #1,d4
        cmp.w   #4,d4
        bne.s   .pl
        dbf     d3,.grp
        dbf     d2,.line
        addq.w  #1,d1
        cmp.w   #16,d1
        bne.s   .bar
words:  pea     title(pc)
        move.w  #9,-(sp)            ; Cconws
        TRAP1
        addq.l  #6,sp
play:   lea     song(pc),a4
.note:  move.w  (a4)+,d5            ; channel A's period (0: the end, again)
        beq.s   play
        move.w  (a4)+,d6            ; channel B's
        move.w  (a4)+,d7            ; frames
        lea     cur(pc),a0
        move.w  d5,(a0)
        move.w  d6,2(a0)
        pea     ymset(pc)
        move.w  #38,-(sp)           ; Supexec
        TRAP14
        addq.l  #6,sp
.wait:  move.w  #37,-(sp)           ; Vsync
        TRAP14
        addq.l  #2,sp
        move.w  #11,-(sp)           ; Cconis: a key?
        TRAP1
        addq.l  #2,sp
        tst.w   d0
        bne.s   quit
        subq.w  #1,d7
        bne.s   .wait
        bra.s   .note
quit:   move.w  #8,-(sp)            ; Cnecin: the key read
        TRAP1
        addq.l  #2,sp
        pea     ymoff(pc)
        move.w  #38,-(sp)           ; Supexec
        TRAP14
        addq.l  #6,sp
        pea     oldpal(pc)
        move.w  #6,-(sp)            ; Setpalette: as it was
        TRAP14
        addq.l  #6,sp
        pea     bye(pc)
        move.w  #9,-(sp)            ; Cconws
        TRAP1
        addq.l  #6,sp
        clr.w   -(sp)               ; Pterm0
        TRAP1

; (supervisor) the two channels' periods and volumes, the mixer's tones A and B
ymset:  lea     $8800.w,a0
        lea     cur(pc),a1
        move.w  (a1),d0
        move.b  #0,(a0)
        move.b  d0,2(a0)
        lsr.w   #8,d0
        move.b  #1,(a0)
        move.b  d0,2(a0)
        move.w  2(a1),d0
        move.b  #2,(a0)
        move.b  d0,2(a0)
        lsr.w   #8,d0
        move.b  #3,(a0)
        move.b  d0,2(a0)
        move.b  #7,(a0)
        move.b  (a0),d1
        andi.b  #$C0,d1
        ori.b   #$3C,d1
        move.b  d1,2(a0)
        move.b  #8,(a0)
        move.b  #13,2(a0)
        move.b  #9,(a0)
        move.b  #11,2(a0)
        rts

ymoff:  lea     $8800.w,a0
        move.b  #8,(a0)
        move.b  #0,2(a0)
        move.b  #9,(a0)
        move.b  #0,2(a0)
        rts

pal:    dc.w    $000,$700,$720,$740,$760,$770,$470,$070,$072,$074,$077,$047,$007,$407,$707,$777
cls:    dc.b    27,"E",27,"f",0
title:  dc.b    27,"Y",32,34,"P4OS  -  Atari ST",13,10
        dc.b    27,"Y",34,34,"The YM2149 plays. Any key quits.",0
bye:    dc.b    27,"E",27,"e",0
        even
cur:    dc.w    0,0
oldpal: ds.w    16
song:
"""


def program():
    src = SRC.replace("TRAP14", TRAP14).replace("TRAP13", TRAP13).replace("TRAP1\n", TRAP1 + "\n")
    rows = ["        dc.w    %d,%d,%d" % t for t in tune()]
    src += "\n".join(rows) + "\n        dc.w    0\n"
    code = Asm(0).assemble(src)
    if len(code) % 2:
        code += b"\0"
    # a GEMDOS program: its header, the text, no data or bss, no relocation
    # (the code is position independent)
    head = struct.pack(">HIIIIIIH", 0x601A, len(code), 0, 0, 0, 0, 0, 0)
    return head + code + struct.pack(">I", 0)


TEXT = b"""P4OS - Atari ST: the app's own test disk.\r
\r
MUSICA.PRG draws colour bars (in low resolution) and plays a\r
tune on the YM2149 until a key is pressed.\r
\r
Made with the app's tools/mkdemo.py, MIT licence.\r
"""


def fat12_disk(files):
    """A 720 KB disk: 2 sectors a cluster, 2 FATs of 3 sectors, 112 root entries."""
    spt, heads, tracks = 9, 2, 80
    total = spt * heads * tracks
    img = bytearray(total * 512)
    boot = bytearray(512)
    boot[0:2] = b"\x60\x38"                             # BRA (not executable: no $1234 sum)
    boot[2:8] = b"P4OS  "
    boot[8:11] = b"\x12\x34\x56"                        # serial
    struct.pack_into("<HBHBHHBHHH", boot, 11, 512, 2, 1, 2, 112, total, 0xF9, 3, spt, heads)
    img[0:512] = boot
    fat = bytearray(3 * 512)
    fat[0:3] = b"\xF9\xFF\xFF"
    root = bytearray(7 * 512)
    data0 = 1 + 2 * 3 + 7                                # first data sector (cluster 2)
    cl = 2

    def set_fat(n, v):
        o = n * 3 // 2
        if n & 1:
            fat[o] = (fat[o] & 0x0F) | ((v << 4) & 0xF0)
            fat[o + 1] = (v >> 4) & 0xFF
        else:
            fat[o] = v & 0xFF
            fat[o + 1] = (fat[o + 1] & 0xF0) | ((v >> 8) & 0x0F)

    date = ((2026 - 1980) << 9) | (12 << 5) | 19
    time = (12 << 11)
    for i, (name, data) in enumerate(files):
        base, ext = name.split(".")
        nclusters = max(1, (len(data) + 1023) // 1024)
        first = cl
        for k in range(nclusters):
            set_fat(cl + k, 0xFFF if k == nclusters - 1 else cl + k + 1)
            sec = data0 + (cl + k - 2) * 2
            chunk = data[k * 1024:(k + 1) * 1024]
            img[sec * 512:sec * 512 + len(chunk)] = chunk
        cl += nclusters
        e = base.ljust(8).encode() + ext.ljust(3).encode() + b"\x00" + b"\0" * 10
        e += struct.pack("<HHHI", time, date, first, len(data))
        root[i * 32:(i + 1) * 32] = e
    root[len(files) * 32:len(files) * 32 + 11] = b"P4OS DEMO  "
    root[len(files) * 32 + 11] = 0x08                    # the volume's name
    img[512:512 + 1536] = fat
    img[512 + 1536:512 + 3072] = fat
    img[(1 + 6) * 512:(1 + 6 + 7) * 512] = root
    return bytes(img)


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    prg = program()
    disk = fat12_disk([("MUSICA.PRG", prg), ("LEEME.TXT", TEXT)])
    with open(os.path.join(out, "demo.st"), "wb") as f:
        f.write(disk)
    print("demo.st: MUSICA.PRG %d bytes" % len(prg))


if __name__ == "__main__":
    main()
