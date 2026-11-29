// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

// phecons.cpp -- plan L8: phecons.dll in the ECONS.DLL slot: a text console on the serial line (the PL011), for
// the real eshell. Console::NewL loads "econs" and calls ordinal 1 (ub_cons.cpp CProxyConsole); the console class is
// CColorConsoleBase (e32cons.h). Output: RDebug::RawPrint (the kernel debug port = the PL011, no added newline),
// "\n" -> "\r\n". Input: RBusDevComm unit 0 = the REAL ECOMM.LDD over Syborg's serial PDD on the PL011 (ekern/board/
// am_comm.cpp; interrupt-driven, replacing the old polled variant HAL function). Still a stand-in for econs.dll
// (debt): the 2010 econs.dll needs the text window server (EWSRV + EDISP), which needs a display.
// Provenance: basis: the CConsoleBase / CColorConsoleBase interface (e32cons.h, EPL-1.0, 2010 baseline). derived: our
// own. not-read: n/a.
#include <e32std.h>
#include <e32cons.h>
#include <e32svr.h>
#include <d32comm.h>

class CPheSerialConsole : public CColorConsoleBase
	{
public:
	TInt Create(const TDesC& /*aTitle*/, TSize /*aSize*/)
		{
		TInt r = iComm.Open(0);		// 'Comm' (ECOMM) + 'Comm.SYBORG_SERIAL' (the PL011)
		if (r != KErrNone)
			RDebug::Printf("[phecons] RBusDevComm::Open(0): %d", r);
		return r;
		}
	void Read(TRequestStatus& aStatus)
		{
		TBuf8<1> b;
		TRequestStatus rs;
		iComm.Read(rs, b, 1);
		User::WaitForRequest(rs);
		TInt c = (rs.Int() == KErrNone && b.Length()) ? b[0] : EKeyEscape;
		if (c == '\r' || c == '\n') c = EKeyEnter;
		else if (c == 0x7f || c == 0x08) c = EKeyBackspace;
		else if (c == 0x1b) c = EKeyEscape;
		iKey = (TKeyCode)c;
		aStatus = KRequestPending;
		TRequestStatus* s = &aStatus;
		User::RequestComplete(s, KErrNone);
		}
	void ReadCancel() {}
	void Write(const TDesC& aDes)
		{
		TBuf8<256> out;
		for (TInt i = 0; i < aDes.Length(); ++i)
			{
			if (out.Length() + 2 > out.MaxLength()) { RDebug::RawPrint(out); out.Zero(); }
			TUint c = aDes[i];
			if (c == '\n') { out.Append('\r'); iX = 0; }
			else if (c == '\r') iX = 0;
			else ++iX;
			out.Append(c < 0x100 ? (TUint8)c : '?');
			}
		if (out.Length()) RDebug::RawPrint(out);
		}
	TPoint CursorPos() const { return TPoint(iX, 0); }
	void SetCursorPosAbs(const TPoint& aPoint)
		{
		// eshell redraws its input line: back to column aPoint.iX (CR, then ANSI cursor-forward)
		TBuf8<16> b;
		b.Append('\r');
		if (aPoint.iX > 0) { b.Append(_L8("\x1b[")); b.AppendNum(aPoint.iX); b.Append('C'); }
		RDebug::RawPrint(b);
		iX = aPoint.iX;
		}
	void SetCursorPosRel(const TPoint& aPoint)
		{
		for (TInt i = 0; i < -aPoint.iX && iX > 0; ++i, --iX) RDebug::RawPrint(_L8("\x08"));
		}
	void SetCursorHeight(TInt) {}
	void SetTitle(const TDesC&) {}
	void ClearScreen() { RDebug::RawPrint(_L8("\r\n")); iX = 0; }
	void ClearToEndOfLine() { RDebug::RawPrint(_L8("\x1b[K")); }
	TSize ScreenSize() const { return TSize(80, 25); }
	TKeyCode KeyCode() const { return iKey; }
	TUint KeyModifiers() const { return 0; }
	void SetTextAttribute(TTextAttribute) {}
private:
	RBusDevComm iComm;
	TKeyCode iKey;
	TInt iX;
	};

extern "C" EXPORT_C TAny* NewConsole()		// ordinal 1
	{
	return new CPheSerialConsole;
	}
