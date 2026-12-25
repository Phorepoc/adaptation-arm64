/* Copyright The Phorepoc Authors
 * SPDX-License-Identifier: EPL-2.0 */
/* selftest_guest.S -- the guest of the hypervisor's own test (selftest.cpp), bare metal: runs with its MMU off, prints one line per step through a device-access exit
 * (a byte written to 0x09000000), checks what it can itself and powers off through PSCI. Position independent.
 * Provenance: basis: Arm ARM, GICv2 (IHI 0048B), PSCI (DEN0022). derived: new code (Phorepoc). */
#define UART	0x09000000
#define GICD	0x08000000
#define GICC	0x08010000
	.section .rodata
	.balign 2048
	.global hv_guest1_start, hv_guest1_end
hv_guest1_start:
	b		start
	.balign 2048
vectors:
	.rept 4
	.balign 128
	b		bad
	.endr
	.balign 128
	b		bad
	.balign 128
	b		irq
	.rept 10
	.balign 128
	b		bad
	.endr

/* x21 = GICC, x24 = timer interrupts, x25 = SGIs taken; x26-x29 belong to the handler */
irq:
	ldr		w26, [x21, #0xC]
	and		w27, w26, #0x3ff
	cmp		w27, #27
	b.ne	1f
	add		x24, x24, #1
	mrs		x28, cntfrq_el0
	lsr		x28, x28, #10
	msr		cntv_tval_el0, x28
	isb
	b		2f
1:	add		x25, x25, #1
2:	str		w26, [x21, #0x10]
	eret

bad:
	adr		x0, m_bad
	bl		puts
	mrs		x0, esr_el1
	bl		puthex
	mrs		x0, elr_el1
	bl		puthex
	b		off

puts:										/* x0; clobbers x1, x2 */
	mov		x2, #UART
1:	ldrb	w1, [x0], #1
	cbz		w1, 2f
	strb	w1, [x2]
	b		1b
2:	ret
puthex:										/* x0, 16 digits and a newline; clobbers x1-x4 */
	mov		x2, #UART
	mov		x3, #64
1:	sub		x3, x3, #4
	lsr		x1, x0, x3
	and		x1, x1, #15
	add		x4, x1, #48
	cmp		x1, #10
	b.lo	2f
	add		x4, x1, #87
2:	strb	w4, [x2]
	cbnz	x3, 1b
	mov		w4, #10
	strb	w4, [x2]
	ret

gic_cpu:
	mov		x21, #GICC
	mov		w1, #0xf0
	str		w1, [x21, #4]
	mov		w1, #1
	str		w1, [x21]
	ret

start:
	adr		x0, m_hello
	bl		puts
	mrs		x0, mpidr_el1
	bl		puthex
	/* a device read: the monitor answers 0xCAFE; then a sign-extended byte (0x80) */
	mov		x2, #UART
	ldr		w5, [x2, #0x18]
	mov		w6, #0xCAFE
	cmp		w5, w6
	b.ne	fail_mmio
	ldrsb	x5, [x2, #0x20]
	mov		x6, #-128
	cmp		x5, x6
	b.ne	fail_mmio
	adr		x0, m_mmio
	bl		puts

	/* the interrupt controller, the virtual timer: 50 interrupts of about 1 ms, half slept for and half spun for */
	adr		x1, vectors
	msr		vbar_el1, x1
	mov		x1, #(3 << 20)
	msr		cpacr_el1, x1
	isb
	/* the FP registers get a pattern that has to survive all the exits */
	mov		x1, #0x5a5a
	.irp n, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31
	add		x1, x1, #1
	dup		v\n\().2d, x1
	.endr
	mov		x24, #0
	mov		x25, #0
	bl		gic_cpu
	mov		x20, #GICD
	mov		w1, #1
	str		w1, [x20]
	ldr		w0, [x20, #4]
	bl		puthex
	mov		w1, #(1 << 27)
	str		w1, [x20, #0x100]
	mrs		x1, cntfrq_el0
	lsr		x1, x1, #10
	msr		cntv_tval_el0, x1
	mov		x1, #1
	msr		cntv_ctl_el0, x1
	isb
	msr		daifclr, #2
1:	wfi
	cmp		x24, #25
	b.lo	1b
2:	cmp		x24, #50
	b.lo	2b
	adr		x0, m_timer
	bl		puts

	mov		x1, #0x5a5a
	.irp n, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31
	add		x1, x1, #1
	umov	x3, v\n\().d[0]
	umov	x4, v\n\().d[1]
	cmp		x3, x1
	b.ne	fail_fp
	cmp		x4, x1
	b.ne	fail_fp
	.endr
	adr		x0, m_fp
	bl		puts

	/* a second CPU, if there is one: CPU_ON, then 200 SGI round trips */
	ldr		x0, =0xC4000003
	mov		x1, #1
	adr		x2, second
	mov		x3, #0x77
	hvc		#0
	cbnz	x0, 9f
	mov		x23, #0
3:	add		x23, x23, #1
	ldr		w1, =(1 << 16 << 1) | 1				/* SGI 1 to CPU 1 */
	str		w1, [x20, #0xF00]
4:	msr		daifset, #2							/* the usual sleep: check with interrupts masked, wfi wakes anyway */
	cmp		x25, x23
	b.hs	5f
	wfi
	msr		daifclr, #2
	b		4b
5:	msr		daifclr, #2
	cmp		x23, #200
	b.lo	3b
	adr		x0, m_sgi
	bl		puts
9:
	/* no exit of its own for a while: only the host's interrupts can take the CPU away */
	mrs		x1, cntfrq_el0
	lsr		x1, x1, #2
	mrs		x2, cntvct_el0
	add		x1, x1, x2
	msr		cntv_ctl_el0, xzr
6:	mrs		x2, cntvct_el0
	cmp		x2, x1
	b.lo	6b
	adr		x0, m_done
	bl		puts
off:
	ldr		x0, =0x84000008
	hvc		#0
7:	b		7b

second:											/* CPU 1: x0 = 0x77 */
	mov		x9, x0
	adr		x1, vectors
	msr		vbar_el1, x1
	mov		x24, #0
	mov		x25, #0
	bl		gic_cpu
	mov		x20, #GICD
	cmp		x9, #0x77
	b.ne	bad
	mov		x22, #0
1:	msr		daifset, #2
	cmp		x25, x22
	b.hi	2f
	wfi
	msr		daifclr, #2
	b		1b
2:	msr		daifclr, #2
	add		x22, x22, #1
	ldr		w1, =(1 << 16) | 2					/* SGI 2 to CPU 0 */
	str		w1, [x20, #0xF00]
	b		1b

fail_mmio:
	adr		x0, m_fmmio
	bl		puts
	mov		x0, x5
	bl		puthex
	b		off
fail_fp:
	adr		x0, m_ffp
	bl		puts
	mov		x0, x1
	bl		puthex
	b		off
	.ltorg
m_hello:	.asciz "G1 hello from EL1, MPIDR "
m_mmio:		.asciz "G1 MMIO OK\nG1 GICD_TYPER "
m_timer:	.asciz "G1 TIMER OK: 50 virtual timer interrupts\n"
m_fp:		.asciz "G1 FP OK: 32 registers kept\n"
m_sgi:		.asciz "G1 SGI OK: 200 round trips between 2 vCPUs\n"
m_done:		.asciz "G1 DONE\n"
m_bad:		.asciz "G1 FAIL: exception, ESR ELR\n"
m_fmmio:	.asciz "G1 FAIL: device read gave "
m_ffp:		.asciz "G1 FAIL: FP register, pattern "
	.balign 8
hv_guest1_end:
