// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

// a64_setjmp.cpp -- the AArch64 LP64 line: setjmp/longjmp for ESTLIB and Open C's libc, in place of the ARM
// naked-asm JMP_MARM.CIA / jmp_marm.cia (gfx_manifest.py A64_SWAP; the x32 line's xu_setjmp.cpp is the sibling).
// jmp_buf = _JBLEN x unsigned long; under __aarch64__ _JBLEN is 22 (H56, both setjmp.h copies): the AAPCS64
// callee-saved state -- x19..x28, x29 (fp), x30 (lr = the return address), sp, d8..d15 = 21 doublewords (+1 spare).
// longjmp returns aRetval, or 1 when aRetval == 0 (as the ARM version).
// Provenance: basis: the AAPCS64 callee-saved register set (Arm IHI 0055). derived: our own. not-read: n/a.
__asm__(
	".text\n"
	".globl setjmp\n"
	".type setjmp, %function\n"
	"setjmp:\n"
	"	stp x19, x20, [x0, #0]\n"
	"	stp x21, x22, [x0, #16]\n"
	"	stp x23, x24, [x0, #32]\n"
	"	stp x25, x26, [x0, #48]\n"
	"	stp x27, x28, [x0, #64]\n"
	"	stp x29, x30, [x0, #80]\n"
	"	mov x2, sp\n"
	"	str x2, [x0, #96]\n"
	"	stp d8, d9, [x0, #104]\n"
	"	stp d10, d11, [x0, #120]\n"
	"	stp d12, d13, [x0, #136]\n"
	"	stp d14, d15, [x0, #152]\n"
	"	mov w0, #0\n"
	"	ret\n"
	".size setjmp, .-setjmp\n"
	".globl longjmp\n"
	".type longjmp, %function\n"
	"longjmp:\n"
	"	ldp x19, x20, [x0, #0]\n"
	"	ldp x21, x22, [x0, #16]\n"
	"	ldp x23, x24, [x0, #32]\n"
	"	ldp x25, x26, [x0, #48]\n"
	"	ldp x27, x28, [x0, #64]\n"
	"	ldp x29, x30, [x0, #80]\n"
	"	ldr x2, [x0, #96]\n"
	"	mov sp, x2\n"
	"	ldp d8, d9, [x0, #104]\n"
	"	ldp d10, d11, [x0, #120]\n"
	"	ldp d12, d13, [x0, #136]\n"
	"	ldp d14, d15, [x0, #152]\n"
	"	cmp w1, #0\n"
	"	csinc w0, w1, wzr, ne\n"
	"	ret\n"
	".size longjmp, .-longjmp\n");
