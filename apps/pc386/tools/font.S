/*
 * P4OS - PC 386: FONT.COM, a key and then the letter A drawn otherwise, with
 * the screen's characters as they were: what the PC shows has to change.
 */
    .code16
    .text
    .globl _start
    .org 0x100
_start:
    mov $0x0941, %ax            /* 200 of them */
    mov $0x0007, %bx
    mov $200, %cx
    int $0x10
    xor %ah, %ah
    int $0x16
    push %cs
    pop %es
    mov $0x1100, %ax            /* a letter of 16 lines, block 0 */
    mov $0x1000, %bx
    mov $1, %cx
    mov $0x41, %dx
    mov $glyph, %bp
    int $0x10
1:  hlt
    jmp 1b
glyph:
    .byte 0xFF, 0x81, 0x81, 0x99, 0x99, 0x81, 0x81, 0xFF, 0xFF, 0x81, 0x81, 0x99, 0x99, 0x81, 0x81, 0xFF
