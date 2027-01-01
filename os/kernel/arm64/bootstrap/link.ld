/* image: the bootstrap + the kernel, linked high (TTBR1 VA = PA + 0xFFFFFF8000000000), loaded at PHE_LOAD_PA: the
 * board's load address (kernel.sh always passes --defsym PHE_LOAD_PA: the board.env LOAD_PA, default 0x40080000).
 * __bss_zero_start..__bss_zero_end = the .bss a board zeroes itself when its loader does not (a raw image carries no
 * .bss and RAM is not zero on silicon), after .bss.pt (the live page tables + the boot stack). Provenance: Phorepoc's. */
ENTRY(_start)
PHE_LOAD_VA = 0xFFFFFF8000000000 + PHE_LOAD_PA;
SECTIONS {
    . = PHE_LOAD_VA;
    .head : { *(.head) }
    /* a board's boot-config word (PHE_BOOTCFG_OFF, 0 = none): its loader script may store 8 bytes at that image offset
     * before the jump (e.g. a RAM-size setting the loader reads from the card). Keep it a hole right after the entry
     * (.head, a few instructions that branch into .text): everything else follows it, so the kernel's size is not
     * bounded by the offset (with the hole after .rodata, the text + rodata had to fit below it -- 1 MB on the
     * first board to link its full driver set). */
    . = PHE_BOOTCFG_OFF ? PHE_LOAD_VA + PHE_BOOTCFG_OFF : .;
    .bootcfg : { __bootcfg = .; . += PHE_BOOTCFG_OFF ? 8 : 0; }
    .text : { *(.text*) }
    . = ALIGN(4096);
    __code_end = .;     /* up to here the kernel can be executed (aboot.cpp) ... */
    .rodata : { *(.rodata*) }
    . = ALIGN(4096);
    __const_end = .;    /* ... and up to here not be written */
    .init_array : { __init_array_start = .; KEEP(*(SORT(.init_array.*))) KEEP(*(.init_array)) __init_array_end = .; }
    .data : { *(.data*) }
    . = ALIGN(4096);
    .bss (NOLOAD) : { *(.bss.pt) . = ALIGN(16); __bss_zero_start = .; *(.bss*) *(COMMON) . = ALIGN(16); __bss_zero_end = .; }
    _end = .;
    /* the PORF ROM file list (kernel.sh's romfiles.o) AFTER _end: only the bootstrap's ROM builder reads it, through
     * its linear map, so the kernel's ROM (_start.._end, one page table per 2 MB) does not map it; the ROM bank starts
     * after it (aboot.cpp). Mapped inside the ROM, a 190 MB list took ~95 boot page tables more and overflowed the boot
     * slab reserve of RPageArray (NewSlab -> DMutexPool::Wait on a NULL memory lock, MM::InitFixedKernelMemory). */
    .romfiles ALIGN(4096) : { __romfiles_start = .; KEEP(*(.romfiles)) . = ALIGN(4096); __romfiles_end = .; }
    _image_size = __romfiles_end - PHE_LOAD_VA;
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) *(.fini_array*) }
}
