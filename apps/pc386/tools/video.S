/*
 * P4OS - PC 386: VIDEO.COM, a picture in each of the modes Windows uses:
 * 13h, 12h, and VESA's 101h (640x480, 256 colours) and 111h (640x480, 16
 * bits), a key between them. tools/test_video.py knows what each should be.
 */
    .code16
    .text
    .globl _start
    .org 0x100
_start:
    cld
    mov $0xA000, %ax
    mov %ax, %es
    mov $0x13, %ax              /* x + y */
    int $0x10
    call dac
    xor %di, %di
    xor %dx, %dx
1:  xor %cx, %cx
2:  mov %cl, %al
    add %dl, %al
    stosb
    inc %cx
    cmp $320, %cx
    jb 2b
    inc %dx
    cmp $200, %dx
    jb 1b
    call key

    mov $0x12, %ax              /* (x / 8 + y / 8) & 15, by planes */
    int $0x10
    xor %di, %di
    xor %si, %si                /* y */
3:  xor %bx, %bx                /* x / 8 */
4:  mov %si, %ax
    shr $3, %ax
    add %bx, %ax
    and $15, %al
    mov %al, %ah
    xor %al, %al
    mov $0x3CE, %dx             /* set/reset, all planes */
    out %ax, %dx
    mov $0x0F01, %ax
    out %ax, %dx
    mov $0xFF, %al
    stosb
    inc %bx
    cmp $80, %bx
    jb 4b
    inc %si
    cmp $480, %si
    jb 3b
    call key

    mov $0x101, %bx             /* x + y */
    call vesa
    call dac
    xor %dx, %dx
5:  xor %cx, %cx
6:  mov %cl, %al
    add %dl, %al
    stosb
    test %di, %di
    jnz 7f
    call bank
7:  inc %cx
    cmp $640, %cx
    jb 6b
    inc %dx
    cmp $480, %dx
    jb 5b
    call key

    mov $0x111, %bx             /* x + 97 y */
    call vesa
    xor %dx, %dx
    xor %bp, %bp
8:  xor %cx, %cx
9:  mov %bp, %ax
    add %cx, %ax
    stosw
    test %di, %di
    jnz 10f
    call bank
10: inc %cx
    cmp $640, %cx
    jb 9b
    add $97, %bp
    inc %dx
    cmp $480, %dx
    jb 8b
    call key
    mov $3, %ax
    int $0x10
    ret

key:xor %ah, %ah
    int $0x16
    ret
vesa:
    mov $0x4F02, %ax
    int $0x10
    cmp $0x004F, %ax
    jne no
    movw $0, (win)
    xor %di, %di
    ret
no: mov $3, %ax
    int $0x10
    mov $0x0E4E, %ax            /* N */
    int $0x10
    mov $0x4C01, %ax
    int $0x21
bank:
    pusha
    incw (win)
    mov (win), %dx
    xor %bx, %bx
    mov $0x4F05, %ax
    int $0x10
    popa
    ret
dac:mov $0x3C8, %dx             /* colour i: i/4, 63 - i/4, i & 63 */
    xor %al, %al
    out %al, %dx
    inc %dx
    xor %cx, %cx
1:  mov %cl, %al
    shr $2, %al
    out %al, %dx
    xor $63, %al
    out %al, %dx
    mov %cl, %al
    and $63, %al
    out %al, %dx
    inc %cl
    jnz 1b
    ret
win:.word 0
