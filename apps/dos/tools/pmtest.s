/*
 * P4OS - DOS: PMTEST.COM, the 286's protected mode and the AT's memory,
 * tried from DOS (apps/dos/tools/pmtest.sh builds it; xthost runs it).
 *
 * Real mode first: INT 15h 88h and 87h, A20 by the 8042 and by port 92h.
 * Then protected mode: a GDT and an IDT, LMSW, the extended memory
 * through a descriptor, the exceptions (#DE #UD #GP #NP #SS) with their
 * error codes, LAR LSL VERR VERW, ring 3 by an IRET, a call gate back to
 * ring 0 with a parameter copied and RETF to ring 3, INT through a ring 3
 * trap gate (the stack from the TSS), CLI at CPL 3 (#GP), a task switch to
 * another TSS and back by IRET (NT), an expand-down segment, IOPL 3 (CLI
 * at CPL 3), a conforming segment (CPL stays 3), IRQ 0 through the IDT
 * (HLT woken by it). Back to real mode as an AT does it: the CMOS's
 * shutdown byte 0Ah, 40:67, the 8042's reset. Then a triple fault (an
 * empty IDT), back the same way, and LOADALL in real mode: DS's hidden
 * base above 1 MB, as HIMEM reaches the extended memory on a 286; a near
 * jump past a code segment's limit (#GP); the RTC's periodic IRQ 8 (its
 * own INT 70h, register C read); INT 15h 89h into protected mode and the
 * reset back. Each result a line "KK=VVVV" on the screen, for the script
 * to compare.
 *
 * Assembled with GNU as (i686), Intel syntax, 16 bits.
 */
.code16
.intel_syntax noprefix
.text
.org 0x100

start:
    mov ax, cs
    mov [rseg], ax
    mov [rsp], sp
    xor dx, dx                  /* the COM's linear base, 24 bits: DX:AX */
    mov bx, 16
    mul bx
    mov [lin], ax
    mov [lin+2], dx

    /* --- real mode: the BIOS's extended memory --- */
    mov ah, 0x88
    int 0x15
    mov si, offset k_ext
    call show                   /* E1: KB above 1 MB */

    /* INT 15h 87h: 128 bytes out to 110000h and back */
    mov cx, 128
    mov di, offset buf_a
    xor al, al
1:  mov [di], al
    add al, 7
    inc di
    loop 1b
    mov ax, offset buf_a
    call lin_of                 /* DX:AX the linear address */
    mov [gdt87 + 0x12], ax
    mov [gdt87 + 0x14], dl
    mov word ptr [gdt87 + 0x1A], 0x0000
    mov byte ptr [gdt87 + 0x1C], 0x11
    mov si, offset gdt87
    push ds
    pop es
    mov cx, 64
    mov ah, 0x87
    int 0x15
    mov al, ah
    xor ah, ah
    mov si, offset k_87a
    call show                   /* E2: 87h's status, 0 */
    mov word ptr [gdt87 + 0x12], 0x0000
    mov byte ptr [gdt87 + 0x14], 0x11
    mov ax, offset buf_b
    call lin_of
    mov [gdt87 + 0x1A], ax
    mov [gdt87 + 0x1C], dl
    mov si, offset gdt87
    mov cx, 64
    mov ah, 0x87
    int 0x15
    mov si, offset buf_a
    mov di, offset buf_b
    mov cx, 128
    xor bx, bx
2:  mov al, [si]
    cmp al, [di]
    je 3f
    inc bx
3:  inc si
    inc di
    loop 2b
    mov ax, bx
    mov si, offset k_87b
    call show                   /* E3: bytes that came back wrong, 0 */

    /* A20: FFFF:0500 is 1004F0h, or 004F0h when the line is off */
    call a20_test
    mov si, offset k_a20a
    call show                   /* A1: off at the start: 1 (wraps) */
    call kbd_wait
    mov al, 0xD1
    out 0x64, al
    call kbd_wait
    mov al, 0xDF
    out 0x60, al
    call kbd_wait
    call a20_test
    mov si, offset k_a20b
    call show                   /* A2: on by the 8042: 0 */
    in al, 0x92
    and al, 0xFD
    out 0x92, al
    call a20_test
    mov si, offset k_a20c
    call show                   /* A3: off by port 92h: 1 */
    in al, 0x92
    or al, 2
    and al, 0xFE
    out 0x92, al
    call a20_test
    mov si, offset k_a20d
    call show                   /* A4: on by port 92h: 0 */

    /* --- protected mode --- */
    cli
    /* the descriptors' bases: the COM's */
    mov ax, [lin]
    mov dl, [lin+2]
    mov bx, offset gdt
    mov cx, 0x78 / 8
4:  test byte ptr [bx + 7], 1   /* a mark: this one is the COM's */
    jz 5f
    add [bx + 2], ax
    adc [bx + 4], dl
    mov byte ptr [bx + 7], 0
5:  add bx, 8
    loop 4b
    /* the IDT: every vector to "other", then the ones tried */
    mov di, offset idt
    mov cx, 64
6:  mov word ptr [di], offset h_other
    mov word ptr [di + 2], 0x08
    mov word ptr [di + 4], 0x8600     /* an interrupt gate, DPL 0 */
    mov word ptr [di + 6], 0
    add di, 8
    loop 6b
    mov word ptr [idt + 0 * 8], offset h_de
    mov word ptr [idt + 6 * 8], offset h_ud
    mov word ptr [idt + 11 * 8], offset h_np
    mov word ptr [idt + 12 * 8], offset h_ss
    mov word ptr [idt + 13 * 8], offset h_gp
    mov word ptr [idt + 0x30 * 8], offset h_30
    mov word ptr [idt + 0x30 * 8 + 4], 0xE700   /* a trap gate, DPL 3 */
    mov ax, offset gdt
    call lin_of
    mov [gdtr + 2], ax
    mov [gdtr + 4], dl
    mov ax, offset idt
    call lin_of
    mov [idtr + 2], ax
    mov [idtr + 4], dl
    mov ax, offset tss0
    call lin_of
    mov [gdt + 0x30 + 2], ax
    mov [gdt + 0x30 + 4], dl
    mov ax, offset tss1
    call lin_of
    mov [gdt + 0x50 + 2], ax
    mov [gdt + 0x50 + 4], dl
    lgdt [gdtr]
    lidt [idtr]
    smsw ax
    or ax, 1
    lmsw ax
    .byte 0xEA                  /* jmp 08:pm */
    .word pm
    .word 0x08
pm:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, offset stack0_top
    smsw ax
    and ax, 1
    mov [r_pe], ax              /* P1: PE, 1 */
    mov ax, cs
    mov [r_cs], ax              /* P2: CS, 0008 */

    /* the extended memory through a descriptor */
    mov ax, 0x18
    mov es, ax
    mov word ptr es:[0x200], 0x5AA5
    mov ax, es:[0x200]
    mov [r_ext], ax             /* P3: 5AA5 */
    mov ax, 0x10
    mov es, ax

    mov ax, 0x30
    ltr ax

    /* #DE */
    mov word ptr [cont], offset t_ud
    xor cx, cx
    mov ax, 1
    div cl
t_ud:
    mov word ptr [cont], offset t_gp
    .byte 0x0F, 0xFF            /* an invalid opcode */
t_gp:
    mov word ptr [cont], offset t_np
    mov ax, 0x20                /* 256 bytes */
    mov es, ax
    mov al, es:[0x100]          /* beyond: #GP(0) */
t_np:
    mov word ptr [cont], offset t_ss
    mov ax, 0x28                /* not present: #NP(28h) */
    mov es, ax
t_ss:
    mov word ptr [cont], offset t_lar
    mov ax, 0x20                /* SS of 256 bytes; the frame fits below 80h */
    mov ss, ax
    mov sp, 0x80
    mov bp, 0x200
    mov ax, [bp]                /* beyond: #SS(0) */
t_lar:
    mov ax, 0x10
    mov ss, ax
    mov sp, offset stack0_top
    mov ax, 0x20
    lar bx, ax
    mov [r_lar], bx             /* L1: 9300 (accessed: ES held it) */
    lsl bx, ax
    mov [r_lsl], bx             /* L2: 00FF */
    mov ax, 0x38
    xor bx, bx
    verr ax
    jnz 7f
    or bx, 1
7:  verw ax
    jnz 8f
    or bx, 2
8:  mov [r_ver], bx             /* L3: 0001 (readable, not writable) */

    /* ring 3 by an IRET; the way back an exception */
    mov word ptr [cont], offset after_r3
    push 0x43                   /* SS */
    push offset stack3_top      /* SP */
    push 0x0002                 /* FLAGS: IOPL 0 */
    push 0x3B                   /* CS */
    push offset ring3
    iret

ring3:
    mov ax, 0x43
    mov ds, ax
    mov ax, cs
    mov [r_r3cs], ax            /* R1: 003B */
    push 0x1234
    .byte 0x9A                  /* call far 4B:0 (the call gate) */
    .word 0
    .word 0x4B
    mov [r_r3sp], sp            /* R4: the parameter dropped: stack3_top */
    int 0x30
    mov word ptr [r_r3int], 1   /* I3: back from INT 30h, 1 */
    cli                         /* CPL 3 > IOPL 0: #GP(0) */
    hlt

gate:                           /* ring 0, by the call gate */
    push bp
    mov bp, sp
    push ds
    mov ax, 0x10
    mov ds, ax
    mov ax, [bp + 6]            /* the parameter, copied */
    mov [r_gparm], ax           /* R2: 1234 */
    mov ax, cs
    and ax, 3
    mov ax, ss
    mov [r_gss], ax             /* R3: 0010 (TSS's SS0) */
    pop ds
    pop bp
    retf 2

h_30:                           /* ring 0, by INT 30h from ring 3 */
    push bp
    mov bp, sp
    push ds
    push ax
    mov ax, 0x10
    mov ds, ax
    mov ax, [bp + 4]            /* the CS pushed */
    mov [r_icss], ax            /* I1: 003B */
    mov ax, [bp + 10]           /* the SS pushed */
    mov [r_iss], ax             /* I2: 0043 */
    pop ax
    pop ds
    pop bp
    iret

after_r3:
    /* the task switch: CALL to TSS1, back by its IRET */
    .byte 0x9A
    .word 0
    .word 0x50
    str ax
    mov [r_tr], ax              /* T4: 0030 again */

    /* an expand-down segment: 1000h-FFFFh, below it #GP */
    mov word ptr [cont], offset t_ed2
    mov ax, 0x60
    mov es, ax
    mov al, es:[0x2000]
    mov word ptr [r_ed], 1      /* D1: 1 */
    mov al, es:[0x0800]         /* #GP(0) */
t_ed2:
    /* a code segment that ends at lim_end: a near jump past it, #GP(0) */
    mov word ptr [cont], offset t_lim2
    .byte 0xEA
    .word lim_code
    .word 0x70
lim_code:
    mov word ptr [r_limin], 1   /* K3: 1, inside it */
    jmp lim_out
lim_end:
    nop
    nop
lim_out:                        /* past the limit */
    mov word ptr [r_limout], 1  /* K4: 0, never here */
t_lim2:
    /* IRQ 0 through the IDT, HLT woken by it */
    mov word ptr [idt + 8 * 8], offset h_irq0
    mov word ptr [ticks], 0
    sti
15: hlt
    cmp word ptr [ticks], 3
    jb 15b
    cli
    mov word ptr [r_irq], 1     /* Q1: 1 */

    /* ring 3 with IOPL 3: CLI allowed; a conforming segment */
    mov word ptr [cont], offset after_r3b
    push 0x43
    push offset stack3_top
    push 0x3002                 /* IOPL 3 */
    push 0x3B
    push offset ring3b
    iret
ring3b:
    mov ax, 0x43
    mov ds, ax
    cli
    mov word ptr [r_io3], 1     /* O1: 1 */
    .byte 0x9A                  /* call far 6B:conf (conforming, DPL 0) */
    .word conf
    .word 0x6B
    hlt                         /* CPL 3: #GP(0) */
conf:
    mov ax, cs
    mov [r_conf], ax            /* C1: 006B, CPL kept */
    retf
after_r3b:

    /* back to real mode: the shutdown byte 0Ah, 40:67, the 8042 */
    mov ax, 0x58                /* the BIOS's data, 40:0 */
    mov es, ax
    mov word ptr es:[0x67], offset back
    mov ax, [rseg]
    mov es:[0x69], ax
    mov al, 0x8F
    out 0x70, al
    mov al, 0x0A
    out 0x71, al
    call kbd_wait
    mov al, 0xFE
    out 0x64, al
9:  hlt
    jmp 9b

task1:                          /* another task: its registers from TSS1 */
    mov [r_tbx], bx             /* T1: BEEF */
    pushf
    pop ax
    and ax, 0x4000
    mov [r_tnt], ax             /* T2: 4000, NT */
    str ax
    mov [r_ttr], ax             /* T3: 0050 */
    iret

h_rtc:                          /* real mode, IRQ 8 */
    push ax
    push ds
    mov ax, cs
    mov ds, ax
    mov al, 0x0C
    out 0x70, al
    in al, 0x71                 /* register C: read, it clears */
    xor ah, ah
    mov [r_rtcc], ax            /* K2: 00C0, IRQF and PF */
    inc word ptr [rtcs]
    mov al, 0x20
    out 0xA0, al
    out 0x20, al
    pop ds
    pop ax
    iret

h_irq0:
    push ax
    push ds
    mov ax, 0x10
    mov ds, ax
    inc word ptr [ticks]
    mov al, 0x20
    out 0x20, al
    pop ds
    pop ax
    iret

/* the exceptions: note them, then on at [cont], ring 0 */
h_de:
    mov ax, 0x10
    mov ds, ax
    mov word ptr [r_de], 1      /* X1: 1 */
    jmp h_on
h_ud:
    mov ax, 0x10
    mov ds, ax
    mov word ptr [r_ud], 1      /* X2: 1 */
    jmp h_on
h_gp:
    mov ax, 0x10
    mov ds, ax
    pop word ptr [r_gperr]      /* X3: the error code, 0 */
    inc word ptr [r_gp]         /* X4: 2 (the limit, then CLI at CPL 3) */
    jmp h_on
h_np:
    mov ax, 0x10
    mov ds, ax
    pop word ptr [r_nperr]      /* X5: 0028 */
    jmp h_on
h_ss:
    mov ax, 0x10
    mov ds, ax
    pop word ptr [r_sserr]      /* X6: 0 */
    jmp h_on
h_other:
    mov ax, 0x10
    mov ds, ax
    inc word ptr [r_other]      /* X7: 0 */
h_on:
    mov ax, 0x10
    mov ss, ax
    mov sp, offset stack0_top
    mov es, ax
    jmp word ptr [cont]

/* --- back in real mode --- */
back:
    mov ax, cs
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, [rsp]
    sti
    smsw ax
    and ax, 1
    mov [r_rpe], ax             /* B1: 0, real mode */
    /* what protected mode wrote above 1 MB, read by INT 15h 87h */
    mov word ptr [gdt87 + 0x12], 0x0200
    mov byte ptr [gdt87 + 0x14], 0x10
    mov ax, offset r_back
    call lin_of
    mov [gdt87 + 0x1A], ax
    mov [gdt87 + 0x1C], dl
    mov si, offset gdt87
    mov cx, 1
    mov ah, 0x87
    int 0x15                    /* B2: 5AA5 */

    /* a triple fault: protected mode with an empty IDT, an INT */
    cli
    xor ax, ax
    mov es, ax
    mov word ptr es:[0x467], offset back2
    mov ax, [rseg]
    mov es:[0x469], ax
    mov al, 0x8F
    out 0x70, al
    mov al, 0x0A
    out 0x71, al
    lgdt [gdtr]
    lidt [idtr0]
    smsw ax
    or ax, 1
    lmsw ax
    .byte 0xEA
    .word pm2
    .word 0x08
pm2:
    int 0x31                    /* #GP, #DF, shutdown: the CPU reset */
16: hlt
    jmp 16b
back2:
    mov ax, cs
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, [rsp]
    mov word ptr [r_triple], 1  /* Z1: 1 */

    /* LOADALL: DS's hidden base at 110000h (87h's copy of buf_a) */
    cli
    xor ax, ax
    mov ds, ax
    mov si, 0x800
    push cs
    pop es
    mov di, offset save800
    mov cx, 0x66 / 2
    rep movsw                   /* the DOS's bytes there, kept */
    push cs
    pop ds
    xor ax, ax
    mov es, ax
    mov di, 0x800
    mov cx, 0x66 / 2
    rep stosw
    mov ax, [rseg]
    mov word ptr es:[0x818], 0x0002         /* FLAGS */
    mov word ptr es:[0x81A], offset la_back /* IP */
    mov es:[0x81E], ax                      /* DS */
    mov es:[0x820], ax                      /* SS */
    mov es:[0x822], ax                      /* CS */
    mov es:[0x824], ax                      /* ES */
    mov es:[0x82C], sp                      /* SP */
    mov word ptr es:[0x834], 0x1111         /* AX */
    mov ax, [lin]
    mov dl, [lin + 2]
    mov bx, 0x836
17: mov es:[bx], ax                         /* ES, CS, SS caches: the COM's */
    mov es:[bx + 2], dl
    mov byte ptr es:[bx + 3], 0x93
    mov word ptr es:[bx + 4], 0xFFFF
    add bx, 6
    cmp bx, 0x848
    jb 17b
    mov word ptr es:[0x848], 0x0000         /* DS: 110000h */
    mov byte ptr es:[0x84A], 0x11
    mov byte ptr es:[0x84B], 0x93
    mov word ptr es:[0x84C], 0xFFFF
    mov word ptr es:[0x85E], 0x03FF         /* the IDT: 0, 3FFh */
    .byte 0x0F, 0x05                        /* LOADALL */
la_back:
    mov bx, [2]                 /* buf_a's bytes 2 and 3, above 1 MB */
    mov cx, ax
    push cs
    pop ds
    mov [r_la], bx              /* Y1: 150E */
    mov [r_la_ax], cx           /* Y2: 1111 */
    push cs
    pop ds
    xor ax, ax
    mov es, ax
    mov si, offset save800
    mov di, 0x800
    mov cx, 0x66 / 2
    rep movsw
    push cs
    pop es
    sti

    /* the RTC's periodic interrupt: IRQ 8, INT 70h our own */
    cli
    xor ax, ax
    mov es, ax
    mov ax, es:[0x70 * 4]
    mov [old70], ax
    mov ax, es:[0x70 * 4 + 2]
    mov [old70 + 2], ax
    mov word ptr es:[0x70 * 4], offset h_rtc
    mov ax, cs
    mov es:[0x70 * 4 + 2], ax
    in al, 0xA1
    mov [oldmask], al
    and al, 0xFE
    out 0xA1, al
    mov al, 0x8B
    out 0x70, al
    in al, 0x71
    or al, 0x40                 /* PIE */
    mov ah, al
    mov al, 0x8B
    out 0x70, al
    mov al, ah
    out 0x71, al
    sti
18: hlt
    cmp word ptr [rtcs], 16
    jb 18b
    cli
    mov al, 0x8B
    out 0x70, al
    in al, 0x71
    and al, 0xBF
    mov ah, al
    mov al, 0x8B
    out 0x70, al
    mov al, ah
    out 0x71, al
    mov al, [oldmask]
    out 0xA1, al
    xor ax, ax
    mov es, ax
    mov ax, [old70]
    mov es:[0x70 * 4], ax
    mov ax, [old70 + 2]
    mov es:[0x70 * 4 + 2], ax
    push cs
    pop es
    mov word ptr [r_rtc], 1     /* K1: 1, sixteen came */
    sti

    /* INT 15h 89h: protected mode by the BIOS, back by the reset */
    cli
    mov ax, offset gdt89
    call lin_of
    mov [gdt89 + 0x08 + 2], ax  /* 08: the GDT itself */
    mov [gdt89 + 0x08 + 4], dl
    mov ax, [lin]
    mov dl, [lin + 2]
    mov bx, 0x18
19: mov [gdt89 + bx + 2], ax    /* 18 DS, 20 ES, 28 SS, 30 CS: the COM's */
    mov [gdt89 + bx + 4], dl
    add bx, 8
    cmp bx, 0x38
    jb 19b
    xor ax, ax
    mov es, ax
    mov word ptr es:[0x467], offset back3
    mov ax, [rseg]
    mov es:[0x469], ax
    mov al, 0x8F
    out 0x70, al
    mov al, 0x0A
    out 0x71, al
    push cs
    pop es
    mov si, offset gdt89
    mov bx, 0x0870              /* the PICs where they are: 08h, 70h */
    mov ah, 0x89
    int 0x15
    mov ax, cs
    mov [r_89cs], ax            /* M1: 0030 */
    smsw ax
    and ax, 1
    mov [r_89pe], ax            /* M2: 0001 */
    call kbd_wait
    mov al, 0xFE
    out 0x64, al
20: hlt
    jmp 20b
back3:
    mov ax, cs
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, [rsp]
    sti

    mov si, offset results
10: lodsw
    or ax, ax
    jz 11f
    push si
    mov bx, ax
    mov ax, [bx]
    mov si, [si]
    call show
    pop si
    add si, 2
    jmp 10b
11: mov ax, 0x4C00
    int 0x21

/* AX in hex after the label at SI, a line */
show:
    push ax
    mov dx, si
    mov ah, 9
    int 0x21
    pop ax
    mov cx, 4
12: rol ax, 4
    push ax
    and al, 15
    add al, '0'
    cmp al, '9'
    jbe 13f
    add al, 7
13: mov dl, al
    mov ah, 2
    int 0x21
    pop ax
    loop 12b
    mov dx, offset crlf
    mov ah, 9
    int 0x21
    ret

/* AX an offset in the COM: DX:AX its linear address */
lin_of:
    add ax, [lin]
    mov dx, [lin+2]
    adc dx, 0
    ret

/* AX 1 if FFFF:0500 shows 0000:04F0 (A20 off) */
a20_test:
    push ds
    push es
    xor ax, ax
    mov ds, ax
    mov ax, 0xFFFF
    mov es, ax
    mov byte ptr ds:[0x4F0], 0x11
    mov byte ptr es:[0x500], 0x22
    xor ax, ax
    cmp byte ptr ds:[0x4F0], 0x22
    jne 14f
    inc ax
14: pop es
    pop ds
    ret

kbd_wait:
    in al, 0x64
    test al, 2
    jnz kbd_wait
    ret

crlf: .ascii "\r\n$"
k_ext:  .ascii "E1=$"
k_87a:  .ascii "E2=$"
k_87b:  .ascii "E3=$"
k_a20a: .ascii "A1=$"
k_a20b: .ascii "A2=$"
k_a20c: .ascii "A3=$"
k_a20d: .ascii "A4=$"

results:
    .word r_pe, n_p1, r_cs, n_p2, r_ext, n_p3
    .word r_de, n_x1, r_ud, n_x2, r_gperr, n_x3, r_gp, n_x4, r_nperr, n_x5, r_sserr, n_x6, r_other, n_x7
    .word r_lar, n_l1, r_lsl, n_l2, r_ver, n_l3
    .word r_r3cs, n_r1, r_gparm, n_r2, r_gss, n_r3, r_r3sp, n_r4
    .word r_icss, n_i1, r_iss, n_i2, r_r3int, n_i3
    .word r_tbx, n_t1, r_tnt, n_t2, r_ttr, n_t3, r_tr, n_t4
    .word r_rpe, n_b1, r_back, n_b2
    .word r_ed, n_d1, r_irq, n_q1, r_io3, n_o1, r_conf, n_c1, r_triple, n_z1, r_la, n_y1, r_la_ax, n_y2
    .word r_rtc, n_k1, r_rtcc, n_k2, r_limin, n_k3, r_limout, n_k4, r_89cs, n_m1, r_89pe, n_m2
    .word 0
n_p1: .ascii "P1=$"
n_p2: .ascii "P2=$"
n_p3: .ascii "P3=$"
n_x1: .ascii "X1=$"
n_x2: .ascii "X2=$"
n_x3: .ascii "X3=$"
n_x4: .ascii "X4=$"
n_x5: .ascii "X5=$"
n_x6: .ascii "X6=$"
n_x7: .ascii "X7=$"
n_l1: .ascii "L1=$"
n_l2: .ascii "L2=$"
n_l3: .ascii "L3=$"
n_r1: .ascii "R1=$"
n_r2: .ascii "R2=$"
n_r3: .ascii "R3=$"
n_r4: .ascii "R4=$"
n_i1: .ascii "I1=$"
n_i2: .ascii "I2=$"
n_i3: .ascii "I3=$"
n_t1: .ascii "T1=$"
n_t2: .ascii "T2=$"
n_t3: .ascii "T3=$"
n_t4: .ascii "T4=$"
n_b1: .ascii "B1=$"
n_b2: .ascii "B2=$"
n_d1: .ascii "D1=$"
n_q1: .ascii "Q1=$"
n_o1: .ascii "O1=$"
n_c1: .ascii "C1=$"
n_z1: .ascii "Z1=$"
n_y1: .ascii "Y1=$"
n_y2: .ascii "Y2=$"
n_k1: .ascii "K1=$"
n_k2: .ascii "K2=$"
n_k3: .ascii "K3=$"
n_k4: .ascii "K4=$"
n_m1: .ascii "M1=$"
n_m2: .ascii "M2=$"

.balign 2
rseg: .word 0
rsp:  .word 0
lin:  .word 0, 0
cont: .word 0
r_pe: .word 0xEEEE
r_cs: .word 0xEEEE
r_ext: .word 0xEEEE
r_de: .word 0
r_ud: .word 0
r_gperr: .word 0xEEEE
r_gp: .word 0
r_nperr: .word 0xEEEE
r_sserr: .word 0xEEEE
r_other: .word 0
r_lar: .word 0xEEEE
r_lsl: .word 0xEEEE
r_ver: .word 0xEEEE
r_r3cs: .word 0xEEEE
r_gparm: .word 0xEEEE
r_gss: .word 0xEEEE
r_r3sp: .word 0xEEEE
r_icss: .word 0xEEEE
r_iss: .word 0xEEEE
r_r3int: .word 0
r_tbx: .word 0xEEEE
r_tnt: .word 0xEEEE
r_ttr: .word 0xEEEE
r_tr: .word 0xEEEE
r_rpe: .word 0xEEEE
r_back: .word 0xEEEE
r_ed: .word 0
r_irq: .word 0
r_io3: .word 0
r_conf: .word 0xEEEE
r_triple: .word 0
r_la: .word 0xEEEE
r_la_ax: .word 0xEEEE
ticks: .word 0
r_rtc: .word 0
r_rtcc: .word 0xEEEE
r_limin: .word 0
r_limout: .word 0
r_89cs: .word 0xEEEE
r_89pe: .word 0xEEEE
rtcs: .word 0
old70: .word 0, 0
oldmask: .byte 0
.balign 2

gdtr: .word 0x77, 0, 0
idtr0: .word 0, 0, 0
idtr: .word 64 * 8 - 1, 0, 0

/* the descriptors: limit, base 0-15, base 16-23, rights, (286: 0) and a
 * mark in the last byte for those whose base is the COM's */
.balign 8
gdt:
    .word 0, 0, 0, 0                          /* 00 null */
    .word 0xFFFF, 0, 0x9A00, 0x0100           /* 08 code, ring 0 */
    .word 0xFFFF, 0, 0x9200, 0x0100           /* 10 data, ring 0 */
    .word 0xFFFF, 0, 0x9210, 0x0000           /* 18 data at 100000h */
    .word 0x00FF, 0, 0x9200, 0x0100           /* 20 data, 256 bytes */
    .word 0xFFFF, 0, 0x1200, 0x0100           /* 28 data, not present */
    .word 0x002B, 0, 0x8100, 0x0000           /* 30 TSS0 (base set apart) */
    .word 0xFFFF, 0, 0xFA00, 0x0100           /* 38 code, ring 3 */
    .word 0xFFFF, 0, 0xF200, 0x0100           /* 40 data, ring 3 */
    .word gate, 0x08, 0xE401, 0x0000          /* 48 call gate, DPL 3, 1 word */
    .word 0x002B, 0, 0x8100, 0x0000           /* 50 TSS1 (base set apart) */
    .word 0xFFFF, 0x0400, 0x9200, 0x0000      /* 58 the BIOS's data, 400h */
    .word 0x0FFF, 0, 0x9600, 0x0100           /* 60 data, expand-down: 1000h-FFFFh */
    .word 0xFFFF, 0, 0x9E00, 0x0100           /* 68 code, conforming, DPL 0 */
    .word lim_end, 0, 0x9A00, 0x0100          /* 70 code, up to lim_end */

/* 89h's GDT: 08 itself, 10 the IDT (the PM test's), 18 DS, 20 ES, 28 SS,
 * 30 CS (the COM's), 38 the BIOS's */
gdt89:
    .word 0, 0, 0, 0
    .word 0x3F, 0, 0x9200, 0
    .word 64 * 8 - 1, 0, 0x9200, 0
    .word 0xFFFF, 0, 0x9200, 0
    .word 0xFFFF, 0, 0x9200, 0
    .word 0xFFFF, 0, 0x9200, 0
    .word 0xFFFF, 0, 0x9A00, 0
    .word 0xFFFF, 0, 0x9A0F, 0

/* 87h's GDT: six descriptors, the source's at 10h, the target's at 18h */
gdt87:
    .word 0, 0, 0, 0, 0, 0, 0, 0
    .word 0xFFFF, 0, 0x9300, 0
    .word 0xFFFF, 0, 0x9300, 0
    .word 0, 0, 0, 0, 0, 0, 0, 0

tss0:                           /* the first task: SS0:SP0 for the rings' stacks */
    .word 0, stack0_top, 0x10, 0, 0, 0, 0
    .fill 37, 1, 0
.balign 2
tss1:                           /* the second: where it starts */
    .word 0, 0, 0, 0, 0, 0, 0
    .word task1, 0x0002                       /* IP, FLAGS */
    .word 0, 0, 0, 0xBEEF, stack1_top, 0, 0, 0    /* AX CX DX BX SP BP SI DI */
    .word 0x10, 0x08, 0x10, 0x10, 0      /* ES CS SS DS LDT */

save800: .fill 0x66, 1, 0
buf_a: .fill 128, 1, 0
buf_b: .fill 128, 1, 0
.balign 8
idt: .fill 64 * 8, 1, 0
.balign 2
.fill 256, 1, 0
stack0_top:
.fill 256, 1, 0
stack1_top:
.fill 256, 1, 0
stack3_top:
