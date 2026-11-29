// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

// phecone.cpp -- plan L10b (round 9): the smallest REAL CONE client. CCoeEnv (its own WSERV session, root window group,
// screen device, active scheduler) + a CCoeAppUi + one full-screen window-owning CCoeControl on the app UI's control
// stack. Draw() fills the window; the first key event CONE routes to OfferKeyEventL prints the marker
// `L10b CONE PASS: a key reached a CCoeControl` and exits the scheduler. Started from ESHELL by typing its name
// (run_minigui.sh KEYS = cone_cmds.txt); the keys typed after it go to its focused window group.
// Provenance: basis: none (our own; the public CONE API, coemain.h / coecntrl.h / coeaui.h). derived: our own.
//   not-read: n/a.
#include <e32std.h>
#include <e32svr.h>
#include <coemain.h>
#include <coecntrl.h>
#include <coeaui.h>

class CPheConeControl : public CCoeControl
	{
public:
	void ConstructL()
		{
		CreateWindowL();
		SetExtent(TPoint(0, 0), TSize(640, 480));
		ActivateL();
		DrawNow();
		RDebug::Printf("[phecone] control window up (%d x %d), waiting for a key", Size().iWidth, Size().iHeight);
		}
	TKeyResponse OfferKeyEventL(const TKeyEvent& aKey, TEventCode aType)
		{
		RDebug::Printf("[phecone] key event type %d code %d scan %d", aType, aKey.iCode, aKey.iScanCode);
		if (aType == EEventKey && !iDone)
			{
			iDone = ETrue;
			RDebug::Printf("L10b CONE PASS: a key reached a CCoeControl (code %d)", aKey.iCode);
			CActiveScheduler::Stop();
			}
		return EKeyWasConsumed;
		}
private:
	void Draw(const TRect& aRect) const
		{
		CWindowGc& gc = SystemGc();
		gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
		gc.SetBrushColor(TRgb(0x20, 0x90, 0x50));
		gc.Clear(aRect);
		RDebug::Printf("[phecone] Draw %d,%d-%d,%d", aRect.iTl.iX, aRect.iTl.iY, aRect.iBr.iX, aRect.iBr.iY);
		}
	TBool iDone;
	};

static void RunL(CCoeEnv* env)
	{
	TRAPD(r, env->ConstructL(ETrue));
	if (r != KErrNone)
		{
		RDebug::Printf("L10b CONE FAIL: CCoeEnv::ConstructL %d", r);
		User::Leave(r);
		}
	CCoeAppUi* ui = new (ELeave) CCoeAppUi;
	ui->ConstructL();
	env->SetAppUi(ui);
	CPheConeControl* c = new (ELeave) CPheConeControl;
	c->ConstructL();
	ui->AddToStackL(c);
	RDebug::Printf("[phecone] CCoeEnv up, the control on the stack");
	CActiveScheduler::Start();		// CONE's CCoeScheduler: WSERV events -> the app UI -> the control stack
	ui->RemoveFromStack(c);
	delete c;
	}

TInt E32Main()
	{
	// CCoeEnv's constructor installs the cleanup stack (CTrapCleanup): it is made OUTSIDE any TRAP, as every
	// CONE/Uikon app's startup does (a TRAP entered with no cleanup stack, then one created inside it = E32USER-CBase 66)
	CCoeEnv* env = new CCoeEnv;
	if (!env)
		return KErrNoMemory;
	TRAPD(r, RunL(env));
	if (r != KErrNone)
		RDebug::Printf("L10b CONE FAIL: leave %d", r);
	env->DestroyEnvironment();
	return r;
	}
