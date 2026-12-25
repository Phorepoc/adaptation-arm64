/* Copyright The Phorepoc Authors
 * SPDX-License-Identifier: EPL-2.0 */
/* el2.S -- the resident EL2 part of the arm64 kernel: what ARMv8.0 (no VHE) needs above a kernel that runs at EL1 to host
 * virtual machines. Every CPU installs it between EL2_SETUP and the drop to EL1 (bootstrap/boot.S, smp_entry.S); a
 * kernel entered at EL1 never gets here. It is passive: no trap and no stage 2 while the kernel runs, so it costs nothing
 * until EL1 asks for a world switch (hyp_ctx.h has the calls). Policy -- stage 2 tables, exits, the virtual interrupt
 * controller, scheduling -- is EL1 code.
 *
 * Addresses: EL2 has its own stage 1 map, 1 GB identity blocks of RAM only: the block of this image, and what
 * HYP_MAP_RAM adds. All code here is PC-relative, so it runs at the physical address the kernel was loaded at.
 * Stack: none. SP_EL2 points at the running guest's context (its first 16 bytes are the exit path's scratch).
 * Timers: the kernel's EL1 virtual timer (its timeslice) moves to the EL2 physical timer (PPI 26) while a guest runs,
 * because the guest owns the virtual timer (PPI 27) then; both PPIs end the run.
 *
 * Provenance: basis: Arm ARM (DDI 0487: exception entry, the EL2 registers, VMSAv8-64, TLB maintenance); the Cortex-A53
 *   errata 1530924 (a speculative AT may walk a half-switched EL1 regime: hence the EPD0/EPD1 ordering below).
 *   derived: new code (Phorepoc). not-read: KVM (GPL). */
#include "hyp_ctx.h"

#define TCR_EPD			((1 << 7) | (1 << 23))		/* TCR_EL1.EPD0 | EPD1: no stage 1 walks */
#define SCTLR_EL2_ON	(0x30C50830 | (1 << 0) | (1 << 2) | (1 << 12))	/* RES1 + M, C, I */
#define EC_HVC64		0x16

	.section .text.hyp, "ax"

/* this CPU's own cache line of hyp_present: Aff0 + 4 x Aff1 (clusters of up to four, or one CPU per Aff1) */
	.macro HYP_CPU_LINE a, t
	mrs		\a, mpidr_el1
	ubfx	\t, \a, #8, #3
	and		\a, \a, #0xff
	add		\t, \a, \t, lsl #2
	and		\t, \t, #31
	adrp	\a, hyp_present
	add		\a, \a, :lo12:hyp_present
	add		\a, \a, \t, lsl #6
	.endm

/* ---- installation: MMU off, at EL2, x30 = return. Clobbers x1-x5. The boot CPU builds the map, the others join it. */
	.global hyp_install_boot
hyp_install_boot:
	adrp	x1, hyp_l1
	add		x1, x1, :lo12:hyp_l1
	adr		x2, hyp_install_boot
	lsr		x2, x2, #30					/* the GB this image runs in */
	lsl		x3, x2, #30
	mov		x4, #0x705					/* block, attr 1 (normal), RW at EL2, inner shareable, AF, executable */
	orr		x3, x3, x4
	add		x2, x1, x2, lsl #3
	dc		ivac, x2					/* the store below goes past the caches: no stale line may hide it */
	dsb		sy
	str		x3, [x2]
	dsb		sy
	dc		ivac, x2
	dsb		sy
	.global hyp_install_ap
hyp_install_ap:
	HYP_CPU_LINE x1, x2
	mov		x2, #1						/* HypPresent, past the caches like the map entry */
	dc		ivac, x1
	dsb		sy
	str		x2, [x1]
	dsb		sy
	dc		ivac, x1
	dsb		sy
	msr		vttbr_el2, xzr				/* the kernel is VMID 0 on every CPU: its broadcast TLBIs match by VMID, stage 2 or not */
	msr		tpidr_el2, xzr
	msr		cnthp_ctl_el2, xzr
	adr		x1, hyp_vectors_host
	msr		vbar_el2, x1
	mov		x1, #0xFF00					/* attr 0 device-nGnRnE, attr 1 normal WB RA WA */
	msr		mair_el2, x1
	ldr		x1, =(1 << 31) | (1 << 23) | (2 << 16) | (3 << 12) | (1 << 10) | (1 << 8) | 25	/* RES1, 40-bit PA, ISH, WB, 39-bit VA */
	msr		tcr_el2, x1
	adrp	x1, hyp_l1
	add		x1, x1, :lo12:hyp_l1
	msr		ttbr0_el2, x1
	isb
	tlbi	alle2
	tlbi	vmalls12e1					/* whatever the firmware left under VMID 0 */
	dsb		nsh
	ic		iallu
	dsb		nsh
	isb
	ldr		x1, =SCTLR_EL2_ON
	msr		sctlr_el2, x1
	isb
	ret

/* ---- EL1's side: unsigned long HypCall(fn, a1, a2, a3) */
	.global HypCall
HypCall:
	hvc		#0
	ret
	.global HypPresent
HypPresent:
	HYP_CPU_LINE x1, x2
	ldr		x0, [x1]
	ret

/* ---- vectors. host: the kernel runs; guest: a guest runs. The world switch swaps VBAR_EL2. */
	.macro VEC_PARK
	.balign 128
	b		hyp_park
	.endm
	.macro VEC_EXIT code
	.balign 128
	stp		x0, x1, [sp]
	mov		x0, #\code
	b		guest_exit
	.endm

	.balign 2048
hyp_vectors_host:
	.rept 8
	VEC_PARK							/* from EL2 itself: a bug here */
	.endr
	.balign 128
	b		host_call					/* EL1, sync: hvc (the kernel runs with no traps set) */
	.rept 7
	VEC_PARK							/* IRQ, FIQ, SError stay at EL1; EL1 is never AArch32 */
	.endr

	.balign 2048
hyp_vectors_guest:
	.rept 8
	VEC_PARK
	.endr
	VEC_EXIT HYP_EXIT_SYNC
	VEC_EXIT HYP_EXIT_IRQ
	VEC_EXIT HYP_EXIT_FIQ
	VEC_EXIT HYP_EXIT_SERROR
	.rept 4
	VEC_PARK
	.endr

/* an exception inside the EL2 part: leave what is known where a debugger or the next boot finds it, then stop this CPU */
hyp_park:
	adrp	x0, hyp_panic
	add		x0, x0, :lo12:hyp_panic
	mrs		x1, esr_el2
	mrs		x2, elr_el2
	mrs		x3, far_el2
	mrs		x4, mpidr_el1
	stp		x1, x2, [x0]
	stp		x3, x4, [x0, #16]
	dsb		sy
1:	wfe
	b		1b

/* ---- the calls */
host_call:
	mrs		x9, esr_el2
	lsr		x9, x9, #26
	cmp		x9, #EC_HVC64
	b.ne	hyp_park
	cmp		x0, #HYP_RUN
	b.eq	hyp_run
	cbz		x0, hc_version
	cmp		x0, #HYP_MAP_RAM
	b.eq	hc_map
	cmp		x0, #HYP_TLBI_VM
	b.eq	hc_tlbi_vm
	cmp		x0, #HYP_TLBI_IPA
	b.eq	hc_tlbi_ipa
	cmp		x0, #HYP_TLBI_VM_LOCAL
	b.eq	hc_tlbi_vm_local
	mov		x0, #-1						/* as the SMC calling convention: not supported */
	eret
hc_version:
	ldr		x0, =HYP_VERSION_VALUE
	eret
hc_map:
	adrp	x9, hyp_l1
	add		x9, x9, :lo12:hyp_l1
	ubfx	x10, x1, #30, #9
	lsl		x11, x10, #30
	mov		x12, #0x705
	orr		x11, x11, x12
	movz	x12, #0x40, lsl #48			/* XN: only the image's own block is executable */
	orr		x11, x11, x12
	ldr		x12, [x9, x10, lsl #3]
	cbnz	x12, 1f						/* there already (or the image's block) */
	str		x11, [x9, x10, lsl #3]		/* invalid -> valid needs no TLB maintenance */
	dsb		ish
	isb
1:	mov		x0, #0
	eret
hc_tlbi_vm:
	msr		vttbr_el2, x1
	isb
	dsb		ishst
	tlbi	vmalls12e1is
	dsb		ish
	msr		vttbr_el2, xzr
	isb
	mov		x0, #0
	eret
hc_tlbi_vm_local:
	msr		vttbr_el2, x1
	isb
	dsb		nshst
	tlbi	vmalle1
	dsb		nsh
	msr		vttbr_el2, xzr
	isb
	mov		x0, #0
	eret
hc_tlbi_ipa:
	msr		vttbr_el2, x1
	isb
	dsb		ishst
	lsr		x2, x2, #12
	tlbi	ipas2e1is, x2
	dsb		ish
	tlbi	vmalle1is					/* stage 1 entries cache the combined translation */
	dsb		ish
	msr		vttbr_el2, xzr
	isb
	mov		x0, #0
	eret

/* ---- the world switch */
	.macro GPR2 op, n
	.altmacro
	GPR3	\op, \n, %(\n + 1)
	.noaltmacro
	.endm
	.macro GPR3 op, a, b
	\op		x\a, x\b, [sp, #(HC_X + 8 * \a)]
	.endm
	.macro SAVE_REGS ctx, first, regs:vararg
	.set	hyp_i, \first
	.irp	r, \regs
	mrs		x9, \r
	str		x9, [\ctx, #(HC_SYS + 8 * hyp_i)]
	.set	hyp_i, hyp_i + 1
	.endr
	.endm
	.macro LOAD_REGS ctx, first, regs:vararg
	.set	hyp_i, \first
	.irp	r, \regs
	ldr		x9, [\ctx, #(HC_SYS + 8 * hyp_i)]
	msr		\r, x9
	.set	hyp_i, hyp_i + 1
	.endr
	.endm
/* everything of the EL1&0 world except SCTLR, TCR (ordered below) and the timer (two owners) */
#define EL1_REGS ttbr0_el1, ttbr1_el1, mair_el1, amair_el1, vbar_el1, cpacr_el1, sp_el0, sp_el1, elr_el1, spsr_el1, \
	esr_el1, far_el1, afsr0_el1, afsr1_el1, contextidr_el1, tpidr_el0, tpidrro_el0, tpidr_el1, par_el1, cntkctl_el1, \
	csselr_el1, mdscr_el1
#define EL2_REGS hcr_el2, vttbr_el2, vtcr_el2, cptr_el2, mdcr_el2, cnthctl_el2, cntvoff_el2, vmpidr_el2, vpidr_el2, hstr_el2

	.macro FP op, ctx
	add		x9, \ctx, #HC_Q
	.irp	n, 0, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28
	FP2		\op, \n
	.endr
	\op		q30, q31, [x9]
	.endm
	.macro FP2 op, n
	.altmacro
	FP3		\op, \n, %(\n + 1)
	.noaltmacro
	.endm
	.macro FP3 op, a, b
	\op		q\a, q\b, [x9], #32
	.endm

/* no stage 1 walk may start while the EL1 regime is half one world's and half the other's (erratum 1530924) */
	.macro EL1_WALKS_OFF
	mrs		x9, tcr_el1
	ldr		x10, =TCR_EPD
	orr		x9, x9, x10
	msr		tcr_el1, x9
	isb
	mrs		x9, sctlr_el1
	orr		x9, x9, #1
	msr		sctlr_el1, x9
	isb
	.endm
	.macro EL1_WALKS_ON ctx
	isb
	ldr		x9, [\ctx, #(HC_SYS + 8 * HS_SCTLR)]
	ldr		x10, [\ctx, #(HC_SYS + 8 * HS_TCR)]
	msr		sctlr_el1, x9
	msr		tcr_el1, x10
	.endm

/* x1 = the guest's context, x2 = the host's */
hyp_run:
	stp		x19, x20, [x2, #(HC_X + 8 * 19)]
	stp		x21, x22, [x2, #(HC_X + 8 * 21)]
	stp		x23, x24, [x2, #(HC_X + 8 * 23)]
	stp		x25, x26, [x2, #(HC_X + 8 * 25)]
	stp		x27, x28, [x2, #(HC_X + 8 * 27)]
	stp		x29, x30, [x2, #(HC_X + 8 * 29)]
	mrs		x9, elr_el2
	mrs		x10, spsr_el2
	str		x9, [x2, #HC_PC]
	str		x10, [x2, #HC_PSTATE]
	SAVE_REGS x2, HS_SCTLR, sctlr_el1, tcr_el1, EL1_REGS
	SAVE_REGS x2, HE_HCR, EL2_REGS
	mrs		x9, fpcr
	mrs		x10, fpsr
	str		x9, [x2, #HC_FPCR]
	str		x10, [x2, #HC_FPSR]
	FP		stp, x2
	/* the kernel's timeslice timer goes on as CNTHP (the kernel's CNTVOFF is 0: the same compare value) */
	mrs		x9, cntv_cval_el0
	mrs		x10, cntv_ctl_el0
	str		x9, [x2, #(HC_SYS + 8 * HS_CNTV_CVAL)]
	str		x10, [x2, #(HC_SYS + 8 * HS_CNTV_CTL)]
	msr		cntv_ctl_el0, xzr
	msr		cnthp_cval_el2, x9
	and		x10, x10, #3
	msr		cnthp_ctl_el2, x10

	EL1_WALKS_OFF
	LOAD_REGS x1, HE_HCR, EL2_REGS
	LOAD_REGS x1, HS_TTBR0, EL1_REGS
	EL1_WALKS_ON x1
	ldr		x9, [x1, #(HC_SYS + 8 * HS_CNTV_CVAL)]
	ldr		x10, [x1, #(HC_SYS + 8 * HS_CNTV_CTL)]
	msr		cntv_cval_el0, x9
	isb									/* CNTVOFF and CVAL first: no early expiry */
	msr		cntv_ctl_el0, x10
	ldr		x9, [x1, #HC_FPCR]
	ldr		x10, [x1, #HC_FPSR]
	msr		fpcr, x9
	msr		fpsr, x10
	FP		ldp, x1
	ldr		x9, [x1, #HC_PC]
	ldr		x10, [x1, #HC_PSTATE]
	msr		elr_el2, x9
	msr		spsr_el2, x10
	msr		tpidr_el2, x2
	adr		x9, hyp_vectors_guest
	msr		vbar_el2, x9
	mov		sp, x1
	.irp	n, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28
	GPR2	ldp, \n
	.endr
	ldr		x30, [sp, #(HC_X + 8 * 30)]
	ldp		x0, x1, [sp, #HC_X]
	eret

/* from the guest vectors: x0 = HYP_EXIT_x, the guest's x0 and x1 at [sp] */
guest_exit:
	.irp	n, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28
	GPR2	stp, \n
	.endr
	str		x30, [sp, #(HC_X + 8 * 30)]
	mov		x1, sp
	ldp		x9, x10, [x1]
	stp		x9, x10, [x1, #HC_X]
	mrs		x2, tpidr_el2
	mrs		x9, elr_el2
	mrs		x10, spsr_el2
	str		x9, [x1, #HC_PC]
	str		x10, [x1, #HC_PSTATE]
	mrs		x9, esr_el2
	mrs		x10, far_el2
	mrs		x11, hpfar_el2
	str		x9, [x1, #HC_ESR]
	str		x10, [x1, #HC_FAR]
	str		x11, [x1, #HC_HPFAR]
	SAVE_REGS x1, HS_SCTLR, sctlr_el1, tcr_el1, EL1_REGS
	mrs		x9, cntv_cval_el0
	mrs		x10, cntv_ctl_el0			/* with ISTATUS, under the guest's own offset */
	str		x9, [x1, #(HC_SYS + 8 * HS_CNTV_CVAL)]
	str		x10, [x1, #(HC_SYS + 8 * HS_CNTV_CTL)]
	msr		cntv_ctl_el0, xzr
	msr		cnthp_ctl_el2, xzr
	mrs		x9, fpcr
	mrs		x10, fpsr
	str		x9, [x1, #HC_FPCR]
	str		x10, [x1, #HC_FPSR]
	FP		stp, x1

	EL1_WALKS_OFF
	LOAD_REGS x2, HE_HCR, EL2_REGS
	LOAD_REGS x2, HS_TTBR0, EL1_REGS
	EL1_WALKS_ON x2
	ldr		x9, [x2, #(HC_SYS + 8 * HS_CNTV_CVAL)]
	ldr		x10, [x2, #(HC_SYS + 8 * HS_CNTV_CTL)]
	msr		cntv_cval_el0, x9
	isb
	msr		cntv_ctl_el0, x10
	ldr		x9, [x2, #HC_FPCR]
	ldr		x10, [x2, #HC_FPSR]
	msr		fpcr, x9
	msr		fpsr, x10
	FP		ldp, x2
	ldr		x9, [x2, #HC_PC]
	ldr		x10, [x2, #HC_PSTATE]
	msr		elr_el2, x9
	msr		spsr_el2, x10
	msr		tpidr_el2, xzr
	adr		x9, hyp_vectors_host
	msr		vbar_el2, x9
	ldp		x19, x20, [x2, #(HC_X + 8 * 19)]
	ldp		x21, x22, [x2, #(HC_X + 8 * 21)]
	ldp		x23, x24, [x2, #(HC_X + 8 * 23)]
	ldp		x25, x26, [x2, #(HC_X + 8 * 25)]
	ldp		x27, x28, [x2, #(HC_X + 8 * 27)]
	ldp		x29, x30, [x2, #(HC_X + 8 * 29)]
	eret
	.ltorg

	.data
	.balign 4096
hyp_l1:									/* EL2 stage 1, 39-bit: 512 blocks of 1 GB; loaded zeroed with the image */
	.space	4096
	.balign 64
hyp_present:							/* one line per CPU: 1 = this CPU installed the EL2 part */
	.space	64 * 32
	.global hyp_panic
hyp_panic:								/* ESR, ELR, FAR, MPIDR of an exception inside the EL2 part */
	.space	64
