/* The layout of the image that goes to a bin loader: everything from address 0,
 * the entry in the first section, and nothing the loader would have to relocate
 * or clear. The loader reads the address out of the ELF header, so the image is
 * still an ELF; it only has to be self-contained.
 */
OUTPUT_FORMAT(elf64-x86-64)
ENTRY(_start)

SECTIONS
{
  . = 0;

  .entry : { *(.vaf_entry) }
  .text : { *(.text .text.*) }
  .rodata : { *(.rodata .rodata.*) }
  .data.rel.ro : { *(.data.rel.ro .data.rel.ro.*) }
  .data : { *(.data .data.*) }
  .bss : {
    __bss_start = .;
    *(.bss .bss.*)
    *(COMMON)
    _end = .;
  }

  /DISCARD/ : {
    *(.note*)
    *(.comment)
    *(.eh_frame*)
    *(.interp)
    *(.dynamic)
    *(.dynsym)
    *(.dynstr)
    *(.gnu.hash)
    *(.rela*)
  }
}
