// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

// l8srv.cpp -- rung L8: the IPC server, a second process started through RProcess::Create (hello8.cpp's loader).
// Serves one session: function 1 reads the client's 8-bit descriptor (arg 0) out of the client's address space and
// writes a reply into its descriptor (arg 1); on the disconnect it exits 0.
// Provenance: basis: our own test. derived: n/a. not-read: n/a.
#include <e32std.h>
#include <e32svr.h>
#include <e32debug.h>

GLDEF_C TInt E32Main()
	{
	RServer2 srv;
	TInt r = srv.CreateGlobal(_L("L8SRV"));
	RProcess::Rendezvous(r);
	if (r != KErrNone)
		return r;
	for (TBool done = EFalse; !done; )
		{
		RMessage2 m;
		TRequestStatus st;
		srv.Receive(m, st);
		User::WaitForRequest(st);
		switch (m.Function())
			{
		case RMessage2::EConnect:
			m.Complete(KErrNone);
			break;
		case 1:
			{
			TBuf8<64> in;
			r = m.Read(0, in);
			TBuf8<128> reply;
			reply.Format(_L8("pong: %S (read from client 0x%Lx)"), &in, (TUint64)(TUintPtr)m.Ptr0());
			if (r == KErrNone)
				r = m.Write(1, reply);
			RDebug::Printf("[l8srv] request \"%S\" -> %d", &in, r);
			m.Complete(r);
			break;
			}
		case RMessage2::EDisConnect:
			m.Complete(KErrNone);
			done = ETrue;
			break;
		default:
			m.Complete(KErrNotSupported);
			}
		}
	srv.Close();
	return KErrNone;
	}
