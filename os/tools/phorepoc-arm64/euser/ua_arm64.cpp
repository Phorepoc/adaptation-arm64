// Portions Copyright (c) Nokia Corporation and/or its subsidiary(-ies)
// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

// ua_arm64.cpp -- rung L7: the AArch64 LP64 euser arch layer, first cut (siblings of euser/epoc/x86/uc_exec.cia,
// uc_exe.cia + uc_exe.cpp, uc_trp.cia + uc_trp.cpp, uc_utl.cpp). C++ wherever the x86 original was asm only for
// speed; asm only where register state IS the job (the entry point, TTrap::Trap / DoLeave).
//   - (the exec stubs: ua_exec_stubs.cpp; the EXE entry: ua_exe.cpp)
//   - TTrap::Trap / User::Leave (a setjmp/longjmp of the AAPCS64 callee-saved registers into TTrap::iState, F62).
// Provenance: basis: euser/epoc/x86/uc_*.cia/.cpp (EPL-1.0, 2010 baseline), our x64user/xu_*.cpp (the amd64
// siblings). derived: adapted (our own, AArch64). not-read: n/a.
#include <e32svr.h>
#include <e32atomics.h>
#include <u32exec.h>
#include "us_std.h"
#include <e32hashtab.h>

// The exec stubs themselves: ua_exec_stubs.cpp (a TU of their own, see there).

void ExitCurrentThread(TExitType aType, TInt aReason, const TDesC8* aCategory)
	{
	Exec::ThreadKill(KCurrentThreadHandle, aType, aReason, aCategory);
	}

// RThread::RequestComplete (uc_exec.cia): take the status pointer atomically, write the reason, signal.
EXPORT_C void RThread::RequestComplete(TRequestStatus*& aStatus, TInt aReason) const
	{
	TRequestStatus* s = (TRequestStatus*)__atomic_exchange_n(&aStatus, (TRequestStatus*)NULL, __ATOMIC_SEQ_CST);
	if (s)
		{
		*(TInt*)s = aReason;
		Exec::ThreadRequestSignal(iHandle);
		}
	}

// ---- RFastLock (uc_utl.cia; the x64user/xu_utl.cpp C++ form): iCount 0 = free, -1 = held, < -1 = waiters
EXPORT_C void RFastLock::Wait()
	{
	if ((TInt)__e32_atomic_add_ord32(&iCount, TUint32(-1)) < 0)		// the OLD value
		Exec::SemaphoreWait(iHandle, 0);
	}
EXPORT_C TInt RFastLock::Poll()
	{
	TUint32 expect = 0;
	return __e32_atomic_cas_ord32(&iCount, &expect, TUint32(-1)) ? KErrNone : KErrTimedOut;
	}
EXPORT_C void RFastLock::Signal()
	{
	if ((TInt)__e32_atomic_add_ord32(&iCount, 1) < -1)				// OLD < -1: somebody is waiting
		Exec::SemaphoreSignal1(iHandle);
	}

// ---- uc_i64: the 64 x 64 -> 128-bit multiply
#include <e32math.h>
EXPORT_C void Math::UMul64(TUint64 aX, TUint64 aY, TUint64& aHigh, TUint64& aLow)
	{
	const unsigned __int128 p = (unsigned __int128)aX * aY;
	aHigh = (TUint64)(p >> 64);
	aLow = (TUint64)p;
	}

// ---- the default hashes (uc_utl.cia): the x86 port's C++ transcription (x64user/xu_utl.cpp, ours), as is
const TUint32 KGolden = 0x9E3779B9u;

TUint32 DefaultStringHash(const TUint8* aPtr, TInt aLen)
	{
	TUint32 h = 0;
	for (; aLen >= 4; aLen -= 4, aPtr += 4)
		h = (h ^ (aPtr[0] | (aPtr[1]<<8) | (aPtr[2]<<16) | ((TUint32)aPtr[3]<<24))) * KGolden;
	if (aLen)
		{
		TUint32 x = aPtr[0];
		if (aLen >= 2) x |= aPtr[1]<<8;
		if (aLen > 2) x |= aPtr[2]<<16;
		h = (h ^ x) * KGolden;
		}
	return h;
	}

static inline TUint32 Rol8(TUint32 a)	{ return (a<<8) | (a>>24); }

TUint32 DefaultWStringHash(const TUint16* aPtr, TInt aLen)		// aLen in BYTES
	{
	TUint32 h = 0;
	for (; aLen >= 8; aLen -= 8, aPtr += 4)
		{
		TUint32 lo = aPtr[0] | ((TUint32)aPtr[1]<<16), hi = aPtr[2] | ((TUint32)aPtr[3]<<16);
		h = (h ^ lo ^ Rol8(hi)) * KGolden;
		}
	if (aLen)
		{
		if (aLen > 4)
			h ^= Rol8(aPtr[2]);
		TUint32 x = aPtr[0];
		if (aLen >= 4) x |= (TUint32)aPtr[1]<<16;
		h = (h ^ x) * KGolden;
		}
	return h;
	}

EXPORT_C TUint32 DefaultHash::Integer(const TInt& aInt)
	{
	return (TUint32)aInt * KGolden;
	}

// ---- the C++ runtime's scalar delete (the ARM euser gets it from its compiler support library)
void operator delete(TAny* aPtr) throw() { User::Free(aPtr); }
void operator delete[](TAny* aPtr) throw() { User::Free(aPtr); }
// the plain global new for size_t = unsigned long (e32cmn.h declares new(TUint), the 32-bit mangling; the ARM build
// takes these from the compiler support library as well): User::Alloc, NULL on failure (the __NO_THROW contract)
void* operator new(unsigned long aSize) throw() { return User::Alloc((TInt)aSize); }
void* operator new[](unsigned long aSize) throw() { return User::Alloc((TInt)aSize); }

// The EXE entry (_E32Startup, RunThread, the exception resume): ua_exe.cpp, linked into each EXE (eexe.lib).

// ---- TTrap (uc_trp.cia / uc_trp.cpp). TTrap::Trap saves the AAPCS64 callee-saved state (x19-x30, sp, d8-d15 =
// 168 bytes) in iState (F62: 0x30 TInts under LP64), zeroes the result, links the frame (Exec::PushTrapFrame) and
// returns 0; User::Leave pops it and DoLeave reloads the state, so Trap "returns" again, with 1.
GLREF_C void Panic(TCdtPanic);
__ASSERT_COMPILE(_FOFF(TTrap, iResult) == 200);		// the asm below stores aResult's address there
extern "C" void Arm64DoTrap(TTrap* aFrame)
	{
	TTrapHandler* pH = Exec::PushTrapFrame(aFrame);
	if (pH)
		pH->Trap();
	}
__asm__(
	".text\n"
	".globl _ZN5TTrap4TrapERi\n"
	".type _ZN5TTrap4TrapERi, %function\n"
	"_ZN5TTrap4TrapERi:\n"					// TInt TTrap::Trap(TInt& aResult): x0 = this, x1 = &aResult
	"	stp x19, x20, [x0, #0]\n"
	"	stp x21, x22, [x0, #16]\n"
	"	stp x23, x24, [x0, #32]\n"
	"	stp x25, x26, [x0, #48]\n"
	"	stp x27, x28, [x0, #64]\n"
	"	stp x29, x30, [x0, #80]\n"
	"	mov x2, sp\n"
	"	str x2, [x0, #96]\n"
	"	stp d8, d9, [x0, #104]\n"
	"	stp d10, d11, [x0, #120]\n"
	"	stp d12, d13, [x0, #136]\n"
	"	stp d14, d15, [x0, #152]\n"
	"	str wzr, [x1]\n"
	"	str x1, [x0, #200]\n"			// iResult
	"	mov x19, x0\n"
	"	bl Arm64DoTrap\n"
	"	ldr x30, [x19, #88]\n"
	"	ldr x19, [x19, #0]\n"
	"	mov w0, #0\n"
	"	ret\n"
	".size _ZN5TTrap4TrapERi, .-_ZN5TTrap4TrapERi\n"
	".globl Arm64DoLeave\n"
	".type Arm64DoLeave, %function\n"
	"Arm64DoLeave:\n"						// x0 = the TTrap: reload its state, return 1 from Trap
	"	ldp x19, x20, [x0, #0]\n"
	"	ldp x21, x22, [x0, #16]\n"
	"	ldp x23, x24, [x0, #32]\n"
	"	ldp x25, x26, [x0, #48]\n"
	"	ldp x27, x28, [x0, #64]\n"
	"	ldp x29, x30, [x0, #80]\n"
	"	ldr x2, [x0, #96]\n"
	"	mov sp, x2\n"
	"	ldp d8, d9, [x0, #104]\n"
	"	ldp d10, d11, [x0, #120]\n"
	"	ldp d12, d13, [x0, #136]\n"
	"	ldp d14, d15, [x0, #152]\n"
	"	mov w0, #1\n"
	"	ret\n"
	".size Arm64DoLeave, .-Arm64DoLeave\n"
	);
extern "C" void Arm64DoLeave(TTrap*) __attribute__((noreturn));

EXPORT_C void User::Leave(TInt aReason)
	{
	TTrap* pF = Exec::PopTrapFrame();
	if (!pF)
		::Panic(EUserLeaveWithoutTrap);
	*pF->iResult = aReason;
	TTrapHandler* pH = pF->iHandler;
	if (pH)
		pH->Leave(aReason);
	Arm64DoLeave(pF);
	}

// ---- uc_utl.cpp
EXPORT_C void EmptyFunction() {}
extern "C" EXPORT_C int __cxa_pure_virtual()
	{
	User::Invariant();
	return 0;
	}


// ---- the DLL entry (uc_dll.cia): euser.dll has no writable static data and no constructors to run
extern "C" EXPORT_C TInt _E32Dll(TInt /*aReason*/)
	{
	return KErrNone;
	}
