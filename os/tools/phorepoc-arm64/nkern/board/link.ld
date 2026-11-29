/* Copyright The Phorepoc Authors
 * SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later */

/* Rung L3 image: the L2 bootstrap + nkern, linked high (TTBR1), loaded at PA 0x40080000. Provenance: our own. */
ENTRY(_start)
SECTIONS {
    . = 0xFFFFFF8040080000;
    .head : { *(.head) }
    .text : { *(.text*) }
    .rodata : { *(.rodata*) }
    .init_array : { __init_array_start = .; KEEP(*(SORT(.init_array.*))) KEEP(*(.init_array)) __init_array_end = .; }
    .data : { *(.data*) }
    . = ALIGN(4096);
    .bss (NOLOAD) : { *(.bss.pt) *(.bss*) *(COMMON) }
    _end = .;
    _image_size = _end - 0xFFFFFF8040080000;
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) *(.fini_array*) }
}
