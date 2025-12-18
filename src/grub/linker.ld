OUTPUT_FORMAT(elf32-i386)
ENTRY(start)
SECTIONS
{
  . = 1M; /* ubicamos el kernel a 1MB */
  .text : { *(.multiboot) *(.text) }
  .rodata : { *(.rodata) }
  .data : { *(.data) }
  .bss : { *(.bss) }
}
