/* Portions Copyright (c) Nokia Corporation and/or its subsidiary(-ies)
 * Copyright The Phorepoc Authors
 * SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later */

// tools/phorepoc-arm64/nkern/arm64/nk_plat.h
//
// PHOREPOC AArch64 (LP64) nanokernel platform header: the arm64 sibling of tools/phorepoc-x86/port/x64/nk_plat.h
// (itself the 64-bit sibling of the 2010 e32/include/nkern/x86/nk_plat.h). Selected by -I, so no baseline edits.
// Provenance:
//   basis:   the 2010 nkern/x86/nk_plat.h (EPL-1.0) via our x64 sibling; spec: Arm ARM (barriers, AAPCS64)
//   derived: adapted (our own)
//   not-read: n/a
#ifndef __NK_ARM64_H__
#define __NK_ARM64_H__
#include <nk_cpu.h>

#define IRQ_STACK_SIZE	4096

// TScheduler member data
#define	i_ExcInfo			iExtras[15]

class TArm64RegSet;
class NThread : public NThreadBase
	{
public:
	TInt Create(SNThreadCreateInfo& anInfo, TBool aInitial);
	inline void Stillborn()
		{}
	void GetUserContext(TArm64RegSet& aContext);
	void ModifyUsp(TLinAddr aUsp);
public:
	TUint32	i_NThread_Pad1;
	TUint64	iCoprocessorState[66];	// V0-V31 (32 x 16 bytes) + FPCR/FPSR: the lazy-FP area (L3b)
	};

__ASSERT_COMPILE(!(_FOFF(NThread,iCoprocessorState)&7));

// The frame __phore_switch (arm64_ctxsw.S) parks on a thread's stack, low -> high. AAPCS64 callee-saved set.
struct SThreadStack
	{
	TUint64 iX19, iX20, iX21, iX22, iX23, iX24, iX25, iX26, iX27, iX28;
	TUint64 iFp;		// x29
	TUint64 iLr;		// x30: where the switch returns
	};

/** Barriers: the AArch64 data memory barriers (inner shareable). */
#define	wmb()		__asm__ __volatile__("dmb ishst" : : : "memory")
#define smp_wmb()	wmb()
#define	mb()		__asm__ __volatile__("dmb ish" : : : "memory")
#define smp_mb()	mb()

#endif
