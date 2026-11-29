// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

// phetapwin.cpp -- plan L10 (pointer delivery): the smallest WSERV pointer client. A window group + one full-screen
// RWindow (in front of ESHELL's); every pointer event WSERV delivers to the window is printed with its position, and
// the first EButton1Down prints the marker `L10 POINTER PASS: a tap reached a WSERV window`. Started from ESHELL by
// typing its name (run_minigui.sh KEYS), exits after two taps (the shell's window returns to the front).
// Provenance: basis: none (our own; the public WS32 client API, w32std.h). derived: our own. not-read: n/a.
#include <e32std.h>
#include <e32svr.h>
#include <w32std.h>

TInt E32Main()
	{
	RWsSession ws;
	TInt r = ws.Connect();
	if (r != KErrNone)
		{
		RDebug::Printf("L10 POINTER FAIL: RWsSession::Connect %d", r);
		return r;
		}
	RWindowGroup group(ws);
	r = group.Construct(0xE7015A02, ETrue);
	RWindow win(ws);
	if (r == KErrNone)
		r = win.Construct(group, 0xE7015A03);
	if (r != KErrNone)
		{
		RDebug::Printf("L10 POINTER FAIL: window construct %d", r);
		ws.Close();
		return r;
		}
	win.SetExtent(TPoint(0, 0), TSize(640, 480));
	win.SetBackgroundColor(TRgb(0x30, 0x60, 0xa0));
	win.PointerFilter(EPointerFilterDrag, 0);	// drags too
	win.Activate();
	ws.Flush();
	RDebug::Printf("[phetapwin] window up, waiting for taps");
	TInt downs = 0;
	TRequestStatus st;
	while (downs < 2)
		{
		ws.EventReady(&st);
		User::WaitForRequest(st);
		TWsEvent e;
		ws.GetEvent(e);
		if (e.Type() != EEventPointer)
			continue;
		const TPointerEvent& p = *e.Pointer();
		RDebug::Printf("[phetapwin] pointer type %d at %d,%d (handle 0x%x)", p.iType, p.iPosition.iX, p.iPosition.iY,
			(TUint32)e.Handle());
		if (p.iType == TPointerEvent::EButton1Down && ++downs == 1)
			RDebug::Printf("L10 POINTER PASS: a tap reached a WSERV window (%d,%d)", p.iPosition.iX, p.iPosition.iY);
		}
	win.Close();
	group.Close();
	ws.Close();
	return KErrNone;
	}
