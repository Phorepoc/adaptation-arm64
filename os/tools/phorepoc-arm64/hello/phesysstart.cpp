// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

// phesysstart.cpp -- plan L8: in the ROM as z:\sys\bin\sysstart.exe, the slot the REAL ESTART starts once the drives
// are up (estart.cpp StartSystem: SYSSTATEMGR.EXE, else SYSSTART.EXE, else EWSRV.EXE). A bring-up stand-in for the
// system starter: it starts the text shell (eshell.exe) and keeps it alive. A64_TODO: the real SSM/sysstart.
// Provenance: basis: none (our own). derived: our own. not-read: n/a.
#include <e32std.h>
#include <e32svr.h>

TInt E32Main()
	{
	RDebug::Printf("[phesysstart] ESTART handed over; starting eshell");
	for (TInt n = 0; n < 1000; ++n)
		{
		RProcess p;
		TInt r = p.Create(_L("z:\\sys\\bin\\eshell.exe"), KNullDesC);
		if (r != KErrNone)
			{
			RDebug::Printf("[phesysstart] eshell: %d", r);
			return r;
			}
		TRequestStatus s;
		p.Logon(s);
		p.Resume();
		User::WaitForRequest(s);
		RDebug::Printf("[phesysstart] eshell exited (%d %d); restarting", p.ExitType(), p.ExitReason());
		p.Close();
		}
	return KErrNone;
	}
