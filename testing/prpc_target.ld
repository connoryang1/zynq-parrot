/* Link ordinary C code at its actual U-mode virtual address. */
OUTPUT_ARCH(riscv)
ENTRY(prpc_image_entry)
SECTIONS {
  . = IMAGE_BASE;
  .text : { KEEP(*(.text.prpc_image_entry)) *(.text .text.*) }
  .rodata : { *(.rodata .rodata.*) *(.srodata .srodata.*) }
  . = ALIGN(4096);
  prpc_rw_start = .;
  .data : { *(.data .data.*) *(.sdata .sdata.*) }
  PROVIDE(__global_pointer$ = . + 0x800);
  .bss : { *(.bss .bss.*) *(.sbss .sbss.*) *(COMMON) }
  /* A file-backed final page materializes the zero-filled BSS in the image. */
  .pad : { . = ALIGN(4096); BYTE(0); }
  prpc_image_end = .;
  ASSERT(prpc_image_end - IMAGE_BASE <= IMAGE_LIMIT, "protected image exceeds VA window")
  /DISCARD/ : { *(.comment) *(.riscv.attributes) *(.eh_frame*) }
}
