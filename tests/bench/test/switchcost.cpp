// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0
// switchcost.cpp -- what a thread switch and the running timer interrupt cost, for the comparison of two kernels
// (test/cost.sh). Under QEMU with -icount shift=0 one guest instruction is one nanosecond, so the numbers are instruction
// counts and repeat exactly.
#include <e32std.h>
#include <e32base.h>
#include <e32svr.h>
#include <e32debug.h>
#include <u32hal.h>

static RSemaphore A, B;
const TInt KTrips = 20000;

static void OnCpu(TInt aCpu) { UserSvr::HalFunction(EHalGroupKernel, EKernelHalLockThreadToCpu, (TAny*)aCpu, 0); }

static TInt Partner(TAny*)
	{
	OnCpu(1);
	for (TInt i = 0; i < KTrips; ++i) { A.Wait(); B.Signal(); }
	return KErrNone;
	}

static TUint Now() { return User::FastCounter(); }

TInt E32Main()
	{
	const TUint64 f = 62500000;	// QEMU virt: the counter behind FastCounter (the HAL answers 1000 here, the tick)
	A.CreateLocal(0);
	B.CreateLocal(0);
	for (TInt run = 0; run < 3; ++run)
		{
		RThread t;
		if (t.Create(_L("partner"), Partner, 0x2000, NULL, NULL) != KErrNone) return KErrNoMemory;
		OnCpu(1);			// both threads on a processor without the system tick
		TRequestStatus st;
		t.Logon(st);
		t.Resume();
		TUint a = Now();
		for (TInt i = 0; i < KTrips; ++i) { A.Signal(); B.Wait(); }
		TUint b = Now();
		User::WaitForRequest(st);
		t.Close();
		RDebug::Printf("[cost] switch %u ns per trip of two switches", (TUint)((TUint64)(b - a) * 1000000000ull / f / KTrips));
		OnCpu(0);			// the system tick's processor: 1000 interrupts a second
		volatile TUint x = 0;
		a = Now();
		for (TUint i = 0; i < 100000000u; ++i) x = i;
		b = Now();
		RDebug::Printf("[cost] work %u us for 100 million rounds with the interrupts running", (TUint)((TUint64)(b - a) * 1000000ull / f));
		a = Now();
		for (TInt i = 0; i < 200; ++i) User::AfterHighRes(1000);
		b = Now();
		RDebug::Printf("[cost] sleep %u ns per 1 ms wait", (TUint)((TUint64)(b - a) * 1000000000ull / f / 200));
		}
	RDebug::Printf("[cost] END");
	return KErrNone;
	}
