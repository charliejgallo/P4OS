SECTIONS {
  . = 0x10000;
  .text : { *(.start) *(.text*) *(.rdata*) *(.rodata*) *(.eh_frame*) *(.data*) }
  .bss : { *(.bss*) *(COMMON) }
  /DISCARD/ : { *(.comment) *(.drectve) *(.idata*) *(.note*) }
}
