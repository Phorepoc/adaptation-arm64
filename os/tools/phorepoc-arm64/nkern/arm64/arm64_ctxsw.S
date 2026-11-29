/* Portions Copyright (c) Nokia Corporation and/or its subsidiary(-ies)
 * Copyright The Phorepoc Authors
 * SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later */

/* arm64_ctxsw.S -- Phorepoc AArch64 context switch: park x19-x30 (AAPCS64 callee-saved + fp/lr) and sp in
 * NThreadBase::iSavedSP, resume the next thread's. The caller-saved half of the register file (x0-x18, ELR, SPSR)
 * is already on the thread's stack whenever a switch happens from an interrupt (vectors.S saves all 31 + ELR +
 * SPSR), so together the full 64-bit file is preserved. Sibling of tools/phorepoc-x86/port/x64_ctxsw.S.
 * Provenance: basis: AAPCS64 (callee-saved set); the 2010 x86 ncsched.cia SP-switch idea via our x64 port.
 *   derived: new code (our own). not-read: n/a. */
    .text
    .global __phore_switch            /* void __phore_switch(void** aOldSPSlot, void* aNewSP) */
    .type   __phore_switch, %function
__phore_switch:
    sub     sp, sp, #96
    stp     x19, x20, [sp, #0]
    stp     x21, x22, [sp, #16]
    stp     x23, x24, [sp, #32]
    stp     x25, x26, [sp, #48]
    stp     x27, x28, [sp, #64]
    stp     x29, x30, [sp, #80]
    mov     x2, sp
    str     x2, [x0]
    mov     sp, x1
    ldp     x19, x20, [sp, #0]
    ldp     x21, x22, [sp, #16]
    ldp     x23, x24, [sp, #32]
    ldp     x25, x26, [sp, #48]
    ldp     x27, x28, [sp, #64]
    ldp     x29, x30, [sp, #80]
    add     sp, sp, #96
    ret
    .size   __phore_switch, . - __phore_switch

    /* First run of a primed thread: x19 = entry, x20 = arg. Release the kernel lock, unmask IRQs, call. */
    .global __phore_board_trampoline
    .type   __phore_board_trampoline, %function
__phore_board_trampoline:
    bl      __phore_thread_unlock
    msr     daifclr, #2
    mov     x0, x20
    blr     x19
1:  wfe
    b       1b
    .size   __phore_board_trampoline, . - __phore_board_trampoline
