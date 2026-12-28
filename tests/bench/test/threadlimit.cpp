// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0
// threadlimit.cpp -- which kernel object keeps memory after it was closed? Free RAM after 1000 rounds of each kind
// (test/cost.sh with PROG=threadlimit). The stack address shows whether address space comes back.
#include <e32std.h>
#include <e32base.h>
#include <e32hal.h>
#include <e32debug.h>

static TLinAddr LastStack;
static TInt Nothing(TAny*) { TInt here; LastStack = (TLinAddr)&here; return KErrNone; }

static TInt FreeKB()
	{
	User::After(3000000);
	TMemoryInfoV1Buf b;
	UserHal::MemoryInfo(b);
	return (TInt)(b().iFreeRamInBytes >> 10);
	}

static void Round(TInt aKind)
	{
	TRequestStatus st;
	RThread t; RSemaphore s; RMutex m; RChunk c; RTimer tm;
	switch (aKind)
		{
	case 0: s.CreateLocal(0); s.Close(); break;
	case 1: m.CreateLocal(); m.Close(); break;
	case 2: c.CreateLocal(0x2000, 0x2000); c.Close(); break;
	case 3: c.CreateLocal(0x2000, 0x100000); c.Close(); break;
	case 4: tm.CreateLocal(); tm.Close(); break;
	case 5:	// a thread that never runs
		t.Create(KNullDesC, Nothing, 0x2000, NULL, NULL); t.Logon(st); t.Kill(0); User::WaitForRequest(st); t.Close(); break;
	case 6:	// runs and ends
		t.Create(KNullDesC, Nothing, 0x2000, NULL, NULL); t.Logon(st); t.Resume(); User::WaitForRequest(st); t.Close(); break;
	case 7:	// a bigger stack
		t.Create(KNullDesC, Nothing, 0x10000, NULL, NULL); t.Logon(st); t.Resume(); User::WaitForRequest(st); t.Close(); break;
	case 8:	// its own heap
		t.Create(KNullDesC, Nothing, 0x2000, 0x1000, 0x10000, NULL); t.Logon(st); t.Resume(); User::WaitForRequest(st); t.Close(); break;
	case 9: t.Open(RThread().Id()); t.Close(); break;
		}
	}

TInt E32Main()
	{
	TInt n = 0, r = KErrNone;
	const TInt f0 = FreeKB();
	for (; n < 20000 && r == KErrNone; ++n)
		{
		RThread t; TRequestStatus st;
		r = t.Create(KNullDesC, Nothing, 0x2000, NULL, NULL);
		if (r) break;
		t.Logon(st); t.Resume(); User::WaitForRequest(st); t.Close();
		if (n % 200 == 199) User::After(50000);
		if (n % 2000 == 1999) RDebug::Printf("[cost] %d threads, free %d KB", n + 1, FreeKB());
		}
	RDebug::Printf("[cost] stopped after %d threads, error %d, free %d -> %d KB", n, r, f0, FreeKB());
	RDebug::Printf("[cost] END");
	return KErrNone;
	}
