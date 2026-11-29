/* image: the bootstrap + the kernel, linked high (TTBR1 VA = PA + 0xFFFFFF8000000000), loaded at PHE_LOAD_PA: the
 * board's load address (kernel.sh always passes --defsym PHE_LOAD_PA: the board.env LOAD_PA, default 0x40080000).
 * __bss_zero_start..__bss_zero_end = the .bss a board zeroes itself when its loader does not (a raw image carries no
 * .bss and RAM is not zero on silicon), after .bss.pt (the live page tables + the boot stack). Provenance: Phorepoc's. */
ENTRY(_start)
PHE_LOAD_VA = 0xFFFFFF8000000000 + PHE_LOAD_PA;
SECTIONS {
    . = PHE_LOAD_VA;
    .head : { *(.head) }
    .text : { *(.text*) }
    .rodata : { *(.rodata*) }
    .init_array : { __init_array_start = .; KEEP(*(SORT(.init_array.*))) KEEP(*(.init_array)) __init_array_end = .; }
    .data : { *(.data*) }
    . = ALIGN(4096);
    .bss (NOLOAD) : { *(.bss.pt) . = ALIGN(16); __bss_zero_start = .; *(.bss*) *(COMMON) . = ALIGN(16); __bss_zero_end = .; }
    _end = .;
    _image_size = _end - PHE_LOAD_VA;
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) *(.fini_array*) }
}
