/* Copyright The Phorepoc Authors
 * SPDX-License-Identifier: EPL-2.0 */
/* hyp_ctx.h -- the contract between the resident EL2 part (el2.S) and its caller at EL1: the call numbers and the
 * layout of a world's register context. Read by the assembler and by C++; SHypCtx (below) is checked against the offsets.
 *
 * The calls (HypCall: hvc #0, x0 = the number, x1.. = the arguments, the result in x0, x1..x18 clobbered). Only EL1
 * makes them; EL1 is trusted (it can write the EL2 code anyway), so the arguments are not validated.
 *   HYP_VERSION                 -> HYP_VERSION_VALUE
 *   HYP_MAP_RAM pa              -> 0; the 1 GB block of RAM around pa joins the EL2 map (contexts live there)
 *   HYP_RUN guest host          -> HYP_EXIT_x; both = the physical address of a 16-byte aligned SHypCtx within one page.
 *                                  The caller masks interrupts first. A physical interrupt ends the run and is then
 *                                  pending at EL1.
 *   HYP_TLBI_VM vttbr           -> 0; drops every stage 1 and 2 TLB entry of that VMID on all CPUs
 *   HYP_TLBI_VM_LOCAL vttbr     -> 0; every stage 1 entry of that VMID, on this CPU only
 *   HYP_TLBI_IPA vttbr ipa      -> 0; drops one 4 KB page of that VMID on all CPUs (stage 2, then all its stage 1)
 *
 * Provenance: basis: Arm ARM (DDI 0487), the EL2 registers. derived: new code (Phorepoc). not-read: KVM (GPL). */
#ifndef __PHE_HYP_CTX_H__
#define __PHE_HYP_CTX_H__

#define HYP_VERSION			0
#define HYP_MAP_RAM			1
#define HYP_RUN				2
#define HYP_TLBI_VM			3
#define HYP_TLBI_IPA		4
#define HYP_TLBI_VM_LOCAL	5
#define HYP_VERSION_VALUE	0x50480001	/* 'PH' 0001 */

#define HYP_EXIT_SYNC		0	/* iEsr / iFar / iHpfar say why */
#define HYP_EXIT_IRQ		1
#define HYP_EXIT_FIQ		2
#define HYP_EXIT_SERROR		3

/* SHypCtx offsets */
#define HC_SCRATCH	0x000
#define HC_X		0x010		/* x0..x30 */
#define HC_PC		0x108
#define HC_PSTATE	0x110
#define HC_ESR		0x118
#define HC_FAR		0x120
#define HC_HPFAR	0x128
#define HC_SYS		0x130		/* HS_COUNT EL1/EL0 registers, then HE_COUNT EL2 ones */
#define HC_FPCR		0x2F0
#define HC_FPSR		0x2F8
#define HC_Q		0x300		/* q0..q31 */
#define HC_SIZE		0x500

/* the registers at HC_SYS, in the order of el2.S's lists */
#define HS_SCTLR	0
#define HS_TCR		1
#define HS_TTBR0	2
#define HS_TTBR1	3
#define HS_MAIR		4
#define HS_AMAIR	5
#define HS_VBAR		6
#define HS_CPACR	7
#define HS_SP_EL0	8
#define HS_SP_EL1	9
#define HS_ELR		10
#define HS_SPSR		11
#define HS_ESR		12
#define HS_FAR		13
#define HS_AFSR0	14
#define HS_AFSR1	15
#define HS_CONTEXTIDR	16
#define HS_TPIDR_EL0	17
#define HS_TPIDRRO_EL0	18
#define HS_TPIDR_EL1	19
#define HS_PAR		20
#define HS_CNTKCTL	21
#define HS_CSSELR	22
#define HS_MDSCR	23
#define HS_CNTV_CVAL	24
#define HS_CNTV_CTL	25
#define HS_COUNT	26
#define HE_HCR		26
#define HE_VTTBR	27
#define HE_VTCR		28
#define HE_CPTR		29
#define HE_MDCR		30
#define HE_CNTHCTL	31
#define HE_CNTVOFF	32
#define HE_VMPIDR	33
#define HE_VPIDR	34
#define HE_HSTR		35
#define HE_END		36

#ifndef __ASSEMBLER__
struct SHypCtx
	{
	unsigned long iScratch[2];
	unsigned long iX[31];
	unsigned long iPc;
	unsigned long iPstate;
	unsigned long iEsr;
	unsigned long iFar;
	unsigned long iHpfar;
	unsigned long iSys[HE_END];
	unsigned long iPad[(HC_FPCR - HC_SYS) / 8 - HE_END];
	unsigned long iFpcr;
	unsigned long iFpsr;
	unsigned long iQ[64];
	};
typedef char hyp_ctx_pc_check[__builtin_offsetof(SHypCtx, iPc) == HC_PC ? 1 : -1];
typedef char hyp_ctx_sys_check[__builtin_offsetof(SHypCtx, iSys) == HC_SYS ? 1 : -1];
typedef char hyp_ctx_q_check[__builtin_offsetof(SHypCtx, iQ) == HC_Q && sizeof(SHypCtx) == HC_SIZE ? 1 : -1];
extern "C" unsigned long HypCall(unsigned long aFn, unsigned long a1 = 0, unsigned long a2 = 0, unsigned long a3 = 0);
/* 1 = the CPU this runs on entered the kernel at EL2 and has the resident part. HypCall is only for such CPUs: elsewhere
 * the instruction is undefined, or belongs to a foreign hypervisor. */
extern "C" unsigned long HypPresent();
#endif
#endif
