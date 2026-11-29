// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

// xa_nkern.cpp -- Phorepoc AArch64 (LP64): the nanokernel-API tail only the full kernel (ekern) references.
// Adapted from the amd64 sibling tools/phorepoc-x86/port/x64ekern/xe_nkern.cpp (same logic; AArch64 registers).
// Provenance: basis: our xe_nkern.cpp; nkernsmp/x86/ncutils.cpp + ncthrd.cpp (EPL-1.0) as described there.
//   derived: adapted (our own). not-read: n/a. A64_TODO = honest first cut.
#define __INCLUDE_NTHREADBASE_DEFINES__
#include <nk_priv.h>
#include <nk_plat.h>
#include <ncern.h>

extern "C" TSubScheduler& SubScheduler();		// arm64s_ncutils.cpp
extern "C" void kputs(const char*);

/* Boot-time nanokernel init (nkernsmp/x86/ncutils.cpp NKern::Init0) */
extern "C" __attribute__((weak)) void InterruptInit0() {}
static TUint32 TimerMax;		// x86 keeps it in TSchedulerX; our TSchedulerX is opaque
void NKern::Init0(TAny* a)
	{
	SVariantInterfaceBlock* v = (SVariantInterfaceBlock*)a;
	TheScheduler.iVIB = v;
	__NK_ASSERT_ALWAYS(v && v->iVer==0 && v->iSize==sizeof(SVariantInterfaceBlock));
	for (TInt i=0; i<KMaxCpus; ++i)
		{
		TSubScheduler& ss = TheSubSchedulers[i];
		ss.iSSX.iTimestampOffset = 0;
		v->iCpuFreqR[i] = 0;
		v->iTimerFreqR[i] = 0;
		}
	TimerMax = (TUint32)(v->iMaxTimerClock / 128);
	InterruptInit0();
	}

TUint32 NKern::IdleGenerationCount()
	{
	return TheScheduler.iIdleGenerationCount;
	}

EXPORT_C TInt NKern::TimesliceTicks(TUint32 aMicroseconds)
	{
	TUint64 mf = TimerMax;
	TUint64 ticks = (mf*TUint64(aMicroseconds) + UI64LIT(999999)) / UI64LIT(1000000);
	return ticks > TUint64(KMaxTInt) ? KMaxTInt : (TInt)ticks;
	}

EXPORT_C TBool NKern::KernelLocked(TInt aCount)
	{
	TInt irq = NKern::DisableAllInterrupts();
	TInt c = SubScheduler().iKernLockCount;
	NKern::RestoreInterrupts(irq);
	if (!c)
		return EFalse;
	return (aCount==0 || aCount==c);
	}

// A64_TODO: the cross-CPU crash handshake + crash debugger; first cut halts this CPU.
void NKern::NotifyCrash(const TAny*, TInt)
	{
	NKern::DisableAllInterrupts();
	kputs("\nCRASH (NKern::NotifyCrash); kernel-text words on the stack (for addr2line):\n");
	extern char _start[], __init_array_start[];		// link.ld: the image's text + rodata
	const TUint64* sp; __asm__ __volatile__("mov %0, sp" : "=r"(sp));
	for (TInt i = 0, shown = 0; i < 1024 && shown < 16; ++i)
		{
		TUint64 w = sp[i];
		if (w >= (TUint64)_start && w < (TUint64)__init_array_start)
			{
			char b[20]; b[0] = ' '; b[1] = ' ';
			for (TInt k = 0; k < 16; ++k) b[2+k] = "0123456789abcdef"[(w >> (60-4*k)) & 15];
			b[18] = '\n'; b[19] = 0; kputs(b); ++shown;
			}
		if (((TLinAddr)(sp + i + 1) & 0x3FFF) == 0) break;		// stop at a 16 KB stack boundary
		}
	// (P64-14) the board's last words + an SD log flush: without it this spin (interrupts off) left the crash only in
	// RAM, the tick stopped and the trial watchdog reset the board -- the Control Panel boots' silent "26 s stop"
	// (boot 3220: the print lock's last owner = this function)
	extern void A64CrashFlush() __attribute__((weak));
	if (&A64CrashFlush)
		A64CrashFlush();
	for (;;) __asm__ __volatile__("wfe");
	}

// The board brings the APs up (PSCI CPU_ON, L4); A64_TODO: hand aInfo to a parked AP.
__attribute__((weak)) TInt NKern::BootAP(volatile SAPBootInfo*)
	{
	return KErrNotSupported;
	}

// A64_TODO (L6): the user register frame.
EXPORT_C void NKern::ThreadGetUserContext(NThread*, TAny*, TUint32& aAvailRegistersMask)
	{
	aAvailRegistersMask = 0;
	}

extern "C" void send_ipi(TUint32 aCpuId, TUint32 aVector);	// arm64s_ncsched.cpp
TInt NKern::QueueUserModeCallback(NThreadBase* aThread, TUserModeCallback* aCallback)
	{
	__e32_memory_barrier();
	if (aCallback->iNext != KUserModeCallbackUnqueued)
		return KErrInUse;
	if (aThread->i_NThread_Initial)
		return KErrArgument;
	TInt result = KErrDied;
	NKern::Lock();
	TUserModeCallback* listHead = aThread->iUserModeCallbacks;
	do	{
		if (TLinAddr(listHead) & 3)
			goto done;
		aCallback->iNext = listHead;
		} while (!__e32_atomic_cas_ord_ptr(&aThread->iUserModeCallbacks, &listHead, aCallback));
	result = KErrNone;
	if (!listHead)
		{
		TInt current = aThread->iCurrent;
		if (current)
			{
			TInt cpu = current & NSchedulable::EReadyCpuMask;
			if (cpu != NKern::CurrentCpu())
				send_ipi(TheSubSchedulers[cpu].iSSX.iCpuId, RESCHED_IPI_VECTOR);
			}
		}
done:
	NKern::Unlock();
	return result;
	}

/* Spin locks (ncutilf.cia) */
EXPORT_C TRWSpinLock::TRWSpinLock(TUint) { iLock = 0; }
EXPORT_C TBool TSpinLock::FlashIrq()
	{
	UnlockIrq();
	LockIrq();
	return ETrue;
	}
EXPORT_C TBool TSpinLock::FlashIrqRestore(TInt aIrq)
	{
	UnlockIrqRestore(aIrq);
	LockIrq();
	return ETrue;
	}

// aRequest ? "are interrupts enabled" : "are interrupts disabled" (DAIF.I)
TBool InterruptsStatus(TBool aRequest)
	{
	TUint64 d;
	__asm__ __volatile__("mrs %0, daif" : "=r"(d));
	TBool on = !(d & (1u << 7));
	return aRequest ? on : !on;
	}

/* BTrace: OFF in this port (stubs); handler/filter registration is real. */
EXPORT_C TBool BTrace::OutX(TUint32, TUint32, TUint32, TUint32) { return EFalse; }
EXPORT_C TBool BTrace::OutN(TUint32, TUint32, TUint32, const TAny*, TInt) { return EFalse; }
EXPORT_C TBool BTrace::OutNX(TUint32, TUint32, TUint32, const TAny*, TInt) { return EFalse; }
EXPORT_C TBool BTrace::OutBig(TUint32, TUint32, const TAny*, TInt) { return EFalse; }
static TInt BTraceDefaultControl(BTrace::TControl, TAny*, TAny*) { return KErrNotSupported; }
EXPORT_C void BTrace::SetHandlers(BTrace::THandler aNewHandler, BTrace::TControlFunction aNewControl,
	BTrace::THandler& aOldHandler, BTrace::TControlFunction& aOldControl)
	{
	BTrace::TControlFunction nc = aNewControl ? aNewControl : &BTraceDefaultControl;
	TInt irq = NKern::DisableAllInterrupts();
	aOldHandler = BTraceData.iHandler;
	aOldControl = BTraceData.iControl;
	BTraceData.iHandler = aNewHandler;
	BTraceData.iControl = nc;
	NKern::RestoreInterrupts(irq);
	}
EXPORT_C TInt BTrace::SetFilter(TUint aCategory, TInt aValue)
	{
	if (!IsSupported(aCategory))
		return KErrNotSupported;
	TUint8* filter = BTraceData.iFilter+aCategory;
	TUint oldValue = *filter;
	if (TUint(aValue)<=1u)
		oldValue = __e32_atomic_swp_ord8(filter, (TUint8)aValue);
	return oldValue;
	}

extern "C" void __cxa_pure_virtual()
	{
	NKFault("pure virtual", 0);
	}
