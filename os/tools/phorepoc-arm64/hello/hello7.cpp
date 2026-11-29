// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

// hello7.cpp -- rung L7: the first LP64 EXE on the REAL euser (the 2010 euser TUs built LP64 + ua_arm64.cpp, linked
// in statically for now). RunThread sets up the thread heap (UserHeap::SetupThreadHeap: an RHeap in the
// process's heap chunk, above 4 GB by D4), E32Main prints its address with RDebug::Printf and returns 0:
// RunThread's User::Exit(0) kills the thread, which ends the process; the kernel's [death] log reports both.
// The kernel starts this EXE as the ROM's secondary process (system permanent + critical, exstart.cpp), so it first
// steps down to an ordinary process, as User::SetCritical / User::SetProcessCritical do for any server.
// Provenance: basis: our own test. derived: n/a. not-read: n/a.
#include <e32std.h>
#include <e32svr.h>
#include <e32debug.h>

// L8: user exception handlers. The handler records the type; for a hardware abort it leaves (the faulting
// instruction would only fault again), which unwinds through User::HandleException's TRAP to the caller's TRAP.
static volatile TInt LastExc = -1;
static void ExcHandler(TExcType aType)
	{
	LastExc = aType;
	if (aType == EExcAccessViolation)
		User::Leave(KErrAbort);
	}

static void ExceptionTest()
	{
	User::SetExceptionHandler(ExcHandler, 0xFFFFFFFFu);
	User::RaiseException(EExcUserInterrupt);			// software: the handler runs and returns here
	const TInt sw = LastExc;
	LastExc = -1;
	TRAPD(r, *(volatile TInt*)(TUintPtr)0x1000u = 1);	// hardware: below 4 GB = unmapped (D4)
	const TInt hw = LastExc;
	User::SetExceptionHandler(NULL, 0);
	if (sw == EExcUserInterrupt && hw == EExcAccessViolation && r == KErrAbort)
		RDebug::Printf("L8 EXC PASS: raised %d, abort %d left %d", sw, hw, r);
	else
		RDebug::Printf("L8 EXC FAIL: raised %d, abort %d left %d", sw, hw, r);
	}

GLDEF_C TInt E32Main()
	{
	ExceptionTest();
	User::SetProcessCritical(User::ENotCritical);
	User::SetCritical(User::EProcessPermanent);		// the main thread: its exit ends the process
	RHeap& heap = User::Heap();
	TAny* cell = User::Alloc(64);
	const TUintPtr h = (TUintPtr)&heap, c = (TUintPtr)cell;
	const TBool ok = cell && h > 0xFFFFFFFFu && c > 0xFFFFFFFFu;
	// the 8-bit format language (TDes8::AppendFormatList): %Lx = a 64-bit hex value (TInt64 argument)
	if (ok)
		RDebug::Printf("L7 EUSER PASS: heap 0x%Lx cell 0x%Lx", (TUint64)h, (TUint64)c);
	else
		RDebug::Printf("L7 EUSER FAIL: heap 0x%Lx cell 0x%Lx", (TUint64)h, (TUint64)c);
	User::Free(cell);
	return KErrNone;
	}
