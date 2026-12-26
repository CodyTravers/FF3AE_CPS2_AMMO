/* CPS-2 test ROM: code below the key limit ($100000, encrypted), read-only data and the .data image above it
   (plain). Nothing in .text may be read as data except through PC-relative modes (those reads are decrypted). */
OUTPUT_FORMAT("elf32-m68k")
OUTPUT_ARCH(m68k)
ENTRY(_start)
MEMORY
{
  code (rx) : ORIGIN = 0x000000, LENGTH = 0x0FC000   /* the limit word at $100000 and the 16 KB below stay unused */
  data (r)  : ORIGIN = 0x100000, LENGTH = 0x300000
  ram  (rw) : ORIGIN = 0xFF0000, LENGTH = 0x00E000
}
SECTIONS
{
  .text : { KEEP(*(.vectors)) *(.text .text.*) . = ALIGN(4); __text_end = .; } > code
  .rodata : { __rodata_start = .; *(.rodata .rodata.*) . = ALIGN(4); } > data
  .data : { __data_start = .; *(.data .data.*) . = ALIGN(4); __data_end = .; } > ram AT > data
  __data_load = LOADADDR(.data);
  .bss (NOLOAD) : { __bss_start = .; *(.bss .bss.* COMMON) . = ALIGN(4); __bss_end = .; } > ram
  /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
