/* a DOS .COM out of C (mkcom.sh): all in one segment, from 100h */
OUTPUT_FORMAT(pei-i386)
ENTRY(_start)
SECTIONS
{
    . = 0x100;
    .text : { *(.text.start) *(.text*) *(.rdata*) *(.data*) . = ALIGN(4); }
    .bss (NOLOAD) : { ___bss_start__ = .; *(.bss*) *(COMMON) ___bss_end__ = .; }
    /DISCARD/ : { *(.eh_frame*) *(.note*) *(.comment*) }
}
