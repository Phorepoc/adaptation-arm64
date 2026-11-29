// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

/* arm64_ncsched.cpp -- Phorepoc AArch64 (LP64) backend: TheScheduler, the kernel lock, Reschedule (priority
 * select + __phore_switch), NThread::Create priming, NKFault/NKIdle. Adapted from our amd64 sibling
 * tools/phorepoc-x86/port/x64_ncsched.cpp (same algorithm, AArch64 frame and instructions).
 * Provenance: basis: our x64_ncsched.cpp; the 2010 nkern/x86 ncsched.cia algorithm (EPL-1.0) as described there.
 *   derived: adapted (our own). not-read: n/a. */
#include <e32def.h>
#include <nkern.h>
#include <nk_priv.h>

extern "C" void __phore_switch(void** aOldSPSlot, void* aNewSP);
extern "C" void __phore_board_trampoline(void);
extern "C" void kputs(const char*);
extern "C" TAny* memclr(TAny*, unsigned int);

TScheduler TheScheduler;
/* L3b lazy FP: the board decides whether the next thread may touch the FP/SIMD file (CPACR_EL1.FPEN). */
extern "C" __attribute__((weak)) void board_fpu_switch(NThreadBase*) {}

extern "C" void __phore_thread_unlock(void) { TheScheduler.iKernCSLocked = 0; }

static void halt(const char* why) { kputs(why); for (;;) __asm__ __volatile__("msr daifset, #0xf\n\twfe"); }
extern "C" void ExcFault(TAny*) { halt("\nExcFault\n"); }
EXPORT_C void NKFault(const char* aFile, TInt) { kputs("\nNKFault: "); halt(aFile); }
void NKIdle(TUint32) { __asm__ __volatile__("wfi"); }

SBTraceData BTraceData;
EXPORT_C TBool BTrace::Out(TUint32, TUint32, TUint32, TUint32) { return EFalse; }

EXPORT_C void NKern::Lock()
	{ TInt s = NKern::DisableAllInterrupts(); ++TheScheduler.iKernCSLocked; NKern::RestoreInterrupts(s); }
EXPORT_C NThread* NKern::LockC() { NKern::Lock(); return (NThread*)TheScheduler.iCurrentThread; }
EXPORT_C void NKern::Unlock()
	{
	TInt s = NKern::DisableAllInterrupts();
	if (--TheScheduler.iKernCSLocked == 0 && TheScheduler.iRescheduleNeededFlag)
		TheScheduler.Reschedule();
	NKern::RestoreInterrupts(s);
	}
EXPORT_C TInt NKern::PreemptionPoint()
	{
	if (TheScheduler.iKernCSLocked == 1 && TheScheduler.iRescheduleNeededFlag)
		{ TheScheduler.Reschedule(); TheScheduler.iKernCSLocked = 1; return TRUE; }
	return FALSE;
	}

/* Enter: kernel locked, IRQs masked. Leaves the kernel unlocked. */
void TScheduler::Reschedule()
	{
	TScheduler& s = TheScheduler;
	s.iRescheduleNeededFlag = 0;
	NThreadBase* next = (NThreadBase*)s.First();
	NThreadBase* old = s.iCurrentThread;
	if (next && next != old)
		{
		s.iCurrentThread = next;
		board_fpu_switch(next);
		__phore_switch((void**)&old->iSavedSP, (void*)next->iSavedSP);
		}
	s.iKernCSLocked = 0;
	}

void TScheduler::YieldTo(NThreadBase*) { TheScheduler.iRescheduleNeededFlag = 1; Reschedule(); }

/* Prime the frame __phore_switch pops (SThreadStack): x19 = entry, x20 = arg, x30 = the trampoline. */
TInt NThread::Create(SNThreadCreateInfo& aInfo, TBool aInitial)
	{
	TInt r = NThreadBase::Create(aInfo, aInitial);
	if (r != KErrNone || aInitial)
		return r;
	TLinAddr sp = (((TLinAddr)aInfo.iStackBase + (TLinAddr)aInfo.iStackSize) & ~(TLinAddr)0xF) - sizeof(SThreadStack);
	SThreadStack* f = (SThreadStack*)sp;
	memclr(f, sizeof(*f));
	f->iX19 = (TLinAddr)aInfo.iFunction;
	f->iX20 = (TLinAddr)aInfo.iParameterBlock;
	f->iLr = (TLinAddr)__phore_board_trampoline;
	iSavedSP = sp;
	return KErrNone;
	}

void NThread::GetUserContext(TArm64RegSet&) {}
void NThread::ModifyUsp(TLinAddr) {}
void NThreadBase::ForceExit() {}
void NThreadBase::OnKill() {}
void NThreadBase::OnExit() {}
