// Portions Copyright (c) Nokia Corporation and/or its subsidiary(-ies)
// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later
/* arm64s_ncutils.cpp -- Phorepoc AArch64 (LP64) SMP backend: per-CPU identity (TPIDR_EL1 = this CPU's
 * TSubScheduler), interrupt masking (DAIF.I), the timestamp (CNTVCT_EL0 / CNTFRQ_EL0), idle, and the kernel's
 * memclr/memset/memcpy. The arm64 sibling of the x86 port
 * Provenance: basis: our x64s_ncutils.cpp; nkern.h (2010, EPL-1.0) signatures; Arm ARM (TPIDR_EL1, DAIF, the
 *   generic timer counter). derived: adapted (Phorepoc). not-read: n/a. */
#include <e32def.h>
#include <nkern.h>
#include <nk_priv.h>

extern "C" {
__attribute__((weak)) EXPORT_C TAny* memclr(TAny* aTrg, TSizeT aLength)
	{ volatile TUint8* d = (volatile TUint8*)aTrg; while (aLength--) *d++ = 0; return aTrg; }
__attribute__((weak)) void* memset(void* d, int c, unsigned long n)
	{ volatile TUint8* p = (volatile TUint8*)d; while (n--) *p++ = (TUint8)c; return d; }
__attribute__((weak)) void* memcpy(void* d, const void* s, unsigned long n)
	{ volatile TUint8* p = (volatile TUint8*)d; const TUint8* q = (const TUint8*)s; while (n--) *p++ = *q++; return d; }
}

EXPORT_C TInt NKern::DisableAllInterrupts()
	{
	TUint64 f;
	__asm__ __volatile__("mrs %0, daif\n\tmsr daifset, #2" : "=r"(f) : : "memory");
	return (TInt)(f & 0x80);
	}
/* The ARM levels (1 = IRQ, 2 = IRQ + FIQ): this kernel takes no FIQs, so every level above 0 masks IRQ; 0 masks
   nothing. The token is the same as DisableAllInterrupts' (RestoreInterrupts takes either). */
EXPORT_C TInt NKern::DisableInterrupts(TInt aLevel)
	{
	TUint64 f;
	__asm__ __volatile__("mrs %0, daif" : "=r"(f) : : "memory");
	if (aLevel > 0)
		__asm__ __volatile__("msr daifset, #2" : : : "memory");
	return (TInt)(f & 0x80);
	}
EXPORT_C void NKern::EnableAllInterrupts() { __asm__ __volatile__("msr daifclr, #2" : : : "memory"); }
EXPORT_C void NKern::RestoreInterrupts(TInt aRestoreData)
	{
	if (aRestoreData & 0x80) __asm__ __volatile__("msr daifset, #2" : : : "memory");
	else __asm__ __volatile__("msr daifclr, #2" : : : "memory");
	}

/* TPIDR_EL1 holds this CPU's TSubScheduler (set by the board when the CPU joins). One mrs: the cheap answer the
 * x64 port had to get from STR / the LAPIC. */
extern "C" TSubScheduler& SubScheduler()
	{
	TSubScheduler* ss;
	__asm__ __volatile__("mrs %0, tpidr_el1" : "=r"(ss));
	return *ss;
	}
EXPORT_C TInt NKern::CurrentCpu() { return (TInt)SubScheduler().iCpuNum; }

EXPORT_C TUint64 NKern::Timestamp()
	{
	TUint64 v;
	__asm__ __volatile__("isb; mrs %0, cntvct_el0" : "=r"(v));
	return v;
	}
EXPORT_C TUint32 NKern::TimestampFrequency()
	{
	TUint64 f;
	__asm__ __volatile__("mrs %0, cntfrq_el0" : "=r"(f));
	return (TUint32)f;
	}
EXPORT_C TUint32 NKern::CpuTimeMeasFreq() { return NKern::TimestampFrequency(); }
/* The idle protocol, as the 2010 nkernsmp/arm/ncutils.cpp NKern::DoIdle (until 2026-12-01 a bare "wfi": no CPU was
 * ever marked idle, so idle DFCs never ran and the board's idle handler -- tick suppression, power plan P5 -- was never
 * called). The null thread calls this with interrupts on; it returns with them on (UnlockIrq).
 * LP64: core retirement needs the per-CPU uncached block (ss.iUncached: the detach/attach counts the power-down and
 * power-up paths share) and a CPU power-up function in the VIB; this kernel has neither yet, so a CPU without
 * ss.iUncached never takes the shutdown path -- it idles as a CPU that core control may not retire. */
extern "C" void NKIdle(TUint32 aStage);
extern "C" void send_irq_ipi(TSubScheduler* aSS);
extern "C" SCpuIdleHandler CpuIdleHandler;			/* arm64s_ncsched.cpp */
struct SArm64PerCpuUncached { TUint32 iDetachCount; TUint32 iAttachCount; TUint32 iPowerOnReq; };	/* = 2010 arm SPerCpuUncached's head */

EXPORT_C SCpuIdleHandler* NKern::CpuIdleHandler()
	{
	return &::CpuIdleHandler;
	}

/* as the 2010 kernel/arm/cinit.cpp NKIdle: the board's idle handler, else wait for an interrupt (the postamble stage
   only reports back, it never sleeps) */
extern "C" void NKIdle(TUint32 aStage)
	{
	SCpuIdleHandler* cih = &CpuIdleHandler;
	if (cih->iHandler)
		(*cih->iHandler)(cih->iPtr, aStage, SubScheduler().iUncached);
	else if (!(aStage & SCpuIdleHandler::EPostamble))
		__asm__ __volatile__("dsb sy; wfi" : : : "memory");	/* interrupts masked: a pending one still wakes it */
	}

void NKern::DoIdle()
	{
	TScheduler& s = TheScheduler;
	TSubScheduler& ss = SubScheduler();	// OK since idle thread locked to CPU
	volatile SArm64PerCpuUncached* u0 = (volatile SArm64PerCpuUncached*)ss.iUncached;
	TUint32 m = ss.iCpuMask;
	TUint32 retire = 0;
	TBool global_defer = FALSE;
	TBool event_kick = FALSE;
	s.iIdleSpinLock.LockIrq();
	TUint32 orig_cpus_not_idle = __e32_atomic_and_acq32(&s.iCpusNotIdle, ~m);
	if (orig_cpus_not_idle == m)
		{
		// all CPUs idle
		if (!s.iIdleDfcs.IsEmpty())
			{
			__e32_atomic_ior_ord32(&s.iCpusNotIdle, m);	// we aren't idle after all
			s.iIdleGeneration ^= 1;
			++s.iIdleGenerationCount;
			s.iIdleSpillCpu = (TUint8)ss.iCpuNum;
			ss.iDfcs.MoveFrom(&s.iIdleDfcs);
			ss.iDfcPendingFlag = 1;
			s.iIdleSpinLock.UnlockIrq();
			NKern::Lock();
			NKern::Unlock();	// process idle DFCs here
			return;
			}
		}
	TBool shutdown_check = u0 && !((s.iThreadAcceptCpus|s.iCCReactivateCpus) & m);	// LP64: u0 (see above)
	if (shutdown_check)
		{
		// check whether this CPU is ready to be powered off
		s.iGenIPILock.LockOnly();
		ss.iEventHandlerLock.LockOnly();
		if ( !((s.iThreadAcceptCpus|s.iCCReactivateCpus) & m) && !ss.iDeferShutdown && !ss.iNextIPI && !ss.iEventHandlersPending)
			{
			for(;;)
				{
				if (s.iCCDeferCount)
					{
					global_defer = TRUE;
					break;
					}
				if (s.iPoweringOff)
					{
					// another CPU might be in the process of powering off
					volatile SArm64PerCpuUncached* u = (volatile SArm64PerCpuUncached*)s.iPoweringOff->iUncached;
					if (u->iDetachCount == s.iDetachCount)
						{
						// still powering off so we must wait
						global_defer = TRUE;
						break;
						}
					}
				TUint32 more = s.CpuShuttingDown(ss);
				retire = SCpuIdleHandler::ERetire;
				if (more)
					retire |= SCpuIdleHandler::EMore;
				s.iPoweringOff = &ss;
				s.iDetachCount = u0->iDetachCount;
				break;
				}
			}
		ss.iEventHandlerLock.UnlockOnly();
		s.iGenIPILock.UnlockOnly();
		}
	if (!retire && ss.iCurrentThread->iSavedSP)
		{
		// rescheduled between entry to NKern::Idle() and here
		// go round again to see if any more threads to pull from other CPUs
		__e32_atomic_ior_ord32(&s.iCpusNotIdle, m);	// we aren't idle after all
		s.iIdleSpinLock.UnlockIrq();
		return;
		}
	if (global_defer)
		{
		// Don't WFI if we're only waiting for iCCDeferCount to reach zero or for
		// another CPU to finish powering down since we might not get another IPI.
		__e32_atomic_ior_ord32(&s.iCpusNotIdle, m);	// we aren't idle after all
		s.iIdleSpinLock.UnlockIrq();
		__snooze();
		return;
		}

	// postamble happens here - interrupts cannot be reenabled
	TUint32 arg = orig_cpus_not_idle & ~m;
	if (arg == 0)
		s.AllCpusIdle();
	s.iIdleSpinLock.UnlockOnly();

	arg |= retire;
	NKIdle(arg);

	// interrupts have not been reenabled
	s.iIdleSpinLock.LockOnly();

	if (retire)
		{
		// we just came back from power down
		u0->iPowerOnReq = 0;
		__e32_io_completion_barrier();
		s.iGenIPILock.LockOnly();
		ss.iEventHandlerLock.LockOnly();
		s.iIpiAcceptCpus |= m;
		s.iCCReactivateCpus |= m;
		s.iCpusGoingDown &= ~m;
		if (s.iPoweringOff == &ss)
			s.iPoweringOff = 0;
		if (ss.iEventHandlersPending)
			event_kick = TRUE;
		ss.iEventHandlerLock.UnlockOnly();
		s.iGenIPILock.UnlockOnly();
		}

	TUint32 ci = __e32_atomic_ior_ord32(&s.iCpusNotIdle, m);
	if (::CpuIdleHandler.iPostambleRequired)
		{
		::CpuIdleHandler.iPostambleRequired = FALSE;
		NKIdle(ci|m|SCpuIdleHandler::EPostamble);
		}
	if (ci == 0)
		s.FirstBackFromIdle();

	if (retire)
		{
		s.iCCReactivateDfc.RawAdd();	// kick load balancer to give us some work
		if (event_kick)
			send_irq_ipi(&ss);	// so that we will process pending events (2010: EQueueEvent_Kick; ours has one kind)
		}
	s.iIdleSpinLock.UnlockIrq();	// reenables interrupts
	}
