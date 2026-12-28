// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0
// threadleak.cpp -- does the kernel keep memory for each user thread that was created and ended? Free RAM after every
// 500 threads (test/cost.sh with PROG=threadleak).
#include <e32std.h>
#include <e32base.h>
#include <e32hal.h>
#include <e32debug.h>

static TInt Nothing(TAny*) { return KErrNone; }

TInt E32Main()
	{
	for (TInt round = 0; round < 8; ++round)
		{
		for (TInt i = 0; i < 500; ++i)
			{
			RThread t;
			if (t.Create(KNullDesC, Nothing, 0x2000, NULL, NULL) != KErrNone) { RDebug::Printf("[cost] no thread"); break; }
			TRequestStatus st;
			t.Logon(st);
			t.Resume();
			User::WaitForRequest(st);
			t.Close();
			}
		User::After(300000);
		TMemoryInfoV1Buf b;
		UserHal::MemoryInfo(b);
		RDebug::Printf("[cost] after %d threads: free RAM %d KB", (round + 1) * 500, (TInt)(b().iFreeRamInBytes >> 10));
		}
	RDebug::Printf("[cost] END");
	return KErrNone;
	}
