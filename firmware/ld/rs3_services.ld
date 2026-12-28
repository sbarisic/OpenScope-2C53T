/* Each client starts a fresh instance of the library's scratch and theme.
 * Reserve addresses separately from the retained battery snapshot. */
MEMORY {
  FLASH (rx) : ORIGIN = _resident_base, LENGTH = _resident_size
  STATE (rw) : ORIGIN = 0x20037a00, LENGTH = 960
}
SECTIONS {
  .exports : {
    KEEP(*(.directory))
    . = 0x200;
    KEEP(*(.rodata.font_small))
    . = 0x220;
    KEEP(*(.rodata.font_medium))
    . = 0x240;
    KEEP(*(.rodata.font_large))
    . = 0x260;
    KEEP(*(.rodata.font_ascii_map))
    . = 0x2c0;
    KEEP(*(.rodata.font_xlarge))
    . = 0x2e0;
    KEEP(*(.rodata.font_huge))
    . = 0x300;
    KEEP(*(.rodata.font_unit))
  } > FLASH
  .text : { *(.text*) *(.rodata*) } > FLASH
  .data : { *(.data*) } > STATE
  .bss (NOLOAD) : { *(.bss*) *(COMMON) } > STATE
  ASSERT(SIZEOF(.data)==0,"shared library cannot require RAM initializers")
  /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) }
}
