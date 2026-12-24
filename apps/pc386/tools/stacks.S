/*
 * P4OS - PC 386: STACKS.COM, for tools/test.sh. A processor lets no interrupt
 * in between a load of SS and the instruction after it, the one that loads
 * SP. This goes from one stack to another, both ways of loading SS, with the
 * timer as fast as it is taken, and the timer's interrupt looks at whether
 * SP is of SS's stack.
 */
    .code16
    .text
    .globl _start
    .org 0x100
_start:
    cld
    xor %ax, %ax
    mov %ax, %es
    cli
    mov %es:(8 * 4), %eax
    mov %eax, old
    movw $tick, %es:(8 * 4)
    mov %cs, %es:(8 * 4 + 2)
    mov $0x34, %al
    out %al, $0x43
    mov $120, %al               /* 0.1 ms */
    out %al, $0x40
    xor %al, %al
    out %al, $0x40
    mov %ss, home
    mov %sp, home + 2
    mov %cs, %ax
    add $0x1000, %ax
    mov %ax, %si                /* a stack: SI:1000 */
    add $0x1000, %ax
    mov %ax, %di                /* the other: DI:8000 */
    mov %si, one
    mov %si, %ss
    mov $0x1000, %sp
    sti
    mov $0xACE1, %bp
1:  shr $1, %bp                 /* a turn of the emulator ends anywhere */
    jnc 2f
    xor $0xB400, %bp
2:  mov %bp, %cx
    and $31, %cx
    inc %cx
3:  loop 3b
    inc %bx
    inc %dx
    mov %di, %ss
    mov $0x8000, %sp
    inc %bx
    add %bx, %dx
    inc %dx
    push %si
    add %dx, %bx
    pop %ss
    mov $0x1000, %sp
    cmpw $30000, ticks
    jb 1b
    cli
    mov home, %ss
    mov home + 2, %sp
    xor %ax, %ax
    mov %ax, %es
    mov old, %eax
    mov %eax, %es:(8 * 4)
    mov $0x34, %al
    out %al, $0x43
    xor %al, %al
    out %al, $0x40
    out %al, $0x40
    sti
    mov $good, %dx
    cmpw $0, bad
    je 4f
    mov $wrong, %dx
4:  mov $9, %ah
    int $0x21
    mov $0x4C00, %ax
    int $0x21

tick:
    push %ax
    push %bx
    mov %sp, %bx
    mov %ss, %ax
    cmp %cs:one, %ax
    mov $0x1000, %ax
    je 5f
    mov $0x8000, %ax
5:  sub %bx, %ax                /* what is on it: 10 to 12 bytes */
    cmp $16, %ax
    jbe 6f
    incw %cs:bad
6:  incw %cs:ticks
    mov $0x20, %al
    out %al, $0x20
    pop %bx
    pop %ax
    iret

    .balign 4
old:    .long 0
home:   .long 0
one:    .word 0
ticks:  .word 0
bad:    .word 0
good:   .ascii "STACKS OK\r\n$"
wrong:  .ascii "STACKS MIXED UP\r\n$"
