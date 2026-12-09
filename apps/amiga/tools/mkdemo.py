#!/usr/bin/env python3
"""The app's own test disks: a bootblock that takes the Amiga over.

    mkdemo.py <out-dir>

Writes:
  pintar.adf   a paint program: a pointer (sprite 0) that follows the mouse,
               the left button paints, the right one clears; colour bars
               that the blitter keeps moving and a copper gradient behind.
               For trying the mouse (the finger, the simulator's mouse) and
               for the screenshots.
  carga.adf    the same at full load, for the speed test: five bitplanes
               scrolled by the blitter every frame, a copper move on every
               line, four sound channels, and the 68000 running flat out
               (EOR and MULU over a bitplane) until the frame's end.

Both run with Kickstart 1.3 and later and with AROS. They are our own code
(the repository's MIT licence), made with m68kasm.py; no Amiga software is
needed to build them.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from m68kasm import Asm  # noqa: E402

SRC = r"""
; The memory we take from exec (chip, cleared): the copper list, the
; sprite, the sound, a variable, then five bitplanes
PLANE       equ 10240
COP         equ $0
SPR         equ $800
SND         equ $900
VAR         equ $940
PLANES      equ $1000
PL4         equ PLANES+4*PLANE
PLEND       equ PLANES+5*PLANE
MEMSIZE     equ PLEND

start:
    move.l  #MEMSIZE,d0
    move.l  #$10002,d1              ; MEMF_CHIP | MEMF_CLEAR
    jsr     -198(a6)                ; AllocMem
    tst.l   d0
    bne.s   .got
    moveq   #-1,d0
    rts
.got:
    move.l  d0,a5
    lea     $dff000,a4
    move.w  #$7fff,$9a(a4)          ; no interrupts, no DMA: the machine is ours
    move.w  #$7fff,$96(a4)
    move.w  #$7fff,$9c(a4)

; planes 1-4: vertical bars (plane k: bytes alternating every 2^(k-1))
    lea     PLANES+PLANE(a5),a0
    moveq   #0,d2
.pl:
    move.w  #255,d3
.row:
    moveq   #0,d1
.byte:
    move.w  d1,d0
    lsr.w   d2,d0
    andi.w  #1,d0
    neg.b   d0
    move.b  d0,(a0)+
    addq.w  #1,d1
    cmpi.w  #40,d1
    bne.s   .byte
    dbf     d3,.row
    addq.w  #1,d2
    cmpi.w  #4,d2
    bne.s   .pl

; the copper list: the plane pointers, sprite 0, a colour 0 per line
    lea     COP(a5),a0
    move.l  a5,d0
    addi.l  #PLANES,d0
    move.w  #$e0,d1
    moveq   #4,d2
.bp:
    move.w  d1,(a0)+
    swap    d0
    move.w  d0,(a0)+
    swap    d0
    addq.w  #2,d1
    move.w  d1,(a0)+
    move.w  d0,(a0)+
    addq.w  #2,d1
    addi.l  #PLANE,d0
    dbf     d2,.bp
    lea     SPR(a5),a1
    move.l  a1,d0
    move.w  #$120,(a0)+
    swap    d0
    move.w  d0,(a0)+
    swap    d0
    move.w  #$122,(a0)+
    move.w  d0,(a0)+
    move.w  #$2c07,d1
    move.w  #210,d2
    moveq   #0,d3
.rb:
    move.w  d1,(a0)+
    move.w  #$fffe,(a0)+
    move.w  #$180,(a0)+
    move.w  d3,d0
    lsr.w   #3,d0
    andi.w  #15,d0
    move.w  d0,(a0)+
    addi.w  #$100,d1
    addq.w  #1,d3
    dbf     d2,.rb
    move.l  #$fffffffe,(a0)+

; sprite 0: the pointer
    lea     SPR(a5),a0
    lea     arrow(pc),a1
    clr.l   (a0)+
    moveq   #15,d2
.sp:
    move.l  (a1)+,(a0)+
    dbf     d2,.sp
    clr.l   (a0)+

; a square wave of 32 bytes for the sound
    lea     SND(a5),a0
    moveq   #3,d2
.s1:
    move.l  #$30303030,(a0)+
    dbf     d2,.s1
    moveq   #3,d2
.s2:
    move.l  #$d0d0d0d0,(a0)+
    dbf     d2,.s2
    move.w  flags(pc),d0
    btst    #2,d0
    beq.s   .noaud
    lea     SND(a5),a1
    move.l  a1,d0
    lea     $a0(a4),a0
    lea     periods(pc),a2
    moveq   #3,d2
.au:
    move.l  d0,(a0)
    move.w  #16,4(a0)
    move.w  (a2)+,6(a0)
    move.w  #10,8(a0)
    lea     16(a0),a0
    dbf     d2,.au
.noaud:

; the colours: odd ones white (plane 0 is the paint), even ones a ramp
    lea     $180(a4),a0
    moveq   #0,d2
.pal:
    btst    #0,d2
    bne.s   .white
    move.w  d2,d0
    lsr.w   #1,d0
    move.w  d0,d1
    lsl.w   #8,d1
    eori.w  #15,d0
    or.w    d1,d0
    ori.w   #$050,d0
    bra.s   .setc
.white:
    move.w  #$fff,d0
.setc:
    move.w  d0,(a0)+
    addq.w  #1,d2
    cmpi.w  #32,d2
    bne.s   .pal
    move.w  #$fff,$1a2(a4)
    move.w  #$000,$1a4(a4)
    move.w  #$f40,$1a6(a4)

; the display: lores 320 x 256, five planes, sprites in front
    move.w  #$2c81,$8e(a4)
    move.w  #$2cc1,$90(a4)
    move.w  #$38,$92(a4)
    move.w  #$d0,$94(a4)
    move.w  #$5200,$100(a4)
    clr.w   $102(a4)
    move.w  #$24,$104(a4)
    clr.w   $108(a4)
    clr.w   $10a(a4)
    lea     COP(a5),a0
    move.l  a0,$80(a4)
    move.w  d0,$88(a4)
    move.w  #$ff00,$34(a4)          ; POTGO: the right button readable
    move.w  #$83ef,d0               ; DMA: planes, copper, blitter, sprites, sound
    move.w  flags(pc),d1
    btst    #2,d1
    bne.s   .dm
    andi.w  #$fff0,d0
.dm:
    move.w  d0,$96(a4)

    move.w  $a(a4),d0               ; the mouse's counters now
    move.b  d0,d6
    lsr.w   #8,d0
    move.b  d0,d7
    move.w  #160,d4
    move.w  #128,d5
    move.l  a5,a3
    adda.l  #PL4,a3

main:
.w1:
    move.l  4(a4),d0                ; wait for line 300
    andi.l  #$1ff00,d0
    cmpi.l  #$12c00,d0
    bne.s   .w1
.w2:
    move.l  4(a4),d0
    andi.l  #$1ff00,d0
    cmpi.l  #$12c00,d0
    beq.s   .w2

; the mouse: the counters' change, the position kept on the screen
    move.w  $a(a4),d0
    move.b  d0,d1
    sub.b   d6,d1
    move.b  d0,d6
    ext.w   d1
    add.w   d1,d4
    lsr.w   #8,d0
    move.b  d0,d1
    sub.b   d7,d1
    move.b  d0,d7
    ext.w   d1
    add.w   d1,d5
    tst.w   d4
    bge.s   .x1
    moveq   #0,d4
.x1:
    cmpi.w  #319,d4
    ble.s   .x2
    move.w  #319,d4
.x2:
    tst.w   d5
    bge.s   .y1
    moveq   #0,d5
.y1:
    cmpi.w  #253,d5
    ble.s   .y2
    move.w  #253,d5
.y2:

; the pointer there
    lea     SPR(a5),a0
    move.w  d5,d0
    addi.w  #$2c,d0                 ; vstart
    move.w  d4,d1
    addi.w  #$80,d1                 ; hstart
    move.w  d0,d2
    lsl.w   #8,d2
    move.w  d1,d3
    lsr.w   #1,d3
    andi.w  #$ff,d3
    or.w    d3,d2
    move.w  d2,(a0)
    move.w  d0,d2
    addi.w  #16,d2                  ; vstop
    move.w  d2,d3
    lsl.w   #8,d3
    lsr.w   #7,d2
    andi.w  #2,d2
    or.w    d2,d3
    move.w  d0,d2
    lsr.w   #6,d2
    andi.w  #4,d2
    or.w    d2,d3
    andi.w  #1,d1
    or.w    d1,d3
    move.w  d3,2(a0)

; the left button paints a 3 x 3 dot into plane 0
    btst    #6,$bfe001
    bne.s   .nopaint
    move.w  d5,d0
    mulu    #40,d0
    move.w  d4,d1
    lsr.w   #4,d1
    add.w   d1,d1
    add.w   d1,d0
    lea     PLANES(a5),a0
    adda.l  d0,a0
    move.l  #$e0000000,d1
    move.w  d4,d2
    andi.w  #15,d2
    lsr.l   d2,d1
    or.l    d1,(a0)
    or.l    d1,40(a0)
    or.l    d1,80(a0)
.nopaint:

; the right button clears it, with the blitter
    btst    #2,$16(a4)
    bne.s   .noclear
    bsr.w   blitwait
    move.l  #$01000000,$40(a4)
    lea     PLANES(a5),a0
    move.l  a0,$54(a4)
    clr.w   $66(a4)
    move.w  #$4014,$58(a4)
.noclear:

; the blitter: plane n XOR (plane n-1 shifted one pixel) for planes 2-4
    move.w  flags(pc),d0
    btst    #1,d0
    beq.s   .noblit
    lea     PLANES+PLANE(a5),a0
    moveq   #2,d2
.bl:
    bsr.w   blitwait
    move.w  #$1b5a,$40(a4)
    clr.w   $42(a4)
    move.l  #$ffffffff,$44(a4)
    move.l  a0,$50(a4)
    lea     PLANE(a0),a1
    move.l  a1,$48(a4)
    move.l  a1,$54(a4)
    clr.w   $64(a4)
    clr.w   $60(a4)
    clr.w   $66(a4)
    move.w  blitsize(pc),$58(a4)
    move.l  a1,a0
    dbf     d2,.bl
.noblit:

; the 68000 flat out until line 280: EOR and MULU over plane 4
    move.w  flags(pc),d0
    btst    #0,d0
    beq.w   main
    move.l  VAR(a5),d3
.cpu:
    moveq   #31,d2
.c1:
    eor.l   d3,(a3)+
    rol.l   #3,d3
    addq.l  #1,d3
    mulu    d2,d1
    dbf     d2,.c1
    move.l  a5,a0
    adda.l  #PLEND,a0
    cmpa.l  a0,a3
    bcs.s   .c2
    move.l  a5,a3
    adda.l  #PL4,a3
.c2:
    move.l  4(a4),d0
    andi.l  #$1ff00,d0
    cmpi.l  #$11800,d0
    bcs.s   .cpu
    cmpi.l  #$12c00,d0
    bcc.s   .cpu
    move.l  d3,VAR(a5)
    bra.w   main

blitwait:
    btst    #6,2(a4)
.bw:
    btst    #6,2(a4)
    bne.s   .bw
    rts

flags:
    dc.w    FLAGS
blitsize:
    dc.w    BLITSIZE
periods:
    dc.w    428,339,285,214
arrow:
    dc.w    $8000,$8000, $c000,$c000, $e000,$e000, $f000,$f000
    dc.w    $f800,$f800, $fc00,$fc00, $fe00,$fe00, $f800,$f800
    dc.w    $d800,$d800, $8c00,$8c00, $0c00,$0c00, $0600,$0600
    dc.w    $0600,$0600, $0000,$0000, $0000,$0000, $0000,$0000
"""


def bootblock(code):
    if len(code) > 1024 - 12:
        raise SystemExit('the bootblock code is %d bytes, more than 1012' % len(code))
    bb = bytearray(1024)
    bb[0:4] = b'DOS\x00'
    bb[8:12] = (880).to_bytes(4, 'big')
    bb[12:12 + len(code)] = code
    s = 0
    for i in range(0, 1024, 4):
        s += int.from_bytes(bb[i:i + 4], 'big')
        if s > 0xffffffff:
            s = (s + 1) & 0xffffffff
    bb[4:8] = ((~s) & 0xffffffff).to_bytes(4, 'big')
    return bytes(bb)


def disk(flags, blitsize):
    src = 'FLAGS equ %d\nBLITSIZE equ %d\n' % (flags, blitsize) + SRC
    code = Asm(0).assemble(src)
    return bootblock(code) + bytes(901120 - 1024), len(code)


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else '.'
    os.makedirs(out, exist_ok=True)
    # flags: bit 0 the 68000 flat out, bit 1 the blitter, bit 2 the sound
    for name, flags, size in (('pintar.adf', 2, (64 << 6) | 20), ('carga.adf', 7, (256 << 6) | 20)):
        data, n = disk(flags, size)
        with open(os.path.join(out, name), 'wb') as f:
            f.write(data)
        print('%s: %d bytes of code' % (name, n))


if __name__ == '__main__':
    main()
