/* Copyright The Phorepoc Authors
 * SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later */

/* Rung L2: the bootstrap linked high (TTBR1), loaded by QEMU at PA 0x40080000. Provenance: our own. */
ENTRY(_start)
SECTIONS {
    . = 0xFFFFFF8040080000;
    .head : { *(.head) }
    .text : { *(.text*) }
    .rodata : { *(.rodata*) }
    .data : { *(.data*) }
    . = ALIGN(4096);
    .bss (NOLOAD) : { *(.bss.pt) *(.bss*) *(COMMON) }
    _end = .;
    _image_size = _end - 0xFFFFFF8040080000;
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
