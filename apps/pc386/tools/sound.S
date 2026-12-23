/*
 * P4OS - PC 386: SOUND.COM, half a second of each: the speaker at 440 Hz, the
 * AdLib at about 440, the Sound Blaster at 500 (8-bit, by DMA 1, 8000 Hz) and
 * at 1000 (16-bit, by DMA 5, 22050 Hz). It says S A B W as it goes, then OK.
 */
    .code16
    .text
    .globl _start
    .org 0x100
_start:
    cld
    mov $'S', %al
    call say
    mov $0xB6, %al
    out %al, $0x43
    mov $2712, %ax              /* 1193182 / 440 */
    out %al, $0x42
    mov %ah, %al
    out %al, $0x42
    in $0x61, %al
    or $3, %al
    out %al, $0x61
    call half
    in $0x61, %al
    and $0xFC, %al
    out %al, $0x61
    call quiet

    mov $'A', %al
    call say
    mov $fm, %si
1:  lodsw
    test %ax, %ax
    jz 2f
    call opl
    jmp 1b
2:  call half
    mov $0x11B0, %ax            /* key off */
    call opl
    call quiet

    mov $'B', %al
    call say
    call reset
    mov $buf, %di               /* 4000 samples, 16 a turn */
    mov $4000, %cx
    xor %bx, %bx
3:  mov $0xC0, %al
    test $8, %bl
    jz 4f
    mov $0x40, %al
4:  stosb
    inc %bx
    loop 3b
    call phys                   /* DL:AX the buffer's, DMA 1 */
    push %ax
    mov $5, %al
    out %al, $0x0A
    out %al, $0x0C
    mov $0x49, %al              /* single, read, channel 1 */
    out %al, $0x0B
    pop %ax
    out %al, $0x02
    mov %ah, %al
    out %al, $0x02
    mov %dl, %al
    out %al, $0x83
    mov $3999, %ax
    out %al, $0x03
    mov %ah, %al
    out %al, $0x03
    mov $1, %al
    out %al, $0x0A
    mov $0xD1, %al
    call dsp
    mov $0x40, %al              /* 1000000 / 8000 */
    call dsp
    mov $131, %al
    call dsp
    mov $0x14, %al
    call dsp
    mov $0x9F, %al
    call dsp
    mov $0x0F, %al
    call dsp
    call half
    call quiet

    mov $'W', %al
    call say
    call reset
    mov $buf, %di               /* 11000 samples, 22 a turn */
    mov $11000, %cx
    xor %bx, %bx
5:  mov $0x3000, %ax
    cmp $11, %bx
    jb 6f
    mov $0xD000, %ax
6:  stosw
    inc %bx
    cmp $22, %bx
    jb 7f
    xor %bx, %bx
7:  loop 5b
    call phys                   /* DMA 5: words */
    push %dx
    shr $1, %dl
    rcr $1, %ax
    push %ax
    mov $5, %al
    out %al, $0xD4
    out %al, $0xD8
    mov $0x49, %al
    out %al, $0xD6
    pop %ax
    out %al, $0xC4
    mov %ah, %al
    out %al, $0xC4
    pop %dx
    mov %dl, %al
    and $0xFE, %al
    out %al, $0x8B
    mov $10999, %ax
    out %al, $0xC6
    mov %ah, %al
    out %al, $0xC6
    mov $1, %al
    out %al, $0xD4
    mov $0x41, %al              /* 22050 Hz */
    call dsp
    mov $0x56, %al
    call dsp
    mov $0x22, %al
    call dsp
    mov $0xB0, %al              /* 16-bit, once, signed mono */
    call dsp
    mov $0x10, %al
    call dsp
    mov $0xF7, %al
    call dsp
    mov $0x2A, %al
    call dsp
    call half
    call quiet
    mov $'O', %al
    call say
    mov $'K', %al
    call say
    ret

say:mov %al, %dl
    mov $2, %ah
    int $0x21
    ret
half:
    mov $9, %cx
    jmp 1f
quiet:
    mov $4, %cx
1:  push %cx                    /* CX ticks */
    xor %ah, %ah
    int $0x1A
    mov %dx, %si
    pop %cx
2:  push %cx
    xor %ah, %ah
    int $0x1A
    pop %cx
    sub %si, %dx
    cmp %cx, %dx
    jb 2b
    ret
opl:mov $0x388, %dx             /* AH into register AL */
    out %al, %dx
    mov $6, %cx
1:  in %dx, %al
    loop 1b
    inc %dx
    mov %ah, %al
    out %al, %dx
    dec %dx
    mov $35, %cx
2:  in %dx, %al
    loop 2b
    ret
dsp:push %ax
    mov $0x22C, %dx
1:  in %dx, %al
    test $0x80, %al
    jnz 1b
    pop %ax
    out %al, %dx
    ret
reset:
    mov $0x226, %dx
    mov $1, %al
    out %al, %dx
    mov $100, %cx
1:  in %dx, %al
    loop 1b
    xor %al, %al
    out %al, %dx
    mov $0x22E, %dx
2:  in %dx, %al
    test $0x80, %al
    jz 2b
    mov $0x22A, %dx
    in %dx, %al
    ret
phys:
    mov %ds, %ax
    mov $16, %bx
    mul %bx
    add $buf, %ax
    adc $0, %dx
    ret
fm: .word 0x0120, 0x0123, 0x1040, 0x0043, 0xF060, 0xF063, 0x7780, 0x7783, 0x41A0, 0x32B0, 0
    .balign 16
buf:
