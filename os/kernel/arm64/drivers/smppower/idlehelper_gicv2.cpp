// Portions Copyright (c) Nokia Corporation and/or its subsidiary(-ies)
// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

// idlehelper_gicv2.cpp -- the AArch64 half of the 2010 SMP idle framework (drivers/power/smppower): what
// idlehelper.cia does in ARM assembly, for a board with a GICv2 interrupt controller. The C++ half (idlehelper.cpp,
// sample_idlehandler/smpidlehandler.cpp) is compiled from kernel-lp64's overlays; a board builds the three with its
// DSMPIdleHandler and calls Initialise(distributor, CPU interface) with their virtual addresses.
//   SetLocalAndCheckSetGlobalIdle   one atomic update of the idling mask (LDREX/STREX there, a CAS loop here)
//   TSyncPoint / TBreakableSyncPoint::DoSW   the same algorithms (described in idlehelper.cia), WFE/SEV waits
//   DoWFI                           DSB + WFI (PROPER_WFI)
//   DoIdleIPI                       GICD_SGIR (0xF00): the engaged cores of the mask, SGI IDLE_WAKEUP_IPI_VECTOR
//   ClearIdleIPI / DoClearIdleIPI   GICC_IAR (0x0C) acknowledged, GICC_EOIR (0x10) written back
//   IntPending                      GICC_HPPIR (0x18)
// Provenance: basis: idlehelper.cia (2010, EPL-1.0: the algorithms and their order of barriers); Arm GICv2
//   architecture specification (the register offsets); Arm ARM (DMB/DSB/WFE/SEV). derived: adapted (Phorepoc).
#include <kernel/kernel.h>
#include <smppower/idlehelper.h>

#ifdef __SMP__

static inline void Dmb() { __asm__ __volatile__("dmb ish" : : : "memory"); }
static inline void Dsb() { __asm__ __volatile__("dsb sy" : : : "memory"); }
static inline void Sev() { __asm__ __volatile__("sev" : : : "memory"); }
static inline void Wfe() { __asm__ __volatile__("wfe" : : : "memory"); }
#define GIC32(base, off) (*(volatile TUint32*)((base) + (off)))
extern "C" { TUint32 TheIdleForeignAcks; }	// interrupts ClearIdleIPI put back (the board's idle report)

TBool TIdleSupport::SetLocalAndCheckSetGlobalIdle(TUint32 aCpuMask)
	{
	const TUint32 engaged = iAllEngagedCpusMask;
	Dmb();
	TUint32 o = __atomic_load_n(&iIdlingCpus, __ATOMIC_RELAXED), n;
	do	{
		n = o | aCpuMask;
		if (n == engaged)
			n |= KGlobalIdleFlag;			// every engaged core is going down
		} while (!__atomic_compare_exchange_n(&iIdlingCpus, &o, n, true, __ATOMIC_RELAXED, __ATOMIC_RELAXED));
	Dmb();
	return n & KGlobalIdleFlag;
	}

void TSyncPoint::DoSW(TUint32 aCpuMask)
	{
	const TUint32 all = *iAllEnagedCpusMask;
	Dmb();
	TUint32 o = __atomic_load_n(&iStageAndCPUWaitingMask, __ATOMIC_RELAXED), n, oldStage, newStage;
	do	{
		oldStage = o >> 16;
		TUint32 waiting = o & all;
		if (waiting == all)
			waiting = 0;					// the previous round completed: this is a new one
		waiting |= aCpuMask;
		newStage = oldStage;
		if (waiting == all)
			++newStage;						// the last to arrive releases the round
		n = (newStage << 16) | waiting;
		} while (!__atomic_compare_exchange_n(&iStageAndCPUWaitingMask, &o, n, true, __ATOMIC_RELAXED, __ATOMIC_RELAXED));
	Dmb();
	if ((n & all) == all)
		Sev();
	while (newStage == oldStage)
		{
		Dmb();
		Wfe();
		newStage = __atomic_load_n(&iStageAndCPUWaitingMask, __ATOMIC_RELAXED) >> 16;
		Dmb();
		}
	}

void TBreakableSyncPoint::DoSW(TUint32 aCpuMask)
	{
	const TUint32 all = *iAllEnagedCpusMask;
	Dmb();
	TUint32 o = __atomic_load_n(&iStageAndCPUWaitingMask, __ATOMIC_RELAXED), n;
	do	{
		if (o & 0x80000000u)
			{								// broken (or released): return at once
			Dmb();
			Sev();
			return;
			}
		n = (o & all) | aCpuMask;
		if (n == all)
			n |= 0x80000000u;
		} while (!__atomic_compare_exchange_n(&iStageAndCPUWaitingMask, &o, n, true, __ATOMIC_RELAXED, __ATOMIC_RELAXED));
	Dmb();
	if (n & 0x80000000u)
		Sev();
	while (!(n & 0x80000000u))
		{
		Dmb();
		Wfe();
		n = __atomic_load_n(&iStageAndCPUWaitingMask, __ATOMIC_RELAXED);
		}
	}

void TIdleSupport::DoWFI()
	{
	Dsb();
	__asm__ __volatile__("wfi" : : : "memory");
	}

void TIdleSupport::DoIdleIPI(TUint32 aMask)
	{
	aMask &= iAllEngagedCpusMask;			// never a retired core
	Dsb();									// before any IPI
	if (aMask & 0xFF)
		GIC32(iGlobalIntDistAddress, 0xF00) = ((aMask & 0xFF) << 16) | IDLE_WAKEUP_IPI_VECTOR;	// GICD_SGIR
	}

#ifdef _DEBUG
TInt TIdleSupport::DoClearIdleIPI()
#else
void TIdleSupport::ClearIdleIPI()
#endif
	{
	// As idlehelper.cia, ONE change: the acknowledge takes the highest-priority pending interrupt, and that is not
	// always the idle IPI (a core woken by another interrupt reaches here before the idle IPI is pending at its CPU
	// interface). On GICv2 an acknowledged SGI is consumed: a reschedule or cross-CPU call (TGenericIPI) IPI taken
	// here was lost, and a sender waiting for its call with interrupts masked starves the tick. So an interrupt that
	// is not the idle IPI is put back pending (GICD_SPENDSGIR from its source CPU, or GICD_ISPENDR) before its EOI;
	// the normal interrupt entry takes it once this core leaves the idle handler. A late idle IPI is ignored there.
	Dsb();
	const TUint32 iar = GIC32(iBaseIntIfAddress, 0x0C);		// GICC_IAR
	const TUint32 id = iar & 0x3FF;
	if (id != IDLE_WAKEUP_IPI_VECTOR && id < 1020)
		{
		if (id < 16)
			*(volatile TUint8*)(iGlobalIntDistAddress + 0xF20 + id) = (TUint8)(1u << ((iar >> 10) & 7));	// SPENDSGIR
		else
			GIC32(iGlobalIntDistAddress, 0x200 + (id >> 5) * 4) = 1u << (id & 31);	// GICD_ISPENDR
		Dsb();
		__atomic_add_fetch(&TheIdleForeignAcks, 1, __ATOMIC_RELAXED);
		}
	if (id < 1020)
		GIC32(iBaseIntIfAddress, 0x10) = iar;				// GICC_EOIR
#ifdef _DEBUG
	return (TInt)iar;
#endif
	}

#ifndef _DEBUG
TInt TIdleSupport::DoClearIdleIPI()
	{
	return 0;
	}
#endif

TInt TIdleSupport::IntPending()
	{
	return (TInt)GIC32(iBaseIntIfAddress, 0x18);			// GICC_HPPIR
	}

#endif // __SMP__
