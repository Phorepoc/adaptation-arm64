// Portions Copyright (c) Nokia Corporation and/or its subsidiary(-ies)
// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later
// xa_kernel.cpp -- Phorepoc AArch64 (LP64): the kernel-level (ekern) arch backend. AArch64 siblings of
// kernel/{x86,arm}/{ckernel,cexec,cutils,csched} + klib/arm/cumem. Adapted from the amd64 sibling
// the amd64 kernel's xe_kernel.cpp.
// Provenance: basis: our xe_kernel.cpp; kernel/x86/ckernel.cpp + cinit.cpp (EPL-1.0: DefaultExcTrapHandler,
//   P::NewProcess / GetNewThread shape); Arm ARM (AAPCS64 callee-saved set, CNTVCT_EL0). derived: adapted.
//   not-read: n/a. TODO = honest first cut.
#include <memmodel.h>
#include <kernel/cache.h>
#include <u32std.h>

extern "C" void kputs(const char*);

/******************************************************************************
 * User-memory access. TODO: unprivileged LDTR/STTR copies (EL0 permission checks by the MMU) and the
 * fault-recovering path (a data abort inside the copy -> Exc::Dispatch -> the thread's TExcTrap). First cut:
 * a range check against the user window + memcpy.
 ******************************************************************************/
static inline void UserCheck(const TAny* aAddr, TInt aLength)
	{
	TLinAddr s = (TLinAddr)aAddr, e = s + (TUint)aLength;
	if (aLength == 0)
		return;		// nothing is touched (CloseCreatedHeap copies 0 handles from a NULL list)
	if (aLength<0 || e<s || s<KUserWindowBase || e>KUserMemoryLimit)	// the LP64 layout: the low 4 GB is never user memory
		{
		// as a fault inside the copy would end on real hardware (Exc::Dispatch): the thread is panicked
		// KERN-EXEC 3; with a fast mutex held (EF_C execs) there is no clean way out yet: TODO the TExcTrap path
		Kern::Printf("arm64 bad user pointer %lx length %d (from %lx)", (TUint64)s, aLength, (TUint64)__builtin_return_address(0));
		if (NKern::HeldFastMutex())
			NKFault("user ptr outside the user window", (TInt)(s>>12));
		K::PanicKernExec(ECausedException);
		}
	}
extern "C" TBool Arm64_CallerIsUser();
extern "C" __attribute__((weak)) TBool Arm64_CallerIsUser() { return EFalse; }	// the exec path
static inline void KUCheck(const TAny* aAddr, TInt aLength)
	{
	if (Arm64_CallerIsUser())
		UserCheck(aAddr, aLength);
	}

extern "C" {
EXPORT_C void umemget(TAny* aK, const TAny* aU, TInt aLen)   { UserCheck(aU, aLen); memcpy(aK, aU, aLen); }
EXPORT_C void umemget32(TAny* aK, const TAny* aU, TInt aLen) { UserCheck(aU, aLen); memcpy(aK, aU, aLen); }
EXPORT_C void umemput(TAny* aU, const TAny* aK, TInt aLen)   { UserCheck(aU, aLen); memcpy(aU, aK, aLen); }
EXPORT_C void umemput32(TAny* aU, const TAny* aK, TInt aLen) { UserCheck(aU, aLen); memcpy(aU, aK, aLen); }
EXPORT_C void umemset(TAny* aU, const TUint8 aV, TInt aLen)  { UserCheck(aU, aLen); memset(aU, aV, aLen); }
EXPORT_C void kumemget(TAny* aK, const TAny* aA, TInt aLen)   { KUCheck(aA, aLen); memcpy(aK, aA, aLen); }
EXPORT_C void kumemget32(TAny* aK, const TAny* aA, TInt aLen) { KUCheck(aA, aLen); memcpy(aK, aA, aLen); }
EXPORT_C void kumemput(TAny* aA, const TAny* aK, TInt aLen)   { KUCheck(aA, aLen); memcpy(aA, aK, aLen); }
EXPORT_C void kumemput32(TAny* aA, const TAny* aK, TInt aLen) { KUCheck(aA, aLen); memcpy(aA, aK, aLen); }
EXPORT_C void kumemset(TAny* aA, const TUint8 aV, TInt aLen)  { KUCheck(aA, aLen); memset(aA, aV, aLen); }
EXPORT_C void kumemget_no_paging_assert(TAny* aK, const TAny* aA, TInt aLen) { kumemget(aK, aA, aLen); }
EXPORT_C void kumemput_no_paging_assert(TAny* aA, const TAny* aK, TInt aLen) { kumemput(aA, aK, aLen); }
EXPORT_C void pagecpy(TAny* aTrg, const TAny* aSrc) { memcpy(aTrg, aSrc, KPageSize); }
void uumemcpy(TAny* aD, const TAny* aS, TInt aLen) { UserCheck(aS, aLen); UserCheck(aD, aLen); memmove(aD, aS, aLen); }
void uumemcpy32(TAny* aD, const TAny* aS, TInt aLen) { uumemcpy(aD, aS, aLen); }
}

static inline TBool UserRangeBad(const TAny* aAddr, TInt aSize)
	{
	TLinAddr s = (TLinAddr)aAddr, e = s + (TUint)aSize;
	return (aSize<0 || e<s || s<KUserWindowBase || e>KUserMemoryLimit);
	}
// vectors.S: NULL = copied, else the address that could not be accessed
extern "C" TAny* a64_safe_copy(TAny* aDest, const TAny* aSrc, TUint64 aSize);
TAny* K::USafeRead(const TAny* aSrc, TAny* aDest, TInt aSize)
	{ return UserRangeBad(aSrc,aSize) ? (TAny*)aSrc : a64_safe_copy(aDest,aSrc,aSize); }
TAny* K::USafeWrite(TAny* aDest, const TAny* aSrc, TInt aSize)
	{ return UserRangeBad(aDest,aSize) ? aDest : a64_safe_copy(aDest,aSrc,aSize); }
EXPORT_C TAny* Kern::SafeRead(const TAny* aSrc, TAny* aDest, TInt aSize) { return aSize>0 ? a64_safe_copy(aDest,aSrc,aSize) : NULL; }
EXPORT_C TAny* Kern::SafeWrite(TAny* aDest, const TAny* aSrc, TInt aSize) { return aSize>0 ? a64_safe_copy(aDest,aSrc,aSize) : NULL; }
EXPORT_C TAny* Kern::KUSafeRead(const TAny* aSrc, TAny* aDest, TInt aSize)
	{ return Arm64_CallerIsUser() ? K::USafeRead(aSrc,aDest,aSize) : Kern::SafeRead(aSrc,aDest,aSize); }
EXPORT_C TAny* Kern::KUSafeWrite(TAny* aDest, const TAny* aSrc, TInt aSize)
	{ return Arm64_CallerIsUser() ? K::USafeWrite(aDest,aSrc,aSize) : Kern::SafeWrite(aDest,aSrc,aSize); }
EXPORT_C TInt Kern::KUSafeInc(TInt& aValue)
	{
	KUCheck(&aValue, sizeof(TInt));
	TInt o;
	do	{ o = aValue; if (o<=0) return o; } while (!__sync_bool_compare_and_swap(&aValue, o, o+1));
	return o;
	}
EXPORT_C TInt Kern::KUSafeDec(TInt& aValue)
	{
	KUCheck(&aValue, sizeof(TInt));
	TInt o;
	do	{ o = aValue; if (o<=0) return o; } while (!__sync_bool_compare_and_swap(&aValue, o, o-1));
	return o;
	}

/******************************************************************************
 * Exception traps: setjmp/longjmp for kernel code. iState (TUint32[26]) = x19..x30, sp (13 x 8 bytes).
 * Trap saves the caller's callee-saved set and tail-calls the C++ bookkeeping (whose plain ret returns 0 to
 * Trap's caller); Exception does the bookkeeping, restores the set and returns aResult from Trap.
 ******************************************************************************/
extern "C" {
void DefaultExcTrapHandler(TExcTrap* xt, DThread*, TAny*) { xt->Exception(KErrBadDescriptor); }
void IpcExcHandler(TExcTrap* xt, DThread* aThread, TAny* aContext) { DThread::IpcExcHandler(xt, aThread, aContext); }
TInt Arm64_ExcTrapEnter(TExcTrap* aTrap, TExcTrapHandler aHandler)
	{
	DThread* t = TheCurrentThread;
	aTrap->iHandler = aHandler ? aHandler : &DefaultExcTrapHandler;
	aTrap->iThread = t;
	t->iExcTrap = aTrap;
	return 0;
	}
TInt Arm64_IpcExcTrapEnter(TIpcExcTrap* aTrap, DThread* aClient)
	{
	Arm64_ExcTrapEnter(aTrap, &IpcExcHandler);
	aTrap->iThread->iIpcClient = aClient;
	return 0;
	}
void Arm64_ExcTrapLeave(TExcTrap* aTrap)
	{
	DThread* t = aTrap->iThread;
	t->iExcTrap = NULL;
	t->iPagingExcTrap = NULL;
	}
TInt Arm64_PagingExcTrapEnter(TPagingExcTrap* aTrap)
	{
	DThread* t = TheCurrentThread;
	aTrap->iThread = t;
	t->iPagingExcTrap = aTrap;
	return 0;
	}
void Arm64_PagingExcTrapLeave(TPagingExcTrap* aTrap) { aTrap->iThread->iPagingExcTrap = NULL; }
}

#define A64_SAVE_CALLEE		"stp x19, x20, [x0, #0]\n stp x21, x22, [x0, #16]\n stp x23, x24, [x0, #32]\n" \
							"stp x25, x26, [x0, #48]\n stp x27, x28, [x0, #64]\n stp x29, x30, [x0, #80]\n" \
							"mov x9, sp\n str x9, [x0, #96]\n"
#define A64_RESUME_CALLEE	"ldp x19, x20, [x0, #0]\n ldp x21, x22, [x0, #16]\n ldp x23, x24, [x0, #32]\n" \
							"ldp x25, x26, [x0, #48]\n ldp x27, x28, [x0, #64]\n ldp x29, x30, [x0, #80]\n" \
							"ldr x9, [x0, #96]\n mov sp, x9\n mov w0, w1\n ret\n"
#define A64_LEAVE(fn)		"stp x0, x1, [sp, #-16]!\n bl " fn "\n ldp x0, x1, [sp], #16\n"

EXPORT_C __attribute__((naked)) TInt TExcTrap::Trap()
	{ __asm__(A64_SAVE_CALLEE "mov x1, xzr\n b Arm64_ExcTrapEnter\n"); }
EXPORT_C __attribute__((naked)) TInt TExcTrap::Trap(TExcTrapHandler)
	{ __asm__(A64_SAVE_CALLEE "b Arm64_ExcTrapEnter\n"); }
__attribute__((naked)) TInt TIpcExcTrap::Trap(DThread*)
	{ __asm__(A64_SAVE_CALLEE "b Arm64_IpcExcTrapEnter\n"); }
EXPORT_C __attribute__((naked)) void TExcTrap::Exception(TInt)
	{ __asm__(A64_LEAVE("Arm64_ExcTrapLeave") A64_RESUME_CALLEE); }
__attribute__((naked)) TInt TPagingExcTrap::Trap()
	{ __asm__(A64_SAVE_CALLEE "b Arm64_PagingExcTrapEnter\n"); }
__attribute__((naked)) void TPagingExcTrap::Exception(TInt)
	{ __asm__(A64_LEAVE("Arm64_PagingExcTrapLeave") A64_RESUME_CALLEE); }

TBool TIpcExcTrap::IsTIpcExcTrap()
	{
	return iHandler == &IpcExcHandler;
	}
// whose address was bad in an IPC copy (memmodel/epoc/flexible/x86/xkernel.cpp, EPL-1.0): the client's (the copy returns
// KErrBadDescriptor) or this thread's own (it is panicked)
extern TLinAddr Arm64_ExcFaultAddress(TAny* aContext);	// xa_exec.cpp
TIpcExcTrap::TExcLocation TIpcExcTrap::ExcLocation(DThread* aThread, TAny* aContext)
	{
	const TLinAddr va = Arm64_ExcFaultAddress(aContext);
	const TLinAddr alias = ((DMemModelThread*)aThread)->iAliasLinAddr;
	const TLinAddr low = 7;		// the copy may start at the aligned word below the address
	if (alias ? (va ^ alias) < (TLinAddr)KPageSize
			: va >= (iRemoteBase & ~low) && va - (iRemoteBase & ~low) < iSize + (iRemoteBase & low))
		return EExcRemote;
	if (iLocalBase && va >= (iLocalBase & ~low) && va - (iLocalBase & ~low) < iSize + (iLocalBase & low))
		return EExcLocal;
	return EExcUnknown;
	}

// Exc::Dispatch / Exc::Fault: xa_exec.cpp.
void UserReadFault(TLinAddr) { NKFault("UserReadFault", 0); }
void UserWriteFault(TLinAddr) { NKFault("UserWriteFault", 0); }

/******************************************************************************
 * Threads and processes
 ******************************************************************************/
void DThread::EpocThreadFunction(TAny* aPtr)
	{
	SThreadCreateInfo& info = *(SThreadCreateInfo*)aPtr;
	DThread* t = TheCurrentThread;
	if (t->iThreadType != EThreadUser)
		Kern::Exit((*info.iFunction)(info.iPtr));		// kernel thread: never returns
	extern void Arm64_EnterUser(DThread*, SThreadCreateInfo&);	// xa_exec.cpp
	Arm64_EnterUser(t, info);
	}

class DArm64PlatThread : public DMemModelThread
	{
public:
	// kernel/arm/ckernel.cpp ~DArmPlatThread: gives back the thread's own message (256 bytes of MsgChunk, which holds 8192:
	// without it the kernel could create no thread any more after about 8000), its handles and its extra context
	virtual ~DArm64PlatThread() { DThread::Destruct(); }
	virtual TInt Context(TDes8& aDes) { aDes.SetLength(0); return KErrNotSupported; }	// TODO
	// memmodel/epoc/flexible/x86/xkernel.cpp (EPL-1.0) SetupContext: the thread runs in its process's space
	virtual TInt SetupContext(SThreadCreateInfo&)
		{
		iNThread.SetAddressSpace(iOwningProcess);
		iNThread.SetAttributes(KThreadAttAddressSpace);
		iCpuRestoreCookie = -1;
		return KErrNone;
		}
	virtual void DoExit2() {}
	};
class DArm64PlatProcess : public DMemModelProcess
	{
public:
	virtual TInt GetNewThread(DThread*& aThread, SThreadCreateInfo&)
		{
		DArm64PlatThread* pT = (DArm64PlatThread*)aThread;
		if (pT)
			new (pT) DArm64PlatThread;
		else
			{
			pT = new DArm64PlatThread;
			if (!pT)
				return KErrNoMemory;
			aThread = (DThread*)pT;
			}
		pT->iOwningProcess = this;
		return KErrNone;
		}
	};
DProcess* P::NewProcess()
	{
	return new DArm64PlatProcess;
	}

// flexible memmodel (minit.cpp): the scheduler's process-switch handler. Address-space switch = TTBR0 + ASID;
// TODO with the first user process. Kernel threads share the kernel space: nothing to do.
void DoProcessSwitch()
	{
	}	// the address-space switch is board_switch_as (xa_exec.cpp), called by the arm64 scheduler

#ifdef __SMP__
void M::Init2AP()
	{
	DThread& t = Kern::CurrentThread();
	SubScheduler().iAddressSpace = t.iOwningProcess;
	t.iNThread.SetAddressSpace(t.iOwningProcess);
	t.iNThread.SetAttributes(KThreadAttAddressSpace);
	}
#endif

TInt A::CallSupervisorFunction(TSupervisorFunction aFunction, TAny* aParameter)
	{
	return (*aFunction)(aParameter);
	}

/* Busy-wait in nanoseconds on the generic timer (no calibration needed). */
void K::DoNanoWait(TUint32 aInterval)
	{
	TUint64 f, t0, t;
	__asm__ __volatile__("mrs %0, cntfrq_el0; isb; mrs %1, cntvct_el0" : "=r"(f), "=r"(t0));
	TUint64 n = (TUint64)aInterval * f / 1000000000u + 1;
	do	{ __asm__ __volatile__("isb; mrs %0, cntvct_el0" : "=r"(t)); } while (t - t0 < n);
	}

// The FP/SIMD unit exists on every AArch64 core: 32 double registers + Advanced SIMD = what the 2010 ARM kernel
// (kernel/arm/cutils.cpp) reports for a VFPv3 core with NEON. HAL EHardwareFloatingPoint reads this; the software
// installer refused every VFP-built 32-bit SIS (SoP64 runs them) while it said "none" (-10258, SkyForce 1.32).
TInt K::FloatingPointTypes(TUint32& aTypes) { aTypes = EFpTypeVFPv3; return KErrNone; }
TInt K::FloatingPointSystemId(TUint32& aSysId) { aSysId = 0; return KErrNotSupported; }

// PSCI SYSTEM_RESET / SYSTEM_OFF: board/am_power.cpp, through board/psci.h's conduit.
extern "C" void Arm64BoardFatal(const char* aCat, TInt aCatLen, TInt aFault) __attribute__((weak));
EXPORT_C void Kern::Restart(TInt aMode)
	{
	kputs("\nKern::Restart\n");
	// the board's last words + an SD log flush: a spin here with interrupts off stops the tick that feeds the
	// trial watchdog, which reset the board ~16 s later with this line still in RAM (the Control Panel boots' "26 s stop")
	if (&Arm64BoardFatal)
		Arm64BoardFatal("Kern::Restart", 13, aMode);
	NKern::DisableAllInterrupts();
	for (;;) __asm__ __volatile__("wfe");
	}

// Executive tables + the svc dispatcher: xa_exec.cpp.

/* C++ runtime: the kernel heap */
TAny* operator new(TSizeT aSize) __NO_THROW		{ return Kern::Alloc(aSize); }
TAny* operator new[](TSizeT aSize) __NO_THROW	{ return Kern::Alloc(aSize); }
void operator delete(TAny* aPtr) __NO_THROW		{ Kern::Free(aPtr); }
void operator delete[](TAny* aPtr) __NO_THROW	{ Kern::Free(aPtr); }

