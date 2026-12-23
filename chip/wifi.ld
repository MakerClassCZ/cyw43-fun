/* Next to the Wi-Fi firmware, in memory from its malloc(). chip_build.py links it at two addresses; what differs is
   the list of words the host has to change. */
SECTIONS {
  .text BASE : { _stext = .; KEEP(*(.text.first)) KEEP(*(.text.keep)) *(.text*) _etext = .; *(.rodata*) . = ALIGN(4); }
  .data : { *(.data*) . = ALIGN(4); }
  .bss (NOLOAD) : { _sbss = .; KEEP(*(.bss.keep)) *(.bss*) *(COMMON) . = ALIGN(4); _ebss = .; }
  .own (NOLOAD) : { KEEP(*(.own)) . = ALIGN(8); _end = .; }
  /DISCARD/ : { *(.ARM.*) *(.comment) }
}
