/* Portions Copyright (c) Nokia Corporation and/or its subsidiary(-ies)
 * Copyright The Phorepoc Authors
 * SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later */

// tools/phorepoc-arm64/nkern/arm64smp/nk_plat.h -- Phorepoc AArch64 (LP64) SMP nanokernel platform header: the arm64
// sibling of tools/phorepoc-x86/port/x64smp/nk_plat.h (LP64 variant), itself from the 2010 nkernsmp/x86/nk_plat.h.
// Provenance: basis: our x64smp/nk_plat.h; 2010 nkernsmp/x86/nk_plat.h (EPL-1.0); Arm ARM (barriers, AAPCS64).
//   derived: adapted (our own). not-read: n/a.
#ifndef __NK_ARM64SMP_H__
#define __NK_ARM64SMP_H__
#include <nk_cpu.h>

// TExcTrap::iState is TUint32[EXC_TRAP_CTX_SZ]: x19-x30 + sp = 13 x 8 bytes = 26 words.
#undef  EXC_TRAP_CTX_SZ
#define EXC_TRAP_CTX_SZ	26

class TSubScheduler;
class TScheduler;

// Per-CPU arch extras. The neutral core embeds them by value and asserts their size (256 / 128 bytes).
struct TSubSchedulerX
	{
	TUint32		iCpuId;				// MPIDR Aff0: the GICv3 SGI target (the x64 iAPICID)
	TInt		iIrqNestCount;		// -1 outside an ISR
	TUint32		iIrqCount;			// bumped on each IRQ entry (IPI-and-wait handshake)
	TUint32		iIpiCount;			// reschedule SGIs taken (L4 proof)
	TUint64		iTimestampOffset;
	TUint64		iSSXP[29];			// 4*4 + 8 + 29*8 = 256
	};
struct TSchedulerX
	{
	TUint64		iSXP[16];			// 128
	};

// GICv3 SGI INTIDs (0-15) for the IPIs (the x64 port's vectors)
#define RESCHED_IPI_VECTOR			1
#define GENERIC_IPI_VECTOR			2
#define CRASH_IPI_VECTOR			3
#define TRANSFERRED_IRQ_VECTOR		4
#define TIMESLICE_VECTOR			5

extern "C" TSubScheduler* SubSchedulerLookupTable[256];	// look up subscheduler from MPIDR Aff0

#define IRQ_STACK_SIZE	4096

class TArm64RegSet;
class NThread : public NThreadBase
	{
public:
	TInt Create(SNThreadCreateInfo& anInfo, TBool aInitial);
	void Stillborn();
	void GetUserContext(TArm64RegSet& aContext, TUint32& aAvailRegMask);
	void SetUserContext(const TArm64RegSet& aContext, TUint32& aRegMask);
	void GetSystemContext(TArm64RegSet& aContext, TUint32& aAvailRegMask);
	void CompleteContextSave();
public:
	TUint64	iCoprocessorState[66];	// V0-V31 + FPCR/FPSR (lazy FP, L3b)
	};

__ASSERT_COMPILE(!(_FOFF(NThread,iCoprocessorState)&7));

// The frame __phore_switch / __phore_resched_park park on a thread's stack, low -> high.
struct SThreadStack
	{
	TUint64 iX19, iX20, iX21, iX22, iX23, iX24, iX25, iX26, iX27, iX28;
	TUint64 iFp;
	TUint64 iLr;
	};

extern "C" {
GLREF_D SCpuIdleHandler CpuIdleHandler;
}

#define	wmb()		__asm__ __volatile__("dmb ishst" : : : "memory")
#define	smp_wmb()	wmb()
#define	mb()		__asm__ __volatile__("dmb ish" : : : "memory")
#define smp_mb()	mb()

extern "C" void send_resched_ipis(TUint32 aMask);

// The spin/crash primitives nk_cpu.h defines per CPU (x86: pause / int 0xff; arm: yield / a fault).
#define	__chill()	__asm__ __volatile__("yield" : : : "memory")
#define	__snooze()	__chill()
#define	__holler()	__asm__ __volatile__("sev" : : : "memory")
#define	__crash()	__asm__ __volatile__("brk #0x3ff" : : : "memory")

#endif
