/* RAM of the Bluetooth CPU, without 4 KB for the stack */
MEMORY {
  ram : ORIGIN = 0x200000, LENGTH = 0x20000 - 0x1000
  ram2 : ORIGIN = 0xd8000, LENGTH = 0x8000
}
SECTIONS {
  .text 0x200000 : { KEEP(*(.vec)) KEEP(*(.text.keep)) *(.text*) _etext = .; *(.rodata*) . = ALIGN(4); } > ram
  .data : { *(.data*) . = ALIGN(4); } > ram
  .bss (NOLOAD) : { _sbss = .; KEEP(*(.bss.keep)) *(.bss*) *(COMMON) . = ALIGN(4); _ebss = .; } > ram
  .ram2 (NOLOAD) : { *(.ram2*) } > ram2
  /DISCARD/ : { *(.ARM.*) *(.comment) }
}
