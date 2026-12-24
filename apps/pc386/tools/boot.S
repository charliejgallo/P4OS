/*
 * P4OS - PC 386: the boot sector of tools/mkfloppy.py's disks. KERNEL.SYS is
 * the first file, whole and in order: it is read to 0060:0000 a sector at a
 * time and jumped to with the drive in BL, as FreeDOS's own does.
 */
    .code16
    .text
    .globl _start
_start:
    jmp 1f
    nop
    .space 59                   /* the BPB, from mkfloppy.py */
1:  cli
    xor %ax, %ax
    mov %ax, %ds
    mov $0x7C00, %si
    mov $0x1FE0, %ax            /* out of the kernel's way */
    mov %ax, %es
    xor %di, %di
    mov $256, %cx
    cld
    rep movsw
    ljmp $0x1FE0, $(2f - _start)
2:  mov %ax, %ds
    mov %ax, %ss
    mov $0x1F00, %sp
    sti
    mov %dl, (drive - _start)
    mov $0x60, %ax
    mov %ax, %es
3:  mov (lba - _start), %ax     /* 18 sectors, 2 heads */
    xor %dx, %dx
    mov $18, %bx
    div %bx
    mov %dl, %cl
    inc %cl
    shr $1, %ax
    mov $0, %dh
    adc $0, %dh
    mov %al, %ch
    mov (drive - _start), %dl
    mov $3, %di
4:  mov $0x0201, %ax
    xor %bx, %bx
    int $0x13
    jnc 5f
    xor %ax, %ax
    int $0x13
    dec %di
    jnz 4b
    mov $0x0E45, %ax            /* E, and stop */
    mov $7, %bx
    int $0x10
6:  hlt
    jmp 6b
5:  mov %es, %ax
    add $32, %ax
    mov %ax, %es
    incw (lba - _start)
    decw (left - _start)
    jnz 3b
    mov (drive - _start), %bl
    xor %bh, %bh
    ljmp $0x60, $0
drive: .byte 0
    .org 504
lba:   .word 33                 /* both from mkfloppy.py */
left:  .word 0
    .org 510
    .word 0xAA55
