/* The disks the app makes: the first sector (one FAT16 partition) and the
 * partition's own. Neither has a system: while there is none they give the
 * turn to the next thing the BIOS boots (INT 18h), which is the CD. */
.code16
.text
.globl _start
_start:
    cli
    xorw %ax, %ax
    movw %ax, %ss
    movw $0x7c00, %sp
    movw %ax, %ds
    movw %ax, %es
    sti
    cld
    movw $0x7c00, %si
    movw $0x600, %di
    movw $256, %cx
    rep movsw
    ljmp $0, $(0x600 + go - _start)
go: movw $0x7be, %si
    cmpb $0x80, (%si)
    jne none
    movw (%si), %dx
    movw 2(%si), %cx
    movw $0x7c00, %bx
    movw $0x0201, %ax
    int $0x13
    jc none
    cmpw $0xaa55, 0x7dfe
    jne none
    ljmp $0, $0x7c00
none:
    int $0x18
1:  hlt
    jmp 1b
    .org 510
    .word 0xaa55
