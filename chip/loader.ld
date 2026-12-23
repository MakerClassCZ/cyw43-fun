SECTIONS {
  .text 0x1a00 : { *(.entry) *(.text*) *(.rodata*) }
  /DISCARD/ : { *(.ARM.*) *(.comment) }
  ASSERT(. <= 0x1b40, "loader too long")
}
